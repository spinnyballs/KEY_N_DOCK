#include "knd/vault/totp.hpp"

#include "knd/vault/crypto.hpp"

namespace knd::vault {

std::uint32_t hotp(const std::uint8_t* key, std::size_t key_len, std::uint64_t counter,
                   std::uint32_t digits) noexcept {
  std::uint8_t msg[8];
  for (int i = 7; i >= 0; --i) {
    msg[i] = static_cast<std::uint8_t>(counter);
    counter >>= 8;
  }
  std::uint8_t mac[crypto::kSha1Bytes];
  crypto::hmac_sha1(key, key_len, msg, sizeof(msg), mac);
  const unsigned off = mac[19] & 0x0FU;
  const std::uint32_t bin = (static_cast<std::uint32_t>(mac[off] & 0x7FU) << 24) |
                            (static_cast<std::uint32_t>(mac[off + 1]) << 16) |
                            (static_cast<std::uint32_t>(mac[off + 2]) << 8) |
                            static_cast<std::uint32_t>(mac[off + 3]);
  crypto::wipe(mac, sizeof(mac));
  std::uint32_t mod = 1;
  for (std::uint32_t i = 0; i < digits && i < 9U; ++i) mod *= 10U;
  return bin % mod;
}

KeyText base32_decode(const char* text, std::uint8_t* out, std::size_t cap, std::size_t& n) noexcept {
  n = 0;
  std::size_t len = 0;
  std::uint32_t acc = 0;  // the last bits read; the low `bits` of them are not written yet
  std::uint32_t bits = 0;
  KeyText result = KeyText::kOk;
  for (const char* p = text; p != nullptr && *p != '\0' && *p != '='; ++p) {
    const char c = *p;
    if (c == ' ' || c == '-') continue;  // sites print the key in groups
    std::uint32_t v = 0;
    if (c >= 'A' && c <= 'Z') {
      v = static_cast<std::uint32_t>(c - 'A');
    } else if (c >= 'a' && c <= 'z') {
      v = static_cast<std::uint32_t>(c - 'a');
    } else if (c >= '2' && c <= '7') {
      v = static_cast<std::uint32_t>(c - '2') + 26U;
    } else {
      result = KeyText::kBadChar;
      break;
    }
    acc = (acc << 5) | v;
    bits += 5U;
    if (bits < 8U) continue;
    if (len == cap) {
      result = KeyText::kTooLong;
      break;
    }
    bits -= 8U;
    out[len++] = static_cast<std::uint8_t>(acc >> bits);
  }
  crypto::wipe(&acc, sizeof(acc));
  if (result == KeyText::kOk && len == 0U) result = KeyText::kEmpty;
  if (result == KeyText::kOk) {
    n = len;
  } else {
    crypto::wipe(out, cap);
  }
  return result;
}

bool base32_length_ok(std::size_t chars) noexcept {
  // 1 to 5 bytes take 2, 4, 5, 7 or 8 characters.
  const std::size_t rest = chars % 8U;
  return chars > 0U && rest != 1U && rest != 3U && rest != 6U;
}

void format_code(std::uint32_t code, std::uint32_t digits, char* out) noexcept {
  for (std::uint32_t i = digits; i-- > 0;) {
    out[i] = static_cast<char>('0' + code % 10U);
    code /= 10U;
  }
}

}  // namespace knd::vault
