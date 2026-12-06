#include "measurement_decode.h"
#include <string.h>
#include <math.h>
#include "flow_config.h"
void hp_decode_measurement(const uint8_t *p,uint16_t length,hp_measurement_t *out){
    memset(out,0,sizeof(*out));for(int i=0;i<11;i++)out->values[i]=NAN;
    memcpy(&out->stm32_ms,p,4);memcpy(&out->valid_mask,p+4,2);memcpy(&out->error_mask,p+6,2);
    if(length==80){memcpy(&out->sequence,p+68,4);for(int i=0;i<5;i++)if(out->valid_mask&(1u<<i))memcpy(&out->values[i],p+8+i*4,4);}
    else {memcpy(&out->sequence,p+40,4);for(int i=0;i<5;i++)if(out->valid_mask&(1u<<i)){int16_t raw;memcpy(&raw,p+8+i*2,2);out->values[i]=raw/10.0f;}}
    float flow,voltage,current,cop,power;
    if(length==80){memcpy(&flow,p+48,4);memcpy(&voltage,p+52,4);memcpy(&current,p+56,4);memcpy(&cop,p+60,4);memcpy(&power,p+64,4);}
    else if(length==56){uint16_t v16;memcpy(&v16,p+28,2);out->flow_hz=v16/10.0f;flow=out->flow_hz*60.0f/(float)flow_pulses_per_liter();memcpy(&v16,p+32,2);voltage=v16/10.0f;memcpy(&v16,p+34,2);current=v16/100.0f;memcpy(&v16,p+36,2);cop=v16/100.0f;memcpy(&power,p+38,4);power/=10000.0f;}
    else {uint16_t v16;uint32_t p32;memcpy(&v16,p+28,2);flow=v16/10.0f;memcpy(&v16,p+30,2);voltage=v16/10.0f;memcpy(&v16,p+32,2);current=v16/100.0f;memcpy(&v16,p+34,2);cop=v16/100.0f;memcpy(&p32,p+36,4);power=p32/10000.0f;}
    if(out->valid_mask&(1u<<10))out->values[5]=flow;
    /* Protocol bit 11 covers the electrical meter; bits 12/13 are statuses. */
    if(out->valid_mask&(1u<<11)){out->values[6]=current;out->values[7]=voltage;out->values[8]=power;}
    const unsigned cop_inputs=(1u<<0)|(1u<<1)|(1u<<10)|(1u<<11);
    if((out->valid_mask&cop_inputs)==cop_inputs&&flow&&power&&cop)out->values[10]=cop;
    /* No measured heat-power field exists in this packet. Do not fabricate 0. */
}
