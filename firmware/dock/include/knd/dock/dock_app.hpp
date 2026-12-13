#pragma once
// Top-level Dock behaviour. The IR receiver is always on (Roshan, 2026-12-09):
// every byte from UART0 RX goes to on_ir_byte(), whatever the UI is showing.
//
//  - Backup (Key -> Dock, 1-way): HELLO_BACKUP + DATA_CHUNKs are collected in
//    BackupStaging (QSPI flash). A lifted Key or power cut keeps the partial
//    backup; the same backup resumes where it stopped. A *different* backup
//    only replaces a staged one after the user confirms on the Dock. When all
//    chunks are in and the SHA-256 matches, it is written to microSD, read
//    back and verified, and the Dock shows "SAVED NNN-NNN".
//  - Restore (Dock -> Key): Restore menu lists the snapshots, the user picks
//    one, RestoreSender streams it.
//  - Check-in: CHECKIN_REQ -> one CHECKIN_RESP per paired Key, each with
//    HMAC-SHA256(K_DOCK, nonce || u64le time); the Key keeps the one that verifies.
//  - Pairing: the user puts the Key into docking mode and the Key offers its
//    key id + K_DOCK (draft PAIR_OFFER frame). Up to 2 Keys; the Dock shows
//    the fingerprint and stores it only after the user confirms on the Dock.
//    When both slots are taken, the user picks which Key to replace.
//  - Clock: set from a computer over USB serial ("TIME <unix_s>"). A jump of
//    more than kClockSlewS, or setting a clock that isn't running, needs a
//    confirm on the Dock, because a wrong time pushed into a Key at check-in
//    would make it reject later, correct check-ins.

#include <cstdint>

#include "knd/dock/hal.hpp"
#include "knd/dock/ir_layout.hpp"
#include "knd/dock/restore.hpp"
#include "knd/dock/snapshots.hpp"
#include "knd/dock/storage.hpp"
#include "knd/vault/bip39.hpp"

namespace knd::dock {

// Navigation events. Final Dock: joystick / 5-way pad (Roshan, 2026-12-10);
// Rev A: two buttons. See board_rev_a.hpp for both mappings.
enum class UiEvent : std::uint8_t { kNext, kPrev, kConfirm, kCancel };

struct DockDeps {
  hal::INorFlash& flash;
  hal::IFileStore& sd;
  hal::IRtc& rtc;
  hal::IIrTx& tx;
  hal::IDisplay& display;
  hal::IUsbSerial& usb;
  const IIrLayout& layout;
  // Live IR timing commands on USB (`IR?`, `IR <name> <value>`). Bench and
  // calibration images only: the production image leaves this off so a PC on
  // the Dock's USB cannot change the link timing (security_report.md F5).
  bool ir_tuning = false;
};

class DockApp {
 public:
  enum class Mode : std::uint8_t {
    kIdle, kConfirmOverwrite, kConfirmPair, kRestoreMenu, kRestoring, kConfirmClock,
    kWordsChoice,  // "words 1-12 here?" (OK) or all 24 on the Key (back); security D4
    kWordEntry,    // letter wheel, 12 words; they stay in RAM only
  };

  // No IR traffic for this long = the Key was lifted: prompts expire and a
  // declined offer may be asked again next time.
  static constexpr std::uint32_t kKeyGoneMs = knd::ir::IrTuning{}.dock_key_gone_ms;  // default; live: knd::ir::tuning()
  static constexpr std::uint32_t kSaveRetryMs = 2000U;
  static constexpr std::size_t kMaxListed = 16U;
  static constexpr std::uint32_t kClockPromptMs = 30000U;
  static constexpr std::uint64_t kClockSlewS = 600U;           // set without asking
  static constexpr std::uint64_t kClockMin = 1767225600ULL;    // 2026-01-01T00:00:00Z
  static constexpr std::uint64_t kClockMax = 4102444800ULL;    // 2100-01-01T00:00:00Z

  explicit DockApp(const DockDeps& d) noexcept;

  void begin(std::uint32_t now_ms) noexcept;
  void on_ir_byte(std::uint8_t b, std::uint32_t now_ms) noexcept;
  void on_ui(UiEvent e, std::uint32_t now_ms) noexcept;
  void tick(std::uint32_t now_ms) noexcept;
  // One line received on the USB serial port (without the newline).
  void on_usb_line(const char* line, std::uint32_t now_ms) noexcept;

  Mode mode() const noexcept { return mode_; }
  const BackupStaging& staging() const noexcept { return staging_; }
  const DockConfig& config() const noexcept { return config_; }
  const RestoreSender& restore() const noexcept { return sender_; }
  std::uint32_t checkins_answered() const noexcept { return checkins_; }

 private:
  void on_msg(const RxMsg& m, std::uint32_t now_ms) noexcept;
  void on_hello_backup(const HelloInfo& h) noexcept;
  void on_chunk(const RxMsg& m) noexcept;
  void on_checkin(const RxMsg& m) noexcept;
  void on_pair_offer(const RxMsg& m) noexcept;
  void try_save(std::uint32_t now_ms) noexcept;
  void start_staging(const HelloInfo& h) noexcept;
  void show_idle() noexcept;
  void show_menu() noexcept;
  void show_progress() noexcept;
  void show_fp(const char* prefix, const std::uint8_t sha[32], const char* line2) noexcept;
  void show_pair_prompt() noexcept;
  void end_prompt() noexcept;
  void show_words() noexcept;
  void words_finished(std::uint32_t now_ms) noexcept;
  void start_restore(std::uint32_t now_ms, const std::uint16_t* first_words) noexcept;
  void leave_words() noexcept;

  DockDeps d_;
  BackupStaging staging_;
  DockConfig config_;
  SnapshotStore snaps_;
  RestoreSender sender_;
  IrParser parser_;
  Mode mode_ = Mode::kIdle;

  std::uint32_t last_rx_ms_ = 0;
  bool key_present_ = false;
  std::uint8_t stream_sha_[32] = {};   // SHA-256 in the last HELLO_BACKUP heard
  bool stream_known_ = false;
  std::uint8_t saved_sha_[32] = {};    // last backup verified on microSD
  bool saved_known_ = false;
  bool save_pending_ = false;
  std::uint32_t save_retry_ms_ = 0;

  HelloInfo pending_hello_{};          // kConfirmOverwrite
  std::uint8_t pending_k_[32] = {};    // kConfirmPair
  std::uint8_t pending_id_[kKeyIdBytes] = {};
  std::size_t pending_slot_ = 0;
  bool pending_replace_pick_ = false;  // both slots taken: user picks one
  std::uint64_t pending_time_ = 0;     // kConfirmClock
  std::uint32_t prompt_ms_ = 0;
  std::uint8_t declined_[32] = {};     // SHA of a declined backup or pairing key
  bool declined_known_ = false;

  Snapshot list_[kMaxListed] = {};
  std::size_t list_n_ = 0;
  std::size_t list_i_ = 0;
  std::uint32_t checkins_ = 0;

  knd::bip39::WordEntry words_;        // kWordEntry
  std::uint8_t restore_sha_[32] = {};  // snapshot picked for Restore
};

}  // namespace knd::dock
