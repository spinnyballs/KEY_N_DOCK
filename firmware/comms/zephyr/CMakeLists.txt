# nRF Connect SDK / Zephyr application for the MDBT50Q-1MV2 (nRF52840).
# Phase B: not built in the cloud container (no west / Zephyr SDK there).
#   west build -b <rev_a_comms_board> firmware/comms/zephyr
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(knd_comms)

target_include_directories(app PRIVATE ../include)
target_sources(app PRIVATE
  ../src/comms_core.c
  src/main.c
  src/ble_hid.c
  src/usb_hid.c
)
