/* Non-destructive probes. Called on the DIAG worker, never on the display or core task. */
#include "pn_diag_gen.h"
#include "plat_store.h"
#include "plat_usb.h"
#include "plat_radio.h"
#include "plat_display.h"
#include "plat_audio.h"
#include "pau_meas.h"
#include "bsp.h"
#include "nvs.h"
#include "esp_partition.h"
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include <string.h>
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_core_dump.h"
#include <math.h>
#include <stdio.h>

/* Compare the installed flash map against the V3 contract. A different
 * offset must fail even if the label and the capacity look plausible. */
static int partition_errors(void)
{
    static const struct {
        const char *name;
        uint8_t type, subtype;
        uint32_t start, size;
    } want[] = {
        {"nvs",      1, 0x02, 0x011000, 0x00c000},
        {"selftest", 1, 0x41, 0x01d000, 0x001000},
        {"otadata",  1, 0x00, 0x01e000, 0x002000},
        {"ota_0",    0, 0x10, 0x020000, 0x480000},
        {"ota_1",    0, 0x11, 0x4a0000, 0x480000},
        {"c6img",    1, 0x40, 0x920000, 0x200000},
        {"coredump", 1, 0x03, 0xb20000, 0x040000},
        {"assets",   1, 0x42, 0xb60000, 0x300000},
        {"storage",  1, 0x83, 0xe60000, 0x1a0000},
    };
    enum { N = sizeof(want)/sizeof(want[0]) };
    bool seen[N] = {0};
    int errors=0;
    for(esp_partition_iterator_t it=esp_partition_find(ESP_PARTITION_TYPE_ANY,
            ESP_PARTITION_SUBTYPE_ANY,NULL); it; it=esp_partition_next(it)) {
        const esp_partition_t *p=esp_partition_get(it);
        int i=0;
        while(i<N && strcmp(want[i].name,p->label)) i++;
        if(i==N || seen[i]) { errors++; continue; }
        seen[i]=true;
        if(p->type!=want[i].type || p->subtype!=want[i].subtype ||
           p->address!=want[i].start || p->size!=want[i].size) errors++;
    }
    for(int i=0;i<N;i++) if(!seen[i]) errors++;
    return errors;
}

static int check_mic(int item,pn_diag_raw_t *v)
{
    const int n=16000;
    int16_t *pcm=plat_psram(n*4*sizeof(*pcm));
    if(!pcm) return PN_E_NOMEM;
    int rc=plat_audio_diag_capture(NULL,1000,pcm);
    if(!rc) {
        pau_mics_rep_t rep;
        pau_meas_mics(pcm,n,&PAU_MIC_LIM,&rep);
        if(item==PN_D_MIC_ALIVE) {
            int live=0;
            for(int i=0;i<4;i++) if(rep.mic[i].st!=PAU_M_DEAD && rep.mic[i].st!=PAU_M_COPY) live++;
            v->val=live;
        } else if(item==PN_D_MIC_PAIR12 || item==PN_D_MIC_PAIR34)
            v->val=rep.diff_lsb[item==PN_D_MIC_PAIR34];
        else if(item==PN_D_MIC_BALANCE) v->val=rep.spread_db;
        else {
            const pau_mic_rep_t *m=&rep.mic[item-PN_D_MIC_CH1_NOISE];
            v->val=m->dba;
            if(m->st==PAU_M_DEAD || !isfinite(v->val)) rc=PN_E_IO;
        }
    }
    plat_free(pcm);
    return rc;
}

static int check_memory(pn_diag_raw_t *v)
{
    volatile uint32_t *p=heap_caps_malloc(65536,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!p) return PN_E_NOMEM;
    unsigned bad=0;
    for(unsigned i=0;i<16384;i++) p[i]=i^0x55aa55aaU;
    for(unsigned i=0;i<16384;i++) {
        bad+=p[i]!=(i^0x55aa55aaU);
        p[i]=i^0xaa55aa55U;
    }
    for(unsigned i=0;i<16384;i++) bad+=p[i]!=(i^0xaa55aa55U);
    heap_caps_free((void *)p);
    v->val=bad;
    snprintf(v->extra,sizeof v->extra,"64 KiB, 2 patterns");
    return PN_OK;
}

static int check_radio(int item,pn_diag_raw_t *v)
{
    plat_radio_info_t info={0};
    plat_radio_info(&info);
    if(!info.rl.up) return PN_E_LINK;
    pn_rl_diag_rsp_t rsp;
    if(item==PN_D_C6_BOOT) {
        if(!info.boot_ms) return PN_E_STATE;
        v->val=info.boot_ms;
    } else if(item==PN_D_C6_FW) {
        v->val=strcmp(info.rl.fw,esp_app_get_description()->version)==0;
    } else if(item==PN_D_C6_DROP) {
        v->val=info.tx_lost+info.rx_lost+info.rl.gap+info.rl.tx_dropped;
    } else if(item==PN_D_C6_SDIO_ECHO) {
        uint8_t bytes[128];
        int errors=0;
        for(int i=0;i<16;i++) {
            for(int j=0;j<128;j++) bytes[j]=(uint8_t)(i+j*37);
            int rc=plat_radio_diag(PN_RL_DIAG_ECHO,0,bytes,sizeof bytes,&rsp,200);
            if(rc==PN_E_CRC) { errors++; continue; }
            if(rc || !rsp.ok) return PN_E_IO;
        }
        v->val=errors;
        snprintf(v->extra,sizeof v->extra,"16 x 128 B");
    } else {
        int rc=plat_radio_diag(item==PN_D_C6_TEMP?PN_RL_DIAG_TEMP:PN_RL_DIAG_RTC32K,
                               0,NULL,0,&rsp,1500);
        if(rc || !rsp.ok) return PN_E_IO;
        v->val=rsp.val/(item==PN_D_C6_TEMP?10.f:100.f);
    }
    return PN_OK;
}

int pn_hw_check(int item,pn_diag_raw_t *v)
{
    esp_reset_reason_t reason=esp_reset_reason();
    uint64_t total,avail;
    uint32_t wrong=0;
    uint8_t uid[7];
    plat_touch_info_t touch;
    nvs_stats_t stats;
    switch(item) {
    case PN_D_CHIP_CRASH:
        v->val=reason!=ESP_RST_PANIC && reason!=ESP_RST_INT_WDT && reason!=ESP_RST_TASK_WDT && reason!=ESP_RST_WDT;
        break;
    case PN_D_CHIP_BROWNOUT: v->val=reason!=ESP_RST_BROWNOUT;break;
    case PN_D_MEM_RW: return check_memory(v);
    case PN_D_FW_PARTS: v->val=partition_errors();break;
    case PN_D_FW_TRIAL: {
        esp_ota_img_states_t st;
        const esp_partition_t *running=esp_ota_get_running_partition();
        if(!running) return PN_E_STATE;
        esp_err_t rc=esp_ota_get_state_partition(running,&st);
        /* Blank otadata on a factory image has no confirmed trial yet. */
        if(rc==ESP_ERR_NOT_FOUND) return PN_E_UNSUPPORTED;
        if(rc!=ESP_OK) return PN_E_IO;
        v->val=st==ESP_OTA_IMG_VALID;
        break;
    }
    case PN_D_NVS_OPEN: v->val=nvs_get_stats(NULL,&stats)==ESP_OK;break;
    case PN_D_DATA_MOUNT: case PN_D_SD_MOUNT: case PN_D_SD_FREE:
        if(plat_store_port()->space(NULL,item==PN_D_DATA_MOUNT?PN_VOL_DATA:PN_VOL_SD,&total,&avail)!=PN_OK)
            return PN_E_IO;
        v->val=item==PN_D_DATA_MOUNT ? (float)(total>0) : (item==PN_D_SD_MOUNT?total:avail)/1048576.f;
        break;
    case PN_D_KEY_STUCK: v->val=bsp_keys_raw();break;
    case PN_D_C6_FW: case PN_D_C6_BOOT: case PN_D_C6_DROP: case PN_D_C6_TEMP: case PN_D_CLK_FREQ:
    case PN_D_C6_SDIO_ECHO: return check_radio(item,v);
    case PN_D_NFC_TAG:
        if(bsp_nfc_uid(uid)!=PN_OK) return PN_E_IO;
        v->val=uid[0];break;
    case PN_D_MIC_ALIVE: case PN_D_MIC_PAIR12: case PN_D_MIC_PAIR34:
    case PN_D_MIC_CH1_NOISE: case PN_D_MIC_CH2_NOISE: case PN_D_MIC_CH3_NOISE: case PN_D_MIC_CH4_NOISE:
    case PN_D_MIC_BALANCE: return check_mic(item,v);
    case PN_D_TP_ID:
        if(plat_display_touch_info(&touch)!=PN_OK) return PN_E_IO;
        v->val=touch.chip==0xcaca220eU && touch.tx==12 && touch.rx==16;break;
    case PN_D_TP_RAW: {
        uint16_t raw[192];
        if(plat_display_touch_raw(raw,192)!=PN_OK) return PN_E_IO;
        uint32_t sum=0;
        for(int i=0;i<192;i++) sum+=raw[i];
        if(!sum) return PN_E_IO;
        float avg=sum/192.f,peak=0;
        for(int i=0;i<192;i++) peak=fmaxf(peak,fabsf(raw[i]-avg));
        v->val=100.f*peak/avg;break;
    }
    case PN_D_USB_ENUM: v->val=plat_usb_speed(); break;
    case PN_D_USB_ECHO: {
        int rc=plat_usb_echo(4096,&wrong);
        if(rc) return rc;
        v->val=wrong;break;
    }
    default: return PN_E_UNSUPPORTED;
    }
    return PN_OK;
}

int pn_hw_crash(void *ctx,pn_crash_t *out)
{
    (void)ctx;
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
    size_t addr=0,size=0;
    esp_err_t rc=esp_core_dump_image_get(&addr,&size);
    if(rc==ESP_ERR_NOT_FOUND) return PN_E_NOTFOUND;
    if(rc!=ESP_OK || esp_core_dump_image_check()!=ESP_OK) return PN_E_IO;
    out->size=size;
    snprintf(out->why,sizeof out->why,"Flash 中有崩溃转储");
    return PN_OK;
#else
    return PN_E_UNSUPPORTED;
#endif
}
