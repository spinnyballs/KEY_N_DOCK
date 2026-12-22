#pragma once
// RP2040 (Pico SDK) implementations of the Dock HAL (knd/dock/hal.hpp).
// UNTESTED ON SILICON: each class names its bring-up test in
// docs/bringup_plan.md §4.6 / §4.7.
#include <cstddef>
#include <cstdint>

#include "knd/dock/hal.hpp"
#include "knd/drivers/bus.hpp"
#include "knd/drivers/rtc_chip.hpp"
#include "knd/drivers/ssd1306.hpp"

namespace knd::dock::rp2040 {

// I2C0 on GPIO4 (SDA) / GPIO5 (SCL), 400 kHz, 4.7k pull-ups on the board.
class I2c0 final : public drv::II2c {
 public:
  void init() noexcept;
  bool write(std::uint8_t addr, const std::uint8_t* data, std::size_t len) noexcept override;
  bool read(std::uint8_t addr, std::uint8_t* out, std::size_t len) noexcept override;
  bool write_read(std::uint8_t addr, const std::uint8_t* w, std::size_t wlen, std::uint8_t* out,
                  std::size_t rlen) noexcept override;
  void delay_us(std::uint32_t us) noexcept override;
};

// U102 W25Q32JV (D7; a stock Pico has a 2 MB W25Q16, see storage.hpp). Erase/program run with interrupts off through
// flash_safe_execute (the firmware runs from the same chip). Refuses any
// address below the Dock data area (kDockDataBase) so a bug can't erase code.
class NorFlash final : public hal::INorFlash {
 public:
  bool erase_sector(std::uint32_t addr) noexcept override;
  bool program(std::uint32_t addr, const std::uint8_t* data, std::size_t len) noexcept override;
  void read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept override;
  static bool jedec_id(std::uint8_t id[3]) noexcept;  // expect EF 40 16 (Rev A) / EF 40 15 (Pico)
};

// U104 (R1, R4): the RV-3028-C7 at 0x52, or the RX8900 adapter board wired
// onto its pads at 0x32 (drv::RtcChip finds which). init() gives the chip its
// Dock settings. RV-3028: written to its EEPROM once, backup switchover on,
// trickle charger OFF (BT101 is a primary CR2032), CLKOUT off. RX8900:
// timer off, supply detector off and its backup switch open at every boot, so
// the chip has no path to the coin cell; on the Dock the adapter's SJ1 stays
// open so the board has none either.
class Rtc final : public hal::IRtc {
 public:
  explicit Rtc(drv::II2c& bus) noexcept : chip_(bus, drv::RtcChip::Board::kDock) {}
  bool init() noexcept;
  bool now(std::uint64_t& unix_s) noexcept override;
  bool set(std::uint64_t unix_s) noexcept override;
  drv::RtcChip& chip() noexcept { return chip_; }

 private:
  drv::RtcChip chip_;
};

// J_DOLED (O2). Two lines; a line of <= 10 characters is drawn at 2x.
class Display final : public hal::IDisplay {
 public:
  explicit Display(drv::II2c& bus) noexcept : oled_(bus) {}
  bool init() noexcept;
  void show(const char* line1, const char* line2) noexcept override;

 private:
  drv::Ssd1306 oled_;
  drv::TextCanvas canvas_;
  bool ok_ = false;
};

// UART0 at 9600 8N1: GPIO0 TX output inverted (idle LOW = Q102 off = IR LED
// off), GPIO1 RX from the TLV3201 (non-inverted). The receiver is always on.
class IrUart final : public hal::IIrTx {
 public:
  void init() noexcept;
  void send(const std::uint8_t* data, std::size_t len) noexcept override;
  static bool read_byte(std::uint8_t& b) noexcept;
  static std::uint32_t rx_errors() noexcept;  // framing/break/overrun since boot
  // Bring-up / IR calibration only (#7); the product stays at 9600 (I5).
  static void set_baud(std::uint32_t baud) noexcept;
};

// USB CDC (pico_stdio_usb): the PC sets the Dock clock with "TIME <unix_s>".
class UsbSerial final : public hal::IUsbSerial {
 public:
  void write_line(const char* line) noexcept override;
  // Collects one '\n'-terminated line (no echo); true when `out` holds one.
  bool poll_line(char* out, std::size_t cap) noexcept;

 private:
  char buf_[96] = {};
  std::size_t n_ = 0;
};

// J102 microSD on SPI1 + FatFs (S1..S6). FAT32 only (decision R6): exFAT
// cards fail to mount and the card reads as absent.
class SdStore final : public hal::IFileStore {
 public:
  void init() noexcept;
  bool card_present() noexcept override;
  hal::FsResult create(const char* name) noexcept override;
  hal::FsResult append(const std::uint8_t* data, std::size_t len) noexcept override;
  hal::FsResult close() noexcept override;
  void abort_and_remove() noexcept override;
  hal::FsResult remove(const char* name) noexcept override;
  hal::FsResult size(const char* name, std::uint32_t& out) noexcept override;
  hal::FsResult read(const char* name, std::uint32_t offset, std::uint8_t* out,
                     std::size_t len) noexcept override;
  bool list_next(std::uint32_t& cursor, char name[kMaxName]) noexcept override;

 private:
  bool mount() noexcept;
  void unmount() noexcept;
  bool mounted_ = false;
  bool writing_ = false;
  char open_name_[kMaxName] = {};
};

// Clock source for FatFs file times (set by main once the RTC is up).
void set_fat_clock(hal::IRtc* rtc) noexcept;

}  // namespace knd::dock::rp2040
