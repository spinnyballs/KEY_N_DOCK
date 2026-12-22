#pragma once
// Host simulation of the Vault HAL for unit tests.
// SimFlash enforces STM32L4 programming rules and can inject a power cut after
// N flash operations (erase or program), leaving the operation in flight torn.

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <vector>

#include "knd/hw_config.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/hal.hpp"

namespace sim {

class SimFlash final : public knd::hal::IFlash {
 public:
  static constexpr std::uint32_t kBase = knd::hw::kFlashBaseAddr;
  static constexpr std::uint32_t kPage = knd::hw::kFlashPageBytes;
  static constexpr std::uint32_t kSize = knd::hw::kFlashTotalBytes;

  SimFlash() : mem(kSize, 0xFFU) {}

  void read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept override {
    if (addr < kBase || addr + len > kBase + kSize) {
      std::printf("SimFlash: read out of range 0x%08x\n", addr);
      std::abort();
    }
    std::memcpy(out, mem.data() + (addr - kBase), len);
  }

  bool erase_page(std::uint32_t page) noexcept override {
    if (page >= kSize / kPage || dead) return false;
    if (tick_or_cut([&] {
      // A torn erase leaves the first half erased, second half untouched.
      std::memset(mem.data() + page * kPage, 0xFF, kPage / 2);
    })) return false;
    std::memset(mem.data() + page * kPage, 0xFF, kPage);
    ++erase_count[page];
    return true;
  }

  bool program_dword(std::uint32_t addr, std::uint64_t value) noexcept override {
    if ((addr & 7U) != 0U || addr < kBase || addr + 8 > kBase + kSize || dead) return false;
    std::uint8_t* p = mem.data() + (addr - kBase);
    std::uint64_t cur;
    std::memcpy(&cur, p, 8);
    if (cur != ~0ULL && value != 0ULL) {
      ++prog_errors;  // STM32L4 PROGERR: overwrite of a non-erased double-word
      return false;
    }
    if (tick_or_cut([&] {
      // A torn program leaves the double-word with only some bytes written.
      std::uint8_t v[8];
      std::memcpy(v, &value, 8);
      for (int i = 0; i < 4; ++i) p[i] &= v[i];
    })) return false;
    std::memcpy(p, &value, 8);
    return true;
  }

  // Power cut fires when the (ops_until_cut)th next operation starts. <0 = never.
  // After the cut the flash is "dead": every later erase/program fails without
  // touching memory, until reboot() — i.e. the MCU lost power.
  long ops_until_cut = -1;
  bool dead = false;
  void reboot() { dead = false; ops_until_cut = -1; }
  long ops = 0;
  int prog_errors = 0;
  std::vector<std::uint8_t> mem;
  std::uint32_t erase_count[kSize / 2048] = {};

  std::uint8_t* at(std::uint32_t addr) { return mem.data() + (addr - kBase); }

 private:
  template <typename Torn>
  bool tick_or_cut(Torn torn) noexcept {
    ++ops;
    if (ops_until_cut == 0) {
      torn();
      ops_until_cut = -1;
      dead = true;
      return true;
    }
    if (ops_until_cut > 0) --ops_until_cut;
    return false;
  }
};

class SimTrng final : public knd::hal::ITrng {
 public:
  bool fill(std::uint8_t* out, std::size_t len) noexcept override {
    if (fail || (fail_in > 0 && --fail_in == 0)) return false;
    for (std::size_t i = 0; i < len; ++i) {
      state ^= state << 13; state ^= state >> 7; state ^= state << 17;  // xorshift64 (test only!)
      out[i] = static_cast<std::uint8_t>(state >> 24);
    }
    return true;
  }
  std::uint64_t state = 0x9E3779B97F4A7C15ULL;
  bool fail = false;
  int fail_in = 0;  // n > 0: the n-th call from now fails, once
};

class SimBattery final : public knd::hal::IBattery {
 public:
  std::uint16_t aaa_millivolts() noexcept override { return mv; }
  std::uint16_t mv = 1300;
};

// The ATECC608B with its PIN try limit, as IHardwareBinder describes it: a
// use counter, a match value (a multiple of 32) that bind() stops at, and an
// owner whose root is needed to move the match. As it comes: set up, owned by
// nobody, 10 tries.
//
// Faults. Every bus command that matters is one "step": the change of the
// count, the match or the owner, and one per read-only call. The step number
// steps_until_fault goes wrong: with fault_after it happened and only the
// answer is lost, otherwise it didn't happen. What follows depends on `fault`:
//   kGlitch    the next steps work again
//   kSilent    the chip says nothing more (no_answer stays set)
//   kPowerCut  the Key lost power: nothing works until reboot(), and the
//              flash in `power` dies with it. The other way round too: once
//              that flash is dead, so is the chip.
class SimBinder final : public knd::hal::IHardwareBinder {
 public:
  using SeStatus = knd::hal::SeStatus;
  using Root = std::array<std::uint8_t, 32>;
  enum class Fault : std::uint8_t { kGlitch, kSilent, kPowerCut };
  static constexpr std::uint32_t kWindow = knd::hal::kSeTryWindow;
  static constexpr std::uint32_t kMatchMax = 2097120U;

  bool bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept override {
    ++calls;
    if (fail || !alive() || !set_up || count >= match) return false;
    if (!step([&] { ++count; })) return false;
    knd::crypto::hmac_sha256(secret, sizeof(secret), in, 32, out);
    ++answers;
    return true;
  }
  bool tries_left(std::uint32_t& n) noexcept override {
    if (!alive() || !step([] {})) return false;
    n = tries();
    return true;
  }
  SeStatus settle() noexcept override {
    if (!alive() || !step([] {})) return SeStatus::kNoAnswer;
    if (tries() <= kWindow) return SeStatus::kOk;
    return step([&] { count = match - kWindow; }) ? SeStatus::kOk : SeStatus::kNoAnswer;
  }
  SeStatus check_setup() noexcept override {
    if (!alive() || !step([] {})) return SeStatus::kNoAnswer;
    return set_up ? SeStatus::kOk : SeStatus::kNotConfigured;
  }
  bool serial_number(std::uint8_t sn[9]) noexcept override {
    if (!alive() || !step([] {})) return false;
    std::memcpy(sn, serial.data(), serial.size());
    return true;
  }
  SeStatus refill(const std::uint8_t* root) noexcept override {
    if (!alive()) return SeStatus::kNoAnswer;
    if (!set_up) return SeStatus::kNotConfigured;
    const std::uint32_t m = (count + kWindow + 31U) & ~31U;
    if (m > kMatchMax) return SeStatus::kWornOut;
    if (!owned_by(root)) return step([] {}) ? SeStatus::kRefused : SeStatus::kNoAnswer;
    // Match first, then the count: a cut in between leaves up to 41 tries.
    if (!step([&] { match = m; })) return SeStatus::kNoAnswer;
    if (!step([&] { count = m - kWindow; })) return SeStatus::kNoAnswer;
    ++refills;
    return SeStatus::kOk;
  }
  SeStatus adopt(const std::uint8_t root[32]) noexcept override { return change_owner(nullptr, root); }
  SeStatus release(const std::uint8_t root[32]) noexcept override { return change_owner(root, nullptr); }

  // ---- state and helpers for tests
  std::uint32_t tries() const { return match > count ? match - count : 0U; }
  bool owned_by(const std::uint8_t* root) const {
    if (root == nullptr) return !owner.has_value();
    return owner.has_value() && std::memcmp(owner->data(), root, 32) == 0;
  }
  void reboot() {
    dead = false;
    steps_until_fault = -1;
  }

  std::uint8_t secret[32] = {0x5E, 0xC2, 0xE7};  // stands in for the ATECC608B slot key
  std::array<std::uint8_t, 9> serial = {0x01, 0x23, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0xEE};
  bool fail = false;       // bind() fails without using a try; the rest of the chip works
  int calls = 0;           // bind() calls
  std::uint32_t answers = 0;  // bind() answers: what an attacker is after
  std::uint32_t refills = 0;  // refills that went all the way
  std::uint32_t count = 22;
  std::uint32_t match = 32;
  std::optional<Root> owner;  // empty: the factory key
  bool set_up = true;         // false: bring-up E4 not done
  bool no_answer = false;     // no chip, or a dead one

  long steps_until_fault = -1;  // < 0 = never
  bool fault_after = false;
  Fault fault = Fault::kGlitch;
  SimFlash* power = nullptr;
  bool dead = false;
  long steps = 0;

 private:
  bool alive() const { return !no_answer && !dead && (power == nullptr || !power->dead); }
  SeStatus change_owner(const std::uint8_t* from, const std::uint8_t* to) noexcept {
    if (!alive()) return SeStatus::kNoAnswer;
    if (!set_up) return SeStatus::kNotConfigured;
    if (owned_by(from)) {
      const bool ok = step([&] {
        owner.reset();
        if (to != nullptr) std::memcpy(owner.emplace().data(), to, 32);
      });
      if (!ok) return SeStatus::kNoAnswer;
    }
    return refill(to);  // refused unless the change went through, now or earlier
  }
  template <typename Apply>
  bool step(Apply apply) noexcept {
    ++steps;
    if (steps_until_fault == 0) {
      steps_until_fault = -1;
      if (fault_after) apply();
      if (fault == Fault::kSilent) no_answer = true;
      if (fault == Fault::kPowerCut) {
        dead = true;
        if (power != nullptr) {
          power->dead = true;
          power->ops_until_cut = -1;
        }
      }
      return false;
    }
    if (steps_until_fault > 0) --steps_until_fault;
    apply();
    return true;
  }
};

}  // namespace sim
