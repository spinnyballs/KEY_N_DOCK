// Key (STM32L431 Vault) firmware entry point for the Rev A Dev Board.
//
// Order at reset matters (security invariants 2 and 5): the safe pin state
// is applied first, still on the 4 MHz reset clock, before any peripheral or
// the 80 MHz PLL is started.
//
// Main loop: Hall (docked) -> buttons -> IR bytes -> App::tick -> OLED. When
// the display is off, the Key is not docked and Comms is off, the core goes
// to STOP2 until a button, the Hall sensor or USB wakes it. Time spent in
// STOP2 is measured with the RV-3028 and added to the millisecond clock, so
// the auto-lock (D11, 2 min) still fires on wake.
//
// UNTESTED ON SILICON. Bring-up order: docs/rev_a_bringup_plan.md §4.1.

#include <cstdint>

#include "devices.hpp"
#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/rv3028.hpp"
#include "knd/drivers/ssd1306.hpp"
#include "knd/hw_config.hpp"
#include "knd/vault/app.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "knd/vault/ir_link.hpp"
#include "regs.hpp"
#include "stm32l431_hal.hpp"
#if defined(KND_RTT)
#include "rtt.hpp"
#define KND_LOG(...) knd::rtt::printf(__VA_ARGS__)
#else
#define KND_LOG(...) ((void)0)
#endif

namespace {
using namespace knd;
using knd::stm32::SysTickClock;

stm32::Gpio g_gpio;

bool pressed(hal::PinId p) noexcept { return !g_gpio.read(p); }  // buttons are active LOW

// After a button wake the button must be held kWakeHoldMs (pocket wake
// rule). Returns true to stay awake. The press itself is swallowed.
bool wake_hold_ok(hal::PinId btn) noexcept {
  const std::uint32_t t0 = SysTickClock{}.now_ms();
  while (pressed(btn)) {
    if (SysTickClock{}.now_ms() - t0 >= knd::hw::kWakeHoldMs) return true;
  }
  return false;
}

std::uint32_t rtc_seconds(drv::Rv3028& rtc) noexcept {
  std::uint32_t t = 0;
  return rtc.read_unix(t) ? t : 0U;
}
}  // namespace

int main() {
  // 1. Safe pins before anything else (PA9 LOW, COMMS_EN/USB_EN LOW, PB10
  //    open-drain released, PA3 analog). See board::apply_safe_pin_state().
  stm32::Gpio::enable_clocks();
  board::apply_safe_pin_state(g_gpio);

  // 2. Clocks.
  stm32::clock_init_80mhz();
  SysTickClock::start(stm32::kCoreHz);
  static SysTickClock clock;
#if defined(KND_RTT)
  rtt::init();
  KND_LOG("\r\nKEY_N_DOCK Vault Rev A, DEV_ID 0x%03lx\r\n", static_cast<unsigned long>(stm32::dev_id()));
#endif

  // 3. Peripherals and chips.
  static stm32::Flash flash;
  static stm32::Trng trng;
  const bool trng_ok = stm32::Trng::enable_clock();
  static stm32::Battery battery;
  static stm32::I2c1 i2c;
  i2c.init();

  static drv::Rv3028 rv3028(i2c);
  bool rtc_wrote = false;
  const bool rtc_ok = rv3028.ensure_config(drv::Rv3028::kKeyConfig, rtc_wrote);
  static stm32::RtcClock rtc(rv3028);

  static drv::Ssd1306 oled(i2c);
  static stm32::KeyDisplay display(oled);
  const bool oled_ok = display.init();

  static drv::Atecc608 atecc(i2c);
#if defined(KND_INSECURE_DEV_BINDER)
  static stm32::InsecureDevBinder binder;
#else
  static stm32::AteccBinder binder(atecc);
#endif

  static stm32::UsartTx comms_uart(stm32::kUsart1Base, stm32::kCoreHz, hw::kCommsUartBaud, false);
  static stm32::IrPort ir(g_gpio, stm32::kCoreHz);

  KND_LOG("TRNG %d  RTC %d (eeprom %s)  OLED %d  AAA %u mV\r\n", trng_ok ? 1 : 0, rtc_ok ? 1 : 0,
          rtc_wrote ? "written" : "ok", oled_ok ? 1 : 0, static_cast<unsigned>(battery.aaa_millivolts()));
  (void)trng_ok;
  (void)rtc_ok;
  (void)oled_ok;

  // 4. Vault core and app (same wiring as vault/tests/sim_app.hpp).
  static vault::VaultStore store{flash, battery, trng};
  static vault::StrikeLog strikes{flash, battery};
  static vault::VaultSession session{store, strikes, trng, binder};
  static vault::DeviceConfig config{flash, battery};
  static vault::CommsLink comms{g_gpio, comms_uart, clock,
                                {board::kVaultTx, board::kCommsEn, board::kUsbEn, board::kAfUsart1}};
  (void)session.begin();
  config.load();
  static vault::App app(vault::AppDeps{session, store, config, flash, trng, rtc, ir, comms});

  static ui::ButtonDecoder buttons;
  static vault::IrParser parser;
  static vault::IrFrame frame;
  bool docked = !g_gpio.read(board::kHallDockN);
  bool swallow = false;  // ignore the button that woke us until it is released

  std::uint32_t now = clock.now_ms();
  app.begin(now);
  app.on_dock(docked, now);

  for (;;) {
    now = clock.now_ms();

    // Hall sensor: LOW when seated on the Dock magnets.
    const bool d = !g_gpio.read(board::kHallDockN);
    if (d != docked) {
      docked = d;
      app.on_dock(docked, now);
    }

    // Buttons (RC-filtered; ButtonDecoder debounces).
    const bool up = pressed(board::kBtnUp), dn = pressed(board::kBtnDn), sel = pressed(board::kBtnSel);
    if (swallow) {
      swallow = up || dn || sel;
    } else {
      ui::Btn ev[2];
      const std::size_t n = buttons.update(up, dn, sel, now, ev);
      for (std::size_t i = 0; i < n; ++i) app.on_button(ev[i], now);
    }

    // IR receiver (only powered while docked and the app asked for it).
    std::uint8_t b = 0;
    while (ir.read_byte(b)) {
      if (parser.feed(b, frame)) app.on_ir_frame(frame, now);
    }

    app.tick(now);
    display.show(app.screen(), app.display_on());

    // Status LED: on while docked (bring-up aid; active LOW).
    g_gpio.write(board::kVaultLedN, !docked);

    // STOP2 when idle. Comms must be off (its rail is cut by COMMS_EN = 0).
    if (!app.display_on() && !docked && !comms.powered() && !up && !dn && !sel) {
      g_gpio.write(board::kVaultLedN, true);
      const std::uint32_t t0 = rtc_seconds(rv3028);
      const stm32::WakeSource w = stm32::enter_stop2();
      (void)stm32::Trng::enable_clock();
      const std::uint32_t t1 = rtc_seconds(rv3028);
      if (t0 != 0U && t1 >= t0) SysTickClock::advance((t1 - t0) * 1000U);
      app.tick(clock.now_ms());  // auto-lock / dead-man timers first
      if (w == stm32::WakeSource::kButtonUp || w == stm32::WakeSource::kButtonSelect) {
        const hal::PinId btn = w == stm32::WakeSource::kButtonUp ? board::kBtnUp : board::kBtnSel;
        if (wake_hold_ok(btn)) {
          swallow = true;
          app.on_button(ui::Btn::kUp, clock.now_ms());  // any press turns the display on
        }
      }
    }
  }
}
