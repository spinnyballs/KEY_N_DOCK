#include "knd/dock/snapshots.hpp"

#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::dock {

using hal::FsResult;
using hal::IFileStore;

namespace {
constexpr char kHex[] = "0123456789abcdef";
constexpr char kPrefix[] = "vault_";
constexpr char kSuffix[] = ".enc";

int hexval(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

SnapshotStore::Result map(FsResult r) noexcept {
  switch (r) {
    case FsResult::kOk: return SnapshotStore::Result::kOk;
    case FsResult::kNoCard: return SnapshotStore::Result::kNoCard;
    case FsResult::kFull: return SnapshotStore::Result::kFull;
    default: return SnapshotStore::Result::kIoError;
  }
}
}  // namespace

void snapshot_name(std::uint32_t gen, const std::uint8_t sha[32], char out[IFileStore::kMaxName]) noexcept {
  std::size_t n = 0;
  for (const char* p = kPrefix; *p != '\0'; ++p) out[n++] = *p;
  char digits[10];
  std::size_t d = 0;
  do {
    digits[d++] = static_cast<char>('0' + gen % 10U);
    gen /= 10U;
  } while (gen != 0U);
  while (d > 0) out[n++] = digits[--d];
  out[n++] = '_';
  for (int i = 0; i < 8; ++i) {
    out[n++] = kHex[sha[i] >> 4];
    out[n++] = kHex[sha[i] & 0x0FU];
  }
  for (const char* p = kSuffix; *p != '\0'; ++p) out[n++] = *p;
  out[n] = '\0';  // longest: 6 + 10 + 1 + 16 + 4 = 37 < 40
}

bool parse_snapshot_name(const char* name, std::uint32_t& gen, std::uint8_t sha_prefix[8]) noexcept {
  if (std::strncmp(name, kPrefix, sizeof(kPrefix) - 1U) != 0) return false;
  const char* p = name + sizeof(kPrefix) - 1U;
  std::uint64_t g = 0;
  int digits = 0;
  while (*p >= '0' && *p <= '9') {
    g = g * 10U + static_cast<std::uint64_t>(*p - '0');
    if (++digits > 10 || g > 0xFFFFFFFFULL) return false;
    ++p;
  }
  if (digits == 0 || *p++ != '_') return false;
  for (int i = 0; i < 8; ++i) {
    const int hi = hexval(p[0]);
    const int lo = hi < 0 ? -1 : hexval(p[1]);
    if (lo < 0) return false;
    sha_prefix[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    p += 2;
  }
  if (std::strcmp(p, kSuffix) != 0) return false;
  gen = static_cast<std::uint32_t>(g);
  return true;
}

SnapshotStore::Result SnapshotStore::hash_file(const char* name, std::uint32_t size,
                                               std::uint8_t sha_out[32]) noexcept {
  knd::crypto::Sha256 h;
  h.init();
  std::uint8_t buf[512];
  for (std::uint32_t off = 0; off < size; off += sizeof(buf)) {
    const std::size_t n = (size - off) < sizeof(buf) ? (size - off) : sizeof(buf);
    const FsResult r = fs_.read(name, off, buf, n);
    if (r != FsResult::kOk) return map(r);
    h.update(buf, n);
  }
  h.final(sha_out);
  return Result::kOk;
}

SnapshotStore::Result SnapshotStore::save(BackupStaging& staging, char name[IFileStore::kMaxName]) noexcept {
  if (!fs_.card_present()) return Result::kNoCard;
  const HelloInfo& info = staging.info();
  snapshot_name(info.vault_gen, info.sha256, name);
  std::uint8_t sha[32];

  FsResult r = fs_.create(name);
  if (r == FsResult::kExists) {
    // Same generation and hash prefix: accept only if the bytes are identical.
    std::uint32_t sz = 0;
    if (fs_.size(name, sz) != FsResult::kOk) return Result::kIoError;
    if (sz != info.total_bytes) return Result::kExistsDifferent;
    const Result hr = hash_file(name, sz, sha);
    if (hr != Result::kOk) return hr;
    return knd::crypto::ct_equal(sha, info.sha256, 32) ? Result::kOk : Result::kExistsDifferent;
  }
  if (r != FsResult::kOk) return map(r);

  std::uint8_t buf[512];
  for (std::uint32_t off = 0; off < info.total_bytes; off += sizeof(buf)) {
    const std::size_t n = (info.total_bytes - off) < sizeof(buf) ? (info.total_bytes - off) : sizeof(buf);
    staging.read(off, buf, n);
    r = fs_.append(buf, n);
    if (r != FsResult::kOk) {
      fs_.abort_and_remove();
      return map(r);
    }
  }
  r = fs_.close();
  if (r != FsResult::kOk) {
    (void)fs_.remove(name);
    return map(r);
  }
  // Read the file back from the card (protocols.md §3.2) before reporting SAVED.
  std::uint32_t sz = 0;
  Result hr = fs_.size(name, sz) == FsResult::kOk ? Result::kOk : Result::kIoError;
  if (hr == Result::kOk && sz != info.total_bytes) hr = Result::kVerifyFailed;
  if (hr == Result::kOk) hr = hash_file(name, sz, sha);
  if (hr == Result::kOk && !knd::crypto::ct_equal(sha, info.sha256, 32)) hr = Result::kVerifyFailed;
  if (hr != Result::kOk) (void)fs_.remove(name);  // never leave a bad snapshot behind
  return hr;
}

SnapshotStore::Result SnapshotStore::check(const char* name, std::uint8_t sha_out[32]) noexcept {
  if (!fs_.card_present()) return Result::kNoCard;
  std::uint32_t gen = 0;
  std::uint8_t prefix[8];
  if (!parse_snapshot_name(name, gen, prefix)) return Result::kDamaged;
  std::uint32_t sz = 0;
  const FsResult r = fs_.size(name, sz);
  if (r != FsResult::kOk) return map(r);
  if (sz != kVaultEncBytes) return Result::kDamaged;
  const Result hr = hash_file(name, sz, sha_out);
  if (hr != Result::kOk) return hr;
  return std::memcmp(sha_out, prefix, 8) == 0 ? Result::kOk : Result::kDamaged;
}

std::size_t SnapshotStore::list(Snapshot* out, std::size_t max) noexcept {
  if (!fs_.card_present() || max == 0) return 0;
  std::size_t n = 0;
  std::uint32_t cursor = 0;
  char name[IFileStore::kMaxName];
  while (fs_.list_next(cursor, name)) {
    std::uint32_t gen = 0;
    std::uint8_t prefix[8];
    if (!parse_snapshot_name(name, gen, prefix)) continue;
    // Insertion sort, newest generation first; keep the newest `max`.
    std::size_t pos = n;
    while (pos > 0 && out[pos - 1].gen < gen) --pos;
    if (pos >= max) continue;
    const std::size_t last = n < max ? n : max - 1U;
    for (std::size_t i = last; i > pos; --i) out[i] = out[i - 1];
    std::memcpy(out[pos].name, name, sizeof(name));
    out[pos].gen = gen;
    if (n < max) ++n;
  }
  return n;
}

}  // namespace knd::dock
