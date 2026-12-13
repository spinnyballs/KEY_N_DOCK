#pragma once
// Host simulation of the Dock HAL for unit tests.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "knd/dock/dock_app.hpp"
#include "knd/dock/hal.hpp"

namespace dsim {

// NOR flash: erase sets a 4 KB sector to 0xFF, program ANDs bits in. Can cut
// power at the Nth erase/program, leaving that operation half done.
class SimNor final : public knd::dock::hal::INorFlash {
 public:
  static constexpr std::uint32_t kSize = knd::dock::kDockFlashTop;  // 4 MB (Rev A) or 2 MB (Pico build)
  SimNor() : mem(kSize, 0xFFU) {}

  bool erase_sector(std::uint32_t addr) noexcept override {
    if ((addr % kSectorBytes) != 0U || addr >= kSize || dead) return false;
    if (cut_now()) {
      std::memset(mem.data() + addr, 0xFF, kSectorBytes / 2U);
      return false;
    }
    std::memset(mem.data() + addr, 0xFF, kSectorBytes);
    ++erases;
    return true;
  }
  bool program(std::uint32_t addr, const std::uint8_t* d, std::size_t len) noexcept override {
    if (addr + len > kSize || dead) return false;
    if (cut_now()) {
      for (std::size_t i = 0; i < len / 2U; ++i) mem[addr + i] &= d[i];
      return false;
    }
    for (std::size_t i = 0; i < len; ++i) mem[addr + i] &= d[i];
    ++programs;
    return true;
  }
  void read(std::uint32_t addr, std::uint8_t* out, std::size_t len) noexcept override {
    if (addr + len > kSize) {
      std::printf("SimNor: read out of range\n");
      std::abort();
    }
    std::memcpy(out, mem.data() + addr, len);
  }
  // Power cut after `n` more successful operations (-1 = never).
  void cut_after(long n) { budget = n; dead = false; }
  void power_on() { dead = false; budget = -1; }

  std::vector<std::uint8_t> mem;
  bool dead = false;
  long budget = -1;
  unsigned erases = 0, programs = 0;

 private:
  bool cut_now() {
    if (budget < 0) return false;
    if (budget == 0) {
      dead = true;
      return true;
    }
    --budget;
    return false;
  }
};

class SimSd final : public knd::dock::hal::IFileStore {
 public:
  using R = knd::dock::hal::FsResult;
  bool present = true;
  bool fail_append = false;
  bool corrupt_on_close = false;  // flips a byte as the file is closed (bad card)
  std::size_t capacity = 64U * 1024U * 1024U;
  std::map<std::string, std::vector<std::uint8_t>> files;

  bool card_present() noexcept override { return present; }
  R create(const char* name) noexcept override {
    if (!present) return R::kNoCard;
    if (files.count(name) != 0U) return R::kExists;
    open_ = name;
    files[open_].clear();
    return R::kOk;
  }
  R append(const std::uint8_t* d, std::size_t len) noexcept override {
    if (!present) return R::kNoCard;
    if (fail_append) return R::kIoError;
    auto& f = files[open_];
    if (used() + len > capacity) return R::kFull;
    f.insert(f.end(), d, d + len);
    return R::kOk;
  }
  R close() noexcept override {
    if (corrupt_on_close && !files[open_].empty()) files[open_][100] ^= 0x01U;
    open_.clear();
    return R::kOk;
  }
  void abort_and_remove() noexcept override {
    files.erase(open_);
    open_.clear();
  }
  R remove(const char* name) noexcept override { return files.erase(name) != 0U ? R::kOk : R::kNotFound; }
  R size(const char* name, std::uint32_t& out) noexcept override {
    if (!present) return R::kNoCard;
    auto it = files.find(name);
    if (it == files.end()) return R::kNotFound;
    out = static_cast<std::uint32_t>(it->second.size());
    return R::kOk;
  }
  R read(const char* name, std::uint32_t off, std::uint8_t* out, std::size_t len) noexcept override {
    if (!present) return R::kNoCard;
    auto it = files.find(name);
    if (it == files.end()) return R::kNotFound;
    if (off + len > it->second.size()) return R::kIoError;
    std::memcpy(out, it->second.data() + off, len);
    return R::kOk;
  }
  bool list_next(std::uint32_t& cursor, char name[kMaxName]) noexcept override {
    if (!present) return false;
    std::uint32_t i = 0;
    for (auto& kv : files) {
      if (i++ == cursor) {
        std::snprintf(name, kMaxName, "%s", kv.first.c_str());
        ++cursor;
        return true;
      }
    }
    return false;
  }

 private:
  std::size_t used() const {
    std::size_t n = 0;
    for (auto& kv : files) n += kv.second.size();
    return n;
  }
  std::string open_;
};

class SimRtc final : public knd::dock::hal::IRtc {
 public:
  bool valid = true;
  std::uint64_t t = 1796000000ULL;
  bool now(std::uint64_t& out) noexcept override {
    out = t;
    return valid;
  }
  bool set(std::uint64_t v) noexcept override {
    t = v;
    valid = true;
    ++sets;
    return true;
  }
  unsigned sets = 0;
};

class SimUsb final : public knd::dock::hal::IUsbSerial {
 public:
  std::vector<std::string> lines;
  void write_line(const char* l) noexcept override { lines.emplace_back(l); }
  std::string last() const { return lines.empty() ? std::string() : lines.back(); }
};

class SimTx final : public knd::dock::hal::IIrTx {
 public:
  std::vector<std::vector<std::uint8_t>> frames;
  void send(const std::uint8_t* d, std::size_t len) noexcept override { frames.emplace_back(d, d + len); }
};

class SimDisplay final : public knd::dock::hal::IDisplay {
 public:
  std::string l1, l2;
  void show(const char* a, const char* b) noexcept override {
    l1 = a;
    l2 = b;
  }
};

struct Rig {
  SimNor nor;
  SimSd sd;
  SimRtc rtc;
  SimTx tx;
  SimDisplay disp;
  SimUsb usb;
  knd::dock::DraftLayoutV0 layout;
  std::optional<knd::dock::DockApp> app;
  std::uint32_t now = 1000;
  bool ir_tuning = true;  // bench image; tuning_over_usb() also checks it off

  Rig() { reboot(); }
  // Power cycle: RAM state is lost, flash and the microSD card are kept.
  void reboot() {
    nor.power_on();
    app.reset();
    app.emplace(knd::dock::DockDeps{nor, sd, rtc, tx, disp, usb, layout, ir_tuning});
    app->begin(now);
  }

  void feed(const std::uint8_t* d, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) app->on_ir_byte(d[i], now);
  }
  void feed(const std::vector<std::uint8_t>& v) { feed(v.data(), v.size()); }
  void advance(std::uint32_t ms) {
    now += ms;
    app->tick(now);
  }
};

}  // namespace dsim
