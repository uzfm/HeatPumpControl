#include <stdint.h>
void *memset(void *dst,int v,unsigned int n){uint8_t*p=dst;while(n--)*p++=(uint8_t)v;return dst;}
#define REG(a) (*(volatile uint32_t*)(a))
#define RCC_APB1ENR REG(0x4002101Cu)
#define RCC_APB2ENR REG(0x40021018u)
#define GPIOC_CRH REG(0x40011004u)
#define GPIOC_ODR REG(0x4001100Cu)
#define GPIOA_CRH REG(0x40010804u)
#define USART_SR REG(0x40013800u)
#define USART_DR REG(0x40013804u)
#define USART_BRR REG(0x40013808u)
#define USART_CR1 REG(0x4001380Cu)
#define TIM_CR1 REG(0x40000000u)
#define TIM_SR REG(0x40000010u)
#define TIM_PSC REG(0x40000028u)
#define TIM_ARR REG(0x4000002Cu)
static uint8_t rx[268],tx[268];
static uint16_t rn,tn,tp;
static uint32_t tick,sequence,last_tx,interval=2000,rx_count,tx_count,crc_errors;
static uint8_t startup=1,led_steps;
static uint32_t crc32(const uint8_t*p,uint16_t n){uint32_t c=0xffffffffu;while(n--){c^=*p++;for(uint8_t i=0;i<8;i++)c=(c&1)?(c>>1)^0xedb88320u:c>>1;}return c^0xffffffffu;}
static void put32(uint8_t*p,uint32_t v){for(int i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static uint32_t get32(const uint8_t*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void send(uint8_t type,uint8_t seq,const uint8_t*p,uint16_t n){if(tn||n>256)return;tx[0]=0xaa;tx[1]=0x55;tx[2]=1;tx[3]=type;tx[4]=0;tx[5]=seq;tx[6]=n;tx[7]=n>>8;for(uint16_t i=0;i<n;i++)tx[8+i]=p[i];put32(&tx[8+n],crc32(&tx[2],6+n));tn=12+n;tp=0;tx_count++;}
static void command(void){uint8_t type=rx[3],seq=rx[5],answer[80]={0};uint16_t n=rx[6]|((uint16_t)rx[7]<<8);if(type==0x40&&n==6&&rx[9]==1){if(rx[8]==0){put32(answer,interval);send(0x41,seq,answer,4);}else if(rx[8]==1){uint32_t v=get32(&rx[10]);answer[0]=type;answer[1]=seq;answer[2]=(v<100||v>60000)?2:0;if(!answer[2])interval=v;send(answer[2]?3:2,seq,answer,3);}return;}if(type==0x20){uint8_t m[80]={0};put32(m,tick);put32(m+68,sequence);send(0x10,seq,m,80);return;}if(type==0x21){put32(answer,tick/1000);put32(answer+4,rx_count);put32(answer+8,tx_count);put32(answer+12,crc_errors);send(0x11,seq,answer,20);return;}if(type==0x12){static const uint8_t id[]="BluePill STM32F103 USART1";send(0x12,seq,id,sizeof(id)-1);return;}answer[0]=type;answer[1]=seq;answer[2]=2;send(3,seq,answer,3);}
static void feed(uint8_t b){if(!rn&&b!=0xaa)return;if(rn==1&&b!=0x55){rn=0;return;}rx[rn++]=b;if(rn==8){uint16_t n=rx[6]|((uint16_t)rx[7]<<8);if(n>256){rn=0;return;}}if(rn>=8){uint16_t n=rx[6]|((uint16_t)rx[7]<<8);if(rn==12+n){uint32_t got=get32(&rx[8+n]);if(rx[2]==1&&got==crc32(&rx[2],6+n)){rx_count++;command();}else crc_errors++;rn=0;}}}
int main(void){RCC_APB1ENR|=1;RCC_APB2ENR|=(1u<<2)|(1u<<4)|(1u<<14);GPIOC_CRH=(GPIOC_CRH&~(15u<<20))|(2u<<20);GPIOA_CRH=(GPIOA_CRH&~(255u<<4))|(0x4Bu<<4);USART_BRR=69;USART_CR1=(1u<<13)|(1u<<3)|(1u<<2);TIM_PSC=7999;TIM_ARR=99;TIM_SR=0;TIM_CR1=1;GPIOC_ODR|=1u<<13;for(;;){uint32_t sr=USART_SR;if(sr&(1u<<5))feed((uint8_t)USART_DR);if(tn&&(sr&(1u<<7))){USART_DR=tx[tp++];if(tp==tn)tn=0;}if(TIM_SR&1){TIM_SR=0;tick+=100;if(startup){if(++led_steps>=5){led_steps=0;GPIOC_ODR^=1u<<13;if(++sequence>=6){startup=0;sequence=0;GPIOC_ODR|=1u<<13;last_tx=tick;}}}else{GPIOC_ODR^=1u<<13;if(tick-last_tx>=interval&&!tn){uint8_t m[80]={0};last_tx=tick;put32(m,tick);put32(m+68,++sequence);send(0x10,0,m,80);}}}}}
