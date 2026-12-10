// Dock app: Backup Export receive -> staging -> microSD, incl. interruptions.
#include <cstring>

#include "check.hpp"
#include "key_sim.hpp"
#include "sim_dock.hpp"

using namespace knd::dock;
using Mode = DockApp::Mode;

namespace {

// Streams Key loop frames k = from..to-1 (mod loop length), 10 ms apart.
void stream(dsim::Rig& r, const ksim::Exporter& e, std::uint32_t from, std::uint32_t to) {
  for (std::uint32_t k = from; k < to; ++k) {
    r.feed(e.frame_k(k % e.loop_len()));
    r.advance(10);
  }
}

bool starts_with(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

void full_backup_late_join() {
  dsim::Rig r;
  CHECK(r.disp.l1 == "DOCK READY");
  ksim::Exporter e(ksim::make_image(1), 7);
  // Dock hears the loop from the middle: chunks before the first HELLO are ignored.
  stream(r, e, 600, 600 + 2 * e.loop_len());
  char fp[8];
  fingerprint(e.sha, fp);
  CHECK(r.disp.l1 == std::string("SAVED ") + fp);
  CHECK(!r.app->staging().active());  // cleared after the verified save
  char name[hal::IFileStore::kMaxName];
  snapshot_name(7, e.sha, name);
  CHECK(r.sd.files.count(name) == 1U);
  CHECK(r.sd.files[name] == e.img);
  // The Key keeps looping: nothing is restaged or rewritten.
  const unsigned erases = r.nor.erases;
  stream(r, e, 0, e.loop_len());
  CHECK_EQ(r.nor.erases, erases);
  CHECK_EQ(r.sd.files.size(), 1U);
  // After a reboot the Dock sees the file on the card and doesn't restage.
  r.reboot();
  stream(r, e, 0, 3);
  CHECK_EQ(r.nor.erases, erases);
  CHECK(r.disp.l2 == "ALREADY ON microSD");
  CHECK(r.tx.frames.empty());  // Backup Export is 1-way: the Dock never answers it
}

void noisy_link() {
  dsim::Rig r;
  ksim::Exporter e(ksim::make_image(2), 8);
  // Every 7th frame has a flipped bit; CRC drops it and the next loop fills the gap.
  for (std::uint32_t k = 0; k < 3 * e.loop_len(); ++k) {
    ksim::Bytes f = e.frame_k(k % e.loop_len());
    if (k % 7U == 3U) f[f.size() / 2] ^= 0x10U;
    r.feed(f);
    r.advance(10);
  }
  CHECK(starts_with(r.disp.l1, "SAVED"));
  CHECK_EQ(r.sd.files.size(), 1U);
}

void lifted_and_power_cut_resume() {
  dsim::Rig r;
  ksim::Exporter e(ksim::make_image(3), 9);
  stream(r, e, 0, 400);
  CHECK_EQ(r.app->staging().received(), 399);
  r.advance(DockApp::kKeyGoneMs + 10);  // Key lifted
  r.reboot();                            // and the Dock lost power
  CHECK(r.app->staging().active());
  CHECK_EQ(r.app->staging().received(), 399);
  CHECK(starts_with(r.disp.l1, "RX"));
  const unsigned erases = r.nor.erases;
  stream(r, e, 0, e.loop_len());  // Key docked again, same backup: resume
  CHECK_EQ(r.nor.erases, erases + 1U);  // only the clear() after the save, no restaging
  CHECK(starts_with(r.disp.l1, "SAVED"));
}

void different_backup_needs_confirm() {
  dsim::Rig r;
  ksim::Exporter a(ksim::make_image(4), 10);
  ksim::Exporter b(ksim::make_image(5), 11);
  stream(r, a, 0, 300);
  CHECK_EQ(r.app->staging().received(), 299);
  // A different backup arrives: the partial one is kept until the user says so.
  stream(r, b, 0, 50);
  CHECK(r.app->mode() == Mode::kConfirmOverwrite);
  CHECK(starts_with(r.disp.l1, "NEW"));
  CHECK_MEM(r.app->staging().info().sha256, a.sha, 32);
  CHECK_EQ(r.app->staging().received(), 299);  // b's chunks were not stored
  // Decline: keep a; b is not asked about again while the Key stays docked.
  r.app->on_ui(UiEvent::kCancel, r.now);
  CHECK(r.app->mode() == Mode::kIdle);
  stream(r, b, 0, b.loop_len());
  CHECK(r.app->mode() == Mode::kIdle);
  CHECK_MEM(r.app->staging().info().sha256, a.sha, 32);
  CHECK_EQ(r.app->staging().received(), 299);
  // Lift and re-dock: asked again; prompt expires if the Key is lifted.
  r.advance(DockApp::kKeyGoneMs + 10);
  stream(r, b, 0, 2);
  CHECK(r.app->mode() == Mode::kConfirmOverwrite);
  r.advance(DockApp::kKeyGoneMs + 10);
  CHECK(r.app->mode() == Mode::kIdle);
  CHECK_EQ(r.app->staging().received(), 299);
  // Confirm: b replaces a.
  stream(r, b, 0, 2);
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK_MEM(r.app->staging().info().sha256, b.sha, 32);
  stream(r, b, 2, 2 + 2 * b.loop_len());
  CHECK(starts_with(r.disp.l1, "SAVED"));
  CHECK_EQ(r.sd.files.size(), 1U);
}

void no_card_then_card() {
  dsim::Rig r;
  r.sd.present = false;
  ksim::Exporter e(ksim::make_image(6), 12);
  stream(r, e, 0, e.loop_len() + 1);
  CHECK(r.app->staging().complete());
  CHECK(r.disp.l2 == "INSERT microSD");
  // Lift the Key and power cycle: the complete backup is still in flash.
  r.advance(DockApp::kKeyGoneMs + 10);
  r.reboot();
  CHECK(r.app->staging().complete());
  r.sd.present = true;
  r.advance(DockApp::kSaveRetryMs + 1);
  CHECK(starts_with(r.disp.l1, "SAVED"));
  CHECK(!r.app->staging().active());
  CHECK_EQ(r.sd.files.size(), 1U);
}

void bad_card_retries() {
  dsim::Rig r;
  r.sd.corrupt_on_close = true;
  ksim::Exporter e(ksim::make_image(7), 13);
  stream(r, e, 0, e.loop_len() + 1);
  CHECK(r.app->staging().complete());
  CHECK(r.disp.l2 == "SD ERROR RETRYING");
  CHECK(r.sd.files.empty());
  r.sd.corrupt_on_close = false;
  r.advance(DockApp::kSaveRetryMs + 1);
  CHECK(starts_with(r.disp.l1, "SAVED"));
}

void wrong_size_ignored() {
  dsim::Rig r;
  ksim::Bytes small(1000, 0xAB);
  ksim::Exporter e(small, 1);
  stream(r, e, 0, 2 * e.loop_len());
  CHECK(!r.app->staging().active());
  CHECK(r.sd.files.empty());
}

}  // namespace

int main() {
  full_backup_late_join();
  noisy_link();
  lifted_and_power_cut_resume();
  different_backup_needs_confirm();
  no_card_then_card();
  bad_card_retries();
  wrong_size_ignored();
  return check::finish("dock_test_backup");
}
