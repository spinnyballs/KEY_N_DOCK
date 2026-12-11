#include "rtt.hpp"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Layout of the RTT control block (SEGGER_RTT.h). The host finds it by
// scanning RAM for the "SEGGER RTT" id, so the id is written last.
namespace {
struct Up {
  const char* name;
  char* buf;
  unsigned size;
  volatile unsigned wr;
  volatile unsigned rd;
  unsigned flags;
};
struct Down {
  const char* name;
  char* buf;
  unsigned size;
  volatile unsigned wr;
  volatile unsigned rd;
  unsigned flags;
};
struct ControlBlock {
  char id[16];
  int max_up;
  int max_down;
  Up up[1];
  Down down[1];
};

char g_up_buf[1024];
char g_down_buf[64];
}  // namespace

extern "C" {
// Name kept as in SEGGER's library so tools that look up the symbol find it.
__attribute__((used)) volatile ControlBlock _SEGGER_RTT;
}

namespace knd::rtt {

void init() noexcept {
  auto& cb = const_cast<ControlBlock&>(_SEGGER_RTT);
  cb.max_up = 1;
  cb.max_down = 1;
  cb.up[0] = Up{"Terminal", g_up_buf, sizeof(g_up_buf), 0U, 0U, 0U};  // flags 0: skip when full
  cb.down[0] = Down{"Terminal", g_down_buf, sizeof(g_down_buf), 0U, 0U, 0U};
  static const char kId[] = "SEGGER RTT";
  std::memset(cb.id, 0, sizeof(cb.id));
  __atomic_signal_fence(__ATOMIC_SEQ_CST);
  for (std::size_t i = 0; i + 1U < sizeof(kId); ++i) cb.id[i] = kId[i];
}

void write(const char* s, std::size_t len) noexcept {
  auto& u = const_cast<ControlBlock&>(_SEGGER_RTT).up[0];
  if (u.size == 0U) return;
  const unsigned rd = u.rd;
  unsigned wr = u.wr;
  const unsigned free_bytes = rd > wr ? rd - wr - 1U : u.size - wr + rd - 1U;
  if (len > free_bytes) return;  // skip mode: drop the whole message
  for (std::size_t i = 0; i < len; ++i) {
    u.buf[wr] = s[i];
    wr = wr + 1U == u.size ? 0U : wr + 1U;
  }
  __atomic_signal_fence(__ATOMIC_SEQ_CST);
  u.wr = wr;
}

void print(const char* s) noexcept { write(s, std::strlen(s)); }

void printf(const char* fmt, ...) noexcept {
  char line[128];
  va_list ap;
  va_start(ap, fmt);
  const int n = std::vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  if (n > 0) write(line, static_cast<std::size_t>(n) < sizeof(line) ? static_cast<std::size_t>(n) : sizeof(line) - 1U);
}

int read_byte() noexcept {
  auto& d = const_cast<ControlBlock&>(_SEGGER_RTT).down[0];
  const unsigned wr = d.wr;
  unsigned rd = d.rd;
  if (rd == wr || d.size == 0U) return -1;
  const auto b = static_cast<unsigned char>(d.buf[rd]);
  rd = rd + 1U == d.size ? 0U : rd + 1U;
  d.rd = rd;
  return b;
}

}  // namespace knd::rtt
