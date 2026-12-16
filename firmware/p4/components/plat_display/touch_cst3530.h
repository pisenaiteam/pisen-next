/*
 * touch_cst3530.h —— CST3530 的协议和触点状态机。纯 C，I2C 由外面注入，宿主测试也编。
 *
 * 没有正式规格书。协议取自两份公开驱动（viewesmart 1.0.2、waveshare 1.0.0，Apache-2.0），
 * 汇总在调研 08 §3.6；这里是自己写的，因为公开驱动每次 I2C 等 1000 ms、会对复位脚调 gpio_reset_pin、
 * 也没有重新初始化。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CST_ADDR        0x58
#define CST_CHIP_ID     0xCACA220Eu
#define CST_MAX_POINTS  5
#define CST_HEAD_LEN    9               /* 头 4 字节 + 第一个点 5 字节 */
#define CST_FRAME_MAX   (4 + 5 * CST_MAX_POINTS)

#define CST_LOST_MS     80              /* 按着却这么久没有新坐标 = 抬起那一帧丢了（调研 08 §3.6） */
#define CST_FAILS_MAX   5               /* 连续读失败几次就重新初始化 */
#define CST_RETRY_MS    5000            /* 重新初始化也没成，隔多久再试 */
#define CST_HEALTH_MS   2000            /* 没人碰的时候隔多久问一次还在不在 */

typedef struct {
    bool (*tx)(void *u, const uint8_t *d, size_t n);
    bool (*rx)(void *u, uint8_t *d, size_t n);
    void (*rst)(void *u, bool high);
    void (*delay_ms)(void *u, uint32_t ms);
    void *u;
} cst_io_t;

typedef struct {
    uint32_t chip, fw, project;
    uint16_t res_x, res_y;
    uint8_t keys, tx, rx;
} cst_info_t;

typedef struct { uint8_t id; bool down; uint16_t x, y; uint8_t pressure; } cst_pt_t;
typedef struct { uint8_t n; cst_pt_t pt[CST_MAX_POINTS]; } cst_frame_t;

typedef enum {
    CST_RD_OK = 0,
    CST_RD_IDLE,        /* 读到了，但不是坐标（手势、空帧） */
    CST_RD_SUM,         /* 校验不对，或者点数不像话 */
    CST_RD_IO,          /* I2C 没成 */
} cst_rd_t;

typedef struct {
    uint16_t out_w, out_h;
    bool swap_xy, mirror_x, mirror_y, res_crossed;
} cst_map_t;

typedef enum { CST_ST_RUN = 0, CST_ST_RST_LO, CST_ST_RST_HI, CST_ST_WAIT } cst_st_t;

typedef struct {
    cst_io_t io;
    cst_map_t map;
    cst_info_t info;
    cst_st_t st;
    int64_t until;
    int64_t last_io_ms, last_pt_ms;
    uint8_t fails;
    bool ok;                            /* 假 = 重新初始化也没救回来，当作没有触摸 */
    bool down; uint8_t id; uint16_t x, y;
    struct { uint32_t frames, bad_sum, io_err, reinit, lost; } n;
} cst_t;

/* 一帧要读多少字节，由前 9 字节算；0 = 头不像话 */
size_t cst_frame_len(const uint8_t head[CST_HEAD_LEN]);
cst_rd_t cst_parse(const uint8_t *buf, size_t n, cst_frame_t *out);
bool cst_parse_info(const uint8_t b[50], cst_info_t *out);
void cst_map(const cst_map_t *m, const cst_info_t *info, uint16_t rx, uint16_t ry, uint16_t *x, uint16_t *y);

/* 复位已经放开满 50 ms 之后调：进正常模式、读芯片信息。假 = 没应答 */
bool cst_start(cst_t *t, int64_t now_ms);
/* 每个刷新周期调一次，更新 t->down / x / y / ok。irq：上次调用之后来过中断 */
void cst_poll(cst_t *t, bool irq, int64_t now_ms);
/* 厂测：读一片互容原始值。调用前后都在正常模式；期间不要调 cst_poll */
bool cst_raw(cst_t *t, uint8_t *out, size_t n, bool (*wait_irq)(void *u, uint32_t ms));
