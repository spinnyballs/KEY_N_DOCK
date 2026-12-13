# RP2040 Dock firmware image (Pico SDK). Build:
#   set PICO_SDK_PATH=C:\Users\spinn\embedded\pico-sdk   (and arm-none-eabi-gcc on PATH)
#   cmake -S firmware/dock/target/rp2040 -B firmware/build-dock -G Ninja
#   cmake --build firmware/build-dock        -> knd_dock_fw.uf2 / .elf
cmake_minimum_required(VERSION 3.13)

# KND_DOCK_BOARD selects the Dock hardware:
#   reva : Rev A Dev Board, bare RP2040 + 4 MB W25Q32 (default)
#   pico : modular dev board (#17), stock Raspberry Pi Pico (2 MB flash) in the
#          carrier socket; LED_D on GP17, data area at the top of 2 MB
set(KND_DOCK_BOARD "reva" CACHE STRING "Dock board: reva | pico")
set(PICO_BOARD_HEADER_DIRS "${CMAKE_CURRENT_LIST_DIR}/boards")
if(KND_DOCK_BOARD STREQUAL "pico")
  set(PICO_BOARD pico CACHE STRING "" FORCE)
  add_compile_definitions(KND_DOCK_PICO=1 KND_DOCK_FLASH_TOP=0x200000U)
elseif(KND_DOCK_BOARD STREQUAL "reva")
  set(PICO_BOARD knd_dock_reva CACHE STRING "" FORCE)
else()
  message(FATAL_ERROR "KND_DOCK_BOARD must be reva or pico")
endif()
include(pico_sdk_import.cmake)

project(knd_dock_fw C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()

# Shared cores (crypto, Vault core used by the Dock for interop, chip drivers,
# Dock core) from the firmware root, libraries only.
set(KND_TARGET "rp2040" CACHE STRING "" FORCE)
set(KND_BUILD_HOST_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../../.. knd)

add_library(knd_fatfs STATIC
  ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/fatfs/ff.c
  ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/fatfs/ffunicode.c
)
target_include_directories(knd_fatfs PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/fatfs)

# Two app images from the same sources:
#   knd_dock_fw      production: no USB reset into BOOTSEL (a PC on the Dock's
#                    USB cannot reboot it into the ROM bootloader and reflash it
#                    silently) and no live IR tuning commands (security_report.md F5).
#                    To update it, hold SW_BOOT (Rev A) / BOOTSEL (Pico) while
#                    plugging USB in.
#   knd_dock_fw_dev  bench / IR calibration: picotool -f reboot and `IR` commands on.
#                    Never use it on a Dock that holds real backups.
function(knd_dock_app name dev)
  add_executable(${name}
    dock_main.cpp
    dock_drivers.cpp
    sd_card.cpp
  )
  target_link_libraries(${name} PRIVATE
    knd_dock_core knd_drivers knd_fatfs
    pico_stdlib pico_flash hardware_flash hardware_i2c hardware_spi hardware_uart)
  pico_enable_stdio_usb(${name} 1)
  pico_enable_stdio_uart(${name} 0)   # UART0 is the IR link
  if(dev)
    target_compile_definitions(${name} PRIVATE KND_DOCK_DEV=1)
    pico_set_program_name(${name} "KEY_N_DOCK Dock (DEV)")
  else()
    # Both spellings: SDK 2.x names and the older PICO_STDIO_USB_* ones it still accepts.
    target_compile_definitions(${name} PRIVATE
      PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=0
      PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=0
      PICO_STDIO_USB_ENABLE_RESET_VIA_BAUD_RATE=0
      PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE=0)
    pico_set_program_name(${name} "KEY_N_DOCK Dock")
  endif()
  pico_add_extra_outputs(${name})     # .uf2 .bin .hex .map .dis
endfunction()
# Warnings as errors for our own files only (the SDK adds its sources to the targets).
set_source_files_properties(dock_main.cpp dock_drivers.cpp sd_card.cpp PROPERTIES
  COMPILE_OPTIONS "-Wall;-Wextra;-Werror;-fno-exceptions;-fno-rtti")
knd_dock_app(knd_dock_fw OFF)
knd_dock_app(knd_dock_fw_dev ON)

# Bring-up / self-test image (rev_a_bringup_plan.md §6): USB CDC shell.
add_executable(knd_dock_bringup
  ${CMAKE_CURRENT_LIST_DIR}/../../../bringup/dock/dock_bringup.cpp
  dock_drivers.cpp
  sd_card.cpp
)
target_include_directories(knd_dock_bringup PRIVATE ${CMAKE_CURRENT_LIST_DIR})
set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/../../../bringup/dock/dock_bringup.cpp PROPERTIES
  COMPILE_OPTIONS "-Wall;-Wextra;-Werror;-fno-exceptions;-fno-rtti")
target_link_libraries(knd_dock_bringup PRIVATE
  knd_dock_core knd_drivers knd_fatfs knd_bringup_common
  pico_stdlib pico_flash hardware_flash hardware_i2c hardware_spi hardware_uart)
pico_enable_stdio_usb(knd_dock_bringup 1)
pico_enable_stdio_uart(knd_dock_bringup 0)
pico_set_program_name(knd_dock_bringup "KEY_N_DOCK Dock bring-up")
pico_add_extra_outputs(knd_dock_bringup)
