// Key (STM32L431 Vault) firmware entry point for the Rev A Dev Board.
//
// Order at reset matters (security invariants 2 and 5): the safe pin state
// is applied first, still on the 4 MHz reset clock, before any peripheral or
// the 80 MHz PLL is started.
//
// Main loop: Hall (docked) -> buttons -> IR bytes -> App::tick -> OLED. When
// the display is off, the Key is not docked and Comms is off, the core goes
// to STOP2 until a button (any of the three), the Hall sensor or USB wakes
// it. The clock chip's alarm can wake it too once board::kRtcAlarmWake is
// switched on (off for now: no clock fitted, INT not wired); nothing in this
// image starts an alarm yet, a wake from one only clears it.
//
// Sleeping with the vault open: the display goes off after 30 s, the lock is
// due after 2 min (or 30 s after typing, or 10 min in all), and the
// millisecond clock stands still in STOP2. So the STM32's own sleep timer
// (LPTIM1) runs then and wakes the Key when the lock is due; it locks with
// the display off and goes back to STOP2, now without a timer. If the timer
// does not start, the Key locks before it sleeps. The steps are in
// key_sleep.hpp. The timer also runs when no vault is open but an unfinished
// setup, typed words or a half-typed PIN are in RAM: those are dropped 10 min
// after the last press.
// Time spent in STOP2 is measured with the clock chip and added to the
// millisecond clock. If the chip can't be read before or after the sleep, or
// has stopped counting, the Key locks at that wake (App::on_wake), so without
// a clock chip any wake locks.
//
// Clock chip: the RV-3028 (0x52) or the PCF8563 adapter board on its pads
// (0x51), whichever answers (knd/drivers/rtc_chip.hpp). With neither fitted
// the Key still runs, but it locks at every wake and shows no TOTP codes.
//
// OLED (modular carrier): the module is found on I2C1 or on its own bus I2C2
// (JP_OI2C), and its supply is switched off for the whole of STOP2 (PB0 HIGH,
// I2C2 pins Analog). See knd/vault/oled_port.hpp.
//
// UNTESTED ON SILICON. Bring-up order: docs/bringup_plan.md §4.1.

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "devices.hpp"
#include "entropy_atecc.hpp"
#include "key_sleep.hpp"
#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/rtc_chip.hpp"
#include "knd/drivers/ssd1306.hpp"
#include "knd/hw_config.hpp"
#include "knd/ir_tuning.hpp"
#include "knd/vault/app.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "knd/vault/entropy.hpp"
#include "knd/vault/ir_link.hpp"
#include "knd/vault/oled_port.hpp"
#include "knd/vault/release_check.hpp"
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

// The chip side of stm32::sleep_once().
struct SleepHw {
  stm32::RtcClock& rtc;
  stm32::KeyDisplay& display;

  std::uint32_t now_ms() noexcept { return SysTickClock{}.now_ms(); }
  void advance(std::uint32_t ms) noexcept { SysTickClock::advance(ms); }
  bool timer_start(std::uint32_t ms) noexcept {
    const bool ok = stm32::SleepTimer::start(ms);
    KND_LOG("lock due in %lu ms: sleep timer %s\r\n", static_cast<unsigned long>(ms), ok ? "set" : "FAILED");
    return ok;
  }
  std::uint32_t timer_stop() noexcept { return stm32::SleepTimer::stop(); }
  std::uint32_t rtc_seconds() noexcept { return rtc.seconds(); }
  void display_suspend() noexcept { display.suspend(); }  // panel asleep, PB13/PB14 Analog, PB0 HIGH until wake
  void display_resume() noexcept { display.resume(); }
  stm32::WakeSource stop2() noexcept {
    const stm32::WakeSource w = stm32::enter_stop2(false);  // the main loop never sleeps on the Dock
    (void)stm32::Trng::enable_clock();
    return w;
  }
};

#if defined(KND_RTT)
// RTT console lines (bring-up builds): "IR?" lists the IR timing, "IR <name>
// <value>" changes it in RAM (knd/ir_tuning.hpp, same syntax as the Dock's
// USB console). Never prints secrets.
void rtt_console_poll() noexcept {
  static char line[64];
  static std::size_t n = 0;
  for (int c = rtt::read_byte(); c >= 0; c = rtt::read_byte()) {
    if (c != '\n' && c != '\r') {
      if (n + 1U < sizeof(line)) line[n++] = static_cast<char>(c);
      continue;
    }
    if (n == 0U) continue;
    line[n] = '\0';
    n = 0;
    if (std::strncmp(line, "IR?", 3) == 0) {
      for (const ir::Param& p : ir::kParams) {
        KND_LOG("IR %s %lu (%lu..%lu)\r\n", p.name, static_cast<unsigned long>(ir::tuning().*(p.field)),
                static_cast<unsigned long>(p.min), static_cast<unsigned long>(p.max));
      }
    } else if (std::strncmp(line, "IR ", 3) == 0) {
      KND_LOG("%s\r\n", ir::result_text(ir::set_from_text(line + 3)));
    } else {
      KND_LOG("ERR (IR? or IR <name> <value>)\r\n");
      continue;
    }
    const char* w = ir::check(ir::tuning());
    KND_LOG("%s\r\n", w != nullptr ? w : "IR CHECK OK");
  }
}
#endif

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
  static stm32::Trng hw_trng;  // not used directly: see `trng` below
  const bool trng_ok = stm32::Trng::enable_clock();
  static stm32::Battery battery;
  static stm32::I2c i2c(stm32::I2c::Instance::kI2c1);
  i2c.init();
  // The OLED's own bus (JP_OI2C on the I2C2 side). OledPort starts it only
  // when the module answers there.
  static stm32::I2c i2c2(stm32::I2c::Instance::kI2c2);

  static drv::RtcChip rtc_chip(i2c, drv::RtcChip::Board::kKey);
  static stm32::RtcClock rtc(rtc_chip);
  static vault::OledPort oled_port({g_gpio, clock, i2c, i2c2});
  static drv::Ssd1306 oled(oled_port);
  static stm32::KeyDisplay display(oled_port, oled);
  // OLED supply first, then the RTC: see start_display_and_rtc().
  const stm32::BootChips chips = stm32::start_display_and_rtc(display, rtc_chip);

#if defined(KND_RELEASE)
  // Security D3: never run the vault on a chip that is not locked down.
  {
    const std::uint32_t optr = *reinterpret_cast<const volatile std::uint32_t*>(0x40022020U);  // FLASH_OPTR
    const vault::LockState ls = vault::check_option_bytes(optr);
    if (ls != vault::LockState::kLocked) {
      ui::Screen s;
      s.set_title("NOT LOCKED");
      s.add(ls == vault::LockState::kRdpLevel0   ? "RDP 0"
            : ls == vault::LockState::kRdpLevel1 ? "RDP 1"
                                                 : "BOOT PIN");
      s.add("");
      s.add("NO VAULT");
      s.add("RUN KEY");
      s.add("LOCK");
      display.show(s, true);
      for (;;) {
        __asm volatile("wfi");
      }
    }
  }
#endif

  static drv::Atecc608 atecc(i2c);
#if defined(KND_INSECURE_DEV_BINDER)
  static stm32::InsecureDevBinder binder;
#else
  static stm32::AteccBinder binder(atecc);
#endif

  // All random numbers: STM32 TRNG + ATECC608B + UID, after a self-test. If
  // that fails, everything that needs a new number says so and stops (setup,
  // new passwords, pairing, saving). For an error of the TRNG itself (fault 1)
  // the next request tries again; if its 48 MHz clock did not start at all,
  // that helps after the next STOP2, which starts the clock afresh.
  // The pool is in RAM, which STOP2 keeps.
  static stm32::AteccEntropy atecc_random(i2c, clock);
  static vault::MixedTrng trng(hw_trng, atecc_random, stm32::read_chip_uid().b);
  [[maybe_unused]] const bool rng_ok = trng.begin();
  KND_LOG("RNG self-test %s (fault %u), ATECC608B random counts: %s\r\n", rng_ok ? "ok" : "FAILED",
          static_cast<unsigned>(trng.fault()), trng.second_source_ok() ? "yes" : "no");

  static stm32::UsartTx comms_uart(stm32::kUsart1Base, stm32::kCoreHz, hw::kCommsUartBaud, false);
  static stm32::IrPort ir(g_gpio, stm32::kCoreHz);

  KND_LOG("TRNG %d  RTC %d (%s, settings %s)  OLED %d (%s)  AAA %u mV\r\n", trng_ok ? 1 : 0, chips.rtc_ok ? 1 : 0,
          drv::RtcChip::name(chips.rtc_kind), chips.rtc_wrote ? "written" : "ok", chips.oled_ok ? 1 : 0,
          oled_port.bus() == vault::OledPort::Bus::kOwn      ? "I2C2"
          : oled_port.bus() == vault::OledPort::Bus::kShared ? "I2C1"
                                                             : "none",
          static_cast<unsigned>(battery.aaa_millivolts()));
  (void)trng_ok;
  (void)chips;

  // 4. Vault core and app (same wiring as vault/tests/sim_app.hpp).
  static vault::VaultStore store{flash, battery, trng};
  static vault::StrikeLog strikes{flash, battery};
  static vault::VaultSession session{store, strikes, trng, binder};
  static vault::DeviceConfig config{flash, battery};
  static vault::CommsLink comms{g_gpio, comms_uart, clock,
                                {board::kVaultTx, board::kCommsEn, board::kUsbEn, board::kAfUsart1}};
  const vault::Status booted = session.begin();
  config.load();
  static vault::App app(vault::AppDeps{session, store, config, flash, trng, rtc, ir, comms});

  static ui::ButtonDecoder buttons;
  static vault::IrParser parser;
  static vault::IrFrame frame;
  bool docked = !g_gpio.read(board::kHallDockN);
  bool swallow = false;  // ignore the button that woke us until it is released

  std::uint32_t now = clock.now_ms();
  app.begin(now, booted);
  app.rtc_reading(rtc.seconds(), now);  // start of the stopped-clock check (App::on_wake)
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

#if defined(KND_RTT)
    rtt_console_poll();
#endif
    app.tick(now);
    display.show(app.screen(), app.display_on());

    // Status LED: on while docked (bring-up aid; active LOW).
    g_gpio.write(board::kVaultLedN, !docked);

    // STOP2 when idle. Comms must be off (its rail is cut by COMMS_EN = 0).
    if (!app.display_on() && !docked && !comms.powered() && !up && !dn && !sel) {
      g_gpio.write(board::kVaultLedN, true);
      SleepHw sleep_hw{rtc, display};
      const stm32::SleepReport slept = stm32::sleep_once(app, sleep_hw);
      if (!slept.slept) continue;  // a lock is due first, or the timer failed with a setup in RAM
      const stm32::WakeSource w = slept.woke_by;
      if (slept.rtc_before == 0U || slept.rtc_after == 0U || slept.rtc_after < slept.rtc_before) {
        KND_LOG("RTC not readable around STOP2 (%lu, %lu): session locked\r\n",
                static_cast<unsigned long>(slept.rtc_before), static_cast<unsigned long>(slept.rtc_after));
      } else if (app.rtc_stalled()) {
        KND_LOG("RTC is not counting (still %lu): session locked\r\n", static_cast<unsigned long>(slept.rtc_before));
      }
      if (w == stm32::WakeSource::kTimer) {
        // Nothing to turn on and no button to hold: with the display off the
        // loop goes back to sleep, now without a timer if this wake locked.
        KND_LOG("woke by the sleep timer: vault %s\r\n", session.unlocked() ? "still open" : "locked");
      }
      if (w == stm32::WakeSource::kRtcAlarm) {
        // Let go of INT and clear the flag, or the next alarm gives no edge.
        // Nothing else to do yet: the timers above have run, and with the
        // display still off the loop goes back to sleep.
        (void)rtc_chip.wake_cancel();
      }
      hal::PinId btn = board::kBtnUp;
      if (stm32::wake_button(w, btn)) {  // Up, Enter or Down
        if (wake_hold_ok(btn)) {
          swallow = true;
          app.on_button(ui::Btn::kUp, clock.now_ms());  // any press turns the display on
        }
      }
    }
  }
}
