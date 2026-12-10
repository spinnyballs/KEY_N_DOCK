// Pairing (Key offers K_DOCK in docking mode, user confirms on the Dock) and
// Dead-Man check-in responses.
#include <cstring>

#include "check.hpp"
#include "key_sim.hpp"
#include "sim_dock.hpp"

using namespace knd::dock;

namespace {

ksim::Bytes offer(const std::uint8_t k[32]) {
  return ksim::frame(DraftLayoutV0::kTypePairOffer, 0, 0, k, 32);
}
ksim::Bytes checkin_req(const std::uint8_t nonce[16]) { return ksim::frame(0x10, 0, 0, nonce, 16); }

bool starts_with(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

void pairing() {
  dsim::Rig r;
  CHECK(r.disp.l2 == "NOT PAIRED");
  std::uint8_t k[32];
  for (int i = 0; i < 32; ++i) k[i] = static_cast<std::uint8_t>(i * 7 + 1);
  r.feed(offer(k));
  CHECK(r.app->mode() == DockApp::Mode::kConfirmPair);
  std::uint8_t h[32];
  knd::crypto::sha256(k, 32, h);
  char fp[8];
  fingerprint(h, fp);
  CHECK(r.disp.l1 == std::string("PAIR ") + fp);
  CHECK(!r.app->config().paired());  // nothing stored before the user confirms
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK(r.app->config().paired());
  CHECK(starts_with(r.disp.l1, "PAIRED"));
  // The Key keeps offering while docked: the same key is not asked again.
  r.feed(offer(k));
  CHECK(r.app->mode() == DockApp::Mode::kIdle);
  r.reboot();
  CHECK(r.app->config().paired());
  CHECK_MEM(r.app->config().k_dock(), k, 32);

  // A different key (another Key, or a re-pair) needs confirmation to replace.
  std::uint8_t k2[32];
  std::memset(k2, 0x5A, 32);
  r.feed(offer(k2));
  CHECK(r.disp.l2 == "REPLACE? HOLD=YES");
  r.app->on_ui(UiEvent::kCancel, r.now);
  CHECK_MEM(r.app->config().k_dock(), k, 32);
  r.feed(offer(k2));  // declined: not asked again while docked
  CHECK(r.app->mode() == DockApp::Mode::kIdle);
  r.advance(DockApp::kKeyGoneMs + 10);
  r.feed(offer(k2));
  CHECK(r.app->mode() == DockApp::Mode::kConfirmPair);
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK_MEM(r.app->config().k_dock(), k2, 32);
}

void checkin() {
  dsim::Rig r;
  std::uint8_t nonce[16];
  for (int i = 0; i < 16; ++i) nonce[i] = static_cast<std::uint8_t>(0xA0 + i);
  // Unpaired: no answer.
  r.feed(checkin_req(nonce));
  CHECK(r.tx.frames.empty());
  CHECK(r.disp.l2 == "DOCK NOT PAIRED");

  std::uint8_t k[32];
  std::memset(k, 0x77, 32);
  r.feed(offer(k));
  r.app->on_ui(UiEvent::kConfirm, r.now);

  // Clock not set / lost power: no answer rather than a made-up time.
  r.rtc.valid = false;
  r.feed(checkin_req(nonce));
  CHECK(r.tx.frames.empty());
  CHECK(r.disp.l2 == "CLOCK NOT SET");

  r.rtc.valid = true;
  r.rtc.t = 0x0000000123456789ULL;
  r.feed(checkin_req(nonce));
  CHECK_EQ(r.tx.frames.size(), 1U);
  CHECK_EQ(r.app->checkins_answered(), 1U);
  IrParser p;
  IrFrame f{};
  bool ok = false;
  for (auto b : r.tx.frames[0]) ok = p.feed(b, f) || ok;
  CHECK(ok);
  CHECK_EQ(f.type, 0x11);
  CHECK_EQ(f.len, 40);
  std::uint8_t msg[24];
  std::memcpy(msg, nonce, 16);
  put64(msg + 16, r.rtc.t);
  std::uint8_t mac[32];
  knd::crypto::hmac_sha256(k, 32, msg, 24, mac);
  CHECK_MEM(f.payload + 8, mac, 32);
  CHECK_EQ(get32(f.payload), 0x23456789U);
  CHECK_EQ(get32(f.payload + 4), 0x1U);
  // Check-in works while a backup is mid-way, and doesn't disturb it.
  ksim::Exporter e(ksim::make_image(1), 1);
  for (std::uint32_t i = 0; i < 20; ++i) r.feed(e.frame_k(i));
  r.feed(checkin_req(nonce));
  for (std::uint32_t i = 20; i < 40; ++i) r.feed(e.frame_k(i));
  CHECK_EQ(r.app->checkins_answered(), 2U);
  CHECK_EQ(r.app->staging().received(), 39);
}

}  // namespace

int main() {
  pairing();
  checkin();
  return check::finish("dock_test_checkin_pair");
}
