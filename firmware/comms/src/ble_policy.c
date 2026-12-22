#include "knd_comms/ble_policy.h"

/* Has `limit` ms passed since `since`? Safe when the clock wraps, and when
 * `now_ms` was read just before another thread stamped `since`. */
static bool elapsed(uint32_t now_ms, uint32_t since, uint32_t limit) {
  return (int32_t)(now_ms - since) >= (int32_t)limit;
}

/* A new command: whatever is connected must go, and old news is void. */
static void set_mode(knd_ble_policy* p, knd_ble_mode_t mode, uint8_t slot) {
  p->mode = mode;
  p->slot = slot;
  p->pair_used = false;
  p->link_ok = false;
  p->event = KND_BLE_EV_NONE;
}

/* ---- commands ---- */

void knd_ble_policy_off(knd_ble_policy* p) { set_mode(p, KND_BLE_OFF, p->slot); }

bool knd_ble_policy_start(knd_ble_policy* p, uint8_t slot, bool bonded) {
  /* The same slot again: its host may stay connected. */
  const bool keep = bonded && p->mode == KND_BLE_NORMAL && p->slot == slot && p->linked && p->link_ok;
  set_mode(p, bonded ? KND_BLE_NORMAL : KND_BLE_OFF, slot);
  p->link_ok = keep;
  return bonded;
}

void knd_ble_policy_pair(knd_ble_policy* p, uint8_t slot, uint32_t now_ms) {
  set_mode(p, KND_BLE_PAIRING, slot);
  p->window_ms = now_ms;
}

void knd_ble_policy_close(knd_ble_policy* p) {
  set_mode(p, KND_BLE_OFF, p->slot);
  p->event = KND_BLE_EV_CLOSED;
}

/* The one pairing attempt is running and has not ended well: shut the window. */
static bool attempt_failed(knd_ble_policy* p) {
  if (p->mode != KND_BLE_PAIRING || !p->pair_used) return false;
  knd_ble_policy_close(p);
  return true;
}

/* ---- events ---- */

bool knd_ble_policy_connected(knd_ble_policy* p, uint8_t link_slot, bool bonded, uint32_t now_ms) {
  p->linked = true;
  p->link_l4 = false;
  p->link_slot = link_slot;
  p->link_ms = now_ms;
  p->link_ok = link_slot == p->slot && (p->mode == KND_BLE_PAIRING || (p->mode == KND_BLE_NORMAL && bonded));
  return p->link_ok;
}

void knd_ble_policy_disconnected(knd_ble_policy* p) {
  (void)attempt_failed(p);
  p->linked = false;
  p->link_ok = false;
  p->link_l4 = false;
}

bool knd_ble_policy_may_pair(knd_ble_policy* p, uint32_t now_ms) {
  if (p->mode != KND_BLE_PAIRING || p->pair_used || !p->linked || !p->link_ok ||
      elapsed(now_ms, p->window_ms, KND_BLE_PAIR_WINDOW_MS)) {
    return false;
  }
  p->pair_used = true;
  return true;
}

bool knd_ble_policy_passkey_ok(const knd_ble_policy* p) {
  return p->mode == KND_BLE_PAIRING && p->pair_used && p->linked && p->link_ok;
}

bool knd_ble_policy_security(knd_ble_policy* p, bool l4) {
  if (!l4) {
    (void)attempt_failed(p);
    p->link_ok = false;
  }
  p->link_l4 = l4 && p->link_ok;
  return p->link_ok;
}

bool knd_ble_policy_paired(knd_ble_policy* p, bool bonded, uint32_t now_ms) {
  if (!knd_ble_policy_passkey_ok(p)) {
    p->link_ok = false; /* a pairing nobody asked for */
    return false;
  }
  if (!bonded) {
    knd_ble_policy_close(p);
    return false;
  }
  p->mode = KND_BLE_NORMAL;
  p->pair_used = false;
  p->link_ms = now_ms; /* the L4 limit counts from here, not from the connection */
  p->event = KND_BLE_EV_PAIRED;
  return true;
}

void knd_ble_policy_pair_failed(knd_ble_policy* p) {
  (void)attempt_failed(p);
  p->link_ok = false;
}

/* ---- main loop ---- */

void knd_ble_policy_tick(knd_ble_policy* p, uint32_t now_ms) {
  if (p->mode == KND_BLE_PAIRING && elapsed(now_ms, p->window_ms, KND_BLE_PAIR_WINDOW_MS)) {
    knd_ble_policy_close(p);
    return;
  }
  if (!p->linked || !p->link_ok) return;
  if (p->mode == KND_BLE_NORMAL && !p->link_l4 && elapsed(now_ms, p->link_ms, KND_BLE_SECURE_MS)) {
    p->link_ok = false;
  }
  if (p->mode == KND_BLE_PAIRING && !p->pair_used && elapsed(now_ms, p->link_ms, KND_BLE_PAIR_IDLE_MS)) {
    p->link_ok = false;
  }
}

knd_ble_adv_t knd_ble_policy_adv(const knd_ble_policy* p) {
  if (p->linked) return KND_BLE_ADV_NONE;
  if (p->mode == KND_BLE_NORMAL) return KND_BLE_ADV_HIDDEN;
  return p->mode == KND_BLE_PAIRING ? KND_BLE_ADV_OPEN : KND_BLE_ADV_NONE;
}

bool knd_ble_policy_must_drop(const knd_ble_policy* p) { return p->linked && !p->link_ok; }

bool knd_ble_policy_may_read(const knd_ble_policy* p) {
  return p->linked && p->link_ok && (p->mode == KND_BLE_PAIRING || p->link_l4);
}

bool knd_ble_policy_secure(const knd_ble_policy* p) {
  return p->mode == KND_BLE_NORMAL && p->linked && p->link_ok && p->link_slot == p->slot && p->link_l4;
}

knd_ble_event_t knd_ble_policy_take_event(knd_ble_policy* p) {
  const knd_ble_event_t e = p->event;
  p->event = KND_BLE_EV_NONE;
  return e;
}
