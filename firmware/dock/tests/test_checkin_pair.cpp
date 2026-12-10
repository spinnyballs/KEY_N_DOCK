// Pairing (Key offers key id + K_DOCK in docking mode, user confirms on the
// Dock, up to 2 Keys), Dead-Man check-in responses, and setting the clock over USB.
#include <cstring>

#include "check.hpp"
#include "key_sim.hpp"
#include "sim_dock.hpp"

using namespace knd::dock;

namespace {

ksim::Bytes offer(const std::uint8_t id[8], const std::uint8_t k[32]) {
  std::uint8_t p[40];
  std::memcpy(p, id, 8);
  std::memcpy(p + 8, k, 32);
  return ksim::frame(DraftLayoutV0::kTypePairOffer, 0, 0, p, 40);
}
ksim::Bytes checkin_req(const std::uint8_t nonce[16]) { return ksim::frame(0x10, 0, 0, nonce, 16); }

bool starts_with(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

void pairing_two_keys() {
  dsim::Rig r;
  CHECK(r.disp.l2 == "KEYS PAIRED 0/2");
  std::uint8_t idA[8] = {0xA}, idB[8] = {0xB}, idC[8] = {0xC};
  std::uint8_t kA[32], kA2[32], kB[32], kC[32];
  std::memset(kA, 0xA1, 32);
  std::memset(kA2, 0xA2, 32);
  std::memset(kB, 0xB1, 32);
  std::memset(kC, 0xC1, 32);

  // Key A: prompt shows fingerprint(SHA-256(K_DOCK)); nothing stored before OK.
  r.feed(offer(idA, kA));
  CHECK(r.app->mode() == DockApp::Mode::kConfirmPair);
  std::uint8_t h[32];
  knd::crypto::sha256(kA, 32, h);
  char fp[8];
  fingerprint(h, fp);
  CHECK(r.disp.l1 == std::string("PAIR ") + fp);
  CHECK(r.disp.l2 == "PAIR AS KEY 1? OK");
  CHECK_EQ(r.app->config().paired_count(), 0U);
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK_EQ(r.app->config().paired_count(), 1U);
  CHECK(r.disp.l2 == "AS KEY 1 (1/2)");
  r.feed(offer(idA, kA));  // the Key keeps offering while docked: not asked again
  CHECK(r.app->mode() == DockApp::Mode::kIdle);

  // Key B (a backup Key of the same vault) takes slot 2.
  r.advance(DockApp::kKeyGoneMs + 10);
  r.feed(offer(idB, kB));
  CHECK(r.disp.l2 == "PAIR AS KEY 2? OK");
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK_EQ(r.app->config().paired_count(), 2U);
  r.reboot();
  CHECK(r.disp.l2 == "KEYS PAIRED 2/2");

  // Key A re-pairs with a new K_DOCK: replaces its own slot only.
  r.feed(offer(idA, kA2));
  CHECK(r.disp.l2 == "RE-PAIR KEY 1? OK");
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK_MEM(r.app->config().slot(0).k_dock, kA2, 32);
  CHECK_MEM(r.app->config().slot(1).k_dock, kB, 32);

  // A third Key: the Dock is full (limit 2), the user picks which to replace.
  r.advance(DockApp::kKeyGoneMs + 10);
  r.feed(offer(idC, kC));
  CHECK(r.disp.l2 == "REPLACE KEY 1? OK");
  r.app->on_ui(UiEvent::kNext, r.now);
  CHECK(r.disp.l2 == "REPLACE KEY 2? OK");
  r.app->on_ui(UiEvent::kCancel, r.now);  // declined: B stays, C not asked again while docked
  CHECK_MEM(r.app->config().slot(1).k_dock, kB, 32);
  r.feed(offer(idC, kC));
  CHECK(r.app->mode() == DockApp::Mode::kIdle);
  r.advance(DockApp::kKeyGoneMs + 10);
  r.feed(offer(idC, kC));
  r.app->on_ui(UiEvent::kPrev, r.now);  // -> slot 2
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK_EQ(r.app->config().paired_count(), 2U);
  CHECK_EQ(r.app->config().find(idB), -1);
  CHECK_EQ(r.app->config().find(idC), 1);
  CHECK_MEM(r.app->config().slot(0).k_dock, kA2, 32);
}

IrFrame parse(const ksim::Bytes& b) {
  IrParser p;
  IrFrame f{};
  bool ok = false;
  for (auto x : b) ok = p.feed(x, f) || ok;
  CHECK(ok);
  return f;
}

void checkin() {
  dsim::Rig r;
  std::uint8_t nonce[16];
  for (int i = 0; i < 16; ++i) nonce[i] = static_cast<std::uint8_t>(0xA0 + i);
  r.feed(checkin_req(nonce));  // unpaired: no answer
  CHECK(r.tx.frames.empty());
  CHECK(r.disp.l2 == "DOCK NOT PAIRED");

  std::uint8_t id1[8] = {1}, id2[8] = {2};
  std::uint8_t k1[32], k2[32];
  std::memset(k1, 0x77, 32);
  std::memset(k2, 0x88, 32);
  r.feed(offer(id1, k1));
  r.app->on_ui(UiEvent::kConfirm, r.now);

  r.rtc.valid = false;  // clock not set: no answer rather than a made-up time
  r.feed(checkin_req(nonce));
  CHECK(r.tx.frames.empty());
  CHECK(r.disp.l2 == "CLOCK NOT SET");

  r.rtc.valid = true;
  r.rtc.t = 0x0000000123456789ULL;
  r.feed(checkin_req(nonce));
  CHECK_EQ(r.tx.frames.size(), 1U);
  std::uint8_t msg[24];
  std::memcpy(msg, nonce, 16);
  put64(msg + 16, r.rtc.t);
  std::uint8_t mac1[32], mac2[32];
  knd::crypto::hmac_sha256(k1, 32, msg, 24, mac1);
  knd::crypto::hmac_sha256(k2, 32, msg, 24, mac2);
  IrFrame f = parse(r.tx.frames[0]);
  CHECK_EQ(f.type, 0x11);
  CHECK_EQ(f.len, 40);
  CHECK_MEM(f.payload + 8, mac1, 32);
  CHECK_EQ(get32(f.payload), 0x23456789U);
  CHECK_EQ(get32(f.payload + 4), 0x1U);

  // Two paired Keys: one answer per Key.
  r.advance(DockApp::kKeyGoneMs + 10);
  r.feed(offer(id2, k2));
  r.app->on_ui(UiEvent::kConfirm, r.now);
  r.tx.frames.clear();
  r.feed(checkin_req(nonce));
  CHECK_EQ(r.tx.frames.size(), 2U);
  CHECK_MEM(parse(r.tx.frames[0]).payload + 8, mac1, 32);
  CHECK_MEM(parse(r.tx.frames[1]).payload + 8, mac2, 32);

  // Check-in works while a backup is mid-way, and doesn't disturb it.
  ksim::Exporter e(ksim::make_image(1), 1);
  for (std::uint32_t i = 0; i < 20; ++i) r.feed(e.frame_k(i));
  r.feed(checkin_req(nonce));
  for (std::uint32_t i = 20; i < 40; ++i) r.feed(e.frame_k(i));
  CHECK_EQ(r.app->checkins_answered(), 3U);
  CHECK_EQ(r.app->staging().received(), 39);
}

void usb_clock() {
  dsim::Rig r;
  r.rtc.valid = false;
  r.app->on_usb_line("TIME?", r.now);
  CHECK(r.usb.last() == "TIME UNSET");
  r.app->on_usb_line("TIME abc", r.now);
  CHECK(starts_with(r.usb.last(), "ERR SYNTAX"));
  r.app->on_usb_line("TIME 1700000000", r.now);  // 2023: before kClockMin
  CHECK(r.usb.last() == "ERR RANGE");
  r.app->on_usb_line("TIME 99999999999999999999999", r.now);
  CHECK(starts_with(r.usb.last(), "ERR SYNTAX"));

  // Clock not running: always confirm on the Dock, with the date shown.
  r.app->on_usb_line("TIME 1796874540", r.now);  // 2026-12-10 03:49:00 UTC
  CHECK(r.usb.last() == "CONFIRM ON DOCK");
  CHECK(r.app->mode() == DockApp::Mode::kConfirmClock);
  CHECK(r.disp.l2 == "2026-12-10 03:49");
  CHECK_EQ(r.rtc.sets, 0U);
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK_EQ(r.rtc.sets, 1U);
  CHECK_EQ(r.rtc.t, 1796874540U);
  CHECK(r.usb.last() == "OK");
  r.app->on_usb_line("TIME?\r", r.now);
  CHECK(r.usb.last() == "TIME 1796874540");

  // Small drift correction (<= 10 min) is applied without asking.
  r.app->on_usb_line("TIME 1796874900", r.now);
  CHECK(r.usb.last() == "OK");
  CHECK_EQ(r.rtc.sets, 2U);
  // A big jump asks; declining or timing out leaves the clock alone.
  r.app->on_usb_line("TIME 1830000000", r.now);
  CHECK(r.usb.last() == "CONFIRM ON DOCK");
  r.app->on_ui(UiEvent::kCancel, r.now);
  CHECK(r.usb.last() == "CANCELLED");
  CHECK_EQ(r.rtc.t, 1796874900U);
  r.app->on_usb_line("TIME 1830000000", r.now);
  r.advance(DockApp::kClockPromptMs + 10);
  CHECK(r.app->mode() == DockApp::Mode::kIdle);
  CHECK(r.usb.last() == "CANCELLED");
  CHECK_EQ(r.rtc.sets, 2U);
  // Busy with another prompt.
  std::uint8_t id[8] = {1}, k[32] = {2};
  r.feed(offer(id, k));
  r.app->on_usb_line("TIME 1830000000", r.now);
  CHECK(r.usb.last() == "ERR BUSY");
}

}  // namespace

int main() {
  pairing_two_keys();
  checkin();
  usb_clock();
  return check::finish("dock_test_checkin_pair");
}
