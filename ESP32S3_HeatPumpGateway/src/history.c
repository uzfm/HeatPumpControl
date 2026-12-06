#include "history.h"
#include "history_csv.h"
#include "telemetry.h"
#include "storage.h"
#include "daily_log.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

#define CACHE_SLOTS 8
typedef struct {int slot;int64_t from,to;} query_t;
typedef struct {int64_t from,to,updated,used;hc_point_t *points;hc_stats_t stats;unsigned files;bool occupied,pending;} cache_t;
static SemaphoreHandle_t mutex;
static QueueHandle_t jobs;
static cache_t cache[CACHE_SLOTS];
static bool progress(void *context){(void)context;vTaskDelay(1);return true;}
static bool calendar_file(const char *name,int *day){
    char clean[160];size_t len=strlen(name);if(len>7&&!strcmp(name+len-7,".legacy")){if(len-7>=sizeof(clean))return false;memcpy(clean,name,len-7);clean[len-7]=0;name=clean;}
    int hour,d,m,y,n=0;
    if(sscanf(name,"%2d_%2d_%2d_%4d.csv%n",&hour,&d,&m,&y,&n)==4&&n==(int)strlen(name)&&hour>=0&&hour<24){}
    else if(sscanf(name,"day_%4d-%2d-%2d.csv%n",&y,&m,&d,&n)!=3||n!=(int)strlen(name))return false;
    if(y<2000||y>2200||m<1||m>12||d<1||d>31)return false;
    *day=y*10000+m*100+d;return true;
}
static void worker(void *arg){
    query_t q;
    while(xQueueReceive(jobs,&q,portMAX_DELAY)==pdTRUE){
        hc_point_t *points=calloc(HC_POINTS,sizeof(*points));hc_stats_t stats={.progress=progress};unsigned count=0;
        if(!points){xSemaphoreTake(mutex,portMAX_DELAY);cache[q.slot].pending=false;xSemaphoreGive(mutex);continue;}
        DIR *dir=opendir("/sdcard/heatpump");if(!dir)stats.partial=true;
        struct dirent *entry;int first=daily_log_day(q.from*1000),last=daily_log_day((q.to-1)*1000);
        while(dir&&(entry=readdir(dir))){
            int day;if(!calendar_file(entry->d_name,&day)||day<first||day>last)continue;
            char csv[320],index[336];snprintf(csv,sizeof(csv),"/sdcard/heatpump/%s",entry->d_name);snprintf(index,sizeof(index),"%s.hc2",csv);
            hc_collect(csv,index,q.from,q.to,points,&stats);count++;
            xSemaphoreTake(mutex,portMAX_DELAY);cache[q.slot].stats=stats;cache[q.slot].files=count;xSemaphoreGive(mutex);
        }
        if(dir)closedir(dir);
        xSemaphoreTake(mutex,portMAX_DELAY);cache_t *c=&cache[q.slot];hc_point_t *old=c->points;c->points=points;c->updated=esp_timer_get_time();c->stats=stats;c->files=count;c->pending=false;xSemaphoreGive(mutex);free(old);
        ESP_LOGI("history","CSV archive: files=%u scanned=%lu accepted=%lu cached_minutes=%lu invalid=%lu other_sources=%lu partial=%d",count,(unsigned long)stats.scanned,(unsigned long)stats.accepted,(unsigned long)stats.indexed,(unsigned long)stats.invalid,(unsigned long)stats.other,stats.partial);
    }
}
void history_init(void){mutex=xSemaphoreCreateMutex();jobs=xQueueCreate(CACHE_SLOTS,sizeof(query_t));configASSERT(mutex&&jobs);configASSERT(xTaskCreate(worker,"history_csv",8192,NULL,2,NULL)==pdPASS);}
/* CSV preserves the validity of each channel; legacy binary rollups do not. */
void history_accept(int64_t epoch_ms,const float *values){(void)epoch_ms;(void)values;}
bool history_flush(void){return true;}
esp_err_t history_get(httpd_req_t *req){
    char query[128],a[24],b[24];
    if(httpd_req_get_url_query_str(req,query,sizeof(query))!=ESP_OK||httpd_query_key_value(query,"from",a,sizeof(a))!=ESP_OK||httpd_query_key_value(query,"to",b,sizeof(b))!=ESP_OK)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"from/to UTC seconds required");
    char *ae,*be;int64_t from=strtoll(a,&ae,10),to=strtoll(b,&be,10);
    if(*ae||*be||from<946684800||to>4102444800LL||to<=from||to-from>367LL*86400)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid calendar period");
    esp_err_t recent;if(to-from<=901&&telemetry_recent(req,from,to,&recent))return recent;
    if(!mutex||!storage_ready()){httpd_resp_set_status(req,"503 Service Unavailable");return httpd_resp_sendstr(req,"Archive unavailable");}
    xSemaphoreTake(mutex,portMAX_DELAY);int slot=-1;int64_t now=esp_timer_get_time();
    for(int i=0;i<CACHE_SLOTS;i++)if(cache[i].occupied&&cache[i].from==from&&cache[i].to==to){slot=i;break;}
    if(slot<0){for(int i=0;i<CACHE_SLOTS;i++)if(!cache[i].pending&&(slot<0||!cache[i].occupied||cache[i].used<cache[slot].used)){slot=i;if(!cache[i].occupied)break;}
        if(slot>=0){free(cache[slot].points);memset(&cache[slot],0,sizeof(cache[slot]));cache[slot].occupied=true;cache[slot].from=from;cache[slot].to=to;}}
    if(slot<0){xSemaphoreGive(mutex);httpd_resp_set_status(req,"503 Service Unavailable");return httpd_resp_sendstr(req,"Archive busy; retry shortly");}
    cache_t *c=&cache[slot];c->used=now;
    if(!c->pending&&(!c->points||now-c->updated>=60000000)){query_t job={slot,from,to};if(xQueueSend(jobs,&job,0)==pdTRUE)c->pending=true;}
    bool waiting=c->pending;hc_stats_t stats=c->stats;unsigned file_count=c->files;
    bool hit=c->points!=NULL;hc_point_t *copy=hit?malloc(HC_POINTS*sizeof(*copy)):NULL;if(copy)memcpy(copy,c->points,HC_POINTS*sizeof(*copy));
    xSemaphoreGive(mutex);
    httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");
    if(!copy){if(hit)return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Not enough memory");httpd_resp_set_status(req,"202 Accepted");return httpd_resp_sendstr(req,"{\"pending\":true,\"source\":\"stm32_csv\",\"points\":[]}");}
    char json[1024];int resolution=(int)((to-from+HC_POINTS-1)/HC_POINTS);if(resolution<60)resolution=60;
    snprintf(json,sizeof(json),"{\"source\":\"stm32_csv\",\"from_seconds\":%lld,\"to_seconds\":%lld,\"available_from_seconds\":%lld,\"available_to_seconds\":%lld,\"resolution_seconds\":%d,\"pending\":false,\"refreshing\":%s,\"partial\":%s,\"files\":%u,\"scanned_rows\":%lu,\"ignored_other_sources\":%lu,\"invalid_rows\":%lu,\"points\":[",(long long)from,(long long)to,(long long)stats.first_epoch,(long long)stats.last_epoch,resolution,waiting?"true":"false",stats.partial?"true":"false",file_count,(unsigned long)stats.scanned,(unsigned long)stats.other,(unsigned long)stats.invalid);
    esp_err_t error=httpd_resp_sendstr_chunk(req,json);bool first=true;
    for(int i=0;i<HC_POINTS&&error==ESP_OK;i++)if(copy[i].count){
        int n=snprintf(json,sizeof(json),"%s{\"epoch_ms\":%lld,\"count\":%lu,\"values\":[",first?"":",",(long long)((from+(int64_t)i*(to-from)/HC_POINTS)*1000),(unsigned long)copy[i].count);first=false;
        for(int k=0;k<HC_CHANNELS;k++){if(copy[i].counts[k])n+=snprintf(json+n,sizeof(json)-n,"%s%.4f",k?",":"",copy[i].sum[k]/copy[i].counts[k]);else n+=snprintf(json+n,sizeof(json)-n,"%snull",k?",":"");}
        snprintf(json+n,sizeof(json)-n,"]}");error=httpd_resp_sendstr_chunk(req,json);
    }
    free(copy);if(error!=ESP_OK)return error;if(httpd_resp_sendstr_chunk(req,"]}")!=ESP_OK)return ESP_FAIL;return httpd_resp_send_chunk(req,NULL,0);
}
