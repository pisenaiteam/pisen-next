/*
 * plat_store.h —— 两个盘的文件操作（pn_fs_port_t）。
 *
 *   PN_VOL_DATA  片内闪存的 storage 分区，LittleFS，断电安全。init 时就挂好
 *   PN_VOL_SD    SD NAND（SDMMC 槽 0），FAT，断电不安全。核心调 mount / unmount 来上电、断电
 *
 * mount(PN_VOL_SD) 的返回值：
 *   PN_OK          挂好了
 *   PN_E_NOTFOUND  卡不应答（没贴、没电、虚焊）
 *   PN_E_CRC       卡在，但没有认得出的文件系统。绝不自动格式化，要用户点头后调 format
 *   PN_E_IO        卡在，读写出错
 * 读写出错时平台先重试 2 次，再断电重来 1 次，开着的文件不受影响；都不行才返回 PN_E_IO。
 * 收到 PN_E_IO 之后，请关掉所有文件、unmount、再 mount：FATFS 关文件失败时不会放开它的文件锁。
 *
 * 和 bsp 的两处约定：写卡和无线大块发送、马达错开（bsp_burst_begin）；关机、重启、深睡之前 bsp 会叫这里
 * 等手上的读写做完再断电（bsp_on_quiet），从那以后录音盘的操作都返回错误，直到重启。
 */
#pragma once
#include "plat_common.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t plat_store_init(void);               /* DATA 挂不上也返回 ESP_OK，之后 DATA 的操作返回 PN_E_STATE */
const pn_fs_port_t *plat_store_port(void);

/* SD 和 C6 共用一个 SDMMC 控制器，IDF 的 sdmmc_host_init / init_slot / deinit_slot 不是线程安全的。
 * 管 C6 链路的模块在 esp_hosted_init、esp_hosted_deinit 的前后拿住它；平时传数据不用拿。
 * 任何人都不许调 sdmmc_host_deinit()：它会把两个槽一起拆掉（调研 08 §3.16）。 */
void plat_sdmmc_lock(void);
void plat_sdmmc_unlock(void);

typedef struct {                               /* 给自检页看。全是开机以来的累计 */
    uint64_t bytes;        /* 卡的容量，0 = 还没认出过卡 */
    uint32_t khz;          /* 实际时钟 */
    uint32_t max_io_ms;    /* 单次读写最久多久 */
    uint32_t retries;      /* 读写重试了几次 */
    uint32_t hidden;       /* 驱动报成功、被我们拦下来的失败（见 sd_guard.h） */
    uint32_t restarts;     /* 断电重来了几次 */
    uint8_t  mfg;          /* CID：厂家号 */
    char     name[8];      /* CID：型号 */
} plat_sd_info_t;
void plat_store_sd_info(plat_sd_info_t *out);

#ifdef __cplusplus
}
#endif
