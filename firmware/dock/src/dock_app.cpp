#include "knd/dock/dock_app.hpp"

#include <cstdio>
#include <cstring>

#include "knd/ir_tuning.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/vault_session.hpp"
#include "knd/vault/vault_store.hpp"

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
  char l2[24];
  std::snprintf(l2, sizeof(l2), "KEYS PAIRED %u/%u", static_cast<unsigned>(config_.paired_count()),
                static_cast<unsigned>(kMaxPairedKeys));
  d_.display.show("DOCK READY", l2);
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
  if (mode_ != Mode::kIdle) return;  // a prompt or menu is up; the Key keeps looping

  if (saved_known_ && std::memcmp(saved_sha_, h.sha256, 32) == 0) return;  // already SAVED
  if (staging_.active()) {
    if (std::memcmp(staging_.info().sha256, h.sha256, 32) == 0) return;  // resume, nothing to do
    if (declined_known_ && std::memcmp(declined_, h.sha256, 32) == 0) return;
    // A different backup while another is staged: ask before dropping it.
    pending_hello_ = h;
    mode_ = Mode::kConfirmOverwrite;
    show_fp("NEW", h.sha256, "DROP OLD? OK=YES");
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
  if (config_.paired_count() == 0U) {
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
  // CHECKIN_REQ doesn't say which Key is asking, so answer for every paired
  // Key; only the right K_DOCK's MAC verifies on the Key.
  std::uint8_t msg[24];
  std::memcpy(msg, m.nonce, 16);
  put64(msg + 16, t);
  for (std::size_t i = 0; i < kMaxPairedKeys; ++i) {
    if (!config_.slot(i).used) continue;
    std::uint8_t mac[32];
    knd::crypto::hmac_sha256(config_.slot(i).k_dock, 32, msg, sizeof(msg), mac);
    std::uint8_t frame[kIrMaxFrame];
    const std::size_t n = d_.layout.encode_checkin_resp(t, mac, frame, sizeof(frame));
    knd::crypto::wipe(mac, sizeof(mac));
    if (n > 0) d_.tx.send(frame, n);
  }
  ++checkins_;
  if (mode_ == Mode::kIdle && !(staging_.active() && !staging_.complete())) {
    d_.display.show("CHECK-IN SENT", "");
  }
}

void DockApp::show_pair_prompt() noexcept {
  std::uint8_t fp_sha[32];
  key_fp_sha(pending_k_, fp_sha);
  char l2[24];
  if (pending_replace_pick_) {
    std::snprintf(l2, sizeof(l2), "REPLACE KEY %u? OK", static_cast<unsigned>(pending_slot_ + 1U));
  } else if (config_.slot(pending_slot_).used) {
    std::snprintf(l2, sizeof(l2), "RE-PAIR KEY %u? OK", static_cast<unsigned>(pending_slot_ + 1U));
  } else {
    std::snprintf(l2, sizeof(l2), "PAIR AS KEY %u? OK", static_cast<unsigned>(pending_slot_ + 1U));
  }
  show_fp("PAIR", fp_sha, l2);
}

void DockApp::on_pair_offer(const RxMsg& m) noexcept {
  if (mode_ != Mode::kIdle) return;
  const int have = config_.find(m.key_id);
  if (have >= 0 && knd::crypto::ct_equal(config_.slot(static_cast<std::size_t>(have)).k_dock, m.k_dock, 32)) {
    return;  // already paired with this key
  }
  std::uint8_t fp_sha[32];
  key_fp_sha(m.k_dock, fp_sha);
  if (declined_known_ && std::memcmp(declined_, fp_sha, 32) == 0) return;
  std::memcpy(pending_k_, m.k_dock, 32);
  std::memcpy(pending_id_, m.key_id, kKeyIdBytes);
  pending_replace_pick_ = false;
  if (have >= 0) {
    pending_slot_ = static_cast<std::size_t>(have);  // same Key, new K_DOCK
  } else if (config_.free_slot() >= 0) {
    pending_slot_ = static_cast<std::size_t>(config_.free_slot());
  } else {
    pending_slot_ = 0;  // Dock full (2 Keys): the user picks which one to drop
    pending_replace_pick_ = true;
  }
  mode_ = Mode::kConfirmPair;
  show_pair_prompt();
}

// ------------------------------------------------------------------ 24 words

void DockApp::show_words() noexcept {
  char l1[24];
  char l2[24];
  const unsigned n = static_cast<unsigned>(words_.words_done()) + 1U;
  char typed[knd::bip39::kMaxWordLen + 1U];
  std::size_t k = 0;
  for (const char* p = words_.typed(); *p != '\0'; ++p) typed[k++] = static_cast<char>(*p - 'a' + 'A');
  typed[k] = '\0';
  if (words_.mode() == knd::bip39::WordEntry::Mode::kList) {
    char w[knd::bip39::kMaxWordLen + 1U];
    knd::bip39::word(static_cast<std::uint16_t>(words_.list_first() + words_.list_pos()), w);
    for (char* p = w; *p != '\0'; ++p) *p = static_cast<char>(*p - 'a' + 'A');
    std::snprintf(l1, sizeof(l1), "WORD %u/24 PICK", n);
    std::snprintf(l2, sizeof(l2), "%s %u/%u", w, static_cast<unsigned>(words_.list_pos() + 1U),
                  static_cast<unsigned>(words_.list_count()));
  } else {
    std::snprintf(l1, sizeof(l1), "WORD %u/24", n);
    std::snprintf(l2, sizeof(l2), "%s<%c>", typed, static_cast<char>(words_.current_letter() - 'a' + 'A'));
  }
  d_.display.show(l1, l2);
}

void DockApp::words_finished(std::uint32_t now_ms) noexcept {
  std::uint8_t key[32];
  if (!words_.key(key)) {
    knd::crypto::wipe(key, sizeof(key));
    d_.display.show("WORDS WRONG", "BACK TO FIX");  // checksum: a typo somewhere
    return;
  }
  // Check the words open this backup before sending anything: catches the
  // wrong snapshot or wrong words now instead of after an 80 s transfer.
  knd::vault::HeaderRecord hdr{};
  bool ok = d_.sd.read(list_[list_i_].name, 0, reinterpret_cast<std::uint8_t*>(&hdr), sizeof(hdr)) ==
            hal::FsResult::kOk;
  std::uint8_t mvk[32] = {};
  ok = ok && hdr.magic == knd::vault::kHeaderMagic && knd::vault::VaultSession::unwrap_backup(hdr.keys, key, mvk);
  knd::crypto::wipe(mvk, sizeof(mvk));
  if (!ok) {
    knd::crypto::wipe(key, sizeof(key));
    d_.display.show("WORDS DON'T FIT", "THIS BACKUP. BACK");
    return;
  }
  start_restore(now_ms, key);
  knd::crypto::wipe(key, sizeof(key));
}

void DockApp::leave_words() noexcept { words_.wipe(); }

void DockApp::start_restore(std::uint32_t now_ms, const std::uint8_t* backup_key) noexcept {
  leave_words();
  if (!sender_.start(list_[list_i_].name, restore_sha_, now_ms, backup_key)) {
    mode_ = Mode::kIdle;
    d_.display.show("SD ERROR", "");
    return;
  }
  mode_ = Mode::kRestoring;
  show_fp("SEND", restore_sha_, "START RESTORE ON KEY");
}

void DockApp::end_prompt() noexcept {
  knd::crypto::wipe(pending_k_, sizeof(pending_k_));
  pending_time_ = 0;
  mode_ = Mode::kIdle;
}

// ------------------------------------------------------------------ USB clock

namespace {
// Days since 1970-01-01 -> civil date (H. Hinnant's algorithm).
void civil_from_days(std::int64_t z, int& y, unsigned& m, unsigned& d) noexcept {
  z += 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = static_cast<int>(static_cast<std::int64_t>(yoe) + era * 400 + (m <= 2 ? 1 : 0));
}

void format_utc(std::uint64_t t, char out[24]) noexcept {
  int y = 0;
  unsigned mo = 0, d = 0;
  civil_from_days(static_cast<std::int64_t>(t / 86400U), y, mo, d);
  const unsigned sec = static_cast<unsigned>(t % 86400U);
  std::snprintf(out, 24, "%04d-%02u-%02u %02u:%02u", y, mo, d, sec / 3600U, (sec / 60U) % 60U);
}

bool parse_u64(const char* p, std::uint64_t& out) noexcept {
  if (*p < '0' || *p > '9') return false;
  std::uint64_t v = 0;
  for (; *p >= '0' && *p <= '9'; ++p) {
    if (v > 0x0FFFFFFFFFFFFFFFULL / 10U) return false;
    v = v * 10U + static_cast<std::uint64_t>(*p - '0');
  }
  if (*p != '\0' && *p != '\r') return false;
  out = v;
  return true;
}
}  // namespace

void DockApp::on_usb_line(const char* line, std::uint32_t now_ms) noexcept {
  // Bench tuning of the IR link timing (knd/ir_tuning.hpp), RAM only.
  if (!d_.ir_tuning && std::strncmp(line, "IR", 2) == 0) {
    d_.usb.write_line("ERR IR TUNING OFF (use the knd_dock_fw_dev image)");
    return;
  }
  if (std::strncmp(line, "IR?", 3) == 0) {
    char out[96];
    for (const knd::ir::Param& p : knd::ir::kParams) {
      std::snprintf(out, sizeof(out), "IR %s %lu (%lu..%lu)", p.name,
                    static_cast<unsigned long>(knd::ir::tuning().*(p.field)), static_cast<unsigned long>(p.min),
                    static_cast<unsigned long>(p.max));
      d_.usb.write_line(out);
    }
    const char* w = knd::ir::check(knd::ir::tuning());
    d_.usb.write_line(w != nullptr ? w : "IR CHECK OK");
    return;
  }
  if (std::strncmp(line, "IR ", 3) == 0) {
    d_.usb.write_line(knd::ir::result_text(knd::ir::set_from_text(line + 3)));
    const char* w = knd::ir::check(knd::ir::tuning());
    if (w != nullptr) d_.usb.write_line(w);
    return;
  }
  std::uint64_t cur = 0;
  const bool cur_ok = d_.rtc.now(cur);
  if (std::strcmp(line, "TIME?") == 0 || std::strcmp(line, "TIME?\r") == 0) {
    char out[32];
    if (cur_ok) {
      std::snprintf(out, sizeof(out), "TIME %llu", static_cast<unsigned long long>(cur));
    } else {
      std::snprintf(out, sizeof(out), "TIME UNSET");
    }
    d_.usb.write_line(out);
    return;
  }
  std::uint64_t t = 0;
  if (std::strncmp(line, "TIME ", 5) != 0 || !parse_u64(line + 5, t)) {
    d_.usb.write_line("ERR SYNTAX (use TIME <unix seconds>, TIME?, IR? or IR <name> <value>)");
    return;
  }
  if (t < kClockMin || t >= kClockMax) {
    d_.usb.write_line("ERR RANGE");
    return;
  }
  const std::uint64_t delta = cur_ok ? (t > cur ? t - cur : cur - t) : ~0ULL;
  if (delta <= kClockSlewS) {
    d_.usb.write_line(d_.rtc.set(t) ? "OK" : "ERR RTC");
    return;
  }
  if (mode_ != Mode::kIdle) {
    d_.usb.write_line("ERR BUSY");
    return;
  }
  // Big jump or clock not running: show the new time and ask on the Dock.
  pending_time_ = t;
  prompt_ms_ = now_ms;
  mode_ = Mode::kConfirmClock;
  char l2[24];
  format_utc(t, l2);
  d_.display.show(cur_ok ? "SET CLOCK? OK=YES" : "CLOCK UNSET. SET?", l2);
  d_.usb.write_line("CONFIRM ON DOCK");
}

// ------------------------------------------------------------------ UI

void DockApp::on_ui(UiEvent e, std::uint32_t now_ms) noexcept {
  switch (mode_) {
    case Mode::kIdle:
      if (e == UiEvent::kNext || e == UiEvent::kPrev || e == UiEvent::kConfirm) {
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
      } else if (e == UiEvent::kPrev && list_n_ > 0) {
        list_i_ = (list_i_ + list_n_ - 1U) % list_n_;
        show_menu();
      } else if (e == UiEvent::kConfirm && list_n_ > 0) {
        if (snaps_.check(list_[list_i_].name, restore_sha_) != SnapshotStore::Result::kOk) {
          d_.display.show("BACKUP DAMAGED", "PICK ANOTHER");
          return;
        }
        mode_ = Mode::kWordsChoice;
        d_.display.show("TYPE 24 WORDS", "OK=HERE BACK=KEY");
      }
      break;
    case Mode::kWordsChoice:
      if (e == UiEvent::kConfirm) {
        words_.reset();
        mode_ = Mode::kWordEntry;
        show_words();
      } else if (e == UiEvent::kCancel) {
        start_restore(now_ms, nullptr);  // words typed on the Key instead
      }
      break;
    case Mode::kWordEntry:
      if (e == UiEvent::kNext) {
        words_.next();
      } else if (e == UiEvent::kPrev) {
        words_.prev();
      } else if (e == UiEvent::kConfirm) {
        words_.select();
        if (words_.mode() == knd::bip39::WordEntry::Mode::kDone) {
          words_finished(now_ms);
          return;
        }
      } else if (e == UiEvent::kCancel && !words_.back()) {
        leave_words();
        mode_ = Mode::kRestoreMenu;
        show_menu();
        return;
      }
      show_words();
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
      if ((e == UiEvent::kNext || e == UiEvent::kPrev) && pending_replace_pick_) {
        pending_slot_ = (pending_slot_ + 1U) % kMaxPairedKeys;  // 2 slots: next == prev
        show_pair_prompt();
      } else if (e == UiEvent::kConfirm) {
        const std::size_t slot = pending_slot_;
        const bool ok = config_.save_slot(slot, pending_id_, pending_k_);
        declined_known_ = false;
        end_prompt();
        char l2[24];
        std::snprintf(l2, sizeof(l2), "AS KEY %u (%u/%u)", static_cast<unsigned>(slot + 1U),
                      static_cast<unsigned>(config_.paired_count()), static_cast<unsigned>(kMaxPairedKeys));
        if (ok) {
          show_fp("PAIRED", fp_sha, l2);
        } else {
          d_.display.show("FLASH ERROR", "NOT PAIRED");
        }
      } else if (e == UiEvent::kCancel) {
        std::memcpy(declined_, fp_sha, 32);
        declined_known_ = true;
        end_prompt();
        show_idle();
      }
      break;
    }
    case Mode::kConfirmClock:
      if (e == UiEvent::kConfirm) {
        const bool ok = d_.rtc.set(pending_time_);
        char l2[24];
        format_utc(pending_time_, l2);
        end_prompt();
        d_.display.show(ok ? "CLOCK SET (UTC)" : "RTC ERROR", l2);
        d_.usb.write_line(ok ? "OK" : "ERR RTC");
      } else if (e == UiEvent::kCancel) {
        end_prompt();
        show_idle();
        d_.usb.write_line("CANCELLED");
      }
      break;
  }
}

void DockApp::tick(std::uint32_t now_ms) noexcept {
  if (mode_ == Mode::kRestoring) {
    sender_.tick(now_ms);
    if (sender_.state() == RestoreSender::State::kDone) {
      mode_ = Mode::kIdle;
      show_fp("SENT", restore_sha_, "SAME CODE ON KEY?");
    } else if (sender_.state() == RestoreSender::State::kFailed) {
      mode_ = Mode::kIdle;
      d_.display.show("RESTORE FAILED", "TRY AGAIN");
    }
    return;
  }
  if (mode_ == Mode::kConfirmClock && now_ms - prompt_ms_ >= kClockPromptMs) {
    end_prompt();
    show_idle();
    d_.usb.write_line("CANCELLED");
  }
  if (key_present_ && now_ms - last_rx_ms_ >= knd::ir::tuning().dock_key_gone_ms) {
    // Key lifted: prompts expire, a declined offer may be asked again.
    key_present_ = false;
    stream_known_ = false;
    declined_known_ = false;
    if (mode_ == Mode::kConfirmOverwrite || mode_ == Mode::kConfirmPair) {
      end_prompt();
      show_idle();
    }
  }
  if (save_pending_ && mode_ == Mode::kIdle && now_ms - save_retry_ms_ >= kSaveRetryMs) try_save(now_ms);
}

}  // namespace knd::dock
