#pragma once
// U1 STM32L431CCT6 pin map for the Rev A Dev Board.
// Source: docs/pin_connections_netlist.md §A3 (authoritative Rev A truth), cross-
// checked against the global labels in hardware/dev_board/key_vault_optics.kicad_sch.
//
// NOTE: docs/hardware_architecture.md §5.1 also lists PB5 = OLED reset. Rev A has
// no OLED reset net (no label in the schematic, not in the netlist), so it is not
// mapped here. The SSD1306 module on J_KOLED resets itself at power-on.

#include "knd/vault/hal.hpp"

namespace knd::board {

using hal::PinId;
using hal::Port;

// --- 1-way Vault -> Comms link (security invariants 1 & 2)
inline constexpr PinId kVaultTx      {Port::A, 9};   // USART1_TX (AF7) -> 100R -> U9 A; GPIO LOW when COMMS_EN=0
inline constexpr PinId kCommsEn      {Port::B, 1};   // U7 ON (COMMS_3V3), 100k PD
inline constexpr PinId kUsbEn        {Port::B, 2};   // U8 ON (COMMS_VBUS) + Q3 -> U10 OE#, 100k PD
inline constexpr PinId kVbusSense    {Port::A, 5};   // 100k/100k divider from post-OVP USB_5V

// --- Power
inline constexpr PinId kAaaAdc       {Port::A, 6};   // ADC1_IN11 via 10k R_ADC + 100n; >= 1050 mV before flash writes

// --- Buttons (active LOW, internal pull-up, 1k ESD series + 100n)
inline constexpr PinId kBtnUp        {Port::A, 0};   // WKUP1. All three wake the Key from STOP2
inline constexpr PinId kBtnSel       {Port::A, 1};   // through their EXTI lines (kStop2WakeFalling
inline constexpr PinId kBtnDn        {Port::A, 4};   // below); STOP2 needs no WKUP pin for that.

// --- Trusted I2C1 bus: SSD1306 0x3C, RV-3028-C7 0x52, ATECC608B 0x60
inline constexpr PinId kI2cScl       {Port::B, 6};   // I2C1_SCL (AF4), 4.7k PU
inline constexpr PinId kI2cSda       {Port::B, 7};   // I2C1_SDA (AF4), 4.7k PU

// --- Clock / status
inline constexpr PinId kRtcClkout    {Port::C, 14};  // OSC32_IN bypass from RV-3028 CLKOUT (optional)
inline constexpr PinId kVaultLedN    {Port::B, 12};  // active-LOW status LED

// --- Key OLED power and bus, modular dev board only (#17 carrier). None of
// these pins is connected on Rev A, so driving them is harmless there.
// PB0 = OLED_EN_N, gate of Q_OLED (AO3401A, 100k pull-up R_OLED_PU), which
// switches the OLED's supply KOLED_VCC unless JP_KOLED is bridged. LOW = OLED
// powered. While PB0 is LOW, R_OLED_PU alone draws ~33 uA, so PB0 is HIGH
// whenever the OLED is not needed, and always in STOP2.
inline constexpr PinId kOledEnN      {Port::B, 0};
// JP_OI2C (2x3 selector, v2 fix list 2026-12-18) puts the module either on
// the shared I2C1 bus above (shunts on pins 1-3 and 2-4, the default) or on
// its own bus I2C2 (shunts on 3-5 and 4-6). The I2C2 pull-ups R_OI2C1/2
// (4.7k) go to KOLED_VCC, not VAULT_3V3: both pins MUST be Analog whenever
// PB0 is HIGH, or they sit as inputs on a rail that is at 0 V.
inline constexpr PinId kOledScl2     {Port::B, 13};  // I2C2_SCL (AF4)
inline constexpr PinId kOledSda2     {Port::B, 14};  // I2C2_SDA (AF4)
// KOLED_VCC rise plus the module's own reset RC, before the first I2C byte.
// ASSUMPTION until bring-up V12 measures it.
inline constexpr std::uint32_t kOledPowerUpMs = 50U;
// With no module in the socket, how often the firmware looks for one.
inline constexpr std::uint32_t kOledRetryMs = 500U;

// --- Dock / optical (security invariant 5)
inline constexpr PinId kHallDockN    {Port::A, 7};   // DRV5032 OUT, LOW when seated on Dock (also gates Q4 -> IR_PWR)
inline constexpr PinId kIrRxEnN      {Port::B, 10};  // Q5 gate; MUST be open-drain (never drive HIGH)
inline constexpr PinId kIrTx         {Port::A, 2};   // USART2_TX (AF7), TXINV=1 -> idle LOW = LED off
inline constexpr PinId kIrRx         {Port::A, 3};   // USART2_RX (AF7); MUST be Analog when IR_RX_PWR = 0 V

// --- STOP2 wake (stm32::enter_stop2). Every button wakes the Key (Roshan,
// 2026-12-19: Down as well). All of these pins are on port A, and a pin's
// EXTI line has the pin's own number.
constexpr std::uint32_t exti_line(PinId p) noexcept { return 1U << p.pin; }
// Falling edge: a button press, the Key seated on the Dock, USB unplugged.
inline constexpr std::uint32_t kStop2WakeFalling =
    exti_line(kBtnUp) | exti_line(kBtnSel) | exti_line(kBtnDn) | exti_line(kHallDockN) | exti_line(kVbusSense);
// Rising edge: the Key lifted off the Dock, USB plugged in.
inline constexpr std::uint32_t kStop2WakeRising = exti_line(kHallDockN) | exti_line(kVbusSense);


// --- Clock alarm wake (Roshan, 2026-12-19: in the firmware, but switched off
// until a clock chip is fitted and tested).
// PC13 takes the clock chip's INT pin (open-drain, active LOW; the STM32's
// own pull-up is used). It is one of the chip's WKUP pins (WKUP2), its EXTI
// line (13) is free, and the carrier does not use it.
// NOT WIRED on the v2 carrier: pad 2 of U11 (RV-3028 INT) goes nowhere, and
// the PCF8563 adapter does not bring its INT (chip pin 3) out to a hole. It
// takes one wire from the clock's INT to pin 1 of the STM32 board's left
// header (J1 pin 1 = carrier socket J_U1L pin 1).
// While the switch is off, PC13 stays Analog and nothing listens to it. The
// bring-up shell switches it on for one sleep by itself (`rtc alarm <s>`).
inline constexpr PinId kRtcIntN      {Port::C, 13};
inline constexpr bool kRtcAlarmWake = false;
constexpr std::uint32_t stop2_wake_falling(bool rtc_alarm) noexcept {
  return kStop2WakeFalling | (rtc_alarm ? exti_line(kRtcIntN) : 0U);
}

// --- Debug
inline constexpr PinId kSwdio        {Port::A, 13};
inline constexpr PinId kSwclk        {Port::A, 14};

// Alternate-function numbers (STM32L431 datasheet DS11453 Table 17).
inline constexpr std::uint8_t kAfUsart1 = 7U;
inline constexpr std::uint8_t kAfUsart2 = 7U;
inline constexpr std::uint8_t kAfI2c1   = 4U;
inline constexpr std::uint8_t kAfI2c2   = 4U;

// Applies the safe power-on pin state. Called first thing after reset, before
// any peripheral is enabled. Order matters:
//   1. PA9 GPIO LOW before anything can raise COMMS_EN (invariant 2).
//   2. COMMS_EN / USB_EN driven LOW (the 100k pull-downs already hold them low).
//   3. PB10 open-drain released (Hi-Z) so it can never back-power IR_PWR.
//   4. PA3 Analog because IR_RX_PWR is 0 V until docked AND IR_RX_EN_N is pulled low.
//   5. OLED off: PB13/PB14 Analog, then PB0 HIGH. vault::OledPort switches it on.
void apply_safe_pin_state(hal::IGpio& gpio) noexcept;

// Key OLED supply and its own I2C2 pins. vault::OledPort calls these in the
// right order together with the I2C peripherals; use that, not these, unless
// you only need the pins (enter_stop2() does).
//   on:     PB0 LOW. Wait kOledPowerUpMs before the first transfer.
//   attach: PB13/PB14 to I2C2 (AF4, open-drain). Only while PB0 is LOW.
//   park:   PB13/PB14 back to Analog.
//   off:    park FIRST, then PB0 HIGH.
void oled_power_on(hal::IGpio& gpio) noexcept;
void oled_bus_attach(hal::IGpio& gpio) noexcept;
void oled_bus_park(hal::IGpio& gpio) noexcept;
void oled_power_off(hal::IGpio& gpio) noexcept;

// Enable / disable the Key's IR receiver (Restore and Check-in flows only).
// Enabling requires HALL_DOCK_N == LOW (docked) or it returns false.
// Disable puts PA3 back to Analog BEFORE releasing PB10.
[[nodiscard]] bool ir_rx_enable(hal::IGpio& gpio) noexcept;
void ir_rx_disable(hal::IGpio& gpio) noexcept;

}  // namespace knd::board
