// RP2040 Dock main loop skeleton. Drivers are STUBS until the Rev A boards
// (or the #17 Pico carrier) arrive; this file is only compile-checked on the
// host. To port: replace each stub with the Pico SDK call named in its comment
// and build with the Pico SDK toolchain.

#include <cstdint>

#include "knd/dock/board_rev_a.hpp"
#include "knd/dock/dock_app.hpp"

namespace {
using namespace knd::dock;

// TODO(pico-sdk): flash_range_erase/flash_range_program from RAM with IRQs off
// (offsets are from XIP_BASE); reads via memcpy from XIP_BASE + addr.
class StubFlash final : public hal::INorFlash {
 public:
  bool erase_sector(std::uint32_t) noexcept override { return false; }
  bool program(std::uint32_t, const std::uint8_t*, std::size_t) noexcept override { return false; }
  void read(std::uint32_t, std::uint8_t* out, std::size_t len) noexcept override {
    for (std::size_t i = 0; i < len; ++i) out[i] = 0xFFU;
  }
};

// TODO(FatFs over SPI1, GPIO10..13; card detect GPIO14 low = present).
class StubSd final : public hal::IFileStore {
 public:
  bool card_present() noexcept override { return false; }
  hal::FsResult create(const char*) noexcept override { return hal::FsResult::kNoCard; }
  hal::FsResult append(const std::uint8_t*, std::size_t) noexcept override { return hal::FsResult::kNoCard; }
  hal::FsResult close() noexcept override { return hal::FsResult::kNoCard; }
  void abort_and_remove() noexcept override {}
  hal::FsResult remove(const char*) noexcept override { return hal::FsResult::kNoCard; }
  hal::FsResult size(const char*, std::uint32_t&) noexcept override { return hal::FsResult::kNoCard; }
  hal::FsResult read(const char*, std::uint32_t, std::uint8_t*, std::size_t) noexcept override {
    return hal::FsResult::kNoCard;
  }
  bool list_next(std::uint32_t&, char*) noexcept override { return false; }
};

// TODO(I2C0 RV-3028-C7 @0x52): read time regs + check PORF; at init write
// EEPROM backup register with TCE = 0 (trickle charger OFF, CR2032 primary cell).
class StubRtc final : public hal::IRtc {
 public:
  bool now(std::uint64_t&) noexcept override { return false; }
  bool set(std::uint64_t) noexcept override { return false; }
};

// TODO(TinyUSB CDC on the native USB port; lines go to DockApp::on_usb_line).
class StubUsb final : public hal::IUsbSerial {
 public:
  void write_line(const char*) noexcept override {}
};

// TODO(uart0 @ 9600 8N1 on GPIO0/1, gpio_set_outover(0, GPIO_OVERRIDE_INVERT)).
class StubIrTx final : public hal::IIrTx {
 public:
  void send(const std::uint8_t*, std::size_t) noexcept override {}
};

// TODO(I2C0 SSD1306 @0x3C, 128x64).
class StubDisplay final : public hal::IDisplay {
 public:
  void show(const char*, const char*) noexcept override {}
};

std::uint32_t millis() noexcept { return 0; }                  // TODO: to_ms_since_boot(get_absolute_time())
bool uart_byte(std::uint8_t&) noexcept { return false; }       // TODO: uart_is_readable / uart_getc
bool pin_low(unsigned) noexcept { return false; }              // TODO: !gpio_get(pin)
}  // namespace

int dock_main() {
  static StubFlash flash;
  static StubSd sd;
  static StubRtc rtc;
  static StubIrTx tx;
  static StubDisplay display;
  static StubUsb usb;
  static const DraftLayoutV0 layout;
  static DockApp app(DockDeps{flash, sd, rtc, tx, display, usb, layout});
  static board::ButtonDecoder buttons;

  app.begin(millis());
  for (;;) {
    const std::uint32_t now = millis();
    std::uint8_t b = 0;
    while (uart_byte(b)) app.on_ir_byte(b, now);  // IR receiver always on
    UiEvent ev{};
    if (buttons.update(pin_low(board::kPinBtnRestore), pin_low(board::kPinBtnUsbMsc), now, ev)) {
      app.on_ui(ev, now);
    }
    app.tick(now);
  }
}
