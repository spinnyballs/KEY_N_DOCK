#include "knd/vault/record_log.hpp"

#include <cstring>

#include "knd/hw_config.hpp"
#include "knd/protocols.hpp"
#include "knd/vault/crypto.hpp"

namespace knd::vault {
namespace {
constexpr std::size_t kMaxRecord = 256U;

inline std::uint32_t rd32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
inline void wr32(std::uint8_t* p, std::uint32_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v);
  p[1] = static_cast<std::uint8_t>(v >> 8);
  p[2] = static_cast<std::uint8_t>(v >> 16);
  p[3] = static_cast<std::uint8_t>(v >> 24);
}
}  // namespace

std::uint32_t crc32(const std::uint8_t* data, std::size_t len) noexcept {
  return knd::proto::crc32_ieee(data, len);
}

bool program_bytes(hal::IFlash& flash, std::uint32_t addr, const std::uint8_t* data,
                   std::size_t len) noexcept {
  if ((addr & 7U) != 0U || (len & 7U) != 0U) return false;
  for (std::size_t off = 0; off < len; off += 8) {
    std::uint64_t v;
    std::memcpy(&v, data + off, 8);  // STM32 and x86 are both little-endian
    if (v == ~0ULL) continue;         // erased already; skipping keeps the dword re-programmable
    if (!flash.program_dword(addr + static_cast<std::uint32_t>(off), v)) return false;
  }
  // Read-back verify.
  std::uint8_t tmp[64];
  for (std::size_t off = 0; off < len; off += sizeof(tmp)) {
    const std::size_t n = (len - off) < sizeof(tmp) ? (len - off) : sizeof(tmp);
    flash.read(addr + static_cast<std::uint32_t>(off), tmp, n);
    if (std::memcmp(tmp, data + off, n) != 0) {
      crypto::wipe(tmp, sizeof(tmp));
      return false;
    }
  }
  crypto::wipe(tmp, sizeof(tmp));
  return true;
}

RecordLog::RecordLog(hal::IFlash& flash, std::uint32_t page_a, std::uint32_t page_b,
                     std::size_t record_bytes, std::uint32_t magic) noexcept
    : flash_(flash),
      pages_{page_a, page_b},
      record_bytes_(record_bytes),
      magic_(magic),
      per_page_(knd::hw::kFlashPageBytes / record_bytes) {}

std::uint32_t RecordLog::addr(std::uint32_t page, std::size_t index) const noexcept {
  return knd::hw::kFlashBaseAddr + page * knd::hw::kFlashPageBytes +
         static_cast<std::uint32_t>(index * record_bytes_);
}

bool RecordLog::slot_blank(std::uint32_t page, std::size_t index) noexcept {
  std::uint8_t tmp[kMaxRecord];
  flash_.read(addr(page, index), tmp, record_bytes_);
  for (std::size_t i = 0; i < record_bytes_; ++i) {
    if (tmp[i] != 0xFFU) return false;
  }
  return true;
}

bool RecordLog::slot_valid(std::uint32_t page, std::size_t index, std::uint8_t* tmp) noexcept {
  flash_.read(addr(page, index), tmp, record_bytes_);
  if (rd32(tmp) != magic_) return false;
  return rd32(tmp + record_bytes_ - 4) == crc32(tmp, record_bytes_ - 4);
}

bool RecordLog::load(std::uint8_t* out) noexcept {
  if (record_bytes_ > kMaxRecord || record_bytes_ < 16 || (record_bytes_ & 7U) != 0U) return false;
  std::uint8_t tmp[kMaxRecord];
  bool found = false;
  cur_page_ = -1;
  live_page_ = -1;
  next_index_ = 0;
  latest_seq_ = 0;
  for (int p = 0; p < 2; ++p) {
    for (std::size_t i = 0; i < per_page_; ++i) {
      if (!slot_valid(pages_[p], i, tmp)) continue;
      const std::uint32_t seq = rd32(tmp + 4);
      if (!found || seq > latest_seq_) {
        found = true;
        latest_seq_ = seq;
        cur_page_ = p;
        if (out != nullptr) std::memcpy(out, tmp, record_bytes_);
      }
    }
  }
  if (found) {
    // Next free slot = one past the last non-blank slot in the current page.
    next_index_ = per_page_;
    for (std::size_t i = per_page_; i-- > 0;) {
      if (!slot_blank(pages_[cur_page_], i)) {
        next_index_ = i + 1;
        break;
      }
    }
  }
  live_page_ = cur_page_;
  crypto::wipe(tmp, sizeof(tmp));
  scanned_ = true;
  return found;
}

bool RecordLog::append(std::uint8_t* rec, std::uint32_t min_seq, bool alone) noexcept {
  if (!scanned_) load(nullptr);
  const bool had_record = live_page_ >= 0;
  std::uint32_t seq = had_record ? latest_seq_ + 1U : 1U;
  if (seq < min_seq) seq = min_seq;
  wr32(rec, magic_);
  wr32(rec + 4, seq);
  wr32(rec + record_bytes_ - 4, crc32(rec, record_bytes_ - 4));

  int page = cur_page_;
  std::size_t index = next_index_;
  if (!had_record || index >= per_page_ || alone) {
    // Start the page without the newest record. After a failed append() that
    // can be the one the cursor is in.
    page = had_record ? 1 - live_page_ : 0;
    index = 0;
    if (!flash_.erase_page(pages_[page])) return false;
  }
  // Consume the slot even if programming fails: it may now hold partial data.
  cur_page_ = page;
  next_index_ = index + 1;
  if (!program_bytes(flash_, addr(pages_[page], index), rec, record_bytes_)) {
    if (!had_record) cur_page_ = -1;
    return false;
  }
  latest_seq_ = seq;
  const int old = live_page_;
  live_page_ = page;
  if (alone && old >= 0) (void)flash_.erase_page(pages_[old]);
  return true;
}

void RecordLog::drop_older() noexcept {
  // Only in the one state that such a cut leaves: a page with just the newest
  // record, and older ones in the other page.
  if (!scanned_ || live_page_ < 0 || next_index_ != 1U) return;
  std::uint8_t tmp[kMaxRecord];
  const std::uint32_t other = pages_[1 - live_page_];
  bool older = false;
  for (std::size_t i = 0; i < per_page_ && !older; ++i) older = slot_valid(other, i, tmp);
  crypto::wipe(tmp, sizeof(tmp));
  if (older) (void)flash_.erase_page(other);
}

bool RecordLog::erase_all() noexcept {
  const bool a = flash_.erase_page(pages_[0]);
  const bool b = flash_.erase_page(pages_[1]);
  cur_page_ = -1;
  live_page_ = -1;
  next_index_ = 0;
  latest_seq_ = 0;
  scanned_ = true;
  return a && b;
}

}  // namespace knd::vault
