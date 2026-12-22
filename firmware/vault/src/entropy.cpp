#include "knd/vault/entropy.hpp"

#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::vault {

// ------------------------------------------------------------------ health tests
bool TrngHealth::feed(const std::uint8_t* data, std::size_t len) noexcept {
  for (std::size_t i = 0; i < len && fault_ == Fault::kNone; ++i) {
    const std::uint8_t b = data[i];
    run_ = (run_ > 0U && b == static_cast<std::uint8_t>(last8_)) ? run_ + 1U : 1U;
    last8_ = last8_ << 8 | b;

    // The first 8 bytes of these 1024 once more: the TRNG goes round in a circle.
    const bool came_back = in_cycle_ >= sizeof(mark_) && last8_ == mark_;
    ++in_cycle_;
    if (in_cycle_ == sizeof(mark_)) mark_ = last8_;
    if (in_cycle_ == kCycleBytes) in_cycle_ = 0U;

    if (in_window_ == 0U) {
      first_ = b;
      same_ = 0U;
      ones_ = 0U;
      changed_ = 0U;
    }
    if (b == first_) ++same_;
    for (std::uint32_t v = b; v != 0U; v >>= 1) ones_ += v & 1U;
    ++in_window_;
    // At the end of each word but the first: compare it with the one before.
    if (in_window_ >= 8U && in_window_ % 4U == 0U) changed_ |= static_cast<std::uint32_t>(last8_ ^ last8_ >> 32);
    if (in_window_ == kWindowBytes) in_window_ = 0U;

    if (run_ >= kRepeatLimit) {
      fault_ = Fault::kRepeated;
    } else if (came_back) {
      fault_ = Fault::kCycle;
    } else if (same_ >= kSameLimit) {
      fault_ = Fault::kProportion;
    } else if (in_window_ == 0U && changed_ != 0xFFFFFFFFU) {
      fault_ = Fault::kStuckBit;
    } else if (in_window_ == 0U &&
               (ones_ >= kWindowBytes * 4U + kOnesOff || ones_ <= kWindowBytes * 4U - kOnesOff)) {
      fault_ = Fault::kBiased;
    }
  }
  return fault_ == Fault::kNone;
}

// ------------------------------------------------------------------ mixing
MixedTrng::MixedTrng(hal::ITrng& hw, IEntropySource& second, const std::uint8_t uid[kUidBytes]) noexcept
    : hw_(hw), second_(second) {
  std::memcpy(uid_, uid, kUidBytes);
}

MixedTrng::~MixedTrng() { crypto::wipe(pool_, sizeof(pool_)); }

void MixedTrng::give_up() noexcept {
  crypto::wipe(pool_, sizeof(pool_));
  state_ = State::kFailed;
}

bool MixedTrng::read_hw(std::uint8_t* out, std::size_t len) noexcept {
  if (!hw_.fill(out, len)) {
    fault_ = TrngHealth::Fault::kHardware;
    return false;
  }
  if (!health_.feed(out, len)) {
    fault_ = health_.fault();
    return false;
  }
  return true;
}

bool MixedTrng::read_second(std::uint8_t out[32]) noexcept {
  second_ok_ = second_.read32(out);
  // Equal halves cover every pattern of 1, 2, 4, 8 or 16 bytes, among them
  // what an ATECC608B says before its config zone is locked. Real random
  // bytes do that once in 2^128.
  second_ok_ = second_ok_ && std::memcmp(out, out + 16, 16U) != 0;
  if (second_ok_) {
    std::uint8_t id[32];
    crypto::sha256(out, 32U, id);
    if (have_last_second_ && std::memcmp(id, last_second_, sizeof(id)) == 0) second_ok_ = false;
    std::memcpy(last_second_, id, sizeof(id));
    have_last_second_ = true;
  }
  if (!second_ok_) crypto::wipe(out, 32U);
  return second_ok_;
}

bool MixedTrng::begin() noexcept {
  for (int round = 0; round < kSelfTestRounds && (state_ == State::kNew || state_ == State::kRetry); ++round) {
    try_to_start();
  }
  return state_ == State::kReady;
}

void MixedTrng::try_to_start() noexcept {
  fault_ = TrngHealth::Fault::kNone;
  health_ = TrngHealth{};
  if (self_test_and_seed()) {
    state_ = State::kReady;
  } else if (fault_ == TrngHealth::Fault::kHardware) {
    state_ = State::kRetry;
  } else {
    give_up();
  }
}

bool MixedTrng::self_test_and_seed() noexcept {
  static constexpr char kLabel[] = "KND-KEY-RNG-v1";
  crypto::HmacSha256 seed;
  seed.init(reinterpret_cast<const std::uint8_t*>(kLabel), sizeof(kLabel) - 1U);
  seed.update(uid_, sizeof(uid_));
  std::uint8_t b[64];
  static_assert(kSelfTestBytes % sizeof(b) == 0U && kSelfTestBytes % TrngHealth::kWindowBytes == 0U,
                "the self-test ends with a full window");
  bool ok = true;
  // The tested bytes go into the seed too: with 1024 of them the pool is
  // strong even if the TRNG gives far less than 8 bits per byte.
  for (std::size_t done = 0; ok && done < kSelfTestBytes; done += sizeof(b)) {
    ok = read_hw(b, sizeof(b));
    if (ok) seed.update(b, sizeof(b));
  }
  // Twice, so that a chip that always gives the same block is known now.
  for (int i = 0; ok && i < 2; ++i) {
    const std::uint8_t counts = read_second(b) ? 1U : 0U;
    seed.update(&counts, 1U);
    seed.update(b, 32U);
  }
  if (ok) seed.final(pool_);
  crypto::wipe(&seed, sizeof(seed));
  crypto::wipe(b, sizeof(b));
  return ok;
}

void MixedTrng::step(const char label[4], const std::uint8_t* data, std::size_t len,
                     std::uint8_t out[32]) const noexcept {
  std::uint8_t head[12];
  std::memcpy(head, label, 4U);
  for (std::size_t i = 0; i < 8U; ++i) head[4U + i] = static_cast<std::uint8_t>(n_ >> (8U * i));
  crypto::HmacSha256 m;
  m.init(pool_, sizeof(pool_));
  m.update(head, sizeof(head));
  m.update(data, len);
  m.final(out);  // `out` may be the pool: the key was taken in by init()
}

bool MixedTrng::fill(std::uint8_t* out, std::size_t len) noexcept {
  if (state_ == State::kRetry) try_to_start();
  if (state_ != State::kReady) {
    crypto::wipe(out, len);
    return false;
  }
  std::uint8_t fresh[kFreshBytes];
  std::uint8_t block[32];
  if (len >= kKeySized && read_second(block)) {
    ++n_;
    step("src2", block, sizeof(block), pool_);
  }
  bool ok = true;
  for (std::size_t done = 0; ok && done < len;) {
    ok = read_hw(fresh, sizeof(fresh));
    if (!ok) break;
    ++n_;
    step("out ", fresh, sizeof(fresh), block);
    step("next", fresh, sizeof(fresh), pool_);
    const std::size_t part = len - done < sizeof(block) ? len - done : sizeof(block);
    std::memcpy(out + done, block, part);
    done += part;
  }
  crypto::wipe(fresh, sizeof(fresh));
  crypto::wipe(block, sizeof(block));
  if (!ok) {
    crypto::wipe(out, len);
    if (fault_ == TrngHealth::Fault::kHardware) {
      fault_ = TrngHealth::Fault::kNone;  // over once the driver has restarted the RNG: the next call may work
    } else {
      give_up();
    }
  }
  return ok;
}

}  // namespace knd::vault
