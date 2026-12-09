#pragma once
// Encrypted vault storage on flash banks A (pages 64..95) and B (96..127).
//
// Layout (protocols.md §1, refined — see docs/agent_handoff.md "Vault storage"):
//   * Page 0 of each bank (pages 64 and 96) is a header page. Together they
//     form an A/B RecordLog of 192 B HeaderRecords (10 per page).
//   * Data pages 1..31 exist twice: A[p] and B[p]. HeaderRecord::live_map bit
//     (p-1) says which copy is live (0 = A, 1 = B).
//   * Updating slot s in data page p = copy live page to RAM, re-seal slot s
//     with a fresh TRNG nonce, erase + program the *other* copy, read it back,
//     then append a HeaderRecord with bit (p-1) flipped. That append is the
//     single atomic commit point; a power cut anywhere before it leaves the
//     previous header, and the untouched live page, in force.
//   * After the commit the superseded copy is erased, so deleted or edited
//     ciphertext does not linger in flash.
//   * Wear: 1 data-page erase + 0.1 header-page erase per commit.
//
// Slot AAD.vault_generation = the header generation that committed the slot.
// AAD.flags is reserved (0) so no entry metadata is visible in cleartext.

#include <cstddef>
#include <cstdint>

#include "knd/vault_format.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/hal.hpp"
#include "knd/vault/record_log.hpp"
#include "knd/vault/status.hpp"

namespace knd::vault {

inline constexpr std::uint32_t kBankAFirstPage = 64U;
inline constexpr std::uint32_t kBankBFirstPage = 96U;
inline constexpr std::uint32_t kPagesPerBank = 32U;
inline constexpr std::uint32_t kSlotsPerPage = 16U;
inline constexpr std::uint16_t kFormatVersion = 1U;
inline constexpr std::uint32_t kHeaderMagic = 0x56444E4BU;  // "KNDV"

#pragma pack(push, 1)
struct WrappedKey {
  std::uint8_t nonce[crypto::kAeadNonceBytes];
  std::uint8_t ct[32];
  std::uint8_t tag[crypto::kAeadTagBytes];
};

// The key-wrapping material, copied unchanged into every HeaderRecord.
struct KeyBlock {
  std::uint32_t kdf_iterations;
  std::uint8_t salt[16];
  WrappedKey pin_wrap;     // MVK wrapped by KEK_pin (PIN + ATECC608B binding)
  WrappedKey backup_wrap;  // MVK wrapped by KEK_backup (24-word Backup Key)
};

struct HeaderRecord {
  std::uint32_t magic;       // kHeaderMagic
  std::uint32_t generation;  // RecordLog seq; monotonic per commit
  std::uint16_t format_version;
  std::uint16_t record_bytes;
  std::uint32_t live_map;    // bit p-1: data page p is live in bank B
  KeyBlock keys;
  std::uint8_t reserved[28];
  std::uint32_t reserved2;
  std::uint32_t crc32;
};
#pragma pack(pop)

static_assert(sizeof(WrappedKey) == 60U, "WrappedKey layout");
static_assert(sizeof(HeaderRecord) == 192U, "HeaderRecord must be 192 B (10 per page)");

class VaultStore {
 public:
  VaultStore(hal::IFlash& flash, hal::IBattery& battery, hal::ITrng& trng) noexcept;

  // Loads the newest valid header. Returns kNotProvisioned if there is none.
  [[nodiscard]] Status load() noexcept;
  bool provisioned() const noexcept { return provisioned_; }
  const HeaderRecord& header() const noexcept { return header_; }

  // Erases both banks and writes the first header (generation 1).
  [[nodiscard]] Status format(const KeyBlock& keys) noexcept;

  // Replaces the key block (PIN change) with one header commit.
  [[nodiscard]] Status update_keys(const KeyBlock& keys) noexcept;

  // Decrypts one slot. kEmpty if unused, kAuthFailed on tamper/corruption.
  [[nodiscard]] Status read_entry(const std::uint8_t mvk[32], std::uint16_t slot,
                                  EntryPlaintext& out) noexcept;

  // Seals `entry` into `slot` (entry == nullptr deletes the slot).
  [[nodiscard]] Status write_entry(const std::uint8_t mvk[32], std::uint16_t slot,
                                   const EntryPlaintext* entry) noexcept;

  bool slot_in_use(std::uint16_t slot) noexcept;
  // First unused slot, or -1 if the vault is full.
  int find_free_slot() noexcept;

  // Raw 128 B slot as stored in the live page (for backup export / tests).
  void read_raw_slot(std::uint16_t slot, EncryptedSlot& out) noexcept;
  std::uint32_t slot_addr(std::uint16_t slot) const noexcept;

  // Erases both banks (header pages first so no header survives a torn wipe).
  [[nodiscard]] bool wipe() noexcept;

 private:
  std::uint32_t data_page_index(std::uint32_t page_in_bank, bool bank_b) const noexcept;
  bool battery_ok() noexcept;
  bool page_blank(std::uint32_t page) noexcept;
  Status commit_header(std::uint32_t new_live_map, const KeyBlock& keys) noexcept;

  hal::IFlash& flash_;
  hal::IBattery& battery_;
  hal::ITrng& trng_;
  RecordLog log_;
  HeaderRecord header_{};
  bool provisioned_ = false;
  std::uint8_t page_buf_[2048];  // static RAM, not stack: MCU stack is small
};

}  // namespace knd::vault
