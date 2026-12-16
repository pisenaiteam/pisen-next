#include "plat_http.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "bsp.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "http_url.h"
#include "plat_store.h"

#define IO_BUF  8192           /* 上传时一次读多少文件 */
#define TURN_MS 200            /* 每发一块之前先让写卡的，最多等多久。到点照发，免得卡出了毛病时上传跟着停。待样机定 */

static const char *TAG = "http";

typedef struct { const char *method; bool body, trusted; } hop_t;     /* trusted：还在原来那台主机上，鉴权头可以带 */

static esp_err_t on_event(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key, "Location")) {
        char **loc = e->user_data;
        free(*loc);
        *loc = strdup(e->header_value);
    }
    return ESP_OK;
}

static bool method_of(const char *m, esp_http_client_method_t *out)
{
    static const struct { const char *n; esp_http_client_method_t m; } T[] = {
        { "GET", HTTP_METHOD_GET }, { "POST", HTTP_METHOD_POST }, { "PUT", HTTP_METHOD_PUT }, { "PATCH", HTTP_METHOD_PATCH }, { "DELETE", HTTP_METHOD_DELETE }, { "HEAD", HTTP_METHOD_HEAD },
    };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) if (!strcmp(T[i].n, m)) { *out = T[i].m; return true; }
    return false;
}

/* 跳到别的主机以后只留这几个头。鉴权的头名字五花八门（Authorization、x-api-key、x-acs-*），逐个拦会漏 */
static bool harmless(const char *k) { return !strcasecmp(k, "Content-Type") || !strcasecmp(k, "Accept") || !strcasecmp(k, "User-Agent"); }

static int set_headers(esp_http_client_handle_t c, const char *lines, bool trusted)
{
    char *all = strdup(lines), *save = NULL;
    if (!all) return PN_E_NOMEM;
    for (char *l = strtok_r(all, "\r\n", &save); l; l = strtok_r(NULL, "\r\n", &save)) {
        char *v = strchr(l, ':');
        if (!v) continue;
        *v++ = 0;
        v += strspn(v, " ");
        if (trusted || harmless(l)) esp_http_client_set_header(c, l, v);
    }
    free(all);
    return PN_OK;
}

static int send_all(esp_http_client_handle_t c, const char *p, size_t n)
{
    while (n) {
        int k = esp_http_client_write(c, p, (int)n);
        if (k <= 0) return k ? PN_E_LINK : PN_E_TIMEOUT;
        p += k; n -= (size_t)k;
    }
    return PN_OK;
}

static int send_file(esp_http_client_handle_t c, pn_file_t *f, size_t left)
{
    char *buf = plat_psram(IO_BUF);
    int r = buf ? PN_OK : PN_E_NOMEM;
    while (r == PN_OK && left) {
        int k = plat_store_port()->read(NULL, f, buf, left < IO_BUF ? left : IO_BUF);
        if (k <= 0) { r = PN_E_IO; break; }       /* 比开头说的短，也没法往下发了 */
        bool turn = bsp_burst_begin(BSP_BURST_WIFI, TURN_MS);      /* 写卡和无线大块发送错开（bsp.h） */
        r = send_all(c, buf, (size_t)k);
        if (turn) bsp_burst_end(BSP_BURST_WIFI);
        left -= (size_t)k;
    }
    plat_free(buf);
    return r;
}

static int recv_body(esp_http_client_handle_t c, int64_t expect, pn_http_rsp_t *rsp)
{
    if (expect > PLAT_HTTP_BODY_MAX) return PN_E_TOOBIG;
    size_t cap = expect > 0 ? (size_t)expect + 1 : 4096;
    for (;;) {
        if (!rsp->body || rsp->len + 1 >= cap) {
            if (rsp->body) cap *= 2;
            if (cap > PLAT_HTTP_BODY_MAX + 1) cap = PLAT_HTTP_BODY_MAX + 1;
            char *p = heap_caps_realloc(rsp->body, cap, MALLOC_CAP_SPIRAM);
            if (!p) return PN_E_NOMEM;
            rsp->body = p;
        }
        int k = esp_http_client_read(c, rsp->body + rsp->len, (int)(cap - 1 - rsp->len));
        if (k < 0) return k == -ESP_ERR_HTTP_EAGAIN ? PN_E_TIMEOUT : PN_E_LINK;
        rsp->len += (size_t)k;
        rsp->body[rsp->len] = 0;
        if (esp_http_client_is_complete_data_received(c)) return PN_OK;
        if (!k) return PN_E_LINK;
        if (rsp->len == PLAT_HTTP_BODY_MAX) return PN_E_TOOBIG;
    }
}

static bool is_redirect(int st) { return st == 301 || st == 302 || st == 303 || st == 307 || st == 308; }

/* 走一跳。是跳转时 *loc 带回下一站，由调用方 free */
static int one_hop(const pn_http_req_t *q, const char *url, const hop_t *h, pn_http_rsp_t *rsp, char **loc)
{
    const pn_fs_port_t *fs = plat_store_port();
    pn_file_t *f = NULL;
    size_t blen = 0;
    if (h->body && q->path) {
        pn_stat_t st;
        if (fs->stat_(NULL, q->vol, q->path, &st) != PN_OK || !(f = fs->open(NULL, q->vol, q->path, PN_O_READ))) return PN_E_NOTFOUND;
        blen = st.size;
    } else if (h->body) blen = q->body_len;

    const char *lines = q->headers ? q->headers : "";
    esp_http_client_config_t cfg = {
        .url = url, .user_agent = "PISEN-Next", .timeout_ms = q->timeout_ms ? (int)q->timeout_ms : PLAT_HTTP_TIMEOUT_MS,
        .disable_auto_redirect = true, .crt_bundle_attach = esp_crt_bundle_attach, .event_handler = on_event, .user_data = loc,
        .buffer_size = 4096, .buffer_size_tx = (int)(strlen(url) + strlen(lines) + 512),    /* 头比它长会直接报错 */
    };
    esp_http_client_method_t m;
    int r = method_of(h->method, &m) ? PN_OK : PN_E_ARG;
    esp_http_client_handle_t c = r == PN_OK ? esp_http_client_init(&cfg) : NULL;
    if (r == PN_OK && !c) r = PN_E_ARG;
    if (r == PN_OK) { esp_http_client_set_method(c, m); r = set_headers(c, lines, h->trusted); }
    if (r == PN_OK) {
        esp_err_t e = esp_http_client_open(c, (int)blen);
        if (e != ESP_OK) { ESP_LOGW(TAG, "连不上：%s", esp_err_to_name(e)); r = PN_E_LINK; }
    }
    bool cut = false;
    if (r == PN_OK && blen) {
        r = f ? send_file(c, f, blen) : send_all(c, q->body, blen);
        /* 服务器可以不等传完就回绝并断开（比如上传地址过期了）。写会失败，应答却多半已经到了：接着读，把状态码拿回来 */
        cut = r == PN_E_LINK;
        if (cut) r = PN_OK;
    }
    if (r == PN_OK) {
        int64_t n = esp_http_client_fetch_headers(c);
        if (n < 0) r = n == -ESP_ERR_HTTP_EAGAIN ? PN_E_TIMEOUT : PN_E_LINK;
        else {
            rsp->status = esp_http_client_get_status_code(c);
            if (!is_redirect(rsp->status)) { free(*loc); *loc = NULL; }
            if (cut && rsp->status < 400) r = PN_E_LINK;
            else if (!*loc && m != HTTP_METHOD_HEAD) r = recv_body(c, n, rsp);
        }
    }
    if (c) esp_http_client_cleanup(c);
    if (f) fs->close(NULL, f);
    return r;
}

int plat_http_do(void *ctx, const pn_http_req_t *q, pn_http_rsp_t *rsp)
{
    *rsp = (pn_http_rsp_t){ 0 };
    char *url = plat_psram(PLAT_HTTP_URL_MAX * 2), *next = url ? url + PLAT_HTTP_URL_MAX : NULL;
    if (!url) return PN_E_NOMEM;
    int64_t t0 = plat_now_ms();
    int r = strlcpy(url, q->url, PLAT_HTTP_URL_MAX) >= PLAT_HTTP_URL_MAX ? PN_E_TOOBIG : PN_OK;
    hop_t h = { .method = q->method, .body = q->path || q->body_len, .trusted = true };
    for (int hops = 0; r == PN_OK; hops++) {
        char *loc = NULL;
        r = one_hop(q, url, &h, rsp, &loc);
        if (r != PN_OK || !loc) { free(loc); break; }
        r = hops < PLAT_HTTP_HOPS ? http_url_next(next, PLAT_HTTP_URL_MAX, url, loc) : PN_E_LINK;
        free(loc);
        if (r != PN_OK) break;
        if (!http_url_same_origin(url, next)) h.trusted = false;
        if (rsp->status == 303 || (rsp->status < 303 && !strcmp(h.method, "POST"))) { h.method = "GET"; h.body = false; }   /* 和浏览器一样 */
        strcpy(url, next);
    }
    if (r != PN_OK) { free(rsp->body); rsp->body = NULL; rsp->len = 0; }
    http_url_log(next, PLAT_HTTP_URL_MAX, url);
    ESP_LOGI(TAG, "%s %s → %d，%u 字节，%lld ms，返回 %d", h.method, next, rsp->status, (unsigned)rsp->len, (long long)(plat_now_ms() - t0), r);
    plat_free(url);
    return r;
}

esp_err_t plat_http_init(void)
{
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_NONE);     /* 它出错时会把整个网址打出来，查询串里可能有签名 */
    return ESP_OK;
}
