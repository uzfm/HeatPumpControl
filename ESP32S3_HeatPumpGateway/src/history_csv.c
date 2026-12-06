#include "history_csv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stddef.h>
#include <limits.h>

#define INDEX_MAGIC 0x48433232u
typedef struct {int64_t minute;hc_point_t point;uint32_t crc;} minute_t;
typedef struct {uint32_t magic,size,records,last_crc;int64_t offset;uint32_t header_crc,crc;} header_t;
static uint32_t checksum(const void *data,size_t n){const unsigned char *p=data;uint32_t h=2166136261u;while(n--)h=(h^*p++)*16777619u;return h;}
static const char *names[HC_CHANNELS]={"water_in_C","water_out_C","refrigerant_in_C","refrigerant_out_C","outdoor_C","flow_L_min","current_A","voltage_V","active_power_kW","heat_power_kW","cop","electrical_energy_kWh","thermal_energy_kWh","daily_electrical_energy_kWh","daily_thermal_energy_kWh"};
/* Logs use simple numeric CSV, preserving empty fields; never use strtok. */
static int split(char *line,char **field,int cap){int n=1;field[0]=line;for(char *p=line;*p;p++){if(*p==','&&n<cap){*p=0;field[n++]=p+1;}else if(*p=='\r'||*p=='\n'){*p=0;break;}}return n;}
static int column(char **fields,int n,const char *name){for(int i=0;i<n;i++)if(!strcmp(fields[i],name))return i;return -1;}
static bool number(const char *s,double *out){if(!s||!s[0])return false;char *end;double v=strtod(s,&end);if(*end||!isfinite(v))return false;*out=v;return true;}
static bool commit(FILE *f,header_t *h,minute_t *last){
    if(h->records){last->crc=checksum(last,offsetof(minute_t,crc));h->last_crc=last->crc;if(fseek(f,sizeof(*h)+(long)(h->records-1)*sizeof(*last),SEEK_SET)||fwrite(last,sizeof(*last),1,f)!=1)return false;}
    h->crc=checksum(h,offsetof(header_t,crc));return !fseek(f,0,SEEK_SET)&&fwrite(h,sizeof(*h),1,f)==1&&!fflush(f);
}
static void collect(const minute_t *r,int64_t from,int64_t to,hc_point_t *out,hc_stats_t *stats){if(r->minute<from||r->minute>=to)return;int i=(int)((r->minute-from)*HC_POINTS/(to-from));if(i<0||i>=HC_POINTS)return;if(r->point.count){if(!stats->first_epoch||r->minute<stats->first_epoch)stats->first_epoch=r->minute;if(r->minute>stats->last_epoch)stats->last_epoch=r->minute;}hc_point_t *p=&out[i];p->count+=r->point.count;for(int k=0;k<HC_CHANNELS;k++){p->sum[k]+=r->point.sum[k];p->counts[k]+=r->point.counts[k];}}
bool hc_collect(const char *csv,const char *index,int64_t from,int64_t to,hc_point_t *out,hc_stats_t *stats){
    FILE *raw=fopen(csv,"rb");if(!raw){stats->partial=true;return false;}
    setvbuf(raw,NULL,_IOFBF,16384);
    char line[1024],*fields[40];if(!fgets(line,sizeof(line),raw)){fclose(raw);stats->partial=true;return false;}
    uint32_t header_crc=checksum(line,strlen(line));long first=ftell(raw);
    int n=split(line,fields,40),epoch=column(fields,n,"epoch_ms"),source=column(fields,n,"source"),schema=column(fields,n,"schema"),mask=column(fields,n,"measurement_valid"),cols[HC_CHANNELS];
    for(int k=0;k<HC_CHANNELS;k++)cols[k]=column(fields,n,names[k]);
    if(epoch<0||source<0){fclose(raw);stats->partial=true;return false;}
    if(fseek(raw,0,SEEK_END)){fclose(raw);stats->partial=true;return false;}long end=ftell(raw);
    header_t h={0};minute_t last={0};FILE *idx=fopen(index,"r+b");bool valid=false;
    if(idx&&fread(&h,sizeof(h),1,idx)==1&&h.magic==INDEX_MAGIC&&h.size==sizeof(minute_t)&&h.header_crc==header_crc&&h.offset>=first&&h.offset<=end&&h.records<2000000&&h.crc==checksum(&h,offsetof(header_t,crc))){
        valid=true;minute_t check;
        for(uint32_t i=0;i<h.records;i++){if(fread(&check,sizeof(check),1,idx)!=1||check.crc!=checksum(&check,offsetof(minute_t,crc))){valid=false;break;}last=check;}
        if(h.records&&h.last_crc!=last.crc)valid=false;
    }
    if(!valid){if(idx)fclose(idx);idx=fopen(index,"w+b");memset(&h,0,sizeof(h));memset(&last,0,sizeof(last));h.magic=INDEX_MAGIC;h.size=sizeof(minute_t);h.offset=first;h.header_crc=header_crc;}
    if(!idx){fclose(raw);stats->partial=true;return false;}
    /* Existing streams have already been read; only configure newly-created ones. */
    if(!valid)setvbuf(idx,NULL,_IOFBF,8192);
    bool ok=fseek(raw,(long)h.offset,SEEK_SET)==0;unsigned batch=0;
    while(ok&&ftell(raw)<end){
        long offset=ftell(raw);if(!fgets(line,sizeof(line),raw))break;
        if(!strchr(line,'\n')){h.offset=offset;break;} /* Writer may be midway through its last row. */
        h.offset=ftell(raw);stats->scanned++;n=split(line,fields,40);
        if(source>=n||strcmp(fields[source],"stm32")){stats->other++;goto next;}
        double stamp;if(epoch>=n||!number(fields[epoch],&stamp)||stamp<946684800000.0){stats->invalid++;goto next;}
        int64_t minute=(int64_t)(stamp/60000)*60;
        if(h.records&&last.minute!=minute){last.crc=checksum(&last,offsetof(minute_t,crc));if(fseek(idx,sizeof(h)+(long)(h.records-1)*sizeof(last),SEEK_SET)||fwrite(&last,sizeof(last),1,idx)!=1){ok=false;break;}memset(&last,0,sizeof(last));}
        if(!h.records||last.minute!=minute){last.minute=minute;h.records++;}
        last.point.count++;stats->accepted++;
        unsigned validity=0;bool use_mask=schema>=0&&schema<n&&atoi(fields[schema])>=4&&mask>=0&&mask<n;
        if(use_mask)validity=(unsigned)strtoul(fields[mask],NULL,10);
        for(int k=0;k<HC_CHANNELS;k++){
            static const int bits[HC_CHANNELS]={0,1,2,3,4,10,11,11,11,-1,11,-1,-1,-1,-1};
            if(use_mask&&bits[k]>=0&&!(validity&(1u<<bits[k])))continue;
            double value;if(cols[k]>=0&&cols[k]<n&&number(fields[cols[k]],&value)){last.point.sum[k]+=value;last.point.counts[k]++;}
        }
next:
        if(++batch==256){batch=0;if(stats->progress&&!stats->progress(stats->context)){ok=false;break;}}
    }
    if(ferror(raw))ok=false;
    fclose(raw);
    if(ok)ok=commit(idx,&h,&last);
    if(ok){rewind(idx);if(fseek(idx,sizeof(h),SEEK_SET))ok=false;minute_t r;for(uint32_t i=0;ok&&i<h.records;i++){if(fread(&r,sizeof(r),1,idx)!=1){ok=false;break;}collect(&r,from,to,out,stats);stats->indexed++;}}
    if(fclose(idx))ok=false;
    if(!ok)stats->partial=true;
    return ok;
}
