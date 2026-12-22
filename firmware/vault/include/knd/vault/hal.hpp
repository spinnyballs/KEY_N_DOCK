#pragma once
// Hardware abstraction for the Vault core. Everything above this file is
// hardware-independent and unit-tested on the host; the STM32L431 drivers in
// target/stm32l431/ implement these interfaces on the real chip, and
// tests/sim_hal.hpp implements them on the host (with power-loss injection).

#include <cstddef>
#include <cstdint>

#include "knd/drivers/bus.hpp"

namespace knd::hal {

// ------------------------------------------------------------------ GPIO
enum class Port : std::uint8_t { A = 0, B = 1, C = 2, H = 7 };

struct PinId {
  Port port;
  std::uint8_t pin;  // 0..15
  constexpr bool operator==(const PinId& o) const noexcept { return port == o.port && pin == o.pin; }
};

enum class PinMode : std::uint8_t {
  kAnalog,          // reset state on STM32L4; lowest leakage, no pull
  kInputPullUp,
  kInputNoPull,
  kOutputPushPull,
  kOutputOpenDrain,  // drives LOW or floats (Hi-Z) — never drives HIGH
  kAltFunction,      // peripheral owns the pin (USART TX/RX, I2C)
  // Peripheral owns the pin and can only pull it LOW (I2C on a line whose
  // pull-ups sit on a switched rail). Open-drain is set before the pin is
  // handed over, so it never drives HIGH on the way.
  kAltFunctionOpenDrain,
};

class IGpio {
 public:
  virtual void configure(PinId pin, PinMode mode, std::uint8_t alt_fn = 0) noexcept = 0;
  // For open-drain pins `true` means release (Hi-Z), `false` means pull LOW.
  virtual void write(PinId pin, bool level) noexcept = 0;
  virtual bool read(PinId pin) noexcept = 0;

 protected:
  ~IGpio() = default;
};

// ------------------------------------------------------------------ I2C peripheral
// An I2C bus whose peripheral can be started and stopped. The Key has two:
// I2C1 (RTC, ATECC608B and, by default, the OLED) runs all the time; I2C2 is
// the OLED's own bus on the modular carrier and only runs while the OLED has
// power (knd/vault/oled_port.hpp).
class II2cPort : public drv::II2c {
 public:
  // Starts (or restarts) the peripheral. Its pins must already be attached.
  virtual void init() noexcept = 0;
  // Stops the peripheral and its clock. The pins are left to the caller.
  virtual void deinit() noexcept = 0;

 protected:
  ~II2cPort() = default;
};

// ------------------------------------------------------------------ Flash
// STM32L4 rules (RM0394 §3.3): erase granularity is one 2 KB page; programming
// is one aligned 64-bit double-word at a time; a double-word can only be
// programmed when erased (all 0xFF) — or overwritten with all-zeros. ECC makes
// any other overwrite a PROGERR. The simulator enforces the same rules.
class IFlash {
 public:
  // Reads `len` bytes at absolute address `addr` (0x0800_0000-based).
  virtual void read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept = 0;
  // Erases one 2 KB page. Returns false on hardware error.
  [[nodiscard]] virtual bool erase_page(std::uint32_t page_index) noexcept = 0;
  // Programs one 8-byte-aligned double-word. Returns false on hardware error.
  [[nodiscard]] virtual bool program_dword(std::uint32_t addr, std::uint64_t value) noexcept = 0;

 protected:
  ~IFlash() = default;
};

// ------------------------------------------------------------------ TRNG
class ITrng {
 public:
  // Fills `out` with true random bytes. Returns false on a seed/clock error
  // (STM32 RNG SECS/CECS). Callers must fail closed on false.
  [[nodiscard]] virtual bool fill(std::uint8_t* out, std::size_t len) noexcept = 0;

 protected:
  ~ITrng() = default;
};

// ------------------------------------------------------------------ Time
class IClock {
 public:
  virtual std::uint32_t now_ms() noexcept = 0;  // monotonic, wraps after ~49 days
  virtual void delay_ms(std::uint32_t ms) noexcept = 0;

 protected:
  ~IClock() = default;
};

// ------------------------------------------------------------------ 1-way UART TX (USART1, PA9)
class IUartTx {
 public:
  // Blocking write. Returns once all bytes are in the shift register.
  virtual void write(const std::uint8_t* data, std::size_t len) noexcept = 0;
  // Blocks until the last stop bit has left the pin (USART_ISR.TC).
  virtual void flush() noexcept = 0;

 protected:
  ~IUartTx() = default;
};

// ------------------------------------------------------------------ Battery (PA6 / ADC1_IN11)
class IBattery {
 public:
  virtual std::uint16_t aaa_millivolts() noexcept = 0;

 protected:
  ~IBattery() = default;
};

// ------------------------------------------------------------------ Device-bound secret (ATECC608B)
// Mixes a 32 B input with a secret that never leaves the secure element, so a
// flash dump alone cannot be brute-forced offline. The element also counts:
// it answers bind() at most kSeTryWindow times, and only the holder of the
// *owner root* (a key derived from the 24 words, see VaultSession) can give it
// a full set of tries again. So the limit holds even against someone who owns
// the STM32 and the I2C bus (docs/security/atecc_try_limit.md).
//
// Owners: a new element belongs to nobody and accepts the *factory key*, which
// is public. adopt() hands it to a vault, release() hands it back. There is no
// other way out: an element whose owner root is lost never answers again once
// its tries are used up.
inline constexpr std::uint32_t kSeTryWindow = 10U;

enum class SeStatus : std::uint8_t {
  kOk = 0,
  kNoAnswer,       // no chip, bus error, CRC error, or a status we don't expect
  kRefused,        // the element did not accept this owner root
  kNotConfigured,  // not set up as planned, or not locked (bring-up E4 not done)
  kWornOut,        // the count reached its end of life (~65,000 unlocks)
};

class IHardwareBinder {
 public:
  // Uses up one try, whether or not the PIN behind `in` is right. Fails when
  // the element does not answer or has no tries left (ask tries_left()).
  // Never retries by itself: a retry could cost a second try.
  [[nodiscard]] virtual bool bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept = 0;

  // Tries left before the element stops answering bind(). Costs nothing and
  // needs no secret. After an interrupted refill() it can be more than
  // kSeTryWindow until settle() ran. A limit value that is damaged (torn
  // write) reads as 0 tries. False = no answer.
  [[nodiscard]] virtual bool tries_left(std::uint32_t& n) noexcept = 0;

  // Takes away tries above kSeTryWindow (a refill that lost power half way).
  // Needs no secret; does nothing in the normal case. Call once at boot.
  [[nodiscard]] virtual SeStatus settle() noexcept = 0;

  // Is the element set up as planned, and locked? Reads only.
  [[nodiscard]] virtual SeStatus check_setup() noexcept = 0;

  // Which element is this? Its factory serial number: needs no secret, costs
  // no try. False = no answer.
  [[nodiscard]] virtual bool serial_number(std::uint8_t sn[9]) noexcept = 0;

  // Exactly kSeTryWindow tries again. `root` = the owner root, or nullptr for
  // the factory key. kRefused changes nothing, so it also answers "is this
  // the owner?".
  [[nodiscard]] virtual SeStatus refill(const std::uint8_t* root) noexcept = 0;

  // factory key -> `root`, then refill(root). kRefused: the element has
  // another owner. Safe to repeat after a lost answer or a power cut.
  [[nodiscard]] virtual SeStatus adopt(const std::uint8_t root[32]) noexcept = 0;
  // `root` -> factory key, then refill(nullptr). kRefused: not the owner.
  [[nodiscard]] virtual SeStatus release(const std::uint8_t root[32]) noexcept = 0;

 protected:
  ~IHardwareBinder() = default;
};

// ------------------------------------------------------------------ UTC clock (U11)
// The RX8900 (final Key; adapter board on the carrier) or the RV-3028-C7. Kept running
// from VBACKUP_RTC across AAA swaps. now() returns false when there is no
// chip, and from a loss of its supply until the time is set again: the app
// then treats the time as unknown.
class IRtc {
 public:
  [[nodiscard]] virtual bool now(std::uint64_t& unix_s) noexcept = 0;
  [[nodiscard]] virtual bool set(std::uint64_t unix_s) noexcept = 0;

 protected:
  ~IRtc() = default;
};

// ------------------------------------------------------------------ 940 nm IR port (USART2)
// rx_enable() goes through board::ir_rx_enable/disable (PB10 open-drain, PA3
// analog when off); send() is blocking at 9600 baud.
class IIrPort {
 public:
  [[nodiscard]] virtual bool rx_enable(bool on) noexcept = 0;
  virtual void send(const std::uint8_t* data, std::size_t len) noexcept = 0;

 protected:
  ~IIrPort() = default;
};

}  // namespace knd::hal
