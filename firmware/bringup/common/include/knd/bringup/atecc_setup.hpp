#pragma once
// Bench tool for the Key's ATECC608B (U12), bring-up E4: shows the planned
// config, writes and locks it, fills and locks the data zone, runs the
// spare-chip measurements the PIN try limit rests on, and keeps a spare chip
// writing while somebody pulls its supply.
// Slot plan: knd/drivers/atecc608_plan.hpp. Protocol: knd/vault/atecc_limit.hpp.
//
// A lock is PERMANENT and one wrong byte ruins the chip, so:
// - The two setup steps and the spare test only exist with KND_ATECC_LOCK
//   (CMake option, default off). Nothing else in the firmware calls
//   Atecc608::lock_zone(); bringup/check_no_lock.cmake keeps it that way.
// - Each of them wants the chip's serial number typed in, and the config lock
//   the CRC of the plan as well: an old image has an old plan.
// - A lock is only sent after everything that can be read back was read back
//   and compared, and always with a CRC the chip checks against its own bytes.
// - Any bus error or surprise stops before the lock. Both steps can be run
//   again, also after a power cut.
//
// Hardware-free: the chip, the random numbers, the clock and the console come
// from the caller. No secret is printed or kept.

#include <cstddef>
#include <cstdint>

#include "knd/drivers/atecc608.hpp"

namespace knd::bringup {

struct AteccBench {
  drv::Atecc608& se;
  void (*print)(const char* line);  // one line without its end, up to 119 characters
  bool (*random)(std::uint8_t* out, std::size_t len);  // true random bytes; false = don't use them
  std::uint32_t (*now_ms)();
};

// `plan`: the 128 config bytes, every byte the setup would change (offset, old
// -> new), a CRC of the settings to compare two chips by, and whether this is
// an untouched chip. Changes nothing.
// false: no usable answer from the chip.
bool atecc_show_plan(const AteccBench& b) noexcept;

// The by-hand test CUT, for a spare chip that is set up. Can't lock anything.
// Hands the chip over to a test owner and back, `rounds` times, through the same
// code as the product, and prints a running number; the supply is pulled
// somewhere in between and the test started again. Each start looks first what
// the cut has left: does slot 2 still answer the same, does one of the owner
// slots still prove its key, can AteccLimit repair the rest. `before`: the 8 hex
// digits an earlier start printed for slot 2, or nullptr. Refuses a chip that has
// neither the factory key nor the test owner's; that one stays as it is.
// true: the chip was in order (or repaired) and all rounds went through.
inline constexpr unsigned kCutRounds = 100U;
bool atecc_cuttest(const AteccBench& b, const char* before, unsigned rounds = kCutRounds) noexcept;

#if defined(KND_ATECC_LOCK)
// `serial`: the 18 hex digits `atecc` prints. All three return true only when
// everything was as it should be, and print what happened either way.

// PERMANENT. Writes the planned config bytes, compares all 128, locks the
// config zone. `plan_crc`: the planned CRC as `atecc plan` prints it, 4 hex
// digits with or without 0x. Missing (nullptr) or wrong: nothing is written.
bool atecc_setup_config(const AteccBench& b, const char* serial, const char* plan_crc) noexcept;

// PERMANENT. Fills every slot and the OTP zone, locks them, and checks the
// finished chip: each key by using it, 10 tries that answer and an 11th that
// doesn't. On a chip that is locked already it only does the check, and can't
// compare slot 2 any more. It needs no CRC: it compares every setting itself.
bool atecc_setup_data(const AteccBench& b, const char* serial) noexcept;

// The measurements that must pass on a spare chip before a real one is locked
// (P numbers: docs/security/atecc_try_limit.md). Uses up about 450 of the
// chip's 2,097,151 counts and leaves it with the factory key and 10 tries.
bool atecc_sparetest(const AteccBench& b, const char* serial) noexcept;
#endif

}  // namespace knd::bringup
