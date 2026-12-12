#pragma once
// RP2040 (U101) pin map for the Rev A Dev Board Dock half, from
// docs/pin_connections_netlist.md §B2 (authoritative), plus the button
// decoder that turns the two Dock buttons into UI events.

#include <cstdint>

#include "knd/dock/dock_app.hpp"

namespace knd::dock::board {

inline constexpr unsigned kPinIrTx = 0;        // UART0_TX, DOCK_IR_TX_G (output inverted: idle = LED off)
inline constexpr unsigned kPinIrRx = 1;        // UART0_RX, DOCK_IR_RX_CMP (TLV3201, non-inverted)
inline constexpr unsigned kPinI2cSda = 4;      // I2C0: J_DOLED 0x3C, U104 RV-3028-C7 0x52
inline constexpr unsigned kPinI2cScl = 5;
inline constexpr unsigned kPinSdSck = 10;      // SPI1
inline constexpr unsigned kPinSdMosi = 11;
inline constexpr unsigned kPinSdMiso = 12;
inline constexpr unsigned kPinSdCs = 13;
inline constexpr unsigned kPinSdCardDetectN = 14;  // low = card in (internal pull-up)
inline constexpr unsigned kPinBtnRestore = 15;     // SW_RST, active low (internal pull-up)
inline constexpr unsigned kPinBtnUsbMsc = 16;      // SW_MSC, active low (internal pull-up)
#if defined(KND_DOCK_PICO)
// Modular dev board (#17): a stock Raspberry Pi Pico in the carrier's 40-pin
// socket. Same GPIOs as Rev A except the carrier's LED_D, which moved to GP17
// because the Pico's own LED (active HIGH) sits on GP25.
inline constexpr unsigned kPinLedN = 17;           // carrier LED_D cathode, active low
inline constexpr unsigned kPinPicoLed = 25;        // Pico on-board LED, active HIGH
#else
inline constexpr unsigned kPinLedN = 25;           // LED_D cathode, active low
#endif
inline constexpr std::uint32_t kIrBaud = 9600U;
inline constexpr std::uint8_t kI2cAddrOled = 0x3CU;
inline constexpr std::uint8_t kI2cAddrRtc = 0x52U;

// Rev A Dev Board has only two buttons (SW_RST, SW_MSC), mapped as:
//   RESTORE short press  -> kNext    (open Restore menu / next snapshot)
//   RESTORE hold >= 1 s  -> kConfirm (start Restore, accept a prompt)
//   USB_MSC short press  -> kCancel  (back / decline a prompt)
// The final Dock uses a joystick / 5-way pad instead (JoystickDecoder below).
// The optional read-only USB MSC mode (#10) isn't implemented yet.
class ButtonDecoder {
 public:
  static constexpr std::uint32_t kDebounceMs = 30U;
  static constexpr std::uint32_t kHoldMs = 1000U;

  // Call every few ms with the debounced-or-raw pin levels (true = pressed).
  // Returns true and sets `ev` when a UI event fires.
  bool update(bool restore_pressed, bool msc_pressed, std::uint32_t now_ms, UiEvent& ev) noexcept;

 private:
  struct Btn {
    bool stable = false;
    bool raw = false;
    std::uint32_t changed_ms = 0;
    std::uint32_t down_ms = 0;
    bool hold_fired = false;
  };
  // Returns +1 on press edge, -1 on release edge, 0 otherwise.
  static int debounce(Btn& b, bool raw, std::uint32_t now_ms) noexcept;
  Btn restore_;
  Btn msc_;
};

// Final Dock navigation: joystick / 5-way pad (Roshan, 2026-12-10; the Dock
// has room for it, unlike the Key). Part and GPIOs are not chosen yet (#13).
//   up -> kPrev, down -> kNext, center or right -> kConfirm, left -> kCancel
// One event per debounced press; holding gives no repeat.
class JoystickDecoder {
 public:
  static constexpr std::uint32_t kDebounceMs = 30U;
  struct Inputs {
    bool up, down, left, right, center;  // true = pressed
  };
  bool update(const Inputs& in, std::uint32_t now_ms, UiEvent& ev) noexcept;

 private:
  struct Line {
    bool stable = false;
    bool raw = false;
    std::uint32_t changed_ms = 0;
  };
  static bool pressed_edge(Line& l, bool raw, std::uint32_t now_ms) noexcept;
  Line up_, down_, left_, right_, center_;
};

}  // namespace knd::dock::board
