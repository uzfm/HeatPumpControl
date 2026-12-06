#include "dashboard_config.h"
#include "nvs.h"
#include "cJSON.h"
#include <stdlib.h>
#include <string.h>
#define LIMIT 20000
esp_err_t dashboard_config_get(httpd_req_t *req){
 nvs_handle_t h;char *text=NULL;size_t n=0;
 if(nvs_open("dashboard",NVS_READONLY,&h)==ESP_OK){if(nvs_get_blob(h,"layout",NULL,&n)==ESP_OK&&n<=LIMIT){text=calloc(1,n+1);if(text&&nvs_get_blob(h,"layout",text,&n)!=ESP_OK){free(text);text=NULL;}}nvs_close(h);}
 httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");esp_err_t e=httpd_resp_sendstr(req,text?text:"null");free(text);return e;
}
esp_err_t dashboard_config_post(httpd_req_t *req){
 if(req->content_len<2||req->content_len>=LIMIT)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Layout exceeds 20 KB");
 char *text=malloc(req->content_len+1);if(!text)return ESP_ERR_NO_MEM;int n=0;
 while(n<req->content_len){int k=httpd_req_recv(req,text+n,req->content_len-n);if(k<=0){free(text);return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Incomplete layout");}n+=k;}text[n]=0;
 cJSON *json=cJSON_Parse(text);cJSON *cards=cJSON_GetObjectItem(json,"cards"),*charts=cJSON_GetObjectItem(json,"charts");
 bool valid=cJSON_IsObject(json)&&cJSON_IsArray(cards)&&cJSON_IsArray(charts)&&cJSON_GetArraySize(cards)<=32&&cJSON_GetArraySize(charts)<=16;
 cJSON_Delete(json);if(!valid){free(text);return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid dashboard layout");}
 nvs_handle_t h;esp_err_t e=nvs_open("dashboard",NVS_READWRITE,&h);if(e==ESP_OK){e=nvs_set_blob(h,"layout",text,strlen(text)+1);if(e==ESP_OK)e=nvs_commit(h);nvs_close(h);}free(text);
 if(e!=ESP_OK){return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Layout not saved");}
 return dashboard_config_get(req);
}
