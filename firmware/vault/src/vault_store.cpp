#include "knd/vault/vault_store.hpp"

#include <cstring>

#include "knd/hw_config.hpp"

namespace knd::vault {

VaultStore::VaultStore(hal::IFlash& flash, hal::IBattery& battery, hal::ITrng& trng) noexcept
    : flash_(flash),
      battery_(battery),
      trng_(trng),
      log_(flash, kBankAFirstPage, kBankBFirstPage, sizeof(HeaderRecord), kHeaderMagic) {}

bool VaultStore::battery_ok() noexcept {
  return battery_.aaa_millivolts() >= knd::hw::kMinFlashWriteBattMv;
}

std::uint32_t VaultStore::data_page_index(std::uint32_t page_in_bank, bool bank_b) const noexcept {
  return (bank_b ? kBankBFirstPage : kBankAFirstPage) + page_in_bank;
}

Status VaultStore::load() noexcept {
  HeaderRecord rec;
  provisioned_ = false;
  if (!log_.load(reinterpret_cast<std::uint8_t*>(&rec))) return Status::kNotProvisioned;
  if (rec.format_version != kFormatVersion || rec.record_bytes != sizeof(HeaderRecord)) {
    return Status::kNotProvisioned;  // unknown future format: refuse rather than guess
  }
  header_ = rec;
  provisioned_ = true;
  return Status::kOk;
}

Status VaultStore::commit_header(std::uint32_t new_live_map, const KeyBlock& keys,
                                 std::uint32_t min_generation) noexcept {
  HeaderRecord rec{};
  std::memset(&rec, 0, sizeof(rec));
  rec.format_version = kFormatVersion;
  rec.record_bytes = sizeof(HeaderRecord);
  rec.live_map = new_live_map;
  rec.keys = keys;
  if (!log_.append(reinterpret_cast<std::uint8_t*>(&rec), min_generation)) return Status::kFlashError;
  header_ = rec;  // append() filled magic, generation (seq) and crc
  provisioned_ = true;
  return Status::kOk;
}

Status VaultStore::format(const KeyBlock& keys) noexcept {
  if (!battery_ok()) return Status::kLowBattery;
  if (!wipe()) return Status::kFlashError;
  return commit_header(0U, keys);
}

Status VaultStore::update_keys(const KeyBlock& keys) noexcept {
  if (!provisioned_) return Status::kNotProvisioned;
  if (!battery_ok()) return Status::kLowBattery;
  return commit_header(header_.live_map, keys);
}

std::uint32_t VaultStore::slot_addr(std::uint16_t slot) const noexcept {
  const std::uint32_t p = 1U + slot / kSlotsPerPage;
  const bool in_b = ((header_.live_map >> (p - 1U)) & 1U) != 0U;
  return knd::hw::kFlashBaseAddr + data_page_index(p, in_b) * knd::hw::kFlashPageBytes +
         (slot % kSlotsPerPage) * static_cast<std::uint32_t>(kSlotSizeBytes);
}

void VaultStore::read_raw_slot(std::uint16_t slot, EncryptedSlot& out) noexcept {
  flash_.read(slot_addr(slot), reinterpret_cast<std::uint8_t*>(&out), sizeof(out));
}

bool VaultStore::slot_in_use(std::uint16_t slot) noexcept {
  if (!provisioned_ || slot >= kMaxEntries) return false;
  EncryptedSlot raw;
  read_raw_slot(slot, raw);
  const auto* b = reinterpret_cast<const std::uint8_t*>(&raw);
  for (std::size_t i = 0; i < sizeof(raw); ++i) {
    if (b[i] != 0xFFU) return true;
  }
  return false;
}

int VaultStore::find_free_slot() noexcept {
  for (std::uint16_t s = 0; s < kMaxEntries; ++s) {
    if (!slot_in_use(s)) return s;
  }
  return -1;
}

Status VaultStore::read_entry(const std::uint8_t mvk[32], std::uint16_t slot,
                              EntryPlaintext& out) noexcept {
  std::memset(&out, 0, sizeof(out));
  if (!provisioned_) return Status::kNotProvisioned;
  if (slot >= kMaxEntries) return Status::kInvalidArgument;
  if (!slot_in_use(slot)) return Status::kEmpty;
  EncryptedSlot raw;
  read_raw_slot(slot, raw);
  // Cheap structural checks before the MAC (the MAC covers these bytes anyway).
  if (raw.aad.slot_id != slot || (raw.aad.record_version != kRecordVersion && raw.aad.record_version != kRecordVersionWide) || raw.aad.flags != 0U ||
      raw.aad.vault_generation > header_.generation) {
    return Status::kAuthFailed;
  }
  const bool ok = crypto::aead_open(mvk, raw.nonce, reinterpret_cast<const std::uint8_t*>(&raw.aad),
                                    sizeof(raw.aad), raw.ciphertext, sizeof(raw.ciphertext), raw.tag,
                                    reinterpret_cast<std::uint8_t*>(&out));
  return ok ? Status::kOk : Status::kAuthFailed;
}

Status VaultStore::write_entry(const std::uint8_t mvk[32], std::uint16_t slot,
                               const EntryPlaintext* entry) noexcept {
  if (!provisioned_) return Status::kNotProvisioned;
  if (slot >= kMaxEntries) return Status::kInvalidArgument;
  if (!battery_ok()) return Status::kLowBattery;

  const std::uint32_t p = 1U + slot / kSlotsPerPage;
  const bool src_b = ((header_.live_map >> (p - 1U)) & 1U) != 0U;
  const std::uint32_t src_page = data_page_index(p, src_b);
  const std::uint32_t dst_page = data_page_index(p, !src_b);
  const std::uint32_t page_bytes = knd::hw::kFlashPageBytes;

  flash_.read(knd::hw::kFlashBaseAddr + src_page * page_bytes, page_buf_, page_bytes);
  auto* dst_slot = reinterpret_cast<EncryptedSlot*>(page_buf_ + (slot % kSlotsPerPage) * kSlotSizeBytes);

  if (entry == nullptr) {
    std::memset(dst_slot, 0xFF, sizeof(*dst_slot));
  } else {
    EncryptedSlot sealed{};
    if (!trng_.fill(sealed.nonce, sizeof(sealed.nonce))) {
      crypto::wipe(page_buf_, sizeof(page_buf_));
      return Status::kTrngError;
    }
    sealed.aad.vault_generation = header_.generation + 1U;  // the generation this commit gets
    sealed.aad.slot_id = slot;
    sealed.aad.record_version = record_version_for(entry->entry_flags);
    sealed.aad.flags = 0U;
    crypto::aead_seal(mvk, sealed.nonce, reinterpret_cast<const std::uint8_t*>(&sealed.aad),
                      sizeof(sealed.aad), reinterpret_cast<const std::uint8_t*>(entry),
                      sizeof(*entry), sealed.ciphertext, sealed.tag);
    std::memcpy(dst_slot, &sealed, sizeof(sealed));
  }

  Status st = Status::kOk;
  if ((!page_blank(dst_page) && !flash_.erase_page(dst_page)) ||
      !program_bytes(flash_, knd::hw::kFlashBaseAddr + dst_page * page_bytes, page_buf_, page_bytes)) {
    st = Status::kFlashError;
  }
  crypto::wipe(page_buf_, sizeof(page_buf_));
  if (st != Status::kOk) return st;
  st = commit_header(header_.live_map ^ (1U << (p - 1U)), header_.keys);
  if (st != Status::kOk) return st;
  // Scrub the superseded copy now so deleted/edited ciphertext does not linger
  // in flash. Wear is unchanged: the next commit to this page would erase it
  // anyway (and skips the erase when it finds the page blank).
  (void)flash_.erase_page(src_page);
  return Status::kOk;
}

bool VaultStore::page_blank(std::uint32_t page) noexcept {
  std::uint8_t tmp[64];
  const std::uint32_t base = knd::hw::kFlashBaseAddr + page * knd::hw::kFlashPageBytes;
  for (std::uint32_t off = 0; off < knd::hw::kFlashPageBytes; off += sizeof(tmp)) {
    flash_.read(base + off, tmp, sizeof(tmp));
    for (auto b : tmp) {
      if (b != 0xFFU) return false;
    }
  }
  return true;
}

bool VaultStore::wipe() noexcept {
  // Header pages first: once both are blank nothing below can be selected.
  bool ok = log_.erase_all();
  for (std::uint32_t i = 1; i < kPagesPerBank; ++i) {
    ok = flash_.erase_page(kBankAFirstPage + i) && ok;
    ok = flash_.erase_page(kBankBFirstPage + i) && ok;
  }
  provisioned_ = false;
  std::memset(&header_, 0, sizeof(header_));
  return ok;
}

// ------------------------------------------------------------------ Restore staging

namespace {
constexpr std::uint32_t kDataPagesMask = (1U << (kPagesPerBank - 1U)) - 1U;  // bits for pages 1..31
}

std::uint32_t VaultStore::staging_page(std::uint32_t p) const noexcept {
  const std::uint32_t live_map = provisioned_ ? header_.live_map : 0U;
  const bool live_b = ((live_map >> (p - 1U)) & 1U) != 0U;
  return data_page_index(p, !live_b);
}

Status VaultStore::stage_page(std::uint32_t p, const std::uint8_t data[2048]) noexcept {
  if (p < 1U || p >= kPagesPerBank) return Status::kInvalidArgument;
  if (!battery_ok()) return Status::kLowBattery;
  const std::uint32_t page = staging_page(p);
  if (!page_blank(page) && !flash_.erase_page(page)) return Status::kFlashError;
  if (!program_bytes(flash_, knd::hw::kFlashBaseAddr + page * knd::hw::kFlashPageBytes, data,
                     knd::hw::kFlashPageBytes)) {
    return Status::kFlashError;
  }
  return Status::kOk;
}

Status VaultStore::commit_restore(const KeyBlock& keys, std::uint32_t min_generation) noexcept {
  if (!battery_ok()) return Status::kLowBattery;
  const std::uint32_t old_map = provisioned_ ? header_.live_map : 0U;
  const std::uint32_t new_map = (~old_map) & kDataPagesMask;
  const Status st = commit_header(new_map, keys, min_generation);
  if (st != Status::kOk) return st;
  // Scrub the replaced vault's pages (they are the new staging copies).
  for (std::uint32_t p = 1; p < kPagesPerBank; ++p) {
    (void)flash_.erase_page(data_page_index(p, ((old_map >> (p - 1U)) & 1U) != 0U));
  }
  return Status::kOk;
}

void VaultStore::discard_staging() noexcept {
  for (std::uint32_t p = 1; p < kPagesPerBank; ++p) {
    const std::uint32_t page = staging_page(p);
    if (!page_blank(page)) (void)flash_.erase_page(page);
  }
}

}  // namespace knd::vault
