#include "knd/bringup/shell.hpp"

#include <cstdio>
#include <cstring>

namespace knd::bringup {

bool Args::is(std::size_t i, const char* word) const noexcept {
  return i < n && std::strcmp(v[i], word) == 0;
}

bool Args::u32(std::size_t i, std::uint32_t& out) const noexcept {
  return i < n && Shell::parse_u32(v[i], out);
}

bool Shell::parse_u32(const char* s, std::uint32_t& out) noexcept {
  if (s == nullptr || *s == '\0') return false;
  std::uint64_t v = 0;
  unsigned base = 10U;
  if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
    base = 16U;
    s += 2;
    if (*s == '\0') return false;
  }
  for (; *s != '\0'; ++s) {
    unsigned d;
    if (*s >= '0' && *s <= '9') d = static_cast<unsigned>(*s - '0');
    else if (base == 16U && *s >= 'a' && *s <= 'f') d = static_cast<unsigned>(*s - 'a' + 10);
    else if (base == 16U && *s >= 'A' && *s <= 'F') d = static_cast<unsigned>(*s - 'A' + 10);
    else return false;
    v = v * base + d;
    if (v > 0xFFFFFFFFULL) return false;
  }
  out = static_cast<std::uint32_t>(v);
  return true;
}

std::size_t Shell::tokenize(char* line, Args& out) noexcept {
  out.n = 0;
  char* p = line;
  while (*p != '\0' && out.n < Args::kMax) {
    while (*p == ' ' || *p == '\t') *p++ = '\0';
    if (*p == '\0') break;
    out.v[out.n++] = p;
    while (*p != '\0' && *p != ' ' && *p != '\t') ++p;
  }
  return out.n;
}

void Shell::help() const noexcept {
  char line[128];
  for (std::size_t i = 0; i < count_; ++i) {
    std::snprintf(line, sizeof(line), "  %-8s %s", cmds_[i].name, cmds_[i].help);
    print_(line);
  }
}

void Shell::run_line(char* line) noexcept {
  Args a;
  if (tokenize(line, a) == 0U) return;
  if (a.is(0, "help") || a.is(0, "?")) {
    help();
    return;
  }
  for (std::size_t i = 0; i < count_; ++i) {
    if (std::strcmp(cmds_[i].name, a.v[0]) == 0) {
      cmds_[i].run(a);
      return;
    }
  }
  print_("ERR unknown command (type help)");
}

bool Shell::feed(char c) noexcept {
  if (c == '\r' || c == '\n') {
    if (n_ == 0U) return false;
    buf_[n_] = '\0';
    n_ = 0;
    run_line(buf_);
    return true;
  }
  if (c == '\b' || c == 0x7F) {
    if (n_ > 0U) --n_;
    return false;
  }
  if (n_ + 1U < sizeof(buf_)) buf_[n_++] = c;
  return false;
}

void SelfTest::result(const char* name, bool ok, const char* detail) noexcept {
  char line[128];
  std::snprintf(line, sizeof(line), "%s %-12s %s", ok ? "PASS" : "FAIL", name, detail);
  print_(line);
  ++run_;
  if (!ok) {
    ++failed_;
    const std::size_t used = std::strlen(names_);
    if (used + std::strlen(name) + 2U < sizeof(names_)) {
      if (used != 0U) std::strcat(names_, " ");
      std::strcat(names_, name);
    }
  }
}

void SelfTest::skip(const char* name, const char* why) noexcept {
  char line[128];
  std::snprintf(line, sizeof(line), "SKIP %-12s %s", name, why);
  print_(line);
}

bool SelfTest::summary() noexcept {
  char line[160];
  if (failed_ == 0U) {
    std::snprintf(line, sizeof(line), "SELFTEST PASS %u/%u", static_cast<unsigned>(run_),
                  static_cast<unsigned>(run_));
  } else {
    std::snprintf(line, sizeof(line), "SELFTEST FAIL %u of %u failed: %s", static_cast<unsigned>(failed_),
                  static_cast<unsigned>(run_), names_);
  }
  print_(line);
  return failed_ == 0U;
}

}  // namespace knd::bringup
