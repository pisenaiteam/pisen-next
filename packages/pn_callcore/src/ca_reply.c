/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ca_reply.h"

#include <stdlib.h>
#include <string.h>

#include "ca_json.h"

static const char *const k_act[] = {"continue", "end", "transfer"};

ca_reply_st_t ca_reply_parse(const char *text, ca_model_t *m)
{
    memset(m, 0, sizeof(*m));
    m->confidence = -1;
    if (ca_blank(text)) {
        return CA_REPLY_BLANK;
    }
    cJSON *o = ca_json_first(text);
    if (!o) {
        return ca_json_say(text, m->say, sizeof(m->say)) ? CA_REPLY_OK : CA_REPLY_BAD;
    }
    const char *act = ca_json_ptr(o, "action");
    for (int i = 0; act && i < 3; i++) {
        m->act = strcmp(act, k_act[i]) ? m->act : (ca_act_t)i;
    }
    ca_json_str(o, "say", m->say, sizeof(m->say));
    ca_json_str(o, "intent", m->intent, sizeof(m->intent));
    ca_json_str(o, "caller_mood", m->mood, sizeof(m->mood));
    ca_json_str(o, "next", m->next, sizeof(m->next));
    const cJSON *cf = cJSON_GetObjectItemCaseSensitive(o, "confidence");
    const char *cs = ca_json_ptr(o, "confidence");   /* 偶尔给成字符串 "0.8" */
    double c = cJSON_IsNumber(cf) ? cf->valuedouble : cs ? strtod(cs, NULL) : -1;
    m->confidence = c >= 0 && c <= 1 ? (float)c : c > 1 ? 1 : -1;
    m->risk = ca_json_bool(o, "risk", false);
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(o, "notes"), *s = cJSON_GetObjectItemCaseSensitive(n, "sales");
    ca_json_str(n, "caller", m->caller, sizeof(m->caller));
    ca_json_str(n, "purpose", m->purpose, sizeof(m->purpose));
    ca_json_str(n, "urgency", m->urgency, sizeof(m->urgency));
    ca_json_str(n, "category", m->category, sizeof(m->category));
    for (int i = 0; i < CA_SALES_N; i++) {
        ca_json_str(s, ca_dialog_sales_key((ca_sales_item_t)i), m->sales[i], sizeof(m->sales[i]));
    }
    cJSON_Delete(o);
    /* 没话说但要挂断 / 转接：规则那边会补一句；要接着聊却没话说，等于没回 */
    return ca_blank(m->say) && m->act == CA_ACT_LISTEN ? CA_REPLY_BAD : CA_REPLY_OK;
}

ca_reply_t ca_reply_view(const ca_model_t *m)
{
    ca_reply_t r = {.say = m->say, .act = m->act, .intent = m->intent, .confidence = m->confidence, .mood = m->mood, .next = m->next, .risk = m->risk};
    for (int i = 0; i < CA_SALES_N; i++) {
        r.sales[i] = m->sales[i];
    }
    return r;
}

static char *print(cJSON *o)
{
    char *t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return t;
}

/* 换在原来的位置上，键的次序和提示词里的示例一样 */
static void put(cJSON *o, const char *key, const char *val)
{
    if (cJSON_GetObjectItemCaseSensitive(o, key)) {
        cJSON_ReplaceItemInObjectCaseSensitive(o, key, cJSON_CreateString(val));
    } else {
        cJSON_AddStringToObject(o, key, val);
    }
}

char *ca_reply_history(const char *raw, const char *said, ca_act_t act)
{
    cJSON *o = raw ? ca_json_first(raw) : NULL;
    if (!o) {
        o = cJSON_CreateObject();
    }
    put(o, "say", said);
    put(o, "action", k_act[act]);
    return print(o);
}

char *ca_owner_history(const char *said)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "say", said);
    cJSON_AddStringToObject(o, "action", "continue");
    cJSON_AddStringToObject(o, "by", "owner");
    return print(o);
}
