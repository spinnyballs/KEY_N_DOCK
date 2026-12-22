#include "knd/vault/strike_log.hpp"

#include <cstring>

#include "knd/hw_config.hpp"

namespace knd::vault {
namespace {
std::uint64_t read_dword(hal::IFlash& f, std::uint32_t addr) noexcept {
  std::uint64_t v;
  std::uint8_t b[8];
  f.read(addr, b, 8);
  std::memcpy(&v, b, 8);
  return v;
}
bool write_dword(hal::IFlash& f, std::uint32_t addr, std::uint64_t v) noexcept {
  return f.program_dword(addr, v) && read_dword(f, addr) == v;
}
std::uint64_t header_value(std::uint32_t magic, std::uint32_t seq) noexcept {
  return static_cast<std::uint64_t>(magic) | (static_cast<std::uint64_t>(seq) << 32);
}
}  // namespace

std::uint32_t StrikeLog::page_addr(int which) const noexcept {
  return knd::hw::kFlashBaseAddr + (which == 0 ? kPageA : kPageB) * knd::hw::kFlashPageBytes;
}

Status StrikeLog::load(bool vault_present) noexcept {
  active_ = -1;
  seq_ = 0;
  for (int p = 0; p < 2; ++p) {
    // Read the header twice: a single glitched read must not pick a page.
    const std::uint64_t h = read_dword(flash_, page_addr(p));
    if (static_cast<std::uint32_t>(h) != kMagic) continue;
    if (read_dword(flash_, page_addr(p)) != h) continue;
    const auto seq = static_cast<std::uint32_t>(h >> 32);
    if (active_ < 0 || seq > seq_) {
      active_ = p;
      seq_ = seq;
    }
  }
  if (active_ < 0) {
    if (vault_present) {
      // A provisioned Key always has a strike log (provision() writes it).
      // No valid header here means erased, corrupted or glitched: fail
      // closed and report the limit as reached, so the next unlock wipes.
      outstanding_ = kDwordsPerPage - 1U;
      next_ = kDwordsPerPage;
      return Status::kOk;
    }
    // Fresh device with no vault: start from zero strikes.
    return format();
  }
  outstanding_ = 0;
  next_ = 1;
  const std::uint32_t base = page_addr(active_);
  for (std::uint32_t i = 1; i < kDwordsPerPage; ++i) {
    const std::uint64_t v = read_dword(flash_, base + i * 8U);
    // Unused. Don't stop here: a write that failed and left its double-word
    // blank makes a gap, with later entries behind it. (append() skips it.)
    if (v == ~0ULL) continue;
    next_ = i + 1U;
    if (v == kSuccessMarker) {
      outstanding_ = 0;
    } else if (v == kVoidMarker) {
      if (outstanding_ > 0U) --outstanding_;
    } else {
      ++outstanding_;  // 0 = strike; anything else = torn write, count it
    }
  }
  return Status::kOk;
}

Status StrikeLog::format() noexcept {
  if (battery_.aaa_millivolts() < knd::hw::kMinFlashWriteBattMv) return Status::kLowBattery;
  if (!flash_.erase_page(kPageA)) return Status::kFlashError;
  if (!write_dword(flash_, page_addr(0), header_value(kMagic, 1U))) return Status::kFlashError;
  // Page B may hold stale data; erase it so its header can never resurface.
  if (!flash_.erase_page(kPageB)) return Status::kFlashError;
  active_ = 0;
  seq_ = 1;
  next_ = 1;
  outstanding_ = 0;
  return Status::kOk;
}

Status StrikeLog::rotate(std::uint32_t carry) noexcept {
  if (carry > kDwordsPerPage - 2U) return Status::kInvalidArgument;  // never write past the page
  const int other = 1 - active_;
  const std::uint32_t base = page_addr(other);
  if (!flash_.erase_page(other == 0 ? kPageA : kPageB)) return Status::kFlashError;
  for (std::uint32_t i = 0; i < carry; ++i) {
    if (!write_dword(flash_, base + (1U + i) * 8U, 0ULL)) return Status::kFlashError;
  }
  // Commit point: the new page becomes active once its header is valid.
  if (!write_dword(flash_, base, header_value(kMagic, seq_ + 1U))) return Status::kFlashError;
  const int old = active_;
  active_ = other;
  seq_ += 1U;
  next_ = 1U + carry;
  // Old page holds nothing newer; erase it. A failure here is harmless.
  (void)flash_.erase_page(old == 0 ? kPageA : kPageB);
  return Status::kOk;
}

Status StrikeLog::append(std::uint64_t value) noexcept {
  if (active_ < 0) return Status::kFlashError;
  if (battery_.aaa_millivolts() < knd::hw::kMinFlashWriteBattMv) return Status::kLowBattery;
  if (next_ >= kDwordsPerPage) {
    // Saturate: a page holds 255 entries, and anything above kMaxPinAttempts
    // already means "wipe", so the exact count beyond 254 does not matter.
    std::uint32_t carry = (value == kSuccessMarker) ? 0U : outstanding_;
    if (carry > kDwordsPerPage - 2U) carry = kDwordsPerPage - 2U;
    const Status s = rotate(carry);
    if (s != Status::kOk) return s;
    if (value == kSuccessMarker) {
      outstanding_ = 0;
      return Status::kOk;  // a fresh page with zero carried strikes is the reset
    }
  }
  const std::uint32_t addr = page_addr(active_) + next_ * 8U;
  ++next_;  // consume the slot even on failure: it may hold partial data
  if (!write_dword(flash_, addr, value)) return Status::kFlashError;
  return Status::kOk;
}

Status StrikeLog::record_strike() noexcept {
  const std::uint32_t before = outstanding_;
  const Status s = append(0ULL);
  if (s == Status::kOk) {
    // Mirror what load() would count: one page holds at most 255 entries.
    outstanding_ = (before + 1U > kDwordsPerPage - 1U) ? kDwordsPerPage - 1U : before + 1U;
  }
  return s;
}

Status StrikeLog::void_strike() noexcept {
  if (outstanding_ == 0U) return Status::kOk;
  const Status s = append(kVoidMarker);
  if (s == Status::kOk) --outstanding_;
  return s;
}

Status StrikeLog::record_success() noexcept {
  // No log at all: erased by a wipe on a battery too low to write a new one,
  // or lost, and then load() counted it as full. This starts it again.
  if (active_ < 0) return format();
  const Status s = append(kSuccessMarker);
  if (s == Status::kOk) outstanding_ = 0;
  return s;
}

bool StrikeLog::erase_all() noexcept {
  const bool a = flash_.erase_page(kPageA);
  const bool b = flash_.erase_page(kPageB);
  active_ = -1;
  outstanding_ = 0;
  return a && b;
}

}  // namespace knd::vault
