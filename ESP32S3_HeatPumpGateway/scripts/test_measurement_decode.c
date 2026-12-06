#include "measurement_decode.h"
#include <assert.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
static void u16(uint8_t *p,unsigned offset,uint16_t value){memcpy(p+offset,&value,2);}
static void u32(uint8_t *p,unsigned offset,uint32_t value){memcpy(p+offset,&value,4);}
int main(void){
 uint8_t p[52]={0};hp_measurement_t v;
 u16(p,4,1025);u16(p,8,211);u32(p,40,42);hp_decode_measurement(p,&v);
 assert(fabs(v.values[0]-21.1)<.001&&v.values[5]==0&&v.sequence==42);
 for(int i=1;i<11;i++)if(i!=5)assert(isnan(v.values[i]));
 u16(p,4,(1u<<12)|(1u<<13));u16(p,30,2300);u16(p,32,651);u32(p,36,15000);hp_decode_measurement(p,&v);
 assert(isnan(v.values[6])&&isnan(v.values[7])&&isnan(v.values[8]));
 u16(p,4,1u<<11);hp_decode_measurement(p,&v);
 assert(fabs(v.values[6]-6.51)<.001&&v.values[7]==230&&v.values[8]==1.5&&isnan(v.values[10]));
 u16(p,4,3|(1u<<10)|(1u<<11));u16(p,28,100);u16(p,34,321);hp_decode_measurement(p,&v);assert(fabs(v.values[10]-3.21)<.001);
 u16(p,28,0);hp_decode_measurement(p,&v);assert(isnan(v.values[10]));
 puts("PASS actual STM32 decoder: missing channels are NAN, real zero flow retained, electrical bit 11, 0.1W to kW, invalid COP suppressed");return 0;
}
