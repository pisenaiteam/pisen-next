/*
 * test_fixtures.c —— 和 App 共用的样本，在固件这侧跑一遍：crc、frames、usb、session、lan。
 * 样本由 Dart 生成、Python 复算过；这里对上了，三边说的就是同一种话。签名和证明在 bind/test_token.c，消息字段在 test_messages.c。
 */
#include "fx.h"
#include "host_crypto.h"
#include "link/pn_link_i.h"
#include "link/pn_unframe.h"
#include "link/pn_outer.h"

static void *al(void *u, size_t n) { (void)u; return calloc(1, n ? n : 1); }
static void fr(void *u, void *p) { (void)u; free(p); }
static const pn_port_t PORT = { .alloc = al, .free = fr, .crypto = &pn_host_crypto };

/* ==================== 校验 ==================== */

PN_TEST(crc_samples)
{
    cJSON *j = fx_load("crc"); const cJSON *c; REQUIRE(j); uint32_t run = 0;
    cJSON_ArrayForEach(c, fx_arr(j, "crc32")) { fx_bytes_t b = fx_hex(c, "hex"); CHECK_INT(pn_crc32(0, b.d, b.n), pn_jn(c, "crc", -1)); free(b.d); }
    cJSON_ArrayForEach(c, fx_arr(j, "crc32_chain")) { fx_bytes_t b = fx_hex(c, "hex"); run = pn_crc32(run, b.d, b.n); CHECK_INT(run, pn_jn(c, "crc", -1)); free(b.d); }
    cJSON_ArrayForEach(c, fx_arr(j, "crc16")) { fx_bytes_t b = fx_hex(c, "hex"); CHECK_INT(pn_crc16(b.d, b.n), pn_jn(c, "crc", -1)); free(b.d); }
    cJSON_Delete(j);
}

/* ==================== 拆帧 ==================== */

static void same_item(const char *name, int at, const cJSON *it, const pn_fhdr_t *h, const uint8_t *b, size_t n)
{
    const char *kind = pn_js(it, "kind", "");
    if (!it) { PN_FAIL_("「%s」多出来一条", name); return; }
    if (!fx_same(b, n, pn_js(it, "body", NULL))) PN_FAIL_("「%s」第 %d 条内容不一样", name, at);
    pn_checks++;
    if (!strcmp(kind, "ctl")) {
        CHECK_INT(h->magic, PN_MAGIC_CTL); CHECK_INT(h->seq, pn_jn(it, "id", -1));
        CHECK_INT((h->flags & PN_F_RSP) != 0, pn_jb(it, "ack", false)); CHECK_INT((h->flags & PN_F_NEED_ACK) != 0, pn_jb(it, "need_ack", false));
    } else if (!strcmp(kind, "voice")) {
        CHECK_INT(h->magic, PN_MAGIC_VOICE); CHECK_INT(h->id, pn_jn(it, "stream", -1)); CHECK_INT(h->seq, pn_jn(it, "seq", -1));
    } else {
        CHECK_STR(kind, "file"); CHECK_INT(h->magic, PN_MAGIC_FILE); CHECK_INT(h->id, pn_jn(it, "xfer", -1));
        CHECK_INT(h->seq | (uint32_t)h->total << 16, pn_jn(it, "off", -1)); CHECK_INT((h->flags & PN_F_LAST) != 0, pn_jb(it, "last", false));
    }
}

PN_TEST(frames_parse)
{
    cJSON *j = fx_load("frames"); const cJSON *c, *f; REQUIRE(j);
    cJSON_ArrayForEach(c, fx_arr(j, "parse")) {
        const char *name = pn_js(c, "name", "?"); const cJSON *it = cJSON_GetObjectItemCaseSensitive(c, "items")->child; int got = 0;
        pn_unframe_t u = { .port = &PORT, .ctl_max = PN_LIM_CTL_MAX, .voice_max = PN_VOICE_PKT_MAX };
        cJSON_ArrayForEach(f, cJSON_GetObjectItemCaseSensitive(c, "frames")) {
            fx_bytes_t b = fx_unhex(f->valuestring); pn_fhdr_t h; const uint8_t *body; uint16_t n;
            if (pn_unframe_push(&u, b.d, b.n, &h, &body, &n)) { same_item(name, got++, it, &h, body, n); it = it ? it->next : NULL; }
            free(b.d);
        }
        if (it) PN_FAIL_("「%s」少了后面的几条，只拼出 %d 条", name, got);
        if (u.bad != (uint32_t)pn_jn(c, "bad", -1)) PN_FAIL_("「%s」坏帧数 %u，应为 %g", name, u.bad, pn_jn(c, "bad", -1));
        if (u.lost != (uint32_t)pn_jn(c, "lost_voice", -1)) PN_FAIL_("「%s」丢包数 %u，应为 %g", name, u.lost, pn_jn(c, "lost_voice", -1));
        pn_checks += 3;
        pn_unframe_reset(&u);
    }
    cJSON_Delete(j);
}

PN_TEST(frames_slice)
{
    cJSON *j = fx_load("frames"); const cJSON *c, *f; REQUIRE(j);
    cJSON_ArrayForEach(c, fx_arr(j, "slice")) {
        const char *name = pn_js(c, "name", "?"), *kind = pn_js(c, "kind", ""); fx_bytes_t b = fx_hex(c, "body");
        bool file = !strcmp(kind, "file"), voice = !strcmp(kind, "voice"); uint16_t off = 0, next; uint8_t out[PN_FRAME_OUTER];
        size_t max = (size_t)pn_jn(c, "max_frame", PN_FRAME_OUTER);
        uint8_t fl = (uint8_t)((pn_jb(c, "ack", false) ? PN_F_RSP : 0) | (pn_jb(c, "need_ack", false) ? PN_F_NEED_ACK : 0));
        cJSON_ArrayForEach(f, cJSON_GetObjectItemCaseSensitive(c, "frames")) {
            size_t n;
            if (file) {
                uint32_t at = (uint32_t)pn_jn(c, "off", 0);
                pn_fhdr_t h = { PN_MAGIC_FILE, 1, pn_jb(c, "last", false) ? PN_F_LAST : 0, (uint8_t)pn_jn(c, "xfer", 0), (uint16_t)at, (uint16_t)(at >> 16) };
                pn_fhdr_put(out, &h); memcpy(out + 8, b.d, b.n); n = 8 + b.n; next = (uint16_t)b.n;
            } else n = pn_frame_cut(out, max, voice ? PN_MAGIC_VOICE : PN_MAGIC_CTL, fl, (uint8_t)pn_jn(c, "stream", 0), (uint16_t)pn_jn(c, voice ? "seq" : "id", 0), b.d, (uint16_t)b.n, off, &next);
            if (!fx_same(out, n, f->valuestring)) PN_FAIL_("「%s」从 %u 切出来的那片不一样", name, off);
            pn_checks++;
            off = next;
        }
        if (off != b.n) PN_FAIL_("「%s」切到 %u 就停了，一共 %zu", name, off, b.n);
        free(b.d);
    }
    cJSON_Delete(j);
}

/* 断线、重来以后不许留着上一段的序号；内存检查顺便看有没有拼到一半没放掉的 */
PN_TEST(unframe_reset_and_stream_reuse)
{
    pn_unframe_t u = { .port = &PORT, .ctl_max = 64, .voice_max = 64 };
    uint8_t f[64], d[40] = { 1, 2, 3 }; pn_fhdr_t h; const uint8_t *b; uint16_t n, next;
    size_t k = pn_frame_cut(f, sizeof f, PN_MAGIC_VOICE, 0, 7, 500, d, 40, 0, &next);
    CHECK_INT(pn_unframe_push(&u, f, k, &h, &b, &n), 1);
    k = pn_frame_cut(f, sizeof f, PN_MAGIC_VOICE, 0, 7, 3, d, 40, 0, &next);
    CHECK_INT(pn_unframe_push(&u, f, k, &h, &b, &n), 0); CHECK_INT(u.bad, 1);        /* 同一段里倒回去 = 迟到 */
    pn_unframe_voice_new(&u, 7);
    CHECK_INT(pn_unframe_push(&u, f, k, &h, &b, &n), 1); CHECK_INT(u.lost, 0);       /* 说了是新的一段就收 */
    k = pn_frame_cut(f, 20, PN_MAGIC_CTL, 0, 0, 9, d, 40, 0, &next);
    CHECK_INT(pn_unframe_push(&u, f, k, &h, &b, &n), 0); CHECK(u.ctl.buf != NULL);
    pn_unframe_reset(&u);
    CHECK(u.ctl.buf == NULL); CHECK_INT(u.bad, 0);
    /* 声明得比上限长的不收，也不去申请那么多内存 */
    pn_fhdr_t big = { PN_MAGIC_CTL, 1, PN_F_FIRST, 0, 1, 65 };
    pn_fhdr_put(f, &big);
    CHECK_INT(pn_unframe_push(&u, f, 20, &h, &b, &n), 0); CHECK_INT(u.bad, 1); CHECK(u.ctl.buf == NULL);
    /* 同时拼太多路语音：丢掉最久没动的，不越界 */
    for (int i = 0; i < 40; i++) { k = pn_frame_cut(f, 20, PN_MAGIC_VOICE, 0, (uint8_t)i, 1, d, 40, 0, &next); pn_unframe_push(&u, f, k, &h, &b, &n); }
    pn_unframe_reset(&u);
}

/* ==================== TCP、USB 的外层 ==================== */

typedef struct { const cJSON *want; const char *name; int n; } seen_t;
static void on_frame(void *u, uint8_t chan, const uint8_t *f, size_t n)
{
    seen_t *s = u; s->n++; pn_checks++;
    if (!s->want) { PN_FAIL_("「%s」多出来一帧，通道 %02x", s->name, chan); return; }
    if (chan != (uint8_t)pn_jn(s->want, "chan", 0) || !fx_same(f, n, pn_js(s->want, "hex", ""))) PN_FAIL_("「%s」第 %d 帧不一样", s->name, s->n);
    s->want = s->want->next;
}

PN_TEST(tcp_outer)
{
    cJSON *j = fx_load("frames"); const cJSON *c, *k; REQUIRE(j);
    cJSON_ArrayForEach(c, fx_arr(j, "tcp")) {
        uint8_t *buf = malloc(PN_OUTER_BUF); pn_outer_t o = { .buf = buf }; seen_t s = { cJSON_GetObjectItemCaseSensitive(c, "frames")->child, pn_js(c, "name", "?"), 0 };
        size_t total = 0; uint8_t all[1024], back[1024]; size_t bn = 0; const cJSON *f;
        cJSON_ArrayForEach(k, cJSON_GetObjectItemCaseSensitive(c, "chunks")) {
            fx_bytes_t b = fx_unhex(k->valuestring);
            CHECK_INT(pn_tcp_feed(&o, b.d, b.n, on_frame, &s), PN_OK);
            memcpy(all + total, b.d, b.n); total += b.n; free(b.d);
        }
        if (s.want) PN_FAIL_("「%s」少了帧", s.name);
        cJSON_ArrayForEach(f, cJSON_GetObjectItemCaseSensitive(c, "frames")) { fx_bytes_t b = fx_hex(f, "hex"); bn += pn_tcp_wrap(back + bn, sizeof back - bn, (uint8_t)pn_jn(f, "chan", 0), b.d, b.n); free(b.d); }
        CHECK(bn <= total); CHECK_MEM(back, all, bn);              /* 反过来包，字节要一样（最后可能还有半帧） */
        free(buf);
    }
    cJSON_Delete(j);
    uint8_t *buf = malloc(PN_OUTER_BUF); pn_outer_t o = { .buf = buf }; seen_t s = { NULL, "坏的", 0 };
    CHECK_INT(pn_tcp_feed(&o, (const uint8_t *)"\x99\x01\x00x", 4, on_frame, &s), PN_E_ARG);            /* 不认识的通道：要断开 */
    o.r = o.w = 0;
    CHECK_INT(pn_tcp_feed(&o, (const uint8_t *)"\x10\x01\x10", 3, on_frame, &s), PN_E_ARG);             /* 4097 字节：太长 */
    CHECK_INT(s.n, 0);
    free(buf);
}

PN_TEST(usb_outer)
{
    cJSON *j = fx_load("usb"); const cJSON *c, *k; REQUIRE(j);
    cJSON_ArrayForEach(c, fx_arr(j, "encode")) {
        fx_bytes_t f = fx_hex(c, "frame"); uint8_t out[PN_OUTER_BUF];
        size_t n = pn_usb_wrap(out, sizeof out, (uint8_t)pn_jn(c, "chan", 0), f.d, f.n);
        CHECK_HEX(out, n, pn_js(c, "hex", ""));
        free(f.d);
    }
    cJSON_ArrayForEach(c, fx_arr(j, "decode")) {
        uint8_t *buf = malloc(PN_OUTER_BUF); pn_outer_t o = { .buf = buf }; seen_t s = { cJSON_GetObjectItemCaseSensitive(c, "frames")->child, pn_js(c, "name", "?"), 0 };
        cJSON_ArrayForEach(k, cJSON_GetObjectItemCaseSensitive(c, "steps")) {
            if (pn_jb(k, "idle", false)) { pn_usb_idle(&o, on_frame, &s); continue; }
            fx_bytes_t b = fx_hex(k, "rx"); pn_usb_feed(&o, b.d, b.n, on_frame, &s); free(b.d);
        }
        if (s.want) PN_FAIL_("「%s」少了帧", s.name);
        if (o.bad != (uint32_t)pn_jn(c, "bad", -1)) PN_FAIL_("「%s」坏了 %u 个，应为 %g", s.name, o.bad, pn_jn(c, "bad", -1));
        pn_checks += 2;
        free(buf);
    }
    cJSON_Delete(j);
}

static void count_frame(void *u, uint8_t chan, const uint8_t *f, size_t n) { (void)chan; (void)f; (void)n; ++*(int *)u; }

/* 随便来的字节不越界、不卡住；后面跟着的真命令照样收得到 */
PN_TEST(usb_survives_noise)
{
    uint8_t *buf = malloc(PN_OUTER_BUF); pn_outer_t o = { .buf = buf }; uint32_t x = 1; int n = 0;
    for (int i = 0; i < 4000; i++) {
        uint8_t d[200]; size_t k = 1 + (x >> 8) % sizeof d;
        for (size_t q = 0; q < k; q++) { x = x * 1103515245u + 12345u; d[q] = (x >> 16) % 5 ? (uint8_t)(x >> 16) : 0x7E; }
        pn_usb_feed(&o, d, k, count_frame, &n);
        if (i % 7 == 0) pn_usb_idle(&o, count_frame, &n);
        if (o.w > PN_OUTER_BUF || o.r > o.w) { PN_FAIL_("指针跑飞了 r=%zu w=%zu", o.r, o.w); break; }
    }
    /* 噪声里最后一个假开头可能声明了很长：线上安静下来，一次一次放弃它，真的总会露出来 */
    uint8_t w[32]; size_t k = pn_usb_wrap(w, sizeof w, PN_CH_LINK, "{}", 2); int before = n;
    pn_usb_feed(&o, w, k, count_frame, &n);
    for (int i = 0; i < 5000 && o.r != o.w; i++) pn_usb_idle(&o, count_frame, &n);
    CHECK(n > before);
    free(buf);
}

/* ==================== 会话、局域网 ==================== */

PN_TEST(session_macs)
{
    cJSON *j = fx_load("session"); const cJSON *c, *w; REQUIRE(j);
    cJSON_ArrayForEach(c, fx_arr(j, "cases")) {
        uint8_t key[32], bid[16], na[16], nc[16], mac[32]; pn_q_hello_t h; pn_q_auth_t a;
        fx_into(c, "bind_key", key, 32); fx_into(c, "bind_id", bid, 16); fx_into(c, "n_app", na, 16); fx_into(c, "n_clip", nc, 16);
        CHECK(pn_q_hello_dec(cJSON_GetObjectItemCaseSensitive(c, "hello"), &h) == NULL); CHECK_MEM(h.n_app, na, 16); CHECK_INT(h.platform, PNE_PLATFORM_IOS);
        CHECK(pn_q_auth_dec(cJSON_GetObjectItemCaseSensitive(c, "auth"), &a) == NULL);
        pn_sess_mac(&PORT, key, "app", nc, na, bid, mac); CHECK_HEX(mac, 32, pn_js(c, "app_mac", "")); CHECK_MEM(mac, a.mac, 32);
        cJSON_ArrayForEach(w, fx_arr(c, "wrong_app_mac")) if (fx_same(mac, 32, pn_js(w, "mac", ""))) PN_FAIL_("错的也对上了：%s", pn_js(w, "why", ""));
        pn_sess_mac(&PORT, key, "clip", na, nc, bid, mac); CHECK_HEX(mac, 32, pn_js(c, "clip_mac", ""));
    }
    cJSON_Delete(j);
}

PN_TEST(lan_records)
{
    cJSON *j = fx_load("lan"); const cJSON *c; REQUIRE(j);
    uint8_t key[32], sid[16], na[16], nc[16], up[32], dn[32];
    fx_into(j, "bind_key", key, 32); fx_into(j, "sid", sid, 16); fx_into(j, "n_app", na, 16); fx_into(j, "n_clip", nc, 16);
    pn_lan_key(&PORT, key, "lan a2c", sid, na, nc, up); CHECK_HEX(up, 32, pn_js(j, "k_a2c", ""));
    pn_lan_key(&PORT, key, "lan c2a", sid, na, nc, dn); CHECK_HEX(dn, 32, pn_js(j, "k_c2a", ""));
    cJSON_ArrayForEach(c, fx_arr(j, "records")) {
        const uint8_t *k = !strcmp(pn_js(c, "dir", ""), "a2c") ? up : dn; uint64_t n = (uint64_t)pn_jn(c, "n", 0);
        fx_bytes_t f = fx_hex(c, "frame"), r = fx_hex(c, "record");
        uint8_t *pt = malloc(f.n + 1), *ct = malloc(f.n + 17), *back = malloc(f.n + 1);
        pt[0] = (uint8_t)pn_jn(c, "chan", 0); memcpy(pt + 1, f.d, f.n);
        CHECK_INT(r.d[0] | r.d[1] << 8, r.n - 2);
        CHECK_INT(pn_lan_seal(&PORT, k, n, pt, f.n + 1, ct), (int)f.n + 17); CHECK_MEM(ct, r.d + 2, f.n + 17);
        CHECK_INT(pn_lan_open(&PORT, k, n, r.d + 2, r.n - 2, back), (int)f.n + 1); CHECK_MEM(back, pt, f.n + 1);
        CHECK(pn_lan_open(&PORT, k, n + 1, r.d + 2, r.n - 2, back) < 0);                       /* 计数错一位就解不开 = 不能重放 */
        free(pt); free(ct); free(back); free(f.d); free(r.d);
    }
    cJSON_ArrayForEach(c, fx_arr(j, "bad_first")) {
        fx_bytes_t r = fx_hex(c, "record"); uint8_t *out = malloc(r.n + 1); size_t say = r.n >= 2 ? (size_t)(r.d[0] | r.d[1] << 8) : 0;
        /* 长度和后面的对不上时，平台收不齐这一条，到不了解密 */
        if (say == r.n - 2 && pn_lan_open(&PORT, up, 0, r.d + 2, say, out) >= 0) PN_FAIL_("该解不开的解开了：%s", pn_js(c, "why", ""));
        pn_checks++;
        free(out); free(r.d);
    }
    cJSON_Delete(j);
}

PN_MAIN()
