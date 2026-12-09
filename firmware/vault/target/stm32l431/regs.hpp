#pragma once
// Minimal STM32L431 register map (RM0394 Rev 4). Only what the Vault drivers
// use; no CMSIS/HAL dependency so the drivers compile anywhere.
// UNTESTED ON SILICON: verify on the Rev A bench (#6) before relying on it.
#include <cstdint>

namespace knd::stm32 {

inline volatile std::uint32_t& reg(std::uint32_t addr) {
  return *reinterpret_cast<volatile std::uint32_t*>(static_cast<std::uintptr_t>(addr));
}

// RCC
inline constexpr std::uint32_t kRccBase = 0x40021000U;
inline constexpr std::uint32_t kRccAhb2Enr = kRccBase + 0x4CU;   // GPIOx, RNG
inline constexpr std::uint32_t kRccApb1Enr1 = kRccBase + 0x58U;  // USART2
inline constexpr std::uint32_t kRccApb2Enr = kRccBase + 0x60U;   // USART1
inline constexpr std::uint32_t kRccCcipr = kRccBase + 0x88U;     // CLK48SEL [27:26]
inline constexpr std::uint32_t kRccCrrcr = kRccBase + 0x98U;     // HSI48ON bit0, HSI48RDY bit1
inline constexpr std::uint32_t kRccAhb2GpioA = 1U << 0;
inline constexpr std::uint32_t kRccAhb2GpioB = 1U << 1;
inline constexpr std::uint32_t kRccAhb2GpioC = 1U << 2;
inline constexpr std::uint32_t kRccAhb2GpioH = 1U << 7;
inline constexpr std::uint32_t kRccAhb2Rng = 1U << 18;
inline constexpr std::uint32_t kRccApb2Usart1 = 1U << 14;
inline constexpr std::uint32_t kRccApb1Usart2 = 1U << 17;

// GPIO
inline constexpr std::uint32_t kGpioABase = 0x48000000U;  // + 0x400 per port, H = 0x48001C00
inline constexpr std::uint32_t kGpioModer = 0x00U;
inline constexpr std::uint32_t kGpioOtyper = 0x04U;
inline constexpr std::uint32_t kGpioOspeedr = 0x08U;
inline constexpr std::uint32_t kGpioPupdr = 0x0CU;
inline constexpr std::uint32_t kGpioIdr = 0x10U;
inline constexpr std::uint32_t kGpioBsrr = 0x18U;
inline constexpr std::uint32_t kGpioAfrl = 0x20U;
inline constexpr std::uint32_t kGpioAfrh = 0x24U;

// FLASH
inline constexpr std::uint32_t kFlashRegBase = 0x40022000U;
inline constexpr std::uint32_t kFlashAcr = kFlashRegBase + 0x00U;
inline constexpr std::uint32_t kFlashKeyr = kFlashRegBase + 0x08U;
inline constexpr std::uint32_t kFlashSr = kFlashRegBase + 0x10U;
inline constexpr std::uint32_t kFlashCr = kFlashRegBase + 0x14U;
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
inline constexpr std::uint32_t kFlashAcrDcen = 1U << 10;
inline constexpr std::uint32_t kFlashAcrDcrst = 1U << 12;

// RNG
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

// USART
inline constexpr std::uint32_t kUsart1Base = 0x40013800U;
inline constexpr std::uint32_t kUsart2Base = 0x40004400U;
inline constexpr std::uint32_t kUsartCr1 = 0x00U;
inline constexpr std::uint32_t kUsartCr2 = 0x04U;
inline constexpr std::uint32_t kUsartBrr = 0x0CU;
inline constexpr std::uint32_t kUsartIsr = 0x1CU;
inline constexpr std::uint32_t kUsartTdr = 0x28U;
inline constexpr std::uint32_t kUsartCr1Ue = 1U << 0;
inline constexpr std::uint32_t kUsartCr1Te = 1U << 3;
inline constexpr std::uint32_t kUsartCr2Txinv = 1U << 17;
inline constexpr std::uint32_t kUsartIsrTc = 1U << 6;
inline constexpr std::uint32_t kUsartIsrTxe = 1U << 7;

// SysTick
inline constexpr std::uint32_t kSysTickCsr = 0xE000E010U;
inline constexpr std::uint32_t kSysTickRvr = 0xE000E014U;
inline constexpr std::uint32_t kSysTickCvr = 0xE000E018U;

}  // namespace knd::stm32
