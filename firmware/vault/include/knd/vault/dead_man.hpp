#pragma once
// Dead-Man check-in timer (project_spec.md §5.1, protocols.md §3.2 flow 3).
//
// Staged expiry: Ok -> Warning (5 days / 5 unlocks left) -> SoftLock ("Dock
// Required") -> HardWipe. Thresholds come from the spec (30 days OR 100
// unlocks for SoftLock); the HardWipe thresholds are NOT in the spec.
// ASSUMPTION (open question): HardWipe at 2x the SoftLock limits.
// A lost or rolled-back clock goes straight to SoftLock (spec: "VBAT
// clock-loss triggers Soft Lock") and never to HardWipe, so a dead RTC coin
// cell cannot destroy the vault on its own.

#include <cstdint>

#include "knd/vault/hal.hpp"
#include "knd/vault/record_log.hpp"
#include "knd/vault/status.hpp"

namespace knd::vault {

struct DeadManPolicy {
  std::uint32_t soft_lock_days = 30U;
  std::uint32_t soft_lock_unlocks = 100U;
  std::uint32_t warning_days_left = 5U;
  std::uint32_t warning_unlocks_left = 5U;
  std::uint32_t hard_wipe_days = 60U;      // ASSUMPTION
  std::uint32_t hard_wipe_unlocks = 200U;  // ASSUMPTION
};

enum class DeadManLevel : std::uint8_t { kOk, kWarning, kSoftLock, kHardWipe };

struct DeadManState {
  std::uint64_t last_checkin_utc;  // 0 = never checked in (fresh device)
  std::uint32_t unlocks_since_checkin;
};

DeadManLevel evaluate_dead_man(const DeadManPolicy& policy, const DeadManState& state,
                               std::uint64_t now_utc, bool clock_valid) noexcept;

// Persistent device config (protocols.md §1: pages 62..63, "A/B atomic Dock
// pairing key, dead-man counters, keyboard layout, UI prefs").
// K_DOCK is stored sealed under a key derived from the MVK, so a flash dump
// does not reveal it and a check-in needs an unlocked Key.
#pragma pack(push, 1)
struct DeviceConfigRecord {
  std::uint32_t magic;  // "KNDC"
  std::uint32_t seq;
  std::uint64_t last_checkin_utc;
  std::uint32_t unlocks_since_checkin;
  std::uint8_t keyboard_layout;  // 0 = US
  std::uint8_t ui_flags;         // bit 0: long press is NOT a PIN symbol (D2)
  std::uint8_t dock_paired;      // 1 if sealed_k_dock is valid
  std::uint8_t reserved0;
  std::uint8_t k_dock_nonce[12];
  std::uint8_t k_dock_ct[32];
  std::uint8_t k_dock_tag[16];
  std::uint8_t key_id[8];        // random, made once (ensure_key_id); all-zero = not set yet
  std::uint8_t pin_len;          // presses in the PIN (8..10, D2); 0 = default 8
  std::uint8_t output;           // 0..3 = BLE host slot, 4 = USB
  std::uint8_t reserved[26];
  std::uint32_t reserved1;
  std::uint32_t crc32;
};
#pragma pack(pop)
static_assert(sizeof(DeviceConfigRecord) == 128U, "config record must be 128 B (16 per page)");

class DeviceConfig {
 public:
  static constexpr std::uint32_t kPageA = 62U;
  static constexpr std::uint32_t kPageB = 63U;
  static constexpr std::uint32_t kMagic = 0x43444E4BU;  // "KNDC"

  DeviceConfig(hal::IFlash& flash, hal::IBattery& battery) noexcept
      : battery_(battery), log_(flash, kPageA, kPageB, sizeof(DeviceConfigRecord), kMagic) {}

  // Loads the newest record, or defaults (never checked in) if none.
  void load() noexcept;
  DeviceConfigRecord& data() noexcept { return rec_; }
  DeadManState dead_man() const noexcept { return {rec_.last_checkin_utc, rec_.unlocks_since_checkin}; }

  [[nodiscard]] Status save() noexcept;
  [[nodiscard]] Status note_unlock() noexcept;                 // ++unlocks_since_checkin, save
  [[nodiscard]] Status note_checkin(std::uint64_t utc) noexcept;  // reset counters, save

  // K_DOCK sealing with a 32 B key from VaultSession::derive_subkey("KND-KDOCK-v1").
  [[nodiscard]] Status seal_k_dock(const std::uint8_t subkey[32], const std::uint8_t k_dock[32],
                                   hal::ITrng& trng) noexcept;
  [[nodiscard]] Status open_k_dock(const std::uint8_t subkey[32], std::uint8_t k_dock[32]) const noexcept;
  [[nodiscard]] bool erase_all() noexcept { return log_.erase_all(); }

  // The Key's 8 B id that the Dock uses to tell its (up to 2) paired Keys
  // apart (PAIR_OFFER). Made from the TRNG the first time and kept for the
  // life of the device config: a Restore keeps it, a Hard Wipe (erase_all)
  // makes a new one at the next call.
  [[nodiscard]] Status ensure_key_id(hal::ITrng& trng) noexcept;
  bool has_key_id() const noexcept;
  const std::uint8_t* key_id() const noexcept { return rec_.key_id; }

  // Stores a newly paired K_DOCK (sealed) together with the check-in that
  // proved the Dock took it, in one record write. Replaces any earlier Dock:
  // a Key pairs with exactly one Dock.
  [[nodiscard]] Status save_pairing(const std::uint8_t subkey[32], const std::uint8_t k_dock[32],
                                    std::uint64_t checkin_utc, hal::ITrng& trng) noexcept;

 private:
  hal::IBattery& battery_;
  RecordLog log_;
  DeviceConfigRecord rec_{};
};

}  // namespace knd::vault
