/* 由 protocol/gen.py 生成，不要手改。 */
#include "pn_proto_gen.h"
#include <string.h>
#include <stdlib.h>

static bool gen_num(const cJSON *v, double lo, double hi) { return cJSON_IsNumber(v) && v->valuedouble >= lo && v->valuedouble <= hi; }
/* 按 UTF-8 边界截断，不会留下半个汉字 */
static bool gen_str(const cJSON *v, char *out, size_t cap)
{
    if (!cJSON_IsString(v)) return false;
    size_t n = strlen(v->valuestring);
    if (n >= cap) { n = cap - 1; while (n > 0 && ((unsigned char)v->valuestring[n] & 0xC0) == 0x80) n--; }
    memcpy(out, v->valuestring, n); out[n] = 0; return true;
}
static int gen_nib(char ch) { return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1; }
static bool gen_hex(const cJSON *v, uint8_t *out, size_t n)
{
    if (!cJSON_IsString(v) || strlen(v->valuestring) != n * 2) return false;
    for (size_t i = 0; i < n; i++) { int a = gen_nib(v->valuestring[2 * i]), b = gen_nib(v->valuestring[2 * i + 1]); if (a < 0 || b < 0) return false; out[i] = (uint8_t)(a << 4 | b); }
    return true;
}
static cJSON *gen_hex_new(const uint8_t *in, size_t n)
{
    static const char d[] = "0123456789abcdef"; char s[2 * 64 + 1];
    if (n > 64) return cJSON_CreateString("");
    for (size_t i = 0; i < n; i++) { s[2 * i] = d[in[i] >> 4]; s[2 * i + 1] = d[in[i] & 15]; }
    s[2 * n] = 0; return cJSON_CreateString(s);
}

static const char *const en_platform[] = { "other", "ios", "android", "macos", "cloud", "factory" };
static const char *const en_event_kind[] = { "other", "online", "place", "travel" };
static const char *const en_resp[] = { "none", "accepted", "declined", "tentative" };
static const char *const en_todo_state[] = { "open", "done", "dismissed", "deleted" };
static const char *const en_repeat[] = { "none", "daily", "workday", "weekly", "monthly" };
static const char *const en_src_type[] = { "manual", "calendar", "minutes", "voice", "call", "dingtalk", "reminder", "message" };
static const char *const en_action_type[] = { "none", "join", "record", "ride", "navigate", "callback", "price", "open_phone", "badge", "open_rec", "open_todo", "todo_done", "todo_later", "wifi", "ota" };
static const char *const en_card_kind[] = { "info", "join", "ride", "price", "todo", "call", "resume", "ota", "storage" };
static const char *const en_card_state[] = { "pending", "shown", "done", "skipped", "expired", "withdrawn" };
static const char *const en_card_key[] = { "later", "yes", "no", "expire", "chip" };
static const char *const en_via[] = { "key", "touch", "voice", "auto" };
static const char *const en_act_st[] = { "accepted", "running", "handed_off", "submitted", "success", "unknown", "failed", "need_phone", "need_confirm" };
static const char *const en_run[] = { "none", "ding_join", "ding_accept", "ding_decline", "ride_estimate", "ride_order", "ride_cancel", "ride_open", "ride_check", "price_query", "price_pick", "nav", "callback", "open_phone", "resume_do", "resume_drop", "rec_retry" };
static const char *const en_ride_st[] = { "none", "estimate", "expired", "submit", "match", "called", "arrived", "trip", "pay", "cancelled", "unknown", "phone" };
static const char *const en_price_st[] = { "none", "querying", "ready", "partial", "empty", "handed", "expired" };
static const char *const en_talk_who[] = { "ai", "me", "sys" };
static const char *const en_ai_phase[] = { "thinking", "partial", "result", "fail", "need_confirm" };
static const char *const en_voice_kind[] = { "ask", "note", "edit", "memo", "listen", "call_note", "caption" };
static const char *const en_poke_why[] = { "cal_refresh", "ride_poll", "meeting_check", "upload", "time", "card" };
static const char *const en_rec_kind[] = { "meeting", "memo", "chat", "call" };
static const char *const en_rec_state[] = { "recording", "saved", "uploading", "transcribing", "summarizing", "ready", "failed", "trashed", "deleted" };
static const char *const en_rec_end[] = { "user", "storage_full", "low_batt", "thermal", "limit", "power_loss", "power_off", "unbind", "error" };
static const char *const en_rec_do[] = { "start", "stop", "mark", "cancel" };
static const char *const en_mark_kind[] = { "mark", "note", "gap", "pause", "resume", "call" };
static const char *const en_audio_where[] = { "clip", "both", "phone", "none" };
static const char *const en_fs_kind[] = { "rec", "memo", "call", "export", "log", "trash" };
static const char *const en_fs_state[] = { "ok", "off", "busy", "usb", "fault", "none" };
static const char *const en_xfer_src[] = { "rec", "memo", "call", "export", "log", "trash", "crash" };
static const char *const en_ota_target[] = { "p4", "c6", "res" };
static const char *const en_ota_st[] = { "idle", "receiving", "verifying", "ready", "applying", "trial", "done", "failed" };
static const char *const en_wifi_st[] = { "off", "idle", "connecting", "up", "failed" };
static const char *const en_call_backend[] = { "none", "ancs", "phone", "relay", "sim" };
static const char *const en_call_phase[] = { "idle", "ringing", "handoff", "ai", "owner", "ended" };
static const char *const en_call_by[] = { "none", "owner", "ai" };
static const char *const en_call_reason[] = { "none", "remote", "local", "rejected", "missed", "handed_over", "lost", "guess" };
static const char *const en_call_who[] = { "peer", "ai", "owner" };
static const char *const en_call_cmd[] = { "none", "answer", "reject", "handoff", "hangup", "takeover", "say", "mode", "listen", "silence", "note", "callback", "todo_accept", "dismiss", "speaker" };
static const char *const en_call_when[] = { "never", "busy", "always" };
static const char *const en_play_kind[] = { "reply", "call", "rec", "tone" };
static const char *const en_play_st[] = { "started", "done", "stopped", "failed" };
static const char *const en_diag_st[] = { "none", "pass", "fail", "absent", "skip", "human", "running" };
static const char *const en_diag_suite[] = { "quick", "full", "factory", "audio", "display", "radio", "storage", "chain", "aging" };
static const char *const en_layer[] = { "none", "hardware", "firmware", "link", "app", "network", "cloud", "config", "user" };
static const char *const en_bind_st[] = { "unbound", "pending", "bound", "unbinding" };
static const char *const en_ended_why[] = { "none", "unbind", "reset" };
static const char *const en_boot_why[] = { "power_on", "wake_deep", "soft", "panic", "wdt", "brownout", "ota" };
static const char *const en_lan_st[] = { "off", "ready" };
static const char *const en_usb_mode[] = { "normal", "drive" };
static const struct { const char *const *v; int n; } en_all[] = { { en_platform, 6 }, { en_event_kind, 4 }, { en_resp, 4 }, { en_todo_state, 4 }, { en_repeat, 5 }, { en_src_type, 8 }, { en_action_type, 15 }, { en_card_kind, 9 }, { en_card_state, 6 }, { en_card_key, 5 }, { en_via, 4 }, { en_act_st, 9 }, { en_run, 17 }, { en_ride_st, 12 }, { en_price_st, 7 }, { en_talk_who, 3 }, { en_ai_phase, 5 }, { en_voice_kind, 7 }, { en_poke_why, 6 }, { en_rec_kind, 4 }, { en_rec_state, 9 }, { en_rec_end, 9 }, { en_rec_do, 4 }, { en_mark_kind, 6 }, { en_audio_where, 4 }, { en_fs_kind, 6 }, { en_fs_state, 6 }, { en_xfer_src, 7 }, { en_ota_target, 3 }, { en_ota_st, 8 }, { en_wifi_st, 5 }, { en_call_backend, 5 }, { en_call_phase, 6 }, { en_call_by, 3 }, { en_call_reason, 8 }, { en_call_who, 3 }, { en_call_cmd, 15 }, { en_call_when, 3 }, { en_play_kind, 4 }, { en_play_st, 4 }, { en_diag_st, 7 }, { en_diag_suite, 9 }, { en_layer, 9 }, { en_bind_st, 4 }, { en_ended_why, 3 }, { en_boot_why, 7 }, { en_lan_st, 2 }, { en_usb_mode, 2 } };
const char *pn_enum_str(pn_enum_id_t e, int v) { if ((int)e < 0 || e >= PN_EN__N) return ""; return en_all[e].v[v >= 0 && v < en_all[e].n ? v : 0]; }
int pn_enum_from(pn_enum_id_t e, const char *s) { if ((int)e < 0 || e >= PN_EN__N || !s) return 0; for (int i = 0; i < en_all[e].n; i++) if (!strcmp(en_all[e].v[i], s)) return i; return 0; }
bool pn_enum_known(pn_enum_id_t e, const char *s) { if ((int)e < 0 || e >= PN_EN__N || !s) return false; for (int i = 0; i < en_all[e].n; i++) if (!strcmp(en_all[e].v[i], s)) return true; return false; }
const char *const PN_CAP_NAMES[13] = { "sd", "screen", "touch", "nfc", "mic", "spk", "wifi", "ancs", "lan", "usb_drive", "sleep_light", "sleep_deep", "local_issuer" };

const char *pn_m_revs_dec(const cJSON *j, pn_m_revs_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "cal");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "cal"; o->cal = (uint32_t)v->valuedouble; } else return "cal";
    v = cJSON_GetObjectItemCaseSensitive(j, "todo");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "todo"; o->todo = (uint32_t)v->valuedouble; } else return "todo";
    v = cJSON_GetObjectItemCaseSensitive(j, "set");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "set"; o->set = (uint32_t)v->valuedouble; } else return "set";
    v = cJSON_GetObjectItemCaseSensitive(j, "badge");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "badge"; o->badge = (uint32_t)v->valuedouble; } else return "badge";
    v = cJSON_GetObjectItemCaseSensitive(j, "call");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "call"; o->call = (uint32_t)v->valuedouble; } else return "call";
    return NULL;
}

cJSON *pn_m_revs_enc(const pn_m_revs_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "cal", cJSON_CreateNumber((double)i->cal));
    cJSON_AddItemToObject(j, "todo", cJSON_CreateNumber((double)i->todo));
    cJSON_AddItemToObject(j, "set", cJSON_CreateNumber((double)i->set));
    cJSON_AddItemToObject(j, "badge", cJSON_CreateNumber((double)i->badge));
    cJSON_AddItemToObject(j, "call", cJSON_CreateNumber((double)i->call));
    return j;
}

const char *pn_m_src_dec(const cJSON *j, pn_m_src_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "type");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "type"; o->type = (uint8_t)pn_enum_from(PN_EN_SRC_TYPE, v->valuestring); } else return "type";
    v = cJSON_GetObjectItemCaseSensitive(j, "ref");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ref, sizeof o->ref)) return "ref"; o->has |= PN_M_SRC_HAS_REF; }
    v = cJSON_GetObjectItemCaseSensitive(j, "at_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "at_ms"; o->at_ms = (uint32_t)v->valuedouble; o->has |= PN_M_SRC_HAS_AT_MS; }
    v = cJSON_GetObjectItemCaseSensitive(j, "who");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->who, sizeof o->who)) return "who"; o->has |= PN_M_SRC_HAS_WHO; }
    return NULL;
}

cJSON *pn_m_src_enc(const pn_m_src_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "type", cJSON_CreateString(pn_enum_str(PN_EN_SRC_TYPE, i->type)));
    if (i->has & PN_M_SRC_HAS_REF) cJSON_AddItemToObject(j, "ref", cJSON_CreateString(i->ref));
    if (i->has & PN_M_SRC_HAS_AT_MS) cJSON_AddItemToObject(j, "at_ms", cJSON_CreateNumber((double)i->at_ms));
    if (i->has & PN_M_SRC_HAS_WHO) cJSON_AddItemToObject(j, "who", cJSON_CreateString(i->who));
    return j;
}

const char *pn_m_action_dec(const cJSON *j, pn_m_action_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "type");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "type"; o->type = (uint8_t)pn_enum_from(PN_EN_ACTION_TYPE, v->valuestring); } else return "type";
    v = cJSON_GetObjectItemCaseSensitive(j, "label");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->label, sizeof o->label)) return "label"; o->has |= PN_M_ACTION_HAS_LABEL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "arg");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->arg, sizeof o->arg)) return "arg"; o->has |= PN_M_ACTION_HAS_ARG; }
    return NULL;
}

cJSON *pn_m_action_enc(const pn_m_action_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "type", cJSON_CreateString(pn_enum_str(PN_EN_ACTION_TYPE, i->type)));
    if (i->has & PN_M_ACTION_HAS_LABEL) cJSON_AddItemToObject(j, "label", cJSON_CreateString(i->label));
    if (i->has & PN_M_ACTION_HAS_ARG) cJSON_AddItemToObject(j, "arg", cJSON_CreateString(i->arg));
    return j;
}

const char *pn_m_event_dec(const cJSON *j, pn_m_event_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "start");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "start"; o->start = (int64_t)v->valuedouble; } else return "start";
    v = cJSON_GetObjectItemCaseSensitive(j, "end");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "end"; o->end = (int64_t)v->valuedouble; } else return "end";
    v = cJSON_GetObjectItemCaseSensitive(j, "all_day");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "all_day"; o->all_day = cJSON_IsTrue(v); o->has |= PN_M_EVENT_HAS_ALL_DAY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_EVENT_KIND, v->valuestring); o->has |= PN_M_EVENT_HAS_KIND; }
    v = cJSON_GetObjectItemCaseSensitive(j, "place");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->place, sizeof o->place)) return "place"; o->has |= PN_M_EVENT_HAS_PLACE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "people");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "people"; o->people = (uint16_t)v->valuedouble; o->has |= PN_M_EVENT_HAS_PEOPLE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "who");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->who, sizeof o->who)) return "who"; o->has |= PN_M_EVENT_HAS_WHO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "resp");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "resp"; o->resp = (uint8_t)pn_enum_from(PN_EN_RESP, v->valuestring); o->has |= PN_M_EVENT_HAS_RESP; }
    v = cJSON_GetObjectItemCaseSensitive(j, "join");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "join"; o->join = cJSON_IsTrue(v); o->has |= PN_M_EVENT_HAS_JOIN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "cancelled");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "cancelled"; o->cancelled = cJSON_IsTrue(v); o->has |= PN_M_EVENT_HAS_CANCELLED; }
    v = cJSON_GetObjectItemCaseSensitive(j, "hint");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->hint, sizeof o->hint)) return "hint"; o->has |= PN_M_EVENT_HAS_HINT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "act");
    if (v && !cJSON_IsNull(v)) { if (pn_m_action_dec(v, &o->act)) return "act"; o->has |= PN_M_EVENT_HAS_ACT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "ride");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "ride"; o->ride = cJSON_IsTrue(v); o->has |= PN_M_EVENT_HAS_RIDE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "met");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->met, sizeof o->met)) return "met"; o->has |= PN_M_EVENT_HAS_MET; }
    return NULL;
}

cJSON *pn_m_event_enc(const pn_m_event_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    cJSON_AddItemToObject(j, "start", cJSON_CreateNumber((double)i->start));
    cJSON_AddItemToObject(j, "end", cJSON_CreateNumber((double)i->end));
    if (i->has & PN_M_EVENT_HAS_ALL_DAY) cJSON_AddItemToObject(j, "all_day", cJSON_CreateBool(i->all_day));
    if (i->has & PN_M_EVENT_HAS_KIND) cJSON_AddItemToObject(j, "kind", cJSON_CreateString(pn_enum_str(PN_EN_EVENT_KIND, i->kind)));
    if (i->has & PN_M_EVENT_HAS_PLACE) cJSON_AddItemToObject(j, "place", cJSON_CreateString(i->place));
    if (i->has & PN_M_EVENT_HAS_PEOPLE) cJSON_AddItemToObject(j, "people", cJSON_CreateNumber((double)i->people));
    if (i->has & PN_M_EVENT_HAS_WHO) cJSON_AddItemToObject(j, "who", cJSON_CreateString(i->who));
    if (i->has & PN_M_EVENT_HAS_RESP) cJSON_AddItemToObject(j, "resp", cJSON_CreateString(pn_enum_str(PN_EN_RESP, i->resp)));
    if (i->has & PN_M_EVENT_HAS_JOIN) cJSON_AddItemToObject(j, "join", cJSON_CreateBool(i->join));
    if (i->has & PN_M_EVENT_HAS_CANCELLED) cJSON_AddItemToObject(j, "cancelled", cJSON_CreateBool(i->cancelled));
    if (i->has & PN_M_EVENT_HAS_HINT) cJSON_AddItemToObject(j, "hint", cJSON_CreateString(i->hint));
    if (i->has & PN_M_EVENT_HAS_ACT) cJSON_AddItemToObject(j, "act", pn_m_action_enc(&i->act));
    if (i->has & PN_M_EVENT_HAS_RIDE) cJSON_AddItemToObject(j, "ride", cJSON_CreateBool(i->ride));
    if (i->has & PN_M_EVENT_HAS_MET) cJSON_AddItemToObject(j, "met", cJSON_CreateString(i->met));
    return j;
}

const char *pn_m_todo_dec(const cJSON *j, pn_m_todo_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "note");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->note, sizeof o->note)) return "note"; o->has |= PN_M_TODO_HAS_NOTE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "due");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "due"; o->due = (int64_t)v->valuedouble; o->has |= PN_M_TODO_HAS_DUE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "all_day");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "all_day"; o->all_day = cJSON_IsTrue(v); o->has |= PN_M_TODO_HAS_ALL_DAY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "remind_at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "remind_at"; o->remind_at = (int64_t)v->valuedouble; o->has |= PN_M_TODO_HAS_REMIND_AT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "snooze_until");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "snooze_until"; o->snooze_until = (int64_t)v->valuedouble; o->has |= PN_M_TODO_HAS_SNOOZE_UNTIL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "state");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "state"; o->state = (uint8_t)pn_enum_from(PN_EN_TODO_STATE, v->valuestring); } else return "state";
    v = cJSON_GetObjectItemCaseSensitive(j, "done_at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "done_at"; o->done_at = (int64_t)v->valuedouble; o->has |= PN_M_TODO_HAS_DONE_AT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "created_at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "created_at"; o->created_at = (int64_t)v->valuedouble; } else return "created_at";
    v = cJSON_GetObjectItemCaseSensitive(j, "updated_at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "updated_at"; o->updated_at = (int64_t)v->valuedouble; } else return "updated_at";
    v = cJSON_GetObjectItemCaseSensitive(j, "src");
    if (v && !cJSON_IsNull(v)) { if (pn_m_src_dec(v, &o->src)) return "src"; o->has |= PN_M_TODO_HAS_SRC; }
    v = cJSON_GetObjectItemCaseSensitive(j, "assignee");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->assignee, sizeof o->assignee)) return "assignee"; o->has |= PN_M_TODO_HAS_ASSIGNEE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "action");
    if (v && !cJSON_IsNull(v)) { if (pn_m_action_dec(v, &o->action)) return "action"; o->has |= PN_M_TODO_HAS_ACTION; }
    v = cJSON_GetObjectItemCaseSensitive(j, "pri");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "pri"; o->pri = (uint8_t)v->valuedouble; o->has |= PN_M_TODO_HAS_PRI; }
    v = cJSON_GetObjectItemCaseSensitive(j, "repeat");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "repeat"; o->repeat = (uint8_t)pn_enum_from(PN_EN_REPEAT, v->valuestring); o->has |= PN_M_TODO_HAS_REPEAT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "reminded_at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "reminded_at"; o->reminded_at = (int64_t)v->valuedouble; o->has |= PN_M_TODO_HAS_REMINDED_AT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; o->has |= PN_M_TODO_HAS_REV; }
    v = cJSON_GetObjectItemCaseSensitive(j, "g_text");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "g_text"; o->g_text = (int64_t)v->valuedouble; o->has |= PN_M_TODO_HAS_G_TEXT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "g_time");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "g_time"; o->g_time = (int64_t)v->valuedouble; o->has |= PN_M_TODO_HAS_G_TIME; }
    v = cJSON_GetObjectItemCaseSensitive(j, "g_state");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "g_state"; o->g_state = (int64_t)v->valuedouble; o->has |= PN_M_TODO_HAS_G_STATE; }
    return NULL;
}

cJSON *pn_m_todo_enc(const pn_m_todo_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    if (i->has & PN_M_TODO_HAS_NOTE) cJSON_AddItemToObject(j, "note", cJSON_CreateString(i->note));
    if (i->has & PN_M_TODO_HAS_DUE) cJSON_AddItemToObject(j, "due", cJSON_CreateNumber((double)i->due));
    if (i->has & PN_M_TODO_HAS_ALL_DAY) cJSON_AddItemToObject(j, "all_day", cJSON_CreateBool(i->all_day));
    if (i->has & PN_M_TODO_HAS_REMIND_AT) cJSON_AddItemToObject(j, "remind_at", cJSON_CreateNumber((double)i->remind_at));
    if (i->has & PN_M_TODO_HAS_SNOOZE_UNTIL) cJSON_AddItemToObject(j, "snooze_until", cJSON_CreateNumber((double)i->snooze_until));
    cJSON_AddItemToObject(j, "state", cJSON_CreateString(pn_enum_str(PN_EN_TODO_STATE, i->state)));
    if (i->has & PN_M_TODO_HAS_DONE_AT) cJSON_AddItemToObject(j, "done_at", cJSON_CreateNumber((double)i->done_at));
    cJSON_AddItemToObject(j, "created_at", cJSON_CreateNumber((double)i->created_at));
    cJSON_AddItemToObject(j, "updated_at", cJSON_CreateNumber((double)i->updated_at));
    if (i->has & PN_M_TODO_HAS_SRC) cJSON_AddItemToObject(j, "src", pn_m_src_enc(&i->src));
    if (i->has & PN_M_TODO_HAS_ASSIGNEE) cJSON_AddItemToObject(j, "assignee", cJSON_CreateString(i->assignee));
    if (i->has & PN_M_TODO_HAS_ACTION) cJSON_AddItemToObject(j, "action", pn_m_action_enc(&i->action));
    if (i->has & PN_M_TODO_HAS_PRI) cJSON_AddItemToObject(j, "pri", cJSON_CreateNumber((double)i->pri));
    if (i->has & PN_M_TODO_HAS_REPEAT) cJSON_AddItemToObject(j, "repeat", cJSON_CreateString(pn_enum_str(PN_EN_REPEAT, i->repeat)));
    if (i->has & PN_M_TODO_HAS_REMINDED_AT) cJSON_AddItemToObject(j, "reminded_at", cJSON_CreateNumber((double)i->reminded_at));
    if (i->has & PN_M_TODO_HAS_REV) cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    if (i->has & PN_M_TODO_HAS_G_TEXT) cJSON_AddItemToObject(j, "g_text", cJSON_CreateNumber((double)i->g_text));
    if (i->has & PN_M_TODO_HAS_G_TIME) cJSON_AddItemToObject(j, "g_time", cJSON_CreateNumber((double)i->g_time));
    if (i->has & PN_M_TODO_HAS_G_STATE) cJSON_AddItemToObject(j, "g_state", cJSON_CreateNumber((double)i->g_state));
    return j;
}

const char *pn_m_track_dec(const cJSON *j, pn_m_track_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "hint");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->hint, sizeof o->hint)) return "hint"; } else return "hint";
    v = cJSON_GetObjectItemCaseSensitive(j, "act");
    if (v && !cJSON_IsNull(v)) { if (pn_m_action_dec(v, &o->act)) return "act"; o->has |= PN_M_TRACK_HAS_ACT; }
    return NULL;
}

cJSON *pn_m_track_enc(const pn_m_track_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    cJSON_AddItemToObject(j, "hint", cJSON_CreateString(i->hint));
    if (i->has & PN_M_TRACK_HAS_ACT) cJSON_AddItemToObject(j, "act", pn_m_action_enc(&i->act));
    return j;
}

const char *pn_m_chip_dec(const cJSON *j, pn_m_chip_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "key");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->key, sizeof o->key)) return "key"; } else return "key";
    v = cJSON_GetObjectItemCaseSensitive(j, "label");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->label, sizeof o->label)) return "label"; } else return "label";
    v = cJSON_GetObjectItemCaseSensitive(j, "sel");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "sel"; o->sel = cJSON_IsTrue(v); o->has |= PN_M_CHIP_HAS_SEL; }
    return NULL;
}

cJSON *pn_m_chip_enc(const pn_m_chip_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "key", cJSON_CreateString(i->key));
    cJSON_AddItemToObject(j, "label", cJSON_CreateString(i->label));
    if (i->has & PN_M_CHIP_HAS_SEL) cJSON_AddItemToObject(j, "sel", cJSON_CreateBool(i->sel));
    return j;
}

const char *pn_m_tl_dec(const cJSON *j, pn_m_tl_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "at"; o->at = (int64_t)v->valuedouble; } else return "at";
    v = cJSON_GetObjectItemCaseSensitive(j, "label");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->label, sizeof o->label)) return "label"; } else return "label";
    return NULL;
}

cJSON *pn_m_tl_enc(const pn_m_tl_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    cJSON_AddItemToObject(j, "label", cJSON_CreateString(i->label));
    return j;
}

const char *pn_m_card_dec(const cJSON *j, pn_m_card_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_CARD_KIND, v->valuestring); } else return "kind";
    v = cJSON_GetObjectItemCaseSensitive(j, "pri");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "pri"; o->pri = (uint8_t)v->valuedouble; } else return "pri";
    v = cJSON_GetObjectItemCaseSensitive(j, "show_at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "show_at"; o->show_at = (int64_t)v->valuedouble; } else return "show_at";
    v = cJSON_GetObjectItemCaseSensitive(j, "due_at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "due_at"; o->due_at = (int64_t)v->valuedouble; o->has |= PN_M_CARD_HAS_DUE_AT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "expire_at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "expire_at"; o->expire_at = (int64_t)v->valuedouble; } else return "expire_at";
    v = cJSON_GetObjectItemCaseSensitive(j, "loud");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "loud"; o->loud = cJSON_IsTrue(v); o->has |= PN_M_CARD_HAS_LOUD; }
    v = cJSON_GetObjectItemCaseSensitive(j, "pill");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->pill, sizeof o->pill)) return "pill"; } else return "pill";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "body");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->body, sizeof o->body)) return "body"; o->has |= PN_M_CARD_HAS_BODY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "facts");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->facts, sizeof o->facts)) return "facts"; o->has |= PN_M_CARD_HAS_FACTS; }
    v = cJSON_GetObjectItemCaseSensitive(j, "say");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->say, sizeof o->say)) return "say"; o->has |= PN_M_CARD_HAS_SAY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "tl");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "tl";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_tl >= 3) break;
            if (pn_m_tl_dec(e, &o->tl[o->n_tl])) return "tl";
            o->n_tl++;
        } o->has |= PN_M_CARD_HAS_TL;
    }
    v = cJSON_GetObjectItemCaseSensitive(j, "src");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->src, sizeof o->src)) return "src"; o->has |= PN_M_CARD_HAS_SRC; }
    v = cJSON_GetObjectItemCaseSensitive(j, "yes");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->yes, sizeof o->yes)) return "yes"; } else return "yes";
    v = cJSON_GetObjectItemCaseSensitive(j, "no");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->no, sizeof o->no)) return "no"; o->has |= PN_M_CARD_HAS_NO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "chips");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "chips";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_chips >= 4) break;
            if (pn_m_chip_dec(e, &o->chips[o->n_chips])) return "chips";
            o->n_chips++;
        } o->has |= PN_M_CARD_HAS_CHIPS;
    }
    v = cJSON_GetObjectItemCaseSensitive(j, "yes_run");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "yes_run"; o->yes_run = (uint8_t)pn_enum_from(PN_EN_RUN, v->valuestring); o->has |= PN_M_CARD_HAS_YES_RUN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "no_run");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "no_run"; o->no_run = (uint8_t)pn_enum_from(PN_EN_RUN, v->valuestring); o->has |= PN_M_CARD_HAS_NO_RUN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "done_text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->done_text, sizeof o->done_text)) return "done_text"; o->has |= PN_M_CARD_HAS_DONE_TEXT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "off_text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->off_text, sizeof o->off_text)) return "off_text"; o->has |= PN_M_CARD_HAS_OFF_TEXT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "ref");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ref, sizeof o->ref)) return "ref"; o->has |= PN_M_CARD_HAS_REF; }
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; } else return "rev";
    return NULL;
}

cJSON *pn_m_card_enc(const pn_m_card_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "kind", cJSON_CreateString(pn_enum_str(PN_EN_CARD_KIND, i->kind)));
    cJSON_AddItemToObject(j, "pri", cJSON_CreateNumber((double)i->pri));
    cJSON_AddItemToObject(j, "show_at", cJSON_CreateNumber((double)i->show_at));
    if (i->has & PN_M_CARD_HAS_DUE_AT) cJSON_AddItemToObject(j, "due_at", cJSON_CreateNumber((double)i->due_at));
    cJSON_AddItemToObject(j, "expire_at", cJSON_CreateNumber((double)i->expire_at));
    if (i->has & PN_M_CARD_HAS_LOUD) cJSON_AddItemToObject(j, "loud", cJSON_CreateBool(i->loud));
    cJSON_AddItemToObject(j, "pill", cJSON_CreateString(i->pill));
    cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    if (i->has & PN_M_CARD_HAS_BODY) cJSON_AddItemToObject(j, "body", cJSON_CreateString(i->body));
    if (i->has & PN_M_CARD_HAS_FACTS) cJSON_AddItemToObject(j, "facts", cJSON_CreateString(i->facts));
    if (i->has & PN_M_CARD_HAS_SAY) cJSON_AddItemToObject(j, "say", cJSON_CreateString(i->say));
    if (i->has & PN_M_CARD_HAS_TL) { cJSON *a = cJSON_AddArrayToObject(j, "tl"); for (int k = 0; k < i->n_tl && k < 3; k++) cJSON_AddItemToArray(a, pn_m_tl_enc(&i->tl[k])); }
    if (i->has & PN_M_CARD_HAS_SRC) cJSON_AddItemToObject(j, "src", cJSON_CreateString(i->src));
    cJSON_AddItemToObject(j, "yes", cJSON_CreateString(i->yes));
    if (i->has & PN_M_CARD_HAS_NO) cJSON_AddItemToObject(j, "no", cJSON_CreateString(i->no));
    if (i->has & PN_M_CARD_HAS_CHIPS) { cJSON *a = cJSON_AddArrayToObject(j, "chips"); for (int k = 0; k < i->n_chips && k < 4; k++) cJSON_AddItemToArray(a, pn_m_chip_enc(&i->chips[k])); }
    if (i->has & PN_M_CARD_HAS_YES_RUN) cJSON_AddItemToObject(j, "yes_run", cJSON_CreateString(pn_enum_str(PN_EN_RUN, i->yes_run)));
    if (i->has & PN_M_CARD_HAS_NO_RUN) cJSON_AddItemToObject(j, "no_run", cJSON_CreateString(pn_enum_str(PN_EN_RUN, i->no_run)));
    if (i->has & PN_M_CARD_HAS_DONE_TEXT) cJSON_AddItemToObject(j, "done_text", cJSON_CreateString(i->done_text));
    if (i->has & PN_M_CARD_HAS_OFF_TEXT) cJSON_AddItemToObject(j, "off_text", cJSON_CreateString(i->off_text));
    if (i->has & PN_M_CARD_HAS_REF) cJSON_AddItemToObject(j, "ref", cJSON_CreateString(i->ref));
    cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    return j;
}

const char *pn_m_btn_dec(const cJSON *j, pn_m_btn_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "label");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->label, sizeof o->label)) return "label"; } else return "label";
    v = cJSON_GetObjectItemCaseSensitive(j, "run");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "run"; o->run = (uint8_t)pn_enum_from(PN_EN_RUN, v->valuestring); o->has |= PN_M_BTN_HAS_RUN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "do");
    if (v && !cJSON_IsNull(v)) { if (pn_m_action_dec(v, &o->do_)) return "do"; o->has |= PN_M_BTN_HAS_DO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "arg");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->arg, sizeof o->arg)) return "arg"; o->has |= PN_M_BTN_HAS_ARG; }
    return NULL;
}

cJSON *pn_m_btn_enc(const pn_m_btn_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "label", cJSON_CreateString(i->label));
    if (i->has & PN_M_BTN_HAS_RUN) cJSON_AddItemToObject(j, "run", cJSON_CreateString(pn_enum_str(PN_EN_RUN, i->run)));
    if (i->has & PN_M_BTN_HAS_DO) cJSON_AddItemToObject(j, "do", pn_m_action_enc(&i->do_));
    if (i->has & PN_M_BTN_HAS_ARG) cJSON_AddItemToObject(j, "arg", cJSON_CreateString(i->arg));
    return j;
}

const char *pn_m_talk_dec(const cJSON *j, pn_m_talk_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "at"; o->at = (int64_t)v->valuedouble; } else return "at";
    v = cJSON_GetObjectItemCaseSensitive(j, "who");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "who"; o->who = (uint8_t)pn_enum_from(PN_EN_TALK_WHO, v->valuestring); } else return "who";
    v = cJSON_GetObjectItemCaseSensitive(j, "text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->text, sizeof o->text)) return "text"; } else return "text";
    v = cJSON_GetObjectItemCaseSensitive(j, "head");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->head, sizeof o->head)) return "head"; o->has |= PN_M_TALK_HAS_HEAD; }
    v = cJSON_GetObjectItemCaseSensitive(j, "link");
    if (v && !cJSON_IsNull(v)) { if (pn_m_btn_dec(v, &o->link)) return "link"; o->has |= PN_M_TALK_HAS_LINK; }
    v = cJSON_GetObjectItemCaseSensitive(j, "undone");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "undone"; o->undone = cJSON_IsTrue(v); o->has |= PN_M_TALK_HAS_UNDONE; }
    return NULL;
}

cJSON *pn_m_talk_enc(const pn_m_talk_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    cJSON_AddItemToObject(j, "who", cJSON_CreateString(pn_enum_str(PN_EN_TALK_WHO, i->who)));
    cJSON_AddItemToObject(j, "text", cJSON_CreateString(i->text));
    if (i->has & PN_M_TALK_HAS_HEAD) cJSON_AddItemToObject(j, "head", cJSON_CreateString(i->head));
    if (i->has & PN_M_TALK_HAS_LINK) cJSON_AddItemToObject(j, "link", pn_m_btn_enc(&i->link));
    if (i->has & PN_M_TALK_HAS_UNDONE) cJSON_AddItemToObject(j, "undone", cJSON_CreateBool(i->undone));
    return j;
}

const char *pn_m_ride_dec(const cJSON *j, pn_m_ride_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "act_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->act_id, sizeof o->act_id)) return "act_id"; } else return "act_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "event_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->event_id, sizeof o->event_id)) return "event_id"; o->has |= PN_M_RIDE_HAS_EVENT_ID; }
    v = cJSON_GetObjectItemCaseSensitive(j, "st");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "st"; o->st = (uint8_t)pn_enum_from(PN_EN_RIDE_ST, v->valuestring); } else return "st";
    v = cJSON_GetObjectItemCaseSensitive(j, "pickup");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->pickup, sizeof o->pickup)) return "pickup"; o->has |= PN_M_RIDE_HAS_PICKUP; }
    v = cJSON_GetObjectItemCaseSensitive(j, "dest");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->dest, sizeof o->dest)) return "dest"; o->has |= PN_M_RIDE_HAS_DEST; }
    v = cJSON_GetObjectItemCaseSensitive(j, "depart");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "depart"; o->depart = (int64_t)v->valuedouble; o->has |= PN_M_RIDE_HAS_DEPART; }
    v = cJSON_GetObjectItemCaseSensitive(j, "route_s");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "route_s"; o->route_s = (uint32_t)v->valuedouble; o->has |= PN_M_RIDE_HAS_ROUTE_S; }
    v = cJSON_GetObjectItemCaseSensitive(j, "dist_m");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "dist_m"; o->dist_m = (uint32_t)v->valuedouble; o->has |= PN_M_RIDE_HAS_DIST_M; }
    v = cJSON_GetObjectItemCaseSensitive(j, "product");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->product, sizeof o->product)) return "product"; o->has |= PN_M_RIDE_HAS_PRODUCT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "price_text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->price_text, sizeof o->price_text)) return "price_text"; o->has |= PN_M_RIDE_HAS_PRICE_TEXT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "eta_min");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "eta_min"; o->eta_min = (uint16_t)v->valuedouble; o->has |= PN_M_RIDE_HAS_ETA_MIN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "plate");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->plate, sizeof o->plate)) return "plate"; o->has |= PN_M_RIDE_HAS_PLATE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "car");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->car, sizeof o->car)) return "car"; o->has |= PN_M_RIDE_HAS_CAR; }
    v = cJSON_GetObjectItemCaseSensitive(j, "driver");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->driver, sizeof o->driver)) return "driver"; o->has |= PN_M_RIDE_HAS_DRIVER; }
    v = cJSON_GetObjectItemCaseSensitive(j, "cancel_fee");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->cancel_fee, sizeof o->cancel_fee)) return "cancel_fee"; o->has |= PN_M_RIDE_HAS_CANCEL_FEE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "poll_s");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "poll_s"; o->poll_s = (uint16_t)v->valuedouble; o->has |= PN_M_RIDE_HAS_POLL_S; }
    v = cJSON_GetObjectItemCaseSensitive(j, "at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "at"; o->at = (int64_t)v->valuedouble; } else return "at";
    v = cJSON_GetObjectItemCaseSensitive(j, "chips");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "chips";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_chips >= 4) break;
            if (pn_m_chip_dec(e, &o->chips[o->n_chips])) return "chips";
            o->n_chips++;
        } o->has |= PN_M_RIDE_HAS_CHIPS;
    }
    v = cJSON_GetObjectItemCaseSensitive(j, "direct");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "direct"; o->direct = cJSON_IsTrue(v); o->has |= PN_M_RIDE_HAS_DIRECT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "note");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->note, sizeof o->note)) return "note"; o->has |= PN_M_RIDE_HAS_NOTE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "err");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->err, sizeof o->err)) return "err"; o->has |= PN_M_RIDE_HAS_ERR; }
    v = cJSON_GetObjectItemCaseSensitive(j, "by_me");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "by_me"; o->by_me = cJSON_IsTrue(v); o->has |= PN_M_RIDE_HAS_BY_ME; }
    return NULL;
}

cJSON *pn_m_ride_enc(const pn_m_ride_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "act_id", cJSON_CreateString(i->act_id));
    if (i->has & PN_M_RIDE_HAS_EVENT_ID) cJSON_AddItemToObject(j, "event_id", cJSON_CreateString(i->event_id));
    cJSON_AddItemToObject(j, "st", cJSON_CreateString(pn_enum_str(PN_EN_RIDE_ST, i->st)));
    if (i->has & PN_M_RIDE_HAS_PICKUP) cJSON_AddItemToObject(j, "pickup", cJSON_CreateString(i->pickup));
    if (i->has & PN_M_RIDE_HAS_DEST) cJSON_AddItemToObject(j, "dest", cJSON_CreateString(i->dest));
    if (i->has & PN_M_RIDE_HAS_DEPART) cJSON_AddItemToObject(j, "depart", cJSON_CreateNumber((double)i->depart));
    if (i->has & PN_M_RIDE_HAS_ROUTE_S) cJSON_AddItemToObject(j, "route_s", cJSON_CreateNumber((double)i->route_s));
    if (i->has & PN_M_RIDE_HAS_DIST_M) cJSON_AddItemToObject(j, "dist_m", cJSON_CreateNumber((double)i->dist_m));
    if (i->has & PN_M_RIDE_HAS_PRODUCT) cJSON_AddItemToObject(j, "product", cJSON_CreateString(i->product));
    if (i->has & PN_M_RIDE_HAS_PRICE_TEXT) cJSON_AddItemToObject(j, "price_text", cJSON_CreateString(i->price_text));
    if (i->has & PN_M_RIDE_HAS_ETA_MIN) cJSON_AddItemToObject(j, "eta_min", cJSON_CreateNumber((double)i->eta_min));
    if (i->has & PN_M_RIDE_HAS_PLATE) cJSON_AddItemToObject(j, "plate", cJSON_CreateString(i->plate));
    if (i->has & PN_M_RIDE_HAS_CAR) cJSON_AddItemToObject(j, "car", cJSON_CreateString(i->car));
    if (i->has & PN_M_RIDE_HAS_DRIVER) cJSON_AddItemToObject(j, "driver", cJSON_CreateString(i->driver));
    if (i->has & PN_M_RIDE_HAS_CANCEL_FEE) cJSON_AddItemToObject(j, "cancel_fee", cJSON_CreateString(i->cancel_fee));
    if (i->has & PN_M_RIDE_HAS_POLL_S) cJSON_AddItemToObject(j, "poll_s", cJSON_CreateNumber((double)i->poll_s));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    if (i->has & PN_M_RIDE_HAS_CHIPS) { cJSON *a = cJSON_AddArrayToObject(j, "chips"); for (int k = 0; k < i->n_chips && k < 4; k++) cJSON_AddItemToArray(a, pn_m_chip_enc(&i->chips[k])); }
    if (i->has & PN_M_RIDE_HAS_DIRECT) cJSON_AddItemToObject(j, "direct", cJSON_CreateBool(i->direct));
    if (i->has & PN_M_RIDE_HAS_NOTE) cJSON_AddItemToObject(j, "note", cJSON_CreateString(i->note));
    if (i->has & PN_M_RIDE_HAS_ERR) cJSON_AddItemToObject(j, "err", cJSON_CreateString(i->err));
    if (i->has & PN_M_RIDE_HAS_BY_ME) cJSON_AddItemToObject(j, "by_me", cJSON_CreateBool(i->by_me));
    return j;
}

const char *pn_m_flight_dec(const cJSON *j, pn_m_flight_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "carrier");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->carrier, sizeof o->carrier)) return "carrier"; } else return "carrier";
    v = cJSON_GetObjectItemCaseSensitive(j, "no");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->no, sizeof o->no)) return "no"; } else return "no";
    v = cJSON_GetObjectItemCaseSensitive(j, "dep");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "dep"; o->dep = (int64_t)v->valuedouble; } else return "dep";
    v = cJSON_GetObjectItemCaseSensitive(j, "arr");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "arr"; o->arr = (int64_t)v->valuedouble; } else return "arr";
    v = cJSON_GetObjectItemCaseSensitive(j, "from");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->from, sizeof o->from)) return "from"; o->has |= PN_M_FLIGHT_HAS_FROM; }
    v = cJSON_GetObjectItemCaseSensitive(j, "to");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->to, sizeof o->to)) return "to"; o->has |= PN_M_FLIGHT_HAS_TO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "price_text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->price_text, sizeof o->price_text)) return "price_text"; } else return "price_text";
    v = cJSON_GetObjectItemCaseSensitive(j, "platform");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->platform, sizeof o->platform)) return "platform"; } else return "platform";
    v = cJSON_GetObjectItemCaseSensitive(j, "rec");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "rec"; o->rec = cJSON_IsTrue(v); o->has |= PN_M_FLIGHT_HAS_REC; }
    v = cJSON_GetObjectItemCaseSensitive(j, "direct");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "direct"; o->direct = cJSON_IsTrue(v); o->has |= PN_M_FLIGHT_HAS_DIRECT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "late");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "late"; o->late = cJSON_IsTrue(v); o->has |= PN_M_FLIGHT_HAS_LATE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "why");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->why, sizeof o->why)) return "why"; o->has |= PN_M_FLIGHT_HAS_WHY; }
    return NULL;
}

cJSON *pn_m_flight_enc(const pn_m_flight_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "carrier", cJSON_CreateString(i->carrier));
    cJSON_AddItemToObject(j, "no", cJSON_CreateString(i->no));
    cJSON_AddItemToObject(j, "dep", cJSON_CreateNumber((double)i->dep));
    cJSON_AddItemToObject(j, "arr", cJSON_CreateNumber((double)i->arr));
    if (i->has & PN_M_FLIGHT_HAS_FROM) cJSON_AddItemToObject(j, "from", cJSON_CreateString(i->from));
    if (i->has & PN_M_FLIGHT_HAS_TO) cJSON_AddItemToObject(j, "to", cJSON_CreateString(i->to));
    cJSON_AddItemToObject(j, "price_text", cJSON_CreateString(i->price_text));
    cJSON_AddItemToObject(j, "platform", cJSON_CreateString(i->platform));
    if (i->has & PN_M_FLIGHT_HAS_REC) cJSON_AddItemToObject(j, "rec", cJSON_CreateBool(i->rec));
    if (i->has & PN_M_FLIGHT_HAS_DIRECT) cJSON_AddItemToObject(j, "direct", cJSON_CreateBool(i->direct));
    if (i->has & PN_M_FLIGHT_HAS_LATE) cJSON_AddItemToObject(j, "late", cJSON_CreateBool(i->late));
    if (i->has & PN_M_FLIGHT_HAS_WHY) cJSON_AddItemToObject(j, "why", cJSON_CreateString(i->why));
    return j;
}

const char *pn_m_price_dec(const cJSON *j, pn_m_price_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "act_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->act_id, sizeof o->act_id)) return "act_id"; } else return "act_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "event_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->event_id, sizeof o->event_id)) return "event_id"; o->has |= PN_M_PRICE_HAS_EVENT_ID; }
    v = cJSON_GetObjectItemCaseSensitive(j, "st");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "st"; o->st = (uint8_t)pn_enum_from(PN_EN_PRICE_ST, v->valuestring); } else return "st";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "at"; o->at = (int64_t)v->valuedouble; } else return "at";
    v = cJSON_GetObjectItemCaseSensitive(j, "items");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "items";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_items >= 3) break;
            if (pn_m_flight_dec(e, &o->items[o->n_items])) return "items";
            o->n_items++;
        }
    } else return "items";
    v = cJSON_GetObjectItemCaseSensitive(j, "direct_only");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "direct_only"; o->direct_only = cJSON_IsTrue(v); o->has |= PN_M_PRICE_HAS_DIRECT_ONLY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "pick");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->pick, sizeof o->pick)) return "pick"; o->has |= PN_M_PRICE_HAS_PICK; }
    v = cJSON_GetObjectItemCaseSensitive(j, "note");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->note, sizeof o->note)) return "note"; o->has |= PN_M_PRICE_HAS_NOTE; }
    return NULL;
}

cJSON *pn_m_price_enc(const pn_m_price_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "act_id", cJSON_CreateString(i->act_id));
    if (i->has & PN_M_PRICE_HAS_EVENT_ID) cJSON_AddItemToObject(j, "event_id", cJSON_CreateString(i->event_id));
    cJSON_AddItemToObject(j, "st", cJSON_CreateString(pn_enum_str(PN_EN_PRICE_ST, i->st)));
    cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    { cJSON *a = cJSON_AddArrayToObject(j, "items"); for (int k = 0; k < i->n_items && k < 3; k++) cJSON_AddItemToArray(a, pn_m_flight_enc(&i->items[k])); }
    if (i->has & PN_M_PRICE_HAS_DIRECT_ONLY) cJSON_AddItemToObject(j, "direct_only", cJSON_CreateBool(i->direct_only));
    if (i->has & PN_M_PRICE_HAS_PICK) cJSON_AddItemToObject(j, "pick", cJSON_CreateString(i->pick));
    if (i->has & PN_M_PRICE_HAS_NOTE) cJSON_AddItemToObject(j, "note", cJSON_CreateString(i->note));
    return j;
}

const char *pn_m_badge_dec(const cJSON *j, pn_m_badge_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; } else return "rev";
    v = cJSON_GetObjectItemCaseSensitive(j, "ready");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "ready"; o->ready = cJSON_IsTrue(v); } else return "ready";
    v = cJSON_GetObjectItemCaseSensitive(j, "name");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->name, sizeof o->name)) return "name"; o->has |= PN_M_BADGE_HAS_NAME; }
    v = cJSON_GetObjectItemCaseSensitive(j, "org");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->org, sizeof o->org)) return "org"; o->has |= PN_M_BADGE_HAS_ORG; }
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; o->has |= PN_M_BADGE_HAS_TITLE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "url");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->url, sizeof o->url)) return "url"; o->has |= PN_M_BADGE_HAS_URL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "nfc");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "nfc"; o->nfc = cJSON_IsTrue(v); o->has |= PN_M_BADGE_HAS_NFC; }
    v = cJSON_GetObjectItemCaseSensitive(j, "nfc_keep");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "nfc_keep"; o->nfc_keep = cJSON_IsTrue(v); o->has |= PN_M_BADGE_HAS_NFC_KEEP; }
    return NULL;
}

cJSON *pn_m_badge_enc(const pn_m_badge_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    cJSON_AddItemToObject(j, "ready", cJSON_CreateBool(i->ready));
    if (i->has & PN_M_BADGE_HAS_NAME) cJSON_AddItemToObject(j, "name", cJSON_CreateString(i->name));
    if (i->has & PN_M_BADGE_HAS_ORG) cJSON_AddItemToObject(j, "org", cJSON_CreateString(i->org));
    if (i->has & PN_M_BADGE_HAS_TITLE) cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    if (i->has & PN_M_BADGE_HAS_URL) cJSON_AddItemToObject(j, "url", cJSON_CreateString(i->url));
    if (i->has & PN_M_BADGE_HAS_NFC) cJSON_AddItemToObject(j, "nfc", cJSON_CreateBool(i->nfc));
    if (i->has & PN_M_BADGE_HAS_NFC_KEEP) cJSON_AddItemToObject(j, "nfc_keep", cJSON_CreateBool(i->nfc_keep));
    return j;
}

const char *pn_m_peer_dec(const cJSON *j, pn_m_peer_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "name");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->name, sizeof o->name)) return "name"; } else return "name";
    v = cJSON_GetObjectItemCaseSensitive(j, "org");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->org, sizeof o->org)) return "org"; o->has |= PN_M_PEER_HAS_ORG; }
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; o->has |= PN_M_PEER_HAS_TITLE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "at"; o->at = (int64_t)v->valuedouble; } else return "at";
    v = cJSON_GetObjectItemCaseSensitive(j, "event_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->event_id, sizeof o->event_id)) return "event_id"; o->has |= PN_M_PEER_HAS_EVENT_ID; }
    return NULL;
}

cJSON *pn_m_peer_enc(const pn_m_peer_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "name", cJSON_CreateString(i->name));
    if (i->has & PN_M_PEER_HAS_ORG) cJSON_AddItemToObject(j, "org", cJSON_CreateString(i->org));
    if (i->has & PN_M_PEER_HAS_TITLE) cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    if (i->has & PN_M_PEER_HAS_EVENT_ID) cJSON_AddItemToObject(j, "event_id", cJSON_CreateString(i->event_id));
    return j;
}

const char *pn_m_mark_dec(const cJSON *j, pn_m_mark_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "ms"; o->ms = (uint32_t)v->valuedouble; } else return "ms";
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_MARK_KIND, v->valuestring); } else return "kind";
    v = cJSON_GetObjectItemCaseSensitive(j, "text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->text, sizeof o->text)) return "text"; o->has |= PN_M_MARK_HAS_TEXT; }
    return NULL;
}

cJSON *pn_m_mark_enc(const pn_m_mark_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "ms", cJSON_CreateNumber((double)i->ms));
    cJSON_AddItemToObject(j, "kind", cJSON_CreateString(pn_enum_str(PN_EN_MARK_KIND, i->kind)));
    if (i->has & PN_M_MARK_HAS_TEXT) cJSON_AddItemToObject(j, "text", cJSON_CreateString(i->text));
    return j;
}

const char *pn_m_rec_dec(const cJSON *j, pn_m_rec_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_REC_KIND, v->valuestring); } else return "kind";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "start");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "start"; o->start = (int64_t)v->valuedouble; } else return "start";
    v = cJSON_GetObjectItemCaseSensitive(j, "clock");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "clock"; o->clock = cJSON_IsTrue(v); } else return "clock";
    v = cJSON_GetObjectItemCaseSensitive(j, "dur_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "dur_ms"; o->dur_ms = (uint32_t)v->valuedouble; } else return "dur_ms";
    v = cJSON_GetObjectItemCaseSensitive(j, "state");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "state"; o->state = (uint8_t)pn_enum_from(PN_EN_REC_STATE, v->valuestring); } else return "state";
    v = cJSON_GetObjectItemCaseSensitive(j, "end");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "end"; o->end = (uint8_t)pn_enum_from(PN_EN_REC_END, v->valuestring); o->has |= PN_M_REC_HAS_END; }
    v = cJSON_GetObjectItemCaseSensitive(j, "recovered");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "recovered"; o->recovered = cJSON_IsTrue(v); o->has |= PN_M_REC_HAS_RECOVERED; }
    v = cJSON_GetObjectItemCaseSensitive(j, "segs");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "segs"; o->segs = (uint16_t)v->valuedouble; o->has |= PN_M_REC_HAS_SEGS; }
    v = cJSON_GetObjectItemCaseSensitive(j, "bytes");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "bytes"; o->bytes = (uint32_t)v->valuedouble; o->has |= PN_M_REC_HAS_BYTES; }
    v = cJSON_GetObjectItemCaseSensitive(j, "marks");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "marks"; o->marks = (uint16_t)v->valuedouble; o->has |= PN_M_REC_HAS_MARKS; }
    v = cJSON_GetObjectItemCaseSensitive(j, "notes");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "notes"; o->notes = (uint16_t)v->valuedouble; o->has |= PN_M_REC_HAS_NOTES; }
    v = cJSON_GetObjectItemCaseSensitive(j, "event_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->event_id, sizeof o->event_id)) return "event_id"; o->has |= PN_M_REC_HAS_EVENT_ID; }
    v = cJSON_GetObjectItemCaseSensitive(j, "audio");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "audio"; o->audio = (uint8_t)pn_enum_from(PN_EN_AUDIO_WHERE, v->valuestring); o->has |= PN_M_REC_HAS_AUDIO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "acked");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "acked"; o->acked = (uint16_t)v->valuedouble; o->has |= PN_M_REC_HAS_ACKED; }
    v = cJSON_GetObjectItemCaseSensitive(j, "line");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->line, sizeof o->line)) return "line"; o->has |= PN_M_REC_HAS_LINE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "err");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->err, sizeof o->err)) return "err"; o->has |= PN_M_REC_HAS_ERR; }
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; o->has |= PN_M_REC_HAS_REV; }
    return NULL;
}

cJSON *pn_m_rec_enc(const pn_m_rec_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "kind", cJSON_CreateString(pn_enum_str(PN_EN_REC_KIND, i->kind)));
    cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    cJSON_AddItemToObject(j, "start", cJSON_CreateNumber((double)i->start));
    cJSON_AddItemToObject(j, "clock", cJSON_CreateBool(i->clock));
    cJSON_AddItemToObject(j, "dur_ms", cJSON_CreateNumber((double)i->dur_ms));
    cJSON_AddItemToObject(j, "state", cJSON_CreateString(pn_enum_str(PN_EN_REC_STATE, i->state)));
    if (i->has & PN_M_REC_HAS_END) cJSON_AddItemToObject(j, "end", cJSON_CreateString(pn_enum_str(PN_EN_REC_END, i->end)));
    if (i->has & PN_M_REC_HAS_RECOVERED) cJSON_AddItemToObject(j, "recovered", cJSON_CreateBool(i->recovered));
    if (i->has & PN_M_REC_HAS_SEGS) cJSON_AddItemToObject(j, "segs", cJSON_CreateNumber((double)i->segs));
    if (i->has & PN_M_REC_HAS_BYTES) cJSON_AddItemToObject(j, "bytes", cJSON_CreateNumber((double)i->bytes));
    if (i->has & PN_M_REC_HAS_MARKS) cJSON_AddItemToObject(j, "marks", cJSON_CreateNumber((double)i->marks));
    if (i->has & PN_M_REC_HAS_NOTES) cJSON_AddItemToObject(j, "notes", cJSON_CreateNumber((double)i->notes));
    if (i->has & PN_M_REC_HAS_EVENT_ID) cJSON_AddItemToObject(j, "event_id", cJSON_CreateString(i->event_id));
    if (i->has & PN_M_REC_HAS_AUDIO) cJSON_AddItemToObject(j, "audio", cJSON_CreateString(pn_enum_str(PN_EN_AUDIO_WHERE, i->audio)));
    if (i->has & PN_M_REC_HAS_ACKED) cJSON_AddItemToObject(j, "acked", cJSON_CreateNumber((double)i->acked));
    if (i->has & PN_M_REC_HAS_LINE) cJSON_AddItemToObject(j, "line", cJSON_CreateString(i->line));
    if (i->has & PN_M_REC_HAS_ERR) cJSON_AddItemToObject(j, "err", cJSON_CreateString(i->err));
    if (i->has & PN_M_REC_HAS_REV) cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    return j;
}

const char *pn_m_segment_dec(const cJSON *j, pn_m_segment_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "n");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "n"; o->n = (uint16_t)v->valuedouble; } else return "n";
    v = cJSON_GetObjectItemCaseSensitive(j, "t0_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "t0_ms"; o->t0_ms = (uint32_t)v->valuedouble; } else return "t0_ms";
    v = cJSON_GetObjectItemCaseSensitive(j, "dur_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "dur_ms"; o->dur_ms = (uint32_t)v->valuedouble; } else return "dur_ms";
    v = cJSON_GetObjectItemCaseSensitive(j, "bytes");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "bytes"; o->bytes = (uint32_t)v->valuedouble; } else return "bytes";
    v = cJSON_GetObjectItemCaseSensitive(j, "crc32");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "crc32"; o->crc32 = (uint32_t)v->valuedouble; } else return "crc32";
    return NULL;
}

cJSON *pn_m_segment_enc(const pn_m_segment_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    cJSON_AddItemToObject(j, "t0_ms", cJSON_CreateNumber((double)i->t0_ms));
    cJSON_AddItemToObject(j, "dur_ms", cJSON_CreateNumber((double)i->dur_ms));
    cJSON_AddItemToObject(j, "bytes", cJSON_CreateNumber((double)i->bytes));
    cJSON_AddItemToObject(j, "crc32", cJSON_CreateNumber((double)i->crc32));
    return j;
}

const char *pn_m_mtodo_dec(const cJSON *j, pn_m_mtodo_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "idx");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "idx"; o->idx = (uint8_t)v->valuedouble; } else return "idx";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "due");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "due"; o->due = (int64_t)v->valuedouble; o->has |= PN_M_MTODO_HAS_DUE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "who");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->who, sizeof o->who)) return "who"; o->has |= PN_M_MTODO_HAS_WHO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "added");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "added"; o->added = cJSON_IsTrue(v); o->has |= PN_M_MTODO_HAS_ADDED; }
    return NULL;
}

cJSON *pn_m_mtodo_enc(const pn_m_mtodo_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "idx", cJSON_CreateNumber((double)i->idx));
    cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    if (i->has & PN_M_MTODO_HAS_DUE) cJSON_AddItemToObject(j, "due", cJSON_CreateNumber((double)i->due));
    if (i->has & PN_M_MTODO_HAS_WHO) cJSON_AddItemToObject(j, "who", cJSON_CreateString(i->who));
    if (i->has & PN_M_MTODO_HAS_ADDED) cJSON_AddItemToObject(j, "added", cJSON_CreateBool(i->added));
    return j;
}

const char *pn_m_utt_dec(const cJSON *j, pn_m_utt_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "i");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "i"; o->i = (uint16_t)v->valuedouble; } else return "i";
    v = cJSON_GetObjectItemCaseSensitive(j, "t0_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "t0_ms"; o->t0_ms = (uint32_t)v->valuedouble; } else return "t0_ms";
    v = cJSON_GetObjectItemCaseSensitive(j, "spk");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "spk"; o->spk = (uint8_t)v->valuedouble; } else return "spk";
    v = cJSON_GetObjectItemCaseSensitive(j, "text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->text, sizeof o->text)) return "text"; } else return "text";
    v = cJSON_GetObjectItemCaseSensitive(j, "mark");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "mark"; o->mark = cJSON_IsTrue(v); o->has |= PN_M_UTT_HAS_MARK; }
    return NULL;
}

cJSON *pn_m_utt_enc(const pn_m_utt_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "i", cJSON_CreateNumber((double)i->i));
    cJSON_AddItemToObject(j, "t0_ms", cJSON_CreateNumber((double)i->t0_ms));
    cJSON_AddItemToObject(j, "spk", cJSON_CreateNumber((double)i->spk));
    cJSON_AddItemToObject(j, "text", cJSON_CreateString(i->text));
    if (i->has & PN_M_UTT_HAS_MARK) cJSON_AddItemToObject(j, "mark", cJSON_CreateBool(i->mark));
    return j;
}

const char *pn_m_spk_dec(const cJSON *j, pn_m_spk_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "n");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "n"; o->n = (uint8_t)v->valuedouble; } else return "n";
    v = cJSON_GetObjectItemCaseSensitive(j, "name");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->name, sizeof o->name)) return "name"; } else return "name";
    return NULL;
}

cJSON *pn_m_spk_enc(const pn_m_spk_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    cJSON_AddItemToObject(j, "name", cJSON_CreateString(i->name));
    return j;
}

const char *pn_m_fs_item_dec(const cJSON *j, pn_m_fs_item_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_FS_KIND, v->valuestring); } else return "kind";
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "bytes");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "bytes"; o->bytes = (uint32_t)v->valuedouble; } else return "bytes";
    v = cJSON_GetObjectItemCaseSensitive(j, "at");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "at"; o->at = (int64_t)v->valuedouble; } else return "at";
    v = cJSON_GetObjectItemCaseSensitive(j, "audio");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "audio"; o->audio = (uint8_t)pn_enum_from(PN_EN_AUDIO_WHERE, v->valuestring); o->has |= PN_M_FS_ITEM_HAS_AUDIO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "files");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "files"; o->files = (uint16_t)v->valuedouble; o->has |= PN_M_FS_ITEM_HAS_FILES; }
    v = cJSON_GetObjectItemCaseSensitive(j, "expire");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "expire"; o->expire = (int64_t)v->valuedouble; o->has |= PN_M_FS_ITEM_HAS_EXPIRE; }
    return NULL;
}

cJSON *pn_m_fs_item_enc(const pn_m_fs_item_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "kind", cJSON_CreateString(pn_enum_str(PN_EN_FS_KIND, i->kind)));
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    cJSON_AddItemToObject(j, "bytes", cJSON_CreateNumber((double)i->bytes));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    if (i->has & PN_M_FS_ITEM_HAS_AUDIO) cJSON_AddItemToObject(j, "audio", cJSON_CreateString(pn_enum_str(PN_EN_AUDIO_WHERE, i->audio)));
    if (i->has & PN_M_FS_ITEM_HAS_FILES) cJSON_AddItemToObject(j, "files", cJSON_CreateNumber((double)i->files));
    if (i->has & PN_M_FS_ITEM_HAS_EXPIRE) cJSON_AddItemToObject(j, "expire", cJSON_CreateNumber((double)i->expire));
    return j;
}

const char *pn_m_fs_info_dec(const cJSON *j, pn_m_fs_info_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "st");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "st"; o->st = (uint8_t)pn_enum_from(PN_EN_FS_STATE, v->valuestring); } else return "st";
    v = cJSON_GetObjectItemCaseSensitive(j, "total");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "total"; o->total = (uint32_t)v->valuedouble; } else return "total";
    v = cJSON_GetObjectItemCaseSensitive(j, "free");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "free"; o->free = (uint32_t)v->valuedouble; } else return "free";
    v = cJSON_GetObjectItemCaseSensitive(j, "rec");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rec"; o->rec = (uint32_t)v->valuedouble; } else return "rec";
    v = cJSON_GetObjectItemCaseSensitive(j, "text");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "text"; o->text = (uint32_t)v->valuedouble; } else return "text";
    v = cJSON_GetObjectItemCaseSensitive(j, "trash");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "trash"; o->trash = (uint32_t)v->valuedouble; } else return "trash";
    v = cJSON_GetObjectItemCaseSensitive(j, "export");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "export"; o->export = (uint32_t)v->valuedouble; } else return "export";
    v = cJSON_GetObjectItemCaseSensitive(j, "log");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "log"; o->log = (uint32_t)v->valuedouble; } else return "log";
    v = cJSON_GetObjectItemCaseSensitive(j, "free_min");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "free_min"; o->free_min = (uint32_t)v->valuedouble; } else return "free_min";
    v = cJSON_GetObjectItemCaseSensitive(j, "unsynced");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "unsynced"; o->unsynced = (uint16_t)v->valuedouble; } else return "unsynced";
    v = cJSON_GetObjectItemCaseSensitive(j, "cleanable");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "cleanable"; o->cleanable = (uint32_t)v->valuedouble; } else return "cleanable";
    v = cJSON_GetObjectItemCaseSensitive(j, "err");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->err, sizeof o->err)) return "err"; o->has |= PN_M_FS_INFO_HAS_ERR; }
    return NULL;
}

cJSON *pn_m_fs_info_enc(const pn_m_fs_info_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "st", cJSON_CreateString(pn_enum_str(PN_EN_FS_STATE, i->st)));
    cJSON_AddItemToObject(j, "total", cJSON_CreateNumber((double)i->total));
    cJSON_AddItemToObject(j, "free", cJSON_CreateNumber((double)i->free));
    cJSON_AddItemToObject(j, "rec", cJSON_CreateNumber((double)i->rec));
    cJSON_AddItemToObject(j, "text", cJSON_CreateNumber((double)i->text));
    cJSON_AddItemToObject(j, "trash", cJSON_CreateNumber((double)i->trash));
    cJSON_AddItemToObject(j, "export", cJSON_CreateNumber((double)i->export));
    cJSON_AddItemToObject(j, "log", cJSON_CreateNumber((double)i->log));
    cJSON_AddItemToObject(j, "free_min", cJSON_CreateNumber((double)i->free_min));
    cJSON_AddItemToObject(j, "unsynced", cJSON_CreateNumber((double)i->unsynced));
    cJSON_AddItemToObject(j, "cleanable", cJSON_CreateNumber((double)i->cleanable));
    if (i->has & PN_M_FS_INFO_HAS_ERR) cJSON_AddItemToObject(j, "err", cJSON_CreateString(i->err));
    return j;
}

const char *pn_m_net_dec(const cJSON *j, pn_m_net_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "st");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "st"; o->st = (uint8_t)pn_enum_from(PN_EN_WIFI_ST, v->valuestring); } else return "st";
    v = cJSON_GetObjectItemCaseSensitive(j, "ssid");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ssid, sizeof o->ssid)) return "ssid"; o->has |= PN_M_NET_HAS_SSID; }
    v = cJSON_GetObjectItemCaseSensitive(j, "rssi");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -2147483648.0, 2147483647.0)) return "rssi"; o->rssi = (int32_t)v->valuedouble; o->has |= PN_M_NET_HAS_RSSI; }
    v = cJSON_GetObjectItemCaseSensitive(j, "ip");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ip, sizeof o->ip)) return "ip"; o->has |= PN_M_NET_HAS_IP; }
    v = cJSON_GetObjectItemCaseSensitive(j, "err");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->err, sizeof o->err)) return "err"; o->has |= PN_M_NET_HAS_ERR; }
    return NULL;
}

cJSON *pn_m_net_enc(const pn_m_net_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "st", cJSON_CreateString(pn_enum_str(PN_EN_WIFI_ST, i->st)));
    if (i->has & PN_M_NET_HAS_SSID) cJSON_AddItemToObject(j, "ssid", cJSON_CreateString(i->ssid));
    if (i->has & PN_M_NET_HAS_RSSI) cJSON_AddItemToObject(j, "rssi", cJSON_CreateNumber((double)i->rssi));
    if (i->has & PN_M_NET_HAS_IP) cJSON_AddItemToObject(j, "ip", cJSON_CreateString(i->ip));
    if (i->has & PN_M_NET_HAS_ERR) cJSON_AddItemToObject(j, "err", cJSON_CreateString(i->err));
    return j;
}

const char *pn_m_ap_dec(const cJSON *j, pn_m_ap_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "ssid");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ssid, sizeof o->ssid)) return "ssid"; } else return "ssid";
    v = cJSON_GetObjectItemCaseSensitive(j, "rssi");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -2147483648.0, 2147483647.0)) return "rssi"; o->rssi = (int32_t)v->valuedouble; o->has |= PN_M_AP_HAS_RSSI; }
    v = cJSON_GetObjectItemCaseSensitive(j, "lock");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "lock"; o->lock = cJSON_IsTrue(v); o->has |= PN_M_AP_HAS_LOCK; }
    v = cJSON_GetObjectItemCaseSensitive(j, "saved");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "saved"; o->saved = cJSON_IsTrue(v); o->has |= PN_M_AP_HAS_SAVED; }
    v = cJSON_GetObjectItemCaseSensitive(j, "up");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "up"; o->up = cJSON_IsTrue(v); o->has |= PN_M_AP_HAS_UP; }
    return NULL;
}

cJSON *pn_m_ap_enc(const pn_m_ap_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "ssid", cJSON_CreateString(i->ssid));
    if (i->has & PN_M_AP_HAS_RSSI) cJSON_AddItemToObject(j, "rssi", cJSON_CreateNumber((double)i->rssi));
    if (i->has & PN_M_AP_HAS_LOCK) cJSON_AddItemToObject(j, "lock", cJSON_CreateBool(i->lock));
    if (i->has & PN_M_AP_HAS_SAVED) cJSON_AddItemToObject(j, "saved", cJSON_CreateBool(i->saved));
    if (i->has & PN_M_AP_HAS_UP) cJSON_AddItemToObject(j, "up", cJSON_CreateBool(i->up));
    return j;
}

const char *pn_m_fw_dec(const cJSON *j, pn_m_fw_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "p4");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->p4, sizeof o->p4)) return "p4"; } else return "p4";
    v = cJSON_GetObjectItemCaseSensitive(j, "c6");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->c6, sizeof o->c6)) return "c6"; } else return "c6";
    v = cJSON_GetObjectItemCaseSensitive(j, "res");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->res, sizeof o->res)) return "res"; } else return "res";
    v = cJSON_GetObjectItemCaseSensitive(j, "core");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->core, sizeof o->core)) return "core"; } else return "core";
    return NULL;
}

cJSON *pn_m_fw_enc(const pn_m_fw_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "p4", cJSON_CreateString(i->p4));
    cJSON_AddItemToObject(j, "c6", cJSON_CreateString(i->c6));
    cJSON_AddItemToObject(j, "res", cJSON_CreateString(i->res));
    cJSON_AddItemToObject(j, "core", cJSON_CreateString(i->core));
    return j;
}

const char *pn_m_settings_dec(const cJSON *j, pn_m_settings_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; o->has |= PN_M_SETTINGS_HAS_REV; }
    v = cJSON_GetObjectItemCaseSensitive(j, "bri");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "bri"; o->bri = (uint8_t)v->valuedouble; o->has |= PN_M_SETTINGS_HAS_BRI; }
    v = cJSON_GetObjectItemCaseSensitive(j, "vol");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "vol"; o->vol = (uint8_t)v->valuedouble; o->has |= PN_M_SETTINGS_HAS_VOL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "call_vol");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "call_vol"; o->call_vol = (uint8_t)v->valuedouble; o->has |= PN_M_SETTINGS_HAS_CALL_VOL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "dnd");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "dnd"; o->dnd = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_DND; }
    v = cJSON_GetObjectItemCaseSensitive(j, "night");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "night"; o->night = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_NIGHT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "night_from");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "night_from"; o->night_from = (uint16_t)v->valuedouble; o->has |= PN_M_SETTINGS_HAS_NIGHT_FROM; }
    v = cJSON_GetObjectItemCaseSensitive(j, "night_to");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "night_to"; o->night_to = (uint16_t)v->valuedouble; o->has |= PN_M_SETTINGS_HAS_NIGHT_TO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "aod");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "aod"; o->aod = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_AOD; }
    v = cJSON_GetObjectItemCaseSensitive(j, "auto_off");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "auto_off"; o->auto_off = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_AUTO_OFF; }
    v = cJSON_GetObjectItemCaseSensitive(j, "off_home_s");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "off_home_s"; o->off_home_s = (uint16_t)v->valuedouble; o->has |= PN_M_SETTINGS_HAS_OFF_HOME_S; }
    v = cJSON_GetObjectItemCaseSensitive(j, "off_page_s");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "off_page_s"; o->off_page_s = (uint16_t)v->valuedouble; o->has |= PN_M_SETTINGS_HAS_OFF_PAGE_S; }
    v = cJSON_GetObjectItemCaseSensitive(j, "reduce");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "reduce"; o->reduce = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_REDUCE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "haptic");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "haptic"; o->haptic = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_HAPTIC; }
    v = cJSON_GetObjectItemCaseSensitive(j, "say_reply");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "say_reply"; o->say_reply = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_SAY_REPLY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "rec_sync");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "rec_sync"; o->rec_sync = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_REC_SYNC; }
    v = cJSON_GetObjectItemCaseSensitive(j, "caption");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "caption"; o->caption = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_CAPTION; }
    v = cJSON_GetObjectItemCaseSensitive(j, "cloud_ok");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "cloud_ok"; o->cloud_ok = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_CLOUD_OK; }
    v = cJSON_GetObjectItemCaseSensitive(j, "auto_clean");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "auto_clean"; o->auto_clean = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_AUTO_CLEAN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "push_join");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "push_join"; o->push_join = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_PUSH_JOIN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "push_ride");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "push_ride"; o->push_ride = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_PUSH_RIDE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "push_price");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "push_price"; o->push_price = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_PUSH_PRICE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "push_todo");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "push_todo"; o->push_todo = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_PUSH_TODO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "join_before_min");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "join_before_min"; o->join_before_min = (uint8_t)v->valuedouble; o->has |= PN_M_SETTINGS_HAS_JOIN_BEFORE_MIN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "lang");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->lang, sizeof o->lang)) return "lang"; o->has |= PN_M_SETTINGS_HAS_LANG; }
    v = cJSON_GetObjectItemCaseSensitive(j, "wifi_on");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "wifi_on"; o->wifi_on = cJSON_IsTrue(v); o->has |= PN_M_SETTINGS_HAS_WIFI_ON; }
    return NULL;
}

cJSON *pn_m_settings_enc(const pn_m_settings_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    if (i->has & PN_M_SETTINGS_HAS_REV) cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    if (i->has & PN_M_SETTINGS_HAS_BRI) cJSON_AddItemToObject(j, "bri", cJSON_CreateNumber((double)i->bri));
    if (i->has & PN_M_SETTINGS_HAS_VOL) cJSON_AddItemToObject(j, "vol", cJSON_CreateNumber((double)i->vol));
    if (i->has & PN_M_SETTINGS_HAS_CALL_VOL) cJSON_AddItemToObject(j, "call_vol", cJSON_CreateNumber((double)i->call_vol));
    if (i->has & PN_M_SETTINGS_HAS_DND) cJSON_AddItemToObject(j, "dnd", cJSON_CreateBool(i->dnd));
    if (i->has & PN_M_SETTINGS_HAS_NIGHT) cJSON_AddItemToObject(j, "night", cJSON_CreateBool(i->night));
    if (i->has & PN_M_SETTINGS_HAS_NIGHT_FROM) cJSON_AddItemToObject(j, "night_from", cJSON_CreateNumber((double)i->night_from));
    if (i->has & PN_M_SETTINGS_HAS_NIGHT_TO) cJSON_AddItemToObject(j, "night_to", cJSON_CreateNumber((double)i->night_to));
    if (i->has & PN_M_SETTINGS_HAS_AOD) cJSON_AddItemToObject(j, "aod", cJSON_CreateBool(i->aod));
    if (i->has & PN_M_SETTINGS_HAS_AUTO_OFF) cJSON_AddItemToObject(j, "auto_off", cJSON_CreateBool(i->auto_off));
    if (i->has & PN_M_SETTINGS_HAS_OFF_HOME_S) cJSON_AddItemToObject(j, "off_home_s", cJSON_CreateNumber((double)i->off_home_s));
    if (i->has & PN_M_SETTINGS_HAS_OFF_PAGE_S) cJSON_AddItemToObject(j, "off_page_s", cJSON_CreateNumber((double)i->off_page_s));
    if (i->has & PN_M_SETTINGS_HAS_REDUCE) cJSON_AddItemToObject(j, "reduce", cJSON_CreateBool(i->reduce));
    if (i->has & PN_M_SETTINGS_HAS_HAPTIC) cJSON_AddItemToObject(j, "haptic", cJSON_CreateBool(i->haptic));
    if (i->has & PN_M_SETTINGS_HAS_SAY_REPLY) cJSON_AddItemToObject(j, "say_reply", cJSON_CreateBool(i->say_reply));
    if (i->has & PN_M_SETTINGS_HAS_REC_SYNC) cJSON_AddItemToObject(j, "rec_sync", cJSON_CreateBool(i->rec_sync));
    if (i->has & PN_M_SETTINGS_HAS_CAPTION) cJSON_AddItemToObject(j, "caption", cJSON_CreateBool(i->caption));
    if (i->has & PN_M_SETTINGS_HAS_CLOUD_OK) cJSON_AddItemToObject(j, "cloud_ok", cJSON_CreateBool(i->cloud_ok));
    if (i->has & PN_M_SETTINGS_HAS_AUTO_CLEAN) cJSON_AddItemToObject(j, "auto_clean", cJSON_CreateBool(i->auto_clean));
    if (i->has & PN_M_SETTINGS_HAS_PUSH_JOIN) cJSON_AddItemToObject(j, "push_join", cJSON_CreateBool(i->push_join));
    if (i->has & PN_M_SETTINGS_HAS_PUSH_RIDE) cJSON_AddItemToObject(j, "push_ride", cJSON_CreateBool(i->push_ride));
    if (i->has & PN_M_SETTINGS_HAS_PUSH_PRICE) cJSON_AddItemToObject(j, "push_price", cJSON_CreateBool(i->push_price));
    if (i->has & PN_M_SETTINGS_HAS_PUSH_TODO) cJSON_AddItemToObject(j, "push_todo", cJSON_CreateBool(i->push_todo));
    if (i->has & PN_M_SETTINGS_HAS_JOIN_BEFORE_MIN) cJSON_AddItemToObject(j, "join_before_min", cJSON_CreateNumber((double)i->join_before_min));
    if (i->has & PN_M_SETTINGS_HAS_LANG) cJSON_AddItemToObject(j, "lang", cJSON_CreateString(i->lang));
    if (i->has & PN_M_SETTINGS_HAS_WIFI_ON) cJSON_AddItemToObject(j, "wifi_on", cJSON_CreateBool(i->wifi_on));
    return j;
}

const char *pn_m_call_cfg_dec(const cJSON *j, pn_m_call_cfg_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; o->has |= PN_M_CALL_CFG_HAS_REV; }
    v = cJSON_GetObjectItemCaseSensitive(j, "popup");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "popup"; o->popup = cJSON_IsTrue(v); o->has |= PN_M_CALL_CFG_HAS_POPUP; }
    v = cJSON_GetObjectItemCaseSensitive(j, "vibrate");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "vibrate"; o->vibrate = cJSON_IsTrue(v); o->has |= PN_M_CALL_CFG_HAS_VIBRATE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "answer_when");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "answer_when"; o->answer_when = (uint8_t)pn_enum_from(PN_EN_CALL_WHEN, v->valuestring); o->has |= PN_M_CALL_CFG_HAS_ANSWER_WHEN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "answer_sec");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "answer_sec"; o->answer_sec = (uint8_t)v->valuedouble; o->has |= PN_M_CALL_CFG_HAS_ANSWER_SEC; }
    v = cJSON_GetObjectItemCaseSensitive(j, "vip_sec");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "vip_sec"; o->vip_sec = (uint8_t)v->valuedouble; o->has |= PN_M_CALL_CFG_HAS_VIP_SEC; }
    v = cJSON_GetObjectItemCaseSensitive(j, "handoff_ok");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "handoff_ok"; o->handoff_ok = cJSON_IsTrue(v); o->has |= PN_M_CALL_CFG_HAS_HANDOFF_OK; }
    v = cJSON_GetObjectItemCaseSensitive(j, "disclose");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "disclose"; o->disclose = cJSON_IsTrue(v); o->has |= PN_M_CALL_CFG_HAS_DISCLOSE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "keep_audio");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "keep_audio"; o->keep_audio = cJSON_IsTrue(v); o->has |= PN_M_CALL_CFG_HAS_KEEP_AUDIO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "missed_todo");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "missed_todo"; o->missed_todo = cJSON_IsTrue(v); o->has |= PN_M_CALL_CFG_HAS_MISSED_TODO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "sms");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "sms";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_sms >= 3) break;
            if (!gen_str(e, o->sms[o->n_sms], sizeof o->sms[o->n_sms])) return "sms";
            o->n_sms++;
        } o->has |= PN_M_CALL_CFG_HAS_SMS;
    }
    v = cJSON_GetObjectItemCaseSensitive(j, "relay_no");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->relay_no, sizeof o->relay_no)) return "relay_no"; o->has |= PN_M_CALL_CFG_HAS_RELAY_NO; }
    return NULL;
}

cJSON *pn_m_call_cfg_enc(const pn_m_call_cfg_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    if (i->has & PN_M_CALL_CFG_HAS_REV) cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    if (i->has & PN_M_CALL_CFG_HAS_POPUP) cJSON_AddItemToObject(j, "popup", cJSON_CreateBool(i->popup));
    if (i->has & PN_M_CALL_CFG_HAS_VIBRATE) cJSON_AddItemToObject(j, "vibrate", cJSON_CreateBool(i->vibrate));
    if (i->has & PN_M_CALL_CFG_HAS_ANSWER_WHEN) cJSON_AddItemToObject(j, "answer_when", cJSON_CreateString(pn_enum_str(PN_EN_CALL_WHEN, i->answer_when)));
    if (i->has & PN_M_CALL_CFG_HAS_ANSWER_SEC) cJSON_AddItemToObject(j, "answer_sec", cJSON_CreateNumber((double)i->answer_sec));
    if (i->has & PN_M_CALL_CFG_HAS_VIP_SEC) cJSON_AddItemToObject(j, "vip_sec", cJSON_CreateNumber((double)i->vip_sec));
    if (i->has & PN_M_CALL_CFG_HAS_HANDOFF_OK) cJSON_AddItemToObject(j, "handoff_ok", cJSON_CreateBool(i->handoff_ok));
    if (i->has & PN_M_CALL_CFG_HAS_DISCLOSE) cJSON_AddItemToObject(j, "disclose", cJSON_CreateBool(i->disclose));
    if (i->has & PN_M_CALL_CFG_HAS_KEEP_AUDIO) cJSON_AddItemToObject(j, "keep_audio", cJSON_CreateBool(i->keep_audio));
    if (i->has & PN_M_CALL_CFG_HAS_MISSED_TODO) cJSON_AddItemToObject(j, "missed_todo", cJSON_CreateBool(i->missed_todo));
    if (i->has & PN_M_CALL_CFG_HAS_SMS) { cJSON *a = cJSON_AddArrayToObject(j, "sms"); for (int k = 0; k < i->n_sms && k < 3; k++) cJSON_AddItemToArray(a, cJSON_CreateString(i->sms[k])); }
    if (i->has & PN_M_CALL_CFG_HAS_RELAY_NO) cJSON_AddItemToObject(j, "relay_no", cJSON_CreateString(i->relay_no));
    return j;
}

const char *pn_m_ctodo_dec(const cJSON *j, pn_m_ctodo_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "idx");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "idx"; o->idx = (uint8_t)v->valuedouble; } else return "idx";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "detail");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->detail, sizeof o->detail)) return "detail"; o->has |= PN_M_CTODO_HAS_DETAIL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "due");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "due"; o->due = (int64_t)v->valuedouble; o->has |= PN_M_CTODO_HAS_DUE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "who");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->who, sizeof o->who)) return "who"; o->has |= PN_M_CTODO_HAS_WHO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "number");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->number, sizeof o->number)) return "number"; o->has |= PN_M_CTODO_HAS_NUMBER; }
    v = cJSON_GetObjectItemCaseSensitive(j, "added");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "added"; o->added = cJSON_IsTrue(v); o->has |= PN_M_CTODO_HAS_ADDED; }
    v = cJSON_GetObjectItemCaseSensitive(j, "auto");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "auto"; o->auto_ = cJSON_IsTrue(v); o->has |= PN_M_CTODO_HAS_AUTO; }
    return NULL;
}

cJSON *pn_m_ctodo_enc(const pn_m_ctodo_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "idx", cJSON_CreateNumber((double)i->idx));
    cJSON_AddItemToObject(j, "title", cJSON_CreateString(i->title));
    if (i->has & PN_M_CTODO_HAS_DETAIL) cJSON_AddItemToObject(j, "detail", cJSON_CreateString(i->detail));
    if (i->has & PN_M_CTODO_HAS_DUE) cJSON_AddItemToObject(j, "due", cJSON_CreateNumber((double)i->due));
    if (i->has & PN_M_CTODO_HAS_WHO) cJSON_AddItemToObject(j, "who", cJSON_CreateString(i->who));
    if (i->has & PN_M_CTODO_HAS_NUMBER) cJSON_AddItemToObject(j, "number", cJSON_CreateString(i->number));
    if (i->has & PN_M_CTODO_HAS_ADDED) cJSON_AddItemToObject(j, "added", cJSON_CreateBool(i->added));
    if (i->has & PN_M_CTODO_HAS_AUTO) cJSON_AddItemToObject(j, "auto", cJSON_CreateBool(i->auto_));
    return j;
}

const char *pn_m_diag_item_dec(const cJSON *j, pn_m_diag_item_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "st");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "st"; o->st = (uint8_t)pn_enum_from(PN_EN_DIAG_ST, v->valuestring); } else return "st";
    v = cJSON_GetObjectItemCaseSensitive(j, "val");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsNumber(v)) return "val"; o->val = (float)v->valuedouble; o->has |= PN_M_DIAG_ITEM_HAS_VAL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "lo");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsNumber(v)) return "lo"; o->lo = (float)v->valuedouble; o->has |= PN_M_DIAG_ITEM_HAS_LO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "hi");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsNumber(v)) return "hi"; o->hi = (float)v->valuedouble; o->has |= PN_M_DIAG_ITEM_HAS_HI; }
    v = cJSON_GetObjectItemCaseSensitive(j, "unit");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->unit, sizeof o->unit)) return "unit"; o->has |= PN_M_DIAG_ITEM_HAS_UNIT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "ms"; o->ms = (uint32_t)v->valuedouble; o->has |= PN_M_DIAG_ITEM_HAS_MS; }
    v = cJSON_GetObjectItemCaseSensitive(j, "layer");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "layer"; o->layer = (uint8_t)pn_enum_from(PN_EN_LAYER, v->valuestring); o->has |= PN_M_DIAG_ITEM_HAS_LAYER; }
    v = cJSON_GetObjectItemCaseSensitive(j, "why");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->why, sizeof o->why)) return "why"; o->has |= PN_M_DIAG_ITEM_HAS_WHY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "ask");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ask, sizeof o->ask)) return "ask"; o->has |= PN_M_DIAG_ITEM_HAS_ASK; }
    v = cJSON_GetObjectItemCaseSensitive(j, "extra");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->extra, sizeof o->extra)) return "extra"; o->has |= PN_M_DIAG_ITEM_HAS_EXTRA; }
    return NULL;
}

cJSON *pn_m_diag_item_enc(const pn_m_diag_item_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "st", cJSON_CreateString(pn_enum_str(PN_EN_DIAG_ST, i->st)));
    if (i->has & PN_M_DIAG_ITEM_HAS_VAL) cJSON_AddItemToObject(j, "val", cJSON_CreateNumber((double)i->val));
    if (i->has & PN_M_DIAG_ITEM_HAS_LO) cJSON_AddItemToObject(j, "lo", cJSON_CreateNumber((double)i->lo));
    if (i->has & PN_M_DIAG_ITEM_HAS_HI) cJSON_AddItemToObject(j, "hi", cJSON_CreateNumber((double)i->hi));
    if (i->has & PN_M_DIAG_ITEM_HAS_UNIT) cJSON_AddItemToObject(j, "unit", cJSON_CreateString(i->unit));
    if (i->has & PN_M_DIAG_ITEM_HAS_MS) cJSON_AddItemToObject(j, "ms", cJSON_CreateNumber((double)i->ms));
    if (i->has & PN_M_DIAG_ITEM_HAS_LAYER) cJSON_AddItemToObject(j, "layer", cJSON_CreateString(pn_enum_str(PN_EN_LAYER, i->layer)));
    if (i->has & PN_M_DIAG_ITEM_HAS_WHY) cJSON_AddItemToObject(j, "why", cJSON_CreateString(i->why));
    if (i->has & PN_M_DIAG_ITEM_HAS_ASK) cJSON_AddItemToObject(j, "ask", cJSON_CreateString(i->ask));
    if (i->has & PN_M_DIAG_ITEM_HAS_EXTRA) cJSON_AddItemToObject(j, "extra", cJSON_CreateString(i->extra));
    return j;
}

const char *pn_m_evt_dec(const cJSON *j, pn_m_evt_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "t");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "t"; o->t = (int64_t)v->valuedouble; } else return "t";
    v = cJSON_GetObjectItemCaseSensitive(j, "up");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "up"; o->up = (uint32_t)v->valuedouble; } else return "up";
    v = cJSON_GetObjectItemCaseSensitive(j, "n");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->n, sizeof o->n)) return "n"; } else return "n";
    v = cJSON_GetObjectItemCaseSensitive(j, "layer");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "layer"; o->layer = (uint8_t)pn_enum_from(PN_EN_LAYER, v->valuestring); o->has |= PN_M_EVT_HAS_LAYER; }
    v = cJSON_GetObjectItemCaseSensitive(j, "ok");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "ok"; o->ok = cJSON_IsTrue(v); o->has |= PN_M_EVT_HAS_OK; }
    v = cJSON_GetObjectItemCaseSensitive(j, "a");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -2147483648.0, 2147483647.0)) return "a"; o->a = (int32_t)v->valuedouble; o->has |= PN_M_EVT_HAS_A; }
    v = cJSON_GetObjectItemCaseSensitive(j, "b");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -2147483648.0, 2147483647.0)) return "b"; o->b = (int32_t)v->valuedouble; o->has |= PN_M_EVT_HAS_B; }
    v = cJSON_GetObjectItemCaseSensitive(j, "c");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -2147483648.0, 2147483647.0)) return "c"; o->c = (int32_t)v->valuedouble; o->has |= PN_M_EVT_HAS_C; }
    v = cJSON_GetObjectItemCaseSensitive(j, "s");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->s, sizeof o->s)) return "s"; o->has |= PN_M_EVT_HAS_S; }
    return NULL;
}

cJSON *pn_m_evt_enc(const pn_m_evt_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "t", cJSON_CreateNumber((double)i->t));
    cJSON_AddItemToObject(j, "up", cJSON_CreateNumber((double)i->up));
    cJSON_AddItemToObject(j, "n", cJSON_CreateString(i->n));
    if (i->has & PN_M_EVT_HAS_LAYER) cJSON_AddItemToObject(j, "layer", cJSON_CreateString(pn_enum_str(PN_EN_LAYER, i->layer)));
    if (i->has & PN_M_EVT_HAS_OK) cJSON_AddItemToObject(j, "ok", cJSON_CreateBool(i->ok));
    if (i->has & PN_M_EVT_HAS_A) cJSON_AddItemToObject(j, "a", cJSON_CreateNumber((double)i->a));
    if (i->has & PN_M_EVT_HAS_B) cJSON_AddItemToObject(j, "b", cJSON_CreateNumber((double)i->b));
    if (i->has & PN_M_EVT_HAS_C) cJSON_AddItemToObject(j, "c", cJSON_CreateNumber((double)i->c));
    if (i->has & PN_M_EVT_HAS_S) cJSON_AddItemToObject(j, "s", cJSON_CreateString(i->s));
    return j;
}

const char *pn_m_ended_dec(const cJSON *j, pn_m_ended_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "why");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "why"; o->why = (uint8_t)pn_enum_from(PN_EN_ENDED_WHY, v->valuestring); } else return "why";
    v = cJSON_GetObjectItemCaseSensitive(j, "bind_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_hex(v, o->bind_id, 16)) return "bind_id"; } else return "bind_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "ctr");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "ctr"; o->ctr = (uint32_t)v->valuedouble; } else return "ctr";
    v = cJSON_GetObjectItemCaseSensitive(j, "mac");
    if (v && !cJSON_IsNull(v)) { if (!gen_hex(v, o->mac, 32)) return "mac"; } else return "mac";
    return NULL;
}

cJSON *pn_m_ended_enc(const pn_m_ended_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "why", cJSON_CreateString(pn_enum_str(PN_EN_ENDED_WHY, i->why)));
    cJSON_AddItemToObject(j, "bind_id", gen_hex_new(i->bind_id, 16));
    cJSON_AddItemToObject(j, "ctr", cJSON_CreateNumber((double)i->ctr));
    cJSON_AddItemToObject(j, "mac", gen_hex_new(i->mac, 32));
    return j;
}

const pn_op_info_t PN_OPS[PN_OP__N] = {
    { "hello", PN_STAGE_OPEN },
    { "auth", PN_STAGE_OPEN },
    { "time_set", PN_STAGE_SESSION },
    { "state_get", PN_STAGE_SESSION },
    { "settings_get", PN_STAGE_SESSION },
    { "settings_set", PN_STAGE_SESSION },
    { "locate", PN_STAGE_SESSION },
    { "power", PN_STAGE_SESSION },
    { "cal_sync", PN_STAGE_SESSION },
    { "track_put", PN_STAGE_SESSION },
    { "todo_sync", PN_STAGE_SESSION },
    { "todo_pull", PN_STAGE_SESSION },
    { "card_put", PN_STAGE_SESSION },
    { "card_del", PN_STAGE_SESSION },
    { "card_list", PN_STAGE_SESSION },
    { "talk_put", PN_STAGE_SESSION },
    { "act_put", PN_STAGE_SESSION },
    { "ride_put", PN_STAGE_SESSION },
    { "price_put", PN_STAGE_SESSION },
    { "badge_set", PN_STAGE_SESSION },
    { "badge_evt", PN_STAGE_SESSION },
    { "ai_put", PN_STAGE_SESSION },
    { "play_begin", PN_STAGE_SESSION },
    { "play_end", PN_STAGE_SESSION },
    { "play_stop", PN_STAGE_SESSION },
    { "rec_ctl", PN_STAGE_SESSION },
    { "rec_list", PN_STAGE_SESSION },
    { "rec_get", PN_STAGE_SESSION },
    { "rec_ack", PN_STAGE_SESSION },
    { "rec_rename", PN_STAGE_SESSION },
    { "rec_remove", PN_STAGE_SESSION },
    { "rec_state_put", PN_STAGE_SESSION },
    { "minutes_put", PN_STAGE_SESSION },
    { "text_put", PN_STAGE_SESSION },
    { "caption_put", PN_STAGE_SESSION },
    { "upload_ticket", PN_STAGE_SESSION },
    { "mark_put", PN_STAGE_SESSION },
    { "rec_watch", PN_STAGE_SESSION },
    { "fs_stat", PN_STAGE_SESSION },
    { "fs_list", PN_STAGE_SESSION },
    { "fs_remove", PN_STAGE_SESSION },
    { "fs_restore", PN_STAGE_SESSION },
    { "fs_clean", PN_STAGE_SESSION },
    { "fs_check", PN_STAGE_SESSION },
    { "fs_format", PN_STAGE_SESSION },
    { "usb_drive", PN_STAGE_SESSION },
    { "file_open", PN_STAGE_SESSION },
    { "xfer_ack", PN_STAGE_SESSION },
    { "xfer_abort", PN_STAGE_SESSION },
    { "call_put", PN_STAGE_SESSION },
    { "call_line", PN_STAGE_SESSION },
    { "call_options", PN_STAGE_SESSION },
    { "call_alert", PN_STAGE_SESSION },
    { "call_summary", PN_STAGE_SESSION },
    { "call_cmd_done", PN_STAGE_SESSION },
    { "wifi_scan", PN_STAGE_SESSION },
    { "wifi_list", PN_STAGE_SESSION },
    { "wifi_set", PN_STAGE_SESSION },
    { "wifi_del", PN_STAGE_SESSION },
    { "lan_open", PN_STAGE_SESSION },
    { "ota_begin", PN_STAGE_SESSION },
    { "ota_end", PN_STAGE_SESSION },
    { "ota_apply", PN_STAGE_SESSION },
    { "ota_abort", PN_STAGE_SESSION },
    { "diag_start", PN_STAGE_BOUND_OR_USB },
    { "diag_stop", PN_STAGE_BOUND_OR_USB },
    { "diag_human", PN_STAGE_BOUND_OR_USB },
    { "diag_last", PN_STAGE_BOUND_OR_USB },
    { "evt_pull", PN_STAGE_BOUND_OR_USB },
    { "crash_get", PN_STAGE_BOUND_OR_USB },
    { "fac_info", PN_STAGE_USB },
    { "fac_write", PN_STAGE_USB },
    { "fac_lock", PN_STAGE_USB },
    { "fac_key", PN_STAGE_USB },
    { "fac_tap", PN_STAGE_USB },
    { "fac_shot", PN_STAGE_USB }
};
int pn_op_from(const char *name) { if (name) for (int i = 0; i < PN_OP__N; i++) if (!strcmp(PN_OPS[i].name, name)) return i; return -1; }

const char *pn_q_hello_dec(const cJSON *j, pn_q_hello_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "n_app");
    if (v && !cJSON_IsNull(v)) { if (!gen_hex(v, o->n_app, 16)) return "n_app"; } else return "n_app";
    v = cJSON_GetObjectItemCaseSensitive(j, "proto");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "proto"; o->proto = (uint8_t)v->valuedouble; } else return "proto";
    v = cJSON_GetObjectItemCaseSensitive(j, "app_ver");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->app_ver, sizeof o->app_ver)) return "app_ver"; } else return "app_ver";
    v = cJSON_GetObjectItemCaseSensitive(j, "platform");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "platform"; o->platform = (uint8_t)pn_enum_from(PN_EN_PLATFORM, v->valuestring); } else return "platform";
    v = cJSON_GetObjectItemCaseSensitive(j, "phone_name");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->phone_name, sizeof o->phone_name)) return "phone_name"; o->has |= PN_Q_HELLO_HAS_PHONE_NAME; }
    return NULL;
}

cJSON *pn_r_hello_enc(const pn_r_hello_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "n_clip", gen_hex_new(i->n_clip, 16));
    cJSON_AddItemToObject(j, "device_id", cJSON_CreateString(i->device_id));
    cJSON_AddItemToObject(j, "proto", cJSON_CreateNumber((double)i->proto));
    cJSON_AddItemToObject(j, "fw", cJSON_CreateString(i->fw));
    cJSON_AddItemToObject(j, "st", cJSON_CreateString(pn_enum_str(PN_EN_BIND_ST, i->st)));
    return j;
}

const char *pn_q_auth_dec(const cJSON *j, pn_q_auth_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "mac");
    if (v && !cJSON_IsNull(v)) { if (!gen_hex(v, o->mac, 32)) return "mac"; } else return "mac";
    return NULL;
}

cJSON *pn_r_auth_enc(const pn_r_auth_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "mac", gen_hex_new(i->mac, 32));
    cJSON_AddItemToObject(j, "boot_id", cJSON_CreateNumber((double)i->boot_id));
    cJSON_AddItemToObject(j, "time_ok", cJSON_CreateBool(i->time_ok));
    { cJSON *a = cJSON_AddArrayToObject(j, "caps"); for (int k = 0; k < i->n_caps && k < 24; k++) cJSON_AddItemToArray(a, cJSON_CreateString(i->caps[k])); }
    cJSON_AddItemToObject(j, "revs", pn_m_revs_enc(&i->revs));
    return j;
}

const char *pn_q_time_set_dec(const cJSON *j, pn_q_time_set_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "epoch_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "epoch_ms"; o->epoch_ms = (int64_t)v->valuedouble; } else return "epoch_ms";
    v = cJSON_GetObjectItemCaseSensitive(j, "tz_min");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -2147483648.0, 2147483647.0)) return "tz_min"; o->tz_min = (int32_t)v->valuedouble; } else return "tz_min";
    v = cJSON_GetObjectItemCaseSensitive(j, "tz");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->tz, sizeof o->tz)) return "tz"; o->has |= PN_Q_TIME_SET_HAS_TZ; }
    return NULL;
}

cJSON *pn_r_settings_get_enc(const pn_r_settings_get_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "set", pn_m_settings_enc(&i->set));
    cJSON_AddItemToObject(j, "call", pn_m_call_cfg_enc(&i->call));
    return j;
}

const char *pn_q_settings_set_dec(const cJSON *j, pn_q_settings_set_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "set");
    if (v && !cJSON_IsNull(v)) { if (pn_m_settings_dec(v, &o->set)) return "set"; o->has |= PN_Q_SETTINGS_SET_HAS_SET; }
    v = cJSON_GetObjectItemCaseSensitive(j, "call");
    if (v && !cJSON_IsNull(v)) { if (pn_m_call_cfg_dec(v, &o->call)) return "call"; o->has |= PN_Q_SETTINGS_SET_HAS_CALL; }
    return NULL;
}

cJSON *pn_r_settings_set_enc(const pn_r_settings_set_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    return j;
}

const char *pn_q_locate_dec(const cJSON *j, pn_q_locate_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "on");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "on"; o->on = cJSON_IsTrue(v); } else return "on";
    return NULL;
}

const char *pn_q_power_dec(const cJSON *j, pn_q_power_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "do");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->do_, sizeof o->do_)) return "do"; } else return "do";
    return NULL;
}

const char *pn_q_cal_sync_dec(const cJSON *j, pn_q_cal_sync_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; } else return "rev";
    v = cJSON_GetObjectItemCaseSensitive(j, "full");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "full"; o->full = cJSON_IsTrue(v); } else return "full";
    v = cJSON_GetObjectItemCaseSensitive(j, "first");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "first"; o->first = cJSON_IsTrue(v); } else return "first";
    v = cJSON_GetObjectItemCaseSensitive(j, "more");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "more"; o->more = cJSON_IsTrue(v); } else return "more";
    v = cJSON_GetObjectItemCaseSensitive(j, "from");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "from"; o->from = (int64_t)v->valuedouble; o->has |= PN_Q_CAL_SYNC_HAS_FROM; }
    v = cJSON_GetObjectItemCaseSensitive(j, "to");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "to"; o->to = (int64_t)v->valuedouble; o->has |= PN_Q_CAL_SYNC_HAS_TO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "events");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsArray(v)) return "events"; o->events = v; } else return "events";
    v = cJSON_GetObjectItemCaseSensitive(j, "del");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "del";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_del >= 40) break;
            if (!gen_str(e, o->del[o->n_del], sizeof o->del[o->n_del])) return "del";
            o->n_del++;
        } o->has |= PN_Q_CAL_SYNC_HAS_DEL;
    }
    return NULL;
}

cJSON *pn_r_cal_sync_enc(const pn_r_cal_sync_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    return j;
}

const char *pn_q_track_put_dec(const cJSON *j, pn_q_track_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "items");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsArray(v)) return "items"; o->items = v; } else return "items";
    return NULL;
}

const char *pn_q_todo_sync_dec(const cJSON *j, pn_q_todo_sync_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; } else return "rev";
    v = cJSON_GetObjectItemCaseSensitive(j, "full");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "full"; o->full = cJSON_IsTrue(v); } else return "full";
    v = cJSON_GetObjectItemCaseSensitive(j, "first");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "first"; o->first = cJSON_IsTrue(v); } else return "first";
    v = cJSON_GetObjectItemCaseSensitive(j, "more");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "more"; o->more = cJSON_IsTrue(v); } else return "more";
    v = cJSON_GetObjectItemCaseSensitive(j, "items");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsArray(v)) return "items"; o->items = v; } else return "items";
    v = cJSON_GetObjectItemCaseSensitive(j, "del");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "del";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_del >= 40) break;
            if (!gen_str(e, o->del[o->n_del], sizeof o->del[o->n_del])) return "del";
            o->n_del++;
        } o->has |= PN_Q_TODO_SYNC_HAS_DEL;
    }
    return NULL;
}

cJSON *pn_r_todo_sync_enc(const pn_r_todo_sync_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    return j;
}

const char *pn_q_todo_pull_dec(const cJSON *j, pn_q_todo_pull_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "cursor");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->cursor, sizeof o->cursor)) return "cursor"; o->has |= PN_Q_TODO_PULL_HAS_CURSOR; }
    v = cJSON_GetObjectItemCaseSensitive(j, "limit");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "limit"; o->limit = (uint8_t)v->valuedouble; } else return "limit";
    return NULL;
}

cJSON *pn_r_todo_pull_enc(const pn_r_todo_pull_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "items", i->items ? (cJSON *)(uintptr_t)i->items : cJSON_CreateArray());
    if (i->has & PN_R_TODO_PULL_HAS_NEXT) cJSON_AddItemToObject(j, "next", cJSON_CreateString(i->next));
    return j;
}

const char *pn_q_card_put_dec(const cJSON *j, pn_q_card_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "card");
    if (v && !cJSON_IsNull(v)) { if (pn_m_card_dec(v, &o->card)) return "card"; } else return "card";
    return NULL;
}

const char *pn_q_card_del_dec(const cJSON *j, pn_q_card_del_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "why");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->why, sizeof o->why)) return "why"; o->has |= PN_Q_CARD_DEL_HAS_WHY; }
    return NULL;
}

cJSON *pn_r_card_list_enc(const pn_r_card_list_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    { cJSON *a = cJSON_AddArrayToObject(j, "ids"); for (int k = 0; k < i->n_ids && k < 24; k++) cJSON_AddItemToArray(a, cJSON_CreateString(i->ids[k])); }
    return j;
}

const char *pn_q_talk_put_dec(const cJSON *j, pn_q_talk_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "items");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsArray(v)) return "items"; o->items = v; } else return "items";
    return NULL;
}

const char *pn_q_act_put_dec(const cJSON *j, pn_q_act_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "act_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->act_id, sizeof o->act_id)) return "act_id"; } else return "act_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "card_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->card_id, sizeof o->card_id)) return "card_id"; o->has |= PN_Q_ACT_PUT_HAS_CARD_ID; }
    v = cJSON_GetObjectItemCaseSensitive(j, "run");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "run"; o->run = (uint8_t)pn_enum_from(PN_EN_RUN, v->valuestring); } else return "run";
    v = cJSON_GetObjectItemCaseSensitive(j, "st");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "st"; o->st = (uint8_t)pn_enum_from(PN_EN_ACT_ST, v->valuestring); } else return "st";
    v = cJSON_GetObjectItemCaseSensitive(j, "step");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "step"; o->step = (uint8_t)v->valuedouble; o->has |= PN_Q_ACT_PUT_HAS_STEP; }
    v = cJSON_GetObjectItemCaseSensitive(j, "steps");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "steps";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_steps >= 5) break;
            if (!gen_str(e, o->steps[o->n_steps], sizeof o->steps[o->n_steps])) return "steps";
            o->n_steps++;
        } o->has |= PN_Q_ACT_PUT_HAS_STEPS;
    }
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; o->has |= PN_Q_ACT_PUT_HAS_TITLE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->text, sizeof o->text)) return "text"; o->has |= PN_Q_ACT_PUT_HAS_TEXT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "yes");
    if (v && !cJSON_IsNull(v)) { if (pn_m_btn_dec(v, &o->yes)) return "yes"; o->has |= PN_Q_ACT_PUT_HAS_YES; }
    v = cJSON_GetObjectItemCaseSensitive(j, "no");
    if (v && !cJSON_IsNull(v)) { if (pn_m_btn_dec(v, &o->no)) return "no"; o->has |= PN_Q_ACT_PUT_HAS_NO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "err");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->err, sizeof o->err)) return "err"; o->has |= PN_Q_ACT_PUT_HAS_ERR; }
    return NULL;
}

const char *pn_q_ride_put_dec(const cJSON *j, pn_q_ride_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "ride");
    if (v && !cJSON_IsNull(v)) { if (pn_m_ride_dec(v, &o->ride)) return "ride"; } else return "ride";
    return NULL;
}

const char *pn_q_price_put_dec(const cJSON *j, pn_q_price_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "price");
    if (v && !cJSON_IsNull(v)) { if (pn_m_price_dec(v, &o->price)) return "price"; } else return "price";
    return NULL;
}

const char *pn_q_badge_set_dec(const cJSON *j, pn_q_badge_set_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "badge");
    if (v && !cJSON_IsNull(v)) { if (pn_m_badge_dec(v, &o->badge)) return "badge"; } else return "badge";
    return NULL;
}

const char *pn_q_badge_evt_dec(const cJSON *j, pn_q_badge_evt_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "opened");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "opened"; o->opened = cJSON_IsTrue(v); o->has |= PN_Q_BADGE_EVT_HAS_OPENED; }
    v = cJSON_GetObjectItemCaseSensitive(j, "peer");
    if (v && !cJSON_IsNull(v)) { if (pn_m_peer_dec(v, &o->peer)) return "peer"; o->has |= PN_Q_BADGE_EVT_HAS_PEER; }
    return NULL;
}

const char *pn_q_ai_put_dec(const cJSON *j, pn_q_ai_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "req_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->req_id, sizeof o->req_id)) return "req_id"; } else return "req_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "phase");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "phase"; o->phase = (uint8_t)pn_enum_from(PN_EN_AI_PHASE, v->valuestring); } else return "phase";
    v = cJSON_GetObjectItemCaseSensitive(j, "say");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->say, sizeof o->say)) return "say"; o->has |= PN_Q_AI_PUT_HAS_SAY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "kicker");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->kicker, sizeof o->kicker)) return "kicker"; o->has |= PN_Q_AI_PUT_HAS_KICKER; }
    v = cJSON_GetObjectItemCaseSensitive(j, "head");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->head, sizeof o->head)) return "head"; o->has |= PN_Q_AI_PUT_HAS_HEAD; }
    v = cJSON_GetObjectItemCaseSensitive(j, "body");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->body, sizeof o->body)) return "body"; o->has |= PN_Q_AI_PUT_HAS_BODY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "btns");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "btns";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_btns >= 3) break;
            if (pn_m_btn_dec(e, &o->btns[o->n_btns])) return "btns";
            o->n_btns++;
        } o->has |= PN_Q_AI_PUT_HAS_BTNS;
    }
    v = cJSON_GetObjectItemCaseSensitive(j, "link");
    if (v && !cJSON_IsNull(v)) { if (pn_m_btn_dec(v, &o->link)) return "link"; o->has |= PN_Q_AI_PUT_HAS_LINK; }
    v = cJSON_GetObjectItemCaseSensitive(j, "keep");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "keep"; o->keep = cJSON_IsTrue(v); o->has |= PN_Q_AI_PUT_HAS_KEEP; }
    v = cJSON_GetObjectItemCaseSensitive(j, "undo");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "undo"; o->undo = cJSON_IsTrue(v); o->has |= PN_Q_AI_PUT_HAS_UNDO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "record");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "record"; o->record = (uint8_t)pn_enum_from(PN_EN_REC_KIND, v->valuestring); o->has |= PN_Q_AI_PUT_HAS_RECORD; }
    v = cJSON_GetObjectItemCaseSensitive(j, "auto");
    if (v && !cJSON_IsNull(v)) { if (pn_m_action_dec(v, &o->auto_)) return "auto"; o->has |= PN_Q_AI_PUT_HAS_AUTO; }
    v = cJSON_GetObjectItemCaseSensitive(j, "err");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->err, sizeof o->err)) return "err"; o->has |= PN_Q_AI_PUT_HAS_ERR; }
    return NULL;
}

const char *pn_q_play_begin_dec(const cJSON *j, pn_q_play_begin_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "play_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "play_id"; o->play_id = (uint8_t)v->valuedouble; } else return "play_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_PLAY_KIND, v->valuestring); } else return "kind";
    v = cJSON_GetObjectItemCaseSensitive(j, "text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->text, sizeof o->text)) return "text"; o->has |= PN_Q_PLAY_BEGIN_HAS_TEXT; }
    return NULL;
}

const char *pn_q_play_end_dec(const cJSON *j, pn_q_play_end_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "play_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "play_id"; o->play_id = (uint8_t)v->valuedouble; } else return "play_id";
    return NULL;
}

const char *pn_q_rec_ctl_dec(const cJSON *j, pn_q_rec_ctl_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "do");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "do"; o->do_ = (uint8_t)pn_enum_from(PN_EN_REC_DO, v->valuestring); } else return "do";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; o->has |= PN_Q_REC_CTL_HAS_TITLE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "event_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->event_id, sizeof o->event_id)) return "event_id"; o->has |= PN_Q_REC_CTL_HAS_EVENT_ID; }
    return NULL;
}

cJSON *pn_r_rec_ctl_enc(const pn_r_rec_ctl_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    if (i->has & PN_R_REC_CTL_HAS_ID) cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    if (i->has & PN_R_REC_CTL_HAS_STATE) cJSON_AddItemToObject(j, "state", cJSON_CreateString(pn_enum_str(PN_EN_REC_STATE, i->state)));
    return j;
}

const char *pn_q_rec_list_dec(const cJSON *j, pn_q_rec_list_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_REC_KIND, v->valuestring); o->has |= PN_Q_REC_LIST_HAS_KIND; }
    v = cJSON_GetObjectItemCaseSensitive(j, "cursor");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->cursor, sizeof o->cursor)) return "cursor"; o->has |= PN_Q_REC_LIST_HAS_CURSOR; }
    v = cJSON_GetObjectItemCaseSensitive(j, "limit");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "limit"; o->limit = (uint8_t)v->valuedouble; } else return "limit";
    return NULL;
}

cJSON *pn_r_rec_list_enc(const pn_r_rec_list_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "items", i->items ? (cJSON *)(uintptr_t)i->items : cJSON_CreateArray());
    if (i->has & PN_R_REC_LIST_HAS_NEXT) cJSON_AddItemToObject(j, "next", cJSON_CreateString(i->next));
    return j;
}

const char *pn_q_rec_get_dec(const cJSON *j, pn_q_rec_get_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "seg_from");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "seg_from"; o->seg_from = (uint16_t)v->valuedouble; o->has |= PN_Q_REC_GET_HAS_SEG_FROM; }
    v = cJSON_GetObjectItemCaseSensitive(j, "mark_from");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "mark_from"; o->mark_from = (uint16_t)v->valuedouble; o->has |= PN_Q_REC_GET_HAS_MARK_FROM; }
    return NULL;
}

cJSON *pn_r_rec_get_enc(const pn_r_rec_get_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "rec", pn_m_rec_enc(&i->rec));
    cJSON_AddItemToObject(j, "segs", i->segs ? (cJSON *)(uintptr_t)i->segs : cJSON_CreateArray());
    cJSON_AddItemToObject(j, "marks", i->marks ? (cJSON *)(uintptr_t)i->marks : cJSON_CreateArray());
    cJSON_AddItemToObject(j, "more", cJSON_CreateBool(i->more));
    return j;
}

const char *pn_q_rec_ack_dec(const cJSON *j, pn_q_rec_ack_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "seg");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "seg"; o->seg = (uint16_t)v->valuedouble; } else return "seg";
    v = cJSON_GetObjectItemCaseSensitive(j, "crc32");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "crc32"; o->crc32 = (uint32_t)v->valuedouble; } else return "crc32";
    return NULL;
}

cJSON *pn_r_rec_ack_enc(const pn_r_rec_ack_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "acked", cJSON_CreateNumber((double)i->acked));
    return j;
}

const char *pn_q_rec_rename_dec(const cJSON *j, pn_q_rec_rename_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    return NULL;
}

const char *pn_q_rec_remove_dec(const cJSON *j, pn_q_rec_remove_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "hard");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "hard"; o->hard = cJSON_IsTrue(v); o->has |= PN_Q_REC_REMOVE_HAS_HARD; }
    return NULL;
}

const char *pn_q_rec_state_put_dec(const cJSON *j, pn_q_rec_state_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "state");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "state"; o->state = (uint8_t)pn_enum_from(PN_EN_REC_STATE, v->valuestring); } else return "state";
    v = cJSON_GetObjectItemCaseSensitive(j, "pct");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "pct"; o->pct = (uint8_t)v->valuedouble; o->has |= PN_Q_REC_STATE_PUT_HAS_PCT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "err");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->err, sizeof o->err)) return "err"; o->has |= PN_Q_REC_STATE_PUT_HAS_ERR; }
    return NULL;
}

const char *pn_q_minutes_put_dec(const cJSON *j, pn_q_minutes_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; } else return "rev";
    v = cJSON_GetObjectItemCaseSensitive(j, "title");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->title, sizeof o->title)) return "title"; } else return "title";
    v = cJSON_GetObjectItemCaseSensitive(j, "lines");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "lines";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_lines >= 3) break;
            if (!gen_str(e, o->lines[o->n_lines], sizeof o->lines[o->n_lines])) return "lines";
            o->n_lines++;
        }
    } else return "lines";
    v = cJSON_GetObjectItemCaseSensitive(j, "todos");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "todos";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_todos >= 5) break;
            if (pn_m_mtodo_dec(e, &o->todos[o->n_todos])) return "todos";
            o->n_todos++;
        }
    } else return "todos";
    v = cJSON_GetObjectItemCaseSensitive(j, "pages");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "pages"; o->pages = (uint16_t)v->valuedouble; } else return "pages";
    v = cJSON_GetObjectItemCaseSensitive(j, "n_utt");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "n_utt"; o->n_utt = (uint16_t)v->valuedouble; o->has |= PN_Q_MINUTES_PUT_HAS_N_UTT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "spks");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsArray(v)) return "spks"; o->spks = v; o->has |= PN_Q_MINUTES_PUT_HAS_SPKS; }
    return NULL;
}

const char *pn_q_text_put_dec(const cJSON *j, pn_q_text_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "rev");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "rev"; o->rev = (uint32_t)v->valuedouble; } else return "rev";
    v = cJSON_GetObjectItemCaseSensitive(j, "page");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "page"; o->page = (uint16_t)v->valuedouble; } else return "page";
    v = cJSON_GetObjectItemCaseSensitive(j, "pages");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "pages"; o->pages = (uint16_t)v->valuedouble; } else return "pages";
    v = cJSON_GetObjectItemCaseSensitive(j, "items");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsArray(v)) return "items"; o->items = v; } else return "items";
    return NULL;
}

const char *pn_q_caption_put_dec(const cJSON *j, pn_q_caption_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->text, sizeof o->text)) return "text"; } else return "text";
    v = cJSON_GetObjectItemCaseSensitive(j, "final");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "final"; o->final = cJSON_IsTrue(v); } else return "final";
    return NULL;
}

const char *pn_q_upload_ticket_dec(const cJSON *j, pn_q_upload_ticket_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "seg");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "seg"; o->seg = (uint16_t)v->valuedouble; } else return "seg";
    v = cJSON_GetObjectItemCaseSensitive(j, "url");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->url, sizeof o->url)) return "url"; } else return "url";
    v = cJSON_GetObjectItemCaseSensitive(j, "ctype");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ctype, sizeof o->ctype)) return "ctype"; o->has |= PN_Q_UPLOAD_TICKET_HAS_CTYPE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "expire");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "expire"; o->expire = (int64_t)v->valuedouble; } else return "expire";
    return NULL;
}

const char *pn_q_mark_put_dec(const cJSON *j, pn_q_mark_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "ms"; o->ms = (uint32_t)v->valuedouble; } else return "ms";
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_MARK_KIND, v->valuestring); } else return "kind";
    v = cJSON_GetObjectItemCaseSensitive(j, "text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->text, sizeof o->text)) return "text"; } else return "text";
    return NULL;
}

const char *pn_q_rec_watch_dec(const cJSON *j, pn_q_rec_watch_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "on");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "on"; o->on = cJSON_IsTrue(v); } else return "on";
    return NULL;
}

cJSON *pn_r_fs_stat_enc(const pn_r_fs_stat_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "info", pn_m_fs_info_enc(&i->info));
    return j;
}

const char *pn_q_fs_list_dec(const cJSON *j, pn_q_fs_list_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_FS_KIND, v->valuestring); } else return "kind";
    v = cJSON_GetObjectItemCaseSensitive(j, "cursor");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->cursor, sizeof o->cursor)) return "cursor"; o->has |= PN_Q_FS_LIST_HAS_CURSOR; }
    v = cJSON_GetObjectItemCaseSensitive(j, "limit");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "limit"; o->limit = (uint8_t)v->valuedouble; } else return "limit";
    return NULL;
}

cJSON *pn_r_fs_list_enc(const pn_r_fs_list_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "items", i->items ? (cJSON *)(uintptr_t)i->items : cJSON_CreateArray());
    if (i->has & PN_R_FS_LIST_HAS_NEXT) cJSON_AddItemToObject(j, "next", cJSON_CreateString(i->next));
    return j;
}

const char *pn_q_fs_remove_dec(const cJSON *j, pn_q_fs_remove_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "kind");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "kind"; o->kind = (uint8_t)pn_enum_from(PN_EN_FS_KIND, v->valuestring); } else return "kind";
    v = cJSON_GetObjectItemCaseSensitive(j, "ids");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "ids";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_ids >= 20) break;
            if (!gen_str(e, o->ids[o->n_ids], sizeof o->ids[o->n_ids])) return "ids";
            o->n_ids++;
        }
    } else return "ids";
    v = cJSON_GetObjectItemCaseSensitive(j, "hard");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "hard"; o->hard = cJSON_IsTrue(v); o->has |= PN_Q_FS_REMOVE_HAS_HARD; }
    return NULL;
}

cJSON *pn_r_fs_remove_enc(const pn_r_fs_remove_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    cJSON_AddItemToObject(j, "freed_kb", cJSON_CreateNumber((double)i->freed_kb));
    return j;
}

const char *pn_q_fs_restore_dec(const cJSON *j, pn_q_fs_restore_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "ids");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "ids";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_ids >= 20) break;
            if (!gen_str(e, o->ids[o->n_ids], sizeof o->ids[o->n_ids])) return "ids";
            o->n_ids++;
        }
    } else return "ids";
    return NULL;
}

cJSON *pn_r_fs_restore_enc(const pn_r_fs_restore_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    return j;
}

const char *pn_q_fs_clean_dec(const cJSON *j, pn_q_fs_clean_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "dry");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "dry"; o->dry = cJSON_IsTrue(v); } else return "dry";
    return NULL;
}

cJSON *pn_r_fs_clean_enc(const pn_r_fs_clean_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    cJSON_AddItemToObject(j, "freed_kb", cJSON_CreateNumber((double)i->freed_kb));
    return j;
}

const char *pn_q_fs_check_dec(const cJSON *j, pn_q_fs_check_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "repair");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "repair"; o->repair = cJSON_IsTrue(v); o->has |= PN_Q_FS_CHECK_HAS_REPAIR; }
    return NULL;
}

cJSON *pn_r_fs_check_enc(const pn_r_fs_check_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "op_id", cJSON_CreateNumber((double)i->op_id));
    return j;
}

cJSON *pn_r_fs_format_enc(const pn_r_fs_format_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "op_id", cJSON_CreateNumber((double)i->op_id));
    return j;
}

const char *pn_q_usb_drive_dec(const cJSON *j, pn_q_usb_drive_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "on");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "on"; o->on = cJSON_IsTrue(v); } else return "on";
    return NULL;
}

cJSON *pn_r_usb_drive_enc(const pn_r_usb_drive_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "op_id", cJSON_CreateNumber((double)i->op_id));
    return j;
}

const char *pn_q_file_open_dec(const cJSON *j, pn_q_file_open_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "src");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "src"; o->src = (uint8_t)pn_enum_from(PN_EN_XFER_SRC, v->valuestring); } else return "src";
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "file");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->file, sizeof o->file)) return "file"; } else return "file";
    v = cJSON_GetObjectItemCaseSensitive(j, "off");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "off"; o->off = (uint32_t)v->valuedouble; o->has |= PN_Q_FILE_OPEN_HAS_OFF; }
    return NULL;
}

cJSON *pn_r_file_open_enc(const pn_r_file_open_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "xfer", cJSON_CreateNumber((double)i->xfer));
    cJSON_AddItemToObject(j, "size", cJSON_CreateNumber((double)i->size));
    if (i->has & PN_R_FILE_OPEN_HAS_CRC32) cJSON_AddItemToObject(j, "crc32", cJSON_CreateNumber((double)i->crc32));
    return j;
}

const char *pn_q_xfer_ack_dec(const cJSON *j, pn_q_xfer_ack_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "xfer");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "xfer"; o->xfer = (uint8_t)v->valuedouble; } else return "xfer";
    v = cJSON_GetObjectItemCaseSensitive(j, "off");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "off"; o->off = (uint32_t)v->valuedouble; } else return "off";
    v = cJSON_GetObjectItemCaseSensitive(j, "crc32");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "crc32"; o->crc32 = (uint32_t)v->valuedouble; o->has |= PN_Q_XFER_ACK_HAS_CRC32; }
    return NULL;
}

const char *pn_q_xfer_abort_dec(const cJSON *j, pn_q_xfer_abort_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "xfer");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "xfer"; o->xfer = (uint8_t)v->valuedouble; } else return "xfer";
    return NULL;
}

const char *pn_q_call_put_dec(const cJSON *j, pn_q_call_put_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "call_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->call_id, sizeof o->call_id)) return "call_id"; } else return "call_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "backend");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "backend"; o->backend = (uint8_t)pn_enum_from(PN_EN_CALL_BACKEND, v->valuestring); } else return "backend";
    v = cJSON_GetObjectItemCaseSensitive(j, "phase");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "phase"; o->phase = (uint8_t)pn_enum_from(PN_EN_CALL_PHASE, v->valuestring); } else return "phase";
    v = cJSON_GetObjectItemCaseSensitive(j, "name");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->name, sizeof o->name)) return "name"; o->has |= PN_Q_CALL_PUT_HAS_NAME; }
    v = cJSON_GetObjectItemCaseSensitive(j, "number");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->number, sizeof o->number)) return "number"; o->has |= PN_Q_CALL_PUT_HAS_NUMBER; }
    v = cJSON_GetObjectItemCaseSensitive(j, "label");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->label, sizeof o->label)) return "label"; o->has |= PN_Q_CALL_PUT_HAS_LABEL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "brain");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "brain"; o->brain = (uint8_t)pn_enum_from(PN_EN_CALL_BY, v->valuestring); o->has |= PN_Q_CALL_PUT_HAS_BRAIN; }
    v = cJSON_GetObjectItemCaseSensitive(j, "by");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "by"; o->by = (uint8_t)pn_enum_from(PN_EN_CALL_BY, v->valuestring); o->has |= PN_Q_CALL_PUT_HAS_BY; }
    v = cJSON_GetObjectItemCaseSensitive(j, "reason");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "reason"; o->reason = (uint8_t)pn_enum_from(PN_EN_CALL_REASON, v->valuestring); o->has |= PN_Q_CALL_PUT_HAS_REASON; }
    v = cJSON_GetObjectItemCaseSensitive(j, "can");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "can"; o->can = (uint16_t)v->valuedouble; } else return "can";
    v = cJSON_GetObjectItemCaseSensitive(j, "handoff_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "handoff_ms"; o->handoff_ms = (uint32_t)v->valuedouble; o->has |= PN_Q_CALL_PUT_HAS_HANDOFF_MS; }
    v = cJSON_GetObjectItemCaseSensitive(j, "started");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, -9007199254740992.0, 9007199254740992.0)) return "started"; o->started = (int64_t)v->valuedouble; o->has |= PN_Q_CALL_PUT_HAS_STARTED; }
    v = cJSON_GetObjectItemCaseSensitive(j, "dur_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "dur_ms"; o->dur_ms = (uint32_t)v->valuedouble; o->has |= PN_Q_CALL_PUT_HAS_DUR_MS; }
    v = cJSON_GetObjectItemCaseSensitive(j, "repeat");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "repeat"; o->repeat = (uint8_t)v->valuedouble; o->has |= PN_Q_CALL_PUT_HAS_REPEAT; }
    v = cJSON_GetObjectItemCaseSensitive(j, "demo");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "demo"; o->demo = cJSON_IsTrue(v); o->has |= PN_Q_CALL_PUT_HAS_DEMO; }
    return NULL;
}

const char *pn_q_call_line_dec(const cJSON *j, pn_q_call_line_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "call_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->call_id, sizeof o->call_id)) return "call_id"; } else return "call_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "seq");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "seq"; o->seq = (uint16_t)v->valuedouble; } else return "seq";
    v = cJSON_GetObjectItemCaseSensitive(j, "who");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "who"; o->who = (uint8_t)pn_enum_from(PN_EN_CALL_WHO, v->valuestring); } else return "who";
    v = cJSON_GetObjectItemCaseSensitive(j, "text");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->text, sizeof o->text)) return "text"; } else return "text";
    v = cJSON_GetObjectItemCaseSensitive(j, "partial");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "partial"; o->partial = cJSON_IsTrue(v); o->has |= PN_Q_CALL_LINE_HAS_PARTIAL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "st");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->st, sizeof o->st)) return "st"; o->has |= PN_Q_CALL_LINE_HAS_ST; }
    return NULL;
}

const char *pn_q_call_options_dec(const cJSON *j, pn_q_call_options_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "call_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->call_id, sizeof o->call_id)) return "call_id"; } else return "call_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "turn");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "turn"; o->turn = (uint16_t)v->valuedouble; } else return "turn";
    v = cJSON_GetObjectItemCaseSensitive(j, "options");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "options";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_options >= 3) break;
            if (!gen_str(e, o->options[o->n_options], sizeof o->options[o->n_options])) return "options";
            o->n_options++;
        }
    } else return "options";
    v = cJSON_GetObjectItemCaseSensitive(j, "deadline_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "deadline_ms"; o->deadline_ms = (uint32_t)v->valuedouble; } else return "deadline_ms";
    return NULL;
}

const char *pn_q_call_alert_dec(const cJSON *j, pn_q_call_alert_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "call_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->call_id, sizeof o->call_id)) return "call_id"; } else return "call_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "reason");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->reason, sizeof o->reason)) return "reason"; } else return "reason";
    v = cJSON_GetObjectItemCaseSensitive(j, "deadline_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "deadline_ms"; o->deadline_ms = (uint32_t)v->valuedouble; } else return "deadline_ms";
    return NULL;
}

const char *pn_q_call_summary_dec(const cJSON *j, pn_q_call_summary_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "call_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->call_id, sizeof o->call_id)) return "call_id"; } else return "call_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "rec_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->rec_id, sizeof o->rec_id)) return "rec_id"; } else return "rec_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "name");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->name, sizeof o->name)) return "name"; o->has |= PN_Q_CALL_SUMMARY_HAS_NAME; }
    v = cJSON_GetObjectItemCaseSensitive(j, "label");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->label, sizeof o->label)) return "label"; o->has |= PN_Q_CALL_SUMMARY_HAS_LABEL; }
    v = cJSON_GetObjectItemCaseSensitive(j, "outcome");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->outcome, sizeof o->outcome)) return "outcome"; o->has |= PN_Q_CALL_SUMMARY_HAS_OUTCOME; }
    v = cJSON_GetObjectItemCaseSensitive(j, "lines");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "lines";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_lines >= 3) break;
            if (!gen_str(e, o->lines[o->n_lines], sizeof o->lines[o->n_lines])) return "lines";
            o->n_lines++;
        }
    } else return "lines";
    v = cJSON_GetObjectItemCaseSensitive(j, "todos");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "todos";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_todos >= 3) break;
            if (pn_m_ctodo_dec(e, &o->todos[o->n_todos])) return "todos";
            o->n_todos++;
        } o->has |= PN_Q_CALL_SUMMARY_HAS_TODOS;
    }
    v = cJSON_GetObjectItemCaseSensitive(j, "dur_ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "dur_ms"; o->dur_ms = (uint32_t)v->valuedouble; } else return "dur_ms";
    return NULL;
}

const char *pn_q_call_cmd_done_dec(const cJSON *j, pn_q_call_cmd_done_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "call_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->call_id, sizeof o->call_id)) return "call_id"; } else return "call_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "cmd");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "cmd"; o->cmd = (uint8_t)pn_enum_from(PN_EN_CALL_CMD, v->valuestring); } else return "cmd";
    v = cJSON_GetObjectItemCaseSensitive(j, "ok");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "ok"; o->ok = cJSON_IsTrue(v); } else return "ok";
    v = cJSON_GetObjectItemCaseSensitive(j, "err");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->err, sizeof o->err)) return "err"; o->has |= PN_Q_CALL_CMD_DONE_HAS_ERR; }
    return NULL;
}

cJSON *pn_r_wifi_scan_enc(const pn_r_wifi_scan_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "op_id", cJSON_CreateNumber((double)i->op_id));
    return j;
}

cJSON *pn_r_wifi_list_enc(const pn_r_wifi_list_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "net", pn_m_net_enc(&i->net));
    { cJSON *a = cJSON_AddArrayToObject(j, "saved"); for (int k = 0; k < i->n_saved && k < 5; k++) cJSON_AddItemToArray(a, pn_m_ap_enc(&i->saved[k])); }
    return j;
}

const char *pn_q_wifi_set_dec(const cJSON *j, pn_q_wifi_set_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "ssid");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ssid, sizeof o->ssid)) return "ssid"; } else return "ssid";
    v = cJSON_GetObjectItemCaseSensitive(j, "psk");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->psk, sizeof o->psk)) return "psk"; o->has |= PN_Q_WIFI_SET_HAS_PSK; }
    v = cJSON_GetObjectItemCaseSensitive(j, "hidden");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "hidden"; o->hidden = cJSON_IsTrue(v); o->has |= PN_Q_WIFI_SET_HAS_HIDDEN; }
    return NULL;
}

const char *pn_q_wifi_del_dec(const cJSON *j, pn_q_wifi_del_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "ssid");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ssid, sizeof o->ssid)) return "ssid"; } else return "ssid";
    return NULL;
}

const char *pn_q_lan_open_dec(const cJSON *j, pn_q_lan_open_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "ttl_s");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "ttl_s"; o->ttl_s = (uint16_t)v->valuedouble; } else return "ttl_s";
    return NULL;
}

cJSON *pn_r_lan_open_enc(const pn_r_lan_open_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "st", cJSON_CreateString(pn_enum_str(PN_EN_LAN_ST, i->st)));
    if (i->has & PN_R_LAN_OPEN_HAS_IP) cJSON_AddItemToObject(j, "ip", cJSON_CreateString(i->ip));
    if (i->has & PN_R_LAN_OPEN_HAS_PORT) cJSON_AddItemToObject(j, "port", cJSON_CreateNumber((double)i->port));
    if (i->has & PN_R_LAN_OPEN_HAS_SID) cJSON_AddItemToObject(j, "sid", gen_hex_new(i->sid, 16));
    return j;
}

const char *pn_q_ota_begin_dec(const cJSON *j, pn_q_ota_begin_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "target");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "target"; o->target = (uint8_t)pn_enum_from(PN_EN_OTA_TARGET, v->valuestring); } else return "target";
    v = cJSON_GetObjectItemCaseSensitive(j, "ver");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->ver, sizeof o->ver)) return "ver"; } else return "ver";
    v = cJSON_GetObjectItemCaseSensitive(j, "size");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "size"; o->size = (uint32_t)v->valuedouble; } else return "size";
    v = cJSON_GetObjectItemCaseSensitive(j, "sha256");
    if (v && !cJSON_IsNull(v)) { if (!gen_hex(v, o->sha256, 32)) return "sha256"; } else return "sha256";
    v = cJSON_GetObjectItemCaseSensitive(j, "kid");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "kid"; o->kid = (uint8_t)v->valuedouble; } else return "kid";
    v = cJSON_GetObjectItemCaseSensitive(j, "sig");
    if (v && !cJSON_IsNull(v)) { if (!gen_hex(v, o->sig, 64)) return "sig"; } else return "sig";
    v = cJSON_GetObjectItemCaseSensitive(j, "off");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "off"; o->off = (uint32_t)v->valuedouble; o->has |= PN_Q_OTA_BEGIN_HAS_OFF; }
    return NULL;
}

cJSON *pn_r_ota_begin_enc(const pn_r_ota_begin_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "xfer", cJSON_CreateNumber((double)i->xfer));
    cJSON_AddItemToObject(j, "off", cJSON_CreateNumber((double)i->off));
    return j;
}

const char *pn_q_ota_end_dec(const cJSON *j, pn_q_ota_end_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "target");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "target"; o->target = (uint8_t)pn_enum_from(PN_EN_OTA_TARGET, v->valuestring); } else return "target";
    return NULL;
}

cJSON *pn_r_ota_end_enc(const pn_r_ota_end_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "op_id", cJSON_CreateNumber((double)i->op_id));
    return j;
}

const char *pn_q_diag_start_dec(const cJSON *j, pn_q_diag_start_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "suite");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsString(v)) return "suite"; o->suite = (uint8_t)pn_enum_from(PN_EN_DIAG_SUITE, v->valuestring); o->has |= PN_Q_DIAG_START_HAS_SUITE; }
    v = cJSON_GetObjectItemCaseSensitive(j, "ids");
    if (v && !cJSON_IsNull(v)) {
        if (!cJSON_IsArray(v)) return "ids";
        const cJSON *e; cJSON_ArrayForEach(e, v) {
            if (o->n_ids >= 24) break;
            if (!gen_str(e, o->ids[o->n_ids], sizeof o->ids[o->n_ids])) return "ids";
            o->n_ids++;
        } o->has |= PN_Q_DIAG_START_HAS_IDS;
    }
    return NULL;
}

cJSON *pn_r_diag_start_enc(const pn_r_diag_start_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "run", cJSON_CreateNumber((double)i->run));
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    return j;
}

const char *pn_q_diag_human_dec(const cJSON *j, pn_q_diag_human_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->id, sizeof o->id)) return "id"; } else return "id";
    v = cJSON_GetObjectItemCaseSensitive(j, "ok");
    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsBool(v)) return "ok"; o->ok = cJSON_IsTrue(v); } else return "ok";
    return NULL;
}

const char *pn_q_diag_last_dec(const cJSON *j, pn_q_diag_last_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "from");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "from"; o->from = (uint16_t)v->valuedouble; } else return "from";
    return NULL;
}

cJSON *pn_r_diag_last_enc(const pn_r_diag_last_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    cJSON_AddItemToObject(j, "items", i->items ? (cJSON *)(uintptr_t)i->items : cJSON_CreateArray());
    cJSON_AddItemToObject(j, "more", cJSON_CreateBool(i->more));
    return j;
}

const char *pn_q_evt_pull_dec(const cJSON *j, pn_q_evt_pull_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "since");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 4294967295.0)) return "since"; o->since = (uint32_t)v->valuedouble; } else return "since";
    v = cJSON_GetObjectItemCaseSensitive(j, "limit");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 255.0)) return "limit"; o->limit = (uint8_t)v->valuedouble; } else return "limit";
    return NULL;
}

cJSON *pn_r_evt_pull_enc(const pn_r_evt_pull_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "items", i->items ? (cJSON *)(uintptr_t)i->items : cJSON_CreateArray());
    cJSON_AddItemToObject(j, "next", cJSON_CreateNumber((double)i->next));
    cJSON_AddItemToObject(j, "lost", cJSON_CreateNumber((double)i->lost));
    return j;
}

cJSON *pn_r_crash_get_enc(const pn_r_crash_get_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "found", cJSON_CreateBool(i->found));
    if (i->has & PN_R_CRASH_GET_HAS_WHY) cJSON_AddItemToObject(j, "why", cJSON_CreateString(i->why));
    if (i->has & PN_R_CRASH_GET_HAS_TASK) cJSON_AddItemToObject(j, "task", cJSON_CreateString(i->task));
    if (i->has & PN_R_CRASH_GET_HAS_PC) cJSON_AddItemToObject(j, "pc", cJSON_CreateString(i->pc));
    if (i->has & PN_R_CRASH_GET_HAS_VER) cJSON_AddItemToObject(j, "ver", cJSON_CreateString(i->ver));
    if (i->has & PN_R_CRASH_GET_HAS_AT) cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    if (i->has & PN_R_CRASH_GET_HAS_SIZE) cJSON_AddItemToObject(j, "size", cJSON_CreateNumber((double)i->size));
    return j;
}

cJSON *pn_r_fac_info_enc(const pn_r_fac_info_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "device_id", cJSON_CreateString(i->device_id));
    cJSON_AddItemToObject(j, "sn", cJSON_CreateString(i->sn));
    cJSON_AddItemToObject(j, "hw", cJSON_CreateString(i->hw));
    cJSON_AddItemToObject(j, "mac_c6", cJSON_CreateString(i->mac_c6));
    cJSON_AddItemToObject(j, "locked", cJSON_CreateBool(i->locked));
    cJSON_AddItemToObject(j, "fw", pn_m_fw_enc(&i->fw));
    return j;
}

const char *pn_q_fac_write_dec(const cJSON *j, pn_q_fac_write_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "device_id");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->device_id, sizeof o->device_id)) return "device_id"; } else return "device_id";
    v = cJSON_GetObjectItemCaseSensitive(j, "sn");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->sn, sizeof o->sn)) return "sn"; } else return "sn";
    v = cJSON_GetObjectItemCaseSensitive(j, "hw");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->hw, sizeof o->hw)) return "hw"; } else return "hw";
    v = cJSON_GetObjectItemCaseSensitive(j, "secret");
    if (v && !cJSON_IsNull(v)) { if (!gen_hex(v, o->secret, 32)) return "secret"; } else return "secret";
    return NULL;
}

cJSON *pn_r_fac_write_enc(const pn_r_fac_write_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "info_mac", gen_hex_new(i->info_mac, 32));
    return j;
}

const char *pn_q_fac_key_dec(const cJSON *j, pn_q_fac_key_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "key");
    if (v && !cJSON_IsNull(v)) { if (!gen_str(v, o->key, sizeof o->key)) return "key"; } else return "key";
    v = cJSON_GetObjectItemCaseSensitive(j, "ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "ms"; o->ms = (uint16_t)v->valuedouble; } else return "ms";
    return NULL;
}

const char *pn_q_fac_tap_dec(const cJSON *j, pn_q_fac_tap_t *o)
{
    memset(o, 0, sizeof *o);
    if (!cJSON_IsObject(j)) return "obj";
    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(j, "x");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "x"; o->x = (uint16_t)v->valuedouble; } else return "x";
    v = cJSON_GetObjectItemCaseSensitive(j, "y");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "y"; o->y = (uint16_t)v->valuedouble; } else return "y";
    v = cJSON_GetObjectItemCaseSensitive(j, "x2");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "x2"; o->x2 = (uint16_t)v->valuedouble; o->has |= PN_Q_FAC_TAP_HAS_X2; }
    v = cJSON_GetObjectItemCaseSensitive(j, "y2");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "y2"; o->y2 = (uint16_t)v->valuedouble; o->has |= PN_Q_FAC_TAP_HAS_Y2; }
    v = cJSON_GetObjectItemCaseSensitive(j, "ms");
    if (v && !cJSON_IsNull(v)) { if (!gen_num(v, 0.0, 65535.0)) return "ms"; o->ms = (uint16_t)v->valuedouble; o->has |= PN_Q_FAC_TAP_HAS_MS; }
    return NULL;
}

cJSON *pn_r_fac_shot_enc(const pn_r_fac_shot_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddItemToObject(j, "xfer", cJSON_CreateNumber((double)i->xfer));
    cJSON_AddItemToObject(j, "w", cJSON_CreateNumber((double)i->w));
    cJSON_AddItemToObject(j, "h", cJSON_CreateNumber((double)i->h));
    cJSON_AddItemToObject(j, "size", cJSON_CreateNumber((double)i->size));
    return j;
}

cJSON *pn_p_state_enc(const pn_p_state_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "state");
    cJSON_AddItemToObject(j, "boot_id", cJSON_CreateNumber((double)i->boot_id));
    cJSON_AddItemToObject(j, "boot_why", cJSON_CreateString(pn_enum_str(PN_EN_BOOT_WHY, i->boot_why)));
    cJSON_AddItemToObject(j, "up_s", cJSON_CreateNumber((double)i->up_s));
    cJSON_AddItemToObject(j, "batt", cJSON_CreateNumber((double)i->batt));
    cJSON_AddItemToObject(j, "batt_mv", cJSON_CreateNumber((double)i->batt_mv));
    cJSON_AddItemToObject(j, "ext_power", cJSON_CreateBool(i->ext_power));
    cJSON_AddItemToObject(j, "low", cJSON_CreateBool(i->low));
    if (i->has & PN_P_STATE_HAS_TEMP) cJSON_AddItemToObject(j, "temp", cJSON_CreateNumber((double)i->temp));
    cJSON_AddItemToObject(j, "screen", cJSON_CreateBool(i->screen));
    cJSON_AddItemToObject(j, "net", pn_m_net_enc(&i->net));
    cJSON_AddItemToObject(j, "fs", pn_m_fs_info_enc(&i->fs));
    cJSON_AddItemToObject(j, "fw", pn_m_fw_enc(&i->fw));
    if (i->has & PN_P_STATE_HAS_REC) cJSON_AddItemToObject(j, "rec", cJSON_CreateString(i->rec));
    cJSON_AddItemToObject(j, "ancs", cJSON_CreateBool(i->ancs));
    cJSON_AddItemToObject(j, "time_ok", cJSON_CreateBool(i->time_ok));
    cJSON_AddItemToObject(j, "revs", pn_m_revs_enc(&i->revs));
    cJSON_AddItemToObject(j, "pending", cJSON_CreateNumber((double)i->pending));
    return j;
}

cJSON *pn_p_settings_chg_enc(const pn_p_settings_chg_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "settings_chg");
    if (i->has & PN_P_SETTINGS_CHG_HAS_SET) cJSON_AddItemToObject(j, "set", pn_m_settings_enc(&i->set));
    if (i->has & PN_P_SETTINGS_CHG_HAS_CALL) cJSON_AddItemToObject(j, "call", pn_m_call_cfg_enc(&i->call));
    return j;
}

cJSON *pn_p_time_req_enc(const pn_p_time_req_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "time_req");
    cJSON_AddItemToObject(j, "why", cJSON_CreateString(i->why));
    return j;
}

cJSON *pn_p_poke_enc(const pn_p_poke_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "poke");
    cJSON_AddItemToObject(j, "why", cJSON_CreateString(pn_enum_str(PN_EN_POKE_WHY, i->why)));
    if (i->has & PN_P_POKE_HAS_ACT_ID) cJSON_AddItemToObject(j, "act_id", cJSON_CreateString(i->act_id));
    return j;
}

cJSON *pn_p_op_done_enc(const pn_p_op_done_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "op_done");
    cJSON_AddItemToObject(j, "op_id", cJSON_CreateNumber((double)i->op_id));
    cJSON_AddItemToObject(j, "op", cJSON_CreateString(i->op));
    cJSON_AddItemToObject(j, "ok", cJSON_CreateBool(i->ok));
    if (i->has & PN_P_OP_DONE_HAS_ERR) cJSON_AddItemToObject(j, "err", cJSON_CreateString(i->err));
    if (i->has & PN_P_OP_DONE_HAS_TEXT) cJSON_AddItemToObject(j, "text", cJSON_CreateString(i->text));
    return j;
}

cJSON *pn_p_reject_evt_enc(const pn_p_reject_evt_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "reject_evt");
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    return j;
}

cJSON *pn_p_reset_notify_enc(const pn_p_reset_notify_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "reset_notify");
    cJSON_AddItemToObject(j, "ended", pn_m_ended_enc(&i->ended));
    return j;
}

cJSON *pn_p_todo_op_enc(const pn_p_todo_op_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "todo_op");
    cJSON_AddItemToObject(j, "op_id", cJSON_CreateString(i->op_id));
    cJSON_AddItemToObject(j, "todo", pn_m_todo_enc(&i->todo));
    cJSON_AddItemToObject(j, "what", cJSON_CreateString(i->what));
    return j;
}

cJSON *pn_p_card_ack_enc(const pn_p_card_ack_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "card_ack");
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "rev", cJSON_CreateNumber((double)i->rev));
    cJSON_AddItemToObject(j, "key", cJSON_CreateString(pn_enum_str(PN_EN_CARD_KEY, i->key)));
    if (i->has & PN_P_CARD_ACK_HAS_CHIP) cJSON_AddItemToObject(j, "chip", cJSON_CreateString(i->chip));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    cJSON_AddItemToObject(j, "via", cJSON_CreateString(pn_enum_str(PN_EN_VIA, i->via)));
    return j;
}

cJSON *pn_p_act_do_enc(const pn_p_act_do_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "act_do");
    cJSON_AddItemToObject(j, "act_id", cJSON_CreateString(i->act_id));
    cJSON_AddItemToObject(j, "run", cJSON_CreateString(pn_enum_str(PN_EN_RUN, i->run)));
    if (i->has & PN_P_ACT_DO_HAS_CARD_ID) cJSON_AddItemToObject(j, "card_id", cJSON_CreateString(i->card_id));
    if (i->has & PN_P_ACT_DO_HAS_REF) cJSON_AddItemToObject(j, "ref", cJSON_CreateString(i->ref));
    if (i->has & PN_P_ACT_DO_HAS_ARG) cJSON_AddItemToObject(j, "arg", cJSON_CreateString(i->arg));
    if (i->has & PN_P_ACT_DO_HAS_CHIPS) { cJSON *a = cJSON_AddArrayToObject(j, "chips"); for (int k = 0; k < i->n_chips && k < 4; k++) cJSON_AddItemToArray(a, cJSON_CreateString(i->chips[k])); }
    cJSON_AddItemToObject(j, "confirmed", cJSON_CreateBool(i->confirmed));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    return j;
}

cJSON *pn_p_badge_show_enc(const pn_p_badge_show_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "badge_show");
    cJSON_AddItemToObject(j, "on", cJSON_CreateBool(i->on));
    if (i->has & PN_P_BADGE_SHOW_HAS_TAPPED) cJSON_AddItemToObject(j, "tapped", cJSON_CreateBool(i->tapped));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    return j;
}

cJSON *pn_p_ai_begin_enc(const pn_p_ai_begin_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "ai_begin");
    cJSON_AddItemToObject(j, "req_id", cJSON_CreateString(i->req_id));
    cJSON_AddItemToObject(j, "stream", cJSON_CreateNumber((double)i->stream));
    cJSON_AddItemToObject(j, "kind", cJSON_CreateString(pn_enum_str(PN_EN_VOICE_KIND, i->kind)));
    if (i->has & PN_P_AI_BEGIN_HAS_PAGE) cJSON_AddItemToObject(j, "page", cJSON_CreateString(i->page));
    if (i->has & PN_P_AI_BEGIN_HAS_CARD_ID) cJSON_AddItemToObject(j, "card_id", cJSON_CreateString(i->card_id));
    if (i->has & PN_P_AI_BEGIN_HAS_EVENT_ID) cJSON_AddItemToObject(j, "event_id", cJSON_CreateString(i->event_id));
    if (i->has & PN_P_AI_BEGIN_HAS_TODO_ID) cJSON_AddItemToObject(j, "todo_id", cJSON_CreateString(i->todo_id));
    if (i->has & PN_P_AI_BEGIN_HAS_ACT_ID) cJSON_AddItemToObject(j, "act_id", cJSON_CreateString(i->act_id));
    if (i->has & PN_P_AI_BEGIN_HAS_CALL_ID) cJSON_AddItemToObject(j, "call_id", cJSON_CreateString(i->call_id));
    if (i->has & PN_P_AI_BEGIN_HAS_REC_ID) cJSON_AddItemToObject(j, "rec_id", cJSON_CreateString(i->rec_id));
    if (i->has & PN_P_AI_BEGIN_HAS_REC_MS) cJSON_AddItemToObject(j, "rec_ms", cJSON_CreateNumber((double)i->rec_ms));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    return j;
}

cJSON *pn_p_ai_end_enc(const pn_p_ai_end_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "ai_end");
    cJSON_AddItemToObject(j, "req_id", cJSON_CreateString(i->req_id));
    cJSON_AddItemToObject(j, "ms", cJSON_CreateNumber((double)i->ms));
    cJSON_AddItemToObject(j, "cancelled", cJSON_CreateBool(i->cancelled));
    return j;
}

cJSON *pn_p_ai_undo_enc(const pn_p_ai_undo_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "ai_undo");
    cJSON_AddItemToObject(j, "req_id", cJSON_CreateString(i->req_id));
    return j;
}

cJSON *pn_p_play_evt_enc(const pn_p_play_evt_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "play_evt");
    cJSON_AddItemToObject(j, "play_id", cJSON_CreateNumber((double)i->play_id));
    cJSON_AddItemToObject(j, "st", cJSON_CreateString(pn_enum_str(PN_EN_PLAY_ST, i->st)));
    if (i->has & PN_P_PLAY_EVT_HAS_LOST) cJSON_AddItemToObject(j, "lost", cJSON_CreateNumber((double)i->lost));
    return j;
}

cJSON *pn_p_rec_evt_enc(const pn_p_rec_evt_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "rec_evt");
    cJSON_AddItemToObject(j, "rec", pn_m_rec_enc(&i->rec));
    return j;
}

cJSON *pn_p_rec_seg_enc(const pn_p_rec_seg_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "rec_seg");
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "seg", pn_m_segment_enc(&i->seg));
    return j;
}

cJSON *pn_p_rec_mark_enc(const pn_p_rec_mark_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "rec_mark");
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "mark", pn_m_mark_enc(&i->mark));
    return j;
}

cJSON *pn_p_rec_level_enc(const pn_p_rec_level_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "rec_level");
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "ms", cJSON_CreateNumber((double)i->ms));
    cJSON_AddItemToObject(j, "db", cJSON_CreateNumber((double)i->db));
    return j;
}

cJSON *pn_p_text_need_enc(const pn_p_text_need_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "text_need");
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "page", cJSON_CreateNumber((double)i->page));
    return j;
}

cJSON *pn_p_mtodo_add_enc(const pn_p_mtodo_add_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "mtodo_add");
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    { cJSON *a = cJSON_AddArrayToObject(j, "idx"); for (int k = 0; k < i->n_idx && k < 5; k++) cJSON_AddItemToArray(a, cJSON_CreateNumber((double)i->idx[k])); }
    return j;
}

cJSON *pn_p_upload_done_enc(const pn_p_upload_done_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "upload_done");
    cJSON_AddItemToObject(j, "id", cJSON_CreateString(i->id));
    cJSON_AddItemToObject(j, "seg", cJSON_CreateNumber((double)i->seg));
    cJSON_AddItemToObject(j, "ok", cJSON_CreateBool(i->ok));
    cJSON_AddItemToObject(j, "code", cJSON_CreateNumber((double)i->code));
    return j;
}

cJSON *pn_p_fs_evt_enc(const pn_p_fs_evt_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "fs_evt");
    cJSON_AddItemToObject(j, "info", pn_m_fs_info_enc(&i->info));
    return j;
}

cJSON *pn_p_xfer_ack_enc(const pn_p_xfer_ack_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "xfer_ack");
    cJSON_AddItemToObject(j, "xfer", cJSON_CreateNumber((double)i->xfer));
    cJSON_AddItemToObject(j, "off", cJSON_CreateNumber((double)i->off));
    if (i->has & PN_P_XFER_ACK_HAS_CRC32) cJSON_AddItemToObject(j, "crc32", cJSON_CreateNumber((double)i->crc32));
    return j;
}

cJSON *pn_p_xfer_end_enc(const pn_p_xfer_end_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "xfer_end");
    cJSON_AddItemToObject(j, "xfer", cJSON_CreateNumber((double)i->xfer));
    cJSON_AddItemToObject(j, "ok", cJSON_CreateBool(i->ok));
    cJSON_AddItemToObject(j, "size", cJSON_CreateNumber((double)i->size));
    cJSON_AddItemToObject(j, "crc32", cJSON_CreateNumber((double)i->crc32));
    if (i->has & PN_P_XFER_END_HAS_ERR) cJSON_AddItemToObject(j, "err", cJSON_CreateString(i->err));
    return j;
}

cJSON *pn_p_call_evt_enc(const pn_p_call_evt_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "call_evt");
    cJSON_AddItemToObject(j, "call_id", cJSON_CreateString(i->call_id));
    cJSON_AddItemToObject(j, "backend", cJSON_CreateString(pn_enum_str(PN_EN_CALL_BACKEND, i->backend)));
    cJSON_AddItemToObject(j, "phase", cJSON_CreateString(pn_enum_str(PN_EN_CALL_PHASE, i->phase)));
    if (i->has & PN_P_CALL_EVT_HAS_NAME) cJSON_AddItemToObject(j, "name", cJSON_CreateString(i->name));
    if (i->has & PN_P_CALL_EVT_HAS_APP) cJSON_AddItemToObject(j, "app", cJSON_CreateString(i->app));
    if (i->has & PN_P_CALL_EVT_HAS_BY) cJSON_AddItemToObject(j, "by", cJSON_CreateString(pn_enum_str(PN_EN_CALL_BY, i->by)));
    if (i->has & PN_P_CALL_EVT_HAS_REASON) cJSON_AddItemToObject(j, "reason", cJSON_CreateString(pn_enum_str(PN_EN_CALL_REASON, i->reason)));
    cJSON_AddItemToObject(j, "at", cJSON_CreateNumber((double)i->at));
    if (i->has & PN_P_CALL_EVT_HAS_DUR_MS) cJSON_AddItemToObject(j, "dur_ms", cJSON_CreateNumber((double)i->dur_ms));
    return j;
}

cJSON *pn_p_call_cmd_enc(const pn_p_call_cmd_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "call_cmd");
    cJSON_AddItemToObject(j, "call_id", cJSON_CreateString(i->call_id));
    cJSON_AddItemToObject(j, "cmd", cJSON_CreateString(pn_enum_str(PN_EN_CALL_CMD, i->cmd)));
    if (i->has & PN_P_CALL_CMD_HAS_ARG) cJSON_AddItemToObject(j, "arg", cJSON_CreateString(i->arg));
    if (i->has & PN_P_CALL_CMD_HAS_IDX) { cJSON *a = cJSON_AddArrayToObject(j, "idx"); for (int k = 0; k < i->n_idx && k < 3; k++) cJSON_AddItemToArray(a, cJSON_CreateNumber((double)i->idx[k])); }
    if (i->has & PN_P_CALL_CMD_HAS_DROP) cJSON_AddItemToObject(j, "drop", cJSON_CreateBool(i->drop));
    return j;
}

cJSON *pn_p_wifi_evt_enc(const pn_p_wifi_evt_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "wifi_evt");
    cJSON_AddItemToObject(j, "net", pn_m_net_enc(&i->net));
    if (i->has & PN_P_WIFI_EVT_HAS_SCAN) cJSON_AddItemToObject(j, "scan", i->scan ? (cJSON *)(uintptr_t)i->scan : cJSON_CreateArray());
    return j;
}

cJSON *pn_p_ota_evt_enc(const pn_p_ota_evt_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "ota_evt");
    cJSON_AddItemToObject(j, "target", cJSON_CreateString(pn_enum_str(PN_EN_OTA_TARGET, i->target)));
    cJSON_AddItemToObject(j, "st", cJSON_CreateString(pn_enum_str(PN_EN_OTA_ST, i->st)));
    cJSON_AddItemToObject(j, "pct", cJSON_CreateNumber((double)i->pct));
    if (i->has & PN_P_OTA_EVT_HAS_VER) cJSON_AddItemToObject(j, "ver", cJSON_CreateString(i->ver));
    if (i->has & PN_P_OTA_EVT_HAS_ERR) cJSON_AddItemToObject(j, "err", cJSON_CreateString(i->err));
    return j;
}

cJSON *pn_p_diag_item_enc(const pn_p_diag_item_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "diag_item");
    cJSON_AddItemToObject(j, "run", cJSON_CreateNumber((double)i->run));
    cJSON_AddItemToObject(j, "i", cJSON_CreateNumber((double)i->i));
    cJSON_AddItemToObject(j, "n", cJSON_CreateNumber((double)i->n));
    cJSON_AddItemToObject(j, "item", pn_m_diag_item_enc(&i->item));
    return j;
}

cJSON *pn_p_diag_done_enc(const pn_p_diag_done_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "diag_done");
    cJSON_AddItemToObject(j, "run", cJSON_CreateNumber((double)i->run));
    cJSON_AddItemToObject(j, "pass", cJSON_CreateNumber((double)i->pass));
    cJSON_AddItemToObject(j, "fail", cJSON_CreateNumber((double)i->fail));
    cJSON_AddItemToObject(j, "absent", cJSON_CreateNumber((double)i->absent));
    cJSON_AddItemToObject(j, "skip", cJSON_CreateNumber((double)i->skip));
    cJSON_AddItemToObject(j, "human", cJSON_CreateNumber((double)i->human));
    cJSON_AddItemToObject(j, "ms", cJSON_CreateNumber((double)i->ms));
    return j;
}

cJSON *pn_p_evt_batch_enc(const pn_p_evt_batch_t *i)
{
    cJSON *j = cJSON_CreateObject();
    if (!j) return NULL;
    cJSON_AddStringToObject(j, "type", "evt_batch");
    cJSON_AddItemToObject(j, "from", cJSON_CreateNumber((double)i->from));
    cJSON_AddItemToObject(j, "items", i->items ? (cJSON *)(uintptr_t)i->items : cJSON_CreateArray());
    return j;
}
