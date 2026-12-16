/* api.c —— 控制接口的每一条。出错一律回 {"error":"人话"}。总表见 docs/09-模拟器.md。 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "sim_io.h"

/* ==================== 应答和参数 ==================== */

static void reply(sim_rsp_t *r, int status, cJSON *o)
{
    r->status = status;
    r->body = (uint8_t *)cJSON_PrintUnformatted(o);
    r->n = strlen((char *)r->body);
    cJSON_Delete(o);
}

static void fail(sim_rsp_t *r, int status, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void fail(sim_rsp_t *r, int status, const char *fmt, ...)
{
    char s[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "error", s);
    reply(r, status, o);
}

static void done(sim_rsp_t *r, const char *err)     /* err 为空 = 成 */
{
    if (err) { fail(r, 400, "%s", err); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", true);
    reply(r, 200, o);
}

static bool arg(const sim_req_t *q, const char *name, char *out, size_t cap)
{
    size_t k = strlen(name), n = 0;
    for (const char *p = q->query; *p; ) {
        size_t len = strcspn(p, "&");
        if (len >= k && !strncmp(p, name, k) && (p[k] == '=' || len == k)) {
            const char *s = p + k + (p[k] == '=');
            for (const char *e = p + len; s < e && n + 1 < cap; s++) {
                unsigned v;
                if (*s == '%' && e - s > 2 && sscanf(s + 1, "%2x", &v) == 1) { out[n++] = (char)v; s += 2; }
                else out[n++] = *s == '+' ? ' ' : *s;
            }
            out[n] = 0;
            return true;
        }
        p += len;
        if (*p) p++;
    }
    return false;
}

static double argn(const sim_req_t *q, const char *name, double def) { char t[32]; return arg(q, name, t, sizeof t) ? atof(t) : def; }
static const char *str(const cJSON *j, const char *k) { const cJSON *v = cJSON_GetObjectItem(j, k); return cJSON_IsString(v) ? v->valuestring : NULL; }
static double numd(const cJSON *j, const char *k, double def) { const cJSON *v = cJSON_GetObjectItem(j, k); return cJSON_IsNumber(v) ? v->valuedouble : def; }

/* ==================== /state ==================== */

static void dump(pn_core_t *c, void *out) { *(char **)out = pn_core_dump(c); }

static cJSON *model(void)
{
    char *t = NULL;
    if (sim_is_off() || !sim_core_call(dump, &t) || !t) return cJSON_CreateNull();
    cJSON *m = cJSON_Parse(t), *nav = cJSON_GetObjectItem(m, "nav");
    cJSON_free(t);
    /* 抄一份到最外层，测试里写 model.page 就行。空的在模型里是省掉的，这里补成 NONE */
    const char *pg = str(nav, "page"), *ov = str(nav, "ov");
    cJSON_AddStringToObject(m, "page", pg ? pg : "NONE");
    cJSON_AddStringToObject(m, "ov", ov ? ov : "NONE");
    return m;
}

static cJSON *sim_part(void)
{
    cJSON *s = cJSON_CreateObject();
    bool ok;
    int64_t e = sim_epoch(&ok);
    cJSON_AddNumberToObject(s, "now_ms", (double)sim_now());
    cJSON_AddNumberToObject(s, "epoch_ms", (double)e);
    cJSON_AddBoolToObject(s, "clock_ok", ok);
    sim_boot_state(s);
    sim_sys_state(s);
    if (!sim_is_off()) {
        sim_c6_state(s);
        sim_radio_state(s);
        sim_wifi_state(s);
        sim_audio_state(s);
        sim_ota_state(s);
        sim_fs_state(s);
        sim_core_state(s);
    }
    sim_fault_state(s);
    sim_log_state(s);
    return s;
}

static cJSON *state(const char *only)               /* only：只要这一半，空 = 都要 */
{
    cJSON *o = cJSON_CreateObject();
    if (!only || !strncmp(only, "model", 5)) cJSON_AddItemToObject(o, "model", model());
    if (!only || !strncmp(only, "sim", 3)) cJSON_AddItemToObject(o, "sim", sim_part());
    return o;
}

/* ==================== /wait ==================== */

/* a.b.0.c；-1 = 最后一个；length = 几个 */
static const cJSON *at(const cJSON *o, const char *path, double *len)
{
    char p[200];
    snprintf(p, sizeof p, "%s", path);
    *len = -1;
    for (char *sv, *k = strtok_r(p, ".", &sv); k && o; k = strtok_r(NULL, ".", &sv)) {
        if (cJSON_IsArray(o)) {
            int n = cJSON_GetArraySize(o);
            if (!strcmp(k, "length")) { *len = n; return o; }
            int i = atoi(k);
            o = cJSON_GetArrayItem(o, i < 0 ? n + i : i);
        } else o = cJSON_GetObjectItemCaseSensitive(o, k);
    }
    return o;
}

static void text_of(const cJSON *v, double len, char *out, size_t cap)
{
    if (len >= 0) snprintf(out, cap, "%.0f", len);
    else if (!v || cJSON_IsNull(v)) out[0] = 0;
    else if (cJSON_IsString(v)) snprintf(out, cap, "%s", v->valuestring);
    else if (cJSON_IsNumber(v)) snprintf(out, cap, "%.15g", v->valuedouble);
    else if (cJSON_IsBool(v)) snprintf(out, cap, "%s", cJSON_IsTrue(v) ? "true" : "false");
    else { char *t = cJSON_PrintUnformatted(v); snprintf(out, cap, "%s", t); cJSON_free(t); }
}

static bool empty(const char *s) { return !*s || !strcmp(s, "0") || !strcmp(s, "false"); }     /* 模型里零、假、空都省掉不写，所以都算一样 */

static void h_wait(const sim_req_t *q, sim_rsp_t *r)
{
    char path[200], v[400] = "", now[2000];
    if (!arg(q, "path", path, sizeof path)) { fail(r, 400, "要给 path，比如 path=model.page"); return; }
    enum { EQ, NE, HAS, GT, LT, EXISTS } op;
    if (arg(q, "eq", v, sizeof v)) op = EQ;
    else if (arg(q, "ne", v, sizeof v)) op = NE;
    else if (arg(q, "has", v, sizeof v)) op = HAS;
    else if (arg(q, "gt", v, sizeof v)) op = GT;
    else if (arg(q, "lt", v, sizeof v)) op = LT;
    else if (arg(q, "exists", v, sizeof v)) op = EXISTS;
    else { fail(r, 400, "要给 eq ne has gt lt exists 里的一个"); return; }
    int64_t t0 = sim_real(), end = t0 + (int64_t)argn(q, "ms", 5000);
    for (;;) {
        uint32_t g = sim_gen();                                     /* 先记下再看：看的时候又变了就不会漏 */
        cJSON *o = state(path);
        double len;
        const cJSON *x = at(o, path, &len);
        text_of(x, len, now, sizeof now);
        bool none = len < 0 && (!x || cJSON_IsNull(x)), hit = false;
        switch (op) {
        case EQ: hit = !strcmp(now, v) || (empty(now) && empty(v)); break;
        case NE: hit = strcmp(now, v) && !(empty(now) && empty(v)); break;
        case HAS: hit = strstr(now, v) != NULL; break;
        case GT: hit = atof(now) > atof(v); break;
        case LT: hit = atof(now) < atof(v); break;
        case EXISTS: hit = none == empty(v); break;
        }
        int64_t t = sim_real();
        if (hit || t >= end || sim_going()) {
            cJSON *a = cJSON_CreateObject();
            char s[300];
            snprintf(s, sizeof s, "等了 %lld 毫秒，%s 现在是「%.120s」", (long long)(t - t0), path, now);
            if (hit) cJSON_AddBoolToObject(a, "ok", true); else cJSON_AddStringToObject(a, "error", s);
            cJSON_AddItemToObject(a, "value", len >= 0 ? cJSON_CreateNumber(len) : x ? cJSON_Duplicate(x, true) : cJSON_CreateNull());
            cJSON_AddNumberToObject(a, "waited_ms", (double)(t - t0));
            cJSON_Delete(o);
            reply(r, hit ? 200 : 408, a);
            return;
        }
        cJSON_Delete(o);
        /* 有变化才醒。now_ms 这种自己会走的字段没有「变化」，所以最多也只睡 250 毫秒 */
        sim_gen_wait(g, end - t < 250 ? (int)(end - t) + 1 : 250);
    }
}

/* ==================== 眼睛和手 ==================== */

static void h_png(const sim_req_t *q, sim_rsp_t *r)
{
    static const char *const X[] = { "off", "aod", "on", "on" };
    uint32_t ver = 0;
    char t[32];
    bool since = arg(q, "since", t, sizeof t);
    r->body = sim_ui_png(since ? (uint32_t)strtoul(t, NULL, 10) : 0, since ? 10000 : 0, &ver, &r->n);
    r->type = "image/png";
    snprintf(r->extra, sizeof r->extra, "X-Screen: %s\r\nX-Version: %u\r\n", X[sim_sys_screen(NULL)], ver);
}

static void h_key(const cJSON *j, sim_rsp_t *r)
{
    const char *k = str(j, "key"), *act = str(j, "act"), *e = NULL;
    int ms = (int)numd(j, "ms", 200);
    bool felt = false;
    if (!k) { fail(r, 400, "要给 key：left、right 或 ai"); return; }
    if (!act) act = "press";
    if (sim_is_off() && !strcmp(k, "left") && !strcmp(act, "press")) { done(r, sim_sys_boot_hold(ms)); return; }
    if (!strcmp(act, "down")) e = sim_sys_key(k, true, &felt);
    else if (!strcmp(act, "up")) e = sim_sys_key(k, false, &felt);
    else if (!strcmp(act, "press")) {
        e = sim_sys_key(k, true, &felt);
        for (int64_t end = sim_now() + ms, left; !e && !sim_going() && (left = end - sim_now()) > 0; ) sim_gen_wait(sim_gen(), left < 50 ? (int)left : 50);
        if (!e) e = sim_sys_key(k, false, &felt);
    } else e = "act 只能是 down、up、press";
    if (e) { fail(r, 400, "%s", e); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddBoolToObject(o, "felt", felt);                         /* 假 = 键坏了，没按动 */
    reply(r, 200, o);
}

static void h_touch(const cJSON *j, sim_rsp_t *r)
{
    sim_pt_t p[256];
    int n = 0, ms = (int)numd(j, "ms", 60);
    const cJSON *tap = cJSON_GetObjectItem(j, "tap"), *path = cJSON_GetObjectItem(j, "path"), *e;
    const char *text = str(j, "text");
    cJSON *can = NULL;
    if (text) {
        if (!sim_ui_find(text, &p[0].x, &p[0].y, &can)) {
            cJSON *o = cJSON_CreateObject();
            char s[300];
            snprintf(s, sizeof s, "眼前没有能点的「%.80s」", text);
            cJSON_AddStringToObject(o, "error", s);
            cJSON_AddItemToObject(o, "can_tap", can);
            reply(r, 404, o);
            return;
        }
        cJSON_Delete(can);
        n = 1;
    } else if (cJSON_GetArraySize(tap) == 2) {
        p[0] = (sim_pt_t){ cJSON_GetArrayItem(tap, 0)->valueint, cJSON_GetArrayItem(tap, 1)->valueint, 0 };
        n = 1;
    } else cJSON_ArrayForEach(e, path) {
        if (cJSON_GetArraySize(e) != 3 || n == 256) { n = 0; break; }
        p[n++] = (sim_pt_t){ cJSON_GetArrayItem(e, 0)->valueint, cJSON_GetArrayItem(e, 1)->valueint, cJSON_GetArrayItem(e, 2)->valueint };
    }
    if (!n) { fail(r, 400, "要给 tap:[x,y]、path:[[x,y,毫秒],…]（最多 256 点）或 text"); return; }
    if (n == 1) { p[0].t = 0; p[1] = p[0]; p[1].t = ms; n = 2; }
    bool felt = sim_ui_touch(p, n);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddBoolToObject(o, "felt", felt);                         /* 假 = 屏灭着（触摸没电）或者触摸坏了 */
    cJSON_AddNumberToObject(o, "x", p[0].x);
    cJSON_AddNumberToObject(o, "y", p[0].y);
    reply(r, 200, o);
}

/* ==================== 时间和电源 ==================== */

static void h_time(const cJSON *j, sim_rsp_t *r)
{
    const cJSON *adv = cJSON_GetObjectItem(j, "advance_ms"), *ep = cJSON_GetObjectItem(j, "epoch_ms"), *valid = cJSON_GetObjectItem(j, "valid");
    int64_t steps = 0;
    bool jumped = false;
    if (cJSON_IsNumber(adv) && adv->valuedouble >= 0) steps = sim_advance((int64_t)adv->valuedouble, (int)numd(j, "max_ms", 10000), &jumped);
    else if ((cJSON_IsNumber(ep) && ep->valuedouble > 0) || cJSON_IsFalse(valid)) {
        int64_t ms = cJSON_IsFalse(valid) ? 0 : (int64_t)ep->valuedouble;
        sim_epoch_set(ms);
        sim_c6_clock_set(ms);
        sim_post_n(PN_EV_TIME, 0);
    } else { fail(r, 400, "要给 advance_ms（不小于 0）、epoch_ms 或 valid:false"); return; }
    bool ok;
    int64_t e = sim_epoch(&ok);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddNumberToObject(o, "now_ms", (double)sim_now());
    cJSON_AddNumberToObject(o, "epoch_ms", (double)e);
    cJSON_AddBoolToObject(o, "clock_ok", ok);
    cJSON_AddNumberToObject(o, "steps", (double)steps);
    cJSON_AddBoolToObject(o, "jumped", jumped);
    reply(r, 200, o);
}

static const char *h_power(const cJSON *j)
{
    static const char *const W[] = { "power_on", "deep", "soft", "panic", "wdt", "brownout" };
    const char *act = str(j, "act"), *why = str(j, "why");
    int w = PN_BOOT_SOFT;
    if (why) for (w = 0; w < (int)PN_ARRAY_LEN(W) && strcmp(why, W[w]); w++) {}
    if (w == (int)PN_ARRAY_LEN(W)) return "why 只能是 soft panic wdt brownout deep";
    if (!act) return "要给 act：cut on off restart";
    if (!strcmp(act, "cut")) sim_go(SIM_GO_CUT, PN_BOOT_POWER_ON);
    else if (!strcmp(act, "off")) { if (sim_is_off()) return "已经关着了"; sim_go(SIM_GO_PULL, PN_BOOT_POWER_ON); }
    else if (!strcmp(act, "on")) { if (!sim_is_off()) return "已经开着了"; sim_go(SIM_GO_ON, PN_BOOT_POWER_ON); }
    else if (!strcmp(act, "restart")) { if (sim_is_off()) return "关着机，先 on"; sim_go(SIM_GO_RESET, (pn_boot_why_t)w); }
    else return "act 只能是 cut on off restart";
    return NULL;
}

static const char *h_usb(const cJSON *j)
{
    const char *act = str(j, "act");
    if (act && !strcmp(act, "plug")) sim_sys_usb(true);
    else if (act && !strcmp(act, "unplug")) sim_sys_usb(false);
    else if (act && !strcmp(act, "eject")) return sim_sys_drive_end();
    else return "act 只能是 plug unplug eject";
    return NULL;
}

/* ==================== 分发 ==================== */

static void h_web(const char *path, sim_rsp_t *r)
{
    static const char *const T[][2] = { { ".html", "text/html; charset=utf-8" }, { ".js", "text/javascript; charset=utf-8" }, { ".css", "text/css; charset=utf-8" }, { ".svg", "image/svg+xml" }, { ".png", "image/png" } };
    char p[700];
    if (strstr(path, "..") || path[1] == '.') { fail(r, 404, "没有这个文件"); return; }
    snprintf(p, sizeof p, "%s%s", SIM_WEB_DIR, strcmp(path, "/") ? path : "/index.html");
    r->body = sim_read_file(p, &r->n);
    if (!r->body) { fail(r, 404, "没有 %s。能用的接口见 docs/09-模拟器.md", path); return; }
    r->type = "application/octet-stream";
    for (size_t i = 0; i < PN_ARRAY_LEN(T); i++) if (strstr(p, T[i][0])) r->type = T[i][1];
}

void sim_api(const sim_req_t *q, sim_rsp_t *r)
{
    const char *p = q->path;
    if (!strcmp(q->method, "GET")) {
        size_t n;
        if (!strcmp(p, "/state")) reply(r, 200, state(NULL));
        else if (!strcmp(p, "/wait")) h_wait(q, r);
        else if (!strcmp(p, "/log")) reply(r, 200, sim_log_json((uint32_t)argn(q, "since", 0), (int)argn(q, "max", 1000)));
        else if (sim_is_off() && (!strcmp(p, "/texts") || !strcmp(p, "/spk.wav"))) fail(r, 409, "背夹关着，先 POST /power {\"act\":\"on\"}");
        else if (!strcmp(p, "/screen.png")) h_png(q, r);
        else if (!strcmp(p, "/texts")) reply(r, 200, sim_ui_texts());
        else if (!strcmp(p, "/spk.wav")) { r->body = sim_spk_wav((int64_t)argn(q, "since", 0), &n); r->n = n; r->type = "audio/wav"; }
        else h_web(p, r);
        return;
    }
    if (strcmp(q->method, "POST")) { fail(r, 405, "只认 GET 和 POST"); return; }
    if (sim_is_off() && strcmp(p, "/power") && strcmp(p, "/key") && strcmp(p, "/batt") && strcmp(p, "/fault")) { fail(r, 409, "背夹关着，先 POST /power {\"act\":\"on\"}"); return; }
    if (!strcmp(p, "/mic")) {                       /* 正文不是 JSON */
        char t[8];
        sim_mic_push((const int16_t *)q->body, q->n / 2, argn(q, "clear", 0) > 0, arg(q, "loop", t, sizeof t) ? atoi(t) : -1);
        done(r, NULL);
        return;
    }
    cJSON *j = q->n ? cJSON_ParseWithLength((const char *)q->body, q->n) : cJSON_CreateObject();
    if (!cJSON_IsObject(j)) { cJSON_Delete(j); fail(r, 400, "正文要是一个 JSON 对象"); return; }
    if (!strcmp(p, "/key")) h_key(j, r);
    else if (!strcmp(p, "/touch")) h_touch(j, r);
    else if (!strcmp(p, "/time")) h_time(j, r);
    else if (!strcmp(p, "/batt")) done(r, sim_sys_batt(j));
    else if (!strcmp(p, "/thermal")) { sim_sys_thermal(cJSON_IsTrue(cJSON_GetObjectItem(j, "on"))); done(r, NULL); }
    else if (!strcmp(p, "/link")) done(r, sim_c6_link(j));
    else if (!strcmp(p, "/power")) done(r, h_power(j));
    else if (!strcmp(p, "/usb")) done(r, h_usb(j));
    else if (!strcmp(p, "/wifi")) done(r, sim_wifi_set(j));
    else if (!strcmp(p, "/sd")) { double cap = numd(j, "cap", 0); if (cap > 0) sim_fs_sd_cap((uint64_t)cap); done(r, cap > 0 ? NULL : "要给 cap：一共多少字节"); }
    else if (!strcmp(p, "/ancs")) {
        cJSON *o = cJSON_CreateObject();
        const char *e = sim_c6_ancs(j, o);
        if (e) { cJSON_Delete(o); done(r, e); } else reply(r, 200, o);
    } else if (!strcmp(p, "/port")) {
        cJSON *o = cJSON_CreateObject();
        const char *e = sim_poke(j, o);
        if (e) { cJSON_Delete(o); done(r, e); } else reply(r, 200, o);
    } else if (!strcmp(p, "/nfc")) {
        char url[256] = "";
        const char *e = sim_sys_nfc_tap(url);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, e ? "error" : "url", e ? e : url);
        reply(r, e ? 400 : 200, o);
    } else if (!strcmp(p, "/fault")) {
        const char *part = str(j, "part"), *mode = str(j, "mode");
        if (cJSON_IsTrue(cJSON_GetObjectItem(j, "clear"))) { sim_fault_clear(); done(r, NULL); }
        else done(r, part && mode ? sim_fault_set(part, mode, (int)numd(j, "ms", 0)) : "要给 part 和 mode，或者 clear:true");
        if (!sim_is_off()) sim_c6_kick();
    } else fail(r, 404, "没有这个接口：%s。总表见 docs/09-模拟器.md", p);
    cJSON_Delete(j);
}
