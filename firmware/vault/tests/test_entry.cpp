// The three kinds of vault record: accounts, 2FA-only entries, user cards.
#include <cstdint>
#include <cstring>
#include <random>

#include "check.hpp"
#include "knd/vault/entry.hpp"
#include "knd/vault/totp.hpp"

using namespace knd::vault;

namespace {

constexpr std::size_t kWideAt = offsetof(EntryPlaintext, password);

std::mt19937 rng(0x4B4E44U);  // fixed seed: a failure can be repeated
std::uint8_t rnd() { return static_cast<std::uint8_t>(rng()); }
std::size_t rnd_below(std::size_t n) { return static_cast<std::size_t>(rng()) % n; }

const std::uint8_t* bytes(const EntryPlaintext& e) { return reinterpret_cast<const std::uint8_t*>(&e); }

bool same(const EntryPlaintext& a, const EntryPlaintext& b) { return std::memcmp(&a, &b, sizeof(a)) == 0; }

bool all_zero(const void* p, std::size_t n) {
  const auto* b = static_cast<const std::uint8_t*>(p);
  for (std::size_t i = 0; i < n; ++i) {
    if (b[i] != 0U) return false;
  }
  return true;
}

// strnlen is not in ISO C++.
std::size_t length_in(const char* s, std::size_t cap) {
  std::size_t n = 0;
  while (n < cap && s[n] != '\0') ++n;
  return n;
}

unsigned flags(const EntryPlaintext& e) { return e.entry_flags; }

// Fields no setter for passwords and keys may touch are filled with a pattern.
EntryPlaintext account() {
  EntryPlaintext e{};
  e.entry_flags = kFlagOccupied | kFlagFavorite | kFlagAppendEnter;
  e.usage_count = 0x1234U;
  std::memcpy(e.label, "GITHUB", 6);
  std::memcpy(e.username, "me@x.io", 7);
  return e;
}
constexpr unsigned kBaseFlags = kFlagOccupied | kFlagFavorite | kFlagAppendEnter;

// Everything before the wide field, apart from the flags.
bool head_kept(const EntryPlaintext& e) {
  const EntryPlaintext a = account();
  return std::memcmp(bytes(e) + 2, bytes(a) + 2, kWideAt - 2U) == 0 && (flags(e) & kBaseFlags) == kBaseFlags;
}

void make_key(std::uint8_t* key, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) key[i] = static_cast<std::uint8_t>(rnd() | 1U);  // never 0
}

void test_passwords() {
  EntryPlaintext e = account();
  CHECK(!has_password(e));
  CHECK(set_password(e, "hunter2") == Status::kOk);
  CHECK(has_password(e));
  CHECK_MEM(e.password, "hunter2", 8);
  CHECK(all_zero(e.password + 7, sizeof(e.password) - 7U));
  CHECK(head_kept(e));

  // All 28 characters are used, with no NUL. The key next to them stays.
  std::uint8_t key[20];
  make_key(key, sizeof(key));
  CHECK(set_totp_key(e, key, sizeof(key)) == Status::kOk);
  CHECK(set_password(e, "Pa$$w0rd~1234567890123456789") == Status::kOk);
  CHECK_MEM(e.password, "Pa$$w0rd~1234567890123456789", 28);
  CHECK_MEM(e.totp_seed, key, 20);
  CHECK(has_password(e));

  // A shorter one leaves nothing of the longer one.
  CHECK(set_password(e, "x") == Status::kOk);
  CHECK(e.password[0] == 'x' && all_zero(e.password + 1, sizeof(e.password) - 1U));

  // Refused: empty, 29 characters, no text at all.
  const EntryPlaintext before = e;
  CHECK(set_password(e, "") == Status::kInvalidArgument);
  CHECK(set_password(e, "12345678901234567890123456789") == Status::kInvalidArgument);
  CHECK(set_password(e, nullptr) == Status::kInvalidArgument);
  CHECK(same(e, before));

  // The text may come from the entry itself.
  CHECK(set_password(e, "abcdef") == Status::kOk);
  CHECK(set_password(e, e.password + 2) == Status::kOk);
  CHECK(std::strcmp(e.password, "cdef") == 0);
  CHECK(all_zero(e.password + 4, sizeof(e.password) - 4U));
}

// Zero padding does not change a code: HMAC pads the key with zeros itself.
void test_key_codes() {
  constexpr std::uint64_t kTimes[] = {0ULL, 59ULL, 1111111109ULL, 1700000000ULL, 20000000000ULL};
  for (const std::size_t len : {1U, 10U, 16U, 20U, 21U, 32U, 40U}) {
    std::uint8_t key[kMaxTotpKeyBytes];
    make_key(key, sizeof(key));
    EntryPlaintext e = account();
    CHECK(set_totp_key(e, key, len) == Status::kOk);
    const std::uint8_t* k = nullptr;
    std::size_t n = 0;
    CHECK(totp_key(e, k, n));
    CHECK_EQ(n, len <= 20U ? 20U : kWideBytes);
    CHECK(k == bytes(e) + (len <= 20U ? offsetof(EntryPlaintext, totp_seed) : kWideAt));
    CHECK_MEM(k, key, len);
    CHECK(all_zero(k + len, n - len));
    CHECK_EQ(flags(e), kBaseFlags | kFlagHasTotp | (len <= 20U ? 0U : static_cast<unsigned>(kFlagLongTotp)));
    CHECK(head_kept(e));
    for (const std::uint64_t t : kTimes) CHECK_EQ(totp(k, n, t, 8), totp(key, len, t, 8));
  }

  // RFC 6238 Appendix B (SHA-1), through an entry. The RFC's seed is 20 B;
  // padded to the 48 B of the wide field it must give the same codes.
  const auto* seed = reinterpret_cast<const std::uint8_t*>("12345678901234567890");
  constexpr struct { std::uint64_t t; std::uint32_t code8; } kRfc[] = {
      {59ULL, 94287082U},         {1111111109ULL, 7081804U},  {1111111111ULL, 14050471U},
      {1234567890ULL, 89005924U}, {2000000000ULL, 69279037U}, {20000000000ULL, 65353130U},
  };
  EntryPlaintext e = account();
  CHECK(set_totp_key(e, seed, 20) == Status::kOk);
  std::uint8_t wide[kWideBytes] = {};
  std::memcpy(wide, seed, 20);
  const std::uint8_t* k = nullptr;
  std::size_t n = 0;
  CHECK(totp_key(e, k, n));
  for (const auto& v : kRfc) {
    CHECK_EQ(totp(k, n, v.t, 8), v.code8);
    CHECK_EQ(totp(wide, sizeof(wide), v.t, 8), v.code8);
  }
}

// What an entry holds, for the transition table below.
enum class Has { kNothing, kPassword, kShort, kPasswordShort, kLong };
constexpr Has kAll[] = {Has::kNothing, Has::kPassword, Has::kShort, Has::kPasswordShort, Has::kLong};

struct Made {
  EntryPlaintext e;
  std::uint8_t key[kMaxTotpKeyBytes];
};

Made made(Has h) {
  Made m{};
  m.e = account();
  make_key(m.key, sizeof(m.key));
  if (h == Has::kPassword || h == Has::kPasswordShort) {
    CHECK(set_password(m.e, "Pa$$w0rd~1234567890123456789") == Status::kOk);
  }
  if (h == Has::kShort || h == Has::kPasswordShort) CHECK(set_totp_key(m.e, m.key, 20) == Status::kOk);
  if (h == Has::kLong) CHECK(set_totp_key(m.e, m.key, 40) == Status::kOk);
  return m;
}

void test_transitions() {
  for (const Has from : kAll) {
    const Made m = made(from);
    const bool had_pw = from == Has::kPassword || from == Has::kPasswordShort;
    const bool had_short = from == Has::kShort || from == Has::kPasswordShort;
    CHECK_EQ(has_password(m.e), had_pw);

    // -> a short key: always possible. A long key before it leaves no bytes.
    {
      EntryPlaintext e = m.e;
      std::uint8_t key[10];
      make_key(key, sizeof(key));
      CHECK(set_totp_key(e, key, sizeof(key)) == Status::kOk);
      CHECK_EQ(flags(e), kBaseFlags | kFlagHasTotp);
      CHECK_MEM(e.totp_seed, key, sizeof(key));
      CHECK(all_zero(e.totp_seed + sizeof(key), sizeof(e.totp_seed) - sizeof(key)));
      if (had_pw) {
        CHECK_MEM(e.password, m.e.password, sizeof(e.password));
      } else {
        CHECK(all_zero(e.password, sizeof(e.password)));
      }
      CHECK(head_kept(e));
    }
    // -> a long key: only without a password.
    {
      EntryPlaintext e = m.e;
      std::uint8_t key[21];
      make_key(key, sizeof(key));
      const Status st = set_totp_key(e, key, sizeof(key));
      if (had_pw) {
        CHECK(st == Status::kInvalidArgument);
        CHECK(same(e, m.e));
      } else {
        CHECK(st == Status::kOk);
        CHECK_EQ(flags(e), kBaseFlags | kFlagHasTotp | kFlagLongTotp);
        CHECK_MEM(bytes(e) + kWideAt, key, sizeof(key));
        CHECK(all_zero(bytes(e) + kWideAt + sizeof(key), kWideBytes - sizeof(key)));
        CHECK(!has_password(e));
        CHECK(head_kept(e));
      }
    }
    // -> a password: not next to a long key.
    {
      EntryPlaintext e = m.e;
      const Status st = set_password(e, "new one");
      if (from == Has::kLong) {
        CHECK(st == Status::kInvalidArgument);
        CHECK(same(e, m.e));
      } else {
        CHECK(st == Status::kOk);
        CHECK(has_password(e));
        CHECK(std::strcmp(e.password, "new one") == 0);
        CHECK_EQ(flags(e), flags(m.e));
        CHECK_MEM(e.totp_seed, m.e.totp_seed, sizeof(e.totp_seed));
        CHECK(head_kept(e));
      }
    }
    // -> no key: the password stays, the key bytes do not.
    {
      EntryPlaintext e = m.e;
      clear_totp_key(e);
      const std::uint8_t* k = bytes(e);
      std::size_t n = 99;
      CHECK(!totp_key(e, k, n));
      CHECK(k == nullptr);
      CHECK_EQ(n, 0U);
      CHECK_EQ(flags(e), kBaseFlags);
      CHECK(all_zero(e.totp_seed, sizeof(e.totp_seed)));
      if (had_pw) {
        CHECK_MEM(e.password, m.e.password, sizeof(e.password));
      } else {
        CHECK(all_zero(e.password, sizeof(e.password)));
      }
      CHECK(head_kept(e));
      // Once the key is gone, a password fits again.
      CHECK(set_password(e, "again") == Status::kOk);
      CHECK(has_password(e));
    }
    // Refused keys: none, too long, no pointer.
    {
      EntryPlaintext e = m.e;
      const std::uint8_t key[41] = {1U};
      CHECK(set_totp_key(e, key, 0) == Status::kInvalidArgument);
      CHECK(set_totp_key(e, key, 41) == Status::kInvalidArgument);
      CHECK(set_totp_key(e, nullptr, 20) == Status::kInvalidArgument);
      CHECK(same(e, m.e));
      const std::uint8_t* k = nullptr;
      std::size_t n = 0;
      CHECK_EQ(totp_key(e, k, n), had_short || from == Has::kLong);
    }
  }

  // The key may come from the entry itself, in both directions.
  Made m = made(Has::kLong);
  CHECK(set_totp_key(m.e, bytes(m.e) + kWideAt + 24, 16) == Status::kOk);
  CHECK_MEM(m.e.totp_seed, m.key + 24, 16);
  CHECK(all_zero(m.e.password, sizeof(m.e.password)));
  CHECK(all_zero(m.e.totp_seed + 16, 4));
  m = made(Has::kLong);
  CHECK(set_totp_key(m.e, bytes(m.e) + kWideAt + 5, 30) == Status::kOk);
  CHECK_MEM(bytes(m.e) + kWideAt, m.key + 5, 30);
  CHECK(all_zero(bytes(m.e) + kWideAt + 30, kWideBytes - 30U));
}

void test_user_fields() {
  EntryPlaintext e = account();
  std::uint8_t id = 77;
  char out[kMaxUserChars + 1U];
  CHECK(user_kind(e, id) == UserKind::kInline);
  CHECK_EQ(id, 77U);  // only set for a card
  CHECK(inline_user(e, out));
  CHECK(std::strcmp(out, "me@x.io") == 0);

  // 20 characters without a NUL.
  std::memcpy(e.username, "12345678901234567890", 20);
  CHECK(user_kind(e, id) == UserKind::kInline);
  CHECK(inline_user(e, out));
  CHECK(std::strcmp(out, "12345678901234567890") == 0);

  // Naming a card leaves nothing of the old username.
  EntryPlaintext before = e;
  set_user_card(e, 7);
  CHECK(user_kind(e, id) == UserKind::kCard);
  CHECK_EQ(id, 7U);
  CHECK_EQ(e.username[0], kUserCardMark);
  CHECK(all_zero(e.username + 2, sizeof(e.username) - 2U));
  CHECK_EQ(flags(e), kBaseFlags | kFlagTypeUsername);
  CHECK(!inline_user(e, out));
  CHECK_EQ(out[0], '\0');
  CHECK_MEM(bytes(e) + kWideAt, bytes(before) + kWideAt, kWideBytes);

  // An id no card can have is not written.
  before = e;
  set_user_card(e, static_cast<std::uint8_t>(kMaxUserCards));
  CHECK(same(e, before));

  set_user_none(e);
  CHECK(user_kind(e, id) == UserKind::kNone);
  CHECK(all_zero(e.username, sizeof(e.username)));
  CHECK_EQ(flags(e), kBaseFlags);
  std::memset(out, 'x', sizeof(out));
  CHECK(!inline_user(e, out));
  CHECK_EQ(out[0], '\0');
}

void test_user_cards() {
  EntryPlaintext c;
  std::memset(&c, 0xA5, sizeof(c));
  CHECK(make_user_card(c, 3, "someone@example.com") == Status::kOk);
  CHECK(is_user_card(c));
  CHECK_EQ(flags(c), static_cast<unsigned>(kFlagOccupied | kFlagUserCard));
  CHECK(all_zero(bytes(c) + 2, offsetof(EntryPlaintext, username) - 2U));
  CHECK_EQ(c.username[0], kUserCardMark);
  CHECK_EQ(c.username[1], 3U);
  CHECK(all_zero(c.username + 2, sizeof(c.username) - 2U));
  std::uint8_t id = 0;
  char text[kMaxUserChars + 1U];
  CHECK(user_card(c, id, text));
  CHECK_EQ(id, 3U);
  CHECK(std::strcmp(text, "someone@example.com") == 0);
  CHECK(all_zero(bytes(c) + kWideAt + 19, kWideBytes - 19U));

  // A card is not an account: no password, no key, no username of its own.
  CHECK(!has_password(c));
  const std::uint8_t* k = nullptr;
  std::size_t n = 0;
  CHECK(!totp_key(c, k, n));
  CHECK(user_kind(c, id) == UserKind::kNone);
  CHECK(!inline_user(c, text));
  CHECK_EQ(text[0], '\0');

  // ... and nothing for accounts changes one, also with a text that reaches
  // into totp_seed and with stray 2FA flags.
  CHECK(make_user_card(c, 3, "a.rather.long.name.for.a.mailbox@example.com") == Status::kOk);
  c.entry_flags = static_cast<std::uint16_t>(c.entry_flags | kFlagHasTotp);
  CHECK(!totp_key(c, k, n));
  const EntryPlaintext before = c;
  const std::uint8_t key[40] = {1U};
  CHECK(set_password(c, "pw") == Status::kInvalidArgument);
  CHECK(set_totp_key(c, key, 20) == Status::kInvalidArgument);
  CHECK(set_totp_key(c, key, 40) == Status::kInvalidArgument);
  clear_totp_key(c);
  set_user_card(c, 1);
  set_user_none(c);
  CHECK(same(c, before));

  // The longest text: 47 characters, through the end of `password` and on.
  const char* const long47 = "abcdefghijklmnopqrstuvwxyz0123456789@example.uk";
  CHECK_EQ(std::strlen(long47), kMaxUserChars);
  CHECK(make_user_card(c, 19, long47) == Status::kOk);
  CHECK(user_card(c, id, text));
  CHECK_EQ(id, 19U);
  CHECK(std::strcmp(text, long47) == 0);
  // The text may come from the record it goes into.
  CHECK(make_user_card(c, 4, reinterpret_cast<const char*>(bytes(c)) + kWideAt + 10) == Status::kOk);
  CHECK(user_card(c, id, text));
  CHECK(id == 4U && std::strcmp(text, long47 + 10) == 0);

  // Refused, and the record is left all zero.
  const struct { std::uint8_t id; const char* text; } bad[] = {
      {0, ""},
      {0, nullptr},
      {0, "abcdefghijklmnopqrstuvwxyz0123456789@example.uk1"},  // 48
      {static_cast<std::uint8_t>(kMaxUserCards), "a"},
      {255, "a"},
      {0, "caf\xC3\xA9"},  // user_card() could not read it back
      {0, "a\tb"},
      {0, "a\x7F"},
  };
  for (const auto& b : bad) {
    std::memset(&c, 0xA5, sizeof(c));
    CHECK(make_user_card(c, b.id, b.text) == Status::kInvalidArgument);
    CHECK(all_zero(&c, sizeof(c)));
  }

  // Damaged cards are not read, and `text` ends up empty.
  EntryPlaintext good;
  CHECK(make_user_card(good, 5, "a b~") == Status::kOk);  // 0x20 and 0x7E are fine
  CHECK(user_card(good, id, text));
  for (int kind = 0; kind < 8; ++kind) {
    c = good;
    auto* w = reinterpret_cast<std::uint8_t*>(&c) + kWideAt;
    switch (kind) {
      case 0: c.entry_flags = kFlagOccupied; break;
      case 1: c.username[0] = 0xFEU; break;
      case 2: c.username[1] = static_cast<std::uint8_t>(kMaxUserCards); break;
      case 3: w[0] = 0U; break;
      case 4: std::memset(w, 'a', kWideBytes); break;  // no NUL
      case 5: w[1] = 0x1FU; break;
      case 6: w[1] = 0x7FU; break;
      default: w[1] = 0x80U; break;
    }
    std::memset(text, 'x', sizeof(text));
    id = 9;
    CHECK(!user_card(c, id, text));
    CHECK_EQ(text[0], '\0');
    CHECK_EQ(id, 9U);
  }
}

bool named(const char* label, const char* suffix, unsigned copy, const char* want) {
  char in[16] = {};
  std::memcpy(in, label, length_in(label, sizeof(in)));  // 16 characters: no NUL
  char out[16];
  std::memset(out, 'x', sizeof(out));
  name_with_suffix(in, suffix, copy, out);
  char expect[16] = {};
  std::memcpy(expect, want, std::strlen(want));
  const bool ok = std::memcmp(out, expect, sizeof(out)) == 0;
  // The label's own field may be the output.
  name_with_suffix(in, suffix, copy, in);
  return ok && std::memcmp(in, expect, sizeof(in)) == 0;
}

void test_names() {
  CHECK(named("GITHUB", " OLD", 0, "GITHUB OLD"));
  CHECK(named("GITHUB", " OLD", 1, "GITHUB OLD"));
  CHECK(named("GITHUB", " OLD", 2, "GITHUB OLD2"));
  CHECK(named("GITHUB", " OLD", 9, "GITHUB OLD9"));
  CHECK(named("GITHUB", " OLD", 10, "GITHUB OLD9"));
  CHECK(named("GITHUB", " OLD", ~0U, "GITHUB OLD9"));
  CHECK(named("GITHUB", "", 0, "GITHUB"));
  CHECK(named("GITHUB", nullptr, 3, "GITHUB3"));
  CHECK(named("", " OLD", 0, " OLD"));
  // 11 + 4 fits; 12 does not; with a digit only 10 do.
  CHECK(named("ABCDEFGHIJK", " OLD", 0, "ABCDEFGHIJK OLD"));
  CHECK(named("ABCDEFGHIJKL", " OLD", 0, "ABCDEFGHIJK OLD"));
  CHECK(named("ABCDEFGHIJK", " OLD", 2, "ABCDEFGHIJ OLD2"));
  CHECK(named("ABCDEFGHIJKLMNO", " 2FA", 0, "ABCDEFGHIJK 2FA"));
  CHECK(named("ABCDEFGHIJKLMNOP", " 2FA", 3, "ABCDEFGHIJ 2FA3"));  // 16, no NUL
  CHECK(named("ABCDEFGHIJKLMNOP", "", 0, "ABCDEFGHIJKLMNO"));
  // The cut must not leave two spaces in a row.
  CHECK(named("ABCDEFGHI  LMNO", " OLD", 0, "ABCDEFGHI OLD"));
  CHECK(named("ABCDEFGHIJ LMNO", " OLD", 0, "ABCDEFGHIJ OLD"));
  CHECK(named("GITHUB ", " OLD", 0, "GITHUB OLD"));
  // A suffix that alone is too long is cut as well, and the digit still fits.
  CHECK(named("GITHUB", "0123456789ABCDEFGHIJ", 0, "0123456789ABCDE"));
  CHECK(named("GITHUB", "0123456789ABCDEFGHIJ", 4, "0123456789ABCD4"));
}

// Whatever is in the 88 bytes, the readers stay inside them and give back
// terminated text. The entry is on its own heap block so ASan sees any
// overrun, and the outputs are exactly as large as the contract says.
void test_fuzz_readers() {
  int cards = 0;
  int keys = 0;
  for (int round = 0; round < 60000; ++round) {
    auto* e = new EntryPlaintext;
    auto* raw = reinterpret_cast<std::uint8_t*>(e);
    const std::size_t shape = rnd_below(4);
    for (std::size_t i = 0; i < sizeof(*e); ++i) {
      // Plain noise, printable noise, or mostly zeros: each reaches other paths.
      raw[i] = shape == 0 ? rnd() : shape == 1 ? static_cast<std::uint8_t>(0x20U + rnd_below(95)) : 0U;
      if (shape == 3 && rnd_below(3) == 0) raw[i] = static_cast<std::uint8_t>(0x20U + rnd_below(95));
    }
    e->entry_flags = static_cast<std::uint16_t>(rng());
    if (rnd_below(2) == 0) {
      e->username[0] = kUserCardMark;
      e->username[1] = static_cast<std::uint8_t>(rnd_below(24));
    }
    const EntryPlaintext before = *e;

    auto* text = new char[kMaxUserChars + 1U];
    std::memset(text, 'x', kMaxUserChars + 1U);
    std::uint8_t id = 200;
    const bool card = user_card(*e, id, text);
    const std::size_t len = length_in(text, kMaxUserChars + 1U);
    CHECK(len <= kMaxUserChars);
    CHECK_EQ(card, len != 0U);
    CHECK_EQ(card, id < kMaxUserCards);
    if (card) {
      ++cards;
      CHECK(is_user_card(*e));
      CHECK_MEM(text, raw + kWideAt, len + 1U);
      // What is read can be written again.
      EntryPlaintext again;
      CHECK(make_user_card(again, id, text) == Status::kOk);
    }

    std::memset(text, 'x', kMaxUserChars + 1U);
    id = 200;
    const UserKind kind = user_kind(*e, id);
    CHECK((kind == UserKind::kCard && id == e->username[1]) || (kind != UserKind::kCard && id == 200U));
    const bool inl = inline_user(*e, text);
    CHECK_EQ(inl, kind == UserKind::kInline);
    CHECK_EQ(inl, length_in(text, kMaxUserChars + 1U) != 0U);
    CHECK(length_in(text, kMaxUserChars + 1U) <= sizeof(e->username));
    if (is_user_card(*e)) CHECK(kind == UserKind::kNone);

    const std::uint8_t* k = raw;
    std::size_t n = 99;
    if (totp_key(*e, k, n)) {
      ++keys;
      CHECK(n == 20U || n == kWideBytes);
      CHECK(k + n == raw + sizeof(*e));  // both fields end with the record
      (void)totp(k, n, 1700000000ULL);
    } else {
      CHECK(k == nullptr && n == 0U);
    }
    if (has_password(*e)) {
      CHECK((e->entry_flags & (kFlagLongTotp | kFlagUserCard)) == 0U && e->password[0] != '\0');
    }
    CHECK(same(*e, before));

    // The setters stay inside a random record too, and refuse without a trace.
    std::uint8_t key[kMaxTotpKeyBytes + 2U];
    make_key(key, sizeof(key));
    const std::size_t key_len = rnd_below(sizeof(key) + 1U);
    if (set_totp_key(*e, key, key_len) == Status::kOk) {
      CHECK(totp_key(*e, k, n));
      CHECK_EQ(totp(k, n, 1700000000ULL), totp(key, key_len, 1700000000ULL));
      clear_totp_key(*e);
      CHECK(!totp_key(*e, k, n));
    } else {
      CHECK(same(*e, before));
    }
    char out[16];
    name_with_suffix(e->label, " OLD", static_cast<unsigned>(rnd_below(12)), out);
    CHECK(length_in(out, sizeof(out)) < sizeof(out));
    delete[] text;
    delete e;
  }
  // The shapes above really reach both.
  CHECK(cards > 500);
  CHECK(keys > 5000);
}

}  // namespace

int main() {
  test_passwords();
  test_key_codes();
  test_transitions();
  test_user_fields();
  test_user_cards();
  test_names();
  test_fuzz_readers();
  return check::finish("test_entry");
}
