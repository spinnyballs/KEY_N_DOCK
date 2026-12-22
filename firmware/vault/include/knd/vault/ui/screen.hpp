#pragma once
// What the Key's OLED shows, as data. The app state machine fills a Screen;
// render() turns it into SSD1306 pixels. Tests check the Screen text and the
// host simulator saves the pixels as PNG.
//
// The 0.96" 128x64 OLED is mounted in portrait (hardware_architecture.md,
// project_spec.md §5.2), so the logical canvas is 64 px wide x 128 px tall:
// 10 characters per line with the 5x7 font, a title row and 12 body lines.

#include <cstddef>
#include <cstdint>

namespace knd::ui {

inline constexpr std::size_t kWidth = 64U;    // logical (portrait)
inline constexpr std::size_t kHeight = 128U;
inline constexpr std::size_t kCols = 10U;     // 6 px per glyph
inline constexpr std::size_t kLines = 12U;    // body lines under the title

// Extra glyphs, usable in any Screen text (drawn from kFontMarks5x7).
inline constexpr char kGlyphSpace = '\x7F';  // a space the reader can see
inline constexpr char kGlyphUp = '\x80';     // the three buttons
inline constexpr char kGlyphEnter = '\x81';
inline constexpr char kGlyphDown = '\x82';

struct Screen {
  char title[kCols + 1U] = {};
  char lines[kLines][kCols + 1U] = {};
  std::uint8_t n_lines = 0;
  std::int8_t cursor = -1;      // highlighted body line, -1 = none
  std::int8_t mark_line = -1;   // body line with one highlighted character, -1 = none
  std::uint8_t mark_col = 0;    // which character of that line
  std::uint8_t progress = 0xFF;  // bottom bar 0..100, 0xFF = no bar
  bool big = false;             // lines 0 and 1 drawn at 2x (codes, PIN dots)

  void clear() noexcept { *this = Screen{}; }
  void set_title(const char* t) noexcept;
  // Appends a line (cut to kCols). Returns its index, or -1 when full.
  int add(const char* text) noexcept;
  // printf-style helper for one line.
  int addf(const char* fmt, ...) noexcept;
  // Finds `text` in the title or any line (tests).
  bool contains(const char* text) const noexcept;
};

// SSD1306 page layout for the physical 128x64 panel: 8 pages x 128 columns,
// one byte = 8 vertical pixels (bit 0 at the top). Portrait logical (x, y)
// maps to panel column y, row (63 - x) so "up" on the Key is the panel's left.
inline constexpr std::size_t kPanelBytes = 128U * 64U / 8U;

class Framebuffer {
 public:
  void clear() noexcept;
  void set(std::size_t x, std::size_t y, bool on) noexcept;  // logical portrait coordinates
  bool get(std::size_t x, std::size_t y) const noexcept;
  const std::uint8_t* panel() const noexcept { return buf_; }

 private:
  std::uint8_t buf_[kPanelBytes] = {};
};

void render(const Screen& s, Framebuffer& fb) noexcept;

}  // namespace knd::ui
