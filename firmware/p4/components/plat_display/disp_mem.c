/*
 * disp_mem.c —— 图形库的内存全部放 PSRAM。
 * 用 CLIB 的 malloc 不行：IDF 把小块（CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL 以下）优先放片内，
 * 而图形库申请的几乎全是小块，界面一复杂就会把片内内存吃光。
 */
#include "esp_heap_caps.h"
#include "lvgl.h"

#if LV_USE_STDLIB_MALLOC != LV_STDLIB_CUSTOM
#error "sdkconfig 里要 CONFIG_LV_USE_CUSTOM_MALLOC=y，见 docs/交接/plat_display.md"
#endif

#define CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

void lv_mem_init(void) { }
void lv_mem_deinit(void) { }
lv_mem_pool_t lv_mem_add_pool(void *mem, size_t bytes) { return NULL; }
void lv_mem_remove_pool(lv_mem_pool_t pool) { }
void *lv_malloc_core(size_t size) { return heap_caps_malloc(size, CAPS); }
void *lv_realloc_core(void *p, size_t size) { return heap_caps_realloc(p, size, CAPS); }
void lv_free_core(void *p) { heap_caps_free(p); }
void lv_mem_monitor_core(lv_mem_monitor_t *mon) { }
lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }
