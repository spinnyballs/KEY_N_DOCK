#include <cstring>
#include <vector>

#include "check.hpp"
#include "knd/vault/backup_image.hpp"
#include "knd/vault/dead_man.hpp"
#include "knd/vault/ir_link.hpp"
#include "sim_hal.hpp"

using namespace knd::vault;
using knd::proto::IrFrameType;

namespace {
const std::uint8_t kPin[] = {'0', '1', '2', '0', '1', '2'};
std::uint8_t backup_key[32] = {9, 8, 7, 6};

void ir_codec_and_parser() {
  std::uint8_t buf[kIrMaxFrame];
  const std::uint8_t pl[3] = {1, 2, 3};
  const std::size_t n = encode_ir_frame(IrFrameType::kDataChunk, 0x1234, 0x0300, pl, 3, buf, sizeof(buf));
  CHECK_EQ(n, 15U);
  const std::uint8_t head[] = {0xD0, 0xC5, 0x02, 0x34, 0x12, 0x00, 0x03, 0x03, 1, 2, 3};
  CHECK_MEM(buf, head, sizeof(head));
  const std::uint32_t crc = knd::proto::crc32_ieee(buf + 2, 9);
  CHECK_EQ(buf[11] | (buf[12] << 8) | (buf[13] << 16) | (static_cast<std::uint32_t>(buf[14]) << 24), crc);
  std::uint8_t big[65] = {};
  CHECK_EQ(encode_ir_frame(IrFrameType::kDataChunk, 0, 0, big, 65, buf, sizeof(buf)), 0U);

  // Parser: noise, a corrupted frame, then a good frame.
  IrParser p;
  IrFrame f{};
  std::vector<std::uint8_t> stream = {0x00, 0xD0, 0xD0, 0x11, 0xFF};
  std::vector<std::uint8_t> bad(buf, buf + n);
  bad[9] ^= 1;
  stream.insert(stream.end(), bad.begin(), bad.end());
  stream.insert(stream.end(), buf, buf + n);
  int got = 0;
  for (auto b : stream) {
    if (p.feed(b, f)) {
      ++got;
      CHECK(f.type == IrFrameType::kDataChunk);
      CHECK_EQ(f.seq, 0x1234);
      CHECK_EQ(f.total, 0x0300);
      CHECK_EQ(f.len, 3);
      CHECK_MEM(f.payload, pl, 3);
    }
  }
  CHECK_EQ(got, 1);
  CHECK_EQ(p.crc_errors(), 1U);
  // Oversize LEN byte resyncs instead of overrunning.
  const std::uint8_t evil[] = {0xD0, 0xC5, 0x02, 0, 0, 0, 0, 0xFF};
  for (auto b : evil) CHECK(!p.feed(b, f));
  for (std::size_t i = 0; i < n; ++i) {
    if (p.feed(buf[i], f)) ++got;
  }
  CHECK_EQ(got, 2);
}

void fingerprint() {
  std::uint8_t sha[32] = {0xAB, 0xCD, 0xEF};
  char fp[8];
  backup_fingerprint(sha, fp);
  // top 20 bits = 0xABCDE = 703710 -> "703-710"
  CHECK(std::strcmp(fp, "703-710") == 0);
  std::uint8_t sha2[32] = {0xFF, 0xFF, 0xFF};
  backup_fingerprint(sha2, fp);  // 0xFFFFF = 1048575 -> 48575
  CHECK(std::strcmp(fp, "048-575") == 0);
}

void backup_export_roundtrip() {
  sim::SimFlash flash;
  sim::SimTrng trng;
  sim::SimBattery batt;
  sim::SimBinder binder;
  VaultStore store(flash, batt, trng);
  StrikeLog strikes(flash, batt);
  VaultSession session(store, strikes, trng, binder);
  (void)session.begin();
  CHECK(session.provision(kPin, sizeof(kPin), backup_key, 64) == Status::kOk);
  EntryPlaintext e{};
  e.entry_flags = kFlagOccupied;
  std::strcpy(e.label, "router");
  std::strcpy(e.password, "hunter2-but-longer");
  CHECK(session.write_entry(42, e) == Status::kOk);
  CHECK(session.write_entry(300, e) == Status::kOk);

  VaultImage img(store, flash);
  CHECK(img.prepare(session) == Status::kOk);
  BackupExporter exp(&VaultImage::read_thunk, &img, kImageBytes, store.header().generation);
  CHECK_EQ(exp.total_chunks(), 996);

  // Dock side: receive one full loop, starting mid-stream (Dock may join late).
  IrParser parser;
  IrFrame f{};
  std::vector<std::uint8_t> file(kImageBytes, 0);
  std::vector<bool> have(exp.total_chunks(), false);
  std::uint8_t hello_sha[32] = {};
  std::uint8_t frame[kIrMaxFrame];
  for (std::uint32_t k0 = 500; k0 < 500 + 997U; ++k0) {
    const std::uint32_t k = k0 % 997U;
    const std::size_t n = exp.frame(k, frame, sizeof(frame));
    CHECK(n > 0);
    for (std::size_t i = 0; i < n; ++i) {
      if (!parser.feed(frame[i], f)) continue;
      if (f.type == IrFrameType::kHelloBackup) {
        CHECK_EQ(f.len, 42);
        CHECK_EQ(f.seq, kIrSeqHello);
        std::memcpy(hello_sha, f.payload + 6, 32);
      } else {
        std::memcpy(&file[f.seq * 64U], f.payload, f.len);
        have[f.seq] = true;
      }
    }
  }
  bool all = true;
  for (bool h : have) all = all && h;
  CHECK(all);
  std::uint8_t sha[32];
  knd::crypto::sha256(file.data(), file.size(), sha);
  CHECK_MEM(sha, hello_sha, 32);
  CHECK_MEM(sha, exp.sha256(), 32);

  // Invariant 4: the Dock's copy has no plaintext.
  bool leaked = false;
  for (std::size_t i = 0; i + 8 <= file.size(); ++i) {
    if (std::memcmp(&file[i], "hunter2-", 8) == 0) leaked = true;
  }
  CHECK(!leaked);

  // The exported header carries no PIN wrap (only the Backup-Key wrap).
  HeaderRecord exported;
  std::memcpy(&exported, file.data(), sizeof(exported));
  const WrappedKey zero_wrap{};
  CHECK_MEM(&exported.keys.pin_wrap, &zero_wrap, sizeof(zero_wrap));
  CHECK(std::memcmp(&store.header().keys.pin_wrap, &zero_wrap, sizeof(zero_wrap)) != 0);

  // Restore-side verification with the 24-word key; wrong key / tamper fail.
  std::uint8_t mvk[32];
  CHECK(verify_image(file.data(), file.size(), backup_key, mvk) == Status::kOk);
  std::uint8_t wrong[32] = {};
  CHECK(verify_image(file.data(), file.size(), wrong, mvk) == Status::kAuthFailed);
  file[192 + 2U * 2048U + 10U * 128U + 50U] ^= 1;  // flip a ciphertext bit of slot 42 (page 3, index 10)
  CHECK(verify_image(file.data(), file.size(), backup_key, mvk) == Status::kAuthFailed);
  std::uint8_t zero[32] = {};
  CHECK_MEM(mvk, zero, 32);

  // Locked session cannot produce an image.
  session.lock();
  VaultImage img2(store, flash);
  CHECK(img2.prepare(session) == Status::kLocked);
}

void checkin() {
  const std::uint8_t k_dock[32] = {0x4B, 0x44};
  const std::uint8_t nonce[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  std::uint8_t req[kIrMaxFrame];
  const std::size_t rn = build_checkin_request(nonce, req, sizeof(req));
  CHECK_EQ(rn, 8U + 16U + 4U);
  CHECK_EQ(req[2], 0x10);

  // Dock response built independently.
  const std::uint64_t t = 1765270000ULL;
  IrFrame resp{};
  resp.type = IrFrameType::kCheckinResp;
  resp.len = 40;
  for (int i = 0; i < 8; ++i) resp.payload[i] = static_cast<std::uint8_t>(t >> (8 * i));
  std::uint8_t msg[24];
  std::memcpy(msg, nonce, 16);
  std::memcpy(msg + 16, resp.payload, 8);
  knd::crypto::hmac_sha256(k_dock, 32, msg, 24, resp.payload + 8);

  auto r = verify_checkin_response(k_dock, nonce, resp, t - 100);
  CHECK(r.status == Status::kOk);
  CHECK_EQ(r.unix_time_s, t);
  // Clock rolled back past the last check-in: rejected.
  CHECK(verify_checkin_response(k_dock, nonce, resp, t + 1).status == Status::kAuthFailed);
  // Replay against a new nonce: rejected.
  std::uint8_t nonce2[16] = {};
  CHECK(verify_checkin_response(k_dock, nonce2, resp, 0).status == Status::kAuthFailed);
  // Forged time with the old MAC: rejected.
  resp.payload[0] ^= 1;
  CHECK(verify_checkin_response(k_dock, nonce, resp, 0).status == Status::kAuthFailed);
}

void dead_man_policy() {
  DeadManPolicy p;
  const std::uint64_t t0 = 1765270000ULL, day = 86400ULL;
  CHECK(evaluate_dead_man(p, {t0, 0}, t0 + 10 * day, true) == DeadManLevel::kOk);
  CHECK(evaluate_dead_man(p, {t0, 0}, t0 + 25 * day, true) == DeadManLevel::kWarning);
  CHECK(evaluate_dead_man(p, {t0, 0}, t0 + 30 * day, true) == DeadManLevel::kSoftLock);
  CHECK(evaluate_dead_man(p, {t0, 0}, t0 + 60 * day, true) == DeadManLevel::kHardWipe);
  CHECK(evaluate_dead_man(p, {t0, 95}, t0, true) == DeadManLevel::kWarning);
  CHECK(evaluate_dead_man(p, {t0, 100}, t0, true) == DeadManLevel::kSoftLock);
  CHECK(evaluate_dead_man(p, {t0, 200}, t0, true) == DeadManLevel::kHardWipe);
  // Lost clock / rollback / never paired: SoftLock, never HardWipe by time.
  CHECK(evaluate_dead_man(p, {t0, 0}, t0 + 999 * day, false) == DeadManLevel::kSoftLock);
  CHECK(evaluate_dead_man(p, {t0, 0}, t0 - 1, true) == DeadManLevel::kSoftLock);
  CHECK(evaluate_dead_man(p, {0, 0}, t0, true) == DeadManLevel::kSoftLock);

  // Config persistence + sealed K_DOCK.
  sim::SimFlash flash;
  sim::SimBattery batt;
  sim::SimTrng trng;
  DeviceConfig cfg(flash, batt);
  cfg.load();
  CHECK_EQ(cfg.dead_man().last_checkin_utc, 0U);
  const std::uint8_t subkey[32] = {7};
  const std::uint8_t k_dock[32] = {0xD0, 0xC4};
  CHECK(cfg.seal_k_dock(subkey, k_dock, trng) == Status::kOk);
  CHECK(cfg.note_checkin(t0) == Status::kOk);
  for (int i = 0; i < 40; ++i) CHECK(cfg.note_unlock() == Status::kOk);  // wraps the 16-record page
  DeviceConfig again(flash, batt);
  again.load();
  CHECK_EQ(again.dead_man().last_checkin_utc, t0);
  CHECK_EQ(again.dead_man().unlocks_since_checkin, 40U);
  std::uint8_t out[32];
  CHECK(again.open_k_dock(subkey, out) == Status::kOk);
  CHECK_MEM(out, k_dock, 32);
  const std::uint8_t wrong[32] = {8};
  CHECK(again.open_k_dock(wrong, out) == Status::kAuthFailed);
  // K_DOCK is not in flash in the clear.
  bool leaked = false;
  for (std::size_t i = 0; i + 32 <= flash.mem.size(); i += 8) {
    if (std::memcmp(flash.mem.data() + i, k_dock, 32) == 0) leaked = true;
  }
  CHECK(!leaked);
  batt.mv = 900;
  CHECK(again.note_unlock() == Status::kLowBattery);
}
}  // namespace

int main() {
  ir_codec_and_parser();
  fingerprint();
  backup_export_roundtrip();
  checkin();
  dead_man_policy();
  return check::finish("test_ir_backup");
}
