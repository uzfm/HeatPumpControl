#include "history_csv.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
static const char *csv="build/tests/history-fixture.csv",*idx="build/tests/history-fixture.hc2";
static int64_t start=1793482200;
static hc_point_t points[HC_POINTS];
static hc_stats_t stats;
static void read_all(void){memset(points,0,sizeof(points));memset(&stats,0,sizeof(stats));assert(hc_collect(csv,idx,start,start+120,points,&stats));assert(!stats.partial);assert(stats.first_epoch==start);assert(stats.last_epoch>=stats.first_epoch);}
static void seed(void){FILE *f=fopen(csv,"wb");assert(f);fputs("schema,source,epoch_ms,water_in_C,flow_L_min,measurement_valid\n4,stm32,1793482200000,10,0,1025\n4,stm32,1793482201000,20,2,1025\n4,simulation,1793482201500,999,999,1025\n4,stm32,1793482202000,999,4,1024\n4,stm32,1793482203000,,,0\n",f);fclose(f);}
int main(void){
    remove(idx);seed();read_all();assert(stats.scanned==5&&stats.accepted==4&&stats.other==1);assert(points[0].count==4&&points[0].counts[0]==2&&points[0].counts[5]==3);assert(fabs(points[0].sum[0]/points[0].counts[0]-15)<.001);assert(points[0].counts[1]==0);assert(points[0].sum[5]==6);
    read_all();assert(stats.scanned==0&&points[0].count==4);
    FILE *f=fopen(csv,"ab");assert(f);fputs("4,stm32,1793482260000,30,6,1025\n",f);fclose(f);read_all();assert(stats.last_epoch==start+60);assert(stats.scanned==1&&points[180].count==1&&points[180].sum[0]==30&&points[0].count==4);
    f=fopen(csv,"ab");fputs("4,stm32,1793482261000,40",f);fclose(f);read_all();assert(points[180].count==1);
    f=fopen(csv,"ab");fputs(",8,1025\n",f);fclose(f);read_all();assert(points[180].count==2&&points[180].sum[0]==70);
    f=fopen(idx,"r+b");assert(f);fputc(0,f);fclose(f);read_all();assert(stats.scanned==7&&points[0].count==4&&points[180].count==2);
    seed();read_all();assert(stats.scanned==5&&points[180].count==0);
    puts("PASS actual C parser: validity mask, missing channels, per-channel averages, source filtering, incremental index, partial CSV row, corrupt cache recovery, truncated source recovery");return 0;
}
