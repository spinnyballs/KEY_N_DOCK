// Host tests of `atecc cuttest` (bring-up E4, the by-hand test CUT): a power cut
// at every command of a run, two cuts in a row, and a chip where a write that is
// cut also damages another slot. Built without KND_ATECC_LOCK, as the normal
// bring-up image is.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/bringup/atecc_setup.hpp"
#include "knd/vault/atecc_limit.hpp"
#include "knd/vault/crypto.hpp"
#include "sim_atecc608.hpp"

#if defined(KND_ATECC_LOCK)
#error "this test is for the image that can't lock a chip"
#endif

namespace {

using knd::bringup::AteccBench;
using knd::drv::Atecc608;
using knd::vault::AteccLimit;
using sim::SimAtecc608;
using sim::SimAteccBus;
using Cut = SimAteccBus::Cut;

std::vector<std::string> g_lines;
SimAteccBus* g_clock = nullptr;
void print(const char* line) {
  g_lines.emplace_back(line);
  CHECK(std::strlen(line) < 119U);  // 119 is what is left of a line that was too long
}
bool random_bytes(std::uint8_t*, std::size_t) { return false; }  // not needed: the test owner is no secret
std::uint32_t now_ms() { return static_cast<std::uint32_t>(g_clock->now_us / 1000U); }

bool has_line(const char* part) {
  for (const std::string& l : g_lines) {
    if (l.find(part) != std::string::npos) return true;
  }
  return false;
}
void dump_lines() {
  for (const std::string& l : g_lines) std::printf("    | %s\n", l.c_str());
}

// Counts the writes to each data slot on their way to the chip.
class CountingBus final : public knd::drv::II2c {
 public:
  explicit CountingBus(SimAteccBus& inner) : inner_(inner) {}
  unsigned writes[16] = {};
  [[nodiscard]] bool write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept override {
    if (n > 8U && d[0] == 0x03U && d[2] == 0x12U && (d[3] & 0x03U) == 0x02U) ++writes[(d[4] >> 3) & 0x0FU];
    return inner_.write(addr, d, n);
  }
  [[nodiscard]] bool read(std::uint8_t a, std::uint8_t* out, std::size_t n) noexcept override {
    return inner_.read(a, out, n);
  }
  [[nodiscard]] bool write_read(std::uint8_t a, const std::uint8_t* w, std::size_t wn, std::uint8_t* r,
                                std::size_t rn) noexcept override {
    return write(a, w, wn) && read(a, r, rn);
  }
  void delay_us(std::uint32_t us) noexcept override { inner_.delay_us(us); }

 private:
  SimAteccBus& inner_;
};

constexpr unsigned kRounds = 1U;  // all the writes there are

bool run(knd::drv::II2c& wire, SimAteccBus& bus, const char* before, unsigned rounds = kRounds) {
  Atecc608 se(wire);
  g_clock = &bus;
  g_lines.clear();
  return knd::bringup::atecc_cuttest(AteccBench{se, print, random_bytes, now_ms}, before, rounds);
}

SimAtecc608 provisioned(std::uint32_t seed) {
  SimAtecc608 chip(seed);
  std::uint8_t secret[32];
  for (unsigned i = 0; i < 32U; ++i) secret[i] = static_cast<std::uint8_t>(0xB0U + i);
  sim::sim_provision(chip, secret);
  return chip;
}
bool same_bytes(const SimAtecc608& a, const SimAtecc608& b) {
  return std::memcmp(a.nvm.config, b.nvm.config, sizeof(a.nvm.config)) == 0 &&
         std::memcmp(a.nvm.data, b.nvm.data, sizeof(a.nvm.data)) == 0;
}
std::uint32_t le32(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
         static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
// Factory key, 10 tries, and everything else as it was.
bool whole(const SimAtecc608& chip, const SimAtecc608& start) {
  const auto& d = chip.nvm.data;
  for (unsigned s = 0; s < 16U; ++s) {
    if (s != 3U && std::memcmp(d[s], start.nvm.data[s], sizeof(d[s])) != 0) return false;
  }
  return le32(d[3]) == le32(d[3] + 4) && le32(d[3]) == chip.nvm.counter[0] + 10U;
}
// The 8 digits a good run prints for slot 2, worked out from the secret.
std::string mark_of(const SimAtecc608& chip) {
  std::uint8_t in[32] = {}, msg[AteccLimit::kBindMessageBytes], out[32];
  std::memcpy(in, "KND-ATECC-CUTTEST-v1", 20U);
  AteccLimit::bind_message(in, msg);
  knd::crypto::hmac_sha256(chip.nvm.data[2], 32U, msg, sizeof(msg), out);
  char s[9];
  std::snprintf(s, sizeof(s), "%02x%02x%02x%02x", out[0], out[1], out[2], out[3]);
  return s;
}

void test_good_run() {
  const SimAtecc608 start = provisioned(1U);
  const std::string mark = mark_of(start);
  SimAtecc608 chip = start;
  SimAteccBus bus(chip);
  CountingBus wire(bus);
  CHECK(run(wire, bus, nullptr, 3U));
  dump_lines();
  CHECK(whole(chip, start));
  CHECK(has_line(("slot 2 answers " + mark).c_str()));
  CHECK(has_line(("Next time type: atecc cuttest " + mark).c_str()));
  CHECK(g_lines.back() == "OK 6 hand-overs and no cut. Chip left with the factory key and 10 tries.");
  // What the text says about the wear: slot 3 gets the most.
  std::printf("  writes: slot 3 %u, slot 4 %u, slot 5 %u; counts %lu, %lu ms\n", wire.writes[3], wire.writes[4],
              wire.writes[5], static_cast<unsigned long>(chip.nvm.counter[0] - start.nvm.counter[0]),
              static_cast<unsigned long>(now_ms()));
  CHECK_EQ(wire.writes[3], 3U * 3U + 1U);
  CHECK_EQ(wire.writes[4], 2U * 3U + 1U);
  CHECK_EQ(wire.writes[5], 2U * 3U + 1U);
  for (const unsigned s : {0U, 1U, 2U, 6U, 7U, 8U, 15U}) CHECK_EQ(wire.writes[s], 0U);
  // Never the secret, and of its answer only the 4 bytes.
  CHECK(!has_line("b0b1b2b3"));

  // The same number again: the tool compares it by itself.
  const std::uint32_t count = chip.nvm.counter[0];
  CHECK(run(wire, bus, mark.c_str()));
  CHECK_EQ(chip.nvm.counter[0] - count, 32U);
  CHECK(!has_line("Next time"));
  CHECK(run(wire, bus, ("0x" + mark).c_str()));
  std::string other = mark;
  other[7] = other[7] == '0' ? '1' : '0';
  const unsigned before = wire.writes[4];
  CHECK(!run(wire, bus, other.c_str()));
  CHECK(has_line("ERR slot 2 has CHANGED"));
  CHECK_EQ(wire.writes[4], before + 1U);  // the repair, and no round after that
}

void test_refusals() {
  const SimAtecc608 start = provisioned(2U);
  const auto untouched = [](const SimAtecc608& was, const char* before) {
    SimAtecc608 chip = was;
    SimAteccBus bus(chip);
    return !run(bus, bus, before) && same_bytes(chip, was) && has_line("ERR");
  };
  for (const char* bad : {"", "1", "0x", "1234567", "123456789", "1234567g", "0x0x1234"}) CHECK(untouched(start, bad));
  // Nothing locked yet; config locked only; a setting that is not as planned.
  CHECK(untouched(SimAtecc608(2U), nullptr));
  SimAtecc608 open = start;
  open.nvm.config[86] = 0x55U;
  CHECK(untouched(open, nullptr));
  SimAtecc608 other = start;
  other.nvm.config[104] = static_cast<std::uint8_t>(other.nvm.config[104] ^ 0x40U);
  CHECK(untouched(other, nullptr));

  // A chip that belongs to a vault.
  SimAtecc608 owned = start;
  {
    SimAteccBus bus(owned);
    Atecc608 se(bus);
    AteccLimit limit(se);
    std::uint8_t root[32];
    std::memset(root, 0x5C, sizeof(root));
    CHECK(limit.adopt(root) == knd::hal::SeStatus::kOk);
  }
  CHECK(untouched(owned, nullptr));
  CHECK(has_line("a vault owns this chip"));
  dump_lines();

  SimAtecc608 chip = start;
  SimAteccBus bus(chip);
  bus.dead = true;
  CHECK(!run(bus, bus, nullptr) && has_line("ERR"));
}

struct Mode {
  Cut cut;
  std::uint8_t torn_words;
};
constexpr Mode kModes[] = {{Cut::kBefore, 0U},    {Cut::kAfter, 0U},     {Cut::kTorn, 0x00U}, {Cut::kTorn, 0x01U},
                           {Cut::kTorn, 0x55U},   {Cut::kTorn, 0x0FU},   {Cut::kTorn, 0xF0U}, {Cut::kTorn, 0xFFU}};

void set_cut(SimAtecc608& chip, SimAteccBus& bus, const Mode& m, long at) {
  chip.torn_word_mask = m.torn_words;
  chip.opt.power_cut_extra_counts = m.cut == Cut::kTorn ? 3U : 0U;
  bus.cut_at = at;
  bus.cut_mode = m.cut;
}

// Every command of a run, and then again at some of the commands of the next one.
void test_cuts() {
  const SimAtecc608 start = provisioned(3U);
  const std::string mark = mark_of(start);
  long commands = 0;
  {
    SimAtecc608 chip = start;
    SimAteccBus bus(chip);
    CHECK(run(bus, bus, nullptr));
    commands = bus.commands;
  }
  static constexpr long kStep = 41;
  unsigned damaged = 0;
  for (const Mode& m : kModes) {
    for (long at = 0; at < commands; ++at) {
      SimAtecc608 chip = start;
      SimAteccBus bus(chip);
      set_cut(chip, bus, m, at);
      const bool first = run(bus, bus, nullptr);
      bool ok = !first && has_line("ERR") && !has_line("CHANGED");
      const std::uint32_t count = chip.nvm.counter[0];
      bus.revive();
      const SimAtecc608 cut = chip;
      const bool again = run(bus, bus, mark.c_str());
      if (has_line("half written")) ++damaged;
      ok = ok && again && whole(chip, start) && chip.nvm.counter[0] >= count;
      // A second cut in the run that repairs.
      for (long second = at % kStep; ok && second < commands; second += kStep) {
        SimAtecc608 c = cut;
        SimAteccBus b(c);
        set_cut(c, b, m, second);
        (void)run(b, b, mark.c_str());
        ok = !has_line("CHANGED");
        b.revive();
        ok = ok && run(b, b, mark.c_str()) && whole(c, start);
      }
      CHECK(ok);
      if (!ok) {
        std::printf("  (cut %d/%02x at command %ld of %ld)\n", static_cast<int>(m.cut), m.torn_words, at, commands);
        dump_lines();
        return;
      }
    }
  }
  std::printf("  %ld commands, %u cuts found as a half-written slot\n", commands, damaged);
  CHECK(damaged >= 12U);  // slots 3, 4 and 5 with the masks that leave a mix
}

// A write that is cut damages another slot, too. Whatever the tool says then,
// it says OK only to a chip that is whole.
void test_damage_elsewhere() {
  const SimAtecc608 start = provisioned(4U);
  const std::string mark = mark_of(start);
  for (const int other : {1, 2, 3, 4, 5, 7}) {
    unsigned bad = 0, told = 0;
    long commands = 0;
    {
      SimAtecc608 chip = start;
      SimAteccBus bus(chip);
      CHECK(run(bus, bus, nullptr));
      commands = bus.commands;
    }
    for (long at = 0; at < commands; ++at) {
      SimAtecc608 chip = start;
      chip.defects.torn_write_hits_slot = other;
      SimAteccBus bus(chip);
      set_cut(chip, bus, Mode{Cut::kTorn, 0x55U}, at);
      (void)run(bus, bus, nullptr);
      bus.revive();
      const bool says_ok = run(bus, bus, mark.c_str());
      const bool good = whole(chip, start);
      if (!good) ++bad;
      if (!says_ok) ++told;
      const bool ok = says_ok == good && says_ok != has_line("ERR") &&
                      (says_ok || (has_line("lock no real chip") && !has_line("OK")));
      CHECK(ok);
      if (!ok || (bad == 1U && !good)) {
        std::printf("  (slot %d damaged too, cut at command %ld: whole %d, says ok %d)\n", other, at, good, says_ok);
        dump_lines();
      }
      if (!ok) return;
    }
    std::printf("  slot %d damaged too: %u bad chips, %u reported\n", other, bad, told);
    CHECK(other == 3 ? bad == 0U : bad >= 2U);
  }
}

// One bad answer: no wrong alarm, and the next run is fine.
void test_noise() {
  const SimAtecc608 start = provisioned(5U);
  const std::string mark = mark_of(start);
  long commands = 0;
  {
    SimAtecc608 chip = start;
    SimAteccBus bus(chip);
    CHECK(run(bus, bus, nullptr));
    commands = bus.commands;
  }
  for (const bool drop : {false, true}) {
    for (long at = 0; at < commands; ++at) {
      SimAtecc608 chip = start;
      SimAteccBus bus(chip);
      (drop ? bus.drop_read_at : bus.corrupt_read_at) = static_cast<int>(at);
      const bool good = run(bus, bus, mark.c_str());
      const bool ok = good && whole(chip, start) && !has_line("ERR") && !has_line("half written");
      CHECK(ok);
      if (!ok) {
        std::printf("  (%s answer %ld)\n", drop ? "lost" : "damaged", at);
        dump_lines();
        return;
      }
    }
  }
}

}  // namespace

int main() {
  test_good_run();
  test_refusals();
  test_cuts();
  test_damage_elsewhere();
  test_noise();
  return check::finish("test_atecc_cuttest");
}
