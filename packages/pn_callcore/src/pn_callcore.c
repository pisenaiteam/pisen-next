/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "pn_callcore.h"

#include <stdlib.h>

#include "cJSON.h"
#include "call_book.h"
#include "call_persona.h"
#include "call_session.h"

/* 宿主给的都是合法 UTF-8。混进坏字节的整条不收，省得它绕一圈又进了给模型的话 */
static cJSON *object(const char *t)
{
    cJSON *o = ca_u8_count(t) >= 0 ? cJSON_Parse(t) : NULL;
    if (!cJSON_IsObject(o)) {
        cJSON_Delete(o);
        return NULL;
    }
    return o;
}

static void tell(char *err, const ca_err_t *e)
{
    if (err) {
        ca_copy(err, PN_ERR_N, e->code);
    }
}

void *pn_book_new(const char *json, int64_t now_s, char *err)
{
    ca_err_t e = {""};
    call_book_t *b = call_book_new(json, now_s, &e);
    tell(err, &e);
    return b;
}

void pn_book_free(void *book) { call_book_free(book); }

char *pn_book_op(void *book, const char *op, int64_t now_s)
{
    cJSON *o = object(op), *r = call_book_op(book, o, now_s);
    char *t = cJSON_PrintUnformatted(r);
    cJSON_Delete(o);
    cJSON_Delete(r);
    return t;
}

char *pn_book_json(const void *book) { return call_book_json(book); }

int32_t pn_book_dropped(const void *book) { return ((const call_book_t *)book)->dropped; }

char *pn_personas(void)
{
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < call_persona_builtin_count(); i++) {
        cJSON_AddItemToArray(a, call_persona_json(call_persona_builtin(i)));
    }
    char *t = cJSON_PrintUnformatted(a);
    cJSON_Delete(a);
    return t;
}

void *pn_call_new(void *book, const char *start, int64_t now_ms, char *err)
{
    ca_err_t e = {""};
    cJSON *o = object(start);
    call_session_t *s = o ? call_session_new(book, o, now_ms, &e) : (ca_fail(&e, "bad_json", NULL), NULL);
    cJSON_Delete(o);
    tell(err, &e);
    return s;
}

void pn_call_free(void *call) { call_session_free(call); }

const char *pn_call_feed(void *call, const char *ev, int64_t now_ms)
{
    cJSON *o = object(ev);
    const char *e = o ? call_session_feed(call, o, now_ms) : "bad_json";
    cJSON_Delete(o);
    return e;
}

char *pn_call_next(void *call) { return call_session_next(call); }

int64_t pn_call_deadline(const void *call) { return call_session_deadline(call); }

void pn_free(void *p) { free(p); }
