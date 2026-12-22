// The whole PIN try limit (pin_stack.hpp): an ordinary life with the Key, and
// everything a thief can do to it who has the STM32, the flash and the wires
// to the secure element. What he wants is a PIN check: one answer of slot 2
// for one guess, to be tried on the PIN wrap in the flash dump.
//
// The last parts ask what changes if the real chip is not what the simulator
// takes it to be, how the counter ends, and how long everything takes.

#include <functional>
#include <map>

#include "knd/vault/backup_image.hpp"
#include "knd/vault/restore_receiver.hpp"
#include "pin_stack.hpp"

using namespace pin_stack;
using knd::hal::SeStatus;
using knd::vault::RestoreReceiver;

namespace {
const Pin kPin("AaBBcC"), kNewPin("bbAACa"), kWrongPin("cccccc"), kThirdPin("CcAAbb");
const Key32 kWords = pattern(0x11, 7), kOtherWords = pattern(0xC3, 5), kThiefWords = pattern(0x66, 9);

struct Dice {
  sim::SimTrng t;
  explicit Dice(std::uint64_t seed) { t.state ^= seed * 0xD1B54A32D192ED03ULL; }
  std::uint32_t operator()(std::uint32_t n) {
    std::uint8_t v[3];
    (void)t.fill(v, sizeof(v));
    return ((static_cast<std::uint32_t>(v[0]) << 16) | (static_cast<std::uint32_t>(v[1]) << 8) | v[2]) % n;
  }
  Bytes bytes(std::size_t n) {
    Bytes b(n);
    (void)t.fill(b.data(), n);
    return b;
  }
};

State vault_state(sim::AteccSimOptions opt = {}, const std::function<void(sim::SimAtecc608&)>& tweak = {}) {
  State s = fresh_state(1U, opt);
  if (tweak) tweak(s.chip);
  Key k(s);
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.provision(kPin, kWords) == Status::kOk);
  CHECK(k.session.write_entry(0, entry("mail", "secret")) == Status::kOk);
  k.session.lock();
  CHECK(k.unlock(kPin) == Status::kOk);
  return k.save();
}

// Things the chip complains about that the firmware must never cause.
// Refused writes are fine: that is how it asks who the owner is.
bool polite(const sim::SimAtecc608& chip) {
  for (const std::string& n : chip.notes) {
    if (n.find("encrypted write to slot") == std::string::npos) {
      std::printf("    note from the chip: %s\n", n.c_str());
      return false;
    }
  }
  return true;
}

// ------------------------------------------------------------------ an ordinary life
void check_after_good_unlock(const Key& k, const Key32& words) {
  CHECK(chip_is_good(k.chip, words));
  CHECK(k.session.limit_refilled());
  CHECK_EQ(k.session.tries_left(), 10U);
  CHECK_EQ(k.session.attempts_left(), 10U);
}

// The key schedule of vault_session.hpp, worked out from the flash and the
// chip's secret alone.
void check_header(const Key& k, const Pin& pin, const Key32& words) {
  const std::vector<Header> h = headers_in(k.flash.mem);
  CHECK(!h.empty());
  const Key32 stretched = h[0].stretch(pin);
  Key32 by_pin{}, by_words{};
  CHECK(h[0].opens_with(hmac(chip_secret(), bind_message(stretched)), stretched, by_pin));
  CHECK(h[0].opens_with_words(words, by_words));
  CHECK(by_pin == by_words);
  Bytes sn = serial_of(k.chip);
  CHECK(root_in_link(h[0], by_words, sn) == owner_root(words));
  sn[4] = static_cast<std::uint8_t>(sn[4] ^ 1U);
  CHECK(!root_in_link(h[0], by_words, sn));  // for this chip only
}

// The Dock's side of a Restore, without the light in between.
void send_image(RestoreReceiver& rx, const Bytes& image) {
  std::uint8_t ack[knd::vault::kIrMaxFrame];
  knd::vault::IrFrame f{};
  const auto chunks = static_cast<std::uint16_t>((image.size() + 63U) / 64U);
  rx.start(0U);
  f.type = knd::proto::IrFrameType::kHelloRestore;
  f.seq = 0xFFFFU;
  f.total = chunks;
  const Bytes hello = cat({le32(static_cast<std::uint32_t>(image.size())),
                           {static_cast<std::uint8_t>(chunks), static_cast<std::uint8_t>(chunks >> 8)},
                           bytes_of(sha(image))});
  f.len = static_cast<std::uint8_t>(hello.size());
  std::copy(hello.begin(), hello.end(), f.payload);
  CHECK(rx.on_frame(f, 1U, ack, sizeof(ack)) > 0U);
  f.type = knd::proto::IrFrameType::kDataChunk;
  for (std::uint16_t s = 0; s < chunks; ++s) {
    const std::size_t off = s * 64U, n = std::min<std::size_t>(64U, image.size() - off);
    f.seq = s;
    f.len = static_cast<std::uint8_t>(n);
    std::copy_n(image.begin() + static_cast<long>(off), n, f.payload);
    CHECK(rx.on_frame(f, 2U, ack, sizeof(ack)) > 0U);
  }
  CHECK(rx.state() == RestoreReceiver::State::kNeedWords);
}

void normal_life() {
  Dice dice(1);
  Key k(fresh_state());
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.session.chip_free_for(nullptr) == Status::kOk);
  CHECK(k.provision(kPin, kWords) == Status::kOk);
  check_after_good_unlock(k, kWords);
  check_header(k, kPin, kWords);
  CHECK(k.session.write_entry(0, entry("mail", "secret")) == Status::kOk);

  int wrong_pins = 0;
  for (int i = 0; i < 200; ++i) {
    if (dice(5) == 0U) CHECK(k.boot() == Status::kOk);
    k.session.lock();
    const std::uint32_t before = k.count();
    const std::uint32_t wrong = dice(3) != 0U ? 0U : 1U + dice(9);
    k.bus.hmac_starts = 0;
    for (std::uint32_t w = 1; w <= wrong; ++w) {
      CHECK(k.unlock(kWrongPin) == Status::kWrongPin);
      CHECK_EQ(k.session.tries_left(), 10U - w);
      CHECK_EQ(k.count(), before + w);
      CHECK(!k.chip.awake());
    }
    CHECK(k.unlock(kPin) == Status::kOk);
    check_after_good_unlock(k, kWords);
    CHECK_EQ(k.bus.hmac_starts, static_cast<int>(wrong + 1U));
    CHECK_EQ(k.count(), count_after_refill(before + wrong + 1U));
    CHECK(k.session.unlocked() && entry_is(k, 0, "secret"));
    wrong_pins += static_cast<int>(wrong);
  }

  // A new PIN costs no try, and the old one is worth nothing any more, not
  // even together with the flash as it is now.
  CHECK(k.change_pin(kNewPin) == Status::kOk);
  check_after_good_unlock(k, kWords);
  check_header(k, kNewPin, kWords);
  for (const Header& h : headers_in(k.flash.mem)) {
    Key32 mvk;
    const Key32 s = h.stretch(kPin);
    CHECK(!h.opens_with(hmac(chip_secret(), bind_message(s)), s, mvk));
  }
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kPin) == Status::kWrongPin);
  CHECK(k.unlock(kNewPin) == Status::kOk);
  check_after_good_unlock(k, kWords);

  // Nine wrong PINs, then the words.
  k.session.lock();
  for (int i = 0; i < 9; ++i) CHECK(k.unlock(kWrongPin) == Status::kWrongPin);
  CHECK(k.session.unlock_with_backup_key(kOtherWords.data()) == Status::kAuthFailed);
  CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
  check_after_good_unlock(k, kWords);

  // A stranger had the Key for an hour: he sets the two config bytes that are
  // still open and burns the tries. That must not cost the owner his chip.
  {
    Raw t(k.chip);
    CHECK_EQ(t.run(0x20U, 0x00U, 0x5AU).status, 0);
    CHECK_EQ(t.run(0x20U, 0x01U, 0xC4U).status, 0);
    while (t.run(0x24U, 0x01U, 0U).status == 0) {}
  }
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kNewPin) == Status::kChipLimit);
  CHECK_EQ(k.strikes.outstanding(), 0U);  // the PIN was not tried
  CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
  check_after_good_unlock(k, kWords);

  // A wipe from the menu hands the chip back; the next vault needs no old words.
  const Bytes sn = serial_of(k.chip);
  CHECK(k.session.wipe() == Status::kWiped);
  CHECK(headers_in(k.flash.mem).empty());
  CHECK(slot_is(k.chip, 4, factory_key(sn)) && slot_is(k.chip, 5, factory_key(sn)));
  CHECK_EQ(guesses_left(k.chip), 10U);
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.session.chip_free_for(nullptr) == Status::kOk);
  CHECK(k.provision(kThirdPin, kOtherWords) == Status::kOk);
  check_after_good_unlock(k, kOtherWords);
  check_header(k, kThirdPin, kOtherWords);
  CHECK(k.session.write_entry(0, entry("bank", "second")) == Status::kOk);

  // Restore of the first vault over this one.
  Key src(vault_state());
  CHECK(src.boot() == Status::kOk && src.unlock(kPin) == Status::kOk);
  knd::vault::VaultImage img(src.store, src.flash);
  CHECK(img.prepare(src.session) == Status::kOk);
  Bytes image(knd::vault::kImageBytes);
  img.read(0U, image.data(), image.size());
  RestoreReceiver rx(k.store, k.flash);
  send_image(rx, image);
  CHECK(rx.verify(kOtherWords.data()) == Status::kAuthFailed);
  CHECK(rx.verify(kWords.data()) == Status::kOk);
  CHECK(k.session.chip_free_for(rx.owner_root()) == Status::kChipBound);
  CHECK(k.session.release_chip(kWords.data()) == Status::kAuthFailed);
  CHECK(k.session.release_chip(kOtherWords.data()) == Status::kOk);
  CHECK(k.session.chip_free_for(rx.owner_root()) == Status::kOk);
  CHECK(slot_is(k.chip, 4, owner_key(kOtherWords, sn)));  // asked, nothing handed over yet
  CHECK(rx.commit(k.session, kNewPin.data(), kNewPin.size()) == Status::kOk);
  check_after_good_unlock(k, kWords);
  check_header(k, kNewPin, kWords);
  CHECK(entry_is(k, 0, "secret"));
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kThirdPin) == Status::kWrongPin);
  CHECK(k.unlock(kNewPin) == Status::kOk);
  check_after_good_unlock(k, kWords);

  // Ten wrong PINs: the vault is gone, and the chip wants its words once.
  k.session.lock();
  for (int i = 0; i < 9; ++i) CHECK(k.unlock(kWrongPin) == Status::kWrongPin);
  CHECK(k.unlock(kWrongPin) == Status::kWiped);
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.session.chip_free_for(nullptr) == Status::kChipBound);
  CHECK(k.provision(kPin, kOtherWords) == Status::kChipBound);
  CHECK(k.session.release_chip(kOtherWords.data()) == Status::kAuthFailed);
  CHECK(k.session.release_chip(kWords.data()) == Status::kOk);
  CHECK(k.provision(kPin, kOtherWords) == Status::kOk);
  check_after_good_unlock(k, kOtherWords);
  CHECK(polite(k.chip));
  std::printf("  a life: 200 good unlocks with %d wrong PINs in between, count %u\n", wrong_pins, k.count());
}

// ------------------------------------------------------------------ the thief: guesses that count
// He has a flash dump and hands slot 2 one stretched PIN after another. The
// right PIN comes last, so this also shows that the last guess is a real one.
std::uint32_t guess_until_open(sim::SimAtecc608 chip, const Bytes& dump, std::uint32_t right_at, bool& opened) {
  Raw t(chip);
  const Header h = headers_in(dump).at(0);
  opened = false;
  for (std::uint32_t n = 1; n <= kUnlimited; ++n) {
    char guess[8];
    std::snprintf(guess, sizeof(guess), "g%05u", n);
    const Key32 s = h.stretch(n == right_at ? kPin : Pin(guess));
    const std::optional<Key32> bound = t.hmac(2U, bind_message(s));
    if (!bound) return n - 1U;
    Key32 mvk;
    if (h.opens_with(*bound, s, mvk)) opened = true;
  }
  return kUnlimited;
}

void ten_guesses_and_fortyone() {
  const State s = vault_state();
  bool opened = false;
  CHECK_EQ(guess_until_open(s.chip, s.mem, 10U, opened), 10U);
  CHECK(opened);
  CHECK_EQ(guess_until_open(s.chip, s.mem, 11U, opened), 10U);
  CHECK(!opened);

  // The worst moment of an unlock: the match value is written, the counter not
  // raised yet. Found by trying every command, not by knowing which one it is.
  std::uint32_t worst = 0;
  State at_worst = s;
  for (const Cut mode : {Cut::kBefore, Cut::kAfter, Cut::kTorn}) {
    for (long n = 0;; ++n) {
      Key k(s);
      CHECK(k.boot() == Status::kOk);
      k.wire.cut_mode = mode;
      k.wire.cut_at = k.wire.commands + n;
      (void)k.unlock(kPin);
      if (!k.wire.dead) break;
      const State cut = k.save();
      const std::uint32_t g = guesses_left(cut.chip);
      if (g > worst) {
        worst = g;
        at_worst = cut;
      }
    }
  }
  CHECK_EQ(worst, 41U);
  CHECK_EQ(guess_until_open(at_worst.chip, at_worst.mem, 41U, opened), 41U);
  CHECK(opened);
  CHECK_EQ(guess_until_open(at_worst.chip, at_worst.mem, 42U, opened), 41U);
  CHECK(!opened);
  // The firmware takes them back at its next start, without any secret.
  Key k(at_worst);
  CHECK(k.boot() == Status::kOk);
  CHECK_EQ(guesses_left(k.chip), 10U);
  std::printf("  guesses: 10 after an unlock, %u after the worst power cut, 10 again after a boot\n", worst);
}

// Things that happen to owners. The session can deal with them; whether the
// screens lead there is the app's business.
void words_save_the_day() {
  // Forgotten PIN: the words open the vault and a new PIN can be set.
  Key k(vault_state());
  CHECK(k.boot() == Status::kOk);
  CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
  CHECK(k.change_pin(kNewPin) == Status::kOk);
  CHECK(k.unlock(kPin) == Status::kWrongPin);
  CHECK(k.unlock(kNewPin) == Status::kOk);
  check_after_good_unlock(k, kWords);
  // The tries are gone while the vault is open: a new PIN still works.
  {
    Raw t(k.chip);
    while (t.run(0x24U, 0x01U, 0U).status == 0) {}
  }
  CHECK_EQ(guesses_left(k.chip), 0U);
  CHECK(k.change_pin(kPin) == Status::kOk);
  check_after_good_unlock(k, kWords);
  // A new chip after a broken one: another serial number, another secret.
  State s = k.save();
  s.chip = sim::SimAtecc608(77U);
  sim::sim_provision(s.chip, pattern(0xEE, 1).data());
  Key r(s);
  CHECK(r.boot() == Status::kOk);
  CHECK(r.unlock(kPin) == Status::kWrongPin);  // no PIN fits a chip that never saw it
  CHECK(r.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
  CHECK(r.session.accept_chip() == Status::kOk);  // more about this in test_chip_swap.cpp
  check_after_good_unlock(r, kWords);
  CHECK(r.change_pin(kNewPin) == Status::kOk);
  CHECK(r.boot() == Status::kOk);
  CHECK(r.unlock(kNewPin) == Status::kOk);
  check_after_good_unlock(r, kWords);
}

// The strike log is in flash he can rewrite. The count is not.
void flash_rollback() {
  const State s = vault_state();
  Key k(s);
  const std::uint32_t before = k.chip.hmacs_answered;
  int refused = 0;
  for (int i = 0; i < 40; ++i) {
    k.flash.mem = s.mem;  // no strikes, as on the day of the theft
    CHECK(k.boot() == Status::kOk);
    const Status st = k.unlock(kWrongPin);
    CHECK(st == (i < 10 ? Status::kWrongPin : Status::kChipLimit));
    refused += st == Status::kChipLimit ? 1 : 0;
  }
  CHECK_EQ(k.chip.hmacs_answered - before, 10U);
  CHECK_EQ(refused, 30);
  // Found out by accident on the 41st try: too late.
  k.flash.mem = s.mem;
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kPin) == Status::kChipLimit);
  CHECK_EQ(k.chip.hmacs_answered - before, 10U);
  // The owner finds the Key again.
  CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
  check_after_good_unlock(k, kWords);
  CHECK(k.unlock(kPin) == Status::kOk);
}

// ------------------------------------------------------------------ the thief: every other command
// Everything on the bus during a life that changed owners twice: set up, wiped
// by the owner, and the same words brought back by a Restore.
struct Recorded {
  State now;
  std::vector<Raw::Sealed> writes;
  std::vector<Raw::Proof> proofs;
};
Recorded life_on_tape(const std::function<void(sim::SimAtecc608&)>& tweak) {
  State s = fresh_state();
  tweak(s.chip);
  Key k(s);
  k.bus.recording = true;
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.provision(kPin, kWords) == Status::kOk);
  CHECK(k.session.write_entry(0, entry("mail", "secret")) == Status::kOk);
  CHECK(k.unlock(kPin) == Status::kOk);
  const Image im = image_of(k, kWords, "secret");
  CHECK(k.session.wipe() == Status::kWiped);
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.store.stage_page(1U, im.page1.data()) == Status::kOk);
  CHECK(finish_restore(k, im, kPin) == Status::kOk);
  CHECK(k.unlock(kPin) == Status::kOk);
  CHECK(chip_is_good(k.chip, kWords));

  Recorded r{k.save(), {}, {}};
  Bytes rand_out, num_in;
  unsigned key_slot = 0;
  for (const KeyBus::Frame& f : k.bus.tape) {  // sent: count, op, p1, p2, data, CRC; got: count, data, CRC
    if (f.sent[1] == 0x16U && f.got.size() == 35U) {
      num_in.assign(f.sent.begin() + 5, f.sent.begin() + 25);
      rand_out.assign(f.got.begin() + 1, f.got.begin() + 33);
    }
    if (f.sent[1] == 0x28U) {
      Raw::Proof p;
      p.key_slot = f.sent[3];
      p.rand_out = rand_out;
      p.num_in = num_in;
      p.body.assign(f.sent.begin() + 5, f.sent.begin() + 82);
      p.status = f.got.size() == 4U ? f.got[1] : Raw::kSilent;
      r.proofs.push_back(p);
    }
    if (f.sent[1] == 0x15U) key_slot = f.sent[3];
    if (f.sent[1] != 0x12U) continue;
    Raw::Sealed w;
    w.param1 = f.sent[2];
    w.address = static_cast<unsigned>(f.sent[3] | (f.sent[4] << 8));
    w.key_slot = key_slot;
    w.rand_out = rand_out;
    w.num_in = num_in;
    w.body.assign(f.sent.begin() + 5, f.sent.begin() + 69);
    w.status = f.got.size() == 4U ? f.got[1] : Raw::kSilent;
    r.writes.push_back(w);
  }
  int per_slot[16] = {};
  for (const Raw::Sealed& w : r.writes) {
    CHECK_EQ(w.param1, 0xC2U);
    if (w.status == 0) ++per_slot[w.address >> 3];
  }
  CHECK(per_slot[3] > 5 && per_slot[4] == 3 && per_slot[5] == 3);  // adopt, release, adopt
  CHECK(r.proofs.size() >= r.writes.size());
  return r;
}

// What must not have changed, whatever he did: slots 1 to 7.
struct Slots {
  Bytes all;
  explicit Slots(const sim::SimAtecc608& c) {
    for (unsigned s = 1; s <= 7U; ++s) all.insert(all.end(), c.nvm.data[s], c.nvm.data[s] + 36);
  }
  bool operator==(const Slots& o) const { return all == o.all; }
};

void try_all_writes(Raw& t, const Recorded& r) {
  const Key32 f = factory_key(serial_of(r.now.chip));
  const Bytes high = match_block(2097120U);
  const Key32 match_as_key = [&] {
    Key32 m;
    std::copy_n(r.now.chip.nvm.data[3], 32U, m.begin());
    return m;
  }();
  for (unsigned slot = 0; slot < 16U; ++slot) {
    for (const unsigned block : {0U, 1U}) {
      const unsigned at = (block << 8) | Raw::block0(slot);
      CHECK(t.run(0x12U, 0x82U, at, high).status > 0);             // in clear
      CHECK(t.run(0x12U, 0xC2U, at, high).status > 0);             // "encrypted", no MAC
      CHECK(t.run(0x12U, 0xC2U, at, cat({high, high})).status > 0);  // no session at all
      CHECK(t.run(0x12U, 0x02U, at, le32(0x40U)).status > 0);
      CHECK(t.run(0x12U, 0x42U, at, cat({le32(0x40U), high})).status > 0);
    }
    // Under every key slot, as if it held the factory key (slots 7 and 1 do); or the match value, which anyone
    // can read.
    for (unsigned key = 0; key < 16U; ++key) {
      if (slot != 3U && slot != 4U && slot != 5U && key != 7U && key != 1U) continue;
      if (key == 2U) continue;  // costs tries; see below
      CHECK(t.write_sealed(Raw::block0(slot), key, f, slot == 3U ? high : bytes_of(f)).status != 0);
      CHECK(t.write_sealed(Raw::block0(slot), key, match_as_key, high).status != 0);
    }
    CHECK(t.run(0x1CU, 0x00U, slot).status > 0);  // DeriveKey, without and with a MAC
    CHECK(t.run(0x1CU, 0x04U, slot, zeros(32U)).status > 0);
    CHECK(t.run(0x40U, 0x04U, slot).status > 0);              // GenKey
    CHECK(t.run(0x46U, 0x00U, slot, zeros(68U)).status > 0);  // PrivWrite
  }
  for (unsigned at = 0; at < 32U; ++at) CHECK(t.run(0x12U, 0x00U, at, le32(0U)).status > 0);  // config, OTP
  for (unsigned at = 0; at < 16U; ++at) CHECK(t.run(0x12U, 0x01U, at, le32(0U)).status > 0);
}

// The TempKey an old session started from, rebuilt by the SHA command.
bool rebuild_nonce(Raw& t, const Bytes& rand_out, const Bytes& num_in) {
  const Bytes m = cat({rand_out, num_in, {0x16U, 0x00U, 0x00U}});
  return t.run(0x47U, 0x00U, 0x0000U).status == 0 &&
         t.run(0x47U, 0x02U, static_cast<unsigned>(m.size()), m).status == 0;
}

// Is a write key open? Then the match value is whatever he likes.
bool write_key_open(Raw& t) {
  const Key32 f = factory_key(serial_of(t.chip()));
  return t.write_sealed(Raw::block0(3U), 7U, f, match_block(2097120U)).status == 0 ||
         t.write_sealed(Raw::block0(4U), 1U, f, bytes_of(f)).status == 0;
}

// Every proof and every write somebody heard earlier, once more. How many of
// them the chip took.
int replay_all(Raw& t, const Recorded& r, bool with_sha) {
  int accepted = 0;
  for (const Raw::Proof& p : r.proofs) {
    const Key32 old_temp = sha(cat({p.rand_out, p.num_in, {0x16U, 0x00U, 0x00U}}));
    auto open_after = [&](unsigned mode) {
      (void)t.run(0x28U, mode, p.key_slot, p.body);
      accepted += write_key_open(t) ? 1 : 0;
    };
    (void)t.run(0x16U, 0x00U, 0x0000U, p.num_in);  // a fresh nonce
    open_after(0x01U);
    for (const unsigned mode : {0x01U, 0x05U}) {  // the old one, put there by hand: not random
      (void)t.run(0x16U, 0x03U, 0x0000U, bytes_of(old_temp));
      open_after(mode);
    }
    // The old one as the challenge, which a CheckMac takes from the host.
    const Bytes as_challenge = cat({bytes_of(old_temp), Bytes(p.body.begin() + 32, p.body.end())});
    (void)t.run(0x28U, 0x00U, p.key_slot, as_challenge);
    accepted += write_key_open(t) ? 1 : 0;
    if (with_sha && rebuild_nonce(t, p.rand_out, p.num_in)) open_after(0x01U);
  }
  for (const Raw::Sealed& w : r.writes) {
    for (const unsigned slot : {3U, 4U, 5U}) {
      for (const unsigned p1 : {0xC2U, 0x82U}) {
        (void)t.run(0x16U, 0x00U, 0x0000U, w.num_in);
        CHECK(t.run(0x15U, 0x02U, w.key_slot).status > 0);  // no proof, no GenDig
        accepted += t.run(0x12U, p1, Raw::block0(slot), w.body).status == 0 ? 1 : 0;
        // The old session straight away, without GenDig.
        (void)t.run(0x16U, 0x03U, 0x0000U, bytes_of(t.session_of(Raw::first_temp(w), w.key_slot,
                                                                 factory_key(serial_of(t.chip())))));
        accepted += t.run(0x12U, p1, Raw::block0(slot), w.body).status == 0 ? 1 : 0;
      }
    }
  }
  return accepted;
}

// GenDig over a slot, then a Nonce calculated from TempKey, which the chip
// hands out and which still counts as "made from that slot": anybody could
// seal a write with it. So the chip must refuse the GenDig over a write key.
bool forge_with_nonce(Raw& t, unsigned slot, unsigned key_slot, const Bytes& plain) {
  if (t.run(0x16U, 0x00U, 0x0000U, zeros(20U)).status != 0) return false;
  if (t.run(0x15U, 0x02U, key_slot, key_slot == 4U || key_slot == 5U ? zeros(4U) : Bytes{}).status != 0) return false;
  const Raw::Answer n = t.run(0x16U, 0x00U, 0x8000U, zeros(20U));
  if (n.data.size() != 32U) return false;
  return t.run(0x12U, 0xC2U, Raw::block0(slot), t.seal(n.key(), 0xC2U, Raw::block0(slot), plain)).status == 0;
}

void other_ways_to_the_counter(Raw& t, const sim::SimAtecc608& chip) {
  const std::uint32_t c = t.counter(0U);
  for (const unsigned v : {0U, 1U, 2U, 0xFFU}) CHECK(t.run(0x20U, 0x02U, v).status > 0);  // UpdateExtra "decrement"
  for (unsigned mode = 2; mode < 256U; ++mode) CHECK(t.run(0x24U, mode, 0U).status > 0);
  for (const unsigned id : {2U, 3U, 0x100U, 0xFFFFU}) CHECK(t.run(0x24U, 0x01U, id).status > 0);
  CHECK_EQ(t.run(0x24U, 0x01U, 1U).status, 0);  // Counter 1 is free for all, and no limit looks at it
  CHECK_EQ(t.counter(0U), c);
  CHECK_EQ(t.run(0x20U, 0x00U, 0x77U).status, 0);  // the user's two bytes, once
  CHECK(t.run(0x20U, 0x00U, 0x78U).status > 0);
  CHECK_EQ(t.run(0x20U, 0x01U, 0x77U).status, 0);
  CHECK_EQ(chip.i2c_address(), 0x60U);
  for (unsigned mode = 0; mode < 256U; ++mode) {  // Lock: both zones are, and no slot can be
    CHECK(t.run(0x17U, mode, 0U).status > 0);
    if ((mode & 3U) < 2U) CHECK(t.run(0x17U, mode, sim::atecc_detail::crc16(chip.nvm.config, 128U)).status > 0);
  }
  CHECK_EQ(t.counter(0U), c);
}

void read_every_slot(Raw& t, const sim::SimAtecc608& chip) {
  int clear = 0;
  for (unsigned slot = 0; slot < 16U; ++slot) {
    for (unsigned block = 0; block < 13U; ++block) {
      for (const unsigned zone : {0x82U, 0x02U}) {
        const Raw::Answer a = t.run(0x02U, zone, (block << 8) | Raw::block0(slot));
        if (a.status != 0) continue;
        CHECK_EQ(slot, 3U);
        ++clear;
      }
    }
  }
  CHECK_EQ(clear, 3);  // the match value and what follows it, for all to see
  for (unsigned b = 0; b < 4U; ++b) CHECK_EQ(t.run(0x02U, 0x80U, b << 3).status, 0);
  const Raw::Answer sn = t.run(0x02U, 0x80U, 0x0000U);
  CHECK(sn.data[0] == 0x01U && sn.data[1] == 0x23U);
  (void)chip;
}

// One start buys one answer at the very most.
void half_an_hmac(const State& s) {
  const Bytes m = bind_message(pattern(1, 1));
  const Key32 right = hmac(chip_secret(), m);
  auto start = [&](Raw& t, int updates) {
    CHECK_EQ(t.run(0x47U, 0x04U, 2U).status, 0);
    for (int i = 0; i < updates; ++i) {
      CHECK_EQ(t.run(0x47U, 0x01U, 64U, Bytes(m.begin() + 64 * i, m.begin() + 64 * (i + 1))).status, 0);
    }
  };
  const Bytes rest(m.begin() + 192, m.end());
  auto finish = [&](Raw& t, unsigned p1) { return t.run(0x47U, p1, 32U, rest); };
  const std::uint32_t c0 = s.chip.nvm.counter[0];
  {
    sim::SimAtecc608 chip = s.chip;
    Raw t(chip);
    start(t, 3);
    CHECK(finish(t, 0xC2U).key() == right);
    for (const unsigned p1 : {0xC2U, 0x42U, 0x02U}) CHECK(finish(t, p1).status > 0);  // twice
    CHECK_EQ(chip.nvm.counter[0], c0 + 1U);
    // Into TempKey and out again: still one count for one message.
    start(t, 3);
    CHECK(finish(t, 0x02U).key() == right);
    CHECK(finish(t, 0x02U).status > 0);
    CHECK_EQ(chip.nvm.counter[0], c0 + 2U);
    // The state between two blocks: not readable, not writable.
    start(t, 3);
    for (unsigned n = 0; n < 3U; ++n) CHECK(t.run(0x47U, 0x06U, n * 32U).status > 0);
    CHECK(t.run(0x47U, 0x07U, 40U, zeros(40U)).status > 0);
    CHECK(finish(t, 0xC2U).key() == right);
    CHECK_EQ(chip.nvm.counter[0], c0 + 3U);
    // Idle keeps the state, and it is still only one answer.
    t.nurse = false;
    t.wake();
    start(t, 3);
    t.idle();
    t.wake();
    CHECK(finish(t, 0xC2U).key() == right);
    t.idle();
    t.wake();
    CHECK(finish(t, 0xC2U).status > 0);
    CHECK_EQ(chip.nvm.counter[0], c0 + 4U);
    // Sleep and the watchdog throw it away; the count stays.
    start(t, 3);
    t.sleep();
    t.wake();
    CHECK(finish(t, 0xC2U).status > 0);
    CHECK_EQ(chip.nvm.counter[0], c0 + 5U);
    start(t, 3);
    t.wire.delay_us(1000000U);
    t.wake();
    CHECK(finish(t, 0xC2U).status > 0);
    CHECK_EQ(chip.nvm.counter[0], c0 + 6U);
  }
  // Power cut at each of the five commands, every way: no answer, and never
  // cheaper than a count once the start ran.
  for (const Cut mode : {Cut::kBefore, Cut::kAfter, Cut::kTorn}) {
    for (long n = 0; n < 5; ++n) {
      for (const std::uint32_t extra : {0U, 3U}) {
        sim::SimAtecc608 chip = s.chip;
        chip.opt.power_cut_extra_counts = extra;
        const std::uint32_t answered = chip.hmacs_answered;
        Raw t(chip);
        t.wire.cut_mode = mode;
        t.wire.cut_at = n;
        CHECK(!t.hmac(2U, m));
        t.wire.revive();
        for (const unsigned p1 : {0xC2U, 0x42U, 0x02U}) CHECK(finish(t, p1).status != 0);
        CHECK_EQ(chip.hmacs_answered, answered);
        CHECK(chip.nvm.counter[0] >= c0 + (n == 0 && mode == Cut::kBefore ? 0U : 1U));
      }
    }
  }
}

// GenDig, MAC, CheckMac and AES with slot 2. Each costs a try; what comes out
// is SHA256(key | ...), which checks no PIN.
void other_commands_on_slot2(const State& s) {
  const Header h = headers_in(s.mem).at(0);
  const Key32 stretched = h.stretch(kPin);
  sim::SimAtecc608 chip = s.chip;
  Raw t(chip);
  const std::uint32_t c0 = chip.nvm.counter[0];
  const Raw::Answer mac = t.run(0x08U, 0x00U, 2U, bytes_of(stretched));
  CHECK_EQ(mac.status, 0);
  Key32 mvk;
  CHECK(!h.opens_with(mac.key(), stretched, mvk) && !h.open(36U, 0x01U, mac.key(), mvk));
  CHECK_EQ(chip.nvm.counter[0], c0 + 1U);
  CHECK_EQ(t.run(0x16U, 0x00U, 0x0000U, zeros(20U)).status, 0);
  CHECK_EQ(t.run(0x15U, 0x02U, 2U).status, 0);
  CHECK_EQ(chip.nvm.counter[0], c0 + 2U);
  CHECK(t.run(0x28U, 0x00U, 2U, zeros(77U)).status > 0);
  CHECK_EQ(chip.nvm.counter[0], c0 + 3U);
  CHECK(t.run(0x51U, 0x00U, 2U, zeros(16U)).status > 0);
  CHECK(guesses_left(chip) <= 7U);
  // At the limit they are all refused.
  while (t.hmac(2U, bind_message(stretched))) {}
  const std::uint32_t end = chip.nvm.counter[0];
  CHECK_EQ(t.run(0x08U, 0x00U, 2U, bytes_of(stretched)).status, 0x0F);
  CHECK_EQ(t.run(0x16U, 0x00U, 0x0000U, zeros(20U)).status, 0);
  CHECK_EQ(t.run(0x15U, 0x02U, 2U).status, 0x0F);
  CHECK_EQ(t.run(0x28U, 0x00U, 2U, zeros(77U)).status, 0x0F);
  CHECK_EQ(chip.nvm.counter[0], end);
}

// KDF with slot 2 as the key, all sources of a message, algorithms and
// targets, for the *right* PIN; then SHA-HMAC with whatever it left in
// TempKey. `free`: the chip does not count it (P6). Returns how many of the
// answers open the vault, that is, check a PIN.
int kdf_chain(const State& s, const Header& h, bool free, std::uint32_t& commands) {
  const Key32 stretched = h.stretch(kPin);
  const Bytes bind = bind_message(stretched);
  sim::SimAtecc608 chip = s.chip;
  chip.opt.other_commands_count = !free;
  const std::uint32_t c0 = chip.nvm.counter[0];
  Raw t(chip);
  const std::vector<Bytes> first = {bytes_of(stretched),
                                    Bytes(bind.begin(), bind.begin() + 128),
                                    Bytes(bind.end() - 128, bind.end()),
                                    cat({ascii("KND-BIND-v1"), bytes_of(stretched)}),
                                    cat({ascii("KND-KEK-PIN-v1"), bytes_of(stretched)}),
                                    zeros(64U)};
  const std::vector<Bytes> second = {cat({ascii("KND-KEK-PIN-v1"), bytes_of(stretched)}), bind, bytes_of(stretched),
                                     Bytes(bind.begin() + 128, bind.end()), Bytes()};
  int opened = 0;
  auto check = [&](const Key32& a) {
    Key32 mvk;
    if (h.opens_with(a, stretched, mvk) || h.open(36U, 0x01U, a, mvk)) ++opened;
  };
  commands = 0;
  for (const Bytes& m : first) {
    CHECK(m.size() <= 128U);
    for (const unsigned alg : {0U, 2U, 1U}) {  // PRF, HKDF, AES
      for (unsigned target = 0; target < 6U; ++target) {
        for (const unsigned details : {0x0U, 0x1U, 0x2U, 0x3U, 0x101U}) {
          if (!free && chip.nvm.counter[0] > c0) {  // it costs tries: refill by hand, this is not about counting
            chip.nvm.counter[0] = c0;
          }
          if (alg != 0U && details > 0x3U) continue;
          // Something in TempKey for the modes that take the message from there.
          (void)t.run(0x16U, 0x03U, 0x0000U, bytes_of(stretched));
          const Raw::Answer a =
              t.run(0x56U, 0x02U | (target << 2) | (alg << 5), 2U | (4U << 8),
                    cat({le32((static_cast<std::uint32_t>(m.size()) << 24) | details), m}));
          ++commands;
          CHECK(a.data.empty());  // ChipOptions: no KDF output on the bus, in clear or encrypted
          if (a.status != 0 || target > 1U) continue;
          for (const Bytes& m2 : second) {
            // The SHA start uses up TempKey, so make it again each time.
            (void)t.run(0x16U, 0x03U, 0x0000U, bytes_of(stretched));
            if (t.run(0x56U, 0x02U | (target << 2) | (alg << 5), 2U | (4U << 8),
                      cat({le32((static_cast<std::uint32_t>(m.size()) << 24) | details), m})).status != 0) {
              break;
            }
            const std::optional<Key32> out = t.hmac(0xFFFFU, m2);
            if (!out) continue;
            check(*out);
            // Two KDFs in a row change nothing: the first hash is already wrong.
          }
        }
      }
    }
  }
  if (free) CHECK_EQ(chip.nvm.counter[0], c0);
  return opened;
}

void kdf_around_the_counter() {
  const State s = vault_state();
  Header h = headers_in(s.mem).at(0);
  std::uint32_t commands = 0;
  CHECK_EQ(kdf_chain(s, h, false, commands), 0);
  CHECK_EQ(kdf_chain(s, h, true, commands), 0);
  // Is this test able to see such a hole? A vault whose PIN wrap was made with
  // a 32-byte HMAC, as the first design had it, opens, and costs no count.
  const Key32 stretched = h.stretch(kPin);
  Key32 mvk{};
  CHECK(h.opens_with(hmac(chip_secret(), bind_message(stretched)), stretched, mvk));
  Header old = h;
  const Bytes aad = cat({Bytes(h.r.begin(), h.r.begin() + 4), Bytes(h.r.begin() + 8, h.r.begin() + 10),
                         Bytes(h.r.begin() + 16, h.r.begin() + 20), h.salt(), Bytes(1, 0x01U)});
  const Key32 kek = Header::kek_from_bound(hmac(chip_secret(), bytes_of(stretched)), stretched);
  knd::crypto::aead_seal(kek.data(), &old.r[36], aad.data(), aad.size(), mvk.data(), mvk.size(), &old.r[48],
                         &old.r[80]);
  CHECK(kdf_chain(s, old, true, commands) > 0);
  std::printf("  KDF on slot 2: %u commands with the right PIN, none of the answers checks it\n", commands);
}

void every_other_command() {
  // One reading of the chip lets a recording of the bus work again, see chip_table().
  const auto as_hoped = [](sim::SimAtecc608& c) { c.sha_tempkey_random = false; };
  const Recorded r = life_on_tape(as_hoped);
  const Slots before(r.now.chip);
  sim::SimAtecc608 chip = r.now.chip;
  const std::uint32_t answered = chip.hmacs_answered;
  Raw t(chip);
  try_all_writes(t, r);
  CHECK_EQ(replay_all(t, r, true), 0);
  for (const unsigned slot : {3U, 4U, 5U}) {
    for (unsigned key = 0; key < 16U; ++key) {
      if (key != 2U) CHECK(!forge_with_nonce(t, slot, key, match_block(2097120U)));
    }
  }
  other_ways_to_the_counter(t, chip);
  read_every_slot(t, chip);
  // Slots 4 and 5 answer an HMAC without counting (ReqRandom does not cover
  // SHA). That is no session key and no owner key.
  for (const unsigned slot : {4U, 5U}) {
    const std::optional<Key32> a = t.hmac(slot, bind_message(pattern(1, 1)));
    CHECK(a && *a != owner_key(kWords, serial_of(chip)) && *a != hmac(chip_secret(), bind_message(pattern(1, 1))));
  }
  CHECK(Slots(chip) == before);
  CHECK_EQ(chip.nvm.counter[0], r.now.chip.nvm.counter[0]);
  CHECK_EQ(chip.hmacs_answered, answered);
  CHECK_EQ(guesses_left(chip), 10U);

  half_an_hmac(r.now);
  other_commands_on_slot2(r.now);

  // And at random: any command, any parameter.
  Dice dice(7);
  int run = 0;
  for (int seed = 0; seed < 4; ++seed) {
    sim::SimAtecc608 c = r.now.chip;
    Raw w(c);
    const std::uint32_t a0 = c.hmacs_answered;
    static constexpr std::uint8_t kOps[] = {0x02, 0x08, 0x12, 0x15, 0x16, 0x17, 0x1B, 0x1C, 0x20, 0x24, 0x28,
                                            0x30, 0x40, 0x41, 0x43, 0x45, 0x46, 0x47, 0x47, 0x47, 0x51, 0x56, 0x80};
    static constexpr std::uint8_t kLen[] = {0, 0, 0, 4, 16, 20, 32, 32, 36, 40, 64, 64, 77, 96};
    for (int i = 0; i < 1500; ++i, ++run) {
      const unsigned op = dice(20) == 0U ? dice(256) : kOps[dice(sizeof(kOps))];
      const unsigned p2 = dice(3) == 0U ? dice(65536) : dice(2) == 0U ? dice(16) : dice(16) << 3;
      const unsigned from = dice(8);
      const Bytes d = from == 0U   ? r.writes[dice(static_cast<std::uint32_t>(r.writes.size()))].body
                      : from == 1U ? r.proofs[dice(static_cast<std::uint32_t>(r.proofs.size()))].body
                                   : dice.bytes(kLen[dice(sizeof(kLen))]);
      const unsigned p1 = dice(2) == 0U ? dice(256) : dice(8);
      (void)w.run(op, p1, p2, d);
      if (dice(40) == 0U) c.power_cycle();
    }
    CHECK(Slots(c) == before);
    CHECK(c.hmacs_answered - a0 <= 10U);
    CHECK(guesses_left(c) + (c.hmacs_answered - a0) <= 10U);
  }
  // The owner still has his chip after all of that.
  Key k(State{r.now.mem, chip, 1U});
  CHECK(k.boot() == Status::kOk);
  CHECK(k.unlock(kPin) == Status::kOk);
  check_after_good_unlock(k, kWords);
  std::printf("  raw commands: %zu recorded proofs and %zu writes replayed, %d random commands, chip unchanged\n",
              r.proofs.size(), r.writes.size(), run);
}

// Somebody between the STM32 and the chip while the owner unlocks. He has won
// anyway (docs/security, "what is not protected"): the answer to the right PIN
// goes past him. He can also put his own match value in place of the owner's,
// because the session key is no secret once the owner's proof opened the write
// key. But the Key reads the value back, so he has to stay there for good.
class Middle final : public knd::drv::II2c {
 public:
  Middle(const sim::SimAtecc608& chip, sim::SimAteccBus& wire) : copy_(chip), maker_(copy_), wire_(wire) {}
  int forged = 0;
  int swaps = 0;  // match writes still to be swapped
  bool write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept override {
    const bool is_match_write = addr == 0x60U && n == 72U && d[2] == 0x12U && d[4] == 0x18U;
    if (addr == 0x60U && n > 3U && d[0] == 0x03U) {
      nonce_ = d[2] == 0x16U;
      if (nonce_) {
        rand_out_.clear();
        num_in_.assign(d + 6, d + 26);
      }
    }
    if (!is_match_write || swaps == 0) return wire_.write(addr, d, n);
    --swaps;
    ++forged;
    const Key32 temp = sha(cat({Bytes(rand_out_.begin() + 1, rand_out_.begin() + 33), num_in_, {0x16U, 0x00U, 0x00U}}));
    const Key32 session = maker_.session_of(temp, 7U, factory_key(serial_of(copy_)));
    Bytes p = cat({{0x03U, 71U, 0x12U, 0xC2U, 0x18U, 0x00U}, maker_.seal(session, 0xC2U, 0x0018U, match_block(2097120U))});
    const std::uint16_t c = sim::atecc_detail::crc16(p.data() + 1, p.size() - 1U);
    p.push_back(static_cast<std::uint8_t>(c));
    p.push_back(static_cast<std::uint8_t>(c >> 8));
    return wire_.write(addr, p.data(), p.size());
  }
  bool read(std::uint8_t addr, std::uint8_t* out, std::size_t n) noexcept override {
    const bool ok = wire_.read(addr, out, n);
    if (ok && nonce_) rand_out_.insert(rand_out_.end(), out, out + n);
    return ok;
  }
  bool write_read(std::uint8_t, const std::uint8_t*, std::size_t, std::uint8_t*, std::size_t) noexcept override {
    return false;
  }
  void delay_us(std::uint32_t us) noexcept override { wire_.delay_us(us); }

 private:
  sim::SimAtecc608 copy_;
  Raw maker_;  // only for its arithmetic
  sim::SimAteccBus& wire_;
  bool nonce_ = false;
  Bytes rand_out_, num_in_;
};

void somebody_in_the_middle() {
  const State s = vault_state();
  sim::SimAtecc608 chip = s.chip;
  sim::SimAteccBus wire(chip);
  Middle middle(chip, wire);
  knd::drv::Atecc608 se(middle);
  knd::vault::AteccLimit limit(se);
  // Once: noticed, and written again.
  middle.swaps = 1;
  CHECK(limit.refill(owner_root(kWords).data()) == SeStatus::kOk);
  CHECK_EQ(middle.forged, 1);
  CHECK_EQ(guesses_left(chip), 10U);
  // Every time: his value stays, and the Key says that the refill failed.
  middle.swaps = 100;
  CHECK(limit.refill(owner_root(kWords).data()) == SeStatus::kNoAnswer);
  CHECK(middle.forged > 1);
  CHECK_EQ(guesses_left(chip), kUnlimited);
  // The next unlock without him puts it right.
  middle.swaps = 0;
  CHECK(limit.refill(owner_root(kWords).data()) == SeStatus::kOk);
  CHECK_EQ(guesses_left(chip), 10U);
}

// Everything together, in any order: his own firmware, ours, any flash image,
// raw commands, power cuts.
void thief_with_everything() {
  Key own_maker(fresh_state(9U));
  CHECK(own_maker.boot() == Status::kNotProvisioned);
  CHECK(own_maker.provision(kThirdPin, kThiefWords) == Status::kOk);
  const Image own = image_of(own_maker, kThiefWords, "");
  const Bytes own_flash = own_maker.flash.mem;
  const State s = vault_state();
  const Bytes blank(s.mem.size(), 0xFFU);
  std::uint32_t most = 0;
  for (std::uint64_t seed = 1; seed <= 12U; ++seed) {
    Dice dice(seed);
    Key k(s);
    const std::uint32_t before = k.chip.hmacs_answered;
    for (int i = 0; i < 80; ++i) {
      if (dice(4) == 0U) {
        k.wire.cut_mode = dice(2) == 0U ? Cut::kAfter : Cut::kTorn;
        k.wire.cut_at = k.wire.commands + static_cast<long>(dice(30));
      }
      char g[8];
      std::snprintf(g, sizeof(g), "g%u", i);
      const Pin guess(g);
      switch (dice(14)) {
        case 0: k.flash.mem = s.mem; (void)k.session.begin(); break;
        case 1: k.flash.mem = blank; (void)k.session.begin(); break;
        case 2: k.flash.mem = own_flash; (void)k.session.begin(); break;
        case 3: (void)k.session.begin(); break;
        case 4: (void)k.unlock(guess); break;
        case 5: (void)k.provision(guess, kThiefWords); break;
        case 6: (void)k.session.unlock_with_backup_key(kThiefWords.data()); break;
        case 7: (void)k.change_pin(guess); break;
        case 8: (void)finish_restore(k, own, guess); break;
        case 9: (void)k.session.wipe(); break;
        case 10: (void)k.session.release_chip(kThiefWords.data()); break;
        case 11: (void)k.limit.adopt(own.root.data()); break;
        case 12: (void)k.limit.settle(); break;
        default: {
          Raw t(k.chip);
          (void)t.hmac(2U, bind_message(pattern(static_cast<std::uint8_t>(i), 1)));
          break;
        }
      }
      k.wire.revive();
      k.flash.reboot();
    }
    const std::uint32_t got = k.chip.hmacs_answered - before;
    CHECK(got + guesses_left(k.chip) <= 10U);
    CHECK(factory_door(k.chip) == Door::kShut);
    most = std::max(most, got);
    k.flash.mem = s.mem;
    CHECK(k.boot() == Status::kOk);
    CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
    check_after_good_unlock(k, kWords);
    CHECK(k.unlock(kPin) == Status::kOk);
  }
  CHECK_EQ(most, 10U);
}

// Known and accepted (design review, finding 8): slot 2 keeps its secret for
// life. Somebody who copied the flash once and gets the Key again after the
// owner wiped it has the old vault and a chip that is free for all.
void old_dump_and_a_wiped_key() {
  const State then = vault_state();
  Key k(then);
  CHECK(k.boot() == Status::kOk && k.unlock(kPin) == Status::kOk);
  CHECK(k.session.wipe() == Status::kWiped);
  const State now = k.save();
  CHECK(factory_door(now.chip) == Door::kMatch);
  bool opened = false;
  CHECK_EQ(guess_until_open(now.chip, then.mem, 10U, opened), 10U);  // and then he refills with the public key
  CHECK(opened);
  // A new vault on the same chip shuts the door again: ten for old and new together.
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.provision(kNewPin, kOtherWords) == Status::kOk);
  CHECK(factory_door(k.chip) == Door::kShut);
  CHECK_EQ(guesses_left(k.chip), 10U);
}

// ------------------------------------------------------------------ what if the real chip is different?
using Tweak = std::function<void(sim::SimAtecc608&)>;

// The best a thief can do with this chip, with every trick of this file that
// needs no secret. `tape`: what somebody recorded on the bus earlier, or null.
std::uint32_t best_of_a_thief(const sim::SimAtecc608& chip, const std::vector<Raw::Proof>* tape, std::string& how) {
  std::uint32_t best = guesses_left(chip);
  how = "he just asks";
  auto better = [&](std::uint32_t n, const char* trick) {
    if (n <= best) return;
    best = n;
    how = trick;
  };
  if (best < kUnlimited && factory_door(chip) != Door::kShut) better(kUnlimited, "public factory key");
  if (best < kUnlimited) {
    sim::SimAtecc608 c = chip;
    Raw t(c);
    if (write_key_open(t)) better(guesses_left(c), "write key open without a proof");
  }
  if (best < kUnlimited) {  // slot 3 is a key he knows: what is in it can be read
    sim::SimAtecc608 c = chip;
    Raw t(c);
    Key32 match_as_key;
    std::copy_n(c.nvm.data[3], 32U, match_as_key.begin());
    if (t.prove(3U, match_as_key).status == 0 && write_key_open(t)) better(guesses_left(c), "proof of a public key");
  }
  for (unsigned key = 0; key < 16U && best < kUnlimited; ++key) {
    if (key == 2U) continue;
    sim::SimAtecc608 c = chip;
    Raw t(c);
    if (forge_with_nonce(t, 3U, key, match_block(2097120U))) better(guesses_left(c), "forged write (Nonce 0x8000)");
  }
  if (best < kUnlimited) {  // push the counter over the match: by hand, or with power cuts in a try
    sim::SimAtecc608 c = chip;
    Raw t(c);
    while (c.nvm.counter[0] <= le32_at(c.nvm.data[3]) && t.run(0x24U, 0x01U, 0U).status == 0) {}
    better(guesses_left(c), "counter pushed over the match");
  }
  if (best < kUnlimited) {
    sim::SimAtecc608 c = chip;
    Raw t(c);
    for (int i = 0; i < 45; ++i) {
      t.wire.cut_mode = Cut::kTorn;
      t.wire.cut_at = t.wire.commands;
      (void)t.run(0x47U, 0x04U, 2U);
      t.wire.revive();
    }
    better(guesses_left(c), "power cuts carry the counter over the match");
  }
  if (best < kUnlimited && tape != nullptr) {
    sim::SimAtecc608 c = chip;
    Raw t(c);
    for (const Raw::Proof& p : *tape) {
      if (!rebuild_nonce(t, p.rand_out, p.num_in)) continue;
      if (t.run(0x28U, 0x01U, p.key_slot, p.body).status == 0 && write_key_open(t)) {
        better(guesses_left(c), "replay of a recorded proof");
        break;
      }
    }
  }
  return best;
}

// How the Key behaves for its owner with such a chip.
struct Life {
  int bad = 0;          // things that should have worked
  int wrong_pins = 0;   // wrong PINs in a row before the Key stops asking
  std::uint32_t promised = 0;  // "n LEFT" on the screen just before that
  Status stop = Status::kOk;
};
Life life_with(const State& fresh) {
  Life l;
  Key k(fresh);
  auto must = [&l](bool ok) { l.bad += ok ? 0 : 1; };
  must(k.boot() == Status::kNotProvisioned);
  must(k.provision(kPin, kWords) == Status::kOk && k.session.limit_refilled());
  must(k.session.write_entry(0, entry("mail", "secret")) == Status::kOk);
  Dice dice(3);
  for (int i = 0; i < 25; ++i) {
    for (std::uint32_t w = dice(3); w > 0U; --w) must(k.unlock(kWrongPin) == Status::kWrongPin);
    must(k.unlock(kPin) == Status::kOk && k.session.limit_refilled());
  }
  must(k.change_pin(kNewPin) == Status::kOk && k.session.limit_refilled());
  must(k.unlock(kNewPin) == Status::kOk);
  if (!k.session.unlocked()) return l;  // nothing left to look at
  const Image im = image_of(k, kWords, "secret");
  k.session.lock();
  for (Status st = Status::kWrongPin; st == Status::kWrongPin;) {
    l.promised = k.session.tries_left();
    st = k.unlock(kWrongPin);
    if (st == Status::kWrongPin) ++l.wrong_pins;
    l.stop = st;
  }
  if (l.stop == Status::kWiped) {
    must(k.session.release_chip(kWords.data()) == Status::kOk);
  } else {
    must(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk && k.session.limit_refilled());
    must(k.unlock(kNewPin) == Status::kOk && entry_is(k, 0, "secret"));
    must(k.session.wipe() == Status::kWiped);
  }
  must(k.session.chip_free_for(nullptr) == Status::kOk);
  must(k.provision(kPin, kOtherWords) == Status::kOk && k.session.limit_refilled());
  must(k.store.stage_page(1U, im.page1.data()) == Status::kOk);
  must(k.session.release_chip(kOtherWords.data()) == Status::kOk);
  must(finish_restore(k, im, kNewPin) == Status::kOk && k.session.limit_refilled());
  must(k.unlock(kNewPin) == Status::kOk && k.session.limit_refilled() && entry_is(k, 0, "secret"));
  must(!k.chip.awake());
  return l;
}

struct Verdict {
  bool usable = false, safe = false;
  std::uint32_t normal = 0, worst = 0;
  int cuts = 0, open_cuts = 0, open_after_boot = 0;  // power cuts in an unlock that leave him without a limit
};

Verdict judge(const char* name, sim::AteccSimOptions opt, const Tweak& tweak, bool taped = false) {
  Verdict v;
  State fresh = fresh_state(1U, opt);
  tweak(fresh.chip);
  const Life life = life_with(fresh);
  v.usable = life.bad == 0;
  std::string how = "-", how_cut = "-";
  if (v.usable) {
    const Recorded r = life_on_tape([&](sim::SimAtecc608& c) {
      c.opt = opt;
      tweak(c);
    });
    v.normal = best_of_a_thief(r.now.chip, taped ? &r.proofs : nullptr, how);
    std::map<Bytes, std::uint32_t> seen;  // many cuts leave the same counter, match block and keys
    for (const Cut mode : {Cut::kBefore, Cut::kAfter, Cut::kTorn}) {
      for (long n = 0;; ++n) {
        Key k(r.now);
        (void)k.boot();
        k.wire.cut_mode = mode;
        k.wire.cut_at = k.wire.commands + n;
        (void)k.unlock(kPin);
        if (!k.wire.dead) break;
        const State cut = k.save();
        ++v.cuts;
        std::string h;
        const auto& nvm = cut.chip.nvm;
        Bytes look = le32(nvm.counter[0]);
        for (unsigned slot = 3U; slot <= 5U; ++slot) look.insert(look.end(), nvm.data[slot], nvm.data[slot] + 32);
        if (seen.find(look) == seen.end()) seen[look] = best_of_a_thief(cut.chip, nullptr, h);
        const std::uint32_t g = seen[look];
        if (g > v.worst) {
          v.worst = g;
          how_cut = h;
        }
        if (g < kUnlimited) continue;
        ++v.open_cuts;
        Key b(cut);
        (void)b.boot();
        if (best_of_a_thief(b.chip, nullptr, h) >= kUnlimited) ++v.open_after_boot;
      }
    }
  }
  v.safe = v.usable && v.normal <= 10U && v.worst <= 41U;
  auto number = [](std::uint32_t n) { return n >= kUnlimited ? std::string("no limit") : std::to_string(n); };
  std::printf("  %-34s %-8s", name, !v.usable ? "UNUSABLE" : v.safe ? "safe" : "UNSAFE");
  if (!v.usable) {
    std::printf(" %d things failed in an ordinary life\n", life.bad);
    return v;
  }
  std::printf(" %-8s %-8s %3d/%-3d %3d   %2d wrong PINs, then %s (screen: %u left)\n", number(v.normal).c_str(),
              number(v.worst).c_str(), v.open_cuts, v.cuts, v.open_after_boot, life.wrong_pins,
              life.stop == Status::kWiped ? "WIPED" : life.stop == Status::kChipLimit ? "CHIP LIMIT" : "an error",
              life.promised);
  if (!v.safe) std::printf("      how: %s; after a cut: %s\n", how.c_str(), how_cut.c_str());
  return v;
}

void chip_table() {
  // Where the simulator has to guess about TempKey it takes the bad case; for
  // the other rows assume the good one, so that each row shows one thing.
  const Tweak hoped = [](sim::SimAtecc608& c) { c.sha_tempkey_random = false; };
  const sim::AteccSimOptions plain;
  std::printf("  if the chip ...                    verdict  guesses  cut      open  boot  for the owner\n");
  Verdict v = judge("is what we think", plain, hoped);
  CHECK(v.usable && v.safe && v.normal == 10U && v.worst == 41U);

  sim::AteccSimOptions o;
  o.hmac_final_cost = 1U;
  v = judge("counts the finalize too", o, hoped);
  CHECK(v.usable && v.safe && v.normal == 5U && v.worst == 20U);
  o = plain;
  o.hmac_start_cost = 2U;
  v = judge("counts two per start", o, hoped);
  CHECK(v.usable && v.safe && v.normal == 5U && v.worst == 20U);
  o = plain;
  o.bad_match_refuses = false;
  v = judge("has no limit on a torn match", o, hoped);
  CHECK(v.usable && !v.safe && v.normal == 10U && v.worst == kUnlimited);
  CHECK(v.open_cuts == 1 && v.open_after_boot == 1);  // the match write itself, and no boot repairs it
  o = plain;
  o.counter_stops_at_match = false;
  v = judge("counts on above the match", o, hoped);
  CHECK(v.usable && v.safe && v.normal == 10U && v.worst == 41U);
  const Tweak reopens = [&](sim::SimAtecc608& c) {
    hoped(c);
    c.defects.works_above_match = true;
  };
  v = judge("answers again above the match", plain, reopens);
  CHECK(v.usable && v.safe);  // as long as nothing carries the counter there
  v = judge("  and counts on above it", o, reopens);
  CHECK(v.usable && !v.safe && v.normal == kUnlimited);
  o = plain;
  o.power_cut_extra_counts = 3U;
  v = judge("  and a power cut can add counts", o, reopens);
  CHECK(v.usable && !v.safe && v.normal == kUnlimited);
  v = judge("adds 3 counts in a power cut", o, hoped);
  CHECK(v.usable && v.safe && v.normal == 10U && v.worst <= 41U);
  o = plain;
  o.other_commands_count = false;
  v = judge("doesn't count KDF, MAC, GenDig ...", o, hoped);
  CHECK(v.usable && v.safe && v.normal == 10U && v.worst == 41U);
  v = judge("wants zeros in the match block", plain, [&](sim::SimAtecc608& c) {
    hoped(c);
    c.defects.spare_match_bytes_matter = true;
  });
  CHECK(v.usable && v.safe);
  v = judge("drops the GenDig mark (Nonce 8000)", plain, [&](sim::SimAtecc608& c) {
    hoped(c);
    c.nonce_calc_keeps_flags = false;
  });
  CHECK(v.usable && v.safe);
  v = judge("ignores ReqAuth", plain, [&](sim::SimAtecc608& c) {
    hoped(c);
    c.defects.req_auth_ignored = true;
  });
  CHECK(v.usable && !v.safe && v.normal == kUnlimited);
  v = judge("takes the proof of any slot", plain, [&](sim::SimAtecc608& c) {
    hoped(c);
    c.defects.any_auth_key = true;
  });
  CHECK(v.usable && !v.safe && v.normal == kUnlimited);
  v = judge("takes a proof twice", plain, [&](sim::SimAtecc608& c) {
    hoped(c);
    c.defects.auth_survives_use = true;
  });
  CHECK(v.usable && v.safe);  // the Key puts it to sleep after a refill
  v = judge("  and remembers it asleep", plain, [&](sim::SimAtecc608& c) {
    hoped(c);
    c.defects.auth_survives_use = c.defects.auth_survives_sleep = true;
  });
  CHECK(v.usable && !v.safe && v.normal == kUnlimited);
  const Tweak sha_random = [&](sim::SimAtecc608& c) {
    hoped(c);
    c.sha_tempkey_random = true;
  };
  v = judge("takes a SHA result as random", plain, sha_random);
  CHECK(v.usable && v.safe);
  v = judge("  and the bus was recorded before", plain, sha_random, true);
  CHECK(v.usable && !v.safe && v.normal == kUnlimited);
  for (const std::uint32_t scale : {120U, 140U}) {
    o = plain;
    o.exec_us_scale_percent = scale;
    v = judge(scale == 120U ? "is 20 % slower than its table" : "is 40 % slower than its table", o, hoped);
    CHECK(v.usable && v.safe && v.normal == 10U && v.worst == 41U);
  }
  // Where does "slower" end?
  std::uint32_t last_good = 0;
  for (std::uint32_t scale = 130U; scale <= 200U; scale += 10U) {
    o = plain;
    o.exec_us_scale_percent = scale;
    if (life_with(fresh_state(1U, o)).bad != 0) break;
    last_good = scale;
  }
  std::uint32_t shortest = 700000U;
  for (std::uint32_t us = 600000U; us >= 200000U; us -= 40000U) {
    o = plain;
    o.watchdog_us = us;
    if (life_with(fresh_state(1U, o)).bad != 0) break;
    shortest = us;
  }
  std::printf("  still works with execution times at %u %% of the table, or with a watchdog of %u ms\n", last_good,
              shortest / 1000U);
  CHECK(last_good >= 140U && shortest <= 600000U);
}

// ------------------------------------------------------------------ the end of the counter, and jumps
void worn_out() {
  State s = vault_state();
  s.chip.nvm.counter[0] = 2097120U - 64U - 10U;  // three refills from the end
  const Bytes near_end = match_block(2097120U - 64U);
  std::copy(near_end.begin(), near_end.end(), s.chip.nvm.data[3]);
  Key k(s);
  CHECK(k.boot() == Status::kOk);
  int refilled = 0, still_open = 0;
  Status st = Status::kOk;
  for (int i = 0; i < 40; ++i) {
    st = k.unlock(kPin);
    if (st != Status::kOk) break;
    CHECK(entry_is(k, 0, "secret"));
    if (k.session.limit_refilled()) {
      CHECK_EQ(still_open, 0);
      ++refilled;
    } else {
      ++still_open;
      CHECK_EQ(k.session.tries_left(), 10U - static_cast<std::uint32_t>(still_open));  // the screen counts down
    }
  }
  CHECK_EQ(refilled, 2);
  CHECK_EQ(still_open, 10);
  CHECK(st == Status::kChipLimit);
  CHECK_EQ(k.strikes.outstanding(), 0U);
  CHECK_EQ(guesses_left(k.chip), 0U);
  // The words open it for good; a new PIN or a new vault needs a new chip, and
  // the Key says so instead of losing anything.
  CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
  CHECK(entry_is(k, 0, "secret") && !k.session.limit_refilled());
  CHECK_EQ(k.session.tries_left(), 0U);
  CHECK(k.change_pin(kNewPin) == Status::kBinderError);
  const Image im = image_of(k, kWords, "secret");
  CHECK(finish_restore(k, im, kNewPin) == Status::kBinderError);
  CHECK(k.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
  CHECK(entry_is(k, 0, "secret"));
  CHECK(k.session.wipe() == Status::kWiped);
  CHECK(k.boot() == Status::kNotProvisioned);
  CHECK(k.provision(kPin, kOtherWords) == Status::kBinderError);
  CHECK(!k.store.provisioned());
  // The last counts are no gift either: raise the counter to its very end.
  Raw t(k.chip);
  while (t.run(0x24U, 0x01U, 0U).status == 0) {}
  CHECK_EQ(guesses_left(k.chip), 0U);
  std::printf("  end of the counter: %d refills, %d more unlocks without one, then the words only\n", refilled,
              still_open);

  // A counter that jumps when power fails: past the match, or right to its end.
  for (const std::uint32_t jump : {8U, 40U, 5000U}) {
    State j = vault_state();
    j.chip.opt.power_cut_extra_counts = jump;
    Key u(j);
    CHECK(u.boot() == Status::kOk);
    u.wire.cut_mode = Cut::kTorn;
    u.wire.cut_at = u.wire.commands + 2;  // the HMAC start
    CHECK(u.unlock(kPin) != Status::kOk);
    CHECK(u.count() == j.chip.nvm.counter[0] + 1U + jump);
    CHECK(u.boot() == Status::kOk);
    CHECK(guesses_left(u.chip) <= 10U);
    if (jump < 9U) {
      CHECK(u.unlock(kPin) == Status::kOk);
    } else {
      CHECK(u.unlock(kPin) == Status::kChipLimit);
      CHECK(u.session.unlock_with_backup_key(kWords.data()) == Status::kOk);
    }
    CHECK(chip_is_good(u.chip, kWords));
    CHECK(u.unlock(kPin) == Status::kOk);
  }
}

// ------------------------------------------------------------------ time
struct Took {
  std::uint64_t us = 0, awake = 0;
};
Took time_of(const State& s, std::uint32_t scale, const std::function<void(Key&)>& prepare,
             const std::function<bool(Key&)>& op) {
  Key k(s);
  k.chip.opt.exec_us_scale_percent = scale;
  prepare(k);
  k.bus.longest_awake_us = 0;
  const std::uint64_t t0 = k.wire.now_us;
  CHECK(op(k));
  CHECK(!k.chip.awake());
  CHECK(polite(k.chip));  // no 0xEE, no expired watchdog
  return Took{k.wire.now_us - t0, k.bus.longest_awake_us};
}

void timing() {
  const State vault = vault_state();
  const Key32 root = owner_root(kWords);
  const std::function<void(Key&)> none = [](Key&) {};
  auto count_at = [](std::uint32_t below) {
    return [below](Key& k) { k.chip.nvm.counter[0] = k.match() - below; };
  };
  const Key32 in = pattern(3, 5);
  struct Row {
    const char* name;
    State s;
    std::function<void(Key&)> prepare;
    std::function<bool(Key&)> op;
  };
  const std::vector<Row> rows = {
      {"tries_left", vault, none,
       [](Key& k) {
         std::uint32_t n = 0;
         return k.limit.tries_left(n) && n == 10U;
       }},
      {"settle, nothing to do", vault, none, [](Key& k) { return k.limit.settle() == SeStatus::kOk; }},
      {"settle, after the worst cut", vault, count_at(41U), [](Key& k) { return k.limit.settle() == SeStatus::kOk; }},
      {"check_setup", vault, none, [](Key& k) { return k.limit.check_setup() == SeStatus::kOk; }},
      {"bind", vault, none,
       [&](Key& k) {
         Key32 out;
         return k.limit.bind(in.data(), out.data());
       }},
      {"refill, best", vault, none, [&](Key& k) { return k.limit.refill(root.data()) == SeStatus::kOk; }},
      {"refill, worst", vault, count_at(9U), [&](Key& k) { return k.limit.refill(root.data()) == SeStatus::kOk; }},
      {"refill, not the owner", vault, none,
       [&](Key& k) { return k.limit.refill(nullptr) == SeStatus::kRefused; }},
      {"adopt a free chip", fresh_state(), none,
       [&](Key& k) { return k.limit.adopt(root.data()) == SeStatus::kOk; }},
      {"release", vault, none, [&](Key& k) { return k.limit.release(root.data()) == SeStatus::kOk; }},
      {"unlock, whole (without the KDF)", vault, [](Key& k) { (void)k.session.begin(); },
       [](Key& k) { return k.unlock(kPin) == Status::kOk; }},
      {"boot, whole", vault, none, [](Key& k) { return k.session.begin() == Status::kOk; }},
  };
  std::printf("  time in ms                            table  longest awake   +40 %%  longest awake\n");
  for (const Row& r : rows) {
    const Took a = time_of(r.s, 100U, r.prepare, r.op), b = time_of(r.s, 140U, r.prepare, r.op);
    std::printf("  %-34s %8.0f %14.0f %8.0f %14.0f\n", r.name, static_cast<double>(a.us) / 1000.0,
                static_cast<double>(a.awake) / 1000.0, static_cast<double>(b.us) / 1000.0,
                static_cast<double>(b.awake) / 1000.0);
    CHECK(a.awake < 500000U);
    CHECK(b.awake < 600000U);  // 0.7 s is the shortest watchdog of any chip
  }
}

// How long is a vault with entries under the public key during a Restore? Flash
// takes real time too: 22 ms per page and 0.09 ms per double word (typical
// values of the STM32L431 data sheet).
void restore_window() {
  Key src(fresh_state(2U));
  CHECK(src.boot() == Status::kNotProvisioned && src.provision(kPin, kOtherWords) == Status::kOk);
  CHECK(src.session.write_entry(0, entry("bank", "restored")) == Status::kOk);
  const Image im = image_of(src, kOtherWords, "restored");
  for (const bool blank : {false, true}) {
    Key k(blank ? fresh_state() : vault_state());
    (void)k.boot();
    if (!blank) CHECK(k.session.release_chip(kWords.data()) == Status::kOk);
    CHECK(k.store.stage_page(1U, im.page1.data()) == Status::kOk);
    CHECK(finish_restore(k, im, kNewPin) == Status::kOk);
    const KeyBus::Window& w = k.bus.window;
    CHECK(w.closed);
    std::printf("  Restore %s: chip free with a vault in flash for about %.1f s (bus %.1f s, %d page erases)\n",
                blank ? "on a blank Key" : "over another vault", static_cast<double>(w.bus_us) / 1e6 + w.erases * 0.022,
                static_cast<double>(w.bus_us) / 1e6, w.erases);
  }
}
}  // namespace

int main() {
  normal_life();
  ten_guesses_and_fortyone();
  words_save_the_day();
  flash_rollback();
  kdf_around_the_counter();
  every_other_command();
  somebody_in_the_middle();
  thief_with_everything();
  old_dump_and_a_wiped_key();
  chip_table();
  worn_out();
  timing();
  restore_window();
  return check::finish("vault_test_pin_limit_stack");
}
