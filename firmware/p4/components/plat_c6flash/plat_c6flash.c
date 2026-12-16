#include "plat_c6flash.h"
#include <string.h>
#include "bsp.h"
#include "c6f_flow.h"
#include "c6f_judge.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "plat_crypto.h"
#include "plat_radio.h"

#define PORT      UART_NUM_1            /* 0 是控制台，别的没人用 */
#define BLOCK     4096                  /* 一次发给 C6 多少，也是读 c6img 的单位 */
#define RX_BUF    (2 * BLOCK + 64)      /* 读 C6 的闪存时它一包发 4096 字节，等这边点头才发下一包。最坏每个字节都要转义，
                                         * 整包放得下，这条线程被别人抢走多久都不会丢字节 */
#define PAUSE_MS  20000                 /* 等无线放开 C6。它可能正卡在起链路里，要十几秒才认输 */
#define SUB_C6IMG 0x40                  /* 分区子类型，见 p4/partitions.csv */
#define NS        "pn_c6flash"          /* 自己的 NVS 命名空间：恢复出厂清的是业务的，自动救过几次要留着 */
#define KEY_AUTO  "auto"                /* u64：高 32 位认是哪一版 C6 固件，低 32 位是自动烧过几次。换了一版就从头数 */

static const char *TAG = "c6flash";
static SemaphoreHandle_t s_one;         /* 同一时间只许一个 */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static plat_c6flash_state_t s_st = { .why = "" };

typedef struct {
    const esp_partition_t *part;
    uint8_t *buf;
    c6f_plan_t plan;
    c6f_res_t res;
    int used;                           /* 这一版自动烧过几次 */
    c6f_facts_t *facts;                 /* 自动救的才有 */
    plat_c6flash_pct_t pct;
    void *u;
} job_t;

#define SET(...) do { portENTER_CRITICAL(&s_mux); __VA_ARGS__; portEXIT_CRITICAL(&s_mux); } while (0)

void plat_c6flash_state(plat_c6flash_state_t *out) { SET(*out = s_st); }

/* ---------- 自动救过几次 ---------- */

static int used_get(uint32_t id)
{
    nvs_handle_t h;
    uint64_t v = 0;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u64(h, KEY_AUTO, &v);
        nvs_close(h);
    }
    return v >> 32 == id ? (int)(uint32_t)v : 0;
}

static bool used_set(uint32_t id, int n)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t e = nvs_set_u64(h, KEY_AUTO, (uint64_t)id << 32 | (uint32_t)n);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK;
}

/* ---------- 脚、串口、时间，填进 c6f_hw_t ---------- */

/* 串口关掉，两根线回到 bsp 开机时的样子：收带上拉，因为 C6 复位时这条线没人驱动 */
static void let_radio_back(void)
{
    const gpio_config_t tx = { .pin_bit_mask = BIT64(BSP_P4_C6_U0RXD), .mode = GPIO_MODE_DISABLE };
    const gpio_config_t rx = { .pin_bit_mask = BIT64(BSP_P4_C6_U0TXD), .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
    uart_driver_delete(PORT);
    gpio_config(&tx);
    gpio_config(&rx);
    plat_radio_resume();
}

/* 两只控制脚都有外部上拉，只拉低、不推高：启动脚和夹具、C6 自己的 GPIO9 连在一起。
 * 先放开再切成输出，中间不会多出一下低电平 */
static void open_drain(gpio_num_t pin)
{
    gpio_set_level(pin, 1);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT_OD);
}

static c6f_why_t hw_take(void *ctx)
{
    if (plat_radio_pause(PAUSE_MS)) {
        plat_radio_resume();
        return C6F_NO_PAUSE;
    }
    /* 时钟用晶振：主频升降不影响波特率 */
    const uart_config_t c = { .baud_rate = 115200, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                              .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_XTAL };
    /* bsp 的脚名是按 C6 那头起的：它的收就是这边的发 */
    if (uart_driver_install(PORT, RX_BUF, 0, 0, NULL, 0) != ESP_OK || uart_param_config(PORT, &c) != ESP_OK
        || uart_set_pin(PORT, BSP_P4_C6_U0RXD, BSP_P4_C6_U0TXD, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        let_radio_back();
        return C6F_PORT;
    }
    open_drain(BSP_P4_C6_BOOT_WAKE);
    open_drain(BSP_P4_C6_CHIP_PU);
    return C6F_OK;
}

static void hw_give(void *ctx) { let_radio_back(); }

/* ROM 应答了、也确实有要改的，到这里才算数。次数先记下再动手：烧到一半断电也算用掉一次 */
static c6f_why_t hw_gate(void *ctx)
{
    job_t *j = ctx;
    c6f_why_t w;
    if (j->facts) {
        j->facts->rom = C6F_YES;
        if (c6f_judge(j->facts, &w) != C6F_DO_BURN) return w;
        if (!used_set(j->plan.id, ++j->used)) return C6F_COUNT;
        SET(s_st.used = (uint8_t)j->used);
    }
    SET(s_st.st = PLAT_C6F_BURN);
    return C6F_OK;
}

static void hw_pct(void *ctx, int pct)
{
    job_t *j = ctx;
    SET(s_st.pct = (uint8_t)pct);
    if (j->pct) j->pct(j->u, pct);
}

static void hw_boot(void *ctx, bool low) { gpio_set_level(BSP_P4_C6_BOOT_WAKE, !low); }
static void hw_en(void *ctx, bool low) { gpio_set_level(BSP_P4_C6_CHIP_PU, !low); }

static void hw_baud(void *ctx, uint32_t bps)
{
    uart_wait_tx_done(PORT, pdMS_TO_TICKS(1000));
    uart_set_baudrate(PORT, bps);
}

static void hw_tx(void *ctx, const void *p, size_t n) { uart_write_bytes(PORT, p, n); }

static size_t hw_rx(void *ctx, void *p, size_t n, uint32_t ms)
{
    const int k = uart_read_bytes(PORT, p, n, pdMS_TO_TICKS(ms));
    return k > 0 ? (size_t)k : 0;
}

static void hw_rx_drop(void *ctx) { uart_flush_input(PORT); }
static void hw_sleep(void *ctx, uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }     /* 多一拍：第一拍可能马上就到 */
static uint32_t hw_now(void *ctx) { return (uint32_t)plat_now_ms(); }
static void hw_log(void *ctx, const char *line) { ESP_LOGW(TAG, "%s", line); }

#define HW(c) { .ctx = (c), .take = hw_take, .give = hw_give, .gate = hw_gate, .pct = hw_pct, .boot = hw_boot, .en = hw_en, \
                .baud = hw_baud, .tx = hw_tx, .rx = hw_rx, .rx_drop = hw_rx_drop, .sleep = hw_sleep, .now = hw_now, .log = hw_log }

/* ---------- 一次活：开始、验镜像、烧、收尾 ---------- */

static bool begin(bool by_itself)
{
    if (xSemaphoreTake(s_one, 0) != pdTRUE) return false;
    SET(s_st = (plat_c6flash_state_t){ .st = PLAT_C6F_CHECK, .by_itself = by_itself, .over = s_st.over, .why = "" });
    return true;
}

static int img_read(void *u, uint32_t off, void *buf, size_t n)
{
    return esp_partition_read(((job_t *)u)->part, off, buf, n) == ESP_OK ? PN_OK : PN_E_IO;
}

static c6f_src_t src_of(job_t *j) { return (c6f_src_t){ img_read, j, plat_crypto_port(), j->buf, BLOCK }; }

static c6f_why_t check(job_t *j)
{
    j->part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, SUB_C6IMG, NULL);
    if (!j->part || j->part->size < C6F_PART_SIZE) return C6F_NO_PART;
    j->buf = plat_internal(BLOCK);
    if (!j->buf) return C6F_MEM;
    const c6f_src_t src = src_of(j);
    const c6f_why_t w = c6f_img_check(&src, &j->plan);
    if (w) return w;
    j->used = used_get(j->plan.id);
    SET(strlcpy(s_st.ver, j->plan.ver, sizeof s_st.ver); s_st.used = (uint8_t)j->used);
    return C6F_OK;
}

static c6f_why_t burn(job_t *j)
{
    const c6f_hw_t hw = HW(j);
    const c6f_src_t src = src_of(j);
    return c6f_flow_burn(&hw, &src, &j->plan, j->facts != NULL, &j->res);
}

static int end(job_t *j, c6f_why_t w)
{
    plat_free(j->buf);
    SET(s_st.st = w ? PLAT_C6F_FAIL : PLAT_C6F_DONE;
        s_st.err = (int8_t)c6f_err(w);
        s_st.why = c6f_text(w);
        s_st.over = s_st.by_itself ? c6f_over(w) : s_st.over && w;      /* 人手救成了，自动救就可以重新来过 */
        s_st.wrote = j->res.wrote;
        s_st.bps = j->res.bps;
        s_st.ms = j->res.ms);
    ESP_LOG_LEVEL_LOCAL(w ? ESP_LOG_ERROR : ESP_LOG_INFO, TAG, "C6 固件 %s：%s。写了 %u 字节，%u bps，%u ms", j->plan.ver, c6f_text(w),
                        (unsigned)j->res.wrote, (unsigned)j->res.bps, (unsigned)j->res.ms);
    xSemaphoreGive(s_one);
    return c6f_err(w);
}

/* ---------- 对外 ---------- */

int plat_c6flash_run(plat_c6flash_pct_t pct, void *u)
{
    job_t j = { .pct = pct, .u = u };
    if (!begin(false)) return PN_E_AGAIN;
    c6f_why_t w = check(&j);
    if (!w) w = burn(&j);
    return end(&j, w);
}

int plat_c6flash_auto(const plat_c6flash_ask_t *ask, plat_c6flash_pct_t pct, void *u)
{
    plat_radio_info_t r;
    plat_c6flash_state_t now;
    plat_radio_info(&r);
    plat_c6flash_state(&now);
    if (now.over) return PN_E_STATE;

    c6f_facts_t f = { .up = r.rl.up, .fails = (int)r.row, .busy = ask->busy, .ext = ask->ext, .pct = ask->pct, .img = C6F_EARLY, .rom = C6F_UNKNOWN };
    c6f_why_t w;
    if (c6f_judge(&f, &w) != C6F_DO_CHECK_IMG) {
        SET(if (s_st.st == PLAT_C6F_IDLE) { s_st.err = (int8_t)c6f_err(w); s_st.why = c6f_text(w); });
        return c6f_err(w);
    }
    job_t j = { .facts = &f, .pct = pct, .u = u };
    if (!begin(true)) return PN_E_AGAIN;
    f.img = check(&j);
    f.used = j.used;
    if (c6f_judge(&f, &w) == C6F_DO_ASK_ROM) w = burn(&j);
    return end(&j, w);
}

int plat_c6flash_probe(plat_c6flash_chip_t *out, uint32_t back_ms)
{
    if (xSemaphoreTake(s_one, 0) != pdTRUE) return PN_E_AGAIN;
    const c6f_hw_t hw = HW(NULL);
    c6f_chip_t c = { 0 };
    int rc = c6f_err(c6f_flow_probe(&hw, &c));
    *out = (plat_c6flash_chip_t){ .rev = c.rev };
    memcpy(out->mac, c.mac, sizeof out->mac);
    if (!rc) {
        plat_radio_info_t r;
        for (const int64_t till = plat_now_ms() + back_ms; plat_radio_info(&r), !r.rl.up;) {
            if (plat_now_ms() > till) { rc = PN_E_TIMEOUT; break; }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    xSemaphoreGive(s_one);
    return rc;
}

esp_err_t plat_c6flash_init(void)
{
    s_one = xSemaphoreCreateBinary();
    if (!s_one) return ESP_ERR_NO_MEM;
    xSemaphoreGive(s_one);
    return ESP_OK;
}
