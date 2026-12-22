// The part of the Key app that adds and edits vault entries: generated and
// typed passwords, 2FA keys, saved usernames, and the browse list.
//
// Everything is typed on the Key's own three buttons (Roshan, 2026-12-22):
// Comms can't send anything to the Vault, and the Dock only ever carries
// ciphertext, so no PC, phone or Dock sees a secret on its way in.
//
// Rules this file keeps:
//   * What was typed stays on the Key's screen until the user has checked and
//     saved it. After that a stored password or key is never shown again; to
//     fix one it is typed again.
//   * A new password is in the vault before it is typed out for the first
//     time, because the Key locks 30 s after typing (security D1) and a lock
//     wipes everything that isn't saved.
//   * Changing a password or a 2FA key asks whether to keep the old entry. The
//     copy is written first, so a power cut can't lose the old secret.
//   * draft_ and text_ are wiped when a job ends, and by lock_now().
//   * Text typed by hand takes minutes, so the D1 locks wait for it, up to a
//     limit (App::session_limits()), and giving it up asks first.

#include <cstdio>
#include <cstring>

#include "knd/vault/app.hpp"
#include "knd/vault/totp.hpp"

namespace knd::vault {

using ui::Btn;

namespace {
// Values of the recipe menu beyond ui::Recipe.
constexpr std::uint16_t kOwnPassword = 16U;
constexpr std::uint16_t kOnly2fa = 17U;
// Values of the username menu beyond the card ids.
constexpr std::uint16_t kNoUser = 0xFFU;
constexpr std::uint16_t kAddUser = 0xFEU;
// Preview menu.
constexpr std::uint16_t kInject = 0U, kAgain = 1U, kRegen = 2U, kSave = 3U, kDone = 4U, kDrop = 5U;
// Check menu.
constexpr std::uint16_t kCheckSave = 0U, kCheckFix = 1U, kCheckDrop = 2U;
// Edit menu.
constexpr std::uint16_t kEditName = 0U, kEditUser = 1U, kEditPass = 2U, kEditKey = 3U, kEditNoKey = 4U,
                        kEditEnter = 5U;

constexpr std::size_t kUserRows = 6U;  // list rows above the full text of the selected username
constexpr std::size_t kUsedByRows = 9U;
constexpr std::size_t kAskFrom = 8U;  // giving up this many characters asks first

char first_letter(const char* label) noexcept {
  const char c = label[0];
  return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

std::uint16_t add_count(std::uint16_t a, std::uint16_t b) noexcept {
  const std::uint32_t sum = static_cast<std::uint32_t>(a) + b;
  return static_cast<std::uint16_t>(sum > 0xFFFFU ? 0xFFFFU : sum);
}

// Adds `text` in lines of kCols characters, spaces made visible.
void add_wrapped(ui::Screen& s, const char* text) noexcept {
  const std::size_t len = std::strlen(text);
  for (std::size_t o = 0; o < len;) {
    char part[ui::kCols + 1U];
    o += ui::show_chars(text + o, len - o, part);
    (void)s.add(part);
    crypto::wipe(part, sizeof(part));
  }
}
}  // namespace

// ------------------------------------------------------------------ jobs

void App::reset_draft() noexcept {
  crypto::wipe(&draft_, sizeof(draft_));
  text_.wipe();
  draft_slot_ = kNoSlot;
  job_ = Job::kNone;
  own_ = key_change_ = typed_ = old_kept_ = touched_ = false;
}

bool App::text_started() const noexcept {
  // A generated password that was typed out is in the vault already.
  if (job_ == Job::kNone || typed_) return false;
  if (view_ == View::kNewPreview || (touched_ && text_.length() > 0U)) return true;
  if (job_ == Job::kEdit) return std::memcmp(&draft_, &cur_, sizeof(draft_)) != 0;
  return job_ != Job::kCards && draft_.label[0] != '\0';
}

void App::start_new() noexcept {
  reset_draft();
  job_ = Job::kNew;
  draft_.entry_flags = kFlagOccupied;
  build_recipes();
  go(View::kNewRecipe);
}

void App::begin_edit() noexcept {
  reset_draft();
  job_ = Job::kEdit;
  draft_ = cur_;
  draft_slot_ = cur_slot_;
}

// Gives the job up. Nothing that is already in the vault is touched.
void App::leave_draft() noexcept {
  const Job j = job_;
  const bool copy_stored = old_kept_;  // the copy was written, the change itself was not
  reset_draft();
  if (copy_stored) build_index();
  if (j == Job::kEdit) {
    build_edit_menu();
    go(View::kEdit);
  } else if (j == Job::kCards) {
    build_users(false);
    go(View::kUsers);
  } else {
    build_home();
  }
}

// DISCARD on the check screen.
void App::discard_text() noexcept {
  if (typing_ == Typing::kUsername && job_ != Job::kCards) {
    text_.wipe();
    build_users(true);
    go(View::kNewUser);
  } else {
    leave_draft();
  }
}

// ------------------------------------------------------------------ menus

void App::build_recipes() noexcept {
  menu_.clear();
  for (std::size_t r = 0; r < ui::kRecipeCount; ++r) {
    menu_.add(ui::recipe_name(static_cast<ui::Recipe>(r)), static_cast<std::uint16_t>(r));
  }
  menu_.add("MY OWN", kOwnPassword);
  if (job_ == Job::kNew) menu_.add("2FA ONLY", kOnly2fa);
}

void App::build_users(bool pick) noexcept {
  menu_.clear();
  if (pick) menu_.add("(NONE)", kNoUser);
  for (std::size_t i = 0; i < n_cards_; ++i) {
    char t[kMaxUserChars + 1U];
    if (!card_text(cards_[i].id, t)) continue;
    char shown[ui::kCols + 1U];
    (void)ui::show_chars(t, std::strlen(t), shown);
    menu_.add(shown, cards_[i].id);
    crypto::wipe(t, sizeof(t));
    crypto::wipe(shown, sizeof(shown));
  }
  menu_.add("+ ADD", kAddUser);
  // Start on the username the entry has: one Enter too many must not take it
  // away.
  std::uint8_t id = 0;
  const UserKind had = pick ? user_kind(draft_, id) : UserKind::kNone;
  if (had == UserKind::kInline) menu_.cursor = menu_.n - 1U;  // not in the list
  if (had != UserKind::kCard) return;
  for (std::size_t i = 0; i < menu_.n; ++i) {
    if (menu_.value[i] == id) menu_.cursor = i;
  }
}

void App::build_edit_menu() noexcept {
  menu_.clear();
  menu_.add("NAME", kEditName);
  const bool long_key = (cur_.entry_flags & kFlagLongTotp) != 0U;
  const bool has_key = (cur_.entry_flags & kFlagHasTotp) != 0U;
  if (!long_key) {  // a long key fills the password field
    menu_.add("USERNAME", kEditUser);
    menu_.add("PASSWORD", kEditPass);
  }
  menu_.add(has_key ? "CHANGE 2FA" : "ADD 2FA", kEditKey);
  if (has_password(cur_)) {
    if (has_key) menu_.add("DELETE 2FA", kEditNoKey);
    menu_.add((cur_.entry_flags & kFlagAppendEnter) != 0U ? "+ENTER:ON" : "+ENTER:OFF", kEditEnter);
  }
}

void App::build_check() noexcept {
  menu_.clear();
  menu_.add("SAVE", kCheckSave);
  menu_.add("FIX", kCheckFix);
  menu_.add("DISCARD", kCheckDrop);
}

void App::build_preview() noexcept {
  menu_.clear();
  if (job_ == Job::kEdit) {
    // Saved first, typed afterwards from the entry: a change must not be
    // typed into a website and then lost to the 30 s lock.
    menu_.add("SAVE", kSave);
    menu_.add("NEW ONE", kRegen);
    menu_.add("DISCARD", kDrop);
    return;
  }
  menu_.add(typed_ ? "AGAIN" : "TYPE IT", typed_ ? kAgain : kInject);
  menu_.add("NEW ONE", kRegen);
  menu_.add(typed_ ? "DONE" : "SAVE", typed_ ? kDone : kSave);
}

void App::build_card_menu() noexcept {
  menu_.clear();
  menu_.add("CHANGE", 0);
  menu_.add("DELETE", 1);
}

// Two answers, the first one (value 1) already selected.
void App::ask(const char* first, const char* second) noexcept {
  menu_.clear();
  menu_.add(first, 1);
  menu_.add(second, 0);
}

// ------------------------------------------------------------------ drawing

void App::draw_check() noexcept {
  scr_.clear();
  const char* t = text_.text();
  if (typing_ == Typing::kTotpKey) {
    // Blocks of four, like most sites show it.
    scr_.set_title("2FA KEY");
    const std::size_t len = text_.length();
    for (std::size_t o = 0; o < len; o += 8U) {
      const std::size_t left = len - o;
      scr_.addf("%.4s %.*s", t + o, static_cast<int>(left > 4U ? (left < 8U ? left - 4U : 4U) : 0U),
                t + (left > 4U ? o + 4U : o));
    }
    if (len < 16U) scr_.add("SHORT KEY");
    if (!base32_length_ok(len)) {
      scr_.add("WRONG LEN?");
    } else {
      // The code this key gives now, to compare with the website or another
      // app while the key can still be corrected.
      std::uint64_t now = 0;
      std::uint8_t key[kMaxTotpKeyBytes];
      std::size_t n = 0;
      if (now_utc(now) && base32_decode(t, key, sizeof(key), n) == KeyText::kOk) {
        char code[kTotpDigits + 1U] = {};
        format_code(totp(key, n, now), kTotpDigits, code);
        scr_.addf("NOW %s", code);
        crypto::wipe(code, sizeof(code));
      }
      crypto::wipe(key, sizeof(key));
    }
  } else {
    scr_.set_title(typing_ == Typing::kPassword ? "PASSWORD" : (typing_ == Typing::kName ? "NAME" : "USERNAME"));
    add_wrapped(scr_, t);
  }
  if (scr_.n_lines + menu_.n < ui::kLines) scr_.add("");
  for (std::size_t i = 0; i < menu_.n; ++i) {
    const int line = scr_.add(menu_.items[i]);
    if (i == menu_.cursor) scr_.cursor = static_cast<std::int8_t>(line);
  }
}

// The username list. Ten columns are not enough to tell two e-mail addresses
// apart, so the selected one is written out in full below the list.
void App::draw_users() noexcept {
  scr_.clear();
  scr_.set_title(view_ == View::kUsers ? "USERNAMES" : "USERNAME");
  const std::size_t first = menu_.cursor >= kUserRows ? menu_.cursor - kUserRows + 1U : 0U;
  for (std::size_t i = first; i < menu_.n && i < first + kUserRows; ++i) {
    const int line = scr_.add(menu_.items[i]);
    if (i == menu_.cursor) scr_.cursor = static_cast<std::int8_t>(line);
  }
  const std::uint16_t v = menu_.sel();
  char t[kMaxUserChars + 1U];
  if (v < kMaxUserCards && card_text(static_cast<std::uint8_t>(v), t)) {
    while (scr_.n_lines <= kUserRows) scr_.add("");
    add_wrapped(scr_, t);
    crypto::wipe(t, sizeof(t));
  }
}

void App::draw_browse() noexcept {
  scr_.clear();
  // Long lists: holding Up or Down goes on to the next letter.
  static constexpr char kJump[] = {'H', 'O', 'L', 'D', ui::kGlyphUp, ui::kGlyphDown, ':', 'A', 'B', 'C', '\0'};
  static_assert(sizeof(kJump) == ui::kCols + 1U, "the title fills one line");
  scr_.set_title(n_list_ > ui::kLines ? kJump : "ENTRIES");
  if (n_list_ == 0U) {
    scr_.add("(EMPTY)");
    return;
  }
  const std::size_t first = list_pos_ >= ui::kLines ? list_pos_ - ui::kLines + 1U : 0U;
  for (std::size_t i = first; i < n_list_ && scr_.n_lines < ui::kLines; ++i) {
    char t[ui::kCols + 1U];
    short_name(index_[list_[i]].label, ui::kCols, t);
    const int line = scr_.add(t);
    if (i == list_pos_) scr_.cursor = static_cast<std::int8_t>(line);
  }
}

// Why a saved username can't be deleted.
void App::draw_used_by() noexcept {
  scr_.clear();
  scr_.set_title("USED BY");
  const std::size_t uses = card_uses(card_id_, true);
  if (uses > kUsedByRows) scr_.addf("+%u MORE", static_cast<unsigned>(uses - kUsedByRows));
  if (scr_.n_lines + 1U < ui::kLines) scr_.add("");
  scr_.add("ENT: OK");
}

void App::draw_add_edit() noexcept {
  switch (view_) {
    case View::kNewRecipe:
      draw_menu(job_ == Job::kEdit ? "PASSWORD" : "NEW ENTRY", menu_);
      back_hint();
      break;
    case View::kNewUser:
    case View::kUsers: draw_users(); break;
    case View::kNewLabel: text_.draw(scr_, "NAME"); break;
    case View::kText:
      text_.draw(scr_, typing_ == Typing::kPassword ? "PASS" : (typing_ == Typing::kTotpKey ? "KEY" : "USER"));
      break;
    case View::kNewPreview: {
      scr_.clear();
      scr_.set_title(ui::recipe_name(recipe_));
      char pw[kMaxPasswordChars + 1U] = {};
      std::memcpy(pw, draft_.password, kMaxPasswordChars);
      add_wrapped(scr_, pw);
      crypto::wipe(pw, sizeof(pw));
      scr_.add("");
      for (std::size_t i = 0; i < menu_.n; ++i) {
        const int line = scr_.add(menu_.items[i]);
        if (i == menu_.cursor) scr_.cursor = static_cast<std::int8_t>(line);
      }
      if (typed_) {
        scr_.add("");
        scr_.add("SAVED");
      }
      break;
    }
    case View::kCheck: draw_check(); break;
    case View::kKeepOld:
    case View::kOwnEntry: {
      scr_.clear();
      if (view_ == View::kKeepOld) {
        scr_.set_title("KEEP OLD?");
        scr_.add("SAVE THE");
        scr_.add("OLD ONE AS");
        char name[16];
        free_name(" OLD", name);
        scr_.add(name);
        if (std::strlen(name) > ui::kCols) scr_.add(name + ui::kCols);
      } else {
        scr_.set_title("LONG KEY");
        scr_.add("NEEDS AN");
        scr_.add("ENTRY OF");
        scr_.add("ITS OWN:");
        char name[16];
        free_name(" 2FA", name);
        scr_.add(name);
        if (std::strlen(name) > ui::kCols) scr_.add(name + ui::kCols);
      }
      scr_.add("");
      for (std::size_t i = 0; i < menu_.n; ++i) {
        const int line = scr_.add(menu_.items[i]);
        if (i == menu_.cursor) scr_.cursor = static_cast<std::int8_t>(line);
      }
      break;
    }
    case View::kEdit:
      draw_menu("EDIT", menu_);
      back_hint();
      break;
    case View::kUserCard: {
      scr_.clear();
      scr_.set_title("USERNAME");
      char t[kMaxUserChars + 1U];
      if (card_text(card_id_, t)) add_wrapped(scr_, t);
      crypto::wipe(t, sizeof(t));
      scr_.add("");
      for (std::size_t i = 0; i < menu_.n; ++i) {
        const int line = scr_.add(menu_.items[i]);
        if (i == menu_.cursor) scr_.cursor = static_cast<std::int8_t>(line);
      }
      back_hint();
      break;
    }
    case View::kUsedBy: draw_used_by(); break;
    default: break;
  }
  if (last_call(now_ms_)) {
    char t[24];
    std::snprintf(t, sizeof(t), "LOCK %uS", static_cast<unsigned>((text_time_left(now_ms_) + 999U) / 1000U));
    scr_.set_title(t);
  }
}

// ------------------------------------------------------------------ typing

void App::start_typing(Typing t, const char* initial) noexcept {
  typing_ = t;
  switch (t) {
    case Typing::kName: text_.start(ui::TextPicker::Set::kName, kMaxNameChars, initial); break;
    case Typing::kPassword: text_.start(ui::TextPicker::Set::kText, kMaxPasswordChars, initial); break;
    case Typing::kTotpKey: text_.start(ui::TextPicker::Set::kBase32, kMaxTotpKeyChars, initial); break;
    case Typing::kUsername: text_.start(ui::TextPicker::Set::kText, kMaxUserChars, initial); break;
  }
  go(t == Typing::kName ? View::kNewLabel : View::kText);
}

// Puts the typed name into the draft. Spaces around a name can't be seen in
// the lists, so they are dropped. False when nothing else is left.
bool App::take_name() noexcept {
  const char* t = text_.text();
  std::size_t from = 0, to = text_.length();
  while (from < to && t[from] == ' ') ++from;
  while (to > from && t[to - 1U] == ' ') --to;
  if (from == to) return false;
  std::memset(draft_.label, 0, sizeof(draft_.label));
  std::memcpy(draft_.label, t + from, to - from);
  return true;
}

void App::typing_done() noexcept {
  // The name of a new entry can still be changed later; everything else is
  // looked at once more before it is saved.
  if (typing_ != Typing::kName || job_ == Job::kEdit) {
    build_check();
    go(View::kCheck);
    return;
  }
  if (!take_name()) {
    draw();
    return;
  }
  if (job_ == Job::kNew2fa) start_typing(Typing::kTotpKey, nullptr);
  else if (own_) start_typing(Typing::kPassword, nullptr);
  else make_password();
}

// Back with nothing typed: one step back.
void App::typing_left() noexcept {
  switch (typing_) {
    case Typing::kName:
      if (job_ == Job::kEdit) {
        leave_draft();
      } else if (job_ == Job::kNew2fa) {
        job_ = Job::kNew;
        build_recipes();
        go(View::kNewRecipe);
      } else {
        build_users(true);
        go(View::kNewUser);
      }
      break;
    case Typing::kPassword:
      if (job_ == Job::kEdit) {
        build_recipes();
        go(View::kNewRecipe);
      } else {
        start_typing(Typing::kName, draft_.label);
      }
      break;
    case Typing::kTotpKey:
      if (job_ == Job::kEdit) leave_draft();
      else start_typing(Typing::kName, draft_.label);
      break;
    case Typing::kUsername:
      if (job_ == Job::kCards) {
        leave_draft();
      } else {
        build_users(true);
        go(View::kNewUser);
      }
      break;
  }
}

void App::make_password() noexcept {
  char pw[28];
  const bool ok = ui::generate_password(recipe_, d_.trng, pw);
  if (ok) std::memcpy(draft_.password, pw, sizeof(pw));
  crypto::wipe(pw, sizeof(pw));
  if (!ok) {
    message("RNG ERROR", "", view_ == View::kNewPreview ? View::kNewPreview
                             : job_ == Job::kEdit       ? View::kEntry
                                                        : View::kHome);
    if (msg_next_ != View::kNewPreview) reset_draft();
    return;
  }
  typed_ = false;
  build_preview();
  go(View::kNewPreview);
}

// The username is chosen: on to the name, or save the change.
void App::after_user() noexcept {
  if (job_ == Job::kEdit) save_edit("");
  else start_typing(Typing::kName, draft_.label);
}

// ------------------------------------------------------------------ saving

void App::not_saved(Status st, View back) noexcept {
  message("NOT SAVED", st == Status::kLowBattery ? "LOW BATT" : (st == Status::kFull ? "VAULT FULL" : ""), back);
}

Status App::store_new(const EntryPlaintext& e, std::uint16_t& slot) noexcept {
  const int s = d_.store.find_free_slot();
  if (s < 0) return Status::kFull;
  const Status st = d_.session.write_entry(static_cast<std::uint16_t>(s), e);
  if (st == Status::kOk) slot = static_cast<std::uint16_t>(s);
  return st;
}

// A new entry: takes a free slot the first time, the same one after that.
Status App::store_draft() noexcept {
  const Status st = draft_slot_ == kNoSlot ? store_new(draft_, draft_slot_)
                                           : d_.session.write_entry(draft_slot_, draft_);
  if (st == Status::kOk) build_index();
  return st;
}

Status App::write_edit() noexcept {
  draft_.usage_count = add_count(cur_.usage_count, usage_.pending(draft_slot_));
  const Status st = d_.session.write_entry(draft_slot_, draft_);
  if (st == Status::kOk) {
    usage_.forget(draft_slot_);  // saved with the entry (D1)
    build_index();
  }
  return st;
}

void App::save_edit(const char* line2) noexcept {
  const Status st = write_edit();
  if (st != Status::kOk) {
    not_saved(st, view_);
    return;
  }
  finish_saved(line2);
}

// The draft is in the vault: show it as the current entry.
void App::finish_saved(const char* line2) noexcept {
  const bool show_code = key_change_ || job_ == Job::kNew2fa;
  cur_ = draft_;
  cur_slot_ = draft_slot_;
  entry_typed_ = typed_;
  reset_draft();
  char name[ui::kCols + 1U];
  short_name(cur_.label, ui::kCols, name);
  // After a new 2FA key the site asks for a first code, so go straight there.
  message("SAVED", line2[0] != '\0' ? line2 : name, show_code ? View::kTotp : View::kEntry);
}

// The old password or key may still be the valid one (the site refuses the
// new one, or the change is broken off half way), so offer to keep it.
void App::save_change(bool has_old) noexcept {
  if (!has_old) {
    save_edit("");
    return;
  }
  ask("YES", "NO");
  go(View::kKeepOld);
}

Status App::keep_old_copy() noexcept {
  EntryPlaintext old = cur_;
  old.entry_flags = static_cast<std::uint16_t>(old.entry_flags & ~kFlagFavorite);
  old.usage_count = 0;
  free_name(" OLD", old.label);
  std::uint16_t slot = kNoSlot;
  const Status st = store_new(old, slot);
  crypto::wipe(&old, sizeof(old));
  return st;
}

// "<name of the current entry><suffix>", numbered when that name is taken.
void App::free_name(const char* suffix, char out[16]) const noexcept {
  for (unsigned copy = 1; copy <= 9U; ++copy) {
    name_with_suffix(cur_.label, suffix, copy, out);
    bool taken = false;
    for (std::size_t i = 0; i < n_index_ && !taken; ++i) taken = std::strncmp(index_[i].label, out, 16) == 0;
    if (!taken) return;
  }
}

void App::check_save() noexcept {
  switch (typing_) {
    case Typing::kPassword: {
      if (set_password(draft_, text_.text()) != Status::kOk) {
        not_saved(Status::kInvalidArgument, View::kCheck);
        return;
      }
      if (job_ == Job::kEdit) {
        save_change(has_password(cur_));
        return;
      }
      const Status st = store_draft();
      if (st == Status::kOk) finish_saved("");
      else not_saved(st, View::kCheck);
      return;
    }
    case Typing::kTotpKey: {
      std::uint8_t key[kMaxTotpKeyBytes];
      std::size_t n = 0;
      const bool ok = base32_decode(text_.text(), key, sizeof(key), n) == KeyText::kOk;
      const bool shares = ok && set_totp_key(draft_, key, n) == Status::kOk;
      crypto::wipe(key, sizeof(key));
      if (!ok) {
        message("BAD KEY", "TOO SHORT", View::kCheck);
      } else if (!shares) {
        // More than 20 bytes next to a password: it gets its own entry.
        ask("MAKE IT", "BACK");
        go(View::kOwnEntry);
      } else if (job_ == Job::kEdit) {
        key_change_ = true;
        save_change((cur_.entry_flags & kFlagHasTotp) != 0U);
      } else {
        const Status st = store_draft();
        if (st == Status::kOk) finish_saved("");
        else not_saved(st, View::kCheck);
      }
      return;
    }
    case Typing::kUsername: {
      std::uint8_t id = 0;
      const Status st = store_card(text_.text(), id);
      if (st != Status::kOk) {
        if (st == Status::kInvalidArgument) message("NOT SAVED", "LIST FULL", View::kCheck);
        else not_saved(st, View::kCheck);
      } else if (job_ == Job::kCards) {
        reset_draft();
        message("SAVED", "", View::kUsers);
      } else {
        set_user_card(draft_, id);
        after_user();
      }
      return;
    }
    case Typing::kName:  // only when an entry is renamed
      if (take_name()) save_edit("");
      else message("NO NAME", "", View::kCheck);
      return;
  }
}

// ------------------------------------------------------------------ saved usernames

int App::find_card(std::uint8_t id) const noexcept {
  for (std::size_t i = 0; i < n_cards_; ++i) {
    if (cards_[i].id == id) return static_cast<int>(i);
  }
  return -1;
}

bool App::card_text(std::uint8_t id, char out[kMaxUserChars + 1U]) noexcept {
  out[0] = '\0';
  const int i = find_card(id);
  if (i < 0) return false;
  EntryPlaintext e{};
  std::uint8_t got = 0;
  const bool ok = d_.session.read_entry(cards_[i].slot, e) == Status::kOk && user_card(e, got, out) && got == id;
  crypto::wipe(&e, sizeof(e));
  if (!ok) out[0] = '\0';
  return ok;
}

bool App::user_text(const EntryPlaintext& e, char out[kMaxUserChars + 1U]) noexcept {
  out[0] = '\0';
  std::uint8_t id = 0;
  switch (user_kind(e, id)) {
    case UserKind::kInline: return inline_user(e, out);
    case UserKind::kCard: return card_text(id, out);
    case UserKind::kNone: break;
  }
  return false;
}

// How many entries have this username. `list` also puts the first
// kUsedByRows of them on the screen.
std::size_t App::card_uses(std::uint8_t id, bool list) noexcept {
  std::size_t n = id < kMaxUserCards ? (hidden_uses_ >> id) & 1U : 0U;
  if (list && n != 0U) (void)scr_.add("(HIDDEN)");
  for (std::size_t i = 0; i < n_index_; ++i) {
    EntryPlaintext e{};
    std::uint8_t got = 0;
    // An entry that can't be read just now might use it: count it, so nothing
    // is deleted on a guess.
    if (d_.session.read_entry(index_[i].slot, e) != Status::kOk ||
        (user_kind(e, got) == UserKind::kCard && got == id)) {
      ++n;
      if (list && n <= kUsedByRows) {
        char t[ui::kCols + 1U];
        short_name(index_[i].label, ui::kCols, t);
        (void)scr_.add(t);
      }
    }
    crypto::wipe(&e, sizeof(e));
  }
  return n;
}

// Saves a username and returns its card id. The same text is never stored
// twice. kInvalidArgument = all kMaxUserCards ids are taken.
Status App::store_card(const char* text, std::uint8_t& id) noexcept {
  const bool change = job_ == Job::kCards && find_card(card_id_) >= 0;
  for (std::size_t i = 0; i < n_cards_; ++i) {
    char t[kMaxUserChars + 1U];
    const bool same = card_text(cards_[i].id, t) && std::strcmp(t, text) == 0;
    crypto::wipe(t, sizeof(t));
    if (same && !(change && cards_[i].id != card_id_)) {
      id = cards_[i].id;
      return Status::kOk;
    }
  }
  std::uint8_t use = card_id_;
  if (!change) {
    // Not an id that an account still names although its card can't be read:
    // that account would silently get this username.
    static_assert(kMaxUserCards <= 32U, "one bit per id");
    std::uint32_t named = hidden_uses_;
    for (std::size_t i = 0; i < n_index_; ++i) {
      EntryPlaintext a{};
      std::uint8_t got = 0;
      if (d_.session.read_entry(index_[i].slot, a) == Status::kOk && user_kind(a, got) == UserKind::kCard &&
          got < kMaxUserCards) {
        named |= 1U << got;
      }
      crypto::wipe(&a, sizeof(a));
    }
    use = 0;
    while (use < kMaxUserCards && (find_card(use) >= 0 || ((named >> use) & 1U) != 0U)) ++use;
  }
  EntryPlaintext e{};
  Status st = make_user_card(e, use, text);
  if (st == Status::kOk) {
    std::uint16_t slot = kNoSlot;
    st = change ? d_.session.write_entry(cards_[find_card(use)].slot, e) : store_new(e, slot);
  }
  crypto::wipe(&e, sizeof(e));
  if (st == Status::kOk) {
    id = use;
    build_index();
  }
  return st;
}

// ------------------------------------------------------------------ browse

void App::build_browse(bool first_half) noexcept {
  // Sorted by label (insertion sort of positions in index_).
  n_list_ = 0;
  list_pos_ = 0;
  for (std::size_t i = 0; i < n_index_; ++i) {
    const char c = first_letter(index_[i].label);
    const bool second = c >= 'N' && c <= 'Z';
    if (second == first_half) continue;
    std::size_t j = n_list_++;
    while (j > 0 && std::strncmp(index_[list_[j - 1U]].label, index_[i].label, 16) > 0) {
      list_[j] = list_[j - 1U];
      --j;
    }
    list_[j] = static_cast<std::uint16_t>(i);
  }
  go(View::kBrowse);
}

// Up / Down: one entry, around the ends. Long: the next or previous letter,
// so a list of a hundred accounts stays a few presses long.
void App::browse_move(Btn b) noexcept {
  if (n_list_ == 0U) return;
  const auto letter = [this](std::size_t i) { return first_letter(index_[list_[i]].label); };
  if (b == Btn::kUp) {
    list_pos_ = list_pos_ == 0U ? n_list_ - 1U : list_pos_ - 1U;
  } else if (b == Btn::kDown) {
    list_pos_ = list_pos_ + 1U < n_list_ ? list_pos_ + 1U : 0U;
  } else if (b == Btn::kDownLong) {
    const char c = letter(list_pos_);
    while (list_pos_ + 1U < n_list_ && letter(list_pos_) == c) ++list_pos_;
  } else if (b == Btn::kUpLong) {
    if (list_pos_ > 0U) --list_pos_;  // then to the first entry with that letter
    const char c = letter(list_pos_);
    while (list_pos_ > 0U && letter(list_pos_ - 1U) == c) --list_pos_;
  }
}

// ------------------------------------------------------------------ input

void App::handle_preview(Btn b, std::uint32_t now_ms) noexcept {
  if (menu_.move(b)) { draw(); return; }
  if (b == Btn::kBack) {
    if (job_ == Job::kEdit) {
      build_recipes();
      go(View::kNewRecipe);
    } else {
      leave_draft();  // an entry that was typed out is saved and stays
    }
    return;
  }
  if (b != Btn::kEnter) return;
  switch (menu_.sel()) {
    case kInject: {
      const Status st = store_draft();
      if (st != Status::kOk) {
        not_saved(st, View::kNewPreview);  // not saved, so not typed either
        return;
      }
      if (!type_record(draft_, draft_slot_, false, now_ms, View::kNewPreview)) return;
      typed_ = true;
      build_preview();
      draw();
      break;
    }
    case kAgain: confirm("TYPE AGAIN", Act::kInjectAgain, View::kNewPreview); break;
    case kRegen: {
      const std::size_t at = menu_.cursor;
      make_password();
      if (view_ == View::kNewPreview) {  // stay on REGEN for the next try
        menu_.cursor = at;
        draw();
      }
      break;
    }
    case kSave: {
      if (job_ == Job::kEdit) {
        save_change(has_password(cur_));
        return;
      }
      const Status st = store_draft();
      if (st == Status::kOk) finish_saved("");
      else not_saved(st, View::kNewPreview);
      break;
    }
    case kDone: finish_saved(""); break;
    case kDrop: leave_draft(); break;
    default: break;
  }
}

void App::handle_user_card(Btn b) noexcept {
  if (menu_.move(b)) { draw(); return; }
  if (b == Btn::kBack) { leave_draft(); return; }
  if (b != Btn::kEnter) return;
  if (menu_.sel() == 0U) {
    char t[kMaxUserChars + 1U];
    (void)card_text(card_id_, t);
    start_typing(Typing::kUsername, t);
    crypto::wipe(t, sizeof(t));
    return;
  }
  if (card_uses(card_id_) > 0U) go(View::kUsedBy);
  else confirm("DELETE?", Act::kDeleteCard, View::kUserCard);
}

void App::handle_add_edit(Btn b, std::uint32_t now_ms) noexcept {
  switch (view_) {
    case View::kNewRecipe: {
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) { leave_draft(); return; }
      if (b != Btn::kEnter) return;
      const std::uint16_t v = menu_.sel();
      if (job_ != Job::kEdit) {
        // A new entry starts over here. After stepping back, a username that
        // was chosen, or a password or key that could not be saved, must not
        // end up in the next one.
        crypto::wipe(&draft_, sizeof(draft_));
        draft_.entry_flags = kFlagOccupied;
        draft_slot_ = kNoSlot;
      }
      own_ = v == kOwnPassword;
      if (v < ui::kRecipeCount) recipe_ = static_cast<ui::Recipe>(v);
      if (v == kOnly2fa) {
        job_ = Job::kNew2fa;
        start_typing(Typing::kName, nullptr);
      } else if (job_ == Job::kEdit) {
        if (own_) start_typing(Typing::kPassword, nullptr);
        else make_password();
      } else {
        build_users(true);
        go(View::kNewUser);
      }
      return;
    }
    case View::kNewUser: {
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) {
        if (job_ == Job::kEdit) {
          leave_draft();
        } else {
          build_recipes();
          go(View::kNewRecipe);
        }
        return;
      }
      if (b != Btn::kEnter) return;
      const std::uint16_t v = menu_.sel();
      if (v == kAddUser) {
        start_typing(Typing::kUsername, nullptr);
        return;
      }
      if (v == kNoUser) set_user_none(draft_);
      else set_user_card(draft_, static_cast<std::uint8_t>(v));
      after_user();
      return;
    }
    case View::kNewLabel:
    case View::kText:
      touched_ = true;
      switch (text_.press(b)) {
        case ui::TextPicker::Event::kDone: typing_done(); break;
        case ui::TextPicker::Event::kLeave: typing_left(); break;
        case ui::TextPicker::Event::kNone: draw(); break;
      }
      return;
    case View::kNewPreview: handle_preview(b, now_ms); return;
    case View::kCheck:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) {  // go on typing where the text ends
        start_typing(typing_, text_.text());
        return;
      }
      if (b != Btn::kEnter) return;
      if (menu_.sel() == kCheckSave) {
        check_save();
      } else if (menu_.sel() == kCheckFix) {
        text_.start_fix();
        go(typing_ == Typing::kName ? View::kNewLabel : View::kText);
      } else if (typing_ != Typing::kName && text_.length() >= kAskFrom) {
        confirm("DISCARD?", Act::kDiscard, View::kCheck);
      } else {
        discard_text();
      }
      return;
    case View::kKeepOld:
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) {
        if (own_ || key_change_) {
          build_check();
          go(View::kCheck);
        } else {
          build_preview();
          go(View::kNewPreview);
        }
        return;
      }
      if (b != Btn::kEnter) return;
      if (menu_.sel() == 1U && !old_kept_) {
        const Status st = keep_old_copy();
        if (st != Status::kOk) {
          not_saved(st, View::kKeepOld);
          return;
        }
        old_kept_ = true;  // a retry after a failed write doesn't add another
      }
      save_edit(old_kept_ ? "OLD KEPT" : "");
      return;
    case View::kOwnEntry: {
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack || (b == Btn::kEnter && menu_.sel() == 0U)) {
        build_check();
        go(View::kCheck);
        return;
      }
      if (b != Btn::kEnter) return;
      char name[16];
      free_name(" 2FA", name);
      std::uint8_t key[kMaxTotpKeyBytes];
      std::size_t n = 0;
      const KeyText kt = base32_decode(text_.text(), key, sizeof(key), n);
      crypto::wipe(&draft_, sizeof(draft_));
      draft_.entry_flags = kFlagOccupied;
      std::memcpy(draft_.label, name, sizeof(draft_.label));
      draft_slot_ = kNoSlot;
      Status st = kt == KeyText::kOk ? set_totp_key(draft_, key, n) : Status::kInvalidArgument;
      crypto::wipe(key, sizeof(key));
      if (st == Status::kOk) st = store_draft();
      if (st != Status::kOk) {
        // Back to editing the entry the key was typed for. (Only an edit gets
        // here: a new 2FA entry has no password in the key's way.)
        draft_ = cur_;
        draft_slot_ = cur_slot_;
        not_saved(st, View::kOwnEntry);
        return;
      }
      key_change_ = true;
      finish_saved("");
      return;
    }
    case View::kEdit: {
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) {
        build_entry_menu();
        go(View::kEntry);
        return;
      }
      if (b != Btn::kEnter) return;
      switch (menu_.sel()) {
        case kEditName:
          begin_edit();
          start_typing(Typing::kName, cur_.label);
          break;
        case kEditUser:
          begin_edit();
          build_users(true);
          go(View::kNewUser);
          break;
        case kEditPass:
          begin_edit();
          build_recipes();
          go(View::kNewRecipe);
          break;
        case kEditKey:
          begin_edit();
          start_typing(Typing::kTotpKey, nullptr);
          break;
        case kEditNoKey: confirm("DEL 2FA?", Act::kDelete2fa, View::kEdit, cur_.label); break;
        case kEditEnter: {
          const std::size_t at = menu_.cursor;
          begin_edit();
          draft_.entry_flags = static_cast<std::uint16_t>(draft_.entry_flags ^ kFlagAppendEnter);
          const Status st = write_edit();
          if (st == Status::kOk) cur_ = draft_;
          reset_draft();
          if (st != Status::kOk) {
            not_saved(st, View::kEdit);
            return;
          }
          build_edit_menu();
          menu_.cursor = at;
          draw();
          break;
        }
        default: break;
      }
      return;
    }
    case View::kUsers: {
      if (menu_.move(b)) { draw(); return; }
      if (b == Btn::kBack) {
        build_settings();
        go(View::kSettings);
        return;
      }
      if (b != Btn::kEnter) return;
      reset_draft();
      job_ = Job::kCards;
      if (menu_.sel() == kAddUser) {
        card_id_ = kUserCardMark;  // no card has this id
        start_typing(Typing::kUsername, nullptr);
      } else {
        card_id_ = static_cast<std::uint8_t>(menu_.sel());
        build_card_menu();
        go(View::kUserCard);
      }
      return;
    }
    case View::kUserCard: handle_user_card(b); return;
    case View::kUsedBy:
      if (b != Btn::kEnter && b != Btn::kBack) return;
      build_card_menu();
      go(View::kUserCard);
      return;
    default: return;
  }
}

}  // namespace knd::vault
