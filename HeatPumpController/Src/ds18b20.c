#include "ds18b20.h"
#include <string.h>

#define OW_PORT GPIOB
/* Restored working shared 1-Wire bus: all currently connected sensors are on PB1. */
static const uint16_t ow_pins[5] = { GPIO_PIN_1, GPIO_PIN_1, GPIO_PIN_1, GPIO_PIN_1, GPIO_PIN_1 };
static uint16_t ow_pin = GPIO_PIN_1;
static void us(uint32_t n){uint32_t s=HAL_RCC_GetHCLKFreq()/1000000u; DWT->CYCCNT=0; while(DWT->CYCCNT<n*s){} }
static void select_pin(uint8_t index){if(index<5u)ow_pin=ow_pins[index];}
static void out(uint8_t v){GPIO_InitTypeDef g={0};g.Pin=ow_pin;g.Mode=GPIO_MODE_OUTPUT_OD;g.Pull=GPIO_PULLUP;g.Speed=GPIO_SPEED_FREQ_VERY_HIGH;HAL_GPIO_Init(OW_PORT,&g);HAL_GPIO_WritePin(OW_PORT,ow_pin,v?GPIO_PIN_SET:GPIO_PIN_RESET);}
static void in(void){GPIO_InitTypeDef g={0};g.Pin=ow_pin;g.Mode=GPIO_MODE_INPUT;g.Pull=GPIO_PULLUP;HAL_GPIO_Init(OW_PORT,&g);}
static uint8_t rd(void){return HAL_GPIO_ReadPin(OW_PORT,ow_pin)==GPIO_PIN_SET;}
static uint8_t reset(void){uint8_t p;out(0);us(480);in();us(70);p=!rd();us(410);return p;}
static void wb(uint8_t b){out(0);if(b){us(6);in();us(64);}else{us(60);in();us(10);}}
static uint8_t rb(void){uint8_t b;out(0);us(3);in();us(10);b=rd();us(53);return b;}
static void wc(uint8_t c){for(uint8_t i=0;i<8;i++){wb(c&1u);c>>=1;}}
static uint8_t rc(void){uint8_t c=0;for(uint8_t i=0;i<8;i++)c|=(uint8_t)(rb()<<i);return c;}
static uint8_t roms[5][8], rom_count;
static uint8_t last_rom[8];
void DS18B20_Init(void){CoreDebug->DEMCR|=CoreDebug_DEMCR_TRCENA_Msk;DWT->CTRL|=DWT_CTRL_CYCCNTENA_Msk;for(uint8_t i=0;i<5u;i++){select_pin(i);in();}}
uint8_t DS18B20_Scan(void){
  uint8_t last_discrepancy = 0u;
  uint8_t last_device = 0u;
  rom_count = 0u;
  memset(last_rom, 0, sizeof last_rom);

  do {
    uint8_t rom[8] = {0};
    uint8_t discrepancy = 0u;
    if (!reset()) break;
    wc(0xF0); /* SEARCH ROM */
    for (uint8_t bit = 0u; bit < 64u; bit++) {
      uint8_t bit_a = rb();
      uint8_t bit_b = rb();
      uint8_t direction;
      if (bit_a && bit_b) { rom_count = 0u; return 0u; }
      if (!bit_a && !bit_b) {
        if (bit < last_discrepancy) {
          direction = (uint8_t)((last_rom[bit / 8u] >> (bit % 8u)) & 1u);
        } else if (bit == last_discrepancy) {
          direction = 1u;
        } else {
          direction = 0u;
        }
        if (direction == 0u) discrepancy = (uint8_t)(bit + 1u);
      } else {
        direction = bit_a ? 1u : 0u;
      }
      wb(direction);
      if (direction) rom[bit / 8u] |= (uint8_t)(1u << (bit % 8u));
    }
    memcpy(last_rom, rom, sizeof last_rom);
    memcpy(roms[rom_count], rom, sizeof rom);
    rom_count++;
    last_discrepancy = discrepancy;
    if (last_discrepancy == 0u) last_device = 1u;
  } while (!last_device && rom_count < 5u);
  return rom_count;
}
uint8_t DS18B20_GetCount(void){return rom_count;}
uint8_t DS18B20_ReadTemperatureAt(uint8_t index,int16_t *temp10){
  uint8_t l,h; int16_t raw;
  if(index>=5u) return 0u;
  select_pin(index);
  if(!reset()) return 0u;
  wc(0xCC); /* one sensor on this dedicated line */
  wc(0x44);
  HAL_Delay(800);
  if(!reset()) return 0u;
  wc(0xCC);
  wc(0xBE);
  l=rc(); h=rc(); raw=(int16_t)((h<<8)|l);
  *temp10=(int16_t)((raw*10)/16);
  return 1u;
}
uint8_t DS18B20_StartConversion(uint8_t index){
  if(index>=5u) return 0u;
  select_pin(index); if(!reset()) return 0u;
  wc(0xCC); wc(0x44); return 1u;
}
uint8_t DS18B20_ReadScratchpadTemperature(uint8_t index,int16_t *temp10){
  uint8_t l,h; int16_t raw;
  if(index>=5u) return 0u;
  select_pin(index); if(!reset()) return 0u;
  wc(0xCC); wc(0xBE); l=rc(); h=rc(); raw=(int16_t)((h<<8)|l);
  *temp10=(int16_t)((raw*10)/16); return 1u;
}
uint8_t DS18B20_ReadTemperature(int16_t *temp10){if(rom_count==0)DS18B20_Scan();return DS18B20_ReadTemperatureAt(0,temp10);}
