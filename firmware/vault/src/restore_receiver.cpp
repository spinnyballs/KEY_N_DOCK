#include "knd/vault/restore_receiver.hpp"

#include <cstring>

#include "knd/hw_config.hpp"
#include "knd/vault/record_log.hpp"

namespace knd::vault {

using knd::proto::IrFrameType;

namespace {
constexpr std::uint32_t kPageBytes = knd::hw::kFlashPageBytes;
constexpr std::uint32_t kHeaderBytes = sizeof(HeaderRecord);              // 192
constexpr std::uint32_t kBodyEnd = kImageBytes - crypto::kSha256Bytes;   // 63,680
constexpr std::uint16_t kImageChunks =
    static_cast<std::uint16_t>((kImageBytes + knd::proto::kIrChunkBytes - 1U) / knd::proto::kIrChunkBytes);

std::uint16_t get16(const std::uint8_t* p) noexcept { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }
std::uint32_t get32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(get16(p)) | (static_cast<std::uint32_t>(get16(p + 2)) << 16);
}
}  // namespace

void RestoreReceiver::start(std::uint32_t now_ms) noexcept {
  cancel();
  state_ = State::kWaitHello;
  last_ms_ = now_ms;
}

std::size_t RestoreReceiver::reply(IrFrameType t, std::uint16_t seq, std::uint8_t* out, std::size_t cap) noexcept {
  return encode_ir_frame(t, seq, 0, nullptr, 0, out, cap);
}

void RestoreReceiver::fail(Status s) noexcept {
  wipe_secrets();
  store_.discard_staging();
  error_ = s;
  state_ = State::kFailed;
}

void RestoreReceiver::wipe_secrets() noexcept {
  crypto::wipe(page_buf_, sizeof(page_buf_));
  crypto::wipe(dock_words_, sizeof(dock_words_));
  has_dock_words_ = false;
  crypto::wipe(mvk_, sizeof(mvk_));
  crypto::wipe(&header_, sizeof(header_));
  crypto::wipe(mac_, sizeof(mac_));
}

void RestoreReceiver::cancel() noexcept {
  const bool staged = state_ == State::kReceiving || state_ == State::kReceived ||
                      state_ == State::kNeedWords ||
                      state_ == State::kVerified;
  wipe_secrets();
  if (staged) store_.discard_staging();
  state_ = State::kIdle;
  error_ = Status::kOk;
  next_ = 0;
  offset_ = 0;
}

// Routes stream bytes: header -> RAM, data pages -> flash staging, MAC -> RAM.
void RestoreReceiver::take_bytes(const std::uint8_t* d, std::size_t n) noexcept {
  sha_.update(d, n);
  while (n > 0U && state_ == State::kReceiving) {
    if (offset_ < kHeaderBytes) {
      const std::size_t k = (kHeaderBytes - offset_) < n ? (kHeaderBytes - offset_) : n;
      std::memcpy(reinterpret_cast<std::uint8_t*>(&header_) + offset_, d, k);
      offset_ += static_cast<std::uint32_t>(k), d += k, n -= k;
    } else if (offset_ < kBodyEnd) {
      const std::uint32_t in_page = (offset_ - kHeaderBytes) % kPageBytes;
      const std::size_t k = (kPageBytes - in_page) < n ? (kPageBytes - in_page) : n;
      std::memcpy(page_buf_ + in_page, d, k);
      offset_ += static_cast<std::uint32_t>(k), d += k, n -= k;
      if (in_page + k == kPageBytes) {
        const std::uint32_t p = 1U + (offset_ - kHeaderBytes - 1U) / kPageBytes;
        const Status st = store_.stage_page(p, page_buf_);
        crypto::wipe(page_buf_, sizeof(page_buf_));
        if (st != Status::kOk) fail(st);
      }
    } else {
      const std::size_t k = (kImageBytes - offset_) < n ? (kImageBytes - offset_) : n;
      std::memcpy(mac_ + (offset_ - kBodyEnd), d, k);
      offset_ += static_cast<std::uint32_t>(k), d += k, n -= k;
    }
  }
}

std::size_t RestoreReceiver::on_frame(const IrFrame& f, std::uint32_t now_ms, std::uint8_t* out,
                                      std::size_t cap) noexcept {
  if (state_ == State::kIdle || state_ == State::kFailed || state_ == State::kDone) return 0;

  if (f.type == IrFrameType::kHelloRestore) {
    if (f.len != 38U) return 0;
    const std::uint32_t total = get32(f.payload);
    const std::uint16_t chunks = get16(f.payload + 4);
    if (state_ == State::kWaitHello) {
      if (total != kImageBytes || chunks != kImageChunks) {
        fail(Status::kInvalidArgument);  // not a vault.enc this firmware knows
        return 0;
      }
      total_bytes_ = total;
      total_chunks_ = chunks;
      std::memcpy(sha_expected_, f.payload + 6, 32);
      sha_.init();
      next_ = 0;
      offset_ = 0;
      state_ = State::kReceiving;
    } else if (std::memcmp(sha_expected_, f.payload + 6, 32) != 0 || next_ > 0U) {
      return 0;  // a different snapshot mid-transfer, or a stale HELLO: ignore
    }
    last_ms_ = now_ms;
    return reply(IrFrameType::kAck, kIrSeqHello, out, cap);  // our ACK may have been lost
  }

  if (f.type == IrFrameType::kDataChunk) {
    if (state_ == State::kWaitHello) return 0;
    if (f.seq < next_) {  // repeat of a chunk we already have: our ACK was lost
      last_ms_ = now_ms;
      return reply(IrFrameType::kAck, f.seq, out, cap);
    }
    if (state_ != State::kReceiving || f.seq != next_) return 0;  // gap: the Dock will re-send
    const std::uint32_t off = static_cast<std::uint32_t>(f.seq) * knd::proto::kIrChunkBytes;
    const std::size_t want = (total_bytes_ - off) < knd::proto::kIrChunkBytes ? (total_bytes_ - off)
                                                                               : knd::proto::kIrChunkBytes;
    if (f.total != total_chunks_ || f.len != want) {
      return reply(IrFrameType::kNack, f.seq, out, cap);
    }
    last_ms_ = now_ms;
    take_bytes(f.payload, f.len);
    if (state_ == State::kFailed) return 0;  // flash/battery error: stop answering
    ++next_;
    if (next_ == total_chunks_) {
      std::uint8_t got[32];
      sha_.final(got);
      if (!crypto::ct_equal(got, sha_expected_, 32)) {
        fail(Status::kAuthFailed);
        return 0;
      }
      state_ = State::kReceived;
    }
    return reply(IrFrameType::kAck, f.seq, out, cap);
  }

  if (f.type == IrFrameType::kRestoreWords && f.seq == knd::proto::kIrSeqRestoreWords &&
      f.len == knd::proto::kIrRestoreWordsBytes) {
    if (state_ == State::kReceived || (state_ == State::kNeedWords && !has_dock_words_)) {
      std::uint16_t w[knd::proto::kIrRestoreHalfWords];
      bool ok = true;
      for (std::size_t i = 0; i < knd::proto::kIrRestoreHalfWords; ++i) {
        w[i] = static_cast<std::uint16_t>(f.payload[2U * i] | (f.payload[2U * i + 1U] << 8));
        ok = ok && w[i] < 2048U;
      }
      if (!ok) {
        crypto::wipe(w, sizeof(w));
        return reply(IrFrameType::kNack, knd::proto::kIrSeqRestoreWords, out, cap);
      }
      std::memcpy(dock_words_, w, sizeof(w));
      crypto::wipe(w, sizeof(w));
      has_dock_words_ = true;
      state_ = State::kNeedWords;
    } else if (state_ != State::kNeedWords && state_ != State::kVerified) {
      return 0;  // the words only come after the whole image
    }
    last_ms_ = now_ms;
    return reply(IrFrameType::kAck, knd::proto::kIrSeqRestoreWords, out, cap);
  }
  return 0;
}

RestoreReceiver::State RestoreReceiver::poll(std::uint32_t now_ms) noexcept {
  const std::uint32_t idle = now_ms - last_ms_;
  switch (state_) {
    case State::kWaitHello:
      if (idle >= knd::ir::tuning().key_restore_hello_wait_ms) fail(Status::kEmpty);
      break;
    case State::kReceiving:
      if (idle >= knd::ir::tuning().key_restore_idle_ms) fail(Status::kEmpty);  // Key lifted or Dock gave up
      break;
    case State::kReceived:
      if (idle >= knd::ir::tuning().key_restore_key_wait_ms) state_ = State::kNeedWords;
      break;
    default:
      break;
  }
  return state_;
}

Status RestoreReceiver::verify(const std::uint8_t* backup_key) noexcept {
  if (state_ != State::kNeedWords || backup_key == nullptr) return Status::kInvalidArgument;
  const std::uint8_t* key = backup_key;

  // Same header checks as verify_image() (backup_image.cpp).
  const auto* hb = reinterpret_cast<const std::uint8_t*>(&header_);
  if (header_.magic != kHeaderMagic || header_.format_version != kFormatVersion ||
      header_.record_bytes != sizeof(HeaderRecord) || header_.crc32 != crc32(hb, sizeof(HeaderRecord) - 4U) ||
      !VaultSession::unwrap_backup(header_.keys, key, mvk_)) {
    crypto::wipe(mvk_, sizeof(mvk_));
    return Status::kAuthFailed;
  }
  std::uint8_t k_file[32];
  crypto::hmac_sha256(mvk_, 32, reinterpret_cast<const std::uint8_t*>(kFileMacLabel),
                      sizeof(kFileMacLabel) - 1U, k_file);
  crypto::HmacSha256 m;
  m.init(k_file, sizeof(k_file));
  crypto::wipe(k_file, sizeof(k_file));
  m.update(hb, sizeof(HeaderRecord));
  // Read back what was staged (this is also the "read back and verify" step).
  for (std::uint32_t p = 1; p < kPagesPerBank; ++p) {
    const std::uint32_t base = knd::hw::kFlashBaseAddr + store_.staging_page(p) * kPageBytes;
    for (std::uint32_t o = 0; o < kPageBytes; o += sizeof(page_buf_) / 8U) {
      flash_.read(base + o, page_buf_, sizeof(page_buf_) / 8U);
      m.update(page_buf_, sizeof(page_buf_) / 8U);
    }
  }
  crypto::wipe(page_buf_, sizeof(page_buf_));
  std::uint8_t mac[32];
  m.final(mac);
  const bool ok = crypto::ct_equal(mac, mac_, sizeof(mac));
  crypto::wipe(mac, sizeof(mac));
  crypto::wipe(dock_words_, sizeof(dock_words_));
  has_dock_words_ = false;
  if (!ok) {
    // The words opened the header, so the file itself is damaged.
    fail(Status::kAuthFailed);
    return Status::kAuthFailed;
  }
  state_ = State::kVerified;
  return Status::kOk;
}

Status RestoreReceiver::commit(VaultSession& session, const std::uint8_t* pin, std::size_t pin_len) noexcept {
  if (state_ != State::kVerified) return Status::kInvalidArgument;
  KeyBlock kb = header_.keys;
  crypto::wipe(&kb.pin_wrap, sizeof(kb.pin_wrap));  // exported zeroed; rebuilt for this Key
  const Status st = session.finish_restore(kb, mvk_, header_.generation, pin, pin_len);
  if (st != Status::kOk) return st;  // e.g. low battery: still kVerified, can retry
  wipe_secrets();
  state_ = State::kDone;
  return Status::kOk;
}

}  // namespace knd::vault
