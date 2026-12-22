/* BLE HID keyboard (HID over GATT) with 4 host slots, each with a Bluetooth
 * identity of its own. LESC only (CONFIG_BT_SMP_SC_ONLY) with the Vault's 6-digit
 * passkey; keys are typed only while the link is at BT_SECURITY_L4.
 *
 * Outside PAIR HOST the Key is hidden: its advert has no name, no service and
 * no discoverable flag, comes from an address that changes, and only the host
 * bonded to the chosen slot can connect or get an answer. The rules are in
 * ../../src/ble_policy.c (tested on a PC); this file only does what they say.
 *
 * Builds on nRF Connect SDK v3.4.3. Tried against simulated phones with the
 * same Bluetooth stack (BabbleSim, 2026-12-22); not yet run on hardware. */
#include <errno.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>

#include "glue.h"

/* Without this Zephyr ignores the "bonded host only" options without a word
 * (adv.c, get_filter_policy) and strangers could connect. */
BUILD_ASSERT(IS_ENABLED(CONFIG_BT_FILTER_ACCEPT_LIST) && IS_ENABLED(CONFIG_BT_CTLR_FILTER_ACCEPT_LIST));
/* Our own changing address, and recognising a phone that changes its own. */
BUILD_ASSERT(IS_ENABLED(CONFIG_BT_PRIVACY) && IS_ENABLED(CONFIG_BT_CTLR_PRIVACY));
BUILD_ASSERT(IS_ENABLED(CONFIG_BT_SMP_SC_ONLY) && IS_ENABLED(CONFIG_BT_SMP_APP_PAIRING_ACCEPT) &&
             IS_ENABLED(CONFIG_BT_BONDING_REQUIRED));
BUILD_ASSERT(IS_ENABLED(CONFIG_BT_GATT_AUTHORIZATION_CUSTOM)); /* read_allowed */
BUILD_ASSERT(CONFIG_BT_MAX_CONN == 1);

/* Slot n uses identity n + 1. Identity 0 is never on the air: its address and
 * key are made from numbers burned into the chip, so forget_slot could not
 * change them. */
BUILD_ASSERT(CONFIG_BT_ID_MAX == KND_BLE_SLOTS + 1);
#define ID_OF(slot) ((uint8_t)((slot) + 1U))
#define SLOT_OF(id) ((uint8_t)((id) - 1U)) /* identity 0 = 255, which no slot is */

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

/* Everything needs an authenticated (passkey) encrypted link. */
#define PERM_R BT_GATT_PERM_READ_AUTHEN
#define PERM_W BT_GATT_PERM_WRITE_AUTHEN

BT_GATT_SERVICE_DEFINE(hids,
    BT_GATT_PRIMARY_SERVICE(BT_UUID_HIDS),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_INFO, BT_GATT_CHRC_READ, PERM_R, read_static, NULL, (void*)hid_info),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_REPORT_MAP, BT_GATT_CHRC_READ, PERM_R, read_static, NULL, (void*)report_map),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_REPORT, BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY, PERM_R, read_report, NULL, NULL),
    BT_GATT_CCC(NULL, PERM_R | PERM_W),
    BT_GATT_DESCRIPTOR(BT_UUID_HIDS_REPORT_REF, PERM_R, read_static, NULL, (void*)report_ref),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_PROTOCOL_MODE, BT_GATT_CHRC_READ | BT_GATT_CHRC_WRITE_WITHOUT_RESP,
                           PERM_R | PERM_W, read_static, write_proto, &protocol_mode),
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_CTRL_POINT, BT_GATT_CHRC_WRITE_WITHOUT_RESP, PERM_W, NULL, write_ctrl, NULL),
);

/* Report characteristic declaration; Zephyr notifies its value. */
#define REPORT_ATTR (&hids.attrs[5])

/* ---- state shared by the Bluetooth threads and the main loop ----
 * `disconnected` and `recycled` run on the system work queue, the other
 * callbacks on Zephyr's Bluetooth RX work queue, everything else in main. `lock`
 * guards this block; no Bluetooth call is made while it is held. */
static struct k_spinlock lock;
static knd_ble_policy policy;
static struct bt_conn* conn; /* the one link; we hold a reference */
/* For the next pairing, from the Vault. BT_PASSKEY_RAND = none: the stack then
 * picks one nobody sees, so pairing fails safely. */
static uint32_t passkey = BT_PASSKEY_RAND;
static knd_ble_adv_t adv_on; /* what is on the air */
static bool conn_free = true; /* the stack can take another connection */

/* ---- Bluetooth callbacks ---- */

static void connected(struct bt_conn* c, uint8_t err) {
  struct bt_conn_info info;
  bool stay = false;
  if (err != 0U) {
    K_SPINLOCK(&lock) { adv_on = KND_BLE_ADV_NONE; }
    return;
  }
  /* The stack has already turned a changing address back into the host's real
   * one here (hci_core.c, update_conn), so this really checks who it is. */
  const uint8_t id = bt_conn_get_info(c, &info) == 0 ? info.id : BT_ID_DEFAULT;
  const bool bonded = bt_le_bond_exists(id, bt_conn_get_dst(c));
  K_SPINLOCK(&lock) {
    adv_on = KND_BLE_ADV_NONE; /* a connection ends the advert */
    conn_free = false;
    conn = bt_conn_ref(c);
    stay = knd_ble_policy_connected(&policy, SLOT_OF(id), bonded, k_uptime_get_32());
  }
  if (stay) {
    /* Ask for L4 at once; hosts that can't do LESC fail here (SC only). */
    (void)bt_conn_set_security(c, BT_SECURITY_L4);
  } else {
    (void)bt_conn_disconnect(c, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
  }
}

static void disconnected(struct bt_conn* c, uint8_t reason) {
  ARG_UNUSED(reason);
  struct bt_conn* gone = NULL;
  K_SPINLOCK(&lock) {
    if (conn == c) {
      knd_ble_policy_disconnected(&policy);
      gone = conn;
      conn = NULL;
    }
  }
  if (gone != NULL) bt_conn_unref(gone);
}

/* Only now can the stack advertise again; in `disconnected` it is too early. */
static void recycled(void) {
  K_SPINLOCK(&lock) { conn_free = true; }
}

/* This and pairing_failed don't hang up themselves: the main loop does within
 * a millisecond. The stack sends the host its "pairing failed" only after these
 * callbacks, so hanging up here would always swallow it. */
static void security_changed(struct bt_conn* c, bt_security_t level, enum bt_security_err err) {
  K_SPINLOCK(&lock) {
    if (conn == c) {
      (void)knd_ble_policy_security(&policy, err == BT_SECURITY_ERR_SUCCESS && level >= BT_SECURITY_L4);
    }
  }
}
BT_CONN_CB_DEFINE(conn_cbs) = {.connected = connected,
                               .disconnected = disconnected,
                               .recycled = recycled,
                               .security_changed = security_changed};

/* Asked before we answer a pairing request. bt_set_bondable(false) already
 * refuses outside the window; this also makes it one attempt per window. */
static enum bt_security_err pairing_accept(struct bt_conn* c, const struct bt_conn_pairing_feat* const feat) {
  ARG_UNUSED(feat);
  bool ok = false;
  K_SPINLOCK(&lock) { ok = conn == c && knd_ble_policy_may_pair(&policy, k_uptime_get_32()); }
  return ok ? BT_SECURITY_ERR_SUCCESS : BT_SECURITY_ERR_PAIR_NOT_ALLOWED;
}
/* Passkey entry on the host: we display nothing (the Key's OLED shows it). */
static void auth_cancel(struct bt_conn* c) { ARG_UNUSED(c); }
static uint32_t app_passkey(struct bt_conn* c) {
  uint32_t pk = BT_PASSKEY_RAND;
  K_SPINLOCK(&lock) {
    if (conn == c && knd_ble_policy_passkey_ok(&policy)) {
      pk = passkey;
      passkey = BT_PASSKEY_RAND; /* used once */
    }
  }
  return pk;
}
static const struct bt_conn_auth_cb auth_cb = {
    .pairing_accept = pairing_accept, .cancel = auth_cancel, .app_passkey = app_passkey};

static void pairing_complete(struct bt_conn* c, bool bonded) {
  struct bt_conn_info info;
  bool ok = false;
  K_SPINLOCK(&lock) { ok = conn == c && knd_ble_policy_paired(&policy, bonded, k_uptime_get_32()); }
  /* The window closed or the mode changed while it ran: forget the new key. */
  if (!ok && bt_conn_get_info(c, &info) == 0) (void)bt_unpair(info.id, bt_conn_get_dst(c));
}
static void pairing_failed(struct bt_conn* c, enum bt_security_err reason) {
  ARG_UNUSED(reason);
  K_SPINLOCK(&lock) {
    if (conn == c) knd_ble_policy_pair_failed(&policy);
  }
}
static struct bt_conn_auth_info_cb auth_info_cb = {.pairing_complete = pairing_complete,
                                                   .pairing_failed = pairing_failed};

/* Asked before a host reads any value. The name, the maker and the like need no
 * encryption by themselves, and "bonded host only" does not keep every stranger
 * out (README.md, "Not covered"), so outside PAIR HOST nobody gets them before
 * the link is at L4. */
static bool read_allowed(struct bt_conn* c, const struct bt_gatt_attr* a) {
  /* The lists of services and characteristics are open to everyone by the
   * Bluetooth rules (Core, vol 3 part G, 3.1, 3.3, 7.3; the hash is a checksum
   * of them). They look like any Bluetooth keyboard's. */
  if (bt_uuid_cmp(a->uuid, BT_UUID_GATT_PRIMARY) == 0 || bt_uuid_cmp(a->uuid, BT_UUID_GATT_CHRC) == 0 ||
      bt_uuid_cmp(a->uuid, BT_UUID_GATT_DB_HASH) == 0) {
    return true;
  }
  bool ok = false;
  K_SPINLOCK(&lock) { ok = conn == c && knd_ble_policy_may_read(&policy); }
  return ok;
}
static const struct bt_gatt_authorization_cb gatt_cb = {.read_authorize = read_allowed};

/* ---- advertising: main loop only ---- */

/* 20 ms is the fastest the standard allows, and Nordic's radio takes the lower
 * end of the range. Keys wait only 8 s for the host, and one that scans to save
 * power listens for 11 ms every 1.28 s: at 100 to 150 ms 46 % of its reconnects
 * came in time, now 97 % (../../sim, scenario "slow"). The chip only has power
 * while the Key is used, so the current does not matter. */
#define ADV_INT_MIN 0x0020 /* in 0.625 ms */
#define ADV_INT_MAX 0x0030

#define ADV_RETRY_MS 100U
#define ADV_TRIES 10U
static bool ready;            /* knd_ble_init worked */
static uint8_t adv_slot;      /* slot of what is on the air */
static uint8_t adv_fails;     /* failed starts in a row */
static uint32_t adv_retry_ms; /* earliest next try after a failure */

/* Normal mode: "I am a Bluetooth LE device you may connect to", nothing else.
 * No discoverable bit, so the host's pairing screen doesn't list it. */
static const struct bt_data ad_hidden[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_NO_BREDR),
};
/* PAIR HOST: what a host needs to list us as a keyboard. */
static const struct bt_data ad_open[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
    BT_DATA_BYTES(BT_DATA_UUID16_ALL, BT_UUID_16_ENCODE(BT_UUID_HIDS_VAL)),
    BT_DATA_BYTES(BT_DATA_GAP_APPEARANCE, BT_BYTES_LIST_LE16(CONFIG_BT_DEVICE_APPEARANCE)),
    BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};

/* Counts the hosts let in, or -1 once one could not be added. */
static void let_in(const struct bt_bond_info* info, void* user_data) {
  int* n = user_data;
  if (*n >= 0) *n = bt_le_filter_accept_list_add(&info->addr) == 0 ? *n + 1 : -1;
}

static int start_adv(knd_ble_adv_t kind, uint8_t slot) {
  const bool open = kind == KND_BLE_ADV_OPEN;
  /* Also needed before the accept list may change. No-op if nothing is on. */
  int e = bt_le_adv_stop();
  if (e != 0) return e;
  bt_set_bondable(open); /* each connection copies this when it begins */

  /* The own address is a resolvable private one, new at every start and every
   * CONFIG_BT_RPA_TIMEOUT, made with this identity's own key: only hosts that
   * paired with this slot can recognise it. */
  struct bt_le_adv_param p = BT_LE_ADV_PARAM_INIT(BT_LE_ADV_OPT_CONN, ADV_INT_MIN, ADV_INT_MAX, NULL);
  p.id = ID_OF(slot);
  if (open) return bt_le_adv_start(&p, ad_open, ARRAY_SIZE(ad_open), NULL, 0);

  /* The radio itself ignores everyone but this slot's host: no connection, no
   * scan response. It looks through a phone's changing address with the key
   * the phone gave us (resolving list, filled by the stack from the bonds). */
  int hosts = 0;
  e = bt_le_filter_accept_list_clear();
  if (e != 0) return e;
  bt_foreach_bond(ID_OF(slot), let_in, &hosts);
  if (hosts <= 0) return -ENOENT;
  p.options |= BT_LE_ADV_OPT_FILTER_CONN | BT_LE_ADV_OPT_FILTER_SCAN_REQ;
  return bt_le_adv_start(&p, ad_hidden, ARRAY_SIZE(ad_hidden), NULL, 0);
}

/* Makes the radio do what the policy wants. */
static void apply(void) {
  const uint32_t now = k_uptime_get_32();
  struct bt_conn* drop = NULL;
  knd_ble_adv_t want = KND_BLE_ADV_NONE, on = KND_BLE_ADV_NONE;
  uint8_t slot = 0;
  bool can_start = false;
  K_SPINLOCK(&lock) {
    want = knd_ble_policy_adv(&policy);
    slot = policy.slot;
    on = adv_on;
    can_start = conn_free;
    if (conn != NULL && knd_ble_policy_must_drop(&policy)) drop = bt_conn_ref(conn);
    if (policy.mode != KND_BLE_PAIRING) passkey = BT_PASSKEY_RAND;
  }
  if (drop != NULL) {
    /* Harmless to repeat until the link is gone (conn.c, bt_conn_disconnect). */
    (void)bt_conn_disconnect(drop, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
    bt_conn_unref(drop);
  }
  if (want == on && (on == KND_BLE_ADV_NONE || slot == adv_slot)) return;
  if (want == KND_BLE_ADV_NONE) {
    if (bt_le_adv_stop() == 0) K_SPINLOCK(&lock) { adv_on = KND_BLE_ADV_NONE; }
    return;
  }
  if (!can_start || (adv_fails > 0U && (int32_t)(now - adv_retry_ms) < 0)) return;

  /* Marked first: a host may connect before bt_le_adv_start returns. */
  K_SPINLOCK(&lock) { adv_on = want; }
  adv_slot = slot;
  if (start_adv(want, slot) == 0) {
    adv_fails = 0;
    return;
  }
  (void)bt_le_adv_stop();
  adv_retry_ms = now + ADV_RETRY_MS;
  ++adv_fails;
  K_SPINLOCK(&lock) {
    adv_on = KND_BLE_ADV_NONE;
    if (adv_fails >= ADV_TRIES) knd_ble_policy_close(&policy); /* LED error */
  }
}

static void count_bond(const struct bt_bond_info* info, void* user_data) {
  ARG_UNUSED(info);
  ++*(int*)user_data;
}

/* ---- commands from the Vault and the main loop ---- */

int knd_ble_init(void) {
  int e = bt_enable(NULL);
  if (e != 0) return e;
  settings_load();
  /* The first power-up makes the slots' identities (0 exists already). */
  bt_addr_le_t addrs[CONFIG_BT_ID_MAX];
  size_t n = ARRAY_SIZE(addrs);
  bt_id_get(addrs, &n);
  for (size_t i = n; i < CONFIG_BT_ID_MAX; ++i) (void)bt_id_create(NULL, NULL);
  bt_set_bondable(false);
  e = bt_conn_auth_cb_register(&auth_cb);
  if (e == 0) e = bt_conn_auth_info_cb_register(&auth_info_cb);
  if (e == 0) e = bt_gatt_authorization_cb_register(&gatt_cb);
  ready = e == 0;
  return e;
}

int knd_ble_start(uint8_t slot) {
  if (!ready) return -EAGAIN;
  int bonds = 0;
  bt_foreach_bond(ID_OF(slot), count_bond, &bonds);
  K_SPINLOCK(&lock) { (void)knd_ble_policy_start(&policy, slot, bonds > 0); }
  adv_fails = 0;
  apply();
  return bonds > 0 ? 0 : -ENOENT;
}

void knd_ble_stop(void) {
  K_SPINLOCK(&lock) { knd_ble_policy_off(&policy); }
  apply();
}

/* Deletes the slot's bond and gives the slot a new address and a new key to
 * make changing addresses from, so its old host can't recognise it any more.
 * Nothing may be on the air. */
static int forget_slot(uint8_t slot) {
  const int e = bt_id_reset(ID_OF(slot), NULL, NULL);
  return e < 0 ? e : 0;
}

int knd_ble_pair(uint8_t slot, const char digits[6]) {
  if (!ready) return -EAGAIN;
  uint32_t pk = 0;
  for (int i = 0; i < 6; ++i) {
    if (digits[i] < '0' || digits[i] > '9') return -EINVAL;
    pk = pk * 10U + (uint32_t)(digits[i] - '0');
  }
  knd_ble_stop();
  const int e = forget_slot(slot);
  if (e != 0) return e;
  K_SPINLOCK(&lock) {
    knd_ble_policy_pair(&policy, slot, k_uptime_get_32());
    passkey = pk;
  }
  pk = 0;
  adv_fails = 0;
  apply(); /* if a link is still closing, knd_ble_poll starts it */
  return 0;
}

knd_ble_event_t knd_ble_poll(void) {
  knd_ble_event_t ev = KND_BLE_EV_NONE;
  K_SPINLOCK(&lock) { knd_ble_policy_tick(&policy, k_uptime_get_32()); }
  apply();
  K_SPINLOCK(&lock) { ev = knd_ble_policy_take_event(&policy); }
  return ev;
}

/* The link keys may go to, with a reference, or NULL. */
static struct bt_conn* typing_link(void) {
  struct bt_conn* c = NULL;
  K_SPINLOCK(&lock) {
    if (conn != NULL && knd_ble_policy_secure(&policy)) c = bt_conn_ref(conn);
  }
  if (c == NULL) return NULL;
  /* Ask the stack itself too, and wait until the host listens for keys. */
  if (bt_conn_get_security(c) >= BT_SECURITY_L4 && bt_gatt_is_subscribed(c, REPORT_ATTR, BT_GATT_CCC_NOTIFY)) {
    return c;
  }
  bt_conn_unref(c);
  return NULL;
}

bool knd_ble_secure(void) {
  struct bt_conn* c = typing_link();
  if (c == NULL) return false;
  bt_conn_unref(c);
  return true;
}

int knd_ble_send(const uint8_t report[KND_HID_REPORT_BYTES]) {
  struct bt_conn* c = typing_link();
  if (c == NULL) return -ENOTCONN;
  /* Report ID is in the reference descriptor; the value is the 8-byte report. */
  const int e = bt_gatt_notify(c, REPORT_ATTR, report, KND_HID_REPORT_BYTES);
  bt_conn_unref(c);
  return e == -ENOMEM ? -EAGAIN : e;
}

int knd_ble_wipe_bonds(void) {
  knd_ble_stop();
  if (!ready) return -EAGAIN;
  int e = 0;
  for (uint8_t slot = 0; slot < KND_BLE_SLOTS; ++slot) e |= forget_slot(slot);
  return e;
}
