# nRF Connect SDK / Zephyr application for the MDBT50Q-1MV2 (nRF52840).
# Build (nRF Connect SDK v3.4.3, see docs/firmware_toolchain.md):
#   west build -b knd_comms_reva firmware/comms/zephyr -d firmware/build-comms
cmake_minimum_required(VERSION 3.20.0)
# The Rev A Comms board definition lives next to the app.
list(APPEND BOARD_ROOT ${CMAKE_CURRENT_LIST_DIR})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(knd_comms)

target_include_directories(app PRIVATE ../include)
target_sources(app PRIVATE
  ../src/comms_core.c
  ../src/ble_policy.c
  src/main.c
  src/ble_hid.c
  src/lockdown.c
  src/usb_hid.c
)
