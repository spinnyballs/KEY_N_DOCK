// Key side of pairing and check-in (firmware/vault dock_link) against the real
// Dock core, through the IR byte stream (protocols.md §3.1a, §3.2 flow 3).
#include <cstring>
#include <vector>

#include "check.hpp"
#include "knd/vault/dead_man.hpp"
#include "knd/vault/dock_link.hpp"
#include "knd/vault/ir_link.hpp"
#include "sim_dock.hpp"
#include "sim_hal.hpp"

namespace kv = knd::vault;
namespace kd = knd::dock;

namespace {
const std::uint8_t kPin[] = {'1', '2', '3', '1', '2', '3'};

struct Key {
  sim::SimFlash flash;
  sim::SimTrng trng;
  sim::SimBattery batt;
  sim::SimBinder binder;
  kv::VaultStore store{flash, batt, trng};
  kv::StrikeLog strikes{flash, batt};
  kv::VaultSession session{store, strikes, trng, binder};
  kv::DeviceConfig config{flash, batt};
  kv::IrParser parser;

  explicit Key(std::uint64_t seed) {
    trng.state ^= seed;
    std::uint8_t backup_key[32];
    CHECK(trng.fill(backup_key, sizeof(backup_key)));
    (void)session.begin();
    CHECK(session.provision(kPin, sizeof(kPin), backup_key, 64) == kv::Status::kOk);
    config.load();
    CHECK(config.ensure_key_id(trng) == kv::Status::kOk);
  }
  // Power cycle: RAM lost, flash kept; the user unlocks again.
  void reboot() {
    flash.reboot();
    session.lock();
    (void)session.begin();
    config.load();
    CHECK(session.unlock(kPin, sizeof(kPin)) == kv::Status::kOk);
  }
};

// Moves Dock -> Key frames sent since the last call into `deliver`.
template <typename Deliver>
void dock_to_key(dsim::Rig& dock, std::size_t& seen, Key& key, Deliver deliver) {
  for (; seen < dock.tx.frames.size(); ++seen) {
    kv::IrFrame f{};
    for (auto b : dock.tx.frames[seen]) {
      if (key.parser.feed(b, f)) deliver(f);
    }
  }
}

// Runs a pairing until it leaves kOffering. `confirm_at_ms`: when the user
// presses OK on the Dock (0 = never; < 0 = press Cancel at once).
kv::PairState run_pairing(Key& key, dsim::Rig& dock, kv::PairingSession& ps, long confirm_at_ms,
                          std::uint32_t max_ms = kv::kPairTimeoutMs + 5000U) {
  std::size_t seen = dock.tx.frames.size();
  const std::uint32_t t0 = dock.now;
  CHECK(ps.begin(key.trng, key.config.key_id(), key.config.dead_man().last_checkin_utc, t0) ==
        kv::Status::kOk);
  bool pressed = false;
  std::uint8_t buf[kv::kIrMaxFrame];
  while (ps.state() == kv::PairState::kOffering && dock.now - t0 < max_ms) {
    const std::size_t n = ps.poll_tx(dock.now, buf, sizeof(buf));
    if (n > 0) dock.feed(buf, n);
    dock_to_key(dock, seen, key, [&](const kv::IrFrame& f) { ps.on_frame(f); });
    if (!pressed && confirm_at_ms < 0 && dock.app->mode() == kd::DockApp::Mode::kConfirmPair) {
      dock.app->on_ui(kd::UiEvent::kCancel, dock.now);
      pressed = true;
    }
    if (!pressed && confirm_at_ms > 0 && dock.now - t0 >= static_cast<std::uint32_t>(confirm_at_ms)) {
      dock.app->on_ui(kd::UiEvent::kConfirm, dock.now);
      pressed = true;
    }
    dock.advance(10);
  }
  return ps.state();
}

kv::CheckinState run_checkin(Key& key, dsim::Rig& dock) {
  kv::CheckinSession cs;
  std::uint8_t buf[kv::kIrMaxFrame];
  std::size_t n = 0;
  const kv::Status st = kv::start_checkin(key.session, key.config, key.trng, cs, dock.now, buf,
                                          sizeof(buf), n);
  if (st == kv::Status::kEmpty) return kv::CheckinState::kIdle;  // Key not paired
  CHECK(st == kv::Status::kOk);
  std::size_t seen = dock.tx.frames.size();
  dock.feed(buf, n);
  while (cs.poll(dock.now) == kv::CheckinState::kWaiting) {
    dock_to_key(dock, seen, key, [&](const kv::IrFrame& f) { cs.on_frame(f); });
    dock.advance(10);
  }
  if (cs.state() == kv::CheckinState::kOk) {
    CHECK_EQ(cs.unix_time_s(), dock.rtc.t);
    CHECK(kv::record_checkin(key.config, cs) == kv::Status::kOk);
  }
  return cs.state();
}

void key_id_is_stable() {
  Key k(1);
  std::uint8_t id[8];
  std::memcpy(id, k.config.key_id(), 8);
  CHECK(k.config.has_key_id());
  CHECK(k.config.ensure_key_id(k.trng) == kv::Status::kOk);  // no new id
  CHECK_MEM(k.config.key_id(), id, 8);
  kv::DeviceConfig again(k.flash, k.batt);
  again.load();
  CHECK_MEM(again.key_id(), id, 8);
  // Hard Wipe erases the config: the next boot gets a new id.
  CHECK(again.erase_all());
  again.load();
  CHECK(!again.has_key_id());
  CHECK(again.ensure_key_id(k.trng) == kv::Status::kOk);
  CHECK(std::memcmp(again.key_id(), id, 8) != 0);
  // Low battery: no id written, none kept in RAM.
  kv::DeviceConfig fresh(k.flash, k.batt);
  CHECK(fresh.erase_all());
  fresh.load();
  k.batt.mv = 900;
  CHECK(fresh.ensure_key_id(k.trng) == kv::Status::kLowBattery);
  CHECK(!fresh.has_key_id());
}

void pair_then_checkin() {
  Key key(2);
  dsim::Rig dock;
  CHECK(run_checkin(key, dock) == kv::CheckinState::kIdle);  // not paired yet
  kv::PairingSession ps;
  CHECK(run_pairing(key, dock, ps, 1500) == kv::PairState::kConfirmed);
  // Same code on both screens.
  char fp[8];
  ps.fingerprint(fp);
  std::uint8_t sha[32];
  knd::crypto::sha256(dock.app->config().slot(0).k_dock, 32, sha);
  char dock_fp[8];
  kv::backup_fingerprint(sha, dock_fp);
  CHECK(std::strcmp(fp, dock_fp) == 0);
  CHECK_MEM(dock.app->config().slot(0).key_id, key.config.key_id(), 8);
  // Nothing is saved on the Key before commit().
  CHECK(key.config.data().dock_paired == 0U);
  CHECK(ps.commit(key.session, key.config, key.trng) == kv::Status::kOk);
  CHECK(ps.state() == kv::PairState::kSaved);
  CHECK_EQ(key.config.dead_man().last_checkin_utc, dock.rtc.t);
  // Later check-in, after the clock moved on, survives a reboot of the Key.
  key.reboot();
  CHECK_EQ(key.config.note_unlock(), kv::Status::kOk);
  dock.rtc.t += 86400U;
  CHECK(run_checkin(key, dock) == kv::CheckinState::kOk);
  CHECK_EQ(key.config.dead_man().unlocks_since_checkin, 0U);
  CHECK_EQ(key.config.dead_man().last_checkin_utc, dock.rtc.t);
  // K_DOCK is never in Key flash in the clear.
  const std::uint8_t* kd0 = dock.app->config().slot(0).k_dock;
  bool leaked = false;
  for (std::size_t i = 0; i + 32 <= key.flash.mem.size(); ++i) {
    if (std::memcmp(key.flash.mem.data() + i, kd0, 32) == 0) leaked = true;
  }
  CHECK(!leaked);
}

void two_keys_one_dock() {
  Key a(3), b(4);
  dsim::Rig dock;
  kv::PairingSession pa, pb;
  CHECK(run_pairing(a, dock, pa, 1200) == kv::PairState::kConfirmed);
  CHECK(pa.commit(a.session, a.config, a.trng) == kv::Status::kOk);
  CHECK(run_pairing(b, dock, pb, 1200) == kv::PairState::kConfirmed);
  CHECK(pb.commit(b.session, b.config, b.trng) == kv::Status::kOk);
  CHECK_EQ(dock.app->config().paired_count(), 2U);
  // The Dock answers twice; each Key keeps its own answer.
  dock.rtc.t += 3600U;
  const std::size_t before = dock.tx.frames.size();
  CHECK(run_checkin(a, dock) == kv::CheckinState::kOk);
  CHECK_EQ(dock.tx.frames.size() - before, 2U);
  CHECK(run_checkin(b, dock) == kv::CheckinState::kOk);
  // Re-pairing Key A (new K_DOCK) goes into its own slot, B keeps working.
  kv::PairingSession pa2;
  CHECK(run_pairing(a, dock, pa2, 1200) == kv::PairState::kConfirmed);
  CHECK(pa2.commit(a.session, a.config, a.trng) == kv::Status::kOk);
  CHECK_EQ(dock.app->config().paired_count(), 2U);
  CHECK(run_checkin(a, dock) == kv::CheckinState::kOk);
  CHECK(run_checkin(b, dock) == kv::CheckinState::kOk);
}

void wrong_dock_and_clock() {
  Key key(5), other(6);
  dsim::Rig home, away, empty;
  kv::PairingSession ps;
  CHECK(run_pairing(key, home, ps, 1200) == kv::PairState::kConfirmed);
  CHECK(ps.commit(key.session, key.config, key.trng) == kv::Status::kOk);
  kv::PairingSession po;
  CHECK(run_pairing(other, away, po, 1200) == kv::PairState::kConfirmed);
  CHECK(po.commit(other.session, other.config, other.trng) == kv::Status::kOk);
  const std::uint64_t last = key.config.dead_man().last_checkin_utc;
  away.rtc.t = home.rtc.t + 100U;
  CHECK(run_checkin(key, away) == kv::CheckinState::kWrongDock);   // paired with another Key
  CHECK(run_checkin(key, empty) == kv::CheckinState::kNoReply);    // unpaired Dock is silent
  home.rtc.valid = false;
  CHECK(run_checkin(key, home) == kv::CheckinState::kNoReply);     // Dock clock not set: silent
  home.rtc.valid = true;
  home.rtc.t = last - 60U;
  CHECK(run_checkin(key, home) == kv::CheckinState::kClockBehind);  // rolled-back Dock clock
  CHECK_EQ(key.config.dead_man().last_checkin_utc, last);           // nothing recorded
}

void declined_timeout_and_replace() {
  Key key(7);
  dsim::Rig dock1, dock2;
  kv::PairingSession ps;
  CHECK(run_pairing(key, dock1, ps, 1200) == kv::PairState::kConfirmed);
  CHECK(ps.commit(key.session, key.config, key.trng) == kv::Status::kOk);

  // User declines on Dock 2: the Key gives up after the timeout, Dock 1 still works.
  kv::PairingSession declined;
  CHECK(run_pairing(key, dock2, declined, -1) == kv::PairState::kTimedOut);
  CHECK_EQ(dock2.app->config().paired_count(), 0U);
  CHECK(declined.commit(key.session, key.config, key.trng) == kv::Status::kInvalidArgument);
  dock1.rtc.t += 60U;
  CHECK(run_checkin(key, dock1) == kv::CheckinState::kOk);

  // Cancel on the Key mid-offer: nothing saved.
  kv::PairingSession cancelled;
  CHECK(cancelled.begin(key.trng, key.config.key_id(), 0, dock2.now) == kv::Status::kOk);
  cancelled.cancel();
  CHECK(cancelled.state() == kv::PairState::kIdle);
  CHECK(run_checkin(key, dock1) == kv::CheckinState::kOk);

  // A confirmed pairing with Dock 2 replaces Dock 1 (one Dock per Key).
  dock2.rtc.t = dock1.rtc.t + 10U;
  kv::PairingSession ps2;
  CHECK(run_pairing(key, dock2, ps2, 2500) == kv::PairState::kConfirmed);
  CHECK(ps2.commit(key.session, key.config, key.trng) == kv::Status::kOk);
  CHECK(run_checkin(key, dock2) == kv::CheckinState::kOk);
  CHECK(run_checkin(key, dock1) == kv::CheckinState::kWrongDock);
}

void commit_power_cut_and_low_battery() {
  // Low battery: commit refuses, stays kConfirmed, and works once the battery is fine.
  {
    Key key(8);
    dsim::Rig dock;
    kv::PairingSession ps;
    CHECK(run_pairing(key, dock, ps, 1200) == kv::PairState::kConfirmed);
    key.batt.mv = 1000;
    CHECK(ps.commit(key.session, key.config, key.trng) == kv::Status::kLowBattery);
    CHECK(ps.state() == kv::PairState::kConfirmed);
    CHECK(key.config.data().dock_paired == 0U);
    key.batt.mv = 1300;
    CHECK(ps.commit(key.session, key.config, key.trng) == kv::Status::kOk);
  }
  // Power cut at every flash operation of the commit: after reboot the Key
  // has either its old Dock (still checks in) or the new one, never neither.
  int cuts_seen = 0;
  for (long cut = 0; cut < 40; ++cut) {
    Key key(9);
    dsim::Rig old_dock, new_dock;
    kv::PairingSession p0;
    CHECK(run_pairing(key, old_dock, p0, 1200) == kv::PairState::kConfirmed);
    CHECK(p0.commit(key.session, key.config, key.trng) == kv::Status::kOk);
    new_dock.rtc.t = old_dock.rtc.t + 10U;
    kv::PairingSession p1;
    CHECK(run_pairing(key, new_dock, p1, 1200) == kv::PairState::kConfirmed);
    key.flash.ops_until_cut = cut;
    const kv::Status st = p1.commit(key.session, key.config, key.trng);
    const bool was_cut = key.flash.dead;
    if (was_cut) ++cuts_seen;
    key.reboot();
    const bool old_ok = run_checkin(key, old_dock) == kv::CheckinState::kOk;
    const bool new_ok = run_checkin(key, new_dock) == kv::CheckinState::kOk;
    CHECK(old_ok != new_ok);
    if (!was_cut) {
      CHECK(st == kv::Status::kOk);
      CHECK(new_ok);
      break;  // the commit finished before the cut point: all cut points covered
    }
  }
  CHECK(cuts_seen >= 1);
  std::printf("  commit power cuts tested: %d\n", cuts_seen);
}
}  // namespace

int main() {
  key_id_is_stable();
  pair_then_checkin();
  two_keys_one_dock();
  wrong_dock_and_clock();
  declined_timeout_and_replace();
  commit_power_cut_and_low_battery();
  return check::finish("dock_test_key_pairing");
}
