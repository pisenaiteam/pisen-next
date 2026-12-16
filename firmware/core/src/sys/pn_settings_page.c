/*
 * pn_settings_page.c —— 设置、设备与账号、关于，三页写什么。
 * 一行 432 宽，副文案只有一行：什么都不带放得下 17 个字，带箭头 16 个，带开关 13 个，右边有值还要再少。写长了会被截掉（测试里核对）。
 */
#include "pn_sys_i.h"
#include <string.h>

#define ASK(in) (-(in))                    /* 点了直接发这个意图，见 pn_model.h 里 arg 的说明 */

pn_row_vm_t *pn_row_add(pn_row_vm_t *rows, uint8_t *n, int cap, uint8_t kind, uint8_t icon, const char *id, int arg, const char *title)
{
    pn_row_vm_t *r = &rows[*n < cap ? (*n)++ : cap - 1];
    memset(r, 0, sizeof *r);
    r->kind = kind; r->icon = icon; r->arg = (int16_t)arg;
    PN_COPY(r->id, id); PN_COPY(r->title, title);
    return r;
}
static pn_row_vm_t *add(pn_list_vm_t *l, uint8_t kind, uint8_t icon, const char *id, int arg, const char *title) { return pn_row_add(l->rows, &l->n, PN_LIST_MAX, kind, icon, id, arg, title); }

static void head(pn_list_vm_t *l, const char *t) { add(l, PN_ROW_HEADER, 0, t, 0, t); }
static void sw(pn_list_vm_t *l, uint8_t icon, const char *id, int set_id, bool on, const char *title, const char *sub)
{
    pn_row_vm_t *r = add(l, PN_ROW_SWITCH, icon, id, set_id, title);
    r->on = on;
    PN_COPY(r->sub, sub);
}
static void slide(pn_list_vm_t *l, uint8_t icon, const char *id, int set_id, uint8_t pct, const char *title)
{
    pn_row_vm_t *r = add(l, PN_ROW_SLIDER, icon, id, set_id, title);
    r->pct = pct;
    PN_FMT(r->value, "%u%%", pct);
}
static void info(pn_list_vm_t *l, uint8_t icon, const char *id, const char *title, const char *value, const char *sub)
{
    pn_row_vm_t *r = add(l, PN_ROW_PLAIN, icon, id, 0, title);
    PN_COPY(r->value, value);
    PN_COPY(r->sub, sub);
}

static const char *or_(const char *s, const char *none) { return s[0] ? s : none; }

/* 通知共享是 iPhone 的系统开关，别的手机由 App 自己转过来。没连着时不知道对面是什么手机，就不写 */
static bool is_iphone(pn_core_t *c) { return pn_link_platform(c) == PNE_PLATFORM_IOS; }

static const char *acct_line(pn_core_t *c)
{
    if (!pn_bound(c)) return "还没绑定";
    if (is_iphone(c) && pn_ancs_now(c) == PN_ANCS_DENIED) return "已绑定 · 通知没开";
    return is_iphone(c) && pn_ancs_now(c) == PN_ANCS_READY ? "账号、蓝牙、通知共享都绑好了" : "账号和蓝牙都绑好了";
}

static void net_line(pn_core_t *c, char out[PN_S_NAME])
{
    const pn_m_net_t *n = pn_net(c);
    if (!pn_set(c)->wifi_on) pn_copy(out, "已关", PN_S_NAME);
    else if (n->st == PNE_WIFI_ST_UP) pn_copy(out, n->ssid, PN_S_NAME);
    else pn_copy(out, n->st == PNE_WIFI_ST_CONNECTING ? "正在连" : "没连上", PN_S_NAME);
}

static void fs_line(pn_core_t *c, char out[PN_S_NAME])
{
    const pn_m_fs_info_t *f = pn_fs(c); char t[PN_S_SHORT];
    switch (f->st) {
    case PNE_FS_STATE_OK: case PNE_FS_STATE_OFF: case PNE_FS_STATE_BUSY:
        pn_fmt_span(t, sizeof t, f->free_min);
        pn_fmt(out, PN_S_NAME, "还能录 %s", t);
        break;
    case PNE_FS_STATE_USB: pn_copy(out, "电脑在用", PN_S_NAME); break;
    default: pn_copy(out, "用不了", PN_S_NAME); break;
    }
}

static void settings(pn_core_t *c, pn_list_vm_t *l)
{
    const pn_m_settings_t *v = pn_set(c); pn_row_vm_t *r; char t[PN_S_HINT];
    PN_COPY(l->title, "设置");
    PN_COPY(add(l, PN_ROW_NAV, PN_IC_LINK, "account", PN_PG_ACCOUNT, "设备与账号")->sub, acct_line(c));

    head(l, "安静");
    sw(l, PN_IC_MOON, "dnd", PN_SET_DND, v->dnd, "勿扰", "只留来电，其他提醒先收着");
    PN_FMT(t, "%02u:%02u 到 %02u:%02u 不提醒", v->night_from / 60, v->night_from % 60, v->night_to / 60, v->night_to % 60);
    sw(l, PN_IC_CLOCK, "night", PN_SET_NIGHT, v->night, "夜间安静", t);

    head(l, "显示");
    slide(l, PN_IC_SUN, "bri", PN_SET_BRI, v->bri, "亮度");
    PN_FMT(t, "主页 %u 秒，其他页 %u 秒", v->off_home_s, v->off_page_s);
    sw(l, PN_IC_POWER, "auto_off", PN_SET_AUTO_OFF, v->auto_off, "自动熄屏", v->auto_off ? t : "关着会比较费电");
    sw(l, PN_IC_STAR, "aod", PN_SET_AOD, v->aod, "熄屏常显", "只亮时间和下一件事");
    sw(l, PN_IC_PLAY, "reduce", PN_SET_REDUCE, v->reduce, "减少动态效果", "打开后功能不受影响");

    head(l, "声音和振动");
    slide(l, PN_IC_VOL, "vol", PN_SET_VOL, v->vol, "播报音量");
    slide(l, PN_IC_PHONE, "call_vol", PN_SET_CALL_VOL, v->call_vol, "通话音量");
    sw(l, PN_IC_SPARK, "say_reply", PN_SET_SAY_REPLY, v->say_reply, "朗读回复", "说完话，把结果读出来");
    sw(l, PN_IC_BELL, "haptic", PN_SET_HAPTIC, v->haptic, "振动", "关掉后，来电和提醒都不振");

    head(l, "录音");
    sw(l, PN_IC_UPLOAD, "rec_sync", PN_SET_REC_SYNC, v->rec_sync, "录完传到手机", "连着手机时自动传");
    sw(l, PN_IC_MIC, "caption", PN_SET_CAPTION, v->caption, "录音时显示字幕", v->cloud_ok ? "连着手机时才有" : "要先同意录音上云");
    sw(l, PN_IC_SHIELD, "cloud_ok", PN_SET_CLOUD_OK, v->cloud_ok, "同意录音上云", "转文字、写纪要要用到");
    sw(l, PN_IC_DISK, "auto_clean", PN_SET_AUTO_CLEAN, v->auto_clean, "自动清理", "快满时只清已传到手机的");

    head(l, "提醒");
    PN_FMT(t, "开始前 %u 分钟叫你", v->join_before_min);
    sw(l, PN_IC_VIDEO, "push_join", PN_SET_PUSH_JOIN, v->push_join, "开会", v->join_before_min ? t : "到点叫你");
    sw(l, PN_IC_CAR, "push_ride", PN_SET_PUSH_RIDE, v->push_ride, "叫车", "按路上的时间算好出发点");
    sw(l, PN_IC_PLANE, "push_price", PN_SET_PUSH_PRICE, v->push_price, "机票比价", "有更合适的就告诉你");
    sw(l, PN_IC_CHECK, "push_todo", PN_SET_PUSH_TODO, v->push_todo, "待办", "到点提醒一次");

    head(l, "更多");
    PN_COPY(add(l, PN_ROW_NAV, PN_IC_PHONE, "call_set", PN_PG_CALL_SET, "来电")->value, pn_set_call(c)->popup ? "会弹出来" : "不弹出来");
    net_line(c, add(l, PN_ROW_NAV, PN_IC_WIFI, "wifi", PN_PG_WIFI, "网络")->value);
    fs_line(c, add(l, PN_ROW_NAV, PN_IC_FOLDER, "storage", PN_PG_STORAGE, "存储")->value);
    PN_COPY(add(l, PN_ROW_NAV, PN_IC_GEAR, "about", PN_PG_ABOUT, "关于")->value, pn_fw(c)->p4);
    r = add(l, PN_ROW_NAV, PN_IC_POWER, "power", ASK(PN_IN_POWER_ASK), "关机");
    PN_COPY(r->sub, "也可以两个键一起按 2 秒");
}

static void account(pn_core_t *c, pn_list_vm_t *l)
{
    const pn_ident_t *id = pn_ident(c); bool bound = pn_bound(c); pn_row_vm_t *r;
    PN_COPY(l->title, "设备与账号");
    PN_COPY(l->sub, bound ? "账号和蓝牙绑好就能用；解绑时一起清掉" : "还没绑定。在手机 App 里添加这台背夹");
    info(l, PN_IC_CARD, "acct", "账号", bound ? or_(id->acct, "已绑定") : "没绑定", "");
    r = add(l, PN_ROW_PLAIN, PN_IC_BT, "phone", 0, "蓝牙");
    PN_COPY(r->value, !bound ? "没配对" : pn_linked(c) ? "连着" : "没连上");
    if (bound) PN_FMT(r->sub, "%s · 加密配对", or_(id->phone, "手机"));
    if (bound && is_iphone(c)) {
        uint8_t a = pn_ancs_now(c);
        info(l, PN_IC_BELL, "ancs", "通知共享", a == PN_ANCS_READY ? "允许" : a == PN_ANCS_DENIED ? "没开" : "没连上",
             a == PN_ANCS_DENIED ? "在蓝牙设置里打开共享系统通知" : "来电和未接电话靠它");
        if (a == PN_ANCS_DENIED) l->rows[l->n - 1].tone = PN_TONE_WARN;
    }
    r = add(l, PN_ROW_PLAIN, PN_IC_CHIP, "device", 0, "设备编号");
    PN_COPY(r->value, id->device_id);
    if (bound) info(l, PN_IC_LOCK, "unbind", "解绑", "", "要在手机 App 里解，背夹上解不了");
    r = add(l, PN_ROW_NAV, PN_IC_RESET, "reset", ASK(PN_IN_RESET_ASK), "恢复出厂");
    PN_COPY(r->sub, "清掉绑定和数据，要按住右键 5 秒");
    r->tone = PN_TONE_WARN;
}

static void about(pn_core_t *c, pn_list_vm_t *l)
{
    const pn_m_fw_t *fw = pn_fw(c); const pn_core_cfg_t *cfg = pn_cfg(c); const pn_ident_t *id = pn_ident(c); pn_row_vm_t *r; char t[PN_S_NAME];
    PN_COPY(l->title, "关于");
    PN_COPY(l->foot, "升级在手机 App 里做，录音和设置不会丢");
    r = add(l, PN_ROW_VALUE, PN_IC_GEAR, "version", ASK(PN_IN_VERSION_TAP), "版本");
    PN_COPY(r->value, or_(fw->p4, "不知道"));
    info(l, PN_IC_BT, "fw_c6", "无线", or_(fw->c6, "没回应"), "");
    info(l, PN_IC_STAR, "fw_res", "字库和图标", or_(fw->res, "没装"), "");
    PN_FMT(t, "%s · %s", cfg->model ? cfg->model : "", cfg->hw ? cfg->hw : "");
    info(l, PN_IC_CHIP, "model", "型号", t, "");
    info(l, PN_IC_CARD, "device", "设备编号", id->device_id, id->dev ? "开发板，没写编号" : "");
    int b = pn_batt(c);
    if (b >= 0) PN_FMT(t, "%d%%", b);
    info(l, PN_IC_BOLT, "batt", "电量", b >= 0 ? t : "没测到", pn_ext_power(c) ? "接着电源" : "在用电池");
    int64_t e = pn_epoch(c);
    if (e) pn_fmt_date(t, sizeof t, e, pn_tz(c));
    info(l, PN_IC_CLOCK, "time", "日期", e ? t : "还没对时", e ? "" : "连上手机会自动对时");
    info(l, PN_IC_SHIELD, "privacy", "隐私", "", pn_set(c)->cloud_ok ? "录音会经手机上云转文字，可以关" : "录音只在背夹和你的手机里");
}

void pn_settings_fill(pn_core_t *c, pn_list_vm_t *l, pn_page_t page)
{
    uint32_t rev = l->rev;
    memset(l, 0, sizeof *l);                /* 这块地方几页共用，上一页的行不能留下来 */
    l->rev = rev;
    if (page == PN_PG_SETTINGS) settings(c, l);
    else if (page == PN_PG_ACCOUNT) account(c, l);
    else about(c, l);
}
