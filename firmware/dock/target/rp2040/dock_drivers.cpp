#include "dock_drivers.hpp"

#include <cstdio>
#include <cstring>

#include "hardware/flash.h"
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "knd/dock/board_rev_a.hpp"
#include "knd/dock/storage.hpp"
#include "pico/flash.h"
#include "pico/stdlib.h"

namespace knd::dock::rp2040 {

// ------------------------------------------------------------------ I2C0
namespace {
constexpr std::uint32_t kI2cTimeoutUs = 20000U;
}

void I2c0::init() noexcept {
  i2c_init(i2c0, 400U * 1000U);
  gpio_set_function(board::kPinI2cSda, GPIO_FUNC_I2C);
  gpio_set_function(board::kPinI2cScl, GPIO_FUNC_I2C);
  // External 4.7k pull-ups (R_DI2C1/2); the internal ones stay off.
}

bool I2c0::write(std::uint8_t addr, const std::uint8_t* data, std::size_t len) noexcept {
  if (len == 0U) return probe(addr);  // the RP2040 can't send an address-only write
  const int n = i2c_write_timeout_us(i2c0, addr, data, len, false, kI2cTimeoutUs);
  return n == static_cast<int>(len);
}

bool I2c0::read(std::uint8_t addr, std::uint8_t* out, std::size_t len) noexcept {
  if (len == 0U) return false;
  const int n = i2c_read_timeout_us(i2c0, addr, out, len, false, kI2cTimeoutUs);
  return n == static_cast<int>(len);
}

bool I2c0::write_read(std::uint8_t addr, const std::uint8_t* w, std::size_t wlen, std::uint8_t* out,
                      std::size_t rlen) noexcept {
  if (wlen == 0U || rlen == 0U) return false;
  if (i2c_write_timeout_us(i2c0, addr, w, wlen, true, kI2cTimeoutUs) != static_cast<int>(wlen)) return false;
  return i2c_read_timeout_us(i2c0, addr, out, rlen, false, kI2cTimeoutUs) == static_cast<int>(rlen);
}

void I2c0::delay_us(std::uint32_t us) noexcept { sleep_us(us); }

// ------------------------------------------------------------------ QSPI NOR flash
namespace {
struct EraseArgs {
  std::uint32_t addr;
};
struct ProgArgs {
  std::uint32_t addr;
  const std::uint8_t* page;  // 256 bytes
};
void do_erase(void* p) {
  const auto* a = static_cast<const EraseArgs*>(p);
  flash_range_erase(a->addr, FLASH_SECTOR_SIZE);
}
void do_program(void* p) {
  const auto* a = static_cast<const ProgArgs*>(p);
  flash_range_program(a->addr, a->page, FLASH_PAGE_SIZE);
}
void do_jedec(void* p) {
  std::uint8_t tx[4] = {0x9F, 0, 0, 0};
  flash_do_cmd(tx, static_cast<std::uint8_t*>(p), 4);
}
bool in_data_area(std::uint32_t addr, std::size_t len) noexcept {
  return addr >= kDockDataBase && addr + len <= PICO_FLASH_SIZE_BYTES && addr + len >= addr;
}
constexpr std::uint32_t kFlashOpTimeoutMs = 1000U;
}  // namespace

bool NorFlash::erase_sector(std::uint32_t addr) noexcept {
  if ((addr % kSectorBytes) != 0U || !in_data_area(addr, kSectorBytes)) return false;
  EraseArgs a{addr};
  if (flash_safe_execute(do_erase, &a, kFlashOpTimeoutMs) != PICO_OK) return false;
  const auto* p = reinterpret_cast<const std::uint8_t*>(XIP_NOCACHE_NOALLOC_BASE + addr);
  for (std::uint32_t i = 0; i < kSectorBytes; ++i) {
    if (p[i] != 0xFFU) return false;
  }
  return true;
}

bool NorFlash::program(std::uint32_t addr, const std::uint8_t* data, std::size_t len) noexcept {
  if (!in_data_area(addr, len)) return false;
  static std::uint8_t page[FLASH_PAGE_SIZE];
  std::size_t done = 0;
  while (done < len) {
    const std::uint32_t a = addr + static_cast<std::uint32_t>(done);
    const std::uint32_t base = a & ~(FLASH_PAGE_SIZE - 1U);
    const std::size_t off = a - base;
    std::size_t n = FLASH_PAGE_SIZE - off;
    if (n > len - done) n = len - done;
    // 0xFF leaves a NOR bit unchanged, so only [off, off + n) is written.
    std::memset(page, 0xFF, sizeof(page));
    std::memcpy(page + off, data + done, n);
    ProgArgs pa{base, page};
    if (flash_safe_execute(do_program, &pa, kFlashOpTimeoutMs) != PICO_OK) return false;
    const auto* p = reinterpret_cast<const std::uint8_t*>(XIP_NOCACHE_NOALLOC_BASE + a);
    for (std::size_t i = 0; i < n; ++i) {
      if (p[i] != data[done + i]) return false;  // bit couldn't be set back to 1, or a bad cell
    }
    done += n;
  }
  return true;
}

void NorFlash::read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept {
  if (addr + len > PICO_FLASH_SIZE_BYTES) {
    std::memset(out, 0xFF, len);
    return;
  }
  std::memcpy(out, reinterpret_cast<const void*>(XIP_NOCACHE_NOALLOC_BASE + addr), len);
}

bool NorFlash::jedec_id(std::uint8_t id[3]) noexcept {
  std::uint8_t rx[4] = {};
  if (flash_safe_execute(do_jedec, rx, kFlashOpTimeoutMs) != PICO_OK) return false;
  id[0] = rx[1];
  id[1] = rx[2];
  id[2] = rx[3];
  return true;
}

// ------------------------------------------------------------------ RTC
bool Rtc::init() noexcept {
  bool wrote = false;
  return chip_.present() && chip_.ensure_config(drv::Rv3028::kDockConfig, wrote);
}

bool Rtc::now(std::uint64_t& unix_s) noexcept {
  bool lost = true;
  std::uint32_t t = 0;
  if (!chip_.power_lost(lost) || lost || !chip_.read_unix(t)) return false;
  unix_s = t;
  return true;
}

bool Rtc::set(std::uint64_t unix_s) noexcept {
  if (unix_s > 0xFFFFFFFFULL) return false;
  return chip_.set_unix(static_cast<std::uint32_t>(unix_s));
}

// ------------------------------------------------------------------ OLED
bool Display::init() noexcept {
  ok_ = oled_.init();
  return ok_;
}

void Display::show(const char* line1, const char* line2) noexcept {
  canvas_.clear();
  const char* lines[2] = {line1 != nullptr ? line1 : "", line2 != nullptr ? line2 : ""};
  const std::size_t y[2] = {6U, 38U};
  for (int i = 0; i < 2; ++i) {
    const std::size_t len = std::strlen(lines[i]);
    const std::size_t scale = len <= 10U ? 2U : 1U;
    const std::size_t w = len * 6U * scale;
    const std::size_t x = w < 128U ? (128U - w) / 2U : 0U;
    canvas_.text(x, scale == 2U ? y[i] : y[i] + 4U, lines[i], scale);
  }
  if (!ok_) ok_ = oled_.init();  // module plugged in late
  if (ok_) ok_ = oled_.show(canvas_.frame());
}

// ------------------------------------------------------------------ IR UART0
namespace {
constexpr std::size_t kIrRing = 512U;  // > one chunk frame; power of two
volatile std::uint8_t g_ring[kIrRing];
volatile std::uint32_t g_head = 0;
volatile std::uint32_t g_tail = 0;
volatile std::uint32_t g_rx_errors = 0;  // framing / break / overrun (bring-up #7)

void uart0_irq() {
  while (uart_is_readable(uart0)) {
    // DR bits 8..11 = FE, PE, BE, OE for this byte.
    const std::uint32_t dr = uart_get_hw(uart0)->dr;
    if ((dr & 0xF00U) != 0U) g_rx_errors = g_rx_errors + 1U;
    const auto b = static_cast<std::uint8_t>(dr & 0xFFU);
    if (g_head - g_tail < kIrRing) {
      g_ring[g_head % kIrRing] = b;
      g_head = g_head + 1U;
    }  // else dropped: the frame CRC fails and the Key retries
  }
}
}  // namespace

void IrUart::init() noexcept {
  // Invert TX before handing the pin to the UART: idle HIGH from the UART
  // becomes LOW on GPIO0, so Q102 and the IR LED stay off.
  gpio_set_outover(board::kPinIrTx, GPIO_OVERRIDE_INVERT);
  uart_init(uart0, board::kIrBaud);
  uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
  uart_set_hw_flow(uart0, false, false);
  uart_set_fifo_enabled(uart0, true);
  gpio_set_function(board::kPinIrTx, GPIO_FUNC_UART);
  gpio_set_function(board::kPinIrRx, GPIO_FUNC_UART);
  gpio_disable_pulls(board::kPinIrRx);  // TLV3201 push-pull output
  irq_set_exclusive_handler(UART0_IRQ, uart0_irq);
  irq_set_enabled(UART0_IRQ, true);
  uart_set_irq_enables(uart0, true, false);
}

void IrUart::send(const std::uint8_t* data, std::size_t len) noexcept {
  uart_write_blocking(uart0, data, len);
  uart_tx_wait_blocking(uart0);
}

std::uint32_t IrUart::rx_errors() noexcept { return g_rx_errors; }

void IrUart::set_baud(std::uint32_t baud) noexcept { (void)uart_set_baudrate(uart0, baud); }

bool IrUart::read_byte(std::uint8_t& b) noexcept {
  if (g_tail == g_head) return false;
  b = g_ring[g_tail % kIrRing];
  g_tail = g_tail + 1U;
  return true;
}

// ------------------------------------------------------------------ USB CDC
void UsbSerial::write_line(const char* line) noexcept {
  std::printf("%s\n", line);
  stdio_flush();
}

bool UsbSerial::poll_line(char* out, std::size_t cap) noexcept {
  for (;;) {
    const int c = getchar_timeout_us(0);
    if (c < 0) return false;
    if (c == '\r') continue;
    if (c == '\n') {
      const std::size_t n = n_ < cap - 1U ? n_ : cap - 1U;
      std::memcpy(out, buf_, n);
      out[n] = '\0';
      n_ = 0;
      return true;
    }
    if (n_ < sizeof(buf_) - 1U) buf_[n_++] = static_cast<char>(c);
  }
}

}  // namespace knd::dock::rp2040
