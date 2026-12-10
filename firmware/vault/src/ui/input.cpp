#include "knd/vault/ui/input.hpp"

#include <cstring>

#include "knd/vault/bip39.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/vault_session.hpp"

namespace knd::ui {

// ------------------------------------------------------------------ buttons

std::size_t ButtonDecoder::update(bool up, bool down, bool enter, std::uint32_t now_ms, Btn out[2]) noexcept {
  std::size_t n = 0;
  const bool lv[3] = {up, down, enter};
  static constexpr Btn kShort[3] = {Btn::kUp, Btn::kDown, Btn::kEnter};
  static constexpr Btn kLong[3] = {Btn::kUpLong, Btn::kDownLong, Btn::kEnterLong};
  for (int i = 0; i < 3; ++i) {
    Key& k = k_[i];
    if (lv[i] && !k.down) {
      k = Key{true, false, false, now_ms};
    } else if (!lv[i] && k.down) {
      k.down = false;
      if (!k.eaten && now_ms - k.since >= kDebounceMs && n < 2U) out[n++] = kShort[i];
    }
  }
  // Up + Down together = Back, once, and neither counts on its own.
  if (k_[0].down && k_[1].down && !chord_) {
    chord_ = true;
    k_[0].eaten = k_[1].eaten = true;
    if (n < 2U) out[n++] = Btn::kBack;
  }
  if (!k_[0].down && !k_[1].down) chord_ = false;
  for (int i = 0; i < 3; ++i) {
    Key& k = k_[i];
    if (k.down && !k.eaten && !k.long_sent && now_ms - k.since >= kLongMs) {
      k.long_sent = true;
      k.eaten = true;
      if (n < 2U) out[n++] = kLong[i];
    }
  }
  return n;
}

// ------------------------------------------------------------------ PIN

void PinEntry::start(std::size_t length, bool long_press) noexcept {
  clear();
  len_ = length < kPinMinLen ? kPinMinLen : (length > kPinMaxLen ? kPinMaxLen : length);
  long_ = long_press;
}

void PinEntry::clear() noexcept {
  knd::crypto::wipe(buf_, sizeof(buf_));
  n_ = 0;
}

bool PinEntry::press(Btn b) noexcept {
  if (b == Btn::kBack) {
    clear();
    return false;
  }
  std::uint8_t sym = 0;
  switch (b) {
    case Btn::kUp: sym = 'U'; break;
    case Btn::kDown: sym = 'D'; break;
    case Btn::kEnter: sym = 'E'; break;
    case Btn::kUpLong: sym = 'u'; break;
    case Btn::kDownLong: sym = 'd'; break;
    case Btn::kEnterLong: sym = 'e'; break;
    default: return false;
  }
  if (!long_ && sym >= 'a') return false;  // long press switched off: ignored
  if (n_ < len_) buf_[n_++] = sym;
  return n_ == len_;
}

// ------------------------------------------------------------------ text

void SplitPicker::start() noexcept {
  std::memset(text_, 0, sizeof(text_));
  n_ = 0;
  lo_ = 0;
  hi_ = std::strlen(kCharset);
}

bool SplitPicker::press(Btn b) noexcept {
  const std::size_t all = std::strlen(kCharset);
  if (b == Btn::kEnter) return n_ > 0U;
  if (b == Btn::kBack) {
    if (hi_ - lo_ != all) {  // mid-choice: start the character over
      lo_ = 0;
      hi_ = all;
    } else if (n_ > 0U) {
      text_[--n_] = '\0';
    }
    return false;
  }
  if (b == Btn::kUp) {
    hi_ = mid();
  } else if (b == Btn::kDown) {
    lo_ = mid();
  } else {
    return false;
  }
  if (hi_ - lo_ == 1U) {
    if (n_ < kMaxLen) text_[n_++] = kCharset[lo_];
    lo_ = 0;
    hi_ = all;
  }
  return false;
}

// ------------------------------------------------------------------ generator

namespace {
// Uniform value in [0, n) from the TRNG (rejection sampling on one byte or two).
bool uniform(knd::hal::ITrng& trng, std::uint32_t n, std::uint32_t& out) noexcept {
  const std::uint32_t range = n <= 256U ? 256U : 65536U;
  const std::uint32_t limit = range - (range % n);
  for (int tries = 0; tries < 64; ++tries) {
    std::uint8_t b[2] = {};
    if (!trng.fill(b, n <= 256U ? 1U : 2U)) return false;
    const std::uint32_t v = n <= 256U ? b[0] : (static_cast<std::uint32_t>(b[0]) << 8U) | b[1];
    if (v < limit) {
      out = v % n;
      return true;
    }
  }
  return false;
}
}  // namespace

const char* recipe_name(Recipe r) noexcept {
  switch (r) {
    case Recipe::kFull20: return "20 FULL";
    case Recipe::kAlnum16: return "16 ALNUM";
    case Recipe::kPassphrase: return "PHRASE";
    case Recipe::kPin6: return "PIN 6";
  }
  return "?";
}

bool generate_password(Recipe r, knd::hal::ITrng& trng, char out[28]) noexcept {
  std::memset(out, 0, 28);
  static constexpr char kAlnum[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
  std::uint32_t v = 0;
  switch (r) {
    case Recipe::kFull20:
      for (int i = 0; i < 20; ++i) {
        if (!uniform(trng, 94U, v)) return false;  // '!'..'~': every printable except space
        out[i] = static_cast<char>('!' + v);
      }
      return true;
    case Recipe::kAlnum16:
      for (int i = 0; i < 16; ++i) {
        if (!uniform(trng, sizeof(kAlnum) - 1U, v)) return false;
        out[i] = kAlnum[v];
      }
      return true;
    case Recipe::kPassphrase: {
      std::size_t n = 0;
      for (int w = 0; w < 5; ++w) {
        if (!uniform(trng, 2048U, v)) return false;
        char word[knd::bip39::kMaxWordLen + 1U];
        knd::bip39::word(static_cast<std::uint16_t>(v), word);
        if (w > 0) out[n++] = '-';
        for (std::size_t k = 0; k < 4U && word[k] != '\0'; ++k) {
          out[n++] = k == 0U ? static_cast<char>(word[k] - 'a' + 'A') : word[k];
        }
      }
      return true;
    }
    case Recipe::kPin6:
      for (int i = 0; i < 6; ++i) {
        if (!uniform(trng, 10U, v)) return false;
        out[i] = static_cast<char>('0' + v);
      }
      return true;
  }
  return false;
}

// ------------------------------------------------------------------ recents

void UsageTracker::reset(std::uint64_t now_utc) noexcept {
  std::memset(add_, 0, sizeof(add_));
  last_flush_ = now_utc;
}

void UsageTracker::note_use(std::uint16_t slot) noexcept {
  if (slot < kMaxEntries && add_[slot] != 0xFFFFU) ++add_[slot];
}

bool UsageTracker::due(std::uint64_t now_utc) const noexcept {
  bool any = false;
  for (auto a : add_) any = any || a != 0U;
  return any && (now_utc < last_flush_ || now_utc - last_flush_ >= kFlushPeriodS);
}

knd::vault::Status UsageTracker::flush(knd::vault::VaultSession& s, std::uint64_t now_utc) noexcept {
  using knd::vault::Status;
  for (std::uint16_t slot = 0; slot < kMaxEntries; ++slot) {
    if (add_[slot] == 0U) continue;
    knd::vault::EntryPlaintext e{};
    Status st = s.read_entry(slot, e);
    if (st == Status::kOk) {
      const std::uint32_t sum = static_cast<std::uint32_t>(e.usage_count) + add_[slot];
      e.usage_count = static_cast<std::uint16_t>(sum > 0xFFFFU ? 0xFFFFU : sum);
      st = s.write_entry(slot, e);
    } else if (st == Status::kEmpty) {
      st = Status::kOk;  // deleted since: nothing to save
    }
    knd::crypto::wipe(&e, sizeof(e));
    if (st != Status::kOk) return st;
    add_[slot] = 0;
  }
  last_flush_ = now_utc;
  return Status::kOk;
}

}  // namespace knd::ui
