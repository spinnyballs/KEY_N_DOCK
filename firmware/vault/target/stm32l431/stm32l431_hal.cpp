#include "stm32l431_hal.hpp"

#include <cstring>
#include <initializer_list>

#include "knd/hw_config.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "regs.hpp"

namespace knd::stm32 {
namespace {
std::uint32_t port_base(hal::Port p) noexcept {
  return kGpioABase + 0x400U * static_cast<std::uint32_t>(p);  // H = 7 -> 0x48001C00
}
volatile std::uint32_t g_ticks = 0;
std::uint32_t g_core_hz = 4000000U;  // MSI 4 MHz after reset

// DWT cycle counter (Cortex-M4) for microsecond delays.
constexpr std::uint32_t kDemcr = 0xE000EDFCU;
constexpr std::uint32_t kDwtCtrl = 0xE0001000U;
constexpr std::uint32_t kDwtCyccnt = 0xE0001004U;

template <typename Pred>
bool spin_until(Pred p, std::uint32_t max_loops = 2000000U) noexcept {
  for (std::uint32_t i = 0; i < max_loops; ++i) {
    if (p()) return true;
  }
  return false;
}
}  // namespace

// ------------------------------------------------------------------ clocks
namespace {
bool pll_on_and_switch() noexcept {
  reg(kRccCr) &= ~kRccCrPllon;
  if (!spin_until([] { return (reg(kRccCr) & kRccCrPllrdy) == 0U; })) return false;
  // PLLSRC = HSI16 (10), PLLM = /1 (000), PLLN = 10, PLLREN = 1, PLLR = /2 (00): 80 MHz.
  reg(kRccPllcfgr) = 2U | (0U << 4) | (10U << 8) | (1U << 24) | (0U << 25);
  reg(kRccCr) |= kRccCrPllon;
  if (!spin_until([] { return (reg(kRccCr) & kRccCrPllrdy) != 0U; })) return false;
  // SYSCLK = PLL, AHB/APB1/APB2 /1, wake from STOP on HSI16.
  reg(kRccCfgr) = (reg(kRccCfgr) & ~(kRccCfgrSwMask | 0xFFF0U)) | 3U | kRccCfgrStopwuck;
  return spin_until([] { return ((reg(kRccCfgr) >> kRccCfgrSwsShift) & 3U) == 3U; });
}
}  // namespace

void clock_init_80mhz() noexcept {
  reg(kScbCpacr) |= (0xFU << 20);  // FPU CP10/CP11 full access
  reg(kRccApb1Enr1) |= kRccApb1Pwr;
  readback(kRccApb1Enr1);
  // Voltage range 1 is the reset default (PWR_CR1.VOS = 01); wait until stable.
  (void)spin_until([] { return (reg(kPwrSr2) & (1U << 10)) == 0U; });
  // 4 wait states for 80 MHz in range 1 (RM0394 Table 9), caches + prefetch on.
  reg(kFlashAcr) = (reg(kFlashAcr) & ~kFlashAcrLatencyMask) | 4U | kFlashAcrPrften | kFlashAcrIcen |
                   kFlashAcrDcen;
  (void)spin_until([] { return (reg(kFlashAcr) & kFlashAcrLatencyMask) == 4U; });
  reg(kRccCr) |= kRccCrHsion;
  (void)spin_until([] { return (reg(kRccCr) & kRccCrHsirdy) != 0U; });
  if (pll_on_and_switch()) g_core_hz = kCoreHz;
  // Cycle counter for delay_us().
  reg(kDemcr) |= 1U << 24;  // TRCENA
  reg(kDwtCyccnt) = 0U;
  reg(kDwtCtrl) |= 1U;
}

void clock_restore_after_stop() noexcept {
  // Not stopped at all (a wake event was already pending at the WFI)? Then the
  // PLL still drives the core and must be left alone: it can't be restarted
  // while in use.
  if (((reg(kRccCfgr) >> kRccCfgrSwsShift) & 3U) == 3U) return;
  // STOPWUCK = 1: we woke on HSI16 with the PLL off.
  reg(kRccCr) |= kRccCrHsion;
  (void)spin_until([] { return (reg(kRccCr) & kRccCrHsirdy) != 0U; });
  g_core_hz = pll_on_and_switch() ? kCoreHz : 16000000U;
}

bool lse_bypass_start() noexcept {
  reg(kPwrCr1) |= kPwrCr1Dbp;  // backup-domain write access
  reg(kRccBdcr) |= kRccBdcrLsebyp;
  reg(kRccBdcr) |= kRccBdcrLseon;
  const bool ok = spin_until([] { return (reg(kRccBdcr) & kRccBdcrLserdy) != 0U; }, 8000000U);
  reg(kPwrCr1) &= ~kPwrCr1Dbp;
  return ok;
}

void lse_bypass_stop() noexcept {
  reg(kPwrCr1) |= kPwrCr1Dbp;
  reg(kRccBdcr) &= ~kRccBdcrLseon;
  (void)spin_until([] { return (reg(kRccBdcr) & kRccBdcrLserdy) == 0U; });
  reg(kRccBdcr) &= ~kRccBdcrLsebyp;  // only writable while LSE is off
  reg(kPwrCr1) &= ~kPwrCr1Dbp;
}

std::uint32_t dev_id() noexcept { return reg(kDbgmcuIdcode) & 0xFFFU; }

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
    case hal::PinMode::kAltFunctionOpenDrain: moder = 2U; otype = 1U; break;
  }
  if (mode == hal::PinMode::kAltFunction || mode == hal::PinMode::kAltFunctionOpenDrain) {
    const std::uint32_t afr = base + (n < 8U ? kGpioAfrl : kGpioAfrh);
    const std::uint32_t sh = (n % 8U) * 4U;
    reg(afr) = (reg(afr) & ~(0xFU << sh)) | (static_cast<std::uint32_t>(af & 0xFU) << sh);
  }
  // Output type and pulls first, mode last, so the pin never glitches through
  // a push-pull HIGH on its way to open-drain (PB10, the I2C2 pins).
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
volatile bool g_ecc_hit = false;
volatile std::uint32_t g_ecc_count = 0;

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

void Flash::read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept {
  g_ecc_hit = false;
  const auto* src = reinterpret_cast<const volatile std::uint8_t*>(static_cast<std::uintptr_t>(addr));
  for (std::size_t i = 0; i < len; ++i) out[i] = src[i];
  if (g_ecc_hit) {
    // A torn double-word (ECC double error). All zeros fails every record
    // check and is never mistaken for erased flash.
    std::memset(out, 0, len);
    g_ecc_hit = false;
  }
}

std::uint32_t Flash::ecc_errors() noexcept { return g_ecc_count; }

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

void Trng::disable_clock() noexcept {
  reg(kRngCr) &= ~kRngCrEn;
  reg(kRccAhb2Enr) &= ~kRccAhb2Rng;
  reg(kRccCrrcr) &= ~1U;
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
void SysTickClock::stop() noexcept { reg(kSysTickCsr) = 0U; }
std::uint32_t SysTickClock::now_ms() noexcept { return g_ticks; }
void SysTickClock::delay_ms(std::uint32_t ms) noexcept {
  const std::uint32_t start = g_ticks;
  while (g_ticks - start < ms) {
  }
}
void SysTickClock::delay_us(std::uint32_t us) noexcept {
  const std::uint32_t cycles = us * (g_core_hz / 1000000U);
  const std::uint32_t start = reg(kDwtCyccnt);
  while (reg(kDwtCyccnt) - start < cycles) {
  }
}
void SysTickClock::advance(std::uint32_t ms) noexcept { g_ticks = g_ticks + ms; }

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

// ------------------------------------------------------------------ I2C1 / I2C2
namespace {
constexpr std::uint32_t kGpioB = kGpioABase + 0x400U;  // both buses have their pins on port B
}  // namespace

void I2c::set_timing(std::uint32_t t) noexcept {
  reg(base_ + kI2cCr1) &= ~kI2cCr1Pe;
  reg(base_ + kI2cTimingr) = t;
  reg(base_ + kI2cCr1) |= kI2cCr1Pe;
}

void I2c::init() noexcept {
  const bool one = which_ == Instance::kI2c1;
  reg(kRccApb1Enr1) |= one ? kRccApb1I2c1 : kRccApb1I2c2;
  readback(kRccApb1Enr1);
  // The pins are already in AF4 (board::apply_safe_pin_state() for PB6/PB7,
  // board::oled_bus_attach() for PB13/PB14). I2C needs them open-drain; the
  // 4.7k pull-ups are on the board.
  reg(kGpioB + kGpioOtyper) |= (1U << pin_scl_) | (1U << pin_sda_);
  reg(kRccCcipr) &= ~(3U << (one ? 12U : 14U));  // I2CxSEL = PCLK1 (80 MHz)
  reg(base_ + kI2cCr1) = 0U;  // PE = 0 resets the state machine and the BUSY flag
  reg(base_ + kI2cTimingr) = kI2cTiming400k;
  reg(base_ + kI2cCr1) = kI2cCr1Pe;
}

void I2c::deinit() noexcept {
  reg(base_ + kI2cCr1) = 0U;
  reg(kRccApb1Enr1) &= ~(which_ == Instance::kI2c1 ? kRccApb1I2c1 : kRccApb1I2c2);
}

void I2c::recover() noexcept {
  reg(base_ + kI2cCr1) = 0U;
  // SCL as open-drain GPIO, clock 9 pulses so a stuck slave lets go of SDA.
  const std::uint32_t moder = reg(kGpioB + kGpioModer);
  reg(kGpioB + kGpioBsrr) = 1U << pin_scl_;
  reg(kGpioB + kGpioModer) = (moder & ~(3U << (2U * pin_scl_))) | (1U << (2U * pin_scl_));
  for (int i = 0; i < 9; ++i) {
    reg(kGpioB + kGpioBsrr) = 1U << (pin_scl_ + 16U);
    SysTickClock::delay_us(5U);
    reg(kGpioB + kGpioBsrr) = 1U << pin_scl_;
    SysTickClock::delay_us(5U);
  }
  reg(kGpioB + kGpioModer) = moder;  // back to AF4
  init();
}

// How often to look for the next event of a transfer, which is one byte away:
// 90 us at 100 kHz. About 3 ms at 80 MHz (10 to 20 cycles a turn). Nothing on
// these buses holds SCL low for longer; only a dead bus gets here.
constexpr std::uint32_t kI2cSpins = 20000U;

bool I2c::wait(std::uint32_t flag) noexcept {
  for (std::uint32_t i = 0; i < kI2cSpins; ++i) {
    const std::uint32_t isr = reg(base_ + kI2cIsr);
    if ((isr & (kI2cIsrNackf | kI2cIsrBerr | kI2cIsrArlo)) != 0U) return false;
    if ((isr & flag) != 0U) return true;
  }
  return false;
}

bool I2c::finish() noexcept {
  // AUTOEND sends STOP after the last byte, and also after a NACK.
  bool stopped = false;
  for (std::uint32_t i = 0; i < kI2cSpins && !stopped; ++i) {
    stopped = (reg(base_ + kI2cIsr) & kI2cIsrStopf) != 0U;
  }
  const bool ok = stopped && (reg(base_ + kI2cIsr) & (kI2cIsrNackf | kI2cIsrBerr | kI2cIsrArlo)) == 0U;
  reg(base_ + kI2cIcr) = kI2cIcrAll;
  if (!stopped) recover();
  return ok;
}

bool I2c::start(std::uint8_t addr, std::size_t n, bool rd, bool autoend) noexcept {
  if (n > 255U) return false;
  reg(base_ + kI2cIcr) = kI2cIcrAll;
  reg(base_ + kI2cCr2) = (static_cast<std::uint32_t>(addr) << 1) | (rd ? kI2cCr2RdWrn : 0U) |
                         (static_cast<std::uint32_t>(n) << kI2cCr2NbytesShift) |
                         (autoend ? kI2cCr2Autoend : 0U) | kI2cCr2Start;
  return true;
}

bool I2c::write(std::uint8_t addr, const std::uint8_t* data, std::size_t len) noexcept {
  const bool wake_pulse = addr == 0x00U;
  if (wake_pulse) set_timing(kI2cTiming100k);
  bool ok = start(addr, len, false, true);
  for (std::size_t i = 0; ok && i < len; ++i) {
    ok = wait(kI2cIsrTxis);
    if (ok) reg(base_ + kI2cTxdr) = data[i];
  }
  ok = finish() && ok;
  if (wake_pulse) set_timing(kI2cTiming400k);
  return ok;
}

bool I2c::read(std::uint8_t addr, std::uint8_t* out, std::size_t len) noexcept {
  if (len == 0U) return false;
  bool ok = start(addr, len, true, true);
  for (std::size_t i = 0; ok && i < len; ++i) {
    ok = wait(kI2cIsrRxne);
    if (ok) out[i] = static_cast<std::uint8_t>(reg(base_ + kI2cRxdr));
  }
  return finish() && ok;
}

bool I2c::write_read(std::uint8_t addr, const std::uint8_t* w, std::size_t wlen, std::uint8_t* out,
                     std::size_t rlen) noexcept {
  if (wlen == 0U || rlen == 0U) return false;
  bool ok = start(addr, wlen, false, false);
  for (std::size_t i = 0; ok && i < wlen; ++i) {
    ok = wait(kI2cIsrTxis);
    if (ok) reg(base_ + kI2cTxdr) = w[i];
  }
  ok = ok && wait(kI2cIsrTc);
  if (!ok) {
    reg(base_ + kI2cCr2) |= kI2cCr2Stop;
    (void)finish();
    return false;
  }
  ok = start(addr, rlen, true, true);  // repeated START
  for (std::size_t i = 0; ok && i < rlen; ++i) {
    ok = wait(kI2cIsrRxne);
    if (ok) out[i] = static_cast<std::uint8_t>(reg(base_ + kI2cRxdr));
  }
  return finish() && ok;
}

// ------------------------------------------------------------------ ADC1 battery
bool Battery::power_up() noexcept {
  reg(kRccAhb2Enr) |= kRccAhb2Adc;
  readback(kRccAhb2Enr);
  reg(kAdcCcr) = kAdcCcrCkmodeHclkDiv2 | kAdcCcrVrefen;  // 40 MHz synchronous clock
  reg(kAdcCr) = 0U;                                       // leave deep power-down
  reg(kAdcCr) = kAdcCrAdvregen;
  SysTickClock::delay_us(25U);  // tADCVREG_STUP 20 us (+ VREFINT start-up 12 us)
  reg(kAdcCr) = kAdcCrAdvregen | kAdcCrAdcal;  // single-ended calibration
  if (!spin_until([] { return (reg(kAdcCr) & kAdcCrAdcal) == 0U; })) return false;
  SysTickClock::delay_us(2U);
  reg(kAdcIsr) = kAdcIsrAdrdy;
  reg(kAdcCr) = kAdcCrAdvregen | kAdcCrAden;
  if (!spin_until([] { return (reg(kAdcIsr) & kAdcIsrAdrdy) != 0U; })) return false;
  reg(kAdcCfgr) = 0U;  // 12-bit, right aligned, single conversion, software trigger
  // Longest sample time (640.5 cycles = 16 us): VREFINT needs >= 4 us, and
  // the 10k R_ADC source wants a long one too.
  reg(kAdcSmpr1) = 7U << (3U * kAdcChVrefint);
  reg(kAdcSmpr2) = 7U << (3U * (kChannelAaa - 10U));
  return true;
}

void Battery::power_down() noexcept {
  if ((reg(kAdcCr) & kAdcCrAden) != 0U) {
    reg(kAdcCr) = kAdcCrAdvregen | kAdcCrAden | kAdcCrAddis;
    (void)spin_until([] { return (reg(kAdcCr) & kAdcCrAden) == 0U; });
  }
  reg(kAdcCr) = 0U;
  reg(kAdcCr) = kAdcCrDeeppwd;
  reg(kAdcCcr) = 0U;
  reg(kRccAhb2Enr) &= ~kRccAhb2Adc;
}

std::uint16_t Battery::convert(std::uint8_t ch) noexcept {
  reg(kAdcSqr1) = static_cast<std::uint32_t>(ch) << 6;  // L = 0: one conversion, SQ1 = ch
  std::uint32_t sum = 0;
  for (int i = 0; i < 4; ++i) {
    reg(kAdcCr) = kAdcCrAdvregen | kAdcCrAden | kAdcCrAdstart;
    if (!spin_until([] { return (reg(kAdcIsr) & kAdcIsrEoc) != 0U; })) return 0U;
    sum += reg(kAdcDr) & 0xFFFU;  // reading DR clears EOC
  }
  return static_cast<std::uint16_t>(sum / 4U);
}

std::uint16_t Battery::aaa_millivolts() noexcept {
  if (!power_up()) {
    power_down();
    return 0U;  // reads as "too low": flash writes are refused (fail closed)
  }
  const std::uint16_t vref_raw = convert(kAdcChVrefint);
  const std::uint16_t aaa_raw = convert(kChannelAaa);
  power_down();
  const std::uint32_t cal = reg16(kVrefintCalAddr);
  if (vref_raw == 0U || cal == 0U || cal == 0xFFFFU) return 0U;
  const std::uint32_t vdda = kVrefintCalMv * cal / vref_raw;
  vdda_mv_ = static_cast<std::uint16_t>(vdda);
  return static_cast<std::uint16_t>(static_cast<std::uint32_t>(aaa_raw) * vdda / 4095U);
}

// ------------------------------------------------------------------ IR port (USART2)
namespace {
constexpr std::size_t kIrRing = 256U;  // power of two
volatile std::uint8_t g_ir_ring[kIrRing];
volatile std::uint32_t g_ir_head = 0;
volatile std::uint32_t g_ir_tail = 0;
volatile std::uint32_t g_ir_errors = 0;
IrPort* g_ir = nullptr;
constexpr std::uint32_t kU2 = kUsart2Base;
}  // namespace

IrPort::IrPort(hal::IGpio& gpio, std::uint32_t pclk_hz) noexcept : gpio_(gpio) {
  g_ir = this;
  reg(kRccApb1Enr1) |= kRccApb1Usart2;
  readback(kRccApb1Enr1);
  reg(kU2 + kUsartCr1) = 0U;
  reg(kU2 + kUsartBrr) = (pclk_hz + knd::hw::kOpticalIrBaud / 2U) / knd::hw::kOpticalIrBaud;
  reg(kU2 + kUsartCr2) = kUsartCr2Txinv;  // TX idle LOW = IR LED off; RX not inverted
  reg(kU2 + kUsartCr1) = kUsartCr1Te | kUsartCr1Ue;
}

bool IrPort::rx_enable(bool on) noexcept {
  if (on == rx_on_) return true;
  if (on) {
    if (!board::ir_rx_enable(gpio_)) return false;  // not docked: hardware keeps IR_RX_PWR off
    g_ir_head = g_ir_tail = 0;
    reg(kU2 + kUsartIcr) = kUsartIcrAll;
    reg(kU2 + kUsartCr1) |= kUsartCr1Re | kUsartCr1Rxneie;
    nvic_clear_pending(kIrqUsart2);
    nvic_enable(kIrqUsart2);
    rx_on_ = true;
    return true;
  }
  nvic_disable(kIrqUsart2);
  reg(kU2 + kUsartCr1) &= ~(kUsartCr1Re | kUsartCr1Rxneie);
  board::ir_rx_disable(gpio_);  // PA3 to Analog first, then PB10 released
  rx_on_ = false;
  return true;
}

void IrPort::send(const std::uint8_t* data, std::size_t len) noexcept {
  // PA2 is parked as GPIO LOW (LED off). Hand it to USART2 only while sending.
  gpio_.configure(board::kIrTx, hal::PinMode::kAltFunction, board::kAfUsart2);
  for (std::size_t i = 0; i < len; ++i) {
    while ((reg(kU2 + kUsartIsr) & kUsartIsrTxe) == 0U) {
    }
    reg(kU2 + kUsartTdr) = data[i];
  }
  while ((reg(kU2 + kUsartIsr) & kUsartIsrTc) == 0U) {
  }
  gpio_.write(board::kIrTx, false);
  gpio_.configure(board::kIrTx, hal::PinMode::kOutputPushPull);
}

bool IrPort::read_byte(std::uint8_t& b) noexcept {
  if (g_ir_tail == g_ir_head) return false;
  b = g_ir_ring[g_ir_tail % kIrRing];
  g_ir_ring[g_ir_tail % kIrRing] = 0;
  g_ir_tail = g_ir_tail + 1U;
  return true;
}

std::uint32_t IrPort::rx_errors() const noexcept { return g_ir_errors; }

void IrPort::set_baud(std::uint32_t pclk_hz, std::uint32_t baud) noexcept {
  if (baud == 0U) return;
  const std::uint32_t cr1 = reg(kU2 + kUsartCr1);
  reg(kU2 + kUsartCr1) = cr1 & ~kUsartCr1Ue;  // BRR is only writable with UE = 0
  reg(kU2 + kUsartBrr) = (pclk_hz + baud / 2U) / baud;
  reg(kU2 + kUsartCr1) = cr1;
}

void IrPort::on_irq() noexcept {
  const std::uint32_t isr = reg(kU2 + kUsartIsr);
  if ((isr & (kUsartIsrOre | kUsartIsrFe | kUsartIsrNe)) != 0U) {
    g_ir_errors = g_ir_errors + 1U;
    reg(kU2 + kUsartIcr) = kUsartIsrOre | kUsartIsrFe | kUsartIsrNe;
  }
  if ((isr & kUsartIsrRxne) != 0U) {
    const auto b = static_cast<std::uint8_t>(reg(kU2 + kUsartRdr));
    if (g_ir_head - g_ir_tail < kIrRing) {
      g_ir_ring[g_ir_head % kIrRing] = b;
      g_ir_head = g_ir_head + 1U;
    } else {
      g_ir_errors = g_ir_errors + 1U;  // ring full: the frame CRC will fail and be retried
    }
  }
}

// ------------------------------------------------------------------ sleep timer (LPTIM1 on LSI)
namespace {
volatile bool g_timer_done = false;  // set by the interrupt
std::uint16_t g_timer_ticks = 0;

// The whole timer is reset through the RCC, before use and after it. Clearing
// its ENABLE bit instead can leave the wake-up signal stuck (errata ES0318,
// 2.14.1), and with it the Key could not enter STOP2 any more.
void lptim1_reset() noexcept {
  reg(kRccApb1Rstr1) |= kRccApb1Lptim1;
  reg(kRccApb1Rstr1) &= ~kRccApb1Lptim1;
  readback(kRccApb1Rstr1);
}
}  // namespace

bool SleepTimer::start(std::uint32_t ms) noexcept {
  reg(kRccCsr) |= kRccCsrLsion;
  const bool lsi = spin_until([] { return (reg(kRccCsr) & kRccCsrLsirdy) != 0U; });
  reg(kRccCcipr) = (reg(kRccCcipr) & ~kRccCciprLptim1Mask) | kRccCciprLptim1Lsi;
  reg(kRccApb1Enr1) |= kRccApb1Lptim1;
  readback(kRccApb1Enr1);
  lptim1_reset();
  g_timer_done = false;
  g_timer_ticks = sleep_timer_ticks(ms);
  reg(kLptim1Ier) = kLptimArrm;  // IER and CFGR before ENABLE, ARR after it
  reg(kLptim1Cfgr) = kLptimCfgrPresc128;
  reg(kLptim1Cr) = kLptimCrEnable;
  reg(kLptim1Arr) = g_timer_ticks;
  bool ok = lsi && spin_until([] { return (reg(kLptim1Isr) & kLptimArrok) != 0U; });
  if (ok) {
    reg(kLptim1Cr) = kLptimCrEnable | kLptimCrSngstrt;
    // Seen to count (a few ms), or the session must not go to sleep on it.
    ok = spin_until([] { return reg(kLptim1Cnt) != 0U || (reg(kLptim1Isr) & kLptimArrm) != 0U; });
  }
  if (!ok) (void)stop();
  return ok;
}

std::uint32_t SleepTimer::stop() noexcept {
  std::uint32_t ticks = g_timer_ticks;
  if (!g_timer_done && (reg(kLptim1Isr) & kLptimArrm) == 0U) {
    // Something else ended the sleep: how far it got. The counter runs on the
    // LSI, so a value only counts when two reads in a row agree (RM0394).
    ticks = 0U;
    std::uint32_t last = reg(kLptim1Cnt);
    for (int i = 0; i < 8; ++i) {
      const std::uint32_t c = reg(kLptim1Cnt);
      if (c == last) {
        ticks = c & 0xFFFFU;
        break;
      }
      last = c;
    }
  }
  lptim1_reset();
  reg(kRccApb1Enr1) &= ~kRccApb1Lptim1;
  reg(kRccCsr) &= ~kRccCsrLsion;  // nothing else in this firmware uses the LSI
  nvic_clear_pending(kIrqLptim1);
  g_timer_done = false;
  return sleep_timer_least_ms(static_cast<std::uint16_t>(ticks));
}

// ------------------------------------------------------------------ STOP2
namespace {
volatile WakeSource g_wake = WakeSource::kNone;
void note_wake(WakeSource w) noexcept { g_wake = stronger_wake(g_wake, w); }  // interrupt handlers only

// Interrupts held back (PRIMASK). A pending one still ends a WFI at once.
void irq_hold() noexcept {
#if defined(__arm__)
  __asm volatile("cpsid i" ::: "memory");
#endif
}
void irq_release() noexcept {
#if defined(__arm__)
  __asm volatile("cpsie i\n isb" ::: "memory");  // the handlers of pending ones have run after this
#endif
}

// The lines come from the board header (host-tested there); the EXTICR
// fields, interrupts and handlers below are written out for exactly these.
constexpr std::uint32_t kWakeLines = board::kStop2WakeFalling | board::kStop2WakeRising;
static_assert(kWakeLines == ((1U << 0) | (1U << 1) | (1U << 4) | (1U << 5) | (1U << 7)),
              "wake lines changed: update EXTICR, NVIC and the EXTI handlers");
// The clock alarm line, only while it is switched on (PC13, EXTI13).
constexpr std::uint32_t kAlarmLine = board::exti_line(board::kRtcIntN);
static_assert(board::kRtcIntN == (hal::PinId{hal::Port::C, 13}) && (kAlarmLine & kWakeLines) == 0U,
              "clock INT pin changed: update EXTICR4, the IRQ and EXTI15_10_IRQHandler");
}  // namespace

WakeSource enter_stop2(bool docked, bool rtc_alarm_wake) noexcept {
  Gpio gpio;
  // The OLED never stays powered through STOP2: with PB0 LOW, R_OLED_PU alone
  // draws ~33 uA. Callers have normally done this already (and stopped I2C2
  // first); doing the pin part here too means no image can forget it.
  board::oled_power_off(gpio);

  // From here to the wake no handler may run. One that ran between arming the
  // lines and the WFI would use up its event, and the core would then sleep
  // through it: with the sleep timer that means asleep with the vault open.
  // Held back, the event stays pending and the WFI returns at once.
  irq_hold();
  g_wake = WakeSource::kNone;
  const std::uint32_t alarm = rtc_alarm_wake ? kAlarmLine : 0U;
  reg(kRccApb2Enr) |= kRccApb2Syscfg;
  readback(kRccApb2Enr);
  reg(kSyscfgExticr1) &= ~0x00FFU;   // EXTI0, EXTI1 = port A
  reg(kSyscfgExticr2) &= ~0xF0FFU;   // EXTI4, EXTI5, EXTI7 = port A
  if (rtc_alarm_wake) {
    gpio.configure(board::kRtcIntN, hal::PinMode::kInputPullUp);        // INT is open-drain
    reg(kSyscfgExticr4) = (reg(kSyscfgExticr4) & ~0x00F0U) | 0x0020U;   // EXTI13 = port C
  }
  reg(kExtiFtsr1) |= board::stop2_wake_falling(rtc_alarm_wake);  // a button press, Hall seat, USB unplug, clock INT
  reg(kExtiRtsr1) |= board::kStop2WakeRising;                    // Hall lift, USB plug
  reg(kExtiPr1) = kWakeLines | kAlarmLine;
  reg(kExtiImr1) |= kWakeLines | alarm;
  reg(kExtiImr2) |= kExti2Lptim1;  // the sleep timer; silent while it is off
  for (const unsigned irq : {kIrqExti0, kIrqExti1, kIrqExti4, kIrqExti9_5}) {
    nvic_clear_pending(irq);  // left over from the last wake; a line that is active now sets it again
    nvic_enable(irq);
  }
  nvic_enable(kIrqLptim1);
  if (rtc_alarm_wake) nvic_enable(kIrqExti15_10);

  // The lines listen now. Did a pin change before that, after the caller's
  // last look at it?
  const WakeSource missed = missed_wake(!gpio.read(board::kBtnUp), !gpio.read(board::kBtnSel),
                                        !gpio.read(board::kBtnDn), !gpio.read(board::kHallDockN), docked);
  if (missed == WakeSource::kNone) {
    SysTickClock::stop();
    reg(kScbIcsr) = kScbIcsrPendstclr;  // a tick held back would end the WFI too
    Trng::disable_clock();
    reg(kPwrCr1) = (reg(kPwrCr1) & ~7U) | kPwrCr1LpmsStop2;
    reg(kScbScr) |= kScbScrSleepdeep;
#if defined(__arm__)
    __asm volatile("dsb" ::: "memory");
    __asm volatile("wfi");
    __asm volatile("isb");
#endif
    reg(kScbScr) &= ~kScbScrSleepdeep;
    clock_restore_after_stop();
    SysTickClock::start(g_core_hz);
  }
  irq_release();  // now the handlers of whatever woke the Key run and note it
  reg(kExtiImr1) &= ~(kWakeLines | kAlarmLine);  // awake: the main loop polls these pins
  reg(kExtiImr2) &= ~kExti2Lptim1;
  nvic_disable(kIrqLptim1);
  nvic_disable(kIrqExti0);
  nvic_disable(kIrqExti1);
  nvic_disable(kIrqExti4);
  nvic_disable(kIrqExti9_5);
  nvic_disable(kIrqExti15_10);
  if (rtc_alarm_wake) {
    reg(kExtiFtsr1) &= ~kAlarmLine;
    gpio.configure(board::kRtcIntN, hal::PinMode::kAnalog);  // nothing listens to it while awake
  }
  return stronger_wake(missed, g_wake);
}

}  // namespace knd::stm32

// ------------------------------------------------------------------ interrupt handlers
extern "C" {
void SysTick_Handler() { knd::stm32::g_ticks = knd::stm32::g_ticks + 1U; }

void USART2_IRQHandler() {
  if (knd::stm32::g_ir != nullptr) knd::stm32::g_ir->on_irq();
}

void EXTI0_IRQHandler() {
  knd::stm32::reg(knd::stm32::kExtiPr1) = 1U << 0;
  knd::stm32::note_wake(knd::stm32::WakeSource::kButtonUp);
}
void EXTI1_IRQHandler() {
  knd::stm32::reg(knd::stm32::kExtiPr1) = 1U << 1;
  knd::stm32::note_wake(knd::stm32::WakeSource::kButtonSelect);
}
void EXTI4_IRQHandler() {
  knd::stm32::reg(knd::stm32::kExtiPr1) = 1U << 4;
  knd::stm32::note_wake(knd::stm32::WakeSource::kButtonDown);
}
void EXTI9_5_IRQHandler() {
  const std::uint32_t pr = knd::stm32::reg(knd::stm32::kExtiPr1);
  knd::stm32::reg(knd::stm32::kExtiPr1) = pr & 0x3E0U;
  if ((pr & (1U << 7)) != 0U) knd::stm32::note_wake(knd::stm32::WakeSource::kHall);
  if ((pr & (1U << 5)) != 0U) knd::stm32::note_wake(knd::stm32::WakeSource::kVbus);
}

void EXTI15_10_IRQHandler() {  // only EXTI13 is ever unmasked: the clock chip's INT on PC13
  knd::stm32::reg(knd::stm32::kExtiPr1) = knd::stm32::reg(knd::stm32::kExtiPr1) & 0xFC00U;
  knd::stm32::note_wake(knd::stm32::WakeSource::kRtcAlarm);
}

void LPTIM1_IRQHandler() {  // the sleep timer ran out; it only has this one interrupt
  knd::stm32::reg(knd::stm32::kLptim1Icr) = knd::stm32::kLptimArrm;
  knd::stm32::readback(knd::stm32::kLptim1Isr);
  knd::stm32::g_timer_done = true;
  knd::stm32::note_wake(knd::stm32::WakeSource::kTimer);
}

// Flash ECC double error on a torn double-word (handoff #8 item 9): clear it
// and let the interrupted read finish; Flash::read() then discards the data.
// Any other NMI source is fatal.
void NMI_Handler() {
  using namespace knd::stm32;
  if ((reg(kFlashEccr) & kFlashEccrEccd) != 0U) {
    reg(kFlashEccr) = kFlashEccrEccd | kFlashEccrEccc;
    g_ecc_hit = true;
    g_ecc_count = g_ecc_count + 1U;
    return;
  }
  for (;;) {
  }
}
}
