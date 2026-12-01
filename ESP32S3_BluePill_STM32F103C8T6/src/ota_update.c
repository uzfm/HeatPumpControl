#include "ota_update.h"
#include "restart.h"
#include "storage.h"
#include "telemetry.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "esp_ota_ops.h"
#include "esp_app_format.h"
#include "esp_app_desc.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static bool require_sd=true;
static uint32_t last_target,last_result;
static const char *TAG="web_ota";
static bool pending(void)
{
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(),&state)==ESP_OK&&state==ESP_OTA_IMG_PENDING_VERIFY;
}
static bool healthy(void)
{
    return esp_timer_get_time()>10000000&&telemetry_healthy()&&(!require_sd||storage_ready());
}
static esp_err_t update_record(uint32_t target,uint32_t result,bool sd)
{
    nvs_handle_t h;esp_err_t err=nvs_open("web_ota",NVS_READWRITE,&h);
    if(err!=ESP_OK)return err;
    err=nvs_set_u32(h,"target",target);
    if(err==ESP_OK)err=nvs_set_u32(h,"result",result);
    if(err==ESP_OK)err=nvs_set_u8(h,"need_sd",sd);
    if(err==ESP_OK)err=nvs_commit(h);
    nvs_close(h);
    if(err==ESP_OK){last_target=target;last_result=result;require_sd=sd;}
    return err;
}
static void rollback_guard(void *arg)
{
    while(pending()){
        if(esp_timer_get_time()>90000000){
            ESP_LOGE(TAG,"New firmware not confirmed within 90 seconds; rolling back");
            if(app_schedule_restart(NULL,true)!=ESP_OK)ESP_LOGW(TAG,"Restart already scheduled");
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    vTaskDelete(NULL);
}
void ota_update_init(void)
{
    nvs_handle_t h;ESP_ERROR_CHECK(nvs_open("web_ota",NVS_READWRITE,&h));
    nvs_get_u32(h,"target",&last_target);nvs_get_u32(h,"result",&last_result);
    uint8_t sd=1;nvs_get_u8(h,"need_sd",&sd);require_sd=sd;
    nvs_close(h);
    const esp_partition_t *running=esp_ota_get_running_partition();
    if(last_result==1&&last_target!=running->address){
        update_record(last_target,3,require_sd);
        ESP_LOGW(TAG,"Previous update was not activated or was rolled back; running %s",running->label);
    }
    if(pending())configASSERT(xTaskCreate(rollback_guard,"ota_guard",4096,NULL,4,NULL)==pdPASS);
    ESP_LOGI(TAG,"OTA ready; slot=%s, pending=%d",running->label,pending());
}
static esp_err_t error_reply(httpd_req_t *req,httpd_err_code_t code,const char *text)
{
    httpd_resp_set_hdr(req,"Connection","close");
    return httpd_resp_send_err(req,code,text);
}
static bool authorized(httpd_req_t *req)
{
    char origin[160],host[128],expected[160];
    if(httpd_req_get_hdr_value_len(req,"Origin")){
        if(httpd_req_get_hdr_value_str(req,"Origin",origin,sizeof(origin))!=ESP_OK||httpd_req_get_hdr_value_str(req,"Host",host,sizeof(host))!=ESP_OK)return false;
        snprintf(expected,sizeof(expected),"https://%s",host);if(strcmp(origin,expected))return false;
    }
    return true;
}
static bool empty_body(httpd_req_t *req)
{
    if(req->content_len!=2)return false;
    char body[2];int n=0;
    while(n<2){int count=httpd_req_recv(req,body+n,2-n);if(count<=0)return false;n+=count;}
    return !memcmp(body,"{}",2);
}
static void app_hash(const esp_app_desc_t *desc,char out[65])
{
    for(int i=0;i<32;i++)snprintf(out+i*2,3,"%02x",desc->app_elf_sha256[i]);
}
esp_err_t ota_status(httpd_req_t *req)
{
    const esp_partition_t *part=esp_ota_get_running_partition();
    const esp_partition_t *next=esp_ota_get_next_update_partition(NULL);
    const esp_app_desc_t *desc=esp_app_get_description();char hash[65];app_hash(desc,hash);
    char json[700];
    snprintf(json,sizeof(json),"{\"version\":\"%s\",\"partition\":\"%s\",\"boot_id\":%lu,\"app_sha256\":\"%s\",\"pending_verify\":%s,\"healthy\":%s,\"confirm_deadline_seconds\":90,\"uptime_seconds\":%lld,\"can_rollback\":%s,\"max_image_bytes\":%lu,\"last_result\":\"%s\",\"restarting\":%s}",
        desc->version,part->label,(unsigned long)telemetry_boot_id(),hash,pending()?"true":"false",healthy()?"true":"false",(long long)(esp_timer_get_time()/1000000),esp_ota_check_rollback_is_possible()?"true":"false",(unsigned long)(next?next->size:0),last_result==3?"rolled_back":last_result==2?"confirmed":last_result==1?"awaiting_confirmation":"none",app_restart_pending()?"true":"false");
    httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");return httpd_resp_sendstr(req,json);
}
esp_err_t ota_upload(httpd_req_t *req)
{
    if(!authorized(req))return error_reply(req,HTTPD_403_FORBIDDEN,"Invalid request origin");
    if(pending()||app_restart_pending())return error_reply(req,HTTPD_400_BAD_REQUEST,"Confirm current firmware or wait for restart first");
    const esp_partition_t *target=esp_ota_get_next_update_partition(NULL);
    size_t prefix=sizeof(esp_image_header_t)+sizeof(esp_image_segment_header_t)+sizeof(esp_app_desc_t);
    if(!target||req->content_len<(int)prefix||req->content_len>target->size)return error_reply(req,HTTPD_400_BAD_REQUEST,"Invalid firmware size");
    char type[64];
    if(httpd_req_get_hdr_value_str(req,"Content-Type",type,sizeof(type))!=ESP_OK||strcmp(type,"application/octet-stream"))return error_reply(req,HTTPD_400_BAD_REQUEST,"Raw application .bin required");
    uint8_t *buffer=malloc(4096);if(!buffer)return error_reply(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Not enough memory");
    size_t received=0;int timeouts=0;int64_t deadline=esp_timer_get_time()+180000000;
    while(received<prefix){
        int n=httpd_req_recv(req,(char *)buffer+received,prefix-received);
        if(n==HTTPD_SOCK_ERR_TIMEOUT&&++timeouts<3)continue;
        if(n<=0){free(buffer);return error_reply(req,HTTPD_400_BAD_REQUEST,"Incomplete image header");}
        received+=n;
    }
    esp_image_header_t image;esp_app_desc_t candidate;
    memcpy(&image,buffer,sizeof(image));memcpy(&candidate,buffer+sizeof(image)+sizeof(esp_image_segment_header_t),sizeof(candidate));
    const esp_app_desc_t *current=esp_app_get_description();
    if(image.magic!=ESP_IMAGE_HEADER_MAGIC||image.chip_id!=ESP_CHIP_ID_ESP32S3||candidate.magic_word!=ESP_APP_DESC_MAGIC_WORD||memcmp(candidate.project_name,current->project_name,sizeof(candidate.project_name))||!memchr(candidate.version,0,sizeof(candidate.version))||!strstr(candidate.version,"-ota1")){
        free(buffer);return error_reply(req,HTTPD_400_BAD_REQUEST,"Wrong chip/project or firmware lacks ota1 rollback support");
    }
    esp_ota_handle_t handle;esp_err_t err=esp_ota_begin(target,req->content_len,&handle);
    if(err!=ESP_OK){free(buffer);return error_reply(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Cannot start inactive-slot update");}
    err=esp_ota_write(handle,buffer,received);
    while(err==ESP_OK&&received<req->content_len){
        if(esp_timer_get_time()>deadline){err=ESP_ERR_TIMEOUT;break;}
        size_t wanted=req->content_len-received;if(wanted>4096)wanted=4096;
        int n=httpd_req_recv(req,(char *)buffer,wanted);
        if(n==HTTPD_SOCK_ERR_TIMEOUT&&++timeouts<3)continue;
        if(n<=0){err=ESP_FAIL;break;}
        timeouts=0;err=esp_ota_write(handle,buffer,n);received+=n;
    }
    free(buffer);
    if(err!=ESP_OK){esp_ota_abort(handle);return error_reply(req,HTTPD_400_BAD_REQUEST,"Upload interrupted; current firmware unchanged");}
    err=esp_ota_end(handle);
    if(err!=ESP_OK)return error_reply(req,HTTPD_400_BAD_REQUEST,"Image integrity validation failed; current firmware unchanged");
    if(update_record(target->address,1,storage_ready())!=ESP_OK)return error_reply(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Cannot save update metadata");
    if(app_schedule_restart(target,false)!=ESP_OK)return error_reply(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Cannot schedule update restart");
    char hash[65];app_hash(&candidate,hash);char json[240];
    snprintf(json,sizeof(json),"{\"restarting\":true,\"target\":\"%s\",\"app_sha256\":\"%s\",\"before_boot_id\":%lu}",target->label,hash,(unsigned long)telemetry_boot_id());
    httpd_resp_set_type(req,"application/json");return httpd_resp_sendstr(req,json);
}
esp_err_t ota_confirm(httpd_req_t *req)
{
    if(!authorized(req))return error_reply(req,HTTPD_403_FORBIDDEN,"Invalid request origin");
    if(!empty_body(req))return error_reply(req,HTTPD_400_BAD_REQUEST,"Expected empty JSON object");
    if(!pending()||!healthy())return error_reply(req,HTTPD_400_BAD_REQUEST,"New firmware is not ready for confirmation");
    if(esp_ota_mark_app_valid_cancel_rollback()!=ESP_OK)return error_reply(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Cannot confirm firmware");
    update_record(esp_ota_get_running_partition()->address,2,require_sd);
    return ota_status(req);
}
esp_err_t ota_rollback(httpd_req_t *req)
{
    if(!authorized(req))return error_reply(req,HTTPD_403_FORBIDDEN,"Invalid request origin");
    if(!empty_body(req)||!esp_ota_check_rollback_is_possible())return error_reply(req,HTTPD_400_BAD_REQUEST,"No valid previous firmware available");
    if(app_schedule_restart(NULL,true)!=ESP_OK)return error_reply(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Cannot schedule rollback");
    httpd_resp_set_type(req,"application/json");return httpd_resp_sendstr(req,"{\"restarting\":true}");
}
