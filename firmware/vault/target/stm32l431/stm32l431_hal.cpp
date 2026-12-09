#include "stm32l431_hal.hpp"

#include <cstring>

#include "knd/hw_config.hpp"
#include "regs.hpp"

namespace knd::stm32 {
namespace {
std::uint32_t port_base(hal::Port p) noexcept {
  return kGpioABase + 0x400U * static_cast<std::uint32_t>(p);  // H = 7 -> 0x48001C00
}
volatile std::uint32_t g_ticks = 0;
}  // namespace

// ------------------------------------------------------------------ GPIO
void Gpio::enable_clocks() noexcept {
  reg(kRccAhb2Enr) |= kRccAhb2GpioA | kRccAhb2GpioB | kRccAhb2GpioC | kRccAhb2GpioH;
  const std::uint32_t readback = reg(kRccAhb2Enr);  // read back: clock active before first access
  (void)readback;
}

void Gpio::configure(hal::PinId pin, hal::PinMode mode, std::uint8_t af) noexcept {
  const std::uint32_t base = port_base(pin.port);
  const std::uint32_t n = pin.pin;
  std::uint32_t moder = 0, pupd = 0, otype = 0;
  switch (mode) {
    case hal::PinMode::kAnalog:          moder = 3U; break;
    case hal::PinMode::kInputPullUp:     moder = 0U; pupd = 1U; break;
    case hal::PinMode::kInputNoPull:     moder = 0U; break;
    case hal::PinMode::kOutputPushPull:  moder = 1U; break;
    case hal::PinMode::kOutputOpenDrain: moder = 1U; otype = 1U; break;
    case hal::PinMode::kAltFunction:     moder = 2U; break;
  }
  if (mode == hal::PinMode::kAltFunction) {
    const std::uint32_t afr = base + (n < 8U ? kGpioAfrl : kGpioAfrh);
    const std::uint32_t sh = (n % 8U) * 4U;
    reg(afr) = (reg(afr) & ~(0xFU << sh)) | (static_cast<std::uint32_t>(af & 0xFU) << sh);
  }
  // Output type and pulls first, mode last, so the pin never glitches through
  // a push-pull HIGH on its way to open-drain (PB10).
  reg(base + kGpioOtyper) = (reg(base + kGpioOtyper) & ~(1U << n)) | (otype << n);
  reg(base + kGpioPupdr) = (reg(base + kGpioPupdr) & ~(3U << (2U * n))) | (pupd << (2U * n));
  reg(base + kGpioOspeedr) &= ~(3U << (2U * n));  // low speed: least EMI on the moat
  reg(base + kGpioModer) = (reg(base + kGpioModer) & ~(3U << (2U * n))) | (moder << (2U * n));
}

void Gpio::write(hal::PinId pin, bool level) noexcept {
  reg(port_base(pin.port) + kGpioBsrr) = level ? (1U << pin.pin) : (1U << (pin.pin + 16U));
}

bool Gpio::read(hal::PinId pin) noexcept {
  return ((reg(port_base(pin.port) + kGpioIdr) >> pin.pin) & 1U) != 0U;
}

// ------------------------------------------------------------------ Flash
namespace {
bool flash_wait() noexcept {
  while ((reg(kFlashSr) & kFlashSrBsy) != 0U) {
  }
  const std::uint32_t sr = reg(kFlashSr);
  reg(kFlashSr) = sr & (kFlashSrErrors | kFlashSrEop);  // write-1-to-clear
  return (sr & kFlashSrErrors) == 0U;
}
void flash_unlock() noexcept {
  if ((reg(kFlashCr) & kFlashCrLock) != 0U) {
    reg(kFlashKeyr) = kFlashKey1;
    reg(kFlashKeyr) = kFlashKey2;
  }
}
void flash_lock() noexcept { reg(kFlashCr) |= kFlashCrLock; }
void flush_data_cache() noexcept {
  const std::uint32_t acr = reg(kFlashAcr);
  reg(kFlashAcr) = acr & ~kFlashAcrDcen;
  reg(kFlashAcr) = (acr & ~kFlashAcrDcen) | kFlashAcrDcrst;
  reg(kFlashAcr) = acr & ~kFlashAcrDcrst;
}
}  // namespace

// TODO(#6 bring-up): a power cut during programming can leave a double-word
// with an ECC double error; reading it raises NMI (FLASH_ECCR.ECCD). The NMI
// handler must clear ECCD and let the read continue so the storage layer sees
// a corrupt record (CRC/MAC fail) instead of a hard fault. Not implemented yet.
void Flash::read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept {
  std::memcpy(out, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(addr)), len);
}

bool Flash::erase_page(std::uint32_t page) noexcept {
  if (page < kFirstWritablePage || page >= knd::hw::kFlashTotalBytes / knd::hw::kFlashPageBytes) {
    return false;
  }
  flash_unlock();
  (void)flash_wait();  // clear stale flags
  reg(kFlashCr) = (reg(kFlashCr) & ~kFlashCrPnbMask) | kFlashCrPer | (page << kFlashCrPnbShift);
  reg(kFlashCr) |= kFlashCrStrt;
  const bool ok = flash_wait();
  reg(kFlashCr) &= ~(kFlashCrPer | kFlashCrPnbMask);
  flash_lock();
  flush_data_cache();
  return ok;
}

bool Flash::program_dword(std::uint32_t addr, std::uint64_t value) noexcept {
  const std::uint32_t first = knd::hw::kFlashBaseAddr + kFirstWritablePage * knd::hw::kFlashPageBytes;
  if ((addr & 7U) != 0U || addr < first ||
      addr + 8U > knd::hw::kFlashBaseAddr + knd::hw::kFlashTotalBytes) {
    return false;
  }
  flash_unlock();
  (void)flash_wait();
  reg(kFlashCr) |= kFlashCrPg;
  reg(addr) = static_cast<std::uint32_t>(value);        // first word
  reg(addr + 4U) = static_cast<std::uint32_t>(value >> 32);  // second word starts the write
  const bool ok = flash_wait();
  reg(kFlashCr) &= ~kFlashCrPg;
  flash_lock();
  flush_data_cache();
  return ok;
}

// ------------------------------------------------------------------ RNG
bool Trng::enable_clock() noexcept {
  reg(kRccCrrcr) |= 1U;  // HSI48ON
  for (std::uint32_t i = 0; i < 1000000U; ++i) {
    if ((reg(kRccCrrcr) & 2U) != 0U) break;  // HSI48RDY
  }
  if ((reg(kRccCrrcr) & 2U) == 0U) return false;
  reg(kRccCcipr) &= ~(3U << 26);  // CLK48SEL = 00: HSI48
  reg(kRccAhb2Enr) |= kRccAhb2Rng;
  const std::uint32_t readback = reg(kRccAhb2Enr);
  (void)readback;
  reg(kRngCr) |= kRngCrEn;
  return true;
}

bool Trng::next(std::uint32_t& v) noexcept {
  for (std::uint32_t spin = 0; spin < 100000U; ++spin) {
    const std::uint32_t sr = reg(kRngSr);
    if ((sr & (kRngSrSecs | kRngSrCecs | kRngSrSeis | kRngSrCeis)) != 0U) {
      // Seed or clock error: per RM0394 §24.3.7 clear SEIS, discard, restart.
      // Fail closed; the caller decides whether to retry.
      reg(kRngSr) = 0U;
      reg(kRngCr) &= ~kRngCrEn;
      reg(kRngCr) |= kRngCrEn;
      return false;
    }
    if ((sr & kRngSrDrdy) != 0U) {
      v = reg(kRngDr);
      // Continuous test (FIPS 140-2 style): two equal consecutive words = fault.
      if (have_last_ && v == last_) return false;
      last_ = v;
      have_last_ = true;
      return v != 0U;  // DR reads 0 after an undetected seed error
    }
  }
  return false;
}

bool Trng::fill(std::uint8_t* out, std::size_t len) noexcept {
  while (len > 0) {
    std::uint32_t v;
    if (!next(v)) return false;
    const std::size_t n = len < 4U ? len : 4U;
    std::memcpy(out, &v, n);
    out += n;
    len -= n;
  }
  return true;
}

// ------------------------------------------------------------------ SysTick
void SysTickClock::start(std::uint32_t core_hz) noexcept {
  reg(kSysTickRvr) = core_hz / 1000U - 1U;
  reg(kSysTickCvr) = 0U;
  reg(kSysTickCsr) = 7U;  // CLKSOURCE = core, TICKINT, ENABLE
}
std::uint32_t SysTickClock::now_ms() noexcept { return g_ticks; }
void SysTickClock::delay_ms(std::uint32_t ms) noexcept {
  const std::uint32_t start = g_ticks;
  while (g_ticks - start < ms) {
  }
}

// ------------------------------------------------------------------ USART TX
UsartTx::UsartTx(std::uint32_t base, std::uint32_t pclk_hz, std::uint32_t baud, bool txinv) noexcept
    : base_(base) {
  if (base == kUsart1Base) reg(kRccApb2Enr) |= kRccApb2Usart1;
  if (base == kUsart2Base) reg(kRccApb1Enr1) |= kRccApb1Usart2;
  reg(base_ + kUsartCr1) = 0U;
  reg(base_ + kUsartBrr) = (pclk_hz + baud / 2U) / baud;  // oversampling by 16
  reg(base_ + kUsartCr2) = txinv ? kUsartCr2Txinv : 0U;  // 1 stop bit
  reg(base_ + kUsartCr1) = kUsartCr1Te | kUsartCr1Ue;    // TX only: there is no RX wire
}

void UsartTx::write(const std::uint8_t* data, std::size_t len) noexcept {
  for (std::size_t i = 0; i < len; ++i) {
    while ((reg(base_ + kUsartIsr) & kUsartIsrTxe) == 0U) {
    }
    reg(base_ + kUsartTdr) = data[i];
  }
}

void UsartTx::flush() noexcept {
  while ((reg(base_ + kUsartIsr) & kUsartIsrTc) == 0U) {
  }
}

}  // namespace knd::stm32

extern "C" void SysTick_Handler() { knd::stm32::g_ticks = knd::stm32::g_ticks + 1U; }
