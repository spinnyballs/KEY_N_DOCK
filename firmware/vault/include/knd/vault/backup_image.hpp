#pragma once
// vault.enc: the ciphertext image the Key streams to the Dock over IR.
//
// PROPOSED FORMAT (protocols.md only says "vault.enc"; open question in
// docs/agent_handoff.md):
//   [0, 192)            newest HeaderRecord, pin_wrap and cm_link zeroed (CRC
//                       recomputed); backup_wrap kept
//   [192, 192+31*2048)  live data pages 1..31 in logical order (496 slots)
//   [.., +32)           file MAC = HMAC-SHA256(K_file, all preceding bytes)
//   K_file = HMAC-SHA256(MVK, "KND-BACKUP-FILE-v1")
// Total 63,712 B = 996 IR chunks (~80 s per loop at 9600 8N1).
//
// Every slot is already ChaCha20-Poly1305 sealed under the MVK, and the MVK
// only appears wrapped, so the Dock only ever holds ciphertext (invariant 4).
// On Restore the Key asks for the 24-word Backup Key, unwraps the MVK from the
// image's header, recomputes K_file and checks the file MAC before writing
// anything (protocols.md §3.2 step 2: "verifies full-file tag").

#include <cstddef>
#include <cstdint>

#include "knd/vault/status.hpp"
#include "knd/vault/vault_session.hpp"
#include "knd/vault/vault_store.hpp"

namespace knd::vault {

inline constexpr std::uint32_t kImageDataPages = kPagesPerBank - 1U;  // 31
inline constexpr std::uint32_t kImageBytes =
    sizeof(HeaderRecord) + kImageDataPages * 2048U + crypto::kSha256Bytes;  // 63,712
inline constexpr char kFileMacLabel[] = "KND-BACKUP-FILE-v1";

class VaultImage {
 public:
  // `session` must be unlocked (the file MAC key is derived from the MVK).
  VaultImage(VaultStore& store, hal::IFlash& flash) noexcept : store_(store), flash_(flash) {}
  [[nodiscard]] Status prepare(VaultSession& session) noexcept;
  void read(std::uint32_t offset, std::uint8_t* out, std::size_t len) noexcept;
  static void read_thunk(void* self, std::uint32_t offset, std::uint8_t* out, std::size_t len) {
    static_cast<VaultImage*>(self)->read(offset, out, len);
  }

 private:
  void read_body(std::uint32_t offset, std::uint8_t* out, std::size_t len) noexcept;
  VaultStore& store_;
  hal::IFlash& flash_;
  HeaderRecord export_hdr_{};
  std::uint8_t mac_[32] = {};
  bool ready_ = false;
};

// Restore-side check: unwraps the MVK with the Backup Key and verifies the
// file MAC. On success `mvk_out` holds the vault key of the image.
[[nodiscard]] Status verify_image(const std::uint8_t* image, std::size_t len,
                                  const std::uint8_t backup_key[kBackupKeyBytes],
                                  std::uint8_t mvk_out[32]) noexcept;

}  // namespace knd::vault
