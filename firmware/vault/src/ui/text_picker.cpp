#include "knd/vault/ui/text_picker.hpp"

#include <cstdio>
#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::ui {

namespace {

struct Chars {
  const char* c;
  std::size_t n;
};

constexpr char kNameChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .-_@";
constexpr char kBase32Chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
// The symbols are in two blocks: the ones passwords use most, then the others.
constexpr char kTextChars[] =
    "abcdefghijklmnopqrstuvwxyz"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "0123456789"
    ".-_@!?#$%&*+=/, "
    "()[]{}<>:;'\"\\|~^`";
constexpr std::size_t kUpperAt = 26U;   // where the blocks of kTextChars start
constexpr std::size_t kDigitAt = 52U;
constexpr std::size_t kCommonAt = 62U;
constexpr std::size_t kOtherAt = 78U;
constexpr std::size_t kTextCount = sizeof(kTextChars) - 1U;
static_assert(sizeof(kNameChars) - 1U == 41U, "kName set");
static_assert(sizeof(kBase32Chars) - 1U == 32U, "kBase32 set");
static_assert(kTextCount == 95U, "kText is every printable character");
static_assert(kTextChars[kUpperAt] == 'A' && kTextChars[kDigitAt] == '0' && kTextChars[kCommonAt] == '.' &&
                  kTextChars[kOtherAt] == '(',
              "blocks of kText");

Chars chars_of(TextPicker::Set s) noexcept {
  switch (s) {
    case TextPicker::Set::kName: return {kNameChars, sizeof(kNameChars) - 1U};
    case TextPicker::Set::kText: return {kTextChars, kTextCount};
    case TextPicker::Set::kBase32: return {kBase32Chars, sizeof(kBase32Chars) - 1U};
  }
  return {kNameChars, 0U};
}

// A space at the end of a password would not show, and '_' is a character.
char shown(char c) noexcept { return c == ' ' ? kGlyphSpace : c; }

// Screen lines of draw().
constexpr std::size_t kTextLines = 3U;
constexpr std::size_t kGroupLine = kTextLines + 1U;  // one blank line between
constexpr std::size_t kGroupChars = kCols - 1U;      // per line: the button glyph or an indent comes first
constexpr std::size_t kHintLine = kGroupLine + 3U * 2U;
static_assert(kHintLine + 2U == kLines, "the picker fills the screen");
constexpr std::size_t kMarkHintLine = kLines - 3U;
static_assert((TextPicker::kMaxLen + 7U) / 8U <= kMarkHintLine, "the whole text fits while marking");

}  // namespace

std::size_t show_chars(const char* text, std::size_t n, char out[kCols + 1U]) noexcept {
  std::size_t i = 0;
  for (; i < n && i < kCols && text[i] != '\0'; ++i) out[i] = shown(text[i]);
  out[i] = '\0';
  return i;
}

void TextPicker::start(Set set, std::size_t max_len, const char* initial) noexcept {
  const Chars all = chars_of(set);
  const std::size_t max = max_len > kMaxLen ? kMaxLen : max_len;
  // `initial` may point into text_, so take the copy before the wipe.
  char keep[kMaxLen] = {};
  std::size_t n = 0;
  for (; initial != nullptr && *initial != '\0' && n < max; ++initial) {
    if (std::memchr(all.c, *initial, all.n) != nullptr) keep[n++] = *initial;
  }
  wipe();
  set_ = set;
  max_ = max;
  n_ = n;
  at_ = n;
  std::memcpy(text_, keep, n);
  knd::crypto::wipe(keep, sizeof(keep));
  restart();
}

void TextPicker::start_fix() noexcept {
  restart();
  marking_ = n_ > 0U;
  at_ = marking_ && n_ >= max_ ? n_ - 1U : n_;
}

void TextPicker::wipe() noexcept {
  knd::crypto::wipe(text_, sizeof(text_));
  n_ = 0;
  at_ = 0;
  marking_ = false;
  restart();  // a half-picked character is a hint too
}

void TextPicker::restart() noexcept {
  lo_ = 0;
  hi_ = max_ == 0U ? 0U : chars_of(set_).n;
}

bool TextPicker::mid_choice() const noexcept { return hi_ != 0U && hi_ - lo_ != chars_of(set_).n; }

void TextPicker::split(std::size_t& a, std::size_t& b) const noexcept {
  if (set_ == Set::kText && hi_ == kTextCount && lo_ == 0U) {
    a = kUpperAt;
    b = kDigitAt;
    return;
  }
  if (set_ == Set::kText && hi_ == kTextCount && lo_ == kDigitAt) {
    a = kCommonAt;
    b = kOtherAt;
    return;
  }
  const std::size_t n = hi_ - lo_;  // the first groups take what does not divide by three
  a = lo_ + (n + 2U) / 3U;
  b = a + (n + 1U) / 3U;
}

const char* TextPicker::group(int button, std::size_t& n) const noexcept {
  std::size_t a = 0;
  std::size_t b = 0;
  split(a, b);
  std::size_t from = lo_;
  n = 0;
  switch (marking_ ? -1 : button) {
    case 0: n = a - lo_; break;
    case 1: from = a; n = b - a; break;
    case 2: from = b; n = hi_ - b; break;
    default: break;
  }
  return chars_of(set_).c + from;
}

void TextPicker::pick(int button) noexcept {
  if (n_ >= max_) return;
  std::size_t n = 0;
  const char* g = group(button, n);
  if (n == 0U) return;
  if (n == 1U) {
    std::memmove(text_ + at_ + 1U, text_ + at_, n_ - at_);
    text_[at_++] = *g;
    ++n_;  // text_[n_] is still 0: start() and erase() leave zeros behind the text
    restart();
    return;
  }
  lo_ = static_cast<std::size_t>(g - chars_of(set_).c);
  hi_ = lo_ + n;
}

void TextPicker::erase(std::size_t i) noexcept {
  std::memmove(text_ + i, text_ + i + 1U, n_ - i);  // with the 0 behind the text: no old character stays there
  --n_;
}

TextPicker::Event TextPicker::mark(Btn b) noexcept {
  const std::size_t last = n_ < max_ ? n_ : n_ - 1U;  // there is text while marking
  const std::size_t row = per_line();
  switch (b) {
    case Btn::kUp: at_ = at_ == 0U ? last : at_ - 1U; break;
    case Btn::kDown: at_ = at_ == last ? 0U : at_ + 1U; break;
    case Btn::kUpLong: at_ = at_ > row ? at_ - row : 0U; break;
    case Btn::kDownLong: at_ = last - at_ > row ? at_ + row : last; break;
    case Btn::kEnter:
      if (at_ < n_) erase(at_);
      marking_ = false;
      break;
    case Btn::kEnterLong:
    case Btn::kBack: return Event::kDone;
  }
  return Event::kNone;
}

TextPicker::Event TextPicker::press(Btn b) noexcept {
  if (marking_) return mark(b);
  switch (b) {
    case Btn::kUp:
    case Btn::kUpLong: pick(0); break;
    case Btn::kEnter: pick(1); break;
    case Btn::kDown:
    case Btn::kDownLong: pick(2); break;
    case Btn::kEnterLong:
      if (mid_choice()) {
        pick(1);
      } else if (n_ > 0U) {
        return Event::kDone;
      }
      break;
    case Btn::kBack:
      if (mid_choice()) {
        restart();
      } else if (at_ > 0U) {
        erase(--at_);
      } else {
        return n_ == 0U ? Event::kLeave : Event::kDone;  // text behind the caret is not lost
      }
      break;
  }
  return Event::kNone;
}

void TextPicker::draw(Screen& s, const char* name) const noexcept {
  s.clear();
  char title[24];
  std::snprintf(title, sizeof(title), "%.4s %u/%u", name != nullptr ? name : "", static_cast<unsigned>(n_),
                static_cast<unsigned>(max_));
  s.set_title(title);
  s.n_lines = kLines;

  // The text, with '_' at the caret or, while marking, behind the text. A full
  // text has no '_' at its end, but in the middle it still shows where Back
  // deletes. Typing has three rows; the caret is in the last one, or higher
  // when the text starts there. Whole lines scroll away, so a character stays
  // in its column. 2FA keys are in blocks of four, as websites print them. The
  // characters go straight into the Screen: no copy of a secret on the stack.
  const bool blocks = set_ == Set::kBase32;
  const std::size_t width = per_line();
  const std::size_t caret = marking_ ? n_ : at_;
  const std::size_t cells = n_ + (caret < n_ || n_ < max_ ? 1U : 0U);
  const std::size_t rows = ((caret < cells ? caret + 1U : cells) + width - 1U) / width;  // down to the caret
  const std::size_t skip = !marking_ && rows > kTextLines ? (rows - kTextLines) * width : 0U;
  const std::size_t end = skip + (marking_ ? kMarkHintLine : kTextLines) * width;
  for (std::size_t i = skip; i < cells && i < end; ++i) {
    const std::size_t k = (i - skip) % width;
    const std::size_t row = (i - skip) / width;
    const std::size_t col = k + (blocks ? k / 4U : 0U);
    s.lines[row][col] = i == caret ? '_' : shown(text_[i < caret ? i : i - 1U]);
    if (blocks && k == 4U) s.lines[row][4] = ' ';
    if (marking_ && i == at_) {
      s.mark_line = static_cast<std::int8_t>(row);
      s.mark_col = static_cast<std::uint8_t>(col);
    }
  }

  static constexpr char kHold[] = {'H', 'O', 'L', 'D', ' ', kGlyphEnter, ':', ' ', 'O', 'K', '\0'};
  static_assert(sizeof(kHold) == kCols + 1U, "the hint fills one line");
  if (marking_) {
    static constexpr char kMove[] = {kGlyphUp, kGlyphDown, ' ', 'M', 'O', 'V', 'E', '\0'};
    static constexpr char kType[] = {kGlyphEnter, ' ', 'T', 'Y', 'P', 'E', '\0'};
    std::memcpy(s.lines[kMarkHintLine], kMove, sizeof(kMove));
    std::memcpy(s.lines[kMarkHintLine + 1U], kType, sizeof(kType));
    std::memcpy(s.lines[kMarkHintLine + 2U], kHold, sizeof(kHold));
    return;
  }

  static constexpr char kButton[3] = {kGlyphUp, kGlyphEnter, kGlyphDown};
  // Only the first choice of kText has groups too big for two lines.
  static constexpr const char* kSummary[3] = {"a-z", "A-Z", "0-9 !@#.."};
  const bool full = n_ >= max_;
  if (full) std::memcpy(s.lines[kGroupLine], "FULL", 5U);
  for (int button = 0; button < 3 && !full; ++button) {
    std::size_t n = 0;
    const char* g = group(button, n);
    if (n == 0U) continue;  // nothing to pick: no button either
    char* line = s.lines[kGroupLine + 2U * static_cast<std::size_t>(button)];
    char* next = s.lines[kGroupLine + 2U * static_cast<std::size_t>(button) + 1U];
    line[0] = kButton[button];
    if (n > 2U * kGroupChars) {
      std::memcpy(line + 1, kSummary[button], std::strlen(kSummary[button]));
      continue;
    }
    for (std::size_t i = 0; i < n; ++i) {
      if (i < kGroupChars) {
        line[1U + i] = shown(g[i]);
      } else {
        next[0] = ' ';
        next[1U + i - kGroupChars] = shown(g[i]);
      }
    }
  }

  std::memcpy(s.lines[kHintLine], kHold, sizeof(kHold));
  const char* back = mid_choice() ? "U+D: UNDO" : (at_ == 0U ? "U+D: BACK" : "U+D: DEL");
  std::memcpy(s.lines[kHintLine + 1U], back, std::strlen(back));
}

}  // namespace knd::ui
