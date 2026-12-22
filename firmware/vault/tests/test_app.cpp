// Key UI building blocks (buttons, PIN, generator, recents, renderer) and the App state machine driven by simulated button presses.
// Set KND_SCREENS=<dir> to save every snapped screen as a PNG.
#include <cstring>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "check.hpp"
#include "knd/vault/bip39.hpp"
#include "sim_app.hpp"

using namespace knd::vault;
using knd::ui::Btn;
using View = App::View;
namespace bip39 = knd::bip39;
namespace ui = knd::ui;

namespace {

// ------------------------------------------------------------------ parts

void buttons() {
  ui::ButtonDecoder d;
  Btn out[2];
  std::uint32_t t = 0;
  // Short press: fires on release.
  CHECK_EQ(d.update(true, false, false, t, out), 0U);
  t += 100;
  CHECK_EQ(d.update(false, false, false, t, out), 1U);
  CHECK(out[0] == Btn::kUp);
  // Bounce shorter than the debounce time: nothing.
  CHECK_EQ(d.update(false, true, false, t, out), 0U);
  CHECK_EQ(d.update(false, false, false, t + 5, out), 0U);
  // Long press: fires once while held, nothing on release.
  t += 1000;
  CHECK_EQ(d.update(false, false, true, t, out), 0U);
  CHECK_EQ(d.update(false, false, true, t + 599, out), 0U);
  CHECK_EQ(d.update(false, false, true, t + 600, out), 1U);
  CHECK(out[0] == Btn::kEnterLong);
  CHECK_EQ(d.update(false, false, true, t + 2000, out), 0U);
  CHECK_EQ(d.update(false, false, false, t + 2100, out), 0U);
  // Chord Up+Down = Back once; the single presses are dropped, no long press.
  t += 5000;
  CHECK_EQ(d.update(true, false, false, t, out), 0U);
  CHECK_EQ(d.update(true, true, false, t + 40, out), 0U);
  CHECK_EQ(d.update(true, true, false, t + 70, out), 1U);
  CHECK(out[0] == Btn::kBack);
  CHECK_EQ(d.update(true, true, false, t + 1500, out), 0U);
  CHECK_EQ(d.update(false, true, false, t + 1600, out), 0U);
  CHECK_EQ(d.update(false, false, false, t + 1700, out), 0U);
  // And it works again afterwards.
  CHECK_EQ(d.update(false, true, false, t + 2000, out), 0U);
  CHECK_EQ(d.update(false, false, false, t + 2100, out), 1U);
  CHECK(out[0] == Btn::kDown);

  // Scanned every 5 ms; `steps` = which buttons are held, and for how long.
  const auto run = [&](std::initializer_list<std::pair<const char*, std::uint32_t>> steps) {
    std::string got;
    ui::ButtonDecoder dec;
    for (const auto& [held, ms] : steps) {
      const bool u = std::strchr(held, 'U') != nullptr, dn = std::strchr(held, 'D') != nullptr;
      for (std::uint32_t i = 0; i < ms; i += 5U, t += 5U) {
        const std::size_t n = dec.update(u, dn, false, t, out);
        for (std::size_t j = 0; j < n; ++j) got += out[j] == Btn::kBack ? 'B' : (out[j] == Btn::kUp ? 'U' : (out[j] == Btn::kDown ? 'D' : '?'));
      }
    }
    return got;
  };
  // Down held, Up tapped: one Back per tap, and Down doesn't count at the end.
  CHECK(run({{"D", 200}, {"DU", 100}, {"D", 80}, {"DU", 100}, {"D", 80}, {"DU", 100}, {"D", 900}, {"", 100}}) == "BBB");
  // Rolling from one to the other is two presses.
  CHECK(run({{"U", 100}, {"UD", 15}, {"D", 100}, {"", 50}}) == "UD");
  // Contacts that bounce while the chord starts, is held and ends: one Back.
  CHECK(run({{"U", 60}, {"UD", 5}, {"U", 5}, {"UD", 300}, {"U", 5}, {"UD", 200}, {"D", 5}, {"UD", 5}, {"D", 40}, {"", 5},
             {"D", 5}, {"", 50}}) == "B");
  // The same when the button is only looked at every 20 ms.
  std::string slow;
  ui::ButtonDecoder dec;
  const char* const seen[] = {"U", "UD", "UD", "UD", "UD", "U", "UD", "UD", "D", "UD", "UD", "", "", ""};
  for (const char* held : seen) {
    t += 20U;
    const std::size_t n = dec.update(std::strchr(held, 'U') != nullptr, std::strchr(held, 'D') != nullptr, false, t, out);
    for (std::size_t j = 0; j < n; ++j) slow += out[j] == Btn::kBack ? 'B' : '?';
  }
  CHECK(slow == "B");
  // A contact gap while Enter is held is not a second hold.
  int holds = 0;
  for (std::uint32_t i = 0; i < 2000U; i += 10U, t += 10U) {
    const std::size_t n = dec.update(false, false, i != 900U && i != 910U, t, out);
    for (std::size_t j = 0; j < n; ++j) holds += out[j] == Btn::kEnterLong ? 1 : 100;
  }
  CHECK_EQ(holds, 1);
}

void pin_entry() {
  ui::PinEntry p;
  p.start(10, true);
  const Btn seq[] = {Btn::kUp, Btn::kUpLong, Btn::kDown, Btn::kDownLong, Btn::kEnter, Btn::kEnterLong, Btn::kUp,
                     Btn::kDown, Btn::kEnter};
  for (Btn b : seq) CHECK(!p.press(b));
  CHECK_EQ(p.typed(), 9U);
  CHECK(p.press(Btn::kDown));
  CHECK_MEM(p.buffer(), "UuDdEeUDED", 10);
  // Back clears without submitting.
  p.start(10, true);
  CHECK(!p.press(Btn::kUp));
  CHECK(!p.press(Btn::kBack));
  CHECK_EQ(p.typed(), 0U);
  // Long press off: long presses are ignored, not turned into short ones.
  p.start(10, false);
  CHECK(!p.press(Btn::kUpLong));
  CHECK_EQ(p.typed(), 0U);
  for (int i = 0; i < 9; ++i) CHECK(!p.press(Btn::kEnter));
  CHECK(p.press(Btn::kDown));
  // Length is clamped to 10 (security D2).
  p.start(8, true);
  CHECK_EQ(p.length(), 10U);
  p.start(30, true);
  CHECK_EQ(p.length(), 10U);
}

void generator() {
  sim::SimTrng trng;
  char pw[28];
  // Charset and length of every recipe, over many draws; rough uniformity.
  int counts[128] = {};
  for (int n = 0; n < 2000; ++n) {
    CHECK(ui::generate_password(ui::Recipe::kFull20, trng, pw));
    CHECK_EQ(std::strlen(pw), 20U);
    for (int i = 0; i < 20; ++i) {
      CHECK(pw[i] >= '!' && pw[i] <= '~');
      ++counts[static_cast<int>(pw[i])];
    }
  }
  int lo = 1 << 30, hi = 0;
  for (int c = '!'; c <= '~'; ++c) {
    lo = std::min(lo, counts[c]);
    hi = std::max(hi, counts[c]);
  }
  // 40000 draws over 94 symbols: ~425 each. A modulo bias would show here.
  CHECK(lo > 340 && hi < 520);

  CHECK(ui::generate_password(ui::Recipe::kAlnum16, trng, pw));
  CHECK_EQ(std::strlen(pw), 16U);
  for (int i = 0; i < 16; ++i) CHECK(std::isalnum(static_cast<unsigned char>(pw[i])) != 0);

  CHECK(ui::generate_password(ui::Recipe::kPassphrase, trng, pw));
  CHECK(std::strlen(pw) >= 19U && std::strlen(pw) <= 24U);
  int dashes = 0;
  for (std::size_t i = 0; pw[i]; ++i) dashes += pw[i] == '-';
  CHECK_EQ(dashes, 4);
  CHECK(pw[0] >= 'A' && pw[0] <= 'Z');

  CHECK(ui::generate_password(ui::Recipe::kPin6, trng, pw));
  CHECK_EQ(std::strlen(pw), 6U);
  for (int i = 0; i < 6; ++i) CHECK(pw[i] >= '0' && pw[i] <= '9');

  trng.fail = true;
  CHECK(!ui::generate_password(ui::Recipe::kFull20, trng, pw));
  for (char c : pw) CHECK_EQ(c, '\0');  // nothing half-made is left behind
}

void renderer() {
  ui::Screen s;
  s.set_title("TITLE IS TOO LONG");
  CHECK(std::strcmp(s.title, "TITLE IS T") == 0);
  for (int i = 0; i < 14; ++i) s.addf("LINE %d", i);
  CHECK_EQ(s.n_lines, ui::kLines);
  CHECK(s.contains("LINE 11") && !s.contains("LINE 12"));
  s.cursor = 0;
  ui::Framebuffer fb;
  ui::render(s, fb);
  // Title row has pixels, the divider is a full line, the cursor row is inverted.
  bool title_px = false;
  for (std::size_t x = 0; x < ui::kWidth; ++x) {
    for (std::size_t y = 1; y < 9; ++y) title_px = title_px || fb.get(x, y);
  }
  CHECK(title_px);
  for (std::size_t x = 0; x < ui::kWidth; ++x) CHECK(fb.get(x, 10));
  CHECK(fb.get(0, 13));  // inverted background at the left margin
  CHECK(!fb.get(0, 13 + 9));
  // Portrait mapping: logical (0, 0) is panel row 63, column 0.
  fb.clear();
  fb.set(0, 0, true);
  CHECK_EQ(fb.panel()[7 * 128 + 0], 0x80);
  fb.set(63, 127, true);
  CHECK_EQ(fb.panel()[0 * 128 + 127], 0x01);
}

// ------------------------------------------------------------------ App

constexpr const char* kPin = "UuDdEUDEUD";  // 10 presses, long press on (security D2)
constexpr const char* kWrongPin = "UUUUUUUUUU";

std::string lower(const char* s) {
  std::string o;
  for (; *s; ++s) o += static_cast<char>(*s >= 'A' && *s <= 'Z' ? *s - 'A' + 'a' : *s);
  return o;
}

// Fresh Key -> NEW VAULT -> PIN -> 24 words -> quiz -> home. Returns the words.
std::vector<std::string> setup_key(sim::KeyRig& k, const char* pin = kPin, bool snap = false) {
  std::vector<std::string> words;
  CHECK(k.view() == View::kSetupMenu);
  if (snap) k.snap("setup_menu");
  CHECK(k.pick("NEW VAULT"));
  CHECK(k.view() == View::kSetupPin);  // security D2: no PIN type / length menus
  k.presses("UuDd");
  if (snap) k.snap("new_pin");
  k.presses(pin + 4);
  CHECK(k.view() == View::kSetupPinConfirm);
  k.presses(pin);
  CHECK(k.view() == View::kSetupWords);
  for (int page = 0; page < 4; ++page) {
    if (snap && page == 0) k.snap("setup_words");
    for (int i = 0; i < 6; ++i) {
      const char* l = k.scr().lines[i];
      const char* w = l + 2;
      if (*w == ' ') ++w;
      words.push_back(lower(w));
    }
    k.press(Btn::kEnter);
  }
  CHECK_EQ(words.size(), 24U);
  for (int q = 0; q < 3; ++q) {
    CHECK(k.view() == View::kSetupQuiz);
    if (snap && q == 0) k.snap("quiz");
    unsigned pos = 0;
    CHECK(std::sscanf(k.scr().title, "WORD %u?", &pos) == 1);
    std::string up = words[pos - 1];
    for (auto& c : up) c = static_cast<char>(c - 'a' + 'A');
    CHECK(k.pick(up.c_str()));
  }
  CHECK(k.view() == View::kMessage);
  CHECK(k.shows("READY"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kHome);
  k.advance(1000);
  CHECK(k.session.unlocked());
  return words;
}

// Types the 24 words through the app with a mirrored WordEntry (Down = next
// letter / word, Enter = select), like a user would.
void type_words_on_key(sim::KeyRig& k, const std::vector<std::string>& words) {
  bip39::WordEntry we;
  for (const auto& target : words) {
    std::size_t i = 0;
    while (we.mode() == bip39::WordEntry::Mode::kLetters) {
      while (we.current_letter() != target[i]) { we.next(); k.press(Btn::kDown, 100); }
      we.select();
      k.press(Btn::kEnter, 100);
      ++i;
    }
    char w[9];
    for (int guard = 0; guard < 64; ++guard) {
      bip39::word(static_cast<std::uint16_t>(we.list_first() + we.list_pos()), w);
      if (target == w) break;
      we.next();
      k.press(Btn::kDown, 100);
    }
    we.select();
    k.press(Btn::kEnter, 100);
  }
}

void unlock(sim::KeyRig& k, const char* pin = kPin) {
  CHECK(k.view() == View::kLocked);
  k.presses(pin);
}

// Adds an entry: + NEW -> recipe -> username -> name -> SAVE.
void add_entry(sim::KeyRig& k, const char* recipe, const char* user, const char* name, bool snap = false) {
  CHECK(k.view() == View::kHome);
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick(recipe));
  CHECK(k.view() == View::kNewUser);
  CHECK(k.pick(user));
  CHECK(k.view() == View::kNewLabel);
  k.type_name(name);
  CHECK(k.view() == View::kNewPreview);
  if (snap) k.snap("new_preview");
  CHECK(k.pick("SAVE"));
  CHECK(k.shows("SAVED"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kEntry);  // the new entry, ready to use
  k.press(Btn::kBack);
  CHECK(k.view() == View::kHome);
}

void app_setup_and_entries() {
  sim::KeyRig k(1);
  const auto words = setup_key(k, kPin, true);
  k.snap("home_empty");
  CHECK_EQ(k.config.data().pin_len, 10U);
  CHECK((k.config.data().ui_flags & 1U) == 0U);
  CHECK(k.config.has_key_id());
  // Setup with a valid clock records the time (floor for a Dock's clock).
  CHECK_EQ(k.config.data().last_checkin_utc, k.rtc.utc);
  // The words decode to the vault's Backup Key.
  std::uint16_t idx[24];
  for (int i = 0; i < 24; ++i) idx[i] = static_cast<std::uint16_t>(bip39::find(words[i].c_str()));
  std::uint8_t key[32];
  CHECK(bip39::words_to_key(idx, key));
  k.session.lock();
  CHECK(k.session.unlock_with_backup_key(key) == Status::kOk);

  add_entry(k, "16 ABC123", "(NONE)", "GITHUB", true);
  add_entry(k, "5 WORDS", "(NONE)", "BANK");
  add_entry(k, "20 ABC1!#", "(NONE)", "ZOO");
  CHECK_EQ(k.a().index_size(), 3U);
  k.snap("home");
  CHECK(k.shows(" GITHUB") && k.shows(" BANK") && k.shows(" ZOO"));

  // Type a password: Comms powers up, frames go out, then it powers off 60 s later.
  CHECK(k.pick("GITHUB"));
  CHECK(k.view() == View::kEntry);
  k.snap("entry");
  const std::size_t before = k.uart.bytes.size();
  CHECK(k.pick("TYPE PASS"));
  CHECK(k.comms.powered());
  CHECK(k.uart.bytes.size() > before + 16U);
  CHECK_EQ(k.gpio.invariant2_violations, 0);
  CHECK_EQ(k.uart.bytes_without_af, 0);
  // Security D1: the Key locks 30 s after typing, whatever is pressed meanwhile;
  // locking also powers Comms off and wipes the RAM index.
  k.advance(20000, 1000);
  k.press(Btn::kDown);
  k.press(Btn::kUp);  // presses do not extend the 30 s
  k.advance(8000, 1000);
  CHECK(k.session.unlocked());
  CHECK(k.comms.powered());
  k.advance(2000, 1000);
  CHECK(!k.session.unlocked());
  CHECK(k.view() == View::kLocked);
  CHECK(!k.comms.powered());
  CHECK(!k.a().display_on());
  CHECK_EQ(k.a().index_size(), 0U);
  CHECK_EQ(k.gpio.invariant2_violations, 0);
  // The next press only wakes the display.
  k.press(Btn::kDown);
  CHECK(k.a().display_on());
  CHECK(k.view() == View::kLocked);
  unlock(k);
  CHECK(k.pick("GITHUB"));
  CHECK(k.view() == View::kEntry);

  // Favourite: moves to the top of home.
  CHECK(k.pick("FAVORITE"));
  CHECK(k.view() == View::kEntry);
  k.press(Btn::kBack);
  CHECK(k.view() == View::kHome);
  CHECK(std::strcmp(k.scr().lines[0], "*GITHUB") == 0);

  // Browse halves.
  CHECK(k.pick("[N-Z]"));
  CHECK(k.view() == View::kBrowse);
  CHECK(k.shows("ZOO") && !k.shows("BANK"));
  k.press(Btn::kBack);
  CHECK(k.pick("[A-M]"));
  CHECK(k.shows("BANK") && k.shows("GITHUB") && !k.shows("ZOO"));
  k.press(Btn::kBack);

  // Delete with confirmation.
  CHECK(k.pick("ZOO"));
  CHECK(k.pick("DELETE"));
  CHECK(k.view() == View::kConfirm);
  CHECK(k.pick("NO"));
  CHECK(k.view() == View::kEntry);
  CHECK(k.pick("DELETE"));
  CHECK(k.pick("YES"));
  CHECK(k.shows("DELETED"));
  k.press(Btn::kEnter);
  CHECK_EQ(k.a().index_size(), 2U);

  // Auto-lock after 2 minutes idle; RAM index wiped.
  k.advance(App::kAutoLockMs + 1000, 1000);
  CHECK(k.view() == View::kLocked);
  CHECK(!k.session.unlocked());
  CHECK_EQ(k.a().index_size(), 0U);
  k.press(Btn::kUp);  // wake
  k.snap("locked");
  unlock(k);
  CHECK(k.view() == View::kHome);
  CHECK_EQ(k.a().index_size(), 2U);

  // Long-press Enter locks at once.
  k.press(Btn::kEnterLong);
  CHECK(k.view() == View::kLocked && !k.session.unlocked());

  // Survives a power cycle.
  k.boot();
  CHECK(k.view() == View::kLocked);
  unlock(k);
  CHECK(k.view() == View::kHome);
  CHECK_EQ(k.a().index_size(), 2U);
}

void app_usage_weekly() {
  sim::KeyRig k(2);
  (void)setup_key(k);
  add_entry(k, "6 DIGITS", "(NONE)", "A");
  add_entry(k, "6 DIGITS", "(NONE)", "B");
  // Use B three times: it rises above A on home without any flash write.
  for (int i = 0; i < 3; ++i) {
    CHECK(k.pick(" B"));
    CHECK(k.pick("TYPE PASS"));
    k.press(Btn::kBack);
  }
  CHECK(std::strcmp(k.scr().lines[0], " B") == 0);
  EntryPlaintext e{};
  CHECK(k.session.read_entry(1, e) == Status::kOk);
  CHECK_EQ(e.usage_count, 0U);  // not saved yet (D1)
  // Lock before a week: still not saved.
  k.press(Btn::kEnterLong);
  unlock(k);
  CHECK(k.session.read_entry(1, e) == Status::kOk);
  CHECK_EQ(e.usage_count, 0U);
  // Note: RAM counts are lost on unlock in this build (reset); a week later
  // the counts saved at lock time are what persists.
  for (int i = 0; i < 2; ++i) {
    CHECK(k.pick(" B"));
    CHECK(k.pick("TYPE PASS"));
    k.press(Btn::kBack);
  }
  k.rtc.utc += 8U * 86400U;
  k.press(Btn::kEnterLong);  // lock: a week has passed, counts are written
  CHECK(k.session.unlock(reinterpret_cast<const std::uint8_t*>(kPin), 10) == Status::kOk);
  CHECK(k.session.read_entry(1, e) == Status::kOk);
  CHECK_EQ(e.usage_count, 2U);
}

void app_wrong_pins_wipe() {
  sim::KeyRig k(3);
  (void)setup_key(k);
  add_entry(k, "6 DIGITS", "(NONE)", "X");
  k.press(Btn::kEnterLong);
  k.presses(kWrongPin);
  CHECK(k.shows("WRONG PIN") && k.shows("9 LEFT"));
  k.snap("wrong_pin");
  k.press(Btn::kEnter);
  // Back clears a half-typed PIN without costing a try.
  k.presses("UUU");
  k.press(Btn::kBack);
  CHECK(k.view() == View::kLocked);
  CHECK_EQ(k.session.attempts_left(), 9U);
  // A power cut doesn't reset the count.
  k.boot();
  CHECK_EQ(k.session.attempts_left(), 9U);
  // Security D2: from the 3rd wrong PIN on, the Key makes you wait first
  // (30 s, 1, 2, 5, 10, 30, 60 min). Presses during the wait cost nothing.
  for (std::uint32_t used = 1; used < kMaxPinAttempts - 1U; ++used) {
    k.presses(kWrongPin);
    k.press(Btn::kEnter);
    const std::uint32_t wait = App::kPinWaitMs[used + 1U];
    if (wait > 0U) {
      CHECK(k.shows("WAIT"));
      if (used + 1U == 3U) k.snap("pin_wait");
      k.presses(kWrongPin);
      CHECK_EQ(k.session.attempts_left(), kMaxPinAttempts - used - 1U);
      if (used + 1U == 5U) {  // a power cut restarts the wait, never skips it
        k.boot();
        CHECK(k.shows("WAIT"));
        k.presses(kWrongPin);
        CHECK_EQ(k.session.attempts_left(), kMaxPinAttempts - used - 1U);
      }
      k.advance(wait + 1000U, 1000);
      k.press(Btn::kBack);  // wakes the display
      CHECK(!k.shows("WAIT"));
    }
  }
  CHECK_EQ(k.session.attempts_left(), 1U);
  k.presses(kWrongPin);
  CHECK(k.shows("WIPED"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kSetupMenu);
  CHECK(!k.store.provisioned());
  // Comms bonds were wiped too (Comms powered for it, then off again).
  CHECK(!k.comms.powered());
  CHECK_EQ(k.gpio.invariant2_violations, 0);
}

// Security D1: an unlocked session never lasts more than 10 minutes, even
// with a button pressed every minute.
void app_session_cap() {
  sim::KeyRig k(6);
  (void)setup_key(k);
  CHECK(k.view() == View::kHome);
  for (int i = 0; i < 9; ++i) {
    k.advance(60000, 1000);
    k.press(Btn::kDown);
    k.press(Btn::kUp);
  }
  CHECK(k.session.unlocked());
  k.advance(61000, 1000);
  CHECK(!k.session.unlocked());
  CHECK(k.view() == View::kLocked);
  CHECK_EQ(k.a().index_size(), 0U);
}

// Roshan 2026-12-18: the millisecond clock stands still in STOP2, and the
// time asleep comes from the RTC. If the RTC can't be read around a sleep,
// nobody knows how long the Key was asleep, so it locks (PIN asked again; no
// strike, no wipe).
void app_sleep_without_clock_locks() {
  sim::KeyRig k(8);
  (void)setup_key(k);
  add_entry(k, "5 WORDS", "(NONE)", "BANK");
  k.advance(App::kDisplayOffMs + 1000, 1000);  // display off: the main loop would sleep now
  CHECK(!k.a().display_on());
  CHECK(k.session.unlocked());

  // A sleep of 20 s with a working clock: the time is handed back for the
  // millisecond clock and the session stays open.
  std::uint32_t slept = k.a().on_wake(5000U, 5020U);
  CHECK_EQ(slept, 20000U);
  k.now += slept;
  k.a().tick(k.now);
  CHECK(k.session.unlocked());

  // The RTC does not answer after the next sleep.
  slept = k.a().on_wake(5020U, 0U);
  CHECK_EQ(slept, 0U);
  CHECK(!k.session.unlocked());
  CHECK(k.view() == View::kLocked);
  CHECK_EQ(k.a().index_size(), 0U);  // RAM index wiped, as for any lock

  // An ordinary lock: the PIN opens it, nothing was wiped, no try was used.
  CHECK_EQ(k.strikes.outstanding(), 0U);
  k.press(Btn::kUp);  // wake
  unlock(k);
  CHECK(k.view() == View::kHome);
  CHECK_EQ(k.a().index_size(), 1U);

  // The RTC did not answer before the sleep.
  k.advance(App::kDisplayOffMs + 1000, 1000);
  CHECK(k.session.unlocked());
  CHECK_EQ(k.a().on_wake(0U, 5100U), 0U);
  CHECK(!k.session.unlocked());
  CHECK(k.view() == View::kLocked);

  // The clock went backwards (the RTC lost its supply and started again).
  k.press(Btn::kUp);
  unlock(k);
  k.advance(App::kDisplayOffMs + 1000, 1000);
  CHECK(k.session.unlocked());
  CHECK_EQ(k.a().on_wake(5200U, 40U), 0U);
  CHECK(!k.session.unlocked());

  // Already locked: nothing to do, and the PIN screen is left as it is.
  CHECK_EQ(k.a().on_wake(0U, 0U), 0U);
  CHECK(k.view() == View::kLocked);
  k.press(Btn::kUp);
  unlock(k);
  CHECK(k.view() == View::kHome);
}

// A clock chip that answers but does not count (on the hand-wired PCF8563
// adapter: a crystal that isn't running) reads the same before and after
// every sleep. That looks like "no time passed", so the lock timers would
// never fire and the session would stay open for good. The app notices that
// the reading did not move while the Key was awake, and locks.
void app_sleep_with_a_stopped_clock_locks() {
  sim::KeyRig k(11);
  (void)setup_key(k);
  add_entry(k, "5 WORDS", "(NONE)", "BANK");
  CHECK(k.shows("BACKUP!"));  // never backed up, and the Key knows the date
  k.a().rtc_reading(5000U, k.now);  // main(): the first reading, right after begin()
  k.advance(App::kDisplayOffMs + 1000, 1000);  // awake for half a minute
  CHECK(k.session.unlocked());
  CHECK(!k.a().rtc_stalled());

  // Going to sleep, the RTC still says 5000.
  CHECK_EQ(k.a().on_wake(5000U, 5000U), 0U);
  CHECK(k.a().rtc_stalled());
  CHECK(!k.session.unlocked());
  CHECK(k.view() == View::kLocked);
  CHECK_EQ(k.a().index_size(), 0U);
  CHECK_EQ(k.strikes.outstanding(), 0U);  // an ordinary lock: no try used, nothing wiped

  // A clock that stands still is no clock: the date is not used either (no
  // TOTP codes, no backup reminder), as when the RTC lost its supply.
  k.press(Btn::kUp);
  unlock(k);
  CHECK(k.view() == View::kHome);
  CHECK(k.shows("HOME") && !k.shows("BACKUP!"));
  CHECK_EQ(k.a().index_size(), 1U);

  // It locks at every wake for as long as the clock stands still.
  k.advance(App::kDisplayOffMs + 1000, 1000);
  CHECK(k.session.unlocked());
  CHECK_EQ(k.a().on_wake(5000U, 5000U), 0U);
  CHECK(!k.session.unlocked());

  // The clock counts again: back to normal.
  k.press(Btn::kUp);
  unlock(k);
  k.advance(App::kDisplayOffMs + 1000, 1000);
  const std::uint32_t slept = k.a().on_wake(5031U, 5051U);
  CHECK_EQ(slept, 20000U);
  CHECK(!k.a().rtc_stalled());
  k.now += slept;
  k.a().tick(k.now);
  CHECK(k.session.unlocked());
  k.press(Btn::kUp);
  CHECK(k.shows("BACKUP!"));
}

// The same second before and after a sleep is normal when the sleep was
// short. Only awake time counts against the clock, and a working clock is
// never mistaken for a stopped one.
void app_short_sleeps_are_not_a_stopped_clock() {
  sim::KeyRig k(12);
  (void)setup_key(k);
  k.a().rtc_reading(5000U, k.now);
  k.advance(App::kDisplayOffMs + 1000, 1000);  // display off: the main loop sleeps
  CHECK_EQ(k.a().on_wake(5031U, 5031U), 0U);   // asleep for less than a second
  CHECK(k.session.unlocked());
  CHECK(!k.a().rtc_stalled());
  // Woken and back to sleep within that same second, a few times (the Hall
  // sensor passing a magnet, say).
  for (int i = 0; i < 4; ++i) {
    k.advance(400, 100);
    CHECK_EQ(k.a().on_wake(5031U, 5031U), 0U);
    CHECK(k.session.unlocked());
    CHECK(!k.a().rtc_stalled());
  }
  // But the awake time adds up over such sleeps: after kRtcStallMs awake
  // with the reading still at 5031, the clock is not counting.
  for (int i = 0; i < 4; ++i) {
    k.advance(400, 100);
    (void)k.a().on_wake(5031U, 5031U);
  }
  CHECK(k.a().rtc_stalled());
  CHECK(!k.session.unlocked());

  // A working clock: the reading moves while the Key is awake.
  k.press(Btn::kUp);
  unlock(k);
  k.advance(App::kDisplayOffMs + 1000, 1000);
  CHECK_EQ(k.a().on_wake(5071U, 5071U), 0U);
  CHECK(!k.a().rtc_stalled());
  CHECK(k.session.unlocked());

  // After a real sleep the millisecond clock jumps forward by the time
  // asleep. That jump is not awake time: going straight back to sleep in the
  // same RTC second must not look like a stopped clock.
  k.advance(1000, 100);
  const std::uint32_t slept = k.a().on_wake(5072U, 5092U);
  CHECK_EQ(slept, 20000U);
  k.now += slept;
  k.a().tick(k.now);
  k.advance(200, 100);
  CHECK_EQ(k.a().on_wake(5092U, 5092U), 0U);
  CHECK(!k.a().rtc_stalled());
  CHECK(k.session.unlocked());
}

// Without the reading from main() at boot there is nothing to compare the
// first sleep with: the stopped clock is caught one sleep later.
void app_stopped_clock_without_a_boot_reading() {
  sim::KeyRig k(13);
  (void)setup_key(k);
  k.advance(App::kDisplayOffMs + 1000, 1000);
  CHECK_EQ(k.a().on_wake(5000U, 5000U), 0U);
  CHECK(k.session.unlocked());
  k.press(Btn::kUp);
  k.advance(App::kDisplayOffMs + 1000, 1000);
  CHECK_EQ(k.a().on_wake(5000U, 5000U), 0U);
  CHECK(k.a().rtc_stalled());
  CHECK(!k.session.unlocked());
}

// The time asleep is capped, so a very long sleep can't wrap the 32-bit
// millisecond clock back into "a moment ago" (49.7 days is 2^32 ms).
void app_long_sleep_locks() {
  for (const std::uint32_t asleep_s : {180U, 5000000U, 4294968U, 0xFFFFFFF0U}) {
    sim::KeyRig k(9);
    (void)setup_key(k);
    k.advance(App::kDisplayOffMs + 1000, 1000);
    CHECK(k.session.unlocked());

    const std::uint32_t slept = k.a().on_wake(7U, 7U + asleep_s);
    CHECK_EQ(slept, asleep_s == 180U ? 180000U : App::kMaxSleepMs);
    CHECK(k.session.unlocked());  // a known time: the timers decide, on the next tick
    k.now += slept;
    k.a().tick(k.now);
    CHECK(!k.session.unlocked());
    CHECK(k.view() == View::kLocked);
  }
}

// Before setup there is no session to lock: a sleep without a clock changes nothing.
void app_sleep_without_clock_before_setup() {
  sim::KeyRig k(10);
  const View before = k.view();
  CHECK(!k.store.provisioned());
  CHECK_EQ(k.a().on_wake(0U, 0U), 0U);
  CHECK(k.view() == before);
}

void app_change_pin_and_settings() {
  sim::KeyRig k(4);
  (void)setup_key(k);
  // Security D1: Settings asks for the PIN again. Back cancels.
  CHECK(k.pick("SETTINGS"));
  CHECK(k.view() == View::kReauth);
  k.snap("reauth");
  k.press(Btn::kBack);
  CHECK(k.view() == View::kHome);
  CHECK(k.session.unlocked());
  // A wrong PIN here locks the Key and counts as a strike.
  CHECK(k.pick("SETTINGS"));
  k.presses("DDDDDDDDDD");
  CHECK(k.shows("WRONG PIN"));
  CHECK(!k.session.unlocked());
  CHECK_EQ(k.session.attempts_left(), kMaxPinAttempts - 1U);
  k.press(Btn::kEnter);
  unlock(k);
  CHECK_EQ(k.session.attempts_left(), kMaxPinAttempts);
  CHECK(k.pick("SETTINGS"));
  k.presses(kPin);
  CHECK(k.view() == View::kSettings);
  k.snap("settings");
  // Output cycles BLE1..4, USB.
  CHECK(k.pick("OUT: BLE1"));
  CHECK(k.shows("OUT: BLE2"));
  CHECK_EQ(k.config.data().output, 1U);
  // New PIN: always 10 presses with long press (security D2). Back leaves.
  CHECK(k.pick("NEW PIN"));
  CHECK(k.view() == View::kNewPin);
  k.press(Btn::kBack);
  CHECK(k.view() == View::kSettings);
  CHECK(k.pick("NEW PIN"));
  k.presses("UDEUDEUDEu");
  CHECK(k.view() == View::kNewPinConfirm);
  k.presses("UDEUDEUDEU");  // mismatch (short instead of long press)
  CHECK(k.shows("NO MATCH"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kNewPin);
  k.presses("UDEUDEUDEu");
  k.presses("UDEUDEUDEu");
  CHECK(k.shows("PIN SAVED"));
  k.press(Btn::kEnter);
  CHECK_EQ(k.config.data().pin_len, 10U);
  CHECK((k.config.data().ui_flags & 1U) == 0U);
  k.press(Btn::kEnterLong);
  k.presses(kPin);  // old PIN no longer opens it
  CHECK(k.shows("WRONG PIN"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kLocked);
  k.presses("UDEUDEUDEu");
  CHECK(k.view() == View::kHome);

  // BLE host pairing shows a 6-digit passkey.
  CHECK(k.pick("SETTINGS"));
  k.presses("UDEUDEUDEu");
  CHECK(k.pick("PAIR HOST"));
  CHECK(k.view() == View::kBlePair);
  k.snap("ble_pair");
  CHECK(k.comms.powered());
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kSettings);
  k.advance(3 * App::kCommsOffMs + 1000, 1000);
  CHECK(!k.comms.powered());

  // Wipe all from settings.
  CHECK(k.view() == View::kLocked);  // 3 min idle also auto-locked
  k.press(Btn::kUp);                  // wakes the display only
  k.presses("UDEUDEUDEu");
  CHECK(k.pick("SETTINGS"));
  k.presses("UDEUDEUDEu");
  CHECK(k.pick("WIPE ALL"));
  CHECK(k.pick("YES"));
  CHECK(k.shows("WIPED"));
  CHECK(!k.store.provisioned());
}

// Security D6: no dead-man switch. Months without a Dock never lock or wipe;
// the home title only nags for a Backup. The 24 words still open the vault.
void app_no_dead_man() {
  sim::KeyRig k(5);
  const auto words = setup_key(k);
  add_entry(k, "6 DIGITS", "(NONE)", "MAIL");
  CHECK(k.shows("BACKUP!"));  // never backed up
  k.press(Btn::kEnterLong);
  k.rtc.utc += 400U * 86400U;
  for (int i = 0; i < 250; ++i) {  // far past the old 200-unlock wipe
    unlock(k);
    CHECK(k.view() == View::kHome);
    k.press(Btn::kEnterLong);
  }
  CHECK(k.store.provisioned());
  // A recent Backup clears the reminder; it comes back after 30 days.
  k.config.data().last_backup_utc = k.rtc.utc - 86400U;
  unlock(k);
  CHECK(k.shows("HOME") && !k.shows("BACKUP!"));
  k.press(Btn::kEnterLong);
  k.rtc.utc += 30U * 86400U;
  unlock(k);
  CHECK(k.shows("BACKUP!"));
  CHECK_EQ(k.a().index_size(), 1U);
  // Forgot the PIN: the 24 words open the vault, with or without a clock.
  k.press(Btn::kEnterLong);
  k.rtc.valid = false;
  k.press(Btn::kBack);
  CHECK(k.pick("24 WORDS"));
  CHECK(k.view() == View::kOverrideWords);
  k.snap("words_entry");
  type_words_on_key(k, words);
  CHECK(k.view() == View::kHome);
  CHECK_EQ(k.a().index_size(), 1U);
}

void app_words_from_lock_menu() {
  sim::KeyRig k(6);
  const auto words = setup_key(k);
  k.press(Btn::kEnterLong);
  // Forgot the PIN: Back on the empty PIN screen opens the menu.
  k.press(Btn::kBack);
  CHECK(k.view() == View::kLockMenu);
  CHECK(!k.shows("RESTORE"));  // only when docked
  CHECK(k.pick("24 WORDS"));
  // A wrong word: checksum fails, the last word is taken back to fix.
  auto bad = words;
  bad[23] = bad[23] == "zoo" ? "abandon" : "zoo";
  type_words_on_key(k, bad);
  CHECK(k.shows("TYPO?") || k.shows("WRONG"));
}

// ------------------------------------------------------------------ PIN chip (ATECC608B try limit)

using sim::SimBinder;

const std::vector<std::string> kOtherWords = [] {
  std::vector<std::string> w(23, "zoo");
  w.push_back("vote");  // BIP-39 vector for 32 x 0xFF
  return w;
}();

void words_key(const std::vector<std::string>& words, std::uint8_t key[32]) {
  std::uint16_t idx[24];
  for (int i = 0; i < 24; ++i) idx[i] = static_cast<std::uint16_t>(bip39::find(words[i].c_str()));
  CHECK(bip39::words_to_key(idx, key));
}
bool chip_owned_by(const sim::KeyRig& k, const std::vector<std::string>& words) {
  std::uint8_t key[32], root[32];
  words_key(words, key);
  VaultSession::derive_owner_root(key, root);
  return k.binder.owned_by(root);
}
void use_up_the_chip(sim::KeyRig& k) { k.binder.count = k.binder.match; }
// Nine wrong PINs were typed before; the tenth goes through the screen.
void strike_out(sim::KeyRig& k) {
  const std::uint8_t bad[10] = {'E', 'E', 'E'};
  k.press(Btn::kEnterLong);
  for (std::uint32_t i = 0; i < kMaxPinAttempts - 1U; ++i) (void)k.session.unlock(bad, sizeof(bad));
  CHECK(k.view() == View::kLocked);
  k.presses(kWrongPin);
  CHECK(k.shows("WIPED") && k.shows("TOO MANY"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kSetupMenu);
}

void app_chip_limit_on_the_lock_screen() {
  sim::KeyRig k(20);
  const auto words = setup_key(k);
  add_entry(k, "6 DIGITS", "(NONE)", "MAIL");
  // Someone used up seven tries behind the strike log's back.
  k.press(Btn::kEnterLong);
  CHECK(k.shows("10 TRIES"));
  k.binder.count = k.binder.match - 3U;
  k.boot();
  CHECK(k.shows("3 TRIES"));
  CHECK(!k.shows("U+D: MENU"));
  k.presses(kWrongPin);
  CHECK(k.shows("WRONG PIN") && k.shows("2 LEFT"));
  k.press(Btn::kEnter);
  CHECK(k.shows("2 TRIES"));
  use_up_the_chip(k);
  const int calls = k.binder.calls;
  k.presses(kPin);  // the right one, but the chip won't check it any more
  CHECK(k.shows("CHIP LIMIT") && k.shows("24 WORDS"));
  k.snap("chip_limit");
  CHECK_EQ(k.binder.calls, calls);
  CHECK_EQ(k.strikes.outstanding(), 1U);  // only the wrong one
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kLocked);
  CHECK(k.shows("0 TRIES") && k.shows("U+D: MENU"));  // the way to the words
  k.press(Btn::kBack);
  CHECK(k.pick("24 WORDS"));
  type_words_on_key(k, words);
  CHECK(k.view() == View::kHome);
  CHECK(k.shows("MAIL"));
  k.press(Btn::kEnterLong);
  CHECK(k.shows("10 TRIES"));
  unlock(k);
  CHECK(k.view() == View::kHome);
}

void app_chip_limit_in_enter_pin() {
  sim::KeyRig k(21);
  (void)setup_key(k);
  add_entry(k, "6 DIGITS", "(NONE)", "MAIL");
  use_up_the_chip(k);
  CHECK(k.pick("SETTINGS"));
  CHECK(k.view() == View::kReauth);
  k.presses(kPin);
  CHECK(k.shows("CHIP LIMIT") && k.shows("24 WORDS"));
  CHECK(!k.session.unlocked());  // locked first
  CHECK_EQ(k.a().index_size(), 0U);
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kLocked);
}

void app_silent_chip_costs_nothing() {
  sim::KeyRig k(22);
  (void)setup_key(k);
  k.press(Btn::kEnterLong);
  k.binder.no_answer = true;
  for (int i = 0; i < 12; ++i) {
    k.presses(kPin);
    CHECK(k.shows("NOT TRIED") && k.shows("ERROR"));
    k.press(Btn::kEnter);
    CHECK(k.view() == View::kLocked);
  }
  CHECK_EQ(k.strikes.outstanding(), 0U);
  k.binder.no_answer = false;
  unlock(k);
  CHECK(k.view() == View::kHome);
}

// The vault opened, but the chip did not get its tries back.
void app_warns_when_the_chip_is_not_refilled() {
  sim::KeyRig k(23);
  (void)setup_key(k);
  auto chip_misses_the_refill = [&] {
    k.binder.fault = SimBinder::Fault::kSilent;
    k.binder.steps_until_fault = 2;  // tries_left, bind, then the refill
  };
  auto chip_is_back = [&] {
    k.binder.no_answer = false;
    k.binder.reboot();
  };
  // From the lock screen, then home.
  k.press(Btn::kEnterLong);
  chip_misses_the_refill();
  unlock(k);
  CHECK(k.session.unlocked());
  CHECK(k.shows("PIN CHIP") && k.shows("9 LEFT"));
  k.snap("chip_note");
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kHome);
  chip_is_back();
  // In front of Settings.
  chip_misses_the_refill();
  CHECK(k.pick("SETTINGS"));
  k.presses(kPin);
  CHECK(k.shows("PIN CHIP") && k.shows("8 LEFT"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kSettings);
  k.press(Btn::kBack);
  chip_is_back();
  // A good unlock with a working chip says nothing and refills.
  k.press(Btn::kEnterLong);
  unlock(k);
  CHECK(k.view() == View::kHome);
  CHECK_EQ(k.binder.tries(), 10U);

  // In front of a Backup: it goes on, unless the Key was lifted meanwhile
  // (a Backup view that can't send would keep the Key from locking).
  for (const bool lifted : {false, true}) {
    k.a().on_dock(true, k.now);  // not paired: NO DOCK, then the Dock menu
    k.press(Btn::kEnter);
    CHECK(k.view() == View::kDock);
    CHECK(k.pick("BACKUP"));
    chip_misses_the_refill();
    k.presses(kPin);
    CHECK(k.shows("PIN CHIP"));
    if (lifted) k.a().on_dock(false, k.now);
    k.press(Btn::kEnter);
    CHECK(k.view() == (lifted ? View::kHome : View::kBackup));
    chip_is_back();
    if (!lifted) k.a().on_dock(false, k.now);
    CHECK(k.view() == View::kHome);
  }
  // Locked while the message is up: Enter only leads to the lock screen.
  k.press(Btn::kEnterLong);
  chip_misses_the_refill();
  unlock(k);
  CHECK(k.shows("PIN CHIP"));
  k.advance(App::kAutoLockMs + 1000, 1000);
  CHECK(!k.session.unlocked());
  CHECK(k.view() == View::kLocked);
}

void app_docked_unlock_with_a_chip_note() {
  // Docked and paired: the check-in starts after the message.
  sim::KeyRig k(24);
  (void)setup_key(k);
  std::uint8_t sub[32];
  const std::uint8_t k_dock[32] = {0xD0};
  CHECK(k.session.derive_subkey("KND-KDOCK-v1", sub) == Status::kOk);
  CHECK(k.config.save_pairing(sub, k_dock, k.rtc.utc, k.trng) == Status::kOk);
  k.press(Btn::kEnterLong);
  k.a().on_dock(true, k.now);
  k.binder.fault = SimBinder::Fault::kSilent;
  k.binder.steps_until_fault = 2;
  unlock(k);
  CHECK(k.shows("PIN CHIP"));
  const std::size_t frames = k.ir.frames.size();
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kCheckin);
  CHECK_EQ(k.ir.frames.size(), frames + 1U);  // a new request, with time left for the answer
}

void app_new_vault_needs_a_free_chip() {
  sim::KeyRig k(25);
  // Not set up at the bench, or silent: said before any PIN or words.
  k.binder.set_up = false;
  CHECK(k.pick("NEW VAULT"));
  CHECK(k.shows("CHIP") && k.shows("NOT SET UP"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kSetupMenu);
  k.binder.set_up = true;
  k.binder.no_answer = true;
  CHECK(k.pick("NEW VAULT"));
  CHECK(k.shows("CHIP ERROR"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kSetupMenu);
  k.binder.no_answer = false;
  const auto words = setup_key(k);
  CHECK(chip_owned_by(k, words));

  // Ten wrong PINs: the chip stays with the old vault until its words come.
  strike_out(k);
  CHECK(k.pick("NEW VAULT"));
  CHECK(k.shows("OLD VAULT") && k.shows("24 WORDS"));
  k.snap("old_vault");
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kReleaseWords);
  CHECK(k.shows("OLD VAULT") && k.shows("WORD 1/24"));
  k.snap("old_vault_words");
  k.press(Btn::kBack);  // leave: nothing was typed
  CHECK(k.view() == View::kSetupMenu);
  CHECK(k.pick("NEW VAULT"));
  k.press(Btn::kEnter);
  auto typo = words;
  typo[23] = typo[23] == "zoo" ? "abandon" : "zoo";
  type_words_on_key(k, typo);
  if (k.shows("TYPO?")) {  // checksum: the last word is taken back
    k.press(Btn::kEnter);
    CHECK(k.view() == View::kReleaseWords && k.shows("WORD 24/24"));
    k.press(Btn::kBack);  // clear the 23 others by leaving and coming back
    while (k.view() == View::kReleaseWords) k.press(Btn::kBack);
    CHECK(k.pick("NEW VAULT"));
    k.press(Btn::kEnter);
  }
  type_words_on_key(k, kOtherWords);  // good words, of another vault
  CHECK(k.shows("WRONG") && k.shows("WORDS"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kReleaseWords);
  k.binder.no_answer = true;
  type_words_on_key(k, words);
  CHECK(k.shows("CHIP ERROR"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kReleaseWords);
  k.binder.no_answer = false;
  type_words_on_key(k, words);
  CHECK(k.view() == View::kSetupPin);  // on with NEW VAULT
  CHECK(k.binder.owned_by(nullptr));
  k.press(Btn::kBack);
  CHECK(k.view() == View::kSetupMenu);
  const auto fresh = setup_key(k);  // no question this time
  CHECK(chip_owned_by(k, fresh));
  CHECK_EQ(k.binder.tries(), 10U);
}

void app_wipe_all_frees_the_chip() {
  for (const bool silent : {false, true}) {
    sim::KeyRig k(26);
    const auto words = setup_key(k);
    CHECK(k.pick("SETTINGS"));
    k.presses(kPin);
    CHECK(k.pick("WIPE ALL"));
    k.binder.no_answer = silent;
    CHECK(k.pick("YES"));
    CHECK(k.shows("WIPED"));
    CHECK(!k.store.provisioned());
    CHECK(k.shows("KEEP WORDS") == silent);
    k.binder.no_answer = false;
    k.press(Btn::kEnter);
    CHECK(k.pick("NEW VAULT"));
    if (!silent) {
      CHECK(k.view() == View::kSetupPin);
      continue;
    }
    CHECK(k.shows("OLD VAULT"));
    k.press(Btn::kEnter);
    type_words_on_key(k, words);
    CHECK(k.view() == View::kSetupPin);
  }
}

void app_setup_fails_on_the_chip() {
  sim::KeyRig k(27);
  // The chip goes silent at the very end, while it changes hands.
  std::vector<std::string> words;
  CHECK(k.pick("NEW VAULT"));
  k.presses(kPin);
  k.presses(kPin);
  for (int page = 0; page < 4; ++page) {
    for (int i = 0; i < 6; ++i) {
      const char* w = k.scr().lines[i] + 2;
      if (*w == ' ') ++w;
      words.push_back(lower(w));
    }
    k.press(Btn::kEnter);
  }
  for (int q = 0; q < 3; ++q) {
    unsigned pos = 0;
    CHECK(std::sscanf(k.scr().title, "WORD %u?", &pos) == 1);
    std::string up = words[pos - 1];
    for (auto& c : up) c = static_cast<char>(c - 'a' + 'A');
    if (q == 2) {
      k.binder.fault = SimBinder::Fault::kSilent;
      k.binder.fault_after = true;
      // check_setup, refill (2), bind, refill refused, then the new owner
      k.binder.steps_until_fault = 5;
    }
    CHECK(k.pick(up.c_str()));
  }
  CHECK(k.shows("SETUP FAIL") && k.shows("KEEP WORDS"));
  CHECK(!k.store.provisioned() && !k.session.unlocked());
  k.press(Btn::kEnter);
  k.binder.no_answer = false;
  CHECK(chip_owned_by(k, words));
  CHECK(k.pick("NEW VAULT"));
  CHECK(k.shows("OLD VAULT"));
  k.press(Btn::kEnter);
  type_words_on_key(k, words);
  CHECK(k.view() == View::kSetupPin);
}

// A Backup of `k`'s open vault, as the Dock would keep it.
std::vector<std::uint8_t> backup_of(sim::KeyRig& k) {
  VaultImage img(k.store, k.flash);
  CHECK(img.prepare(k.session) == Status::kOk);
  std::vector<std::uint8_t> file(kImageBytes);
  img.read(0, file.data(), file.size());
  return file;
}

// Docks the Key, picks RESTORE and sends `file` straight into the app; leaves
// it at the 24-word entry.
void receive_backup(sim::KeyRig& k, const std::vector<std::uint8_t>& file) {
  k.a().on_dock(true, k.now);
  if (k.view() == View::kMessage) k.press(Btn::kEnter);  // NO DOCK (not paired)
  if (k.view() == View::kLocked) k.press(Btn::kBack);
  CHECK(k.pick("RESTORE"));
  CHECK(k.view() == View::kRestoreRx);
  const std::uint16_t chunks = static_cast<std::uint16_t>((file.size() + 63U) / 64U);
  IrFrame f{};
  f.type = knd::proto::IrFrameType::kHelloRestore;
  f.seq = 0xFFFFU;
  f.total = chunks;
  f.len = 38;
  const auto total = static_cast<std::uint32_t>(file.size());
  std::memcpy(f.payload, &total, 4);
  std::memcpy(f.payload + 4, &chunks, 2);
  knd::crypto::sha256(file.data(), file.size(), f.payload + 6);
  k.a().on_ir_frame(f, k.now);
  for (std::uint16_t c = 0; c < chunks; ++c) {
    const std::size_t off = c * 64U;
    f = IrFrame{};
    f.type = knd::proto::IrFrameType::kDataChunk;
    f.seq = c;
    f.total = chunks;
    f.len = static_cast<std::uint8_t>(file.size() - off < 64U ? file.size() - off : 64U);
    std::memcpy(f.payload, file.data() + off, f.len);
    k.a().on_ir_frame(f, k.now);
  }
  k.advance(50);
  CHECK(k.view() == View::kRestoreCode);
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kRestoreWords);
}

void new_pin_twice(sim::KeyRig& k, const char* pin) {
  CHECK(k.view() == View::kRestorePin);
  k.presses(pin);
  k.presses(pin);
}

void app_restore_and_the_chip() {
  constexpr const char* kPin2 = "EEEEUUUUEU";
  sim::KeyRig src(28);
  const auto words = setup_key(src);
  add_entry(src, "6 DIGITS", "(NONE)", "MAIL");
  const auto file = backup_of(src);

  // The usual case: wiped by wrong PINs, the same vault comes back. The chip
  // knows these words, so there is no extra question.
  strike_out(src);
  receive_backup(src, file);
  type_words_on_key(src, words);
  new_pin_twice(src, kPin2);
  CHECK(src.shows("RESTORED") && !src.shows("CHIP ERROR"));
  CHECK(chip_owned_by(src, words));
  CHECK_EQ(src.binder.tries(), 10U);

  // Another vault onto a locked Key that has one: first "replace?", then the
  // old vault's words, then on with the Restore.
  sim::KeyRig k(29);
  const auto old_words = setup_key(k);
  k.press(Btn::kEnterLong);
  receive_backup(k, file);
  type_words_on_key(k, words);
  CHECK(k.view() == View::kRestoreReplace && k.shows("REPLACE?"));
  CHECK(chip_owned_by(k, old_words));
  CHECK(k.pick("YES"));
  CHECK(k.shows("OLD VAULT") && k.shows("24 WORDS"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kReleaseWords);
  type_words_on_key(k, old_words);
  new_pin_twice(k, kPin2);
  CHECK(k.shows("RESTORED"));
  k.press(Btn::kEnter);
  CHECK(k.shows("MAIL"));
  CHECK(chip_owned_by(k, words));

  // The same, given up at the old words: the old vault and its chip stay.
  sim::KeyRig g(30);
  const auto g_words = setup_key(g);
  g.press(Btn::kEnterLong);
  receive_backup(g, file);
  type_words_on_key(g, words);
  CHECK(g.pick("YES"));
  g.press(Btn::kEnter);
  g.press(Btn::kBack);
  CHECK(g.view() == View::kLocked);
  CHECK(chip_owned_by(g, g_words));
  unlock(g);
  CHECK(g.session.unlocked());
  CHECK_EQ(g.binder.tries(), 10U);

  // With the old vault open its own key frees the chip.
  g.press(Btn::kEnterLong);
  g.a().on_dock(false, g.now);
  unlock(g);
  receive_backup(g, file);
  type_words_on_key(g, words);
  CHECK(g.pick("YES"));
  new_pin_twice(g, kPin2);
  CHECK(g.shows("RESTORED"));
  CHECK(chip_owned_by(g, words));
}

void app_restore_with_a_failing_chip() {
  constexpr const char* kPin2 = "EEEEUUUUEU";
  sim::KeyRig src(31);
  const auto words = setup_key(src);
  const auto file = backup_of(src);
  sim::KeyRig k(32);  // blank
  receive_backup(k, file);
  k.binder.no_answer = true;
  type_words_on_key(k, words);
  CHECK(k.shows("CHIP ERROR"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kRestoreReplace);  // try again, or give up
  CHECK(k.shows("RESTORE?"));                 // nothing to replace here
  k.binder.no_answer = false;
  CHECK(k.pick("YES"));
  CHECK(k.view() == View::kRestorePin);
  // The chip fails while the new PIN is saved: no dead end, no half vault.
  k.presses(kPin2);
  k.binder.fail = true;
  k.presses(kPin2);
  CHECK(k.shows("CHIP ERROR"));
  CHECK(!k.store.provisioned() && !k.session.unlocked());
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kRestoreReplace);
  k.binder.fail = false;
  k.binder.set_up = false;
  CHECK(k.pick("YES"));
  CHECK(k.shows("NOT SET UP"));
  k.press(Btn::kEnter);
  k.binder.set_up = true;
  CHECK(k.pick("YES"));
  // The chip goes silent right after the commit: restored, with a warning.
  k.presses(kPin2);
  k.binder.fault = SimBinder::Fault::kSilent;
  // Twice check_setup, refill refused, refill (2), with bind in between; then
  // the refill for this vault.
  k.binder.steps_until_fault = 9;
  k.presses(kPin2);
  CHECK(k.shows("RESTORED") && k.shows("CHIP ERROR"));
  k.binder.no_answer = false;
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kHome);
  CHECK(k.binder.owned_by(nullptr));
  k.press(Btn::kEnterLong);
  k.presses(kPin2);
  CHECK(k.session.unlocked());
  CHECK(chip_owned_by(k, words));  // healed by the next unlock

  // Given up on a blank Key: back to the setup menu.
  sim::KeyRig b(33);
  receive_backup(b, file);
  b.binder.no_answer = true;
  type_words_on_key(b, words);
  b.press(Btn::kEnter);
  CHECK(b.pick("NO"));
  CHECK(b.view() == View::kSetupMenu);
}

void screens_sample() {
  // A few extra screens for the PNG gallery.
  sim::KeyRig k(7);
  k.rtc.valid = false;
  (void)setup_key(k);
  CHECK_EQ(k.config.data().last_checkin_utc, 0U);  // no clock: nothing recorded
  add_entry(k, "6 DIGITS", "(NONE)", "CODE");
  k.press(Btn::kEnterLong);
  unlock(k);
  CHECK(k.view() == View::kHome);  // no dead-man switch (security D6)
  k.rtc.valid = true;
  k.press(Btn::kEnterLong);
  ui::Screen s;
  s.set_title("GITHUB");
  s.big = true;
  s.add("492");
  s.add("013");
  s.add("");
  s.add("ENT: TYPE");
  s.progress = 60;
  const char* dir = std::getenv("KND_SCREENS");
  if (dir != nullptr && *dir != '\0') {
    CHECK(sim::save_screen_png(s, (std::string(dir) + "/99_totp.png").c_str()));
  }
}

}  // namespace

// Writing down 24 words can take longer than a session may last. The session
// starts when the setup is done.
void app_slow_setup_does_not_lock() {
  sim::KeyRig k(24);
  k.advance(App::kSessionCapMs + 60000U, 1000);
  k.press(Btn::kUp);
  (void)setup_key(k);  // checks that the session is still open after READY
}

int main() {
  buttons();
  pin_entry();
  generator();
  renderer();
  app_setup_and_entries();
  app_usage_weekly();
  app_wrong_pins_wipe();
  app_session_cap();
  app_slow_setup_does_not_lock();
  app_sleep_without_clock_locks();
  app_sleep_with_a_stopped_clock_locks();
  app_short_sleeps_are_not_a_stopped_clock();
  app_stopped_clock_without_a_boot_reading();
  app_long_sleep_locks();
  app_sleep_without_clock_before_setup();
  app_change_pin_and_settings();
  app_no_dead_man();
  app_words_from_lock_menu();
  app_chip_limit_on_the_lock_screen();
  app_chip_limit_in_enter_pin();
  app_silent_chip_costs_nothing();
  app_warns_when_the_chip_is_not_refilled();
  app_docked_unlock_with_a_chip_note();
  app_new_vault_needs_a_free_chip();
  app_wipe_all_frees_the_chip();
  app_setup_fails_on_the_chip();
  app_restore_and_the_chip();
  app_restore_with_a_failing_chip();
  screens_sample();
  return check::finish("test_app");
}
