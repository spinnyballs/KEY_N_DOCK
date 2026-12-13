#pragma once
// Release lock-down check (security D3, Roshan 2026-12-13; security_report.md
// F4). A Key that holds real passwords runs the KND_RELEASE image on a chip
// whose option bytes are locked: RDP Level 2 (no SWD, no bootloader read-out,
// permanent), boot from flash only (nSWBOOT0 = 0 so the BOOT0 pin is ignored,
// nBOOT0 = 1). The release image reads FLASH_OPTR at boot and refuses to run
// the vault on a chip that is not locked, so a slip in the flashing steps
// shows up as "NOT LOCKED" instead of a Key that a $5 probe can read.

#include <cstdint>

namespace knd::vault {

enum class LockState : std::uint8_t {
  kLocked,       // RDP 2, boot pin ignored, boots from flash
  kRdpLevel0,    // 0xAA: wide open
  kRdpLevel1,    // anything else but 0xCC: SWD can still read RAM; regressable
  kBootPinLive,  // RDP 2 but the BOOT0 pin / option bit could start the ROM bootloader
};

inline constexpr std::uint32_t kOptrRdpMask = 0xFFU;
inline constexpr std::uint32_t kOptrRdpLevel0 = 0xAAU;
inline constexpr std::uint32_t kOptrRdpLevel2 = 0xCCU;
inline constexpr std::uint32_t kOptrNSwBoot0 = 1U << 26;  // 0 = use the nBOOT0 bit, ignore the pin
inline constexpr std::uint32_t kOptrNBoot0 = 1U << 27;    // 1 = boot from main flash

constexpr LockState check_option_bytes(std::uint32_t optr) noexcept {
  const std::uint32_t rdp = optr & kOptrRdpMask;
  if (rdp == kOptrRdpLevel0) return LockState::kRdpLevel0;
  if (rdp != kOptrRdpLevel2) return LockState::kRdpLevel1;
  if ((optr & kOptrNSwBoot0) != 0U || (optr & kOptrNBoot0) == 0U) return LockState::kBootPinLive;
  return LockState::kLocked;
}

// Value and mask for `stm32l4x option_write 0 0x20 <value> <mask>` (OpenOCD):
// RDP 2, nSWBOOT0 = 0, nBOOT0 = 1. knd_flash.ps1 `key lock` uses these.
inline constexpr std::uint32_t kOptrLockValue = kOptrRdpLevel2 | kOptrNBoot0;
inline constexpr std::uint32_t kOptrLockMask = kOptrRdpMask | kOptrNSwBoot0 | kOptrNBoot0;

static_assert(check_option_bytes(0xFFEFF8AAU) == LockState::kRdpLevel0, "factory default is RDP 0");
static_assert(check_option_bytes(0xFFEFF800U | kOptrLockValue) == LockState::kBootPinLive,
              "nSWBOOT0 must be cleared too");
static_assert(check_option_bytes((0xFFEFF800U & ~kOptrNSwBoot0) | kOptrLockValue) == LockState::kLocked,
              "lock value gives a locked chip");
static_assert(check_option_bytes(0xFFEFF8BBU) == LockState::kRdpLevel1, "any other byte is RDP 1");
static_assert(kOptrLockValue == 0x080000CCU && kOptrLockMask == 0x0C0000FFU, "knd_flash.ps1 uses these numbers");

}  // namespace knd::vault
