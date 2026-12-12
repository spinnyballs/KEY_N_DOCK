#include "knd/vault/dock_link.hpp"

#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::vault {

using knd::proto::IrFrameType;

// ------------------------------------------------------------------ check-in

std::size_t CheckinSession::start(hal::ITrng& trng, const std::uint8_t k_dock[32],
                                  std::uint64_t not_before_s, std::uint32_t now_ms, std::uint8_t* out,
                                  std::size_t cap) noexcept {
  cancel();
  if (!trng.fill(nonce_, sizeof(nonce_))) return 0;
  const std::size_t n = build_checkin_request(nonce_, out, cap);
  if (n == 0) return 0;
  std::memcpy(k_dock_, k_dock, sizeof(k_dock_));
  not_before_s_ = not_before_s;
  start_ms_ = now_ms;
  state_ = CheckinState::kWaiting;
  return n;
}

void CheckinSession::on_frame(const IrFrame& f) noexcept {
  if (state_ != CheckinState::kWaiting || f.type != IrFrameType::kCheckinResp) return;
  ++replies_;
  // Check the MAC with no time floor first, so a Dock whose clock is behind
  // can be told apart from a Dock that holds another Key's K_DOCK.
  const CheckinResult r = verify_checkin_response(k_dock_, nonce_, f, 0);
  if (r.status != Status::kOk) return;  // the reply for the Dock's other Key, or noise
  if (r.unix_time_s < not_before_s_) {
    clock_behind_ = true;
    return;
  }
  time_s_ = r.unix_time_s;
  finish(CheckinState::kOk);
}

CheckinState CheckinSession::poll(std::uint32_t now_ms) noexcept {
  if (state_ == CheckinState::kWaiting &&
      static_cast<std::uint32_t>(now_ms - start_ms_) >= knd::ir::tuning().key_checkin_window_ms) {
    if (clock_behind_) {
      finish(CheckinState::kClockBehind);
    } else {
      finish(replies_ == 0U ? CheckinState::kNoReply : CheckinState::kWrongDock);
    }
  }
  return state_;
}

void CheckinSession::finish(CheckinState s) noexcept {
  crypto::wipe(k_dock_, sizeof(k_dock_));
  crypto::wipe(nonce_, sizeof(nonce_));
  state_ = s;
}

void CheckinSession::cancel() noexcept {
  finish(CheckinState::kIdle);
  time_s_ = 0;
  replies_ = 0;
  clock_behind_ = false;
}

Status start_checkin(VaultSession& session, const DeviceConfig& config, hal::ITrng& trng,
                     CheckinSession& cs, std::uint32_t now_ms, std::uint8_t* out, std::size_t cap,
                     std::size_t& out_len) noexcept {
  out_len = 0;
  std::uint8_t subkey[32];
  Status st = session.derive_subkey(kKdockSubkeyLabel, subkey);
  if (st != Status::kOk) return st;
  std::uint8_t k_dock[32];
  st = config.open_k_dock(subkey, k_dock);
  crypto::wipe(subkey, sizeof(subkey));
  if (st == Status::kOk) {
    out_len = cs.start(trng, k_dock, config.dead_man().last_checkin_utc, now_ms, out, cap);
    if (out_len == 0) st = Status::kTrngError;
  }
  crypto::wipe(k_dock, sizeof(k_dock));
  return st;
}

Status record_checkin(DeviceConfig& config, const CheckinSession& cs) noexcept {
  if (cs.state() != CheckinState::kOk) return Status::kInvalidArgument;
  return config.note_checkin(cs.unix_time_s());
}

// ------------------------------------------------------------------ pairing

Status PairingSession::begin(hal::ITrng& trng, const std::uint8_t key_id[knd::proto::kIrKeyIdBytes],
                             std::uint64_t not_before_s, std::uint32_t now_ms) noexcept {
  cancel();
  if (!trng.fill(k_dock_, sizeof(k_dock_))) {
    crypto::wipe(k_dock_, sizeof(k_dock_));
    return Status::kTrngError;
  }
  trng_ = &trng;
  std::memcpy(key_id_, key_id, sizeof(key_id_));
  not_before_s_ = not_before_s;
  start_ms_ = now_ms;
  next_offer_ms_ = now_ms;
  checkin_due_ = false;
  state_ = PairState::kOffering;
  return Status::kOk;
}

void PairingSession::fingerprint(char out[8]) const noexcept {
  std::uint8_t sha[32];
  crypto::sha256(k_dock_, sizeof(k_dock_), sha);
  backup_fingerprint(sha, out);
}

std::size_t PairingSession::poll_tx(std::uint32_t now_ms, std::uint8_t* out, std::size_t cap) noexcept {
  if (state_ != PairState::kOffering) return 0;
  // Collect the result of the check-in that went out last period.
  const CheckinState cst = checkin_.poll(now_ms);
  if (cst == CheckinState::kOk) {
    time_s_ = checkin_.unix_time_s();
    state_ = PairState::kConfirmed;  // keep K_DOCK in RAM for commit()
    return 0;
  }
  if (cst == CheckinState::kClockBehind) {
    finish(PairState::kClockBehind);
    return 0;
  }
  if (static_cast<std::uint32_t>(now_ms - start_ms_) >= knd::ir::tuning().key_pair_timeout_ms) {
    finish(PairState::kTimedOut);
    return 0;
  }
  if (checkin_due_) {
    if (checkin_.state() == CheckinState::kWaiting) return 0;  // let the last window close first
    checkin_due_ = false;
    return checkin_.start(*trng_, k_dock_, not_before_s_, now_ms, out, cap);
  }
  if (static_cast<std::int32_t>(now_ms - next_offer_ms_) >= 0) {
    next_offer_ms_ = now_ms + knd::ir::tuning().key_pair_repeat_ms;
    checkin_due_ = true;
    std::uint8_t p[knd::proto::kIrKeyIdBytes + 32U];
    std::memcpy(p, key_id_, knd::proto::kIrKeyIdBytes);
    std::memcpy(p + knd::proto::kIrKeyIdBytes, k_dock_, 32);
    const std::size_t n = encode_ir_frame(IrFrameType::kPairOffer, 0, 0, p, sizeof(p), out, cap);
    crypto::wipe(p, sizeof(p));
    return n;
  }
  return 0;
}

void PairingSession::on_frame(const IrFrame& f) noexcept {
  if (state_ == PairState::kOffering) checkin_.on_frame(f);
}

Status PairingSession::commit(VaultSession& session, DeviceConfig& config, hal::ITrng& trng) noexcept {
  if (state_ != PairState::kConfirmed) return Status::kInvalidArgument;
  std::uint8_t subkey[32];
  Status st = session.derive_subkey(kKdockSubkeyLabel, subkey);
  if (st == Status::kOk) st = config.save_pairing(subkey, k_dock_, time_s_, trng);
  crypto::wipe(subkey, sizeof(subkey));
  // On a failed write (e.g. low battery) stay kConfirmed so the app can retry.
  if (st == Status::kOk) finish(PairState::kSaved);
  return st;
}

void PairingSession::finish(PairState s) noexcept {
  checkin_.cancel();
  crypto::wipe(k_dock_, sizeof(k_dock_));
  checkin_due_ = false;
  state_ = s;
}

void PairingSession::cancel() noexcept {
  finish(PairState::kIdle);
  time_s_ = 0;
}

}  // namespace knd::vault
