#pragma once
#include <cstdint>

namespace knd::vault {

enum class Status : std::uint8_t {
  kOk = 0,
  kLowBattery,      // AAA < 1050 mV: no flash write attempted (fail closed)
  kFlashError,      // erase/program failed or read-back mismatch
  kTrngError,       // HW TRNG failed: no key/nonce generated (fail closed)
  kBinderError,     // secure element (ATECC608B) did not answer
  kNotProvisioned,  // no valid vault header in either bank
  kLocked,          // operation needs the vault key
  kWrongPin,
  kWiped,           // too many PIN failures: vault erased
  kAuthFailed,      // AEAD tag / MAC mismatch (tamper or corruption)
  kEmpty,           // slot not in use
  kInvalidArgument,
  kFull,
};

}  // namespace knd::vault
