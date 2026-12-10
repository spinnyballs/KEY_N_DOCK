#pragma once
// 940 nm optical protocol (protocols.md §3): frame codec, Backup Export
// stream, and Dead-Man check-in.
//
// ASSUMPTIONS (protocols.md names the fields but not their widths/positions;
// logged as an open question in docs/agent_handoff.md, must match the RP2040):
//   IR_HELLO_BACKUP  hdr.seq=0xFFFF hdr.total=chunks  payload: u32 total_bytes, u16 total_chunks,
//                                                               u8 sha256[32], u32 vault_gen   (42 B)
//   IR_HELLO_RESTORE hdr.seq=0xFFFF hdr.total=chunks  payload: u32 total_bytes, u16 total_chunks,
//                                                               u8 sha256[32]                 (38 B)
//   IR_DATA_CHUNK    hdr.seq=i      hdr.total=chunks  payload: <= 64 B ciphertext
//   IR_ACK / IR_NACK hdr.seq=acked  hdr.total=0       payload: empty (HELLO is acked as 0xFFFF)
//   IR_CHECKIN_REQ   hdr.seq=0      hdr.total=0       payload: u8 key_nonce[16]
//   IR_CHECKIN_RESP  hdr.seq=0      hdr.total=0       payload: u64 unix_time_s, u8 mac[32] (40 B)
//   mac = HMAC-SHA256(K_DOCK, key_nonce || u64le unix_time_s)

#include <cstddef>
#include <cstdint>

#include "knd/protocols.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/status.hpp"

namespace knd::vault {

inline constexpr std::size_t kIrHeaderBytes = sizeof(knd::proto::IrHeader);  // 8
inline constexpr std::size_t kIrMaxFrame = kIrHeaderBytes + knd::proto::kIrChunkBytes + 4U;
inline constexpr std::uint16_t kIrSeqHello = knd::proto::kIrSeqHello;

struct IrFrame {
  knd::proto::IrFrameType type;
  std::uint16_t seq;
  std::uint16_t total;
  std::uint8_t len;
  std::uint8_t payload[knd::proto::kIrChunkBytes];
};

std::size_t encode_ir_frame(knd::proto::IrFrameType type, std::uint16_t seq, std::uint16_t total,
                            const std::uint8_t* payload, std::size_t len, std::uint8_t* out,
                            std::size_t out_cap) noexcept;

// Byte-at-a-time receiver. Resynchronises on bad sync/length/CRC.
class IrParser {
 public:
  // Returns true when `frame` holds a complete, CRC-valid frame.
  bool feed(std::uint8_t byte, IrFrame& frame) noexcept;
  void reset() noexcept { n_ = 0; }
  std::uint32_t crc_errors() const noexcept { return crc_errors_; }

 private:
  std::uint8_t buf_[kIrMaxFrame] = {};
  std::size_t n_ = 0;
  std::uint32_t crc_errors_ = 0;
};

// "NNN-NNN": first 20 bits of the SHA-256 (big-endian), mod 1,000,000.
void backup_fingerprint(const std::uint8_t sha256[32], char out[8]) noexcept;  // writes 7 chars + NUL

// Streams vault.enc for Backup Export. `read` supplies bytes of the image at
// an offset (so the 63 KB image never needs to be in RAM).
class BackupExporter {
 public:
  using ReadFn = void (*)(void* ctx, std::uint32_t offset, std::uint8_t* out, std::size_t len);

  BackupExporter(ReadFn read, void* ctx, std::uint32_t total_bytes, std::uint32_t vault_gen) noexcept;

  const std::uint8_t* sha256() const noexcept { return sha_; }
  std::uint16_t total_chunks() const noexcept { return chunks_; }
  // Frame k of the loop: k == 0 is IR_HELLO_BACKUP, k == i+1 is chunk i.
  // The caller loops k = 0..total_chunks() forever until the Key is lifted.
  std::size_t frame(std::uint32_t k, std::uint8_t* out, std::size_t out_cap) noexcept;

 private:
  ReadFn read_;
  void* ctx_;
  std::uint32_t total_;
  std::uint32_t gen_;
  std::uint16_t chunks_;
  std::uint8_t sha_[32];
};

// Check-in (Key side).
struct CheckinResult {
  Status status;
  std::uint64_t unix_time_s;
};
// Builds IR_CHECKIN_REQ from a fresh 16 B TRNG nonce (kept by the caller).
std::size_t build_checkin_request(const std::uint8_t nonce[16], std::uint8_t* out,
                                  std::size_t out_cap) noexcept;
// Verifies IR_CHECKIN_RESP in constant time. Rejects a timestamp older than
// `not_before_s` (the last accepted check-in) so a replayed or rolled-back
// Dock clock cannot reset the dead-man timer.
CheckinResult verify_checkin_response(const std::uint8_t k_dock[32], const std::uint8_t nonce[16],
                                      const IrFrame& resp, std::uint64_t not_before_s) noexcept;

}  // namespace knd::vault
