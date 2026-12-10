#pragma once
// 940 nm optical frame codec (protocols.md §3.1, frozen):
//   SYNC0 0xD0 | SYNC1 0xC5 | TYPE u8 | SEQ u16 | TOTAL u16 | LEN u8 | PAYLOAD 0..64 | CRC32-LE
// CRC-32 (0xEDB88320) over [TYPE][SEQ][TOTAL][LEN][PAYLOAD].
// What goes inside the payload is NOT frozen yet: see ir_layout.hpp.

#include <cstddef>
#include <cstdint>

#include "knd/protocols.hpp"

namespace knd::dock {

inline constexpr std::size_t kIrHeaderBytes = sizeof(knd::proto::IrHeader);  // 8
inline constexpr std::size_t kIrMaxPayload = knd::proto::kIrChunkBytes;       // 64
inline constexpr std::size_t kIrMaxFrame = kIrHeaderBytes + kIrMaxPayload + 4U;

struct IrFrame {
  std::uint8_t type;  // raw TYPE byte; the layout decides what it means
  std::uint16_t seq;
  std::uint16_t total;
  std::uint8_t len;
  std::uint8_t payload[kIrMaxPayload];
};

// Returns the frame length, or 0 if `len` > 64 or `out_cap` is too small.
std::size_t encode_ir_frame(std::uint8_t type, std::uint16_t seq, std::uint16_t total,
                            const std::uint8_t* payload, std::size_t len, std::uint8_t* out,
                            std::size_t out_cap) noexcept;

// Byte-at-a-time receiver for the always-on UART0 RX. Resynchronises on bad
// sync, impossible length or CRC error.
class IrParser {
 public:
  bool feed(std::uint8_t byte, IrFrame& frame) noexcept;
  void reset() noexcept { n_ = 0; }
  std::uint32_t crc_errors() const noexcept { return crc_errors_; }

 private:
  std::uint8_t buf_[kIrMaxFrame] = {};
  std::size_t n_ = 0;
  std::uint32_t crc_errors_ = 0;
};

// "NNN-NNN": first 20 bits of a SHA-256 (big-endian), mod 1,000,000. Same
// function as the Key's knd::vault::backup_fingerprint (protocols.md §3.2).
void fingerprint(const std::uint8_t sha256[32], char out[8]) noexcept;

// Little-endian helpers.
inline void put16(std::uint8_t* p, std::uint16_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v);
  p[1] = static_cast<std::uint8_t>(v >> 8);
}
inline void put32(std::uint8_t* p, std::uint32_t v) noexcept {
  put16(p, static_cast<std::uint16_t>(v));
  put16(p + 2, static_cast<std::uint16_t>(v >> 16));
}
inline void put64(std::uint8_t* p, std::uint64_t v) noexcept {
  put32(p, static_cast<std::uint32_t>(v));
  put32(p + 4, static_cast<std::uint32_t>(v >> 32));
}
inline std::uint16_t get16(const std::uint8_t* p) noexcept {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
inline std::uint32_t get32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(get16(p)) | (static_cast<std::uint32_t>(get16(p + 2)) << 16);
}

}  // namespace knd::dock
