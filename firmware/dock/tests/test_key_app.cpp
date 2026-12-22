// The whole Key app (firmware/vault App, driven by button presses) against the
// Dock core over the simulated IR link: pair, check-in, Backup Export, and
// Restore to a blank Key and over an existing vault, with the 24 words typed
// on the Key (security D4) and the PIN asked again first where there is one.
#include <cstring>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/vault/bip39.hpp"
#include "knd/vault/ir_link.hpp"
#include "sim_app.hpp"
#include "sim_dock.hpp"

namespace kv = knd::vault;
namespace kd = knd::dock;
using knd::ui::Btn;
using View = kv::App::View;

namespace {

constexpr const char* kPin = "UuDdEUDEUD";

// Moves IR bytes both ways while the Key sits on the Dock, and runs both
// clocks for `ms` in 10 ms steps. Stops early when `until` returns true.
struct Link {
  sim::KeyRig& k;
  dsim::Rig& d;
  kv::IrParser parser;
  bool docked = false;

  void place(bool on) {
    docked = on;
    k.a().on_dock(on, k.now);
  }
  template <typename Until>
  bool run(std::uint32_t ms, Until until) {
    for (std::uint32_t t = 0; t < ms; t += 10) {
      if (until()) return true;
      pump();
      k.now += 10;
      k.a().tick(k.now);
      d.advance(10);
    }
    pump();
    return until();
  }
  void pump() {
    if (!docked) return;
    std::vector<std::vector<std::uint8_t>> out;
    out.swap(k.ir.frames);
    for (auto& f : out) d.feed(f);
    if (!k.ir.rx) {  // IR_RX powered off on the Key: Dock frames are lost
      d.tx.frames.clear();
      return;
    }
    std::vector<std::vector<std::uint8_t>> in;
    in.swap(d.tx.frames);
    for (auto& f : in) {
      kv::IrFrame fr{};
      for (auto b : f) {
        if (parser.feed(b, fr)) k.a().on_ir_frame(fr, k.now);
      }
    }
  }
};

std::string lower(const char* s) {
  std::string o;
  for (; *s; ++s) o += static_cast<char>(*s >= 'A' && *s <= 'Z' ? *s - 'A' + 'a' : *s);
  return o;
}

std::vector<std::string> setup_key(sim::KeyRig& k) {
  std::vector<std::string> words;
  CHECK(k.pick("NEW VAULT"));
  k.presses(kPin);
  k.presses(kPin);
  CHECK(k.view() == View::kSetupWords);
  for (int page = 0; page < 4; ++page) {
    for (int i = 0; i < 6; ++i) {
      const char* w = k.scr().lines[i] + 2;
      if (*w == ' ') ++w;
      words.push_back(lower(w));
    }
    k.press(Btn::kEnter);
  }
  for (int q = 0; q < 3; ++q) {
    unsigned pos = 0;
    CHECK(std::sscanf(k.scr().title, "WORD %u?", &pos) == 1);
    std::string up = words[pos - 1];
    for (auto& c : up) c = static_cast<char>(c - 'a' + 'A');
    CHECK(k.pick(up.c_str()));
  }
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kHome);
  return words;
}

void add_entry(sim::KeyRig& k, const char* name) {
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("16 ALNUM"));
  CHECK(k.pick("NO USER"));
  const char* cs = knd::ui::SplitPicker::kCharset;
  for (const char* c = name; *c; ++c) {
    const std::size_t idx = static_cast<std::size_t>(std::strchr(cs, *c) - cs);
    std::size_t lo = 0, hi = std::strlen(cs);
    while (hi - lo > 1U) {
      const std::size_t mid = lo + (hi - lo + 1U) / 2U;
      if (idx < mid) { k.press(Btn::kUp); hi = mid; } else { k.press(Btn::kDown); lo = mid; }
    }
  }
  k.press(Btn::kEnter);
  CHECK(k.pick("SAVE"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kHome);
}

void type_words_on_key(sim::KeyRig& k, const std::vector<std::string>& words) {
  knd::bip39::WordEntry we;
  for (const auto& target : words) {
    std::size_t i = 0;
    while (we.mode() == knd::bip39::WordEntry::Mode::kLetters) {
      while (we.current_letter() != target[i]) { we.next(); k.press(Btn::kDown, 100); }
      we.select();
      k.press(Btn::kEnter, 100);
      ++i;
    }
    char w[9];
    for (int guard = 0; guard < 64; ++guard) {
      knd::bip39::word(static_cast<std::uint16_t>(we.list_first() + we.list_pos()), w);
      if (target == w) break;
      we.next();
      k.press(Btn::kDown, 100);
    }
    we.select();
    k.press(Btn::kEnter, 100);
  }
}

// Receives the Dock's newest backup on Key `k`, which waits in kRestoreRx,
// and answers "same code as the Dock?" with yes.
void receive_newest(sim::KeyRig& k, dsim::Rig& dock, Link& l) {
  CHECK(k.view() == View::kRestoreRx);
  dock.app->on_ui(kd::UiEvent::kNext, dock.now);
  dock.app->on_ui(kd::UiEvent::kConfirm, dock.now);
  CHECK(dock.app->mode() == kd::DockApp::Mode::kRestoring);
  CHECK(l.run(600000, [&] { return k.view() == View::kRestoreCode; }));
  CHECK(l.run(3000, [&] { return dock.app->restore().state() == kd::RestoreSender::State::kDone; }));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kRestoreWords);
}

// Nothing pressed for 10 min with a secret in RAM and no vault open.
void idle_until_dropped(sim::KeyRig& k) {
  CHECK(!k.session.unlocked());
  CHECK_EQ(k.a().ms_until_lock(k.now), kv::App::kSecretIdleMs);
  k.advance(kv::App::kSecretIdleMs - 1000U, 1000);
  CHECK_EQ(k.a().ms_until_lock(k.now), 1000U);
  k.advance(1000U, 1000);
  CHECK_EQ(k.a().ms_until_lock(k.now), kv::App::kNoLockDue);
  k.press(Btn::kUp);  // wakes the display only
}

// Restores Key `b` from the Dock's newest backup. The Dock only sends the
// image; all 24 words are typed on the Key (security D4, 2026-12-14).
void restore_to_blank(dsim::Rig& dock, const std::vector<std::string>& words, std::uint64_t seed) {
  sim::KeyRig b(seed);
  b.rtc.utc = dock.rtc.t;
  Link lb{b, dock, {}, false};
  CHECK(b.view() == View::kSetupMenu);
  CHECK(!b.shows("RESTORE"));  // only offered on the Dock
  lb.place(true);
  CHECK(b.shows("RESTORE"));
  CHECK(b.pick("RESTORE"));
  CHECK(b.view() == View::kRestoreRx);
  b.snap("restore_wait");
  CHECK(b.ir.rx);

  dock.app->on_ui(kd::UiEvent::kNext, dock.now);     // restore menu
  dock.app->on_ui(kd::UiEvent::kConfirm, dock.now);  // newest snapshot: sending starts
  CHECK(dock.app->mode() == kd::DockApp::Mode::kRestoring);

  bool snapped = false;
  CHECK(lb.run(600000, [&] {
    if (!snapped && b.view() == View::kRestoreRx && b.shows("RECEIVING")) {
      b.snap("restore_rx");
      snapped = true;
    }
    return b.view() == View::kRestoreCode;
  }));
  b.snap("restore_code");
  // The code on the Key matches the Dock's.
  CHECK(dock.disp.l1.find(b.scr().lines[1]) != std::string::npos ||
        dock.disp.l2.find(b.scr().lines[1]) != std::string::npos);
  CHECK(lb.run(3000, [&] { return dock.app->restore().state() == kd::RestoreSender::State::kDone; }));
  b.press(Btn::kEnter);  // "same as Dock?" yes
  CHECK(b.view() == View::kRestoreWords);
  CHECK(b.shows("WORD 1/24"));
  if (snapped) b.snap("restore_words");
  if (seed == 21U) {
    // Left alone with the new PIN half typed: over, and back to the setup menu.
    type_words_on_key(b, words);
    CHECK(b.view() == View::kRestorePin);
    b.presses("EEE");
    idle_until_dropped(b);
    CHECK(b.view() == View::kSetupMenu);
    CHECK(!b.store.provisioned());
    CHECK(b.pick("RESTORE"));
    receive_newest(b, dock, lb);
  }
  type_words_on_key(b, words);
  CHECK(b.view() == View::kRestorePin);
  b.presses("EEEEUUUUEU");
  b.presses("EEEEUUUUEU");
  CHECK(b.shows("RESTORED"));
  b.snap("restored");
  b.press(Btn::kEnter);
  CHECK(b.view() == View::kHome);
  CHECK(b.shows("MAIL"));
  CHECK_EQ(b.a().index_size(), 1U);
  CHECK_EQ(b.config.data().dock_paired, 0U);  // must pair again (new Key)
  CHECK_EQ(b.config.data().last_checkin_utc, b.rtc.utc);
  CHECK(!b.ir.rx);
  // The new PIN works after a reboot.
  b.boot();
  b.presses("EEEEUUUUEU");
  CHECK(b.view() == View::kHome);
}

// Restore over a Key that already has a vault: its PIN comes first, from the
// lock menu and from the Dock menu. The old vault stays until the last step.
void restore_over_a_vault(dsim::Rig& dock, const std::vector<std::string>& words) {
  sim::KeyRig k(31);
  k.rtc.utc = dock.rtc.t;
  (void)setup_key(k);
  add_entry(k, "OLD");
  k.press(Btn::kEnterLong);
  Link l{k, dock, {}, false};
  l.place(true);

  // From the lock menu. Everything is received and the words are right, but
  // the last question is answered with NO.
  k.press(Btn::kBack);
  CHECK(k.pick("RESTORE"));
  CHECK(k.view() == View::kReauth);
  k.presses(kPin);
  receive_newest(k, dock, l);
  type_words_on_key(k, words);
  CHECK(k.view() == View::kRestoreReplace);
  CHECK(k.pick("NO"));
  CHECK(k.shows("KEPT OLD"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kLocked);
  l.place(false);
  k.presses(kPin);
  CHECK(k.view() == View::kHome);
  CHECK(k.shows("OLD"));
  CHECK_EQ(k.a().index_size(), 1U);

  // From the Dock menu with the vault open. The words take longer than the
  // 10 min session cap, which must not stop the Restore.
  l.place(true);
  k.press(Btn::kEnter);  // NO DOCK
  CHECK(k.pick("RESTORE"));
  k.presses(kPin);
  CHECK(!k.session.unlocked());
  receive_newest(k, dock, l);
  k.advance(kv::App::kSessionCapMs, 1000);
  CHECK(k.view() == View::kRestoreWords);
  k.press(Btn::kUp);  // wakes the display only
  type_words_on_key(k, words);
  CHECK(k.view() == View::kRestoreReplace);
  // Left alone at this question or in the middle of the words, the Restore
  // ends after 10 min: the words and the key they open leave the RAM.
  idle_until_dropped(k);
  CHECK(k.view() == View::kLocked);
  for (const std::size_t n : {3U, 24U}) {
    k.press(Btn::kBack);
    CHECK(k.pick("RESTORE"));
    k.presses(kPin);
    receive_newest(k, dock, l);
    CHECK_EQ(k.a().ms_until_lock(k.now), kv::App::kNoLockDue);  // nothing typed yet
    type_words_on_key(k, {words.begin(), words.begin() + static_cast<long>(n)});
    if (n == 24U) break;
    idle_until_dropped(k);
    CHECK(k.view() == View::kLocked);
  }
  CHECK(k.view() == View::kRestoreReplace);
  CHECK(k.pick("YES"));
  k.presses("EEEEUUUUEU");
  k.presses("EEEEUUUUEU");
  CHECK(k.shows("RESTORED"));
  k.press(Btn::kEnter);
  k.advance(1000);
  CHECK(k.view() == View::kHome);  // the session cap starts at the Restore
  CHECK(k.session.unlocked());
  CHECK(k.shows("MAIL") && !k.shows("OLD"));
  k.advance(kv::App::kSessionCapMs, 1000);
  CHECK(!k.session.unlocked());
}

// Forgotten PIN: the 24 words open the vault and a new PIN is set at once,
// so the Key can still be paired with a Dock.
void forgotten_pin_then_pair() {
  sim::KeyRig k(13);
  dsim::Rig dock;
  dock.rtc.t = k.rtc.utc + 60;
  const auto words = setup_key(k);
  k.press(Btn::kEnterLong);
  k.press(Btn::kBack);
  CHECK(k.pick("24 WORDS"));
  type_words_on_key(k, words);
  CHECK(k.view() == View::kNewPin);
  k.presses("EEEEUUUUEU");
  k.presses("EEEEUUUUEU");
  CHECK(k.shows("PIN SAVED"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kHome);
  Link l{k, dock, {}, false};
  l.place(true);
  k.press(Btn::kEnter);  // NO DOCK
  CHECK(k.pick("PAIR DOCK"));
  k.presses("EEEEUUUUEU");
  CHECK(k.view() == View::kPair);
  CHECK(l.run(10000, [&] { return dock.app->mode() == kd::DockApp::Mode::kConfirmPair; }));
  dock.app->on_ui(kd::UiEvent::kConfirm, dock.now);
  CHECK(l.run(10000, [&] { return k.view() == View::kMessage; }));
  CHECK(k.shows("PAIRED"));
}

void full_cycle() {
  sim::KeyRig k(11);
  dsim::Rig dock;
  dock.rtc.t = k.rtc.utc + 60;
  const auto words = setup_key(k);
  add_entry(k, "MAIL");
  Link l{k, dock, {}, false};

  // Docking an unpaired Key: the automatic check-in asks to pair first.
  l.place(true);
  CHECK(k.shows("NO DOCK"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kDock);
  k.snap("dock_menu");

  // Pair: the same code on both screens, then OK on the Dock.
  CHECK(k.pick("PAIR DOCK"));
  CHECK(k.view() == View::kReauth);  // PIN again before pairing
  k.presses(kPin);
  CHECK(k.view() == View::kPair);
  CHECK(l.run(10000, [&] { return dock.app->mode() == kd::DockApp::Mode::kConfirmPair; }));
  k.snap("pair_code");
  CHECK(dock.disp.l1.find(k.scr().lines[1]) != std::string::npos ||
        dock.disp.l2.find(k.scr().lines[1]) != std::string::npos);
  dock.app->on_ui(kd::UiEvent::kConfirm, dock.now);
  CHECK(l.run(10000, [&] { return k.view() == View::kMessage; }));
  CHECK(k.shows("PAIRED"));
  CHECK_EQ(k.config.data().dock_paired, 1U);
  CHECK_EQ(dock.app->config().paired_count(), 1U);
  CHECK(!k.ir.rx);
  k.press(Btn::kEnter);

  // Check-in sets the Key's clock from the Dock.
  dock.rtc.t += 3600;
  CHECK(k.pick("CHECK-IN"));
  CHECK(l.run(5000, [&] { return k.view() == View::kMessage; }));
  CHECK(k.shows("CHECK-IN") && k.shows("OK"));
  CHECK_EQ(k.rtc.utc, dock.rtc.t);
  CHECK_EQ(k.config.data().last_checkin_utc, dock.rtc.t);
  k.press(Btn::kEnter);

  // Backup Export: 1-way, IR receiver off, loops until the Key is lifted.
  CHECK(k.pick("BACKUP"));
  CHECK(k.view() == View::kReauth);  // security D1: PIN again before a Backup
  k.presses(kPin);
  CHECK(k.view() == View::kBackup);
  CHECK(!k.ir.rx);
  CHECK(l.run(60000, [&] { return !dock.sd.files.empty() && dock.disp.l1.rfind("SAVED", 0) == 0; }));
  k.snap("backup");
  CHECK(dock.disp.l1 == std::string("SAVED ") + k.scr().lines[1]);
  l.place(false);
  CHECK(k.view() == View::kHome);
  CHECK_EQ(k.config.last_backup_utc(), k.rtc.utc);  // security D6 reminder restarts
  CHECK(!k.shows("BACKUP!"));

  // Docking again later: automatic check-in.
  dock.rtc.t += 86400;
  l.place(true);
  CHECK(k.view() == View::kCheckin);
  CHECK(l.run(5000, [&] { return k.view() == View::kMessage; }));
  CHECK(k.shows("OK"));
  k.press(Btn::kEnter);
  l.place(false);

  // 31 days later (no dead-man switch, security D6): the PIN opens the vault,
  // and docking checks in on its own.
  k.press(Btn::kEnterLong);
  k.rtc.utc += 31U * 86400U;
  dock.rtc.t = k.rtc.utc;
  k.presses(kPin);
  CHECK(k.view() == View::kHome);
  CHECK(k.shows("BACKUP!"));  // the last Backup is now over 30 days old
  l.place(true);
  CHECK(l.run(5000, [&] { return k.view() == View::kMessage; }));
  CHECK(k.shows("OK"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kDock);
  CHECK_EQ(k.a().index_size(), 1U);
  l.place(false);

  // Restore the backup to two blank Keys: words on the Dock, words on the Key.
  restore_to_blank(dock, words, 21);
  restore_over_a_vault(dock, words);
  CHECK_EQ(k.gpio.invariant2_violations, 0);
}

void new_key_without_clock_pairs() {
  // A Key set up without a clock opens normally (no dead-man switch) and
  // gets the time from its first Dock pairing.
  sim::KeyRig k(12);
  k.rtc.valid = false;
  dsim::Rig dock;
  (void)setup_key(k);
  k.press(Btn::kEnterLong);
  k.presses(kPin);
  CHECK(k.view() == View::kHome);
  Link l{k, dock, {}, false};
  l.place(true);
  CHECK(l.run(5000, [&] { return k.view() == View::kMessage || k.view() == View::kDock; }));
  if (k.view() == View::kMessage) k.press(Btn::kEnter);
  CHECK(k.pick("PAIR DOCK"));
  k.presses(kPin);
  CHECK(l.run(10000, [&] { return dock.app->mode() == kd::DockApp::Mode::kConfirmPair; }));
  dock.app->on_ui(kd::UiEvent::kConfirm, dock.now);
  CHECK(l.run(10000, [&] { return k.view() == View::kMessage; }));
  CHECK(k.shows("PAIRED"));
  CHECK(k.rtc.valid);
  CHECK_EQ(k.rtc.utc, dock.rtc.t);
}

}  // namespace

int main() {
  full_cycle();
  new_key_without_clock_pairs();
  forgotten_pin_then_pair();
  return check::finish("test_key_app");
}
