#pragma once
// Microchip ATECC608B secure element (Key U12, I2C1 addr 0x60).
//
// Decision D5 (key_firmware_plan.md): v1 uses the chip only for the HMAC
// binding of the PIN key (IHardwareBinder) with a random secret in a locked
// slot. This driver has the I2C framing (wake / idle / sleep, count + CRC-16
// packets, busy polling) and the few commands that needs:
//   Info, Random, Read (config / serial number), SHA-HMAC with a slot key.
// Config and data-zone LOCK are deliberately NOT here: they are permanent per
// chip and go in the bring-up firmware behind a --spare flag (#6 E4, R2).
//
// Protocol constants follow Microchip cryptoauthlib (calib_command.h,
// calib_sha.c). UNTESTED ON SILICON (#6 E1..E4).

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
  static constexpr std::uint8_t kOpNonce = 0x16U;
  static constexpr std::uint8_t kOpRandom = 0x1BU;
  static constexpr std::uint8_t kOpInfo = 0x30U;
  static constexpr std::uint8_t kOpSha = 0x47U;

  // SHA modes (ATECC608).
  static constexpr std::uint8_t kShaHmacStart = 0x04U;
  static constexpr std::uint8_t kShaHmacEnd608 = 0x02U;
  static constexpr std::uint8_t kShaTargetOutOnly = 0xC0U;

  static constexpr std::uint8_t kZoneConfig = 0x00U;
  static constexpr std::uint8_t kZone32 = 0x80U;

  // Status byte in a 4-byte response.
  static constexpr std::uint8_t kStatusOk = 0x00U;
  static constexpr std::uint8_t kStatusAfterWake = 0x11U;

  static constexpr std::size_t kMaxPacket = 7U + 64U;
  static constexpr std::size_t kMaxResponse = 3U + 64U;

  explicit Atecc608(II2c& bus) noexcept : bus_(bus) {}

  // SDA low >= 60 us (a 0x00 byte to address 0 at 100 kHz), wait tWHI, then
  // check the 0x11 "after wake" response.
  [[nodiscard]] bool wake() noexcept;
  [[nodiscard]] bool idle() noexcept;   // keeps TempKey, low power
  [[nodiscard]] bool sleep() noexcept;  // lowest power, clears TempKey

  [[nodiscard]] bool info(std::uint8_t revision[4]) noexcept;
  // Before the config zone is locked this returns a fixed test pattern
  // (0xFF00FF00...); callers must not use it as entropy.
  [[nodiscard]] bool random(std::uint8_t out[32]) noexcept;
  [[nodiscard]] bool read_config32(std::uint8_t block, std::uint8_t out[32]) noexcept;
  [[nodiscard]] bool serial_number(std::uint8_t sn[9]) noexcept;
  // HMAC-SHA256(key = slot `slot`, message = msg[0..len)), len <= 64.
  [[nodiscard]] bool hmac(std::uint8_t slot, const std::uint8_t* msg, std::size_t len,
                          std::uint8_t out[32]) noexcept;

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

  std::uint8_t last_status() const noexcept { return last_status_; }

 private:
  II2c& bus_;
  std::uint8_t last_status_ = 0xFFU;
};

}  // namespace knd::drv
