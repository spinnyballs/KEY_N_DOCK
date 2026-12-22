// Adding and editing entries on the Key: typed passwords, 2FA keys, saved
// usernames, the edit menu, the browse list, and what a lock, a power cut, a
// low battery or a full vault does to all of that. Driven by button presses.
// Set KND_SCREENS=<dir> to save the snapped screens as PNGs.
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/vault/comms_link.hpp"
#include "knd/vault/entry.hpp"
#include "knd/vault/totp.hpp"
#include "sim_app.hpp"

using namespace knd::vault;
using knd::ui::Btn;
using Set = knd::ui::TextPicker::Set;
using View = App::View;

namespace {

constexpr const char* kPin = "UuDdEUDEUD";
// RFC 6238 test key "12345678901234567890" (20 bytes, 32 base32 characters).
constexpr const char* kKey20 = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ";
// 32 bytes, 52 characters: the length Amazon uses.
constexpr const char* kKey32 = "MH6LJOLQKQLZSX2VGLCFQNB4CXIMQIAZ5CLXQNB4CXIMQIAZ5CLX";

// ------------------------------------------------------------------ helpers

// A Key with a vault and an open session, without walking through the setup
// screens (test_app.cpp covers those).
void open_key(sim::KeyRig& k) {
  std::uint8_t backup[32];
  CHECK(k.trng.fill(backup, sizeof(backup)));
  CHECK(k.session.provision(reinterpret_cast<const std::uint8_t*>(kPin), 10, backup, 16U) == Status::kOk);
  k.config.data().pin_len = 10;
  CHECK(k.config.save() == Status::kOk);
  k.boot();
  k.presses(kPin);
  CHECK(k.view() == View::kHome);
}

void unlock(sim::KeyRig& k) {
  if (!k.a().display_on()) k.press(Btn::kUp);
  CHECK(k.view() == View::kLocked);
  k.presses(kPin);
  CHECK(k.view() == View::kHome);
}

void go_home(sim::KeyRig& k) {
  for (int i = 0; i < 80 && k.view() != View::kHome; ++i) k.press(Btn::kBack);
  CHECK(k.view() == View::kHome);
}

// Acknowledges a message that must contain `text`.
void ok(sim::KeyRig& k, const char* text) {
  CHECK(k.view() == View::kMessage);
  CHECK(k.shows(text));
  k.press(Btn::kEnter);
}

EntryPlaintext make(const char* label, const char* password, const char* key = nullptr) {
  EntryPlaintext e{};
  e.entry_flags = kFlagOccupied;
  std::strncpy(e.label, label, sizeof(e.label) - 1U);
  if (password != nullptr) CHECK(set_password(e, password) == Status::kOk);
  if (key != nullptr) {
    std::uint8_t b[kMaxTotpKeyBytes];
    std::size_t n = 0;
    CHECK(base32_decode(key, b, sizeof(b), n) == KeyText::kOk);
    CHECK(set_totp_key(e, b, n) == Status::kOk);
  }
  return e;
}

// Puts an entry straight into the vault and reopens the session.
void seed(sim::KeyRig& k, const std::vector<EntryPlaintext>& list) {
  for (const auto& e : list) {
    CHECK(k.session.write_entry(static_cast<std::uint16_t>(k.store.find_free_slot()), e) == Status::kOk);
  }
  k.press(Btn::kEnterLong);
  unlock(k);
}

// The stored entry with this label. `count` = how many there are.
EntryPlaintext stored(sim::KeyRig& k, const char* label, int* count = nullptr) {
  EntryPlaintext out{};
  int n = 0;
  for (std::uint16_t s = 0; s < 496U; ++s) {
    if (!k.store.slot_in_use(s)) continue;
    EntryPlaintext e{};
    if (k.session.read_entry(s, e) != Status::kOk || is_user_card(e)) continue;
    if (std::strncmp(e.label, label, 16) == 0) {
      out = e;
      ++n;
    }
  }
  if (count != nullptr) *count = n;
  else CHECK_EQ(n, 1);
  return out;
}

int slots_used(sim::KeyRig& k) {
  int n = 0;
  for (std::uint16_t s = 0; s < 496U; ++s) n += k.store.slot_in_use(s) ? 1 : 0;
  return n;
}

std::string password_of(const EntryPlaintext& e) {
  return std::string(e.password, strnlen(e.password, sizeof(e.password)));
}

// Everything typed since the last call, as text (TAB = \t, ENTER = \n).
std::string typed(sim::KeyRig& k) {
  std::string out;
  const auto& b = k.uart.bytes;
  for (std::size_t i = 0; i + 6U <= b.size();) {
    if (b[i] != 0xA5U || b[i + 1U] != 0x5AU) { ++i; continue; }
    const std::size_t len = b[i + 3U];
    if (b[i + 2U] == 0x20U) {
      for (std::size_t j = 0; j < b[i + 4U]; ++j) {
        const std::uint8_t mod = b[i + 5U + 2U * j], key = b[i + 6U + 2U * j];
        char hit = '?';
        for (int c = 9; c < 127; ++c) {
          knd::proto::HidKeystroke h{};
          if (ascii_to_hid_us(static_cast<char>(c), h) && h.modifier == mod && h.keycode == key) hit = static_cast<char>(c);
        }
        out += hit;
      }
    }
    i += len + 6U;
  }
  k.uart.bytes.clear();
  k.uart.times.clear();
  return out;
}

// True when `text` is anywhere in the app's own memory (screen, menus,
// drafts, picker). The vault store and flash are not part of the App object.
bool in_app_ram(sim::KeyRig& k, const char* text) {
  const auto* p = reinterpret_cast<const char*>(&k.a());
  return std::search(p, p + sizeof(App), text, text + std::strlen(text)) != p + sizeof(App);
}

void open_edit(sim::KeyRig& k, const char* name, const char* item) {
  go_home(k);
  CHECK(k.pick(name));
  CHECK(k.view() == View::kEntry);
  CHECK(k.pick("EDIT"));
  CHECK(k.view() == View::kEdit);
  CHECK(k.pick(item));
}

// ------------------------------------------------------------------ new entries

// A whole account that already exists: own username, own password, 2FA key.
void own_account() {
  sim::KeyRig k(1);
  open_key(k);
  const char* mail = "Jane.Q-Public+shop@mail.example.co.nz";  // longer than the old 20
  const char* pw = "c0rrect Horse_b@ttery;staple'";         // 29: one too many for the slot
  const std::string pw28(pw, 28);

  CHECK(k.pick("+ NEW"));
  k.snap("add_new_menu");
  CHECK(k.pick("MY OWN"));
  CHECK(k.view() == View::kNewUser);
  CHECK(k.pick("+ ADD"));
  CHECK(k.view() == View::kText);
  k.type_text(Set::kText, "Jane.Q-");
  k.snap("add_typing_username");
  k.type_text(Set::kText, mail + 7);
  k.press(Btn::kEnterLong);
  CHECK(k.view() == View::kCheck);
  k.snap("add_check_username");
  CHECK(k.pick("SAVE"));
  CHECK(k.view() == View::kNewLabel);  // straight on to the name
  k.type_text(Set::kName, "SHOP");
  k.snap("add_typing_name");
  k.press(Btn::kEnterLong);
  CHECK(k.view() == View::kText);
  k.type_text(Set::kText, "c0rrect ");
  k.press(Btn::kDown);
  k.snap("add_typing_password");
  k.press(Btn::kBack);  // start that character over
  k.type_text(Set::kText, pw + 8);
  CHECK(k.shows("28/28"));
  k.press(Btn::kEnterLong);
  CHECK(k.view() == View::kCheck);
  k.snap("add_check_password");
  CHECK_EQ(k.a().index_size(), 0U);  // nothing stored yet
  CHECK(k.pick("SAVE"));
  ok(k, "SAVED");
  CHECK(k.view() == View::kEntry);
  k.snap("add_entry_view");

  EntryPlaintext e = stored(k, "SHOP");
  CHECK(password_of(e) == pw28);
  CHECK_EQ(e.username[0], 0xFFU);
  CHECK_EQ(k.a().index_size(), 1U);  // the username card is not an account
  CHECK_EQ(slots_used(k), 2);

  // 2FA key next to the password.
  CHECK(k.pick("EDIT"));
  k.snap("add_edit_menu");
  CHECK(k.pick("ADD 2FA"));
  k.type_text(Set::kBase32, std::string(kKey20, 21).c_str());
  k.snap("add_typing_key");
  k.type_text(Set::kBase32, kKey20 + 21);
  k.press(Btn::kEnterLong);
  CHECK(k.view() == View::kCheck);
  CHECK(k.shows("GEZD GNBV") && !k.shows("WRONG LEN?") && !k.shows("SHORT KEY"));
  k.snap("add_check_key");
  CHECK(k.pick("SAVE"));
  ok(k, "SAVED");  // no "keep old?": there was no key before
  CHECK(k.view() == View::kTotp);  // the site asks for a code now
  // RFC 6238 vector at 59 s: 94287082, last six digits.
  k.rtc.utc = 59;
  k.advance(50);
  CHECK(k.shows("287") && k.shows("082"));
  k.snap("add_first_code");
  e = stored(k, "SHOP");
  CHECK(password_of(e) == pw28);
  CHECK_MEM(e.totp_seed, "12345678901234567890", 20);
  (void)typed(k);
  k.press(Btn::kEnter);
  CHECK(typed(k) == "287082");
  k.press(Btn::kBack);
  CHECK(k.view() == View::kEntry);
  CHECK(k.pick("USER+PASS"));
  CHECK(typed(k) == std::string(mail) + "\t" + pw28);
  CHECK(k.pick("TYPE PASS"));
  CHECK(typed(k) == pw28);
}

// "2FA ONLY": no password, and a key that needs the wide field.
void only_2fa() {
  sim::KeyRig k(2);
  open_key(k);
  for (const char* key : {kKey20, kKey32}) {
    const char* name = key == kKey20 ? "GH" : "AMAZON";
    go_home(k);
    CHECK(k.pick("+ NEW"));
    CHECK(k.pick("2FA ONLY"));
    CHECK(k.view() == View::kNewLabel);
    k.type_name(name);
    CHECK(k.view() == View::kText);
    k.type_text(Set::kBase32, key);
    k.press(Btn::kEnterLong);
    if (key == kKey32) k.snap("add_check_long_key");
    CHECK(k.pick("SAVE"));
    ok(k, "SAVED");
    CHECK(k.view() == View::kTotp);
    std::uint8_t raw[40];
    std::size_t n = 0;
    CHECK(base32_decode(key, raw, sizeof(raw), n) == KeyText::kOk);
    char code[7] = {};
    format_code(totp(raw, n, k.rtc.utc), 6, code);
    CHECK(k.shows(std::string(code, 3).c_str()) && k.shows(code + 3));
    (void)typed(k);
    k.press(Btn::kEnter);
    CHECK(typed(k) == code);
    k.press(Btn::kBack);
    CHECK(k.view() == View::kEntry);
    CHECK(!k.shows("TYPE PASS") && !k.shows("USER+PASS") && k.shows("2FA CODE"));
    CHECK(k.pick("EDIT"));
    CHECK(!k.shows("DELETE 2FA") && !k.shows("ENTER"));
    CHECK(k.shows("PASSWORD") == (key == kKey20));  // no room for one next to a long key
    CHECK((stored(k, name).entry_flags & kFlagLongTotp) == (key == kKey32 ? kFlagLongTotp : 0));
  }
}

// A long key for an account with a password gets its own entry; the account
// stays as it was.
void long_key_gets_its_own_entry() {
  sim::KeyRig k(3);
  open_key(k);
  seed(k, {make("AMAZON", "hunter2hunter2")});
  open_edit(k, "AMAZON", "ADD 2FA");
  k.type_text(Set::kBase32, kKey32);
  k.press(Btn::kEnterLong);
  CHECK(k.pick("SAVE"));
  CHECK(k.view() == View::kOwnEntry);
  CHECK(k.shows("AMAZON 2FA"));
  k.snap("add_long_key_own_entry");
  k.press(Btn::kBack);
  CHECK(k.view() == View::kCheck);  // the key is still there
  CHECK(k.pick("SAVE"));
  // No room or no battery: nothing is lost, and it can be tried again.
  k.batt.mv = 900;
  CHECK(k.pick("MAKE IT"));
  ok(k, "LOW BATT");
  CHECK(k.view() == View::kOwnEntry);
  k.batt.mv = 1300;
  CHECK(k.pick("MAKE IT"));
  ok(k, "SAVED");
  CHECK(k.view() == View::kTotp);
  CHECK_EQ(k.a().index_size(), 2U);
  const EntryPlaintext acc = stored(k, "AMAZON");
  CHECK(password_of(acc) == "hunter2hunter2");
  CHECK((acc.entry_flags & kFlagHasTotp) == 0U);
  const EntryPlaintext two = stored(k, "AMAZON 2FA");
  std::uint8_t raw[40];
  std::size_t n = 0;
  CHECK(base32_decode(kKey32, raw, sizeof(raw), n) == KeyText::kOk);
  CHECK_EQ(n, 32U);
  CHECK_MEM(two.password, raw, 28);
  CHECK_MEM(two.totp_seed, raw + 28, 4);
}

// Hints on the check screen, FIX, DROP and stepping back out.
void check_screen() {
  sim::KeyRig k(4);
  open_key(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("2FA ONLY"));
  k.type_name("X");
  k.type_text(Set::kBase32, "GEZDGNBVGY3TQOJQG");  // 17: one too many
  k.press(Btn::kEnterLong);
  CHECK(k.shows("WRONG LEN?"));
  k.snap("add_check_odd_length");
  CHECK(k.pick("FIX"));
  CHECK(k.view() == View::kText && k.shows("17/64"));
  k.press(Btn::kUp);     // from the end to the last character
  k.press(Btn::kEnter);  // take it out
  CHECK(k.shows("16/64"));
  k.press(Btn::kEnterLong);
  CHECK(!k.shows("WRONG LEN?") && !k.shows("SHORT KEY"));
  k.press(Btn::kBack);  // back to typing, at the end
  CHECK(k.view() == View::kText && k.shows("16/64") && k.shows("U+D: DEL"));
  for (int i = 0; i < 8; ++i) k.press(Btn::kBack);
  k.press(Btn::kEnterLong);
  CHECK(k.shows("SHORT KEY"));
  k.press(Btn::kBack);
  for (int i = 0; i < 7; ++i) k.press(Btn::kBack);
  k.press(Btn::kEnterLong);  // one character: not even one byte
  CHECK(k.pick("SAVE"));
  ok(k, "TOO SHORT");
  CHECK(k.view() == View::kCheck);
  CHECK(k.pick("DISCARD"));
  CHECK(k.view() == View::kHome);
  CHECK_EQ(slots_used(k), 0);

  // Back from an empty text goes one step back each time, and the name stays.
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("(NONE)"));
  k.press(Btn::kEnterLong);  // no name yet: nothing happens
  CHECK(k.view() == View::kNewLabel);
  k.type_text(Set::kName, "   ");
  k.press(Btn::kEnterLong);  // only spaces is no name either
  CHECK(k.view() == View::kNewLabel);
  k.type_name("BANK ");
  CHECK(k.view() == View::kText);
  k.press(Btn::kBack);
  CHECK(k.view() == View::kNewLabel && k.shows("BANK"));
  for (int i = 0; i < 4; ++i) k.press(Btn::kBack);
  k.press(Btn::kBack);
  CHECK(k.view() == View::kNewUser);
  k.press(Btn::kBack);
  CHECK(k.view() == View::kNewRecipe);
  k.press(Btn::kBack);
  CHECK(k.view() == View::kHome);
  CHECK_EQ(slots_used(k), 0);
}

// A generated password is stored before it is typed out, so the lock that
// follows typing can't lose a password a website already has.
void inject_saves_first() {
  sim::KeyRig k(5);
  open_key(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("20 ABC1!#"));
  CHECK(k.pick("(NONE)"));
  k.type_name("NEWSITE");
  CHECK(k.view() == View::kNewPreview);
  // Not saved (low battery): not typed either.
  k.batt.mv = 900;
  (void)typed(k);
  CHECK(k.pick("TYPE IT"));
  ok(k, "NOT SAVED");
  CHECK(k.view() == View::kNewPreview);
  CHECK(typed(k).empty());
  k.batt.mv = 1300;
  CHECK(k.pick("TYPE IT"));
  CHECK(k.view() == View::kNewPreview && k.shows("AGAIN") && k.shows("SAVED"));
  k.snap("add_injected");
  const std::string first = typed(k);
  CHECK_EQ(first.size(), 20U);
  CHECK(password_of(stored(k, "NEWSITE")) == first);
  // The site didn't like it: another one replaces it in the same slot.
  CHECK(k.pick("NEW ONE"));
  CHECK(k.shows("TYPE IT") && !k.shows("AGAIN"));
  CHECK(password_of(stored(k, "NEWSITE")) == first);  // until the new one is used
  CHECK(k.pick("TYPE IT"));
  const std::string second = typed(k);
  CHECK(second != first);
  CHECK(password_of(stored(k, "NEWSITE")) == second);
  CHECK(k.pick("AGAIN"));
  CHECK(k.pick("YES"));
  CHECK(k.view() == View::kNewPreview);
  CHECK(typed(k) == second);
  k.advance(App::kLockAfterTypeMs + 100);
  CHECK(!k.session.unlocked());
  CHECK(!in_app_ram(k, second.c_str()));
  unlock(k);
  CHECK(k.pick("NEWSITE"));
  CHECK(k.pick("TYPE PASS"));
  CHECK(typed(k) == second);
  CHECK_EQ(slots_used(k), 1);
}

// ------------------------------------------------------------------ editing

void edit_name_user_enter() {
  sim::KeyRig k(6);
  open_key(k);
  EntryPlaintext e = make("GITHB", "pw-one", kKey20);
  e.entry_flags = static_cast<std::uint16_t>(e.entry_flags | kFlagFavorite);
  e.usage_count = 7;
  seed(k, {e});
  open_edit(k, "GITHB", "NAME");
  CHECK(k.view() == View::kNewLabel && k.shows("GITHB"));  // starts with the old name
  k.press(Btn::kBack);
  k.type_name("UB");
  CHECK(k.view() == View::kCheck && std::strcmp(k.scr().title, "NAME") == 0 && k.shows("GITHUB"));
  CHECK(k.pick("SAVE"));
  ok(k, "SAVED");
  CHECK(k.view() == View::kEntry && k.shows("GITHUB"));
  // Nothing else changed.
  EntryPlaintext now = stored(k, "GITHUB");
  CHECK_EQ(slots_used(k), 1);
  std::memcpy(e.label, now.label, sizeof(e.label));
  CHECK_MEM(&now, &e, sizeof(e));

  // A username, then none again.
  open_edit(k, "GITHUB", "USERNAME");
  CHECK(k.pick("+ ADD"));
  k.type_checked(Set::kText, "spinny");
  ok(k, "SAVED");
  CHECK(k.view() == View::kEntry && k.shows("USER+PASS"));
  CHECK(k.pick("USER+PASS"));
  CHECK(typed(k) == "spinny\tpw-one");
  // Enter after the password, on and off.
  open_edit(k, "GITHUB", "+ENTER:OFF");
  CHECK(k.view() == View::kEdit && k.shows("+ENTER:ON"));
  k.press(Btn::kBack);
  CHECK(k.pick("TYPE PASS"));
  CHECK(typed(k) == "pw-one\n");
  k.press(Btn::kEnterLong);
  unlock(k);
  open_edit(k, "GITHUB", "+ENTER:ON");
  CHECK((stored(k, "GITHUB").entry_flags & kFlagAppendEnter) == 0U);
  open_edit(k, "GITHUB", "USERNAME");
  CHECK(k.pick("(NONE)"));
  ok(k, "SAVED");
  CHECK(!k.shows("USER+PASS"));
  now = stored(k, "GITHUB");
  CHECK_EQ(now.username[0], 0U);
  CHECK((now.entry_flags & kFlagFavorite) != 0U && (now.entry_flags & kFlagHasTotp) != 0U);
  CHECK_EQ(now.usage_count, 8U);  // 7 + the one typed before an edit saved it (D1)
}

void change_password() {
  sim::KeyRig k(7);
  open_key(k);
  seed(k, {make("MAIL", "old-secret", kKey20)});
  // Generated, old one kept.
  open_edit(k, "MAIL", "PASSWORD");
  CHECK(k.view() == View::kNewRecipe && !k.shows("2FA ONLY"));
  CHECK(k.pick("16 ABC123"));
  CHECK(k.view() == View::kNewPreview && !k.shows("TYPE IT"));  // saved first, typed later
  const std::string gen = std::string(k.scr().lines[0]) + k.scr().lines[1];
  CHECK(password_of(stored(k, "MAIL")) == "old-secret");
  CHECK(k.pick("SAVE"));
  CHECK(k.view() == View::kKeepOld);
  k.snap("edit_keep_old");
  k.press(Btn::kBack);
  CHECK(k.view() == View::kNewPreview);  // same password as before
  CHECK(std::string(k.scr().lines[0]) + k.scr().lines[1] == gen);
  CHECK(k.pick("SAVE"));
  CHECK(k.pick("YES"));
  ok(k, "OLD KEPT");
  CHECK(k.view() == View::kEntry);
  CHECK(password_of(stored(k, "MAIL")) == gen);
  CHECK((stored(k, "MAIL").entry_flags & kFlagHasTotp) != 0U);
  EntryPlaintext old = stored(k, "MAIL OLD");
  CHECK(password_of(old) == "old-secret");
  CHECK((old.entry_flags & kFlagHasTotp) != 0U);

  // Typed, a second old copy gets a number.
  open_edit(k, " MAIL", "PASSWORD");
  CHECK(k.shows("20 ABC1!#"));
  CHECK(k.pick("MY OWN"));
  k.type_checked(Set::kText, "My own 1!");
  CHECK(k.view() == View::kKeepOld && k.shows("MAIL OLD2"));
  CHECK(k.pick("YES"));
  ok(k, "OLD KEPT");
  CHECK(password_of(stored(k, "MAIL OLD2")) == gen);
  CHECK(password_of(stored(k, "MAIL")) == "My own 1!");

  // Old one not wanted: replaced in place.
  const int before = slots_used(k);
  open_edit(k, " MAIL", "PASSWORD");
  CHECK(k.pick("MY OWN"));
  k.type_checked(Set::kText, "My own 2!");
  CHECK(k.pick("NO"));
  ok(k, "SAVED");
  CHECK_EQ(slots_used(k), before);
  CHECK(password_of(stored(k, "MAIL")) == "My own 2!");
  CHECK(!in_app_ram(k, "My own 1!"));

  // Dropped: nothing changes.
  open_edit(k, " MAIL", "PASSWORD");
  CHECK(k.pick("5 WORDS"));
  CHECK(k.pick("DISCARD"));
  CHECK(k.view() == View::kEdit);
  CHECK(password_of(stored(k, "MAIL")) == "My own 2!");
}

void change_2fa() {
  sim::KeyRig k(8);
  open_key(k);
  seed(k, {make("GIT", "pw", kKey20), make("AWS", nullptr, kKey32)});
  open_edit(k, "GIT", "CHANGE 2FA");
  CHECK(!in_app_ram(k, "GEZDGNBV"));  // the stored key is never put on the screen
  k.type_checked(Set::kBase32, "JBSWY3DPEHPK3PXP");
  CHECK(k.view() == View::kKeepOld);
  CHECK(k.pick("YES"));
  ok(k, "OLD KEPT");
  CHECK(k.view() == View::kTotp);
  EntryPlaintext e = stored(k, "GIT");
  const std::uint8_t hello[20] = {'H', 'e', 'l', 'l', 'o', '!', 0xDE, 0xAD, 0xBE, 0xEF};
  CHECK_MEM(e.totp_seed, hello, 20);  // no bytes of the longer old key left
  CHECK(password_of(e) == "pw");
  CHECK_MEM(stored(k, "GIT OLD").totp_seed, "12345678901234567890", 20);

  open_edit(k, " GIT", "DELETE 2FA");
  CHECK(k.view() == View::kConfirm);
  CHECK(k.pick("NO"));
  CHECK(k.view() == View::kEdit);
  CHECK(k.pick("DELETE 2FA"));
  CHECK(k.pick("YES"));
  ok(k, "DELETED");
  CHECK(k.view() == View::kEntry && !k.shows("2FA CODE"));
  e = stored(k, "GIT");
  const std::uint8_t zero[20] = {};
  CHECK_MEM(e.totp_seed, zero, 20);
  CHECK((e.entry_flags & (kFlagHasTotp | kFlagLongTotp)) == 0U);

  // A long key replaced by a short one, on a 2FA-only entry.
  open_edit(k, "AWS", "CHANGE 2FA");
  k.type_checked(Set::kBase32, kKey20);
  CHECK(k.pick("NO"));
  ok(k, "SAVED");
  e = stored(k, "AWS");
  CHECK((e.entry_flags & kFlagLongTotp) == 0U);
  CHECK(password_of(e).empty());
  CHECK_MEM(e.totp_seed, "12345678901234567890", 20);
  // Now there is room for a password: nothing old to keep.
  open_edit(k, "AWS", "PASSWORD");
  CHECK(k.pick("MY OWN"));
  k.type_checked(Set::kText, "root");
  ok(k, "SAVED");
  CHECK(password_of(stored(k, "AWS")) == "root");
  CHECK_MEM(stored(k, "AWS").totp_seed, "12345678901234567890", 20);
}

// ------------------------------------------------------------------ usernames

void saved_usernames() {
  sim::KeyRig k(9);
  open_key(k);
  const auto settings = [&k] {
    go_home(k);
    CHECK(k.pick("SETTINGS"));
    k.presses(kPin);
    CHECK(k.view() == View::kSettings);
    CHECK(k.pick("USERNAMES"));
    CHECK(k.view() == View::kUsers);
  };
  settings();
  CHECK(k.pick("+ ADD"));
  k.type_checked(Set::kText, "first.address@example.com");
  ok(k, "SAVED");
  CHECK(k.view() == View::kUsers);
  CHECK(k.pick("+ ADD"));
  k.type_checked(Set::kText, "first.address@example.org");
  ok(k, "SAVED");
  // Same first ten characters: the selected one is written out below.
  k.press(Btn::kUp);
  k.press(Btn::kDown);
  CHECK(k.shows("first.addr") && k.shows("e.com"));
  k.snap("usernames");
  // The same text again is not stored twice.
  CHECK(k.pick("+ ADD"));
  k.type_checked(Set::kText, "first.address@example.com");
  ok(k, "SAVED");
  CHECK_EQ(slots_used(k), 2);
  CHECK_EQ(k.a().index_size(), 0U);

  // One account uses the first one.
  go_home(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("first.addr"));
  k.type_name("SHOP");
  k.type_checked(Set::kText, "pw");
  ok(k, "SAVED");
  CHECK(k.pick("USER+PASS"));
  CHECK(typed(k) == "first.address@example.com\tpw");
  k.press(Btn::kEnterLong);
  unlock(k);

  // In use: can't be deleted. Changed: every account that uses it follows.
  settings();
  CHECK(k.pick("first.addr"));
  CHECK(k.view() == View::kUserCard);
  k.snap("username_card");
  CHECK(k.pick("DELETE"));
  CHECK(k.view() == View::kUsedBy && k.shows("USED BY") && k.shows("SHOP"));  // says who uses it
  k.snap("username_used_by");
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kUserCard);
  CHECK(k.pick("CHANGE"));
  CHECK(k.view() == View::kText && k.shows("25/47"));
  for (int i = 0; i < 3; ++i) k.press(Btn::kBack);
  k.type_checked(Set::kText, "net");
  ok(k, "SAVED");
  go_home(k);
  CHECK(k.pick("SHOP"));
  CHECK(k.pick("USER+PASS"));
  CHECK(typed(k) == "first.address@example.net\tpw");
  k.press(Btn::kEnterLong);
  unlock(k);
  // The unused one can go.
  settings();
  k.press(Btn::kDown);
  CHECK(k.shows("e.org"));
  k.press(Btn::kEnter);
  CHECK(k.pick("DELETE"));
  CHECK(k.view() == View::kConfirm);
  CHECK(k.pick("NO"));
  CHECK(k.view() == View::kUserCard);
  CHECK(k.pick("DELETE"));
  CHECK(k.pick("YES"));
  ok(k, "DELETED");
  CHECK_EQ(slots_used(k), 2);
  // Up to kMaxUserCards, then the list is full.
  for (std::size_t i = 1; i < kMaxUserCards; ++i) {
    CHECK(k.pick("+ ADD"));
    char u[8];
    std::snprintf(u, sizeof(u), "u%u", static_cast<unsigned>(i));
    k.type_checked(Set::kText, u);
    ok(k, "SAVED");
    if (i == 10U) {  // stay inside the 10-minute session
      k.press(Btn::kEnterLong);
      unlock(k);
      settings();
    }
  }
  CHECK(k.pick("+ ADD"));
  k.type_checked(Set::kText, "one more");
  ok(k, "LIST FULL");
  CHECK(k.view() == View::kCheck);
  CHECK(k.pick("DISCARD"));
  CHECK(k.pick("YES"));
  CHECK(k.view() == View::kUsers);
}

// ------------------------------------------------------------------ browse

// More accounts than one menu holds: every one can be reached.
void browse_many() {
  sim::KeyRig k(10);
  open_key(k);
  std::vector<EntryPlaintext> list;
  for (int i = 0; i < 60; ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "%c%02d", 'A' + i % 13, i);
    list.push_back(make(name, "x"));
  }
  list.push_back(make("ZED", "x"));
  seed(k, list);
  CHECK(k.pick("[A-M]"));
  k.snap("browse");
  std::string prev;
  for (int i = 0; i < 60; ++i) {
    CHECK(k.scr().cursor >= 0);
    const std::string cur = k.scr().lines[k.scr().cursor];
    CHECK(prev < cur);
    prev = cur;
    k.press(Btn::kDown, 50);
  }
  CHECK(std::strcmp(k.scr().lines[k.scr().cursor], "A00") == 0);  // around the end
  // Long presses jump from letter to letter.
  k.press(Btn::kDownLong);
  CHECK(std::strcmp(k.scr().lines[k.scr().cursor], "B01") == 0);
  k.press(Btn::kDownLong);
  k.press(Btn::kDown);
  CHECK(k.scr().lines[k.scr().cursor][0] == 'C');
  k.press(Btn::kUpLong);
  CHECK(std::strcmp(k.scr().lines[k.scr().cursor], "C02") == 0);
  k.press(Btn::kUpLong);
  CHECK(std::strcmp(k.scr().lines[k.scr().cursor], "B01") == 0);
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kEntry && k.shows("B01"));
  k.press(Btn::kBack);
  CHECK(k.pick("[N-Z]"));
  CHECK(k.shows("ZED"));
  k.press(Btn::kDownLong);
  k.press(Btn::kUpLong);
  k.press(Btn::kEnter);
  CHECK(k.shows("ZED") && k.view() == View::kEntry);
}

// ------------------------------------------------------------------ locks, power, room

// Every way out of a half-finished job leaves nothing in the app's memory.
void nothing_left_after_lock() {
  sim::KeyRig k(11);
  open_key(k);
  const char* pw = "Tr0ub4dor&3";
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("(NONE)"));
  k.type_name("SECRETNAME");
  k.type_text(Set::kText, pw);
  // Holding Enter is "done" here, not the instant lock.
  CHECK(k.session.unlocked());
  CHECK(in_app_ram(k, pw));
  k.press(Btn::kEnterLong);
  CHECK(k.view() == View::kCheck && k.session.unlocked());
  CHECK_EQ(slots_used(k), 0);
  k.press(Btn::kEnterLong);  // still not a lock: a slow press on SAVE
  CHECK(k.view() == View::kMessage && k.shows("SAVED") && k.shows("SECRETNAME"));
  k.press(Btn::kEnterLong);  // nothing left to lose: now it is the lock
  CHECK(!k.session.unlocked() && k.view() == View::kLocked && !k.shows("NOT SAVED"));
  CHECK(!in_app_ram(k, pw) && !in_app_ram(k, "SECRETNAME"));
  unlock(k);
  CHECK_EQ(slots_used(k), 1);

  // Idle while typing: the auto-lock still comes, and wipes it.
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("2FA ONLY"));
  k.type_name("N");
  k.type_text(Set::kBase32, kKey20);
  CHECK(in_app_ram(k, kKey20));
  k.advance(App::kAutoLockMs + 1000, 1000);
  CHECK(!k.session.unlocked());
  CHECK(!in_app_ram(k, "GEZDGNBV"));
  k.press(Btn::kUp);
  CHECK(k.view() == View::kLocked && k.shows("LAST TEXT") && k.shows("NOT SAVED"));
  k.snap("add_text_lost");
  unlock(k);

  // DISCARD wipes it as well. It asks first: that is a lot of presses.
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("(NONE)"));
  k.type_name("N");
  k.type_text(Set::kText, pw);
  k.press(Btn::kEnterLong);
  CHECK(k.pick("DISCARD"));
  CHECK(k.view() == View::kConfirm && k.shows("DISCARD?"));
  CHECK(k.pick("NO"));
  CHECK(k.view() == View::kCheck && k.shows(std::string(pw).substr(0, 10).c_str()));
  CHECK(k.pick("DISCARD"));
  CHECK(k.pick("YES"));
  CHECK(k.view() == View::kHome);
  CHECK(!in_app_ram(k, pw));
}

// Setting the Key on the Dock while typing keeps the text.
void docking_keeps_the_text() {
  sim::KeyRig k(12);
  open_key(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("(NONE)"));
  k.type_name("A");
  k.type_text(Set::kText, "abc");
  k.a().on_dock(true, k.now);
  CHECK(k.view() == View::kText && k.shows("abc"));
  k.a().on_dock(false, k.now);
  CHECK(k.view() == View::kText && k.shows("abc"));
  k.press(Btn::kEnterLong);
  CHECK(k.pick("SAVE"));
  ok(k, "SAVED");
  // The job is over: docking goes to the Dock menu again.
  k.a().on_dock(true, k.now);
  CHECK(k.view() == View::kCheckin || k.view() == View::kMessage || k.view() == View::kDock);
}

void full_vault_and_low_battery() {
  sim::KeyRig k(13);
  open_key(k);
  for (std::uint16_t s = 0; s < 495U; ++s) {
    char name[16];
    std::snprintf(name, sizeof(name), "E%03u", static_cast<unsigned>(s));
    CHECK(k.session.write_entry(s, make(name, "x")) == Status::kOk);
  }
  EntryPlaintext fav = make("AAA", "first");
  fav.entry_flags = static_cast<std::uint16_t>(fav.entry_flags | kFlagFavorite);
  CHECK(k.session.write_entry(0, fav) == Status::kOk);
  CHECK(k.session.write_entry(495, make("LAST", "x")) == Status::kOk);
  k.press(Btn::kEnterLong);
  unlock(k);
  CHECK_EQ(k.a().index_size(), 496U);

  // No room for the old copy: said so, nothing changed, NO still works.
  open_edit(k, "AAA", "PASSWORD");
  CHECK(k.pick("MY OWN"));
  k.type_checked(Set::kText, "second");
  CHECK(k.pick("YES"));
  ok(k, "VAULT FULL");
  CHECK(k.view() == View::kKeepOld);
  CHECK(password_of(stored(k, "AAA")) == "first");
  k.batt.mv = 900;
  CHECK(k.pick("NO"));
  ok(k, "LOW BATT");
  CHECK(k.view() == View::kKeepOld);
  CHECK(password_of(stored(k, "AAA")) == "first");
  k.batt.mv = 1300;
  CHECK(k.pick("NO"));
  ok(k, "SAVED");
  CHECK(password_of(stored(k, "AAA")) == "second");

  // No room for a new entry: the typed password stays on the screen.
  go_home(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("(NONE)"));
  k.type_name("NEW");
  k.type_checked(Set::kText, "typed");
  ok(k, "VAULT FULL");
  CHECK(k.view() == View::kCheck && k.shows("typed"));
  CHECK(k.pick("DISCARD"));
  CHECK(k.view() == View::kHome);
}

// Fixing one character in the middle doesn't cost the ones behind it.
void fix_in_the_middle() {
  sim::KeyRig k(15);
  open_key(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("(NONE)"));
  k.type_name("SITE");
  k.type_text(Set::kText, "cirrect horse battery");
  k.press(Btn::kEnterLong);
  CHECK(k.pick("FIX"));
  CHECK(k.scr().mark_line == 2);  // the cell after the text
  k.press(Btn::kDown);            // round the end to the first character
  k.press(Btn::kDown);
  CHECK(k.scr().mark_line == 0 && k.scr().mark_col == 1);
  k.snap("fix_mark");
  k.press(Btn::kEnter);
  k.type_text(Set::kText, "o");
  k.snap("fix_typing");
  k.press(Btn::kEnterLong);
  CHECK(k.view() == View::kCheck);
  CHECK(k.pick("SAVE"));
  ok(k, "SAVED");
  CHECK(password_of(stored(k, "SITE")) == "correct horse battery");
}

std::string code_of(const char* key, std::uint64_t t) {
  std::uint8_t b[kMaxTotpKeyBytes];
  std::size_t n = 0;
  CHECK(base32_decode(key, b, sizeof(b), n) == KeyText::kOk);
  char c[kTotpDigits + 1U] = {};
  format_code(totp(b, n, t), kTotpDigits, c);
  return c;
}

// The check screen of a 2FA key shows the code it gives now, so a wrong key is
// found while it can still be corrected.
void code_before_saving() {
  sim::KeyRig k(16);
  open_key(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("2FA ONLY"));
  k.type_name("CODES");
  k.type_text(Set::kBase32, kKey32);
  k.press(Btn::kEnterLong);
  CHECK(k.shows(("NOW " + code_of(kKey32, k.rtc.utc)).c_str()));
  k.snap("key_check_code");
  k.rtc.utc += 30;
  k.advance(100);
  CHECK(k.shows(("NOW " + code_of(kKey32, k.rtc.utc)).c_str()));
  k.rtc.valid = false;  // no clock: no code, and nothing made up
  k.advance(100);
  CHECK(k.view() == View::kCheck && !k.shows("NOW"));
  CHECK(k.pick("SAVE"));
  ok(k, "CODES");
  CHECK(k.view() == View::kTotp && k.shows("NO CLOCK"));
}

// What was chosen or typed before stepping back to the first menu must not
// end up in the entry made after that, and never in another entry's place.
void starting_over_is_fresh() {
  sim::KeyRig k(17);
  open_key(k);
  EntryPlaintext card{};
  CHECK(make_user_card(card, 0, "me@example.com") == Status::kOk);
  seed(k, {card, make("AAA", "first")});
  // A username chosen, then back twice.
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("me@example"));
  k.press(Btn::kBack);
  k.press(Btn::kBack);
  CHECK(k.pick("2FA ONLY"));
  k.type_name("ONLY");
  k.type_text(Set::kBase32, kKey20);
  k.press(Btn::kEnterLong);
  CHECK(k.pick("SAVE"));
  ok(k, "SAVED");
  std::uint8_t id = 0;
  CHECK(user_kind(stored(k, "ONLY"), id) == UserKind::kNone);

  // A password that could not be saved, then a 2FA key instead.
  go_home(k);
  CHECK(k.pick("AAA"));  // the entry looked at last
  go_home(k);
  k.batt.mv = 900;
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("(NONE)"));
  k.type_name("B");
  k.type_checked(Set::kText, "xyz");
  ok(k, "LOW BATT");
  for (int i = 0; i < 20 && k.view() != View::kNewRecipe; ++i) k.press(Btn::kBack);
  CHECK(k.pick("2FA ONLY"));
  k.type_name("C");
  k.type_text(Set::kBase32, kKey32);
  k.press(Btn::kEnterLong);
  CHECK(k.pick("SAVE"));
  ok(k, "LOW BATT");  // not the "needs its own entry" question
  for (int i = 0; i < 80 && k.view() != View::kNewRecipe; ++i) k.press(Btn::kBack);
  k.batt.mv = 1300;
  CHECK(k.pick("20 ABC1!#"));
  CHECK(k.pick("(NONE)"));
  k.type_name("D");
  CHECK(k.pick("SAVE"));
  ok(k, "SAVED");
  const EntryPlaintext d = stored(k, "D");
  CHECK_EQ(d.entry_flags, kFlagOccupied);
  CHECK_EQ(password_of(d).size(), 20U);
  CHECK(password_of(stored(k, "AAA")) == "first");
  CHECK_EQ(slots_used(k), 4);
}

// The kept copy is in the lists at once, also when the change itself failed.
void kept_copy_is_listed() {
  sim::KeyRig k(18);
  open_key(k);
  seed(k, {make("MICROSOFT", "first")});
  open_edit(k, "MICROSOFT", "PASSWORD");
  CHECK(k.pick("MY OWN"));
  k.type_checked(Set::kText, "second");
  // Enough for the copy, not for the change.
  const long before = k.flash.ops;
  {
    sim::KeyRig probe(18);
    probe.flash.mem = k.flash.mem;
    probe.boot();
    unlock(probe);
    const long from = probe.flash.ops;
    CHECK(probe.session.write_entry(static_cast<std::uint16_t>(probe.store.find_free_slot()), make("X", "y")) == Status::kOk);
    k.flash.ops_until_cut = probe.flash.ops - from;
  }
  CHECK(k.pick("YES"));
  CHECK(k.flash.ops > before);
  k.flash.reboot();  // one failed write; the Key stays on
  ok(k, "NOT SAVED");
  CHECK_EQ(k.a().index_size(), 1U);
  go_home(k);
  CHECK_EQ(k.a().index_size(), 2U);
  // Both names are too long for the list, and still not the same.
  CHECK(k.shows(" MICROSOFT") && k.shows(" MICRO~OLD"));
  k.snap("home_kept_copy");
  CHECK(k.pick("MICRO~OLD"));
  CHECK(k.shows("MICROS~OLD"));
  CHECK(k.pick("DELETE"));
  CHECK(k.view() == View::kConfirm && k.shows("MICROSOFT") && k.shows("OLD"));  // the whole name
  k.snap("delete_question");
  CHECK(k.pick("YES"));
  ok(k, "DELETED");
  CHECK(password_of(stored(k, "MICROSOFT")) == "first");
}

// EDIT > USERNAME starts on the present username, so Enter changes nothing.
void username_cursor() {
  sim::KeyRig k(19);
  open_key(k);
  EntryPlaintext a{}, b{};
  CHECK(make_user_card(a, 0, "one@example.com") == Status::kOk);
  CHECK(make_user_card(b, 5, "two@example.com") == Status::kOk);
  EntryPlaintext e = make("SITE", "pw");
  set_user_card(e, 5);
  seed(k, {a, b, e});
  open_edit(k, "SITE", "USERNAME");
  CHECK(k.view() == View::kNewUser && k.scr().cursor == 2 && k.shows("two@exampl"));
  k.press(Btn::kEnter);
  ok(k, "SAVED");
  std::uint8_t id = 0;
  CHECK(user_kind(stored(k, "SITE"), id) == UserKind::kCard && id == 5);

  // A username that is written in the entry itself isn't in the list: the
  // cursor is not on (NONE) either.
  EntryPlaintext old = make("OLD", "pw");
  std::memcpy(old.username, "bob", 3);
  go_home(k);
  seed(k, {old});
  open_edit(k, "OLD", "USERNAME");
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kText);
  go_home(k);
  CHECK(user_kind(stored(k, "OLD"), id) == UserKind::kInline);
}

// An account can name a card that can't be read (a damaged slot). A new
// username must not get that id, or the account would silently use it.
void lost_card_id_is_not_reused() {
  sim::KeyRig k(20);
  open_key(k);
  EntryPlaintext e = make("SITE", "pw");
  set_user_card(e, 0);
  seed(k, {e});
  CHECK(k.pick("SITE"));
  CHECK(!k.shows("USER+PASS"));
  open_edit(k, "SITE", "NAME");
  go_home(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("+ ADD"));
  k.type_checked(Set::kText, "new@example.com");
  k.type_name("OTHER");
  k.type_checked(Set::kText, "pw2");
  ok(k, "SAVED");
  std::uint8_t id = 0;
  CHECK(user_kind(stored(k, "OTHER"), id) == UserKind::kCard && id == 1);
  go_home(k);
  CHECK(k.pick("SITE"));
  CHECK(!k.shows("USER+PASS"));
}

// Entries with a flag this firmware doesn't know, and the version number that
// keeps older firmware away from the new kinds of record.
void other_firmware() {
  sim::KeyRig k(21);
  open_key(k);
  EntryPlaintext odd = make("FUTURE", "not a password");
  odd.entry_flags = static_cast<std::uint16_t>(odd.entry_flags | (1U << 9));
  CHECK(!has_password(odd));
  set_user_card(odd, 0);
  EntryPlaintext card{};
  CHECK(make_user_card(card, 0, "me@example.com") == Status::kOk);
  seed(k, {odd, card, make("LONG", nullptr, kKey32), make("SHORT", "pw", kKey20)});
  CHECK_EQ(k.a().index_size(), 2U);
  CHECK(!k.shows("FUTURE"));
  const auto version = [&](std::uint16_t slot) {
    EncryptedSlot raw{};
    k.store.read_raw_slot(slot, raw);
    return raw.aad.record_version;
  };
  CHECK_EQ(version(1), 2U);
  CHECK_EQ(version(2), 2U);
  CHECK_EQ(version(3), 1U);
  // The username it has can't be deleted, although it can't be listed.
  CHECK(k.pick("SETTINGS"));
  k.presses(kPin);
  CHECK(k.pick("USERNAMES"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kUserCard);
  CHECK(k.pick("DELETE"));
  CHECK(k.view() == View::kUsedBy && k.shows("(HIDDEN)"));
}

// ------------------------------------------------------------------ the D1 locks and typing

// Presses that keep the Key awake without changing the text.
void keep_busy(sim::KeyRig& k, std::uint32_t ms) {
  for (std::uint32_t t = 0; t < ms && k.session.unlocked(); t += 20000U) {
    k.advance(9900, 100);
    if (k.session.unlocked()) k.press(Btn::kUp, 100);
    k.advance(9900, 100);
    if (k.session.unlocked()) k.press(Btn::kBack, 100);  // takes the half-made choice back
  }
}

void locks_wait_for_typing() {
  sim::KeyRig k(22);
  open_key(k);
  seed(k, {make("SITE", "old-pw")});
  // The website wants the old password first; then the new one is typed in.
  CHECK(k.pick("SITE"));
  CHECK(k.pick("TYPE PASS"));
  CHECK(k.view() == View::kEntry && k.shows("TYPED") && k.shows("LOCK IN 30"));
  k.snap("entry_typed");
  k.advance(12000);
  CHECK(k.shows("LOCK IN 18"));
  CHECK(k.pick("EDIT"));
  CHECK(k.pick("PASSWORD"));
  CHECK(k.pick("MY OWN"));
  k.type_text(Set::kText, "new-");
  keep_busy(k, 60000);
  CHECK(k.session.unlocked() && k.view() == View::kText && k.shows("new-"));
  k.type_checked(Set::kText, "pw");
  CHECK(k.pick("NO"));
  ok(k, "SAVED");
  CHECK(k.session.unlocked());
  // Saved: now the lock comes, whatever is pressed.
  k.advance(29000);
  CHECK(k.session.unlocked());
  k.press(Btn::kDown);
  k.advance(2000);
  CHECK(!k.session.unlocked() && !k.a().display_on());
  k.press(Btn::kUp);
  CHECK(k.view() == View::kLocked && !k.shows("NOT SAVED"));
  unlock(k);
  CHECK(password_of(stored(k, "SITE")) == "new-pw");

  // A generated password that was typed out is stored: nothing to wait for.
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("20 ABC1!#"));
  CHECK(k.pick("(NONE)"));
  k.type_name("GEN");
  CHECK(k.pick("TYPE IT"));
  k.advance(31000);
  CHECK(!k.session.unlocked());
}

void session_cap_waits_once() {
  sim::KeyRig k(23);
  open_key(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("2FA ONLY"));
  k.type_name("SLOW");
  k.type_text(Set::kBase32, "GEZDGNBVGY3TQOJ");
  keep_busy(k, App::kSessionCapMs + 60000);
  CHECK(k.session.unlocked() && k.shows("15/64"));
  k.type_text(Set::kBase32, "Q");
  k.press(Btn::kEnterLong);
  CHECK(k.pick("SAVE"));
  ok(k, "SAVED");
  CHECK(k.view() == View::kTotp);  // time for the first code
  // Starting another text doesn't put the lock off again, and says so.
  k.advance(10000);
  go_home(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("2FA ONLY"));
  k.type_text(Set::kName, "ABC");
  k.advance(15000);
  CHECK(k.session.unlocked() && std::strncmp(k.scr().title, "LOCK ", 5) == 0);
  k.advance(5000);
  CHECK(!k.session.unlocked());
  CHECK(!in_app_ram(k, "ABC"));
  unlock(k);
  CHECK_EQ(slots_used(k), 1);

  // And 20 minutes are the end, with a warning in the last one.
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("2FA ONLY"));
  k.type_name("N");
  k.type_text(Set::kBase32, "GEZD");
  bool warned = false;
  std::uint32_t t = 0;
  for (; t < App::kTypingCapMs + 60000U && k.session.unlocked(); t += 20000U) {
    keep_busy(k, 20000);
    if (std::strncmp(k.scr().title, "LOCK ", 5) == 0) {
      if (!warned) k.snap("typing_last_minute");
      warned = true;
    }
  }
  CHECK(warned && !k.session.unlocked());
  CHECK(t > App::kTypingCapMs - 60000U && t <= App::kTypingCapMs + 20000U);
  k.press(Btn::kUp);
  CHECK(k.shows("NOT SAVED"));
  // Left alone, the 2 minutes of D11 count as ever.
  unlock(k);
  CHECK(!k.shows("NOT SAVED"));
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  CHECK(k.pick("(NONE)"));
  k.type_text(Set::kName, "IDLE");
  k.advance(App::kAutoLockMs + 100);
  CHECK(!k.session.unlocked());
}

// Only a text holds the locks off, not a menu that is left open.
void menus_do_not_wait() {
  sim::KeyRig k(25);
  open_key(k);
  seed(k, {make("SITE", "pw"), make("GOOGLE WORK ADS", "a"), make("GOOGLE HOME ADS", "b")});
  CHECK(k.pick("SITE"));
  CHECK(k.pick("TYPE PASS"));
  go_home(k);
  CHECK(k.pick("+ NEW"));
  k.advance(31000);
  CHECK(!k.session.unlocked());
  k.press(Btn::kUp);
  CHECK(!k.shows("NOT SAVED"));
  unlock(k);
  // Holding Enter in a menu with nothing typed is the instant lock.
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("MY OWN"));
  k.press(Btn::kEnterLong);
  CHECK(!k.session.unlocked() && !k.shows("NOT SAVED"));
  unlock(k);
  // A rename that was only opened loses nothing.
  open_edit(k, "SITE", "NAME");
  k.advance(App::kAutoLockMs + 100);
  CHECK(!k.session.unlocked());
  k.press(Btn::kUp);
  CHECK(!k.shows("NOT SAVED"));
  unlock(k);
  // A generated password that is not saved yet does get lost, also at the question.
  open_edit(k, "SITE", "PASSWORD");
  CHECK(k.pick("20 ABC1!#"));
  CHECK(k.pick("SAVE"));
  CHECK(k.view() == View::kKeepOld);
  k.advance(App::kAutoLockMs + 100);
  k.press(Btn::kUp);
  CHECK(k.view() == View::kLocked && k.shows("NOT SAVED"));
  unlock(k);
  // Two names that look the same in ten columns: the entry shows all of it.
  CHECK(k.pick("GOOGL~ADS"));
  CHECK(std::strcmp(k.scr().title, "GOOGLE~ADS") == 0);
  CHECK((k.shows("GOOGLE") && k.shows("WORK ADS")) != k.shows("HOME ADS"));
  CHECK(k.pick("TYPE PASS"));
  CHECK(k.shows("WORK ADS") != k.shows("HOME ADS"));
  CHECK(k.shows("TYPED") && k.shows("LOCK IN") && k.shows("U+D: BACK"));
  k.snap("entry_long_name");
}

// Holding Enter once more after the name must not type the new password into
// the computer: TYPE IT is the first item there.
void hold_enter_never_types() {
  sim::KeyRig k(26);
  open_key(k);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("20 ABC1!#"));
  CHECK(k.pick("(NONE)"));
  k.type_name("SITE");
  k.press(Btn::kEnterLong);
  CHECK(k.view() == View::kNewPreview && k.session.unlocked());
  CHECK(typed(k).empty());
  CHECK(k.pick("TYPE IT"));
  CHECK_EQ(typed(k).size(), 20U);
  k.press(Btn::kEnterLong);  // it is saved now, so this locks
  CHECK(!k.session.unlocked() && !k.shows("NOT SAVED"));
}

// After WIPE ALL no name or username is left in the app's memory.
void wipe_all_leaves_nothing() {
  sim::KeyRig k(24);
  open_key(k);
  std::vector<EntryPlaintext> list;
  for (std::uint8_t i = 0; i < 10U; ++i) {
    EntryPlaintext c{};
    char t[32];
    std::snprintf(t, sizeof(t), "person%u@example.com", static_cast<unsigned>(i));
    CHECK(make_user_card(c, i, t) == Status::kOk);
    list.push_back(c);
  }
  list.push_back(make("PRIVATE", "pw"));
  seed(k, list);
  CHECK(k.pick("SETTINGS"));
  k.presses(kPin);
  CHECK(k.pick("USERNAMES"));
  k.press(Btn::kBack);
  CHECK(k.pick("WIPE ALL"));
  CHECK(k.pick("YES"));
  ok(k, "WIPED");
  CHECK(!in_app_ram(k, "person") && !in_app_ram(k, "PRIVATE"));
}

// Power cut at every flash operation of "change the password, keep the old
// one": the old password is always still in the vault, and an entry is never
// damaged.
void power_cut_while_changing() {
  sim::KeyRig base(14);
  open_key(base);
  seed(base, {make("MAIL", "old-secret", kKey20), make("OTHER", "untouched")});
  const auto flash = base.flash.mem;
  bool finished = false;
  int cuts = 0;
  for (long cut = 0; cut < 2000 && !finished; ++cut) {
    sim::KeyRig k(14);
    k.flash.mem = flash;
    k.boot();
    unlock(k);
    open_edit(k, "MAIL", "PASSWORD");
    CHECK(k.pick("MY OWN"));
    k.type_checked(Set::kText, "new-secret");
    k.flash.ops_until_cut = cut;
    CHECK(k.pick("YES"));
    finished = !k.flash.dead;
    cuts += k.flash.dead ? 1 : 0;
    k.boot();
    unlock(k);
    int n = 0;
    const std::string now = password_of(stored(k, "MAIL", &n));
    CHECK_EQ(n, 1);
    int olds = 0;
    const std::string old = password_of(stored(k, "MAIL OLD", &olds));
    CHECK(olds <= 1);
    CHECK(now == "old-secret" || (now == "new-secret" && olds == 1));
    if (olds == 1) CHECK(old == "old-secret");
    if (finished) CHECK(now == "new-secret");
    CHECK(password_of(stored(k, "OTHER")) == "untouched");
  }
  CHECK(finished);
  CHECK(cuts > 20);
}

}  // namespace

int main() {
  own_account();
  only_2fa();
  long_key_gets_its_own_entry();
  check_screen();
  inject_saves_first();
  edit_name_user_enter();
  change_password();
  change_2fa();
  saved_usernames();
  browse_many();
  nothing_left_after_lock();
  docking_keeps_the_text();
  full_vault_and_low_battery();
  fix_in_the_middle();
  code_before_saving();
  starting_over_is_fresh();
  kept_copy_is_listed();
  username_cursor();
  lost_card_id_is_not_reused();
  other_firmware();
  locks_wait_for_typing();
  session_cap_waits_once();
  menus_do_not_wait();
  hold_enter_never_types();
  wipe_all_leaves_nothing();
  power_cut_while_changing();
  return check::finish("test_app_entry");
}
