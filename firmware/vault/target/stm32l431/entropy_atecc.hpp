#pragma once
// The ATECC608B (U12) and the STM32's unique ID as inputs for the Key's
// random numbers (knd/vault/entropy.hpp).
// UNTESTED ON SILICON (bring-up V7a). The adapter is host-tested on a
// simulated I2C bus in tests/test_entropy.cpp.
#include <cstdint>

#include "knd/drivers/atecc608.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/entropy.hpp"

namespace knd::stm32 {

// One Random command per block. The chip always goes back to sleep, also
// after an error, because it draws current while awake and AteccBinder starts
// with a wake pulse of its own. Until its config zone is locked it answers
// with a fixed pattern; MixedTrng recognises that, not this class.
class AteccEntropy final : public vault::IEntropySource {
 public:
  explicit AteccEntropy(drv::Atecc608& se) noexcept : se_(se) {}
  bool read32(std::uint8_t out[32]) noexcept override {
    bool ok = se_.wake();
    ok = ok && se_.random(out);
    (void)se_.sleep();
    if (!ok) crypto::wipe(out, 32U);
    return ok;
  }

 private:
  drv::Atecc608& se_;
};

// 96-bit unique device ID (RM0394, UID register at 0x1FFF7590). Not a secret.
struct ChipUid {
  std::uint8_t b[vault::MixedTrng::kUidBytes];
};
inline ChipUid read_chip_uid() noexcept {
  ChipUid uid;
  const auto* p = reinterpret_cast<const volatile std::uint8_t*>(static_cast<std::uintptr_t>(0x1FFF7590U));
  for (std::uint8_t& v : uid.b) v = *p++;
  return uid;
}

}  // namespace knd::stm32
