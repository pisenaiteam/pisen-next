/* 发送格，以及从 HCI 包推出「空口真的发完了几帧」 */
#include "pn_test.h"
#include "hci_ledger.h"
#include "txq.h"

typedef struct { txq_node_t n; int id; } item_t;
static item_t s_items[64];
static int s_dropped;

static item_t *item(int id)
{
    s_items[id].id = id;
    return &s_items[id];
}
static int peek_id(const txq_t *q)
{
    const txq_node_t *n = txq_peek(q);
    return n ? ((const item_t *)n)->id : -1;
}
static void drop(txq_node_t *n) { s_dropped++; }

PN_TEST(slots_are_the_only_limit)
{
    txq_t q = { 0 };
    for (int i = 0; i < TXQ_SLOTS; i++) {
        CHECK(txq_put(&q, &item(i)->n, i & 1));
    }
    CHECK(!txq_put(&q, &item(40)->n, false));
    txq_pop(&q, true);
    CHECK(!txq_put(&q, &item(40)->n, false));       /* 交给协议栈不等于发完，格子还占着 */
    CHECK_INT(txq_done(&q, 1), 1);
    CHECK(txq_put(&q, &item(40)->n, false));
}

PN_TEST(control_before_bulk_and_fifo_within)
{
    txq_t q = { 0 };
    txq_put(&q, &item(1)->n, true);
    txq_put(&q, &item(2)->n, true);
    txq_put(&q, &item(3)->n, false);
    txq_put(&q, &item(4)->n, false);
    static const int want[] = { 3, 4, 1, 2 };
    for (int i = 0; i < 4; i++) {
        CHECK_INT(peek_id(&q), want[i]);
        txq_pop(&q, true);
    }
    CHECK_INT(peek_id(&q), -1);
}

PN_TEST(window_holds_back_until_done)
{
    txq_t q = { 0 };
    for (int i = 0; i < TXQ_WINDOW + 2; i++) {
        txq_put(&q, &item(i)->n, false);
    }
    for (int i = 0; i < TXQ_WINDOW; i++) {
        CHECK_INT(peek_id(&q), i);
        txq_pop(&q, true);
    }
    CHECK_INT(peek_id(&q), -1);
    CHECK_INT(txq_done(&q, 2), 2);
    CHECK_INT(peek_id(&q), TXQ_WINDOW);
}

PN_TEST(out_of_memory_keeps_it_queued)
{
    txq_t q = { 0 };
    txq_put(&q, &item(7)->n, false);
    /* 协议栈说没内存：不 pop，下次看到的还是它 */
    CHECK_INT(peek_id(&q), 7);
    CHECK_INT(peek_id(&q), 7);
    CHECK_INT(q.queued, 1);
}

PN_TEST(reset_counts_queued_and_inflight)
{
    txq_t q = { 0 };
    s_dropped = 0;
    for (int i = 0; i < 5; i++) {
        txq_put(&q, &item(i)->n, i > 2);
    }
    txq_pop(&q, true);
    txq_pop(&q, true);
    CHECK_INT(txq_reset(&q, drop), 5);
    CHECK_INT(s_dropped, 3);                        /* 在途的两条已经归协议栈 */
    CHECK_INT(txq_done(&q, 2), 0);                  /* 旧帧迟到的完成不能多还格 */
    CHECK_INT(peek_id(&q), -1);
    for (int i = 0; i < TXQ_SLOTS; i++) {
        CHECK(txq_put(&q, &item(i)->n, false));
    }
}

/* ---------------- HCI 账 ---------------- */

#define VAL 0x0021
static const uint16_t k_val[] = { 0x0010, VAL };

/* 按控制器一包 251 字节切开一条 ATT 包，交给账本；返回切了几包 */
static unsigned tx_pdu(hci_ledger_t *l, uint16_t cid, uint8_t op, uint16_t handle, size_t att_len)
{
    uint8_t pdu[1200] = { 0 };
    pdu[0] = (uint8_t)att_len; pdu[1] = (uint8_t)(att_len >> 8);
    pdu[2] = (uint8_t)cid; pdu[3] = (uint8_t)(cid >> 8);
    pdu[4] = op; pdu[5] = (uint8_t)handle; pdu[6] = (uint8_t)(handle >> 8);
    const size_t total = att_len + 4;
    unsigned pkts = 0;
    for (size_t off = 0; off < total; pkts++) {
        const size_t n = total - off > 251 ? 251 : total - off;
        uint8_t pkt[4 + 251] = { 0x01, off ? 0x10 : 0x00, (uint8_t)n, 0 };
        memcpy(pkt + 4, pdu + off, n);
        const size_t have = 4 + n < LEDGER_PEEK ? 4 + n : LEDGER_PEEK;
        ledger_tx(l, pkt, have, 4 + n, k_val, 2);
        off += n;
    }
    return pkts;
}

PN_TEST(one_packet_frame)
{
    hci_ledger_t l = { 0 };
    CHECK_INT(tx_pdu(&l, 4, 0x1B, VAL, 3 + 20), 1);
    CHECK_INT(ledger_completed(&l, 1), 1);
    CHECK_INT(ledger_completed(&l, 0), 0);
}

PN_TEST(fragmented_frame_counts_once_at_the_last_packet)
{
    hci_ledger_t l = { 0 };
    CHECK_INT(tx_pdu(&l, 4, 0x1B, VAL, 498), 2);        /* 498 + 4 = 502 = 两个满包 */
    CHECK_INT(ledger_completed(&l, 1), 0);
    CHECK_INT(ledger_completed(&l, 1), 1);
    CHECK_INT(tx_pdu(&l, 4, 0x1B, VAL, 515), 3);
    CHECK_INT(ledger_completed(&l, 2), 0);
    CHECK_INT(ledger_completed(&l, 1), 1);
}

PN_TEST(other_traffic_is_not_ours)
{
    hci_ledger_t l = { 0 };
    tx_pdu(&l, 4, 0x0B, VAL, 23);           /* 读应答 */
    tx_pdu(&l, 4, 0x1B, 0x0099, 23);        /* 别的特征值（电量）的通知 */
    tx_pdu(&l, 6, 0x1B, VAL, 23);           /* 安全管理通道 */
    tx_pdu(&l, 5, 0x12, 1, 16);             /* 信令通道：改连接参数 */
    CHECK_INT(ledger_completed(&l, 4), 0);
    tx_pdu(&l, 4, 0x0B, VAL, 300);          /* 夹在两帧通知中间的长应答 */
    tx_pdu(&l, 4, 0x1B, VAL, 23);
    CHECK_INT(ledger_completed(&l, 2), 0);
    CHECK_INT(ledger_completed(&l, 1), 1);
}

PN_TEST(several_frames_completed_together)
{
    hci_ledger_t l = { 0 };
    for (int i = 0; i < TXQ_WINDOW; i++) {
        tx_pdu(&l, 4, 0x1B, VAL, 498);
    }
    CHECK_INT(ledger_completed(&l, 5), 2);
    CHECK_INT(ledger_completed(&l, 7), 4);
    /* 环绕几圈 */
    for (int i = 0; i < 40; i++) {
        tx_pdu(&l, 4, 0x1B, VAL, 23);
        CHECK_INT(ledger_completed(&l, 1), 1);
    }
}

PN_TEST(packet_counter_wraps)
{
    hci_ledger_t l = { .sent = 0xFFFFFFFE, .done = 0xFFFFFFFE };
    tx_pdu(&l, 4, 0x1B, VAL, 498);
    tx_pdu(&l, 4, 0x1B, VAL, 498);
    CHECK_INT(ledger_completed(&l, 2), 1);
    CHECK_INT(ledger_completed(&l, 2), 1);
}

PN_TEST(pdu_abandoned_half_way)
{
    hci_ledger_t l = { 0 };
    const uint8_t first[LEDGER_PEEK] = { 1, 0, 251, 0, 0xF2, 0x01, 4, 0, 0x1B, VAL, 0 };
    ledger_tx(&l, first, sizeof(first), 4 + 251, k_val, 2);     /* 只发了第一片，主机就放弃了 */
    tx_pdu(&l, 4, 0x0B, 1, 5);
    CHECK_INT(ledger_completed(&l, 1), 1);
}

PN_TEST(short_packets_do_not_overread)
{
    hci_ledger_t l = { 0 };
    const uint8_t tiny[] = { 1, 0, 0, 0 };
    ledger_tx(&l, tiny, sizeof(tiny), sizeof(tiny), k_val, 2);
    const uint8_t l2[] = { 1, 0, 4, 0, 0, 0, 4, 0 };
    ledger_tx(&l, l2, sizeof(l2), sizeof(l2), k_val, 2);
    CHECK_INT(ledger_completed(&l, 2), 0);
}

PN_TEST(spots_a_pairing_request)
{
    const uint8_t req[] = { 0x01, 0x20, 11, 0, 7, 0, 6, 0, 0x01, 4, 0, 0x2D, 16, 0x0B, 0x0B };
    CHECK(hci_is_pairing_request(req, sizeof(req)));
    CHECK(hci_is_pairing_request(req, 9));
    CHECK(!hci_is_pairing_request(req, 8));
    uint8_t x[sizeof(req)];
    memcpy(x, req, sizeof(req)); x[8] = 0x0C;           /* 公钥 */
    CHECK(!hci_is_pairing_request(x, sizeof(x)));
    memcpy(x, req, sizeof(req)); x[6] = 4;              /* ATT 通道上的 0x01 是错误应答 */
    CHECK(!hci_is_pairing_request(x, sizeof(x)));
    memcpy(x, req, sizeof(req)); x[1] = 0x10;           /* 后续分片，内容碰巧一样 */
    CHECK(!hci_is_pairing_request(x, sizeof(x)));
}

PN_MAIN()
