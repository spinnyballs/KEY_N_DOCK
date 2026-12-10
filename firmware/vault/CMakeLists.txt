# STM32L431 Vault firmware core (issue #8).
# Host build: hardware-independent core + unit tests (gcc/clang/MSVC).
# Target build (arm-none-eabi) is not wired up yet; see README.md.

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
  src/vault_store.cpp
  src/vault_session.cpp
  src/totp.cpp
  src/comms_link.cpp
  src/ir_link.cpp
  src/backup_image.cpp
  src/dead_man.cpp
  src/dock_link.cpp
  src/bip39.cpp
  src/restore_receiver.cpp
  src/ui/screen.cpp
  src/ui/input.cpp
  src/app.cpp
  src/board_rev_a.cpp
)
target_include_directories(knd_vault_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(knd_vault_core PUBLIC knd_shared knd_crypto)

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

# Compile-only check of the register-level STM32L431 drivers on the host, so
# they stay compile-ready without an ARM toolchain. Never linked or run.
add_library(knd_vault_target_compile_check OBJECT target/stm32l431/stm32l431_hal.cpp)
target_link_libraries(knd_vault_target_compile_check PRIVATE knd_vault_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(knd_vault_target_compile_check PRIVATE -Wall -Wextra -Werror)
endif()

if(KND_BUILD_HOST_TESTS)
  foreach(t test_crypto test_storage test_totp test_comms test_ir_backup test_restore test_app)
    add_executable(vault_${t} tests/${t}.cpp)
    target_include_directories(vault_${t} PRIVATE tests)
    target_link_libraries(vault_${t} PRIVATE knd_vault_core)
    add_test(NAME vault_${t} COMMAND vault_${t})
  endforeach()
endif()
