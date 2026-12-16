#include "pn_core.h"
#include "pn_diag_gen.h"
#include "pn_ui.h"
#include "pn_ui_p4.h"
#include "bsp.h"
#include "plat_sys.h"
#include "plat_audio.h"
#include "plat_display.h"
#include "plat_radio.h"
#include "plat_kv.h"
#include "plat_crypto.h"
#include "plat_store.h"
#include "plat_jobs.h"
#include "plat_http.h"
#include "plat_ota.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_mac.h"
#include "esp_flash.h"
#include "esp_psram.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <sys/time.h>
#include <string.h>
#include "sdkconfig.h"

static int nibble(char c)
{
    if(c>='0' && c<='9') return c-'0';
    if(c>='A' && c<='F') return c-'A'+10;
    if(c>='a' && c<='f') return c-'a'+10;
    return -1;
}
static bool key_bytes(uint8_t key[64],const char *hex)
{
    if(!*hex) return true;
    if(strlen(hex)!=128) return false;
    for(int i=0;i<64;i++) {
        int a=nibble(hex[2*i]),b=nibble(hex[2*i+1]);
        if(a<0 || b<0) return false;
        key[i]=(uint8_t)(a*16+b);
    }
    return true;
}

static TaskHandle_t task;
static bool fonts_ok;
static void kick(void *ctx) { xTaskNotifyGive(task); }
static void *allocate(void *ctx,size_t n) { return plat_psram(n); }
static void release(void *ctx,void *p) { plat_free(p); }
static int64_t now(void *ctx) { return plat_now_ms(); }
static int64_t epoch(void *ctx,bool *valid)
{
    struct timeval tv={0};
    *valid=gettimeofday(&tv,NULL)==0 && tv.tv_sec>=1577836800;
    return (int64_t)tv.tv_sec*1000+tv.tv_usec/1000;
}
static void log_msg(void *ctx,pn_log_lv_t level,const char *tag,const char *msg)
{
    esp_log_write((esp_log_level_t)(level+1),tag,"%s\n",msg);
}
static int post(void *ctx,const pn_ev_t *ev) { return pn_core_post(ctx,ev); }
static void intent(void *ctx,const pn_intent_t *in)
{
    pn_ev_t e={.type=PN_EV_INTENT,.t_ms=plat_now_ms()}; e.u.intent=*in;
    if(post(ctx,&e)) ESP_LOGW("ui","input queue full");
}
int pn_hw_check(int item,pn_diag_raw_t *v);
int pn_hw_crash(void *ctx,pn_crash_t *out);
static int diag(void *ctx,const char *id,pn_diag_raw_t *v)
{
    esp_chip_info_t chip; int temp; uint32_t flash;
    bsp_batt_t battery;
    switch(pn_diag_find(id)) {
    case PN_D_CHIP_REV: esp_chip_info(&chip); v->val=chip.revision;break;
    case PN_D_CHIP_TEMP: if(!bsp_temp_c(&temp))return PN_E_IO; v->val=temp;break;
    case PN_D_MEM_SIZE:v->val=esp_psram_get_size()/1048576.0f;break;
    case PN_D_MEM_HEAP:v->val=heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)/1024.0f;break;
    case PN_D_FLASH_ID:if(esp_flash_read_id(NULL,&flash)!=ESP_OK)return PN_E_IO; v->val=flash;break;
    case PN_D_FW_ASSETS:v->val=fonts_ok;break;
    case PN_D_PWR_VBAT:temp=bsp_batt_read_mv(); if(temp<0)return PN_E_IO; v->val=temp;break;
    case PN_D_PWR_EXT:bsp_batt_get(&battery);if(!battery.valid)return PN_E_IO;v->val=battery.ext;break;
    default:return pn_hw_check(pn_diag_find(id),v);
    }
    return PN_OK;
}
static int tap(void *ctx,uint16_t x,uint16_t y,uint16_t x2,uint16_t y2,uint16_t ms)
{
    return plat_display_tap(x,y,x2,y2,ms);
}
static const pn_diag_port_t checks={.run=diag,.tap=tap,.crash=pn_hw_crash};
static void run(void *arg)
{
    task=xTaskGetCurrentTaskHandle();
    pn_port_t port={.now_ms=now,.epoch_ms=epoch,.log=log_msg,.alloc=allocate,.free=release,
        .submit=plat_jobs_submit,.kick=kick,.http=plat_http_do,.fs=plat_store_port(),.kv=plat_kv_port(),
        .crypto=plat_crypto_port(),.radio=plat_radio_port(),.audio=plat_audio_port(),.sys=plat_sys_port(),
        .ota=plat_ota_port(),.diag=&checks};
    pn_core_cfg_t cfg={.fw_p4=esp_app_get_description()->version,.fw_c6="",.fw_res="",.hw="V3",.model="PN1"};
#if CONFIG_PN_ALLOW_LOCAL_ISSUER
    cfg.allow_local_issuer=true;
    ESP_LOGW("core","LAB firmware: local phone binding enabled");
#endif
    if(!key_bytes(cfg.cloud_pub[0],CONFIG_PN_CLOUD_PUB1) ||
       !key_bytes(cfg.cloud_pub[1],CONFIG_PN_CLOUD_PUB2) ||
       !key_bytes(cfg.ota_pub,CONFIG_PN_OTA_PUB) ||
       esp_efuse_mac_get_default(cfg.fake_mac)!=ESP_OK) {
        ESP_LOGE("core","invalid provisioning configuration");
        vTaskDelete(NULL);
        return;
    }
    pn_core_t *c=pn_core_create(&port,&cfg);
    if(!c) { ESP_LOGE("core","init failed");vTaskDelete(NULL);return; }
    const bsp_boot_t *b=bsp_boot();
    pn_ev_t boot={.type=PN_EV_BOOT,.t_ms=plat_now_ms()};
    boot.u.boot.why=b->why;boot.u.boot.first_power=b->why==PN_BOOT_POWER_ON;
    pn_core_post(c,&boot);
    plat_set_post(post,c);
    for(int i=0;i<PN_CAP_COUNT;i++) {
        pn_ev_t e={.type=PN_EV_CAP,.t_ms=plat_now_ms()};
        e.u.cap.cap=i;e.u.cap.on=i==PN_CAP_LOCAL_ISSUER?cfg.allow_local_issuer:plat_cap_get(i);pn_core_post(c,&e);
    }
    if(b->wake_pins)pn_core_post_intent(c,PN_IN_TOUCH,0,0,NULL);
    pn_ui_t *ui=NULL;
    if(plat_display_get() && plat_display_lock(2000)) {
        const char *fonts=pn_ui_fonts_mount();
        fonts_ok=fonts!=NULL;
        ui=pn_ui_create(&(pn_ui_cfg_t){.disp=plat_display_get(),.intent=intent,.u=c,.font_dir=fonts});
        plat_display_unlock();
    }
    for(;;) {
        int64_t next=pn_core_step(c);
        if(ui) pn_ui_update(ui,pn_core_model(c));
        int64_t left=next-plat_now_ms();
        if(left>0) ulTaskNotifyTake(pdTRUE,1+pdMS_TO_TICKS(left>60000?60000:left));
        else taskYIELD();
    }
}
void pn_runtime_start(void)
{
    if(xTaskCreatePinnedToCore(run,"pn_core",PLAT_T_CORE_STACK,NULL,PLAT_T_CORE_PRIO,NULL,PLAT_T_CORE_CORE)!=pdPASS)
        ESP_LOGE("core","task allocation failed");
}
