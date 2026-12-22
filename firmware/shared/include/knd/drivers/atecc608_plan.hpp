#pragma once
// The one slot plan for the Key's ATECC608B (U12): what each slot is, and the
// config zone bytes that make it so. PERMANENT once locked (bring-up E4).
// Design and reasons: docs/security/atecc_try_limit.md.
//
//   Slot 2  S_bind, HMAC key. Every use costs one count on Counter 0; at the
//           match value the chip refuses. Never written after the data lock.
//   Slot 3  The match value: u32 LE, the same u32 again, 24 bytes of zero.
//           Readable by anyone, written only under slot 7.
//   Slot 4  The owner key K_cm. Whoever proves that he knows it (CheckMac) may
//           use slot 7 once.
//   Slot 5  K_cm once more; it opens slot 1 the same way.
//   Slot 6  IO protection key: random, known to nobody. Only there so that
//           ChipOptions can forbid KDF output on the bus (the KDF command
//           could otherwise be a second way to use slot 2).
//   Slot 7  Write key of slots 3 and 5. A public constant: what protects them
//           is that the chip refuses this key without the proof for slot 4.
//   Slot 1  Write key of slot 4, open after the proof for slot 5.
//   others  closed: secret, never readable, never writable.
//
// Why the proof and not simply secret write keys: an encrypted write shows that
// the host knows the session key in TempKey, and by the chip's documents
// anybody can learn that one: GenDig over the write key, then Nonce with
// param2 = 0x8000, which puts out the new TempKey and leaves its GenDig mark
// alone. A match value could be forged that way. The chip must refuse the
// GenDig itself (KeyConfig.ReqAuth); it forgets the proof after one use.
//
// Neither owner slot authorises its own replacement, so a write that loses
// power half way can be done again with the key in the other one.
//
// Bits: Microchip cryptoauthlib lib/calib/calib_device.h.

#include <cstddef>
#include <cstdint>

namespace knd::drv::atecc_plan {

inline constexpr std::size_t kConfigBytes = 128U;
inline constexpr std::uint8_t kSlotWriter2 = 1U;
inline constexpr std::uint8_t kSlotBind = 2U;
inline constexpr std::uint8_t kSlotMatch = 3U;
inline constexpr std::uint8_t kSlotOwner = 4U;
inline constexpr std::uint8_t kSlotOwner2 = 5U;
inline constexpr std::uint8_t kSlotIoKey = 6U;
inline constexpr std::uint8_t kSlotWriter = 7U;

// Config byte 18: match on, value in kSlotMatch.
inline constexpr std::size_t kOffCountMatch = 18U;
inline constexpr std::uint8_t kCountMatch = static_cast<std::uint8_t>((kSlotMatch << 4) | 1U);

// SlotConfig: ReadKey 0-3, NoMac 4, LimitedUse 5, EncryptRead 6, IsSecret 7,
// WriteKey 8-11, WriteConfig 12-15 (8 = never, 4 = encrypted + MAC).
// NoMac on the owner slots: the MAC command hashes the key the same way as
// CheckMac, so without it the chip could be asked for the proof it wants.
inline constexpr std::size_t kOffSlotConfig = 20U;
constexpr std::uint16_t slot_config(std::uint8_t slot) noexcept {
  switch (slot) {
    case kSlotBind: return 0x8FAFU;    // secret, limited use, never writable
    case kSlotMatch: return 0x470FU;   // clear read, encrypted write under slot 7
    case kSlotOwner: return 0x419FU;   // secret, NoMac, encrypted write under slot 1
    case kSlotOwner2: return 0x479FU;  // secret, NoMac, encrypted write under slot 7
    default: return 0x8F8FU;           // secret, never writable
  }
}

// KeyConfig: KeyType 2-4 (7 = not an ECC key), Lockable 5, ReqRandom 6,
// ReqAuth 7, AuthKey 8-11. ReqRandom: neither a recorded proof nor a recorded
// write can be played back.
inline constexpr std::size_t kOffKeyConfig = 96U;
constexpr std::uint16_t key_config(std::uint8_t slot) noexcept {
  switch (slot) {
    case kSlotOwner:
    case kSlotOwner2: return 0x005CU;
    case kSlotWriter: return 0x04DCU;   // only after a CheckMac with slot 4
    case kSlotWriter2: return 0x05DCU;  // only after a CheckMac with slot 5
    default: return 0x001CU;
  }
}

// KdfIvLoc: 0xF0 switches off a rule that lets a KDF result out in clear, in
// spite of ChipOptions, when two bytes of the message match KdfIvStr. The
// factory value 0 would switch it on for every message that starts with 00 00.
inline constexpr std::size_t kOffKdfIvLoc = 72U;
inline constexpr std::uint8_t kKdfIvOff = 0xF0U;

// ChipOptions: IO protection on (bit 1), KDF output stays in the chip
// (bits 10-11 = 2), IO protection key in kSlotIoKey (bits 12-15).
inline constexpr std::size_t kOffChipOptions = 90U;
inline constexpr std::uint16_t kChipOptions =
    static_cast<std::uint16_t>((1U << 1) | (2U << 10) | (static_cast<unsigned>(kSlotIoKey) << 12));

inline constexpr std::size_t kOffLockValue = 86U;   // data + OTP: 0x55 = unlocked, 0x00 = locked
inline constexpr std::size_t kOffLockConfig = 87U;  // config zone
inline constexpr std::uint8_t kUnlocked = 0x55U;
inline constexpr std::uint8_t kLocked = 0x00U;

// Overwrites exactly the planned bytes (18, 20-51, 72, 90-91, 96-127) in a
// config image read from the chip itself. Everything else stays as the factory set it.
void apply(std::uint8_t cfg[kConfigBytes]) noexcept;

// First byte (0..127) where a planned byte or a byte the plan relies on
// (I2C address, chip mode, use lock, volatile key permission, secure boot,
// slot locks, X.509 format) differs, or -1 if the config is as planned.
// Lock bytes are not looked at, and neither are UserExtra and UserExtraAdd
// (84, 85): anyone on the bus may set those once after the lock, and they mean
// nothing with this ChipMode.
int first_difference(const std::uint8_t cfg[kConfigBytes]) noexcept;

// Is this an untouched generic ATECC608 that apply() may be written to?
// Serial number 01 23 .. , both lock bytes 0x55, both counters at zero, and
// the bytes the plan relies on at their factory values. Returns the first
// offending byte, or -1.
int first_not_factory(const std::uint8_t cfg[kConfigBytes]) noexcept;

}  // namespace knd::drv::atecc_plan
