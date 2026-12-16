/* 由 protocol/gen_diag.py 生成，不要手改。 */
#include "pn_diag_gen.h"
#include <math.h>
#include <string.h>

const char *const PN_DIAG_GROUPS[PN_DIAG_GROUP_N] = { "主控和内存", "固件和分区", "供电和开关机", "录音盘", "无线芯片", "时钟和温度", "NFC 名片", "麦克风", "喇叭", "按键、灯、振动", "屏和触摸", "天线和信号", "USB", "连手机和网络", "老化" };
const char *const PN_LAYER_NAMES[PNE_LAYER__N] = { "", "硬件", "背夹程序", "蓝牙", "手机 App", "网络", "第三方服务", "没配置", "等人操作" };

#define S(x) (1u << PNE_DIAG_SUITE_##x)
const pn_diag_def_t PN_DIAG[PN_DIAG_N] = {
    [PN_D_CHIP_REV] = { .id = "chip.rev", .name = "主控版本", .unit = "", .why = "贴了 v3.0 以前的老批次主控：深睡时引脚保持不住，别的功能能用。", .lo = 300.0f, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY), .group = 0, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_CHIP_STRAP] = { .id = "chip.strap", .name = "启动脚", .unit = "", .why = "AI 键卡住，或 R504 没焊好。下次开机会停在下载模式，黑屏像死机。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY), .group = 0, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_CHIP_CRASH] = { .id = "chip.crash", .name = "上次没有死机", .unit = "", .why = "上次是程序死机或卡住被强制重启，不是零件坏。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(AGING), .group = 0, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_CHIP_BROWNOUT] = { .id = "chip.brownout", .name = "上次没有掉电", .unit = "", .why = "主电源掉过：屏满亮、大音量、Wi-Fi 同时开拉垮了 U4，或电池快没电。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(AGING), .group = 0, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_CHIP_TEMP] = { .id = "chip.temp", .name = "主控温度", .unit = "℃", .why = "刚上电就比室温高 10 ℃ 以上：某一路电源短路在发热。", .lo = -INFINITY, .hi = INFINITY, .ms = 2, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(AGING), .group = 5, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MEM_SIZE] = { .id = "mem.size", .name = "大内存容量", .unit = "MB", .why = "主控里的大内存没认出来：它的 1.8 V 没起来，或主控虚焊。", .lo = 16.0f, .hi = 16.0f, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(AGING), .group = 0, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MEM_RW] = { .id = "mem.rw", .name = "大内存读写", .unit = "", .why = "大内存有坏位，表现是随机花屏、随机重启。", .lo = 0.0f, .hi = 0.0f, .ms = 600, .suites = S(FULL) | S(FACTORY) | S(AGING), .needs = { PN_D_MEM_SIZE }, .n_needs = 1, .group = 0, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MEM_HEAP] = { .id = "mem.heap", .name = "小内存剩余", .unit = "KB", .why = "片内内存快用完：有模块没还内存，或大缓冲没放到 PSRAM。", .lo = -INFINITY, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(AGING), .group = 0, .by = 0, .basis = 2, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_CHIP_UART] = { .id = "chip.uart", .name = "调试串口", .unit = "", .why = "主控串口 0 的焊盘没接通，救机时看不到启动日志。", .ask = "请让工装短接 TP103 和 TP104", .ask_kind = 0, .lo = 0.0f, .hi = 0.0f, .ms = 50, .suites = S(FACTORY), .group = 0, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_FLASH_ID] = { .id = "flash.id", .name = "固件闪存型号", .unit = "", .why = "U2 贴了别的型号。能开机就不耽误用，但要确认料没换错。", .lo = 737304.0f, .hi = 737304.0f, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY), .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_FLASH_QE] = { .id = "flash.qe", .name = "闪存四线模式", .unit = "", .why = "四线没开，机器能用但读固件慢。多半是镜像没按 QIO 编。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY), .needs = { PN_D_FLASH_ID }, .n_needs = 1, .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_FLASH_RW] = { .id = "flash.rw", .name = "固件闪存读写", .unit = "", .why = "U2 写坏或虚焊：设置存不住，升级会失败。", .lo = 0.0f, .hi = 0.0f, .ms = 100, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_FLASH_ID }, .n_needs = 1, .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_FW_PARTS] = { .id = "fw.parts", .name = "分区表", .unit = "", .why = "只换了固件、没烧配套的分区表。接着用会写坏数据。", .lo = 0.0f, .hi = 0.0f, .ms = 5, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(STORAGE), .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_FW_ASSETS] = { .id = "fw.assets", .name = "字库和图片", .unit = "", .why = "字库没烧，或和固件不是一套：屏上会缺字、出方框。", .lo = 1.0f, .hi = INFINITY, .ms = 200, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_FW_PARTS }, .n_needs = 1, .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_FW_TRIAL] = { .id = "fw.trial", .name = "新版本已转正", .unit = "", .why = "刚升级的版本还没确认，再重启一次会退回旧版。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(FULL) | S(FACTORY), .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_NVS_OPEN] = { .id = "nvs.open", .name = "设置区", .unit = "", .why = "设置区坏了，多半是写到一半断电。重建后要重新绑定手机。", .lo = 1.0f, .hi = INFINITY, .ms = 5, .suites = S(QUICK) | S(FULL) | S(FACTORY), .needs = { PN_D_FW_PARTS }, .n_needs = 1, .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_DATA_MOUNT] = { .id = "data.mount", .name = "待办日程小盘", .unit = "", .why = "存待办、日程、录音目录的小盘坏了。连上手机会重新同步回来。", .lo = 1.0f, .hi = INFINITY, .ms = 60, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(STORAGE), .needs = { PN_D_FW_PARTS }, .n_needs = 1, .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_DATA_RW] = { .id = "data.rw", .name = "小盘读写", .unit = "", .why = "小盘写不进去，多半是写满了。", .lo = 0.0f, .hi = 0.0f, .ms = 150, .suites = S(FULL) | S(FACTORY) | S(STORAGE), .needs = { PN_D_DATA_MOUNT }, .n_needs = 1, .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_FAC_ID] = { .id = "fac.id", .name = "设备编号", .unit = "", .why = "没走过产线写号，或写号后擦过设置区。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY), .needs = { PN_D_NVS_OPEN }, .n_needs = 1, .group = 1, .by = 0, .basis = 0, .layer = PNE_LAYER_CONFIG },
    [PN_D_PWR_VBAT] = { .id = "pwr.vbat", .name = "电池电压", .unit = "mV", .why = "一直是 0：R218 断了。一直 4.2 V 上下：R219 断了或没装电池。", .lo = 3000.0f, .hi = 4300.0f, .ms = 20, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(AGING), .group = 2, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_PWR_EXT] = { .id = "pwr.ext", .name = "有没有接电源", .unit = "", .why = "没插线却一直是 1：R606 没焊好，或 U4 的 PGOOD 对地短路。", .lo = 0.0f, .hi = 1.0f, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(AGING), .group = 2, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_PWR_BATT_IN] = { .id = "pwr.batt_in", .name = "电池装着没有", .unit = "mV", .why = "电池没焊，或焊盘 BTP1、BTP2 虚焊。", .lo = -INFINITY, .hi = 300.0f, .ms = 2000, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_PWR_VBAT, PN_D_PWR_EXT }, .n_needs = 2, .group = 2, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_KEY_STUCK] = { .id = "key.stuck", .name = "没有键卡住", .unit = "", .why = "哪颗键卡住看后面的原始值：左 SW1、右 SW2、AI 键 SW3 或软排线 J7。", .lo = 0.0f, .hi = 0.0f, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY), .group = 9, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SD_MOUNT] = { .id = "sd.mount", .name = "录音盘在不在", .unit = "MB", .why = "U3 虚焊，Q4 没给电，或上次断电没放够 100 ms。", .lo = 460.0f, .hi = 500.0f, .ms = 250, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(STORAGE) | S(AGING), .group = 3, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SD_RW] = { .id = "sd.rw", .name = "录音盘读写", .unit = "", .why = "数据线时序不够或供电被拉低。也可能是盘有坏块。", .lo = 0.0f, .hi = 0.0f, .ms = 2500, .suites = S(FULL) | S(FACTORY) | S(STORAGE) | S(AGING), .needs = { PN_D_SD_MOUNT }, .n_needs = 1, .group = 3, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SD_SPEED_W] = { .id = "sd.speed_w", .name = "录音盘写速度", .unit = "MB/s", .why = "四根数据线里有断的，退成了一根；或盘老化。", .lo = 4.0f, .hi = INFINITY, .ms = 1, .suites = S(FULL) | S(FACTORY) | S(STORAGE), .needs = { PN_D_SD_RW }, .n_needs = 1, .group = 3, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SD_SPEED_R] = { .id = "sd.speed_r", .name = "录音盘读速度", .unit = "MB/s", .why = "同写速度：数据线断了几根，或频率没升上去。", .lo = 8.0f, .hi = INFINITY, .ms = 1, .suites = S(FULL) | S(FACTORY) | S(STORAGE), .needs = { PN_D_SD_RW }, .n_needs = 1, .group = 3, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SD_SYNC] = { .id = "sd.sync", .name = "存一次要多久", .unit = "ms", .why = "盘内部在整理，偶尔慢。一直慢就是快写满或老化了。", .lo = -INFINITY, .hi = 100.0f, .ms = 3000, .suites = S(STORAGE), .needs = { PN_D_SD_RW }, .n_needs = 1, .group = 3, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SD_FS] = { .id = "sd.fs", .name = "录音盘文件完整", .unit = "", .why = "录到一半断电，有没收尾的文件。不是盘坏，修一下就好。", .lo = 0.0f, .hi = 0.0f, .ms = 1500, .suites = S(FULL) | S(STORAGE), .needs = { PN_D_SD_MOUNT }, .n_needs = 1, .group = 3, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_SD_FREE] = { .id = "sd.free", .name = "录音盘剩余空间", .unit = "MB", .why = "录音快把盘占满了。", .lo = 50.0f, .hi = INFINITY, .ms = 200, .suites = S(FULL) | S(STORAGE), .needs = { PN_D_SD_MOUNT }, .n_needs = 1, .group = 3, .by = 0, .basis = 2, .layer = PNE_LAYER_USER },
    [PN_D_SD_OFF] = { .id = "sd.off", .name = "录音盘断得了电", .unit = "", .why = "Q4 关不断，或数据线还挂着上拉在给它倒灌电。待机会多耗电。", .lo = 1.0f, .hi = INFINITY, .ms = 300, .suites = S(FACTORY) | S(STORAGE), .needs = { PN_D_SD_MOUNT }, .n_needs = 1, .group = 3, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SD_CYCLE] = { .id = "sd.cycle", .name = "录音盘反复上电", .unit = "次", .why = "偶尔认不到：断电放得不够干净，盘的状态乱了。", .lo = 10.0f, .hi = 10.0f, .ms = 4000, .suites = S(FACTORY) | S(STORAGE), .needs = { PN_D_SD_OFF }, .n_needs = 1, .group = 3, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_C6_BOOT] = { .id = "c6.boot", .name = "无线芯片起来了", .unit = "ms", .why = "U20 没供电、固件是空的，或 SDIO 线虚焊。录音和界面照常用。", .lo = -INFINITY, .hi = 2000.0f, .ms = 300, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(RADIO) | S(CHAIN) | S(AGING), .group = 4, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_C6_FW] = { .id = "c6.fw", .name = "两颗芯片版本配套", .unit = "", .why = "只升级了其中一颗。连手机、连 Wi-Fi 可能时好时坏。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(RADIO) | S(CHAIN) | S(AGING), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 4, .by = 1, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_C6_CRASH] = { .id = "c6.crash", .name = "无线芯片上次没死机", .unit = "", .why = "C6 的程序死机过，或发射时供电被拉垮。期间手机会断一下。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(RADIO) | S(AGING), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 4, .by = 1, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_C6_SDIO_ECHO] = { .id = "c6.sdio.echo", .name = "两颗芯片之间的线", .unit = "包", .why = "SDIO 六根线里有虚焊，或取样沿没设对。", .lo = 0.0f, .hi = 0.0f, .ms = 1500, .suites = S(FULL) | S(FACTORY) | S(RADIO) | S(AGING), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 4, .by = 1, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_C6_SDIO_FAST] = { .id = "c6.sdio.fast", .name = "两颗芯片之间跑快档", .unit = "包", .why = "线通但余量不够。锁在 20 MHz 照样能用，只是传录音慢些。", .lo = 0.0f, .hi = 0.0f, .ms = 1000, .suites = S(FULL) | S(FACTORY) | S(RADIO), .needs = { PN_D_C6_SDIO_ECHO }, .n_needs = 1, .group = 4, .by = 1, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_C6_WAKE_P4] = { .id = "c6.wake_p4", .name = "无线芯片叫醒主控的线", .unit = "", .why = "这根线断了：熄屏后来电、消息叫不醒背夹。", .lo = 1.0f, .hi = INFINITY, .ms = 50, .suites = S(FULL) | S(FACTORY) | S(RADIO), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 4, .by = 1, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_C6_WAKE_C6] = { .id = "c6.wake_c6", .name = "主控叫醒无线芯片的线", .unit = "", .why = "这根线断了：睡醒后连不回手机，也没法给 C6 救砖。", .lo = 1.0f, .hi = INFINITY, .ms = 60, .suites = S(FULL) | S(FACTORY) | S(RADIO), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 4, .by = 1, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_C6_HEAP] = { .id = "c6.heap", .name = "无线芯片剩余内存", .unit = "KB", .why = "C6 内存快用完，Wi-Fi 和蓝牙会互相挤掉。", .lo = -INFINITY, .hi = INFINITY, .ms = 20, .suites = S(FULL) | S(RADIO) | S(AGING), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 4, .by = 1, .basis = 2, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_C6_DROP] = { .id = "c6.drop", .name = "发给手机没丢包", .unit = "包", .why = "主控没等额度就硬塞，或 C6 的发送缓冲不够。", .lo = 0.0f, .hi = 0.0f, .ms = 20, .suites = S(RADIO) | S(AGING), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 4, .by = 1, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_CLK_SRC] = { .id = "clk.src", .name = "准时钟起振", .unit = "", .why = "X3 没起振。机器能用，但离开手机久了时间会不准。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(RADIO) | S(AGING), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 5, .by = 1, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_CLK_FREQ] = { .id = "clk.freq", .name = "准时钟频率", .unit = "Hz", .why = "X3 负载电容不对或晶振坏。差 100 ppm 一天偏约 9 秒。", .lo = 32764.72f, .hi = 32771.28f, .ms = 1100, .suites = S(FULL) | S(FACTORY) | S(RADIO), .needs = { PN_D_CLK_SRC }, .n_needs = 1, .group = 5, .by = 1, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_C6_TEMP] = { .id = "c6.temp", .name = "无线芯片温度", .unit = "℃", .why = "比主控高很多：一直在满功率发射，或射频匹配不好。", .lo = -INFINITY, .hi = INFINITY, .ms = 10, .suites = S(FULL) | S(AGING), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 5, .by = 1, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_NFC_TAG] = { .id = "nfc.tag", .name = "NFC 芯片", .unit = "", .why = "U21 虚焊，或 R1105、R1106 没上拉。也可能它的地址被写坏了。", .lo = 4.0f, .hi = 4.0f, .ms = 5, .suites = S(QUICK) | S(FULL) | S(FACTORY), .group = 6, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_NFC_FORMAT] = { .id = "nfc.format", .name = "名片标签已初始化", .unit = "", .why = "标签没初始化，手机碰上去没反应。正常情况固件开机会补写。", .lo = 1.0f, .hi = INFINITY, .ms = 5, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_NFC_TAG }, .n_needs = 1, .group = 6, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_NFC_RW] = { .id = "nfc.rw", .name = "NFC 读写", .unit = "", .why = "偶尔写不进：手机正在碰它。一直写不进：U21 坏或被锁。", .lo = 0.0f, .hi = 0.0f, .ms = 40, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_NFC_TAG }, .n_needs = 1, .group = 6, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_NFC_FIELD] = { .id = "nfc.field", .name = "手机靠近能感觉到", .unit = "", .why = "手机能读出名片却没反应：R1104 或 FD 线断。都没反应：线圈没接好。", .ask = "把手机背面贴到背夹背后，停两秒再拿开", .ask_kind = 0, .lo = 1.0f, .hi = INFINITY, .ms = 6000, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_NFC_TAG, PN_D_C6_BOOT }, .n_needs = 2, .group = 6, .by = 1, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_NFC_PHONE] = { .id = "nfc.phone", .name = "手机读得到名片", .unit = "", .why = "线圈谐振偏了，或被磁铁、电池、金属壳挡住。", .ask = "用手机碰一下，手机上弹出网页提示了吗？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 6000, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_NFC_FIELD }, .n_needs = 1, .group = 6, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_ALIVE] = { .id = "mic.alive", .name = "四颗麦都有声音", .unit = "路", .why = "全没有：时钟 R620、R626 或 1.8 V 没起来。只有两路：22 或 23 脚那组断了。", .ask = "接下来十几秒请保持安静", .ask_kind = 0, .lo = 4.0f, .hi = 4.0f, .ms = 1100, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .group = 7, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_PAIR12] = { .id = "mic.pair12", .name = "机底两颗麦各管各的", .unit = "LSB", .why = "机底 MK1、MK2 有一颗没工作，它那一路是抄的邻居。", .lo = 0.5f, .hi = INFINITY, .ms = 5, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_PAIR34] = { .id = "mic.pair34", .name = "两侧的麦各管各的", .unit = "LSB", .why = "侧面 MK3、MK4 有一颗没工作，它那一路是抄的邻居。", .lo = 0.5f, .hi = INFINITY, .ms = 5, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_CH1_NOISE] = { .id = "mic.ch1.noise", .name = "麦 1 底噪（机底左）", .unit = "dBFS", .why = "环境太吵，或 MK1 的供电磁珠、电容没焊好。", .ask = "请保持安静", .ask_kind = 0, .lo = -INFINITY, .hi = -85.0f, .ms = 5000, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_CH2_NOISE] = { .id = "mic.ch2.noise", .name = "麦 2 底噪（机底右）", .unit = "dBFS", .why = "环境太吵，或 MK2 的供电磁珠、电容没焊好。", .lo = -INFINITY, .hi = -85.0f, .ms = 5, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_CH3_NOISE] = { .id = "mic.ch3.noise", .name = "麦 3 底噪（左侧）", .unit = "dBFS", .why = "环境太吵，或 MK3 的供电磁珠、电容没焊好。", .lo = -INFINITY, .hi = -85.0f, .ms = 5, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_CH4_NOISE] = { .id = "mic.ch4.noise", .name = "麦 4 底噪（右侧）", .unit = "dBFS", .why = "环境太吵，或 MK4 的供电磁珠、电容没焊好。", .lo = -INFINITY, .hi = -85.0f, .ms = 5, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_BALANCE] = { .id = "mic.balance", .name = "四颗麦一样响", .unit = "dB", .why = "最轻的那颗音孔堵了（胶、灰、没撕的保护膜）。", .lo = -INFINITY, .hi = 6.0f, .ms = 5, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_MAP] = { .id = "mic.map", .name = "麦的位置对得上", .unit = "个", .why = "位置对调：固件里槽位次序写反。同一根线两路一起响：有一颗麦坏。", .ask = "用指节依次轻敲：底边左、底边右、左侧、右侧", .ask_kind = 0, .lo = 4.0f, .hi = 4.0f, .ms = 12000, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_MIC_SENS] = { .id = "mic.sens", .name = "麦的灵敏度", .unit = "dB", .why = "某颗麦偏灵敏或偏钝，多半是装配时音道漏气。", .ask = "放进声学工装，开 1 kHz、94 dB", .ask_kind = 0, .lo = -INFINITY, .hi = 3.0f, .ms = 3000, .suites = S(FACTORY), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MIC_DROP] = { .id = "mic.drop", .name = "录音不掉数据", .unit = "帧", .why = "采集任务被别的事挤掉了，不是麦坏。", .lo = 0.0f, .hi = 0.0f, .ms = 10000, .suites = S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 7, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_SPK_LOOP] = { .id = "spk.loop", .name = "喇叭放得出声", .unit = "dB", .why = "J7 软排线没插好、喇叭断线，或功放 U30 没开（R1004）。", .lo = 20.0f, .hi = INFINITY, .ms = 1800, .suites = S(FULL) | S(FACTORY) | S(AUDIO), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 8, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SPK_HEAR] = { .id = "spk.hear", .name = "人耳听得到", .unit = "", .why = "有声但很小或发破：喇叭极性、音腔密封或排线接触不好。", .ask = "听到一声清楚、不破的「嘀」了吗？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 3000, .suites = S(FULL) | S(AUDIO), .group = 8, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SPK_LINEAR] = { .id = "spk.linear", .name = "音量档位", .unit = "dB", .why = "大声时上不去：喇叭被顶住，或功放供电不足。", .lo = -INFINITY, .hi = 3.0f, .ms = 4000, .suites = S(FACTORY) | S(AUDIO), .needs = { PN_D_SPK_LOOP }, .n_needs = 1, .group = 8, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SPK_SLOT] = { .id = "spk.slot", .name = "左右声道都放了", .unit = "dB", .why = "功放没在「左右平均」档：R1004 阻值不对，声音会只有一半。", .lo = 5.0f, .hi = 7.0f, .ms = 2500, .suites = S(FACTORY) | S(AUDIO), .needs = { PN_D_SPK_LOOP }, .n_needs = 1, .group = 8, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SPK_THD] = { .id = "spk.thd", .name = "喇叭失真", .unit = "dBc", .why = "喇叭磨圈、有异物，或外壳在共振。", .lo = -INFINITY, .hi = -30.0f, .ms = 1500, .suites = S(FACTORY) | S(AUDIO), .needs = { PN_D_SPK_LOOP }, .n_needs = 1, .group = 8, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_SPK_DELAY] = { .id = "spk.delay", .name = "放音到收音的延时", .unit = "ms", .why = "每次开机测出来不一样：收音和放音没有同时启动。消回声会失效。", .lo = -INFINITY, .hi = INFINITY, .ms = 2000, .suites = S(AUDIO), .needs = { PN_D_SPK_LOOP }, .n_needs = 1, .group = 8, .by = 0, .basis = 2, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_MOTOR_RUN] = { .id = "motor.run", .name = "振动", .unit = "dB", .why = "马达两根线没焊好，或 Q2 坏。", .lo = 15.0f, .hi = INFINITY, .ms = 700, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_MIC_ALIVE }, .n_needs = 1, .group = 9, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_MOTOR_FEEL] = { .id = "motor.feel", .name = "手感觉得到振动", .unit = "", .why = "马达没装、没焊好，或没贴牢外壳传不出来。", .ask = "背夹振了两下吗？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 2000, .suites = S(FULL), .group = 9, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_LED_LEFT] = { .id = "led.left", .name = "左键灯", .unit = "", .why = "灯 D7 或电阻 R1101 没焊好、焊反。", .ask = "左边按键的灯亮了吗？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 1500, .suites = S(FULL) | S(FACTORY), .group = 9, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_LED_RIGHT] = { .id = "led.right", .name = "右键灯", .unit = "", .why = "灯 D8 或电阻 R1102 没焊好。也可能 GPIO27 还归 USB 管。", .ask = "右边按键的灯亮了吗？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 1500, .suites = S(FULL) | S(FACTORY), .group = 9, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_LED_REC] = { .id = "led.rec", .name = "录音灯", .unit = "", .why = "灯 D9 或电阻 R1103 没焊好。它不亮，别人就不知道在录音。", .ask = "录音指示灯亮了吗？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 1500, .suites = S(FULL) | S(FACTORY), .group = 9, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_KEY_LEFT] = { .id = "key.left", .name = "左键", .unit = "ms", .why = "SW1、R601 接触不好，或 D3 焊反。偶尔失灵多半是 D3。", .ask = "请按一下左键", .ask_kind = 8, .lo = 20.0f, .hi = INFINITY, .ms = 3000, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_KEY_STUCK }, .n_needs = 1, .group = 9, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_KEY_RIGHT] = { .id = "key.right", .name = "右键", .unit = "ms", .why = "SW2 或 R602、R628 没焊好。", .ask = "请按一下右键", .ask_kind = 8, .lo = 20.0f, .hi = INFINITY, .ms = 3000, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_KEY_STUCK }, .n_needs = 1, .group = 9, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_KEY_AI] = { .id = "key.ai", .name = "AI 键", .unit = "ms", .why = "机顶软排线 J7 没插好，或 R603、R629 没焊好。", .ask = "请按一下侧边的 AI 键", .ask_kind = 8, .lo = 20.0f, .hi = INFINITY, .ms = 3000, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_KEY_STUCK }, .n_needs = 1, .group = 9, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_KEY_AI_BOOT] = { .id = "key.ai_boot", .name = "AI 键能进救砖模式", .unit = "", .why = "D10、R630 断：按住 AI 键开机进不了下载模式，机器砖了救不回来。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(FACTORY), .needs = { PN_D_KEY_AI }, .n_needs = 1, .group = 9, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_TP_ID] = { .id = "tp.id", .name = "屏装了没有", .unit = "", .why = "屏的软排线 J1 没插好，或 U9（1.8 V）、U22（3.0 V）没输出。", .lo = 1.0f, .hi = INFINITY, .ms = 150, .suites = S(QUICK) | S(FULL) | S(FACTORY) | S(DISPLAY) | S(AGING), .group = 10, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_DSI] = { .id = "disp.dsi", .name = "屏有回话", .unit = "", .why = "J1 里 DSI 那几根线没接好，或屏没初始化成功。", .lo = 1.0f, .hi = INFINITY, .ms = 400, .suites = S(FULL) | S(FACTORY) | S(DISPLAY) | S(AGING), .needs = { PN_D_TP_ID }, .n_needs = 1, .group = 10, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_BARS] = { .id = "disp.bars", .name = "彩条", .unit = "", .why = "全黑：高压 U8（L11、L12）没起。有竖线缺失：DSI 线或屏体坏。", .ask = "屏上先竖后横的彩条完整吗？有没有缺线？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 5000, .suites = S(FULL) | S(FACTORY) | S(DISPLAY), .needs = { PN_D_TP_ID }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_RED] = { .id = "disp.red", .name = "纯红", .unit = "", .why = "亮点、暗线是屏体坏；整屏不是红的是颜色次序写错（固件）。", .ask = "整屏是均匀的红色、没有坏点吗？", .ask_kind = 1, .lo = -INFINITY, .hi = INFINITY, .ms = 2500, .suites = S(FULL) | S(FACTORY) | S(DISPLAY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_GREEN] = { .id = "disp.green", .name = "纯绿", .unit = "", .why = "亮点、暗线是屏体坏；整屏不是绿的是颜色次序写错（固件）。", .ask = "整屏是均匀的绿色、没有坏点吗？", .ask_kind = 2, .lo = -INFINITY, .hi = INFINITY, .ms = 2500, .suites = S(FULL) | S(FACTORY) | S(DISPLAY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_BLUE] = { .id = "disp.blue", .name = "纯蓝", .unit = "", .why = "亮点、暗线是屏体坏；整屏不是蓝的是颜色次序写错（固件）。", .ask = "整屏是均匀的蓝色、没有坏点吗？", .ask_kind = 3, .lo = -INFINITY, .hi = INFINITY, .ms = 2500, .suites = S(FULL) | S(FACTORY) | S(DISPLAY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_WHITE] = { .id = "disp.white", .name = "纯白", .unit = "", .why = "发灰、偏紫：屏的负高压停在 −4 V，U8 的脉冲个数没数对。", .ask = "整屏是干净的白色、不偏色、没有残影吗？", .ask_kind = 4, .lo = -INFINITY, .hi = INFINITY, .ms = 2500, .suites = S(FULL) | S(FACTORY) | S(DISPLAY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_BLACK] = { .id = "disp.black", .name = "纯黑", .unit = "", .why = "有亮点是屏体坏；整片发灰是供电不对，同纯白那一项。", .ask = "整屏全黑、没有亮点吗？", .ask_kind = 5, .lo = -INFINITY, .hi = INFINITY, .ms = 2500, .suites = S(FULL) | S(FACTORY) | S(DISPLAY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_GRADIENT] = { .id = "disp.gradient", .name = "灰阶", .unit = "", .why = "有明显断层或花块：画面缓冲或颜色格式不对，不是屏坏。", .ask = "从黑到白的过渡平滑吗？", .ask_kind = 6, .lo = -INFINITY, .hi = INFINITY, .ms = 3000, .suites = S(DISPLAY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_DISP_DIM] = { .id = "disp.dim", .name = "亮度调节", .unit = "", .why = "亮度不变：亮度指令没送进去，多半是初始化次序不对。", .ask = "屏幕是一档比一档亮吗？", .ask_kind = 6, .lo = -INFINITY, .hi = INFINITY, .ms = 4000, .suites = S(FULL) | S(FACTORY) | S(DISPLAY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_TP_GRID] = { .id = "tp.grid", .name = "触摸划满", .unit = "格", .why = "一片没反应：屏体坏或贴膜鼓了。全没反应：中断线 GPIO51 没来。", .ask = "用手指把每个格子都划亮", .ask_kind = 7, .lo = 0.0f, .hi = 0.0f, .ms = 12000, .suites = S(FULL) | S(FACTORY) | S(DISPLAY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_TP_RAW] = { .id = "tp.raw", .name = "触摸节点原始值", .unit = "%", .why = "个别节点差很多：触摸线有断或短，划线不一定看得出来。", .ask = "手请离开屏幕", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 500, .suites = S(FACTORY) | S(DISPLAY), .needs = { PN_D_TP_ID }, .n_needs = 1, .group = 10, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_ELVDD] = { .id = "disp.elvdd", .name = "屏正高压", .unit = "V", .why = "U8 或 L11 坏；亮几毫秒就灭是 U8 过流锁死。", .ask = "J1 第 14 脚是 4.5–4.7 V 吗？", .ask_kind = 4, .lo = 4.5f, .hi = 4.7f, .ms = 4000, .suites = S(FACTORY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_DISP_ELVSS] = { .id = "disp.elvss", .name = "屏负高压", .unit = "V", .why = "在 −3.9 到 −4.1 V：27 个脉冲没数对，是固件时序，不是零件坏。", .ask = "J1 第 23 脚是 −2.74 到 −2.86 V 吗？", .ask_kind = 4, .lo = -2.86f, .hi = -2.74f, .ms = 4000, .suites = S(FACTORY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_DISP_AVDD] = { .id = "disp.avdd", .name = "屏驱动电压", .unit = "V", .why = "屏没把它打开（J1 第 28 脚），或 U8 这一路坏。", .ask = "J1 第 30 脚是 7.5–7.8 V 吗？", .ask_kind = 4, .lo = 7.5f, .hi = 7.8f, .ms = 4000, .suites = S(FACTORY), .needs = { PN_D_DISP_BARS }, .n_needs = 1, .group = 10, .by = 2, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_RF_BLE] = { .id = "rf.ble", .name = "蓝牙收信号", .unit = "dBm", .why = "信号弱：天线匹配 C713、L3、C714、R717 或 ANT1 没焊好，或被金属挡住。", .lo = -INFINITY, .hi = INFINITY, .ms = 3200, .suites = S(FULL) | S(FACTORY) | S(RADIO), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 11, .by = 1, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_RF_BLE_TX] = { .id = "rf.ble_tx", .name = "蓝牙发信号", .unit = "", .why = "收得到、发不出：天线匹配 C713、L3、C714、R717 有虚焊，或 U20 射频坏。", .ask = "工装收到背夹的广播了吗？信号正常吗？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 4000, .suites = S(FACTORY), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 11, .by = 2, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_RF_WIFI] = { .id = "rf.wifi", .name = "Wi-Fi 收信号", .unit = "dBm", .why = "和蓝牙同一根天线：两项都弱查天线；只有它弱看路由器。", .lo = -INFINITY, .hi = INFINITY, .ms = 3000, .suites = S(FULL) | S(FACTORY) | S(RADIO), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 11, .by = 1, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_USB_ENUM] = { .id = "usb.enum", .name = "电脑认得出", .unit = "Mbps", .why = "能充电但电脑不认：线不带数据，或 J2 的 D+、D−、U14、U32 坏。", .ask = "请用数据线把背夹接到电脑", .ask_kind = 0, .lo = 480.0f, .hi = 480.0f, .ms = 5000, .suites = S(FULL) | S(FACTORY), .group = 12, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_USB_ECHO] = { .id = "usb.echo", .name = "USB 传数据", .unit = "", .why = "数据线质量差，或接口虚焊。", .lo = 0.0f, .hi = 0.0f, .ms = 3000, .suites = S(FACTORY), .needs = { PN_D_USB_ENUM }, .n_needs = 1, .group = 12, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_PWR_CHG_USB] = { .id = "pwr.chg_usb", .name = "USB 口充得进", .unit = "", .why = "USB 这一路坏：U11、D1、R203、R204。也可能只是线坏。", .ask = "插上充电线，等三秒，再拔掉", .ask_kind = 0, .lo = 1.0f, .hi = INFINITY, .ms = 6000, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_PWR_EXT }, .n_needs = 1, .group = 2, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_PWR_CHG_CONTACT] = { .id = "pwr.chg_contact", .name = "背面触点充得进", .unit = "", .why = "触点这一路坏：U10，或触点小板、软排线没接好。", .ask = "放上充电座，等三秒，再拿开", .ask_kind = 0, .lo = 1.0f, .hi = INFINITY, .ms = 6000, .suites = S(FULL) | S(FACTORY), .needs = { PN_D_PWR_EXT }, .n_needs = 1, .group = 2, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_PWR_ADC] = { .id = "pwr.adc", .name = "电压读得准", .unit = "mV", .why = "分压电阻 R218、R219 阻值不对。会让电量显示不准。", .ask = "工装依次给电池焊盘 3.30 V、4.10 V", .ask_kind = 0, .lo = -INFINITY, .hi = 15.0f, .ms = 6000, .suites = S(FACTORY), .needs = { PN_D_PWR_VBAT }, .n_needs = 1, .group = 2, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_RAIL_3V25] = { .id = "rail.3v25", .name = "主电源 3.25 V", .unit = "V", .why = "U5、L1 或反馈电阻不对。整机不稳、随机重启先看它。", .ask = "TP405 是 3.16–3.34 V 吗？（空载到 3.4 V 也对）", .ask_kind = 0, .lo = 3.16f, .hi = 3.34f, .ms = 5000, .suites = S(FACTORY), .group = 2, .by = 2, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_RAIL_EN] = { .id = "rail.en", .name = "开机自保持", .unit = "V", .why = "R309、R310 虚焊，或 Q6、U6 把它拉低了。表现是一松手就关机。", .ask = "TP301 是 2.39–2.53 V 吗？", .ask_kind = 0, .lo = 2.39f, .hi = 2.53f, .ms = 5000, .suites = S(FACTORY), .needs = { PN_D_RAIL_3V25 }, .n_needs = 1, .group = 2, .by = 2, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_RAIL_1V1] = { .id = "rail.1v1", .name = "主控内核电源", .unit = "V", .why = "U7 或它的电感不对。主控会发热或随机死机。", .ask = "U7 输出大约是 1.1 V 吗？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 5000, .suites = S(FACTORY), .needs = { PN_D_RAIL_3V25 }, .n_needs = 1, .group = 2, .by = 2, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_RAIL_1V8] = { .id = "rail.1v8", .name = "1.8 V 常供电源", .unit = "V", .why = "U23 坏。四颗麦和触摸、功放的控制脚都靠它。", .ask = "U23 输出大约是 1.8 V 吗？", .ask_kind = 0, .lo = -INFINITY, .hi = INFINITY, .ms = 5000, .suites = S(FACTORY), .needs = { PN_D_RAIL_3V25 }, .n_needs = 1, .group = 2, .by = 2, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_CONN_BOUND] = { .id = "conn.bound", .name = "绑定过手机", .unit = "", .why = "还没绑定手机。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(CHAIN) | S(RADIO), .group = 13, .by = 0, .basis = 0, .layer = PNE_LAYER_CONFIG },
    [PN_D_CONN_PHONE] = { .id = "conn.phone", .name = "手机连着", .unit = "", .why = "手机蓝牙关了、离得远、App 被划掉，或手机里「忽略」过背夹。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(CHAIN) | S(RADIO), .needs = { PN_D_C6_BOOT, PN_D_CONN_BOUND }, .n_needs = 2, .group = 13, .by = 0, .basis = 0, .layer = PNE_LAYER_LINK },
    [PN_D_CONN_SESSION] = { .id = "conn.session", .name = "和 App 互认通过", .unit = "", .why = "蓝牙连着但 App 没来互认：App 在后台被冻住，或重装过丢了钥匙。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(CHAIN) | S(RADIO), .needs = { PN_D_CONN_PHONE }, .n_needs = 1, .group = 13, .by = 0, .basis = 0, .layer = PNE_LAYER_APP },
    [PN_D_CONN_TIME] = { .id = "conn.time", .name = "时间对过", .unit = "", .why = "上电后还没连过手机。没对时就不会到点提醒。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(CHAIN), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 13, .by = 0, .basis = 0, .layer = PNE_LAYER_LINK },
    [PN_D_CONN_RTT] = { .id = "conn.rtt", .name = "App 回话快不快", .unit = "ms", .why = "蓝牙通但 App 不回：被手机系统放到后台冻住了。", .lo = -INFINITY, .hi = 3000.0f, .ms = 500, .suites = S(CHAIN) | S(RADIO), .needs = { PN_D_CONN_SESSION }, .n_needs = 1, .group = 13, .by = 0, .basis = 0, .layer = PNE_LAYER_APP },
    [PN_D_CONN_RSSI] = { .id = "conn.rssi", .name = "和手机之间的信号", .unit = "dBm", .why = "隔着身体、金属或离得远。背夹贴在手机上还弱，才查天线。", .lo = -INFINITY, .hi = INFINITY, .ms = 50, .suites = S(CHAIN) | S(RADIO), .needs = { PN_D_CONN_PHONE }, .n_needs = 1, .group = 13, .by = 1, .basis = 2, .layer = PNE_LAYER_LINK },
    [PN_D_CONN_TPUT] = { .id = "conn.tput", .name = "蓝牙传文件速度", .unit = "KB/s", .why = "信号弱，或手机给的连接间隔太长。传录音会慢。", .lo = 40.0f, .hi = INFINITY, .ms = 5500, .suites = S(CHAIN) | S(RADIO), .needs = { PN_D_CONN_SESSION }, .n_needs = 1, .group = 13, .by = 0, .basis = 2, .layer = PNE_LAYER_LINK },
    [PN_D_CONN_ANCS] = { .id = "conn.ancs", .name = "iPhone 来电通知", .unit = "", .why = "iPhone 上没打开「共享系统通知」，来电就不会弹到背夹。", .lo = 1.0f, .hi = INFINITY, .ms = 5, .suites = S(CHAIN), .needs = { PN_D_CONN_PHONE }, .n_needs = 1, .group = 13, .by = 1, .basis = 0, .layer = PNE_LAYER_CONFIG },
    [PN_D_CONN_WIFI_CFG] = { .id = "conn.wifi_cfg", .name = "存过 Wi-Fi", .unit = "个", .why = "还没给背夹配 Wi-Fi。", .lo = 1.0f, .hi = INFINITY, .ms = 1, .suites = S(CHAIN) | S(RADIO), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 13, .by = 0, .basis = 0, .layer = PNE_LAYER_CONFIG },
    [PN_D_CONN_WIFI] = { .id = "conn.wifi", .name = "连得上路由器", .unit = "", .why = "密码改过、路由器关了、离得远，或那是个 5 GHz 的 Wi-Fi。", .lo = 1.0f, .hi = INFINITY, .ms = 8000, .suites = S(CHAIN) | S(RADIO), .needs = { PN_D_CONN_WIFI_CFG }, .n_needs = 1, .group = 13, .by = 0, .basis = 0, .layer = PNE_LAYER_NETWORK },
    [PN_D_CONN_GW] = { .id = "conn.gw", .name = "路由器有回应", .unit = "个", .why = "信号边缘，或路由器限制了新设备。", .lo = -INFINITY, .hi = 1.0f, .ms = 1500, .suites = S(CHAIN) | S(RADIO), .needs = { PN_D_CONN_WIFI }, .n_needs = 1, .group = 13, .by = 0, .basis = 2, .layer = PNE_LAYER_NETWORK },
    [PN_D_CONN_LAN] = { .id = "conn.lan", .name = "和手机走局域网直传", .unit = "KB/s", .why = "手机和背夹不在同一个 Wi-Fi，或路由器开了「AP 隔离」。", .lo = 200.0f, .hi = INFINITY, .ms = 12000, .suites = S(CHAIN) | S(RADIO), .needs = { PN_D_CONN_WIFI, PN_D_CONN_SESSION }, .n_needs = 2, .group = 13, .by = 0, .basis = 2, .layer = PNE_LAYER_NETWORK },
    [PN_D_CLK_DRIFT] = { .id = "clk.drift", .name = "走时准不准", .unit = "ms", .why = "X3 停振过，或 C6 睡醒后补时间算错。", .lo = -INFINITY, .hi = 60.0f, .ms = 60000, .suites = S(AGING), .needs = { PN_D_CLK_SRC }, .n_needs = 1, .group = 5, .by = 1, .basis = 1, .layer = PNE_LAYER_HARDWARE },
    [PN_D_PWR_CHARGE] = { .id = "pwr.charge", .name = "真的在充电", .unit = "mV", .why = "U4 没在充：板上测温电阻 R205 让它以为太冷或太热，或电池没接好。", .ask = "请一直接着电源", .ask_kind = 0, .lo = 1.0f, .hi = INFINITY, .ms = 300000, .suites = S(AGING), .needs = { PN_D_PWR_VBAT, PN_D_PWR_EXT }, .n_needs = 2, .group = 2, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_AGE_MIX] = { .id = "age.mix", .name = "一起干活不出错", .unit = "次", .why = "单项都好、一起就错：多半是 3.25 V 被拉低，看 U5 和它的电容。", .lo = 0.0f, .hi = 0.0f, .ms = 1800000, .suites = S(AGING), .needs = { PN_D_SD_RW, PN_D_C6_SDIO_ECHO }, .n_needs = 2, .group = 14, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_AGE_TEMP] = { .id = "age.temp", .name = "跑热以后的温度", .unit = "℃", .why = "散热不好，或有器件一直在满负荷。", .lo = -INFINITY, .hi = INFINITY, .ms = 5, .suites = S(AGING), .needs = { PN_D_AGE_MIX }, .n_needs = 1, .group = 14, .by = 0, .basis = 2, .layer = PNE_LAYER_HARDWARE },
    [PN_D_AGE_LEAK] = { .id = "age.leak", .name = "内存不往下掉", .unit = "KB", .why = "有模块用了内存没还，跑久了会死机。", .lo = -INFINITY, .hi = INFINITY, .ms = 5, .suites = S(AGING), .needs = { PN_D_AGE_MIX }, .n_needs = 1, .group = 14, .by = 0, .basis = 2, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_DISP_CYCLE] = { .id = "disp.cycle", .name = "屏反复开关 100 次", .unit = "次", .why = "偶尔不亮：上下电次序或等待时间卡在边上。", .lo = 100.0f, .hi = 100.0f, .ms = 120000, .suites = S(AGING), .needs = { PN_D_DISP_DSI }, .n_needs = 1, .group = 14, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_AGE_REBOOT] = { .id = "age.reboot", .name = "重启 50 次", .unit = "次", .why = "偶尔起不来：看是哪一项快检没过，那就是原因。", .lo = 50.0f, .hi = 50.0f, .ms = 400000, .suites = S(AGING), .needs = { PN_D_MEM_SIZE }, .n_needs = 1, .group = 14, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_C6_RESET] = { .id = "c6.reset", .name = "主控能重启无线芯片", .unit = "", .why = "C6 死机时救不回来：复位线断，或 R702、C712 不对。", .lo = 1.0f, .hi = INFINITY, .ms = 2500, .suites = S(FACTORY), .needs = { PN_D_C6_BOOT }, .n_needs = 1, .group = 4, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_C6_DL] = { .id = "c6.dl", .name = "无线芯片能救砖", .unit = "", .why = "串口两根线或启动脚断了（R631、R716、R703、R616）。", .lo = 1.0f, .hi = INFINITY, .ms = 4000, .suites = S(FACTORY), .needs = { PN_D_C6_RESET }, .n_needs = 1, .group = 4, .by = 0, .basis = 0, .layer = PNE_LAYER_HARDWARE },
    [PN_D_PWR_RESTART] = { .id = "pwr.restart", .name = "自己能重启", .unit = "", .why = "重启后停在长按判定里，或 AI 键按着进了下载模式。", .lo = 1.0f, .hi = INFINITY, .ms = 4000, .suites = S(FACTORY), .needs = { PN_D_KEY_STUCK }, .n_needs = 1, .group = 2, .by = 0, .basis = 0, .layer = PNE_LAYER_FIRMWARE },
    [PN_D_PWR_KILL] = { .id = "pwr.kill", .name = "关得了机", .unit = "ms", .why = "D11、Q6 坏，关不断电。也可能固件把极性写反（V3 是高 = 关）。", .ask = "马上关机。灯灭后请按住左键 3 秒开机", .ask_kind = 8, .lo = -INFINITY, .hi = 500.0f, .ms = 8000, .suites = S(FACTORY), .needs = { PN_D_NVS_OPEN }, .n_needs = 1, .group = 2, .by = 0, .basis = 1, .layer = PNE_LAYER_HARDWARE },
};
#undef S

const pn_trace_def_t PN_TRACES[PN_T__N] = {
    [PN_T_BOOT_START] = { "boot.start", PNE_LAYER_FIRMWARE },
    [PN_T_BOOT_HOLD] = { "boot.hold", PNE_LAYER_USER },
    [PN_T_BOOT_CFG] = { "boot.cfg", PNE_LAYER_FIRMWARE },
    [PN_T_BOOT_FS] = { "boot.fs", PNE_LAYER_FIRMWARE },
    [PN_T_BOOT_C6] = { "boot.c6", PNE_LAYER_HARDWARE },
    [PN_T_BOOT_UI] = { "boot.ui", PNE_LAYER_FIRMWARE },
    [PN_T_BOOT_CHECK] = { "boot.check", PNE_LAYER_HARDWARE },
    [PN_T_BOOT_READY] = { "boot.ready", PNE_LAYER_FIRMWARE },
    [PN_T_BIND_NUM] = { "bind.num", PNE_LAYER_FIRMWARE },
    [PN_T_BIND_VERIFY] = { "bind.verify", PNE_LAYER_FIRMWARE },
    [PN_T_SESS_OUTBOX] = { "sess.outbox", PNE_LAYER_LINK },
    [PN_T_RELINK_ADV] = { "relink.adv", PNE_LAYER_FIRMWARE },
    [PN_T_PTT_DOWN] = { "ptt.down", PNE_LAYER_USER },
    [PN_T_PTT_MIC] = { "ptt.mic", PNE_LAYER_HARDWARE },
    [PN_T_PTT_SHORT] = { "ptt.short", PNE_LAYER_USER },
    [PN_T_PTT_SAVE] = { "ptt.save", PNE_LAYER_LINK },
    [PN_T_PTT_BEGIN] = { "ptt.begin", PNE_LAYER_LINK },
    [PN_T_PTT_END] = { "ptt.end", PNE_LAYER_LINK },
    [PN_T_PTT_SHOW] = { "ptt.show", PNE_LAYER_FIRMWARE },
    [PN_T_SAY_PLAY] = { "say.play", PNE_LAYER_HARDWARE },
    [PN_T_SAY_DONE] = { "say.done", PNE_LAYER_LINK },
    [PN_T_CARD_RECV] = { "card.recv", PNE_LAYER_FIRMWARE },
    [PN_T_CARD_SHOW] = { "card.show", PNE_LAYER_USER },
    [PN_T_JOIN_DO] = { "join.do", PNE_LAYER_USER },
    [PN_T_JOIN_SHOW] = { "join.show", PNE_LAYER_FIRMWARE },
    [PN_T_PRICE_SHOW] = { "price.show", PNE_LAYER_FIRMWARE },
    [PN_T_REC_START] = { "rec.start", PNE_LAYER_USER },
    [PN_T_REC_MIC] = { "rec.mic", PNE_LAYER_HARDWARE },
    [PN_T_REC_ENC] = { "rec.enc", PNE_LAYER_FIRMWARE },
    [PN_T_REC_DISK] = { "rec.disk", PNE_LAYER_HARDWARE },
    [PN_T_REC_SEAL] = { "rec.seal", PNE_LAYER_FIRMWARE },
    [PN_T_REC_CANCEL] = { "rec.cancel", PNE_LAYER_USER },
    [PN_T_REC_STOP] = { "rec.stop", PNE_LAYER_USER },
    [PN_T_TODO_EDIT] = { "todo.edit", PNE_LAYER_USER },
    [PN_T_TODO_SAVE] = { "todo.save", PNE_LAYER_FIRMWARE },
    [PN_T_CAL_STORE] = { "cal.store", PNE_LAYER_FIRMWARE },
    [PN_T_XFER_START] = { "xfer.start", PNE_LAYER_FIRMWARE },
    [PN_T_RING_IN] = { "ring.in", PNE_LAYER_CONFIG },
    [PN_T_RING_SHOW] = { "ring.show", PNE_LAYER_FIRMWARE },
    [PN_T_RING_NAME] = { "ring.name", PNE_LAYER_LINK },
    [PN_T_RING_BUZZ] = { "ring.buzz", PNE_LAYER_HARDWARE },
    [PN_T_RING_KEY] = { "ring.key", PNE_LAYER_USER },
    [PN_T_RING_ACT] = { "ring.act", PNE_LAYER_LINK },
    [PN_T_RING_END] = { "ring.end", PNE_LAYER_USER },
    [PN_T_CALL_RING] = { "call.ring", PNE_LAYER_LINK },
    [PN_T_CALL_TAKE] = { "call.take", PNE_LAYER_USER },
    [PN_T_CALL_PLAY] = { "call.play", PNE_LAYER_HARDWARE },
    [PN_T_CALL_SHOW] = { "call.show", PNE_LAYER_LINK },
    [PN_T_BADGE_OPEN] = { "badge.open", PNE_LAYER_USER },
    [PN_T_BADGE_TAG] = { "badge.tag", PNE_LAYER_HARDWARE },
    [PN_T_BADGE_NEAR] = { "badge.near", PNE_LAYER_USER },
    [PN_T_BADGE_CLOSE] = { "badge.close", PNE_LAYER_USER },
    [PN_T_WIFI_SAVE] = { "wifi.save", PNE_LAYER_FIRMWARE },
    [PN_T_WIFI_JOIN] = { "wifi.join", PNE_LAYER_NETWORK },
    [PN_T_WIFI_IP] = { "wifi.ip", PNE_LAYER_NETWORK },
    [PN_T_LAN_LISTEN] = { "lan.listen", PNE_LAYER_NETWORK },
    [PN_T_LAN_AUTH] = { "lan.auth", PNE_LAYER_CONFIG },
    [PN_T_LAN_CLOSE] = { "lan.close", PNE_LAYER_USER },
    [PN_T_OTA_BEGIN] = { "ota.begin", PNE_LAYER_USER },
    [PN_T_OTA_DATA] = { "ota.data", PNE_LAYER_LINK },
    [PN_T_OTA_VERIFY] = { "ota.verify", PNE_LAYER_FIRMWARE },
    [PN_T_OTA_APPLY] = { "ota.apply", PNE_LAYER_FIRMWARE },
    [PN_T_OTA_TRIAL] = { "ota.trial", PNE_LAYER_FIRMWARE },
    [PN_T_OFF_ASK] = { "off.ask", PNE_LAYER_USER },
    [PN_T_OFF_NO] = { "off.no", PNE_LAYER_USER },
    [PN_T_OFF_YES] = { "off.yes", PNE_LAYER_USER },
    [PN_T_OFF_SAVE] = { "off.save", PNE_LAYER_FIRMWARE },
    [PN_T_OFF_CUT] = { "off.cut", PNE_LAYER_FIRMWARE },
    [PN_T_SLEEP_ASK] = { "sleep.ask", PNE_LAYER_FIRMWARE },
    [PN_T_SLEEP_HOLD] = { "sleep.hold", PNE_LAYER_FIRMWARE },
    [PN_T_SLEEP_IN] = { "sleep.in", PNE_LAYER_FIRMWARE },
    [PN_T_SLEEP_WAKE] = { "sleep.wake", PNE_LAYER_USER },
    [PN_T_SLEEP_C6] = { "sleep.c6", PNE_LAYER_HARDWARE },
    [PN_T_SLEEP_READY] = { "sleep.ready", PNE_LAYER_FIRMWARE },
    [PN_T_UNBIND_WIPE] = { "unbind.wipe", PNE_LAYER_FIRMWARE },
    [PN_T_RESET_HOLD] = { "reset.hold", PNE_LAYER_USER },
    [PN_T_RESET_TELL] = { "reset.tell", PNE_LAYER_LINK },
    [PN_T_RESET_STOP] = { "reset.stop", PNE_LAYER_FIRMWARE },
    [PN_T_RESET_WIPE] = { "reset.wipe", PNE_LAYER_HARDWARE },
    [PN_T_RESET_RADIO] = { "reset.radio", PNE_LAYER_FIRMWARE },
    [PN_T_RESET_DONE] = { "reset.done", PNE_LAYER_FIRMWARE },
    [PN_T_LINK_BAD_FRAME] = { "link.bad_frame", PNE_LAYER_LINK },
    [PN_T_LINK_AUTH_FAIL] = { "link.auth_fail", PNE_LAYER_CONFIG },
    [PN_T_LINK_REJECT] = { "link.reject", PNE_LAYER_USER },
    [PN_T_ALARM_FIRE] = { "alarm.fire", PNE_LAYER_FIRMWARE },
    [PN_T_TIME_SET] = { "time.set", PNE_LAYER_LINK },
    [PN_T_TIME_LOST] = { "time.lost", PNE_LAYER_HARDWARE },
    [PN_T_SYS_PANIC] = { "sys.panic", PNE_LAYER_FIRMWARE },
    [PN_T_SYS_BROWNOUT] = { "sys.brownout", PNE_LAYER_HARDWARE },
    [PN_T_SYS_LOWBATT] = { "sys.lowbatt", PNE_LAYER_USER },
    [PN_T_SYS_HOT] = { "sys.hot", PNE_LAYER_HARDWARE },
    [PN_T_MEM_LOW] = { "mem.low", PNE_LAYER_FIRMWARE },
    [PN_T_C6_LOST] = { "c6.lost", PNE_LAYER_FIRMWARE },
    [PN_T_STORE_MOUNT] = { "store.mount", PNE_LAYER_HARDWARE },
    [PN_T_STORE_ERR] = { "store.err", PNE_LAYER_HARDWARE },
    [PN_T_STORE_SYNC] = { "store.sync", PNE_LAYER_HARDWARE },
    [PN_T_STORE_REMOUNT] = { "store.remount", PNE_LAYER_HARDWARE },
    [PN_T_STORE_RECOVER] = { "store.recover", PNE_LAYER_FIRMWARE },
    [PN_T_STORE_CLEAN] = { "store.clean", PNE_LAYER_USER },
    [PN_T_STORE_FULL] = { "store.full", PNE_LAYER_USER },
    [PN_T_STORE_USB] = { "store.usb", PNE_LAYER_USER },
    [PN_T_AUDIO_UNDERRUN] = { "audio.underrun", PNE_LAYER_FIRMWARE },
    [PN_T_AUDIO_DROP] = { "audio.drop", PNE_LAYER_FIRMWARE },
    [PN_T_OFF_STUCK] = { "off.stuck", PNE_LAYER_HARDWARE },
};

int pn_diag_find(const char *id)
{
    for (int i = 0; id && i < PN_DIAG_N; i++) if (!strcmp(PN_DIAG[i].id, id)) return i;
    return -1;
}

int pn_diag_suite(pn_diag_suite_t suite, uint8_t *out, int cap)
{
    int n = 0;
    for (int i = 0; i < PN_DIAG_N && n < cap; i++) if (PN_DIAG[i].suites & (1u << suite)) out[n++] = (uint8_t)i;
    return n;
}

int pn_diag_pick(char (*ids)[33], int n_ids, uint8_t *out, int cap)
{
    bool want[PN_DIAG_N] = { false };
    int n = 0;
    for (int k = 0; k < n_ids; k++) { int i = pn_diag_find(ids[k]); if (i >= 0) want[i] = true; }
    /* 依赖都排在前面，从后往前扫一遍就补齐了 */
    for (int i = PN_DIAG_N - 1; i >= 0; i--)
        if (want[i]) for (int k = 0; k < PN_DIAG[i].n_needs; k++) want[PN_DIAG[i].needs[k]] = true;
    for (int i = 0; i < PN_DIAG_N && n < cap; i++) if (want[i]) out[n++] = (uint8_t)i;
    return n;
}

pn_diag_st_t pn_diag_judge(int i, pn_diag_st_t st, float val)
{
    const pn_diag_def_t *d = &PN_DIAG[i];
    if (st != PNE_DIAG_ST_NONE && st != PNE_DIAG_ST_PASS) return st;
    if (d->by == PN_DIAG_BY_HUMAN) return PNE_DIAG_ST_HUMAN;
    return val >= d->lo && val <= d->hi ? PNE_DIAG_ST_PASS : PNE_DIAG_ST_FAIL;   /* NaN 两边都不成立 */
}

int pn_diag_blocked_by(int i, const uint8_t st[PN_DIAG_N])
{
    for (int k = 0; k < PN_DIAG[i].n_needs; k++) {
        int d = PN_DIAG[i].needs[k];
        if (st[d] == PNE_DIAG_ST_FAIL || st[d] == PNE_DIAG_ST_ABSENT || st[d] == PNE_DIAG_ST_SKIP) return d;
    }
    return -1;
}

int pn_trace_find(const char *name)
{
    for (int i = 0; name && i < PN_T__N; i++) if (!strcmp(PN_TRACES[i].name, name)) return i;
    return -1;
}
