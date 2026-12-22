/* The simulated stranger. He never pairs. He can listen, connect, send from an
 * address he recorded earlier, and he ignores "please encrypt" instead of
 * refusing it, which holds the link for as long as the Key allows. */
#include <string.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/uuid.h>

#include "host.h"
#include "host/conn_internal.h" /* l2cap_internal.h needs it */
#include "host/l2cap_internal.h"

/* The stack answers every pairing message with "not supported", and the Key
 * hangs up at once. This channel takes the messages first (they are searched
 * in the order of their names) and says nothing. */
static int mute_recv(struct bt_l2cap_chan* chan, struct net_buf* buf) {
  ARG_UNUSED(chan); ARG_UNUSED(buf);
  return 0;
}
static int mute_accept(struct bt_conn* c, struct bt_l2cap_chan** chan) {
  ARG_UNUSED(c);
  static const struct bt_l2cap_chan_ops ops = {.recv = mute_recv};
  static struct bt_l2cap_le_chan mute;
  mute = (struct bt_l2cap_le_chan){.chan.ops = &ops};
  *chan = &mute.chan;
  return 0;
}
BT_L2CAP_FIXED_CHANNEL_DEFINE(a_mute_smp) = {.cid = BT_L2CAP_CID_SMP, .accept = mute_accept};

/* ---- how long he can stay ---- */

static uint32_t linked_ms;
static volatile int longest_ms;
static void on_disconnected(struct bt_conn* c, uint8_t reason) {
  ARG_UNUSED(c);
  if (reason == BT_HCI_ERR_CONN_FAIL_TO_ESTAB) return;
  const int stayed = (int)(k_uptime_get_32() - linked_ms);
  SAY("was connected for %d ms", stayed);
  longest_ms = MAX(longest_ms, stayed);
}

/* ---- what he can read ---- */

static volatile int values_read, services_seen;
static const uint16_t wanted[] = {
    BT_UUID_GAP_DEVICE_NAME_VAL,       BT_UUID_GAP_APPEARANCE_VAL,   BT_UUID_DIS_MODEL_NUMBER_VAL,
    BT_UUID_DIS_MANUFACTURER_NAME_VAL, BT_UUID_DIS_PNP_ID_VAL,       BT_UUID_HIDS_INFO_VAL,
    BT_UUID_HIDS_REPORT_MAP_VAL,       BT_UUID_HIDS_REPORT_VAL,
};
static unsigned int next_read;
static void read_next(struct bt_conn* c);
static uint8_t on_read(struct bt_conn* c, uint8_t err, struct bt_gatt_read_params* p, const void* data, uint16_t len) {
  ARG_UNUSED(p);
  if (data != NULL) {
    ++values_read;
    SAY("READS %04x: %u bytes \"%.*s\"", wanted[next_read], len, len, (const char*)data);
  } else {
    SAY("reading %04x is refused: 0x%02x", wanted[next_read], err);
  }
  ++next_read;
  read_next(c);
  return BT_GATT_ITER_STOP;
}
static void read_next(struct bt_conn* c) {
  static struct bt_gatt_read_params r;
  static struct bt_uuid_16 u;
  if (next_read >= ARRAY_SIZE(wanted)) return;
  u = (struct bt_uuid_16)BT_UUID_INIT_16(wanted[next_read]);
  r = (struct bt_gatt_read_params){.func = on_read,
                                   .by_uuid = {.uuid = &u.uuid, .start_handle = 1, .end_handle = 0xffff}};
  if (bt_gatt_read(c, &r) != 0) SAY("read failed");
}
static uint8_t on_service(struct bt_conn* c, const struct bt_gatt_attr* a, struct bt_gatt_discover_params* p) {
  ARG_UNUSED(p);
  if (a == NULL) {
    read_next(c);
    return BT_GATT_ITER_STOP;
  }
  char u[BT_UUID_STR_LEN];
  const struct bt_gatt_service_val* s = a->user_data;
  bt_uuid_to_str(s->uuid, u, sizeof(u));
  SAY("sees service %s", u);
  ++services_seen;
  return BT_GATT_ITER_CONTINUE;
}
static bool curious;
static void on_connected(struct bt_conn* c, uint8_t err) {
  static struct bt_gatt_discover_params d;
  if (err != 0U) return;
  linked_ms = k_uptime_get_32();
  if (!curious || next_read != 0U) return;
  d = (struct bt_gatt_discover_params){
      .func = on_service, .start_handle = 1, .end_handle = 0xffff, .type = BT_GATT_DISCOVER_PRIMARY};
  if (bt_gatt_discover(c, &d) != 0) SAY("discover failed");
}
BT_CONN_CB_DEFINE(stranger_conn_cbs) = {.connected = on_connected, .disconnected = on_disconnected};

/* ---- whose address he uses ---- */

/* His bait: an advert that says "I have more data". A phone that scans asks for
 * it, and that request carries the phone's address of the moment. */
static bt_addr_le_t victim;
static volatile int recorded;
static void on_asked(struct bt_le_ext_adv* adv, struct bt_le_ext_adv_scanned_info* info) {
  ARG_UNUSED(adv);
  if (recorded != 0) return;
  bt_addr_le_copy(&victim, info->addr);
  recorded = 1;
}
static const struct bt_data more[] = {BT_DATA_BYTES(BT_DATA_NAME_COMPLETE, 'b', 'a', 'i', 't')};
static bool record_an_address(uint32_t until_ms) {
  static const struct bt_le_ext_adv_cb cb = {.scanned = on_asked};
  const struct bt_le_adv_param p =
      BT_LE_ADV_PARAM_INIT(BT_LE_ADV_OPT_SCANNABLE | BT_LE_ADV_OPT_NOTIFY_SCAN_REQ | BT_LE_ADV_OPT_USE_IDENTITY,
                           BT_GAP_ADV_FAST_INT_MIN_1, BT_GAP_ADV_FAST_INT_MAX_1, NULL);
  struct bt_le_ext_adv* adv;
  int e = bt_le_ext_adv_create(&p, &cb, &adv);
  if (e == 0) e = bt_le_ext_adv_set_data(adv, NULL, 0, more, ARRAY_SIZE(more));
  if (e == 0) e = bt_le_ext_adv_start(adv, BT_LE_EXT_ADV_START_DEFAULT);
  if (e != 0) SAY("bait failed: %d", e);
  const bool ok = wait_for(&recorded, 1, until_ms);
  (void)bt_le_ext_adv_stop(adv);
  (void)bt_le_ext_adv_delete(adv);
  char a[BT_ADDR_LE_STR_LEN];
  bt_addr_le_to_str(&victim, a, sizeof(a));
  if (ok) SAY("recorded %s", a);
  return ok;
}
static void use_recorded_address(void) {
  struct net_buf* b = bt_hci_cmd_alloc(K_FOREVER);
  net_buf_add_mem(b, victim.a.val, sizeof(victim.a.val));
  const int e = bt_hci_cmd_send_sync(BT_HCI_OP_LE_SET_RANDOM_ADDRESS, b, NULL);
  if (e != 0) SAY("can't set the address: %d", e);
}

/* ---- tests ---- */

/* Watches the normal mode and tries to get in with an address of his own. */
static void s_main(void) {
  host_init("STRANGER"); host_scan(true);
  until(16000);
  const int links = host.links;
  host.adverts = host.open_adverts = host.scan_rsps = host.no_answer = 0;
  until(20000);
  SAY("RESULT %d hidden adverts, %d with content, %d scan responses", host.adverts, host.open_adverts, host.scan_rsps);
  CHECK(host.adverts > 5); CHECK(host.open_adverts == 0); CHECK(host.scan_rsps == 0);
  for (int i = 0; i < 5; ++i) { host_try(WANT_HIDDEN); k_msleep(3500); }
  CHECK(host.links == links); CHECK(host.no_answer == 5);
  until(57000); sim_done();
}
static void s_again(void) {
  host_init("STRANGER"); host_scan(true);
  for (int i = 0; i < 6; ++i) { host_try(WANT_HIDDEN); k_msleep(3500); }
  CHECK(host.links == 0); CHECK(host.open_adverts == 0);
  until(24000); sim_done();
}

/* Sits in the open pairing window without pairing, to keep the user out. */
static void s_idle(void) {
  host_init("LURKER"); host_scan(true);
  host_keep(WANT_OPEN);
  until(181000);
  SAY("RESULT got in %d times, longest stay %d ms", host.links, longest_ms);
  CHECK(host.links > 1); CHECK(longest_ms < 31000);
  until(182000); host.adverts = 0;
  until(195000); CHECK(host.adverts == 0); CHECK(host_conn == NULL);
  sim_done();
}

/* Records a paired phone's address, waits until the phone has long changed it,
 * then connects with it, over and over, in normal mode. */
static void s_replay(void) {
  host_init("REPLAY");
  until(16000); CHECK(record_an_address(20000));
  host_before_connect = use_recorded_address;
  curious = true;
  until(30000);
  const int links = host.links;
  host_scan(true); host_keep(WANT_HIDDEN);
  until(60000); host_try(WANT_NONE);
  SAY("RESULT %d links, longest %d ms, %d services listed, %d values read", host.links - links, longest_ms,
      services_seen, values_read);
  CHECK(host.links > links);              /* he does get in: the radio can't tell */
  CHECK(next_read == ARRAY_SIZE(wanted)); /* and had the time to ask for everything */
  CHECK(values_read == 0);
  host_scan(false); host_hang_up();
  until(72000); sim_done();
}

static const struct bst_test_instance tests[] = {
    SIM_TEST(s_main, NULL), SIM_TEST(s_again, NULL), SIM_TEST(s_idle, NULL), SIM_TEST(s_replay, NULL),
    BSTEST_END_MARKER,
};
SIM_MAIN(tests)
