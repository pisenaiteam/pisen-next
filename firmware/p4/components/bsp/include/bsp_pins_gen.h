/* 由 firmware/tools/gen_pins.py 从 firmware/tools/v3_pins.json 生成，不要手改。
 * 数据：V3 主板（2026-12-10 网表），2026-12-16。 */
#pragma once

#define BSP_P4_PINMAP_SHA256 "9b988c209d4cd88e29ac23cfdf2a2b30a1f4fa64f3aee391b69627d491ebdeba"

/* 名字 = 网名去掉 _P4 后缀。带「1.8 V」的脚高电平门限 1.35 V，别接 3.3 V 的东西；其余是 3.25 V 域。 */
#define BSP_P4_KEY_L_N         0  /* 正面左键 SW1（兼电源键）读入；低=按下；禁 gpio_reset_pin */
#define BSP_P4_KEY_R_N         1  /* 正面右键 SW2；低=按下 */
#define BSP_P4_KEY_AI_N        2  /* 侧边 AI 键 SW3（在机顶软排线上，J7.9）；低=按下 */
#define BSP_P4_NC_P4_GPIO3     3  /* 空脚（旧板是 PWR_INT_N，V3 删掉） */
#define BSP_P4_NC_P4_GPIO4     4  /* 空脚 */
#define BSP_P4_NC_P4_GPIO5     5  /* 空脚 */
#define BSP_P4_ELV_CTRL        6  /* 屏电源 U8（TPS65632）CTRL：使能 ELVDD/ELVSS，并用上升沿个数设 ELVSS；高=开；沿数编程；禁 gpio_reset_pin */
#define BSP_P4_C6_WAKE_HOST    7  /* C6 叫醒 P4；高=有事；禁 gpio_reset_pin */
#define BSP_P4_PWR_KILL        8  /* 关机：拉高 → Q6 把自保持节点拉到地 → 主轨断；高=关机（旧板是低=关机）；禁 gpio_reset_pin */
#define BSP_P4_CHG_PGOOD_N     9  /* 有没有外部电（BQ24072 PGOOD，开漏）；低=有外部电 */
#define BSP_P4_MOTOR_EN       10  /* 马达低边管 Q2 栅极；高=转；禁 gpio_reset_pin */
#define BSP_P4_DISP_EN        11  /* 屏 1.8 V（U9 TLV75518）使能：屏 VDDI 和触摸 IO 电源；高=开；禁 gpio_reset_pin */
#define BSP_P4_C6_U0RXD       12  /* P4 发 → C6 串口收（烧 C6、收 C6 日志）；空闲高 */
#define BSP_P4_C6_U0TXD       13  /* P4 收 ← C6 串口发；空闲高 */
#define BSP_P4_DISP_VCI_EN    14  /* 屏 3.0 V（U22 TLV75530）使能：屏 VCI 和触摸 AVDD；高=开；禁 gpio_reset_pin */
#define BSP_P4_C6_CHIP_PU     15  /* C6 复位；低=复位 */
#define BSP_P4_BAT_ADC        16  /* 电池电压（×3 分压）；模拟；1.8 V */
#define BSP_P4_LCD_RESX       17  /* 屏复位；低=复位；1.8 V；禁 gpio_reset_pin */
#define BSP_P4_NC_P4_GPIO18   18  /* 空脚；1.8 V */
#define BSP_P4_NC_P4_GPIO19   19  /* 空脚；1.8 V */
#define BSP_P4_AMP_SD         20  /* 功放 U30 SD_MODE（关断 + 声道选择）；高=工作（取左右平均），低=关断；1.8 V；禁 gpio_reset_pin */
#define BSP_P4_PDM_CLK        21  /* 4 颗麦的公共时钟；时钟；1.8 V */
#define BSP_P4_PDM_DATA0      22  /* 机底两颗麦：MK1（L/R 接地）+ MK2（L/R 接 VDD）；数据；1.8 V；禁 gpio_reset_pin */
#define BSP_P4_PDM_DATA1      23  /* 侧面两颗麦：MK3（L/R 接地）+ MK4（L/R 接 VDD）；数据；1.8 V；禁 gpio_reset_pin */
#define BSP_P4_SD_PWR_EN_N    24  /* SD NAND 电源开关 Q4 栅极；低=开 */
#define BSP_P4_NFC_SCL        25  /* NFC I2C 时钟；开漏 */
#define BSP_P4_NFC_SDA        26  /* NFC I2C 数据；开漏 */
#define BSP_P4_LED_R_N        27  /* 右键灯 D8；低=亮 */
#define BSP_P4_SDIO_CLK       28  /* C6 SDIO 时钟；时钟 */
#define BSP_P4_SDIO_CMD       29  /* C6 SDIO 命令 */
#define BSP_P4_SDIO_D0        30  /* C6 SDIO 数据 0 */
#define BSP_P4_SDIO_D1        31  /* C6 SDIO 数据 1（兼 SDIO 中断线） */
#define BSP_P4_SDIO_D2        32  /* C6 SDIO 数据 2 */
#define BSP_P4_SDIO_D3        33  /* C6 SDIO 数据 3 */
#define BSP_P4_C6_BOOT_WAKE   34  /* 接 C6 GPIO9，两个用途：① C6 轻睡时拉低约 20 ms 叫醒它；② 拉低 + 复位 C6 = C6 进下载模式；低=叫醒 C6 / 配合复位进下载 */
#define BSP_P4_BOOT_N         35  /* P4 启动方式绑带（TP105；AI 键按下也会拉低）；低=下载模式 */
#define BSP_P4_STRAP36        36  /* P4 启动绑带，必须为 1；高 */
#define BSP_P4_U0TXD          37  /* P4 串口 0 发（TP103）；空闲高 */
#define BSP_P4_U0RXD          38  /* P4 串口 0 收（TP104）；空闲高 */
#define BSP_P4_SD_D0          39  /* SD NAND 数据 0；禁 gpio_reset_pin */
#define BSP_P4_SD_D1          40  /* SD NAND 数据 1；禁 gpio_reset_pin */
#define BSP_P4_SD_D2          41  /* SD NAND 数据 2；禁 gpio_reset_pin */
#define BSP_P4_SD_D3          42  /* SD NAND 数据 3；禁 gpio_reset_pin */
#define BSP_P4_SD_CLK         43  /* SD NAND 时钟；时钟；禁 gpio_reset_pin */
#define BSP_P4_SD_CMD         44  /* SD NAND 命令；禁 gpio_reset_pin */
#define BSP_P4_LED_L_N        45  /* 左键灯 D7；低=亮 */
#define BSP_P4_NC_P4_GPIO46   46  /* 空脚 */
#define BSP_P4_LED_REC_N      47  /* 录音灯 D9；低=亮 */
#define BSP_P4_I2S_DOUT       48  /* 功放数据；数据 */
#define BSP_P4_TP_SDA         49  /* 触摸 I2C 数据（上拉到屏的 1.8 V）；开漏；1.8 V；禁 gpio_reset_pin */
#define BSP_P4_TP_SCL         50  /* 触摸 I2C 时钟；开漏；1.8 V；禁 gpio_reset_pin */
#define BSP_P4_TP_INT         51  /* 触摸中断；低（下降沿，极性待触摸规格书确认）；1.8 V；禁 gpio_reset_pin */
#define BSP_P4_TP_RST         52  /* 触摸复位；低=复位；1.8 V；禁 gpio_reset_pin */
#define BSP_P4_I2S_BCLK       53  /* 功放位时钟；时钟；1.8 V */
#define BSP_P4_I2S_WS         54  /* 功放左右时钟；时钟；1.8 V */

/* 不许对这 21 只脚调 gpio_reset_pin()：IDF 6.1 的实现会打开内部 45 kΩ 上拉
 * （esp_driver_gpio/src/gpio.c L496–515）。GPIO8 被拉上去就整机关机。逐脚后果见调研 08 §2.3。 */
#define BSP_P4_NO_RESET_MASK   0x1E1F8000D24DC1ULL
#define BSP_P4_1V8_MASK        0x7E000000FF0000ULL

/* 空脚：启动早期一律输出低，免得悬空输入耗电 */
#define BSP_P4_SPARE_MASK      0x004000000C0038ULL

/* 全部 55 只脚：X(GPIO 号, 名字, 方向)。点亮和自检时打印用 */
#define BSP_P4_PIN_TABLE(X) \
    X(0, "KEY_L_N", "in") \
    X(1, "KEY_R_N", "in") \
    X(2, "KEY_AI_N", "in") \
    X(3, "NC_P4_GPIO3", "none") \
    X(4, "NC_P4_GPIO4", "none") \
    X(5, "NC_P4_GPIO5", "none") \
    X(6, "ELV_CTRL", "out") \
    X(7, "C6_WAKE_HOST", "in") \
    X(8, "PWR_KILL", "out") \
    X(9, "CHG_PGOOD_N", "in") \
    X(10, "MOTOR_EN", "out") \
    X(11, "DISP_EN", "out") \
    X(12, "C6_U0RXD", "out") \
    X(13, "C6_U0TXD", "in") \
    X(14, "DISP_VCI_EN", "out") \
    X(15, "C6_CHIP_PU", "od_out") \
    X(16, "BAT_ADC", "ain") \
    X(17, "LCD_RESX", "out") \
    X(18, "NC_P4_GPIO18", "none") \
    X(19, "NC_P4_GPIO19", "none") \
    X(20, "AMP_SD", "out") \
    X(21, "PDM_CLK", "out") \
    X(22, "PDM_DATA0", "in") \
    X(23, "PDM_DATA1", "in") \
    X(24, "SD_PWR_EN_N", "out") \
    X(25, "NFC_SCL", "out") \
    X(26, "NFC_SDA", "io") \
    X(27, "LED_R_N", "out") \
    X(28, "SDIO_CLK", "out") \
    X(29, "SDIO_CMD", "io") \
    X(30, "SDIO_D0", "io") \
    X(31, "SDIO_D1", "io") \
    X(32, "SDIO_D2", "io") \
    X(33, "SDIO_D3", "io") \
    X(34, "C6_BOOT_WAKE", "od_out") \
    X(35, "BOOT_N", "in") \
    X(36, "STRAP36", "in") \
    X(37, "U0TXD", "out") \
    X(38, "U0RXD", "in") \
    X(39, "SD_D0", "io") \
    X(40, "SD_D1", "io") \
    X(41, "SD_D2", "io") \
    X(42, "SD_D3", "io") \
    X(43, "SD_CLK", "out") \
    X(44, "SD_CMD", "io") \
    X(45, "LED_L_N", "out") \
    X(46, "NC_P4_GPIO46", "none") \
    X(47, "LED_REC_N", "out") \
    X(48, "I2S_DOUT", "out") \
    X(49, "TP_SDA", "io") \
    X(50, "TP_SCL", "out") \
    X(51, "TP_INT", "in") \
    X(52, "TP_RST", "out") \
    X(53, "I2S_BCLK", "out") \
    X(54, "I2S_WS", "out")
