#include "knd/vault/comms_link.hpp"

#include <cstring>

#include "knd/hw_config.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/entry.hpp"

namespace knd::vault {

using knd::proto::CommsCmd;
using knd::proto::HidKeystroke;

std::size_t encode_uart_frame(CommsCmd cmd, const std::uint8_t* payload, std::size_t len,
                              std::uint8_t* out, std::size_t out_cap) noexcept {
  if (len > knd::proto::kUartMaxPayload || out_cap < len + kUartFrameOverhead) return 0;
  out[0] = knd::proto::kUartSync0;
  out[1] = knd::proto::kUartSync1;
  out[2] = static_cast<std::uint8_t>(cmd);
  out[3] = static_cast<std::uint8_t>(len);
  if (len > 0) std::memcpy(out + 4, payload, len);
  const std::uint16_t crc = knd::proto::crc16_ccitt(out + 2, len + 2U);  // [CMD][LEN][PAYLOAD]
  out[4 + len] = static_cast<std::uint8_t>(crc);                         // little-endian
  out[5 + len] = static_cast<std::uint8_t>(crc >> 8);
  return len + kUartFrameOverhead;
}

bool ascii_to_hid_us(char c, HidKeystroke& out) noexcept {
  constexpr std::uint8_t kShift = 0x02U;  // Left Shift
  out.modifier = 0;
  if (c >= 'a' && c <= 'z') { out.keycode = static_cast<std::uint8_t>(0x04 + (c - 'a')); return true; }
  if (c >= 'A' && c <= 'Z') { out.modifier = kShift; out.keycode = static_cast<std::uint8_t>(0x04 + (c - 'A')); return true; }
  if (c >= '1' && c <= '9') { out.keycode = static_cast<std::uint8_t>(0x1E + (c - '1')); return true; }
  if (c == '0') { out.keycode = 0x27; return true; }
  struct Map { char ch; std::uint8_t mod; std::uint8_t key; };
  static constexpr Map kMap[] = {
      {' ', 0, 0x2C},  {'\n', 0, 0x28}, {'\t', 0, 0x2B}, {'-', 0, 0x2D},  {'=', 0, 0x2E},
      {'[', 0, 0x2F},  {']', 0, 0x30},  {'\\', 0, 0x31}, {';', 0, 0x33},  {'\'', 0, 0x34},
      {'`', 0, 0x35},  {',', 0, 0x36},  {'.', 0, 0x37},  {'/', 0, 0x38},  {'!', kShift, 0x1E},
      {'@', kShift, 0x1F}, {'#', kShift, 0x20}, {'$', kShift, 0x21}, {'%', kShift, 0x22},
      {'^', kShift, 0x23}, {'&', kShift, 0x24}, {'*', kShift, 0x25}, {'(', kShift, 0x26},
      {')', kShift, 0x27}, {'_', kShift, 0x2D}, {'+', kShift, 0x2E}, {'{', kShift, 0x2F},
      {'}', kShift, 0x30}, {'|', kShift, 0x31}, {':', kShift, 0x33}, {'"', kShift, 0x34},
      {'~', kShift, 0x35}, {'<', kShift, 0x36}, {'>', kShift, 0x37}, {'?', kShift, 0x38},
  };
  for (const auto& m : kMap) {
    if (m.ch == c) { out.modifier = m.mod; out.keycode = m.key; return true; }
  }
  out.keycode = 0;
  return false;
}

bool make_passkey(hal::ITrng& trng, char out[6]) noexcept {
  constexpr std::uint32_t kLimit = 4294000000U;  // largest multiple of 10^6 below 2^32
  for (int tries = 0; tries < 16; ++tries) {
    std::uint8_t b[4];
    if (!trng.fill(b, sizeof(b))) return false;
    std::uint32_t v;
    std::memcpy(&v, b, 4);
    crypto::wipe(b, sizeof(b));
    if (v >= kLimit) continue;
    v %= 1000000U;
    for (int i = 5; i >= 0; --i) {
      out[i] = static_cast<char>('0' + v % 10U);
      v /= 10U;
    }
    return true;
  }
  return false;  // 16 rejections in a row: TRNG is broken
}

void CommsLink::power_up(bool usb) noexcept {
  if (powered_) return;
  gpio_.write(pins_.comms_en, true);
  if (usb) gpio_.write(pins_.usb_en, true);
  // Only now may PA9 leave GPIO-LOW: hand it to USART1 (idle HIGH).
  gpio_.configure(pins_.vault_tx, hal::PinMode::kAltFunction, pins_.vault_tx_af);
  clock_.delay_ms(knd::hw::kCommsBootDelayMs);
  if (usb) clock_.delay_ms(knd::hw::kCommsUsbEnumDelayMs);
  powered_ = true;
  hid_sent_ = false;
}

void CommsLink::power_down() noexcept {
  if (powered_) {
    uart_.flush();
    static constexpr std::uint8_t kGuard[2] = {0x00U, 0x00U};
    uart_.write(kGuard, sizeof(kGuard));
    uart_.flush();
  }
  // PA9 back to GPIO LOW *before* COMMS_EN drops (invariant 2).
  gpio_.write(pins_.vault_tx, false);
  gpio_.configure(pins_.vault_tx, hal::PinMode::kOutputPushPull);
  gpio_.write(pins_.vault_tx, false);
  gpio_.write(pins_.usb_en, false);
  gpio_.write(pins_.comms_en, false);
  powered_ = false;
  crypto::wipe(frame_, sizeof(frame_));
}

void CommsLink::write_frame(const std::uint8_t* frame, std::size_t len) noexcept {
  uart_.write(frame, len);
  uart_.flush();
}

Status CommsLink::send(CommsCmd cmd, const std::uint8_t* payload, std::size_t len) noexcept {
  if (!powered_) return Status::kInvalidArgument;
  const std::size_t n = encode_uart_frame(cmd, payload, len, frame_, sizeof(frame_));
  if (n == 0) return Status::kInvalidArgument;
  if (cmd == CommsCmd::kTypeHid) {
    if (hid_sent_) {
      const std::uint32_t elapsed = clock_.now_ms() - last_hid_ms_;
      if (elapsed < knd::hw::kCommsPacketPacingMs) {
        clock_.delay_ms(knd::hw::kCommsPacketPacingMs - elapsed);
      }
    }
  }
  write_frame(frame_, n);
  if (cmd == CommsCmd::kTypeHid) {
    hid_sent_ = true;
    last_hid_ms_ = clock_.now_ms();
  }
  crypto::wipe(frame_, n);
  return Status::kOk;
}

Status CommsLink::ping(std::uint32_t seq) noexcept {
  std::uint8_t p[4];
  std::memcpy(p, &seq, 4);  // little-endian target and host
  return send(CommsCmd::kPing, p, sizeof(p));
}

Status CommsLink::mode_ble(std::uint8_t host_slot) noexcept {
  if (host_slot > 3U) return Status::kInvalidArgument;
  return send(CommsCmd::kModeBle, &host_slot, 1);
}

Status CommsLink::mode_usb() noexcept { return send(CommsCmd::kModeUsb, nullptr, 0); }

Status CommsLink::pair(std::uint8_t host_slot, const char passkey[6]) noexcept {
  if (host_slot > 3U) return Status::kInvalidArgument;
  knd::proto::PairPayload p{};
  p.host_slot = host_slot;
  for (int i = 0; i < 6; ++i) {
    if (passkey[i] < '0' || passkey[i] > '9') return Status::kInvalidArgument;
    p.passkey[i] = passkey[i];
  }
  const Status s = send(CommsCmd::kPair, reinterpret_cast<const std::uint8_t*>(&p), sizeof(p));
  crypto::wipe(&p, sizeof(p));
  return s;
}

Status CommsLink::wipe_bonds() noexcept {
  std::uint8_t p[4];
  const std::uint32_t magic = knd::proto::kWipeBondsMagic;
  std::memcpy(p, &magic, 4);
  const Status s = send(CommsCmd::kWipeBonds, p, sizeof(p));
  if (s == Status::kOk) clock_.delay_ms(knd::hw::kCommsWipeBondsMs);
  return s;
}

Status CommsLink::type_keys(const HidKeystroke* keys, std::size_t count) noexcept {
  std::uint8_t payload[knd::proto::kUartMaxPayload];
  Status s = Status::kOk;
  while (count > 0 && s == Status::kOk) {
    const std::size_t n = count < kHidPairsPerFrame ? count : kHidPairsPerFrame;
    payload[0] = static_cast<std::uint8_t>(n);
    std::memcpy(payload + 1, keys, n * sizeof(HidKeystroke));
    s = send(CommsCmd::kTypeHid, payload, 1U + n * sizeof(HidKeystroke));
    keys += n;
    count -= n;
  }
  crypto::wipe(payload, sizeof(payload));
  return s;
}

Status CommsLink::type_entry(const EntryPlaintext& e, const char* username) noexcept {
  // Also refuses user cards and long 2FA keys: their password field holds other
  // data, and a 2FA key typed into a login form would be given away.
  if (!has_password(e)) return Status::kInvalidArgument;

  // Worst case: 47 username + TAB + 28 password + ENTER = 77 keystrokes.
  constexpr std::size_t kCap = kMaxUserChars + 1U + kMaxPasswordChars + 1U;
  static_assert(kCap <= kHidPairsPerFrame, "an entry must fit one frame, so that one CRC covers all of it");
  HidKeystroke keys[kCap];
  std::size_t n = 0;
  const auto push_text = [&](const char* text, std::size_t max) {
    for (std::size_t i = 0; i < max && text[i] != '\0'; ++i) {
      // Never type a partial or garbled secret, nor a Tab or Enter from inside
      // one: that would submit half a login.
      if (text[i] < ' ' || !ascii_to_hid_us(text[i], keys[n])) return false;
      ++n;
    }
    return true;
  };

  bool ok = true;
  if ((e.entry_flags & kFlagTypeUsername) != 0U) {
    // Too long is refused, not cut: half an e-mail address is a wrong login.
    std::size_t len = 0;
    if (username != nullptr) {
      while (len <= kMaxUserChars && username[len] != '\0') ++len;
    }
    ok = len > 0U && len <= kMaxUserChars && push_text(username, len);
    if (ok) keys[n++] = HidKeystroke{0, kHidKeyTab};
  }
  ok = ok && push_text(e.password, kMaxPasswordChars);  // 28 characters have no NUL
  if (ok && (e.entry_flags & kFlagAppendEnter) != 0U) keys[n++] = HidKeystroke{0, kHidKeyEnter};

  const Status s = ok ? type_keys(keys, n) : Status::kInvalidArgument;
  crypto::wipe(keys, sizeof(keys));
  return s;
}

}  // namespace knd::vault
