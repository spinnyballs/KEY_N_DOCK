#pragma once
// Key side of the Dock conversations that need the Key's IR receiver:
// Dead-Man check-in and pairing (protocols.md §3.1a / §3.2 flow 3).
//
// Both are driven by the app loop: feed every frame the IrParser returns to
// on_frame(), call poll() / poll_tx() from the main tick, and send whatever
// poll_tx() writes. Nothing here touches GPIO; the caller enables the IR
// receiver (board::ir_rx_enable) while a session runs.
//
// Check-in. CHECKIN_REQ has no key id, so a Dock with 2 paired Keys answers
// twice, once per K_DOCK. The Key waits up to kCheckinReplyWindowMs and keeps
// the first reply whose MAC verifies; replies for the other Key are ignored.
//
// Pairing (Key in docking mode, unlocked). The Key draws a new K_DOCK and
// repeats PAIR_OFFER + CHECKIN_REQ every kPairRepeatMs. The Dock shows the
// fingerprint and stores K_DOCK only after the user confirms on the Dock; from
// then on its check-in reply verifies under the new K_DOCK, which proves the
// Dock took it. Only then does the Key save the pairing (sealed K_DOCK and the
// check-in time, one config write), replacing any earlier Dock. A declined,
// cancelled or timed-out pairing leaves the old pairing as it was.

#include <cstddef>
#include <cstdint>

#include "knd/ir_tuning.hpp"
#include "knd/protocols.hpp"
#include "knd/vault/device_config.hpp"
#include "knd/vault/hal.hpp"
#include "knd/vault/ir_link.hpp"
#include "knd/vault/status.hpp"
#include "knd/vault/vault_session.hpp"

namespace knd::vault {

// Defaults; live values come from knd::ir::tuning() (bench-tunable).
inline constexpr std::uint32_t kCheckinReplyWindowMs = knd::ir::IrTuning{}.key_checkin_window_ms;
inline constexpr std::uint32_t kPairRepeatMs = knd::ir::IrTuning{}.key_pair_repeat_ms;
inline constexpr std::uint32_t kPairTimeoutMs = knd::ir::IrTuning{}.key_pair_timeout_ms;  // time to walk to the Dock and press OK
inline constexpr char kKdockSubkeyLabel[] = "KND-KDOCK-v1";

enum class CheckinState : std::uint8_t {
  kIdle,
  kWaiting,
  kOk,           // a reply verified; unix_time_s() holds the Dock time
  kNoReply,      // window over, nothing heard (Dock unpaired, clock not set, or not docked)
  kWrongDock,    // replies came but none verified: this Key isn't paired with this Dock
  kClockBehind,  // MAC verified but the time is older than the last accepted check-in
};

class CheckinSession {
 public:
  CheckinSession() = default;
  ~CheckinSession() { cancel(); }
  CheckinSession(const CheckinSession&) = delete;
  CheckinSession& operator=(const CheckinSession&) = delete;

  // Draws a fresh nonce and writes CHECKIN_REQ into `out`. Returns the frame
  // length, or 0 on a TRNG error / small buffer (state stays kIdle).
  std::size_t start(hal::ITrng& trng, const std::uint8_t k_dock[32], std::uint64_t not_before_s,
                    std::uint32_t now_ms, std::uint8_t* out, std::size_t cap) noexcept;
  void on_frame(const IrFrame& f) noexcept;
  // Ends the window when it has run out. Final states wipe K_DOCK from RAM.
  CheckinState poll(std::uint32_t now_ms) noexcept;
  CheckinState state() const noexcept { return state_; }
  std::uint64_t unix_time_s() const noexcept { return time_s_; }
  void cancel() noexcept;

 private:
  void finish(CheckinState s) noexcept;
  std::uint8_t k_dock_[32] = {};
  std::uint8_t nonce_[16] = {};
  std::uint64_t not_before_s_ = 0;
  std::uint64_t time_s_ = 0;
  std::uint32_t start_ms_ = 0;
  std::uint8_t replies_ = 0;
  bool clock_behind_ = false;
  CheckinState state_ = CheckinState::kIdle;
};

// Convenience for the normal docked check-in: opens the sealed K_DOCK (vault
// must be unlocked) and starts the session. kEmpty = Key not paired.
[[nodiscard]] Status start_checkin(VaultSession& session, const DeviceConfig& config, hal::ITrng& trng,
                                   CheckinSession& cs, std::uint32_t now_ms, std::uint8_t* out,
                                   std::size_t cap, std::size_t& out_len) noexcept;

// A successful check-in resets the dead-man counters.
[[nodiscard]] Status record_checkin(DeviceConfig& config, const CheckinSession& cs) noexcept;

enum class PairState : std::uint8_t {
  kIdle,
  kOffering,     // sending PAIR_OFFER + CHECKIN_REQ, waiting for the user to confirm on the Dock
  kConfirmed,    // the Dock proved it stored the new K_DOCK; call commit()
  kSaved,        // commit() wrote the pairing
  kTimedOut,
  kClockBehind,  // Dock took the key but its clock is behind the Key's last check-in
};

class PairingSession {
 public:
  PairingSession() = default;
  ~PairingSession() { cancel(); }
  PairingSession(const PairingSession&) = delete;
  PairingSession& operator=(const PairingSession&) = delete;

  // Needs the Key's id (DeviceConfig::ensure_key_id) and draws a new K_DOCK.
  [[nodiscard]] Status begin(hal::ITrng& trng, const std::uint8_t key_id[knd::proto::kIrKeyIdBytes],
                             std::uint64_t not_before_s, std::uint32_t now_ms) noexcept;
  // "NNN-NNN" of SHA-256(K_DOCK): the same code the Dock shows.
  void fingerprint(char out[8]) const noexcept;
  // Writes the next frame to send now, if any (0 = nothing due).
  std::size_t poll_tx(std::uint32_t now_ms, std::uint8_t* out, std::size_t cap) noexcept;
  void on_frame(const IrFrame& f) noexcept;
  PairState state() const noexcept { return state_; }
  std::uint64_t dock_time_s() const noexcept { return time_s_; }
  // Seals the new K_DOCK under the vault key and saves it with the check-in
  // time (vault must be unlocked). Only valid in kConfirmed.
  [[nodiscard]] Status commit(VaultSession& session, DeviceConfig& config, hal::ITrng& trng) noexcept;
  void cancel() noexcept;

 private:
  void finish(PairState s) noexcept;
  hal::ITrng* trng_ = nullptr;
  std::uint8_t key_id_[knd::proto::kIrKeyIdBytes] = {};
  std::uint8_t k_dock_[32] = {};
  std::uint64_t not_before_s_ = 0;
  std::uint64_t time_s_ = 0;
  std::uint32_t start_ms_ = 0;
  std::uint32_t next_offer_ms_ = 0;
  bool checkin_due_ = false;
  CheckinSession checkin_;
  PairState state_ = PairState::kIdle;
};

}  // namespace knd::vault
