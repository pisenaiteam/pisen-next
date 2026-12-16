/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ca_time.h"

#include <stdio.h>

#include "ca_text.h"

/* 公历和「1970-01-01 起第几天」互换。把一年当成从 3 月 1 日开始，闰日落在年末，不用逐月判断 */
static int64_t days_of(int y, int m, int d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

ca_tm_t ca_local(int64_t epoch, int tz_min)
{
    int64_t t = epoch + (int64_t)tz_min * 60;
    int64_t days = t / 86400 - (t % 86400 < 0), sec = t - days * 86400;
    int64_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    ca_tm_t r = {
        .mon = (int)(mp < 10 ? mp + 3 : mp - 9),
        .day = (int)(doy - (153 * mp + 2) / 5 + 1),
        .hour = (int)(sec / 3600),
        .min = (int)(sec % 3600 / 60),
        .wday = (int)(((days % 7) + 11) % 7),   /* 1970-01-01 是周四 */
    };
    r.year = (int)(yoe + era * 400) + (r.mon <= 2);
    return r;
}

bool ca_parse_local(const char *s, int tz_min, int64_t *epoch)
{
    int y, mo, d, h, mi, n = 0;
    if (!s || sscanf(s, "%4d-%2d-%2dT%2d:%2d%n", &y, &mo, &d, &h, &mi, &n) != 5 || n != 16 ||
        (s[16] && s[16] != ':') /* 模型偶尔带秒 */ || y < 1970 || mo < 1 || mo > 12 ||
        d < 1 || h < 0 || h > 23 || mi < 0 || mi > 59) {
        return false;
    }
    int64_t t = days_of(y, mo, d) * 86400 + h * 3600 + mi * 60 - (int64_t)tz_min * 60;
    ca_tm_t back = ca_local(t, tz_min);
    if (back.mon != mo || back.day != d) {
        return false;   /* 2 月 30 日 */
    }
    *epoch = t;
    return true;
}

void ca_now_text(int64_t epoch, int tz_min, char *out, size_t cap)
{
    static const char *const wd[] = {"日", "一", "二", "三", "四", "五", "六"};
    ca_tm_t t = ca_local(epoch, tz_min);
    char s[96];
    snprintf(s, sizeof(s), "%d年%d月%d日 星期%s %02d:%02d", t.year, t.mon, t.day, wd[t.wday], t.hour, t.min);
    ca_copy(out, cap, s);
}
