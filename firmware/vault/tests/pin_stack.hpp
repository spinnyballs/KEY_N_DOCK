#pragma once
// The Key's PIN try limit as one stack, for test_pin_limit_stack.cpp and
// test_pin_limit_cuts.cpp:
//
//   SimAtecc608 - SimAteccBus - KeyBus - drv::Atecc608 - AteccLimit - VaultSession
//                                         SimFlash - VaultStore, StrikeLog -/
//
// Nothing below VaultSession is a stand-in, except the chip and the flash.
//
// The other half of this file is what the tests know without asking that code:
// the key schedule, the owner key, the header layout and the commands of the
// chip are written out again here from the comments and the fact sheet.
// `Raw` is somebody with wires on the I2C bus and no firmware at all.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/drivers/atecc608.hpp"
#include "knd/vault/atecc_limit.hpp"
#include "knd/vault/strike_log.hpp"
#include "knd/vault/vault_session.hpp"
#include "knd/vault/vault_store.hpp"
#include "sim_atecc608.hpp"
#include "sim_hal.hpp"

namespace pin_stack {

using knd::vault::Status;
using Bytes = std::vector<std::uint8_t>;
using Key32 = std::array<std::uint8_t, 32>;
using Cut = sim::SimAteccBus::Cut;

// ------------------------------------------------------------------ expected values
inline Bytes ascii(const char* s) { return Bytes(s, s + std::strlen(s)); }
inline Bytes bytes_of(const Key32& k) { return Bytes(k.begin(), k.end()); }
inline Bytes cat(std::initializer_list<Bytes> parts) {
  Bytes out;
  for (const Bytes& p : parts) out.insert(out.end(), p.begin(), p.end());
  return out;
}
inline Bytes zeros(std::size_t n) { return Bytes(n, 0U); }
inline Bytes le32(std::uint32_t v) {
  Bytes b(4);
  for (unsigned i = 0; i < 4U; ++i) b[i] = static_cast<std::uint8_t>(v >> (8U * i));
  return b;
}
inline std::uint32_t le32_at(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
inline Key32 sha(const Bytes& m) {
  Key32 out;
  knd::crypto::sha256(m.data(), m.size(), out.data());
  return out;
}
inline Key32 hmac(const Key32& key, const Bytes& m) {
  Key32 out;
  knd::crypto::hmac_sha256(key.data(), key.size(), m.data(), m.size(), out.data());
  return out;
}
inline Key32 pattern(std::uint8_t first, std::uint8_t step) {
  Key32 k;
  for (std::size_t i = 0; i < k.size(); ++i) k[i] = static_cast<std::uint8_t>(first + i * step);
  return k;
}

inline Bytes serial_of(const sim::SimAtecc608& chip) {
  Bytes sn(9);
  chip.serial_number(sn.data());
  return sn;
}
inline Key32 factory_key(const Bytes& sn) { return sha(cat({ascii("KND-ATECC-FACTORY-v1"), sn})); }
inline Key32 owner_root(const Key32& words) {
  Key32 r = hmac(words, ascii("KND-ATECC-CM-v1"));
  std::fill(r.begin() + 24, r.end(), std::uint8_t{0});  // 192 bits of it
  return r;
}
inline Key32 owner_key(const Key32& words, const Bytes& sn) {
  return hmac(owner_root(words), cat({ascii("KND-ATECC-OWNER-v1"), sn}));
}
// What slot 2 hashes for a PIN: the label, zeros up to 192 bytes, the 32 bytes.
inline Bytes bind_message(const Key32& stretched) {
  Bytes m = ascii("KND-BIND-v1");
  m.resize(192U, 0U);
  return cat({m, bytes_of(stretched)});
}
inline Bytes match_block(std::uint32_t match) { return cat({le32(match), le32(match), zeros(24U)}); }

// A PIN as the session takes it.
struct Pin {
  Bytes b;
  explicit Pin(const char* s) : b(ascii(s)) {}
  const std::uint8_t* data() const { return b.data(); }
  std::size_t size() const { return b.size(); }
};

// A header record in flash, by the byte offsets of vault_store.hpp.
struct Header {
  Bytes r;
  std::uint32_t generation() const { return le32_at(&r[4]); }
  std::uint32_t live_map() const { return le32_at(&r[12]); }
  std::uint32_t iterations() const { return le32_at(&r[16]); }
  Bytes salt() const { return Bytes(r.begin() + 20, r.begin() + 36); }
  Bytes pin_wrap() const { return Bytes(r.begin() + 36, r.begin() + 96); }
  Bytes cm_link() const { return Bytes(r.begin() + 156, r.begin() + 188); }

  Key32 stretch(const Pin& pin) const {
    const Bytes s = salt();
    Key32 out;
    knd::crypto::pbkdf2_sha256(pin.data(), pin.size(), s.data(), s.size(), iterations(), out.data(), out.size());
    return out;
  }
  // The wrapped vault key at `at` (36 = PIN, 96 = Backup Key) under `kek`.
  bool open(std::size_t at, std::uint8_t purpose, const Key32& kek, Key32& mvk) const {
    const Bytes aad = cat({Bytes(r.begin(), r.begin() + 4), Bytes(r.begin() + 8, r.begin() + 10),
                           Bytes(r.begin() + 16, r.begin() + 20), salt(), Bytes(1, purpose)});
    return knd::crypto::aead_open(kek.data(), &r[at], aad.data(), aad.size(), &r[at + 12U], 32U, &r[at + 44U],
                                  mvk.data());
  }
  static Key32 kek_from_bound(const Key32& bound, const Key32& stretched) {
    return hmac(bound, cat({ascii("KND-KEK-PIN-v1"), bytes_of(stretched)}));
  }
  // Does this answer of slot 2 open the vault? This is what a guess is worth.
  bool opens_with(const Key32& bound, const Key32& stretched, Key32& mvk) const {
    return open(36U, 0x01U, kek_from_bound(bound, stretched), mvk);
  }
  // The owner's words, without the chip.
  bool opens_with_words(const Key32& words, Key32& mvk) const {
    return open(96U, 0x02U, hmac(words, cat({ascii("KND-KEK-BACKUP-v1"), salt()})), mvk);
  }
};

// Every header record in a flash dump that is intact, newest first.
inline std::vector<Header> headers_in(const Bytes& mem) {
  std::vector<Header> out;
  for (const std::uint32_t page : {64U, 96U}) {
    for (std::uint32_t i = 0; i < 10U; ++i) {
      const std::uint8_t* p = mem.data() + page * 2048U + i * 192U;
      if (std::memcmp(p, "KNDV", 4U) != 0 || knd::vault::crc32(p, 188U) != le32_at(p + 188U)) continue;
      out.push_back(Header{Bytes(p, p + 192U)});
    }
  }
  std::sort(out.begin(), out.end(), [](const Header& a, const Header& b) { return a.generation() > b.generation(); });
  return out;
}
// Does the live vault in this dump hold at least one entry?
inline bool has_entries(const Bytes& mem) {
  const std::vector<Header> h = headers_in(mem);
  if (h.empty()) return false;
  for (std::uint32_t p = 1; p < 32U; ++p) {
    const std::uint32_t page = (((h[0].live_map() >> (p - 1U)) & 1U) != 0U ? 96U : 64U) + p;
    const std::uint8_t* d = mem.data() + page * 2048U;
    if (std::any_of(d, d + 2048U, [](std::uint8_t b) { return b != 0xFFU; })) return true;
  }
  return false;
}

// ------------------------------------------------------------------ the Key's side of the bus
// Between the firmware and SimAteccBus: one supply for the chip and the flash,
// noise on any transfer (SimAteccBus only disturbs answers), a recorder, and a
// clock for how long the chip stays awake at a time.
class KeyBus final : public knd::drv::II2c {
 public:
  enum class Noise : std::uint8_t {
    kNone,
    kLoseWrite,
    kFlipWrite,
    kLoseRead,
    kFlipRead,
    kChipReset,  // a dip in the supply that only the chip feels, just before this write
    // The STM32 resets and the chip does not: before, in the middle of, or
    // right after this write. Nothing works until restart().
    kResetBefore,
    kResetWithin,
    kResetAfter,
  };
  struct Frame {
    Bytes sent;  // from the count byte on
    Bytes got;
  };

  KeyBus(sim::SimAtecc608& chip, sim::SimAteccBus& wire, sim::SimFlash& flash)
      : chip_(chip), wire_(wire), flash_(flash) {}

  Noise noise = Noise::kNone;
  long noise_at = -1;          // the write or the answered read with this number
  std::uint32_t permille = 0;  // or: this share of all transfers, in a repeatable order
  std::uint64_t loose_from_us = 0, loose_to_us = 0;  // a loose wire: no transfer gets through in this time
  long writes = 0, reads = 0;
  std::uint32_t disturbed = 0;
  int hmac_starts = 0;  // SHA HMAC start commands for slot 2 that the firmware sent
  bool own_supply = false;  // the flash may break without the chip losing power
  bool halted = false;
  bool recording = false;
  std::vector<Frame> tape;
  std::uint64_t longest_awake_us = 0;
  // From the first moment slot 4 holds the factory key while the flash has a
  // vault header, to the end of that.
  struct Window {
    bool open = false, closed = false;
    std::uint64_t bus_us = 0;
    int erases = 0;
  } window;

  [[nodiscard]] bool write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept override {
    follow_flash();
    const bool command = addr == 0x60U && n >= 8U && d[0] == 0x03U;
    if (command && d[2] == 0x47U && d[3] == 0x04U && d[4] == 0x02U && d[5] == 0x00U) ++hmac_starts;
    if (halted || loose()) return false;
    const long i = writes++;
    const Noise hit = pick(i, Noise::kLoseWrite, Noise::kFlipWrite);
    if (hit == Noise::kLoseWrite) return false;
    if (i == noise_at && noise == Noise::kChipReset) chip_.power_cycle();
    if (i == noise_at && noise >= Noise::kResetBefore) {
      if (noise == Noise::kResetWithin) (void)wire_.write(addr, d, (n + 1U) / 2U);
      if (noise == Noise::kResetAfter) (void)wire_.write(addr, d, n);
      halted = true;
      flash_.dead = true;
      return false;
    }
    Bytes copy(d, d + n);
    if (hit == Noise::kFlipWrite && n > 0U) flip(copy.data(), n, i);
    if (recording && command) tape.push_back(Frame{Bytes(d + 1, d + n), {}});
    answer_open_ = command;  // what is read after a wake pulse is not this command's answer
    const bool was = chip_.awake();
    const bool ok = wire_.write(addr, copy.data(), n);
    clock(was);
    if (command) watch_window();
    if (wire_.dead) flash_.dead = true;
    return ok;
  }
  [[nodiscard]] bool read(std::uint8_t addr, std::uint8_t* out, std::size_t n) noexcept override {
    follow_flash();
    if (halted || loose()) return false;
    const bool was = chip_.awake();
    const bool ok = wire_.read(addr, out, n);
    clock(was);
    if (!ok) return false;
    const long i = reads++;
    const Noise hit = pick(i, Noise::kLoseRead, Noise::kFlipRead);
    if (hit == Noise::kLoseRead) return false;
    if (hit == Noise::kFlipRead) flip(out, n, i);
    if (recording && answer_open_) tape.back().got.insert(tape.back().got.end(), out, out + n);
    return true;
  }
  [[nodiscard]] bool write_read(std::uint8_t addr, const std::uint8_t* w, std::size_t wn, std::uint8_t* out,
                                std::size_t rn) noexcept override {
    return write(addr, w, wn) && read(addr, out, rn);
  }
  void delay_us(std::uint32_t us) noexcept override {
    if (halted) return;
    const bool was = chip_.awake();
    wire_.delay_us(us);
    clock(was);
  }
  // The flash cut belongs to the same supply.
  void follow_flash() {
    if (!flash_.dead || wire_.dead || halted || own_supply) return;
    chip_.power_cycle();
    wire_.dead = true;
  }
  // The STM32 starts again; the chip went on by itself for `us`.
  void restart(std::uint32_t us) {
    halted = false;
    noise = Noise::kNone;
    noise_at = -1;
    flash_.reboot();
    wire_.delay_us(us);
  }

 private:
  bool loose() const { return wire_.now_us >= loose_from_us && wire_.now_us < loose_to_us; }
  Noise pick(long i, Noise lose, Noise flip_it) {
    Noise hit = Noise::kNone;
    if (i == noise_at && (noise == lose || noise == flip_it)) hit = noise;
    if (permille > 0U) {
      dice_ = dice_ * 6364136223846793005ULL + 1442695040888963407ULL;
      if ((dice_ >> 33) % 1000U < permille) hit = ((dice_ >> 60) & 1U) != 0U ? lose : flip_it;
    }
    if (hit != Noise::kNone) ++disturbed;
    return hit;
  }
  static void flip(std::uint8_t* d, std::size_t n, long i) {
    const auto k = static_cast<std::size_t>(i);
    d[(k * 7U) % n] = static_cast<std::uint8_t>(d[(k * 7U) % n] ^ (1U << (k % 8U)));
  }
  void clock(bool was_awake) {
    if (!was_awake && chip_.awake()) woke_ = wire_.now_us;
    if (was_awake) longest_awake_us = std::max(longest_awake_us, wire_.now_us - woke_);
  }

  sim::SimAtecc608& chip_;
  sim::SimAteccBus& wire_;
  sim::SimFlash& flash_;
  void watch_window() {
    Bytes sn = serial_of(chip_);
    const Key32 f = factory_key(sn);
    const bool vault = std::memcmp(flash_.mem.data() + 64U * 2048U, "KNDV", 4U) == 0 ||
                       std::memcmp(flash_.mem.data() + 96U * 2048U, "KNDV", 4U) == 0;
    const bool open = vault && std::memcmp(chip_.nvm.data[4], f.data(), 32U) == 0;
    int erases = 0;
    for (const std::uint32_t n : flash_.erase_count) erases += static_cast<int>(n);
    if (open && !window.open) {
      window.bus_us = last_look_us_;
      window.erases = last_look_erases_;
    } else if (!open && window.open) {
      window.bus_us = wire_.now_us - window.bus_us;
      window.erases = erases - window.erases;
      window.closed = true;
    }
    window.open = open;
    last_look_us_ = wire_.now_us;
    last_look_erases_ = erases;
  }

  bool answer_open_ = false;
  std::uint64_t last_look_us_ = 0;
  int last_look_erases_ = 0;
  std::uint64_t woke_ = 0;
  std::uint64_t dice_ = 0x1234567890ABCDEFULL;
};

// ------------------------------------------------------------------ one Key
// What survives a power loss. Copying it is how the tests clone a Key.
struct State {
  Bytes mem;
  sim::SimAtecc608 chip;
  std::uint64_t trng = 0;
};

struct Key {
  sim::SimFlash flash;
  sim::SimTrng trng;
  sim::SimBattery batt;
  sim::SimAtecc608 chip;
  sim::SimAteccBus wire{chip};
  KeyBus bus{chip, wire, flash};
  knd::drv::Atecc608 se{bus};
  knd::vault::AteccLimit limit{se};
  knd::vault::VaultStore store{flash, batt, trng};
  knd::vault::StrikeLog strikes{flash, batt};
  knd::vault::VaultSession session{store, strikes, trng, limit};

  explicit Key(const State& s) : chip(s.chip) { load(s); }
  Key(const Key&) = delete;
  Key& operator=(const Key&) = delete;

  void load(const State& s) {
    session.lock();
    flash.mem = s.mem;
    flash.reboot();
    chip = s.chip;
    trng.state = s.trng;
    wire.revive();
  }
  // Power off, here and now.
  State save() {
    State s{flash.mem, chip, trng.state};
    s.chip.power_cycle();
    s.chip.notes.clear();
    return s;
  }
  Status boot() {
    flash.reboot();
    wire.revive();
    return session.begin();
  }
  std::uint32_t count() const { return chip.nvm.counter[0]; }
  std::uint32_t match() const { return le32_at(chip.nvm.data[3]); }

  Status unlock(const Pin& p) { return session.unlock(p.data(), p.size()); }
  Status change_pin(const Pin& p) { return session.change_pin(p.data(), p.size()); }
  Status provision(const Pin& p, const Key32& words) {
    return session.provision(p.data(), p.size(), words.data(), 1U);  // 1 iteration: these tests try thousands of PINs
  }
};

// The secret in slot 2 of every chip here, the same one so that a guess in one
// test can be checked in another.
inline Key32 chip_secret() { return pattern(0x51, 0x1D); }

// A new Key: blank flash, a chip as bring-up leaves it.
inline State fresh_state(std::uint32_t seed = 1U, sim::AteccSimOptions opt = {}) {
  sim::SimAtecc608 chip(seed, opt);
  sim::sim_provision(chip, chip_secret().data());
  return State{Bytes(sim::SimFlash::kSize, 0xFFU), chip, 0x9E3779B97F4A7C15ULL ^ (seed * 0x1234567ULL)};
}

// The owner root in a header, for the chip with this serial number. Empty: the
// link is not for that chip, or damaged.
inline std::optional<Key32> root_in_link(const Header& h, const Key32& mvk, const Bytes& sn) {
  const Bytes link = h.cm_link();
  const Bytes tag(link.begin(), link.begin() + 8);
  const Key32 pad = hmac(mvk, cat({ascii("KND-CM-PAD-v2"), h.salt(), sn, tag}));
  Key32 root{};
  for (std::size_t i = 0; i < 24U; ++i) root[i] = static_cast<std::uint8_t>(link[8U + i] ^ pad[i]);
  const Key32 want = hmac(mvk, cat({ascii("KND-CM-LINK-v2"), h.salt(), sn, Bytes(root.begin(), root.begin() + 24)}));
  if (!std::equal(tag.begin(), tag.end(), want.begin())) return std::nullopt;
  return root;
}

inline bool slot_is(const sim::SimAtecc608& chip, unsigned slot, const Key32& key) {
  return std::memcmp(chip.nvm.data[slot], key.data(), 32U) == 0;
}
// The state every good unlock must leave: both key slots the owner's, ten
// counts to an intact match value, nothing awake.
inline bool chip_is_good(const sim::SimAtecc608& chip, const Key32& words) {
  const Key32 k = owner_key(words, serial_of(chip));
  const std::uint32_t m = le32_at(chip.nvm.data[3]);
  return slot_is(chip, 4, k) && slot_is(chip, 5, k) && m == le32_at(chip.nvm.data[3] + 4) && m % 32U == 0U &&
         m == chip.nvm.counter[0] + 10U && !chip.awake();
}
// The rules of the refill, from the design: the next multiple of 32 with room
// for ten, and the counter ten below it.
inline std::uint32_t count_after_refill(std::uint32_t count) { return (count + 10U + 31U) / 32U * 32U - 10U; }

inline knd::vault::EntryPlaintext entry(const char* label, const char* pw) {
  knd::vault::EntryPlaintext e{};
  e.entry_flags = knd::vault::kFlagOccupied;
  std::snprintf(e.label, sizeof(e.label), "%s", label);
  std::snprintf(e.password, sizeof(e.password), "%s", pw);
  return e;
}
inline bool entry_is(Key& k, std::uint16_t slot, const char* pw) {
  knd::vault::EntryPlaintext e{};
  return k.session.read_entry(slot, e) == Status::kOk && std::strcmp(e.password, pw) == 0;
}

// A vault.enc, taken apart the way RestoreReceiver has it after the 24 words.
struct Image {
  knd::vault::KeyBlock keys{};
  Key32 mvk{};
  std::uint32_t generation = 0;
  Bytes page1;  // slots 0-15; the other 30 pages are blank
  Key32 words{}, root{};
  const char* password = "";  // of the entry in slot 0
};
inline Image image_of(Key& k, const Key32& words, const char* password) {
  Image im;
  im.words = words;
  im.password = password;
  im.keys = k.store.header().keys;
  std::memset(&im.keys.pin_wrap, 0, sizeof(im.keys.pin_wrap));
  std::memset(im.keys.cm_link, 0, sizeof(im.keys.cm_link));
  CHECK(knd::vault::VaultSession::unwrap_backup(im.keys, words.data(), im.mvk.data()));
  im.generation = k.store.header().generation;
  im.page1.resize(2048U);
  k.flash.read(k.store.slot_addr(0), im.page1.data(), im.page1.size());
  im.root = owner_root(words);
  return im;
}
inline Status finish_restore(Key& k, const Image& im, const Pin& pin) {
  return k.session.finish_restore(im.keys, im.mvk.data(), im.generation, pin.data(), pin.size(), im.root.data());
}

// ------------------------------------------------------------------ somebody with wires on the bus
class Raw {
 public:
  explicit Raw(sim::SimAtecc608& chip) : wire(chip), chip_(chip) { chip_.power_cycle(); }
  const sim::SimAtecc608& chip() const { return chip_; }

  static constexpr int kSilent = -1;  // no answer, or one with a bad CRC
  struct Answer {
    int status = kSilent;  // 0 with data
    Bytes data;
    Key32 key() const {
      Key32 k{};
      std::copy_n(data.begin(), std::min<std::size_t>(data.size(), 32U), k.begin());
      return k;
    }
  };

  sim::SimAteccBus wire;
  bool nurse = true;  // idle + wake in time, so that no command sequence dies of the watchdog

  void wake() {
    const std::uint8_t zero = 0U;
    (void)wire.write(0x00U, &zero, 1U);
    wire.delay_us(1500U);
    std::uint8_t r[4];
    (void)wire.read(0x60U, r, sizeof(r));
    woke_ = wire.now_us;
  }
  void word(std::uint8_t w) { (void)wire.write(0x60U, &w, 1U); }
  void idle() { word(0x02U); }
  void sleep() { word(0x01U); }

  Answer run(unsigned op, unsigned p1, unsigned p2, const Bytes& d = {}) {
    if (nurse) {
      if (chip_.awake() && wire.now_us - woke_ > 300000U) idle();
      if (!chip_.awake()) wake();
    }
    Bytes p{0x03U, static_cast<std::uint8_t>(7U + d.size()), static_cast<std::uint8_t>(op),
            static_cast<std::uint8_t>(p1), static_cast<std::uint8_t>(p2), static_cast<std::uint8_t>(p2 >> 8)};
    p.insert(p.end(), d.begin(), d.end());
    const std::uint16_t c = sim::atecc_detail::crc16(p.data() + 1, p.size() - 1U);
    p.push_back(static_cast<std::uint8_t>(c));
    p.push_back(static_cast<std::uint8_t>(c >> 8));
    Answer a;
    if (!wire.write(0x60U, p.data(), p.size())) return a;
    for (int ms = 0; ms < 400; ++ms) {
      wire.delay_us(1000U);
      Bytes r(1U);
      if (!wire.read(0x60U, r.data(), 1U)) continue;
      if (r[0] < 4U) return a;
      r.resize(r[0]);
      if (!wire.read(0x60U, r.data() + 1, r.size() - 1U)) return a;
      const std::uint16_t rc = sim::atecc_detail::crc16(r.data(), r.size() - 2U);
      if (r[r.size() - 2U] != static_cast<std::uint8_t>(rc) || r.back() != static_cast<std::uint8_t>(rc >> 8)) return a;
      if (r.size() == 4U) {
        a.status = r[1];
      } else {
        a.status = 0;
        a.data.assign(r.begin() + 1, r.end() - 2);
      }
      return a;
    }
    return a;
  }

  // SHA-HMAC with a slot key (0xFFFF: TempKey). Empty: the chip refused.
  std::optional<Key32> hmac(unsigned slot, const Bytes& msg) {
    if (run(0x47U, 0x04U, slot).status != 0) return std::nullopt;
    std::size_t at = 0;
    for (; msg.size() - at >= 64U; at += 64U) {
      if (run(0x47U, 0x01U, 64U, Bytes(msg.begin() + static_cast<long>(at), msg.begin() + static_cast<long>(at + 64U)))
              .status != 0) {
        return std::nullopt;
      }
    }
    const Bytes rest(msg.begin() + static_cast<long>(at), msg.end());
    const Answer a = run(0x47U, 0xC2U, static_cast<unsigned>(rest.size()), rest);
    if (a.status != 0 || a.data.size() != 32U) return std::nullopt;
    return a.key();
  }
  std::uint32_t counter(unsigned id) {
    const Answer a = run(0x24U, 0x00U, id);
    return a.data.size() == 4U ? le32_at(a.data.data()) : 0xFFFFFFFFU;
  }

  // One encrypted write as it crossed the bus.
  struct Sealed {
    unsigned address = 0, param1 = 0xC2U, key_slot = 0;
    Bytes rand_out, num_in, body;  // body = cipher | MAC
    int status = kSilent;
  };
  static unsigned block0(unsigned slot) { return slot << 3; }

  // fact sheet Q5: Nonce, GenDig over `key_slot` (which we say holds `key`), Write.
  Sealed write_sealed(unsigned address, unsigned key_slot, const Key32& key, const Bytes& plain) {
    Sealed s;
    s.address = address;
    s.key_slot = key_slot;
    s.num_in = Bytes(20U, 0xA5U);
    const Answer n = run(0x16U, 0x00U, 0x0000U, s.num_in);
    if (n.status != 0 || n.data.size() != 32U) return s;
    s.rand_out = n.data;
    s.status = run(0x15U, 0x02U, key_slot).status;
    if (s.status != 0) return s;
    s.body = seal(session_of(first_temp(s), key_slot, key), s.param1, address, plain);
    s.status = run(0x12U, s.param1, address, s.body).status;
    return s;
  }
  static Key32 first_temp(const Sealed& s) { return sha(cat({s.rand_out, s.num_in, {0x16U, 0x00U, 0x00U}})); }

  // One proof of a key slot as it crossed the bus: Nonce, CheckMac mode 0x01.
  struct Proof {
    unsigned key_slot = 0;
    Bytes rand_out, num_in, body;  // body = 32 unused | response | OtherData
    int status = kSilent;
  };
  Bytes proof_body(const Key32& temp, const Key32& key) const {
    const Bytes sn = sn_part();
    return cat({zeros(32U),
                bytes_of(sha(cat({bytes_of(key), bytes_of(temp), zeros(15U), {sn[0]}, zeros(4U), {sn[1], sn[2]},
                                  zeros(2U)}))),
                zeros(13U)});
  }
  Proof prove(unsigned key_slot, const Key32& key) {
    Proof p;
    p.key_slot = key_slot;
    p.num_in = Bytes(20U, 0xA5U);
    const Answer n = run(0x16U, 0x00U, 0x0000U, p.num_in);
    if (n.status != 0 || n.data.size() != 32U) return p;
    p.rand_out = n.data;
    p.body = proof_body(sha(cat({p.rand_out, p.num_in, {0x16U, 0x00U, 0x00U}})), key);
    p.status = run(0x28U, 0x01U, key_slot, p.body).status;
    return p;
  }
  // The owner's write to slot 3, 4 or 5: slot 5 authorises slot 4, slot 4 the
  // others. The write key it opens is the factory key for everybody.
  int write_owned(unsigned slot, const Key32& owner, const Bytes& plain) {
    const int st = prove(slot == 4U ? 5U : 4U, owner).status;
    if (st != 0) return st;
    return write_sealed(block0(slot), slot == 4U ? 1U : 7U, factory_key(serial_of(chip_)), plain).status;
  }

  Key32 session_of(const Key32& temp, unsigned key_slot, const Key32& key) const {
    return sha(cat({bytes_of(key), {0x15U, 0x02U, static_cast<std::uint8_t>(key_slot), 0x00U}, sn_part(), zeros(25U),
                    bytes_of(temp)}));
  }
  Bytes seal(const Key32& session, unsigned param1, unsigned address, const Bytes& plain) const {
    Bytes cipher(32U);
    for (std::size_t i = 0; i < 32U; ++i) cipher[i] = static_cast<std::uint8_t>(plain[i] ^ session[i]);
    const Key32 mac = sha(cat({bytes_of(session),
                               {0x12U, static_cast<std::uint8_t>(param1), static_cast<std::uint8_t>(address),
                                static_cast<std::uint8_t>(address >> 8)},
                               sn_part(), zeros(25U), plain}));
    return cat({cipher, bytes_of(mac)});
  }

 private:
  Bytes sn_part() const {
    const Bytes sn = serial_of(chip_);
    return {sn[8], sn[0], sn[1]};
  }
  sim::SimAtecc608& chip_;
  std::uint64_t woke_ = 0;
};

// How many PINs slot 2 still answers for somebody with the bus, tried on a
// copy. kUnlimited: he was stopped by the test, not by the chip.
inline constexpr std::uint32_t kUnlimited = 60U;
inline std::uint32_t guesses_left(sim::SimAtecc608 chip) {
  Raw t(chip);
  std::uint32_t n = 0;
  while (n < kUnlimited && t.hmac(2U, bind_message(pattern(static_cast<std::uint8_t>(n), 3U)))) ++n;
  return n;
}

// The public factory key as a way in, tried on a copy.
enum class Door : std::uint8_t {
  kShut,
  kMatch,   // it moves the match value: any number of PINs
  kBack,    // it doesn't, but it replaces the key in slot 4, and then the same
};
inline Door factory_door(sim::SimAtecc608 chip) {
  Raw t(chip);
  const Key32 f = factory_key(serial_of(chip));
  const Bytes higher = match_block((chip.nvm.counter[0] / 32U + 4U) * 32U);
  if (t.write_owned(3U, f, higher) == 0) return Door::kMatch;
  if (t.write_owned(4U, f, bytes_of(f)) == 0) return Door::kBack;
  return Door::kShut;
}

inline const char* name_of(Cut c) {
  return c == Cut::kBefore ? "before" : c == Cut::kAfter ? "after" : "torn";
}

}  // namespace pin_stack
