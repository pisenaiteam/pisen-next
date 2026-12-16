#include "sd_card.h"
#include <stdatomic.h>
#include <string.h>
#include "bsp.h"
#include "diskio_impl.h"
#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_private/esp_gpio_reserve.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sd_guard.h"
#include "sd_protocol_defs.h"
#include "sdmmc_cmd.h"

#if !CONFIG_FATFS_LFN_HEAP || !CONFIG_FATFS_API_ENCODING_UTF_8
#error "要开 CONFIG_FATFS_LFN_HEAP 和 CONFIG_FATFS_API_ENCODING_UTF_8：录音的文件名超过 8.3 格式（调研 03 §4.4）"
#endif
#if CONFIG_FATFS_FS_LOCK < 8
#error "要设 CONFIG_FATFS_FS_LOCK=8：不设时删掉或改名一个开着的文件会弄坏整个盘（调研 03 §4.5）"
#endif
#if CONFIG_FATFS_IMMEDIATE_FSYNC
#error "不要开 CONFIG_FATFS_IMMEDIATE_FSYNC：什么时候同步由核心定（PN_REC_SYNC_MS）"
#endif

#define SD_ON_MS     50        /* 通电到能初始化，至少这么久（调研 08 §3.9：电源开关约 29 ms 才通透） */
#define SD_OFF_MS    150       /* 断电到再通电。至少 100，建议 150（调研 08 §3.9） */
#define SD_MOUNTS    3         /* 挂不上时断电重来，一共试几次（调研 03 §4.5） */
#define SD_RETRY     2         /* 一次读写失败后再试几次，还不行就断电重来（调研 03 §4.6） */
#define SD_CLUSTER   16384     /* 簇（调研 03 §4.5）。480 MB 约 3 万簇，格成 FAT16 */
#define SD_FILES     8         /* 最多同时开几个文件（调研 03 §4.5） */
#define SD_TURN_MS   100       /* 写之前等无线那一小块发完、马达停下，最多等多久。到点照写，录音丢不起。待样机定 */
#define SD_SECTOR    512
#define SD_BOUNCE    SD_CLUSTER /* FATFS 一次最多下发一个簇，中转缓冲就这么大 */
#define SD_PIN_MASK  (1ULL << BSP_P4_SD_CLK | 1ULL << BSP_P4_SD_CMD | 1ULL << BSP_P4_SD_D0 | 1ULL << BSP_P4_SD_D1 | 1ULL << BSP_P4_SD_D2 | 1ULL << BSP_P4_SD_D3)

static const char *TAG = "sd";

static struct {
    sdmmc_card_t card;
    FATFS *fs;
    char drv[3];               /* FATFS 的盘号，"0:" */
    void *bounce;
    bool slot;                 /* 槽 0 占着 */
    bool up;                   /* 卡认出来了 */
    int khz;                   /* 时钟上限。出过错就降到 20 MHz，到重启为止（调研 08 §3.9：20 通 40 不通是时序余量） */
    int64_t off_ms;            /* 上次断电是什么时候 */
    uint32_t poll_us;
    sd_guard_t guard;
    plat_sd_info_t info;
    SemaphoreHandle_t host_mtx;
    SemaphoreHandle_t io_mtx;  /* 正在读写。只为让 sd_card_stop 等到手上这一下做完 */
    atomic_bool stopped;       /* 要断电了，不再上电 */
#ifdef PLAT_STORE_TEST
    sd_fault_t fault; int fault_n;
#endif
} s;

void plat_sdmmc_lock(void) { xSemaphoreTake(s.host_mtx, portMAX_DELAY); }
void plat_sdmmc_unlock(void) { xSemaphoreGive(s.host_mtx); }

/* ---------- 供电 ---------- */

/* 不驱动也不上拉：往断了电的卡里倒灌，卡就断不干净（调研 08 §3.9）。这几只脚禁 gpio_reset_pin，它会开内部上拉 */
static void pins_release(void)
{
    esp_gpio_revoke(SD_PIN_MASK);       /* 驱动拆槽时不还引脚，不替它还，每次开关电都报一遍引脚冲突 */
    gpio_config_t c = { .pin_bit_mask = SD_PIN_MASK, .mode = GPIO_MODE_INPUT };
    gpio_config(&c);
}

static void card_down(void)
{
    if (s.slot) {
        plat_sdmmc_lock();
        sdmmc_host_deinit_slot(SDMMC_HOST_SLOT_0);
        plat_sdmmc_unlock();
    }
    s.slot = s.up = false;
    pins_release();
    gpio_set_level(BSP_P4_SD_PWR_EN_N, 1);      /* 必须主动输出高，放成高阻要拖几百毫秒才断（调研 08 §3.9） */
    s.off_ms = plat_now_ms();
}

/* ---------- 命令：在 IDF 的发送函数外面包一层，见 sd_guard.h ---------- */

static bool card_ready(uint32_t r1) { return (r1 & MMC_R1_READY_FOR_DATA) && MMC_R1_CURRENT_STATE_STATUS(r1) == MMC_R1_CURRENT_STATE_TRAN; }

static esp_err_t transact(int slot, sdmmc_command_t *cmd)
{
    int64_t t0 = esp_timer_get_time();
    esp_err_t ret;
#ifdef PLAT_STORE_TEST
    static bool after_wr;
    bool wr = cmd->opcode == MMC_WRITE_BLOCK_SINGLE || cmd->opcode == MMC_WRITE_BLOCK_MULTIPLE;
    bool hit = s.fault == SD_FAULT_TIMEOUT ? wr : s.fault == SD_FAULT_CMD25 ? cmd->opcode == MMC_WRITE_BLOCK_MULTIPLE : after_wr && cmd->opcode == MMC_SEND_STATUS;
    sd_fault_t f = hit && s.fault_n > 0 ? s.fault : SD_FAULT_NONE;
    after_wr = wr;
    if (f) s.fault_n--;
    if (f == SD_FAULT_TIMEOUT) { ret = ESP_OK; t0 -= cmd->timeout_ms * 1000LL; }
    else if (f == SD_FAULT_CMD25) { ret = ESP_OK; cmd->error = ESP_ERR_INVALID_CRC; }
    else
#endif
    ret = sdmmc_host_do_transaction(slot, cmd);
#ifdef PLAT_STORE_TEST
    if (f == SD_FAULT_R1) cmd->response[0] |= 1u << 19;
#endif
    const sd_txn_t t = {
        .opcode = cmd->opcode, .timeout_ms = cmd->timeout_ms, .took_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000),
        .r1 = MMC_R1(cmd->response), .failed = ret != ESP_OK || cmd->error != ESP_OK,
    };
    if (sd_guard_note(&s.guard, &t)) return ESP_ERR_TIMEOUT;

    /* 卡还在忙时，6.1.0 会不歇气地连发 CMD13，占住和 C6 共用的控制器，拖慢两个核（6.1.1 的 339628fb 改成从 100 µs 起翻倍） */
    if (cmd->opcode != MMC_SEND_STATUS || t.failed || card_ready(t.r1)) s.poll_us = 100;
    else if (s.poll_us < 1000) { esp_rom_delay_us(s.poll_us); s.poll_us *= 2; }
    else vTaskDelay(1);
    return ret;
}

/* 6.1.0 让 PSRAM 里的缓冲直接走 DMA，6.1.1 为这条路修了两个错（0ef0c143、3543dcf0）。一律说「没对齐」，驱动就会用内部内存中转 */
static bool buf_direct(int slot, const void *buf, size_t size) { return esp_ptr_internal(buf) && sdmmc_host_check_buffer_alignment(slot, buf, size); }

static esp_err_t card_up(void)
{
    if (s.stopped) return ESP_ERR_INVALID_STATE;
    int64_t wait = s.off_ms + SD_OFF_MS - plat_now_ms();
    if (wait > 0) vTaskDelay(pdMS_TO_TICKS(wait) + 1);
    gpio_set_level(BSP_P4_SD_PWR_EN_N, 0);
    vTaskDelay(pdMS_TO_TICKS(SD_ON_MS) + 1);

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;              /* 这个宏在 P4 上默认给槽 1，那是 C6 的 */
    host.flags = SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_DEINIT_ARG;
    host.max_freq_khz = s.khz;
    host.do_transaction = transact;
    host.check_buffer_alignment = buf_direct;
    host.dma_aligned_buffer = s.bounce;
    host.unaligned_multi_block_rw_max_chunk_size = SD_BOUNCE / SD_SECTOR;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = BSP_P4_SD_CLK; slot.cmd = BSP_P4_SD_CMD;
    slot.d0 = BSP_P4_SD_D0; slot.d1 = BSP_P4_SD_D1; slot.d2 = BSP_P4_SD_D2; slot.d3 = BSP_P4_SD_D3;
    slot.width = 4;                             /* 默认 0 = 能多宽多宽，会把 GPIO45–48 也占了 */

    plat_sdmmc_lock();
    esp_err_t e = sdmmc_host_init();
    if (e == ESP_OK) e = sdmmc_host_init_slot(SDMMC_HOST_SLOT_0, &slot);
    plat_sdmmc_unlock();
    if (e == ESP_OK) { s.slot = true; e = sdmmc_card_init(&host, &s.card); }
    if (e != ESP_OK) { ESP_LOGW(TAG, "卡没应答（%s，%d kHz）", esp_err_to_name(e), s.khz); card_down(); return e; }
    s.up = true;
    s.info.bytes = (uint64_t)s.card.csd.capacity * s.card.csd.sector_size;
    s.info.khz = (uint32_t)s.card.real_freq_khz;
    s.info.mfg = (uint8_t)s.card.cid.mfg_id;
    memcpy(s.info.name, s.card.cid.name, sizeof s.info.name - 1);
    return ESP_OK;
}

/* ---------- FATFS 的底层读写 ---------- */

static esp_err_t xfer(bool wr, void *buf, DWORD sec, UINT n)
{
    const bool turn = wr && bsp_burst_begin(BSP_BURST_SD, SD_TURN_MS);
    const int64_t t0 = plat_now_ms();
    s.guard = (sd_guard_t){ .rd = !wr };
    esp_err_t e = wr ? sdmmc_write_sectors(&s.card, buf, sec, n) : sdmmc_read_sectors(&s.card, buf, sec, n);
    if (e == ESP_OK && !sd_guard_ok(&s.guard)) { e = ESP_ERR_INVALID_RESPONSE; s.info.hidden++; }
    const uint32_t ms = (uint32_t)(plat_now_ms() - t0);
    if (turn) bsp_burst_end(BSP_BURST_SD);
    if (ms > s.info.max_io_ms) s.info.max_io_ms = ms;
    if (e != ESP_OK) ESP_LOGW(TAG, "%s扇区 %lu +%u 失败：%s", wr ? "写" : "读", (unsigned long)sec, (unsigned)n, esp_err_to_name(e));
    return e;
}

static DRESULT card_io(bool wr, void *buf, DWORD sec, UINT n)
{
    xSemaphoreTake(s.io_mtx, portMAX_DELAY);
    bool ok = s.up && xfer(wr, buf, sec, n) == ESP_OK;
    for (int k = 0; !ok && k < SD_RETRY; k++) { s.info.retries++; ok = s.up && xfer(wr, buf, sec, n) == ESP_OK; }
    if (!ok) {
        /* 文件系统的状态都在内存里，卡重新认一遍接着写就行，开着的文件不用关 */
        s.info.restarts++;
        s.khz = SDMMC_FREQ_DEFAULT;
        card_down();
        ok = card_up() == ESP_OK && xfer(wr, buf, sec, n) == ESP_OK;
    }
    xSemaphoreGive(s.io_mtx);
    return ok ? RES_OK : RES_ERROR;
}

static DSTATUS dk_status(BYTE pdrv) { return 0; }
static DRESULT dk_read(BYTE pdrv, BYTE *buf, DWORD sec, UINT n) { return card_io(false, buf, sec, n); }
static DRESULT dk_write(BYTE pdrv, const BYTE *buf, DWORD sec, UINT n) { return card_io(true, (void *)buf, sec, n); }
static DRESULT dk_ioctl(BYTE pdrv, BYTE cmd, void *out)
{
    switch (cmd) {
    case CTRL_SYNC: return RES_OK;              /* 每次写都等到卡不忙、查过 R1 才返回，没有攒着没写的 */
    case GET_SECTOR_COUNT: *(DWORD *)out = (DWORD)s.card.csd.capacity; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)out = SD_SECTOR; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD *)out = s.card.ssr.alloc_unit_kb * 1024u / SD_SECTOR; return RES_OK;   /* 格式化时按它对齐 */
    default: return RES_PARERR;
    }
}

/* ---------- 对外 ---------- */

esp_err_t sd_card_init(void)
{
    s.host_mtx = xSemaphoreCreateMutex();
    s.io_mtx = xSemaphoreCreateMutex();
    s.bounce = heap_caps_aligned_alloc(CONFIG_CACHE_L1_CACHE_LINE_SIZE, SD_BOUNCE, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!s.host_mtx || !s.io_mtx || !s.bounce) return ESP_ERR_NO_MEM;
    s.khz = SDMMC_FREQ_HIGHSPEED;
    s.poll_us = 100;

    /* 先定电平再开输出。死机重启时卡可能还带着电，从这里开始算断电时间 */
    gpio_set_level(BSP_P4_SD_PWR_EN_N, 1);
    gpio_config_t c = { .pin_bit_mask = 1ULL << BSP_P4_SD_PWR_EN_N, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&c);
    card_down();

    BYTE pdrv;
    if (ff_diskio_get_drive(&pdrv) != ESP_OK) return ESP_ERR_NO_MEM;
    static const ff_diskio_impl_t dk = { dk_status, dk_status, dk_read, dk_write, dk_ioctl };
    ff_diskio_register(pdrv, &dk);
    s.drv[0] = (char)('0' + pdrv); s.drv[1] = ':';
    const esp_vfs_fat_conf_t v = { .base_path = SD_BASE, .fat_drive = s.drv, .max_files = SD_FILES };
    return esp_vfs_fat_register(&v, &s.fs);
}

int sd_card_mount(void)
{
    esp_err_t e = ESP_OK;
    FRESULT fr = FR_OK;
    for (int k = 0; k < SD_MOUNTS; k++) {
        if ((e = card_up()) == ESP_OK) {
            fr = f_mount(s.fs, s.drv, 1);
            if (fr == FR_OK) return PN_OK;
            f_mount(NULL, s.drv, 0);
            card_down();
            if (fr == FR_NO_FILESYSTEM) break;  /* 读得通，只是没格式化过，重来也一样 */
        }
        s.khz = SDMMC_FREQ_DEFAULT;
    }
    if (e != ESP_OK) return PN_E_NOTFOUND;      /* card_up 已经说过原因 */
    ESP_LOGE(TAG, "卡在，挂不上：%s（FATFS %d）", fr == FR_NO_FILESYSTEM ? "没有文件系统" : "读写出错", fr);
    return fr == FR_NO_FILESYSTEM ? PN_E_CRC : PN_E_IO;
}

int sd_card_unmount(void)
{
    f_mount(NULL, s.drv, 0);
    card_down();
    return PN_OK;
}

int sd_card_format(void)
{
    f_mount(NULL, s.drv, 0);
    if (!s.up && card_up() != ESP_OK) return PN_E_NOTFOUND;
    void *work = plat_psram(SD_CLUSTER);
    if (!work) return PN_E_NOMEM;
    const MKFS_PARM opt = { .fmt = FM_ANY, .n_fat = 2, .au_size = SD_CLUSTER };
    FRESULT fr = f_mkfs(s.drv, &opt, work, SD_CLUSTER);
    plat_free(work);
    if (fr == FR_OK) fr = f_mount(s.fs, s.drv, 1);
    if (fr == FR_OK) return PN_OK;
    ESP_LOGE(TAG, "格式化失败：FATFS %d", fr);
    sd_card_unmount();
    return PN_E_IO;
}

void sd_card_stop(void)
{
    s.stopped = true;
    xSemaphoreTake(s.io_mtx, portMAX_DELAY);
    card_down();
    xSemaphoreGive(s.io_mtx);
}

void sd_card_info(plat_sd_info_t *out) { *out = s.info; }

#ifdef PLAT_STORE_TEST
void sd_card_fault(sd_fault_t kind, int n) { s.fault = kind; s.fault_n = n; }
#endif
