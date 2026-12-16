#include "pn_sheet.h"

int32_t pn_sheet_mid(int32_t now_h) { return LV_MAX(DP(140), DP(PN_H) - PN_SHEET_BOT - now_h - DP(22)); }

void pn_sheet_pq(int32_t st, int32_t mid, int *p, int *q)
{
    *q = (int)LV_CLAMP(0, (mid - st) * 1000 / mid, 1000);
    *p = (int)LV_CLAMP(0, (st - mid) * 1000 / (PN_SHEET_ST_MIN - mid), 1000);
}

int32_t pn_sheet_follow(int32_t st0, int32_t dy)
{
    int32_t st = st0 + dy;
    if (st < 0) return st * 3 / 10;
    if (st > PN_SHEET_ST_MIN) return PN_SHEET_ST_MIN + (st - PN_SHEET_ST_MIN) * 3 / 10;
    return st;
}

pn_sheet_t pn_sheet_target(pn_sheet_t from, int dy)
{
    if (from == PN_SHEET_MID) return dy < -60 ? PN_SHEET_MAX : dy > 60 ? PN_SHEET_MIN : PN_SHEET_MID;
    if (from == PN_SHEET_MAX) return dy > 330 ? PN_SHEET_MIN : dy > 90 ? PN_SHEET_MID : PN_SHEET_MAX;
    return dy < -260 ? PN_SHEET_MAX : dy < -50 ? PN_SHEET_MID : PN_SHEET_MIN;
}
