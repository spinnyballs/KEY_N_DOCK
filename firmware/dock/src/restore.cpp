#include "knd/dock/restore.hpp"

#include <cstring>

#include "knd/dock/storage.hpp"

namespace knd::dock {

bool RestoreSender::start(const char* name, const std::uint8_t sha[32], std::uint32_t now_ms) noexcept {
  std::uint32_t sz = 0;
  if (fs_.size(name, sz) != hal::FsResult::kOk || sz != kVaultEncBytes) {
    state_ = State::kFailed;
    return false;
  }
  std::strncpy(name_, name, sizeof(name_) - 1U);
  name_[sizeof(name_) - 1U] = '\0';
  hello_.total_bytes = sz;
  hello_.total_chunks = kVaultEncChunks;
  std::memcpy(hello_.sha256, sha, 32);
  hello_.vault_gen = 0;
  next_ = 0;
  tries_ = 0;
  total_retries_ = 0;
  started_ms_ = now_ms;
  state_ = State::kAwaitHelloAck;
  send_current(now_ms);
  return true;
}

void RestoreSender::send_current(std::uint32_t now_ms) noexcept {
  std::uint8_t frame[kIrMaxFrame];
  std::size_t n = 0;
  if (state_ == State::kAwaitHelloAck) {
    n = layout_.encode_hello_restore(hello_, frame, sizeof(frame));
  } else if (state_ == State::kSending) {
    std::uint8_t data[kIrMaxPayload];
    const std::size_t len = BackupStaging::chunk_len(hello_, next_);
    // Re-read from the card each time; the file was checked by SnapshotStore
    // just before start(), and the Key's file MAC catches anything after.
    if (fs_.read(name_, static_cast<std::uint32_t>(next_) * kIrMaxPayload, data, len) != hal::FsResult::kOk) {
      state_ = State::kFailed;
      return;
    }
    n = layout_.encode_chunk(next_, hello_.total_chunks, data, len, frame, sizeof(frame));
  }
  if (n == 0) return;
  tx_.send(frame, n);
  sent_ms_ = now_ms;
}

void RestoreSender::on_msg(const RxMsg& m, std::uint32_t now_ms) noexcept {
  if (m.kind != MsgKind::kAck && m.kind != MsgKind::kNack) return;
  if (state_ == State::kAwaitHelloAck) {
    if (m.seq != kSeqHello) return;
    if (m.kind == MsgKind::kNack) {
      send_current(now_ms);
      return;
    }
    state_ = State::kSending;
    tries_ = 0;
    send_current(now_ms);
    return;
  }
  if (state_ != State::kSending || m.seq != next_) return;  // stale or echoed ACK
  if (m.kind == MsgKind::kNack) {
    if (++tries_ > kMaxChunkRetries) {
      state_ = State::kFailed;
      return;
    }
    ++total_retries_;
    send_current(now_ms);
    return;
  }
  tries_ = 0;
  if (++next_ >= hello_.total_chunks) {
    state_ = State::kDone;
    return;
  }
  send_current(now_ms);
}

void RestoreSender::tick(std::uint32_t now_ms) noexcept {
  if (state_ != State::kAwaitHelloAck && state_ != State::kSending) return;
  if (now_ms - sent_ms_ < kRetryMs) return;
  if (state_ == State::kAwaitHelloAck) {
    if (now_ms - started_ms_ >= kHelloTimeoutMs) {
      state_ = State::kFailed;
      return;
    }
  } else if (++tries_ > kMaxChunkRetries) {
    state_ = State::kFailed;
    return;
  } else {
    ++total_retries_;
  }
  send_current(now_ms);
}

}  // namespace knd::dock
