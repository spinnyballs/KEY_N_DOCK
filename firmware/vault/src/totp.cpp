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

void format_code(std::uint32_t code, std::uint32_t digits, char* out) noexcept {
  for (std::uint32_t i = digits; i-- > 0;) {
    out[i] = static_cast<char>('0' + code % 10U);
    code /= 10U;
  }
}

}  // namespace knd::vault
