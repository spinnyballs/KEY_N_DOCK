/*
 * Who may connect to the Key over Bluetooth, who may pair, and when a link
 * is cut. Plain C11 with no Zephyr types, so it is tested on a PC; the radio
 * calls are in ../zephyr/src/ble_hid.c.
 *
 * The rules (docs/protocols.md §2.2):
 *  - NORMAL (MODE_BLE): only the host bonded to the chosen slot may connect.
 *    Nobody may pair. The link must reach LESC Level 4 in KND_BLE_SECURE_MS.
 *  - PAIRING (PAIR): the only time a new host may connect and pair, one
 *    attempt with the Vault's passkey. Any end other than a stored bond
 *    closes the window; so does KND_BLE_PAIR_WINDOW_MS.
 *  - OFF: nothing is advertised and every link is cut.
 *
 * Not thread safe: the caller holds a lock around every call. No call here
 * blocks or calls back.
 */
#ifndef KND_COMMS_BLE_POLICY_H
#define KND_COMMS_BLE_POLICY_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The Vault cuts the Comms power after App::kCommsOffMs * 3 = 180 s in PAIR
 * HOST (firmware/vault). This closes the window even if it never does. */
#define KND_BLE_PAIR_WINDOW_MS 180000u
/* In the window: a phone that connects but never starts pairing is dropped,
 * so it can't keep the user's own phone out. The passkey stays valid. */
#define KND_BLE_PAIR_IDLE_MS 30000u
/* NORMAL: encrypting with a stored key takes nine connection intervals
 * (../sim): 0.45 s at 50 ms, 0.9 s at a very slow 100 ms. 3 s is over three
 * times that. Not longer, because a stranger can use up this time (README.md,
 * "Not covered") while keys wait at most 8 s (KND_COMMS_HOLD_MS). */
#define KND_BLE_SECURE_MS 3000u

typedef enum { KND_BLE_OFF = 0, KND_BLE_NORMAL, KND_BLE_PAIRING } knd_ble_mode_t;

/* What the radio should send right now. */
typedef enum {
  KND_BLE_ADV_NONE = 0,
  KND_BLE_ADV_HIDDEN, /* no name, not discoverable, bonded host only */
  KND_BLE_ADV_OPEN,   /* discoverable, only while PAIRING */
} knd_ble_adv_t;

/* News for the main loop (LED). */
typedef enum {
  KND_BLE_EV_NONE = 0,
  KND_BLE_EV_PAIRED, /* new host stored, the slot is in NORMAL now */
  KND_BLE_EV_CLOSED, /* pairing failed or timed out, mode is OFF now */
} knd_ble_event_t;

typedef struct {
  knd_ble_mode_t mode;
  uint8_t slot;
  uint32_t window_ms; /* when PAIRING began */
  bool pair_used;     /* the one pairing attempt has started */

  bool linked;        /* a connection exists (at most one) */
  bool link_ok;       /* it may stay; false = cut it */
  bool link_l4;       /* it reached LESC Level 4 */
  uint8_t link_slot;  /* the identity it connected to */
  uint32_t link_ms;   /* when it connected */

  knd_ble_event_t event;
} knd_ble_policy;

/* ---- commands from the Vault ---- */

void knd_ble_policy_off(knd_ble_policy* p);
/* MODE_BLE. `bonded` = this slot has a stored host. False = refused, OFF. */
bool knd_ble_policy_start(knd_ble_policy* p, uint8_t slot, bool bonded);
/* PAIR. Cuts any link; the old bond must already be gone. */
void knd_ble_policy_pair(knd_ble_policy* p, uint8_t slot, uint32_t now_ms);
/* The radio can't do what was asked: give up and tell the main loop. */
void knd_ble_policy_close(knd_ble_policy* p);

/* ---- events from the Bluetooth stack ----
 * False = this link has to go; knd_ble_policy_must_drop stays true until it
 * is gone. */

/* `bonded` = the stack has a stored key for this peer on `link_slot`. */
bool knd_ble_policy_connected(knd_ble_policy* p, uint8_t link_slot, bool bonded, uint32_t now_ms);
void knd_ble_policy_disconnected(knd_ble_policy* p);
/* A peer asks to pair. True at most once per window, and it uses it up. */
bool knd_ble_policy_may_pair(knd_ble_policy* p, uint32_t now_ms);
/* May the passkey be used for the pairing that runs now? */
bool knd_ble_policy_passkey_ok(const knd_ble_policy* p);
bool knd_ble_policy_security(knd_ble_policy* p, bool l4);
/* Pairing ended well. False also means: forget the key that was stored. */
bool knd_ble_policy_paired(knd_ble_policy* p, bool bonded, uint32_t now_ms);
void knd_ble_policy_pair_failed(knd_ble_policy* p);

/* ---- main loop ---- */

/* Applies the time limits. Call often. */
void knd_ble_policy_tick(knd_ble_policy* p, uint32_t now_ms);
knd_ble_adv_t knd_ble_policy_adv(const knd_ble_policy* p);
bool knd_ble_policy_must_drop(const knd_ble_policy* p);
/* May this link read the Key's name, maker and type? In PAIRING anyone may, the
 * advert shows them anyway; else only at L4. */
bool knd_ble_policy_may_read(const knd_ble_policy* p);
/* May keys be typed? NORMAL, and this link is the chosen slot's host at L4. */
bool knd_ble_policy_secure(const knd_ble_policy* p);
knd_ble_event_t knd_ble_policy_take_event(knd_ble_policy* p);

#ifdef __cplusplus
}
#endif

#endif /* KND_COMMS_BLE_POLICY_H */
