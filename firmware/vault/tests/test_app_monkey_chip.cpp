// Random ("monkey") test of the Key with a PIN chip that misbehaves, seen from
// the side of an honest owner: setups, wipes, new PINs, the 24 words, and
// Restores of the same and of other vaults, while the chip goes silent, loses
// answers, is swapped for another one or lent to another vault, and the power fails at any step of the
// chip or the flash.
//
// The owner knows his PIN, keeps the paper with the 24 words of a vault for as
// long as the screens tell him to, and has the Dock's backups. The test fails
// when he can't get into his vault, when a vault is gone that nobody gave up,
// when no paper he had to keep makes a new vault possible, when a screen says
// something that isn't so, or when the Key does not go to sleep.
//   vault_test_app_monkey_chip                      fixed seeds (ctest)
//   vault_test_app_monkey_chip <first> <count> [events]
//   KND_MONKEY_TRACE=1 ... <seed> 1                 prints every event
//   KND_MONKEY_STATS=1                              views and events reached
// Even seeds use sim::SimBinder, odd ones the byte-level SimAtecc608 under the
// real AteccLimit.
#include <algorithm>
#include <cctype>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/vault/backup_image.hpp"
#include "knd/vault/bip39.hpp"
#include "pin_stack.hpp"
#include "sim_app.hpp"

using namespace knd::vault;
using knd::ui::Btn;
using View = App::View;
using pin_stack::Key32;
namespace bip39 = knd::bip39;

namespace {

template <class Tag, auto Member>
struct Open {
  friend const auto& peek(Tag, const App& a) { return a.*Member; }
};
struct PinTag { friend const auto& peek(PinTag, const App&); };
struct WordsTag { friend const auto& peek(WordsTag, const App&); };
struct QuizTag { friend const auto& peek(QuizTag, const App&); };
struct SetupTag { friend const auto& peek(SetupTag, const App&); };
struct RxTag { friend const auto& peek(RxTag, const App&); };
template struct Open<PinTag, &App::pin_>;
template struct Open<WordsTag, &App::words_>;
template struct Open<QuizTag, &App::quiz_i_>;
template struct Open<SetupTag, &App::setup_words_>;
template struct Open<RxTag, &App::rx_on_>;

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
  explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ULL + 0x7654321ULL) {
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

// Lets one session run on either chip.
struct AnyBinder final : knd::hal::IHardwareBinder {
  using S = knd::hal::SeStatus;
  knd::hal::IHardwareBinder* to = nullptr;
  bool bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept override { return to->bind(in, out); }
  bool tries_left(std::uint32_t& n) noexcept override { return to->tries_left(n); }
  S settle() noexcept override { return to->settle(); }
  S check_setup() noexcept override { return to->check_setup(); }
  bool serial_number(std::uint8_t sn[9]) noexcept override { return to->serial_number(sn); }
  S refill(const std::uint8_t* r) noexcept override { return to->refill(r); }
  S adopt(const std::uint8_t r[32]) noexcept override { return to->adopt(r); }
  S release(const std::uint8_t r[32]) noexcept override { return to->release(r); }
};

struct Rig {
  sim::SimFlash flash;
  sim::SimTrng trng;
  sim::SimBattery batt;
  sim::SimBinder coarse;
  sim::SimAtecc608 chip;
  sim::SimAteccBus wire{chip};
  pin_stack::KeyBus bus{chip, wire, flash};
  knd::drv::Atecc608 se{bus};
  AteccLimit limit{se};
  AnyBinder binder;
  bool real;
  sim::SimRtc rtc;
  sim::SimIr ir;
  sim::SimGpio gpio;
  sim::SimClock clock;
  sim::SimUart uart{clock, gpio};
  VaultStore store{flash, batt, trng};
  StrikeLog strikes{flash, batt};
  VaultSession session{store, strikes, trng, binder};
  DeviceConfig config{flash, batt};
  CommsLink comms{gpio, uart, clock,
                  {knd::board::kVaultTx, knd::board::kCommsEn, knd::board::kUsbEn, knd::board::kAfUsart1}};
  std::optional<App> app;
  std::uint32_t now = 1000;
  bool docked = false;  // where the Key is, whatever the app knows

  Rig(std::uint64_t seed, bool real_chip) : chip(static_cast<std::uint32_t>(seed)), real(real_chip) {
    trng.state ^= seed * 0x1234567ULL;
    coarse.power = &flash;
    sim::sim_provision(chip, pin_stack::chip_secret().data());
    binder.to = real ? static_cast<knd::hal::IHardwareBinder*>(&limit) : &coarse;
    knd::board::apply_safe_pin_state(gpio);
    gpio.armed = true;
  }
  void boot() {
    app.reset();
    comms.power_down();
    const bool stm_only = bus.halted;  // the STM32 went down, the chip did not
    flash.reboot();
    coarse.reboot();
    if (stm_only) bus.restart(2000U);
    else wire.revive();
    session.lock();
    const Status booted = session.begin();
    config.load();
    app.emplace(AppDeps{session, store, config, flash, trng, rtc, ir, comms});
    app->begin(now, booted);
    if (docked) app->on_dock(true, now);
  }
  bool dead() const { return flash.dead || coarse.dead || wire.dead || bus.halted; }

  bool owned_by(const Key32* words) const {
    if (!real) {
      if (words == nullptr) return coarse.owned_by(nullptr);
      const Key32 r = pin_stack::owner_root(*words);
      return coarse.owned_by(r.data());
    }
    const pin_stack::Bytes sn = pin_stack::serial_of(chip);
    return pin_stack::slot_is(chip, 4, words == nullptr ? pin_stack::factory_key(sn) : pin_stack::owner_key(*words, sn));
  }
  // One of the two key slots is enough to say whose chip it is (a hand-over was cut).
  bool half_owned_by(const Key32& words) const {
    if (!real) return owned_by(&words);
    const Key32 k = pin_stack::owner_key(words, pin_stack::serial_of(chip));
    return pin_stack::slot_is(chip, 4, k) || pin_stack::slot_is(chip, 5, k);
  }
  std::uint32_t tries() const {
    if (!real) return coarse.tries();
    const std::uint32_t m = pin_stack::le32_at(chip.nvm.data[3]), c = chip.nvm.counter[0];
    if (m != pin_stack::le32_at(chip.nvm.data[3] + 4) || m % 32U != 0U || m <= c) return 0U;
    return m - c;
  }
  bool set_up() const { return real || coarse.set_up; }
  // PINs sent to the chip so far.
  int binds() const { return real ? bus.hmac_starts : coarse.calls; }
  // Another chip on the board, with a secret of its own.
  void swap_chip(std::uint32_t n) {
    if (real) {
      chip = sim::SimAtecc608(5000U + n);
      sim::sim_provision(chip, pin_stack::pattern(static_cast<std::uint8_t>(n), 3).data());
      return;
    }
    coarse = sim::SimBinder{};
    coarse.power = &flash;
    coarse.serial[5] = static_cast<std::uint8_t>(0x80U + n);
    coarse.secret[1] = static_cast<std::uint8_t>(n);
  }
  // Does the header have a good link for the chip that is on the board now?
  bool linked(const Key32& words) const {
    const auto h = pin_stack::headers_in(flash.mem);
    Key32 mvk;
    if (h.empty() || !h[0].opens_with_words(words, mvk)) return false;
    const pin_stack::Bytes sn =
        real ? pin_stack::serial_of(chip) : pin_stack::Bytes(coarse.serial.begin(), coarse.serial.end());
    return pin_stack::root_in_link(h[0], mvk, sn).has_value();
  }
};

struct Entries { std::map<std::uint16_t, std::string> e; };
bool operator==(const Entries& a, const Entries& b) { return a.e == b.e; }

struct World {  // what may be on the Key
  int vault = -1;  // -1: none
  Entries content;
  std::string pin;
};

struct Paper {
  Key32 key{};
  std::vector<std::string> words;
  pin_stack::Bytes salt;  // of the vault, once seen
};

struct File {  // on the Dock
  int vault = -1;
  Entries content;
  pin_stack::Bytes bytes;
};

std::vector<std::string> words_of(const Key32& key) {
  std::uint16_t idx[24];
  bip39::key_to_words(key.data(), idx);
  std::vector<std::string> w;
  for (const auto i : idx) {
    char t[bip39::kMaxWordLen + 1U];
    bip39::word(i, t);
    w.emplace_back(t);
  }
  return w;
}

class Owner {
 public:
  Owner(std::uint64_t seed, int events)
      : seed_(seed), events_(events), r_(seed), k_(seed, (seed & 1U) != 0U) {
    trace_ = std::getenv("KND_MONKEY_TRACE") != nullptr;
    static constexpr double kFaults[] = {0.01, 0.04, 0.12};
    faults_ = kFaults[r_.below(3)];
    careless_ = r_.chance(0.5) ? 0.02 : 0.1;
    start();
  }

  bool run() {
    for (int i = 0; i < events_ && ok_; ++i) {
      step();
      if (ok_ && i % 400 == 399) recover();
    }
    if (ok_) recover();
    return ok_;
  }
  static std::map<std::string, long>& stats() { static std::map<std::string, long> s; return s; }

 private:
  // ------------------------------------------------------------ the start

  // Two vaults of other Keys with a backup each, shared by all seeds.
  static const std::vector<std::pair<Paper, File>>& others() {
    static const std::vector<std::pair<Paper, File>> v = [] {
      std::vector<std::pair<Paper, File>> out;
      for (int n = 0; n < 2; ++n) {
        Rig k(static_cast<std::uint64_t>(900 + 2 * n), false);
        k.boot();
        Paper p;
        for (std::size_t i = 0; i < 32U; ++i) p.key[i] = static_cast<std::uint8_t>(0x31 * (n + 1) + 7 * static_cast<int>(i));
        p.words = words_of(p.key);
        const std::uint8_t pin[10] = {'U', 'D', 'U', 'D', 'U', 'D', 'U', 'D', 'U', 'D'};
        CHECK(k.session.provision(pin, 10, p.key.data(), 1U) == Status::kOk);
        File f;
        for (std::uint16_t s = 0; s < 3U; ++s) {
          const std::string label = "OTHER" + std::to_string(n) + std::to_string(s);
          const EntryPlaintext e = pin_stack::entry(label.c_str(), "pw");
          CHECK(k.session.write_entry(static_cast<std::uint16_t>(s * 17U), e) == Status::kOk);
          f.content.e[static_cast<std::uint16_t>(s * 17U)] = label;
        }
        const auto& salt = k.store.header().keys.salt;
        p.salt.assign(salt, salt + 16);
        f.bytes = image(k);
        f.vault = n;
        out.emplace_back(p, f);
      }
      return out;
    }();
    return v;
  }
  static pin_stack::Bytes image(Rig& k) {
    VaultImage img(k.store, k.flash);
    if (img.prepare(k.session) != Status::kOk) return {};
    pin_stack::Bytes b(kImageBytes);
    img.read(0, b.data(), b.size());
    return b;
  }

  void start() {
    for (const auto& [p, f] : others()) {
      papers_.push_back(p);
      files_.push_back(f);
      kept_.insert(f.vault);
    }
    may_ = {World{}};
    const std::uint32_t kind = r_.below(20);
    if (kind < 2U) {  // the chip still belongs to a vault that is gone
      const Key32 root = pin_stack::owner_root(papers_[0].key);
      CHECK(k_.binder.adopt(root.data()) == knd::hal::SeStatus::kOk);
      note("chip of an older vault");
    } else if (kind < 5U) {  // a vault from before the try limit: no cm_link, a free chip
      Paper p;
      for (auto& b : p.key) b = static_cast<std::uint8_t>(r_.below(256));
      p.words = words_of(p.key);
      k_.boot();
      const std::string pin = new_pin();
      CHECK(k_.session.provision(reinterpret_cast<const std::uint8_t*>(pin.data()), 10, p.key.data(), 1U) == Status::kOk);
      KeyBlock kb = k_.store.header().keys;
      std::memset(kb.cm_link, 0, sizeof(kb.cm_link));
      CHECK(k_.store.update_keys(kb) == Status::kOk);
      const Key32 root = pin_stack::owner_root(p.key);
      CHECK(k_.binder.release(root.data()) == knd::hal::SeStatus::kOk);
      p.salt.assign(kb.salt, kb.salt + 16);
      papers_.push_back(p);
      const int id = static_cast<int>(papers_.size()) - 1;
      kept_.insert(id);
      may_ = {World{id, {}, pin}};
      note("vault without cm_link");
    } else if (kind == 5U && !k_.real) {  // near the end of the counter
      k_.coarse.match = sim::SimBinder::kMatchMax - 32U * r_.below(30);
      k_.coarse.count = k_.coarse.match - 10U;
      note("old chip");
    }
    k_.docked = r_.chance(0.5);
    k_.boot();
    calm_ = true;
  }

  // ------------------------------------------------------------ one event

  void step() {
    if (r_.chance(faults_)) arm();
    if (armed_ && r_.chance(0.06)) heal();
    if (r_.chance(0.003)) { swap_chip(); return; }
    if (r_.chance(0.002)) { lend_chip(); return; }
    if (r_.chance(0.01)) k_.batt.mv = 1040U;
    if (k_.batt.mv < 1050U && r_.chance(0.2)) k_.batt.mv = 1300U;
    if (r_.chance(0.015)) { dock(!k_.docked); return; }
    if (r_.chance(0.01)) { pass(r_.below(40000U)); return; }
    if (r_.chance(0.003)) { idle(); return; }
    if (r_.chance(0.005)) { log("reboot"); power_cut(); return; }
    if (!k_.app->display_on() && !k_.docked && !k_.comms.powered() && r_.chance(0.3)) { sleep(); return; }
    if (r_.chance(0.02)) { press(random_button()); return; }
    act(false);
  }

  Btn random_button() {
    static constexpr Btn kAll[] = {Btn::kUp, Btn::kDown, Btn::kEnter, Btn::kUpLong, Btn::kDownLong, Btn::kEnterLong, Btn::kBack};
    return kAll[r_.below(7)];
  }

  void arm() {
    using Noise = pin_stack::KeyBus::Noise;
    armed_ = true;
    calm_ = false;
    std::string what;
    if (r_.chance(0.25)) {
      k_.flash.ops_until_cut = r_.below(40);
      what = "flash cut in " + std::to_string(k_.flash.ops_until_cut);
    } else if (!k_.real) {
      const std::uint32_t t = r_.below(10);
      k_.coarse.fault = t < 5U ? sim::SimBinder::Fault::kGlitch : t < 7U ? sim::SimBinder::Fault::kSilent : sim::SimBinder::Fault::kPowerCut;
      k_.coarse.fault_after = r_.chance(0.5);
      k_.coarse.steps_until_fault = r_.below(14);
      what = "chip fault " + std::to_string(t) + (k_.coarse.fault_after ? " after" : " before") + " in " + std::to_string(k_.coarse.steps_until_fault);
    } else {
      switch (r_.below(5)) {
        case 0:
          k_.bus.noise = static_cast<Noise>(1U + r_.below(8));
          k_.bus.noise_at = (k_.bus.noise == Noise::kLoseRead || k_.bus.noise == Noise::kFlipRead ? k_.bus.reads : k_.bus.writes) +
                            static_cast<long>(r_.below(250));
          what = "bus noise " + std::to_string(static_cast<int>(k_.bus.noise));
          break;
        case 1:
          k_.wire.cut_at = k_.wire.commands + static_cast<long>(r_.below(90));
          k_.wire.cut_mode = static_cast<sim::SimAteccBus::Cut>(r_.below(3));
          what = "power cut on the bus, mode " + std::to_string(static_cast<int>(k_.wire.cut_mode));
          break;
        case 2:
          k_.bus.permille = 2U + r_.below(60);
          what = "noise " + std::to_string(k_.bus.permille);
          break;
        default:
          k_.bus.loose_from_us = k_.wire.now_us + r_.below(1500000U);
          k_.bus.loose_to_us = k_.bus.loose_from_us + (r_.chance(0.5) ? r_.below(300000U) : 0xFFFFFFFFFFULL);
          what = "loose wire";
          break;
      }
    }
    ++stats()["fault armed"];
    log("FAULT: " + what);
  }
  void heal() {
    if (armed_) log("healed");
    armed_ = false;
    k_.flash.ops_until_cut = -1;
    k_.coarse.steps_until_fault = -1;
    k_.coarse.no_answer = false;
    k_.bus.noise = pin_stack::KeyBus::Noise::kNone;
    k_.bus.noise_at = -1;
    k_.bus.permille = 0;
    k_.bus.loose_from_us = k_.bus.loose_to_us = 0;
    k_.wire.cut_at = -1;
  }

  void swap_chip() {
    heal();
    k_.swap_chip(++swaps_);
    if (r_.chance(0.25)) {  // it comes from another Key
      const Key32 root = pin_stack::owner_root(papers_[0].key);
      CHECK(k_.binder.adopt(root.data()) == knd::hal::SeStatus::kOk);
    }
    ++stats()["chip swapped"];
    log("CHIP SWAPPED");
    pin_dead_ = true;
    tried_.clear();
    power_cut();
  }

  // The chip was in another Key for a while and is that one's vault's now.
  void lend_chip() {
    heal();
    const int v = vault_now();
    if (v < 0) return;
    const Key32 mine = pin_stack::owner_root(papers_[static_cast<std::size_t>(v)].key);
    const Key32 root = pin_stack::owner_root(papers_[v == 0 ? 1U : 0U].key);
    if (k_.binder.release(mine.data()) != knd::hal::SeStatus::kOk) return;  // not this vault's anyway
    CHECK(k_.binder.adopt(root.data()) == knd::hal::SeStatus::kOk);
    ++stats()["chip lent"];
    log("CHIP LENT");
    tried_.clear();
    power_cut();
  }

  std::string new_pin() {
    std::string p;
    for (int i = 0; i < 10; ++i) p += "UDEude"[r_.below(6)];
    return p;
  }

  bool pick(const char* text) {
    const View v = k_.app->view();
    for (int i = 0; i < 30 && ok_ && k_.app->view() == v; ++i) {
      if (sel().find(text) != std::string::npos) { press(Btn::kEnter); return true; }
      press(Btn::kDown);
    }
    return false;
  }
  std::string sel() const {
    const auto& s = k_.app->screen();
    return s.cursor >= 0 ? s.lines[s.cursor] : "";
  }
  bool shows(const char* t) const { return k_.app->screen().contains(t); }

  int vault_now() const {  // by the salt in the flash, -1 = none, -2 = not known yet
    if (!k_.store.provisioned()) return -1;
    const auto& salt = k_.store.header().keys.salt;
    for (std::size_t i = 0; i < papers_.size(); ++i) {
      if (papers_[i].salt.size() == 16U && std::memcmp(papers_[i].salt.data(), salt, 16U) == 0) return static_cast<int>(i);
    }
    return -2;
  }

  // Something the owner would do on this screen. `careful`: no mistakes, and
  // straight on to an open vault.
  void act(bool careful) {
    if (!k_.app->display_on()) { press(Btn::kUp); return; }
    const double slip = careful ? 0.0 : careless_;
    switch (k_.app->view()) {
      case View::kMessage:
        if (r_.chance(slip)) { pass(r_.below(5000U)); return; }
        press(r_.chance(0.2) ? Btn::kBack : Btn::kEnter);
        return;
      case View::kSetupMenu:
        tried_.clear();
        if (k_.docked && !careful && r_.chance(0.5)) { (void)pick("RESTORE"); return; }
        (void)pick("NEW VAULT");
        return;
      case View::kSetupPin:
      case View::kRestorePin:
      case View::kNewPin:
        if (r_.chance(slip)) { press(Btn::kBack); return; }
        type_pin(new_pin());
        return;
      case View::kSetupPinConfirm:
      case View::kRestorePinConfirm:
      case View::kNewPinConfirm:
        if (r_.chance(slip)) { press(random_button()); return; }
        type_pin(r_.chance(slip) ? new_pin() : first_);
        return;
      case View::kSetupWords: press(r_.chance(slip) ? Btn::kBack : Btn::kEnter); return;
      case View::kSetupQuiz: {
        if (r_.chance(slip)) { press(random_button()); return; }
        unsigned pos = 0;
        if (!must(std::sscanf(k_.app->screen().title, "WORD %u?", &pos) == 1 && pos >= 1U && pos <= 24U, "quiz title")) return;
        std::string w = written_[pos - 1U];
        for (auto& c : w) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        must(pick(w.c_str()), "the quiz does not offer the word on the paper");
        return;
      }
      case View::kLocked: {
        tried_.clear();
        if (shows("WAIT")) {
          if (!careful && r_.chance(0.2)) { press(Btn::kBack); return; }
          pass(careful ? 3700000U : 60000U);
          return;
        }
        if (shows("NO PIN") && (careful || r_.chance(0.8))) { press(Btn::kBack); return; }
        if (shows("0 TRIES") && !shows("10 TRIES") && (careful || r_.chance(0.7))) { press(Btn::kBack); return; }
        if (!careful && r_.chance(0.12)) { press(Btn::kBack); return; }
        if (pin_dead_ && (careful || r_.chance(0.8))) { press(Btn::kBack); return; }
        if (!careful && r_.chance(0.004)) spree_ = 12;
        if (spree_ > 0 || r_.chance(slip)) { --spree_; type_pin(new_pin()); return; }
        type_pin(may_[pin_turn_++ % may_.size()].pin.empty() ? new_pin() : may_[(pin_turn_ - 1U) % may_.size()].pin);
        return;
      }
      case View::kLockMenu:
        if (careful) { (void)pick("24 WORDS"); return; }
        if (r_.chance(0.1)) { press(Btn::kBack); return; }
        if (k_.docked && r_.chance(0.6)) { (void)pick("RESTORE"); return; }
        (void)pick(r_.chance(0.6) ? "24 WORDS" : "PIN");
        return;
      case View::kReauth:
        if (shows("WAIT")) { pass(careful ? 3700000U : 60000U); return; }
        if (r_.chance(slip)) { press(Btn::kBack); return; }
        type_pin(r_.chance(slip) ? new_pin() : may_[pin_turn_++ % may_.size()].pin);
        return;
      case View::kOverrideWords: {
        if (r_.chance(slip)) { leave_words(); return; }
        const int v = vault_now();
        type_words(v < 0 || r_.chance(slip) ? static_cast<int>(r_.below(static_cast<std::uint32_t>(papers_.size()))) : v);
        return;
      }
      case View::kReleaseWords: {
        if (r_.chance(slip)) { leave_words(); return; }
        // Every paper he still has, one after the other.
        std::vector<int> left;
        for (const int p : kept_) if (tried_.count(p) == 0U) left.push_back(p);
        if (left.empty()) {
          if (careful || (!armed_ && calm_)) {
            must(false, "OLD VAULT asks for words that nobody was told to keep");
            return;
          }
          tried_.clear();
          leave_words();
          return;
        }
        type_words(left[r_.below(static_cast<std::uint32_t>(left.size()))]);
        return;
      }
      case View::kNewChip:
        if (r_.chance(slip)) { press(random_button()); return; }
        (void)pick(careful || r_.chance(0.8) ? "YES" : "NO");
        return;
      case View::kRestoreRx: feed(careful); return;
      case View::kRestoreCode: press(r_.chance(slip) ? Btn::kBack : Btn::kEnter); return;
      case View::kRestoreWords:
        if (r_.chance(slip)) { leave_words(); return; }
        type_words(r_.chance(slip) || file_ < 0 ? static_cast<int>(r_.below(static_cast<std::uint32_t>(papers_.size()))) : files_[static_cast<std::size_t>(file_)].vault);
        return;
      case View::kRestoreReplace: (void)pick(!careful && r_.chance(0.8) ? "YES" : "NO"); return;
      case View::kHome:
        if (careful) { press(Btn::kEnterLong); return; }
        switch (r_.below(8)) {
          case 0: case 1: (void)pick("SETTINGS"); return;
          case 2: press(Btn::kEnterLong); return;
          case 3: case 4: add_entry(); return;
          case 5: case 6: if (k_.docked) (void)pick("DOCK"); else dock(true); return;
          default: pass(r_.below(5000U)); return;
        }
      case View::kDock:
        if (careful) { press(Btn::kBack); return; }
        switch (r_.below(8)) {
          case 0: case 1: case 2: (void)pick("RESTORE"); return;
          case 3: case 4: (void)pick("BACKUP"); return;
          case 5: (void)pick("PAIR"); return;
          case 6: (void)pick("CHECK-IN"); return;
          default: press(Btn::kBack); return;
        }
      case View::kBackup: {
        if (!careful && !armed_ && calm_ && files_.size() < 8U && k_.session.unlocked() && may_.size() == 1U) {
          File f;
          f.vault = may_[0].vault;
          f.content = may_[0].content;
          f.bytes = image(k_);
          if (!f.bytes.empty()) files_.push_back(f);
          log("backup taken");
        }
        if (r_.chance(0.5)) press(Btn::kBack); else dock(false);
        return;
      }
      case View::kSettings:
        if (careful || r_.chance(0.2)) { press(Btn::kBack); return; }
        (void)pick(r_.chance(0.4) ? "WIPE ALL" : "NEW PIN");
        return;
      case View::kConfirm: (void)pick(!careful && k_.app->screen().title == std::string("WIPE ALL?") && r_.chance(0.6) ? "YES" : "NO"); return;
      default:
        if (!careful && r_.chance(0.3)) pass(r_.below(4000U)); else press(Btn::kBack);
        return;
    }
  }

  void add_entry() {  // straight into the session: adding entries has its own tests
    if (armed_ || !k_.session.unlocked() || may_.size() != 1U) return;
    const auto slot = static_cast<std::uint16_t>(r_.below(60));
    const std::string label = "E" + std::to_string(r_.below(100000));
    if (k_.session.write_entry(slot, pin_stack::entry(label.c_str(), "pw")) == Status::kOk) may_[0].content.e[slot] = label;
  }

  void leave_words() {
    const View v = k_.app->view();
    for (int i = 0; i < 400 && ok_ && k_.app->view() == v; ++i) press(Btn::kBack);
    if (ok_) must(k_.app->view() != v, "Back does not leave the 24 words");
  }

  void type_pin(const std::string& p) {
    const View v = k_.app->view();
    for (const char c : p) {
      if (!ok_ || k_.app->view() != v) return;
      press(sim::KeyRig::btn(c), 60U);
    }
  }

  void type_words(int paper) {
    const View v = k_.app->view();
    const auto& words = papers_[static_cast<std::size_t>(paper)].words;
    // Clear what random presses left.
    for (int i = 0; i < 400 && ok_ && (peek(WordsTag{}, *k_.app).words_done() > 0U || peek(WordsTag{}, *k_.app).typed()[0] != '\0'); ++i) press(Btn::kBack, 40U);
    const auto live = [&] { return ok_ && k_.app->view() == v && k_.app->display_on(); };
    for (std::size_t n = 0; n < 24U && live(); ++n) {
      const auto& we = peek(WordsTag{}, *k_.app);
      const std::string& target = words[n];
      for (std::size_t i = 0; live() && we.mode() == bip39::WordEntry::Mode::kLetters; ++i) {
        for (int g = 0; g < 30 && live() && we.current_letter() != target[i]; ++g) press(Btn::kDown, 30U);
        press(Btn::kEnter, 30U);
      }
      for (int g = 0; g < 64 && live(); ++g) {
        char w[bip39::kMaxWordLen + 1U];
        bip39::word(static_cast<std::uint16_t>(we.list_first() + we.list_pos()), w);
        if (target == w) break;
        press(Btn::kDown, 30U);
      }
      if (n == 23U) submitted_ = paper;
      if (live()) press(Btn::kEnter, 30U);
      submitted_ = -1;
    }
    if (v == View::kReleaseWords && k_.app->view() == View::kMessage && last_title_ == "WRONG") tried_.insert(paper);
  }

  void feed(bool careful) {
    tried_.clear();
    if (careful) { press(Btn::kBack); return; }
    file_ = static_cast<int>(r_.below(static_cast<std::uint32_t>(files_.size())));
    const auto& b = files_[static_cast<std::size_t>(file_)].bytes;
    if (r_.chance(0.1)) { file_ = -1; press(Btn::kBack); return; }
    log("restore file " + std::to_string(file_));
    const auto chunks = static_cast<std::uint16_t>((b.size() + 63U) / 64U);
    const std::uint16_t stop = r_.chance(0.1) ? static_cast<std::uint16_t>(r_.below(chunks)) : chunks;
    IrFrame f{};
    f.type = knd::proto::IrFrameType::kHelloRestore;
    f.seq = 0xFFFFU;
    f.total = chunks;
    f.len = 38;
    const auto total = static_cast<std::uint32_t>(b.size());
    std::memcpy(f.payload, &total, 4);
    std::memcpy(f.payload + 4, &chunks, 2);
    knd::crypto::sha256(b.data(), b.size(), f.payload + 6);
    k_.app->on_ir_frame(f, k_.now);
    for (std::uint16_t c = 0; c < stop && !k_.dead(); ++c) {
      const std::size_t off = c * 64U;
      f = IrFrame{};
      f.type = knd::proto::IrFrameType::kDataChunk;
      f.seq = c;
      f.total = chunks;
      f.len = static_cast<std::uint8_t>(b.size() - off < 64U ? b.size() - off : 64U);
      std::memcpy(f.payload, b.data() + off, f.len);
      k_.app->on_ir_frame(f, k_.now);
    }
    if (k_.dead()) { power_cut(); return; }
    k_.app->tick(k_.now);
    checks();
    if (stop != chunks) pass(12000U);
  }

  // ------------------------------------------------------------ events with checks

  struct Before {
    View view = View::kLocked;
    std::string title, sel;
    std::string pin;  // complete with this press, or empty
    bool quiz_end = false;
    std::uint32_t strikes = 0;
    bool lit = false;
    bool linked = false, free_chip = false, has_pin = true;
    int binds = 0;
  };

  static char sym(Btn b) { return "UDEudeB"[static_cast<int>(b)]; }

  void press(Btn b, std::uint32_t gap = 200U) {
    if (!ok_) return;
    k_.now += gap;
    k_.clock.now = k_.now;
    k_.app->tick(k_.now);
    if (k_.dead()) { power_cut(); return; }
    checks();
    if (!ok_) return;
    Before c;
    c.view = k_.app->view();
    c.title = k_.app->screen().title;
    c.sel = sel();
    c.strikes = k_.strikes.outstanding();
    c.lit = k_.app->display_on();
    c.linked = linked();
    c.free_chip = k_.owned_by(nullptr);
    c.binds = k_.binds();
    c.has_pin = k_.session.has_pin();
    if (c.lit && is_pin(c.view) && b != Btn::kBack && !(k_.app->screen().contains("WAIT") && (c.view == View::kLocked || c.view == View::kReauth))) {
      const auto& p = peek(PinTag{}, *k_.app);
      if (p.typed() + 1U == p.length()) {
        c.pin.assign(reinterpret_cast<const char*>(p.buffer()), p.typed());
        c.pin += sym(b);
      }
    }
    if (c.view == View::kSetupWords) read_words();
    c.quiz_end = c.lit && c.view == View::kSetupQuiz && b == Btn::kEnter && peek(QuizTag{}, *k_.app) == 2U && quiz_right(c);
    log(std::string("press ") + sym(b));
    k_.app->on_button(b, k_.now);
    if (c.lit) judge(c, b);
    if (ok_ && k_.dead()) { power_cut(); return; }
    checks();
  }

  static bool is_pin(View v) {
    return v == View::kLocked || v == View::kReauth || v == View::kSetupPin || v == View::kSetupPinConfirm ||
           v == View::kNewPin || v == View::kNewPinConfirm || v == View::kRestorePin || v == View::kRestorePinConfirm;
  }
  bool quiz_right(const Before& c) {
    unsigned pos = 0;
    if (std::sscanf(c.title.c_str(), "WORD %u?", &pos) != 1) return false;
    std::string w = written_[pos - 1U];
    for (auto& ch : w) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return c.sel == w;
  }
  void read_words() {  // what the owner writes down
    unsigned page = 0;
    const auto& s = k_.app->screen();
    for (std::size_t i = 0; i < s.n_lines; ++i) if (std::sscanf(s.lines[i], "PAGE %u/4", &page) == 1) break;
    if (page < 1U || page > 4U) return;
    for (std::size_t i = 0; i < 6U; ++i) {
      const char* w = s.lines[i] + 2;
      if (*w == ' ') ++w;
      std::string t = w;
      for (auto& ch : t) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      written_[(page - 1U) * 6U + i] = t;
    }
  }

  void judge(const Before& c, Btn b) {
    const bool cut = k_.dead();
    const std::string title = k_.app->view() == View::kMessage ? k_.app->screen().title : "";
    const std::string l2 = k_.app->view() == View::kMessage ? k_.app->screen().lines[0] : "";
    last_title_ = title;
    // The point of "NEW CHIP?": whatever fails, no new PIN goes to a chip that
    // the owner has not accepted, and it gets no owner.
    if (!c.linked && (c.view == View::kNewPinConfirm || c.view == View::kOverrideWords || c.view == View::kNewChip)) {
      must(k_.binds() == c.binds, "a PIN went to a chip that isn't this vault's");
      if (c.view != View::kNewChip) must(k_.owned_by(nullptr) == c.free_chip, "a chip changed hands without a yes");
    }
    if (!title.empty() && c.view != View::kMessage) ++stats()["says " + title + " / " + l2];
    if (c.view == View::kNewChip && c.sel == "YES" && b == Btn::kEnter) said_yes_ = true;

    if (!c.pin.empty() && (c.view == View::kSetupPin || c.view == View::kNewPin || c.view == View::kRestorePin)) {
      first_ = c.pin;
    } else if (!c.pin.empty() && (c.view == View::kLocked || c.view == View::kReauth)) {
      const bool could = std::any_of(may_.begin(), may_.end(), [&](const World& w) { return w.pin == c.pin; });
      const bool all = std::all_of(may_.begin(), may_.end(), [&](const World& w) { return w.pin == c.pin; });
      if (!c.has_pin) {
        must(title == "NO PIN" && l2 == "24 WORDS", "a PIN was tried although there is none: " + title);
        must(k_.strikes.outstanding() == c.strikes && k_.binds() == c.binds, "no PIN, but it cost a try");
      } else if (cut) {
        ++bad_;
      } else if (title == "WRONG PIN") {
        must(!all || pin_dead_, "WRONG PIN, but it was the right one");
        ++bad_;
        if (!pin_dead_) drop([&](const World& w) { return w.pin == c.pin; });
      } else if (title == "WIPED") {
        must(!all || pin_dead_, "wiped although the PIN was right");
        must(bad_ + 1 >= 10, "wiped after " + std::to_string(bad_ + 1) + " wrong PINs");
        must(l2 == "TOO MANY", "wiped, and no reason");
        must(shows("KEEP WORDS") || k_.owned_by(nullptr), "WIPED without KEEP WORDS, but the chip is not free");
        may_ = {World{}};
        bad_ = 0;
      } else if (title == "NOT TRIED" || title == "PIN ERROR" || title == "LOW BATT") {
        must(k_.strikes.outstanding() == c.strikes, "not tried, but it cost a strike");
        must(armed_ || k_.batt.mv < 1050U || !calm_, "not tried although nothing is wrong");
      } else if (title == "CHIP LIMIT") {
        if (!armed_) must(k_.tries() == 0U, "CHIP LIMIT, but the chip has tries left");
        must(k_.strikes.outstanding() == c.strikes, "chip limit, but it cost a strike");
      } else {
        must(could, "a PIN nobody set opened the Key");
        drop([&](const World& w) { return w.pin != c.pin; });
        pin_dead_ = false;
        bad_ = strikes_left_over();
        opened(title == "PIN CHIP");
      }
    } else if (!c.pin.empty() && c.view == View::kNewPinConfirm) {
      std::vector<World> next = may_;
      for (auto& w : next) w.pin = c.pin;
      if (title == "NO MATCH") {
        must(first_ != c.pin, "NO MATCH for the same PIN");
      } else if (cut) {
        if (first_ == c.pin) may_.insert(may_.end(), next.begin(), next.end());
      } else if (title == "PIN SAVED") {
        must(first_ == c.pin, "saved two different PINs");
        must(c.linked, "PIN SAVED with a chip that isn't this vault's");
        may_ = next;
        pin_dead_ = false;
        bad_ = strikes_left_over();
        chip_line("PIN SAVED", l2 == "CHIP ERROR");
      } else if (k_.app->view() == View::kNewChip || title == "CHIP ERROR") {
        must(!c.linked, "the new PIN found another chip, but it is the vault's own");
        must(k_.session.unlocked() == title.empty(), "CHIP ERROR locks, NEW CHIP? does not");
      } else {
        must(title == "NOT SAVED", "new PIN: " + title);
        must(armed_ || !calm_ || k_.batt.mv < 1050U || worn(), "new PIN not saved although nothing is wrong");
      }
    } else if (!c.pin.empty() && c.view == View::kRestorePinConfirm) {
      if (title == "NO MATCH") {
        must(first_ != c.pin, "NO MATCH for the same PIN");
      } else if (must(file_ >= 0, "a Restore without a file")) {
        const File& f = files_[static_cast<std::size_t>(file_)];
        const World w{f.vault, f.content, c.pin};
        if (cut) {
          may_.push_back(w);
        } else if (title == "RESTORED") {
          for (const auto& o : may_) if (o.vault >= 0 && o.vault != f.vault) throw_away(o.vault);
          kept_.insert(f.vault);
          may_ = {w};
          bad_ = 0;
          pin_dead_ = false;
          must(k_.session.unlocked(), "RESTORED, but locked");
          chip_line("RESTORED", l2 == "CHIP ERROR");
        } else {
          must(!k_.session.unlocked(), "a failed Restore left a vault open");
          must(armed_ || !calm_ || k_.batt.mv < 1050U || worn(), "not restored although nothing is wrong: " + title + " " + l2);
        }
      }
    } else if (c.quiz_end) {
      Paper p;
      std::uint16_t idx[24];
      for (std::size_t i = 0; i < 24U; ++i) idx[i] = static_cast<std::uint16_t>(bip39::find(written_[i].c_str()));
      must(bip39::words_to_key(idx, p.key.data()), "the words shown are no Backup Key");
      p.words = std::vector<std::string>(written_, written_ + 24);
      papers_.push_back(p);
      const int id = static_cast<int>(papers_.size()) - 1;
      const World w{id, {}, first_};
      if (cut) {
        may_.push_back(w);
        kept_.insert(id);
      } else if (title == "READY") {
        kept_.insert(id);
        may_ = {w};
        pin_dead_ = false;
        bad_ = 0;
        must(k_.session.unlocked(), "READY, but locked");
        chip_line("READY", false);
      } else {
        must(title == "SETUP FAIL", "setup: " + title);
        must(armed_ || !calm_ || k_.batt.mv < 1050U || worn(), "the setup failed although nothing is wrong");
        if (l2 == "KEEP WORDS") kept_.insert(id);
      }
    } else if (c.view == View::kConfirm && c.title == "WIPE ALL?" && c.sel == "YES" && b == Btn::kEnter) {
      if (cut) {
        may_.push_back(World{});
      } else {
        must(title == "WIPED", "wipe: " + title);
        must(!k_.store.provisioned(), "WIPED, but the vault is there");
        if (l2 != "KEEP WORDS") {
          for (const auto& o : may_) {
            if (o.vault < 0) continue;
            // Slot 4 decides: with the factory key there, adopt() needs no old words.
            must(!k_.owned_by(&papers_[static_cast<std::size_t>(o.vault)].key),
                 "WIPED without KEEP WORDS, but the chip still wants them");
            throw_away(o.vault);
          }
          if (!k_.owned_by(nullptr)) ++stats()["wiped, chip of another vault"];
        } else {
          // A vault that doesn't know its chip can't free it (YES, and then no flash write).
          must(armed_ || !calm_ || worn() || !c.linked, "KEEP WORDS although nothing is wrong");
          must(armed_ || worn() || !k_.owned_by(nullptr), "KEEP WORDS, but the chip is free");
        }
        may_ = {World{}};
        bad_ = 0;
      }
    } else if (c.view == View::kNewChip && c.sel == "YES" && b == Btn::kEnter && !cut) {
      if (k_.app->view() == View::kNewPin) {
        ++stats()["NEW CHIP? YES"];
        must(linked(), "YES, but the vault does not know the chip");
        chip_line("NEW CHIP? YES", !k_.session.limit_refilled());
      } else if (title == "OLD VAULT") {
        must(!k_.owned_by(nullptr), "OLD VAULT, but the chip is free");
      } else {
        must(k_.session.unlocked(), "the words opened the vault, and a bad chip locked it");
        must(armed_ || !calm_ || k_.batt.mv < 1050U || worn(), "the new chip was not taken: " + title + " " + l2);
      }
    } else if (c.view == View::kNewChip && (b == Btn::kEnter || b == Btn::kBack || b == Btn::kEnterLong) && !cut) {
      ++stats()["NEW CHIP? NO"];
      const View now = k_.app->view();
      if (b == Btn::kEnterLong) must(!k_.session.unlocked() && now == View::kLocked, "hold Enter, but the Key is open");
      else must(k_.session.unlocked() && now == (k_.docked ? View::kDock : View::kHome), "NO, but the vault is not open");
      must(k_.owned_by(nullptr) == c.free_chip, "NO, but the chip changed hands");
    } else if (submitted_ >= 0 && !cut) {
      words_judged(c, title);
    } else if (title == "KEPT OLD") {
      must(vault_now() >= 0, "KEPT OLD VAULT, but there is none");
    }
  }

  void words_judged(const Before& c, const std::string& title) {
    const Paper& p = papers_[static_cast<std::size_t>(submitted_)];
    if (c.view == View::kReleaseWords) {
      if (title == "WRONG" && !armed_) must(!k_.half_owned_by(p.key), "WRONG WORDS, but the chip belongs to them");
    } else if (c.view == View::kOverrideWords) {
      const int v = vault_now();
      if (title == "WRONG") must(v != submitted_, "WRONG WORDS, but they are this vault's");
      if (k_.session.unlocked()) {
        must(v == submitted_ || v == -2, "opened with the words of another vault");
        bad_ = strikes_left_over();
        opened(false, true);
      }
    } else if (c.view == View::kRestoreWords && file_ >= 0) {
      const bool right = files_[static_cast<std::size_t>(file_)].vault == submitted_;
      if (title == "WRONG") must(!right, "WRONG WORDS, but they are this backup's");
      must(title != "BAD FILE", "BAD FILE for a good backup");
    }
  }

  // A low battery can leave old strikes behind; the lock screen shows them.
  int strikes_left_over() const {
    const auto n = static_cast<int>(k_.strikes.outstanding());
    if (n > 0) must_be_low();
    return n;
  }
  void must_be_low() const { ++stats()["strikes left over after a good unlock"]; }
  // Is the chip on the board this vault's? The link fits, and no other vault has
  // taken it over.
  bool linked() const {
    const int v = vault_now();
    if (v < 0) return false;
    const Key32& key = papers_[static_cast<std::size_t>(v)].key;
    return k_.linked(key) && (k_.owned_by(nullptr) || k_.half_owned_by(key));
  }
  bool worn() const { return !k_.real && k_.coarse.count + 10U > sim::SimBinder::kMatchMax; }

  // The vault is open. With a chip that is fine it must have its ten tries.
  void opened(bool warned, bool by_words = false) {
    collapse();
    if (!ok_) return;
    const bool asks = k_.app->view() == View::kNewChip;
    if (asks) must(!linked(), "NEW CHIP?, but it is the vault's own");
    if (armed_ || worn()) return;
    if (!linked()) {
      ++stats()[asks ? "opened, NEW CHIP?" : "opened by PIN, vault without cm_link"];
      must(asks == by_words, "not the vault's chip, and no question");
      return;
    }
    calm_ = true;
    must(!warned, "PIN CHIP although nothing is wrong");
    chip_good("after an unlock");
  }
  void chip_line(const char* what, bool error) {
    if (error) {
      must(armed_ || !calm_ || worn(), std::string(what) + " with CHIP ERROR although nothing is wrong");
      return;
    }
    chip_good(what);
  }
  void chip_good(const std::string& what) {
    if (may_.size() != 1U || may_[0].vault < 0) return;
    must(k_.owned_by(&papers_[static_cast<std::size_t>(may_[0].vault)].key), what + ": the chip does not belong to this vault");
    must(k_.tries() == 10U, what + ": the chip has " + std::to_string(k_.tries()) + " tries");
  }

  void throw_away(int vault) {
    for (const auto& f : files_) if (f.vault == vault) return;  // still needed for the backup
    kept_.erase(vault);
  }

  template <class F>
  void drop(F f) {
    may_.erase(std::remove_if(may_.begin(), may_.end(), f), may_.end());
    must(!may_.empty(), "nothing explains what the Key does");
  }

  // Which of the possible worlds is it?
  void collapse() {
    if (!ok_) return;
    learn_salt();
    const int v = vault_now();
    drop([&](const World& w) { return w.vault != v; });
    if (!ok_ || !k_.session.unlocked()) return;
    Entries now;
    for (std::uint16_t s = 0; s < 496U; ++s) {
      EntryPlaintext e{};
      const Status st = k_.session.read_entry(s, e);
      if (st == Status::kEmpty) continue;
      if (!must(st == Status::kOk, "slot " + std::to_string(s) + " can't be read")) return;
      now.e[s] = e.label;
    }
    drop([&](const World& w) { return !(w.content == now); });
  }
  void learn_salt() {
    if (vault_now() != -2) return;
    // Only a setup makes a new salt; it is the newest paper.
    Paper& p = papers_.back();
    if (!must(p.salt.empty(), "an unknown vault")) return;
    const auto& salt = k_.store.header().keys.salt;
    p.salt.assign(salt, salt + 16);
  }

  void power_cut() {
    log("POWER CUT");
    ++stats()["power cut"];
    const bool still = armed_ && (k_.bus.permille > 0U || k_.bus.loose_to_us > 0U || k_.coarse.no_answer) && r_.chance(0.5);
    const std::uint32_t permille = k_.bus.permille;
    const std::uint64_t to = k_.bus.loose_to_us, from = k_.bus.loose_from_us;
    const bool silent = k_.coarse.no_answer;
    const bool halted = k_.bus.halted;
    heal();
    k_.bus.halted = halted;
    if (still) {  // the chip is no better after the restart
      armed_ = true;
      k_.bus.permille = permille;
      k_.bus.loose_from_us = from;
      k_.bus.loose_to_us = to;
      k_.coarse.no_answer = silent;
    }
    k_.now += 500U;
    k_.clock.now = k_.now;
    k_.boot();
    calm_ = !armed_;
    file_ = -1;
    first_.clear();
    if (k_.dead()) { power_cut(); return; }
    // The strikes were at the limit already.
    if (!k_.store.provisioned() && bad_ >= 10) { may_ = {World{}}; bad_ = 0; log("wiped at boot"); ++stats()["wiped at boot"]; }
    checks();
  }

  // After every event.
  void checks() {
    if (!ok_ || k_.dead()) return;
    ++stats()[std::string("view ") + view_name(k_.app->view())];
    const auto& s = k_.app->screen();
    must(k_.flash.prog_errors == 0, "programmed a double-word that was not erased");
    must(k_.gpio.invariant2_violations == 0 && k_.gpio.pb10_violations == 0, "pin invariant");
    // Nothing is lost that nobody gave up.
    if (!k_.store.provisioned()) {
      must(std::any_of(may_.begin(), may_.end(), [](const World& w) { return w.vault < 0; }), "the vault is gone");
      if (ok_) may_ = {World{}};
      must(!k_.session.unlocked(), "open without a vault");
    } else {
      learn_salt();
      const int v = vault_now();
      drop([&](const World& w) { return w.vault != v; });
    }
    const View v = k_.app->view();
    if (ok_ && (v == View::kLocked || v == View::kReauth) && !s.contains("WAIT") && calm_ && !armed_) {
      unsigned n = 99;
      for (std::size_t i = 0; i < s.n_lines; ++i) (void)std::sscanf(s.lines[i], "%u TRIES", &n);
      const std::uint32_t left = 10U - std::min(10U, k_.strikes.outstanding());
      must(k_.session.has_pin() || said_yes_, "no PIN, but nobody said YES");
      if (!k_.session.has_pin()) must(s.contains("NO PIN") && (v == View::kReauth || s.contains("MENU")), "no PIN, and it doesn't say so");
      else must(n == std::min(left, k_.tries()), "it shows " + std::to_string(n) + " TRIES, the chip has " + std::to_string(k_.tries()) +
                                                ", the strikes leave " + std::to_string(left));
      if (n == 0U && v == View::kLocked) must(s.contains("MENU"), "0 TRIES, and no way to the words on the screen");
    }
    if (ok_ && v == View::kMessage && std::string(s.title) == "CHIP" ) must(!k_.set_up() || armed_, "NOT SET UP, but it is");
    must(s.n_lines <= knd::ui::kLines, "screen");
    k_.ir.frames.clear();
    k_.uart.bytes.clear();
    k_.uart.times.clear();
  }

  void pass(std::uint32_t ms) {
    log("pass " + std::to_string(ms));
    const std::uint32_t step = ms / 20U + 50U;
    for (std::uint32_t t = 0; t < ms && ok_; t += step) {
      k_.now += step;
      k_.clock.now = k_.now;
      k_.app->tick(k_.now);
      if (k_.dead()) { power_cut(); return; }
      checks();
    }
  }

  // Nobody touches the Key for 25 minutes: then it must be locked and ready to
  // sleep with nothing secret in RAM, whatever was on the screen.
  void idle() {
    if (!k_.app->display_on()) press(Btn::kUp);
    if (armed_) return;  // a restart in the middle would light the screen again
    const View before = k_.app->view();
    log("idle");
    ++stats()[std::string("idle in ") + view_name(before)];
    pass(1500000U);
    if (!ok_) return;
    if (k_.app->view() == View::kBackup) return;  // goes on until the Key is lifted
    if (k_.app->view() == View::kRestoreCode) return;  // the receiver stays on until an answer; only on a Dock
    must(!k_.session.unlocked(), std::string("still open after 25 minutes, from ") + view_name(before));
    must(!k_.app->display_on(), std::string("the display is still on, from ") + view_name(before));
    must(k_.app->ms_until_lock(k_.now) == App::kNoLockDue, std::string("a secret is still held, from ") + view_name(before));
    must(!k_.comms.powered(), "Comms left on");
    must(!peek(RxTag{}, *k_.app), std::string("the IR receiver is still on, from ") + view_name(before));
  }

  void sleep() {
    const std::uint32_t s = r_.below(200);
    const auto t0 = static_cast<std::uint32_t>(k_.rtc.utc);
    log("sleep " + std::to_string(s));
    k_.now += k_.app->on_wake(t0, t0 + s);
    k_.rtc.utc += s;
    k_.clock.now = k_.now;
    k_.app->tick(k_.now);
    if (k_.dead()) { power_cut(); return; }
    checks();
    press(Btn::kUp);
  }

  void dock(bool on) {
    log(on ? "dock" : "undock");
    k_.docked = on;
    k_.app->on_dock(on, k_.now);
    if (k_.dead()) { power_cut(); return; }
    checks();
  }

  // Everything works again. Now the owner must get to an open vault: his own
  // if there is one, else a new one.
  void recover() {
    log("RECOVER");
    ++stats()["recover"];
    heal();
    k_.batt.mv = 1300U;
    k_.coarse.set_up = true;
    spree_ = 0;
    const bool had = k_.store.provisioned();
    if (r_.chance(0.5)) power_cut();
    bool open = false, fresh = false;  // fresh: unlocked again after the faults
    int n = 0;
    for (; n < 400 && ok_ && !open; ++n) {
      const bool home = k_.app->view() == View::kHome || k_.app->view() == View::kDock;
      fresh = fresh || !k_.session.unlocked();
      open = fresh && home && k_.session.unlocked();
      if (open) break;
      if (!fresh && home) { press(Btn::kEnterLong); continue; }  // lock first; with the display off this only wakes it
      if (worn() && !k_.store.provisioned() && k_.app->view() == View::kMessage && k_.app->screen().title == std::string("CHIP ERROR")) return;
      act(true);
    }
    if (!ok_) return;
    must(open, "the owner does not get in");
    if (had) must(k_.store.provisioned(), "the vault got lost on the way in");
    collapse();
    if (ok_ && !worn()) {
      must(!linked() || !shows("PIN CHIP"), "PIN CHIP after everything is fine again");
      if (linked()) chip_good("after recovery");
    }
    calm_ = true;
  }

  bool must(bool cond, const std::string& what) {
    ++check::checks();
    if (cond || !ok_) return cond;
    ok_ = false;
    ++check::failures();
    std::printf("  seed %llu: %s\n  view %s, last events:\n", static_cast<unsigned long long>(seed_), what.c_str(), view_name(k_.app->view()));
    if (!trace_) for (const auto& l : log_) std::printf("    %s\n", l.c_str());
    return false;
  }
  void note(const char* what) { log_.push_back(what); if (trace_) std::printf("%s\n", what); ++stats()[std::string("start: ") + what]; }
  void log(const std::string& what) {
    const auto& s = k_.app->screen();
    std::string l = std::string(view_name(k_.app->view())) + (k_.app->display_on() ? "" : " (off)") + " '" + s.title + "'";
    if (k_.app->view() == View::kMessage) l += std::string(" / '") + s.lines[0] + "'";
    if (s.cursor >= 0) l += std::string(" > '") + s.lines[s.cursor] + "'";
    l += "  " + what;
    if (std::getenv("KND_MONKEY_TRIES") != nullptr) {
      l += "  [strikes " + std::to_string(k_.strikes.outstanding()) + ", chip " + std::to_string(k_.tries()) + ", bad " + std::to_string(bad_) + "]";
    }
    if (trace_) std::printf("%s\n", l.c_str());
    log_.push_back(l);
    if (log_.size() > 60U) log_.pop_front();
  }

  std::uint64_t seed_;
  int events_;
  Rng r_;
  Rig k_;
  double faults_ = 0.04, careless_ = 0.02;
  bool trace_ = false, ok_ = true;
  std::vector<World> may_;
  std::vector<Paper> papers_;
  std::vector<File> files_;
  std::set<int> kept_;   // papers the owner still has
  std::set<int> tried_;  // papers he tried for OLD VAULT
  std::string written_[24];
  std::string first_, last_title_;
  int file_ = -1;
  int submitted_ = -1;
  int bad_ = 0;  // PINs since the last good one that may have cost a strike
  int spree_ = 0;
  std::size_t pin_turn_ = 0;
  bool armed_ = false;  // something may go wrong now
  bool calm_ = true;    // nothing went wrong since the last boot or good unlock
  bool pin_dead_ = false;   // the chip was swapped and no PIN has worked since
  bool said_yes_ = false;   // to "NEW CHIP?" at any time
  std::uint32_t swaps_ = 0;
  std::deque<std::string> log_;
};

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::uint64_t> seeds;
  for (std::uint64_t s = 1; s <= 10U; ++s) seeds.push_back(s);
  if (argc > 2) {
    seeds.clear();
    for (unsigned long long i = 0; i < std::strtoull(argv[2], nullptr, 10); ++i) {
      seeds.push_back(std::strtoull(argv[1], nullptr, 10) + i);
    }
  }
  const int events = argc > 3 ? std::atoi(argv[3]) : 600;
  int bad = 0;
  for (const std::uint64_t s : seeds) {
    Owner m(s, events);
    if (!m.run() && ++bad >= 5) break;
  }
  if (std::getenv("KND_MONKEY_STATS") != nullptr) {
    for (const auto& [n, v] : Owner::stats()) std::printf("  %-40s %ld\n", n.c_str(), v);
  }
  return check::finish("test_app_monkey_chip");
}
