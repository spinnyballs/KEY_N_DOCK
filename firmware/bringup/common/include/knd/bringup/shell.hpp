#pragma once
// Line-based command shell for the bring-up images (RTT on the Key, USB CDC
// on the Dock). Hardware-free and host-tested: the targets only feed bytes
// and provide the command table.

#include <cstddef>
#include <cstdint>

namespace knd::bringup {

struct Args {
  static constexpr std::size_t kMax = 8U;
  const char* v[kMax] = {};
  std::size_t n = 0;  // v[0] is the command name
  bool has(std::size_t i) const noexcept { return i < n; }
  bool is(std::size_t i, const char* word) const noexcept;
  // Decimal or 0x hex. Returns false (and leaves `out` alone) if missing or bad.
  bool u32(std::size_t i, std::uint32_t& out) const noexcept;
};

struct Command {
  const char* name;
  const char* help;  // "args: what it does", one line
  void (*run)(const Args& a);
};

class Shell {
 public:
  Shell(const Command* cmds, std::size_t count, void (*print)(const char* line)) noexcept
      : cmds_(cmds), count_(count), print_(print) {}
  // Feed one received byte; runs a command on '\n' or '\r'. Returns true if a
  // command line was handled.
  bool feed(char c) noexcept;
  // Runs one line directly (tests, scripted self-test). Modifies `line`.
  void run_line(char* line) noexcept;
  void help() const noexcept;

  static std::size_t tokenize(char* line, Args& out) noexcept;
  static bool parse_u32(const char* s, std::uint32_t& out) noexcept;

 private:
  const Command* cmds_;
  std::size_t count_;
  void (*print_)(const char* line);
  char buf_[96] = {};
  std::size_t n_ = 0;
};

// Self-test result collector: each check prints "PASS name detail" or
// "FAIL name detail" and the summary line says "SELFTEST PASS n/n" or
// "SELFTEST FAIL k of n failed: name name ...".
class SelfTest {
 public:
  explicit SelfTest(void (*print)(const char* line)) noexcept : print_(print) {}
  void result(const char* name, bool ok, const char* detail = "") noexcept;
  void skip(const char* name, const char* why) noexcept;
  bool summary() noexcept;  // prints the summary, returns true when all passed
  std::size_t failed() const noexcept { return failed_; }

 private:
  void (*print_)(const char* line);
  std::size_t run_ = 0;
  std::size_t failed_ = 0;
  char names_[96] = {};
};

}  // namespace knd::bringup
