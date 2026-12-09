#include "knd/vault/crypto.hpp"

#include <cstring>

namespace knd::crypto {
namespace {

inline std::uint32_t rotr(std::uint32_t x, unsigned n) noexcept { return (x >> n) | (x << (32U - n)); }
inline std::uint32_t rotl(std::uint32_t x, unsigned n) noexcept { return (x << n) | (x >> (32U - n)); }

inline std::uint32_t load_be32(const std::uint8_t* p) noexcept {
  return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
         (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}
inline void store_be32(std::uint8_t* p, std::uint32_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v >> 24);
  p[1] = static_cast<std::uint8_t>(v >> 16);
  p[2] = static_cast<std::uint8_t>(v >> 8);
  p[3] = static_cast<std::uint8_t>(v);
}
inline std::uint32_t load_le32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
inline void store_le32(std::uint8_t* p, std::uint32_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v);
  p[1] = static_cast<std::uint8_t>(v >> 8);
  p[2] = static_cast<std::uint8_t>(v >> 16);
  p[3] = static_cast<std::uint8_t>(v >> 24);
}
inline void store_le64(std::uint8_t* p, std::uint64_t v) noexcept {
  store_le32(p, static_cast<std::uint32_t>(v));
  store_le32(p + 4, static_cast<std::uint32_t>(v >> 32));
}

// ------------------------------------------------------------------ SHA-256
constexpr std::uint32_t kK256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

void sha256_compress(std::uint32_t h[8], const std::uint8_t block[64]) noexcept {
  std::uint32_t w[64];
  for (int i = 0; i < 16; ++i) w[i] = load_be32(block + 4 * i);
  for (int i = 16; i < 64; ++i) {
    const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
  for (int i = 0; i < 64; ++i) {
    const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    const std::uint32_t ch = (e & f) ^ (~e & g);
    const std::uint32_t t1 = hh + S1 + ch + kK256[i] + w[i];
    const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    const std::uint32_t t2 = S0 + maj;
    hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  wipe(w, sizeof(w));
}

// ------------------------------------------------------------------ SHA-1
void sha1_compress(std::uint32_t h[5], const std::uint8_t block[64]) noexcept {
  std::uint32_t w[80];
  for (int i = 0; i < 16; ++i) w[i] = load_be32(block + 4 * i);
  for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
  for (int i = 0; i < 80; ++i) {
    std::uint32_t f, k;
    if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999U; }
    else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1U; }
    else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCU; }
    else { f = b ^ c ^ d; k = 0xCA62C1D6U; }
    const std::uint32_t t = rotl(a, 5) + f + e + k + w[i];
    e = d; d = c; c = rotl(b, 30); b = a; a = t;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
  wipe(w, sizeof(w));
}

// Shared Merkle–Damgård buffering for SHA-1/SHA-256 (both 64 B blocks, BE length).
template <typename Compress, typename H>
void md_update(H* h, std::uint8_t* buf, std::size_t& buf_len, std::uint64_t& total,
               const std::uint8_t* data, std::size_t len, Compress compress) noexcept {
  total += len;
  while (len > 0) {
    const std::size_t take = (64U - buf_len) < len ? (64U - buf_len) : len;
    std::memcpy(buf + buf_len, data, take);
    buf_len += take;
    data += take;
    len -= take;
    if (buf_len == 64U) {
      compress(h, buf);
      buf_len = 0;
    }
  }
}

template <typename Compress, typename H>
void md_final(H* h, std::uint8_t* buf, std::size_t buf_len, std::uint64_t total,
              Compress compress) noexcept {
  const std::uint64_t bits = total * 8U;
  buf[buf_len++] = 0x80U;
  if (buf_len > 56U) {
    std::memset(buf + buf_len, 0, 64U - buf_len);
    compress(h, buf);
    buf_len = 0;
  }
  std::memset(buf + buf_len, 0, 56U - buf_len);
  store_be32(buf + 56, static_cast<std::uint32_t>(bits >> 32));
  store_be32(buf + 60, static_cast<std::uint32_t>(bits));
  compress(h, buf);
}

}  // namespace

// ------------------------------------------------------------------ utilities
bool ct_equal(const std::uint8_t* a, const std::uint8_t* b, std::size_t len) noexcept {
  std::uint8_t diff = 0;
  for (std::size_t i = 0; i < len; ++i) diff = static_cast<std::uint8_t>(diff | (a[i] ^ b[i]));
  // Map 0 -> true without a data-dependent branch on individual bytes.
  return static_cast<std::uint32_t>(diff) == 0U;
}

void wipe(void* p, std::size_t len) noexcept {
  auto* v = static_cast<volatile std::uint8_t*>(p);
  for (std::size_t i = 0; i < len; ++i) v[i] = 0U;
}

// ------------------------------------------------------------------ SHA-256
void Sha256::init() noexcept {
  static constexpr std::uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                          0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  std::memcpy(h, iv, sizeof(h));
  total = 0;
  buf_len = 0;
}
void Sha256::update(const std::uint8_t* data, std::size_t len) noexcept {
  md_update(h, buf, buf_len, total, data, len, sha256_compress);
}
void Sha256::final(std::uint8_t out[kSha256Bytes]) noexcept {
  md_final(h, buf, buf_len, total, sha256_compress);
  for (int i = 0; i < 8; ++i) store_be32(out + 4 * i, h[i]);
  wipe(this, sizeof(*this));
}
void sha256(const std::uint8_t* data, std::size_t len, std::uint8_t out[kSha256Bytes]) noexcept {
  Sha256 s;
  s.init();
  s.update(data, len);
  s.final(out);
}

// ------------------------------------------------------------------ SHA-1
void Sha1::init() noexcept {
  h[0] = 0x67452301U; h[1] = 0xEFCDAB89U; h[2] = 0x98BADCFEU; h[3] = 0x10325476U; h[4] = 0xC3D2E1F0U;
  total = 0;
  buf_len = 0;
}
void Sha1::update(const std::uint8_t* data, std::size_t len) noexcept {
  md_update(h, buf, buf_len, total, data, len, sha1_compress);
}
void Sha1::final(std::uint8_t out[kSha1Bytes]) noexcept {
  md_final(h, buf, buf_len, total, sha1_compress);
  for (int i = 0; i < 5; ++i) store_be32(out + 4 * i, h[i]);
  wipe(this, sizeof(*this));
}

// ------------------------------------------------------------------ HMAC
void HmacSha256::init(const std::uint8_t* key, std::size_t key_len) noexcept {
  std::uint8_t k[kSha256Block] = {};
  if (key_len > kSha256Block) {
    sha256(key, key_len, k);
  } else {
    std::memcpy(k, key, key_len);
  }
  std::uint8_t pad[kSha256Block];
  for (std::size_t i = 0; i < kSha256Block; ++i) pad[i] = static_cast<std::uint8_t>(k[i] ^ 0x36U);
  inner.init();
  inner.update(pad, sizeof(pad));
  for (std::size_t i = 0; i < kSha256Block; ++i) pad[i] = static_cast<std::uint8_t>(k[i] ^ 0x5cU);
  outer.init();
  outer.update(pad, sizeof(pad));
  wipe(k, sizeof(k));
  wipe(pad, sizeof(pad));
}
void HmacSha256::update(const std::uint8_t* data, std::size_t len) noexcept { inner.update(data, len); }
void HmacSha256::final(std::uint8_t out[kSha256Bytes]) noexcept {
  std::uint8_t ih[kSha256Bytes];
  inner.final(ih);
  outer.update(ih, sizeof(ih));
  outer.final(out);
  wipe(ih, sizeof(ih));
}

void hmac_sha256(const std::uint8_t* key, std::size_t key_len, const std::uint8_t* msg,
                 std::size_t msg_len, std::uint8_t out[kSha256Bytes]) noexcept {
  HmacSha256 m;
  m.init(key, key_len);
  m.update(msg, msg_len);
  m.final(out);
}

void hmac_sha1(const std::uint8_t* key, std::size_t key_len, const std::uint8_t* msg,
               std::size_t msg_len, std::uint8_t out[kSha1Bytes]) noexcept {
  std::uint8_t k[64] = {};
  if (key_len > 64U) {
    Sha1 s;
    s.init();
    s.update(key, key_len);
    s.final(k);
  } else {
    std::memcpy(k, key, key_len);
  }
  std::uint8_t pad[64];
  std::uint8_t ih[kSha1Bytes];
  Sha1 s;
  for (int i = 0; i < 64; ++i) pad[i] = static_cast<std::uint8_t>(k[i] ^ 0x36U);
  s.init();
  s.update(pad, 64);
  s.update(msg, msg_len);
  s.final(ih);
  for (int i = 0; i < 64; ++i) pad[i] = static_cast<std::uint8_t>(k[i] ^ 0x5cU);
  s.init();
  s.update(pad, 64);
  s.update(ih, sizeof(ih));
  s.final(out);
  wipe(k, sizeof(k));
  wipe(pad, sizeof(pad));
  wipe(ih, sizeof(ih));
}

void pbkdf2_sha256(const std::uint8_t* password, std::size_t password_len,
                   const std::uint8_t* salt, std::size_t salt_len, std::uint32_t iterations,
                   std::uint8_t* out, std::size_t out_len) noexcept {
  HmacSha256 base;
  base.init(password, password_len);
  std::uint32_t block_index = 1;
  while (out_len > 0) {
    std::uint8_t ctr[4];
    store_be32(ctr, block_index++);
    std::uint8_t u[kSha256Bytes];
    std::uint8_t t[kSha256Bytes];
    HmacSha256 m = base;
    m.update(salt, salt_len);
    m.update(ctr, 4);
    m.final(u);
    std::memcpy(t, u, sizeof(t));
    for (std::uint32_t i = 1; i < iterations; ++i) {
      m = base;
      m.update(u, sizeof(u));
      m.final(u);
      for (std::size_t j = 0; j < sizeof(t); ++j) t[j] ^= u[j];
    }
    const std::size_t take = out_len < sizeof(t) ? out_len : sizeof(t);
    std::memcpy(out, t, take);
    out += take;
    out_len -= take;
    wipe(u, sizeof(u));
    wipe(t, sizeof(t));
  }
  wipe(&base, sizeof(base));
}

// ------------------------------------------------------------------ ChaCha20
namespace {
inline void qr(std::uint32_t& a, std::uint32_t& b, std::uint32_t& c, std::uint32_t& d) noexcept {
  a += b; d ^= a; d = rotl(d, 16);
  c += d; b ^= c; b = rotl(b, 12);
  a += b; d ^= a; d = rotl(d, 8);
  c += d; b ^= c; b = rotl(b, 7);
}

void chacha20_block(const std::uint8_t key[32], const std::uint8_t nonce[12], std::uint32_t counter,
                    std::uint8_t out[64]) noexcept {
  std::uint32_t s[16];
  s[0] = 0x61707865U; s[1] = 0x3320646eU; s[2] = 0x79622d32U; s[3] = 0x6b206574U;
  for (int i = 0; i < 8; ++i) s[4 + i] = load_le32(key + 4 * i);
  s[12] = counter;
  for (int i = 0; i < 3; ++i) s[13 + i] = load_le32(nonce + 4 * i);
  std::uint32_t x[16];
  std::memcpy(x, s, sizeof(x));
  for (int i = 0; i < 10; ++i) {
    qr(x[0], x[4], x[8], x[12]); qr(x[1], x[5], x[9], x[13]);
    qr(x[2], x[6], x[10], x[14]); qr(x[3], x[7], x[11], x[15]);
    qr(x[0], x[5], x[10], x[15]); qr(x[1], x[6], x[11], x[12]);
    qr(x[2], x[7], x[8], x[13]); qr(x[3], x[4], x[9], x[14]);
  }
  for (int i = 0; i < 16; ++i) store_le32(out + 4 * i, x[i] + s[i]);
  wipe(s, sizeof(s));
  wipe(x, sizeof(x));
}
}  // namespace

void chacha20_xor(const std::uint8_t key[32], const std::uint8_t nonce[12], std::uint32_t counter,
                  const std::uint8_t* in, std::uint8_t* out, std::size_t len) noexcept {
  std::uint8_t ks[64];
  while (len > 0) {
    chacha20_block(key, nonce, counter++, ks);
    const std::size_t take = len < 64U ? len : 64U;
    for (std::size_t i = 0; i < take; ++i) out[i] = static_cast<std::uint8_t>(in[i] ^ ks[i]);
    in += take;
    out += take;
    len -= take;
  }
  wipe(ks, sizeof(ks));
}

// ------------------------------------------------------------------ Poly1305 (26-bit limbs, "donna-32")
namespace {
struct Poly1305 {
  std::uint32_t r[5];
  std::uint32_t h[5];
  std::uint32_t pad[4];

  void init(const std::uint8_t key[32]) noexcept {
    r[0] = (load_le32(key + 0)) & 0x3ffffffU;
    r[1] = (load_le32(key + 3) >> 2) & 0x3ffff03U;
    r[2] = (load_le32(key + 6) >> 4) & 0x3ffc0ffU;
    r[3] = (load_le32(key + 9) >> 6) & 0x3f03fffU;
    r[4] = (load_le32(key + 12) >> 8) & 0x00fffffU;
    for (auto& v : h) v = 0;
    for (int i = 0; i < 4; ++i) pad[i] = load_le32(key + 16 + 4 * i);
  }

  void block(const std::uint8_t m[16], std::uint32_t hibit) noexcept {
    const std::uint32_t r0 = r[0], r1 = r[1], r2 = r[2], r3 = r[3], r4 = r[4];
    const std::uint32_t s1 = r1 * 5U, s2 = r2 * 5U, s3 = r3 * 5U, s4 = r4 * 5U;
    std::uint32_t h0 = h[0], h1 = h[1], h2 = h[2], h3 = h[3], h4 = h[4];
    h0 += (load_le32(m + 0)) & 0x3ffffffU;
    h1 += (load_le32(m + 3) >> 2) & 0x3ffffffU;
    h2 += (load_le32(m + 6) >> 4) & 0x3ffffffU;
    h3 += (load_le32(m + 9) >> 6) & 0x3ffffffU;
    h4 += (load_le32(m + 12) >> 8) | hibit;
    using u64 = std::uint64_t;
    const u64 d0 = (u64)h0 * r0 + (u64)h1 * s4 + (u64)h2 * s3 + (u64)h3 * s2 + (u64)h4 * s1;
    u64 d1 = (u64)h0 * r1 + (u64)h1 * r0 + (u64)h2 * s4 + (u64)h3 * s3 + (u64)h4 * s2;
    u64 d2 = (u64)h0 * r2 + (u64)h1 * r1 + (u64)h2 * r0 + (u64)h3 * s4 + (u64)h4 * s3;
    u64 d3 = (u64)h0 * r3 + (u64)h1 * r2 + (u64)h2 * r1 + (u64)h3 * r0 + (u64)h4 * s4;
    u64 d4 = (u64)h0 * r4 + (u64)h1 * r3 + (u64)h2 * r2 + (u64)h3 * r1 + (u64)h4 * r0;
    std::uint32_t c = static_cast<std::uint32_t>(d0 >> 26); h0 = static_cast<std::uint32_t>(d0) & 0x3ffffffU;
    d1 += c; c = static_cast<std::uint32_t>(d1 >> 26); h1 = static_cast<std::uint32_t>(d1) & 0x3ffffffU;
    d2 += c; c = static_cast<std::uint32_t>(d2 >> 26); h2 = static_cast<std::uint32_t>(d2) & 0x3ffffffU;
    d3 += c; c = static_cast<std::uint32_t>(d3 >> 26); h3 = static_cast<std::uint32_t>(d3) & 0x3ffffffU;
    d4 += c; c = static_cast<std::uint32_t>(d4 >> 26); h4 = static_cast<std::uint32_t>(d4) & 0x3ffffffU;
    h0 += c * 5U; c = h0 >> 26; h0 &= 0x3ffffffU;
    h1 += c;
    h[0] = h0; h[1] = h1; h[2] = h2; h[3] = h3; h[4] = h4;
  }

  // Absorb data with zero padding to a 16 B boundary (the AEAD construction).
  void update_padded(const std::uint8_t* m, std::size_t len) noexcept {
    while (len >= 16U) {
      block(m, 1U << 24);
      m += 16;
      len -= 16;
    }
    if (len > 0) {
      std::uint8_t tmp[16] = {};
      std::memcpy(tmp, m, len);
      block(tmp, 1U << 24);
      wipe(tmp, sizeof(tmp));
    }
  }

  // Absorb a raw message (final partial block gets the 0x01 terminator).
  void update_raw(const std::uint8_t* m, std::size_t len) noexcept {
    while (len >= 16U) {
      block(m, 1U << 24);
      m += 16;
      len -= 16;
    }
    if (len > 0) {
      std::uint8_t tmp[16] = {};
      std::memcpy(tmp, m, len);
      tmp[len] = 1U;
      block(tmp, 0U);
      wipe(tmp, sizeof(tmp));
    }
  }

  void finish(std::uint8_t tag[16]) noexcept {
    std::uint32_t h0 = h[0], h1 = h[1], h2 = h[2], h3 = h[3], h4 = h[4];
    std::uint32_t c = h1 >> 26; h1 &= 0x3ffffffU;
    h2 += c; c = h2 >> 26; h2 &= 0x3ffffffU;
    h3 += c; c = h3 >> 26; h3 &= 0x3ffffffU;
    h4 += c; c = h4 >> 26; h4 &= 0x3ffffffU;
    h0 += c * 5U; c = h0 >> 26; h0 &= 0x3ffffffU;
    h1 += c;
    // compute h + -p
    std::uint32_t g0 = h0 + 5U; c = g0 >> 26; g0 &= 0x3ffffffU;
    std::uint32_t g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffffU;
    std::uint32_t g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffffU;
    std::uint32_t g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffffU;
    std::uint32_t g4 = h4 + c - (1U << 26);
    // select h if h < p, or h + -p if h >= p (constant time)
    std::uint32_t mask = (g4 >> 31) - 1U;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0; h1 = (h1 & mask) | g1; h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3; h4 = (h4 & mask) | g4;
    // h = h % 2^128
    h0 = (h0 | (h1 << 26));
    h1 = ((h1 >> 6) | (h2 << 20));
    h2 = ((h2 >> 12) | (h3 << 14));
    h3 = ((h3 >> 18) | (h4 << 8));
    // tag = (h + pad) % 2^128
    std::uint64_t f = static_cast<std::uint64_t>(h0) + pad[0]; h0 = static_cast<std::uint32_t>(f);
    f = static_cast<std::uint64_t>(h1) + pad[1] + (f >> 32); h1 = static_cast<std::uint32_t>(f);
    f = static_cast<std::uint64_t>(h2) + pad[2] + (f >> 32); h2 = static_cast<std::uint32_t>(f);
    f = static_cast<std::uint64_t>(h3) + pad[3] + (f >> 32); h3 = static_cast<std::uint32_t>(f);
    store_le32(tag + 0, h0);
    store_le32(tag + 4, h1);
    store_le32(tag + 8, h2);
    store_le32(tag + 12, h3);
    wipe(this, sizeof(*this));
  }
};

void aead_tag(const std::uint8_t key[32], const std::uint8_t nonce[12], const std::uint8_t* aad,
              std::size_t aad_len, const std::uint8_t* ct, std::size_t len,
              std::uint8_t tag[16]) noexcept {
  std::uint8_t otk[64];
  chacha20_block(key, nonce, 0, otk);
  Poly1305 p;
  p.init(otk);
  p.update_padded(aad, aad_len);
  p.update_padded(ct, len);
  std::uint8_t lens[16];
  store_le64(lens, aad_len);
  store_le64(lens + 8, len);
  p.update_raw(lens, sizeof(lens));
  p.finish(tag);
  wipe(otk, sizeof(otk));
}
}  // namespace

void poly1305(const std::uint8_t key[32], const std::uint8_t* msg, std::size_t len,
              std::uint8_t tag[16]) noexcept {
  Poly1305 p;
  p.init(key);
  p.update_raw(msg, len);
  p.finish(tag);
}

void aead_seal(const std::uint8_t key[kAeadKeyBytes], const std::uint8_t nonce[kAeadNonceBytes],
               const std::uint8_t* aad, std::size_t aad_len, const std::uint8_t* pt,
               std::size_t len, std::uint8_t* ct, std::uint8_t tag[kAeadTagBytes]) noexcept {
  chacha20_xor(key, nonce, 1, pt, ct, len);
  aead_tag(key, nonce, aad, aad_len, ct, len, tag);
}

bool aead_open(const std::uint8_t key[kAeadKeyBytes], const std::uint8_t nonce[kAeadNonceBytes],
               const std::uint8_t* aad, std::size_t aad_len, const std::uint8_t* ct,
               std::size_t len, const std::uint8_t tag[kAeadTagBytes], std::uint8_t* pt) noexcept {
  std::uint8_t expect[kAeadTagBytes];
  aead_tag(key, nonce, aad, aad_len, ct, len, expect);
  const bool ok = ct_equal(expect, tag, kAeadTagBytes);
  wipe(expect, sizeof(expect));
  if (!ok) {
    wipe(pt, len);
    return false;
  }
  chacha20_xor(key, nonce, 1, ct, pt, len);
  return true;
}

}  // namespace knd::crypto
