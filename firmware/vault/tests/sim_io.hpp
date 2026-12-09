#pragma once
// Host GPIO / UART / clock doubles that check security invariant 2 on every
// pin change: whenever COMMS_EN is LOW, PA9 must be a push-pull GPIO driving LOW.
#include <cstdint>
#include <map>
#include <vector>

#include "knd/vault/board_rev_a.hpp"
#include "knd/vault/hal.hpp"

namespace sim {

struct PinState {
  knd::hal::PinMode mode = knd::hal::PinMode::kAnalog;  // STM32L4 reset state
  bool level = false;
  std::uint8_t af = 0;
};

class SimGpio final : public knd::hal::IGpio {
 public:
  void configure(knd::hal::PinId pin, knd::hal::PinMode mode, std::uint8_t af) noexcept override {
    auto& p = pins[key(pin)];
    p.mode = mode;
    p.af = af;
    check();
  }
  void write(knd::hal::PinId pin, bool level) noexcept override {
    pins[key(pin)].level = level;
    check();
  }
  bool read(knd::hal::PinId pin) noexcept override { return inputs[key(pin)]; }

  PinState& state(knd::hal::PinId pin) { return pins[key(pin)]; }
  static int key(knd::hal::PinId p) { return static_cast<int>(p.port) * 16 + p.pin; }

  // Invariant 2 checker: COMMS_EN low => PA9 push-pull GPIO driving LOW.
  // Also: PB10 is never a push-pull output (it must not drive IR_RX_EN_N HIGH).
  void check() {
    const auto& en = pins[key(knd::board::kCommsEn)];
    const auto& tx = pins[key(knd::board::kVaultTx)];
    const bool comms_on = en.mode == knd::hal::PinMode::kOutputPushPull && en.level;
    if (!comms_on && armed) {
      const bool tx_low = tx.mode == knd::hal::PinMode::kOutputPushPull && !tx.level;
      if (!tx_low) ++invariant2_violations;
    }
    const auto& ir = pins[key(knd::board::kIrRxEnN)];
    if (ir.mode == knd::hal::PinMode::kOutputPushPull) ++pb10_violations;
    if (comms_on) ++comms_on_events;
  }

  std::map<int, PinState> pins;
  std::map<int, bool> inputs;
  bool armed = false;  // enable after apply_safe_pin_state()
  int invariant2_violations = 0;
  int pb10_violations = 0;
  int comms_on_events = 0;
};

class SimClock final : public knd::hal::IClock {
 public:
  std::uint32_t now_ms() noexcept override { return now; }
  void delay_ms(std::uint32_t ms) noexcept override { now += ms; }
  std::uint32_t now = 1000;
};

class SimUart final : public knd::hal::IUartTx {
 public:
  explicit SimUart(SimClock& c, SimGpio& g) : clock(c), gpio(g) {}
  void write(const std::uint8_t* d, std::size_t n) noexcept override {
    const auto& tx = gpio.state(knd::board::kVaultTx);
    if (tx.mode != knd::hal::PinMode::kAltFunction) ++bytes_without_af;
    for (std::size_t i = 0; i < n; ++i) {
      bytes.push_back(d[i]);
      times.push_back(clock.now);
    }
    clock.now += static_cast<std::uint32_t>((n * 10U * 1000U) / 115200U);  // wire time
  }
  void flush() noexcept override {}
  SimClock& clock;
  SimGpio& gpio;
  std::vector<std::uint8_t> bytes;
  std::vector<std::uint32_t> times;
  int bytes_without_af = 0;
};

}  // namespace sim
