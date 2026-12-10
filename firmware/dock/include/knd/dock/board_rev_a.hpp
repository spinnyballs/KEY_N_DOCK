#pragma once
// RP2040 (U101) pin map for the Rev A Dev Board Dock half, from
// docs/pin_connections_netlist.md §B2 (authoritative), plus the button
// decoder that turns the two Dock buttons into UI events.

#include <cstdint>

#include "knd/dock/dock_app.hpp"

namespace knd::dock::board {

inline constexpr unsigned kPinIrTx = 0;        // UART0_TX, DOCK_IR_TX_G (output inverted: idle = LED off)
inline constexpr unsigned kPinIrRx = 1;        // UART0_RX, DOCK_IR_RX_CMP (TLV3201, non-inverted)
inline constexpr unsigned kPinI2cSda = 4;      // I2C0: J_DOLED 0x3C, U104 RV-3028-C7 0x52
inline constexpr unsigned kPinI2cScl = 5;
inline constexpr unsigned kPinSdSck = 10;      // SPI1
inline constexpr unsigned kPinSdMosi = 11;
inline constexpr unsigned kPinSdMiso = 12;
inline constexpr unsigned kPinSdCs = 13;
inline constexpr unsigned kPinSdCardDetectN = 14;  // low = card in (internal pull-up)
inline constexpr unsigned kPinBtnRestore = 15;     // SW_RST, active low (internal pull-up)
inline constexpr unsigned kPinBtnUsbMsc = 16;      // SW_MSC, active low (internal pull-up)
inline constexpr unsigned kPinLedN = 25;           // LED_D cathode, active low
inline constexpr std::uint32_t kIrBaud = 9600U;
inline constexpr std::uint8_t kI2cAddrOled = 0x3CU;
inline constexpr std::uint8_t kI2cAddrRtc = 0x52U;

// PLACEHOLDER button mapping (two buttons, no spec yet):
//   RESTORE short press  -> kNext    (open Restore menu / next snapshot)
//   RESTORE hold >= 1 s  -> kConfirm (start Restore, accept a prompt)
//   USB_MSC short press  -> kCancel  (back / decline a prompt)
// The optional read-only USB MSC mode (#10) isn't implemented yet.
class ButtonDecoder {
 public:
  static constexpr std::uint32_t kDebounceMs = 30U;
  static constexpr std::uint32_t kHoldMs = 1000U;

  // Call every few ms with the debounced-or-raw pin levels (true = pressed).
  // Returns true and sets `ev` when a UI event fires.
  bool update(bool restore_pressed, bool msc_pressed, std::uint32_t now_ms, UiEvent& ev) noexcept;

 private:
  struct Btn {
    bool stable = false;
    bool raw = false;
    std::uint32_t changed_ms = 0;
    std::uint32_t down_ms = 0;
    bool hold_fired = false;
  };
  // Returns +1 on press edge, -1 on release edge, 0 otherwise.
  static int debounce(Btn& b, bool raw, std::uint32_t now_ms) noexcept;
  Btn restore_;
  Btn msc_;
};

}  // namespace knd::dock::board
