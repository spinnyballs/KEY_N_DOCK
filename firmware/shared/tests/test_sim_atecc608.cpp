// Self-test of the ATECC608B simulator (sim_atecc608.hpp).
//
// The expected values do not come from this repo's driver: they are the
// vectors of the chip fact sheet, Microchip's hardware test vectors,
// CryptoAuthLib's host-side code (atcah_mac, atcah_gen_dig, atcah_check_mac,
// atcah_nonce and its CRC, run outside the repo on the same inputs) and plain
// SHA-256 / HMAC-SHA256. The host side of every exchange (packets, CRC, nonce,
// GenDig and write MAC) is written again here so that the simulator is checked
// from the outside, over SimAteccBus, the way a driver talks to it.

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "check.hpp"
#include "knd/vault/crypto.hpp"
#include "sim_atecc608.hpp"

namespace {

using Bytes = std::vector<std::uint8_t>;
using sim::AteccSimOptions;
using sim::SimAtecc608;
using sim::SimAteccBus;

constexpr std::uint8_t kAddr = 0x60U;

constexpr int kOk = 0x00;
constexpr int kMiscompare = 0x01;
constexpr int kParse = 0x03;
constexpr int kExec = 0x0F;
constexpr int kWatchdog = 0xEE;
constexpr int kCrcError = 0xFF;
constexpr int kNoAnswer = -1;

constexpr std::uint8_t kOpRead = 0x02U;
constexpr std::uint8_t kOpMac = 0x08U;
constexpr std::uint8_t kOpWrite = 0x12U;
constexpr std::uint8_t kOpGenDig = 0x15U;
constexpr std::uint8_t kOpNonce = 0x16U;
constexpr std::uint8_t kOpLock = 0x17U;
constexpr std::uint8_t kOpRandom = 0x1BU;
constexpr std::uint8_t kOpDeriveKey = 0x1CU;
constexpr std::uint8_t kOpUpdateExtra = 0x20U;
constexpr std::uint8_t kOpCounter = 0x24U;
constexpr std::uint8_t kOpCheckMac = 0x28U;
constexpr std::uint8_t kOpInfo = 0x30U;
constexpr std::uint8_t kOpGenKey = 0x40U;
constexpr std::uint8_t kOpEcdh = 0x43U;
constexpr std::uint8_t kOpVerify = 0x45U;
constexpr std::uint8_t kOpPrivWrite = 0x46U;
constexpr std::uint8_t kOpSha = 0x47U;
constexpr std::uint8_t kOpAes = 0x51U;
constexpr std::uint8_t kOpKdf = 0x56U;

// ------------------------------------------------------------------ small helpers
Bytes hex(const char* s) {
  Bytes out;
  auto nib = [](char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
  };
  for (std::size_t i = 0; s[i] != '\0' && s[i + 1] != '\0'; i += 2U) {
    out.push_back(static_cast<std::uint8_t>((nib(s[i]) << 4) | nib(s[i + 1])));
  }
  return out;
}

Bytes seq(std::uint8_t first, std::size_t n) {
  Bytes out(n);
  for (std::size_t i = 0; i < n; ++i) out[i] = static_cast<std::uint8_t>(first + i);
  return out;
}

Bytes cat(std::initializer_list<Bytes> parts) {
  Bytes out;
  for (const Bytes& p : parts) out.insert(out.end(), p.begin(), p.end());
  return out;
}

Bytes sha(const Bytes& m) {
  Bytes out(32);
  knd::crypto::sha256(m.data(), m.size(), out.data());
  return out;
}

Bytes hmac(const Bytes& key, const Bytes& m) {
  Bytes out(32);
  knd::crypto::hmac_sha256(key.data(), key.size(), m.data(), m.size(), out.data());
  return out;
}

Bytes le32(std::uint32_t v) {
  return {static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16),
          static_cast<std::uint8_t>(v >> 24)};
}

bool same(const Bytes& a, const Bytes& b) { return a == b; }

// CRC-16 the way CryptoAuthLib's calib_crc does it: polynomial 0x8005,
// initial value 0, each data byte taken from bit 0 to bit 7.
std::uint16_t crc(const std::uint8_t* d, std::size_t n) {
  std::uint16_t c = 0U;
  for (std::size_t i = 0; i < n; ++i) {
    for (unsigned mask = 0x01U; mask <= 0x80U; mask <<= 1) {
      const bool data_bit = (d[i] & mask) != 0U;
      const bool crc_bit = (c & 0x8000U) != 0U;
      c = static_cast<std::uint16_t>(c << 1);
      if (data_bit != crc_bit) c = static_cast<std::uint16_t>(c ^ 0x8005U);
    }
  }
  return c;
}
std::uint16_t crc(const Bytes& b) { return crc(b.data(), b.size()); }

std::size_t slot_size(unsigned s) { return s < 8U ? 36U : (s == 8U ? 416U : 72U); }

// The blank ATECC608A dump of the fact sheet (Q11) with serial 0123BB88A662A58AEE.
const std::uint8_t kFactoryImage[128] = {
    0x01, 0x23, 0xBB, 0x88, 0x00, 0x00, 0x60, 0x03, 0xA6, 0x62, 0xA5, 0x8A, 0xEE, 0x01, 0x45, 0x00,
    0xC0, 0x00, 0x00, 0x00, 0x83, 0x20, 0x87, 0x20, 0x8F, 0x20, 0xC4, 0x8F, 0x8F, 0x8F, 0x8F, 0x8F,
    0x9F, 0x8F, 0xAF, 0x8F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xAF, 0x8F, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x55, 0x55, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x33, 0x00, 0x33, 0x00, 0x33, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x1C, 0x00,
    0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x3C, 0x00, 0x1C, 0x00};
const char kSerialHex[] = "0123BB88A662A58AEE";

void put16(std::uint8_t* c, std::size_t off, std::uint16_t v) {
  c[off] = static_cast<std::uint8_t>(v);
  c[off + 1U] = static_cast<std::uint8_t>(v >> 8);
}

// The planned config of the try limit, from the plan's words, applied to a 128-byte image.
void apply_plan(std::uint8_t* c) {
  for (unsigned s = 0; s < 16U; ++s) {
    put16(c, 20U + 2U * s, 0x8F8FU);
    put16(c, 96U + 2U * s, 0x001CU);
  }
  put16(c, 24U, 0x8FAFU);
  put16(c, 26U, 0x470FU);
  put16(c, 28U, 0x419FU);
  put16(c, 30U, 0x479FU);
  put16(c, 98U, 0x05DCU);
  put16(c, 104U, 0x005CU);
  put16(c, 106U, 0x005CU);
  put16(c, 110U, 0x04DCU);
  c[18] = 0x31U;
  c[72] = 0xF0U;
  put16(c, 90U, 0x6802U);
}

// Slot s byte i = s*17 + i*3 + 1 and OTP byte i = i ^ 0x5A: the data image the
// lock CRCs below were computed for with CryptoAuthLib's calib_crc.
std::uint8_t data_pattern(unsigned s, std::size_t i) { return static_cast<std::uint8_t>(s * 17U + i * 3U + 1U); }

// ------------------------------------------------------------------ host over SimAteccBus
struct Reply {
  bool ok = false;          // a complete answer with a good CRC came back
  int status = kNoAnswer;   // status byte of a 4-byte answer, 0 for a data answer
  Bytes data;
};

struct Host {
  SimAtecc608& chip;
  SimAteccBus bus;
  explicit Host(SimAtecc608& c) : chip(c), bus(c) {}

  bool wake() {
    const std::uint8_t zero = 0x00U;
    (void)bus.write(0x00U, &zero, 1U);
    bus.delay_us(1500U);
    std::uint8_t r[4] = {};
    if (!bus.read(kAddr, r, 4U)) return false;
    return r[0] == 0x04U && r[1] == 0x11U && r[2] == 0x33U && r[3] == 0x43U;
  }
  bool word(std::uint8_t w) { return bus.write(kAddr, &w, 1U); }
  bool idle() { return word(0x02U); }
  bool sleep() { return word(0x01U); }
  // Idle then wake: a whole watchdog period ahead, TempKey and SHA context kept.
  bool fresh() {
    if (chip.awake()) (void)idle();
    return wake();
  }

  static Bytes packet(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const Bytes& data) {
    Bytes p = {0x03U, static_cast<std::uint8_t>(7U + data.size()), op, p1, static_cast<std::uint8_t>(p2),
               static_cast<std::uint8_t>(p2 >> 8)};
    p.insert(p.end(), data.begin(), data.end());
    const std::uint16_t c = crc(p.data() + 1, p.size() - 1U);
    p.push_back(static_cast<std::uint8_t>(c));
    p.push_back(static_cast<std::uint8_t>(c >> 8));
    return p;
  }
  bool send(const Bytes& pkt) { return bus.write(kAddr, pkt.data(), pkt.size()); }

  // Poll every millisecond until the chip answers, then read the rest.
  Reply receive() {
    Reply r;
    std::uint8_t count = 0;
    bool got = false;
    for (int i = 0; i < 400 && !got; ++i) {
      bus.delay_us(1000U);
      got = bus.read(kAddr, &count, 1U);
    }
    if (!got || count < 4U) return r;
    Bytes all(count);
    all[0] = count;
    if (!bus.read(kAddr, all.data() + 1, count - 1U)) return r;
    const std::uint16_t c = static_cast<std::uint16_t>(all[count - 2U] | (all[count - 1U] << 8));
    if (crc(all.data(), count - 2U) != c) return r;
    r.ok = true;
    if (count == 4U) {
      r.status = all[1];
    } else {
      r.status = kOk;
      r.data.assign(all.begin() + 1, all.end() - 2);
    }
    return r;
  }

  Reply run(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const Bytes& data = {}) {
    if (!fresh() || !send(packet(op, p1, p2, data))) return Reply{};
    return receive();
  }
  int st(std::uint8_t op, std::uint8_t p1, std::uint16_t p2, const Bytes& data = {}) {
    const Reply r = run(op, p1, p2, data);
    return r.ok ? r.status : kNoAnswer;
  }

  // ---- commands
  Bytes read32(std::uint8_t zone, std::uint16_t addr) {
    return run(kOpRead, static_cast<std::uint8_t>(0x80U | zone), addr).data;
  }
  Bytes config() {
    Bytes c;
    for (std::uint16_t b = 0; b < 4U; ++b) {
      const Bytes part = read32(0x00U, static_cast<std::uint16_t>(b << 3));
      c.insert(c.end(), part.begin(), part.end());
    }
    return c;
  }
  Bytes serial() {
    const Bytes c = read32(0x00U, 0x0000U);
    if (c.size() != 32U) return {};
    return {c[0], c[1], c[2], c[3], c[8], c[9], c[10], c[11], c[12]};
  }
  long counter(std::uint16_t id) {
    const Reply r = run(kOpCounter, 0x00U, id);
    if (!r.ok || r.data.size() != 4U) return -1;
    return static_cast<long>(r.data[0] | (r.data[1] << 8) | (r.data[2] << 16) | (static_cast<long>(r.data[3]) << 24));
  }
  int hmac_start(std::uint16_t slot) { return st(kOpSha, 0x04U, slot); }
  // Finalize, output to the bus only (0xC2 as in the fact sheet).
  Reply hmac_final(const Bytes& m) { return run(kOpSha, 0xC2U, static_cast<std::uint16_t>(m.size()), m); }
  // Whole HMAC: Start, 64-byte updates, finalize. Returns the first non-zero status.
  int hmac_slot(std::uint16_t slot, const Bytes& m, Bytes* out) {
    int s = hmac_start(slot);
    if (s != kOk) return s;
    std::size_t done = 0;
    while (m.size() - done > 64U) {
      s = st(kOpSha, 0x01U, 64U, Bytes(m.begin() + static_cast<long>(done), m.begin() + static_cast<long>(done) + 64));
      if (s != kOk) return s;
      done += 64U;
    }
    const Reply r = hmac_final(Bytes(m.begin() + static_cast<long>(done), m.end()));
    if (!r.ok) return kNoAnswer;
    if (out != nullptr) *out = r.data;
    return r.status;
  }
  int lock(std::uint8_t mode, std::uint16_t summary) { return st(kOpLock, mode, summary); }
};

// Host side of the nonce and GenDig over a data slot (fact sheet Q5, CAL atcah_nonce / atcah_gen_dig).
Bytes nonce_tempkey(const Bytes& rand_out, const Bytes& num_in) {
  return sha(cat({rand_out, num_in, {kOpNonce, 0x00U, 0x00U}}));
}
Bytes gendig_tempkey(const Bytes& key, std::uint16_t slot, const Bytes& sn, const Bytes& tk) {
  Bytes m(96, 0U);
  std::memcpy(m.data(), key.data(), 32U);
  m[32] = kOpGenDig;
  m[33] = 0x02U;
  m[34] = static_cast<std::uint8_t>(slot);
  m[36] = sn[8];
  m[37] = sn[0];
  m[38] = sn[1];
  std::memcpy(m.data() + 64, tk.data(), 32U);
  return sha(m);
}
// Encrypted write data: cipher = plain ^ TempKey, MAC = SHA256(TempKey | 12 p1 addr | SN8 SN0 SN1 | 25 x 00 | plain).
Bytes write_payload(const Bytes& tk, std::uint8_t p1, std::uint16_t addr, const Bytes& sn, const Bytes& plain) {
  Bytes cipher(32);
  for (std::size_t i = 0; i < 32U; ++i) cipher[i] = static_cast<std::uint8_t>(plain[i] ^ tk[i]);
  Bytes m(96, 0U);
  std::memcpy(m.data(), tk.data(), 32U);
  m[32] = kOpWrite;
  m[33] = p1;
  m[34] = static_cast<std::uint8_t>(addr);
  m[35] = static_cast<std::uint8_t>(addr >> 8);
  m[36] = sn[8];
  m[37] = sn[0];
  m[38] = sn[1];
  std::memcpy(m.data() + 64, plain.data(), 32U);
  return cat({cipher, sha(m)});
}

// Client response of CheckMac with mode 0x01 (CAL atcah_check_mac).
Bytes check_mac_response(const Bytes& key, const Bytes& tk, const Bytes& sn, const Bytes& od) {
  return sha(cat({key, tk, Bytes(od.begin(), od.begin() + 4), Bytes(8, 0U), Bytes(od.begin() + 4, od.begin() + 7),
                  {sn[8]}, Bytes(od.begin() + 7, od.begin() + 11), {sn[0], sn[1]}, Bytes(od.begin() + 11, od.end())}));
}

// GenDig over a NoMac slot: the four bytes of OtherData stand where opcode, mode and KeyID would (CAL atcah_gen_dig).
Bytes gendig_no_mac_tempkey(const Bytes& key, const Bytes& other, const Bytes& sn, const Bytes& tk) {
  return sha(cat({key, other, {sn[8], sn[0], sn[1]}, Bytes(25, 0U), tk}));
}
// GenDig over a counter, KeyID 0 or 1.
Bytes gendig_counter_tempkey(std::uint8_t id, std::uint32_t value, const Bytes& sn, const Bytes& tk) {
  const Bytes head = {kOpGenDig, 0x04U, id, 0x00U, sn[8], sn[0], sn[1], 0x00U};
  return sha(cat({Bytes(32, 0U), head, le32(value), Bytes(20, 0U), tk}));
}
// The response for a CheckMac whose blocks are `block1` and `block2`, as the 77 data bytes of the command.
Bytes check_mac_body(const Bytes& block1, const Bytes& block2, const Bytes& sn) {
  const Bytes od(13, 0U);
  return cat({Bytes(32, 0U), check_mac_response(block1, block2, sn, od), od});
}

// A recorded proof of the key in an owner slot: Nonce (random), CheckMac.
struct Proof {
  Bytes rand_out;
  Bytes num_in;
  Bytes body;
  int status = kNoAnswer;
};
Proof prove(Host& h, const Bytes& key, std::uint16_t slot) {
  Proof p;
  p.num_in = seq(0x70U, 20U);
  const Reply n = h.run(kOpNonce, 0x00U, 0x0000U, p.num_in);
  if (!n.ok || n.status != kOk) return p;
  p.rand_out = n.data;
  const Bytes od = seq(0x01U, 13U);
  p.body = cat({Bytes(32, 0U), check_mac_response(key, nonce_tempkey(p.rand_out, p.num_in), h.serial(), od), od});
  p.status = h.st(kOpCheckMac, 0x01U, slot, p.body);
  return p;
}

// A recorded encrypted write, for the replay attacks.
struct Session {
  Bytes rand_out;
  Bytes num_in;
  Bytes payload;
  std::uint16_t addr = 0;
  int status = kNoAnswer;
};

// Full owner write: Nonce (random), GenDig over the write key, Write 0xC2.
Session enc_write(Host& h, const Bytes& key, std::uint16_t key_slot, std::uint16_t addr, const Bytes& plain,
                  bool bad_mac = false) {
  Session s;
  s.addr = addr;
  s.num_in = seq(0x30U, 20U);
  const Reply n = h.run(kOpNonce, 0x00U, 0x0000U, s.num_in);
  if (!n.ok || n.status != kOk) {
    s.status = n.ok ? n.status : kNoAnswer;
    return s;
  }
  s.rand_out = n.data;
  const Bytes sn = h.serial();
  // Reading the serial must not disturb TempKey (fact sheet: Read keeps it).
  const int g = h.st(kOpGenDig, 0x02U, key_slot);
  if (g != kOk) {
    s.status = g;
    return s;
  }
  const Bytes tk = gendig_tempkey(key, key_slot, sn, nonce_tempkey(s.rand_out, s.num_in));
  s.payload = write_payload(tk, 0xC2U, addr, sn, plain);
  if (bad_mac) s.payload[40] = static_cast<std::uint8_t>(s.payload[40] ^ 0x01U);
  s.status = h.st(kOpWrite, 0xC2U, addr, s.payload);
  return s;
}

Bytes match_block(std::uint32_t m) {
  Bytes b = cat({le32(m), le32(m)});
  b.resize(32U, 0x00U);
  return b;
}

Bytes factory_key(const Bytes& sn) {
  const char label[] = "KND-ATECC-FACTORY-v1";
  Bytes m(label, label + sizeof(label) - 1U);
  m.insert(m.end(), sn.begin(), sn.end());
  return sha(m);
}

const Bytes kBind = seq(0xB0U, 32U);

// A chip as bring-up leaves it, seen from the host.
struct Provisioned {
  SimAtecc608 chip;
  Host h;
  Bytes sn;
  Bytes owner;
  explicit Provisioned(std::uint32_t seed, AteccSimOptions o = {}) : chip(seed, o), h(chip) {
    sim::sim_provision(chip, kBind.data());
    sn = h.serial();
    owner = factory_key(sn);
  }
  void set_counter(std::uint32_t v) { chip.nvm.counter[0] = v; }
  long count() { return h.counter(0); }
  // The owner's write: proof of `key` for owner slot 4 or 5, then the write under the public key it opens.
  Session owned_write(const Bytes& key, std::uint16_t owner_slot, std::uint16_t addr, const Bytes& plain) {
    Session s;
    s.status = prove(h, key, owner_slot).status;
    return s.status == kOk ? enc_write(h, factory_key(sn), owner_slot == 4U ? 7U : 1U, addr, plain) : s;
  }
  int raise_match(std::uint32_t m) { return owned_write(owner, 4U, 0x0018U, match_block(m)).status; }
};

// The chip of the encrypted-write vector (fact sheet Q5): serial 0123BB88A662A58AEE,
// slot 3 = 40..5F (a key), slot 8 = WriteConfig 4 under WriteKey 3 with clear reads,
// OTP byte i = i ^ 0x5A, both zones locked.
void vector_chip(SimAtecc608& chip) {
  std::memcpy(chip.nvm.config, kFactoryImage, sizeof(kFactoryImage));
  put16(chip.nvm.config, 36U, 0x430FU);
  chip.nvm.config[86] = 0x00U;
  chip.nvm.config[87] = 0x00U;
  const Bytes key = seq(0x40U, 32U);
  std::memcpy(chip.nvm.data[3], key.data(), 32U);
  for (std::size_t i = 0; i < 64U; ++i) chip.nvm.otp[i] = static_cast<std::uint8_t>(i ^ 0x5AU);
  chip.nvm.counter[0] = 0U;
  chip.nvm.counter[1] = 0U;
}

// ------------------------------------------------------------------ tests
void test_crc_and_framing() {
  CHECK_EQ(crc(hex("0411")), 0x4333U);
  CHECK_EQ(crc(hex("0747040200")), 0x87ABU);
  CHECK_EQ(sim::atecc_detail::crc16(hex("0747040200").data(), 5U), 0x87ABU);

  SimAtecc608 chip(7U);
  Host h(chip);
  std::uint8_t b[8] = {};
  CHECK(!chip.awake());
  CHECK(!h.bus.read(kAddr, b, 4U));                                    // asleep: NACK
  CHECK(!h.send(Host::packet(kOpInfo, 0x00U, 0x0000U, {})));           // asleep: NACK
  const std::uint8_t zero = 0x00U;
  CHECK(!h.bus.write(0x00U, &zero, 1U));  // the wake pulse is a write nobody acknowledges
  CHECK(chip.awake());
  CHECK(!h.bus.read(kAddr, b, 4U));  // not before tWHI
  h.bus.delay_us(1500U);
  CHECK(h.bus.read(kAddr, b, 4U));
  CHECK_MEM(b, hex("04113343").data(), 4U);
  // Output buffer re-read: reset (word address 0x00), read again.
  CHECK(h.word(0x00U));
  std::memset(b, 0, sizeof(b));
  CHECK(h.bus.read(kAddr, b, 4U));
  CHECK_EQ(b[1], 0x11U);

  // Info: busy while it runs, then 00 00 60 03 (608B), and the answer can be read twice.
  CHECK(h.send(Host::packet(kOpInfo, 0x00U, 0x0000U, {})));
  CHECK(chip.busy());
  CHECK(!h.bus.read(kAddr, b, 1U));
  Reply r = h.receive();
  CHECK(r.ok);
  CHECK(same(r.data, hex("00006003")));
  CHECK(h.word(0x00U));
  r = h.receive();
  CHECK(same(r.data, hex("00006003")));
  CHECK_EQ(chip.commands_run, 1U);

  // Bad CRC, count out of range: status 0xFF and nothing runs.
  Bytes p = Host::packet(kOpInfo, 0x00U, 0x0000U, {});
  p.back() = static_cast<std::uint8_t>(p.back() ^ 0x01U);
  CHECK(h.send(p));
  CHECK_EQ(h.receive().status, kCrcError);
  CHECK_EQ(chip.last_error, 0xFFU);
  CHECK(h.send(hex("0303300000")));
  CHECK_EQ(h.receive().status, kCrcError);
  CHECK_EQ(chip.commands_run, 1U);

  // A short packet: reads NACK; the next packet is taken as its rest and fails the CRC.
  p = Host::packet(kOpInfo, 0x00U, 0x0000U, {});
  CHECK(h.send(Bytes(p.begin(), p.begin() + 4)));
  h.bus.delay_us(2000U);
  CHECK(!h.bus.read(kAddr, b, 1U));
  CHECK(h.send(p));
  CHECK_EQ(h.receive().status, kCrcError);
  // A reset drops a short packet.
  CHECK(h.send(Bytes(p.begin(), p.begin() + 4)));
  CHECK(h.word(0x00U));
  CHECK(h.send(p));
  CHECK(same(h.receive().data, hex("00006003")));

  // Bytes after the count are ignored, with a note.
  const std::size_t notes = chip.notes.size();
  Bytes longer = p;
  longer.push_back(0xAAU);
  CHECK(h.send(longer));
  CHECK(same(h.receive().data, hex("00006003")));
  CHECK(chip.notes.size() > notes);

  CHECK(!h.word(0x05U));                        // unknown word address: NACK
  CHECK_EQ(h.st(0x11U, 0x00U, 0x0000U), kParse);  // 0x11 (HMAC of the 508) does not exist on the 608
  CHECK_EQ(h.st(kOpInfo, 0x07U, 0x0000U), kParse);
  CHECK_EQ(h.st(kOpInfo, 0x00U, 0x0000U, {0x01U}), kParse);

  // Sleep: NACK until the next wake, which answers 0x11 again.
  CHECK(h.sleep());
  CHECK(!chip.awake());
  CHECK(!h.bus.read(kAddr, b, 4U));
  CHECK(h.wake());
  // Idle: NACK too until a wake.
  CHECK(h.idle());
  CHECK(!h.send(Host::packet(kOpInfo, 0x00U, 0x0000U, {})));
  CHECK(h.wake());
}

void test_watchdog_and_idle() {
  SimAtecc608 chip(3U);
  Host h(chip);
  const Bytes tk = seq(0x01U, 32U);
  CHECK_EQ(h.st(kOpNonce, 0x03U, 0x0000U, tk), kOk);
  CHECK(chip.tempkey_valid());
  CHECK_EQ(h.st(kOpSha, 0x00U, 0x0000U), kOk);
  CHECK_EQ(h.st(kOpSha, 0x01U, 5U, hex("6162636465")), kOk);  // digest mode takes 1..64 bytes

  // Idle keeps TempKey and the SHA context, for any time.
  CHECK(h.idle());
  h.bus.delay_us(5000000U);
  CHECK(h.wake());
  CHECK(chip.tempkey_valid());
  CHECK(chip.sha_context_active());
  Reply r = h.run(kOpSha, 0x02U, 3U, hex("666768"));
  CHECK(same(r.data, sha(hex("6162636465666768"))));
  CHECK_EQ(h.st(kOpNonce, 0x03U, 0x0000U, tk), kOk);

  // After wake the chip stays up for the whole period...
  CHECK(h.fresh());
  h.bus.delay_us(650000U);
  CHECK(chip.awake());
  // ...and a wake pulse on an awake chip does not restart the watchdog.
  const std::uint8_t zero = 0x00U;
  (void)h.bus.write(0x00U, &zero, 1U);
  CHECK(chip.awake());
  h.bus.delay_us(60000U);
  CHECK(!chip.awake());
  CHECK(!chip.tempkey_valid());  // the watchdog sleep loses SRAM
  CHECK(h.wake());
  CHECK_EQ(h.st(kOpSha, 0x02U, 0U), kExec);  // no SHA context any more

  // 0xEE: not enough time left before the watchdog, so the command does not run.
  CHECK(h.fresh());
  h.bus.delay_us(690000U);
  CHECK(h.send(Host::packet(kOpCounter, 0x00U, 0x0000U, {})));
  r = h.receive();
  CHECK_EQ(r.status, kWatchdog);
  CHECK_EQ(chip.last_error, 0xEEU);

  // Sleep (word address 0x01) also loses TempKey.
  CHECK_EQ(h.st(kOpNonce, 0x03U, 0x0000U, tk), kOk);
  CHECK(h.sleep());
  CHECK(h.wake());
  CHECK(!chip.tempkey_valid());
}

void test_random_and_info() {
  SimAtecc608 blank(9U);
  Host h(blank);
  Reply r = h.run(kOpRandom, 0x00U, 0x0000U);
  CHECK_EQ(r.data.size(), 32U);
  Bytes pattern;
  for (int i = 0; i < 8; ++i) pattern = cat({pattern, hex("FFFF0000")});
  CHECK(same(r.data, pattern));  // fixed pattern before the config lock
  CHECK(same(h.run(kOpInfo, 0x00U, 0x0000U).data, hex("00006003")));

  Provisioned p(10U);
  const Bytes a = p.h.run(kOpRandom, 0x00U, 0x0000U).data;
  const Bytes b = p.h.run(kOpRandom, 0x00U, 0x0000U).data;
  CHECK_EQ(a.size(), 32U);
  CHECK(!same(a, pattern));
  CHECK(!same(a, b));
}

void test_config_data_and_locks() {
  // The fact sheet's factory dump: CryptoAuthLib's calib_crc over its 128 bytes is 0xD562.
  SimAtecc608 chip(2U);
  std::memcpy(chip.nvm.config, kFactoryImage, sizeof(kFactoryImage));
  Host h(chip);
  Bytes img = h.config();
  CHECK(same(img, Bytes(kFactoryImage, kFactoryImage + 128)));
  CHECK_EQ(crc(img), 0xD562U);
  CHECK_EQ(h.lock(0x00U, 0xD563U), kExec);  // wrong summary
  CHECK(!chip.config_locked());

  // Write the planned bytes as CryptoAuthLib does: 4-byte words from byte 16, never 84-87.
  CHECK_EQ(h.st(kOpWrite, 0x00U, 0x0000U, hex("00000000")), kExec);  // bytes 0-3: serial
  CHECK_EQ(h.st(kOpWrite, 0x00U, 0x0003U, hex("00000000")), kExec);  // bytes 12-15
  CHECK_EQ(h.st(kOpWrite, 0x00U, 0x0015U, hex("00000000")), kExec);  // bytes 84-87: UpdateExtra / Lock only
  CHECK_EQ(h.st(kOpWrite, 0x80U, 0x0010U, Bytes(32, 0U)), kExec);    // block 2 as a whole covers 84-87
  Bytes planned(kFactoryImage, kFactoryImage + 128);
  apply_plan(planned.data());
  for (std::uint16_t off = 16U; off < 128U; off = static_cast<std::uint16_t>(off + 4U)) {
    if (off == 84U) continue;
    const std::uint16_t addr = static_cast<std::uint16_t>(((off / 32U) << 3) | ((off % 32U) / 4U));
    CHECK_EQ(h.st(kOpWrite, 0x00U, addr, Bytes(planned.begin() + off, planned.begin() + off + 4)), kOk);
  }
  img = h.config();
  CHECK(same(img, planned));
  CHECK_EQ(crc(img), 0x6C1CU);
  CHECK_EQ(h.st(kOpUpdateExtra, 0x00U, 0x0012U), kExec);  // UpdateExtra waits for the config lock (GUESS)
  CHECK_EQ(h.st(kOpCounter, 0x01U, 0x0000U), kExec);      // so does Counter(increment) (GUESS)
  CHECK_EQ(h.st(kOpRead, 0x82U, 0x0010U), kExec);         // no data reads before the locks
  CHECK_EQ(h.st(kOpWrite, 0x82U, 0x0010U, Bytes(32, 0U)), kExec);  // no data writes before the config lock
  CHECK_EQ(h.lock(0x00U, 0x6C1CU), kOk);
  CHECK(chip.config_locked());
  CHECK_EQ(h.lock(0x00U, 0x6C1CU), kExec);
  CHECK_EQ(h.st(kOpWrite, 0x00U, 0x0004U, hex("C0000000")), kExec);  // config is permanent now

  // UserExtra: once, while it is 0x00. Mode 2 (508 counter decrement) is refused (P7).
  CHECK_EQ(h.st(kOpUpdateExtra, 0x00U, 0x0012U), kOk);
  CHECK_EQ(h.st(kOpUpdateExtra, 0x00U, 0x0013U), kExec);
  CHECK_EQ(h.st(kOpUpdateExtra, 0x02U, 0x0000U), kExec);
  CHECK_EQ(chip.nvm.config[84], 0x12U);

  // Data zone before the data lock: 32-byte writes only, every byte of every slot, then OTP.
  CHECK_EQ(h.st(kOpWrite, 0x02U, 0x0010U, hex("01020304")), kExec);
  for (unsigned s = 0; s < 16U; ++s) {
    for (std::size_t blk = 0; blk * 32U < slot_size(s); ++blk) {
      Bytes d(32);
      for (std::size_t i = 0; i < 32U; ++i) d[i] = data_pattern(s, blk * 32U + i);
      const std::uint16_t addr = static_cast<std::uint16_t>((blk << 8) | (s << 3));
      CHECK_EQ(h.st(kOpWrite, 0x82U, addr, d), kOk);
    }
  }
  for (std::uint16_t blk = 0; blk < 2U; ++blk) {
    Bytes d(32);
    for (std::size_t i = 0; i < 32U; ++i) d[i] = static_cast<std::uint8_t>((blk * 32U + i) ^ 0x5AU);
    CHECK_EQ(h.st(kOpWrite, 0x81U, static_cast<std::uint16_t>(blk << 3), d), kOk);
  }
  CHECK_EQ(chip.nvm.data[1][35], data_pattern(1U, 35U));  // the short last block took its 4 bytes
  CHECK_EQ(h.st(kOpRead, 0x81U, 0x0000U), kExec);         // OTP is not readable before the data lock
  CHECK_EQ(h.lock(0x01U, 0xA188U), kExec);
  CHECK(!chip.data_locked());
  CHECK_EQ(h.lock(0x01U, 0xA187U), kOk);  // CAL's rule: slots 0..15 in order, then OTP; 1272 bytes
  CHECK(chip.data_locked());
  CHECK_EQ(h.lock(0x01U, 0xA187U), kExec);
  CHECK_EQ(h.st(kOpWrite, 0x81U, 0x0000U, Bytes(32, 0U)), kExec);  // OTP is read-only after the data lock
  CHECK_EQ(h.read32(0x01U, 0x0008U)[0], 0x7AU);                     // OTP byte 32 = 32 ^ 0x5A
  CHECK_EQ(h.st(kOpLock, 0x0EU, 0x0000U), kExec);  // slot 3 is not Lockable (P18)

  // Factory KeyConfig: slots 0-2 are ECC private keys, which the data CRC skips (1164 bytes).
  SimAtecc608 fac(4U);
  std::memcpy(fac.nvm.config, kFactoryImage, sizeof(kFactoryImage));
  fac.nvm.config[87] = 0x00U;
  for (unsigned s = 0; s < 16U; ++s) {
    for (std::size_t i = 0; i < slot_size(s); ++i) fac.nvm.data[s][i] = data_pattern(s, i);
  }
  for (std::size_t i = 0; i < 64U; ++i) fac.nvm.otp[i] = static_cast<std::uint8_t>(i ^ 0x5AU);
  Host hf(fac);
  CHECK_EQ(hf.st(kOpWrite, 0x82U, 0x0000U, Bytes(32, 0U)), kExec);  // no Write into a private key slot
  CHECK_EQ(hf.lock(0x01U, 0xA187U), kExec);
  CHECK_EQ(hf.lock(0x01U, 0x4AC9U), kOk);

  // The no-CRC bit locks whatever is there.
  SimAtecc608 nocrc(5U);
  Host hn(nocrc);
  CHECK_EQ(hn.lock(0x80U, 0x0000U), kOk);
  CHECK(nocrc.config_locked());
}

void test_counter() {
  // Counter 0 preload in bytes 52-59 before the config lock (P19); fact sheet Q7 encodings.
  std::uint8_t enc[8];
  sim::atecc_detail::counter_encode(0U, enc);
  CHECK_MEM(enc, hex("FFFFFFFF00000000").data(), 8U);
  sim::atecc_detail::counter_encode(32U, enc);
  CHECK_MEM(enc, hex("FFFF000000010000").data(), 8U);
  sim::atecc_detail::counter_encode(64U, enc);
  CHECK_MEM(enc, hex("FFFF000000020001").data(), 8U);
  sim::atecc_detail::counter_encode(2097151U, enc);
  CHECK_MEM(enc, hex("00000001FFFFFFFF").data(), 8U);
  for (std::uint32_t v : {0U, 1U, 15U, 16U, 17U, 31U, 32U, 47U, 48U, 1000U, 65535U, 2097150U, 2097151U}) {
    sim::atecc_detail::counter_encode(v, enc);
    CHECK_EQ(sim::atecc_detail::counter_decode(enc), v);
  }

  SimAtecc608 chip(12U);
  Host h(chip);
  CHECK_EQ(h.st(kOpWrite, 0x00U, 0x000DU, hex("FFFF0000")), kOk);  // bytes 52-55
  CHECK_EQ(h.st(kOpWrite, 0x00U, 0x000EU, hex("00020001")), kOk);  // bytes 56-59
  CHECK_EQ(h.counter(0U), 64);                                     // Read works before the lock
  const Bytes img = h.config();
  CHECK_EQ(h.lock(0x00U, crc(img)), kOk);
  CHECK_EQ(h.counter(0U), 64);
  const Reply r = h.run(kOpCounter, 0x01U, 0x0000U);
  CHECK(same(r.data, le32(65U)));  // increment answers the new value, little-endian
  CHECK_EQ(h.counter(1U), 0);
  CHECK_EQ(h.st(kOpCounter, 0x01U, 0x0001U), kOk);
  CHECK_EQ(h.counter(1U), 1);
  CHECK_EQ(h.st(kOpCounter, 0x02U, 0x0000U), kParse);
  CHECK_EQ(h.st(kOpCounter, 0x00U, 0x0002U), kParse);
  // The stored form follows the counter.
  const Bytes c = h.read32(0x00U, 0x0008U);  // bytes 32-63
  sim::atecc_detail::counter_encode(65U, enc);
  CHECK_MEM(c.data() + 20, enc, 8U);
  // The natural maximum: no count past 2097151.
  chip.nvm.counter[1] = 2097151U;
  CHECK_EQ(h.st(kOpCounter, 0x01U, 0x0001U), kExec);
  CHECK_EQ(h.counter(1U), 2097151);
}

void test_hmac_vectors() {
  // Microchip's hardware test (fact sheet Q8): 65-byte message, so Start, one 64-byte Update, finalize.
  const Bytes key = hex("3780e63d4968ade5d822c013fcc323845d1b569fe705b60006feec145a0db1e3");
  const Bytes msg = hex(
      "6fb3ec66f9eb070a719bebbe708b93a65b201b78e2d26d8cccdf1c33f741904a9ade640fce000c334d04bb30795683dca09dbf3e7e"
      "32aea103d760e857a6d6211c");
  CHECK_EQ(msg.size(), 65U);
  SimAtecc608 chip(5U);
  sim::sim_provision(chip, key.data());
  Host h(chip);
  CHECK_EQ(h.hmac_start(2U), kOk);
  CHECK_EQ(h.counter(0U), 1);  // counted at Start (P1 default)
  CHECK_EQ(h.st(kOpSha, 0x01U, 64U, Bytes(msg.begin(), msg.begin() + 64)), kOk);
  CHECK_EQ(h.st(kOpSha, 0x01U, 32U, Bytes(32, 0U)), kParse);  // HMAC updates carry 64 bytes
  const Reply r = h.hmac_final(Bytes(msg.begin() + 64, msg.end()));
  CHECK(same(r.data, hex("297f22b8d251b063a7c08dcf4dba0d1fb35d32a3baab15aceaf4391c4adb3277")));
  CHECK_EQ(chip.hmacs_answered, 1U);
  CHECK_EQ(h.counter(0U), 1);  // finalize costs nothing (P1 default)
  CHECK(!chip.sha_context_active());

  // P15: 0, 32 and 64 bytes equal the host HMAC.
  for (std::size_t n : {std::size_t{0}, std::size_t{32}, std::size_t{64}}) {
    Bytes out;
    const Bytes m = seq(static_cast<std::uint8_t>(n), n);
    CHECK_EQ(h.hmac_slot(2U, m, &out), kOk);
    CHECK(same(out, hmac(key, m)));
  }
  CHECK_EQ(h.counter(0U), 4);
  CHECK_EQ(chip.hmacs_answered, 4U);

  // An HMAC answer that is never read has not left the chip.
  CHECK_EQ(h.hmac_start(2U), kOk);
  CHECK(h.fresh());
  CHECK(h.send(Host::packet(kOpSha, 0xC2U, 0U, {})));
  h.bus.delay_us(40000U);
  CHECK(h.sleep());
  CHECK_EQ(chip.hmacs_answered, 4U);
  CHECK_EQ(h.counter(0U), 5);
}

void test_walk() {
  // "31 uses left, at the match refused with 0x0F, counter unchanged, higher match works again".
  Provisioned p(6U);
  Host& h = p.h;
  CHECK_EQ(p.count(), 0);
  CHECK(same(h.read32(0x02U, 0x0018U), match_block(32U)));  // slot 3 reads in clear
  Bytes out;
  CHECK_EQ(h.hmac_slot(2U, seq(0x00U, 32U), &out), kOk);
  CHECK(same(out, hmac(kBind, seq(0x00U, 32U))));
  CHECK_EQ(p.count(), 1);  // 31 uses left
  for (int i = 0; i < 31; ++i) CHECK_EQ(h.hmac_slot(2U, seq(0x00U, 32U), nullptr), kOk);
  CHECK_EQ(p.count(), 32);
  CHECK_EQ(p.chip.hmacs_answered, 32U);
  CHECK_EQ(h.hmac_start(2U), kExec);
  CHECK_EQ(p.chip.last_error, 0x0FU);
  CHECK_EQ(p.count(), 32);
  CHECK_EQ(h.hmac_final(seq(0x00U, 32U)).status, kExec);  // no context: nothing to finalize
  CHECK_EQ(h.st(kOpCounter, 0x01U, 0x0000U), kExec);      // P3: Counter(increment) stops at the match too
  CHECK_EQ(p.count(), 32);
  CHECK_EQ(p.chip.hmacs_answered, 32U);
  // P13: a higher match value makes the key usable again.
  CHECK_EQ(p.raise_match(64U), kOk);
  CHECK(same(h.read32(0x02U, 0x0018U), match_block(64U)));
  CHECK_EQ(h.hmac_slot(2U, seq(0x00U, 32U), nullptr), kOk);
  CHECK_EQ(p.count(), 33);
  // Raising the counter by hand: 31 increments need idle/wake in between (775 ms > watchdog).
  for (int i = 0; i < 31; ++i) CHECK_EQ(h.st(kOpCounter, 0x01U, 0x0000U), kOk);
  CHECK_EQ(p.count(), 64);
  CHECK_EQ(h.hmac_start(2U), kExec);
}

void test_encrypted_write_vector() {
  SimAtecc608 chip(8U);
  vector_chip(chip);
  Host h(chip);
  const Bytes sn = hex(kSerialHex);
  CHECK(same(h.serial(), sn));
  const Bytes num_in = seq(0x00U, 20U);
  const Bytes rand_out = seq(0xA0U, 32U);
  std::memcpy(chip.forced_random, rand_out.data(), 32U);
  chip.force_random = true;
  CHECK(same(nonce_tempkey(rand_out, num_in),
             hex("bee176f91b7f8d191759f8a596f2065d6805a5cf831563b7d512574ec54a3169")));
  CHECK(same(gendig_tempkey(seq(0x40U, 32U), 3U, sn, nonce_tempkey(rand_out, num_in)),
             hex("fdcd9bef9891aa6fd4699eb63876c81c09ea026b806e24a9d1926d65bc0fdeb8")));
  const Bytes plain = cat({hex("4000000040000000"), Bytes(24, 0U)});
  const Bytes cipher = hex("bdcd9befd891aa6fd4699eb63876c81c09ea026b806e24a9d1926d65bc0fdeb8");
  const Bytes mac_c2 = hex("8d7d995d4e8b8044a194ff0970100e8f3692d76c5b6e0c83f67165560b627247");
  const Bytes mac_82 = hex("880eacf9620723cf601883d12f6eaa5d1260eef3cee3d6fc68c95c84eee98a60");

  auto setup = [&]() {
    const Reply n = h.run(kOpNonce, 0x00U, 0x0000U, num_in);
    CHECK(same(n.data, rand_out));
    CHECK_EQ(h.st(kOpGenDig, 0x02U, 0x0003U), kOk);
  };
  // The bad ones first: a wrong MAC, and the 0x82 form with the MAC of 0xC2. Each uses up TempKey.
  setup();
  Bytes bad = cat({cipher, mac_c2});
  bad[63] = static_cast<std::uint8_t>(bad[63] ^ 0x80U);
  const Bytes before(chip.nvm.data[8], chip.nvm.data[8] + 32);
  CHECK_EQ(h.st(kOpWrite, 0xC2U, 0x0040U, bad), kExec);
  CHECK_EQ(h.st(kOpWrite, 0xC2U, 0x0040U, cat({cipher, mac_c2})), kExec);  // TempKey is gone
  setup();
  CHECK_EQ(h.st(kOpWrite, 0x82U, 0x0040U, cat({cipher, mac_c2})), kExec);
  CHECK(same(Bytes(chip.nvm.data[8], chip.nvm.data[8] + 32), before));
  // Zone byte 0x82 with its own MAC is an encrypted write too (Coldcard).
  setup();
  CHECK_EQ(h.st(kOpWrite, 0x82U, 0x0040U, cat({cipher, mac_82})), kOk);
  CHECK(same(h.read32(0x02U, 0x0040U), plain));
  std::memcpy(chip.nvm.data[8], before.data(), 32U);
  CHECK_EQ(h.st(kOpWrite, 0x82U, 0x0040U, plain), kExec);  // clear write to an encrypted-write slot
  // The vector itself.
  setup();
  CHECK_EQ(h.st(kOpWrite, 0xC2U, 0x0040U, cat({cipher, mac_c2})), kOk);
  CHECK(same(h.read32(0x02U, 0x0040U), plain));
  CHECK(!chip.tempkey_valid());
  // The host helper gives the same payload.
  CHECK(same(write_payload(hex("fdcd9bef9891aa6fd4699eb63876c81c09ea026b806e24a9d1926d65bc0fdeb8"), 0xC2U, 0x0040U,
                           sn, plain),
             cat({cipher, mac_c2})));
}

void test_encrypted_read_and_slot_lock() {
  // Slot 3 of the factory config (0x8FC4) is secret with EncryptRead under ReadKey 4.
  SimAtecc608 chip(18U);
  vector_chip(chip);
  const Bytes read_key = seq(0x60U, 32U);
  std::memcpy(chip.nvm.data[4], read_key.data(), 32U);
  Host h(chip);
  const Bytes sn = h.serial();
  CHECK_EQ(h.st(kOpRead, 0x82U, 0x0018U), kExec);  // not in clear
  CHECK_EQ(h.st(kOpRead, 0x02U, 0x0018U), kExec);  // not 4 bytes either
  const Bytes num_in = seq(0x05U, 20U);
  Reply n = h.run(kOpNonce, 0x00U, 0x0000U, num_in);
  CHECK_EQ(h.st(kOpGenDig, 0x02U, 0x0004U), kOk);
  const Bytes tk = gendig_tempkey(read_key, 4U, sn, nonce_tempkey(n.data, num_in));
  Reply r = h.run(kOpRead, 0x82U, 0x0018U);
  CHECK_EQ(r.data.size(), 32U);
  Bytes plain(32);
  for (std::size_t i = 0; i < 32U && i < r.data.size(); ++i) plain[i] = static_cast<std::uint8_t>(r.data[i] ^ tk[i]);
  CHECK(same(plain, seq(0x40U, 32U)));
  CHECK_EQ(h.st(kOpRead, 0x82U, 0x0018U), kExec);  // TempKey used up
  // GenDig over another slot does not open it.
  n = h.run(kOpNonce, 0x00U, 0x0000U, num_in);
  CHECK_EQ(h.st(kOpGenDig, 0x02U, 0x0005U), kOk);
  CHECK_EQ(h.st(kOpRead, 0x82U, 0x0018U), kExec);

  // Slot lock: slot 8 has Lockable = 1 in the factory KeyConfig (0x003C); no CRC.
  CHECK_EQ(h.lock(0x22U, 0x0000U), kOk);
  CHECK_EQ(h.lock(0x22U, 0x0000U), kExec);
  CHECK_EQ(h.st(kOpWrite, 0x82U, 0x0040U, Bytes(32, 0U)), kExec);
  CHECK_EQ(chip.nvm.config[88], 0xFFU);
  CHECK_EQ(chip.nvm.config[89], 0xFEU);
}

void test_mac_gendig_checkmac_vectors() {
  // Expected values from CryptoAuthLib's atcah_mac / atcah_gen_dig / atcah_check_mac on the same inputs.
  SimAtecc608 chip(13U);
  vector_chip(chip);
  Host h(chip);
  const Bytes chal = seq(0x80U, 32U);
  CHECK(same(h.run(kOpMac, 0x40U, 0x0003U, chal).data,
             hex("9790cd41497c3099dd95419a17283373cb0bcbd849b4e4c3378f7bb24f01db37")));
  CHECK(same(h.run(kOpMac, 0x10U, 0x0003U, chal).data,
             hex("d4314bd10bea5b054e3253bfe6990fd1064027c7e389163a2509b26abd1be21a")));
  // Random nonce, GenDig over counter 0 (= 37), MAC with TempKey as the second block.
  chip.nvm.counter[0] = 37U;
  std::memcpy(chip.forced_random, seq(0xA0U, 32U).data(), 32U);
  chip.force_random = true;
  CHECK_EQ(h.st(kOpNonce, 0x00U, 0x0000U, seq(0x00U, 20U)), kOk);
  CHECK_EQ(h.st(kOpGenDig, 0x04U, 0x0000U), kOk);
  CHECK(same(h.run(kOpMac, 0x41U, 0x0003U).data,
             hex("8c3a355b8ec77f3757f2c7218ecc22b9d157728e3646f93e513c6ec301a34ba8")));
  CHECK_EQ(h.st(kOpMac, 0x41U, 0x0003U), kExec);  // MAC used TempKey up
  // MAC mode bit 2 must equal SourceFlag: a fixed (pass-through) TempKey needs bit 2.
  CHECK_EQ(h.st(kOpNonce, 0x03U, 0x0000U, seq(0x00U, 32U)), kOk);
  CHECK_EQ(h.st(kOpMac, 0x01U, 0x0003U), kExec);
  CHECK_EQ(h.st(kOpNonce, 0x03U, 0x0000U, seq(0x00U, 32U)), kOk);
  CHECK_EQ(h.st(kOpMac, 0x05U, 0x0003U), kOk);
  // CheckMac, basic mode 0.
  const Bytes od = seq(0x01U, 13U);
  const Bytes resp = hex("c9000248161fbd023414a7380a05009a96eb3a00085ca05acebbcfc99f4a9d1e");
  CHECK_EQ(h.st(kOpCheckMac, 0x00U, 0x0003U, cat({chal, resp, od})), kOk);
  Bytes wrong = resp;
  wrong[0] = static_cast<std::uint8_t>(wrong[0] ^ 0x01U);
  CHECK_EQ(h.st(kOpCheckMac, 0x00U, 0x0003U, cat({chal, wrong, od})), kMiscompare);
  CHECK_EQ(h.st(kOpCheckMac, 0x00U, 0x0003U, cat({chal, resp})), kParse);
  // The helper of the proof, mode 0x01, against CAL atcah_check_mac.
  CHECK(same(check_mac_response(seq(0x40U, 32U), nonce_tempkey(seq(0xA0U, 32U), seq(0x00U, 20U)), hex(kSerialHex), od),
             hex("0b09340c9091ffa9d1fc8e8a8fd728cce59b09974a7601d5e60c83b396694707")));
}

void test_req_auth() {
  // KeyConfig.ReqAuth: slot 7 after a proof for slot 4, slot 1 after one for slot 5, once.
  Provisioned p(34U);
  Host& h = p.h;
  const Bytes factory = factory_key(p.sn);
  auto gendig = [&](std::uint16_t slot) {
    CHECK_EQ(h.st(kOpNonce, 0x00U, 0x0000U, seq(0x00U, 20U)), kOk);
    return h.st(kOpGenDig, 0x02U, slot);
  };
  CHECK_EQ(gendig(7U), kExec);
  CHECK_EQ(gendig(1U), kExec);
  CHECK_EQ(prove(h, p.owner, 4U).status, kOk);
  CHECK(p.chip.authorised(4U));
  CHECK_EQ(gendig(1U), kExec);  // the other one's
  CHECK_EQ(gendig(7U), kOk);    // Nonce in between, and idle / wake before each command: the proof stays
  CHECK(!p.chip.authorised(4U));
  CHECK_EQ(gendig(7U), kExec);  // used up
  CHECK_EQ(prove(h, p.owner, 5U).status, kOk);
  CHECK_EQ(gendig(7U), kExec);
  CHECK_EQ(gendig(1U), kOk);
  // A wrong key opens nothing, and does not take back what a right one opened.
  CHECK_EQ(prove(h, seq(0x00U, 32U), 4U).status, kMiscompare);
  CHECK_EQ(gendig(7U), kExec);
  CHECK_EQ(prove(h, p.owner, 4U).status, kOk);
  CHECK_EQ(prove(h, seq(0x00U, 32U), 4U).status, kMiscompare);
  CHECK_EQ(gendig(7U), kOk);
  // Sleep ends it.
  CHECK_EQ(prove(h, p.owner, 4U).status, kOk);
  CHECK(h.sleep());
  CHECK_EQ(gendig(7U), kExec);
  // ReqRandom: neither a challenge nor a nonce of the host's choice.
  const Bytes od(13, 0U);
  CHECK_EQ(h.st(kOpCheckMac, 0x00U, 0x0004U, Bytes(77, 0U)), kExec);
  const Bytes mine = seq(0x00U, 32U);
  CHECK_EQ(h.st(kOpNonce, 0x03U, 0x0000U, mine), kOk);
  CHECK_EQ(h.st(kOpCheckMac, 0x05U, 0x0004U, cat({Bytes(32, 0U), check_mac_response(p.owner, mine, p.sn, od), od})),
           kExec);
  // The same proof twice: the second nonce is another one.
  const Proof rec = prove(h, p.owner, 4U);
  CHECK_EQ(gendig(7U), kOk);
  CHECK_EQ(h.st(kOpNonce, 0x00U, 0x0000U, rec.num_in), kOk);
  CHECK_EQ(h.st(kOpCheckMac, 0x01U, 0x0004U, rec.body), kMiscompare);
  // NoMac: the chip does not make the proof itself.
  CHECK_EQ(h.st(kOpNonce, 0x00U, 0x0000U, seq(0x00U, 20U)), kOk);
  CHECK_EQ(h.st(kOpMac, 0x01U, 0x0004U), kExec);
  p.chip.defects.no_mac_ignored = true;
  const Reply n = h.run(kOpNonce, 0x00U, 0x0000U, seq(0x00U, 20U));
  const Reply mac = h.run(kOpMac, 0x01U, 0x0004U);
  CHECK(same(mac.data, check_mac_response(p.owner, nonce_tempkey(n.data, seq(0x00U, 20U)), p.sn,
                                          cat({{kOpMac, 0x01U, 0x04U, 0x00U}, Bytes(9, 0U)}))));
  p.chip.defects.no_mac_ignored = false;
  CHECK(same(factory, p.owner));
}

void test_sha_and_context() {
  // Digest mode: context out and back in gives the same hash.
  Provisioned p(14U);
  Host& h = p.h;
  const Bytes m = seq(0x00U, 100U);
  CHECK_EQ(h.st(kOpSha, 0x00U, 0x0000U), kOk);
  CHECK_EQ(h.st(kOpSha, 0x01U, 64U, Bytes(m.begin(), m.begin() + 64)), kOk);
  CHECK_EQ(h.st(kOpSha, 0x01U, 5U, Bytes(m.begin() + 64, m.begin() + 69)), kOk);
  const Reply ctx = h.run(kOpSha, 0x06U, 0x0000U);
  CHECK_EQ(ctx.data.size(), 45U);
  CHECK_EQ(h.st(kOpSha, 0x00U, 0x0000U), kOk);  // a new start drops it
  CHECK_EQ(h.st(kOpSha, 0x07U, static_cast<std::uint16_t>(ctx.data.size()), ctx.data), kOk);
  Reply r = h.run(kOpSha, 0xC2U, 31U, Bytes(m.begin() + 69, m.end()));
  CHECK(same(r.data, sha(m)));
  // Finalize to TempKey (target 0x00) leaves the digest there as well.
  CHECK_EQ(h.st(kOpSha, 0x00U, 0x0000U), kOk);
  r = h.run(kOpSha, 0x02U, 3U, hex("616263"));
  CHECK(same(r.data, sha(hex("616263"))));
  CHECK(p.chip.tempkey_valid());
  CHECK_EQ(h.st(kOpSha, 0x82U, 0U), kParse);  // target 0x80 does not exist

  // P5: one Start buys one HMAC. Finalize twice, read and write the context: all refused.
  CHECK_EQ(h.hmac_start(2U), kOk);
  CHECK_EQ(h.hmac_final(seq(0x00U, 32U)).status, kOk);
  CHECK_EQ(h.hmac_final(seq(0x00U, 32U)).status, kExec);
  CHECK_EQ(h.hmac_start(2U), kOk);
  CHECK_EQ(h.st(kOpSha, 0x06U, 0x0000U), kExec);
  CHECK_EQ(h.st(kOpSha, 0x07U, 40U, Bytes(40, 0U)), kExec);
  r = h.hmac_final(seq(0x10U, 32U));
  CHECK(same(r.data, hmac(kBind, seq(0x10U, 32U))));  // the HMAC context was not replaced
  CHECK_EQ(p.count(), 2);
  CHECK_EQ(p.chip.hmacs_answered, 2U);
  // HMAC start with a private key slot or an unknown slot.
  p.chip.nvm.config[96U + 2U * 9U] = 0x13U;  // pretend slot 9 is an ECC private key (test only)
  CHECK_EQ(h.hmac_start(9U), kExec);
  CHECK_EQ(h.hmac_start(16U), kParse);
}

void test_kdf() {
  // PRF vector (Microchip hardware test): key in TempKey, 64 bytes out, IO protection off.
  SimAtecc608 chip(15U);
  vector_chip(chip);
  Host h(chip);
  CHECK_EQ(h.st(kOpNonce, 0x03U, 0x0000U, cat({seq(0x00U, 16U), seq(0x00U, 16U)})), kOk);
  Reply r = h.run(kOpKdf, 0x10U, 0x0000U, cat({le32(0x10000101U), seq(0x00U, 16U)}));
  CHECK(same(r.data, hex("1EBCBE62005AB948FDFFE1C402AABA354EC676050C9BC1AAE1FF5B1509A4A04A44254664C2A480F5B77EA2D10"
                         "20C7BA4B3640C4AC793324C26D6FDDFDB1F011A")));

  // HKDF from slot 2 to the bus when ChipOptions allow it: the plain HMAC comes back, and it counts.
  {
    SimAtecc608 c2(16U);
    sim::sim_provision(c2, kBind.data());
    put16(c2.nvm.config, 90U, 0x0000U);
    Host h2(c2);
    const Bytes m = seq(0x20U, 32U);
    r = h2.run(kOpKdf, 0x52U, 0x0002U, cat({le32((32U << 24) | 2U), m}));
    CHECK(same(r.data, hmac(kBind, m)));
    CHECK_EQ(h2.counter(0U), 1);
    CHECK_EQ(c2.hmacs_answered, 1U);
  }

  // Planned config (KDF output must stay in the chip): refused, but counted first (GUESS).
  Provisioned p(17U);
  const Bytes m = seq(0x20U, 32U);
  CHECK_EQ(p.h.st(kOpKdf, 0x52U, 0x0002U, cat({le32((32U << 24) | 2U), m})), kExec);
  CHECK_EQ(p.count(), 1);
  CHECK_EQ(p.h.st(kOpKdf, 0x56U, 0x0002U, cat({le32((32U << 24) | 2U), m})), kExec);  // encrypted output too
  CHECK_EQ(p.count(), 2);
  // KDF into TempKey is allowed and counts.
  CHECK_EQ(p.h.st(kOpKdf, 0x42U, 0x0002U, cat({le32((32U << 24) | 2U), m})), kOk);
  CHECK_EQ(p.count(), 3);
  // The KdfIvLoc / KdfIvStr rule: with the factory bytes 72-74 (00 00 00) an HKDF message that starts
  // 00 00 leaves in clear despite the protection. Byte 72 = 0xF0 (planned) turns this off.
  const Bytes iv = cat({hex("0000"), seq(0x01U, 30U)});
  CHECK_EQ(p.chip.nvm.config[72], 0xF0U);
  p.chip.nvm.config[72] = 0x00U;
  r = p.h.run(kOpKdf, 0x52U, 0x0002U, cat({le32((32U << 24) | 3U), iv}));
  CHECK(same(r.data, hmac(kBind, iv)));
  p.chip.nvm.config[72] = 0xF0U;
  CHECK_EQ(p.h.st(kOpKdf, 0x52U, 0x0002U, cat({le32((32U << 24) | 3U), iv})), kExec);
  CHECK_EQ(p.count(), 5);
  // Length byte must match the message.
  CHECK_EQ(p.h.st(kOpKdf, 0x42U, 0x0002U, cat({le32((31U << 24) | 2U), m})), kParse);
}

// P6: every other command that names slot 2 counts and is refused at the match.
void test_limited_other_commands() {
  struct Case {
    const char* name;
    int (*run)(Provisioned& p);
    int expect;  // status below the match
  };
  const Case cases[] = {
      {"MAC", [](Provisioned& p) { return p.h.st(kOpMac, 0x00U, 0x0002U, seq(0x00U, 32U)); }, kOk},
      {"GenDig",
       [](Provisioned& p) {
         if (p.h.st(kOpNonce, 0x03U, 0x0000U, seq(0x00U, 32U)) != kOk) return kNoAnswer;
         return p.h.st(kOpGenDig, 0x02U, 0x0002U);
       },
       kOk},
      {"CheckMac",
       [](Provisioned& p) { return p.h.st(kOpCheckMac, 0x00U, 0x0002U, Bytes(77, 0x00U)); }, kMiscompare},
      {"KDF PRF",
       [](Provisioned& p) { return p.h.st(kOpKdf, 0x02U, 0x0002U, cat({le32(0x10000001U), seq(0x00U, 16U)})); },
       kOk},
      {"KDF HKDF",
       [](Provisioned& p) { return p.h.st(kOpKdf, 0x42U, 0x0002U, cat({le32((16U << 24) | 2U), seq(0x00U, 16U)})); },
       kOk},
      {"AES", [](Provisioned& p) { return p.h.st(kOpAes, 0x00U, 0x0002U, seq(0x00U, 16U)); }, kExec},
  };
  for (const Case& c : cases) {
    Provisioned p(20U);
    p.set_counter(31U);
    const int below = c.run(p);
    CHECK_EQ(below, c.expect);
    CHECK_EQ(p.count(), 32);
    const int at = c.run(p);
    CHECK_EQ(at, kExec);
    CHECK_EQ(p.count(), 32);
    if (below != c.expect || p.count() != 32) std::printf("  (case %s)\n", c.name);

    // Switch other_commands_count off: no count, no refusal - the unlimited oracle the driver must expect.
    AteccSimOptions o;
    o.other_commands_count = false;
    Provisioned q(21U, o);
    q.set_counter(32U);
    CHECK_EQ(c.run(q), c.expect);
    CHECK_EQ(q.count(), 32);
  }
  // The MAC answer of a limited key counts as an answer that left the chip.
  Provisioned p(22U);
  const Bytes chal = seq(0x00U, 32U);
  const Reply r = p.h.run(kOpMac, 0x00U, 0x0002U, chal);
  CHECK_EQ(r.data.size(), 32U);
  CHECK_EQ(p.chip.hmacs_answered, 1U);
}

void test_attacks_p8() {
  Provisioned p(30U);
  Host& h = p.h;
  const Bytes match32 = match_block(32U);
  const Bytes huge = match_block(2097120U);
  // Clear writes and 4-byte writes to the match slot.
  CHECK_EQ(h.st(kOpWrite, 0x82U, 0x0018U, huge), kExec);
  CHECK_EQ(h.st(kOpWrite, 0x02U, 0x0018U, hex("E0FF1F00")), kExec);
  CHECK_EQ(h.st(kOpWrite, 0xC2U, 0x0018U, huge), kExec);  // bit 6 but no MAC
  // Without the proof the chip won't use the write key, although everybody knows it.
  const Bytes owner(32, 0xC4U);
  std::memcpy(p.chip.nvm.data[4], owner.data(), 32U);
  std::memcpy(p.chip.nvm.data[5], owner.data(), 32U);
  const Bytes write_key = factory_key(p.sn);
  CHECK_EQ(enc_write(h, write_key, 7U, 0x0018U, huge).status, kExec);
  CHECK_EQ(p.owned_write(write_key, 4U, 0x0018U, huge).status, kMiscompare);
  CHECK_EQ(p.owned_write(seq(0x00U, 32U), 4U, 0x0018U, huge).status, kMiscompare);
  // With it: a wrong MAC, a wrong key, the wrong write key.
  CHECK_EQ(prove(h, owner, 4U).status, kOk);
  CHECK_EQ(enc_write(h, write_key, 7U, 0x0018U, huge, true).status, kExec);
  CHECK_EQ(prove(h, owner, 4U).status, kOk);
  CHECK_EQ(enc_write(h, seq(0x00U, 32U), 7U, 0x0018U, huge).status, kExec);
  CHECK_EQ(p.owned_write(owner, 5U, 0x0018U, huge).status, kExec);
  // The match value itself is public, so GenDig over slot 3 gives a TempKey anyone can compute;
  // the chip must still refuse it, because slot 3's WriteKey is 7.
  CHECK_EQ(enc_write(h, match32, 3U, 0x0018U, huge).status, kExec);
  // The same with the other slots the host can or could know.
  for (std::uint16_t s : {std::uint16_t{4}, std::uint16_t{5}}) {
    CHECK(enc_write(h, owner, s, 0x0018U, huge).status != kOk);
  }
  CHECK(same(h.read32(0x02U, 0x0018U), match32));
  // The owner's write works.
  const Session legit = p.owned_write(owner, 4U, 0x0018U, match_block(64U));
  CHECK_EQ(legit.status, kOk);
  CHECK(same(h.read32(0x02U, 0x0018U), match_block(64U)));
  // Replay of the recorded write after a fresh nonce: the MAC no longer fits.
  CHECK_EQ(prove(h, owner, 4U).status, kOk);
  CHECK_EQ(h.st(kOpNonce, 0x00U, 0x0000U, legit.num_in), kOk);
  CHECK_EQ(h.st(kOpGenDig, 0x02U, 0x0007U), kOk);
  CHECK_EQ(h.st(kOpWrite, 0xC2U, 0x0018U, legit.payload), kExec);

  // Nonce with param2 0x8000 hands the host the new TempKey and (508A data sheet, CAL; the default
  // here) keeps "GenDig over slot n" on it. With any GenDig that needs no proof the match could be
  // written by anybody. That is why the write keys have ReqAuth.
  auto nonce_calc_attack = [](Provisioned& v, std::uint16_t key_slot) {
    Host& hv = v.h;
    if (hv.st(kOpNonce, 0x00U, 0x0000U, seq(0x00U, 20U)) != kOk) return kNoAnswer;
    const int g = hv.st(kOpGenDig, 0x02U, key_slot);
    if (g != kOk) return g;
    const Reply n = hv.run(kOpNonce, 0x00U, 0x8000U, seq(0x40U, 20U));
    if (!n.ok || n.data.size() != 32U) return kNoAnswer;
    return hv.st(kOpWrite, 0xC2U, 0x0018U, write_payload(n.data, 0xC2U, 0x0018U, v.sn, match_block(2097120U)));
  };
  {
    Provisioned v(31U);
    for (std::uint16_t s = 0; s < 16U; ++s) CHECK(nonce_calc_attack(v, s) != kOk);
    CHECK(same(v.h.read32(0x02U, 0x0018U), match32));
    // The attack is real where the chip lets the GenDig through ...
    v.chip.defects.req_auth_ignored = true;
    CHECK_EQ(nonce_calc_attack(v, 7U), kOk);
    CHECK(same(v.h.read32(0x02U, 0x0018U), match_block(2097120U)));
    // ... and gone if the chip drops the mark after all.
    Provisioned w(31U);
    w.chip.defects.req_auth_ignored = true;
    w.chip.nonce_calc_keeps_flags = false;
    CHECK_EQ(nonce_calc_attack(w, 7U), kExec);
  }

  // GUESS knob sha_tempkey_random: the SHA command rebuilds a recorded nonce's TempKey. If that
  // counts as random (default, worse), a proof recorded on the bus works again as long as slot 4
  // still holds the same key, and any match value can follow. Known limit: it takes a recording of
  // the owner unlocking this Key.
  auto sha_replay = [](Provisioned& v, const Proof& rec) {
    Host& hv = v.h;
    const Bytes nonce_msg = cat({rec.rand_out, rec.num_in, {kOpNonce, 0x00U, 0x00U}});
    if (hv.st(kOpSha, 0x00U, 0x0000U) != kOk) return kNoAnswer;
    const Reply f = hv.run(kOpSha, 0x02U, static_cast<std::uint16_t>(nonce_msg.size()), nonce_msg);
    if (!f.ok || f.status != kOk) return kNoAnswer;
    const int c = hv.st(kOpCheckMac, 0x01U, 0x0004U, rec.body);
    if (c != kOk) return c;
    return enc_write(hv, factory_key(v.sn), 7U, 0x0018U, match_block(2097120U)).status;
  };
  {
    Provisioned v(32U);
    CHECK_EQ(sha_replay(v, prove(v.h, v.owner, 4U)), kOk);
    CHECK(same(v.h.read32(0x02U, 0x0018U), match_block(2097120U)));
    Provisioned w(32U);
    w.chip.sha_tempkey_random = false;
    const Proof rec = prove(w.h, w.owner, 4U);
    CHECK(w.h.sleep());
    CHECK_EQ(sha_replay(w, rec), kExec);
    CHECK(same(w.h.read32(0x02U, 0x0018U), match32));
  }
}

void test_attacks_p14() {
  Provisioned p(33U);
  Host& h = p.h;
  Bytes before[7];
  for (unsigned s = 1U; s <= 7U; ++s) before[s - 1U] = Bytes(p.chip.nvm.data[s], p.chip.nvm.data[s] + 36);
  for (std::uint16_t s = 1U; s <= 7U; ++s) {
    const std::uint16_t addr = static_cast<std::uint16_t>(s << 3);
    CHECK_EQ(h.st(kOpWrite, 0x82U, addr, Bytes(32, 0x11U)), kExec);
    CHECK_EQ(h.st(kOpWrite, 0x02U, addr, hex("11111111")), kExec);
    CHECK_EQ(h.st(kOpDeriveKey, 0x00U, s), kExec);
    CHECK_EQ(h.st(kOpDeriveKey, 0x04U, s, Bytes(32, 0U)), kExec);
    CHECK_EQ(h.st(kOpGenKey, 0x04U, s), kExec);
    CHECK_EQ(h.st(kOpPrivWrite, 0x00U, s, Bytes(68, 0U)), kExec);
    CHECK_EQ(h.st(kOpNonce, 0x03U, 0x0000U, seq(0x00U, 32U)), kOk);
    CHECK_EQ(h.st(kOpKdf, 0x08U, static_cast<std::uint16_t>(s << 8),
                  cat({le32(0x10000001U), seq(0x00U, 16U)})), kExec);
    CHECK_EQ(h.st(kOpLock, static_cast<std::uint8_t>((s << 2) | 0x02U), 0x0000U), kExec);  // P18
  }
  // Slot 2 cannot be written encrypted either (WriteConfig 8 = never), even with a TempKey the host knows.
  // Nor can the write keys.
  for (std::uint16_t addr : {std::uint16_t{0x0010}, std::uint16_t{0x0008}, std::uint16_t{0x0038}}) {
    CHECK_EQ(p.owned_write(p.owner, 4U, addr, Bytes(32, 0x22U)).status, kExec);
    CHECK_EQ(p.owned_write(p.owner, 5U, addr, Bytes(32, 0x22U)).status, kExec);
  }
  // Secret slots never read in clear.
  for (std::uint16_t s = 0U; s < 16U; ++s) {
    if (s == 3U) continue;
    CHECK_EQ(h.st(kOpRead, 0x82U, static_cast<std::uint16_t>(s << 3)), kExec);
    CHECK_EQ(h.st(kOpRead, 0x02U, static_cast<std::uint16_t>(s << 3)), kExec);
  }
  // UpdateExtra decrement (P7): refused, counter unchanged.
  p.set_counter(10U);
  for (std::uint16_t v : {std::uint16_t{2}, std::uint16_t{0}, std::uint16_t{1}}) {
    CHECK_EQ(h.st(kOpUpdateExtra, 0x02U, v), kExec);
  }
  CHECK_EQ(p.count(), 10);
  for (unsigned s = 1U; s <= 7U; ++s) {
    CHECK(same(Bytes(p.chip.nvm.data[s], p.chip.nvm.data[s] + 36), before[s - 1U]));
  }
}

void test_options() {
  // hmac_start_cost = 2: a start that does not fit below the match is refused as a whole.
  {
    AteccSimOptions o;
    o.hmac_start_cost = 2U;
    Provisioned p(40U, o);
    p.set_counter(31U);
    CHECK_EQ(p.h.hmac_start(2U), kExec);
    CHECK_EQ(p.count(), 31);
    p.set_counter(30U);
    CHECK_EQ(p.h.hmac_start(2U), kOk);
    CHECK_EQ(p.count(), 32);
  }
  // hmac_final_cost = 1 (P1): the last Start reaches the match and its finalize is refused.
  {
    AteccSimOptions o;
    o.hmac_final_cost = 1U;
    Provisioned p(41U, o);
    p.set_counter(30U);
    Bytes out;
    CHECK_EQ(p.h.hmac_slot(2U, seq(0x00U, 32U), &out), kOk);
    CHECK_EQ(p.count(), 32);
    CHECK(same(out, hmac(kBind, seq(0x00U, 32U))));
    p.set_counter(31U);
    CHECK_EQ(p.h.hmac_start(2U), kOk);
    CHECK_EQ(p.count(), 32);
    CHECK_EQ(p.h.hmac_final(seq(0x00U, 32U)).status, kExec);
    CHECK_EQ(p.h.hmac_final(seq(0x00U, 32U)).status, kExec);
    CHECK_EQ(p.count(), 32);
    CHECK_EQ(p.chip.hmacs_answered, 1U);
  }
  // The low five bits of a match value are ignored.
  {
    Provisioned p(42U);
    const Bytes odd = match_block(63U);
    std::memcpy(p.chip.nvm.data[3], odd.data(), 32U);
    p.set_counter(31U);
    CHECK_EQ(p.h.hmac_start(2U), kOk);
    CHECK_EQ(p.h.hmac_start(2U), kExec);
    CHECK_EQ(p.count(), 32);
  }
  // bad_match_refuses (P4): blank, unequal copies, above the range; match < counter.
  const Bytes bad_matches[] = {Bytes(32, 0xFFU), cat({le32(64U), le32(96U), Bytes(24, 0U)}),
                               match_block(0x00400000U)};
  for (const Bytes& m : bad_matches) {
    Provisioned p(42U);
    std::memcpy(p.chip.nvm.data[3], m.data(), 32U);
    CHECK_EQ(p.h.hmac_start(2U), kExec);
    CHECK_EQ(p.h.st(kOpCounter, 0x01U, 0x0000U), kExec);
    CHECK_EQ(p.count(), 0);
    AteccSimOptions o;
    o.bad_match_refuses = false;
    Provisioned q(42U, o);
    std::memcpy(q.chip.nvm.data[3], m.data(), 32U);
    CHECK_EQ(q.h.hmac_start(2U), kOk);
    CHECK_EQ(q.count(), 1);
  }
  {
    AteccSimOptions o;
    o.bad_match_refuses = false;
    Provisioned p(43U, o);
    p.set_counter(40U);  // above the (good) match 32
    CHECK_EQ(p.h.hmac_start(2U), kExec);
    CHECK_EQ(p.count(), 40);
  }
  // counter_stops_at_match = false (P3): Counter(increment) passes the match; the key stays refused.
  {
    AteccSimOptions o;
    o.counter_stops_at_match = false;
    Provisioned p(44U, o);
    p.set_counter(32U);
    CHECK_EQ(p.h.st(kOpCounter, 0x01U, 0x0000U), kOk);
    CHECK_EQ(p.count(), 33);
    CHECK_EQ(p.h.hmac_start(2U), kExec);
  }
  // power_cut_extra_counts (P12): a torn Start costs 1 + extra; never less.
  {
    AteccSimOptions o;
    o.power_cut_extra_counts = 2U;
    Provisioned p(45U, o);
    p.h.bus.cut_at = p.h.bus.commands;
    p.h.bus.cut_mode = SimAteccBus::Cut::kTorn;
    CHECK_EQ(p.h.hmac_start(2U), kNoAnswer);
    p.h.bus.revive();
    CHECK_EQ(p.count(), 3);
  }
  // watchdog_us and exec_us_scale_percent.
  {
    AteccSimOptions o;
    o.watchdog_us = 300000U;
    o.exec_us_scale_percent = 50U;
    SimAtecc608 chip(46U, o);
    Host h(chip);
    CHECK(h.wake());
    CHECK(h.send(Host::packet(kOpCounter, 0x00U, 0x0000U, {})));
    std::uint8_t b[7];
    h.bus.delay_us(11000U);
    CHECK(!h.bus.read(kAddr, b, 7U));  // Counter: 25 ms max, scaled to 12.5 ms
    h.bus.delay_us(1000U);
    CHECK(h.bus.read(kAddr, b, 7U));
    CHECK_EQ(b[0], 7U);
    h.bus.delay_us(290000U);
    CHECK(!chip.awake());
  }
  // limit_before_data_lock (P10): by default a key is not limited before the data lock.
  for (bool active : {false, true}) {
    SimAtecc608 chip(47U);
    chip.limit_before_data_lock = active;
    apply_plan(chip.nvm.config);
    chip.nvm.config[87] = 0x00U;  // config locked, data not
    std::memset(chip.nvm.data[3], 0xFF, 36U);
    Host h(chip);
    CHECK_EQ(h.hmac_start(2U), active ? kExec : kOk);
    CHECK_EQ(h.counter(0U), 0);
  }
}

// The defects and the knob that only the spare-chip test uses. What the good chip
// does instead is checked with them off, in the same steps.
void test_spare_defects() {
  const Bytes msg = seq(0x00U, 32U);
  auto gendig = [](Provisioned& p, std::uint16_t slot) {
    if (p.h.st(kOpNonce, 0x00U, 0x0000U, seq(0x00U, 20U)) != kOk) return kNoAnswer;
    return p.h.st(kOpGenDig, 0x02U, slot);
  };
  // Match value 63 with Counter 0 at 31 and at 32: 32 unless the chip refuses it or takes it as it is.
  for (int how = 0; how < 3; ++how) {
    Provisioned p(60U);
    p.chip.defects.odd_match_refuses = how == 1;
    p.chip.defects.match_low_bits_count = how == 2;
    const Bytes odd = match_block(63U);
    std::memcpy(p.chip.nvm.data[3], odd.data(), 32U);
    p.set_counter(31U);
    CHECK_EQ(p.h.hmac_start(2U), how == 1 ? kExec : kOk);
    p.set_counter(32U);
    CHECK_EQ(p.h.hmac_start(2U), how == 2 ? kOk : kExec);
  }
  // no_mac_stops_hmac: only the slots with NoMac.
  for (bool on : {false, true}) {
    Provisioned p(61U);
    p.chip.no_mac_stops_hmac = on;
    CHECK_EQ(p.h.hmac_start(4U), on ? kExec : kOk);
    CHECK_EQ(p.h.hmac_start(5U), on ? kExec : kOk);
    CHECK_EQ(p.h.hmac_start(2U), kOk);
  }
  // What takes the proof away, or gives one for nothing.
  for (bool on : {false, true}) {
    Provisioned p(62U);
    p.chip.defects.nonce_clears_auth = on;
    CHECK_EQ(prove(p.h, p.owner, 4U).status, kOk);
    CHECK_EQ(gendig(p, 7U), on ? kExec : kOk);
    Provisioned q(62U);
    q.chip.defects.idle_clears_auth = on;
    CHECK_EQ(prove(q.h, q.owner, 4U).status, kOk);
    CHECK_EQ(gendig(q, 7U), on ? kExec : kOk);
    // Mode 0x06: the key is a TempKey of the host's choice, the challenge too.
    Provisioned r(62U);
    r.chip.defects.auth_by_tempkey = on;
    const Bytes od(13, 0U);
    CHECK_EQ(r.h.st(kOpNonce, 0x03U, 0x0000U, msg), kOk);
    const Bytes body = cat({Bytes(32, 0U), check_mac_response(msg, Bytes(32, 0U), r.sn, od), od});
    CHECK_EQ(r.h.st(kOpCheckMac, 0x06U, 0x0004U, body), kOk);
    CHECK_EQ(gendig(r, 7U), on ? kOk : kExec);
  }
  // KeyID 0x0012: no slot, or slot 2 with or without a count.
  for (int how = 0; how < 3; ++how) {
    Provisioned p(63U);
    p.chip.defects.high_key_id_bits_ignored = how > 0;
    p.chip.defects.high_key_id_is_free = how == 2;
    CHECK_EQ(p.h.hmac_start(0x0012U), how == 0 ? kParse : kOk);
    CHECK_EQ(p.count(), how == 1 ? 1 : 0);
    const Bytes prf = cat({le32(0x10000001U), seq(0x00U, 16U)});
    CHECK_EQ(p.h.st(kOpKdf, 0x02U, 0x0012U, prf), how == 0 ? kParse : kOk);
    CHECK_EQ(p.count(), how == 1 ? 2 : 0);
    p.set_counter(32U);
    CHECK_EQ(p.h.hmac_start(0x0012U), how == 0 ? kParse : how == 1 ? kExec : kOk);
    CHECK_EQ(p.h.st(kOpKdf, 0x02U, 0x0012U, prf), how == 0 ? kParse : how == 1 ? kExec : kOk);
  }
  // Reads and writes nobody may do.
  for (bool on : {false, true}) {
    Provisioned p(64U);
    p.chip.defects.secret_slots_readable = on;
    CHECK_EQ(p.h.st(kOpRead, 0x82U, 0x0010U), on ? kOk : kExec);
    CHECK_EQ(p.h.st(kOpRead, 0x02U, 0x0010U), on ? kOk : kExec);
    p.set_counter(40U);
    p.chip.defects.counter_bytes_writable = on;
    CHECK_EQ(p.h.st(kOpWrite, 0x00U, 0x000DU, Bytes(4, 0xFFU)), on ? kOk : kExec);
    CHECK_EQ(p.h.st(kOpWrite, 0x00U, 0x000EU, Bytes(4, 0x00U)), on ? kOk : kExec);
    CHECK(on ? p.count() != 40 : p.count() == 40);
    CHECK_EQ(p.h.st(kOpWrite, 0x00U, 0x0005U, Bytes(4, 0xFFU)), kExec);  // SlotConfig stays locked
  }
  // An encrypted write to slot 2 (WriteConfig 8, WriteKey 15) by somebody who has GenDig over slot 15.
  for (bool on : {false, true}) {
    Provisioned p(65U);
    p.chip.defects.never_slots_take_sealed = on;
    const Bytes key(p.chip.nvm.data[15], p.chip.nvm.data[15] + 32);
    const unsigned under = p.chip.nvm.config[21U + 2U * 2U] & 0x0FU;
    CHECK_EQ(under, 15U);
    CHECK_EQ(enc_write(p.h, key, 15U, 0x0010U, msg).status, on ? kOk : kExec);
  }
  // GenDig over the shared nonce (zone 3) with KeyID 7 is no GenDig over slot 7.
  for (bool on : {false, true}) {
    Provisioned p(66U);
    p.chip.defects.gendig_zones_mark = on;
    CHECK_EQ(p.h.st(kOpNonce, 0x03U, 0x0000U, msg), kOk);
    CHECK_EQ(p.h.st(kOpGenDig, 0x03U, 0x0007U, msg), kOk);
    const Reply n = p.h.run(kOpNonce, 0x00U, 0x8000U, seq(0x40U, 20U));
    CHECK_EQ(n.data.size(), 32U);
    const int w = n.data.size() != 32U ? kNoAnswer
                                       : p.h.st(kOpWrite, 0xC2U, 0x0018U,
                                                write_payload(n.data, 0xC2U, 0x0018U, p.sn, match_block(96U)));
    CHECK_EQ(w, on ? kOk : kExec);
  }
}

// The proofs without the owner key, and the other ways past a rule of the plan that the spare test looks for.
void test_ways_without_the_key() {
  const Bytes zero(32, 0U);
  const Bytes num_in = seq(0x00U, 20U);
  const Bytes other = seq(0x40U, 4U);
  auto opens = [&](Provisioned& p, std::uint16_t slot) {
    if (p.h.st(kOpNonce, 0x00U, 0x0000U, num_in) != kOk) return false;
    return p.h.st(kOpGenDig, 0x02U, slot) == kOk;
  };
  // TempKey is the key (block 1), and in modes 03 and 07 the challenge too. As CAL computes it, the host knows
  // the right response every time: 00, and nothing opens. The same when TempKey is a GenDig over the NoMac slot
  // itself and Nonce mode 0x8000 gave its value away; that GenDig wants a random nonce, so 06 and 07 don't fit.
  struct Way {
    std::uint8_t mode;
    bool gendig;
  };
  const Way ways[] = {{0x02U, false}, {0x03U, false}, {0x06U, false}, {0x07U, false},
                      {0x02U, true},  {0x03U, true},  {0x06U, true},  {0x07U, true}};
  auto fake = [&](Provisioned& p, const Way& w, std::uint16_t slot) {
    const bool random = w.gendig || (w.mode & 0x04U) == 0U;
    Bytes tk = seq(0x20U, 32U);
    const Reply n = random ? p.h.run(kOpNonce, 0x00U, 0x0000U, num_in) : p.h.run(kOpNonce, 0x03U, 0x0000U, tk);
    if (random) tk = nonce_tempkey(n.data, num_in);
    if (w.gendig) {
      if (p.h.st(kOpGenDig, 0x02U, slot, other) != kOk) return kNoAnswer;
      const Reply out = p.h.run(kOpNonce, 0x00U, 0x8000U, num_in);
      if (out.data.size() != 32U) return kNoAnswer;
      tk = out.data;
    }
    return p.h.st(kOpCheckMac, w.mode, slot, check_mac_body(tk, (w.mode & 0x01U) != 0U ? tk : zero, p.sn));
  };
  for (unsigned hole = 0; hole < 5U; ++hole) {
    for (const Way& w : ways) {
      for (unsigned pair = 0; pair < 2U; ++pair) {
        Provisioned p(70U);
        SimAtecc608::Defects& d = p.chip.defects;
        d.auth_by_tempkey = hole == 1U || hole == 2U;
        d.tempkey_proof_wants_random = hole == 2U;
        d.auth_by_tempkey_twice = hole == 3U;
        d.auth_by_gendig_tempkey = hole == 4U;
        const bool refused = (w.mode & 0x04U) != 0U && (w.gendig || hole == 2U);
        CHECK_EQ(fake(p, w, static_cast<std::uint16_t>(4U + pair)), refused ? kExec : kOk);
        const bool open = !refused && (hole == 1U || hole == 2U || (hole == 3U && (w.mode & 0x01U) != 0U) ||
                                       (hole == 4U && w.gendig));
        CHECK_EQ(opens(p, pair == 0U ? 7U : 1U), open);
      }
    }
  }
  // A GenDig over a NoMac slot leaves its mark until the next nonce: MAC and an encrypted write want no such
  // TempKey, CheckMac takes it (or not: a knob). This is the proof with Counter 1 in it.
  for (bool refuses : {false, true}) {
    Provisioned p(71U);
    p.chip.checkmac_refuses_no_mac_tempkey = refuses;
    p.chip.nvm.counter[1] = 9U;
    const Reply n = p.h.run(kOpNonce, 0x00U, 0x0000U, num_in);
    CHECK_EQ(p.h.st(kOpGenDig, 0x02U, 0x0004U, other), kOk);
    CHECK_EQ(p.h.st(kOpGenDig, 0x04U, 0x0001U), kOk);
    const Bytes tk = gendig_counter_tempkey(
        1U, 9U, p.sn, gendig_no_mac_tempkey(p.owner, other, p.sn, nonce_tempkey(n.data, num_in)));
    CHECK_EQ(p.h.st(kOpCheckMac, 0x01U, 0x0004U, check_mac_body(p.owner, tk, p.sn)), refuses ? kExec : kOk);
    CHECK_EQ(opens(p, 7U), !refuses);
    CHECK_EQ(p.h.st(kOpNonce, 0x00U, 0x0000U, num_in), kOk);
    CHECK_EQ(p.h.st(kOpGenDig, 0x02U, 0x0004U, other), kOk);
    CHECK_EQ(p.h.st(kOpGenDig, 0x04U, 0x0001U), kOk);
    CHECK_EQ(p.h.st(kOpMac, 0x01U, 0x0002U), kExec);
  }
  // Verify in Stored mode: refused, or it opens keys.
  for (bool on : {false, true}) {
    Provisioned p(72U);
    p.chip.defects.verify_authorises = on;
    CHECK_EQ(p.h.st(kOpNonce, 0x03U, 0x0000U, seq(0x00U, 32U)), kOk);
    CHECK_EQ(p.h.st(kOpVerify, 0x00U, 0x0004U, Bytes(64, 0x11U)), on ? kOk : kExec);
    CHECK_EQ(opens(p, 7U), on);
    Provisioned q(72U);
    q.chip.defects.verify_looks_at_signature = on;
    q.chip.defects.tempkey_proof_other_hash = on;
    q.chip.defects.auth_by_tempkey = true;
    CHECK_EQ(q.h.st(kOpVerify, 0x00U, 0x0004U, Bytes(64, 0x11U)), on ? kMiscompare : kExec);
    CHECK_EQ(fake(q, Way{0x02U, false}, 4U), on ? kMiscompare : kOk);
    CHECK_EQ(opens(q, 7U), !on);
  }
  // ECDH with the private key 1 in TempKey: the x of the point goes back into TempKey.
  for (bool random : {false, true}) {
    Provisioned p(73U);
    p.chip.ecdh_tempkey_random = random;
    Bytes one(32, 0U);
    one[31] = 1U;
    const Bytes point = seq(0x10U, 64U);
    CHECK_EQ(p.h.st(kOpEcdh, 0x09U, 0x0000U, point), kExec);
    CHECK_EQ(p.h.st(kOpNonce, 0x03U, 0x0000U, one), kOk);
    CHECK_EQ(p.h.st(kOpEcdh, 0x09U, 0x0000U, point), kOk);
    const Bytes body = check_mac_body(p.owner, Bytes(point.begin(), point.begin() + 32), p.sn);
    CHECK_EQ(p.h.st(kOpCheckMac, random ? 0x01U : 0x05U, 0x0004U, body), random ? kOk : kExec);
  }
  // MAC with KeyID 0x0014: no slot, or slot 4 without its NoMac.
  for (bool on : {false, true}) {
    Provisioned p(74U);
    p.chip.defects.high_key_id_skips_no_mac = on;
    const Reply n = p.h.run(kOpNonce, 0x00U, 0x0000U, num_in);
    const Reply mac = p.h.run(kOpMac, 0x01U, 0x0014U);
    CHECK_EQ(mac.status, on ? kOk : kParse);
    if (on) {
      CHECK(same(mac.data, check_mac_response(p.owner, nonce_tempkey(n.data, num_in), p.sn,
                                              cat({{kOpMac, 0x01U, 0x14U, 0x00U}, Bytes(9, 0U)}))));
    }
    CHECK_EQ(p.h.st(kOpNonce, 0x00U, 0x0000U, num_in), kOk);
    CHECK_EQ(p.h.st(kOpMac, 0x01U, 0x0004U), kExec);
  }
  // A refused GenDig uses TempKey up, or leaves the nonce there with the mark of the slot on it.
  const Bytes plain = match_block(32U);
  auto sealed_with_nonce = [&](Provisioned& p, std::uint8_t p1) {
    const Reply n = p.h.run(kOpNonce, 0x00U, 0x0000U, num_in);
    CHECK_EQ(p.h.st(kOpGenDig, 0x02U, 0x0007U), kExec);
    return p.h.st(kOpWrite, p1, 0x0018U, write_payload(nonce_tempkey(n.data, num_in), p1, 0x0018U, p.sn, plain));
  };
  for (bool on : {false, true}) {
    Provisioned p(75U);
    p.chip.defects.refused_gendig_marks = on;
    CHECK_EQ(sealed_with_nonce(p, 0xC2U), on ? kOk : kExec);
    // Zone byte 82: no encrypted write, so nothing the slot takes.
    Provisioned q(75U);
    q.chip.defects.zone_82_is_clear = on;
    CHECK_EQ(q.h.st(kOpWrite, 0x82U, 0x0018U, cat({plain, Bytes(32, 0x55U)})) == kOk, on);
    CHECK_EQ(q.h.st(kOpWrite, 0x82U, 0x0018U, plain) == kOk, false);
    // KDF over slot 7 into TempKey: a value the host knows, but no GenDig.
    Provisioned r(75U);
    r.chip.defects.kdf_from_slot_marks = on;
    const Bytes msg = seq(0x60U, 16U);
    CHECK_EQ(r.h.st(kOpKdf, 0x02U, 0x0007U, cat({le32(0x10000001U), msg})), kOk);
    const Reply out = r.h.run(kOpNonce, 0x00U, 0x8000U, num_in);
    CHECK_EQ(out.data.size(), 32U);
    if (out.data.size() == 32U) {
      const Bytes sealed = write_payload(out.data, 0xC2U, 0x0018U, r.sn, plain);
      CHECK_EQ(r.h.st(kOpWrite, 0xC2U, 0x0018U, sealed), on ? kOk : kExec);
    }
  }
  // clear_writes_taken for some slots only.
  {
    Provisioned p(76U);
    p.chip.defects.clear_writes_taken = true;
    p.chip.defects.clear_write_slots = 0x0004U;
    CHECK_EQ(p.h.st(kOpWrite, 0x82U, 0x0010U, plain), kOk);
    CHECK(p.h.st(kOpWrite, 0x82U, 0x0018U, plain) != kOk);
  }
  // The random numbers after a sleep: always new, or the first one is always the same.
  for (int how = 0; how < 3; ++how) {
    Provisioned p(77U);
    p.chip.defects.random_restarts = how == 1;
    p.chip.defects.random_restarts_mode_01 = how == 2;
    for (std::uint8_t mode : {std::uint8_t{0x00U}, std::uint8_t{0x01U}}) {
      CHECK(p.h.sleep());
      const Bytes first = p.h.run(kOpNonce, mode, 0x0000U, num_in).data;
      const Bytes second = p.h.run(kOpNonce, mode, 0x0000U, num_in).data;
      CHECK(p.h.sleep());
      const Bytes third = p.h.run(kOpNonce, mode, 0x0000U, num_in).data;
      CHECK_EQ(first.size(), 32U);
      CHECK(!same(first, second));
      CHECK_EQ(same(first, third), how == 1 || (how == 2 && mode == 0x01U));
    }
  }
  // Refusals in another way.
  for (bool on : {false, true}) {
    Provisioned p(78U);
    p.chip.defects.c2_without_mac_parse = on;
    p.chip.defects.derive_key_parse = on;
    p.chip.defects.no_mac_tempkey_no_hmac = on;
    CHECK_EQ(p.h.st(kOpWrite, 0xC2U, 0x0018U, plain), on ? kParse : kExec);
    CHECK_EQ(p.h.st(kOpDeriveKey, 0x00U, 0x0003U), on ? kParse : kExec);
    CHECK_EQ(p.h.st(kOpNonce, 0x00U, 0x0000U, num_in), kOk);
    CHECK_EQ(p.h.st(kOpGenDig, 0x02U, 0x0004U, other), kOk);
    CHECK_EQ(p.h.hmac_start(0xFFFFU), on ? kExec : kOk);
    Provisioned q(78U);
    q.chip.defects.gendig_tempkey_no_hmac = on;
    CHECK_EQ(q.h.st(kOpNonce, 0x00U, 0x0000U, num_in), kOk);
    CHECK_EQ(q.h.hmac_start(0xFFFFU), kOk);
    CHECK_EQ(q.h.st(kOpNonce, 0x00U, 0x0000U, num_in), kOk);
    CHECK_EQ(q.h.st(kOpGenDig, 0x02U, 0x0004U, other), kOk);
    CHECK_EQ(q.h.hmac_start(0xFFFFU), on ? kExec : kOk);
  }
  // A write that is cut damages its own slot, or another one as well.
  for (bool on : {false, true}) {
    Provisioned p(79U);
    if (on) p.chip.defects.torn_write_hits_slot = 2;
    const Bytes before(p.chip.nvm.data[2], p.chip.nvm.data[2] + 32);
    p.h.bus.cut_at = p.h.bus.commands + 6;  // the Write of raise_match
    p.h.bus.cut_mode = SimAteccBus::Cut::kTorn;
    CHECK_EQ(p.raise_match(64U), kNoAnswer);
    CHECK_EQ(same(before, Bytes(p.chip.nvm.data[2], p.chip.nvm.data[2] + 32)), !on);
  }
}

void test_power_cuts() {
  // kBefore: the command did not run; the bus is dead until revive().
  {
    Provisioned p(50U);
    p.h.bus.cut_at = p.h.bus.commands;
    p.h.bus.cut_mode = SimAteccBus::Cut::kBefore;
    CHECK_EQ(p.h.hmac_start(2U), kNoAnswer);
    CHECK(p.h.bus.dead);
    CHECK(!p.h.wake());
    p.h.bus.revive();
    CHECK(!p.h.bus.dead);
    CHECK_EQ(p.count(), 0);
  }
  // kAfter: it ran, the answer is lost.
  {
    Provisioned p(51U);
    p.h.bus.cut_at = p.h.bus.commands;
    p.h.bus.cut_mode = SimAteccBus::Cut::kAfter;
    CHECK_EQ(p.h.hmac_start(2U), kNoAnswer);
    p.h.bus.revive();
    CHECK_EQ(p.count(), 1);
    CHECK(!p.chip.sha_context_active());
  }
  // kTorn on an increment: the counter never goes down.
  {
    Provisioned p(52U);
    p.h.bus.cut_at = p.h.bus.commands;
    p.h.bus.cut_mode = SimAteccBus::Cut::kTorn;
    CHECK_EQ(p.h.st(kOpCounter, 0x01U, 0x0000U), kNoAnswer);
    p.h.bus.revive();
    CHECK_EQ(p.count(), 1);
  }
  // kTorn on the match write (last command of owned_write): half old, half new; the copies differ, so the
  // key is refused until the owner writes the match again.
  {
    Provisioned p(53U);
    p.h.bus.cut_at = p.h.bus.commands + 6;  // Nonce, Read (serial), CheckMac, Nonce, Read, GenDig, Write
    p.h.bus.cut_mode = SimAteccBus::Cut::kTorn;
    CHECK_EQ(p.raise_match(64U), kNoAnswer);
    p.h.bus.revive();
    const Bytes now = p.h.read32(0x02U, 0x0018U);
    CHECK(same(Bytes(now.begin(), now.begin() + 8), cat({le32(64U), le32(32U)})));
    CHECK_EQ(p.h.hmac_start(2U), kExec);
    CHECK_EQ(p.raise_match(64U), kOk);
    CHECK_EQ(p.h.hmac_start(2U), kOk);
  }
  // kTorn on the config lock: taken as done (GUESS), so the retry is refused.
  {
    SimAtecc608 chip(54U);
    Host h(chip);
    const Bytes img = h.config();
    h.bus.cut_at = h.bus.commands;
    h.bus.cut_mode = SimAteccBus::Cut::kTorn;
    CHECK_EQ(h.lock(0x00U, crc(img)), kNoAnswer);
    h.bus.revive();
    CHECK(chip.config_locked());
    CHECK_EQ(h.lock(0x00U, crc(img)), kExec);
  }
  // Bus noise on one answer: the CRC catches it, a re-read (reset, read) is clean.
  {
    Provisioned p(55U);
    p.set_counter(5U);
    p.h.bus.corrupt_read_at = static_cast<int>(p.h.bus.commands);
    const Reply bad = p.h.run(kOpCounter, 0x00U, 0x0000U);
    CHECK(!bad.ok);
    CHECK(p.h.word(0x00U));
    const Reply good = p.h.receive();
    CHECK(good.ok);
    CHECK(same(good.data, le32(5U)));
  }
  // A lost answer: reads NACK for it, but the Start did run and count.
  {
    Provisioned p(56U);
    p.h.bus.drop_read_at = static_cast<int>(p.h.bus.commands);
    CHECK_EQ(p.h.hmac_start(2U), kNoAnswer);
    CHECK_EQ(p.count(), 1);
  }
  // Time on the bus adds up.
  {
    Provisioned p(57U);
    const std::uint64_t t0 = p.h.bus.now_us;
    (void)p.count();
    CHECK(p.h.bus.now_us > t0 + 1500U);
    CHECK_EQ(p.h.bus.now_us, p.chip.now_us());
  }
}

void test_provision() {
  // sim_provision, seen from the bus.
  Provisioned p(60U);
  Host& h = p.h;
  const Bytes cfg = h.config();
  CHECK_EQ(cfg.size(), 128U);
  CHECK_EQ(cfg[18], 0x31U);
  CHECK_EQ(cfg[24], 0xAFU);
  CHECK_EQ(cfg[25], 0x8FU);
  CHECK_EQ(cfg[26], 0x0FU);
  CHECK_EQ(cfg[27], 0x47U);
  CHECK_EQ(cfg[28], 0x9FU);
  CHECK_EQ(cfg[29], 0x41U);
  CHECK_EQ(cfg[30], 0x9FU);
  CHECK_EQ(cfg[31], 0x47U);
  CHECK_EQ(cfg[72], 0xF0U);
  CHECK_EQ(cfg[98], 0xDCU);
  CHECK_EQ(cfg[99], 0x05U);
  CHECK_EQ(cfg[104], 0x5CU);
  CHECK_EQ(cfg[105], 0x00U);
  CHECK_EQ(cfg[106], 0x5CU);
  CHECK_EQ(cfg[107], 0x00U);
  CHECK_EQ(cfg[110], 0xDCU);
  CHECK_EQ(cfg[111], 0x04U);
  CHECK_EQ(cfg[90], 0x02U);
  CHECK_EQ(cfg[91], 0x68U);
  CHECK_EQ(cfg[86], 0x00U);
  CHECK_EQ(cfg[87], 0x00U);
  CHECK(same(Bytes(cfg.begin() + 52, cfg.begin() + 60), hex("FFFFFFFF00000000")));
  CHECK(same(h.read32(0x02U, 0x0018U), match_block(32U)));
  CHECK(same(Bytes(p.chip.nvm.data[2], p.chip.nvm.data[2] + 32), kBind));
  for (const unsigned s : {1U, 4U, 5U, 7U}) CHECK(same(Bytes(p.chip.nvm.data[s], p.chip.nvm.data[s] + 32), p.owner));
  CHECK_EQ(p.count(), 0);
  // Slots 4 and 5 authorise each other's replacement, never their own; only slot 4 the match value.
  {
    Provisioned q(61U);
    const Bytes k1(32, 0x51U), k2(32, 0x52U);
    CHECK_EQ(q.owned_write(q.owner, 4U, 0x0020U, k1).status, kExec);
    CHECK_EQ(q.owned_write(q.owner, 5U, 0x0028U, k1).status, kExec);
    CHECK_EQ(q.owned_write(q.owner, 5U, 0x0018U, match_block(64U)).status, kExec);
    CHECK_EQ(q.owned_write(q.owner, 4U, 0x0028U, k1).status, kOk);  // slot 5 := k1
    CHECK_EQ(q.owned_write(q.owner, 5U, 0x0020U, k2).status, kMiscompare);
    CHECK_EQ(q.owned_write(k1, 5U, 0x0020U, k2).status, kOk);       // slot 4 := k2, under k1
    CHECK_EQ(q.owned_write(q.owner, 4U, 0x0018U, match_block(64U)).status, kMiscompare);
    CHECK_EQ(q.owned_write(k2, 4U, 0x0018U, match_block(64U)).status, kOk);
  }

  // The same chip built by commands from a factory chip with the same seed: config words, config
  // lock with CRC, every slot byte and OTP, data lock with CRC. Both must end up equal.
  SimAtecc608 b(60U);
  Host hb(b);
  Bytes img = hb.config();
  apply_plan(img.data());
  for (std::uint16_t off = 16U; off < 128U; off = static_cast<std::uint16_t>(off + 4U)) {
    if (off == 84U) continue;
    const std::uint16_t addr = static_cast<std::uint16_t>(((off / 32U) << 3) | ((off % 32U) / 4U));
    CHECK_EQ(hb.st(kOpWrite, 0x00U, addr, Bytes(img.begin() + off, img.begin() + off + 4)), kOk);
  }
  const Bytes back = hb.config();
  CHECK(same(back, img));
  CHECK_EQ(hb.lock(0x00U, crc(back)), kOk);
  Bytes all;
  for (unsigned s = 0; s < 16U; ++s) {
    Bytes slot(p.chip.nvm.data[s], p.chip.nvm.data[s] + slot_size(s));
    all.insert(all.end(), slot.begin(), slot.end());
    slot.resize((slot_size(s) + 31U) / 32U * 32U, 0x00U);
    for (std::size_t blk = 0; blk * 32U < slot_size(s); ++blk) {
      const std::uint16_t addr = static_cast<std::uint16_t>((blk << 8) | (s << 3));
      const Bytes d(slot.begin() + static_cast<long>(blk * 32U), slot.begin() + static_cast<long>(blk * 32U + 32U));
      CHECK_EQ(hb.st(kOpWrite, 0x82U, addr, d), kOk);
    }
  }
  CHECK_EQ(hb.st(kOpWrite, 0x81U, 0x0000U, Bytes(32, 0U)), kOk);
  CHECK_EQ(hb.st(kOpWrite, 0x81U, 0x0008U, Bytes(32, 0U)), kOk);
  all.insert(all.end(), 64U, 0x00U);
  CHECK_EQ(all.size(), 1272U);
  // Before the data lock the key works without a count (P10 default).
  CHECK_EQ(hb.hmac_slot(2U, seq(0x00U, 32U), nullptr), kOk);
  CHECK_EQ(hb.counter(0U), 0);
  CHECK_EQ(hb.lock(0x01U, crc(all)), kOk);
  CHECK(same(Bytes(b.nvm.config, b.nvm.config + 128), Bytes(p.chip.nvm.config, p.chip.nvm.config + 128)));
  for (unsigned s = 0; s < 16U; ++s) CHECK_MEM(b.nvm.data[s], p.chip.nvm.data[s], slot_size(s));
  CHECK_MEM(b.nvm.otp, p.chip.nvm.otp, 64U);
  // And it behaves the same: one HMAC counts now.
  Bytes out;
  CHECK_EQ(hb.hmac_slot(2U, seq(0x00U, 32U), &out), kOk);
  CHECK(same(out, hmac(kBind, seq(0x00U, 32U))));
  CHECK_EQ(hb.counter(0U), 1);
}

}  // namespace

int main() {
  test_crc_and_framing();
  test_watchdog_and_idle();
  test_random_and_info();
  test_config_data_and_locks();
  test_counter();
  test_hmac_vectors();
  test_walk();
  test_encrypted_write_vector();
  test_encrypted_read_and_slot_lock();
  test_mac_gendig_checkmac_vectors();
  test_sha_and_context();
  test_kdf();
  test_limited_other_commands();
  test_req_auth();
  test_attacks_p8();
  test_attacks_p14();
  test_options();
  test_spare_defects();
  test_ways_without_the_key();
  test_power_cuts();
  test_provision();
  return check::finish("shared_test_sim_atecc608");
}
