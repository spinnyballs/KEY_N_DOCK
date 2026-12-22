// The whole PIN try limit (pin_stack.hpp) for an unlucky owner: power lost at
// every bus command and every flash operation of everything he does, twice and
// more in a row.
//
// After each power cut the Key is looked at three times, on copies:
//   1. by a thief who takes it now: how many PINs does slot 2 answer, and does
//      the chip accept the public factory key (then it answers any number)?
//   2. by a thief after the firmware has started once (settle()),
//   3. by its owner, who follows the screens with what he knows.

#include <map>

#include "pin_owner.hpp"

using namespace pin_stack;
using namespace pin_stack::owner;

namespace {
// Or he starts the Restore again, from the lock screen, with all his words.
bool restore_again(const State& s, const Owner& o) {
  Key k(s);
  (void)k.boot();
  k.store.discard_staging();
  stage(k, *o.image);
  if (k.session.chip_free_for(o.image->root.data()) == Status::kChipBound) {
    for (const Key32& w : o.words) {
      if (k.session.release_chip(w.data()) == Status::kOk) break;
    }
  }
  if (k.session.chip_free_for(o.image->root.data()) != Status::kOk) return false;
  if (finish_restore(k, *o.image, kNewPin) != Status::kOk || !k.session.limit_refilled()) return false;
  return entry_is(k, 0, o.image->password) && chip_is_good(k.chip, o.image->words);
}

// ------------------------------------------------------------------ one look at a Key that lost power
struct Look {
  bool vault = false, entries = false;
  bool bound = false;  // one of his PINs went into this chip, so its answers are worth something
  Door door = Door::kShut;
  std::uint32_t now = 0, booted = 0;
  char with_pin = 0, with_words = 0;
  bool again = true;
  bool slots_ok = true;
};

Look look_at(const State& s, const Owner& o) {
  Look l;
  l.vault = !headers_in(s.mem).empty();
  l.entries = has_entries(s.mem);
  for (const Header& h : headers_in(s.mem)) {
    for (const Pin& p : o.pins) {
      Key32 mvk;
      const Key32 in = h.stretch(p);
      if (h.opens_with(hmac(o.secret(), bind_message(in)), in, mvk)) l.bound = true;
    }
  }
  l.door = factory_door(s.chip);
  l.now = guesses_left(s.chip);
  {
    Key k(s);
    (void)k.boot();
    l.booted = guesses_left(k.chip);
  }
  l.with_pin = get_going(s, o, true);
  l.with_words = get_going(s, o, false);
  if (o.image != nullptr) l.again = restore_again(s, o);
  // Slot 4 has an owner's key only if slot 5 has it too.
  const Bytes sn = serial_of(s.chip);
  for (const Key32& w : o.words) {
    const Key32 key = owner_key(w, sn);
    if (slot_is(s.chip, 4, key) && !slot_is(s.chip, 5, key)) l.slots_ok = false;
  }
  return l;
}

std::uint64_t fingerprint(const State& s) {
  std::uint64_t h = 0xCBF29CE484222325ULL;
  auto mix = [&h](const std::uint8_t* p, std::size_t n) {
    for (std::size_t i = 0; i + 8U <= n; i += 8U) {
      std::uint64_t v;
      std::memcpy(&v, p + i, 8U);
      h = (h ^ v) * 0x100000001B3ULL;
      h ^= h >> 29;
    }
  };
  mix(s.mem.data() + 60U * 2048U, 68U * 2048U);  // strike log, config and both banks
  mix(s.chip.nvm.config, sizeof(s.chip.nvm.config));
  for (const auto& slot : s.chip.nvm.data) mix(slot, 40U);
  return h;
}

// ------------------------------------------------------------------ power cuts at every step
struct Summary {
  int points = 0, states = 0;
  int open_full = 0, open_empty = 0;  // cut points that leave a vault with / without entries and a free chip
  std::uint32_t now = 0, booted = 0;  // most guesses for a thief, outside those windows
  std::string pin_needs, words_needs;
  std::map<std::string, std::vector<long>> where;  // the windows with entries: kind of cut -> steps
};


void note_need(std::string& all, char c) {
  if (c == 0) c = '!';
  if (all.find(c) == std::string::npos) all += c;
}

void print_windows(const Summary& s) {
  for (const auto& [kind, steps] : s.where) {
    std::printf("    window, cut %s:", kind.c_str());
    for (std::size_t i = 0; i < steps.size();) {
      std::size_t j = i;
      while (j + 1U < steps.size() && steps[j + 1U] == steps[j] + 1) ++j;
      std::printf(j > i ? " %ld-%ld" : " %ld", steps[i], steps[j]);
      i = j + 1U;
    }
    std::printf("\n");
  }
}

Summary cut_everywhere(const char* name, const State& base, const Owner& owner, const Step& prepare, const Op& op) {
  Summary sum;
  std::map<std::uint64_t, Look> seen;
  auto look = [&](const State& s, const std::string& kind, long step) {
    const std::uint64_t id = fingerprint(s);
    auto it = seen.find(id);
    if (it == seen.end()) {
      it = seen.emplace(id, look_at(s, owner)).first;
      const Look& l = it->second;
      const int before = check::failures();
      CHECK(l.with_pin != 0);    // nobody is ever locked out for good
      CHECK(l.with_words != 0);
      CHECK(l.again);
      CHECK(l.slots_ok);
      CHECK(l.door != Door::kBack);
      CHECK(l.now <= 41U);
      CHECK(l.booted <= 10U);
      if (check::failures() != before) {
        std::printf("    %s, cut %s %ld: pin '%c' words '%c' guesses %u, after boot %u\n", name, kind.c_str(), step,
                    l.with_pin == 0 ? '!' : l.with_pin, l.with_words == 0 ? '!' : l.with_words, l.now, l.booted);
      }
    }
    const Look& l = it->second;
    ++sum.points;
    if (l.door != Door::kShut && l.vault && l.bound) {
      ++(l.entries ? sum.open_full : sum.open_empty);
      if (l.entries) sum.where[kind].push_back(step);
    } else if (l.vault) {
      sum.now = std::max(sum.now, l.now);
      sum.booted = std::max(sum.booted, l.booted);
    }
    note_need(sum.pin_needs, l.with_pin);
    note_need(sum.words_needs, l.with_words);
  };

  for (const Cut mode : {Cut::kBefore, Cut::kAfter, Cut::kTorn}) {
    for (long n = 0; n < 600; ++n) {
      Key k(base);
      prepare(k);
      k.wire.cut_mode = mode;
      k.wire.cut_at = k.wire.commands + n;
      (void)op(k);
      if (!k.wire.dead) break;
      look(k.save(), std::string(name_of(mode)) + " bus command", n);
    }
  }
  for (long n = 0; n < 600; ++n) {
    Key k(base);
    prepare(k);
    k.flash.ops_until_cut = n;
    (void)op(k);
    if (!k.flash.dead) break;
    k.bus.follow_flash();
    look(k.save(), "in flash operation", n);
  }
  sum.states = static_cast<int>(seen.size());
  std::printf("  %-26s %5d %7d %8d %7d %8u %7u   %-4s %-4s\n", name, sum.points, sum.states, sum.open_full,
              sum.open_empty, sum.now, sum.booted, sum.pin_needs.c_str(), sum.words_needs.c_str());
  return sum;
}

void power_cuts() {
  std::printf("  power cut at every step    points  states  windows  empty  guesses  booted   PIN  words\n");
  const State vault = vault_state(), tired = vault_state(3);
  const Image other = other_image();
  const Owner me{{kPin}, {kWords}, nullptr};

  Summary s = cut_everywhere("unlock", vault, me, boot, [](Key& k) { return k.unlock(kPin); });
  CHECK_EQ(s.open_full, 0);
  CHECK_EQ(s.now, 41U);  // the documented worst case is real: match written, counter not raised
  CHECK_EQ(s.booted, 10U);
  s = cut_everywhere("unlock after 3 wrong PINs", tired, me, boot, [](Key& k) { return k.unlock(kPin); });
  CHECK_EQ(s.open_full, 0);
  s = cut_everywhere("wrong PIN", vault, me, boot, [](Key& k) { return k.unlock(kWrongPin); });
  CHECK_EQ(s.open_full, 0);
  CHECK(s.now <= 10U);  // no refill in it
  s = cut_everywhere("unlock with words", tired, me, boot,
                     [](Key& k) { return k.session.unlock_with_backup_key(kWords.data()); });
  CHECK_EQ(s.open_full, 0);
  s = cut_everywhere("change PIN", vault, Owner{{kNewPin, kPin}, {kWords}, nullptr}, open,
                     [](Key& k) { return k.change_pin(kNewPin); });
  CHECK_EQ(s.open_full, 0);
  s = cut_everywhere("boot after a cut refill", [&] {
        Key k(vault);
        open(k);
        k.wire.cut_mode = Cut::kAfter;
        for (long n = 0;; ++n) {  // find the match write of the next unlock
          Key t(k.save());
          boot(t);
          t.wire.cut_mode = Cut::kAfter;
          t.wire.cut_at = t.wire.commands + n;
          (void)t.unlock(kPin);
          CHECK(t.wire.dead);
          if (guesses_left(t.chip) == 41U) return t.save();
        }
      }(), me, [](Key&) {}, [](Key& k) { return k.session.begin(); });
  CHECK_EQ(s.open_full, 0);
  // Another chip: the words, YES, and the PIN that the Key asks for next. The
  // new chip starts without an owner, and has one before it sees that PIN.
  const Op take = [](Key& k) {
    const Status st = k.session.unlock_with_backup_key(kWords.data());
    if (st != Status::kOk) return st;
    CHECK(k.session.chip_changed() || k.wire.dead || k.flash.dead);
    return takes_new_chip(k, Owner{{}, {kOtherWords}, nullptr, true}) ? Status::kOk : Status::kBinderError;
  };
  s = cut_everywhere("take a new chip", with_other_chip(tired), Owner{{kNewPin, kPin}, {kWords}, nullptr, true}, boot,
                     take);
  CHECK_EQ(s.open_full, 0);
  CHECK(s.pin_needs == "wp");
  s = cut_everywhere("take another vault's chip", with_other_chip(tired, &kOtherWords),
                     Owner{{kNewPin, kPin}, {kWords, kOtherWords}, nullptr, true}, boot, take);
  CHECK_EQ(s.open_full, 0);
  CHECK(s.pin_needs == "wp");
  s = cut_everywhere("wipe", vault, me, open, [](Key& k) { return k.session.wipe(); });
  CHECK_EQ(s.open_full, 0);

  s = cut_everywhere("provision", fresh_state(), Owner{{kPin}, {kWords}, nullptr}, boot,
                     [](Key& k) { return k.provision(kPin, kWords); });
  CHECK_EQ(s.open_full, 0);
  CHECK(s.open_empty > 0);  // documented: the header is there, the hand-over isn't done

  // Restore. He knows both vaults' words, the new PIN and the old one.
  const Owner both{{kNewPin, kPin}, {kOtherWords, kWords}, &other};
  const Op restore = [&](Key& k) { return finish_restore(k, other, kNewPin); };
  s = cut_everywhere("Restore on a blank Key", fresh_state(), both,
                     [&](Key& k) {
                       (void)k.boot();
                       stage(k, other);
                     },
                     restore);
  print_windows(s);
  s = cut_everywhere("Restore over another vault", vault, both,
                     [&](Key& k) {
                       (void)k.boot();
                       stage(k, other);
                     },
                     [&](Key& k) {
                       CHECK(k.session.chip_free_for(other.root.data()) != Status::kOk);
                       const Status st = k.session.release_chip(kWords.data());
                       return st == Status::kOk ? finish_restore(k, other, kNewPin) : st;
                     });
  CHECK(s.open_full > 0);  // documented: from the release to the hand-over
  print_windows(s);
  // The backup of the same vault: the chip keeps its owner.
  Key src(vault);
  open(src);
  const Image same = image_of(src, kWords, "old-vault");
  s = cut_everywhere("Restore, same vault", vault, Owner{{kNewPin, kPin}, {kWords}, &same},
                     [&](Key& k) {
                       open(k);
                       stage(k, same);
                     },
                     [&](Key& k) { return finish_restore(k, same, kNewPin); });
  CHECK_EQ(s.open_full, 0);
}

// The flash has its own count of wrong PINs, and it must not depend on the
// chip's: once the chip has counted a try, the strike is on the flash.
void strike_comes_first() {
  const State vault = vault_state();
  int counted = 0;
  for (const Cut mode : {Cut::kBefore, Cut::kAfter, Cut::kTorn}) {
    for (long n = 0;; ++n) {
      Key k(vault);
      boot(k);
      const std::uint32_t before = k.count();
      k.wire.cut_mode = mode;
      k.wire.cut_at = k.wire.commands + n;
      (void)k.unlock(kWrongPin);
      if (!k.wire.dead) break;
      if (k.count() == before) continue;
      ++counted;
      Key b(k.save());
      boot(b);
      CHECK_EQ(b.strikes.outstanding(), 1U);
    }
  }
  CHECK(counted > 3);
}

// ------------------------------------------------------------------ one power loss after another
// A Key whose battery contact is worn: every second thing he does dies at a
// random step, and nothing is ever repaired in between. Two vaults, two PINs,
// two sets of words, any order. Whatever that adds up to, the owner gets going
// again, and a thief has 41 guesses at most.
void one_loss_after_another() {
  const Image other = other_image();
  Key maker(vault_state());
  CHECK(maker.boot() == Status::kOk && maker.unlock(kPin) == Status::kOk);
  const Image mine = image_of(maker, kWords, "old-vault");
  int cuts = 0, looks = 0, vaults = 0, open = 0, stuck_pin = 0;
  std::uint32_t most = 0;
  for (std::uint64_t seed = 1; seed <= 16U; ++seed) {
    sim::SimTrng dice;
    dice.state ^= seed * 0xD1B54A32D192ED03ULL;
    auto roll = [&](std::uint32_t n) {
      std::uint8_t v[3];
      (void)dice.fill(v, sizeof(v));
      return ((static_cast<std::uint32_t>(v[0]) << 16) | (static_cast<std::uint32_t>(v[1]) << 8) | v[2]) % n;
    };
    sim::AteccSimOptions opt;
    opt.power_cut_extra_counts = roll(4) == 0U ? 1U + roll(8) : 0U;
    State s = fresh_state(static_cast<std::uint32_t>(seed), opt);
    s.chip.torn_word_mask = static_cast<std::uint8_t>(1U + roll(255));
    std::string story;
    for (int i = 0; i < 90; ++i) {
      Key k(s);
      const bool cut = roll(3) != 0U;
      if (cut && roll(4) != 0U) {
        k.wire.cut_mode = roll(3) == 0U ? Cut::kBefore : roll(2) == 0U ? Cut::kAfter : Cut::kTorn;
        k.wire.cut_at = k.wire.commands + static_cast<long>(roll(roll(2) == 0U ? 40U : 120U));
      } else if (cut) {
        k.flash.ops_until_cut = static_cast<long>(roll(90));
      }
      (void)k.session.begin();
      const Pin& pin = roll(2) == 0U ? kPin : kNewPin;
      const Key32& words = roll(2) == 0U ? kWords : kOtherWords;
      const std::uint32_t what = roll(8);
      story += static_cast<char>('0' + what);
      if (!k.store.provisioned()) {
        if (what < 4U) {
          (void)k.provision(pin, words);
        } else if (what < 6U) {
          (void)k.session.release_chip(words.data());
        }
      } else if (what < 6U && k.strikes.outstanding() < 5U) {  // more wrong PINs would only wipe the vault
        Status st = k.unlock(pin);
        if (st != Status::kOk) st = k.session.unlock_with_backup_key(words.data());
        if (st == Status::kOk && what == 0U) (void)k.change_pin(roll(2) == 0U ? kPin : kNewPin);
        if (st == Status::kOk && what == 1U) (void)k.session.wipe();
      }
      if (what >= 6U) {
        const Image& im = roll(2) == 0U ? mine : other;
        const long bus_cut = k.wire.cut_at, flash_cut = k.flash.ops_until_cut;
        k.wire.cut_at = -1;
        k.flash.ops_until_cut = -1;
        if (!k.flash.dead && !k.wire.dead) {
          k.store.discard_staging();
          stage(k, im);
          k.wire.cut_at = bus_cut;
          k.flash.ops_until_cut = flash_cut;
          if (k.session.chip_free_for(im.root.data()) == Status::kChipBound) {
            (void)k.session.release_chip(words.data());
          }
          (void)finish_restore(k, im, pin);
        }
      }
      k.bus.follow_flash();
      cuts += k.wire.dead ? 1 : 0;
      s = k.save();
      if (roll(4) != 0U) continue;

      ++looks;
      const Owner o{{kNewPin, kPin}, {kWords, kOtherWords}, roll(2) == 0U ? &mine : &other};
      const Look l = look_at(s, o);
      vaults += l.vault ? 1 : 0;
      open += l.vault && l.door != Door::kShut ? 1 : 0;
      stuck_pin += l.with_pin == 'w' ? 1 : 0;
      const int before = check::failures();
      CHECK(l.with_pin != 0 && l.with_words != 0 && l.again && l.slots_ok);
      CHECK(l.door != Door::kBack);
      if (l.door == Door::kShut) {
        CHECK(l.now <= 41U);
        CHECK(l.booted <= 10U);
        most = std::max(most, l.now);
      }
      if (check::failures() != before) {
        std::printf("    seed %llu after %s: pin %d words %d again %d guesses %u, after boot %u\n",
                    static_cast<unsigned long long>(seed), story.c_str(), l.with_pin, l.with_words, l.again, l.now,
                    l.booted);
        break;
      }
    }
  }
  std::printf("  %d power losses in a row on 16 Keys: %d looks, %d with a vault, %d of them with a free chip, "
              "%d needed the words, at most %u guesses\n", cuts, looks, vaults, open, stuck_pin, most);
  CHECK(cuts > 400 && vaults > 200);
}
}  // namespace

int main() {
  power_cuts();
  strike_comes_first();
  one_loss_after_another();
  return check::finish("vault_test_pin_limit_cuts");
}
