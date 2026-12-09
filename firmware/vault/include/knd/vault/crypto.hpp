#pragma once
// Minimal, allocation-free crypto primitives for the STM32L431 Vault.
//
// Why ChaCha20-Poly1305 (not AES-256-GCM): protocols.md §1.1 allows either. The
// STM32L431 has no AES peripheral, and a table-based software AES leaks timing
// through cache/flash-accelerator lookups. ChaCha20-Poly1305 is constant time
// in plain C++ (add/rotate/xor only), fits the same 12 B nonce + 16 B tag slot
// layout, and is RFC 8439 standardised. See docs/agent_handoff.md.
//
// All functions are constant time with respect to secret data unless noted.
// Every implementation here is checked against RFC/NIST vectors and against
// Python `cryptography`/`hashlib` cross-check vectors in tests/test_crypto.cpp.
//
// TODO(security review): before production, consider replacing this file's
// implementation with a vetted library (Monocypher, mbedTLS) behind the same API.

#include <cstddef>
#include <cstdint>

namespace knd::crypto {

// ---------------------------------------------------------------- utilities
// Constant-time equality. Returns true when a[0..len) == b[0..len).
bool ct_equal(const std::uint8_t* a, const std::uint8_t* b, std::size_t len) noexcept;

// Volatile wipe the compiler cannot elide (same as knd::vault::secure_zero).
void wipe(void* p, std::size_t len) noexcept;

// ---------------------------------------------------------------- SHA-256
inline constexpr std::size_t kSha256Bytes = 32U;
inline constexpr std::size_t kSha256Block = 64U;

struct Sha256 {
  std::uint32_t h[8];
  std::uint8_t buf[kSha256Block];
  std::uint64_t total;
  std::size_t buf_len;

  void init() noexcept;
  void update(const std::uint8_t* data, std::size_t len) noexcept;
  void final(std::uint8_t out[kSha256Bytes]) noexcept;  // wipes state
};

void sha256(const std::uint8_t* data, std::size_t len, std::uint8_t out[kSha256Bytes]) noexcept;

// ---------------------------------------------------------------- SHA-1 (TOTP only)
inline constexpr std::size_t kSha1Bytes = 20U;

struct Sha1 {
  std::uint32_t h[5];
  std::uint8_t buf[64];
  std::uint64_t total;
  std::size_t buf_len;

  void init() noexcept;
  void update(const std::uint8_t* data, std::size_t len) noexcept;
  void final(std::uint8_t out[kSha1Bytes]) noexcept;  // wipes state
};

// ---------------------------------------------------------------- HMAC
struct HmacSha256 {
  Sha256 inner;
  Sha256 outer;
  void init(const std::uint8_t* key, std::size_t key_len) noexcept;
  void update(const std::uint8_t* data, std::size_t len) noexcept;
  void final(std::uint8_t out[kSha256Bytes]) noexcept;  // wipes state
};

void hmac_sha256(const std::uint8_t* key, std::size_t key_len, const std::uint8_t* msg,
                 std::size_t msg_len, std::uint8_t out[kSha256Bytes]) noexcept;

void hmac_sha1(const std::uint8_t* key, std::size_t key_len, const std::uint8_t* msg,
               std::size_t msg_len, std::uint8_t out[kSha1Bytes]) noexcept;

// PBKDF2-HMAC-SHA256 (RFC 8018). out_len may be any length.
void pbkdf2_sha256(const std::uint8_t* password, std::size_t password_len,
                   const std::uint8_t* salt, std::size_t salt_len, std::uint32_t iterations,
                   std::uint8_t* out, std::size_t out_len) noexcept;

// ---------------------------------------------------------------- ChaCha20-Poly1305 (RFC 8439)
inline constexpr std::size_t kAeadKeyBytes = 32U;
inline constexpr std::size_t kAeadNonceBytes = 12U;
inline constexpr std::size_t kAeadTagBytes = 16U;

void chacha20_xor(const std::uint8_t key[32], const std::uint8_t nonce[12], std::uint32_t counter,
                  const std::uint8_t* in, std::uint8_t* out, std::size_t len) noexcept;

void poly1305(const std::uint8_t key[32], const std::uint8_t* msg, std::size_t len,
              std::uint8_t tag[16]) noexcept;

// Encrypts pt -> ct (may alias) and writes the 16 B tag.
void aead_seal(const std::uint8_t key[kAeadKeyBytes], const std::uint8_t nonce[kAeadNonceBytes],
               const std::uint8_t* aad, std::size_t aad_len, const std::uint8_t* pt,
               std::size_t len, std::uint8_t* ct, std::uint8_t tag[kAeadTagBytes]) noexcept;

// Verifies the tag FIRST (constant time) and only then decrypts ct -> pt.
// On failure pt is left zeroed and false is returned.
[[nodiscard]] bool aead_open(const std::uint8_t key[kAeadKeyBytes],
                             const std::uint8_t nonce[kAeadNonceBytes], const std::uint8_t* aad,
                             std::size_t aad_len, const std::uint8_t* ct, std::size_t len,
                             const std::uint8_t tag[kAeadTagBytes], std::uint8_t* pt) noexcept;

}  // namespace knd::crypto
