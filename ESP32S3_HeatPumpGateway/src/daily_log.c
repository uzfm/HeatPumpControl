#include "daily_log.h"
#include <time.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <stdlib.h>
/* Kyiv: UTC+2 in winter, UTC+3 between the last Sundays of March and
 * October at 01:00 UTC. The file key uses the measurement timestamp. */
static int last_sunday(int year,int month)
{
    static const int offsets[]={0,3,2,5,0,3,5,1,4,6,2,4};
    int y=year-(month<3);
    int weekday=(y+y/4-y/100+y/400+offsets[month-1]+31)%7;
    return 31-weekday;
}
static struct tm local_time(int64_t epoch_ms)
{
    time_t utc=epoch_ms/1000;struct tm t;gmtime_r(&utc,&t);
    int month=t.tm_mon+1;
    int march=last_sunday(t.tm_year+1900,3),october=last_sunday(t.tm_year+1900,10);
    int summer=(month>3&&month<10)||(month==3&&(t.tm_mday>march||(t.tm_mday==march&&t.tm_hour>=1)))||(month==10&&(t.tm_mday<october||(t.tm_mday==october&&t.tm_hour<1)));
    time_t local=utc+(summer?3:2)*3600;gmtime_r(&local,&t);
    return t;
}
int daily_log_day(int64_t epoch_ms)
{
    if(epoch_ms<=0)return 0;
    struct tm t=local_time(epoch_ms);
    return (t.tm_year+1900)*10000+(t.tm_mon+1)*100+t.tm_mday;
}
void daily_log_path(char *out,size_t size,int64_t epoch_ms,const char *unsynced)
{
    if(epoch_ms<=0){snprintf(out,size,"%s",unsynced);return;}
    struct tm t=local_time(epoch_ms);
    char suffix[32];snprintf(suffix,sizeof(suffix),"_%02d_%02d_%04d.csv",t.tm_mday,t.tm_mon+1,t.tm_year+1900);
    DIR *dir=opendir("/sdcard/heatpump");struct dirent *entry;
    if(dir){while((entry=readdir(dir))){
        const char *n=entry->d_name;
        if(strlen(n)==strlen(suffix)+2&&n[0]>='0'&&n[0]<='2'&&n[1]>='0'&&n[1]<='9'&&atoi(n)<24&&!strcmp(n+2,suffix)){
            snprintf(out,size,"/sdcard/heatpump/%s",n);closedir(dir);return;
        }
    }closedir(dir);}
    snprintf(out,size,"/sdcard/heatpump/%02d%s",t.tm_hour,suffix);
    /* Continue archives created by the previous firmware under the new name. */
    char legacy[96];snprintf(legacy,sizeof(legacy),"/sdcard/heatpump/day_%04d-%02d-%02d.csv",t.tm_year+1900,t.tm_mon+1,t.tm_mday);
    FILE *old=fopen(legacy,"rb");if(old){fclose(old);if(rename(legacy,out)!=0)snprintf(out,size,"%s",legacy);}
}
FILE *daily_log_open(const char *path,const char *header)
{
    FILE *f=fopen(path,"r+b");
    if(!f){if(errno!=ENOENT)return NULL;f=fopen(path,"w+b");}
    if(!f)return NULL;
    if(fseek(f,0,SEEK_END)!=0)goto fail;
    long size=ftell(f);if(size<0)goto fail;
    if(size==0){
        if(fputs(header,f)==EOF||fflush(f)!=0||fsync(fileno(f))!=0)goto fail;
    }else{
        char check[768];rewind(f);
        if(!fgets(check,sizeof(check),f)||strcmp(check,header)){fclose(f);f=NULL;char legacy[128];snprintf(legacy,sizeof(legacy),"%s.legacy",path);rename(path,legacy);f=fopen(path,"w+b");if(!f)goto fail;if(fputs(header,f)==EOF||fflush(f)!=0||fsync(fileno(f))!=0)goto fail;size=(long)strlen(header);}
        /* Drop only an unfinished trailing row before resuming the same day. */
        long end=size;int ch=0;
        while(end>0){if(fseek(f,end-1,SEEK_SET)!=0)goto fail;ch=fgetc(f);if(ch==EOF)goto fail;if(ch=='\n')break;end--;}
        if(end<(long)strlen(header))goto fail;
        if(end<size&&ftruncate(fileno(f),end)!=0)goto fail;
    }
    if(fseek(f,0,SEEK_END)!=0)goto fail;
    return f;
fail:
    fclose(f);return NULL;
}
