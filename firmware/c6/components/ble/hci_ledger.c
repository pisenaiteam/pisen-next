#include "hci_ledger.h"

#define PB(p)          (((p)[1] >> 4) & 3)
#define PB_CONTINUE    1
#define CID_ATT        0x0004
#define CID_SMP        0x0006
#define ATT_NOTIFY     0x1B
#define SMP_PAIR_REQ   0x01

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static void frame_end(hci_ledger_t *l)
{
    if (l->n < LEDGER_FRAMES) {
        l->end[(l->head + l->n) % LEDGER_FRAMES] = l->sent;
        l->n++;
    }
    l->ours = false;
}

void ledger_tx(hci_ledger_t *l, const uint8_t *p, size_t have, size_t pkt_len,
               const uint16_t *val, unsigned nval)
{
    if (PB(p) != PB_CONTINUE) {
        if (l->ours) {
            frame_end(l);       /* 上一条没发完整主机就放弃了：按到此为止算，免得格子永远还不回去 */
        }
        l->left = have >= 8 ? (uint16_t)(le16(p + 4) + 4) : 0;
        if (have >= LEDGER_PEEK && le16(p + 6) == CID_ATT && p[8] == ATT_NOTIFY) {
            for (unsigned i = 0; i < nval; i++) {
                l->ours |= val[i] == le16(p + 9);
            }
        }
    }
    l->sent++;
    const size_t payload = pkt_len - 4;
    l->left = payload >= l->left ? 0 : (uint16_t)(l->left - payload);
    if (l->left == 0 && l->ours) {
        frame_end(l);
    }
}

unsigned ledger_completed(hci_ledger_t *l, unsigned pkts)
{
    unsigned frames = 0;
    l->done += pkts;
    while (l->n > 0 && (int32_t)(l->done - l->end[l->head]) >= 0) {
        l->head = (uint8_t)((l->head + 1) % LEDGER_FRAMES);
        l->n--;
        frames++;
    }
    return frames;
}

bool hci_is_pairing_request(const uint8_t *p, size_t have)
{
    return have >= 9 && PB(p) != PB_CONTINUE && le16(p + 6) == CID_SMP && p[8] == SMP_PAIR_REQ;
}
