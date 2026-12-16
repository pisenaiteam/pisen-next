/*
 * sd_guard.h —— 一次 SD 读写到底成没成。纯 C。
 *
 * IDF 6.1.0 会把三种写失败报成成功，6.1.0 又不能换（docs/01 的 D1），所以自己看：
 *   ① esp_driver_sdmmc/src/sd_trans_sdmmc.c 末尾用 esp_cache_msync() 的结果盖掉了前面的超时。
 *      6.1.1 的 ee251db2 才修（调研 07 §3.1）。外面只看得见时间：耗时顶到了这条命令的超时，就当它超时。
 *   ② sdmmc/sdmmc_cmd.c 的 sdmmc_write_sectors_dma()：CMD25 出错后去问 ACMD22「写了几块」，
 *      问成功了就返回 ESP_OK。校验错、数据超时都会这样没掉。
 *   ③ 写完的 CMD13 只看忙不忙，不看 R1 里的出错位（只有 SPI 模式才看）。编程期间才发现的错，卡只在这里说。
 * 读也有 ①，也不看 R1（卡内纠错失败只在这里说），所以读写都查。
 * 代价：每条命令多取两次时间、比几下，不多读盘。
 * 发现不了的：卡说写好了、其实存错了。那一类由核心的 pn_safefile 读回比对来兜。
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {                /* 每次读写扇区之前清零，再填 rd */
    bool rd;              /* 这次是读 */
    bool wr_failed;       /* CMD24 / CMD25 出过错 */
    uint32_t r1_err;      /* R1 带回来的出错位 */
} sd_guard_t;

typedef struct {
    uint32_t opcode, timeout_ms, took_ms, r1;
    bool failed;          /* 驱动自己报了错 */
} sd_txn_t;

/* 每条命令做完调一次。返回 true：驱动报的成功是假的，其实超时了 */
bool sd_guard_note(sd_guard_t *g, const sd_txn_t *t);
/* 读写扇区的函数返回成功以后再问一次 */
bool sd_guard_ok(const sd_guard_t *g);
