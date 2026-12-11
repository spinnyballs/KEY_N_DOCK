#include "knd/drivers/atecc608.hpp"

namespace knd::drv {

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
  const std::uint8_t zero = 0x00U;
  (void)bus_.write(0x00U, &zero, 1U);  // NACKed by design: only the SDA-low pulse matters
  bus_.delay_us(1500U);                 // tWHI
  std::uint8_t r[4] = {};
  if (!bus_.read(kAddr, r, 4U)) return false;
  last_status_ = r[1];
  return check_response(r, 4U) && r[1] == kStatusAfterWake;
}

bool Atecc608::idle() noexcept {
  const std::uint8_t w = kWordIdle;
  return bus_.write(kAddr, &w, 1U);
}

bool Atecc608::sleep() noexcept {
  const std::uint8_t w = kWordSleep;
  return bus_.write(kAddr, &w, 1U);
}

bool Atecc608::command(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const std::uint8_t* data,
                       std::size_t len, std::uint8_t* resp, std::size_t resp_len,
                       std::uint32_t max_ms) noexcept {
  std::uint8_t pkt[1U + kMaxPacket];
  const std::size_t n = build_packet(op, p1, p2, data, len, pkt);
  if (n == 0U || resp_len > kMaxResponse - 3U) return false;
  if (!bus_.write(kAddr, pkt, n)) return false;

  // The chip NACKs its address while it executes; poll every 1 ms.
  std::uint8_t r[kMaxResponse] = {};
  const std::size_t want = resp_len <= 1U ? 4U : resp_len + 3U;
  bool got = false;
  for (std::uint32_t t = 0; t <= max_ms && !got; ++t) {
    bus_.delay_us(1000U);
    std::uint8_t count = 0;
    if (!bus_.read(kAddr, &count, 1U)) continue;
    if (count < 4U || count > kMaxResponse) return false;
    r[0] = count;
    if (!bus_.read(kAddr, r + 1, count - 1U)) return false;
    got = true;
    if (!check_response(r, count)) return false;
    if (count == 4U) {
      // A status-only response: success when the command returns no data,
      // an error code when data was expected.
      last_status_ = r[1];
      if (resp_len == 1U) resp[0] = r[1];
      return resp_len <= 1U && r[1] == kStatusOk;
    }
    if (count != want) return false;
    last_status_ = kStatusOk;
    for (std::size_t i = 0; i < resp_len; ++i) resp[i] = r[1U + i];
  }
  for (auto& b : r) b = 0;  // may have held an HMAC output
  return got;
}

bool Atecc608::info(std::uint8_t revision[4]) noexcept {
  return command(kOpInfo, 0x00U, 0x0000U, nullptr, 0U, revision, 4U, 5U);
}

bool Atecc608::random(std::uint8_t out[32]) noexcept {
  return command(kOpRandom, 0x00U, 0x0000U, nullptr, 0U, out, 32U, 60U);
}

bool Atecc608::read_config32(std::uint8_t block, std::uint8_t out[32]) noexcept {
  // Address = block << 3 (32-byte reads are addressed by block, offset 0).
  return command(kOpRead, static_cast<std::uint8_t>(kZoneConfig | kZone32),
                 static_cast<std::uint16_t>(block << 3), nullptr, 0U, out, 32U, 10U);
}

bool Atecc608::serial_number(std::uint8_t sn[9]) noexcept {
  std::uint8_t c[32] = {};
  if (!read_config32(0U, c)) return false;
  for (int i = 0; i < 4; ++i) sn[i] = c[i];       // SN[0:3]
  for (int i = 0; i < 5; ++i) sn[4 + i] = c[8 + i];  // SN[4:8]
  return sn[0] == 0x01U && sn[1] == 0x23U;  // fixed prefix on every ATECC
}

bool Atecc608::hmac(std::uint8_t slot, const std::uint8_t* msg, std::size_t len, std::uint8_t out[32]) noexcept {
  if (len > 64U || slot > 15U) return false;
  std::uint8_t st = 0;
  if (!command(kOpSha, kShaHmacStart, slot, nullptr, 0U, &st, 1U, 15U)) return false;
  return command(kOpSha, static_cast<std::uint8_t>(kShaHmacEnd608 | kShaTargetOutOnly),
                 static_cast<std::uint16_t>(len), msg, len, out, 32U, 15U);
}

}  // namespace knd::drv
