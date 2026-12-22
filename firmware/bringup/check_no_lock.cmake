# Keeps the ATECC608B lock out of everything but the bring-up lock image.
# Run with cmake -P, in one of two ways:
#
#   -DSOURCES=<firmware dir>
#       Only shared/.../atecc608.{hpp,cpp} and bringup/common/src/atecc_setup.cpp
#       may name lock_zone or kOpLock. Tests are not looked at.
#   -DNM=<nm> -DFILES=<elf or object files> [-DWANT_LOCK=ON]
#       The symbol lock_zone must be absent (or present, with WANT_LOCK).

cmake_minimum_required(VERSION 3.20)

if(SOURCES)
  file(GLOB_RECURSE _all RELATIVE "${SOURCES}" "${SOURCES}/*.cpp" "${SOURCES}/*.hpp" "${SOURCES}/*.c" "${SOURCES}/*.h")
  set(_allowed
    shared/include/knd/drivers/atecc608.hpp
    shared/src/atecc608.cpp
    bringup/common/include/knd/bringup/atecc_setup.hpp  # comment only
    bringup/common/src/atecc_setup.cpp)
  set(_seen 0)
  foreach(_f IN LISTS _all)
    if(_f MATCHES "(^|/)(tests|build[^/]*|out)/")
      continue()
    endif()
    math(EXPR _seen "${_seen} + 1")
    file(STRINGS "${SOURCES}/${_f}" _hits REGEX "lock_zone|kOpLock")
    if(_hits AND NOT _f IN_LIST _allowed)
      message(FATAL_ERROR "${_f} names the ATECC608B lock command; only atecc_setup.cpp may: ${_hits}")
    endif()
  endforeach()
  if(_seen LESS 20)
    message(FATAL_ERROR "only ${_seen} source files under ${SOURCES}: wrong directory?")
  endif()
  message(STATUS "${_seen} source files: nobody else can lock an ATECC608B")
  return()
endif()

if(NOT NM OR NOT FILES)
  message(FATAL_ERROR "needs -DSOURCES, or -DNM and -DFILES")
endif()
foreach(_f IN LISTS FILES)
  execute_process(COMMAND "${NM}" "${_f}" OUTPUT_VARIABLE _symbols RESULT_VARIABLE _rc)
  if(NOT _rc EQUAL 0 OR _symbols STREQUAL "")
    message(FATAL_ERROR "${NM} ${_f} failed (${_rc})")
  endif()
  string(FIND "${_symbols}" "lock_zone" _at)
  if(WANT_LOCK AND _at EQUAL -1)
    message(FATAL_ERROR "${_f} should be able to lock an ATECC608B, but has no lock_zone")
  elseif(NOT WANT_LOCK AND NOT _at EQUAL -1)
    message(FATAL_ERROR "${_f} contains Atecc608::lock_zone: this image must not be able to lock a chip")
  endif()
endforeach()
