/*
 * nRF52840 Comms core: the receive side of the 1-way Vault -> Comms UART
 * (docs/protocols.md §2) and the command dispatcher. Plain C11, no Zephyr
 * types, so it builds and is tested on a PC. The Zephyr glue in ../zephyr
 * fills in knd_comms_ops with the real BLE / USB / LED calls.
 *
 * The Comms MCU is untrusted (invariant 1): it never sees the vault, only
 * keystrokes for one injection at a time. Rules kept here:
 *  - TYPE_HID is typed only over USB once enumerated, or over a BLE link that
 *    is LESC Level 4 encrypted. Keystrokes that arrive before the link is
 *    ready wait in RAM for at most KND_COMMS_HOLD_MS, then are wiped untyped.
 *  - Every keystroke byte is zeroed as soon as it was used: the UART ring
 *    slot when parsed, the frame buffer after dispatch, the queue entry after
 *    it was handed to the HID report.
 *  - Nothing is ever logged (no printk of payloads).
 *  - There is no reply path: errors only show on the LED.
 */
#ifndef KND_COMMS_CORE_H
#define KND_COMMS_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Wire contract (must match firmware/shared/include/knd/protocols.hpp). */
#define KND_UART_SYNC0 0xA5u
#define KND_UART_SYNC1 0x5Au
#define KND_UART_MAX_PAYLOAD 240u
#define KND_WIPE_BONDS_MAGIC 0xDEADBEEFu
#define KND_CMD_PING 0x01u
#define KND_CMD_MODE_BLE 0x10u
#define KND_CMD_MODE_USB 0x11u
#define KND_CMD_PAIR 0x12u
#define KND_CMD_TYPE_HID 0x20u
#define KND_CMD_WIPE_BONDS 0x30u
#define KND_BLE_SLOTS 4u

#define KND_COMMS_RING_BYTES 512u   /* UART RX ring (protocols.md §2.1 pacing) */
#define KND_COMMS_QUEUE_KEYS 256u   /* keystrokes waiting for the link */
#define KND_COMMS_HOLD_MS 8000u     /* how long they may wait */

uint16_t knd_crc16_ccitt(const uint8_t* data, size_t len);

typedef enum {
  KND_LED_OFF = 0,
  KND_LED_BLE_ADVERTISING,
  KND_LED_BLE_PAIRING,
  KND_LED_CONNECTED,
  KND_LED_TYPING,
  KND_LED_ERROR, /* dropped frame / keys wiped untyped / refused command / no bond / pairing failed */
} knd_led_t;

/* Return codes of the glue functions. */
#define KND_OK 0
#define KND_BUSY 1 /* try again on the next poll (e.g. BLE notification queue full) */
#define KND_ERR (-1)

typedef struct {
  void* ctx;
  /* Link state, polled before every keystroke. */
  bool (*usb_ready)(void* ctx);  /* USB HID configured by the host */
  bool (*ble_secure)(void* ctx); /* connected AND LESC L4 (authenticated, encrypted) */
  /* Actions. Anything but KND_OK: no mode is active, keys are refused and
   * the LED shows the error. */
  int (*ble_start)(void* ctx, uint8_t slot); /* let the slot's bonded host connect; none = KND_ERR */
  int (*ble_pair)(void* ctx, uint8_t slot, const char passkey[6]);
  int (*usb_start)(void* ctx);
  /* One key: press report then release report. KND_BUSY = not sent, retry. */
  int (*hid_key)(void* ctx, bool usb, uint8_t modifier, uint8_t keycode);
  int (*wipe_bonds)(void* ctx);
  void (*led)(void* ctx, knd_led_t state);
} knd_comms_ops;

typedef enum { KND_MODE_NONE = 0, KND_MODE_BLE, KND_MODE_USB } knd_mode_t;

typedef struct {
  uint32_t frames_ok;
  uint32_t crc_errors;
  uint32_t bad_length; /* LEN > 240 or wrong for the command */
  uint32_t bad_command;
  uint32_t ring_overflows;
  uint32_t keys_typed;
  uint32_t keys_wiped; /* expired or refused, never typed */
} knd_comms_stats;

typedef struct {
  /* UART RX ring: ISR writes head, main loop reads tail. */
  volatile uint8_t ring[KND_COMMS_RING_BYTES];
  volatile uint16_t head;
  volatile uint16_t tail;
  volatile bool overflow;

  /* parser */
  uint8_t state;
  uint8_t cmd;
  uint8_t len;
  uint8_t got;
  uint8_t crc_lo;
  uint8_t payload[KND_UART_MAX_PAYLOAD];

  /* dispatcher */
  knd_comms_ops ops;
  knd_mode_t mode;
  uint8_t slot;
  uint8_t q_mod[KND_COMMS_QUEUE_KEYS];
  uint8_t q_key[KND_COMMS_QUEUE_KEYS];
  uint16_t q_head;
  uint16_t q_count;
  uint32_t q_deadline_ms;
  uint32_t now_ms;
  knd_comms_stats stats;
} knd_comms;

void knd_comms_init(knd_comms* c, const knd_comms_ops* ops);
/* From the UART RX interrupt. Never blocks; a full ring drops the byte and
 * the parser resynchronises at the next frame. */
void knd_comms_rx_isr(knd_comms* c, uint8_t byte);
/* From the main loop / work queue: parses what arrived, dispatches frames,
 * and types queued keys while the link allows it. */
void knd_comms_poll(knd_comms* c, uint32_t now_ms);
/* From the main loop: the Bluetooth glue gave up on its own (pairing failed or
 * its window ran out). Waiting keys are wiped, further ones refused. */
void knd_comms_ble_closed(knd_comms* c);
/* Keys still waiting (tests, LED). */
static inline size_t knd_comms_pending(const knd_comms* c) { return c->q_count; }

#ifdef __cplusplus
}
#endif

#endif /* KND_COMMS_CORE_H */
