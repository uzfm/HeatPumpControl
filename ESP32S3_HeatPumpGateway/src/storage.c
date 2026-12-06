#include "storage.h"
#include "history.h"
#include "clock_service.h"
#include <stdio.h>
#include <time.h>
#include "daily_log.h"
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <dirent.h>
#include <math.h>
#include <unistd.h>
#include <sys/stat.h>
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_random.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

typedef struct { char text[768]; int64_t epoch; float values[HISTORY_CHANNELS]; calibration_t calibration; bool history_valid, shutdown; } row_t;
static QueueHandle_t queue;
static SemaphoreHandle_t restart_ack;
static bool restart_flushed;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static bool ready;
static bool initialized;
static double restored_electricity, restored_heat;
static unsigned long restored_sequence;
static unsigned long written, synced, dropped;
static unsigned long long capacity;
static char path[96];
static const char *state = "starting";
static char mount_error[32] = "not_attempted";
static const char *TAG = "archive";

bool storage_ready(void) { bool r; portENTER_CRITICAL(&lock); r=ready; portEXIT_CRITICAL(&lock); return r; }
static void set_state(const char *s, bool ok) { portENTER_CRITICAL(&lock); state=s; ready=ok; initialized=true; portEXIT_CRITICAL(&lock); }

void storage_restore(double *electricity, double *heat, unsigned long *sequence)
{
    for(;;){
        portENTER_CRITICAL(&lock);
        bool done=initialized;
        if(done){*electricity=restored_electricity;*heat=restored_heat;*sequence=restored_sequence;}
        portEXIT_CRITICAL(&lock);
        if(done)return;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* Recover from the last complete CSV row, including existing per-session files.
 * Schema 1/2 contain session totals; schema 3 contains cumulative totals.
 * A partial trailing row is ignored. No existing file is modified. */
static void restore_counters(void)
{
    DIR *dir=opendir("/sdcard/heatpump");if(!dir)return;
    double legacy_e=0,legacy_h=0,total_e=0,total_h=0;
    unsigned long seq=0;struct dirent *entry;
    while((entry=readdir(dir))){
        size_t name_length=strlen(entry->d_name);
        if(name_length<4||strcmp(entry->d_name+name_length-4,".csv"))continue;
        char file[320];snprintf(file,sizeof(file),"/sdcard/heatpump/%s",entry->d_name);
        FILE *f=fopen(file,"rb");if(!f)continue;
        if(fseek(f,0,SEEK_END)!=0){fclose(f);continue;}
        long length=ftell(f);if(length<=0){fclose(f);continue;}
        long offset=length>1024?length-1024:0;fseek(f,offset,SEEK_SET);
        char tail[1025];size_t n=fread(tail,1,1024,f);fclose(f);tail[n]=0;
        char *start=tail,*last=NULL;
        for(size_t i=0;i<n;i++)if(tail[i]=='\n'){
            tail[i]=0;if((offset==0||start!=tail)&&start[0]>='1'&&start[0]<='4')last=start;
            start=&tail[i+1];
        }
        if(!last)continue;
        char *columns[32],*save;int count=0;
        for(char *p=strtok_r(last,",",&save);p&&count<32;p=strtok_r(NULL,",",&save))columns[count++]=p;
        if(count<17)continue;
        int schema=atoi(columns[0]);if((schema==1&&count!=17)||((schema==2||schema==3)&&count!=18)||(schema==4&&count!=29))continue;
        int energy_column=schema==1?15:16;
        double e=strtod(columns[energy_column],NULL),h=strtod(columns[energy_column+1],NULL);
        if(!isfinite(e)||!isfinite(h)||e<0||h<0)continue;
        if(schema<3){legacy_e+=e;legacy_h+=h;}
        else if(e>=total_e){total_e=e;total_h=h;seq=strtoul(columns[4],NULL,10)+1;}
    }
    closedir(dir);
    if(legacy_e>total_e){total_e=legacy_e;total_h=legacy_h;}
    portENTER_CRITICAL(&lock);
    restored_electricity=total_e;restored_heat=total_h;restored_sequence=seq;
    portEXIT_CRITICAL(&lock);
    ESP_LOGI(TAG,"Restored cumulative energy: electrical=%.6f thermal=%.6f kWh, next sample=%lu",total_e,total_h,seq);
}

void storage_submit(const char *row, int64_t epoch_ms, const float *values, const calibration_t *calibration, bool history_valid)
{
    row_t r={0};
    if (strlen(row) >= sizeof(r.text)) return;
    strcpy(r.text,row);
    r.epoch=epoch_ms;memcpy(r.values,values,sizeof(r.values));
    r.calibration=*calibration;r.history_valid=history_valid;
    if (!queue || xQueueSend(queue,&r,0) != pdTRUE) {
        portENTER_CRITICAL(&lock); ++dropped; portEXIT_CRITICAL(&lock);
    }
}

bool storage_prepare_restart(unsigned timeout_ms)
{
    if(!storage_ready())return true;
    row_t stop={.shutdown=true};restart_flushed=false;
    if(xQueueSend(queue,&stop,pdMS_TO_TICKS(timeout_ms))!=pdTRUE)return false;
    if(xSemaphoreTake(restart_ack,pdMS_TO_TICKS(timeout_ms))!=pdTRUE)return false;
    return restart_flushed;
}

static const char *csv_header="schema,source,epoch_ms,uptime_ms,sequence,water_in_C,water_out_C,refrigerant_in_C,refrigerant_out_C,outdoor_C,flow_L_min,current_A,voltage_V,active_power_kW,heat_power_kW,cop,electrical_energy_kWh,thermal_energy_kWh,daily_electrical_energy_kWh,daily_thermal_energy_kWh,raw_water_in,raw_water_out,raw_refrigerant_in,raw_refrigerant_out,raw_outdoor,raw_flow,raw_current,raw_voltage,raw_power,calibration_revision,measurement_valid\n";

static void archive_task(void *arg)
{
    /* Delay the first probe so the diagnostic log is visible after reset. */
    vTaskDelay(pdMS_TO_TICKS(5000));
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    /* Cheap SD adapters are often unstable at the default high SPI clock. */
    host.max_freq_khz = 1000;
    spi_bus_config_t bus = {
        .mosi_io_num = 7, .miso_io_num = 8, .sclk_io_num = 6,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 4096
    };
    /* SDSPI on ESP32-S3 expects the SDSPI DMA selector, not the generic AUTO
       selector used by some SPI peripherals. */
    esp_err_t bus_err = spi_bus_initialize(host.slot, &bus, SDSPI_DEFAULT_DMA);
    if (bus_err != ESP_OK && bus_err != ESP_ERR_INVALID_STATE) {
        snprintf(mount_error, sizeof(mount_error), "%s", esp_err_to_name(bus_err));
        ESP_LOGE(TAG, "SD SPI bus failed: %s", esp_err_to_name(bus_err));
        set_state("spi_failed", false); vTaskDelete(NULL); return;
    }
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = 9;
    slot.host_id = host.slot;
    esp_vfs_fat_sdmmc_mount_config_t cfg = {.format_if_mount_failed=false,.max_files=4,.allocation_unit_size=16384};
    sdmmc_card_t *card;
    ESP_LOGI(TAG,"Mount SD over SPI: SCK=GPIO6 MOSI=GPIO7 MISO=GPIO8 CS=GPIO9");
    esp_err_t err=esp_vfs_fat_sdspi_mount("/sdcard",&host,&slot,&cfg,&card);
    if (err!=ESP_OK) {
        snprintf(mount_error, sizeof(mount_error), "%s", esp_err_to_name(err));
        ESP_LOGE(TAG,"SD mount failed: %s",esp_err_to_name(err));
        set_state("mount_failed",false); vTaskDelete(NULL); return;
    }
    portENTER_CRITICAL(&lock);
    capacity=(unsigned long long)card->csd.capacity*card->csd.sector_size;
    portEXIT_CRITICAL(&lock);
    sdmmc_card_print_info(stdout,card);
    if (mkdir("/sdcard/heatpump",0775)!=0 && errno!=EEXIST) goto fail;
    restore_counters();
    FILE *f=NULL;
    char new_path[96]="",unsynced_path[96];
    struct stat st;
    do { snprintf(unsynced_path,sizeof(unsynced_path),"/sdcard/heatpump/sim_%08lx.csv",(unsigned long)esp_random()); } while(stat(unsynced_path,&st)==0);
    history_init();
    set_state("recording",true);
    ESP_LOGI(TAG,"SD ready; waiting for first measurement");
    row_t row;
    unsigned batch=0;
    uint32_t archived_revision=0;
    int file_day=0;
    for (;;) {
        if (xQueueReceive(queue,&row,pdMS_TO_TICKS(1000))==pdTRUE) {
            if(row.shutdown){
                bool ok=true;
                if(f){ok=fflush(f)==0&&fsync(fileno(f))==0;if(fclose(f)!=0)ok=false;f=NULL;}
                if(!history_flush())ok=false;
                portENTER_CRITICAL(&lock);if(ok)synced=written;portEXIT_CRITICAL(&lock);
                set_state(ok?"stopped":"io_failed",false);
                restart_flushed=ok;xSemaphoreGive(restart_ack);
                vTaskDelete(NULL);return;
            }
            if(row.epoch<=0)continue; /* No daily file until the calendar date is known. */
            char target[96];
            int day=daily_log_day(row.epoch);
            if(day==file_day)strcpy(target,new_path);
            else daily_log_path(target,sizeof(target),row.epoch,unsynced_path);
            if(strcmp(target,new_path)){
                if(f){
                    bool ok=fflush(f)==0&&fsync(fileno(f))==0;
                    if(fclose(f)!=0)ok=false;
                    f=NULL;if(!ok)goto fail;
                    portENTER_CRITICAL(&lock);synced=written;portEXIT_CRITICAL(&lock);
                }
                batch=0;archived_revision=0;
                strcpy(new_path,target);file_day=day;
                f=daily_log_open(new_path,csv_header);
                if(!f)goto fail;
                portENTER_CRITICAL(&lock);strcpy(path,new_path);portEXIT_CRITICAL(&lock);
                ESP_LOGI(TAG,"Recording daily CSV: %s",new_path);
            }
            if(archived_revision!=row.calibration.revision){
                char audit_path[144];snprintf(audit_path,sizeof(audit_path),"%s.cal_%lu.json",new_path,(unsigned long)row.calibration.revision);
                FILE *audit=fopen(audit_path,"w");if(!audit){fclose(f);goto fail;}
                bool ok=fprintf(audit,"{\"revision\":%lu,\"epoch_ms\":%lld,\"gain\":[",(unsigned long)row.calibration.revision,(long long)row.epoch)>0;
                for(int i=0;i<9;i++)if(fprintf(audit,"%s%.9g",i?",":"",row.calibration.gain[i])<0)ok=false;
                if(fputs("],\"offset\":[",audit)==EOF)ok=false;
                for(int i=0;i<9;i++)if(fprintf(audit,"%s%.9g",i?",":"",row.calibration.offset[i])<0)ok=false;
                if(fputs("]}",audit)==EOF||fflush(audit)!=0||fsync(fileno(audit))!=0)ok=false;
                if(fclose(audit)!=0)ok=false;
                if(!ok){fclose(f);goto fail;}archived_revision=row.calibration.revision;
            }
            if(fputs(row.text,f)==EOF) { fclose(f); goto fail; }
            portENTER_CRITICAL(&lock); ++written; portEXIT_CRITICAL(&lock);
            ++batch;
            if(row.history_valid)history_accept(row.epoch,row.values);
        }
        if(batch>=5) {
            if(fflush(f)!=0 || fsync(fileno(f))!=0) { fclose(f); goto fail; }
            /* Read the last flushed measurement back, then resume append. */
            long tail=ftell(f);
            char verify[768];
            if(tail<0 || fseek(f,tail-(long)strlen(row.text),SEEK_SET)!=0 ||
               !fgets(verify,sizeof(verify),f) || strcmp(verify,row.text)!=0 ||
               fseek(f,0,SEEK_END)!=0) { fclose(f); goto fail; }
            portENTER_CRITICAL(&lock); synced=written; portEXIT_CRITICAL(&lock);
            batch=0;
        }
    }
fail:
    ESP_LOGE(TAG,"Archive I/O failed; recording stopped, errno=%d. No files erased.",errno);
    set_state("io_failed",false);
    vTaskDelete(NULL);
}

void storage_init(void)
{
    queue=xQueueCreate(32,sizeof(row_t));
    restart_ack=xSemaphoreCreateBinary();configASSERT(restart_ack);
    configASSERT(queue);
    configASSERT(xTaskCreate(archive_task,"sd_archive",8192,NULL,3,NULL)==pdPASS);
}

esp_err_t storage_status(httpd_req_t *req)
{
    char json[384];
    char file[96];
    portENTER_CRITICAL(&lock);
    const char *s=state;
    unsigned long w=written,y=synced,d=dropped;
    unsigned long long cap=capacity;
    strcpy(file,path);
    portEXIT_CRITICAL(&lock);
    /* path and capacity are published before recording becomes ready. */
    char error[32];
    portENTER_CRITICAL(&lock); strcpy(error, mount_error); portEXIT_CRITICAL(&lock);
    int n=snprintf(json,sizeof(json),"{\"state\":\"%s\",\"capacity_bytes\":%llu,\"written_rows\":%lu,\"synced_rows\":%lu,\"dropped_rows\":%lu,\"file\":\"%s\",\"mount_error\":\"%s\",\"source\":\"stm32\",\"clock\":\"%s\"}",s,cap,w,y,d,file,error,clock_epoch_ms()?"sntp":"unsynchronized");
    httpd_resp_set_type(req,"application/json");
    httpd_resp_set_hdr(req,"Cache-Control","no-store");
    return httpd_resp_send(req,json,n);
}
#include "cJSON.h"
/* Bounded read-only browsing keeps large logs from occupying the HTTP task. */
static bool browse_name(const char *name)
{
    if(!name[0] || strlen(name)>100 || strstr(name,".."))return false;
    for(const char *p=name;*p;p++)if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='.'||*p=='-'))return false;
    return true;
}
esp_err_t storage_files(httpd_req_t *req)
{
    if(!storage_ready()){httpd_resp_set_status(req,"503 Service Unavailable");return httpd_resp_sendstr(req,"SD unavailable");}
    char query[64],value[24];unsigned long offset=0;
    if(httpd_req_get_url_query_str(req,query,sizeof(query))==ESP_OK&&httpd_query_key_value(query,"offset",value,sizeof(value))==ESP_OK){
        char *end;offset=strtoul(value,&end,10);if(*end||offset>100000)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid offset");
    }
    DIR *dir=opendir("/sdcard/heatpump");if(!dir)return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Cannot open archive");
    cJSON *root=cJSON_CreateObject(),*files=cJSON_CreateArray();
    if(!root||!files){closedir(dir);cJSON_Delete(root);cJSON_Delete(files);return ESP_FAIL;}
    cJSON_AddItemToObject(root,"files",files);
    unsigned long seen=0,count=0;bool more=false;struct dirent *entry;
    while((entry=readdir(dir))){
        if(!browse_name(entry->d_name))continue;
        if(seen++<offset)continue;
        if(count==100){more=true;break;}
        char file[320];struct stat st;snprintf(file,sizeof(file),"/sdcard/heatpump/%s",entry->d_name);
        if(stat(file,&st)!=0||!S_ISREG(st.st_mode))continue;
        cJSON *item=cJSON_CreateObject();if(!item)break;
        cJSON_AddStringToObject(item,"name",entry->d_name);cJSON_AddNumberToObject(item,"bytes",st.st_size);cJSON_AddItemToArray(files,item);count++;
    }
    closedir(dir);cJSON_AddNumberToObject(root,"next",more?seen-1:0);
    char *json=cJSON_PrintUnformatted(root);cJSON_Delete(root);if(!json)return ESP_FAIL;
    httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");
    esp_err_t result=httpd_resp_sendstr(req,json);free(json);return result;
}
esp_err_t storage_file(httpd_req_t *req)
{
    if(!storage_ready()){httpd_resp_set_status(req,"503 Service Unavailable");return httpd_resp_sendstr(req,"SD unavailable");}
    char query[160],name[104],file[160];
    if(httpd_req_get_url_query_str(req,query,sizeof(query))!=ESP_OK||httpd_query_key_value(query,"name",name,sizeof(name))!=ESP_OK||!browse_name(name))return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid file name");
    size_t len=strlen(name);bool csv=len>4&&!strcmp(name+len-4,".csv"),json=len>5&&!strcmp(name+len-5,".json");
    if(!csv&&!json)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Use graphs to view binary summaries");
    snprintf(file,sizeof(file),"/sdcard/heatpump/%s",name);FILE *f=fopen(file,"rb");
    if(!f)return httpd_resp_send_err(req,HTTPD_404_NOT_FOUND,"File not found");
    char *text=malloc(17000);if(!text){fclose(f);return ESP_FAIL;}
    size_t used=0;bool ok=true;
    if(csv&&fgets(text,768,f))used=strlen(text);
    if(fseek(f,0,SEEK_END)!=0)ok=false;
    long size=ftell(f);if(size<0)ok=false;
    if(ok&&size>16000){
        if(fseek(f,size-16000,SEEK_SET)!=0)ok=false;
        int ch;while(ok&&(ch=fgetc(f))!=EOF&&ch!='\n'){}
    }else if(ok&&fseek(f,(long)used,SEEK_SET)!=0)ok=false;
    if(ok)used+=fread(text+used,1,16000,f);
    if(ferror(f))ok=false;
    fclose(f);
    if(!ok){free(text);return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"SD read failed");}
    /* Do not display an incomplete trailing CSV record. */
    if(csv)while(used&&text[used-1]!='\n')used--;
    httpd_resp_set_type(req,"text/plain; charset=utf-8");httpd_resp_set_hdr(req,"Cache-Control","no-store");
    esp_err_t result=httpd_resp_send(req,text,used);free(text);return result;
}


/* Recover today's energy from cumulative counters in its complete CSV rows. */
void storage_day_restore(int64_t epoch,double *electricity,double *heat)
{
    *electricity=0;*heat=0;if(!storage_ready()||epoch<=0)return;
    char name[96];daily_log_path(name,sizeof(name),epoch,"");
    FILE *f=fopen(name,"rb");if(!f)return;
    char line[768];double first_e=0,first_h=0,last_e=0,last_h=0;bool found=false;
    while(fgets(line,sizeof(line),f)){
        if(!strchr(line,'\n')||line[0]!='4')continue;
        char *save,*col;int i=0;double e=0,h=0;
        for(col=strtok_r(line,",",&save);col;col=strtok_r(NULL,",",&save),i++){
            if(i==16)e=strtod(col,NULL);
            if(i==17)h=strtod(col,NULL);
        }
        if(i!=29||!isfinite(e)||!isfinite(h))continue;
        last_e=e;last_h=h;
        if(!found){
            first_e=e;first_h=h;found=true;
            long start=ftell(f);
            if(fseek(f,0,SEEK_END)==0){
                long end=ftell(f);
                if(end-start>2048){fseek(f,end-2048,SEEK_SET);fgets(line,sizeof(line),f);}
                else fseek(f,start,SEEK_SET);
            }
        }
    }
    fclose(f);*electricity=fmax(0,last_e-first_e);*heat=fmax(0,last_h-first_h);
}
