/*
 * home_util.h —— 主页、推送卡测试共用：一天的时刻、三张典型的卡（照调研 01 的 1.4.4、1.4.19 写的）、回执核对。
 */
#pragma once
#include "fake.h"
#include "home/pn_card_i.h"
#include "pn_diag_gen.h"

#define AT(h, m) (1795622400LL + (h) * 3600LL + (m) * 60LL)       /* 2026-11-26（周四）当地几点几分，Unix 秒。测试默认从 14:05 开始 */
#define HOME(f) (&fake_m(f)->home)
#define CARD(f) (&fake_m(f)->card)
#define BOX(f)  (&fake_m(f)->inbox)
#define LIST(f) (&fake_m(f)->list)
#define OV(f)   pn_ov((f)->c)
#define LEFT(f)  fake_gesture((f), PN_G_LEFT, 0)
#define RIGHT(f) fake_gesture((f), PN_G_RIGHT, 0)

#define JOIN_KEYS  "\"due_at\":1795674600,\"pill\":\"5 分钟后开会，加入吗\",\"title\":\"产品评审 5 分钟后开始\",\"facts\":\"14:30 产品评审，钉钉会议，李娜发起，6 个人\",\"say\":\"现在加入：先回复「参加」，再打开钉钉\"," \
    "\"body\":\"14:30 钉钉会议，李娜发起，6 人。加入：先回复「参加」，再在手机打开钉钉。\",\"src\":\"钉钉日历\",\"yes\":\"加入会议\",\"no\":\"不加入\",\"yes_run\":\"ding_join\",\"done_text\":\"会议已在钉钉打开\",\"ref\":\"ev-1430\"," \
    "\"tl\":[{\"at\":1795674300,\"label\":\"现在\"},{\"at\":1795674600,\"label\":\"开始\"},{\"at\":1795678200,\"label\":\"结束\"}],\"chips\":[{\"key\":\"accept_only\",\"label\":\"只回复「参加」\"}]"
#define RIDE_KEYS  "\"due_at\":1795688400,\"loud\":true,\"pill\":\"18:20 该出发去晚饭了\",\"title\":\"18:20 出发去晚饭，要叫车吗\",\"facts\":\"19:00 鹿港小镇晚饭，相距 9.6 公里，路上 25 分钟\",\"say\":\"叫一辆快车，约 ¥38，18:45 到\"," \
    "\"src\":\"滴滴\",\"yes\":\"叫车\",\"no\":\"不用\",\"yes_run\":\"ride_estimate\",\"off_text\":\"手机没连上，叫不了车。连上以后再按一次\",\"ref\":\"ev-1900\"," \
    "\"chips\":[{\"key\":\"later10\",\"label\":\"晚 10 分钟出发\"},{\"key\":\"lux\",\"label\":\"换成专车\"}]"
#define PRICE_KEYS "\"pill\":\"周五去上海还没订票\",\"title\":\"周五去上海：东航 07:50 ¥620 最合适\",\"facts\":\"周五 10:00 去上海见王敏，还没订票，我比了 3 个航班\",\"say\":\"东航 07:50 ¥620 最合适，09:55 到虹桥\"," \
    "\"src\":\"飞猪 · 途牛 · 同程\",\"yes\":\"看 3 个方案\",\"no\":\"我自己订\",\"yes_run\":\"price_query\",\"ref\":\"ev-sh\",\"chips\":[{\"key\":\"direct\",\"label\":\"只看直飞\"}]"
#define PLAIN_KEYS "\"pill\":\"有件事\",\"title\":\"有件事要说\",\"yes\":\"好\",\"no\":\"不用\""

static inline const char *card_js(const char *id, const char *kind, int pri, long long show, long long expire, unsigned rev, const char *keys)
{
    static char b[4096];
    snprintf(b, sizeof b, "{\"card\":{\"id\":\"%s\",\"kind\":\"%s\",\"pri\":%d,\"show_at\":%lld,\"expire_at\":%lld,\"rev\":%u,%s}}", id, kind, pri, show, expire, rev, keys);
    return b;
}
#define PUT(f, id, kind, pri, show, expire, rev, keys) RPC_OK((f), "card_put", card_js((id), (kind), (pri), (show), (expire), (rev), (keys)))
#define PUT_JOIN(f)  PUT((f), "c-join", "join", 0, AT(14, 25), AT(14, 40), 1, JOIN_KEYS)
#define PUT_RIDE(f)  PUT((f), "c-ride", "ride", 1, AT(18, 10), AT(19, 0), 1, RIDE_KEYS)
#define PUT_PRICE(f) PUT((f), "c-price", "price", 1, AT(9, 0), AT(20, 0), 1, PRICE_KEYS)
#define PUT_PLAIN(f, id, pri, show, expire) PUT((f), (id), "info", (pri), (show), (expire), 1, PLAIN_KEYS)
#define TO(f, h, m) fake_run((f), AT((h), (m)) * 1000 - (f)->epoch)      /* 走到今天几点几分 */

static inline fake_t *up(void) { fake_t *f = fake_new(NULL); fake_boot(f, PN_BOOT_POWER_ON); return f; }
static inline void screen(fake_t *f, pn_screen_t s) { f->sv.screen = s; pn_bus(f->c, PN_BUS_SCREEN, (int32_t)s, NULL); fake_settle(f); }
static inline void phone(fake_t *f, bool on) { f->sv.linked = on; pn_bus(f->c, PN_BUS_SESSION, on, NULL); fake_settle(f); }
static inline void rec(fake_t *f, bool on) { f->sv.rec_on = on; pn_bus(f->c, PN_BUS_REC, on, "r261126-1405-aaaa"); pn_bus(f->c, PN_BUS_QUIET, on, NULL); fake_settle(f); }
static inline void dnd(fake_t *f, bool on) { f->sv.set.dnd = on; pn_bus(f->c, PN_BUS_SETTINGS, 0, NULL); pn_bus(f->c, PN_BUS_QUIET, on, NULL); fake_settle(f); }

#define ACK_IS(f, nth, want_id, want_key, want_via) do { const cJSON *p_ = fake_push((f), "card_ack", (nth)); CHECK(p_ != NULL); \
    CHECK_STR(pn_js(p_, "id", ""), (want_id)); CHECK_STR(pn_js(p_, "key", ""), (want_key)); CHECK_STR(pn_js(p_, "via", ""), (want_via)); } while (0)
static inline const pn_inbox_row_t *row_of(fake_t *f, const char *id) { for (int i = 0; i < BOX(f)->n; i++) if (!strcmp(BOX(f)->rows[i].id, id)) return &BOX(f)->rows[i]; return NULL; }
static inline bool file_has(fake_t *f, const char *path, const char *what)
{
    size_t n = 0; const uint8_t *d = fake_fs_get(f, PN_VOL_DATA, path, &n); size_t k = strlen(what);
    for (size_t i = 0; d && i + k <= n; i++) if (!memcmp(d + i, what, k)) return true;
    return false;
}

/* 背夹自己出的卡 */
static inline pn_m_card_t own(const char *id, uint8_t kind, int64_t show, const char *ref, const char *yes, const char *no)
{
    pn_m_card_t m = { .kind = kind, .pri = 1, .show_at = show, .rev = 1 };
    PN_COPY(m.id, id); PN_COPY(m.ref, ref); PN_COPY(m.yes, yes); PN_COPY(m.no, no); PN_COPY(m.title, "背夹自己的事"); PN_COPY(m.pill, "背夹自己的事");
    if (*ref) m.has |= PN_M_CARD_HAS_REF;
    if (*no) m.has |= PN_M_CARD_HAS_NO;
    return m;
}
