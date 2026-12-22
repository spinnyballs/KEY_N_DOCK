/* Zephyr glue between the portable Comms core and the BLE / USB stacks.
 * Builds on nRF Connect SDK v3.4.3. */
#ifndef KND_COMMS_GLUE_H
#define KND_COMMS_GLUE_H

#include <stdbool.h>
#include <stdint.h>

#include "knd_comms/ble_policy.h"
#include "knd_comms/comms_core.h"

/* Standard 8-byte boot keyboard report: modifier, reserved, 6 keys. */
#define KND_HID_REPORT_BYTES 8

/* All knd_ble_* calls come from the main loop. */
int knd_ble_init(void);
int knd_ble_start(uint8_t slot);                       /* hidden, for slot's bonded host; none = -ENOENT */
int knd_ble_pair(uint8_t slot, const char passkey[6]); /* forget slot's bond, open the pairing window */
void knd_ble_stop(void);                               /* nothing on the air, no link */
knd_ble_event_t knd_ble_poll(void);                    /* every loop: time limits, advertise again, LED news */
bool knd_ble_secure(void);                             /* the slot's host, BT_SECURITY_L4, listening for keys */
int knd_ble_send(const uint8_t report[KND_HID_REPORT_BYTES]); /* 0, -EAGAIN (busy), <0 error */
int knd_ble_wipe_bonds(void);

int knd_usb_init(void);
int knd_usb_start(void);
bool knd_usb_ready(void);
int knd_usb_send(const uint8_t report[KND_HID_REPORT_BYTES]);

/* lockdown.c */
int knd_lock_flash(void); /* code read-only until the next power-up; !=0 = don't start the radios */
#if defined(CONFIG_KND_RELEASE)
int knd_lock_debug(void); /* close the debug port until a full erase; the first time it resets the chip */
#endif
#if defined(CONFIG_KND_FLASH_TEST)
void knd_flash_test(void); /* bring-up: tries to break knd_lock_flash; may stop the chip */
#endif

#endif
