/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * Layer report: the active keymap layers, readable and notified over a
 * vendor GATT service, so a host can show which layer is on.
 *
 * Value (little-endian, 6 bytes):
 *   u8  version   always 1
 *   u8  highest   the highest active layer id (what the keymap resolves first)
 *   u32 state     bitmask of active layer ids, bit 0 = default layer
 *
 * Runs where the keymap lives: a non-split board or a split central.
 * Encrypted links only, like the HID service.
 */

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>

#define LAYER_REPORT_VERSION 1

// 14c6db26-7c18-4f58-9f87-12d859a761bd
#define LAYER_REPORT_SERVICE_UUID                                                                  \
    BT_UUID_128_ENCODE(0x14c6db26, 0x7c18, 0x4f58, 0x9f87, 0x12d859a761bd)
// e7112718-45d4-41ab-9e89-d4ae696da89e
#define LAYER_REPORT_CHAR_UUID                                                                     \
    BT_UUID_128_ENCODE(0xe7112718, 0x45d4, 0x41ab, 0x9e89, 0xd4ae696da89e)

static struct bt_uuid_128 service_uuid = BT_UUID_INIT_128(LAYER_REPORT_SERVICE_UUID);
static struct bt_uuid_128 char_uuid = BT_UUID_INIT_128(LAYER_REPORT_CHAR_UUID);

struct layer_report {
    uint8_t version;
    uint8_t highest;
    uint32_t state;
} __packed;

// Current layer state as the wire value.
static struct layer_report current_report(void) {
    zmk_keymap_layers_state_t state = zmk_keymap_layer_state();
    // The default layer is always on, even when its bit is clear.
    uint8_t highest = state ? 31 - __builtin_clz(state) : 0;

    return (struct layer_report){
        .version = LAYER_REPORT_VERSION,
        .highest = highest,
        .state = sys_cpu_to_le32(state),
    };
}

static ssize_t read_layers(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                           uint16_t len, uint16_t offset) {
    struct layer_report report = current_report();
    return bt_gatt_attr_read(conn, attr, buf, len, offset, &report, sizeof(report));
}

static void layers_ccc_changed(const struct bt_gatt_attr *attr, uint16_t value) {
    LOG_DBG("Layer report notifications %s", value == BT_GATT_CCC_NOTIFY ? "on" : "off");
}

BT_GATT_SERVICE_DEFINE(layer_report_svc, BT_GATT_PRIMARY_SERVICE(&service_uuid),
                       BT_GATT_CHARACTERISTIC(&char_uuid.uuid,
                                              BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY,
                                              BT_GATT_PERM_READ_ENCRYPT, read_layers, NULL, NULL),
                       BT_GATT_CCC(layers_ccc_changed,
                                   BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT),
                       BT_GATT_CUD("Active layers", BT_GATT_PERM_READ));

// Index of the characteristic value attribute in layer_report_svc.attrs.
#define LAYER_REPORT_VALUE_ATTR 2

// Notify subscribed hosts on every layer change.
static int layer_report_listener(const zmk_event_t *eh) {
    struct layer_report report = current_report();

    int rc = bt_gatt_notify(NULL, &layer_report_svc.attrs[LAYER_REPORT_VALUE_ATTR], &report,
                            sizeof(report));
    if (rc < 0 && rc != -ENOTCONN) {
        LOG_WRN("Failed to notify layer report: %d", rc);
    }

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(layer_report, layer_report_listener);
ZMK_SUBSCRIPTION(layer_report, zmk_layer_state_changed);
