#include "knd/vault/bip39.hpp"

#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::bip39 {

namespace {
// 2048 words x 8 bytes, zero-padded (16 KB of flash).
constexpr char kList[kWordCount * kMaxWordLen + 1U] =
#include "bip39_english.inc"
    ;

const char* raw(std::uint16_t i) noexcept { return kList + static_cast<std::size_t>(i) * kMaxWordLen; }

std::size_t raw_len(std::uint16_t i) noexcept {
  const char* w = raw(i);
  std::size_t n = 0;
  while (n < kMaxWordLen && w[n] != '\0') ++n;
  return n;
}

// <0, 0, >0 comparing the first `len` letters of word i with `prefix`
// (a word shorter than the prefix compares by its own letters, then as less).
int cmp_prefix(std::uint16_t i, const char* prefix, std::size_t len) noexcept {
  const char* w = raw(i);
  for (std::size_t k = 0; k < len; ++k) {
    const char a = k < kMaxWordLen ? w[k] : '\0';
    if (a != prefix[k]) return a < prefix[k] ? -1 : 1;
  }
  return 0;
}
}  // namespace

std::size_t word(std::uint16_t i, char out[kMaxWordLen + 1U]) noexcept {
  if (i >= kWordCount) {
    out[0] = '\0';
    return 0;
  }
  const std::size_t n = raw_len(i);
  std::memcpy(out, raw(i), n);
  out[n] = '\0';
  return n;
}

void prefix_range(const char* prefix, std::size_t len, std::uint16_t& first, std::uint16_t& last) noexcept {
  // Lower bound: first word >= prefix.
  std::size_t lo = 0, hi = kWordCount;
  while (lo < hi) {
    const std::size_t mid = (lo + hi) / 2U;
    if (cmp_prefix(static_cast<std::uint16_t>(mid), prefix, len) < 0) lo = mid + 1U; else hi = mid;
  }
  first = static_cast<std::uint16_t>(lo);
  hi = kWordCount;
  while (lo < hi) {
    const std::size_t mid = (lo + hi) / 2U;
    if (cmp_prefix(static_cast<std::uint16_t>(mid), prefix, len) <= 0) lo = mid + 1U; else hi = mid;
  }
  last = static_cast<std::uint16_t>(lo);
}

int find(const char* w) noexcept {
  const std::size_t n = std::strlen(w);
  if (n == 0U || n > kMaxWordLen) return -1;
  std::uint16_t first = 0, last = 0;
  prefix_range(w, n, first, last);
  for (std::uint16_t i = first; i < last; ++i) {
    if (raw_len(i) == n) return i;
  }
  return -1;
}

void key_to_words(const std::uint8_t key[kKeyBytes], std::uint16_t idx[kWords]) noexcept {
  std::uint8_t h[32];
  crypto::sha256(key, kKeyBytes, h);
  // 264 bits = key || first checksum byte, read 11 bits at a time (big-endian).
  for (std::size_t w = 0; w < kWords; ++w) {
    std::uint16_t v = 0;
    for (std::size_t b = 0; b < 11U; ++b) {
      const std::size_t bit = w * 11U + b;
      const std::uint8_t byte = bit < 256U ? key[bit / 8U] : h[0];
      v = static_cast<std::uint16_t>((v << 1U) | ((byte >> (7U - bit % 8U)) & 1U));
    }
    idx[w] = v;
  }
  crypto::wipe(h, sizeof(h));
}

bool words_to_key(const std::uint16_t idx[kWords], std::uint8_t key[kKeyBytes]) noexcept {
  std::memset(key, 0, kKeyBytes);
  std::uint8_t check = 0;
  for (std::size_t w = 0; w < kWords; ++w) {
    if (idx[w] >= kWordCount) return false;
    for (std::size_t b = 0; b < 11U; ++b) {
      const std::size_t bit = w * 11U + b;
      const std::uint8_t v = static_cast<std::uint8_t>((idx[w] >> (10U - b)) & 1U);
      if (bit < 256U) {
        key[bit / 8U] = static_cast<std::uint8_t>(key[bit / 8U] | (v << (7U - bit % 8U)));
      } else {
        check = static_cast<std::uint8_t>(check | (v << (7U - bit % 8U)));
      }
    }
  }
  std::uint8_t h[32];
  crypto::sha256(key, kKeyBytes, h);
  const bool ok = h[0] == check;
  crypto::wipe(h, sizeof(h));
  if (!ok) crypto::wipe(key, kKeyBytes);
  return ok;
}

// ------------------------------------------------------------------ WordEntry

void WordEntry::reset(std::size_t target) noexcept {
  crypto::wipe(idx_, sizeof(idx_));
  crypto::wipe(typed_, sizeof(typed_));
  n_words_ = 0;
  n_typed_ = 0;
  target_ = (target == 0U || target > kWords) ? kWords : target;
  floor_ = 0;
  refresh();
}

void WordEntry::preload(const std::uint16_t* first, std::size_t n) noexcept {
  reset(kWords);
  if (first == nullptr || n >= kWords) return;
  for (std::size_t i = 0; i < n; ++i) {
    if (first[i] >= kWordCount) {  // not a word: preload nothing
      reset(kWords);
      return;
    }
    idx_[i] = first[i];
  }
  n_words_ = n;
  floor_ = n;
  refresh();
}

bool WordEntry::letter_ok(char c) const noexcept {
  if (n_typed_ >= kMaxWordLen) return false;
  char p[kMaxWordLen + 1U];
  std::memcpy(p, typed_, n_typed_);
  p[n_typed_] = c;
  std::uint16_t f = 0, l = 0;
  prefix_range(p, n_typed_ + 1U, f, l);
  return l > f;
}

void WordEntry::refresh() noexcept {
  if (n_words_ >= target_) {
    mode_ = Mode::kDone;
    return;
  }
  prefix_range(typed_, n_typed_, first_, last_);
  pos_ = 0;
  const std::uint16_t count = static_cast<std::uint16_t>(last_ - first_);
  // A list once few words are left, or after 3 letters (so short words that
  // are the prefix of longer ones, like "act", can still be picked).
  mode_ = (n_typed_ > 0U && (count <= kListMax || n_typed_ >= 3U)) ? Mode::kList : Mode::kLetters;
  letter_ = 'a';
  if (mode_ == Mode::kLetters && !letter_ok(letter_)) step_letter(1);
}

void WordEntry::step_letter(int dir) noexcept {
  for (int k = 0; k < 26; ++k) {
    letter_ = static_cast<char>('a' + ((letter_ - 'a' + dir + 26) % 26));
    if (letter_ok(letter_)) return;
  }
}

void WordEntry::next() noexcept {
  if (mode_ == Mode::kLetters) {
    step_letter(1);
  } else if (mode_ == Mode::kList) {
    pos_ = static_cast<std::uint16_t>((pos_ + 1U) % list_count());
  }
}

void WordEntry::prev() noexcept {
  if (mode_ == Mode::kLetters) {
    step_letter(-1);
  } else if (mode_ == Mode::kList) {
    pos_ = static_cast<std::uint16_t>((pos_ + list_count() - 1U) % list_count());
  }
}

void WordEntry::select() noexcept {
  if (mode_ == Mode::kLetters) {
    if (!letter_ok(letter_)) return;
    typed_[n_typed_++] = letter_;
    typed_[n_typed_] = '\0';
    refresh();
  } else if (mode_ == Mode::kList) {
    idx_[n_words_++] = static_cast<std::uint16_t>(first_ + pos_);
    crypto::wipe(typed_, sizeof(typed_));
    n_typed_ = 0;
    refresh();
  }
}

bool WordEntry::back() noexcept {
  if (n_typed_ > 0U) {
    typed_[--n_typed_] = '\0';
    refresh();
    return true;
  }
  if (n_words_ > floor_) {
    idx_[--n_words_] = 0;
    refresh();
    return true;
  }
  return false;
}

bool WordEntry::key(std::uint8_t out[kKeyBytes]) const noexcept {
  if (n_words_ != kWords) return false;
  return words_to_key(idx_, out);
}

}  // namespace knd::bip39
