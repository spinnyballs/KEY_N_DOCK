// Vault storage, strike log and key handling, including exhaustive power-cut
// injection: every flash operation of a write is interrupted in turn and the
// vault must come back with either the old or the new content, never neither.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "check.hpp"
#include "knd/vault/record_log.hpp"
#include "knd/vault/release_check.hpp"  // compile-time checks of the D3 lock values
#include "knd/vault/strike_log.hpp"
#include "knd/vault/vault_session.hpp"
#include "knd/vault/vault_store.hpp"
#include "sim_hal.hpp"

using namespace knd::vault;

namespace {
const std::uint8_t kPin[] = {'1', '2', '0', '2', '1', '1', '0', '2', '0', '1'};
const std::uint8_t kWrongPin[] = {'1', '2', '0', '2', '1', '1', '0', '2', '0', '2'};
constexpr std::uint32_t kFastKdf = 64U;  // keep host tests fast; production uses kDefaultKdfIterations

std::uint8_t backup_key[32] = {0xB4, 0xC1, 0x2A};

EntryPlaintext make_entry(const char* label, const char* password) {
  EntryPlaintext e{};
  e.entry_flags = kFlagOccupied;
  std::strncpy(e.label, label, sizeof(e.label));
  std::strncpy(e.password, password, sizeof(e.password));
  return e;
}

struct Rig {
  sim::SimFlash flash;
  sim::SimTrng trng;
  sim::SimBattery battery;
  sim::SimBinder binder;
  VaultStore store{flash, battery, trng};
  StrikeLog strikes{flash, battery};
  VaultSession session{store, strikes, trng, binder};

  // Simulates a reset: fresh RAM objects over the same flash.
  void reboot_into(Rig& fresh) {
    fresh.flash.mem = flash.mem;
    fresh.binder = binder;
    fresh.binder.power = nullptr;
    fresh.binder.reboot();
  }
};

void record_log_basics() {
  sim::SimFlash flash;
  RecordLog log(flash, 62, 63, 64, 0x47464E4BU);
  std::uint8_t rec[64] = {};
  CHECK(!log.load(rec));
  for (int i = 0; i < 70; ++i) {  // 32 per page: wraps between pages several times
    std::memset(rec, 0, sizeof(rec));
    rec[8] = static_cast<std::uint8_t>(i);
    CHECK(log.append(rec));
  }
  RecordLog again(flash, 62, 63, 64, 0x47464E4BU);
  CHECK(again.load(rec));
  CHECK_EQ(rec[8], 69);
  CHECK_EQ(again.latest_seq(), 70U);
  CHECK_EQ(flash.prog_errors, 0);
}

// append(alone): no older record stays readable, and there is a valid one at
// every moment, whatever fails.
void record_log_alone() {
  constexpr std::uint32_t kMagic = 0x47464E4BU;
  const auto newest = [](sim::SimFlash& flash, RecordLog& log) {
    std::uint8_t rec[64] = {};
    CHECK(log.load(rec));
    CHECK_EQ(flash.prog_errors, 0);
    return static_cast<int>(rec[8]);
  };
  const auto records = [](sim::SimFlash& flash) {
    int n = 0;
    for (std::uint32_t at = 62U * 2048U; at < 64U * 2048U; at += 64U) {
      std::uint32_t m = 0;
      std::memcpy(&m, flash.mem.data() + at, 4);
      if (m == kMagic) ++n;
    }
    return n;
  };
  const auto append = [](RecordLog& log, int v, bool alone) {
    std::uint8_t rec[64] = {};
    rec[8] = static_cast<std::uint8_t>(v);
    return log.append(rec, 0U, alone);
  };
  for (const int before : {0, 1, 5, 32, 40}) {  // 32 records fill a page
    int cuts = 0;
    for (long cut = -1; cut < 12; ++cut) {
      for (const bool power_loss : {false, true}) {
        sim::SimFlash flash;
        RecordLog log(flash, 62, 63, 64, kMagic);
        for (int i = 1; i <= before; ++i) CHECK(append(log, i, false));
        flash.ops_until_cut = cut;
        const bool ok = append(log, 100, true);
        const bool hit = flash.dead;
        cuts += hit ? 1 : 0;
        flash.reboot();
        RecordLog fresh(flash, 62, 63, 64, kMagic);
        RecordLog& next = power_loss ? fresh : log;  // or one operation failed and the Key runs on
        if (power_loss && (before > 0 || ok)) {
          CHECK_EQ(newest(flash, next), ok ? 100 : before);
          next.drop_older();
          if (ok) CHECK_EQ(records(flash), 1);
        }
        if (!hit) CHECK_EQ(records(flash), 1);
        // Again, with a second failure on the way: still never without a record.
        flash.ops_until_cut = 1;
        CHECK(!append(next, 101, true));
        flash.reboot();
        if (before > 0 || ok) {
          RecordLog look(flash, 62, 63, 64, kMagic);
          CHECK_EQ(newest(flash, look), ok ? 100 : before);
        }
        CHECK(append(next, 102, true));
        CHECK_EQ(records(flash), 1);
        CHECK(append(next, 103, false));
        RecordLog last(flash, 62, 63, 64, kMagic);
        CHECK_EQ(newest(flash, last), 103);
        CHECK_EQ(records(flash), 2);
        last.drop_older();  // the state of every day: nothing to finish
        CHECK_EQ(records(flash), 2);
      }
    }
    CHECK(cuts > 4);
  }
}

void provision_and_roundtrip() {
  Rig r;
  CHECK(r.session.begin() == Status::kNotProvisioned);
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  CHECK(r.session.unlocked());

  const EntryPlaintext e = make_entry("github", "correct horse battery");
  CHECK(r.session.write_entry(7, e) == Status::kOk);
  CHECK(r.session.write_entry(495, make_entry("last", "zz")) == Status::kOk);
  EntryPlaintext out{};
  CHECK(r.session.read_entry(7, out) == Status::kOk);
  CHECK_MEM(&out, &e, sizeof(e));
  CHECK(r.session.read_entry(8, out) == Status::kEmpty);
  CHECK(r.session.read_entry(496, out) == Status::kInvalidArgument);
  CHECK_EQ(r.store.find_free_slot(), 0);

  // Plaintext must never reach flash.
  const std::size_t n = r.flash.mem.size();
  bool leaked = false;
  for (std::size_t i = 0; i + 21 <= n; ++i) {
    if (std::memcmp(r.flash.mem.data() + i, "correct horse battery", 21) == 0) leaked = true;
  }
  CHECK(!leaked);

  // Locked session refuses access and holds no key.
  r.session.lock();
  CHECK(r.session.read_entry(7, out) == Status::kLocked);

  // Reboot, unlock with PIN, data survives.
  Rig r2;
  r.reboot_into(r2);
  CHECK(r2.session.begin() == Status::kOk);
  CHECK(r2.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
  CHECK(r2.session.read_entry(7, out) == Status::kOk);
  CHECK_MEM(&out, &e, sizeof(e));

  // Delete really removes ciphertext from both bank copies.
  CHECK(r2.session.delete_entry(7) == Status::kOk);
  CHECK(r2.session.read_entry(7, out) == Status::kEmpty);
  const std::uint32_t a = 0x08000000U + (kBankAFirstPage + 1U) * 2048U + 7U * 128U;
  const std::uint32_t b = 0x08000000U + (kBankBFirstPage + 1U) * 2048U + 7U * 128U;
  std::uint8_t ff[128];
  std::memset(ff, 0xFF, sizeof(ff));
  CHECK_MEM(r2.flash.at(a), ff, 128);
  CHECK_MEM(r2.flash.at(b), ff, 128);

  // Wrong device (different ATECC608B secret) cannot open with the right PIN...
  Rig r3;
  r2.reboot_into(r3);
  r3.binder.secret[0] ^= 1;
  CHECK(r3.session.begin() == Status::kOk);
  CHECK(r3.session.unlock(kPin, sizeof(kPin)) == Status::kWrongPin);
  // ...but the 24-word Backup Key opens it anywhere.
  CHECK(r3.session.unlock_with_backup_key(backup_key) == Status::kOk);
  CHECK(r3.session.read_entry(495, out) == Status::kOk);
  std::uint8_t bad_backup[32] = {};
  CHECK(r3.session.unlock_with_backup_key(bad_backup) == Status::kAuthFailed);
  CHECK(!r3.session.unlocked());
  CHECK_EQ(r.flash.prog_errors + r2.flash.prog_errors + r3.flash.prog_errors, 0);
}

void tamper_detection() {
  Rig r;
  (void)r.session.begin();
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  CHECK(r.session.write_entry(3, make_entry("a", "pw-a")) == Status::kOk);
  CHECK(r.session.write_entry(4, make_entry("b", "pw-b")) == Status::kOk);
  EntryPlaintext out{};

  // Flip one ciphertext bit.
  const std::uint32_t s3 = r.store.slot_addr(3);
  r.flash.at(s3 + 40)[0] ^= 0x04;
  CHECK(r.session.read_entry(3, out) == Status::kAuthFailed);
  std::uint8_t zeros[sizeof(out)] = {};
  CHECK_MEM(&out, zeros, sizeof(out));
  r.flash.at(s3 + 40)[0] ^= 0x04;
  CHECK(r.session.read_entry(3, out) == Status::kOk);

  // Slot swap: copy slot 4's bytes into slot 3 -> AAD slot_id mismatch.
  std::uint8_t saved[128];
  std::memcpy(saved, r.flash.at(s3), 128);
  std::memcpy(r.flash.at(s3), r.flash.at(r.store.slot_addr(4)), 128);
  CHECK(r.session.read_entry(3, out) == Status::kAuthFailed);
  // Same, with the slot_id field forged too -> Poly1305 tag fails.
  r.flash.at(s3 + 12 + 4)[0] = 3;
  CHECK(r.session.read_entry(3, out) == Status::kAuthFailed);
  std::memcpy(r.flash.at(s3), saved, 128);
  CHECK(r.session.read_entry(3, out) == Status::kOk);
}

void strike_log_and_wipe() {
  Rig r;
  (void)r.session.begin();
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  CHECK(r.session.write_entry(0, make_entry("x", "y")) == Status::kOk);
  r.session.lock();
  CHECK_EQ(r.session.attempts_left(), kMaxPinAttempts);

  for (std::uint32_t i = 1; i < kMaxPinAttempts; ++i) {
    CHECK(r.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
    CHECK_EQ(r.session.attempts_left(), kMaxPinAttempts - i);
  }
  // Strikes survive a reboot (they were on flash before each check).
  Rig r2;
  r.reboot_into(r2);
  CHECK(r2.session.begin() == Status::kOk);
  CHECK_EQ(r2.session.attempts_left(), 1U);
  // A correct PIN resets the counter.
  CHECK(r2.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
  CHECK_EQ(r2.session.attempts_left(), kMaxPinAttempts);
  r2.session.lock();

  // Low battery: the strike cannot be written, so the PIN is never tried.
  r2.battery.mv = 1049;
  const int binder_calls = r2.binder.calls;
  CHECK(r2.session.unlock(kPin, sizeof(kPin)) == Status::kLowBattery);
  CHECK_EQ(r2.binder.calls, binder_calls);
  CHECK(!r2.session.unlocked());
  r2.battery.mv = 1050;

  // Attacker cuts power right after the strike is written: still counted.
  for (std::uint32_t i = 0; i < kMaxPinAttempts - 1U; ++i) {
    CHECK(r2.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
  }
  CHECK(r2.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWiped);
  CHECK(!r2.store.provisioned());
  Rig r3;
  r2.reboot_into(r3);
  CHECK(r3.session.begin() == Status::kNotProvisioned);
  CHECK(r3.session.unlock(kPin, sizeof(kPin)) == Status::kNotProvisioned);
  // Every vault page is blank after the wipe.
  bool blank = true;
  for (std::uint32_t pg = kBankAFirstPage; pg < 128U; ++pg) {
    for (std::uint32_t i = 0; i < 2048U; ++i) {
      if (r3.flash.at(0x08000000U + pg * 2048U)[i] != 0xFFU) blank = false;
    }
  }
  CHECK(blank);
}

void strike_log_rotation() {
  sim::SimFlash flash;
  sim::SimBattery batt;
  StrikeLog log(flash, batt);
  CHECK(log.load(false) == Status::kOk);
  // 600 strike/success cycles rotate the 255-entry pages several times.
  for (int i = 0; i < 600; ++i) {
    CHECK(log.record_strike() == Status::kOk);
    if (i % 3 == 2) {
      CHECK(log.record_success() == Status::kOk);
    }
  }
  for (int i = 0; i < 300; ++i) CHECK(log.record_strike() == Status::kOk);  // forces carry
  StrikeLog again(flash, batt);
  CHECK(again.load(false) == Status::kOk);
  CHECK_EQ(again.outstanding(), 255U);  // saturates at one page; far above kMaxPinAttempts
  CHECK_EQ(log.outstanding(), 255U);
  CHECK_EQ(flash.prog_errors, 0);
}

// The strike log fails closed: on a provisioned Key, a missing or corrupted
// log never reads as zero strikes; the Key wipes at the next boot instead.
void strike_log_fails_closed() {
  for (int damage = 0; damage < 2; ++damage) {
    Rig r;
    (void)r.session.begin();
    CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
    r.session.lock();
    CHECK(r.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
    // Attacker erases (damage 0) or corrupts (damage 1) both strike-log headers.
    for (std::uint32_t pg = StrikeLog::kPageA; pg <= StrikeLog::kPageB; ++pg) {
      std::uint8_t* h = r.flash.at(0x08000000U + pg * 2048U);
      if (damage == 0) {
        std::memset(h, 0xFF, 2048U);
      } else {
        h[0] ^= 0x01U;
      }
    }
    Rig r2;
    r.reboot_into(r2);
    CHECK(r2.session.begin() == Status::kWiped);
    CHECK(!r2.store.provisioned());
    CHECK_EQ(r2.binder.calls, r.binder.calls);  // no PIN was ever tried
    // After the wipe the Key is blank and its strike log is fresh.
    Rig r3;
    r2.reboot_into(r3);
    CHECK(r3.session.begin() == Status::kNotProvisioned);
    CHECK_EQ(r3.strikes.outstanding(), 0U);
  }

  // A Key that already reached the limit wipes at boot, not at the next PIN.
  Rig r;
  (void)r.session.begin();
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  r.session.lock();
  for (std::uint32_t i = 0; i < kMaxPinAttempts - 1U; ++i) {
    CHECK(r.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
  }
  CHECK(r.strikes.record_strike() == Status::kOk);  // 10th strike, then power cut
  Rig r2;
  r.reboot_into(r2);
  CHECK(r2.session.begin() == Status::kWiped);
  CHECK(!r2.store.provisioned());

  // A failed vault erase keeps the strikes, so the wipe is retried next boot.
  Rig f;
  (void)f.session.begin();
  CHECK(f.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  f.session.lock();
  for (std::uint32_t i = 0; i < kMaxPinAttempts - 1U; ++i) {
    CHECK(f.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
  }
  f.flash.dead = true;
  CHECK(f.session.wipe() == Status::kFlashError);
  f.flash.reboot();
  Rig f2;
  f.reboot_into(f2);
  (void)f2.session.begin();
  CHECK_EQ(f2.strikes.outstanding(), kMaxPinAttempts - 1U);
}

// Power cut at every flash operation of a strike write (incl. rotations):
// after reboot the count is never lower than before the attempt started.
void strike_log_power_cuts() {
  for (int pre = 250; pre < 262; ++pre) {  // straddles a page rotation
    for (long cut = 0; cut < 12; ++cut) {
      sim::SimFlash flash;
      sim::SimBattery batt;
      StrikeLog log(flash, batt);
      CHECK(log.load(false) == Status::kOk);
      for (int i = 0; i < pre; ++i) {
        (void)log.record_strike();
        if (i % 50 == 49) (void)log.record_success();
      }
      const std::uint32_t before = log.outstanding();
      flash.ops_until_cut = cut;
      const Status s = log.record_strike();
      flash.reboot();
      StrikeLog after(flash, batt);
      CHECK(after.load(false) == Status::kOk);
      CHECK(after.outstanding() >= before);
      if (s == Status::kOk) CHECK(after.outstanding() == before + 1U);
    }
  }
}

// A write that fails and leaves its double-word blank makes a gap in the log.
// Entries behind it still count after a reboot, and new ones go on behind them.
void strike_log_gap() {
  for (const int fails : {1, 2, 5}) {
    sim::SimFlash flash;
    sim::SimBattery batt;
    StrikeLog log(flash, batt);
    CHECK(log.load(false) == Status::kOk);
    CHECK(log.record_strike() == Status::kOk);
    flash.dead = true;
    for (int i = 0; i < fails; ++i) CHECK(log.record_strike() == Status::kFlashError);
    flash.dead = false;
    CHECK(log.record_strike() == Status::kOk);
    CHECK_EQ(log.outstanding(), 2U);
    StrikeLog next(flash, batt);
    CHECK(next.load(true) == Status::kOk);
    CHECK_EQ(next.outstanding(), 2U);
    CHECK(next.record_strike() == Status::kOk);
    CHECK(next.record_success() == Status::kOk);
    CHECK(next.record_strike() == Status::kOk);
    CHECK_EQ(flash.prog_errors, 0);
    StrikeLog last(flash, batt);
    CHECK(last.load(true) == Status::kOk);
    CHECK_EQ(last.outstanding(), 1U);
  }
  // The same through the session: right PINs never wipe the vault.
  Rig r;
  (void)r.session.begin();
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  r.flash.dead = true;
  CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kFlashError);
  r.flash.dead = false;
  CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
  Rig b;
  r.reboot_into(b);
  CHECK(b.session.begin() == Status::kOk);
  for (int i = 0; i < 30; ++i) CHECK(b.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
  CHECK_EQ(b.strikes.outstanding(), 0U);
}

// The strike log can be missing: after a wipe on a battery too low to write a
// new one, or because something destroyed it.
void strike_log_made_again() {
  Rig r;
  (void)r.session.begin();
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  r.battery.mv = 1000;
  CHECK(r.session.wipe() == Status::kWiped);
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kLowBattery);
  r.battery.mv = 1300;  // a new cell, without a restart
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  CHECK(r.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
  CHECK_EQ(r.session.attempts_left(), kMaxPinAttempts - 1U);
  Rig b;
  r.reboot_into(b);
  CHECK(b.session.begin() == Status::kOk);
  CHECK_EQ(b.session.attempts_left(), kMaxPinAttempts - 1U);
  // Gone while the Key runs: a PIN is refused, the words bring it back.
  CHECK(b.strikes.erase_all());
  CHECK(b.session.unlock(kPin, sizeof(kPin)) == Status::kFlashError);
  CHECK(b.strikes.load(true) == Status::kOk);
  CHECK(b.strikes.outstanding() >= kMaxPinAttempts);
  CHECK(b.session.unlock_with_backup_key(backup_key) == Status::kOk);
  CHECK_EQ(b.strikes.outstanding(), 0U);
  CHECK(b.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
}

// void_strike() takes back one strike, never more, and a power cut in it
// never lowers the count further.
void strike_log_void() {
  for (int pre = 0; pre < 260; ++pre) {
    for (long cut = -1; cut < 12; ++cut) {
      if (cut >= 0 && pre < 240) continue;
      sim::SimFlash flash;
      sim::SimBattery batt;
      StrikeLog log(flash, batt);
      CHECK(log.load(false) == Status::kOk);
      for (int i = 0; i < pre; ++i) {  // three failed tries at most, many voided ones
        CHECK(log.record_strike() == Status::kOk);
        if (i % 90 > 2) CHECK(log.void_strike() == Status::kOk);
      }
      const std::uint32_t before = log.outstanding();
      CHECK(before <= 9U);
      flash.ops_until_cut = cut;
      const Status s = log.void_strike();
      flash.reboot();
      StrikeLog after(flash, batt);
      CHECK(after.load(true) == Status::kOk);
      const std::uint32_t want = before == 0U ? 0U : before - 1U;
      CHECK(after.outstanding() >= want && after.outstanding() <= before + 1U);
      if (s == Status::kOk) {
        CHECK_EQ(after.outstanding(), want);
        CHECK_EQ(log.outstanding(), want);
      }
      CHECK_EQ(flash.prog_errors, 0);
    }
  }
}

// Power cut at every flash operation of an entry update: after reboot the
// slot holds either the old or the new entry, and other slots are intact.
void vault_power_cuts() {
  Rig base;
  (void)base.session.begin();
  CHECK(base.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  const EntryPlaintext old_e = make_entry("bank", "old-password");
  const EntryPlaintext new_e = make_entry("bank", "new-password");
  const EntryPlaintext neighbour = make_entry("mail", "neighbour");
  CHECK(base.session.write_entry(20, old_e) == Status::kOk);
  CHECK(base.session.write_entry(21, neighbour) == Status::kOk);
  // Fill the header page so the header commit also has to switch pages.
  for (int i = 0; i < 7; ++i) CHECK(base.session.write_entry(100, neighbour) == Status::kOk);

  int saw_old = 0, saw_new = 0;
  for (long cut = 0; cut < 400; ++cut) {
    Rig r;
    base.reboot_into(r);
    CHECK(r.session.begin() == Status::kOk);
    CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
    r.flash.ops_until_cut = cut;
    const Status s = r.session.write_entry(20, new_e);
    const bool cut_happened = r.flash.dead;
    r.flash.reboot();

    Rig after;
    r.reboot_into(after);
    CHECK(after.session.begin() == Status::kOk);
    CHECK(after.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
    EntryPlaintext out{};
    CHECK(after.session.read_entry(20, out) == Status::kOk);
    const bool is_old = std::memcmp(&out, &old_e, sizeof(out)) == 0;
    const bool is_new = std::memcmp(&out, &new_e, sizeof(out)) == 0;
    CHECK(is_old || is_new);
    if (s == Status::kOk && !cut_happened) CHECK(is_new);
    saw_old += is_old;
    saw_new += is_new;
    CHECK(after.session.read_entry(21, out) == Status::kOk);
    CHECK_MEM(&out, &neighbour, sizeof(out));
    if (!cut_happened) break;  // the write finished before the cut point
  }
  CHECK(saw_old > 0);
  CHECK(saw_new > 0);
}

void change_pin_and_trng_failure() {
  Rig r;
  (void)r.session.begin();
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  CHECK(r.session.write_entry(1, make_entry("k", "v")) == Status::kOk);
  const std::uint8_t new_pin[] = {'2', '2', '1', '1', '0', '0'};
  CHECK(r.session.change_pin(new_pin, sizeof(new_pin)) == Status::kOk);
  r.session.lock();
  CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kWrongPin);
  CHECK(r.session.unlock(new_pin, sizeof(new_pin)) == Status::kOk);
  EntryPlaintext out{};
  CHECK(r.session.read_entry(1, out) == Status::kOk);
  // Backup key still works after a PIN change.
  CHECK(r.session.unlock_with_backup_key(backup_key) == Status::kOk);

  // TRNG failure: no write with a predictable nonce.
  r.trng.fail = true;
  CHECK(r.session.write_entry(2, make_entry("n", "o")) == Status::kTrngError);
  CHECK(r.session.read_entry(2, out) == Status::kEmpty);
  // Secure element failure: unlock fails closed.
  r.trng.fail = false;
  r.session.lock();
  r.binder.fail = true;
  CHECK(r.session.unlock(new_pin, sizeof(new_pin)) == Status::kBinderError);
  CHECK(!r.session.unlocked());
}

// ------------------------------------------------------------------ try limit in the secure element

const std::uint8_t kNewPin[] = {'2', '2', '1', '1', '0', '0'};
const std::uint8_t kOtherWords[32] = {0x77, 0x01};
using sim::SimBinder;

struct Root {
  std::uint8_t b[32];
  explicit Root(const std::uint8_t words[32]) { VaultSession::derive_owner_root(words, b); }
};
bool owned(const Rig& r, const std::uint8_t words[32]) { return r.binder.owned_by(Root(words).b); }

// The state every good unlock must end in.
void check_all_good(const Rig& r, const std::uint8_t words[32]) {
  CHECK(r.session.unlocked());
  CHECK(r.session.limit_refilled());
  CHECK(owned(r, words));
  CHECK_EQ(r.binder.tries(), 10U);
  CHECK_EQ(r.session.tries_left(), 10U);
}

void make_vault(Rig& r) {
  (void)r.session.begin();
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  CHECK(r.session.write_entry(5, make_entry("mail", "secret-5")) == Status::kOk);
}
bool entry_ok(Rig& r) {
  EntryPlaintext out{};
  return r.session.read_entry(5, out) == Status::kOk && std::strcmp(out.password, "secret-5") == 0;
}

void owner_root_and_link() {
  // root = HMAC(backup_key, "KND-ATECC-CM-v1")[0..24) and 8 zeros, written out
  // again here.
  std::uint8_t want[32];
  knd::crypto::hmac_sha256(backup_key, 32, reinterpret_cast<const std::uint8_t*>("KND-ATECC-CM-v1"), 15, want);
  std::memset(want + 24, 0, 8);
  CHECK_MEM(Root(backup_key).b, want, 32);

  Rig r;
  make_vault(r);
  check_all_good(r, backup_key);
  // cm_link = tag || (root XOR pad):
  //   tag = HMAC(MVK, "KND-CM-LINK-v2" || salt || SN || root[0..24))[0..8)
  //   pad = HMAC(MVK, "KND-CM-PAD-v2" || salt || SN || tag)
  const KeyBlock& kb = r.store.header().keys;
  std::uint8_t mvk[32];
  CHECK(VaultSession::unwrap_backup(kb, backup_key, mvk));
  std::uint8_t msg[14 + 16 + 9 + 24], mac[32];
  std::memcpy(msg, "KND-CM-LINK-v2", 14);
  std::memcpy(msg + 14, kb.salt, 16);
  std::memcpy(msg + 30, r.binder.serial.data(), 9);
  std::memcpy(msg + 39, want, 24);
  knd::crypto::hmac_sha256(mvk, 32, msg, 63, mac);
  CHECK_MEM(kb.cm_link, mac, 8);
  std::memcpy(msg, "KND-CM-PAD-v2", 13);
  std::memcpy(msg + 13, kb.salt, 16);
  std::memcpy(msg + 29, r.binder.serial.data(), 9);
  std::memcpy(msg + 38, kb.cm_link, 8);
  knd::crypto::hmac_sha256(mvk, 32, msg, 46, mac);
  for (int i = 0; i < 24; ++i) mac[i] = static_cast<std::uint8_t>(mac[i] ^ kb.cm_link[8 + i]);
  CHECK_MEM(mac, want, 24);
  // The root itself is nowhere in flash.
  bool leaked = false;
  for (std::size_t i = 0; i + 24 <= r.flash.mem.size(); ++i) {
    if (std::memcmp(r.flash.mem.data() + i, want, 24) == 0) leaked = true;
  }
  CHECK(!leaked);
}

// Someone who gives the strike log a fresh start before every try (here: a
// blank log with a valid header) still gets no more than 10 answers.
void chip_stops_after_ten() {
  Rig r;
  make_vault(r);
  r.session.lock();
  const std::vector<std::uint8_t> dump = r.flash.mem;
  const std::uint32_t before = r.binder.answers;
  Rig a;
  r.reboot_into(a);
  for (int i = 0; i < 10; ++i) {
    a.flash.mem = dump;
    CHECK(a.session.begin() == Status::kOk);
    CHECK_EQ(a.session.tries_left(), static_cast<std::uint32_t>(10 - i));
    CHECK_EQ(a.session.attempts_left(), 10U);
    CHECK(a.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
    CHECK_EQ(a.session.tries_left(), static_cast<std::uint32_t>(9 - i));
  }
  CHECK_EQ(a.binder.answers - before, 10U);
  // The 11th is refused, even with the right PIN: no strike, no bind().
  a.flash.mem = dump;
  CHECK(a.session.begin() == Status::kOk);
  const int calls = a.binder.calls;
  for (int i = 0; i < 12; ++i) CHECK(a.session.unlock(kPin, sizeof(kPin)) == Status::kChipLimit);
  CHECK(!a.session.unlocked());
  CHECK_EQ(a.binder.calls, calls);
  CHECK_EQ(a.strikes.outstanding(), 0U);
  CHECK_EQ(a.session.tries_left(), 0U);
  CHECK(a.store.provisioned());
  // Setting it up as a new Key doesn't help, and costs the vault nothing.
  CHECK(a.session.provision(kPin, sizeof(kPin), kOtherWords, kFastKdf) == Status::kChipBound);
  CHECK(a.store.provisioned());
  CHECK_EQ(a.binder.tries(), 0U);
  // The 24 words open the vault and free the chip.
  CHECK(a.session.unlock_with_backup_key(backup_key) == Status::kOk);
  check_all_good(a, backup_key);
  CHECK(a.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
  CHECK(entry_ok(a));
}

void no_strike_when_the_chip_is_silent() {
  Rig r;
  make_vault(r);
  CHECK(r.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
  r.binder.no_answer = true;
  for (int i = 0; i < 20; ++i) CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kBinderError);
  CHECK(!r.session.unlocked());
  CHECK_EQ(r.strikes.outstanding(), 1U);
  CHECK_EQ(r.session.tries_left(), 9U);
  // A boot with a silent chip: the screen has only the strikes to go by.
  Rig b;
  r.reboot_into(b);
  CHECK(b.session.begin() == Status::kOk);
  CHECK_EQ(b.session.tries_left(), 9U);
  // The words still open the vault; the strikes are cleared.
  CHECK(b.session.unlock_with_backup_key(backup_key) == Status::kOk);
  CHECK(b.session.unlocked() && !b.session.limit_refilled());
  CHECK(entry_ok(b));
  CHECK_EQ(b.strikes.outstanding(), 0U);
  CHECK_EQ(b.session.tries_left(), 10U);  // nobody knows better: the chip has said nothing since the boot
  CHECK(b.session.change_pin(kNewPin, sizeof(kNewPin)) == Status::kBinderError);
  CHECK(b.session.unlocked());
  CHECK(b.session.chip_free_for(nullptr) == Status::kBinderError);
  CHECK(b.session.release_chip(backup_key) == Status::kBinderError);
  // It answers again: everything is as before.
  b.binder.no_answer = false;
  CHECK(b.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
  check_all_good(b, backup_key);

  // bind() fails although the chip has tries left: nobody checked that PIN, so
  // it is no strike, and a failing chip never wipes the vault.
  CHECK(b.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
  b.binder.fail = true;
  for (int i = 0; i < 300; ++i) {
    CHECK(b.session.unlock(kPin, sizeof(kPin)) == Status::kBinderError);
    CHECK_EQ(b.strikes.outstanding(), 1U);
    CHECK(!b.session.unlocked() && !b.session.limit_refilled());
  }
  b.binder.fail = false;
  CHECK(b.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
  check_all_good(b, backup_key);

  // The number on the screen is the last one that the chip gave. A silent chip
  // doesn't change it, and refresh_tries() asks again.
  b.binder.count += 4U;
  b.session.refresh_tries();
  CHECK_EQ(b.session.tries_left(), 6U);
  b.binder.no_answer = true;
  b.session.refresh_tries();
  CHECK(b.session.unlock_with_backup_key(backup_key) == Status::kOk);
  CHECK_EQ(b.session.tries_left(), 6U);
  b.binder.no_answer = false;
  b.binder.count += 1U;
  b.session.refresh_tries();
  CHECK_EQ(b.session.tries_left(), 5U);
}

void provision_needs_a_free_chip() {
  Rig r;
  (void)r.session.begin();
  const std::vector<std::uint8_t> blank = r.flash.mem;
  r.binder.set_up = false;
  CHECK(r.session.chip_free_for(nullptr) == Status::kChipSetup);
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kChipSetup);
  r.binder.set_up = true;
  r.binder.no_answer = true;
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kBinderError);
  r.binder.no_answer = false;
  r.binder.count = SimBinder::kMatchMax - 5U;  // worn out
  r.binder.match = SimBinder::kMatchMax;
  CHECK(r.session.chip_free_for(nullptr) == Status::kBinderError);
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kBinderError);
  r.binder.count = 22;
  r.binder.match = 32;
  CHECK(r.binder.adopt(Root(kOtherWords).b) == SimBinder::SeStatus::kOk);
  CHECK(r.session.chip_free_for(nullptr) == Status::kChipBound);
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kChipBound);
  // None of this touched the flash or used a try, and the session is locked.
  CHECK(r.flash.mem == blank);
  CHECK_EQ(r.binder.calls, 0);
  CHECK(!r.session.unlocked());
  std::uint8_t sub[32];
  CHECK(r.session.derive_subkey("x", sub) == Status::kLocked);
  // The old owner's words free it; others don't.
  CHECK(r.session.release_chip(backup_key) == Status::kAuthFailed);
  CHECK(owned(r, kOtherWords));
  CHECK(r.session.release_chip(kOtherWords) == Status::kOk);
  CHECK(r.session.release_chip(kOtherWords) == Status::kOk);  // again after a lost answer
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  check_all_good(r, backup_key);
}

void wipes_and_the_chip() {
  // 10 strikes: the Key can't hand the chip back, the old words can.
  Rig r;
  make_vault(r);
  r.session.lock();
  for (int i = 0; i < 9; ++i) CHECK(r.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
  CHECK(r.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWiped);
  CHECK(!r.store.provisioned());
  CHECK_EQ(r.binder.tries(), 0U);
  CHECK(r.session.provision(kPin, sizeof(kPin), kOtherWords, kFastKdf) == Status::kChipBound);
  CHECK(r.session.release_chip(backup_key) == Status::kOk);
  CHECK(r.session.provision(kPin, sizeof(kPin), kOtherWords, kFastKdf) == Status::kOk);
  check_all_good(r, kOtherWords);

  // A wipe from the open vault does hand it back.
  CHECK(r.session.wipe() == Status::kWiped);
  CHECK(!r.session.unlocked() && !r.store.provisioned());
  CHECK(r.binder.owned_by(nullptr));
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  check_all_good(r, backup_key);
  // ... but not before the vault is gone: a chip under the public key would
  // answer any number of PINs.
  r.flash.ops_until_cut = 1;
  CHECK(r.session.wipe() == Status::kFlashError);
  CHECK(owned(r, backup_key));
  r.flash.reboot();
  CHECK(r.session.wipe() == Status::kWiped);
  CHECK(r.session.release_chip(backup_key) == Status::kOk);
  // Not from a locked one either.
  CHECK(r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf) == Status::kOk);
  r.session.lock();
  CHECK(r.session.wipe() == Status::kWiped);
  CHECK(owned(r, backup_key));
}

void change_pin_costs_no_try() {
  Rig r;
  make_vault(r);
  for (int i = 0; i < 25; ++i) {
    CHECK(r.session.change_pin((i & 1) != 0 ? kPin : kNewPin, (i & 1) != 0 ? sizeof(kPin) : sizeof(kNewPin)) ==
          Status::kOk);
    check_all_good(r, backup_key);
  }
  // No tries left (the refill after the unlock didn't work): it gets them first.
  r.binder.count = r.binder.match;
  CHECK(r.session.change_pin(kPin, sizeof(kPin)) == Status::kOk);
  check_all_good(r, backup_key);
  // A failed write: the old PIN stays and the try comes back.
  r.battery.mv = 1000;
  CHECK(r.session.change_pin(kNewPin, sizeof(kNewPin)) == Status::kLowBattery);
  check_all_good(r, backup_key);
  r.battery.mv = 1300;
  CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
  // Another vault's chip without tries.
  r.binder.owner = SimBinder::Root{1, 2, 3};
  r.binder.count = r.binder.match;
  CHECK(r.session.change_pin(kNewPin, sizeof(kNewPin)) == Status::kChipChanged);
  CHECK(r.session.unlocked());
  CHECK(entry_ok(r));
}

// A vault without a link (made before the try limit): the PIN must not hand
// the chip to a root nobody can derive. The words and the owner's yes repair it.
void vault_without_a_link() {
  Rig r;
  make_vault(r);
  KeyBlock kb = r.store.header().keys;
  std::memset(kb.cm_link, 0, sizeof(kb.cm_link));
  CHECK(r.store.update_keys(kb) == Status::kOk);
  r.binder.owner.reset();
  for (std::uint32_t i = 1; i <= 10U; ++i) {
    CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
    CHECK(!r.session.limit_refilled());
    CHECK(r.binder.owned_by(nullptr));
    CHECK_EQ(r.session.tries_left(), 10U - i);
  }
  CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kChipLimit);
  CHECK(r.session.unlock_with_backup_key(backup_key) == Status::kOk);
  CHECK(r.session.chip_changed() && r.binder.owned_by(nullptr));
  CHECK_EQ(r.session.tries_left(), 0U);
  CHECK(r.session.accept_chip() == Status::kOk);
  check_all_good(r, backup_key);
  CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kNoPin);
  CHECK(r.session.unlock_with_backup_key(backup_key) == Status::kOk);
  CHECK(r.session.change_pin(kPin, sizeof(kPin)) == Status::kOk);
  // From here on the PIN refills by itself, and the header is written once only.
  const std::uint32_t gen = r.store.header().generation;
  CHECK(r.session.unlock_with_backup_key(backup_key) == Status::kOk);
  CHECK_EQ(r.store.header().generation, gen);
  CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
  check_all_good(r, backup_key);
  CHECK(entry_ok(r));
}

// ------------------------------------------------------------------ faults at every step

struct FaultCase {
  SimBinder::Fault fault;
  bool after;
};
const FaultCase kFaults[] = {
    {SimBinder::Fault::kGlitch, false},  {SimBinder::Fault::kGlitch, true},   {SimBinder::Fault::kSilent, false},
    {SimBinder::Fault::kSilent, true},   {SimBinder::Fault::kPowerCut, false}, {SimBinder::Fault::kPowerCut, true},
};

// Runs `op` on a copy of `base` once per chip step and fault kind, and once
// per flash operation with the power cut there (the chip loses power too).
// `op` gets a booted Rig; `check` gets a new Rig after the next boot, with a
// healthy chip, and what `op` returned.
template <typename Prepare, typename Op, typename Check>
void with_faults(const char* name, Rig& base, Prepare prepare, Op op, Check check) {
  int runs = 0;
  auto one = [&](auto arm, auto fired) {
    Rig r;
    base.reboot_into(r);
    r.binder.power = &r.flash;
    prepare(r);
    arm(r);
    const Status s = op(r);
    const bool hit = fired(r);
    // Whatever happened: a failed call never leaves a half-open vault.
    std::uint8_t sub[32];
    CHECK((r.session.derive_subkey("x", sub) == Status::kOk) == r.session.unlocked());
    Rig next;
    r.reboot_into(next);
    next.binder.no_answer = false;
    (void)next.session.begin();
    CHECK(next.binder.tries() <= 10U);
    check(next, s, hit);
    ++runs;
    return hit;
  };
  for (const FaultCase& f : kFaults) {
    for (long n = 0; n < 100; ++n) {
      if (!one([&](Rig& r) {
            r.binder.fault = f.fault;
            r.binder.fault_after = f.after;
            r.binder.steps_until_fault = n;
          }, [](Rig& r) { return r.binder.steps_until_fault < 0; })) break;
    }
  }
  for (long n = 0; n < 400; ++n) {
    if (!one([&](Rig& r) { r.flash.ops_until_cut = n; }, [](Rig& r) { return r.flash.dead; })) break;
  }
  std::printf("  %s: %d fault points tested\n", name, runs);
  CHECK(runs > 12);
}

// The live vault of `r` opens with the PIN and, on a copy, with the words, and
// both leave the chip owned by it with 10 tries.
void check_vault_heals(Rig& r, const std::uint8_t* pin, std::size_t n) {
  Rig w;
  r.reboot_into(w);
  CHECK(w.session.begin() == Status::kOk);
  CHECK(w.session.unlock_with_backup_key(backup_key) == Status::kOk);
  check_all_good(w, backup_key);
  CHECK(r.session.unlock(pin, n) == Status::kOk);
  check_all_good(r, backup_key);
}

// No vault: a new one can be made, at most with the help of `words`.
void check_can_start_over(Rig& r, const std::uint8_t words[32]) {
  const Status free = r.session.chip_free_for(nullptr);
  if (free != Status::kOk) {
    CHECK(free == Status::kChipBound);
    CHECK(r.session.release_chip(words) == Status::kOk);
  }
  CHECK(r.session.provision(kPin, sizeof(kPin), kOtherWords, kFastKdf) == Status::kOk);
  check_all_good(r, kOtherWords);
}

void faults_in_provision() {
  Rig base;
  (void)base.session.begin();
  int kept = 0, gone = 0;
  with_faults("provision", base, [](Rig& r) { (void)r.session.begin(); },
              [](Rig& r) { return r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf); },
              [&](Rig& r, Status s, bool hit) {
                if (!hit) CHECK(s == Status::kOk);
                if (s == Status::kOk) CHECK(r.store.provisioned());
                if (r.store.provisioned()) {
                  ++kept;
                  check_vault_heals(r, kPin, sizeof(kPin));
                } else {
                  ++gone;
                  check_can_start_over(r, backup_key);
                }
              });
  CHECK(kept > 5 && gone > 5);
}

// One lost answer during the setup: it either works or leaves nothing behind,
// neither a vault nor a chip that wants the words of a vault that never was.
void one_glitch_in_provision_is_undone() {
  int failed = 0;
  for (const bool after : {false, true}) {
    for (long n = 0; n < 100; ++n) {
      Rig r;
      (void)r.session.begin();
      r.binder.fault_after = after;
      r.binder.steps_until_fault = n;
      const Status s = r.session.provision(kPin, sizeof(kPin), backup_key, kFastKdf);
      if (r.binder.steps_until_fault >= 0) break;
      if (s == Status::kOk) {
        check_all_good(r, backup_key);
        continue;
      }
      ++failed;
      CHECK(s == Status::kBinderError);
      CHECK(!r.session.unlocked() && !r.store.provisioned());
      CHECK(r.binder.owned_by(nullptr));
      CHECK(r.session.provision(kPin, sizeof(kPin), kOtherWords, kFastKdf) == Status::kOk);
      check_all_good(r, kOtherWords);
    }
  }
  CHECK(failed > 10);
}

void faults_in_unlock() {
  Rig base;
  make_vault(base);
  base.session.lock();
  for (int i = 0; i < 3; ++i) CHECK(base.session.unlock(kWrongPin, sizeof(kWrongPin)) == Status::kWrongPin);
  with_faults("unlock", base, [](Rig& r) { CHECK(r.session.begin() == Status::kOk); },
              [](Rig& r) { return r.session.unlock(kPin, sizeof(kPin)); },
              [&](Rig& r, Status s, bool) {
                CHECK(s == Status::kOk || s == Status::kBinderError || s == Status::kFlashError);
                CHECK(r.strikes.outstanding() <= 5U);  // 3, this try, and a torn success marker (fail safe)
                check_vault_heals(r, kPin, sizeof(kPin));
                CHECK(entry_ok(r));
              });
  with_faults("unlock with words", base, [](Rig& r) { CHECK(r.session.begin() == Status::kOk); },
              [](Rig& r) { return r.session.unlock_with_backup_key(backup_key); },
              [&](Rig& r, Status s, bool) {
                CHECK(s == Status::kOk);  // needs neither the chip nor a flash write
                check_vault_heals(r, kPin, sizeof(kPin));
                CHECK(entry_ok(r));
              });
  // Boot itself, after a refill that was cut half way (match raised only).
  base.binder.match += 32U;
  CHECK(base.binder.tries() > 10U);
  with_faults("boot", base, [](Rig&) {}, [](Rig& r) { return r.session.begin(); },
              [&](Rig& r, Status, bool) { check_vault_heals(r, kPin, sizeof(kPin)); });
}

// Is this PIN wrap anywhere in the vault's flash?
bool wrap_in_flash(const Rig& r, const WrappedKey& w) {
  const auto* at = reinterpret_cast<const std::uint8_t*>(&w);
  return std::search(r.flash.mem.begin(), r.flash.mem.end(), at, at + sizeof(w)) != r.flash.mem.end();
}

void faults_in_change_pin() {
  Rig base;
  make_vault(base);
  for (std::uint16_t i = 0; i < 12; ++i) {  // older headers in both header pages
    CHECK(base.session.write_entry(20, make_entry("x", "y")) == Status::kOk);
  }
  const WrappedKey old_wrap = base.store.header().keys.pin_wrap;
  CHECK(wrap_in_flash(base, old_wrap));
  int old_pin = 0, new_pin = 0;
  with_faults("change_pin", base,
              [](Rig& r) {
                CHECK(r.session.begin() == Status::kOk);
                CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
              },
              [](Rig& r) { return r.session.change_pin(kNewPin, sizeof(kNewPin)); },
              [&](Rig& r, Status s, bool) {
                Rig o;
                r.reboot_into(o);
                CHECK(o.session.begin() == Status::kOk);
                const bool is_old = o.session.unlock(kPin, sizeof(kPin)) == Status::kOk;
                if (s == Status::kOk) CHECK(!is_old);
                ++(is_old ? old_pin : new_pin);
                // Once the new PIN counts, a flash dump is no use to someone
                // who knows only the old one.
                CHECK_EQ(wrap_in_flash(o, old_wrap), is_old);
                if (is_old) check_vault_heals(r, kPin, sizeof(kPin));
                else check_vault_heals(r, kNewPin, sizeof(kNewPin));
                CHECK(entry_ok(r));
              });
  CHECK(old_pin > 5 && new_pin > 5);
}

// The owner put another chip in and says so. Whatever goes wrong, the words and
// a second yes work, and the vault is never linked to a chip that isn't its own.
void faults_in_accept_chip() {
  Rig base;
  make_vault(base);
  base.binder.owner.reset();
  base.binder.serial[4] = static_cast<std::uint8_t>(base.binder.serial[4] ^ 0x40U);
  int linked = 0, not_yet = 0;
  with_faults("accept_chip", base,
              [](Rig& r) {
                CHECK(r.session.begin() == Status::kOk);
                CHECK(r.session.unlock_with_backup_key(backup_key) == Status::kOk);
                CHECK(r.session.chip_changed());
              },
              [](Rig& r) {
                const Status s = r.session.accept_chip();
                CHECK(r.session.unlocked());
                CHECK_EQ(r.session.chip_changed(), s != Status::kOk);
                return s;
              },
              [&](Rig& r, Status s, bool hit) {
                if (!hit) CHECK(s == Status::kOk);
                CHECK(r.session.unlock_with_backup_key(backup_key) == Status::kOk);
                if (s == Status::kOk) CHECK(!r.session.chip_changed());
                ++(r.session.chip_changed() ? not_yet : linked);
                if (r.session.chip_changed()) CHECK(r.session.accept_chip() == Status::kOk);
                else CHECK(owned(r, backup_key));
                CHECK(r.session.change_pin(kNewPin, sizeof(kNewPin)) == Status::kOk);
                check_vault_heals(r, kNewPin, sizeof(kNewPin));
                CHECK(entry_ok(r));
              });
  CHECK(linked > 0 && not_yet > 5);
}

void faults_in_wipe() {
  Rig base;
  make_vault(base);
  with_faults("wipe", base,
              [](Rig& r) {
                CHECK(r.session.begin() == Status::kOk);
                CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
              },
              [](Rig& r) { return r.session.wipe(); },
              [&](Rig& r, Status s, bool hit) {
                if (!hit) CHECK(s == Status::kWiped);
                if (r.store.provisioned()) {
                  CHECK(owned(r, backup_key));  // never a vault with a free chip
                  check_vault_heals(r, kPin, sizeof(kPin));
                } else {
                  // Handed back, or (chip silent) the old words are needed.
                  check_can_start_over(r, backup_key);
                }
              });
}

// Ten power losses in a row between the PIN check and the refill use up the
// tries of an owner who did everything right. The words fix it.
void ten_unlucky_unlocks() {
  Rig base;
  make_vault(base);
  std::vector<std::uint8_t> mem = base.flash.mem;
  SimBinder chip = base.binder;
  for (int i = 0; i < 10; ++i) {
    Rig r;
    r.flash.mem = mem;
    r.binder = chip;
    r.binder.power = &r.flash;
    CHECK(r.session.begin() == Status::kOk);
    r.binder.fault = SimBinder::Fault::kPowerCut;
    r.binder.steps_until_fault = 2;  // tries_left, bind, then the way to the refill
    CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kOk);
    CHECK(!r.session.limit_refilled());
    mem = r.flash.mem;
    chip = r.binder;
    chip.reboot();
    chip.power = nullptr;
  }
  Rig r;
  r.flash.mem = mem;
  r.binder = chip;
  CHECK(r.session.begin() == Status::kOk);
  CHECK_EQ(r.session.tries_left(), 0U);
  CHECK(r.session.unlock(kPin, sizeof(kPin)) == Status::kChipLimit);
  CHECK(r.session.unlock_with_backup_key(backup_key) == Status::kOk);
  check_all_good(r, backup_key);
  CHECK(entry_ok(r));
}

// Someone with the whole Key: writes any flash image he likes, resets when he
// likes, talks to the chip directly, has a vault and words of his own, but not
// the PIN or the owner's words. However he mixes that, 10 answers is all.
void attacker_gets_ten_answers() {
  Rig own;  // the attacker's own vault, made on another Key
  (void)own.session.begin();
  own.trng.state ^= 0x1234U;
  own.binder.secret[3] = 0x99;
  CHECK(own.session.provision(kWrongPin, sizeof(kWrongPin), kOtherWords, kFastKdf) == Status::kOk);
  std::uint8_t own_mvk[32];
  CHECK(VaultSession::unwrap_backup(own.store.header().keys, kOtherWords, own_mvk));
  const Root own_root(kOtherWords);

  std::uint32_t most = 0;
  for (std::uint64_t seed = 1; seed <= 40U; ++seed) {
    sim::SimTrng dice;
    dice.state ^= seed * 0x9E3779B9U;
    auto roll = [&](std::uint32_t n) {
      std::uint8_t v[4];
      (void)dice.fill(v, sizeof(v));
      return ((static_cast<std::uint32_t>(v[0]) << 16) | (static_cast<std::uint32_t>(v[1]) << 8) | v[2]) % n;
    };
    Rig victim;
    make_vault(victim);
    const std::vector<std::uint8_t> dump = victim.flash.mem;
    const std::vector<std::uint8_t> blank(victim.flash.mem.size(), 0xFF);
    victim.session.lock();
    const std::uint32_t before = victim.binder.answers;
    std::uint32_t max_tries = victim.binder.tries();
    for (int i = 0; i < 300; ++i) {
      SimBinder& chip = victim.binder;
      std::uint8_t out[32];
      std::uint8_t guess[10];
      (void)dice.fill(guess, sizeof(guess));
      std::uint8_t raw[32] = {};
      std::memcpy(raw, guess, sizeof(guess));
      if (roll(6) == 0U) {  // a fault somewhere in what comes next
        const FaultCase& f = kFaults[roll(6)];
        chip.fault = f.fault;
        chip.fault_after = f.after;
        chip.steps_until_fault = static_cast<long>(roll(8));
      }
      switch (roll(16)) {
        case 0: victim.flash.mem = dump; (void)victim.session.begin(); break;
        case 1: victim.flash.mem = blank; (void)victim.session.begin(); break;
        case 2: victim.flash.mem = own.flash.mem; (void)victim.session.begin(); break;
        case 3: (void)victim.session.begin(); break;
        case 4: (void)victim.session.unlock(guess, sizeof(guess)); break;
        case 5: (void)victim.session.provision(guess, sizeof(guess), kOtherWords, kFastKdf); break;
        case 6: (void)victim.session.unlock_with_backup_key(kOtherWords); break;
        case 7: (void)victim.session.change_pin(guess, sizeof(guess)); break;
        case 8:
          (void)victim.session.finish_restore(own.store.header().keys, own_mvk, 1U, guess, sizeof(guess), own_root.b);
          break;
        case 9: (void)victim.session.wipe(); break;
        case 10: (void)victim.session.release_chip(kOtherWords); break;
        case 11: (void)victim.session.chip_free_for(roll(2) == 0U ? nullptr : own_root.b); break;
        case 12: (void)chip.bind(raw, out); break;
        case 13: (void)chip.refill(roll(2) == 0U ? nullptr : own_root.b); break;
        case 14: (void)(roll(2) == 0U ? chip.adopt(own_root.b) : chip.release(own_root.b)); break;
        default: (void)chip.settle(); break;
      }
      chip.reboot();
      chip.no_answer = false;
      victim.flash.reboot();
      if (chip.tries() > max_tries) max_tries = chip.tries();
    }
    const std::uint32_t got = victim.binder.answers - before;
    CHECK(got <= 10U);
    CHECK_EQ(max_tries, 10U);
    if (got > most) most = got;
    // And the owner's words put the chip right again.
    victim.flash.mem = dump;
    CHECK(victim.session.begin() == Status::kOk);
    CHECK(victim.session.unlock_with_backup_key(backup_key) == Status::kOk);
    check_all_good(victim, backup_key);
    CHECK(entry_ok(victim));
  }
  CHECK_EQ(most, 10U);
}
}  // namespace

int main() {
  record_log_basics();
  record_log_alone();
  provision_and_roundtrip();
  tamper_detection();
  strike_log_and_wipe();
  strike_log_rotation();
  strike_log_power_cuts();
  strike_log_void();
  strike_log_gap();
  strike_log_made_again();
  strike_log_fails_closed();
  vault_power_cuts();
  change_pin_and_trng_failure();
  owner_root_and_link();
  chip_stops_after_ten();
  no_strike_when_the_chip_is_silent();
  provision_needs_a_free_chip();
  wipes_and_the_chip();
  change_pin_costs_no_try();
  vault_without_a_link();
  faults_in_provision();
  one_glitch_in_provision_is_undone();
  faults_in_unlock();
  faults_in_change_pin();
  faults_in_accept_chip();
  faults_in_wipe();
  ten_unlucky_unlocks();
  attacker_gets_ten_answers();
  return check::finish("test_storage");
}
