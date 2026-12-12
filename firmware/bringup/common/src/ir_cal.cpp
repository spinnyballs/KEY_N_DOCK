#include "knd/bringup/ir_cal.hpp"

#include <cstdio>
#include <cstring>

#include "knd/protocols.hpp"

namespace knd::bringup {

bool Prbs9::next_bit() noexcept {
  const auto bit = static_cast<std::uint16_t>(((s_ >> 8) ^ (s_ >> 4)) & 1U);
  s_ = static_cast<std::uint16_t>(((s_ << 1) | bit) & 0x1FFU);
  return bit != 0U;
}

std::uint8_t Prbs9::next_byte() noexcept {
  std::uint8_t v = 0;
  for (unsigned i = 0; i < 8U; ++i) {
    if (next_bit()) v = static_cast<std::uint8_t>(v | (1U << i));
  }
  return v;
}

void Prbs9::skip_bytes(std::uint32_t n) noexcept {
  const std::uint32_t bits = static_cast<std::uint32_t>((static_cast<std::uint64_t>(n) * 8U) % 511U);
  for (std::uint32_t i = 0; i < bits; ++i) (void)next_bit();
}

void test_payload(std::uint16_t seq, std::uint8_t out[kTestPayload]) noexcept {
  Prbs9 p;
  p.skip_bytes(static_cast<std::uint32_t>(seq) * kTestPayload);
  for (std::size_t i = 0; i < kTestPayload; ++i) out[i] = p.next_byte();
}

namespace {
void put16(std::uint8_t* p, std::uint16_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v);
  p[1] = static_cast<std::uint8_t>(v >> 8);
}
std::uint16_t get16(const std::uint8_t* p) noexcept {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
std::uint32_t get32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
unsigned popcount8(std::uint8_t v) noexcept {
  unsigned c = 0;
  while (v != 0U) {
    v = static_cast<std::uint8_t>(v & (v - 1U));
    ++c;
  }
  return c;
}
}  // namespace

std::size_t make_test_frame(std::uint16_t seq, std::uint8_t out[kTestFrameBytes]) noexcept {
  out[0] = knd::proto::kIrSync0;
  out[1] = knd::proto::kIrSync1;
  out[2] = kTestType;
  put16(out + 3, seq);
  put16(out + 5, 0xFFFFU);  // TOTAL: endless stream
  out[7] = static_cast<std::uint8_t>(kTestPayload);
  test_payload(seq, out + 8);
  const std::uint32_t crc = knd::proto::crc32_ieee(out + 2, 6U + kTestPayload);
  for (unsigned i = 0; i < 4U; ++i) out[8U + kTestPayload + i] = static_cast<std::uint8_t>(crc >> (8U * i));
  return kTestFrameBytes;
}

void IrCalRx::feed(std::uint8_t b) noexcept {
  ++st_.bytes;
  if (n_ == 0U) {
    if (b == knd::proto::kIrSync0) buf_[n_++] = b;
    else ++st_.junk_bytes;
    return;
  }
  if (n_ == 1U) {
    if (b == knd::proto::kIrSync1) {
      buf_[n_++] = b;
    } else {
      ++st_.junk_bytes;  // the lone 0xD0
      n_ = 0U;
      if (b == knd::proto::kIrSync0) buf_[n_++] = b;
      else ++st_.junk_bytes;
    }
    return;
  }
  buf_[n_++] = b;
  if (n_ == 8U) {
    const bool test = buf_[2] == kTestType && buf_[7] == kTestPayload;
    if (!test) {
      // Real protocol frame or a header hit by an error: skip it as one unit.
      if (buf_[2] != kTestType && buf_[7] <= knd::proto::kIrChunkBytes) ++st_.other_frames;
      else ++st_.frames_bad;
      n_ = 0U;
      return;
    }
  }
  if (n_ == kTestFrameBytes) finish_frame();
}

void IrCalRx::finish_frame() noexcept {
  n_ = 0U;
  const std::uint16_t seq = get16(buf_ + 3);
  std::uint8_t exp[kTestPayload];
  test_payload(seq, exp);
  std::uint32_t bits = 0;
  for (std::size_t i = 0; i < kTestPayload; ++i) bits += popcount8(static_cast<std::uint8_t>(buf_[8 + i] ^ exp[i]));
  const bool crc_ok = get32(buf_ + 8 + kTestPayload) == knd::proto::crc32_ieee(buf_ + 2, 6U + kTestPayload);
  if (crc_ok && bits == 0U) {
    ++st_.frames_ok;
  } else {
    ++st_.frames_bad;
    // Too many differing bits means the seq itself was hit: the expected
    // payload is wrong, so count no bit errors; assume it was the next frame.
    if (bits > kMaxBitErrorsPerFrame) {
      if (have_last_) last_seq_ = static_cast<std::uint16_t>(last_seq_ + 1U);
      return;
    }
    st_.bit_errors += bits;
  }
  if (have_last_) {
    const auto gap = static_cast<std::uint16_t>(seq - last_seq_);
    if (gap > 1U && gap < 0x8000U) st_.lost += gap - 1U;
  }
  have_last_ = true;
  last_seq_ = seq;
}

std::size_t format_csv(char* out, std::size_t cap, std::uint32_t time_s, std::uint32_t baud,
                       const IrCalStats& s, std::uint32_t framing_errors) noexcept {
  const int n = std::snprintf(out, cap, "%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu", static_cast<unsigned long>(time_s),
                              static_cast<unsigned long>(baud), static_cast<unsigned long>(s.frames_ok),
                              static_cast<unsigned long>(s.frames_bad), static_cast<unsigned long>(s.bit_errors),
                              static_cast<unsigned long>(framing_errors), static_cast<unsigned long>(s.junk_bytes),
                              static_cast<unsigned long>(s.lost));
  return n < 0 ? 0U : static_cast<std::size_t>(n);
}

std::uint32_t ber_ppm(const IrCalStats& s) noexcept {
  const std::uint64_t bits = static_cast<std::uint64_t>(s.frames_ok + s.frames_bad) * kTestPayload * 8U;
  if (bits == 0U) return 0U;
  return static_cast<std::uint32_t>(static_cast<std::uint64_t>(s.bit_errors) * 1000000U / bits);
}

}  // namespace knd::bringup
