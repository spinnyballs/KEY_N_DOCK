#pragma once
// IR link timing that the Rev A bench (#7, ir_calibration_plan.md) is expected
// to change. Every timeout, retry count and repeat interval of the 940 nm link
// lives here instead of in each class, so it can be changed WITHOUT a rebuild:
//   Dock: USB CDC lines "IR?" (list) and "IR <name> <value>" (set, RAM only)
//   Key : RTT console lines with the same syntax (bring-up builds, KND_RTT)
// Values set at runtime are lost at reset. Once the bench has settled on a
// value, change its default below and rebuild both images: the Key and the
// Dock must agree (see check()).
//
// The defaults are the values the host tests and interop tests run with.
// The IR message layout (field widths/order) is not a timing parameter; it is
// swapped as a whole through knd::dock::IIrLayout.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace knd::ir {

struct IrTuning {
  // ---- Dock: Restore sender (protocols.md §3.2 flow 2)
  std::uint32_t restore_retry_ms = 150U;           // resend HELLO_RESTORE / a chunk after this
  std::uint32_t restore_hello_timeout_ms = 60000U; // give up if the Key never ACKs HELLO
  std::uint32_t restore_max_chunk_retries = 40U;   // give up on one chunk after this many resends
  // ---- Dock: backup receiver
  std::uint32_t dock_key_gone_ms = 5000U;          // no frames this long = Key lifted
  // ---- Key: Restore receiver
  std::uint32_t key_restore_hello_wait_ms = 90000U;  // wait for the Dock's HELLO_RESTORE
  std::uint32_t key_restore_idle_ms = 10000U;        // no frame this long mid-restore = abort
  std::uint32_t key_restore_key_wait_ms = 2000U;     // wait for IR_RESTORE_KEY, then ask for words
  // ---- Key: backup export, check-in, pairing
  std::uint32_t key_backup_frame_gap_ms = 0U;        // idle time between backup frames (0 = back to back)
  std::uint32_t key_checkin_window_ms = 1000U;       // collect CHECKIN_RESPs this long
  std::uint32_t key_pair_repeat_ms = 1000U;          // resend PAIR_OFFER + CHECKIN_REQ
  std::uint32_t key_pair_timeout_ms = 120000U;       // user must confirm on the Dock within this
};

struct Param {
  const char* name;
  std::uint32_t IrTuning::*field;
  std::uint32_t min;
  std::uint32_t max;
};

inline constexpr Param kParams[] = {
    {"restore_retry_ms", &IrTuning::restore_retry_ms, 20U, 5000U},
    {"restore_hello_timeout_ms", &IrTuning::restore_hello_timeout_ms, 1000U, 600000U},
    {"restore_max_chunk_retries", &IrTuning::restore_max_chunk_retries, 1U, 1000U},
    {"dock_key_gone_ms", &IrTuning::dock_key_gone_ms, 500U, 60000U},
    {"key_restore_hello_wait_ms", &IrTuning::key_restore_hello_wait_ms, 1000U, 600000U},
    {"key_restore_idle_ms", &IrTuning::key_restore_idle_ms, 500U, 600000U},
    {"key_restore_key_wait_ms", &IrTuning::key_restore_key_wait_ms, 100U, 60000U},
    {"key_backup_frame_gap_ms", &IrTuning::key_backup_frame_gap_ms, 0U, 1000U},
    {"key_checkin_window_ms", &IrTuning::key_checkin_window_ms, 100U, 10000U},
    {"key_pair_repeat_ms", &IrTuning::key_pair_repeat_ms, 100U, 10000U},
    {"key_pair_timeout_ms", &IrTuning::key_pair_timeout_ms, 5000U, 600000U},
};
inline constexpr std::size_t kParamCount = sizeof(kParams) / sizeof(kParams[0]);

// The live values (one per image). Firmware reads these at use time.
inline IrTuning& tuning() noexcept {
  static IrTuning t;
  return t;
}
inline void reset() noexcept { tuning() = IrTuning{}; }

enum class SetResult : std::uint8_t { kOk, kUnknownName, kBadNumber, kOutOfRange };

inline SetResult set(const char* name, std::uint32_t value) noexcept {
  for (const Param& p : kParams) {
    if (std::strcmp(p.name, name) != 0) continue;
    if (value < p.min || value > p.max) return SetResult::kOutOfRange;
    tuning().*(p.field) = value;
    return SetResult::kOk;
  }
  return SetResult::kUnknownName;
}

// Parses "<name> <value>" (the text after "IR "). Trailing '\r' is ignored.
inline SetResult set_from_text(const char* text) noexcept {
  char name[40] = {};
  std::size_t i = 0;
  while (text[i] == ' ') ++i;
  std::size_t n = 0;
  while (text[i] != '\0' && text[i] != ' ' && n + 1U < sizeof(name)) name[n++] = text[i++];
  if (text[i] != ' ') return n == 0U ? SetResult::kUnknownName : SetResult::kBadNumber;
  while (text[i] == ' ') ++i;
  if (text[i] < '0' || text[i] > '9') return SetResult::kBadNumber;
  std::uint64_t v = 0;
  while (text[i] >= '0' && text[i] <= '9') {
    v = v * 10U + static_cast<std::uint64_t>(text[i] - '0');
    if (v > 0xFFFFFFFFULL) return SetResult::kOutOfRange;
    ++i;
  }
  while (text[i] == ' ' || text[i] == '\r' || text[i] == '\n') ++i;
  if (text[i] != '\0') return SetResult::kBadNumber;
  return set(name, static_cast<std::uint32_t>(v));
}

inline const char* result_text(SetResult r) noexcept {
  switch (r) {
    case SetResult::kOk: return "OK";
    case SetResult::kUnknownName: return "ERR NAME (send IR? for the list)";
    case SetResult::kBadNumber: return "ERR SYNTAX (use IR <name> <value>)";
    case SetResult::kOutOfRange: return "ERR RANGE";
  }
  return "ERR";
}

// Cross-checks between the Key's and the Dock's timing. Returns nullptr when
// consistent, else a short message for the console. Both images carry the
// same struct, so with matching values this catches a bad bench choice.
inline const char* check(const IrTuning& t) noexcept {
  const std::uint64_t dock_chunk_give_up =
      static_cast<std::uint64_t>(t.restore_retry_ms) * (t.restore_max_chunk_retries + 1U);
  if (t.key_restore_idle_ms <= t.restore_retry_ms * 2U) {
    return "WARN key_restore_idle_ms must be well above restore_retry_ms";
  }
  if (t.key_restore_idle_ms < dock_chunk_give_up) {
    return "WARN key_restore_idle_ms < Dock chunk give-up time: Key aborts before the Dock stops retrying";
  }
  if (t.key_restore_hello_wait_ms < t.restore_hello_timeout_ms) {
    return "WARN key_restore_hello_wait_ms < restore_hello_timeout_ms";
  }
  if (t.key_pair_repeat_ms >= t.key_pair_timeout_ms) return "WARN key_pair_repeat_ms >= key_pair_timeout_ms";
  return nullptr;
}

}  // namespace knd::ir
