#include <cstdint>
#include <cstring>

#include "check.hpp"
#include "knd/vault/totp.hpp"

using namespace knd::vault;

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
  return check::finish("test_totp");
}
