#pragma once
// Minimal STM32L431 register map (RM0394 Rev 4). Only what the Vault drivers
// use; no CMSIS/HAL dependency so the drivers compile anywhere (the host
// build compile-checks them, the arm-none-eabi build links them).
// UNTESTED ON SILICON: verify on the Rev A bench (#6) before relying on it.
#include <cstdint>

namespace knd::stm32 {

inline volatile std::uint32_t& reg(std::uint32_t addr) {
  return *reinterpret_cast<volatile std::uint32_t*>(static_cast<std::uintptr_t>(addr));
}
// Reads a register and discards the value (e.g. after an RCC enable, so the
// clock is running before the peripheral's first access).
inline void readback(std::uint32_t addr) {
  const std::uint32_t v = reg(addr);
  (void)v;
}
inline volatile std::uint16_t& reg16(std::uint32_t addr) {
  return *reinterpret_cast<volatile std::uint16_t*>(static_cast<std::uintptr_t>(addr));
}

// ------------------------------------------------------------------ RCC
inline constexpr std::uint32_t kRccBase = 0x40021000U;
inline constexpr std::uint32_t kRccCr = kRccBase + 0x00U;
inline constexpr std::uint32_t kRccCfgr = kRccBase + 0x08U;
inline constexpr std::uint32_t kRccPllcfgr = kRccBase + 0x0CU;
inline constexpr std::uint32_t kRccApb1Rstr1 = kRccBase + 0x38U;  // same bits as APB1ENR1
inline constexpr std::uint32_t kRccAhb2Enr = kRccBase + 0x4CU;   // GPIOx, ADC, RNG
inline constexpr std::uint32_t kRccApb1Enr1 = kRccBase + 0x58U;  // PWR, I2C1, I2C2, USART2, LPTIM1
inline constexpr std::uint32_t kRccApb2Enr = kRccBase + 0x60U;   // SYSCFG, USART1
inline constexpr std::uint32_t kRccCcipr = kRccBase + 0x88U;     // I2C1SEL [13:12], I2C2SEL [15:14], LPTIM1SEL [19:18],
                                                                 // CLK48SEL [27:26]
inline constexpr std::uint32_t kRccBdcr = kRccBase + 0x90U;
inline constexpr std::uint32_t kRccCsr = kRccBase + 0x94U;
inline constexpr std::uint32_t kRccCrrcr = kRccBase + 0x98U;     // HSI48ON bit0, HSI48RDY bit1
inline constexpr std::uint32_t kRccCrMsion = 1U << 0;
inline constexpr std::uint32_t kRccCrHsion = 1U << 8;
inline constexpr std::uint32_t kRccCrHsirdy = 1U << 10;
inline constexpr std::uint32_t kRccCrPllon = 1U << 24;
inline constexpr std::uint32_t kRccCrPllrdy = 1U << 25;
inline constexpr std::uint32_t kRccCfgrSwMask = 3U;
inline constexpr std::uint32_t kRccCfgrSwsShift = 2U;
inline constexpr std::uint32_t kRccCfgrStopwuck = 1U << 15;  // wake from STOP on HSI16
inline constexpr std::uint32_t kRccAhb2GpioA = 1U << 0;
inline constexpr std::uint32_t kRccAhb2GpioB = 1U << 1;
inline constexpr std::uint32_t kRccAhb2GpioC = 1U << 2;
inline constexpr std::uint32_t kRccAhb2GpioH = 1U << 7;
inline constexpr std::uint32_t kRccAhb2Adc = 1U << 13;
inline constexpr std::uint32_t kRccAhb2Rng = 1U << 18;
inline constexpr std::uint32_t kRccApb2Syscfg = 1U << 0;
inline constexpr std::uint32_t kRccApb2Usart1 = 1U << 14;
inline constexpr std::uint32_t kRccApb1Usart2 = 1U << 17;
inline constexpr std::uint32_t kRccApb1I2c1 = 1U << 21;
inline constexpr std::uint32_t kRccApb1I2c2 = 1U << 22;
inline constexpr std::uint32_t kRccApb1Pwr = 1U << 28;
inline constexpr std::uint32_t kRccApb1Lptim1 = 1U << 31;
inline constexpr std::uint32_t kRccCciprLptim1Mask = 3U << 18;
inline constexpr std::uint32_t kRccCciprLptim1Lsi = 1U << 18;
inline constexpr std::uint32_t kRccBdcrLseon = 1U << 0;
inline constexpr std::uint32_t kRccBdcrLserdy = 1U << 1;
inline constexpr std::uint32_t kRccBdcrLsebyp = 1U << 2;
inline constexpr std::uint32_t kRccCsrLsion = 1U << 0;
inline constexpr std::uint32_t kRccCsrLsirdy = 1U << 1;
inline constexpr std::uint32_t kRccCsrRmvf = 1U << 23;

// ------------------------------------------------------------------ PWR
inline constexpr std::uint32_t kPwrBase = 0x40007000U;
inline constexpr std::uint32_t kPwrCr1 = kPwrBase + 0x00U;  // LPMS [2:0], DBP bit8, VOS [10:9]
inline constexpr std::uint32_t kPwrCr3 = kPwrBase + 0x08U;
inline constexpr std::uint32_t kPwrSr1 = kPwrBase + 0x10U;
inline constexpr std::uint32_t kPwrSr2 = kPwrBase + 0x14U;  // VOSF bit10
inline constexpr std::uint32_t kPwrScr = kPwrBase + 0x18U;
inline constexpr std::uint32_t kPwrCr1Dbp = 1U << 8;
inline constexpr std::uint32_t kPwrCr1LpmsStop2 = 2U;

// ------------------------------------------------------------------ GPIO
inline constexpr std::uint32_t kGpioABase = 0x48000000U;  // + 0x400 per port, H = 0x48001C00
inline constexpr std::uint32_t kGpioModer = 0x00U;
inline constexpr std::uint32_t kGpioOtyper = 0x04U;
inline constexpr std::uint32_t kGpioOspeedr = 0x08U;
inline constexpr std::uint32_t kGpioPupdr = 0x0CU;
inline constexpr std::uint32_t kGpioIdr = 0x10U;
inline constexpr std::uint32_t kGpioBsrr = 0x18U;
inline constexpr std::uint32_t kGpioAfrl = 0x20U;
inline constexpr std::uint32_t kGpioAfrh = 0x24U;

// ------------------------------------------------------------------ FLASH
inline constexpr std::uint32_t kFlashRegBase = 0x40022000U;
inline constexpr std::uint32_t kFlashAcr = kFlashRegBase + 0x00U;
inline constexpr std::uint32_t kFlashKeyr = kFlashRegBase + 0x08U;
inline constexpr std::uint32_t kFlashSr = kFlashRegBase + 0x10U;
inline constexpr std::uint32_t kFlashCr = kFlashRegBase + 0x14U;
inline constexpr std::uint32_t kFlashEccr = kFlashRegBase + 0x18U;
inline constexpr std::uint32_t kFlashKey1 = 0x45670123U;
inline constexpr std::uint32_t kFlashKey2 = 0xCDEF89ABU;
inline constexpr std::uint32_t kFlashSrEop = 1U << 0;
inline constexpr std::uint32_t kFlashSrBsy = 1U << 16;
inline constexpr std::uint32_t kFlashSrErrors = (1U << 1) | (1U << 3) | (1U << 4) | (1U << 5) |
                                               (1U << 6) | (1U << 7) | (1U << 8) | (1U << 9) |
                                               (1U << 14) | (1U << 15);  // OPERR..OPTVERR
inline constexpr std::uint32_t kFlashCrPg = 1U << 0;
inline constexpr std::uint32_t kFlashCrPer = 1U << 1;
inline constexpr std::uint32_t kFlashCrPnbShift = 3U;
inline constexpr std::uint32_t kFlashCrPnbMask = 0xFFU << 3;
inline constexpr std::uint32_t kFlashCrStrt = 1U << 16;
inline constexpr std::uint32_t kFlashCrLock = 1U << 31;
inline constexpr std::uint32_t kFlashAcrLatencyMask = 7U;
inline constexpr std::uint32_t kFlashAcrPrften = 1U << 8;
inline constexpr std::uint32_t kFlashAcrIcen = 1U << 9;
inline constexpr std::uint32_t kFlashAcrDcen = 1U << 10;
inline constexpr std::uint32_t kFlashAcrDcrst = 1U << 12;
inline constexpr std::uint32_t kFlashEccrEccd = 1U << 31;  // double error (NMI), write 1 to clear
inline constexpr std::uint32_t kFlashEccrEccc = 1U << 30;  // single error corrected, write 1 to clear

// ------------------------------------------------------------------ RNG
inline constexpr std::uint32_t kRngBase = 0x50060800U;
inline constexpr std::uint32_t kRngCr = kRngBase + 0x00U;
inline constexpr std::uint32_t kRngSr = kRngBase + 0x04U;
inline constexpr std::uint32_t kRngDr = kRngBase + 0x08U;
inline constexpr std::uint32_t kRngCrEn = 1U << 2;
inline constexpr std::uint32_t kRngSrDrdy = 1U << 0;
inline constexpr std::uint32_t kRngSrCecs = 1U << 1;
inline constexpr std::uint32_t kRngSrSecs = 1U << 2;
inline constexpr std::uint32_t kRngSrCeis = 1U << 5;
inline constexpr std::uint32_t kRngSrSeis = 1U << 6;

// ------------------------------------------------------------------ USART
inline constexpr std::uint32_t kUsart1Base = 0x40013800U;
inline constexpr std::uint32_t kUsart2Base = 0x40004400U;
inline constexpr std::uint32_t kUsartCr1 = 0x00U;
inline constexpr std::uint32_t kUsartCr2 = 0x04U;
inline constexpr std::uint32_t kUsartBrr = 0x0CU;
inline constexpr std::uint32_t kUsartIsr = 0x1CU;
inline constexpr std::uint32_t kUsartIcr = 0x20U;
inline constexpr std::uint32_t kUsartRdr = 0x24U;
inline constexpr std::uint32_t kUsartTdr = 0x28U;
inline constexpr std::uint32_t kUsartCr1Ue = 1U << 0;
inline constexpr std::uint32_t kUsartCr1Re = 1U << 2;
inline constexpr std::uint32_t kUsartCr1Te = 1U << 3;
inline constexpr std::uint32_t kUsartCr1Rxneie = 1U << 5;
inline constexpr std::uint32_t kUsartCr2Txinv = 1U << 17;
inline constexpr std::uint32_t kUsartIsrFe = 1U << 1;
inline constexpr std::uint32_t kUsartIsrNe = 1U << 2;
inline constexpr std::uint32_t kUsartIsrOre = 1U << 3;
inline constexpr std::uint32_t kUsartIsrRxne = 1U << 5;
inline constexpr std::uint32_t kUsartIsrTc = 1U << 6;
inline constexpr std::uint32_t kUsartIsrTxe = 1U << 7;
inline constexpr std::uint32_t kUsartIcrAll = 0x0002121FU;  // PE FE NE ORE IDLE TC CTS RTO CM

// ------------------------------------------------------------------ I2C1 / I2C2
inline constexpr std::uint32_t kI2c1Base = 0x40005400U;
inline constexpr std::uint32_t kI2c2Base = 0x40005800U;
inline constexpr std::uint32_t kI2cCr1 = 0x00U;
inline constexpr std::uint32_t kI2cCr2 = 0x04U;
inline constexpr std::uint32_t kI2cTimingr = 0x10U;
inline constexpr std::uint32_t kI2cIsr = 0x18U;
inline constexpr std::uint32_t kI2cIcr = 0x1CU;
inline constexpr std::uint32_t kI2cRxdr = 0x24U;
inline constexpr std::uint32_t kI2cTxdr = 0x28U;
inline constexpr std::uint32_t kI2cCr1Pe = 1U << 0;
inline constexpr std::uint32_t kI2cCr2RdWrn = 1U << 10;
inline constexpr std::uint32_t kI2cCr2Start = 1U << 13;
inline constexpr std::uint32_t kI2cCr2Stop = 1U << 14;
inline constexpr std::uint32_t kI2cCr2NbytesShift = 16U;
inline constexpr std::uint32_t kI2cCr2Autoend = 1U << 25;
inline constexpr std::uint32_t kI2cIsrTxis = 1U << 1;
inline constexpr std::uint32_t kI2cIsrRxne = 1U << 2;
inline constexpr std::uint32_t kI2cIsrNackf = 1U << 4;
inline constexpr std::uint32_t kI2cIsrStopf = 1U << 5;
inline constexpr std::uint32_t kI2cIsrTc = 1U << 6;
inline constexpr std::uint32_t kI2cIsrBerr = 1U << 8;
inline constexpr std::uint32_t kI2cIsrArlo = 1U << 9;
inline constexpr std::uint32_t kI2cIsrBusy = 1U << 15;
inline constexpr std::uint32_t kI2cIcrAll = 0x00003F38U;  // ADDR NACK STOP BERR ARLO OVR PEC TIMOUT ALERT
// TIMINGR for I2CCLK = PCLK1 = 80 MHz (STM32CubeMX values, analog filter on).
inline constexpr std::uint32_t kI2cTiming100k = 0x10909CECU;
inline constexpr std::uint32_t kI2cTiming400k = 0x00702991U;

// ------------------------------------------------------------------ ADC1
inline constexpr std::uint32_t kAdc1Base = 0x50040000U;
inline constexpr std::uint32_t kAdcIsr = kAdc1Base + 0x00U;
inline constexpr std::uint32_t kAdcCr = kAdc1Base + 0x08U;
inline constexpr std::uint32_t kAdcCfgr = kAdc1Base + 0x0CU;
inline constexpr std::uint32_t kAdcSmpr1 = kAdc1Base + 0x14U;
inline constexpr std::uint32_t kAdcSmpr2 = kAdc1Base + 0x18U;
inline constexpr std::uint32_t kAdcSqr1 = kAdc1Base + 0x30U;
inline constexpr std::uint32_t kAdcDr = kAdc1Base + 0x40U;
inline constexpr std::uint32_t kAdcCcr = kAdc1Base + 0x308U;  // ADC common CCR
inline constexpr std::uint32_t kAdcIsrAdrdy = 1U << 0;
inline constexpr std::uint32_t kAdcIsrEoc = 1U << 2;
inline constexpr std::uint32_t kAdcCrAden = 1U << 0;
inline constexpr std::uint32_t kAdcCrAddis = 1U << 1;
inline constexpr std::uint32_t kAdcCrAdstart = 1U << 2;
inline constexpr std::uint32_t kAdcCrAdvregen = 1U << 28;
inline constexpr std::uint32_t kAdcCrDeeppwd = 1U << 29;
inline constexpr std::uint32_t kAdcCrAdcal = 1U << 31;
inline constexpr std::uint32_t kAdcCcrCkmodeHclkDiv2 = 2U << 16;
inline constexpr std::uint32_t kAdcCcrVrefen = 1U << 22;
inline constexpr std::uint32_t kVrefintCalAddr = 0x1FFF75AAU;  // raw @ VDDA = 3.0 V, 12-bit
inline constexpr std::uint32_t kVrefintCalMv = 3000U;
inline constexpr std::uint8_t kAdcChVrefint = 0U;

// ------------------------------------------------------------------ LPTIM1
// CFGR and IER may only be written while the timer is disabled, ARR only
// while it is enabled (and then wait for ARROK).
inline constexpr std::uint32_t kLptim1Base = 0x40007C00U;
inline constexpr std::uint32_t kLptim1Isr = kLptim1Base + 0x00U;
inline constexpr std::uint32_t kLptim1Icr = kLptim1Base + 0x04U;
inline constexpr std::uint32_t kLptim1Ier = kLptim1Base + 0x08U;
inline constexpr std::uint32_t kLptim1Cfgr = kLptim1Base + 0x0CU;
inline constexpr std::uint32_t kLptim1Cr = kLptim1Base + 0x10U;
inline constexpr std::uint32_t kLptim1Arr = kLptim1Base + 0x18U;
inline constexpr std::uint32_t kLptim1Cnt = kLptim1Base + 0x1CU;
inline constexpr std::uint32_t kLptimArrm = 1U << 1;   // ISR, ICR and IER: the counter reached ARR
inline constexpr std::uint32_t kLptimArrok = 1U << 4;  // ISR: the write to ARR has arrived
inline constexpr std::uint32_t kLptimCfgrPresc128 = 7U << 9;
inline constexpr std::uint32_t kLptimCrEnable = 1U << 0;
inline constexpr std::uint32_t kLptimCrSngstrt = 1U << 1;  // count once up to ARR, then stop

// ------------------------------------------------------------------ EXTI / SYSCFG
inline constexpr std::uint32_t kExtiBase = 0x40010400U;
inline constexpr std::uint32_t kExtiImr1 = kExtiBase + 0x00U;
inline constexpr std::uint32_t kExtiRtsr1 = kExtiBase + 0x08U;
inline constexpr std::uint32_t kExtiFtsr1 = kExtiBase + 0x0CU;
inline constexpr std::uint32_t kExtiPr1 = kExtiBase + 0x14U;
inline constexpr std::uint32_t kExtiImr2 = kExtiBase + 0x20U;
inline constexpr std::uint32_t kExti2Lptim1 = 1U << 0;  // line 32, a direct line: no edge select, no pending bit
inline constexpr std::uint32_t kSyscfgBase = 0x40010000U;
inline constexpr std::uint32_t kSyscfgExticr1 = kSyscfgBase + 0x08U;  // EXTI0..3 (0 = port A)
inline constexpr std::uint32_t kSyscfgExticr2 = kSyscfgBase + 0x0CU;  // EXTI4..7
inline constexpr std::uint32_t kSyscfgExticr4 = kSyscfgBase + 0x14U;  // EXTI12..15 (2 = port C)

// ------------------------------------------------------------------ Cortex-M4 core
inline constexpr std::uint32_t kSysTickCsr = 0xE000E010U;
inline constexpr std::uint32_t kSysTickRvr = 0xE000E014U;
inline constexpr std::uint32_t kSysTickCvr = 0xE000E018U;
inline constexpr std::uint32_t kNvicIser0 = 0xE000E100U;
inline constexpr std::uint32_t kNvicIcer0 = 0xE000E180U;
inline constexpr std::uint32_t kNvicIcpr0 = 0xE000E280U;
inline constexpr std::uint32_t kScbIcsr = 0xE000ED04U;
inline constexpr std::uint32_t kScbIcsrPendstclr = 1U << 25;  // forget a pending SysTick
inline constexpr std::uint32_t kScbVtor = 0xE000ED08U;
inline constexpr std::uint32_t kScbAircr = 0xE000ED0CU;
inline constexpr std::uint32_t kScbScr = 0xE000ED10U;
inline constexpr std::uint32_t kScbCpacr = 0xE000ED88U;
inline constexpr std::uint32_t kScbScrSleepdeep = 1U << 2;
inline constexpr std::uint32_t kDbgmcuIdcode = 0xE0042000U;  // DEV_ID [11:0] = 0x435 on L43x/L44x

// IRQ numbers (RM0394 Table 46).
inline constexpr unsigned kIrqExti0 = 6U;
inline constexpr unsigned kIrqExti1 = 7U;
inline constexpr unsigned kIrqExti4 = 10U;
inline constexpr unsigned kIrqExti9_5 = 23U;
inline constexpr unsigned kIrqUsart2 = 38U;
inline constexpr unsigned kIrqExti15_10 = 40U;
inline constexpr unsigned kIrqLptim1 = 65U;

inline void nvic_enable(unsigned irq) { reg(kNvicIser0 + 4U * (irq / 32U)) = 1U << (irq % 32U); }
inline void nvic_disable(unsigned irq) { reg(kNvicIcer0 + 4U * (irq / 32U)) = 1U << (irq % 32U); }
inline void nvic_clear_pending(unsigned irq) { reg(kNvicIcpr0 + 4U * (irq / 32U)) = 1U << (irq % 32U); }

}  // namespace knd::stm32
