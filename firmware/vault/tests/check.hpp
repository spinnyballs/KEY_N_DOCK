#pragma once
// Tiny dependency-free test harness (no gtest download needed in CI/cloud).
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace check {
inline int& failures() { static int f = 0; return f; }
inline int& checks() { static int c = 0; return c; }
inline int finish(const char* name) {
  if (failures() != 0) {
    std::printf("[FAIL] %s: %d of %d checks failed\n", name, failures(), checks());
    return 1;
  }
  std::printf("[ OK ] %s: %d checks passed\n", name, checks());
  return 0;
}
}  // namespace check

#define CHECK(cond)                                                               \
  do {                                                                            \
    ++check::checks();                                                            \
    if (!(cond)) {                                                                \
      ++check::failures();                                                        \
      std::printf("  %s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);      \
    }                                                                             \
  } while (0)

#define CHECK_EQ(a, b)                                                            \
  do {                                                                            \
    ++check::checks();                                                            \
    const auto va_ = (a);                                                         \
    const auto vb_ = (b);                                                         \
    if (!(va_ == vb_)) {                                                          \
      ++check::failures();                                                        \
      std::printf("  %s:%d: CHECK_EQ failed: %s (%lld) != %s (%lld)\n", __FILE__, \
                  __LINE__, #a, static_cast<long long>(va_), #b,                  \
                  static_cast<long long>(vb_));                                   \
    }                                                                             \
  } while (0)

#define CHECK_MEM(a, b, n)                                                        \
  do {                                                                            \
    ++check::checks();                                                            \
    if (std::memcmp((a), (b), (n)) != 0) {                                        \
      ++check::failures();                                                        \
      std::printf("  %s:%d: CHECK_MEM failed: %s vs %s\n", __FILE__, __LINE__, #a, \
                  #b);                                                            \
    }                                                                             \
  } while (0)
