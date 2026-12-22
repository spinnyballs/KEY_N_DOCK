#pragma once
// 1-way Vault -> Comms link (protocols.md §2). The Vault only ever transmits;
// there is no return wire and nothing here reads from the Comms side.
//
// Pin sequencing enforces security invariant 2 (PA9 GPIO LOW whenever
// COMMS_EN = 0):
//   power_up():   COMMS_EN=1 (+USB_EN) -> PA9 to USART1 AF (idle HIGH) -> wait 250 ms
//   power_down(): flush -> 2 x 0x00 guard -> flush -> PA9 GPIO LOW -> USB_EN=0 -> COMMS_EN=0
// CMD_TYPE_HID frames are spaced >= 15 ms apart (nRF52840 512 B ring buffer).

#include <cstddef>
#include <cstdint>

#include "knd/protocols.hpp"
#include "knd/vault/hal.hpp"
#include "knd/vault/status.hpp"
#include "knd/vault_format.hpp"

namespace knd::vault {

inline constexpr std::size_t kUartFrameOverhead = 6U;  // sync0 sync1 cmd len crc16
inline constexpr std::size_t kUartMaxFrame = kUartFrameOverhead + knd::proto::kUartMaxPayload;
inline constexpr std::size_t kHidPairsPerFrame = (knd::proto::kUartMaxPayload - 1U) / 2U;  // 119

// Encodes one frame. Returns the frame length, or 0 if it does not fit.
std::size_t encode_uart_frame(knd::proto::CommsCmd cmd, const std::uint8_t* payload,
                              std::size_t len, std::uint8_t* out, std::size_t out_cap) noexcept;

// US-QWERTY ASCII -> HID usage. Returns false for unsupported characters.
// ASSUMPTION: only the US layout exists so far; other layouts (stored in the
// device config) are a follow-up.
bool ascii_to_hid_us(char c, knd::proto::HidKeystroke& out) noexcept;

inline constexpr std::uint8_t kHidKeyEnter = 0x28U;
inline constexpr std::uint8_t kHidKeyTab = 0x2BU;

// Uniform 6-digit BLE passkey from the TRNG (rejection sampling, no modulo bias).
[[nodiscard]] bool make_passkey(hal::ITrng& trng, char out[6]) noexcept;

class CommsLink {
 public:
  struct Pins {
    hal::PinId vault_tx;
    hal::PinId comms_en;
    hal::PinId usb_en;
    std::uint8_t vault_tx_af;
  };

  CommsLink(hal::IGpio& gpio, hal::IUartTx& uart, hal::IClock& clock, const Pins& pins) noexcept
      : gpio_(gpio), uart_(uart), clock_(clock), pins_(pins) {}

  void power_up(bool usb) noexcept;
  void power_down() noexcept;
  bool powered() const noexcept { return powered_; }

  // Sends one frame (handles CMD_TYPE_HID pacing). Refuses when unpowered.
  [[nodiscard]] Status send(knd::proto::CommsCmd cmd, const std::uint8_t* payload,
                            std::size_t len) noexcept;

  [[nodiscard]] Status ping(std::uint32_t seq) noexcept;
  [[nodiscard]] Status mode_ble(std::uint8_t host_slot) noexcept;
  [[nodiscard]] Status mode_usb() noexcept;
  [[nodiscard]] Status pair(std::uint8_t host_slot, const char passkey[6]) noexcept;
  // Blocks for hw::kCommsWipeBondsMs after the frame, so that the caller may
  // cut the power right after: Comms has erased its bonds by then.
  [[nodiscard]] Status wipe_bonds() noexcept;

  // Types `count` keystrokes, split into <= 119-pair frames. Buffers are wiped.
  [[nodiscard]] Status type_keys(const knd::proto::HidKeystroke* keys, std::size_t count) noexcept;

  // Types an entry per its flags: [username TAB] password [ENTER].
  // `username` is the text to type when kFlagTypeUsername is set (the caller
  // looks up a user card, see knd/vault/entry.hpp); null, empty or longer than
  // 47 characters is refused then, never cut. Without the flag it is ignored.
  // e.username is not read. Entries without a password (user cards, 2FA-only
  // entries) are always refused, so a key or a card can never be typed as a
  // password. Nothing is sent unless every character can be typed; at most 77
  // keystrokes, so an entry is always one CMD_TYPE_HID frame.
  [[nodiscard]] Status type_entry(const EntryPlaintext& e, const char* username) noexcept;

 private:
  void write_frame(const std::uint8_t* frame, std::size_t len) noexcept;

  hal::IGpio& gpio_;
  hal::IUartTx& uart_;
  hal::IClock& clock_;
  Pins pins_;
  bool powered_ = false;
  bool hid_sent_ = false;
  std::uint32_t last_hid_ms_ = 0;
  std::uint8_t frame_[kUartMaxFrame] = {};
};

}  // namespace knd::vault
