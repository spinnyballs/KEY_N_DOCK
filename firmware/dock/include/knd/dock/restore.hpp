#pragma once
// Restore sender (Dock -> Key, protocols.md §3.2 flow 2): stop-and-wait.
// HELLO_RESTORE is repeated every 150 ms until the Key ACKs 0xFFFF (the user
// may start Restore on the Dock before the Key's Restore menu), then each
// chunk is sent and re-sent on NACK or after 150 ms without an ACK.
// Giving up is safe: the Key keeps an unfinished restore in its inactive bank
// and doesn't touch its live vault (Roshan, 2026-12-09).

#include <cstdint>

#include "knd/dock/hal.hpp"
#include "knd/dock/ir_layout.hpp"

namespace knd::dock {

class RestoreSender {
 public:
  enum class State : std::uint8_t { kIdle, kAwaitHelloAck, kSending, kDone, kFailed };

  static constexpr std::uint32_t kRetryMs = 150U;            // protocols.md §3.2
  static constexpr std::uint32_t kHelloTimeoutMs = 60000U;   // assumption
  static constexpr std::uint32_t kMaxChunkRetries = 40U;     // ~6 s per chunk, assumption

  RestoreSender(hal::IFileStore& fs, const IIrLayout& layout, hal::IIrTx& tx) noexcept
      : fs_(fs), layout_(layout), tx_(tx) {}

  // `sha` must come from SnapshotStore::check() of the same file.
  bool start(const char* name, const std::uint8_t sha[32], std::uint32_t now_ms) noexcept;
  void on_msg(const RxMsg& m, std::uint32_t now_ms) noexcept;
  void tick(std::uint32_t now_ms) noexcept;
  void cancel() noexcept { state_ = State::kIdle; }

  State state() const noexcept { return state_; }
  std::uint16_t acked() const noexcept { return next_; }  // chunks the Key has ACKed
  std::uint16_t total_chunks() const noexcept { return hello_.total_chunks; }
  std::uint32_t retries() const noexcept { return total_retries_; }

 private:
  void send_current(std::uint32_t now_ms) noexcept;
  hal::IFileStore& fs_;
  const IIrLayout& layout_;
  hal::IIrTx& tx_;
  char name_[hal::IFileStore::kMaxName] = {};
  HelloInfo hello_{};
  State state_ = State::kIdle;
  std::uint16_t next_ = 0;
  std::uint32_t started_ms_ = 0;
  std::uint32_t sent_ms_ = 0;
  std::uint32_t tries_ = 0;
  std::uint32_t total_retries_ = 0;
};

}  // namespace knd::dock
