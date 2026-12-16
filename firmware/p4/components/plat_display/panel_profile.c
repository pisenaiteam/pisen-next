#include "panel_profile.h"
#include <stdio.h>
#include <string.h>

static void add(char *buf, size_t n, int *cnt, const char *name)
{
    size_t used = (buf && n) ? strlen(buf) : 0;
    if (buf && used + 1 < n) snprintf(buf + used, n - used, "%s%s", *cnt ? "、" : "", name);
    (*cnt)++;
}

int panel_missing(const panel_profile_t *p, char *buf, size_t n)
{
    int c = 0;
    if (buf && n) buf[0] = 0;
    bool timing = p->hres && p->vres && p->hsa && p->hbp && p->hfp && p->vsa && p->vbp && p->vfp && p->refresh_dhz;
    if (!p->init.cmds) add(buf, n, &c, "初始化命令");
    if (!timing) add(buf, n, &c, "行场时序");
    if (p->link_fmt == PANEL_FMT_UNKNOWN) add(buf, n, &c, "像素格式");
    if (!p->lanes || !p->lane_mbps) add(buf, n, &c, "通道速率");
    else if (timing && p->link_fmt != PANEL_FMT_UNKNOWN && p->lane_mbps < panel_lane_min_mbps(p))
        add(buf, n, &c, "通道速率（填的数装不下像素）");
    if (!p->cmd_bright || p->bright_bytes < 1 || p->bright_bytes > 2 || !p->bright_max) add(buf, n, &c, "亮度命令格式");
    if (!p->cmd_slpout || !p->cmd_slpin || !p->cmd_dispon || !p->cmd_dispoff) add(buf, n, &c, "睡眠和开关显示命令");
    return c;
}

uint32_t panel_pclk_khz(const panel_profile_t *p)
{
    uint64_t total = (uint64_t)(p->hres + p->hsa + p->hbp + p->hfp) * (p->vres + p->vsa + p->vbp + p->vfp);
    return (uint32_t)(total * p->refresh_dhz / 10000);
}

uint32_t panel_lane_min_mbps(const panel_profile_t *p)
{
    uint32_t bpp = p->link_fmt == PANEL_FMT_RGB565 ? 16 : 24;
    uint32_t kbps = panel_pclk_khz(p) * bpp / (p->lanes ? p->lanes : 1);
    return (kbps + 999) / 1000;
}

uint8_t panel_bright(const panel_profile_t *p, uint8_t pct, uint8_t out[2])
{
    if (pct > 100) pct = 100;
    uint32_t v = ((uint32_t)pct * p->bright_max + 50) / 100;
    if (pct && !v) v = 1;
    if (p->bright_bytes == 2) { out[0] = (uint8_t)(v >> 8); out[1] = (uint8_t)v; return 2; }
    out[0] = (uint8_t)v;
    return 1;
}
