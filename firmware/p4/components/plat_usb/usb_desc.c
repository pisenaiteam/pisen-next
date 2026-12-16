/* usb_desc.c —— 报给电脑的身份。esp_tinyusb 自带的那份两个串口同名、分不清，耗电也写死 100 mA，所以自己写。 */
#include "usb_int.h"

#if CONFIG_TINYUSB_CDC_COUNT != 2
#error "要设 CONFIG_TINYUSB_CDC_COUNT=2：一个命令串口、一个日志串口"
#endif
#if CONFIG_TINYUSB_MTP_ENABLED
#error "要去掉 CONFIG_TINYUSB_MTP_ENABLED：录音盘走只读大容量存储，理由见 docs/交接/plat_usb.md"
#endif

enum { ITF_CMD, ITF_CMD_DATA, ITF_LOG, ITF_LOG_DATA, ITF_DISK, ITF_COUNT };
enum { EP_CMD_EVT = 1, EP_CMD, EP_LOG_EVT, EP_LOG, EP_DISK, EP_IN = 0x80 };
enum { S_LANG, S_MAKER, S_PRODUCT, S_SERIAL, S_CMD, S_LOG, S_DISK, S_COUNT };

#define LEN (TUD_CONFIG_DESC_LEN + 2 * TUD_CDC_DESC_LEN + TUD_MSC_DESC_LEN)
/* 有电池所以写自供电；充电芯片固定从口上取到 500 mA，固件管不了（调研 08 §3.2，EN1 高 EN2 低），照实写 */
#define CONFIG(bulk) { \
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, LEN, TUSB_DESC_CONFIG_ATT_SELF_POWERED, 500), \
    TUD_CDC_DESCRIPTOR(ITF_CMD, S_CMD, EP_IN | EP_CMD_EVT, 8, EP_CMD, EP_IN | EP_CMD, bulk), \
    TUD_CDC_DESCRIPTOR(ITF_LOG, S_LOG, EP_IN | EP_LOG_EVT, 8, EP_LOG, EP_IN | EP_LOG, bulk), \
    TUD_MSC_DESCRIPTOR(ITF_DISK, S_DISK, EP_DISK, EP_IN | EP_DISK, bulk) }

const tinyusb_desc_config_t *usb_desc(void)
{
    static const uint8_t high[] = CONFIG(512), full[] = CONFIG(64);
    static const tusb_desc_device_t dev = {
        .bLength = sizeof dev, .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
        .bDeviceClass = TUSB_CLASS_MISC, .bDeviceSubClass = MISC_SUBCLASS_COMMON, .bDeviceProtocol = MISC_PROTOCOL_IAD,
        .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
        .idVendor = CONFIG_PLAT_USB_VID, .idProduct = CONFIG_PLAT_USB_PID, .bcdDevice = 0x0300,     /* 硬件 V3 */
        .iManufacturer = S_MAKER, .iProduct = S_PRODUCT, .iSerialNumber = S_SERIAL, .bNumConfigurations = 1,
    };
    static const tusb_desc_device_qualifier_t qual = {
        .bLength = sizeof qual, .bDescriptorType = TUSB_DESC_DEVICE_QUALIFIER, .bcdUSB = 0x0200,
        .bDeviceClass = TUSB_CLASS_MISC, .bDeviceSubClass = MISC_SUBCLASS_COMMON, .bDeviceProtocol = MISC_PROTOCOL_IAD,
        .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE, .bNumConfigurations = 1,
    };
    static const char lang[] = { 0x09, 0x04 };
    /* 只能用 ASCII，最多 31 个字。pn_usb.py 靠「PISEN Next」认设备 */
    static const char *str[S_COUNT] = {
        [S_LANG] = lang, [S_MAKER] = "PISEN", [S_PRODUCT] = "PISEN Next",
        [S_SERIAL] = NULL,              /* esp_tinyusb 会填上芯片的 MAC */
        [S_CMD] = "PISEN Next Command", [S_LOG] = "PISEN Next Log", [S_DISK] = "PISEN Next Recordings",
    };
    static const tinyusb_desc_config_t cfg = {
        .device = &dev, .qualifier = &qual, .string = str, .string_count = S_COUNT, .full_speed_config = full, .high_speed_config = high,
    };
    return &cfg;
}
