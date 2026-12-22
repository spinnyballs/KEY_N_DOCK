#include <cstring>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/hw_config.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "knd/vault/comms_link.hpp"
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
  std::strcpy(reinterpret_cast<char*>(e.username), "me@x.io");
  std::memcpy(e.password, "Pa$$w0rd~1234567890123456789", 28);  // full 28 chars, no NUL
  CHECK(r.link.type_entry(e, nullptr, 0) == Status::kOk);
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

  // Preset username.
  const char* presets[] = {"alice", "bob"};
  e.username[0] = 0xFF;
  e.username[1] = 1;
  e.entry_flags = kFlagOccupied | kFlagTypeUsername;
  std::memset(e.password, 0, sizeof(e.password));
  std::strcpy(e.password, "x");
  r.uart.bytes.clear();
  r.uart.times.clear();
  CHECK(r.link.type_entry(e, presets, 2) == Status::kOk);
  frames = decode(r.uart, &crc_err);
  CHECK_EQ(frames[0].payload[0], 3 + 1 + 1);
  e.username[1] = 5;
  CHECK(r.link.type_entry(e, presets, 2) == Status::kInvalidArgument);

  // Unsupported character: nothing is typed at all.
  e.entry_flags = kFlagOccupied;
  std::strcpy(e.password, "caf\xC3\xA9");
  const std::size_t before = r.uart.bytes.size();
  CHECK(r.link.type_entry(e, nullptr, 0) == Status::kInvalidArgument);
  CHECK_EQ(r.uart.bytes.size(), before);
  r.link.power_down();
  CHECK_EQ(r.gpio.invariant2_violations, 0);
  CHECK(!r.gpio.state(knd::board::kUsbEn).level);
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
  passkey_distribution();
  return check::finish("test_comms");
}
