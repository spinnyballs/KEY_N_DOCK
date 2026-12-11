#pragma once
// SSD1306 128x64 I2C OLED module (J_KOLED on the Key's I2C1, J_DOLED on the
// Dock's I2C0, addr 0x3C). The module's own charge pump makes the panel
// voltage, so sleep() turns the charge pump off as well as the display (the
// bring-up plan measures what the module still draws, O3).
//
// Frame format: 1024 bytes, 8 pages x 128 columns, bit 0 = top pixel of the
// page (the same layout as knd::ui::Framebuffer::panel()).
//
// UNTESTED ON SILICON (#6 O2). Init sequence: SSD1306 datasheet §10 and
// Application Note "Software Initialization Flow".

#include <cstddef>
#include <cstdint>

#include "knd/drivers/bus.hpp"

namespace knd::drv {

class Ssd1306 {
 public:
  static constexpr std::uint8_t kAddr = 0x3CU;
  static constexpr std::size_t kFrameBytes = 1024U;
  static constexpr std::uint8_t kCtrlCmd = 0x00U;
  static constexpr std::uint8_t kCtrlData = 0x40U;

  Ssd1306(II2c& bus, std::uint8_t addr = kAddr) noexcept : bus_(bus), addr_(addr) {}

  // Full init; leaves the display ON and cleared. `flip` rotates by 180 deg.
  [[nodiscard]] bool init(bool flip = false) noexcept;
  [[nodiscard]] bool set_on(bool on) noexcept;  // off = 0xAE + charge pump off
  [[nodiscard]] bool set_contrast(std::uint8_t c) noexcept;
  [[nodiscard]] bool show(const std::uint8_t frame[kFrameBytes]) noexcept;
  bool is_on() const noexcept { return on_; }

  // The command list init() sends (exposed for the host test).
  static const std::uint8_t* init_sequence(std::size_t& len, bool flip) noexcept;

 private:
  [[nodiscard]] bool cmds(const std::uint8_t* c, std::size_t n) noexcept;
  II2c& bus_;
  std::uint8_t addr_;
  bool on_ = false;
};

// Minimal landscape text canvas for the Dock (128x64, 5x7 font scaled 1x or
// 2x). The Key draws its own portrait layout (vault/src/ui/screen.cpp).
class TextCanvas {
 public:
  void clear() noexcept;
  // Draws `text` at pixel (x, y), top-left. scale 1 = 6x8 cell, 2 = 12x16.
  void text(std::size_t x, std::size_t y, const char* s, std::size_t scale) noexcept;
  void pixel(std::size_t x, std::size_t y, bool on) noexcept;
  bool get(std::size_t x, std::size_t y) const noexcept;
  const std::uint8_t* frame() const noexcept { return buf_; }

 private:
  std::uint8_t buf_[Ssd1306::kFrameBytes] = {};
};

}  // namespace knd::drv
