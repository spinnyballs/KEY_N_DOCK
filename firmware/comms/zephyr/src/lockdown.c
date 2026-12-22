/* Two locks, both set at power-up before Bluetooth or USB can receive
 * anything:
 *  1. every image: the program part of flash becomes read-only (ACL);
 *  2. release image only: the debug port is closed (APPROTECT).
 *
 * What the flash lock stops: an attacker who gets code running through the
 * radio or USB can't change the program, so cutting the power (the Vault does
 * that after every use) brings back the original firmware.
 * What it does not stop: code that runs only in RAM until the power is cut;
 * writes to the settings (Bluetooth bonds) and to UICR, the chip's small
 * configuration page; and anyone with a debugger on an unlocked chip.
 *
 * Builds on nRF Connect SDK v3.4.3; not yet run on hardware. */
#include <errno.h>
#include <fprotect.h>
#include <nrfx_nvmc.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>

#include "glue.h"

/* ---- 1. program flash ---- */

/* Everything below the settings is protected, wherever the image ends. The
 * settings are the last 32 KB (devicetree storage_partition). */
#define SETTINGS_AT PARTITION_ADDRESS(storage_partition)
/* The nRF52840 datasheet allows at most half the flash (512 KB) in one region;
 * two of the eight regions are enough. */
#define HALF KB(512)

/* This image has no bootloader: it is linked at 0x0, vector table first. The
 * SDK's own CONFIG_FPROTECT_APP would protect the devicetree code partition,
 * which starts at 0xC000 on this board, and miss the first 48 KB. */
BUILD_ASSERT(CONFIG_FLASH_BASE_ADDRESS == 0 && CONFIG_FLASH_LOAD_OFFSET == 0);
/* The linker refuses an image that would reach the settings. */
BUILD_ASSERT(CONFIG_FLASH_LOAD_SIZE == SETTINGS_AT);
BUILD_ASSERT(SETTINGS_AT + PARTITION_SIZE(storage_partition) == KB(CONFIG_FLASH_SIZE));
BUILD_ASSERT(!DT_HAS_CHOSEN(zephyr_settings_partition)); /* else settings would live elsewhere */
BUILD_ASSERT(SETTINGS_AT % CONFIG_FPROTECT_BLOCK_SIZE == 0 && HALF % CONFIG_FPROTECT_BLOCK_SIZE == 0);
BUILD_ASSERT(SETTINGS_AT > HALF && SETTINGS_AT - HALF <= HALF);

int knd_lock_flash(void) {
  /* fprotect reads the registers back; they can't be changed until a reset. */
  const int e = fprotect_area(0, HALF);
  return e != 0 ? e : fprotect_area(HALF, SETTINGS_AT - HALF);
}

#if defined(CONFIG_KND_FLASH_TEST)
/* The last protected page: unused, so nothing breaks if the write works. */
#define TEST_AT (SETTINGS_AT - CONFIG_FPROTECT_BLOCK_SIZE)

void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf* esf) {
  ARG_UNUSED(esf);
  printk("flash test: chip stopped with fault %u. Right after 'writing' = write blocked, PASS\n", reason);
  k_fatal_halt(reason);
}

void knd_flash_test(void) {
  printk("flash test: writing 0x%x\n", (unsigned int)TEST_AT);
  nrfx_nvmc_word_write(TEST_AT, 0x12345678U);
  const bool blocked = *(const volatile uint32_t*)TEST_AT == 0xFFFFFFFFU;
  printk("flash test: %s\n", blocked ? "write ignored, PASS" : "WROTE CODE FLASH, FAIL");
}
#endif

/* ---- 2. debug port ---- */

#if defined(CONFIG_KND_RELEASE)
#if defined(CONFIG_KND_BRINGUP) || defined(CONFIG_KND_FLASH_TEST)
#error "KND_RELEASE can't be a bring-up build"
#endif
#if defined(CONFIG_PRINTK) || defined(CONFIG_CONSOLE) || defined(CONFIG_USE_SEGGER_RTT) || \
    defined(CONFIG_LOG) || defined(CONFIG_SHELL)
#error "KND_RELEASE must have no printk, console, RTT, log or shell"
#endif
#if !defined(CONFIG_NRF_APPROTECT_LOCK)
#error "KND_RELEASE must lock the debug port (CONFIG_NRF_APPROTECT_LOCK)"
#endif

/* CONFIG_NRF_APPROTECT_LOCK alone is not enough: at each boot it sets a
 * register that only newer nRF52840s have (build code Fxx and later, see
 * nrf52_configuration_249 in nrfx) and does nothing on older ones. Those look
 * at UICR.APPROTECT, so write that too; it counts on both, from the next
 * reset. Once per chip, then this returns at once.
 *
 * The register holds 0xFF on an erased chip, or 0x5A if a development image was
 * flashed before (knd_flash.ps1). Writing flash can only turn ones into zeros,
 * so the 0x00 written here works on both.
 *
 * Not permanent: a full erase over SWD (knd_flash.ps1 comms recover) opens the
 * port again, but also erases the program and the bonds. */
int knd_lock_debug(void) {
  const uint32_t want = UICR_APPROTECT_PALL_Enabled << UICR_APPROTECT_PALL_Pos;
  if ((NRF_UICR->APPROTECT & UICR_APPROTECT_PALL_Msk) == want) return 0;
  nrfx_nvmc_word_write((uint32_t)&NRF_UICR->APPROTECT, ~UICR_APPROTECT_PALL_Msk | want);
  /* Didn't stick: say so instead of resetting for ever. */
  if ((NRF_UICR->APPROTECT & UICR_APPROTECT_PALL_Msk) != want) return -EIO;
  NVIC_SystemReset();
  return 0;
}
#elif defined(CONFIG_NRF_APPROTECT_LOCK)
#error "Only the release image may lock the debug port (bringup_plan.md)"
#endif
