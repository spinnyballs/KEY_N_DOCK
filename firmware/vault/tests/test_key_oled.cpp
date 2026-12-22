// Host tests for the Key OLED power gate and bus selector on the modular
// carrier (v2 fix list, 2026-12-18):
//   Q_OLED on PB0 (OLED_EN_N, LOW = KOLED_VCC on, 100k pull-up R_OLED_PU);
//   JP_OI2C puts the module on the shared I2C1 bus (PB6/PB7, together with the
//   RTC and the ATECC608B) or on its own bus I2C2 (PB13/PB14, 4.7k pull-ups
//   to KOLED_VCC).
// The bench below stands in for the carrier and counts every break of these
// rules:
//   - PB13/PB14 are Analog whenever PB0 is HIGH, because their pull-ups hang
//     on the switched rail (sim::SimGpio checks this on every pin change);
//   - nothing talks to the module before the rail has been up for
//     board::kOledPowerUpMs;
//   - I2C2 runs only while its pins are attached and the rail is up, and it
//     stops before the pins are parked;
//   - with the module on the shared bus, I2C1 is not used while the module
//     has no supply (it can pull SDA/SCL down through its protection diodes),
//     and I2C1 is restarted once the rail is back.
// The same bench also checks the Key's clock adapter (stm32::RtcClock and the
// boot order in devices.cpp) with an RV-3028, with the RX8900 adapter board,
// and with no clock chip at all.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "check.hpp"
#include "devices.hpp"
#include "knd/drivers/rtc_chip.hpp"
#include "knd/drivers/rv3028.hpp"
#include "knd/drivers/rx8900.hpp"
#include "knd/drivers/ssd1306.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "knd/vault/oled_port.hpp"
#include "knd/vault/ui/screen.hpp"
#include "sim_io.hpp"

namespace {
namespace board = knd::board;
using knd::drv::RtcChip;
using knd::drv::Rv3028;
using knd::drv::Rx8900;
using knd::drv::Ssd1306;
using knd::hal::PinId;
using knd::hal::PinMode;
using knd::vault::OledPort;

// Where the two JP_OI2C shunts sit (or: no module in J_KOLED at all).
enum class Jumper { kNoModule, kShared, kOwn };

struct Bench;

// One I2C peripheral of the STM32, as the carrier wires it.
class SimPort final : public knd::hal::II2cPort {
 public:
  SimPort(Bench& bench, Jumper side) : b_(bench), side_(side) {}
  void init() noexcept override;
  void deinit() noexcept override;
  bool write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept override;
  bool read(std::uint8_t addr, std::uint8_t* out, std::size_t n) noexcept override;
  bool write_read(std::uint8_t addr, const std::uint8_t* w, std::size_t wn, std::uint8_t* out,
                  std::size_t rn) noexcept override;
  void delay_us(std::uint32_t) noexcept override {}

  int inits = 0;
  int deinits = 0;
  int transfers = 0;
  bool running = false;

 private:
  bool usable();
  Bench& b_;
  Jumper side_;
};

struct Bench {
  // GPIO as the firmware sees it; every change is passed on to the bench.
  class Gpio final : public knd::hal::IGpio {
   public:
    explicit Gpio(Bench& bench) : b_(bench) {}
    void configure(PinId pin, PinMode mode, std::uint8_t af) noexcept override {
      pins.configure(pin, mode, af);
      b_.pins_changed();
    }
    void write(PinId pin, bool level) noexcept override {
      pins.write(pin, level);
      b_.pins_changed();
    }
    bool read(PinId pin) noexcept override { return pins.read(pin); }
    sim::SimGpio pins;

   private:
    Bench& b_;
  };

  // What sits on the U11 pads: the RV-3028, the RX8900 adapter board wired
  // onto them, or nothing (the dev boards are built without a clock for now).
  enum class Clock { kRv3028, kRx8900, kNone };

  explicit Bench(Jumper where, bool jp_koled_closed = false) : jumper(where), jp_koled(jp_koled_closed) {
    board::apply_safe_pin_state(gpio);
    shared.init();  // main() starts I2C1 right after the clocks
    pins_changed();
    fit(Clock::kRv3028);
  }

  // Puts a clock chip on I2C1, with its registers as they are after power-up.
  void fit(Clock chip) {
    clock_chip = chip;
    for (auto& r : rtc_regs) r = 0;
    if (chip == Clock::kRv3028) {
      rtc_regs[Rv3028::kRegId] = 0x30;
      rtc_regs[Rv3028::kRegStatus] = Rv3028::kStatusPorf;
    } else if (chip == Clock::kRx8900) {
      rtc_regs[Rx8900::kRegFlag] = Rx8900::kFlagVlf | Rx8900::kFlagVdet;
      rtc_regs[Rx8900::kRegControl] = Rx8900::kCtrlCsel2s;
    }
  }
  // 0 = no chip (address 0 is never a clock).
  std::uint8_t rtc_addr() const {
    return clock_chip == Clock::kRv3028 ? Rv3028::kAddr : clock_chip == Clock::kRx8900 ? Rx8900::kAddr : 0U;
  }

  // KOLED_VCC: through Q_OLED (PB0 driven LOW) or through a closed JP_KOLED.
  bool rail_on() {
    const auto& en = gpio.pins.state(board::kOledEnN);
    return jp_koled || (en.mode == PinMode::kOutputPushPull && !en.level);
  }
  bool i2c2_pins_attached() {
    const auto& scl = gpio.pins.state(board::kOledScl2);
    const auto& sda = gpio.pins.state(board::kOledSda2);
    return scl.mode == PinMode::kAltFunctionOpenDrain && scl.af == board::kAfI2c2 &&
           sda.mode == PinMode::kAltFunctionOpenDrain && sda.af == board::kAfI2c2;
  }
  void pins_changed() {
    const bool on = rail_on();
    if (on && !rail_was_on) rail_up_ms = clock.now;
    if (!on && rail_was_on) {
      // The module forgets everything. On the shared bus it can also have
      // pulled SDA/SCL down on its way out, so I2C1 has to be restarted.
      module_cmds.clear();
      module_frames = 0;
      module_data = 0;
      module_lit = false;
      ++module_power_cuts;
      if (jumper == Jumper::kShared) shared_stale = true;
    }
    rail_was_on = on;
  }

  // The SSD1306 module, reached through whichever port the shunts select.
  bool module_write(const std::uint8_t* d, std::size_t n) {
    if (!module_awake()) return false;
    if (n < 2U) return false;
    if (d[0] == Ssd1306::kCtrlCmd) {
      for (std::size_t i = 1; i < n; ++i) {
        module_cmds.push_back(d[i]);
        if (d[i] == 0xAFU) module_lit = true;
        if (d[i] == 0xAEU) module_lit = false;
      }
    } else if (d[0] == Ssd1306::kCtrlData) {
      if (fail_data) return false;
      module_data += n - 1U;
      if (module_data >= Ssd1306::kFrameBytes) {
        module_data -= Ssd1306::kFrameBytes;
        ++module_frames;
      }
    }
    return true;
  }
  bool module_awake() {
    if (clock.now - rail_up_ms < board::kOledPowerUpMs) {
      ++too_early;
      return false;
    }
    return true;
  }
  int rule_breaks() { return too_early + i2c2_rule_breaks + dark_shared_bus + stale_shared_bus + gpio.pins.oled_park_violations; }

  Jumper jumper;
  bool jp_koled;
  sim::SimClock clock;
  Gpio gpio{*this};
  SimPort shared{*this, Jumper::kShared};
  SimPort own{*this, Jumper::kOwn};

  bool rail_was_on = false;
  std::uint32_t rail_up_ms = 0;
  bool shared_stale = false;

  std::vector<std::uint8_t> module_cmds;  // since the module last got power
  std::size_t module_data = 0;
  int module_frames = 0;
  bool module_lit = false;
  bool fail_data = false;  // the module NACKs the picture
  int module_power_cuts = 0;

  // The clock chip on I2C1: a plain register file (it does not count), enough
  // for the real drivers.
  Clock clock_chip = Clock::kRv3028;
  std::uint8_t rtc_regs[256] = {};
  int rtc_transfers = 0;

  int too_early = 0;
  int i2c2_rule_breaks = 0;
  int dark_shared_bus = 0;
  int stale_shared_bus = 0;
};

void SimPort::init() noexcept {
  ++inits;
  if (side_ == Jumper::kOwn) {
    if (!b_.i2c2_pins_attached() || !b_.rail_on()) ++b_.i2c2_rule_breaks;
  } else if (b_.jumper != Jumper::kShared || b_.rail_on()) {
    b_.shared_stale = false;
  }
  running = true;
}

void SimPort::deinit() noexcept {
  ++deinits;
  if (side_ == Jumper::kOwn && !b_.i2c2_pins_attached()) ++b_.i2c2_rule_breaks;  // stop first, park after
  running = false;
}

bool SimPort::usable() {
  ++transfers;
  if (side_ == Jumper::kOwn) {
    if (!running || !b_.i2c2_pins_attached() || !b_.rail_on()) {
      ++b_.i2c2_rule_breaks;
      return false;
    }
    return true;
  }
  if (b_.jumper == Jumper::kShared && !b_.rail_on()) {
    ++b_.dark_shared_bus;
    return false;
  }
  if (b_.shared_stale) {
    ++b_.stale_shared_bus;
    return false;
  }
  return running;
}

bool SimPort::write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept {
  if (!usable()) return false;
  if (addr == Ssd1306::kAddr && b_.jumper == side_) return b_.module_write(d, n);
  if (side_ != Jumper::kShared || addr == 0U || addr != b_.rtc_addr() || n == 0U) return false;
  for (std::size_t i = 1; i < n; ++i) {
    const std::size_t reg = (d[0] + i - 1U) & 0xFFU;
    // The RX8900's flags: writing 0 clears one, writing 1 leaves it as it is.
    const bool flags = b_.clock_chip == Bench::Clock::kRx8900 && reg == Rx8900::kRegFlag;
    b_.rtc_regs[reg] = flags ? static_cast<std::uint8_t>(b_.rtc_regs[reg] & d[i]) : d[i];
  }
  ++b_.rtc_transfers;
  return true;
}

bool SimPort::read(std::uint8_t addr, std::uint8_t* out, std::size_t n) noexcept {
  if (!usable()) return false;
  if (addr == Ssd1306::kAddr && b_.jumper == side_ && b_.module_awake()) {
    for (std::size_t i = 0; i < n; ++i) out[i] = 0x40U;  // status: display off
    return true;
  }
  return false;
}

bool SimPort::write_read(std::uint8_t addr, const std::uint8_t* w, std::size_t wn, std::uint8_t* out,
                         std::size_t rn) noexcept {
  if (!usable()) return false;
  if (side_ != Jumper::kShared || addr == 0U || addr != b_.rtc_addr() || wn != 1U) return false;
  for (std::size_t i = 0; i < rn; ++i) out[i] = b_.rtc_regs[(w[0] + i) & 0xFFU];  // the RTC answers on I2C1
  ++b_.rtc_transfers;
  return true;
}

// What main() does around STOP2 to measure the time asleep.
bool rtc_read(Bench& b) {
  std::uint8_t t[4] = {};
  return b.shared.read_reg(knd::drv::Rv3028::kAddr, knd::drv::Rv3028::kRegUnix0, t, sizeof(t));
}

knd::ui::Screen screen(const char* title) {
  knd::ui::Screen s;
  s.set_title(title);
  s.add("line");
  return s;
}

// ------------------------------------------------------------------ board pin rules
void safe_state_leaves_the_oled_off() {
  sim::SimGpio gpio;
  // Whatever the pins were before (a warm start), the safe state parks them.
  gpio.configure(board::kOledEnN, PinMode::kOutputPushPull, 0);
  gpio.configure(board::kOledScl2, PinMode::kAltFunctionOpenDrain, board::kAfI2c2);
  gpio.configure(board::kOledSda2, PinMode::kAltFunctionOpenDrain, board::kAfI2c2);
  gpio.oled_park_violations = 0;

  board::apply_safe_pin_state(gpio);
  CHECK(gpio.state(board::kOledScl2).mode == PinMode::kAnalog);
  CHECK(gpio.state(board::kOledSda2).mode == PinMode::kAnalog);
  // PB0 HIGH: Q_OLED off, and no current through R_OLED_PU.
  CHECK(gpio.state(board::kOledEnN).mode == PinMode::kOutputPushPull);
  CHECK(gpio.state(board::kOledEnN).level);
}

void board_sequence_never_leaves_i2c2_pins_on_a_dead_rail() {
  sim::SimGpio gpio;
  board::apply_safe_pin_state(gpio);
  CHECK_EQ(gpio.oled_park_violations, 0);

  board::oled_power_on(gpio);
  CHECK(gpio.state(board::kOledEnN).mode == PinMode::kOutputPushPull);
  CHECK(!gpio.state(board::kOledEnN).level);
  CHECK(gpio.state(board::kOledScl2).mode == PinMode::kAnalog);  // not attached yet

  board::oled_bus_attach(gpio);
  CHECK(gpio.state(board::kOledScl2).mode == PinMode::kAltFunctionOpenDrain);
  CHECK(gpio.state(board::kOledSda2).mode == PinMode::kAltFunctionOpenDrain);
  CHECK_EQ(gpio.state(board::kOledScl2).af, board::kAfI2c2);
  CHECK_EQ(gpio.state(board::kOledSda2).af, board::kAfI2c2);

  board::oled_bus_park(gpio);
  CHECK(gpio.state(board::kOledScl2).mode == PinMode::kAnalog);
  CHECK(gpio.state(board::kOledSda2).mode == PinMode::kAnalog);
  CHECK(!gpio.state(board::kOledEnN).level);  // parking alone leaves the rail on

  board::oled_bus_attach(gpio);
  board::oled_power_off(gpio);  // parks first, then PB0 HIGH
  CHECK(gpio.state(board::kOledScl2).mode == PinMode::kAnalog);
  CHECK(gpio.state(board::kOledSda2).mode == PinMode::kAnalog);
  CHECK(gpio.state(board::kOledEnN).level);
  CHECK_EQ(gpio.oled_park_violations, 0);

  // The checker does catch the wrong order (rail off while I2C2 is attached).
  sim::SimGpio wrong;
  board::apply_safe_pin_state(wrong);
  board::oled_power_on(wrong);
  board::oled_bus_attach(wrong);
  wrong.write(board::kOledEnN, true);
  CHECK(wrong.oled_park_violations > 0);
}

// ------------------------------------------------------------------ OledPort
void finds_the_module_on_the_shared_bus() {
  Bench b(Jumper::kShared);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  CHECK(!port.powered());
  CHECK(port.bus() == OledPort::Bus::kNone);
  const std::uint32_t t0 = b.clock.now;

  CHECK(port.power_on());
  CHECK(port.powered());
  CHECK(port.bus() == OledPort::Bus::kShared);
  CHECK(b.rail_on());
  CHECK(b.clock.now - t0 >= board::kOledPowerUpMs);
  // The default position needs nothing from I2C2.
  CHECK_EQ(b.own.inits, 0);
  CHECK_EQ(b.own.transfers, 0);
  CHECK(!b.i2c2_pins_attached());

  // The display driver's traffic goes to I2C1.
  Ssd1306 oled(port);
  CHECK(oled.init());
  CHECK(b.module_lit);
  CHECK_EQ(b.module_frames, 1);
  CHECK_EQ(b.own.transfers, 0);
  CHECK_EQ(b.rule_breaks(), 0);
}

void finds_the_module_on_its_own_bus() {
  Bench b(Jumper::kOwn);
  OledPort port({b.gpio, b.clock, b.shared, b.own});

  CHECK(port.power_on());
  CHECK(port.bus() == OledPort::Bus::kOwn);
  CHECK(b.i2c2_pins_attached());
  CHECK(b.own.running);
  CHECK_EQ(b.own.inits, 1);

  // From here on nothing for the OLED goes out on the bus the RTC and the
  // secure element share.
  const int shared_before = b.shared.transfers;
  Ssd1306 oled(port);
  CHECK(oled.init());
  CHECK(b.module_lit);
  CHECK_EQ(b.module_frames, 1);
  CHECK_EQ(b.shared.transfers, shared_before);
  CHECK_EQ(b.rule_breaks(), 0);
}

void without_a_module_i2c2_is_parked_again_and_a_late_module_is_found() {
  Bench b(Jumper::kNoModule);
  OledPort port({b.gpio, b.clock, b.shared, b.own});

  CHECK(!port.power_on());
  CHECK(port.bus() == OledPort::Bus::kNone);
  CHECK(port.powered());  // the rail stays on for a module plugged in later
  CHECK(b.rail_on());
  CHECK(!b.i2c2_pins_attached());
  CHECK(!b.own.running);

  // No bus selected: the display driver's transfers fail without reaching a wire.
  const int shared_before = b.shared.transfers, own_before = b.own.transfers;
  Ssd1306 oled(port);
  CHECK(!oled.init());
  CHECK_EQ(b.shared.transfers, shared_before);
  CHECK_EQ(b.own.transfers, own_before);

  // Module plugged in with the shunts on the I2C2 side. The rail is already
  // up, so the retry does not wait again.
  b.jumper = Jumper::kOwn;
  b.clock.now += 1000U;
  const std::uint32_t t0 = b.clock.now;
  CHECK(port.power_on());
  CHECK_EQ(b.clock.now, t0);
  CHECK(port.bus() == OledPort::Bus::kOwn);
  CHECK(oled.init());
  CHECK_EQ(b.rule_breaks(), 0);
}

void without_a_module_the_search_is_not_repeated_at_loop_speed() {
  // The main loop asks for the display on every pass. With no module that
  // must not turn into attaching, starting, stopping and parking I2C2
  // thousands of times a second.
  Bench b(Jumper::kNoModule);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  CHECK(!port.power_on());
  CHECK_EQ(b.own.inits, 1);
  const int shared_before = b.shared.transfers;
  for (int i = 0; i < 100; ++i) CHECK(!port.power_on());
  CHECK_EQ(b.own.inits, 1);
  CHECK_EQ(b.shared.transfers, shared_before);

  b.clock.now += board::kOledRetryMs;
  CHECK(!port.power_on());
  CHECK_EQ(b.own.inits, 2);  // looked again

  // After a sleep the first power_on() looks at once.
  port.power_off();
  CHECK(!port.power_on());
  CHECK_EQ(b.own.inits, 3);
  CHECK_EQ(b.rule_breaks(), 0);
}

void moving_the_shunts_is_picked_up_by_the_next_power_on() {
  // Bench use: the shunts are moved to compare the two buses, possibly with
  // the Key running. power_on() checks that the module still answers where
  // it was found and looks again if it does not.
  Bench b(Jumper::kShared);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  CHECK(port.power_on());
  CHECK(port.bus() == OledPort::Bus::kShared);

  b.jumper = Jumper::kOwn;
  CHECK(port.power_on());
  CHECK(port.bus() == OledPort::Bus::kOwn);
  CHECK(b.i2c2_pins_attached());
  CHECK(b.own.running);

  b.jumper = Jumper::kShared;
  CHECK(port.power_on());
  CHECK(port.bus() == OledPort::Bus::kShared);
  CHECK(!b.i2c2_pins_attached());  // I2C2 stopped and parked again
  CHECK(!b.own.running);

  b.jumper = Jumper::kNoModule;    // module pulled out
  b.clock.now += 2000U;
  CHECK(!port.power_on());
  CHECK(port.bus() == OledPort::Bus::kNone);
  CHECK(!b.i2c2_pins_attached());
  CHECK_EQ(b.rule_breaks(), 0);
}

void power_off_on_its_own_bus_stops_i2c2_parks_the_pins_then_cuts_the_rail() {
  Bench b(Jumper::kOwn);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  CHECK(port.power_on());

  port.power_off();
  CHECK(!port.powered());
  CHECK(port.bus() == OledPort::Bus::kNone);
  CHECK(!b.own.running);
  CHECK_EQ(b.own.deinits, 1);
  CHECK(b.gpio.pins.state(board::kOledScl2).mode == PinMode::kAnalog);
  CHECK(b.gpio.pins.state(board::kOledSda2).mode == PinMode::kAnalog);
  CHECK(b.gpio.pins.state(board::kOledEnN).level);  // PB0 HIGH
  CHECK(!b.rail_on());
  // Order: deinit while the pins were still attached (i2c2_rule_breaks), pins
  // Analog before PB0 went HIGH (oled_park_violations).
  CHECK_EQ(b.rule_breaks(), 0);

  // Off means off: transfers fail and reach no wire.
  const int shared_before = b.shared.transfers, own_before = b.own.transfers;
  Ssd1306 oled(port);
  CHECK(!oled.set_on(false));
  CHECK_EQ(b.shared.transfers, shared_before);
  CHECK_EQ(b.own.transfers, own_before);
  CHECK_EQ(b.rule_breaks(), 0);
}

void power_off_on_the_shared_bus_leaves_i2c1_alone() {
  Bench b(Jumper::kShared);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  CHECK(port.power_on());

  port.power_off();
  CHECK(!b.rail_on());
  CHECK(b.gpio.pins.state(board::kOledEnN).level);
  // I2C1 keeps running for the RTC and the ATECC608B: never stopped, pins untouched.
  CHECK_EQ(b.shared.deinits, 0);
  CHECK(b.shared.running);
  CHECK(b.gpio.pins.state(board::kI2cScl).mode == PinMode::kAltFunction);
  CHECK(b.gpio.pins.state(board::kI2cSda).mode == PinMode::kAltFunction);
  CHECK_EQ(b.own.deinits, 0);
  CHECK_EQ(b.rule_breaks(), 0);
}

void after_sleep_the_rail_is_back_before_i2c1_is_used() {
  Bench b(Jumper::kShared);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  CHECK(port.power_on());
  CHECK(rtc_read(b));  // t0, while the module still has power

  port.power_off();    // STOP2 with PB0 HIGH
  b.clock.now += 60000U;
  const int inits_before = b.shared.inits;
  const std::uint32_t t0 = b.clock.now;
  CHECK(port.power_on());
  CHECK(b.clock.now - t0 >= board::kOledPowerUpMs);
  CHECK(port.bus() == OledPort::Bus::kShared);
  CHECK_EQ(b.shared.inits, inits_before + 1);  // I2C1 restarted after the rail came back

  CHECK(rtc_read(b));  // t1: the read that feeds the auto-lock timer
  CHECK_EQ(b.dark_shared_bus, 0);
  CHECK_EQ(b.stale_shared_bus, 0);
  CHECK_EQ(b.rule_breaks(), 0);
}

void at_boot_the_oled_supply_is_up_before_the_rtc_is_asked(Jumper where) {
  // After reset PB0 is HIGH (safe state), so the module has no supply. On the
  // shared bus it can hold SDA/SCL then, and the RTC would not answer.
  Bench b(where);
  CHECK(!b.rail_on());
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  Ssd1306 oled(port);
  knd::stm32::KeyDisplay display(port, oled);
  RtcChip rtc(b.shared, RtcChip::Board::kKey);

  const knd::stm32::BootChips chips = knd::stm32::start_display_and_rtc(display, rtc);
  CHECK(chips.oled_ok);
  CHECK(b.rail_on());
  CHECK(chips.rtc_ok);
  CHECK(chips.rtc_kind == RtcChip::Kind::kRv3028);
  CHECK(chips.rtc_wrote);  // a blank RTC gets the Key configuration
  CHECK(b.rtc_transfers > 0);
  CHECK_EQ(b.dark_shared_bus, 0);
  CHECK_EQ(b.rule_breaks(), 0);
}

void at_boot_an_rx8900_adapter_is_found_and_set_up(Jumper where) {
  // The adapter board on the U11 pads answers at 0x32, not 0x52. Same rule
  // for the bus: OLED supply first.
  Bench b(where);
  b.fit(Bench::Clock::kRx8900);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  Ssd1306 oled(port);
  knd::stm32::KeyDisplay display(port, oled);
  RtcChip rtc(b.shared, RtcChip::Board::kKey);

  const knd::stm32::BootChips chips = knd::stm32::start_display_and_rtc(display, rtc);
  CHECK(chips.oled_ok);
  CHECK(chips.rtc_ok);
  CHECK(chips.rtc_kind == RtcChip::Kind::kRx8900);
  CHECK(chips.rtc_wrote);
  CHECK_EQ(b.rtc_regs[Rx8900::kRegBackup], Rx8900::kKeyBackup);
  CHECK((b.rtc_regs[Rx8900::kRegFlag] & Rx8900::kFlagVlf) == 0U);  // calendar started
  CHECK_EQ(b.dark_shared_bus, 0);
  CHECK_EQ(b.rule_breaks(), 0);
}

void at_boot_with_no_clock_chip_the_key_knows() {
  Bench b(Jumper::kOwn);
  b.fit(Bench::Clock::kNone);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  Ssd1306 oled(port);
  knd::stm32::KeyDisplay display(port, oled);
  RtcChip rtc(b.shared, RtcChip::Board::kKey);

  const knd::stm32::BootChips chips = knd::stm32::start_display_and_rtc(display, rtc);
  CHECK(chips.oled_ok);
  CHECK(!chips.rtc_ok);
  CHECK(chips.rtc_kind == RtcChip::Kind::kNone);
  knd::stm32::RtcClock clock(rtc);
  std::uint64_t t = 0;
  CHECK(!clock.now(t));
  CHECK(!clock.set(1797664365ULL));
  CHECK_EQ(clock.seconds(), 0U);
  CHECK_EQ(b.rule_breaks(), 0);
}

// ------------------------------------------------------------------ RtcClock (devices.cpp)
void key_clock_is_unknown_until_it_is_set(Bench::Clock chip) {
  Bench b(Jumper::kNoModule);
  b.fit(chip);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  Ssd1306 oled(port);
  knd::stm32::KeyDisplay display(port, oled);
  RtcChip rtc(b.shared, RtcChip::Board::kKey);
  CHECK(knd::stm32::start_display_and_rtc(display, rtc).rtc_ok);
  knd::stm32::RtcClock clock(rtc);

  // A chip that just got its supply: no UTC (no TOTP codes, "DOCK FIRST").
  std::uint64_t t = 0;
  CHECK(!clock.now(t));
  // The Dock sets it at a check-in.
  CHECK(clock.set(1797664365ULL));  // 2026-12-19 07:12:45
  CHECK(clock.now(t));
  CHECK_EQ(t, 1797664365ULL);
  CHECK_EQ(clock.seconds(), 1797664365U);
  // A time no chip here can hold is refused, and the old one stays.
  CHECK(!clock.set(0x100000000ULL));
  CHECK(clock.now(t));
  CHECK_EQ(t, 1797664365ULL);
}

void key_clock_counts_seconds_before_the_time_is_set(Bench::Clock chip) {
  // main() measures the time asleep with seconds(). That has to work on a
  // Key whose clock was never set: 0 would mean "the RTC can't be read", and
  // the Key would lock at every wake.
  Bench b(Jumper::kNoModule);
  b.fit(chip);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  Ssd1306 oled(port);
  knd::stm32::KeyDisplay display(port, oled);
  RtcChip rtc(b.shared, RtcChip::Board::kKey);
  CHECK(knd::stm32::start_display_and_rtc(display, rtc).rtc_ok);
  knd::stm32::RtcClock clock(rtc);
  std::uint64_t t = 0;
  CHECK(!clock.now(t));
  if (chip == Bench::Clock::kRx8900) {
    CHECK_EQ(clock.seconds(), Rx8900::kUnixMin);  // counting from 2000-01-01
  } else {
    b.rtc_regs[Rv3028::kRegUnix0] = 42U;           // the RV-3028 counts up from 0
    CHECK_EQ(clock.seconds(), 42U);
  }
}

void at_boot_without_a_module_the_rtc_is_still_configured() {
  Bench b(Jumper::kNoModule);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  Ssd1306 oled(port);
  knd::stm32::KeyDisplay display(port, oled);
  RtcChip rtc(b.shared, RtcChip::Board::kKey);

  const knd::stm32::BootChips chips = knd::stm32::start_display_and_rtc(display, rtc);
  CHECK(!chips.oled_ok);
  CHECK(chips.rtc_ok);
  CHECK_EQ(b.rule_breaks(), 0);
}

void after_sleep_the_own_bus_is_attached_again() {
  Bench b(Jumper::kOwn);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  CHECK(port.power_on());
  port.power_off();
  b.clock.now += 60000U;

  CHECK(port.power_on());
  CHECK(port.bus() == OledPort::Bus::kOwn);
  CHECK(b.i2c2_pins_attached());
  CHECK_EQ(b.own.inits, 2);
  Ssd1306 oled(port);
  CHECK(oled.init());
  CHECK_EQ(b.rule_breaks(), 0);
}

// ------------------------------------------------------------------ KeyDisplay (devices.cpp)
void display_comes_back_after_sleep(Jumper where) {
  Bench b(where);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  Ssd1306 oled(port);
  knd::stm32::KeyDisplay display(port, oled);

  CHECK(display.init());
  display.show(screen("ONE"), true);
  CHECK(b.module_lit);
  CHECK_EQ(b.module_frames, 2);  // blank frame from init, then the screen

  // Idle: the app turns the display off, then the Key goes to STOP2.
  display.show(screen("ONE"), false);
  CHECK(!b.module_lit);
  display.suspend();
  CHECK(!b.rail_on());
  CHECK(b.gpio.pins.state(board::kOledEnN).level);  // PB0 HIGH for the whole sleep
  CHECK(b.gpio.pins.state(board::kOledScl2).mode == PinMode::kAnalog);
  CHECK(b.gpio.pins.state(board::kOledSda2).mode == PinMode::kAnalog);
  CHECK_EQ(b.module_power_cuts, 1);

  // Wake by a button that is not held long enough: display stays off. The
  // module gets its supply back (I2C1 must be usable), but no init, no frame.
  b.clock.now += 5000U;
  display.resume();
  CHECK(b.rail_on());
  CHECK(rtc_read(b));
  display.show(screen("ONE"), false);
  CHECK(b.module_cmds.empty());
  CHECK_EQ(b.module_frames, 0);
  display.suspend();

  // Real wake: the same screen as before has to be drawn again, because the
  // module lost its memory with its supply.
  b.clock.now += 5000U;
  display.resume();
  display.show(screen("ONE"), true);
  CHECK(b.module_lit);
  CHECK_EQ(b.module_frames, 2);
  CHECK_EQ(b.module_power_cuts, 2);
  CHECK_EQ(b.rule_breaks(), 0);
}

void display_sleeps_the_module_when_jp_koled_keeps_it_powered() {
  // Bring-up O3 case (a): JP_KOLED closed, so PB0 does not switch the module.
  // It must be told to sleep (display off, charge pump off) before STOP2.
  Bench b(Jumper::kShared, true);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  Ssd1306 oled(port);
  knd::stm32::KeyDisplay display(port, oled);
  CHECK(display.init());
  display.show(screen("ONE"), true);
  CHECK(b.module_lit);

  display.suspend();  // without a show(.., false) first
  CHECK(!b.module_lit);
  const std::size_t n = b.module_cmds.size();
  CHECK(n >= 3U && b.module_cmds[n - 3U] == 0xAEU && b.module_cmds[n - 2U] == 0x8DU && b.module_cmds[n - 1U] == 0x10U);
  CHECK(b.gpio.pins.state(board::kOledEnN).level);  // PB0 HIGH all the same: no current in R_OLED_PU
  CHECK_EQ(b.module_power_cuts, 0);

  display.resume();
  display.show(screen("TWO"), true);
  CHECK(b.module_lit);
  CHECK_EQ(b.rule_breaks(), 0);
}

// A password shown in the new-password preview must not stay in RAM once the
// display is off: not as text, and not as the picture made from it.
bool holds(const knd::stm32::KeyDisplay& d, const void* what, std::size_t len) {
  const auto* p = reinterpret_cast<const unsigned char*>(&d);
  for (std::size_t i = 0; i + len <= sizeof(d); ++i) {
    if (std::memcmp(p + i, what, len) == 0) return true;
  }
  return false;
}

void display_forgets_the_picture_when_it_goes_off(bool by_suspend, bool panel_fails) {
  Bench b(Jumper::kOwn);
  OledPort port({b.gpio, b.clock, b.shared, b.own});
  Ssd1306 oled(port);
  knd::stm32::KeyDisplay display(port, oled);
  CHECK(display.init());

  const char secret[] = "xK7#mQ2v";
  const knd::ui::Screen s = screen(secret);
  knd::ui::Framebuffer fb;
  knd::ui::render(s, fb);
  // The densest 32 bytes of the picture, as a fingerprint of it.
  std::size_t at = 0;
  int best = -1;
  for (std::size_t i = 0; i + 32U <= knd::ui::kPanelBytes; ++i) {
    int n = 0;
    for (std::size_t j = 0; j < 32U; ++j) n += fb.panel()[i + j] != 0U ? 1 : 0;
    if (n > best) { best = n; at = i; }
  }
  CHECK(best >= 8);

  if (panel_fails) b.fail_data = true;  // drawn in RAM, but the panel did not take it
  display.show(s, true);
  CHECK(holds(display, secret, sizeof(secret) - 1U));
  CHECK(holds(display, fb.panel() + at, 32U));

  if (by_suspend) display.suspend();
  else display.show(s, false);  // main() still hands over the app's screen
  CHECK(!holds(display, secret, sizeof(secret) - 1U));
  CHECK(!holds(display, fb.panel() + at, 32U));
  b.fail_data = false;

  // The same screen again: it has to be drawn anew, not taken for "no change".
  if (by_suspend) display.resume();
  const int frames = b.module_frames;
  display.show(s, true);
  CHECK(b.module_lit);
  CHECK(b.module_frames > frames);
  CHECK_EQ(b.rule_breaks(), 0);
}

}  // namespace

int main() {
  safe_state_leaves_the_oled_off();
  board_sequence_never_leaves_i2c2_pins_on_a_dead_rail();
  finds_the_module_on_the_shared_bus();
  finds_the_module_on_its_own_bus();
  without_a_module_i2c2_is_parked_again_and_a_late_module_is_found();
  without_a_module_the_search_is_not_repeated_at_loop_speed();
  moving_the_shunts_is_picked_up_by_the_next_power_on();
  power_off_on_its_own_bus_stops_i2c2_parks_the_pins_then_cuts_the_rail();
  power_off_on_the_shared_bus_leaves_i2c1_alone();
  after_sleep_the_rail_is_back_before_i2c1_is_used();
  at_boot_the_oled_supply_is_up_before_the_rtc_is_asked(Jumper::kShared);
  at_boot_the_oled_supply_is_up_before_the_rtc_is_asked(Jumper::kOwn);
  at_boot_without_a_module_the_rtc_is_still_configured();
  at_boot_an_rx8900_adapter_is_found_and_set_up(Jumper::kShared);
  at_boot_an_rx8900_adapter_is_found_and_set_up(Jumper::kOwn);
  at_boot_with_no_clock_chip_the_key_knows();
  key_clock_is_unknown_until_it_is_set(Bench::Clock::kRv3028);
  key_clock_is_unknown_until_it_is_set(Bench::Clock::kRx8900);
  key_clock_counts_seconds_before_the_time_is_set(Bench::Clock::kRv3028);
  key_clock_counts_seconds_before_the_time_is_set(Bench::Clock::kRx8900);
  after_sleep_the_own_bus_is_attached_again();
  display_comes_back_after_sleep(Jumper::kShared);
  display_comes_back_after_sleep(Jumper::kOwn);
  display_sleeps_the_module_when_jp_koled_keeps_it_powered();
  for (const bool by_suspend : {false, true}) {
    display_forgets_the_picture_when_it_goes_off(by_suspend, false);
    display_forgets_the_picture_when_it_goes_off(by_suspend, true);
  }
  return check::finish("vault_test_key_oled");
}
