#include "plat_ota.h"
#include <string.h>
#include <sys/param.h>
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "ota_book.h"
#include "ota_c6.h"
#include "plat_crypto.h"
#include "plat_kv.h"
#include "store_err.h"

enum { T_P4 = 1, T_C6, T_RES };        /* docs/02 的升级包 target */
#define SUB_C6IMG  0x40                /* 分区子类型，见 p4/partitions.csv */
#define SUB_ASSETS 0x42
#define C6_MAX     0x1E0000            /* c6img 只能用前面这些：后面 128 KB 是出厂时放的引导件，C6 变砖了靠它救（plat_c6flash）。
                                        * 正好也是 C6 一个应用槽的大小，又是 OTA_BLK 的整数倍，整块擦也碰不到后面 */
#define MARK_KEY   "ota_mark"
#define READ_BUF   8192

static const char *TAG = "ota";
static struct { const esp_partition_t *p; int target; ota_book_t b; bool fin; } s;

static const esp_partition_t *part_of(int target)
{
    switch (target) {
    case T_P4: return esp_ota_get_next_update_partition(NULL);
    case T_C6: return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, SUB_C6IMG, NULL);
    case T_RES: return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, SUB_ASSETS, NULL);
    default: return NULL;
    }
}

static int forget(void)
{
    memset(&s, 0, sizeof s);
    int r = plat_kv_port()->del(NULL, MARK_KEY);
    return r == PN_E_NOTFOUND ? PN_OK : r;
}

static bool o_on_trial(void *ctx)
{
    esp_ota_img_states_t st;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
}

static int o_begin(void *ctx, int target, uint32_t size, uint32_t *off)
{
    const esp_partition_t *p = part_of(target);
    if (!p) return PN_E_UNSUPPORTED;
    if (!size) return PN_E_ARG;
    if (size > (target == T_C6 ? C6_MAX : p->size)) return PN_E_TOOBIG;
    if (target == T_P4) {
        if (o_on_trial(ctx)) return PN_E_STATE;
        /* 从现在起那个槽是半截的，不许再回退过去。ESP_FAIL = 本来就没有它的启动记录（从没升级过，或者已经作废过） */
        esp_err_t e = esp_ota_invalidate_inactive_ota_data_slot();
        if (e != ESP_OK && e != ESP_FAIL) return store_err_esp(e);
    }
    ota_mark_t saved = { 0 };
    size_t n = sizeof saved;
    if (plat_kv_port()->get(NULL, MARK_KEY, &saved, &n) != PN_OK || n != sizeof saved) saved = (ota_mark_t){ 0 };
    uint32_t at = ota_book_begin(&s.b, &saved, p->address, size, off ? *off : 0);
    if (!at && saved.addr) plat_kv_port()->del(NULL, MARK_KEY);
    s.p = p; s.target = target; s.fin = false;
    if (off) *off = at;
    ESP_LOGI(TAG, "目标 %d，%lu 字节，从 %lu 开始", target, (unsigned long)size, (unsigned long)at);
    return PN_OK;
}

static int o_write(void *ctx, uint32_t off, const void *buf, size_t n)
{
    if (!s.p || s.fin || off != s.b.got) return PN_E_STATE;
    if (n > s.b.m.size - off) return PN_E_TOOBIG;
    uint32_t k = ota_book_erase(&s.b, n);
    esp_err_t e = k ? esp_partition_erase_range(s.p, s.b.erased, k) : ESP_OK;
    if (e == ESP_OK) e = esp_partition_write(s.p, off, buf, n);
    if (e != ESP_OK) return store_err_esp(e);
    return ota_book_wrote(&s.b, n) ? plat_kv_port()->set(NULL, MARK_KEY, &s.b.m, sizeof s.b.m) : PN_OK;
}

static int hash_back(uint8_t out[32])
{
    const pn_crypto_port_t *c = plat_crypto_port();
    void *h = c->sha256_new(NULL);
    uint8_t *buf = plat_internal(READ_BUF);
    int r = h && buf ? PN_OK : PN_E_NOMEM;
    for (uint32_t off = 0; r == PN_OK && off < s.b.m.size; off += READ_BUF) {
        size_t n = MIN(s.b.m.size - off, (uint32_t)READ_BUF);
        r = store_err_esp(esp_partition_read(s.p, off, buf, n));
        if (r == PN_OK) r = c->sha256_add(NULL, h, buf, n);
    }
    plat_free(buf);
    int e = h ? c->sha256_end(NULL, h, out) : PN_OK;
    return r ? r : e;
}

static int o_finish(void *ctx, const uint8_t want[32])
{
    if (!s.p) return PN_E_STATE;
    uint8_t h[32];
    int r = s.b.got == s.b.m.size ? hash_back(h) : PN_E_CRC;
    if (r == PN_OK && memcmp(h, want, 32)) r = PN_E_CRC;
    s.fin = r == PN_OK;
    if (r == PN_E_CRC) forget();        /* 不知道坏在哪，只能从头来 */
    return r;
}

static int o_apply(void *ctx)
{
    if (!s.fin) return PN_E_STATE;
    int r = PN_OK;
    if (s.target == T_P4) {
        esp_err_t e = esp_ota_set_boot_partition(s.p);                  /* 里面会再验一遍镜像格式 */
        r = e == ESP_ERR_OTA_VALIDATE_FAILED ? PN_E_CRC : store_err_esp(e);
    } else if (s.target == T_C6) r = ota_c6_forward(s.p, s.b.m.size);
    return r == PN_OK ? forget() : r;
}

static int o_abort(void *ctx) { return forget(); }
static int o_confirm(void *ctx) { return store_err_esp(esp_ota_mark_app_valid_cancel_rollback()); }

static const pn_ota_port_t PORT = { .begin = o_begin, .write = o_write, .finish = o_finish, .apply = o_apply, .abort = o_abort, .confirm = o_confirm, .on_trial = o_on_trial };
const pn_ota_port_t *plat_ota_port(void) { return &PORT; }
esp_err_t plat_ota_init(void) { return ESP_OK; }
