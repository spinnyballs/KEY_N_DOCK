// Vault storage, strike log and key handling, including exhaustive power-cut
// injection: every flash operation of a write is interrupted in turn and the
// vault must come back with either the old or the new content, never neither.
#include <cstring>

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
}  // namespace

int main() {
  record_log_basics();
  provision_and_roundtrip();
  tamper_detection();
  strike_log_and_wipe();
  strike_log_rotation();
  strike_log_power_cuts();
  strike_log_fails_closed();
  vault_power_cuts();
  change_pin_and_trng_failure();
  return check::finish("test_storage");
}
