#include "knd/dock/storage.hpp"

#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::dock {

namespace {
constexpr std::uint32_t kStagingMagic = 0x4753444BU;  // "KDSG"
constexpr std::uint32_t kConfigMagic = 0x4344444BU;   // "KDDC"
constexpr std::size_t kMetaBytes = 4 + 4 + 2 + 32 + 4 + 4;  // magic..gen + crc = 50
constexpr std::size_t kSlotBytes = 4 + kKeyIdBytes + 32;                  // used(+pad), id, k = 44
constexpr std::size_t kConfigBytes = 4 + 4 + kMaxPairedKeys * kSlotBytes + 4;  // magic, seq, slots, crc = 100
constexpr std::size_t kConfigCrcAt = kConfigBytes - 4U;

bool all_ff(const std::uint8_t* p, std::size_t n) noexcept {
  std::uint8_t acc = 0xFFU;
  for (std::size_t i = 0; i < n; ++i) acc &= p[i];
  return acc == 0xFFU;
}

void encode_meta(const HelloInfo& h, std::uint8_t out[kMetaBytes]) noexcept {
  put32(out, kStagingMagic);
  put32(out + 4, h.total_bytes);
  put16(out + 8, h.total_chunks);
  std::memcpy(out + 10, h.sha256, 32);
  put32(out + 42, h.vault_gen);
  put32(out + 46, knd::proto::crc32_ieee(out, 46));
}
}  // namespace

// ---------------------------------------------------------------- BackupStaging

std::size_t BackupStaging::chunk_len(const HelloInfo& h, std::uint16_t seq) noexcept {
  if (seq >= h.total_chunks) return 0;
  const std::uint32_t off = static_cast<std::uint32_t>(seq) * kIrMaxPayload;
  const std::uint32_t rest = h.total_bytes - off;
  return rest < kIrMaxPayload ? rest : kIrMaxPayload;
}

void BackupStaging::load() noexcept {
  active_ = false;
  received_ = 0;
  std::uint8_t m[kMetaBytes];
  flash_.read(kStagingMetaAddr, m, sizeof(m));
  if (get32(m) != kStagingMagic || get32(m + 46) != knd::proto::crc32_ieee(m, 46)) return;
  info_.total_bytes = get32(m + 4);
  info_.total_chunks = get16(m + 8);
  std::memcpy(info_.sha256, m + 10, 32);
  info_.vault_gen = get32(m + 42);
  if (info_.total_bytes != kVaultEncBytes || info_.total_chunks != kVaultEncChunks) return;
  flash_.read(kStagingMetaAddr + kBitmapOffset, missing_, sizeof(missing_));
  for (std::uint16_t i = 0; i < info_.total_chunks; ++i) {
    if (has(i)) ++received_;
  }
  active_ = true;
}

bool BackupStaging::begin(const HelloInfo& h) noexcept {
  active_ = false;
  received_ = 0;
  if (h.total_bytes != kVaultEncBytes || h.total_chunks != kVaultEncChunks) return false;
  // Data first, meta last: a power cut anywhere leaves no valid meta, so the
  // half-erased area is never mistaken for a staged backup.
  if (!flash_.erase_sector(kStagingMetaAddr)) return false;
  for (std::uint32_t s = 0; s < kStagingDataSectors; ++s) {
    if (!flash_.erase_sector(kStagingDataAddr + s * kSector)) return false;
  }
  std::uint8_t m[kMetaBytes];
  encode_meta(h, m);
  if (!flash_.program(kStagingMetaAddr, m, sizeof(m))) return false;
  std::uint8_t back[kMetaBytes];
  flash_.read(kStagingMetaAddr, back, sizeof(back));
  if (std::memcmp(m, back, sizeof(m)) != 0) return false;
  info_ = h;
  std::memset(missing_, 0xFF, sizeof(missing_));
  active_ = true;
  return true;
}

bool BackupStaging::clear() noexcept {
  active_ = false;
  received_ = 0;
  return flash_.erase_sector(kStagingMetaAddr);
}

bool BackupStaging::has(std::uint16_t seq) const noexcept {
  if (seq >= kVaultEncChunks) return false;
  return (missing_[seq / 8U] & (1U << (seq % 8U))) == 0U;
}

BackupStaging::Put BackupStaging::put(std::uint16_t seq, const std::uint8_t* data,
                                      std::size_t len) noexcept {
  if (!active_ || seq >= info_.total_chunks || len != chunk_len(info_, seq)) return Put::kBadChunk;
  if (has(seq)) return Put::kDuplicate;
  const std::uint32_t addr = kStagingDataAddr + static_cast<std::uint32_t>(seq * kIrMaxPayload);
  std::uint8_t cur[kIrMaxPayload];
  flash_.read(addr, cur, len);
  if (!all_ff(cur, len)) return Put::kTorn;
  if (!flash_.program(addr, data, len)) return Put::kFlashError;
  flash_.read(addr, cur, len);
  if (std::memcmp(cur, data, len) != 0) return Put::kTorn;
  // Mark received only after the data is verified in flash.
  const std::uint32_t byte = seq / 8U;
  const std::uint8_t v = static_cast<std::uint8_t>(missing_[byte] & ~(1U << (seq % 8U)));
  if (!flash_.program(kStagingMetaAddr + kBitmapOffset + byte, &v, 1)) return Put::kFlashError;
  missing_[byte] = v;
  ++received_;
  return Put::kStored;
}

void BackupStaging::read(std::uint32_t offset, std::uint8_t* out, std::size_t len) noexcept {
  flash_.read(kStagingDataAddr + offset, out, len);
}

void BackupStaging::sha256(std::uint8_t out[32]) noexcept {
  knd::crypto::Sha256 h;
  h.init();
  std::uint8_t buf[256];
  for (std::uint32_t off = 0; off < info_.total_bytes; off += sizeof(buf)) {
    const std::size_t n = (info_.total_bytes - off) < sizeof(buf) ? (info_.total_bytes - off) : sizeof(buf);
    read(off, buf, n);
    h.update(buf, n);
  }
  h.final(out);
}

// ---------------------------------------------------------------- DockConfig

void DockConfig::load() noexcept {
  seq_ = 0;
  use_b_next_ = false;
  for (auto& sl : slots_) sl = PairedKey{};
  bool found = false;
  for (int i = 0; i < 2; ++i) {
    std::uint8_t r[kConfigBytes];
    flash_.read(i == 0 ? kConfigAddrA : kConfigAddrB, r, sizeof(r));
    if (get32(r) != kConfigMagic || get32(r + kConfigCrcAt) != knd::proto::crc32_ieee(r, kConfigCrcAt)) {
      continue;
    }
    const std::uint32_t s = get32(r + 4);
    if (found && s <= seq_) continue;
    found = true;
    seq_ = s;
    for (std::size_t k = 0; k < kMaxPairedKeys; ++k) {
      const std::uint8_t* p = r + 8 + k * kSlotBytes;
      slots_[k].used = p[0] == 1U;
      std::memcpy(slots_[k].key_id, p + 4, kKeyIdBytes);
      std::memcpy(slots_[k].k_dock, p + 4 + kKeyIdBytes, 32);
    }
    use_b_next_ = (i == 0);  // write the other sector next
    knd::crypto::wipe(r, sizeof(r));
  }
}

std::size_t DockConfig::paired_count() const noexcept {
  std::size_t n = 0;
  for (const auto& sl : slots_) n += sl.used ? 1U : 0U;
  return n;
}

int DockConfig::find(const std::uint8_t key_id[kKeyIdBytes]) const noexcept {
  for (std::size_t i = 0; i < kMaxPairedKeys; ++i) {
    if (slots_[i].used && std::memcmp(slots_[i].key_id, key_id, kKeyIdBytes) == 0) return static_cast<int>(i);
  }
  return -1;
}

int DockConfig::free_slot() const noexcept {
  for (std::size_t i = 0; i < kMaxPairedKeys; ++i) {
    if (!slots_[i].used) return static_cast<int>(i);
  }
  return -1;
}

bool DockConfig::save_slot(std::size_t i, const std::uint8_t key_id[kKeyIdBytes],
                           const std::uint8_t k[32]) noexcept {
  if (i >= kMaxPairedKeys) return false;
  PairedKey next[kMaxPairedKeys];
  for (std::size_t j = 0; j < kMaxPairedKeys; ++j) next[j] = slots_[j];
  next[i].used = true;
  std::memcpy(next[i].key_id, key_id, kKeyIdBytes);
  std::memcpy(next[i].k_dock, k, 32);
  const bool ok = write(next);
  knd::crypto::wipe(next, sizeof(next));
  return ok;
}

bool DockConfig::write(const PairedKey* slots) noexcept {
  std::uint8_t r[kConfigBytes] = {};
  put32(r, kConfigMagic);
  put32(r + 4, seq_ + 1U);
  for (std::size_t k = 0; k < kMaxPairedKeys; ++k) {
    std::uint8_t* p = r + 8 + k * kSlotBytes;
    p[0] = slots[k].used ? 1U : 0U;
    std::memcpy(p + 4, slots[k].key_id, kKeyIdBytes);
    std::memcpy(p + 4 + kKeyIdBytes, slots[k].k_dock, 32);
  }
  put32(r + kConfigCrcAt, knd::proto::crc32_ieee(r, kConfigCrcAt));
  const std::uint32_t addr = use_b_next_ ? kConfigAddrB : kConfigAddrA;
  bool ok = flash_.erase_sector(addr) && flash_.program(addr, r, sizeof(r));
  if (ok) {
    std::uint8_t back[kConfigBytes];
    flash_.read(addr, back, sizeof(back));
    ok = std::memcmp(r, back, sizeof(r)) == 0;
    knd::crypto::wipe(back, sizeof(back));
  }
  knd::crypto::wipe(r, sizeof(r));
  if (!ok) return false;
  seq_ += 1U;
  for (std::size_t k = 0; k < kMaxPairedKeys; ++k) slots_[k] = slots[k];
  use_b_next_ = !use_b_next_;
  return true;
}

}  // namespace knd::dock
