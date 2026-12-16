#include "tap.h"

#include "freertos/FreeRTOS.h"
#include "nimble/hci_common.h"
#include "nimble/nimble_npl.h"
#include "nimble/nimble_port.h"

#include "hci_ledger.h"

int __real_ble_transport_to_hs_evt_impl(void *buf);
int __real_ble_transport_to_hs_acl_impl(struct os_mbuf *om);
int __real_ble_transport_to_ll_acl_impl(struct os_mbuf *om);

/* 收方向在控制器的任务里跑，先记在这里，转到主机任务再处理。
 * 用累加而不是排队：主机任务可能正等着控制器回命令，这边要是因为队列满而阻塞，两头就互相等死了。 */
static struct { uint16_t handle, packets; bool pairing; } s_acc[4];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static struct ble_npl_event s_ev;

#define N_ACC ((int)(sizeof(s_acc) / sizeof(s_acc[0])))

static void note(uint16_t handle, uint16_t packets, bool pairing)
{
    handle &= 0x0FFF;
    portENTER_CRITICAL(&s_mux);
    int at = -1;
    for (int i = 0; i < N_ACC; i++) {
        const bool idle = s_acc[i].packets == 0 && !s_acc[i].pairing;
        if (!idle && s_acc[i].handle == handle) {
            at = i;
            break;
        }
        if (idle && at < 0) {
            at = i;
        }
    }
    if (at >= 0) {      /* 同时最多两条连接，四个位置一定够 */
        s_acc[at].handle = handle;
        s_acc[at].packets = (uint16_t)(s_acc[at].packets + packets);
        s_acc[at].pairing |= pairing;
    }
    portEXIT_CRITICAL(&s_mux);
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_ev);
}

static void on_ev(struct ble_npl_event *ev)
{
    for (int i = 0; i < N_ACC; i++) {
        portENTER_CRITICAL(&s_mux);
        const uint16_t handle = s_acc[i].handle, packets = s_acc[i].packets;
        const bool pairing = s_acc[i].pairing;
        s_acc[i].packets = 0;
        s_acc[i].pairing = false;
        portEXIT_CRITICAL(&s_mux);
        if (pairing) {
            ble_tap_pairing(handle);
        }
        if (packets) {
            ble_tap_completed(handle, packets);
        }
    }
}

void tap_init(void)
{
    ble_npl_event_init(&s_ev, on_ev, NULL);
}

int __wrap_ble_transport_to_hs_evt_impl(void *buf)
{
    const struct ble_hci_ev *ev = buf;
    if (ev->opcode == BLE_HCI_EVCODE_NUM_COMP_PKTS) {
        const struct ble_hci_ev_num_comp_pkts *c = (const void *)ev->data;
        for (int i = 0; i < c->count; i++) {
            note(c->completed[i].handle, c->completed[i].packets, false);
        }
    }
    return __real_ble_transport_to_hs_evt_impl(buf);
}

int __wrap_ble_transport_to_hs_acl_impl(struct os_mbuf *om)
{
    uint8_t p[9];
    if (os_mbuf_copydata(om, 0, sizeof(p), p) == 0 && hci_is_pairing_request(p, sizeof(p))) {
        note((uint16_t)(p[0] | p[1] << 8), 0, true);
    }
    return __real_ble_transport_to_hs_acl_impl(om);
}

int __wrap_ble_transport_to_ll_acl_impl(struct os_mbuf *om)
{
    uint8_t p[LEDGER_PEEK];
    const size_t len = OS_MBUF_PKTLEN(om);
    const size_t have = len < sizeof(p) ? len : sizeof(p);
    os_mbuf_copydata(om, 0, (int)have, p);
    ble_tap_sent((uint16_t)(p[0] | p[1] << 8) & 0x0FFF, p, have, len);
    return __real_ble_transport_to_ll_acl_impl(om);
}
