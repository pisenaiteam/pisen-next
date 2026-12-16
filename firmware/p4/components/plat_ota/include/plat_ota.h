/*
 * plat_ota.h —— 升级（pn_ota_port_t）。全部在 CPU 工作线程里调。
 *
 * 三种目标写到三个地方（分区表见 p4/partitions.csv）：
 *   1 P4 固件   → 没在跑的那个应用槽；apply 只改启动分区，重启后生效
 *   2 C6 固件   → c6img 暂存区，最多 0x1E0000，再后面是出厂时放的引导件，不碰；apply 时经 esp_hosted 传给 C6，再复位它。
 *                 返回时 C6 还没起来，好了会有 PN_EV_RADIO_BOOT
 *   3 资源      → assets 分区，原地覆盖。只有一份，写到一半就是坏的：写之前要让界面别再用它，开机要校验
 *
 * 续传：begin 的 *resume_off 又进又出。进 = 核心记得写到哪了（0 = 从头来；换了一个包就必须填 0），
 * 出 = 平台同意从哪接着写，不会比进来的大。之后 write 的 off 必须从这里开始、一段接一段。
 * 重启过也能续，但会退回到最近的 64 KB 边界。
 * 新固件还没确认（on_trial）时不让升级 P4：另一个槽是唯一的退路。
 */
#pragma once
#include "plat_common.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t plat_ota_init(void);
const pn_ota_port_t *plat_ota_port(void);

#ifdef __cplusplus
}
#endif
