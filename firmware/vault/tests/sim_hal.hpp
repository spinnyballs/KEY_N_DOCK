#pragma once
// Host simulation of the Vault HAL for unit tests.
// SimFlash enforces STM32L4 programming rules and can inject a power cut after
// N flash operations (erase or program), leaving the operation in flight torn.

#include <cstdint>
#include <cstdio>
#include <cstring>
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

class SimBinder final : public knd::hal::IHardwareBinder {
 public:
  bool bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept override {
    ++calls;
    if (fail) return false;
    knd::crypto::hmac_sha256(secret, sizeof(secret), in, 32, out);
    return true;
  }
  std::uint8_t secret[32] = {0x5E, 0xC2, 0xE7};  // stands in for the ATECC608B slot key
  bool fail = false;
  int calls = 0;
};

}  // namespace sim
