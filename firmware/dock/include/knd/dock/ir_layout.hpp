#pragma once
// IR message layout: what each frame's TYPE/SEQ/TOTAL/PAYLOAD carry.
//
// PLACEHOLDER. protocols.md §3.2 names the fields but not their widths or
// order, and Roshan deferred the layout to the Dock firmware / Rev A bring-up
// (docs/agent_handoff.md, #8 item 7). Everything above the frame codec goes
// through IIrLayout, so the final layout is a new class, not a rewrite of the
// receiver, sender or check-in logic.
//
// DraftLayoutV0 matches what the Key firmware assumes today
// (firmware/vault/include/knd/vault/ir_link.hpp); the interop tests run the
// Key's real encoder/verifier against it:
//   HELLO_BACKUP   0x01 seq=0xFFFF total=N  u32 total_bytes, u16 total_chunks, sha256[32], u32 vault_gen (42 B)
//   DATA_CHUNK     0x02 seq=i      total=N  <= 64 B ciphertext
//   HELLO_RESTORE  0x03 seq=0xFFFF total=N  u32 total_bytes, u16 total_chunks, sha256[32]               (38 B)
//   ACK / NACK     0x04/0x05 seq=acked total=0, empty (HELLO acked as 0xFFFF)
//   CHECKIN_REQ    0x10 seq=0 total=0  key_nonce[16]
//   CHECKIN_RESP   0x11 seq=0 total=0  u64 unix_time_s, mac[32]                                           (40 B)
//   PAIR_OFFER     0x20 seq=0 total=0  key_id[8], k_dock[32] (40 B)   (protocols.md §3.1a, V0)
//   RESTORE_WORDS  0x21 seq=0xFFFE total=0  u16 word_index[12] (24 B) <- DRAFT (protocols.md §3.2), acked as 0xFFFE
//                  The first 12 of the 24 words, typed on the Dock; the Key asks for the other 12 (security D4).
//
// key_id is a stable 8 B id the Key picks once (TRNG at provisioning); the
// Dock uses it to tell its (up to 2) paired Keys apart. K_DOCK is sent in the
// clear inside the cradle (Roshan, 2026-12-10). CHECKIN_REQ carries no key
// id, so the Dock answers once per paired Key and the Key keeps the answer
// whose MAC verifies.

#include <cstddef>
#include <cstdint>

#include "knd/dock/ir_frame.hpp"

namespace knd::dock {

inline constexpr std::uint16_t kSeqHello = 0xFFFFU;
inline constexpr std::size_t kKeyIdBytes = 8U;

enum class MsgKind : std::uint8_t {
  kUnknown,
  kHelloBackup,
  kDataChunk,
  kAck,
  kNack,
  kCheckinReq,
  kPairOffer,
  kOwnTx,  // a frame type only the Dock sends (optical echo of our own TX)
};

struct HelloInfo {
  std::uint32_t total_bytes;
  std::uint16_t total_chunks;
  std::uint8_t sha256[32];
  std::uint32_t vault_gen;  // HELLO_BACKUP only
};

struct RxMsg {
  MsgKind kind = MsgKind::kUnknown;
  HelloInfo hello{};         // kHelloBackup
  std::uint16_t seq = 0;     // kDataChunk, kAck, kNack
  std::uint16_t total = 0;   // kDataChunk
  const std::uint8_t* data = nullptr;  // kDataChunk (points into the frame)
  std::size_t len = 0;                 // kDataChunk
  std::uint8_t nonce[16] = {};         // kCheckinReq
  std::uint8_t key_id[kKeyIdBytes] = {};  // kPairOffer
  std::uint8_t k_dock[32] = {};           // kPairOffer
};

class IIrLayout {
 public:
  virtual ~IIrLayout() = default;
  // Returns false for a frame whose payload doesn't fit its type.
  virtual bool decode(const IrFrame& f, RxMsg& out) const noexcept = 0;
  virtual std::size_t encode_hello_restore(const HelloInfo& h, std::uint8_t* out,
                                           std::size_t cap) const noexcept = 0;
  virtual std::size_t encode_chunk(std::uint16_t seq, std::uint16_t total, const std::uint8_t* data,
                                   std::size_t len, std::uint8_t* out, std::size_t cap) const noexcept = 0;
  virtual std::size_t encode_checkin_resp(std::uint64_t unix_s, const std::uint8_t mac[32],
                                          std::uint8_t* out, std::size_t cap) const noexcept = 0;
  // IR_RESTORE_WORDS (draft): the first 12 words typed on the Dock, after the image.
  virtual std::size_t encode_restore_words(const std::uint16_t first[knd::proto::kIrRestoreHalfWords],
                                           std::uint8_t* out, std::size_t cap) const noexcept = 0;
};

class DraftLayoutV0 final : public IIrLayout {
 public:
  static constexpr std::uint8_t kTypePairOffer = static_cast<std::uint8_t>(knd::proto::IrFrameType::kPairOffer);
  bool decode(const IrFrame& f, RxMsg& out) const noexcept override;
  std::size_t encode_hello_restore(const HelloInfo& h, std::uint8_t* out,
                                   std::size_t cap) const noexcept override;
  std::size_t encode_chunk(std::uint16_t seq, std::uint16_t total, const std::uint8_t* data,
                           std::size_t len, std::uint8_t* out, std::size_t cap) const noexcept override;
  std::size_t encode_checkin_resp(std::uint64_t unix_s, const std::uint8_t mac[32], std::uint8_t* out,
                                  std::size_t cap) const noexcept override;
  std::size_t encode_restore_words(const std::uint16_t first[knd::proto::kIrRestoreHalfWords],
                                   std::uint8_t* out, std::size_t cap) const noexcept override;
};

}  // namespace knd::dock
