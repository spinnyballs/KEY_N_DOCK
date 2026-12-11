#pragma once
// Minimal SEGGER RTT console (decision R3 in rev_a_bringup_plan.md: the Key's
// STM32 has no USB or spare UART, so test output goes over SWD). Compatible
// with J-Link RTT Viewer, OpenOCD `rtt` and probe-rs: one up channel (target
// -> host, 1 KB, drops on overflow, never blocks) and one down channel
// (host -> target, 64 B) for the bring-up command shell.
//
// Only compiled in when KND_RTT is defined (debug / bring-up builds). Never
// print secrets: vault data, PINs, keys, words or keystrokes.
#include <cstddef>

namespace knd::rtt {

void init() noexcept;
void write(const char* s, std::size_t len) noexcept;
void print(const char* s) noexcept;
void printf(const char* fmt, ...) noexcept __attribute__((format(printf, 1, 2)));
// Returns the next byte from the host, or -1.
int read_byte() noexcept;

}  // namespace knd::rtt
