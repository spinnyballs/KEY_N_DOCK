#pragma once
// The Key's application: screens, button handling, and the glue between the
// vault, the 1-way Comms link and the Dock (IR) sessions. Hardware-free: the
// main loop feeds button levels, IR frames, the Hall (docked) state and the
// time; the app fills a ui::Screen and calls the HAL/core classes it was given.
//
// Decisions it implements (docs/key_firmware_plan.md §6):
//   D1 recents saved at most weekly (ui::UsageTracker)
//   D2 PIN = blind press sequence; security D2: always 10 presses, 6 symbols,
//      growing wait after the 3rd wrong PIN
//   D4 Restore: receive -> compare code -> words (from the Dock, or typed here)
//      -> "replace vault?" -> new PIN -> one commit
//   D6 (security, 2026-12-13): no dead-man switch; the home title says
//      BACKUP! when the last Backup is over 30 days old. The 24 words on the
//      lock menu still open the vault (forgotten PIN).
//   D11 display off 30 s, auto-lock 2 min, Comms off 60 s after the last
//      inject, long-press Enter in menus locks at once. A sleep whose length
//      is not known (RTC not readable) locks too: see on_wake()
//   Security D1 (2026-12-13, security_report.md F1): the PIN is asked again
//      before Settings (new PIN, output, host pairing, wipe) and before a
//      Backup; the Key locks 30 s after a password or code is typed; an
//      unlocked session never lasts more than 10 min
//   F8 (security_report.md): the PIN is also asked before PAIR DOCK and
//      before a Restore over an existing vault, from the lock menu too. A
//      forgotten PIN is replaced right after the 24 words opened the vault;
//      without a new PIN the Key locks again
//   Secrets typed or shown while no vault is open (a first setup, the 24
//      words, a half-typed PIN) are dropped after 10 min without a press

#include <cstddef>
#include <cstdint>

#include "knd/vault/backup_image.hpp"
#include "knd/vault/bip39.hpp"
#include "knd/vault/comms_link.hpp"
#include "knd/vault/device_config.hpp"
#include "knd/vault/dock_link.hpp"
#include "knd/vault/hal.hpp"
#include "knd/vault/restore_receiver.hpp"
#include "knd/vault/ui/input.hpp"
#include "knd/vault/ui/screen.hpp"
#include "knd/vault/vault_session.hpp"

namespace knd::vault {

struct AppDeps {
  VaultSession& session;
  VaultStore& store;
  DeviceConfig& config;
  hal::IFlash& flash;
  hal::ITrng& trng;
  hal::IRtc& rtc;
  hal::IIrPort& ir;
  CommsLink& comms;
  const char* const* username_presets = nullptr;  // e.g. the user's e-mail addresses
  std::size_t preset_count = 0;
};

class App {
 public:
  static constexpr std::uint32_t kDisplayOffMs = 30000U;   // D11
  static constexpr std::uint32_t kAutoLockMs = 120000U;    // D11
  static constexpr std::uint32_t kCommsOffMs = 60000U;     // D11
  static constexpr std::uint32_t kLockAfterTypeMs = 30000U;   // security D1 (Roshan)
  static constexpr std::uint32_t kSessionCapMs = 600000U;     // security D1
  // Secrets in RAM without an open vault (see secret_held()). Longer than the
  // auto-lock: people write 24 words on paper during the setup.
  static constexpr std::uint32_t kSecretIdleMs = 600000U;
  // Security D2: wait before the next PIN try, by strikes already used
  // (index 0..9). Applied at boot too, so a power cut does not skip it.
  static constexpr std::uint32_t kPinWaitMs[10] = {0U, 0U, 0U, 30000U, 60000U, 120000U,
                                                   300000U, 600000U, 1800000U, 3600000U};
  static constexpr std::size_t kMaxIndex = 496U;
  static constexpr std::size_t kTopN = 5U;

  enum class View : std::uint8_t {
    kSetupMenu, kSetupPin, kSetupPinConfirm, kSetupWords, kSetupQuiz,
    kLocked, kLockMenu, kOverrideWords,
    kHome, kBrowse, kEntry, kTotp,
    kNewRecipe, kNewUser, kNewLabel, kNewPreview,
    kSettings, kNewPin, kNewPinConfirm, kBlePair,
    kDock, kCheckin, kBackup, kPair,
    kRestoreRx, kRestoreCode, kRestoreWords, kRestoreReplace, kRestorePin, kRestorePinConfirm,
    kConfirm, kMessage,
    kReauth,  // PIN asked again before a sensitive action (security D1)
  };

  explicit App(const AppDeps& d) noexcept;
  ~App();
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  void begin(std::uint32_t now_ms) noexcept;
  void on_button(ui::Btn b, std::uint32_t now_ms) noexcept;
  void on_dock(bool docked, std::uint32_t now_ms) noexcept;
  void on_ir_frame(const IrFrame& f, std::uint32_t now_ms) noexcept;
  void tick(std::uint32_t now_ms) noexcept;

  // How long until tick() locks the open session by itself: 2 min without a
  // press, 30 s after typing, or the 10 min cap, whichever comes first. With
  // no session open but a secret in RAM (a setup in progress, typed words, a
  // half-typed PIN): until tick() drops that, 10 min after the last press.
  // tick() does it exactly when this reads 0. main() sets the sleep timer
  // with it. kNoLockDue: nothing secret is in RAM, or a transfer with the
  // Dock holds the lock back (the Key does not sleep then).
  static constexpr std::uint32_t kNoLockDue = 0xFFFFFFFFU;
  [[nodiscard]] std::uint32_t ms_until_lock(std::uint32_t now_ms) const noexcept;
  // Locks an open session now, like the auto-lock (display off). main() calls
  // it when the Key goes to sleep and the sleep timer can't be used. Does
  // nothing when no session is open.
  void lock() noexcept;
  bool unlocked() const noexcept { return d_.session.unlocked(); }

  // After a sleep in STOP2, where the millisecond clock stood still.
  // `rtc_before_s` and `rtc_after_s` are the RTC's seconds counter, read just
  // before and just after the sleep; 0 means the RTC could not be read.
  // Returns the time asleep in ms for the caller to add to its millisecond
  // clock before the next tick(): that is how the D11 and D1 timers count
  // the sleep. The value is capped at kMaxSleepMs (longer than every timer
  // here), so a sleep of weeks can't wrap the 32-bit clock back to "a moment
  // ago".
  // If the time asleep is not known (a failed read, a clock that went
  // backwards, or a clock that has stopped counting, see below), an open
  // session is locked at once and 0 is returned (Roshan, 2026-12-18). It is an
  // ordinary lock: the PIN opens it, no try is used and nothing is wiped. The
  // PIN wait of security D2 does not move, which is the safe side.
  // With no session open but a secret in RAM (kSecretIdleMs), `at_least_ms`
  // is returned instead: a nap of the Key must not throw away the words that
  // someone is writing down, and the 10 min still run out, because a Key left
  // alone is woken by its timer again and again. What this does not count is
  // a sleep that something else ended before the timer (a press in a pocket
  // that is not held, the Dock's magnet): each one adds up to 4.5 min.
  //
  // A stopped clock: an RTC that answers but does not count (a crystal that
  // isn't running on the PCF8563 adapter board, say) reads the same before
  // and after every sleep, which would pass for "asleep for no time at all"
  // and keep a session open for good. So the app remembers when it first saw
  // the current reading. If `rtc_before_s` is still that reading although the
  // Key has been awake for kRtcStallMs or more since, the RTC is not
  // counting: rtc_stalled() turns true, this sleep counts as "not known", and
  // the date is not used either (no TOTP codes, as after a power loss of the
  // RTC). It clears itself when the reading moves again. Only awake time is
  // held against the RTC (the millisecond clock stands still in STOP2), so
  // short sleeps within one RTC second are fine however many there are.
  // What this does not catch: an RTC that stops DURING a sleep makes that one
  // sleep look shorter than it was; the lock then comes at the next wake.
  // The next value closes that for an open session.
  //
  // `at_least_ms`: how long the sleep was at the very least by the STM32's own
  // sleep timer (0 = no timer, or it had not run out). An RTC that counts
  // whole seconds can come out up to one second short: then this value is
  // returned. More than a second short means that the RTC did not count: "not
  // known", as above. It never stands in for an RTC that can't be read.
  static constexpr std::uint32_t kMaxSleepMs = 86400000U;  // 24 h
  static constexpr std::uint32_t kRtcStallMs = 3000U;
  [[nodiscard]] std::uint32_t on_wake(std::uint32_t rtc_before_s, std::uint32_t rtc_after_s,
                                      std::uint32_t at_least_ms = 0U) noexcept;

  // What the RTC's seconds counter reads now, while the Key is awake (0 = not
  // readable). main() calls it once after begin(), so that the very first
  // sleep is covered by the stopped-clock check too; on_wake() takes the
  // later readings itself.
  void rtc_reading(std::uint32_t rtc_s, std::uint32_t now_ms) noexcept;
  bool rtc_stalled() const noexcept { return rtc_stalled_; }

  const ui::Screen& screen() const noexcept { return scr_; }
  bool display_on() const noexcept { return display_on_; }
  View view() const noexcept { return view_; }
  bool docked() const noexcept { return docked_; }
  std::size_t index_size() const noexcept { return n_index_; }

 private:
  struct IndexItem {
    std::uint16_t slot;
    std::uint16_t flags;
    std::uint16_t count;  // stored + pending
    char label[16];
  };
  struct Menu {
    static constexpr std::size_t kMax = 24U;
    const char* items[kMax] = {};
    char text[kMax][ui::kCols + 1U] = {};
    std::uint16_t value[kMax] = {};
    std::size_t n = 0;
    std::size_t cursor = 0;
    void clear() noexcept { n = 0; cursor = 0; }
    void add(const char* t, std::uint16_t v = 0) noexcept;
    bool move(ui::Btn b) noexcept;  // Up/Down (long = page); true if handled
    std::uint16_t sel() const noexcept { return value[cursor]; }
  };
  enum class Act : std::uint8_t { kNone, kDeleteEntry, kInjectAgain, kWipeAll, kReplaceVault };
  enum class Reauth : std::uint8_t { kSettings, kBackup, kPair, kRestore };

  // views
  void go(View v) noexcept;
  void draw() noexcept;
  void draw_menu(const char* title, const Menu& m) noexcept;
  void message(const char* l1, const char* l2, View next) noexcept;
  void confirm(const char* q, Act a, View back) noexcept;
  void handle(ui::Btn b, std::uint32_t now_ms) noexcept;

  // flows
  void start_setup() noexcept;
  void start_pin_entry(View v, std::size_t len, bool long_press) noexcept;
  void open_session(std::uint32_t now_ms) noexcept;  // timers, recents and index of a just opened vault
  void after_unlock(std::uint32_t now_ms) noexcept;  // the first screen of an open vault
  void lock_now() noexcept;
  bool secret_held() const noexcept;  // without a session: is a secret in RAM?
  void drop_secret() noexcept;
  void wipe_typed() noexcept;
  void start_reauth(Reauth r) noexcept;
  void reauth_action(std::uint32_t now_ms) noexcept;  // what the PIN was asked for
  static const char* reauth_name(Reauth r) noexcept;
  bool need_dock() noexcept;  // false: not docked, and the screen says so
  void rng_error_in_setup() noexcept;
  void build_settings() noexcept;
  void note_typed(std::uint32_t now_ms) noexcept;
  void arm_pin_wait(std::uint32_t now_ms) noexcept;
  bool pin_waiting(std::uint32_t now_ms) const noexcept;
  bool dock_transfer() const noexcept;
  void finish_backup() noexcept;
  void full_wipe() noexcept;
  void build_index() noexcept;
  void build_home() noexcept;
  void build_browse(bool first_half) noexcept;
  void open_entry(std::uint16_t slot) noexcept;
  void build_entry_menu() noexcept;
  void type_entry(bool with_user, std::uint32_t now_ms) noexcept;
  bool ensure_comms(std::uint32_t now_ms) noexcept;
  void show_totp() noexcept;
  void build_dock_menu() noexcept;
  void start_checkin(std::uint32_t now_ms) noexcept;
  void start_backup() noexcept;
  void start_pair(std::uint32_t now_ms) noexcept;
  void start_restore(std::uint32_t now_ms) noexcept;
  void restore_progress() noexcept;
  void after_restore(std::uint32_t now_ms) noexcept;
  void words_screen(const char* title) noexcept;
  void save_new_entry() noexcept;
  void do_act(Act a, std::uint32_t now_ms) noexcept;
  bool now_utc(std::uint64_t& t) noexcept;
  void ir_rx(bool on) noexcept;
  void flush_usage() noexcept;
  std::size_t pin_len_setting() const noexcept;
  bool long_press_setting() const noexcept;

  AppDeps d_;
  ui::Screen scr_;
  View view_ = View::kLocked;
  View msg_next_ = View::kHome;
  View confirm_back_ = View::kHome;
  Act act_ = Act::kNone;
  char msg_[2][ui::kCols + 1U] = {};
  char confirm_q_[ui::kCols + 1U] = {};
  Menu menu_;
  bool display_on_ = true;
  bool docked_ = false;
  bool rx_on_ = false;
  std::uint32_t last_input_ms_ = 0;
  std::uint32_t comms_off_at_ = 0;
  bool comms_timer_ = false;
  std::uint32_t unlocked_at_ = 0;    // start of this unlocked session (cap)
  std::uint32_t type_lock_at_ = 0;   // lock this long after the last typing
  bool type_lock_ = false;
  std::uint32_t pin_wait_until_ = 0;
  bool pin_wait_ = false;
  std::uint32_t now_ms_ = 0;  // last time seen, for draw()
  std::uint32_t rtc_ref_s_ = 0;   // RTC reading the stopped-clock check compares with (0 = none)
  std::uint32_t rtc_ref_ms_ = 0;  // when that reading was first seen
  bool rtc_stalled_ = false;
  Reauth reauth_ = Reauth::kSettings;

  // vault index (RAM, wiped on lock)
  IndexItem index_[kMaxIndex] = {};
  std::size_t n_index_ = 0;
  ui::UsageTracker usage_;

  // entry being viewed / created
  EntryPlaintext cur_{};
  std::uint16_t cur_slot_ = 0xFFFFU;
  ui::Recipe recipe_ = ui::Recipe::kFull20;
  std::uint8_t new_user_ = 0xFFU;
  ui::SplitPicker picker_;

  // PIN entry
  ui::PinEntry pin_;
  std::uint8_t pin_first_[ui::kPinMaxLen] = {};
  std::size_t new_pin_len_ = 8U;
  bool new_pin_long_ = true;
  bool pin_after_words_ = false;  // NEW PIN step after the 24 words: done, or locked again
  bool words_session_ = false;    // opened with the words, new PIN not saved: don't ask for a PIN

  // setup
  std::uint8_t setup_key_[32] = {};
  std::uint16_t setup_words_[24] = {};
  std::size_t setup_page_ = 0;
  std::uint8_t quiz_pos_[3] = {};
  std::size_t quiz_i_ = 0;

  // dock sessions
  CheckinSession checkin_;
  PairingSession pairing_;
  RestoreReceiver restore_;
  bip39::WordEntry words_;
  VaultImage image_;
  BackupExporter* exporter_ = nullptr;
  alignas(BackupExporter) std::uint8_t exporter_mem_[sizeof(BackupExporter)] = {};
  std::uint32_t backup_k_ = 0;
  std::uint32_t backup_sent_ms_ = 0;
  std::uint32_t backup_loops_ = 0;
  char fp_[8] = {};
};

}  // namespace knd::vault
