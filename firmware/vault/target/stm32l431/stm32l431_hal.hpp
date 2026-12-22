#pragma once
// STM32L431 implementations of the Vault HAL interfaces (register level, no
// ST HAL/CMSIS). Built for the chip by vault/target/stm32l431/CMakeLists
// (arm-none-eabi) and compile-checked on the host by the host build.
// UNTESTED ON SILICON: each class names the bring-up test (#6) that proves it.
#include <cstddef>
#include <cstdint>

#include "knd/drivers/bus.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "knd/vault/hal.hpp"

namespace knd::stm32 {

// ------------------------------------------------------------------ clocks (V2)
// 80 MHz SYSCLK = HSI16 -> PLL (M=1, N=10, R=2), Range 1, 4 flash wait states,
// AHB = APB1 = APB2 = 80 MHz. Production clock for PBKDF2 (V10).
inline constexpr std::uint32_t kCoreHz = 80000000U;
void clock_init_80mhz() noexcept;
// After STOP2 the core restarts on HSI16 (STOPWUCK = 1); call this to get the
// PLL back. Does nothing when the core never stopped and is still on the PLL.
void clock_restore_after_stop() noexcept;
// Feeds LSE from the RV-3028 CLKOUT (PC14, bypass mode). Bring-up test R2.
// The RV-3028's CLKOUT is off by default now (drv::Rv3028::kKeyConfig): switch
// it on with Rv3028::set_clkout(true) first, or LSE never becomes ready.
[[nodiscard]] bool lse_bypass_start() noexcept;
void lse_bypass_stop() noexcept;
std::uint32_t dev_id() noexcept;  // DBGMCU_IDCODE DEV_ID, expect 0x435 (V1)

class Gpio final : public hal::IGpio {
 public:
  static void enable_clocks() noexcept;  // GPIOA/B/C/H
  void configure(hal::PinId pin, hal::PinMode mode, std::uint8_t alt_fn = 0) noexcept override;
  void write(hal::PinId pin, bool level) noexcept override;
  bool read(hal::PinId pin) noexcept override;
};

// Flash with the torn-write rule (handoff #8 item 9, bring-up V9): a power cut
// mid-program can leave a double-word with an ECC double error; reading it
// raises NMI. NMI_Handler clears FLASH_ECCR.ECCD and sets a flag; read() then
// returns all-zero bytes for the whole read, which no record accepts (bad
// magic/CRC/MAC) and which never looks erased.
class Flash final : public hal::IFlash {
 public:
  void read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept override;
  bool erase_page(std::uint32_t page_index) noexcept override;
  bool program_dword(std::uint32_t addr, std::uint64_t value) noexcept override;
  // Refuses to touch the firmware region (pages 0..59).
  static constexpr std::uint32_t kFirstWritablePage = 60U;
  static std::uint32_t ecc_errors() noexcept;  // count since boot (bring-up V9)
};

class Trng final : public hal::ITrng {
 public:
  // Requires a 48 MHz CLK48 (HSI48) — enable_clock() turns it on.
  static bool enable_clock() noexcept;
  static void disable_clock() noexcept;  // HSI48 off before STOP2
  bool fill(std::uint8_t* out, std::size_t len) noexcept override;

 private:
  bool next(std::uint32_t& v) noexcept;
  std::uint32_t last_ = 0;
  bool have_last_ = false;
};

class SysTickClock final : public hal::IClock {
 public:
  static void start(std::uint32_t core_hz) noexcept;  // 1 kHz tick
  static void stop() noexcept;
  std::uint32_t now_ms() noexcept override;
  void delay_ms(std::uint32_t ms) noexcept override;
  // Busy-wait (cycle counted, no tick needed). Used by the I2C/ATECC timing.
  static void delay_us(std::uint32_t us) noexcept;
  // Adds time spent in STOP2 (measured by the RV-3028 / wake source).
  static void advance(std::uint32_t ms) noexcept;
};

class UsartTx final : public hal::IUartTx {
 public:
  // usart_base = kUsart1Base (Comms link) or kUsart2Base (IR, txinv = true).
  UsartTx(std::uint32_t usart_base, std::uint32_t pclk_hz, std::uint32_t baud, bool txinv) noexcept;
  void write(const std::uint8_t* data, std::size_t len) noexcept override;
  void flush() noexcept override;

 private:
  std::uint32_t base_;
};

// ------------------------------------------------------------------ I2C1 / I2C2 (V6)
// 400 kHz master. A write to address 0x00 (the ATECC608B wake pulse) is sent
// at 100 kHz so SDA stays low for 80 us (>= 60 us tWLO).
//   kI2c1: PB6 SCL / PB7 SDA. RTC, ATECC608B and (default JP_OI2C position)
//          the OLED. Pins are attached by board::apply_safe_pin_state();
//          started once in main() and never stopped.
//   kI2c2: PB13 SCL / PB14 SDA. The OLED's own bus on the modular carrier
//          (JP_OI2C on the I2C2 side). Its pull-ups hang on the switched
//          KOLED_VCC rail, so vault::OledPort attaches the pins, calls
//          init(), and calls deinit() before it parks them again.
class I2c final : public hal::II2cPort {
 public:
  enum class Instance : std::uint8_t { kI2c1, kI2c2 };
  explicit constexpr I2c(Instance which) noexcept
      : base_(which == Instance::kI2c1 ? 0x40005400U : 0x40005800U),
        pin_scl_(which == Instance::kI2c1 ? 6U : 13U),
        pin_sda_(which == Instance::kI2c1 ? 7U : 14U),
        which_(which) {}
  void init() noexcept override;
  void deinit() noexcept override;
  bool write(std::uint8_t addr, const std::uint8_t* data, std::size_t len) noexcept override;
  bool read(std::uint8_t addr, std::uint8_t* out, std::size_t len) noexcept override;
  bool write_read(std::uint8_t addr, const std::uint8_t* wdata, std::size_t wlen, std::uint8_t* out,
                  std::size_t rlen) noexcept override;
  void delay_us(std::uint32_t us) noexcept override { SysTickClock::delay_us(us); }
  // Bus recovery: 9 SCL pulses as GPIO, then re-init (a slave held SDA low).
  void recover() noexcept;

 private:
  bool start(std::uint8_t addr, std::size_t n, bool rd, bool autoend) noexcept;
  bool wait(std::uint32_t flag) noexcept;
  bool finish() noexcept;
  void set_timing(std::uint32_t t) noexcept;
  std::uint32_t base_;     // kI2c1Base / kI2c2Base
  std::uint32_t pin_scl_;  // both on port B
  std::uint32_t pin_sda_;
  Instance which_;
};

// ------------------------------------------------------------------ ADC1 on PA6 (V4)
// Measures the AAA cell through R_ADC 10k / C_ADC 100n on ADC1_IN11, scaled
// by VREFINT so the result doesn't depend on the exact VAULT_3V3. The ADC is
// powered down between readings (deep power-down).
class Battery final : public hal::IBattery {
 public:
  std::uint16_t aaa_millivolts() noexcept override;
  std::uint16_t vdda_millivolts() noexcept { return vdda_mv_; }
  static constexpr std::uint8_t kChannelAaa = 11U;

 private:
  bool power_up() noexcept;
  void power_down() noexcept;
  std::uint16_t convert(std::uint8_t ch) noexcept;
  std::uint16_t vdda_mv_ = 0;
};

// ------------------------------------------------------------------ IR port (USART2)
// TX on PA2 with TXINV (idle = LED off), RX on PA3 through the TLV3201
// comparator (non-inverted). The receiver is powered only through
// board::ir_rx_enable() (PB10 open-drain, needs HALL_DOCK_N low); RX bytes go
// to a ring from the USART2 interrupt.
class IrPort final : public hal::IIrPort {
 public:
  IrPort(hal::IGpio& gpio, std::uint32_t pclk_hz) noexcept;
  bool rx_enable(bool on) noexcept override;
  void send(const std::uint8_t* data, std::size_t len) noexcept override;
  bool read_byte(std::uint8_t& b) noexcept;
  std::uint32_t rx_errors() const noexcept;
  void on_irq() noexcept;
  // Bring-up / IR calibration only (#7): other bit rates to measure margin.
  // The product stays at hw::kOpticalIrBaud (decision I5).
  void set_baud(std::uint32_t pclk_hz, std::uint32_t baud) noexcept;

 private:
  hal::IGpio& gpio_;
  bool rx_on_ = false;
};

// ------------------------------------------------------------------ sleep timer (3.6b)
// Wakes the Key from STOP2 when the open vault is due to lock. LPTIM1 on the
// STM32's own 32 kHz RC (LSI) keeps counting in STOP2 and wakes it through
// EXTI line 32; no clock chip and no pin is needed. 16 bits at 32 kHz / 128
// reach 262 s, more than the 2 min auto-lock; a longer wait is cut there and
// the caller arms it again for the rest. LSI and timer run only between
// start() and stop().
// The LSI is within about 3 % at room temperature, and between 29.5 and
// 34 kHz at worst.
inline constexpr std::uint32_t kLsiHz = 32000U;
inline constexpr std::uint32_t kLsiMaxHz = 34000U;
inline constexpr std::uint32_t kSleepTimerPrescaler = 128U;
inline constexpr std::uint32_t kSleepTimerTickMs = kSleepTimerPrescaler * 1000U / kLsiHz;  // 4 ms
inline constexpr std::uint32_t kSleepTimerMaxMs = 0xFFFEU * kSleepTimerTickMs;

// The reload value for a wait of `ms`: rounded up, and one tick more, because
// the first one may be short.
constexpr std::uint16_t sleep_timer_ticks(std::uint32_t ms) noexcept {
  const std::uint32_t cut = ms < kSleepTimerMaxMs ? ms : kSleepTimerMaxMs;
  return static_cast<std::uint16_t>((cut + kSleepTimerTickMs - 1U) / kSleepTimerTickMs + 1U);
}
// The real time that has passed at the very least when the counter gets
// there: with the LSI at its fastest.
constexpr std::uint32_t sleep_timer_least_ms(std::uint16_t ticks) noexcept {
  return ticks == 0U ? 0U : (ticks - 1U) * kSleepTimerPrescaler / (kLsiMaxHz / 1000U);
}

class SleepTimer {
 public:
  // Call shortly before enter_stop2(); the wait counts from here. false: the
  // LSI or the timer did not start (both are off again then).
  [[nodiscard]] static bool start(std::uint32_t ms) noexcept;
  // After the wake, whatever caused it: timer and LSI off. Returns how long
  // it has run at the very least, sleep_timer_least_ms().
  static std::uint32_t stop() noexcept;
};

// ------------------------------------------------------------------ STOP2 (3.1, 3.6)
// Wake sources: every button, PA0 (Up), PA1 (Select) and PA4 (Down), falling;
// PA7 (Hall) both edges; PA5 (VBUS_SENSE) both edges; the sleep timer above,
// when it was started. The lines are listed in knd/vault/board_rev_a.hpp.
// Returns after wake with clocks restored.
// docked = what the caller last saw on the Hall pin. If it reads differently
// now, or a button is already down, that change came after the caller's last
// look and gives no edge any more: the call returns at once and names it.
// rtc_alarm_wake = true adds the clock chip's INT pin on PC13, falling
// (board::kRtcIntN: off by default, and not wired on the v2 carrier). PC13 is
// then an input with pull-up for the length of the sleep and Analog again
// after. An INT that is already LOW on entry gives no edge and does not
// wake: clear the chip's timer first (drv::RtcChip::wake_cancel).
// The OLED is never powered in STOP2: on entry PB13/PB14 go to Analog and PB0
// HIGH (board::oled_power_off), whatever the caller did before. Callers stop
// the display properly first (KeyDisplay::suspend / OledPort::power_off) and
// power it again after wake, before I2C1 is used.
enum class WakeSource : std::uint8_t { kNone, kButtonUp, kButtonSelect, kButtonDown, kHall, kVbus, kRtcAlarm, kTimer };
WakeSource enter_stop2(bool docked, bool rtc_alarm_wake = board::kRtcAlarmWake) noexcept;

// The button that woke the Key, which then has to be held for
// hw::kWakeHoldMs (pocket wake rule). false: it was not a button.
constexpr bool wake_button(WakeSource w, hal::PinId& btn) noexcept {
  switch (w) {
    case WakeSource::kButtonUp: btn = board::kBtnUp; return true;
    case WakeSource::kButtonSelect: btn = board::kBtnSel; return true;
    case WakeSource::kButtonDown: btn = board::kBtnDn; return true;
    default: return false;
  }
}

// Which of two wake sources to report when both are there: a button before
// the Hall sensor, USB, the clock alarm and the timer. Of two buttons the
// first one seen.
constexpr WakeSource stronger_wake(WakeSource seen, WakeSource other) noexcept {
  constexpr std::uint8_t rank[] = {0U, 5U, 5U, 5U, 4U, 3U, 2U, 1U};  // in the order of WakeSource
  return rank[static_cast<std::uint8_t>(other)] > rank[static_cast<std::uint8_t>(seen)] ? other : seen;
}

// What enter_stop2() makes of the pin levels once the wake lines listen (see
// `docked` there). USB is left out: the main loop does not look at it.
constexpr WakeSource missed_wake(bool up, bool sel, bool down, bool hall_low, bool docked) noexcept {
  return up                   ? WakeSource::kButtonUp
         : sel                ? WakeSource::kButtonSelect
         : down               ? WakeSource::kButtonDown
         : hall_low != docked ? WakeSource::kHall
                              : WakeSource::kNone;
}

// For the bring-up shell.
constexpr const char* wake_source_name(WakeSource w) noexcept {
  switch (w) {
    case WakeSource::kNone: return "none";
    case WakeSource::kButtonUp: return "Up";
    case WakeSource::kButtonSelect: return "Enter";
    case WakeSource::kButtonDown: return "Down";
    case WakeSource::kHall: return "Hall";
    case WakeSource::kVbus: return "VBUS";
    case WakeSource::kRtcAlarm: return "RTC alarm";
    case WakeSource::kTimer: return "timer";
    default: return "?";
  }
}

}  // namespace knd::stm32
