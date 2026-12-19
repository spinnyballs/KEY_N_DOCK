// RP2040 Dock firmware entry point for the Rev A Dev Board (Pico SDK).
// UNTESTED ON SILICON: bring-up order is docs/bringup_plan.md §4.6-4.7.
//
// Loop: IR bytes (always on) -> DockApp, USB CDC lines (TIME ...) -> DockApp,
// buttons -> DockApp, tick. The Rev A board has two buttons; the final Dock's
// joystick / 5-way pad is not chosen yet (#13), see KND_DOCK_JOYSTICK below.

#include <cstdint>
#include <cstdio>

#include "dock_drivers.hpp"
#include "hardware/gpio.h"
#include "knd/dock/board_rev_a.hpp"
#include "knd/dock/dock_app.hpp"
#include "pico/stdlib.h"

#if defined(KND_DOCK_JOYSTICK)
#error "Joystick part and GPIOs are not chosen yet (#13): add them to board_rev_a.hpp, then read them here"
#endif

namespace {
using namespace knd::dock;

void button_init(unsigned pin) {
  gpio_init(pin);
  gpio_set_dir(pin, GPIO_IN);
  gpio_pull_up(pin);
}
#if defined(KND_DOCK_PICO)
constexpr const char* kBoardName = "modular/Pico";
#else
constexpr const char* kBoardName = "Rev A";
#endif
bool pin_low(unsigned pin) { return !gpio_get(pin); }
std::uint32_t millis() { return to_ms_since_boot(get_absolute_time()); }
}  // namespace

int main() {
  // LED off (active LOW) before anything else.
  gpio_init(board::kPinLedN);
  gpio_put(board::kPinLedN, true);
  gpio_set_dir(board::kPinLedN, GPIO_OUT);
#if defined(KND_DOCK_PICO)
  gpio_init(board::kPinPicoLed);  // Pico's own LED: steady on = firmware running
  gpio_set_dir(board::kPinPicoLed, GPIO_OUT);
  gpio_put(board::kPinPicoLed, true);
#endif

  stdio_init_all();  // USB CDC only (no default UART on this board)

  static rp2040::IrUart ir;
  ir.init();
  static rp2040::I2c0 i2c;
  i2c.init();
  static rp2040::Rtc rtc(i2c);
  const bool rtc_ok = rtc.init();
  rp2040::set_fat_clock(&rtc);
  static rp2040::Display display(i2c);
  (void)display.init();
  static rp2040::NorFlash flash;
  static rp2040::SdStore sd;
  sd.init();
  static rp2040::UsbSerial usb;
  button_init(board::kPinBtnRestore);
  button_init(board::kPinBtnUsbMsc);

  static const DraftLayoutV0 layout;
  static DockApp app(DockDeps{flash, sd, rtc, ir, display, usb, layout,
#if defined(KND_DOCK_DEV)
                                      true
#else
                                      false
#endif
  });
  static board::ButtonDecoder buttons;

  std::uint8_t jedec[3] = {};
  const bool id_ok = rp2040::NorFlash::jedec_id(jedec);
  std::printf("KEY_N_DOCK Dock %s  flash %s %02X %02X %02X  rtc %s\n", kBoardName, id_ok ? "ok" : "??", jedec[0], jedec[1],
              jedec[2], rtc_ok ? knd::drv::RtcChip::name(rtc.chip().kind()) : "MISSING");

  app.begin(millis());
  static char line[96];
  std::uint32_t last_blink = 0;
  for (;;) {
    const std::uint32_t now = millis();
    std::uint8_t b = 0;
    while (rp2040::IrUart::read_byte(b)) app.on_ir_byte(b, now);
    if (usb.poll_line(line, sizeof(line))) app.on_usb_line(line, now);
    UiEvent ev{};
    if (buttons.update(pin_low(board::kPinBtnRestore), pin_low(board::kPinBtnUsbMsc), now, ev)) {
      app.on_ui(ev, now);
    }
    app.tick(now);
    // Heartbeat: short blink every 2 s (bring-up D2).
    if (now - last_blink >= 2000U) last_blink = now;
    gpio_put(board::kPinLedN, now - last_blink >= 50U);
  }
}
