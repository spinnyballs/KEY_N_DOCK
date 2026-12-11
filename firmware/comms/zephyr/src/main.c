/* KEY_N_DOCK Comms (nRF52840) main: UART RX ISR -> ring, a 1 ms loop runs
 * the portable core (../../src/comms_core.c), LED on P0.13.
 *
 * Power: the whole chip is unpowered (COMMS_3V3 = 0 V) except while the
 * Vault drives COMMS_EN, so there is no sleep logic here; every power-up
 * starts clean, and nothing survives except the BLE bonds in settings.
 *
 * Builds on nRF Connect SDK v3.4.3; not yet run on hardware. */
#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>

#include "glue.h"

static knd_comms core;
static const struct device* const vault_uart = DEVICE_DT_GET(DT_CHOSEN(knd_vault_uart));
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

static void uart_isr(const struct device* dev, void* user_data) {
  ARG_UNUSED(user_data);
  uint8_t buf[16];
  while (uart_irq_update(dev) && uart_irq_rx_ready(dev)) {
    const int n = uart_fifo_read(dev, buf, sizeof(buf));
    for (int i = 0; i < n; ++i) knd_comms_rx_isr(&core, buf[i]);
    memset(buf, 0, sizeof(buf));
  }
}

/* ---- knd_comms_ops ---- */

static bool op_usb_ready(void* ctx) { ARG_UNUSED(ctx); return knd_usb_ready(); }
static bool op_ble_secure(void* ctx) { ARG_UNUSED(ctx); return knd_ble_secure(); }
static int op_ble_start(void* ctx, uint8_t slot) { ARG_UNUSED(ctx); return knd_ble_start(slot) == 0 ? KND_OK : KND_ERR; }
static int op_ble_pair(void* ctx, uint8_t slot, const char pk[6]) {
  ARG_UNUSED(ctx);
  return knd_ble_pair(slot, pk) == 0 ? KND_OK : KND_ERR;
}
static int op_usb_start(void* ctx) { ARG_UNUSED(ctx); return knd_usb_start() == 0 ? KND_OK : KND_ERR; }

/* Press report, then release report. If the press went out but the release
 * is busy, keep retrying the release here (a stuck key would repeat). */
static int op_hid_key(void* ctx, bool usb, uint8_t mod, uint8_t key) {
  ARG_UNUSED(ctx);
  uint8_t r[KND_HID_REPORT_BYTES] = {mod, 0, key, 0, 0, 0, 0, 0};
  int e = usb ? knd_usb_send(r) : knd_ble_send(r);
  memset(r, 0, sizeof(r));
  if (e == -EAGAIN) return KND_BUSY;
  if (e != 0) return KND_ERR;
  for (int tries = 0; tries < 200; ++tries) {
    e = usb ? knd_usb_send(r) : knd_ble_send(r);
    if (e != -EAGAIN) break;
    k_msleep(1);
  }
  return e == 0 ? KND_OK : KND_ERR;
}

static int op_wipe(void* ctx) { ARG_UNUSED(ctx); return knd_ble_wipe_bonds() == 0 ? KND_OK : KND_ERR; }

static void op_led(void* ctx, knd_led_t s) {
  ARG_UNUSED(ctx);
  /* Simple: on while connected or typing; blink patterns are left to bring-up. */
  gpio_pin_set_dt(&led, s == KND_LED_CONNECTED || s == KND_LED_TYPING || s == KND_LED_BLE_PAIRING);
}

int main(void) {
  if (!device_is_ready(vault_uart) || !gpio_is_ready_dt(&led)) return 0;
  gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);

  const knd_comms_ops ops = {
      .ctx = NULL,
      .usb_ready = op_usb_ready,
      .ble_secure = op_ble_secure,
      .ble_start = op_ble_start,
      .ble_pair = op_ble_pair,
      .usb_start = op_usb_start,
      .hid_key = op_hid_key,
      .wipe_bonds = op_wipe,
      .led = op_led,
  };
  knd_comms_init(&core, &ops);
  (void)knd_ble_init();
  (void)knd_usb_init();

  uart_irq_callback_user_data_set(vault_uart, uart_isr, NULL);
  uart_irq_rx_enable(vault_uart);

  for (;;) {
    knd_comms_poll(&core, k_uptime_get_32());
    k_msleep(1);
  }
  return 0;
}
