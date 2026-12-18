#include "knd/vault/oled_port.hpp"

#include "knd/hw_config.hpp"
#include "knd/vault/board_rev_a.hpp"

namespace knd::vault {

bool OledPort::power_on() noexcept {
  if (!powered_) {
    board::oled_power_on(d_.gpio);
    d_.clock.delay_ms(board::kOledPowerUpMs);
    // A module on the shared bus may have held SDA/SCL down while it had no
    // supply; start I2C1 again so its first transfer does not meet a stale
    // BUSY flag.
    d_.shared.init();
    powered_ = true;
    searched_ = false;
  }
  // Still where it was found? If not (shunts moved, module pulled), let go of
  // that bus and look again.
  if (hal::II2cPort* p = selected(); p != nullptr) {
    if (p->probe(hw::kI2cAddrOled)) return true;
    release_bus();
  } else if (searched_ && d_.clock.now_ms() - last_search_ms_ < board::kOledRetryMs) {
    return false;  // nothing there a moment ago: don't churn the buses at loop speed
  }
  searched_ = true;
  last_search_ms_ = d_.clock.now_ms();

  if (d_.shared.probe(hw::kI2cAddrOled)) {
    bus_ = Bus::kShared;
    return true;
  }
  // Not on the shared bus: try its own. The rail is up, so the I2C2 pull-ups are too.
  board::oled_bus_attach(d_.gpio);
  d_.own.init();
  if (d_.own.probe(hw::kI2cAddrOled)) {
    bus_ = Bus::kOwn;
    return true;
  }
  stop_own_bus();
  return false;
}

void OledPort::stop_own_bus() noexcept {
  d_.own.deinit();  // I2C2 off before its pins are parked
  board::oled_bus_park(d_.gpio);
}

void OledPort::release_bus() noexcept {
  if (bus_ == Bus::kOwn) stop_own_bus();
  bus_ = Bus::kNone;
}

void OledPort::power_off() noexcept {
  release_bus();
  powered_ = false;
  board::oled_power_off(d_.gpio);  // PB13/PB14 Analog (again), then PB0 HIGH
}

hal::II2cPort* OledPort::selected() noexcept {
  if (bus_ == Bus::kShared) return &d_.shared;
  if (bus_ == Bus::kOwn) return &d_.own;
  return nullptr;
}

bool OledPort::write(std::uint8_t addr, const std::uint8_t* data, std::size_t len) noexcept {
  hal::II2cPort* p = selected();
  return p != nullptr && p->write(addr, data, len);
}

bool OledPort::read(std::uint8_t addr, std::uint8_t* out, std::size_t len) noexcept {
  hal::II2cPort* p = selected();
  return p != nullptr && p->read(addr, out, len);
}

bool OledPort::write_read(std::uint8_t addr, const std::uint8_t* wdata, std::size_t wlen, std::uint8_t* out,
                          std::size_t rlen) noexcept {
  hal::II2cPort* p = selected();
  return p != nullptr && p->write_read(addr, wdata, wlen, out, rlen);
}

void OledPort::delay_us(std::uint32_t us) noexcept { d_.shared.delay_us(us); }

}  // namespace knd::vault
