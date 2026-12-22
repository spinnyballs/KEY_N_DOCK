#pragma once
// Power-loss-safe A/B record log over two flash pages.
//
// Records are fixed-size, 8-byte multiples, laid out as
//   [u32 magic][u32 seq][ ... body ... ][u32 reserved][u32 crc32]
// and appended into the current page; when it is full the *other* page is
// erased and the next record starts there. The valid record with the highest
// `seq` wins. A record is programmed front to back, so the CRC double-word is
// written last: a torn write always fails its CRC and the previous record
// stays in force. Used for the vault header (pages 64/96) and the device
// config (pages 62/63).
//
// Wear: one page erase per (2048 / record_bytes) commits.

#include <cstddef>
#include <cstdint>

#include "knd/vault/hal.hpp"

namespace knd::vault {

class RecordLog {
 public:
  RecordLog(hal::IFlash& flash, std::uint32_t page_a, std::uint32_t page_b, std::size_t record_bytes,
            std::uint32_t magic) noexcept;

  // Scans both pages. Returns true and copies the newest valid record into
  // `out` (record_bytes long) if one exists.
  bool load(std::uint8_t* out) noexcept;

  // Appends `rec` (record_bytes long). Overwrites rec's seq (= newest + 1, or
  // `min_seq` if that is larger), magic and crc fields in place. Read-back
  // verified. `alone`: writes to the other page and then erases this one, so
  // that no older record stays readable (best effort, see drop_older()).
  [[nodiscard]] bool append(std::uint8_t* rec, std::uint32_t min_seq = 0U, bool alone = false) noexcept;

  // After load(): finishes an append(alone) that lost power before its erase.
  void drop_older() noexcept;

  // Erases both pages (wipe).
  [[nodiscard]] bool erase_all() noexcept;

  std::uint32_t latest_seq() const noexcept { return latest_seq_; }

 private:
  std::uint32_t addr(std::uint32_t page, std::size_t index) const noexcept;
  bool slot_blank(std::uint32_t page, std::size_t index) noexcept;
  bool slot_valid(std::uint32_t page, std::size_t index, std::uint8_t* tmp) noexcept;

  hal::IFlash& flash_;
  std::uint32_t pages_[2];
  std::size_t record_bytes_;
  std::uint32_t magic_;
  std::size_t per_page_;
  int live_page_ = -1;  // page slot (0/1) of the newest valid record
  // Write cursor after load(): page slot (0/1) and next index.
  int cur_page_ = -1;
  std::size_t next_index_ = 0;
  std::uint32_t latest_seq_ = 0;
  bool scanned_ = false;
};

std::uint32_t crc32(const std::uint8_t* data, std::size_t len) noexcept;
bool program_bytes(hal::IFlash& flash, std::uint32_t addr, const std::uint8_t* data,
                   std::size_t len) noexcept;  // 8-aligned addr/len, read-back verified

}  // namespace knd::vault
