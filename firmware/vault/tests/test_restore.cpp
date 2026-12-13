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
  const std::uint8_t* key = nullptr;  // Backup Key whose words 1-12 were typed on the Dock (D4)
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
    if (key != nullptr) {
      std::uint16_t idx[24];
      knd::bip39::key_to_words(key, idx);
      std::uint8_t half[24];
      for (int i = 0; i < 12; ++i) {
        half[2 * i] = static_cast<std::uint8_t>(idx[i] & 0xFFU);
        half[2 * i + 1] = static_cast<std::uint8_t>(idx[i] >> 8);
      }
      for (int tries = 0; tries < 100; ++tries) {
        if (exchange(k, frame(IrFrameType::kRestoreWords, 0xFFFE, 0, half, 24), r) &&
            r.type == IrFrameType::kAck && r.seq == 0xFFFE) break;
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
  CHECK(dst.rx.state() == RestoreReceiver::State::kReceived);
  char fp[8], fp_src[8];
  dst.rx.fingerprint(fp);
  backup_fingerprint(src.sha, fp_src);
  CHECK(std::strcmp(fp, fp_src) == 0);
  CHECK(dst.rx.poll(dock.now + 1000) == RestoreReceiver::State::kReceived);
  CHECK(dst.rx.poll(dock.now + RestoreReceiver::kKeyWaitMs + 1) == RestoreReceiver::State::kNeedWords);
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

void restore_with_dock_key_lossy_link() {
  Source src;
  Key dst(0xC0FFEEULL, 0x33);
  dst.rx.start(0);
  MiniDock dock{src.image, src.sha, src.backup_key, 7};
  dock.run(dst);
  // Security D4: the Dock sent words 1-12; the Key has them and asks for 13-24.
  CHECK(dst.rx.state() == RestoreReceiver::State::kNeedWords);
  CHECK(dst.rx.dock_words() != nullptr);
  std::uint16_t idx[24];
  knd::bip39::key_to_words(src.backup_key, idx);
  CHECK_MEM(dst.rx.dock_words(), idx, 24);
  CHECK(dst.rx.verify(nullptr) == Status::kInvalidArgument);  // never without all 24 words
  knd::bip39::WordEntry we;
  we.preload(dst.rx.dock_words(), 12);
  CHECK_EQ(we.words_done(), 12U);
  CHECK(!we.back() || we.words_done() == 12U);  // the Dock's words can't be removed here
  std::uint8_t joined[32];
  std::uint16_t all[24];
  std::memcpy(all, dst.rx.dock_words(), 24);
  std::memcpy(all + 12, idx + 12, 24);
  CHECK(knd::bip39::words_to_key(all, joined));
  CHECK_MEM(joined, src.backup_key, 32);
  CHECK(dst.rx.verify(joined) == Status::kOk);
  CHECK(dst.rx.commit(dst.session, kPinNew, sizeof(kPinNew)) == Status::kOk);
  EntryPlaintext e{};
  CHECK(dst.session.read_entry(17, e) == Status::kOk);

  // Words typed wrong on the Dock: the Key falls back to asking for them.
  Key dst2(0xD00DULL, 0x44);
  std::uint8_t wrong[32];
  std::memcpy(wrong, src.backup_key, 32);
  wrong[31] ^= 0x80U;
  dst2.rx.start(0);
  MiniDock dock2{src.image, src.sha, wrong};
  dock2.run(dst2);
  CHECK(dst2.rx.state() == RestoreReceiver::State::kNeedWords);
  CHECK(dst2.rx.verify(wrong) == Status::kAuthFailed);
  CHECK(dst2.rx.state() == RestoreReceiver::State::kNeedWords);
  CHECK(dst2.rx.verify(src.backup_key) == Status::kOk);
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
  MiniDock full{src.image, src.sha, src.backup_key};
  full.run(dst);
  CHECK(dst.rx.verify(src.backup_key) == Status::kOk);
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
  MiniDock d{bad, bad_sha, src.backup_key};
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
    MiniDock d{src.image, src.sha, src.backup_key};
    d.run(dst);
    CHECK(dst.rx.verify(src.backup_key) == Status::kOk);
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
}  // namespace

int main() {
  bip39_vectors();
  word_entry();
  restore_blank_key_words_on_key();
  restore_with_dock_key_lossy_link();
  restore_over_existing_vault();
  damaged_or_wrong_image();
  commit_power_cut();
  return check::finish("test_restore");
}
