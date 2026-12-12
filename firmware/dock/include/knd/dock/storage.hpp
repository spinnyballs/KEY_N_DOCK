#pragma once
// Dock-side persistent state in the RP2040's QSPI NOR flash (U102):
//  - BackupStaging: the vault.enc being received, kept across a lifted Key or
//    a power cut, and only discarded for a *different* backup after the user
//    confirms (Roshan, 2026-12-09). Cleared after a verified microSD save.
//  - DockConfig: up to 2 paired Keys (key id + K_DOCK each), A/B records,
//    power-loss safe. The Dock is trusted and K_DOCK is sent and stored as is
//    (Roshan, 2026-12-10: on-device encryption on the Key is enough).

#include <cstddef>
#include <cstdint>

#include "knd/dock/hal.hpp"
#include "knd/dock/ir_layout.hpp"

namespace knd::dock {

// vault.enc is a fixed 63,712 B snapshot (protocols.md §3.3) = 996 chunks.
inline constexpr std::uint32_t kVaultEncBytes = 63712U;
inline constexpr std::uint16_t kVaultEncChunks =
    static_cast<std::uint16_t>((kVaultEncBytes + kIrMaxPayload - 1U) / kIrMaxPayload);

// Flash map (offsets from the start of the QSPI flash). Placed at the top of
// the first 4 MB so it fits both the W25Q32 (Rev A U102) and the W25Q64
// (final Dock); the firmware image lives at 0 and must stay below
// kDockDataBase. The modular dev board's stock Raspberry Pi Pico has only
// 2 MB (W25Q16), so its build sets KND_DOCK_FLASH_TOP=0x200000 and the same
// 80 KB map moves to the top of 2 MB.
#ifndef KND_DOCK_FLASH_TOP
#define KND_DOCK_FLASH_TOP 0x400000U
#endif
inline constexpr std::uint32_t kSector = hal::INorFlash::kSectorBytes;
inline constexpr std::uint32_t kDockFlashTop = KND_DOCK_FLASH_TOP;
inline constexpr std::uint32_t kDockDataBase = kDockFlashTop - 0x14000U;     // 0x3EC000 on 4 MB
inline constexpr std::uint32_t kStagingMetaAddr = kDockDataBase;            // 1 sector
inline constexpr std::uint32_t kStagingDataAddr = kDockDataBase + kSector;  // 16 sectors
inline constexpr std::uint32_t kStagingDataSectors = 16U;
inline constexpr std::uint32_t kConfigAddrA = kDockFlashTop - 2U * kSector;  // 0x3FE000 on 4 MB
inline constexpr std::uint32_t kConfigAddrB = kDockFlashTop - kSector;       // 0x3FF000 on 4 MB
static_assert(kDockFlashTop == 0x400000U || kDockFlashTop == 0x200000U, "flash top: 4 MB or 2 MB");
static_assert(kStagingDataSectors * kSector >= kVaultEncBytes, "staging too small");
static_assert(kStagingDataAddr + kStagingDataSectors * kSector <= kConfigAddrA, "map overlap");

class BackupStaging {
 public:
  enum class Put : std::uint8_t { kStored, kDuplicate, kBadChunk, kTorn, kFlashError };

  explicit BackupStaging(hal::INorFlash& flash) noexcept : flash_(flash) {}

  // Reads the staged backup (if any) back from flash after power-up.
  void load() noexcept;
  bool active() const noexcept { return active_; }
  const HelloInfo& info() const noexcept { return info_; }

  // Erases the staging area and starts collecting `h`. Only call after the
  // receiver has applied the confirm-before-overwrite rule.
  [[nodiscard]] bool begin(const HelloInfo& h) noexcept;
  [[nodiscard]] bool clear() noexcept;

  // Stores chunk `seq` (data must be its exact length). kTorn means the chunk's
  // flash area is not erased although the chunk isn't marked received (power
  // cut mid-program); the caller restarts this same backup with begin().
  Put put(std::uint16_t seq, const std::uint8_t* data, std::size_t len) noexcept;
  bool has(std::uint16_t seq) const noexcept;
  std::uint16_t received() const noexcept { return received_; }
  bool complete() const noexcept { return active_ && received_ == info_.total_chunks; }

  void read(std::uint32_t offset, std::uint8_t* out, std::size_t len) noexcept;
  // SHA-256 of the staged bytes, read back from flash.
  void sha256(std::uint8_t out[32]) noexcept;

  static std::size_t chunk_len(const HelloInfo& h, std::uint16_t seq) noexcept;

 private:
  static constexpr std::uint32_t kBitmapOffset = 256U;  // in the meta sector
  static constexpr std::size_t kBitmapBytes = (kVaultEncChunks + 7U) / 8U;
  hal::INorFlash& flash_;
  HelloInfo info_{};
  std::uint8_t missing_[kBitmapBytes] = {};  // 1 = not received (NOR erased state)
  std::uint16_t received_ = 0;
  bool active_ = false;
};

// Roshan (2026-12-10): a Key pairs with one Dock, but a Dock serves up to 2
// active Keys (e.g. a main and a backup Key sharing the same vault).
inline constexpr std::size_t kMaxPairedKeys = 2U;

struct PairedKey {
  bool used;
  std::uint8_t key_id[kKeyIdBytes];
  std::uint8_t k_dock[32];
};

class DockConfig {
 public:
  explicit DockConfig(hal::INorFlash& flash) noexcept : flash_(flash) {}
  void load() noexcept;
  std::size_t paired_count() const noexcept;
  const PairedKey& slot(std::size_t i) const noexcept { return slots_[i]; }
  // Slot holding `key_id`, or -1.
  int find(const std::uint8_t key_id[kKeyIdBytes]) const noexcept;
  // First unused slot, or -1 when all kMaxPairedKeys are taken.
  int free_slot() const noexcept;
  // Writes slot `i` (all slots go into one new record in the older of the two
  // sectors, then it is read back).
  [[nodiscard]] bool save_slot(std::size_t i, const std::uint8_t key_id[kKeyIdBytes],
                               const std::uint8_t k[32]) noexcept;

 private:
  [[nodiscard]] bool write(const PairedKey* slots) noexcept;
  hal::INorFlash& flash_;
  std::uint32_t seq_ = 0;
  bool use_b_next_ = false;
  PairedKey slots_[kMaxPairedKeys] = {};
};

}  // namespace knd::dock
