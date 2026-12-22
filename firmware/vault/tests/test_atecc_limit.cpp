// Host tests for the ATECC608B commands behind the PIN try limit and for the
// try-limit protocol (knd/vault/atecc_limit.hpp).
//
// Part 1: the pure helpers against vectors that do not come from this code
// (cryptoauthlib atca_host.c and Python hashlib). Part 2: the frames each
// driver method sends, against a scripted bus, and what it makes of every kind
// of bad answer. Part 3: the protocol against a small stand-in chip, with one
// bus fault or power cut at every single transfer. The strict chip model is
// shared/tests/sim_atecc608.hpp; the stand-in here only knows the good path.

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "check.hpp"
#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/atecc608_plan.hpp"
#include "knd/vault/atecc_limit.hpp"
#include "knd/vault/crypto.hpp"

using knd::drv::Atecc608;
using knd::hal::SeStatus;
using knd::vault::AteccLimit;
namespace crypto = knd::crypto;
namespace plan = knd::drv::atecc_plan;
using Bytes = std::vector<std::uint8_t>;

namespace {

Bytes hex(const char* s) {
  Bytes out;
  int hi = -1;
  for (; *s != '\0'; ++s) {
    int v = 0;
    if (*s >= '0' && *s <= '9') {
      v = *s - '0';
    } else if (*s >= 'a' && *s <= 'f') {
      v = *s - 'a' + 10;
    } else {
      continue;
    }
    if (hi < 0) {
      hi = v;
    } else {
      out.push_back(static_cast<std::uint8_t>(hi * 16 + v));
      hi = -1;
    }
  }
  return out;
}

Bytes range(std::uint8_t first, std::size_t n) {
  Bytes out(n);
  for (std::size_t i = 0; i < n; ++i) out[i] = static_cast<std::uint8_t>(first + i);
  return out;
}

Bytes answer(const Bytes& payload) {
  Bytes r;
  r.push_back(static_cast<std::uint8_t>(payload.size() + 3U));
  r.insert(r.end(), payload.begin(), payload.end());
  const std::uint16_t c = Atecc608::crc16(r.data(), r.size());
  r.push_back(static_cast<std::uint8_t>(c));
  r.push_back(static_cast<std::uint8_t>(c >> 8));
  return r;
}

bool all_zero(const std::uint8_t* p, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    if (p[i] != 0U) return false;
  }
  return true;
}

const std::uint8_t kSn[9] = {0x01, 0x23, 0xBB, 0x88, 0xA6, 0x62, 0xA5, 0x8A, 0xEE};

// ------------------------------------------------------------------ 1. pure helpers
void test_encrypted_write_vector() {
  // cryptoauthlib atcah_nonce + atcah_gen_dig + atcah_write_auth_mac, and the
  // same in Python: write key 40..5F in slot 3, target slot 8 block 0.
  const Bytes num_in = range(0x00, 20), rand_out = range(0xA0, 32), key = range(0x40, 32);
  std::uint8_t temp[32], plain[32], cipher[32], mac[32];
  AteccLimit::session_key(rand_out.data(), num_in.data(), 3U, key.data(), kSn, temp);
  CHECK_MEM(temp, hex("fdcd9bef9891aa6fd4699eb63876c81c09ea026b806e24a9d1926d65bc0fdeb8").data(), 32);
  AteccLimit::encode_match(64U, plain);
  const std::uint16_t address = Atecc608::data_address(8U, 0U);
  CHECK_EQ(address, 0x0040);
  AteccLimit::seal_write(temp, 0xC2U, address, kSn, plain, cipher, mac);
  CHECK_MEM(cipher, hex("bdcd9befd891aa6fd4699eb63876c81c09ea026b806e24a9d1926d65bc0fdeb8").data(), 32);
  CHECK_MEM(mac, hex("8d7d995d4e8b8044a194ff0970100e8f3692d76c5b6e0c83f67165560b627247").data(), 32);
  // The MAC covers parameter 1.
  AteccLimit::seal_write(temp, 0x82U, address, kSn, plain, cipher, mac);
  CHECK_MEM(mac, hex("880eacf9620723cf601883d12f6eaa5d1260eef3cee3d6fc68c95c84eee98a60").data(), 32);
}

void test_owner_proof_vector() {
  // cryptoauthlib atcah_nonce + atcah_check_mac (mode 0x01, OtherData zero),
  // and the same in Python.
  const Bytes num_in = range(0x00, 20), rand_out = range(0xA0, 32), key = range(0x40, 32);
  std::uint8_t response[32];
  AteccLimit::owner_proof(rand_out.data(), num_in.data(), key.data(), kSn, response);
  CHECK_MEM(response, hex("9ae59f8e49f9ba1c38ac1fa0d662c6e967bef140eabbcc42d798597510b2ecdf").data(), 32);
}

void test_match_values() {
  // The whole life of the counter: a multiple of 32, room for a full window,
  // and never more than one step above the smallest that has it.
  bool ok = true;
  for (std::uint32_t c = 0; c <= Atecc608::kCounterMax; ++c) {
    const std::uint32_t m = AteccLimit::next_match(c);
    ok = ok && m % 32U == 0U && m >= c + 10U && m < c + 10U + 32U;
  }
  CHECK(ok);
  CHECK_EQ(AteccLimit::next_match(0U), 32U);
  CHECK_EQ(AteccLimit::next_match(22U), 32U);  // exactly ten left: the match stays
  CHECK_EQ(AteccLimit::next_match(23U), 64U);
  CHECK_EQ(AteccLimit::next_match(32U), 64U);  // at the limit
  CHECK_EQ(AteccLimit::next_match(2097110U), AteccLimit::kMatchMax);
  CHECK(AteccLimit::next_match(2097111U) > AteccLimit::kMatchMax);

  std::uint8_t b[32];
  AteccLimit::encode_match(64U, b);
  CHECK_MEM(b, hex("40000000 40000000 000000000000000000000000000000000000000000000000").data(), 32);
  AteccLimit::encode_match(AteccLimit::kMatchMax, b);
  CHECK_MEM(b, hex("e0ff1f00 e0ff1f00").data(), 8);
  std::uint32_t m = 0;
  CHECK(AteccLimit::decode_match(b, m));
  CHECK_EQ(m, AteccLimit::kMatchMax);

  m = 1234U;
  for (std::size_t i = 0; i < 8U; ++i) {  // any damaged bit in the two copies
    b[i] = static_cast<std::uint8_t>(b[i] ^ 0x40U);
    CHECK(!AteccLimit::decode_match(b, m));
    b[i] = static_cast<std::uint8_t>(b[i] ^ 0x40U);
  }
  std::memset(b, 0xFF, sizeof(b));  // blank slot
  CHECK(!AteccLimit::decode_match(b, m));
  const Bytes odd = hex("21000000 21000000");  // equal, but not a multiple of 32
  std::memcpy(b, odd.data(), 8);
  CHECK(!AteccLimit::decode_match(b, m));
  CHECK_EQ(m, 1234U);  // untouched on failure
}

void test_owner_keys() {
  // Reference values: Python hashlib / hmac.
  const Bytes root = range(0x60, 32);
  std::uint8_t factory[32], owned[32], other[32];
  AteccLimit::owner_key(nullptr, kSn, factory);
  CHECK_MEM(factory, hex("1a1096e4eda78dc78f90ac69539716806f6e48cbad816ae7a62065b4c40caaf9").data(), 32);
  AteccLimit::owner_key(root.data(), kSn, owned);
  CHECK_MEM(owned, hex("f00956dfcf823798751212cde6f1c9a26b9789a2ead4dc83eaafff390238c67c").data(), 32);
  // Another chip or another root: another key. An all-zero root is not the factory.
  std::uint8_t sn2[9];
  std::memcpy(sn2, kSn, 9);
  sn2[7] ^= 1U;
  AteccLimit::owner_key(root.data(), sn2, other);
  CHECK(std::memcmp(other, owned, 32) != 0);
  AteccLimit::owner_key(nullptr, sn2, other);
  CHECK(std::memcmp(other, factory, 32) != 0);
  const std::uint8_t zero_root[32] = {};
  AteccLimit::owner_key(zero_root, kSn, other);
  CHECK(std::memcmp(other, factory, 32) != 0);
}

// ------------------------------------------------------------------ 2. frames
class ScriptBus final : public knd::drv::II2c {
 public:
  Bytes sent;            // last write
  int writes = 0;
  Bytes reply;           // what the chip answers
  std::size_t pos = 0;
  int busy_polls = 1;    // reads that get a NACK first
  bool ack = true;
  std::uint32_t waited_us = 0;

  void expect(const Bytes& r) {
    reply = r;
    pos = 0;
    busy_polls = 1;
    waited_us = 0;
  }
  bool write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept override {
    CHECK_EQ(addr, 0x60);
    sent.assign(d, d + n);
    ++writes;
    return ack;
  }
  bool read(std::uint8_t addr, std::uint8_t* out, std::size_t n) noexcept override {
    CHECK_EQ(addr, 0x60);
    if (busy_polls > 0) {
      --busy_polls;
      return false;
    }
    for (std::size_t i = 0; i < n; ++i) out[i] = pos < reply.size() ? reply[pos++] : std::uint8_t{0xFF};
    return true;
  }
  bool write_read(std::uint8_t, const std::uint8_t*, std::size_t, std::uint8_t*, std::size_t) noexcept override {
    return false;
  }
  void delay_us(std::uint32_t us) noexcept override { waited_us += us; }
  bool sent_is(const char* h) const { return sent == hex(h); }
};

void test_frames() {
  // Expected frames (with CRC) computed in Python from the packet layout.
  ScriptBus bus;
  Atecc608 se(bus);
  std::uint32_t v = 0;
  bus.expect(answer({0x03, 0x02, 0x01, 0x00}));
  CHECK(se.counter_read(0U, v));
  CHECK_EQ(v, 0x010203U);  // little-endian
  CHECK(bus.sent_is("03 07 24 00 00 00 0c fd"));
  bus.expect(answer({0xFF, 0xFF, 0x1F, 0x00}));
  CHECK(se.counter_read(1U, v));
  CHECK_EQ(v, 2097151U);
  CHECK(bus.sent_is("03 07 24 00 01 00 05 7d"));
  bus.expect(answer({0x04, 0x00, 0x00, 0x00}));
  CHECK(se.counter_increment(0U, v));
  CHECK_EQ(v, 4U);
  CHECK(bus.sent_is("03 07 24 01 00 00 0f 77"));

  std::uint8_t out[128] = {};
  bus.expect(answer(range(0xA0, 32)));
  CHECK(se.nonce_random(range(0, 20).data(), out));
  CHECK_MEM(out, range(0xA0, 32).data(), 32);
  CHECK(bus.sent_is("03 1b 16 00 00 00 000102030405060708090a0b0c0d0e0f10111213 53 b5"));
  bus.expect(answer({0x00}));
  CHECK(se.gendig_data(4U));
  CHECK(bus.sent_is("03 07 15 02 04 00 33 48"));

  bus.expect(answer({0x00}));
  CHECK(se.check_mac(4U, range(0x20, 32).data()));  // 32 unused bytes, the response, 13 zero bytes
  CHECK(bus.sent_is("03 54 28 01 04 00 0000000000000000000000000000000000000000000000000000000000000000"
                    "202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f"
                    "00000000000000000000000000 26 65"));
  bus.expect(answer({0x01}));
  CHECK(!se.check_mac(4U, range(0x20, 32).data()));
  CHECK_EQ(se.last_status(), Atecc608::kStatusMiscompare);

  bus.expect(answer(range(0x10, 32)));
  CHECK(se.read_data32(3U, 0U, out));
  CHECK_MEM(out, range(0x10, 32).data(), 32);
  CHECK(bus.sent_is("03 07 02 82 18 00 0a 78"));
  bus.expect(answer(range(0x10, 32)));
  CHECK(se.read_data32(8U, 5U, out));
  CHECK(bus.sent_is("03 07 02 82 40 05 c9 a7"));

  const Bytes word = hex("aabbccdd"), block = range(0, 32), mac = range(32, 32);
  bus.expect(answer({0x00}));
  CHECK(se.write_zone(Atecc608::kZoneConfig, 0x0005U, word.data(), 4U));
  CHECK(bus.sent_is("03 0b 12 00 05 00 aabbccdd 28 ec"));
  bus.expect(answer({0x00}));
  CHECK(se.write_zone(Atecc608::kZoneData, Atecc608::data_address(2U, 0U), block.data(), 32U));
  CHECK(bus.sent_is("03 27 12 82 10 00 000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f 88 3b"));
  bus.expect(answer({0x00}));
  CHECK(se.write_zone(Atecc608::kZoneData, Atecc608::data_address(3U, 0U), block.data(), 32U, mac.data()));
  CHECK(bus.sent_is("03 47 12 c2 18 00 000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
                    "202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f 75 aa"));
  // Arguments that make no valid Write are not sent at all.
  const int before = bus.writes;
  CHECK(!se.write_zone(Atecc608::kZoneData, 0U, block.data(), 16U));
  CHECK(!se.write_zone(Atecc608::kZoneData, 0U, block.data(), 4U, mac.data()));
  CHECK(!se.write_zone(0x82U, 0U, block.data(), 32U));
  CHECK_EQ(bus.writes, before);
  CHECK_EQ(se.last_status(), Atecc608::kStatusNone);

  // Lock: mode bit 7 stays 0, so the chip compares the CRC before it locks.
  bus.expect(answer({0x00}));
  CHECK(se.lock_zone(false, 0x1234U));
  CHECK(bus.sent_is("03 07 17 00 34 12 9d 64"));
  bus.expect(answer({0x00}));
  CHECK(se.lock_zone(true, 0x1234U));
  CHECK(bus.sent_is("03 07 17 01 34 12 9e ee"));
}

// Leaves a good status behind, so a fault that does not reset it shows up.
void set_status_ok(Atecc608& se, ScriptBus& bus) {
  std::uint32_t v = 0;
  bus.ack = true;
  bus.expect(answer({0x01, 0x00, 0x00, 0x00}));
  CHECK(se.counter_read(0U, v));
  CHECK_EQ(se.last_status(), Atecc608::kStatusOk);
}

void test_status_or_fault() {
  ScriptBus bus;
  Atecc608 se(bus);
  std::uint32_t v = 0;
  std::uint8_t out[32];
  // The chip's own error byte is reported, for commands with and without data.
  for (const int code : {0x01, 0x03, 0x05, 0x07, 0x08, 0x0F, 0x11, 0xEE, 0xFF}) {
    const auto b = static_cast<std::uint8_t>(code);
    set_status_ok(se, bus);
    bus.expect(answer({b}));
    CHECK(!se.counter_read(0U, v));
    CHECK_EQ(se.last_status(), b);
    bus.expect(answer({b}));
    CHECK(!se.gendig_data(4U));
    CHECK_EQ(se.last_status(), b);
  }
  const auto is_fault = [&](const Bytes& reply, bool ack) {
    set_status_ok(se, bus);
    bus.expect(reply);
    bus.ack = ack;
    CHECK(!se.counter_read(0U, v));
    CHECK_EQ(se.last_status(), Atecc608::kStatusNone);
  };
  is_fault(answer({0x01, 0x00, 0x00, 0x00}), false);  // command not acknowledged
  Bytes r = answer({0x01, 0x00, 0x00, 0x00});
  for (std::size_t i = 0; i < r.size(); ++i) {        // one bad byte anywhere
    Bytes bad = r;
    bad[i] = static_cast<std::uint8_t>(bad[i] ^ 0x10U);
    is_fault(bad, true);
  }
  Bytes refusal = answer({0x0F});
  refusal[2] ^= 1U;
  is_fault(refusal, true);                            // a damaged refusal is no refusal
  is_fault(answer({0x00}), true);                     // "OK" where data was due
  is_fault(answer(range(0, 32)), true);               // the wrong amount of data
  is_fault({}, true);                                 // 0xFF only
  set_status_ok(se, bus);
  bus.expect(answer({0x01, 0x00, 0x00, 0x00}));
  bus.busy_polls = 1000;                              // no answer in time
  CHECK(!se.counter_read(0U, v));
  CHECK_EQ(se.last_status(), Atecc608::kStatusNone);
  CHECK(bus.waited_us >= 35000U && bus.waited_us < 60000U);
  set_status_ok(se, bus);
  bus.expect(answer(range(0, 32)));                   // data where a status was due
  CHECK(!se.gendig_data(4U));
  CHECK_EQ(se.last_status(), Atecc608::kStatusNone);
  set_status_ok(se, bus);
  CHECK(!se.hmac(16U, out, 32U, out));                // never sent
  CHECK_EQ(se.last_status(), Atecc608::kStatusNone);
}

// ------------------------------------------------------------------ 3. protocol
// One bus fault, at one transfer. Reads of a chip that is still working on a
// command have no number: they are NACKed anyway.
enum class Fault {
  kNone,
  kNack,        // this transfer does not happen
  kBitFlip,     // one bit is wrong on its way
  kLostAnswer,  // reads fail from here until the next command
  kCutBefore,   // the power goes before this transfer ...
  kCutAfter,    // ... or right after it did its work
  kCutInWrite,  // ... or while the chip writes a slot: a mix of old and new
};

// Just enough of a chip for the good path: slots 1 to 5 and 7, Counter 0, busy
// times at their maximum and the shortest watchdog.
class FakeSe final : public knd::drv::II2c {
 public:
  std::uint8_t bind_secret[32];
  std::uint8_t match_slot[32];
  std::uint8_t owner_slot[2][32];  // slots 4 and 5
  std::uint8_t cfg[128];
  std::uint32_t count = 0;

  Fault fault = Fault::kNone;
  long fault_at = -1;
  long transfers = 0;
  bool damage_owner_writes = false;  // every Write to slots 4 and 5 arrives damaged
  bool lose_owner_answers = false;   // every Write to slots 4 and 5 loses its answer
  bool dead = false;
  int hmac_starts = 0;
  int watchdog_bites = 0;

  explicit FakeSe(std::uint32_t c = 0, std::uint32_t match = 32U) : count(c) {
    std::memcpy(bind_secret, range(0x33, 32).data(), 32);
    AteccLimit::encode_match(match, match_slot);
    for (auto& slot : owner_slot) AteccLimit::owner_key(nullptr, kSn, slot);
    std::memset(cfg, 0, sizeof(cfg));
    std::memcpy(cfg, kSn, 4);
    std::memcpy(cfg + 8, kSn + 4, 5);
    cfg[16] = 0xC0;
    std::memset(cfg + 52, 0xFF, 4);
    std::memset(cfg + 60, 0xFF, 4);
    cfg[88] = cfg[89] = 0xFF;
    plan::apply(cfg);  // both lock bytes 0x00 = locked
  }
  void revive() {
    dead = awake_ = temp_ok_ = sha_on_ = false;
    proof_ = 0;
    fault = Fault::kNone;
  }
  std::uint32_t match() const {
    std::uint32_t m = 0;
    return AteccLimit::decode_match(match_slot, m) ? m : 0U;
  }
  std::uint32_t tries() const { return match() > count ? match() - count : 0U; }
  bool has_key(std::size_t i, const std::uint8_t* root) const {
    std::uint8_t k[32];
    AteccLimit::owner_key(root, kSn, k);
    return std::memcmp(k, owner_slot[i], 32) == 0;
  }
  bool owned_by(const std::uint8_t* root) const { return has_key(0, root) && has_key(1, root); }
  bool awake() const { return awake_; }

  bool write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept override {
    const Fault f = step(25U * static_cast<std::uint32_t>(n + 1U));
    if (dead || f == Fault::kNack) return false;
    if (addr == 0x00U) {
      if (!awake_) {
        awake_ = true;
        woke_us_ = now_us_;
        busy_until_us_ = now_us_ + 1400U;
        reply({0x11});
      }
      return after(f, false);
    }
    if (addr != 0x60U || !awake_ || now_us_ < busy_until_us_) return after(f, false);
    Bytes p(d, d + n);
    if (f == Fault::kBitFlip) p[n / 2U] = static_cast<std::uint8_t>(p[n / 2U] ^ 0x04U);
    lost_ = f == Fault::kLostAnswer;
    if (p.size() == 1U) {
      if (p[0] == 0x01U) {
        temp_ok_ = sha_on_ = false;
        proof_ = 0;
      }
      if (p[0] == 0x01U || p[0] == 0x02U) awake_ = false;
      return after(f, p[0] <= 0x02U);
    }
    run(p);
    return after(f, true);
  }
  bool read(std::uint8_t addr, std::uint8_t* out, std::size_t n) noexcept override {
    const Fault f = step(25U * static_cast<std::uint32_t>(n + 1U));
    if (f == Fault::kLostAnswer) lost_ = true;
    if (dead || lost_ || f == Fault::kNack) return false;
    if (addr != 0x60U || !awake_ || now_us_ < busy_until_us_) return after(f, false);
    for (std::size_t i = 0; i < n; ++i) out[i] = pos_ < reply_.size() ? reply_[pos_++] : std::uint8_t{0xFF};
    if (f == Fault::kBitFlip) out[n / 2U] = static_cast<std::uint8_t>(out[n / 2U] ^ 0x04U);
    return after(f, true);
  }
  bool write_read(std::uint8_t, const std::uint8_t*, std::size_t, std::uint8_t*, std::size_t) noexcept override {
    return false;
  }
  void delay_us(std::uint32_t us) noexcept override { advance(us); }

 private:
  void advance(std::uint32_t us) {
    now_us_ += us;
    if (awake_ && now_us_ - woke_us_ > 700000U) {
      awake_ = temp_ok_ = sha_on_ = false;
      proof_ = 0;
      ++watchdog_bites;
    }
  }
  Fault step(std::uint32_t us) {
    advance(us);
    if (awake_ && now_us_ < busy_until_us_) return Fault::kNone;
    const Fault f = transfers++ == fault_at ? fault : Fault::kNone;
    if (f == Fault::kCutBefore) dead = true;
    torn_ = f == Fault::kCutInWrite;
    return f;
  }
  bool after(Fault f, bool result) {
    if (f == Fault::kCutAfter || f == Fault::kCutInWrite) dead = true;
    return result && !dead;
  }
  void reply(const Bytes& payload) {
    reply_ = answer(payload);
    pos_ = 0;
  }
  static Bytes sha(std::initializer_list<Bytes> parts) {
    Bytes all, out(32);
    for (const Bytes& p : parts) all.insert(all.end(), p.begin(), p.end());
    crypto::sha256(all.data(), all.size(), out.data());
    return out;
  }
  static Bytes command_tail(std::uint8_t op, std::uint8_t p1, std::uint8_t lo, std::uint8_t hi) {
    Bytes b = {op, p1, lo, hi, kSn[8], kSn[0], kSn[1]};
    b.resize(32, 0);
    return b;
  }
  void run(const Bytes& p) {
    if (p[0] != 0x03U || p.size() < 8U || p[1] != p.size() - 1U ||
        Atecc608::crc16(p.data() + 1, p.size() - 3U) != static_cast<unsigned>(p[p.size() - 2U] | (p.back() << 8))) {
      return reply({0xFF});
    }
    const std::uint8_t op = p[2], p1 = p[3], lo = p[4], hi = p[5];
    const Bytes in(p.begin() + 6, p.end() - 2);
    const auto takes = [this](std::uint32_t ms) { busy_until_us_ = now_us_ + ms * 1000U; };
    if (op == 0x02U && p1 == 0x80U && hi == 0U && lo < 32U) {
      takes(5);
      return reply(Bytes(cfg + 4U * lo, cfg + 4U * lo + 32U));
    }
    if (op == 0x02U && p1 == 0x82U && lo == 0x18U && hi == 0U) {
      takes(5);
      return reply(Bytes(match_slot, match_slot + 32));
    }
    if (op == 0x24U && lo == 0U) {
      takes(25);
      if (p1 == 1U && count >= match()) return reply({0x0F});
      if (p1 == 1U) ++count;
      return reply({static_cast<std::uint8_t>(count), static_cast<std::uint8_t>(count >> 8),
                    static_cast<std::uint8_t>(count >> 16), 0});
    }
    if (op == 0x47U && p1 == 0x04U && lo == 2U) {
      takes(36);
      ++hmac_starts;
      if (count >= match()) return reply({0x0F});
      ++count;
      sha_on_ = true;
      message_.clear();
      return reply({0x00});
    }
    if (op == 0x47U && p1 == 0x01U && sha_on_ && lo == 64U && in.size() == 64U) {
      takes(36);
      message_.insert(message_.end(), in.begin(), in.end());
      return reply({0x00});
    }
    if (op == 0x47U && p1 == 0xC2U && sha_on_ && lo == in.size() && lo < 64U) {
      takes(36);
      sha_on_ = false;
      message_.insert(message_.end(), in.begin(), in.end());
      Bytes h(32);
      crypto::hmac_sha256(bind_secret, 32, message_.data(), message_.size(), h.data());
      return reply(h);
    }
    if (op == 0x16U && p1 == 0U && in.size() == 20U) {
      takes(20);
      const Bytes rnd = sha({{static_cast<std::uint8_t>(++nonces_)}});
      temp_ = sha({rnd, in, {0x16, 0x00, 0x00}});
      temp_ok_ = true;
      gendig_slot_ = -1;
      return reply(rnd);
    }
    if (op == 0x28U && p1 == 0x01U && (lo == 4U || lo == 5U) && hi == 0U && in.size() == 77U) {
      takes(40);
      if (!temp_ok_) return reply({0x0F});
      temp_ok_ = false;
      Bytes tail(24, 0);  // OtherData is zero, so only the serial number is left
      tail[15] = kSn[8];
      tail[20] = kSn[0];
      tail[21] = kSn[1];
      const std::uint8_t* key = owner_slot[lo - 4U];
      if (sha({Bytes(key, key + 32), temp_, tail}) != Bytes(in.begin() + 32, in.begin() + 64)) return reply({0x01});
      proof_ = lo;
      return reply({0x00});
    }
    if (op == 0x15U && p1 == 0x02U && (lo == 7U || lo == 1U) && temp_ok_) {
      takes(25);
      if (proof_ != (lo == 7U ? 4 : 5)) return reply({0x0F});  // KeyConfig.ReqAuth, AuthKey
      proof_ = 0;
      std::uint8_t key[32];
      AteccLimit::owner_key(nullptr, kSn, key);
      temp_ = sha({Bytes(key, key + 32), command_tail(op, p1, lo, hi), temp_});
      gendig_slot_ = lo;
      return reply({0x00});
    }
    if (op == 0x12U && p1 == 0xC2U && hi == 0U && in.size() == 64U && (lo == 0x18U || lo == 0x20U || lo == 0x28U)) {
      takes(45);
      const bool owner = lo != 0x18U;
      if (owner && lose_owner_answers) lost_ = true;
      if (owner && damage_owner_writes) return reply({0xFF});
      if (!temp_ok_ || gendig_slot_ != (lo == 0x20U ? 1 : 7)) return reply({0x0F});  // SlotConfig.WriteKey
      temp_ok_ = false;
      Bytes plain(32);
      for (std::size_t i = 0; i < 32U; ++i) plain[i] = static_cast<std::uint8_t>(in[i] ^ temp_[i]);
      if (sha({temp_, command_tail(op, p1, lo, hi), plain}) != Bytes(in.begin() + 32, in.end())) return reply({0x0F});
      std::uint8_t* slot = !owner ? match_slot : lo == 0x20U ? owner_slot[0] : owner_slot[1];
      if (torn_) {
        // Neither the old value nor the new one.
        for (std::size_t i = 0; i < 32U; ++i) slot[i] = static_cast<std::uint8_t>(slot[i] ^ (plain[i] << 1) ^ i);
        return;
      }
      std::memcpy(slot, plain.data(), 32);
      return reply({0x00});
    }
    reply({0x03});
  }

  bool awake_ = false, temp_ok_ = false, sha_on_ = false, lost_ = false, torn_ = false;
  std::uint64_t now_us_ = 0, woke_us_ = 0, busy_until_us_ = 0;
  Bytes reply_, temp_, message_;
  std::size_t pos_ = 0;
  int gendig_slot_ = -1;
  int proof_ = 0;  // the owner slot whose key the host has just proved
  int nonces_ = 0;
};

const Bytes kRootA = range(0x60, 32);
const Bytes kRootB = range(0x61, 32);

// What bind() has to return: HMAC over "KND-BIND-v1", zeros up to 192 bytes,
// and the input.
Bytes bind_ref(const std::uint8_t secret[32], const Bytes& in) {
  Bytes m = {'K', 'N', 'D', '-', 'B', 'I', 'N', 'D', '-', 'v', '1'};
  m.resize(192, 0);
  m.insert(m.end(), in.begin(), in.end());
  Bytes h(32);
  crypto::hmac_sha256(secret, 32, m.data(), m.size(), h.data());
  return h;
}

struct Rig {
  FakeSe chip;
  Atecc608 se{chip};
  AteccLimit limit{se};
  explicit Rig(std::uint32_t count = 0, std::uint32_t match = 32U, const std::uint8_t* owner = nullptr)
      : chip(count, match) {
    for (auto& slot : chip.owner_slot) AteccLimit::owner_key(owner, kSn, slot);
  }
};

void test_bind_and_tries() {
  Rig r(22U);
  const Bytes in = range(0x05, 32);
  std::uint8_t out[32];
  std::uint32_t n = 99;
  const Bytes ref = bind_ref(r.chip.bind_secret, in);
  for (std::uint32_t left = 10U; left > 0U; --left) {
    CHECK(r.limit.tries_left(n));
    CHECK_EQ(n, left);
    CHECK(r.limit.bind(in.data(), out));
    CHECK_MEM(out, ref.data(), 32);
    CHECK(!r.chip.awake());
  }
  CHECK(r.limit.tries_left(n));
  CHECK_EQ(n, 0U);
  std::memset(out, 0xA5, 32);
  CHECK(!r.limit.bind(in.data(), out));
  CHECK_EQ(r.se.last_status(), Atecc608::kStatusExecution);
  CHECK(all_zero(out, 32));
  CHECK_EQ(r.chip.count, 32U);
  CHECK_EQ(r.chip.hmac_starts, 11);

  // A torn or blank match value reads as "no tries", which is not an error.
  for (const std::uint8_t junk : {0xFF, 0x01}) {
    Rig t;
    t.chip.match_slot[4] = junk;
    n = 99;
    CHECK(t.limit.tries_left(n));
    CHECK_EQ(n, 0U);
    CHECK(t.limit.settle() == SeStatus::kNotConfigured);
    CHECK_EQ(t.chip.count, 0U);
  }
  Rig silent;
  silent.chip.dead = true;
  n = 99;
  CHECK(!silent.limit.tries_left(n));
  CHECK_EQ(n, 0U);
  CHECK(!silent.limit.bind(in.data(), out));
  CHECK(silent.limit.settle() == SeStatus::kNoAnswer);
  CHECK(silent.limit.check_setup() == SeStatus::kNoAnswer);
  CHECK(silent.limit.refill(nullptr) == SeStatus::kNoAnswer);
  CHECK(silent.limit.adopt(kRootA.data()) == SeStatus::kNoAnswer);
  CHECK(silent.limit.release(kRootA.data()) == SeStatus::kNoAnswer);
}

void test_refill() {
  // Every distance to the next match, from "just refilled" to "at the limit".
  for (std::uint32_t c = 0; c <= 64U; ++c) {
    Rig r(c, 64U, kRootA.data());
    CHECK(r.limit.refill(kRootA.data()) == SeStatus::kOk);
    CHECK_EQ(r.chip.tries(), 10U);
    CHECK_EQ(r.chip.match(), AteccLimit::next_match(c));
    CHECK(!r.chip.awake());
    CHECK_EQ(r.chip.watchdog_bites, 0);  // up to 31 increments of 25 ms
  }
  // Not the owner: refused, and nothing changed.
  Rig r(30U, 32U, kRootA.data());
  CHECK(r.limit.refill(kRootB.data()) == SeStatus::kRefused);
  CHECK(r.limit.refill(nullptr) == SeStatus::kRefused);
  CHECK(r.limit.adopt(kRootB.data()) == SeStatus::kRefused);
  CHECK(r.limit.release(kRootB.data()) == SeStatus::kRefused);
  CHECK_EQ(r.chip.count, 30U);
  CHECK_EQ(r.chip.match(), 32U);
  CHECK(r.chip.owned_by(kRootA.data()));
  // End of life.
  Rig last(2097100U, 2097120U);
  CHECK(last.limit.refill(nullptr) == SeStatus::kOk);
  CHECK_EQ(last.chip.tries(), 10U);
  Rig worn(2097111U, 2097120U);
  CHECK(worn.limit.refill(nullptr) == SeStatus::kWornOut);
  CHECK_EQ(worn.chip.match(), 2097120U);
  CHECK_EQ(worn.chip.count, 2097111U);
}

void test_owner_changes() {
  Rig r(0U, 32U);
  CHECK(r.limit.adopt(kRootA.data()) == SeStatus::kOk);
  CHECK(r.chip.owned_by(kRootA.data()));
  CHECK_EQ(r.chip.tries(), 10U);
  CHECK(r.limit.adopt(kRootA.data()) == SeStatus::kOk);  // again: already done
  CHECK(r.limit.adopt(kRootB.data()) == SeStatus::kRefused);
  CHECK(r.limit.release(kRootA.data()) == SeStatus::kOk);
  CHECK(r.chip.owned_by(nullptr));
  CHECK(r.limit.release(kRootA.data()) == SeStatus::kOk);
  CHECK(r.limit.adopt(kRootB.data()) == SeStatus::kOk);
  CHECK(r.chip.owned_by(kRootB.data()));

  // The write runs, but its answer never arrives, in either round: no claim
  // about the owner, and the same call puts things right later.
  Rig lost;
  lost.chip.lose_owner_answers = true;
  CHECK(lost.limit.adopt(kRootA.data()) == SeStatus::kNoAnswer);
  lost.chip.lose_owner_answers = false;
  CHECK(lost.limit.adopt(kRootA.data()) == SeStatus::kOk);
  CHECK(lost.chip.owned_by(kRootA.data()));
  lost.chip.lose_owner_answers = true;
  CHECK(lost.limit.release(kRootA.data()) == SeStatus::kNoAnswer);
  lost.chip.lose_owner_answers = false;
  CHECK(lost.limit.release(kRootA.data()) == SeStatus::kOk);
  CHECK(lost.chip.owned_by(nullptr));
  // The write never gets through undamaged: that is the bus, not an owner.
  Rig noisy;
  noisy.chip.damage_owner_writes = true;
  CHECK(noisy.limit.adopt(kRootA.data()) == SeStatus::kNoAnswer);
  CHECK(noisy.chip.owned_by(nullptr));
}

void test_settle_and_setup() {
  struct Case {
    std::uint32_t count, match, tries;
    SeStatus st;
  };
  const Case cases[] = {
      {22U, 32U, 10U, SeStatus::kOk},             // normal: nothing to do
      {30U, 32U, 2U, SeStatus::kOk},              // tries used: stay used
      {32U, 32U, 0U, SeStatus::kOk},
      {21U, 32U, 10U, SeStatus::kOk},             // one too many
      {23U, 64U, 10U, SeStatus::kOk},             // the longest a refill can leave
      {0U, 64U, 10U, SeStatus::kOk},
      {22U, 96U, 10U, SeStatus::kOk},             // 64 too many: still settled
      {21U, 96U, 75U, SeStatus::kNotConfigured},  // more: hands off
      {0U, 2097120U, 2097120U, SeStatus::kNotConfigured},
  };
  for (const Case& c : cases) {
    Rig r(c.count, c.match, kRootA.data());
    CHECK(r.limit.settle() == c.st);
    CHECK_EQ(r.chip.tries(), c.tries);
    CHECK_EQ(r.chip.match(), c.match);
  }
  Rig r;
  CHECK(r.limit.check_setup() == SeStatus::kOk);
  for (const std::size_t i : {plan::kOffLockValue, plan::kOffLockConfig}) {
    Rig u;
    u.chip.cfg[i] = plan::kUnlocked;
    CHECK(u.limit.check_setup() == SeStatus::kNotConfigured);
  }
  // One wrong bit that matters: slot 2 without LimitedUse, KdfIvLoc not off,
  // KdfIvStr, a reserved byte, slot 5's KeyConfig, slot 4 without NoMac, slots
  // 7 and 1 without ReqAuth or with another AuthKey.
  const struct { std::size_t at; std::uint8_t bit; } wrong[] = {
      {24U, 0x20U},  {72U, 0x10U},  {73U, 1U},    {83U, 1U},    {106U, 0x40U},
      {28U, 0x10U},  {110U, 0x80U}, {111U, 0x01U}, {98U, 0x80U}, {99U, 0x01U}};
  for (const auto& w : wrong) {
    Rig u;
    u.chip.cfg[w.at] = static_cast<std::uint8_t>(u.chip.cfg[w.at] ^ w.bit);
    CHECK(u.limit.check_setup() == SeStatus::kNotConfigured);
  }
  // UserExtra, UserExtraAdd: a stranger may set them after the lock. The chip
  // stays a good one.
  Rig u;
  u.chip.cfg[84] = 0x55U;
  u.chip.cfg[85] = 0x61U;
  CHECK(u.limit.check_setup() == SeStatus::kOk);
}

constexpr Fault kBusFaults[] = {Fault::kNack, Fault::kBitFlip, Fault::kLostAnswer};
constexpr Fault kCuts[] = {Fault::kCutBefore, Fault::kCutAfter, Fault::kCutInWrite};

// Runs `op` once per transfer it makes and per fault, each time on a new chip.
template <typename Make, typename Op, typename Verify, std::size_t N>
void sweep(const Fault (&faults)[N], Make make, Op op, Verify verify) {
  Rig clean = make();
  op(clean);
  CHECK_EQ(clean.chip.watchdog_bites, 0);
  const long total = clean.chip.transfers;
  CHECK(total > 4);
  for (const Fault f : faults) {
    for (long at = 0; at < total; ++at) {
      Rig r = make();
      r.chip.fault = f;
      r.chip.fault_at = at;
      const auto result = op(r);
      const int before = check::failures();
      verify(r, result);
      if (check::failures() != before) std::printf("    ... fault %d at transfer %ld\n", static_cast<int>(f), at);
    }
  }
}

void test_one_bus_fault() {
  // One fault anywhere never changes the outcome of anything but bind().
  const auto at_limit = [] { return Rig(23U, 32U, kRootA.data()); };  // the most increments: 31
  const auto fresh = [] { return Rig(0U, 32U); };
  sweep(kBusFaults, at_limit, [](Rig& r) { return r.limit.refill(kRootA.data()); },
        [](Rig& r, SeStatus st) {
          CHECK(st == SeStatus::kOk);
          CHECK_EQ(r.chip.tries(), 10U);
        });
  sweep(kBusFaults, at_limit, [](Rig& r) { return r.limit.refill(kRootB.data()); },
        [](Rig& r, SeStatus st) {
          CHECK(st == SeStatus::kRefused);
          CHECK_EQ(r.chip.count, 23U);
          CHECK_EQ(r.chip.match(), 32U);
        });
  sweep(kBusFaults, fresh, [](Rig& r) { return r.limit.adopt(kRootA.data()); },
        [](Rig& r, SeStatus st) {
          CHECK(st == SeStatus::kOk);
          CHECK(r.chip.owned_by(kRootA.data()));
          CHECK_EQ(r.chip.tries(), 10U);
        });
  sweep(kBusFaults, at_limit, [](Rig& r) { return r.limit.release(kRootA.data()); },
        [](Rig& r, SeStatus st) {
          CHECK(st == SeStatus::kOk);
          CHECK(r.chip.owned_by(nullptr));
          CHECK_EQ(r.chip.tries(), 10U);
        });
  sweep(kBusFaults, fresh, [](Rig& r) { return r.limit.settle(); },
        [](Rig& r, SeStatus st) {
          CHECK(st == SeStatus::kOk);
          CHECK_EQ(r.chip.tries(), 10U);
        });
  sweep(kBusFaults, fresh, [](Rig& r) { return r.limit.check_setup(); },
        [](Rig&, SeStatus st) { CHECK(st == SeStatus::kOk); });
  sweep(kBusFaults, fresh,
        [](Rig& r) {
          std::uint32_t n = 99;
          return r.limit.tries_left(n) ? n : 99U;
        },
        [](Rig&, std::uint32_t n) { CHECK_EQ(n, 32U); });
}

void test_bind_never_repeats() {
  const Bytes in = range(0x05, 32);
  const auto make = [] { return Rig(22U, 32U); };
  const Bytes ref = bind_ref(make().chip.bind_secret, in);
  struct Result {
    bool ok;
    std::uint8_t out[32];
  };
  const auto op = [&](Rig& r) {
    Result res;
    std::memset(res.out, 0xA5, 32);
    res.ok = r.limit.bind(in.data(), res.out);
    return res;
  };
  const auto verify = [&](Rig& r, const Result& res) {
    CHECK(r.chip.hmac_starts <= 1);
    CHECK(r.chip.count <= 23U);
    CHECK(res.ok ? std::memcmp(res.out, ref.data(), 32) == 0 && r.chip.count == 23U : all_zero(res.out, 32));
  };
  sweep(kBusFaults, make, op, verify);
  sweep(kCuts, make, op, verify);
}

void test_power_cuts() {
  // Wherever the power goes: settle() at the next boot leaves ten tries or
  // fewer, and the owner (old or new) gets exactly ten again. A match value
  // written half reads as no tries; only a refill can write it again.
  const auto recovered = [](Rig& r, const std::uint8_t* root) {
    std::uint32_t m = 0;
    const bool torn = !AteccLimit::decode_match(r.chip.match_slot, m);
    CHECK(r.chip.tries() <= 41U);
    CHECK(r.limit.settle() == (torn ? SeStatus::kNotConfigured : SeStatus::kOk));
    CHECK(r.chip.tries() <= 10U);
    CHECK(r.limit.refill(root) == SeStatus::kOk);
    CHECK_EQ(r.chip.tries(), 10U);
  };
  const auto make = [] { return Rig(23U, 32U, kRootA.data()); };
  int torn_keys = 0;
  sweep(kCuts, make, [](Rig& r) { return r.limit.refill(kRootA.data()); },
        [&](Rig& r, SeStatus) {
          r.chip.revive();
          recovered(r, kRootA.data());
        });
  // A hand-over: at every moment slot 4 has an owner's key only if slot 5 has
  // it too, and both the owner and (where the cut left the chip free) the next
  // owner can go on from there. That includes a key slot nobody can read.
  const auto cut_hand_over = [&](Rig& r) {
    r.chip.revive();
    if (r.chip.has_key(0, kRootA.data())) CHECK(r.chip.has_key(1, kRootA.data()));
    if (!r.chip.has_key(0, nullptr) && !r.chip.has_key(0, kRootA.data())) {
      ++torn_keys;
      CHECK(r.chip.has_key(1, kRootA.data()));
      CHECK(r.limit.refill(kRootA.data()) == SeStatus::kRefused);
      CHECK(r.limit.refill(nullptr) == SeStatus::kRefused);
    } else {
      recovered(r, r.chip.has_key(0, nullptr) ? nullptr : kRootA.data());
    }
  };
  for (const bool then_adopt : {false, true}) {
    const auto go_on = [&](Rig& r, SeStatus) {
      cut_hand_over(r);
      const std::uint8_t* const next = then_adopt ? kRootA.data() : nullptr;
      CHECK((then_adopt ? r.limit.adopt(kRootA.data()) : r.limit.release(kRootA.data())) == SeStatus::kOk);
      CHECK(r.chip.owned_by(next));
      CHECK_EQ(r.chip.tries(), 10U);
    };
    sweep(kCuts, make, [](Rig& r) { return r.limit.release(kRootA.data()); }, go_on);
    sweep(kCuts, [] { return Rig(23U, 32U); }, [](Rig& r) { return r.limit.adopt(kRootA.data()); }, go_on);
  }
  CHECK_EQ(torn_keys, 4);  // slot 4, once per hand-over and way to go on
  // Whatever a cut hand-over left in slot 5, a chip with the factory key in
  // slot 4 is free, and the next owner clears it.
  sweep(kCuts, make, [](Rig& r) { return r.limit.release(kRootA.data()); },
        [&](Rig& r, SeStatus) {
          r.chip.revive();
          const bool is_free = r.chip.has_key(0, nullptr);
          CHECK(r.limit.adopt(kRootB.data()) == (is_free ? SeStatus::kOk : SeStatus::kRefused));
          CHECK(!is_free || r.chip.owned_by(kRootB.data()));
        });
}

void test_open_with_a_chip_that_is_awake() {
  // Another device's traffic woke the chip, or an old answer is still there.
  Rig r;
  std::uint32_t n = 0, v = 0;
  const std::uint8_t zero = 0;
  (void)r.chip.write(0x00U, &zero, 1U);
  r.chip.delay_us(650000U);  // 50 ms before its watchdog runs out
  CHECK(r.se.open());
  CHECK_EQ(r.se.last_status(), Atecc608::kStatusAfterWake);
  r.chip.delay_us(600000U);  // open() started a new period
  CHECK(r.se.counter_read(0U, v));
  const Bytes unread = hex("03 07 03 00 00 00 05 38");  // no such command: status 0x03, or 0xFF
  CHECK(r.chip.write(0x60U, unread.data(), unread.size()));
  CHECK(!r.se.wake());  // finds the old answer ...
  CHECK_EQ(r.se.last_status(), Atecc608::kStatusNone);  // ... which is no answer to a wake pulse
  CHECK(r.chip.write(0x60U, unread.data(), unread.size()));
  CHECK(r.limit.tries_left(n));
  CHECK_EQ(n, 32U);
}

}  // namespace

int main() {
  test_encrypted_write_vector();
  test_owner_proof_vector();
  test_match_values();
  test_owner_keys();
  test_frames();
  test_status_or_fault();
  test_bind_and_tries();
  test_refill();
  test_owner_changes();
  test_settle_and_setup();
  test_one_bus_fault();
  test_bind_never_repeats();
  test_power_cuts();
  test_open_with_a_chip_that_is_awake();
  return check::finish("vault_test_atecc_limit");
}
