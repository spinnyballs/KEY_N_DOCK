// Restore sender (stop-and-wait) and the Dock's Restore menu.
#include <cstring>

#include "check.hpp"
#include "knd/ir_tuning.hpp"
#include "key_sim.hpp"
#include "sim_dock.hpp"

using namespace knd::dock;

namespace {

// Key side of Restore for tests: parses Dock frames, rebuilds the file and
// answers ACK/NACK. `drop_every` loses every Nth Dock frame, `nack_every`
// NACKs every Nth chunk the first time it arrives.
struct KeyRx {
  IrParser parser;
  ksim::Bytes file = ksim::Bytes(kVaultEncBytes, 0);
  std::vector<bool> got = std::vector<bool>(kVaultEncChunks, false);
  bool hello = false;
  HelloInfo info{};
  unsigned seen = 0;
  unsigned drop_every = 0;
  unsigned nack_every = 0;
  bool silent = false;
  std::vector<bool> nacked = std::vector<bool>(kVaultEncChunks, false);

  // Consumes Dock TX frames and returns the Key's replies.
  std::vector<ksim::Bytes> on_tx(std::vector<ksim::Bytes>& frames) {
    std::vector<ksim::Bytes> replies;
    for (auto& f : frames) {
      ++seen;
      if (silent || (drop_every != 0U && seen % drop_every == 0U)) continue;
      IrFrame fr{};
      for (auto b : f) {
        if (!parser.feed(b, fr)) continue;
        if (fr.type == 0x03) {
          hello = true;
          info.total_bytes = get32(fr.payload);
          info.total_chunks = get16(fr.payload + 4);
          std::memcpy(info.sha256, fr.payload + 6, 32);
          replies.push_back(ksim::frame(0x04, 0xFFFF, 0, nullptr, 0));
        } else if (fr.type == 0x02 && hello) {
          if (nack_every != 0U && fr.seq % nack_every == 0U && !nacked[fr.seq]) {
            nacked[fr.seq] = true;
            replies.push_back(ksim::frame(0x05, fr.seq, 0, nullptr, 0));
            continue;
          }
          std::memcpy(&file[fr.seq * 64U], fr.payload, fr.len);
          got[fr.seq] = true;
          replies.push_back(ksim::frame(0x04, fr.seq, 0, nullptr, 0));
        }
      }
    }
    frames.clear();
    return replies;
  }
};

// Runs the Dock and the Key until the restore ends or `max_ms` passes.
void run(dsim::Rig& r, KeyRx& k, std::uint32_t max_ms) {
  for (std::uint32_t t = 0; t < max_ms && r.app->mode() == DockApp::Mode::kRestoring; t += 10) {
    for (auto& rep : k.on_tx(r.tx.frames)) {
      r.feed(rep);
      // The Dock also sees its own frames reflected back; it must ignore them.
    }
    r.advance(10);
  }
}

std::string put_snapshot(dsim::Rig& r, const ksim::Exporter& e) {
  char name[hal::IFileStore::kMaxName];
  snapshot_name(e.gen, e.sha, name);
  r.sd.files[name] = e.img;
  return name;
}

void restore_clean_and_lossy() {
  for (int mode = 0; mode < 3; ++mode) {
    dsim::Rig r;
    ksim::Exporter old(ksim::make_image(1), 3);
    ksim::Exporter e(ksim::make_image(2), 9);
    put_snapshot(r, old);
    put_snapshot(r, e);
    r.app->on_ui(UiEvent::kNext, r.now);  // open menu
    CHECK(r.app->mode() == DockApp::Mode::kRestoreMenu);
    CHECK(r.disp.l1 == "RESTORE 1/2");
    char fp[8];
    fingerprint(e.sha, fp);
    CHECK(r.disp.l2 == std::string("GEN 9 ") + fp);  // newest first
    r.app->on_ui(UiEvent::kConfirm, r.now);
    r.app->on_ui(UiEvent::kCancel, r.now);  // type the 24 words on the Key
    CHECK(r.app->mode() == DockApp::Mode::kRestoring);
    KeyRx k;
    if (mode == 1) k.drop_every = 5;
    if (mode == 2) k.nack_every = 3;
    // Echo: the Dock's own DATA_CHUNKs reflected into its receiver are ignored.
    if (mode == 0) {
      ksim::Exporter other(ksim::make_image(9), 1);
      r.feed(other.frame_k(0));
      r.feed(other.frame_k(5));
    }
    run(r, k, 1000000);
    CHECK(r.app->mode() == DockApp::Mode::kIdle);
    CHECK(r.app->restore().state() == RestoreSender::State::kDone);
    CHECK(r.disp.l1.rfind("SENT ", 0) == 0 && r.disp.l2 == "SAME CODE ON KEY?");
    CHECK(k.file == e.img);
    CHECK_MEM(k.info.sha256, e.sha, 32);
    if (mode != 0) CHECK(r.app->restore().retries() > 0U);
    CHECK(!r.app->staging().active());
  }
}

void hello_waits_for_key_then_times_out() {
  dsim::Rig r;
  ksim::Exporter e(ksim::make_image(3), 1);
  put_snapshot(r, e);
  r.app->on_ui(UiEvent::kNext, r.now);
  r.app->on_ui(UiEvent::kConfirm, r.now);
  r.app->on_ui(UiEvent::kCancel, r.now);  // type the 24 words on the Key
  KeyRx k;
  k.silent = true;
  run(r, k, RestoreSender::kHelloTimeoutMs - 1000);
  CHECK(r.app->mode() == DockApp::Mode::kRestoring);  // still offering
  CHECK(k.seen > 300U);                                 // HELLO every 150 ms
  run(r, k, 5000);
  CHECK(r.app->mode() == DockApp::Mode::kIdle);
  CHECK(r.disp.l1 == "RESTORE FAILED");
}

void key_goes_silent_mid_restore() {
  dsim::Rig r;
  ksim::Exporter e(ksim::make_image(4), 1);
  put_snapshot(r, e);
  r.app->on_ui(UiEvent::kNext, r.now);
  r.app->on_ui(UiEvent::kConfirm, r.now);
  r.app->on_ui(UiEvent::kCancel, r.now);  // type the 24 words on the Key
  KeyRx k;
  for (int i = 0; i < 100; ++i) {
    for (auto& rep : k.on_tx(r.tx.frames)) r.feed(rep);
    r.advance(10);
  }
  CHECK(r.app->restore().acked() > 10U);
  k.silent = true;
  run(r, k, 20000);
  CHECK(r.app->restore().state() == RestoreSender::State::kFailed);
  CHECK(r.app->mode() == DockApp::Mode::kIdle);
}

void menu_edges() {
  dsim::Rig r;
  r.app->on_ui(UiEvent::kNext, r.now);
  CHECK(r.disp.l1 == "NO BACKUPS");
  r.app->on_ui(UiEvent::kConfirm, r.now);  // nothing to start
  CHECK(r.app->mode() == DockApp::Mode::kRestoreMenu);
  r.app->on_ui(UiEvent::kCancel, r.now);
  CHECK(r.app->mode() == DockApp::Mode::kIdle);

  // A damaged file (bytes don't match the hash in its name) is refused.
  ksim::Exporter e(ksim::make_image(5), 2);
  const std::string name = put_snapshot(r, e);
  r.sd.files[name][1000] ^= 1U;
  r.app->on_ui(UiEvent::kNext, r.now);
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK(r.disp.l1 == "BACKUP DAMAGED");
  CHECK(r.app->mode() == DockApp::Mode::kRestoreMenu);
  CHECK(r.tx.frames.empty());

  // Cancel mid-restore.
  r.sd.files[name][1000] ^= 1U;
  r.app->on_ui(UiEvent::kConfirm, r.now);
  CHECK(r.app->mode() == DockApp::Mode::kWordsChoice);
  r.app->on_ui(UiEvent::kCancel, r.now);  // type the words on the Key
  CHECK(r.app->mode() == DockApp::Mode::kRestoring);
  r.app->on_ui(UiEvent::kCancel, r.now);
  CHECK(r.app->mode() == DockApp::Mode::kIdle);
  CHECK(r.disp.l1 == "RESTORE STOPPED");
}

}  // namespace

// Bench tuning (knd/ir_tuning.hpp): the USB console changes the Restore
// timing at runtime, out-of-range values are refused, and the sender uses
// the live value.
void tuning_over_usb() {
  knd::ir::reset();
  {
    // Production image: the IR commands are refused and change nothing.
    dsim::Rig p;
    p.ir_tuning = false;
    p.reboot();
    p.app->on_usb_line("IR restore_hello_timeout_ms 3000", p.now);
    CHECK(p.usb.last().rfind("ERR IR TUNING OFF", 0) == 0);
    p.app->on_usb_line("IR?", p.now);
    CHECK(p.usb.last().rfind("ERR IR TUNING OFF", 0) == 0);
    CHECK(knd::ir::tuning().restore_hello_timeout_ms == knd::ir::IrTuning{}.restore_hello_timeout_ms);
  }
  dsim::Rig r;
  r.app->on_usb_line("IR restore_hello_timeout_ms 3000", r.now);
  CHECK(r.usb.last() == "OK");
  r.app->on_usb_line("IR restore_retry_ms 1", r.now);
  CHECK(r.usb.last() == "ERR RANGE");
  r.app->on_usb_line("IR no_such_thing 5", r.now);
  CHECK(r.usb.last().rfind("ERR NAME", 0) == 0);
  r.app->on_usb_line("IR?", r.now);
  CHECK(r.usb.last() == "IR CHECK OK");
  bool listed = false;
  for (const auto& l : r.usb.lines) listed = listed || l.rfind("IR restore_hello_timeout_ms 3000 ", 0) == 0;
  CHECK(listed);

  ksim::Exporter e(ksim::make_image(5), 1);
  put_snapshot(r, e);
  r.app->on_ui(UiEvent::kNext, r.now);
  r.app->on_ui(UiEvent::kConfirm, r.now);
  r.app->on_ui(UiEvent::kCancel, r.now);
  KeyRx k;
  k.silent = true;
  run(r, k, 4000);
  CHECK(r.app->mode() == DockApp::Mode::kIdle);  // gave up after 3 s, not 60 s
  CHECK(r.disp.l1 == "RESTORE FAILED");

  // A Key timeout shorter than the Dock's chunk give-up time is flagged.
  r.app->on_usb_line("IR key_restore_idle_ms 1000", r.now);
  CHECK(r.usb.last().rfind("WARN", 0) == 0);
  knd::ir::reset();
}

int main() {
  restore_clean_and_lossy();
  hello_waits_for_key_then_times_out();
  key_goes_silent_mid_restore();
  menu_edges();
  tuning_over_usb();
  return check::finish("dock_test_restore");
}
