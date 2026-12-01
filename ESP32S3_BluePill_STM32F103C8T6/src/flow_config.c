#include "flow_config.h"
#include "nvs.h"
#include "cJSON.h"
#include <stdio.h>
#include <math.h>
static uint32_t seconds=1,pulses=897;
static bool allowed(uint32_t v){return v==1||v==5||v==10||v==30||v==60;}
void flow_config_init(void){nvs_handle_t h;if(nvs_open("flow",NVS_READONLY,&h)==ESP_OK){nvs_get_u32(h,"seconds",&seconds);nvs_get_u32(h,"pulses",&pulses);nvs_close(h);}if(!allowed(seconds))seconds=1;if(pulses<1||pulses>10000)pulses=897;}
uint32_t flow_accumulation_s(void){return seconds;}
uint32_t flow_pulses_per_liter(void){return pulses;}
esp_err_t flow_get(httpd_req_t *req){char out[192];snprintf(out,sizeof(out),"{\"model\":\"YF-B5-S\",\"pulses_per_liter\":%lu,\"accumulation_s\":%lu}",(unsigned long)pulses,(unsigned long)seconds);httpd_resp_set_type(req,"application/json");return httpd_resp_sendstr(req,out);}
esp_err_t flow_post(httpd_req_t *req){char body[256];if(req->content_len<2||req->content_len>=sizeof(body))return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid flow settings");int n=httpd_req_recv(req,body,req->content_len);if(n<=0)return ESP_FAIL;body[n]=0;cJSON *j=cJSON_Parse(body);cJSON *s=j?cJSON_GetObjectItem(j,"accumulation_s"):NULL,*p=j?cJSON_GetObjectItem(j,"pulses_per_liter"):NULL;bool ok=cJSON_IsNumber(s)&&cJSON_IsNumber(p)&&allowed((uint32_t)s->valuedouble)&&s->valuedouble==floor(s->valuedouble)&&p->valuedouble>=1&&p->valuedouble<=10000;if(!ok){cJSON_Delete(j);return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Accumulation: 1, 5, 10, 30 or 60 s; pulses: 1..10000");}uint32_t ns=(uint32_t)s->valuedouble,np=(uint32_t)p->valuedouble;cJSON_Delete(j);nvs_handle_t h;esp_err_t e=nvs_open("flow",NVS_READWRITE,&h);if(e==ESP_OK){e=nvs_set_u32(h,"seconds",ns);if(e==ESP_OK)e=nvs_set_u32(h,"pulses",np);if(e==ESP_OK)e=nvs_commit(h);nvs_close(h);}if(e!=ESP_OK)return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Flow settings not persisted");seconds=ns;pulses=np;return flow_get(req);}
