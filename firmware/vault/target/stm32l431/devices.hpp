#pragma once
// Vault HAL adapters for the I2C chips on the Key (U11 RV-3028-C7, U12
// ATECC608B, J_KOLED SSD1306), built on the shared drivers in knd/drivers/.
#include <cstdint>

#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/rv3028.hpp"
#include "knd/drivers/ssd1306.hpp"
#include "knd/vault/hal.hpp"
#include "knd/vault/ui/screen.hpp"

namespace knd::stm32 {

// U11: UTC from the RV-3028 UNIX counter. now() fails after a total power
// loss (PORF), which the dead-man logic treats as "time unknown" (Soft Lock,
// never Hard Wipe).
class RtcClock final : public hal::IRtc {
 public:
  explicit RtcClock(drv::Rv3028& rtc) noexcept : rtc_(rtc) {}
  bool now(std::uint64_t& unix_s) noexcept override;
  bool set(std::uint64_t unix_s) noexcept override;

 private:
  drv::Rv3028& rtc_;
};

// U12: HMAC-SHA256 with the secret in slot kBindSlot (decision D5). Wakes the
// chip, runs one HMAC, puts it back to sleep. Fails closed: no chip, a CRC
// error or an unlocked/unconfigured chip means bind() returns false and the
// PIN cannot unlock.
class AteccBinder final : public hal::IHardwareBinder {
 public:
  // ASSUMPTION: slot 2 holds the HMAC key. The final slot config is written
  // on the spare chip first (bring-up E4, decision R2) and may change this.
  static constexpr std::uint8_t kBindSlot = 2U;
  explicit AteccBinder(drv::Atecc608& se) noexcept : se_(se) {}
  bool bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept override;

 private:
  drv::Atecc608& se_;
};

#if defined(KND_INSECURE_DEV_BINDER)
// DEV BOARD ONLY (CMake option KND_INSECURE_DEV_BINDER, default OFF): stands
// in for an ATECC608B whose config isn't locked yet (board A is never
// locked, bring-up plan §4.4), so the whole Key app can run before E4. The
// key is derived from the STM32 unique ID, which a flash dump also reveals:
// this gives NO protection against offline PIN guessing.
class InsecureDevBinder final : public hal::IHardwareBinder {
 public:
  bool bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept override;
};
#endif

// J_KOLED: draws a ui::Screen (portrait) on the SSD1306, only when it changed.
class KeyDisplay {
 public:
  explicit KeyDisplay(drv::Ssd1306& oled) noexcept : oled_(oled) {}
  bool init() noexcept;
  void show(const ui::Screen& s, bool on) noexcept;

 private:
  drv::Ssd1306& oled_;
  ui::Framebuffer fb_;
  ui::Screen last_{};
  bool have_last_ = false;
  bool ok_ = false;
};

}  // namespace knd::stm32
