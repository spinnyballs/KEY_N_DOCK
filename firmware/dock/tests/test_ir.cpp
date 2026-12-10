#include <cstring>
#include <vector>

#include "check.hpp"
#include "key_sim.hpp"
#include "knd/dock/board_rev_a.hpp"
#include "knd/dock/ir_layout.hpp"

using namespace knd::dock;

namespace {

void codec_and_parser() {
  std::uint8_t buf[kIrMaxFrame];
  const std::uint8_t pl[3] = {1, 2, 3};
  const std::size_t n = encode_ir_frame(0x02, 0x1234, 0x0300, pl, 3, buf, sizeof(buf));
  CHECK_EQ(n, 15U);
  const std::uint8_t head[] = {0xD0, 0xC5, 0x02, 0x34, 0x12, 0x00, 0x03, 0x03, 1, 2, 3};
  CHECK_MEM(buf, head, sizeof(head));
  CHECK_EQ(get32(buf + 11), knd::proto::crc32_ieee(buf + 2, 9));
  std::uint8_t big[65] = {};
  CHECK_EQ(encode_ir_frame(0x02, 0, 0, big, 65, buf, sizeof(buf)), 0U);
  CHECK_EQ(encode_ir_frame(0x02, 0, 0, pl, 3, buf, 14), 0U);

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
      CHECK_EQ(f.type, 0x02);
      CHECK_EQ(f.seq, 0x1234);
      CHECK_EQ(f.total, 0x0300);
      CHECK_EQ(f.len, 3);
      CHECK_MEM(f.payload, pl, 3);
    }
  }
  CHECK_EQ(got, 1);
  CHECK_EQ(p.crc_errors(), 1U);
  const std::uint8_t evil[] = {0xD0, 0xC5, 0x02, 0, 0, 0, 0, 0xFF};
  for (auto b : evil) CHECK(!p.feed(b, f));
  for (std::size_t i = 0; i < n; ++i) got += p.feed(buf[i], f) ? 1 : 0;
  CHECK_EQ(got, 2);
}

void fingerprints() {
  char fp[8];
  std::uint8_t sha[32] = {0xAB, 0xCD, 0xEF};
  fingerprint(sha, fp);
  CHECK(std::strcmp(fp, "703-710") == 0);
  std::uint8_t sha2[32] = {0xFF, 0xFF, 0xFF};
  fingerprint(sha2, fp);
  CHECK(std::strcmp(fp, "048-575") == 0);
}

IrFrame parse(const std::vector<std::uint8_t>& bytes) {
  IrParser p;
  IrFrame f{};
  bool ok = false;
  for (auto b : bytes) ok = p.feed(b, f) || ok;
  CHECK(ok);
  return f;
}

void layout_v0() {
  DraftLayoutV0 L;
  RxMsg m;
  ksim::Exporter e(ksim::make_image(1), 77);
  CHECK(L.decode(parse(e.frame_k(0)), m));
  CHECK(m.kind == MsgKind::kHelloBackup);
  CHECK_EQ(m.hello.total_bytes, kVaultEncBytes);
  CHECK_EQ(m.hello.total_chunks, kVaultEncChunks);
  CHECK_EQ(m.hello.vault_gen, 77U);
  CHECK_MEM(m.hello.sha256, e.sha, 32);

  CHECK(L.decode(parse(e.frame_k(996)), m));  // last chunk, 32 B
  CHECK(m.kind == MsgKind::kDataChunk);
  CHECK_EQ(m.seq, 995);
  CHECK_EQ(m.len, 32U);

  // Malformed: HELLO with a wrong length, HELLO whose TOTAL disagrees, chunk seq >= total.
  std::uint8_t p42[64] = {};
  CHECK(!L.decode(parse(ksim::frame(0x01, 0xFFFF, 996, p42, 41)), m));
  put16(p42 + 4, 996);
  CHECK(!L.decode(parse(ksim::frame(0x01, 0xFFFF, 995, p42, 42)), m));
  CHECK(!L.decode(parse(ksim::frame(0x02, 996, 996, p42, 64)), m));
  CHECK(!L.decode(parse(ksim::frame(0x04, 3, 0, p42, 1)), m));  // ACK with payload
  CHECK(!L.decode(parse(ksim::frame(0x7E, 0, 0, p42, 0)), m));  // unknown type

  CHECK(L.decode(parse(ksim::frame(0x05, 7, 0, nullptr, 0)), m));
  CHECK(m.kind == MsgKind::kNack);
  CHECK_EQ(m.seq, 7);
  std::uint8_t nonce[16] = {1, 2, 3};
  CHECK(L.decode(parse(ksim::frame(0x10, 0, 0, nonce, 16)), m));
  CHECK(m.kind == MsgKind::kCheckinReq);
  CHECK_MEM(m.nonce, nonce, 16);
  std::uint8_t k[40] = {7, 0, 0, 0, 0, 0, 0, 0, 9};
  CHECK(!L.decode(parse(ksim::frame(DraftLayoutV0::kTypePairOffer, 0, 0, k, 32)), m));
  CHECK(L.decode(parse(ksim::frame(DraftLayoutV0::kTypePairOffer, 0, 0, k, 40)), m));
  CHECK(m.kind == MsgKind::kPairOffer);
  CHECK_EQ(m.key_id[0], 7);
  CHECK_MEM(m.k_dock, k + 8, 32);

  // Frames the Dock sends decode as its own echo.
  std::uint8_t out[kIrMaxFrame];
  HelloInfo h{};
  h.total_bytes = kVaultEncBytes;
  h.total_chunks = kVaultEncChunks;
  h.sha256[0] = 0x42;
  std::size_t n = L.encode_hello_restore(h, out, sizeof(out));
  CHECK_EQ(n, 8U + 38U + 4U);
  IrFrame f = parse(std::vector<std::uint8_t>(out, out + n));
  CHECK_EQ(f.type, 0x03);
  CHECK_EQ(f.seq, 0xFFFF);
  CHECK_EQ(f.total, 996);
  CHECK_EQ(get32(f.payload), kVaultEncBytes);
  CHECK_EQ(get16(f.payload + 4), 996);
  CHECK_EQ(f.payload[6], 0x42);
  CHECK(L.decode(f, m));
  CHECK(m.kind == MsgKind::kOwnTx);
  std::uint8_t mac[32] = {5};
  n = L.encode_checkin_resp(0x0102030405060708ULL, mac, out, sizeof(out));
  f = parse(std::vector<std::uint8_t>(out, out + n));
  CHECK_EQ(f.type, 0x11);
  CHECK_EQ(f.len, 40);
  CHECK_EQ(f.payload[0], 0x08);
  CHECK_EQ(f.payload[7], 0x01);
  CHECK_EQ(f.payload[8], 5);
}

void buttons() {
  board::ButtonDecoder d;
  UiEvent ev{};
  std::uint32_t t = 0;
  auto run = [&](bool r, bool m, std::uint32_t until, int& events, UiEvent& last) {
    for (; t < until; t += 5) {
      if (d.update(r, m, t, ev)) {
        ++events;
        last = ev;
      }
    }
  };
  int n = 0;
  UiEvent last{};
  run(true, false, 200, n, last);   // short press
  run(false, false, 400, n, last);
  CHECK_EQ(n, 1);
  CHECK(last == UiEvent::kNext);
  n = 0;
  run(true, false, 1600, n, last);  // hold
  CHECK_EQ(n, 1);
  CHECK(last == UiEvent::kConfirm);
  run(false, false, 1800, n, last);  // release after hold: no extra kNext
  CHECK_EQ(n, 1);
  n = 0;
  run(false, true, 1900, n, last);
  CHECK_EQ(n, 1);
  CHECK(last == UiEvent::kCancel);
  // 10 ms glitch is debounced away.
  run(false, false, 2000, n, last);
  n = 0;
  for (std::uint32_t i = 0; i < 10; i += 5, t += 5) n += d.update(true, false, t, ev) ? 1 : 0;
  run(false, false, 2300, n, last);
  CHECK_EQ(n, 0);
}

void joystick() {
  board::JoystickDecoder j;
  UiEvent ev{};
  std::uint32_t t = 0;
  std::vector<UiEvent> got;
  auto run = [&](board::JoystickDecoder::Inputs in, std::uint32_t until) {
    for (; t < until; t += 5) {
      if (j.update(in, t, ev)) got.push_back(ev);
    }
  };
  const board::JoystickDecoder::Inputs none{false, false, false, false, false};
  run({false, true, false, false, false}, 100);  // down
  run(none, 200);
  run({true, false, false, false, false}, 300);  // up
  run(none, 400);
  run({false, false, false, false, true}, 2000);  // long center: one event, no repeat
  run(none, 2100);
  run({false, false, false, true, false}, 2200);  // right
  run(none, 2300);
  run({false, false, true, false, false}, 2400);  // left
  run(none, 2500);
  run({false, false, true, false, false}, 2510);  // 10 ms glitch
  run(none, 2700);
  CHECK_EQ(got.size(), 5U);
  if (got.size() == 5U) {
    CHECK(got[0] == UiEvent::kNext);
    CHECK(got[1] == UiEvent::kPrev);
    CHECK(got[2] == UiEvent::kConfirm);
    CHECK(got[3] == UiEvent::kConfirm);
    CHECK(got[4] == UiEvent::kCancel);
  }
}

}  // namespace

int main() {
  joystick();
  codec_and_parser();
  fingerprints();
  layout_v0();
  buttons();
  return check::finish("dock_test_ir");
}
