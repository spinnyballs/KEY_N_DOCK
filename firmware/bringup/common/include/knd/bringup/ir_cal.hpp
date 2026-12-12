#pragma once
// IR link calibration (docs/ir_calibration_plan.md §4), shared by key_bringup
// (STM32) and dock_bringup (RP2040). Hardware-free and host-tested.
//
// Test frames use the real IR frame format (sync D0 C5, header, CRC-32) with
// a frame type that the product never sends (kTestType = 0x7F), so the real
// parsers ignore them. The 64 B payload is PRBS-9 continued across frames:
// frame `seq` carries bits [seq*512, seq*512+512) of the sequence, so the
// receiver can rebuild the expected payload from the header alone and count
// individual bit errors even in frames whose CRC fails.

#include <cstddef>
#include <cstdint>

namespace knd::bringup {

inline constexpr std::uint8_t kTestType = 0x7FU;
inline constexpr std::size_t kTestPayload = 64U;
inline constexpr std::size_t kTestFrameBytes = 2U + 6U + kTestPayload + 4U;  // 76 B

// PRBS-9 (x^9 + x^5 + 1), seed 0x1FF. Bytes are taken LSB first.
class Prbs9 {
 public:
  explicit Prbs9(std::uint16_t state = 0x1FFU) noexcept : s_(state) {}
  std::uint8_t next_byte() noexcept;
  void skip_bytes(std::uint32_t n) noexcept;  // 511-bit period, so n is reduced mod 511 bits
 private:
  bool next_bit() noexcept;
  std::uint16_t s_;
};

// Expected payload of test frame `seq`.
void test_payload(std::uint16_t seq, std::uint8_t out[kTestPayload]) noexcept;
// Whole frame on the wire. Returns kTestFrameBytes.
std::size_t make_test_frame(std::uint16_t seq, std::uint8_t out[kTestFrameBytes]) noexcept;

struct IrCalStats {
  std::uint32_t bytes = 0;          // every byte received
  std::uint32_t frames_ok = 0;      // CRC good and payload matches
  std::uint32_t frames_bad = 0;     // test header seen, CRC or payload wrong
  std::uint32_t bit_errors = 0;     // differing payload bits in frames_bad
  std::uint32_t lost = 0;           // gaps in seq between received frames
  std::uint32_t junk_bytes = 0;     // bytes outside any frame (idle false triggers, echo)
  std::uint32_t other_frames = 0;   // non-test frames (real protocol traffic)
};

// Receiver side: feed every UART byte. Framing/overrun errors come from the
// UART hardware and are counted by the caller.
class IrCalRx {
 public:
  void feed(std::uint8_t b) noexcept;
  const IrCalStats& stats() const noexcept { return st_; }
  void reset() noexcept { *this = IrCalRx{}; }
  // A frame whose payload differs in more than this many bits is counted as
  // a corrupt header (wrong seq), not as bit errors.
  static constexpr std::uint32_t kMaxBitErrorsPerFrame = 64U;

 private:
  void finish_frame() noexcept;
  IrCalStats st_{};
  std::uint8_t buf_[kTestFrameBytes] = {};
  std::size_t n_ = 0;
  bool have_last_ = false;
  std::uint16_t last_seq_ = 0;
};

// CSV for the Dock's USB log (one line per second):
// time_s,baud,frames_ok,frames_bad,bit_errors,framing_errors,junk_bytes,lost
// The header line is kCsvHeader.
inline constexpr const char* kCsvHeader =
    "time_s,baud,frames_ok,frames_bad,bit_errors,framing_errors,junk_bytes,lost";
std::size_t format_csv(char* out, std::size_t cap, std::uint32_t time_s, std::uint32_t baud,
                       const IrCalStats& s, std::uint32_t framing_errors) noexcept;

// Bit error rate as parts per million of payload bits received (ok + bad).
std::uint32_t ber_ppm(const IrCalStats& s) noexcept;

}  // namespace knd::bringup
