/*
 * pn_ui_p4.c —— 字库盘。每次要一段就 esp_partition_read() 一段，不把分区映射进地址空间：
 * 只要有一页闪存长期映射着，写片内闪存时 IDF 就得关缓存、停住两个核几十毫秒（spi_flash_os_func_app.c 的
 * spi1_start()，6.1.0），收音放音会断，程序搬进 PSRAM 执行也白搬。按段读的话，读和写由闪存驱动自己排队。
 */
#include "pn_ui_p4.h"
#include "esp_heap_caps.h"
#include "esp_mmap_assets.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include <string.h>

#ifndef CONFIG_LV_FREETYPE_USE_LVGL_PORT
#error "sdkconfig.defaults 要加一行 CONFIG_LV_FREETYPE_USE_LVGL_PORT=y：不然 FreeType 自己去 fopen，打不开「F:」盘上的字库，内存也不从 PSRAM 拿"
#endif

#define PART "assets"

typedef struct { uint32_t at, size, pos; } file_t;

static const esp_partition_t *s_part;
static mmap_assets_handle_t s_pack;      /* 只用它读文件表 */
static uint8_t *s_ram;                   /* pin 过以后整包在这里 */
static SemaphoreHandle_t s_lock;         /* 换到 s_ram 的那一刻，别有人正读到一半 */

static void *f_open(lv_fs_drv_t *d, const char *path, lv_fs_mode_t mode)
{
    (void)d;
    if (mode != LV_FS_MODE_RD) return NULL;
    for (int i = 0; i < mmap_assets_get_stored_files(s_pack); i++) {
        if (strcmp(mmap_assets_get_name(s_pack, i), path)) continue;
        file_t *f = lv_malloc(sizeof *f);
        /* 没开映射时，这个「内存地址」其实是分区里的偏移 */
        if (f) *f = (file_t){ .at = (uint32_t)mmap_assets_get_mem(s_pack, i), .size = (uint32_t)mmap_assets_get_size(s_pack, i) };
        return f;
    }
    return NULL;
}

static lv_fs_res_t f_close(lv_fs_drv_t *d, void *p) { (void)d; lv_free(p); return LV_FS_RES_OK; }

static lv_fs_res_t f_read(lv_fs_drv_t *d, void *p, void *buf, uint32_t n, uint32_t *got)
{
    (void)d;
    file_t *f = p;
    *got = 0;
    if (f->pos >= f->size) return LV_FS_RES_OK;
    if (n > f->size - f->pos) n = f->size - f->pos;
    esp_err_t e = ESP_OK;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_ram) memcpy(buf, s_ram + f->at + f->pos, n);
    else e = esp_partition_read(s_part, f->at + f->pos, buf, n);
    xSemaphoreGive(s_lock);
    if (e != ESP_OK) return LV_FS_RES_HW_ERR;
    f->pos += n;
    *got = n;
    return LV_FS_RES_OK;
}

static lv_fs_res_t f_seek(lv_fs_drv_t *d, void *p, uint32_t pos, lv_fs_whence_t w)
{
    (void)d;
    file_t *f = p;
    f->pos = pos + (w == LV_FS_SEEK_CUR ? f->pos : w == LV_FS_SEEK_END ? f->size : 0);
    return LV_FS_RES_OK;
}

static lv_fs_res_t f_tell(lv_fs_drv_t *d, void *p, uint32_t *pos) { (void)d; *pos = ((file_t *)p)->pos; return LV_FS_RES_OK; }

const char *pn_ui_fonts_mount(void)
{
    static lv_fs_drv_t drv;
    const mmap_assets_config_t c = { .partition_label = PART, .flags = { .full_check = true } };
    char magic[4];
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, PART);
    /* 空分区读出来全是 FF，组件会把它当成旧格式，拿 0xFFFFFFFF 去分配内存 */
    if (!s_part || esp_partition_read(s_part, 0, magic, 4) != ESP_OK || memcmp(magic, "MMAP", 4)) return NULL;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock || mmap_assets_new(&c, &s_pack) != ESP_OK) return NULL;
    lv_fs_drv_init(&drv);
    drv.letter = 'F';
    drv.open_cb = f_open;
    drv.close_cb = f_close;
    drv.read_cb = f_read;
    drv.seek_cb = f_seek;
    drv.tell_cb = f_tell;
    lv_fs_drv_register(&drv);
    return "F:";
}

bool pn_ui_fonts_pin(void)
{
    if (!s_part || s_ram) return s_ram != NULL;
    uint32_t head[8], n;
    if (esp_partition_read(s_part, 0, head, sizeof head) != ESP_OK) return false;
    n = sizeof head + head[5];                      /* 文件头 32 字节，第 6 个字是后面一共多长（esp_mmap_assets.c） */
    if (n > s_part->size) return false;
    uint8_t *ram = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (!ram || esp_partition_read(s_part, 0, ram, n) != ESP_OK) { heap_caps_free(ram); return false; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_ram = ram;
    xSemaphoreGive(s_lock);
    return true;
}
