#include "gatt.h"

#include "services/bas/ble_svc_bas.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "pn_uuid.h"

uint16_t gatt_val[GATT_NOTIFIERS];

static const uint8_t k_chan[GATT_NOTIFIERS] = {
    [GATT_BIND_EVT] = PN_CHAN_BIND_EVT,
    [GATT_BIND_STATE] = PN_CHAN_BIND_STATE,
    [GATT_CTL_TX] = PN_CHAN_CTL_TX,
    [GATT_BULK_TX] = PN_CHAN_BULK_TX,
};

static int on_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    const uint8_t chan = (uint8_t)(uintptr_t)arg;
    switch (ctxt->op) {
    case BLE_GATT_ACCESS_OP_READ_CHR:
        return ble_on_read(conn, chan, ctxt->offset, ctxt->om);
    case BLE_GATT_ACCESS_OP_WRITE_CHR:
        return ble_on_write(conn, chan, ctxt->om);      /* 长写由协议栈拼好了才来 */
    default:
        return BLE_ATT_ERR_UNLIKELY;
    }
}

#define CHR(uuid_, chan_, ...) \
    { .uuid = BLE_UUID128_DECLARE(uuid_), .access_cb = on_access, .arg = (void *)(uintptr_t)(chan_), __VA_ARGS__ }

/* 写入要加密且比对过数字；通知的加密要求落在「订阅」那一步（写 CCCD） */
#define F_WR_AUTH   (BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN)
#define F_NTF_AUTH  (BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC | BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN)

static const struct ble_gatt_svc_def k_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID128_DECLARE(PN_UUID_BIND(PN_UUID_BIND_SVC)),
        .characteristics = (const struct ble_gatt_chr_def[]) {
            CHR(PN_UUID_BIND(PN_UUID_DEV_INFO), PN_CHAN_DEV_INFO,
                .flags = BLE_GATT_CHR_F_READ),
            CHR(PN_UUID_BIND(PN_UUID_SIGNED_CMD), PN_CHAN_SIGNED_CMD,
                .flags = BLE_GATT_CHR_F_WRITE),
            CHR(PN_UUID_BIND(PN_UUID_BIND_REQ), PN_CHAN_BIND_REQ,
                .flags = BLE_GATT_CHR_F_WRITE | F_WR_AUTH),
            CHR(PN_UUID_BIND(PN_UUID_BIND_EVT), PN_CHAN_BIND_EVT,
                .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &gatt_val[GATT_BIND_EVT]),
            CHR(PN_UUID_BIND(PN_UUID_BIND_STATE), PN_CHAN_BIND_STATE,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC |
                         BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC,
                .val_handle = &gatt_val[GATT_BIND_STATE]),
            { 0 },
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID128_DECLARE(PN_UUID_DATA(PN_UUID_DATA_SVC)),
        .characteristics = (const struct ble_gatt_chr_def[]) {
            CHR(PN_UUID_DATA(PN_UUID_CTL_RX), PN_CHAN_CTL_RX,
                .flags = BLE_GATT_CHR_F_WRITE | F_WR_AUTH),
            CHR(PN_UUID_DATA(PN_UUID_CTL_TX), PN_CHAN_CTL_TX,
                .flags = F_NTF_AUTH, .val_handle = &gatt_val[GATT_CTL_TX]),
            CHR(PN_UUID_DATA(PN_UUID_BULK_RX), PN_CHAN_BULK_RX,
                .flags = BLE_GATT_CHR_F_WRITE_NO_RSP | F_WR_AUTH),
            CHR(PN_UUID_DATA(PN_UUID_BULK_TX), PN_CHAN_BULK_TX,
                .flags = F_NTF_AUTH, .val_handle = &gatt_val[GATT_BULK_TX]),
            { 0 },
        },
    },
    { 0 },
};

void gatt_register(void)
{
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_bas_init();
    ESP_ERROR_CHECK(ble_gatts_count_cfg(k_svcs));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(k_svcs));
}

int gatt_notifier(uint8_t chan)
{
    for (int i = 0; i < GATT_NOTIFIERS; i++) {
        if (k_chan[i] == chan) {
            return i;
        }
    }
    return -1;
}

uint8_t gatt_notifier_chan(int i)
{
    return k_chan[i];
}
