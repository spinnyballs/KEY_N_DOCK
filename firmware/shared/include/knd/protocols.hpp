#pragma once

#include <cstddef>
#include <cstdint>

namespace knd::proto {

// --- 1-Way Vault -> Comms UART Protocol (115200 8N1) ---
inline constexpr std::uint8_t kUartSync0        = 0xA5U;
inline constexpr std::uint8_t kUartSync1        = 0x5AU;
inline constexpr std::size_t kUartMaxPayload    = 240U;
inline constexpr std::uint32_t kWipeBondsMagic  = 0xDEADBEEFU;

enum class CommsCmd : std::uint8_t {
  kPing      = 0x01U,
  kModeBle   = 0x10U,
  kModeUsb   = 0x11U,
  kPair      = 0x12U,
  kTypeHid   = 0x20U,
  kWipeBonds = 0x30U,
};

#pragma pack(push, 1)
struct HidKeystroke {
  std::uint8_t modifier;
  std::uint8_t keycode;
};

struct PairPayload {
  std::uint8_t host_slot;
  char passkey[6]; // ASCII digits '0'..'9'
};
#pragma pack(pop)

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF)
inline constexpr std::uint16_t crc16_ccitt(const std::uint8_t* data, std::size_t len) noexcept {
  std::uint16_t crc = 0xFFFFU;
  for (std::size_t i = 0; i < len; ++i) {
    crc = static_cast<std::uint16_t>(crc ^ (static_cast<std::uint16_t>(data[i]) << 8U));
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x8000U) ? static_cast<std::uint16_t>((crc << 1U) ^ 0x1021U)
                            : static_cast<std::uint16_t>(crc << 1U);
    }
  }
  return crc;
}

// --- 940 nm Optical IR Protocol (9600 8N1, TXINV = 1) ---
inline constexpr std::uint8_t kIrSync0          = 0xD0U;
inline constexpr std::uint8_t kIrSync1          = 0xC5U;
inline constexpr std::size_t kIrChunkBytes      = 64U;

enum class IrFrameType : std::uint8_t {
  kHelloBackup  = 0x01U,
  kDataChunk    = 0x02U,
  kHelloRestore = 0x03U,
  kAck          = 0x04U,
  kNack         = 0x05U,
  kCheckinReq   = 0x10U,
  kCheckinResp  = 0x11U,
  kPairOffer    = 0x20U,  // key_id[8] + k_dock[32]; protocols.md §3.1a
  kRestoreWords = 0x21U,  // DRAFT: first 12 Backup words, u16 LE [12] (24 B), SEQ = kIrSeqRestoreWords;
                          // protocols.md §3.2. Security D4 (2026-12-13): the Dock never sees all 24 words.
};

// Message layout V0 (protocols.md §3.1a).
inline constexpr std::uint16_t kIrSeqHello      = 0xFFFFU;
inline constexpr std::uint16_t kIrSeqRestoreWords = 0xFFFEU;
inline constexpr std::size_t kIrKeyIdBytes      = 8U;
inline constexpr std::size_t kIrRestoreHalfWords = 12U;  // words typed on the Dock (security D4)
inline constexpr std::size_t kIrRestoreWordsBytes = kIrRestoreHalfWords * 2U;

#pragma pack(push, 1)
struct IrHeader {
  std::uint8_t sync0;
  std::uint8_t sync1;
  IrFrameType type;
  std::uint16_t seq;
  std::uint16_t total;
  std::uint8_t len;
};
#pragma pack(pop)

static_assert(sizeof(IrHeader) == 8U, "IrHeader must be 8 bytes");

// Standard Ethernet CRC-32 (reflected polynomial 0xEDB88320)
inline constexpr std::uint32_t crc32_ieee(const std::uint8_t* data, std::size_t len) noexcept {
  std::uint32_t crc = 0xFFFFFFFFU;
  for (std::size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit) {
      const std::uint32_t mask = static_cast<std::uint32_t>(-(static_cast<std::int32_t>(crc & 1U)));
      crc = (crc >> 1U) ^ (0xEDB88320U & mask);
    }
  }
  return ~crc;
}

} // namespace knd::proto
