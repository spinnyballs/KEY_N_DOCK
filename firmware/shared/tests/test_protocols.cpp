#include <cassert>
#include <cstdint>
#include <cstdio>

#include "knd/hw_config.hpp"
#include "knd/protocols.hpp"
#include "knd/vault_format.hpp"

int main() {
  // Verify CRC-16/CCITT-FALSE standard check value ("123456789" -> 0x29B1)
  const std::uint8_t check_bytes[9] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  const std::uint16_t crc16 = knd::proto::crc16_ccitt(check_bytes, sizeof(check_bytes));
  assert(crc16 == 0x29B1U);

  // Verify IEEE CRC-32 standard check value ("123456789" -> 0xCBF43926)
  const std::uint32_t crc32 = knd::proto::crc32_ieee(check_bytes, sizeof(check_bytes));
  assert(crc32 == 0xCBF43926U);

  // Verify secure_zero clears sensitive buffer
  knd::vault::EntryPlaintext entry{};
  entry.password[0] = 'S';
  entry.password[1] = 'e';
  entry.password[2] = 'c';
  knd::vault::secure_zero(&entry, sizeof(entry));
  assert(entry.password[0] == 0 && entry.password[1] == 0 && entry.password[2] == 0);

  std::printf("All Key_N_Dock Phase 0 protocol & layout checks passed.\n");
  return 0;
}
