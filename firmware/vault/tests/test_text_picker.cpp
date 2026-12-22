// Three-button text picker: every character, the button rules, repairing a
// text in the middle, the screens, and a random-press comparison with a simple
// model.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/font5x7.hpp"
#include "knd/vault/ui/text_picker.hpp"

namespace ui = knd::ui;
using ui::Btn;
using ui::TextPicker;
using Set = TextPicker::Set;
using Event = TextPicker::Event;

namespace {

constexpr Set kSets[3] = {Set::kName, Set::kText, Set::kBase32};
constexpr Btn kButtons[3] = {Btn::kUp, Btn::kEnter, Btn::kDown};

// The sets as the test expects them, in order.
std::string set_chars(Set s) {
  const std::string upper = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
  if (s == Set::kName) return upper + "0123456789 .-_@";
  if (s == Set::kBase32) return upper + "234567";
  return "abcdefghijklmnopqrstuvwxyz" + upper + "0123456789" + ".-_@!?#$%&*+=/, " + "()[]{}<>:;'\"\\|~^`";
}

std::string group_of(const TextPicker& p, int button) {
  std::size_t n = 0;
  const char* g = p.group(button, n);
  return std::string(g, n);
}

// Types `c` the way a person does: press the button that shows it. Returns
// the number of presses, 0 when no button offers the character.
int type_char(TextPicker& p, char c) {
  const std::size_t before = p.length();
  int presses = 0;
  while (p.length() == before && presses < 20) {
    int button = -1;
    for (int b = 0; b < 3; ++b) {
      if (group_of(p, b).find(c) != std::string::npos) button = b;
    }
    if (button < 0) return 0;
    CHECK(p.press(kButtons[button]) == Event::kNone);
    ++presses;
  }
  return presses;
}

void type_text(TextPicker& p, const std::string& t) {
  for (char c : t) CHECK(type_char(p, c) > 0);
}

bool text_is(const TextPicker& p, const std::string& t) {
  return p.length() == t.size() && std::strcmp(p.text(), t.c_str()) == 0;
}

// `n` characters of the set, starting at a different place for each length.
std::string sample(Set s, std::size_t n) {
  const std::string all = set_chars(s);
  std::string t;
  for (std::size_t i = 0; i < n; ++i) t += all[(n + i * 7U) % all.size()];
  return t;
}

// Characters of the text in one screen row.
std::size_t row_of(Set s) { return s == Set::kBase32 ? 8U : 10U; }

// Nothing of an old text is left behind the present one.
bool clean_tail(const TextPicker& p) {
  for (std::size_t i = p.length(); i <= TextPicker::kMaxLen; ++i) {
    if (p.text()[i] != '\0') return false;
  }
  return true;
}

// Starts repairing and marks cell `at`: Down from the last cell is the first.
void mark_cell(TextPicker& p, std::size_t at) {
  p.start_fix();
  for (std::size_t i = 0; i <= at; ++i) CHECK(p.press(Btn::kDown) == Event::kNone);
}

// The cell that is highlighted on the screen, 99 for none.
std::size_t marked_cell(const TextPicker& p, Set set) {
  ui::Screen s;
  p.draw(s, "X");
  if (s.mark_line < 0) return 99U;
  const std::size_t col = s.mark_col;
  return static_cast<std::size_t>(s.mark_line) * row_of(set) + col - (set == Set::kBase32 && col > 4U ? 1U : 0U);
}

// ------------------------------------------------------------------ typing

void every_character() {
  static constexpr const char* kNames[3] = {"kName", "kText", "kBase32"};
  static constexpr int kMax[3] = {4, 5, 4};
  for (int i = 0; i < 3; ++i) {
    const std::string all = set_chars(kSets[i]);
    // The three groups are the whole set: in order, no character missing or twice.
    TextPicker p;
    p.start(kSets[i], TextPicker::kMaxLen);
    CHECK(group_of(p, 0) + group_of(p, 1) + group_of(p, 2) == all);
    for (std::size_t a = 0; a < all.size(); ++a) CHECK(all.find(all[a], a + 1U) == std::string::npos);

    int total = 0;
    int most = 0;
    for (char c : all) {
      p.start(kSets[i], TextPicker::kMaxLen);
      const int n = type_char(p, c);
      CHECK(n > 0);
      CHECK(text_is(p, std::string(1, c)));
      CHECK(!p.mid_choice());
      total += n;
      most = n > most ? n : most;
    }
    CHECK_EQ(most, kMax[i]);
    std::printf("  %s: %zu characters, %.2f presses on average, %d at most\n", kNames[i], all.size(),
                static_cast<double>(total) / static_cast<double>(all.size()), most);
    // One after the other: nothing of the previous choice is left over.
    p.start(kSets[i], TextPicker::kMaxLen);
    type_text(p, sample(kSets[i], TextPicker::kMaxLen));
    CHECK(text_is(p, sample(kSets[i], TextPicker::kMaxLen)));
  }
  CHECK_EQ(set_chars(Set::kText).size(), 95U);
  for (char c = ' '; c <= '~'; ++c) CHECK(set_chars(Set::kText).find(c) != std::string::npos);
}

// Average presses for whole texts: a random password from the 94 visible
// characters, one of letters and digits only, and a 160-bit 2FA key.
void typing_effort() {
  auto average = [](Set s, const std::string& from) {
    int total = 0;
    TextPicker p;
    for (char c : from) {
      p.start(s, 1);
      total += type_char(p, c);
    }
    return static_cast<double>(total) / static_cast<double>(from.size());
  };
  std::string visible = set_chars(Set::kText);
  visible.erase(visible.find(' '), 1);
  const double mixed = 16.0 * average(Set::kText, visible);
  const double alnum = 16.0 * average(Set::kText, visible.substr(0, 62));
  const double key = 32.0 * average(Set::kBase32, set_chars(Set::kBase32));
  std::printf("  16 random visible characters: %.1f presses; 16 letters and digits: %.1f; 32 of base32: %.1f\n", mixed,
              alnum, key);
  CHECK(mixed < 72.0 && alnum < 66.0 && key < 112.0);
}

void groups() {
  TextPicker p;
  auto sizes = [&p](std::size_t a, std::size_t b, std::size_t c) {
    CHECK_EQ(group_of(p, 0).size(), a);
    CHECK_EQ(group_of(p, 1).size(), b);
    CHECK_EQ(group_of(p, 2).size(), c);
  };
  p.start(Set::kText, 10);
  sizes(26, 26, 43);
  (void)p.press(Btn::kUp);
  sizes(9, 9, 8);
  (void)p.press(Btn::kBack);
  (void)p.press(Btn::kDown);
  sizes(10, 16, 17);
  (void)p.press(Btn::kUp);  // the digits
  sizes(4, 3, 3);
  (void)p.press(Btn::kUp);
  sizes(2, 1, 1);
  (void)p.press(Btn::kUp);
  sizes(1, 1, 0);
  // Two left: the third button has nothing behind it and does nothing.
  CHECK(p.press(Btn::kDown) == Event::kNone);
  sizes(1, 1, 0);
  CHECK(p.mid_choice() && p.length() == 0U);
  (void)p.press(Btn::kEnter);
  CHECK(text_is(p, "1"));
  std::size_t n = 7;
  (void)p.group(3, n);
  CHECK_EQ(n, 0U);
  n = 7;
  (void)p.group(-1, n);
  CHECK_EQ(n, 0U);
}

// ------------------------------------------------------------------ buttons

void back_done_leave() {
  TextPicker p;
  // Before the first start() nothing can be typed, and Back leaves.
  CHECK(p.press(Btn::kUp) == Event::kNone);
  CHECK(p.press(Btn::kEnterLong) == Event::kNone);
  CHECK(!p.mid_choice() && p.length() == 0U);
  CHECK(p.press(Btn::kBack) == Event::kLeave);

  p.start(Set::kText, 5);
  CHECK(p.press(Btn::kEnterLong) == Event::kNone);  // no text yet: not done
  // With no text, Back first undoes the half choice, then leaves.
  (void)p.press(Btn::kDown);
  (void)p.press(Btn::kEnter);
  CHECK(p.mid_choice());
  CHECK(p.press(Btn::kBack) == Event::kNone);
  CHECK(!p.mid_choice());
  CHECK_EQ(group_of(p, 0).size(), 26U);
  CHECK(p.press(Btn::kBack) == Event::kLeave);
  // Hold Enter with a half choice is only a slow press: it picks the middle group.
  (void)p.press(Btn::kUp);
  CHECK(p.press(Btn::kEnterLong) == Event::kNone);
  CHECK(p.mid_choice() && group_of(p, 0) == "jkl");
  CHECK(p.press(Btn::kBack) == Event::kNone);

  type_text(p, "aZ ");
  // Mid-choice, Back keeps the text; between characters it deletes one.
  (void)p.press(Btn::kUp);
  CHECK(p.press(Btn::kBack) == Event::kNone);
  CHECK(text_is(p, "aZ "));
  CHECK(p.press(Btn::kBack) == Event::kNone);
  CHECK(text_is(p, "aZ"));
  // Mid-choice, hold Enter does not end the text, not even with the press
  // that adds the character. The next one does.
  (void)p.press(Btn::kDown);
  for (int i = 0; i < 4; ++i) CHECK(p.press(Btn::kEnterLong) == Event::kNone);
  CHECK(text_is(p, "aZ&"));
  CHECK(!p.mid_choice());
  CHECK(p.press(Btn::kEnterLong) == Event::kDone);
  CHECK(text_is(p, "aZ&"));
  (void)p.press(Btn::kBack);
  // The text is kept, and typing can go on.
  type_text(p, "~");
  CHECK(text_is(p, "aZ~"));
  CHECK(p.press(Btn::kEnterLong) == Event::kDone);
  for (int i = 0; i < 3; ++i) CHECK(p.press(Btn::kBack) == Event::kNone);
  CHECK(p.press(Btn::kBack) == Event::kLeave);
}

// A slow press picks like a short one; on Enter only in the middle of a choice.
void long_presses() {
  TextPicker a;
  TextPicker b;
  a.start(Set::kText, 20);
  b.start(Set::kText, 20);
  static constexpr Btn kShort[] = {Btn::kDown, Btn::kUp, Btn::kUp, Btn::kEnter, Btn::kUp,   Btn::kDown,
                                   Btn::kUp,   Btn::kUp, Btn::kDown, Btn::kDown, Btn::kDown, Btn::kUp};
  for (Btn s : kShort) {
    CHECK(a.press(s) == Event::kNone);
    Btn slow = s == Btn::kUp ? Btn::kUpLong : Btn::kDownLong;
    if (s == Btn::kEnter) slow = b.mid_choice() ? Btn::kEnterLong : s;
    CHECK(b.press(slow) == Event::kNone);
    CHECK(text_is(b, a.text()));
    for (int g = 0; g < 3; ++g) CHECK(group_of(a, g) == group_of(b, g));
  }
  CHECK(a.length() >= 2U);

  // Every half choice of every set.
  for (Set set : kSets) {
    for (char c : set_chars(set)) {
      a.start(set, 20, "A7");
      b.start(set, 20, "A7");
      for (int guard = 0; a.length() == 2U && guard < 9; ++guard) {
        int button = 0;
        while (button < 2 && group_of(a, button).find(c) == std::string::npos) ++button;
        const bool half = a.mid_choice();
        CHECK(a.press(kButtons[button]) == Event::kNone);
        CHECK(b.press(half && button == 1 ? Btn::kEnterLong : kButtons[button]) == Event::kNone);
        CHECK(text_is(b, a.text()) && a.mid_choice() == b.mid_choice());
        for (int g = 0; g < 3; ++g) CHECK(group_of(a, g) == group_of(b, g));
      }
      CHECK(text_is(a, std::string("A7") + c));
    }
  }
}

// ------------------------------------------------------------------ repairing

// Replace, insert and delete at every place of every length, against
// std::string. `max`: the text is full, has room for one more, or for many.
void fix_every_place() {
  int places = 0;
  for (Set set : kSets) {
    const std::string all = set_chars(set);
    for (std::size_t n = 0; n <= TextPicker::kMaxLen; ++n) {
      const std::string text = sample(set, n);
      std::size_t maxes[3] = {n, n + 1U, TextPicker::kMaxLen};
      for (std::size_t m = 0; m < 3U; ++m) {
        const std::size_t max = maxes[m];
        if (max == 0U || max > TextPicker::kMaxLen || (m == 2U && max <= n + 1U)) continue;
        const std::size_t cells = n + (n < max ? 1U : 0U);
        for (std::size_t at = 0; at < cells; ++at) {
          ++places;
          TextPicker p;
          p.start(set, max, text.c_str());
          p.start_fix();
          CHECK(p.marking() == (n > 0U));
          CHECK(!p.mid_choice());
          if (n > 0U) {
            mark_cell(p, at);
            CHECK(p.marking() && text_is(p, text));
            CHECK(p.press(Btn::kEnter) == Event::kNone);
          }
          CHECK(!p.marking());
          std::string want = text;
          if (at < n) want.erase(at, 1);
          CHECK(text_is(p, want) && clean_tail(p));

          // Replace, then insert as long as there is room: the caret moves on.
          std::size_t caret = at;
          for (std::size_t k = 0; k < 3U && want.size() < max; ++k) {
            const char c = all[(at + 5U * k) % all.size()];
            CHECK(type_char(p, c) > 0);
            want.insert(caret++, 1, c);
            CHECK(text_is(p, want) && clean_tail(p));
          }
          if (!want.empty()) {
            CHECK(p.press(Btn::kEnterLong) == Event::kDone);
            CHECK(text_is(p, want));
          }
          // A full text takes nothing in the middle either.
          if (want.size() == max) {
            for (Btn b : {Btn::kUp, Btn::kEnter, Btn::kDown}) CHECK(p.press(b) == Event::kNone);
            CHECK(text_is(p, want) && !p.mid_choice());
          }
          // Delete back to the start of the text.
          while (caret > 0U) {
            CHECK(p.press(Btn::kBack) == Event::kNone);
            want.erase(--caret, 1);
            CHECK(text_is(p, want) && clean_tail(p));
          }
          // There Back leaves, but as "done": the text that follows is kept.
          if (!want.empty()) {
            CHECK(p.press(Btn::kBack) == Event::kDone);
            CHECK(text_is(p, want));
            if (want.size() < max) {
              CHECK(type_char(p, 'Q') > 0);
              CHECK(text_is(p, "Q" + want));
            }
          } else {
            CHECK(p.press(Btn::kEnterLong) == Event::kNone);
            CHECK(p.press(Btn::kBack) == Event::kLeave);
          }
        }
      }
    }
  }
  std::printf("  %d places repaired\n", places);
}

// Up and Down go round the ends, the long presses stop there.
void mark_moves() {
  for (Set set : kSets) {
    const int row = static_cast<int>(row_of(set));
    for (std::size_t n = 1; n <= TextPicker::kMaxLen; ++n) {
      for (std::size_t max : {n, TextPicker::kMaxLen}) {
        const int cells = static_cast<int>(n < max ? n + 1U : n);
        TextPicker p;
        const std::string text = sample(set, n);
        p.start(set, max, text.c_str());
        p.start_fix();
        CHECK_EQ(marked_cell(p, set), static_cast<std::size_t>(cells - 1));
        for (int at = 0; at < cells; ++at) {
          auto moves = [&](Btn b, int to) {
            mark_cell(p, static_cast<std::size_t>(at));
            CHECK_EQ(marked_cell(p, set), static_cast<std::size_t>(at));
            CHECK(p.press(b) == Event::kNone);
            CHECK_EQ(marked_cell(p, set), static_cast<std::size_t>(to));
          };
          moves(Btn::kUp, (at + cells - 1) % cells);
          moves(Btn::kDown, (at + 1) % cells);
          moves(Btn::kUpLong, std::max(at - row, 0));
          moves(Btn::kDownLong, std::min(at + row, cells - 1));
        }
        CHECK(p.marking() && text_is(p, text));
      }
    }
  }
}

void fix_rules() {
  TextPicker p;
  p.start_fix();  // before the first start(): nothing
  CHECK(!p.marking() && p.press(Btn::kBack) == Event::kLeave);
  p.start(Set::kText, 10);
  p.start_fix();  // no text: normal typing
  CHECK(!p.marking());
  type_text(p, "ab");
  CHECK(text_is(p, "ab"));

  // A half-picked character is dropped, and leaving the marking changes nothing.
  (void)p.press(Btn::kDown);
  CHECK(p.mid_choice());
  p.start_fix();
  CHECK(p.marking() && !p.mid_choice());
  for (int b = 0; b < 3; ++b) CHECK(group_of(p, b).empty());
  for (Btn b : {Btn::kEnterLong, Btn::kBack}) {
    p.start_fix();
    (void)p.press(Btn::kUp);
    CHECK(p.press(b) == Event::kDone);
    CHECK(p.marking() && text_is(p, "ab"));
    CHECK_EQ(marked_cell(p, Set::kText), 1U);
  }

  // On the end cell nothing is removed.
  p.start_fix();
  (void)p.press(Btn::kEnter);
  CHECK(!p.marking() && text_is(p, "ab"));
  type_text(p, "c");
  CHECK(text_is(p, "abc"));

  // In the middle: undo a half choice first, then delete.
  mark_cell(p, 1);
  (void)p.press(Btn::kEnter);
  type_text(p, "XY");
  CHECK(text_is(p, "aXYc"));
  (void)p.press(Btn::kDown);
  CHECK(p.press(Btn::kBack) == Event::kNone);
  CHECK(!p.mid_choice() && text_is(p, "aXYc"));
  (void)p.press(Btn::kBack);
  CHECK(text_is(p, "aXc"));

  // start() and wipe() end the marking and put the caret back at the end.
  p.start_fix();
  p.start(Set::kText, 10, p.text());
  CHECK(!p.marking());
  type_text(p, "d");
  CHECK(text_is(p, "aXcd"));
  p.start_fix();
  p.wipe();
  CHECK(!p.marking() && p.length() == 0U);
  type_text(p, "e");
  CHECK(text_is(p, "e"));

  // The only character removed: an empty text, to type or to leave.
  mark_cell(p, 0);
  (void)p.press(Btn::kEnter);
  CHECK(!p.marking() && p.length() == 0U);
  CHECK(p.press(Btn::kEnterLong) == Event::kNone);
  CHECK(p.press(Btn::kBack) == Event::kLeave);
}

// ------------------------------------------------------------------ text

void max_length() {
  TextPicker p;
  p.start(Set::kName, 3);
  type_text(p, "ABC");
  for (Btn b : {Btn::kUp, Btn::kEnter, Btn::kDown, Btn::kUpLong, Btn::kDownLong}) {
    CHECK(p.press(b) == Event::kNone);
    CHECK(!p.mid_choice());  // Back must delete the C, not undo a choice nobody can finish
    CHECK(text_is(p, "ABC"));
  }
  CHECK(p.press(Btn::kEnterLong) == Event::kDone);
  (void)p.press(Btn::kBack);
  CHECK(text_is(p, "AB"));
  type_text(p, "D");
  CHECK(text_is(p, "ABD"));
  p.start(Set::kBase32, 1000);  // cut to the buffer
  CHECK_EQ(p.max_len(), TextPicker::kMaxLen);
  type_text(p, std::string(TextPicker::kMaxLen, 'A'));
  (void)p.press(Btn::kUp);
  CHECK(text_is(p, std::string(TextPicker::kMaxLen, 'A')));
  p.start(Set::kText, 0);
  (void)p.press(Btn::kUp);
  CHECK(!p.mid_choice() && p.length() == 0U);
  CHECK(p.press(Btn::kBack) == Event::kLeave);
}

void initial_text() {
  TextPicker p;
  p.start(Set::kText, 27, "Old pass~1");
  CHECK(text_is(p, "Old pass~1"));
  CHECK(!p.mid_choice());
  type_text(p, "x");
  CHECK(text_is(p, "Old pass~1x"));
  // Characters outside the set are left out and do not use up the length.
  p.start(Set::kBase32, 4, "a1A \x80\xFF" "B-0C7DE");
  CHECK(text_is(p, "ABC7"));
  p.start(Set::kText, 8, "\xC3\xA9t\x7F\x01\ne");
  CHECK(text_is(p, "te"));
  p.start(Set::kName, 3, "ABCDEF");
  CHECK(text_is(p, "ABC"));
  p.start(Set::kText, 5, "");
  CHECK_EQ(p.length(), 0U);
  // Starting again from its own text: it must not wipe what it still reads.
  p.start(Set::kText, 27, "GIT hub 2");
  p.start(Set::kText, 27, p.text());
  CHECK(text_is(p, "GIT hub 2"));
  p.start(Set::kText, 27, p.text() + 4);
  CHECK(text_is(p, "hub 2"));
  p.start(Set::kBase32, 27, p.text());
  CHECK(text_is(p, "2"));
}

void wipe_leaves_nothing() {
  // The whole object, not only the text: after wipe() it must look like one
  // that was started and never used. Same object, so padding does not matter.
  TextPicker p;
  p.start(Set::kText, TextPicker::kMaxLen);
  unsigned char fresh[sizeof(TextPicker)];
  std::memcpy(fresh, static_cast<const void*>(&p), sizeof(p));
  type_text(p, sample(Set::kText, TextPicker::kMaxLen));
  p.wipe();
  CHECK_MEM(static_cast<const void*>(&p), fresh, sizeof(p));
  type_text(p, "secret");
  (void)p.press(Btn::kDown);
  (void)p.press(Btn::kEnter);
  CHECK(p.mid_choice());
  p.wipe();
  CHECK_MEM(static_cast<const void*>(&p), fresh, sizeof(p));
  CHECK(!p.mid_choice() && p.length() == 0U);
  for (std::size_t i = 0; i <= TextPicker::kMaxLen; ++i) CHECK_EQ(p.text()[i], '\0');
  // Deleting and starting again clear the old characters too.
  type_text(p, "abc");
  for (int i = 0; i < 3; ++i) (void)p.press(Btn::kBack);
  CHECK_MEM(static_cast<const void*>(&p), fresh, sizeof(p));
  // Also while marking, and with the caret and a half choice in the middle.
  for (bool typing : {false, true}) {
    p.start(Set::kText, TextPicker::kMaxLen, sample(Set::kText, 50).c_str());
    mark_cell(p, 20);
    if (typing) {
      (void)p.press(Btn::kEnter);
      type_text(p, "secret");
      (void)p.press(Btn::kDown);
    }
    CHECK(p.marking() == !typing && p.mid_choice() == typing);
    p.wipe();
    CHECK_MEM(static_cast<const void*>(&p), fresh, sizeof(p));
  }
  // Emptied from the middle: remove the 30th character and all before it, then
  // the others from the front.
  p.start(Set::kText, TextPicker::kMaxLen, sample(Set::kText, TextPicker::kMaxLen).c_str());
  mark_cell(p, 29);
  (void)p.press(Btn::kEnter);
  for (int i = 0; i < 29; ++i) (void)p.press(Btn::kBack);
  CHECK(p.length() == TextPicker::kMaxLen - 30U && clean_tail(p));
  while (p.length() > 0U) {
    mark_cell(p, 0);
    (void)p.press(Btn::kEnter);
    CHECK(clean_tail(p));
  }
  CHECK_MEM(static_cast<const void*>(&p), fresh, sizeof(p));
  type_text(p, sample(Set::kText, 40));
  p.start(Set::kText, TextPicker::kMaxLen, "xy");
  for (std::size_t i = 2; i <= TextPicker::kMaxLen; ++i) CHECK_EQ(p.text()[i], '\0');
}

// ------------------------------------------------------------------ screens

// Turns the space mark back into a space.
std::string unmark(std::string t) {
  for (char& c : t) c = c == ui::kGlyphSpace ? ' ' : c;
  return t;
}

// The rows of the text as they must be on the screen: `caret` is the cell of
// the '_', and all rows are shown while marking.
std::vector<std::string> text_rows(Set set, const std::string& text, std::size_t max, std::size_t caret, bool marking) {
  const std::size_t width = row_of(set);
  std::string cells = text;
  if (caret < text.size() || text.size() < max) cells.insert(caret, "_");
  for (std::size_t i = 0; i < text.size(); ++i) {  // only the spaces of the text, not of a block
    char& c = cells[i < caret ? i : i + (cells.size() - text.size())];
    c = c == ' ' ? ui::kGlyphSpace : c;
  }
  std::vector<std::string> rows;
  std::size_t caret_row = 0;
  for (std::size_t i = 0; i < cells.size(); i += width) {
    std::string row = cells.substr(i, width);
    if (set == Set::kBase32 && row.size() > 4U) row.insert(4, " ");
    if (caret >= i) caret_row = rows.size();
    rows.push_back(row);
  }
  if (marking) return rows;
  if (caret_row > 2U) rows.erase(rows.begin(), rows.begin() + static_cast<std::ptrdiff_t>(caret_row - 2U));
  if (rows.size() > 3U) rows.resize(3);
  return rows;
}

const char* back_hint(const TextPicker& p, std::size_t caret) {
  if (p.mid_choice()) return "U+D: UNDO";
  return caret == 0U ? "U+D: BACK" : "U+D: DEL";
}

// Checks the screen of a picker with the caret or the mark on cell `at`.
bool screen_at(const TextPicker& p, Set set, std::size_t at) {
  ui::Screen s;
  std::memset(s.lines, 'x', sizeof(s.lines));  // an old screen: nothing of it may stay
  s.mark_line = 11;
  s.mark_col = 9;
  p.draw(s, "PASSWORD");
  const std::string text = p.text();
  const bool marking = p.marking();
  bool ok = s.title == "PASS " + std::to_string(text.size()) + "/" + std::to_string(p.max_len());
  ok = ok && s.n_lines == ui::kLines && s.cursor == -1 && !s.big && s.progress == 0xFFU;
  for (const auto& l : s.lines) ok = ok && std::memchr(l, '\0', sizeof(l)) != nullptr;
  if (!ok) return false;

  const std::vector<std::string> rows = text_rows(set, text, p.max_len(), marking ? text.size() : at, marking);
  const std::size_t text_lines = marking ? 9U : 3U;
  if (rows.size() > text_lines) return false;
  for (std::size_t i = 0; i < text_lines; ++i) ok = ok && s.lines[i] == (i < rows.size() ? rows[i] : "");

  const std::size_t k = at % row_of(set);
  const std::size_t col = k + (set == Set::kBase32 && k >= 4U ? 1U : 0U);
  if (marking) {
    ok = ok && s.mark_line == static_cast<int>(at / row_of(set)) && s.mark_col == col;
    if (!ok) return false;
    const char c = s.lines[s.mark_line][col];
    ok = at < text.size() ? (c == text[at] || (text[at] == ' ' && c == ui::kGlyphSpace)) : c == '_';
    return ok && std::strcmp(s.lines[9], "\x80\x82 MOVE") == 0 && std::strcmp(s.lines[10], "\x81 TYPE") == 0 &&
           std::strcmp(s.lines[11], "HOLD \x81: OK") == 0;
  }
  ok = ok && s.mark_line == -1 && s.lines[3][0] == '\0';
  // The caret can be seen, except behind the end of a full text.
  if (at < text.size() || text.size() < p.max_len()) {
    const std::size_t row = at / row_of(set);
    ok = ok && s.lines[row < 2U ? row : 2U][col] == '_';
  }
  if (text.size() == p.max_len()) {
    ok = ok && std::strcmp(s.lines[4], "FULL") == 0;
    for (int i = 5; i < 10; ++i) ok = ok && s.lines[i][0] == '\0';
  } else {
    ok = ok && s.lines[4][0] == ui::kGlyphUp && !s.contains("FULL");
  }
  return ok && std::strcmp(s.lines[10], "HOLD \x81: OK") == 0 && std::strcmp(s.lines[11], back_hint(p, at)) == 0;
}

// Checks one drawn screen against the picker, with the caret at the end.
void check_screen(const TextPicker& p, Set set) {
  ui::Screen s;
  s.cursor = 3;  // an old screen: draw() must not keep anything of it
  s.big = true;
  s.lines[3][0] = 'x';
  p.draw(s, "PASSWORD");
  const std::string want_title =
      "PASS " + std::to_string(p.length()) + "/" + std::to_string(p.max_len());
  CHECK(want_title == s.title);
  CHECK_EQ(s.n_lines, ui::kLines);
  CHECK_EQ(s.cursor, -1);
  CHECK(!s.big && s.progress == 0xFFU);
  for (const auto& l : s.lines) CHECK(std::memchr(l, '\0', sizeof(l)) != nullptr);

  // The end of the text, and the cursor when there is room for more.
  const std::size_t per_line = set == Set::kBase32 ? 8U : 10U;
  std::string shown;
  for (int i = 0; i < 3; ++i) {
    std::string l = s.lines[i];
    if (set == Set::kBase32) {
      if (l.size() > 4U) {
        CHECK_EQ(l[4], ' ');
        l.erase(4, 1);
      }
      CHECK(l.find(' ') == std::string::npos);
    }
    CHECK(l.empty() || shown.size() == per_line * static_cast<std::size_t>(i));  // no gap between lines
    shown += l;
  }
  if (p.length() < p.max_len()) {
    CHECK(!shown.empty() && shown.back() == '_');
    if (!shown.empty()) shown.pop_back();
  }
  CHECK(shown.find(' ') == std::string::npos);  // a space must be visible
  const std::string text = p.text();
  CHECK(shown.size() <= text.size() && shown.size() + 1U >= std::min(text.size(), 2U * per_line));
  CHECK(unmark(shown) == text.substr(text.size() - std::min(text.size(), shown.size())));
  CHECK_EQ((text.size() - shown.size()) % per_line, 0U);  // whole lines scroll: columns stay
  CHECK_EQ(s.lines[3][0], '\0');

  // The groups: every character of every group, or the summary.
  static constexpr char kGlyph[3] = {ui::kGlyphUp, ui::kGlyphEnter, ui::kGlyphDown};
  static constexpr const char* kSummary[3] = {"a-z", "A-Z", "0-9 !@#.."};
  for (int b = 0; b < 3; ++b) {
    const std::string g = group_of(p, b);
    const std::string l1 = s.lines[4 + 2 * b];
    const std::string l2 = s.lines[5 + 2 * b];
    if (p.length() == p.max_len()) {  // no room: no groups
      CHECK(l1 == (b == 0 ? "FULL" : "") && l2.empty());
      continue;
    }
    if (g.empty()) {
      CHECK(l1.empty() && l2.empty());
      continue;
    }
    CHECK_EQ(l1[0], kGlyph[b]);
    if (g.size() > 18U) {
      CHECK(set == Set::kText && !p.mid_choice());
      CHECK(l1.substr(1) == kSummary[b] && l2.empty());
      continue;
    }
    CHECK(l2.empty() || l2[0] == ' ');
    const std::string all = l1.substr(1) + (l2.empty() ? "" : l2.substr(1));
    CHECK(all.find(' ') == std::string::npos);
    CHECK(unmark(all) == g);
  }
  CHECK(s.contains("HOLD ") && s.contains(": OK"));
  CHECK(std::strcmp(s.lines[11], back_hint(p, p.length())) == 0);
  CHECK_EQ(s.mark_line, -1);
  CHECK(screen_at(p, set, p.length()));

  // Everything is inside the panel: the last line has pixels, nothing below it.
  ui::Framebuffer fb;
  ui::render(s, fb);
  bool last = false;
  bool below = false;
  for (std::size_t x = 0; x < ui::kWidth; ++x) {
    for (std::size_t y = 112; y < ui::kHeight; ++y) (y < 120U ? last : below) |= fb.get(x, y);
  }
  CHECK(last && !below);
}

// Draws every choice that can be on the screen, from the present one down.
int walk(const TextPicker& p, Set set, std::string& path) {
  int screens = 0;
  for (int b = 0; b < 3; ++b) {
    TextPicker q;
    q.start(set, p.max_len(), p.text());
    for (char c : path) (void)q.press(kButtons[c - '0']);
    if (b == 0) {
      check_screen(q, set);
      ++screens;
    }
    if (group_of(q, b).size() < 2U || q.length() == q.max_len()) continue;
    path += static_cast<char>('0' + b);
    screens += walk(p, set, path);
    path.pop_back();
  }
  return screens;
}

void screens() {
  int n_screens = 0;
  for (Set set : kSets) {
    for (std::size_t n : {0U, 1U, 27U, 28U, 47U, 64U}) {
      for (std::size_t max : {n, n + 1U, TextPicker::kMaxLen}) {
        if (max == 0U || max > TextPicker::kMaxLen) continue;
        TextPicker p;
        p.start(set, max, sample(set, n).c_str());
        CHECK_EQ(p.length(), n);
        std::string path;
        n_screens += walk(p, set, path);
      }
    }
    // While typing, a character keeps its column until its line scrolls away.
    TextPicker p;
    p.start(set, TextPicker::kMaxLen);
    for (char c : sample(set, TextPicker::kMaxLen)) {
      CHECK(type_char(p, c) > 0);
      check_screen(p, set);
    }
  }
  std::printf("  %d different choice screens drawn\n", n_screens);

  // A few whole screens.
  TextPicker p;
  ui::Screen s;
  p.start(Set::kBase32, 64, "JBSWY3DPEHPK3PXPJBSWY3DPEH");
  p.draw(s, "KEY");
  CHECK(std::strcmp(s.title, "KEY 26/64") == 0);
  CHECK(std::strcmp(s.lines[0], "EHPK 3PXP") == 0);
  CHECK(std::strcmp(s.lines[1], "JBSW Y3DP") == 0);
  CHECK(std::strcmp(s.lines[2], "EH_") == 0);
  CHECK(std::strcmp(s.lines[4], "\x80" "ABCDEFGHI") == 0);
  CHECK(std::strcmp(s.lines[5], " JK") == 0);
  CHECK(std::strcmp(s.lines[10], "HOLD \x81: OK") == 0);
  CHECK(std::strcmp(s.lines[11], "U+D: DEL") == 0);
  p.start(Set::kText, 27, "a b ");
  p.draw(s, nullptr);
  CHECK(std::strcmp(s.title, " 4/27") == 0);
  CHECK(std::strcmp(s.lines[0], "a\x7F" "b\x7F_") == 0);
  CHECK(std::strcmp(s.lines[8], "\x82" "0-9 !@#..") == 0);

  // The last hint says what Back does now.
  p.start(Set::kText, 1);
  p.draw(s, "PASS");
  CHECK(std::strcmp(s.lines[11], "U+D: BACK") == 0);
  (void)p.press(Btn::kUp);
  p.draw(s, "PASS");
  CHECK(std::strcmp(s.lines[11], "U+D: UNDO") == 0);
  p.start(Set::kText, 1, "a");
  p.draw(s, "PASS");
  CHECK(std::strcmp(s.lines[4], "FULL") == 0);
  CHECK(std::strcmp(s.lines[11], "U+D: DEL") == 0);

  // Repairing a 2FA key with one wrong character.
  p.start(Set::kBase32, 64, "JBSWY3DPEHPK3PXPJBSWY3DPEH");
  p.start_fix();
  p.draw(s, "KEY");
  CHECK(std::strcmp(s.title, "KEY 26/64") == 0);
  CHECK(std::strcmp(s.lines[0], "JBSW Y3DP") == 0);
  CHECK(std::strcmp(s.lines[3], "EH_") == 0);
  CHECK(s.mark_line == 3 && s.mark_col == 2U);
  for (int i = 0; i < 2; ++i) (void)p.press(Btn::kUpLong);
  (void)p.press(Btn::kUp);
  (void)p.press(Btn::kUp);
  (void)p.press(Btn::kUp);
  p.draw(s, "KEY");  // from cell 26: 18, 10, then 9, 8, 7
  CHECK(s.mark_line == 0 && s.mark_col == 8U && s.lines[0][8] == 'P');
  (void)p.press(Btn::kEnter);
  p.draw(s, "KEY");
  CHECK(std::strcmp(s.title, "KEY 25/64") == 0);
  CHECK(std::strcmp(s.lines[0], "JBSW Y3D_") == 0);
  CHECK(std::strcmp(s.lines[1], "EHPK 3PXP") == 0);
  CHECK(std::strcmp(s.lines[2], "JBSW Y3DP") == 0);
}

// Every place of the mark and of the caret, for every length.
void fix_screens() {
  int drawn = 0;
  for (Set set : kSets) {
    for (std::size_t n = 1; n <= TextPicker::kMaxLen; ++n) {
      for (std::size_t max : {n, TextPicker::kMaxLen}) {
        const std::string text = sample(set, n);
        const std::size_t cells = n + (n < max ? 1U : 0U);
        for (std::size_t at = 0; at < cells; ++at) {
          TextPicker p;
          p.start(set, max, text.c_str());
          mark_cell(p, at);
          CHECK(screen_at(p, set, at));
          (void)p.press(Btn::kEnter);
          CHECK(screen_at(p, set, at));
          (void)p.press(Btn::kDown);
          CHECK(p.mid_choice() && screen_at(p, set, at));
          (void)p.press(Btn::kBack);
          CHECK(type_char(p, 'B') > 0);  // full again when max == n
          CHECK(screen_at(p, set, at + 1U));
          drawn += 4;
        }
      }
    }
  }
  std::printf("  %d screens drawn while repairing\n", drawn);
}

// Screen::mark_line: one character the other way round, nothing else changes.
void one_character_highlight() {
  ui::Screen s;
  CHECK_EQ(s.mark_line, -1);
  s.set_title("TITLE_gjpq");
  while (s.add("Wg_\x7F" "pMj@#|") >= 0) {}
  s.lines[5][4] = '\0';  // a short line
  for (int look = 0; look < 5; ++look) {
    s.big = look == 1;
    s.progress = look == 2 ? 50 : 0xFF;
    s.cursor = look == 3 ? 4 : -1;
    ui::Framebuffer plain;
    ui::render(s, plain);
    for (int line = -1; line < static_cast<int>(ui::kLines); ++line) {
      for (std::size_t col = 0; col < ui::kCols; ++col) {
        if (look == 4) s.cursor = static_cast<std::int8_t>(line);
        if (look == 4) s.mark_line = -1;
        if (look == 4) ui::render(s, plain);
        s.mark_line = static_cast<std::int8_t>(line);
        s.mark_col = static_cast<std::uint8_t>(col);
        ui::Framebuffer fb;
        ui::render(s, fb);
        const bool big = s.big && line < 2;
        const std::size_t scale = big ? 2U : 1U;
        const std::size_t at = static_cast<std::size_t>(line);
        const std::size_t y0 = 13U + (s.big ? (big ? 17U * at : 34U + 9U * (at - 2U)) : 9U * at);
        const std::size_t x0 = 2U + 6U * scale * col;
        // Not on the screen: no such line or character, or under the progress bar.
        const bool drawn = line >= 0 && x0 + 6U * scale <= ui::kWidth && col < std::strlen(s.lines[line]) &&
                           y0 + (big ? 17U : 9U) <= (s.progress == 0xFF ? 128U : 123U);
        bool same = true;
        bool inverted = true;
        for (std::size_t y = 0; y < ui::kHeight; ++y) {
          for (std::size_t x = 0; x < ui::kWidth; ++x) {
            const bool in = drawn && x + 1U >= x0 && x < x0 + 6U * scale && y + 1U >= y0 && y < y0 + 8U * scale;
            if (in) inverted = inverted && fb.get(x, y) != plain.get(x, y);
            else same = same && fb.get(x, y) == plain.get(x, y);
          }
        }
        CHECK(same);
        CHECK(inverted);
      }
    }
    s.mark_line = -1;
  }
  s.mark_line = 1;
  s.mark_col = 2;
  CHECK(s.contains("g_\x7F" "pM") && s.contains("TITLE"));
  s.clear();
  CHECK(s.mark_line == -1 && s.mark_col == 0U);
}

void show_chars_rules() {
  char out[ui::kCols + 1U];
  std::memset(out, 'x', sizeof(out));
  CHECK_EQ(ui::show_chars(" a b ", 5, out), 5U);
  CHECK(std::strcmp(out, "\x7F" "a\x7F" "b\x7F") == 0);
  CHECK_EQ(ui::show_chars("0123456789ABC", 13, out), 10U);
  CHECK(std::strcmp(out, "0123456789") == 0);
  CHECK_EQ(ui::show_chars("abcdef", 3, out), 3U);
  CHECK(std::strcmp(out, "abc") == 0);
  CHECK_EQ(ui::show_chars("ab", 9, out), 2U);
  CHECK(std::strcmp(out, "ab") == 0);
  CHECK_EQ(ui::show_chars("", 0, out), 0U);
  CHECK_EQ(out[0], '\0');
}

// ------------------------------------------------------------------ font

int pixels_apart(const std::uint8_t* a, const std::uint8_t* b) {
  int n = 0;
  for (int i = 0; i < 5; ++i) {
    for (unsigned d = static_cast<unsigned>(a[i] ^ b[i]); d != 0U; d >>= 1U) n += static_cast<int>(d & 1U);
  }
  return n;
}

void glyphs() {
  // People check a password by reading it: no two characters one pixel apart.
  for (int a = 0; a < 95; ++a) {
    for (int b = a + 1; b < 95; ++b) CHECK(pixels_apart(knd::kFont5x7[a], knd::kFont5x7[b]) >= 2);
  }
  auto apart = [](char a, char b) { return pixels_apart(knd::kFont5x7[a - ' '], knd::kFont5x7[b - ' ']); };
  CHECK(apart('l', 'I') >= 6 && apart('l', '1') >= 6 && apart('l', '|') >= 6 && apart('!', '|') >= 5);
  CHECK(apart('(', '<') >= 5 && apart('(', '{') >= 5 && apart('{', '<') >= 5);

  // The marks are drawn, whether char is signed (x86) or not (ARM), and the
  // codes around them are blank.
  auto draws = [](char c, const std::uint8_t* want) {
    ui::Screen s;
    s.add(std::string(1, c).c_str());
    ui::Framebuffer fb;
    ui::render(s, fb);
    for (std::size_t x = 0; x < 6; ++x) {
      for (std::size_t y = 0; y < 8; ++y) {
        const bool on = x < 5U && ((want[x] >> y) & 1U) != 0U;
        CHECK(fb.get(2U + x, 13U + y) == on);
      }
    }
  };
  draws(ui::kGlyphSpace, knd::kFontMarks5x7[0]);
  draws(ui::kGlyphUp, knd::kFontMarks5x7[1]);
  draws(ui::kGlyphEnter, knd::kFontMarks5x7[2]);
  draws(ui::kGlyphDown, knd::kFontMarks5x7[3]);
  draws('~', knd::kFont5x7[94]);
  draws(' ', knd::kFont5x7[0]);
  draws('\x83', knd::kFont5x7[0]);
  draws('\xFF', knd::kFont5x7[0]);
  draws('\x1F', knd::kFont5x7[0]);
}

// ------------------------------------------------------------------ model

struct Rng {
  std::uint32_t s = 0x2545F491U;
  std::uint32_t below(std::uint32_t n) {
    s ^= s << 13U;
    s ^= s >> 17U;
    s ^= s << 5U;
    return s % n;
  }
};

// The same rules, written with strings instead of indexes.
struct Model {
  std::string all, left, text;
  std::size_t max = 0;
  std::size_t at = 0;  // the caret or the mark
  bool marking = false;

  void start(Set s, std::size_t m, const std::string& initial) {
    all = left = set_chars(s);
    max = std::min(m, TextPicker::kMaxLen);
    text.clear();
    for (char c : initial) {
      if (all.find(c) != std::string::npos && text.size() < max) text += c;
    }
    at = text.size();
    marking = false;
  }
  void start_fix() {
    left = all;
    marking = !text.empty();
    at = marking && text.size() == max ? max - 1U : text.size();
  }
  Event mark(Btn b, int row) {
    const int cells = static_cast<int>(text.size() + (text.size() < max ? 1U : 0U));
    int to = static_cast<int>(at);
    if (b == Btn::kEnterLong || b == Btn::kBack) return Event::kDone;
    if (b == Btn::kEnter) {
      if (at < text.size()) text.erase(at, 1);
      marking = false;
      return Event::kNone;
    }
    if (b == Btn::kUp) to = (to + cells - 1) % cells;
    if (b == Btn::kDown) to = (to + 1) % cells;
    if (b == Btn::kUpLong) to = std::max(to - row, 0);
    if (b == Btn::kDownLong) to = std::min(to + row, cells - 1);
    at = static_cast<std::size_t>(to);
    return Event::kNone;
  }
  void sizes(std::size_t n[3]) const {
    if (left.size() == 95U) {
      n[0] = n[1] = 26U;
    } else if (left.size() == 43U) {
      n[0] = 10U;
      n[1] = 16U;
    } else {
      n[0] = left.size() / 3U + (left.size() % 3U > 0U ? 1U : 0U);
      n[1] = left.size() / 3U + (left.size() % 3U > 1U ? 1U : 0U);
    }
    n[2] = left.size() - n[0] - n[1];
  }
  Event press(Btn b) {
    if (marking) return mark(b, all.size() == 32U ? 8 : 10);
    const bool half = left.size() != all.size();
    if (b == Btn::kEnterLong && !half) return text.empty() ? Event::kNone : Event::kDone;
    if (b == Btn::kBack) {
      if (!half && text.empty()) return Event::kLeave;
      if (!half && at == 0U) return Event::kDone;
      if (!half) text.erase(--at, 1);
      left = all;
      return Event::kNone;
    }
    if (text.size() == max) return Event::kNone;
    std::size_t n[3];
    sizes(n);
    const std::size_t g =
        b == Btn::kEnter || b == Btn::kEnterLong ? 1U : ((b == Btn::kUp || b == Btn::kUpLong) ? 0U : 2U);
    const std::string part = left.substr(g == 0U ? 0U : (g == 1U ? n[0] : n[0] + n[1]), n[g]);
    if (part.size() == 1U) {
      text.insert(at++, part);
      left = all;
    } else if (!part.empty()) {
      left = part;
    }
    return Event::kNone;
  }
};

void random_presses() {
  static constexpr Btn kPicks[5] = {Btn::kUp, Btn::kEnter, Btn::kDown, Btn::kUpLong, Btn::kDownLong};
  Rng rng;
  TextPicker p;
  Model m;
  Set set = Set::kText;
  p.start(Set::kText, 64);
  m.start(Set::kText, 64, "");
  std::size_t longest = 0;
  int full = 0;
  int marked = 0;
  int middle = 0;
  bool same = true;
  for (int i = 0; i < 300000 && same; ++i) {
    const std::uint32_t r = rng.below(1000U);
    if (r < 2U) {  // a new text, sometimes from the old one
      set = kSets[rng.below(3U)];
      const std::size_t max = 1U + rng.below(70U);
      const std::string from = rng.below(2U) == 0U ? "" : m.text;
      m.start(set, max, from);
      p.start(set, max, from.empty() ? nullptr : p.text());
    } else if (r < 3U) {
      m.text.clear();
      m.left = m.all;
      m.at = 0;
      m.marking = false;
      p.wipe();
    } else if (r < 20U) {
      m.start_fix();
      p.start_fix();
    } else {
      const Btn b = r < 60U ? Btn::kBack : (r < 80U ? Btn::kEnterLong : kPicks[rng.below(5U)]);
      same = same && p.press(b) == m.press(b);
    }
    same = same && p.length() == m.text.size() && p.length() <= p.max_len() && p.max_len() <= TextPicker::kMaxLen;
    same = same && std::memcmp(p.text(), m.text.c_str(), m.text.size() + 1U) == 0 && clean_tail(p);
    same = same && p.mid_choice() == (m.left.size() != m.all.size()) && p.marking() == m.marking;
    if (i % 8 == 0) same = same && screen_at(p, set, m.at);  // shows where the caret or the mark is
    std::size_t n[3] = {};
    if (!m.marking) m.sizes(n);  // no groups to pick from while marking
    std::size_t at = 0;
    for (int g = 0; g < 3 && same; ++g) {
      std::size_t got = 0;
      const char* c = p.group(g, got);
      same = got == n[g] && std::memcmp(c, m.left.data() + at, got) == 0;
      at += n[g];
    }
    if (p.length() > 0U) same = same && m.all.find(p.text()[p.length() - 1U]) != std::string::npos;
    longest = std::max(longest, p.length());
    full += p.length() == p.max_len() ? 1 : 0;
    marked += m.marking ? 1 : 0;
    middle += !m.marking && m.at < m.text.size() ? 1 : 0;
    if (!same) std::printf("  differs from the model after %d presses\n", i + 1);
  }
  CHECK(same);
  CHECK_EQ(longest, TextPicker::kMaxLen);  // the run did reach the limits
  CHECK(full > 1000 && marked > 1000 && middle > 1000);
}

}  // namespace

int main() {
  every_character();
  typing_effort();
  groups();
  back_done_leave();
  long_presses();
  fix_every_place();
  mark_moves();
  fix_rules();
  max_length();
  initial_text();
  wipe_leaves_nothing();
  screens();
  fix_screens();
  one_character_highlight();
  show_chars_rules();
  glyphs();
  random_presses();
  return check::finish("test_text_picker");
}
