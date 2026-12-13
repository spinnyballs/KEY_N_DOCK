#pragma once
// 24-word Backup Key (BIP-39, English list) and a letter-wheel word picker.
//
// The Backup Key is the 256-bit secret behind the words: 24 words = 256 bits
// of key + 8 bits of SHA-256 checksum, so a mistyped word is caught before any
// crypto runs. (This is the BIP-39 *entropy*; the BIP-39 seed/PBKDF2 step is
// not used.) The list is sorted and every word is unique in its first 4
// letters, so a picker never needs more than 4 letters.
//
// Used by the Key (provisioning, fallback entry, Soft Lock override) and by
// the Dock (normal 24-word entry for Restore, protocols.md §3.2).

#include <cstddef>
#include <cstdint>

namespace knd::bip39 {

inline constexpr std::size_t kWordCount = 2048U;
inline constexpr std::size_t kMaxWordLen = 8U;
inline constexpr std::size_t kWords = 24U;
inline constexpr std::size_t kKeyBytes = 32U;

// Word `i` (0..2047), copied NUL-terminated into out[9]. Returns its length.
std::size_t word(std::uint16_t i, char out[kMaxWordLen + 1U]) noexcept;

// Range of word indices [first, last) that start with `prefix` (lower-case
// a-z, `len` letters). Empty range if none.
void prefix_range(const char* prefix, std::size_t len, std::uint16_t& first, std::uint16_t& last) noexcept;

// Index of a whole word, or -1.
int find(const char* w) noexcept;

void key_to_words(const std::uint8_t key[kKeyBytes], std::uint16_t idx[kWords]) noexcept;
// False if the checksum doesn't match (a word was mistyped).
[[nodiscard]] bool words_to_key(const std::uint16_t idx[kWords], std::uint8_t key[kKeyBytes]) noexcept;

// Letter wheel for 3 inputs (Key: Up / Down / Enter, Up+Down = back; Dock
// joystick: up / down / OK, left = back).
//   Letter mode: next/prev scroll a..z (only letters that still lead to a
//   word), select adds the letter. Once <= kListMax words match, or after 3
//   letters, it switches to the list of matching words.
//   List mode: next/prev scroll the matching words, select takes the word.
//   Back removes the last letter; with no letters it removes the previous word.
class WordEntry {
 public:
  static constexpr std::size_t kListMax = 4U;
  enum class Mode : std::uint8_t { kLetters, kList, kDone };

  // `target`: words to enter before kDone (24, or 12 for the Dock's half of
  // a split Restore, security D4).
  void reset(std::size_t target = kWords) noexcept;
  // Split Restore (security D4): the first `n` words came from the Dock; the
  // user types the rest here. back() never removes preloaded words.
  void preload(const std::uint16_t* first, std::size_t n) noexcept;
  std::size_t target() const noexcept { return target_; }
  std::size_t preloaded() const noexcept { return floor_; }
  void next() noexcept;
  void prev() noexcept;
  void select() noexcept;
  // Returns false when there was nothing left to remove (caller may exit).
  bool back() noexcept;

  Mode mode() const noexcept { return mode_; }
  std::size_t words_done() const noexcept { return n_words_; }
  const std::uint16_t* indices() const noexcept { return idx_; }
  // Letters typed for the current word (NUL-terminated).
  const char* typed() const noexcept { return typed_; }
  char current_letter() const noexcept { return letter_; }
  // List mode: the matching words and which one is highlighted.
  std::uint16_t list_first() const noexcept { return first_; }
  std::uint16_t list_count() const noexcept { return static_cast<std::uint16_t>(last_ - first_); }
  std::uint16_t list_pos() const noexcept { return pos_; }
  // All 24 entered and the checksum matches: writes the key.
  [[nodiscard]] bool key(std::uint8_t out[kKeyBytes]) const noexcept;
  void wipe() noexcept { reset(); }

 private:
  void refresh() noexcept;
  bool letter_ok(char c) const noexcept;
  void step_letter(int dir) noexcept;
  std::uint16_t idx_[kWords] = {};
  std::size_t n_words_ = 0;
  std::size_t target_ = kWords;
  std::size_t floor_ = 0;
  char typed_[kMaxWordLen + 1U] = {};
  std::size_t n_typed_ = 0;
  char letter_ = 'a';
  std::uint16_t first_ = 0;
  std::uint16_t last_ = kWordCount;
  std::uint16_t pos_ = 0;
  Mode mode_ = Mode::kLetters;
};

}  // namespace knd::bip39
