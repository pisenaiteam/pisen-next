/* pn_net_page.c —— 网络页和控制中心里的网络列表写什么 */
#include "pn_net_i.h"
#include <string.h>

#define STALE_MS 60000                      /* 列表开着、超过这么久没扫，就顺便扫一遍。待样机定 */

/* 信号：−60 dBm 以上算强，−75 以下算弱。2.4 GHz 室内的常见分法，待样机定 */
static const char *bars(int rssi) { return rssi >= -60 ? "信号强" : rssi >= -75 ? "信号一般" : "信号弱"; }

static void saved(const pn_net_st_t *s, int i, pn_row_vm_t *rows, uint8_t *n, int cap)
{
    const pn_saved_t *v = &s->sv[i]; bool cur = !strcmp(v->ssid, s->cur);
    pn_row_vm_t *r = pn_row_add(rows, n, cap, PN_ROW_VALUE, PN_IC_WIFI, v->ssid, 0, v->ssid);
    r->tone = PN_TONE_T2;
    if (cur && s->mode == PN_NET_UP) {
        r->on = true; r->tone = PN_TONE_OK;
        PN_COPY(r->value, "已连接"); PN_COPY(r->sub, bars(s->net.rssi));
    } else if (cur && (s->mode == PN_NET_TRY || s->mode == PN_NET_LOST)) {
        PN_COPY(r->value, "正在连"); PN_COPY(r->sub, s->mode == PN_NET_LOST ? "刚才断了，正在重连" : s->err[0] ? pn_net_why(s->err) : "一般几秒钟");
    } else if (v->flags & PN_NET_BAD) {
        r->tone = PN_TONE_WARN; PN_COPY(r->sub, pn_net_why("psk"));
    } else if (cur && s->mode == PN_NET_REST) {
        r->tone = PN_TONE_WARN; PN_COPY(r->sub, pn_net_why(s->err));
    } else {
        PN_COPY(r->sub, pn_net_ap(s, v->ssid) ? "存过 · 在附近" : "存过");
    }
}

static const char *state_line(pn_core_t *c, const pn_net_st_t *s)
{
    if (!pn_set(c)->wifi_on) return "关着";
    if (pn_batt_crit(c)) return "电量太低，先停了";
    if (pn_hot(c)) return "有点热，先停了";
    if (s->mode == PN_NET_UP) return "已连接";
    if (s->mode == PN_NET_TRY || s->mode == PN_NET_LOST) return "正在连";
    if (s->scanning) return "正在找附近的网络";
    if (!s->n) return "还没存过网络";
    return s->mode == PN_NET_REST && !s->cur[0] ? "附近没有存过的网络" : "没连上";
}

static void auto_scan(pn_core_t *c, void *arg) { pn_net_scan(c, arg); }

int pn_net_rows(pn_core_t *c, pn_row_vm_t *rows, int cap)
{
    pn_net_st_t *s = pn_net_st(c); uint8_t n = 0; bool on = pn_set(c)->wifi_on;
    if (cap < 1) return 0;
    if (!pn_has(c, PN_CAP_WIFI) || s->down) {
        PN_COPY(pn_row_add(rows, &n, cap, PN_ROW_PLAIN, PN_IC_WIFI, "wifi_on", 0, "Wi-Fi 现在用不了")->sub, "无线没有回应，重启试试");
        return n;
    }
    pn_row_vm_t *r = pn_row_add(rows, &n, cap, PN_ROW_SWITCH, PN_IC_WIFI, "wifi_on", PN_SET_WIFI_ON, "Wi-Fi");
    r->on = on;
    PN_COPY(r->sub, state_line(c, s));
    if (!on) return n;
    if (!s->scanning && !s->t_auto.on && (!s->ap_at || pn_now(c) - s->ap_at >= STALE_MS)) pn_timer_start(c, &s->t_auto, 0, auto_scan, s);   /* 画到一半不能改状态，出去再扫 */
    int cur = pn_net_find(s, s->cur);
    if (cur >= 0 && n < cap) saved(s, cur, rows, &n, cap);
    for (int i = 0; i < s->n && n < cap; i++) if (i != cur) saved(s, i, rows, &n, cap);
    for (int i = 0; i < s->n_ap && n < cap; i++) {
        const pn_ap_t *a = &s->ap[i];
        if (pn_net_find(s, a->ssid) >= 0) continue;
        PN_COPY(pn_row_add(rows, &n, cap, PN_ROW_NAV, a->lock ? PN_IC_LOCK : PN_IC_WIFI, a->ssid, 0, a->ssid)->sub, a->lock ? "要密码，在手机 App 里填" : "没有密码，在手机 App 里添加");
    }
    return n;
}

void pn_net_fill(pn_core_t *c, pn_net_st_t *s, pn_list_vm_t *l)
{
    uint32_t rev = l->rev; bool on = pn_set(c)->wifi_on && pn_has(c, PN_CAP_WIFI) && !s->down;
    memset(l, 0, sizeof *l);                /* 这块地方几页共用 */
    l->rev = rev;
    PN_COPY(l->title, "网络");
    PN_COPY(l->sub, "只认 2.4 GHz 的 Wi-Fi");
    PN_COPY(l->foot, "新的网络在手机 App 里添加，密码不会显示在背夹上");
    l->busy = s->scanning;
    l->n = (uint8_t)pn_net_rows(c, l->rows, PN_LIST_MAX);
    PN_COPY(l->main.label, s->scanning ? "正在找…" : "再找一遍");
    l->main.on = on && !s->scanning;
}
