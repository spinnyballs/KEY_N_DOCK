#include "knd/vault/backup_image.hpp"

#include <cstring>

#include "knd/hw_config.hpp"

namespace knd::vault {

void VaultImage::read_body(std::uint32_t offset, std::uint8_t* out, std::size_t len) noexcept {
  const auto& hdr = export_hdr_;
  while (len > 0) {
    std::size_t n;
    if (offset < sizeof(HeaderRecord)) {
      n = sizeof(HeaderRecord) - offset;
      if (n > len) n = len;
      std::memcpy(out, reinterpret_cast<const std::uint8_t*>(&hdr) + offset, n);
    } else {
      const std::uint32_t rel = offset - static_cast<std::uint32_t>(sizeof(HeaderRecord));
      const std::uint32_t p = 1U + rel / 2048U;  // logical page 1..31
      const std::uint32_t in_page = rel % 2048U;
      n = 2048U - in_page;
      if (n > len) n = len;
      const bool in_b = ((hdr.live_map >> (p - 1U)) & 1U) != 0U;
      const std::uint32_t phys = (in_b ? kBankBFirstPage : kBankAFirstPage) + p;
      flash_.read(knd::hw::kFlashBaseAddr + phys * 2048U + in_page, out, n);
    }
    offset += static_cast<std::uint32_t>(n);
    out += n;
    len -= n;
  }
}

Status VaultImage::prepare(VaultSession& session) noexcept {
  if (!store_.provisioned()) return Status::kNotProvisioned;
  // Exported header: the PIN wrap is zeroed. Restore always uses the 24-word
  // Backup Key, so the file never needs it, and a stolen microSD then holds
  // nothing that the PIN (plus a Key's ATECC608B) could open.
  export_hdr_ = store_.header();
  std::memset(&export_hdr_.keys.pin_wrap, 0, sizeof(export_hdr_.keys.pin_wrap));
  // The same goes for cm_link: it belongs to this Key's secure element, and a
  // Restore makes a new one from the words. Left in the file, it would give
  // whoever learns the vault key the element's owner root as well.
  std::memset(export_hdr_.keys.cm_link, 0, sizeof(export_hdr_.keys.cm_link));
  export_hdr_.crc32 = crc32(reinterpret_cast<const std::uint8_t*>(&export_hdr_),
                            sizeof(HeaderRecord) - 4U);
  std::uint8_t k_file[32];
  const Status s = session.derive_subkey(kFileMacLabel, k_file);
  if (s != Status::kOk) return s;
  crypto::HmacSha256 m;
  m.init(k_file, sizeof(k_file));
  crypto::wipe(k_file, sizeof(k_file));
  std::uint8_t buf[64];
  const std::uint32_t body = kImageBytes - 32U;
  for (std::uint32_t off = 0; off < body; off += sizeof(buf)) {
    const std::size_t n = (body - off) < sizeof(buf) ? (body - off) : sizeof(buf);
    read_body(off, buf, n);
    m.update(buf, n);
  }
  m.final(mac_);
  ready_ = true;
  return Status::kOk;
}

void VaultImage::read(std::uint32_t offset, std::uint8_t* out, std::size_t len) noexcept {
  const std::uint32_t body = kImageBytes - 32U;
  if (offset < body) {
    const std::size_t n = (body - offset) < len ? (body - offset) : len;
    read_body(offset, out, n);
    out += n;
    len -= n;
    offset += static_cast<std::uint32_t>(n);
  }
  if (len > 0) std::memcpy(out, mac_ + (offset - body), len);
}

Status verify_image(const std::uint8_t* image, std::size_t len,
                    const std::uint8_t backup_key[kBackupKeyBytes], std::uint8_t mvk_out[32]) noexcept {
  crypto::wipe(mvk_out, 32);
  if (len != kImageBytes) return Status::kInvalidArgument;
  HeaderRecord hdr;
  std::memcpy(&hdr, image, sizeof(hdr));
  if (hdr.magic != kHeaderMagic || hdr.format_version != kFormatVersion ||
      hdr.record_bytes != sizeof(HeaderRecord) ||
      hdr.crc32 != crc32(image, sizeof(HeaderRecord) - 4U)) {
    return Status::kAuthFailed;
  }
  if (!VaultSession::unwrap_backup(hdr.keys, backup_key, mvk_out)) return Status::kAuthFailed;
  std::uint8_t k_file[32];
  crypto::hmac_sha256(mvk_out, 32, reinterpret_cast<const std::uint8_t*>(kFileMacLabel),
                      sizeof(kFileMacLabel) - 1U, k_file);
  std::uint8_t mac[32];
  crypto::hmac_sha256(k_file, sizeof(k_file), image, len - 32U, mac);
  const bool ok = crypto::ct_equal(mac, image + len - 32U, 32);
  crypto::wipe(k_file, sizeof(k_file));
  crypto::wipe(mac, sizeof(mac));
  if (!ok) {
    crypto::wipe(mvk_out, 32);
    return Status::kAuthFailed;
  }
  return Status::kOk;
}

}  // namespace knd::vault
