/*
 * bsp_nfc.c —— NFC 标签 NT3H2111 的读写。手机靠近的信号（FD）只接 C6，由 C6 报。
 * 写哪些字节在 bl_ndef.c；寄存器和时序出自调研 08 §3.12（规格书 NT3H2111_2211）。
 */
#include <string.h>
#include "bsp_int.h"
#include "bl_ndef.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "plat_common.h"

#define ADDR            0x55
#define ADDR_SPOILED    0x02        /* 有人把块 0 读回来的 04h 原样写了回去，地址就变成它 */
#define BLK_SCRATCH     0x37        /* 最后一块完整的用户区，网址写不到这里；38h 以后是锁和配置，碰不得 */
#define BLK_SESSION     0xFE
#define REG_NC          0x00        /* bit0 = 0：不在直通模式时，意思是手机那边不许写 */
#define REG_NS          0x06
#define NS_I2C_LOCKED   BIT(6)
#define EE_WRITE_MS     5           /* 一块 EEPROM 要 4.5 ms，这期间不应答 */
#define XFER_MS         20
#define TRIES           3
#define RETRY_MS        1000        /* 手机正贴着时存储器被它占着，过一会儿再来 */
#define RETRY_MAX       30

static const char *TAG = "bsp.nfc";
static i2c_master_dev_handle_t s_dev;
static StaticSemaphore_t s_lock_mem;
static SemaphoreHandle_t s_lock;            /* 总线上的一次完整操作 */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_url[PN_S_URL];                /* 要写的；由 s_mux 保护 */
static uint32_t s_want, s_done;             /* 第几次要求、做完了第几次 */
static int s_result = PN_E_STATE;
static int s_tries;

static int rd(uint8_t blk, uint8_t out[BL_NFC_BLK])
{
    /* 块号和读之间要有 STOP，不能用重复起始（规格书 p42） */
    for (int i = 0; i < TRIES; i++) {
        if (i2c_master_transmit(s_dev, &blk, 1, XFER_MS) == ESP_OK &&
            i2c_master_receive(s_dev, out, BL_NFC_BLK, XFER_MS) == ESP_OK) {
            return PN_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(EE_WRITE_MS));
    }
    return PN_E_IO;
}

static int wr(uint8_t blk, const uint8_t data[BL_NFC_BLK])
{
    uint8_t b[1 + BL_NFC_BLK];
    b[0] = blk;
    memcpy(b + 1, data, BL_NFC_BLK);
    for (int i = 0; i < TRIES; i++) {
        const esp_err_t e = i2c_master_transmit(s_dev, b, sizeof b, XFER_MS);
        vTaskDelay(pdMS_TO_TICKS(EE_WRITE_MS) + 1);
        if (e == ESP_OK) {
            return PN_OK;
        }
    }
    return PN_E_IO;
}

static int reg_write(uint8_t reg, uint8_t mask, uint8_t v)
{
    const uint8_t b[] = { BLK_SESSION, reg, mask, v };
    return i2c_master_transmit(s_dev, b, sizeof b, XFER_MS) == ESP_OK ? PN_OK : PN_E_IO;
}

static int sync_tag(const char *url)
{
    uint8_t want[BL_NFC_MAX_BLKS * BL_NFC_BLK], cur[sizeof want], b0[BL_NFC_BLK], fix[BL_NFC_BLK];
    const int n = bl_ndef_build(url, want);
    if (n < 0) {
        return n;
    }
    int e = rd(0, b0);
    if (e == PN_OK && bl_ndef_block0(b0, fix)) {
        e = wr(0, fix);                     /* 出厂的标签没有能力容器，手机不认 */
    }
    for (int i = 0; e == PN_OK && i < n; i++) {
        e = rd((uint8_t)(BL_NFC_USER_BLK + i), cur + i * BL_NFC_BLK);
    }
    if (e != PN_OK) {
        return e;
    }
    bl_nfc_wr_t w[BL_NFC_MAX_WRITES];
    const int k = bl_ndef_plan(cur, want, n, w);
    for (int i = 0; e == PN_OK && i < k; i++) {
        e = wr(w[i].blk, w[i].data);
    }
    for (int i = 0; e == PN_OK && k && i < n; i++) {
        e = rd((uint8_t)(BL_NFC_USER_BLK + i), cur + i * BL_NFC_BLK);
    }
    if (e == PN_OK && memcmp(cur, want, (size_t)n * BL_NFC_BLK) != 0) {
        e = PN_E_CRC;
    }
    if (e == PN_OK) {
        e = rd(0, b0);
        if (e == PN_OK && bl_ndef_block0(b0, fix)) {
            e = PN_E_CRC;
        }
    }
    (void)reg_write(REG_NC, BIT(0), 0);
    (void)reg_write(REG_NS, NS_I2C_LOCKED, 0);          /* 马上放开，不等它 20 ms 的看门狗 */
    return e;
}

uint32_t bsp_nfc_run(void)
{
    char url[PN_S_URL];
    portENTER_CRITICAL(&s_mux);
    const uint32_t want = s_want;
    memcpy(url, s_url, sizeof url);
    portEXIT_CRITICAL(&s_mux);
    if (!s_dev || want == s_done) {
        return 0;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const int e = sync_tag(url);
    xSemaphoreGive(s_lock);
    if (e != PN_OK && e != PN_E_TOOBIG && ++s_tries < RETRY_MAX) {
        return RETRY_MS;
    }
    if (e != PN_OK) {
        ESP_LOGE(TAG, "写标签失败 %d", e);
        plat_cap(PN_CAP_NFC, false);
    }
    s_tries = 0;
    s_result = e;
    s_done = want;
    return s_want == want ? 0 : 1;
}

bool bsp_nfc_pending(void) { return s_dev && s_want != s_done; }

int bsp_nfc_url(const char *url)
{
    if (!s_dev) {
        return PN_E_UNSUPPORTED;
    }
    const size_t len = strlen(url);
    if (len >= sizeof s_url) {
        return PN_E_TOOBIG;
    }
    portENTER_CRITICAL(&s_mux);
    memcpy(s_url, url, len + 1);
    s_want++;
    portEXIT_CRITICAL(&s_mux);
    bsp_svc_kick_nfc();
    return PN_OK;
}

int bsp_nfc_sync(uint32_t wait_ms)
{
    if (!s_dev) {
        return PN_E_UNSUPPORTED;
    }
    const uint32_t want = s_want;
    for (uint32_t t = 0; (int32_t)(s_done - want) < 0; t += 10) {
        if (t >= wait_ms) {
            return PN_E_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return s_result;
}

int bsp_nfc_read(uint8_t blk, uint8_t out[16])
{
    if (!s_dev) {
        return PN_E_UNSUPPORTED;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const int e = rd(blk, out);
    xSemaphoreGive(s_lock);
    return e;
}

int bsp_nfc_uid(uint8_t uid[7])
{
    uint8_t b[16];
    const int e = bsp_nfc_read(0, b);
    if (e == PN_OK) {
        memcpy(uid, b, 7);
    }
    return e;
}

int bsp_nfc_rw_check(void)
{
    if (!s_dev) {
        return PN_E_UNSUPPORTED;
    }
    uint8_t old[BL_NFC_BLK], now[BL_NFC_BLK], pat[BL_NFC_BLK];
    int bad = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int e = rd(BLK_SCRATCH, old);
    for (int i = 0; e == PN_OK && i < BL_NFC_BLK; i++) {
        pat[i] = (uint8_t)(old[i] ^ 0xA5);              /* 每一位组合都和原来的不同，没写进去一眼看得出 */
    }
    if (e == PN_OK) {
        e = wr(BLK_SCRATCH, pat);
    }
    if (e == PN_OK) {
        e = rd(BLK_SCRATCH, now);
    }
    for (int i = 0; e == PN_OK && i < BL_NFC_BLK; i++) {
        bad += now[i] != pat[i];
    }
    if (e == PN_OK) {
        e = wr(BLK_SCRATCH, old);
    }
    (void)reg_write(REG_NS, NS_I2C_LOCKED, 0);
    xSemaphoreGive(s_lock);
    return e == PN_OK ? bad : e;
}

esp_err_t bsp_nfc_start(void)
{
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_mem);
    i2c_master_bus_handle_t bus;
    const i2c_master_bus_config_t c = {
        .i2c_port = -1, .scl_io_num = BSP_P4_NFC_SCL, .sda_io_num = BSP_P4_NFC_SDA,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = false,          /* 板上有 4.7 kΩ */
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&c, &bus), TAG, "总线");
    esp_err_t e = i2c_master_probe(bus, ADDR, XFER_MS);
    if (e != ESP_OK) {
        const bool spoiled = i2c_master_probe(bus, ADDR_SPOILED, XFER_MS) == ESP_OK;
        ESP_LOGW(TAG, "标签没应答%s", spoiled ? "，但 0x02 有应答：它的地址被写坏了" : "");
        (void)i2c_del_master_bus(bus);
        return e;
    }
    const i2c_device_config_t d = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = ADDR, .scl_speed_hz = 400000 };
    return i2c_master_bus_add_device(bus, &d, &s_dev);
}
