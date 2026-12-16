/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "call_route.h"

#include <string.h>

#include "ca_json.h"

void call_cfg_parse(const cJSON *o, call_cfg_t *c)
{
    const char *when = ca_json_ptr(o, "answer_when");
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(o, "answer_sec"), *v = cJSON_GetObjectItemCaseSensitive(o, "vip_sec");
    *c = (call_cfg_t){.when = !when ? CALL_WHEN_NEVER : !strcmp(when, "busy") ? CALL_WHEN_BUSY : !strcmp(when, "always") ? CALL_WHEN_ALWAYS : CALL_WHEN_NEVER,
                      .answer_sec = ca_json_int_in(a, 1, 60) ? a->valueint : 6,
                      .vip_sec = ca_json_int_in(v, 0, 60) ? v->valueint : 25,
                      .disclose = ca_json_bool(o, "disclose", true),
                      .keep_audio = ca_json_bool(o, "keep_audio", false),
                      .missed_todo = ca_json_bool(o, "missed_todo", true)};
    call_number(ca_json_ptr(o, "relay_no"), c->relay_no, sizeof(c->relay_no));
}

const char *call_tier_name(call_tier_t t)
{
    static const char *const nm[] = {"stranger", "service", "known", "vip", "block"};
    return nm[(unsigned)t < 5 ? t : 0];
}

call_owner_t call_owner_parse(const char *s) { return !s ? CALL_OWNER_FREE : !strcmp(s, "busy") ? CALL_OWNER_BUSY : !strcmp(s, "dnd") ? CALL_OWNER_DND : CALL_OWNER_FREE; }

const char *call_name_relation(const char *name)
{
    static const char *const family[] = {"妈", "爸", "老婆", "老公", "媳妇", "爷爷", "奶奶", "外公", "外婆", "姥姥", "姥爷", "儿子", "女儿",
                                         "闺女", "岳父", "岳母", "婆婆", "丈母娘", NULL};
    static const char *const service[] = {"快递", "外卖", "物业", "师傅", "骑手", "送水", "家政", "维修", "中介", "客服", "前台", NULL};
    static const char *const work[] = {"总", "经理", "老师", "主任", "老板", "同事", "客户", "公司", "律师", NULL};
    const char *e = name ? name + strlen(name) : NULL;
    return !e ? NULL : ca_has(name, e, service) ? "service" : ca_has(name, e, family) ? "family" : ca_has(name, e, work) ? "work" : NULL;
}

static call_tier_t tier_of(const call_person_t *p, const call_persona_t *persona, const char *relation, bool contact)
{
    if (p && p->tier[0]) {
        return !strcmp(p->tier, "vip") ? CALL_TIER_VIP : !strcmp(p->tier, "known") ? CALL_TIER_KNOWN : !strcmp(p->tier, "service") ? CALL_TIER_SERVICE : CALL_TIER_BLOCK;
    }
    if (persona || contact) {
        return !relation ? CALL_TIER_KNOWN : !strcmp(relation, "family") ? CALL_TIER_VIP : !strcmp(relation, "service") ? CALL_TIER_SERVICE
                                          : !strcmp(relation, "stranger") ? CALL_TIER_STRANGER : CALL_TIER_KNOWN;
    }
    return !p ? CALL_TIER_STRANGER : p->scams ? CALL_TIER_BLOCK : p->deliveries >= 2 ? CALL_TIER_SERVICE : CALL_TIER_STRANGER;
}

call_route_t call_route(const call_book_t *b, const call_cfg_t *c, const char *number, const char *name, bool contact, const call_persona_t *persona,
                        call_owner_t owner, int64_t now)
{
    contact = contact && ca_nz(name);
    const call_person_t *p = call_book_person(b, number, contact ? name : NULL);
    const char *relation = persona && persona->relation[0] ? persona->relation : contact ? call_name_relation(name) : NULL;
    call_route_t r = {.tier = tier_of(p, persona, relation, contact), .transfer = owner != CALL_OWNER_DND, .repeat = 1};
    if (p && p->last && now >= p->last && now - p->last <= CALL_REPEAT_S) {
        r.repeat = p->streak + 1;
    }

    static const char *const personas[] = {"neutral", "brisk", "friend", "warm", "calm"};
    r.persona = r.tier == CALL_TIER_KNOWN && relation && !strcmp(relation, "work") ? "work" : personas[r.tier];

    /* 响多久：连着打来的按高一档响，信任不跟着升 */
    call_tier_t ring = r.tier;
    if (r.repeat > 1 && r.tier != CALL_TIER_BLOCK) {
        ring = r.tier >= CALL_TIER_KNOWN ? CALL_TIER_VIP : CALL_TIER_KNOWN;
    }
    int vip = c->vip_sec ? c->vip_sec : -1;
    int known = 2 * c->answer_sec;
    known = vip > 0 && known > vip ? vip : known;
    int sec = c->answer_sec;
    if (ring == CALL_TIER_VIP) {
        sec = vip;
    } else if (ring == CALL_TIER_KNOWN) {
        /* 忙的时候熟人不先响；连着打来的照样先响本人 */
        sec = owner == CALL_OWNER_FREE || r.repeat > 1 ? known : c->answer_sec;
    } else if (ring == CALL_TIER_SERVICE) {
        sec = c->answer_sec < 4 ? c->answer_sec : 4;
        r.from_number = true;
    }
    if (persona && persona->ring_sec >= 0) {
        sec = persona->ring_sec;   /* 本人给这个人单独定过 */
        r.from_number = false;
    }
    bool when = c->when == CALL_WHEN_ALWAYS || (c->when == CALL_WHEN_BUSY && owner != CALL_OWNER_FREE);
    r.wait_ms = !when || sec < 0 || r.tier == CALL_TIER_BLOCK ? -1 : sec * 1000;
    return r;
}
