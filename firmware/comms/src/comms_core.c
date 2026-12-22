#include "knd_comms/comms_core.h"

#include <string.h>

enum { ST_SYNC0 = 0, ST_SYNC1, ST_CMD, ST_LEN, ST_PAYLOAD, ST_CRC_LO, ST_CRC_HI };

static void wipe(void* p, size_t n) {
  volatile uint8_t* v = (volatile uint8_t*)p;
  while (n-- > 0u) *v++ = 0u;
}

static uint16_t crc16_update(uint16_t crc, uint8_t byte) {
  uint32_t c = (uint32_t)crc ^ ((uint32_t)byte << 8u);
  for (int b = 0; b < 8; ++b) c = (c & 0x8000u) != 0u ? ((c << 1u) ^ 0x1021u) : (c << 1u);
  return (uint16_t)(c & 0xFFFFu);
}

uint16_t knd_crc16_ccitt(const uint8_t* data, size_t len) {
  uint16_t crc = 0xFFFFu;
  for (size_t i = 0; i < len; ++i) crc = crc16_update(crc, data[i]);
  return crc;
}

static void led(knd_comms* c, knd_led_t s) {
  if (c->ops.led != NULL) c->ops.led(c->ops.ctx, s);
}

void knd_comms_init(knd_comms* c, const knd_comms_ops* ops) {
  memset(c, 0, sizeof(*c));
  c->ops = *ops;
  c->state = ST_SYNC0;
  c->mode = KND_MODE_NONE;
}

void knd_comms_rx_isr(knd_comms* c, uint8_t byte) {
  const uint16_t next = (uint16_t)((c->head + 1u) % KND_COMMS_RING_BYTES);
  if (next == c->tail) {
    c->overflow = true; /* parser drops the frame in progress */
    return;
  }
  c->ring[c->head] = byte;
  c->head = next;
}

/* ------------------------------------------------------------------ queue */

static void queue_clear(knd_comms* c, bool count_as_wiped) {
  if (count_as_wiped) c->stats.keys_wiped += c->q_count;
  wipe(c->q_mod, sizeof(c->q_mod));
  wipe(c->q_key, sizeof(c->q_key));
  c->q_head = 0;
  c->q_count = 0;
}

static bool link_ready(knd_comms* c, bool* usb) {
  if (c->mode == KND_MODE_USB) {
    *usb = true;
    return c->ops.usb_ready != NULL && c->ops.usb_ready(c->ops.ctx);
  }
  if (c->mode == KND_MODE_BLE) {
    *usb = false;
    return c->ops.ble_secure != NULL && c->ops.ble_secure(c->ops.ctx);
  }
  return false;
}

static void queue_run(knd_comms* c) {
  if (c->q_count == 0u) return;
  bool usb = false;
  if (!link_ready(c, &usb)) {
    if ((int32_t)(c->now_ms - c->q_deadline_ms) >= 0) {
      queue_clear(c, true); /* never typed over an unready or insecure link */
      led(c, KND_LED_ERROR);
    }
    return;
  }
  led(c, KND_LED_TYPING);
  while (c->q_count > 0u) {
    const uint16_t i = c->q_head;
    const int r = c->ops.hid_key(c->ops.ctx, usb, c->q_mod[i], c->q_key[i]);
    if (r == KND_BUSY) return; /* keep it for the next poll */
    c->q_mod[i] = 0u;
    c->q_key[i] = 0u;
    c->q_head = (uint16_t)((c->q_head + 1u) % KND_COMMS_QUEUE_KEYS);
    --c->q_count;
    if (r == KND_OK) {
      ++c->stats.keys_typed;
    } else {
      ++c->stats.keys_wiped; /* link dropped mid-way: wipe the rest */
      queue_clear(c, true);
      led(c, KND_LED_ERROR);
      return;
    }
  }
  led(c, KND_LED_CONNECTED);
}

/* The chosen output can't be used: no mode, so nothing waits for it and later
 * keys are refused, until the Vault picks a mode again. */
static void refuse_mode(knd_comms* c) {
  queue_clear(c, true);
  c->mode = KND_MODE_NONE;
  led(c, KND_LED_ERROR);
}

void knd_comms_ble_closed(knd_comms* c) {
  if (c->mode == KND_MODE_BLE) refuse_mode(c);
}

/* ------------------------------------------------------------------ dispatch */

static uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void dispatch(knd_comms* c) {
  const uint8_t* p = c->payload;
  const uint8_t n = c->len;
  switch (c->cmd) {
    case KND_CMD_PING:
      if (n != 4u) { ++c->stats.bad_length; return; }
      break;
    case KND_CMD_MODE_BLE:
      if (n != 1u || p[0] >= KND_BLE_SLOTS) { ++c->stats.bad_length; return; }
      if (c->mode != KND_MODE_BLE || c->slot != p[0]) queue_clear(c, true);
      c->mode = KND_MODE_BLE;
      c->slot = p[0];
      if (c->ops.ble_start != NULL && c->ops.ble_start(c->ops.ctx, p[0]) != KND_OK) {
        refuse_mode(c);
      } else {
        led(c, KND_LED_BLE_ADVERTISING);
      }
      break;
    case KND_CMD_MODE_USB:
      if (n != 0u) { ++c->stats.bad_length; return; }
      if (c->mode != KND_MODE_USB) queue_clear(c, true);
      c->mode = KND_MODE_USB;
      if (c->ops.usb_start != NULL && c->ops.usb_start(c->ops.ctx) != KND_OK) refuse_mode(c);
      break;
    case KND_CMD_PAIR: {
      int r = KND_OK;
      if (n != 7u || p[0] >= KND_BLE_SLOTS) { ++c->stats.bad_length; return; }
      for (int i = 1; i < 7; ++i) {
        if (p[i] < '0' || p[i] > '9') { ++c->stats.bad_length; return; }
      }
      char pk[6];
      memcpy(pk, p + 1, 6);
      queue_clear(c, true);
      c->mode = KND_MODE_BLE;
      c->slot = p[0];
      if (c->ops.ble_pair != NULL) r = c->ops.ble_pair(c->ops.ctx, p[0], pk);
      wipe(pk, sizeof(pk));
      if (r != KND_OK) {
        refuse_mode(c);
      } else {
        led(c, KND_LED_BLE_PAIRING);
      }
      break;
    }
    case KND_CMD_TYPE_HID: {
      if (n < 3u || p[0] == 0u || n != 1u + 2u * (unsigned)p[0]) { ++c->stats.bad_length; return; }
      if (c->mode == KND_MODE_NONE) {
        c->stats.keys_wiped += p[0]; /* no output chosen: refuse */
        led(c, KND_LED_ERROR);
        return;
      }
      if (p[0] > KND_COMMS_QUEUE_KEYS - c->q_count) {
        /* No room for the whole frame: drop all of it. A cut one would type
         * half a password. An entry always fits in one frame. */
        c->stats.keys_wiped += p[0];
        led(c, KND_LED_ERROR);
        break;
      }
      for (unsigned k = 0; k < p[0]; ++k) {
        const uint16_t i = (uint16_t)((c->q_head + c->q_count) % KND_COMMS_QUEUE_KEYS);
        c->q_mod[i] = p[1u + 2u * k];
        c->q_key[i] = p[2u + 2u * k];
        ++c->q_count;
      }
      c->q_deadline_ms = c->now_ms + KND_COMMS_HOLD_MS;
      break;
    }
    case KND_CMD_WIPE_BONDS:
      if (n != 4u || le32(p) != KND_WIPE_BONDS_MAGIC) { ++c->stats.bad_length; return; }
      queue_clear(c, true);
      c->mode = KND_MODE_NONE;
      if (c->ops.wipe_bonds != NULL && c->ops.wipe_bonds(c->ops.ctx) != KND_OK) {
        led(c, KND_LED_ERROR); /* a bond may still be stored */
      } else {
        led(c, KND_LED_OFF);
      }
      break;
    default:
      ++c->stats.bad_command;
      return;
  }
  ++c->stats.frames_ok;
}

/* ------------------------------------------------------------------ parser */

static void parse_byte(knd_comms* c, uint8_t b) {
  switch (c->state) {
    case ST_SYNC0:
      if (b == KND_UART_SYNC0) c->state = ST_SYNC1;
      break;
    case ST_SYNC1:
      c->state = b == KND_UART_SYNC1 ? ST_CMD : (b == KND_UART_SYNC0 ? ST_SYNC1 : ST_SYNC0);
      break;
    case ST_CMD:
      c->cmd = b;
      c->state = ST_LEN;
      break;
    case ST_LEN:
      if (b > KND_UART_MAX_PAYLOAD) {
        ++c->stats.bad_length;
        c->state = b == KND_UART_SYNC0 ? ST_SYNC1 : ST_SYNC0;
        break;
      }
      c->len = b;
      c->got = 0;
      c->state = b == 0u ? ST_CRC_LO : ST_PAYLOAD;
      break;
    case ST_PAYLOAD:
      c->payload[c->got++] = b;
      if (c->got == c->len) c->state = ST_CRC_LO;
      break;
    case ST_CRC_LO:
      c->crc_lo = b;
      c->state = ST_CRC_HI;
      break;
    case ST_CRC_HI: {
      uint16_t crc = crc16_update(crc16_update(0xFFFFu, c->cmd), c->len);
      for (uint8_t i = 0; i < c->len; ++i) crc = crc16_update(crc, c->payload[i]);
      if (crc == (uint16_t)((uint32_t)c->crc_lo | ((uint32_t)b << 8u))) {
        dispatch(c);
      } else {
        ++c->stats.crc_errors;
        led(c, KND_LED_ERROR);
      }
      wipe(c->payload, c->len);
      c->state = ST_SYNC0;
      break;
    }
    default:
      c->state = ST_SYNC0;
      break;
  }
}

void knd_comms_poll(knd_comms* c, uint32_t now_ms) {
  c->now_ms = now_ms;
  if (c->overflow) {
    /* Bytes were lost: the frame in progress is incomplete. Its CRC would
     * catch it, but drop it now so nothing waits on missing bytes. */
    c->overflow = false;
    ++c->stats.ring_overflows;
    wipe(c->payload, sizeof(c->payload));
    c->state = ST_SYNC0;
  }
  while (c->tail != c->head) {
    const uint16_t t = c->tail;
    const uint8_t b = c->ring[t];
    c->ring[t] = 0u; /* keystroke bytes don't linger in the ring */
    c->tail = (uint16_t)((t + 1u) % KND_COMMS_RING_BYTES);
    parse_byte(c, b);
  }
  queue_run(c);
}
