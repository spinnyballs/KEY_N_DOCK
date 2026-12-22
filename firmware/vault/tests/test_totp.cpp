#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/vault/entry.hpp"
#include "knd/vault/totp.hpp"

using namespace knd::vault;

namespace {

// The other direction, for round trips (RFC 4648, no padding).
std::string base32_encode(const std::uint8_t* data, std::size_t n) {
  std::string out;
  std::uint32_t acc = 0;
  unsigned bits = 0;
  for (std::size_t i = 0; i < n; ++i) {
    acc = (acc << 8) | data[i];
    bits += 8U;
    while (bits >= 5U) {
      bits -= 5U;
      out += "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"[(acc >> bits) & 31U];
    }
  }
  if (bits > 0U) out += "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"[(acc << (5U - bits)) & 31U];
  return out;
}

struct Decoded {
  KeyText st;
  std::vector<std::uint8_t> out;  // resized to n
};

// The buffer is exactly `cap` bytes on the heap, so ASan sees a write past it.
// It starts dirty: after an error all of it must be zero.
Decoded decode(const std::string& text, std::size_t cap = kMaxTotpKeyBytes) {
  Decoded d{KeyText::kOk, std::vector<std::uint8_t>(cap, 0xA5U)};
  std::size_t n = 999;
  d.st = base32_decode(text.c_str(), d.out.data(), cap, n);
  if (d.st == KeyText::kOk) {
    CHECK(n > 0U && n <= cap);
  } else {
    CHECK_EQ(n, 0U);
    for (const std::uint8_t b : d.out) CHECK_EQ(b, 0U);
  }
  d.out.resize(n <= cap ? n : 0U);
  return d;
}

bool gives(const std::string& text, const std::string& want) {
  const Decoded d = decode(text);
  return d.st == KeyText::kOk && std::string(d.out.begin(), d.out.end()) == want;
}

void test_base32() {
  // RFC 4648 section 10, with and without padding.
  CHECK(gives("MY======", "f"));
  CHECK(gives("MZXQ====", "fo"));
  CHECK(gives("MZXW6===", "foo"));
  CHECK(gives("MZXW6YQ=", "foob"));
  CHECK(gives("MZXW6YTB", "fooba"));
  CHECK(gives("MZXW6YTBOI======", "foobar"));
  CHECK(gives("MZXW6YTBOI", "foobar"));
  CHECK(decode("").st == KeyText::kEmpty);

  // How sites show it: groups of four, lower case, dashes.
  CHECK(gives("mzxw 6ytb oi", "foobar"));
  CHECK(gives("  MZXW-6YTB-OI  ", "foobar"));
  CHECK(gives("MzXw6yTbOi", "foobar"));
  // '=' ends the text, whatever follows.
  CHECK(gives("MZXW6YTBOI=1!\n", "foobar"));
  CHECK(gives("MZXW6=YTBOI", "foo"));

  // Less than one byte.
  for (const char* t : {"A", " ", "-", " - - ", "=", "====", "A=", "A=AAAAAAA", " z "}) {
    CHECK(decode(t).st == KeyText::kEmpty);
  }
  // 0, 1, 8 and 9 are not in the alphabet; neither are other blanks.
  for (const char* t : {"MZXW0", "1MZXW", "MZXW8", "9", "MZXW6YTBOI\n", "MZ\tXW", "MZXW_", "MZXW.", "MZ@W",
                        "MZ[W", "mz`w", "mz{w", "caf\xC3\xA9", "MZXW\x7F", "MZXW\x01"}) {
    CHECK(decode(t).st == KeyText::kBadChar);
  }
  // Every byte value: 2 x 26 letters and 6 digits decode, ' ', '-' and '=' do not count.
  int in_alphabet = 0;
  for (int c = 1; c < 256; ++c) {
    const Decoded d = decode(std::string("AAA") + static_cast<char>(c) + "AAAA");
    if (c == ' ' || c == '-') {
      CHECK(d.st == KeyText::kOk && d.out.size() == 4U);  // 7 characters
    } else if (c == '=') {
      CHECK(d.st == KeyText::kOk && d.out.size() == 1U);
    } else if (d.st == KeyText::kOk) {
      CHECK_EQ(d.out.size(), 5U);
      ++in_alphabet;
    } else {
      CHECK(d.st == KeyText::kBadChar);
    }
  }
  CHECK_EQ(in_alphabet, 58);

  // Left-over bits are dropped, also when they are not zero.
  CHECK(gives("MZ", "f"));
  CHECK(gives("M7", "g"));
  CHECK(gives("MZX", "f"));  // no encoder writes 3 characters, but it decodes
}

void test_base32_lengths() {
  // Keys of the usual sizes: 16 characters (10 B, the oldest), 32 (20 B,
  // GitHub and most others) and 52 (32 B, Amazon).
  CHECK(gives("JBSW Y3DP EHPK 3PXP", "Hello!\xDE\xAD\xBE\xEF"));
  CHECK(gives("GEZD GNBV GY3T QOJQ GEZD GNBV GY3T QOJQ", "12345678901234567890"));
  const std::string k52 = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZA";
  CHECK_EQ(k52.size(), 52U);
  CHECK(gives(k52, "12345678901234567890123456789012"));
  const Decoded d52 = decode(k52);
  EntryPlaintext e{};
  CHECK(set_totp_key(e, d52.out.data(), d52.out.size()) == Status::kOk);
  const std::uint8_t* key = nullptr;
  std::size_t n = 0;
  CHECK(totp_key(e, key, n));
  // RFC 6238's 32-byte seed, but with SHA-1 (the RFC lists it for SHA-256
  // only). Codes from Python's hmac and hashlib.
  CHECK_EQ(totp(key, n, 59ULL, 8), 97599872U);
  CHECK_EQ(totp(key, n, 1111111109ULL, 8), 82138967U);
  CHECK_EQ(totp(key, n, 20000000000ULL, 8), 3573920U);

  // The RFC 6238 vector from the text a site would show.
  const Decoded d32 = decode("gezd gnbv gy3t qojq gezd gnbv gy3t qojq");
  CHECK_EQ(totp(d32.out.data(), d32.out.size(), 59ULL, 8), 94287082U);

  // 64 characters are exactly 40 B; a 65th only adds spare bits, a 66th is a
  // whole byte too many. Blanks and padding do not count.
  const std::string k64(kMaxTotpKeyChars, 'A');
  CHECK_EQ(decode(k64).out.size(), kMaxTotpKeyBytes);
  CHECK(decode(k64 + "==").st == KeyText::kOk);
  CHECK(decode(k64 + "  --").st == KeyText::kOk);
  CHECK(decode(k64 + "A").st == KeyText::kOk);
  CHECK(decode(k64 + "AA").st == KeyText::kTooLong);
  CHECK(decode(std::string(1000, '7')).st == KeyText::kTooLong);
  // The cap itself, down to none.
  CHECK(decode("MZXW6YTB", 5).st == KeyText::kOk);
  CHECK(decode("MZXW6YTB", 4).st == KeyText::kTooLong);
  CHECK(decode("MY", 1).st == KeyText::kOk);
  CHECK(decode("MY", 0).st == KeyText::kTooLong);
  std::size_t none = 7;
  CHECK(base32_decode("MY", nullptr, 0, none) == KeyText::kTooLong);
  CHECK_EQ(none, 0U);
  CHECK(base32_decode(nullptr, nullptr, 0, none) == KeyText::kEmpty);

  CHECK(!base32_length_ok(0));
  for (const std::size_t ok : {2U, 4U, 5U, 7U, 8U, 10U, 16U, 26U, 32U, 52U, 64U}) CHECK(base32_length_ok(ok));
  for (const std::size_t bad : {1U, 3U, 6U, 9U, 11U, 14U, 17U, 33U, 51U, 54U}) CHECK(!base32_length_ok(bad));
}

void test_base32_random() {
  std::mt19937 rng(0x32U);
  // Round trip, also with the blanks and the case people type.
  for (int round = 0; round < 20000; ++round) {
    std::vector<std::uint8_t> key(1U + rng() % kMaxTotpKeyBytes);
    for (auto& b : key) b = static_cast<std::uint8_t>(rng());
    const std::string text = base32_encode(key.data(), key.size());
    CHECK(base32_length_ok(text.size()));
    CHECK(text.size() <= kMaxTotpKeyChars);
    CHECK(decode(text).out == key);
    CHECK(decode(text, key.size()).out == key);
    CHECK(decode(text, key.size() - 1U).st == KeyText::kTooLong);
    std::string typed;
    for (const char c : text) {
      if (rng() % 4U == 0U) typed += (rng() % 2U == 0U) ? ' ' : '-';
      typed += (c >= 'A' && rng() % 2U == 0U) ? static_cast<char>(c - 'A' + 'a') : c;
    }
    CHECK(decode(typed).out == key);
    if (text.size() % 8U != 0U) typed.append(8U - text.size() % 8U, '=');
    CHECK(decode(typed).out == key);
  }
  // Any bytes at all, checked against a plain second opinion.
  int ok = 0;
  int bad = 0;
  int too_long = 0;
  for (int round = 0; round < 60000; ++round) {
    const bool mostly_valid = rng() % 4U != 0U;
    std::string text(rng() % 100U, ' ');
    for (char& c : text) {
      c = mostly_valid && rng() % 200U != 0U ? "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567abcxyz -"[rng() % 40U]
                                             : static_cast<char>(rng());
    }
    const std::size_t cap = rng() % (kMaxTotpKeyBytes + 1U);
    const Decoded d = decode(text, cap);
    std::size_t chars = 0;
    KeyText want = KeyText::kOk;
    for (const char c : std::string(text.c_str())) {  // up to the first NUL
      if (c == '=') break;
      if (c == ' ' || c == '-') continue;
      if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '2' && c <= '7'))) {
        want = KeyText::kBadChar;
        break;
      }
      ++chars;
      if (chars * 5U / 8U > cap) {
        want = KeyText::kTooLong;
        break;
      }
    }
    if (want == KeyText::kOk && chars < 2U) want = KeyText::kEmpty;
    CHECK(d.st == want);
    if (d.st == KeyText::kOk) {
      CHECK_EQ(d.out.size(), chars * 5U / 8U);
      ++ok;
    }
    if (d.st == KeyText::kBadChar) ++bad;
    if (d.st == KeyText::kTooLong) ++too_long;
  }
  CHECK(ok > 3000 && bad > 3000 && too_long > 3000);
}

}  // namespace

int main() {
  // RFC 6238 Appendix B, SHA-1 seed "12345678901234567890" (exactly 20 B).
  const auto* seed = reinterpret_cast<const std::uint8_t*>("12345678901234567890");
  struct { std::uint64_t t; std::uint32_t code8; } v[] = {
      {59ULL, 94287082U},         {1111111109ULL, 7081804U},   {1111111111ULL, 14050471U},
      {1234567890ULL, 89005924U}, {2000000000ULL, 69279037U},  {20000000000ULL, 65353130U},
  };
  for (const auto& x : v) {
    CHECK_EQ(totp(seed, 20, x.t, 8), x.code8);
    CHECK_EQ(totp(seed, 20, x.t), x.code8 % 1000000U);  // 6-digit = same value mod 10^6
  }
  // RFC 4226 Appendix D HOTP values.
  const std::uint32_t hotp_expect[] = {755224, 287082, 359152, 969429, 338314,
                                       254676, 287922, 162583, 399871, 520489};
  for (std::uint32_t c = 0; c < 10; ++c) CHECK_EQ(hotp(seed, 20, c, 6), hotp_expect[c]);

  // Zero-padding a short seed to the 20 B slot does not change the code.
  std::uint8_t short_seed[10] = {0x48, 0x65, 0x6c, 0x6c, 0x6f, 0x21, 0xde, 0xad, 0xbe, 0xef};
  std::uint8_t padded[20] = {};
  std::memcpy(padded, short_seed, 10);
  CHECK_EQ(totp(short_seed, 10, 1700000000ULL), totp(padded, 20, 1700000000ULL));

  char buf[6];
  format_code(7081804U % 1000000U, 6, buf);
  CHECK(std::memcmp(buf, "081804", 6) == 0);
  CHECK_EQ(totp_seconds_left(59), 1U);
  CHECK_EQ(totp_seconds_left(60), 30U);

  test_base32();
  test_base32_lengths();
  test_base32_random();
  return check::finish("test_totp");
}
