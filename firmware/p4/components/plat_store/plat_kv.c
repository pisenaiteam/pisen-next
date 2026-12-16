#include "plat_kv.h"
#include <string.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "store_err.h"

#define NS "pn"

static nvs_handle_t s_h;       /* 0 = NVS 没开起来 */

static int kv_err(esp_err_t e)
{
    switch (e) {
    case ESP_ERR_NVS_NOT_FOUND: case ESP_ERR_NVS_TYPE_MISMATCH: return PN_E_NOTFOUND;
    case ESP_ERR_NVS_INVALID_LENGTH: case ESP_ERR_NVS_VALUE_TOO_LONG: return PN_E_TOOBIG;
    case ESP_ERR_NVS_KEY_TOO_LONG: case ESP_ERR_NVS_INVALID_NAME: return PN_E_ARG;
    case ESP_ERR_NVS_NOT_ENOUGH_SPACE: return PN_E_NOSPACE;
    default: return store_err_esp(e);
    }
}

static esp_err_t kv_open(void)
{
    esp_err_t e = nvs_flash_init();
    return e == ESP_OK ? nvs_open(NS, NVS_READWRITE, &s_h) : e;
}

static int kv_get(void *ctx, const char *key, void *buf, size_t *len) { return s_h ? kv_err(nvs_get_blob(s_h, key, buf, len)) : PN_E_STATE; }

static int kv_commit(esp_err_t e) { return kv_err(e == ESP_OK ? nvs_commit(s_h) : e); }
static int kv_set(void *ctx, const char *key, const void *buf, size_t len) { return s_h ? kv_commit(nvs_set_blob(s_h, key, buf, len)) : PN_E_STATE; }
static int kv_del(void *ctx, const char *key) { return s_h ? kv_commit(nvs_erase_key(s_h, key)) : PN_E_STATE; }

/* 找第一个不在保留名单里的键 */
static bool next_victim(const char *const *keep, size_t n_keep, char key[NVS_KEY_NAME_MAX_SIZE])
{
    nvs_iterator_t it = NULL;
    bool hit = false;
    for (esp_err_t e = nvs_entry_find_in_handle(s_h, NVS_TYPE_ANY, &it); e == ESP_OK && !hit; e = hit ? e : nvs_entry_next(&it)) {
        nvs_entry_info_t i;
        nvs_entry_info(it, &i);
        hit = true;
        for (size_t k = 0; k < n_keep && hit; k++) hit = strcmp(keep[k], i.key) != 0;
        if (hit) strlcpy(key, i.key, NVS_KEY_NAME_MAX_SIZE);
    }
    nvs_release_iterator(it);
    return hit;
}

static int kv_wipe(void *ctx, const char *const *keep, size_t n_keep)
{
    if (!s_h && kv_open() != ESP_OK) {      /* 整个打不开，要保留的和出厂标志（bsp 的 pn_fac）都早就读不到了 */
        esp_err_t e = nvs_flash_erase();
        return store_err_esp(e == ESP_OK ? kv_open() : e);
    }
    char key[NVS_KEY_NAME_MAX_SIZE];
    esp_err_t e = ESP_OK;
    while (e == ESP_OK && next_victim(keep, n_keep, key)) e = nvs_erase_key(s_h, key);   /* 删完重找：删会让迭代器失效 */
    return kv_commit(e);
}

static const pn_kv_port_t PORT = { .get = kv_get, .set = kv_set, .del = kv_del, .wipe = kv_wipe };
const pn_kv_port_t *plat_kv_port(void) { return &PORT; }

esp_err_t plat_kv_init(void)
{
    esp_err_t e = kv_open();
    /* 不学 IDF 例程那样自动擦：这里面有绑定关系和密钥 */
    if (e != ESP_OK) ESP_LOGE("kv", "NVS 打不开：%s", esp_err_to_name(e));
    return ESP_OK;
}
