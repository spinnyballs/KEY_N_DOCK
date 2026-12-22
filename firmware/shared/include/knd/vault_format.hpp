#pragma once

#include <cstddef>
#include <cstdint>

namespace knd::vault {

inline constexpr std::uint16_t kRecordVersion   = 1U;
// Records that use the password field for something else (kFlagLongTotp,
// kFlagUserCard). Firmware that only knows version 1 skips them, instead of
// typing out a 2FA key as if it were a password.
inline constexpr std::uint16_t kRecordVersionWide = 2U;
inline constexpr std::size_t kMaxEntries        = 496U; // 31 pages * 16 slots/page (Page 0 = header)
inline constexpr std::size_t kSlotSizeBytes     = 128U;
inline constexpr std::size_t kNonceBytes        = 12U;
inline constexpr std::size_t kAadBytes          = 12U;
inline constexpr std::size_t kPlaintextBytes    = 88U;
inline constexpr std::size_t kTagBytes          = 16U;

enum EntryFlags : std::uint16_t {
  kFlagOccupied      = 1U << 0,
  kFlagFavorite      = 1U << 1,
  kFlagTypeUsername  = 1U << 2,
  kFlagAppendEnter   = 1U << 3,
  kFlagHasTotp       = 1U << 4,
  // The 2FA key is longer than totp_seed[20] (Amazon's is 32 bytes): it fills
  // password[28] and totp_seed[20] as one zero-padded 48-byte field, so such an
  // entry has no password. Set together with kFlagHasTotp.
  kFlagLongTotp      = 1U << 5,
  // Not an account but a saved username ("user card"): username[1] is its id
  // and the text (up to 47 characters) fills the same 48-byte field. Accounts
  // point to it with username = 0xFF, id.
  kFlagUserCard      = 1U << 6,
};
// An entry with any other flag was written by newer firmware: its fields may
// mean something else, so it is neither shown, typed nor changed.
inline constexpr std::uint16_t kKnownFlags = (1U << 7) - 1U;

constexpr std::uint16_t record_version_for(std::uint16_t entry_flags) noexcept {
  return (entry_flags & (kFlagLongTotp | kFlagUserCard)) != 0U ? kRecordVersionWide : kRecordVersion;
}

#pragma pack(push, 1)

struct SlotAad {
  std::uint32_t vault_generation;
  std::uint16_t slot_id;
  std::uint16_t record_version;
  std::uint32_t flags;
};

struct EntryPlaintext {
  std::uint16_t entry_flags;
  std::uint16_t usage_count;
  char label[16];
  std::uint8_t username[20]; // 0xFF + user card id OR null-terminated ASCII
  char password[28];         // Plain ASCII padded with 0x00
  std::uint8_t totp_seed[20];
};

struct EncryptedSlot {
  std::uint8_t nonce[kNonceBytes];
  SlotAad aad;
  std::uint8_t ciphertext[kPlaintextBytes];
  std::uint8_t tag[kTagBytes];
};

#pragma pack(pop)

static_assert(sizeof(SlotAad) == kAadBytes, "SlotAad must be 12 bytes");
static_assert(sizeof(EntryPlaintext) == kPlaintextBytes, "EntryPlaintext must be 88 bytes");
static_assert(sizeof(EncryptedSlot) == kSlotSizeBytes, "EncryptedSlot must be exactly 128 bytes");

// Explicit volatile wipe so the compiler never optimizes away secret zeroization.
inline void secure_zero(void* ptr, std::size_t len) noexcept {
  auto* p = static_cast<volatile std::uint8_t*>(ptr);
  for (std::size_t i = 0; i < len; ++i) {
    p[i] = 0U;
  }
}

} // namespace knd::vault
