#pragma once
// Bus interfaces shared by the chip drivers in knd/drivers/. The STM32L431
// Vault (I2C1) and the RP2040 Dock (I2C0) each implement II2c; the host tests
// implement it with simulated chips (shared/tests/test_drivers.cpp).

#include <cstddef>
#include <cstdint>

namespace knd::drv {

class II2c {
 public:
  // Writes `len` bytes to 7-bit address `addr`, then STOP. Returns false on
  // NACK or bus error. len == 0 is allowed (address-only probe) where the
  // hardware supports it; the RP2040 does not, so probe() uses a 1-byte read.
  [[nodiscard]] virtual bool write(std::uint8_t addr, const std::uint8_t* data,
                                   std::size_t len) noexcept = 0;
  // Reads `len` (>= 1) bytes from `addr`, then STOP.
  [[nodiscard]] virtual bool read(std::uint8_t addr, std::uint8_t* out, std::size_t len) noexcept = 0;
  // Write `wlen` bytes, repeated START, read `rlen` bytes, STOP (register read).
  [[nodiscard]] virtual bool write_read(std::uint8_t addr, const std::uint8_t* wdata, std::size_t wlen,
                                        std::uint8_t* out, std::size_t rlen) noexcept = 0;
  virtual void delay_us(std::uint32_t us) noexcept = 0;

  // Helpers for chips with an 8-bit register pointer (RV-3028, SSD1306).
  [[nodiscard]] bool write_reg(std::uint8_t addr, std::uint8_t reg, const std::uint8_t* data,
                               std::size_t len) noexcept;
  [[nodiscard]] bool write_reg8(std::uint8_t addr, std::uint8_t reg, std::uint8_t value) noexcept {
    return write_reg(addr, reg, &value, 1U);
  }
  [[nodiscard]] bool read_reg(std::uint8_t addr, std::uint8_t reg, std::uint8_t* out,
                              std::size_t len) noexcept {
    return write_read(addr, &reg, 1U, out, len);
  }
  [[nodiscard]] bool probe(std::uint8_t addr) noexcept {
    std::uint8_t b = 0;
    return read(addr, &b, 1U);
  }

 protected:
  ~II2c() = default;
};

}  // namespace knd::drv
