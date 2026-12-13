#include "knd/dock/ir_layout.hpp"

#include <cstring>

namespace knd::dock {

using knd::proto::IrFrameType;

namespace {
constexpr std::uint8_t t(IrFrameType x) { return static_cast<std::uint8_t>(x); }
}  // namespace

bool DraftLayoutV0::decode(const IrFrame& f, RxMsg& out) const noexcept {
  out = RxMsg{};
  switch (f.type) {
    case t(IrFrameType::kHelloBackup):
      if (f.len != 42U || f.seq != kSeqHello) return false;
      out.kind = MsgKind::kHelloBackup;
      out.hello.total_bytes = get32(f.payload);
      out.hello.total_chunks = get16(f.payload + 4);
      std::memcpy(out.hello.sha256, f.payload + 6, 32);
      out.hello.vault_gen = get32(f.payload + 38);
      return out.hello.total_chunks == f.total;
    case t(IrFrameType::kDataChunk):
      if (f.len == 0U || f.seq >= f.total) return false;
      out.kind = MsgKind::kDataChunk;
      out.seq = f.seq;
      out.total = f.total;
      out.data = f.payload;
      out.len = f.len;
      return true;
    case t(IrFrameType::kAck):
    case t(IrFrameType::kNack):
      if (f.len != 0U) return false;
      out.kind = f.type == t(IrFrameType::kAck) ? MsgKind::kAck : MsgKind::kNack;
      out.seq = f.seq;
      return true;
    case t(IrFrameType::kCheckinReq):
      if (f.len != 16U) return false;
      out.kind = MsgKind::kCheckinReq;
      std::memcpy(out.nonce, f.payload, 16);
      return true;
    case kTypePairOffer:
      if (f.len != kKeyIdBytes + 32U) return false;
      out.kind = MsgKind::kPairOffer;
      std::memcpy(out.key_id, f.payload, kKeyIdBytes);
      std::memcpy(out.k_dock, f.payload + kKeyIdBytes, 32);
      return true;
    case t(IrFrameType::kHelloRestore):
    case t(IrFrameType::kCheckinResp):
    case t(IrFrameType::kRestoreWords):  // never decoded: our own echo carries the Dock's 12 words
      out.kind = MsgKind::kOwnTx;
      return true;
    default:
      return false;
  }
}

std::size_t DraftLayoutV0::encode_hello_restore(const HelloInfo& h, std::uint8_t* out,
                                                std::size_t cap) const noexcept {
  std::uint8_t p[38];
  put32(p, h.total_bytes);
  put16(p + 4, h.total_chunks);
  std::memcpy(p + 6, h.sha256, 32);
  return encode_ir_frame(t(IrFrameType::kHelloRestore), kSeqHello, h.total_chunks, p, sizeof(p), out,
                         cap);
}

std::size_t DraftLayoutV0::encode_chunk(std::uint16_t seq, std::uint16_t total, const std::uint8_t* data,
                                        std::size_t len, std::uint8_t* out, std::size_t cap) const noexcept {
  return encode_ir_frame(t(IrFrameType::kDataChunk), seq, total, data, len, out, cap);
}

std::size_t DraftLayoutV0::encode_checkin_resp(std::uint64_t unix_s, const std::uint8_t mac[32],
                                               std::uint8_t* out, std::size_t cap) const noexcept {
  std::uint8_t p[40];
  put64(p, unix_s);
  std::memcpy(p + 8, mac, 32);
  return encode_ir_frame(t(IrFrameType::kCheckinResp), 0, 0, p, sizeof(p), out, cap);
}

std::size_t DraftLayoutV0::encode_restore_words(const std::uint16_t first[knd::proto::kIrRestoreHalfWords],
                                                std::uint8_t* out, std::size_t cap) const noexcept {
  std::uint8_t p[knd::proto::kIrRestoreWordsBytes];
  for (std::size_t i = 0; i < knd::proto::kIrRestoreHalfWords; ++i) {
    p[2U * i] = static_cast<std::uint8_t>(first[i] & 0xFFU);
    p[2U * i + 1U] = static_cast<std::uint8_t>(first[i] >> 8);
  }
  const std::size_t n = encode_ir_frame(t(IrFrameType::kRestoreWords), knd::proto::kIrSeqRestoreWords, 0, p,
                                        sizeof(p), out, cap);
  std::memset(p, 0, sizeof(p));
  return n;
}

}  // namespace knd::dock
