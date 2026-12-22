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
  kChipLimit,       // secure element has no PIN tries left: the 24 words are needed (PIN not tried, no strike)
  kChipBound,       // secure element belongs to another vault: that vault's 24 words are needed
  kChipSetup,       // secure element is not set up and locked as planned (bring-up E4)
  kChipChanged,     // secure element isn't the one this vault belongs to: no PIN was saved with it (see accept_chip())
  kNoPin,           // the vault has no PIN since accept_chip(): the 24 words are needed (PIN not tried, no strike)
};

}  // namespace knd::vault
