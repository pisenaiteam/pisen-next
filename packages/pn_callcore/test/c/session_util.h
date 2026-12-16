/* 会话测试共用：一台假宿主。喂事件、走时间、收输出；模型和合成由测试自己回 */
#pragma once
#include <stdarg.h>

#include "book_util.h"
#include "call_session.h"

static call_session_t *S;
static int64_t T;          /* 宿主的单调时钟 */
static cJSON *LOG;         /* 会话吐出来的全部 */
static int FROM;           /* mark() 之后才算新的 */

static const char *what_of(const cJSON *o) { return cJSON_GetStringValue(cJSON_GetObjectItem(o, "do")); }

static void drain(void)
{
    char *t;
    while ((t = call_session_next(S))) {
        cJSON_AddItemToArray(LOG, J(t));
        free(t);
    }
}

/* 喂一个事件：ev("\"ev\":\"said\",\"id\":%d", id)，不带花括号 */
static const char *ev(const char *fmt, ...)
{
    char body[8192], t[8300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    snprintf(t, sizeof(t), "{%s}", body);
    cJSON *o = J(t);
    const char *e = call_session_feed(S, o, T);
    cJSON_Delete(o);
    drain();
    return e;
}

static int size(void) { return cJSON_GetArraySize(LOG); }
static void mark(void) { FROM = size(); }

/* mark() 之后最后一条这种输出 */
static const cJSON *last(const char *what)
{
    const cJSON *it, *hit = NULL;
    int i = 0;
    cJSON_ArrayForEach(it, LOG) { hit = i++ >= FROM && !strcmp(what_of(it), what) ? it : hit; }
    return hit;
}

static int count(const char *what)
{
    const cJSON *it;
    int i = 0, n = 0;
    cJSON_ArrayForEach(it, LOG) { n += i++ >= FROM && !strcmp(what_of(it), what); }
    return n;
}

static const char *str(const cJSON *o, const char *k)
{
    const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(o, k));
    return v ? v : "";
}
static double num(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsNumber(v) ? v->valuedouble : -1;
}
static bool yes(const cJSON *o, const char *k) { return cJSON_IsTrue(cJSON_GetObjectItem(o, k)); }
#define IS(a, b) (!strcmp(a, b))
#define HAS(a, b) (strstr(a, b) != NULL)

/* 最后一条这种输出，不管 mark()：回模型、报念完都认它 */
static const cJSON *latest(const char *what, const char *kind)
{
    const cJSON *it, *hit = NULL;
    cJSON_ArrayForEach(it, LOG) { hit = !strcmp(what_of(it), what) && (!kind || !strcmp(str(it, "kind"), kind)) ? it : hit; }
    return hit;
}

static const cJSON *ask_of(const char *kind)
{
    const cJSON *it, *hit = NULL;
    int i = 0;
    cJSON_ArrayForEach(it, LOG) { hit = i++ >= FROM && !strcmp(what_of(it), "ask") && !strcmp(str(it, "kind"), kind) ? it : hit; }
    return hit;
}
static inline const char *msg(const cJSON *ask, int i)   /* i < 0 从后数 */
{
    const cJSON *m = cJSON_GetObjectItem(ask, "messages");
    return str(cJSON_GetArrayItem(m, i < 0 ? cJSON_GetArraySize(m) + i : i), "text");
}

/* 时间往前走：到点就喂 tick，和真宿主一样 */
static void after(int64_t ms)
{
    int64_t end = T + ms;
    for (int n = 0;; n++) {
        int64_t d = call_session_deadline(S);
        if (d < 0 || d > end) {
            break;
        }
        CHECK(n < 500, "到点的时刻一直不往前走");
        if (n >= 500) {
            break;
        }
        T = d > T ? d : T;
        ev("\"ev\":\"tick\"");
    }
    T = end;
    ev("\"ev\":\"tick\"");
}

static void stop(void)
{
    call_session_free(S);
    S = NULL;
    cJSON_Delete(LOG);
    LOG = NULL;
}

/* 改配置簿：先把上一通放掉，不然回 busy */
static void book(const char *name, const char *body)
{
    stop();
    CHECK(op(name, body), "%s：%s", name, ERR);
}

/* 开一通。cfg 固定成「随时可以交给 AI、先响 6 秒、不告知」，要别的在 more 里盖掉（后写的键在前，先取到） */
static inline bool start(const char *more)
{
    char t[4096];
    stop();
    LOG = cJSON_CreateArray();
    FROM = 0;
    T = 1000;
    snprintf(t, sizeof(t),
             "{%s%s\"call_id\":\"c1\",\"backend\":\"phone\",\"can\":1023,\"epoch\":1793000000,\"tz_min\":480,"
             "\"cfg\":{\"answer_when\":\"always\",\"answer_sec\":6,\"vip_sec\":25,\"disclose\":false}}",
             more, more[0] ? "," : "");
    cJSON *o = J(t);
    ca_err_t e;
    S = call_session_new(B, o, T, &e);
    ca_copy(ERR, sizeof(ERR), S ? "" : e.code);
    cJSON_Delete(o);
    if (S) {
        drain();
    }
    return S != NULL;
}

/* 正在念的那句念完了 */
static void said(void)
{
    const cJSON *s = latest("say", NULL);
    T += 1500;
    ev("\"ev\":\"said\",\"id\":%d", (int)num(s, "id"));
}

static inline void hear(const char *text) { ev("\"ev\":\"hear\",\"text\":\"%s\"", text); }

static void answer_ask(const char *kind, const char *json)
{
    const cJSON *a = latest("ask", kind);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "ev", "model");
    cJSON_AddNumberToObject(o, "id", num(a, "id"));
    cJSON_AddStringToObject(o, "text", json);
    T += 800;
    call_session_feed(S, o, T);
    cJSON_Delete(o);
    drain();
}

/* 模型回一轮 */
static inline void model(const char *say, const char *act, const char *intent, double conf, const char *notes)
{
    char t[2048];
    snprintf(t, sizeof(t),
             "{\"say\":\"%s\",\"action\":\"%s\",\"intent\":\"%s\",\"confidence\":%.2f,\"caller_mood\":\"平静\",\"next\":\"none\","
             "\"notes\":{%s},\"risk\":false}",
             say, act, intent, conf, notes);
    answer_ask("reply", t);
}

/* 已经接起来、开场白念完，正在听 */
static inline void talk(const char *more)
{
    char t[2048];
    snprintf(t, sizeof(t), "%s%s\"stage\":\"ai\"", more, more[0] ? "," : "");
    start(t);
    said();
    mark();
}
