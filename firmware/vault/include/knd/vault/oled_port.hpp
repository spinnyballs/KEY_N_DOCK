#pragma once
// Key OLED power gate and bus selector (modular carrier #17, v2 fix list of
// 2026-12-18). Hardware-independent; host-tested in tests/test_key_oled.cpp.
//
// Power: Q_OLED switches the module's supply KOLED_VCC from PB0 (LOW = on).
// Bus:   the JP_OI2C shunts put the module either on the shared I2C1 bus
//        (PB6/PB7, with the RTC and the ATECC608B; the default position) or
//        on its own bus I2C2 (PB13/PB14, pull-ups to KOLED_VCC).
// The firmware cannot read the shunts, so power_on() looks for the module:
// first on the shared bus, then on its own bus. Nothing has to be rebuilt or
// typed when the shunts are moved; the next power_on() finds it.
//
// OledPort is itself the I2C bus the display driver talks to (drv::Ssd1306
// takes it as its bus). It passes each transfer on to the bus the module
// answered on, and fails every transfer while the module is off or was not
// found, so nothing is ever clocked into a bus that is parked.
//
// Rules it keeps (each one is a check in the host test):
//   - no transfer to the module before KOLED_VCC has been up for
//     board::kOledPowerUpMs;
//   - I2C2 runs only while PB13/PB14 are attached and the rail is up, and is
//     stopped before the pins go back to Analog;
//   - PB13/PB14 are Analog before PB0 goes HIGH;
//   - I2C1 is restarted after the rail comes back: a module on the shared bus
//     can pull SDA/SCL down while it has no supply. For the same reason the
//     caller must not use I2C1 between power_off() and the next power_on()
//     (main() powers the OLED again right after STOP2, before it reads the
//     RTC).
//
// UNTESTED ON SILICON (#6 V12, O3).
#include <cstddef>
#include <cstdint>

#include "knd/drivers/bus.hpp"
#include "knd/vault/hal.hpp"

namespace knd::vault {

class OledPort final : public drv::II2c {
 public:
  enum class Bus : std::uint8_t {
    kNone,    // off, or no module answered
    kShared,  // I2C1, PB6/PB7
    kOwn,     // I2C2, PB13/PB14
  };
  struct Deps {
    hal::IGpio& gpio;
    hal::IClock& clock;
    hal::II2cPort& shared;  // I2C1: already running, never stopped here
    hal::II2cPort& own;     // I2C2: started and stopped here
  };
  explicit OledPort(const Deps& deps) noexcept : d_(deps) {}

  // Switches the supply on (waits board::kOledPowerUpMs if it was off) and
  // looks for the module. Returns false when nothing answers at 0x3C on
  // either bus; the supply then stays on, and calling again looks again
  // without the power-up wait, at most every board::kOledRetryMs (a module
  // plugged in later). A module that no longer answers where it was found
  // (shunts moved while the Key runs) is looked for again at once.
  [[nodiscard]] bool power_on() noexcept;
  // Stops I2C2 if it was in use, parks PB13/PB14, then PB0 HIGH. Call before
  // STOP2. The module forgets everything: run the display init after the
  // next power_on().
  void power_off() noexcept;

  bool powered() const noexcept { return powered_; }
  Bus bus() const noexcept { return bus_; }

  // drv::II2c, passed on to the selected bus (false when there is none).
  [[nodiscard]] bool write(std::uint8_t addr, const std::uint8_t* data, std::size_t len) noexcept override;
  [[nodiscard]] bool read(std::uint8_t addr, std::uint8_t* out, std::size_t len) noexcept override;
  [[nodiscard]] bool write_read(std::uint8_t addr, const std::uint8_t* wdata, std::size_t wlen,
                                std::uint8_t* out, std::size_t rlen) noexcept override;
  void delay_us(std::uint32_t us) noexcept override;

 private:
  hal::II2cPort* selected() noexcept;
  void stop_own_bus() noexcept;
  void release_bus() noexcept;
  Deps d_;
  Bus bus_ = Bus::kNone;
  bool powered_ = false;
  bool searched_ = false;  // a search has run since the supply came on
  std::uint32_t last_search_ms_ = 0;
};

}  // namespace knd::vault
