#include "calibration.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "nvs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static calibration_t active;
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
#define CAL_MAGIC 0x43414c31
static bool valid(const calibration_t *c)
{
    if(c->magic!=CAL_MAGIC||!c->revision)return false;
    for(int i=0;i<CAL_CHANNELS;i++)if(!isfinite(c->gain[i])||!isfinite(c->offset[i])||c->gain[i]<0.01f||c->gain[i]>100||fabsf(c->offset[i])>100)return false;
    return true;
}
void calibration_init(void)
{
    active.magic=CAL_MAGIC;active.revision=1;
    for(int i=0;i<CAL_CHANNELS;i++)active.gain[i]=1;
    nvs_handle_t handle;
    if(nvs_open("calibration",NVS_READONLY,&handle)==ESP_OK){
        calibration_t saved;size_t n=sizeof(saved);
        if(nvs_get_blob(handle,"config",&saved,&n)==ESP_OK&&n==sizeof(saved)&&valid(&saved))active=saved;
        nvs_close(handle);
    }
    ESP_LOGI("calibration","Loaded revision %lu",(unsigned long)active.revision);
}
void calibration_copy(calibration_t *out){portENTER_CRITICAL(&lock);*out=active;portEXIT_CRITICAL(&lock);}
static esp_err_t legacy_calibration_get(httpd_req_t *req)
{
    calibration_t c;calibration_copy(&c);
    cJSON *root=cJSON_CreateObject();if(!root)return ESP_ERR_NO_MEM;
    cJSON_AddNumberToObject(root,"revision",c.revision);
    cJSON *gain=cJSON_AddArrayToObject(root,"gain"),*offset=cJSON_AddArrayToObject(root,"offset");
    for(int i=0;i<CAL_CHANNELS;i++){cJSON_AddItemToArray(gain,cJSON_CreateNumber(c.gain[i]));cJSON_AddItemToArray(offset,cJSON_CreateNumber(c.offset[i]));}
    char *json=cJSON_PrintUnformatted(root);cJSON_Delete(root);if(!json)return ESP_ERR_NO_MEM;
    httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");
    esp_err_t err=httpd_resp_sendstr(req,json);cJSON_free(json);return err;
}
static esp_err_t legacy_calibration_post(httpd_req_t *req)
{
    char type[64];
    if(httpd_req_get_hdr_value_str(req,"Content-Type",type,sizeof(type))!=ESP_OK||strncmp(type,"application/json",16))return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"application/json required");
    char origin[160],host[128],expected[160];
    if(httpd_req_get_hdr_value_len(req,"Origin")){
        if(httpd_req_get_hdr_value_str(req,"Origin",origin,sizeof(origin))!=ESP_OK||httpd_req_get_hdr_value_str(req,"Host",host,sizeof(host))!=ESP_OK)return httpd_resp_send_err(req,HTTPD_403_FORBIDDEN,"Invalid origin");
        snprintf(expected,sizeof(expected),"https://%s",host);
        if(strcmp(origin,expected))return httpd_resp_send_err(req,HTTPD_403_FORBIDDEN,"Cross-origin write rejected");
    }
    if(req->content_len<=0||req->content_len>2048)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid body length");
    char body[2049];int received=0;
    while(received<req->content_len){int n=httpd_req_recv(req,body+received,req->content_len-received);if(n<=0)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Incomplete request");received+=n;}
    body[received]=0;
    cJSON *root=cJSON_ParseWithLengthOpts(body,received+1,NULL,true);if(!root)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid JSON");
    calibration_t next;calibration_copy(&next);
    cJSON *revision=cJSON_GetObjectItemCaseSensitive(root,"revision"),*gain=cJSON_GetObjectItemCaseSensitive(root,"gain"),*offset=cJSON_GetObjectItemCaseSensitive(root,"offset");
    bool shape=cJSON_IsObject(root)&&cJSON_IsNumber(revision)&&cJSON_IsArray(gain)&&cJSON_IsArray(offset)&&cJSON_GetArraySize(gain)==CAL_CHANNELS&&cJSON_GetArraySize(offset)==CAL_CHANNELS;
    if(!shape){cJSON_Delete(root);return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"revision and 9 gain/offset values required");}
    if(revision->valuedouble!=next.revision){cJSON_Delete(root);httpd_resp_set_status(req,"409 Conflict");return httpd_resp_sendstr(req,"Calibration changed; reload settings");}
    for(int i=0;i<CAL_CHANNELS;i++){
        cJSON *g=cJSON_GetArrayItem(gain,i),*o=cJSON_GetArrayItem(offset,i);
        if(!cJSON_IsNumber(g)||!cJSON_IsNumber(o)){cJSON_Delete(root);return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Numeric coefficients required");}
        next.gain[i]=g->valuedouble;next.offset[i]=o->valuedouble;
    }
    cJSON_Delete(root);next.revision++;
    if(!valid(&next))return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Gain must be 0.01..100; offset -100..100");
    nvs_handle_t handle;esp_err_t err=nvs_open("calibration",NVS_READWRITE,&handle);
    if(err==ESP_OK){err=nvs_set_blob(handle,"config",&next,sizeof(next));if(err==ESP_OK)err=nvs_commit(handle);nvs_close(handle);}
    if(err!=ESP_OK)return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Settings were not saved");
    portENTER_CRITICAL(&lock);active=next;portEXIT_CRITICAL(&lock);
    ESP_LOGI("calibration","Saved revision %lu",(unsigned long)next.revision);
    return calibration_get(req);
}


#include "uart_transport.h"
#include <limits.h>
typedef struct __attribute__((packed)){int32_t gain,offset;uint8_t flags;} StmRecord;
typedef struct __attribute__((packed)){uint32_t magic,sequence;StmRecord record[15];uint8_t reserved[5];uint32_t crc;} StmCalibration;
static const int scales[15]={10,10,10,10,10,10,10,10,10,10,10,10,100,10,100};
static uint32_t cal_crc(const uint8_t *p,size_t n){uint32_t c=0xffffffff;while(n--){c^=*p++;for(int j=0;j<8;j++)c=(c&1)?(c>>1)^0xedb88320:c>>1;}return c^0xffffffff;}
static bool stm_read(StmCalibration *c){uint16_t n=sizeof(*c);return uart_rpc(0x32,NULL,0,0x31,(uint8_t*)c,&n)&&n==sizeof(*c)&&c->magic==0x48504331&&c->crc==cal_crc((uint8_t*)c,sizeof(*c)-4);}
static esp_err_t stm_json(httpd_req_t *req,const StmCalibration *c){
 cJSON *root=cJSON_CreateObject();cJSON_AddStringToObject(root,"source","stm32_flash");cJSON_AddNumberToObject(root,"revision",c->sequence);
 cJSON *g=cJSON_AddArrayToObject(root,"gain"),*o=cJSON_AddArrayToObject(root,"offset");
 for(int i=0;i<15;i++){cJSON_AddItemToArray(g,cJSON_CreateNumber(c->record[i].gain/1000000.0));cJSON_AddItemToArray(o,cJSON_CreateNumber(c->record[i].offset/(double)scales[i]));}
 char *json=cJSON_PrintUnformatted(root);cJSON_Delete(root);if(!json)return ESP_ERR_NO_MEM;httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");esp_err_t e=httpd_resp_sendstr(req,json);cJSON_free(json);return e;
}
esp_err_t calibration_get(httpd_req_t *req){StmCalibration c;if(!stm_read(&c))return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"STM32 GET_CALIBRATION timeout or CRC error");return stm_json(req,&c);}
esp_err_t calibration_post(httpd_req_t *req){
 if(req->content_len<=0||req->content_len>2048)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid calibration length");
 char body[2049];int got=0;while(got<req->content_len){int n=httpd_req_recv(req,body+got,req->content_len-got);if(n<=0)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Incomplete JSON");got+=n;}body[got]=0;
 cJSON *root=cJSON_Parse(body);if(!root)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid JSON");
 cJSON *g=cJSON_GetObjectItem(root,"gain"),*o=cJSON_GetObjectItem(root,"offset"),*revision=cJSON_GetObjectItem(root,"revision");
 StmCalibration before,next;
 if(!cJSON_IsNumber(revision)||cJSON_GetArraySize(g)!=15||cJSON_GetArraySize(o)!=15){cJSON_Delete(root);return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"15 gain/offset coefficients required");}
 if(!stm_read(&before)){cJSON_Delete(root);return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"STM32 calibration read failed");}next=before;
 if(revision->valuedouble!=before.sequence){cJSON_Delete(root);httpd_resp_set_status(req,"409 Conflict");return httpd_resp_sendstr(req,"Calibration changed; read STM32 again");}
 for(int i=0;i<15;i++){cJSON *a=cJSON_GetArrayItem(g,i),*b=cJSON_GetArrayItem(o,i);if(!cJSON_IsNumber(a)||!cJSON_IsNumber(b)||!isfinite(a->valuedouble)||!isfinite(b->valuedouble)||a->valuedouble<0.01||a->valuedouble>100||fabs(b->valuedouble*scales[i])>INT32_MAX){cJSON_Delete(root);return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid gain or offset");}next.record[i].gain=llround(a->valuedouble*1000000);next.record[i].offset=llround(b->valuedouble*scales[i]);}
 cJSON_Delete(root);
 for(int i=0;i<15;i++){if(memcmp(&next.record[i],&before.record[i],9)==0)continue;
 uint8_t p[10],reply[3];p[0]=i;next.record[i].flags=1;memcpy(p+1,&next.record[i],9);uint16_t n=3;
 if(!uart_rpc(0x33,p,10,0x02,reply,&n)||n!=3||reply[0]!=0x33||reply[2]!=0)return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"STM32 Flash write not acknowledged; read calibration again");
 StmCalibration verify;if(!stm_read(&verify)||memcmp(&verify.record[i],&next.record[i],9))return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"STM32 Flash readback mismatch");
 }
 if(!stm_read(&next)){return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"STM32 final read failed");}
 return stm_json(req,&next);
}
