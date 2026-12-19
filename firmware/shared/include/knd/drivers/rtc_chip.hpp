#pragma once
// The clock chip that is actually fitted: the RV-3028-C7 the boards were
// drawn for (0x52), or the PCF8563 adapter board wired onto its empty pads
// (0x51) while the RV-3028 can't be bought. One firmware image runs on both.
//
// begin() looks for the RV-3028 first (by its ID register), then for a
// PCF8563 (an answer at 0x51), and gives the chip found the settings for
// this board:
//   RV-3028: Rv3028::kKeyConfig or kDockConfig (the Dock never charges its
//            CR2032) in the chip's EEPROM, written only when they differ.
//   PCF8563: Pcf8563::ensure_config(). The same for both boards, because the
//            adapter does the backup supply with diodes.
// If no chip answered yet (at boot an unpowered OLED can hold the bus), the
// other calls look again, so the clock works as soon as the chip answers.
//
// Whatever the chip, the meaning is the same:
//   read_unix()  seconds that count up. Real UTC only once the time was set.
//   power_lost() true from a loss of supply until the next set_unix().

#include <cstdint>

#include "knd/drivers/bus.hpp"
#include "knd/drivers/pcf8563.hpp"
#include "knd/drivers/rv3028.hpp"

namespace knd::drv {

class RtcChip {
 public:
  enum class Kind : std::uint8_t { kNone, kRv3028, kPcf8563 };
  enum class Board : std::uint8_t { kKey, kDock };

  RtcChip(II2c& bus, Board board) noexcept : rv_(bus), pcf_(bus), board_(board) {}

  // Finds the chip and checks its settings. false: no chip, or the settings
  // could not be written. `wrote` reports whether anything was written.
  [[nodiscard]] bool begin(bool& wrote) noexcept;

  Kind kind() const noexcept { return kind_; }
  static const char* name(Kind k) noexcept;

  [[nodiscard]] bool read_unix(std::uint32_t& t) noexcept;
  [[nodiscard]] bool set_unix(std::uint32_t t) noexcept;
  [[nodiscard]] bool power_lost(bool& lost) noexcept;
  // 32.768 kHz output on or off. Only the RV-3028's reaches the STM32 (PC14);
  // the adapter's goes to a test pad.
  [[nodiscard]] bool set_clkout(bool on) noexcept;

  // "Clock alarm": the chip's INT pin goes LOW `seconds` (1..kWakeMaxS) after
  // this call, once. The RV-3028 lets go of the pin again after 7.8 ms, the
  // PCF8563 holds it LOW until wake_cancel(). wake_cancel() also clears the
  // "fired" flag. The pin only reaches the STM32 once it is wired there
  // (board::kRtcIntN), and the Key only wakes on it when that is switched on.
  static constexpr std::uint32_t kWakeMaxS = 255U;  // what the PCF8563 can count
  [[nodiscard]] bool wake_after(std::uint32_t seconds) noexcept;
  [[nodiscard]] bool wake_cancel() noexcept;
  [[nodiscard]] bool wake_fired(bool& fired) noexcept;

  // For the bring-up shells, which print chip registers.
  Rv3028& rv3028() noexcept { return rv_; }
  Pcf8563& pcf8563() noexcept { return pcf_; }

 private:
  [[nodiscard]] bool found() noexcept;

  Rv3028 rv_;
  Pcf8563 pcf_;
  Board board_;
  Kind kind_ = Kind::kNone;
};

}  // namespace knd::drv
