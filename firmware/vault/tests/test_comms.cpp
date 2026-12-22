#include <cstring>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/hw_config.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "knd/vault/comms_link.hpp"
#include "knd/vault/entry.hpp"
#include "sim_hal.hpp"
#include "sim_io.hpp"

using namespace knd::vault;
using knd::proto::CommsCmd;
using knd::proto::HidKeystroke;

namespace {
struct Frame {
  std::uint8_t cmd;
  std::vector<std::uint8_t> payload;
  std::uint32_t t_ms;
};

// Reference decoder written straight from protocols.md §2.1 (independent of the encoder).
std::vector<Frame> decode(const sim::SimUart& u, int* crc_errors) {
  std::vector<Frame> out;
  std::size_t i = 0;
  while (i + 6 <= u.bytes.size()) {
    if (u.bytes[i] != 0xA5 || u.bytes[i + 1] != 0x5A) { ++i; continue; }
    const std::uint8_t cmd = u.bytes[i + 2], len = u.bytes[i + 3];
    if (i + 6 + len > u.bytes.size()) break;
    const std::uint16_t crc = static_cast<std::uint16_t>(u.bytes[i + 4 + len] | (u.bytes[i + 5 + len] << 8));
    if (crc != knd::proto::crc16_ccitt(&u.bytes[i + 2], len + 2U)) ++*crc_errors;
    out.push_back({cmd, std::vector<std::uint8_t>(u.bytes.begin() + i + 4, u.bytes.begin() + i + 4 + len), u.times[i]});
    i += 6 + len;
  }
  return out;
}

// What a US-layout host makes of a TYPE_HID frame, from the HID usage tables
// (independent of ascii_to_hid_us). Anything unexpected becomes 0x01.
std::string typed_text(const Frame& f) {
  static const std::string kPlain = "abcdefghijklmnopqrstuvwxyz1234567890\n\x01\x01\t -=[]\\\x01;'`,./";
  static const std::string kShifted = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\x01\x01\x01\x01\x01_+{}|\x01:\"~<>?";
  std::string out;
  for (std::size_t i = 1; i + 1 < f.payload.size(); i += 2) {
    const std::uint8_t mod = f.payload[i], key = f.payload[i + 1];
    const std::string& row = mod == 0x02 ? kShifted : kPlain;
    const bool known = (mod == 0x00 || mod == 0x02) && key >= 0x04 && key - 0x04U < row.size();
    out += known ? row[key - 0x04U] : '\x01';
  }
  return out;
}

struct Rig {
  sim::SimGpio gpio;
  sim::SimClock clock;
  sim::SimUart uart{clock, gpio};
  sim::SimTrng trng;
  CommsLink link{gpio, uart, clock,
                 {knd::board::kVaultTx, knd::board::kCommsEn, knd::board::kUsbEn, knd::board::kAfUsart1}};
  Rig() {
    knd::board::apply_safe_pin_state(gpio);
    gpio.armed = true;
    gpio.check();
  }
};

void frame_encoding() {
  std::uint8_t buf[300];
  const std::uint8_t ping[4] = {0x78, 0x56, 0x34, 0x12};
  const std::size_t n = encode_uart_frame(CommsCmd::kPing, ping, 4, buf, sizeof(buf));
  CHECK_EQ(n, 10U);
  const std::uint8_t head[] = {0xA5, 0x5A, 0x01, 0x04, 0x78, 0x56, 0x34, 0x12};
  CHECK_MEM(buf, head, sizeof(head));
  const std::uint16_t crc = knd::proto::crc16_ccitt(buf + 2, 6);
  CHECK_EQ(buf[8], crc & 0xFF);
  CHECK_EQ(buf[9], crc >> 8);
  std::uint8_t big[241] = {};
  CHECK_EQ(encode_uart_frame(CommsCmd::kTypeHid, big, 241, buf, sizeof(buf)), 0U);
  CHECK_EQ(encode_uart_frame(CommsCmd::kTypeHid, big, 240, buf, sizeof(buf)), 246U);
  CHECK_EQ(encode_uart_frame(CommsCmd::kModeUsb, nullptr, 0, buf, 5), 0U);  // too small
}

void safe_pins_and_ir_gate() {
  Rig r;
  using knd::hal::PinMode;
  CHECK(r.gpio.state(knd::board::kVaultTx).mode == PinMode::kOutputPushPull);
  CHECK(!r.gpio.state(knd::board::kVaultTx).level);
  CHECK(!r.gpio.state(knd::board::kCommsEn).level);
  CHECK(!r.gpio.state(knd::board::kUsbEn).level);
  CHECK(r.gpio.state(knd::board::kIrRxEnN).mode == PinMode::kOutputOpenDrain);
  CHECK(r.gpio.state(knd::board::kIrRxEnN).level);  // released (Hi-Z)
  CHECK(r.gpio.state(knd::board::kIrRx).mode == PinMode::kAnalog);
  CHECK(!r.gpio.state(knd::board::kIrTx).level);    // IR LED off

  // Undocked (HALL_DOCK_N high): IR RX stays off.
  r.gpio.inputs[sim::SimGpio::key(knd::board::kHallDockN)] = true;
  CHECK(!knd::board::ir_rx_enable(r.gpio));
  CHECK(r.gpio.state(knd::board::kIrRx).mode == PinMode::kAnalog);
  CHECK(r.gpio.state(knd::board::kIrRxEnN).level);
  // Docked: PB10 pulls LOW (open-drain), PA3 becomes USART2_RX.
  r.gpio.inputs[sim::SimGpio::key(knd::board::kHallDockN)] = false;
  CHECK(knd::board::ir_rx_enable(r.gpio));
  CHECK(!r.gpio.state(knd::board::kIrRxEnN).level);
  CHECK(r.gpio.state(knd::board::kIrRx).mode == PinMode::kAltFunction);
  knd::board::ir_rx_disable(r.gpio);
  CHECK(r.gpio.state(knd::board::kIrRx).mode == PinMode::kAnalog);
  CHECK(r.gpio.state(knd::board::kIrRxEnN).level);
  CHECK_EQ(r.gpio.pb10_violations, 0);
  CHECK_EQ(r.gpio.invariant2_violations, 0);
}

void session_sequencing_and_pacing() {
  Rig r;
  // Nothing may be sent while Comms is unpowered.
  CHECK(r.link.ping(1) == Status::kInvalidArgument);
  CHECK(r.uart.bytes.empty());

  const std::uint32_t t_on = r.clock.now;
  r.link.power_up(false);
  CHECK(r.gpio.comms_on_events > 0);
  CHECK(r.link.ping(7) == Status::kOk);
  CHECK(r.link.mode_ble(2) == Status::kOk);
  CHECK(r.link.mode_ble(4) == Status::kInvalidArgument);

  // 300 keystrokes -> 3 HID frames (119 + 119 + 62).
  std::vector<HidKeystroke> keys(300, HidKeystroke{0, 0x04});
  CHECK(r.link.type_keys(keys.data(), keys.size()) == Status::kOk);
  // WIPE_BONDS gives Comms time to erase its flash before the caller may cut
  // its power; there is no reply to wait for.
  const std::uint32_t t_wipe = r.clock.now;
  CHECK(r.link.wipe_bonds() == Status::kOk);
  CHECK(r.clock.now - t_wipe >= knd::hw::kCommsWipeBondsMs);
  CHECK(r.gpio.state(knd::board::kCommsEn).level);
  char pk[6];
  CHECK(make_passkey(r.trng, pk));
  CHECK(r.link.pair(1, pk) == Status::kOk);
  const char bad_pk[6] = {'1', '2', '3', '4', '5', 'x'};
  CHECK(r.link.pair(1, bad_pk) == Status::kInvalidArgument);
  const std::size_t before_guard = r.uart.bytes.size();
  r.link.power_down();

  CHECK_EQ(r.gpio.invariant2_violations, 0);
  CHECK_EQ(r.uart.bytes_without_af, 0);
  CHECK(!r.gpio.state(knd::board::kCommsEn).level);
  CHECK(r.gpio.state(knd::board::kVaultTx).mode == knd::hal::PinMode::kOutputPushPull);
  // Idle guard: exactly two 0x00 bytes after the last frame.
  CHECK_EQ(r.uart.bytes.size(), before_guard + 2U);
  CHECK_EQ(r.uart.bytes[before_guard], 0);
  CHECK_EQ(r.uart.bytes[before_guard + 1], 0);

  int crc_err = 0;
  const auto frames = decode(r.uart, &crc_err);
  CHECK_EQ(crc_err, 0);
  CHECK_EQ(frames.size(), 7U);  // ping, ble, 3x hid, wipe, pair
  CHECK(frames[0].t_ms - t_on >= knd::hw::kCommsBootDelayMs);  // 250 ms boot wait
  CHECK_EQ(frames[0].cmd, 0x01);
  CHECK_EQ(frames[0].payload.size(), 4U);
  CHECK_EQ(frames[0].payload[0], 7);
  CHECK_EQ(frames[1].cmd, 0x10);
  CHECK_EQ(frames[1].payload[0], 2);
  CHECK_EQ(frames[2].payload[0], 119);
  CHECK_EQ(frames[2].payload.size(), 239U);
  CHECK_EQ(frames[4].payload[0], 62);
  for (int i = 3; i <= 4; ++i) {
    CHECK(frames[i].t_ms - frames[i - 1].t_ms >= knd::hw::kCommsPacketPacingMs);  // 15 ms
  }
  CHECK_EQ(frames[5].cmd, 0x30);
  const std::uint8_t magic[4] = {0xEF, 0xBE, 0xAD, 0xDE};
  CHECK_MEM(frames[5].payload.data(), magic, 4);
  CHECK_EQ(frames[6].cmd, 0x12);
  CHECK_EQ(frames[6].payload.size(), 7U);
  CHECK_MEM(frames[6].payload.data() + 1, pk, 6);
}

void autotype_entry() {
  Rig r;
  r.link.power_up(true);
  EntryPlaintext e{};
  e.entry_flags = kFlagOccupied | kFlagTypeUsername | kFlagAppendEnter;
  std::memcpy(e.password, "Pa$$w0rd~1234567890123456789", 28);  // full 28 chars, no NUL
  CHECK(r.link.type_entry(e, "me@x.io") == Status::kOk);
  int crc_err = 0;
  auto frames = decode(r.uart, &crc_err);
  CHECK_EQ(frames.size(), 1U);
  const auto& p = frames[0].payload;
  CHECK_EQ(p[0], 7 + 1 + 28 + 1);
  CHECK_EQ(p[1 + 2 * 0], 0x00);  // 'm'
  CHECK_EQ(p[2 + 2 * 0], 0x10);
  CHECK_EQ(p[1 + 2 * 2], 0x02);  // '@' = Shift+2
  CHECK_EQ(p[2 + 2 * 2], 0x1F);
  CHECK_EQ(p[2 + 2 * 7], kHidKeyTab);
  CHECK_EQ(p[1 + 2 * 8], 0x02);  // 'P' shifted
  CHECK_EQ(p[2 + 2 * 36], kHidKeyEnter);

  // Only the caller's text counts: whatever username[] holds is not looked at.
  e.username[0] = 0xFF;
  e.username[1] = 5;
  e.entry_flags = kFlagOccupied | kFlagTypeUsername;
  std::memset(e.password, 0, sizeof(e.password));
  std::strcpy(e.password, "x");
  r.uart.bytes.clear();
  r.uart.times.clear();
  CHECK(r.link.type_entry(e, "bob") == Status::kOk);
  frames = decode(r.uart, &crc_err);
  CHECK_EQ(frames.size(), 1U);
  CHECK(typed_text(frames[0]) == "bob\tx");

  // Unsupported character: nothing is typed at all.
  e.entry_flags = kFlagOccupied;
  std::strcpy(e.password, "caf\xC3\xA9");
  const std::size_t before = r.uart.bytes.size();
  CHECK(r.link.type_entry(e, nullptr) == Status::kInvalidArgument);
  CHECK_EQ(r.uart.bytes.size(), before);
  CHECK_EQ(crc_err, 0);
  r.link.power_down();
  CHECK_EQ(r.gpio.invariant2_violations, 0);
  CHECK(!r.gpio.state(knd::board::kUsbEn).level);
}

// The longest entry there is: 47 + TAB + 28 + ENTER = 77 keystrokes.
constexpr char kMail47[] = "firstname.lastname+orders@mail.example-shop.org";
constexpr char kPass28[] = "Aa1!Bb2@Cc3#Dd4$Ee5%Ff6^Gg7&";
static_assert(sizeof(kMail47) - 1U == kMaxUserChars, "test e-mail must be 47 characters");
static_assert(sizeof(kPass28) - 1U == kMaxPasswordChars, "test password must be 28 characters");

EntryPlaintext account(const char* password, std::uint16_t flags) {
  EntryPlaintext e{};
  e.entry_flags = static_cast<std::uint16_t>(kFlagOccupied | flags);
  std::memcpy(e.password, password, std::strlen(password));  // a full 28 has no NUL
  return e;
}

void longest_entry() {
  Rig r;
  r.link.power_up(true);
  EntryPlaintext e = account(kPass28, kFlagTypeUsername | kFlagAppendEnter);
  // What follows a full password must not be typed along with it.
  std::memset(e.totp_seed, 'Z', sizeof(e.totp_seed));
  const std::string want = std::string(kMail47) + "\t" + kPass28 + "\n";
  CHECK_EQ(want.size(), 77U);
  CHECK(r.link.type_entry(e, kMail47) == Status::kOk);
  CHECK(r.link.type_entry(e, kMail47) == Status::kOk);  // AGAIN
  int crc_err = 0;
  const auto frames = decode(r.uart, &crc_err);
  CHECK_EQ(crc_err, 0);
  CHECK_EQ(frames.size(), 2U);  // one frame per entry, so one CRC covers all of it
  for (const auto& f : frames) {
    CHECK_EQ(f.cmd, 0x20);
    CHECK_EQ(f.payload.size(), 1U + 2U * 77U);
    CHECK_EQ(f.payload[0], 77);
    CHECK(typed_text(f) == want);
  }
  CHECK_EQ(r.uart.bytes.size(), 2U * 161U);
  CHECK(frames[1].t_ms - frames[0].t_ms >= knd::hw::kCommsPacketPacingMs);

  // Same entry without the two flags: just the 28 password characters.
  e = account(kPass28, 0);
  r.uart.bytes.clear();
  r.uart.times.clear();
  CHECK(r.link.type_entry(e, nullptr) == Status::kOk);
  const auto plain = decode(r.uart, &crc_err);
  CHECK_EQ(plain.size(), 1U);
  CHECK(typed_text(plain[0]) == kPass28);
}

void username_rules() {
  Rig r;
  r.link.power_up(true);
  const std::size_t before = r.uart.bytes.size();
  const auto refused = [&](const EntryPlaintext& e, const char* user) {
    return r.link.type_entry(e, user) == Status::kInvalidArgument && r.uart.bytes.size() == before;
  };
  EntryPlaintext e = account("x", kFlagTypeUsername | kFlagAppendEnter);
  std::strcpy(reinterpret_cast<char*>(e.username), "inline");  // never a stand-in for a missing one
  CHECK(refused(e, nullptr));
  CHECK(refused(e, ""));
  const std::string mail48 = std::string("x") + kMail47;
  CHECK(refused(e, mail48.c_str()));
  // Reads no further than it must to know the text is too long (ASan checks).
  const std::vector<char> endless(kMaxUserChars + 1U, 'a');
  CHECK(refused(e, endless.data()));
  // One character that cannot be typed, first, last and in the middle.
  CHECK(refused(e, "\xC3\xA9milie@x.io"));
  CHECK(refused(e, "me@caf\xC3\xA9.io"));
  std::string bad_last = kMail47;
  bad_last.back() = '\x7F';
  CHECK(refused(e, bad_last.c_str()));
  // A good username does not go out ahead of a password that cannot be typed.
  CHECK(refused(account("caf\xC3\xA9", kFlagTypeUsername), kMail47));

  // Without the flag the username does not matter, whatever it is.
  e = account("x", 0);
  std::string want;
  for (const char* user : {static_cast<const char*>(nullptr), "", "me@x.io", mail48.c_str(), "caf\xC3\xA9"}) {
    CHECK(r.link.type_entry(e, user) == Status::kOk);
    want += "x";
  }
  int crc_err = 0;
  std::string got;
  for (const auto& f : decode(r.uart, &crc_err)) got += typed_text(f);
  CHECK(got == want);
  CHECK_EQ(crc_err, 0);
}

void entries_without_password() {
  Rig r;
  r.link.power_up(true);
  const std::size_t before = r.uart.bytes.size();
  // Every record below has typable characters where a password would be, so
  // only the check of what the record is can stop them.
  EntryPlaintext card = account("me@x.io", kFlagUserCard);
  card.username[0] = kUserCardMark;
  const EntryPlaintext long_key = account("ABCDEFGHIJKLMNOPQRSTUVWXYZ23", kFlagHasTotp | kFlagLongTotp);
  EntryPlaintext short_key = account("", kFlagHasTotp);
  std::memset(short_key.totp_seed, 'K', sizeof(short_key.totp_seed));
  const EntryPlaintext empty = account("", 0);
  const EntryPlaintext records[] = {card, long_key, short_key, empty};
  for (const EntryPlaintext& rec : records) {
    for (const unsigned extra : {0U, static_cast<unsigned>(kFlagAppendEnter), static_cast<unsigned>(kFlagTypeUsername),
                                 static_cast<unsigned>(kFlagTypeUsername | kFlagAppendEnter)}) {
      EntryPlaintext e = rec;
      e.entry_flags = static_cast<std::uint16_t>(e.entry_flags | extra);
      CHECK(r.link.type_entry(e, "me@x.io") == Status::kInvalidArgument);
      CHECK(r.link.type_entry(e, nullptr) == Status::kInvalidArgument);
    }
  }
  CHECK_EQ(r.uart.bytes.size(), before);
  // A short 2FA key next to a password is a normal account.
  EntryPlaintext both = account("x", kFlagHasTotp);
  std::memset(both.totp_seed, 'K', sizeof(both.totp_seed));
  CHECK(r.link.type_entry(both, nullptr) == Status::kOk);
  int crc_err = 0;
  const auto frames = decode(r.uart, &crc_err);
  CHECK_EQ(frames.size(), 1U);
  CHECK(typed_text(frames[0]) == "x");
}

void passkey_distribution() {
  sim::SimTrng trng;
  int counts[10] = {};
  for (int i = 0; i < 2000; ++i) {
    char pk[6];
    CHECK(make_passkey(trng, pk));
    for (char c : pk) {
      CHECK(c >= '0' && c <= '9');
      ++counts[c - '0'];
    }
  }
  for (int c : counts) CHECK(c > 1000 && c < 1400);  // 12000 digits, ~1200 each
  trng.fail = true;
  char pk[6];
  CHECK(!make_passkey(trng, pk));
}
}  // namespace

int main() {
  frame_encoding();
  safe_pins_and_ir_gate();
  session_sequencing_and_pacing();
  autotype_entry();
  longest_entry();
  username_rules();
  entries_without_password();
  passkey_distribution();
  return check::finish("test_comms");
}
