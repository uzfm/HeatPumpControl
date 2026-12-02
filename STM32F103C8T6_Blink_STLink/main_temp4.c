#include <stdint.h>
typedef struct {volatile uint32_t CRL,CRH,IDR,ODR,BSRR,BRR,LCKR;} GPIO_TypeDef;
typedef struct {volatile uint32_t SR,DR,BRR,CR1,CR2,CR3,GTPR;} USART_TypeDef;
typedef struct {volatile uint32_t CR1,CR2,SMCR,DIER,SR,EGR,CCMR1,CCMR2,CCER,CNT,PSC,ARR;} TIM_TypeDef;
#define GPIOA ((GPIO_TypeDef*)0x40010800u)
#define GPIOB ((GPIO_TypeDef*)0x40010C00u)
#define GPIOC ((GPIO_TypeDef*)0x40011000u)
#define USART1 ((USART_TypeDef*)0x40013800u)
#define USART2 ((USART_TypeDef*)0x40004400u)
#define TIM2 ((TIM_TypeDef*)0x40000000u)
#define RCC_APB1ENR (*(volatile uint32_t*)0x4002101Cu)
#define RCC_APB2ENR (*(volatile uint32_t*)0x40021018u)
#define RCC_APB1ENR_TIM2EN (1u)
#define RCC_APB2ENR_IOPAEN (1u<<2)
#define RCC_APB2ENR_IOPBEN (1u<<3)
#define RCC_APB2ENR_IOPCEN (1u<<4)
#define RCC_APB2ENR_USART1EN (1u<<14)
#define RCC_APB1ENR_USART2EN (1u<<17)
#define USART_SR_RXNE (1u<<5)
#define USART_SR_ORE (1u<<3)
#define USART_SR_TXE (1u<<7)
#define USART_CR1_UE (1u<<13)
#define USART_CR1_M (1u<<12)
#define USART_CR1_TE (1u<<3)
#define USART_CR1_RE (1u<<2)
#define USART_CR1_PCE (1u<<10)
#define STK_CTRL (*(volatile uint32_t*)0xE000E010u)
#define STK_LOAD (*(volatile uint32_t*)0xE000E014u)
#define STK_VAL  (*(volatile uint32_t*)0xE000E018u)
void *memset(void *d,int v,unsigned n){uint8_t*p=d;while(n--)*p++=(uint8_t)v;return d;}

static uint8_t rx[268],tx[268]; static uint16_t rn,tn,tp;
static uint32_t tick,sequence,last_tx,interval=1000,rx_count,crc_errors,led_tick;
static uint8_t led_state;
static uint16_t hlw_v10,hlw_i100; static uint32_t hlw_p10000; static uint8_t hlw_ok,hlw_buf[24],hlw_n;
static void dus(uint32_t us){uint32_t start=STK_VAL, ticks=us*8u;while((start-STK_VAL)<ticks){}}
static uint32_t crc32(const uint8_t*p,uint16_t n){uint32_t c=0xffffffffu;while(n--){c^=*p++;for(uint8_t i=0;i<8;i++)c=(c&1)?(c>>1)^0xedb88320u:c>>1;}return c^0xffffffffu;}
static void put32(uint8_t*p,uint32_t v){for(int i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static uint32_t get32(const uint8_t*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void send(uint8_t type,uint8_t seq,const uint8_t*p,uint16_t n);
static uint32_t u24(const uint8_t*p){return ((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2];}
static uint8_t hlw_frame(void){uint8_t s=0;for(uint8_t i=2;i<23;i++)s+=(uint8_t)hlw_buf[i];if(s!=hlw_buf[23])return 0;send(0x13,0,hlw_buf,24);hlw_ok=1;GPIOC->BRR=1u<<13;return 1;}
static void hlw_poll(void){
    if(tick-led_tick>=500){led_tick=tick;led_state^=1;if(led_state)GPIOC->BRR=1u<<13;else GPIOC->BSRR=1u<<13;}
    uint8_t budget=32;
    while(budget-- && (USART2->SR&(USART_SR_RXNE|USART_SR_ORE))){
        uint32_t sr=USART2->SR;
        uint8_t b=(uint8_t)USART2->DR;
        if(sr&USART_SR_ORE){hlw_n=0;continue;}
        if(hlw_n==0){if(b!=0xF2u)continue;}
        hlw_buf[hlw_n++]=b;
        if(hlw_n==24){if(!hlw_frame()){}hlw_n=0;}
    }
}
static void send(uint8_t type,uint8_t seq,const uint8_t*p,uint16_t n){if((tn&&type!=0x10)||n>256)return;tx[0]=0xaa;tx[1]=0x55;tx[2]=1;tx[3]=type;tx[4]=0;tx[5]=seq;tx[6]=n;tx[7]=n>>8;for(uint16_t i=0;i<n;i++)tx[8+i]=p[i];put32(&tx[8+n],crc32(&tx[2],6+n));tn=12+n;tp=0;}
static void pinmode(GPIO_TypeDef*g,uint8_t b,uint8_t v){volatile uint32_t *r=b<8?&g->CRL:&g->CRH;uint8_t s=(b&7)*4;*r=(*r&~(15u<<s))|(v<<s);}
static void ow_out(GPIO_TypeDef*g,uint8_t b){pinmode(g,b,1);}
static void ow_in(GPIO_TypeDef*g,uint8_t b){pinmode(g,b,8);g->BSRR=1u<<b;}
static uint8_t ow_read(GPIO_TypeDef*g,uint8_t b){return (g->IDR>>b)&1;}
static void ow_low(GPIO_TypeDef*g,uint8_t b){g->BRR=1u<<b;}
static void ow_high(GPIO_TypeDef*g,uint8_t b){g->BSRR=1u<<b;}
static uint8_t ow_reset(GPIO_TypeDef*g,uint8_t b){uint8_t p;ow_out(g,b);ow_low(g,b);dus(480);ow_in(g,b);dus(70);p=!ow_read(g,b);dus(410);return p;}
static void ow_bit(GPIO_TypeDef*g,uint8_t b,uint8_t v){ow_out(g,b);ow_low(g,b);if(v){dus(6);ow_in(g,b);dus(64);}else{dus(60);ow_in(g,b);dus(10);}}
static uint8_t ow_rbit(GPIO_TypeDef*g,uint8_t b){uint8_t v;ow_out(g,b);ow_low(g,b);dus(6);ow_in(g,b);dus(9);v=ow_read(g,b);dus(55);return v;}
static void ow_byte(GPIO_TypeDef*g,uint8_t b,uint8_t v){for(uint8_t i=0;i<8;i++,v>>=1)ow_bit(g,b,v&1);}
static uint8_t ow_getbyte(GPIO_TypeDef*g,uint8_t b){uint8_t v=0;for(uint8_t i=0;i<8;i++)v|=ow_rbit(g,b)<<i;return v;}
static uint8_t ow_crc(const uint8_t*p){uint8_t c=0;for(uint8_t i=0;i<8;i++){uint8_t x=c^p[i];for(uint8_t j=0;j<8;j++)x=(x&1)?(x>>1)^0x8c:x>>1;c=x;}return c;}
static GPIO_TypeDef* sg(uint8_t i){return GPIOB;}
static uint8_t sb(uint8_t i){static const uint8_t p[4]={1,10,11,12};return p[i];}
static uint8_t ow_start(GPIO_TypeDef*g,uint8_t b){if(!ow_reset(g,b))return 0;ow_byte(g,b,0xcc);ow_byte(g,b,0x44);return 1;}
static uint8_t ow_read_temp(GPIO_TypeDef*g,uint8_t b,int16_t*out){uint8_t sp[9];if(!ow_reset(g,b))return 0;ow_byte(g,b,0xcc);ow_byte(g,b,0xbe);for(uint8_t i=0;i<9;i++)sp[i]=ow_getbyte(g,b);if(ow_crc(sp)!=sp[8])return 0;*out=(int16_t)((((int16_t)((uint16_t)sp[1]<<8|sp[0]))*10)/16);return 1;}
static uint8_t meas_active,meas_index,meas_mask;static uint32_t meas_deadline;static int16_t meas_values[4];
static uint32_t flow_pulses,flow_window_start;static uint8_t flow_last_level,flow_ready;static uint16_t flow_x10;
static void flow_poll(void){uint8_t level=ow_read(GPIOA,0);if(!flow_ready){flow_last_level=level;flow_window_start=tick;flow_ready=1;return;}if(level&&!flow_last_level)flow_pulses++;flow_last_level=level;if(tick-flow_window_start>=1000){flow_x10=(uint16_t)((flow_pulses*600u+448u)/897u);flow_pulses=0;flow_window_start=tick;}}
static void measurement_task(void){int16_t t;if(!meas_active){if(tick-last_tx<interval)return;last_tx=tick;meas_active=1;meas_index=0;meas_mask=0;if(ow_start(sg(0),sb(0)))meas_deadline=tick+800;else meas_deadline=tick;return;}if(tick<meas_deadline)return;if(ow_read_temp(sg(meas_index),sb(meas_index),&t)){meas_mask|=1u<<meas_index;meas_values[meas_index]=t;}meas_index++;if(meas_index<4){if(ow_start(sg(meas_index),sb(meas_index)))meas_deadline=tick+800;else meas_deadline=tick;return;}uint16_t mask=(uint16_t)meas_mask|(1u<<10);uint8_t m[56]={0};m[4]=(uint8_t)mask;m[5]=(uint8_t)(mask>>8);for(uint8_t i=0;i<4;i++){m[8+i*2]=(uint8_t)meas_values[i];m[9+i*2]=(uint8_t)(meas_values[i]>>8);}m[28]=(uint8_t)flow_x10;m[29]=(uint8_t)(flow_x10>>8);put32(m,tick);put32(m+40,++sequence);send(0x10,0,m,56);meas_active=0;}
static void command(void){uint8_t type=rx[3],seq=rx[5],a[80]={0};uint16_t n=rx[6]|((uint16_t)rx[7]<<8);if(type==0x40&&n==6&&rx[9]==1){if(rx[8]==0)put32(a,interval);else{uint32_t v=get32(&rx[10]);if(v>=100&&v<=60000)interval=v;}send(0x41,seq,a,4);return;}if(type==0x20){put32(a,tick);put32(a+40,sequence);send(0x10,seq,a,56);return;}if(type==0x21){put32(a,tick/1000);put32(a+4,rx_count);put32(a+8,tx?1:0);put32(a+12,crc_errors);send(0x11,seq,a,20);return;}if(type==0x12){static const uint8_t id[]="BluePill STM32F103 DS18B20x4";send(0x12,seq,id,sizeof(id)-1);}}
static void feed(uint8_t b){if(!rn&&b!=0xaa)return;if(rn==1&&b!=0x55){rn=0;return;}rx[rn++]=b;if(rn>=8){uint16_t n=rx[6]|((uint16_t)rx[7]<<8);if(n>256){rn=0;return;}if(rn==12+n){uint32_t got=get32(&rx[8+n]);if(rx[2]==1&&got==crc32(&rx[2],6+n)){rx_count++;command();}else crc_errors++;rn=0;}}}
int main(void){STK_LOAD=0x00ffffffu;STK_VAL=0;STK_CTRL=5;RCC_APB1ENR|=RCC_APB1ENR_TIM2EN|RCC_APB1ENR_USART2EN;RCC_APB2ENR|=RCC_APB2ENR_IOPAEN|RCC_APB2ENR_IOPBEN|RCC_APB2ENR_IOPCEN|RCC_APB2ENR_USART1EN;GPIOC->CRH=(GPIOC->CRH&~(15u<<20))|(2u<<20);GPIOA->CRH=(GPIOA->CRH&~(255u<<4))|(0x4Bu<<4);GPIOA->CRL=(GPIOA->CRL&~(255u<<8))|(0x84u<<8);pinmode(GPIOA,0,8);GPIOA->BSRR=1u;USART1->BRR=69;USART1->CR1=USART_CR1_UE|USART_CR1_TE|USART_CR1_RE;USART2->BRR=1667;USART2->CR1=USART_CR1_UE|USART_CR1_RE;TIM2->PSC=7999;TIM2->ARR=99;TIM2->CR1=1;for(;;){uint32_t sr=USART1->SR;if(sr&USART_SR_RXNE)feed((uint8_t)USART1->DR);hlw_poll();if(tn&&(sr&USART_SR_TXE)){USART1->DR=tx[tp++];if(tp==tn)tn=0;}if(TIM2->SR&1){TIM2->SR=0;tick+=100;flow_poll();}measurement_task();}}
