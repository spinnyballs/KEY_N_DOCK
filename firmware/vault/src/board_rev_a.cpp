#include "knd/vault/board_rev_a.hpp"

namespace knd::board {

void apply_safe_pin_state(hal::IGpio& gpio) noexcept {
  // 1. Invariant 2: PA9 is a GPIO driving LOW before COMMS_EN can ever be HIGH.
  gpio.write(kVaultTx, false);
  gpio.configure(kVaultTx, hal::PinMode::kOutputPushPull);
  gpio.write(kVaultTx, false);

  // 2. Comms rails off (external 100k pull-downs already hold these low at reset).
  gpio.write(kCommsEn, false);
  gpio.configure(kCommsEn, hal::PinMode::kOutputPushPull);
  gpio.write(kUsbEn, false);
  gpio.configure(kUsbEn, hal::PinMode::kOutputPushPull);

  // 3. PB10 open-drain and released: Hi-Z, so it can never back-power IR_PWR.
  gpio.write(kIrRxEnN, true);
  gpio.configure(kIrRxEnN, hal::PinMode::kOutputOpenDrain);
  gpio.write(kIrRxEnN, true);

  // 4. IR receiver input Analog while IR_RX_PWR = 0 V; IR TX parked LOW (LED off).
  gpio.configure(kIrRx, hal::PinMode::kAnalog);
  gpio.write(kIrTx, false);
  gpio.configure(kIrTx, hal::PinMode::kOutputPushPull);
  gpio.write(kIrTx, false);

  // Inputs.
  gpio.configure(kBtnUp, hal::PinMode::kInputPullUp);
  gpio.configure(kBtnSel, hal::PinMode::kInputPullUp);
  gpio.configure(kBtnDn, hal::PinMode::kInputPullUp);
  gpio.configure(kHallDockN, hal::PinMode::kInputNoPull);  // external 100k PU
  gpio.configure(kVbusSense, hal::PinMode::kInputNoPull);  // external divider
  gpio.configure(kAaaAdc, hal::PinMode::kAnalog);

  // Status LED off (active LOW).
  gpio.write(kVaultLedN, true);
  gpio.configure(kVaultLedN, hal::PinMode::kOutputPushPull);

  // OLED power on (modular carrier Q_OLED; no-op on Rev A).
  gpio.write(kOledEnN, false);
  gpio.configure(kOledEnN, hal::PinMode::kOutputPushPull);
  gpio.write(kOledEnN, false);

  // I2C1 (external 4.7k pull-ups).
  gpio.configure(kI2cScl, hal::PinMode::kAltFunction, kAfI2c1);
  gpio.configure(kI2cSda, hal::PinMode::kAltFunction, kAfI2c1);
}

bool ir_rx_enable(hal::IGpio& gpio) noexcept {
  if (gpio.read(kHallDockN)) {
    return false;  // not docked: IR_PWR is physically cut, keep receiver off
  }
  gpio.write(kIrRxEnN, false);  // open-drain pulls Q5 gate LOW -> IR_RX_PWR on
  gpio.configure(kIrRx, hal::PinMode::kAltFunction, kAfUsart2);
  return true;
}

void ir_rx_disable(hal::IGpio& gpio) noexcept {
  gpio.configure(kIrRx, hal::PinMode::kAnalog);  // first: no input buffer on a dying rail
  gpio.write(kIrRxEnN, true);                    // then release (Hi-Z) -> Q5 off
}

}  // namespace knd::board
