/* Zephyr glue between the portable Comms core and the BLE / USB stacks.
 * Draft for Phase B (nRF Connect SDK); not compiled in the cloud container. */
#ifndef KND_COMMS_GLUE_H
#define KND_COMMS_GLUE_H

#include <stdbool.h>
#include <stdint.h>

#include "knd_comms/comms_core.h"

/* Standard 8-byte boot keyboard report: modifier, reserved, 6 keys. */
#define KND_HID_REPORT_BYTES 8

int knd_ble_init(void);
int knd_ble_start(uint8_t slot);                       /* reconnect / advertise as identity `slot` */
int knd_ble_pair(uint8_t slot, const char passkey[6]); /* forget slot's bond, advertise for a new one */
bool knd_ble_secure(void);                             /* connected and BT_SECURITY_L4 */
int knd_ble_send(const uint8_t report[KND_HID_REPORT_BYTES]); /* 0, -EAGAIN (busy), <0 error */
int knd_ble_wipe_bonds(void);

int knd_usb_init(void);
int knd_usb_start(void);
bool knd_usb_ready(void);
int knd_usb_send(const uint8_t report[KND_HID_REPORT_BYTES]);

#endif
