#pragma once
// Key input building blocks: 3-button decoder, press-sequence PIN entry,
// password generator, and the recently-used counter that is saved at most once
// a week (D1). Typing text is in text_picker.hpp.

#include <cstddef>
#include <cstdint>

#include "knd/vault/hal.hpp"
#include "knd/vault/status.hpp"
#include "knd/vault_format.hpp"

namespace knd::vault {
class VaultSession;
}

namespace knd::ui {

// ------------------------------------------------------------------ buttons
// Up (PA0), Enter (PA1), Down (PA4). Short press = on release before
// kLongMs; long press = fires once at kLongMs while held; Up+Down together =
// Back (fires when both have been down for kChordMs, the individual presses are
// dropped). Rolling quickly from one button to the other is two presses, not a
// Back. With one of the two held, each tap of the other is one more Back: that
// is how a run of characters is deleted.
enum class Btn : std::uint8_t { kUp, kDown, kEnter, kUpLong, kDownLong, kEnterLong, kBack };

class ButtonDecoder {
 public:
  static constexpr std::uint32_t kDebounceMs = 20U;
  static constexpr std::uint32_t kLongMs = 600U;
  static constexpr std::uint32_t kChordMs = 30U;
  // A button that has done its work (a hold, or its part of a Back) and comes
  // back this soon was never let go: the contact bounced.
  static constexpr std::uint32_t kBounceMs = 50U;

  // Call on every scan (or EXTI edge) with the debounced-or-raw levels.
  // Returns the number of events written to out[] (0..2).
  std::size_t update(bool up, bool down, bool enter, std::uint32_t now_ms, Btn out[2]) noexcept;

 private:
  struct Key {
    bool down = false;
    bool long_sent = false;
    bool eaten = false;  // part of a chord, or long already sent
    std::uint32_t since = 0;
    std::uint32_t up_at = 0;
  };
  Key k_[3];
  bool chord_ = false;           // this chord has given its Back
  bool chord_end_seen_ = false;  // chord_end_ is set: a chord just ended
  std::uint32_t chord_end_ = 0;
};

// ------------------------------------------------------------------ PIN
// D2: the PIN is a blind sequence of presses. Symbols: Up, Down, Enter and
// Up/Down/Enter long = 6 symbols. Security D2 (Roshan, 2026-12-13): every new
// PIN is 10 presses with long press on (6^10 = 60 M PINs); the 3-symbol and
// 8-press options are gone. Entry submits itself at the last press. Back
// (Up+Down) clears what was typed without costing a try.
inline constexpr std::size_t kPinMinLen = 10U;
inline constexpr std::size_t kPinMaxLen = 10U;

class PinEntry {
 public:
  void start(std::size_t length, bool long_press) noexcept;
  // Returns true when the PIN is complete (buffer() holds `length` bytes).
  bool press(Btn b) noexcept;
  void clear() noexcept;
  std::size_t typed() const noexcept { return n_; }
  std::size_t length() const noexcept { return len_; }
  const std::uint8_t* buffer() const noexcept { return buf_; }
  bool long_press() const noexcept { return long_; }

 private:
  std::uint8_t buf_[kPinMaxLen] = {};
  std::size_t n_ = 0;
  std::size_t len_ = kPinMinLen;
  bool long_ = true;
};

// ------------------------------------------------------------------ generator
enum class Recipe : std::uint8_t { kFull20, kAlnum16, kPassphrase, kPin6 };
inline constexpr std::size_t kRecipeCount = 4U;
const char* recipe_name(Recipe r) noexcept;
// Fills out[28] (NUL-padded, as EntryPlaintext::password). Uniform choices by
// rejection sampling. Passphrase = 5 BIP-39 words cut to their unique first 4
// letters, capitalised, joined by '-' (24 chars, 55 bits).
[[nodiscard]] bool generate_password(Recipe r, knd::hal::ITrng& trng, char out[28]) noexcept;

// ------------------------------------------------------------------ recents
// D1: usage counts live in RAM (they survive STOP2) and are written back at
// most once a week, or when the entry is saved anyway. A pulled battery
// loses at most a week of "recent" ordering, never an entry.
class UsageTracker {
 public:
  static constexpr std::uint32_t kFlushPeriodS = 7U * 24U * 3600U;
  void reset(std::uint64_t now_utc) noexcept;
  void note_use(std::uint16_t slot) noexcept;
  std::uint16_t pending(std::uint16_t slot) const noexcept { return slot < kMaxEntries ? add_[slot] : 0U; }
  void forget(std::uint16_t slot) noexcept { if (slot < kMaxEntries) add_[slot] = 0U; }
  bool due(std::uint64_t now_utc) const noexcept;
  // Adds the pending counts into the stored entries (one write per changed
  // entry). Stops at the first error (e.g. low battery) and keeps the rest.
  [[nodiscard]] knd::vault::Status flush(knd::vault::VaultSession& s, std::uint64_t now_utc) noexcept;

 private:
  static constexpr std::size_t kMaxEntries = 496U;
  std::uint16_t add_[kMaxEntries] = {};
  std::uint64_t last_flush_ = 0;
};

}  // namespace knd::ui
