// Key-side Restore (RestoreReceiver + VaultSession::finish_restore) and the
// BIP-39 Backup Key words.
#include <cstring>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/vault/backup_image.hpp"
#include "knd/vault/bip39.hpp"
#include "knd/vault/ir_link.hpp"
#include "knd/vault/restore_receiver.hpp"
#include "sim_hal.hpp"

using namespace knd::vault;
using knd::proto::IrFrameType;
namespace bip39 = knd::bip39;

namespace {
using Bytes = std::vector<std::uint8_t>;
const std::uint8_t kPinA[] = {'1', '1', '2', '2', '3', '3'};
const std::uint8_t kPinB[] = {'9', '8', '7', '6', '5', '4', '3', '2'};
const std::uint8_t kPinNew[] = {'5', '5', '5', '1', '1', '1'};

Bytes hex(const char* h) {
  Bytes out;
  for (std::size_t i = 0; h[i] && h[i + 1]; i += 2) {
    out.push_back(static_cast<std::uint8_t>(std::stoi(std::string(h + i, 2), nullptr, 16)));
  }
  return out;
}

std::string words_of(const std::uint8_t key[32]) {
  std::uint16_t idx[24];
  bip39::key_to_words(key, idx);
  std::string s;
  for (int i = 0; i < 24; ++i) {
    char w[9];
    bip39::word(idx[i], w);
    if (i) s += ' ';
    s += w;
  }
  return s;
}

void bip39_vectors() {
  struct V { const char* hex; const char* words; };
  // Official BIP-39 256-bit test vectors (trezor/python-mnemonic vectors.json).
  const V v[] = {
      {"0000000000000000000000000000000000000000000000000000000000000000",
       "abandon abandon abandon abandon abandon abandon abandon abandon abandon abandon abandon abandon "
       "abandon abandon abandon abandon abandon abandon abandon abandon abandon abandon abandon art"},
      {"7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f7f",
       "legal winner thank year wave sausage worth useful legal winner thank year wave sausage worth "
       "useful legal winner thank year wave sausage worth title"},
      {"8080808080808080808080808080808080808080808080808080808080808080",
       "letter advice cage absurd amount doctor acoustic avoid letter advice cage absurd amount doctor "
       "acoustic avoid letter advice cage absurd amount doctor acoustic bless"},
      {"ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff",
       "zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo zoo vote"},
      {"68a79eaca2324873eacc50cb9c6eca8cc68ea5d936f98787c60c7ebc74e6ce7c",
       "hamster diagram private dutch cause delay private meat slide toddler razor book happy fancy "
       "gospel tennis maple dilemma loan word shrug inflict delay length"},
  };
  for (const V& t : v) {
    const Bytes key = hex(t.hex);
    CHECK(words_of(key.data()) == t.words);
    std::uint16_t idx[24];
    bip39::key_to_words(key.data(), idx);
    std::uint8_t back[32];
    CHECK(bip39::words_to_key(idx, back));
    CHECK_MEM(back, key.data(), 32);
    // Any single changed word is caught by the checksum most of the time;
    // changing the last word to its neighbour always changes the checksum bits.
    idx[23] = static_cast<std::uint16_t>(idx[23] ^ 1U);
    CHECK(!bip39::words_to_key(idx, back));
  }
  char w[9];
  CHECK_EQ(bip39::word(0, w), 7U);
  CHECK(std::strcmp(w, "abandon") == 0);
  CHECK(bip39::word(2047, w) == 3U && std::strcmp(w, "zoo") == 0);
  CHECK_EQ(bip39::find("abstract"), 7);
  CHECK_EQ(bip39::find("zoo"), 2047);
  CHECK_EQ(bip39::find("act"), bip39::find("act"));
  CHECK(bip39::find("act") >= 0);
  CHECK_EQ(bip39::find("xyzzy"), -1);
  std::uint16_t f = 0, l = 0;
  bip39::prefix_range("aban", 4, f, l);
  CHECK(f == 0 && l == 1);
  bip39::prefix_range("zo", 2, f, l);
  CHECK(l == 2048 && l - f >= 2);
}

// Types `target` on the letter wheel the way a user would: scroll to each
// letter, then pick from the list. Returns the number of button presses.
int type_word(bip39::WordEntry& we, const char* target) {
  int presses = 0;
  std::size_t i = 0;
  while (we.mode() == bip39::WordEntry::Mode::kLetters) {
    while (we.current_letter() != target[i]) {
      we.next();
      ++presses;
    }
    we.select();
    ++presses;
    ++i;
  }
  char w[9];
  for (int guard = 0; guard < 64; ++guard) {
    bip39::word(static_cast<std::uint16_t>(we.list_first() + we.list_pos()), w);
    if (std::strcmp(w, target) == 0) break;
    we.next();
    ++presses;
  }
  we.select();
  return presses + 1;
}

void word_entry() {
  const Bytes key = hex("68a79eaca2324873eacc50cb9c6eca8cc68ea5d936f98787c60c7ebc74e6ce7c");
  std::uint16_t idx[24];
  bip39::key_to_words(key.data(), idx);
  bip39::WordEntry we;
  we.reset();
  int presses = 0;
  for (int i = 0; i < 24; ++i) {
    char w[9];
    bip39::word(idx[i], w);
    presses += type_word(we, w);
    CHECK_EQ(we.words_done(), static_cast<std::size_t>(i + 1));
  }
  CHECK(we.mode() == bip39::WordEntry::Mode::kDone);
  std::uint8_t out[32];
  CHECK(we.key(out));
  CHECK_MEM(out, key.data(), 32);
  std::printf("  24 words on the letter wheel: %d presses\n", presses);
  // Back removes the last word; retyping it gives the same key.
  CHECK(we.back());
  CHECK_EQ(we.words_done(), 23U);
  CHECK(!we.key(out));
  char w[9];
  bip39::word(idx[23], w);
  type_word(we, w);
  CHECK(we.key(out));
  // A wrong last word fails the checksum.
  CHECK(we.back());
  bip39::word(static_cast<std::uint16_t>(idx[23] ^ 1U), w);
  type_word(we, w);
  CHECK(!we.key(out));
  // Short word that prefixes longer ones ("act") can be picked.
  we.reset();
  type_word(we, "act");
  CHECK_EQ(we.indices()[0], static_cast<std::uint16_t>(bip39::find("act")));
  // Letters that lead nowhere are skipped: after "x" only valid next letters.
  we.reset();
  while (we.current_letter() != 'z') we.next();
  we.select();  // "z": zebra, zero, zone, zoo -> list straight away
  CHECK(we.mode() == bip39::WordEntry::Mode::kList);
  CHECK_EQ(we.list_count(), 4U);
  CHECK(we.back());
  CHECK(we.mode() == bip39::WordEntry::Mode::kLetters);
  CHECK(!we.back());  // nothing left
}

// ------------------------------------------------------------------ Restore

struct Key {
  sim::SimFlash flash;
  sim::SimTrng trng;
  sim::SimBattery batt;
  sim::SimBinder binder;
  VaultStore store{flash, batt, trng};
  StrikeLog strikes{flash, batt};
  VaultSession session{store, strikes, trng, binder};
  RestoreReceiver rx{store, flash};

  explicit Key(std::uint64_t seed, std::uint8_t binder_byte) {
    trng.state ^= seed;
    binder.secret[5] = binder_byte;  // each Key has its own ATECC608B secret
    (void)session.begin();
  }
  void reboot() {
    flash.reboot();
    rx.cancel();
    session.lock();
    (void)session.begin();
  }
};

EntryPlaintext entry(const char* label, const char* pw) {
  EntryPlaintext e{};
  e.entry_flags = kFlagOccupied;
  std::strncpy(e.label, label, sizeof(e.label) - 1);
  std::strncpy(e.password, pw, sizeof(e.password) - 1);
  return e;
}

// Source Key with a few entries and several commits (generation > 1).
struct Source {
  Key k{0xA11CEULL, 0x11};
  std::uint8_t backup_key[32];
  Bytes image;
  std::uint8_t sha[32];
  Source() {
    CHECK(k.trng.fill(backup_key, 32));
    CHECK(k.session.provision(kPinA, sizeof(kPinA), backup_key, 64) == Status::kOk);
    CHECK(k.session.write_entry(0, entry("mail", "pw-mail-123")) == Status::kOk);
    CHECK(k.session.write_entry(17, entry("bank", "pw-bank-456")) == Status::kOk);
    CHECK(k.session.write_entry(495, entry("last", "pw-last-789")) == Status::kOk);
    CHECK(k.session.write_entry(0, entry("mail", "pw-mail-NEW")) == Status::kOk);
    VaultImage img(k.store, k.flash);
    CHECK(img.prepare(k.session) == Status::kOk);
    image.resize(kImageBytes);
    img.read(0, image.data(), image.size());
    knd::crypto::sha256(image.data(), image.size(), sha);
  }
};

Bytes frame(IrFrameType t, std::uint16_t seq, std::uint16_t total, const std::uint8_t* p, std::size_t n) {
  Bytes out(kIrMaxFrame);
  out.resize(encode_ir_frame(t, seq, total, p, n, out.data(), out.size()));
  return out;
}

// Minimal Dock-side sender for Key-only tests (the real Dock is in
// firmware/dock tests). `drop_every`: lose every Nth frame in each direction.
struct MiniDock {
  const Bytes& img;
  const std::uint8_t* sha;
  int drop_every = 0;
  int count = 0;
  std::uint32_t now = 1000;

  bool drop() { return drop_every > 0 && (++count % drop_every) == 0; }

  // Delivers `f` to the Key; returns the parsed reply if one got back.
  bool exchange(Key& key_dev, const Bytes& f, IrFrame& reply) {
    now += 70;  // ~ one frame at 9600 baud
    if (drop()) return false;
    IrParser p;
    IrFrame in{};
    bool got = false;
    for (auto b : f) got = p.feed(b, in) || got;
    if (!got) return false;
    std::uint8_t out[kIrMaxFrame];
    const std::size_t n = key_dev.rx.on_frame(in, now, out, sizeof(out));
    if (n == 0 || drop()) return false;
    IrParser q;
    bool ok = false;
    for (std::size_t i = 0; i < n; ++i) ok = q.feed(out[i], reply) || ok;
    return ok;
  }

  // Runs the whole transfer; `stop_after` chunks then the Key is "lifted".
  void run(Key& k, long stop_after = -1) {
    const std::uint16_t chunks = static_cast<std::uint16_t>((img.size() + 63) / 64);
    std::uint8_t hello[38];
    const std::uint32_t total = static_cast<std::uint32_t>(img.size());
    std::memcpy(hello, &total, 4);
    std::memcpy(hello + 4, &chunks, 2);
    std::memcpy(hello + 6, sha, 32);
    IrFrame r{};
    for (int i = 0; i < 1000; ++i) {
      if (exchange(k, frame(IrFrameType::kHelloRestore, 0xFFFF, chunks, hello, 38), r) &&
          r.type == IrFrameType::kAck && r.seq == 0xFFFF) break;
    }
    for (std::uint16_t s = 0; s < chunks; ++s) {
      if (stop_after >= 0 && s >= stop_after) return;
      const std::size_t off = s * 64U;
      const std::size_t n = img.size() - off < 64 ? img.size() - off : 64;
      for (int tries = 0;; ++tries) {
        if (tries >= 1000) return;  // Key stopped answering (failed): Dock gives up
        if (exchange(k, frame(IrFrameType::kDataChunk, s, chunks, img.data() + off, n), r) &&
            r.type == IrFrameType::kAck && r.seq == s) break;
      }
    }
  }
};

void restore_blank_key_words_on_key() {
  Source src;
  Key dst(0xB0BULL, 0x22);
  CHECK(!dst.store.provisioned());
  dst.rx.start(500);
  MiniDock dock{src.image, src.sha};
  dock.run(dst);
  CHECK(dst.rx.state() == RestoreReceiver::State::kNeedWords);  // straight to the words (D4)
  char fp[8], fp_src[8];
  dst.rx.fingerprint(fp);
  backup_fingerprint(src.sha, fp_src);
  CHECK(std::strcmp(fp, fp_src) == 0);
  CHECK(dst.rx.poll(dock.now + 60000) == RestoreReceiver::State::kNeedWords);  // no timeout while typing
  // Wrong words first, then the right ones.
  std::uint8_t wrong[32];
  std::memcpy(wrong, src.backup_key, 32);
  wrong[0] ^= 1U;
  CHECK(dst.rx.verify(wrong) == Status::kAuthFailed);
  CHECK(dst.rx.state() == RestoreReceiver::State::kNeedWords);
  CHECK(dst.rx.verify(src.backup_key) == Status::kOk);
  CHECK(dst.rx.state() == RestoreReceiver::State::kVerified);
  CHECK(!dst.store.provisioned());  // nothing live until commit
  CHECK(dst.rx.commit(dst.session, kPinNew, sizeof(kPinNew)) == Status::kOk);
  CHECK(dst.session.unlocked());
  EntryPlaintext e{};
  CHECK(dst.session.read_entry(0, e) == Status::kOk);
  CHECK(std::strcmp(e.password, "pw-mail-NEW") == 0);
  CHECK(dst.session.read_entry(495, e) == Status::kOk);
  CHECK(std::strcmp(e.label, "last") == 0);
  CHECK(dst.session.read_entry(5, e) == Status::kEmpty);
  CHECK(dst.store.header().generation > src.k.store.header().generation);
  // After a power cycle: the new PIN opens it on THIS Key; the old Key's PIN
  // does not, and the 24 words still do.
  dst.reboot();
  CHECK(dst.session.unlock(kPinA, sizeof(kPinA)) == Status::kWrongPin);
  CHECK(dst.session.unlock(kPinNew, sizeof(kPinNew)) == Status::kOk);
  CHECK(dst.session.read_entry(17, e) == Status::kOk);
  CHECK(std::strcmp(e.password, "pw-bank-456") == 0);
  CHECK(dst.session.write_entry(3, entry("new", "after-restore")) == Status::kOk);
  CHECK(dst.session.read_entry(3, e) == Status::kOk);
  dst.reboot();
  CHECK(dst.session.unlock_with_backup_key(src.backup_key) == Status::kOk);
  CHECK(dst.session.attempts_left() == kMaxPinAttempts);
}

void restore_lossy_link_no_words_over_ir() {
  Source src;
  Key dst(0xC0FFEEULL, 0x33);
  dst.rx.start(0);
  MiniDock dock{src.image, src.sha, 7};
  dock.run(dst);
  // Security D4 (2026-12-14): the image arrives and the Key asks for all 24
  // words on its own buttons; nothing about the words comes over IR.
  CHECK(dst.rx.state() == RestoreReceiver::State::kNeedWords);
  CHECK(dst.rx.verify(nullptr) == Status::kInvalidArgument);  // never without all 24 words
  // A frame with the retired IR_RESTORE_WORDS type (0x21) is ignored.
  std::uint8_t junk[24] = {};
  IrFrame r{};
  CHECK(!dock.exchange(dst, frame(static_cast<IrFrameType>(0x21U), 0xFFFE, 0, junk, 24), r));
  CHECK(dst.rx.state() == RestoreReceiver::State::kNeedWords);
  CHECK(dst.rx.verify(src.backup_key) == Status::kOk);
  CHECK(dst.rx.commit(dst.session, kPinNew, sizeof(kPinNew)) == Status::kOk);
  EntryPlaintext e{};
  CHECK(dst.session.read_entry(17, e) == Status::kOk);
}

void restore_over_existing_vault() {
  Source src;
  Key dst(0xE1ULL, 0x55);
  std::uint8_t own_key[32] = {0x0E};
  CHECK(dst.session.provision(kPinB, sizeof(kPinB), own_key, 64) == Status::kOk);
  CHECK(dst.session.write_entry(17, entry("old", "old-secret-xyz")) == Status::kOk);
  // Copy of the old ciphertext page, to prove it is scrubbed afterwards.
  EncryptedSlot old_raw;
  dst.store.read_raw_slot(17, old_raw);

  // Lifted half way: live vault untouched, staging erased.
  dst.rx.start(0);
  MiniDock half{src.image, src.sha};
  half.run(dst, 500);
  CHECK(dst.rx.state() == RestoreReceiver::State::kReceiving);
  CHECK(dst.rx.poll(half.now + RestoreReceiver::kIdleTimeoutMs) == RestoreReceiver::State::kFailed);
  for (std::uint32_t p = 1; p < kPagesPerBank; ++p) {
    bool blank = true;
    const std::uint8_t* pg = dst.flash.at(knd::hw::kFlashBaseAddr + dst.store.staging_page(p) * 2048U);
    for (int i = 0; i < 2048; ++i) blank = blank && pg[i] == 0xFF;
    CHECK(blank);
  }
  EntryPlaintext e{};
  CHECK(dst.session.read_entry(17, e) == Status::kOk);
  CHECK(std::strcmp(e.password, "old-secret-xyz") == 0);

  // Power cut mid-transfer: after reboot the old vault opens with the old PIN.
  dst.rx.start(0);
  MiniDock part{src.image, src.sha};
  part.run(dst, 300);
  dst.reboot();
  CHECK(dst.session.unlock(kPinB, sizeof(kPinB)) == Status::kOk);
  CHECK(dst.session.read_entry(17, e) == Status::kOk);
  CHECK(std::strcmp(e.password, "old-secret-xyz") == 0);
  // ...and a later edit still works with stale staging data around.
  CHECK(dst.session.write_entry(18, entry("x", "y")) == Status::kOk);

  // Full restore: replaces the vault; old ciphertext gone from flash.
  dst.rx.start(0);
  MiniDock full{src.image, src.sha};
  full.run(dst);
  CHECK(dst.rx.verify(src.backup_key) == Status::kOk);
  CHECK(dst.session.release_chip(own_key) == Status::kOk);
  CHECK(dst.rx.commit(dst.session, kPinNew, sizeof(kPinNew)) == Status::kOk);
  CHECK(dst.session.read_entry(17, e) == Status::kOk);
  CHECK(std::strcmp(e.password, "pw-bank-456") == 0);
  CHECK(dst.session.read_entry(18, e) == Status::kEmpty);
  bool leaked = false;
  for (std::size_t i = 0; i + sizeof(old_raw) <= dst.flash.mem.size(); i += 8) {
    if (std::memcmp(dst.flash.mem.data() + i, &old_raw, sizeof(old_raw)) == 0) leaked = true;
  }
  CHECK(!leaked);
  dst.reboot();
  CHECK(dst.session.unlock(kPinB, sizeof(kPinB)) == Status::kWrongPin);
  CHECK(dst.session.unlock(kPinNew, sizeof(kPinNew)) == Status::kOk);
}

void damaged_or_wrong_image() {
  Source src;
  // A data byte changed and the SHA-256 recomputed (so the link checks pass):
  // the file MAC catches it and nothing is committed.
  Bytes bad = src.image;
  bad[192 + 2048 * 3 + 100] ^= 0x01U;
  std::uint8_t bad_sha[32];
  knd::crypto::sha256(bad.data(), bad.size(), bad_sha);
  Key dst(0xF1ULL, 0x66);
  dst.rx.start(0);
  MiniDock d{bad, bad_sha};
  d.run(dst);
  CHECK(dst.rx.state() == RestoreReceiver::State::kNeedWords);
  CHECK(dst.rx.verify(src.backup_key) == Status::kAuthFailed);
  CHECK(dst.rx.state() == RestoreReceiver::State::kFailed);
  CHECK(dst.rx.commit(dst.session, kPinNew, sizeof(kPinNew)) == Status::kInvalidArgument);
  CHECK(!dst.store.provisioned());

  // SHA-256 in the HELLO doesn't match the data: rejected at the end of the stream.
  Key dst2(0xF2ULL, 0x77);
  std::uint8_t wrong_sha[32];
  std::memcpy(wrong_sha, src.sha, 32);
  wrong_sha[9] ^= 1U;
  dst2.rx.start(0);
  MiniDock d2{src.image, wrong_sha};
  d2.run(dst2);
  CHECK(dst2.rx.state() == RestoreReceiver::State::kFailed);
  CHECK(dst2.rx.error() == Status::kAuthFailed);

  // Wrong size in the HELLO: refused at once.
  Key dst3(0xF3ULL, 0x78);
  Bytes small(1000, 0xAA);
  std::uint8_t ssha[32];
  knd::crypto::sha256(small.data(), small.size(), ssha);
  dst3.rx.start(0);
  MiniDock d3{small, ssha};
  d3.run(dst3);
  CHECK(dst3.rx.state() == RestoreReceiver::State::kFailed);

  // Low battery while staging: stops, staging erased.
  Key dst4(0xF4ULL, 0x79);
  dst4.batt.mv = 1000;
  dst4.rx.start(0);
  MiniDock d4{src.image, src.sha};
  d4.run(dst4, 100);
  CHECK(dst4.rx.state() == RestoreReceiver::State::kFailed);
  CHECK(dst4.rx.error() == Status::kLowBattery);
}

void commit_power_cut() {
  Source src;
  int cuts = 0;
  for (long cut = 0; cut < 200; ++cut) {
    Key dst(0x1234ULL + static_cast<std::uint64_t>(cut), 0x5A);
    std::uint8_t own_key[32] = {0x0F};
    CHECK(dst.session.provision(kPinB, sizeof(kPinB), own_key, 64) == Status::kOk);
    CHECK(dst.session.write_entry(17, entry("old", "old-secret")) == Status::kOk);
    dst.rx.start(0);
    MiniDock d{src.image, src.sha};
    d.run(dst);
    CHECK(dst.rx.verify(src.backup_key) == Status::kOk);
    CHECK(dst.session.release_chip(own_key) == Status::kOk);
    dst.flash.ops_until_cut = cut;
    const Status st = dst.rx.commit(dst.session, kPinNew, sizeof(kPinNew));
    const bool was_cut = dst.flash.dead;
    dst.reboot();
    const bool old_ok = dst.session.unlock(kPinB, sizeof(kPinB)) == Status::kOk;
    EntryPlaintext e{};
    if (old_ok) {
      CHECK(dst.session.read_entry(17, e) == Status::kOk);
      CHECK(std::strcmp(e.password, "old-secret") == 0);
    } else {
      dst.reboot();
      CHECK(dst.session.unlock(kPinNew, sizeof(kPinNew)) == Status::kOk);
      CHECK(dst.session.read_entry(17, e) == Status::kOk);
      CHECK(std::strcmp(e.password, "pw-bank-456") == 0);
    }
    if (!was_cut) {
      CHECK(st == Status::kOk);
      CHECK(!old_ok);
      break;
    }
    ++cuts;
  }
  CHECK(cuts > 5);
  std::printf("  restore commit power cuts tested: %d\n", cuts);
}

// ------------------------------------------------------------------ the secure element in a Restore

using sim::SimBinder;

const std::uint8_t kOldWords[32] = {0x0E, 0x77};  // the vault the Key had before

bool chip_owned_by(const Key& k, const std::uint8_t words[32]) {
  std::uint8_t root[32];
  VaultSession::derive_owner_root(words, root);
  return k.binder.owned_by(root);
}
void check_all_good(const Key& k, const std::uint8_t words[32]) {
  CHECK(k.session.unlocked());
  CHECK(k.session.limit_refilled());
  CHECK(chip_owned_by(k, words));
  CHECK_EQ(k.binder.tries(), 10U);
  CHECK_EQ(k.session.tries_left(), 10U);
}
bool has_password(Key& k, std::uint16_t slot, const char* pw) {
  EntryPlaintext e{};
  return k.session.read_entry(slot, e) == Status::kOk && std::strcmp(e.password, pw) == 0;
}
void strike_out(Key& k) {
  const std::uint8_t bad[] = {'0', '0', '0', '0', '0', '0'};
  k.session.lock();
  for (std::uint32_t i = 0; i < kMaxPinAttempts; ++i) (void)k.session.unlock(bad, sizeof(bad));
  CHECK(!k.store.provisioned());
  CHECK_EQ(k.binder.tries(), 0U);
}
void receive(Key& k, const Source& src) {
  k.rx.start(0);
  MiniDock d{src.image, src.sha};
  d.run(k);
  CHECK(k.rx.verify(src.backup_key) == Status::kOk);
}

bool holds(const RestoreReceiver& rx, const std::uint8_t secret[32]) {
  const auto* p = reinterpret_cast<const std::uint8_t*>(&rx);
  for (std::size_t i = 0; i + 32U <= sizeof(rx); ++i) {
    if (std::memcmp(p + i, secret, 32) == 0) return true;
  }
  return false;
}

// The normal way back after 10 wrong PINs: the same vault, the same words.
void same_vault_after_a_strike_wipe() {
  Source src;
  Key& k = src.k;
  strike_out(k);
  CHECK(k.rx.owner_root() == nullptr);
  receive(k, src);
  std::uint8_t root[32];
  VaultSession::derive_owner_root(src.backup_key, root);
  CHECK(k.rx.owner_root() != nullptr);
  CHECK_MEM(k.rx.owner_root(), root, 32);
  CHECK(k.session.chip_free_for(k.rx.owner_root()) == Status::kOk);
  CHECK(chip_owned_by(k, src.backup_key));
  CHECK(holds(k.rx, root));
  k.rx.cancel();  // the root leaves RAM when the Restore is given up ...
  CHECK(k.rx.owner_root() == nullptr && !holds(k.rx, root));
  receive(k, src);
  CHECK(k.rx.commit(k.session, kPinNew, sizeof(kPinNew)) == Status::kOk);
  CHECK(k.rx.owner_root() == nullptr && !holds(k.rx, root));  // ... and when it is done
  check_all_good(k, src.backup_key);
  CHECK(has_password(k, 17, "pw-bank-456"));
  k.reboot();
  CHECK(k.session.unlock(kPinNew, sizeof(kPinNew)) == Status::kOk);
  check_all_good(k, src.backup_key);
}

// Another vault onto a Key whose chip still belongs to the old one.
void other_vault_needs_the_old_words() {
  Source src;
  for (const bool wiped : {false, true}) {
    Key k(0xD1ULL, 0x31);
    CHECK(k.session.provision(kPinB, sizeof(kPinB), kOldWords, 64) == Status::kOk);
    CHECK(k.session.write_entry(17, entry("old", "old-secret")) == Status::kOk);
    if (wiped) strike_out(k);
    k.session.lock();
    receive(k, src);
    const Bytes flash_before = k.flash.mem;
    const int calls = k.binder.calls;
    CHECK(k.session.chip_free_for(k.rx.owner_root()) == Status::kChipBound);
    CHECK(k.rx.commit(k.session, kPinNew, sizeof(kPinNew)) == Status::kChipBound);
    CHECK(k.rx.state() == RestoreReceiver::State::kVerified);  // can go on
    CHECK(k.flash.mem == flash_before);
    CHECK_EQ(k.binder.calls, calls);
    CHECK(chip_owned_by(k, kOldWords));
    CHECK(!k.session.unlocked());
    CHECK(k.session.release_chip(src.backup_key) == Status::kAuthFailed);
    CHECK(k.session.release_chip(kOldWords) == Status::kOk);
    CHECK(k.session.chip_free_for(k.rx.owner_root()) == Status::kOk);
    // Free at once if the old vault is gone. If not, it keeps its try limit.
    CHECK(wiped ? k.binder.owned_by(nullptr) : chip_owned_by(k, kOldWords));
    CHECK(k.rx.commit(k.session, kPinNew, sizeof(kPinNew)) == Status::kOk);
    check_all_good(k, src.backup_key);
    CHECK(has_password(k, 17, "pw-bank-456"));
  }
}

// The old vault gives its chip away only in the commit, and gets it back when
// that fails.
void old_vault_keeps_the_chip_until_the_commit() {
  Source src;
  Key k(0xD2ULL, 0x32);
  CHECK(k.session.provision(kPinB, sizeof(kPinB), kOldWords, 64) == Status::kOk);
  receive(k, src);
  CHECK(k.session.chip_free_for(k.rx.owner_root()) == Status::kChipBound);  // open or not
  CHECK(k.session.release_chip(kOldWords) == Status::kOk);
  // Locking forgets the words.
  k.session.lock();
  CHECK(k.session.chip_free_for(k.rx.owner_root()) == Status::kChipBound);
  CHECK(k.session.release_chip(src.backup_key) == Status::kAuthFailed);
  CHECK(k.session.chip_free_for(k.rx.owner_root()) == Status::kChipBound);
  CHECK(k.session.release_chip(kOldWords) == Status::kOk);
  CHECK(k.session.chip_free_for(k.rx.owner_root()) == Status::kOk);
  CHECK(chip_owned_by(k, kOldWords));

  // A chip that is silent or not set up: nothing changes.
  k.binder.no_answer = true;
  CHECK(k.session.chip_free_for(k.rx.owner_root()) == Status::kBinderError);
  CHECK(k.rx.commit(k.session, kPinNew, sizeof(kPinNew)) == Status::kBinderError);
  k.binder.no_answer = false;
  k.binder.set_up = false;
  CHECK(k.session.chip_free_for(k.rx.owner_root()) == Status::kChipSetup);
  CHECK(k.rx.commit(k.session, kPinNew, sizeof(kPinNew)) == Status::kChipSetup);
  k.binder.set_up = true;
  CHECK(!k.session.unlocked());
  CHECK(chip_owned_by(k, kOldWords));

  // A low battery is noticed before the chip changes hands.
  k.batt.mv = 1000;
  CHECK(k.rx.commit(k.session, kPinNew, sizeof(kPinNew)) == Status::kLowBattery);
  CHECK(chip_owned_by(k, kOldWords));
  k.batt.mv = 1300;
  // A commit that fails later gives the chip back to the old vault, which is
  // still the live one: no vault stays behind with a free chip.
  k.flash.ops_until_cut = 5;
  CHECK(k.rx.commit(k.session, kPinNew, sizeof(kPinNew)) == Status::kFlashError);
  k.flash.reboot();
  CHECK(!k.session.unlocked());
  CHECK(chip_owned_by(k, kOldWords));
  CHECK_EQ(k.binder.tries(), 10U);
  // The Restore can be repeated at once, without the words.
  CHECK(k.rx.commit(k.session, kPinNew, sizeof(kPinNew)) == Status::kOk);
  check_all_good(k, src.backup_key);

  // Given up instead: the old vault goes on as before.
  Key g(0xD3ULL, 0x33);
  CHECK(g.session.provision(kPinB, sizeof(kPinB), kOldWords, 64) == Status::kOk);
  receive(g, src);
  CHECK(g.session.release_chip(kOldWords) == Status::kOk);
  g.flash.ops_until_cut = 0;
  CHECK(g.rx.commit(g.session, kPinNew, sizeof(kPinNew)) == Status::kFlashError);
  g.flash.reboot();
  g.reboot();
  CHECK(g.session.unlock(kPinB, sizeof(kPinB)) == Status::kOk);
  check_all_good(g, kOldWords);
}

// finish_restore() with a fault at every chip step and a power cut at every
// flash operation, from every state the chip can be in.
void faults_in_finish_restore() {
  Source src;
  HeaderRecord hdr;
  std::memcpy(&hdr, src.image.data(), sizeof(hdr));
  std::uint8_t mvk[32], root[32];
  CHECK(VaultSession::unwrap_backup(hdr.keys, src.backup_key, mvk));
  VaultSession::derive_owner_root(src.backup_key, root);

  enum class Start { kBlank, kSameWiped, kOther };
  for (const Start start : {Start::kBlank, Start::kSameWiped, Start::kOther}) {
    Key base(0xE0ULL, 0x44);
    if (start == Start::kSameWiped) {
      CHECK(base.session.provision(kPinB, sizeof(kPinB), src.backup_key, 64) == Status::kOk);
      strike_out(base);
    } else if (start == Start::kOther) {
      CHECK(base.session.provision(kPinB, sizeof(kPinB), kOldWords, 64) == Status::kOk);
      CHECK(base.session.write_entry(17, entry("old", "old-secret")) == Status::kOk);
      base.session.lock();
    }
    receive(base, src);

    int runs = 0, kept_old = 0, got_new = 0, blank = 0;
    auto one = [&](int kind, long n) {  // kind 0..5: chip fault (kind / 2) before/after; 6: flash cut
      Key k(0xE1ULL, 0x44);
      k.flash.mem = base.flash.mem;
      k.binder = base.binder;
      (void)k.session.begin();
      if (start == Start::kOther) CHECK(k.session.release_chip(kOldWords) == Status::kOk);
      k.binder.power = &k.flash;
      if (kind == 6) {
        k.flash.ops_until_cut = n;
      } else {
        k.binder.fault = static_cast<SimBinder::Fault>(kind / 2);
        k.binder.fault_after = (kind & 1) != 0;
        k.binder.steps_until_fault = n;
      }
      const Status s = k.session.finish_restore(hdr.keys, mvk, hdr.generation, kPinNew, sizeof(kPinNew), root);
      const bool hit = kind == 6 ? k.flash.dead : k.binder.steps_until_fault < 0;
      if (!hit) CHECK(s == Status::kOk);
      CHECK_EQ(k.session.unlocked(), s == Status::kOk);

      k.binder.power = nullptr;
      k.binder.no_answer = false;
      k.binder.reboot();
      k.reboot();
      CHECK(k.binder.tries() <= 10U);
      ++runs;
      if (!k.store.provisioned()) {
        ++blank;
        CHECK(start != Start::kOther);
        CHECK(s != Status::kOk);
        // The same Restore works now: nothing but the words of this vault is needed.
        CHECK(k.session.finish_restore(hdr.keys, mvk, hdr.generation, kPinNew, sizeof(kPinNew), root) == Status::kOk);
        check_all_good(k, src.backup_key);
        return hit;
      }
      const bool is_new = k.session.unlock_with_backup_key(src.backup_key) == Status::kOk;
      if (s == Status::kOk) CHECK(is_new);
      if (is_new) {
        ++got_new;
        check_all_good(k, src.backup_key);
        CHECK(k.session.unlock(kPinNew, sizeof(kPinNew)) == Status::kOk);
        check_all_good(k, src.backup_key);
        CHECK(has_password(k, 17, "pw-bank-456"));
      } else {
        ++kept_old;
        CHECK(start == Start::kOther);
        CHECK(k.session.unlock(kPinB, sizeof(kPinB)) == Status::kOk);
        check_all_good(k, kOldWords);
        CHECK(has_password(k, 17, "old-secret"));
      }
      return hit;
    };
    for (int kind = 0; kind <= 6; ++kind) {
      for (long n = 0; n < 200; ++n) {
        if (!one(kind, n)) break;
      }
    }
    std::printf("  finish_restore: %d fault points (old %d, new %d, blank %d)\n", runs, kept_old, got_new, blank);
    CHECK(got_new > 5);
    CHECK((start == Start::kOther ? kept_old : blank) > 5);
  }
}

// A link in the file (made by hand, or by some older firmware) is not used.
void link_in_the_file_is_ignored() {
  Source src;
  HeaderRecord hdr;
  std::memcpy(&hdr, src.image.data(), sizeof(hdr));
  std::memset(hdr.keys.cm_link, 0xA5, sizeof(hdr.keys.cm_link));
  std::uint8_t mvk[32], root[32];
  CHECK(VaultSession::unwrap_backup(hdr.keys, src.backup_key, mvk));
  VaultSession::derive_owner_root(src.backup_key, root);
  Key k(0xE2ULL, 0x45);
  CHECK(k.session.finish_restore(hdr.keys, mvk, hdr.generation, kPinNew, sizeof(kPinNew), root) == Status::kOk);
  check_all_good(k, src.backup_key);
  CHECK(k.session.unlock(kPinNew, sizeof(kPinNew)) == Status::kOk);
  check_all_good(k, src.backup_key);
}
}  // namespace

int main() {
  bip39_vectors();
  word_entry();
  restore_blank_key_words_on_key();
  restore_lossy_link_no_words_over_ir();
  restore_over_existing_vault();
  damaged_or_wrong_image();
  commit_power_cut();
  same_vault_after_a_strike_wipe();
  other_vault_needs_the_old_words();
  old_vault_keeps_the_chip_until_the_commit();
  faults_in_finish_restore();
  link_in_the_file_is_ignored();
  return check::finish("test_restore");
}
