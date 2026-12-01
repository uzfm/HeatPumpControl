#include "main.h"
#define APP_A_ADDRESS 0x08008000u
static void jump_to_app(void){uint32_t sp=*(volatile uint32_t*)APP_A_ADDRESS;uint32_t reset=*(volatile uint32_t*)(APP_A_ADDRESS+4u);void(*app)(void)=(void(*)(void))reset;/* STM32F405 SRAM: 0x20000000..0x2001FFFF */if(sp<0x20000000u||sp>0x20020000u)return;if(reset<APP_A_ADDRESS||reset>=0x08020000u)return;__disable_irq();HAL_DeInit();SCB->VTOR=APP_A_ADDRESS;__set_MSP(sp);app();}
int main(void){HAL_Init();jump_to_app();while(1){HAL_Delay(100);}}
void SysTick_Handler(void){HAL_IncTick();}
void Error_Handler(void){while(1){}}
