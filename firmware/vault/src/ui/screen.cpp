#include "knd/vault/ui/screen.hpp"

#include "knd/font5x7.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace knd::ui {

namespace {

void copy_cut(char* dst, const char* src) noexcept {
  std::size_t i = 0;
  for (; i < kCols && src[i] != '\0'; ++i) dst[i] = src[i];
  dst[i] = '\0';
}

void draw_char(Framebuffer& fb, std::size_t x0, std::size_t y0, char c, int scale, bool inverse) noexcept {
  const std::uint8_t* g = kFont5x7[(c < 0x20 || c > 0x7E) ? 0 : c - 0x20];
  for (int col = 0; col < 6; ++col) {
    const std::uint8_t bits = col < 5 ? g[col] : 0U;
    for (int row = 0; row < 8; ++row) {
      const bool on = ((bits >> row) & 1U) != 0U;
      for (int sx = 0; sx < scale; ++sx) {
        for (int sy = 0; sy < scale; ++sy) {
          fb.set(x0 + static_cast<std::size_t>(col * scale + sx), y0 + static_cast<std::size_t>(row * scale + sy),
                 on != inverse);
        }
      }
    }
  }
}

void draw_text(Framebuffer& fb, std::size_t x, std::size_t y, const char* t, int scale, bool inverse) noexcept {
  for (; *t != '\0' && x + 6U * static_cast<std::size_t>(scale) <= kWidth; ++t) {
    draw_char(fb, x, y, *t, scale, inverse);
    x += 6U * static_cast<std::size_t>(scale);
  }
}
}  // namespace

void Screen::set_title(const char* t) noexcept { copy_cut(title, t); }

int Screen::add(const char* text) noexcept {
  if (n_lines >= kLines) return -1;
  copy_cut(lines[n_lines], text);
  return n_lines++;
}

int Screen::addf(const char* fmt, ...) noexcept {
  char tmp[48];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);
  return add(tmp);
}

bool Screen::contains(const char* text) const noexcept {
  if (std::strstr(title, text) != nullptr) return true;
  for (std::size_t i = 0; i < n_lines; ++i) {
    if (std::strstr(lines[i], text) != nullptr) return true;
  }
  return false;
}

void Framebuffer::clear() noexcept { std::memset(buf_, 0, sizeof(buf_)); }

void Framebuffer::set(std::size_t x, std::size_t y, bool on) noexcept {
  if (x >= kWidth || y >= kHeight) return;
  const std::size_t col = y;          // panel column 0..127
  const std::size_t row = 63U - x;    // panel row 0..63
  const std::size_t i = (row / 8U) * 128U + col;
  const auto bit = static_cast<std::uint8_t>(1U << (row % 8U));
  buf_[i] = on ? static_cast<std::uint8_t>(buf_[i] | bit) : static_cast<std::uint8_t>(buf_[i] & ~bit);
}

bool Framebuffer::get(std::size_t x, std::size_t y) const noexcept {
  if (x >= kWidth || y >= kHeight) return false;
  const std::size_t row = 63U - x;
  return ((buf_[(row / 8U) * 128U + y] >> (row % 8U)) & 1U) != 0U;
}

void render(const Screen& s, Framebuffer& fb) noexcept {
  fb.clear();
  draw_text(fb, 2, 1, s.title, 1, false);
  for (std::size_t x = 0; x < kWidth; ++x) fb.set(x, 10, true);
  std::size_t y = 13;
  for (std::size_t i = 0; i < s.n_lines; ++i) {
    const bool big = s.big && i < 2U;
    const bool sel = static_cast<int>(i) == s.cursor;
    const std::size_t h = big ? 17U : 9U;
    if (y + h > kHeight - (s.progress != 0xFF ? 5U : 0U)) break;
    if (sel) {
      for (std::size_t yy = y - 1U; yy < y + 8U; ++yy) {
        for (std::size_t x = 0; x < kWidth; ++x) fb.set(x, yy, true);
      }
    }
    draw_text(fb, big ? 2U : 2U, y, s.lines[i], big ? 2 : 1, sel);
    y += h;
  }
  if (s.progress != 0xFF) {
    const std::size_t w = (kWidth - 4U) * (s.progress > 100U ? 100U : s.progress) / 100U;
    for (std::size_t x = 2; x < kWidth - 2U; ++x) {
      fb.set(x, kHeight - 4U, true);
      fb.set(x, kHeight - 1U, true);
    }
    for (std::size_t x = 2; x < 2U + w; ++x) {
      fb.set(x, kHeight - 3U, true);
      fb.set(x, kHeight - 2U, true);
    }
  }
}

}  // namespace knd::ui
