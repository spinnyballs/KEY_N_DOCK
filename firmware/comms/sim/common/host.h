/* What the simulated phone and the simulated stranger have in common: scan,
 * connect to the Key's advert, count what happens. */
#ifndef KND_SIM_HOST_H
#define KND_SIM_HOST_H

#include <stdbool.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>

#include "sim.h"

/* Which advert to connect to. */
typedef enum {
  WANT_NONE = 0,
  WANT_OPEN,   /* with a name: PAIR HOST */
  WANT_HIDDEN, /* without: normal mode, whoever it is meant for */
  WANT_KNOWN,  /* from a Key this host has paired with, like a real phone */
  WANT_ANY,    /* known or open */
} host_want_t;

struct host_stats {
  int links;        /* connections that really started */
  int no_answer;    /* tries the Key's radio ignored */
  int adverts;      /* adverts seen, without scan responses */
  int open_adverts; /* those with a name or service in them */
  int known;        /* those whose changing address this host can recognise */
  int scan_rsps;
};
extern volatile struct host_stats host;
extern struct bt_conn* host_conn;           /* the link, or NULL */
extern struct bt_le_conn_param host_params; /* asked for in the connection; 30 to 50 ms interval */

/* Called before each connection attempt; may be NULL. */
extern void (*host_before_connect)(void);

void host_init(const char* name);
void host_try(host_want_t want);  /* connect once, to the next such advert */
void host_keep(host_want_t want); /* and again whenever there is no link; WANT_NONE stops */
void host_scan(bool on);
/* Background scan of a host that saves power: 11.25 ms every 1.28 s (the
 * Bluetooth spec's own suggestion, GAP TGAP(scan_slow_interval1)). */
void host_scan_slowly(void);
void host_hang_up(void);

static inline void until(uint32_t t) {
  const int32_t d = (int32_t)(t - k_uptime_get_32());
  if (d > 0) k_msleep(d);
}
/* True once *v >= min, false if `t` comes first. */
static inline bool wait_for(const volatile int* v, int min, uint32_t t) {
  while (*v < min && (int32_t)(t - k_uptime_get_32()) > 0) k_msleep(1);
  return *v >= min;
}

#endif
