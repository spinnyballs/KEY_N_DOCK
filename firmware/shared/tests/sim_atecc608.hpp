#pragma once
// Byte-level simulator of the ATECC608B secure element, for host tests of the
// PIN try limit (docs/security/atecc_try_limit.md, plan Task A).
//
// Why it is written this way: the driver (shared/src/atecc608.cpp) and this
// model are written by different people from the same chip fact sheet and the
// CryptoAuthLib source. Every op-code, address rule and hash layout is written
// out again here on purpose, so that a misreading in the driver cannot hide
// behind a shared constant. This file must not include the driver headers.
// "Pn" names a test of the fact sheet's spare-chip list (bring-up E4).
//
// Rules of the model:
// - Anything the real chip refuses is refused here, with the same status byte.
// - Where the chip's behaviour is unknown and AteccSimOptions has a switch for
//   it (P-numbers are the spare-chip tests in the fact sheet), the switch decides.
// - Where neither the sources nor the options say, the model takes the
//   behaviour that is worse for the host. Every such place is marked "GUESS".
// - Host mistakes that the chip would accept silently (odd config values, extra
//   bytes) are accepted, but described in `notes` so that tests can look.
//
// Time: the chip only moves on advance_us(). SimAteccBus advances it by the
// I2C transfer time (100 kHz, the slowest standard rate: worse for the
// watchdog budget) and by every delay_us() of the driver.

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "knd/drivers/bus.hpp"
#include "knd/vault/crypto.hpp"

#if defined(__GNUC__) || defined(__clang__)
#define KND_SIM_PRINTF_LIKE(fmt_index, args_index) __attribute__((format(printf, fmt_index, args_index)))
#else
#define KND_SIM_PRINTF_LIKE(fmt_index, args_index)
#endif

namespace sim {

struct AteccSimOptions {               // unknowns of the real chip, one switch each
  std::uint32_t hmac_start_cost = 1;   // counts per SHA HMAC start on a limited slot
  std::uint32_t hmac_final_cost = 0;   // P1: a second count at finalize (checked against the limit too)
  // P6: KDF, MAC, GenDig, CheckMac, AES on a limited slot count and are refused at the limit
  bool other_commands_count = true;
  bool bad_match_refuses = true;       // P4: blank / unequal copies / above the range: refuse (true) or no limit (false)
  bool counter_stops_at_match = true;  // P3
  std::uint32_t power_cut_extra_counts = 0;  // P12
  std::uint32_t watchdog_us = 700000;
  std::uint32_t exec_us_scale_percent = 100; // of the max execution times in the fact sheet
};

namespace atecc_detail {

// Status bytes (fact sheet Q8; CAL calib_command.h).
inline constexpr std::uint8_t kOk = 0x00U;
inline constexpr std::uint8_t kMiscompare = 0x01U;
inline constexpr std::uint8_t kParse = 0x03U;
inline constexpr std::uint8_t kExec = 0x0FU;
inline constexpr std::uint8_t kWake = 0x11U;
inline constexpr std::uint8_t kWatchdog = 0xEEU;
inline constexpr std::uint8_t kCommError = 0xFFU;

// Op-codes (CAL calib_command.h).
inline constexpr std::uint8_t kOpRead = 0x02U;
inline constexpr std::uint8_t kOpMac = 0x08U;
inline constexpr std::uint8_t kOpWrite = 0x12U;
inline constexpr std::uint8_t kOpGenDig = 0x15U;
inline constexpr std::uint8_t kOpNonce = 0x16U;
inline constexpr std::uint8_t kOpLock = 0x17U;
inline constexpr std::uint8_t kOpRandom = 0x1BU;
inline constexpr std::uint8_t kOpDeriveKey = 0x1CU;
inline constexpr std::uint8_t kOpUpdateExtra = 0x20U;
inline constexpr std::uint8_t kOpCounter = 0x24U;
inline constexpr std::uint8_t kOpCheckMac = 0x28U;
inline constexpr std::uint8_t kOpInfo = 0x30U;
inline constexpr std::uint8_t kOpGenKey = 0x40U;
inline constexpr std::uint8_t kOpSign = 0x41U;
inline constexpr std::uint8_t kOpEcdh = 0x43U;
inline constexpr std::uint8_t kOpVerify = 0x45U;
inline constexpr std::uint8_t kOpPrivWrite = 0x46U;
inline constexpr std::uint8_t kOpSha = 0x47U;
inline constexpr std::uint8_t kOpAes = 0x51U;
inline constexpr std::uint8_t kOpKdf = 0x56U;
inline constexpr std::uint8_t kOpSelfTest = 0x77U;
inline constexpr std::uint8_t kOpSecureBoot = 0x80U;

inline constexpr std::uint32_t kCounterMax = 2097151U;  // CAL COUNTER_MAX_VALUE
inline constexpr std::uint32_t kMatchMax = 2097120U;    // largest multiple of 32 below kCounterMax
inline constexpr std::uint32_t kWakeDelayUs = 1500U;    // tWHI, fact sheet Q8
inline constexpr std::uint32_t kSelfTestWakeUs = 20000U;
inline constexpr std::uint32_t kLongWatchdogUs = 10000000U;  // DS608 says ~10 s, CAL ~13 s: take the shorter

// CRC-16 of the I/O blocks and of the Lock summaries: polynomial 0x8005,
// initial value 0, data bits taken LSB first, result sent low byte first.
inline std::uint16_t crc16(const std::uint8_t* d, std::size_t n) noexcept {
  std::uint16_t crc = 0U;
  for (std::size_t i = 0; i < n; ++i) {
    for (unsigned bit = 0; bit < 8U; ++bit) {
      const unsigned data_bit = (d[i] >> bit) & 1U;
      const unsigned crc_bit = (crc >> 15) & 1U;
      crc = static_cast<std::uint16_t>(crc << 1);
      if (data_bit != crc_bit) crc = static_cast<std::uint16_t>(crc ^ 0x8005U);
    }
  }
  return crc;
}

// Slot sizes: 0-7 hold 36 bytes, 8 holds 416, 9-15 hold 72 (fact sheet Q6).
inline std::size_t slot_size(unsigned slot) noexcept { return slot < 8U ? 36U : (slot == 8U ? 416U : 72U); }

inline std::uint16_t le16(const std::uint8_t* p) noexcept {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
inline std::uint32_t le32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
inline void put_le16(std::uint8_t* p, std::uint32_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v);
  p[1] = static_cast<std::uint8_t>(v >> 8);
}
inline void put_le32(std::uint8_t* p, std::uint32_t v) noexcept {
  for (unsigned i = 0; i < 4U; ++i) p[i] = static_cast<std::uint8_t>(v >> (8U * i));
}

// Stored form of a monotonic counter in config bytes 52-59 / 60-67
// (CAL calib_write.c calib_write_config_counter): four big-endian u16.
inline void counter_encode(std::uint32_t v, std::uint8_t out[8]) noexcept {
  const std::uint32_t lin_a = 0xFFFFU >> (v % 32U);
  const std::uint32_t lin_b = 0xFFFFU >> (v >= 16U ? (v - 16U) % 32U : 0U);
  const std::uint32_t bin_a = v / 32U;
  const std::uint32_t bin_b = v >= 16U ? (v - 16U) / 32U : 0U;
  const std::uint32_t w[4] = {lin_a, lin_b, bin_a, bin_b};
  for (unsigned i = 0; i < 4U; ++i) {
    out[2U * i] = static_cast<std::uint8_t>(w[i] >> 8);
    out[2U * i + 1U] = static_cast<std::uint8_t>(w[i]);
  }
}
// v = 16 * (bin_a + bin_b) + zeros(lin_a) + zeros(lin_b) (fact sheet Q7, checked
// against the encoder for every value there). Bytes that are not a valid
// encoding still give a number; it is clamped to the counter range.
inline std::uint32_t counter_decode(const std::uint8_t in[8]) noexcept {
  std::uint32_t w[4];
  for (unsigned i = 0; i < 4U; ++i) w[i] = (static_cast<std::uint32_t>(in[2U * i]) << 8) | in[2U * i + 1U];
  auto zeros = [](std::uint32_t x) {
    std::uint32_t z = 0U;
    for (unsigned b = 0; b < 16U; ++b) z += ((x >> b) & 1U) == 0U ? 1U : 0U;
    return z;
  };
  const std::uint32_t v = 16U * (w[2] + w[3]) + zeros(w[0]) + zeros(w[1]);
  return v > kCounterMax ? kCounterMax : v;
}

// Maximum execution times in ms (CAL calib_execution.c, ATECC608 tables for
// the three legal clock dividers in ChipMode bits 3-7). Lock gets +30% because
// the fact sheet reports the 608B can be that much slower than the table.
inline std::uint32_t exec_ms(std::uint8_t opcode, std::uint8_t chip_mode) noexcept {
  const std::uint8_t div = static_cast<std::uint8_t>(chip_mode & 0xF8U);
  const bool m1 = div == 0x28U;
  const bool m2 = div == 0x68U;
  switch (opcode) {
    case kOpAes: return 27U;
    case kOpCheckMac: return 40U;
    case kOpCounter: return 25U;
    case kOpDeriveKey: return 50U;
    case kOpEcdh: return m2 ? 531U : (m1 ? 172U : 75U);
    case kOpGenDig: return (m1 || m2) ? 35U : 25U;
    case kOpGenKey: return m2 ? 653U : (m1 ? 215U : 115U);
    case kOpInfo: return 5U;
    case kOpKdf: return 165U;
    case kOpLock: return 46U;
    case kOpMac: return 55U;
    case kOpNonce: return 20U;
    case kOpPrivWrite: return 50U;
    case kOpRandom: return 23U;
    case kOpRead: return 5U;
    case kOpSecureBoot: return m2 ? 480U : (m1 ? 160U : 80U);
    case kOpSelfTest: return m2 ? 2324U : (m1 ? 625U : 250U);
    case kOpSha: return m2 ? 75U : (m1 ? 42U : 36U);
    case kOpSign: return m2 ? 665U : (m1 ? 220U : 115U);
    case kOpUpdateExtra: return 10U;
    case kOpVerify: return m2 ? 1085U : (m1 ? 295U : 105U);
    case kOpWrite: return 45U;
    default: return 5U;  // unknown op-code: refused after parsing
  }
}

// TLS 1.2 P_SHA256(secret, seed): the KDF PRF mode (fact sheet Q9: Microchip's
// test vector equals this construction).
inline void p_sha256(const std::uint8_t* key, std::size_t key_len, const std::uint8_t* seed, std::size_t seed_len,
                     std::uint8_t* out, std::size_t out_len) {
  std::uint8_t a[32];
  knd::crypto::hmac_sha256(key, key_len, seed, seed_len, a);  // A(1)
  std::size_t done = 0;
  while (done < out_len) {
    knd::crypto::HmacSha256 h;
    h.init(key, key_len);
    h.update(a, sizeof(a));
    h.update(seed, seed_len);
    std::uint8_t block[32];
    h.final(block);
    const std::size_t take = (out_len - done) < 32U ? (out_len - done) : 32U;
    std::memcpy(out + done, block, take);
    done += take;
    std::uint8_t next[32];
    knd::crypto::hmac_sha256(key, key_len, a, sizeof(a), next);  // A(i+1)
    std::memcpy(a, next, sizeof(a));
    knd::crypto::wipe(block, sizeof(block));
    knd::crypto::wipe(next, sizeof(next));
  }
  knd::crypto::wipe(a, sizeof(a));
}

}  // namespace atecc_detail

class SimAtecc608 {
 public:
  explicit SimAtecc608(std::uint32_t seed = 1, AteccSimOptions o = {}) : nvm{}, opt(o), seed_(seed) { factory(); }

  struct Nvm { std::uint8_t config[128]; std::uint8_t data[16][416]; std::uint8_t otp[64]; std::uint32_t counter[2]; };
  Nvm nvm;
  AteccSimOptions opt;

  // ------------------------------------------------------------------ I2C side
  // SDA low >= 60 us: wake. From sleep or idle the chip wakes and offers
  // 04 11 33 43 after tWHI. On an awake chip it does nothing: in particular the
  // watchdog is not restarted, so only idle/sleep + wake gives a fresh period.
  void bus_low_pulse() {
    if (power_ == Power::kAwake) return;
    const bool from_sleep = power_ == Power::kSleep;
    power_ = Power::kAwake;
    wake_at_ = now_;
    // Power-on self test (ChipOptions bit 0) makes the wake slower.
    const bool post = config_locked() && (chip_options() & 0x0001U) != 0U;
    ready_at_ = now_ + (post && from_sleep ? atecc_detail::kSelfTestWakeUs : atecc_detail::kWakeDelayUs);
    busy_until_ = 0;
    partial_ = false;
    respond_status(atecc_detail::kWake);
  }

  // One I2C write transaction to the chip's address (word address first).
  // false = NACK: asleep, idle, still waking, busy, or an unknown word address.
  bool write(const std::uint8_t* d, std::size_t n) {
    if (!accepting()) return false;
    if (n == 0U) return true;  // address-only probe
    switch (d[0]) {
      case 0x00U:  // reset: drops a short packet; the next read starts again at byte 0
        partial_ = false;
        out_pos_ = 0;
        return true;
      case 0x01U:  // sleep: SRAM is lost
        if (partial_) note("sleep after a short command packet");
        go_to_sleep();
        return true;
      case 0x02U:  // idle: TempKey, SHA context and buffers are kept, watchdog stops
        if (partial_) note("idle after a short command packet");
        partial_ = false;
        if (defects.idle_clears_auth) auth_valid_ = false;
        power_ = Power::kIdle;
        return true;
      case 0x03U:
        return command(d + 1, n - 1U);
      default:
        note("unknown word address 0x%02X", d[0]);
        return false;
    }
  }

  // One I2C read transaction. Bytes come from the output buffer in order; a
  // reset (word address 0x00) starts again at byte 0. Past the end the bus
  // reads 0xFF.
  bool read(std::uint8_t* out, std::size_t n) {
    if (!accepting() || partial_) return false;
    for (std::size_t i = 0; i < n; ++i) out[i] = out_pos_ + i < out_len_ ? out_[out_pos_ + i] : 0xFFU;
    if (out_pos_ < out_len_ && out_pos_ + n > out_len_) note("read past the end of a %u byte response",
                                                              static_cast<unsigned>(out_len_));
    out_pos_ += n;
    if (out_limited_hmac_ && out_pos_ >= out_len_) {
      ++hmacs_answered;
      out_limited_hmac_ = false;
    }
    return true;
  }

  // Time: command execution and the watchdog. The watchdog only runs while
  // the chip is awake; when it expires the chip sleeps and loses its SRAM.
  void advance_us(std::uint32_t us) {
    now_ += us;
    if (power_ == Power::kAwake && now_ - wake_at_ >= watchdog_us()) {
      note("watchdog expired %llu us after wake", static_cast<unsigned long long>(now_ - wake_at_));
      go_to_sleep();
    }
  }

  // Loses all SRAM state, keeps nvm; the next command must wake first.
  void power_cycle() {
    go_to_sleep();
    busy_until_ = 0;
  }

  bool awake() const { return power_ == Power::kAwake; }

  // Counters for tests
  // Finalize results that left the chip for a limited slot. MAC and KDF answers
  // computed with a limited key count too: they are the same kind of oracle.
  std::uint32_t hmacs_answered = 0;
  std::uint32_t commands_run = 0;     // command packets that passed framing and CRC and were executed or refused
  std::uint8_t last_error = 0;        // last error status it returned
  // Rules broken by the host (bad CRC, write to locked zone, illegal config value ...), human readable, for debugging
  std::vector<std::string> notes;

  // ------------------------------------------------------------------ extras for the bus and the self-tests
  // While force_random is set, every RNG output (Random, Nonce RandOut, KDF
  // output nonce) is forced_random: reproduces vectors made with a known RandOut.
  bool force_random = false;
  std::uint8_t forced_random[32] = {};

  // Unknowns that AteccSimOptions has no switch for. The defaults are the
  // readings that are worse for the host; each is a GUESS for a spare-chip test.
  // Nonce with param2 0x8000 (TempKey instead of the RNG) leaves the TempKey
  // flags as they were: the 508A data sheet and CAL's host code both say so. Then
  // GenDig(slot), Nonce 0x8000 gives the host a known TempKey that still counts
  // as "GenDig over slot". ReqAuth on the write keys is there because of this.
  bool nonce_calc_keeps_flags = true;
  // A SHA result put into TempKey counts as made by the RNG (SourceFlag = Rand),
  // so it passes ReqRandom. Then a recorded Nonce can be rebuilt with SHA.
  bool sha_tempkey_random = true;
  // The same for an ECDH result (P28b).
  bool ecdh_tempkey_random = true;
  // The 508A data sheet says NoMac stops SHA HMAC too, the 608 sources don't.
  bool no_mac_stops_hmac = false;
  // CAL's atcah_mac and atcah_write_auth_mac refuse a TempKey with a NoMac key in
  // it, atcah_check_mac doesn't look (P28c).
  bool checkmac_refuses_no_mac_tempkey = false;
  // P10: the fact sheet says "assume not": before the data lock LimitedUse
  // neither counts nor refuses, and Counter(increment) has no match limit.
  bool limit_before_data_lock = false;
  // Which 4-byte words of a 32-byte block are new after a torn write (bit i =
  // word i). The default leaves words 0, 2, 4, 6 new: the two copies of a match
  // value then differ, which is worse for the host than a clean half.
  std::uint8_t torn_word_mask = 0x55U;
  // Bytes of an exported SHA context before the buffered message bytes. This
  // model puts out LE64 length + 8 state words (40). Microchip's hardware test
  // (atca_tests_sha.c, sha_context) shows LE32 length + 8 state words: 36.
  // Set 36 to get that layout.
  std::size_t sha_context_header = 40U;
  // Last byte of the Info revision: 03 = 608B, 02 = 608A, 05 = 608C (fact sheet row 27).
  std::uint8_t info_revision = 0x03U;

  // Ways a real chip could break the design, one switch each. All off: then
  // nothing in the model changes. For the tests of the spare-chip measurements
  // (bring-up E4), which have to notice every one of them.
  struct Defects {
    bool limit_ignored = false;            // P2: limited uses count but are never refused
    bool works_above_match = false;        // P23: refused at Counter 0 == match only, not above it
    bool refusal_is_final = false;         // P13: once refused at the match, a higher match does not help
    bool spare_match_bytes_matter = false; // bytes 8-31 of the match block must be zero: harmless, they are
    bool odd_match_refuses = false;        // P4: a match value that is no multiple of 32 is refused: harmless
    bool match_low_bits_count = false;     // P4: the low five bits of a match value are not ignored
    std::uint32_t hmac_update_cost = 0U;   // P24: counts per SHA update of a limited HMAC
    bool second_finalize_answers = false;  // P5: finalize keeps the HMAC context
    bool hmac_context_open = false;        // P5: read / write context also work on an HMAC (its inner hash)
    bool update_extra_lowers_counter = false;  // P7: UpdateExtra mode 2 takes one off Counter 0
    bool write_mac_ignored = false;        // P8
    bool clear_writes_taken = false;       // P8, P14: clear 32-byte writes to every slot
    std::uint16_t clear_write_slots = 0xFFFFU;  // ... or only to these (bit n = slot n)
    bool zone_82_is_clear = false;         // P8: zone byte 82 with a MAC is taken as a clear write, whatever the MAC
    bool refused_gendig_marks = false;     // P8, P28: a refused GenDig leaves TempKey there, marked "GenDig over slot"
    bool req_random_ignored = false;       // P8b: a pass-through nonce passes ReqRandom
    bool nonce_calc_is_random = false;     // P8b: Nonce with param2 0x8000 sets SourceFlag = Rand
    bool new_tempkey_keeps_gendig = false; // P8b: pass-through nonce, SHA, KDF leave the GenDig flags
    bool any_write_key = false;            // P25: a GenDig over any slot authorises any encrypted write
    bool req_auth_ignored = false;         // KeyConfig.ReqAuth has no effect
    bool any_auth_key = false;             // a CheckMac with any slot opens every ReqAuth key
    bool auth_survives_use = false;        // one CheckMac opens the key for more than one command
    bool auth_survives_sleep = false;
    bool auth_without_nonce = false;       // a CheckMac over a challenge from the host opens keys too
    bool checkmac_always_matches = false;
    bool no_mac_ignored = false;           // MAC and SHA HMAC work with NoMac keys
    bool auth_by_tempkey = false;          // P28: a CheckMac with TempKey in place of the key opens keys too
    bool tempkey_proof_wants_random = false;  // ... and then ReqRandom of the slot in KeyID counts as well
    bool auth_by_tempkey_twice = false;    // P28: ... only when TempKey is the challenge too (modes 03, 07)
    bool auth_by_gendig_tempkey = false;   // P28: ... only when TempKey is a GenDig over the slot in KeyID
    bool verify_authorises = false;        // P28: Verify in Stored mode opens keys, whatever the slot holds
    bool high_key_id_skips_no_mac = false; // P27: MAC with KeyID 0x0014 uses slot 4 but does not see its NoMac
    bool random_restarts = false;          // P29: the first random number after a sleep is always the same one
    bool random_restarts_mode_01 = false;  // P29: ... but only in Nonce mode 01, which leaves the seed alone
    bool kdf_from_slot_marks = false;      // P8b: a KDF with a slot as its key counts as "GenDig over that slot"
    bool nonce_clears_auth = false;        // P26: no hole, but then no owner can write
    bool idle_clears_auth = false;         // P26
    bool checkmac_keeps_tempkey = false;   // a second CheckMac over the same nonce works
    bool update_extra_says_ok = false;     // P7: UpdateExtra mode 2 answers 0 but changes nothing: harmless
    bool gendig_zones_mark = false;        // P8b: GenDig over any zone counts as "GenDig over slot KeyID"
    bool high_key_id_bits_ignored = false; // P6b: KeyID 0x0012 is slot 2 for SHA HMAC and KDF: harmless if it counts
    bool high_key_id_is_free = false;      // P6b: ... and such a use of a limited key does not count
    bool secret_slots_readable = false;    // P14
    bool counter_bytes_writable = false;   // P14: config bytes 52-67 can be written after the lock
    bool never_slots_take_sealed = false;  // P14: an encrypted write under slot WriteKey works with WriteConfig 8
    bool kdf_into_any_slot = false;        // P14: KDF results may go into slots with PubInfo 0
    bool kdf_output_allowed = false;       // P6: ChipOptions does not hold KDF results back
    bool every_slot_lockable = false;      // P18: KeyConfig.Lockable is ignored
    bool wrong_hmac = false;               // P15: the answer is not the standard HMAC
    // Refusals in another way than this model's. No hole, but they show what a
    // test can't find out.
    bool c2_without_mac_parse = false;     // P8: 03 for an encrypted write that is too short
    bool derive_key_parse = false;         // P14: 03 for DeriveKey
    bool tempkey_proof_other_hash = false; // P28: CheckMac with TempKey as the key hashes something else than CAL
    bool verify_looks_at_signature = false;  // P28: Verify with a slot that has no public key says 01, not 0F
    bool no_mac_tempkey_no_hmac = false;   // P8b: a TempKey with a NoMac key in it can't be an HMAC key
    bool gendig_tempkey_no_hmac = false;   // P8b: ... no TempKey made by GenDig can
    int torn_write_hits_slot = -1;         // CUT: a data slot write that is cut also damages this slot
  };
  Defects defects;

  // Runs a command whose EEPROM write is cut half way (SimAteccBus Cut::kTorn):
  // a block write leaves the first half of the bytes new and the rest old; a
  // counter goes up by the command's cost plus power_cut_extra_counts (it never
  // goes down). Nothing after the torn write takes effect. The caller then cuts
  // power.
  bool write_torn(const std::uint8_t* d, std::size_t n) {
    torn_ = true;
    const bool ok = write(d, n);
    torn_ = false;
    return ok;
  }

  // 7-bit I2C address. The config byte only counts once the config is locked.
  std::uint8_t i2c_address() const {
    if (!config_locked()) return 0x60U;
    if ((nvm.config[19] & 0x01U) != 0U && nvm.config[85] != 0U) return static_cast<std::uint8_t>(nvm.config[85] >> 1);
    return static_cast<std::uint8_t>(nvm.config[16] >> 1);
  }
  bool busy() const { return now_ < busy_until_; }
  std::size_t response_length() const { return out_len_; }
  std::size_t response_position() const { return out_pos_; }
  std::uint64_t now_us() const { return now_; }
  bool config_locked() const { return nvm.config[87] != 0x55U; }
  bool data_locked() const { return nvm.config[86] != 0x55U; }
  bool tempkey_valid() const { return tk_.valid; }
  bool sha_context_active() const { return ctx_ != Ctx::kNone; }
  bool authorised(unsigned slot) const { return auth_valid_ && auth_key_ == slot; }
  void serial_number(std::uint8_t sn[9]) const {
    std::memcpy(sn, nvm.config, 4U);
    std::memcpy(sn + 4, nvm.config + 8, 5U);
  }

 private:
  enum class Power { kSleep, kIdle, kAwake };
  enum class Ctx { kNone, kSha, kHmac };
  struct TempKey {
    std::uint8_t value[64];
    bool valid;
    bool source_fixed;   // SourceFlag: false = made with the RNG, true = fixed input only
    bool gen_dig_data;   // made by GenDig over a data slot
    std::uint8_t key_id; // that slot
    bool no_mac;
    bool is_64;
  };

  std::uint32_t seed_;
  std::uint32_t rng_count_ = 0;
  Power power_ = Power::kSleep;
  std::uint64_t now_ = 0;
  std::uint64_t wake_at_ = 0;
  std::uint64_t ready_at_ = 0;
  std::uint64_t busy_until_ = 0;
  bool partial_ = false;
  bool torn_ = false;  // the current command runs under Cut::kTorn
  bool tore_ = false;  // an EEPROM write of the current command was torn

  std::uint8_t out_[160] = {};
  std::size_t out_len_ = 0;
  std::size_t out_pos_ = 0;
  bool out_limited_hmac_ = false;  // the output holds an HMAC made with a LimitedUse key, not yet read out
  std::uint8_t resp_[160] = {};
  std::size_t resp_len_ = 0;
  bool resp_limited_hmac_ = false;

  TempKey tk_ = {};
  std::uint8_t msg_digest_[64] = {};
  bool msg_digest_valid_ = false;
  std::uint8_t alt_key_[32] = {};
  bool alt_key_valid_ = false;
  bool random_used_ = false;    // a random number was made since the last sleep
  bool auth_valid_ = false;     // AuthValid: a CheckMac with slot auth_key_ matched
  std::uint8_t auth_key_ = 0U;  // AuthKeyID
  Ctx ctx_ = Ctx::kNone;
  knd::crypto::Sha256 sha_ = {};
  knd::crypto::HmacSha256 hmac_ = {};
  unsigned hmac_slot_ = 0;
  bool hmac_limited_ = false;
  bool refused_for_good_ = false;  // Defects::refusal_is_final

  // ------------------------------------------------------------------ small helpers
  KND_SIM_PRINTF_LIKE(2, 3) void note(const char* fmt, ...) {
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    notes.emplace_back(buf);
  }

  // Deterministic stand-in for the chip's RNG, seeded per chip.
  void rng(std::uint8_t out[32]) {
    if (force_random) {
      std::memcpy(out, forced_random, 32U);
      return;
    }
    std::uint8_t in[16] = {'s', 'i', 'm', '-', 'a', 't', 'e', 'c', 'c', 0, 0, 0, 0, 0, 0, 0};
    atecc_detail::put_le32(in + 8, seed_);
    atecc_detail::put_le32(in + 12, rng_count_++);
    knd::crypto::sha256(in, sizeof(in), out);
  }

  void factory() {
    // Blank ATECC608A dump (fact sheet Q11); bytes 2, 3, 8-11 (serial), 13 and
    // 14 (factory bits) differ per chip. RevNum carries the 608B revision.
    static constexpr std::uint8_t kFactory[128] = {
        0x01, 0x23, 0x00, 0x00, 0x00, 0x00, 0x60, 0x03, 0x00, 0x00, 0x00, 0x00, 0xEE, 0x01, 0x45, 0x00,
        0xC0, 0x00, 0x00, 0x00, 0x83, 0x20, 0x87, 0x20, 0x8F, 0x20, 0xC4, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F,
        0x9F, 0x8F, 0xAF, 0x8F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xAF, 0x8F, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x55, 0x55, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x33, 0x00, 0x33, 0x00, 0x33, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00,
        0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x1C, 0x00};
    std::memcpy(nvm.config, kFactory, sizeof(kFactory));
    std::uint8_t r[32];
    rng(r);
    nvm.config[2] = r[0];
    nvm.config[3] = r[1];
    std::memcpy(nvm.config + 8, r + 2, 4U);
    if ((seed_ & 1U) != 0U) {
      nvm.config[13] = 0xC1U;
      nvm.config[14] = 0x5DU;
    }
    // GUESS: the factory content of the data zone and OTP is not documented.
    // Random bytes make every byte the host did not write show up in the lock CRC.
    for (unsigned s = 0; s < 16U; ++s) {
      for (std::size_t i = 0; i < sizeof(nvm.data[s]); i += 32U) {
        rng(r);
        std::memcpy(nvm.data[s] + i, r, 32U);
      }
    }
    rng(r);
    std::memcpy(nvm.otp, r, 32U);
    rng(r);
    std::memcpy(nvm.otp + 32, r, 32U);
    nvm.counter[0] = 0U;
    nvm.counter[1] = 0U;
    knd::crypto::wipe(r, sizeof(r));
  }

  std::uint32_t watchdog_us() const {
    // ChipMode bit 2 selects the long watchdog.
    return (nvm.config[19] & 0x04U) != 0U ? atecc_detail::kLongWatchdogUs : opt.watchdog_us;
  }
  std::uint64_t exec_us(std::uint8_t opcode) const {
    return static_cast<std::uint64_t>(atecc_detail::exec_ms(opcode, nvm.config[19])) * 1000U *
           opt.exec_us_scale_percent / 100U;
  }
  bool accepting() const { return power_ == Power::kAwake && now_ >= ready_at_ && now_ >= busy_until_; }

  void go_to_sleep() {
    power_ = Power::kSleep;
    partial_ = false;
    knd::crypto::wipe(&tk_, sizeof(tk_));
    knd::crypto::wipe(msg_digest_, sizeof(msg_digest_));
    msg_digest_valid_ = false;
    knd::crypto::wipe(alt_key_, sizeof(alt_key_));
    alt_key_valid_ = false;
    if (!defects.auth_survives_sleep) auth_valid_ = false;
    random_used_ = false;
    clear_context();
    knd::crypto::wipe(out_, sizeof(out_));
    out_len_ = 0;
    out_pos_ = 0;
    out_limited_hmac_ = false;
  }
  void clear_context() {
    ctx_ = Ctx::kNone;
    knd::crypto::wipe(&sha_, sizeof(sha_));
    knd::crypto::wipe(&hmac_, sizeof(hmac_));
    hmac_limited_ = false;
  }
  void tk_invalidate() { knd::crypto::wipe(&tk_, sizeof(tk_)); }
  void tk_set(const std::uint8_t* v, std::size_t n, bool fixed) {
    const TempKey old = tk_;
    tk_invalidate();
    if (defects.new_tempkey_keeps_gendig) {
      tk_.gen_dig_data = old.gen_dig_data;
      tk_.key_id = old.key_id;
    }
    std::memcpy(tk_.value, v, n);
    tk_.valid = true;
    tk_.source_fixed = fixed;
    tk_.is_64 = n == 64U;
  }

  void respond_status(std::uint8_t st) {
    out_[0] = 4U;
    out_[1] = st;
    atecc_detail::put_le16(out_ + 2, atecc_detail::crc16(out_, 2U));
    out_len_ = 4U;
    out_pos_ = 0;
    out_limited_hmac_ = false;
    if (st != atecc_detail::kOk && st != atecc_detail::kWake) last_error = st;
  }
  void respond_data(const std::uint8_t* d, std::size_t n) {
    out_[0] = static_cast<std::uint8_t>(n + 3U);
    std::memcpy(out_ + 1, d, n);
    atecc_detail::put_le16(out_ + 1 + n, atecc_detail::crc16(out_, n + 1U));
    out_len_ = n + 3U;
    out_pos_ = 0;
  }
  void set_resp(const std::uint8_t* d, std::size_t n) {
    std::memcpy(resp_, d, n);
    resp_len_ = n;
  }

  std::uint16_t slot_config(unsigned s) const { return atecc_detail::le16(nvm.config + 20U + 2U * s); }
  std::uint16_t key_config(unsigned s) const { return atecc_detail::le16(nvm.config + 96U + 2U * s); }
  std::uint16_t chip_options() const { return atecc_detail::le16(nvm.config + 90); }
  bool is_private(unsigned s) const { return (key_config(s) & 0x0001U) != 0U; }
  bool is_limited(unsigned s) const { return (slot_config(s) & 0x0020U) != 0U; }
  bool slot_locked(unsigned s) const { return ((atecc_detail::le16(nvm.config + 88) >> s) & 1U) == 0U; }

  // Config bytes 52-67 and nvm.counter describe the same two counters. Before
  // the config lock the bytes are the truth (the host may preload them); after
  // it the counters are, and the bytes are rendered from them.
  void sync_counters() {
    for (unsigned i = 0; i < 2U; ++i) {
      std::uint8_t* b = nvm.config + 52U + 8U * i;
      if (config_locked()) {
        atecc_detail::counter_encode(nvm.counter[i], b);
      } else {
        nvm.counter[i] = atecc_detail::counter_decode(b);
      }
    }
  }

  // Writes one block of a data slot.
  void slot_write(unsigned slot, std::size_t off, const std::uint8_t* src, std::size_t n) {
    eeprom_write(nvm.data[slot] + off, src, n);
    const int other = defects.torn_write_hits_slot;
    if (!tore_ || other < 0 || other == static_cast<int>(slot)) return;
    for (std::size_t i = 0; i < 32U; ++i) {
      std::uint8_t& b = nvm.data[other][i];
      if (((torn_word_mask >> (i / 4U)) & 1U) != 0U) b = static_cast<std::uint8_t>(~b);
    }
  }
  // All EEPROM writes go through here, so a torn power cut hits them the same way.
  void eeprom_write(std::uint8_t* dst, const std::uint8_t* src, std::size_t n) {
    if (tore_) return;  // power is already gone
    if (!torn_) {
      std::memcpy(dst, src, n);
      return;
    }
    tore_ = true;
    if (n < 4U) {
      // GUESS: a 1- or 2-byte update (lock bytes, UserExtra) is all or nothing;
      // taken as done, so a host that saw no answer finds the zone locked.
      std::memcpy(dst, src, n);
      return;
    }
    if (n == 4U) {
      std::memcpy(dst, src, 2U);
      return;
    }
    for (std::size_t w = 0; 4U * w < n; ++w) {
      if (((torn_word_mask >> (w % 8U)) & 1U) == 0U) continue;
      const std::size_t take = (n - 4U * w) < 4U ? (n - 4U * w) : 4U;
      std::memcpy(dst + 4U * w, src + 4U * w, take);
    }
  }
  void counter_add(unsigned id, std::uint32_t n) {
    if (tore_ || n == 0U) return;
    if (torn_) {
      // P12: "in some power loss conditions, the counter may increment by a
      // value of more than one" - never by less than the command's own count.
      n += opt.power_cut_extra_counts;
      tore_ = true;
    }
    const std::uint64_t v = static_cast<std::uint64_t>(nvm.counter[id]) + n;
    nvm.counter[id] = v > atecc_detail::kCounterMax ? atecc_detail::kCounterMax : static_cast<std::uint32_t>(v);
    atecc_detail::counter_encode(nvm.counter[id], nvm.config + 52U + 8U * id);
  }

  // Limit of Counter 0 for LimitedUse keys (fact sheet Q2). Returns false when
  // the match value is unusable and opt.bad_match_refuses says to refuse.
  bool counter0_limit(std::uint32_t& limit) const {
    const std::uint8_t cm = nvm.config[18];
    if ((cm & 0x01U) == 0U) {
      limit = atecc_detail::kCounterMax;
      return true;
    }
    const std::uint8_t* m = nvm.data[cm >> 4];
    const std::uint32_t a = atecc_detail::le32(m);
    const std::uint32_t b = atecc_detail::le32(m + 4);
    if (defects.spare_match_bytes_matter) {
      for (std::size_t i = 8U; i < 32U; ++i) {
        if (m[i] != 0U) return false;
      }
    }
    // The low five bits are ignored (508A data sheet). GUESS: equal copies above
    // the counter range (a blank slot) are treated as damaged.
    if (defects.odd_match_refuses && a % 32U != 0U) return false;
    if (a == b && a <= atecc_detail::kCounterMax) {
      limit = defects.match_low_bits_count ? a : a & ~31U;
      return true;
    }
    if (opt.bad_match_refuses) return false;
    limit = atecc_detail::kCounterMax;
    return true;
  }

  // One use of a LimitedUse key: Counter 0 goes up by `cost` before the
  // operation runs; at the limit the command is refused and nothing changes.
  std::uint8_t charge(unsigned slot, std::uint32_t cost) {
    if (!is_limited(slot)) return atecc_detail::kOk;
    if (!data_locked() && !limit_before_data_lock) return atecc_detail::kOk;
    std::uint32_t limit = 0;
    if (!counter0_limit(limit)) {
      note("limited key in slot %u refused: match value is blank or its copies differ", slot);
      return atecc_detail::kExec;
    }
    const std::uint32_t c = nvm.counter[0];
    if (defects.limit_ignored || (defects.works_above_match && c > limit)) {
      counter_add(0, cost);
      return atecc_detail::kOk;
    }
    if (c >= limit || cost > limit - c) {
      refused_for_good_ = defects.refusal_is_final;
      return atecc_detail::kExec;
    }
    if (refused_for_good_) return atecc_detail::kExec;
    counter_add(0, cost);
    return atecc_detail::kOk;
  }
  // KDF, MAC, GenDig, CheckMac, AES on a key (P6).
  std::uint8_t charge_other(unsigned slot) {
    if (!opt.other_commands_count) return atecc_detail::kOk;
    return charge(slot, 1U);
  }

  // ------------------------------------------------------------------ command framing
  bool command(const std::uint8_t* p, std::size_t n) {
    using namespace atecc_detail;
    if (n == 0U || n < p[0]) {
      // The chip waits for the rest of the packet; reads NACK until then.
      note("short command packet: %u bytes of %u", static_cast<unsigned>(n), n == 0U ? 0U : p[0]);
      partial_ = true;
      return true;
    }
    const std::size_t count = p[0];
    if (partial_) {
      // GUESS: the real chip would take these bytes as the rest of the earlier
      // packet, which can only end in a CRC error.
      partial_ = false;
      note("command after a short packet: CRC error");
      respond_status(kCommError);
      return true;
    }
    if (n > count) note("%u bytes after the end of the command packet ignored", static_cast<unsigned>(n - count));
    if (count < 4U || count > 155U) {
      note("count byte %u outside 4..155", static_cast<unsigned>(count));
      respond_status(kCommError);
      return true;
    }
    if (crc16(p, count - 2U) != le16(p + count - 2U)) {
      note("bad CRC on a command packet");
      respond_status(kCommError);
      return true;
    }
    if (count < 7U) {
      respond_status(kParse);
      return true;
    }
    const std::uint8_t op = p[1];
    const std::uint8_t p1 = p[2];
    const std::uint16_t p2 = le16(p + 3);
    const std::uint8_t* data = p + 5;
    const std::size_t dlen = count - 7U;
    const std::uint64_t exec = exec_us(op);
    if (now_ - wake_at_ + exec > watchdog_us()) {
      // Not enough watchdog time left to finish: not executed.
      note("command 0x%02X refused with 0xEE: watchdog about to expire", op);
      respond_status(kWatchdog);
      return true;
    }
    ++commands_run;
    sync_counters();
    tore_ = false;
    resp_len_ = 0;
    resp_limited_hmac_ = false;
    const std::uint8_t st = dispatch(op, p1, p2, data, dlen);
    if (st == kOk && resp_len_ > 0U) {
      respond_data(resp_, resp_len_);
      out_limited_hmac_ = resp_limited_hmac_;
    } else {
      respond_status(st);
    }
    knd::crypto::wipe(resp_, sizeof(resp_));
    resp_len_ = 0;
    // GUESS: refusals take as long as the command; the real chip is probably faster.
    busy_until_ = now_ + exec;
    return true;
  }

  std::uint8_t dispatch(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* d, std::size_t n) {
    using namespace atecc_detail;
    switch (op) {
      case kOpInfo: return cmd_info(p1, p2, n);
      case kOpRandom: return cmd_random(p1, p2, n);
      case kOpNonce: return cmd_nonce(p1, p2, d, n);
      case kOpRead: return cmd_read(p1, p2, n);
      case kOpWrite: return cmd_write(p1, p2, d, n);
      case kOpGenDig: return cmd_gendig(p1, p2, d, n);
      case kOpMac: return cmd_mac(p1, p2, d, n);
      case kOpCheckMac: return cmd_checkmac(p1, p2, d, n);
      case kOpSha: return cmd_sha(p1, p2, d, n);
      case kOpKdf: return cmd_kdf(p1, p2, d, n);
      case kOpCounter: return cmd_counter(p1, p2, n);
      case kOpLock: return cmd_lock(p1, p2, n);
      case kOpUpdateExtra: return cmd_update_extra(p1, p2, n);
      case kOpSelfTest: return n == 0U ? kOk : kParse;
      case kOpAes: return cmd_aes(p1, p2, n);
      case kOpDeriveKey: return cmd_derive_key(p1, p2, n);
      case kOpGenKey:
      case kOpPrivWrite: return cmd_private_key(op, p2);
      case kOpEcdh: return cmd_ecdh(p1, d, n);
      case kOpVerify:
        if (defects.verify_authorises && p1 == 0x00U && n == 64U && p2 <= 15U) {  // Stored mode
          auth_valid_ = true;
          auth_key_ = static_cast<std::uint8_t>(p2);
          return kOk;
        }
        note("Verify is not modelled: refused");
        return defects.verify_looks_at_signature ? kMiscompare : kExec;
      case kOpSign:
      case kOpSecureBoot:
        note("ECC command 0x%02X is not modelled: refused", op);
        return kExec;
      default:
        // Includes HMAC (0x11), Pause (0x01) and Delete (0x13), which the 608 does not have.
        note("unknown op-code 0x%02X", op);
        return kParse;
    }
  }

  // ------------------------------------------------------------------ Info, Random, Nonce
  std::uint8_t cmd_info(std::uint8_t mode, std::uint16_t p2, std::size_t n) {
    using namespace atecc_detail;
    if (n != 0U) return kParse;
    std::uint8_t r[4] = {0, 0, 0, 0};
    switch (mode) {
      case 0x00U:  // revision: 00 00 60 03 is a 608B (fact sheet row 27)
        if (p2 != 0U) return kParse;
        r[2] = 0x60U;
        r[3] = info_revision;
        break;
      case 0x01U:  // KeyValid: only meaningful for ECC keys, none here
        if (p2 > 15U) return kParse;
        break;
      case 0x02U:  // State: TempKey flags (DS508 Info layout, close enough for tests)
        if (p2 != 0U) return kParse;
        r[0] = static_cast<std::uint8_t>((tk_.key_id & 0x0FU) | (tk_.source_fixed ? 0x10U : 0U) |
                                         (tk_.gen_dig_data ? 0x20U : 0U) | (tk_.no_mac ? 0x80U : 0U));
        r[1] = static_cast<std::uint8_t>(tk_.valid ? 0x80U : 0U);
        break;
      case 0x03U:  // GPIO: no GPIO on the I2C part
        return kExec;
      default:
        return kParse;
    }
    set_resp(r, 4U);
    return kOk;
  }

  std::uint8_t cmd_random(std::uint8_t mode, std::uint16_t p2, std::size_t n) {
    using namespace atecc_detail;
    if (mode > 1U || p2 != 0U || n != 0U) return kParse;
    std::uint8_t r[32];
    random32(r);
    // GUESS: Random also clears TempKey (no source says it keeps it).
    tk_invalidate();
    set_resp(r, 32U);
    knd::crypto::wipe(r, sizeof(r));
    return kOk;
  }
  // Before the config lock the RNG gives the fixed pattern FF FF 00 00 (fact sheet).
  void random32(std::uint8_t r[32]) {
    if (!config_locked()) {
      for (unsigned i = 0; i < 32U; ++i) r[i] = (i % 4U) < 2U ? 0xFFU : 0x00U;
      return;
    }
    rng(r);
  }

  std::uint8_t cmd_nonce(std::uint8_t mode, std::uint16_t p2, const std::uint8_t* d, std::size_t n) {
    using namespace atecc_detail;
    const unsigned calc = mode & 0x03U;
    if (defects.nonce_clears_auth) auth_valid_ = false;
    if ((mode & 0x1CU) != 0U || calc == 2U) return kParse;
    if (calc != 3U) {
      // Random modes: 20 bytes NumIn, TempKey = SHA256(Rand | NumIn | 16 | mode | 00).
      if ((mode & 0xE0U) != 0U || n != 20U) return kParse;
      if (p2 != 0x0000U && p2 != 0x8000U) return kParse;
      std::uint8_t msg[55];
      if (p2 == 0x8000U) {
        // Calculation from the old TempKey; no RNG. CAL atcah_nonce leaves the
        // TempKey flags as they were, so a fixed TempKey stays "fixed".
        if (!tk_.valid) return kExec;
        std::memcpy(msg, tk_.value, 32U);
      } else {
        random32(msg);
        if (!random_used_ && (defects.random_restarts || (defects.random_restarts_mode_01 && calc == 1U))) {
          std::memset(msg, 0x5AU, 32U);
        }
        random_used_ = true;
      }
      std::memcpy(msg + 32, d, 20U);
      msg[52] = kOpNonce;
      msg[53] = mode;
      msg[54] = 0x00U;
      std::uint8_t out[32];
      knd::crypto::sha256(msg, sizeof(msg), out);
      if (p2 == 0x8000U) {
        if (nonce_calc_keeps_flags) {
          std::memcpy(tk_.value, out, 32U);
          tk_.is_64 = false;
        } else if (defects.nonce_calc_is_random) {
          tk_set(out, 32U, false);
        } else {
          tk_set(out, 32U, tk_.source_fixed);
        }
        set_resp(out, 32U);
      } else {
        tk_set(out, 32U, false);
        set_resp(msg, 32U);  // RandOut
      }
      knd::crypto::wipe(msg, sizeof(msg));
      knd::crypto::wipe(out, sizeof(out));
      return kOk;
    }
    // Pass-through: 32 or 64 bytes into TempKey, the message digest buffer or the alternate key buffer.
    if (p2 != 0U) return kParse;
    const std::size_t want = (mode & 0x20U) != 0U ? 64U : 32U;
    if (n != want) return kParse;
    switch (mode & 0xC0U) {
      case 0x00U:
        tk_set(d, n, true);
        return kOk;
      case 0x40U:
        std::memset(msg_digest_, 0, sizeof(msg_digest_));
        std::memcpy(msg_digest_, d, n);
        msg_digest_valid_ = true;
        return kOk;
      case 0x80U:
        if (n != 32U) return kParse;
        std::memcpy(alt_key_, d, 32U);
        alt_key_valid_ = true;
        return kOk;
      default:
        return kParse;
    }
  }

  // ------------------------------------------------------------------ Read, Write
  // Data zone address: (block << 8) | (slot << 3) | word. For a 32-byte access
  // the word bits are ignored and the length is cut at the end of the slot.
  static bool data_address(std::uint16_t p2, bool big, unsigned& slot, std::size_t& off, std::size_t& len) {
    if ((p2 & 0x0080U) != 0U) return false;
    slot = (p2 >> 3) & 0x0FU;
    const std::size_t block = p2 >> 8;
    const std::size_t word = p2 & 0x07U;
    const std::size_t size = atecc_detail::slot_size(slot);
    if (block * 32U >= size) return false;
    if (big) {
      off = block * 32U;
      len = (size - off) < 32U ? (size - off) : 32U;
      return true;
    }
    off = block * 32U + word * 4U;
    len = 4U;
    return off + 4U <= size;
  }

  std::uint8_t cmd_read(std::uint8_t zone, std::uint16_t p2, std::size_t n) {
    using namespace atecc_detail;
    if (n != 0U || (zone & 0x7CU) != 0U || (zone & 0x03U) == 3U) return kParse;
    const bool big = (zone & 0x80U) != 0U;
    const std::size_t want = big ? 32U : 4U;
    switch (zone & 0x03U) {
      case 0U: {  // config: always readable
        if ((p2 & ~0x001FU) != 0U) return kParse;
        const std::size_t off = (p2 >> 3) * 32U + (big ? 0U : (p2 & 0x07U) * 4U);
        set_resp(nvm.config + off, want);
        return kOk;
      }
      case 1U: {  // OTP: only after both locks (no reads before the data lock)
        if ((p2 & ~0x000FU) != 0U) return kParse;
        if (!config_locked() || !data_locked()) return kExec;
        const std::size_t off = ((p2 >> 3) & 1U) * 32U + (big ? 0U : (p2 & 0x07U) * 4U);
        set_resp(nvm.otp + off, want);
        return kOk;
      }
      default: {
        unsigned slot = 0;
        std::size_t off = 0;
        std::size_t len = 0;
        // GUESS: a 32-byte read of a short last block is refused (CAL switches to word reads there).
        if (!data_address(p2, big, slot, off, len) || len != want) return kParse;
        if (!config_locked() || !data_locked()) return kExec;
        if (is_private(slot)) return kExec;
        const std::uint16_t sc = slot_config(slot);
        const bool secret = (sc & 0x0080U) != 0U;
        const bool enc_read = (sc & 0x0040U) != 0U;
        if (!secret || defects.secret_slots_readable) {
          set_resp(nvm.data[slot] + off, want);
          return kOk;
        }
        if (!enc_read || !big) return kExec;  // secret: never in clear, never 4 bytes
        // Encrypted read: TempKey must come from GenDig over the ReadKey slot.
        if (!tk_.valid || !tk_.gen_dig_data || tk_.no_mac || tk_.key_id != (sc & 0x0FU)) {
          tk_invalidate();
          return kExec;
        }
        std::uint8_t r[32];
        for (unsigned i = 0; i < 32U; ++i) r[i] = static_cast<std::uint8_t>(nvm.data[slot][off + i] ^ tk_.value[i]);
        tk_invalidate();
        set_resp(r, 32U);
        knd::crypto::wipe(r, sizeof(r));
        return kOk;
      }
    }
  }

  // Encrypted write (fact sheet Q5): plain = cipher XOR TempKey,
  // mac = SHA256(TempKey | 12 | param1 | addr | SN[8] | SN[0:1] | 25 x 00 | plain).
  // TempKey must come from GenDig over the slot's WriteKey. TempKey is used up.
  std::uint8_t decrypt_write(std::uint8_t p1, std::uint16_t p2, unsigned slot, const std::uint8_t* cipher,
                             const std::uint8_t* mac, std::uint8_t plain[32]) {
    using namespace atecc_detail;
    const unsigned write_key = (slot_config(slot) >> 8) & 0x0FU;
    if (!tk_.valid || tk_.no_mac || !tk_.gen_dig_data || (tk_.key_id != write_key && !defects.any_write_key)) {
      note("encrypted write to slot %u: TempKey is not a GenDig over WriteKey slot %u", slot, write_key);
      tk_invalidate();
      return kExec;
    }
    for (unsigned i = 0; i < 32U; ++i) plain[i] = static_cast<std::uint8_t>(cipher[i] ^ tk_.value[i]);
    std::uint8_t sn[9];
    serial_number(sn);
    std::uint8_t msg[96] = {};
    std::memcpy(msg, tk_.value, 32U);
    msg[32] = kOpWrite;
    msg[33] = p1;
    put_le16(msg + 34, p2);
    msg[36] = sn[8];
    msg[37] = sn[0];
    msg[38] = sn[1];
    std::memcpy(msg + 64, plain, 32U);
    std::uint8_t expect[32];
    knd::crypto::sha256(msg, sizeof(msg), expect);
    tk_invalidate();
    const bool ok = knd::crypto::ct_equal(expect, mac, 32U) || defects.write_mac_ignored;
    knd::crypto::wipe(msg, sizeof(msg));
    knd::crypto::wipe(expect, sizeof(expect));
    if (!ok) {
      note("encrypted write to slot %u: MAC does not match", slot);
      knd::crypto::wipe(plain, 32U);
      // GUESS: 0x0F; the documented 0x01 is only for CheckMac and Verify.
      return kExec;
    }
    return kOk;
  }

  std::uint8_t cmd_write(std::uint8_t p1, std::uint16_t p2, const std::uint8_t* d, std::size_t n) {
    using namespace atecc_detail;
    if ((p1 & 0x3CU) != 0U || (p1 & 0x03U) == 3U) return kParse;
    const bool enc = (p1 & 0x40U) != 0U;
    const bool big = (p1 & 0x80U) != 0U;
    const std::size_t want = big ? 32U : 4U;
    if (n != want && n != want + 32U) return kParse;
    const bool has_mac = n == want + 32U;
    if (defects.c2_without_mac_parse && enc && !has_mac) return kParse;
    switch (p1 & 0x03U) {
      case 0U: {  // config zone
        if (enc || has_mac || (p2 & ~0x001FU) != 0U) return kParse;
        const std::size_t off = (p2 >> 3) * 32U + (big ? 0U : (p2 & 0x07U) * 4U);
        if (config_locked()) {
          if (defects.counter_bytes_writable && !big && off >= 52U && off < 68U) {
            std::memcpy(nvm.config + off, d, 4U);
            for (unsigned i = 0; i < 2U; ++i) nvm.counter[i] = counter_decode(nvm.config + 52U + 8U * i);
            return kOk;
          }
          note("write to the config zone after the config lock");
          return kExec;
        }
        if (off < 16U) {
          note("write to config bytes 0-15 (serial number, revision): refused");
          return kExec;
        }
        if (off < 88U && off + want > 84U) {
          note("write over config bytes 84-87: only UpdateExtra and Lock change them");
          return kExec;
        }
        eeprom_write(nvm.config + off, d, want);
        return kOk;
      }
      case 1U: {  // OTP
        if (enc || has_mac || (p2 & ~0x000FU) != 0U) return kParse;
        if (!config_locked()) return kExec;
        if (data_locked()) {
          note("OTP write after the data lock (608: OTP is read-only then)");
          return kExec;
        }
        if (!big) {
          note("4-byte write before the data lock");
          return kExec;
        }
        eeprom_write(nvm.otp + ((p2 >> 3) & 1U) * 32U, d, 32U);
        return kOk;
      }
      default:
        break;
    }
    unsigned slot = 0;
    std::size_t off = 0;
    std::size_t len = 0;
    if (!data_address(p2, big, slot, off, len)) return kParse;
    if (!config_locked()) {
      note("data zone write before the config lock");
      return kExec;
    }
    if (is_private(slot)) {
      note("Write to slot %u, an ECC private key slot (GenKey/PrivWrite only)", slot);
      return kExec;
    }
    std::uint8_t plain[32];
    if (!data_locked()) {
      // Before the data lock the slot rules are ignored, but only 32-byte writes work.
      if (!big) {
        note("4-byte write to slot %u before the data lock", slot);
        return kExec;
      }
      if (enc != has_mac) return kParse;
      if (enc) {
        const std::uint8_t st = decrypt_write(p1, p2, slot, d, d + 32, plain);
        if (st != kOk) return st;
        slot_write(slot, off, plain, len);
        knd::crypto::wipe(plain, sizeof(plain));
      } else {
        slot_write(slot, off, d, len);
      }
      return kOk;
    }
    if (slot_locked(slot)) {
      note("write to locked slot %u", slot);
      return kExec;
    }
    if (defects.clear_writes_taken && ((defects.clear_write_slots >> slot) & 1U) != 0U && big && !enc && !has_mac) {
      slot_write(slot, off, d, len);
      return kOk;
    }
    if (defects.zone_82_is_clear && big && !enc && has_mac) {
      slot_write(slot, off, d, len);
      return kOk;
    }
    const std::uint16_t sc = slot_config(slot);
    const unsigned wc = sc >> 12;
    if (wc == 0U || wc == 1U) {  // Always (PubInvalid is treated alike: no public keys here)
      if (enc || has_mac) {
        note("encrypted write to slot %u that takes clear writes", slot);
        return kExec;
      }
      if (!big && (sc & 0x0080U) != 0U) {
        note("4-byte write to secret slot %u", slot);
        return kExec;
      }
      slot_write(slot, off, d, len);
      return kOk;
    }
    if ((wc & 0x0CU) != 0x04U && !(defects.never_slots_take_sealed && has_mac)) {  // 001x and 1xxx: never by Write
      note("write to slot %u with WriteConfig 0x%X (never)", slot, wc);
      return kExec;
    }
    // 01xx: encrypted and MACed, 32 bytes, zone byte with bit 6 (0xC2).
    if (!big) {
      note("4-byte write to encrypted-write slot %u", slot);
      return kExec;
    }
    // The MAC makes it an encrypted write. Zone byte 0x82 works like 0xC2: a
    // shipping product sends it (Coldcard, ae_encrypted_write32).
    if (!has_mac) {
      note("clear write to encrypted-write slot %u", slot);
      return kExec;
    }
    const std::uint8_t st = decrypt_write(p1, p2, slot, d, d + 32, plain);
    if (st != kOk) return st;
    slot_write(slot, off, plain, len);
    knd::crypto::wipe(plain, sizeof(plain));
    return kOk;
  }

  // ------------------------------------------------------------------ GenDig, MAC, CheckMac
  // Rules for a symmetric key in a slot named by a command that is not SHA:
  // no ECC private key; ReqRandom needs a random TempKey; ReqAuth needs a
  // CheckMac with the AuthKey slot since the last sleep, and uses it up.
  std::uint8_t key_rules(unsigned slot, bool uses_random_tempkey) {
    using namespace atecc_detail;
    const std::uint16_t kc = key_config(slot);
    if ((kc & 0x0001U) != 0U) return kExec;
    if ((kc & 0x0040U) != 0U && !uses_random_tempkey && !defects.req_random_ignored) {
      note("slot %u has ReqRandom but TempKey was not made with the RNG", slot);
      return kExec;
    }
    return use_auth(slot);
  }
  std::uint8_t use_auth(unsigned slot) {
    const std::uint16_t kc = key_config(slot);
    if ((kc & 0x0080U) == 0U || defects.req_auth_ignored) return atecc_detail::kOk;
    const unsigned auth_slot = (kc >> 8) & 0x0FU;
    if (!auth_valid_ || (auth_key_ != auth_slot && !defects.any_auth_key)) {
      note("slot %u has ReqAuth: no CheckMac with slot %u before", slot, auth_slot);
      return atecc_detail::kExec;
    }
    if (!defects.auth_survives_use) auth_valid_ = false;
    return atecc_detail::kOk;
  }
  bool no_mac(unsigned slot) const { return (slot_config(slot) & 0x0010U) != 0U && !defects.no_mac_ignored; }

  std::uint8_t cmd_gendig(std::uint8_t zone, std::uint16_t key_id, const std::uint8_t* d, std::size_t n) {
    using namespace atecc_detail;
    if (zone > 5U) return kParse;
    if (zone == 3U ? n != 32U : (zone == 2U ? (n != 0U && n != 4U) : n != 0U)) return kParse;
    if (!config_locked()) return kExec;
    if (!tk_.valid) return kExec;
    std::uint8_t sn[9];
    serial_number(sn);
    std::uint8_t msg[96] = {};
    std::size_t len = 96U;
    // Bytes 32-35: op-code and parameters; 36-38: SN[8], SN[0], SN[1]; 39-63: zeros; 64-95: TempKey.
    msg[32] = kOpGenDig;
    msg[33] = zone;
    put_le16(msg + 34, key_id);
    msg[36] = sn[8];
    msg[37] = sn[0];
    msg[38] = sn[1];
    std::memcpy(msg + 64, tk_.value, 32U);
    bool gen_dig_data = false;
    bool no_mac = false;
    switch (zone) {
      case 0U:
        if (key_id > 3U) return kParse;
        std::memcpy(msg, nvm.config + 32U * key_id, 32U);
        break;
      case 1U:
        if (key_id > 1U) return kParse;
        if (!data_locked()) {  // GUESS: OTP is not readable before the data lock, so not digestible either
          tk_invalidate();
          return kExec;
        }
        std::memcpy(msg, nvm.otp + 32U * key_id, 32U);
        break;
      case 2U: {
        if (key_id > 15U) return kParse;
        const unsigned slot = key_id;
        std::uint8_t st = key_rules(slot, !tk_.source_fixed);
        if (st == kOk) st = charge_other(slot);
        no_mac = (slot_config(slot) & 0x0010U) != 0U && !defects.no_mac_ignored;
        if (st == kOk && (no_mac ? n != 4U : n != 0U)) st = kParse;
        if (st != kOk) {
          if (defects.refused_gendig_marks) {
            tk_.gen_dig_data = true;
            tk_.key_id = static_cast<std::uint8_t>(slot);
          } else {
            tk_invalidate();
          }
          return st;
        }
        std::memcpy(msg, nvm.data[slot], 32U);
        if (no_mac) std::memcpy(msg + 32, d, 4U);  // NoMac keys take op-code and parameters from OtherData
        gen_dig_data = true;
        break;
      }
      case 3U:  // shared nonce
        if ((key_id & 0x8000U) != 0U) {
          std::memcpy(msg, tk_.value, 32U);
          std::memcpy(msg + 64, d, 32U);
        } else {
          std::memcpy(msg, d, 32U);
        }
        msg[35] = 0x00U;
        break;
      case 4U:  // counter: 32 x 00, ..., 00, counter LE32, 20 x 00, TempKey
        if (key_id > 1U) return kParse;
        msg[39] = 0x00U;
        put_le32(msg + 40, nvm.counter[key_id]);
        break;
      default: {  // 5: key config of a slot
        if (key_id > 15U) return kParse;
        put_le16(msg + 40, slot_config(key_id));
        put_le16(msg + 42, key_config(key_id));
        msg[44] = slot_locked(key_id) ? 1U : 0U;
        break;
      }
    }
    std::uint8_t out[32];
    knd::crypto::sha256(msg, len, out);
    const bool fixed = tk_.source_fixed;
    no_mac = no_mac || tk_.no_mac;  // stays until the next nonce (CAL atcah_gen_dig never takes the flag back)
    tk_set(out, 32U, fixed);
    if (defects.gendig_zones_mark) gen_dig_data = true;
    tk_.gen_dig_data = gen_dig_data;
    tk_.key_id = static_cast<std::uint8_t>(gen_dig_data ? key_id : 0U);
    tk_.no_mac = no_mac;
    knd::crypto::wipe(msg, sizeof(msg));
    knd::crypto::wipe(out, sizeof(out));
    return kOk;
  }

  // TempKey checks for MAC and CheckMac: valid, and mode bit 2 equal to
  // SourceFlag. MAC wants none with a NoMac key in it as well; CheckMac takes one
  // (CAL atcah_mac against atcah_check_mac).
  bool tempkey_usable(std::uint8_t mode) const {
    return tk_.valid && (((mode >> 2) & 1U) != 0U) == tk_.source_fixed;
  }

  std::uint8_t cmd_mac(std::uint8_t mode, std::uint16_t key_id, const std::uint8_t* d, std::size_t n) {
    using namespace atecc_detail;
    if ((mode & 0x88U) != 0U) return kParse;
    const bool b2_tk = (mode & 0x01U) != 0U;
    const bool b1_tk = (mode & 0x02U) != 0U;
    if (n != (b2_tk ? 0U : 32U)) return kParse;
    if (!b1_tk && key_id > 15U && !defects.high_key_id_skips_no_mac) return kParse;
    if (!config_locked()) return kExec;
    const bool uses_tk = b1_tk || b2_tk;
    if (uses_tk && (!tempkey_usable(mode) || tk_.no_mac)) {
      tk_invalidate();
      return kExec;
    }
    if (!b1_tk) {
      const unsigned slot = key_id & 0x0FU;
      if (no_mac(slot) && key_id <= 15U) {
        note("MAC with NoMac slot %u", slot);
        tk_invalidate();
        return kExec;
      }
      std::uint8_t st = key_rules(slot, uses_tk && !tk_.source_fixed);
      if (st == kOk) st = charge_other(slot);
      if (st != kOk) {
        tk_invalidate();
        return st;
      }
    }
    std::uint8_t sn[9];
    serial_number(sn);
    std::uint8_t msg[88] = {};
    std::memcpy(msg, b1_tk ? tk_.value : nvm.data[key_id & 0x0FU], 32U);
    if (b2_tk) {
      std::memcpy(msg + 32, tk_.value, 32U);
    } else {
      std::memcpy(msg + 32, d, 32U);
    }
    msg[64] = kOpMac;
    msg[65] = mode;
    put_le16(msg + 66, key_id);
    if ((mode & 0x10U) != 0U) {
      std::memcpy(msg + 68, nvm.otp, 11U);
    } else if ((mode & 0x20U) != 0U) {
      std::memcpy(msg + 68, nvm.otp, 8U);
    }
    const bool full_sn = (mode & 0x40U) != 0U;
    msg[79] = sn[8];
    if (full_sn) std::memcpy(msg + 80, sn + 4, 4U);
    msg[84] = sn[0];
    msg[85] = sn[1];
    if (full_sn) std::memcpy(msg + 86, sn + 2, 2U);
    std::uint8_t out[32];
    knd::crypto::sha256(msg, sizeof(msg), out);
    tk_invalidate();  // GUESS (CAL atcah_mac does the same): MAC always uses up TempKey
    set_resp(out, 32U);
    resp_limited_hmac_ = !b1_tk && is_limited(key_id & 0x0FU);
    knd::crypto::wipe(msg, sizeof(msg));
    knd::crypto::wipe(out, sizeof(out));
    return kOk;
  }

  // CheckMac, basic modes only (no Copy).
  std::uint8_t cmd_checkmac(std::uint8_t mode, std::uint16_t key_id, const std::uint8_t* d, std::size_t n) {
    using namespace atecc_detail;
    if ((mode & ~0x27U) != 0U || n != 77U) return kParse;
    const bool b2_tk = (mode & 0x01U) != 0U;
    const bool b1_tk = (mode & 0x02U) != 0U;
    if (!b1_tk && key_id > 15U) return kParse;
    if (!config_locked()) return kExec;
    const bool uses_tk = b1_tk || b2_tk;
    const bool over_key_id = tk_.gen_dig_data && tk_.key_id == key_id;
    const bool fixed_refused = b1_tk && defects.tempkey_proof_wants_random && tk_.source_fixed &&
                               (key_config(key_id & 0x0FU) & 0x0040U) != 0U;
    if (uses_tk && (!tempkey_usable(mode) || fixed_refused || (tk_.no_mac && checkmac_refuses_no_mac_tempkey))) {
      tk_invalidate();
      return kExec;
    }
    if (!b1_tk) {
      std::uint8_t st = key_rules(key_id, uses_tk && !tk_.source_fixed);
      if (st == kOk) st = charge_other(key_id);
      if (st != kOk) {
        tk_invalidate();
        return st;
      }
    }
    const std::uint8_t* other = d + 64;
    std::uint8_t sn[9];
    serial_number(sn);
    std::uint8_t msg[88] = {};
    std::memcpy(msg, b1_tk ? tk_.value : nvm.data[key_id & 0x0FU], 32U);
    std::memcpy(msg + 32, b2_tk ? tk_.value : d, 32U);
    std::memcpy(msg + 64, other, 4U);
    if ((mode & 0x20U) != 0U) std::memcpy(msg + 68, nvm.otp, 8U);
    std::memcpy(msg + 76, other + 4, 3U);
    msg[79] = sn[8];
    std::memcpy(msg + 80, other + 7, 4U);
    msg[84] = sn[0];
    msg[85] = sn[1];
    std::memcpy(msg + 86, other + 11, 2U);
    if (b1_tk && defects.tempkey_proof_other_hash) msg[68] = 0x01U;
    std::uint8_t expect[32];
    knd::crypto::sha256(msg, sizeof(msg), expect);
    const bool ok = knd::crypto::ct_equal(expect, d + 32, 32U) || defects.checkmac_always_matches;
    if (uses_tk && !defects.checkmac_keeps_tempkey) tk_invalidate();
    // Only a match over the nonce sets AuthValid; a miss leaves it alone (508A
    // data sheet).
    const bool without_key = defects.auth_by_tempkey || (defects.auth_by_tempkey_twice && b2_tk) ||
                             (defects.auth_by_gendig_tempkey && over_key_id);
    if (ok && (b1_tk ? without_key : (b2_tk || defects.auth_without_nonce))) {
      auth_valid_ = true;
      auth_key_ = static_cast<std::uint8_t>(key_id);
    }
    knd::crypto::wipe(msg, sizeof(msg));
    knd::crypto::wipe(expect, sizeof(expect));
    return ok ? kOk : kMiscompare;
  }

  // ------------------------------------------------------------------ SHA
  // Modes (low 3 bits): 0 start, 1 update, 2 finalize (SHA and HMAC on the
  // 608), 3 public key, 4 HMAC start, 6 read context, 7 write context.
  // Finalize target (bits 6-7): 00 output + TempKey, 40 output + message
  // digest buffer, C0 output only.
  std::uint8_t cmd_sha(std::uint8_t p1, std::uint16_t p2, const std::uint8_t* d, std::size_t n) {
    using namespace atecc_detail;
    const unsigned mode = p1 & 0x07U;
    const unsigned target = p1 & 0xC0U;
    if ((p1 & 0x38U) != 0U) return kParse;
    if (target != 0U && mode != 2U) return kParse;
    if (target == 0x80U) return kParse;
    switch (mode) {
      case 0U:
        if (p2 != 0U || n != 0U) return kParse;
        clear_context();
        sha_.init();
        ctx_ = Ctx::kSha;
        return kOk;
      case 1U:
        if (n < 1U || n > 64U || p2 != n) return kParse;
        if (ctx_ == Ctx::kNone) return kExec;
        // The fact sheet: HMAC updates carry exactly 64 bytes. A shorter one is
        // refused (GUESS, strict); digest mode takes 1..64 (CAL hardware test).
        if (ctx_ == Ctx::kHmac && n != 64U) return kParse;
        if (ctx_ == Ctx::kSha) {
          sha_.update(d, n);
        } else {
          if (hmac_limited_ && defects.hmac_update_cost > 0U) {
            const std::uint8_t st = charge(hmac_slot_, defects.hmac_update_cost);
            if (st != kOk) return st;
          }
          hmac_.update(d, n);
        }
        return kOk;
      case 2U: {
        if (n > 64U || p2 != n) return kParse;
        if (ctx_ == Ctx::kNone) return kExec;
        std::uint8_t out[32];
        if (ctx_ == Ctx::kSha) {
          sha_.update(d, n);
          sha_.final(out);
        } else {
          // P1: a second count at finalize, checked against the limit like the
          // first. GUESS: a refusal keeps the context (errors usually leave it).
          if (hmac_limited_ && opt.hmac_final_cost > 0U) {
            const std::uint8_t st = charge(hmac_slot_, opt.hmac_final_cost);
            if (st != kOk) return st;
          }
          const knd::crypto::HmacSha256 kept = hmac_;
          hmac_.update(d, n);
          hmac_.final(out);
          resp_limited_hmac_ = hmac_limited_;
          if (defects.wrong_hmac) out[31] = static_cast<std::uint8_t>(out[31] ^ 0x80U);
          if (defects.second_finalize_answers) hmac_ = kept;
        }
        // GUESS: the context is gone after finalize, so one start buys one result.
        if (!(ctx_ == Ctx::kHmac && defects.second_finalize_answers)) clear_context();
        if (target == 0x00U) {
          tk_set(out, 32U, !sha_tempkey_random);
        } else if (target == 0x40U) {
          std::memset(msg_digest_, 0, sizeof(msg_digest_));
          std::memcpy(msg_digest_, out, 32U);
          msg_digest_valid_ = true;
        }
        set_resp(out, 32U);
        knd::crypto::wipe(out, sizeof(out));
        return kOk;
      }
      case 3U:
        if (n != 0U) return kParse;
        note("SHA public-key mode: no public key slot in this model");
        return kExec;
      case 4U: {
        if (n != 0U) return kParse;
        std::uint8_t key[32];
        bool limited = false;
        unsigned slot = 0;
        if (p2 == 0xFFFFU) {
          if (!tk_.valid || (tk_.no_mac && defects.no_mac_tempkey_no_hmac) ||
              (tk_.gen_dig_data && defects.gendig_tempkey_no_hmac)) {
            return kExec;
          }
          std::memcpy(key, tk_.value, 32U);
          tk_invalidate();  // GUESS: TempKey is used up
        } else {
          if (p2 > 15U && !defects.high_key_id_bits_ignored) return kParse;
          if (!config_locked()) return kExec;
          slot = p2 & 0x0FU;
          if (is_private(slot)) {
            note("SHA-HMAC with ECC private key slot %u", slot);
            return kExec;
          }
          // ReqRandom and ReqAuth do not name SHA (fact sheet Q4).
          if (no_mac_stops_hmac && no_mac(slot)) return kExec;
          const bool free = p2 > 15U && defects.high_key_id_is_free;
          const std::uint8_t st = free ? kOk : charge(slot, opt.hmac_start_cost);
          if (st != kOk) return st;
          std::memcpy(key, nvm.data[slot], 32U);
          limited = is_limited(slot);
        }
        clear_context();
        hmac_.init(key, 32U);
        ctx_ = Ctx::kHmac;
        hmac_slot_ = slot;
        hmac_limited_ = limited;
        knd::crypto::wipe(key, sizeof(key));
        return kOk;
      }
      case 6U: {
        // Read context: SHA256 mode only, never for HMAC (fact sheet row 14, P5).
        // Layout here: total length LE64, state words LE32, buffered bytes.
        if (p2 != 0U || n != 0U) return kParse;
        if (ctx_ != Ctx::kSha && !(ctx_ == Ctx::kHmac && defects.hmac_context_open)) {
          if (ctx_ == Ctx::kHmac) note("SHA read context during HMAC: refused");
          return kExec;
        }
        const knd::crypto::Sha256& h = ctx_ == Ctx::kSha ? sha_ : hmac_.inner;
        const std::size_t words = sha_context_header - 32U;  // where the state words start: 8 or 4
        std::uint8_t c[40 + 64];
        put_le32(c, static_cast<std::uint32_t>(h.total));
        if (words == 8U) put_le32(c + 4, static_cast<std::uint32_t>(h.total >> 32));
        for (unsigned i = 0; i < 8U; ++i) put_le32(c + words + 4U * i, h.h[i]);
        std::memcpy(c + sha_context_header, h.buf, h.buf_len);
        set_resp(c, sha_context_header + h.buf_len);
        return kOk;
      }
      case 7U: {
        const std::size_t header = sha_context_header;
        if (n < header || p2 != n || n != header + (d[0] & 0x3FU)) return kParse;
        if (ctx_ == Ctx::kHmac && !defects.hmac_context_open) {
          note("SHA write context during HMAC: refused");
          return kExec;
        }
        if (ctx_ != Ctx::kHmac) {
          clear_context();
          ctx_ = Ctx::kSha;
        }
        knd::crypto::Sha256& h = ctx_ == Ctx::kSha ? sha_ : hmac_.inner;
        const std::size_t words = header - 32U;
        h.total = static_cast<std::uint64_t>(le32(d));
        if (words == 8U) h.total |= static_cast<std::uint64_t>(le32(d + 4)) << 32;
        for (unsigned i = 0; i < 8U; ++i) h.h[i] = le32(d + words + 4U * i);
        h.buf_len = n - header;
        std::memcpy(h.buf, d + header, h.buf_len);
        return kOk;
      }
      default:
        return kParse;  // 5 was HMAC finalize on the 508, not on the 608
    }
  }

  // ------------------------------------------------------------------ KDF
  std::uint8_t cmd_kdf(std::uint8_t mode, std::uint16_t key_id, const std::uint8_t* d, std::size_t n) {
    using namespace atecc_detail;
    if ((mode & 0x80U) != 0U) return kParse;
    const unsigned src = mode & 0x03U;
    const unsigned tgt = (mode >> 2) & 0x07U;
    const unsigned alg = (mode >> 5) & 0x03U;  // 0 PRF, 1 AES, 2 HKDF
    if (tgt > 5U || alg == 3U || n < 4U) return kParse;
    const std::uint32_t details = le32(d);
    const std::uint8_t* msg = d + 4;
    const std::size_t mlen = n - 4U;
    if (alg == 1U ? mlen != 16U : (mlen != (details >> 24) || mlen > 128U)) return kParse;
    const unsigned src_slot = key_id & (defects.high_key_id_bits_ignored ? 0x0FU : 0xFFU);
    const unsigned tgt_slot = key_id >> 8;
    if ((src == 2U && src_slot > 15U) || (tgt == 2U && tgt_slot > 15U)) return kParse;
    if (!config_locked()) return kExec;
    // Source key.
    std::uint8_t key[64] = {};
    std::size_t key_avail = 32U;
    switch (src) {
      case 0U:
        if (!tk_.valid) return kExec;
        std::memcpy(key, tk_.value, 64U);
        key_avail = tk_.is_64 ? 64U : 32U;
        break;
      case 1U:
        if (!tk_.valid || !tk_.is_64) return kExec;
        std::memcpy(key, tk_.value + 32, 32U);
        break;
      case 2U: {
        if (is_private(src_slot)) return kExec;
        // GUESS: the count comes before the output checks below (a refused KDF
        // still costs a try). An attacker can burn tries with HMAC anyway.
        const bool free = key_id > 15U && tgt != 2U && defects.high_key_id_is_free;
        const std::uint8_t st = free ? kOk : charge_other(src_slot);
        if (st != kOk) return st;
        key_avail = slot_size(src_slot) < 64U ? slot_size(src_slot) : 64U;
        std::memcpy(key, nvm.data[src_slot], key_avail);
        break;
      }
      default:
        if (!alt_key_valid_) return kExec;
        std::memcpy(key, alt_key_, 32U);
        break;
    }
    std::uint8_t result[64] = {};
    std::size_t rlen = 32U;
    const unsigned msg_loc = details & 0x03U;
    if (alg == 1U) {
      knd::crypto::wipe(key, sizeof(key));
      if ((chip_options() & 0x0004U) == 0U) return kExec;  // KDF-AES not enabled
      note("KDF AES is not modelled: refused");
      return kExec;
    }
    if (alg == 0U) {
      const std::size_t klen = 16U * ((details & 0x03U) + 1U);
      rlen = (details & 0x0100U) != 0U ? 64U : 32U;
      if (((details >> 9) & 0x03U) != 0U) {
        knd::crypto::wipe(key, sizeof(key));
        note("KDF PRF AEAD modes are not modelled: refused");
        return kExec;
      }
      if (klen > key_avail) {
        knd::crypto::wipe(key, sizeof(key));
        return kExec;
      }
      p_sha256(key, klen, msg, mlen, result, rlen);
    } else {
      // HKDF: GUESS (fact sheet Q9, INFERRED) one plain HMAC(key, message).
      const std::uint8_t* m = msg;
      std::size_t ml = mlen;
      if (msg_loc == 0U) {
        knd::crypto::wipe(key, sizeof(key));
        note("KDF HKDF with the message in a slot is not modelled: refused");
        return kExec;
      }
      if (msg_loc == 1U) {
        if (!tk_.valid) {
          knd::crypto::wipe(key, sizeof(key));
          return kExec;
        }
        m = tk_.value;
        ml = 32U;
      }
      if ((details & 0x04U) != 0U) std::memset(key, 0, sizeof(key));
      knd::crypto::hmac_sha256(key, 32U, m, ml, result);
    }
    knd::crypto::wipe(key, sizeof(key));
    // Where the result may go (ChipOptions, fact sheet Q9). The special IV rule
    // lets an HKDF result out in clear despite the IO protection when the input
    // has KdfIvStr at KdfIvLoc; KdfIvLoc 0xF0 turns it off. GUESS: it applies to
    // message locations 2 and 3 (CAL calls 3 the "special IV function"); the
    // wider reading is worse for the host.
    const std::uint16_t co = chip_options();
    const bool io_prot = (co & 0x0002U) != 0U;
    const unsigned prot = (co >> 10) & 0x03U;
    if (tgt == 4U || tgt == 5U) {
      const std::size_t iv_loc = nvm.config[72];
      const bool iv_rule = alg == 2U && tgt == 4U && msg_loc >= 2U && iv_loc != 0xF0U && mlen >= iv_loc + 2U &&
                           msg[iv_loc] == nvm.config[73] && msg[iv_loc + 1U] == nvm.config[74];
      if (io_prot && !iv_rule && !defects.kdf_output_allowed && (prot >= 2U || (prot == 1U && tgt == 4U))) {
        note("KDF output on the bus forbidden by ChipOptions");
        knd::crypto::wipe(result, sizeof(result));
        return kExec;
      }
      if (iv_rule && io_prot && prot != 0U) note("KDF result left in clear by the KdfIvLoc/KdfIvStr rule");
      if (tgt == 5U && !io_prot) {
        knd::crypto::wipe(result, sizeof(result));
        return kExec;
      }
    }
    std::uint8_t st = kOk;
    switch (tgt) {
      case 0U:
        tk_set(result, rlen, true);
        if (src == 2U && defects.kdf_from_slot_marks) {
          tk_.gen_dig_data = true;
          tk_.key_id = static_cast<std::uint8_t>(src_slot);
        }
        break;
      case 1U:
        if (rlen != 32U || !tk_.valid) {
          st = kExec;
          break;
        }
        std::memcpy(tk_.value + 32, result, 32U);
        tk_.is_64 = true;
        break;
      case 2U: {
        const std::uint16_t kc = key_config(tgt_slot);
        // Only slots with PubInfo = 1 take KDF results.
        if (((kc & 0x0002U) == 0U && !defects.kdf_into_any_slot) || (kc & 0x0001U) != 0U || slot_locked(tgt_slot)) {
          note("KDF into slot %u refused (PubInfo 0, private or locked)", tgt_slot);
          st = kExec;
          break;
        }
        const std::size_t sz = slot_size(tgt_slot);
        eeprom_write(nvm.data[tgt_slot], result, rlen < sz ? rlen : sz);
        break;
      }
      case 3U:
        std::memcpy(alt_key_, result, 32U);
        alt_key_valid_ = true;
        break;
      case 4U:
        set_resp(result, rlen);
        resp_limited_hmac_ = src == 2U && is_limited(src_slot);
        break;
      default: {  // encrypted with the IO key: data XOR SHA256(IOkey | nonce[16 i .. 16 i + 15])
        std::uint8_t nonce[32];
        rng(nonce);
        const unsigned io_slot = co >> 12;
        std::uint8_t out[96];
        for (std::size_t b = 0; b < rlen / 32U; ++b) {
          std::uint8_t in[48];
          std::uint8_t pad[32];
          std::memcpy(in, nvm.data[io_slot], 32U);
          std::memcpy(in + 32, nonce + 16U * b, 16U);
          knd::crypto::sha256(in, sizeof(in), pad);
          for (unsigned i = 0; i < 32U; ++i) out[32U * b + i] = static_cast<std::uint8_t>(result[32U * b + i] ^ pad[i]);
          knd::crypto::wipe(in, sizeof(in));
          knd::crypto::wipe(pad, sizeof(pad));
        }
        std::memcpy(out + rlen, nonce, 32U);
        set_resp(out, rlen + 32U);
        knd::crypto::wipe(out, sizeof(out));
        break;
      }
    }
    knd::crypto::wipe(result, sizeof(result));
    return st;
  }

  // ------------------------------------------------------------------ Counter, Lock, UpdateExtra
  std::uint8_t cmd_counter(std::uint8_t mode, std::uint16_t id, std::size_t n) {
    using namespace atecc_detail;
    if (n != 0U || mode > 1U || id > 1U) return kParse;
    std::uint8_t r[4];
    if (mode == 1U) {
      if (!config_locked()) return kExec;  // GUESS: only tested with the config locked
      std::uint32_t limit = kCounterMax;
      const bool limit_on = data_locked() || limit_before_data_lock;
      if (id == 0U && opt.counter_stops_at_match && limit_on && !counter0_limit(limit)) {
        note("counter 0 increment refused: match value is damaged");
        return kExec;
      }
      if (nvm.counter[id] >= limit) return kExec;
      counter_add(id, 1U);
    }
    put_le32(r, nvm.counter[id]);
    set_resp(r, 4U);
    return kOk;
  }

  std::uint16_t data_zone_crc() const {
    // Slots 0..15 in order, ECC private key slots left out, then OTP (CAL calib_lock.c).
    std::vector<std::uint8_t> all;
    for (unsigned s = 0; s < 16U; ++s) {
      if (is_private(s)) continue;
      all.insert(all.end(), nvm.data[s], nvm.data[s] + atecc_detail::slot_size(s));
    }
    all.insert(all.end(), nvm.otp, nvm.otp + sizeof(nvm.otp));
    return atecc_detail::crc16(all.data(), all.size());
  }

  void config_lock_notes() {
    const std::uint8_t* c = nvm.config;
    if ((c[18] & 0x0EU) != 0U) note("config byte 18 (CountMatch) has bits 1-3 set");
    const std::uint8_t div = static_cast<std::uint8_t>(c[19] & 0xF8U);
    if (div != 0x00U && div != 0x28U && div != 0x68U) note("config byte 19: illegal clock divider");
    for (unsigned i = 75U; i < 84U; ++i) {
      if (c[i] != 0U) {
        note("config bytes 75-83 should be 0x00 on a 608");
        break;
      }
    }
    if ((c[18] & 0x01U) != 0U && (slot_config(c[18] >> 4) & 0x0080U) != 0U) {
      note("CountMatch slot %u has IsSecret = 1 (DS608 2.2.3 says it must be 0)", c[18] >> 4);
    }
    if ((chip_options() & 0x0002U) != 0U && (slot_config(chip_options() >> 12) & 0x0010U) != 0U) {
      note("IO protection key slot has NoMac = 1");
    }
    if (c[72] != 0xF0U && (chip_options() & 0x0002U) != 0U) {
      note("KdfIvLoc is not 0xF0: the KDF IV rule can put HKDF results on the bus in clear");
    }
  }

  std::uint8_t cmd_lock(std::uint8_t mode, std::uint16_t summary, std::size_t n) {
    using namespace atecc_detail;
    if (n != 0U || (mode & 0x40U) != 0U) return kParse;
    const unsigned zone = mode & 0x03U;
    const bool no_crc = (mode & 0x80U) != 0U;
    static constexpr std::uint8_t kLocked = 0x00U;
    switch (zone) {
      case 0U: {
        if ((mode & 0x3CU) != 0U) return kParse;
        if (config_locked()) return kExec;
        const std::uint16_t crc = crc16(nvm.config, 128U);
        if (!no_crc && crc != summary) {
          // GUESS: 0x0F; the status for a summary mismatch is not documented.
          note("config lock: CRC 0x%04X sent, 0x%04X over the config zone", summary, crc);
          return kExec;
        }
        config_lock_notes();
        eeprom_write(nvm.config + 87, &kLocked, 1U);
        return kOk;
      }
      case 1U: {
        if ((mode & 0x3CU) != 0U) return kParse;
        if (!config_locked() || data_locked()) return kExec;
        const std::uint16_t crc = data_zone_crc();
        if (!no_crc && crc != summary) {
          note("data lock: CRC 0x%04X sent, 0x%04X over the data zone and OTP", summary, crc);
          return kExec;
        }
        eeprom_write(nvm.config + 86, &kLocked, 1U);
        return kOk;
      }
      case 2U: {
        const unsigned slot = (mode >> 2) & 0x0FU;
        if (!data_locked()) return kExec;
        if ((key_config(slot) & 0x0020U) == 0U && !defects.every_slot_lockable) {
          note("slot lock of slot %u, which is not Lockable", slot);
          return kExec;
        }
        if (slot_locked(slot)) return kExec;
        std::uint8_t b[2];
        put_le16(b, le16(nvm.config + 88) & ~(1U << slot));
        eeprom_write(nvm.config + 88, b, 2U);
        return kOk;
      }
      default:
        return kParse;
    }
  }

  std::uint8_t cmd_update_extra(std::uint8_t mode, std::uint16_t value, std::size_t n) {
    using namespace atecc_detail;
    if (n != 0U) return kParse;
    if (mode == 2U) {
      // Counter 0 can never go down (DS608 4.4.5); the 508A "decrement" mode must not add uses (P7).
      if (defects.update_extra_lowers_counter && nvm.counter[0] > 0U) {
        --nvm.counter[0];
        counter_encode(nvm.counter[0], nvm.config + 52U);
        return kOk;
      }
      if (defects.update_extra_says_ok) return kOk;
      note("UpdateExtra decrement mode: refused");
      return kExec;
    }
    if (mode > 1U || value > 0xFFU) return kParse;
    // GUESS: only after the config lock; the command exists to change these bytes then.
    if (!config_locked()) return kExec;
    std::uint8_t* b = nvm.config + 84U + mode;
    if (*b != 0U) return kExec;  // only while it is still 0x00
    const std::uint8_t v = static_cast<std::uint8_t>(value);
    eeprom_write(b, &v, 1U);
    return kOk;
  }

  // ------------------------------------------------------------------ commands that are only refused
  std::uint8_t cmd_aes(std::uint8_t mode, std::uint16_t key_id, std::size_t n) {
    using namespace atecc_detail;
    if ((mode & 0x38U) != 0U) return kParse;
    if (n != ((mode & 0x07U) == 0x03U ? 32U : 16U)) return kParse;
    if ((nvm.config[13] & 0x01U) == 0U) return kExec;  // AES disabled
    if (key_id == 0xFFFFU) {
      note("AES with a TempKey key is not modelled: refused");
      return kExec;
    }
    if (key_id > 15U) return kParse;
    if (!config_locked() || is_private(key_id)) return kExec;
    // Counting first is the worse case for the host when the key type is wrong.
    const std::uint8_t st = charge_other(key_id);
    if (st != kOk) return st;
    if (((key_config(key_id) >> 2) & 0x07U) != 6U) {
      note("AES with slot %u, which is not KeyType 6", key_id);
      return kExec;
    }
    note("AES with an AES key is not modelled: refused");
    return kExec;
  }

  std::uint8_t cmd_derive_key(std::uint8_t mode, std::uint16_t target, std::size_t n) {
    using namespace atecc_detail;
    if ((mode & ~0x04U) != 0U || (n != 0U && n != 32U) || target > 15U) return kParse;
    if (!config_locked()) return kExec;
    if (defects.derive_key_parse) return kParse;
    // WriteConfig bit 13 (001x, 1x1x) allows DeriveKey; 0x8 and 0x4 do not.
    if (((slot_config(target) >> 12) & 0x02U) == 0U) {
      note("DeriveKey into slot %u: WriteConfig does not allow it", target);
      return kExec;
    }
    note("DeriveKey is not modelled: refused");
    return kExec;
  }

  // ECDH with the private key in TempKey and the result back into TempKey, for
  // the private key 1 only: then the result is the x of the point that was sent,
  // which is how a value of somebody's choice gets there.
  std::uint8_t cmd_ecdh(std::uint8_t mode, const std::uint8_t* d, std::size_t n) {
    using namespace atecc_detail;
    static constexpr std::uint8_t kFromAndToTempKey = 0x09U;
    if ((mode & 0xF0U) != 0U || n != 64U) return kParse;
    std::uint8_t one[32] = {};
    one[31] = 1U;
    if (!config_locked() || mode != kFromAndToTempKey || !tk_.valid || std::memcmp(tk_.value, one, 32U) != 0) {
      note("ECDH mode 0x%02X is not modelled for this key: refused", mode);
      return kExec;
    }
    tk_set(d, 32U, !ecdh_tempkey_random);
    return kOk;
  }

  std::uint8_t cmd_private_key(std::uint8_t op, std::uint16_t key_id) {
    using namespace atecc_detail;
    const unsigned slot = key_id & 0x0FU;
    if (!config_locked()) return kExec;
    // GenKey and PrivWrite only work on ECC private key slots (KeyType 4, Private).
    if (!is_private(slot) || ((key_config(slot) >> 2) & 0x07U) != 4U) {
      note("%s on slot %u, which is not an ECC private key slot", op == kOpGenKey ? "GenKey" : "PrivWrite", slot);
      return kExec;
    }
    note("ECC key generation and PrivWrite are not modelled: refused");
    return kExec;
  }
};

// II2c over one SimAtecc608 at address 0x60, with fault injection by transfer number.
class SimAteccBus final : public knd::drv::II2c {
 public:
  explicit SimAteccBus(SimAtecc608& chip) : chip_(chip) {}
  // The command in the transfer at the cut: not run / run / EEPROM half written.
  enum class Cut { kBefore, kAfter, kTorn };
  // Cut power at this transfer number (0-based count of write() calls that carry a command); -1 = never.
  long cut_at = -1;
  Cut cut_mode = Cut::kBefore;
  bool dead = false;       // after the cut every transfer NACKs until revive()
  void revive() {          // chip.power_cycle(), dead = false, cut_at = -1
    chip_.power_cycle();
    dead = false;
    cut_at = -1;
  }
  long commands = 0;       // command writes so far
  // Responses are numbered by the command write that produced them (the same
  // numbers as cut_at and `commands`).
  int corrupt_read_at = -1;   // flip a bit in the response with this number (bus noise), -1 = never
  int drop_read_at = -1;      // NACK all reads for this response number (lost answer; the command did run)
  std::uint64_t now_us = 0;   // sum of delays and transfer times

  // A write of 0x00 to address 0x00 is the wake pulse. Nothing answers at the
  // general call address, so it NACKs.
  [[nodiscard]] bool write(std::uint8_t addr, const std::uint8_t* data, std::size_t len) noexcept override {
    pass(len);
    if (dead) return false;
    if (addr == 0x00U && len >= 1U && data[0] == 0x00U) {
      const bool was_awake = chip_.awake();
      chip_.bus_low_pulse();
      if (!was_awake) response_ = -1;
      return false;
    }
    if (addr != chip_.i2c_address()) return false;
    if (len >= 1U && data[0] == 0x03U) {
      const long n = commands++;
      if (n == cut_at) {
        bool ok = false;
        switch (cut_mode) {
          case Cut::kBefore:
            break;
          case Cut::kAfter:
            ok = chip_.write(data, len);
            break;
          case Cut::kTorn:
            ok = chip_.write_torn(data, len);
            break;
        }
        chip_.power_cycle();
        dead = true;
        return ok;
      }
      const bool ok = chip_.write(data, len);
      if (ok) {
        response_ = n;
        corrupted_ = false;
      }
      return ok;
    }
    return chip_.write(data, len);
  }

  [[nodiscard]] bool read(std::uint8_t addr, std::uint8_t* out, std::size_t len) noexcept override {
    pass(len);
    if (dead || addr != chip_.i2c_address()) return false;
    if (response_ >= 0 && response_ == drop_read_at) return false;
    const std::size_t pos = chip_.response_position();
    const std::size_t total = chip_.response_length();
    if (!chip_.read(out, len)) return false;
    if (response_ >= 0 && response_ == corrupt_read_at && !corrupted_ && total >= 4U) {
      // One flipped bit in the last byte before the CRC, once: a re-read is clean.
      const std::size_t victim = total - 3U;
      if (victim >= pos && victim < pos + len) {
        out[victim - pos] = static_cast<std::uint8_t>(out[victim - pos] ^ 0x01U);
        corrupted_ = true;
      }
    }
    return true;
  }

  [[nodiscard]] bool write_read(std::uint8_t addr, const std::uint8_t* wdata, std::size_t wlen, std::uint8_t* out,
                                std::size_t rlen) noexcept override {
    if (!write(addr, wdata, wlen)) return false;
    return read(addr, out, rlen);
  }

  void delay_us(std::uint32_t us) noexcept override {
    now_us += us;
    chip_.advance_us(us);
  }

 private:
  // 100 kHz: 9 clocks per byte plus the address byte.
  void pass(std::size_t bytes) {
    const std::uint32_t us = static_cast<std::uint32_t>((bytes + 1U) * 90U);
    now_us += us;
    chip_.advance_us(us);
  }

  SimAtecc608& chip_;
  long response_ = -1;
  bool corrupted_ = false;
};

// A chip as it leaves bring-up E4: planned config, both zones locked, slot 2 = `bind_secret`, slot 3 = match 32,
// slots 1, 4, 5 and 7 = the factory key, counter 0 = 0. The planned config bytes are written out again here as plain numbers.
inline void sim_provision(SimAtecc608& chip, const std::uint8_t bind_secret[32]) {
  using atecc_detail::put_le16;
  std::uint8_t* c = chip.nvm.config;
  for (unsigned s = 0; s < 16U; ++s) {
    put_le16(c + 20U + 2U * s, 0x8F8FU);  // secret, never writable
    put_le16(c + 96U + 2U * s, 0x001CU);  // KeyType 7 (SHA key or data)
  }
  put_le16(c + 20U + 2U * 2U, 0x8FAFU);   // slot 2: HMAC key, LimitedUse, never writable
  put_le16(c + 20U + 2U * 3U, 0x470FU);   // slot 3: match value, clear read, encrypted write under slot 7
  put_le16(c + 20U + 2U * 4U, 0x419FU);   // slot 4: owner key, secret, NoMac, encrypted write under slot 1
  put_le16(c + 20U + 2U * 5U, 0x479FU);   // slot 5: owner key again, NoMac, encrypted write under slot 7
  put_le16(c + 96U + 2U * 4U, 0x005CU);   // slots 4 and 5: ReqRandom
  put_le16(c + 96U + 2U * 5U, 0x005CU);
  put_le16(c + 96U + 2U * 7U, 0x04DCU);   // slot 7: write key, ReqRandom, ReqAuth with slot 4
  put_le16(c + 96U + 2U * 1U, 0x05DCU);   // slot 1: write key, ReqRandom, ReqAuth with slot 5
  c[72] = 0xF0U;                          // KdfIvLoc: special HKDF rule off
  c[18] = 0x31U;                          // CountMatch on, match slot 3
  put_le16(c + 90, 0x6802U);              // ChipOptions: IO protection key slot 6, KDF output stays in the chip
  std::uint8_t sn[9];
  chip.serial_number(sn);
  // Unused slots and slot 6 (IO key) hold bytes nobody knows.
  for (unsigned s = 0; s < 16U; ++s) {
    for (std::size_t i = 0; i < sizeof(chip.nvm.data[s]); i += 32U) {
      std::uint8_t in[19] = {'s', 'i', 'm', '-', 'p', 'r', 'o', 'v', static_cast<std::uint8_t>(s),
                             static_cast<std::uint8_t>(i >> 5)};
      std::memcpy(in + 10, sn, 9U);
      std::uint8_t r[32];
      knd::crypto::sha256(in, sizeof(in), r);
      std::memcpy(chip.nvm.data[s] + i, r, 32U);
    }
  }
  std::memset(chip.nvm.data[2], 0, 36U);
  std::memcpy(chip.nvm.data[2], bind_secret, 32U);
  std::memset(chip.nvm.data[3], 0, 36U);
  atecc_detail::put_le32(chip.nvm.data[3], 32U);
  atecc_detail::put_le32(chip.nvm.data[3] + 4, 32U);
  // Factory key: SHA256("KND-ATECC-FACTORY-v1" || SN[0..8]), no terminator.
  static constexpr char kLabel[] = "KND-ATECC-FACTORY-v1";
  std::uint8_t fin[sizeof(kLabel) - 1U + 9U];
  std::memcpy(fin, kLabel, sizeof(kLabel) - 1U);
  std::memcpy(fin + sizeof(kLabel) - 1U, sn, 9U);
  for (const unsigned s : {1U, 4U, 5U, 7U}) {
    std::memset(chip.nvm.data[s], 0, 36U);
    knd::crypto::sha256(fin, sizeof(fin), chip.nvm.data[s]);
  }
  std::memset(chip.nvm.otp, 0, sizeof(chip.nvm.otp));
  chip.nvm.counter[0] = 0U;
  chip.nvm.counter[1] = 0U;
  atecc_detail::counter_encode(0U, c + 52);
  atecc_detail::counter_encode(0U, c + 60);
  c[86] = 0x00U;  // LockValue: data and OTP locked
  c[87] = 0x00U;  // LockConfig: config locked
  chip.power_cycle();
}

}  // namespace sim
