/*
 * scene.h —— 截图场景。加场景：在 scenes/ 里放一个自己的 .c，写几个填模型的函数，最后用 PN_SCENES 登记。
 * 不用改别的文件，也不用碰别人的场景。
 */
#pragma once
#include "stage.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;                  /* 输出文件名（不带 .png），也是命令行筛选用的前缀 */
    void (*fill)(pn_model_t *m);       /* 拿到的是默认样本（stage_model），改成自己要的样子 */
    void (*act)(void);                 /* 可空：画面停稳以后再做点动作，做完就截。能用 stage_press / move / release / tap / run */
} pn_scene_t;

void pn_scenes_add(const pn_scene_t *s, int n);
#define PN_SCENES(...) \
    static const pn_scene_t SCENES[] = { __VA_ARGS__ }; \
    __attribute__((constructor)) static void reg(void) { pn_scenes_add(SCENES, (int)PN_ARRAY_LEN(SCENES)); }

pn_model_t *shot_model(void);          /* 动作里要改模型：改完调 shot_update */
void shot_update(void);

/* ---------- 填模型的小工具 ---------- */
#define SET(dst, text) snprintf((dst), sizeof(dst), "%s", (text))
static inline void btn(pn_btn_vm_t *b, const char *label) { SET(b->label, label); b->on = label[0] != 0; b->danger = false; }
static inline void chip(pn_chip_vm_t *c, const char *label, bool sel) { SET(c->label, label); c->sel = sel; }
static inline void step(pn_steps_vm_t *s, const char *label, uint8_t st) { SET(s->s[s->n].label, label); s->s[s->n++].st = st; }
static inline void page(pn_model_t *m, pn_page_t p) { m->nav.page = p; }
static inline void overlay(pn_model_t *m, pn_overlay_t o) { m->nav.ov = o; }
