// The owner of the Key in test_pin_limit_cuts.cpp and test_pin_limit_noise.cpp:
// his vault, his backup image, and what he does when something went wrong.
#pragma once

#include <functional>

#include "pin_stack.hpp"

namespace pin_stack::owner {
inline const Pin kPin("AaBBcC"), kNewPin("bbAACa"), kWrongPin("cccccc");
inline const Key32 kWords = pattern(0x11, 7), kOtherWords = pattern(0xC3, 5), kFreshWords = pattern(0x77, 11);

inline State vault_state(int wrong = 0) {
  Key k(fresh_state());
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.provision(kPin, kWords) == Status::kOk);
  CHECK(k.session.write_entry(0, entry("mail", "old-vault")) == Status::kOk);
  k.session.lock();
  for (int i = 0; i < wrong; ++i) CHECK(k.unlock(kWrongPin) == Status::kWrongPin);
  return k.save();
}
// The same Key with another chip on its board. `words`: whose vault it had.
inline Key32 other_secret() { return pattern(0xEE, 1); }
inline State with_other_chip(State s, const Key32* words = nullptr, bool set_up = true) {
  s.chip = sim::SimAtecc608(77U);
  if (set_up) sim::sim_provision(s.chip, other_secret().data());
  if (words == nullptr) return s;
  Key k(s);
  CHECK(k.limit.adopt(owner_root(*words).data()) == knd::hal::SeStatus::kOk);
  return k.save();
}
// The image that gets restored: a vault of another Key, with its own words.
inline Image other_image() {
  Key k(fresh_state(2U));
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.provision(kPin, kOtherWords) == Status::kOk);
  CHECK(k.session.write_entry(0, entry("bank", "restored")) == Status::kOk);
  return image_of(k, kOtherWords, "restored");
}
// What RestoreReceiver does while the image comes in.
inline void stage(Key& k, const Image& im) {
  const Bytes blank(2048U, 0xFFU);
  for (std::uint32_t p = 1; p < 32U; ++p) {
    CHECK(k.store.stage_page(p, p == 1U ? im.page1.data() : blank.data()) == Status::kOk);
  }
}

// ------------------------------------------------------------------ the owner
struct Owner {
  std::vector<Pin> pins;     // the PIN he means, then the one it may still be
  std::vector<Key32> words;  // every set of 24 words he has on paper
  const Image* image = nullptr;  // the Restore he was doing
  bool new_chip = false;  // he put another chip in (with_other_chip), so his PIN may be wrong now
  Key32 secret() const { return new_chip ? other_secret() : chip_secret(); }
};

// "NEW CHIP?" YES, with the words of the chip's old vault if it has one, and
// the new PIN that the Key asks for after that.
inline bool takes_new_chip(Key& k, const Owner& o) {
  Status st = Status::kOk;
  if (k.session.chip_changed()) st = k.session.accept_chip();
  if (st == Status::kChipBound) {
    for (const Key32& w : o.words) {
      if (k.session.release_chip(w.data()) == Status::kOk) break;
    }
    st = k.session.accept_chip();
  }
  return st == Status::kOk && !k.session.chip_changed() && k.change_pin(kNewPin) == Status::kOk;
}

// Follows the screens after power is back. Says what he needed:
//   'p' his PIN, 'w' the words of the vault he has, 'n' nothing (no vault left,
//   the chip is free), 'o' no vault left, and the words the chip still wants.
//   0 = stuck.
inline char get_going(const State& s, const Owner& o, bool knows_pin) {
  Key k(s);
  (void)k.boot();
  char needed = 0;
  Key32 words = kFreshWords;
  Pin pin = kNewPin;
  if (k.store.provisioned()) {
    Status st = Status::kWrongPin;
    if (knows_pin) {
      for (const Pin& p : o.pins) {
        st = k.unlock(p);
        if (st != Status::kWrongPin) break;
      }
      if (st == Status::kOk) needed = 'p';
      if (st == Status::kWrongPin && !o.new_chip) return 0;  // neither PIN: that vault isn't his
    }
    if (needed == 0) {
      for (const Key32& w : o.words) {
        if (k.session.unlock_with_backup_key(w.data()) == Status::kOk) needed = 'w';
        if (needed != 0) break;
      }
      if (needed == 0 || (o.new_chip && !takes_new_chip(k, o))) return 0;
    }
    if (!k.session.unlocked() || !k.session.limit_refilled()) return 0;
    if (has_entries(k.flash.mem) && !entry_is(k, 0, "old-vault") && !entry_is(k, 0, "restored")) return 0;
    // Whose vault is it? The words say so, whatever opened it.
    Key32 mvk;
    const Header h = headers_in(k.flash.mem).at(0);
    const auto own = std::find_if(o.words.begin(), o.words.end(),
                                  [&](const Key32& w) { return h.opens_with_words(w, mvk); });
    if (own == o.words.end()) return 0;
    words = *own;
    for (const Pin& p : o.pins) {
      if (h.opens_with(hmac(o.secret(), bind_message(h.stretch(p))), h.stretch(p), mvk)) pin = p;
    }
  } else {
    // NEW VAULT, and "OLD VAULT: 24 WORDS" if the chip isn't free.
    needed = 'n';
    if (k.session.chip_free_for(nullptr) == Status::kChipBound) {
      needed = 'o';
      for (const Key32& w : o.words) {
        if (k.session.release_chip(w.data()) == Status::kOk) break;
      }
    }
    if (k.session.chip_free_for(nullptr) != Status::kOk) return 0;
    if (k.provision(pin, words) != Status::kOk) return 0;
  }
  if (!chip_is_good(k.chip, words)) return 0;
  // And from now on it is an ordinary Key.
  if (k.boot() != Status::kOk || k.unlock(kWrongPin) != Status::kWrongPin || k.unlock(pin) != Status::kOk) return 0;
  return chip_is_good(k.chip, words) ? needed : '\0';
}

using Step = std::function<void(Key&)>;
using Op = std::function<Status(Key&)>;

// The start of most tests: the Key is on, or on and open.
inline void boot(Key& k) { (void)k.boot(); }
inline void open(Key& k) {
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kPin) == Status::kOk);
}
}  // namespace pin_stack::owner
