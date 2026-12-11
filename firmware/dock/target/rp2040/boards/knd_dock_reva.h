// Pico SDK board header: KEY_N_DOCK Rev A Dev Board, Dock half (U101 bare
// RP2040, U102 W25Q32JVSSIQ 4 MB QSPI flash, Y101 12 MHz crystal).
// Pins: docs/pin_connections_netlist.md §B2 and knd/dock/board_rev_a.hpp.

#ifndef _BOARDS_KND_DOCK_REVA_H
#define _BOARDS_KND_DOCK_REVA_H

pico_board_cmake_set(PICO_PLATFORM, rp2040)

#define KND_DOCK_REVA

// UART0 is the IR link (GPIO0 TX, GPIO1 RX): no PICO_DEFAULT_UART, so stdio
// never lands on it. stdio is USB CDC only.

// LED_D on GPIO25 is wired cathode-to-pin (active LOW).
#ifndef PICO_DEFAULT_LED_PIN
#define PICO_DEFAULT_LED_PIN 25
#endif
#ifndef PICO_DEFAULT_LED_PIN_INVERTED
#define PICO_DEFAULT_LED_PIN_INVERTED 1
#endif

#ifndef PICO_DEFAULT_I2C
#define PICO_DEFAULT_I2C 0
#endif
#ifndef PICO_DEFAULT_I2C_SDA_PIN
#define PICO_DEFAULT_I2C_SDA_PIN 4
#endif
#ifndef PICO_DEFAULT_I2C_SCL_PIN
#define PICO_DEFAULT_I2C_SCL_PIN 5
#endif

// W25Q32JV: the generic W25Q080 boot stage 2 works for the W25Q family.
#define PICO_BOOT_STAGE2_CHOOSE_W25Q080 1
#ifndef PICO_FLASH_SPI_CLKDIV
#define PICO_FLASH_SPI_CLKDIV 2
#endif
pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, (4 * 1024 * 1024))
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (4 * 1024 * 1024)
#endif

// Slower-starting crystals: give XOSC more time (RP2040 hardware design guide).
#ifndef PICO_XOSC_STARTUP_DELAY_MULTIPLIER
#define PICO_XOSC_STARTUP_DELAY_MULTIPLIER 64
#endif

#ifndef PICO_RP2040_B0_SUPPORTED
#define PICO_RP2040_B0_SUPPORTED 0
#endif

#endif
