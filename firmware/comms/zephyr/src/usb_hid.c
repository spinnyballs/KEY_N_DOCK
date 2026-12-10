/* USB HID boot keyboard (legacy Zephyr USB device stack). Only reachable when
 * the Vault drives USB_EN (TS3USB221 switch), invariant 3. Draft for Phase B. */
#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/usb/class/usb_hid.h>
#include <zephyr/usb/usb_device.h>

#include "glue.h"

static const uint8_t report_desc[] = HID_KEYBOARD_REPORT_DESC();
static const struct device* hid_dev;
static volatile bool configured;
static volatile bool ep_busy;

static void status_cb(enum usb_dc_status_code status, const uint8_t* param) {
  ARG_UNUSED(param);
  if (status == USB_DC_CONFIGURED) configured = true;
  if (status == USB_DC_DISCONNECTED || status == USB_DC_RESET || status == USB_DC_SUSPEND) configured = false;
}

static void in_ready(const struct device* dev) {
  ARG_UNUSED(dev);
  ep_busy = false;
}
static const struct hid_ops ops = {.int_in_ready = in_ready};

int knd_usb_init(void) {
  hid_dev = device_get_binding("HID_0");
  if (hid_dev == NULL) return -ENODEV;
  usb_hid_register_device(hid_dev, report_desc, sizeof(report_desc), &ops);
  return usb_hid_init(hid_dev);
}

int knd_usb_start(void) { return usb_enable(status_cb); }

bool knd_usb_ready(void) { return configured; }

int knd_usb_send(const uint8_t report[KND_HID_REPORT_BYTES]) {
  if (!configured) return -ENOTCONN;
  if (ep_busy) return -EAGAIN;
  ep_busy = true;
  const int e = hid_int_ep_write(hid_dev, report, KND_HID_REPORT_BYTES, NULL);
  if (e != 0) ep_busy = false;
  return e;
}
