#include "knd/dock/ir_frame.hpp"

#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::dock {

std::size_t encode_ir_frame(std::uint8_t type, std::uint16_t seq, std::uint16_t total,
                            const std::uint8_t* payload, std::size_t len, std::uint8_t* out,
                            std::size_t out_cap) noexcept {
  if (len > kIrMaxPayload || out_cap < kIrHeaderBytes + len + 4U) return 0;
  out[0] = knd::proto::kIrSync0;
  out[1] = knd::proto::kIrSync1;
  out[2] = type;
  put16(out + 3, seq);
  put16(out + 5, total);
  out[7] = static_cast<std::uint8_t>(len);
  if (len > 0) std::memcpy(out + 8, payload, len);
  put32(out + 8 + len, knd::proto::crc32_ieee(out + 2, 6U + len));
  return kIrHeaderBytes + len + 4U;
}

bool IrParser::feed(std::uint8_t byte, IrFrame& frame) noexcept {
  if (n_ == 0 && byte != knd::proto::kIrSync0) return false;
  if (n_ == 1 && byte != knd::proto::kIrSync1) {
    n_ = (byte == knd::proto::kIrSync0) ? 1U : 0U;
    return false;
  }
  buf_[n_++] = byte;
  if (n_ == kIrHeaderBytes && buf_[7] > kIrMaxPayload) {
    n_ = 0;  // impossible length: resync
    return false;
  }
  if (n_ < kIrHeaderBytes || n_ < kIrHeaderBytes + buf_[7] + 4U) return false;
  const std::size_t len = buf_[7];
  n_ = 0;
  if (get32(buf_ + 8 + len) != knd::proto::crc32_ieee(buf_ + 2, 6U + len)) {
    ++crc_errors_;
    return false;
  }
  frame.type = buf_[2];
  frame.seq = get16(buf_ + 3);
  frame.total = get16(buf_ + 5);
  frame.len = static_cast<std::uint8_t>(len);
  std::memcpy(frame.payload, buf_ + 8, len);
  knd::crypto::wipe(buf_, sizeof(buf_));
  return true;
}

void fingerprint(const std::uint8_t sha[32], char out[8]) noexcept {
  const std::uint32_t top20 = (static_cast<std::uint32_t>(sha[0]) << 12) |
                              (static_cast<std::uint32_t>(sha[1]) << 4) |
                              static_cast<std::uint32_t>(sha[2] >> 4);
  std::uint32_t v = top20 % 1000000U;
  for (int i = 6; i >= 0; --i) {
    if (i == 3) {
      out[i] = '-';
      continue;
    }
    out[i] = static_cast<char>('0' + v % 10U);
    v /= 10U;
  }
  out[7] = '\0';
}

}  // namespace knd::dock
