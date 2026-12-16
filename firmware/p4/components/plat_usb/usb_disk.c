/*
 * usb_disk.c —— 把录音盘只读地借给电脑（大容量存储）。
 *
 * 盘没借出去的时候，电脑看到的是一台没插卡的读卡器，所以借和还都不用拔了重新枚举，命令串口一直连着。
 * 同一时刻只有一边在用这个文件系统：核心先关掉自己的文件、卸载，才会来调 plat_usb_drive(true)；
 * 这里重新挂上只为了让卡上电、识别一遍，之后电脑按扇区读，固件这边谁也不碰，直到 plat_usb_drive(false)。
 */
#include "usb_int.h"
#include <inttypes.h>
#include <stdatomic.h>
#include <string.h>
#include "plat_jobs.h"
#include "plat_store.h"
#include "diskio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "usb_disk";

static struct {
    SemaphoreHandle_t mtx;      /* 收盘要等手上的这次读做完：下一步就给卡断电了 */
    usb_disk_t d;
    atomic_bool want;           /* 核心现在要不要借出去。挂盘要几百毫秒，挂完时可能已经不要了 */
    bool io_err;                /* 上一条读命令是卡出错，不是没有盘 */
    uint64_t read; uint32_t errs;
} s;

static void lock(void)   { xSemaphoreTake(s.mtx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s.mtx); }

/* esp_tinyusb 的 tinyusb.c 在枚举和断开时叫这两个，本来在它的 tinyusb_msc.c 里。我们自己定义，那个文件就不会被链接进来，
 * 下面的 tud_msc_* 才能是我们的：它那份是把整张卡可读可写地交出去，卡还要由它来挂。 */
void msc_storage_mount_to_usb(void);
void msc_storage_mount_to_app(void);
void msc_storage_mount_to_usb(void) {}
void msc_storage_mount_to_app(void) {}

/* ---------- 借和还（在 PN_LANE_SD 上） ---------- */

static void lend(void *arg)
{
    DWORD n = 0;
    int r = plat_store_port()->mount(NULL, PN_VOL_SD);
    if (r == PN_OK) {
        /* 按扇区读只能走 FATFS 的底层口，盘号 0。plat_store 是唯一用 FATFS 的，所以一定是它；容量对不上说明有别人占了 0 号 */
        plat_sd_info_t i;
        plat_store_sd_info(&i);
        if (disk_ioctl(0, GET_SECTOR_COUNT, &n) != RES_OK || (uint64_t)n * USB_DISK_SECTOR != i.bytes) r = PN_E_INTERNAL;
    }
    lock();
    if (r == PN_OK && s.want) usb_disk_put(&s.d, n, plat_now_ms());
    unlock();
    if (r == PN_OK) { ESP_LOGI(TAG, "借给电脑：%" PRIu32 " 个扇区", (uint32_t)n); return; }
    ESP_LOGE(TAG, "借不出去：%d", r);
    usb_kick(USB_B_EJECT);
}

static void take_back(void *arg)
{
    usb_disk_gone();            /* 拿得到锁就说明手上的读做完了 */
    plat_store_port()->unmount(NULL, PN_VOL_SD);
    ESP_LOGI(TAG, "收回了。电脑一共读走 %" PRIu32 " KB", (uint32_t)(s.read / 1024));
}

int plat_usb_drive(bool on)
{
    if (on && !plat_usb_attached()) return PN_E_STATE;
    s.want = on;
    return plat_jobs_submit(NULL, PN_LANE_SD, on ? lend : take_back, NULL, NULL);
}

void usb_disk_init(void) { s.mtx = xSemaphoreCreateMutex(); }
void usb_disk_gone(void) { lock(); usb_disk_pull(&s.d); unlock(); }

void usb_disk_tick(void)
{
    lock();
    const bool idle = usb_disk_idle(&s.d, plat_now_ms());
    if (idle) usb_disk_pull(&s.d);
    unlock();
    if (idle) { ESP_LOGI(TAG, "电脑很久没读，收回"); usb_kick(USB_B_EJECT); }
}

void usb_disk_info(plat_usb_info_t *o) { o->disk_kb = (uint32_t)(s.read / 1024); o->disk_err = s.errs; }

/* ---------- 电脑发来的命令（在 TinyUSB 的任务里） ---------- */

uint32_t tud_msc_inquiry2_cb(uint8_t lun, scsi_inquiry_resp_t *r, uint32_t cap)
{
    memcpy(r->vendor_id, "PISEN   ", 8);
    memcpy(r->product_id, "Next Recordings ", 16);
    memcpy(r->product_rev, "3.0 ", 4);
    return sizeof *r;
}

static bool ready(uint8_t lun)
{
    lock();
    const usb_disk_st_t st = usb_disk_poll(&s.d);
    unlock();
    if (st == USB_DISK_NONE) tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3A, 0x00);          /* 没插卡 */
    if (st == USB_DISK_CHANGED) tud_msc_set_sense(lun, SCSI_SENSE_UNIT_ATTENTION, 0x28, 0x00);  /* 刚换过卡 */
    return st == USB_DISK_OK;
}

bool tud_msc_test_unit_ready_cb(uint8_t lun) { return ready(lun); }

void tud_msc_capacity_cb(uint8_t lun, uint32_t *count, uint16_t *size)
{
    *count = ready(lun) ? s.d.sectors : 0;
    *size = USB_DISK_SECTOR;
}

/* 直接在 TinyUSB 的任务里等卡读完。它有「稍后再答」的写法，但电脑半路复位总线时，晚到的数据会盖掉新命令的缓冲。
 * 代价是卡出错重试的那半秒里（plat_store 实测约 445 ms）两个串口也停着。 */
int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void *buf, uint32_t size)
{
    _Static_assert(CFG_TUD_MSC_EP_BUFSIZE % USB_DISK_SECTOR == 0, "TINYUSB_MSC_BUFSIZE 要是 512 的整数倍，offset 才一直是 0");
    const uint32_t n = size / USB_DISK_SECTOR;
    lock();
    const bool have = usb_disk_read_ok(&s.d, lba, n, plat_now_ms());
    const bool ok = have && disk_read(0, buf, lba, n) == RES_OK;
    unlock();
    s.io_err = have && !ok;
    if (ok) s.read += size;
    else if (have) s.errs++;
    return ok ? (int32_t)size : TUD_MSC_RET_ERROR;
}

/* 读失败时 TinyUSB 一律答「没插卡」，电脑会把整个盘当成被拔了。真是读坏了一处，就照实说那一处读不出来 */
int32_t tud_msc_request_sense_cb(uint8_t lun, void *buf, uint16_t cap)
{
    scsi_sense_fixed_resp_t *r = buf;
    if (s.io_err) { r->sense_key = SCSI_SENSE_MEDIUM_ERROR; r->add_sense_code = 0x11; r->add_sense_qualifier = 0x00; }
    s.io_err = false;
    return sizeof *r;
}

bool    tud_msc_is_writable_cb(uint8_t lun) { return false; }
int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset, uint8_t *buf, uint32_t size) { return TUD_MSC_RET_ERROR; }

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power, bool start, bool load_eject)
{
    if (load_eject && !start) { usb_disk_gone(); usb_kick(USB_B_EJECT); }       /* 电脑上点了「推出」 */
    return true;
}

int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const cmd[16], void *buf, uint16_t size)
{
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0x00);             /* 没有这条命令 */
    return TUD_MSC_RET_ERROR;
}
