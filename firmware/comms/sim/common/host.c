#include "host.h"

#include <errno.h>
#include <string.h>

volatile struct host_stats host;
struct bt_conn* host_conn;
void (*host_before_connect)(void);
struct bt_le_conn_param host_params =
    BT_LE_CONN_PARAM_INIT(BT_GAP_INIT_CONN_INT_MIN, BT_GAP_INIT_CONN_INT_MAX, 0, BT_GAP_MS_TO_CONN_TIMEOUT(4000));

static volatile host_want_t want;
static volatile bool keep; /* go on after this one */
static bool scan_wanted = true, slowly;

static void found(const bt_addr_le_t* addr, int8_t rssi, uint8_t type, struct net_buf_simple* data);

static void scan_start(void) {
  if (!scan_wanted) return;
  const struct bt_le_scan_param p = {
      .type = BT_LE_SCAN_TYPE_ACTIVE,
      .options = BT_LE_SCAN_OPT_NONE,
      .interval = slowly ? BT_GAP_SCAN_SLOW_INTERVAL_1 : BT_GAP_SCAN_FAST_INTERVAL,
      .window = slowly ? BT_GAP_SCAN_SLOW_WINDOW_1 : BT_GAP_SCAN_FAST_INTERVAL,
  };
  const int e = bt_le_scan_start(&p, found);
  if (e != 0 && e != -EALREADY) SAY("scan failed: %d", e);
}

/* One line for each new address or content. */
static void show(const bt_addr_le_t* addr, const struct net_buf_simple* data) {
  static bt_addr_le_t last_addr;
  static uint16_t last_len = UINT16_MAX;
  if (bt_addr_le_eq(addr, &last_addr) && data->len == last_len) return;
  bt_addr_le_copy(&last_addr, addr);
  last_len = data->len;
  char a[BT_ADDR_LE_STR_LEN];
  bt_addr_le_to_str(addr, a, sizeof(a));
  printk("%7u %-8s sees %s:", k_uptime_get_32(), sim_who, a);
  for (int i = 0; i < data->len; ++i) printk(" %02x", data->data[i]);
  printk("\n");
}

static bool wanted(bool open, bool known) {
  switch (want) {
    case WANT_OPEN: return open;
    case WANT_HIDDEN: return !open;
    case WANT_KNOWN: return known;
    case WANT_ANY: return known || open;
    default: return false;
  }
}

static void found(const bt_addr_le_t* addr, int8_t rssi, uint8_t type, struct net_buf_simple* data) {
  ARG_UNUSED(rssi);
  if (type == BT_GAP_ADV_TYPE_SCAN_RSP) {
    ++host.scan_rsps;
    return;
  }
  if (type != BT_GAP_ADV_TYPE_ADV_IND) return; /* the stranger's bait */
  const bool open = data->len > 3;             /* more than the flags */
  /* The radio has already turned an address it knows into the Key's fixed one. */
  const bool known = IS_ENABLED(CONFIG_BT_SMP) && bt_le_bond_exists(BT_ID_DEFAULT, addr);
  ++host.adverts;
  if (open) ++host.open_adverts;
  if (known) ++host.known;
  show(addr, data);

  if (host_conn != NULL || !wanted(open, known)) return;
  if (!keep) want = WANT_NONE;
  (void)bt_le_scan_stop();
  if (host_before_connect != NULL) host_before_connect();
  struct bt_conn_le_create_param cp = BT_CONN_LE_CREATE_PARAM_INIT(
      BT_CONN_LE_OPT_NONE, BT_GAP_SCAN_FAST_INTERVAL, BT_GAP_SCAN_FAST_INTERVAL);
  cp.timeout = 200; /* 2 s */
  const int e = bt_conn_le_create(addr, &cp, &host_params, &host_conn);
  if (e != 0) {
    SAY("connect failed: %d", e);
    scan_start();
  }
}

static void forget_link(void) {
  if (host_conn != NULL) bt_conn_unref(host_conn);
  host_conn = NULL;
}
static void connected(struct bt_conn* c, uint8_t err) {
  if (err != 0U) {
    ++host.no_answer;
    SAY("no connection: 0x%02x", err);
    forget_link();
    scan_start();
    return;
  }
  ++host.links;
  struct bt_conn_info info;
  char key[BT_ADDR_LE_STR_LEN];
  (void)bt_conn_get_info(c, &info);
  bt_addr_le_to_str(info.le.remote, key, sizeof(key));
  SAY("CONNECTED to %s", key);
}
static void disconnected(struct bt_conn* c, uint8_t reason) {
  ARG_UNUSED(c);
  /* The radio says "connected" as soon as the request is sent. If the Key
   * ignored it, this follows a few intervals later. */
  if (reason == BT_HCI_ERR_CONN_FAIL_TO_ESTAB) {
    --host.links;
    ++host.no_answer;
    SAY("the Key did not answer");
  } else {
    SAY("disconnected 0x%02x", reason);
  }
  forget_link();
}
static void recycled(void) { scan_start(); }
BT_CONN_CB_DEFINE(host_conn_cbs) = {.connected = connected, .disconnected = disconnected, .recycled = recycled};

void host_init(const char* name) {
  sim_who = name;
  const int e = bt_enable(NULL);
  if (e != 0) SAY("bt_enable failed: %d", e);
}
void host_try(host_want_t w) {
  keep = false;
  want = w;
}
void host_keep(host_want_t w) {
  keep = w != WANT_NONE;
  want = w;
}
void host_scan(bool on) {
  scan_wanted = on;
  if (on) scan_start();
  else (void)bt_le_scan_stop();
}
void host_scan_slowly(void) {
  (void)bt_le_scan_stop();
  slowly = true;
  if (host_conn == NULL) scan_start();
}
void host_hang_up(void) {
  if (host_conn != NULL) (void)bt_conn_disconnect(host_conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}
