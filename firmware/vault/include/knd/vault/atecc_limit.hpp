#pragma once
// The ATECC608B as the Key's IHardwareBinder: HMAC with the secret in slot 2,
// where the chip itself counts every use and stops at the match value.
// Protocol and reasons: docs/security/atecc_try_limit.md. Slot plan:
// knd/drivers/atecc608_plan.hpp.
//
//   count  Counter 0. Goes up by itself on every use of slot 2.
//   match  Slot 3. Slot 2 works while count < match. A multiple of 32 (chip
//          rule), so an exact window needs both: match first, then raise the
//          count to match - 10 (the chip won't count past the match).
//   K_cm   Slots 4 and 5, the same key twice.
//            factory: SHA256("KND-ATECC-FACTORY-v1" || serial)   (public)
//            owned:   HMAC(root, "KND-ATECC-OWNER-v1" || serial)
//          `root` comes from the 24 words (VaultSession::derive_owner_root).
//          Slot 4 authorises writes to slots 3 and 5, slot 5 writes to slot 4.
//          The owner is whoever's key is in slot 4.
//
// Every write has two steps: a CheckMac that proves K_cm, which opens a write
// key for one use, then the encrypted write under that key. The write keys
// (slots 7 and 1) are the public factory key for good.
//
// A hand-over writes one key slot at a time, authorised by the other one, and
// never the one that authorises the next step last: adopt() writes slot 5,
// then 4; release() slot 4, then 5. So a write that loses power half way (a
// key nobody knows) can always be repeated, and slot 4 holds an owner's key
// only if slot 5 does too: no factory key is left behind as a back door.
//
// All methods leave the chip asleep.

#include <cstddef>
#include <cstdint>

#include "knd/drivers/atecc608.hpp"
#include "knd/vault/hal.hpp"

namespace knd::vault {

class AteccLimit final : public hal::IHardwareBinder {
 public:
  // Counts one HMAC costs. ASSUMPTION: one, at HMAC start (all sources say
  // so, none shows it for HMAC on a 608B). Bring-up E4 step P1 measures it. If
  // it is 2: change it here and in the bench tests P1 and P2 (atecc_setup.cpp).
  static constexpr std::uint32_t kCountsPerTry = 1U;
  static constexpr std::uint32_t kWindowCounts = hal::kSeTryWindow * kCountsPerTry;
  static constexpr std::uint32_t kMatchStep = 32U;
  static constexpr std::uint32_t kMatchMax = 2097120U;  // highest multiple of 32 the counter can reach
  static_assert(kWindowCounts < kMatchStep, "refill() relies on a window smaller than one match step");

  explicit AteccLimit(drv::Atecc608& se) noexcept : se_(se) {}

  bool bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept override;
  bool tries_left(std::uint32_t& n) noexcept override;
  hal::SeStatus settle() noexcept override;
  hal::SeStatus check_setup() noexcept override;
  bool serial_number(std::uint8_t sn[9]) noexcept override;
  hal::SeStatus refill(const std::uint8_t* root) noexcept override;
  hal::SeStatus adopt(const std::uint8_t root[32]) noexcept override;
  hal::SeStatus release(const std::uint8_t root[32]) noexcept override;

  // ---- pure helpers, shared with the bring-up image and the tests
  // What bind() has slot 2 hash: a label padded with zeros to 192 B, then the
  // 32 B input. The length is the point. KDF is a second command that can use
  // slot 2 as an HMAC key, maybe without counting, but on 128 B at most; so it
  // can't produce this value.
  static constexpr std::size_t kBindMessageBytes = 224U;
  static void bind_message(const std::uint8_t in[32], std::uint8_t msg[kBindMessageBytes]) noexcept;
  // Smallest multiple of 32 that leaves at least kWindowCounts.
  static constexpr std::uint32_t next_match(std::uint32_t count) noexcept {
    return (count + kWindowCounts + kMatchStep - 1U) & ~(kMatchStep - 1U);
  }
  static void encode_match(std::uint32_t match, std::uint8_t block[32]) noexcept;
  // false: the two copies differ or the value is not a multiple of 32.
  static bool decode_match(const std::uint8_t block[32], std::uint32_t& match) noexcept;
  // root == nullptr: the factory key.
  static void owner_key(const std::uint8_t* root, const std::uint8_t sn[9], std::uint8_t key[32]) noexcept;
  // Host side of an owner's write: the proof (cryptoauthlib atcah_nonce,
  // atcah_check_mac with mode 0x01), then the encrypted write (atcah_nonce,
  // atcah_gen_dig, atcah_write_auth_mac).
  static void owner_proof(const std::uint8_t rand_out[32], const std::uint8_t num_in[20], const std::uint8_t key[32],
                          const std::uint8_t sn[9], std::uint8_t response[32]) noexcept;
  static void session_key(const std::uint8_t rand_out[32], const std::uint8_t num_in[20], std::uint8_t key_slot,
                          const std::uint8_t key[32], const std::uint8_t sn[9], std::uint8_t temp_key[32]) noexcept;
  static void seal_write(const std::uint8_t temp_key[32], std::uint8_t param1, std::uint16_t address,
                         const std::uint8_t sn[9], const std::uint8_t plain[32], std::uint8_t cipher[32],
                         std::uint8_t mac[32]) noexcept;

 private:
  // Writes block 0 of `slot` (3, 4 or 5). `key` is the owner key in the slot
  // that authorises it. kRefused: it isn't. Chip awake.
  hal::SeStatus write_owned(std::uint8_t slot, const std::uint8_t plain[32], const std::uint8_t key[32],
                            const std::uint8_t sn[9]) noexcept;
  // Puts the owner key of `to` into `slot` (4 or 5), authorised by the other
  // one, which must hold that of `from`. Repeating it does no harm.
  hal::SeStatus write_key(std::uint8_t slot, const std::uint8_t* to, const std::uint8_t* from) noexcept;
  // Raises the count to `target`, restarting the watchdog on the way.
  hal::SeStatus raise_count(std::uint32_t count, std::uint32_t target) noexcept;

  drv::Atecc608& se_;
};

}  // namespace knd::vault
