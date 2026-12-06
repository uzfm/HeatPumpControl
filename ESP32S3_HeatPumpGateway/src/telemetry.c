#include "telemetry.h"
#include "stream_config.h"
#include "flow_config.h"
#include "storage.h"
#include "clock_service.h"
#include "calibration.h"
#include "daily_log.h"
#include "measurement_decode.h"
#include "cJSON.h"
#include <math.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_random.h"

/* One row: water in/out, refrigerant in/out, outdoor, L/min, A, V, kW.
 * All electrical power represents the entire system measured by STM32.
 * Pure water approximation: density 1 kg/L, cp 4.186 kJ/(kg K).
 * Refrigerant temperatures are diagnostic, not inputs to water calorimetry.
 */

typedef struct {
    float v[9];
    float flow_hz;
    float raw[9];
    uint32_t calibration_revision;
    uint16_t valid_mask,error_mask;
    bool cop_valid;
    double heat, cop, electricity, thermal_energy, day_electricity, day_heat;
    unsigned long sequence;
    long long uptime;
    long long epoch;
} snapshot_t;
typedef struct {int64_t epoch;float value[11];} Recent;
static Recent *recent;static unsigned recent_count,recent_pos;
static snapshot_t current;
static uint32_t boot_id,rx_packets;static int64_t last_recent_ms,last_record_ms;
static atomic_bool pause_requested,paused;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t hlw_raw[24]; static bool hlw_valid; static float hlw_candidate[3]; static uint8_t hlw_candidate_count; static float current_flow_hz;
static uint32_t u24be(const uint8_t*p){return ((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2];}
void telemetry_external_hlw_raw(const uint8_t *p,uint16_t n){if(!p||n!=24)return;uint8_t sum=0;for(int i=2;i<23;i++)sum+=p[i];if(sum!=p[23])return;uint32_t vp=u24be(p+2),vv=u24be(p+5),ip=u24be(p+8),iv=u24be(p+11),pp=u24be(p+14),pv=u24be(p+17);portENTER_CRITICAL(&lock);memcpy(hlw_raw,p,24);hlw_valid=true;if(vv&&iv&&pv){float v=((float)vp/(float)vv)*1.88f;float i=((float)ip/(float)iv);float w=((float)pp/(float)pv)*1.88f;if((p[0]&0xF0u)==0xF0u){if(p[0]&0x08u)v=0.0f;if(p[0]&0x04u)i=0.0f;if(p[0]&0x02u)w=0.0f;}bool close=hlw_candidate_count&&fabsf(v-hlw_candidate[0])<=fmaxf(5.0f,fabsf(hlw_candidate[0])*0.05f)&&fabsf(i-hlw_candidate[1])<=fmaxf(0.1f,fabsf(hlw_candidate[1])*0.05f)&&fabsf(w-hlw_candidate[2])<=fmaxf(20.0f,fabsf(hlw_candidate[2])*0.05f);if(close){if(hlw_candidate_count<3)hlw_candidate_count++;}else{hlw_candidate[0]=v;hlw_candidate[1]=i;hlw_candidate[2]=w;hlw_candidate_count=1;}if(hlw_candidate_count>=3){current.v[6]=i;current.v[7]=v;current.v[8]=w;current.valid_mask|=1u<<11;}}portEXIT_CRITICAL(&lock);}

void telemetry_init(void)
{
    boot_id=esp_random();recent=calloc(900,sizeof(Recent));
}

static void energy_update(snapshot_t *next)
{
    static int day_key;
    snapshot_t previous;
    portENTER_CRITICAL(&lock);previous=current;portEXIT_CRITICAL(&lock);
    next->electricity=previous.electricity;
    next->day_electricity=previous.day_electricity;
    next->thermal_energy=previous.thermal_energy;
    next->day_heat=previous.day_heat;
    if(isfinite(next->v[8])&&previous.uptime>0&&next->uptime>previous.uptime){
        double hours=(double)(next->uptime-previous.uptime)/3600000.0;
        if(hours>0.0&&hours<1.0){
            double kwh=(double)next->v[8]/1000.0*hours;
            next->electricity+=kwh;
            next->day_electricity+=kwh;
        }
    }
    if(isfinite(next->heat)&&previous.uptime>0&&next->uptime>previous.uptime){
        double hours=(double)(next->uptime-previous.uptime)/3600000.0;
        if(hours>0.0&&hours<1.0){double kwh=(double)next->heat*hours;next->thermal_energy+=kwh;next->day_heat+=kwh;}
    }
    int today=daily_log_day(next->epoch);
    if(today&&day_key&&today!=day_key)next->day_electricity=0.0;
    if(today)day_key=today;
}

void telemetry_external_measurement(const uint8_t *p,uint16_t length)
{
    if(!p||atomic_load(&pause_requested))return;
    hp_measurement_t measured;hp_decode_measurement(p,length,&measured);uint16_t valid=measured.valid_mask;current_flow_hz=measured.flow_hz;
    snapshot_t next={0};memcpy(next.v,measured.values,sizeof(next.v));next.valid_mask=valid;next.error_mask=measured.error_mask;next.cop=NAN;next.cop_valid=false;next.heat=NAN;next.sequence=measured.sequence;next.uptime=esp_timer_get_time()/1000;next.epoch=clock_epoch_ms();next.calibration_revision=1;portENTER_CRITICAL(&lock);bool have_hlw=hlw_valid;float hlw_i=current.v[6],hlw_v=current.v[7],hlw_w=current.v[8];portEXIT_CRITICAL(&lock);if(have_hlw&&hlw_candidate_count>=3){next.v[6]=hlw_i;next.v[7]=hlw_v;next.v[8]=hlw_w;next.valid_mask|=1u<<11;}
 if((next.valid_mask&(1u<<0))&&(next.valid_mask&(1u<<1))&&(next.valid_mask&(1u<<10))&&(next.valid_mask&(1u<<11))&&isfinite(next.v[0])&&isfinite(next.v[1])&&isfinite(next.v[5])&&isfinite(next.v[8])){float delta=next.v[1]-next.v[0];next.heat=(double)next.v[5]*delta*4.186/60.0;if(next.heat>0.0&&next.v[8]>0.0){next.cop=next.heat*1000.0/next.v[8];next.cop_valid=true;}} energy_update(&next); Recent item={.epoch=next.epoch};memcpy(item.value,next.v,sizeof(item.value));
 portENTER_CRITICAL(&lock);current=next;rx_packets++;if(recent&&item.epoch>0&&next.uptime-last_recent_ms>=1000){last_recent_ms=next.uptime;recent[recent_pos]=item;recent_pos=(recent_pos+1)%900;if(recent_count<900)recent_count++;}portEXIT_CRITICAL(&lock);
 if(next.epoch>0&&next.uptime-last_record_ms>=stream_record_ms()){
 last_record_ms=next.uptime;char row[768];int n=snprintf(row,sizeof(row),"4,stm32,%lld,%lld,%lu",(long long)next.epoch,(long long)next.uptime,next.sequence);
 for(int i=0;i<9;i++){if(isfinite(item.value[i]))n+=snprintf(row+n,sizeof(row)-n,",%.4f",item.value[i]);else n+=snprintf(row+n,sizeof(row)-n,",");}
 n+=snprintf(row+n,sizeof(row)-n,",,");if(next.cop_valid)n+=snprintf(row+n,sizeof(row)-n,"%.4f",next.cop);
 n+=snprintf(row+n,sizeof(row)-n,",%.6f,%.6f,%.6f,%.6f",next.electricity,next.thermal_energy,next.day_electricity,next.day_heat);
 for(int i=0;i<9;i++)n+=snprintf(row+n,sizeof(row)-n,",");
 snprintf(row+n,sizeof(row)-n,",%lu,%u\n",(unsigned long)next.calibration_revision,(unsigned)next.valid_mask);
 calibration_t audit={0};audit.revision=next.calibration_revision;for(int i=0;i<9;i++)audit.gain[i]=1;
 storage_submit(row,next.epoch,item.value,&audit,false);
 }
}

bool telemetry_pause(unsigned timeout_ms)
{
    atomic_store(&pause_requested,true);
    atomic_store(&paused,true);
    int64_t deadline=esp_timer_get_time()+(int64_t)timeout_ms*1000;
    while(!atomic_load(&paused)){
        if(esp_timer_get_time()>deadline)return false;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}
void telemetry_resume(void){atomic_store(&pause_requested,false);atomic_store(&paused,false);}
uint32_t telemetry_boot_id(void){return boot_id;}
bool telemetry_healthy(void)
{
    portENTER_CRITICAL(&lock);
    long long last=current.uptime;uint32_t revision=current.calibration_revision;
    portEXIT_CRITICAL(&lock);
    return last>0&&revision>0&&esp_timer_get_time()/1000-last<(int64_t)stream_transmit_ms()*3+3000&&!atomic_load(&paused);
}

static void json_value(cJSON *json,const char *key,double value){
    if(isfinite(value))cJSON_AddNumberToObject(json,key,value);else cJSON_AddNullToObject(json,key);
}
esp_err_t telemetry_get(httpd_req_t *req)
{
    snapshot_t s;uint32_t packets;
    portENTER_CRITICAL(&lock);s=current;packets=rx_packets;portEXIT_CRITICAL(&lock);
    int64_t age=esp_timer_get_time()/1000-s.uptime;
    bool fresh=s.uptime>0&&age<(int64_t)stream_transmit_ms()*3+3000;
    cJSON *root=cJSON_CreateObject(),*values=cJSON_CreateArray(),*raw=cJSON_CreateArray();
    if(!root||!values||!raw){cJSON_Delete(root);cJSON_Delete(values);cJSON_Delete(raw);return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Not enough memory");}
    cJSON_AddStringToObject(root,"source","stm32");cJSON_AddBoolToObject(root,"time_synced",s.epoch>0);cJSON_AddNumberToObject(root,"epoch_ms",s.epoch);
    cJSON_AddStringToObject(root,"timezone","Europe/Kyiv");cJSON_AddStringToObject(root,"storage",storage_ready()?"recording":"unavailable");
    cJSON_AddNumberToObject(root,"boot_id",boot_id);cJSON_AddNumberToObject(root,"sequence",s.sequence);cJSON_AddNumberToObject(root,"uptime_ms",s.uptime);
    cJSON_AddBoolToObject(root,"fresh",fresh);cJSON_AddNumberToObject(root,"valid_mask",s.valid_mask);cJSON_AddNumberToObject(root,"error_mask",s.error_mask);
    cJSON_AddNumberToObject(root,"age_ms",s.uptime?age:0);cJSON_AddNumberToObject(root,"calibration_revision",s.calibration_revision);
    cJSON_AddBoolToObject(root,"measurement_valid",fresh&&(s.valid_mask&0x0fffu)!=0);
    cJSON_AddNumberToObject(root,"flow_accumulation_s",flow_accumulation_s());
    cJSON_AddNumberToObject(root,"flow_pulses_per_liter",flow_pulses_per_liter());
    json_value(root,"flow_hz",fresh?current_flow_hz:NAN);
    const char *names[11]={"water_in","water_out","refrigerant_in","refrigerant_out","outdoor","flow","current","voltage","active_power","heat_power","cop"};
    for(int i=0;i<11;i++){
        double v=!fresh?NAN:i<9?s.v[i]:i==9?s.heat:s.cop;
        json_value(root,names[i],v);cJSON_AddItemToArray(values,isfinite(v)?cJSON_CreateNumber(v):cJSON_CreateNull());
        if(i<9)cJSON_AddItemToArray(raw,cJSON_CreateNull());
    }
    cJSON_AddItemToObject(root,"history_values",values);cJSON_AddItemToObject(root,"raw",raw);
    cJSON_AddBoolToObject(root,"hlw8032_valid",hlw_valid);cJSON *hr=cJSON_CreateArray();for(int i=0;i<24;i++)cJSON_AddItemToArray(hr,hlw_valid?cJSON_CreateNumber(hlw_raw[i]):cJSON_CreateNull());cJSON_AddItemToObject(root,"hlw8032_raw",hr);
    bool electric=fresh&&isfinite(s.v[8]),thermal=fresh&&isfinite(s.heat);
    json_value(root,"electrical_energy",electric?s.electricity:NAN);json_value(root,"daily_electrical_energy",electric?s.day_electricity:NAN);
    json_value(root,"thermal_energy",thermal?s.thermal_energy:NAN);json_value(root,"daily_thermal_energy",thermal?s.day_heat:NAN);
    json_value(root,"daily_cop",electric&&thermal&&s.day_electricity>0?s.day_heat/s.day_electricity:NAN);
    json_value(root,"period_cop",electric&&thermal&&s.electricity>0?s.thermal_energy/s.electricity:NAN);
    char *json=cJSON_PrintUnformatted(root);cJSON_Delete(root);if(!json)return ESP_FAIL;
    char count_header[32];snprintf(count_header,sizeof(count_header),"%lu",(unsigned long)packets);httpd_resp_set_hdr(req,"X-STM32-Packets",count_header);
    httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");esp_err_t result=httpd_resp_sendstr(req,json);free(json);return result;
}


bool telemetry_recent(httpd_req_t *req,int64_t from,int64_t to,esp_err_t *result){
 if(!recent){return false;}
 Recent *copy=malloc(900*sizeof(Recent));if(!copy)return false;unsigned n,pos;
 portENTER_CRITICAL(&lock);n=recent_count;pos=recent_pos;memcpy(copy,recent,900*sizeof(Recent));portEXIT_CRITICAL(&lock);
 bool found=false;for(unsigned j=0;j<n;j++){unsigned i=(pos+900-n+j)%900;if(copy[i].epoch>=from*1000&&copy[i].epoch<to*1000){found=true;break;}}
 if(!found){free(copy);return false;}
 httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");esp_err_t e=httpd_resp_sendstr_chunk(req,"{\"source\":\"stm32_live\",\"resolution_seconds\":1,\"partial\":false,\"points\":[");bool first=true;char json[512];
 for(unsigned j=0;j<n&&e==ESP_OK;j++){Recent *p=&copy[(pos+900-n+j)%900];if(p->epoch<from*1000||p->epoch>=to*1000)continue;int len=snprintf(json,sizeof(json),"%s{\"epoch_ms\":%lld,\"count\":1,\"values\":[",first?"":",",(long long)p->epoch);first=false;for(int k=0;k<11;k++){if(isfinite(p->value[k]))len+=snprintf(json+len,sizeof(json)-len,"%s%.4f",k?",":"",p->value[k]);else len+=snprintf(json+len,sizeof(json)-len,"%snull",k?",":"");}snprintf(json+len,sizeof(json)-len,"]}");e=httpd_resp_sendstr_chunk(req,json);}
 free(copy);if(e==ESP_OK)e=httpd_resp_sendstr_chunk(req,"]}");if(e==ESP_OK)e=httpd_resp_send_chunk(req,NULL,0);*result=e;return true;
}
