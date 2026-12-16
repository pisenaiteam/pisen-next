/* 由 firmware/tools/gen_dump.py 从 pn_model.h 生成，不要手改。 */
#include "../pn_internal.h"
#include <string.h>

static int min_i(int a, int b) { return a < b ? a : b; }
static void put_s(cJSON *o, const char *k, const char *s) { if (s && *s) cJSON_AddStringToObject(o, k, s); }
static void put_n(cJSON *o, const char *k, double v) { if (v != 0) cJSON_AddNumberToObject(o, k, v); }
static void put_b(cJSON *o, const char *k, bool v) { if (v) cJSON_AddTrueToObject(o, k); }
static void put_a(cJSON *o, const char *k, cJSON *a) { if (a && a->child) cJSON_AddItemToObject(o, k, a); else cJSON_Delete(a); }
static const char *name_of(int v, const char *const *t, int n) { return v > 0 && v < n ? t[v] : ""; }

static const char *const pn_overlay_t_names[] = { "NONE", "CARD", "JOIN", "RIDE", "PRICE", "AI", "CC", "ACT", "CONFIRM", "REJECT" };
static const char *const pn_page_t_names[] = { "NONE", "BOOT", "DOWN", "ONBOARD", "PAIR", "HOME", "INBOX", "INBOX_DONE", "AGENDA", "RECORDS", "RECORD", "MEET", "REC", "MINUTES", "TEXT", "APPS", "SETTINGS", "ACCOUNT", "WIFI", "CALL_SET", "STORAGE", "FILES", "ABOUT", "DIAG", "OTA", "BADGE", "SHOWCARD", "CALL", "AOD", "NOTICE" };
static const char *const pn_trans_t_names[] = { "NONE", "PUSH", "POP", "UP", "FADE", "ZOOM", "WAKE" };

static void d_pn_btn_vm_t(cJSON *o, const pn_btn_vm_t *v)
{
    put_s(o, "label", v->label);
    put_b(o, "on", v->on);
    put_b(o, "danger", v->danger);
}

static void d_pn_chip_vm_t(cJSON *o, const pn_chip_vm_t *v)
{
    put_s(o, "label", v->label);
    put_b(o, "sel", v->sel);
}

static void d_pn_steps_vm_t(cJSON *o, const pn_steps_vm_t *v)
{
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 5); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_s(o1, "label", v->s[i1].label);
        put_n(o1, "st", v->s[i1].st);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "s", a1); }
}

static void d_pn_row_vm_t(cJSON *o, const pn_row_vm_t *v)
{
    put_s(o, "id", v->id);
    put_n(o, "kind", v->kind);
    put_n(o, "icon", v->icon);
    put_n(o, "tone", v->tone);
    put_b(o, "on", v->on);
    put_n(o, "pct", v->pct);
    put_n(o, "arg", v->arg);
    put_s(o, "badge", v->badge);
    put_s(o, "title", v->title);
    put_s(o, "sub", v->sub);
    put_s(o, "value", v->value);
}

static void d_pn_sys_vm_t(cJSON *o, const pn_sys_vm_t *v)
{
    put_s(o, "clock", v->clock);
    put_s(o, "date", v->date);
    put_n(o, "batt", v->batt);
    put_b(o, "ext_power", v->ext_power);
    put_b(o, "low_batt", v->low_batt);
    put_b(o, "linked", v->linked);
    put_b(o, "bound", v->bound);
    put_b(o, "wifi_up", v->wifi_up);
    put_b(o, "dnd", v->dnd);
    put_b(o, "night", v->night);
    put_b(o, "reduce_motion", v->reduce_motion);
    put_b(o, "recording", v->recording);
    put_s(o, "rec_clock", v->rec_clock);
    put_b(o, "in_call", v->in_call);
    put_s(o, "call_clock", v->call_clock);
    put_n(o, "screen", v->screen);
    put_n(o, "bri", v->bri);
    put_n(o, "vol", v->vol);
    put_s(o, "chip", v->chip);
    put_n(o, "inbox_n", v->inbox_n);
    put_n(o, "caps", v->caps);
}

static void d_pn_nav_vm_t(cJSON *o, const pn_nav_vm_t *v)
{
    put_s(o, "page", name_of(v->page, pn_page_t_names, (int)PN_ARRAY_LEN(pn_page_t_names)));
    put_s(o, "ov", name_of(v->ov, pn_overlay_t_names, (int)PN_ARRAY_LEN(pn_overlay_t_names)));
    put_s(o, "trans", name_of(v->trans, pn_trans_t_names, (int)PN_ARRAY_LEN(pn_trans_t_names)));
    put_n(o, "page_seq", v->page_seq);
    put_n(o, "ov_seq", v->ov_seq);
    put_b(o, "dark_under", v->dark_under);
    put_b(o, "touch_lock", v->touch_lock);
}

static void d_pn_hold_vm_t(cJSON *o, const pn_hold_vm_t *v)
{
    put_n(o, "kind", v->kind);
    put_n(o, "key", v->key);
    put_n(o, "permille", v->permille);
    put_s(o, "text", v->text);
    put_s(o, "sub", v->sub);
}

static void d_pn_onboard_vm_t(cJSON *o, const pn_onboard_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "step", v->step);
    put_b(o, "learned", v->learned);
    put_b(o, "can_skip", v->can_skip);
    put_s(o, "title", v->title);
    put_s(o, "body", v->body);
    put_s(o, "tip", v->tip);
    put_s(o, "btn", v->btn);
}

static void d_pn_pair_vm_t(cJSON *o, const pn_pair_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "st", v->st);
    put_n(o, "icon", v->icon);
    put_s(o, "kicker", v->kicker);
    put_s(o, "title", v->title);
    put_s(o, "body", v->body);
    put_s(o, "foot", v->foot);
    put_s(o, "device_id", v->device_id);
    put_s(o, "qr", v->qr);
    put_s(o, "code", v->code);
    put_b(o, "code_ok_here", v->code_ok_here);
    put_b(o, "busy", v->busy);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_steps_vm_t(o1, &v->steps);
      put_a(o, "steps", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->yes);
      put_a(o, "yes", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->no);
      put_a(o, "no", o1); }
}

static void d_pn_talk_vm_t(cJSON *o, const pn_talk_vm_t *v)
{
    put_s(o, "id", v->id);
    put_n(o, "who", v->who);
    put_b(o, "undone", v->undone);
    put_s(o, "at", v->at);
    put_s(o, "head", v->head);
    put_s(o, "text", v->text);
    put_s(o, "link", v->link);
}

static void d_pn_home_vm_t(cJSON *o, const pn_home_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "sheet", v->sheet);
    put_b(o, "has_status", v->has_status);
    put_n(o, "status_tone", v->status_tone);
    put_s(o, "status_head", v->status_head);
    put_s(o, "status_text", v->status_text);
    put_s(o, "pill", v->pill);
    put_s(o, "info", v->info);
    put_b(o, "has_card", v->has_card);
    put_s(o, "card_id", v->card_id);
    put_s(o, "say", v->say);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->yes);
      put_a(o, "yes", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->no);
      put_a(o, "no", o1); }
    put_n(o, "n_chips", v->n_chips);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_chips, 4); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_chip_vm_t(o1, &v->chips[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "chips", a1); }
    put_s(o, "meta", v->meta);
    put_s(o, "chat_head", v->chat_head);
    put_n(o, "chat_tone", v->chat_tone);
    put_n(o, "n_talk", v->n_talk);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_talk, 30); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_talk_vm_t(o1, &v->talk[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "talk", a1); }
    put_n(o, "voice", v->voice);
    put_s(o, "heard", v->heard);
    put_s(o, "chat_note", v->chat_note);
}

static void d_pn_inbox_row_t(cJSON *o, const pn_inbox_row_t *v)
{
    put_s(o, "id", v->id);
    put_n(o, "sect", v->sect);
    put_n(o, "icon", v->icon);
    put_n(o, "tone", v->tone);
    put_s(o, "tag", v->tag);
    put_s(o, "title", v->title);
    put_s(o, "sub", v->sub);
    put_s(o, "btn", v->btn);
}

static void d_pn_inbox_vm_t(cJSON *o, const pn_inbox_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "empty", v->empty);
    put_s(o, "done_line", v->done_line);
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 48); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_inbox_row_t(o1, &v->rows[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "rows", a1); }
}

static void d_pn_agenda_row_t(cJSON *o, const pn_agenda_row_t *v)
{
    put_s(o, "id", v->id);
    put_b(o, "is_todo", v->is_todo);
    put_b(o, "done", v->done);
    put_b(o, "past", v->past);
    put_b(o, "now_line_before", v->now_line_before);
    put_b(o, "important", v->important);
    put_n(o, "icon", v->icon);
    put_n(o, "tone", v->tone);
    put_s(o, "time", v->time);
    put_s(o, "title", v->title);
    put_s(o, "sub", v->sub);
    put_s(o, "late", v->late);
    put_s(o, "act", v->act);
    put_s(o, "src", v->src);
}

static void d_pn_agenda_vm_t(cJSON *o, const pn_agenda_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "day", v->day);
    put_s(o, "count", v->count);
    put_s(o, "synced", v->synced);
    put_s(o, "now_text", v->now_text);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < 7; i1++) { cJSON *o1 = cJSON_CreateObject();
        put_s(o1, "wd", v->week[i1].wd);
        put_s(o1, "dd", v->week[i1].dd);
        put_b(o1, "dot", v->week[i1].dot);
        put_n(o1, "off", v->week[i1].off);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "week", a1); }
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 48); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_agenda_row_t(o1, &v->rows[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "rows", a1); }
    put_n(o, "n_total", v->n_total);
    put_b(o, "track_open", v->track_open);
    put_b(o, "done_open", v->done_open);
    put_n(o, "n_track", v->n_track);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_track, 6); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_s(o1, "id", v->track[i1].id);
        put_s(o1, "title", v->track[i1].title);
        put_s(o1, "hint", v->track[i1].hint);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "track", a1); }
    put_n(o, "n_done", v->n_done);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_done, 24); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_s(o1, "id", v->done[i1].id);
        put_s(o1, "title", v->done[i1].title);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "done", a1); }
    put_s(o, "empty", v->empty);
    put_s(o, "empty2", v->empty2);
    put_s(o, "undo", v->undo);
    put_n(o, "undo_permille", v->undo_permille);
}

static void d_pn_records_vm_t(cJSON *o, const pn_records_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "filter", v->filter);
    put_n(o, "total", v->total);
    put_b(o, "more", v->more);
    put_s(o, "empty", v->empty);
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 40); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_row_vm_t(o1, &v->rows[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "rows", a1); }
}

static void d_pn_record_vm_t(cJSON *o, const pn_record_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "id", v->id);
    put_n(o, "kind", v->kind);
    put_s(o, "kicker", v->kicker);
    put_s(o, "title", v->title);
    put_n(o, "n_lines", v->n_lines);
    { cJSON *a = cJSON_CreateArray(); for (int i = 0; i < min_i(v->n_lines, 3); i++) cJSON_AddItemToArray(a, cJSON_CreateString(v->lines[i])); put_a(o, "lines", a); }
    put_s(o, "body", v->body);
    put_s(o, "state", v->state);
    put_n(o, "state_tone", v->state_tone);
    put_b(o, "busy", v->busy);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->main);
      put_a(o, "main", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->alt);
      put_a(o, "alt", o1); }
    put_b(o, "can_play", v->can_play);
    put_b(o, "playing", v->playing);
    put_n(o, "pos_ms", v->pos_ms);
    put_n(o, "dur_ms", v->dur_ms);
    put_s(o, "pos_text", v->pos_text);
    put_s(o, "dur_text", v->dur_text);
    put_s(o, "foot", v->foot);
}

static void d_pn_meet_vm_t(cJSON *o, const pn_meet_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "left", v->left);
    put_b(o, "blocked", v->blocked);
    put_s(o, "why", v->why);
    put_b(o, "has_last", v->has_last);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_row_vm_t(o1, &v->last);
      put_a(o, "last", o1); }
    put_s(o, "btn", v->btn);
    put_b(o, "low", v->low);
}

static void d_pn_rec_vm_t(cJSON *o, const pn_rec_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "title", v->title);
    put_s(o, "clock", v->clock);
    { cJSON *a = cJSON_CreateArray(); for (int i = 0; i < 36; i++) cJSON_AddItemToArray(a, cJSON_CreateNumber(v->wave[i])); put_a(o, "wave", a); }
    put_n(o, "n_marks", v->n_marks);
    put_n(o, "n_notes", v->n_notes);
    put_n(o, "n_dots", v->n_dots);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_dots, 40); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_n(o1, "permille", v->dots[i1].permille);
        put_n(o1, "note", v->dots[i1].note);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "dots", a1); }
    put_n(o, "now_permille", v->now_permille);
    put_s(o, "count", v->count);
    put_s(o, "caption", v->caption);
    put_s(o, "warn", v->warn);
}

static void d_pn_minutes_vm_t(cJSON *o, const pn_minutes_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "id", v->id);
    put_s(o, "kicker", v->kicker);
    put_s(o, "title", v->title);
    put_b(o, "busy", v->busy);
    put_s(o, "busy_text", v->busy_text);
    put_n(o, "n_lines", v->n_lines);
    { cJSON *a = cJSON_CreateArray(); for (int i = 0; i < min_i(v->n_lines, 3); i++) cJSON_AddItemToArray(a, cJSON_CreateString(v->lines[i])); put_a(o, "lines", a); }
    put_s(o, "full", v->full);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->todos);
      put_a(o, "todos", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->done);
      put_a(o, "done", o1); }
    put_n(o, "undo_permille", v->undo_permille);
}

static void d_pn_text_vm_t(cJSON *o, const pn_text_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "id", v->id);
    put_s(o, "kicker", v->kicker);
    put_s(o, "title", v->title);
    put_n(o, "page", v->page);
    put_n(o, "pages", v->pages);
    put_b(o, "loading", v->loading);
    put_s(o, "note", v->note);
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 12); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_s(o1, "at", v->rows[i1].at);
        put_s(o1, "who", v->rows[i1].who);
        put_s(o1, "text", v->rows[i1].text);
        put_b(o1, "mark", v->rows[i1].mark);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "rows", a1); }
}

static void d_pn_list_vm_t(cJSON *o, const pn_list_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "title", v->title);
    put_s(o, "sub", v->sub);
    put_s(o, "foot", v->foot);
    put_b(o, "busy", v->busy);
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 32); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_row_vm_t(o1, &v->rows[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "rows", a1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->main);
      put_a(o, "main", o1); }
}

static void d_pn_storage_vm_t(cJSON *o, const pn_storage_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "left", v->left);
    { cJSON *a = cJSON_CreateArray(); for (int i = 0; i < 4; i++) cJSON_AddItemToArray(a, cJSON_CreateNumber(v->seg[i])); put_a(o, "seg", a); }
    { cJSON *a = cJSON_CreateArray(); for (int i = 0; i < 4; i++) cJSON_AddItemToArray(a, cJSON_CreateString(v->seg_text[i])); put_a(o, "seg_text", a); }
    put_s(o, "unsynced", v->unsynced);
    put_s(o, "err", v->err);
    put_b(o, "busy", v->busy);
    put_s(o, "busy_text", v->busy_text);
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 8); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_row_vm_t(o1, &v->rows[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "rows", a1); }
}

static void d_pn_diag_vm_t(cJSON *o, const pn_diag_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_b(o, "running", v->running);
    put_n(o, "done", v->done);
    put_n(o, "total", v->total);
    put_n(o, "pass", v->pass);
    put_n(o, "fail", v->fail);
    put_n(o, "absent", v->absent);
    put_n(o, "skip", v->skip);
    put_n(o, "human", v->human);
    put_s(o, "title", v->title);
    put_s(o, "now", v->now);
    put_b(o, "ask", v->ask);
    put_s(o, "ask_text", v->ask_text);
    put_n(o, "ask_kind", v->ask_kind);
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 96); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_row_vm_t(o1, &v->rows[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "rows", a1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->main);
      put_a(o, "main", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->alt);
      put_a(o, "alt", o1); }
}

static void d_pn_ota_vm_t(cJSON *o, const pn_ota_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "pct", v->pct);
    put_s(o, "title", v->title);
    put_s(o, "sub", v->sub);
    put_b(o, "failed", v->failed);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->main);
      put_a(o, "main", o1); }
}

static void d_pn_badge_vm_t(cJSON *o, const pn_badge_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_b(o, "ready", v->ready);
    put_s(o, "hint", v->hint);
    put_s(o, "name", v->name);
    put_s(o, "org", v->org);
    put_s(o, "title", v->title);
    put_s(o, "url", v->url);
    put_s(o, "strip_head", v->strip_head);
    put_s(o, "strip_sub", v->strip_sub);
    put_n(o, "strip_tone", v->strip_tone);
    put_s(o, "foot", v->foot);
}

static void d_pn_showcard_vm_t(cJSON *o, const pn_showcard_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "kind", v->kind);
    put_s(o, "big", v->big);
    put_s(o, "clock", v->clock);
    put_s(o, "sub", v->sub);
}

static void d_pn_aod_vm_t(cJSON *o, const pn_aod_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "style", v->style);
    put_s(o, "big", v->big);
    put_s(o, "sub", v->sub);
    put_n(o, "dx", v->dx);
    put_n(o, "dy", v->dy);
}

static void d_pn_notice_vm_t(cJSON *o, const pn_notice_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "icon", v->icon);
    put_n(o, "tone", v->tone);
    put_s(o, "title", v->title);
    put_s(o, "body", v->body);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->main);
      put_a(o, "main", o1); }
}

static void d_pn_call_vm_t(cJSON *o, const pn_call_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "scr", v->scr);
    put_b(o, "demo", v->demo);
    put_s(o, "name", v->name);
    put_s(o, "label", v->label);
    put_s(o, "state", v->state);
    put_n(o, "state_tone", v->state_tone);
    put_n(o, "ring_permille", v->ring_permille);
    put_s(o, "clock", v->clock);
    put_n(o, "can", v->can);
    put_n(o, "n_lines", v->n_lines);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_lines, 4); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_n(o1, "who", v->lines[i1].who);
        put_b(o1, "partial", v->lines[i1].partial);
        put_s(o1, "text", v->lines[i1].text);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "lines", a1); }
    put_n(o, "n_opts", v->n_opts);
    { cJSON *a = cJSON_CreateArray(); for (int i = 0; i < min_i(v->n_opts, 3); i++) cJSON_AddItemToArray(a, cJSON_CreateString(v->opts[i])); put_a(o, "opts", a); }
    put_n(o, "opts_permille", v->opts_permille);
    put_n(o, "n_sum", v->n_sum);
    { cJSON *a = cJSON_CreateArray(); for (int i = 0; i < min_i(v->n_sum, 3); i++) cJSON_AddItemToArray(a, cJSON_CreateString(v->sum[i])); put_a(o, "sum", a); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->b1);
      put_a(o, "b1", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->b2);
      put_a(o, "b2", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->b3);
      put_a(o, "b3", o1); }
    put_n(o, "i1", v->i1);
    put_n(o, "i2", v->i2);
    put_n(o, "i3", v->i3);
    put_s(o, "tip", v->tip);
}

static void d_pn_card_vm_t(cJSON *o, const pn_card_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "id", v->id);
    put_n(o, "icon", v->icon);
    put_n(o, "tone", v->tone);
    put_s(o, "kicker", v->kicker);
    put_s(o, "more", v->more);
    put_s(o, "title", v->title);
    put_s(o, "body", v->body);
    put_n(o, "n_tl", v->n_tl);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_tl, 3); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_s(o1, "t", v->tl[i1].t);
        put_s(o1, "label", v->tl[i1].label);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "tl", a1); }
    put_n(o, "n_chips", v->n_chips);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_chips, 4); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_chip_vm_t(o1, &v->chips[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "chips", a1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->yes);
      put_a(o, "yes", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->no);
      put_a(o, "no", o1); }
    put_s(o, "hint", v->hint);
}

static void d_pn_join_vm_t(cJSON *o, const pn_join_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "kicker", v->kicker);
    put_s(o, "title", v->title);
    put_s(o, "body", v->body);
    put_s(o, "hint", v->hint);
    put_n(o, "tone", v->tone);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_steps_vm_t(o1, &v->steps);
      put_a(o, "steps", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->yes);
      put_a(o, "yes", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->no);
      put_a(o, "no", o1); }
}

static void d_pn_ride_vm_t(cJSON *o, const pn_ride_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "st", v->st);
    put_n(o, "tone", v->tone);
    put_b(o, "ask_cancel", v->ask_cancel);
    put_s(o, "kicker", v->kicker);
    put_s(o, "title", v->title);
    put_s(o, "big", v->big);
    put_s(o, "big_unit", v->big_unit);
    put_s(o, "body", v->body);
    put_s(o, "car", v->car);
    put_s(o, "hint", v->hint);
    put_n(o, "n_cells", v->n_cells);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_cells, 3); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_s(o1, "k", v->cells[i1].k);
        put_s(o1, "v", v->cells[i1].v);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "cells", a1); }
    put_n(o, "n_chips", v->n_chips);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n_chips, 4); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_chip_vm_t(o1, &v->chips[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "chips", a1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_steps_vm_t(o1, &v->steps);
      put_a(o, "steps", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->yes);
      put_a(o, "yes", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->no);
      put_a(o, "no", o1); }
}

static void d_pn_price_vm_t(cJSON *o, const pn_price_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_b(o, "handed", v->handed);
    put_b(o, "busy", v->busy);
    put_s(o, "kicker", v->kicker);
    put_s(o, "title", v->title);
    put_s(o, "body", v->body);
    put_s(o, "hint", v->hint);
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 3); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_s(o1, "head", v->rows[i1].head);
        put_s(o1, "sub", v->rows[i1].sub);
        put_s(o1, "price", v->rows[i1].price);
        put_b(o1, "rec", v->rows[i1].rec);
        put_b(o1, "late", v->rows[i1].late);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "rows", a1); }
    put_b(o, "direct_only", v->direct_only);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_steps_vm_t(o1, &v->steps);
      put_a(o, "steps", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->yes);
      put_a(o, "yes", o1); }
}

static void d_pn_ai_vm_t(cJSON *o, const pn_ai_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "phase", v->phase);
    put_b(o, "note", v->note);
    put_n(o, "level", v->level);
    put_s(o, "title", v->title);
    put_s(o, "say", v->say);
    put_s(o, "kicker", v->kicker);
    put_s(o, "head", v->head);
    put_s(o, "body", v->body);
    put_s(o, "link", v->link);
    put_n(o, "tone", v->tone);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < 3; i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_btn_vm_t(o1, &v->btns[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "btns", a1); }
    put_n(o, "left_permille", v->left_permille);
    put_b(o, "can_undo", v->can_undo);
}

static void d_pn_cc_vm_t(cJSON *o, const pn_cc_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "sub", v->sub);
    put_s(o, "wifi", v->wifi);
    put_s(o, "phone", v->phone);
    put_s(o, "phone_sub", v->phone_sub);
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 8); i1++) { cJSON *o1 = cJSON_CreateObject();
        d_pn_row_vm_t(o1, &v->rows[i1]);
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "rows", a1); }
    put_b(o, "badge_ready", v->badge_ready);
}

static void d_pn_act_vm_t(cJSON *o, const pn_act_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_s(o, "id", v->id);
    put_s(o, "kicker", v->kicker);
    put_s(o, "title", v->title);
    put_s(o, "state", v->state);
    put_s(o, "hint", v->hint);
    put_n(o, "n", v->n);
    { cJSON *a1 = cJSON_CreateArray();
      for (int i1 = 0; i1 < min_i(v->n, 6); i1++) { cJSON *o1 = cJSON_CreateObject();
        put_n(o1, "icon", v->btns[i1].icon);
        { cJSON *o2 = cJSON_CreateObject();
          d_pn_btn_vm_t(o2, &v->btns[i1].b);
          put_a(o1, "b", o2); }
        cJSON_AddItemToArray(a1, o1); }
      put_a(o, "btns", a1); }
}

static void d_pn_confirm_vm_t(cJSON *o, const pn_confirm_vm_t *v)
{
    put_n(o, "rev", v->rev);
    put_n(o, "tone", v->tone);
    put_n(o, "icon", v->icon);
    put_s(o, "kicker", v->kicker);
    put_s(o, "title", v->title);
    put_s(o, "body", v->body);
    put_s(o, "hint", v->hint);
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->yes);
      put_a(o, "yes", o1); }
    { cJSON *o1 = cJSON_CreateObject();
      d_pn_btn_vm_t(o1, &v->no);
      put_a(o, "no", o1); }
    put_b(o, "hold", v->hold);
    put_n(o, "hold_permille", v->hold_permille);
    put_s(o, "hold_text", v->hold_text);
}

cJSON *pn_vm_dump(const pn_model_t *m, const char *name)
{
    cJSON *o = cJSON_CreateObject();
    if (!strcmp(name, "sys")) d_pn_sys_vm_t(o, &m->sys);
    if (!strcmp(name, "nav")) d_pn_nav_vm_t(o, &m->nav);
    if (!strcmp(name, "hold")) d_pn_hold_vm_t(o, &m->hold);
    if (!strcmp(name, "onboard")) d_pn_onboard_vm_t(o, &m->onboard);
    if (!strcmp(name, "pair")) d_pn_pair_vm_t(o, &m->pair);
    if (!strcmp(name, "home")) d_pn_home_vm_t(o, &m->home);
    if (!strcmp(name, "inbox")) d_pn_inbox_vm_t(o, &m->inbox);
    if (!strcmp(name, "agenda")) d_pn_agenda_vm_t(o, &m->agenda);
    if (!strcmp(name, "records")) d_pn_records_vm_t(o, &m->records);
    if (!strcmp(name, "record")) d_pn_record_vm_t(o, &m->record);
    if (!strcmp(name, "meet")) d_pn_meet_vm_t(o, &m->meet);
    if (!strcmp(name, "rec")) d_pn_rec_vm_t(o, &m->rec);
    if (!strcmp(name, "minutes")) d_pn_minutes_vm_t(o, &m->minutes);
    if (!strcmp(name, "text")) d_pn_text_vm_t(o, &m->text);
    if (!strcmp(name, "list")) d_pn_list_vm_t(o, &m->list);
    if (!strcmp(name, "storage")) d_pn_storage_vm_t(o, &m->storage);
    if (!strcmp(name, "diag")) d_pn_diag_vm_t(o, &m->diag);
    if (!strcmp(name, "ota")) d_pn_ota_vm_t(o, &m->ota);
    if (!strcmp(name, "badge")) d_pn_badge_vm_t(o, &m->badge);
    if (!strcmp(name, "showcard")) d_pn_showcard_vm_t(o, &m->showcard);
    if (!strcmp(name, "aod")) d_pn_aod_vm_t(o, &m->aod);
    if (!strcmp(name, "notice")) d_pn_notice_vm_t(o, &m->notice);
    if (!strcmp(name, "call")) d_pn_call_vm_t(o, &m->call);
    if (!strcmp(name, "card")) d_pn_card_vm_t(o, &m->card);
    if (!strcmp(name, "join")) d_pn_join_vm_t(o, &m->join);
    if (!strcmp(name, "ride")) d_pn_ride_vm_t(o, &m->ride);
    if (!strcmp(name, "price")) d_pn_price_vm_t(o, &m->price);
    if (!strcmp(name, "ai")) d_pn_ai_vm_t(o, &m->ai);
    if (!strcmp(name, "cc")) d_pn_cc_vm_t(o, &m->cc);
    if (!strcmp(name, "act")) d_pn_act_vm_t(o, &m->act);
    if (!strcmp(name, "confirm")) d_pn_confirm_vm_t(o, &m->confirm);
    return o;
}
