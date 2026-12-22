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
//   K_cm   Slot 4. Authorises writes to slots 3 and 4.
//            factory: SHA256("KND-ATECC-FACTORY-v1" || serial)   (public)
//            owned:   HMAC(root, "KND-ATECC-OWNER-v1" || serial)
//          `root` comes from the 24 words (VaultSession::derive_owner_root).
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
  // so, none shows it for HMAC on a 608B). Bring-up E4 step P1 measures it;
  // if it is 2, change it here and nowhere else.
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
  hal::SeStatus refill(const std::uint8_t* root) noexcept override;
  hal::SeStatus adopt(const std::uint8_t root[32]) noexcept override;
  hal::SeStatus release(const std::uint8_t root[32]) noexcept override;

  // ---- pure helpers, shared with the bring-up image and the tests
  // Smallest multiple of 32 that leaves at least kWindowCounts.
  static constexpr std::uint32_t next_match(std::uint32_t count) noexcept {
    return (count + kWindowCounts + kMatchStep - 1U) & ~(kMatchStep - 1U);
  }
  static void encode_match(std::uint32_t match, std::uint8_t block[32]) noexcept;
  // false: the two copies differ or the value is not a multiple of 32.
  static bool decode_match(const std::uint8_t block[32], std::uint32_t& match) noexcept;
  // root == nullptr: the factory key.
  static void owner_key(const std::uint8_t* root, const std::uint8_t sn[9], std::uint8_t key[32]) noexcept;
  // Host side of the encrypted write (cryptoauthlib atcah_nonce,
  // atcah_gen_dig, atcah_write_auth_mac).
  static void session_key(const std::uint8_t rand_out[32], const std::uint8_t num_in[20], std::uint8_t key_slot,
                          const std::uint8_t key[32], const std::uint8_t sn[9], std::uint8_t temp_key[32]) noexcept;
  static void seal_write(const std::uint8_t temp_key[32], std::uint8_t param1, std::uint16_t address,
                         const std::uint8_t sn[9], const std::uint8_t plain[32], std::uint8_t cipher[32],
                         std::uint8_t mac[32]) noexcept;

 private:
  // One encrypted write to block 0 of `slot`, authorised by `key` (slot 4).
  hal::SeStatus write_owned(std::uint8_t slot, const std::uint8_t plain[32], const std::uint8_t key[32],
                            const std::uint8_t sn[9]) noexcept;
  hal::SeStatus change_owner(const std::uint8_t* from, const std::uint8_t* to) noexcept;
  // Raises the count to `target`, restarting the watchdog on the way.
  hal::SeStatus raise_count(std::uint32_t count, std::uint32_t target) noexcept;

  drv::Atecc608& se_;
};

}  // namespace knd::vault
