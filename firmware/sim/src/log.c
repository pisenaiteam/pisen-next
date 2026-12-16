/* log.c —— 日志：留最近 4000 条给 /log。
 * 号码、密钥不许进日志（docs/01 §3.8）。真有人写了，这里遮掉再存，并计一次数，测试拿它查谁犯了规矩。 */
#include "sim.h"
#include "pn_internal.h"              /* 只用 pn_copy：截断时不切开半个汉字 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CAP 4000
typedef struct { uint32_t no; int64_t t; uint8_t lv; char tag[12], msg[240]; } line_t;

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static line_t s_l[CAP];
static uint32_t s_n, s_masked, s_bad;

/* 11 位以上的数字只留后 4 位；连着 32 个以上的十六进制字符当成密钥。返回改了没有 */
static bool mask(char *s)
{
    bool hit = false;
    for (char *p = s; *p; ) {
        size_t d = strspn(p, "0123456789"), h = strspn(p, "0123456789abcdefABCDEF");
        if (h >= 32) { memset(p, '*', h); p += h; hit = true; }
        else if (d >= 11 && d == h) { memset(p, '*', d - 4); p += d; hit = true; }
        else p += h ? h : 1;
    }
    return hit;
}

void sim_log_put(pn_log_lv_t lv, const char *tag, const char *msg)
{
    int64_t t = sim_now();
    pthread_mutex_lock(&s_mu);
    line_t *l = &s_l[s_n % CAP];
    l->no = s_n++; l->t = t; l->lv = (uint8_t)lv;
    snprintf(l->tag, sizeof l->tag, "%s", tag);
    pn_copy(l->msg, msg, sizeof l->msg);
    if (mask(l->msg)) s_masked++;
    if (g_opt.verbose) fprintf(stderr, "%9.3f %c %s: %s\n", (double)t / 1000, "EWID"[lv & 3], l->tag, l->msg);
    pthread_mutex_unlock(&s_mu);
}

void sim_log(pn_log_lv_t lv, const char *tag, const char *fmt, ...)
{
    char s[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    sim_log_put(lv, tag, s);
}

void sim_bad(const char *fmt, ...)
{
    char s[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    sim_log_put(PN_LOG_E, "违规", s);
    pthread_mutex_lock(&s_mu);
    s_bad++;
    pthread_mutex_unlock(&s_mu);
    sim_touch();
}

cJSON *sim_log_json(uint32_t since, int max)
{
    cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, "lines");
    pthread_mutex_lock(&s_mu);
    uint32_t from = s_n > CAP ? s_n - CAP : 0;
    if (since > from) from = since;
    if (s_n > from && s_n - from > (uint32_t)max) from = s_n - (uint32_t)max;
    for (uint32_t i = from; i < s_n; i++) {
        const line_t *l = &s_l[i % CAP];
        cJSON *e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "n", l->no);
        cJSON_AddNumberToObject(e, "t", (double)l->t);
        cJSON_AddStringToObject(e, "lv", (const char *[]){ "E", "W", "I", "D" }[l->lv & 3]);
        cJSON_AddStringToObject(e, "tag", l->tag);
        cJSON_AddStringToObject(e, "msg", l->msg);
        cJSON_AddItemToArray(a, e);
    }
    cJSON_AddNumberToObject(o, "next", s_n);
    pthread_mutex_unlock(&s_mu);
    return o;
}

void sim_log_state(cJSON *sim)
{
    pthread_mutex_lock(&s_mu);
    cJSON_AddNumberToObject(sim, "violations", s_bad);
    cJSON_AddNumberToObject(sim, "log_masked", s_masked);
    cJSON_AddNumberToObject(sim, "log_n", s_n);
    pthread_mutex_unlock(&s_mu);
}
