#include "knd/drivers/atecc608_plan.hpp"

namespace knd::drv::atecc_plan {
namespace {
std::uint8_t lo(std::uint16_t v) noexcept { return static_cast<std::uint8_t>(v); }
std::uint8_t hi(std::uint16_t v) noexcept { return static_cast<std::uint8_t>(v >> 8); }

// Bytes the plan relies on but never writes, with their factory values
// (two blank ATECC608A dumps; compare with the real 608B dump at E2).
struct Fixed {
  std::uint8_t first, last, value;
};
constexpr Fixed kFixed[] = {
    {16U, 16U, 0xC0U},  // I2C address 0x60
    {17U, 17U, 0x00U},
    {19U, 19U, 0x00U},  // ChipMode: default clock, 1.3 s watchdog
    {68U, 71U, 0x00U},  // UseLock, VolatileKeyPermission, SecureBoot off
    {73U, 83U, 0x00U},  // KdfIvStr, reserved
    {88U, 89U, 0xFFU},  // no single slot is locked
    {92U, 95U, 0x00U},  // X.509 format
};

constexpr Fixed kFactoryOnly[] = {
    {72U, 72U, 0x00U},  // KdfIvLoc, which the plan sets
    {84U, 85U, 0x00U},  // UserExtra, UserExtraAdd
};

template <std::size_t N>
int first_other(const std::uint8_t* cfg, const Fixed (&table)[N]) noexcept {
  for (const Fixed& f : table) {
    for (std::size_t i = f.first; i <= f.last; ++i) {
      if (cfg[i] != f.value) return static_cast<int>(i);
    }
  }
  return -1;
}
}  // namespace

void apply(std::uint8_t cfg[kConfigBytes]) noexcept {
  cfg[kOffCountMatch] = kCountMatch;
  for (std::uint8_t s = 0; s < 16U; ++s) {
    cfg[kOffSlotConfig + 2U * s] = lo(slot_config(s));
    cfg[kOffSlotConfig + 2U * s + 1U] = hi(slot_config(s));
    cfg[kOffKeyConfig + 2U * s] = lo(key_config(s));
    cfg[kOffKeyConfig + 2U * s + 1U] = hi(key_config(s));
  }
  cfg[kOffKdfIvLoc] = kKdfIvOff;
  cfg[kOffChipOptions] = lo(kChipOptions);
  cfg[kOffChipOptions + 1U] = hi(kChipOptions);
}

int first_difference(const std::uint8_t cfg[kConfigBytes]) noexcept {
  std::uint8_t want[kConfigBytes];
  for (std::size_t i = 0; i < kConfigBytes; ++i) want[i] = cfg[i];
  apply(want);
  for (std::size_t i = 0; i < kConfigBytes; ++i) {
    if (cfg[i] != want[i]) return static_cast<int>(i);
  }
  return first_other(cfg, kFixed);
}

int first_not_factory(const std::uint8_t cfg[kConfigBytes]) noexcept {
  if (cfg[0] != 0x01U) return 0;
  if (cfg[1] != 0x23U) return 1;
  if (cfg[kOffLockValue] != kUnlocked) return static_cast<int>(kOffLockValue);
  if (cfg[kOffLockConfig] != kUnlocked) return static_cast<int>(kOffLockConfig);
  for (std::size_t c = 52U; c < 68U; c += 8U) {  // Counter 0 and 1 = 0: FF FF FF FF 00 00 00 00
    for (std::size_t i = 0; i < 8U; ++i) {
      if (cfg[c + i] != (i < 4U ? 0xFFU : 0x00U)) return static_cast<int>(c + i);
    }
  }
  const int at = first_other(cfg, kFactoryOnly);
  return at != -1 ? at : first_other(cfg, kFixed);
}

}  // namespace knd::drv::atecc_plan
