# STM32L431 Vault firmware core (issue #8).
# Host build: hardware-independent core + unit tests (gcc/clang/MSVC).
# Target build: KND_TARGET=stm32l431 (see README.md "Build for the chip").

# Crypto primitives are shared with the RP2040 Dock firmware (firmware/dock).
add_library(knd_crypto STATIC src/crypto.cpp)
target_include_directories(knd_crypto PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(knd_crypto PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                            -Wno-sign-conversion -Werror)
endif()

add_library(knd_vault_core STATIC
  src/record_log.cpp
  src/strike_log.cpp
  src/atecc_limit.cpp
  src/vault_store.cpp
  src/vault_session.cpp
  src/entry.cpp
  src/totp.cpp
  src/comms_link.cpp
  src/ir_link.cpp
  src/backup_image.cpp
  src/device_config.cpp
  src/entropy.cpp
  src/dock_link.cpp
  src/bip39.cpp
  src/restore_receiver.cpp
  src/ui/screen.cpp
  src/ui/input.cpp
  src/ui/text_picker.cpp
  src/app.cpp
  src/app_entry.cpp
  src/board_rev_a.cpp
  src/oled_port.cpp
)
target_include_directories(knd_vault_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(knd_vault_core PUBLIC knd_shared knd_crypto knd_drivers)

option(KND_SANITIZE "Build host tests with ASan + UBSan (GCC/Clang)" OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(knd_vault_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                -Wno-sign-conversion -Werror)
  if(KND_SANITIZE)
    target_compile_options(knd_crypto PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(knd_crypto PUBLIC -fsanitize=address,undefined)
    target_compile_options(knd_vault_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(knd_vault_core PUBLIC -fsanitize=address,undefined)
  endif()
endif()

set(KND_STM32_SOURCES
  target/stm32l431/stm32l431_hal.cpp
  target/stm32l431/devices.cpp
  target/stm32l431/rtt.cpp
)

if(KND_TARGET STREQUAL "stm32l431")
  option(KND_RTT "SEGGER RTT console over SWD (bring-up builds)" ON)
  option(KND_INSECURE_DEV_BINDER
         "DEV BOARD ONLY: software stand-in for an unlocked ATECC608B (no offline-guessing protection)" OFF)
  # Security D3: the image for a Key that holds real passwords. No RTT, no
  # dev binder, and the vault only runs on a chip at RDP Level 2 with the
  # BOOT0 pin ignored (knd/vault/release_check.hpp).
  option(KND_RELEASE "Release image for real Keys (RDP 2 check, no RTT, no dev binder)" OFF)
  if(KND_RELEASE AND KND_RTT)
    message(FATAL_ERROR "KND_RELEASE needs -DKND_RTT=OFF (RTT is a debug console)")
  endif()
  if(KND_RELEASE AND KND_INSECURE_DEV_BINDER)
    message(FATAL_ERROR "KND_RELEASE cannot use KND_INSECURE_DEV_BINDER")
  endif()
  add_executable(knd_vault_fw
    ${KND_STM32_SOURCES}
    target/stm32l431/startup.cpp
    target/stm32l431/syscalls.cpp
    target/stm32l431/main.cpp
  )
  target_link_libraries(knd_vault_fw PRIVATE knd_vault_core knd_drivers)
  target_compile_options(knd_vault_fw PRIVATE -Wall -Wextra -Werror)
  if(KND_RTT)
    target_compile_definitions(knd_vault_fw PRIVATE KND_RTT=1)
  endif()
  if(KND_RELEASE)
    target_compile_definitions(knd_vault_fw PRIVATE KND_RELEASE=1)
  endif()
  if(KND_INSECURE_DEV_BINDER)
    target_compile_definitions(knd_vault_fw PRIVATE KND_INSECURE_DEV_BINDER=1)
    message(WARNING "KND_INSECURE_DEV_BINDER is ON: this image must never leave the dev bench")
  endif()
  set(_ld "${CMAKE_CURRENT_SOURCE_DIR}/target/stm32l431/stm32l431cc_vault.ld")
  set_target_properties(knd_vault_fw PROPERTIES SUFFIX ".elf" LINK_DEPENDS "${_ld}")
  target_link_options(knd_vault_fw PRIVATE "-T${_ld}" "-Wl,-Map=$<TARGET_FILE_DIR:knd_vault_fw>/knd_vault_fw.map"
                                           "-Wl,--print-memory-usage" "-Wl,--no-warn-rwx-segments")
  add_custom_command(TARGET knd_vault_fw POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:knd_vault_fw> $<TARGET_FILE_DIR:knd_vault_fw>/knd_vault_fw.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:knd_vault_fw> $<TARGET_FILE_DIR:knd_vault_fw>/knd_vault_fw.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:knd_vault_fw>
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DFILES=$<TARGET_FILE:knd_vault_fw> -P ${KND_ATECC_LOCK_CHECK}
    VERBATIM)
  # Bring-up / self-test image (bringup_plan.md §6): RTT console always.
  add_executable(knd_key_bringup
    ${KND_STM32_SOURCES}
    target/stm32l431/startup.cpp
    target/stm32l431/syscalls.cpp
    ../bringup/key/key_bringup.cpp
    ../bringup/common/src/atecc_setup.cpp
  )
  if(KND_ATECC_LOCK)  # option in bringup/CMakeLists.txt
    if(KND_RELEASE)
      message(FATAL_ERROR "KND_RELEASE cannot use KND_ATECC_LOCK")
    endif()
    target_compile_definitions(knd_key_bringup PRIVATE KND_ATECC_LOCK=1)
  endif()
  target_include_directories(knd_key_bringup PRIVATE target/stm32l431)
  target_link_libraries(knd_key_bringup PRIVATE knd_vault_core knd_drivers knd_bringup_common)
  target_compile_definitions(knd_key_bringup PRIVATE KND_RTT=1)
  target_compile_options(knd_key_bringup PRIVATE -Wall -Wextra -Werror)
  set_target_properties(knd_key_bringup PROPERTIES SUFFIX ".elf" LINK_DEPENDS "${_ld}")
  target_link_options(knd_key_bringup PRIVATE "-T${_ld}" "-Wl,--print-memory-usage" "-Wl,--no-warn-rwx-segments")
  add_custom_command(TARGET knd_key_bringup POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:knd_key_bringup> $<TARGET_FILE_DIR:knd_key_bringup>/knd_key_bringup.hex
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:knd_key_bringup>
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DFILES=$<TARGET_FILE:knd_key_bringup> -DWANT_LOCK=${KND_ATECC_LOCK}
            -P ${KND_ATECC_LOCK_CHECK}
    VERBATIM)
elseif(KND_TARGET STREQUAL "host")
  # Compile-only check of the register-level STM32L431 drivers on the host,
  # so they stay compile-ready on machines without the ARM toolchain.
  add_library(knd_vault_target_compile_check OBJECT ${KND_STM32_SOURCES})
  target_link_libraries(knd_vault_target_compile_check PRIVATE knd_vault_core knd_drivers)
  target_compile_definitions(knd_vault_target_compile_check PRIVATE KND_INSECURE_DEV_BINDER=1)
  # ... and of the Key bring-up image and the product main() (RTT on).
  add_library(knd_key_bringup_compile_check OBJECT ../bringup/key/key_bringup.cpp target/stm32l431/main.cpp
                                                   ../bringup/common/src/atecc_setup.cpp)
  target_include_directories(knd_key_bringup_compile_check PRIVATE target/stm32l431)
  target_link_libraries(knd_key_bringup_compile_check PRIVATE knd_vault_core knd_drivers knd_bringup_common)
  target_compile_definitions(knd_key_bringup_compile_check PRIVATE KND_RTT=1)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(knd_key_bringup_compile_check PRIVATE -Wall -Wextra -Werror)
  endif()
  # ... and of the bring-up image that can lock an ATECC608B.
  add_library(knd_key_bringup_atecclock_compile_check OBJECT ../bringup/key/key_bringup.cpp)
  target_include_directories(knd_key_bringup_atecclock_compile_check PRIVATE target/stm32l431)
  target_link_libraries(knd_key_bringup_atecclock_compile_check PRIVATE knd_vault_core knd_drivers knd_bringup_common)
  target_compile_definitions(knd_key_bringup_atecclock_compile_check PRIVATE KND_RTT=1 KND_ATECC_LOCK=1)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(knd_key_bringup_atecclock_compile_check PRIVATE -Wall -Wextra -Werror)
  endif()
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(knd_vault_target_compile_check PRIVATE -Wall -Wextra -Werror)
  endif()
endif()

if(KND_BUILD_HOST_TESTS)
  foreach(t test_crypto test_storage test_totp test_comms test_ir_backup test_restore test_entry
            test_text_picker test_app test_app_entry test_app_monkey test_atecc_limit)
    add_executable(vault_${t} tests/${t}.cpp)
    target_include_directories(vault_${t} PRIVATE tests)
    target_link_libraries(vault_${t} PRIVATE knd_vault_core)
    add_test(NAME vault_${t} COMMAND vault_${t})
  endforeach()
  # The whole PIN try limit: the byte-level chip simulator under the real
  # driver, protocol, vault session and flash code.
  foreach(t test_pin_limit_stack test_pin_limit_cuts test_pin_limit_noise test_chip_swap test_app_monkey_chip)
    add_executable(vault_${t} tests/${t}.cpp)
    target_include_directories(vault_${t} PRIVATE tests ../shared/tests)
    target_link_libraries(vault_${t} PRIVATE knd_vault_core)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(vault_${t} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                -Wno-sign-conversion -Werror
                                                -O1)  # thousands of runs, slow with sanitizers
    endif()
    add_test(NAME vault_${t} COMMAND vault_${t})
  endforeach()
  # OLED power gate and bus selector, with the Key's display adapter
  # (target/stm32l431/devices.cpp is plain C++, no registers).
  add_executable(vault_test_key_oled tests/test_key_oled.cpp target/stm32l431/devices.cpp)
  target_include_directories(vault_test_key_oled PRIVATE tests target/stm32l431)
  target_link_libraries(vault_test_key_oled PRIVATE knd_vault_core knd_drivers)
  add_test(NAME vault_test_key_oled COMMAND vault_test_key_oled)
  # What wakes the Key from STOP2: the line tables and helpers in the board
  # and HAL headers (no registers are touched).
  add_executable(vault_test_key_wake tests/test_key_wake.cpp)
  target_include_directories(vault_test_key_wake PRIVATE tests target/stm32l431)
  target_link_libraries(vault_test_key_wake PRIVATE knd_vault_core knd_drivers)
  add_test(NAME vault_test_key_wake COMMAND vault_test_key_wake)
  # The auto-lock while the Key sleeps: sleep timer arithmetic,
  # App::ms_until_lock(), and whole sleeps with main()'s own steps
  # (target/stm32l431/key_sleep.hpp).
  add_executable(vault_test_key_sleep tests/test_key_sleep.cpp)
  target_include_directories(vault_test_key_sleep PRIVATE tests target/stm32l431)
  target_link_libraries(vault_test_key_sleep PRIVATE knd_vault_core knd_drivers)
  add_test(NAME vault_test_key_sleep COMMAND vault_test_key_sleep)
  # Random numbers: TRNG self-test, mixing, and the ATECC608B as the second
  # source (target/stm32l431/entropy_atecc.hpp) on a simulated I2C bus.
  add_executable(vault_test_entropy tests/test_entropy.cpp)
  target_include_directories(vault_test_entropy PRIVATE tests target/stm32l431)
  find_package(Threads REQUIRED)  # one test looks at a stack of its own
  target_link_libraries(vault_test_entropy PRIVATE knd_vault_core knd_drivers Threads::Threads)
  add_test(NAME vault_test_entropy COMMAND vault_test_entropy)
endif()
