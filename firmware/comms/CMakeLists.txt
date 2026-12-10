# nRF52840 Comms firmware. Only the portable core builds here; the Zephyr
# application in zephyr/ is built with nRF Connect SDK (west) in Phase B.
add_library(knd_comms_core STATIC src/comms_core.c)
target_include_directories(knd_comms_core PUBLIC include)
set_target_properties(knd_comms_core PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(knd_comms_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
endif()

if(KND_BUILD_HOST_TESTS)
  add_executable(comms_test_core tests/test_comms_core.cpp)
  target_include_directories(comms_test_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../vault/tests)
  target_link_libraries(comms_test_core PRIVATE knd_comms_core knd_vault_core)
  add_test(NAME comms_test_core COMMAND comms_test_core)
endif()
if(KND_SANITIZE AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(knd_comms_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(knd_comms_core PUBLIC -fsanitize=address,undefined)
endif()
