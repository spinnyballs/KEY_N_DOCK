#pragma once
// Persistent device settings of the Key.
//
// The dead-man switch (Soft Lock after 30 days / 100 unlocks without a Dock
// check-in, Hard Wipe at 60 days / 200 unlocks) was removed on 2026-12-13
// (security D6, Roshan): with the ATECC608B enforcing the PIN try limit it
// stopped no realistic attacker, could be gamed through the clock, and mostly
// wiped the owner's own Key, forcing the 24 words out. It is replaced by a
// reminder on the home screen when the last Backup is over kBackupNagDays old,
// which never locks or wipes anything.

#include <cstdint>

#include "knd/vault/hal.hpp"
#include "knd/vault/record_log.hpp"
#include "knd/vault/status.hpp"

namespace knd::vault {

inline constexpr std::uint32_t kBackupNagDays = 30U;

// DeviceConfigRecord::ui_flags: this record was started at the end of a full
// wipe, with the Bluetooth bonds gone as well, and no vault has been made
// since. A Key without a vault and without this mark finishes the wipe at boot.
inline constexpr std::uint8_t kUiWiped = 2U;

// Persistent device config (protocols.md §1: pages 62..63, "A/B atomic Dock
// pairing key, keyboard layout, UI prefs").
// K_DOCK is stored sealed under a key derived from the MVK, so a flash dump
// does not reveal it and a check-in needs an unlocked Key.
#pragma pack(push, 1)
struct DeviceConfigRecord {
  std::uint32_t magic;  // "KNDC"
  std::uint32_t seq;
  std::uint64_t last_checkin_utc;       // last Dock check-in or pairing (clock sync)
  std::uint32_t unused_unlocks;         // was the dead-man unlock counter; unused since 2026-12-13
  std::uint8_t keyboard_layout;  // 0 = US
  std::uint8_t ui_flags;         // bit 0: long press is NOT a PIN symbol (D2); bit 1: kUiWiped
  std::uint8_t dock_paired;      // 1 if sealed_k_dock is valid
  std::uint8_t reserved0;
  std::uint8_t k_dock_nonce[12];
  std::uint8_t k_dock_ct[32];
  std::uint8_t k_dock_tag[16];
  std::uint8_t key_id[8];        // random, made once (ensure_key_id); all-zero = not set yet
  std::uint8_t pin_len;          // presses in the PIN (10 since security D2); 0 = default
  std::uint8_t output;           // 0..3 = BLE host slot, 4 = USB
  std::uint64_t last_backup_utc;   // last Backup export sent in full; 0 = never
  std::uint8_t reserved[18];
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
  std::uint64_t last_checkin_utc() const noexcept { return rec_.last_checkin_utc; }
  std::uint64_t last_backup_utc() const noexcept { return rec_.last_backup_utc; }

  [[nodiscard]] Status save() noexcept;
  [[nodiscard]] Status note_checkin(std::uint64_t utc) noexcept;  // records the check-in time, save
  [[nodiscard]] Status note_backup(std::uint64_t utc) noexcept;   // records the Backup time, save

  // K_DOCK sealing with a 32 B key from VaultSession::derive_subkey("KND-KDOCK-v1").
  [[nodiscard]] Status seal_k_dock(const std::uint8_t subkey[32], const std::uint8_t k_dock[32],
                                   hal::ITrng& trng) noexcept;
  [[nodiscard]] Status open_k_dock(const std::uint8_t subkey[32], std::uint8_t k_dock[32]) const noexcept;
  [[nodiscard]] bool erase_all() noexcept { return log_.erase_all(); }

  // The Key's 8 B id that the Dock uses to tell its (up to 2) paired Keys
  // apart (PAIR_OFFER). Made from the TRNG the first time and kept for the
  // life of the device config: a Restore keeps it, a wipe (erase_all)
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
