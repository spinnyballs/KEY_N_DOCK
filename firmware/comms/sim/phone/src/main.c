/* A simulated phone or PC. It pairs by typing the code it is given, asks for
 * the keys and counts them. Tests that belong to one scenario have the same
 * name after the first letter as the Key's (../../key/src/main.c). */
#include <stdlib.h>
#include <string.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/settings/settings.h>

#include "host.h"

#define NO_CODE UINT32_MAX /* the user types nothing */
static uint32_t code = NO_CODE;
static volatile int level; /* security level of the link, 0 = no link */
static volatile int paired, pair_failed, subscribed;
static volatile int keys;     /* all keys received */
static volatile int keys_for[4]; /* by the slot they were meant for (0x10 + slot) */

/* ---- pairing and security ---- */

static void passkey_entry(struct bt_conn* c) {
  if (code == NO_CODE) {
    SAY("asked for the code, types nothing");
    return;
  }
  SAY("types the code %06u", code);
  (void)bt_conn_auth_passkey_entry(c, code);
}
static void auth_cancel(struct bt_conn* c) { ARG_UNUSED(c); }
static const struct bt_conn_auth_cb auth_cb = {.passkey_entry = passkey_entry, .cancel = auth_cancel};

static void pairing_complete(struct bt_conn* c, bool bonded) {
  ARG_UNUSED(c);
  ++paired;
  SAY("PAIRED, key %s", bonded ? "stored" : "NOT stored");
}
static void pairing_failed(struct bt_conn* c, enum bt_security_err reason) {
  ARG_UNUSED(c);
  ++pair_failed;
  SAY("pairing failed: %d", reason);
}
static struct bt_conn_auth_info_cb auth_info_cb = {.pairing_complete = pairing_complete,
                                                   .pairing_failed = pairing_failed};

static uint32_t linked_ms;
static void on_connected(struct bt_conn* c, uint8_t err) {
  ARG_UNUSED(c);
  if (err == 0U) {
    level = 1;
    linked_ms = k_uptime_get_32();
  }
}
static void on_disconnected(struct bt_conn* c, uint8_t reason) {
  ARG_UNUSED(c); ARG_UNUSED(reason);
  level = 0;
}
static void on_security(struct bt_conn* c, bt_security_t l, enum bt_security_err err) {
  ARG_UNUSED(c);
  if (err == BT_SECURITY_ERR_SUCCESS) level = (int)l;
  SAY("security level %d, error %d, %u ms after connecting", (int)l, err, k_uptime_get_32() - linked_ms);
}
BT_CONN_CB_DEFINE(phone_conn_cbs) = {
    .connected = on_connected, .disconnected = on_disconnected, .security_changed = on_security};

/* ---- the keyboard ---- */

static uint8_t on_report(struct bt_conn* c, struct bt_gatt_subscribe_params* p, const void* data, uint16_t len) {
  ARG_UNUSED(c); ARG_UNUSED(p);
  if (data == NULL) return BT_GATT_ITER_STOP;
  const uint8_t key = len == 8U ? ((const uint8_t*)data)[2] : 0U;
  if (key == 0U) return BT_GATT_ITER_CONTINUE; /* the release */
  SAY("receives key %02x", key);
  ++keys;
  if (key >= 0x10 && key < 0x14) ++keys_for[key - 0x10];
  return BT_GATT_ITER_CONTINUE;
}
static void on_subscribed(struct bt_conn* c, uint8_t err, struct bt_gatt_subscribe_params* p) {
  ARG_UNUSED(c); ARG_UNUSED(p);
  SAY("asks for the keys: error %u", err);
  if (err == 0U) ++subscribed;
}
static struct bt_gatt_subscribe_params sub;
static uint8_t on_characteristic(struct bt_conn* c, const struct bt_gatt_attr* a, struct bt_gatt_discover_params* p) {
  ARG_UNUSED(p);
  static struct bt_gatt_discover_params ccc;
  if (a == NULL) {
    SAY("no HID report found");
    return BT_GATT_ITER_STOP;
  }
  sub = (struct bt_gatt_subscribe_params){
      .notify = on_report,
      .subscribe = on_subscribed,
      .value_handle = bt_gatt_attr_value_handle(a),
      .ccc_handle = BT_GATT_AUTO_DISCOVER_CCC_HANDLE,
      .end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE,
      .disc_params = &ccc,
      .value = BT_GATT_CCC_NOTIFY,
      .min_security = BT_SECURITY_L4,
  };
  const int e = bt_gatt_subscribe(c, &sub);
  if (e != 0) SAY("subscribe failed: %d", e);
  return BT_GATT_ITER_STOP;
}
/* Find the HID report and ask for its notifications. A host does this once,
 * after pairing; the Key has to remember it. */
static void ask_for_keys(void) {
  static const struct bt_uuid_16 report = BT_UUID_INIT_16(BT_UUID_HIDS_REPORT_VAL);
  static struct bt_gatt_discover_params p;
  p = (struct bt_gatt_discover_params){
      .uuid = &report.uuid,
      .func = on_characteristic,
      .start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE,
      .end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE,
      .type = BT_GATT_DISCOVER_CHARACTERISTIC,
  };
  const int e = host_conn != NULL ? bt_gatt_discover(host_conn, &p) : -1;
  if (e != 0) SAY("discover failed: %d", e);
}

/* ---- steps ---- */

static void start(const char* name) {
  host_init(name);
  (void)settings_load();
  (void)bt_conn_auth_cb_register(&auth_cb);
  (void)bt_conn_auth_info_cb_register(&auth_info_cb);
  host_scan(true);
}
/* The user opens the Bluetooth menu, picks the Key and types `c`. */
static bool pair_with(uint32_t c, uint32_t until_ms) {
  const int before = paired;
  code = c;
  pair_failed = 0;
  host_keep(WANT_OPEN);
  while (paired == before && pair_failed == 0 && k_uptime_get_32() < until_ms) k_msleep(1);
  host_try(WANT_NONE);
  return paired > before;
}
static bool pair_and_subscribe(uint32_t c, uint32_t until_ms) {
  if (!pair_with(c, until_ms)) return false;
  k_msleep(200);
  ask_for_keys();
  return wait_for(&subscribed, 1, k_uptime_get_32() + 3000);
}

/* interval=<n>: connection interval in 1.25 ms steps. latency=<n> */
static void link_args(int argc, char* argv[]) {
  for (int i = 0; i < argc; ++i) {
    if (strncmp(argv[i], "interval=", 9) == 0) {
      host_params.interval_min = host_params.interval_max = (uint16_t)atoi(argv[i] + 9);
    }
  }
}

/* ---- tests ---- */

static void p_main(void) {
  start("PHONE");
  CHECK(pair_and_subscribe(123456, 11000));
  CHECK(wait_for(&keys, 3, 14000));
  until(15000); host_hang_up();
  k_msleep(500); host_scan(false);
  until(40000); host_scan(true);
  const uint32_t t0 = k_uptime_get_32();
  host_try(WANT_KNOWN);
  CHECK(wait_for(&level, 4, 50000));
  SAY("back after %u ms", k_uptime_get_32() - t0);
  CHECK(wait_for(&keys, 6, 50000));
  CHECK(paired == 1);
  until(57000); sim_done();
}

/* The phone was restarted too. It only reconnects and does not ask for the
 * keys again: that the Key still sends them is seen on the Key's side. */
static void p_again(void) {
  start("PHONE");
  host_try(WANT_KNOWN);
  CHECK(wait_for(&level, 4, 8000));
  until(24000); CHECK(paired == 0); CHECK(level == 0); /* cut by the switch to an empty slot */
  sim_done();
}

static void p_wrong(void) {
  start("PHONE");
  CHECK(!pair_with(999999, 20000)); CHECK(pair_failed == 1);
  k_msleep(1000); CHECK(level == 0);
  host.adverts = 0;
  until(59000); CHECK(host.adverts == 0); /* the window is shut until the next PAIR */
  until(60500); CHECK(pair_with(654321, 80000));
  until(88000); sim_done();
}

static void p_silent(void) {
  start("PHONE");
  CHECK(!pair_with(NO_CODE, 60000)); CHECK(pair_failed == 1);
  k_msleep(1000); host.adverts = 0;
  until(80000); CHECK(host.adverts == 0); CHECK(level == 0);
  sim_done();
}

static void p_forgot(void) {
  start("PHONE");
  CHECK(pair_with(123456, 14000));
  until(16000); host_hang_up(); k_msleep(500);
  (void)bt_unpair(BT_ID_DEFAULT, NULL);
  SAY("deleted the Key from its list");
  const int links = host.links;
  for (int i = 0; i < 4; ++i) {
    host_try(WANT_HIDDEN); k_msleep(500);
    if (host_conn != NULL) (void)bt_conn_set_security(host_conn, BT_SECURITY_L4);
    k_msleep(7000);
  }
  SAY("got a link %d times", host.links - links);
  CHECK(paired == 1); CHECK(level < 2);
  until(55000); sim_done();
}

static void p_slot0(void) {
  start("PHONE0");
  CHECK(pair_and_subscribe(111111, 19000));
  until(20100); CHECK(level == 0); /* cut by PAIR for the other slot */
  host_keep(WANT_HIDDEN);
  until(60000); CHECK(keys_for[0] == 3); CHECK(keys == 3);
  host_try(WANT_NONE);
  until(60200); CHECK(level == 0);
  until(95000); CHECK(keys == 3); CHECK(paired == 1);
  sim_done();
}
static void p_slot1(void) {
  start("PHONE1");
  until(20500); CHECK(pair_and_subscribe(222222, 39000));
  until(40200); CHECK(level == 0);
  const int links = host.links;
  host_keep(WANT_HIDDEN);
  until(59900); CHECK(host.links == links); /* slot 0 is on: not our turn */
  until(80000); CHECK(keys_for[1] == 3); CHECK(keys == 3);
  host_try(WANT_NONE);
  until(80500); CHECK(level == 0); /* wiped */
  until(95000); CHECK(keys == 3);
  sim_done();
}

static void p_move(void) {
  start("PHONE");
  CHECK(pair_with(111111, 19000));
  until(20500); CHECK(pair_and_subscribe(222222, 44000));
  until(47000); host_keep(WANT_KNOWN);
  until(65000); CHECK(keys_for[1] == 3); CHECK(keys == 3);
  sim_done();
}

/* Keeps coming back on its own, like a phone that was not told. */
static void p_reslot_old(void) {
  start("OLD");
  CHECK(pair_with(111111, 19000));
  until(20100); code = NO_CODE;
  const int links = host.links;
  host.known = 0;
  host_keep(WANT_HIDDEN);
  until(65000);
  SAY("RESULT the old phone recognised %d adverts and got %d links", host.known, host.links - links);
  CHECK(host.known == 0); CHECK(host.links == links);
  CHECK(keys == 0); CHECK(paired == 1);
  sim_done();
}
static void p_reslot_new(void) {
  start("NEW");
  until(20500); CHECK(pair_and_subscribe(222222, 55000));
  until(65000); CHECK(level == 4); CHECK(keys == 3);
  sim_done();
}

static void p_slow(void) {
  start("SLOWPC");
  CHECK(pair_and_subscribe(111111, 16000));
  until(19000); host_scan_slowly();
  host_keep(WANT_KNOWN);
  until(595000); CHECK(paired == 1);
  sim_done();
}

/* Paired, then used at 15 s to 20 s: that is where the stranger gets one of its
 * addresses. It is out of reach while he uses it. */
static void p_replay(void) {
  start("PHONE");
  CHECK(pair_and_subscribe(123456, 14000));
  until(15000); host_hang_up();
  until(20500); host_scan(false);
  until(62000); host_scan(true); host_keep(WANT_KNOWN);
  CHECK(wait_for(&keys, 3, 75000)); CHECK(paired == 1);
  sim_done();
}

static void p_cut(void) {
  start("PHONE");
  CHECK(pair_and_subscribe(123456, 14000));
  sim_done(); /* the Key loses power now */
}
static void p_after(void) {
  start("PHONE");
  host_try(WANT_KNOWN);
  CHECK(wait_for(&level, 4, 8000));
  until(10000); CHECK(paired == 0);
  sim_done();
}

static void bond_in_slot(const char* name, uint32_t slot, uint32_t c) {
  start(name);
  until(1500 + 15000U * slot);
  CHECK(pair_and_subscribe(c, 14500 + 15000U * slot));
  sim_done();
}
static void p_bond0(void) { bond_in_slot("PHONE0", 0, 111111); }
static void p_bond1(void) { bond_in_slot("PHONE1", 1, 222222); }
static void p_bond2(void) { bond_in_slot("PHONE2", 2, 333333); }
static void p_bond3(void) { bond_in_slot("PHONE3", 3, 444444); }

/* After the wipe: the phone that had slot 0, and the one that gets it now. */
static void p_wiped_old(void) {
  start("OLD");
  host_keep(WANT_KNOWN);
  until(30000);
  SAY("RESULT saw %d adverts after the wipe, recognised %d", host.adverts, host.known);
  CHECK(host.adverts > 0); CHECK(host.known == 0); CHECK(host.links == 0);
  sim_done();
}
static void p_wiped_new(void) {
  start("NEW");
  CHECK(pair_and_subscribe(555555, 18000));
  /* Goes away, so the Key advertises for it and the old phone can listen. */
  until(21000); host_scan(false); host_hang_up();
  until(30000); sim_done();
}

static void storm(const char* name, int slot, uint32_t c) {
  start(name);
  until(slot == 0 ? 500 : 20500); CHECK(pair_and_subscribe(c, slot == 0 ? 19000 : 39000));
  code = NO_CODE;
  if (slot == 0) {
    host_scan(false); /* let the other one pair */
    until(41000); host_scan(true);
  }
  host_keep(WANT_ANY);
  until(180000);
  SAY("RESULT %d keys for this phone, %d for the other", keys_for[slot], keys_for[1 - slot]);
  CHECK(keys_for[slot] > 0); CHECK(keys_for[1 - slot] == 0);
  sim_done();
}
static void p_storm0(void) { storm("PHONE0", 0, 111111); }
static void p_storm1(void) { storm("PHONE1", 1, 222222); }

static const struct bst_test_instance tests[] = {
    SIM_TEST(p_main, NULL),       SIM_TEST(p_again, link_args), SIM_TEST(p_wrong, NULL),
    SIM_TEST(p_silent, NULL),     SIM_TEST(p_forgot, NULL),     SIM_TEST(p_slot0, NULL),
    SIM_TEST(p_slot1, NULL),      SIM_TEST(p_move, NULL),       SIM_TEST(p_reslot_old, NULL),
    SIM_TEST(p_reslot_new, NULL), SIM_TEST(p_slow, link_args),  SIM_TEST(p_replay, NULL),
    SIM_TEST(p_cut, NULL),        SIM_TEST(p_after, NULL),      SIM_TEST(p_bond0, NULL),
    SIM_TEST(p_bond1, NULL),      SIM_TEST(p_bond2, NULL),      SIM_TEST(p_bond3, NULL),
    SIM_TEST(p_wiped_old, NULL),  SIM_TEST(p_wiped_new, NULL),  SIM_TEST(p_storm0, NULL),
    SIM_TEST(p_storm1, NULL),     BSTEST_END_MARKER,
};
SIM_MAIN(tests)
