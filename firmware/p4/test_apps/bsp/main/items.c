/*
 * 一样一样测。能自动判的用自检总表（protocol/selftest.json）里的门限和「大概率是什么坏了」，这里不另写一份；
 * 表里没有的只打出读数和该是多少，由人看。
 */
#include <string.h>
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_flash_chips/spi_flash_chip_generic.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "plat_common.h"
#include "pn_diag_gen.h"
#include "t.h"

#define C6_UART         UART_NUM_1
#define C6_RESET_MS     10
#define C6_HOLD_MS      50          /* 复位脚上有 1 µF，放开后最坏 15.4 ms 才算数，启动脚要多按住 ≥ 3 ms（调研 08 §3.16） */
#define KEY_WAIT_MS     10000
#define PHONE_URL       "https://example.com/pisen-next"

static void ms(uint32_t n) { vTaskDelay(pdMS_TO_TICKS(n)); }

static void say(bool ok, const char *what) { out("%s %s\n", ok ? "[过]  " : "[没过]", what); }

static void judge(pn_diag_idx_t i, double v)
{
    const pn_diag_def_t *d = &PN_DIAG[i];
    const bool ok = pn_diag_judge(i, PNE_DIAG_ST_NONE, (float)v) == PNE_DIAG_ST_PASS;
    out("%s %-14s %s：%.8g %s\n", ok ? "[过]  " : "[没过]", d->id, d->name, v, d->unit);
    if (!ok) {
        out("        应在 %.8g 到 %.8g。%s\n", d->lo, d->hi, d->why);
    }
}

/* 机器判不了的，问人 */
static void ask(pn_diag_idx_t i)
{
    const pn_diag_def_t *d = &PN_DIAG[i];
    out("%s y / n：", d->ask);
    const bool ok = in_key(60000) == 'y';
    out("\n");
    say(ok, d->name);
    if (!ok) {
        out("        %s\n", d->why);
    }
}

static bool sure(const char *what)
{
    out("%s\n确定就按 y：", what);
    const bool y = in_key(10000) == 'y';
    out(y ? "y\n" : "不做\n");
    return y;
}

static void as_input(uint64_t mask)
{
    const gpio_config_t c = { .pin_bit_mask = mask, .mode = GPIO_MODE_INPUT };
    gpio_config(&c);
}

/* ---------- 开机信息 ---------- */

void boot_show(void)
{
    static const char *const why[] = {
        [PN_BOOT_POWER_ON] = "按键或插电", [PN_BOOT_WAKE_DEEP] = "深睡醒来", [PN_BOOT_SOFT] = "软件重启", [PN_BOOT_PANIC] = "死机",
        [PN_BOOT_WDT] = "看门狗", [PN_BOOT_BROWNOUT] = "掉电", [PN_BOOT_OTA] = "升级",
    };
    static const char *const end[] = { "没留话（长按强断、电池耗尽、死机）", "关机", "重启", "深睡", "进 ROM 下载" };
    const bsp_boot_t *b = bsp_boot();
    out("\n==== PISEN Next V3 首板点亮 ====\n");
    out("这次启动：%s；上次结束：%s%s\n", why[b->why], end[b->last_end + 1], b->kill_failed ? "，而且没断成电" : "");
    out("开机时：电池 %d mV，%s，板温 %d ℃；出厂标志 %s\n", b->bat_mv, b->ext ? "插着电" : "没插电", b->temp_c, bsp_shipped() ? "有" : "没有");
    if (b->why == PN_BOOT_WAKE_DEEP) {
        out("谁叫醒的：%s（GPIO 位图 %#lx）\n", b->wake_pins ? "按键、外电或 C6" : "定时器", (unsigned long)b->wake_pins);
    }
}

/* ---------- 主控、闪存、内存 ---------- */

static void chip(void)
{
    esp_chip_info_t c;
    esp_chip_info(&c);
    const pn_boot_why_t w = bsp_boot()->why;
    judge(PN_D_CHIP_REV, c.revision);
    judge(PN_D_CHIP_CRASH, w != PN_BOOT_PANIC && w != PN_BOOT_WDT);
    judge(PN_D_CHIP_BROWNOUT, w != PN_BOOT_BROWNOUT);
    as_input(BIT64(BSP_P4_STRAP36));                    /* 没开输入的脚读出来总是 0 */
    judge(PN_D_CHIP_STRAP, gpio_get_level(BSP_P4_BOOT_N) && gpio_get_level(BSP_P4_STRAP36));
    int t;
    if (bsp_temp_c(&t)) {
        judge(PN_D_CHIP_TEMP, t);
    }
    judge(PN_D_KEY_STUCK, __builtin_popcount(bsp_keys_raw()));
}

static void flash(void)
{
    uint32_t id = 0, sr2 = 0;
    (void)esp_flash_read_id(NULL, &id);
    judge(PN_D_FLASH_ID, id);
    out("        编号 %06lX，XT25F128F 是 0B4018\n", (unsigned long)id);
    esp_flash_t *f = esp_flash_default_chip;
    if (f->os_func->start(f->os_func_data, 0) == ESP_OK) {
        (void)spi_flash_common_read_status_8b_rdsr2(f, &sr2);
        f->os_func->end(f->os_func_data);
    }
    judge(PN_D_FLASH_QE, (sr2 >> 1) & 1);          /* 状态寄存器 2 的 bit1 = 四线使能（NOR 规 p10） */
}

static void memory(void)
{
    judge(PN_D_MEM_SIZE, esp_psram_get_size() / 1048576.0);
    const size_t n = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 4;
    volatile uint32_t *p = heap_caps_malloc(n * 4, MALLOC_CAP_SPIRAM);
    if (!p) {
        return;
    }
    size_t bad = 0;
    const int64_t t0 = plat_now_ms();
    for (int pass = 0; pass < 3; pass++) {
        /* 两遍棋盘格抓粘连的位，一遍「内容 = 地址」抓地址线 */
        const uint32_t x = pass == 0 ? 0xAAAAAAAA : 0x55555555;
        for (size_t i = 0; i < n; i++) {
            p[i] = pass < 2 ? x : (uint32_t)i * 2654435761u;
        }
        for (size_t i = 0; i < n; i++) {
            bad += p[i] != (pass < 2 ? x : (uint32_t)i * 2654435761u);
        }
        ms(1);
    }
    heap_caps_free((void *)p);
    judge(PN_D_MEM_RW, bad);
    out("        测了 %u KB，%lld ms\n", (unsigned)(n / 256), plat_now_ms() - t0);
}

/* ---------- 引脚 ---------- */

static void pins(void)
{
    static const struct { uint8_t gpio; const char *name, *dir; } t[] = {
#define ROW(g, n, d) { g, n, d },
        BSP_P4_PIN_TABLE(ROW)
#undef ROW
    };
    out("脚  名字            表里方向  现在：输入 输出 上拉 下拉 电平（没开输入的读出来总是 0）\n");
    for (size_t i = 0; i < PN_ARRAY_LEN(t); i++) {
        gpio_io_config_t c;
        if (gpio_get_io_config(t[i].gpio, &c) == ESP_OK) {
            out("%2d  %-14s  %-8s        %d    %d    %d    %d    %d\n", t[i].gpio, t[i].name, t[i].dir, c.ie, c.oe, c.pu, c.pd,
                gpio_get_level(t[i].gpio));
        }
    }
}

/* ---------- 键 ---------- */

static void one_key(pn_key_t k, pn_diag_idx_t item)
{
    out("%s（10 秒内）\n", PN_DIAG[item].ask);
    const uint8_t me = (uint8_t)BIT(k);
    int64_t t0 = plat_now_ms(), first = 0, last = 0;
    uint8_t other = 0, was = 0;
    int edges = 0;
    bool boot_low = false;
    /* 1 ms 看一次原始电平。松开后再看 100 ms，把弹跳都数进去 */
    while (first ? (was & me) || plat_now_ms() - last < 100 : plat_now_ms() - t0 < KEY_WAIT_MS) {
        const uint8_t now = bsp_keys_raw();
        other |= now & (uint8_t)~me;
        boot_low |= (now & me) && gpio_get_level(BSP_P4_BOOT_N) == 0;
        if ((now ^ was) & me) {
            last = plat_now_ms();
            first = first ? first : last;
            edges++;
        }
        was = now;
        ms(1);
    }
    if (!first) {
        out("        没按，跳过\n");
        return;
    }
    judge(item, (double)(last - first));
    out("        电平翻了 %d 次（不抖是 2 次）%s\n", edges, other ? "；别的键也跟着动了，查短路" : "");
    if (k == PN_KEY_AI) {
        judge(PN_D_KEY_AI_BOOT, boot_low);
    }
}

static void keys(void)
{
    out("左键别按超过 5 秒：硬件 6–9 秒会强制断电\n");
    one_key(PN_KEY_LEFT, PN_D_KEY_LEFT);
    one_key(PN_KEY_RIGHT, PN_D_KEY_RIGHT);
    one_key(PN_KEY_AI, PN_D_KEY_AI);
}

/* ---------- 灯、马达 ---------- */

static void leds(void)
{
    static const pn_diag_idx_t item[PN_LED_COUNT] = { [PN_LED_LEFT] = PN_D_LED_LEFT, [PN_LED_RIGHT] = PN_D_LED_RIGHT, [PN_LED_REC] = PN_D_LED_REC };
    static const struct { pn_led_mode_t m; const char *name; uint16_t ms; } mode[] = {
        { PN_LED_BREATH, "呼吸（录音中）", 4000 }, { PN_LED_BLINK, "慢闪（等你按）", 4500 }, { PN_LED_RING, "来电", 3600 },
    };
    for (int i = 0; i < PN_LED_COUNT; i++) {
        bsp_led((pn_led_t)i, PN_LED_ON);
        ask(item[i]);
        bsp_led((pn_led_t)i, PN_LED_OFF);
    }
    for (size_t k = 0; k < PN_ARRAY_LEN(mode); k++) {
        out("三颗一起：%s\n", mode[k].name);
        for (int i = 0; i < PN_LED_COUNT; i++) {
            bsp_led((pn_led_t)i, mode[k].m);
        }
        ms(mode[k].ms);
    }
    for (int i = 0; i < PN_LED_COUNT; i++) {
        bsp_led((pn_led_t)i, PN_LED_OFF);
        bsp_led((pn_led_t)i, PN_LED_PULSE);
    }
    out("最后闪一下\n");
}

static void motor(void)
{
    static const char *const name[PN_HAP_COUNT] = {
        [PN_HAP_TICK] = "轻点 40", [PN_HAP_STEP] = "满 3 秒 30/60/30", [PN_HAP_SOFT] = "来了一张卡 120", [PN_HAP_EDGE] = "到底了 40/60/40",
        [PN_HAP_START] = "开始录音 60/80/60", [PN_HAP_END] = "结束 90", [PN_HAP_DONE] = "办好了 50/80/140", [PN_HAP_LONG] = "危险动作 400",
        [PN_HAP_RING] = "来电 400/600 循环，3 秒后停", [PN_HAP_URGENT] = "对方有急事 200/120/200",
    };
    bsp_haptic(PN_HAP_DONE);
    ask(PN_D_MOTOR_FEEL);
    for (int h = PN_HAP_NONE + 1; h < PN_HAP_COUNT; h++) {
        out("%s\n", name[h]);
        bsp_haptic((pn_haptic_t)h);
        ms(h == PN_HAP_RING ? 3200 : 1200);
        bsp_haptic(PN_HAP_NONE);
        ms(400);
    }
}

/* ---------- 电池、电源 ---------- */

static void battery(void)
{
    judge(PN_D_PWR_VBAT, bsp_batt_read_mv());
    out("看 15 秒。可以插拔充电座；拔 USB 这边会断，改用 TP103 串口看\n");
    out("秒   电池 mV  开路 mV  电量  档  外电  没装电池  片内 ℃\n");
    for (int i = 0; i < 15; i++) {
        bsp_batt_t b;
        bsp_batt_get(&b);
        out("%2d   %5d    %5d    %3d%%  T%d  %s    %s      %d\n", i, bsp_batt_read_mv(), b.ocv_mv, b.pct, b.tier + 1, b.ext ? "有" : "无",
            b.absent ? "是" : "否", b.temp_c);
        ms(1000);
    }
}

/* 一组脚是不是都读到同一个电平。这些脚靠外面的上拉，上拉接在要测的那一路电源上 */
static bool all(uint64_t mask, int level)
{
    bool ok = true;
    for (; mask; mask &= mask - 1) {
        ok &= gpio_get_level(__builtin_ctzll(mask)) == level;
    }
    return ok;
}

static void rails_auto(void)
{
    const uint64_t sd = BIT64(BSP_P4_SD_D0) | BIT64(BSP_P4_SD_D1) | BIT64(BSP_P4_SD_D2) | BIT64(BSP_P4_SD_D3) | BIT64(BSP_P4_SD_CMD);
    const uint64_t tp = BIT64(BSP_P4_TP_SDA) | BIT64(BSP_P4_TP_SCL);
    as_input(sd | tp);
    gpio_set_level(BSP_P4_SD_PWR_EN_N, 0);
    ms(50);
    say(all(sd, 1), "录音盘 3.25 V 开：D0–D3、CMD 的上拉都读到高");
    gpio_set_level(BSP_P4_SD_PWR_EN_N, 1);
    ms(150);
    say(all(sd, 0), "录音盘 3.25 V 关：150 ms 后都掉到低");
    const int e = bsp_rail(BSP_RAIL_DISP_1V8, true);
    if (e != PN_OK) {
        out("屏 1.8 V 没开：%d（电池太低时不让开屏）\n", e);
        return;
    }
    ms(20);
    say(all(tp, 1), "屏 1.8 V 开：触摸 I2C 两根上拉都读到高");
    bsp_rail(BSP_RAIL_DISP_1V8, false);
    ms(200);
    say(all(tp, 0), "屏 1.8 V 关：200 ms 后都掉到低");
}

static void rails(void)
{
    rails_auto();
    out("下面拿表量，按任意键走下一步\n");
    out("量 J1 第 2 脚，应是 1.8 V\n");
    bsp_rail(BSP_RAIL_DISP_1V8, true);
    in_key(120000);
    out("量 J1 第 24 脚，应是 3.0 V\n");
    bsp_rail(BSP_RAIL_DISP_3V0, true);
    in_key(120000);
    bsp_rail(BSP_RAIL_DISP_3V0, false);
    bsp_rail(BSP_RAIL_DISP_1V8, false);
    out("量录音盘的 C902，应是 3.25 V\n");
    gpio_set_level(BSP_P4_SD_PWR_EN_N, 0);
    in_key(120000);
    gpio_set_level(BSP_P4_SD_PWR_EN_N, 1);
    out("都关了\n");
}

/* ---------- NFC ---------- */

static void nfc(void)
{
    uint8_t b[16];
    const int e = bsp_nfc_read(0, b);
    judge(PN_D_NFC_TAG, e == PN_OK ? b[0] : -1);
    if (e != PN_OK) {
        return;
    }
    judge(PN_D_NFC_FORMAT, b[12] == 0xE1 && b[13] == 0x10 && b[14] == 0x6D);
    out("        UID %02X%02X%02X%02X%02X%02X%02X，能力容器 %02X %02X %02X %02X\n", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[12], b[13],
        b[14], b[15]);
    judge(PN_D_NFC_RW, bsp_nfc_rw_check());
}

static void nfc_phone(void)
{
    nfc();
    int e = bsp_nfc_url(PHONE_URL);
    e = e == PN_OK ? bsp_nfc_sync(5000) : e;
    say(e == PN_OK, "写入网址并读回");
    out("里面写的是 " PHONE_URL "\n");
    ask(PN_D_NFC_PHONE);
    e = bsp_nfc_url("");
    e = e == PN_OK ? bsp_nfc_sync(5000) : e;
    say(e == PN_OK, "清掉");
}

/* ---------- C6：不经过 SDIO，只看复位线、启动线和串口 ---------- */

/* 复位 C6，听它的 ROM 说什么。download = 复位时按住启动脚 */
static bool c6_boot(bool download, const char *expect)
{
    static char s[1024];
    gpio_set_level(BSP_P4_C6_BOOT_WAKE, !download);
    gpio_set_level(BSP_P4_C6_CHIP_PU, 0);
    ms(C6_RESET_MS);
    uart_flush_input(C6_UART);
    gpio_set_level(BSP_P4_C6_CHIP_PU, 1);
    ms(C6_HOLD_MS);
    gpio_set_level(BSP_P4_C6_BOOT_WAKE, 1);
    const int n = uart_read_bytes(C6_UART, s, sizeof s - 1, pdMS_TO_TICKS(1000));
    s[n > 0 ? n : 0] = 0;
    for (char *p = s; *p; p++) {
        *p = *p == '\n' || (*p >= ' ' && *p < 0x7F) ? *p : ' ';
    }
    s[300] = 0;                         /* 抬头就这么长，后面是固件自己的日志 */
    out("%s\n", s[0] ? s : "（什么都没收到）");
    return strstr(s, expect) != NULL;
}

static void c6(void)
{
    /* 两只都只拉低、不推高。先置高（放开）再切方向，不会误碰 C6 */
    const uint64_t lines = BIT64(BSP_P4_C6_BOOT_WAKE) | BIT64(BSP_P4_C6_CHIP_PU);
    const gpio_config_t od = { .pin_bit_mask = lines, .mode = GPIO_MODE_INPUT_OUTPUT_OD };
    gpio_set_level(BSP_P4_C6_BOOT_WAKE, 1);
    gpio_set_level(BSP_P4_C6_CHIP_PU, 1);
    gpio_config(&od);
    const uart_config_t u = { .baud_rate = 115200, .data_bits = UART_DATA_8_BITS, .stop_bits = UART_STOP_BITS_1, .source_clk = UART_SCLK_DEFAULT };
    ESP_ERROR_CHECK_WITHOUT_ABORT(uart_driver_install(C6_UART, 2048, 0, 0, NULL, 0));
    ESP_ERROR_CHECK_WITHOUT_ABORT(uart_param_config(C6_UART, &u));
    ESP_ERROR_CHECK_WITHOUT_ABORT(uart_set_pin(C6_UART, BSP_P4_C6_U0RXD, BSP_P4_C6_U0TXD, -1, -1));
    judge(PN_D_C6_RESET, c6_boot(false, "ESP-ROM"));       /* 复位后 ROM 会在串口上报家门 */
    judge(PN_D_C6_DL, c6_boot(true, "DOWNLOAD"));
    c6_boot(false, "ESP-ROM");          /* 放回正常 */
    uart_driver_delete(C6_UART);
}

/* ---------- 睡眠、重启、关机 ---------- */

static void light(void)
{
    out("轻睡 10 秒，按任意键、插拔充电座都能提前叫醒。USB 串口会断，醒来重新打开\n");
    ms(300);
    esp_sleep_enable_timer_wakeup(10 * 1000000ULL);
    bsp_light_sleep_arm();
    const int64_t t0 = plat_now_ms();
    const esp_err_t e = esp_light_sleep_start();
    const bool by_c6 = bsp_light_sleep_done();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
    out("%s，睡了 %lld ms，叫醒来源位图 %#lx%s\n", e == ESP_OK ? "醒了" : esp_err_to_name(e), plat_now_ms() - t0,
        (unsigned long)esp_sleep_get_wakeup_causes(), by_c6 ? "，C6 的线是高的" : "");
}

static void deep(void)
{
    if (!sure("深睡 20 秒，按任意键能提前叫醒。醒来等于重启，开头会说是谁叫醒的")) {
        return;
    }
    esp_sleep_enable_timer_wakeup(20 * 1000000ULL);
    bsp_quiet_for_deep_sleep();
    bsp_deep_sleep_arm();
    esp_deep_sleep_start();
}

static void shipped(void)
{
    const bool on = bsp_shipped();
    if (sure(on ? "现在有出厂标志（正式固件开机要长按 2.2 秒）。清掉？" : "现在没有出厂标志（按一下就开机）。置上？")) {
        out("%s\n", bsp_set_shipped(!on) == ESP_OK ? "改好了，重启后生效" : "没写进去");
    }
}

static void restart(void)
{
    if (sure("重启。起来后应该写着「软件重启」")) {
        bsp_reboot("点亮工程");
    }
}

static void download(void)
{
    if (sure("进 ROM 下载模式。没加 3.3 kΩ 的板可能一进去就断电（调研 08 §3.20）")) {
        bsp_download_mode();
    }
}

static void power_off(void)
{
    if (sure("关机（最后做）。应马上断电；左键灯快闪 = 没断成，按住左键 7.5 秒强断")) {
        bsp_power_off(PN_OFF_FACTORY);
    }
}

/* ---------- 菜单 ---------- */

static void quick(void)
{
    chip();
    flash();
    memory();
    judge(PN_D_PWR_VBAT, bsp_batt_read_mv());
    rails_auto();
    nfc();
    c6();
    out("自动的跑完了\n");
}

static const struct { char key; const char *name; void (*fn)(void); } k_menu[] = {
    { 'a', "自动的全跑一遍：主控、闪存、内存、电源开关、NFC、C6", quick },
    { 'p', "每只脚现在的样子", pins },
    { 'k', "三颗键", keys },
    { 'l', "三颗灯", leds },
    { 'm', "马达，各种振法", motor },
    { 'b', "电池和外电", battery },
    { 'v', "屏、录音盘的电源，拿表量", rails },
    { 'n', "NFC：写网址，拿手机碰", nfc_phone },
    { 'c', "C6：复位、进下载模式", c6 },
    { 's', "轻睡", light },
    { 'd', "深睡", deep },
    { 'f', "出厂标志", shipped },
    { 'r', "重启", restart },
    { 'x', "进 ROM 下载模式", download },
    { 'q', "关机", power_off },
};

void menu_show(void)
{
    for (size_t i = 0; i < PN_ARRAY_LEN(k_menu); i++) {
        out("  %c  %s\n", k_menu[i].key, k_menu[i].name);
    }
    out("> ");
}

void menu_run(char key)
{
    for (size_t i = 0; i < PN_ARRAY_LEN(k_menu); i++) {
        if (k_menu[i].key == key) {
            out("%c %s\n", key, k_menu[i].name);
            k_menu[i].fn();
            return;
        }
    }
    out("\n");
    menu_show();
}
