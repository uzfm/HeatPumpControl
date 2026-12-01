#include "stream_config.h"
#include "uart_transport.h"
#include "nvs.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdatomic.h>
static atomic_uint tx_ms=1000,record_ms=1000;
uint32_t stream_transmit_ms(void){return atomic_load(&tx_ms);}
uint32_t stream_record_ms(void){return atomic_load(&record_ms);}
static bool read_stm(uint32_t *value){uint8_t p[6]={0,1};uint16_t n=4;return uart_rpc(0x40,p,6,0x41,(uint8_t*)value,&n)&&n==4;}
static bool apply(uint32_t value){uint8_t p[6]={1,1},reply[3];memcpy(p+2,&value,4);uint16_t n=3;if(!uart_rpc(0x40,p,6,2,reply,&n)||n!=3||reply[0]!=0x40||reply[2])return false;uint32_t actual;return read_stm(&actual)&&actual==value;}
static void sync_task(void *arg){for(;;){vTaskDelay(pdMS_TO_TICKS(10000));uint32_t actual;if(read_stm(&actual)&&actual!=stream_transmit_ms())apply(stream_transmit_ms());}}
void stream_config_init(void){nvs_handle_t h;uint32_t a=1000,b=1000;if(nvs_open("stream",NVS_READONLY,&h)==ESP_OK){nvs_get_u32(h,"tx_ms",&a);nvs_get_u32(h,"record_ms",&b);nvs_close(h);}if(a>=100&&a<=60000)tx_ms=a;if(b>=1000&&b<=60000)record_ms=b;xTaskCreate(sync_task,"stream_sync",4096,NULL,3,NULL);}
esp_err_t stream_get(httpd_req_t *req){uint32_t actual=0;bool online=read_stm(&actual);char json[256];snprintf(json,sizeof(json),"{\"transmit_ms\":%lu,\"record_ms\":%lu,\"actual_transmit_ms\":%lu,\"stm32_online\":%s}",(unsigned long)stream_transmit_ms(),(unsigned long)stream_record_ms(),(unsigned long)actual,online?"true":"false");httpd_resp_set_type(req,"application/json");return httpd_resp_sendstr(req,json);}
esp_err_t stream_post(httpd_req_t *req){char body[256];if(req->content_len<2||req->content_len>=sizeof(body))return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid interval JSON");int got=0;while(got<req->content_len){int n=httpd_req_recv(req,body+got,req->content_len-got);if(n<=0)return ESP_FAIL;got+=n;}body[got]=0;cJSON *j=cJSON_Parse(body),*a=cJSON_GetObjectItem(j,"transmit_ms"),*b=cJSON_GetObjectItem(j,"record_ms");bool valid=cJSON_IsNumber(a)&&cJSON_IsNumber(b)&&isfinite(a->valuedouble)&&isfinite(b->valuedouble)&&a->valuedouble>=100&&a->valuedouble<=60000&&b->valuedouble>=1000&&b->valuedouble<=60000&&floor(a->valuedouble)==a->valuedouble&&floor(b->valuedouble)==b->valuedouble;if(!valid){cJSON_Delete(j);return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Transmit: 100..60000 ms; archive: 1000..60000 ms");}uint32_t tx=a->valueint,rec=b->valueint;cJSON_Delete(j);if(!apply(tx))return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"STM32 interval not acknowledged/read back");nvs_handle_t h;esp_err_t e=nvs_open("stream",NVS_READWRITE,&h);if(e==ESP_OK){e=nvs_set_u32(h,"tx_ms",tx);if(e==ESP_OK)e=nvs_set_u32(h,"record_ms",rec);if(e==ESP_OK)e=nvs_commit(h);nvs_close(h);}if(e!=ESP_OK)return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Interval not persisted");tx_ms=tx;record_ms=rec;return stream_get(req);}
