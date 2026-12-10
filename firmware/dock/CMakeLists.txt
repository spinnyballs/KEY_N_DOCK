# RP2040 Optical Dock firmware core (issue #10).
# Host build: hardware-independent core + unit tests, incl. interop tests that
# run the Key's real Vault code (knd_vault_core) against the Dock.
# Target build (Pico SDK) is not wired up yet; see README.md.

add_library(knd_dock_core STATIC
  src/ir_frame.cpp
  src/ir_layout.cpp
  src/storage.cpp
  src/snapshots.cpp
  src/restore.cpp
  src/dock_app.cpp
  src/board_rev_a.cpp
)
target_include_directories(knd_dock_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(knd_dock_core PUBLIC knd_shared knd_vault_core)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(knd_dock_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                               -Wno-sign-conversion -Werror)
  if(KND_SANITIZE)
    target_compile_options(knd_dock_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(knd_dock_core PUBLIC -fsanitize=address,undefined)
  endif()
endif()

# Compile-only check of the RP2040 target skeleton (stub drivers). Never run.
add_library(knd_dock_target_compile_check OBJECT target/rp2040/dock_main.cpp)
target_link_libraries(knd_dock_target_compile_check PRIVATE knd_dock_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(knd_dock_target_compile_check PRIVATE -Wall -Wextra -Werror)
endif()

if(KND_BUILD_HOST_TESTS)
  foreach(t test_ir test_storage test_backup test_restore test_checkin_pair test_interop test_key_pairing test_key_app)
    add_executable(dock_${t} tests/${t}.cpp)
    target_include_directories(dock_${t} PRIVATE tests ${CMAKE_CURRENT_SOURCE_DIR}/../vault/tests)
    target_link_libraries(dock_${t} PRIVATE knd_dock_core)
    add_test(NAME dock_${t} COMMAND dock_${t})
  endforeach()
  # The interop test also links the Key firmware.
  target_link_libraries(dock_test_interop PRIVATE knd_vault_core)
  target_link_libraries(dock_test_key_pairing PRIVATE knd_vault_core)
  target_link_libraries(dock_test_key_app PRIVATE knd_vault_core)
endif()
