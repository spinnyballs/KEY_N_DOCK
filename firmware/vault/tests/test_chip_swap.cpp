// A swapped PIN chip, on the whole stack of pin_stack.hpp. The attack: somebody
// puts an ATECC608B into the Key whose slot 2 secret he chose himself. The PIN
// stops working, the owner types his 24 words, and a Key that takes over the
// new chip by itself makes him choose a PIN that the attacker can then work out
// from a flash dump. So the vault knows its chip (cm_link), and no PIN goes to
// another one before the owner said so (VaultSession::accept_chip).

#include "pin_owner.hpp"

using namespace pin_stack;
using namespace pin_stack::owner;
using knd::hal::SeStatus;
using knd::vault::KeyBlock;

namespace {
bool same_chip(const sim::SimAtecc608& a, const sim::SimAtecc608& b) {
  return std::memcmp(a.nvm.config, b.nvm.config, sizeof(a.nvm.config)) == 0 &&
         std::memcmp(a.nvm.data, b.nvm.data, sizeof(a.nvm.data)) == 0 &&
         std::memcmp(a.nvm.counter, b.nvm.counter, sizeof(a.nvm.counter)) == 0;
}

// What the attack is about: with his secret, does this PIN open a flash dump?
bool thief_can_check(const Key& k, const Pin& pin) {
  for (const Header& h : headers_in(k.flash.mem)) {
    const Key32 s = h.stretch(pin);
    Key32 mvk;
    if (h.opens_with(hmac(other_secret(), bind_message(s)), s, mvk)) return true;
  }
  return false;
}

Status words(Key& k) { return k.session.unlock_with_backup_key(kWords.data()); }

// Is the owner root anywhere in the session's RAM?
bool root_in_ram(const knd::vault::VaultSession& s) {
  const Key32 root = owner_root(kWords);
  const auto* p = reinterpret_cast<const std::uint8_t*>(&s);
  return std::search(p, p + sizeof(s), root.begin(), root.begin() + 24) != p + sizeof(s);
}

// The question behind all of this. It needs no secret and costs no try.
void serial_number() {
  Key k(vault_state(3));
  const sim::SimAtecc608 chip = k.chip;
  const Bytes want = serial_of(k.chip);
  std::uint8_t sn[9] = {};
  CHECK(k.limit.serial_number(sn));
  CHECK_MEM(sn, want.data(), 9);
  CHECK(same_chip(k.chip, chip) && !k.chip.awake());
  // One lost or damaged transfer is not the end of it.
  int faults = 0;
  for (const auto noise : {KeyBus::Noise::kLoseWrite, KeyBus::Noise::kFlipWrite, KeyBus::Noise::kLoseRead,
                           KeyBus::Noise::kFlipRead}) {
    const bool read = noise == KeyBus::Noise::kLoseRead || noise == KeyBus::Noise::kFlipRead;
    for (long n = 0; n < 100; ++n) {
      Key f(k.save());
      f.bus.noise = noise;
      f.bus.noise_at = n;
      std::memset(sn, 0, sizeof(sn));
      CHECK(f.limit.serial_number(sn));
      CHECK_MEM(sn, want.data(), 9);
      if ((read ? f.bus.reads : f.bus.writes) <= n) break;
      ++faults;
    }
  }
  CHECK(faults > 8);
  k.bus.loose_to_us = ~0ULL;
  CHECK(!k.limit.serial_number(sn));
}

// Open, all well, and nothing to ask.
void check_own_chip(const Key& k) {
  CHECK(k.session.unlocked() && k.session.limit_refilled());
  CHECK(!k.session.chip_changed());
  CHECK(chip_is_good(k.chip, kWords));
}

void swapped_chip_waits_for_the_owner() {
  Key k(with_other_chip(vault_state()));
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kPin) == Status::kWrongPin);
  k.boot();
  k.bus.hmac_starts = 0;
  CHECK(words(k) == Status::kOk);  // the vault opens in any case, and the strike is gone
  CHECK_EQ(k.strikes.outstanding(), 0U);
  const sim::SimAtecc608 chip = k.chip;
  const Bytes flash = k.flash.mem;
  CHECK(k.session.unlocked() && entry_is(k, 0, "old-vault"));
  CHECK(k.session.chip_changed());
  CHECK(!k.session.limit_refilled());
  // Whatever is called now: no PIN goes to this chip, and it gets no owner.
  for (int i = 0; i < 3; ++i) {
    CHECK(k.change_pin(kNewPin) == Status::kChipChanged);
    CHECK(k.session.chip_changed() && k.session.unlocked());
    CHECK(words(k) == Status::kOk);
  }
  CHECK_EQ(k.bus.hmac_starts, 0);
  CHECK(same_chip(k.chip, chip));
  CHECK(k.flash.mem == flash);
  CHECK(!thief_can_check(k, kPin) && !thief_can_check(k, kNewPin));
  // The owner says no. Nobody can say yes later without the words.
  k.session.lock();
  CHECK(!k.session.chip_changed());
  CHECK(k.session.accept_chip() == Status::kLocked);
  CHECK(same_chip(k.chip, chip) && k.flash.mem == flash);

  // The next time he says yes: it is his chip from here on.
  CHECK(words(k) == Status::kOk);
  CHECK(k.session.chip_changed());
  CHECK(k.session.accept_chip() == Status::kOk);
  check_own_chip(k);
  CHECK_EQ(k.bus.hmac_starts, 0);
  CHECK(k.change_pin(kNewPin) == Status::kOk);
  check_own_chip(k);
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kWrongPin) == Status::kWrongPin);
  CHECK(k.unlock(kNewPin) == Status::kOk);
  check_own_chip(k);
  CHECK(words(k) == Status::kOk);
  check_own_chip(k);
  // The old chip back in its place is now the one that isn't known.
  State back = k.save();
  back.chip = vault_state().chip;
  Key o(back);
  CHECK(o.boot() == Status::kOk);
  CHECK(words(o) == Status::kOk);
  CHECK(o.session.chip_changed() && !o.session.limit_refilled());
}

// A loose or a clever chip says nothing while the words are typed, and
// answers when the new PIN comes.
void silent_until_the_new_pin() {
  for (const bool swapped : {true, false}) {
    Key k(swapped ? with_other_chip(vault_state()) : vault_state());
    CHECK(k.boot() == Status::kOk);
    const sim::SimAtecc608 chip = k.chip;
    k.bus.hmac_starts = 0;
    k.bus.loose_to_us = ~0ULL;
    CHECK(words(k) == Status::kOk);
    CHECK(k.session.unlocked() && !k.session.limit_refilled());
    CHECK(!k.session.chip_changed());  // no chip, no question
    CHECK(k.change_pin(kNewPin) == Status::kBinderError);
    CHECK(k.session.accept_chip() == Status::kBinderError);
    k.bus.loose_to_us = 0;
    if (!swapped) {
      CHECK(k.change_pin(kNewPin) == Status::kOk);
      check_own_chip(k);
      continue;
    }
    const Bytes flash = k.flash.mem;
    CHECK(k.change_pin(kNewPin) == Status::kChipChanged);
    CHECK(k.session.chip_changed());
    CHECK_EQ(k.bus.hmac_starts, 0);
    CHECK(same_chip(k.chip, chip) && k.flash.mem == flash);
    CHECK(k.session.accept_chip() == Status::kOk);
    CHECK(k.change_pin(kNewPin) == Status::kOk);
    check_own_chip(k);
  }
}

// A swap behind an open vault: the PIN opened it, so there is no root to take
// the chip over with.
void swapped_while_open() {
  Key k(vault_state());
  open(k);
  k.chip = with_other_chip(vault_state()).chip;
  k.bus.hmac_starts = 0;
  const Bytes flash = k.flash.mem;
  CHECK(k.change_pin(kNewPin) == Status::kChipChanged);
  CHECK(!k.session.limit_refilled());
  CHECK(k.session.accept_chip() == Status::kLocked);
  CHECK_EQ(k.bus.hmac_starts, 0);
  // A wipe does not hand over a chip that isn't this vault's.
  const sim::SimAtecc608 chip = k.chip;
  CHECK(k.flash.mem == flash);
  CHECK(k.session.wipe() == Status::kWiped);
  CHECK(same_chip(k.chip, chip));
}

void own_chip_never_asks() {
  Key k(vault_state(3));
  CHECK(k.boot() == Status::kOk);
  const std::uint32_t gen = k.store.header().generation;
  for (int i = 0; i < 3; ++i) {
    CHECK(words(k) == Status::kOk);
    check_own_chip(k);
  }
  CHECK_EQ(k.store.header().generation, gen);  // nothing to repair, so nothing written
  CHECK(k.change_pin(kNewPin) == Status::kOk);
  CHECK(k.boot() == Status::kOk);
  CHECK(words(k) == Status::kOk);
  check_own_chip(k);
  // The PIN is no yes, not even right after the words.
  CHECK(k.unlock(kNewPin) == Status::kOk);
  CHECK(k.session.accept_chip() == Status::kLocked);
  check_own_chip(k);
  // Out of tries.
  k.session.lock();
  k.chip.nvm.counter[0] = k.match();
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kNewPin) == Status::kChipLimit);
  CHECK(words(k) == Status::kOk);
  check_own_chip(k);
  // A hand-over that was cut short leaves the right chip without an owner.
  for (const bool by_pin : {true, false}) {
    k.session.lock();
    CHECK(k.limit.release(owner_root(kWords).data()) == SeStatus::kOk);
    CHECK((by_pin ? k.unlock(kNewPin) : words(k)) == Status::kOk);
    check_own_chip(k);
  }
  // A Restore writes the link for the chip it finds.
  const Image im = image_of(k, kWords, "old-vault");
  Key r(with_other_chip(vault_state()));
  CHECK(r.boot() == Status::kOk);
  stage(r, im);
  CHECK(finish_restore(r, im, kPin) == Status::kOk);
  check_own_chip(r);
  CHECK(words(r) == Status::kOk);
  check_own_chip(r);
  CHECK(r.unlock(kPin) == Status::kOk);
  check_own_chip(r);
}

// Every byte of the link, two ways each. The chip is free, so that any
// adopt(), right root or wrong, would leave its mark on it.
void damaged_link() {
  Key k(vault_state());
  open(k);
  const KeyBlock good = k.store.header().keys;
  CHECK(k.session.wipe() == Status::kWiped);  // hands the chip back
  const State free_chip = k.save();
  const State vault = vault_state();
  const Bytes sn = serial_of(free_chip.chip);
  for (std::size_t at = 0; at <= sizeof(good.cm_link); ++at) {
    for (const unsigned flip : {0x01U, 0x80U}) {
      State s = vault;
      s.chip = free_chip.chip;
      Key d(s);
      CHECK(d.boot() == Status::kOk);
      KeyBlock kb = d.store.header().keys;
      if (at < sizeof(kb.cm_link)) kb.cm_link[at] = static_cast<std::uint8_t>(kb.cm_link[at] ^ flip);
      else std::memset(kb.cm_link, 0, sizeof(kb.cm_link));  // a vault from before the try limit
      CHECK(d.store.update_keys(kb) == Status::kOk);
      CHECK(d.unlock(kPin) == Status::kOk);  // the PIN is fine, and this chip has its secret
      CHECK(!d.session.limit_refilled());
      CHECK(!d.session.chip_changed());
      CHECK_EQ(d.session.tries_left(), 9U);
      CHECK(d.change_pin(kNewPin) == Status::kChipChanged);
      CHECK(!d.session.limit_refilled());
      CHECK(words(d) == Status::kOk);
      CHECK(d.session.chip_changed() && !d.session.limit_refilled());
      CHECK_EQ(d.session.tries_left(), 9U);
      CHECK(slot_is(d.chip, 4, factory_key(sn)) && slot_is(d.chip, 5, factory_key(sn)));
      CHECK(d.session.accept_chip() == Status::kOk);
      check_own_chip(d);
      // The Key can't tell that this is still the chip of his PIN.
      CHECK(d.unlock(kPin) == Status::kNoPin);
      CHECK(words(d) == Status::kOk && d.change_pin(kNewPin) == Status::kOk);
      CHECK(d.unlock(kNewPin) == Status::kOk);
      check_own_chip(d);
    }
  }
}

// YES doesn't always work. Each time the vault stays open and as it was.
void chips_that_cannot_be_taken() {
  const auto refused = [](Key& k, Status want) {
    const sim::SimAtecc608 chip = k.chip;
    const Bytes flash = k.flash.mem;
    CHECK(k.session.accept_chip() == want);
    CHECK(k.session.chip_changed() && k.session.unlocked() && !k.session.limit_refilled());
    CHECK(k.flash.mem == flash);
    CHECK(k.change_pin(kNewPin) == Status::kChipChanged);
    return same_chip(k.chip, chip);
  };
  Key blank(with_other_chip(vault_state(), nullptr, false));
  CHECK(blank.boot() == Status::kOk && words(blank) == Status::kOk);
  CHECK(refused(blank, Status::kChipSetup));

  Key low(with_other_chip(vault_state()));
  CHECK(low.boot() == Status::kOk && words(low) == Status::kOk);
  low.batt.mv = 1000;
  CHECK(refused(low, Status::kLowBattery));  // before the chip changes hands
  low.batt.mv = 1300;
  CHECK(low.session.accept_chip() == Status::kOk);
  check_own_chip(low);

  // The chip of another vault: its words free it, right away.
  Key k(with_other_chip(vault_state(), &kOtherWords));
  CHECK(k.boot() == Status::kOk && words(k) == Status::kOk);
  CHECK(refused(k, Status::kChipBound));
  CHECK(k.session.release_chip(kFreshWords.data()) == Status::kAuthFailed);
  CHECK(k.session.release_chip(kWords.data()) == Status::kAuthFailed);
  CHECK(refused(k, Status::kChipBound));
  CHECK(k.session.release_chip(kOtherWords.data()) == Status::kOk);
  CHECK(k.session.unlocked() && k.session.chip_changed());
  CHECK(k.session.accept_chip() == Status::kOk);
  check_own_chip(k);
  // The chip of a vault that is here is never freed like that.
  CHECK(k.session.release_chip(kWords.data()) == Status::kOk);
  CHECK(chip_is_good(k.chip, kWords));
}

// The vault's own chip was in another Key for a while, and that Key's vault has
// it now. The link fits, but no refill ever works again.
void own_chip_with_another_owner() {
  State s = vault_state();
  {
    Key other(s);
    CHECK(other.limit.release(owner_root(kWords).data()) == SeStatus::kOk);
    CHECK(other.limit.adopt(owner_root(kOtherWords).data()) == SeStatus::kOk);
    s = other.save();
  }
  Key k(s);
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kPin) == Status::kOk);  // the secret in slot 2 is the same
  CHECK(!k.session.limit_refilled());
  k.bus.hmac_starts = 0;
  CHECK(k.change_pin(kNewPin) == Status::kChipChanged);  // it would work ten times and no more
  CHECK(words(k) == Status::kOk);
  CHECK(k.session.chip_changed() && !k.session.limit_refilled());
  for (int i = 0; i < 3; ++i) CHECK(k.change_pin(kNewPin) == Status::kChipChanged);
  CHECK(k.session.chip_changed() && k.session.unlocked());
  CHECK_EQ(k.bus.hmac_starts, 0);
  CHECK(slot_is(k.chip, 4, owner_key(kOtherWords, serial_of(k.chip))));
  // The way out is the same as for any other chip.
  CHECK(k.session.accept_chip() == Status::kChipBound);
  CHECK(k.session.release_chip(kOtherWords.data()) == Status::kOk);
  CHECK(k.session.accept_chip() == Status::kOk);
  check_own_chip(k);
  CHECK(k.change_pin(kNewPin) == Status::kOk);
  CHECK(k.unlock(kNewPin) == Status::kOk);
  check_own_chip(k);
  // Silent while the words are typed: found out when the new PIN comes.
  Key late(s);
  CHECK(late.boot() == Status::kOk);
  late.bus.loose_to_us = ~0ULL;
  CHECK(words(late) == Status::kOk && !late.session.chip_changed());
  late.bus.loose_to_us = 0;
  late.bus.hmac_starts = 0;
  CHECK(late.change_pin(kNewPin) == Status::kChipChanged);
  CHECK(late.session.chip_changed());
  CHECK_EQ(late.bus.hmac_starts, 0);
}

// YES ends the old PIN: it was made with the old chip. Until there is a new one
// no PIN is tried, so nobody wipes his vault with a PIN that was right before.
void no_pin_after_yes() {
  Key k(with_other_chip(vault_state(3)));
  CHECK(k.boot() == Status::kOk && k.session.has_pin());
  const Bytes old_wrap = headers_in(k.flash.mem).at(0).pin_wrap();
  CHECK(words(k) == Status::kOk);
  CHECK(k.session.has_pin());  // not before he has said so
  CHECK(k.session.accept_chip() == Status::kOk);
  CHECK(!k.session.has_pin());
  // A flash dump doesn't have it either.
  CHECK(std::search(k.flash.mem.begin(), k.flash.mem.end(), old_wrap.begin(), old_wrap.end()) == k.flash.mem.end());
  CHECK(k.boot() == Status::kOk && !k.session.has_pin());
  const Bytes flash = k.flash.mem;
  const std::uint32_t count = k.count();
  const long writes = k.bus.writes;
  for (int i = 0; i < 25; ++i) CHECK(k.unlock(i % 2 == 0 ? kPin : kWrongPin) == Status::kNoPin);
  CHECK(!k.session.unlocked());
  CHECK_EQ(k.bus.writes, writes);  // the chip wasn't even asked
  CHECK(k.count() == count && k.flash.mem == flash);
  CHECK_EQ(k.strikes.outstanding(), 0U);
  CHECK(words(k) == Status::kOk && entry_is(k, 0, "old-vault"));
  CHECK(!k.session.chip_changed());
  CHECK(k.change_pin(kNewPin) == Status::kOk);
  CHECK(k.session.has_pin());
  CHECK(k.unlock(kPin) == Status::kWrongPin);
  CHECK(k.unlock(kNewPin) == Status::kOk);
  check_own_chip(k);
  // A Restore and a new vault bring a PIN of their own.
  CHECK(words(k) == Status::kOk);
  const Image im = image_of(k, kWords, "old-vault");
  Key r(with_other_chip(vault_state()));
  CHECK(r.boot() == Status::kOk && words(r) == Status::kOk);
  CHECK(r.session.accept_chip() == Status::kOk && !r.session.has_pin());
  stage(r, im);
  CHECK(finish_restore(r, im, kPin) == Status::kOk && r.session.has_pin());
  CHECK(r.unlock(kPin) == Status::kOk);
}

// Somebody who can switch the bus between two chips puts his own there while
// the PIN is worked out.
class Switch final : public knd::hal::IHardwareBinder {
 public:
  Switch(knd::vault::AteccLimit& own, knd::vault::AteccLimit& other) : own_(own), other_(other) {}
  long at = -1;   // the other chip from this call on
  long calls = 0;
  bool gone = false;  // nothing at all instead of the other chip
  bool bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept override { return ok() && now().bind(in, out); }
  bool tries_left(std::uint32_t& n) noexcept override { return ok() && now().tries_left(n); }
  SeStatus settle() noexcept override { return ok() ? now().settle() : SeStatus::kNoAnswer; }
  SeStatus check_setup() noexcept override { return ok() ? now().check_setup() : SeStatus::kNoAnswer; }
  bool serial_number(std::uint8_t sn[9]) noexcept override { return ok() && now().serial_number(sn); }
  SeStatus refill(const std::uint8_t* r) noexcept override { return ok() ? now().refill(r) : SeStatus::kNoAnswer; }
  SeStatus adopt(const std::uint8_t r[32]) noexcept override { return ok() ? now().adopt(r) : SeStatus::kNoAnswer; }
  SeStatus release(const std::uint8_t r[32]) noexcept override { return ok() ? now().release(r) : SeStatus::kNoAnswer; }

 private:
  bool switched() const { return at >= 0 && calls > at; }
  bool ok() { ++calls; return !(gone && switched()); }
  knd::vault::AteccLimit& now() { return switched() ? other_ : own_; }
  knd::vault::AteccLimit &own_, &other_;
};

void swapped_inside_change_pin() {
  const State vault = vault_state(), foreign = with_other_chip(vault);
  int refused = 0, late = 0;
  for (const bool gone : {false, true}) {
    for (long at = 0; at < 20; ++at) {
      Key k(vault), thief(foreign);
      CHECK(k.boot() == Status::kOk);
      Switch sw(k.limit, thief.limit);
      knd::vault::VaultSession s{k.store, k.strikes, k.trng, sw};
      CHECK(s.unlock_with_backup_key(kWords.data()) == Status::kOk);
      const sim::SimAtecc608 chip = thief.chip;
      const Bytes flash = k.flash.mem;
      sw.calls = 0;
      sw.at = at;
      sw.gone = gone;
      const Status st = s.change_pin(kNewPin.data(), kNewPin.size());
      if (sw.calls <= at) break;
      CHECK(s.unlocked());
      CHECK(!thief_can_check(k, kNewPin));
      if (st == Status::kOk) {
        // Only the refill at the end met the other chip. That one gets no PIN.
        CHECK(!s.chip_changed());
        ++late;
      } else {
        CHECK(st == (gone ? Status::kBinderError : Status::kChipChanged));
        CHECK_EQ(s.chip_changed(), !gone);
        CHECK(k.flash.mem == flash);  // the old PIN stays
        CHECK(slot_is(thief.chip, 4, factory_key(serial_of(chip))));  // and nobody took the other chip over
        ++refused;
      }
      sw.at = -1;
      sw.gone = false;
      CHECK(s.unlock_with_backup_key(kWords.data()) == Status::kOk);
      CHECK(s.change_pin(kNewPin.data(), kNewPin.size()) == Status::kOk);
      CHECK(s.unlock(kNewPin.data(), kNewPin.size()) == Status::kOk && s.limit_refilled());
    }
  }
  CHECK(refused >= 8 && late >= 2);
}

// The owner root is worth as much as the chip's try limit.
void root_leaves_the_ram() {
  Key k(with_other_chip(vault_state()));
  CHECK(k.boot() == Status::kOk);
  CHECK(!root_in_ram(k.session));
  CHECK(words(k) == Status::kOk);
  CHECK(root_in_ram(k.session));  // for accept_chip()
  k.session.lock();
  CHECK(!root_in_ram(k.session));
  CHECK(words(k) == Status::kOk && k.session.accept_chip() == Status::kOk);
  CHECK(root_in_ram(k.session));
  k.batt.mv = 1000;
  CHECK(k.change_pin(kNewPin) == Status::kLowBattery);
  CHECK(root_in_ram(k.session));  // the next try may need it
  k.batt.mv = 1300;
  CHECK(k.change_pin(kNewPin) == Status::kOk);
  CHECK(k.session.unlocked() && !root_in_ram(k.session));  // nothing left to use it for
  CHECK(k.session.accept_chip() == Status::kLocked);
  CHECK(words(k) == Status::kOk && root_in_ram(k.session));
  CHECK(k.session.wipe() == Status::kWiped);
  CHECK(!root_in_ram(k.session));
}

// Whose words does the chip want after WIPE ALL? KEEP WORDS must be about the
// words of the vault that is gone.
void wipe_with_another_chip() {
  // It belongs to another vault.
  Key k(with_other_chip(vault_state(), &kOtherWords));
  CHECK(k.boot() == Status::kOk && words(k) == Status::kOk);
  CHECK(k.session.wipe() == Status::kWiped);
  CHECK(k.session.wiped_with_foreign_chip());
  CHECK(chip_is_good(k.chip, kOtherWords));
  // The right one, but another vault took it over.
  State s = vault_state();
  {
    Key other(s);
    CHECK(other.limit.release(owner_root(kWords).data()) == SeStatus::kOk);
    CHECK(other.limit.adopt(owner_root(kOtherWords).data()) == SeStatus::kOk);
    s = other.save();
  }
  for (const bool by_pin : {true, false}) {
    Key o(s);
    CHECK(o.boot() == Status::kOk && (by_pin ? o.unlock(kPin) : words(o)) == Status::kOk);
    CHECK(o.session.wipe() == Status::kWiped && o.session.wiped_with_foreign_chip());
  }
  // The right one with a damaged link: his words free it, and they are here.
  Key d(vault_state());
  CHECK(d.boot() == Status::kOk);
  KeyBlock kb = d.store.header().keys;
  kb.cm_link[9] = static_cast<std::uint8_t>(kb.cm_link[9] ^ 1U);
  CHECK(d.store.update_keys(kb) == Status::kOk);
  const State damaged = d.save();
  CHECK(words(d) == Status::kOk && d.session.chip_changed());
  CHECK(d.session.wipe() == Status::kWiped && !d.session.wiped_with_foreign_chip());
  CHECK(d.session.chip_free_for(nullptr) == Status::kOk);
  // Silent, or opened with the PIN: nobody knows, so his words may be needed.
  for (const bool by_pin : {true, false}) {
    Key q(damaged);
    CHECK(q.boot() == Status::kOk && (by_pin ? q.unlock(kPin) : words(q)) == Status::kOk);
    if (!by_pin) q.bus.loose_to_us = ~0ULL;
    CHECK(q.session.wipe() == Status::kWiped && !q.session.wiped_with_foreign_chip());
    q.bus.loose_to_us = 0;
    CHECK(q.session.chip_free_for(nullptr) == Status::kChipBound);
    CHECK(q.session.release_chip(kWords.data()) == Status::kOk);
  }
  // The answer is about the last wipe only.
  CHECK(k.session.release_chip(kOtherWords.data()) == Status::kOk);
  CHECK(k.provision(kPin, kWords) == Status::kOk);
  CHECK(k.session.wipe() == Status::kWiped && !k.session.wiped_with_foreign_chip());
}
}  // namespace

int main() {
  serial_number();
  swapped_chip_waits_for_the_owner();
  silent_until_the_new_pin();
  swapped_while_open();
  own_chip_never_asks();
  damaged_link();
  chips_that_cannot_be_taken();
  own_chip_with_another_owner();
  no_pin_after_yes();
  swapped_inside_change_pin();
  root_leaves_the_ram();
  wipe_with_another_chip();
  return check::finish("vault_test_chip_swap");
}
