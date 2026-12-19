#include "knd/drivers/rtc_chip.hpp"

namespace knd::drv {

const char* RtcChip::name(Kind k) noexcept {
  return k == Kind::kRv3028 ? "RV-3028" : k == Kind::kPcf8563 ? "PCF8563" : "none";
}

bool RtcChip::begin(bool& wrote) noexcept {
  wrote = false;
  kind_ = rv_.present() ? Kind::kRv3028 : pcf_.present() ? Kind::kPcf8563 : Kind::kNone;
  switch (kind_) {
    case Kind::kRv3028:
      return rv_.ensure_config(board_ == Board::kKey ? Rv3028::kKeyConfig : Rv3028::kDockConfig, wrote);
    case Kind::kPcf8563:
      return pcf_.ensure_config(wrote);
    default:
      return false;
  }
}

bool RtcChip::found() noexcept {
  if (kind_ == Kind::kNone) {
    // Not there at boot: look again, and give it its settings once.
    bool wrote = false;
    (void)begin(wrote);
  }
  return kind_ != Kind::kNone;
}

bool RtcChip::read_unix(std::uint32_t& t) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.read_unix(t) : pcf_.read_unix(t);
}

bool RtcChip::set_unix(std::uint32_t t) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.set_unix(t) : pcf_.set_unix(t);
}

bool RtcChip::power_lost(bool& lost) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.power_lost(lost) : pcf_.power_lost(lost);
}

bool RtcChip::set_clkout(bool on) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.set_clkout(on) : pcf_.set_clkout(on);
}

bool RtcChip::wake_after(std::uint32_t seconds) noexcept {
  if (seconds == 0U || seconds > kWakeMaxS || !found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.wake_timer_start(seconds) : pcf_.wake_timer_start(seconds);
}

bool RtcChip::wake_cancel() noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.wake_timer_stop() : pcf_.wake_timer_stop();
}

bool RtcChip::wake_fired(bool& fired) noexcept {
  if (!found()) return false;
  return kind_ == Kind::kRv3028 ? rv_.wake_timer_fired(fired) : pcf_.wake_timer_fired(fired);
}

}  // namespace knd::drv
