#pragma once
// Typing text with three buttons. The characters still possible are shown in
// three groups; Up keeps the first group, Enter the second, Down the third,
// until one character is left and is added. 3 or 4 presses for a letter of a
// name or a 2FA key, 4 or 5 for any printable character.
//
//   Up / Enter / Down     pick a group (a slow press counts the same)
//   hold Enter            done; in the middle of a choice it is only a slow
//                         press, so it cannot end the text by accident
//   Up + Down (Back)      start this character over; between characters,
//                         delete the one before the caret; with none there,
//                         leave (what is behind the caret is kept)
//
// start_fix() repairs a mistake early in the text without deleting all that
// follows. The user first marks a place:
//
//   Up / Down             one character back / on, round the ends
//   hold Up / hold Down   one screen row back / on, not past the ends
//   Enter                 remove the marked character and type in its place;
//                         on the empty cell after the text, go on typing there
//   hold Enter, Back      done, nothing changed
//
// From then on it is normal typing, with the caret at that place.
//
// The groups are equal thirds of the set, except in kText: there the first
// choice is a-z, A-Z or the rest, and the rest is digits, common symbols (and
// space) or the other symbols.
//
// It replaces the two-way SplitPicker of project_spec.md §5.2: about a third
// fewer presses, and one way to type everywhere.

#include <cstddef>
#include <cstdint>

#include "knd/vault/ui/input.hpp"
#include "knd/vault/ui/screen.hpp"

namespace knd::ui {

class TextPicker {
 public:
  enum class Set : std::uint8_t {
    kName,    // A-Z 0-9 space . - _ @   (entry names)
    kText,    // all 95 printable ASCII characters (passwords, usernames)
    kBase32,  // A-Z 2-7                 (2FA keys)
  };
  enum class Event : std::uint8_t { kNone, kDone, kLeave };
  static constexpr std::size_t kMaxLen = 64U;

  TextPicker() noexcept = default;
  ~TextPicker() { wipe(); }
  TextPicker(const TextPicker&) = delete;
  TextPicker& operator=(const TextPicker&) = delete;

  // `max_len` is cut to kMaxLen. `initial` (may be null) is the text to start
  // with; characters that are not in the set are left out.
  void start(Set set, std::size_t max_len, const char* initial = nullptr) noexcept;
  // Marks a place in the present text, see above. A half-picked character is
  // dropped. With no text there is nothing to mark: normal typing goes on.
  void start_fix() noexcept;
  // kDone: hold Enter between characters with at least one character, leaving
  // the marking, or Back with the caret before all of the text. kLeave: Back
  // with no text and nothing half-picked.
  // The text, the caret and the mark are kept in both cases, until start(),
  // start_fix() or wipe().
  Event press(Btn b) noexcept;
  void wipe() noexcept;

  const char* text() const noexcept { return text_; }
  std::size_t length() const noexcept { return n_; }
  std::size_t max_len() const noexcept { return max_; }
  bool mid_choice() const noexcept;
  bool marking() const noexcept { return marking_; }
  // The characters behind a button now: 0 = Up, 1 = Enter, 2 = Down.
  // Not NUL-terminated; `n` is 0 when the button has nothing to pick, and
  // while marking. With a full text the groups stay the same, but picking one
  // does nothing.
  const char* group(int button, std::size_t& n) const noexcept;

  // Fills the whole screen: "<name> 12/28" as the title (name: at most 4
  // characters), the text up to the caret, the three groups ("FULL" when there
  // is no room) and the two hints. While marking: the whole text with the
  // marked character highlighted, and three hints.
  void draw(Screen& s, const char* name) const noexcept;

 private:
  // The groups are [lo_, a), [a, b) and [b, hi_).
  void split(std::size_t& a, std::size_t& b) const noexcept;
  void restart() noexcept;  // the next character: every one is possible again
  void pick(int button) noexcept;
  void erase(std::size_t i) noexcept;
  Event mark(Btn b) noexcept;  // press() while marking
  std::size_t per_line() const noexcept { return set_ == Set::kBase32 ? 8U : kCols; }

  char text_[kMaxLen + 1U] = {};  // always zeros behind the text
  std::size_t n_ = 0;
  std::size_t max_ = 0;
  std::size_t at_ = 0;  // the caret: the next character goes before text_[at_]. While marking, the marked cell
  bool marking_ = false;
  Set set_ = Set::kName;
  std::size_t lo_ = 0;  // still possible: [lo_, hi_) of the set
  std::size_t hi_ = 0;  // 0 before the first start(): nothing to pick
};

// Copies up to kCols characters of `text` for the screen: spaces become the
// visible space mark kGlyphSpace. Stops early at a NUL. `out` always gets its
// own NUL. Returns the number of characters copied.
std::size_t show_chars(const char* text, std::size_t n, char out[kCols + 1U]) noexcept;

}  // namespace knd::ui
