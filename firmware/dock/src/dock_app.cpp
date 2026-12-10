#include "knd/dock/dock_app.hpp"

#include <cstdio>
#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::dock {

namespace {
void key_fp_sha(const std::uint8_t k[32], std::uint8_t out[32]) noexcept {
  // The Key shows the same code: fingerprint(SHA-256(K_DOCK)).
  knd::crypto::sha256(k, 32, out);
}
}  // namespace

DockApp::DockApp(const DockDeps& d) noexcept
    : d_(d), staging_(d.flash), config_(d.flash), snaps_(d.sd), sender_(d.sd, d.layout, d.tx) {}

void DockApp::begin(std::uint32_t now_ms) noexcept {
  staging_.load();
  config_.load();
  mode_ = Mode::kIdle;
  last_rx_ms_ = now_ms;
  // A complete backup left in flash (e.g. no card last time) is saved now.
  save_pending_ = staging_.complete();
  save_retry_ms_ = now_ms;
  show_idle();
  if (save_pending_) try_save(now_ms);
}

// ------------------------------------------------------------------ display

void DockApp::show_fp(const char* prefix, const std::uint8_t sha[32], const char* line2) noexcept {
  char fp[8];
  fingerprint(sha, fp);
  char l1[24];
  std::snprintf(l1, sizeof(l1), "%s %s", prefix, fp);
  d_.display.show(l1, line2);
}

void DockApp::show_idle() noexcept {
  if (staging_.active() && !staging_.complete()) {
    show_progress();
    return;
  }
  d_.display.show("DOCK READY", config_.paired() ? "PAIRED" : "NOT PAIRED");
}

void DockApp::show_progress() noexcept {
  char l2[24];
  std::snprintf(l2, sizeof(l2), "%u/%u", static_cast<unsigned>(staging_.received()),
                static_cast<unsigned>(staging_.info().total_chunks));
  show_fp("RX", staging_.info().sha256, l2);
}

void DockApp::show_menu() noexcept {
  if (list_n_ == 0) {
    d_.display.show("NO BACKUPS", d_.sd.card_present() ? "ON microSD" : "INSERT microSD");
    return;
  }
  char l1[24];
  std::snprintf(l1, sizeof(l1), "RESTORE %u/%u", static_cast<unsigned>(list_i_ + 1U),
                static_cast<unsigned>(list_n_));
  char l2[24];
  std::uint32_t gen = 0;
  std::uint8_t prefix[8] = {};
  (void)parse_snapshot_name(list_[list_i_].name, gen, prefix);
  // Only the name's 8-byte prefix is known here; the full hash is checked on start.
  std::uint8_t sha[32] = {};
  std::memcpy(sha, prefix, 8);
  char fp[8];
  fingerprint(sha, fp);
  std::snprintf(l2, sizeof(l2), "GEN %lu %s", static_cast<unsigned long>(gen), fp);
  d_.display.show(l1, l2);
}

// ------------------------------------------------------------------ IR input

void DockApp::on_ir_byte(std::uint8_t b, std::uint32_t now_ms) noexcept {
  IrFrame f{};
  if (!parser_.feed(b, f)) return;
  RxMsg m;
  if (!d_.layout.decode(f, m)) return;
  if (m.kind == MsgKind::kOwnTx || m.kind == MsgKind::kUnknown) return;
  last_rx_ms_ = now_ms;
  key_present_ = true;
  on_msg(m, now_ms);
}

void DockApp::on_msg(const RxMsg& m, std::uint32_t now_ms) noexcept {
  if (mode_ == Mode::kRestoring) {
    // Half duplex: while restoring only ACK/NACK matter. Our own DATA_CHUNKs
    // reflected back by the Key are ignored here.
    sender_.on_msg(m, now_ms);
    return;
  }
  switch (m.kind) {
    case MsgKind::kHelloBackup: on_hello_backup(m.hello); break;
    case MsgKind::kDataChunk: on_chunk(m); break;
    case MsgKind::kCheckinReq: on_checkin(m); break;
    case MsgKind::kPairOffer: on_pair_offer(m); break;
    default: break;
  }
  if (save_pending_) try_save(now_ms);
}

void DockApp::start_staging(const HelloInfo& h) noexcept {
  if (!staging_.begin(h)) {
    d_.display.show("FLASH ERROR", "BACKUP NOT KEPT");
    return;
  }
  show_progress();
}

void DockApp::on_hello_backup(const HelloInfo& h) noexcept {
  if (h.total_bytes != kVaultEncBytes || h.total_chunks != kVaultEncChunks) {
    stream_known_ = false;
    return;  // not a vault.enc this firmware understands
  }
  std::memcpy(stream_sha_, h.sha256, 32);
  stream_known_ = true;
  if (mode_ == Mode::kConfirmOverwrite || mode_ == Mode::kConfirmPair || mode_ == Mode::kRestoreMenu) return;

  if (saved_known_ && std::memcmp(saved_sha_, h.sha256, 32) == 0) return;  // already SAVED
  if (staging_.active()) {
    if (std::memcmp(staging_.info().sha256, h.sha256, 32) == 0) return;  // resume, nothing to do
    if (declined_known_ && std::memcmp(declined_, h.sha256, 32) == 0) return;
    // A different backup while another is staged: ask before dropping it.
    pending_hello_ = h;
    mode_ = Mode::kConfirmOverwrite;
    show_fp("NEW", h.sha256, "DROP OLD? HOLD=YES");
    return;
  }
  // Nothing staged. If this exact backup is already on the card, don't redo it.
  char name[hal::IFileStore::kMaxName];
  snapshot_name(h.vault_gen, h.sha256, name);
  std::uint8_t sha[32];
  if (snaps_.check(name, sha) == SnapshotStore::Result::kOk &&
      knd::crypto::ct_equal(sha, h.sha256, 32)) {
    std::memcpy(saved_sha_, h.sha256, 32);
    saved_known_ = true;
    show_fp("SAVED", h.sha256, "ALREADY ON microSD");
    return;
  }
  start_staging(h);
}

void DockApp::on_chunk(const RxMsg& m) noexcept {
  // Chunks don't say which backup they belong to, so only accept them after a
  // HELLO for the staged backup (the Key loops HELLO + chunks forever).
  if (!stream_known_ || !staging_.active() || staging_.complete()) return;
  if (std::memcmp(stream_sha_, staging_.info().sha256, 32) != 0) return;
  if (m.total != staging_.info().total_chunks) return;
  switch (staging_.put(m.seq, m.data, m.len)) {
    case BackupStaging::Put::kStored:
      break;
    case BackupStaging::Put::kTorn: {
      // Power was cut while this chunk was being written. Same backup, so no
      // user data is lost by starting it over (the Key is still looping it).
      const HelloInfo h = staging_.info();
      start_staging(h);
      return;
    }
    case BackupStaging::Put::kFlashError:
      d_.display.show("FLASH ERROR", "LIFT KEY");
      return;
    default:
      return;
  }
  if (!staging_.complete()) {
    if (mode_ == Mode::kIdle) show_progress();
    return;
  }
  std::uint8_t sha[32];
  staging_.sha256(sha);
  if (!knd::crypto::ct_equal(sha, staging_.info().sha256, 32)) {
    // CRC-valid chunks but wrong file hash: collect it again from scratch.
    const HelloInfo h = staging_.info();
    d_.display.show("HASH MISMATCH", "RETRYING");
    start_staging(h);
    return;
  }
  save_pending_ = true;
}

void DockApp::try_save(std::uint32_t now_ms) noexcept {
  if (!save_pending_ || !staging_.complete()) {
    save_pending_ = false;
    return;
  }
  if (mode_ != Mode::kIdle) return;
  save_retry_ms_ = now_ms;
  char name[hal::IFileStore::kMaxName];
  const SnapshotStore::Result r = snaps_.save(staging_, name);
  const HelloInfo h = staging_.info();
  switch (r) {
    case SnapshotStore::Result::kOk:
      std::memcpy(saved_sha_, h.sha256, 32);
      saved_known_ = true;
      save_pending_ = false;
      // The backup is verified on the card, so the flash copy can go.
      (void)staging_.clear();
      show_fp("SAVED", h.sha256, "OK - COMPARE KEY");
      return;
    case SnapshotStore::Result::kNoCard:
      show_fp("DONE", h.sha256, "INSERT microSD");
      return;
    case SnapshotStore::Result::kFull:
      show_fp("DONE", h.sha256, "microSD FULL");
      return;
    case SnapshotStore::Result::kExistsDifferent:
      show_fp("DONE", h.sha256, "NAME CLASH ON SD");
      return;
    default:
      show_fp("DONE", h.sha256, "SD ERROR RETRYING");
      return;
  }
}

void DockApp::on_checkin(const RxMsg& m) noexcept {
  if (!config_.paired()) {
    d_.display.show("CHECK-IN", "DOCK NOT PAIRED");
    return;
  }
  std::uint64_t t = 0;
  if (!d_.rtc.now(t)) {
    // Never answer with a made-up time: the Key would reject it, or worse,
    // accept a time in the past as its new floor.
    d_.display.show("CHECK-IN", "CLOCK NOT SET");
    return;
  }
  std::uint8_t msg[24];
  std::memcpy(msg, m.nonce, 16);
  put64(msg + 16, t);
  std::uint8_t mac[32];
  knd::crypto::hmac_sha256(config_.k_dock(), 32, msg, sizeof(msg), mac);
  std::uint8_t frame[kIrMaxFrame];
  const std::size_t n = d_.layout.encode_checkin_resp(t, mac, frame, sizeof(frame));
  knd::crypto::wipe(mac, sizeof(mac));
  if (n > 0) d_.tx.send(frame, n);
  ++checkins_;
  if (mode_ == Mode::kIdle && !(staging_.active() && !staging_.complete())) {
    d_.display.show("CHECK-IN SENT", "");
  }
}

void DockApp::on_pair_offer(const RxMsg& m) noexcept {
  if (mode_ != Mode::kIdle) return;
  if (config_.paired() && knd::crypto::ct_equal(config_.k_dock(), m.k_dock, 32)) return;
  std::uint8_t fp_sha[32];
  key_fp_sha(m.k_dock, fp_sha);
  if (declined_known_ && std::memcmp(declined_, fp_sha, 32) == 0) return;
  std::memcpy(pending_k_, m.k_dock, 32);
  mode_ = Mode::kConfirmPair;
  show_fp("PAIR", fp_sha, config_.paired() ? "REPLACE? HOLD=YES" : "PAIR? HOLD=YES");
}

// ------------------------------------------------------------------ UI

void DockApp::on_ui(UiEvent e, std::uint32_t now_ms) noexcept {
  switch (mode_) {
    case Mode::kIdle:
      if (e == UiEvent::kNext) {
        list_n_ = snaps_.list(list_, kMaxListed);
        list_i_ = 0;
        mode_ = Mode::kRestoreMenu;
        show_menu();
      }
      break;
    case Mode::kRestoreMenu:
      if (e == UiEvent::kCancel) {
        mode_ = Mode::kIdle;
        show_idle();
      } else if (e == UiEvent::kNext && list_n_ > 0) {
        list_i_ = (list_i_ + 1U) % list_n_;
        show_menu();
      } else if (e == UiEvent::kConfirm && list_n_ > 0) {
        std::uint8_t sha[32];
        if (snaps_.check(list_[list_i_].name, sha) != SnapshotStore::Result::kOk) {
          d_.display.show("BACKUP DAMAGED", "PICK ANOTHER");
          return;
        }
        if (!sender_.start(list_[list_i_].name, sha, now_ms)) {
          d_.display.show("SD ERROR", "");
          return;
        }
        mode_ = Mode::kRestoring;
        show_fp("SEND", sha, "START RESTORE ON KEY");
      }
      break;
    case Mode::kRestoring:
      if (e == UiEvent::kCancel) {
        sender_.cancel();
        mode_ = Mode::kIdle;
        d_.display.show("RESTORE STOPPED", "");
      }
      break;
    case Mode::kConfirmOverwrite:
      if (e == UiEvent::kConfirm) {
        mode_ = Mode::kIdle;
        declined_known_ = false;
        start_staging(pending_hello_);
      } else if (e == UiEvent::kCancel) {
        std::memcpy(declined_, pending_hello_.sha256, 32);
        declined_known_ = true;
        mode_ = Mode::kIdle;
        show_idle();
      }
      break;
    case Mode::kConfirmPair: {
      std::uint8_t fp_sha[32];
      key_fp_sha(pending_k_, fp_sha);
      if (e == UiEvent::kConfirm) {
        mode_ = Mode::kIdle;
        declined_known_ = false;
        if (config_.save_k_dock(pending_k_)) {
          show_fp("PAIRED", fp_sha, "OK");
        } else {
          d_.display.show("FLASH ERROR", "NOT PAIRED");
        }
      } else if (e == UiEvent::kCancel) {
        std::memcpy(declined_, fp_sha, 32);
        declined_known_ = true;
        mode_ = Mode::kIdle;
        show_idle();
      }
      if (mode_ != Mode::kConfirmPair) knd::crypto::wipe(pending_k_, sizeof(pending_k_));
      break;
    }
  }
}

void DockApp::tick(std::uint32_t now_ms) noexcept {
  if (mode_ == Mode::kRestoring) {
    sender_.tick(now_ms);
    if (sender_.state() == RestoreSender::State::kDone) {
      mode_ = Mode::kIdle;
      d_.display.show("SENT - CHECK KEY", "RESTORED?");
    } else if (sender_.state() == RestoreSender::State::kFailed) {
      mode_ = Mode::kIdle;
      d_.display.show("RESTORE FAILED", "TRY AGAIN");
    }
    return;
  }
  if (key_present_ && now_ms - last_rx_ms_ >= kKeyGoneMs) {
    // Key lifted: prompts expire, a declined offer may be asked again.
    key_present_ = false;
    stream_known_ = false;
    declined_known_ = false;
    if (mode_ == Mode::kConfirmOverwrite || mode_ == Mode::kConfirmPair) {
      knd::crypto::wipe(pending_k_, sizeof(pending_k_));
      mode_ = Mode::kIdle;
      show_idle();
    }
  }
  if (save_pending_ && mode_ == Mode::kIdle && now_ms - save_retry_ms_ >= kSaveRetryMs) try_save(now_ms);
}

}  // namespace knd::dock
