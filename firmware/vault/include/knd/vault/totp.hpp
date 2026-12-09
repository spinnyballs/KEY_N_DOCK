#pragma once
// RFC 6238 TOTP (HMAC-SHA1, 30 s step, 6 digits) from the RTC's UTC time.
//
// Seeds are stored zero-padded in EntryPlaintext::totp_seed[20]. HMAC pads
// keys shorter than its 64 B block with zeros anyway, so a 10 B or 16 B seed
// padded to 20 B gives exactly the same codes as the unpadded seed.
// Seeds longer than 20 B (some sites issue 32 B) do not fit the frozen slot.

#include <cstddef>
#include <cstdint>

namespace knd::vault {

inline constexpr std::uint32_t kTotpStepSeconds = 30U;
inline constexpr std::uint32_t kTotpDigits = 6U;

// RFC 4226 HOTP value for `counter`, truncated to `digits` (1..9).
std::uint32_t hotp(const std::uint8_t* key, std::size_t key_len, std::uint64_t counter,
                   std::uint32_t digits) noexcept;

// RFC 6238 TOTP at `unix_time_s`.
inline std::uint32_t totp(const std::uint8_t* key, std::size_t key_len, std::uint64_t unix_time_s,
                          std::uint32_t digits = kTotpDigits,
                          std::uint32_t step_s = kTotpStepSeconds) noexcept {
  return hotp(key, key_len, unix_time_s / step_s, digits);
}

// Seconds left in the current step (drives the OLED 30 s bar).
inline std::uint32_t totp_seconds_left(std::uint64_t unix_time_s,
                                       std::uint32_t step_s = kTotpStepSeconds) noexcept {
  return step_s - static_cast<std::uint32_t>(unix_time_s % step_s);
}

// Writes `digits` ASCII digits with leading zeros (no terminator).
void format_code(std::uint32_t code, std::uint32_t digits, char* out) noexcept;

}  // namespace knd::vault
