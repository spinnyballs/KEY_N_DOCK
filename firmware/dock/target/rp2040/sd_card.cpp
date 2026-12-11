// microSD over SPI1 (J102: GPIO10 SCK, GPIO11 MOSI, GPIO12 MISO, GPIO13 CS,
// GPIO14 card detect) + the FatFs disk glue + the Dock's IFileStore.
// SD SPI mode per the SD Physical Layer Simplified Spec §7 (CMD0, CMD8,
// ACMD41, CMD58, CMD17/CMD24, single-block transfers).
// UNTESTED ON SILICON: bring-up S1..S6. The 12.5 MHz data clock is a safe
// start; S3 finds the highest clock with 0 errors.

#include <cstring>
#include <ctime>

#include "dock_drivers.hpp"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "knd/dock/board_rev_a.hpp"
#include "pico/stdlib.h"

extern "C" {
#include "ff.h"      // defines BYTE/UINT/LBA_t, needed before diskio.h
#include "diskio.h"
}

namespace knd::dock::rp2040 {
namespace {

constexpr unsigned kInitHz = 400U * 1000U;
constexpr unsigned kDataHz = 12500U * 1000U;

bool g_ready = false;
bool g_block_addr = false;  // SDHC/SDXC: sector numbers, not byte addresses
hal::IRtc* g_rtc = nullptr;

void cs(bool selected) { gpio_put(board::kPinSdCs, !selected); }

std::uint8_t xfer(std::uint8_t out) {
  std::uint8_t in = 0xFF;
  spi_write_read_blocking(spi1, &out, &in, 1);
  return in;
}

bool wait_ready(std::uint32_t ms) {
  const absolute_time_t end = make_timeout_time_ms(ms);
  do {
    if (xfer(0xFF) == 0xFF) return true;
  } while (!time_reached(end));
  return false;
}

void deselect() {
  cs(false);
  (void)xfer(0xFF);  // one more clock so the card releases MISO
}

bool select() {
  cs(true);
  (void)xfer(0xFF);
  if (wait_ready(500)) return true;
  deselect();
  return false;
}

// Sends a command, returns R1 (0xFF on timeout). ACMDs are CMD55 + CMD.
std::uint8_t command(std::uint8_t cmd, std::uint32_t arg) {
  if ((cmd & 0x80U) != 0U) {  // ACMD
    cmd &= 0x7FU;
    const std::uint8_t r = command(55, 0);
    if (r > 1U) return r;
  }
  deselect();
  if (!select()) return 0xFF;
  const std::uint8_t crc = cmd == 0 ? 0x95 : cmd == 8 ? 0x87 : 0x01;  // CRC only checked for CMD0/CMD8
  const std::uint8_t frame[6] = {static_cast<std::uint8_t>(0x40U | cmd), static_cast<std::uint8_t>(arg >> 24),
                                 static_cast<std::uint8_t>(arg >> 16), static_cast<std::uint8_t>(arg >> 8),
                                 static_cast<std::uint8_t>(arg), crc};
  spi_write_blocking(spi1, frame, sizeof(frame));
  std::uint8_t r = 0xFF;
  for (int i = 0; i < 10 && (r & 0x80U) != 0U; ++i) r = xfer(0xFF);
  return r;
}
constexpr std::uint8_t kAcmd41 = 0x80U | 41U;

bool card_init() {
  g_ready = false;
  spi_set_baudrate(spi1, kInitHz);
  cs(false);
  for (int i = 0; i < 10; ++i) (void)xfer(0xFF);  // >= 74 clocks with CS high
  if (command(0, 0) != 1U) {
    deselect();
    return false;
  }
  bool v2 = false;
  if (command(8, 0x1AA) == 1U) {  // SD v2: echo pattern + voltage
    std::uint8_t r7[4];
    for (auto& b : r7) b = xfer(0xFF);
    if (r7[2] != 0x01U || r7[3] != 0xAAU) {
      deselect();
      return false;
    }
    v2 = true;
  }
  const absolute_time_t end = make_timeout_time_ms(1000);
  std::uint8_t r = 0xFF;
  do {
    r = command(kAcmd41, v2 ? (1UL << 30) : 0U);  // HCS
  } while (r != 0U && !time_reached(end));
  if (r != 0U) {
    deselect();
    return false;
  }
  g_block_addr = false;
  if (v2 && command(58, 0) == 0U) {
    std::uint8_t ocr[4];
    for (auto& b : ocr) b = xfer(0xFF);
    g_block_addr = (ocr[0] & 0x40U) != 0U;  // CCS
  }
  if (!g_block_addr && command(16, 512) != 0U) {
    deselect();
    return false;
  }
  deselect();
  spi_set_baudrate(spi1, kDataHz);
  g_ready = true;
  return true;
}

bool read_block(std::uint32_t sector, std::uint8_t* buf) {
  if (command(17, g_block_addr ? sector : sector * 512U) != 0U) return false;
  const absolute_time_t end = make_timeout_time_ms(200);
  std::uint8_t token = 0xFF;
  do {
    token = xfer(0xFF);
  } while (token == 0xFF && !time_reached(end));
  if (token != 0xFE) return false;
  spi_read_blocking(spi1, 0xFF, buf, 512);
  (void)xfer(0xFF);  // CRC (not checked in SPI mode)
  (void)xfer(0xFF);
  return true;
}

bool write_block(std::uint32_t sector, const std::uint8_t* buf) {
  if (command(24, g_block_addr ? sector : sector * 512U) != 0U) return false;
  (void)xfer(0xFF);
  (void)xfer(0xFE);  // start token
  spi_write_blocking(spi1, buf, 512);
  (void)xfer(0xFF);
  (void)xfer(0xFF);
  const std::uint8_t resp = xfer(0xFF);
  if ((resp & 0x1FU) != 0x05U) return false;  // data accepted
  return wait_ready(500);                       // programming (busy = MISO low)
}

bool card_detect() { return !gpio_get(board::kPinSdCardDetectN); }

// Days since 1970-01-01 -> civil date (Howard Hinnant's algorithm).
void civil(std::int64_t z, int& y, unsigned& m, unsigned& d) {
  z += 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const auto doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = static_cast<int>(yoe) + static_cast<int>(era) * 400 + (m <= 2 ? 1 : 0);
}

// ------------------------------------------------------------------ FatFs objects
FATFS g_fs;
FIL g_file;

hal::FsResult map(FRESULT r) {
  switch (r) {
    case FR_OK: return hal::FsResult::kOk;
    case FR_EXIST: return hal::FsResult::kExists;
    case FR_NO_FILE:
    case FR_NO_PATH: return hal::FsResult::kNotFound;
    case FR_NOT_READY: return hal::FsResult::kNoCard;
    case FR_DENIED: return hal::FsResult::kFull;
    default: return hal::FsResult::kIoError;
  }
}
}  // namespace

void set_fat_clock(hal::IRtc* rtc) noexcept { g_rtc = rtc; }

// ------------------------------------------------------------------ IFileStore
void SdStore::init() noexcept {
  spi_init(spi1, kInitHz);
  spi_set_format(spi1, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
  gpio_set_function(board::kPinSdSck, GPIO_FUNC_SPI);
  gpio_set_function(board::kPinSdMosi, GPIO_FUNC_SPI);
  gpio_set_function(board::kPinSdMiso, GPIO_FUNC_SPI);  // 10k pull-up on the board
  gpio_init(board::kPinSdCs);
  gpio_put(board::kPinSdCs, true);
  gpio_set_dir(board::kPinSdCs, GPIO_OUT);
  gpio_init(board::kPinSdCardDetectN);
  gpio_set_dir(board::kPinSdCardDetectN, GPIO_IN);
  gpio_pull_up(board::kPinSdCardDetectN);
}

bool SdStore::mount() noexcept {
  if (mounted_) return true;
  if (!card_detect()) return false;
  mounted_ = f_mount(&g_fs, "", 1) == FR_OK;  // FAT12/16/32 only (FF_FS_EXFAT 0)
  return mounted_;
}

void SdStore::unmount() noexcept {
  if (writing_) (void)f_close(&g_file);
  writing_ = false;
  (void)f_mount(nullptr, "", 0);
  mounted_ = false;
  g_ready = false;
}

bool SdStore::card_present() noexcept {
  const bool p = card_detect();
  if (!p && mounted_) unmount();
  return p;
}

hal::FsResult SdStore::create(const char* name) noexcept {
  if (!mount()) return hal::FsResult::kNoCard;
  if (writing_) return hal::FsResult::kIoError;
  const FRESULT r = f_open(&g_file, name, FA_WRITE | FA_CREATE_NEW);
  if (r != FR_OK) return map(r);
  writing_ = true;
  std::strncpy(open_name_, name, kMaxName - 1U);
  open_name_[kMaxName - 1U] = '\0';
  return hal::FsResult::kOk;
}

hal::FsResult SdStore::append(const std::uint8_t* data, std::size_t len) noexcept {
  if (!writing_) return hal::FsResult::kIoError;
  UINT bw = 0;
  const FRESULT r = f_write(&g_file, data, static_cast<UINT>(len), &bw);
  if (r != FR_OK) return map(r);
  return bw == len ? hal::FsResult::kOk : hal::FsResult::kFull;
}

hal::FsResult SdStore::close() noexcept {
  if (!writing_) return hal::FsResult::kIoError;
  writing_ = false;
  return map(f_close(&g_file));  // f_close syncs
}

void SdStore::abort_and_remove() noexcept {
  if (writing_) (void)f_close(&g_file);
  writing_ = false;
  if (open_name_[0] != '\0') (void)f_unlink(open_name_);
  open_name_[0] = '\0';
}

hal::FsResult SdStore::remove(const char* name) noexcept {
  if (!mount()) return hal::FsResult::kNoCard;
  return map(f_unlink(name));
}

hal::FsResult SdStore::size(const char* name, std::uint32_t& out) noexcept {
  if (!mount()) return hal::FsResult::kNoCard;
  FILINFO fi;
  const FRESULT r = f_stat(name, &fi);
  if (r == FR_OK) out = static_cast<std::uint32_t>(fi.fsize);
  return map(r);
}

hal::FsResult SdStore::read(const char* name, std::uint32_t offset, std::uint8_t* out,
                            std::size_t len) noexcept {
  if (!mount()) return hal::FsResult::kNoCard;
  if (writing_) return hal::FsResult::kIoError;  // one FIL object; the core never reads while writing
  FRESULT r = f_open(&g_file, name, FA_READ);
  if (r != FR_OK) return map(r);
  UINT br = 0;
  r = f_lseek(&g_file, offset);
  if (r == FR_OK) r = f_read(&g_file, out, static_cast<UINT>(len), &br);
  (void)f_close(&g_file);
  if (r != FR_OK) return map(r);
  return br == len ? hal::FsResult::kOk : hal::FsResult::kIoError;
}

bool SdStore::list_next(std::uint32_t& cursor, char name[kMaxName]) noexcept {
  if (!mount()) return false;
  DIR dir;
  if (f_opendir(&dir, "/") != FR_OK) return false;
  std::uint32_t index = 0;
  bool found = false;
  FILINFO fi;
  while (!found && f_readdir(&dir, &fi) == FR_OK && fi.fname[0] != '\0') {
    if ((fi.fattrib & (AM_DIR | AM_HID | AM_SYS)) != 0U) continue;
    if (index++ < cursor) continue;
    std::strncpy(name, fi.fname, kMaxName - 1U);
    name[kMaxName - 1U] = '\0';
    found = true;
  }
  (void)f_closedir(&dir);
  if (found) ++cursor;
  return found;
}

}  // namespace knd::dock::rp2040

// ------------------------------------------------------------------ FatFs disk glue (diskio.h)
using namespace knd::dock::rp2040;

extern "C" DSTATUS disk_status(BYTE pdrv) {
  if (pdrv != 0) return STA_NOINIT;
  if (!card_detect()) return STA_NOINIT | STA_NODISK;
  return g_ready ? 0 : STA_NOINIT;
}

extern "C" DSTATUS disk_initialize(BYTE pdrv) {
  if (pdrv != 0) return STA_NOINIT;
  if (!card_detect()) return STA_NOINIT | STA_NODISK;
  return card_init() ? 0 : STA_NOINIT;
}

extern "C" DRESULT disk_read(BYTE pdrv, BYTE* buff, LBA_t sector, UINT count) {
  if (pdrv != 0 || !g_ready) return RES_NOTRDY;
  for (UINT i = 0; i < count; ++i) {
    if (!read_block(static_cast<std::uint32_t>(sector + i), buff + 512U * i)) {
      deselect();
      return RES_ERROR;
    }
  }
  deselect();
  return RES_OK;
}

extern "C" DRESULT disk_write(BYTE pdrv, const BYTE* buff, LBA_t sector, UINT count) {
  if (pdrv != 0 || !g_ready) return RES_NOTRDY;
  for (UINT i = 0; i < count; ++i) {
    if (!write_block(static_cast<std::uint32_t>(sector + i), buff + 512U * i)) {
      deselect();
      return RES_ERROR;
    }
  }
  deselect();
  return RES_OK;
}

extern "C" DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void* buff) {
  (void)buff;
  if (pdrv != 0 || !g_ready) return RES_NOTRDY;
  if (cmd == CTRL_SYNC) {
    const bool ok = select();  // waits until the card is not busy
    deselect();
    return ok ? RES_OK : RES_ERROR;
  }
  return RES_PARERR;  // no mkfs / trim support
}

// FAT time stamps from the Dock RTC (UTC). 2026-01-01 when the clock is unset.
extern "C" DWORD get_fattime(void) {
  std::uint64_t t = 1767225600ULL;
  if (g_rtc != nullptr) (void)g_rtc->now(t);
  int y = 2026;
  unsigned mo = 1, d = 1;
  civil(static_cast<std::int64_t>(t / 86400U), y, mo, d);
  const unsigned secs = static_cast<unsigned>(t % 86400U);
  return (static_cast<DWORD>(y - 1980) << 25) | (static_cast<DWORD>(mo) << 21) | (static_cast<DWORD>(d) << 16) |
         (static_cast<DWORD>(secs / 3600U) << 11) | (static_cast<DWORD>((secs / 60U) % 60U) << 5) |
         static_cast<DWORD>((secs % 60U) / 2U);
}
