#include "knd/vault/app.hpp"

#include <cstdio>
#include <cstring>
#include <new>

#include "knd/ir_tuning.hpp"
#include "knd/vault/totp.hpp"

namespace knd::vault {

using ui::Btn;

namespace {
bool is_up(Btn b) noexcept { return b == Btn::kUp || b == Btn::kUpLong; }
bool is_down(Btn b) noexcept { return b == Btn::kDown || b == Btn::kDownLong; }

void upper_copy(char* dst, const char* src, std::size_t n) noexcept {
  std::size_t i = 0;
  for (; i < n && src[i] != '\0'; ++i) {
    const char c = src[i];
    dst[i] = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
  }
  dst[i] = '\0';
}

const char* view_hint(bool long_press) noexcept { return long_press ? "6 SYMBOLS" : "3 SYMBOLS"; }
}  // namespace

// ------------------------------------------------------------------ Menu

void App::Menu::add(const char* t, std::uint16_t v) noexcept {
  if (n >= kMax) return;
  std::size_t i = 0;
  for (; i < ui::kCols && t[i] != '\0'; ++i) text[n][i] = t[i];
  text[n][i] = '\0';
  items[n] = text[n];
  value[n] = v;
  ++n;
}

bool App::Menu::move(Btn b) noexcept {
  if (n == 0U) return false;
  const std::size_t step = (b == Btn::kUpLong || b == Btn::kDownLong) ? 5U : 1U;
  if (is_up(b)) {
    cursor = cursor >= step ? cursor - step : (step == 1U ? n - 1U : 0U);
    return true;
  }
  if (is_down(b)) {
    cursor = cursor + step < n ? cursor + step : (step == 1U ? 0U : n - 1U);
    return true;
  }
  return false;
}

// ------------------------------------------------------------------ lifecycle

App::App(const AppDeps& d) noexcept : d_(d), restore_(d.store, d.flash), image_(d.store, d.flash) {}

App::~App() {
  lock_now();
  crypto::wipe(setup_key_, sizeof(setup_key_));
}

void App::begin(std::uint32_t now_ms) noexcept {
  last_input_ms_ = now_ms;
  (void)d_.config.ensure_key_id(d_.trng);
  ir_rx(false);
  if (!d_.store.provisioned()) {
    start_setup();
  } else {
    arm_pin_wait(now_ms);  // a power cut does not skip a wait (security D2)
    start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting());
  }
}

void App::arm_pin_wait(std::uint32_t now_ms) noexcept {
  const std::uint32_t used = kMaxPinAttempts - d_.session.attempts_left();
  const std::uint32_t w = used < 10U ? kPinWaitMs[used] : 0U;
  pin_wait_ = w > 0U;
  pin_wait_until_ = now_ms + w;
}

bool App::pin_waiting(std::uint32_t now_ms) const noexcept {
  return pin_wait_ && static_cast<std::int32_t>(now_ms - pin_wait_until_) < 0;
}

std::size_t App::pin_len_setting() const noexcept {
  const std::uint8_t l = d_.config.data().pin_len;
  return l == 0U ? ui::kPinMinLen : l;
}

bool App::long_press_setting() const noexcept { return (d_.config.data().ui_flags & 1U) == 0U; }

bool App::now_utc(std::uint64_t& t) noexcept {
  // A clock that has stopped counting holds no usable date (see on_wake()).
  return !rtc_stalled_ && d_.rtc.now(t);
}

void App::ir_rx(bool on) noexcept {
  if (on == rx_on_) return;
  rx_on_ = on && d_.ir.rx_enable(true);
  if (!on) (void)d_.ir.rx_enable(false);
}

void App::go(View v) noexcept {
  view_ = v;
  draw();
}

void App::message(const char* l1, const char* l2, View next) noexcept {
  std::snprintf(msg_[0], sizeof(msg_[0]), "%s", l1);
  std::snprintf(msg_[1], sizeof(msg_[1]), "%s", l2);
  msg_next_ = next;
  go(View::kMessage);
}

void App::confirm(const char* q, Act a, View back, const char* name) noexcept {
  std::snprintf(confirm_q_, sizeof(confirm_q_), "%s", q);
  std::snprintf(confirm_name_, sizeof(confirm_name_), "%.15s", name != nullptr ? name : "");
  act_ = a;
  confirm_back_ = back;
  menu_.clear();
  menu_.add("NO", 0);
  menu_.add("YES", 1);
  go(View::kConfirm);
}

// ------------------------------------------------------------------ drawing

void App::draw_menu(const char* title, const Menu& m) noexcept {
  scr_.clear();
  scr_.set_title(title);
  // Scroll so the cursor stays on screen.
  const std::size_t first = m.cursor >= ui::kLines ? m.cursor - ui::kLines + 1U : 0U;
  for (std::size_t i = first; i < m.n && scr_.n_lines < ui::kLines; ++i) {
    const int line = scr_.add(m.items[i]);
    if (i == m.cursor) scr_.cursor = static_cast<std::int8_t>(line);
  }
}

void App::back_hint() noexcept {
  if (scr_.n_lines >= ui::kLines) return;
  while (scr_.n_lines + 1U < ui::kLines) (void)scr_.add("");
  (void)scr_.add("U+D: BACK");
}

void App::lock_hint() noexcept {
  if (!entry_typed_ || !type_lock_) return;
  const auto left = static_cast<std::int32_t>(type_lock_at_ - now_ms_);
  if (scr_.n_lines + 4U <= ui::kLines) (void)scr_.add("");
  (void)scr_.add("TYPED");
  (void)scr_.addf("LOCK IN %u", left > 0 ? static_cast<unsigned>((left + 999) / 1000) : 0U);
}

// A whole name in one or two lines, cut at a space if there is a good one.
void App::add_name(const char label[16]) noexcept {
  const std::size_t n = std::strlen(label);
  std::size_t cut = ui::kCols, next = ui::kCols;
  for (std::size_t i = 1; i <= ui::kCols && i < n; ++i) {
    if (label[i] == ' ' && n - i - 1U <= ui::kCols) {
      cut = i;
      next = i + 1U;
    }
  }
  char t[ui::kCols + 1U];
  std::snprintf(t, sizeof(t), "%.*s", static_cast<int>(cut), label);
  (void)scr_.add(t);
  if (n > ui::kCols) (void)scr_.add(label + next);
}

void App::words_screen(const char* title) noexcept {
  scr_.clear();
  scr_.set_title(title);
  scr_.addf("WORD %u/24", static_cast<unsigned>(words_.words_done() + 1U));
  char typed[bip39::kMaxWordLen + 1U];
  upper_copy(typed, words_.typed(), bip39::kMaxWordLen);
  if (words_.mode() == bip39::WordEntry::Mode::kList) {
    scr_.addf("%s?", typed);
    const std::uint16_t n = words_.list_count();
    for (std::uint16_t i = 0; i < n && scr_.n_lines < ui::kLines; ++i) {
      char w[bip39::kMaxWordLen + 1U];
      bip39::word(static_cast<std::uint16_t>(words_.list_first() + i), w);
      char up[bip39::kMaxWordLen + 1U];
      upper_copy(up, w, bip39::kMaxWordLen);
      const int line = scr_.add(up);
      if (i == words_.list_pos()) scr_.cursor = static_cast<std::int8_t>(line);
    }
  } else {
    scr_.addf("%s<%c>", typed, static_cast<char>(words_.current_letter() - 'a' + 'A'));
    scr_.add("UP/DN:ABC");
    scr_.add("ENT:PICK");
    scr_.add("U+D:BACK");
  }
}

void App::draw() noexcept {
  switch (view_) {
    case View::kSetupMenu: draw_menu("NEW KEY", menu_); break;
    case View::kSetupPin:
    case View::kSetupPinConfirm:
    case View::kLocked:
    case View::kNewPin:
    case View::kNewPinConfirm:
    case View::kRestorePin:
    case View::kRestorePinConfirm:
    case View::kReauth: {
      scr_.clear();
      const bool again = view_ == View::kSetupPinConfirm || view_ == View::kNewPinConfirm ||
                         view_ == View::kRestorePinConfirm;
      scr_.set_title(view_ == View::kLocked ? "LOCKED"
                     : view_ == View::kReauth ? "ENTER PIN"
                                              : (again ? "PIN AGAIN" : "NEW PIN"));
      char dots[ui::kCols + 1U] = {};
      for (std::size_t i = 0; i < pin_.length() && i < ui::kCols; ++i) dots[i] = i < pin_.typed() ? '*' : '_';
      scr_.add("");
      scr_.add(dots);
      scr_.add("");
      if (view_ == View::kLocked && pin_waiting(now_ms_)) {
        const std::uint32_t left_s = (pin_wait_until_ - now_ms_ + 999U) / 1000U;
        if (left_s >= 60U) scr_.addf("WAIT %uM", static_cast<unsigned>((left_s + 59U) / 60U));
        else scr_.addf("WAIT %uS", static_cast<unsigned>(left_s));
      } else if (view_ == View::kLocked || view_ == View::kReauth) {
        scr_.addf("%u TRIES", static_cast<unsigned>(d_.session.tries_left()));
        if (view_ == View::kReauth) scr_.add("B: CANCEL");
        else if (docked_ || d_.session.tries_left() == 0U) scr_.add("U+D: MENU");
        if (view_ == View::kLocked && text_lost_) {
          scr_.add("");
          scr_.add("LAST TEXT");
          scr_.add("NOT SAVED");
        }
      } else {
        scr_.add(view_hint(pin_.long_press()));
        scr_.add("U+D: CLEAR");
      }
      break;
    }
    case View::kSetupWords: {
      scr_.clear();
      scr_.set_title("24 WORDS");
      for (std::size_t i = 0; i < 6U; ++i) {
        const std::size_t w = setup_page_ * 6U + i;
        char word[bip39::kMaxWordLen + 1U];
        bip39::word(setup_words_[w], word);
        char up[bip39::kMaxWordLen + 1U];
        upper_copy(up, word, bip39::kMaxWordLen);
        // 10 columns: "24 ABSTRACT" would be 11, so 8-letter words lose the space.
        scr_.addf(std::strlen(up) > 7U ? "%2u%s" : "%2u %s", static_cast<unsigned>(w + 1U), up);
      }
      scr_.add("");
      scr_.addf("PAGE %u/4", static_cast<unsigned>(setup_page_ + 1U));
      scr_.add("ENT: NEXT");
      break;
    }
    case View::kSetupQuiz: {
      char t[ui::kCols + 1U];
      std::snprintf(t, sizeof(t), "WORD %u?", static_cast<unsigned>(quiz_pos_[quiz_i_] + 1U));
      draw_menu(t, menu_);
      break;
    }
    case View::kLockMenu: draw_menu("MENU", menu_); break;
    case View::kOverrideWords: words_screen("24 WORDS"); break;
    case View::kRestoreWords: words_screen("RESTORE"); break;
    case View::kReleaseWords: words_screen("OLD VAULT"); break;
    case View::kHome: {
      std::uint64_t t = 0;
      const bool tv = now_utc(t);
      // Security D6: a reminder only; it never locks or wipes anything.
      const std::uint64_t last = d_.config.last_backup_utc();
      const bool nag = tv && (last == 0U || (t > last && (t - last) / 86400U >= kBackupNagDays));
      draw_menu(nag ? "BACKUP!" : "HOME", menu_);
      break;
    }
    case View::kBrowse: draw_browse(); break;
    case View::kEntry: {
      char t[ui::kCols + 1U];
      short_name(cur_.label, ui::kCols, t);
      upper_copy(t, t, ui::kCols);
      draw_menu(t, menu_);
      if (std::strlen(cur_.label) > ui::kCols) {  // "GOOGLE~ADS" can be more than one entry
        scr_.add("");
        add_name(cur_.label);
      }
      lock_hint();
      back_hint();
      break;
    }
    case View::kTotp: show_totp(); break;
    case View::kNewRecipe:
    case View::kNewUser:
    case View::kNewLabel:
    case View::kNewPreview:
    case View::kText:
    case View::kCheck:
    case View::kKeepOld:
    case View::kOwnEntry:
    case View::kEdit:
    case View::kUsers:
    case View::kUserCard:
    case View::kUsedBy: draw_add_edit(); break;
    case View::kSettings:
      draw_menu("SETTINGS", menu_);
      back_hint();
      break;
    case View::kBlePair: {
      scr_.clear();
      scr_.set_title("PAIR HOST");
      scr_.addf("SLOT %u", static_cast<unsigned>(d_.config.data().output + 1U));
      scr_.add("TYPE CODE");
      scr_.add("ON HOST:");
      scr_.add("");
      scr_.big = false;
      scr_.add(msg_[0]);
      scr_.add("");
      scr_.add("U+D: DONE");
      break;
    }
    case View::kDock: draw_menu("DOCK", menu_); break;
    case View::kCheckin:
      scr_.clear();
      scr_.set_title("CHECK-IN");
      scr_.add("WAITING...");
      break;
    case View::kBackup: {
      scr_.clear();
      scr_.set_title("BACKUP");
      scr_.add("CODE:");
      scr_.add(fp_);
      scr_.add("");
      scr_.add("CHECK DOCK");
      scr_.add("SAYS SAVED");
      scr_.add("THEN LIFT");
      scr_.addf("LOOP %u", static_cast<unsigned>(backup_loops_ + 1U));
      const std::uint32_t total = exporter_ != nullptr ? exporter_->total_chunks() + 1U : 1U;
      scr_.progress = static_cast<std::uint8_t>((backup_k_ % total) * 100U / total);
      break;
    }
    case View::kPair:
      scr_.clear();
      scr_.set_title("PAIR DOCK");
      scr_.add("CODE:");
      scr_.add(fp_);
      scr_.add("");
      scr_.add("PRESS OK");
      scr_.add("ON DOCK");
      break;
    case View::kRestoreRx: restore_progress(); break;
    case View::kRestoreCode:
      scr_.clear();
      scr_.set_title("RESTORE");
      scr_.add("CODE:");
      scr_.add(fp_);
      scr_.add("");
      scr_.add("SAME AS");
      scr_.add("DOCK?");
      scr_.add("ENT: YES");
      scr_.add("U+D: NO");
      break;
    case View::kRestoreReplace: draw_menu(d_.store.provisioned() ? "REPLACE?" : "RESTORE?", menu_); break;
    case View::kConfirm:
      draw_menu(confirm_q_, menu_);
      if (confirm_name_[0] != '\0') {  // in full: two names can look the same in 10 columns
        scr_.add("");
        add_name(confirm_name_);
      }
      break;
    case View::kMessage:
      scr_.clear();
      scr_.set_title(msg_[0]);
      scr_.add(msg_[1]);
      scr_.add("");
      scr_.add("ENT: OK");
      break;
  }
}

// ------------------------------------------------------------------ setup

void App::start_setup() noexcept {
  menu_.clear();
  menu_.add("NEW VAULT", 0);
  if (docked_) menu_.add("RESTORE", 1);
  go(View::kSetupMenu);
}

void App::start_pin_entry(View v, std::size_t len, bool long_press) noexcept {
  pin_.start(len, long_press);
  go(v);
}

// ------------------------------------------------------------------ input

void App::on_button(Btn b, std::uint32_t now_ms) noexcept {
  last_input_ms_ = now_ms;
  now_ms_ = now_ms;
  if (!display_on_) {
    display_on_ = true;  // the first press only wakes the screen
    draw();
    return;
  }
  // D11: long-press Enter locks at once from any menu while unlocked (not
  // where long press is a PIN symbol, or means "done" while typing a text).
  const bool pin_view = view_ == View::kLocked || view_ == View::kSetupPin || view_ == View::kSetupPinConfirm ||
                        view_ == View::kNewPin || view_ == View::kNewPinConfirm || view_ == View::kRestorePin ||
                        view_ == View::kRestorePinConfirm || view_ == View::kReauth;
  const bool text_view = view_ == View::kNewLabel || view_ == View::kText;
  if (b == Btn::kEnterLong && !pin_view && !text_view && d_.session.unlocked()) {
    if (!text_started()) {
      lock_now();
      return;
    }
    // Hold Enter ended the text one screen ago. Until the entry is saved or
    // given up it is only a slow press: a lock here would throw the text away.
    // On the generated password it is nothing at all, because the first item
    // there types it into the computer.
    if (view_ == View::kNewPreview) return;
    b = Btn::kEnter;
  }
  handle(b, now_ms);
}

void App::handle(Btn b, std::uint32_t now_ms) noexcept {
  switch (view_) {
    // ---------------------------------------------------------- setup
    case View::kSetupMenu:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kEnter) {
        if (menu_.sel() == 1U) {
          start_restore(now_ms);
          return;
        }
        new_vault();
      }
      return;
    case View::kSetupPin:
    case View::kNewPin:
    case View::kRestorePin:
      // Back with nothing typed leaves (the PIN type and length menus are gone).
      if (b == Btn::kBack && pin_.typed() == 0U && view_ != View::kRestorePin) {
        if (view_ == View::kNewPin) { build_settings(); go(View::kSettings); } else start_setup();
        return;
      }
      if (pin_.press(b)) {
        std::memcpy(pin_first_, pin_.buffer(), pin_.length());
        const View v = view_ == View::kSetupPin ? View::kSetupPinConfirm
                     : view_ == View::kNewPin   ? View::kNewPinConfirm
                                                : View::kRestorePinConfirm;
        start_pin_entry(v, new_pin_len_, new_pin_long_);
      } else {
        draw();
      }
      return;
    case View::kSetupPinConfirm:
    case View::kNewPinConfirm:
    case View::kRestorePinConfirm: {
      if (!pin_.press(b)) { draw(); return; }
      const bool same = crypto::ct_equal(pin_first_, pin_.buffer(), pin_.length());
      const View retry = view_ == View::kSetupPinConfirm ? View::kSetupPin
                       : view_ == View::kNewPinConfirm   ? View::kNewPin
                                                         : View::kRestorePin;
      if (!same) {
        crypto::wipe(pin_first_, sizeof(pin_first_));
        pin_.start(new_pin_len_, new_pin_long_);
        message("NO MATCH", "TRY AGAIN", retry);
        return;
      }
      DeviceConfigRecord& c = d_.config.data();
      c.pin_len = static_cast<std::uint8_t>(new_pin_len_);
      c.ui_flags = static_cast<std::uint8_t>(new_pin_long_ ? (c.ui_flags & ~1U) : (c.ui_flags | 1U));
      Status st = Status::kOk;
      if (view_ == View::kSetupPinConfirm) {
        // Make the Backup Key now; it is shown once, then checked.
        if (!d_.trng.fill(setup_key_, sizeof(setup_key_))) {
          message("RNG ERROR", "", View::kSetupMenu);
          return;
        }
        bip39::key_to_words(setup_key_, setup_words_);
        setup_page_ = 0;
        go(View::kSetupWords);
        return;  // PIN kept in pin_ until the quiz passes
      }
      if (view_ == View::kNewPinConfirm) {
        st = d_.session.change_pin(pin_.buffer(), pin_.length());
        if (st == Status::kOk) st = d_.config.save();
        pin_.clear();
        crypto::wipe(pin_first_, sizeof(pin_first_));
        message(st == Status::kOk ? "PIN SAVED" : "NOT SAVED", st == Status::kLowBattery ? "LOW BATT" : "",
                View::kSettings);
        return;
      }
      // Restore: the one commit (D4).
      st = restore_.commit(d_.session, pin_.buffer(), pin_.length());
      pin_.clear();
      crypto::wipe(pin_first_, sizeof(pin_first_));
      if (chip_trouble(st, View::kRestoreReplace)) return;
      if (st != Status::kOk) {
        message("NOT SAVED", st == Status::kLowBattery ? "LOW BATT" : "TRY AGAIN", View::kRestorePin);
        return;
      }
      after_restore(now_ms);
      return;
    }
    case View::kSetupWords:
      if (b == Btn::kEnter) {
        if (++setup_page_ < 4U) { draw(); return; }
        // Quiz: 3 distinct random positions, pick each word from 4 choices.
        std::uint8_t r[3];
        for (int i = 0; i < 3; ++i) {
          do {
            std::uint8_t v = 0;
            if (!d_.trng.fill(&v, 1)) v = static_cast<std::uint8_t>(i * 7);
            r[i] = static_cast<std::uint8_t>(v % 24U);
          } while ((i > 0 && r[i] == r[0]) || (i > 1 && r[i] == r[1]));
          quiz_pos_[i] = r[i];
        }
        quiz_i_ = 0;
      } else if (b == Btn::kBack && setup_page_ > 0U) {
        --setup_page_;
        draw();
        return;
      } else {
        return;
      }
      [[fallthrough]];
    case View::kSetupQuiz:
      if (view_ == View::kSetupQuiz) {
        if (menu_.move(b)) { draw(); return; }
        if (b == Btn::kBack) { setup_page_ = 0; go(View::kSetupWords); return; }
        if (b != Btn::kEnter) return;
        if (menu_.sel() != setup_words_[quiz_pos_[quiz_i_]]) {
          setup_page_ = 0;
          message("WRONG", "SEE WORDS", View::kSetupWords);
          return;
        }
        if (++quiz_i_ == 3U) {
          const Status st = d_.session.provision(pin_.buffer(), pin_.length(), setup_key_);
          pin_.clear();
          crypto::wipe(setup_key_, sizeof(setup_key_));
          crypto::wipe(setup_words_, sizeof(setup_words_));
          if (st == Status::kOk) {
            // The setup time is the floor for a Dock's clock at pairing;
            // without a clock the first Dock pairing sets it.
            std::uint64_t tc = 0;
            if (now_utc(tc)) d_.config.data().last_checkin_utc = tc;
            (void)d_.config.save();
          }
          if (st != Status::kOk) {
            // After a chip error the chip may answer to the words just shown.
            message("SETUP FAIL", st == Status::kLowBattery ? "LOW BATT" : st == Status::kBinderError ? "KEEP WORDS" : "",
                    View::kSetupMenu);
            return;
          }
          std::uint64_t t = 0;
          session_starts(now_ms);
          usage_.reset(now_utc(t) ? t : 0U);
          build_index();
          build_home();
          message("READY", "DOCK+PAIR", View::kHome);
          return;
        }
      }
      {
        // 4 choices: the right word and 3 others, in a TRNG order.
        const std::uint16_t right = setup_words_[quiz_pos_[quiz_i_]];
        std::uint16_t c[4] = {right, 0, 0, 0};
        for (int i = 1; i < 4; ++i) {
          std::uint8_t v[2] = {};
          (void)d_.trng.fill(v, 2);
          c[i] = static_cast<std::uint16_t>(((v[0] << 8) | v[1]) % 2048);
          if (c[i] == right) c[i] = static_cast<std::uint16_t>((c[i] + 1U) % 2048U);
        }
        std::uint8_t sh = 0;
        (void)d_.trng.fill(&sh, 1);
        const int rot = sh % 4;
        menu_.clear();
        for (int i = 0; i < 4; ++i) {
          const std::uint16_t w = c[(i + rot) % 4];
          char word[bip39::kMaxWordLen + 1U];
          char up[ui::kCols + 1U] = {};  // Menu::add reads up to kCols chars
          bip39::word(w, word);
          upper_copy(up, word, bip39::kMaxWordLen);
          menu_.add(up, w);
        }
        go(View::kSetupQuiz);
      }
      return;

    // ---------------------------------------------------------- locked
    case View::kReauth: {
      if (b == Btn::kBack && pin_.typed() == 0U) {
        pin_.clear();
        if (reauth_ == Reauth::kBackup) build_dock_menu(); else build_home();
        return;
      }
      if (!pin_.press(b)) { draw(); return; }
      // A full unlock again: the strike is written first and counts like any
      // other try. The vault key is re-derived; the RAM index is kept.
      const Status st = d_.session.unlock(pin_.buffer(), pin_.length());
      pin_.clear();
      if (st == Status::kOk) {
        if (reauth_ == Reauth::kBackup) start_backup();
        else { build_settings(); go(View::kSettings); }
        chip_note();
      } else if (st == Status::kWiped) {
        full_wipe();
        message("WIPED", "TOO MANY", View::kSetupMenu);
      } else {
        lock_now();  // a wrong PIN here locks the Key
        arm_pin_wait(now_ms);
        if (st == Status::kChipLimit) message("CHIP LIMIT", "24 WORDS", View::kLocked);
        else message(st == Status::kWrongPin ? "WRONG PIN" : "PIN ERROR", "LOCKED", View::kLocked);
      }
      return;
    }
    case View::kLocked: {
      if (b == Btn::kBack && pin_.typed() == 0U) {
        menu_.clear();
        menu_.add("PIN", 0);
        if (docked_) menu_.add("RESTORE", 1);
        menu_.add("24 WORDS", 2);
        go(View::kLockMenu);
        return;
      }
      if (pin_waiting(now_ms)) { pin_.clear(); draw(); return; }  // security D2
      if (!pin_.press(b)) { draw(); return; }
      const Status st = d_.session.unlock(pin_.buffer(), pin_.length());
      pin_.start(pin_len_setting(), long_press_setting());
      if (st != Status::kOk) arm_pin_wait(now_ms);
      if (st == Status::kOk) {
        after_unlock(now_ms);
        chip_note();
      } else if (st == Status::kWiped) {
        full_wipe();
        message("WIPED", "TOO MANY", View::kSetupMenu);
      } else if (st == Status::kWrongPin) {
        char l2[ui::kCols + 1U];
        std::snprintf(l2, sizeof(l2), "%u LEFT", static_cast<unsigned>(d_.session.tries_left()));
        message("WRONG PIN", l2, View::kLocked);
      } else if (st == Status::kChipLimit) {
        message("CHIP LIMIT", "24 WORDS", View::kLocked);
      } else {
        message("NOT TRIED", st == Status::kLowBattery ? "LOW BATT" : "ERROR", View::kLocked);
      }
      return;
    }
    case View::kLockMenu:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting()); return; }
      if (b != Btn::kEnter) return;
      if (menu_.sel() == 1U) {
        start_restore(now_ms);
      } else if (menu_.sel() == 2U) {
        words_.reset();
        go(View::kOverrideWords);
      } else {
        start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting());
      }
      return;
    case View::kOverrideWords:
    case View::kReleaseWords:
    case View::kRestoreWords: {
      const bool release = view_ == View::kReleaseWords;
      const bool restore = view_ == View::kRestoreWords;
      if (b == Btn::kUp || b == Btn::kUpLong) words_.prev();
      else if (b == Btn::kDown || b == Btn::kDownLong) words_.next();
      else if (b == Btn::kEnter) words_.select();
      else if (b == Btn::kBack && !words_.back()) {
        words_.wipe();
        if (restore || release) { restore_.cancel(); ir_rx(false); }
        if (d_.session.unlocked()) build_home(); else start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting());
        if ((restore || release) && !d_.store.provisioned()) start_setup();
        return;
      }
      if (words_.mode() != bip39::WordEntry::Mode::kDone) { draw(); return; }
      std::uint8_t key[32];
      if (!words_.key(key)) {
        crypto::wipe(key, sizeof(key));
        (void)words_.back();
        message("WORD TYPO?", "RECHECK", view_);
        return;
      }
      Status st;
      if (release) {
        st = d_.session.release_chip(key);
      } else if (restore) {
        st = restore_.verify(key);
      } else {
        st = d_.session.unlock_with_backup_key(key);
      }
      crypto::wipe(key, sizeof(key));
      words_.wipe();
      if (release) { after_release(st); return; }
      if (restore) {
        if (st == Status::kOk) {
          if (d_.store.provisioned()) ask_replace(); else restore_pin();
        } else if (restore_.state() == RestoreReceiver::State::kFailed) {
          ir_rx(false);
          message("BAD FILE", "NO RESTORE", d_.store.provisioned() ? View::kLocked : View::kSetupMenu);
        } else {
          message("WRONG", "WORDS", View::kRestoreWords);
        }
        return;
      }
      // The 24 words open the vault like the PIN (a forgotten PIN, or the
      // secure element's try limit reached).
      if (st != Status::kOk) {
        message("WRONG", "WORDS", View::kLocked);
        return;
      }
      after_unlock(now_ms);
      chip_note();
      return;
    }

    // ---------------------------------------------------------- vault
    case View::kHome:
      if (menu_.move(b)) { draw(); return; }
      if (b != Btn::kEnter) return;
      switch (menu_.sel()) {
        case 0xF000U: build_browse(true); break;
        case 0xF001U: build_browse(false); break;
        case 0xF002U: start_new(); break;
        case 0xF003U: build_dock_menu(); break;
        case 0xF004U: start_reauth(Reauth::kSettings); break;
        case 0xF005U: lock_now(); break;
        default: open_entry(menu_.sel()); break;
      }
      return;
    case View::kBrowse:
      if (b == Btn::kBack) { build_home(); return; }
      if (b == Btn::kEnter) {
        if (n_list_ > 0U) open_entry(index_[list_[list_pos_]].slot);
        return;
      }
      browse_move(b);
      draw();
      return;
    case View::kEntry:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { crypto::wipe(&cur_, sizeof(cur_)); build_home(); return; }
      if (b != Btn::kEnter) return;
      switch (menu_.sel()) {
        case 0: type_entry(false, now_ms); break;
        case 1: type_entry(true, now_ms); break;
        case 2: go(View::kTotp); break;
        case 3: {
          cur_.entry_flags = static_cast<std::uint16_t>(cur_.entry_flags ^ kFlagFavorite);
          cur_.usage_count = static_cast<std::uint16_t>(cur_.usage_count + usage_.pending(cur_slot_));
          const Status st = d_.session.write_entry(cur_slot_, cur_);
          if (st == Status::kOk) {
            usage_.forget(cur_slot_);  // saved with the entry anyway (D1)
            build_index();
            build_entry_menu();
            go(View::kEntry);
          } else {
            cur_.entry_flags = static_cast<std::uint16_t>(cur_.entry_flags ^ kFlagFavorite);
            message("NOT SAVED", st == Status::kLowBattery ? "LOW BATT" : "", View::kEntry);
          }
          break;
        }
        case 4: confirm("DELETE?", Act::kDeleteEntry, View::kEntry, cur_.label); break;
        case 5: build_edit_menu(); go(View::kEdit); break;
        default: break;
      }
      return;
    case View::kTotp:
      if (b == Btn::kBack) { build_entry_menu(); go(View::kEntry); return; }
      if (b == Btn::kEnter) {
        std::uint64_t t = 0;
        if (!now_utc(t)) return;
        char code[kTotpDigits];
        const std::uint8_t* key = nullptr;
        std::size_t key_len = 0;
        if (!totp_key(cur_, key, key_len)) return;
        format_code(totp(key, key_len, t), kTotpDigits, code);
        knd::proto::HidKeystroke keys[kTotpDigits];
        bool ok = true;
        for (std::size_t i = 0; i < kTotpDigits; ++i) ok = ascii_to_hid_us(code[i], keys[i]) && ok;
        if (ok && ensure_comms(now_ms)) {
          entry_typed_ = d_.comms.type_keys(keys, kTotpDigits) == Status::kOk;
          usage_.note_use(cur_slot_);
          note_typed(now_ms);
          draw();
        }
        crypto::wipe(code, sizeof(code));
        crypto::wipe(keys, sizeof(keys));
      }
      return;

    // ---------------------------------------------------------- new entry
    case View::kNewRecipe:
    case View::kNewUser:
    case View::kNewLabel:
    case View::kNewPreview:
    case View::kText:
    case View::kCheck:
    case View::kKeepOld:
    case View::kOwnEntry:
    case View::kEdit:
    case View::kUsers:
    case View::kUserCard:
    case View::kUsedBy: handle_add_edit(b, now_ms); return;

    // ---------------------------------------------------------- settings
    case View::kSettings:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { build_home(); return; }
      if (b != Btn::kEnter) return;
      switch (menu_.sel()) {
        case 0:
          new_pin_len_ = ui::kPinMinLen;  // security D2: 10 presses, 6 symbols
          new_pin_long_ = true;
          start_pin_entry(View::kNewPin, new_pin_len_, new_pin_long_);
          break;
        case 1: {
          DeviceConfigRecord& c = d_.config.data();
          c.output = static_cast<std::uint8_t>((c.output + 1U) % 5U);
          (void)d_.config.save();
          if (d_.comms.powered()) d_.comms.power_down();  // next inject uses the new output
          comms_timer_ = false;
          char out[ui::kCols + 1U];
          if (c.output >= 4U) std::snprintf(out, sizeof(out), "OUT: USB"); else std::snprintf(out, sizeof(out), "OUT: BLE%c", static_cast<char>('1' + c.output));
          std::snprintf(menu_.text[1], sizeof(menu_.text[1]), "%s", out);
          draw();
          break;
        }
        case 2: {
          if (d_.config.data().output >= 4U) { message("USB MODE", "NO PAIRING", View::kSettings); break; }
          char pk[6];
          if (!make_passkey(d_.trng, pk)) { message("RNG ERROR", "", View::kSettings); break; }
          d_.comms.power_up(false);
          const Status st = d_.comms.pair(d_.config.data().output, pk);
          comms_timer_ = true;
          comms_off_at_ = now_ms + kCommsOffMs * 3U;  // time to type it on the host
          std::snprintf(msg_[0], sizeof(msg_[0]), "%.3s %.3s", pk, pk + 3);
          crypto::wipe(pk, sizeof(pk));
          if (st != Status::kOk) { message("COMMS ERR", "", View::kSettings); break; }
          go(View::kBlePair);
          break;
        }
        case 3: confirm("WIPE ALL?", Act::kWipeAll, View::kSettings); break;
        case 4: build_users(false); go(View::kUsers); break;
        default: break;
      }
      return;
    case View::kBlePair:
      if (b == Btn::kBack || b == Btn::kEnter) {
        crypto::wipe(msg_[0], sizeof(msg_[0]));
        go(View::kSettings);
      }
      return;

    // ---------------------------------------------------------- dock
    case View::kDock:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { build_home(); return; }
      if (b != Btn::kEnter) return;
      switch (menu_.sel()) {
        case 0: start_checkin(now_ms); break;
        case 1: start_reauth(Reauth::kBackup); break;
        case 2: start_restore(now_ms); break;
        case 3: start_pair(now_ms); break;
        default: break;
      }
      return;
    case View::kCheckin:
      if (b == Btn::kBack) { checkin_.cancel(); ir_rx(false); build_dock_menu(); }
      return;
    case View::kBackup:
      if (b == Btn::kBack) {
        finish_backup();
        build_dock_menu();
      }
      return;
    case View::kPair:
      if (b == Btn::kBack) { pairing_.cancel(); ir_rx(false); build_dock_menu(); }
      return;
    case View::kRestoreRx:
      if (b == Btn::kBack) {
        restore_.cancel();
        ir_rx(false);
        if (d_.session.unlocked()) build_dock_menu();
        else if (d_.store.provisioned()) start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting());
        else start_setup();
      }
      return;
    case View::kRestoreCode:
      if (b == Btn::kBack) {
        restore_.cancel();
        ir_rx(false);
        message("STOPPED", "", d_.session.unlocked() ? View::kHome : (d_.store.provisioned() ? View::kLocked : View::kSetupMenu));
        return;
      }
      if (b != Btn::kEnter) return;
      ir_rx(false);  // transfer is over
      if (restore_.state() == RestoreReceiver::State::kFailed) {
        message("BAD FILE", "NO RESTORE", d_.session.unlocked() ? View::kHome : View::kLocked);
        return;
      }
      words_.reset();  // all 24 words are typed here (security D4)
      go(View::kRestoreWords);
      return;
    case View::kRestoreReplace:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kEnter && menu_.sel() == 1U) {
        restore_pin();
      } else if (b == Btn::kEnter || b == Btn::kBack) {
        restore_.cancel();
        if (!d_.store.provisioned()) { start_setup(); return; }
        message("KEPT OLD", "VAULT", d_.session.unlocked() ? View::kHome : View::kLocked);
      }
      return;

    // ---------------------------------------------------------- generic
    case View::kConfirm:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack || (b == Btn::kEnter && menu_.sel() == 0U)) {
        if (confirm_back_ == View::kEntry) build_entry_menu();
        if (confirm_back_ == View::kNewPreview) build_preview();
        if (confirm_back_ == View::kSettings) build_settings();
        if (confirm_back_ == View::kEdit) build_edit_menu();
        if (confirm_back_ == View::kUserCard) build_card_menu();
        if (confirm_back_ == View::kCheck) build_check();
        go(confirm_back_);
        return;
      }
      if (b == Btn::kEnter) do_act(act_, now_ms);
      return;
    case View::kMessage:
      if (b == Btn::kEnter || b == Btn::kBack) {
        switch (msg_next_) {
          case View::kHome: build_home(); break;
          case View::kSettings: build_settings(); go(View::kSettings); break;
          case View::kSetupMenu: start_setup(); break;
          case View::kLocked: start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting()); break;
          case View::kEntry: build_entry_menu(); go(View::kEntry); break;
          case View::kDock: build_dock_menu(); break;
          case View::kEdit: build_edit_menu(); go(View::kEdit); break;
          case View::kUsers: build_users(false); go(View::kUsers); break;
          case View::kSetupPin:
          case View::kNewPin:
          case View::kRestorePin: start_pin_entry(msg_next_, new_pin_len_, new_pin_long_); break;
          case View::kSetupWords: setup_page_ = 0; go(View::kSetupWords); break;
          case View::kRestoreWords:  // keep what was typed after a typo
            go(View::kRestoreWords);
            break;
          case View::kOverrideWords: go(View::kOverrideWords); break;
          case View::kRestoreReplace: ask_replace(); break;
          case View::kCheckin:  // these four only after chip_note(), and the Key may have been lifted
          case View::kBackup:
          case View::kPair:
          case View::kRestoreRx:
            if (!docked_) build_home();
            else if (msg_next_ == View::kCheckin) start_checkin(now_ms);
            else go(msg_next_);
            break;
          default: go(msg_next_); break;
        }
      }
      return;
  }
}

void App::do_act(Act a, std::uint32_t now_ms) noexcept {
  switch (a) {
    case Act::kDeleteEntry: {
      const Status st = d_.session.delete_entry(cur_slot_);
      usage_.forget(cur_slot_);
      crypto::wipe(&cur_, sizeof(cur_));
      build_index();
      message(st == Status::kOk ? "DELETED" : "NOT DONE", st == Status::kLowBattery ? "LOW BATT" : "", View::kHome);
      break;
    }
    case Act::kInjectAgain:
      build_preview();
      if (type_record(draft_, draft_slot_, false, now_ms, View::kNewPreview)) go(View::kNewPreview);
      break;
    case Act::kDelete2fa: {
      begin_edit();
      clear_totp_key(draft_);
      const Status st = write_edit();
      if (st == Status::kOk) cur_ = draft_;
      reset_draft();
      if (st == Status::kOk) message("DELETED", "", View::kEntry);
      else not_saved(st, View::kEdit);
      break;
    }
    case Act::kDeleteCard: {
      const int i = find_card(card_id_);
      const Status st = i < 0 ? Status::kEmpty : d_.session.delete_entry(cards_[i].slot);
      reset_draft();
      build_index();
      message(st == Status::kOk ? "DELETED" : "NOT DONE", st == Status::kLowBattery ? "LOW BATT" : "", View::kUsers);
      break;
    }
    case Act::kDiscard: discard_text(); break;
    case Act::kWipeAll:
      full_wipe();
      // The wipe frees the chip. If that failed, the next vault needs this one's words.
      message("WIPED", d_.session.chip_free_for(nullptr) == Status::kOk ? "" : "KEEP WORDS", View::kSetupMenu);
      break;
    default:
      build_home();
      break;
  }
}

// ------------------------------------------------------------------ PIN chip (ATECC608B try limit)

void App::new_vault() noexcept {
  // Before the PIN and the 24 words: a chip that belongs to another vault or
  // doesn't work would only fail the setup at its very end.
  if (chip_trouble(d_.session.chip_free_for(nullptr), View::kSetupMenu)) return;
  new_pin_len_ = ui::kPinMinLen;  // security D2: 10 presses, 6 symbols
  new_pin_long_ = true;
  start_pin_entry(View::kSetupPin, new_pin_len_, new_pin_long_);
}

void App::ask_replace() noexcept {
  menu_.clear();
  menu_.add("NO", 0);
  menu_.add("YES", 1);
  go(View::kRestoreReplace);
}

void App::restore_pin() noexcept {
  // After "replace vault?", not before it: freeing the chip takes the try limit
  // off the old vault, so do that only for someone who gives that vault up.
  if (chip_trouble(d_.session.chip_free_for(restore_.owner_root()), View::kRestoreReplace)) return;
  new_pin_len_ = ui::kPinMinLen;
  new_pin_long_ = true;
  start_pin_entry(View::kRestorePin, new_pin_len_, new_pin_long_);
}

bool App::chip_trouble(Status st, View back) noexcept {
  switch (st) {
    case Status::kChipBound:
      words_.reset();
      message("OLD VAULT", "24 WORDS", View::kReleaseWords);
      return true;
    case Status::kChipSetup: message("CHIP", "NOT SET UP", back); return true;
    case Status::kChipLimit:
    case Status::kBinderError: message("CHIP ERROR", "", back); return true;
    default: return false;
  }
}

void App::after_release(Status st) noexcept {
  if (st == Status::kAuthFailed) message("WRONG", "WORDS", View::kReleaseWords);
  else if (st != Status::kOk) message("CHIP ERROR", "", View::kReleaseWords);
  else if (restore_.state() == RestoreReceiver::State::kVerified) restore_pin();
  else new_vault();
}

void App::chip_note() noexcept {
  if (!d_.session.unlocked() || d_.session.limit_refilled()) return;
  char l2[ui::kCols + 1U];
  std::snprintf(l2, sizeof(l2), "%u LEFT", static_cast<unsigned>(d_.session.tries_left()));
  message("PIN CHIP", l2, view_ == View::kMessage ? msg_next_ : view_);  // then on to what is up now
}

// ------------------------------------------------------------------ unlock / lock

// The D1 limits count from here.
void App::session_starts(std::uint32_t now_ms) noexcept {
  unlocked_at_ = now_ms;
  type_lock_ = false;
  cap_due_ = false;
  text_lost_ = false;
  entry_typed_ = false;
}

void App::after_unlock(std::uint32_t now_ms) noexcept {
  session_starts(now_ms);
  std::uint64_t t = 0;
  const bool tv = now_utc(t);
  usage_.reset(tv ? t : 0U);
  build_index();
  if (docked_) {
    build_dock_menu();
    start_checkin(now_ms);  // docked while locked: check in now that K_DOCK can be opened
    return;
  }
  build_home();
}

void App::finish_backup() noexcept {
  // Security D6: remember when a Backup was last sent in full, for the
  // home-screen reminder. The Key cannot see the Dock's "saved", so one full
  // loop of frames counts.
  std::uint64_t t = 0;
  if (exporter_ != nullptr && backup_loops_ >= 1U && now_utc(t)) (void)d_.config.note_backup(t);
  exporter_ = nullptr;
}

void App::lock_now() noexcept {
  if (d_.session.unlocked() && text_started()) text_lost_ = true;
  type_lock_ = false;
  cap_due_ = false;
  entry_typed_ = false;
  flush_usage();
  checkin_.cancel();
  pairing_.cancel();
  exporter_ = nullptr;
  if (restore_.state() != RestoreReceiver::State::kIdle) restore_.cancel();
  ir_rx(false);
  if (d_.comms.powered()) d_.comms.power_down();
  comms_timer_ = false;
  d_.session.lock();
  crypto::wipe(index_, sizeof(index_));
  n_index_ = 0;
  crypto::wipe(cards_, sizeof(cards_));
  n_cards_ = 0;
  n_list_ = 0;
  crypto::wipe(&cur_, sizeof(cur_));
  reset_draft();
  crypto::wipe(&menu_, sizeof(menu_));  // names and usernames
  crypto::wipe(confirm_name_, sizeof(confirm_name_));
  crypto::wipe(msg_, sizeof(msg_));
  words_.wipe();
  pin_.clear();
  if (!d_.store.provisioned()) {
    start_setup();
  } else {
    start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting());
  }
}

void App::flush_usage() noexcept {
  if (!d_.session.unlocked()) return;
  std::uint64_t t = 0;
  if (now_utc(t) && usage_.due(t)) (void)usage_.flush(d_.session, t);
}

void App::full_wipe() noexcept {
  // Hard Wipe (project_spec.md §5.1): Comms bonds, vault, strike log, config.
  d_.comms.power_up(false);
  (void)d_.comms.wipe_bonds();
  d_.comms.power_down();
  comms_timer_ = false;
  (void)d_.session.wipe();
  (void)d_.config.erase_all();
  d_.config.load();
  (void)d_.config.ensure_key_id(d_.trng);
  crypto::wipe(index_, sizeof(index_));
  n_index_ = 0;
  crypto::wipe(cards_, sizeof(cards_));
  n_cards_ = 0;
  n_list_ = 0;
  crypto::wipe(&cur_, sizeof(cur_));
  reset_draft();
  crypto::wipe(&menu_, sizeof(menu_));  // names and usernames
  crypto::wipe(confirm_name_, sizeof(confirm_name_));
  type_lock_ = cap_due_ = text_lost_ = entry_typed_ = false;
}

// ------------------------------------------------------------------ vault index

void App::build_index() noexcept {
  crypto::wipe(index_, sizeof(index_));
  n_index_ = 0;
  n_cards_ = 0;
  hidden_uses_ = 0;
  for (std::uint16_t s = 0; s < kMaxIndex; ++s) {
    if (!d_.store.slot_in_use(s)) continue;
    EntryPlaintext e{};
    if (d_.session.read_entry(s, e) != Status::kOk) continue;
    if (!known_flags(e)) {  // from newer firmware: leave it alone, and the username it may have
      std::uint8_t id = 0;
      if (user_kind(e, id) == UserKind::kCard && id < kMaxUserCards) hidden_uses_ |= 1U << id;
      crypto::wipe(&e, sizeof(e));
      continue;
    }
    if (is_user_card(e)) {  // a saved username, not an account
      if (n_cards_ < kMaxUserCards) cards_[n_cards_++] = Card{s, e.username[1]};
      crypto::wipe(&e, sizeof(e));
      continue;
    }
    IndexItem& it = index_[n_index_++];
    it.slot = s;
    it.flags = e.entry_flags;
    it.count = static_cast<std::uint16_t>(e.usage_count + usage_.pending(s));
    std::memcpy(it.label, e.label, sizeof(it.label));
    it.label[sizeof(it.label) - 1U] = '\0';
    crypto::wipe(&e, sizeof(e));
  }
}

void App::build_home() noexcept {
  menu_.clear();
  // Top 5: favourites first, then most used.
  bool taken[kMaxIndex] = {};
  for (std::size_t k = 0; k < kTopN; ++k) {
    int best = -1;
    for (std::size_t i = 0; i < n_index_; ++i) {
      if (taken[i]) continue;
      const IndexItem& a = index_[i];
      const std::uint16_t pc = static_cast<std::uint16_t>(a.count + usage_.pending(a.slot) - 0U);
      if (best < 0) { best = static_cast<int>(i); continue; }
      const IndexItem& b = index_[best];
      const bool af = (a.flags & kFlagFavorite) != 0U, bf = (b.flags & kFlagFavorite) != 0U;
      const std::uint16_t bc = static_cast<std::uint16_t>(b.count + usage_.pending(b.slot));
      if ((af && !bf) || (af == bf && pc > bc)) best = static_cast<int>(i);
    }
    if (best < 0) break;
    taken[best] = true;
    char t[ui::kCols + 1U];
    t[0] = (index_[best].flags & kFlagFavorite) != 0U ? '*' : ' ';
    short_name(index_[best].label, ui::kCols - 1U, t + 1);
    menu_.add(t, index_[best].slot);
  }
  menu_.add("[A-M]", 0xF000U);
  menu_.add("[N-Z]", 0xF001U);
  menu_.add("+ NEW", 0xF002U);
  if (docked_) menu_.add("DOCK", 0xF003U);
  menu_.add("SETTINGS", 0xF004U);
  menu_.add("LOCK", 0xF005U);
  go(View::kHome);
}

void App::open_entry(std::uint16_t slot) noexcept {
  if (slot == 0xFFFFU) return;
  if (d_.session.read_entry(slot, cur_) != Status::kOk) {
    message("READ ERR", "", View::kHome);
    return;
  }
  cur_slot_ = slot;
  entry_typed_ = false;
  build_entry_menu();
  go(View::kEntry);
}

void App::build_entry_menu() noexcept {
  menu_.clear();
  if (has_password(cur_)) {
    menu_.add("TYPE PASS", 0);
    char user[kMaxUserChars + 1U];
    if (user_text(cur_, user)) menu_.add("USER+PASS", 1);
    crypto::wipe(user, sizeof(user));
  }
  if ((cur_.entry_flags & kFlagHasTotp) != 0U) menu_.add("2FA CODE", 2);
  menu_.add((cur_.entry_flags & kFlagFavorite) != 0U ? "UNFAV" : "FAVORITE", 3);
  menu_.add("EDIT", 5);
  menu_.add("DELETE", 4);
}

bool App::ensure_comms(std::uint32_t now_ms) noexcept {
  const std::uint8_t out = d_.config.data().output;
  if (!d_.comms.powered()) {
    d_.comms.power_up(out >= 4U);
    const Status st = out >= 4U ? d_.comms.mode_usb() : d_.comms.mode_ble(out);
    if (st != Status::kOk) {
      d_.comms.power_down();
      return false;
    }
  }
  comms_timer_ = true;
  comms_off_at_ = now_ms + kCommsOffMs;
  return true;
}

void App::start_reauth(Reauth r) noexcept {
  reauth_ = r;
  pin_.start(pin_len_setting(), long_press_setting());
  go(View::kReauth);
}

void App::build_settings() noexcept {
  menu_.clear();
  menu_.add("NEW PIN", 0);
  char out[ui::kCols + 1U];
  const std::uint8_t o = d_.config.data().output;
  if (o >= 4U) std::snprintf(out, sizeof(out), "OUT: USB"); else std::snprintf(out, sizeof(out), "OUT: BLE%u", static_cast<unsigned>(o + 1U));
  menu_.add(out, 1);
  menu_.add("PAIR HOST", 2);
  menu_.add("USERNAMES", 4);
  menu_.add("WIPE ALL", 3);
}

void App::note_typed(std::uint32_t now_ms) noexcept {
  // Security D1 (Roshan's rule): once something has been typed, the Key locks
  // 30 s later whatever the user does; typing again restarts the 30 s.
  type_lock_ = true;
  type_lock_at_ = now_ms + kLockAfterTypeMs;
}

void App::type_entry(bool with_user, std::uint32_t now_ms) noexcept {
  if (!type_record(cur_, cur_slot_, with_user, now_ms, View::kEntry)) return;
  entry_typed_ = true;
  draw();  // says so, and that the Key locks soon
}

// Types a password (and its username). False when nothing went out; the
// message for that is then already on the screen and leads to `back`.
bool App::type_record(const EntryPlaintext& rec, std::uint16_t slot, bool with_user, std::uint32_t now_ms,
                      View back) noexcept {
  EntryPlaintext e = rec;
  e.entry_flags = static_cast<std::uint16_t>(with_user ? (e.entry_flags | kFlagTypeUsername)
                                                       : (e.entry_flags & ~kFlagTypeUsername));
  char user[kMaxUserChars + 1U] = {};
  Status st = Status::kInvalidArgument;
  if ((!with_user || user_text(rec, user)) && ensure_comms(now_ms)) st = d_.comms.type_entry(e, user);
  crypto::wipe(&e, sizeof(e));
  crypto::wipe(user, sizeof(user));
  if (st != Status::kOk) {
    message("NOT TYPED", "", back);
    return false;
  }
  if (slot != kNoSlot) usage_.note_use(slot);
  note_typed(now_ms);
  return true;
}

void App::show_totp() noexcept {
  scr_.clear();
  char t[ui::kCols + 1U];
  short_name(cur_.label, ui::kCols, t);
  upper_copy(t, t, ui::kCols);
  scr_.set_title(t);
  std::uint64_t now = 0;
  if (!now_utc(now)) {
    scr_.add("NO CLOCK");
    scr_.add("DOCK FIRST");
    back_hint();
    return;
  }
  const std::uint8_t* key = nullptr;
  std::size_t key_len = 0;
  if (!totp_key(cur_, key, key_len)) return;
  char code[kTotpDigits + 1U] = {};
  format_code(totp(key, key_len, now), kTotpDigits, code);
  scr_.big = true;
  char a[4] = {code[0], code[1], code[2], 0};
  char b[4] = {code[3], code[4], code[5], 0};
  scr_.add(a);
  scr_.add(b);
  crypto::wipe(code, sizeof(code));
  scr_.add("");
  scr_.add("ENT: TYPE");
  scr_.add("U+D: BACK");
  lock_hint();
  const std::uint32_t left = totp_seconds_left(now);
  scr_.progress = static_cast<std::uint8_t>(left * 100U / kTotpStepSeconds);
}

// ------------------------------------------------------------------ dock

void App::on_dock(bool docked, std::uint32_t now_ms) noexcept {
  if (docked == docked_) return;
  docked_ = docked;
  last_input_ms_ = now_ms;
  display_on_ = true;
  if (!docked) {
    // Lifted: every IR session ends (the Hall switch also cut IR power).
    checkin_.cancel();
    pairing_.cancel();
    finish_backup();
    const bool restoring = view_ == View::kRestoreRx;
    if (restoring) restore_.cancel();
    ir_rx(false);
    if (view_ == View::kDock || view_ == View::kCheckin || view_ == View::kBackup || view_ == View::kPair) {
      build_home();
    } else if (restoring) {
      message("LIFTED", "NO RESTORE", d_.session.unlocked() ? View::kHome : (d_.store.provisioned() ? View::kLocked : View::kSetupMenu));
    } else {
      draw();
    }
    return;
  }
  if (job_ != Job::kNone && d_.session.unlocked()) {
    draw();  // don't throw away a half-typed password; DOCK is on the home menu
  } else if (d_.session.unlocked()) {
    build_dock_menu();
    start_checkin(now_ms);  // automatic check-in on docking
  } else if (view_ == View::kSetupMenu) {
    start_setup();
  } else {
    draw();
  }
}

void App::build_dock_menu() noexcept {
  menu_.clear();
  menu_.add("CHECK-IN", 0);
  menu_.add("BACKUP", 1);
  menu_.add("RESTORE", 2);
  menu_.add("PAIR DOCK", 3);
  go(View::kDock);
}

void App::start_checkin(std::uint32_t now_ms) noexcept {
  if (!docked_) {
    message("NOT DOCKED", "", View::kHome);
    return;
  }
  ir_rx(true);
  std::uint8_t frame[kIrMaxFrame];
  std::size_t n = 0;
  const Status st = knd::vault::start_checkin(d_.session, d_.config, d_.trng, checkin_, now_ms, frame, sizeof(frame), n);
  if (st == Status::kEmpty) {
    ir_rx(false);
    message("NO DOCK", "PAIR FIRST", View::kDock);
    return;
  }
  if (st != Status::kOk) {
    ir_rx(false);
    message("ERROR", "", View::kDock);
    return;
  }
  d_.ir.send(frame, n);
  go(View::kCheckin);
}

void App::start_backup() noexcept {
  if (image_.prepare(d_.session) != Status::kOk) {
    message("ERROR", "", View::kDock);
    return;
  }
  ir_rx(false);  // Backup Export is strictly 1-way (invariant 5)
  exporter_ = new (exporter_mem_) BackupExporter(&VaultImage::read_thunk, &image_, kImageBytes,
                                                 d_.store.header().generation);
  backup_fingerprint(exporter_->sha256(), fp_);
  backup_k_ = 0;
  backup_loops_ = 0;
  go(View::kBackup);
}

void App::start_pair(std::uint32_t now_ms) noexcept {
  ir_rx(true);
  if (pairing_.begin(d_.trng, d_.config.key_id(), d_.config.last_checkin_utc(), now_ms) != Status::kOk) {
    ir_rx(false);
    message("RNG ERROR", "", View::kDock);
    return;
  }
  pairing_.fingerprint(fp_);
  go(View::kPair);
}

void App::start_restore(std::uint32_t now_ms) noexcept {
  if (!docked_) {
    message("DOCK THE", "KEY FIRST", d_.session.unlocked() ? View::kHome : View::kLocked);
    return;
  }
  ir_rx(true);
  restore_.start(now_ms);
  go(View::kRestoreRx);
}

void App::restore_progress() noexcept {
  scr_.clear();
  scr_.set_title("RESTORE");
  switch (restore_.state()) {
    case RestoreReceiver::State::kWaitHello:
      scr_.add("PICK THE");
      scr_.add("BACKUP ON");
      scr_.add("THE DOCK");
      break;
    case RestoreReceiver::State::kReceiving: {
      scr_.add("RECEIVING");
      scr_.add(fp_);
      const std::uint32_t total = restore_.total_chunks() == 0U ? 1U : restore_.total_chunks();
      scr_.addf("%u%%", static_cast<unsigned>(restore_.chunks_received() * 100U / total));
      scr_.progress = static_cast<std::uint8_t>(restore_.chunks_received() * 100U / total);
      break;
    }
    default:
      break;
  }
  scr_.add("");
  scr_.add("U+D: STOP");
}

void App::after_restore(std::uint32_t now_ms) noexcept {
  // New vault key: the old sealed K_DOCK can't be opened, so the Key must
  // pair again. A Backup exists by definition, so the reminder restarts.
  DeviceConfigRecord& c = d_.config.data();
  c.dock_paired = 0U;
  std::uint64_t t = 0;
  const bool tv = now_utc(t);
  if (tv) {
    c.last_checkin_utc = t;
    c.last_backup_utc = t;
  }
  (void)d_.config.save();
  ir_rx(false);
  usage_.reset(tv ? t : 0U);
  build_index();
  session_starts(now_ms);
  message("RESTORED", d_.session.limit_refilled() ? fp_ : "CHIP ERROR", View::kHome);
}

void App::on_ir_frame(const IrFrame& f, std::uint32_t now_ms) noexcept {
  if (!docked_) return;
  switch (view_) {
    case View::kCheckin:
      checkin_.on_frame(f);
      break;
    case View::kPair:
      pairing_.on_frame(f);
      break;
    case View::kRestoreRx:
    case View::kRestoreCode: {
      std::uint8_t out[kIrMaxFrame];
      const std::size_t n = restore_.on_frame(f, now_ms, out, sizeof(out));
      if (n > 0U) d_.ir.send(out, n);
      if (view_ == View::kRestoreRx && restore_.state() == RestoreReceiver::State::kReceiving) {
        restore_.fingerprint(fp_);
        if (restore_.chunks_received() % 32U == 0U) draw();
      }
      break;
    }
    default:
      break;
  }
}

// ------------------------------------------------------------------ tick

void App::rtc_reading(std::uint32_t rtc_s, std::uint32_t now_ms) noexcept {
  // Keep the time at which this value was FIRST seen: the awake time since
  // then is what on_wake() holds against the RTC.
  if (rtc_s == rtc_ref_s_) return;
  rtc_ref_s_ = rtc_s;
  rtc_ref_ms_ = now_ms;
}

std::uint32_t App::on_wake(std::uint32_t rtc_before_s, std::uint32_t rtc_after_s) noexcept {
  // Did the RTC count while the Key was awake? now_ms_ is the last tick()
  // before the sleep, and the millisecond clock does not run in STOP2.
  if (rtc_before_s != 0U) {
    rtc_stalled_ = rtc_before_s == rtc_ref_s_ && now_ms_ - rtc_ref_ms_ >= kRtcStallMs;
  }
  const bool known = rtc_before_s != 0U && rtc_after_s != 0U && rtc_after_s >= rtc_before_s && !rtc_stalled_;
  std::uint32_t asleep_ms = 0U;
  if (known) {
    const std::uint32_t asleep_s = rtc_after_s - rtc_before_s;
    asleep_ms = asleep_s >= kMaxSleepMs / 1000U ? kMaxSleepMs : asleep_s * 1000U;
  } else if (d_.session.unlocked()) {
    // Nobody knows how long the Key was asleep, so the timers in tick() can't
    // be trusted with this session: lock it now.
    lock_now();
  }
  // The caller adds asleep_ms to its millisecond clock, so that is the time
  // the reading after the sleep belongs to.
  rtc_reading(rtc_after_s, now_ms_ + asleep_ms);
  return asleep_ms;
}

void App::tick(std::uint32_t now_ms) noexcept {
  now_ms_ = now_ms;
  if (pin_wait_ && !pin_waiting(now_ms)) {
    pin_wait_ = false;
    if (view_ == View::kLocked) draw();  // back to "N TRIES"
  } else if (pin_wait_ && view_ == View::kLocked) {
    draw();  // countdown
  }
  // Comms off 60 s after the last inject (D11).
  if (comms_timer_ && static_cast<std::int32_t>(now_ms - comms_off_at_) >= 0) {
    if (d_.comms.powered()) d_.comms.power_down();
    comms_timer_ = false;
  }

  switch (view_) {
    case View::kCheckin: {
      const CheckinState s = checkin_.poll(now_ms);
      if (s == CheckinState::kWaiting) break;
      ir_rx(false);
      if (s == CheckinState::kOk) {
        (void)record_checkin(d_.config, checkin_);
        (void)d_.rtc.set(checkin_.unix_time_s());  // UTC from the Dock (protocols.md §3.2)
        message("CHECK-IN", "OK", View::kDock);
      } else if (s == CheckinState::kWrongDock) {
        message("WRONG DOCK", "", View::kDock);
      } else if (s == CheckinState::kClockBehind) {
        message("DOCK CLOCK", "IS BEHIND", View::kDock);
      } else if (s == CheckinState::kNoReply) {
        message("NO REPLY", "DOCK TIME?", View::kDock);
      }
      checkin_.cancel();
      break;
    }
    case View::kPair: {
      std::uint8_t out[kIrMaxFrame];
      const std::size_t n = pairing_.poll_tx(now_ms, out, sizeof(out));
      if (n > 0U) d_.ir.send(out, n);
      crypto::wipe(out, sizeof(out));
      if (pairing_.state() == PairState::kConfirmed) {
        const std::uint64_t dock_t = pairing_.dock_time_s();
        const Status st = pairing_.commit(d_.session, d_.config, d_.trng);
        if (st == Status::kOk) (void)d_.rtc.set(dock_t);  // UTC from the Dock, as for a check-in
        ir_rx(false);
        if (st == Status::kOk) message("PAIRED", fp_, View::kDock);
        else message("NOT SAVED", st == Status::kLowBattery ? "LOW BATT" : "", View::kDock);
        pairing_.cancel();
      } else if (pairing_.state() == PairState::kTimedOut) {
        ir_rx(false);
        message("NO OK ON", "THE DOCK", View::kDock);
      } else if (pairing_.state() == PairState::kClockBehind) {
        ir_rx(false);
        message("DOCK CLOCK", "IS BEHIND", View::kDock);
      }
      break;
    }
    case View::kBackup:
      if (exporter_ != nullptr &&
          static_cast<std::uint32_t>(now_ms - backup_sent_ms_) >= knd::ir::tuning().key_backup_frame_gap_ms) {
        // One frame per tick (or per key_backup_frame_gap_ms, bench-tunable);
        // the loop repeats until the Key is lifted (the Dock confirms on its
        // own screen).
        backup_sent_ms_ = now_ms;
        std::uint8_t out[kIrMaxFrame];
        const std::uint32_t loop = exporter_->total_chunks() + 1U;
        const std::size_t n = exporter_->frame(backup_k_ % loop, out, sizeof(out));
        if (n > 0U) d_.ir.send(out, n);
        if (++backup_k_ % loop == 0U) ++backup_loops_;
        if (backup_k_ % 32U == 0U) draw();
      }
      break;
    case View::kRestoreRx: {
      const RestoreReceiver::State s = restore_.poll(now_ms);
      if (s == RestoreReceiver::State::kFailed) {
        ir_rx(false);
        message("RESTORE", restore_.error() == Status::kLowBattery ? "LOW BATT" : "FAILED",
                d_.session.unlocked() ? View::kHome : (d_.store.provisioned() ? View::kLocked : View::kSetupMenu));
      } else if (s == RestoreReceiver::State::kNeedWords) {
        restore_.fingerprint(fp_);
        go(View::kRestoreCode);
      }
      break;
    }
    case View::kRestoreCode:
      (void)restore_.poll(now_ms);
      break;
    case View::kTotp:
      draw();  // seconds bar
      break;
    case View::kEntry:
      if (entry_typed_ && type_lock_) draw();  // seconds until the lock
      break;
    case View::kCheck:
      if (typing_ == Typing::kTotpKey) draw();  // the code changes every 30 s
      break;
    default:
      break;
  }
  if (last_call(now_ms)) draw();  // seconds until the text is lost

  // D11 timers. Long dock transfers keep the Key awake and unlocked.
  const bool busy = view_ == View::kBackup || view_ == View::kRestoreRx || view_ == View::kPair ||
                    view_ == View::kCheckin;
  const std::uint32_t idle = now_ms - last_input_ms_;
  if (!busy && display_on_ && idle >= kDisplayOffMs) display_on_ = false;
  if (!busy && d_.session.unlocked() && idle >= kAutoLockMs) { lock_now(); return; }
  if (d_.session.unlocked()) session_limits(now_ms, busy);
}

// Security D1: 30 s after typing, and a cap of 10 min on any session. Neither
// is reset by button presses. Both wait for a text that was started and isn't
// saved yet, see kTypingCapMs.
void App::session_limits(std::uint32_t now_ms, bool busy) noexcept {
  const bool open = text_started();
  const std::uint32_t age = now_ms - unlocked_at_;
  if (type_lock_ && open) type_lock_at_ = now_ms + kLockAfterTypeMs;
  if (!busy && !cap_due_ && age >= kSessionCapMs) {
    cap_due_ = true;
    cap_waits_ = open;
    cap_at_ = now_ms;
  }
  // Only the text that was open when the cap was reached is waited for:
  // starting another one doesn't buy more time.
  if (!open) cap_waits_ = false;
  if (cap_due_ && cap_waits_) cap_at_ = now_ms + kLockAfterTypeMs;
  if ((type_lock_ && static_cast<std::int32_t>(now_ms - type_lock_at_) >= 0) ||
      (!busy && cap_due_ && static_cast<std::int32_t>(now_ms - cap_at_) >= 0) || (!busy && age >= kTypingCapMs)) {
    lock_now();
    display_on_ = false;
  }
}

std::uint32_t App::text_time_left(std::uint32_t now_ms) const noexcept {
  const std::uint32_t end = cap_due_ && !cap_waits_ ? cap_at_ : unlocked_at_ + kTypingCapMs;
  const auto left = static_cast<std::int32_t>(end - now_ms);
  return left > 0 ? static_cast<std::uint32_t>(left) : 0U;
}

bool App::last_call(std::uint32_t now_ms) const noexcept {
  return d_.session.unlocked() && text_started() && text_time_left(now_ms) <= kLastCallMs;
}

}  // namespace knd::vault
