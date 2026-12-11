# CMake toolchain file: STM32L431 (Cortex-M4F) with the Arm GNU Toolchain.
#   cmake -S firmware -B firmware/build-vault -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=firmware/cmake/arm-none-eabi-stm32l431.cmake
# arm-none-eabi-gcc must be on PATH, or set ARM_GCC_ROOT to the toolchain folder.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

if(DEFINED ENV{ARM_GCC_ROOT} AND NOT ARM_GCC_ROOT)
  set(ARM_GCC_ROOT "$ENV{ARM_GCC_ROOT}")
endif()
if(ARM_GCC_ROOT)
  set(_bin "${ARM_GCC_ROOT}/bin/")
else()
  set(_bin "")
endif()
if(CMAKE_HOST_WIN32)
  set(_exe ".exe")
else()
  set(_exe "")
endif()

set(CMAKE_C_COMPILER "${_bin}arm-none-eabi-gcc${_exe}")
set(CMAKE_CXX_COMPILER "${_bin}arm-none-eabi-g++${_exe}")
set(CMAKE_ASM_COMPILER "${_bin}arm-none-eabi-gcc${_exe}")
set(CMAKE_OBJCOPY "${_bin}arm-none-eabi-objcopy${_exe}" CACHE FILEPATH "")
set(CMAKE_SIZE "${_bin}arm-none-eabi-size${_exe}" CACHE FILEPATH "")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(_cpu "-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard")
set(CMAKE_C_FLAGS_INIT "${_cpu} -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS_INIT "${_cpu} -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit")
set(CMAKE_ASM_FLAGS_INIT "${_cpu}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${_cpu} -Wl,--gc-sections -specs=nano.specs -specs=nosys.specs")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

set(KND_TARGET "stm32l431" CACHE STRING "Firmware target" FORCE)
