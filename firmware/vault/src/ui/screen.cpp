#include "knd/vault/ui/screen.hpp"

#include "knd/font5x7.hpp"
#include "knd/vault/crypto.hpp"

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

const std::uint8_t* glyph(char c) noexcept {
  // Unsigned first: char is signed on x86 and unsigned on ARM, and the marks
  // from 0x80 up would be negative on one of them.
  const auto u = static_cast<unsigned char>(c);
  constexpr auto kFirstMark = static_cast<unsigned char>(kGlyphSpace);
  constexpr auto kLastMark = static_cast<unsigned char>(kGlyphDown);
  static_assert(kLastMark - kFirstMark + 1U == sizeof(kFontMarks5x7) / sizeof(kFontMarks5x7[0]), "one glyph per mark");
  if (u >= kFirstMark && u <= kLastMark) return kFontMarks5x7[u - kFirstMark];
  return kFont5x7[(u < 0x20U || u > 0x7EU) ? 0U : u - 0x20U];
}

void draw_char(Framebuffer& fb, std::size_t x0, std::size_t y0, char c, int scale, bool inverse) noexcept {
  const std::uint8_t* g = glyph(c);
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

constexpr std::size_t kNoMark = kCols;

// Character number `mark` is drawn the other way round.
void draw_text(Framebuffer& fb, std::size_t x, std::size_t y, const char* t, int scale, bool inverse,
               std::size_t mark = kNoMark) noexcept {
  const std::size_t w = 6U * static_cast<std::size_t>(scale);
  const std::size_t h = 8U * static_cast<std::size_t>(scale);
  for (std::size_t i = 0; t[i] != '\0' && x + w <= kWidth; ++i, x += w) {
    draw_char(fb, x, y, t[i], scale, inverse != (i == mark));
    if (i != mark) continue;
    // One pixel more to the left and above, where glyphs would touch the edge.
    for (std::size_t d = 0; d <= w; ++d) fb.set(x - 1U + d, y - 1U, !inverse);
    for (std::size_t d = 0; d < h; ++d) fb.set(x - 1U, y + d, !inverse);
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
  const int line = add(tmp);
  knd::crypto::wipe(tmp, sizeof(tmp));  // may be a piece of a 2FA key or a username
  return line;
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
    draw_text(fb, 2U, y, s.lines[i], big ? 2 : 1, sel, static_cast<int>(i) == s.mark_line ? s.mark_col : kNoMark);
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
