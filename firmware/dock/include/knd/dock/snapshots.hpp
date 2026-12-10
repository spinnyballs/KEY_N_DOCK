#pragma once
// vault.enc snapshots on the microSD card.
// File name: vault_<gen>_<first 8 bytes of SHA-256 as hex>.enc, e.g.
//   vault_42_3fa9c01d77e2b845.enc
// (protocols.md §3.2 says vault_<gen>_<hash>.enc; the hash is shortened to 16
// hex digits to keep names short; the full SHA-256 is recomputed from the file
// on every save and before every Restore.) Files are never overwritten.

#include <cstddef>
#include <cstdint>

#include "knd/dock/hal.hpp"
#include "knd/dock/storage.hpp"

namespace knd::dock {

struct Snapshot {
  char name[hal::IFileStore::kMaxName];
  std::uint32_t gen;
};

void snapshot_name(std::uint32_t gen, const std::uint8_t sha[32], char out[hal::IFileStore::kMaxName]) noexcept;
// Parses a snapshot file name. `sha_prefix` receives the 8 bytes in the name.
bool parse_snapshot_name(const char* name, std::uint32_t& gen, std::uint8_t sha_prefix[8]) noexcept;

class SnapshotStore {
 public:
  enum class Result : std::uint8_t {
    kOk,
    kNoCard,
    kIoError,
    kVerifyFailed,      // read-back SHA-256 != expected
    kExistsDifferent,   // a file with this name exists but holds other bytes
    kFull,
    kDamaged,           // wrong size, or SHA-256 doesn't match the name
  };

  explicit SnapshotStore(hal::IFileStore& fs) noexcept : fs_(fs) {}

  // Writes the staged backup, then reads it back from the card and checks its
  // SHA-256 against the HELLO. An identical existing file counts as saved.
  Result save(BackupStaging& staging, char name_out[hal::IFileStore::kMaxName]) noexcept;

  // SHA-256 of a file as it is on the card now, and a check that its size is
  // kVaultEncBytes and its hash matches the name (before Restore).
  Result check(const char* name, std::uint8_t sha_out[32]) noexcept;

  // Snapshots on the card, newest generation first. Returns the count.
  std::size_t list(Snapshot* out, std::size_t max) noexcept;

 private:
  Result hash_file(const char* name, std::uint32_t size, std::uint8_t sha_out[32]) noexcept;
  hal::IFileStore& fs_;
};

}  // namespace knd::dock
