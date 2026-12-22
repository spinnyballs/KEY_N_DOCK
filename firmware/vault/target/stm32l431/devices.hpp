#pragma once
// Vault HAL adapters for the I2C chips on the Key (U11 RV-3028-C7 or the
// PCF8563 adapter board on its pads, U12 ATECC608B, J_KOLED SSD1306), built
// on the shared drivers in knd/drivers/.
#include <cstdint>

#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/rtc_chip.hpp"
#include "knd/drivers/ssd1306.hpp"
#include "knd/vault/atecc_limit.hpp"
#include "knd/vault/hal.hpp"
#include "knd/vault/oled_port.hpp"
#include "knd/vault/ui/screen.hpp"

namespace knd::stm32 {

// U11: UTC from the clock chip that is fitted (drv::RtcChip: RV-3028, or the
// PCF8563 adapter). now() fails when there is no chip and after the chip lost
// its supply, until the Dock sets the time again; the app then shows no TOTP
// codes ("time unknown": Soft Lock, never Hard Wipe).
class RtcClock final : public hal::IRtc {
 public:
  explicit RtcClock(drv::RtcChip& rtc) noexcept : rtc_(rtc) {}
  bool now(std::uint64_t& unix_s) noexcept override;
  bool set(std::uint64_t unix_s) noexcept override;
  // The chip's seconds count, for measuring the time asleep around STOP2
  // (App::on_wake). Unlike now() it also works before the time was set.
  // 0 = the chip can't be read.
  std::uint32_t seconds() noexcept;

 private:
  drv::RtcChip& rtc_;
};

// U12: HMAC-SHA256 with the secret in slot 2, which the chip itself answers
// only ten times until a right PIN or the 24 words refill it (decision D5,
// knd/vault/atecc_limit.hpp). Fails closed: no chip, a CRC error, no tries
// left or an unlocked/unconfigured chip means bind() returns false and the
// PIN cannot unlock.
using AteccBinder = vault::AteccLimit;

#if defined(KND_INSECURE_DEV_BINDER)
// DEV BOARD ONLY (CMake option KND_INSECURE_DEV_BINDER, default OFF): stands
// in for an ATECC608B whose config isn't locked yet (board A is never
// locked, bring-up plan §4.4), so the whole Key app can run before E4. The
// key is derived from the STM32 unique ID, which a flash dump also reveals:
// this gives NO protection against offline PIN guessing. It has no try limit
// either: always ten tries, and it takes any owner root.
class InsecureDevBinder final : public hal::IHardwareBinder {
 public:
  bool bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept override;
  bool tries_left(std::uint32_t& n) noexcept override {
    n = hal::kSeTryWindow;
    return true;
  }
  hal::SeStatus settle() noexcept override { return hal::SeStatus::kOk; }
  hal::SeStatus check_setup() noexcept override { return hal::SeStatus::kOk; }
  // No real chip has this number: one that is fitted later is a new chip.
  bool serial_number(std::uint8_t sn[9]) noexcept override {
    for (std::size_t i = 0; i < 9U; ++i) sn[i] = 0U;
    return true;
  }
  hal::SeStatus refill(const std::uint8_t*) noexcept override { return hal::SeStatus::kOk; }
  hal::SeStatus adopt(const std::uint8_t[32]) noexcept override { return hal::SeStatus::kOk; }
  hal::SeStatus release(const std::uint8_t[32]) noexcept override { return hal::SeStatus::kOk; }
};
#endif

// J_KOLED: draws a ui::Screen (portrait) on the SSD1306, only when it changed.
// `oled` must be built on `port` (the OLED's supply switch and bus selector).
class KeyDisplay {
 public:
  KeyDisplay(vault::OledPort& port, drv::Ssd1306& oled) noexcept : port_(port), oled_(oled) {}
  // Supply on, find the module, run the panel init. false = no module (yet).
  bool init() noexcept;
  // Draws `s` when `on`; with `on` false it only makes sure the panel is dark
  // (it never starts a module up just to switch it off) and wipes the copies
  // of the last screen from RAM: it may have been a password.
  void show(const ui::Screen& s, bool on) noexcept;
  // Around STOP2. suspend(): panel asleep, I2C2 pins parked, PB0 HIGH.
  // resume(): supply back on; the next show(.., true) sets the panel up again
  // and redraws. Call resume() before anything else uses I2C1. suspend()
  // wipes the copies of the last screen too.
  void suspend() noexcept;
  void resume() noexcept;

 private:
  void forget() noexcept;
  vault::OledPort& port_;
  drv::Ssd1306& oled_;
  ui::Framebuffer fb_;
  ui::Screen last_{};
  bool have_last_ = false;  // the panel shows last_
  bool drawn_ = false;      // fb_ and last_ hold something
  bool ok_ = false;
};

// What main() learns from the display and the RTC at boot.
struct BootChips {
  bool oled_ok = false;
  bool rtc_ok = false;     // a clock chip answered and has its settings
  bool rtc_wrote = false;  // its settings had to be written
  drv::RtcChip::Kind rtc_kind = drv::RtcChip::Kind::kNone;
};

// Starts the display, then finds the clock chip and checks its settings
// (drv::RtcChip::begin).
// The order matters on the modular carrier: after reset the OLED has no
// supply (PB0 HIGH), and with the JP_OI2C shunts on the shared side an
// unpowered module can hold SDA/SCL of I2C1 through its protection diodes.
// So the supply comes up before the first transfer to the RTC.
BootChips start_display_and_rtc(KeyDisplay& display, drv::RtcChip& rtc) noexcept;

}  // namespace knd::stm32
