#pragma once
#include "pn_ui_int.h"

/* Only visible rows own LVGL objects. All strings belong to the page VM or panel. */
typedef struct {
    const char *text, *detail, *id;
    const pn_row_vm_t *row;
    pn_intent_type_t action;
    int arg, height;
    uint8_t style;
} panel_item_t;
typedef struct {
    lv_obj_t *title, *list, *measure;
    panel_item_t items[PN_MAX_DIAG + 16];
    int n;
    char status[144];
} panel_t;

void pn_panel_create(pn_view_t *v);
void pn_panel_update(pn_view_t *v, uint32_t why, const char *title);
#define PN_PANEL(sym, title, fl, ...) \
    static void sym##_update(pn_view_t *v, uint32_t why) { pn_panel_update(v, why, title); } \
    const pn_view_def_t sym = { #sym, (fl), sizeof(panel_t), __VA_ARGS__, pn_panel_create, sym##_update, NULL, NULL }
