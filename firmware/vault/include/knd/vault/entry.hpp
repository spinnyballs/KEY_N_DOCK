#pragma once
// What the 88 bytes of an EntryPlaintext mean, in one place: the three kinds
// of record the vault holds, 2FA keys of either size, and saved usernames.
//
//   account     label, optional username, password, optional 2FA key (<= 20 B)
//   2FA only    label and a 2FA key; the password is empty. A key longer than
//               20 B sets kFlagLongTotp and uses the 48-byte "wide" field
//               (password[28] followed by totp_seed[20])
//   user card   a saved username, reused by any number of accounts:
//               kFlagUserCard, username[] = {0xFF, id}, text in the wide field
//
// An account names its username either inline (up to 19 characters) or as
// {0xFF, card id}. The Key's own screens only write the second form.

#include <cstddef>
#include <cstdint>

#include "knd/vault_format.hpp"
#include "knd/vault/status.hpp"

namespace knd::vault {

inline constexpr std::size_t kWideBytes = sizeof(EntryPlaintext::password) + sizeof(EntryPlaintext::totp_seed);
static_assert(offsetof(EntryPlaintext, totp_seed) ==
                  offsetof(EntryPlaintext, password) + sizeof(EntryPlaintext::password),
              "the wide field needs password and totp_seed side by side");

inline constexpr std::size_t kMaxNameChars = sizeof(EntryPlaintext::label) - 1U;   // 15
inline constexpr std::size_t kMaxPasswordChars = sizeof(EntryPlaintext::password);  // 28, no NUL needed
inline constexpr std::size_t kMaxUserChars = kWideBytes - 1U;                       // 47
inline constexpr std::size_t kMaxTotpKeyBytes = 40U;                                // 64 base32 characters
inline constexpr std::size_t kMaxTotpKeyChars = 64U;
inline constexpr std::size_t kMaxUserCards = 20U;                                   // ids 0..19
inline constexpr std::uint8_t kUserCardMark = 0xFFU;

inline bool known_flags(const EntryPlaintext& e) noexcept { return (e.entry_flags & ~kKnownFlags) == 0U; }

// ---- passwords
// False for user cards, 2FA-only entries, an empty password, and entries with
// a flag this firmware does not know.
bool has_password(const EntryPlaintext& e) noexcept;
// Copies `text` (at most kMaxPasswordChars) and zero-pads. Refused
// (kInvalidArgument, entry unchanged) when it is empty or too long, or the
// entry is a user card or holds a long 2FA key. `text` may lie in the entry.
[[nodiscard]] Status set_password(EntryPlaintext& e, const char* text) noexcept;

// ---- 2FA keys
// Stores a key and sets the flags. 1..20 B go to totp_seed; 21..40 B need the
// wide field and are refused when the entry has a password. Any other length,
// and any key for a user card, is refused too (always kInvalidArgument, entry
// unchanged). Replaces any earlier key and leaves none of its bytes.
[[nodiscard]] Status set_totp_key(EntryPlaintext& e, const std::uint8_t* key, std::size_t n) noexcept;
// Wipes the key and its flags. A password stays; a user card is not touched.
void clear_totp_key(EntryPlaintext& e) noexcept;
// The key to give to totp(): zero-padded, 20 or 48 bytes (HMAC pads with
// zeros too, so the codes are the same). It points into `e`. False (nullptr, 0)
// when the entry has none. The real key length is not stored, so a long key
// cannot go back into set_totp_key() as it is: 48 is over kMaxTotpKeyBytes.
bool totp_key(const EntryPlaintext& e, const std::uint8_t*& key, std::size_t& n) noexcept;

// ---- usernames
enum class UserKind : std::uint8_t { kNone, kInline, kCard };
// Which username an account has. `card_id` is only set for kCard, and may name
// a card that does not exist (any more). A user card itself gives kNone.
UserKind user_kind(const EntryPlaintext& e, std::uint8_t& card_id) noexcept;
// Both replace the whole username field and set or clear kFlagTypeUsername.
// Nothing happens on a user card, or for an id not below kMaxUserCards.
void set_user_none(EntryPlaintext& e) noexcept;
void set_user_card(EntryPlaintext& e, std::uint8_t card_id) noexcept;
// Copies an inline username (NUL-terminated). False (out empty) for the other
// kinds.
bool inline_user(const EntryPlaintext& e, char out[kMaxUserChars + 1U]) noexcept;

inline bool is_user_card(const EntryPlaintext& e) noexcept { return (e.entry_flags & kFlagUserCard) != 0U; }
// Builds a whole card record, with an empty label. kInvalidArgument (out all
// zero) when the text is empty, over kMaxUserChars or not all printable ASCII,
// or the id is not below kMaxUserCards.
[[nodiscard]] Status make_user_card(EntryPlaintext& out, std::uint8_t id, const char* text) noexcept;
// Reads a card back. False (text empty, id not set) when `e` is not a valid card.
bool user_card(const EntryPlaintext& e, std::uint8_t& id, char text[kMaxUserChars + 1U]) noexcept;

// ---- names
// "GITHUB" + " OLD" -> "GITHUB OLD"; copy 2..9 adds the digit: "GITHUB OLD2".
// Copy 0 or 1 adds none, and 9 is the highest. The base name is cut so that the
// whole suffix fits in kMaxNameChars, and loses the spaces at its end. `out` is
// padded with NULs and may be the label itself.
void name_with_suffix(const char label[16], const char* suffix, unsigned copy, char out[16]) noexcept;
// A name for a list of `cols` columns (5..15; `out` holds cols + 1). A longer
// name is cut in the middle and keeps its end, because that is where a kept
// copy differs from the entry itself: "MICROSOFT OLD" -> "MICROS~OLD".
void short_name(const char label[16], std::size_t cols, char* out) noexcept;

}  // namespace knd::vault
