// Key <-> Dock interop: the Key's real Vault firmware (firmware/vault) against
// the Dock core, through the IR byte stream. If the IR layout changes, these
// are the tests that must keep passing on both sides.
#include <cstring>
#include <vector>

#include "check.hpp"
#include "knd/vault/backup_image.hpp"
#include "knd/vault/bip39.hpp"
#include "knd/vault/ir_link.hpp"
#include "knd/vault/restore_receiver.hpp"
#include "sim_dock.hpp"
#include "sim_hal.hpp"

namespace kv = knd::vault;
namespace kd = knd::dock;

namespace {
const std::uint8_t kPin[] = {'4', '8', '2', '9', '1', '7'};
std::uint8_t backup_key[32] = {0xB4, 0xC1, 0x0F};

struct Key {
  sim::SimFlash flash;
  sim::SimTrng trng;
  sim::SimBattery batt;
  sim::SimBinder binder;
  kv::VaultStore store{flash, batt, trng};
  kv::StrikeLog strikes{flash, batt};
  kv::VaultSession session{store, strikes, trng, binder};
  Key() {
    (void)session.begin();
    CHECK(session.provision(kPin, sizeof(kPin), backup_key, 64) == kv::Status::kOk);
    kv::EntryPlaintext e{};
    e.entry_flags = knd::vault::kFlagOccupied;
    std::strcpy(e.label, "bank");
    std::strcpy(e.password, "correct-horse-battery");
    CHECK(session.write_entry(3, e) == kv::Status::kOk);
    CHECK(session.write_entry(450, e) == kv::Status::kOk);
  }
};

void backup_then_restore() {
  Key key;
  kv::VaultImage img(key.store, key.flash);
  CHECK(img.prepare(key.session) == kv::Status::kOk);
  kv::BackupExporter exp(&kv::VaultImage::read_thunk, &img, kv::kImageBytes, key.store.header().generation);
  CHECK_EQ(kv::kImageBytes, kd::kVaultEncBytes);
  CHECK_EQ(exp.total_chunks(), kd::kVaultEncChunks);

  // Backup Export: the Key's loop goes byte by byte into the Dock.
  dsim::Rig dock;
  std::uint8_t frame[kv::kIrMaxFrame];
  for (std::uint32_t k = 123; k < 123 + 2U * 997U; ++k) {
    const std::size_t n = exp.frame(k % 997U, frame, sizeof(frame));
    dock.feed(frame, n);
    dock.advance(10);
  }
  char key_fp[8];
  kv::backup_fingerprint(exp.sha256(), key_fp);
  char dock_fp[8];
  kd::fingerprint(exp.sha256(), dock_fp);
  CHECK(std::strcmp(key_fp, dock_fp) == 0);
  CHECK(dock.disp.l1 == std::string("SAVED ") + key_fp);  // the two screens match
  CHECK_EQ(dock.sd.files.size(), 1U);
  const std::vector<std::uint8_t>& file = dock.sd.files.begin()->second;
  CHECK_EQ(file.size(), kv::kImageBytes);
  std::uint8_t mvk[32];
  CHECK(kv::verify_image(file.data(), file.size(), backup_key, mvk) == kv::Status::kOk);
  // Invariant 4: nothing in the Dock's flash or card is plaintext.
  bool leaked = false;
  for (std::size_t i = 0; i + 8 <= file.size(); ++i) leaked |= std::memcmp(&file[i], "correct-", 8) == 0;
  for (std::size_t i = 0; i + 8 <= dock.nor.mem.size(); ++i) leaked |= std::memcmp(&dock.nor.mem[i], "correct-", 8) == 0;
  CHECK(!leaked);

  // Restore: Dock -> Key, the Key ACKs with the Vault's own frame encoder.
  dock.app->on_ui(kd::UiEvent::kNext, dock.now);
  dock.app->on_ui(kd::UiEvent::kConfirm, dock.now);
  CHECK(dock.app->mode() == kd::DockApp::Mode::kRestoring);
  kv::IrParser kp;
  kv::IrFrame kf{};
  std::vector<std::uint8_t> rx(kv::kImageBytes, 0);
  std::uint8_t hello_sha[32] = {};
  for (int t = 0; t < 400000 && dock.app->mode() == kd::DockApp::Mode::kRestoring; t += 10) {
    std::vector<std::vector<std::uint8_t>> out;
    out.swap(dock.tx.frames);
    for (auto& f : out) {
      for (auto b : f) {
        if (!kp.feed(b, kf)) continue;
        std::uint16_t ack = 0;
        if (kf.type == knd::proto::IrFrameType::kHelloRestore) {
          CHECK_EQ(kf.len, 38);
          std::memcpy(hello_sha, kf.payload + 6, 32);
          ack = kv::kIrSeqHello;
        } else if (kf.type == knd::proto::IrFrameType::kDataChunk) {
          std::memcpy(&rx[kf.seq * 64U], kf.payload, kf.len);
          ack = kf.seq;
        } else {
          continue;
        }
        const std::size_t n =
            kv::encode_ir_frame(knd::proto::IrFrameType::kAck, ack, 0, nullptr, 0, frame, sizeof(frame));
        dock.feed(frame, n);
      }
    }
    dock.advance(10);
  }
  CHECK(dock.app->restore().state() == kd::RestoreSender::State::kDone);
  CHECK(rx == file);
  CHECK_MEM(hello_sha, exp.sha256(), 32);
  CHECK(kv::verify_image(rx.data(), rx.size(), backup_key, mvk) == kv::Status::kOk);
}

void pair_then_checkin() {
  dsim::Rig dock;
  // Key side: K_DOCK from the Key's TRNG, offered in docking mode (draft frame).
  sim::SimTrng trng;
  std::uint8_t k_dock[32];
  CHECK(trng.fill(k_dock, 32));
  std::uint8_t frame[kv::kIrMaxFrame];
  std::uint8_t offer[40];
  CHECK(trng.fill(offer, 8));  // key id
  std::memcpy(offer + 8, k_dock, 32);
  const std::size_t on = kd::encode_ir_frame(kd::DraftLayoutV0::kTypePairOffer, 0, 0, offer, 40,
                                             frame, sizeof(frame));
  dock.feed(frame, on);
  dock.app->on_ui(kd::UiEvent::kConfirm, dock.now);
  CHECK_EQ(dock.app->config().paired_count(), 1U);

  // Check-in: Key builds the request, verifies the Dock's answer.
  dock.rtc.t = 1796860800ULL;
  std::uint8_t nonce[16];
  CHECK(trng.fill(nonce, 16));
  const std::size_t rn = kv::build_checkin_request(nonce, frame, sizeof(frame));
  dock.feed(frame, rn);
  CHECK_EQ(dock.tx.frames.size(), 1U);
  kv::IrParser kp;
  kv::IrFrame resp{};
  bool got = false;
  for (auto b : dock.tx.frames[0]) got = kp.feed(b, resp) || got;
  CHECK(got);
  const kv::CheckinResult r = kv::verify_checkin_response(k_dock, nonce, resp, dock.rtc.t - 86400ULL);
  CHECK(r.status == kv::Status::kOk);
  CHECK_EQ(r.unix_time_s, dock.rtc.t);
  // A Dock with another key is rejected by the Key.
  std::uint8_t other[32] = {1};
  CHECK(kv::verify_checkin_response(other, nonce, resp, 0).status == kv::Status::kAuthFailed);
}

// Backup from Key A, then Restore onto a blank Key B with all 24 words typed
// on the Key (security D4, 2026-12-14): the real Dock sender against the real
// Key receiver. The Dock never asks for words and sends only the image.
void restore_words_on_key() {
  Key a;
  kv::VaultImage img(a.store, a.flash);
  CHECK(img.prepare(a.session) == kv::Status::kOk);
  kv::BackupExporter exp(&kv::VaultImage::read_thunk, &img, kv::kImageBytes, a.store.header().generation);
  dsim::Rig dock;
  std::uint8_t frame[kv::kIrMaxFrame];
  for (std::uint32_t k = 0; k < 997U; ++k) {
    dock.feed(frame, exp.frame(k, frame, sizeof(frame)));
    dock.advance(10);
  }
  CHECK_EQ(dock.sd.files.size(), 1U);

  // Blank Key B.
  sim::SimFlash bf;
  sim::SimTrng bt;
  bt.state ^= 0x77ULL;
  sim::SimBattery bb;
  sim::SimBinder bbind;
  bbind.secret[4] = 0x42;
  kv::VaultStore bs(bf, bb, bt);
  kv::StrikeLog bsl(bf, bb);
  kv::VaultSession bsess(bs, bsl, bt, bbind);
  (void)bsess.begin();
  kv::RestoreReceiver rx(bs, bf);

  dock.app->on_ui(kd::UiEvent::kNext, dock.now);     // restore menu
  dock.app->on_ui(kd::UiEvent::kConfirm, dock.now);  // pick the snapshot: sending starts
  CHECK(dock.app->mode() == kd::DockApp::Mode::kRestoring);
  std::size_t frames_sent = 0;
  bool only_image = true;  // HELLO_RESTORE and DATA_CHUNK, nothing else

  rx.start(dock.now);
  kv::IrParser kp;
  kv::IrFrame kf{};
  for (int t = 0; t < 600000 && dock.app->mode() == kd::DockApp::Mode::kRestoring; t += 10) {
    std::vector<std::vector<std::uint8_t>> out;
    out.swap(dock.tx.frames);
    for (auto& f : out) {
      for (auto b : f) {
        if (!kp.feed(b, kf)) continue;
        ++frames_sent;
        only_image = only_image && (kf.type == knd::proto::IrFrameType::kHelloRestore ||
                                    kf.type == knd::proto::IrFrameType::kDataChunk);
        const std::size_t n = rx.on_frame(kf, dock.now, frame, sizeof(frame));
        if (n > 0) dock.feed(frame, n);
      }
    }
    dock.advance(10);
    (void)rx.poll(dock.now);
  }
  CHECK(dock.app->restore().state() == kd::RestoreSender::State::kDone);
  CHECK(frames_sent > 0U);
  CHECK(only_image);
  CHECK(rx.state() == kv::RestoreReceiver::State::kNeedWords);
  char kfp[8], dfp[8];
  rx.fingerprint(kfp);
  kv::backup_fingerprint(exp.sha256(), dfp);
  CHECK(std::strcmp(kfp, dfp) == 0);
  // All 24 words typed on the Key give the Backup Key.
  std::uint16_t idx[24];
  knd::bip39::key_to_words(backup_key, idx);
  std::uint8_t typed[32];
  CHECK(knd::bip39::words_to_key(idx, typed));
  CHECK(rx.verify(typed) == kv::Status::kOk);
  const std::uint8_t new_pin[] = {'7', '7', '7', '0', '0', '0'};
  CHECK(rx.commit(bsess, new_pin, sizeof(new_pin)) == kv::Status::kOk);
  kv::EntryPlaintext e{};
  CHECK(bsess.read_entry(450, e) == kv::Status::kOk);
  CHECK(std::strcmp(e.password, "correct-horse-battery") == 0);
  // The Backup Key never reached the Dock: not its flash, not its card.
  bool leaked = false;
  for (std::size_t i = 0; i + 32 <= dock.nor.mem.size(); ++i) leaked |= std::memcmp(&dock.nor.mem[i], backup_key, 32) == 0;
  for (auto& kv2 : dock.sd.files) {
    for (std::size_t i = 0; i + 32 <= kv2.second.size(); ++i) leaked |= std::memcmp(&kv2.second[i], backup_key, 32) == 0;
  }
  CHECK(!leaked);
}

}  // namespace

int main() {
  backup_then_restore();
  pair_then_checkin();
  restore_words_on_key();
  return check::finish("dock_test_interop");
}
