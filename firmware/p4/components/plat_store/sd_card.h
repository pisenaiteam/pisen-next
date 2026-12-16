/* sd_card.h —— SD NAND：供电、识别、FATFS 的底层读写、挂载。调用方保证同一时刻只有一个线程在里面。 */
#pragma once
#include "plat_store.h"

#define SD_BASE "/sd"

esp_err_t sd_card_init(void);      /* 保证卡是断电的，准备好缓冲。不碰卡 */
int  sd_card_mount(void);          /* 上电 → 识别 → 挂载。返回值见 plat_store.h */
int  sd_card_unmount(void);        /* 卸载 → 断电 */
int  sd_card_format(void);         /* 挂着没挂着都能调，完了是挂好的 */
void sd_card_stop(void);           /* 等手上的读写做完就断电，以后再也不上电。任何线程可调，有文件开着也行 */
void sd_card_info(plat_sd_info_t *out);

#ifdef PLAT_STORE_TEST
/* 真卡上造不出坏块，只能假装：接下来 n 条写命令按 kind 出错，而且都是驱动会报成功的那几种（见 sd_guard.h） */
typedef enum { SD_FAULT_NONE = 0, SD_FAULT_TIMEOUT, SD_FAULT_CMD25, SD_FAULT_R1 } sd_fault_t;
void sd_card_fault(sd_fault_t kind, int n);
#endif
