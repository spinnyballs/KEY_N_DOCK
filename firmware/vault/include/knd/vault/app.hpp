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
//   Swapped PIN chip: if the chip isn't the vault's own, "NEW CHIP?" comes
//      before that new PIN. NO opens the vault for this session without a PIN
//      and leaves the chip alone
//   Secrets typed or shown while no vault is open (a first setup, the 24
//      words, a half-typed PIN) are dropped after 10 min without a press

#include <cstddef>
#include <cstdint>

#include "knd/vault/backup_image.hpp"
#include "knd/vault/bip39.hpp"
#include "knd/vault/comms_link.hpp"
#include "knd/vault/device_config.hpp"
#include "knd/vault/dock_link.hpp"
#include "knd/vault/entry.hpp"
#include "knd/vault/hal.hpp"
#include "knd/vault/restore_receiver.hpp"
#include "knd/vault/ui/input.hpp"
#include "knd/vault/ui/screen.hpp"
#include "knd/vault/ui/text_picker.hpp"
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
};

class App {
 public:
  static constexpr std::uint32_t kDisplayOffMs = 30000U;   // D11
  static constexpr std::uint32_t kAutoLockMs = 120000U;    // D11
  static constexpr std::uint32_t kCommsOffMs = 60000U;     // D11
  static constexpr std::uint32_t kLockAfterTypeMs = 30000U;   // security D1 (Roshan)
  static constexpr std::uint32_t kSessionCapMs = 600000U;     // security D1
  // Secrets in RAM without an open vault (see secret_held()). Longer than the
  // auto-lock: people write 24 words on paper during the setup. With an open
  // vault only for the words of another one, see typing_old_words().
  static constexpr std::uint32_t kSecretIdleMs = 600000U;
  // The two D1 locks wait while a text that was started isn't saved yet,
  // and come 30 s after it is saved or given up; at 20 min they wait no more.
  // Nothing can be typed out while a text is open, and the 2 min idle lock
  // stays, so this gives nobody else more to use (docs/key_firmware_plan.md).
  static constexpr std::uint32_t kTypingCapMs = 1200000U;
  static constexpr std::uint32_t kLastCallMs = 60000U;        // "LOCK 45S" in the title from here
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
    kReleaseWords,  // the 24 words of the vault the PIN chip still belongs to
    kNewChip,       // "NEW CHIP?": the words opened the vault, but the PIN chip isn't its own
    // Adding and editing entries (app_entry.cpp). kNewLabel is the name of a
    // new or edited entry; kText is every other text typed on the Key.
    kText, kCheck, kKeepOld, kOwnEntry, kEdit, kUsers, kUserCard, kUsedBy,
  };

  explicit App(const AppDeps& d) noexcept;
  ~App();
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  // `booted`: what VaultSession::begin() returned.
  void begin(std::uint32_t now_ms, Status booted) noexcept;
  void on_button(ui::Btn b, std::uint32_t now_ms) noexcept;
  void on_dock(bool docked, std::uint32_t now_ms) noexcept;
  void on_ir_frame(const IrFrame& f, std::uint32_t now_ms) noexcept;
  void tick(std::uint32_t now_ms) noexcept;

  // How long until tick() locks the open session by itself: 2 min without a
  // press, 30 s after typing, or the 10 min cap, whichever comes first (while
  // the words of another vault are typed: 10 min and 20 min). With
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
  // someone is writing down, and the 10 min still run out, because the timer
  // counts every sleep, also one that something else ended (USB, a magnet).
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
  // sleep timer (0 = no timer). An RTC that counts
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
  enum class Act : std::uint8_t {
    kNone, kDeleteEntry, kInjectAgain, kWipeAll, kReplaceVault, kDelete2fa, kDeleteCard, kDiscard,
  };
  enum class Reauth : std::uint8_t { kSettings, kBackup, kPair, kRestore };

  // views
  void go(View v) noexcept;
  void draw() noexcept;
  void draw_menu(const char* title, const Menu& m) noexcept;
  void message(const char* l1, const char* l2, View next, const char* l3 = "") noexcept;
  void confirm(const char* q, Act a, View back, const char* name = nullptr) noexcept;
  void back_hint() noexcept;  // "U+D: BACK" at the bottom, when there is room
  void lock_hint() noexcept;  // what was typed, and how long until D1 locks
  void handle(ui::Btn b, std::uint32_t now_ms) noexcept;

  // flows
  void start_setup() noexcept;
  void start_pin_entry(View v, std::size_t len, bool long_press) noexcept;
  void lock_screen() noexcept;  // asks the chip for its tries: about 0.04 s
  void open_session(std::uint32_t now_ms) noexcept;  // timers, recents and index of a just opened vault
  void after_unlock(std::uint32_t now_ms) noexcept;  // the first screen of an open vault
  void lock_now() noexcept;
  bool secret_held() const noexcept;  // without a session: is a secret in RAM?
  void drop_secret() noexcept;
  void wipe_typed() noexcept;
  void finish_wipe() noexcept;
  void session_limits(std::uint32_t now_ms) noexcept;  // security D1
  // Ms until a lock that no longer waits for the text being typed.
  std::uint32_t text_time_left(std::uint32_t now_ms) const noexcept;
  bool last_call(std::uint32_t now_ms) const noexcept;
  void add_name(const char label[16]) noexcept;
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
  // "OLD VAULT" after "NEW CHIP?": 24 words, a few hundred presses, with the
  // vault open. A Restore closes the vault for that; here its key is needed
  // right after. Nothing can be typed out or read on these screens, so the
  // 2 min and the 10 min limits don't count there.
  bool typing_old_words() const noexcept;
  void finish_backup() noexcept;
  void full_wipe() noexcept;
  void build_index() noexcept;
  void build_home() noexcept;
  void build_browse(bool first_half) noexcept;
  void open_entry(std::uint16_t slot) noexcept;
  void build_entry_menu() noexcept;
  void type_entry(bool with_user, std::uint32_t now_ms) noexcept;
  bool type_record(const EntryPlaintext& rec, std::uint16_t slot, bool with_user, std::uint32_t now_ms,
                   View back) noexcept;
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
  void do_act(Act a, std::uint32_t now_ms) noexcept;
  bool now_utc(std::uint64_t& t) noexcept;
  void ir_rx(bool on) noexcept;
  void flush_usage() noexcept;

  // adding and editing entries, saved usernames, browsing (app_entry.cpp)
  static constexpr std::uint16_t kNoSlot = 0xFFFFU;
  enum class Job : std::uint8_t { kNone, kNew, kNew2fa, kEdit, kCards };
  enum class Typing : std::uint8_t { kName, kPassword, kTotpKey, kUsername };
  struct Card {
    std::uint16_t slot;
    std::uint8_t id;
  };
  void draw_add_edit() noexcept;
  void handle_add_edit(ui::Btn b, std::uint32_t now_ms) noexcept;
  void handle_preview(ui::Btn b, std::uint32_t now_ms) noexcept;
  void handle_user_card(ui::Btn b) noexcept;
  void draw_check() noexcept;
  void draw_users() noexcept;
  void draw_browse() noexcept;
  void draw_used_by() noexcept;
  void browse_move(ui::Btn b) noexcept;
  void start_new() noexcept;
  void begin_edit() noexcept;
  void reset_draft() noexcept;
  void leave_draft() noexcept;
  void discard_text() noexcept;
  bool text_started() const noexcept;  // a job is open, and a lock now would lose something
  bool take_name() noexcept;
  void build_recipes() noexcept;
  void build_users(bool pick) noexcept;
  void build_edit_menu() noexcept;
  void build_check() noexcept;
  void build_preview() noexcept;
  void build_card_menu() noexcept;
  void ask(const char* first, const char* second) noexcept;
  void start_typing(Typing t, const char* initial) noexcept;
  void typing_done() noexcept;
  void typing_left() noexcept;
  void make_password() noexcept;
  void after_user() noexcept;
  void check_save() noexcept;
  void save_change(bool has_old) noexcept;
  void save_edit(const char* line2) noexcept;
  void finish_saved(const char* line2) noexcept;
  void not_saved(Status st, View back) noexcept;
  [[nodiscard]] Status store_new(const EntryPlaintext& e, std::uint16_t& slot) noexcept;
  [[nodiscard]] Status store_draft() noexcept;
  [[nodiscard]] Status write_edit() noexcept;
  [[nodiscard]] Status keep_old_copy() noexcept;
  [[nodiscard]] Status store_card(const char* text, std::uint8_t& id) noexcept;
  void free_name(const char* suffix, char out[16]) const noexcept;
  int find_card(std::uint8_t id) const noexcept;
  bool card_text(std::uint8_t id, char out[kMaxUserChars + 1U]) noexcept;
  bool user_text(const EntryPlaintext& e, char out[kMaxUserChars + 1U]) noexcept;
  std::size_t card_uses(std::uint8_t id, bool list = false) noexcept;

  std::size_t pin_len_setting() const noexcept;
  bool long_press_setting() const noexcept;

  // PIN chip (the ATECC608B counts PIN tries too, see VaultSession)
  void new_vault() noexcept;     // checks the chip, then the PIN screens of the setup
  void ask_replace() noexcept;   // Restore: "replace vault?"
  void restore_pin() noexcept;   // Restore: checks the chip, then the new PIN
  // Shows what is wrong with the chip and returns true; false for any status
  // that isn't about the chip. A chip that belongs to another vault leads to
  // kReleaseWords, everything else back to `back`.
  bool chip_trouble(Status st, View back) noexcept;
  void after_release(Status st) noexcept;  // the old vault's words were typed
  // "KEEP WORDS" for the screen after a wipe, or "" when the chip is free: else
  // the next new vault asks for the old 24 words once. Also when it is silent.
  const char* keep_words() noexcept;
  void ask_new_chip() noexcept;      // after the 24 words: did the owner change the chip himself?
  void take_new_chip() noexcept;     // he did
  void open_without_pin() noexcept;  // the vault is open by its words, and no PIN goes with this chip
  void go_on_without_pin() noexcept;  // that, and the first screen of the open vault
  void new_pin_after_words() noexcept;
  void chip_note() noexcept;     // after a good unlock: warns when the chip has not its 10 tries again

  AppDeps d_;
  ui::Screen scr_;
  View view_ = View::kLocked;
  View msg_next_ = View::kHome;
  View confirm_back_ = View::kHome;
  Act act_ = Act::kNone;
  char msg_[3][ui::kCols + 1U] = {};
  char confirm_q_[ui::kCols + 1U] = {};
  char confirm_name_[16] = {};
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
  std::uint32_t cap_at_ = 0;         // the cap is reached: lock at this time
  bool cap_due_ = false;
  bool cap_waits_ = false;           // for the text that was open at that moment
  bool text_lost_ = false;           // a lock threw a text away: say so on the PIN screen
  bool entry_typed_ = false;         // cur_ was typed out while it is on the screen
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

  Card cards_[kMaxUserCards] = {};  // saved usernames; their text stays in flash
  std::size_t n_cards_ = 0;
  std::uint32_t hidden_uses_ = 0;   // bit = card id named by an entry from newer firmware
  std::uint16_t list_[kMaxIndex] = {};  // the browse list: positions in index_, by name
  std::size_t n_list_ = 0;
  std::size_t list_pos_ = 0;

  // entry being viewed, as stored
  EntryPlaintext cur_{};
  std::uint16_t cur_slot_ = kNoSlot;

  // entry being added or changed; wiped when it is saved, dropped or the Key locks
  EntryPlaintext draft_{};
  std::uint16_t draft_slot_ = kNoSlot;  // kNoSlot = not in the vault yet
  Job job_ = Job::kNone;
  Typing typing_ = Typing::kName;
  ui::TextPicker text_;
  ui::Recipe recipe_ = ui::Recipe::kFull20;
  bool own_ = false;         // the password is typed, not generated
  bool key_change_ = false;  // the 2FA key is what changes
  bool typed_ = false;       // the generated password went out at least once
  bool touched_ = false;     // a button was pressed while typing: the text is not just the old one
  bool old_kept_ = false;    // the copy of the old entry is already stored
  std::uint8_t card_id_ = 0;  // the username being changed (Job::kCards)

  // PIN entry
  ui::PinEntry pin_;
  std::uint8_t pin_first_[ui::kPinMaxLen] = {};
  std::size_t new_pin_len_ = 8U;
  bool new_pin_long_ = true;
  bool pin_after_words_ = false;  // NEW PIN step after the 24 words: done, or locked again
  bool words_session_ = false;    // opened with the words, no new PIN saved: don't ask for a PIN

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
