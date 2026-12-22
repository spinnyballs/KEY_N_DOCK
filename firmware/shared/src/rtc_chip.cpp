#include "knd/drivers/rtc_chip.hpp"

namespace knd::drv {

const char* RtcChip::name(Kind k) noexcept {
  return k == Kind::kRv3028 ? "RV-3028" : k == Kind::kRx8900 ? "RX8900" : "none";
}

bool RtcChip::begin(bool& wrote) noexcept {
  wrote = false;
  configured_ = false;
  kind_ = rv_.present() ? Kind::kRv3028 : rx_.present() ? Kind::kRx8900 : Kind::kNone;
  const bool key = board_ == Board::kKey;
  if (kind_ == Kind::kRv3028) configured_ = rv_.ensure_config(key ? Rv3028::kKeyConfig : Rv3028::kDockConfig, wrote);
  if (kind_ == Kind::kRx8900) configured_ = rx_.ensure_config(key ? Rx8900::kKeyBackup : Rx8900::kDockBackup, wrote);
  return configured_;
}

bool RtcChip::found() noexcept {
  // Not there at boot: look again. An RX8900 that did not take its settings
  // yet gets them again too (its oscillator was still starting); the RV-3028
  // does not, because its settings go into an EEPROM that wears.
  if (kind_ == Kind::kNone || (kind_ == Kind::kRx8900 && !configured_)) {
    bool wrote = false;
    (void)begin(wrote);
  }
  return kind_ != Kind::kNone;
}

bool RtcChip::read_unix(std::uint32_t& t) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.read_unix(t) : rx_.read_unix(t);
}

bool RtcChip::set_unix(std::uint32_t t) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.set_unix(t) : rx_.set_unix(t);
}

bool RtcChip::power_lost(bool& lost) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.power_lost(lost) : rx_.power_lost(lost);
}

bool RtcChip::set_clkout(bool on) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.set_clkout(on) : !on;
}

bool RtcChip::wake_after(std::uint32_t seconds) noexcept {
  if (seconds == 0U || seconds > kWakeMaxS || !found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.wake_timer_start(seconds) : rx_.wake_timer_start(seconds);
}

bool RtcChip::wake_cancel() noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.wake_timer_stop() : rx_.wake_timer_stop();
}

bool RtcChip::wake_fired(bool& fired) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.wake_timer_fired(fired) : rx_.wake_timer_fired(fired);
}

}  // namespace knd::drv
