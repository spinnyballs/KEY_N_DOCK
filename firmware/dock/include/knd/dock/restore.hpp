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
#include "knd/ir_tuning.hpp"
#include "knd/vault/crypto.hpp"

namespace knd::dock {

class RestoreSender {
 public:
  enum class State : std::uint8_t { kIdle, kAwaitHelloAck, kSending, kSendingKey, kDone, kFailed };

  // Defaults (protocols.md §3.2 / assumptions). The live values come from
  // knd::ir::tuning() and can be changed on the bench without a rebuild.
  static constexpr std::uint32_t kRetryMs = knd::ir::IrTuning{}.restore_retry_ms;
  static constexpr std::uint32_t kHelloTimeoutMs = knd::ir::IrTuning{}.restore_hello_timeout_ms;
  static constexpr std::uint32_t kMaxChunkRetries = knd::ir::IrTuning{}.restore_max_chunk_retries;

  RestoreSender(hal::IFileStore& fs, const IIrLayout& layout, hal::IIrTx& tx) noexcept
      : fs_(fs), layout_(layout), tx_(tx) {}

  ~RestoreSender() { knd::crypto::wipe(key_, sizeof(key_)); }

  // `sha` must come from SnapshotStore::check() of the same file.
  // `backup_key`: the 24 words typed on the Dock, sent as IR_RESTORE_KEY after
  // the last chunk (nullptr = the user types them on the Key). Held in RAM
  // only and wiped once the Key ACKs it, on cancel and on failure.
  bool start(const char* name, const std::uint8_t sha[32], std::uint32_t now_ms,
             const std::uint8_t* backup_key = nullptr) noexcept;
  void on_msg(const RxMsg& m, std::uint32_t now_ms) noexcept;
  void tick(std::uint32_t now_ms) noexcept;
  void cancel() noexcept { finish(State::kIdle); }
  bool holds_key() const noexcept { return has_key_; }

  State state() const noexcept { return state_; }
  std::uint16_t acked() const noexcept { return next_; }  // chunks the Key has ACKed
  std::uint16_t total_chunks() const noexcept { return hello_.total_chunks; }
  std::uint32_t retries() const noexcept { return total_retries_; }

 private:
  void send_current(std::uint32_t now_ms) noexcept;
  void finish(State s) noexcept;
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
  std::uint8_t key_[32] = {};
  bool has_key_ = false;
};

}  // namespace knd::dock
