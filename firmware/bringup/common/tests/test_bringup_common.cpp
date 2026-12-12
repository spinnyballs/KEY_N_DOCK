// Host tests for the bring-up shell and the IR calibration codec.
#include <cstring>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/bringup/ir_cal.hpp"
#include "knd/bringup/shell.hpp"
#include "knd/protocols.hpp"
#include "knd/vault/ir_link.hpp"

using namespace knd::bringup;

namespace {
std::vector<std::string> g_out;
void out(const char* l) { g_out.emplace_back(l); }
std::uint32_t g_led = 0;
bool g_led_called = false;
void cmd_led(const Args& a) {
  g_led_called = true;
  if (!a.u32(1, g_led)) out("ERR");
}
const Command kCmds[] = {{"led", "<0|1>: LED", cmd_led}};

void shell_basics() {
  Shell sh(kCmds, 1, out);
  for (char c : std::string("  led   0x1F \r\n")) sh.feed(c);
  CHECK(g_led_called && g_led == 31U);
  g_out.clear();
  for (char c : std::string("nope\n")) sh.feed(c);
  CHECK(g_out.size() == 1U && g_out[0].rfind("ERR", 0) == 0);
  g_out.clear();
  for (char c : std::string("help\n")) sh.feed(c);
  CHECK(g_out.size() == 1U && g_out[0].find("led") != std::string::npos);
  std::uint32_t v = 0;
  CHECK(Shell::parse_u32("4294967295", v) && v == 0xFFFFFFFFU);
  CHECK(!Shell::parse_u32("4294967296", v));
  CHECK(!Shell::parse_u32("12a", v));
  CHECK(!Shell::parse_u32("0x", v));
  // Backspace edits the line.
  g_led_called = false;
  for (char c : std::string("led 9\b7\n")) sh.feed(c);
  CHECK(g_led == 7U);
}

void selftest_summary() {
  g_out.clear();
  SelfTest t(out);
  t.result("i2c", true, "3 devices");
  t.result("rtc", false, "no ACK");
  t.skip("atecc", "not fitted");
  CHECK(!t.summary());
  CHECK(g_out.back() == "SELFTEST FAIL 1 of 2 failed: rtc");
  g_out.clear();
  SelfTest ok(out);
  ok.result("a", true);
  CHECK(ok.summary() && g_out.back() == "SELFTEST PASS 1/1");
}

void prbs_and_frames() {
  // PRBS-9 has period 511 bits and the frame payload continues the stream.
  std::uint8_t a[kTestPayload], b[kTestPayload];
  test_payload(0, a);
  Prbs9 p;
  bool same = true;
  for (std::size_t i = 0; i < kTestPayload; ++i) same = same && p.next_byte() == a[i];
  CHECK(same);
  test_payload(1, b);
  CHECK(std::memcmp(a, b, kTestPayload) != 0);

  // A test frame is a valid IR frame for the real parser (type 0x7F).
  std::uint8_t f[kTestFrameBytes];
  CHECK(make_test_frame(5, f) == kTestFrameBytes);
  knd::vault::IrParser parser;
  knd::vault::IrFrame fr{};
  bool got = false;
  for (auto x : f) got = parser.feed(x, fr) || got;
  CHECK(got && static_cast<std::uint8_t>(fr.type) == kTestType && fr.seq == 5U && fr.len == kTestPayload);
}

void rx_counts() {
  IrCalRx rx;
  std::uint8_t f[kTestFrameBytes];
  // Idle junk, 3 clean frames, frame 3 lost, frame 4 with 2 bit errors, frame 5 clean.
  rx.feed(0x00);
  rx.feed(0xD0);
  rx.feed(0x12);
  for (std::uint16_t s = 0; s < 6; ++s) {
    if (s == 3) continue;
    make_test_frame(s, f);
    if (s == 4) {
      f[20] ^= 0x01;
      f[40] ^= 0x80;
    }
    for (auto x : f) rx.feed(x);
  }
  const IrCalStats& st = rx.stats();
  CHECK(st.frames_ok == 4U);
  CHECK(st.frames_bad == 1U);
  CHECK(st.bit_errors == 2U);
  CHECK(st.lost == 1U);
  CHECK(st.junk_bytes == 3U);

  // Corrupted seq: counted as bad, no bit errors, no gap.
  IrCalRx rx2;
  make_test_frame(10, f);
  for (auto x : f) rx2.feed(x);
  make_test_frame(11, f);
  f[3] ^= 0x40;  // seq becomes 75
  for (auto x : f) rx2.feed(x);
  make_test_frame(12, f);
  for (auto x : f) rx2.feed(x);
  CHECK(rx2.stats().frames_ok == 2U && rx2.stats().frames_bad == 1U);
  CHECK(rx2.stats().bit_errors == 0U && rx2.stats().lost == 0U);

  // A real protocol frame passes as "other", not junk.
  IrCalRx rx3;
  std::uint8_t real[80];
  const std::size_t n = knd::vault::encode_ir_frame(knd::proto::IrFrameType::kAck, 7, 0, nullptr, 0, real, sizeof(real));
  for (std::size_t i = 0; i < n; ++i) rx3.feed(real[i]);
  CHECK(rx3.stats().other_frames == 1U && rx3.stats().frames_bad == 0U);

  char line[128];
  format_csv(line, sizeof(line), 12, 9600, st, 3);
  CHECK(std::string(line) == "12,9600,4,1,2,3,3,1");
  CHECK(ber_ppm(st) == 2U * 1000000U / (5U * 512U));
}
}  // namespace

int main() {
  shell_basics();
  selftest_summary();
  prbs_and_frames();
  rx_counts();
  return check::finish("bringup_test_common");
}
