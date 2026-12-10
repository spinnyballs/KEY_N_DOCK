#pragma once
// Minimal stand-in for the Key's IR side (DraftLayoutV0), for Dock unit tests
// that don't need the real Vault firmware (see test_interop.cpp for that).

#include <cstdint>
#include <vector>

#include "knd/dock/ir_frame.hpp"
#include "knd/dock/storage.hpp"
#include "knd/vault/crypto.hpp"

namespace ksim {

using Bytes = std::vector<std::uint8_t>;

inline Bytes make_image(std::uint8_t seed) {
  Bytes img(knd::dock::kVaultEncBytes);
  std::uint32_t x = 0x12345678U ^ seed;
  for (auto& b : img) {
    x = x * 1664525U + 1013904223U;
    b = static_cast<std::uint8_t>(x >> 24);
  }
  return img;
}

inline Bytes frame(std::uint8_t type, std::uint16_t seq, std::uint16_t total, const std::uint8_t* p,
                   std::size_t n) {
  Bytes out(knd::dock::kIrMaxFrame);
  out.resize(knd::dock::encode_ir_frame(type, seq, total, p, n, out.data(), out.size()));
  return out;
}

// Backup Export loop: k == 0 -> HELLO_BACKUP, k == i + 1 -> chunk i.
struct Exporter {
  Bytes img;
  std::uint32_t gen;
  std::uint8_t sha[32];
  std::uint16_t chunks;
  Exporter(Bytes image, std::uint32_t g) : img(std::move(image)), gen(g) {
    knd::crypto::sha256(img.data(), img.size(), sha);
    chunks = static_cast<std::uint16_t>((img.size() + 63U) / 64U);
  }
  Bytes frame_k(std::uint32_t k) const {
    if (k == 0) {
      std::uint8_t p[42];
      knd::dock::put32(p, static_cast<std::uint32_t>(img.size()));
      knd::dock::put16(p + 4, chunks);
      std::memcpy(p + 6, sha, 32);
      knd::dock::put32(p + 38, gen);
      return frame(0x01, 0xFFFF, chunks, p, sizeof(p));
    }
    const std::uint32_t i = k - 1U;
    const std::size_t off = i * 64U;
    const std::size_t n = img.size() - off < 64U ? img.size() - off : 64U;
    return frame(0x02, static_cast<std::uint16_t>(i), chunks, img.data() + off, n);
  }
  std::uint32_t loop_len() const { return chunks + 1U; }
};

}  // namespace ksim
