#include "knd/vault/vault_session.hpp"

#include <cstring>

namespace knd::vault {
namespace {
constexpr std::uint8_t kPurposePin = 0x01U;
constexpr std::uint8_t kPurposeBackup = 0x02U;
constexpr char kLabelPin[] = "KND-KEK-PIN-v1";
constexpr char kLabelBackup[] = "KND-KEK-BACKUP-v1";

// aad = magic(4) || format_version(2) || kdf_iterations(4) || salt(16) || purpose(1)
constexpr std::size_t kWrapAadBytes = 27U;
void wrap_aad(const KeyBlock& kb, std::uint8_t purpose, std::uint8_t out[kWrapAadBytes]) noexcept {
  const std::uint32_t magic = kHeaderMagic;
  const std::uint16_t ver = kFormatVersion;
  std::memcpy(out, &magic, 4);
  std::memcpy(out + 4, &ver, 2);
  std::memcpy(out + 6, &kb.kdf_iterations, 4);
  std::memcpy(out + 10, kb.salt, 16);
  out[26] = purpose;
}
}  // namespace

Status VaultSession::begin() noexcept {
  lock();
  // Vault first: the strike log needs to know whether a vault exists so a
  // missing log on a provisioned Key fails closed instead of reading as zero.
  const Status vs = store_.load();
  const Status s = strikes_.load(store_.provisioned());
  if (s != Status::kOk) return s;
  // At (or past) the limit: wipe now rather than at the next PIN entry.
  if (store_.provisioned() && strikes_.outstanding() >= kMaxPinAttempts) return wipe();
  return vs;
}

Status VaultSession::derive_kek_pin(const std::uint8_t* pin, std::size_t pin_len,
                                    const KeyBlock& kb, std::uint8_t kek[32]) noexcept {
  std::uint8_t stretched[32];
  std::uint8_t bound[32];
  crypto::pbkdf2_sha256(pin, pin_len, kb.salt, sizeof(kb.salt), kb.kdf_iterations, stretched,
                        sizeof(stretched));
  if (!binder_.bind(stretched, bound)) {
    crypto::wipe(stretched, sizeof(stretched));
    crypto::wipe(bound, sizeof(bound));
    return Status::kBinderError;
  }
  crypto::HmacSha256 m;
  m.init(bound, sizeof(bound));
  m.update(reinterpret_cast<const std::uint8_t*>(kLabelPin), sizeof(kLabelPin) - 1U);
  m.update(stretched, sizeof(stretched));
  m.final(kek);
  crypto::wipe(stretched, sizeof(stretched));
  crypto::wipe(bound, sizeof(bound));
  return Status::kOk;
}

void VaultSession::derive_kek_backup(const std::uint8_t backup_key[32], const KeyBlock& kb,
                                     std::uint8_t kek[32]) noexcept {
  crypto::HmacSha256 m;
  m.init(backup_key, 32);
  m.update(reinterpret_cast<const std::uint8_t*>(kLabelBackup), sizeof(kLabelBackup) - 1U);
  m.update(kb.salt, sizeof(kb.salt));
  m.final(kek);
}

Status VaultSession::wrap(const std::uint8_t kek[32], const KeyBlock& kb, std::uint8_t purpose,
                          WrappedKey& out) noexcept {
  if (!trng_.fill(out.nonce, sizeof(out.nonce))) return Status::kTrngError;
  std::uint8_t aad[kWrapAadBytes];
  wrap_aad(kb, purpose, aad);
  crypto::aead_seal(kek, out.nonce, aad, sizeof(aad), mvk_, sizeof(mvk_), out.ct, out.tag);
  return Status::kOk;
}

bool VaultSession::unwrap(const std::uint8_t kek[32], const KeyBlock& kb, std::uint8_t purpose,
                          const WrappedKey& in, std::uint8_t mvk[32]) noexcept {
  std::uint8_t aad[kWrapAadBytes];
  wrap_aad(kb, purpose, aad);
  return crypto::aead_open(kek, in.nonce, aad, sizeof(aad), in.ct, sizeof(in.ct), in.tag, mvk);
}

Status VaultSession::provision(const std::uint8_t* pin, std::size_t pin_len,
                               const std::uint8_t backup_key[kBackupKeyBytes],
                               std::uint32_t kdf_iterations) noexcept {
  if (pin == nullptr || pin_len == 0U || pin_len > kMaxPinBytes || kdf_iterations == 0U) {
    return Status::kInvalidArgument;
  }
  lock();
  KeyBlock kb{};
  kb.kdf_iterations = kdf_iterations;
  if (!trng_.fill(kb.salt, sizeof(kb.salt)) || !trng_.fill(mvk_, sizeof(mvk_))) {
    lock();
    return Status::kTrngError;
  }
  std::uint8_t kek[32];
  Status s = derive_kek_pin(pin, pin_len, kb, kek);
  if (s == Status::kOk) s = wrap(kek, kb, kPurposePin, kb.pin_wrap);
  if (s == Status::kOk) {
    derive_kek_backup(backup_key, kb, kek);
    s = wrap(kek, kb, kPurposeBackup, kb.backup_wrap);
  }
  crypto::wipe(kek, sizeof(kek));
  if (s == Status::kOk) s = store_.format(kb);
  if (s == Status::kOk) s = strikes_.record_success();  // fresh counter for the new vault
  if (s != Status::kOk) {
    lock();
    return s;
  }
  unlocked_ = true;
  return Status::kOk;
}

Status VaultSession::unlock(const std::uint8_t* pin, std::size_t pin_len) noexcept {
  lock();
  if (pin == nullptr || pin_len == 0U || pin_len > kMaxPinBytes) return Status::kInvalidArgument;
  if (!store_.provisioned()) return Status::kNotProvisioned;
  if (strikes_.outstanding() >= kMaxPinAttempts) {
    (void)wipe();
    return Status::kWiped;
  }
  // 1. Persist the strike first. No strike on flash => no PIN check.
  Status s = strikes_.record_strike();
  if (s != Status::kOk) return s;

  // 2. Check the PIN.
  const KeyBlock& kb = store_.header().keys;
  std::uint8_t kek[32];
  s = derive_kek_pin(pin, pin_len, kb, kek);
  if (s != Status::kOk) {
    crypto::wipe(kek, sizeof(kek));
    return s;  // strike stays counted
  }
  const bool ok = unwrap(kek, kb, kPurposePin, kb.pin_wrap, mvk_);
  crypto::wipe(kek, sizeof(kek));

  if (!ok) {
    crypto::wipe(mvk_, sizeof(mvk_));
    if (strikes_.outstanding() >= kMaxPinAttempts) {
      (void)wipe();
      return Status::kWiped;
    }
    return Status::kWrongPin;
  }
  // 3. Clear the counter. If this write fails the vault still opens; the
  //    stale strike is cleared on the next successful unlock.
  (void)strikes_.record_success();
  unlocked_ = true;
  return Status::kOk;
}

Status VaultSession::unlock_with_backup_key(const std::uint8_t backup_key[kBackupKeyBytes]) noexcept {
  lock();
  if (!store_.provisioned()) return Status::kNotProvisioned;
  if (!unwrap_backup(store_.header().keys, backup_key, mvk_)) {
    lock();
    return Status::kAuthFailed;
  }
  unlocked_ = true;
  return Status::kOk;
}

Status VaultSession::change_pin(const std::uint8_t* new_pin, std::size_t new_pin_len) noexcept {
  if (!unlocked_) return Status::kLocked;
  if (new_pin == nullptr || new_pin_len == 0U || new_pin_len > kMaxPinBytes) {
    return Status::kInvalidArgument;
  }
  KeyBlock kb = store_.header().keys;  // keep salt, iterations and backup_wrap
  std::uint8_t kek[32];
  Status s = derive_kek_pin(new_pin, new_pin_len, kb, kek);
  if (s == Status::kOk) s = wrap(kek, kb, kPurposePin, kb.pin_wrap);
  crypto::wipe(kek, sizeof(kek));
  if (s == Status::kOk) s = store_.update_keys(kb);
  // Tries of the old PIN don't count against the new one. They can still be
  // there when the 24 words opened the vault.
  if (s == Status::kOk && strikes_.outstanding() > 0U) (void)strikes_.record_success();
  return s;
}

Status VaultSession::finish_restore(const KeyBlock& image_keys, const std::uint8_t mvk[32],
                                    std::uint32_t image_generation, const std::uint8_t* pin,
                                    std::size_t pin_len) noexcept {
  if (pin == nullptr || pin_len == 0U || pin_len > kMaxPinBytes || image_keys.kdf_iterations == 0U) {
    return Status::kInvalidArgument;
  }
  lock();
  std::memcpy(mvk_, mvk, sizeof(mvk_));
  KeyBlock kb = image_keys;  // salt, iterations and backup_wrap as exported
  std::uint8_t kek[32];
  Status s = derive_kek_pin(pin, pin_len, kb, kek);
  if (s == Status::kOk) s = wrap(kek, kb, kPurposePin, kb.pin_wrap);
  crypto::wipe(kek, sizeof(kek));
  // Slots in the image were sealed with generations up to the image header's,
  // and read_entry rejects a slot newer than the header: jump past it.
  if (s == Status::kOk) s = store_.commit_restore(kb, image_generation + 1U);
  if (s != Status::kOk) {
    lock();
    return s;
  }
  (void)strikes_.record_success();  // fresh counter for the restored vault
  unlocked_ = true;
  return Status::kOk;
}

void VaultSession::lock() noexcept {
  crypto::wipe(mvk_, sizeof(mvk_));
  unlocked_ = false;
}

Status VaultSession::read_entry(std::uint16_t slot, EntryPlaintext& out) noexcept {
  if (!unlocked_) return Status::kLocked;
  return store_.read_entry(mvk_, slot, out);
}

Status VaultSession::write_entry(std::uint16_t slot, const EntryPlaintext& entry) noexcept {
  if (!unlocked_) return Status::kLocked;
  return store_.write_entry(mvk_, slot, &entry);
}

Status VaultSession::delete_entry(std::uint16_t slot) noexcept {
  if (!unlocked_) return Status::kLocked;
  return store_.write_entry(mvk_, slot, nullptr);
}

Status VaultSession::wipe() noexcept {
  lock();
  const bool a = store_.wipe();
  // Clear the strikes only once the vault erase is verified. If it failed,
  // the strikes stay at the limit and the next boot or unlock wipes again.
  if (!a) return Status::kFlashError;
  const bool b = strikes_.erase_all();
  (void)strikes_.load(false);  // re-format a clean log (needs battery; best effort)
  return b ? Status::kWiped : Status::kFlashError;
}

bool VaultSession::unwrap_backup(const KeyBlock& kb, const std::uint8_t backup_key[kBackupKeyBytes],
                                 std::uint8_t mvk[32]) noexcept {
  std::uint8_t kek[32];
  derive_kek_backup(backup_key, kb, kek);
  const bool ok = unwrap(kek, kb, kPurposeBackup, kb.backup_wrap, mvk);
  crypto::wipe(kek, sizeof(kek));
  return ok;
}

Status VaultSession::derive_subkey(const char* label, std::uint8_t out[32]) noexcept {
  if (!unlocked_) return Status::kLocked;
  crypto::hmac_sha256(mvk_, sizeof(mvk_), reinterpret_cast<const std::uint8_t*>(label),
                      std::strlen(label), out);
  return Status::kOk;
}

}  // namespace knd::vault
