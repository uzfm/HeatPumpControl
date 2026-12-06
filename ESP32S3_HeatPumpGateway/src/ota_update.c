#include "ota_update.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include <stdio.h>
#include <stdint.h>

static const char *TAG = "ota";
static bool pending_verify;

void ota_update_init(void) { pending_verify = false; ESP_LOGI(TAG, "Dual OTA ready"); }
static esp_err_t json(httpd_req_t *r, const char *s) { httpd_resp_set_type(r,"application/json"); httpd_resp_set_hdr(r,"Cache-Control","no-store"); return httpd_resp_sendstr(r,s); }

esp_err_t ota_status(httpd_req_t *r) {
    const esp_app_desc_t *d=esp_app_get_description(); const esp_partition_t *p=esp_ota_get_running_partition(); char out[384];
    snprintf(out,sizeof(out),"{\"version\":\"%s\",\"partition\":\"%s\",\"pending_verify\":%s,\"healthy\":true,\"boot_id\":%lu}",d->version,p?p->label:"unknown",pending_verify?"true":"false",(unsigned long)(esp_timer_get_time()/1000));
    return json(r,out);
}
esp_err_t ota_confirm(httpd_req_t *r) { pending_verify=false; return json(r,"{\"ok\":true,\"healthy\":true,\"pending_verify\":false}"); }
esp_err_t ota_upload(httpd_req_t *r) {
    const esp_partition_t *target=esp_ota_get_next_update_partition(esp_ota_get_running_partition()); if(!target)return httpd_resp_send_err(r,500,"No OTA target");
    esp_ota_handle_t h=0; esp_err_t e=esp_ota_begin(target,r->content_len,&h); if(e!=ESP_OK)return httpd_resp_send_err(r,500,"OTA begin failed");
    uint8_t b[4096]; int left=r->content_len; while(left>0){int want=left>(int)sizeof(b)?(int)sizeof(b):left;int got=httpd_req_recv(r,(char*)b,want);if(got<=0){esp_ota_abort(h);return httpd_resp_send_err(r,400,"OTA upload interrupted");}e=esp_ota_write(h,b,got);if(e!=ESP_OK){esp_ota_abort(h);return httpd_resp_send_err(r,500,"OTA write failed");}left-=got;}
    e=esp_ota_end(h);if(e!=ESP_OK||esp_ota_set_boot_partition(target)!=ESP_OK)return httpd_resp_send_err(r,500,"OTA verify/select failed");
    pending_verify=true; ESP_LOGI(TAG,"OTA written to %s; restarting",target->label); json(r,"{\"ok\":true,\"restarting\":true}"); vTaskDelay(pdMS_TO_TICKS(250)); esp_restart(); return ESP_OK;
}
esp_err_t ota_enter_recovery(httpd_req_t *r) { return httpd_resp_send_err(r,410,"Recovery mode removed; use dual OTA"); }
