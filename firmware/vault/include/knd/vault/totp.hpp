#pragma once
// RFC 6238 TOTP (HMAC-SHA1, 30 s step, 6 digits) from the RTC's UTC time.
//
// Seeds are stored zero-padded in EntryPlaintext::totp_seed[20]. HMAC pads
// keys shorter than its 64 B block with zeros anyway, so a 10 B or 16 B seed
// padded to 20 B gives exactly the same codes as the unpadded seed.
// Keys longer than 20 B (Amazon issues 32 B) use the 48-byte field of an entry
// that has no password; see knd/vault/entry.hpp.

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

// ---- The "setup key" a site shows next to its QR code: base32 (RFC 4648).
enum class KeyText : std::uint8_t { kOk, kEmpty, kBadChar, kTooLong };

// Decodes `text` into out[0..n). Spaces and '-' are skipped, lower case is
// accepted, and '=' ends the text. Left-over bits after the last whole byte are
// dropped, as authenticator apps do. On any error n = 0 and out[0..cap) is
// wiped: kEmpty is less than one whole byte, kTooLong is more than `cap` bytes,
// kBadChar any other character. The first problem in the text is reported.
[[nodiscard]] KeyText base32_decode(const char* text, std::uint8_t* out, std::size_t cap,
                                    std::size_t& n) noexcept;

// False when no encoder gives this many characters (1, 3 or 6 more than a
// multiple of 8), so one was probably missed or typed twice. Such a key still
// decodes: this is only for a hint on the screen.
bool base32_length_ok(std::size_t chars) noexcept;

// Writes `digits` ASCII digits with leading zeros (no terminator).
void format_code(std::uint32_t code, std::uint32_t digits, char* out) noexcept;

}  // namespace knd::vault
