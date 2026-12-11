# RP2040 Dock firmware image (Pico SDK). Build:
#   set PICO_SDK_PATH=C:\Users\spinn\embedded\pico-sdk   (and arm-none-eabi-gcc on PATH)
#   cmake -S firmware/dock/target/rp2040 -B firmware/build-dock -G Ninja
#   cmake --build firmware/build-dock        -> knd_dock_fw.uf2 / .elf
cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD knd_dock_reva CACHE STRING "")
set(PICO_BOARD_HEADER_DIRS "${CMAKE_CURRENT_LIST_DIR}/boards")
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

add_executable(knd_dock_fw
  dock_main.cpp
  dock_drivers.cpp
  sd_card.cpp
)
# Warnings as errors for our own files only (the SDK adds its sources to this target).
set_source_files_properties(dock_main.cpp dock_drivers.cpp sd_card.cpp PROPERTIES
  COMPILE_OPTIONS "-Wall;-Wextra;-Werror;-fno-exceptions;-fno-rtti")
target_link_libraries(knd_dock_fw PRIVATE
  knd_dock_core knd_drivers knd_fatfs
  pico_stdlib pico_flash hardware_flash hardware_i2c hardware_spi hardware_uart)

pico_enable_stdio_usb(knd_dock_fw 1)
pico_enable_stdio_uart(knd_dock_fw 0)   # UART0 is the IR link
pico_set_program_name(knd_dock_fw "KEY_N_DOCK Dock")
pico_add_extra_outputs(knd_dock_fw)     # .uf2 .bin .hex .map .dis
