#pragma once
// PIN strike log (protocols.md §1: pages 60..61, "append-only monotonic
// strike log written BEFORE PIN verification, 2 pages rotated on reset").
//
// STM32L4 flash cannot clear single bits: ECC makes the smallest write one
// 64-bit double-word, and an already-programmed double-word may only be
// overwritten with all-zeros. So each strike is one double-word:
//
//   dword 0      page header [u32 magic "KNDS"][u32 seq], written LAST on rotation
//   dword 1..255 0x0000000000000000 = strike
//                kSuccessMarker      = correct PIN, counter reset
//                kVoidMarker         = the strike before it does not count
//                0xFFFFFFFFFFFFFFFF  = unused
//                anything else       = torn write, counted as a strike (fail safe)
//
// The outstanding count = entries after the last success marker in the page
// with the highest valid seq. When a page fills up, the other page is erased,
// the outstanding strikes are copied, its header is written, and only then is
// the old page erased; a power cut at any point never loses a strike.

#include <cstdint>

#include "knd/vault/hal.hpp"
#include "knd/vault/status.hpp"

namespace knd::vault {

class StrikeLog {
 public:
  static constexpr std::uint32_t kPageA = 60U;
  static constexpr std::uint32_t kPageB = 61U;
  static constexpr std::uint64_t kSuccessMarker = 0x5A5AA5A5C3C33C3CULL;
  static constexpr std::uint64_t kVoidMarker = 0x3CC3A55A69965AA5ULL;

  StrikeLog(hal::IFlash& flash, hal::IBattery& battery) noexcept : flash_(flash), battery_(battery) {}

  // Scans flash. If neither page has a valid header: with no vault the log is
  // formatted (zero strikes); with a vault present it fails closed and
  // outstanding() reports the limit as reached.
  [[nodiscard]] Status load(bool vault_present) noexcept;

  // Number of failed attempts since the last success (or since format).
  std::uint32_t outstanding() const noexcept { return outstanding_; }

  // Persists one strike and reads it back. Must succeed BEFORE the PIN is
  // checked; on any error the caller must refuse the attempt.
  [[nodiscard]] Status record_strike() noexcept;

  // Takes back the last strike: the PIN was never checked, because the secure
  // element gave no answer. (It counts its own tries, so nobody gains one.)
  [[nodiscard]] Status void_strike() noexcept;

  // Persists a success marker (resets outstanding() to 0). Makes a new log if
  // there is none.
  [[nodiscard]] Status record_success() noexcept;

  [[nodiscard]] bool erase_all() noexcept;

 private:
  static constexpr std::uint32_t kMagic = 0x534E444BU;  // "KNDS"
  static constexpr std::uint32_t kDwordsPerPage = 256U;

  std::uint32_t page_addr(int which) const noexcept;
  Status append(std::uint64_t value) noexcept;
  Status rotate(std::uint32_t carry) noexcept;
  Status format() noexcept;

  hal::IFlash& flash_;
  hal::IBattery& battery_;
  int active_ = -1;  // 0 or 1
  std::uint32_t seq_ = 0;
  std::uint32_t next_ = 1;  // next free dword index in the active page
  std::uint32_t outstanding_ = 0;
};

}  // namespace knd::vault
