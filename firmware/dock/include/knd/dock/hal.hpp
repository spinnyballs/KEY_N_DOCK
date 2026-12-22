#pragma once
// Hardware interfaces used by the RP2040 Dock core. The core in src/ only talks
// to these, so it runs unchanged on the host (tests/sim_dock.hpp) and on the
// RP2040 (target/rp2040/, stubs until the Rev A / Pico boards arrive).

#include <cstddef>
#include <cstdint>

namespace knd::dock::hal {

// U102 W25Q32JVSSIQ QSPI NOR flash (4 MB). Erase = 4 KB sector to 0xFF,
// program can only clear bits (1 -> 0). On the RP2040 this flash also holds
// the firmware (XIP), so the target driver must run erase/program from RAM
// with interrupts off (pico flash_range_erase / flash_range_program).
class INorFlash {
 public:
  static constexpr std::uint32_t kSectorBytes = 4096U;
  static constexpr std::uint32_t kPageBytes = 256U;
  virtual ~INorFlash() = default;
  // `addr` is an offset from the start of flash, sector aligned.
  [[nodiscard]] virtual bool erase_sector(std::uint32_t addr) noexcept = 0;
  // Programs `len` bytes at `addr` (may cross 256 B pages; driver splits).
  [[nodiscard]] virtual bool program(std::uint32_t addr, const std::uint8_t* data,
                                     std::size_t len) noexcept = 0;
  virtual void read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept = 0;
};

// J102 microSD on SPI1 (GPIO10..13), card detect on GPIO14. FAT32 on target
// (FatFs). One file open for writing at a time; reads are by name + offset.
enum class FsResult : std::uint8_t { kOk, kNoCard, kExists, kNotFound, kIoError, kFull };

class IFileStore {
 public:
  static constexpr std::size_t kMaxName = 40U;
  virtual ~IFileStore() = default;
  virtual bool card_present() noexcept = 0;
  // Creates a new file for writing; fails with kExists rather than truncating.
  virtual FsResult create(const char* name) noexcept = 0;
  virtual FsResult append(const std::uint8_t* data, std::size_t len) noexcept = 0;
  // Flushes and closes the file opened by create().
  virtual FsResult close() noexcept = 0;
  // Discards the file opened by create() (used when a write fails half way).
  virtual void abort_and_remove() noexcept = 0;
  virtual FsResult remove(const char* name) noexcept = 0;
  virtual FsResult size(const char* name, std::uint32_t& out) noexcept = 0;
  // Reads exactly `len` bytes at `offset` (re-reads from the card, no cache).
  virtual FsResult read(const char* name, std::uint32_t offset, std::uint8_t* out,
                        std::size_t len) noexcept = 0;
  // Directory listing of the root folder. Start with cursor = 0; returns false
  // at the end. `name` receives a NUL-terminated file name.
  virtual bool list_next(std::uint32_t& cursor, char name[kMaxName]) noexcept = 0;
};

// U104 on I2C0: the RV-3028-C7 (0x52) or an RX8900 (0x32; on the carrier the
// adapter board on U104's pads). Target driver must keep the RV-3028's trickle charger OFF
// (EEPROM backup register TCE = 0): BT101 is a primary CR2032.
class IRtc {
 public:
  virtual ~IRtc() = default;
  // false if the clock was never set or lost power (RV-3028 PORF flag, or the
  // RX8900's VLF flag and "not set yet" mark).
  virtual bool now(std::uint64_t& unix_s) noexcept = 0;
  // Sets UTC and clears that flag. Called only after the clock-sync rules in
  // DockApp::on_usb_line (big jumps need a confirm on the Dock).
  [[nodiscard]] virtual bool set(std::uint64_t unix_s) noexcept = 0;
};

// USB CDC serial to a computer (TinyUSB on the RP2040's native USB), used to
// set the Dock clock (Roshan, 2026-12-10). Text lines, '\n'-terminated.
class IUsbSerial {
 public:
  virtual ~IUsbSerial() = default;
  virtual void write_line(const char* line) noexcept = 0;
};

// UART0 TX on GPIO0 (9600 8N1, output inverted so idle = IR LED off).
class IIrTx {
 public:
  virtual ~IIrTx() = default;
  virtual void send(const std::uint8_t* data, std::size_t len) noexcept = 0;
};

// J_DOLED 128x64 SSD1306 on I2C0 (0x3C). Two short text lines are enough for
// the core; layout/fonts live in the target driver.
class IDisplay {
 public:
  virtual ~IDisplay() = default;
  virtual void show(const char* line1, const char* line2) noexcept = 0;
};

}  // namespace knd::dock::hal
