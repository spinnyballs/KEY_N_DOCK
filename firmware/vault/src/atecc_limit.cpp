#include "knd/vault/atecc_limit.hpp"

#include <cstring>

#include "knd/drivers/atecc608_plan.hpp"
#include "knd/vault/crypto.hpp"

namespace knd::vault {
namespace {
using drv::Atecc608;
using hal::SeStatus;
namespace plan = drv::atecc_plan;

// Everything here except bind() starts from what the chip says and may run
// again from the top, so bus trouble costs one more round instead of an error.
constexpr unsigned kRounds = 2U;
// One increment takes up to 25 ms and the watchdog 0.7 s at worst.
constexpr unsigned kIncrementsPerWake = 8U;
// Lost increment answers raise_count() works around before it gives up.
constexpr unsigned kMaxLostAnswers = 4U;
// settle(): a refill that lost power leaves at most kMatchStep - 1 counts too
// many. More than twice a step was never written by this firmware.
constexpr std::uint32_t kSettleMax = 64U;

constexpr char kFactoryLabel[] = "KND-ATECC-FACTORY-v1";
constexpr char kOwnerLabel[] = "KND-ATECC-OWNER-v1";
constexpr char kBindLabel[] = "KND-BIND-v1";
constexpr std::size_t kSnBytes = 9U;

// Write parameter 1 for 32 encrypted bytes with a MAC. The MAC covers it.
constexpr std::uint8_t kEncryptedWrite = Atecc608::kZoneData | Atecc608::kZone32 | Atecc608::kZoneEncrypted;

template <std::size_t N>
const std::uint8_t* label_bytes(const char (&s)[N]) noexcept {
  return reinterpret_cast<const std::uint8_t*>(s);
}

std::uint32_t load_le32(const std::uint8_t* b) noexcept {
  return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) |
         (static_cast<std::uint32_t>(b[2]) << 16) | (static_cast<std::uint32_t>(b[3]) << 24);
}

// open() costs no try, so one disturbed wake-up is worth a second go.
bool open_chip(Atecc608& se) noexcept { return se.open() || se.open(); }

// Did the chip itself turn a command down? 0xFF (the command arrived damaged),
// 0xEE (watchdog) and 0x11 (it had just woken up) say nothing about the key,
// and a self-test or RNG failure means a broken chip, not another owner.
bool is_refusal(std::uint8_t status) noexcept {
  return status == Atecc608::kStatusExecution || status == Atecc608::kStatusMiscompare ||
         status == Atecc608::kStatusParse;
}

// Counter 0 and the block that holds the match value.
bool read_state(Atecc608& se, std::uint32_t& count, std::uint8_t block[32]) noexcept {
  return se.counter_read(0U, count) && count <= Atecc608::kCounterMax && se.read_data32(plan::kSlotMatch, 0U, block);
}

// opcode/param1/param2, SN[8], SN[0:1], 25 zeros: the middle of every hash the
// chip makes over a GenDig or a Write (atcah_gen_dig, atcah_write_auth_mac).
void hash_command(crypto::Sha256& h, std::uint8_t op, std::uint8_t p1, std::uint16_t p2,
                  const std::uint8_t sn[kSnBytes]) noexcept {
  std::uint8_t b[4U + 3U + 25U] = {};
  b[0] = op;
  b[1] = p1;
  b[2] = static_cast<std::uint8_t>(p2);
  b[3] = static_cast<std::uint8_t>(p2 >> 8);
  b[4] = sn[8];
  b[5] = sn[0];
  b[6] = sn[1];
  h.update(b, sizeof(b));
}

// TempKey after a Nonce in random mode (atcah_nonce).
void nonce_temp_key(const std::uint8_t rand_out[32], const std::uint8_t num_in[20], std::uint8_t out[32]) noexcept {
  const std::uint8_t tail[3] = {Atecc608::kOpNonce, 0x00U, 0x00U};  // opcode, mode, zero
  crypto::Sha256 h;
  h.init();
  h.update(rand_out, 32U);
  h.update(num_in, 20U);
  h.update(tail, sizeof(tail));
  h.final(out);
}
}  // namespace

// ------------------------------------------------------------------ pure helpers
void AteccLimit::encode_match(std::uint32_t match, std::uint8_t block[32]) noexcept {
  for (std::size_t i = 0; i < 32U; ++i) {
    block[i] = i < 8U ? static_cast<std::uint8_t>(match >> (8U * (i % 4U))) : std::uint8_t{0};
  }
}

bool AteccLimit::decode_match(const std::uint8_t block[32], std::uint32_t& match) noexcept {
  const std::uint32_t v = load_le32(block);
  if (v != load_le32(block + 4) || v % kMatchStep != 0U) return false;
  match = v;
  return true;
}

void AteccLimit::owner_key(const std::uint8_t* root, const std::uint8_t sn[9], std::uint8_t key[32]) noexcept {
  if (root == nullptr) {
    crypto::Sha256 h;
    h.init();
    h.update(label_bytes(kFactoryLabel), sizeof(kFactoryLabel) - 1U);
    h.update(sn, kSnBytes);
    h.final(key);
    return;
  }
  crypto::HmacSha256 h;
  h.init(root, 32U);
  h.update(label_bytes(kOwnerLabel), sizeof(kOwnerLabel) - 1U);
  h.update(sn, kSnBytes);
  h.final(key);
}

void AteccLimit::owner_proof(const std::uint8_t rand_out[32], const std::uint8_t num_in[20],
                             const std::uint8_t key[32], const std::uint8_t sn[9],
                             std::uint8_t response[32]) noexcept {
  std::uint8_t temp_key[32];
  nonce_temp_key(rand_out, num_in, temp_key);
  // Key and TempKey, then OtherData[0:3], 8 zeros, OtherData[4:6], SN[8],
  // OtherData[7:10], SN[0:1], OtherData[11:12]. All of OtherData is zero.
  std::uint8_t b[24] = {};
  b[15] = sn[8];
  b[20] = sn[0];
  b[21] = sn[1];
  crypto::Sha256 h;
  h.init();
  h.update(key, 32U);
  h.update(temp_key, sizeof(temp_key));
  h.update(b, sizeof(b));
  h.final(response);
  crypto::wipe(temp_key, sizeof(temp_key));
}

void AteccLimit::session_key(const std::uint8_t rand_out[32], const std::uint8_t num_in[20], std::uint8_t key_slot,
                             const std::uint8_t key[32], const std::uint8_t sn[9],
                             std::uint8_t temp_key[32]) noexcept {
  nonce_temp_key(rand_out, num_in, temp_key);
  crypto::Sha256 h;
  h.init();
  h.update(key, 32U);
  hash_command(h, Atecc608::kOpGenDig, Atecc608::kZoneData, key_slot, sn);
  h.update(temp_key, 32U);
  h.final(temp_key);
}

void AteccLimit::seal_write(const std::uint8_t temp_key[32], std::uint8_t param1, std::uint16_t address,
                            const std::uint8_t sn[9], const std::uint8_t plain[32], std::uint8_t cipher[32],
                            std::uint8_t mac[32]) noexcept {
  crypto::Sha256 h;
  h.init();
  h.update(temp_key, 32U);
  hash_command(h, Atecc608::kOpWrite, param1, address, sn);
  h.update(plain, 32U);
  h.final(mac);
  for (std::size_t i = 0; i < 32U; ++i) cipher[i] = static_cast<std::uint8_t>(plain[i] ^ temp_key[i]);
}

void AteccLimit::bind_message(const std::uint8_t in[32], std::uint8_t msg[kBindMessageBytes]) noexcept {
  std::memset(msg, 0, kBindMessageBytes);
  std::memcpy(msg, kBindLabel, sizeof(kBindLabel) - 1U);
  std::memcpy(msg + kBindMessageBytes - 32U, in, 32U);
}

// ------------------------------------------------------------------ chip sequences
SeStatus AteccLimit::write_owned(std::uint8_t slot, const std::uint8_t plain[32], const std::uint8_t key[32],
                                 const std::uint8_t sn[9]) noexcept {
  // Our share of the nonces. It may be constant, as in cryptoauthlib's
  // ATCA_USE_CONSTANT_HOST_NONCE: the chip's random number keeps a recorded
  // proof or write from working twice, and that is all this exchange needs.
  static constexpr std::uint8_t kNumIn[20] = {};
  const bool second = slot == plan::kSlotOwner;
  const std::uint8_t owner = second ? plan::kSlotOwner2 : plan::kSlotOwner;
  const std::uint8_t writer = second ? plan::kSlotWriter2 : plan::kSlotWriter;
  std::uint8_t rand_out[32], response[32];

  // From the first Nonce to the Write in one watchdog period: proof and session
  // key are lost when the chip falls asleep. 150 ms at most, so refresh() first
  // and then no pause.
  if (!se_.refresh() || !se_.nonce_random(kNumIn, rand_out)) return SeStatus::kNoAnswer;
  owner_proof(rand_out, kNumIn, key, sn, response);
  if (!se_.check_mac(owner, response)) {
    return is_refusal(se_.last_status()) ? SeStatus::kRefused : SeStatus::kNoAnswer;
  }

  // The key matched. From here on a refusal says nothing about the owner.
  if (!se_.nonce_random(kNumIn, rand_out) || !se_.gendig_data(writer)) return SeStatus::kNoAnswer;
  const std::uint16_t address = Atecc608::data_address(slot, 0U);
  std::uint8_t write_key[32], temp_key[32], cipher[32], mac[32];
  owner_key(nullptr, sn, write_key);
  session_key(rand_out, kNumIn, writer, write_key, sn, temp_key);
  seal_write(temp_key, kEncryptedWrite, address, sn, plain, cipher, mac);
  // Nothing to wipe: the write key is public, so all of this can be worked out
  // from what crosses the bus.
  return se_.write_zone(Atecc608::kZoneData, address, cipher, 32U, mac) ? SeStatus::kOk : SeStatus::kNoAnswer;
}

SeStatus AteccLimit::write_key(std::uint8_t slot, const std::uint8_t* to, const std::uint8_t* from) noexcept {
  std::uint8_t sn[kSnBytes], from_key[32], to_key[32];
  SeStatus st = SeStatus::kNoAnswer;
  for (unsigned round = 0; round < kRounds && st == SeStatus::kNoAnswer; ++round) {
    if (!se_.open() || !se_.serial_number(sn)) continue;
    owner_key(from, sn, from_key);
    owner_key(to, sn, to_key);
    st = write_owned(slot, to_key, from_key, sn);
  }
  (void)se_.sleep();
  crypto::wipe(from_key, sizeof(from_key));
  crypto::wipe(to_key, sizeof(to_key));
  return st;
}

SeStatus AteccLimit::raise_count(std::uint32_t count, std::uint32_t target) noexcept {
  unsigned until_refresh = 0;
  unsigned lost = 0;
  while (count < target) {
    if (until_refresh == 0U) {
      if (!se_.refresh() && !open_chip(se_)) return SeStatus::kNoAnswer;
      until_refresh = kIncrementsPerWake;
    }
    --until_refresh;
    std::uint32_t now = 0;
    if (se_.counter_increment(0U, now)) {
      if (now <= count) return SeStatus::kNoAnswer;  // not what a counter does: don't loop on it
    } else {
      if (is_refusal(se_.last_status())) return SeStatus::kNoAnswer;  // below the match it has no reason to
      // The answer got lost; the chip may have counted or not. Ask it.
      if (++lost > kMaxLostAnswers || !open_chip(se_) || !se_.counter_read(0U, now) || now < count) {
        return SeStatus::kNoAnswer;
      }
      until_refresh = kIncrementsPerWake;
    }
    count = now;
  }
  return count == target ? SeStatus::kOk : SeStatus::kNoAnswer;
}

// ------------------------------------------------------------------ IHardwareBinder
bool AteccLimit::bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept {
  // Only the wake-up may be repeated. The HMAC start costs a try, so there is
  // exactly one, whatever happens to its answer.
  std::uint8_t msg[kBindMessageBytes];
  bind_message(in, msg);
  const bool ok = open_chip(se_) && se_.hmac(plan::kSlotBind, msg, sizeof(msg), out);
  (void)se_.sleep();
  crypto::wipe(msg, sizeof(msg));
  if (!ok) crypto::wipe(out, 32U);
  return ok;
}

bool AteccLimit::tries_left(std::uint32_t& n) noexcept {
  n = 0;
  std::uint32_t count = 0, match = 0;
  std::uint8_t block[32];
  bool ok = false;
  for (unsigned round = 0; round < kRounds && !ok; ++round) ok = se_.open() && read_state(se_, count, block);
  (void)se_.sleep();
  if (ok && decode_match(block, match) && match > count) n = (match - count) / kCountsPerTry;
  return ok;
}

SeStatus AteccLimit::settle() noexcept {
  SeStatus st = SeStatus::kNoAnswer;
  for (unsigned round = 0; round < kRounds && st == SeStatus::kNoAnswer; ++round) {
    std::uint32_t count = 0, match = 0;
    std::uint8_t block[32];
    if (!se_.open() || !read_state(se_, count, block)) continue;
    if (!decode_match(block, match)) {
      st = SeStatus::kNotConfigured;  // damaged: only the owner can write it again
    } else if (match <= count + kWindowCounts) {
      st = SeStatus::kOk;
    } else if (match - count - kWindowCounts > kSettleMax) {
      st = SeStatus::kNotConfigured;
    } else {
      st = raise_count(count, match - kWindowCounts);
    }
  }
  (void)se_.sleep();
  return st;
}

SeStatus AteccLimit::check_setup() noexcept {
  std::uint8_t cfg[plan::kConfigBytes];
  bool ok = false;
  for (unsigned round = 0; round < kRounds && !ok; ++round) ok = se_.open() && se_.read_config(cfg);
  (void)se_.sleep();
  if (!ok) return SeStatus::kNoAnswer;
  const bool as_planned = plan::first_difference(cfg) == -1 && cfg[plan::kOffLockConfig] == plan::kLocked &&
                          cfg[plan::kOffLockValue] == plan::kLocked;
  return as_planned ? SeStatus::kOk : SeStatus::kNotConfigured;
}

bool AteccLimit::serial_number(std::uint8_t sn[9]) noexcept {
  bool ok = false;
  for (unsigned round = 0; round < kRounds && !ok; ++round) ok = se_.open() && se_.serial_number(sn);
  (void)se_.sleep();
  return ok;
}

SeStatus AteccLimit::refill(const std::uint8_t* root) noexcept {
  std::uint8_t key[32];
  SeStatus st = SeStatus::kNoAnswer;
  for (unsigned round = 0; round < kRounds && st == SeStatus::kNoAnswer; ++round) {
    std::uint8_t sn[kSnBytes], block[32];
    std::uint32_t count = 0, again = 0;
    if (!se_.open() || !se_.serial_number(sn)) continue;
    // Read twice: a wrong count would become a match value far too high.
    if (!se_.counter_read(0U, count) || !se_.counter_read(0U, again) || count != again) continue;
    if (count > Atecc608::kCounterMax) continue;
    const std::uint32_t match = next_match(count);
    if (match > kMatchMax) {
      st = SeStatus::kWornOut;
      break;
    }
    // Match first: the chip does not count past the old one. Losing power from
    // here on leaves too many tries, which settle() takes away, never too few.
    owner_key(root, sn, key);
    encode_match(match, block);
    st = write_owned(plan::kSlotMatch, block, key, sn);
    if (st == SeStatus::kOk) st = raise_count(count, match - kWindowCounts);
    if (st != SeStatus::kOk) continue;
    std::uint32_t stored = 0;
    if (!read_state(se_, count, block) || !decode_match(block, stored) || stored != match ||
        count != match - kWindowCounts) {
      st = SeStatus::kNoAnswer;
    }
  }
  (void)se_.sleep();
  crypto::wipe(key, sizeof(key));
  return st;
}

SeStatus AteccLimit::adopt(const std::uint8_t root[32]) noexcept {
  // Slot 5 may have the key already, from a hand-over that was cut short.
  SeStatus st = write_key(plan::kSlotOwner, root, root);
  if (st == SeStatus::kRefused) {
    // Ask first whether the factory key fits: the new key can be read on the
    // bus as it goes in, so not for a chip that then turns out to be taken.
    st = refill(nullptr);
    if (st == SeStatus::kOk) st = write_key(plan::kSlotOwner2, root, nullptr);
    if (st == SeStatus::kOk) st = write_key(plan::kSlotOwner, root, root);
  }
  return st == SeStatus::kOk ? refill(root) : st;
}

SeStatus AteccLimit::release(const std::uint8_t root[32]) noexcept {
  // A refusal isn't the end: slot 4 may have the factory key already.
  SeStatus st = write_key(plan::kSlotOwner, nullptr, root);
  if (st == SeStatus::kOk || st == SeStatus::kRefused) st = write_key(plan::kSlotOwner2, nullptr, nullptr);
  return st == SeStatus::kOk ? refill(nullptr) : st;
}

}  // namespace knd::vault
