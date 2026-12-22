#pragma once
// The clock chip that is actually fitted: the RV-3028-C7 (0x52) or the RX8900
// (0x32). The modular carrier has pads for the RV-3028 and takes the RX8900 on
// the small adapter board; the final Key has an RX8900; the final Dock has
// places for both, one of them fitted. One firmware image runs on all of them.
//
// begin() looks for the RV-3028 first (by its ID register), then for an
// RX8900 (an answer at 0x32), and gives the chip found the settings for this
// board:
//   RV-3028: Rv3028::kKeyConfig or kDockConfig (the Dock never charges its
//            CR2032) in the chip's EEPROM, written only when they differ.
//   RX8900:  Rx8900::ensure_config() with kKeyBackup or kDockBackup.
// If no chip answered yet (at boot an unpowered OLED can hold the bus), the
// other calls look again, so the clock works as soon as the chip answers. The
// same goes for an RX8900 whose oscillator was still starting (up to 3 s
// after its supply came on). Once its settings are in, a chip that loses its
// supply stays "failed" until the next begin().
//
// Whatever the chip, the meaning is the same:
//   read_unix()  seconds that count up. Real UTC only once the time was set.
//   power_lost() true from a loss of supply until the next set_unix().

#include <cstdint>

#include "knd/drivers/bus.hpp"
#include "knd/drivers/rv3028.hpp"
#include "knd/drivers/rx8900.hpp"

namespace knd::drv {

class RtcChip {
 public:
  enum class Kind : std::uint8_t { kNone, kRv3028, kRx8900 };
  enum class Board : std::uint8_t { kKey, kDock };

  RtcChip(II2c& bus, Board board) noexcept : rv_(bus), rx_(bus), board_(board) {}

  // Finds the chip and checks its settings. false: no chip, or the settings
  // could not be written. `wrote` reports whether anything was written.
  [[nodiscard]] bool begin(bool& wrote) noexcept;

  Kind kind() const noexcept { return kind_; }
  static const char* name(Kind k) noexcept;

  [[nodiscard]] bool read_unix(std::uint32_t& t) noexcept;
  [[nodiscard]] bool set_unix(std::uint32_t t) noexcept;
  [[nodiscard]] bool power_lost(bool& lost) noexcept;
  // 32.768 kHz output on or off. Only the RV-3028 has one that goes anywhere
  // (PC14 on the Key carrier). The RX8900's is tied off on every board, so
  // `true` fails there.
  [[nodiscard]] bool set_clkout(bool on) noexcept;

  // "Clock alarm": the chip's INT pin goes LOW for 7.8 ms `seconds`
  // (1..kWakeMaxS) after this call. The RV-3028 does that once, the RX8900
  // again every `seconds` until wake_cancel(), which also clears the "fired"
  // flag. The pin only reaches the STM32 once it is wired there
  // (board::kRtcIntN), and the Key only wakes on it when that is switched on.
  static constexpr std::uint32_t kWakeMaxS = 4095U;  // both chips count 12 bits
  [[nodiscard]] bool wake_after(std::uint32_t seconds) noexcept;
  [[nodiscard]] bool wake_cancel() noexcept;
  [[nodiscard]] bool wake_fired(bool& fired) noexcept;

  // For the bring-up shells, which print chip registers.
  Rv3028& rv3028() noexcept { return rv_; }
  Rx8900& rx8900() noexcept { return rx_; }

 private:
  [[nodiscard]] bool found() noexcept;

  Rv3028 rv_;
  Rx8900 rx_;
  Board board_;
  Kind kind_ = Kind::kNone;
  bool configured_ = false;  // the chip found took its settings
};

}  // namespace knd::drv
