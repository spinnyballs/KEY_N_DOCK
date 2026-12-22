# The Key's side of the simulation: the real Bluetooth code, rules, command
# core and Bluetooth settings of ../../zephyr, driven by src/main.c instead of
# the Vault's UART.
cmake_minimum_required(VERSION 3.20.0)
set(COMMS ${CMAKE_CURRENT_LIST_DIR}/../..)
# The firmware's own settings and options first, then what this simulated chip
# does not have is switched off.
set(CONF_FILE ${COMMS}/zephyr/prj.conf ${CMAKE_CURRENT_LIST_DIR}/sim.conf)
set(KCONFIG_ROOT ${COMMS}/zephyr/Kconfig)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(knd_sim_key)

target_include_directories(app PRIVATE ${COMMS}/include ${COMMS}/zephyr/src ../common)
target_sources(app PRIVATE
  src/main.c
  ${COMMS}/zephyr/src/ble_hid.c
  ${COMMS}/src/ble_policy.c
  ${COMMS}/src/comms_core.c
)
zephyr_include_directories(${BSIM_COMPONENTS_PATH}/libUtilv1/src ${BSIM_COMPONENTS_PATH}/libPhyComv1/src)
