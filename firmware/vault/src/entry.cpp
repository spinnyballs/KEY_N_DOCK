#include "knd/vault/entry.hpp"

#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::vault {
namespace {

constexpr std::size_t kWideOffset = offsetof(EntryPlaintext, password);
static_assert(kWideOffset + kWideBytes == sizeof(EntryPlaintext), "the wide field ends the record");
static_assert(kWideBytes <= 64U, "HMAC-SHA1 zero-pads keys up to 64 bytes but hashes longer ones");
static_assert(kMaxTotpKeyBytes <= kWideBytes, "the longest 2FA key must fit in the wide field");
static_assert(kMaxTotpKeyChars * 5U / 8U == kMaxTotpKeyBytes, "base32 holds 5 bits per character");

// The 48 bytes run across two members, so they are reached from the start of
// the (packed, trivially copyable) record and not by running past `password`.
std::uint8_t* wide(EntryPlaintext& e) noexcept { return reinterpret_cast<std::uint8_t*>(&e) + kWideOffset; }
const std::uint8_t* wide(const EntryPlaintext& e) noexcept {
  return reinterpret_cast<const std::uint8_t*>(&e) + kWideOffset;
}

bool has_flag(const EntryPlaintext& e, EntryFlags f) noexcept { return (e.entry_flags & f) != 0U; }
void put_flag(EntryPlaintext& e, EntryFlags f, bool on) noexcept {
  e.entry_flags = static_cast<std::uint16_t>(on ? (e.entry_flags | f) : (e.entry_flags & ~f));
}

// Characters before the NUL, looking at no more than `cap` bytes.
std::size_t length_in(const char* s, std::size_t cap) noexcept {
  std::size_t n = 0;
  while (n < cap && s[n] != '\0') ++n;
  return n;
}

bool printable(const char* s, std::size_t n) noexcept {
  for (std::size_t i = 0; i < n; ++i) {
    if (s[i] < ' ' || s[i] > '~') return false;
  }
  return true;
}

// Fills field[0..size) with src[0..n) and zeros. memmove and no temporary
// copy: `src` may lie inside the entry, and no secret is left on the stack.
void put_padded(void* field, std::size_t size, const void* src, std::size_t n) noexcept {
  std::memmove(field, src, n);
  crypto::wipe(static_cast<std::uint8_t*>(field) + n, size - n);
}

}  // namespace

// ------------------------------------------------------------------ passwords
bool has_password(const EntryPlaintext& e) noexcept {
  // For these two kinds the first bytes of `password` are key or card text,
  // and with a flag from newer firmware they could be anything.
  if (has_flag(e, kFlagLongTotp) || is_user_card(e) || !known_flags(e)) return false;
  return e.password[0] != '\0';
}

Status set_password(EntryPlaintext& e, const char* text) noexcept {
  if (text == nullptr || has_flag(e, kFlagLongTotp) || is_user_card(e)) return Status::kInvalidArgument;
  const std::size_t n = length_in(text, kMaxPasswordChars + 1U);
  if (n == 0U || n > kMaxPasswordChars) return Status::kInvalidArgument;
  put_padded(e.password, sizeof(e.password), text, n);
  return Status::kOk;
}

// ------------------------------------------------------------------ 2FA keys
Status set_totp_key(EntryPlaintext& e, const std::uint8_t* key, std::size_t n) noexcept {
  if (key == nullptr || n == 0U || n > kMaxTotpKeyBytes || is_user_card(e)) return Status::kInvalidArgument;
  if (n > sizeof(e.totp_seed)) {
    if (has_password(e)) return Status::kInvalidArgument;
    put_padded(wide(e), kWideBytes, key, n);  // covers totp_seed, so an old short key is gone too
    put_flag(e, kFlagLongTotp, true);
  } else {
    put_padded(e.totp_seed, sizeof(e.totp_seed), key, n);
    if (has_flag(e, kFlagLongTotp)) {
      // The rest of the old long key must not turn into a password.
      crypto::wipe(e.password, sizeof(e.password));
      put_flag(e, kFlagLongTotp, false);
    }
  }
  put_flag(e, kFlagHasTotp, true);
  return Status::kOk;
}

void clear_totp_key(EntryPlaintext& e) noexcept {
  if (is_user_card(e)) return;  // those bytes are the card's text
  if (has_flag(e, kFlagLongTotp)) {
    crypto::wipe(wide(e), kWideBytes);
  } else {
    crypto::wipe(e.totp_seed, sizeof(e.totp_seed));
  }
  put_flag(e, kFlagLongTotp, false);
  put_flag(e, kFlagHasTotp, false);
}

bool totp_key(const EntryPlaintext& e, const std::uint8_t*& key, std::size_t& n) noexcept {
  key = nullptr;
  n = 0;
  if (!has_flag(e, kFlagHasTotp) || is_user_card(e)) return false;
  const bool is_long = has_flag(e, kFlagLongTotp);
  key = is_long ? wide(e) : e.totp_seed;
  n = is_long ? kWideBytes : sizeof(e.totp_seed);
  return true;
}

// ------------------------------------------------------------------ usernames
UserKind user_kind(const EntryPlaintext& e, std::uint8_t& card_id) noexcept {
  if (is_user_card(e) || e.username[0] == 0U) return UserKind::kNone;
  if (e.username[0] != kUserCardMark) return UserKind::kInline;
  card_id = e.username[1];
  return UserKind::kCard;
}

void set_user_none(EntryPlaintext& e) noexcept {
  if (is_user_card(e)) return;
  std::memset(e.username, 0, sizeof(e.username));
  put_flag(e, kFlagTypeUsername, false);
}

void set_user_card(EntryPlaintext& e, std::uint8_t card_id) noexcept {
  if (is_user_card(e) || card_id >= kMaxUserCards) return;
  std::memset(e.username, 0, sizeof(e.username));
  e.username[0] = kUserCardMark;
  e.username[1] = card_id;
  put_flag(e, kFlagTypeUsername, true);
}

bool inline_user(const EntryPlaintext& e, char out[kMaxUserChars + 1U]) noexcept {
  static_assert(sizeof(e.username) <= kMaxUserChars, "a full username field and its NUL must fit");
  std::memset(out, 0, kMaxUserChars + 1U);
  std::uint8_t id = 0;
  if (user_kind(e, id) != UserKind::kInline) return false;
  const char* text = reinterpret_cast<const char*>(e.username);
  std::memcpy(out, text, length_in(text, sizeof(e.username)));
  return true;
}

Status make_user_card(EntryPlaintext& out, std::uint8_t id, const char* text) noexcept {
  const std::size_t n = text != nullptr ? length_in(text, kMaxUserChars + 1U) : 0U;
  // Text that user_card() would not read back is refused here, while the
  // owner can still correct it.
  if (n == 0U || n > kMaxUserChars || id >= kMaxUserCards || !printable(text, n)) {
    crypto::wipe(&out, sizeof(out));
    return Status::kInvalidArgument;
  }
  put_padded(wide(out), kWideBytes, text, n);  // first: `text` may lie in `out`
  crypto::wipe(&out, kWideOffset);
  out.entry_flags = kFlagOccupied | kFlagUserCard;
  out.username[0] = kUserCardMark;
  out.username[1] = id;
  return Status::kOk;
}

bool user_card(const EntryPlaintext& e, std::uint8_t& id, char text[kMaxUserChars + 1U]) noexcept {
  std::memset(text, 0, kMaxUserChars + 1U);
  if (!is_user_card(e) || e.username[0] != kUserCardMark || e.username[1] >= kMaxUserCards) return false;
  const char* src = reinterpret_cast<const char*>(wide(e));
  const std::size_t n = length_in(src, kWideBytes);
  if (n == 0U || n > kMaxUserChars || !printable(src, n)) return false;
  std::memcpy(text, src, n);
  id = e.username[1];
  return true;
}

// ------------------------------------------------------------------ names
void name_with_suffix(const char label[16], const char* suffix, unsigned copy, char out[16]) noexcept {
  const char digit = copy < 2U ? '\0' : static_cast<char>('0' + (copy > 9U ? 9U : copy));
  const std::size_t room = kMaxNameChars - (digit != '\0' ? 1U : 0U);
  const std::size_t suffix_len = suffix != nullptr ? length_in(suffix, room) : 0U;
  std::size_t base = length_in(label, room - suffix_len);
  while (base > 0U && label[base - 1U] == ' ') --base;  // "MY BANK " + " OLD" has one space
  char name[kMaxNameChars + 1U] = {};                   // apart from `out`, which may be `label`
  std::memcpy(name, label, base);
  if (suffix_len != 0U) std::memcpy(name + base, suffix, suffix_len);
  name[base + suffix_len] = digit;
  std::memcpy(out, name, sizeof(name));
}

void short_name(const char label[16], std::size_t cols, char* out) noexcept {
  const std::size_t n = length_in(label, kMaxNameChars);
  if (n <= cols) {
    std::memcpy(out, label, n);
    out[n] = '\0';
    return;
  }
  // The last word when it is short ("OLD", "OLD2", "2FA"), else 4 characters.
  std::size_t tail = n - 4U;
  for (std::size_t i = tail; i + 1U < n; ++i) {
    if (label[i] == ' ') tail = i + 1U;
  }
  const std::size_t end = n - tail;
  std::size_t head = cols - end - 1U;
  while (head > 0U && label[head - 1U] == ' ') --head;  // "MY BANK ~2" reads worse than "MY BANK~2"
  std::memcpy(out, label, head);
  out[head] = '~';
  std::memcpy(out + head + 1U, label + tail, end);
  out[head + 1U + end] = '\0';
}

}  // namespace knd::vault
