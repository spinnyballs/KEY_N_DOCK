# Bring-up and self-test firmware (bringup_plan.md §6, decision R4).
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

# E4 (bringup_plan.md §4.4): lets knd_key_bringup lock the Key's ATECC608B. A
# lock is PERMANENT, so no default build has it: common/src/atecc_setup.cpp is
# compiled into the image that needs it, not into the library above.
option(KND_ATECC_LOCK "knd_key_bringup can lock the ATECC608B FOR GOOD (atecc setup / sparetest)" OFF)
if(KND_ATECC_LOCK)
  message(WARNING "KND_ATECC_LOCK is ON: this knd_key_bringup can permanently lock an ATECC608B")
endif()
# Fails when an image or object that must not be able to lock a chip has
# Atecc608::lock_zone() in it, or when one that must have it does not.
set(KND_ATECC_LOCK_CHECK "${CMAKE_CURRENT_SOURCE_DIR}/check_no_lock.cmake" CACHE INTERNAL "")

if(KND_BUILD_HOST_TESTS)
  add_executable(bringup_test_common common/tests/test_bringup_common.cpp)
  target_include_directories(bringup_test_common PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../vault/tests)
  target_link_libraries(bringup_test_common PRIVATE knd_bringup_common knd_vault_core)
  add_test(NAME bringup_test_common COMMAND bringup_test_common)

  # The ATECC608B setup and spare-chip test on the byte-level simulator.
  add_executable(bringup_test_atecc_setup common/tests/test_atecc_setup.cpp common/src/atecc_setup.cpp)
  target_include_directories(bringup_test_atecc_setup PRIVATE
    common/include ${CMAKE_CURRENT_SOURCE_DIR}/../vault/tests ${CMAKE_CURRENT_SOURCE_DIR}/../shared/tests)
  target_compile_definitions(bringup_test_atecc_setup PRIVATE KND_ATECC_LOCK=1)
  target_link_libraries(bringup_test_atecc_setup PRIVATE knd_vault_core knd_drivers)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(bringup_test_atecc_setup PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                            -Wno-sign-conversion -Werror)
  endif()
  add_test(NAME bringup_test_atecc_setup COMMAND bringup_test_atecc_setup)

  # `atecc cuttest`, in a build that can't lock a chip.
  add_executable(bringup_test_atecc_cuttest common/tests/test_atecc_cuttest.cpp common/src/atecc_setup.cpp)
  target_include_directories(bringup_test_atecc_cuttest PRIVATE
    common/include ${CMAKE_CURRENT_SOURCE_DIR}/../vault/tests ${CMAKE_CURRENT_SOURCE_DIR}/../shared/tests)
  target_link_libraries(bringup_test_atecc_cuttest PRIVATE knd_vault_core knd_drivers)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(bringup_test_atecc_cuttest PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                              -Wno-sign-conversion -Werror)
  endif()
  add_test(NAME bringup_test_atecc_cuttest COMMAND bringup_test_atecc_cuttest)

  # Only the driver itself and atecc_setup.cpp may name the lock command.
  add_test(NAME bringup_test_lock_callers
           COMMAND ${CMAKE_COMMAND} -DSOURCES=${CMAKE_CURRENT_SOURCE_DIR}/.. -P ${KND_ATECC_LOCK_CHECK})
endif()
