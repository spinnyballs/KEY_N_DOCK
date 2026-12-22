#include "knd/drivers/atecc608.hpp"

namespace knd::drv {
namespace {

// Longest wait for an answer, in ms: the maximum execution time (cryptoauthlib
// calib_execution.c, ATECC608 with clock divider 0) plus about 40 %, because
// the 608B can be slower. Polling ends as soon as the chip answers.
constexpr std::uint32_t kWaitInfoMs = 10U;      // 5
constexpr std::uint32_t kWaitReadMs = 10U;      // 5
constexpr std::uint32_t kWaitNonceMs = 30U;     // 20
constexpr std::uint32_t kWaitRandomMs = 60U;    // 23
constexpr std::uint32_t kWaitCounterMs = 35U;   // 25
constexpr std::uint32_t kWaitGenDigMs = 35U;    // 25
constexpr std::uint32_t kWaitCheckMacMs = 60U;  // 40
constexpr std::uint32_t kWaitShaMs = 50U;       // 36
constexpr std::uint32_t kWaitWriteMs = 65U;     // 45
constexpr std::uint32_t kWaitLockMs = 70U;      // 35, and up to 30 % more on the 608B

constexpr std::uint8_t kModeRandomNonce = 0x00U;  // Nonce: mix the chip's random number with ours
constexpr std::uint8_t kModeCheckMacTempKey = 0x01U;  // second block = TempKey, made with the chip's random number
constexpr std::uint8_t kModeCounterRead = 0x00U;
constexpr std::uint8_t kModeCounterIncrement = 0x01U;
constexpr std::uint8_t kModeLockConfig = 0x00U;  // bit 7 clear: the chip checks our CRC first
constexpr std::uint8_t kModeLockData = 0x01U;

// Packets carry HMAC inputs and outputs and, at chip setup, keys in clear.
// Plain stores to a dying buffer would be optimised away.
void wipe(std::uint8_t* p, std::size_t len) noexcept {
  volatile std::uint8_t* v = p;
  for (std::size_t i = 0; i < len; ++i) v[i] = 0U;
}

std::uint32_t le32(const std::uint8_t b[4]) noexcept {
  return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) |
         (static_cast<std::uint32_t>(b[2]) << 16) | (static_cast<std::uint32_t>(b[3]) << 24);
}

// Waits for the answer to the command just sent. The chip NACKs its address
// while it executes, so this polls every 1 ms. Returns the length of a packet
// with a good CRC, or 0.
std::size_t receive(II2c& bus, std::uint8_t r[Atecc608::kMaxResponse], std::uint32_t max_ms) noexcept {
  for (std::uint32_t t = 0; t <= max_ms; ++t) {
    bus.delay_us(1000U);
    if (!bus.read(Atecc608::kAddr, r, 1U)) continue;
    const std::size_t count = r[0];
    if (count < 4U || count > Atecc608::kMaxResponse) return 0U;
    if (!bus.read(Atecc608::kAddr, r + 1, count - 1U)) return 0U;
    return Atecc608::check_response(r, count) ? count : 0U;
  }
  return 0U;
}

}  // namespace

std::uint16_t Atecc608::crc16(const std::uint8_t* data, std::size_t len) noexcept {
  // CRC-16, poly 0x8005, init 0, data bits fed LSB first, no final XOR
  // (cryptoauthlib atCRC). Stored little-endian in the packet.
  std::uint16_t crc = 0;
  for (std::size_t i = 0; i < len; ++i) {
    for (std::uint8_t mask = 1U; mask != 0U; mask = static_cast<std::uint8_t>(mask << 1)) {
      const bool data_bit = (data[i] & mask) != 0U;
      const bool crc_bit = (crc >> 15) != 0U;
      crc = static_cast<std::uint16_t>(crc << 1);
      if (data_bit != crc_bit) crc = static_cast<std::uint16_t>(crc ^ 0x8005U);
    }
  }
  return crc;
}

std::size_t Atecc608::build_packet(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* data,
                                   std::size_t len, std::uint8_t out[1U + kMaxPacket]) noexcept {
  if (len > kMaxPacket - 7U) return 0;
  const std::size_t count = 7U + len;
  out[0] = kWordCommand;
  out[1] = static_cast<std::uint8_t>(count);
  out[2] = op;
  out[3] = p1;
  out[4] = static_cast<std::uint8_t>(p2);
  out[5] = static_cast<std::uint8_t>(p2 >> 8);
  for (std::size_t i = 0; i < len; ++i) out[6U + i] = data[i];
  const std::uint16_t crc = crc16(out + 1, count - 2U);
  out[count - 1U] = static_cast<std::uint8_t>(crc);
  out[count] = static_cast<std::uint8_t>(crc >> 8);
  return count + 1U;
}

bool Atecc608::check_response(const std::uint8_t* r, std::size_t len) noexcept {
  if (len < 4U || r[0] != len) return false;
  const std::uint16_t crc = crc16(r, len - 2U);
  return r[len - 2U] == static_cast<std::uint8_t>(crc) && r[len - 1U] == static_cast<std::uint8_t>(crc >> 8);
}

bool Atecc608::wake() noexcept {
  last_status_ = kStatusNone;
  const std::uint8_t zero = 0x00U;
  (void)bus_.write(0x00U, &zero, 1U);  // NACKed by design: only the SDA-low pulse matters
  bus_.delay_us(1500U);                 // tWHI
  std::uint8_t r[4] = {};
  const bool ok = bus_.read(kAddr, r, 4U) && check_response(r, 4U) && r[1] == kStatusAfterWake;
  // Anything else is an old answer (the chip was awake already) or noise. Its
  // status byte belongs to another command, so it isn't reported.
  if (ok) last_status_ = kStatusAfterWake;
  wipe(r, sizeof(r));
  return ok;
}

bool Atecc608::idle() noexcept {
  const std::uint8_t w = kWordIdle;
  return bus_.write(kAddr, &w, 1U);
}

bool Atecc608::sleep() noexcept {
  const std::uint8_t w = kWordSleep;
  return bus_.write(kAddr, &w, 1U);
}

bool Atecc608::open() noexcept {
  if (!wake()) {
    // Awake already with another answer in its buffer, or a disturbed read:
    // start from sleep, where the next pulse always gives the wake answer.
    // A chip that is still busy doesn't even hear that: after a reset of the
    // STM32 alone it goes on with the last command. Wait for the longest one
    // (45 ms), in few steps: on a dead bus every transfer costs a time-out.
    for (std::uint32_t us = 1000U; !sleep() && us <= 32000U; us *= 2U) bus_.delay_us(us);
    if (!wake()) return false;
  }
  // A wake pulse does not restart the watchdog of a chip that was awake, so it
  // may be about to run out. If it did just now, idle() gets no ACK and the
  // chip is asleep: wake() is right in both cases.
  (void)idle();
  return wake();
}

bool Atecc608::refresh() noexcept { return idle() && wake(); }

bool Atecc608::command(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* data,
                       std::size_t len, std::uint8_t* resp, std::size_t resp_len,
                       std::uint32_t max_ms) noexcept {
  last_status_ = kStatusNone;  // stays so unless a packet of the right length and CRC comes back
  std::uint8_t pkt[1U + kMaxPacket];
  std::uint8_t r[kMaxResponse] = {};
  bool ok = false;
  const std::size_t n = build_packet(op, p1, p2, data, len, pkt);
  if (n != 0U && resp_len <= kMaxResponse - 3U) {
    const std::size_t count = bus_.write(kAddr, pkt, n) ? receive(bus_, r, max_ms) : 0U;
    if (count == 4U) {
      // Status only: the whole answer when the command returns no data, an
      // error code when data was expected ("OK" without the data is neither).
      if (resp_len <= 1U || r[1] != kStatusOk) last_status_ = r[1];
      if (resp_len == 1U) resp[0] = r[1];
      ok = resp_len <= 1U && r[1] == kStatusOk;
    } else if (count != 0U && resp_len > 1U && count == resp_len + 3U) {
      last_status_ = kStatusOk;
      for (std::size_t i = 0; i < resp_len; ++i) resp[i] = r[1U + i];
      ok = true;
    }
  }
  wipe(pkt, sizeof(pkt));
  wipe(r, sizeof(r));
  return ok;
}

bool Atecc608::info(std::uint8_t revision[4]) noexcept {
  return command(kOpInfo, 0x00U, 0x0000U, nullptr, 0U, revision, 4U, kWaitInfoMs);
}

bool Atecc608::random(std::uint8_t out[32]) noexcept {
  return command(kOpRandom, 0x00U, 0x0000U, nullptr, 0U, out, 32U, kWaitRandomMs);
}

bool Atecc608::read_config32(std::uint8_t block, std::uint8_t out[32]) noexcept {
  // Address = block << 3 (32-byte reads are addressed by block, offset 0).
  return command(kOpRead, static_cast<std::uint8_t>(kZoneConfig | kZone32),
                 static_cast<std::uint16_t>(block << 3), nullptr, 0U, out, 32U, kWaitReadMs);
}

bool Atecc608::read_config(std::uint8_t out[128]) noexcept {
  for (std::uint8_t b = 0; b < 4U; ++b) {
    if (!read_config32(b, out + 32U * b)) return false;
  }
  return true;
}

bool Atecc608::serial_number(std::uint8_t sn[9]) noexcept {
  std::uint8_t c[32] = {};
  if (!read_config32(0U, c)) return false;
  for (int i = 0; i < 4; ++i) sn[i] = c[i];       // SN[0:3]
  for (int i = 0; i < 5; ++i) sn[4 + i] = c[8 + i];  // SN[4:8]
  return sn[0] == 0x01U && sn[1] == 0x23U;  // fixed prefix on every ATECC
}

bool Atecc608::hmac(std::uint8_t slot, const std::uint8_t* msg, std::size_t len, std::uint8_t out[32]) noexcept {
  last_status_ = kStatusNone;
  if (len > kMaxHmacBytes || slot > 15U) return false;
  std::uint8_t st = 0;
  if (!command(kOpSha, kShaHmacStart, slot, nullptr, 0U, &st, 1U, kWaitShaMs)) return false;
  for (; len >= 64U; msg += 64U, len -= 64U) {
    if (!command(kOpSha, kShaUpdate, 64U, msg, 64U, &st, 1U, kWaitShaMs)) return false;
  }
  return command(kOpSha, static_cast<std::uint8_t>(kShaHmacEnd608 | kShaTargetOutOnly),
                 static_cast<std::uint16_t>(len), msg, len, out, 32U, kWaitShaMs);
}

bool Atecc608::counter_read(std::uint8_t id, std::uint32_t& value) noexcept {
  std::uint8_t r[4] = {};
  if (!command(kOpCounter, kModeCounterRead, id, nullptr, 0U, r, 4U, kWaitCounterMs)) return false;
  value = le32(r);
  return true;
}

bool Atecc608::counter_increment(std::uint8_t id, std::uint32_t& value) noexcept {
  std::uint8_t r[4] = {};
  if (!command(kOpCounter, kModeCounterIncrement, id, nullptr, 0U, r, 4U, kWaitCounterMs)) return false;
  value = le32(r);
  return true;
}

bool Atecc608::nonce_random(const std::uint8_t num_in[20], std::uint8_t rand_out[32]) noexcept {
  return command(kOpNonce, kModeRandomNonce, 0x0000U, num_in, 20U, rand_out, 32U, kWaitNonceMs);
}

bool Atecc608::gendig_data(std::uint8_t slot) noexcept {
  std::uint8_t st = 0;
  return command(kOpGenDig, kZoneData, slot, nullptr, 0U, &st, 1U, kWaitGenDigMs);
}

bool Atecc608::check_mac(std::uint8_t slot, const std::uint8_t response[32]) noexcept {
  std::uint8_t body[kCheckMacBytes] = {};  // the challenge isn't used in this mode, but has to be there
  for (std::size_t i = 0; i < 32U; ++i) body[32U + i] = response[i];
  std::uint8_t st = 0;
  return command(kOpCheckMac, kModeCheckMacTempKey, slot, body, sizeof(body), &st, 1U, kWaitCheckMacMs);
}

bool Atecc608::read_data32(std::uint8_t slot, std::uint8_t block, std::uint8_t out[32]) noexcept {
  return command(kOpRead, static_cast<std::uint8_t>(kZoneData | kZone32), data_address(slot, block), nullptr, 0U, out,
                 32U, kWaitReadMs);
}

bool Atecc608::write_zone(std::uint8_t zone, std::uint16_t address, const std::uint8_t* data, std::size_t len,
                          const std::uint8_t* mac) noexcept {
  last_status_ = kStatusNone;
  if (zone > kZoneData || (len != 4U && len != 32U) || (mac != nullptr && len != 32U)) return false;
  std::uint8_t body[64];
  std::size_t n = 0;
  for (std::size_t i = 0; i < len; ++i) body[n++] = data[i];
  if (mac != nullptr) {
    for (std::size_t i = 0; i < 32U; ++i) body[n++] = mac[i];
  }
  const auto p1 =
      static_cast<std::uint8_t>(zone | (len == 32U ? kZone32 : 0U) | (mac != nullptr ? kZoneEncrypted : 0U));
  std::uint8_t st = 0;
  const bool ok = command(kOpWrite, p1, address, body, n, &st, 1U, kWaitWriteMs);
  wipe(body, sizeof(body));  // the setup writes keys in clear
  return ok;
}

bool Atecc608::lock_zone(bool data, std::uint16_t crc) noexcept {
  std::uint8_t st = 0;
  return command(kOpLock, data ? kModeLockData : kModeLockConfig, crc, nullptr, 0U, &st, 1U, kWaitLockMs);
}

}  // namespace knd::drv
