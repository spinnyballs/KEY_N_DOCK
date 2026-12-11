/* BLE HID keyboard (HID over GATT) with 4 host slots = 4 Bluetooth
 * identities. LESC only (CONFIG_BT_SMP_SC_ONLY) with the Vault's 6-digit
 * passkey; keys are typed only while the link is at BT_SECURITY_L4.
 * Builds on nRF Connect SDK v3.4.3; not yet run on hardware. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/settings/settings.h>

#include "glue.h"

/* Boot keyboard report map (8 modifier bits, reserved byte, 6 keys). */
static const uint8_t report_map[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,       /* Usage Page Desktop, Keyboard, Report ID 1 */
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,                   /* reserved */
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
    0xC0,
};
static const uint8_t hid_info[4] = {0x11, 0x01, 0x00, 0x02}; /* HID 1.11, country 0, normally connectable */
static const uint8_t report_ref[2] = {0x01, 0x01};           /* report ID 1, input */
static uint8_t protocol_mode = 0x01;                          /* report protocol */
static bool notify_on;

static struct bt_conn* conn;
/* Passkey for the next pairing, from the Vault. BT_PASSKEY_RAND (no key from
 * the Vault) makes the host pick one nobody sees, so pairing fails safely. */
static uint32_t pending_passkey = BT_PASSKEY_RAND;
static uint8_t cur_id;
static int adv_id = -1;

static ssize_t read_static(struct bt_conn* c, const struct bt_gatt_attr* a, void* buf, uint16_t len, uint16_t off) {
  const uint8_t* v = a->user_data;
  size_t n = a->user_data == report_map ? sizeof(report_map)
           : a->user_data == hid_info   ? sizeof(hid_info)
           : a->user_data == report_ref ? sizeof(report_ref)
                                        : 1;
  return bt_gatt_attr_read(c, a, buf, len, off, v, (uint16_t)n);
}
static ssize_t read_report(struct bt_conn* c, const struct bt_gatt_attr* a, void* buf, uint16_t len, uint16_t off) {
  static const uint8_t empty[KND_HID_REPORT_BYTES] = {0};
  return bt_gatt_attr_read(c, a, buf, len, off, empty, sizeof(empty));  /* never the last keys */
}
static ssize_t write_ctrl(struct bt_conn* c, const struct bt_gatt_attr* a, const void* buf, uint16_t len,
                          uint16_t off, uint8_t flags) {
  ARG_UNUSED(c); ARG_UNUSED(a); ARG_UNUSED(buf); ARG_UNUSED(off); ARG_UNUSED(flags);
  return len;
}
static ssize_t write_proto(struct bt_conn* c, const struct bt_gatt_attr* a, const void* buf, uint16_t len,
                           uint16_t off, uint8_t flags) {
  ARG_UNUSED(c); ARG_UNUSED(a); ARG_UNUSED(off); ARG_UNUSED(flags);
  if (len == 1) protocol_mode = *(const uint8_t*)buf;
  return len;
}
static void ccc_changed(const struct bt_gatt_attr* a, uint16_t v) {
  ARG_UNUSED(a);
  notify_on = v == BT_GATT_CCC_NOTIFY;
}

/* Everything needs an authenticated (passkey) encrypted link. */
#define PERM_R BT_GATT_PERM_READ_AUTHEN
#define PERM_W BT_GATT_PERM_WRITE_AUTHEN

BT_GATT_SERVICE_DEFINE(hids,
    BT_GATT_PRIMARY_SERVICE(BT_UUID_HIDS),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_INFO, BT_GATT_CHRC_READ, PERM_R, read_static, NULL, (void*)hid_info),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_REPORT_MAP, BT_GATT_CHRC_READ, PERM_R, read_static, NULL, (void*)report_map),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_REPORT, BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY, PERM_R, read_report, NULL, NULL),
    BT_GATT_CCC(ccc_changed, PERM_R | PERM_W),
    BT_GATT_DESCRIPTOR(BT_UUID_HIDS_REPORT_REF, PERM_R, read_static, NULL, (void*)report_ref),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_PROTOCOL_MODE, BT_GATT_CHRC_READ | BT_GATT_CHRC_WRITE_WITHOUT_RESP,
                           PERM_R | PERM_W, read_static, write_proto, &protocol_mode),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_CTRL_POINT, BT_GATT_CHRC_WRITE_WITHOUT_RESP, PERM_W, NULL, write_ctrl, NULL),
);

static void connected(struct bt_conn* c, uint8_t err) {
  if (err != 0U) return;
  conn = bt_conn_ref(c);
  /* Ask for L4 at once; hosts that can't do LESC fail here (SC only). */
  (void)bt_conn_set_security(c, BT_SECURITY_L4);
}
static void disconnected(struct bt_conn* c, uint8_t reason) {
  ARG_UNUSED(reason);
  if (conn == c) {
    bt_conn_unref(conn);
    conn = NULL;
  }
  notify_on = false;
}
BT_CONN_CB_DEFINE(conn_cbs) = {.connected = connected, .disconnected = disconnected};

/* Passkey entry on the host: we display nothing (the Key's OLED shows it). */
static void auth_cancel(struct bt_conn* c) { ARG_UNUSED(c); }
static uint32_t app_passkey(struct bt_conn* c) {
  ARG_UNUSED(c);
  return pending_passkey;
}
static const struct bt_conn_auth_cb auth_cb = {.cancel = auth_cancel, .app_passkey = app_passkey};

/* A pairing attempt ends either way: drop the passkey so it is used once. */
static void pairing_complete(struct bt_conn* c, bool bonded) {
  ARG_UNUSED(c); ARG_UNUSED(bonded);
  pending_passkey = BT_PASSKEY_RAND;
}
static void pairing_failed(struct bt_conn* c, enum bt_security_err reason) {
  ARG_UNUSED(c); ARG_UNUSED(reason);
  pending_passkey = BT_PASSKEY_RAND;
}
static struct bt_conn_auth_info_cb auth_info_cb = {.pairing_complete = pairing_complete,
                                                   .pairing_failed = pairing_failed};

int knd_ble_init(void) {
  int e = bt_enable(NULL);
  if (e != 0) return e;
  settings_load();
  /* Identities 1..3 for slots 1..3 (identity 0 = slot 0 exists already). */
  bt_addr_le_t addrs[CONFIG_BT_ID_MAX];
  size_t n = ARRAY_SIZE(addrs);
  bt_id_get(addrs, &n);
  for (size_t i = n; i < CONFIG_BT_ID_MAX; ++i) (void)bt_id_create(NULL, NULL);
  e = bt_conn_auth_cb_register(&auth_cb);
  return e != 0 ? e : bt_conn_auth_info_cb_register(&auth_info_cb);
}

static const struct bt_data ad[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
    BT_DATA_BYTES(BT_DATA_UUID16_ALL, BT_UUID_16_ENCODE(BT_UUID_HIDS_VAL)),
    BT_DATA_BYTES(BT_DATA_GAP_APPEARANCE, 0xC1, 0x03),
};

static int advertise(uint8_t slot) {
  if (adv_id >= 0) (void)bt_le_adv_stop();
  struct bt_le_adv_param p = BT_LE_ADV_PARAM_INIT(BT_LE_ADV_OPT_CONN, BT_GAP_ADV_FAST_INT_MIN_2,
                                                  BT_GAP_ADV_FAST_INT_MAX_2, NULL);
  p.id = slot;
  cur_id = slot;
  adv_id = slot;
  return bt_le_adv_start(&p, ad, ARRAY_SIZE(ad), NULL, 0);
}

int knd_ble_start(uint8_t slot) { return advertise(slot); }

int knd_ble_pair(uint8_t slot, const char passkey[6]) {
  /* A new host for this slot replaces the old bond. */
  (void)bt_unpair(slot, NULL);
  uint32_t pk = 0;
  for (int i = 0; i < 6; ++i) {
    if (passkey[i] < '0' || passkey[i] > '9') return -EINVAL;
    pk = pk * 10U + (uint32_t)(passkey[i] - '0');
  }
  pending_passkey = pk;
  pk = 0;
  return advertise(slot);
}

bool knd_ble_secure(void) {
  return conn != NULL && notify_on && bt_conn_get_security(conn) >= BT_SECURITY_L4;
}

int knd_ble_send(const uint8_t report[KND_HID_REPORT_BYTES]) {
  if (!knd_ble_secure()) return -ENOTCONN;
  /* Report ID is in the reference descriptor; the value is the 8-byte report. */
  /* attrs[5] = Report characteristic declaration; Zephyr notifies its value. */
  const int e = bt_gatt_notify(conn, &hids.attrs[5], report, KND_HID_REPORT_BYTES);
  return e == -ENOMEM ? -EAGAIN : e;
}

int knd_ble_wipe_bonds(void) {
  int e = 0;
  for (uint8_t id = 0; id < CONFIG_BT_ID_MAX; ++id) e |= bt_unpair(id, NULL);
  return e;
}
