#include "uart_transport.h"
#include "telemetry.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include "freertos/queue.h"
#include "freertos/semphr.h"
static QueueHandle_t replies;static SemaphoreHandle_t rpc_lock;
typedef struct {uint8_t type,seq;uint16_t len;uint8_t data[256];} Reply;
static const char *TAG="stm32_uart";
#define U UART_NUM_1
#define TX GPIO_NUM_3
#define RX GPIO_NUM_2
#define BOOT GPIO_NUM_4
#define RESET GPIO_NUM_5
static volatile bool flash_mode;
static void uart_test_task(void *arg){vTaskDelay(pdMS_TO_TICKS(1000));gpio_set_direction(TX,GPIO_MODE_OUTPUT);for(;;){gpio_set_level(TX,1);vTaskDelay(pdMS_TO_TICKS(500));gpio_set_level(TX,0);vTaskDelay(pdMS_TO_TICKS(500));}}
static uint32_t crc32(const uint8_t *p,uint16_t n){uint32_t c=0xffffffff;while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c&1)?(c>>1)^0xedb88320:c>>1;}return c^0xffffffff;}
static void task(void *arg){uint8_t b,buf[300];uint16_t n=0;for(;;){if(flash_mode){n=0;vTaskDelay(pdMS_TO_TICKS(20));continue;}if(uart_read_bytes(U,&b,1,pdMS_TO_TICKS(100))!=1)continue;if(n==0&&b!=0xaa)continue;if(n==1&&b!=0x55){n=0;continue;}if(n<sizeof(buf))buf[n++]=b;else n=0;if(n>=8){uint16_t len=(uint16_t)buf[6]|((uint16_t)buf[7]<<8);uint16_t total=12+len;if(len>256){n=0;continue;}if(n==total){uint32_t got;memcpy(&got,&buf[8+len],4);uint32_t calc=crc32(&buf[2],6+len);if(buf[2]==1&&calc==got){if(buf[3]==0x10&&(len==52||len==56||len==80))telemetry_external_measurement(&buf[8],len);else if(buf[3]==0x13&&len==24)telemetry_external_hlw_raw(&buf[8],len);else{Reply reply={.type=buf[3],.seq=buf[5],.len=len};memcpy(reply.data,buf+8,len);xQueueSend(replies,&reply,0);}}n=0;}}}}
void uart_transport_set_flash_mode(bool active){flash_mode=active;ESP_ERROR_CHECK(uart_set_pin(U,GPIO_NUM_3,GPIO_NUM_2,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE));ESP_ERROR_CHECK(uart_set_baudrate(U,active?9600:115200));ESP_ERROR_CHECK(uart_set_parity(U,active?UART_PARITY_EVEN:UART_PARITY_DISABLE));uart_flush_input(U);if(active)vTaskDelay(pdMS_TO_TICKS(150));}
void uart_transport_init(void){replies=xQueueCreate(8,sizeof(Reply));rpc_lock=xSemaphoreCreateMutex();configASSERT(replies&&rpc_lock);uart_config_t c={.baud_rate=115200,.data_bits=UART_DATA_8_BITS,.parity=UART_PARITY_DISABLE,.stop_bits=UART_STOP_BITS_1,.flow_ctrl=UART_HW_FLOWCTRL_DISABLE,.source_clk=UART_SCLK_DEFAULT};ESP_ERROR_CHECK(uart_driver_install(U,2048,0,0,NULL,0));ESP_ERROR_CHECK(uart_param_config(U,&c));ESP_ERROR_CHECK(uart_set_pin(U,TX,RX,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE));xTaskCreate(task,"stm32_uart",4096,NULL,8,NULL);ESP_LOGI(TAG,"UART1 STM32: TX=GPIO3 RX=GPIO2; BOOT0/NRST external");}


bool uart_rpc(uint8_t type,const uint8_t *data,uint16_t len,uint8_t expected,uint8_t *out,uint16_t *outlen){
 if(!rpc_lock||len>256||flash_mode||xSemaphoreTake(rpc_lock,pdMS_TO_TICKS(100))!=pdTRUE)return false;
 static uint8_t sequence;uint8_t frame[268];uint8_t seq=++sequence;Reply reply;
 while(xQueueReceive(replies,&reply,0)==pdTRUE){}
 frame[0]=0xaa;frame[1]=0x55;frame[2]=1;frame[3]=type;frame[4]=0;frame[5]=seq;frame[6]=len;frame[7]=len>>8;
 if(len){memcpy(frame+8,data,len);}
 uint32_t crc=crc32(frame+2,6+len);memcpy(frame+8+len,&crc,4);
 uart_write_bytes(U,(char*)frame,12+len);bool ok=false;TickType_t start=xTaskGetTickCount(),limit=pdMS_TO_TICKS(5000);
 while(xTaskGetTickCount()-start<limit){if(xQueueReceive(replies,&reply,pdMS_TO_TICKS(100))!=pdTRUE)continue;if(reply.seq!=seq)continue;
 if(reply.type==expected&&reply.len<=*outlen){memcpy(out,reply.data,reply.len);*outlen=reply.len;ok=true;}break;}
 xSemaphoreGive(rpc_lock);return ok;
}



