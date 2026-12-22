#pragma once
// A whole simulated Key for App tests: flash, TRNG, battery, ATECC stand-in,
// RTC, IR port, Comms UART, and the App itself. Screens can be saved as PNG
// (the "screen simulator"): set KND_SCREENS=<dir> and call rig.snap("name").
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "knd/vault/app.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "sim_hal.hpp"
#include "sim_io.hpp"

namespace sim {

class SimRtc final : public knd::hal::IRtc {
 public:
  bool now(std::uint64_t& t) noexcept override {
    if (!valid) return false;
    t = utc;
    return true;
  }
  bool set(std::uint64_t t) noexcept override {
    utc = t;
    valid = true;
    return true;
  }
  bool valid = true;
  std::uint64_t utc = 1798761600ULL;  // 2027-01-01
};

class SimIr final : public knd::hal::IIrPort {
 public:
  bool rx_enable(bool on) noexcept override {
    rx = on;
    return true;
  }
  void send(const std::uint8_t* d, std::size_t n) noexcept override { frames.emplace_back(d, d + n); }
  bool rx = false;
  std::vector<std::vector<std::uint8_t>> frames;
};

// ---------------------------------------------------------------- PNG
// Minimal PNG writer (8-bit grey, zlib "stored" blocks): no dependencies.
inline std::uint32_t png_crc(const std::uint8_t* d, std::size_t n, std::uint32_t c = 0xFFFFFFFFU) {
  for (std::size_t i = 0; i < n; ++i) {
    c ^= d[i];
    for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320U & (0U - (c & 1U)));
  }
  return c;
}

inline bool write_png(const char* path, const std::vector<std::uint8_t>& grey, std::uint32_t w, std::uint32_t h) {
  std::vector<std::uint8_t> raw;
  for (std::uint32_t y = 0; y < h; ++y) {
    raw.push_back(0);  // filter: none
    raw.insert(raw.end(), grey.begin() + y * w, grey.begin() + (y + 1) * w);
  }
  std::vector<std::uint8_t> z = {0x78, 0x01};
  std::uint32_t a = 1, b = 0;
  for (auto v : raw) {
    a = (a + v) % 65521U;
    b = (b + a) % 65521U;
  }
  for (std::size_t o = 0; o < raw.size(); o += 65535U) {
    const std::size_t n = raw.size() - o < 65535U ? raw.size() - o : 65535U;
    z.push_back(o + n == raw.size() ? 1 : 0);
    z.push_back(static_cast<std::uint8_t>(n));
    z.push_back(static_cast<std::uint8_t>(n >> 8));
    z.push_back(static_cast<std::uint8_t>(~n));
    z.push_back(static_cast<std::uint8_t>(~n >> 8));
    z.insert(z.end(), raw.begin() + static_cast<long>(o), raw.begin() + static_cast<long>(o + n));
  }
  const std::uint32_t ad = (b << 16) | a;
  for (int s = 24; s >= 0; s -= 8) z.push_back(static_cast<std::uint8_t>(ad >> s));

  std::FILE* f = std::fopen(path, "wb");
  if (f == nullptr) return false;
  const std::uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  std::fwrite(sig, 1, 8, f);
  auto chunk = [&](const char* type, const std::vector<std::uint8_t>& data) {
    std::vector<std::uint8_t> c;
    const auto n = static_cast<std::uint32_t>(data.size());
    for (int s = 24; s >= 0; s -= 8) c.push_back(static_cast<std::uint8_t>(n >> s));
    c.insert(c.end(), type, type + 4);
    c.insert(c.end(), data.begin(), data.end());
    const std::uint32_t crc = ~png_crc(c.data() + 4, c.size() - 4);
    for (int s = 24; s >= 0; s -= 8) c.push_back(static_cast<std::uint8_t>(crc >> s));
    std::fwrite(c.data(), 1, c.size(), f);
  };
  std::vector<std::uint8_t> ihdr;
  for (auto v : {w, h}) {
    for (int s = 24; s >= 0; s -= 8) ihdr.push_back(static_cast<std::uint8_t>(v >> s));
  }
  ihdr.insert(ihdr.end(), {8, 0, 0, 0, 0});  // 8-bit grey, no interlace
  chunk("IHDR", ihdr);
  chunk("IDAT", z);
  chunk("IEND", {});
  std::fclose(f);
  return true;
}

// Saves the portrait screen at `scale` x, lit pixels in OLED white-blue.
inline bool save_screen_png(const knd::ui::Screen& s, const char* path, std::uint32_t scale = 4) {
  knd::ui::Framebuffer fb;
  knd::ui::render(s, fb);
  const std::uint32_t w = knd::ui::kWidth * scale, h = knd::ui::kHeight * scale;
  std::vector<std::uint8_t> g(static_cast<std::size_t>(w) * h, 0);
  for (std::uint32_t y = 0; y < h; ++y) {
    for (std::uint32_t x = 0; x < w; ++x) g[y * w + x] = fb.get(x / scale, y / scale) ? 235 : 18;
  }
  return write_png(path, g, w, h);
}

// ---------------------------------------------------------------- Key rig
struct KeyRig {
  SimFlash flash;
  SimTrng trng;
  SimBattery batt;
  SimBinder binder;
  SimRtc rtc;
  SimIr ir;
  SimGpio gpio;
  SimClock clock;
  SimUart uart{clock, gpio};
  knd::vault::VaultStore store{flash, batt, trng};
  knd::vault::StrikeLog strikes{flash, batt};
  knd::vault::VaultSession session{store, strikes, trng, binder};
  knd::vault::DeviceConfig config{flash, batt};
  knd::vault::CommsLink comms{gpio, uart, clock,
                              {knd::board::kVaultTx, knd::board::kCommsEn, knd::board::kUsbEn, knd::board::kAfUsart1}};
  std::optional<knd::vault::App> app;
  std::uint32_t now = 1000;
  static int& shots() { static int n = 0; return n; }

  explicit KeyRig(std::uint64_t seed = 0) {
    trng.state ^= seed;
    binder.secret[7] = static_cast<std::uint8_t>(seed);
    knd::board::apply_safe_pin_state(gpio);
    gpio.armed = true;
    boot();
  }
  // Power on (or a battery swap): RAM is lost, flash is kept.
  void boot() {
    app.reset();
    flash.reboot();
    binder.reboot();
    session.lock();
    const knd::vault::Status booted = session.begin();
    config.load();
    app.emplace(knd::vault::AppDeps{session, store, config, flash, trng, rtc, ir, comms});
    app->begin(now, booted);
  }
  knd::vault::App& a() { return *app; }
  const knd::ui::Screen& scr() { return app->screen(); }
  bool shows(const char* t) { return scr().contains(t); }
  knd::vault::App::View view() { return app->view(); }

  void press(knd::ui::Btn b, std::uint32_t gap_ms = 200) {
    now += gap_ms;
    app->tick(now);
    app->on_button(b, now);
  }
  void presses(const char* seq) {  // U D E u d e B(ack)
    for (const char* c = seq; *c; ++c) press(btn(*c));
  }
  static knd::ui::Btn btn(char c) {
    using knd::ui::Btn;
    switch (c) {
      case 'U': return Btn::kUp;
      case 'D': return Btn::kDown;
      case 'E': return Btn::kEnter;
      case 'u': return Btn::kUpLong;
      case 'd': return Btn::kDownLong;
      case 'e': return Btn::kEnterLong;
      default: return Btn::kBack;
    }
  }
  // Types `text` on the three-way picker that is on the screen now, like a user
  // would: look which button the character is behind, press it, look again.
  // `set` must be the one the app is asking for. Hold Enter is left to the caller.
  void type_text(knd::ui::TextPicker::Set set, const char* text) {
    using knd::ui::Btn;
    static constexpr Btn kPick[3] = {Btn::kUp, Btn::kEnter, Btn::kDown};
    knd::ui::TextPicker p;  // mirrors one character at a time
    for (const char* c = text; *c; ++c) {
      p.start(set, 1);
      while (p.length() == 0U) {
        int hit = -1;
        for (int g = 0; g < 3; ++g) {
          std::size_t n = 0;
          const char* s = p.group(g, n);
          if (n > 0U && std::memchr(s, *c, n) != nullptr) hit = g;
        }
        if (hit < 0) return;  // not in this set: the caller's check will fail
        (void)p.press(kPick[hit]);
        press(kPick[hit], 100);
      }
    }
  }
  // A name, then hold Enter.
  void type_name(const char* text) {
    type_text(knd::ui::TextPicker::Set::kName, text);
    press(knd::ui::Btn::kEnterLong);
  }
  // A password or username, then hold Enter and SAVE on the check screen.
  void type_checked(knd::ui::TextPicker::Set set, const char* text) {
    type_text(set, text);
    press(knd::ui::Btn::kEnterLong);
    (void)pick("SAVE");
  }
  void advance(std::uint32_t ms, std::uint32_t step = 50) {
    for (std::uint32_t t = 0; t < ms; t += step) {
      now += step;
      app->tick(now);
    }
  }
  // Moves the menu cursor to the line that contains `text` and presses Enter.
  bool pick(const char* text) {
    for (int i = 0; i < 30; ++i) {
      const auto& s = scr();
      if (s.cursor >= 0 && std::strstr(s.lines[s.cursor], text) != nullptr) {
        press(knd::ui::Btn::kEnter);
        return true;
      }
      press(knd::ui::Btn::kDown);
    }
    return false;
  }
  // Writes the current screen to $KND_SCREENS/<name>.png when the variable is set.
  void snap(const char* name) {
    const char* dir = std::getenv("KND_SCREENS");
    if (dir == nullptr || *dir == '\0') return;
    char path[512];
    std::snprintf(path, sizeof(path), "%s/%02d_%s.png", dir, shots()++, name);
    (void)save_screen_png(scr(), path);
  }
};

}  // namespace sim
