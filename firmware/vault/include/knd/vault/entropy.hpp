#pragma once
// Random numbers for the Key: a start-up self-test of the STM32 TRNG, then
// every number mixed from that TRNG and a second source, the ATECC608B
// (docs/security/security_report.md F11, fix 11).
//
// The vault key, the 24 words, the pairing key and all passwords come from
// here. With one source only, a bad batch or a doctored generator would make
// all of them guessable. Mixed, an attacker has to know what BOTH gave.
// Hardware-free and host-tested (tests/test_entropy.cpp). NOT RUN ON SILICON.
//
// Construction (HMAC = HMAC-SHA256(key, message), || = joined, n = 64-bit
// little-endian counter, one step per HMAC input):
//
//   begin()    T    = 1024 TRNG bytes, all of them through TrngHealth
//              S1/2 = second source, 32 bytes each; c1/2 = 1 when that block
//                     counts, else 0 and the block is 32 zero bytes
//              pool = HMAC("KND-KEY-RNG-v1", UID || T || c1 || S1 || c2 || S2)
//   fill(len)  len >= 16, and the block S read now counts:
//                pool = HMAC(pool, "src2" || n || S)
//              for every 32 bytes (or the rest):
//                F    = 40 fresh TRNG bytes, through TrngHealth
//                out  = HMAC(pool, "out " || n || F), cut to what is needed
//                pool = HMAC(pool, "next" || n || F)
//
// Why it holds:
//   - Never weaker than the TRNG alone: every 32 bytes given out take 40
//     fresh TRNG bytes, also when the pool is known. (40 and not 32, because
//     a hash needs 64 bits more than it gives out to lose nothing that
//     matters, NIST SP 800-90C.) A bad or hostile second source can only add
//     to the pool; it never sees the TRNG or the pool, so it can't steer it.
//   - TRNG broken in a way that the tests miss: the pool holds 64 bytes from
//     the ATECC608B and gets 32 more before every key-sized request. (Those
//     bytes cross the I2C bus in the clear: against someone who probes the
//     bus at that moment, only the TRNG counts.)
//   - A later RAM dump does not give earlier numbers: the pool they came from
//     is replaced through a one-way step after each block.
//   - The UID is not secret. It only keeps two Keys apart if everything else
//     were the same.

#include <cstddef>
#include <cstdint>

#include "knd/vault/hal.hpp"

namespace knd::vault {

// A second, independent source of random bytes. Untrusted: what it returns is
// checked and mixed, and the Key works without it.
class IEntropySource {
 public:
  // false = nothing to use this time (no chip, bus error).
  [[nodiscard]] virtual bool read32(std::uint8_t out[32]) noexcept = 0;

 protected:
  ~IEntropySource() = default;
};

// Health tests on the raw TRNG bytes, after NIST SP 800-90B section 4.4. They
// find a TRNG that is dead or badly off, not one that was made predictable on
// purpose; the mixing is there for that.
//
//   Test                                   Limit             False alarm, good TRNG
//   Repetition count (4.4.1), per byte     9 equal in a row  2^-64 per byte
//   Adaptive proportion (4.4.2), 512 B     first byte 32x    2^-85 per window
//   Share of ones, same window (4096 bits) 2048 +/- 320      2^-75 per window
//
// Even over 1 GB, far more than a Key reads in its life, that is about 2^-34
// in all, so an alarm means broken hardware. There is room for a TRNG that is
// a bit worse than the datasheet: at 6 bits of entropy per byte the first two
// are still at 2^-48 and 2^-31, and bits that are 1 in 52 % of cases set the
// last one off with 2^-44.
// They do catch: any stuck byte, any pattern that repeats after 16 bytes or
// less, and bits with 40 % / 60 % ones or worse (99.8 % per window).
class TrngHealth {
 public:
  static constexpr std::uint32_t kRepeatLimit = 9U;
  static constexpr std::uint32_t kWindowBytes = 512U;
  static constexpr std::uint32_t kSameLimit = 32U;
  static constexpr std::uint32_t kOnesOff = 320U;

  enum class Fault : std::uint8_t {
    kNone = 0,
    kHardware = 1,    // the TRNG itself reported an error (set by MixedTrng)
    kRepeated = 2,    // repetition count
    kProportion = 3,  // adaptive proportion
    kBiased = 4,      // share of ones
  };

  // Tests the next bytes from the TRNG, in order. false = failed, now or
  // earlier: a failure is final.
  [[nodiscard]] bool feed(const std::uint8_t* data, std::size_t len) noexcept;
  Fault fault() const noexcept { return fault_; }

 private:
  std::uint32_t run_ = 0;        // equal bytes in a row, up to now
  std::uint32_t in_window_ = 0;  // bytes seen of this window
  std::uint32_t same_ = 0;       // of those, equal to the first one
  std::uint32_t ones_ = 0;
  std::uint8_t last_ = 0;
  std::uint8_t first_ = 0;
  Fault fault_ = Fault::kNone;
};

class MixedTrng final : public hal::ITrng {
 public:
  static constexpr std::size_t kUidBytes = 12U;
  static constexpr std::size_t kSelfTestBytes = 2U * TrngHealth::kWindowBytes;  // SP 800-90B: at least 1024
  static constexpr int kSelfTestRounds = 3;
  static constexpr std::size_t kFreshBytes = 40U;  // TRNG bytes for each block of 32 out
  static constexpr std::size_t kKeySized = 16U;    // from here on the second source is read again

  MixedTrng(hal::ITrng& hw, IEntropySource& second, const std::uint8_t uid[kUidBytes]) noexcept;
  ~MixedTrng();
  MixedTrng(const MixedTrng&) = delete;
  MixedTrng& operator=(const MixedTrng&) = delete;

  // Self-test and seed; call once at start-up. false = the TRNG is no good,
  // and fill() then says false until the next reset.
  // Another round is allowed only when the TRNG itself reported an error: the
  // cure for a seed error is to restart the RNG and read again, and the
  // driver has restarted it by then. (The driver also says so for a word that
  // is 0 or the same as the last one, which is chance once in 2^31 words.)
  // Bytes that fail the health tests never get a second chance: a false alarm
  // there does not happen, and trying until it passes would hide a TRNG that
  // is half broken.
  [[nodiscard]] bool begin() noexcept;

  // len >= kKeySized reads the second source over I2C (about 25 ms with the
  // ATECC608B); shorter requests never touch the bus. On false all of `out`
  // is zero. A TRNG error fails this call only; bytes that fail the health
  // tests, which go on here, fail all later calls too.
  [[nodiscard]] bool fill(std::uint8_t* out, std::size_t len) noexcept override;

  // Whether the last block of the second source counted. Not when it gave no
  // answer, a block whose halves are equal (an ATECC608B with an unlocked
  // config zone says FF FF 00 00 over and over) or the block it gave before.
  // For the log only: the Key works either way.
  bool second_source_ok() const noexcept { return second_ok_; }
  TrngHealth::Fault fault() const noexcept { return fault_; }

 private:
  enum class State : std::uint8_t { kNew, kReady, kFailed };

  bool self_test_and_seed() noexcept;
  bool read_hw(std::uint8_t* out, std::size_t len) noexcept;
  bool read_second(std::uint8_t out[32]) noexcept;
  void step(const char label[4], const std::uint8_t* data, std::size_t len, std::uint8_t out[32]) const noexcept;
  void give_up() noexcept;

  hal::ITrng& hw_;
  IEntropySource& second_;
  TrngHealth health_;
  std::uint64_t n_ = 0;
  std::uint8_t uid_[kUidBytes];
  std::uint8_t pool_[32] = {};
  std::uint8_t last_second_[32] = {};  // SHA-256 of the last block that counted, not the block
  bool have_last_second_ = false;
  bool second_ok_ = false;
  State state_ = State::kNew;
  TrngHealth::Fault fault_ = TrngHealth::Fault::kNone;
};

}  // namespace knd::vault
