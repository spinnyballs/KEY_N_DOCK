#pragma once
// STM32L431 implementations of the Vault HAL interfaces (register level).
// UNTESTED ON SILICON. Not built for the host tests; the host build only
// compile-checks this directory (target knd_vault_target_compile_check).
//
// Not here yet (bench bring-up, #6): clock tree (80 MHz PLL + HSI48 for the
// RNG), startup/linker script, ADC1 for PA6 AAA_ADC, I2C1 + SSD1306 /
// RV-3028-C7 / ATECC608B drivers, STOP2 entry, RDP/option bytes.
#include <cstddef>
#include <cstdint>

#include "knd/vault/hal.hpp"

namespace knd::stm32 {

class Gpio final : public hal::IGpio {
 public:
  static void enable_clocks() noexcept;  // GPIOA/B/C/H
  void configure(hal::PinId pin, hal::PinMode mode, std::uint8_t alt_fn = 0) noexcept override;
  void write(hal::PinId pin, bool level) noexcept override;
  bool read(hal::PinId pin) noexcept override;
};

class Flash final : public hal::IFlash {
 public:
  void read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept override;
  bool erase_page(std::uint32_t page_index) noexcept override;
  bool program_dword(std::uint32_t addr, std::uint64_t value) noexcept override;
  // Refuses to touch the firmware region (pages 0..59).
  static constexpr std::uint32_t kFirstWritablePage = 60U;
};

class Trng final : public hal::ITrng {
 public:
  // Requires a 48 MHz CLK48 (HSI48) — enable_clock() turns it on.
  static bool enable_clock() noexcept;
  bool fill(std::uint8_t* out, std::size_t len) noexcept override;

 private:
  bool next(std::uint32_t& v) noexcept;
  std::uint32_t last_ = 0;
  bool have_last_ = false;
};

class SysTickClock final : public hal::IClock {
 public:
  static void start(std::uint32_t core_hz) noexcept;  // 1 kHz tick
  std::uint32_t now_ms() noexcept override;
  void delay_ms(std::uint32_t ms) noexcept override;
};

class UsartTx final : public hal::IUartTx {
 public:
  // usart_base = kUsart1Base (Comms link) or kUsart2Base (IR, txinv = true).
  UsartTx(std::uint32_t usart_base, std::uint32_t pclk_hz, std::uint32_t baud, bool txinv) noexcept;
  void write(const std::uint8_t* data, std::size_t len) noexcept override;
  void flush() noexcept override;

 private:
  std::uint32_t base_;
};

}  // namespace knd::stm32
