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

App::~App() { lock_now(); }

void App::begin(std::uint32_t now_ms) noexcept {
  last_input_ms_ = now_ms;
  ir_rx(false);
  DeviceConfigRecord& c = d_.config.data();
  if (!d_.store.provisioned()) {
    // No vault, and no mark of a wipe that got to its end: the battery came
    // out in the middle of one, or VaultSession::begin() has just wiped at
    // the try limit. A Key that never had a vault does this once as well.
    if ((c.ui_flags & kUiWiped) == 0U) finish_wipe();
    (void)d_.config.ensure_key_id(d_.trng);
    start_setup();
  } else {
    if ((c.ui_flags & kUiWiped) != 0U) {  // the save at the end of the setup failed
      c.ui_flags = static_cast<std::uint8_t>(c.ui_flags & ~kUiWiped);
      (void)d_.config.save();
    }
    (void)d_.config.ensure_key_id(d_.trng);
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

void App::confirm(const char* q, Act a, View back) noexcept {
  std::snprintf(confirm_q_, sizeof(confirm_q_), "%s", q);
  act_ = a;
  confirm_back_ = back;
  menu_.clear();
  menu_.add("NO", 0);
  menu_.add("YES", 1);
  go(View::kConfirm);
}

// ------------------------------------------------------------------ drawing

// First line of the "ENTER PIN" screen: what the PIN is asked for.
const char* App::reauth_name(Reauth r) noexcept {
  switch (r) {
    case Reauth::kSettings: return "SETTINGS";
    case Reauth::kBackup: return "BACKUP";
    case Reauth::kPair: return "PAIR DOCK";
    case Reauth::kRestore: return "RESTORE";
  }
  return "";
}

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
      scr_.add(view_ == View::kReauth ? reauth_name(reauth_) : "");
      scr_.add(dots);
      scr_.add("");
      if (view_ == View::kLocked || view_ == View::kReauth) {
        const bool wait = pin_waiting(now_ms_);
        if (wait) {
          const std::uint32_t left_s = (pin_wait_until_ - now_ms_ + 999U) / 1000U;
          if (left_s >= 60U) scr_.addf("WAIT %uM", static_cast<unsigned>((left_s + 59U) / 60U));
          else scr_.addf("WAIT %uS", static_cast<unsigned>(left_s));
        } else {
          scr_.addf("%u TRIES", static_cast<unsigned>(d_.session.attempts_left()));
        }
        if (view_ == View::kReauth) scr_.add("B: CANCEL");
        else if (docked_ && !wait) scr_.add("U+D: MENU");
      } else {
        scr_.add(view_hint(pin_.long_press()));
        const bool locks = view_ == View::kNewPin && pin_after_words_ && pin_.typed() == 0U;
        scr_.add(locks ? "U+D: LOCK" : "U+D: CLEAR");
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
    case View::kHome: {
      std::uint64_t t = 0;
      const bool tv = now_utc(t);
      // Security D6: a reminder only; it never locks or wipes anything.
      const std::uint64_t last = d_.config.last_backup_utc();
      const bool nag = tv && (last == 0U || (t > last && (t - last) / 86400U >= kBackupNagDays));
      draw_menu(nag ? "BACKUP!" : "HOME", menu_);
      break;
    }
    case View::kBrowse: draw_menu("ENTRIES", menu_); break;
    case View::kEntry: {
      char t[ui::kCols + 1U];
      upper_copy(t, cur_.label, ui::kCols);
      draw_menu(t, menu_);
      break;
    }
    case View::kTotp: show_totp(); break;
    case View::kNewRecipe: draw_menu("NEW: TYPE", menu_); break;
    case View::kNewUser: draw_menu("USERNAME", menu_); break;
    case View::kNewLabel: {
      scr_.clear();
      scr_.set_title("NAME");
      scr_.add(picker_.text()[0] != '\0' ? picker_.text() : "_");
      scr_.add("");
      const char* cs = ui::SplitPicker::kCharset;
      char a[ui::kCols + 1U] = {};
      char b[ui::kCols + 1U] = {};
      const std::size_t mid = picker_.mid();
      for (std::size_t i = picker_.lo(), k = 0; i < mid && k < ui::kCols; ++i, ++k) a[k] = cs[i] == ' ' ? '_' : cs[i];
      for (std::size_t i = mid, k = 0; i < picker_.hi() && k < ui::kCols; ++i, ++k) b[k] = cs[i] == ' ' ? '_' : cs[i];
      scr_.addf("UP:%s", a);
      scr_.addf("DN:%s", b);
      scr_.add("");
      scr_.add("ENT: DONE");
      scr_.add("U+D: DEL");
      break;
    }
    case View::kNewPreview: {
      scr_.clear();
      scr_.set_title(ui::recipe_name(recipe_));
      const std::size_t len = std::strlen(cur_.password);
      for (std::size_t o = 0; o < len; o += ui::kCols) {
        char part[ui::kCols + 1U] = {};
        std::memcpy(part, cur_.password + o, (len - o) < ui::kCols ? (len - o) : ui::kCols);
        scr_.add(part);
      }
      scr_.add("");
      const std::size_t first_item = scr_.n_lines;
      for (std::size_t i = 0; i < menu_.n; ++i) {
        const int line = scr_.add(menu_.items[i]);
        if (i == menu_.cursor) scr_.cursor = static_cast<std::int8_t>(line);
      }
      (void)first_item;
      break;
    }
    case View::kSettings: draw_menu("SETTINGS", menu_); break;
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
    case View::kRestoreReplace: draw_menu("REPLACE?", menu_); break;
    case View::kConfirm: draw_menu(confirm_q_, menu_); break;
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

// The words quiz needs random positions and choices, like everything else
// here: no fixed ones as a stand-in. The words shown so far are dropped.
void App::rng_error_in_setup() noexcept {
  wipe_typed();
  message("RNG ERROR", "", View::kSetupMenu);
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
  // where long press is a PIN symbol or a text action).
  const bool pin_view = view_ == View::kLocked || view_ == View::kSetupPin || view_ == View::kSetupPinConfirm ||
                        view_ == View::kNewPin || view_ == View::kNewPinConfirm || view_ == View::kRestorePin ||
                        view_ == View::kRestorePinConfirm || view_ == View::kReauth;
  if (b == Btn::kEnterLong && !pin_view && d_.session.unlocked()) {
    lock_now();
    return;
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
        new_pin_len_ = ui::kPinMinLen;  // security D2: 10 presses, 6 symbols
        new_pin_long_ = true;
        start_pin_entry(View::kSetupPin, new_pin_len_, new_pin_long_);
      }
      return;
    case View::kSetupPin:
    case View::kNewPin:
    case View::kRestorePin:
      // Back with nothing typed leaves (the PIN type and length menus are gone).
      if (b == Btn::kBack && pin_.typed() == 0U && view_ != View::kRestorePin) {
        if (view_ == View::kSetupPin) start_setup();
        else if (pin_after_words_) lock_now();  // no new PIN, no open vault: the words are needed again
        else { build_settings(); go(View::kSettings); }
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
      crypto::wipe(pin_first_, sizeof(pin_first_));
      const View retry = view_ == View::kSetupPinConfirm ? View::kSetupPin
                       : view_ == View::kNewPinConfirm   ? View::kNewPin
                                                         : View::kRestorePin;
      if (!same) {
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
        if (!d_.trng.fill(setup_key_, sizeof(setup_key_))) { rng_error_in_setup(); return; }
        bip39::key_to_words(setup_key_, setup_words_);
        setup_page_ = 0;
        go(View::kSetupWords);
        return;  // PIN kept in pin_ until the quiz passes
      }
      if (view_ == View::kNewPinConfirm) {
        st = d_.session.change_pin(pin_.buffer(), pin_.length());
        // The new PIN counts from here on. The config record only repeats its
        // length and type, so a failed save there must not say NOT SAVED.
        if (st == Status::kOk) (void)d_.config.save();
        pin_.clear();
        // After the 24 words this is where the open vault begins. If the PIN
        // could not be saved, its owner still has none to give: this session
        // goes on without the PIN questions (start_reauth), so that they can
        // try again in Settings or make a Backup.
        const View next = !pin_after_words_ ? View::kSettings : docked_ ? View::kDock : View::kHome;
        if (st == Status::kOk) words_session_ = false;
        else if (pin_after_words_) words_session_ = true;
        pin_after_words_ = false;
        message(st == Status::kOk ? "PIN SAVED" : "NOT SAVED", st == Status::kLowBattery ? "LOW BATT" : "", next);
        return;
      }
      // Restore: the one commit (D4).
      st = restore_.commit(d_.session, pin_.buffer(), pin_.length());
      pin_.clear();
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
            if (!d_.trng.fill(&v, 1)) { rng_error_in_setup(); return; }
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
          wipe_typed();
          if (st == Status::kOk) {
            // The setup time is the floor for a Dock's clock at pairing;
            // without a clock the first Dock pairing sets it.
            std::uint64_t tc = 0;
            DeviceConfigRecord& c = d_.config.data();
            if (now_utc(tc)) c.last_checkin_utc = tc;
            c.ui_flags = static_cast<std::uint8_t>(c.ui_flags & ~kUiWiped);
            (void)d_.config.save();
          }
          if (st != Status::kOk) {
            message("SETUP FAIL", st == Status::kLowBattery ? "LOW BATT" : "", View::kSetupMenu);
            return;
          }
          open_session(now_ms);  // the 10 min cap counts from here, however long the setup took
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
          if (!d_.trng.fill(v, 2)) { rng_error_in_setup(); return; }
          c[i] = static_cast<std::uint16_t>(((v[0] << 8) | v[1]) % 2048);
          if (c[i] == right) c[i] = static_cast<std::uint16_t>((c[i] + 1U) % 2048U);
        }
        std::uint8_t sh = 0;
        if (!d_.trng.fill(&sh, 1)) { rng_error_in_setup(); return; }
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
        if (!d_.session.unlocked()) start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting());
        else if (reauth_ == Reauth::kSettings) build_home();
        else build_dock_menu();
        return;
      }
      if (pin_waiting(now_ms)) { pin_.clear(); draw(); return; }  // security D2: asked on the lock screen
      if (!pin_.press(b)) { draw(); return; }
      // A full unlock again: the strike is written first and counts like any
      // other try. The vault key is re-derived; the RAM index is kept.
      const Status st = d_.session.unlock(pin_.buffer(), pin_.length());
      pin_.clear();
      if (st == Status::kOk) {
        reauth_action(now_ms);
      } else if (st == Status::kWiped) {
        full_wipe();
        message("WIPED", "TOO MANY", View::kSetupMenu);
      } else {
        lock_now();  // a wrong PIN here locks the Key
        arm_pin_wait(now_ms);
        message(st == Status::kWrongPin     ? "WRONG PIN"
                : st == Status::kLowBattery ? "LOW BATT"  // not tried
                                            : "PIN ERROR",
                "LOCKED", View::kLocked);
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
        open_session(now_ms);
        after_unlock(now_ms);
      } else if (st == Status::kWiped) {
        full_wipe();
        message("WIPED", "TOO MANY", View::kSetupMenu);
      } else if (st == Status::kWrongPin) {
        char l2[ui::kCols + 1U];
        std::snprintf(l2, sizeof(l2), "%u LEFT", static_cast<unsigned>(d_.session.attempts_left()));
        message("WRONG PIN", l2, View::kLocked);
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
        start_reauth(Reauth::kRestore);  // this menu only exists with a vault on the Key
      } else if (menu_.sel() == 2U) {
        words_.reset();
        go(View::kOverrideWords);
      } else {
        start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting());
      }
      return;
    case View::kOverrideWords:
    case View::kRestoreWords: {
      const bool restore = view_ == View::kRestoreWords;
      if (b == Btn::kUp || b == Btn::kUpLong) words_.prev();
      else if (b == Btn::kDown || b == Btn::kDownLong) words_.next();
      else if (b == Btn::kEnter) words_.select();
      else if (b == Btn::kBack && !words_.back()) {
        words_.wipe();
        if (restore) { restore_.cancel(); ir_rx(false); }
        if (d_.session.unlocked()) build_home(); else start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting());
        if (restore && !d_.store.provisioned()) start_setup();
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
      if (restore) {
        st = restore_.verify(key);
      } else {
        st = d_.session.unlock_with_backup_key(key);
      }
      crypto::wipe(key, sizeof(key));
      words_.wipe();
      if (restore) {
        if (st == Status::kOk) {
          menu_.clear();
          menu_.add("NO", 0);
          menu_.add("YES", 1);
          if (d_.store.provisioned()) go(View::kRestoreReplace);
          else start_pin_entry(View::kRestorePin, new_pin_len_ = ui::kPinMinLen, new_pin_long_ = true);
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
      // Set a new PIN right here: Settings, Backup, Pair and Restore ask for
      // the PIN, which someone who had to use the words has likely forgotten.
      // The step can't be skipped: a vault left open with a PIN nobody knows
      // would only move the problem to the next lock.
      open_session(now_ms);
      pin_after_words_ = true;
      new_pin_len_ = ui::kPinMinLen;
      new_pin_long_ = true;
      start_pin_entry(View::kNewPin, new_pin_len_, new_pin_long_);
      return;
    }

    // ---------------------------------------------------------- vault
    case View::kHome:
      if (menu_.move(b)) { draw(); return; }
      if (b != Btn::kEnter) return;
      switch (menu_.sel()) {
        case 0xF000U: build_browse(true); break;
        case 0xF001U: build_browse(false); break;
        case 0xF002U: {
          menu_.clear();
          for (std::size_t r = 0; r < ui::kRecipeCount; ++r) {
            menu_.add(ui::recipe_name(static_cast<ui::Recipe>(r)), static_cast<std::uint16_t>(r));
          }
          go(View::kNewRecipe);
          break;
        }
        case 0xF003U: build_dock_menu(); break;
        case 0xF004U: start_reauth(Reauth::kSettings); break;
        case 0xF005U: lock_now(); break;
        default: open_entry(menu_.sel()); break;
      }
      return;
    case View::kBrowse:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { build_home(); return; }
      if (b == Btn::kEnter && menu_.n > 0U) open_entry(menu_.sel());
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
        case 4: confirm("DELETE?", Act::kDeleteEntry, View::kEntry); break;
        default: break;
      }
      return;
    case View::kTotp:
      if (b == Btn::kBack) { build_entry_menu(); go(View::kEntry); return; }
      if (b == Btn::kEnter) {
        std::uint64_t t = 0;
        if (!now_utc(t)) return;
        char code[kTotpDigits];
        format_code(totp(cur_.totp_seed, sizeof(cur_.totp_seed), t), kTotpDigits, code);
        knd::proto::HidKeystroke keys[kTotpDigits];
        bool ok = true;
        for (std::size_t i = 0; i < kTotpDigits; ++i) ok = ascii_to_hid_us(code[i], keys[i]) && ok;
        if (ok && ensure_comms(now_ms)) {
          (void)d_.comms.type_keys(keys, kTotpDigits);
          usage_.note_use(cur_slot_);
          note_typed(now_ms);
        }
        crypto::wipe(code, sizeof(code));
        crypto::wipe(keys, sizeof(keys));
      }
      return;

    // ---------------------------------------------------------- new entry
    case View::kNewRecipe:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { build_home(); return; }
      if (b != Btn::kEnter) return;
      recipe_ = static_cast<ui::Recipe>(menu_.sel());
      new_user_ = 0xFFU;
      if (d_.preset_count > 0U) {
        menu_.clear();
        menu_.add("NO USER", 0xFFU);
        for (std::size_t i = 0; i < d_.preset_count && i < Menu::kMax - 1U; ++i) {
          menu_.add(d_.username_presets[i], static_cast<std::uint16_t>(i));
        }
        go(View::kNewUser);
      } else {
        picker_.start();
        go(View::kNewLabel);
      }
      return;
    case View::kNewUser:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { build_home(); return; }
      if (b == Btn::kEnter) {
        new_user_ = static_cast<std::uint8_t>(menu_.sel());
        picker_.start();
        go(View::kNewLabel);
      }
      return;
    case View::kNewLabel:
      if (b == Btn::kBack && picker_.text()[0] == '\0' && picker_.hi() - picker_.lo() == std::strlen(ui::SplitPicker::kCharset)) {
        build_home();
        return;
      }
      if (picker_.press(b)) {
        std::memset(&cur_, 0, sizeof(cur_));
        cur_.entry_flags = kFlagOccupied;
        std::snprintf(cur_.label, sizeof(cur_.label), "%s", picker_.text());
        if (new_user_ != 0xFFU) {
          cur_.entry_flags = static_cast<std::uint16_t>(cur_.entry_flags | kFlagTypeUsername);
          cur_.username[0] = 0xFFU;
          cur_.username[1] = new_user_;
        }
        if (!ui::generate_password(recipe_, d_.trng, cur_.password)) {
          message("RNG ERROR", "", View::kHome);
          return;
        }
        cur_slot_ = 0xFFFFU;
        menu_.clear();
        menu_.add("INJECT", 0);
        menu_.add("REGEN", 2);
        menu_.add("SAVE", 3);
        go(View::kNewPreview);
        return;
      }
      draw();
      return;
    case View::kNewPreview:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { crypto::wipe(&cur_, sizeof(cur_)); build_home(); return; }
      if (b != Btn::kEnter) return;
      switch (menu_.sel()) {
        case 0:
          type_entry(false, now_ms);
          menu_.clear();
          menu_.add("AGAIN", 1);
          menu_.add("REGEN", 2);
          menu_.add("SAVE", 3);
          go(View::kNewPreview);
          break;
        case 1: confirm("TYPE AGAIN", Act::kInjectAgain, View::kNewPreview); break;
        case 2:
          if (!ui::generate_password(recipe_, d_.trng, cur_.password)) message("RNG ERROR", "", View::kHome);
          else draw();
          break;
        case 3: save_new_entry(); break;
        default: break;
      }
      return;

    // ---------------------------------------------------------- settings
    case View::kSettings:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { build_home(); return; }
      if (b != Btn::kEnter) return;
      switch (menu_.sel()) {
        case 0:
          new_pin_len_ = ui::kPinMinLen;  // security D2: 10 presses, 6 symbols
          new_pin_long_ = true;
          pin_after_words_ = false;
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
        case 2: start_reauth(Reauth::kRestore); break;
        case 3: start_reauth(Reauth::kPair); break;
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
        message("BAD FILE", "NO RESTORE", d_.session.unlocked() ? View::kHome : (d_.store.provisioned() ? View::kLocked : View::kSetupMenu));
        return;
      }
      words_.reset();  // all 24 words are typed here (security D4)
      go(View::kRestoreWords);
      return;
    case View::kRestoreReplace:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kEnter && menu_.sel() == 1U) {
        new_pin_len_ = ui::kPinMinLen;
        new_pin_long_ = true;
        start_pin_entry(View::kRestorePin, new_pin_len_, new_pin_long_);
      } else if (b == Btn::kEnter || b == Btn::kBack) {
        restore_.cancel();
        message("KEPT OLD", "VAULT", d_.session.unlocked() ? View::kHome : View::kLocked);
      }
      return;

    // ---------------------------------------------------------- generic
    case View::kConfirm:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack || (b == Btn::kEnter && menu_.sel() == 0U)) {
        if (confirm_back_ == View::kEntry) build_entry_menu();
        if (confirm_back_ == View::kNewPreview) {
          menu_.clear();
          menu_.add("AGAIN", 1);
          menu_.add("REGEN", 2);
          menu_.add("SAVE", 3);
        }
        if (confirm_back_ == View::kSettings) build_settings();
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
          case View::kSetupPin:
          case View::kNewPin:
          case View::kRestorePin: start_pin_entry(msg_next_, new_pin_len_, new_pin_long_); break;
          case View::kSetupWords: setup_page_ = 0; go(View::kSetupWords); break;
          case View::kRestoreWords:  // keep what was typed after a typo
            go(View::kRestoreWords);
            break;
          case View::kOverrideWords: go(View::kOverrideWords); break;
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
      type_entry(false, now_ms);
      menu_.clear();
      menu_.add("AGAIN", 1);
      menu_.add("REGEN", 2);
      menu_.add("SAVE", 3);
      go(View::kNewPreview);
      break;
    case Act::kWipeAll:
      full_wipe();
      message("WIPED", "", View::kSetupMenu);
      break;
    default:
      build_home();
      break;
  }
}

// ------------------------------------------------------------------ unlock / lock

void App::open_session(std::uint32_t now_ms) noexcept {
  unlocked_at_ = now_ms;
  type_lock_ = false;
  pin_wait_ = false;  // still running if the 24 words opened the vault
  std::uint64_t t = 0;
  usage_.reset(now_utc(t) ? t : 0U);
  build_index();
}

void App::after_unlock(std::uint32_t now_ms) noexcept {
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
  type_lock_ = false;
  pin_after_words_ = false;
  words_session_ = false;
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
  crypto::wipe(&cur_, sizeof(cur_));
  wipe_typed();
  if (!d_.store.provisioned()) {
    start_setup();
  } else {
    start_pin_entry(View::kLocked, pin_len_setting(), long_press_setting());
  }
}

// Everything secret that has been typed, or shown during a setup.
void App::wipe_typed() noexcept {
  words_.wipe();
  pin_.clear();
  crypto::wipe(pin_first_, sizeof(pin_first_));
  crypto::wipe(setup_key_, sizeof(setup_key_));
  crypto::wipe(setup_words_, sizeof(setup_words_));
  picker_.start();  // the last name typed
  menu_.clear();
  crypto::wipe(menu_.text, sizeof(menu_.text));  // the quiz's choices
}

bool App::secret_held() const noexcept {
  // A setup in progress keeps its PIN in pin_ until the quiz is passed, so
  // this first line covers the new vault's key and its 24 words as well. The
  // messages in between ("WRONG", "WORD TYPO?") keep what was typed: the
  // view alone says nothing.
  return pin_.typed() > 0U || view_ == View::kSetupPinConfirm || view_ == View::kRestorePinConfirm ||
         words_.words_done() > 0U || words_.typed()[0] != '\0' ||
         restore_.state() == RestoreReceiver::State::kVerified;  // the restored vault's key
}

void App::drop_secret() noexcept {
  // A Restore on a blank Key goes back to the setup menu like Back does.
  const bool restoring = restore_.state() == RestoreReceiver::State::kNeedWords ||
                         restore_.state() == RestoreReceiver::State::kVerified;
  const bool setup = !d_.store.provisioned() && !restoring;
  lock_now();
  // Say it: words already written down belong to a vault that never was.
  if (setup) message("SETUP", "STOPPED", View::kSetupMenu);
  display_on_ = false;
}

void App::flush_usage() noexcept {
  if (!d_.session.unlocked()) return;
  std::uint64_t t = 0;
  if (now_utc(t) && usage_.due(t)) (void)usage_.flush(d_.session, t);
}

void App::full_wipe() noexcept {
  // Hard Wipe (project_spec.md §5.1): vault, strike log, config, Comms bonds.
  // The secrets go first: the bonds take over a second, and a battery pulled
  // in that time must not leave a vault behind.
  (void)d_.session.wipe();
  crypto::wipe(index_, sizeof(index_));
  n_index_ = 0;
  crypto::wipe(&cur_, sizeof(cur_));
  wipe_typed();
  pin_after_words_ = false;
  words_session_ = false;
  finish_wipe();
}

// The part of a full wipe after the vault. begin() runs it again if the power
// went before the mark at the end was saved.
void App::finish_wipe() noexcept {
  (void)d_.config.erase_all();
  d_.config.load();
  d_.comms.power_up(false);
  (void)d_.comms.wipe_bonds();  // waits until Comms has done it
  d_.comms.power_down();
  comms_timer_ = false;
  DeviceConfigRecord& c = d_.config.data();
  c.ui_flags = static_cast<std::uint8_t>(c.ui_flags | kUiWiped);
  (void)d_.config.ensure_key_id(d_.trng);  // saves the mark with the new id
}

// ------------------------------------------------------------------ vault index

void App::build_index() noexcept {
  crypto::wipe(index_, sizeof(index_));
  n_index_ = 0;
  for (std::uint16_t s = 0; s < kMaxIndex; ++s) {
    if (!d_.store.slot_in_use(s)) continue;
    EntryPlaintext e{};
    if (d_.session.read_entry(s, e) != Status::kOk) continue;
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
    std::snprintf(t, sizeof(t), "%c%.9s", (index_[best].flags & kFlagFavorite) != 0U ? '*' : ' ', index_[best].label);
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

void App::build_browse(bool first_half) noexcept {
  // Sorted by label (insertion sort over indices into index_).
  std::uint16_t order[kMaxIndex];
  std::size_t n = 0;
  for (std::size_t i = 0; i < n_index_; ++i) {
    char c = index_[i].label[0];
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    const bool second = c >= 'N' && c <= 'Z';
    if (second == first_half) continue;
    std::size_t j = n++;
    while (j > 0 && std::strncmp(index_[order[j - 1]].label, index_[i].label, 16) > 0) {
      order[j] = order[j - 1];
      --j;
    }
    order[j] = static_cast<std::uint16_t>(i);
  }
  menu_.clear();
  for (std::size_t k = 0; k < n && k < Menu::kMax; ++k) menu_.add(index_[order[k]].label, index_[order[k]].slot);
  if (n == 0U) menu_.add("(EMPTY)", 0xFFFFU);
  go(View::kBrowse);
}

void App::open_entry(std::uint16_t slot) noexcept {
  if (slot == 0xFFFFU) return;
  if (d_.session.read_entry(slot, cur_) != Status::kOk) {
    message("READ ERR", "", View::kHome);
    return;
  }
  cur_slot_ = slot;
  build_entry_menu();
  go(View::kEntry);
}

void App::build_entry_menu() noexcept {
  menu_.clear();
  menu_.add("TYPE PASS", 0);
  if (cur_.username[0] != 0U) menu_.add("USER+PASS", 1);
  if ((cur_.entry_flags & kFlagHasTotp) != 0U) menu_.add("2FA CODE", 2);
  menu_.add((cur_.entry_flags & kFlagFavorite) != 0U ? "UNFAV" : "FAVORITE", 3);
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

bool App::need_dock() noexcept {
  if (docked_) return true;
  message("DOCK THE", "KEY FIRST", d_.session.unlocked()      ? View::kHome
                                   : d_.store.provisioned() ? View::kLocked
                                                            : View::kSetupMenu);
  return false;
}

void App::start_reauth(Reauth r) noexcept {
  if (r != Reauth::kSettings && !need_dock()) return;  // don't ask for a PIN in vain
  reauth_ = r;
  if (words_session_ && d_.session.unlocked()) {
    // Opened with the 24 words, which are worth more than the PIN, and the
    // new PIN could not be saved: there is no PIN to ask for.
    reauth_action(now_ms_);
    return;
  }
  pin_.start(pin_len_setting(), long_press_setting());
  go(View::kReauth);
}

void App::reauth_action(std::uint32_t now_ms) noexcept {
  switch (reauth_) {
    case Reauth::kSettings: build_settings(); go(View::kSettings); break;
    case Reauth::kBackup: start_backup(); break;
    case Reauth::kPair: start_pair(now_ms); break;
    case Reauth::kRestore:
      // The PIN was only the permission. A Restore doesn't need the old vault
      // open: its key leaves RAM, and no session timer can lock the Key while
      // the user types the 24 words.
      lock_now();
      start_restore(now_ms);
      break;
  }
}

void App::build_settings() noexcept {
  menu_.clear();
  menu_.add("NEW PIN", 0);
  char out[ui::kCols + 1U];
  const std::uint8_t o = d_.config.data().output;
  if (o >= 4U) std::snprintf(out, sizeof(out), "OUT: USB"); else std::snprintf(out, sizeof(out), "OUT: BLE%u", static_cast<unsigned>(o + 1U));
  menu_.add(out, 1);
  menu_.add("PAIR HOST", 2);
  menu_.add("WIPE ALL", 3);
}

void App::note_typed(std::uint32_t now_ms) noexcept {
  // Security D1 (Roshan's rule): once something has been typed, the Key locks
  // 30 s later whatever the user does; typing again restarts the 30 s.
  type_lock_ = true;
  type_lock_at_ = now_ms + kLockAfterTypeMs;
}

void App::type_entry(bool with_user, std::uint32_t now_ms) noexcept {
  EntryPlaintext e = cur_;
  e.entry_flags = static_cast<std::uint16_t>(with_user ? (e.entry_flags | kFlagTypeUsername)
                                                       : (e.entry_flags & ~kFlagTypeUsername));
  Status st = Status::kInvalidArgument;
  if (ensure_comms(now_ms)) st = d_.comms.type_entry(e, d_.username_presets, d_.preset_count);
  crypto::wipe(&e, sizeof(e));
  if (st == Status::kOk && cur_slot_ != 0xFFFFU) usage_.note_use(cur_slot_);
  if (st == Status::kOk) note_typed(now_ms);
  if (st != Status::kOk) message("NOT TYPED", "", view_ == View::kNewPreview ? View::kNewPreview : View::kEntry);
}

void App::show_totp() noexcept {
  scr_.clear();
  char t[ui::kCols + 1U];
  upper_copy(t, cur_.label, ui::kCols);
  scr_.set_title(t);
  std::uint64_t now = 0;
  if (!now_utc(now)) {
    scr_.add("NO CLOCK");
    scr_.add("DOCK FIRST");
    return;
  }
  char code[kTotpDigits + 1U] = {};
  format_code(totp(cur_.totp_seed, sizeof(cur_.totp_seed), now), kTotpDigits, code);
  scr_.big = true;
  char a[4] = {code[0], code[1], code[2], 0};
  char b[4] = {code[3], code[4], code[5], 0};
  scr_.add(a);
  scr_.add(b);
  crypto::wipe(code, sizeof(code));
  scr_.add("");
  scr_.add("ENT: TYPE");
  const std::uint32_t left = totp_seconds_left(now);
  scr_.progress = static_cast<std::uint8_t>(left * 100U / kTotpStepSeconds);
}

void App::save_new_entry() noexcept {
  const int slot = d_.store.find_free_slot();
  if (slot < 0) {
    message("VAULT FULL", "", View::kHome);
    return;
  }
  const Status st = d_.session.write_entry(static_cast<std::uint16_t>(slot), cur_);
  if (st != Status::kOk) {
    message("NOT SAVED", st == Status::kLowBattery ? "LOW BATT" : "", View::kNewPreview);
    return;
  }
  crypto::wipe(&cur_, sizeof(cur_));
  build_index();
  message("SAVED", "", View::kHome);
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
    if (view_ == View::kReauth && reauth_ != Reauth::kSettings) {
      pin_.clear();  // what the PIN was for needs the Dock
      (void)need_dock();
    } else if (view_ == View::kDock || view_ == View::kCheckin || view_ == View::kBackup || view_ == View::kPair) {
      build_home();
    } else if (restoring) {
      message("LIFTED", "NO RESTORE", d_.session.unlocked() ? View::kHome : (d_.store.provisioned() ? View::kLocked : View::kSetupMenu));
    } else {
      if (view_ == View::kMessage && msg_next_ == View::kDock) msg_next_ = View::kHome;
      draw();
    }
    return;
  }
  if (pin_after_words_) {
    draw();  // the new PIN after the 24 words comes first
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
  if (!need_dock()) return;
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
  if (!need_dock()) return;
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
  c.ui_flags = static_cast<std::uint8_t>(c.ui_flags & ~kUiWiped);
  std::uint64_t t = 0;
  if (now_utc(t)) {
    c.last_checkin_utc = t;
    c.last_backup_utc = t;
  }
  (void)d_.config.save();
  ir_rx(false);
  open_session(now_ms);
  message("RESTORED", fp_, View::kHome);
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

std::uint32_t App::on_wake(std::uint32_t rtc_before_s, std::uint32_t rtc_after_s,
                           std::uint32_t at_least_ms) noexcept {
  // Did the RTC count while the Key was awake? now_ms_ is the last tick()
  // before the sleep, and the millisecond clock does not run in STOP2.
  if (rtc_before_s != 0U) {
    rtc_stalled_ = rtc_before_s == rtc_ref_s_ && now_ms_ - rtc_ref_ms_ >= kRtcStallMs;
  }
  const bool known = rtc_before_s != 0U && rtc_after_s != 0U && rtc_after_s >= rtc_before_s && !rtc_stalled_ &&
                     rtc_after_s - rtc_before_s >= at_least_ms / 1000U;
  std::uint32_t asleep_ms = 0U;
  if (known) {
    const std::uint32_t asleep_s = rtc_after_s - rtc_before_s;
    asleep_ms = asleep_s >= kMaxSleepMs / 1000U ? kMaxSleepMs : asleep_s * 1000U;
    if (asleep_ms < at_least_ms) asleep_ms = at_least_ms;
  } else if (d_.session.unlocked()) {
    // Nobody knows how long the Key was asleep, so the timers in tick() can't
    // be trusted with this session: lock it now.
    lock_now();
  } else if (secret_held()) {
    asleep_ms = at_least_ms;  // the sleep timer's word is good enough here
  }
  // The caller adds asleep_ms to its millisecond clock, so that is the time
  // the reading after the sleep belongs to.
  rtc_reading(rtc_after_s, now_ms_ + asleep_ms);
  return asleep_ms;
}

bool App::dock_transfer() const noexcept {
  return view_ == View::kBackup || view_ == View::kRestoreRx || view_ == View::kPair || view_ == View::kCheckin;
}

std::uint32_t App::ms_until_lock(std::uint32_t now_ms) const noexcept {
  if (!d_.session.unlocked()) {
    if (!secret_held()) return kNoLockDue;
    const std::uint32_t idle = now_ms - last_input_ms_;
    return idle < kSecretIdleMs ? kSecretIdleMs - idle : 0U;
  }
  std::uint32_t due = kNoLockDue;
  const auto at_most = [&due](std::uint32_t ms) { if (ms < due) due = ms; };
  // Security D1: 30 s after typing. Not reset by button presses, and a
  // transfer with the Dock does not hold it back.
  if (type_lock_) {
    const auto left = static_cast<std::int32_t>(type_lock_at_ - now_ms);
    at_most(left > 0 ? static_cast<std::uint32_t>(left) : 0U);
  }
  if (!dock_transfer()) {  // these keep the Key awake and unlocked
    const std::uint32_t idle = now_ms - last_input_ms_;  // D11 auto-lock
    at_most(idle < kAutoLockMs ? kAutoLockMs - idle : 0U);
    const std::uint32_t open = now_ms - unlocked_at_;    // security D1: 10 min cap on any session
    at_most(open < kSessionCapMs ? kSessionCapMs - open : 0U);
  }
  return due;
}

void App::lock() noexcept {
  if (!d_.session.unlocked()) return;
  lock_now();
  display_on_ = false;
}

void App::tick(std::uint32_t now_ms) noexcept {
  now_ms_ = now_ms;
  const bool pin_screen = view_ == View::kLocked || view_ == View::kReauth;
  if (pin_wait_ && !pin_waiting(now_ms)) {
    pin_wait_ = false;
    if (pin_screen) draw();  // back to "N TRIES"
  } else if (pin_wait_ && pin_screen) {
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
    default:
      break;
  }

  // D11 timers. Long dock transfers keep the Key awake and unlocked.
  if (!dock_transfer() && display_on_ && now_ms - last_input_ms_ >= kDisplayOffMs) display_on_ = false;
  // The locks: the rules are in ms_until_lock(), so that a sleeping Key wakes
  // for the same moment.
  if (ms_until_lock(now_ms) != 0U) return;
  if (d_.session.unlocked()) lock();
  else drop_secret();
}

}  // namespace knd::vault
