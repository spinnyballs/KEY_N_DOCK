#pragma once
// The ATECC608B (U12) and the STM32's unique ID as inputs for the Key's
// random numbers (knd/vault/entropy.hpp).
// UNTESTED ON SILICON (bring-up V7a). The adapter is host-tested on a
// simulated I2C bus in tests/test_entropy.cpp.
#include <cstddef>
#include <cstdint>

#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/bus.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/entropy.hpp"
#include "knd/vault/hal.hpp"

namespace knd::stm32 {

// The I2C bus with a time limit on what goes on between two calls of start().
// A chip that is missing or busy refuses its address at once, but when
// something holds the bus LOW, stm32::I2c gives up on each transfer only after
// about 6 ms (20,000 looks at a register, twice), and the ATECC608B driver asks
// for an answer up to 61 times: nearly half a second for one block of a Key
// that would work without it.
class TimedI2c final : public drv::II2c {
 public:
  static constexpr std::uint32_t kMaxMs = 100U;  // Random takes up to 23 ms, the driver waits up to 60

  TimedI2c(drv::II2c& bus, hal::IClock& clock) noexcept : bus_(bus), clock_(clock) {}
  void start() noexcept { t0_ = clock_.now_ms(); }

  bool write(std::uint8_t addr, const std::uint8_t* data, std::size_t len) noexcept override {
    return !late() && bus_.write(addr, data, len);
  }
  bool read(std::uint8_t addr, std::uint8_t* out, std::size_t len) noexcept override {
    return !late() && bus_.read(addr, out, len);
  }
  bool write_read(std::uint8_t addr, const std::uint8_t* wdata, std::size_t wlen, std::uint8_t* out,
                  std::size_t rlen) noexcept override {
    return !late() && bus_.write_read(addr, wdata, wlen, out, rlen);
  }
  void delay_us(std::uint32_t us) noexcept override {
    if (!late()) bus_.delay_us(us);
  }

 private:
  bool late() noexcept { return clock_.now_ms() - t0_ >= kMaxMs; }
  drv::II2c& bus_;
  hal::IClock& clock_;
  std::uint32_t t0_ = 0;
};

// One Random command per block. The chip always goes back to sleep, also
// after an error, because it draws current while awake and AteccBinder starts
// with a wake pulse of its own. Until its config zone is locked it answers
// with a fixed pattern; MixedTrng recognises that, not this class.
// On a dead bus this takes about a tenth of a second: the time limit, one
// transfer that began just before it, and the try to send the chip to sleep.
class AteccEntropy final : public vault::IEntropySource {
 public:
  AteccEntropy(drv::II2c& bus, hal::IClock& clock) noexcept : bus_(bus, clock), se_(bus_) {}
  bool read32(std::uint8_t out[32]) noexcept override {
    bus_.start();
    bool ok = se_.wake();
    ok = ok && se_.random(out);
    bus_.start();  // sleep gets its turn even when the time is up
    (void)se_.sleep();
    if (!ok) crypto::wipe(out, 32U);
    return ok;
  }

 private:
  TimedI2c bus_;
  drv::Atecc608 se_;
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
