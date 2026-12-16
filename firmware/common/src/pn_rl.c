/* pn_rl.c —— P4 与 C6 之间业务消息的编解码。契约见 common/include/pn_rl.h。
 * P4、C6、模拟器、宿主测试共用，只用标准 C11。 */
#include "pn_rl.h"

#include <string.h>

/* 类型只在这张表里列一次：最短正文 = 定长头的大小，后面允许跟变长数据。 */
static const struct {
    uint8_t     type;
    uint8_t     min;
    const char *name;
} k_types[] = {
    { PN_RL_E_BOOT,         sizeof(pn_rl_boot_t),         "E_BOOT" },
    { PN_RL_E_CONN,         sizeof(pn_rl_conn_t),         "E_CONN" },
    { PN_RL_E_DISC,         sizeof(pn_rl_disc_t),         "E_DISC" },
    { PN_RL_E_MTU,          sizeof(pn_rl_mtu_t),          "E_MTU" },
    { PN_RL_E_ENC,          sizeof(pn_rl_enc_t),          "E_ENC" },
    { PN_RL_E_NUMCMP,       sizeof(pn_rl_numcmp_t),       "E_NUMCMP" },
    { PN_RL_E_SUB,          sizeof(pn_rl_sub_t),          "E_SUB" },
    { PN_RL_E_RX,           sizeof(pn_rl_data_t),         "E_RX" },
    { PN_RL_E_CREDIT,       sizeof(pn_rl_credit_t),       "E_CREDIT" },
    { PN_RL_E_REJECT,       sizeof(pn_rl_reject_t),       "E_REJECT" },
    { PN_RL_E_PAIR_END,     sizeof(pn_rl_pair_end_t),     "E_PAIR_END" },
    { PN_RL_E_NFC_FD,       1,                            "E_NFC_FD" },
    { PN_RL_E_TIME,         sizeof(pn_rl_time_t),         "E_TIME" },
    { PN_RL_E_ALARM,        1,                            "E_ALARM" },
    { PN_RL_E_ANCS_STATE,   1,                            "E_ANCS_STATE" },
    { PN_RL_E_ANCS_NOTIF,   sizeof(pn_rl_ancs_notif_t),   "E_ANCS_NOTIF" },
    { PN_RL_E_ANCS_ATTR,    sizeof(pn_rl_ancs_attr_t),    "E_ANCS_ATTR" },
    { PN_RL_E_ANCS_RESULT,  sizeof(pn_rl_ancs_result_t),  "E_ANCS_RESULT" },
    { PN_RL_E_SLEEP_ACK,    1,                            "E_SLEEP_ACK" },
    { PN_RL_E_STATS,        sizeof(pn_rl_stats_t),        "E_STATS" },
    { PN_RL_E_LOG,          1,                            "E_LOG" },
    { PN_RL_E_DIAG,         sizeof(pn_rl_diag_rsp_t),     "E_DIAG" },
    { PN_RL_C_HELLO,        sizeof(pn_rl_hello_t),        "C_HELLO" },
    { PN_RL_C_TX,           sizeof(pn_rl_data_t),         "C_TX" },
    { PN_RL_C_CACHE,        sizeof(pn_rl_data_t),         "C_CACHE" },
    { PN_RL_C_ADV,          sizeof(pn_rl_adv_t),          "C_ADV" },
    { PN_RL_C_PAIR_WINDOW,  sizeof(pn_rl_pair_window_t),  "C_PAIR_WINDOW" },
    { PN_RL_C_NUMCMP,       sizeof(pn_rl_numcmp_rsp_t),   "C_NUMCMP" },
    { PN_RL_C_SECURITY,     1,                            "C_SECURITY" },
    { PN_RL_C_DISCONNECT,   1,                            "C_DISCONNECT" },
    { PN_RL_C_BOND_CLEAR,   1,                            "C_BOND_CLEAR" },
    { PN_RL_C_ADDR_ROTATE,  0,                            "C_ADDR_ROTATE" },
    { PN_RL_C_CONN_PROFILE, sizeof(pn_rl_conn_profile_t), "C_CONN_PROFILE" },
    { PN_RL_C_TIME_SET,     sizeof(pn_rl_time_t),         "C_TIME_SET" },
    { PN_RL_C_TIME_GET,     0,                            "C_TIME_GET" },
    { PN_RL_C_ALARM_SET,    sizeof(pn_rl_alarm_t),        "C_ALARM_SET" },
    { PN_RL_C_ANCS_ENABLE,  1,                            "C_ANCS_ENABLE" },
    { PN_RL_C_ANCS_GET,     sizeof(pn_rl_ancs_get_t),     "C_ANCS_GET" },
    { PN_RL_C_ANCS_ACT,     sizeof(pn_rl_ancs_act_t),     "C_ANCS_ACT" },
    { PN_RL_C_SLEEP,        1,                            "C_SLEEP" },
    { PN_RL_C_WAKE_ACK,     0,                            "C_WAKE_ACK" },
    { PN_RL_C_BATT,         1,                            "C_BATT" },
    { PN_RL_C_STATS_GET,    0,                            "C_STATS_GET" },
    { PN_RL_C_DIAG,         sizeof(pn_rl_diag_req_t),     "C_DIAG" },
};

static int find(uint8_t type)
{
    for (size_t i = 0; i < sizeof(k_types) / sizeof(k_types[0]); i++) {
        if (k_types[i].type == type) {
            return (int)i;
        }
    }
    return -1;
}

int pn_rl_min_len(uint8_t type)
{
    const int i = find(type);
    return i < 0 ? -1 : k_types[i].min;
}

const char *pn_rl_name(uint8_t type)
{
    const int i = find(type);
    return i < 0 ? "?" : k_types[i].name;
}

size_t pn_rl_pack(uint8_t *out, size_t cap, uint8_t type, uint16_t seq, uint16_t re,
                  const void *body, size_t body_len, const void *body2, size_t body2_len)
{
    const int min = pn_rl_min_len(type);
    if (out == NULL || min < 0 ||
        (body_len > 0 && body == NULL) || (body2_len > 0 && body2 == NULL)) {
        return 0;
    }
    /* 先各自卡上限再相加，免得两个大数加起来回绕 */
    if (body_len > PN_RL_MAX || body2_len > PN_RL_MAX) {
        return 0;
    }
    const size_t len = body_len + body2_len;
    const size_t total = sizeof(pn_rl_hdr_t) + len;
    if (len < (size_t)min || total > PN_RL_MAX || total > cap) {
        return 0;
    }
    const pn_rl_hdr_t h = { PN_RL_VER, type, seq, re, (uint16_t)len };
    memcpy(out, &h, sizeof(h));
    if (body_len > 0) {
        memcpy(out + sizeof(h), body, body_len);
    }
    if (body2_len > 0) {
        memcpy(out + sizeof(h) + body_len, body2, body2_len);
    }
    return total;
}

bool pn_rl_parse(const uint8_t *buf, size_t len, pn_rl_hdr_t *hdr, const uint8_t **body)
{
    pn_rl_hdr_t h;
    if (buf == NULL || len < sizeof(h) || len > PN_RL_MAX) {
        return false;
    }
    memcpy(&h, buf, sizeof(h));     /* buf 不一定对齐 */
    const int min = pn_rl_min_len(h.type);
    if (h.ver != PN_RL_VER || min < 0 || h.len < min || (size_t)h.len != len - sizeof(h)) {
        return false;
    }
    *hdr = h;
    *body = buf + sizeof(h);
    return true;
}
