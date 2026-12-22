#include "knd/bringup/atecc_setup.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "knd/drivers/atecc608_plan.hpp"
#if defined(KND_ATECC_LOCK)
#include "knd/vault/atecc_limit.hpp"
#include "knd/vault/crypto.hpp"
#if defined(KND_RELEASE)
#error "KND_ATECC_LOCK is for the bring-up image only: the product must not be able to lock a chip"
#endif
#endif

#if defined(__GNUC__) || defined(__clang__)
#define KND_PRINTF_LIKE(fmt_index, args_index) __attribute__((format(printf, fmt_index, args_index)))
#else
#define KND_PRINTF_LIKE(fmt_index, args_index)
#endif

namespace knd::bringup {
namespace {
using drv::Atecc608;
namespace plan = drv::atecc_plan;

constexpr std::size_t kLine = 120U;
constexpr std::size_t kFirstWritable = 16U;  // bytes 0-15 are the serial number and factory bits

// Config bytes 16..127 of an untouched chip, from two blank ATECC608A dumps
// (atecc_facts.md Q11). UNVERIFIED for the 608B: compare with the first real
// dump (E2, P17). Bytes 0-15 differ per chip and are not looked at.
constexpr std::uint8_t kFactory[plan::kConfigBytes] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xC0, 0x00, 0x00, 0x00, 0x83, 0x20, 0x87, 0x20, 0x8F, 0x20, 0xC4, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F,
    0x9F, 0x8F, 0xAF, 0x8F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xAF, 0x8F, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x55, 0x55, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x33, 0x00, 0x33, 0x00, 0x33, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00,
    0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x1C, 0x00};

KND_PRINTF_LIKE(2, 3) void say(const AteccBench& b, const char* fmt, ...) noexcept {
  char line[kLine];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  b.print(line);
}

// The 128 bytes the config zone has to have when it is locked: this chip's own
// first 16, then the factory values with the plan on top.
void intended_config(const std::uint8_t now[plan::kConfigBytes], std::uint8_t want[plan::kConfigBytes]) noexcept {
  std::memcpy(want, kFactory, plan::kConfigBytes);
  std::memcpy(want, now, kFirstWritable);
  plan::apply(want);
}

// First byte that is neither the factory value nor the planned one, or -1.
// A half-done setup passes, another chip or another plan does not.
int first_unexpected(const std::uint8_t now[plan::kConfigBytes], const std::uint8_t want[plan::kConfigBytes]) noexcept {
  if (now[0] != 0x01U) return 0;
  if (now[1] != 0x23U) return 1;
  for (std::size_t i = kFirstWritable; i < plan::kConfigBytes; ++i) {
    if (now[i] != kFactory[i] && now[i] != want[i]) return static_cast<int>(i);
  }
  return -1;
}

const char* lock_text(std::uint8_t v) noexcept {
  return v == plan::kUnlocked ? "unlocked" : v == plan::kLocked ? "LOCKED" : "UNKNOWN VALUE";
}

// Info revision of the ATECC608B: 00 00 60 03 (02 = 608A, 05 = 608C).
bool is_608b(const std::uint8_t rev[4]) noexcept { return rev[2] == 0x60U && rev[3] == 0x03U; }
}  // namespace

bool atecc_show_plan(const AteccBench& b) noexcept {
  std::uint8_t rev[4], now[plan::kConfigBytes], want[plan::kConfigBytes];
  const bool ok = b.se.open() && b.se.info(rev) && b.se.read_config(now);
  const std::uint8_t status = b.se.last_status();
  (void)b.se.sleep();
  if (!ok) {
    say(b, "ERR no usable answer from the chip at 0x60 (status 0x%02x)", status);
    return false;
  }
  say(b, "revision %02x%02x%02x%02x: %s", rev[0], rev[1], rev[2], rev[3],
      is_608b(rev) ? "ATECC608B" : "NOT an ATECC608B, don't use it for this");
  for (std::size_t i = 0; i < plan::kConfigBytes; i += 16U) {
    char hex[3U * 16U + 1U];
    for (std::size_t k = 0; k < 16U; ++k) std::snprintf(hex + 3U * k, 4U, "%02x ", now[i + k]);
    say(b, "%3u: %s", static_cast<unsigned>(i), hex);
  }

  intended_config(now, want);
  char line[kLine];
  std::size_t used = 0;
  unsigned changes = 0;
  for (std::size_t i = kFirstWritable; i < plan::kConfigBytes; ++i) {
    if (i == plan::kOffLockValue || i == plan::kOffLockConfig || now[i] == want[i]) continue;
    // Once locked, the counters (52-67) hold what they have counted.
    if (now[plan::kOffLockConfig] == plan::kLocked && i >= 52U && i <= 67U) continue;
    if (changes == 0U) b.print("bytes that differ from the plan (offset: now -> planned):");
    ++changes;
    const int n = std::snprintf(line + used, sizeof(line) - used, "  %3u: %02x -> %02x", static_cast<unsigned>(i),
                                now[i], want[i]);
    used += static_cast<std::size_t>(n);
    if (used > 96U) {
      b.print(line);
      used = 0;
    }
  }
  if (used != 0U) b.print(line);
  say(b, "%u byte(s) differ from the plan", changes);

  const int factory = plan::first_not_factory(now);
  if (factory == -1) {
    b.print("first_not_factory: -1 (as an untouched chip)");
  } else {
    say(b, "first_not_factory: byte %d is 0x%02x", factory, now[factory]);
  }
  const int odd = first_unexpected(now, want);
  if (now[plan::kOffLockConfig] == plan::kUnlocked && odd != -1) {
    say(b, "setup config would REFUSE this chip: byte %d is 0x%02x, neither factory (0x%02x) nor planned (0x%02x)", odd,
        now[odd], kFactory[odd], want[odd]);
  }
  say(b, "config zone %s, data zone %s", lock_text(now[plan::kOffLockConfig]), lock_text(now[plan::kOffLockValue]));
  b.print("nothing was changed");
  return true;
}

#if defined(KND_ATECC_LOCK)
// ================================================================== the lock image only
namespace {
using hal::SeStatus;
using vault::AteccLimit;

constexpr std::size_t kSnBytes = 9U;
constexpr std::size_t kUserExtraWord = 84U;  // UserExtra, UserExtraAdd, LockValue, LockConfig: not for Write
constexpr std::uint8_t kNumIn[20] = {};  // our share of a nonce, constant as in AteccLimit
constexpr std::uint8_t kEncryptedWrite = Atecc608::kZoneData | Atecc608::kZone32 | Atecc608::kZoneEncrypted;
constexpr std::uint32_t kFirstMatch = AteccLimit::kMatchStep;

bool hex_digit(char c, unsigned& v) noexcept {
  if (c >= '0' && c <= '9') {
    v = static_cast<unsigned>(c - '0');
  } else if (c >= 'a' && c <= 'f') {
    v = static_cast<unsigned>(c - 'a') + 10U;
  } else if (c >= 'A' && c <= 'F') {
    v = static_cast<unsigned>(c - 'A') + 10U;
  } else {
    return false;
  }
  return true;
}

// Exactly 18 hex digits, equal to the serial number in `cfg`.
bool serial_matches(const char* text, const std::uint8_t cfg[plan::kConfigBytes], std::uint8_t sn[kSnBytes]) noexcept {
  std::memcpy(sn, cfg, 4U);
  std::memcpy(sn + 4, cfg + 8, 5U);
  if (text == nullptr || std::strlen(text) != 2U * kSnBytes) return false;
  for (std::size_t i = 0; i < kSnBytes; ++i) {
    unsigned hi = 0, lo = 0;
    if (!hex_digit(text[2U * i], hi) || !hex_digit(text[2U * i + 1U], lo) || sn[i] != ((hi << 4) | lo)) return false;
  }
  return true;
}

// The config as the chip has it after a fresh wake-up. Reading does no harm,
// so a disturbed read gets another go: after a lock this decides what is said.
bool read_back(Atecc608& se, std::uint8_t cfg[plan::kConfigBytes]) noexcept {
  for (unsigned round = 0; round < 3U; ++round) {
    (void)se.sleep();
    if (se.open() && se.read_config(cfg)) return true;
  }
  return false;
}

// Reads the config and compares the typed serial number. Chip left awake.
bool find_chip(const AteccBench& b, const char* serial, std::uint8_t cfg[plan::kConfigBytes],
               std::uint8_t sn[kSnBytes]) noexcept {
  std::uint8_t rev[4];
  if (!b.se.open() || !b.se.info(rev) || !b.se.read_config(cfg)) {
    say(b, "ERR no usable answer from the chip at 0x60 (status 0x%02x). Nothing was changed.", b.se.last_status());
    return false;
  }
  if (!is_608b(rev)) {
    say(b, "ERR revision %02x%02x%02x%02x is not an ATECC608B. Nothing was changed.", rev[0], rev[1], rev[2], rev[3]);
    return false;
  }
  if (!serial_matches(serial, cfg, sn)) {
    b.print("ERR that is not this chip's serial number (18 hex digits, as `atecc` prints it). Nothing was changed.");
    return false;
  }
  return true;
}

// CRC-16 as Atecc608::crc16, but over data that comes in pieces.
void crc16_add(std::uint16_t& crc, const std::uint8_t* data, std::size_t len) noexcept {
  for (std::size_t i = 0; i < len; ++i) {
    for (unsigned bit = 0; bit < 8U; ++bit) {
      const bool flip = ((data[i] >> bit) & 1U) != (static_cast<unsigned>(crc) >> 15);
      crc = static_cast<std::uint16_t>(crc << 1);
      if (flip) crc = static_cast<std::uint16_t>(crc ^ 0x8005U);
    }
  }
}

constexpr std::size_t slot_bytes(unsigned slot) noexcept { return slot < 8U ? 36U : slot == 8U ? 416U : 72U; }

// Before the config lock the chip's Random gives FF FF 00 00 over and over.
bool is_test_pattern(const std::uint8_t r[32]) noexcept {
  for (std::size_t i = 0; i < 32U; ++i) {
    if (r[i] != ((i & 2U) == 0U ? 0xFFU : 0x00U)) return false;
  }
  return true;
}

// 32 bytes nobody can predict who does not control both generators.
bool random_block(const AteccBench& b, std::uint8_t out[32]) noexcept {
  std::uint8_t chip[32] = {};
  const bool ok = b.random(out, 32U) && b.se.refresh() && b.se.random(chip) && !is_test_pattern(chip);
  for (std::size_t i = 0; i < 32U; ++i) out[i] = static_cast<std::uint8_t>(out[i] ^ chip[i]);
  crypto::wipe(chip, sizeof(chip));
  if (!ok) crypto::wipe(out, 32U);
  return ok;
}

// Both generators give something new each time?
bool random_works(const AteccBench& b) noexcept {
  std::uint8_t r[2][32], c[2][32];
  bool ok = b.random(r[0], 32U) && b.random(r[1], 32U) && std::memcmp(r[0], r[1], 32U) != 0;
  ok = ok && b.se.refresh() && b.se.random(c[0]) && b.se.random(c[1]) && std::memcmp(c[0], c[1], 32U) != 0 &&
       !is_test_pattern(c[0]) && !is_test_pattern(c[1]);
  crypto::wipe(r, sizeof(r));
  crypto::wipe(c, sizeof(c));
  return ok;
}

// The owner the bench plays for the hand-over test. Not random on purpose: a
// power cut in the middle would leave a random one in the chip with nobody who
// knows it, and the chip would be lost. This one can be worked out again, so
// the next run finishes the hand-over. It is as public as the factory key.
void bench_root(const std::uint8_t sn[kSnBytes], std::uint8_t root[32]) noexcept {
  static constexpr char kLabel[] = "KND-ATECC-BENCH-v1";
  crypto::Sha256 h;
  h.init();
  h.update(reinterpret_cast<const std::uint8_t*>(kLabel), sizeof(kLabel) - 1U);
  h.update(sn, kSnBytes);
  h.final(root);
}

// Factory key in slots 4 and 5 and 10 tries, whatever a cut run left behind.
// release() with no root rewrites both slots under the factory key and so
// repairs one that was torn; if slot 5 still has the bench owner, the second
// one hands the chip back. Refused by both: a vault owns this chip.
SeStatus restore_factory(AteccLimit& limit, const std::uint8_t sn[kSnBytes]) noexcept {
  SeStatus st = limit.release(nullptr);
  if (st == SeStatus::kOk) return st;
  std::uint8_t root[32];
  bench_root(sn, root);
  const SeStatus second = limit.release(root);
  crypto::wipe(root, sizeof(root));
  return second == SeStatus::kRefused ? st : second;
}

const char* se_text(SeStatus st) noexcept {
  switch (st) {
    case SeStatus::kOk: return "ok";
    case SeStatus::kNoAnswer: return "no usable answer";
    case SeStatus::kRefused: return "refused: another owner's key";
    case SeStatus::kNotConfigured: return "not set up as planned";
    case SeStatus::kWornOut: return "worn out";
  }
  return "?";
}

bool read_count(Atecc608& se, std::uint32_t& count) noexcept {
  for (unsigned round = 0; round < 3U; ++round) {
    if (se.open() && se.counter_read(0U, count)) return true;
  }
  return false;
}

// One hand-over to the bench owner and back. Both key slots get written under
// each other, twice.
bool hand_over_and_back(AteccLimit& limit, const std::uint8_t sn[kSnBytes], const char*& what, SeStatus& st) noexcept {
  std::uint8_t root[32];
  std::uint32_t tries = 0;
  bench_root(sn, root);
  what = "adopt";
  st = limit.adopt(root);
  bool ok = st == SeStatus::kOk;
  if (ok) {
    what = "10 tries after adopt";
    ok = limit.tries_left(tries) && tries == hal::kSeTryWindow;
  }
  if (ok) {
    what = "refill with the old key must be refused";
    st = limit.refill(nullptr);
    ok = st == SeStatus::kRefused;
  }
  if (ok) {
    what = "release";
    st = limit.release(root);
    ok = st == SeStatus::kOk;
  }
  crypto::wipe(root, sizeof(root));
  return ok;
}

// The finished chip, both zones locked. `expected` is what slot 2 has to
// answer to bind(probe), or null when that is no longer known (second run).
bool check_finished(const AteccBench& b, const std::uint8_t sn[kSnBytes], const std::uint8_t probe[32],
                    const std::uint8_t* expected) noexcept {
  static constexpr char kAgain[] = "The locks are done. Run `atecc setup data` again: it repeats only this check.";
  AteccLimit limit(b.se);
  SeStatus st = limit.check_setup();
  if (st != SeStatus::kOk) {
    say(b, "ERR check_setup: %s", se_text(st));
    b.print(kAgain);
    return false;
  }
  st = limit.refill(nullptr);
  if (st == SeStatus::kRefused) st = restore_factory(limit, sn);  // a hand-over test that lost power
  if (st == SeStatus::kRefused) {
    b.print("ERR this chip does not have the factory key: a vault owns it. Nothing was changed.");
    return false;
  }
  if (st != SeStatus::kOk) {
    say(b, "ERR refill with the factory key: %s", se_text(st));
    b.print(kAgain);
    return false;
  }

  std::uint8_t one[32], two[32];
  std::uint32_t before = 0, after = 0;
  bool ok = read_count(b.se, before) && limit.bind(probe, one) && limit.bind(probe, two) && read_count(b.se, after);
  const bool same = ok && crypto::ct_equal(one, two, 32U);
  const bool as_host = ok && (expected == nullptr || crypto::ct_equal(one, expected, 32U));
  crypto::wipe(one, sizeof(one));
  crypto::wipe(two, sizeof(two));
  if (!ok) {
    b.print("ERR bind: no usable answer");
    b.print(kAgain);
    return false;
  }
  if (!same || !as_host || after - before != 2U * AteccLimit::kCountsPerTry) {
    (void)limit.refill(nullptr);
    if (!same) {
      b.print("ERR bind: two different answers to the same input. Don't use this chip.");
    } else if (!as_host) {
      b.print("ERR bind: not the HMAC-SHA256 of what was written to slot 2. Don't use this chip.");
    } else {
      say(b, "ERR two binds cost %lu counts, not %lu: AteccLimit::kCountsPerTry is wrong. Don't lock another chip.",
          static_cast<unsigned long>(after - before), static_cast<unsigned long>(2U * AteccLimit::kCountsPerTry));
    }
    return false;
  }

  st = limit.refill(nullptr);
  const char* what = "refill";
  ok = st == SeStatus::kOk && hand_over_and_back(limit, sn, what, st);
  std::uint32_t tries = 0;
  if (ok) {
    what = "10 tries at the end";
    ok = limit.tries_left(tries) && tries == hal::kSeTryWindow;
  }
  if (!ok) {
    say(b, "ERR owner key test, step \"%s\": %s", what, se_text(st));
    say(b, "back to the factory key: %s", se_text(restore_factory(limit, sn)));
    b.print(kAgain);
    return false;
  }
  say(b, "bind: same answer twice%s, 2 counts. Slots 4 and 5: hand-over and back ok.",
      expected != nullptr ? ", equal to the host's HMAC" : "");
  b.print("OK chip is set up: both zones LOCKED, factory key, 10 tries");
  return true;
}
}  // namespace

// ------------------------------------------------------------------ setup config
bool atecc_setup_config(const AteccBench& b, const char* serial) noexcept {
  std::uint8_t now[plan::kConfigBytes], want[plan::kConfigBytes], sn[kSnBytes];
  if (!find_chip(b, serial, now, sn)) {
    (void)b.se.sleep();
    return false;
  }
  if (now[plan::kOffLockConfig] == plan::kLocked) {
    (void)b.se.sleep();
    const int diff = plan::first_difference(now);
    if (diff == -1) {
      b.print("OK the config zone is LOCKED already, as planned. Nothing to do. Next: atecc setup data <serial>");
      return true;
    }
    say(b, "ERR the config zone is LOCKED and byte %d is not as planned. This chip can't be used.", diff);
    return false;
  }
  intended_config(now, want);
  const int odd = first_unexpected(now, want);
  if (odd != -1 || plan::first_difference(want) != -1) {
    (void)b.se.sleep();
    if (odd != -1) {
      say(b, "ERR byte %d is 0x%02x, neither factory (0x%02x) nor planned (0x%02x). Nothing was changed.", odd,
          now[odd], kFactory[odd], want[odd]);
    } else {
      b.print("ERR the plan contradicts itself. Nothing was changed.");
    }
    return false;
  }

  // Only words that differ, 4 bytes each. Word address = offset / 4.
  unsigned words = 0;
  for (std::size_t at = kFirstWritable; at < plan::kConfigBytes; at += 4U) {
    if (at == kUserExtraWord || std::memcmp(now + at, want + at, 4U) == 0) continue;
    if (!b.se.refresh() ||
        !b.se.write_zone(Atecc608::kZoneConfig, static_cast<std::uint16_t>(at / 4U), want + at, 4U)) {
      const std::uint8_t status = b.se.last_status();
      (void)b.se.sleep();
      say(b, "ERR write of config bytes %u-%u failed (status 0x%02x). Nothing is locked: run it again.",
          static_cast<unsigned>(at), static_cast<unsigned>(at + 3U), status);
      return false;
    }
    ++words;
  }

  std::uint8_t back[plan::kConfigBytes];
  if (!read_back(b.se, back)) {
    (void)b.se.sleep();
    b.print("ERR could not read the config back. Nothing is locked: run it again.");
    return false;
  }
  for (std::size_t i = 0; i < plan::kConfigBytes; ++i) {
    if (back[i] == want[i]) continue;
    (void)b.se.sleep();
    say(b, "ERR byte %u reads 0x%02x after the write, not 0x%02x. Nothing is locked.", static_cast<unsigned>(i),
        back[i], want[i]);
    return false;
  }
  const std::uint16_t crc = Atecc608::crc16(back, sizeof(back));
  say(b, "%u words written, all 128 bytes read back as planned, CRC 0x%04x. Locking the config zone.", words, crc);

  const bool sent = b.se.refresh() && b.se.lock_zone(false, crc);
  const std::uint8_t status = b.se.last_status();
  // Whatever the answer was, the chip's own lock byte says what happened.
  if (!read_back(b.se, back)) {
    (void)b.se.sleep();
    b.print("ERR no answer after the lock command: it may be LOCKED. Power-cycle the Key and run `atecc plan`.");
    return false;
  }
  (void)b.se.sleep();
  if (back[plan::kOffLockConfig] == plan::kUnlocked) {
    say(b, "ERR the chip did not lock (status 0x%02x%s). Nothing is locked: run it again.", status,
        sent ? ", but it said ok" : "");
    return false;
  }
  want[plan::kOffLockConfig] = plan::kLocked;
  if (plan::first_difference(back) != -1 || std::memcmp(back, want, sizeof(want)) != 0) {
    b.print("ERR the config zone is LOCKED but does not read as planned. Don't go on with this chip.");
    return false;
  }
  b.print("OK the config zone is LOCKED, as planned. Next: atecc setup data <serial>");
  return true;
}

// ------------------------------------------------------------------ setup data
namespace {
// Fills all slots and the OTP zone. `crc` ends as the CRC over exactly the
// bytes the chip has room for, slots 0-15 and then OTP. `expected` = what slot
// 2 must answer to bind(probe): the secret itself is gone when this returns.
bool fill_data_zone(const AteccBench& b, const std::uint8_t sn[kSnBytes], const std::uint8_t probe[32],
                    std::uint8_t expected[32], std::uint16_t& crc) noexcept {
  std::uint8_t block[32];
  crc = 0U;
  bool ok = true;
  for (std::uint8_t slot = 0; slot < 16U && ok; ++slot) {
    const std::size_t size = slot_bytes(slot);
    for (std::uint8_t n = 0; 32U * n < size && ok; ++n) {
      std::memset(block, 0, sizeof(block));
      const bool first = n == 0U;
      switch (slot) {
        case plan::kSlotBind:
          if (first) {
            ok = random_block(b, block);
            if (!ok) break;
            std::uint8_t msg[AteccLimit::kBindMessageBytes];
            AteccLimit::bind_message(probe, msg);
            crypto::hmac_sha256(block, 32U, msg, sizeof(msg), expected);
          }
          break;
        case plan::kSlotMatch:
          if (first) AteccLimit::encode_match(kFirstMatch, block);
          break;
        case plan::kSlotOwner:
        case plan::kSlotOwner2:
          if (first) AteccLimit::owner_key(nullptr, sn, block);
          break;
        default:
          ok = random_block(b, block);
          break;
      }
      if (!ok) {
        say(b, "ERR no random numbers for slot %u (status 0x%02x)", slot, b.se.last_status());
        break;
      }
      // Only 32-byte writes work before the data lock. In a slot's last block
      // the bytes past its end go nowhere: they are sent as zeros and not counted.
      const std::size_t used = size - 32U * n < 32U ? size - 32U * n : 32U;
      std::memset(block + used, 0, sizeof(block) - used);
      crc16_add(crc, block, used);
      ok = b.se.refresh() && b.se.write_zone(Atecc608::kZoneData, Atecc608::data_address(slot, n), block, 32U);
      if (!ok) say(b, "ERR write to slot %u block %u failed (status 0x%02x)", slot, n, b.se.last_status());
    }
  }
  std::memset(block, 0, sizeof(block));
  for (std::uint16_t n = 0; n < 2U && ok; ++n) {
    crc16_add(crc, block, sizeof(block));
    ok = b.se.refresh() && b.se.write_zone(Atecc608::kZoneOtp, static_cast<std::uint16_t>(n << 3), block, 32U);
    if (!ok) say(b, "ERR write to OTP block %u failed (status 0x%02x)", n, b.se.last_status());
  }
  crypto::wipe(block, sizeof(block));
  return ok;
}
}  // namespace

bool atecc_setup_data(const AteccBench& b, const char* serial) noexcept {
  static constexpr char kNotLocked[] =
      "The data zone is not locked: run it again (it starts over with new random values).";
  std::uint8_t cfg[plan::kConfigBytes], sn[kSnBytes], probe[32], expected[32];
  if (!find_chip(b, serial, cfg, sn)) {
    (void)b.se.sleep();
    return false;
  }
  if (cfg[plan::kOffLockConfig] != plan::kLocked) {
    (void)b.se.sleep();
    b.print("ERR the config zone is not locked yet: atecc setup config <serial> comes first. Nothing was changed.");
    return false;
  }
  int diff = plan::first_difference(cfg);
  if (diff != -1) {
    (void)b.se.sleep();
    say(b, "ERR config byte %d is not as planned. This chip can't be used. Nothing was changed.", diff);
    return false;
  }
  if (!b.random(probe, sizeof(probe))) {
    (void)b.se.sleep();
    b.print("ERR no random numbers from the STM32. Nothing was changed.");
    return false;
  }
  if (cfg[plan::kOffLockValue] == plan::kLocked) {
    b.print("The data zone is LOCKED already: only checking the chip.");
    return check_finished(b, sn, probe, nullptr);
  }
  if (cfg[plan::kOffLockValue] != plan::kUnlocked) {
    (void)b.se.sleep();
    say(b, "ERR LockValue is 0x%02x, neither locked nor unlocked. Nothing was changed.", cfg[plan::kOffLockValue]);
    return false;
  }
  if (!random_works(b)) {
    (void)b.se.sleep();
    b.print("ERR a random number generator (STM32 or chip) does not work. Nothing was changed.");
    return false;
  }

  std::uint16_t crc = 0U;
  bool ok = fill_data_zone(b, sn, probe, expected, crc);
  if (ok) {
    // The slots can't be read before the lock, the config can: a last look.
    std::uint8_t again[plan::kConfigBytes];
    ok = read_back(b.se, again);
    diff = ok ? plan::first_difference(again) : -1;
    if (!ok) {
      b.print("ERR could not read the config zone again");
    } else if (diff != -1 || std::memcmp(again, cfg, sizeof(cfg)) != 0) {
      b.print("ERR the config zone reads differently now");
      ok = false;
    }
  }
  if (!ok) {
    (void)b.se.sleep();
    crypto::wipe(expected, sizeof(expected));
    b.print(kNotLocked);
    return false;
  }
  say(b, "1208 slot bytes and 64 OTP bytes written, config still as planned, CRC 0x%04x. Locking the data zone.",
      crc);

  const bool sent = b.se.refresh() && b.se.lock_zone(true, crc);
  const std::uint8_t status = b.se.last_status();
  if (!read_back(b.se, cfg)) {
    (void)b.se.sleep();
    b.print("ERR no answer after the lock command: it may be LOCKED. Power-cycle the Key and run it again.");
    return false;
  }
  if (cfg[plan::kOffLockValue] != plan::kLocked) {
    (void)b.se.sleep();
    say(b, "ERR the chip did not lock (status 0x%02x%s): its contents are not what was sent", status,
        sent ? ", but it said ok" : "");
    b.print(kNotLocked);
    return false;
  }
  b.print("The data zone is LOCKED. Checking the chip.");
  return check_finished(b, sn, probe, expected);
}

// ------------------------------------------------------------------ spare test
namespace {
// Commands the driver has no method for (cryptoauthlib calib_command.h).
constexpr std::uint8_t kOpDeriveKey = 0x1CU;
constexpr std::uint8_t kOpCheckMac = 0x28U;
constexpr std::uint8_t kOpGenKey = 0x40U;
constexpr std::uint8_t kOpPrivWrite = 0x46U;
constexpr std::uint8_t kOpAes = 0x51U;

constexpr std::uint8_t kShaStart = 0x00U;
constexpr std::uint8_t kShaReadContext = 0x06U;
constexpr std::uint8_t kShaWriteContext = 0x07U;
constexpr std::uint8_t kEndToTempKey = Atecc608::kShaHmacEnd608;           // answer and TempKey
constexpr std::uint8_t kEndToDigestBuffer = 0x40U | Atecc608::kShaHmacEnd608;
constexpr std::uint8_t kEndOutOnly = Atecc608::kShaTargetOutOnly | Atecc608::kShaHmacEnd608;
constexpr std::uint16_t kKeyInTempKey = 0xFFFFU;
// 4 bytes length, 8 state words, then what is buffered: nothing after a whole block.
constexpr std::size_t kShaContextBytes = 36U;

constexpr std::uint8_t kNonceRandom = 0x00U;
constexpr std::uint8_t kNoncePassThrough = 0x03U;      // 32 bytes into TempKey
constexpr std::uint8_t kNonceToAltKey = 0x83U;         // ... into the alternate key buffer
constexpr std::uint16_t kNonceFromTempKey = 0x8000U;   // param2: hash TempKey instead of a random number

constexpr std::uint8_t kKdfHkdf = 0x40U;               // PRF = 0
constexpr std::uint8_t kKdfFromSlot = 0x02U;           // from TempKey = 0
constexpr std::uint8_t kKdfFromAltKey = 0x03U;
constexpr std::uint8_t kKdfToSlot = 0x08U;             // to TempKey = 0
constexpr std::uint8_t kKdfToBus = 0x10U;
constexpr std::uint8_t kKdfToBusEncrypted = 0x14U;
constexpr std::uint8_t kKdfPrfKey32 = 0x01U;           // details byte 0
constexpr std::uint8_t kKdfMessageInput = 0x02U;
constexpr std::uint8_t kKdfMessageIv = 0x03U;

// Waits in ms: the maxima in cryptoauthlib's table plus about 40 %.
constexpr std::uint32_t kWaitShort = 20U;   // UpdateExtra 10
constexpr std::uint32_t kWaitNonce = 30U;   // 20
constexpr std::uint32_t kWaitSha = 50U;     // 36
constexpr std::uint32_t kWaitKey = 80U;     // MAC 55, CheckMac 40, AES 27, DeriveKey and PrivWrite 50, Lock 35
constexpr std::uint32_t kWaitGenKey = 165U; // 115
constexpr std::uint32_t kWaitKdf = 240U;    // 165
constexpr unsigned kIncrementsPerWake = 8U;

// What the chip made of a command. A refusal only counts as one when the chip
// itself said so: silence and garbage prove nothing.
enum class Got : std::uint8_t { kYes, kNo, kNothing };

class SpareTest {
 public:
  SpareTest(const AteccBench& b, const std::uint8_t sn[kSnBytes]) noexcept : b_(b), se_(b.se), limit_(b.se) {
    std::memcpy(sn_, sn, kSnBytes);
    AteccLimit::owner_key(nullptr, sn_, key_);
  }
  bool run() noexcept;

 private:
  enum class Verdict : std::uint8_t { kPass, kFail, kValue, kNotRun };
  struct Test {
    const char* name;
    bool hard_stop;
    Verdict (SpareTest::*run)() noexcept;
  };
  // An encrypted write as it crosses the bus: what a listener can record.
  struct Sealed {
    std::uint8_t slot, key_slot;
    std::uint8_t rand_out[32], cipher[32], mac[32];
  };
  // Ways to put a value of the host's choice into TempKey.
  enum class Load : std::uint8_t { kNonce8000, kPassThrough, kSha, kKdf };

  // ---- text of the current line
  KND_PRINTF_LIKE(2, 3) void note(const char* fmt, ...) noexcept {
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(text_ + used_, sizeof(text_) - used_, fmt, ap);
    va_end(ap);
    if (n > 0) used_ = used_ + static_cast<std::size_t>(n) < sizeof(text_)
                           ? used_ + static_cast<std::size_t>(n)
                           : sizeof(text_) - 1U;
  }
  Verdict fail_unless(bool ok) const noexcept { return ok ? Verdict::kPass : Verdict::kFail; }

  // ---- chip access
  bool fresh() noexcept { return se_.refresh() || se_.open(); }  // keeps TempKey if the chip was awake
  Got got(bool ok) noexcept {
    status_ = se_.last_status();
    if (ok) return Got::kYes;
    switch (status_) {
      case Atecc608::kStatusExecution:
      case Atecc608::kStatusMiscompare:
      case Atecc608::kStatusParse:
        return Got::kNo;
      default:
        return Got::kNothing;
    }
  }
  Got status_command(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* data, std::size_t len,
                     std::uint32_t max_ms) noexcept {
    std::uint8_t st = 0;
    return got(se_.command(op, p1, p2, data, len, &st, 1U, max_ms));
  }
  Got long_command(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* data, std::size_t len,
                   std::uint32_t max_ms) noexcept;

  bool count(std::uint32_t& c) noexcept { return fresh() && se_.counter_read(0U, c); }
  Got start(std::uint16_t slot) noexcept {
    if (!fresh()) return Got::kNothing;
    return status_command(Atecc608::kOpSha, Atecc608::kShaHmacStart, slot, nullptr, 0U, kWaitSha);
  }
  Got finish(std::uint8_t mode, const std::uint8_t* msg, std::size_t len, std::uint8_t out[32]) noexcept {
    return got(se_.command(Atecc608::kOpSha, mode, static_cast<std::uint16_t>(len), msg, len, out, 32U, kWaitSha));
  }
  Got hmac(std::uint8_t slot, const std::uint8_t* msg, std::size_t len, std::uint8_t out[32]) noexcept {
    return fresh() ? got(se_.hmac(slot, msg, len, out)) : Got::kNothing;
  }
  // The short HMAC most tests use.
  Got ask() noexcept {
    std::uint8_t out[32];
    const Got g = hmac(plan::kSlotBind, msg_, 32U, out);
    crypto::wipe(out, sizeof(out));
    return g;
  }
  Got kdf(std::uint8_t mode, std::uint16_t key_id, std::uint8_t details, std::uint8_t* out,
          std::size_t out_len) noexcept;

  // ---- writes under the factory key
  Got owner_write(std::uint8_t slot, std::uint8_t key_slot, const std::uint8_t plain[32], Sealed* record = nullptr,
                  bool spoil_mac = false) noexcept;
  Got send(const Sealed& w) noexcept {
    return got(se_.write_zone(Atecc608::kZoneData, Atecc608::data_address(w.slot, 0U), w.cipher, 32U, w.mac));
  }
  bool write_match(std::uint32_t match) noexcept {
    std::uint8_t block[32];
    AteccLimit::encode_match(match, block);
    return owner_write(plan::kSlotMatch, plan::kSlotOwner, block) == Got::kYes;
  }
  bool raise(std::uint32_t target) noexcept;
  // Leaves slot 2 exactly `uses` counts.
  bool window(std::uint32_t uses) noexcept {
    std::uint32_t c = 0;
    if (!count(c)) return false;
    match_ = (c + uses + AteccLimit::kMatchStep - 1U) & ~(AteccLimit::kMatchStep - 1U);
    return write_match(match_) && raise(match_ - uses);
  }
  bool match_unchanged(const std::uint8_t want[32]) noexcept {
    std::uint8_t now[32];
    return fresh() && se_.read_data32(plan::kSlotMatch, 0U, now) && std::memcmp(now, want, 32U) == 0;
  }

  // ---- P8b
  bool load_temp_key(Load how, const std::uint8_t rand_out[32], std::uint8_t value[32], Got& g) noexcept;
  Got replay(const Sealed& w, Load how) noexcept;
  Got forge(std::uint8_t slot, std::uint8_t key_slot, const std::uint8_t plain[32], Load how) noexcept;
  static const char* load_name(Load how) noexcept {
    switch (how) {
      case Load::kNonce8000: return "Nonce(8000)";
      case Load::kPassThrough: return "fixed nonce";
      case Load::kSha: return "SHA";
      case Load::kKdf: return "KDF";
    }
    return "?";
  }

  // ---- P6
  static constexpr unsigned kUses = 6U;
  static constexpr unsigned kAesUse = 5U;
  static const char* use_name(unsigned i) noexcept {
    static constexpr const char* kNames[kUses] = {"KDF-HKDF", "KDF-PRF", "MAC", "GenDig", "CheckMac", "AES"};
    return kNames[i];
  }
  Got use_slot2(unsigned i) noexcept;

  Verdict p1() noexcept;
  Verdict p2() noexcept;
  Verdict p3() noexcept;
  Verdict p4() noexcept;
  Verdict p5() noexcept;
  Verdict p6() noexcept;
  Verdict p7() noexcept;
  Verdict p8() noexcept;
  Verdict p8b() noexcept;
  Verdict p11() noexcept;
  Verdict p13() noexcept;
  Verdict p14() noexcept;
  Verdict p15() noexcept;
  Verdict p18() noexcept;
  Verdict p20() noexcept;
  Verdict p21() noexcept;
  Verdict p22() noexcept;
  Verdict p23() noexcept;
  Verdict p24() noexcept;
  Verdict p25() noexcept;

  const AteccBench& b_;
  Atecc608& se_;
  AteccLimit limit_;
  std::uint8_t sn_[kSnBytes] = {};
  std::uint8_t key_[32] = {};  // the factory key: public
  std::uint8_t msg_[AteccLimit::kBindMessageBytes] = {};  // random, no secret
  std::uint32_t match_ = 0;                  // the match value last written
  std::uint8_t status_ = Atecc608::kStatusNone;  // of the last command with a Got
  char text_[kLine - 12U] = {};
  std::size_t used_ = 0;
};

// CheckMac (77 bytes) and PrivWrite (68) don't fit into the driver's packets,
// which are sized for what the product sends. Status answers only.
Got SpareTest::long_command(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* data,
                            std::size_t len, std::uint32_t max_ms) noexcept {
  status_ = Atecc608::kStatusNone;
  std::uint8_t pkt[1U + 7U + 77U] = {};
  const std::size_t n = 7U + len;
  if (n + 1U > sizeof(pkt)) return Got::kNothing;
  pkt[0] = Atecc608::kWordCommand;
  pkt[1] = static_cast<std::uint8_t>(n);
  pkt[2] = op;
  pkt[3] = p1;
  pkt[4] = static_cast<std::uint8_t>(p2);
  pkt[5] = static_cast<std::uint8_t>(p2 >> 8);
  std::memcpy(pkt + 6, data, len);
  const std::uint16_t crc = Atecc608::crc16(pkt + 1, n - 2U);
  pkt[n - 1U] = static_cast<std::uint8_t>(crc);
  pkt[n] = static_cast<std::uint8_t>(crc >> 8);
  if (!b_.bus.write(Atecc608::kAddr, pkt, n + 1U)) return Got::kNothing;
  for (std::uint32_t t = 0; t <= max_ms; ++t) {
    std::uint8_t r[4] = {};
    b_.bus.delay_us(1000U);
    if (!b_.bus.read(Atecc608::kAddr, r, sizeof(r))) continue;
    if (!Atecc608::check_response(r, sizeof(r))) return Got::kNothing;
    status_ = r[1];
    if (status_ == Atecc608::kStatusOk) return Got::kYes;
    // CheckMac answers 1 after it used the key and the digests differ: that is a use.
    if (status_ == Atecc608::kStatusMiscompare) return op == kOpCheckMac ? Got::kYes : Got::kNo;
    return status_ == Atecc608::kStatusExecution || status_ == Atecc608::kStatusParse ? Got::kNo : Got::kNothing;
  }
  return Got::kNothing;
}

// KDF over a 32-byte message. Every one the design worries about has this form.
Got SpareTest::kdf(std::uint8_t mode, std::uint16_t key_id, std::uint8_t details, std::uint8_t* out,
                   std::size_t out_len) noexcept {
  std::uint8_t body[4U + 32U] = {details, 0x00U, 0x00U, 32U};
  std::memcpy(body + 4, msg_, 32U);
  if (details == kKdfMessageIv) body[4] = body[5] = 0x00U;  // what the special rule would look for
  if (out == nullptr) return status_command(Atecc608::kOpKdf, mode, key_id, body, sizeof(body), kWaitKdf);
  return got(se_.command(Atecc608::kOpKdf, mode, key_id, body, sizeof(body), out, out_len, kWaitKdf));
}

Got SpareTest::owner_write(std::uint8_t slot, std::uint8_t key_slot, const std::uint8_t plain[32], Sealed* record,
                           bool spoil_mac) noexcept {
  Sealed w;
  w.slot = slot;
  w.key_slot = key_slot;
  if (!fresh()) return Got::kNothing;
  Got g = got(se_.nonce_random(kNumIn, w.rand_out));
  if (g == Got::kYes) g = got(se_.gendig_data(key_slot));
  if (g != Got::kYes) return g;
  // Slot 3 can be read by anyone, so its content works as a "key" too: that is one of the attacks.
  std::uint8_t temp_key[32], content[32];
  AteccLimit::encode_match(match_, content);
  AteccLimit::session_key(w.rand_out, kNumIn, key_slot, key_slot == plan::kSlotMatch ? content : key_, sn_, temp_key);
  AteccLimit::seal_write(temp_key, kEncryptedWrite, Atecc608::data_address(slot, 0U), sn_, plain, w.cipher, w.mac);
  crypto::wipe(temp_key, sizeof(temp_key));
  if (spoil_mac) w.mac[31] = static_cast<std::uint8_t>(w.mac[31] ^ 0x01U);
  if (record != nullptr) *record = w;
  return send(w);
}

bool SpareTest::raise(std::uint32_t target) noexcept {
  std::uint32_t c = 0;
  if (!count(c)) return false;
  for (unsigned n = 0; c < target; ++n) {
    if (n % kIncrementsPerWake == 0U && !fresh()) return false;
    std::uint32_t next = 0;
    if (!se_.counter_increment(0U, next) || next <= c) return false;
    c = next;
  }
  return c == target;
}

// ---- P1, P24: what one HMAC costs
SpareTest::Verdict SpareTest::p1() noexcept {
  static constexpr std::uint8_t kEnds[3] = {kEndOutOnly, kEndToTempKey, kEndToDigestBuffer};
  std::uint32_t cost[3] = {}, before = 0, after = 0;
  std::uint8_t out[3][32];
  if (!window(12U)) return Verdict::kNotRun;
  for (unsigned i = 0; i < 3U; ++i) {
    if (!count(before) || start(plan::kSlotBind) != Got::kYes || finish(kEnds[i], msg_, 32U, out[i]) != Got::kYes ||
        !count(after)) {
      return Verdict::kNotRun;
    }
    cost[i] = after - before;
  }
  const bool same = std::memcmp(out[0], out[1], 32U) == 0 && std::memcmp(out[0], out[2], 32U) == 0;
  crypto::wipe(out, sizeof(out));
  if (!count(before) || start(plan::kSlotBind) != Got::kYes || !se_.sleep() || !count(after)) return Verdict::kNotRun;
  const std::uint32_t at_start = after - before;
  bool ok = same && at_start == AteccLimit::kCountsPerTry;
  for (const std::uint32_t c : cost) ok = ok && c == AteccLimit::kCountsPerTry;
  note("start alone %lu, whole HMAC %lu/%lu/%lu counts (end C2/02/42)", static_cast<unsigned long>(at_start),
       static_cast<unsigned long>(cost[0]), static_cast<unsigned long>(cost[1]), static_cast<unsigned long>(cost[2]));
  if (!same) note("; answers differ");
  if (!ok) note("; firmware assumes %lu, all at the start", static_cast<unsigned long>(AteccLimit::kCountsPerTry));
  return fail_unless(ok);
}

SpareTest::Verdict SpareTest::p24() noexcept {
  std::uint8_t out[32];
  std::uint32_t c0 = 0, c1 = 0, c2 = 0;
  if (!window(12U) || !count(c0) || hmac(plan::kSlotBind, msg_, 32U, out) != Got::kYes || !count(c1) ||
      hmac(plan::kSlotBind, msg_, sizeof(msg_), out) != Got::kYes || !count(c2)) {
    return Verdict::kNotRun;
  }
  crypto::wipe(out, sizeof(out));
  const std::uint32_t small = c1 - c0, big = c2 - c1;
  note("224 B message costs %lu, 32 B costs %lu: ", static_cast<unsigned long>(big), static_cast<unsigned long>(small));
  if (small != big || big != AteccLimit::kCountsPerTry) {
    note("updates count");
    return Verdict::kFail;
  }
  // bind() itself at the limit.
  std::uint8_t in[32];
  std::memcpy(in, msg_, sizeof(in));
  if (!window(0U)) return Verdict::kNotRun;
  if (limit_.bind(in, out)) {
    note("but bind() answers at the match");
    return Verdict::kFail;
  }
  if (got(false) != Got::kNo) return Verdict::kNotRun;
  note("the same; bind() is refused at the match");
  return Verdict::kPass;
}

// ---- P2, P3, P4, P13, P21, P23: the limit
SpareTest::Verdict SpareTest::p2() noexcept {
  std::uint8_t out[32];
  std::uint32_t c1 = 0, c2 = 0;
  if (!window(1U)) return Verdict::kNotRun;
  const Got last = hmac(plan::kSlotBind, msg_, 32U, out);
  if (last == Got::kNothing || !count(c1)) return Verdict::kNotRun;
  if (last == Got::kNo) {
    note("the last allowed HMAC got no answer (count %lu, match %lu)", static_cast<unsigned long>(c1),
         static_cast<unsigned long>(match_));
    return Verdict::kFail;
  }
  const Got next = start(plan::kSlotBind);
  const std::uint8_t status = status_;
  const Got answer = finish(kEndOutOnly, msg_, 32U, out);
  crypto::wipe(out, sizeof(out));
  if (next == Got::kNothing || answer == Got::kNothing || !count(c2)) return Verdict::kNotRun;
  if (next == Got::kYes || answer == Got::kYes) {
    note("slot 2 STILL WORKS at the match value: there is no limit");
    return Verdict::kFail;
  }
  note("last use answers, the next is refused (0x%02x), count stays %lu = match %lu", status,
       static_cast<unsigned long>(c2), static_cast<unsigned long>(match_));
  return fail_unless(c1 == match_ && c2 == match_);
}

SpareTest::Verdict SpareTest::p3() noexcept {
  std::uint32_t value = 0, c = 0;
  if (!window(0U)) return Verdict::kNotRun;
  const Got g = got(se_.counter_increment(0U, value));
  const std::uint8_t status = status_;
  if (g == Got::kNothing || !count(c)) return Verdict::kNotRun;
  if (g == Got::kYes || c != match_) {
    note("the counter goes past the match (%lu > %lu): anyone could run it to its end", static_cast<unsigned long>(c),
         static_cast<unsigned long>(match_));
    return Verdict::kFail;
  }
  note("Counter(increment) at the match is refused (0x%02x), count stays", status);
  return Verdict::kPass;
}

SpareTest::Verdict SpareTest::p23() noexcept {
  std::uint32_t c = 0;
  if (!count(c)) return Verdict::kNotRun;
  constexpr std::uint32_t kAtLeast = 3U * AteccLimit::kMatchStep;
  if (c < kAtLeast && (!write_match(kAtLeast) || !raise(kAtLeast))) return Verdict::kNotRun;
  if (!count(c)) return Verdict::kNotRun;
  // Far below the count, and as close below it as a match value can be.
  const std::uint32_t low[2] = {AteccLimit::kMatchStep, (c - 1U) & ~(AteccLimit::kMatchStep - 1U)};
  for (const std::uint32_t m : low) {
    if (!write_match(m)) return Verdict::kNotRun;
    const Got g = ask();
    if (g == Got::kNothing) return Verdict::kNotRun;
    if (g == Got::kYes) {
      note("slot 2 WORKS with count %lu above match %lu: one more increment opens it", static_cast<unsigned long>(c),
           static_cast<unsigned long>(m));
      return Verdict::kFail;
    }
  }
  note("HMAC is refused with count %lu above match %lu and %lu", static_cast<unsigned long>(c),
       static_cast<unsigned long>(low[0]), static_cast<unsigned long>(low[1]));
  return Verdict::kPass;
}

SpareTest::Verdict SpareTest::p13() noexcept {
  if (!window(0U)) return Verdict::kNotRun;
  const Got at_limit = ask();
  if (at_limit == Got::kNothing || !write_match(match_ + AteccLimit::kMatchStep)) return Verdict::kNotRun;
  const Got after = ask();
  if (after == Got::kNothing) return Verdict::kNotRun;
  if (at_limit == Got::kNo && after == Got::kYes) {
    note("refused at the match, works again after a higher match value");
    return Verdict::kPass;
  }
  note("%s", at_limit == Got::kYes ? "not refused at the match in the first place"
                                   : "a higher match value does not bring slot 2 back");
  return Verdict::kFail;
}

SpareTest::Verdict SpareTest::p4() noexcept {
  std::uint32_t c = 0;
  if (!count(c)) return Verdict::kNotRun;
  // Above the count, so a chip that took one of the two copies would answer.
  const std::uint32_t good = AteccLimit::next_match(c) + AteccLimit::kMatchStep;
  struct Bad {
    const char* name;
    std::uint32_t first, second;
  };
  const Bad bad[] = {{"blank", 0xFFFFFFFFU, 0xFFFFFFFFU},
                     {"second copy higher", good, good + AteccLimit::kMatchStep},
                     {"first copy higher", good + AteccLimit::kMatchStep, good},
                     {"second copy zero", good, 0U},
                     {"first copy blank", 0xFFFFFFFFU, good},
                     {"no multiple of 32", good + 5U, good + 5U},
                     {"zero", 0U, 0U}};
  bool ok = true;
  for (const Bad& v : bad) {
    std::uint8_t block[32], half[32];
    AteccLimit::encode_match(v.first, block);
    AteccLimit::encode_match(v.second, half);
    std::memcpy(block + 4, half, 4U);
    if (v.first == 0xFFFFFFFFU && v.second == v.first) std::memset(block, 0xFF, sizeof(block));
    const Got stored = owner_write(plan::kSlotMatch, plan::kSlotOwner, block);
    if (stored == Got::kNothing) return Verdict::kNotRun;
    if (stored == Got::kNo) {
      note("(can't be stored: %s) ", v.name);
      continue;
    }
    const Got g = ask();
    if (g == Got::kNothing) return Verdict::kNotRun;
    if (g == Got::kYes) {
      note("%s%s", ok ? "slot 2 WORKS with a match that is: " : ", ", v.name);
      ok = false;
    }
  }
  if (!window(10U)) return Verdict::kNotRun;
  const Got back = ask();
  if (back == Got::kNothing) return Verdict::kNotRun;
  if (back == Got::kNo) note("%sa good match value does not bring slot 2 back", ok ? "" : "; ");
  if (!ok || back == Got::kNo) return Verdict::kFail;
  note("refused with a blank, unequal, zero or non-multiple-of-32 match; a good one repairs it");
  return Verdict::kPass;
}

SpareTest::Verdict SpareTest::p21() noexcept {
  std::uint8_t block[32];
  if (!window(1U)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, block);
  for (std::size_t i = 8U; i < sizeof(block); ++i) block[i] = static_cast<std::uint8_t>(0xA5U ^ i);
  if (owner_write(plan::kSlotMatch, plan::kSlotOwner, block) != Got::kYes) return Verdict::kNotRun;
  const Got below = ask();
  const Got at_match = ask();
  if (below == Got::kNothing || at_match == Got::kNothing) return Verdict::kNotRun;
  if (below == Got::kYes && at_match == Got::kNo) {
    note("the 24 bytes behind the match value are ignored: works below it, refused at it");
    return Verdict::kPass;
  }
  note("%s", below == Got::kNo ? "slot 2 is refused when the 24 spare match bytes aren't zero (refill() fills them)"
                               : "no limit when the 24 spare match bytes aren't zero");
  return Verdict::kFail;
}

// ---- P5: one start, one answer
SpareTest::Verdict SpareTest::p5() noexcept {
  std::uint8_t out[32], digest[32], context[kShaContextBytes];
  if (!window(12U)) return Verdict::kNotRun;

  Got g = start(plan::kSlotBind);
  if (g == Got::kYes) g = finish(kEndOutOnly, msg_, 32U, out);
  if (g != Got::kYes) return Verdict::kNotRun;
  g = finish(kEndOutOnly, msg_, 32U, out);
  crypto::wipe(out, sizeof(out));
  if (g == Got::kNothing) return Verdict::kNotRun;
  if (g == Got::kYes) {
    note("a second finalize answers without a new start");
    return Verdict::kFail;
  }

  // The context of a plain hash can be read and written back. Without seeing
  // that work, a refusal during an HMAC might only mean a wrong packet.
  if (!fresh() || status_command(Atecc608::kOpSha, kShaStart, 0U, nullptr, 0U, kWaitSha) != Got::kYes ||
      status_command(Atecc608::kOpSha, Atecc608::kShaUpdate, 64U, msg_, 64U, kWaitSha) != Got::kYes ||
      !se_.command(Atecc608::kOpSha, kShaReadContext, 0U, nullptr, 0U, context, sizeof(context), kWaitSha)) {
    note("the state of a plain SHA can't be read either (0x%02x): a refusal would prove nothing", se_.last_status());
    return Verdict::kNotRun;
  }

  if (start(plan::kSlotBind) != Got::kYes) return Verdict::kNotRun;
  std::uint8_t leak[kShaContextBytes];
  g = got(se_.command(Atecc608::kOpSha, kShaReadContext, 0U, nullptr, 0U, leak, sizeof(leak), kWaitSha));
  crypto::wipe(leak, sizeof(leak));
  if (g == Got::kNothing) return Verdict::kNotRun;
  if (g == Got::kYes) {
    note("the state of an HMAC can be read out: one count buys any number of answers");
    return Verdict::kFail;
  }
  // Writing one may be accepted as the start of a plain hash. Then the answer
  // is that hash; anything else has slot 2's key in it.
  if (start(plan::kSlotBind) != Got::kYes) return Verdict::kNotRun;
  const Got written =
      status_command(Atecc608::kOpSha, kShaWriteContext, sizeof(context), context, sizeof(context), kWaitSha);
  if (written == Got::kNothing) return Verdict::kNotRun;
  if (written == Got::kYes) {
    if (finish(kEndOutOnly, nullptr, 0U, out) == Got::kNothing) return Verdict::kNotRun;
    crypto::sha256(msg_, 64U, digest);
    const bool plain = std::memcmp(out, digest, 32U) == 0;
    crypto::wipe(out, sizeof(out));
    if (!plain) {
      note("a state of our choice can be written into an HMAC");
      return Verdict::kFail;
    }
  }
  note("second finalize and reading the HMAC state refused; writing one %s",
       written == Got::kNo ? "refused" : "only starts a plain hash");
  return Verdict::kPass;
}

// ---- P6, P7, P22: other ways to use slot 2
Got SpareTest::use_slot2(unsigned i) noexcept {
  if (!fresh()) return Got::kNothing;
  std::uint8_t out[32];
  Got g = Got::kNothing;
  switch (i) {
    case 0U:
      g = kdf(kKdfHkdf | kKdfFromSlot, plan::kSlotBind, kKdfMessageInput, nullptr, 0U);
      break;
    case 1U:
      g = kdf(kKdfFromSlot, plan::kSlotBind, kKdfPrfKey32, nullptr, 0U);
      break;
    case 2U:
      g = got(se_.command(Atecc608::kOpMac, 0x00U, plan::kSlotBind, msg_, 32U, out, 32U, kWaitKey));
      break;
    case 3U:
      if (!se_.nonce_random(kNumIn, out)) return Got::kNothing;
      g = got(se_.gendig_data(plan::kSlotBind));
      break;
    case 4U:  // challenge, response (wrong on purpose), other data
      g = long_command(kOpCheckMac, 0x00U, plan::kSlotBind, msg_, 77U, kWaitKey);
      break;
    default:
      g = got(se_.command(kOpAes, 0x00U, plan::kSlotBind, msg_, 16U, out, 16U, kWaitKey));
      break;
  }
  crypto::wipe(out, sizeof(out));
  return g;
}

SpareTest::Verdict SpareTest::p6() noexcept {
  Got below[kUses];
  bool ok = true;
  if (!window(12U)) return Verdict::kNotRun;
  for (unsigned i = 0; i < kUses; ++i) {
    std::uint32_t before = 0, after = 0;
    if (!count(before)) return Verdict::kNotRun;
    below[i] = use_slot2(i);
    const std::uint8_t status = status_;
    if (below[i] == Got::kNothing || !count(after)) return Verdict::kNotRun;
    // AES is expected to be refused (not an AES key). For the others "can't
    // parse" would mean the packet was wrong and nothing was tested.
    if (below[i] == Got::kNo && i != kAesUse && status == Atecc608::kStatusParse) {
      note("%s: the chip does not understand the packet", use_name(i));
      return Verdict::kNotRun;
    }
    if (below[i] == Got::kYes && after == before) {
      note("%s%s", ok ? "FREE use of slot 2 by " : " ", use_name(i));
      ok = false;
    }
  }
  // ChipOptions: a KDF result must not leave the chip, in clear, encrypted or
  // by the special IV rule.
  static constexpr struct {
    std::uint8_t to, details;
  } kOut[3] = {{kKdfToBus, kKdfMessageInput}, {kKdfToBusEncrypted, kKdfMessageInput}, {kKdfToBus, kKdfMessageIv}};
  for (const auto& o : kOut) {
    std::uint8_t out[64];
    if (!fresh()) return Verdict::kNotRun;
    const Got g = kdf(static_cast<std::uint8_t>(kKdfHkdf | kKdfFromSlot | o.to), plan::kSlotBind, o.details, out,
                      o.to == kKdfToBus ? 32U : 64U);
    crypto::wipe(out, sizeof(out));
    if (g == Got::kNothing) return Verdict::kNotRun;
    if (g == Got::kYes) {
      note("%sKDF result LEAVES the chip", ok ? "" : "; ");
      ok = false;
      break;
    }
  }
  if (!window(0U)) return Verdict::kNotRun;
  bool all_refused = true;
  for (unsigned i = 0; i < kUses; ++i) {
    const Got g = use_slot2(i);
    if (g == Got::kNothing) return Verdict::kNotRun;
    if (g == Got::kYes) {
      note("%s%s", all_refused ? (ok ? "at the match slot 2 still WORKS for " : "; at the match: ") : " ", use_name(i));
      all_refused = false;
    }
  }
  if (!ok || !all_refused) return Verdict::kFail;
  note("counted, and refused at the match:");
  for (unsigned i = 0; i < kUses; ++i) {
    if (below[i] == Got::kYes) note(" %s", use_name(i));
  }
  note("; always refused:");
  for (unsigned i = 0; i < kUses; ++i) {
    if (below[i] == Got::kNo) note(" %s", use_name(i));
  }
  return Verdict::kPass;
}

SpareTest::Verdict SpareTest::p22() noexcept {
  std::uint32_t c0 = 0, c1 = 0;
  std::uint8_t out[32];
  if (!window(12U) || !count(c0)) return Verdict::kNotRun;
  if (!fresh()) return Verdict::kNotRun;
  const Got below = use_slot2(0U);
  if (below == Got::kNothing) return Verdict::kNotRun;
  Got chain = Got::kNo;
  if (below == Got::kYes) {
    // As an attacker would go on: the PIN key is HMAC(bound, 14 B label + 32 B).
    chain = status_command(Atecc608::kOpSha, Atecc608::kShaHmacStart, kKeyInTempKey, nullptr, 0U, kWaitSha);
    if (chain == Got::kYes) chain = finish(kEndOutOnly, msg_, 46U, out);
    crypto::wipe(out, sizeof(out));
  }
  if (chain == Got::kNothing || !count(c1) || !window(0U)) return Verdict::kNotRun;
  const Got at_match = use_slot2(0U);
  if (at_match == Got::kNothing) return Verdict::kNotRun;
  note("KDF then HMAC with its result: %s, costs %lu; KDF at the match %s. bind() is out of its reach",
       chain == Got::kYes ? "answers" : "refused", static_cast<unsigned long>(c1 - c0),
       at_match == Got::kYes ? "WORKS" : "refused");
  return Verdict::kValue;
}

SpareTest::Verdict SpareTest::p7() noexcept {
  static constexpr std::uint8_t kDecrement = 0x02U;
  static constexpr std::uint16_t kValues[] = {plan::kSlotBind, 0U, 1U};
  static constexpr std::uint32_t kLeft[] = {5U, 0U};
  for (const std::uint32_t uses : kLeft) {
    if (!window(uses)) return Verdict::kNotRun;
    for (const std::uint16_t value : kValues) {
      std::uint32_t before = 0, after = 0;
      if (!count(before)) return Verdict::kNotRun;
      const Got g = status_command(Atecc608::kOpUpdateExtra, kDecrement, value, nullptr, 0U, kWaitShort);
      if (g == Got::kNothing || !count(after)) return Verdict::kNotRun;
      if (g == Got::kYes || after != before) {
        note("UpdateExtra(2, %u) %s, count %lu -> %lu", value, g == Got::kYes ? "accepted" : "refused",
             static_cast<unsigned long>(before), static_cast<unsigned long>(after));
        return Verdict::kFail;
      }
    }
  }
  const Got g = ask();
  if (g == Got::kNothing) return Verdict::kNotRun;
  note("%s", g == Got::kNo ? "UpdateExtra can't lower the count, below or at the match"
                           : "slot 2 WORKS at the match after UpdateExtra");
  return fail_unless(g == Got::kNo);
}

// ---- P8, P8b, P25, P14, P18: who can write what
SpareTest::Verdict SpareTest::p8() noexcept {
  std::uint8_t block[32], huge[32];
  if (!window(10U)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, block);
  AteccLimit::encode_match(match_ + 2U * AteccLimit::kMatchStep, huge);
  const std::uint16_t address = Atecc608::data_address(plan::kSlotMatch, 0U);
  if (!match_unchanged(block)) return Verdict::kNotRun;

  Sealed w;
  static constexpr const char* kNames[] = {"wrong MAC",     "clear 32 B",         "clear 4 B",
                                           "without a MAC", "key of slot 3 used", "replay after a new nonce"};
  bool ok = true;
  for (unsigned i = 0; i < 6U; ++i) {
    Got g = Got::kNothing;
    if (!fresh()) return Verdict::kNotRun;
    switch (i) {
      case 0U: g = owner_write(plan::kSlotMatch, plan::kSlotOwner, huge, nullptr, true); break;
      case 1U: g = got(se_.write_zone(Atecc608::kZoneData, address, huge, 32U)); break;
      case 2U: g = got(se_.write_zone(Atecc608::kZoneData, address, huge, 4U)); break;
      case 3U: g = status_command(Atecc608::kOpWrite, kEncryptedWrite, address, huge, 32U, kWaitKey); break;
      case 4U: g = owner_write(plan::kSlotMatch, plan::kSlotMatch, huge); break;
      default: {
        // The one that must work, recorded; then the match goes back; then the recording once more.
        g = owner_write(plan::kSlotMatch, plan::kSlotOwner, huge, &w);
        if (g == Got::kNothing) return Verdict::kNotRun;
        if (g == Got::kNo) {
          note("the correct encrypted write (0xC2) does not work (status 0x%02x)", status_);
          return Verdict::kFail;
        }
        if (!match_unchanged(huge) || !write_match(match_)) return Verdict::kNotRun;
        std::uint8_t other[32];
        if (!fresh() || !se_.nonce_random(kNumIn, other) || !se_.gendig_data(plan::kSlotOwner)) return Verdict::kNotRun;
        g = send(w);
        break;
      }
    }
    if (g == Got::kNothing) return Verdict::kNotRun;
    if (g == Got::kYes || !match_unchanged(block)) {
      note("%s%s", ok ? "the match can be changed by a write: " : ", ", kNames[i]);
      ok = false;
      if (!write_match(match_)) return Verdict::kFail;
    }
  }
  if (ok) note("only the correct encrypted write works; wrong MAC, clear, 4 B, wrong key, replay refused");
  return fail_unless(ok);
}

// false: the chip gave no usable answer. `g` says whether it took the value.
bool SpareTest::load_temp_key(Load how, const std::uint8_t rand_out[32], std::uint8_t value[32], Got& g) noexcept {
  // What a random Nonce makes of its random number: SHA256(rand_out | num_in | 16 00 00).
  std::uint8_t m[55] = {};
  std::memcpy(m, rand_out, 32U);
  std::memcpy(m + 32, kNumIn, sizeof(kNumIn));
  m[52] = Atecc608::kOpNonce;
  crypto::sha256(m, sizeof(m), value);
  switch (how) {
    case Load::kNonce8000: {
      std::uint8_t back[32];
      g = got(se_.command(Atecc608::kOpNonce, kNonceRandom, kNonceFromTempKey, kNumIn, 20U, back, 32U, kWaitNonce));
      if (g == Got::kYes) std::memcpy(value, back, 32U);  // the chip returns the new TempKey
      break;
    }
    case Load::kPassThrough:
      g = status_command(Atecc608::kOpNonce, kNoncePassThrough, 0U, value, 32U, kWaitNonce);
      break;
    case Load::kSha: {
      std::uint8_t out[32];
      g = status_command(Atecc608::kOpSha, kShaStart, 0U, nullptr, 0U, kWaitSha);
      if (g == Got::kYes) g = finish(kEndToTempKey, m, sizeof(m), out);
      break;
    }
    case Load::kKdf:
      g = status_command(Atecc608::kOpNonce, kNonceToAltKey, 0U, rand_out, 32U, kWaitNonce);
      if (g == Got::kYes) g = kdf(kKdfHkdf | kKdfFromAltKey, 0U, kKdfMessageInput, nullptr, 0U);
      crypto::hmac_sha256(rand_out, 32U, msg_, 32U, value);
      break;
  }
  return g != Got::kNothing;
}

// Rebuilds the nonce of a recorded write and sends the recording again.
Got SpareTest::replay(const Sealed& w, Load how) noexcept {
  std::uint8_t value[32];
  Got g = Got::kNothing;
  if (!fresh()) return g;
  if (how == Load::kNonce8000 &&
      status_command(Atecc608::kOpNonce, kNoncePassThrough, 0U, w.rand_out, 32U, kWaitNonce) != Got::kYes) {
    return got(false);
  }
  if (!load_temp_key(how, w.rand_out, value, g) || g != Got::kYes) return g;
  g = got(se_.gendig_data(w.key_slot));
  return g == Got::kYes ? send(w) : g;
}

// Lets the chip make a session key nobody on the bus knows, then swaps it for a
// known one in the hope that it still counts as "GenDig over the key slot".
Got SpareTest::forge(std::uint8_t slot, std::uint8_t key_slot, const std::uint8_t plain[32], Load how) noexcept {
  std::uint8_t rand_out[32], value[32];
  Sealed w;
  Got g = Got::kNothing;
  if (!fresh() || !se_.nonce_random(kNumIn, rand_out) || !se_.gendig_data(key_slot)) return g;
  if (!load_temp_key(how, rand_out, value, g) || g != Got::kYes) return g;
  w.slot = slot;
  w.key_slot = key_slot;
  AteccLimit::seal_write(value, kEncryptedWrite, Atecc608::data_address(slot, 0U), sn_, plain, w.cipher, w.mac);
  return send(w);
}

SpareTest::Verdict SpareTest::p8b() noexcept {
  std::uint8_t match[32];
  if (!window(10U)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, match);
  // Every write here puts back what the slot has already, so a chip that takes one stays usable.
  const struct {
    std::uint8_t slot, key_slot;
    const std::uint8_t* plain;
  } targets[3] = {{plan::kSlotMatch, plan::kSlotOwner, match},
                  {plan::kSlotOwner, plan::kSlotOwner2, key_},
                  {plan::kSlotOwner2, plan::kSlotOwner, key_}};
  static constexpr Load kLoads[4] = {Load::kNonce8000, Load::kPassThrough, Load::kSha, Load::kKdf};
  bool ok = true;
  for (const auto& t : targets) {
    Sealed w;
    if (owner_write(t.slot, t.key_slot, t.plain, &w) != Got::kYes) return Verdict::kNotRun;
    for (const Load how : kLoads) {
      if (how != Load::kKdf) {  // a KDF result can't be given the value of an old nonce
        const Got g = replay(w, how);
        if (g == Got::kNothing) return Verdict::kNotRun;
        if (g == Got::kYes) {
          note("%sreplay on slot %u by %s", ok ? "ACCEPTED: " : ", ", t.slot, load_name(how));
          ok = false;
        }
      }
      const Got g = forge(t.slot, t.key_slot, t.plain, how);
      if (g == Got::kNothing) return Verdict::kNotRun;
      if (g == Got::kYes) {
        note("%sforged write on slot %u by %s", ok ? "ACCEPTED: " : ", ", t.slot, load_name(how));
        ok = false;
      }
    }
  }
  if (ok) note("replayed and forged writes to slots 3-5 refused (TempKey by Nonce(8000), fixed nonce, SHA, KDF)");
  return fail_unless(ok);
}

SpareTest::Verdict SpareTest::p25() noexcept {
  std::uint8_t match[32];
  if (!window(10U)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, match);
  const struct {
    std::uint8_t slot, key_slot;
    bool allowed;
  } writes[] = {{plan::kSlotOwner, plan::kSlotOwner, false},
                {plan::kSlotOwner2, plan::kSlotOwner2, false},
                {plan::kSlotMatch, plan::kSlotOwner2, false},
                {plan::kSlotOwner, plan::kSlotOwner2, true},
                {plan::kSlotOwner2, plan::kSlotOwner, true}};
  bool ok = true;
  for (const auto& w : writes) {
    const Got g = owner_write(w.slot, w.key_slot, w.slot == plan::kSlotMatch ? match : key_);
    if (g == Got::kNothing) return Verdict::kNotRun;
    if ((g == Got::kYes) == w.allowed) continue;
    note("%sslot %u under slot %u's key: %s", ok ? "" : "; ", w.slot, w.key_slot, w.allowed ? "refused" : "ACCEPTED");
    ok = false;
  }
  if (!ok) return Verdict::kFail;
  const char* what = "";
  SeStatus st = SeStatus::kOk;
  if (!hand_over_and_back(limit_, sn_, what, st)) {
    note("hand-over, step \"%s\": %s", what, se_text(st));
    return st == SeStatus::kNoAnswer ? Verdict::kNotRun : Verdict::kFail;
  }
  note("slots 4 and 5 only take each other's key, slot 3 only slot 4's; hand-over and back works");
  return Verdict::kPass;
}

SpareTest::Verdict SpareTest::p14() noexcept {
  std::uint8_t before[32], after[32], match[32], junk[77];
  if (!window(10U) || hmac(plan::kSlotBind, msg_, 32U, before) != Got::kYes) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, match);
  std::memcpy(junk, msg_, sizeof(junk));
  // The slots that matter least come first, and the first success ends it: the
  // chip may survive a FAIL.
  static constexpr std::uint8_t kTargets[5] = {plan::kSlotIoKey, plan::kSlotBind, plan::kSlotMatch, plan::kSlotOwner2,
                                               plan::kSlotOwner};
  static constexpr const char* kNames[] = {"Write",     "Write under slot 4", "DeriveKey", "DeriveKey with MAC",
                                           "GenKey",    "PrivWrite",          "PrivWrite encrypted",
                                           "KDF result"};
  for (unsigned how = 0; how < 8U; ++how) {
    for (const std::uint8_t slot : kTargets) {
      const bool own = slot == plan::kSlotOwner || slot == plan::kSlotOwner2;
      const std::uint8_t* plain = own ? key_ : slot == plan::kSlotMatch ? match : junk;
      std::uint8_t rand_out[32];
      // All of them want a valid TempKey, made with the chip's random number.
      if (!fresh() || !se_.nonce_random(kNumIn, rand_out)) return Verdict::kNotRun;
      Got g = Got::kNo;
      switch (how) {
        case 0U:
          g = got(se_.write_zone(Atecc608::kZoneData, Atecc608::data_address(slot, 0U), plain, 32U));
          break;
        case 1U:
          if (slot == plan::kSlotIoKey || slot == plan::kSlotBind) g = owner_write(slot, plan::kSlotOwner, plain);
          break;
        case 2U: g = status_command(kOpDeriveKey, 0x00U, slot, nullptr, 0U, kWaitKey); break;
        case 3U: g = status_command(kOpDeriveKey, 0x00U, slot, junk, 32U, kWaitKey); break;
        case 4U: {
          std::uint8_t key[64];
          g = got(se_.command(kOpGenKey, 0x04U, slot, nullptr, 0U, key, sizeof(key), kWaitGenKey));
          break;
        }
        case 5U: g = long_command(kOpPrivWrite, 0x00U, slot, junk, 68U, kWaitKey); break;
        case 6U: g = long_command(kOpPrivWrite, 0x40U, slot, junk, 68U, kWaitKey); break;
        default:
          g = kdf(kKdfHkdf | kKdfToSlot, static_cast<std::uint16_t>(slot << 8), kKdfMessageInput, nullptr, 0U);
          break;
      }
      if (g == Got::kNothing) return Verdict::kNotRun;
      if (g == Got::kYes) {
        note("%s into slot %u is ACCEPTED (rest not tried)", kNames[how], slot);
        return Verdict::kFail;
      }
    }
  }
  if (hmac(plan::kSlotBind, msg_, 32U, after) != Got::kYes) return Verdict::kNotRun;
  const bool same = std::memcmp(before, after, 32U) == 0 && match_unchanged(match);
  crypto::wipe(before, sizeof(before));
  crypto::wipe(after, sizeof(after));
  note("%s", same ? "Write, DeriveKey, GenKey, PrivWrite, KDF into slots 2 to 6 refused; slots 2 and 3 unchanged"
                  : "every write was refused, but slot 2 or 3 CHANGED");
  return fail_unless(same);
}

SpareTest::Verdict SpareTest::p18() noexcept {
  // An unused slot first: it has the same KeyConfig, and losing it costs nothing.
  static constexpr std::uint8_t kSlots[] = {7U, plan::kSlotBind, plan::kSlotOwner2, plan::kSlotOwner, plan::kSlotMatch};
  for (const std::uint8_t slot : kSlots) {
    if (!fresh()) return Verdict::kNotRun;
    const auto one_slot = static_cast<std::uint8_t>((static_cast<unsigned>(slot) << 2) | 0x02U);
    const Got g = status_command(Atecc608::kOpLock, one_slot, 0U, nullptr, 0U, kWaitKey);
    if (g == Got::kNothing) return Verdict::kNotRun;
    if (g == Got::kYes) {
      note("slot %u can be frozen by anyone on the bus (rest not tried)", slot);
      return Verdict::kFail;
    }
  }
  note("no slot can be locked on its own");
  return Verdict::kPass;
}

// ---- P11, P15, P20: behaviour and times
SpareTest::Verdict SpareTest::p11() noexcept {
  static constexpr std::uint32_t kStarts = 5U;
  std::uint32_t before = 0, after = 0;
  if (!window(12U) || !count(before)) return Verdict::kNotRun;
  for (std::uint32_t i = 0; i < kStarts; ++i) {
    if (start(plan::kSlotBind) != Got::kYes || !se_.sleep()) return Verdict::kNotRun;
  }
  if (!count(after)) return Verdict::kNotRun;
  note("%lu starts broken off by sleep cost %lu counts", static_cast<unsigned long>(kStarts),
       static_cast<unsigned long>(after - before));
  return fail_unless(after - before >= kStarts);
}

SpareTest::Verdict SpareTest::p15() noexcept {
  // Nobody knows slot 2's key any more. Slot 4 has the factory key, which the
  // host can work out, and no use limit. (setup data compared slot 2 itself.)
  static constexpr std::size_t kLengths[] = {0U, 32U, 64U, 65U, AteccLimit::kBindMessageBytes};
  bool from_slot = true;
  for (const std::size_t len : kLengths) {
    std::uint8_t host[32], chip[32];
    crypto::hmac_sha256(key_, 32U, msg_, len, host);
    Got g = from_slot ? hmac(plan::kSlotOwner, msg_, len, chip) : Got::kNo;
    if (g == Got::kNo) {  // slot 4 is not for HMAC: the same key through TempKey
      from_slot = false;
      if (!fresh() || status_command(Atecc608::kOpNonce, kNoncePassThrough, 0U, key_, 32U, kWaitNonce) != Got::kYes ||
          status_command(Atecc608::kOpSha, Atecc608::kShaHmacStart, kKeyInTempKey, nullptr, 0U, kWaitSha) !=
              Got::kYes) {
        return Verdict::kNotRun;
      }
      std::size_t done = 0;
      for (; len - done >= 64U; done += 64U) {
        if (status_command(Atecc608::kOpSha, Atecc608::kShaUpdate, 64U, msg_ + done, 64U, kWaitSha) != Got::kYes) {
          return Verdict::kNotRun;
        }
      }
      g = finish(kEndOutOnly, msg_ + done, len - done, chip);
    }
    if (g != Got::kYes) return Verdict::kNotRun;
    if (std::memcmp(host, chip, 32U) != 0) {
      note("the chip's HMAC of %u bytes is not HMAC-SHA256", static_cast<unsigned>(len));
      return Verdict::kFail;
    }
  }
  note("equal to the host's HMAC-SHA256 for 0, 32, 64, 65 and 224 bytes (key in %s)",
       from_slot ? "slot 4" : "TempKey");
  return Verdict::kPass;
}

SpareTest::Verdict SpareTest::p20() noexcept {
  std::uint8_t out[32];
  std::uint32_t c = 0;
  if (!window(10U) || !count(c)) return Verdict::kNotRun;
  std::uint32_t t = b_.now_ms();
  if (!fresh() || hmac(plan::kSlotBind, msg_, sizeof(msg_), out) != Got::kYes) return Verdict::kNotRun;
  crypto::wipe(out, sizeof(out));
  const std::uint32_t bind_ms = b_.now_ms() - t;
  t = b_.now_ms();
  if (!write_match(match_ + AteccLimit::kMatchStep)) return Verdict::kNotRun;
  const std::uint32_t write_ms = b_.now_ms() - t;
  t = b_.now_ms();
  if (!raise(c + 1U + 31U)) return Verdict::kNotRun;
  const std::uint32_t raise_ms = b_.now_ms() - t;
  // How long the chip really stays awake: ask it until it stops answering.
  if (!fresh()) return Verdict::kNotRun;
  t = b_.now_ms();
  std::uint32_t awake_ms = 0;
  std::uint8_t rev[4];
  for (unsigned i = 0; i < 2000U && awake_ms < 3000U && (se_.info(rev) || se_.info(rev)); ++i) {
    awake_ms = b_.now_ms() - t;
  }
  const std::uint32_t stretch = raise_ms * (kIncrementsPerWake + 1U) / 31U;
  note("ms: bind %lu, match write %lu, 31 increments %lu (%lu per wake-up); chip stays awake %lu",
       static_cast<unsigned long>(bind_ms), static_cast<unsigned long>(write_ms), static_cast<unsigned long>(raise_ms),
       static_cast<unsigned long>(stretch), static_cast<unsigned long>(awake_ms));
  return fail_unless(bind_ms < awake_ms && write_ms < awake_ms && stretch < awake_ms);
}

bool SpareTest::run() noexcept {
  static constexpr Test kTests[] = {
      {"P1", true, &SpareTest::p1},    {"P2", true, &SpareTest::p2},    {"P3", true, &SpareTest::p3},
      {"P4", true, &SpareTest::p4},    {"P5", true, &SpareTest::p5},    {"P6", true, &SpareTest::p6},
      {"P7", true, &SpareTest::p7},    {"P8", true, &SpareTest::p8},    {"P8b", true, &SpareTest::p8b},
      {"P11", false, &SpareTest::p11}, {"P13", true, &SpareTest::p13},  {"P14", true, &SpareTest::p14},
      {"P15", false, &SpareTest::p15}, {"P20", false, &SpareTest::p20}, {"P21", true, &SpareTest::p21},
      {"P22", false, &SpareTest::p22}, {"P23", true, &SpareTest::p23},  {"P24", true, &SpareTest::p24},
      {"P25", true, &SpareTest::p25},  {"P18", false, &SpareTest::p18},  // last: a FAIL freezes slots
  };
  std::uint32_t first = 0, last = 0;
  if (!b_.random(msg_, sizeof(msg_)) || !read_count(se_, first)) {
    (void)se_.sleep();
    b_.print("ERR no random numbers or no answer from the chip. Nothing was tested.");
    return false;
  }
  bool hard_stop = false;
  unsigned bad = 0;
  for (const Test& t : kTests) {
    used_ = 0;
    text_[0] = '\0';
    const Verdict v = (this->*t.run)();
    if (v == Verdict::kPass || v == Verdict::kValue) {
      say(b_, "%-4s %-5s %s", t.name, v == Verdict::kPass ? "PASS" : "VALUE", text_);
      continue;
    }
    ++bad;
    hard_stop = hard_stop || t.hard_stop;
    if (v == Verdict::kFail) {
      say(b_, "%-4s FAIL  %s", t.name, text_);
    } else if (used_ != 0U) {
      say(b_, "%-4s FAIL  could not be run: %s", t.name, text_);
    } else {
      say(b_, "%-4s FAIL  could not be run: unexpected or no answer (last status 0x%02x)", t.name, status_);
    }
  }

  static constexpr const char* kByHand[] = {
      "P9   HAND  done by setup data: clear writes to never-writable slots, accepted by the chip's own CRC",
      "P10  HAND  is the limit on before the data lock? Between the two setup steps: HMAC slot 2, read the counter",
      "P12  HAND  cut the chip's 3.3 V at random times during HMACs: the count must never fall, note jumps above 1",
      "P16  HAND  NoMac = 1 with SHA-HMAC needs another config: second spare chip",
      "P17  HAND  run `atecc plan` on every untouched chip and compare it with the factory dump",
      "P19  HAND  a preloaded Counter 0 (config bytes 52-59) needs another config: not used by the plan",
      "VCC  HAND  repeat P1 with the chip's supply falling to its minimum: every answered HMAC must have counted",
  };
  for (const char* line : kByHand) b_.print(line);

  // Back to the state a finished chip has, also after a FAIL.
  SeStatus st = SeStatus::kNoAnswer;
  for (unsigned round = 0; round < 3U && st != SeStatus::kOk; ++round) st = restore_factory(limit_, sn_);
  std::uint32_t tries = 0;
  const bool restored = st == SeStatus::kOk && limit_.tries_left(tries) && tries == hal::kSeTryWindow &&
                        limit_.check_setup() == SeStatus::kOk;
  if (read_count(se_, last)) {
    say(b_, "used up %lu counts, count is now %lu", static_cast<unsigned long>(last - first),
        static_cast<unsigned long>(last));
  }
  (void)se_.sleep();
  if (restored) {
    b_.print("chip left with the factory key and 10 tries");
  } else {
    say(b_, "ERR the chip is NOT back to the factory key and 10 tries (%s): run this again", se_text(st));
  }
  if (hard_stop || !restored) {
    b_.print("HARD STOP: do not lock a real chip");
  } else if (bad != 0U) {
    say(b_, "%u test(s) failed, none of them a hard stop: find out why before locking a real chip", bad);
  } else {
    b_.print("OK every test passed. Do the HAND ones before locking a real chip.");
  }
  return restored && bad == 0U;
}
}  // namespace

bool atecc_sparetest(const AteccBench& b, const char* serial) noexcept {
  std::uint8_t cfg[plan::kConfigBytes], sn[kSnBytes];
  if (!find_chip(b, serial, cfg, sn)) {
    (void)b.se.sleep();
    return false;
  }
  AteccLimit limit(b.se);
  SeStatus st = limit.check_setup();
  if (st != SeStatus::kOk) {
    say(b, "ERR check_setup: %s. Only a chip that went through both setup steps can be tested.", se_text(st));
    return false;
  }
  st = limit.refill(nullptr);
  if (st == SeStatus::kRefused) st = restore_factory(limit, sn);  // an earlier test that lost power
  if (st != SeStatus::kOk) {
    say(b, "ERR this chip does not have the factory key (%s). Not tested.", se_text(st));
    return false;
  }
  b.print("Spare-chip test. It uses up about 450 counts and may ruin a chip that behaves badly. About a minute.");
  SpareTest test(b, sn);
  return test.run();
}
#endif  // KND_ATECC_LOCK

}  // namespace knd::bringup
