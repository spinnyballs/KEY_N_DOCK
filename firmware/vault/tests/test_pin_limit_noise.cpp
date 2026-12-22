// The whole PIN try limit (pin_stack.hpp) when the hardware misbehaves without a
// power cut: noise on every single transfer, a bad joint, a reset of the STM32
// alone, a flash that gives up, and a chip that the display woke.

#include "pin_owner.hpp"

using namespace pin_stack;
using namespace pin_stack::owner;

namespace {
using Noise = KeyBus::Noise;
struct Bug {
  const char* name;
  Noise noise;      // kNone: the fault injection of SimAteccBus instead
  bool drop;
};
constexpr Bug kBugs[] = {
    {"answer damaged", Noise::kNone, false},     {"answer never read", Noise::kNone, true},
    {"write lost", Noise::kLoseWrite, false},    {"write damaged", Noise::kFlipWrite, false},
    {"read lost", Noise::kLoseRead, false},      {"read damaged", Noise::kFlipRead, false},
    {"chip reset", Noise::kChipReset, false},
};
bool on_writes(Noise n) { return n != Noise::kNone && n != Noise::kLoseRead && n != Noise::kFlipRead; }
void arm(Key& k, const Bug& b, long n) {
  k.bus.noise = b.noise;
  if (on_writes(b.noise)) k.bus.noise_at = k.bus.writes + n;
  if (b.noise == Noise::kLoseRead || b.noise == Noise::kFlipRead) k.bus.noise_at = k.bus.reads + n;
  if (b.noise == Noise::kNone) {
    (b.drop ? k.wire.drop_read_at : k.wire.corrupt_read_at) = static_cast<int>(k.wire.commands + n);
  }
}
void disarm(Key& k) {
  k.bus.noise = Noise::kNone;
  k.bus.noise_at = -1;
  k.wire.drop_read_at = -1;
  k.wire.corrupt_read_at = -1;
}
bool fired(const Key& k, const Bug& b, long n, long writes, long reads, long commands) {
  if (on_writes(b.noise)) return k.bus.writes > writes + n;
  if (b.noise == Noise::kLoseRead || b.noise == Noise::kFlipRead) return k.bus.reads > reads + n;
  return k.wire.commands > commands + n;
}

// `op` with one fault at every single transfer. It works, or it fails with an
// error of the chip and `again` works; `binds` = tries it may use.
void one_fault_everywhere(const char* name, const State& base, const Step& prepare, const Op& op, int binds,
                          const std::function<bool(Key&, Status)>& after) {
  int points = 0, failed = 0;
  for (const Bug& b : kBugs) {
    for (long n = 0; n < 2000; ++n) {
      Key k(base);
      prepare(k);
      k.bus.hmac_starts = 0;
      const long w = k.bus.writes, r = k.bus.reads, c = k.wire.commands;
      arm(k, b, n);
      const Status st = op(k);
      if (!fired(k, b, n, w, r, c)) break;
      disarm(k);
      ++points;
      if (st != Status::kOk && st != Status::kWiped) ++failed;
      const int before = check::failures();
      CHECK(k.bus.hmac_starts <= binds);  // the start costs a try, so it is never sent twice
      CHECK(guesses_left(k.chip) <= 41U);
      // One fault is what the retries are for: the vault opened, so the tries are back too.
      if (st == Status::kOk && k.session.unlocked()) CHECK(k.session.limit_refilled());
      if (k.chip.awake()) {  // the fault hit the sleep command: the chip's own watchdog does it
        k.wire.delay_us(1300000U);
        CHECK(!k.chip.awake());
      }
      CHECK(after(k, st));
      if (check::failures() != before) {
        std::printf("    %s, %s at %ld: status %d, %d starts, %d strikes\n", name, b.name, n, static_cast<int>(st),
                    k.bus.hmac_starts, static_cast<int>(k.strikes.outstanding()));
        break;
      }
    }
  }
  std::printf("  %-26s %5d faults, %d failed cleanly\n", name, points, failed);
  CHECK(points > 20);
}

void noise_on_the_bus() {
  std::printf("  one fault on every transfer\n");
  const State vault = vault_state();
  const Image other = other_image();
  const Key32 in = pattern(0x31, 3), right = hmac(chip_secret(), bind_message(in));
  Key32 out{};
  std::uint32_t count = 0;
  one_fault_everywhere("bind", vault,
                       [&](Key& k) {
                         boot(k);
                         count = k.count();
                       },
                       [&](Key& k) {
                         out.fill(0xEEU);
                         return k.limit.bind(in.data(), out.data()) ? Status::kOk : Status::kBinderError;
                       },
                       1,
                       [&](Key& k, Status st) {
                         const bool clean = st == Status::kOk ? out == right : out == Key32{};
                         return clean && k.count() <= count + 1U && (st != Status::kOk || k.count() == count + 1U) &&
                                k.limit.bind(in.data(), out.data()) && out == right;
                       });
  one_fault_everywhere("unlock", vault, boot, [](Key& k) { return k.unlock(kPin); }, 1, [](Key& k, Status st) {
    // Without an answer the PIN wasn't tried: no strike, and the next go is good.
    if (st != Status::kOk && (st != Status::kBinderError || k.strikes.outstanding() != 0U)) return false;
    if (st != Status::kOk && (k.unlock(kPin) != Status::kOk || !k.session.limit_refilled())) return false;
    return entry_is(k, 0, "old-vault") && chip_is_good(k.chip, kWords);
  });
  one_fault_everywhere("wrong PIN", vault, boot, [](Key& k) { return k.unlock(kWrongPin); }, 1,
                       [](Key& k, Status st) {
                         const std::uint32_t strikes = st == Status::kWrongPin ? 1U : 0U;
                         return (st == Status::kWrongPin || st == Status::kBinderError) &&
                                k.strikes.outstanding() == strikes && k.unlock(kPin) == Status::kOk &&
                                chip_is_good(k.chip, kWords);
                       });
  one_fault_everywhere("unlock with words", vault, boot,
                       [](Key& k) { return k.session.unlock_with_backup_key(kWords.data()); }, 0,
                       [](Key& k, Status st) {
                         return st == Status::kOk && entry_is(k, 0, "old-vault") && chip_is_good(k.chip, kWords);
                       });
  one_fault_everywhere("change PIN", vault, open, [](Key& k) { return k.change_pin(kNewPin); }, 1,
                       [](Key& k, Status st) {
                         if (st != Status::kOk && st != Status::kBinderError) return false;
                         const Status old_pin = k.unlock(kPin);
                         if (old_pin != (st == Status::kOk ? Status::kWrongPin : Status::kOk)) return false;
                         if (old_pin == Status::kOk && k.change_pin(kNewPin) != Status::kOk) return false;
                         return k.unlock(kNewPin) == Status::kOk && entry_is(k, 0, "old-vault") &&
                                chip_is_good(k.chip, kWords);
                       });
  one_fault_everywhere("accept a new chip", with_other_chip(vault),
                       [](Key& k) {
                         boot(k);
                         CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
                       },
                       [](Key& k) { return k.session.accept_chip(); }, 0,
                       [](Key& k, Status st) {
                         if (st != Status::kOk && st != Status::kBinderError) return false;
                         if (k.session.chip_changed() != (st != Status::kOk)) return false;
                         return takes_new_chip(k, Owner{}) && k.unlock(kNewPin) == Status::kOk &&
                                entry_is(k, 0, "old-vault") && chip_is_good(k.chip, kWords);
                       });
  one_fault_everywhere("provision", fresh_state(), boot, [](Key& k) { return k.provision(kPin, kWords); }, 1,
                       [](Key& k, Status st) {
                         if (st == Status::kOk) return chip_is_good(k.chip, kWords) && k.unlock(kPin) == Status::kOk;
                         // No vault, and a chip that needs nobody's words.
                         return st == Status::kBinderError && !k.store.provisioned() &&
                                k.session.chip_free_for(nullptr) == Status::kOk &&
                                k.provision(kNewPin, kOtherWords) == Status::kOk && chip_is_good(k.chip, kOtherWords);
                       });
  one_fault_everywhere("wipe", vault, open, [](Key& k) { return k.session.wipe(); }, 0, [](Key& k, Status st) {
    if (st != Status::kWiped || k.store.provisioned()) return false;
    if (k.session.chip_free_for(nullptr) == Status::kChipBound &&
        k.session.release_chip(kWords.data()) != Status::kOk) {
      return false;
    }
    return k.provision(kNewPin, kOtherWords) == Status::kOk && chip_is_good(k.chip, kOtherWords);
  });
  one_fault_everywhere("Restore over another vault", vault,
                       [&](Key& k) {
                         boot(k);
                         stage(k, other);
                         CHECK(k.session.release_chip(kWords.data()) == Status::kOk);
                       },
                       [&](Key& k) { return finish_restore(k, other, kNewPin); }, 1,
                       [&](Key& k, Status st) {
                         if (st == Status::kOk) {
                           return entry_is(k, 0, "restored") && chip_is_good(k.chip, kOtherWords);
                         }
                         // The old vault is as it was, with its chip; then he tries again.
                         if (st != Status::kBinderError || k.unlock(kPin) != Status::kOk) return false;
                         if (!entry_is(k, 0, "old-vault") || !chip_is_good(k.chip, kWords)) return false;
                         if (k.session.release_chip(kWords.data()) != Status::kOk) return false;
                         return finish_restore(k, other, kNewPin) == Status::kOk && chip_is_good(k.chip, kOtherWords);
                       });
}

// The wire comes off for a moment, at any time during an unlock. Up to 0.2 s
// the firmware itself takes away what a half refill left behind. If it is
// longer, up to 41 tries stay until the next unlock or start.
void loose_wire() {
  const State vault = vault_state();
  int runs = 0, no_refill = 0, over_ten = 0;
  for (const std::uint32_t ms : {30U, 120U, 200U, 1000U}) {
    for (std::uint32_t at = 0; at < 900U; at += 7U) {
      Key k(vault);
      boot(k);
      // Close to the end of a match step, for the longest refill.
      k.chip.nvm.counter[0] = k.match() - 9U;
      k.bus.hmac_starts = 0;
      k.bus.loose_from_us = k.wire.now_us + at * 1000U;
      k.bus.loose_to_us = k.bus.loose_from_us + ms * 1000U;
      const Status st = k.unlock(kPin);
      ++runs;
      CHECK(k.bus.hmac_starts <= 1);
      CHECK(st == Status::kOk || st == Status::kBinderError);
      CHECK_EQ(k.strikes.outstanding(), 0U);
      const std::uint32_t guesses = guesses_left(k.chip);
      CHECK(guesses <= 41U);
      if (ms <= 200U) CHECK(guesses <= 10U);
      no_refill += st == Status::kOk && !k.session.limit_refilled() ? 1 : 0;
      over_ten += guesses > 10U ? 1 : 0;
      k.wire.delay_us(3000000U);
      CHECK(k.unlock(kPin) == Status::kOk);
      CHECK(chip_is_good(k.chip, kWords));
    }
  }
  std::printf("  wire off for 30 to 1000 ms: %d times, %d unlocks without a refill, %d with more than ten guesses\n",
              runs, no_refill, over_ten);
  CHECK(no_refill > 20);
}

// The STM32 resets (its watchdog, a debugger, a dip that only it feels) while
// the chip keeps its power: half a packet in its buffer, awake, busy, or with
// an HMAC under way. The next start must cope with whatever it finds.
void resets_with_a_live_chip() {
  const Image other = other_image();
  struct What {
    const char* name;
    State base;
    Step prepare;
    Op op;
    Owner owner;
  };
  const What ops[] = {
      {"unlock", vault_state(), boot, [](Key& k) { return k.unlock(kPin); },
       Owner{{kPin}, {kWords}, nullptr}},
      {"Restore", vault_state(),
       [&](Key& k) {
         boot(k);
         stage(k, other);
         CHECK(k.session.release_chip(kWords.data()) == Status::kOk);
       },
       [&](Key& k) { return finish_restore(k, other, kNewPin); },
       Owner{{kNewPin, kPin}, {kOtherWords, kWords}, &other}},
  };
  int points = 0;
  for (const What& w : ops) {
    for (const Noise how : {Noise::kResetBefore, Noise::kResetWithin, Noise::kResetAfter}) {
      for (long n = 0; n < 600; ++n) {
        Key k(w.base);
        w.prepare(k);
        k.bus.noise = how;
        k.bus.noise_at = k.bus.writes + n;
        (void)w.op(k);
        if (!k.bus.halted) break;
        ++points;
        k.bus.restart(static_cast<std::uint32_t>(n % 7) * 15000U);  // back after 0 to 90 ms
        k.bus.hmac_starts = 0;
        CHECK(k.session.begin() == Status::kOk);
        CHECK(guesses_left(k.chip) <= 10U || factory_door(k.chip) == Door::kMatch);
        // Straight on, without a power cycle in between.
        Status st = k.unlock(w.owner.pins[0]);
        if (st == Status::kWrongPin && w.owner.pins.size() > 1U) st = k.unlock(w.owner.pins[1]);
        const int before = check::failures();
        CHECK(st == Status::kOk && k.session.limit_refilled());
        CHECK(chip_is_good(k.chip, entry_is(k, 0, "restored") ? kOtherWords : kWords));
        if (check::failures() != before) {
          std::printf("    %s, reset %s write %ld: status %d, count %u, match %u, %u strikes\n", w.name,
                      how == Noise::kResetBefore ? "before" : how == Noise::kResetWithin ? "within" : "after", n,
                      static_cast<int>(st), k.count(), k.match(), k.strikes.outstanding());
        }
      }
    }
  }
  std::printf("  STM32 reset while the chip stays on: %d points\n", points);
  CHECK(points > 300);
}

// The flash gives up at some step and the chip is fine. No vault may be left
// with a chip under the public key.
void broken_flash() {
  const Image other = other_image();
  const State vault = vault_state();
  int points = 0;
  for (int what = 0; what < 3; ++what) {
    for (long n = 0; n < 400; ++n) {
      Key k(vault);
      open(k);
      if (what == 0) {
        stage(k, other);
        CHECK(k.session.release_chip(kWords.data()) == Status::kOk);
      }
      k.bus.own_supply = true;
      k.flash.ops_until_cut = n;
      const Status st = what == 0 ? finish_restore(k, other, kNewPin) : what == 1 ? k.change_pin(kNewPin)
                                                                                  : k.session.wipe();
      if (!k.flash.dead) break;
      ++points;
      CHECK(factory_door(k.chip) == Door::kShut || !has_entries(k.flash.mem));
      CHECK(guesses_left(k.chip) <= 10U);
      CHECK(!k.chip.awake());
      const State left = k.save();
      const char me = get_going(left, Owner{{kNewPin, kPin}, {kOtherWords, kWords}, nullptr}, true);
      CHECK(me != 0);
      if (st != Status::kOk && what == 0) CHECK_EQ(me, 'p');
    }
  }
  std::printf("  flash broken, chip alive: %d points\n", points);
  CHECK(points > 100);
}

// An adapter with a bad joint: every transfer has a chance to go wrong. He
// types the right PIN again and again, and reaches for the words when the Key
// says so. The vault must live through that.
void noisy_unlocks() {
  std::printf("  20 unlocks with the right PIN on a bad joint\n");
  for (const std::uint32_t permille : {5U, 20U, 60U, 150U, 400U}) {
    Key k(vault_state());
    k.bus.permille = permille;
    CHECK(k.boot() == Status::kOk);
    int good = 0, no_answer = 0, words = 0;
    std::uint32_t most_strikes = 0;
    for (int i = 0; i < 20; ++i) {
      const std::uint32_t before = k.count();
      k.bus.hmac_starts = 0;
      const Status st = k.unlock(kPin);
      CHECK(k.bus.hmac_starts <= 1);
      if (st == Status::kOk) {
        ++good;
      } else if (st == Status::kChipLimit) {
        ++words;
        CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
      } else {
        CHECK(st == Status::kBinderError);
        CHECK(k.count() <= before + 1U);
        ++no_answer;
      }
      most_strikes = std::max(most_strikes, k.strikes.outstanding());
      CHECK(k.store.provisioned());
      CHECK(guesses_left(k.chip) <= 41U);
    }
    std::printf("    %4.1f %% of transfers: %d opened, %d without an answer, %d times the words, %u strikes at most\n",
                permille / 10.0, good, no_answer, words, most_strikes);
    CHECK_EQ(most_strikes, 0U);
    // The joint is soldered: all is well at the next unlock.
    k.bus.permille = 0U;
    CHECK(k.boot() == Status::kOk);
    if (k.unlock(kPin) != Status::kOk) CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
    CHECK(entry_is(k, 0, "old-vault"));
    CHECK(chip_is_good(k.chip, kWords));
  }
}

// The OLED shares the bus and its zero bytes are a wake pulse. So the chip can
// be awake already when the firmware wants it, with any part of its watchdog
// time used up and an old answer in its buffer.
void woken_by_the_oled() {
  const State vault = vault_state();
  int runs = 0;
  for (std::uint32_t used = 0; used <= 720000U; used += 7000U) {
    Key k(vault);
    CHECK(k.boot() == Status::kOk);
    const std::uint8_t zero = 0U;
    (void)k.wire.write(0x00U, &zero, 1U);
    k.wire.delay_us(used);
    const std::uint32_t before = k.count();
    CHECK(k.unlock(kPin) == Status::kOk);
    CHECK(chip_is_good(k.chip, kWords));
    CHECK_EQ(k.count(), count_after_refill(before + 1U));
    ++runs;
  }
  std::printf("  chip woken by the display before an unlock: %d different times\n", runs);
}
}  // namespace

int main() {
  noise_on_the_bus();
  noisy_unlocks();
  loose_wire();
  resets_with_a_live_chip();
  broken_flash();
  woken_by_the_oled();
  return check::finish("vault_test_pin_limit_noise");
}
