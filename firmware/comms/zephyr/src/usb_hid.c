/* USB HID boot keyboard on Zephyr's USB device stack (device_next). Only
 * reachable when the Vault drives USB_EN (TS3USB221 switch), invariant 3.
 * The HID interface is the zephyr,hid-device node in app.overlay. */
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/usb/class/usbd_hid.h>
#include <zephyr/usb/usbd.h>

#include "glue.h"

/* Zephyr's test VID/PID. They are only for development: a real VID/PID is
 * needed before any product ships (tracked in docs/agent_handoff.md). */
#define KND_USB_VID 0x2FE3
#define KND_USB_PID 0x0100

USBD_DEVICE_DEFINE(knd_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)), KND_USB_VID, KND_USB_PID);
USBD_DESC_LANG_DEFINE(knd_lang);
USBD_DESC_MANUFACTURER_DEFINE(knd_mfr, "KEY_N_DOCK");
USBD_DESC_PRODUCT_DEFINE(knd_product, "KEY_N_DOCK Keyboard");
USBD_DESC_CONFIG_DEFINE(knd_fs_cfg_desc, "FS Configuration");
/* Bus powered from the host, 100 mA. */
USBD_CONFIGURATION_DEFINE(knd_fs_config, 0, 50, &knd_fs_cfg_desc);

static const uint8_t report_desc[] = HID_KEYBOARD_REPORT_DESC();
static const struct device* const hid_dev = DEVICE_DT_GET(DT_NODELABEL(knd_hid));
static uint8_t tx_report[KND_HID_REPORT_BYTES]; /* held until input_report_done */
static volatile bool ready;
static volatile bool busy;

static void iface_ready(const struct device* dev, const bool r) {
  ARG_UNUSED(dev);
  ready = r;
  if (!r) busy = false;
}
static void report_done(const struct device* dev, const uint8_t* const report) {
  ARG_UNUSED(dev);
  ARG_UNUSED(report);
  memset(tx_report, 0, sizeof(tx_report));
  busy = false;
}
/* The host may ask for the input report: always answer "no keys down". */
static int get_report(const struct device* dev, const uint8_t type, const uint8_t id, const uint16_t len,
                      uint8_t* const buf) {
  ARG_UNUSED(dev);
  ARG_UNUSED(id);
  if (type != HID_REPORT_TYPE_INPUT || len < KND_HID_REPORT_BYTES) return -ENOTSUP;
  memset(buf, 0, KND_HID_REPORT_BYTES);
  return KND_HID_REPORT_BYTES;
}
/* LED output reports (Caps Lock etc.) are accepted and ignored. */
static int set_report(const struct device* dev, const uint8_t type, const uint8_t id, const uint16_t len,
                      const uint8_t* const buf) {
  ARG_UNUSED(dev); ARG_UNUSED(id); ARG_UNUSED(len); ARG_UNUSED(buf);
  return type == HID_REPORT_TYPE_OUTPUT ? 0 : -ENOTSUP;
}

static const struct hid_device_ops ops = {
    .iface_ready = iface_ready,
    .get_report = get_report,
    .set_report = set_report,
    .input_report_done = report_done,
};

int knd_usb_init(void) {
  if (!device_is_ready(hid_dev)) return -ENODEV;
  int e = hid_device_register(hid_dev, report_desc, sizeof(report_desc), &ops);
  if (e == 0) e = usbd_add_descriptor(&knd_usbd, &knd_lang);
  if (e == 0) e = usbd_add_descriptor(&knd_usbd, &knd_mfr);
  if (e == 0) e = usbd_add_descriptor(&knd_usbd, &knd_product);
  if (e == 0) e = usbd_add_configuration(&knd_usbd, USBD_SPEED_FS, &knd_fs_config);
  if (e == 0) e = usbd_register_all_classes(&knd_usbd, USBD_SPEED_FS, 1, NULL);
  if (e == 0) usbd_device_set_code_triple(&knd_usbd, USBD_SPEED_FS, 0, 0, 0);
  if (e == 0) e = usbd_init(&knd_usbd);
  return e;
}

int knd_usb_start(void) { return usbd_enable(&knd_usbd); }

bool knd_usb_ready(void) { return ready; }

int knd_usb_send(const uint8_t report[KND_HID_REPORT_BYTES]) {
  if (!ready) return -ENOTCONN;
  if (busy) return -EAGAIN;
  busy = true;
  memcpy(tx_report, report, sizeof(tx_report));
  const int e = hid_device_submit_report(hid_dev, sizeof(tx_report), tx_report);
  if (e != 0) {
    memset(tx_report, 0, sizeof(tx_report));
    busy = false;
  }
  return e;
}
