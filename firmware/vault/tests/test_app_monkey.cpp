// Random ("monkey") test of the whole Key app: presses buttons, lets time
// pass, docks, locks, sleeps, drains the battery and cuts the power, and after
// every single event checks the Key against a model of what must be stored.
//
// The model knows what the screen promised (the name typed, the password shown,
// the entry opened, the answer chosen) and accepts a change in the vault only
// if that promise explains all of it. Everything is seeded and reproducible:
//   vault_test_app_monkey                     fixed seeds (ctest, about 5 s)
//   vault_test_app_monkey <first> <count> [events]   more seeds
//   KND_MONKEY_TRACE=1 ... <seed> 1           prints every event
#include <algorithm>
#include <cctype>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/vault/comms_link.hpp"
#include "knd/vault/entry.hpp"
#include "knd/vault/totp.hpp"
#include "sim_app.hpp"

using namespace knd::vault;
using knd::ui::Btn;
using knd::ui::kCols;
using knd::ui::kLines;
using View = App::View;

namespace {

// Read-only access to a few private members of App (explicit instantiation may
// name private members), so that the product header needs no test hook.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wnon-template-friend"
#endif
template <class Tag, auto Member>
struct Open {
  friend const auto& peek(Tag, const App& a) { return a.*Member; }
};
struct CurSlot { friend const auto& peek(CurSlot, const App&); };
struct Cur { friend const auto& peek(Cur, const App&); };
struct Draft { friend const auto& peek(Draft, const App&); };
struct Text { friend const auto& peek(Text, const App&); };
struct JobTag { friend const auto& peek(JobTag, const App&); };
struct TypingTag { friend const auto& peek(TypingTag, const App&); };
template struct Open<CurSlot, &App::cur_slot_>;
template struct Open<Cur, &App::cur_>;
template struct Open<Draft, &App::draft_>;
template struct Open<Text, &App::text_>;
template struct Open<JobTag, &App::job_>;
template struct Open<TypingTag, &App::typing_>;
template <class Tag, bool (App::*Member)() const noexcept>
struct OpenFn {
  friend bool ask(Tag, const App& a) { return (a.*Member)(); }
};
struct Started { friend bool ask(Started, const App&); };
template struct OpenFn<Started, &App::text_started>;

const char* view_name(View v) {
  static const char* const kNames[] = {
      "SetupMenu", "SetupPin", "SetupPinConfirm", "SetupWords", "SetupQuiz", "Locked", "LockMenu", "OverrideWords",
      "Home", "Browse", "Entry", "Totp", "NewRecipe", "NewUser", "NewLabel", "NewPreview", "Settings", "NewPin",
      "NewPinConfirm", "BlePair", "Dock", "Checkin", "Backup", "Pair", "RestoreRx", "RestoreCode", "RestoreWords",
      "RestoreReplace", "RestorePin", "RestorePinConfirm", "Confirm", "Message", "Reauth", "ReleaseWords", "NewChip",
      "Text", "Check", "KeepOld", "OwnEntry", "Edit", "Users", "UserCard", "UsedBy"};
  const auto i = static_cast<std::size_t>(v);
  return i < sizeof(kNames) / sizeof(kNames[0]) ? kNames[i] : "?";
}

struct Rng {
  std::uint64_t s;
  explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ULL + 0x1234567ULL) {
    for (int i = 0; i < 8; ++i) (void)next();
  }
  std::uint64_t next() {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s * 0x2545F4914F6CDD1DULL;
  }
  std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>((next() >> 32) % n); }
  bool chance(double p) { return static_cast<double>(next() >> 11) / 9007199254740992.0 < p; }
};

std::string str(const char* p, std::size_t cap) { return std::string(p, strnlen(p, cap)); }
std::string trim(std::string s) {
  while (!s.empty() && s.front() == ' ') s.erase(s.begin());
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s;
}
bool same(const EntryPlaintext& a, const EntryPlaintext& b) { return std::memcmp(&a, &b, sizeof(a)) == 0; }
bool same_but_count(EntryPlaintext a, EntryPlaintext b) {
  a.usage_count = b.usage_count = 0;
  return same(a, b);
}
std::string show(const EntryPlaintext& e) {
  char b[200];
  std::uint8_t id = 0xEE;
  const auto uk = user_kind(e, id);
  std::snprintf(b, sizeof(b), "[flags %02x n %u label '%.16s' user %d/%u pw '%.28s' seed %02x%02x%02x..]", e.entry_flags,
                e.usage_count, e.label, static_cast<int>(uk), id, e.password, e.totp_seed[0], e.totp_seed[1],
                e.totp_seed[2]);
  return b;
}

// A stored record must be exactly one of the three kinds of entry.hpp.
const char* bad_entry(const EntryPlaintext& e) {
  if ((e.entry_flags & kFlagOccupied) == 0U) return "not marked occupied";
  if ((e.entry_flags & ~kKnownFlags) != 0U) return "unknown flags";
  if (is_user_card(e)) {
    std::uint8_t id = 0;
    char t[kMaxUserChars + 1U];
    if (!user_card(e, id, t)) return "invalid user card";
    if ((e.entry_flags & ~(kFlagOccupied | kFlagUserCard)) != 0U) return "user card with account flags";
    return nullptr;
  }
  if (e.label[15] != '\0' || e.label[0] == '\0') return "label empty or not terminated";
  const std::size_t n = strnlen(e.label, 16);
  if (e.label[0] == ' ' || e.label[n - 1U] == ' ') return "label not trimmed";
  for (std::size_t i = n; i < 16U; ++i) if (e.label[i] != '\0') return "label not zero-padded";
  const bool totp = (e.entry_flags & kFlagHasTotp) != 0U, wide = (e.entry_flags & kFlagLongTotp) != 0U;
  if (wide && !totp) return "long key without a key";
  if (!wide) {
    const std::size_t p = strnlen(e.password, 28);
    for (std::size_t i = 0; i < 28U; ++i) {
      if (i < p ? (e.password[i] < ' ' || e.password[i] > '~') : e.password[i] != '\0') return "password bytes";
    }
    bool any = false;
    for (auto b : e.totp_seed) any = any || b != 0U;
    if (any && !totp) return "2FA key bytes without the flag";
  }
  if (!has_password(e) && !totp) return "neither password nor 2FA key";
  std::uint8_t id = 0;
  const UserKind u = user_kind(e, id);
  if ((u != UserKind::kNone) != ((e.entry_flags & kFlagTypeUsername) != 0U)) return "username and its flag differ";
  return nullptr;
}

enum class Flow { kNone, kNew, kEdit, kCards };
enum class Field { kNone, kName, kUser, kPass, kKey, kNoKey, kEnter };

// What was on the screen when a button was pressed.
struct Ctx {
  View view = View::kLocked;
  Btn b = Btn::kUp;
  std::string title, sel;
  std::vector<std::string> lines;
  std::uint16_t cur_slot = 0xFFFFU;
  std::string shown;   // the secret or username written out on the screen (kCheck, kNewPreview)
  std::string name;    // the name being typed
  bool open = false;   // the session was open
};

class Monkey {
 public:
  Monkey(std::uint64_t seed, int events) : seed_(seed), events_(events), r_(seed), k_(seed) {
    trace_on_ = std::getenv("KND_MONKEY_TRACE") != nullptr;
    // Every seed has its own habits: how often it steps back out of things,
    // how long its texts are, and how often writing to the flash fails.
    static constexpr double kBackOut[] = {0.02, 0.1, 0.3};
    static constexpr double kFlat[] = {0.02, 0.02, 0.08};
    back_out_ = kBackOut[r_.below(3)];
    flat_ = kFlat[r_.below(3)];
    short_text_ = r_.chance(0.6);
    k_.binder.power = &k_.flash;  // one battery: a cut hits both
    provision();
  }

  bool run() {
    for (int i = 0; i < events_ && ok_; ++i) step();
    if (ok_) go_home_check();
    if (ok_) {
      // Whatever happened: after a reboot everything is still there.
      k_.boot();
      unlock_now();
      full_check();
    }
    return ok_;
  }
  static std::map<std::string, long>& stats() { static std::map<std::string, long> s; return s; }

 private:
  // ------------------------------------------------------------ setup

  void provision() {
    chip_ok();
    k_.batt.mv = 1300;
    k_.trng.fail = false;
    // WIPE ALL frees the chip, or says KEEP WORDS: then the old ones do it.
    if (k_.session.chip_free_for(nullptr) == Status::kChipBound) {
      must(keep_words_, "WIPED said nothing, but the chip still belongs to the old vault");
      must(k_.session.release_chip(backup_) == Status::kOk, "the old words don't free the chip");
    }
    keep_words_ = false;
    (void)k_.trng.fill(backup_, sizeof(backup_));
    // A restart first: it takes back a flash fault that is armed and has not
    // hit yet. The setup needs none, not even after a wipe on a low battery,
    // which leaves no strike log: provision() writes a new one.
    k_.boot();
    pin_ = "UuDdEUDEUD";
    maybe_pins_.clear();
    const Status st = k_.session.provision(reinterpret_cast<const std::uint8_t*>(pin_.data()), 10, backup_, 1U);
    must(st == Status::kOk, "provision " + std::to_string(static_cast<int>(st)));
    k_.config.data().pin_len = 10;
    k_.config.data().output = static_cast<std::uint8_t>(r_.below(5));
    must(k_.config.save() == Status::kOk, "config save");
    model_.clear();
    seed_vault();
    // Some Keys run across the wrap of the 32-bit millisecond clock.
    if (r_.chance(0.3)) k_.now = 0U - r_.below(400000U);
    k_.clock.now = k_.now;
    ops_ = -1;
    k_.boot();
    unlock_now();
    full_check();
  }

  void put(const EntryPlaintext& e) {
    const int s = k_.store.find_free_slot();
    if (s < 0) return;
    must(k_.session.write_entry(static_cast<std::uint16_t>(s), e) == Status::kOk, "seed write");
    model_[static_cast<std::uint16_t>(s)] = e;
  }

  void seed_vault() {
    const std::uint32_t kind = r_.below(10);
    const std::uint32_t cards = kind == 0 ? 20U : r_.below(4);
    for (std::uint32_t i = 0; i < cards; ++i) {
      EntryPlaintext e{};
      const std::string t = random_text(1U + r_.below(47));
      if (make_user_card(e, static_cast<std::uint8_t>(i), t.c_str()) == Status::kOk) put(e);
    }
    std::uint32_t n = r_.below(6);
    if (kind == 1) n = 496U - cards - r_.below(4);  // a (nearly) full vault
    for (std::uint32_t i = 0; i < n; ++i) {
      EntryPlaintext e{};
      e.entry_flags = kFlagOccupied;
      std::snprintf(e.label, sizeof(e.label), "%c%uSEED", static_cast<char>('A' + r_.below(26)), static_cast<unsigned>(i));
      const std::uint32_t what = r_.below(10);
      if (what < 8U) (void)set_password(e, random_text(1U + r_.below(28)).c_str());
      if (what >= 5U) {
        std::uint8_t key[40];
        for (auto& b : key) b = static_cast<std::uint8_t>(1U + r_.below(255));
        (void)set_totp_key(e, key, what >= 8U ? 1U + r_.below(40) : 1U + r_.below(20));
      }
      if (cards > 0U && r_.chance(0.5)) set_user_card(e, static_cast<std::uint8_t>(r_.below(cards)));
      else if (r_.chance(0.3)) {
        const std::string u = random_text(1U + r_.below(20));
        std::memcpy(e.username, u.data(), u.size());
        e.entry_flags = static_cast<std::uint16_t>(e.entry_flags | kFlagTypeUsername);
      }
      if (r_.chance(0.3)) e.entry_flags = static_cast<std::uint16_t>(e.entry_flags | kFlagFavorite);
      if (has_password(e) && r_.chance(0.3)) e.entry_flags = static_cast<std::uint16_t>(e.entry_flags | kFlagAppendEnter);
      put(e);
    }
  }

  std::string random_text(std::size_t n) {
    std::string s;
    while (s.size() < n) s += static_cast<char>(' ' + r_.below(95));
    return s;
  }

  // ------------------------------------------------------------ one event

  void step() {
    if (r_.chance(0.004)) { cut_in_ = r_.below(90); }
    if (cut_in_ >= 0 && k_.flash.ops_until_cut < 0 && !k_.flash.dead) {
      k_.flash.ops_until_cut = cut_in_;
      cut_in_ = -1;
    }
    if (r_.chance(2.0 * flat_)) k_.batt.mv = static_cast<std::uint16_t>(r_.chance(0.6) ? 1300U : 1040U + r_.below(12));
    if (r_.chance(0.02)) k_.trng.fail = r_.chance(0.15);
    if (r_.chance(0.01)) {  // the PIN chip: a lost answer, silence, or a power cut
      const std::uint32_t t = r_.below(10);
      k_.binder.fault = t < 5U ? sim::SimBinder::Fault::kGlitch : t < 8U ? sim::SimBinder::Fault::kSilent : sim::SimBinder::Fault::kPowerCut;
      k_.binder.fault_after = r_.chance(0.5);
      k_.binder.steps_until_fault = r_.below(8);
      ++stats()["chip fault"];
      log("chip fault " + std::to_string(t));
    }
    if (r_.chance(0.02)) chip_ok();
    if (r_.chance(0.01)) k_.rtc.valid = !r_.chance(0.2);
    if (r_.chance(0.01)) { dock(!k_.a().docked()); return; }
    if (r_.chance(0.02)) {  // time passes
      const std::uint32_t pick = r_.below(20);
      pass(pick < 14U ? r_.below(8000U) : pick < 18U ? r_.below(40000U) : r_.below(700000U));
      return;
    }
    if (r_.chance(0.003)) { log("reboot"); reboot(); return; }
    if (!k_.a().display_on() && !k_.a().docked() && !k_.comms.powered() && r_.chance(0.7)) { sleep(); return; }
    if (r_.chance(0.004)) { go_home_check(); return; }
    if (r_.chance(0.1)) { button(random_button()); return; }
    if (r_.chance(0.02)) { raw_buttons(); return; }
    act();
  }

  void chip_ok() {
    k_.binder.no_answer = false;
    k_.binder.steps_until_fault = -1;
  }

  Btn random_button() {
    static constexpr Btn kAll[] = {Btn::kUp, Btn::kDown, Btn::kEnter, Btn::kUpLong, Btn::kDownLong, Btn::kEnterLong, Btn::kBack};
    return kAll[r_.below(7)];
  }

  // Finger positions at the pins, through the real decoder.
  void raw_buttons() {
    knd::ui::ButtonDecoder d;
    bool lv[3] = {};
    for (int i = 0; i < 12 && ok_; ++i) {
      if (i < 10) lv[r_.below(3)] ^= true; else lv[0] = lv[1] = lv[2] = false;
      const std::uint32_t hold = r_.chance(0.3) ? 700U : 10U + r_.below(150U);
      for (std::uint32_t t = 0; t < hold && ok_; t += 10U) {
        k_.now += 10U;
        Btn ev[2];
        const std::size_t n = d.update(lv[0], lv[1], lv[2], k_.now, ev);
        for (std::size_t j = 0; j < n && ok_; ++j) button(ev[j], 0);
      }
    }
  }

  // Something a user would do on this screen.
  void act() {
    const View v = k_.view();
    if (!k_.a().display_on()) { button(Btn::kUp); return; }
    switch (v) {
      case View::kSetupMenu:
        if (!k_.store.provisioned() && r_.chance(0.3)) { log("provision"); provision(); return; }
        button(random_button());
        return;
      case View::kLocked:
        if (r_.chance(0.03)) { button(Btn::kBack); return; }
        if (r_.chance(0.02)) { wrong_pin(); return; }
        unlock_now();
        return;
      case View::kReauth:
        if (r_.chance(0.1)) { button(Btn::kBack); return; }
        type_pin(pin_);
        return;
      case View::kNewPin: {
        if (r_.chance(0.3)) { button(Btn::kBack); return; }
        std::string p;
        for (int i = 0; i < 10; ++i) p += "UDEude"[r_.below(6)];
        type_pin(p);
        if (k_.view() != View::kNewPinConfirm) return;
        if (r_.chance(0.2)) { button(random_button()); return; }
        // "NOT SAVED" may leave the new PIN in force (the vault header was
        // written, the config after it was not), so both are tried later.
        maybe_pins_.push_back(p);
        type_pin(p);
        if (k_.scr().title == std::string("PIN SAVED")) { pin_ = p; maybe_pins_.clear(); }
        return;
      }
      case View::kNewLabel:
      case View::kText: typing(); return;
      case View::kConfirm:
        if (k_.scr().title == std::string("WIPE ALL?") && !r_.chance(0.05)) { button(Btn::kBack); return; }
        menu();
        return;
      case View::kOverrideWords:
      case View::kRestoreRx:
      case View::kCheckin:
      case View::kPair:
      case View::kBackup:
      case View::kBlePair:
        if (r_.chance(0.2)) pass(r_.below(6000U)); else button(r_.chance(0.6) ? Btn::kBack : random_button());
        return;
      default: menu(); return;
    }
  }

  void menu() {
    if (r_.chance(0.05 + back_out_)) { button(Btn::kBack); return; }
    if (r_.chance(0.01)) { button(Btn::kEnterLong); return; }
    const std::uint32_t moves = r_.below(r_.chance(0.2) ? 12U : 6U);
    const View v = k_.view();
    for (std::uint32_t i = 0; i < moves && ok_ && k_.view() == v; ++i) {
      button(r_.chance(0.1) ? (r_.chance(0.5) ? Btn::kDownLong : Btn::kUpLong) : (r_.chance(0.7) ? Btn::kDown : Btn::kUp));
    }
    if (ok_ && k_.view() == v) button(Btn::kEnter);
  }

  void typing() {
    const auto& t = peek(Text{}, k_.a());
    if (r_.chance(back_out_)) {  // clear it all, and step out
      for (std::uint32_t i = 0, n = 2U + static_cast<std::uint32_t>(t.length()) + r_.below(2);
           i < n && ok_ && (k_.view() == View::kText || k_.view() == View::kNewLabel); ++i) {
        button(Btn::kBack);
      }
      return;
    }
    const bool key = std::strncmp(k_.scr().title, "KEY", 3) == 0;  // over 32 characters it needs its own entry
    const std::uint32_t want = r_.chance(key ? 0.4 : short_text_ ? 0.0 : 0.3) ? 34U + r_.below(31)
                                                                              : 1U + r_.below(short_text_ ? 4U : 20U);
    const View v = k_.view();
    for (int i = 0; i < 300 && ok_ && k_.view() == v && t.length() < want && t.length() < t.max_len(); ++i) {
      static constexpr Btn kPick[] = {Btn::kUp, Btn::kEnter, Btn::kDown, Btn::kUpLong, Btn::kDownLong};
      button(r_.chance(0.02) ? Btn::kBack : r_.chance(0.03) ? kPick[3 + r_.below(2)] : kPick[r_.below(3)], 60U + r_.below(80));
      if (r_.chance(0.002)) return;
    }
    if (ok_ && k_.view() == v) button(Btn::kEnterLong);
  }

  // ------------------------------------------------------------ events with checks

  void button(Btn b, std::uint32_t gap = 0xFFFFFFFFU) {
    if (!ok_) return;
    k_.now += gap == 0xFFFFFFFFU ? 60U + r_.below(400U) : gap;
    sync_clock();
    Ctx t = context(Btn::kUp);  // a tick may lock, too
    remember_secrets();
    k_.app->tick(k_.now);
    after(t, false);
    if (!ok_) return;
    const Ctx c = context(b);
    log(std::string("press ") + "UDEudeB"[static_cast<int>(b)]);
    remember_secrets();
    const bool was_on = k_.a().display_on();
    k_.app->on_button(b, k_.now);
    input_at_ = k_.now;
    after(c, was_on);
  }

  void pass(std::uint32_t ms) {
    log("pass " + std::to_string(ms));
    const std::uint32_t step = ms / 12U + 50U;
    for (std::uint32_t t = 0; t < ms && ok_; t += step) {
      k_.now += step;
      sync_clock();
      const Ctx c = context(Btn::kUp);
      remember_secrets();
      k_.app->tick(k_.now);
      after(c, false);
    }
  }

  void sleep() {
    const std::uint32_t s = r_.chance(0.7) ? r_.below(100) : r_.below(200000U);
    const auto before = static_cast<std::uint32_t>(k_.rtc.utc);
    std::uint32_t t0 = before, t1 = before + s;
    if (r_.chance(0.1)) t0 = 0;
    if (r_.chance(0.1)) t1 = r_.chance(0.5) ? 0U : before - 5U;
    log("sleep " + std::to_string(s));
    const Ctx c = context(Btn::kUp);
    remember_secrets();
    const std::uint32_t asleep = k_.a().on_wake(t0, t1);
    if (t0 != 0U && t1 != 0U && t1 >= t0) {
      if (!k_.a().rtc_stalled()) must(asleep == std::min(s, 86400U) * 1000U, "on_wake time");
    } else {
      must(asleep == 0U && !k_.session.unlocked(), "unknown sleep must lock");
    }
    k_.now += asleep;
    k_.rtc.utc += s;
    clock_base_ = k_.now;
    k_.clock.now = k_.now;
    k_.app->tick(k_.now);
    after(c, false);
    if (ok_ && s >= 120U) must(!k_.session.unlocked(), "still unlocked after two minutes asleep");
    button(Btn::kUp);
  }

  void dock(bool on) {
    log(on ? "dock" : "undock");
    const Ctx c = context(Btn::kUp);
    remember_secrets();
    const View before = k_.view();
    const std::string text = peek(Text{}, k_.a()).text();
    const bool typing_now = before == View::kText || before == View::kNewLabel;
    k_.app->on_dock(on, k_.now);
    input_at_ = k_.now;
    after(c, false);
    if (ok_ && typing_now) {
      must(k_.view() == before && text == peek(Text{}, k_.a()).text(), "docking threw the text away");
    }
  }

  void reboot() {
    k_.comms.power_down();  // the rail is gone; the app object is destroyed by boot()
    k_.boot();
    k_.clock.now = k_.now;
    flow_ = Flow::kNone;
    settle(Ctx{}, false);
  }

  void sync_clock() {
    k_.rtc.utc += (k_.now - clock_base_) / 1000U;
    clock_base_ += (k_.now - clock_base_) / 1000U * 1000U;
    if (static_cast<std::int32_t>(k_.now - k_.clock.now) > 0) k_.clock.now = k_.now;
  }

  void type_pin(const std::string& p) {
    const View v = k_.view();
    for (char c : p) {
      if (!ok_ || k_.view() != v) return;
      button(sim::KeyRig::btn(c));
    }
  }

  void wrong_pin() {
    wait_for_pin();
    type_pin(pin_ == "UUUUUUUUUU" ? "DDDDDDDDDD" : "UUUUUUUUUU");
  }

  void wait_for_pin() {
    for (int i = 0; i < 80 && ok_ && k_.view() == View::kLocked && k_.shows("WAIT"); ++i) pass(60000U);
  }

  // From any screen of a locked Key to an open session.
  void unlock_now() {
    k_.batt.mv = 1300;
    chip_ok();
    for (int tries = 0; tries < 24 && ok_ && !k_.session.unlocked() && k_.store.provisioned(); ++tries) {
      if (!k_.a().display_on()) button(Btn::kUp);
      for (int i = 0; i < 40 && ok_ && k_.view() != View::kLocked; ++i) button(Btn::kBack);
      if (!must(k_.view() == View::kLocked, "no way back to the PIN screen")) return;
      button(Btn::kBack);  // clears what was typed, or opens the lock menu
      if (k_.view() == View::kLockMenu) button(Btn::kBack);
      wait_for_pin();
      if (!k_.a().display_on()) button(Btn::kUp);
      const std::size_t i = static_cast<std::size_t>(tries) % (maybe_pins_.size() + 1U);
      const std::string p = i == 0U ? pin_ : maybe_pins_[maybe_pins_.size() - i];
      type_pin(p);
      if (k_.session.unlocked()) { pin_ = p; maybe_pins_.clear(); }
    }
    if (ok_ && k_.store.provisioned()) must(k_.session.unlocked(), "the PIN no longer opens the Key");
  }

  // ------------------------------------------------------------ checks

  bool must(bool cond, const std::string& what) {
    ++check::checks();
    if (cond || !ok_) return cond;
    ok_ = false;
    ++check::failures();
    std::printf("  seed %llu: %s\n  view %s, last events:\n", static_cast<unsigned long long>(seed_), what.c_str(),
                view_name(k_.view()));
    if (!trace_on_) for (const auto& l : log_) std::printf("    %s\n", l.c_str());
    return false;
  }

  void log(const std::string& what) {
    const auto& s = k_.scr();
    std::string l = std::string(view_name(k_.view())) + (k_.a().display_on() ? "" : " (off)") + " '" + s.title + "'";
    if (s.cursor >= 0) l += std::string(" > '") + s.lines[s.cursor] + "'";
    if (k_.view() == View::kText || k_.view() == View::kNewLabel) l += std::string(" \"") + peek(Text{}, k_.a()).text() + "\"";
    l += "  " + what;
    if (trace_on_) std::printf("%s\n", l.c_str());
    log_.push_back(l);
    if (log_.size() > 120U) log_.pop_front();
  }

  Ctx context(Btn b) {
    Ctx c;
    c.view = k_.view();
    c.b = b;
    c.open = k_.session.unlocked();
    const auto& s = k_.scr();
    c.title = s.title;
    if (s.cursor >= 0) c.sel = s.lines[s.cursor];
    for (std::size_t i = 0; i < s.n_lines; ++i) c.lines.emplace_back(s.lines[i]);
    // In the last minute of a session the title is a countdown.
    static const char* const kChecks[] = {"NAME", "PASSWORD", "2FA KEY", "USERNAME"};
    if (c.view == View::kCheck) {
      const std::string want = kChecks[static_cast<std::size_t>(peek(TypingTag{}, k_.a()))];
      must(c.title == want || c.title.rfind("LOCK ", 0) == 0, "check screen title '" + c.title + "'");
      c.title = want;
    }
    // Until something is saved, holding Enter is a slow press and no lock.
    const bool typing_view = c.view == View::kText || c.view == View::kNewLabel;
    if (b == Btn::kEnterLong && !typing_view && c.view != View::kNewPreview && started()) c.b = Btn::kEnter;
    c.cur_slot = peek(CurSlot{}, k_.a());
    if (c.view == View::kNewLabel) c.name = trim(peek(Text{}, k_.a()).text());
    if (c.view == View::kCheck || c.view == View::kNewPreview) {
      // Only what the user can read: the lines before the menu.
      for (const auto& l : c.lines) {
        if (l.empty() || (l == "SAVE" && c.view == View::kCheck)) break;
        if (c.title == "2FA KEY" && (l == "WRONG LEN?" || l == "SHORT KEY" || l.rfind("NOW ", 0) == 0)) break;
        c.shown += l;
      }
      for (auto& ch : c.shown) if (ch == knd::ui::kGlyphSpace) ch = ' ';
      if (c.title == "2FA KEY") c.shown.erase(std::remove(c.shown.begin(), c.shown.end(), ' '), c.shown.end());
    }
    return c;
  }

  // Secrets and names in RAM now: none of them may survive a lock.
  void remember_secrets() {
    if (!k_.session.unlocked()) return;
    const auto& t = peek(Text{}, k_.a());
    const auto& d = peek(Draft{}, k_.a());
    const auto& c = peek(Cur{}, k_.a());
    last_secrets_.clear();
    const auto add = [&](std::string s) { if (s.size() >= 5U) last_secrets_.push_back(std::move(s)); };
    add(t.text());
    add(str(d.password, 28));
    add(str(c.password, 28));
    add(str(reinterpret_cast<const char*>(d.totp_seed), 20));
    add(str(reinterpret_cast<const char*>(c.totp_seed), 20));
    add(str(c.label, 16));
    add(str(d.label, 16));
    const auto& s = k_.scr();
    const View v = k_.view();
    if (v == View::kBrowse || v == View::kNewUser || v == View::kUsers || v == View::kUserCard || v == View::kNewPreview) {
      for (std::size_t i = 0; i < s.n_lines; ++i) {
        const std::string l = s.lines[i];
        if (l.size() == kCols && l != "SAVE THE") add(l);
      }
    }
  }

  // After every event. `acted`: the button reached the app (display was on).
  void after(const Ctx& c, bool acted) {
    if (!ok_) return;
    ++stats()[std::string("view ") + view_name(k_.view())];
    screen_check();
    comms_check(c, acted);
    lock_check();
    if (!ok_) return;
    if (k_.flash.dead) {
      const bool cut = r_.chance(0.6);
      ++stats()[cut ? "power cut" : "flash error"];
      log(cut ? "POWER CUT" : "FLASH ERROR");
      track(c, acted);
      const Ctx cc = c;
      if (cut) {
        k_.comms.power_down();
        k_.boot();
        k_.clock.now = k_.now;
        settle(cc, acted);
        flow_ = Flow::kNone;
        return;
      }
      k_.flash.reboot();  // one failed write, the Key keeps running
      k_.binder.dead = false;
    } else {
      track(c, acted);
    }
    settle(c, acted);
  }

  // Compares the vault with the model; when it is locked, at the next unlock.
  void settle(const Ctx& c, bool acted) {
    if (!ok_) return;
    if (!k_.store.provisioned()) {
      if (c.title == "WIPE ALL?" && c.sel == "YES") {
        keep_words_ = k_.shows("KEEP WORDS") || k_.view() != View::kMessage;  // the second: a power cut
      }
      if (!model_.empty()) {
        must(c.title == "WIPE ALL?" && c.sel == "YES", "the vault is gone");
        model_.clear();
        flow_ = Flow::kNone;
      }
      ram_check();
      return;
    }
    if (k_.flash.ops != ops_) {
      if (acted && c.open) { why_ = c; why_flow_ = flow_before_; why_set_ = true; }
      if (!k_.session.unlocked()) return ram_check();  // compared after the next unlock
      ops_ = k_.flash.ops;
      compare();
      why_set_ = false;
    } else if (k_.session.unlocked()) {
      why_set_ = false;
    }
    ram_check();
    state_check();
  }

  struct FlowState {
    Flow flow = Flow::kNone;
    Field field = Field::kNone;
    bool only_2fa = false;
    std::uint16_t slot = 0xFFFFU;     // entry being edited, or created by this flow
    std::string name, pass, key;      // as shown when it was accepted
    bool have_user = false;
    std::string user;                 // text chosen ("" = none)
    std::string card;                 // Flow::kCards: the text before the change
    bool copy_made = false;
  };

  // Follows what the user has chosen, from the screen alone.
  void track(const Ctx& c, bool acted) {
    flow_before_ = fs_;
    flow_before_.flow = flow_;
    if (!acted) { leave_flow_if_idle(); return; }
    const bool enter = c.b == Btn::kEnter;
    if (c.view == View::kHome && enter && c.sel == "+ NEW") { fs_ = FlowState{}; flow_ = Flow::kNew; }
    if (c.view == View::kEdit && enter) {
      fs_ = FlowState{};
      flow_ = Flow::kEdit;
      fs_.slot = c.cur_slot;
      fs_.field = c.sel == "NAME" ? Field::kName : c.sel == "USERNAME" ? Field::kUser : c.sel == "PASSWORD" ? Field::kPass
                : (c.sel == "CHANGE 2FA" || c.sel == "ADD 2FA") ? Field::kKey : c.sel == "DELETE 2FA" ? Field::kNoKey : Field::kEnter;
    }
    if (c.view == View::kUsers && enter) {
      fs_ = FlowState{};
      flow_ = Flow::kCards;
      if (c.sel != "+ ADD") {
        for (std::size_t i = 7; i < c.lines.size(); ++i) fs_.card += c.lines[i];
        for (auto& ch : fs_.card) if (ch == knd::ui::kGlyphSpace) ch = ' ';
      }
    }
    if (c.view == View::kNewRecipe && enter) fs_.only_2fa = c.sel == "2FA ONLY";
    if (c.view == View::kNewUser && enter && c.sel != "+ ADD") {
      fs_.have_user = true;
      fs_.user.clear();
      if (c.sel != "(NONE)" || c.lines.size() > 7U) {
        for (std::size_t i = 7; i < c.lines.size(); ++i) fs_.user += c.lines[i];
        for (auto& ch : fs_.user) if (ch == knd::ui::kGlyphSpace) ch = ' ';
      }
    }
    if (c.view == View::kNewLabel && c.b == Btn::kEnterLong && !c.name.empty()) fs_.name = c.name;
    if (c.view == View::kCheck && enter && c.sel == "SAVE") {
      if (c.title == "PASSWORD") fs_.pass = c.shown;
      if (c.title == "2FA KEY") fs_.key = c.shown;
      if (c.title == "NAME") fs_.name = trim(c.shown);
      if (c.title == "USERNAME") { fs_.user = c.shown; fs_.have_user = true; }
    }
    if (c.view == View::kNewPreview && enter && (c.sel == "SAVE" || c.sel == "TYPE IT")) fs_.pass = c.shown;
    // The writes of this very event are judged with what it chose.
    flow_before_ = fs_;
    flow_before_.flow = flow_;
    ++stats()[std::string("flow ") + std::to_string(static_cast<int>(flow_))];
    leave_flow_if_idle();
  }

  void leave_flow_if_idle() {
    switch (k_.view()) {
      case View::kHome: case View::kBrowse: case View::kLocked: case View::kDock: case View::kEntry:
      case View::kSettings: case View::kUsers: case View::kEdit: case View::kTotp: case View::kReauth:
        flow_ = Flow::kNone;
        break;
      default: break;
    }
  }

  static std::string card_of(const std::map<std::uint16_t, EntryPlaintext>& m, std::uint8_t id) {
    for (const auto& [s, e] : m) {
      std::uint8_t i = 0;
      char t[kMaxUserChars + 1U];
      if (is_user_card(e) && user_card(e, i, t) && i == id) return t;
    }
    return "";
  }

  void compare() {
    std::map<std::uint16_t, EntryPlaintext> now;
    std::vector<std::uint16_t> changed;
    for (std::uint16_t s = 0; s < 496U; ++s) {
      EntryPlaintext e{};
      const Status st = k_.session.read_entry(s, e);
      const auto was = model_.find(s);
      if (st == Status::kEmpty) {
        if (was != model_.end()) changed.push_back(s);
        continue;
      }
      if (!must(st == Status::kOk, "slot " + std::to_string(s) + " can't be read")) return;
      const char* bad = bad_entry(e);
      if (!must(bad == nullptr, "slot " + std::to_string(s) + ": " + (bad ? bad : "") + " " + show(e))) return;
      now[s] = e;
      if (was == model_.end() || !same(was->second, e)) changed.push_back(s);
    }
    // Usernames: unique ids, and every account points to a card that exists.
    std::set<std::uint8_t> ids;
    for (const auto& [s, e] : now) if (is_user_card(e)) must(ids.insert(e.username[1]).second, "two cards with one id");
    for (const auto& [s, e] : now) {
      std::uint8_t id = 0;
      if (user_kind(e, id) == UserKind::kCard) {
        must(ids.count(id) == 1U, "slot " + std::to_string(s) + " names card " + std::to_string(id) + ", which is not there");
      }
    }
    int accounts_new = 0;
    for (const std::uint16_t s : changed) {
      if (!ok_) return;
      const auto a = model_.find(s), b = now.find(s);
      const std::string what = "slot " + std::to_string(s) + (a != model_.end() ? " was " + show(a->second) : " was empty") +
                               (b != now.end() ? ", is " + show(b->second) : ", is empty");
      if (a != model_.end() && b != now.end() && same_but_count(a->second, b->second)) {
        must(b->second.usage_count >= a->second.usage_count, "usage count went down: " + what);
        continue;
      }
      std::string why = explain(s, a == model_.end() ? nullptr : &a->second, b == now.end() ? nullptr : &b->second, now);
      if (b != now.end() && a == model_.end() && !is_user_card(b->second)) ++accounts_new;
      must(why.empty(), "unexplained change (" + why + "): " + what);
    }
    must(accounts_new <= 1, "one press made two accounts");
    if (ok_ && why_set_) promises(changed, now);
    model_ = now;
  }

  // What the screen says now must be true as well.
  void promises(const std::vector<std::uint16_t>& changed, const std::map<std::uint16_t, EntryPlaintext>& now) {
    const Ctx& c = why_;
    const FlowState& f = why_flow_;
    if (f.flow == Flow::kEdit && c.view == View::kKeepOld && c.sel == "YES" && model_.count(f.slot) && now.count(f.slot) &&
        !same_but_count(model_[f.slot], now.at(f.slot))) {
      EntryPlaintext old = model_[f.slot];
      old.entry_flags = static_cast<std::uint16_t>(old.entry_flags & ~kFlagFavorite);
      bool kept = false;
      for (const auto& [s, e] : now) {
        EntryPlaintext o = old;
        std::memcpy(o.label, e.label, sizeof(o.label));
        kept = kept || (s != f.slot && same_but_count(o, e));
      }
      must(kept, "the old one should have been kept");
    }
    if (k_.view() != View::kMessage || f.flow == Flow::kNone || f.flow == Flow::kCards) return;
    const std::string title = k_.scr().title;
    if (title == "NOT SAVED") {
      for (const std::uint16_t s : changed) {
        const auto e = now.find(s);
        const bool extra = e != now.end() && model_.count(s) == 0U;
        must(extra && (is_user_card(e->second) || c.view == View::kKeepOld), "it says NOT SAVED, but slot " + std::to_string(s) + " changed");
      }
    } else if (title == "SAVED") {
      const auto e = now.find(peek(CurSlot{}, k_.a()));
      if (!must(e != now.end(), "it says SAVED, but nothing is stored")) return;
      if (f.flow == Flow::kNew || f.field == Field::kName) must(str(e->second.label, 16) == f.name, "SAVED, but another name");
      if (f.flow == Flow::kNew ? !f.only_2fa : f.field == Field::kPass) must(str(e->second.password, 28) == f.pass, "SAVED, but another password");
      if (f.flow == Flow::kNew ? f.only_2fa : f.field == Field::kKey) must((e->second.entry_flags & kFlagHasTotp) != 0U, "SAVED, but no 2FA key");
    }
  }

  // "" when the event that was pressed (why_) justifies this change.
  std::string explain(std::uint16_t s, const EntryPlaintext* was, const EntryPlaintext* is,
                      const std::map<std::uint16_t, EntryPlaintext>& now) {
    if (!why_set_) return "no button was pressed";
    const Ctx& c = why_;
    FlowState& f = why_flow_;
    ++stats()[std::string("write in ") + view_name(c.view)];
    const auto user_matches = [&](const EntryPlaintext& e, const std::string& want) {
      std::uint8_t id = 0;
      const UserKind u = user_kind(e, id);
      return want.empty() ? u == UserKind::kNone : (u == UserKind::kCard && card_of(now, id) == want);
    };
    const auto key_matches = [&](const EntryPlaintext& e, const std::string& want) {
      std::uint8_t k[48] = {};
      std::size_t n = 0;
      (void)base32_decode(want.c_str(), k, 40, n);
      const std::uint8_t* p = nullptr;
      std::size_t m = 0;
      return totp_key(e, p, m) && n > 0U && std::memcmp(p, k, m) == 0 && ((m == 48U) == (n > 20U));
    };

    if (is == nullptr) {  // deleted
      if (c.view != View::kConfirm || c.b != Btn::kEnter || c.sel != "YES" || c.title != "DELETE?") return "nobody confirmed a delete";
      if (is_user_card(*was)) return f.flow == Flow::kCards && card_text(*was) == f.card ? "" : "not the card on the screen";
      return s == c.cur_slot && f.flow == Flow::kNone ? "" : "not the entry on the screen";
    }
    if (is_user_card(*is)) {
      if (was != nullptr && !is_user_card(*was)) return "a card over an account";
      if (c.view != View::kCheck || c.title != "USERNAME" || c.sel != "SAVE" || c.b != Btn::kEnter) return "a username nobody saved";
      if (card_text(*is) != c.shown) return "the card is not the username shown";
      if (was != nullptr && (f.flow != Flow::kCards || card_text(*was) != f.card || was->username[1] != is->username[1])) return "another card was changed";
      return "";
    }
    if (was != nullptr && is_user_card(*was)) return "an account over a card";

    if (c.view == View::kEntry && c.b == Btn::kEnter && (c.sel == "FAVORITE" || c.sel == "UNFAV")) {
      if (was == nullptr || s != c.cur_slot) return "favourite on another entry";
      EntryPlaintext e = *was;
      e.entry_flags = static_cast<std::uint16_t>(e.entry_flags ^ kFlagFavorite);
      return same_but_count(e, *is) ? "" : "favourite changed more than the star";
    }

    if (f.flow == Flow::kNew) {
      if (was != nullptr && s != fs_.slot && s != f.slot) return "a new entry was written over another one";
      const bool key = !f.key.empty() && f.only_2fa;
      if (f.only_2fa) {
        if (has_password(*is)) return "2FA ONLY, but it has a password";
        if (!user_matches(*is, "")) return "2FA ONLY, but it has a username nobody sees";
        if (!key || !key_matches(*is, f.key)) return "not the 2FA key shown";
      } else {
        if (str(is->password, 28) != f.pass) return "not the password shown";
        if ((is->entry_flags & kFlagHasTotp) != 0U) return "a 2FA key nobody typed";
        if (!user_matches(*is, f.user)) return "not the username chosen";
      }
      if (str(is->label, 16) != f.name) return "not the name typed ('" + f.name + "')";
      fs_.slot = s;
      return "";
    }

    if (f.flow != Flow::kEdit) return "no flow that writes accounts";
    const auto src = model_.find(f.slot);
    if (src == model_.end()) return "the edited entry is not there";
    if (was == nullptr) {
      if (c.view == View::kOwnEntry && c.b == Btn::kEnter && c.sel == "MAKE IT") {
        if (str(is->label, 16) != name_shown(c, 3)) return "own entry: not the name shown";
        if (has_password(*is) || !user_matches(*is, "") || !key_matches(*is, f.key)) return "own entry: wrong contents";
        return "";
      }
      if (c.view == View::kKeepOld && c.b == Btn::kEnter && c.sel == "YES") {
        EntryPlaintext e = src->second;
        e.entry_flags = static_cast<std::uint16_t>(e.entry_flags & ~kFlagFavorite);
        std::memset(e.label, 0, sizeof(e.label));
        const std::string n = name_shown(c, 2);
        std::memcpy(e.label, n.data(), n.size());
        return same_but_count(e, *is) ? "" : "the old copy differs";
      }
      return "an extra account";
    }
    if (s != f.slot) return "not the entry being edited";
    EntryPlaintext e = *was;
    switch (f.field) {
      case Field::kName: {
        if (c.view != View::kCheck || c.sel != "SAVE" || c.b != Btn::kEnter) return "name saved without OK";
        std::memset(e.label, 0, sizeof(e.label));
        std::memcpy(e.label, f.name.data(), f.name.size());
        break;
      }
      case Field::kUser:
        if (!user_matches(*is, f.user)) return "not the username chosen";
        std::memcpy(e.username, is->username, sizeof(e.username));
        e.entry_flags = static_cast<std::uint16_t>((e.entry_flags & ~kFlagTypeUsername) | (is->entry_flags & kFlagTypeUsername));
        break;
      case Field::kPass:
        if (has_password(*was) && c.view != View::kKeepOld) return "the old password was not asked about";
        if (set_password(e, f.pass.c_str()) != Status::kOk) return "password shown can't be stored";
        break;
      case Field::kKey:
        if ((was->entry_flags & kFlagHasTotp) != 0U && c.view != View::kKeepOld) return "the old key was not asked about";
        if (!key_matches(*is, f.key)) return "not the key shown";
        std::memcpy(e.totp_seed, is->totp_seed, sizeof(e.totp_seed));
        if (!has_password(*was)) std::memcpy(e.password, is->password, sizeof(e.password));
        e.entry_flags = static_cast<std::uint16_t>((e.entry_flags & ~kFlagLongTotp) | kFlagHasTotp | (is->entry_flags & kFlagLongTotp));
        break;
      case Field::kNoKey:
        if (c.view != View::kConfirm || c.sel != "YES" || c.title != "DEL 2FA?") return "2FA key deleted without a yes";
        clear_totp_key(e);
        break;
      case Field::kEnter:
        if (c.view != View::kEdit) return "ENTER switched elsewhere";
        e.entry_flags = static_cast<std::uint16_t>(e.entry_flags ^ kFlagAppendEnter);
        break;
      case Field::kNone: return "no field chosen";
    }
    return same_but_count(e, *is) ? "" : "more than the chosen field changed";
  }

  static std::string card_text(const EntryPlaintext& e) {
    std::uint8_t id = 0;
    char t[kMaxUserChars + 1U];
    return user_card(e, id, t) ? t : "";
  }
  static std::string name_shown(const Ctx& c, std::size_t from) {
    std::string n;
    for (std::size_t i = from; i < c.lines.size() && !c.lines[i].empty(); ++i) n += c.lines[i];
    return n;
  }

  void state_check() {
    if (!ok_ || !k_.session.unlocked()) return;
    const View v = k_.view();
    std::size_t accounts = 0;
    for (const auto& [s, e] : model_) accounts += is_user_card(e) ? 0U : 1U;
    const auto& cur = peek(Cur{}, k_.a());
    if (v == View::kEntry || v == View::kEdit || v == View::kTotp) {
      const auto it = model_.find(peek(CurSlot{}, k_.a()));
      if (must(it != model_.end(), "the entry on the screen is not in the vault")) {
        must(same_but_count(it->second, cur), "the entry on the screen is " + show(cur) + ", stored is " + show(it->second));
      }
    }
    if (v == View::kHome || v == View::kBrowse || v == View::kDock || v == View::kSettings || v == View::kEntry ||
        v == View::kEdit || v == View::kUsers || v == View::kTotp) {
      const auto& d = peek(Draft{}, k_.a());
      const auto* p = reinterpret_cast<const std::uint8_t*>(&d);
      must(std::all_of(p, p + sizeof(d), [](std::uint8_t b) { return b == 0U; }), "a draft is left over");
      must(peek(Text{}, k_.a()).text()[0] == '\0', "typed text is left over");
      must(static_cast<int>(peek(JobTag{}, k_.a())) == 0, "a job is left over");
      must(k_.a().index_size() == accounts, "the index has " + std::to_string(k_.a().index_size()) + " of " +
                                                std::to_string(accounts) + " entries");
    }
  }

  void ram_check() {
    if (!ok_) return;
    if (k_.session.unlocked()) return;
    const auto* p = reinterpret_cast<const char*>(&k_.a());
    for (const auto& s : last_secrets_) {
      const bool found = std::search(p, p + sizeof(App), s.begin(), s.end()) != p + sizeof(App);
      if (!must(!found, "'" + s + "' is still in RAM after the lock")) return;
    }
    last_secrets_.clear();
  }

  void screen_check() {
    const auto& s = k_.scr();
    bool fine = s.n_lines <= kLines && s.cursor < static_cast<int>(s.n_lines) && s.cursor >= -1 && s.title[kCols] == '\0';
    for (std::size_t i = 0; i < kLines; ++i) {
      fine = fine && s.lines[i][kCols] == '\0';
      if (i >= s.n_lines) fine = fine && s.lines[i][0] == '\0';
      for (std::size_t j = 0; j < kCols && s.lines[i][j] != '\0'; ++j) {
        const auto u = static_cast<unsigned char>(s.lines[i][j]);
        fine = fine && u >= 0x20U && u <= 0x82U;
      }
    }
    must(fine, "a line outside the screen, or bytes that are not text");
    const View v = k_.view();
    const bool has_menu = v == View::kHome || v == View::kEntry || v == View::kNewRecipe || v == View::kNewUser ||
                          v == View::kCheck || v == View::kKeepOld || v == View::kOwnEntry || v == View::kEdit ||
                          v == View::kUsers || v == View::kUserCard || v == View::kNewPreview || v == View::kConfirm ||
                          v == View::kSettings || v == View::kDock || v == View::kLockMenu || v == View::kSetupMenu;
    must(s.mark_line < static_cast<int>(s.n_lines) && s.mark_col < kCols, "a mark outside the screen");
    if (has_menu) must(s.cursor >= 0, "a menu without a visible cursor");
    must(k_.gpio.invariant2_violations == 0 && k_.gpio.pb10_violations == 0 && k_.uart.bytes_without_af == 0, "pin invariant");
    must(k_.flash.prog_errors == 0, "programmed a double-word that was not erased");
    must(!wants_sleep_with_comms(), "Comms left on");
  }
  bool wants_sleep_with_comms() { return !k_.session.unlocked() && k_.comms.powered(); }

  // Every byte sent to the Comms chip belongs to a whole frame, and the keys
  // are exactly the text the user asked for.
  void comms_check(const Ctx& c, bool acted) {
    const auto& b = k_.uart.bytes;
    std::string text;
    int typed = 0;
    std::size_t i = 0;
    while (i < b.size()) {
      if (b[i] == 0U) { ++i; continue; }  // guard bytes before power-down
      if (!must(i + 6U <= b.size() && b[i] == 0xA5U && b[i + 1U] == 0x5AU, "stray bytes to Comms")) return;
      const std::size_t len = b[i + 3U];
      if (!must(i + 6U + len <= b.size(), "half a frame to Comms")) return;
      const std::uint16_t crc = knd::proto::crc16_ccitt(&b[i + 2U], len + 2U);
      must(b[i + 4U + len] == (crc & 0xFFU) && b[i + 5U + len] == (crc >> 8), "frame CRC");
      if (b[i + 2U] == 0x20U) {
        ++typed;
        must(len == 1U + 2U * b[i + 4U], "TYPE_HID length");
        for (std::size_t j = 0; j < b[i + 4U]; ++j) {
          char hit = '\0';
          for (int ch = 9; ch < 127; ++ch) {
            knd::proto::HidKeystroke h{};
            if (ascii_to_hid_us(static_cast<char>(ch), h) && h.modifier == b[i + 5U + 2U * j] && h.keycode == b[i + 6U + 2U * j]) hit = static_cast<char>(ch);
          }
          if (!must(hit != '\0', "a key code that is no character")) return;
          text += hit;
        }
      }
      i += len + 6U;
    }
    k_.uart.bytes.clear();
    k_.uart.times.clear();
    k_.ir.frames.clear();
    if (typed == 0 || !ok_) return;
    typed_now_ = true;
    ++stats()[std::string("typed in ") + view_name(c.view)];
    must(typed == 1, "more than one typing frame for one press");
    if (!must(acted && c.b == Btn::kEnter, "typed without Enter")) return;
    std::string want;
    if (c.view == View::kEntry || c.view == View::kTotp) {
      const auto it = model_.find(c.cur_slot);
      if (!must(it != model_.end(), "typed an entry that is not stored")) return;
      const EntryPlaintext& e = it->second;
      if (c.view == View::kTotp) {
        const std::uint8_t* key = nullptr;
        std::size_t n = 0;
        (void)totp_key(e, key, n);
        char code[7] = {};
        format_code(totp(key, n, k_.rtc.utc), 6, code);
        want = code;
      } else {
        if (c.sel == "USER+PASS") {
          std::uint8_t id = 0;
          char u[kMaxUserChars + 1U];
          want = (user_kind(e, id) == UserKind::kCard ? card_of(model_, id) : (inline_user(e, u) ? std::string(u) : "")) + "\t";
        } else {
          must(c.sel == "TYPE PASS", "typed from the wrong menu item");
        }
        want += str(e.password, 28);
        if ((e.entry_flags & kFlagAppendEnter) != 0U) want += '\n';
      }
    } else if (c.view == View::kNewPreview && c.sel == "TYPE IT") {
      want = c.shown;
    } else if (c.view == View::kConfirm && c.title == "TYPE AGAIN" && c.sel == "YES") {
      want = fs_.pass;
    } else {
      must(false, "typed from " + std::string(view_name(c.view)));
      return;
    }
    must(text == want, "typed '" + text + "' instead of '" + want + "'");
    if (c.view == View::kNewPreview || c.view == View::kConfirm) {
      // Security D1: what goes out must be in the vault already.
      bool stored = false;
      for (std::uint16_t s = 0; s < 496U && !stored; ++s) {
        EntryPlaintext e{};
        stored = k_.session.read_entry(s, e) == Status::kOk && str(e.password, 28) == want;
      }
      must(stored, "typed a new password that is not saved");
    }
  }

  // Something is typed (or generated) that a lock would lose. Asked of the app:
  // what counts is tested press by press in test_app_entry.cpp.
  bool started() { return ask(Started{}, k_.a()); }

  // The lock rules (D1, D11), kept here a second time from the outside: when
  // must the session be over by now?
  void lock_check() {
    const std::uint32_t now = k_.now;
    if (!ok_ || !k_.session.unlocked()) {
      session_ = false;
      return;
    }
    if (!session_) {
      session_ = true;
      opened_at_ = input_at_ = now;
      out_ = false;
      cap_ = Cap::kNo;
    }
    const View v = k_.view();
    const bool busy = v == View::kBackup || v == View::kRestoreRx || v == View::kPair || v == View::kCheckin;
    const bool text = started();
    if (typed_now_) { out_ = true; out_at_ = now; }
    if (text) out_at_ = now;
    typed_now_ = false;
    if (out_) must(now - out_at_ < App::kLockAfterTypeMs, "still open 30 s after typing something out");
    const std::uint32_t age = now - opened_at_;
    if (busy) {
      if (age >= App::kSessionCapMs) cap_ = Cap::kBusy;  // judged once the Dock is done
      return;
    }
    must(now - input_at_ < App::kAutoLockMs, "still open after 2 minutes without a press");
    must(age < App::kTypingCapMs || cap_ == Cap::kBusy, "still open after 20 minutes");
    if (age < App::kSessionCapMs || cap_ == Cap::kBusy) return;
    if (cap_ == Cap::kNo) {
      must(text, "still open after 10 minutes without a text on the screen");
      cap_ = Cap::kText;
    }
    if (cap_ == Cap::kText && !text) { cap_ = Cap::kClosed; closed_at_ = now; }
    if (cap_ == Cap::kClosed) must(now - closed_at_ < App::kLockAfterTypeMs, "the 10-minute cap was put off twice");
  }

  // From any screen, Back leads home (or to the lock or setup screens), and
  // holding Enter twice always ends the session unless a text needs more.
  void go_home_check() {
    if (!ok_) return;
    log("go home");
    const auto done = [&] {
      const View v = k_.view();
      return v == View::kHome || v == View::kLocked || v == View::kSetupMenu;
    };
    for (int i = 0; i < 110 && ok_ && !done(); ++i) {
      // Back only clears a PIN that is typed for the second time (or for a
      // Restore): typing on, a wrong one, is the way out there.
      const View v = k_.view();
      button(v == View::kRestorePin || v == View::kNewPinConfirm || v == View::kSetupPinConfirm ? Btn::kUpLong : Btn::kBack, 100);
    }
    must(done(), "110 x Back did not leave this screen");
  }

  void full_check() {
    ops_ = -1;
    why_set_ = false;
    settle(Ctx{}, false);
  }

  std::uint64_t seed_;
  int events_;
  Rng r_;
  sim::KeyRig k_;
  std::string pin_ = "UuDdEUDEUD";
  std::vector<std::string> maybe_pins_;
  std::uint8_t backup_[32] = {};
  bool keep_words_ = false;
  std::map<std::uint16_t, EntryPlaintext> model_;
  long ops_ = -1;
  long cut_in_ = -1;
  bool ok_ = true;
  bool trace_on_ = false;
  double back_out_ = 0.02, flat_ = 0.02;
  bool short_text_ = false;
  std::deque<std::string> log_;
  std::vector<std::string> last_secrets_;
  std::uint32_t clock_base_ = 1000;
  enum class Cap { kNo, kText, kClosed, kBusy };
  Cap cap_ = Cap::kNo;
  bool session_ = false, out_ = false, typed_now_ = false;
  std::uint32_t opened_at_ = 0, input_at_ = 0, out_at_ = 0, closed_at_ = 0;
  Flow flow_ = Flow::kNone;
  FlowState fs_, flow_before_, why_flow_;
  Ctx why_;
  bool why_set_ = false;
};

}  // namespace

int main(int argc, char** argv) {
  // Seeds 199, 639 and 992 fail when what is left of an abandoned new entry
  // can go into the next one (a bug this test found); the others cover every
  // screen. A change in the menus moves them: look for new ones then.
  std::vector<std::uint64_t> seeds = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 199, 639, 992};
  if (argc > 2) {
    seeds.clear();
    for (unsigned long long i = 0; i < std::strtoull(argv[2], nullptr, 10); ++i) {
      seeds.push_back(std::strtoull(argv[1], nullptr, 10) + i);
    }
  }
  const int events = argc > 3 ? std::atoi(argv[3]) : 1500;
  int bad = 0;
  for (const std::uint64_t s : seeds) {
    Monkey m(s, events);
    if (!m.run() && ++bad >= 5) break;
  }
  if (std::getenv("KND_MONKEY_STATS") != nullptr) {
    for (const auto& [n, v] : Monkey::stats()) std::printf("  %-24s %ld\n", n.c_str(), v);
  }
  return check::finish("test_app_monkey");
}
