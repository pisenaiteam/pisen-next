/*
 * pn_settings.c —— 设置：默认值、存盘、两边都能改；安静和夜间。三页怎么写在 pn_settings_page.c。
 *
 * 版本号：整份设置（连同来电那几项）共用一个数，改一次加一，两个 rev 字段永远相等。
 * 手机发来一份改动，带着它以为的版本号 R（可以不带）：
 *   没带，或者 R ≥ 背夹的    全听手机的
 *   R < 背夹的              手机没见过背夹后来改的那几次。R 之后在背夹上改过的项留着，推回给手机；其余听手机的
 * 这就是「谁新听谁的」（docs/02a settings、docs/03 L19），按项比，不会因为一项冲突丢掉另外几项。
 * 为此每一项都记着：最后一次在背夹上改它是第几版（own）。
 */
#include "pn_sys_i.h"
#include "pn_diag_gen.h"
#include <string.h>

#define PN_TAG "set"

#define DOC              "set"             /* st/set.json */
#define PUSH_DELAY_MS    400               /* 拖滑条时一秒十次，停手后才告诉手机 */
#define REV_MAX          0x7FFFFFFFu       /* 比它还大的版本号当作没带：认了它以后就没法再往上加 */
#define VER_TAPS         5                 /* 连按几次版本号进自检，docs/03 */
#define VER_GAP_MS       1500              /* 两次之间隔多久还算「连按」，待样机定 */
#define SEC_MIN          5                 /* 自动熄屏最短、最长，秒 */
#define SEC_MAX          600
#define BEFORE_MAX       60                /* 最多提前多少分钟叫入会 */
#define ANSWER_MAX       60                /* 响几秒后交给 AI，最长 */
#define DAY_MIN          1440

/* ==================== 有哪些项 ==================== */

typedef enum { K_NUM = 0, K_BOOL, K_WHEN, K_LANG, K_TEL, K_SMS } kind_t;
typedef struct { const char *name; uint64_t bit; uint16_t off, size, lo, hi; uint8_t kind, id; bool call; } fld_t;

#define SETF(f, B, k, lo, hi, id)  { #f, PN_M_SETTINGS_HAS_##B, offsetof(pn_m_settings_t, f), sizeof(((pn_m_settings_t *)0)->f), lo, hi, k, id, false }
#define CALLF(f, B, k, lo, hi, id) { #f, PN_M_CALL_CFG_HAS_##B, offsetof(pn_m_call_cfg_t, f), sizeof(((pn_m_call_cfg_t *)0)->f), lo, hi, k, id, true }

/* 同一个编号有好几项时，排在最前面的是开关本身 */
static const fld_t FLD[] = {
    SETF(bri, BRI, K_NUM, 0, 100, PN_SET_BRI),
    SETF(vol, VOL, K_NUM, 0, 100, PN_SET_VOL),
    SETF(call_vol, CALL_VOL, K_NUM, 0, 100, PN_SET_CALL_VOL),
    SETF(dnd, DND, K_BOOL, 0, 1, PN_SET_DND),
    SETF(night, NIGHT, K_BOOL, 0, 1, PN_SET_NIGHT),
    SETF(night_from, NIGHT_FROM, K_NUM, 0, DAY_MIN - 1, PN_SET_NIGHT),
    SETF(night_to, NIGHT_TO, K_NUM, 0, DAY_MIN - 1, PN_SET_NIGHT),
    SETF(aod, AOD, K_BOOL, 0, 1, PN_SET_AOD),
    SETF(auto_off, AUTO_OFF, K_BOOL, 0, 1, PN_SET_AUTO_OFF),
    SETF(off_home_s, OFF_HOME_S, K_NUM, SEC_MIN, SEC_MAX, PN_SET_AUTO_OFF),
    SETF(off_page_s, OFF_PAGE_S, K_NUM, SEC_MIN, SEC_MAX, PN_SET_AUTO_OFF),
    SETF(reduce, REDUCE, K_BOOL, 0, 1, PN_SET_REDUCE),
    SETF(haptic, HAPTIC, K_BOOL, 0, 1, PN_SET_HAPTIC),
    SETF(say_reply, SAY_REPLY, K_BOOL, 0, 1, PN_SET_SAY_REPLY),
    SETF(rec_sync, REC_SYNC, K_BOOL, 0, 1, PN_SET_REC_SYNC),
    SETF(caption, CAPTION, K_BOOL, 0, 1, PN_SET_CAPTION),
    SETF(cloud_ok, CLOUD_OK, K_BOOL, 0, 1, PN_SET_CLOUD_OK),
    SETF(auto_clean, AUTO_CLEAN, K_BOOL, 0, 1, PN_SET_AUTO_CLEAN),
    SETF(push_join, PUSH_JOIN, K_BOOL, 0, 1, PN_SET_PUSH_JOIN),
    SETF(join_before_min, JOIN_BEFORE_MIN, K_NUM, 0, BEFORE_MAX, PN_SET_PUSH_JOIN),
    SETF(push_ride, PUSH_RIDE, K_BOOL, 0, 1, PN_SET_PUSH_RIDE),
    SETF(push_price, PUSH_PRICE, K_BOOL, 0, 1, PN_SET_PUSH_PRICE),
    SETF(push_todo, PUSH_TODO, K_BOOL, 0, 1, PN_SET_PUSH_TODO),
    SETF(lang, LANG, K_LANG, 0, 0, PN_SET_NONE),
    SETF(wifi_on, WIFI_ON, K_BOOL, 0, 1, PN_SET_WIFI_ON),
    CALLF(popup, POPUP, K_BOOL, 0, 1, PN_SET_CALL_POPUP),
    CALLF(vibrate, VIBRATE, K_BOOL, 0, 1, PN_SET_CALL_VIBRATE),
    CALLF(answer_when, ANSWER_WHEN, K_WHEN, 0, PNE_CALL_WHEN__N - 1, PN_SET_CALL_WHEN),
    CALLF(answer_sec, ANSWER_SEC, K_NUM, 1, ANSWER_MAX, PN_SET_CALL_SEC),
    CALLF(vip_sec, VIP_SEC, K_NUM, 1, ANSWER_MAX, PN_SET_CALL_SEC),
    CALLF(missed_todo, MISSED_TODO, K_BOOL, 0, 1, PN_SET_CALL_MISSED),
    CALLF(handoff_ok, HANDOFF_OK, K_BOOL, 0, 1, PN_SET_NONE),
    CALLF(disclose, DISCLOSE, K_BOOL, 0, 1, PN_SET_NONE),
    CALLF(keep_audio, KEEP_AUDIO, K_BOOL, 0, 1, PN_SET_NONE),
    CALLF(sms, SMS, K_SMS, 0, 0, PN_SET_NONE),
    CALLF(relay_no, RELAY_NO, K_TEL, 0, 0, PN_SET_NONE),
};
#define N_FLD ((int)PN_ARRAY_LEN(FLD))
#define ALL_SET  (PN_M_SETTINGS_HAS_REV | PN_M_SETTINGS_HAS_WIFI_ON | (PN_M_SETTINGS_HAS_WIFI_ON - 1))
#define ALL_CALL (PN_M_CALL_CFG_HAS_REV | PN_M_CALL_CFG_HAS_RELAY_NO | (PN_M_CALL_CFG_HAS_RELAY_NO - 1))

typedef struct { pn_m_settings_t set; pn_m_call_cfg_t call; } both_t;

typedef struct {
    bool     ready;                        /* 默认值填过了：排在前面的模块在 init 里就会来读 */
    both_t   v;
    uint32_t own[N_FLD];                   /* 最后一次在背夹上改它是第几版；0 = 没改过，或者已经被手机盖掉 */
    both_t   tmp;                          /* 解码用，省得放栈上 */
    uint64_t p_set, p_call;                /* 改了还没告诉手机的项 */
    int      load_err;
    bool     quiet;                        /* 上次告诉大家的 */
    pn_timer_t t_push, t_night;
    uint8_t  taps; int64_t tap_at;
} st_t;

static st_t *S(pn_core_t *c) { return pn_state(c, &pn_mod_settings); }

static void       *at(both_t *b, const fld_t *f) { return (char *)(f->call ? (void *)&b->call : (void *)&b->set) + f->off; }
static bool        has(const both_t *b, const fld_t *f) { return (f->call ? b->call.has : b->set.has) & f->bit; }
static uint32_t    num(both_t *b, const fld_t *f) { const void *p = at(b, f); return f->size == 2 ? *(const uint16_t *)p : *(const uint8_t *)p; }
static void        num_put(both_t *b, const fld_t *f, uint32_t v) { void *p = at(b, f); if (f->size == 2) *(uint16_t *)p = (uint16_t)v; else *(uint8_t *)p = (uint8_t)v; }
static const fld_t *by_id(int id) { for (int i = 0; i < N_FLD; i++) if (FLD[i].id == id) return id ? &FLD[i] : NULL; return NULL; }

static bool same(both_t *a, both_t *b, const fld_t *f)
{
    switch (f->kind) {
    case K_LANG: case K_TEL: return !strcmp(at(a, f), at(b, f));
    case K_SMS:
        if (a->call.n_sms != b->call.n_sms) return false;
        for (int i = 0; i < a->call.n_sms; i++) if (strcmp(a->call.sms[i], b->call.sms[i])) return false;
        return true;
    default: return num(a, f) == num(b, f);
    }
}

static void take(both_t *to, both_t *from, const fld_t *f)
{
    memcpy(at(to, f), at(from, f), f->size);
    if (f->kind == K_SMS) to->call.n_sms = from->call.n_sms;
}

static bool text_ok(const char *s) { return *s && pn_utf8_valid(s, strlen(s)); }

/* 手机发来的值合不合规矩 */
static bool legal(both_t *b, const fld_t *f)
{
    const char *s = at(b, f);
    switch (f->kind) {
    case K_LANG: return !strcmp(s, "zh");                              /* 只有中文的文案 */
    case K_TEL:  return s[strspn(s, "0123456789+*#- ")] == 0;           /* 可以为空 = 没有 */
    case K_SMS:
        for (int i = 0; i < b->call.n_sms; i++) if (!text_ok(b->call.sms[i])) return false;
        return b->call.n_sms <= PN_ARRAY_LEN(b->call.sms);
    default: { uint32_t v = num(b, f); return v >= f->lo && v <= f->hi; }
    }
}

/* 出厂默认。出处：原型（data.js、调研 01 §2.6）；D13 来电代接默认关；D18 自动熄屏开、主页 15 秒其他 30 秒；D19 常显关；
 * 调研 03 §5.6 朗读默认关；录音上云要单独同意，默认不勾（docs/03 G19） */
static void defaults(both_t *v)
{
    memset(v, 0, sizeof *v);
    v->set = (pn_m_settings_t){ .has = ALL_SET, .rev = 1, .bri = 80, .vol = 60, .call_vol = 70, .night_from = 22 * 60, .night_to = 8 * 60,
        .auto_off = true, .off_home_s = 15, .off_page_s = 30, .haptic = true, .rec_sync = true, .caption = true, .auto_clean = true,
        .push_join = true, .push_ride = true, .push_price = true, .push_todo = true, .join_before_min = 5, .lang = "zh", .wifi_on = true };
    v->call = (pn_m_call_cfg_t){ .has = ALL_CALL, .rev = 1, .popup = true, .vibrate = true, .answer_when = PNE_CALL_WHEN_NEVER, .answer_sec = 6, .vip_sec = 25,
        .disclose = true, .missed_todo = true };
}

static st_t *ready(pn_core_t *c)
{
    st_t *s = S(c);
    if (!s->ready) { defaults(&s->v); s->ready = true; }
    return s;
}

const pn_m_settings_t *pn_set(pn_core_t *c) { return &ready(c)->v.set; }
const pn_m_call_cfg_t *pn_set_call(pn_core_t *c) { return &ready(c)->v.call; }

/* ==================== 存盘 ==================== */

static cJSON *enc(pn_core_t *c, void *st)
{
    st_t *s = st; cJSON *o = cJSON_CreateObject(), *own = cJSON_AddObjectToObject(o, "own");
    cJSON_AddNumberToObject(o, "v", 1);
    cJSON_AddItemToObject(o, "set", pn_m_settings_enc(&s->v.set));
    cJSON_AddItemToObject(o, "call", pn_m_call_cfg_enc(&s->v.call));
    for (int i = 0; i < N_FLD; i++) if (s->own[i]) cJSON_AddNumberToObject(own, FLD[i].name, s->own[i]);
    return o;
}

/* 一项一项地认：一项坏了只有它用默认值，别的照旧 */
static void load_part(st_t *s, const cJSON *o, bool call)
{
    for (int i = 0; i < N_FLD; i++) {
        const fld_t *f = &FLD[i];
        const cJSON *v = f->call == call ? cJSON_GetObjectItemCaseSensitive(o, f->name) : NULL;
        if (!v) continue;
        cJSON *one = cJSON_CreateObject();
        cJSON_AddItemToObject(one, f->name, cJSON_Duplicate(v, true));
        memset(&s->tmp, 0, sizeof s->tmp);
        const char *bad = call ? pn_m_call_cfg_dec(one, &s->tmp.call) : pn_m_settings_dec(one, &s->tmp.set);
        cJSON_Delete(one);
        if (!bad && has(&s->tmp, f) && legal(&s->tmp, f)) take(&s->v, &s->tmp, f);
        else s->load_err = PN_E_CRC;
    }
}

static void load(pn_core_t *c, st_t *s)
{
    const pn_port_t *p = pn_port(c); pn_stat_t sb;
    bool there = p->fs->stat_(p->ctx, PN_VOL_DATA, "st/" DOC ".json", &sb) == PN_OK;
    cJSON *j = pn_store_read(c, DOC);
    if (!j) { s->load_err = there ? PN_E_CRC : PN_OK; return; }             /* 没有 = 第一次开机 */
    const cJSON *set = cJSON_GetObjectItemCaseSensitive(j, "set"), *call = cJSON_GetObjectItemCaseSensitive(j, "call"), *own = cJSON_GetObjectItemCaseSensitive(j, "own");
    if (!cJSON_IsObject(set) || !cJSON_IsObject(call)) s->load_err = PN_E_CRC;
    load_part(s, set, false);
    load_part(s, call, true);
    double rev = pn_jn(set, "rev", 1);
    s->v.set.rev = s->v.call.rev = rev >= 1 && rev <= UINT32_MAX ? (uint32_t)rev : 1;
    for (int i = 0; i < N_FLD; i++) {
        double n = pn_jn(own, FLD[i].name, 0);
        if (n >= 1 && n <= s->v.set.rev) s->own[i] = (uint32_t)n;
    }
    cJSON_Delete(j);
    if (s->load_err) PN_LOGE(c, "设置里有坏的项，那几项用默认值");
}

/* ==================== 改 ==================== */

typedef struct { int n, id; bool mixed; } diff_t;                           /* 变了几项；都属于同一个编号时是哪个 */

static void touch(diff_t *d, const fld_t *f)
{
    if (d->n++ && d->id != f->id) d->mixed = true;
    d->id = f->id;
}

static void touch_pages(pn_core_t *c) { pn_touch_page(c, PN_PG_SETTINGS); pn_touch_page(c, PN_PG_ACCOUNT); pn_touch_page(c, PN_PG_ABOUT); }

static void changed(pn_core_t *c, st_t *s, const diff_t *d, uint32_t rev)
{
    s->v.set.rev = s->v.call.rev = rev;
    pn_store_dirty(c, DOC);
    pn_state_dirty(c);                                                      /* state 里有版本号 */
    if (d->n) pn_bus(c, PN_BUS_SETTINGS, d->mixed ? PN_SET_NONE : d->id, NULL);
}

static void push_chg(pn_core_t *c, void *arg)
{
    st_t *s = arg;
    pn_p_settings_chg_t p = { .set = s->v.set, .call = s->v.call };
    if (s->p_set)  { p.has |= PN_P_SETTINGS_CHG_HAS_SET;  p.set.has  = s->p_set  | PN_M_SETTINGS_HAS_REV; }
    if (s->p_call) { p.has |= PN_P_SETTINGS_CHG_HAS_CALL; p.call.has = s->p_call | PN_M_CALL_CFG_HAS_REV; }
    if (!p.has) return;
    if (pn_push(c, pn_p_settings_chg_enc(&p), PN_P_SETTINGS_CHG_FLAGS, NULL, NULL) == PN_E_AGAIN) {
        pn_timer_start(c, &s->t_push, PUSH_DELAY_MS, push_chg, s);
        return;
    }
    /* 没连着就算了：连上后手机会比版本号，不一样就来取整份。手机没确认收到也一样 */
    s->p_set = s->p_call = 0;
}

static void push_later(pn_core_t *c, st_t *s, const fld_t *f)
{
    if (f->call) s->p_call |= f->bit; else s->p_set |= f->bit;
    pn_timer_start(c, &s->t_push, PUSH_DELAY_MS, push_chg, s);
}

void pn_set_change(pn_core_t *c, const pn_m_settings_t *patch, const pn_m_call_cfg_t *call)
{
    st_t *s = ready(c);
    if (pn_wiping(c)) return;                                               /* 正在清空，改了也留不住 */
    memset(&s->tmp, 0, sizeof s->tmp);
    if (patch) s->tmp.set = *patch;
    if (call) s->tmp.call = *call;
    diff_t d = { 0 };
    for (int i = 0; i < N_FLD; i++) {
        const fld_t *f = &FLD[i];
        if (!has(&s->tmp, f)) continue;
        if (f->kind == K_NUM) num_put(&s->tmp, f, PN_CLAMP(num(&s->tmp, f), f->lo, f->hi));
        if (!legal(&s->tmp, f) || same(&s->v, &s->tmp, f)) continue;
        take(&s->v, &s->tmp, f);
        s->own[i] = s->v.set.rev + 1;
        push_later(c, s, f);
        touch(&d, f);
    }
    if (d.n) changed(c, s, &d, s->v.set.rev + 1);
}

/* ==================== 手机来的操作 ==================== */

static int op_get(pn_core_t *c, void *st, pn_rpc_t *r)
{
    pn_r_settings_get_t o = { .set = *pn_set(c), .call = *pn_set_call(c) };
    r->rsp = pn_r_settings_get_enc(&o);
    return PN_OK;
}

/* 先整份查一遍，有一项不对就一项都不改：手机会以为全成了或全没成 */
static const char *vet(st_t *s, const cJSON *req)
{
    const cJSON *set = cJSON_GetObjectItemCaseSensitive(req, "set"), *call = cJSON_GetObjectItemCaseSensitive(req, "call");
    bool a = set && !cJSON_IsNull(set), b = call && !cJSON_IsNull(call);
    memset(&s->tmp, 0, sizeof s->tmp);
    const char *bad = !a && !b ? "set" : a ? pn_m_settings_dec(set, &s->tmp.set) : NULL;
    if (bad) return !strcmp(bad, "obj") ? "set" : bad;
    bad = b ? pn_m_call_cfg_dec(call, &s->tmp.call) : NULL;
    if (bad) return !strcmp(bad, "obj") ? "call" : bad;
    for (int i = 0; i < N_FLD; i++) {
        const fld_t *f = &FLD[i];
        if (!has(&s->tmp, f)) continue;
        if (!legal(&s->tmp, f)) return f->name;
        /* 协议说不认识的枚举按第一个算，这里的第一个是「不代接」：新版 App 才有的档位，不能回一声好、其实把代接关了 */
        if (f->kind == K_WHEN && !pn_enum_known(PN_EN_CALL_WHEN, pn_js(call, f->name, ""))) return f->name;
    }
    return NULL;
}

static int op_set(pn_core_t *c, void *st, pn_rpc_t *r)
{
    st_t *s = ready(c);
    if (pn_wiping(c)) return PN_E_STATE;
    if ((r->field = vet(s, r->req)) != NULL) return PN_E_ARG;
    uint32_t mine = s->v.set.rev, theirs = 0;
    if (s->tmp.set.has & PN_M_SETTINGS_HAS_REV) theirs = s->tmp.set.rev;
    if (s->tmp.call.has & PN_M_CALL_CFG_HAS_REV) theirs = PN_MAX(theirs, s->tmp.call.rev);
    if (theirs > REV_MAX) theirs = 0;
    diff_t d = { 0 };
    for (int i = 0; i < N_FLD; i++) {
        const fld_t *f = &FLD[i];
        if (!has(&s->tmp, f)) continue;
        if (theirs && s->own[i] > theirs) {                                 /* 背夹改得更晚 */
            if (!same(&s->v, &s->tmp, f)) push_later(c, s, f);
            continue;
        }
        s->own[i] = 0;
        if (same(&s->v, &s->tmp, f)) continue;
        take(&s->v, &s->tmp, f);
        touch(&d, f);
    }
    if (theirs > mine) changed(c, s, &d, theirs);
    else if (d.n) changed(c, s, &d, mine + 1);
    pn_r_settings_set_t o = { .rev = s->v.set.rev };
    r->rsp = pn_r_settings_set_enc(&o);
    return PN_OK;
}

/* ==================== 在屏上改 ==================== */

static void set_num(pn_core_t *c, const fld_t *f, int32_t v)
{
    both_t b;
    memset(&b, 0, sizeof b);
    if (f->call) b.call.has = f->bit; else b.set.has = f->bit;
    num_put(&b, f, (uint32_t)PN_CLAMP(v, f->lo, f->hi));
    pn_set_change(c, f->call ? NULL : &b.set, f->call ? &b.call : NULL);
}

static void cloud_yes(pn_core_t *c, void *arg, bool yes) { if (yes) set_num(c, by_id(PN_SET_CLOUD_OK), 1); }

/* 录音是最私密的东西，打开前要把「传给谁、做什么、能不能关」说清楚；关掉不用问 */
static void cloud_ask(pn_core_t *c)
{
    pn_confirm(c, &(pn_confirm_t){ .tone = PN_TONE_WARN, .icon = PN_IC_UPLOAD, .kicker = "同意录音上云", .title = "要把录音传上云转成文字吗？",
        .body = "录音会先传到你的手机，再由手机传给转文字和写纪要的服务。不同意也能录，只是没有文字和纪要。随时可以在这里关掉。",
        .yes = "同意", .no = "先不用", .fn = cloud_yes });
}

/* 点一下换到下一档 */
static int32_t next_step(const fld_t *f, uint32_t now)
{
    static const uint8_t PCT[] = { 30, 60, 100 }, SEC[] = { 3, 6, 10 };     /* 控制中心的三档、来电几秒后交给 AI 的三档（原型） */
    if (f->kind == K_BOOL) return !now;
    if (f->kind == K_WHEN) return (int32_t)((now + 1) % PNE_CALL_WHEN__N);
    const uint8_t *t = f->id == PN_SET_CALL_SEC ? SEC : PCT;
    for (size_t i = 0; i < PN_ARRAY_LEN(PCT); i++) if (now < t[i]) return t[i];
    return t[0];
}

static void reset_yes(pn_core_t *c, void *arg, bool yes)
{
    if (!yes) return;
    int e = pn_wipe_start(c, PNE_ENDED_WHY_RESET);
    if (e) { PN_LOGE(c, "没开始清：%s", pn_err_name(e)); pn_fx(c, PN_HAP_EDGE); }
}

static void reset_ask(pn_core_t *c)
{
    if (pn_wiping(c)) return;
    if (pn_ota_on(c)) { pn_fx(c, PN_HAP_EDGE); return; }                     /* 升级写到一半不能清 */
    char body[PN_S_BODY], left[PN_S_HEAD] = "";
    if (pn_fs(c)->unsynced) PN_FMT(left, "还有 %u 场录音没传到手机，会一起删掉。", pn_fs(c)->unsynced);
    PN_FMT(body, "%s会删掉蓝牙配对、账号绑定和本机录音，手机 App 里的纪要还在。清完可以直接重新绑定；要给别人用，先在手机 App 里解绑。", left);
    pn_confirm(c, &(pn_confirm_t){ .tone = PN_TONE_WARN, .icon = PN_IC_RESET, .kicker = "恢复出厂", .title = "清掉这台背夹的绑定？", .body = body,
        .no = "取消", .hold = true, .hold_text = "按住右键 5 秒恢复出厂", .fn = reset_yes });
}

static void version_tap(pn_core_t *c, st_t *s)
{
    int64_t now = pn_now(c);
    s->taps = s->taps && now - s->tap_at <= VER_GAP_MS ? s->taps + 1 : 1;
    s->tap_at = now;
    if (s->taps < VER_TAPS) return;
    s->taps = 0;
    pn_go(c, PN_PG_DIAG, NULL);
}

static bool on_intent(pn_core_t *c, void *st, const pn_intent_t *in)
{
    st_t *s = ready(c);
    const fld_t *f = in->type == PN_IN_SET_TOGGLE || in->type == PN_IN_SET_VALUE ? by_id(in->a) : NULL;
    switch (in->type) {
    case PN_IN_SET_TOGGLE: case PN_IN_SET_VALUE: {
        if (!f) return false;
        int32_t v = in->type == PN_IN_SET_VALUE ? in->b : next_step(f, num(&s->v, f));
        if (in->a == PN_SET_CLOUD_OK && v && !s->v.set.cloud_ok) cloud_ask(c);
        else set_num(c, f, v);
        return true;
    }
    case PN_IN_VERSION_TAP: version_tap(c, s); return true;
    case PN_IN_RESET_ASK: reset_ask(c); return true;
    default: return false;
    }
}

/* ==================== 安静和夜间 ==================== */

/* 现在是当地几点几分，用从 0 点起的毫秒表示 */
static int64_t day_ms(pn_core_t *c, int64_t epoch) { return epoch - pn_day_start(epoch, pn_tz(c)); }

bool pn_is_night(pn_core_t *c)
{
    const pn_m_settings_t *v = pn_set(c); int64_t e = pn_epoch(c);
    if (!v->night || !e || v->night_from == v->night_to) return false;      /* 没对过时不知道几点；起止一样 = 没有夜间 */
    int m = (int)(day_ms(c, e) / 60000);
    return v->night_from < v->night_to ? m >= v->night_from && m < v->night_to : m >= v->night_from || m < v->night_to;
}

bool pn_quiet(pn_core_t *c) { return pn_rec_on(c) || pn_call_on(c) || pn_set(c)->dnd || pn_is_night(c); }

static void quiet_eval(pn_core_t *c, st_t *s);
static void night_edge(pn_core_t *c, void *arg) { quiet_eval(c, arg); }

static void quiet_eval(pn_core_t *c, st_t *s)
{
    const pn_m_settings_t *v = &s->v.set; int64_t e = pn_epoch(c);
    pn_timer_stop(c, &s->t_night);
    if (v->night && e && v->night_from != v->night_to) {                    /* 排到下一个起点或终点：睡着也会按时醒来换过去 */
        const int64_t day = DAY_MIN * 60000LL, now = day_ms(c, e);
        int64_t a = (v->night_from * 60000LL - now + day) % day, b = (v->night_to * 60000LL - now + day) % day;
        if (!a) a = day;
        if (!b) b = day;
        pn_timer_start(c, &s->t_night, (uint32_t)PN_MIN(a, b), night_edge, s);
    }
    bool q = pn_quiet(c);
    if (q == s->quiet) return;
    s->quiet = q;
    pn_bus(c, PN_BUS_QUIET, q, NULL);
}

/* ==================== 模块 ==================== */

static int init(pn_core_t *c, void *st)
{
    st_t *s = ready(c);
    load(c, s);
    pn_store_bind(c, DOC, enc, s);
    pn_rpc_on(c, PN_OP_SETTINGS_GET, op_get, s);
    pn_rpc_on(c, PN_OP_SETTINGS_SET, op_set, s);
    return PN_OK;
}

static void on_ev(pn_core_t *c, void *st, const pn_ev_t *ev)
{
    st_t *s = st;
    if (ev->type == PN_EV_BOOT) {
        pn_trace(c, PN_T_BOOT_CFG, s->load_err == PN_OK, s->load_err, 0);
        quiet_eval(c, s);
    }
    if (ev->type == PN_EV_ANCS_STATE || ev->type == PN_EV_RADIO_BOOT) touch_pages(c);
}

static void on_bus(pn_core_t *c, void *st, const pn_bus_t *b)
{
    st_t *s = st;
    switch (b->id) {
    case PN_BUS_WIPE:
        pn_timer_stop(c, &s->t_push); pn_timer_stop(c, &s->t_night);
        s->p_set = s->p_call = 0; s->taps = 0;
        memset(s->own, 0, sizeof s->own); memset(&s->tmp, 0, sizeof s->tmp);
        defaults(&s->v);                                                    /* 短信和代接号码也在里面，一起没了 */
        pn_bus(c, PN_BUS_SETTINGS, PN_SET_NONE, NULL);                      /* 亮度、音量跟着回默认 */
        break;
    case PN_BUS_TIME_SET: case PN_BUS_TICK_MIN: case PN_BUS_SETTINGS: case PN_BUS_REC: case PN_BUS_CALL: quiet_eval(c, s); break;
    default: break;
    }
    switch (b->id) {                                                        /* 三页上写着的东西变了 */
    case PN_BUS_SETTINGS: case PN_BUS_SESSION: case PN_BUS_BOUND: case PN_BUS_WIFI: case PN_BUS_FS: case PN_BUS_TIME_SET: case PN_BUS_BATT: touch_pages(c); break;
    default: break;
    }
}

static void fill(pn_core_t *c, void *st, pn_model_t *m, pn_page_t page, pn_overlay_t ov) { if (page) pn_settings_fill(c, &m->list, page); }

const pn_module_t pn_mod_settings = {
    .name = "settings", .state_size = sizeof(st_t), .pages = 1ULL << PN_PG_SETTINGS | 1ULL << PN_PG_ACCOUNT | 1ULL << PN_PG_ABOUT,
    .init = init, .on_ev = on_ev, .on_bus = on_bus, .on_intent = on_intent, .fill = fill,
};
