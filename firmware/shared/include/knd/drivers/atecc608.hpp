#pragma once
// Microchip ATECC608B secure element (Key U12, I2C1 addr 0x60).
//
// Security D5 (reopened 2026-12-13): the chip binds the PIN key (HMAC with a
// secret slot) and counts the tries itself (Counter 0 + CountMatch). This
// driver has the I2C framing (wake / idle / sleep, count + CRC-16 packets,
// busy polling) and one method per chip command. The try-limit protocol that
// uses them is knd/vault/atecc_limit.hpp; the slot plan is atecc608_plan.hpp.
//
// lock_zone() is permanent per chip. Only the bring-up firmware built with
// KND_ATECC_LOCK calls it (bring-up E4, decision R2); the product image must
// never do so.
//
// Protocol constants follow Microchip cryptoauthlib (calib_command.h,
// calib_sha.c, calib_write.c, calib_counter.c). UNTESTED ON SILICON (#6 E1..E4).

#include <cstddef>
#include <cstdint>

#include "knd/drivers/bus.hpp"

namespace knd::drv {

class Atecc608 {
 public:
  static constexpr std::uint8_t kAddr = 0x60U;

  // Word address (first byte of every write).
  static constexpr std::uint8_t kWordReset = 0x00U;
  static constexpr std::uint8_t kWordSleep = 0x01U;
  static constexpr std::uint8_t kWordIdle = 0x02U;
  static constexpr std::uint8_t kWordCommand = 0x03U;

  // Op-codes.
  static constexpr std::uint8_t kOpRead = 0x02U;
  static constexpr std::uint8_t kOpMac = 0x08U;
  static constexpr std::uint8_t kOpWrite = 0x12U;
  static constexpr std::uint8_t kOpGenDig = 0x15U;
  static constexpr std::uint8_t kOpNonce = 0x16U;
  static constexpr std::uint8_t kOpLock = 0x17U;
  static constexpr std::uint8_t kOpRandom = 0x1BU;
  static constexpr std::uint8_t kOpUpdateExtra = 0x20U;
  static constexpr std::uint8_t kOpCounter = 0x24U;
  static constexpr std::uint8_t kOpCheckMac = 0x28U;
  static constexpr std::uint8_t kOpInfo = 0x30U;
  static constexpr std::uint8_t kOpSha = 0x47U;
  static constexpr std::uint8_t kOpKdf = 0x56U;

  // SHA modes (ATECC608).
  static constexpr std::uint8_t kShaUpdate = 0x01U;  // param2 = length, whole 64 B blocks
  static constexpr std::uint8_t kShaHmacStart = 0x04U;
  static constexpr std::uint8_t kShaHmacEnd608 = 0x02U;
  static constexpr std::uint8_t kShaTargetOutOnly = 0xC0U;

  static constexpr std::uint8_t kZoneConfig = 0x00U;
  static constexpr std::uint8_t kZoneOtp = 0x01U;
  static constexpr std::uint8_t kZoneData = 0x02U;
  static constexpr std::uint8_t kZoneEncrypted = 0x40U;  // Write: data is encrypted, a MAC follows
  static constexpr std::uint8_t kZone32 = 0x80U;

  static constexpr std::uint32_t kCounterMax = 2097151U;

  // Status byte in a 4-byte response.
  static constexpr std::uint8_t kStatusOk = 0x00U;
  static constexpr std::uint8_t kStatusMiscompare = 0x01U;  // CheckMac: wrong key
  static constexpr std::uint8_t kStatusParse = 0x03U;
  static constexpr std::uint8_t kStatusExecution = 0x0FU;   // refused in this state (also: use limit reached)
  static constexpr std::uint8_t kStatusWatchdog = 0xEEU;    // about to fall asleep: idle, wake, start again
  static constexpr std::uint8_t kStatusCrc = 0xFFU;
  static constexpr std::uint8_t kStatusNone = 0xFEU;        // not a chip value: no valid answer came back
  static constexpr std::uint8_t kStatusAfterWake = 0x11U;

  static constexpr std::size_t kCheckMacBytes = 32U + 32U + 13U;  // challenge, response, OtherData
  static constexpr std::size_t kMaxPacket = 7U + kCheckMacBytes;
  static constexpr std::size_t kMaxResponse = 3U + 64U;

  explicit Atecc608(II2c& bus) noexcept : bus_(bus) {}

  // SDA low >= 60 us (a 0x00 byte to address 0 at 100 kHz), wait tWHI, then
  // check the 0x11 "after wake" response.
  [[nodiscard]] bool wake() noexcept;
  [[nodiscard]] bool idle() noexcept;   // keeps TempKey, low power
  [[nodiscard]] bool sleep() noexcept;  // lowest power, clears TempKey

  [[nodiscard]] bool info(std::uint8_t revision[4]) noexcept;
  // Before the config zone is locked this returns a fixed test pattern
  // (FF FF 00 00 FF FF ...); callers must not use it as entropy.
  [[nodiscard]] bool random(std::uint8_t out[32]) noexcept;
  [[nodiscard]] bool read_config32(std::uint8_t block, std::uint8_t out[32]) noexcept;
  [[nodiscard]] bool serial_number(std::uint8_t sn[9]) noexcept;
  // HMAC-SHA256(key = slot `slot`, message = msg[0..len)). One start, one
  // update per whole 64 B, one finalize with the 0 to 63 bytes left. All of it
  // must fit into one watchdog period (0.7 s): len <= kMaxHmacBytes.
  static constexpr std::size_t kMaxHmacBytes = 256U;
  [[nodiscard]] bool hmac(std::uint8_t slot, const std::uint8_t* msg, std::size_t len,
                          std::uint8_t out[32]) noexcept;

  // Wakes the chip for a sequence of commands, with a full watchdog period
  // ahead (0.7 s at least). Also works when the chip is already awake (an OLED
  // frame on the shared bus can wake it), has an old answer in its buffer, or
  // is still busy with a command from before a reset of the STM32. Takes about
  // 90 ms to give up when there is no chip.
  [[nodiscard]] bool open() noexcept;
  // idle() + wake(): restarts the watchdog, keeps TempKey and the SHA context.
  [[nodiscard]] bool refresh() noexcept;

  // Counter 0 or 1. On false see last_status(): kStatusExecution = the chip
  // refused (for Counter 0: at the match value).
  [[nodiscard]] bool counter_read(std::uint8_t id, std::uint32_t& value) noexcept;
  [[nodiscard]] bool counter_increment(std::uint8_t id, std::uint32_t& value) noexcept;

  // Nonce, random mode 0x00: TempKey = SHA256(rand_out | num_in | 16 00 00).
  [[nodiscard]] bool nonce_random(const std::uint8_t num_in[20], std::uint8_t rand_out[32]) noexcept;
  // GenDig over the key in a data slot (no OtherData: see calib_gendig.c).
  [[nodiscard]] bool gendig_data(std::uint8_t slot) noexcept;

  // CheckMac, mode 0x01: is `response` the hash of the key in `slot` and of the
  // random TempKey (nonce_random() just before)? OtherData is all zero. If so,
  // the slots that name this one as AuthKey may be used once. False with
  // kStatusMiscompare: another key. Uses up TempKey.
  [[nodiscard]] bool check_mac(std::uint8_t slot, const std::uint8_t response[32]) noexcept;

  // 32-byte clear read of a data slot (IsSecret = 0, data zone locked).
  [[nodiscard]] bool read_data32(std::uint8_t slot, std::uint8_t block, std::uint8_t out[32]) noexcept;
  // The whole 128 B config zone.
  [[nodiscard]] bool read_config(std::uint8_t out[128]) noexcept;
  // Write, `len` 4 or 32. `zone` = kZoneConfig / kZoneOtp / kZoneData without
  // flag bits. With `mac` the data is sent as an encrypted write (len 32).
  [[nodiscard]] bool write_zone(std::uint8_t zone, std::uint16_t address, const std::uint8_t* data, std::size_t len,
                                const std::uint8_t* mac = nullptr) noexcept;
  // PERMANENT. Locks the config zone (data = false) or the data + OTP zones.
  // The chip compares `crc` with its own contents and refuses on a mismatch.
  [[nodiscard]] bool lock_zone(bool data, std::uint16_t crc) noexcept;

  static constexpr std::uint16_t data_address(std::uint8_t slot, std::uint8_t block, std::uint8_t word = 0U) noexcept {
    return static_cast<std::uint16_t>((block << 8) | (slot << 3) | word);
  }

  // Generic command: sends op/p1/p2/data, waits up to `max_ms`, copies the
  // response data (without count and CRC) into `resp`. Returns false on NACK
  // timeout, CRC error, or a 1-byte status response other than `ok_status`
  // when `resp_len` > 1.
  [[nodiscard]] bool command(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* data,
                             std::size_t len, std::uint8_t* resp, std::size_t resp_len,
                             std::uint32_t max_ms) noexcept;

  // Pure helpers (unit-tested).
  static std::uint16_t crc16(const std::uint8_t* data, std::size_t len) noexcept;
  // Builds [0x03, count, op, p1, p2_lo, p2_hi, data..., crc_lo, crc_hi].
  static std::size_t build_packet(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* data,
                                  std::size_t len, std::uint8_t out[1U + kMaxPacket]) noexcept;
  static bool check_response(const std::uint8_t* resp, std::size_t len) noexcept;

  // Chip status of the last command: kStatusOk, the chip's error byte, or
  // kStatusNone when no valid answer came back (so a refusal can be told from
  // a bus fault).
  std::uint8_t last_status() const noexcept { return last_status_; }

 private:
  II2c& bus_;
  std::uint8_t last_status_ = kStatusNone;
};

}  // namespace knd::drv
