#include <cstdint>
#include <cstring>

#include "check.hpp"
#include "crypto_vectors.hpp"
#include "knd/vault/crypto.hpp"

using namespace knd::crypto;

namespace {
void hex(const char* s, std::uint8_t* out) {
  auto nib = [](char c) -> std::uint8_t {
    return static_cast<std::uint8_t>(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
  };
  for (std::size_t i = 0; s[2 * i] != 0; ++i) out[i] = static_cast<std::uint8_t>(nib(s[2 * i]) << 4 | nib(s[2 * i + 1]));
}

void rfc8439_vectors() {
  // RFC 8439 §2.5.2 Poly1305
  std::uint8_t key[32], tag[16], expect[16];
  hex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b", key);
  const char* msg = "Cryptographic Forum Research Group";
  poly1305(key, reinterpret_cast<const std::uint8_t*>(msg), std::strlen(msg), tag);
  hex("a8061dc1305136c6c22b8baf0c0127a9", expect);
  CHECK_MEM(tag, expect, 16);

  // RFC 8439 §2.8.2 AEAD
  const char* pt =
      "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the "
      "future, sunscreen would be it.";
  std::uint8_t k[32], nonce[12], aad[12], ct[114], tg[16], ect[114], etag[16], back[114];
  hex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f", k);
  hex("070000004041424344454647", nonce);
  hex("50515253c0c1c2c3c4c5c6c7", aad);
  hex("d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b"
      "1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
      "3ff4def08e4b7a9de576d26586cec64b6116",
      ect);
  hex("1ae10b594f09e26a7e902ecbd0600691", etag);
  aead_seal(k, nonce, aad, 12, reinterpret_cast<const std::uint8_t*>(pt), 114, ct, tg);
  CHECK_MEM(ct, ect, 114);
  CHECK_MEM(tg, etag, 16);
  CHECK(aead_open(k, nonce, aad, 12, ct, 114, tg, back));
  CHECK_MEM(back, pt, 114);
  // Tampering: any single-bit flip in ct, aad or tag must fail and zero the output.
  ct[5] ^= 0x01;
  CHECK(!aead_open(k, nonce, aad, 12, ct, 114, tg, back));
  std::uint8_t zeros[114] = {};
  CHECK_MEM(back, zeros, 114);
  ct[5] ^= 0x01;
  aad[0] ^= 0x80;
  CHECK(!aead_open(k, nonce, aad, 12, ct, 114, tg, back));
  aad[0] ^= 0x80;
  tg[15] ^= 0x40;
  CHECK(!aead_open(k, nonce, aad, 12, ct, 114, tg, back));
}

void known_hashes() {
  std::uint8_t out[32], expect[32];
  sha256(reinterpret_cast<const std::uint8_t*>("abc"), 3, out);
  hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", expect);
  CHECK_MEM(out, expect, 32);
  // RFC 4231 test case 2 (HMAC-SHA256, key "Jefe")
  const char* m = "what do ya want for nothing?";
  hmac_sha256(reinterpret_cast<const std::uint8_t*>("Jefe"), 4, reinterpret_cast<const std::uint8_t*>(m),
              std::strlen(m), out);
  hex("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", expect);
  CHECK_MEM(out, expect, 32);
  // RFC 7914 §11 PBKDF2-HMAC-SHA256("passwd", "salt", 1, 64)
  std::uint8_t dk[64], edk[64];
  pbkdf2_sha256(reinterpret_cast<const std::uint8_t*>("passwd"), 6,
                reinterpret_cast<const std::uint8_t*>("salt"), 4, 1, dk, 64);
  hex("55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc49ca9cccf179b645991664b39d77ef31"
      "7c71b845b1e30bd509112041d3a19783",
      edk);
  CHECK_MEM(dk, edk, 64);
}

void cross_checks() {
  for (const auto& v : vec::kAead) {
    std::uint8_t ct[200], tag[16], pt[200];
    aead_seal(v.key, v.nonce, v.aad, v.aad_len, v.pt, v.len, ct, tag);
    CHECK_MEM(ct, v.ct, v.len);
    CHECK_MEM(tag, v.tag, 16);
    CHECK(aead_open(v.key, v.nonce, v.aad, v.aad_len, v.ct, v.len, v.tag, pt));
    CHECK_MEM(pt, v.pt, v.len);
  }
  for (const auto& v : vec::kHash) {
    std::uint8_t o256[32], o1[20];
    sha256(v.msg, v.len, o256);
    CHECK_MEM(o256, v.sha256, 32);
    Sha1 s;
    s.init();
    s.update(v.msg, v.len);
    s.final(o1);
    CHECK_MEM(o1, v.sha1, 20);
    hmac_sha256(v.key, v.key_len, v.msg, v.len, o256);
    CHECK_MEM(o256, v.hmac256, 32);
    hmac_sha1(v.key, v.key_len, v.msg, v.len, o1);
    CHECK_MEM(o1, v.hmac1, 20);
    // Streaming in odd-sized pieces must match one-shot.
    Sha256 st;
    st.init();
    for (std::size_t i = 0; i < v.len; i += 7) st.update(v.msg + i, (v.len - i) < 7 ? (v.len - i) : 7);
    st.final(o256);
    CHECK_MEM(o256, v.sha256, 32);
  }
  for (const auto& v : vec::kPbkdf2) {
    std::uint8_t out[48];
    pbkdf2_sha256(v.pw, v.pw_len, v.salt, 16, v.iters, out, v.out_len);
    CHECK_MEM(out, v.out, v.out_len);
  }
  for (const auto& v : vec::kPoly) {
    std::uint8_t tag[16];
    poly1305(v.key, v.msg, v.len, tag);
    CHECK_MEM(tag, v.tag, 16);
  }
}

void ct_equal_and_wipe() {
  std::uint8_t a[8] = {1, 2, 3, 4, 5, 6, 7, 8}, b[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  CHECK(ct_equal(a, b, 8));
  b[7] = 9;
  CHECK(!ct_equal(a, b, 8));
  CHECK(ct_equal(a, b, 0));
  wipe(a, sizeof(a));
  std::uint8_t z[8] = {};
  CHECK_MEM(a, z, 8);
}
}  // namespace

int main() {
  rfc8439_vectors();
  known_hashes();
  cross_checks();
  ct_equal_and_wipe();
  return check::finish("test_crypto");
}
