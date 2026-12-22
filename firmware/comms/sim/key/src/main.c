/* The simulated Key: the real ble_hid.c, ble_policy.c and comms_core.c. This
 * file is only what is around them: it plays the Vault (whole UART frames into
 * the ring), runs the same loop as ../../zephyr/src/main.c and checks what came
 * out. Each test is one power-up; its partner tests are in ../phone and
 * ../stranger, and ../run_all.sh puts them together. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/settings/settings.h>

#include "glue.h"
#include "nsi_main.h"
#include "sim.h"

static knd_comms core;
static knd_led_t led = KND_LED_OFF;

/* ---- what main.c gives the core ---- */

static bool op_usb_ready(void* ctx) { ARG_UNUSED(ctx); return false; }
static bool op_ble_secure(void* ctx) { ARG_UNUSED(ctx); return knd_ble_secure(); }
static int op_ble_start(void* ctx, uint8_t slot) {
  ARG_UNUSED(ctx);
  const int e = knd_ble_start(slot);
  if (e != 0) SAY("slot %u can't start: %d", slot, e);
  return e == 0 ? KND_OK : KND_ERR;
}
static int op_ble_pair(void* ctx, uint8_t slot, const char pk[6]) {
  ARG_UNUSED(ctx);
  const int e = knd_ble_pair(slot, pk);
  if (e != 0) SAY("PAIR %u failed: %d", slot, e);
  return e == 0 ? KND_OK : KND_ERR;
}
static int op_usb_start(void* ctx) { ARG_UNUSED(ctx); return KND_ERR; }
static int op_hid_key(void* ctx, bool usb, uint8_t mod, uint8_t key) {
  ARG_UNUSED(ctx); ARG_UNUSED(usb);
  uint8_t r[KND_HID_REPORT_BYTES] = {mod, 0, key};
  int e = knd_ble_send(r);
  if (e == -EAGAIN) return KND_BUSY;
  if (e != 0) return KND_ERR;
  memset(r, 0, sizeof(r));
  for (int tries = 0; tries < 200; ++tries) {
    e = knd_ble_send(r);
    if (e != -EAGAIN) break;
    k_msleep(1);
  }
  return e == 0 ? KND_OK : KND_ERR;
}
static int op_wipe(void* ctx) {
  ARG_UNUSED(ctx);
  const int e = knd_ble_wipe_bonds();
  if (e != 0) SAY("wipe failed: %d", e);
  return e == 0 ? KND_OK : KND_ERR;
}
static void op_led(void* ctx, knd_led_t s) {
  ARG_UNUSED(ctx);
  static const char* const name[] = {"off", "advertising", "pairing", "connected", "typing", "ERROR"};
  if (s != led) SAY("LED %s", name[s]);
  led = s;
}

static void power_up(void) {
  sim_who = "KEY";
  const knd_comms_ops ops = {
      .usb_ready = op_usb_ready,
      .ble_secure = op_ble_secure,
      .ble_start = op_ble_start,
      .ble_pair = op_ble_pair,
      .usb_start = op_usb_start,
      .hid_key = op_hid_key,
      .wipe_bonds = op_wipe,
      .led = op_led,
  };
  knd_comms_init(&core, &ops);
  const int e = knd_ble_init();
  if (e != 0) SAY("init failed: %d", e);
}

static void loop_once(void) {
  knd_comms_poll(&core, k_uptime_get_32());
  switch (knd_ble_poll()) {
    case KND_BLE_EV_PAIRED: op_led(NULL, KND_LED_CONNECTED); break;
    case KND_BLE_EV_CLOSED: knd_comms_ble_closed(&core); break;
    default: break;
  }
  k_msleep(1);
}
static void until(uint32_t t) {
  while ((int32_t)(k_uptime_get_32() - t) < 0) loop_once();
}
static void run(uint32_t ms) { until(k_uptime_get_32() + ms); }

/* ---- the Vault ---- */

static void frame(uint8_t cmd, const void* payload, uint8_t len) {
  uint8_t f[4 + 240 + 2] = {0xA5, 0x5A, cmd, len};
  memcpy(f + 4, payload, len);
  const uint16_t crc = knd_crc16_ccitt(f + 2, len + 2U);
  f[4 + len] = (uint8_t)crc;
  f[5 + len] = (uint8_t)(crc >> 8);
  for (int i = 0; i < len + 6; ++i) knd_comms_rx_isr(&core, f[i]);
}
static void vault_mode(uint8_t slot) {
  SAY("<- MODE_BLE %u", slot);
  frame(KND_CMD_MODE_BLE, &slot, 1);
}
static void vault_pair(uint8_t slot, const char* code) {
  uint8_t p[7] = {slot};
  memcpy(p + 1, code, 6);
  SAY("<- PAIR %u %s", slot, code);
  frame(KND_CMD_PAIR, p, sizeof(p));
}
/* Three keys, all with the code 0x10 + slot, so a phone can tell whether they
 * were meant for it. */
static void vault_type(uint8_t slot) {
  const uint8_t k = 0x10 + slot;
  const uint8_t p[] = {3, 0, k, 0, k, 0, k};
  SAY("<- TYPE_HID x3 for slot %u", slot);
  frame(KND_CMD_TYPE_HID, p, sizeof(p));
}
static void vault_wipe(void) {
  static const uint8_t magic[] = {0xEF, 0xBE, 0xAD, 0xDE};
  SAY("<- WIPE_BONDS");
  frame(KND_CMD_WIPE_BONDS, magic, sizeof(magic));
}
static uint32_t typed(void) { return core.stats.keys_typed; }

static uint32_t seed = 1;
static uint32_t rnd(uint32_t below) {
  seed = seed * 1103515245U + 12345U;
  return (seed >> 8) % below;
}

/* ---- tests ---- */

/* Pair, type, lose the host, type again: keys wait for the reconnect. */
static void k_main(void) {
  power_up();
  until(1000); vault_pair(1, "123456");
  until(12000); vault_type(1);
  until(20000); CHECK(typed() == 3); /* the phone hangs up at 15 s and is back at 40 s */
  until(39000); vault_type(1);
  until(55000); CHECK(typed() == 6);
  CHECK(core.stats.keys_wiped == 0);
  sim_done();
}

/* Next power-up on the same flash: MODE_BLE and keys at once, like the Vault. */
static void k_again(void) {
  power_up();
  until(250); vault_mode(1); vault_type(1);
  until(20000); CHECK(typed() == 3);
  vault_mode(2);
  run(1000); CHECK(led == KND_LED_ERROR); /* a slot with no host */
  CHECK(!knd_ble_secure());
  until(25000); sim_done();
}

static void k_wrong(void) {
  power_up();
  until(1000); vault_pair(0, "123456");
  until(60000); CHECK(led == KND_LED_ERROR); CHECK(core.mode == KND_MODE_NONE);
  vault_pair(0, "654321");
  until(88000); CHECK(led == KND_LED_CONNECTED);
  sim_done();
}

/* The host never types the code. */
static void k_silent(void) {
  power_up();
  until(1000); vault_pair(0, "123456");
  until(60000); CHECK(led == KND_LED_ERROR);
  until(80000); sim_done();
}

/* Nobody pairs: the window closes by itself after 180 s. */
static void k_idle(void) {
  power_up();
  until(1000); vault_pair(0, "123456");
  until(180900); CHECK(led == KND_LED_BLE_PAIRING);
  until(181100); CHECK(led == KND_LED_ERROR);
  until(195000); sim_done();
}

/* The host deletes its key and wants to pair again in normal mode. */
static void k_forgot(void) {
  power_up();
  until(1000); vault_pair(0, "123456");
  until(15000); CHECK(led == KND_LED_CONNECTED);
  vault_mode(0);
  until(55000); CHECK(!knd_ble_secure()); CHECK(typed() == 0);
  sim_done();
}

/* Two phones, two slots: switching cuts one and lets the other in. */
static void k_slots(void) {
  power_up();
  until(1000); vault_pair(0, "111111");
  until(20000); CHECK(led == KND_LED_CONNECTED);
  vault_pair(1, "222222");
  until(40000); CHECK(led == KND_LED_CONNECTED); CHECK(knd_ble_secure());
  vault_mode(0); run(5); CHECK(!knd_ble_secure());
  vault_type(0);
  until(60000); CHECK(typed() == 3); CHECK(knd_ble_secure());
  vault_mode(1); vault_type(1);
  until(80000); CHECK(typed() == 6);
  vault_wipe();
  until(81000); CHECK(!knd_ble_secure()); CHECK(led == KND_LED_OFF);
  vault_mode(0); vault_type(0);
  until(95000); CHECK(led == KND_LED_ERROR); CHECK(typed() == 6);
  sim_done();
}

/* One phone pairs to slot 0, then to slot 1: slot 0 must be empty after. */
static void k_move(void) {
  power_up();
  until(1000); vault_pair(0, "111111");
  until(20000); CHECK(led == KND_LED_CONNECTED);
  vault_pair(1, "222222");
  until(45000); CHECK(led == KND_LED_CONNECTED);
  vault_mode(0);
  until(46000); CHECK(led == KND_LED_ERROR);
  vault_mode(1); vault_type(1);
  until(65000); CHECK(typed() == 3);
  sim_done();
}

/* A new host for a slot, while its old host keeps coming back. */
static void k_reslot(void) {
  power_up();
  until(1000); vault_pair(0, "111111");
  until(20000); CHECK(led == KND_LED_CONNECTED);
  vault_pair(0, "222222");
  until(60000); CHECK(led == KND_LED_CONNECTED); CHECK(core.mode == KND_MODE_BLE);
  vault_type(0);
  until(65000); CHECK(typed() == 3);
  sim_done();
}

/* Reconnects by a host that scans slowly, over and over, each time with keys
 * waiting. How many make it inside the 8 s the keys wait? */
static void k_slow(void) {
  power_up();
  until(1000); vault_pair(0, "111111");
  until(20000); CHECK(led == KND_LED_CONNECTED);
  static uint16_t ms[400];
  int ok = 0, n = 0;
  while (k_uptime_get_32() < 580000) {
    vault_mode(2);        /* an empty slot: cuts the link */
    run(3000 + rnd(1300)); /* more than a scan interval, so the phase is random */
    const uint32_t t0 = k_uptime_get_32(), before = typed();
    vault_mode(0); vault_type(0);
    while (k_uptime_get_32() - t0 < 30000 && !knd_ble_secure()) run(5);
    const uint32_t took = k_uptime_get_32() - t0;
    run(50);
    const bool in_time = typed() == before + 3;
    if (in_time) ++ok;
    ms[n++] = (uint16_t)took;
    SAY("try %d: encrypted after %u ms, keys %s", n, took, in_time ? "typed" : "LOST");
  }
  for (int i = 1; i < n; ++i) {
    for (int j = i; j > 0 && ms[j] < ms[j - 1]; --j) {
      const uint16_t t = ms[j]; ms[j] = ms[j - 1]; ms[j - 1] = t;
    }
  }
  SAY("RESULT %d of %d in time, median %u ms, worst %u ms", ok, n, ms[n / 2], ms[n - 1]);
  CHECK(ok * 100 >= n * 90);
  sim_done();
}

/* A stranger uses a phone's old address from 21 s to 60 s, in normal mode. */
static void k_replay(void) {
  power_up();
  until(1000); vault_pair(1, "123456");
  until(20000); CHECK(led == KND_LED_CONNECTED);
  vault_mode(1); vault_type(1);
  until(61000); CHECK(typed() == 0); CHECK(!knd_ble_secure());
  vault_type(1); /* he is gone, the phone comes back */
  until(75000); CHECK(typed() == 3);
  sim_done();
}

/* The power goes `cut=<ms>` after the host asked for the keys (its last step
 * after pairing). The next power-up, k_after, must still type. */
static uint32_t cut_ms = 700;
static void cut_args(int argc, char* argv[]) {
  for (int i = 0; i < argc; ++i) {
    if (strncmp(argv[i], "cut=", 4) == 0) cut_ms = (uint32_t)atoi(argv[i] + 4);
  }
}
static uint32_t subscribed_ms;
static void k_cut(void) {
  power_up();
  until(1000); vault_pair(1, "123456");
  while (!knd_ble_secure()) loop_once(); /* true from the moment the host subscribed */
  subscribed_ms = k_uptime_get_32();
  run(cut_ms);
  SAY("power cut %u ms after the host subscribed", k_uptime_get_32() - subscribed_ms);
  sim_done();
  nsi_exit(0);
}
static void k_after(void) {
  power_up();
  until(250); vault_mode(1); vault_type(1);
  until(10000); CHECK(typed() == 3); CHECK(core.stats.keys_wiped == 0);
  sim_done();
}

/* Four bonds, then the full wipe as the Vault does it: power up, 250 ms,
 * WIPE_BONDS, 1000 ms (hw::kCommsWipeBondsMs), power off. The bonds are made by
 * four phones in k_bonds, one after the other. */
#define VAULT_WIPE_MS 1000U
static void k_bonds(void) {
  static const char* const code[] = {"111111", "222222", "333333", "444444"};
  power_up();
  for (uint8_t s = 0; s < 4; ++s) {
    until(1000 + 15000U * s); vault_pair(s, code[s]);
    until(15000 + 15000U * s); CHECK(led == KND_LED_CONNECTED);
  }
  sim_done();
}
static uint32_t wipe_us(void) {
  vault_wipe();
  const uint32_t t0 = k_cycle_get_32();
  knd_comms_poll(&core, k_uptime_get_32());
  /* The new identities are saved by the system work queue. */
  (void)k_work_queue_drain(&k_sys_work_q, false);
  return k_cyc_to_us_ceil32(k_cycle_get_32() - t0);
}
static void k_wipe(void) {
  power_up();
  until(250);
  const uint32_t four = wipe_us();
  SAY("RESULT wipe with four bonds took %u us of flash time", four);
  CHECK(led == KND_LED_OFF);
  CHECK(four < VAULT_WIPE_MS * 1000U / 2U);
  run(100);
  /* The flash driver now and then has to clean a page first, which takes far
   * longer. Fill it up in small steps to meet that case during a wipe. */
  uint32_t worst = 0;
  for (int i = 0; i < 200; ++i) {
    static uint8_t junk[64];
    for (int k = i % 7; k >= 0; --k) {
      junk[0] = (uint8_t)(i + k * 31);
      junk[1] = (uint8_t)k;
      (void)settings_save_one("sim/junk", junk, sizeof(junk));
    }
    worst = MAX(worst, wipe_us());
  }
  SAY("RESULT slowest of 200 more wipes %u us", worst);
  CHECK(worst < VAULT_WIPE_MS * 1000U / 2U);
  sim_done();
}
/* Next power-up: every slot is empty and nothing is on the air. Then slot 0 gets
 * a new host; its old one listens and must not recognise the Key. */
static void k_wiped(void) {
  power_up();
  until(250);
  for (uint8_t s = 0; s < 4; ++s) {
    vault_mode(s); vault_type(s);
    run(1000); CHECK(led == KND_LED_ERROR); CHECK(typed() == 0);
  }
  until(5000); vault_pair(0, "555555");
  until(20000); CHECK(led == KND_LED_CONNECTED);
  vault_mode(0);
  until(30000); sim_done();
}

/* Two phones that come back whenever they can, and a user who switches all the
 * time. Each phone checks that it only ever gets its own keys (0x10 + slot). */
static void k_storm(void) {
  power_up();
  until(1000); vault_pair(0, "111111");
  until(20000); CHECK(led == KND_LED_CONNECTED);
  vault_pair(1, "222222");
  until(40000); CHECK(led == KND_LED_CONNECTED);
  while (k_uptime_get_32() < 160000) {
    const uint32_t what = rnd(10);
    if (what < 8) {
      const uint8_t slot = what < 4 ? 0 : 1;
      vault_mode(slot); vault_type(slot);
    } else if (what == 8) {
      vault_mode(2);
    } else {
      vault_pair(3, "999999");
    }
    static const uint16_t wait[] = {20, 200, 1500, 4000};
    run(rnd(wait[rnd(ARRAY_SIZE(wait))]));
  }
  /* And after all that both still work. */
  for (uint8_t s = 0; s < 2; ++s) {
    const uint32_t before = typed();
    vault_mode(s); vault_type(s);
    run(9000); CHECK(typed() == before + 3);
  }
  sim_done();
}

static const struct bst_test_instance tests[] = {
    SIM_TEST(k_main, NULL),   SIM_TEST(k_again, NULL),  SIM_TEST(k_wrong, NULL), SIM_TEST(k_silent, NULL),
    SIM_TEST(k_idle, NULL),   SIM_TEST(k_forgot, NULL), SIM_TEST(k_slots, NULL), SIM_TEST(k_move, NULL),
    SIM_TEST(k_reslot, NULL), SIM_TEST(k_slow, NULL),   SIM_TEST(k_replay, NULL), SIM_TEST(k_cut, cut_args),
    SIM_TEST(k_after, NULL),  SIM_TEST(k_bonds, NULL),  SIM_TEST(k_wipe, NULL),  SIM_TEST(k_wiped, NULL),
    SIM_TEST(k_storm, NULL),  BSTEST_END_MARKER,
};
SIM_MAIN(tests)
