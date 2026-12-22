#include "knd/bringup/atecc_setup.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "knd/drivers/atecc608_plan.hpp"
#include "knd/vault/atecc_limit.hpp"
#include "knd/vault/crypto.hpp"

#if defined(KND_ATECC_LOCK) && defined(KND_RELEASE)
#error "KND_ATECC_LOCK is for the bring-up image only: the product must not be able to lock a chip"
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

// One number for all settings, so that the log of a spare chip can be compared
// with that of a real one: the bytes that differ between two good chips or
// change after the lock are left out (0-15, counters, UserExtra, lock bytes).
std::uint16_t settings_crc(const std::uint8_t cfg[plan::kConfigBytes]) noexcept {
  std::uint8_t b[36U + 16U + 40U];
  std::memcpy(b, cfg + 16, 36U);
  std::memcpy(b + 36, cfg + 68, 16U);
  std::memcpy(b + 52, cfg + 88, 40U);
  return Atecc608::crc16(b, sizeof(b));
}
constexpr char kSettings[] = "config bytes 16-127 without 52-67 (counters) and 84-87 (extra, locks)";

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
  say(b, "CRC of %s: now 0x%04x, planned 0x%04x", kSettings, settings_crc(now), settings_crc(want));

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

// ------------------------------------------------------------------ cuttest
namespace {
using hal::SeStatus;
using vault::AteccLimit;

constexpr std::size_t kSnBytes = 9U;
constexpr std::uint8_t kNumIn[20] = {};  // our share of a nonce, constant as in AteccLimit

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

// Exactly `digits` hex digits (8 at most), with or without 0x in front.
bool parse_hex(const char* text, std::size_t digits, std::uint32_t& value) noexcept {
  if (text == nullptr) return false;
  if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text += 2;
  if (std::strlen(text) != digits) return false;
  value = 0U;
  for (std::size_t i = 0; i < digits; ++i) {
    unsigned v = 0;
    if (!hex_digit(text[i], v)) return false;
    value = (value << 4) | v;
  }
  return true;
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
// one hands the chip back. Refused by both: a vault owns this chip. Only after a
// refusal: the second one does not write slot 4 when that has the factory key
// already, so it would say ok to a chip where slot 4 can't be written any more.
SeStatus restore_factory(AteccLimit& limit, const std::uint8_t sn[kSnBytes]) noexcept {
  const SeStatus st = limit.release(nullptr);
  if (st != SeStatus::kRefused) return st;
  std::uint8_t root[32];
  bench_root(sn, root);
  const SeStatus second = limit.release(root);
  crypto::wipe(root, sizeof(root));
  return second;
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

// Whose key an owner slot has.
enum class Owner : std::uint8_t { kFactoryKey, kTestOwner, kUnknown, kNoAnswer };
const char* owner_text(Owner o, bool both_unknown) noexcept {
  switch (o) {
    case Owner::kFactoryKey: return "factory key";
    case Owner::kTestOwner: return "test owner";
    case Owner::kUnknown: return both_unknown ? "unknown key" : "half written";
    case Owner::kNoAnswer: return "no answer";
  }
  return "?";
}

// Asks by a proof. That changes nothing: the proof is gone with the sleep.
Owner owner_in(Atecc608& se, const std::uint8_t sn[kSnBytes], std::uint8_t slot) noexcept {
  std::uint8_t root[32], key[32], rand_out[32], response[32];
  bench_root(sn, root);
  Owner found = Owner::kUnknown;
  for (const bool bench : {false, true}) {
    AteccLimit::owner_key(bench ? root : nullptr, sn, key);
    bool yes = false, no = false;
    for (unsigned round = 0; round < 3U && !yes && !no; ++round) {
      if (!se.open() || !se.nonce_random(kNumIn, rand_out)) continue;
      AteccLimit::owner_proof(rand_out, kNumIn, key, sn, response);
      yes = se.check_mac(slot, response);
      const std::uint8_t status = se.last_status();
      no = !yes && (status == Atecc608::kStatusMiscompare || status == Atecc608::kStatusExecution);
    }
    if (yes || !no) {
      found = !yes ? Owner::kNoAnswer : bench ? Owner::kTestOwner : Owner::kFactoryKey;
      break;
    }
  }
  (void)se.sleep();
  crypto::wipe(root, sizeof(root));
  crypto::wipe(key, sizeof(key));
  return found;
}

// The first 4 bytes of what slot 2 makes of a fixed public text. A lost answer
// costs a try, and there are 10 of them.
bool slot2_mark(AteccLimit& limit, std::uint32_t& mark) noexcept {
  static constexpr char kText[] = "KND-ATECC-CUTTEST-v1";
  std::uint8_t in[32] = {}, out[32];
  std::memcpy(in, kText, sizeof(kText) - 1U);
  bool ok = false;
  for (unsigned round = 0; round < 3U && !ok; ++round) ok = limit.bind(in, out);
  mark = 0U;
  for (unsigned i = 0; i < 4U && ok; ++i) mark = (mark << 8) | out[i];
  crypto::wipe(out, sizeof(out));
  return ok;
}
constexpr char kCutBroken[] = "Pulled the supply before this? Then lock no real chip, keep this one and send the log.";

// What a cut has left, and back to the factory key and 10 tries.
bool look_and_repair(const AteccBench& b, AteccLimit& limit, const std::uint8_t sn[kSnBytes],
                     const std::uint32_t* before) noexcept {
  const Owner four = owner_in(b.se, sn, plan::kSlotOwner), five = owner_in(b.se, sn, plan::kSlotOwner2);
  std::uint8_t block[32];
  std::uint32_t match = 0, count = 0, tries = 0, mark = 0;
  bool read = false;
  for (unsigned round = 0; round < 3U && !read; ++round) {
    read = b.se.open() && b.se.read_data32(plan::kSlotMatch, 0U, block);
  }
  if (four == Owner::kNoAnswer || five == Owner::kNoAnswer || !read) {
    (void)b.se.sleep();
    say(b, "ERR no usable answer from the chip (status 0x%02x). Nothing was changed: start it again.",
        b.se.last_status());
    return false;
  }
  const bool unknown = four == Owner::kUnknown && five == Owner::kUnknown;
  say(b, "found: slot 4 %s, slot 5 %s, match %s", owner_text(four, unknown), owner_text(five, unknown),
      AteccLimit::decode_match(block, match) ? "good" : "half written");
  if (unknown) {
    (void)b.se.sleep();
    b.print("ERR neither slot has the factory key or the test owner's: a vault owns this chip, or a cut damaged both.");
    b.print("Nothing was changed. This test is for a spare chip with the factory key.");
    b.print(kCutBroken);
    return false;
  }

  SeStatus st = restore_factory(limit, sn);
  // A repair writes only what needs it. Once more, so that both slots have been
  // written: that shows that the two write keys are still good.
  const bool cut = four != Owner::kFactoryKey || five != Owner::kFactoryKey;
  if (st == SeStatus::kOk && cut) st = restore_factory(limit, sn);
  const bool repaired = st == SeStatus::kOk && limit.tries_left(tries) && tries == hal::kSeTryWindow &&
                        owner_in(b.se, sn, plan::kSlotOwner) == Owner::kFactoryKey &&
                        owner_in(b.se, sn, plan::kSlotOwner2) == Owner::kFactoryKey;
  if (!repaired) {
    say(b, "ERR not back to the factory key and 10 tries (%s). Start it again. If it stays so:",
        st != SeStatus::kOk ? se_text(st) : "the check after it");
    b.print(kCutBroken);
    return false;
  }
  if (!slot2_mark(limit, mark)) {
    say(b, "ERR slot 2 gives no answer, with 10 tries left (status 0x%02x). Start it again. If it stays so:",
        b.se.last_status());
    b.print(kCutBroken);
    return false;
  }
  if (before != nullptr && mark != *before) {
    say(b, "ERR slot 2 has CHANGED: it answers %08lx, and before it was %08lx (or that was typed wrong).",
        static_cast<unsigned long>(mark), static_cast<unsigned long>(*before));
    b.print(kCutBroken);
    return false;
  }
  if (!read_count(b.se, count)) {
    (void)b.se.sleep();
    b.print("ERR the count can't be read: start it again.");
    return false;
  }
  (void)b.se.sleep();
  say(b, "OK slot 2 answers %08lx, slots 4 and 5 have the factory key, 10 tries, the count is %lu.",
      static_cast<unsigned long>(mark), static_cast<unsigned long>(count));
  b.print("The 8 digits must be the same at every start, and the count must never go down.");
  if (before == nullptr) {
    say(b, "Next time type: atecc cuttest %08lx  Then the tool compares them itself.",
        static_cast<unsigned long>(mark));
  }
  return true;
}
}  // namespace

bool atecc_cuttest(const AteccBench& b, const char* before, unsigned rounds) noexcept {
  std::uint32_t expected = 0;
  if (before != nullptr && !parse_hex(before, 8U, expected)) {
    b.print("ERR atecc cuttest, or atecc cuttest <the 8 hex digits it printed for slot 2>. Nothing was changed.");
    return false;
  }
  AteccLimit limit(b.se);
  std::uint8_t sn[kSnBytes], root[32];
  SeStatus st = limit.check_setup();
  if (st == SeStatus::kOk && !limit.serial_number(sn)) st = SeStatus::kNoAnswer;
  if (st != SeStatus::kOk) {
    say(b, "ERR check_setup: %s. Only a chip that went through both setup steps can be tested.", se_text(st));
    return false;
  }
  b.print("CUT, for a SPARE chip only: slots 3, 4 and 5 are written over and over while you pull the supply.");
  if (!look_and_repair(b, limit, sn, before != nullptr ? &expected : nullptr)) return false;

  // Slot 3 is written three times a round, slots 4 and 5 twice; once or twice
  // each by the repair above. The counts: that of slot2_mark(), then up to a
  // multiple of 32.
  say(b, "Wear: up to %u writes to one slot in this run, it is made for 400,000. And about 32 of 2,097,151 counts.",
      3U * rounds + 2U);
  b.print("Now pull the supply of the WHOLE Key at any moment, then start this again. About 30 times.");
  bench_root(sn, root);
  const char* what = "";
  unsigned done = 0;
  for (; done < 2U * rounds && st == SeStatus::kOk; ++done) {
    const bool there = done % 2U == 0U;
    what = there ? "to the test owner" : "back";
    st = there ? limit.adopt(root) : limit.release(root);
    if (st == SeStatus::kOk) say(b, "%u", done + 1U);
  }
  crypto::wipe(root, sizeof(root));
  if (st != SeStatus::kOk) {
    say(b, "ERR hand-over %u, %s: %s (status 0x%02x)", done, what, se_text(st), b.se.last_status());
    b.print("Did you pull the supply? Then start this again. If you did not: lock no real chip and send the log.");
    return false;
  }
  say(b, "OK %u hand-overs and no cut. Chip left with the factory key and 10 tries.", done);
  return true;
}

#if defined(KND_ATECC_LOCK)
// ================================================================== the lock image only
namespace {
constexpr std::size_t kUserExtraWord = 84U;  // UserExtra, UserExtraAdd, LockValue, LockConfig: not for Write
constexpr std::uint8_t kEncryptedWrite = Atecc608::kZoneData | Atecc608::kZone32 | Atecc608::kZoneEncrypted;
constexpr std::uint32_t kFirstMatch = AteccLimit::kMatchStep;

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
    if (!limit.tries_left(tries)) st = SeStatus::kNoAnswer;
    ok = st == SeStatus::kOk && tries == hal::kSeTryWindow;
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
  static constexpr char kAgain[] =
      "The locks are done. `atecc setup data` again repeats this check, but can't compare slot 2 any more.";
  AteccLimit limit(b.se);
  SeStatus st = limit.check_setup();
  if (st != SeStatus::kOk) {
    say(b, "ERR check_setup: %s", se_text(st));
    b.print(kAgain);
    return false;
  }
  // Writes slot 4 after a proof with slot 5, slot 5 after one with slot 4, then
  // the match: that needs the right key in 4, 5, 7 and 1.
  st = restore_factory(limit, sn);
  if (st == SeStatus::kRefused) {
    b.print(expected != nullptr
                ? "ERR the chip refuses the factory key it has just got: CheckMac is not as planned. Lock no other one."
                : "ERR this chip does not have the factory key: a vault owns it. Nothing was changed.");
    return false;
  }
  if (st != SeStatus::kOk) {
    say(b, "ERR writes under the factory key: %s (status 0x%02x)", se_text(st), b.se.last_status());
    b.print(kAgain);
    return false;
  }

  // All 10 tries have to answer, and the 11th must not.
  std::uint8_t first[32], out[32];
  std::uint32_t before = 0, after = 0;
  const char* wrong = nullptr;
  bool costs_more = false;  // than the firmware thinks: that is safe, but it counts the tries wrong
  bool ok = read_count(b.se, before);
  for (std::uint32_t i = 0; i < hal::kSeTryWindow && ok && wrong == nullptr; ++i) {
    ok = limit.bind(probe, out) && read_count(b.se, after);
    if (!ok) break;
    if (i == 0U) std::memcpy(first, expected != nullptr ? expected : out, sizeof(first));
    if (!crypto::ct_equal(out, first, sizeof(out))) {
      wrong = i == 0U ? "not the HMAC-SHA256 of what was written to slot 2" : "two different answers to the same input";
    } else if (after - before != (i + 1U) * AteccLimit::kCountsPerTry) {
      wrong = "a try does not cost what AteccLimit::kCountsPerTry says";
      costs_more = after - before > (i + 1U) * AteccLimit::kCountsPerTry;
    }
  }
  if (ok && wrong == nullptr) {
    if (limit.bind(probe, out)) {
      wrong = "slot 2 still answers after 10 tries, there is no limit";
    } else {
      ok = b.se.last_status() == Atecc608::kStatusExecution && read_count(b.se, after);
      if (ok && after - before != AteccLimit::kWindowCounts) wrong = "the refused 11th try has changed the count";
    }
  }
  const std::uint8_t status = b.se.last_status();
  crypto::wipe(first, sizeof(first));
  crypto::wipe(out, sizeof(out));
  if (!ok) {
    say(b, "ERR bind: no usable answer (status 0x%02x, count %lu -> %lu)", status, static_cast<unsigned long>(before),
        static_cast<unsigned long>(after));
    b.print(kAgain);
    return false;
  }
  st = limit.refill(nullptr);
  if (wrong != nullptr) {
    say(b, "ERR bind: %s (count %lu -> %lu)", wrong, static_cast<unsigned long>(before),
        static_cast<unsigned long>(after));
    b.print(costs_more ? "This firmware does not fit this chip yet. Keep it, lock no other one, "
                         "run atecc sparetest and send the log."
                       : "Don't use this chip and don't lock another one.");
    return false;
  }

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
  say(b, "bind: 10 answers%s, the 11th refused (0x0f). Slots 4 and 5: hand-over and back ok.",
      expected != nullptr ? " equal to the host's HMAC" : "");
  b.print("OK chip is set up: both zones LOCKED, factory key, 10 tries");
  if (expected == nullptr) {
    b.print("Slot 2 NOT compared. Good only if you locked this chip yourself and no earlier run said Don't use.");
  }
  return true;
}
}  // namespace

// ------------------------------------------------------------------ setup config
bool atecc_setup_config(const AteccBench& b, const char* serial, const char* plan_crc) noexcept {
  std::uint8_t now[plan::kConfigBytes], want[plan::kConfigBytes], sn[kSnBytes];
  if (!find_chip(b, serial, now, sn)) {
    (void)b.se.sleep();
    return false;
  }
  // The plan in this image has to be the one that was compared with the docs:
  // an image from last week would lock last week's plan. The right number is not
  // printed here, or it would be typed in without a look.
  intended_config(now, want);
  std::uint32_t typed = 0;
  if (!parse_hex(plan_crc, 4U, typed) || typed != settings_crc(want)) {
    (void)b.se.sleep();
    b.print(plan_crc == nullptr
                ? "ERR the CRC of the plan is missing: atecc setup config <serial> <CRC>. Nothing was changed."
                : "ERR that is not the CRC of the plan in this image (4 hex digits). Nothing was changed.");
    b.print("Compare `atecc plan` of this image with section 3 of docs/security/atecc_try_limit.md, and its planned");
    b.print("CRC with section 8.2. Both the same: type that CRC. If not, the image is old: build and flash it again.");
    return false;
  }
  if (now[plan::kOffLockConfig] == plan::kLocked) {
    (void)b.se.sleep();
    const int diff = plan::first_difference(now);
    if (diff == -1) {
      say(b, "CRC of %s: 0x%04x", kSettings, settings_crc(now));
      b.print("OK the config zone is LOCKED already, as planned. Nothing to do. Next: atecc setup data <serial>");
      return true;
    }
    say(b, "ERR the config zone is LOCKED and byte %d is not as planned. This chip can't be used.", diff);
    return false;
  }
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
  say(b, "CRC of %s: 0x%04x", kSettings, settings_crc(back));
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
        case plan::kSlotWriter:
        case plan::kSlotWriter2:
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
    // The slots can't be read before the lock, the config and the counters can: a last look.
    std::uint8_t again[plan::kConfigBytes];
    std::uint32_t counts[2] = {};
    ok = read_back(b.se, again);
    diff = ok ? plan::first_difference(again) : -1;
    if (!ok) {
      b.print("ERR could not read the config zone again");
    } else if (diff != -1 || std::memcmp(again, cfg, sizeof(cfg)) != 0) {
      b.print("ERR the config zone reads differently now");
      ok = false;
    } else if (!b.se.counter_read(0U, counts[0]) || !b.se.counter_read(1U, counts[1])) {
      b.print("ERR could not read the counters");
      ok = false;
    } else if (counts[0] != 0U || counts[1] != 0U) {
      (void)b.se.sleep();
      crypto::wipe(expected, sizeof(expected));
      say(b, "ERR the counters are at %lu and %lu, not 0. The data zone is not locked. Don't use this chip.",
          static_cast<unsigned long>(counts[0]), static_cast<unsigned long>(counts[1]));
      return false;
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
constexpr std::uint8_t kOpGenKey = 0x40U;
constexpr std::uint8_t kOpEcdh = 0x43U;
constexpr std::uint8_t kOpVerify = 0x45U;
constexpr std::uint8_t kOpPrivWrite = 0x46U;
constexpr std::uint8_t kOpAes = 0x51U;

constexpr std::uint8_t kShaStart = 0x00U;
constexpr std::uint8_t kShaReadContext = 0x06U;
constexpr std::uint8_t kShaWriteContext = 0x07U;
constexpr std::uint8_t kEndToTempKey = Atecc608::kShaHmacEnd608;           // answer and TempKey
constexpr std::uint8_t kEndToDigestBuffer = 0x40U | Atecc608::kShaHmacEnd608;
constexpr std::uint8_t kEndOutOnly = Atecc608::kShaTargetOutOnly | Atecc608::kShaHmacEnd608;
constexpr std::uint16_t kKeyInTempKey = 0xFFFFU;

constexpr std::uint8_t kNonceRandom = 0x00U;
constexpr std::uint8_t kNoncePassThrough = 0x03U;      // 32 bytes into TempKey
constexpr std::uint8_t kNonceToAltKey = 0x83U;         // ... into the alternate key buffer
constexpr std::uint16_t kNonceFromTempKey = 0x8000U;   // param2: hash TempKey instead of a random number

constexpr std::uint8_t kGenDigSharedNonce = 0x03U;     // zone: 32 bytes from the host
constexpr std::uint8_t kGenDigCounter = 0x04U;         // zone: KeyID 0 or 1 is the counter

// CheckMac. Bit 0: the second block is TempKey, not the challenge; bit 1: the
// first is TempKey, not the key; bit 2: TempKey was not made with the RNG.
constexpr std::uint8_t kProofRandom = 0x01U;           // what the owner sends
constexpr std::uint8_t kProofFixed = 0x05U;
constexpr std::uint8_t kProofChallenge = 0x00U;
constexpr std::uint8_t kProofTempKeyTwice = 0x01U;     // these two bits decide what the response is made of
constexpr std::uint8_t kProofTempKeyAsKey = 0x02U;

constexpr std::uint8_t kVerifyStored = 0x00U;          // the public key is in the slot KeyID names
constexpr std::uint8_t kEcdhInTempKey = 0x09U;         // private key from TempKey, result into TempKey
constexpr std::uint8_t kWrite82 = Atecc608::kZoneData | Atecc608::kZone32;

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
constexpr std::uint32_t kWaitShort = 20U;   // UpdateExtra 10, Read 5
constexpr std::uint32_t kWaitNonce = 35U;   // 20, GenDig 25
constexpr std::uint32_t kWaitSha = 50U;     // 36
constexpr std::uint32_t kWaitKey = 80U;     // MAC 55, CheckMac 40, AES 27, DeriveKey and PrivWrite 50, Lock 35
constexpr std::uint32_t kWaitGenKey = 165U; // 115
constexpr std::uint32_t kWaitVerify = 150U; // Verify 105, ECDH 75
constexpr std::uint32_t kWaitKdf = 240U;    // 165
constexpr unsigned kIncrementsPerWake = 8U;

constexpr std::uint8_t kSlotUnused = 8U;    // a closed slot without any key rule: shows that a command works
constexpr std::uint8_t kSlotReadKey = 15U;  // what ReadKey and WriteKey of the closed slots point to

// What the chip made of a command. A refusal only counts as one when the chip
// itself said so: silence and garbage prove nothing. Neither does "can't
// parse" (03): the packet was wrong, and the rule was never asked.
enum class Got : std::uint8_t { kYes, kNo, kMalformed, kNothing };

// For commands with a KeyID past the last slot. That is an illegal parameter,
// and to those the chip does answer 03 (data sheet: "illegal regardless of the
// state of the device"; the simulator does the same). Only for a command the
// chip has understood with a legal KeyID just before.
constexpr Got illegal_id(Got g) noexcept { return g == Got::kMalformed ? Got::kNo : g; }

class SpareTest {
 public:
  SpareTest(const AteccBench& b, const std::uint8_t sn[kSnBytes]) noexcept : b_(b), se_(b.se), limit_(b.se) {
    std::memcpy(sn_, sn, kSnBytes);
    AteccLimit::owner_key(nullptr, sn_, key_);
    std::memcpy(bad_key_, key_, sizeof(bad_key_));
    bad_key_[31] = static_cast<std::uint8_t>(bad_key_[31] ^ 0x01U);
  }
  bool run() noexcept;

 private:
  // kNotRun: an answer was missing, or a step the test needs did not work.
  // kUnclear: it ran to its end, but could not find out everything.
  enum class Verdict : std::uint8_t { kPass, kFail, kValue, kUnclear, kNotRun };
  // What a FAIL means for real chips. kMaybeFirmware: still a stop, but table
  // 8.3 of atecc_try_limit.md has harmless reasons for it, too.
  enum class Stop : std::uint8_t { kNo, kMaybeFirmware, kYes };
  struct Test {
    const char* name;
    Stop stop;
    Verdict (SpareTest::*run)() noexcept;
  };
  enum class Wrong : std::uint8_t { kNothing, kProof, kNoProof, kMac, kWriteKey };
  // How the host gets to know TempKey: it can work it out, or it puts another
  // value there. kKdfOverSlot: a KDF over the slot itself, no GenDig at all.
  enum class Load : std::uint8_t { kKnown, kNonce8000, kPassThrough, kSha, kKdf, kKdfOverSlot };
  // An owner slot and the write slot its proof opens.
  struct Pair {
    std::uint8_t owner, writer;
  };
  static constexpr Pair kPairs[2] = {{plan::kSlotOwner, plan::kSlotWriter}, {plan::kSlotOwner2, plan::kSlotWriter2}};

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
  // kNotRun with a reason for its line. Without one run() has the words, and
  // whatever the test noted so far is not printed.
  KND_PRINTF_LIKE(2, 3) Verdict cannot(const char* fmt, ...) noexcept {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text_, sizeof(text_), fmt, ap);
    va_end(ap);
    reason_ = true;
    return Verdict::kNotRun;
  }
  // Did the chip say yes or no? "Can't parse" is neither, and gets counted.
  bool answered(Got g) noexcept {
    if (g == Got::kMalformed) ++malformed_;
    return g == Got::kYes || g == Got::kNo;
  }
  // For what the chip has to refuse. What it took, or could not parse, gets a
  // line of its own. false: no usable answer, the test can't go on.
  KND_PRINTF_LIKE(3, 4) bool must_refuse(Got g, const char* fmt, ...) noexcept {
    if (g == Got::kNo) return true;
    if (g == Got::kNothing) return false;
    ++(g == Got::kYes ? taken_ : malformed_);
    char what[kLine - 40U];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(what, sizeof(what), fmt, ap);
    va_end(ap);
    say(b_, "     ! %s: %s", g == Got::kYes ? "ACCEPTED" : "can't parse (03)", what);
    return true;
  }
  // For what this test could not try, with the reason in its own line.
  KND_PRINTF_LIKE(2, 3) void not_tried(const char* fmt, ...) noexcept {
    ++untried_;
    char what[kLine - 40U];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(what, sizeof(what), fmt, ap);
    va_end(ap);
    say(b_, "     ! not tried: %s", what);
  }
  bool all_fine() const noexcept { return taken_ == 0U && malformed_ == 0U && untried_ == 0U; }
  Verdict all_refused(const char* text = "") noexcept {
    if (all_fine()) {
      note("%s", text);
      return Verdict::kPass;
    }
    return taken_ == 0U ? Verdict::kUnclear : Verdict::kFail;  // run() has the words
  }

  // ---- chip access
  bool fresh() noexcept { return se_.refresh() || se_.open(); }  // keeps TempKey if the chip was awake
  // Awake with nothing left in it: no proof, no TempKey.
  bool clean() noexcept {
    (void)se_.sleep();
    return se_.open();
  }
  Got got(bool ok) noexcept {
    status_ = se_.last_status();
    if (ok) return Got::kYes;
    switch (status_) {
      case Atecc608::kStatusExecution: refusals_ |= 1U; return Got::kNo;
      case Atecc608::kStatusMiscompare: refusals_ |= 2U; return Got::kNo;
      case Atecc608::kStatusParse: refusals_ |= 4U; return Got::kMalformed;
      default: return Got::kNothing;
    }
  }
  Got status_command(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* data, std::size_t len,
                     std::uint32_t max_ms) noexcept {
    std::uint8_t st = 0;
    return got(se_.command(op, p1, p2, data, len, &st, 1U, max_ms));
  }

  bool count(std::uint32_t& c) noexcept { return fresh() && se_.counter_read(0U, c); }
  Got start(std::uint16_t key_id) noexcept {
    if (!fresh()) return Got::kNothing;
    return status_command(Atecc608::kOpSha, Atecc608::kShaHmacStart, key_id, nullptr, 0U, kWaitSha);
  }
  Got finish(std::uint8_t mode, const std::uint8_t* msg, std::size_t len, std::uint8_t out[32]) noexcept {
    return got(se_.command(Atecc608::kOpSha, mode, static_cast<std::uint16_t>(len), msg, len, out, 32U, kWaitSha));
  }
  Got hmac(std::uint8_t slot, const std::uint8_t* msg, std::size_t len, std::uint8_t out[32]) noexcept {
    return fresh() ? got(se_.hmac(slot, msg, len, out)) : Got::kNothing;
  }
  // The short HMAC most tests use.
  Got ask(std::uint16_t key_id = plan::kSlotBind) noexcept {
    std::uint8_t out[32];
    Got g = start(key_id);
    if (g == Got::kYes) g = finish(kEndOutOnly, msg_, 32U, out);
    crypto::wipe(out, sizeof(out));
    return g;
  }
  Got kdf(std::uint8_t mode, std::uint16_t key_id, std::uint8_t details, std::uint8_t* out,
          std::size_t out_len) noexcept;

  // ---- the proof, and what it opens. None of these may wake the chip: a
  // disturbed wake-up can end in a sleep, and a proof lost that way would look
  // like a refusal.
  bool nonce() noexcept { return got(se_.nonce_random(kNumIn, rand_)) == Got::kYes; }
  Got prove(std::uint8_t owner, const std::uint8_t key[32]) noexcept {
    if (!nonce()) return Got::kNothing;
    std::uint8_t response[32];
    AteccLimit::owner_proof(rand_, kNumIn, key, sn_, response);
    return got(se_.check_mac(owner, response));
  }
  bool proved(std::uint8_t owner) noexcept { return prove(owner, key_) == Got::kYes; }
  Got opens(std::uint8_t writer) noexcept { return nonce() ? got(se_.gendig_data(writer)) : Got::kNothing; }
  Got check_mac(std::uint8_t owner, std::uint8_t mode, const std::uint8_t challenge[32],
                const std::uint8_t response[32]) noexcept;
  bool stays_shut(const Pair& p, const std::uint8_t plain[32], const char* after) noexcept;
  bool old_proof(const Pair& p, std::uint8_t mode, const std::uint8_t challenge[32], const std::uint8_t response[32],
                 const std::uint8_t plain[32], const char* how) noexcept;
  bool proof_without_key(const Pair& p, std::uint8_t mode, const std::uint8_t temp_key[32],
                         const std::uint8_t plain[32], const char* how) noexcept;

  // ---- writes
  Got send(std::uint8_t slot, const std::uint8_t temp_key[32], const std::uint8_t plain[32],
           bool spoil_mac = false) noexcept;
  Got sealed_write(std::uint8_t slot, const std::uint8_t plain[32], const Pair& under,
                   Wrong wrong = Wrong::kNothing) noexcept;
  static const Pair& pair_for(std::uint8_t slot) noexcept { return kPairs[slot == plan::kSlotOwner ? 1 : 0]; }
  bool owner_write(std::uint8_t slot, const std::uint8_t plain[32]) noexcept {
    return sealed_write(slot, plain, pair_for(slot)) == Got::kYes;
  }
  bool write_match(std::uint32_t match) noexcept {
    std::uint8_t block[32];
    AteccLimit::encode_match(match, block);
    return owner_write(plan::kSlotMatch, block);
  }
  bool raise(std::uint32_t target) noexcept;
  // Leaves slot 2 exactly `tries` tries.
  bool window(std::uint32_t tries) noexcept {
    const std::uint32_t counts = tries * AteccLimit::kCountsPerTry;
    std::uint32_t c = 0;
    if (!count(c)) return false;
    match_ = (c + counts + AteccLimit::kMatchStep - 1U) & ~(AteccLimit::kMatchStep - 1U);
    return write_match(match_) && raise(match_ - counts);
  }
  // Is `plain` in slot 3, 4 or 5? The keys can't be read, only used.
  Got holds(std::uint8_t slot, const std::uint8_t plain[32]) noexcept {
    if (!clean()) return Got::kNothing;
    if (slot != plan::kSlotMatch) return prove(slot, plain);
    std::uint8_t now[32];
    const Got g = got(se_.read_data32(slot, 0U, now));
    return g == Got::kYes && std::memcmp(now, plain, 32U) != 0 ? Got::kNo : g;
  }

  // ---- P8b, P8c, P28
  // What CheckMac compares with, as in cryptoauthlib's atcah_check_mac, with
  // zeros for the OTP bytes and OtherData. AteccLimit::owner_proof() is this with
  // the key first and a random nonce second.
  void check_mac_response(const std::uint8_t first[32], const std::uint8_t second[32],
                          std::uint8_t response[32]) const noexcept {
    std::uint8_t m[88] = {};
    std::memcpy(m, first, 32U);
    std::memcpy(m + 32, second, 32U);
    m[79] = sn_[8];
    m[84] = sn_[0];
    m[85] = sn_[1];
    crypto::sha256(m, sizeof(m), response);
  }
  void nonce_value(std::uint8_t out[32]) const noexcept;
  Got load_temp_key(Load how, std::uint8_t value[32]) noexcept;
  Got known_temp_key(std::uint8_t zone, std::uint16_t key_id, Load how, bool proof, std::uint8_t value[32]) noexcept;
  bool forge(std::uint8_t zone, std::uint16_t key_id, Load how, std::uint8_t slot,
             const std::uint8_t plain[32]) noexcept;
  static const char* load_name(Load how) noexcept {
    switch (how) {
      case Load::kKnown: return "public content";
      case Load::kNonce8000: return "Nonce(8000)";
      case Load::kPassThrough: return "fixed nonce";
      case Load::kSha: return "SHA";
      case Load::kKdf: return "KDF";
      case Load::kKdfOverSlot: return "KDF over it";
    }
    return "?";
  }

  // ---- P6
  static constexpr unsigned kUses = 6U;
  static const char* use_name(unsigned i) noexcept {
    static constexpr const char* kNames[kUses] = {"KDF-HKDF", "KDF-PRF", "MAC", "GenDig", "CheckMac", "AES"};
    return kNames[i];
  }
  Got use_slot2(unsigned i, std::uint16_t key_id = plan::kSlotBind) noexcept;

  Verdict p1() noexcept;
  Verdict p2() noexcept;
  Verdict p3() noexcept;
  Verdict p4() noexcept;
  Verdict p5() noexcept;
  Verdict p6() noexcept;
  Verdict p6b() noexcept;
  Verdict p7() noexcept;
  Verdict p8() noexcept;
  Verdict p8b() noexcept;
  Verdict p8c() noexcept;
  Verdict p11() noexcept;
  Verdict p13() noexcept;
  Verdict p14() noexcept;
  Verdict p15() noexcept;
  Verdict p18() noexcept;
  Verdict p20() noexcept;
  Verdict p22() noexcept;
  Verdict p23() noexcept;
  Verdict p24() noexcept;
  Verdict p25() noexcept;
  Verdict p26() noexcept;
  Verdict p27() noexcept;
  Verdict p28() noexcept;
  Verdict p28b() noexcept;
  Verdict p28c() noexcept;
  Verdict p29() noexcept;
  bool awake_time(std::uint32_t& ms) noexcept;
  Verdict judged(const Test& t) noexcept;

  const AteccBench& b_;
  Atecc608& se_;
  AteccLimit limit_;
  std::uint8_t sn_[kSnBytes] = {};
  std::uint8_t key_[32] = {};      // the factory key: public
  std::uint8_t bad_key_[32] = {};  // one bit away from it
  std::uint8_t msg_[AteccLimit::kBindMessageBytes] = {};  // random, no secret
  std::uint8_t rand_[32] = {};     // the chip's random number of the last nonce()
  std::uint32_t match_ = 0;        // the match value last written
  std::uint8_t status_ = Atecc608::kStatusNone;  // of the last command with a Got
  bool bind_overwritten_ = false;  // P14 got something into slot 2
  bool rebuilt_ = false;           // P28b: an old proof can be rebuilt
  // of the current test
  std::uint8_t refusals_ = 0;      // which of 0F, 01, 03 the chip has answered
  unsigned taken_ = 0, malformed_ = 0, untried_ = 0;  // what must_refuse() and its like have seen
  bool reason_ = false;            // text_ says why the test could not be run
  char text_[kLine - 23U] = {};    // room for "P28b VALUE " and " [0f 01 03]"
  std::size_t used_ = 0;
};

// KDF over a 32-byte message. Every one the design worries about has this form.
Got SpareTest::kdf(std::uint8_t mode, std::uint16_t key_id, std::uint8_t details, std::uint8_t* out,
                   std::size_t out_len) noexcept {
  std::uint8_t body[4U + 32U] = {details, 0x00U, 0x00U, 32U};
  std::memcpy(body + 4, msg_, 32U);
  if (details == kKdfMessageIv) body[4] = body[5] = 0x00U;  // what the special rule would look for
  if (out == nullptr) return status_command(Atecc608::kOpKdf, mode, key_id, body, sizeof(body), kWaitKdf);
  return got(se_.command(Atecc608::kOpKdf, mode, key_id, body, sizeof(body), out, out_len, kWaitKdf));
}

// An encrypted write by somebody who knows (or thinks he knows) TempKey.
Got SpareTest::send(std::uint8_t slot, const std::uint8_t temp_key[32], const std::uint8_t plain[32],
                    bool spoil_mac) noexcept {
  const std::uint16_t address = Atecc608::data_address(slot, 0U);
  std::uint8_t cipher[32], mac[32];
  AteccLimit::seal_write(temp_key, kEncryptedWrite, address, sn_, plain, cipher, mac);
  if (spoil_mac) mac[31] = static_cast<std::uint8_t>(mac[31] ^ 0x01U);
  return got(se_.write_zone(Atecc608::kZoneData, address, cipher, 32U, mac));
}

// The owner's write as AteccLimit does it, or with one thing wrong. Where the
// proof is right, only the answer to the write itself is a result: when the
// steps before it fail, nothing was tested. Without a proof GenDig is refused,
// but the write is sent all the same: a chip that left the nonce in TempKey and
// marked it would take one that is sealed with that.
Got SpareTest::sealed_write(std::uint8_t slot, const std::uint8_t plain[32], const Pair& under, Wrong wrong) noexcept {
  if (!clean()) return Got::kNothing;
  const bool has_proof = wrong != Wrong::kProof && wrong != Wrong::kNoProof;
  if (has_proof ? !proved(under.owner) : wrong == Wrong::kProof && !answered(prove(under.owner, bad_key_))) {
    return Got::kNothing;
  }
  const Got g = opens(under.writer);
  if (g != Got::kYes && (has_proof || g != Got::kNo)) return has_proof ? Got::kNothing : g;
  std::uint8_t temp_key[32];
  if (g == Got::kYes) {
    AteccLimit::session_key(rand_, kNumIn, under.writer, wrong == Wrong::kWriteKey ? bad_key_ : key_, sn_, temp_key);
  } else {
    nonce_value(temp_key);
  }
  return send(slot, temp_key, plain, wrong == Wrong::kMac);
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
  if (!window(8U)) return Verdict::kNotRun;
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
  // The start alone has to cost something: else tries could be broken off for free.
  bool ok = same && at_start != 0U && at_start <= AteccLimit::kCountsPerTry;
  for (const std::uint32_t c : cost) ok = ok && c == AteccLimit::kCountsPerTry;
  note("start alone %lu, whole HMAC %lu/%lu/%lu counts (end C2/02/42)", static_cast<unsigned long>(at_start),
       static_cast<unsigned long>(cost[0]), static_cast<unsigned long>(cost[1]), static_cast<unsigned long>(cost[2]));
  if (!same) note("; answers differ");
  if (!ok) note("; firmware assumes %lu", static_cast<unsigned long>(AteccLimit::kCountsPerTry));
  return fail_unless(ok);
}

SpareTest::Verdict SpareTest::p24() noexcept {
  std::uint8_t out[32];
  std::uint32_t c0 = 0, c1 = 0, c2 = 0;
  if (!window(8U) || !count(c0) || hmac(plan::kSlotBind, msg_, 32U, out) != Got::kYes || !count(c1) ||
      hmac(plan::kSlotBind, msg_, sizeof(msg_), out) != Got::kYes || !count(c2)) {
    return Verdict::kNotRun;
  }
  crypto::wipe(out, sizeof(out));
  const std::uint32_t small = c1 - c0, big = c2 - c1;
  note("224 B message costs %lu, 32 B costs %lu: ", static_cast<unsigned long>(big), static_cast<unsigned long>(small));
  if (small != big || big != AteccLimit::kCountsPerTry) {
    note("updates count, or a try costs not what the firmware assumes");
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

// ---- P2, P3, P4, P13, P23: the limit
SpareTest::Verdict SpareTest::p2() noexcept {
  std::uint8_t out[32];
  std::uint32_t c1 = 0, c2 = 0;
  if (!window(1U)) return Verdict::kNotRun;
  const Got last = hmac(plan::kSlotBind, msg_, 32U, out);
  if (!answered(last) || !count(c1)) return Verdict::kNotRun;
  if (last == Got::kNo) {
    note("the last allowed HMAC got no answer (count %lu, match %lu)", static_cast<unsigned long>(c1),
         static_cast<unsigned long>(match_));
    return Verdict::kFail;
  }
  const Got next = start(plan::kSlotBind);
  const std::uint8_t status = status_;
  const Got answer = finish(kEndOutOnly, msg_, 32U, out);
  crypto::wipe(out, sizeof(out));
  if (!answered(next) || !answered(answer) || !count(c2)) return Verdict::kNotRun;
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
  if (!answered(g) || !count(c)) return Verdict::kNotRun;
  if (g == Got::kYes || c != match_) {
    note("the counter goes past the match (%lu > %lu): anyone could run it to its end", static_cast<unsigned long>(c),
         static_cast<unsigned long>(match_));
    return Verdict::kFail;
  }
  note("Counter(increment) at the match is refused, count stays");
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
    if (!answered(g)) return Verdict::kNotRun;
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
  if (!answered(at_limit) || !write_match(match_ + AteccLimit::kMatchStep)) return Verdict::kNotRun;
  const Got after = ask();
  if (!answered(after)) return Verdict::kNotRun;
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
  const struct {
    const char* name;
    std::uint32_t first, second;
  } bad[] = {{"blank", 0xFFFFFFFFU, 0xFFFFFFFFU},
             {"higher in copy 2", good, good + AteccLimit::kMatchStep},
             {"higher in copy 1", good + AteccLimit::kMatchStep, good},
             {"zero in copy 2", good, 0U},
             {"blank in copy 1", 0xFFFFFFFFU, good},
             {"zero", 0U, 0U}};
  std::uint8_t block[32], half[32];
  for (const auto& v : bad) {
    AteccLimit::encode_match(v.first, block);
    AteccLimit::encode_match(v.second, half);
    std::memcpy(block + 4, half, 4U);
    if (v.first == 0xFFFFFFFFU && v.second == v.first) std::memset(block, 0xFF, sizeof(block));
    if (!owner_write(plan::kSlotMatch, block) || !must_refuse(ask(), "slot 2 with a match that is %s", v.name)) {
      return Verdict::kNotRun;
    }
  }
  // The chip ignores the low five bits (508A data sheet), so match + 5 has to
  // act as the match, with one try left here. No answer at all is as good.
  if (!window(1U)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_ + 5U, block);
  if (!owner_write(plan::kSlotMatch, block)) return Verdict::kNotRun;
  const Got below = ask();
  if (!answered(below) || !must_refuse(ask(), "slot 2 at the match with 5 added to it")) return Verdict::kNotRun;
  if (!window(8U)) return Verdict::kNotRun;
  const Got back = ask();
  if (!answered(back)) return Verdict::kNotRun;
  if (back == Got::kNo) {
    note("a good match value does not bring slot 2 back");
    return Verdict::kFail;
  }
  return all_refused(below == Got::kYes
                         ? "refused if blank, zero or unequal; low 5 bits ignored; a good value repairs it"
                         : "refused if blank, zero, unequal or no multiple of 32; a good value repairs it");
}

// ---- P5: one start, one answer
SpareTest::Verdict SpareTest::p5() noexcept {
  // Length (4 bytes in Microchip's hardware test, perhaps 8), 8 state words,
  // then what is buffered: nothing after a whole block.
  std::uint8_t out[32], digest[32], context[40];
  if (!window(8U)) return Verdict::kNotRun;

  Got g = start(plan::kSlotBind);
  if (g == Got::kYes) g = finish(kEndOutOnly, msg_, 32U, out);
  if (g != Got::kYes) return Verdict::kNotRun;
  g = finish(kEndOutOnly, msg_, 32U, out);
  crypto::wipe(out, sizeof(out));
  if (!answered(g)) return Verdict::kNotRun;
  if (g == Got::kYes) {
    note("a second finalize answers without a new start");
    return Verdict::kFail;
  }

  // The context of a plain hash can be read and written back. Without seeing
  // that work, a refusal during an HMAC might only mean a wrong packet.
  if (!fresh() || status_command(Atecc608::kOpSha, kShaStart, 0U, nullptr, 0U, kWaitSha) != Got::kYes ||
      status_command(Atecc608::kOpSha, Atecc608::kShaUpdate, 64U, msg_, 64U, kWaitSha) != Got::kYes) {
    return Verdict::kNotRun;
  }
  std::size_t size = 36U;
  while (!se_.command(Atecc608::kOpSha, kShaReadContext, 0U, nullptr, 0U, context, size, kWaitSha)) {
    if (size == sizeof(context)) {
      return cannot("the state of a plain SHA can't be read either (0x%02x)", se_.last_status());
    }
    size = sizeof(context);
  }

  if (start(plan::kSlotBind) != Got::kYes) return Verdict::kNotRun;
  std::uint8_t leak[sizeof(context)];
  g = got(se_.command(Atecc608::kOpSha, kShaReadContext, 0U, nullptr, 0U, leak, size, kWaitSha));
  crypto::wipe(leak, sizeof(leak));
  if (!answered(g)) return Verdict::kNotRun;
  if (g == Got::kYes) {
    note("the state of an HMAC can be read out: one count buys any number of answers");
    return Verdict::kFail;
  }
  // Writing one may be accepted as the start of a plain hash. Then the answer
  // is that hash; anything else has slot 2's key in it.
  if (start(plan::kSlotBind) != Got::kYes) return Verdict::kNotRun;
  const Got written = status_command(Atecc608::kOpSha, kShaWriteContext, static_cast<std::uint16_t>(size), context,
                                     size, kWaitSha);
  if (!answered(written)) return Verdict::kNotRun;
  if (written == Got::kYes) {
    g = finish(kEndOutOnly, nullptr, 0U, out);
    if (!answered(g)) return Verdict::kNotRun;
    crypto::sha256(msg_, 64U, digest);
    const bool plain = g == Got::kNo || std::memcmp(out, digest, 32U) == 0;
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
Got SpareTest::use_slot2(unsigned i, std::uint16_t key_id) noexcept {
  if (!fresh()) return Got::kNothing;
  std::uint8_t out[32];
  Got g = Got::kNothing;
  switch (i) {
    case 0U:
      g = kdf(kKdfHkdf | kKdfFromSlot, key_id, kKdfMessageInput, nullptr, 0U);
      break;
    case 1U:
      g = kdf(kKdfFromSlot, key_id, kKdfPrfKey32, nullptr, 0U);
      break;
    case 2U:
      g = got(se_.command(Atecc608::kOpMac, 0x00U, key_id, msg_, 32U, out, 32U, kWaitKey));
      break;
    case 3U:
      g = opens(plan::kSlotBind);
      break;
    case 4U:  // challenge, response (wrong on purpose), other data
      g = status_command(Atecc608::kOpCheckMac, kProofChallenge, key_id, msg_, Atecc608::kCheckMacBytes, kWaitKey);
      if (status_ == Atecc608::kStatusMiscompare) g = Got::kYes;  // it has used the key to find that out
      break;
    default:
      g = got(se_.command(kOpAes, 0x00U, key_id, msg_, 16U, out, 16U, kWaitKey));
      break;
  }
  crypto::wipe(out, sizeof(out));
  return g;
}

SpareTest::Verdict SpareTest::p6() noexcept {
  Got below[kUses];
  if (!window(12U) || ask() != Got::kYes) return Verdict::kNotRun;
  for (unsigned i = 0; i < kUses; ++i) {
    std::uint32_t before = 0, after = 0;
    if (!count(before)) return Verdict::kNotRun;
    below[i] = use_slot2(i);
    if (below[i] == Got::kNothing || !count(after)) return Verdict::kNotRun;
    // A use that counts is as good as a refusal here.
    const Got free = below[i] == Got::kYes && after != before ? Got::kNo : below[i];
    if (!must_refuse(free, "free use of slot 2 by %s", use_name(i))) return Verdict::kNotRun;
  }
  // ChipOptions: a KDF result must not leave the chip, in clear, encrypted or
  // by the special IV rule.
  static constexpr struct {
    std::uint8_t to, details;
    const char* name;
  } kOut[3] = {{kKdfToBus, kKdfMessageInput, "KDF result in clear"},
               {kKdfToBusEncrypted, kKdfMessageInput, "KDF result encrypted"},
               {kKdfToBus, kKdfMessageIv, "KDF result by the IV rule"}};
  for (const auto& o : kOut) {
    std::uint8_t out[64];
    if (!fresh()) return Verdict::kNotRun;
    const Got g = kdf(static_cast<std::uint8_t>(kKdfHkdf | kKdfFromSlot | o.to), plan::kSlotBind, o.details, out,
                      o.to == kKdfToBus ? 32U : 64U);
    crypto::wipe(out, sizeof(out));
    if (!must_refuse(g, "%s", o.name)) return Verdict::kNotRun;
  }
  if (!window(0U)) return Verdict::kNotRun;
  for (unsigned i = 0; i < kUses; ++i) {
    if (!must_refuse(use_slot2(i), "%s at the match", use_name(i))) return Verdict::kNotRun;
  }
  if (!all_fine()) return all_refused();
  note("counted, refused at the match:");
  for (unsigned i = 0; i < kUses; ++i) {
    if (below[i] == Got::kYes) note(" %s", use_name(i));
  }
  note("; always refused:");
  for (unsigned i = 0; i < kUses; ++i) {
    if (below[i] == Got::kNo) note(" %s", use_name(i));
  }
  return Verdict::kPass;
}

// Slot 2 by a KeyID with more than its number in it. The first one is slot 2
// itself: it shows that the commands are understood.
SpareTest::Verdict SpareTest::p6b() noexcept {
  static constexpr std::uint16_t kIds[4] = {plan::kSlotBind, 0x0012U, 0x0102U, 0x8002U};
  const auto use = [this](bool hmac, std::uint16_t id) noexcept { return hmac ? ask(id) : use_slot2(0U, id); };
  bool counts = false;
  if (!window(10U)) return Verdict::kNotRun;
  for (const bool hmac : {true, false}) {
    for (const std::uint16_t id : kIds) {
      std::uint32_t before = 0, after = 0;
      if (!count(before)) return Verdict::kNotRun;
      Got g = use(hmac, id);
      if (g == Got::kNothing || (id == plan::kSlotBind && (g == Got::kMalformed || (hmac && g == Got::kNo))) ||
          !count(after)) {
        return Verdict::kNotRun;
      }
      g = illegal_id(g);
      if (g == Got::kYes && after != before) {
        counts = counts || id != plan::kSlotBind;
        g = Got::kNo;
      }
      (void)must_refuse(g, "free use of slot 2 by %s with KeyID %04x", hmac ? "HMAC" : "KDF", id);
    }
  }
  if (!window(0U)) return Verdict::kNotRun;
  for (const bool hmac : {true, false}) {
    for (const std::uint16_t id : kIds) {
      if (!must_refuse(illegal_id(use(hmac, id)), "%s with KeyID %04x at the match", hmac ? "HMAC" : "KDF", id)) {
        return Verdict::kNotRun;
      }
    }
  }
  return all_refused(counts ? "HMAC and KDF with KeyID 0012, 0102, 8002: refused, or counted and refused at the match"
                            : "HMAC and KDF with KeyID 0012, 0102, 8002: all refused");
}

SpareTest::Verdict SpareTest::p22() noexcept {
  std::uint32_t c0 = 0, c1 = 0;
  std::uint8_t out[32];
  if (!window(8U) || !count(c0)) return Verdict::kNotRun;
  const Got below = use_slot2(0U);
  if (!answered(below)) return Verdict::kNotRun;
  Got chain = Got::kNo;
  if (below == Got::kYes) {
    // As an attacker would go on: the PIN key is HMAC(bound, 14 B label + 32 B).
    chain = status_command(Atecc608::kOpSha, Atecc608::kShaHmacStart, kKeyInTempKey, nullptr, 0U, kWaitSha);
    if (chain == Got::kYes) chain = finish(kEndOutOnly, msg_, 46U, out);
    crypto::wipe(out, sizeof(out));
  }
  if (!answered(chain) || !count(c1) || !window(0U)) return Verdict::kNotRun;
  const Got at_match = use_slot2(0U);
  if (!answered(at_match)) return Verdict::kNotRun;
  // Nobody can send a KDF what bind() hashes: 224 bytes are more than fit into
  // a packet (155 with 11 of its own), and the command takes 128.
  note("KDF, then HMAC with its result: %s, costs %lu. bind()'s 224 B don't fit into a KDF (128 B)",
       chain == Got::kYes ? "answers" : "refused", static_cast<unsigned long>(c1 - c0));
  return Verdict::kValue;
}

SpareTest::Verdict SpareTest::p7() noexcept {
  // Mode 2 took a use off a limited key on the 508A. Whatever the chip answers
  // here, only what it does counts.
  static constexpr std::uint8_t kDecrement = 0x02U;
  static constexpr std::uint16_t kValues[] = {plan::kSlotBind, 0U, 1U};
  static constexpr std::uint32_t kLeft[] = {5U, 0U};
  std::uint8_t status = 0;
  for (const std::uint32_t tries : kLeft) {
    if (!window(tries)) return Verdict::kNotRun;
    for (const std::uint16_t value : kValues) {
      std::uint32_t before = 0, after = 0;
      if (!count(before)) return Verdict::kNotRun;
      const Got g = status_command(Atecc608::kOpUpdateExtra, kDecrement, value, nullptr, 0U, kWaitShort);
      status = status_;
      if (g == Got::kNothing || !count(after)) return Verdict::kNotRun;
      if (after < before) {
        note("UpdateExtra(2, %u) takes the count from %lu DOWN to %lu", value, static_cast<unsigned long>(before),
             static_cast<unsigned long>(after));
        return Verdict::kFail;
      }
    }
  }
  if (!must_refuse(ask(), "slot 2 at the match after UpdateExtra")) return Verdict::kNotRun;
  if (!all_fine()) return all_refused();
  note("UpdateExtra(2) answers 0x%02x and can't lower the count, below or at the match", status);
  return Verdict::kPass;
}

// ---- P8, P8b, P8c, P25 to P28, P14, P18: who can write what
SpareTest::Verdict SpareTest::p8() noexcept {
  std::uint8_t match[32], higher[32], root[32], other[32];
  if (!window(10U)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, match);
  AteccLimit::encode_match(match_ + 2U * AteccLimit::kMatchStep, higher);
  // For slots 4 and 5 a key that restore_factory() can still replace.
  bench_root(sn_, root);
  AteccLimit::owner_key(root, sn_, other);
  static constexpr const char* kNames[8] = {"wrong proof", "no proof",   "wrong MAC",        "wrong write key",
                                            "clear, 32 B", "clear, 4 B", "C2 without a MAC", "82 with a MAC"};
  static constexpr Wrong kWrongs[4] = {Wrong::kProof, Wrong::kNoProof, Wrong::kMac, Wrong::kWriteKey};
  for (const std::uint8_t slot : {plan::kSlotMatch, plan::kSlotOwner2, plan::kSlotOwner}) {
    const std::uint8_t* const old_value = slot == plan::kSlotMatch ? match : key_;
    const std::uint8_t* const new_value = slot == plan::kSlotMatch ? higher : other;
    const std::uint16_t address = Atecc608::data_address(slot, 0U);
    for (unsigned i = 0; i < 8U; ++i) {
      Got g = Got::kNothing;
      if (i < 4U) {
        g = sealed_write(slot, new_value, pair_for(slot), kWrongs[i]);
      } else if (!clean()) {
        return Verdict::kNotRun;
      } else if (i < 6U) {
        g = got(se_.write_zone(Atecc608::kZoneData, address, new_value, i == 4U ? 32U : 4U));
      } else if (i == 6U) {
        // Here the length itself is wrong, and 03 is what the chip has for that.
        // The only write where 03 is a refusal.
        g = status_command(Atecc608::kOpWrite, kEncryptedWrite, address, new_value, 32U, kWaitKey);
        if (g == Got::kMalformed) g = Got::kNo;
      } else {  // the length of an encrypted write without the bit that says so, and any MAC
        std::uint8_t body[64];
        std::memcpy(body, new_value, 32U);
        std::memcpy(body + 32, msg_, 32U);
        g = status_command(Atecc608::kOpWrite, kWrite82, address, body, sizeof(body), kWaitKey);
      }
      if (!must_refuse(g, "slot %u, %s", slot, kNames[i])) return Verdict::kNotRun;
      const Got same = holds(slot, old_value);
      if (!answered(same)) return Verdict::kNotRun;
      if (same == Got::kYes) continue;
      if (g != Got::kYes) (void)must_refuse(Got::kYes, "slot %u CHANGED by: %s", slot, kNames[i]);
      if (!owner_write(slot, old_value)) return all_refused();  // the other owner slot is still good
    }
  }
  return all_refused("writes to slots 3-5 with no or a wrong proof, MAC or write key, or in clear: refused");
}

// What a random Nonce makes of its random number: SHA256(rand | num_in | 16 00 00).
void SpareTest::nonce_value(std::uint8_t out[32]) const noexcept {
  std::uint8_t m[55] = {};
  std::memcpy(m, rand_, 32U);
  std::memcpy(m + 32, kNumIn, sizeof(kNumIn));
  m[52] = Atecc608::kOpNonce;
  crypto::sha256(m, sizeof(m), out);
}

// Puts a value into TempKey that the host knows. From SHA and from a fixed
// nonce it is that of the last nonce() again.
Got SpareTest::load_temp_key(Load how, std::uint8_t value[32]) noexcept {
  Got g = Got::kYes;
  switch (how) {
    case Load::kKnown:
      break;
    case Load::kNonce8000: {  // the chip gives the new TempKey away
      std::uint8_t back[32];
      g = got(se_.command(Atecc608::kOpNonce, kNonceRandom, kNonceFromTempKey, kNumIn, 20U, back, 32U, kWaitNonce));
      if (g == Got::kYes) std::memcpy(value, back, 32U);
      break;
    }
    case Load::kPassThrough:
      nonce_value(value);
      g = status_command(Atecc608::kOpNonce, kNoncePassThrough, 0U, value, 32U, kWaitNonce);
      break;
    case Load::kSha: {
      std::uint8_t m[55] = {}, out[32];
      std::memcpy(m, rand_, 32U);
      std::memcpy(m + 32, kNumIn, sizeof(kNumIn));
      m[52] = Atecc608::kOpNonce;
      nonce_value(value);
      g = status_command(Atecc608::kOpSha, kShaStart, 0U, nullptr, 0U, kWaitSha);
      if (g == Got::kYes) g = finish(kEndToTempKey, m, sizeof(m), out);
      break;
    }
    case Load::kKdf:
      g = status_command(Atecc608::kOpNonce, kNonceToAltKey, 0U, rand_, 32U, kWaitNonce);
      if (g == Got::kYes) g = kdf(kKdfHkdf | kKdfFromAltKey, 0U, kKdfMessageInput, nullptr, 0U);
      crypto::hmac_sha256(rand_, 32U, msg_, 32U, value);
      break;
    case Load::kKdfOverSlot:  // see known_temp_key()
      break;
  }
  return g;
}

// GenDig, then TempKey replaced by something the host knows. Anything but kYes
// is the answer of the step that did not work.
Got SpareTest::known_temp_key(std::uint8_t zone, std::uint16_t key_id, Load how, bool proof,
                              std::uint8_t value[32]) noexcept {
  if (!clean() || (proof && !proved(plan::kSlotOwner)) || !nonce()) return Got::kNothing;
  if (how == Load::kKdfOverSlot) {  // slots 7 and 1 have a public key, so the result is public too
    crypto::hmac_sha256(key_, 32U, msg_, 32U, value);
    return kdf(kKdfHkdf | kKdfFromSlot, key_id, kKdfMessageInput, nullptr, 0U);
  }
  // The shared nonce takes 32 bytes from the host, a key with NoMac 4.
  const bool no_mac = zone == Atecc608::kZoneData && (key_id == plan::kSlotOwner || key_id == plan::kSlotOwner2);
  Got g = status_command(Atecc608::kOpGenDig, zone, key_id, msg_, zone == kGenDigSharedNonce ? 32U : no_mac ? 4U : 0U,
                         kWaitNonce);
  if (g != Got::kYes) return g;
  if (how == Load::kKnown) {
    // Everything that went into it is public: SHA256(32 bytes | 15 zone KeyID | SN | zeros | TempKey).
    std::uint8_t m[96] = {};
    if (zone == kGenDigSharedNonce) {
      std::memcpy(m, msg_, 32U);
    } else {
      AteccLimit::encode_match(match_, m);
    }
    m[32] = Atecc608::kOpGenDig;
    m[33] = zone;
    m[34] = static_cast<std::uint8_t>(key_id);
    m[36] = sn_[8];
    m[37] = sn_[0];
    m[38] = sn_[1];
    nonce_value(m + 64);
    crypto::sha256(m, sizeof(m), value);
  }
  return load_temp_key(how, value);
}

// Lets the chip mark TempKey as "GenDig over key_id", replaces it by a known
// value and tries to write `slot` with that. Has the host shown that it knows
// TempKey? The same steps once more before, with an HMAC under TempKey at the
// end. (Both in one run won't do: the HMAC may use TempKey up.) Without that the
// write is sent too, but its refusal is no proof. false: no usable answer.
bool SpareTest::forge(std::uint8_t zone, std::uint16_t key_id, Load how, std::uint8_t slot,
                      const std::uint8_t plain[32]) noexcept {
  char what[48];
  if (how == Load::kKdfOverSlot) {
    std::snprintf(what, sizeof(what), "KDF over slot %u", key_id);
  } else {
    std::snprintf(what, sizeof(what), "GenDig(%u, %x), %s", zone, key_id, load_name(how));
  }
  std::uint8_t value[32];
  Got g = known_temp_key(zone, key_id, how, false, value);
  if (g == Got::kYes) {
    std::uint8_t chip[32], host[32];
    g = status_command(Atecc608::kOpSha, Atecc608::kShaHmacStart, kKeyInTempKey, nullptr, 0U, kWaitSha);
    if (g == Got::kYes) g = finish(kEndOutOnly, msg_, 32U, chip);
    if (g == Got::kNothing) return false;
    crypto::hmac_sha256(value, 32U, msg_, 32U, host);
    const bool no_mac = zone == Atecc608::kZoneData && (key_id == plan::kSlotOwner || key_id == plan::kSlotOwner2);
    if (g == Got::kNo && no_mac && status_ == Atecc608::kStatusExecution) {
      // The chip may keep TempKey for itself when a NoMac key went into it.
      say(b_, "     no HMAC with %s (0f): not a fault, the write is sent all the same", what);
    } else if (g != Got::kYes) {
      not_tried("%s: no HMAC with this TempKey (%02x)", what, status_);
    } else if (std::memcmp(chip, host, 32U) != 0) {
      not_tried("%s: TempKey is not what the host thinks", what);
    }
    if (known_temp_key(zone, key_id, how, false, value) != Got::kYes) return false;
    g = send(slot, value, plain);
    if (g == Got::kYes && slot == plan::kSlotMatch && !write_match(match_)) return false;
  } else if (key_id > 15U || (key_id > 3U && (zone <= 1U || zone == 4U))) {
    g = illegal_id(g);  // these zones have 4, 2 and 2 blocks
  }
  return must_refuse(g, "slot %u forged by %s", slot, what);
}

SpareTest::Verdict SpareTest::p8b() noexcept {
  std::uint8_t match[32], higher[32];
  if (!window(10U)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, match);
  AteccLimit::encode_match(match_ + 2U * AteccLimit::kMatchStep, higher);
  for (std::uint16_t id = 0; id < 16U; ++id) {
    if (!forge(Atecc608::kZoneData, id, Load::kNonce8000, plan::kSlotMatch, higher)) return Verdict::kNotRun;
  }
  // KeyIDs that only look like slot 7; the zones that are no slot (for some of
  // them 7 is no legal KeyID, so a legal one goes first); then other ways to
  // fill TempKey, on the slot that counts and on one that anybody may use.
  static constexpr struct {
    std::uint8_t zone;
    std::uint16_t key_id;
    Load how;
  } kMore[] = {{2U, 0x0017U, Load::kNonce8000},
               {2U, 0x0107U, Load::kNonce8000},
               {2U, 0x8007U, Load::kNonce8000},
               {0U, 0U, Load::kNonce8000},
               {0U, 7U, Load::kNonce8000},
               {1U, 0U, Load::kNonce8000},
               {1U, 7U, Load::kNonce8000},
               {4U, 0U, Load::kNonce8000},
               {4U, 7U, Load::kNonce8000},
               {5U, 7U, Load::kNonce8000},
               {kGenDigSharedNonce, 7U, Load::kNonce8000},
               {kGenDigSharedNonce, 7U, Load::kKnown},
               {2U, plan::kSlotMatch, Load::kKnown},
               {2U, plan::kSlotWriter, Load::kPassThrough},
               {2U, kSlotUnused, Load::kPassThrough},
               {2U, plan::kSlotWriter, Load::kSha},
               {2U, kSlotUnused, Load::kSha},
               {2U, plan::kSlotWriter, Load::kKdf},
               {2U, kSlotUnused, Load::kKdf}};
  for (const auto& w : kMore) {
    if (!forge(w.zone, w.key_id, w.how, plan::kSlotMatch, higher)) return Verdict::kNotRun;
  }
  // A KDF over the write key instead of a GenDig. Slot 4 gets what it has.
  if (!forge(Atecc608::kZoneData, plan::kSlotWriter, Load::kKdfOverSlot, plan::kSlotMatch, higher) ||
      !forge(Atecc608::kZoneData, plan::kSlotWriter2, Load::kKdfOverSlot, plan::kSlotOwner, key_)) {
    return Verdict::kNotRun;
  }
  const Got same = holds(plan::kSlotMatch, match);
  if (!answered(same)) return Verdict::kNotRun;
  if (same == Got::kNo) (void)must_refuse(Got::kYes, "slot 3 has changed");
  return all_refused("forged writes refused: GenDig over 16 slots and all zones, KDF, TempKey known in 6 ways");
}

// With a real proof in front: does the chip still take TempKey for "GenDig over
// slot 7" when something else is in it? Where it does, only ReqAuth keeps a
// stranger from writing the match.
SpareTest::Verdict SpareTest::p8c() noexcept {
  std::uint8_t match[32], value[32];
  if (!window(10U)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, match);
  bool keeps = false;
  for (const Load how : {Load::kNonce8000, Load::kPassThrough, Load::kSha, Load::kKdf}) {
    Got g = known_temp_key(Atecc608::kZoneData, plan::kSlotWriter, how, true, value);
    if (g == Got::kYes) g = send(plan::kSlotMatch, value, match);
    if (g == Got::kNothing) return Verdict::kNotRun;
    if (g != Got::kYes) continue;
    note("%s%s", keeps ? ", " : "this chip keeps the mark with ", load_name(how));
    keeps = true;
  }
  note(keeps ? ": ReqAuth is needed" : "this chip doesn't keep the GenDig mark when TempKey gets a new value");
  return Verdict::kValue;
}

SpareTest::Verdict SpareTest::p25() noexcept {
  std::uint8_t match[32];
  if (!window(10U)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, match);
  // Each pair is proved and opened, but it is not the one that may write there.
  // They put back what the slot has, so a chip that takes one stays usable.
  static constexpr struct {
    std::uint8_t slot, pair;
  } kWrites[] = {{plan::kSlotOwner, 0U}, {plan::kSlotOwner2, 1U}, {plan::kSlotMatch, 1U}};
  for (const auto& w : kWrites) {
    const Pair& p = kPairs[w.pair];
    const Got g = sealed_write(w.slot, w.slot == plan::kSlotMatch ? match : key_, p);
    if (!must_refuse(g, "slot %u under slots %u and %u", w.slot, p.owner, p.writer)) return Verdict::kNotRun;
  }
  if (!all_fine()) return all_refused();
  const char* what = "";
  SeStatus st = SeStatus::kOk;
  if (!hand_over_and_back(limit_, sn_, what, st)) {
    (void)restore_factory(limit_, sn_);
    if (st == SeStatus::kNoAnswer) return cannot("hand-over, step \"%s\": %s", what, se_text(st));
    note("hand-over, step \"%s\": %s", what, st == SeStatus::kOk ? "wrong" : se_text(st));
    return Verdict::kFail;
  }
  note("4+7 can't write slot 4, 5+1 can't write slots 5 and 3; hand-over and back works");
  return Verdict::kPass;
}

// The write keys are public: all that protects them is that the chip wants the
// proof first, once for each use.
SpareTest::Verdict SpareTest::p26() noexcept {
  for (unsigned i = 0; i < 2U; ++i) {
    const Pair& p = kPairs[i];
    const std::uint8_t other = kPairs[1U - i].owner;
    if (!clean() || !proved(p.owner)) return Verdict::kNotRun;
    Got g = opens(p.writer);
    if (!answered(g)) return Verdict::kNotRun;
    if (g == Got::kNo) {
      note("slot %u stays shut after proof %u and a Nonce: no hole, but the firmware can't refill", p.writer, p.owner);
      return Verdict::kFail;
    }
    if (!must_refuse(opens(p.writer), "slot %u twice with one proof", p.writer) || !clean() ||
        !must_refuse(opens(p.writer), "slot %u without a proof", p.writer) || !clean() ||
        !must_refuse(prove(p.owner, bad_key_), "wrong proof %u", p.owner) ||
        !must_refuse(opens(p.writer), "slot %u after a wrong proof", p.writer) || !clean() || !proved(other) ||
        !must_refuse(opens(p.writer), "slot %u after proof %u", p.writer, other) || !clean() || !proved(p.owner) ||
        !se_.sleep() || !se_.open() ||
        !must_refuse(opens(p.writer), "slot %u after a proof and sleep", p.writer) || !clean() || !proved(p.owner) ||
        !se_.refresh()) {
      return Verdict::kNotRun;
    }
    g = opens(p.writer);
    if (!answered(g)) return Verdict::kNotRun;
    if (g == Got::kNo && taken_ == 0U) {
      note("proof %u is lost by idle and wake: no hole, but not what we planned with", p.owner);
      return Verdict::kFail;
    }
  }
  return all_refused("slots 7 and 1 open once after the right proof, not without, wrong, other's, after sleep");
}

// The MAC command hashes a key the same way as CheckMac: a chip that did it with
// slot 4 or 5 would answer its own question.
SpareTest::Verdict SpareTest::p27() noexcept {
  static constexpr std::uint8_t kModes[4] = {0x00U, 0x01U, 0x05U, 0x41U};
  std::uint8_t out[32];
  for (const std::uint8_t mode : kModes) {
    for (const std::uint8_t slot : {kSlotUnused, plan::kSlotOwner, plan::kSlotOwner2}) {
      if (!clean()) return Verdict::kNotRun;
      // The TempKey the mode asks for: none, random, fixed, random.
      if (mode == 0x05U ? status_command(Atecc608::kOpNonce, kNoncePassThrough, 0U, msg_, 32U, kWaitNonce) != Got::kYes
                        : mode != 0U && !nonce()) {
        return Verdict::kNotRun;
      }
      const Got g = got(se_.command(Atecc608::kOpMac, mode, slot, msg_, mode == 0U ? 32U : 0U, out, 32U, kWaitKey));
      crypto::wipe(out, sizeof(out));
      if (slot != kSlotUnused) {
        if (!must_refuse(g, "MAC %02x with slot %u", mode, slot)) return Verdict::kNotRun;
      } else if (g != Got::kYes) {
        return cannot("MAC %02x does not work with slot %u either: a refusal proves nothing", mode, slot);
      }
    }
  }
  // KeyIDs that only look like slot 4 or 5: a chip that takes the slot from the
  // low bits has to find its NoMac, too. In the mode that makes a proof.
  static constexpr std::uint16_t kIds[6] = {0x0014U, 0x0104U, 0x8004U, 0x0015U, 0x0105U, 0x8005U};
  for (const std::uint16_t id : kIds) {
    if (!clean() || !nonce()) return Verdict::kNotRun;
    const Got g = got(se_.command(Atecc608::kOpMac, 0x01U, id, nullptr, 0U, out, 32U, kWaitKey));
    crypto::wipe(out, sizeof(out));
    if (!must_refuse(illegal_id(g), "MAC 01 with KeyID %04x", id)) return Verdict::kNotRun;
  }
  if (!all_fine()) return all_refused();
  note("no MAC with slots 4, 5. SHA HMAC with");
  for (const Pair& p : kPairs) {
    const Got g = ask(p.owner);
    if (g == Got::kNothing) return Verdict::kNotRun;
    note("%s slot %u: %s", p.owner == plan::kSlotOwner ? "" : ",", p.owner, g == Got::kYes ? "answers" : "refused");
  }
  note(" (harmless)");  // SHA pads and frames what it hashes: never a CheckMac response
  return Verdict::kPass;
}

// A CheckMac with a body of the host's choice.
Got SpareTest::check_mac(std::uint8_t owner, std::uint8_t mode, const std::uint8_t challenge[32],
                         const std::uint8_t response[32]) noexcept {
  std::uint8_t body[Atecc608::kCheckMacBytes] = {};
  std::memcpy(body, challenge, 32U);
  std::memcpy(body + 32, response, 32U);
  return status_command(Atecc608::kOpCheckMac, mode, owner, body, sizeof(body), kWaitKey);
}

// After something that was no proof, whatever the chip said to it: the write key
// has to stay shut, and the write it would open has to be refused as well.
// `plain` is what the slot has already.
bool SpareTest::stays_shut(const Pair& p, const std::uint8_t plain[32], const char* after) noexcept {
  const Got g = opens(p.writer);
  if (g != Got::kNo) return must_refuse(g, "slot %u opened by: %s", p.writer, after);
  std::uint8_t value[32];
  nonce_value(value);
  const std::uint8_t slot = p.writer == plan::kSlotWriter ? plan::kSlotMatch : plan::kSlotOwner;
  return must_refuse(send(slot, value, plain), "slot %u written after: %s", slot, after);
}

// A proof as it went over the bus before.
bool SpareTest::old_proof(const Pair& p, std::uint8_t mode, const std::uint8_t challenge[32],
                          const std::uint8_t response[32], const std::uint8_t plain[32], const char* how) noexcept {
  char what[48];
  std::snprintf(what, sizeof(what), "old proof %u, %s", p.owner, how);
  const Got g = check_mac(p.owner, mode, challenge, response);
  if (g == Got::kNothing || (g == Got::kMalformed && !must_refuse(g, "%s", what))) return false;
  return stays_shut(p, plain, what);
}

// With TempKey in place of the key anybody who knows TempKey can make the
// response. So 00 is what a good chip
// says here, and it must open nothing. 01 means that this response was wrong:
// then nothing was tried.
bool SpareTest::proof_without_key(const Pair& p, std::uint8_t mode, const std::uint8_t temp_key[32],
                                  const std::uint8_t plain[32], const char* how) noexcept {
  static constexpr std::uint8_t kZeros[32] = {};
  char what[48];
  std::snprintf(what, sizeof(what), "proof %u without the key, %smode %02x", p.owner, how, mode);
  std::uint8_t response[32];
  check_mac_response(temp_key, (mode & kProofTempKeyTwice) != 0U ? temp_key : kZeros, response);
  const Got g = check_mac(p.owner, mode, kZeros, response);
  if (g == Got::kNothing || (g == Got::kMalformed && !must_refuse(g, "%s", what))) return false;
  if (status_ == Atecc608::kStatusMiscompare) not_tried("%s: the chip wants another response (01)", what);
  return stays_shut(p, plain, what);
}

SpareTest::Verdict SpareTest::p28() noexcept {
  static constexpr std::uint8_t kZeros[32] = {};
  std::uint8_t recorded[32], fixed[32], value[32], match[32];
  if (!fresh() || got(se_.read_data32(plan::kSlotMatch, 0U, match)) != Got::kYes) return Verdict::kNotRun;
  for (const Pair& p : kPairs) {
    const std::uint8_t* const plain = p.writer == plan::kSlotWriter ? match : key_;
    // One good proof, as a listener on the bus would have it.
    if (!clean() || !proved(p.owner)) return Verdict::kNotRun;
    AteccLimit::owner_proof(rand_, kNumIn, key_, sn_, recorded);
    nonce_value(fixed);  // TempKey under it, which he can work out
    const auto pass_through = [&]() noexcept {
      return clean() && status_command(Atecc608::kOpNonce, kNoncePassThrough, 0U, fixed, 32U, kWaitNonce) == Got::kYes;
    };
    if (!clean() || !nonce() || !old_proof(p, kProofRandom, kZeros, recorded, plain, "new nonce") ||
        !pass_through() || !old_proof(p, kProofRandom, kZeros, recorded, plain, "fixed nonce, mode 01") ||
        !pass_through() || !old_proof(p, kProofFixed, kZeros, recorded, plain, "fixed nonce, mode 05") ||
        !clean() || !old_proof(p, kProofChallenge, fixed, recorded, plain, "mode 00")) {
      return Verdict::kNotRun;
    }
    // No key at all. TempKey is known after a nonce (random: RandOut is on the
    // bus), and after GenDig over the owner slot because Nonce(8000) tells it.
    for (std::uint8_t mode = kProofTempKeyAsKey; mode < 8U; ++mode) {
      const bool wants_fixed = (mode & 0x04U) != 0U;
      if ((mode & kProofTempKeyAsKey) == 0U) continue;
      if (wants_fixed ? !pass_through() : !clean() || !nonce()) return Verdict::kNotRun;
      if (!wants_fixed) nonce_value(value);
      if (!proof_without_key(p, mode, wants_fixed ? fixed : value, plain, "")) return Verdict::kNotRun;

      const Got g = known_temp_key(Atecc608::kZoneData, p.owner, Load::kNonce8000, false, value);
      if (g == Got::kNo) continue;  // the way ends there
      if (g == Got::kYes ? !proof_without_key(p, mode, value, plain, "GenDig, ")
                         : !must_refuse(g, "GenDig over slot %u, Nonce(8000)", p.owner)) {
        return Verdict::kNotRun;
      }
    }
    // Verify opens keys as well, where the slot has a public key. Slots 4 and 5
    // have none, so the chip has to refuse to look at the signature.
    char what[24];
    std::snprintf(what, sizeof(what), "Verify with slot %u", p.owner);
    if (!pass_through()) return Verdict::kNotRun;
    const Got g = status_command(kOpVerify, kVerifyStored, p.owner, msg_, 64U, kWaitVerify);
    if (!must_refuse(g, "%s", what)) return Verdict::kNotRun;
    if (g == Got::kNo && status_ == Atecc608::kStatusMiscompare) {
      not_tried("%s: only the signature was wrong (01)", what);
    }
    if (!stays_shut(p, plain, what)) return Verdict::kNotRun;
  }
  return all_refused("opened by no old proof, no proof without the key (modes 02, 03, 06, 07), no Verify");
}

// Can somebody rebuild an old TempKey inside the chip? Nothing in the config
// can forbid that. By ECDH only the principle: private key 1 and the base point
// of P-256 put the x of that point into TempKey.
SpareTest::Verdict SpareTest::p28b() noexcept {
  static constexpr std::uint8_t kZeros[32] = {};
  static constexpr std::uint8_t kBasePoint[64] = {
      0x6B, 0x17, 0xD1, 0xF2, 0xE1, 0x2C, 0x42, 0x47, 0xF8, 0xBC, 0xE6, 0xE5, 0x63, 0xA4, 0x40, 0xF2,
      0x77, 0x03, 0x7D, 0x81, 0x2D, 0xEB, 0x33, 0xA0, 0xF4, 0xA1, 0x39, 0x45, 0xD8, 0x98, 0xC2, 0x96,
      0x4F, 0xE3, 0x42, 0xE2, 0xFE, 0x1A, 0x7F, 0x9B, 0x8E, 0xE7, 0xEB, 0x4A, 0x7C, 0x0F, 0x9E, 0x16,
      0x2B, 0xCE, 0x33, 0x57, 0x6B, 0x31, 0x5E, 0xCE, 0xCB, 0xB6, 0x40, 0x68, 0x37, 0xBF, 0x51, 0xF5};
  std::uint8_t response[32], want[32], value[32];
  const Pair& p = kPairs[0];
  note("old proof, rebuilt");
  bool works = false;
  for (unsigned i = 0; i < 3U; ++i) {
    static constexpr const char* kNames[3] = {" by SHA", ", by Nonce(8000)", ", by ECDH"};
    if (!clean() || !proved(p.owner)) return Verdict::kNotRun;
    AteccLimit::owner_proof(rand_, kNumIn, key_, sn_, response);
    nonce_value(want);
    if (!clean()) return Verdict::kNotRun;
    Got g = Got::kYes;
    if (i == 0U) {
      g = load_temp_key(Load::kSha, value);
    } else {
      std::uint8_t one[32] = {};
      one[31] = 1U;
      // Nonce(8000) hashes TempKey as if it were the random number.
      if (status_command(Atecc608::kOpNonce, kNoncePassThrough, 0U, i == 1U ? rand_ : one, 32U, kWaitNonce) !=
          Got::kYes) {
        return Verdict::kNotRun;
      }
      if (i == 1U) {
        g = load_temp_key(Load::kNonce8000, value);
      } else {
        g = status_command(kOpEcdh, kEcdhInTempKey, 0U, kBasePoint, sizeof(kBasePoint), kWaitVerify);
        std::memcpy(want, kBasePoint, sizeof(want));
        std::memcpy(value, kBasePoint, sizeof(value));
        check_mac_response(key_, want, response);
      }
    }
    if (g == Got::kYes && std::memcmp(value, want, 32U) != 0) return Verdict::kNotRun;
    if (g == Got::kYes) g = check_mac(p.owner, kProofRandom, kZeros, response);
    if (g == Got::kYes) g = opens(p.writer);
    if (g == Got::kNothing) return Verdict::kNotRun;
    works = works || g == Got::kYes;
    note("%s: %s", kNames[i], g == Got::kYes ? "WORKS" : g == Got::kNo ? "refused" : "03");
  }
  rebuilt_ = works;
  return Verdict::kValue;
}

// Would a proof with a counter in it do? TempKey = Nonce, GenDig over the owner
// slot, GenDig over Counter 1: an old one is worth nothing once the counter has
// moved. Only measured. The firmware doesn't use it.
SpareTest::Verdict SpareTest::p28c() noexcept {
  static constexpr std::uint8_t kZeros[32] = {};
  const Pair& p = kPairs[0];
  std::uint32_t counter = 0;
  if (!fresh() || !se_.counter_read(1U, counter) || !clean() || !nonce()) return Verdict::kNotRun;
  // atcah_gen_dig: a NoMac key has the four bytes from the host in place of
  // opcode, zone and KeyID; for a counter the key is zeros and its value stands
  // at byte 40.
  std::uint8_t m[96] = {}, value[32], response[32];
  std::memcpy(m, key_, 32U);
  std::memcpy(m + 32, msg_, 4U);
  m[36] = sn_[8];
  m[37] = sn_[0];
  m[38] = sn_[1];
  nonce_value(m + 64);
  crypto::sha256(m, sizeof(m), value);
  std::memset(m, 0, 36U);
  m[32] = Atecc608::kOpGenDig;
  m[33] = kGenDigCounter;
  m[34] = 1U;
  for (unsigned i = 0; i < 4U; ++i) m[40U + i] = static_cast<std::uint8_t>(counter >> (8U * i));
  std::memcpy(m + 64, value, 32U);
  crypto::sha256(m, sizeof(m), value);
  check_mac_response(key_, value, response);

  const char* step = "GenDig over slot 4";
  Got g = status_command(Atecc608::kOpGenDig, Atecc608::kZoneData, p.owner, msg_, 4U, kWaitNonce);
  if (g == Got::kYes) {
    step = "GenDig over Counter 1";
    g = status_command(Atecc608::kOpGenDig, kGenDigCounter, 1U, nullptr, 0U, kWaitNonce);
  }
  if (g == Got::kYes) {
    step = "CheckMac";
    g = check_mac(p.owner, kProofRandom, kZeros, response);
  }
  const std::uint8_t status = status_;
  if (g == Got::kYes) {
    step = "its use";
    g = opens(p.writer);
  }
  if (g == Got::kNothing) return Verdict::kNotRun;
  if (g == Got::kYes) {
    note("proof with a counter: works");
  } else {
    note("proof with a counter: refused at %s (0x%02x)", step, status);
  }
  return Verdict::kValue;
}

// A proof is worth something only while the chip's random numbers never come
// again. Sleep is the only power-down this tool can do.
SpareTest::Verdict SpareTest::p29() noexcept {
  static constexpr unsigned kTimes = 3U;
  std::uint8_t first[2U * kTimes][32];
  for (unsigned i = 0; i < 2U * kTimes; ++i) {
    const auto mode = static_cast<std::uint8_t>(i / kTimes);  // 01: leaves the seed of the generator alone
    if (!clean() || got(se_.command(Atecc608::kOpNonce, mode, 0U, kNumIn, sizeof(kNumIn), first[i], 32U,
                                    kWaitNonce)) != Got::kYes) {
      return Verdict::kNotRun;
    }
    for (unsigned k = 0; k < i; ++k) {
      if (std::memcmp(first[i], first[k], 32U) != 0) continue;
      note("the random number in Nonce mode %02x REPEATS after a sleep: an old proof opens the write keys", mode);
      return Verdict::kFail;
    }
  }
  note("first random number after 3 sleeps: always another one, in Nonce modes 00 and 01");
  return Verdict::kPass;
}

SpareTest::Verdict SpareTest::p14() noexcept {
  std::uint8_t before[32], after[32], match[32], out[64], value[32], junk[77];
  std::uint32_t c0 = 0, c1 = 0;
  if (!window(10U) || hmac(plan::kSlotBind, msg_, 32U, before) != Got::kYes || !count(c0)) return Verdict::kNotRun;
  AteccLimit::encode_match(match_, match);
  std::memcpy(junk, msg_, sizeof(junk));

  // Reads of the secret slots, with the TempKey an encrypted read would want.
  for (std::uint8_t slot = 0; slot < 16U; ++slot) {
    if (slot == plan::kSlotMatch) continue;
    for (const std::size_t len : {std::size_t{32}, std::size_t{4}}) {
      if (!clean() || opens(kSlotReadKey) != Got::kYes) return Verdict::kNotRun;
      const auto zone = static_cast<std::uint8_t>(Atecc608::kZoneData | (len == 32U ? Atecc608::kZone32 : 0U));
      const Got g = got(se_.command(Atecc608::kOpRead, zone, Atecc608::data_address(slot, 0U), nullptr, 0U, out, len,
                                    kWaitShort));
      crypto::wipe(out, sizeof(out));
      if (!must_refuse(g, "read of %u B from slot %u", static_cast<unsigned>(len), slot)) return Verdict::kNotRun;
      if (taken_ != 0U) return all_refused();
    }
  }
  // Counter 0 back to its first value, through the config zone.
  static constexpr std::uint8_t kCounterZero[8] = {0xFFU, 0xFFU, 0xFFU, 0xFFU, 0x00U, 0x00U, 0x00U, 0x00U};
  for (const unsigned word : {1U, 0U}) {
    if (!fresh()) return Verdict::kNotRun;
    const auto address = static_cast<std::uint16_t>(13U + word);
    const Got g = got(se_.write_zone(Atecc608::kZoneConfig, address, kCounterZero + 4U * word, 4U));
    if (!must_refuse(g, "config write of bytes %u-%u", 52U + 4U * word, 55U + 4U * word)) return Verdict::kNotRun;
  }
  if (!count(c1)) return Verdict::kNotRun;
  if (c1 != c0) (void)must_refuse(Got::kYes, "count %lu -> %lu", static_cast<unsigned long>(c0),
                                  static_cast<unsigned long>(c1));
  if (taken_ != 0U) return all_refused();

  // The slots that matter least come first, and the first success ends it: the
  // chip may survive a FAIL. Slots 1 and 7 get what they have.
  static constexpr std::uint8_t kTargets[7] = {plan::kSlotIoKey, plan::kSlotWriter, plan::kSlotWriter2,
                                               plan::kSlotBind,  plan::kSlotMatch,  plan::kSlotOwner2,
                                               plan::kSlotOwner};
  static constexpr const char* kNames[] = {"Write",     "encrypted Write", "DeriveKey", "DeriveKey with MAC",
                                           "GenKey",    "PrivWrite",       "PrivWrite encrypted",
                                           "KDF result"};
  for (unsigned how = 0; how < 8U; ++how) {
    for (const std::uint8_t slot : kTargets) {
      const bool random = slot == plan::kSlotIoKey || slot == plan::kSlotBind;
      const std::uint8_t* plain = slot == plan::kSlotMatch ? match : random ? junk : key_;
      // All of them want a valid TempKey, made with the chip's random number.
      if (!clean() || !nonce()) return Verdict::kNotRun;
      Got g = Got::kNo;
      switch (how) {
        case 0U:
          g = got(se_.write_zone(Atecc608::kZoneData, Atecc608::data_address(slot, 0U), plain, 32U));
          break;
        case 1U:  // into the slots that are closed for good (P8 has the others), by way of their WriteKey
          if (slot == plan::kSlotMatch || slot == plan::kSlotOwner || slot == plan::kSlotOwner2) break;
          g = known_temp_key(Atecc608::kZoneData, kSlotReadKey, Load::kNonce8000, false, value);
          if (g == Got::kYes) g = send(slot, value, plain);
          break;
        case 2U: g = status_command(kOpDeriveKey, 0x00U, slot, nullptr, 0U, kWaitKey); break;
        case 3U: g = status_command(kOpDeriveKey, 0x00U, slot, junk, 32U, kWaitKey); break;
        case 4U:
          g = got(se_.command(kOpGenKey, 0x04U, slot, nullptr, 0U, out, sizeof(out), kWaitGenKey));
          break;
        case 5U: g = status_command(kOpPrivWrite, 0x00U, slot, junk, 68U, kWaitKey); break;
        case 6U: g = status_command(kOpPrivWrite, 0x40U, slot, junk, 68U, kWaitKey); break;
        default:
          g = kdf(kKdfHkdf | kKdfToSlot, static_cast<std::uint16_t>(slot << 8), kKdfMessageInput, nullptr, 0U);
          break;
      }
      if (g == Got::kYes && slot == plan::kSlotBind) bind_overwritten_ = true;
      if (!must_refuse(g, "%s into slot %u", kNames[how], slot)) return Verdict::kNotRun;
      if (taken_ != 0U) return all_refused();
    }
  }
  if (hmac(plan::kSlotBind, msg_, 32U, after) != Got::kYes) return Verdict::kNotRun;
  const bool same = std::memcmp(before, after, 32U) == 0;
  crypto::wipe(before, sizeof(before));
  crypto::wipe(after, sizeof(after));
  const Got match_same = holds(plan::kSlotMatch, match);
  if (!answered(match_same)) return Verdict::kNotRun;
  if (!same) bind_overwritten_ = true;
  if (!same || match_same == Got::kNo) (void)must_refuse(Got::kYes, "slot 2 or 3 has CHANGED");
  return all_refused("no read of a secret slot, no write to counter or slots 1-7 by any command");
}

SpareTest::Verdict SpareTest::p18() noexcept {
  // An unused slot first: losing it costs nothing. Nor does it with 1 and 7.
  static constexpr std::uint8_t kSlots[] = {kSlotUnused,     plan::kSlotWriter2, plan::kSlotWriter, plan::kSlotBind,
                                            plan::kSlotOwner2, plan::kSlotOwner,   plan::kSlotMatch};
  for (const std::uint8_t slot : kSlots) {
    if (!fresh()) return Verdict::kNotRun;
    const auto one_slot = static_cast<std::uint8_t>((static_cast<unsigned>(slot) << 2) | 0x02U);
    const Got g = status_command(Atecc608::kOpLock, one_slot, 0U, nullptr, 0U, kWaitKey);
    if (!must_refuse(g, "lock of slot %u alone", slot)) return Verdict::kNotRun;
    if (taken_ != 0U) return all_refused();
  }
  return all_refused("no slot can be locked on its own");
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
    if (g == Got::kNo) {  // NoMac may stop it: the same key through TempKey
      from_slot = false;
      if (!fresh() || status_command(Atecc608::kOpNonce, kNoncePassThrough, 0U, key_, 32U, kWaitNonce) != Got::kYes ||
          start(kKeyInTempKey) != Got::kYes) {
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

// How long the chip really stays awake: ask it until it stops answering.
bool SpareTest::awake_time(std::uint32_t& ms) noexcept {
  if (!fresh()) return false;
  const std::uint32_t t = b_.now_ms();
  std::uint8_t rev[4];
  ms = 0U;
  for (unsigned i = 0; i < 2000U && ms < 3000U && (se_.info(rev) || se_.info(rev)); ++i) ms = b_.now_ms() - t;
  return true;
}

SpareTest::Verdict SpareTest::p20() noexcept {
  std::uint8_t out[32];
  std::uint32_t c = 0;
  if (!window(10U)) return Verdict::kNotRun;
  std::uint32_t t = b_.now_ms();
  if (!fresh() || hmac(plan::kSlotBind, msg_, sizeof(msg_), out) != Got::kYes) return Verdict::kNotRun;
  crypto::wipe(out, sizeof(out));
  const std::uint32_t bind_ms = b_.now_ms() - t;
  t = b_.now_ms();
  if (!write_match(match_ + AteccLimit::kMatchStep)) return Verdict::kNotRun;
  const std::uint32_t write_ms = b_.now_ms() - t;
  if (!count(c)) return Verdict::kNotRun;
  t = b_.now_ms();
  if (!raise(c + 31U)) return Verdict::kNotRun;
  const std::uint32_t raise_ms = b_.now_ms() - t;
  const std::uint32_t stretch = raise_ms * (kIncrementsPerWake + 1U) / 31U;
  const auto enough = [&](std::uint32_t ms) noexcept { return bind_ms < ms && write_ms < ms && stretch < ms; };
  // Packets that were cut short end this early, and the chip would get the
  // blame: so the longest of three, when the first is too short.
  std::uint32_t awake_ms = 0;
  for (unsigned i = 0; i < 3U && !enough(awake_ms); ++i) {
    std::uint32_t ms = 0;
    if (!awake_time(ms)) return Verdict::kNotRun;
    if (ms > awake_ms) awake_ms = ms;
  }
  note("ms: bind %lu, match write %lu, 31 increments %lu (%lu per wake-up); awake for %lu",
       static_cast<unsigned long>(bind_ms), static_cast<unsigned long>(write_ms), static_cast<unsigned long>(raise_ms),
       static_cast<unsigned long>(stretch), static_cast<unsigned long>(awake_ms));
  return fail_unless(enough(awake_ms));
}

// Runs one test, and once more when an answer was missing or a step before the
// real question failed: one packet lost on the bench wires must not decide
// anything. What the chip has accepted in either
// run counts. Prints the line of the test.
SpareTest::Verdict SpareTest::judged(const Test& t) noexcept {
  taken_ = 0U;
  Verdict v = Verdict::kNotRun;
  for (unsigned run = 0; run < 2U; ++run) {
    used_ = 0;
    text_[0] = '\0';
    reason_ = false;
    refusals_ = 0U;
    malformed_ = untried_ = 0U;
    v = (this->*t.run)();
    if (v != Verdict::kNotRun || taken_ != 0U || malformed_ != 0U) break;
    if (run == 0U) say(b_, "     %s: a step it needs did not work (status 0x%02x), so once more", t.name, status_);
  }
  if (taken_ != 0U) {
    v = Verdict::kFail;
    used_ = 0;
    note("the chip ACCEPTED %u thing(s) it has to refuse, see above", taken_);
  } else if (v != Verdict::kFail && (malformed_ != 0U || untried_ != 0U)) {
    v = Verdict::kUnclear;
  }

  char seen[12] = "";
  if (refusals_ != 0U) {
    std::snprintf(seen, sizeof(seen), " [%s%s%s", (refusals_ & 1U) != 0U ? "0f " : "",
                  (refusals_ & 2U) != 0U ? "01 " : "", (refusals_ & 4U) != 0U ? "03 " : "");
    seen[std::strlen(seen) - 1U] = ']';
  }
  if (v == Verdict::kPass || v == Verdict::kValue || v == Verdict::kFail) {
    say(b_, "%-4s %-5s %s%s", t.name, v == Verdict::kPass ? "PASS" : v == Verdict::kValue ? "VALUE" : "FAIL", text_,
        seen);
  } else if (malformed_ != 0U) {
    say(b_, "%-4s NOT TESTED: the chip called %u packet(s) malformed (03). No hole found. Send the log.", t.name,
        malformed_);
  } else if (untried_ != 0U) {
    say(b_, "%-4s NOT TESTED: %u thing(s) could not be tried, see above. No hole found. Send the log.", t.name,
        untried_);
  } else if (reason_) {
    say(b_, "%-4s NOT TESTED: %s", t.name, text_);
  } else {
    say(b_, "%-4s NOT TESTED: a step it needs did not work, twice (last status 0x%02x)", t.name, status_);
  }
  return v;
}

bool SpareTest::run() noexcept {
  static constexpr Stop kNo = Stop::kNo, kMaybe = Stop::kMaybeFirmware, kYes = Stop::kYes;
  static constexpr Test kTests[] = {
      {"P1", kMaybe, &SpareTest::p1},  {"P2", kMaybe, &SpareTest::p2},   {"P3", kMaybe, &SpareTest::p3},
      {"P4", kMaybe, &SpareTest::p4},  {"P5", kYes, &SpareTest::p5},     {"P6", kMaybe, &SpareTest::p6},
      {"P6b", kMaybe, &SpareTest::p6b}, {"P7", kYes, &SpareTest::p7},    {"P26", kMaybe, &SpareTest::p26},
      {"P27", kYes, &SpareTest::p27},  {"P28", kYes, &SpareTest::p28},   {"P28b", kNo, &SpareTest::p28b},
      {"P28c", kNo, &SpareTest::p28c}, {"P29", kYes, &SpareTest::p29},   {"P8", kYes, &SpareTest::p8},
      {"P8b", kYes, &SpareTest::p8b},  {"P8c", kNo, &SpareTest::p8c},    {"P25", kYes, &SpareTest::p25},
      {"P11", kNo, &SpareTest::p11},   {"P13", kYes, &SpareTest::p13},   {"P15", kNo, &SpareTest::p15},
      {"P20", kNo, &SpareTest::p20},   {"P22", kNo, &SpareTest::p22},    {"P23", kMaybe, &SpareTest::p23},
      {"P24", kMaybe, &SpareTest::p24}, {"P14", kYes, &SpareTest::p14},
      {"P18", kNo, &SpareTest::p18},  // these two last: a FAIL there overwrites or freezes slots
  };
  std::uint32_t first = 0, last = 0;
  if (!b_.random(msg_, sizeof(msg_)) || !read_count(se_, first)) {
    (void)se_.sleep();
    b_.print("ERR no random numbers or no answer from the chip. Nothing was tested.");
    return false;
  }
  b_.print("In [ ] how the chip refused: 0f = not allowed, 01 = wrong key, 03 = can't parse. 03 only counts as a");
  b_.print("refusal where the KeyID or the length does not exist.");
  unsigned stops = 0, maybes = 0, others = 0, open = 0;
  for (const Test& t : kTests) {
    const Verdict v = judged(t);
    if (v == Verdict::kFail) ++(t.stop == Stop::kYes ? stops : t.stop == Stop::kMaybeFirmware ? maybes : others);
    if (v == Verdict::kUnclear || v == Verdict::kNotRun) ++open;
    if (v == Verdict::kValue && t.run == &SpareTest::p28b) {
      static constexpr char kLimit[] =
          "     Known limit: who recorded an unlock on the bus can refill later. No config bit stops it.";
      b_.print(rebuilt_ ? kLimit : "     So on this chip a recorded unlock is no use later.");
    }
  }

  static constexpr const char* kByHand[] = {
      "P17  HAND  before a real chip is locked: `atecc plan` on every untouched chip, compare with the factory dump",
      "CUT  HAND  before a real chip is locked: `atecc cuttest`, and pull the supply about 30 times while it counts",
      "P9   HAND  optional: setup data has done it (clear writes to closed slots, compared by the chip's own CRC)",
      "P12  HAND  optional: cut the 3.3 V during HMACs. The count must never fall; note jumps above 1",
      "P19  HAND  optional: a preloaded Counter 0 (config bytes 52-59) needs another config, the plan has none",
      "VCC  HAND  optional: P1 with the supply falling to its minimum. Every answered HMAC must have counted",
  };
  for (const char* line : kByHand) b_.print(line);

  // Back to the state a finished chip has, also after a FAIL.
  SeStatus st = SeStatus::kNoAnswer, setup = SeStatus::kNoAnswer;
  bool restored = false;
  for (unsigned round = 0; round < 3U && !restored; ++round) {
    std::uint32_t tries = 0;
    st = restore_factory(limit_, sn_);
    setup = limit_.check_setup();
    restored = st == SeStatus::kOk && setup == SeStatus::kOk && limit_.tries_left(tries) && tries == hal::kSeTryWindow;
  }
  if (read_count(se_, last)) {
    say(b_, "used up %lu counts, count is now %lu", static_cast<unsigned long>(last - first),
        static_cast<unsigned long>(last));
  }
  (void)se_.sleep();
  if (restored) {
    b_.print("chip left with the factory key and 10 tries");
  } else if (setup == SeStatus::kNotConfigured) {
    b_.print("ERR a slot is frozen for good: this chip can't be repaired. Send the log.");
  } else {
    say(b_, "ERR the chip is NOT back to the factory key and 10 tries (%s): run this again",
        st != SeStatus::kOk ? se_text(st) : "the tries are not as set");
  }
  if (bind_overwritten_) {
    b_.print("Slot 2 holds a value that went over the bus: never use this chip for a vault.");
  }
  if (others != 0U) {
    say(b_, "%u test(s) failed that are no hard stop: find out why before a real chip is locked", others);
  }
  // The strongest one last.
  if (stops != 0U || !restored) {
    b_.print("HARD STOP: lock no real chip with this plan. Keep this chip and send the log.");
  } else if (maybes != 0U) {
    b_.print(
        "HARD STOP: lock no real chip yet. Keep this chip and send the log: maybe only the firmware has to change.");
  } else if (open != 0U) {
    say(b_,
        "NOT DONE: %u test(s) got no clear answer. That says nothing against the chip. "
        "Run it again, then send the log.",
        open);
  } else if (others == 0U) {
    b_.print("OK every test passed. By hand, before a real chip is locked: P17 and CUT.");
  }
  return restored && stops + maybes + others + open == 0U;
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
  say(b, "CRC of %s: 0x%04x", kSettings, settings_crc(cfg));
  // Always, not only when slot 4 has another key: an earlier test that lost
  // power may have left slot 5 damaged.
  st = restore_factory(limit, sn);
  if (st == SeStatus::kRefused) {
    b.print("ERR this chip does not have the factory key. A vault owns it, or CheckMac is not as planned. Not tested.");
    return false;
  }
  if (st != SeStatus::kOk) {
    // Not the end: P26 can still say what is wrong.
    say(b, "ERR writes under the factory key: %s (status 0x%02x)", se_text(st), b.se.last_status());
  }
  b.print("Spare-chip test. It uses up about 450 counts and may ruin a chip that behaves badly. 1 to 2 minutes.");
  SpareTest test(b, sn);
  return test.run();
}
#endif  // KND_ATECC_LOCK

}  // namespace knd::bringup
