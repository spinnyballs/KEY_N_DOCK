#pragma once

#include <cstddef>
#include <cstdint>

namespace knd::hw {

// Frozen Key PCB & Flash Constants (STM32L431CCT6 - LQFP-48, 256 KB Flash, 64 KB SRAM, NO USB)
inline constexpr std::uint32_t kFlashBaseAddr         = 0x08000000U;
inline constexpr std::uint32_t kFlashTotalBytes       = 256U * 1024U;
inline constexpr std::uint32_t kFlashPageBytes        = 2048U;

inline constexpr std::uint32_t kPinStrikeAddr         = 0x0801E000U; // 4 KB (2 pages)
inline constexpr std::uint32_t kDeviceConfigAddr      = 0x0801F000U; // 4 KB (2 pages A/B)
inline constexpr std::uint32_t kVaultBankAAddr        = 0x08020000U; // 64 KB (32 pages)
inline constexpr std::uint32_t kVaultBankBAddr        = 0x08030000U; // 64 KB (32 pages)
inline constexpr std::uint32_t kVaultBankBytes        = 64U * 1024U;

// Power & Timing Invariants
inline constexpr std::uint32_t kCommsBootDelayMs      = 250U;   // Deterministic 1-way boot wait
inline constexpr std::uint32_t kCommsUsbEnumDelayMs   = 200U;   // Delay after USB_EN high
inline constexpr std::uint32_t kCommsPacketPacingMs   = 15U;    // Prevents 512 B RX ring overflow
// How long Comms stays powered after WIPE_BONDS. The link is one-way, so this
// has to cover the nRF52840 starting Bluetooth, loading its settings and
// erasing the bonds. The erase alone took 9 ms in simulation; the whole is
// checked on hardware at bring-up C15.
inline constexpr std::uint32_t kCommsWipeBondsMs      = 1000U;
inline constexpr std::uint16_t kMinFlashWriteBattMv   = 1050U;  // Minimum AAA cell voltage before flash write
inline constexpr std::uint32_t kWakeHoldMs            = 800U;   // Pocket-wake button hold duration

// UART / Optical Baud Rates
inline constexpr std::uint32_t kCommsUartBaud         = 115200U;
inline constexpr std::uint32_t kOpticalIrBaud         = 9600U;

// I2C 7-bit Addresses (Key & Dock)
inline constexpr std::uint8_t kI2cAddrOled            = 0x3CU;  // SSD1306 0.96" 128x64
inline constexpr std::uint8_t kI2cAddrRtc             = 0x52U;  // Micro Crystal RV-3028-C7
inline constexpr std::uint8_t kI2cAddrSecureElement   = 0x60U;  // Microchip ATECC608B (optional)

// Fixed Mechanical Dimensions (mm * 100 for integer math if needed)
inline constexpr float kKeyPcbWidthMm                 = 22.50f;
inline constexpr float kKeyPcbLengthMm                = 52.00f;
inline constexpr float kKeyPcbThicknessMm             = 1.00f;
inline constexpr float kOpticalIrPitchMm              = 15.00f;

} // namespace knd::hw
