cmake_minimum_required(VERSION 3.20)
project(key_n_dock_firmware LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(knd_shared INTERFACE)
target_include_directories(knd_shared INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/shared/include"
)

option(KND_BUILD_HOST_TESTS "Build host-side unit tests for shared C++17 core" ON)

if(KND_BUILD_HOST_TESTS)
  enable_testing()
endif()

add_subdirectory(vault)
add_subdirectory(dock)
add_subdirectory(comms)

if(KND_BUILD_HOST_TESTS)
  enable_testing()
  add_executable(test_protocols
    shared/tests/test_protocols.cpp
  )
  target_link_libraries(test_protocols PRIVATE knd_shared)
  add_test(NAME test_protocols COMMAND test_protocols)
endif()
