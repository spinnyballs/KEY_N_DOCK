#pragma once
// Restore receiver (Dock -> Key, protocols.md §3.2 flow 2), Key side.
//
//   1. start(): Restore menu open, IR receiver on (caller: board::ir_rx_enable).
//   2. HELLO_RESTORE -> ACK 0xFFFF. DATA_CHUNK i -> ACK i. Stop-and-wait, so
//      chunks arrive in order; a repeat of an ACKed chunk is ACKed again, a
//      chunk from the future is ignored (the Dock re-sends after 150 ms).
//   3. Bytes go straight to flash: the 192 B image header and the 32 B file
//      MAC stay in RAM, every 2 KB data page is written to the *staging* copy
//      of that page (VaultStore::stage_page) as soon as it is complete. The
//      L431 has 64 KB of RAM, so the 63,712 B image is never held whole.
//      SHA-256 runs over the stream and must match the HELLO.
//   4. Once the image is staged the receiver says kNeedWords and the Key asks
//      for all 24 words on its own buttons. No word or key ever comes over IR
//      (security D4, 2026-12-14: the Dock never handles the words).
//   5. verify(): unwrap the vault key from the image header with the Backup
//      Key and check the file MAC, reading the staged pages back from flash.
//   6. commit(): "Replace vault?" and the new PIN are the caller's screens;
//      VaultSession::finish_restore makes the staged pages live in one header
//      write together with both key wraps.
// Until commit() the live vault is untouched. cancel(), a failure or a lifted
// Key (no frames for kIdleTimeoutMs) erase the staging copies.

#include <cstddef>
#include <cstdint>

#include "knd/ir_tuning.hpp"
#include "knd/protocols.hpp"
#include "knd/vault/backup_image.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/ir_link.hpp"
#include "knd/vault/status.hpp"
#include "knd/vault/vault_session.hpp"
#include "knd/vault/vault_store.hpp"

namespace knd::vault {

class RestoreReceiver {
 public:
  enum class State : std::uint8_t {
    kIdle,
    kWaitHello,  // Restore menu open, nothing heard yet
    kReceiving,
    kNeedWords,  // whole image staged, SHA-256 matches: ask for the 24 words on the Key
    kVerified,   // file MAC OK, vault key in RAM: ask "Replace vault?" + new PIN, then commit()
    kDone,
    kFailed,     // see error(); staging erased
  };

  // Defaults; live values come from knd::ir::tuning() (bench-tunable).
  static constexpr std::uint32_t kHelloWaitMs = knd::ir::IrTuning{}.key_restore_hello_wait_ms;  // Dock repeats HELLO for 60 s
  static constexpr std::uint32_t kIdleTimeoutMs = knd::ir::IrTuning{}.key_restore_idle_ms;      // > Dock's 40 x 150 ms chunk retries

  RestoreReceiver(VaultStore& store, hal::IFlash& flash) noexcept : store_(store), flash_(flash) {}
  ~RestoreReceiver() { wipe_secrets(); }
  RestoreReceiver(const RestoreReceiver&) = delete;
  RestoreReceiver& operator=(const RestoreReceiver&) = delete;

  void start(std::uint32_t now_ms) noexcept;
  // Feed every parsed IR frame. Writes the reply (ACK/NACK) into `out` and
  // returns its length, or 0 when nothing is to be sent.
  std::size_t on_frame(const IrFrame& f, std::uint32_t now_ms, std::uint8_t* out, std::size_t cap) noexcept;
  // Timeouts (lifted Key, no key frame). Call from the main tick.
  State poll(std::uint32_t now_ms) noexcept;

  State state() const noexcept { return state_; }
  Status error() const noexcept { return error_; }
  std::uint16_t chunks_received() const noexcept { return next_; }
  std::uint16_t total_chunks() const noexcept { return total_chunks_; }
  // "NNN-NNN" of the image SHA-256 (valid from kReceiving on).
  void fingerprint(char out[8]) const noexcept { backup_fingerprint(sha_expected_, out); }

  // Step 5, with the Backup Key from all 24 words.
  // kAuthFailed = wrong words or a damaged file; the state stays so the user
  // can type the words again (kNeedWords).
  [[nodiscard]] Status verify(const std::uint8_t* backup_key) noexcept;
  // Step 6 (state kVerified).
  // kChipBound: the secure element belongs to another vault. Nothing changed;
  // free it with that vault's words (VaultSession::release_chip) and call again.
  [[nodiscard]] Status commit(VaultSession& session, const std::uint8_t* pin, std::size_t pin_len) noexcept;
  // The restored vault's owner root for the secure element, for
  // VaultSession::chip_free_for(). nullptr unless the state is kVerified.
  const std::uint8_t* owner_root() const noexcept { return state_ == State::kVerified ? root_ : nullptr; }
  void cancel() noexcept;

 private:
  std::size_t reply(knd::proto::IrFrameType t, std::uint16_t seq, std::uint8_t* out, std::size_t cap) noexcept;
  void take_bytes(const std::uint8_t* d, std::size_t n) noexcept;
  void fail(Status s) noexcept;
  void wipe_secrets() noexcept;

  VaultStore& store_;
  hal::IFlash& flash_;
  State state_ = State::kIdle;
  Status error_ = Status::kOk;
  std::uint32_t last_ms_ = 0;
  std::uint32_t total_bytes_ = 0;
  std::uint16_t total_chunks_ = 0;
  std::uint16_t next_ = 0;  // next chunk expected
  std::uint32_t offset_ = 0;
  std::uint8_t sha_expected_[32] = {};
  crypto::Sha256 sha_;
  HeaderRecord header_{};    // image bytes [0, 192)
  std::uint8_t mac_[32] = {};
  std::uint8_t page_buf_[2048] = {};
  std::uint8_t mvk_[32] = {};
  std::uint8_t root_[32] = {};  // VaultSession::derive_owner_root of the words
};

}  // namespace knd::vault
