#include "knd/vault/ir_link.hpp"

#include <cstring>

namespace knd::vault {

using knd::proto::IrFrameType;

namespace {
inline void put16(std::uint8_t* p, std::uint16_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v);
  p[1] = static_cast<std::uint8_t>(v >> 8);
}
inline void put32(std::uint8_t* p, std::uint32_t v) noexcept {
  put16(p, static_cast<std::uint16_t>(v));
  put16(p + 2, static_cast<std::uint16_t>(v >> 16));
}
inline std::uint16_t get16(const std::uint8_t* p) noexcept {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
inline std::uint32_t get32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(get16(p)) | (static_cast<std::uint32_t>(get16(p + 2)) << 16);
}
}  // namespace

std::size_t encode_ir_frame(IrFrameType type, std::uint16_t seq, std::uint16_t total,
                            const std::uint8_t* payload, std::size_t len, std::uint8_t* out,
                            std::size_t out_cap) noexcept {
  if (len > knd::proto::kIrChunkBytes || out_cap < kIrHeaderBytes + len + 4U) return 0;
  out[0] = knd::proto::kIrSync0;
  out[1] = knd::proto::kIrSync1;
  out[2] = static_cast<std::uint8_t>(type);
  put16(out + 3, seq);
  put16(out + 5, total);
  out[7] = static_cast<std::uint8_t>(len);
  if (len > 0) std::memcpy(out + 8, payload, len);
  // CRC over [TYPE][SEQ][TOTAL][LEN][PAYLOAD]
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
  if (n_ == kIrHeaderBytes && buf_[7] > knd::proto::kIrChunkBytes) {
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
  frame.type = static_cast<IrFrameType>(buf_[2]);
  frame.seq = get16(buf_ + 3);
  frame.total = get16(buf_ + 5);
  frame.len = static_cast<std::uint8_t>(len);
  std::memcpy(frame.payload, buf_ + 8, len);
  crypto::wipe(buf_, sizeof(buf_));
  return true;
}

void backup_fingerprint(const std::uint8_t sha[32], char out[8]) noexcept {
  const std::uint32_t top20 = (static_cast<std::uint32_t>(sha[0]) << 12) |
                              (static_cast<std::uint32_t>(sha[1]) << 4) | (sha[2] >> 4);
  std::uint32_t v = top20 % 1000000U;
  for (int i = 6; i >= 0; --i) {
    if (i == 3) { out[i] = '-'; continue; }
    out[i] = static_cast<char>('0' + v % 10U);
    v /= 10U;
  }
  out[7] = '\0';
}

BackupExporter::BackupExporter(ReadFn read, void* ctx, std::uint32_t total_bytes,
                               std::uint32_t vault_gen) noexcept
    : read_(read), ctx_(ctx), total_(total_bytes), gen_(vault_gen),
      chunks_(static_cast<std::uint16_t>((total_bytes + knd::proto::kIrChunkBytes - 1U) /
                                         knd::proto::kIrChunkBytes)) {
  crypto::Sha256 h;
  h.init();
  std::uint8_t buf[64];
  for (std::uint32_t off = 0; off < total_; off += sizeof(buf)) {
    const std::size_t n = (total_ - off) < sizeof(buf) ? (total_ - off) : sizeof(buf);
    read_(ctx_, off, buf, n);
    h.update(buf, n);
  }
  h.final(sha_);
}

std::size_t BackupExporter::frame(std::uint32_t k, std::uint8_t* out, std::size_t out_cap) noexcept {
  if (k == 0) {
    std::uint8_t p[42];
    put32(p, total_);
    put16(p + 4, chunks_);
    std::memcpy(p + 6, sha_, 32);
    put32(p + 38, gen_);
    return encode_ir_frame(IrFrameType::kHelloBackup, kIrSeqHello, chunks_, p, sizeof(p), out, out_cap);
  }
  const std::uint32_t i = k - 1U;
  if (i >= chunks_) return 0;
  const std::uint32_t off = i * knd::proto::kIrChunkBytes;
  const std::size_t n = (total_ - off) < knd::proto::kIrChunkBytes ? (total_ - off) : knd::proto::kIrChunkBytes;
  std::uint8_t p[knd::proto::kIrChunkBytes];
  read_(ctx_, off, p, n);
  return encode_ir_frame(IrFrameType::kDataChunk, static_cast<std::uint16_t>(i), chunks_, p, n, out, out_cap);
}

std::size_t build_checkin_request(const std::uint8_t nonce[16], std::uint8_t* out,
                                  std::size_t out_cap) noexcept {
  return encode_ir_frame(IrFrameType::kCheckinReq, 0, 0, nonce, 16, out, out_cap);
}

CheckinResult verify_checkin_response(const std::uint8_t k_dock[32], const std::uint8_t nonce[16],
                                      const IrFrame& resp, std::uint64_t not_before_s) noexcept {
  if (resp.type != IrFrameType::kCheckinResp || resp.len != 40U) return {Status::kInvalidArgument, 0};
  std::uint8_t msg[24];
  std::memcpy(msg, nonce, 16);
  std::memcpy(msg + 16, resp.payload, 8);  // u64 little-endian, as sent
  std::uint8_t mac[32];
  crypto::hmac_sha256(k_dock, 32, msg, sizeof(msg), mac);
  const bool ok = crypto::ct_equal(mac, resp.payload + 8, 32);
  crypto::wipe(mac, sizeof(mac));
  if (!ok) return {Status::kAuthFailed, 0};
  std::uint64_t t = 0;
  for (int i = 7; i >= 0; --i) t = (t << 8) | resp.payload[i];
  if (t < not_before_s) return {Status::kAuthFailed, 0};
  return {Status::kOk, t};
}

}  // namespace knd::vault
