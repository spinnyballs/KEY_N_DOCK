cmake_minimum_required(VERSION 3.20)
project(key_n_dock_firmware LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(knd_shared INTERFACE)
target_include_directories(knd_shared INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/shared/include"
)

# Chip drivers shared by the Vault (STM32L431) and the Dock (RP2040):
# RV-3028-C7 RTC and its stand-in PCF8563, SSD1306 OLED, ATECC608B. Portable
# C++17 over knd::drv::II2c.
add_library(knd_drivers STATIC
  shared/src/rv3028.cpp
  shared/src/pcf8563.cpp
  shared/src/rtc_chip.cpp
  shared/src/ssd1306.cpp
  shared/src/atecc608.cpp
  shared/src/atecc608_plan.cpp
)
target_link_libraries(knd_drivers PUBLIC knd_shared)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(knd_drivers PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                             -Wno-sign-conversion -Werror)
  if(KND_SANITIZE)  # option in vault/CMakeLists.txt
    target_compile_options(knd_drivers PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(knd_drivers PUBLIC -fsanitize=address,undefined)
  endif()
endif()

# host      : hardware-independent cores + unit tests (default)
# stm32l431 : Key Vault firmware image (use cmake/arm-none-eabi-stm32l431.cmake)
# rp2040    : libraries only, pulled in by the Pico SDK project in
#             dock/target/rp2040 (which builds the Dock image)
# The nRF52840 Comms image is a Zephyr project (comms/zephyr); see its README.
set(KND_TARGET "host" CACHE STRING "Firmware target: host | stm32l431 | rp2040")

if(NOT KND_TARGET STREQUAL "host")
  set(KND_BUILD_HOST_TESTS OFF CACHE BOOL "" FORCE)
endif()
option(KND_BUILD_HOST_TESTS "Build host-side unit tests for shared C++17 core" ON)

if(KND_BUILD_HOST_TESTS)
  enable_testing()
endif()

add_subdirectory(bringup)
add_subdirectory(vault)
if(KND_TARGET STREQUAL "host" OR KND_TARGET STREQUAL "rp2040")
  add_subdirectory(dock)
endif()
if(KND_TARGET STREQUAL "host")
  add_subdirectory(comms)
endif()

if(KND_BUILD_HOST_TESTS)
  enable_testing()
  add_executable(test_protocols
    shared/tests/test_protocols.cpp
  )
  target_link_libraries(test_protocols PRIVATE knd_shared)
  add_test(NAME test_protocols COMMAND test_protocols)

  add_executable(shared_test_drivers shared/tests/test_drivers.cpp)
  target_include_directories(shared_test_drivers PRIVATE vault/tests)
  target_link_libraries(shared_test_drivers PRIVATE knd_drivers knd_crypto)
  add_test(NAME shared_test_drivers COMMAND shared_test_drivers)

  # Byte-level ATECC608B simulator (shared/tests/sim_atecc608.hpp) and its own
  # self-test. Other tests include the header to run the driver against it.
  add_executable(shared_test_sim_atecc608 shared/tests/test_sim_atecc608.cpp)
  target_include_directories(shared_test_sim_atecc608 PRIVATE vault/tests shared/tests)
  target_link_libraries(shared_test_sim_atecc608 PRIVATE knd_drivers knd_crypto)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(shared_test_sim_atecc608 PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                            -Wno-sign-conversion -Werror)
  endif()
  add_test(NAME shared_test_sim_atecc608 COMMAND shared_test_sim_atecc608)
endif()
