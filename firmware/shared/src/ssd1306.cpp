#include "knd/drivers/ssd1306.hpp"

#include "knd/font5x7.hpp"

namespace knd::drv {
namespace {
// Fundamental + hardware config for a 128x64 module with internal charge pump.
constexpr std::uint8_t kInit[] = {
    0xAE,        // display off
    0xD5, 0x80,  // clock divide / oscillator
    0xA8, 0x3F,  // multiplex 64
    0xD3, 0x00,  // display offset 0
    0x40,        // start line 0
    0x8D, 0x14,  // charge pump on
    0x20, 0x00,  // horizontal addressing mode
    0xA1,        // segment remap (col 127 = SEG0)   [flip: 0xA0]
    0xC8,        // COM scan descending              [flip: 0xC0]
    0xDA, 0x12,  // COM pins: alternative, no remap (128x64)
    0x81, 0x7F,  // contrast
    0xD9, 0xF1,  // pre-charge (internal charge pump)
    0xDB, 0x40,  // VCOMH deselect
    0xA4,        // RAM content shown
    0xA6,        // normal (not inverted)
    0x2E,        // scrolling off
};
constexpr std::size_t kSegIdx = 12U;
constexpr std::size_t kComIdx = 13U;
}  // namespace

const std::uint8_t* Ssd1306::init_sequence(std::size_t& len, bool flip) noexcept {
  static std::uint8_t seq[sizeof(kInit)];
  for (std::size_t i = 0; i < sizeof(kInit); ++i) seq[i] = kInit[i];
  if (flip) {
    seq[kSegIdx] = 0xA0;
    seq[kComIdx] = 0xC0;
  }
  len = sizeof(kInit);
  return seq;
}

bool Ssd1306::cmds(const std::uint8_t* c, std::size_t n) noexcept {
  // One command per transfer keeps every write short and NACK-safe.
  for (std::size_t i = 0; i < n; ++i) {
    if (!bus_.write_reg8(addr_, kCtrlCmd, c[i])) return false;
  }
  return true;
}

bool Ssd1306::init(bool flip) noexcept {
  std::size_t n = 0;
  const std::uint8_t* seq = init_sequence(n, flip);
  if (!cmds(seq, n)) return false;
  static const std::uint8_t kBlank[kFrameBytes] = {};
  if (!show(kBlank)) return false;
  return set_on(true);
}

bool Ssd1306::set_on(bool on) noexcept {
  const std::uint8_t on_seq[] = {0x8D, 0x14, 0xAF};
  const std::uint8_t off_seq[] = {0xAE, 0x8D, 0x10};
  const bool ok = on ? cmds(on_seq, sizeof(on_seq)) : cmds(off_seq, sizeof(off_seq));
  if (ok) on_ = on;
  return ok;
}

bool Ssd1306::set_contrast(std::uint8_t c) noexcept {
  const std::uint8_t seq[] = {0x81, c};
  return cmds(seq, sizeof(seq));
}

bool Ssd1306::show(const std::uint8_t frame[kFrameBytes]) noexcept {
  const std::uint8_t window[] = {0x21, 0x00, 0x7F, 0x22, 0x00, 0x07};  // columns 0..127, pages 0..7
  if (!cmds(window, sizeof(window))) return false;
  for (std::size_t page = 0; page < 8U; ++page) {
    if (!bus_.write_reg(addr_, kCtrlData, frame + page * 128U, 128U)) return false;
  }
  return true;
}

// ------------------------------------------------------------------ TextCanvas
void TextCanvas::clear() noexcept {
  for (auto& b : buf_) b = 0;
}

void TextCanvas::pixel(std::size_t x, std::size_t y, bool on) noexcept {
  if (x >= 128U || y >= 64U) return;
  const std::size_t i = (y / 8U) * 128U + x;
  const auto bit = static_cast<std::uint8_t>(1U << (y % 8U));
  buf_[i] = on ? static_cast<std::uint8_t>(buf_[i] | bit) : static_cast<std::uint8_t>(buf_[i] & ~bit);
}

bool TextCanvas::get(std::size_t x, std::size_t y) const noexcept {
  if (x >= 128U || y >= 64U) return false;
  return ((buf_[(y / 8U) * 128U + x] >> (y % 8U)) & 1U) != 0U;
}

void TextCanvas::text(std::size_t x, std::size_t y, const char* s, std::size_t scale) noexcept {
  if (s == nullptr || scale == 0U) return;
  for (; *s != '\0'; ++s) {
    const auto c = static_cast<unsigned char>(*s);
    const std::uint8_t* g = kFont5x7[(c < 0x20U || c > 0x7EU) ? 0U : c - 0x20U];
    for (std::size_t col = 0; col < 5U; ++col) {
      for (std::size_t row = 0; row < 7U; ++row) {
        if (((g[col] >> row) & 1U) == 0U) continue;
        for (std::size_t dx = 0; dx < scale; ++dx) {
          for (std::size_t dy = 0; dy < scale; ++dy) pixel(x + col * scale + dx, y + row * scale + dy, true);
        }
      }
    }
    x += 6U * scale;
    if (x >= 128U) return;
  }
}

}  // namespace knd::drv
