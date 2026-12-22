#include "knd/vault/vault_session.hpp"

#include <algorithm>
#include <cstring>

namespace knd::vault {
namespace {
constexpr std::uint8_t kPurposePin = 0x01U;
constexpr std::uint8_t kPurposeBackup = 0x02U;
constexpr char kLabelPin[] = "KND-KEK-PIN-v1";
constexpr char kLabelBackup[] = "KND-KEK-BACKUP-v1";
constexpr char kLabelRoot[] = "KND-ATECC-CM-v1";
constexpr char kLabelLink[] = "KND-CM-LINK-v2";
constexpr char kLabelPad[] = "KND-CM-PAD-v2";
// cm_link = kLinkTagBytes || kRootBytes. The rest of the 32-byte root is zero.
constexpr std::size_t kRootBytes = 24U;
constexpr std::size_t kLinkTagBytes = 8U;
static_assert(kLinkTagBytes + kRootBytes == sizeof(KeyBlock::cm_link), "cm_link layout");
constexpr std::size_t kSnBytes = 9U;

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

// The secure element's answers, as the app sees them. A worn-out chip can't
// take a vault any more, so it counts as broken.
Status chip_status(hal::SeStatus s) noexcept {
  switch (s) {
    case hal::SeStatus::kOk: return Status::kOk;
    case hal::SeStatus::kRefused: return Status::kChipBound;
    case hal::SeStatus::kNotConfigured: return Status::kChipSetup;
    default: return Status::kBinderError;
  }
}
}  // namespace

Status VaultSession::begin() noexcept {
  lock();
  limit_refilled_ = false;
  chip_tries_ = hal::kSeTryWindow;
  // Also without a vault: a setup that failed half way can leave extra tries.
  (void)binder_.settle();
  // Vault first: the strike log needs to know whether a vault exists so a
  // missing log on a provisioned Key fails closed instead of reading as zero.
  const Status vs = store_.load();
  const Status s = strikes_.load(store_.provisioned());
  if (s != Status::kOk) return s;
  // At (or past) the limit: wipe now rather than at the next PIN entry.
  if (store_.provisioned() && strikes_.outstanding() >= kMaxPinAttempts) return wipe();
  if (store_.provisioned()) refresh_tries();
  return vs;
}

bool VaultSession::has_pin() const noexcept {
  const WrappedKey& w = store_.header().keys.pin_wrap;
  const auto* p = reinterpret_cast<const std::uint8_t*>(&w);
  return std::any_of(p, p + sizeof(w), [](std::uint8_t b) { return b != 0U; });
}

void VaultSession::refresh_tries() noexcept {
  std::uint32_t n = 0;
  if (binder_.tries_left(n)) chip_tries_ = n;
}

// ------------------------------------------------------------------ secure element: owner and tries

void VaultSession::derive_owner_root(const std::uint8_t backup_key[kBackupKeyBytes],
                                     std::uint8_t root[32]) noexcept {
  crypto::hmac_sha256(backup_key, kBackupKeyBytes, reinterpret_cast<const std::uint8_t*>(kLabelRoot),
                      sizeof(kLabelRoot) - 1U, root);
  crypto::wipe(root + kRootBytes, 32U - kRootBytes);  // cm_link has room for 192 bits of it
}

void VaultSession::link_hmac(const char* label, const std::uint8_t salt[16], const std::uint8_t sn[9],
                             const std::uint8_t* data, std::size_t len, std::uint8_t out[32]) const noexcept {
  crypto::HmacSha256 m;
  m.init(mvk_, sizeof(mvk_));
  m.update(reinterpret_cast<const std::uint8_t*>(label), std::strlen(label));
  m.update(salt, 16U);
  m.update(sn, kSnBytes);
  m.update(data, len);
  m.final(out);
}

void VaultSession::make_link(const std::uint8_t sn[9], const std::uint8_t root[32], KeyBlock& kb) const noexcept {
  std::uint8_t h[32];
  link_hmac(kLabelLink, kb.salt, sn, root, kRootBytes, h);
  std::memcpy(kb.cm_link, h, kLinkTagBytes);
  link_hmac(kLabelPad, kb.salt, sn, kb.cm_link, kLinkTagBytes, h);
  for (std::size_t i = 0; i < kRootBytes; ++i) {
    kb.cm_link[kLinkTagBytes + i] = static_cast<std::uint8_t>(root[i] ^ h[i]);
  }
  crypto::wipe(h, sizeof(h));
}

bool VaultSession::open_link(const std::uint8_t sn[9], const KeyBlock& kb, std::uint8_t root[32]) const noexcept {
  std::uint8_t h[32];
  std::memset(root, 0, 32U);
  link_hmac(kLabelPad, kb.salt, sn, kb.cm_link, kLinkTagBytes, h);
  for (std::size_t i = 0; i < kRootBytes; ++i) {
    root[i] = static_cast<std::uint8_t>(kb.cm_link[kLinkTagBytes + i] ^ h[i]);
  }
  link_hmac(kLabelLink, kb.salt, sn, root, kRootBytes, h);
  const bool ok = crypto::ct_equal(h, kb.cm_link, kLinkTagBytes);
  crypto::wipe(h, sizeof(h));
  // Without the check a free chip could be given to a root that no 24 words
  // lead to, and nobody could ever free it again.
  if (!ok) crypto::wipe(root, 32U);
  return ok;
}

Status VaultSession::root_from_link(std::uint8_t root[32]) noexcept {
  std::uint8_t sn[kSnBytes];
  if (!binder_.serial_number(sn)) {
    std::memset(root, 0, 32U);
    return Status::kBinderError;
  }
  return open_link(sn, store_.header().keys, root) ? Status::kOk : Status::kChipChanged;
}

hal::SeStatus VaultSession::own_chip(const std::uint8_t root[32]) noexcept {
  hal::SeStatus s = binder_.refill(root);
  if (s == hal::SeStatus::kRefused) s = binder_.adopt(root);  // free: a hand-over that was cut short
  limit_refilled_ = s == hal::SeStatus::kOk;
  if (limit_refilled_) {
    chip_tries_ = hal::kSeTryWindow;
  } else {
    // A refill that stopped half way can leave more tries than there should be.
    (void)binder_.settle();
    refresh_tries();
  }
  return s;
}

Status VaultSession::chip_free_for(const std::uint8_t* root_or_null) noexcept {
  hal::SeStatus s = binder_.check_setup();
  if (s != hal::SeStatus::kOk) return chip_status(s);
  s = root_or_null != nullptr ? binder_.refill(root_or_null) : hal::SeStatus::kRefused;
  if (s == hal::SeStatus::kRefused) s = binder_.refill(nullptr);
  if (s == hal::SeStatus::kRefused && have_old_root_) s = binder_.refill(old_root_);
  if (s == hal::SeStatus::kOk) chip_tries_ = hal::kSeTryWindow;
  return chip_status(s);
}

Status VaultSession::release_chip(const std::uint8_t backup_key[kBackupKeyBytes]) noexcept {
  std::uint8_t root[32];
  derive_owner_root(backup_key, root);
  hal::SeStatus s;
  // The chip of another vault, on a Key that never had its try limit from it.
  const bool foreign = chip_changed_ && have_words_root_ && !crypto::ct_equal(root, words_root_, sizeof(root));
  if (!store_.provisioned() || foreign) {
    s = binder_.release(root);
  } else {
    // The old vault is still there. A free chip answers any number of PINs, so
    // this one keeps its owner until the last moment, in finish_restore().
    s = binder_.refill(root);
    // A hand-over that was cut short needs adopt() to mend it. That also takes
    // a free chip, so only for the words of the vault that is here.
    std::uint8_t mvk[32];
    if (s == hal::SeStatus::kRefused && unwrap_backup(store_.header().keys, backup_key, mvk)) {
      s = binder_.adopt(root);
    }
    crypto::wipe(mvk, sizeof(mvk));
    if (s == hal::SeStatus::kOk) {
      std::memcpy(old_root_, root, sizeof(old_root_));
      have_old_root_ = true;
    }
  }
  crypto::wipe(root, sizeof(root));
  if (s == hal::SeStatus::kRefused) return Status::kAuthFailed;
  return s == hal::SeStatus::kOk ? Status::kOk : Status::kBinderError;
}

// ------------------------------------------------------------------ key schedule

Status VaultSession::derive_kek_pin(const std::uint8_t* pin, std::size_t pin_len,
                                    const KeyBlock& kb, std::uint8_t kek[32]) noexcept {
  std::uint8_t stretched[32];
  std::uint8_t bound[32];
  crypto::pbkdf2_sha256(pin, pin_len, kb.salt, sizeof(kb.salt), kb.kdf_iterations, stretched,
                        sizeof(stretched));
  if (!binder_.bind(stretched, bound)) {
    crypto::wipe(stretched, sizeof(stretched));
    crypto::wipe(bound, sizeof(bound));
    std::uint32_t n = 0;
    if (!binder_.tries_left(n)) return Status::kBinderError;
    chip_tries_ = n;
    return n == 0U ? Status::kChipLimit : Status::kBinderError;
  }
  if (chip_tries_ > 0U) --chip_tries_;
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
  limit_refilled_ = false;
  Status s = chip_free_for(nullptr);
  if (s != Status::kOk) return s;
  std::uint8_t sn[kSnBytes];
  if (!binder_.serial_number(sn)) return Status::kBinderError;
  KeyBlock kb{};
  kb.kdf_iterations = kdf_iterations;
  if (!trng_.fill(kb.salt, sizeof(kb.salt)) || !trng_.fill(mvk_, sizeof(mvk_))) {
    lock();
    return Status::kTrngError;
  }
  std::uint8_t kek[32];
  s = derive_kek_pin(pin, pin_len, kb, kek);
  if (s == Status::kOk) s = wrap(kek, kb, kPurposePin, kb.pin_wrap);
  if (s == Status::kOk) {
    derive_kek_backup(backup_key, kb, kek);
    s = wrap(kek, kb, kPurposeBackup, kb.backup_wrap);
  }
  crypto::wipe(kek, sizeof(kek));
  std::uint8_t root[32];
  derive_owner_root(backup_key, root);
  make_link(sn, root, kb);
  if (s == Status::kOk) s = store_.format(kb);
  if (s == Status::kOk) {
    // The vault goes to flash before the chip is taken over: after a power
    // loss in between the next unlock takes the chip. The other way round
    // would leave a chip that answers to a vault that never existed.
    s = strikes_.record_success();  // fresh counter for the new vault
    if (s == Status::kOk) {
      s = chip_status(own_chip(root));
      // Lost answers can mean that the chip did change hands: try to undo it.
      if (s != Status::kOk) (void)binder_.release(root);
    }
    if (s != Status::kOk) (void)wipe();  // no vault without the chip's try limit
  }
  crypto::wipe(root, sizeof(root));
  if (s != Status::kOk) {
    lock();
    return s;
  }
  unlocked_ = true;
  return Status::kOk;
}

Status VaultSession::unlock(const std::uint8_t* pin, std::size_t pin_len) noexcept {
  lock();
  limit_refilled_ = false;
  if (pin == nullptr || pin_len == 0U || pin_len > kMaxPinBytes) return Status::kInvalidArgument;
  if (!store_.provisioned()) return Status::kNotProvisioned;
  // Every PIN is wrong then, also the one that was right before. Ten of those
  // must not wipe the vault.
  if (!has_pin()) return Status::kNoPin;
  if (strikes_.outstanding() >= kMaxPinAttempts) {
    (void)wipe();
    return Status::kWiped;
  }
  // 0. A secure element that can't answer must not cost the owner a strike.
  std::uint32_t chip_n = 0;
  if (!binder_.tries_left(chip_n)) return Status::kBinderError;
  chip_tries_ = chip_n;
  if (chip_n == 0U) return Status::kChipLimit;

  // 1. Persist the strike first. No strike on flash => no PIN check.
  Status s = strikes_.record_strike();
  if (s != Status::kOk) return s;

  // 2. Check the PIN.
  const KeyBlock& kb = store_.header().keys;
  std::uint8_t kek[32];
  s = derive_kek_pin(pin, pin_len, kb, kek);
  if (s != Status::kOk) {
    crypto::wipe(kek, sizeof(kek));
    // No answer, so this PIN was neither right nor wrong. Ten of these must
    // not wipe the vault of someone whose chip is failing. An attacker gains
    // nothing: the chip counted its try already.
    (void)strikes_.void_strike();
    return s;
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
  // 4. Ten new tries from the secure element, if it is this vault's.
  std::uint8_t root[32];
  if (root_from_link(root) == Status::kOk) (void)own_chip(root);
  crypto::wipe(root, sizeof(root));
  return Status::kOk;
}

Status VaultSession::unlock_with_backup_key(const std::uint8_t backup_key[kBackupKeyBytes]) noexcept {
  lock();
  limit_refilled_ = false;
  if (!store_.provisioned()) return Status::kNotProvisioned;
  if (!unwrap_backup(store_.header().keys, backup_key, mvk_)) {
    lock();
    return Status::kAuthFailed;
  }
  unlocked_ = true;
  // The words are worth at least a right PIN: both try counters start again.
  if (strikes_.outstanding() > 0U) (void)strikes_.record_success();
  derive_owner_root(backup_key, words_root_);
  have_words_root_ = true;
  std::uint8_t root[32];
  const Status chip = root_from_link(root);
  crypto::wipe(root, sizeof(root));
  if (chip == Status::kOk) {
    // Refused: the right chip, but another vault has taken it over since. Then
    // it is no more this vault's than a new one.
    chip_changed_ = own_chip(words_root_) == hal::SeStatus::kRefused;
    return Status::kOk;
  }
  // No chip, or one that this vault doesn't know. Leave it alone: the owner has
  // to say whether he put it there (accept_chip).
  chip_changed_ = chip == Status::kChipChanged;
  refresh_tries();
  return Status::kOk;
}

Status VaultSession::accept_chip() noexcept {
  if (!unlocked_ || !have_words_root_) return Status::kLocked;
  if (!store_.battery_ok()) return Status::kLowBattery;  // or the link below fails
  std::uint8_t sn[kSnBytes];
  if (!binder_.serial_number(sn)) return Status::kBinderError;
  Status s = chip_status(binder_.check_setup());
  if (s == Status::kOk) s = chip_status(own_chip(words_root_));
  if (s != Status::kOk) return s;
  // The chip first, then the link. After a power loss in between the words
  // find a chip without a link again, and taking it over twice does no harm.
  KeyBlock kb = store_.header().keys;
  make_link(sn, words_root_, kb);
  // In the same write: the PIN was made with the old chip's secret, so from now
  // on it is wrong however well its owner knows it. See has_pin().
  std::memset(&kb.pin_wrap, 0, sizeof(kb.pin_wrap));
  s = store_.update_keys(kb);
  if (s == Status::kOk) chip_changed_ = false;
  return s;
}

Status VaultSession::change_pin(const std::uint8_t* new_pin, std::size_t new_pin_len) noexcept {
  if (!unlocked_) return Status::kLocked;
  if (new_pin == nullptr || new_pin_len == 0U || new_pin_len > kMaxPinBytes) {
    return Status::kInvalidArgument;
  }
  const bool owned = limit_refilled_;  // own_chip() has worked since the unlock
  limit_refilled_ = false;
  // The new wrap needs one answer from the secure element. First of all: is it
  // the one this vault belongs to? It may have been swapped or silent before.
  std::uint8_t root[32];
  Status s = root_from_link(root);
  if (s != Status::kOk) {
    if (s == Status::kChipChanged) chip_changed_ = true;
    return s;
  }
  std::uint32_t n = 0;
  if (!binder_.tries_left(n)) {
    crypto::wipe(root, sizeof(root));
    return Status::kBinderError;
  }
  chip_tries_ = n;
  if (n == 0U || !owned) {
    // It has no tries, or hasn't said yet that it is still this vault's.
    // Another owner never gives it new ones for this PIN.
    const hal::SeStatus c = own_chip(root);
    if (c == hal::SeStatus::kRefused || (n == 0U && c != hal::SeStatus::kOk)) {
      crypto::wipe(root, sizeof(root));
      if (c != hal::SeStatus::kRefused) return Status::kBinderError;
      chip_changed_ = true;
      return Status::kChipChanged;
    }
  }
  KeyBlock kb = store_.header().keys;  // keep salt, iterations, backup_wrap and cm_link
  std::uint8_t kek[32];
  s = derive_kek_pin(new_pin, new_pin_len, kb, kek);
  // That took a second. Nothing is saved, and nobody is made the owner, unless
  // the same chip still answers.
  std::uint8_t again[32];
  const Status still = root_from_link(again);
  crypto::wipe(again, sizeof(again));
  if (still != Status::kOk) s = still;
  if (still == Status::kChipChanged) chip_changed_ = true;
  if (s == Status::kOk) s = wrap(kek, kb, kPurposePin, kb.pin_wrap);
  crypto::wipe(kek, sizeof(kek));
  if (s == Status::kOk) s = store_.update_keys(kb);
  if (s == Status::kOk) {
    // Tries of the old PIN don't count against the new one. They can still be
    // there when the 24 words opened the vault.
    if (strikes_.outstanding() > 0U) (void)strikes_.record_success();
    chip_changed_ = false;
    forget_words_root();
  }
  if (still == Status::kOk) (void)own_chip(root);  // also after a failure: the try may be gone
  crypto::wipe(root, sizeof(root));
  return s;
}

Status VaultSession::finish_restore(const KeyBlock& image_keys, const std::uint8_t mvk[32],
                                    std::uint32_t image_generation, const std::uint8_t* pin,
                                    std::size_t pin_len, const std::uint8_t root[32]) noexcept {
  if (pin == nullptr || pin_len == 0U || pin_len > kMaxPinBytes || image_keys.kdf_iterations == 0U) {
    return Status::kInvalidArgument;
  }
  close();
  limit_refilled_ = false;
  if (!store_.battery_ok()) return Status::kLowBattery;  // or the commit below fails
  Status s = chip_free_for(root);
  if (s != Status::kOk) return s;
  std::uint8_t sn[kSnBytes];
  if (!binder_.serial_number(sn)) return Status::kBinderError;
  KeyBlock kb = image_keys;  // salt, iterations and backup_wrap as exported
  std::uint8_t kek[32];
  s = derive_kek_pin(pin, pin_len, kb, kek);
  // Now the old owner's key goes, after the slow part. Not straight to the new
  // owner: after a power loss before the commit the chip is free, and the old
  // vault takes it back at its next unlock.
  if (s == Status::kOk && have_old_root_) s = chip_status(binder_.release(old_root_));
  if (s == Status::kOk) {
    std::memcpy(mvk_, mvk, sizeof(mvk_));
    make_link(sn, root, kb);
    s = wrap(kek, kb, kPurposePin, kb.pin_wrap);
  }
  crypto::wipe(kek, sizeof(kek));
  // Slots in the image were sealed with generations up to the image header's,
  // and read_entry rejects a slot newer than the header: jump past it.
  if (s == Status::kOk) s = store_.commit_restore(kb, image_generation + 1U);
  if (s != Status::kOk) {
    close();
    // The old vault stays, and so does its try limit.
    if (have_old_root_ && binder_.refill(old_root_) == hal::SeStatus::kRefused) (void)binder_.adopt(old_root_);
    return s;
  }
  (void)strikes_.record_success();  // fresh counter for the restored vault
  unlocked_ = true;
  // The chip first, then the slow erase of the old pages: until the chip is
  // taken over it answers any number of PINs.
  (void)own_chip(root);
  forget_old_root();
  store_.discard_staging();
  return Status::kOk;
}

void VaultSession::lock() noexcept {
  close();
  forget_old_root();
}

void VaultSession::close() noexcept {
  crypto::wipe(mvk_, sizeof(mvk_));
  forget_words_root();
  chip_changed_ = false;
  unlocked_ = false;
}

void VaultSession::forget_words_root() noexcept {
  crypto::wipe(words_root_, sizeof(words_root_));
  have_words_root_ = false;
}

void VaultSession::forget_old_root() noexcept {
  crypto::wipe(old_root_, sizeof(old_root_));
  have_old_root_ = false;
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
  // The owner asked for this wipe: keep the key to the secure element until the
  // vault is gone, then give the element back. Not before: it would answer any
  // number of PINs while the vault is still there. If power fails in between,
  // the next new vault needs the old 24 words once.
  std::uint8_t root[32];
  bool have_root = have_words_root_;  // surer than the link, which may be damaged
  if (have_root) std::memcpy(root, words_root_, sizeof(root));
  else have_root = unlocked_ && root_from_link(root) == Status::kOk;
  lock();
  const bool a = store_.wipe();
  foreign_after_wipe_ = a && have_root && binder_.release(root) == hal::SeStatus::kRefused;
  crypto::wipe(root, sizeof(root));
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
