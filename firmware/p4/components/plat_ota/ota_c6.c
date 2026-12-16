#include "ota_c6.h"
#include "plat_common.h"
#if PLAT_OTA_HOSTED
#include <sys/param.h>
#include "esp_hosted_ota.h"
#include "esp_log.h"
#include "plat_radio.h"
#include "store_err.h"

#define CHUNK    1400          /* 一次最多 1488（esp_hosted 的 EH_HOST_CP_OTA_CHUNK_MAX），取个整 */

int ota_c6_forward(const esp_partition_t *p, uint32_t size)
{
    uint8_t *buf = plat_internal(CHUNK);
    if (!buf) return PN_E_NOMEM;
    plat_radio_hold(true);                                 /* C6 擦闪存时好几秒不回话，别当成失联去重建链路 */
    esp_err_t e = esp_hosted_cp_ota_begin();
    for (uint32_t off = 0; e == ESP_OK && off < size; ) {
        uint32_t n = MIN(size - off, (uint32_t)CHUNK);
        e = esp_partition_read(p, off, buf, n);
        if (e == ESP_OK) e = esp_hosted_cp_ota_write(buf, n);
        off += n;
    }
    if (e == ESP_OK) e = esp_hosted_cp_ota_end();          /* C6 在这里校验整包 */
    if (e == ESP_OK) e = esp_hosted_cp_ota_activate();     /* 回话时启动分区已经改好 */
    plat_radio_hold(false);
    plat_free(buf);
    if (e != ESP_OK) { ESP_LOGE("ota", "C6 升级失败：%s", esp_err_to_name(e)); return store_err_esp(e); }
    /* C6 过 500 ms 自己重启。不能去复位它：新固件和 P4 对上话之前再启动一次，引导程序就当它坏了，退回旧的 */
    plat_radio_c6_restarting();
    return PN_OK;
}
#else
int ota_c6_forward(const esp_partition_t *p, uint32_t size) { return PN_E_UNSUPPORTED; }
#endif
