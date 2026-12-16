/* pn_views.c —— 页面、弹层总表。加页面：在 pn_model.h 加枚举，在这里加一行，再在 pages/ 或 overlays/ 放一个同名文件 */
#include "pn_ui_int.h"

#define PAGES(X) \
    X(BOOT, boot) X(DOWN, down) X(ONBOARD, onboard) X(PAIR, pair) X(HOME, home) X(INBOX, inbox) \
    X(INBOX_DONE, inbox_done) X(AGENDA, agenda) X(RECORDS, records) X(RECORD, record) X(MEET, meet) \
    X(REC, rec) X(MINUTES, minutes) X(TEXT, text) X(APPS, apps) X(SETTINGS, settings) X(ACCOUNT, account) \
    X(WIFI, wifi) X(CALL_SET, call_set) X(STORAGE, storage) X(FILES, files) X(ABOUT, about) X(DIAG, diag) \
    X(OTA, ota) X(BADGE, badge) X(SHOWCARD, showcard) X(CALL, call) X(AOD, aod) X(NOTICE, notice)
#define OVERLAYS(X) \
    X(CARD, card) X(JOIN, join) X(RIDE, ride) X(PRICE, price) X(AI, ai) X(CC, cc) X(ACT, act) \
    X(CONFIRM, confirm) X(REJECT, reject)

#define X(e, s) extern const pn_view_def_t pn_pg_##s;
PAGES(X)
#undef X
#define X(e, s) extern const pn_view_def_t pn_ov_##s;
OVERLAYS(X)
#undef X

static const pn_view_def_t *const PG[PN_PG_COUNT] = {
#define X(e, s) [PN_PG_##e] = &pn_pg_##s,
    PAGES(X)
#undef X
};
static const pn_view_def_t *const OV[PN_OV_COUNT] = {
#define X(e, s) [PN_OV_##e] = &pn_ov_##s,
    OVERLAYS(X)
#undef X
};

const pn_view_def_t *pn_page_def(pn_page_t p) { return (unsigned)p < PN_PG_COUNT ? PG[p] : NULL; }
const pn_view_def_t *pn_overlay_def(pn_overlay_t o) { return (unsigned)o < PN_OV_COUNT ? OV[o] : NULL; }
