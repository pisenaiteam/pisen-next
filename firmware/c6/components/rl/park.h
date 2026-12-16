/* park.h —— 发往 P4 的队列（纯 C，宿主可测）。
 *
 * 平时是普通的发送队列；P4 睡着时消息就停在这里，醒来后按原来的顺序补发。
 * 放不下时先丢最旧的非来电通知。 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PARK_NOTIF,     /* 非来电通知、统计、日志：放不下就先丢最旧的 */
    PARK_DATA,      /* App 写进来的数据：放不下就不收，由调用方告诉 App */
    PARK_KEEP,      /* 来电、闹钟、NFC：一定收 */
    PARK_STATE,     /* 连接、加密、订阅这类现状：一定收；重报时整批作废 */
} park_class_t;

typedef struct park_node {
    struct park_node *next;
    uint16_t bytes;
    uint8_t  cls;           /* park_class_t */
    bool     wake;          /* P4 睡着时要为它叫醒 P4 */
} park_node_t;

typedef struct {
    park_node_t *head, *tail;
    uint32_t bytes, max_bytes;
    uint16_t n, max_n, wakes;
    uint32_t dropped;
    bool     lost_state;                /* 丢过现状类的消息，要整个重报一遍才对得上 */
    void   (*drop)(park_node_t *);      /* 丢弃时释放 */
} park_t;

void park_init(park_t *q, uint16_t max_n, uint32_t max_bytes, void (*drop)(park_node_t *));
bool park_put(park_t *q, park_node_t *n);   /* false = 没收，n 仍归调用方 */
park_node_t *park_pop(park_t *q);
void park_unpop(park_t *q, park_node_t *n); /* 没发成，放回队头 */
/* 丢掉所有 stale() 说过期的 */
void park_purge(park_t *q, bool (*stale)(const park_node_t *n, void *ctx), void *ctx);
