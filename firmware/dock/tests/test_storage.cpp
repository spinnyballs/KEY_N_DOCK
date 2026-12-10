#include <cstring>

#include "check.hpp"
#include "key_sim.hpp"
#include "knd/dock/snapshots.hpp"
#include "knd/dock/storage.hpp"
#include "sim_dock.hpp"

using namespace knd::dock;

namespace {

HelloInfo hello_of(const ksim::Exporter& e) {
  HelloInfo h{};
  h.total_bytes = static_cast<std::uint32_t>(e.img.size());
  h.total_chunks = e.chunks;
  std::memcpy(h.sha256, e.sha, 32);
  h.vault_gen = e.gen;
  return h;
}

void put_all(BackupStaging& s, const ksim::Exporter& e, std::uint16_t from, std::uint16_t to) {
  for (std::uint16_t i = from; i < to; ++i) {
    const std::size_t n = BackupStaging::chunk_len(s.info(), i);
    CHECK(s.put(i, e.img.data() + i * 64U, n) == BackupStaging::Put::kStored);
  }
}

void staging_basics() {
  dsim::SimNor nor;
  ksim::Exporter e(ksim::make_image(3), 12);
  BackupStaging s(nor);
  s.load();
  CHECK(!s.active());
  HelloInfo bad = hello_of(e);
  bad.total_bytes = 1000;
  CHECK(!s.begin(bad));
  CHECK(s.begin(hello_of(e)));
  CHECK(s.active());
  CHECK_EQ(BackupStaging::chunk_len(s.info(), 995), 32U);
  CHECK_EQ(BackupStaging::chunk_len(s.info(), 996), 0U);
  put_all(s, e, 0, 500);
  CHECK(s.put(10, e.img.data() + 640, 64) == BackupStaging::Put::kDuplicate);
  CHECK(s.put(995, e.img.data(), 64) == BackupStaging::Put::kBadChunk);  // wrong length
  CHECK(s.put(996, e.img.data(), 32) == BackupStaging::Put::kBadChunk);
  CHECK_EQ(s.received(), 500);

  // Power cycle: the partial backup survives.
  BackupStaging s2(nor);
  s2.load();
  CHECK(s2.active());
  CHECK_EQ(s2.received(), 500);
  CHECK(s2.has(499));
  CHECK(!s2.has(500));
  CHECK_EQ(s2.info().vault_gen, 12U);
  put_all(s2, e, 500, 996);
  CHECK(s2.complete());
  std::uint8_t sha[32];
  s2.sha256(sha);
  CHECK_MEM(sha, e.sha, 32);
  CHECK(s2.clear());
  BackupStaging s3(nor);
  s3.load();
  CHECK(!s3.active());
}

void staging_power_cuts() {
  ksim::Exporter e(ksim::make_image(4), 1);
  // Cut power at every operation of begin(): afterwards the area is either
  // empty or a valid, empty staging of this backup.
  for (long cut = 0; cut < 20; ++cut) {
    dsim::SimNor nor;
    BackupStaging s(nor);
    nor.cut_after(cut);
    const bool ok = s.begin(hello_of(e));
    nor.power_on();
    BackupStaging r(nor);
    r.load();
    if (ok) {
      CHECK(r.active());
      CHECK_EQ(r.received(), 0);
    } else {
      CHECK(!r.active() || r.received() == 0);
    }
  }
  // Cut while writing chunk data: the chunk is not marked received and its
  // torn flash area is reported, so the caller restarts the same backup.
  dsim::SimNor nor;
  BackupStaging s(nor);
  CHECK(s.begin(hello_of(e)));
  put_all(s, e, 0, 5);
  nor.cut_after(0);
  CHECK(s.put(5, e.img.data() + 320, 64) == BackupStaging::Put::kFlashError);
  nor.power_on();
  BackupStaging r(nor);
  r.load();
  CHECK_EQ(r.received(), 5);
  CHECK(!r.has(5));
  CHECK(r.put(5, e.img.data() + 320, 64) == BackupStaging::Put::kTorn);
  // Cut while marking the bitmap: data is in, bit isn't -> also torn, never "received but wrong".
  CHECK(r.begin(hello_of(e)));
  nor.cut_after(1);
  CHECK(r.put(0, e.img.data(), 64) == BackupStaging::Put::kFlashError);
  nor.power_on();
  BackupStaging r2(nor);
  r2.load();
  CHECK(!r2.has(0));
  CHECK(r2.put(0, e.img.data(), 64) == BackupStaging::Put::kTorn);
}

void config_slots() {
  dsim::SimNor nor;
  DockConfig c(nor);
  c.load();
  CHECK_EQ(c.paired_count(), 0U);
  CHECK_EQ(c.free_slot(), 0);
  std::uint8_t id1[8] = {1}, id2[8] = {2};
  std::uint8_t k1[32], k2[32], k3[32];
  std::memset(k1, 0x11, 32);
  std::memset(k2, 0x22, 32);
  std::memset(k3, 0x33, 32);
  CHECK(c.save_slot(0, id1, k1));
  CHECK(c.save_slot(1, id2, k2));
  CHECK(!c.save_slot(2, id2, k2));
  CHECK_EQ(c.paired_count(), 2U);
  CHECK_EQ(c.free_slot(), -1);
  DockConfig r(nor);
  r.load();
  CHECK_EQ(r.paired_count(), 2U);
  CHECK_EQ(r.find(id1), 0);
  CHECK_EQ(r.find(id2), 1);
  std::uint8_t id3[8] = {3};
  CHECK_EQ(r.find(id3), -1);
  CHECK_MEM(r.slot(0).k_dock, k1, 32);
  CHECK_MEM(r.slot(1).k_dock, k2, 32);
  // A power cut at any point of a save leaves the old or the new record, and
  // never touches the other slot.
  for (long cut = 0; cut < 4; ++cut) {
    DockConfig w(nor);
    w.load();
    std::uint8_t old0[32];
    std::memcpy(old0, w.slot(0).k_dock, 32);
    const std::uint8_t* want = (cut % 2) ? k3 : k1;
    nor.cut_after(cut);
    const bool ok = w.save_slot(0, id1, want);
    nor.power_on();
    DockConfig l(nor);
    l.load();
    CHECK_EQ(l.paired_count(), 2U);
    CHECK_MEM(l.slot(1).k_dock, k2, 32);
    if (ok) {
      CHECK_MEM(l.slot(0).k_dock, want, 32);
    } else {
      CHECK(std::memcmp(l.slot(0).k_dock, old0, 32) == 0 || std::memcmp(l.slot(0).k_dock, want, 32) == 0);
    }
  }
}

void snapshot_names() {
  std::uint8_t sha[32] = {0x3F, 0xA9, 0xC0, 0x1D, 0x77, 0xE2, 0xB8, 0x45, 0xFF};
  char name[hal::IFileStore::kMaxName];
  snapshot_name(42, sha, name);
  CHECK(std::strcmp(name, "vault_42_3fa9c01d77e2b845.enc") == 0);
  snapshot_name(4294967295U, sha, name);
  CHECK(std::strcmp(name, "vault_4294967295_3fa9c01d77e2b845.enc") == 0);
  std::uint32_t gen = 0;
  std::uint8_t pre[8];
  CHECK(parse_snapshot_name(name, gen, pre));
  CHECK_EQ(gen, 4294967295U);
  CHECK_MEM(pre, sha, 8);
  CHECK(!parse_snapshot_name("vault_4294967296_3fa9c01d77e2b845.enc", gen, pre));
  CHECK(!parse_snapshot_name("vault__3fa9c01d77e2b845.enc", gen, pre));
  CHECK(!parse_snapshot_name("vault_1_3FA9C01D77E2B845.enc", gen, pre));
  CHECK(!parse_snapshot_name("vault_1_3fa9c01d77e2b845.enc.bak", gen, pre));
  CHECK(!parse_snapshot_name("notes.txt", gen, pre));

  dsim::SimSd sd;
  for (std::uint32_t g : {5U, 40U, 7U, 100U, 1U}) {
    snapshot_name(g, sha, name);
    sd.files[name] = {};
  }
  sd.files["README.TXT"] = {};
  SnapshotStore st(sd);
  Snapshot out[3];
  CHECK_EQ(st.list(out, 3), 3U);
  CHECK_EQ(out[0].gen, 100U);
  CHECK_EQ(out[1].gen, 40U);
  CHECK_EQ(out[2].gen, 7U);
  sd.present = false;
  CHECK_EQ(st.list(out, 3), 0U);
}

void snapshot_save_and_check() {
  dsim::SimNor nor;
  dsim::SimSd sd;
  ksim::Exporter e(ksim::make_image(5), 9);
  BackupStaging s(nor);
  CHECK(s.begin(hello_of(e)));
  put_all(s, e, 0, 996);
  SnapshotStore st(sd);
  char name[hal::IFileStore::kMaxName];

  sd.present = false;
  CHECK(st.save(s, name) == SnapshotStore::Result::kNoCard);
  sd.present = true;
  sd.corrupt_on_close = true;
  CHECK(st.save(s, name) == SnapshotStore::Result::kVerifyFailed);
  CHECK(sd.files.empty());  // bad file removed
  sd.corrupt_on_close = false;
  sd.fail_append = true;
  CHECK(st.save(s, name) == SnapshotStore::Result::kIoError);
  CHECK(sd.files.empty());
  sd.fail_append = false;
  sd.capacity = 1000;
  CHECK(st.save(s, name) == SnapshotStore::Result::kFull);
  sd.capacity = 1U << 26;
  CHECK(st.save(s, name) == SnapshotStore::Result::kOk);
  CHECK(sd.files[name] == e.img);
  CHECK(st.save(s, name) == SnapshotStore::Result::kOk);  // identical file already there
  std::uint8_t sha[32];
  CHECK(st.check(name, sha) == SnapshotStore::Result::kOk);
  CHECK_MEM(sha, e.sha, 32);
  sd.files[name][7] ^= 0x80U;
  CHECK(st.save(s, name) == SnapshotStore::Result::kExistsDifferent);
  CHECK(st.check(name, sha) == SnapshotStore::Result::kDamaged);
  sd.files[name].pop_back();
  CHECK(st.check(name, sha) == SnapshotStore::Result::kDamaged);
}

}  // namespace

int main() {
  staging_basics();
  staging_power_cuts();
  config_slots();
  snapshot_names();
  snapshot_save_and_check();
  return check::finish("dock_test_storage");
}
