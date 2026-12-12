# Bring-up and self-test firmware (rev_a_bringup_plan.md §6, decision R4).
# Portable shell + IR calibration codec, host-tested; the chip images are
# built by the Vault (stm32l431) and Dock (rp2040) target builds:
#   key_bringup  -> vault/CMakeLists.txt  (knd_key_bringup.elf/.hex)
#   dock_bringup -> dock/target/rp2040    (knd_dock_bringup.uf2)
#   comms        -> comms/zephyr with -DEXTRA_CONF_FILE=bringup.conf

add_library(knd_bringup_common STATIC
  common/src/shell.cpp
  common/src/ir_cal.cpp
)
target_include_directories(knd_bringup_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/common/include")
target_link_libraries(knd_bringup_common PUBLIC knd_shared)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(knd_bringup_common PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                    -Wno-sign-conversion -Werror)
endif()

if(KND_BUILD_HOST_TESTS)
  add_executable(bringup_test_common common/tests/test_bringup_common.cpp)
  target_include_directories(bringup_test_common PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../vault/tests)
  target_link_libraries(bringup_test_common PRIVATE knd_bringup_common knd_vault_core)
  add_test(NAME bringup_test_common COMMAND bringup_test_common)
endif()
