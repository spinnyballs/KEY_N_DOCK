#include "knd/vault/dead_man.hpp"

#include <cstring>

#include "knd/hw_config.hpp"
#include "knd/vault/crypto.hpp"

namespace knd::vault {

DeadManLevel evaluate_dead_man(const DeadManPolicy& p, const DeadManState& s,
                               std::uint64_t now_utc, bool clock_valid) noexcept {
  // Unlock counter works without a clock.
  DeadManLevel by_unlocks = DeadManLevel::kOk;
  if (s.unlocks_since_checkin >= p.hard_wipe_unlocks) {
    by_unlocks = DeadManLevel::kHardWipe;
  } else if (s.unlocks_since_checkin >= p.soft_lock_unlocks) {
    by_unlocks = DeadManLevel::kSoftLock;
  } else if (s.unlocks_since_checkin + p.warning_unlocks_left >= p.soft_lock_unlocks) {
    by_unlocks = DeadManLevel::kWarning;
  }

  DeadManLevel by_time;
  if (!clock_valid || s.last_checkin_utc == 0U || now_utc < s.last_checkin_utc) {
    by_time = DeadManLevel::kSoftLock;  // no trusted time: Dock required, but never wipe
  } else {
    const std::uint64_t days = (now_utc - s.last_checkin_utc) / 86400U;
    if (days >= p.hard_wipe_days) {
      by_time = DeadManLevel::kHardWipe;
    } else if (days >= p.soft_lock_days) {
      by_time = DeadManLevel::kSoftLock;
    } else if (days + p.warning_days_left >= p.soft_lock_days) {
      by_time = DeadManLevel::kWarning;
    } else {
      by_time = DeadManLevel::kOk;
    }
  }
  return by_time > by_unlocks ? by_time : by_unlocks;
}

void DeviceConfig::load() noexcept {
  if (!log_.load(reinterpret_cast<std::uint8_t*>(&rec_))) {
    std::memset(&rec_, 0, sizeof(rec_));
  }
}

Status DeviceConfig::save() noexcept {
  if (battery_.aaa_millivolts() < knd::hw::kMinFlashWriteBattMv) return Status::kLowBattery;
  DeviceConfigRecord copy = rec_;
  if (!log_.append(reinterpret_cast<std::uint8_t*>(&copy))) return Status::kFlashError;
  rec_ = copy;
  return Status::kOk;
}

Status DeviceConfig::note_unlock() noexcept {
  if (rec_.unlocks_since_checkin != 0xFFFFFFFFU) ++rec_.unlocks_since_checkin;
  return save();
}

Status DeviceConfig::note_checkin(std::uint64_t utc) noexcept {
  rec_.last_checkin_utc = utc;
  rec_.unlocks_since_checkin = 0;
  return save();
}

namespace {
constexpr std::uint8_t kKdockAad[] = {'K', 'D', 'O', 'C', 'K', 1};
}

Status DeviceConfig::seal_k_dock(const std::uint8_t subkey[32], const std::uint8_t k_dock[32],
                                 hal::ITrng& trng) noexcept {
  if (!trng.fill(rec_.k_dock_nonce, sizeof(rec_.k_dock_nonce))) return Status::kTrngError;
  crypto::aead_seal(subkey, rec_.k_dock_nonce, kKdockAad, sizeof(kKdockAad), k_dock, 32,
                    rec_.k_dock_ct, rec_.k_dock_tag);
  rec_.dock_paired = 1U;
  return save();
}

bool DeviceConfig::has_key_id() const noexcept {
  std::uint8_t acc = 0;
  for (std::uint8_t b : rec_.key_id) acc = static_cast<std::uint8_t>(acc | b);
  return acc != 0U;
}

Status DeviceConfig::ensure_key_id(hal::ITrng& trng) noexcept {
  if (has_key_id()) return Status::kOk;
  for (int tries = 0; tries < 4 && !has_key_id(); ++tries) {  // all-zero means "unset": draw again
    if (!trng.fill(rec_.key_id, sizeof(rec_.key_id))) {
      std::memset(rec_.key_id, 0, sizeof(rec_.key_id));
      return Status::kTrngError;
    }
  }
  if (!has_key_id()) return Status::kTrngError;
  const Status st = save();
  if (st != Status::kOk) std::memset(rec_.key_id, 0, sizeof(rec_.key_id));
  return st;
}

Status DeviceConfig::save_pairing(const std::uint8_t subkey[32], const std::uint8_t k_dock[32],
                                  std::uint64_t checkin_utc, hal::ITrng& trng) noexcept {
  const DeviceConfigRecord before = rec_;
  rec_.last_checkin_utc = checkin_utc;
  rec_.unlocks_since_checkin = 0;
  const Status st = seal_k_dock(subkey, k_dock, trng);  // one save() covers all of it
  if (st != Status::kOk) rec_ = before;
  return st;
}

Status DeviceConfig::open_k_dock(const std::uint8_t subkey[32], std::uint8_t k_dock[32]) const noexcept {
  if (rec_.dock_paired != 1U) return Status::kEmpty;
  return crypto::aead_open(subkey, rec_.k_dock_nonce, kKdockAad, sizeof(kKdockAad), rec_.k_dock_ct,
                           32, rec_.k_dock_tag, k_dock)
             ? Status::kOk
             : Status::kAuthFailed;
}

}  // namespace knd::vault
