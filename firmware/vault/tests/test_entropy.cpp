// The Key's random numbers (knd/vault/entropy.hpp): start-up self-test of the
// STM32 TRNG, mixing with the ATECC608B and the chip UID, and the adapter for
// the ATECC608B over a simulated I2C bus.
//
// Known answers (mixing_known_answers): made with this Python script, which
// shares no code with the firmware (hashlib and hmac only).
//
//   import hashlib, hmac
//   sha = lambda b: hashlib.sha256(b).digest()
//   mac = lambda k, m: hmac.new(k, m, hashlib.sha256).digest()
//   le = lambda v, n: v.to_bytes(n, "little")
//   def stream(name, seed):                      # endless test bytes
//       i = 0
//       while True:
//           yield from sha(name + bytes([seed]) + le(i, 4)); i += 1
//   def run(second):                             # second: does the ATECC block count?
//       hw, se = stream(b"test trng", 1), stream(b"test atecc", 1)
//       take = lambda s, n: bytes(next(s) for _ in range(n))
//       uid, pools, outs, n = bytes(range(1, 13)), [], [], 0
//       src = lambda: b"\x01" + take(se, 32) if second else bytes(33)
//       pool = mac(b"KND-KEY-RNG-v1", uid + take(hw, 1024) + src() + src())
//       pools.append(pool)
//       for size in (1, 12, 16, 33):
//           out = b""
//           if size >= 16 and second:
//               n += 1; pool = mac(pool, b"src2" + le(n, 8) + take(se, 32))
//           while len(out) < size:
//               n += 1; f = take(hw, 40)
//               out += mac(pool, b"out " + le(n, 8) + f)
//               pool = mac(pool, b"next" + le(n, 8) + f)
//           outs.append(out[:size]); pools.append(pool)
//       return pools[0].hex(), b"".join(outs).hex(), pools[-1].hex()
//   for s in (True, False):
//       print(s, *run(s), sep="\n")

#include <algorithm>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "check.hpp"
#include "entropy_atecc.hpp"
#include "knd/drivers/atecc608.hpp"
#include "knd/vault/comms_link.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/entropy.hpp"
#include "knd/vault/strike_log.hpp"
#include "knd/vault/ui/input.hpp"
#include "knd/vault/vault_session.hpp"
#include "knd/vault/vault_store.hpp"
#include "sim_hal.hpp"

using knd::vault::MixedTrng;
using knd::vault::TrngHealth;
using Fault = knd::vault::TrngHealth::Fault;

namespace {

constexpr std::size_t kLengths[] = {0, 1, 12, 16, 31, 32, 33, 200};
constexpr std::uint8_t kUid[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};

using Bytes = std::vector<std::uint8_t>;

Bytes hex(const char* s) {
  auto nib = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
  Bytes b;
  for (; s[0] != 0; s += 2) b.push_back(static_cast<std::uint8_t>(nib(s[0]) << 4 | nib(s[1])));
  return b;
}

bool all_zero(const Bytes& b) {
  return std::all_of(b.begin(), b.end(), [](std::uint8_t v) { return v == 0U; });
}

// Endless repeatable test bytes: SHA-256(name || seed || block number, LE32).
class Stream {
 public:
  Stream(const char* name, std::uint8_t seed) : name_(name), seed_(seed) {}
  std::uint8_t next() {
    const auto i = static_cast<std::uint32_t>(pos / 32U);
    if (i != have_) {
      std::string m = name_;
      m.push_back(static_cast<char>(seed_));
      for (int k = 0; k < 4; ++k) m.push_back(static_cast<char>(i >> (8 * k)));
      knd::crypto::sha256(reinterpret_cast<const std::uint8_t*>(m.data()), m.size(), block_);
      have_ = i;
    }
    return block_[pos++ % 32U];
  }
  std::uint64_t pos = 0;

 private:
  std::string name_;
  std::uint8_t seed_;
  std::uint8_t block_[32] = {};
  std::uint32_t have_ = 0xFFFFFFFFU;
};

// The STM32 TRNG, healthy or broken in one of several ways.
class FakeTrng final : public knd::hal::ITrng {
 public:
  explicit FakeTrng(std::uint8_t seed = 1) : good("test trng", seed), coin("test coin", seed) {}

  enum class Mode { kGood, kPattern, kBiased };
  Mode mode = Mode::kGood;
  Bytes pattern;            // kPattern: repeated for ever
  int ones_percent = 50;    // kBiased: chance of a 1, for each bit
  int fail_calls = 0;       // this many calls report an error first
  long good_bytes = -1;     // >= 0: reports an error once this many bytes are out
  int calls = 0;
  std::size_t given = 0;
  Stream good;
  Stream coin;

  bool fill(std::uint8_t* out, std::size_t len) noexcept override {
    ++calls;
    if (fail_calls > 0) {
      --fail_calls;
      if (len > 0U) out[0] = 0xA5;  // the real driver also leaves what it had so far
      return false;
    }
    for (std::size_t i = 0; i < len; ++i) {
      if (good_bytes == 0) return false;
      if (good_bytes > 0) --good_bytes;
      out[i] = byte();
      ++given;
    }
    return true;
  }

 private:
  std::uint8_t byte() {
    if (mode == Mode::kPattern) return pattern[given % pattern.size()];
    if (mode == Mode::kGood) return good.next();
    std::uint8_t b = 0;
    for (int i = 0; i < 8; ++i) {
      const int r = coin.next() | (coin.next() << 8);
      b = static_cast<std::uint8_t>((b << 1) | (r * 100 < ones_percent * 65536 ? 1 : 0));
    }
    return b;
  }
};

// The second source, as MixedTrng sees it.
class FakeSecond final : public knd::vault::IEntropySource {
 public:
  explicit FakeSecond(std::uint8_t seed = 1) : good("test atecc", seed) {}
  enum class Mode { kGood, kMissing, kPattern, kSameBlock };
  Mode mode = Mode::kGood;
  Bytes pattern;
  int calls = 0;
  Stream good;

  bool read32(std::uint8_t out[32]) noexcept override {
    ++calls;
    if (mode == Mode::kMissing) return false;
    if (mode == Mode::kSameBlock) good.pos = 0;
    for (std::size_t i = 0; i < 32U; ++i) out[i] = mode == Mode::kPattern ? pattern[i % pattern.size()] : good.next();
    return true;
  }
};

FakeSecond missing() {
  FakeSecond s;
  s.mode = FakeSecond::Mode::kMissing;
  return s;
}

// Fills a buffer that held 0xEE before, and checks that nothing is written
// past its end.
bool draw(knd::hal::ITrng& rng, std::size_t n, Bytes& out) {
  Bytes b(n + 8U, 0xEE);
  const bool ok = rng.fill(b.data(), n);
  for (std::size_t i = n; i < b.size(); ++i) CHECK_EQ(b[i], 0xEE);
  b.resize(n);
  out = b;
  return ok;
}

Bytes take(knd::hal::ITrng& rng, std::size_t n) {
  Bytes b;
  CHECK(draw(rng, n, b));
  return b;
}

// Whether `needle` is anywhere in the memory of `obj` (what a RAM dump shows).
bool in_ram_of(const MixedTrng& obj, const Bytes& needle) {
  const auto* p = reinterpret_cast<const std::uint8_t*>(&obj);
  return std::search(p, p + sizeof(obj), needle.begin(), needle.end()) != p + sizeof(obj);
}

// ------------------------------------------------------------------ health tests
// A window of 512 bytes with exactly 2048 ones and no byte more than 8 times:
// the 70 byte values with four ones, in a cycle.
Bytes balanced_window() {
  Bytes four;
  for (unsigned v = 0; v < 256U; ++v) {
    if (std::bitset<8>(v).count() == 4U) four.push_back(static_cast<std::uint8_t>(v));
  }
  Bytes w;
  for (std::size_t i = 0; i < 512U; ++i) w.push_back(four[i % four.size()]);
  return w;
}

Fault feed(const Bytes& b) {
  TrngHealth h;
  const bool ok = h.feed(b.data(), b.size());
  CHECK_EQ(ok, h.fault() == Fault::kNone);
  return h.fault();
}

void health_limits() {
  const Bytes base = balanced_window();
  CHECK(feed(base) == Fault::kNone);

  // Repetition count: 8 equal bytes in a row pass, 9 do not, also when they
  // are split over two calls.
  Bytes w = base;
  for (std::size_t i = 100; i < 108U; ++i) w[i] = 0x0F;
  CHECK(feed(w) == Fault::kNone);
  w[108] = 0x0F;
  CHECK(feed(w) == Fault::kRepeated);
  TrngHealth h;
  CHECK(h.feed(w.data(), 104));
  CHECK(!h.feed(w.data() + 104, 5));
  CHECK(!h.feed(base.data(), base.size()));  // failed stays failed
  CHECK(h.fault() == Fault::kRepeated);

  // Adaptive proportion: the first byte of a window up to 31 times in it.
  for (std::size_t same : {31U, 32U}) {
    w = base;
    std::replace(w.begin(), w.end(), std::uint8_t{0x99}, std::uint8_t{0xF0});
    for (std::size_t i = 0; i < same; ++i) w[i * 16U] = 0x99;
    CHECK(feed(w) == (same < 32U ? Fault::kNone : Fault::kProportion));
  }

  // Share of ones in a window: 2048 +/- 319 passes, +/- 320 does not.
  for (const bool more : {true, false}) {
    for (const int off : {319, 320}) {
      w = base;
      for (int i = 0; i < off; ++i) {  // one bit more (or less) in each of `off` bytes
        std::uint8_t& b = w[static_cast<std::size_t>(i)];
        unsigned can_flip = more ? ~static_cast<unsigned>(b) & 0xFFU : b;
        for (int skip = i % 4; skip > 0; --skip) can_flip &= can_flip - 1U;
        b = static_cast<std::uint8_t>(b ^ (can_flip & (~can_flip + 1U)));
      }
      int ones = 0;
      for (const std::uint8_t b : w) ones += static_cast<int>(std::bitset<8>(b).count());
      CHECK_EQ(ones, more ? 2048 + off : 2048 - off);
      CHECK(feed(w) == (off < 320 ? Fault::kNone : Fault::kBiased));
    }
  }

  // A healthy source never trips it (4 MB here; the chance per window is far
  // below 2^-70), and the counters start afresh in each window.
  Stream s("test trng", 9);
  TrngHealth lon;
  Bytes chunk(4096);
  for (int i = 0; i < 1024; ++i) {
    for (auto& b : chunk) b = s.next();
    if (!lon.feed(chunk.data(), chunk.size())) break;
  }
  CHECK(lon.fault() == Fault::kNone);
}

// ------------------------------------------------------------------ start-up
void expect_dead(FakeTrng& hw, Fault why) {
  FakeSecond se;
  MixedTrng rng(hw, se, kUid);
  CHECK(!rng.begin());
  CHECK(rng.fault() == why);
  CHECK(!rng.second_source_ok());
  CHECK_EQ(se.calls, 0);
  for (const std::size_t n : kLengths) {
    Bytes b;
    CHECK(!draw(rng, n, b));
    CHECK(all_zero(b));
  }
  // Final until the next reset, even if the TRNG looks fine again.
  hw.mode = FakeTrng::Mode::kGood;
  hw.fail_calls = 0;
  hw.good_bytes = -1;
  Bytes b;
  CHECK(!rng.begin());
  CHECK(!draw(rng, 32, b));
  CHECK(all_zero(b));
  CHECK_EQ(se.calls, 0);
}

void self_test_catches_a_bad_trng() {
  struct Stuck {
    const char* bytes;
    Fault why;
  };
  const Stuck stuck[] = {
      {"00", Fault::kRepeated},
      {"ff", Fault::kRepeated},
      {"5a", Fault::kRepeated},
      {"12ed34cb", Fault::kProportion},                              // one word, over and over
      {"12ed34cb56a978870f", Fault::kProportion},                    // odd length
      {"12ed34cb56a97887", Fault::kProportion},                      // two words in turn
      {"12ed34cb56a978879a65bc43de2100ff", Fault::kProportion},      // four words
  };
  for (const Stuck& s : stuck) {
    FakeTrng hw;
    hw.mode = FakeTrng::Mode::kPattern;
    hw.pattern = hex(s.bytes);
    expect_dead(hw, s.why);
  }
  for (const int percent : {5, 25, 35, 40, 60, 65, 75, 95}) {
    FakeTrng hw;
    hw.mode = FakeTrng::Mode::kBiased;
    hw.ones_percent = percent;
    FakeSecond se;
    MixedTrng rng(hw, se, kUid);
    CHECK(!rng.begin());
    CHECK(rng.fault() != Fault::kNone && rng.fault() != Fault::kHardware);
    Bytes b;
    CHECK(!draw(rng, 32, b));
    CHECK(all_zero(b));
  }
  // A small bias is not worth a dead Key: the mixing deals with it.
  for (const int percent : {49, 50, 51}) {
    FakeTrng hw;
    hw.mode = FakeTrng::Mode::kBiased;
    hw.ones_percent = percent;
    FakeSecond se;
    MixedTrng rng(hw, se, kUid);
    CHECK(rng.begin());
  }
}

void self_test_retries_only_what_the_chip_reports() {
  // The RNG's own seed / clock error: read again, at most 3 rounds in all.
  for (const int fails : {0, 1, 2}) {
    FakeTrng hw;
    hw.fail_calls = fails;
    FakeSecond se;
    MixedTrng rng(hw, se, kUid);
    CHECK(rng.begin());
    CHECK(rng.fault() == Fault::kNone);
    CHECK_EQ(hw.given, MixedTrng::kSelfTestBytes);  // a round that failed is thrown away
  }
  FakeTrng dead;
  dead.fail_calls = 1000000;
  expect_dead(dead, Fault::kHardware);
  FakeTrng dead2;
  dead2.fail_calls = 1000000;
  FakeSecond se;
  MixedTrng rng(dead2, se, kUid);
  CHECK(!rng.begin());
  CHECK_EQ(dead2.calls, 3);
  // Dies in the middle of the test, for good.
  FakeTrng half;
  half.good_bytes = 700;
  expect_dead(half, Fault::kHardware);
  // Bytes that fail the statistics get no second chance.
  FakeTrng flat;
  flat.mode = FakeTrng::Mode::kPattern;
  flat.pattern = {0x00};
  MixedTrng rng2(flat, se, kUid);
  CHECK(!rng2.begin());
  CHECK(flat.given <= 64U);
}

void nothing_before_begin() {
  FakeTrng hw;
  FakeSecond se;
  MixedTrng rng(hw, se, kUid);
  Bytes b;
  CHECK(!draw(rng, 32, b));
  CHECK(all_zero(b));
  CHECK(!draw(rng, 0, b));
  CHECK_EQ(hw.calls, 0);
  CHECK(rng.begin());
  const std::size_t used = hw.given;
  CHECK(rng.begin());  // a second call changes nothing
  CHECK_EQ(hw.given, used);
  CHECK_EQ(se.calls, 2);
  CHECK(draw(rng, 32, b));
}

// ------------------------------------------------------------------ mixing
void mixing_known_answers() {
  struct Known {
    bool second;
    const char *pool0, *out, *pool;
  };
  const Known known[] = {
      {true, "db94336696069c07403572348b75699ae3a7de5931c01c8d841a12c59d0953ad",
       "30ca707ff0ccc2e6e32b2e114800faa1b534fa5052f0c9b18fc34a7b02a3186f8fb26ca7215c71d0380973c134f9ed000c54df0f8a59"
       "dc6bb79907b1879e",
       "58092d904fe8f953d1d66210af0f8c7bbc78f64b9574e20cbd33f734ba05553d"},
      {false, "1c947411278bce4425a12792b88f0a546d9e02f7ae29b6746455031a12a0e4ff",
       "fbd4ed708b2ccd03aeaa37cc118965f08c773b4a86e9062cbe90731836a95ba4f7b1e972c28e4b24b90ff9791308f6c633e2984f3dcf"
       "c658ea7cbebe85f6",
       "e3b0171cf7147522c7cd793ceff85c5b7200291a4a4e248b8de316d31dc75094"},
  };
  for (const Known& k : known) {
    FakeTrng hw;
    FakeSecond se;
    if (!k.second) se.mode = FakeSecond::Mode::kMissing;
    MixedTrng rng(hw, se, kUid);
    CHECK(rng.begin());
    CHECK(in_ram_of(rng, hex(k.pool0)));
    Bytes all;
    for (const std::size_t n : {1U, 12U, 16U, 33U}) {
      const Bytes b = take(rng, n);
      all.insert(all.end(), b.begin(), b.end());
    }
    CHECK(all == hex(k.out));
    // Ratchet: a RAM dump taken now shows the new pool, not the old one and
    // not the numbers that were handed out.
    CHECK(in_ram_of(rng, hex(k.pool)));
    CHECK(!in_ram_of(rng, hex(k.pool0)));
    for (const int at : {1, 13, 29, 53}) CHECK(!in_ram_of(rng, Bytes(all.begin() + at, all.begin() + at + 8)));
    // Nor the last blocks of the two sources.
    Bytes last;
    for (se.good.pos -= k.second ? 32U : 0U; last.size() < 8U;) last.push_back(se.good.next());
    if (k.second) CHECK(!in_ram_of(rng, last));
    last.clear();
    for (hw.good.pos -= MixedTrng::kFreshBytes; last.size() < 8U;) last.push_back(hw.good.next());
    CHECK(!in_ram_of(rng, last));
  }
}

void lengths() {
  FakeTrng hw;
  FakeSecond se;
  MixedTrng rng(hw, se, kUid);
  CHECK(rng.begin());
  Bytes seen;
  for (const std::size_t n : kLengths) {
    const std::size_t hw0 = hw.given;
    const int se0 = se.calls;
    const Bytes b = take(rng, n);
    // At least as many fresh TRNG bytes as bytes handed out, always.
    CHECK_EQ(hw.given - hw0, (n + 31U) / 32U * MixedTrng::kFreshBytes);
    CHECK_EQ(se.calls - se0, n >= 16U ? 1 : 0);
    if (n >= 12U) CHECK(std::search(seen.begin(), seen.end(), b.begin(), b.begin() + 12) == seen.end());
    seen.insert(seen.end(), b.begin(), b.end());
    if (n >= 64U) CHECK(!std::equal(b.begin(), b.begin() + 32, b.begin() + 32));
  }
  static_assert(MixedTrng::kFreshBytes >= 32U, "never fewer fresh bytes than bytes handed out");
}

// First bytes of a Key with this TRNG, this second source and this UID.
Bytes first(std::uint8_t hw_seed, FakeSecond se, const std::uint8_t uid[12], std::size_t n) {
  FakeTrng hw(hw_seed);
  MixedTrng rng(hw, se, uid);
  CHECK(rng.begin());
  return take(rng, n);
}

void each_source_counts_by_itself() {
  std::uint8_t uid2[12];
  std::memcpy(uid2, kUid, 12);
  uid2[11] ^= 1U;
  // 8 bytes: a request that does not read the second source again, so this
  // also shows that the start-up seed has it.
  for (const std::size_t n : {8U, 32U}) {
    const Bytes a = first(1, FakeSecond(1), kUid, n);
    CHECK(a == first(1, FakeSecond(1), kUid, n));  // same everything: the test is repeatable
    CHECK(a != first(1, FakeSecond(2), kUid, n));  // TRNG known or broken: the ATECC608B alone is enough
    CHECK(a != first(2, FakeSecond(1), kUid, n));  // ATECC608B known or fake: the TRNG alone is enough
    // Last resort: two Keys whose TRNGs give the same bytes and that have no
    // second source. The UID keeps them apart, but it is not a secret: it
    // adds no strength against someone who can read it.
    CHECK(first(1, missing(), kUid, n) == first(1, missing(), kUid, n));
    CHECK(first(1, missing(), kUid, n) != first(1, missing(), uid2, n));
  }
  // The second source is mixed in again for a key-sized request, not only at
  // start-up.
  Bytes got[2];
  for (int i = 0; i < 2; ++i) {
    FakeTrng hw;
    FakeSecond se;
    MixedTrng rng(hw, se, kUid);
    CHECK(rng.begin());
    if (i == 1) se.good.pos += 32U;
    got[i] = take(rng, 32);
  }
  CHECK(got[0] != got[1]);
}

void second_source_without_entropy() {
  // Each of these: the Key keeps working on the TRNG, the status says so,
  // and the output is exactly that of a Key with no second source at all.
  const char* patterns[] = {"ffff0000", "ff00ff00", "00ffff00", "00", "ff", "77", "0123456789abcdef"};
  for (const char* p : patterns) {
    FakeTrng hw;
    FakeSecond se;
    se.mode = FakeSecond::Mode::kPattern;
    se.pattern = hex(p);
    MixedTrng rng(hw, se, kUid);
    CHECK(rng.begin());
    CHECK(!rng.second_source_ok());
    CHECK(take(rng, 32) == first(1, missing(), kUid, 32));
    CHECK(!rng.second_source_ok());
  }
  {
    // A good-looking block, but the same one each time: known by the end of
    // begin(), which reads twice.
    FakeTrng hw;
    FakeSecond se;
    se.mode = FakeSecond::Mode::kSameBlock;
    MixedTrng rng(hw, se, kUid);
    CHECK(rng.begin());
    CHECK(!rng.second_source_ok());
    (void)take(rng, 200);
    CHECK(!rng.second_source_ok());
    se.mode = FakeSecond::Mode::kGood;  // comes back to life
    se.good.pos = 320;
    (void)take(rng, 16);
    CHECK(rng.second_source_ok());
  }
  {
    // The chip stops answering later: noticed at the next key-sized request.
    FakeTrng hw;
    FakeSecond se;
    MixedTrng rng(hw, se, kUid);
    CHECK(rng.begin());
    CHECK(rng.second_source_ok());
    se.mode = FakeSecond::Mode::kMissing;
    CHECK(!all_zero(take(rng, 32)));
    CHECK(!rng.second_source_ok());
  }
}

void small_requests_leave_the_second_source_alone() {
  FakeTrng hw;
  FakeSecond se;
  MixedTrng rng(hw, se, kUid);
  CHECK(rng.begin());
  CHECK_EQ(se.calls, 2);
  for (std::size_t n = 0; n < 16U; ++n) (void)take(rng, n);
  char pw[28];
  CHECK(knd::ui::generate_password(knd::ui::Recipe::kFull20, rng, pw));
  CHECK_EQ(std::strlen(pw), 20U);
  char pk[6];
  CHECK(knd::vault::make_passkey(rng, pk));
  CHECK_EQ(se.calls, 2);
  (void)take(rng, 16);
  CHECK_EQ(se.calls, 3);
}

void ratchet() {
  // Someone with a later RAM dump who can even make both sources repeat what
  // they gave before still does not get the earlier number back.
  FakeTrng hw;
  FakeSecond se;
  MixedTrng rng(hw, se, kUid);
  CHECK(rng.begin());
  for (const std::size_t n : {8U, 32U}) {
    const std::uint64_t hw0 = hw.good.pos, se0 = se.good.pos;
    const Bytes before = take(rng, n);
    hw.good.pos = hw0;
    se.good.pos = se0 + 32U;  // the very same block would be refused
    CHECK(take(rng, n) != before);
  }
}

// ------------------------------------------------------------------ TRNG trouble while running
void trng_error_in_the_middle() {
  for (const long left : {0L, 1L, 39L, 40L, 41L, 120L, 279L}) {
    FakeTrng hw;
    FakeSecond se;
    MixedTrng rng(hw, se, kUid);
    CHECK(rng.begin());
    hw.good_bytes = left;
    Bytes b;
    CHECK(!draw(rng, 200, b));
    CHECK(all_zero(b));
    // A seed error is over once the driver has restarted the RNG.
    hw.good_bytes = -1;
    CHECK(rng.fault() == Fault::kNone);
    CHECK(!all_zero(take(rng, 200)));
  }
}

void trng_breaks_while_running() {
  // The same tests run on every byte the Key uses. Bytes that fail them mean
  // a broken TRNG: no more random numbers until the next reset.
  struct Broken {
    FakeTrng::Mode mode;
    const char* pattern;
    int percent;
    int max_calls;  // 1-byte requests until it must have been noticed
  };
  const Broken broken[] = {
      {FakeTrng::Mode::kPattern, "00", 0, 1},
      {FakeTrng::Mode::kPattern, "12ed34cb56a97887", 0, 26},
      {FakeTrng::Mode::kBiased, "00", 65, 26},
  };
  for (const Broken& k : broken) {
    FakeTrng hw;
    FakeSecond se;
    MixedTrng rng(hw, se, kUid);
    CHECK(rng.begin());
    (void)take(rng, 32);
    hw.mode = k.mode;
    hw.pattern = hex(k.pattern);
    hw.ones_percent = k.percent;
    Bytes b;
    int calls = 1;
    while (calls <= k.max_calls && draw(rng, 1, b)) ++calls;
    CHECK(calls <= k.max_calls);
    CHECK(all_zero(b));
    CHECK(rng.fault() != Fault::kNone);
    hw.mode = FakeTrng::Mode::kGood;
    const int se0 = se.calls;
    CHECK(!draw(rng, 32, b));
    CHECK(all_zero(b));
    CHECK_EQ(se.calls, se0);
    CHECK(!rng.begin());
  }
  // The pool of a Key that gave up is gone from RAM (pool as in
  // mixing_known_answers, second source missing).
  const Bytes pool0 = hex("1c947411278bce4425a12792b88f0a546d9e02f7ae29b6746455031a12a0e4ff");
  FakeTrng hw;
  FakeSecond se = missing();
  MixedTrng rng(hw, se, kUid);
  CHECK(rng.begin());
  CHECK(in_ram_of(rng, pool0));
  hw.mode = FakeTrng::Mode::kPattern;
  hw.pattern = {0x00};
  Bytes b;
  CHECK(!draw(rng, 1, b));
  CHECK(!in_ram_of(rng, pool0));
}

// ------------------------------------------------------------------ the vault on top
void a_key_with_a_dead_trng_can_still_be_read() {
  using knd::vault::Status;
  constexpr std::uint8_t kPin[4] = {1, 2, 3, 1};
  constexpr std::uint8_t kPin2[4] = {3, 2, 1, 3};
  const Bytes words(32, 0x24);
  sim::SimFlash flash;
  sim::SimBattery battery;
  sim::SimBinder binder;
  knd::vault::EntryPlaintext entry{};
  std::memset(&entry, 'a', sizeof(entry));
  entry.entry_flags = knd::vault::kFlagOccupied;
  for (const bool dead : {false, true}) {  // the second round is a later boot of the same Key
    FakeTrng hw;
    if (dead) {
      hw.mode = FakeTrng::Mode::kPattern;
      hw.pattern = {0x00};
    }
    FakeSecond se;
    MixedTrng rng(hw, se, kUid);
    CHECK_EQ(rng.begin(), !dead);
    knd::vault::VaultStore store{flash, battery, rng};
    knd::vault::StrikeLog strikes{flash, battery};
    knd::vault::VaultSession session{store, strikes, rng, binder};
    if (!dead) {
      CHECK(session.begin() == Status::kNotProvisioned);
      CHECK(session.provision(kPin, sizeof(kPin), words.data(), 1000U) == Status::kOk);
      CHECK(session.write_entry(5, entry) == Status::kOk);
      continue;
    }
    CHECK(session.begin() == Status::kOk);
    CHECK(session.unlock(kPin, sizeof(kPin)) == Status::kOk);
    knd::vault::EntryPlaintext out{};
    CHECK(session.read_entry(5, out) == Status::kOk);
    CHECK_MEM(&out, &entry, sizeof(out));
    // Nothing that needs a new number, and nothing is lost by trying.
    CHECK(session.write_entry(6, entry) == Status::kTrngError);
    CHECK(session.change_pin(kPin2, sizeof(kPin2)) == Status::kTrngError);
    session.lock();
    CHECK(session.unlock(kPin, sizeof(kPin)) == Status::kOk);
    CHECK(session.read_entry(5, out) == Status::kOk);
    // A new Key does not get a vault at all.
    sim::SimFlash blank;
    knd::vault::VaultStore store2{blank, battery, rng};
    knd::vault::StrikeLog strikes2{blank, battery};
    knd::vault::VaultSession session2{store2, strikes2, rng, binder};
    CHECK(session2.begin() == Status::kNotProvisioned);
    CHECK(session2.provision(kPin, sizeof(kPin), words.data(), 1000U) == Status::kTrngError);
    CHECK(!session2.unlocked());
  }
}

// ------------------------------------------------------------------ ATECC608B over I2C
// Just enough of the chip for wake, Random and sleep, written from the
// datasheet's framing (count, data, CRC-16 low byte first).
class SimAteccBus final : public knd::drv::II2c {
 public:
  bool fitted = true;
  bool locked = true;       // config zone locked: real random numbers
  bool bad_crc = false;
  bool never_done = false;  // NACKs for ever after a command
  int status = -1;          // >= 0: answers Random with this status byte
  bool awake = false;
  int transfers = 0;
  int randoms = 0;
  int sleeps = 0;
  bool last_was_sleep = false;
  Stream chip{"test atecc", 7};

  bool write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept override {
    ++transfers;
    last_was_sleep = addr == 0x60U && n == 1U && d[0] == 0x01U;
    if (last_was_sleep) ++sleeps;
    if (addr == 0x00U) {
      if (fitted) {
        awake = true;
        answer({0x11});
      }
      return false;  // nobody acknowledges address 0
    }
    if (addr != 0x60U || !fitted || !awake) return false;
    if (last_was_sleep) {
      awake = false;
      return true;
    }
    CHECK(n == 8U && d[0] == 0x03U && d[1] == 7U && d[2] == 0x1BU);  // the only command allowed here
    ++randoms;
    if (status >= 0) {
      answer({static_cast<std::uint8_t>(status)});
      return true;
    }
    Bytes r;
    static constexpr std::uint8_t kUnlocked[4] = {0xFF, 0xFF, 0x00, 0x00};
    for (std::size_t i = 0; i < 32U; ++i) r.push_back(locked ? chip.next() : kUnlocked[i % 4U]);
    answer(r);
    if (bad_crc) reply_.back() ^= 0x40U;
    return true;
  }
  bool read(std::uint8_t addr, std::uint8_t* out, std::size_t n) noexcept override {
    ++transfers;
    last_was_sleep = false;
    if (addr != 0x60U || !fitted || !awake || (never_done && randoms > 0) || n > reply_.size()) return false;
    std::copy_n(reply_.begin(), n, out);
    reply_.erase(reply_.begin(), reply_.begin() + static_cast<long>(n));
    return true;
  }
  bool write_read(std::uint8_t, const std::uint8_t*, std::size_t, std::uint8_t*, std::size_t) noexcept override {
    ++transfers;
    return false;
  }
  void delay_us(std::uint32_t) noexcept override {}

 private:
  void answer(const Bytes& data) {
    reply_.assign(1, static_cast<std::uint8_t>(data.size() + 3U));
    reply_.insert(reply_.end(), data.begin(), data.end());
    const std::uint16_t c = knd::drv::Atecc608::crc16(reply_.data(), reply_.size());
    reply_.push_back(static_cast<std::uint8_t>(c));
    reply_.push_back(static_cast<std::uint8_t>(c >> 8));
  }
  Bytes reply_;
};

void atecc_adapter_always_ends_with_sleep() {
  struct Case {
    const char* what;
    void (*set)(SimAteccBus&);
    bool ok;
  };
  const Case cases[] = {
      {"locked", [](SimAteccBus&) {}, true},
      {"unlocked", [](SimAteccBus& b) { b.locked = false; }, true},  // MixedTrng sorts this one out
      {"not fitted", [](SimAteccBus& b) { b.fitted = false; }, false},
      {"bad CRC", [](SimAteccBus& b) { b.bad_crc = true; }, false},
      {"no answer", [](SimAteccBus& b) { b.never_done = true; }, false},
      {"health test error", [](SimAteccBus& b) { b.status = 0x08; }, false},
      {"execution error", [](SimAteccBus& b) { b.status = 0x0F; }, false},
  };
  for (const Case& c : cases) {
    SimAteccBus bus;
    c.set(bus);
    knd::drv::Atecc608 chip(bus);
    knd::stm32::AteccEntropy src(chip);
    std::uint8_t out[32];
    std::memset(out, 0xEE, sizeof(out));
    const bool ok = src.read32(out);
    if (ok != c.ok || !bus.last_was_sleep || bus.awake) std::printf("  case: %s\n", c.what);
    CHECK_EQ(ok, c.ok);
    CHECK(bus.last_was_sleep);
    CHECK(!bus.awake);
    if (!c.ok) CHECK(all_zero(Bytes(out, out + 32)));
  }
}

void whole_chain_over_i2c() {
  for (const bool locked : {true, false}) {
    FakeTrng hw;
    SimAteccBus bus;
    bus.locked = locked;
    knd::drv::Atecc608 chip(bus);
    knd::stm32::AteccEntropy src(chip);
    MixedTrng rng(hw, src, kUid);
    CHECK(rng.begin());
    CHECK_EQ(rng.second_source_ok(), locked);
    CHECK(!bus.awake);
    const int quiet = bus.transfers;
    for (std::size_t n = 0; n < 16U; ++n) (void)take(rng, n);
    CHECK_EQ(bus.transfers, quiet);  // small requests: not one I2C transfer
    const int before = bus.randoms;
    (void)take(rng, 32);
    (void)take(rng, 200);
    CHECK_EQ(bus.randoms, before + 2);
    CHECK(bus.last_was_sleep && !bus.awake);
    CHECK_EQ(rng.second_source_ok(), locked);
  }
}

}  // namespace

int main() {
  health_limits();
  self_test_catches_a_bad_trng();
  self_test_retries_only_what_the_chip_reports();
  nothing_before_begin();
  mixing_known_answers();
  lengths();
  each_source_counts_by_itself();
  second_source_without_entropy();
  small_requests_leave_the_second_source_alone();
  ratchet();
  trng_error_in_the_middle();
  trng_breaks_while_running();
  a_key_with_a_dead_trng_can_still_be_read();
  atecc_adapter_always_ends_with_sleep();
  whole_chain_over_i2c();
  return check::finish("vault_test_entropy");
}
