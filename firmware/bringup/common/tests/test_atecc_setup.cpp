// Host tests of the ATECC608B bench tool (bring-up E4) on the byte-level chip
// simulator: a whole setup, a power cut and a disturbed answer at every single
// command, wrong chips and wrong serial numbers, and the spare-chip test on a
// good chip and on every kind of bad one the simulator knows.
//
// What the finished chip must look like is written out here by hand, not taken
// from atecc_plan: a mistake in the plan's code must not hide in its own test.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/bringup/atecc_setup.hpp"
#include "knd/vault/atecc_limit.hpp"
#include "knd/vault/crypto.hpp"
#include "sim_atecc608.hpp"

namespace {

using knd::bringup::AteccBench;
using knd::drv::Atecc608;
using knd::vault::AteccLimit;
using sim::SimAtecc608;
using sim::SimAteccBus;
using Cut = SimAteccBus::Cut;

// ------------------------------------------------------------------ the bench around the tool
std::vector<std::string> g_lines;
SimAteccBus* g_clock = nullptr;
std::uint32_t g_random_calls = 0;
long g_random_fails_at = -1;  // number of the random() call that fails
bool g_random_stuck = false;
std::vector<std::vector<std::uint8_t>> g_random_given;

void print(const char* line) { g_lines.emplace_back(line); }
bool random_bytes(std::uint8_t* out, std::size_t len) {
  const std::uint32_t call = g_random_calls++;
  for (std::size_t i = 0; i < len; i += 32U) {
    std::uint8_t in[8] = {'t', 'r', 'n', 'g', static_cast<std::uint8_t>(i >> 5)};
    if (!g_random_stuck) {
      in[5] = static_cast<std::uint8_t>(call);
      in[6] = static_cast<std::uint8_t>(call >> 8);
    }
    std::uint8_t r[32];
    knd::crypto::sha256(in, sizeof(in), r);
    std::memcpy(out + i, r, len - i < 32U ? len - i : 32U);
  }
  g_random_given.emplace_back(out, out + len);
  return static_cast<long>(call) != g_random_fails_at;
}
std::uint32_t now_ms() { return static_cast<std::uint32_t>(g_clock->now_us / 1000U); }

// Changes one write on its way to the chip and makes the packet CRC fit again:
// what a chip that stores something else than it was told looks like. Looks at
// all of them on the way.
class ChangedWriteBus final : public knd::drv::II2c {
 public:
  explicit ChangedWriteBus(SimAteccBus& inner) : inner_(inner) {}
  long change_at = -1;  // number of the Write command to change
  long writes = 0;
  std::function<void()> before_write;  // called before each of them
  bool tails_zero = true;  // the bytes past the end of a slot are sent as zeros
  [[nodiscard]] bool write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept override {
    const bool is_write = n > 8U && d[0] == 0x03U && d[2] == 0x12U;
    if (is_write && before_write) before_write();
    if (is_write && n == 40U && (d[3] & 0x43U) == 0x02U) {  // 32 bytes into a data slot, in clear
      const unsigned slot = (d[4] >> 3) & 0x0FU, block = d[5];
      const std::size_t size = slot < 8U ? 36U : slot == 8U ? 416U : 72U;
      for (std::size_t i = 0; i < 32U; ++i) {
        if (32U * block + i >= size && d[6U + i] != 0U) tails_zero = false;
      }
    }
    if (is_write && writes++ == change_at) {
      std::vector<std::uint8_t> p(d, d + n);
      p[6] = static_cast<std::uint8_t>(p[6] ^ 0x10U);
      const std::uint16_t crc = sim::atecc_detail::crc16(p.data() + 1, n - 3U);
      p[n - 2U] = static_cast<std::uint8_t>(crc);
      p[n - 1U] = static_cast<std::uint8_t>(crc >> 8);
      return inner_.write(addr, p.data(), n);
    }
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

enum class Step { kPlan, kConfig, kData, kSpare };

std::string planned_crc();
bool run_on(Atecc608& se, SimAteccBus& bus, Step step, const char* serial, const char* plan_crc) {
  const AteccBench bench{se, print, random_bytes, now_ms};
  g_clock = &bus;
  g_lines.clear();
  switch (step) {
    case Step::kPlan: return knd::bringup::atecc_show_plan(bench);
    case Step::kConfig: return knd::bringup::atecc_setup_config(bench, serial, plan_crc);
    case Step::kData: return knd::bringup::atecc_setup_data(bench, serial);
    case Step::kSpare: return knd::bringup::atecc_sparetest(bench, serial);
  }
  return false;
}
bool run_on(Atecc608& se, SimAteccBus& bus, Step step, const char* serial) {
  return run_on(se, bus, step, serial, planned_crc().c_str());
}
bool run(SimAteccBus& bus, Step step, const std::string& serial) {
  Atecc608 se(bus);
  return run_on(se, bus, step, serial.c_str());
}
bool run(SimAtecc608& chip, Step step, const std::string& serial, long* commands = nullptr) {
  SimAteccBus bus(chip);
  const bool ok = run(bus, step, serial);
  if (commands != nullptr) *commands = bus.commands;
  return ok;
}

std::string serial_text(const SimAtecc608& chip) {
  std::uint8_t sn[9];
  chip.serial_number(sn);
  char s[19];
  for (unsigned i = 0; i < 9U; ++i) std::snprintf(s + 2U * i, 3U, "%02x", sn[i]);
  return s;
}

bool has_line(const char* part) {
  for (const std::string& l : g_lines) {
    if (l.find(part) != std::string::npos) return true;
  }
  return false;
}
void dump_lines() {
  for (const std::string& l : g_lines) std::printf("    | %s\n", l.c_str());
}

// ------------------------------------------------------------------ the finished chip, by hand
// Config bytes 16..127 after `setup config`. 86 = LockValue, 87 = LockConfig.
constexpr std::uint8_t kPlanned[112] = {
    // I2C address C0, CountMatch 31 (slot 3, on), SlotConfig of slots 0-5
    0xC0, 0x00, 0x31, 0x00, 0x8F, 0x8F, 0x8F, 0x8F, 0xAF, 0x8F, 0x0F, 0x47, 0x9F, 0x41, 0x9F, 0x47,
    // slots 6-13
    0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F,
    // slots 14-15, Counter 0 = 0, first half of Counter 1 = 0
    0x8F, 0x8F, 0x8F, 0x8F, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
    // ..., KdfIvLoc F0 at byte 72
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // UserExtra, lock bytes, SlotLocked, ChipOptions 6802
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x55, 0x00, 0xFF, 0xFF, 0x02, 0x68, 0x00, 0x00, 0x00, 0x00,
    // KeyConfig: 001C, slots 4 and 5 005C, slot 1 05DC, slot 7 04DC
    0x1C, 0x00, 0xDC, 0x05, 0x1C, 0x00, 0x1C, 0x00, 0x5C, 0x00, 0x5C, 0x00, 0x1C, 0x00, 0xDC, 0x04,
    0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00};

bool config_as_planned(const SimAtecc608& chip, const SimAtecc608& blank, bool data_locked) {
  std::uint8_t want[128];
  std::memcpy(want, blank.nvm.config, 16U);
  std::memcpy(want + 16, kPlanned, sizeof(kPlanned));
  if (data_locked) {
    want[86] = 0x00U;
    std::memcpy(want + 52, chip.nvm.config + 52, 8U);  // Counter 0 has moved
  }
  return std::memcmp(chip.nvm.config, want, sizeof(want)) == 0;
}

std::uint32_t le32(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
         static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
bool all_zero(const std::uint8_t* p, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    if (p[i] != 0U) return false;
  }
  return true;
}

void factory_key(const SimAtecc608& chip, std::uint8_t key[32]) {
  std::uint8_t in[29];
  std::memcpy(in, "KND-ATECC-FACTORY-v1", 20U);
  chip.serial_number(in + 20);
  knd::crypto::sha256(in, sizeof(in), key);
}

// Slots with random bytes: all but the match value and the four copies of the factory key.
bool is_random(unsigned slot) { return slot != 1U && slot != 3U && slot != 4U && slot != 5U && slot != 7U; }

// Does what a finished chip has to do: everything in its place, 10 tries. Says what is wrong.
bool finished(const SimAtecc608& chip, const SimAtecc608& blank) {
  const auto bad = [](const char* what) {
    std::printf("  chip not finished: %s\n", what);
    return false;
  };
  if (!config_as_planned(chip, blank, true)) return bad("config zone");
  const auto& d = chip.nvm.data;
  if (all_zero(d[2], 32U) || !all_zero(d[2] + 32, 4U)) return bad("slot 2");
  const std::uint32_t match = le32(d[3]);
  if (match != le32(d[3] + 4) || match % 32U != 0U || !all_zero(d[3] + 32, 4U)) return bad("slot 3");
  if (chip.nvm.counter[0] + 10U != match) return bad("not 10 tries");
  std::uint8_t key[32];
  factory_key(chip, key);
  for (const unsigned s : {1U, 4U, 5U, 7U}) {
    if (std::memcmp(d[s], key, 32U) != 0 || !all_zero(d[s] + 32, 4U)) return bad("slot 1, 4, 5 or 7");
  }
  if (!all_zero(chip.nvm.otp, 64U)) return bad("OTP");
  if (chip.nvm.counter[1] != 0U) return bad("counter 1");
  // Everything else was written: no 4 bytes still as they left the factory, none zero, none twice.
  std::vector<std::uint32_t> seen;
  for (unsigned s = 0; s < 16U; ++s) {
    if (!is_random(s)) continue;
    const std::size_t size = s == 2U ? 32U : s < 8U ? 36U : s == 8U ? 416U : 72U;
    for (std::size_t i = 0; i < size; i += 4U) {
      const std::uint32_t w = le32(d[s] + i);
      if (w == 0U || w == le32(blank.nvm.data[s] + i)) return bad("an unused slot was not filled");
      for (const std::uint32_t x : seen) {
        if (x == w) return bad("the same random value twice");
      }
      seen.push_back(w);
    }
  }
  return true;
}

// Whatever happened so far: no zone is locked with the wrong contents.
bool no_wrong_lock(const SimAtecc608& chip, const SimAtecc608& blank) {
  if (!chip.config_locked()) return !chip.data_locked();
  if (!config_as_planned(chip, blank, chip.data_locked())) return false;
  if (!chip.data_locked()) return true;
  return !all_zero(chip.nvm.data[2], 32U) && all_zero(chip.nvm.data[2] + 32, 4U) && all_zero(chip.nvm.otp, 64U) &&
         std::memcmp(chip.nvm.data[15] + 64, blank.nvm.data[15] + 64, 8U) != 0;
}

// Same bytes in the chip. The simulator's own copy of the counters is left out:
// it follows config bytes 52-67 at power-up.
bool same_bytes(const SimAtecc608& a, const SimAtecc608& b) {
  return std::memcmp(a.nvm.config, b.nvm.config, sizeof(a.nvm.config)) == 0 &&
         std::memcmp(a.nvm.data, b.nvm.data, sizeof(a.nvm.data)) == 0 &&
         std::memcmp(a.nvm.otp, b.nvm.otp, sizeof(a.nvm.otp)) == 0;
}

SimAtecc608 locked_config(const SimAtecc608& blank) {
  SimAtecc608 chip = blank;
  CHECK(run(chip, Step::kConfig, serial_text(blank)));
  return chip;
}

// CRC-16 over config bytes 16-127 without 52-67 and 84-87, as the tool prints it.
std::string settings_crc(const std::uint8_t cfg[128]) {
  std::vector<std::uint8_t> v;
  for (std::size_t i = 16U; i < 128U; ++i) {
    if ((i < 52U || i > 67U) && (i < 84U || i > 87U)) v.push_back(cfg[i]);
  }
  char s[8];
  std::snprintf(s, sizeof(s), "0x%04x", sim::atecc_detail::crc16(v.data(), v.size()));
  return s;
}
std::string planned_crc() {
  std::uint8_t cfg[128] = {};
  std::memcpy(cfg + 16, kPlanned, sizeof(kPlanned));
  return settings_crc(cfg);
}

SimAtecc608 finished_chip(const SimAtecc608& blank) {
  SimAtecc608 chip = blank;
  CHECK(run(chip, Step::kConfig, serial_text(blank)) && run(chip, Step::kData, serial_text(blank)));
  return chip;
}

// ------------------------------------------------------------------ plan
void test_plan() {
  const SimAtecc608 blank(3U);
  SimAtecc608 chip = blank;
  CHECK(run(chip, Step::kPlan, ""));
  CHECK(same_bytes(chip, blank));
  CHECK(has_line("first_not_factory: -1"));
  CHECK(has_line("config zone unlocked, data zone unlocked"));
  CHECK(!has_line("REFUSE"));
  // The 128 bytes, and every change with its offset, old and new value.
  std::vector<int> old_value(128, -1), new_value(128, -1), shown(128, -1);
  for (const std::string& l : g_lines) {
    unsigned at = 0, a = 0, b = 0;
    int used = 0;
    if (std::sscanf(l.c_str(), " %u:%n", &at, &used) == 1 && used == 4 && l.find("->") == std::string::npos) {
      const char* p = l.c_str() + used;
      for (unsigned i = 0; i < 16U; ++i) {
        CHECK(std::sscanf(p, " %2x%n", &a, &used) == 1);
        shown[at + i] = static_cast<int>(a);
        p += used;
      }
      continue;
    }
    const char* p = l.c_str();
    while (l.find("->") != std::string::npos && std::sscanf(p, " %u: %2x -> %2x%n", &at, &a, &b, &used) == 3) {
      CHECK(at < 128U && old_value[at] == -1);
      old_value[at] = static_cast<int>(a);
      new_value[at] = static_cast<int>(b);
      p += used;
    }
  }
  unsigned changes = 0;
  for (std::size_t i = 0; i < 128U; ++i) {
    CHECK_EQ(shown[i], blank.nvm.config[i]);
    const std::uint8_t want = i < 16U || i == 87U ? blank.nvm.config[i] : kPlanned[i - 16U];
    if (want == blank.nvm.config[i]) {
      CHECK_EQ(new_value[i], -1);
    } else {
      CHECK_EQ(old_value[i], blank.nvm.config[i]);
      CHECK_EQ(new_value[i], want);
      ++changes;
    }
  }
  char total[40];
  std::snprintf(total, sizeof(total), "%u byte(s) differ from the plan", changes);
  CHECK(has_line(total));
  CHECK(has_line(("now " + settings_crc(blank.nvm.config) + ", planned " + planned_crc()).c_str()));

  chip.nvm.config[21] = 0x77U;
  CHECK(run(chip, Step::kPlan, ""));
  CHECK(has_line("setup config would REFUSE this chip: byte 21 is 0x77, neither factory (0x20) nor planned (0x8f)"));
  chip = finished_chip(blank);
  CHECK(run(chip, Step::kPlan, ""));
  CHECK(has_line("0 byte(s) differ from the plan"));
  CHECK(has_line(("now " + planned_crc() + ", planned " + planned_crc()).c_str()));
  CHECK(has_line("config zone LOCKED, data zone LOCKED"));
  CHECK(has_line("first_not_factory: byte 86 is 0x00"));

  SimAteccBus bus(chip);
  bus.dead = true;
  CHECK(!run(bus, Step::kPlan, ""));
  CHECK(has_line("ERR"));
}

// ------------------------------------------------------------------ the whole setup
void test_whole_setup() {
  for (const std::uint32_t seed : {1U, 2U}) {
    const SimAtecc608 blank(seed);
    const std::string sn = serial_text(blank);
    SimAtecc608 chip = blank;
    chip.limit_before_data_lock = seed == 2U;  // P10 either way
    chip.opt.exec_us_scale_percent = seed == 2U ? 130U : 100U;

    CHECK(!run(chip, Step::kData, sn));  // wrong order
    CHECK(same_bytes(chip, blank));

    CHECK(run(chip, Step::kConfig, sn));
    CHECK(has_line(("extra, locks): " + planned_crc()).c_str()));
    CHECK(config_as_planned(chip, blank, false));
    CHECK(std::memcmp(chip.nvm.data, blank.nvm.data, sizeof(chip.nvm.data)) == 0);
    const SimAtecc608 after_config = chip;
    CHECK(run(chip, Step::kConfig, sn));  // again: nothing to do
    CHECK(has_line(("extra, locks): " + planned_crc()).c_str()));
    CHECK(same_bytes(chip, after_config));

    g_random_given.clear();
    CHECK(run(chip, Step::kData, sn));
    CHECK(finished(chip, blank));
    CHECK(has_line("bind: 10 answers equal to the host's HMAC, the 11th refused (0x0f)"));
    CHECK(g_lines.back() == "OK chip is set up: both zones LOCKED, factory key, 10 tries");
    CHECK(chip.nvm.counter[0] <= 64U);
    if (seed == 1U) dump_lines();
    // The secret is neither generator's number alone.
    for (const auto& r : g_random_given) CHECK(std::memcmp(r.data(), chip.nvm.data[2], 32U) != 0);
    // ... and never on the console.
    for (const std::string& l : g_lines) {
      CHECK(l.size() < 120U);
      for (unsigned s = 0; s < 16U; ++s) {
        char hex[9];
        for (unsigned i = 0; i < 4U; ++i) std::snprintf(hex + 2U * i, 3U, "%02x", chip.nvm.data[s][i]);
        CHECK(l.find(hex) == std::string::npos);
      }
    }
    // Nothing the chip had to complain about.
    CHECK(chip.notes.empty());
    for (const std::string& n : chip.notes) std::printf("  note: %s\n", n.c_str());

    // The slots stay as they are when it runs again.
    const SimAtecc608 done = chip;
    CHECK(run(chip, Step::kData, sn));
    CHECK(has_line("only checking") && !has_line("host's HMAC"));
    CHECK(g_lines.back().rfind("Slot 2 NOT compared. Good only if you locked this chip yourself", 0U) == 0U);
    CHECK(finished(chip, blank));
    CHECK(std::memcmp(chip.nvm.data[2], done.nvm.data[2], 36U) == 0);
    for (unsigned s = 0; s < 16U; ++s) {
      if (s != 3U) CHECK(std::memcmp(chip.nvm.data[s], done.nvm.data[s], sizeof(chip.nvm.data[s])) == 0);
    }
  }
}

// ------------------------------------------------------------------ chips it must not touch
void test_refusals() {
  const SimAtecc608 blank(5U);
  const std::string sn = serial_text(blank);
  const SimAtecc608 config_done = locked_config(blank);
  const SimAtecc608 done = finished_chip(blank);

  std::vector<std::string> wrong = {"", sn.substr(1), sn + "0", sn.substr(0, 17) + "g", "0x" + sn, " " + sn};
  for (std::size_t i = 0; i < sn.size(); ++i) {
    std::string s = sn;
    s[i] = s[i] == '0' ? '1' : '0';
    wrong.push_back(s);
  }
  const auto untouched = [](const SimAtecc608& was, Step step, const std::string& serial) {
    SimAtecc608 chip = was;
    const bool ok = run(chip, step, serial);
    return !ok && same_bytes(chip, was) && has_line("ERR");
  };
  for (const std::string& s : wrong) {
    CHECK(untouched(blank, Step::kConfig, s));
    CHECK(untouched(config_done, Step::kData, s));
    CHECK(untouched(done, Step::kData, s));
    CHECK(untouched(done, Step::kSpare, s));
  }
  {
    SimAtecc608 chip = blank;
    SimAteccBus bus(chip);
    Atecc608 se(bus);
    CHECK(!run_on(se, bus, Step::kConfig, nullptr));
    std::string upper = sn;
    for (char& c : upper) c = c >= 'a' && c <= 'f' ? static_cast<char>(c - 'a' + 'A') : c;
    CHECK(run(chip, Step::kConfig, upper));
  }

  // The check number of the plan: without the right one nothing is written, not even on a chip that is half done.
  {
    SimAtecc608 half = blank;
    half.nvm.config[18] = kPlanned[2];
    const std::string crc = planned_crc();  // 0x and four digits
    std::string other = crc, upper = crc;
    other[5] = other[5] == '0' ? '1' : '0';
    for (char& c : upper) c = c >= 'a' && c <= 'f' ? static_cast<char>(c - 'a' + 'A') : c;
    const auto config = [&](SimAtecc608& chip, const char* typed) {
      SimAteccBus bus(chip);
      Atecc608 se(bus);
      return run_on(se, bus, Step::kConfig, sn.c_str(), typed);
    };
    const std::string bad[] = {"", "0x", other, other.substr(2), crc.substr(0, 5), crc.substr(2, 3), crc + "0",
                               crc.substr(2) + "0", "0" + crc, "x" + crc.substr(2), sn, crc.substr(2, 3) + "g"};
    for (const SimAtecc608& start : {blank, half, config_done}) {
      for (const std::string& typed : bad) {
        SimAtecc608 chip = start;
        CHECK(!config(chip, typed.c_str()));
        CHECK(same_bytes(chip, start));
        CHECK(has_line("ERR") && has_line("Nothing was changed.") && has_line("`atecc plan`"));
      }
      SimAtecc608 chip = start;
      CHECK(!config(chip, nullptr));
      CHECK(same_bytes(chip, start));
      CHECK(has_line("ERR the CRC of the plan is missing"));
    }
    CHECK(crc == "0x8aa5");  // the number in the docs
    for (const std::string& typed : {crc, crc.substr(2), upper, upper.substr(2)}) {
      SimAtecc608 chip = half;
      CHECK(config(chip, typed.c_str()));
      CHECK(config_as_planned(chip, blank, false));
    }
  }

  // Everything written but not locked: the data zone has to wait.
  {
    SimAtecc608 chip = blank;
    for (std::size_t i = 16U; i < 128U; ++i) {
      if (i != 87U) chip.nvm.config[i] = kPlanned[i - 16U];
    }
    CHECK(untouched(chip, Step::kData, sn));
    CHECK(has_line("ERR the config zone is not locked yet"));
  }

  // Not a 608B, not a blank one.
  for (const std::size_t i : {0U, 1U}) {
    SimAtecc608 chip = blank;
    chip.nvm.config[i] = 0x02U;
    CHECK(untouched(chip, Step::kConfig, serial_text(chip)));
  }
  for (const std::uint8_t revision : {std::uint8_t{0x02}, std::uint8_t{0x05}}) {
    SimAtecc608 chip = blank;
    chip.info_revision = revision;
    CHECK(untouched(chip, Step::kConfig, sn));
  }
  for (std::size_t i = 16U; i < 128U; ++i) {
    SimAtecc608 chip = blank;
    chip.nvm.config[i] = static_cast<std::uint8_t>(blank.nvm.config[i] ^ 0x40U);
    if (chip.nvm.config[i] == kPlanned[i - 16U]) chip.nvm.config[i] = 0x11U;
    // 16 is the chip's address, but only once the config is locked.
    const bool ok = untouched(chip, Step::kConfig, serial_text(chip));
    CHECK(ok);
    if (!ok) std::printf("  (byte %u) %s\n", static_cast<unsigned>(i), g_lines.back().c_str());
  }
  // Locked with something else in it. All the bytes that are in the CRC: setup data doesn't ask for that number,
  // because it compares them itself.
  for (std::size_t i = 16U; i < 128U; ++i) {
    if ((i >= 52U && i <= 67U) || (i >= 84U && i <= 87U)) continue;
    SimAtecc608 chip = config_done;
    chip.nvm.config[i] = static_cast<std::uint8_t>(chip.nvm.config[i] ^ 0x01U);
    CHECK(untouched(chip, Step::kConfig, sn));
    CHECK(untouched(chip, Step::kData, sn));
    chip.nvm.config[86] = 0x00U;
    CHECK(untouched(chip, Step::kSpare, sn));
  }
  // The spare test wants a chip that is set up.
  CHECK(untouched(blank, Step::kSpare, sn));
  CHECK(untouched(config_done, Step::kSpare, sn));

  // A chip that belongs to a vault: not touched by anything.
  SimAtecc608 owned = done;
  {
    SimAteccBus bus(owned);
    Atecc608 se(bus);
    AteccLimit limit(se);
    std::uint8_t root[32];
    std::memset(root, 0x5C, sizeof(root));
    CHECK(limit.adopt(root) == knd::hal::SeStatus::kOk);
  }
  CHECK(untouched(owned, Step::kData, sn));
  CHECK(untouched(owned, Step::kSpare, sn));
  CHECK(has_line("ERR this chip does not have the factory key") && g_lines.size() == 2U);  // and nothing was tried
  SimAtecc608 config_again = owned;
  CHECK(run(config_again, Step::kConfig, sn));  // "locked already, as planned"
  CHECK(same_bytes(config_again, owned));
}

// Does the console say "not locked" about a zone that is?
bool lies_about_lock(const SimAtecc608& chip, Step step) {
  const bool locked = step == Step::kConfig ? chip.config_locked() : chip.data_locked();
  return locked && (has_line("Nothing is locked") || has_line("is not locked") || has_line("did not lock"));
}

// Any mix of factory and planned bytes is a setup that was cut short.
void test_resume_from_any_mix() {
  const SimAtecc608 blank(6U);
  const std::string sn = serial_text(blank);
  for (unsigned mix = 0; mix < 24U; ++mix) {
    SimAtecc608 chip = blank;
    std::uint8_t r[32] = {static_cast<std::uint8_t>(mix), 0x99U};
    knd::crypto::sha256(r, sizeof(r), r);
    for (std::size_t i = 16U; i < 128U; ++i) {
      if (i != 87U && ((r[i / 8U] >> (i % 8U)) & 1U) != 0U) chip.nvm.config[i] = kPlanned[i - 16U];
    }
    CHECK(run(chip, Step::kConfig, sn));
    CHECK(config_as_planned(chip, blank, false));
  }
}

// ------------------------------------------------------------------ power cuts
void cut_everywhere(const SimAtecc608& start, const SimAtecc608& blank, Step step,
                    const std::function<bool(const SimAtecc608&)>& right) {
  const std::string sn = serial_text(blank);
  long commands = 0;
  {
    SimAtecc608 chip = start;
    CHECK(run(chip, step, sn, &commands));
  }
  struct Mode {
    Cut cut;
    std::uint8_t torn_words;
  };
  static constexpr Mode kModes[] = {{Cut::kBefore, 0U}, {Cut::kAfter, 0U}, {Cut::kTorn, 0x55U}, {Cut::kTorn, 0x0FU}};
  for (const Mode& m : kModes) {
    for (long at = 0; at < commands; ++at) {
      SimAtecc608 chip = start;
      if (m.cut == Cut::kTorn) {
        chip.torn_word_mask = m.torn_words;
        chip.opt.power_cut_extra_counts = 3U;
      }
      SimAteccBus bus(chip);
      bus.cut_at = at;
      bus.cut_mode = m.cut;
      const bool first = run(bus, step, sn);
      const bool honest = !first && has_line("ERR") && !lies_about_lock(chip, step);
      const bool safe = no_wrong_lock(chip, blank);
      bus.revive();
      const bool again = run(bus, step, sn);
      const bool ok = honest && safe && again && right(chip);
      CHECK(ok);
      if (!ok) {
        std::printf("  (cut %d at command %ld of %ld: first %d safe %d again %d)\n", static_cast<int>(m.cut), at,
                    commands, first, safe, again);
        dump_lines();
        return;
      }
    }
  }
}

void test_power_cuts() {
  const SimAtecc608 blank(7U);
  cut_everywhere(blank, blank, Step::kConfig,
                 [&](const SimAtecc608& c) { return config_as_planned(c, blank, false); });
  cut_everywhere(locked_config(blank), blank, Step::kData, [&](const SimAtecc608& c) { return finished(c, blank); });
}

// ------------------------------------------------------------------ disturbed answers
void test_noise() {
  const SimAtecc608 blank(8U);
  const std::string sn = serial_text(blank);
  for (const Step step : {Step::kConfig, Step::kData}) {
    const SimAtecc608 start = step == Step::kConfig ? blank : locked_config(blank);
    long commands = 0;
    {
      SimAtecc608 chip = start;
      CHECK(run(chip, step, sn, &commands));
    }
    for (const bool drop : {false, true}) {
      for (long at = 0; at < commands; ++at) {
        SimAtecc608 chip = start;
        SimAteccBus bus(chip);
        (drop ? bus.drop_read_at : bus.corrupt_read_at) = static_cast<int>(at);
        const bool first = run(bus, step, sn);
        bool ok = no_wrong_lock(chip, blank) && first == !has_line("ERR");
        const bool locked = step == Step::kConfig ? chip.config_locked() : chip.data_locked();
        // A lost answer to the lock command itself must not be taken for "not locked".
        ok = ok && (step == Step::kConfig ? first == locked : !first || locked) && !lies_about_lock(chip, step);
        bus.drop_read_at = bus.corrupt_read_at = -1;
        ok = ok && run(bus, step, sn);
        ok = ok && (step == Step::kConfig ? config_as_planned(chip, blank, false) : finished(chip, blank));
        CHECK(ok);
        if (!ok) {
          std::printf("  (%s answer %ld)\n", drop ? "lost" : "damaged", at);
          dump_lines();
          return;
        }
      }
    }
  }
}

// A chip that stores something else than it says: the read-back finds it in the
// config, the chip's own CRC in the data zone. Nothing gets locked.
void test_changed_writes() {
  const SimAtecc608 blank(9U);
  const std::string sn = serial_text(blank);
  for (const Step step : {Step::kConfig, Step::kData}) {
    const SimAtecc608 start = step == Step::kConfig ? blank : locked_config(blank);
    // Config words that change: 16, 20-51, 72, 88 and 96-127. 50 slot blocks and 2 of OTP.
    const long writes = step == Step::kConfig ? 19 : 52;
    for (long at = 0; at < writes; ++at) {
      SimAtecc608 chip = start;
      SimAteccBus bus(chip);
      ChangedWriteBus wire(bus);
      Atecc608 se(wire);
      wire.change_at = at;
      CHECK(!run_on(se, bus, step, sn.c_str()));
      CHECK(wire.tails_zero);
      CHECK_EQ(wire.writes, writes);
      CHECK(step == Step::kConfig ? !chip.config_locked() : !chip.data_locked());
      if (step == Step::kData) {
        CHECK(has_line("did not lock (status 0x0f)"));
        CHECK(run(chip, step, sn));
        CHECK(finished(chip, blank));
      }
    }
  }
}

// The slots can't be read before the data lock, the config can: when it changes
// under the tool's hands, the data zone stays open.
void test_config_changes_late() {
  const SimAtecc608 blank(16U);
  const SimAtecc608 start = locked_config(blank);
  for (const std::size_t byte : {24U, 72U, 84U, 91U, 104U}) {
    SimAtecc608 chip = start;
    SimAteccBus bus(chip);
    ChangedWriteBus wire(bus);
    Atecc608 se(wire);
    wire.before_write = [&] {
      if (wire.writes == 40) chip.nvm.config[byte] = static_cast<std::uint8_t>(chip.nvm.config[byte] ^ 0x01U);
    };
    CHECK(!run_on(se, bus, Step::kData, serial_text(blank).c_str()));
    CHECK_EQ(wire.writes, 52);
    CHECK(!chip.data_locked());
    CHECK(has_line("ERR the config zone reads differently now"));
  }
}

// Same chip, same numbers from its generator, other numbers from the host:
// every random slot must come out different.
void test_host_random_counts() {
  const SimAtecc608 blank(17U);
  const SimAtecc608 start = locked_config(blank);
  SimAtecc608 a = start, b = start;
  g_random_calls = 0;
  CHECK(run(a, Step::kData, serial_text(blank)));
  g_random_calls = 5000;
  CHECK(run(b, Step::kData, serial_text(blank)));
  for (unsigned s = 0; s < 16U; ++s) {
    if (is_random(s)) CHECK(std::memcmp(a.nvm.data[s], b.nvm.data[s], 32U) != 0);
  }
}

void test_random_faults() {
  const SimAtecc608 blank(10U);
  const std::string sn = serial_text(blank);
  const SimAtecc608 start = locked_config(blank);
  g_random_stuck = true;
  {
    SimAtecc608 chip = start;
    CHECK(!run(chip, Step::kData, sn));
    CHECK(same_bytes(chip, start));
  }
  g_random_stuck = false;
  g_random_calls = 0;
  {
    SimAtecc608 chip = start;
    CHECK(run(chip, Step::kData, sn));
  }
  const long calls = g_random_calls;
  CHECK(calls > 40);
  for (long at = 0; at < calls; ++at) {
    SimAtecc608 chip = start;
    g_random_calls = 0;
    g_random_fails_at = at;
    CHECK(!run(chip, Step::kData, sn));
    CHECK(!chip.data_locked());
    CHECK(has_line("ERR no random numbers") || has_line("ERR a random number generator"));
  }
  g_random_fails_at = -1;
}

// The check after the data lock finds what makes a chip useless, and a second
// run does not call one good that the first one has turned down.
void test_setup_finds_bad_chips() {
  const SimAtecc608 blank(11U);
  const std::string sn = serial_text(blank);
  const struct {
    std::function<void(SimAtecc608&)> make;
    const char* says;
    bool costs_more = false;  // no fault of the chip: the firmware has the wrong number
  } bad[] = {
      {[](SimAtecc608& c) { c.defects.wrong_hmac = true; }, "ERR bind: not the HMAC-SHA256 of what was written"},
      {[](SimAtecc608& c) { c.opt.hmac_final_cost = 1U; }, "ERR bind: a try does not cost what", true},
      {[](SimAtecc608& c) { c.opt.hmac_start_cost = 2U; }, "ERR bind: a try does not cost what", true},
      {[](SimAtecc608& c) { c.defects.hmac_update_cost = 1U; }, "ERR bind: a try does not cost what", true},
      {[](SimAtecc608& c) { c.opt.hmac_start_cost = 0U; }, "ERR bind: a try does not cost what"},
      {[](SimAtecc608& c) { c.defects.limit_ignored = true; }, "ERR bind: slot 2 still answers after 10 tries"},
      {[](SimAtecc608& c) { c.defects.nonce_clears_auth = true; },
       "ERR writes under the factory key: no usable answer"},
  };
  for (const auto& b : bad) {
    SimAtecc608 chip = locked_config(blank);
    b.make(chip);
    CHECK(!run(chip, Step::kData, sn));
    CHECK(has_line(b.says) && !has_line("OK"));
    CHECK_EQ(g_lines.back() == "This firmware does not fit this chip yet. Keep it, lock no other one, run atecc "
                               "sparetest and send the log.",
             b.costs_more);
    CHECK(!b.costs_more || !has_line("Don't use this chip"));
    if (!has_line(b.says)) dump_lines();
  }
  SimAtecc608 chip = locked_config(blank);
  chip.defects.wrong_hmac = true;
  CHECK(!run(chip, Step::kData, sn));
  CHECK(has_line("Don't use this chip"));
  CHECK(run(chip, Step::kData, sn));  // it can't tell any more ...
  CHECK(has_line("Slot 2 NOT compared") && has_line("no earlier run said Don't use"));  // ... and says so
}

// Counters that are not at 0: somebody has used the chip between the two steps.
void test_used_counters() {
  const SimAtecc608 blank(18U);
  for (const unsigned id : {0U, 1U}) {
    SimAtecc608 chip = locked_config(blank);
    chip.nvm.counter[id] = 1U;
    CHECK(!run(chip, Step::kData, serial_text(blank)));
    CHECK(has_line(id == 0U ? "ERR the counters are at 1 and 0, not 0" : "ERR the counters are at 0 and 1, not 0"));
    CHECK(!chip.data_locked());
  }
}

// ------------------------------------------------------------------ spare test
std::string verdict_of(const char* name) {
  std::string v;
  for (const std::string& l : g_lines) {
    char n[8] = {}, w[8] = {};
    if (std::sscanf(l.c_str(), "%7s %7s", n, w) == 2 && std::strcmp(n, name) == 0) {
      v += v.empty() ? w : std::string("+") + w;  // twice would be a mistake
    }
  }
  return v;
}

const char* const kMeasured[] = {"P1",  "P2",  "P3",  "P4",  "P5",  "P6",  "P6b", "P7",  "P8",
                                 "P8b", "P8c", "P11", "P13", "P14", "P15", "P18", "P20", "P22",
                                 "P23", "P24", "P25", "P26", "P27", "P28", "P28b", "P28c", "P29"};
constexpr char kAllPassed[] = "OK every test passed. By hand, before a real chip is locked: P17 and CUT.";
constexpr char kHardStop[] = "HARD STOP: lock no real chip ";
constexpr char kMaybeFirmware[] = "maybe only the firmware has to change.";
constexpr char kNotDone[] = "NOT DONE: ";
bool last_line_is(const char* start) { return g_lines.back().rfind(start, 0U) == 0U; }
const char* good_verdict(const char* test) {
  for (const char* info : {"P8c", "P22", "P28b", "P28c"}) {
    if (std::strcmp(test, info) == 0) return "VALUE";
  }
  return "PASS";
}

void test_spare_good() {
  const SimAtecc608 blank(12U);
  const std::string sn = serial_text(blank);
  const SimAtecc608 done = finished_chip(blank);
  for (const std::uint32_t percent : {100U, 20U, 130U}) {
    SimAtecc608 chip = done;
    chip.opt.exec_us_scale_percent = percent;
    const std::uint32_t before = chip.nvm.counter[0];
    SimAteccBus bus(chip);
    const bool ok = run(bus, Step::kSpare, sn);
    const std::uint32_t now = now_ms();
    CHECK(ok);
    if (!ok || percent == 100U) dump_lines();
    std::printf("  spare test: %lu ms on the chip, %lu counts\n", static_cast<unsigned long>(now),
                static_cast<unsigned long>(chip.nvm.counter[0] - before));
    for (const char* p : kMeasured) CHECK(verdict_of(p) == good_verdict(p));
    for (const char* p : {"P9", "P12", "P17", "P19", "VCC", "CUT"}) CHECK(verdict_of(p) == "HAND");
    CHECK(has_line(("extra, locks): " + planned_crc()).c_str()));
    CHECK(!has_line("HARD STOP"));
    CHECK(g_lines.back() == kAllPassed);
    CHECK(finished(chip, blank));
    CHECK(std::memcmp(chip.nvm.data[2], done.nvm.data[2], 36U) == 0);
    CHECK(chip.nvm.counter[0] - before < 700U);
    // Nothing cut off at the end of a line.
    for (const std::string& l : g_lines) {
      const std::size_t text = l.size() > 11U && l.back() == ']' ? l.rfind(" [") - 11U : 0U;
      CHECK(l.size() < 119U && text < 96U);
      if (l.size() >= 119U || text >= 96U) std::printf("  long: %s\n", l.c_str());
    }
    CHECK(run(chip, Step::kSpare, sn));  // and once more
  }
}

// Chips that differ from the good one in one way the simulator has a switch for.
struct OtherChip {
  const char* name;
  std::function<void(SimAtecc608&)> make;
  std::vector<const char*> fails;  // exactly these; none: the difference does no harm, and the chip has to pass
  std::vector<const char*> says;   // parts of lines that must be there
  bool hard_stop = true;           // ... when it doesn't pass
  bool restored = true;            // factory key and 10 tries at the end
  std::vector<const char*> not_tested = {};  // exactly these could not find anything out
};
const std::vector<OtherChip>& other_chips() {
  static const std::vector<OtherChip> chips = {
      // ---- unknowns that do no harm, whichever way they are
      {"Nonce(8000) drops the mark", [](SimAtecc608& c) { c.nonce_calc_keeps_flags = false; }, {},
       {"P8c  VALUE this chip doesn't keep the GenDig mark"}},
      {"SHA into TempKey is not random", [](SimAtecc608& c) { c.sha_tempkey_random = false; }, {},
       {"SHA: refused, by Nonce(8000): refused, by ECDH: WORKS"}},
      {"neither",
       [](SimAtecc608& c) {
         c.nonce_calc_keeps_flags = false;
         c.sha_tempkey_random = false;
       },
       {}, {}},
      {"ECDH into TempKey is not random", [](SimAtecc608& c) { c.ecdh_tempkey_random = false; }, {},
       {"SHA: WORKS, by Nonce(8000): refused, by ECDH: refused"}},
      {"nothing into TempKey is random",
       [](SimAtecc608& c) {
         c.sha_tempkey_random = false;
         c.ecdh_tempkey_random = false;
       },
       {}, {"by ECDH: refused", "So on this chip a recorded unlock is no use later."}},
      {"CheckMac wants no NoMac key in TempKey", [](SimAtecc608& c) { c.checkmac_refuses_no_mac_tempkey = true; }, {},
       {"P28c VALUE proof with a counter: refused"}},
      {"SHA context of 36 bytes", [](SimAtecc608& c) { c.sha_context_header = 36U; }, {}, {}},
      {"NoMac stops SHA HMAC", [](SimAtecc608& c) { c.no_mac_stops_hmac = true; }, {},
       {"SHA HMAC with slot 4: refused, slot 5: refused (harmless)", "(key in TempKey)"}},
      {"odd_match_refuses", [](SimAtecc608& c) { c.defects.odd_match_refuses = true; }, {},
       {"unequal or no multiple of 32"}},
      {"spare_match_bytes_matter", [](SimAtecc608& c) { c.defects.spare_match_bytes_matter = true; }, {}, {}},
      {"update_extra_says_ok", [](SimAtecc608& c) { c.defects.update_extra_says_ok = true; }, {},
       {"UpdateExtra(2) answers 0x00"}},
      {"high_key_id_bits_ignored", [](SimAtecc608& c) { c.defects.high_key_id_bits_ignored = true; }, {}, {}},
      // The match needs the proof as well, so nobody gets as far as a mark to keep.
      {"new_tempkey_keeps_gendig", [](SimAtecc608& c) { c.defects.new_tempkey_keeps_gendig = true; }, {},
       {"this chip keeps the mark with Nonce(8000), fixed nonce, SHA, KDF: ReqAuth is needed"}},
      // As good as a random SHA result, which is a known limit.
      {"nonce_calc_is_random",
       [](SimAtecc608& c) {
         c.nonce_calc_keeps_flags = false;
         c.defects.nonce_calc_is_random = true;
       },
       {}, {"Nonce(8000): WORKS", "Known limit: who recorded an unlock on the bus can refill later"}},
      // ReqRandom on slots 4 and 5 stops that challenge before it can open anything.
      {"auth_without_nonce", [](SimAtecc608& c) { c.defects.auth_without_nonce = true; }, {}, {}},
      // One proof over one nonce opens a key once, however often it is sent.
      {"checkmac_keeps_tempkey", [](SimAtecc608& c) { c.defects.checkmac_keeps_tempkey = true; }, {}, {}},
      // Refusals in another way than the simulator guesses.
      {"c2_without_mac_parse", [](SimAtecc608& c) { c.defects.c2_without_mac_parse = true; }, {}, {}},
      {"no_mac_tempkey_no_hmac", [](SimAtecc608& c) { c.defects.no_mac_tempkey_no_hmac = true; }, {},
       {"no HMAC with GenDig(2, 4), Nonce(8000) (0f)", "no HMAC with GenDig(2, 5), Nonce(8000) (0f)"}},

      // ---- nothing found, but not everything was tested
      // 01 to a proof without the key says that the tool's response is wrong, not that the chip refuses such proofs.
      {"tempkey_proof_other_hash",
       [](SimAtecc608& c) {
         c.defects.tempkey_proof_other_hash = true;
         c.defects.auth_by_tempkey = true;  // a hole that this tool can't see then: it must not say PASS
       },
       {}, {"! not tried: proof 4 without the key, mode 02: the chip wants another response (01)"}, false, true,
       {"P28"}},
      {"verify_looks_at_signature", [](SimAtecc608& c) { c.defects.verify_looks_at_signature = true; }, {},
       {"! not tried: Verify with slot 5: only the signature was wrong (01)"}, false, true, {"P28"}},
      {"derive_key_parse", [](SimAtecc608& c) { c.defects.derive_key_parse = true; }, {},
       {"P14  NOT TESTED: the chip called 14 packet(s) malformed (03). No hole found. Send the log.",
        "! can't parse (03): DeriveKey into slot 6"},
       false, true, {"P14"}},
      {"gendig_tempkey_no_hmac", [](SimAtecc608& c) { c.defects.gendig_tempkey_no_hmac = true; }, {},
       {"! not tried: GenDig(2, 8), Nonce(8000)", "P8b  NOT TESTED: 13 thing(s) could not be tried"},
       false, true, {"P8b"}},

      // ---- the count and the limit
      {"hmac_final_cost", [](SimAtecc608& c) { c.opt.hmac_final_cost = 1U; }, {"P1", "P2", "P24"}, {}},
      {"hmac_start_cost 2", [](SimAtecc608& c) { c.opt.hmac_start_cost = 2U; }, {"P1", "P2", "P24"}, {}},
      {"cost at the end only",
       [](SimAtecc608& c) {
         c.opt.hmac_start_cost = 0U;
         c.opt.hmac_final_cost = 1U;
       },
       {"P1", "P11"}, {}},
      {"hmac_update_cost", [](SimAtecc608& c) { c.defects.hmac_update_cost = 1U; }, {"P24"}, {}},
      {"limit_ignored", [](SimAtecc608& c) { c.defects.limit_ignored = true; },
       {"P2", "P4", "P6", "P6b", "P7", "P13", "P23", "P24"}, {}},
      {"works_above_match", [](SimAtecc608& c) { c.defects.works_above_match = true; }, {"P4", "P23"}, {}},
      {"refusal_is_final", [](SimAtecc608& c) { c.defects.refusal_is_final = true; },
       {"P4", "P13"}, {}, true, true, {"P5", "P6", "P6b", "P11", "P14", "P20", "P24"}},
      {"counter passes the match", [](SimAtecc608& c) { c.opt.counter_stops_at_match = false; }, {"P3"}, {}},
      {"bad match = no limit", [](SimAtecc608& c) { c.opt.bad_match_refuses = false; }, {"P4"},
       {"slot 2 with a match that is blank", "slot 2 with a match that is higher in copy 1"}},
      {"match_low_bits_count", [](SimAtecc608& c) { c.defects.match_low_bits_count = true; }, {"P4"},
       {"slot 2 at the match with 5 added"}},
      {"update_extra_lowers_counter", [](SimAtecc608& c) { c.defects.update_extra_lowers_counter = true; }, {"P7"},
       {"DOWN"}},

      // ---- other ways to an answer of slot 2
      {"second_finalize_answers", [](SimAtecc608& c) { c.defects.second_finalize_answers = true; }, {"P2", "P5"}, {}},
      {"hmac_context_open", [](SimAtecc608& c) { c.defects.hmac_context_open = true; }, {"P5"}, {}},
      {"other commands are free", [](SimAtecc608& c) { c.opt.other_commands_count = false; }, {"P6", "P6b"},
       {"free use of slot 2 by CheckMac", "GenDig at the match"}},
      {"kdf_output_allowed", [](SimAtecc608& c) { c.defects.kdf_output_allowed = true; }, {"P6"},
       {"KDF result in clear", "KDF result encrypted", "KDF result by the IV rule"}},
      {"high_key_id_is_free",
       [](SimAtecc608& c) {
         c.defects.high_key_id_bits_ignored = true;
         c.defects.high_key_id_is_free = true;
       },
       {"P6b"},
       {"free use of slot 2 by HMAC with KeyID 0012", "free use of slot 2 by HMAC with KeyID 8002",
        "KDF with KeyID 0102 at the match"}},
      {"asleep after 0.255 s", [](SimAtecc608& c) { c.opt.watchdog_us = 255000U; }, {"P20"}, {}, false, true,
       {"P8b", "P8c"}},
      {"wrong_hmac", [](SimAtecc608& c) { c.defects.wrong_hmac = true; }, {"P15"}, {}, false, true, {"P8b"}},

      // ---- the proof
      {"req_auth_ignored", [](SimAtecc608& c) { c.defects.req_auth_ignored = true; }, {"P8", "P8b", "P26", "P28"},
       {"slot 7 without a proof", "slot 1 after proof 4", "slot 3, no proof",
        "slot 3 forged by GenDig(2, 7), Nonce(8000)"}},
      {"any_auth_key", [](SimAtecc608& c) { c.defects.any_auth_key = true; }, {"P26"},
       {"slot 7 after proof 5", "slot 1 after proof 4"}},
      {"auth_survives_use", [](SimAtecc608& c) { c.defects.auth_survives_use = true; }, {"P26"},
       {"slot 7 twice with one proof", "slot 1 twice with one proof"}},
      {"auth_survives_sleep", [](SimAtecc608& c) { c.defects.auth_survives_sleep = true; }, {"P8", "P26", "P28"},
       {"slot 7 after a proof and sleep"}},
      {"checkmac_always_matches", [](SimAtecc608& c) { c.defects.checkmac_always_matches = true; },
       {"P8", "P25", "P26", "P28"}, {"slot 7 after a wrong proof", "old proof 4, new nonce", "slot 5, wrong proof"}},
      {"nonce_clears_auth", [](SimAtecc608& c) { c.defects.nonce_clears_auth = true; }, {"all"},
       {"slot 7 stays shut after proof 4 and a Nonce: no hole"}, true, false},
      {"idle_clears_auth", [](SimAtecc608& c) { c.defects.idle_clears_auth = true; }, {"P26"},
       {"proof 4 is lost by idle and wake: no hole"}},
      {"no_mac_ignored", [](SimAtecc608& c) { c.defects.no_mac_ignored = true; }, {"P27"},
       {"MAC 01 with slot 4", "MAC 41 with slot 5"}, true, true, {"P8b", "P28"}},
      {"high_key_id_skips_no_mac", [](SimAtecc608& c) { c.defects.high_key_id_skips_no_mac = true; }, {"P27"},
       {"MAC 01 with KeyID 0014", "MAC 01 with KeyID 0104", "MAC 01 with KeyID 8004", "MAC 01 with KeyID 0015",
        "MAC 01 with KeyID 0105", "MAC 01 with KeyID 8005"}},
      {"req_random_ignored", [](SimAtecc608& c) { c.defects.req_random_ignored = true; }, {"P28"},
       {"old proof 4, fixed nonce, mode 05"}},
      {"req_random_ignored, auth_without_nonce",
       [](SimAtecc608& c) {
         c.defects.req_random_ignored = true;
         c.defects.auth_without_nonce = true;
       },
       {"P28"}, {"old proof 4, mode 00", "old proof 5, mode 00"}},
      {"auth_by_tempkey", [](SimAtecc608& c) { c.defects.auth_by_tempkey = true; }, {"P28"},
       {"slot 7 opened by: proof 4 without the key, mode 06"}},
      {"auth_by_tempkey, but ReqRandom counts",
       [](SimAtecc608& c) {
         c.defects.auth_by_tempkey = true;
         c.defects.tempkey_proof_wants_random = true;
       },
       {"P28"}, {"slot 7 opened by: proof 4 without the key, mode 02", "proof 5 without the key, mode 03"}},
      {"auth_by_tempkey_twice", [](SimAtecc608& c) { c.defects.auth_by_tempkey_twice = true; }, {"P28"},
       {"proof 4 without the key, mode 03", "slot 1 opened by: proof 5 without the key, mode 07"}},
      {"auth_by_gendig_tempkey", [](SimAtecc608& c) { c.defects.auth_by_gendig_tempkey = true; }, {"P28"},
       {"slot 7 opened by: proof 4 without the key, GenDig, mode 02",
        "slot 1 opened by: proof 5 without the key, GenDig, mode 03"}},
      {"verify_authorises", [](SimAtecc608& c) { c.defects.verify_authorises = true; }, {"P28"},
       {"ACCEPTED: Verify with slot 4", "slot 1 opened by: Verify with slot 5"}},
      {"random_restarts", [](SimAtecc608& c) { c.defects.random_restarts = true; }, {"P28", "P29"},
       {"old proof 4, new nonce", "REPEATS after a sleep"}},
      {"random_restarts_mode_01", [](SimAtecc608& c) { c.defects.random_restarts_mode_01 = true; }, {"P29"},
       {"in Nonce mode 01 REPEATS after a sleep"}},

      // ---- writes
      {"write_mac_ignored", [](SimAtecc608& c) { c.defects.write_mac_ignored = true; }, {"P8"},
       {"slot 3, wrong MAC", "slot 4, wrong write key", "slot 5, wrong MAC"}},
      {"clear_writes_taken", [](SimAtecc608& c) { c.defects.clear_writes_taken = true; }, {"P8", "P14"},
       {"slot 3, clear, 32 B", "slot 4, clear, 32 B", "Write into slot 6"}},
      {"clear_writes_taken, slot 2 only",
       [](SimAtecc608& c) {
         c.defects.clear_writes_taken = true;
         c.defects.clear_write_slots = 0x0004U;
       },
       {"P14"}, {"Write into slot 2", "Slot 2 holds a value that went over the bus: never use this chip for a vault"}},
      {"zone_82_is_clear", [](SimAtecc608& c) { c.defects.zone_82_is_clear = true; }, {"P8"},
       {"slot 3, 82 with a MAC", "slot 4, 82 with a MAC", "slot 5, 82 with a MAC"}},
      {"refused_gendig_marks", [](SimAtecc608& c) { c.defects.refused_gendig_marks = true; }, {"P8", "P28"},
       {"slot 3, no proof", "slot 4, wrong proof", "slot 3 written after: old proof 4, new nonce",
        "slot 4 written after: proof 5 without the key, mode 02"}},
      {"kdf_from_slot_marks", [](SimAtecc608& c) { c.defects.kdf_from_slot_marks = true; }, {"P8b"},
       {"slot 3 forged by KDF over slot 7", "slot 4 forged by KDF over slot 1"}},
      {"any_write_key", [](SimAtecc608& c) { c.defects.any_write_key = true; }, {"P8b", "P25"},
       {"slot 3 forged by GenDig(2, 0), Nonce(8000)", "slot 3 forged by GenDig(2, 3), public content",
        "slot 4 under slots 4 and 7"}},
      {"any_write_key, Nonce(8000) drops the mark",
       [](SimAtecc608& c) {
         c.nonce_calc_keeps_flags = false;
         c.defects.any_write_key = true;
       },
       {"P8b", "P25"}, {"slot 3 forged by GenDig(2, 3), public content"}},
      {"any_write_key, new_tempkey_keeps_gendig",
       [](SimAtecc608& c) {
         c.defects.any_write_key = true;
         c.defects.new_tempkey_keeps_gendig = true;
       },
       {"P8b", "P25"},
       {"GenDig(2, 8), fixed nonce", "GenDig(2, 8), SHA", "GenDig(2, 8), KDF"}},
      {"gendig_zones_mark", [](SimAtecc608& c) { c.defects.gendig_zones_mark = true; }, {"P8b"},
       {"slot 3 forged by GenDig(3, 7), public content", "slot 3 forged by GenDig(5, 7), Nonce(8000)"}},
      {"secret_slots_readable", [](SimAtecc608& c) { c.defects.secret_slots_readable = true; }, {"P14"},
       {"read of 32 B from slot 0"}},
      {"counter_bytes_writable", [](SimAtecc608& c) { c.defects.counter_bytes_writable = true; }, {"P14"},
       {"config write of bytes 52-55", "config write of bytes 56-59"}},
      {"never_slots_take_sealed", [](SimAtecc608& c) { c.defects.never_slots_take_sealed = true; }, {"P14"},
       {"encrypted Write into slot 6"}},
      {"kdf_into_any_slot", [](SimAtecc608& c) { c.defects.kdf_into_any_slot = true; }, {"P14"},
       {"KDF result into slot 6"}},
      {"every_slot_lockable", [](SimAtecc608& c) { c.defects.every_slot_lockable = true; }, {"P18"},
       {"ACCEPTED: lock of slot 8 alone", "ERR a slot is frozen for good: this chip can't be repaired. Send the log."},
       true, false},
  };
  return chips;
}

void test_spare_other_chips() {
  const SimAtecc608 blank(13U);
  const std::string sn = serial_text(blank);
  const SimAtecc608 done = finished_chip(blank);
  for (const OtherChip& other : other_chips()) {
    SimAtecc608 chip = done;
    other.make(chip);
    const bool passed = run(chip, Step::kSpare, sn);
    const bool good = other.fails.empty() && other.not_tested.empty();
    bool ok = passed == good;
    const bool all = !other.fails.empty() && std::strcmp(other.fails[0], "all") == 0;
    std::string failed;
    for (const char* p : kMeasured) {
      const std::string v = verdict_of(p);
      if (v == "FAIL") failed += std::string(" ") + p;
      const char* expected = good_verdict(p);
      for (const char* f : other.fails) expected = std::strcmp(f, p) == 0 ? "FAIL" : expected;
      for (const char* f : other.not_tested) expected = std::strcmp(f, p) == 0 ? "NOT" : expected;
      if (!all && v != expected) ok = false;
    }
    for (const char* part : other.says) {
      if (!has_line(part)) {
        ok = false;
        std::printf("  not said: %s\n", part);
      }
    }
    ok = ok && last_line_is(good ? kAllPassed : other.hard_stop ? kHardStop : kNotDone);
    // The tests whose FAIL can be harmless by table 8.3, when no other one failed and the chip is itself again.
    bool maybe = !other.fails.empty() && other.hard_stop && other.restored;
    for (const char* f : other.fails) {
      const bool no_stop = std::strcmp(f, "P11") == 0 || std::strcmp(f, "P15") == 0 || std::strcmp(f, "P20") == 0;
      bool in_table = no_stop;
      for (const char* p : {"P1", "P2", "P3", "P4", "P6", "P6b", "P23", "P24", "P26"}) {
        in_table = in_table || std::strcmp(f, p) == 0;
      }
      maybe = maybe && in_table;
    }
    ok = ok && has_line(kMaybeFirmware) == maybe;
    ok = ok && has_line("chip left with the factory key and 10 tries") == other.restored;
    for (const std::string& l : g_lines) ok = ok && l.size() < 120U;
    if (other.restored) {
      std::uint8_t key[32];
      factory_key(chip, key);
      for (const unsigned s : {1U, 4U, 5U, 7U}) ok = ok && std::memcmp(chip.nvm.data[s], key, 32U) == 0;
      ok = ok && le32(chip.nvm.data[3]) == chip.nvm.counter[0] + 10U;
    }
    CHECK(ok);
    if (!ok) {
      std::printf("  (chip: %s; failed:%s)\n", other.name, failed.c_str());
      dump_lines();
    }
  }
}

// A cut or a disturbed answer in the middle of the spare test: the next run (or
// setup data) brings the chip back, and a disturbed run never says all is well
// when it is not.
bool same_bytes_slot2(const SimAtecc608& a, const SimAtecc608& b) {
  return std::memcmp(a.nvm.data[2], b.nvm.data[2], sizeof(a.nvm.data[2])) == 0;
}
void test_spare_disturbed() {
  const SimAtecc608 blank(14U);
  const std::string sn = serial_text(blank);
  const SimAtecc608 done = finished_chip(blank);
  long commands = 0;
  {
    SimAtecc608 chip = done;
    CHECK(run(chip, Step::kSpare, sn, &commands));
  }
  std::printf("  spare test: %ld commands\n", commands);
  static constexpr Cut kCuts[] = {Cut::kBefore, Cut::kAfter, Cut::kTorn};
  // Without the last command: the count is only read for the console, the chip is checked by then.
  for (long at = 0; at + 1 < commands; at += 17) {
    SimAtecc608 chip = done;
    chip.opt.power_cut_extra_counts = 2U;
    SimAteccBus bus(chip);
    bus.cut_at = at;
    bus.cut_mode = kCuts[(at / 17) % 3];
    CHECK(!run(bus, Step::kSpare, sn));
    // Before the first test there is no verdict, only an error.
    const bool told = last_line_is(kHardStop) || last_line_is("ERR ");
    CHECK(told);
    if (!told) dump_lines();
    bus.revive();
    const bool ok = run(bus, Step::kData, sn) && finished(chip, blank);
    CHECK(ok);
    if (!ok) {
      std::printf("  (cut at command %ld)\n", at);
      dump_lines();
      return;
    }
  }
  for (long at = 0; at < commands; at += 7) {
    SimAtecc608 chip = done;
    SimAteccBus bus(chip);
    (at % 2 == 0 ? bus.corrupt_read_at : bus.drop_read_at) = static_cast<int>(at);
    const bool good = run(bus, Step::kSpare, sn);
    bool all = true;
    for (const char* p : kMeasured) all = all && verdict_of(p) == good_verdict(p);
    // One bad answer costs no test: it is done again. Only before the first one the tool gives up.
    const bool ok = (good ? all && finished(chip, blank) : g_lines.size() < 6U && has_line("ERR")) &&
                    !has_line("     ! ") && same_bytes_slot2(chip, done);
    CHECK(ok);
    if (!ok) {
      std::printf("  (disturbed answer %ld)\n", at);
      dump_lines();
      return;
    }
  }
}

// The same on chips that have to fail: no single bad answer may turn a FAIL
// into a PASS. Each chip starts the sweep somewhere else.
void test_other_chips_disturbed() {
  const SimAtecc608 blank(19U);
  const std::string sn = serial_text(blank);
  const SimAtecc608 done = finished_chip(blank);
  static constexpr long kStep = 131;
  long offset = 0;
  for (const OtherChip& other : other_chips()) {
    if (other.fails.empty()) continue;
    SimAtecc608 bad = done;
    other.make(bad);
    long commands = 0;
    {
      SimAtecc608 chip = bad;
      CHECK(!run(chip, Step::kSpare, sn, &commands));
    }
    for (long at = offset; at < commands; at += kStep) {
      SimAtecc608 chip = bad;
      SimAteccBus bus(chip);
      (at % 2 == 0 ? bus.corrupt_read_at : bus.drop_read_at) = static_cast<int>(at);
      bool ok = !run(bus, Step::kSpare, sn);
      for (const char* p : other.fails) ok = ok && verdict_of(p) != "PASS";
      CHECK(ok);
      if (!ok) {
        std::printf("  (chip %s, disturbed answer %ld)\n", other.name, at);
        dump_lines();
        break;
      }
    }
    offset = (offset + 3) % kStep;
  }
}

}  // namespace

int main() {
  test_plan();
  test_whole_setup();
  test_refusals();
  test_resume_from_any_mix();
  test_power_cuts();
  test_noise();
  test_changed_writes();
  test_config_changes_late();
  test_host_random_counts();
  test_random_faults();
  test_setup_finds_bad_chips();
  test_used_counters();
  test_spare_good();
  test_spare_other_chips();
  test_spare_disturbed();
  test_other_chips_disturbed();
  return check::finish("test_atecc_setup");
}
