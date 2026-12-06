#include "stm32_flash.h"
#include "uart_transport.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <stdio.h>
#include <stdbool.h>

#define U UART_NUM_1
#define BOOT GPIO_NUM_4
#define RESET GPIO_NUM_5
#define BASE 0x08000000u
#define MAX_IMAGE (32u*1024u)
#define ACK 0x79
static const char *TAG="stm32_flash";
static volatile unsigned progress_pct;
static const char *volatile progress_stage="Очікування";
static volatile bool progress_busy;
static httpd_req_t *progress_stream;
static void start_stream(httpd_req_t *r){char v[8];if(httpd_req_get_hdr_value_str(r,"X-Progress-Stream",v,sizeof(v))==ESP_OK&&v[0]=='1'){httpd_resp_set_type(r,"text/plain; charset=utf-8");httpd_resp_set_hdr(r,"Cache-Control","no-store");progress_stream=r;}}
static esp_err_t end_stream(bool ok,const char *detail){char line[180];snprintf(line,sizeof(line),"result|%s|%s\n",ok?"ok":"error",detail);esp_err_t e=httpd_resp_send_chunk(progress_stream,line,HTTPD_RESP_USE_STRLEN);if(e==ESP_OK)e=httpd_resp_send_chunk(progress_stream,NULL,0);progress_stream=NULL;return e;}
static void progress(const char *stage,unsigned pct,bool busy){progress_stage=stage;progress_pct=pct;progress_busy=busy;if(progress_stream){char line[160];snprintf(line,sizeof(line),"stage|%u|%s\n",pct,stage);httpd_resp_send_chunk(progress_stream,line,HTTPD_RESP_USE_STRLEN);}}
esp_err_t stm32_progress_get(httpd_req_t *r){char out[160];snprintf(out,sizeof(out),"{\"stage\":\"%s\",\"percent\":%u,\"busy\":%s}",progress_stage,progress_pct,progress_busy?"true":"false");httpd_resp_set_type(r,"application/json");httpd_resp_set_hdr(r,"Cache-Control","no-store");return httpd_resp_sendstr(r,out);}

static bool rb(uint8_t *v,int ms){return uart_read_bytes(U,v,1,pdMS_TO_TICKS(ms))==1;}
static bool ack(int ms){TickType_t deadline=xTaskGetTickCount()+pdMS_TO_TICKS(ms);uint8_t v;unsigned skipped=0;while(xTaskGetTickCount()<deadline){int left=(int)pdTICKS_TO_MS(deadline-xTaskGetTickCount());if(left<1)left=1;if(!rb(&v,left))break;if(v==ACK){ESP_LOGI(TAG,"ACK received after %u extra byte(s)",skipped);return true;}if(v==0x1f){ESP_LOGE(TAG,"ROM NACK 0x1f");return false;}if(skipped++<8)ESP_LOGW(TAG,"unexpected boot RX 0x%02x",v);}uint32_t baud=0;uart_parity_t parity=UART_PARITY_DISABLE;uart_word_length_t bits=UART_DATA_8_BITS;uart_get_baudrate(U,&baud);uart_get_parity(U,&parity);uart_get_word_length(U,&bits);ESP_LOGE(TAG,"ACK timeout: baud=%lu parity=%d bits=%d skipped=%u TXlevel=%d RXlevel=%d",(unsigned long)baud,parity,bits,skipped,gpio_get_level(GPIO_NUM_3),gpio_get_level(GPIO_NUM_2));return false;}
static bool cmd(uint8_t c){uint8_t p[2]={c,(uint8_t)~c};uart_write_bytes(U,(char*)p,2);uart_wait_tx_done(U,pdMS_TO_TICKS(100));return ack(1500);}
static bool addr(uint32_t a){uint8_t p[5]={(uint8_t)(a>>24),(uint8_t)(a>>16),(uint8_t)(a>>8),(uint8_t)a,0};p[4]=p[0]^p[1]^p[2]^p[3];uart_write_bytes(U,(char*)p,5);uart_wait_tx_done(U,pdMS_TO_TICKS(100));return ack(1500);}
/* BOOT0 and NRST are controlled externally by the user during this test. */
static void boot_mode(bool on){gpio_set_direction(RESET,GPIO_MODE_OUTPUT_OD);gpio_set_pull_mode(RESET,GPIO_PULLUP_ONLY);gpio_set_level(RESET,1);gpio_set_direction(BOOT,GPIO_MODE_OUTPUT);gpio_set_level(BOOT,on?1:0);if(on){vTaskDelay(pdMS_TO_TICKS(20));gpio_set_level(RESET,0);vTaskDelay(pdMS_TO_TICKS(120));gpio_set_direction(RESET,GPIO_MODE_INPUT);gpio_set_pull_mode(RESET,GPIO_PULLUP_ONLY);vTaskDelay(pdMS_TO_TICKS(250));ESP_LOGI(TAG,"STM32 reset into ROM bootloader");}else{gpio_set_direction(RESET,GPIO_MODE_INPUT);gpio_set_pull_mode(RESET,GPIO_PULLUP_ONLY);}}
static int hd(char c){if(c>='0'&&c<='9')return c-'0';if(c>='A'&&c<='F')return c-'A'+10;if(c>='a'&&c<='f')return c-'a'+10;return -1;}
static int hb(const uint8_t *p){int a=hd((char)p[0]),b=hd((char)p[1]);return a<0||b<0?-1:(a<<4)|b;}

static bool decode_hex(const uint8_t *s,size_t len,uint8_t *out,size_t *outlen,char *err,size_t erlen){
 size_t p=0,hi=0,max=0;bool eof=false;memset(out,0xff,*outlen);
 while(p<len){while(p<len&&(s[p]=='\r'||s[p]=='\n'))p++;if(p>=len)break;if(s[p++]!=':'){snprintf(err,erlen,"HEX colon missing");return false;}size_t st=p-1,e=p;while(e<len&&s[e]!='\r'&&s[e]!='\n')e++;size_t nhex=e-p;if(nhex<10||(nhex&1)){snprintf(err,erlen,"HEX line length");return false;}
  int n=hb(s+p),a=hb(s+p+2),b=hb(s+p+4),t=hb(s+p+6);if(n<0||a<0||b<0||t<0||nhex!=(size_t)(10+n*2)){snprintf(err,erlen,"HEX record invalid");return false;}uint8_t sum=0;for(int i=0;i<n+5;i++){int v=hb(s+p+i*2);if(v<0){snprintf(err,erlen,"HEX digit invalid");return false;}sum+=(uint8_t)v;}if(sum){snprintf(err,erlen,"HEX checksum at %u",(unsigned)st);return false;}
  uint32_t ra=((uint32_t)a<<8)|(uint32_t)b;if(t==0){uint32_t absolute=hi+ra;if(absolute<BASE||absolute-BASE+(uint32_t)n>*outlen){snprintf(err,erlen,"HEX address out of range");return false;}size_t off=absolute-BASE;for(int i=0;i<n;i++)out[off+i]=(uint8_t)hb(s+p+8+i*2);if(off+n>max)max=off+n;}else if(t==1){eof=true;break;}else if(t==4&&n==2){hi=((uint32_t)hb(s+p+8)<<24)|((uint32_t)hb(s+p+10)<<16);}p=e;
 }
 if(!eof||!max){snprintf(err,erlen,"HEX EOF/data missing");return false;}*outlen=max;return true;
}

static esp_err_t pins_reply(httpd_req_t *r){char o[48];snprintf(o,sizeof(o),"boot=%d reset=%d",gpio_get_level(BOOT),gpio_get_level(RESET));return httpd_resp_sendstr(r,o);}
esp_err_t stm32_pins_post(httpd_req_t *r){char b[96]={0};int n=httpd_req_recv(r,b,sizeof(b)-1);if(n<=0)return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"pin command missing");gpio_set_direction(BOOT,GPIO_MODE_OUTPUT);gpio_set_direction(RESET,GPIO_MODE_OUTPUT);if(strstr(b,"boot")&&strstr(b,"1"))gpio_set_level(BOOT,1);if(strstr(b,"boot")&&strstr(b,"0"))gpio_set_level(BOOT,0);if(strstr(b,"reset")){gpio_set_level(RESET,0);vTaskDelay(pdMS_TO_TICKS(120));gpio_set_level(RESET,1);}return pins_reply(r);}
esp_err_t stm32_boot1_get(httpd_req_t*r){gpio_set_direction(BOOT,GPIO_MODE_OUTPUT);gpio_set_level(BOOT,1);return pins_reply(r);}
esp_err_t stm32_boot0_get(httpd_req_t*r){gpio_set_direction(BOOT,GPIO_MODE_OUTPUT);gpio_set_level(BOOT,0);return pins_reply(r);}
esp_err_t stm32_reset_get(httpd_req_t*r){gpio_set_direction(RESET,GPIO_MODE_OUTPUT);gpio_set_level(RESET,0);vTaskDelay(pdMS_TO_TICKS(120));gpio_set_level(RESET,1);return pins_reply(r);}


/* SD staging uses bounded buffers; no firmware-sized RAM allocations. */
static FILE *stage_sd(httpd_req_t *r,size_t *length,char *why,size_t cap){
 FILE *raw=fopen("/sdcard/heatpump/stm32-upload.tmp","w+b");
 if(!raw){snprintf(why,cap,"SD unavailable for firmware staging");return NULL;}
 uint8_t chunk[1024];size_t left=r->content_len;
 while(left){int n=httpd_req_recv(r,(char*)chunk,left>sizeof(chunk)?sizeof(chunk):left);
 if(n<=0||fwrite(chunk,1,n,raw)!=(size_t)n){fclose(raw);snprintf(why,cap,"SD upload incomplete");return NULL;}left-=n;}
 fflush(raw);rewind(raw);int first=fgetc(raw);rewind(raw);
 FILE *image=fopen("/sdcard/heatpump/stm32-image.tmp","w+b");
 if(!image){fclose(raw);snprintf(why,cap,"Cannot create SD image");return NULL;}
 memset(chunk,255,sizeof(chunk));
 for(size_t i=0;i<MAX_IMAGE;i+=sizeof(chunk))if(fwrite(chunk,1,sizeof(chunk),image)!=sizeof(chunk))goto fail;
 rewind(image);size_t high=0;uint32_t upper=0;bool eof=false;
 if(first==':'){
 char line[524];while(fgets(line,sizeof(line),raw)){
 size_t n=strcspn(line,"\r\n");if(!n)continue;
 if(line[0]!=':'||n<11){goto fail;}
 int count=hb((uint8_t*)line+1);
 if(count<0||n!=(size_t)(11+2*count))goto fail;
 uint8_t record[260],sum=0;for(int j=0;j<count+5;j++){int v=hb((uint8_t*)line+1+2*j);if(v<0)goto fail;record[j]=v;sum+=v;}if(sum)goto fail;
 uint32_t a=((uint32_t)record[1]<<8)|record[2];int type=record[3];
 if(type==0){uint64_t address=(uint64_t)upper+a;if(address<BASE||address+count>BASE+MAX_IMAGE)goto fail;size_t off=address-BASE;if(fseek(image,off,SEEK_SET)||fwrite(record+4,1,count,image)!=(size_t)count)goto fail;if(off+count>high)high=off+count;}
 else if(type==1){if(count||a)goto fail;eof=true;break;}
 else if(type==4){if(count!=2||a)goto fail;upper=((uint32_t)record[4]<<24)|((uint32_t)record[5]<<16);}
 else if(type==2){if(count!=2||a)goto fail;upper=(((uint32_t)record[4]<<8)|record[5])<<4;}
 else if(type!=3&&type!=5)goto fail;
 }if(!eof||!high)goto fail;
 }else{if((size_t)r->content_len>MAX_IMAGE)goto fail;rewind(image);while((left=fread(chunk,1,sizeof(chunk),raw))){if(fwrite(chunk,1,left,image)!=left)goto fail;high+=left;}if(ferror(raw))goto fail;}
 if(fflush(image)){goto fail;}
 fclose(raw);*length=high;return image;
fail:fclose(raw);fclose(image);snprintf(why,cap,"Invalid HEX checksum/address/record or SD I/O error");return NULL;
}
esp_err_t stm32_erase_post(httpd_req_t *r){
 start_stream(r);
 progress("Підготовка UART і перезапуск STM32",5,true);
 uart_transport_set_flash_mode(true);uart_config_t boot_uart={.baud_rate=9600,.data_bits=UART_DATA_8_BITS,.parity=UART_PARITY_EVEN,.stop_bits=UART_STOP_BITS_1,.flow_ctrl=UART_HW_FLOWCTRL_DISABLE,.source_clk=UART_SCLK_DEFAULT};ESP_ERROR_CHECK(uart_param_config(U,&boot_uart));ESP_ERROR_CHECK(uart_set_pin(U,GPIO_NUM_3,GPIO_NUM_2,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE));uart_flush_input(U);boot_mode(true);
 uint8_t sync=127;uart_write_bytes(U,(char*)&sync,1);uart_wait_tx_done(U,pdMS_TO_TICKS(100));
 bool synced=ack(1500);
 if(!synced){boot_mode(true);uart_flush_input(U);uart_write_bytes(U,(char*)&sync,1);uart_wait_tx_done(U,pdMS_TO_TICKS(100));synced=ack(1500);}
 bool ok=synced&&cmd(0x43);uint8_t erase[]={255,0};
 progress("Стирання Flash STM32",40,true);
 if(ok){uart_write_bytes(U,(char*)erase,2);uart_wait_tx_done(U,pdMS_TO_TICKS(100));ok=ack(20000);}
 if(ok){ok=cmd(0x11)&&addr(BASE);uint8_t rq[]={7,248};if(ok){uart_write_bytes(U,(char*)rq,2);ok=ack(1500);for(int i=0;ok&&i<8;i++){uint8_t b;ok=rb(&b,1500)&&b==255;}}}
 boot_mode(false);uart_set_parity(U,UART_PARITY_DISABLE);uart_flush_input(U);uart_transport_set_flash_mode(false);
 progress(ok?"Flash стерто":"Помилка стирання",ok?100:0,false);
 if(progress_stream)return end_stream(ok,ok?"Flash стерто":"Стирання або перевірка не вдалися");
 return ok?httpd_resp_sendstr(r,"{\"ok\":true,\"erased\":true}"):httpd_resp_send_err(r,HTTPD_500_INTERNAL_SERVER_ERROR,"STM32 erase/verification failed");
}

esp_err_t stm32_flash_post(httpd_req_t *r){
 progress("Передавання HEX на SD",2,true);
 size_t len=0;char why[128];FILE *staged=stage_sd(r,&len,why,sizeof(why));if(!staged){progress("Помилка підготовки HEX",0,false);return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,why);}uint8_t img[256];start_stream(r);progress("Вхід у завантажувач STM32",10,true);
 uart_transport_set_flash_mode(true);uart_config_t c={.baud_rate=9600,.data_bits=UART_DATA_8_BITS,.parity=UART_PARITY_EVEN,.stop_bits=UART_STOP_BITS_1,.flow_ctrl=UART_HW_FLOWCTRL_DISABLE,.source_clk=UART_SCLK_DEFAULT};ESP_ERROR_CHECK(uart_param_config(U,&c));ESP_ERROR_CHECK(uart_set_pin(U,GPIO_NUM_3,GPIO_NUM_2,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE));uart_flush_input(U);boot_mode(true);bool ok=false;const char *stage="sync";progress("Синхронізація ROM",15,true);uint8_t q=0x7f;uint32_t actual_baud=0;uart_parity_t actual_parity=UART_PARITY_DISABLE;uart_word_length_t actual_bits=UART_DATA_8_BITS;uart_get_baudrate(U,&actual_baud);uart_get_parity(U,&actual_parity);uart_get_word_length(U,&actual_bits);ESP_LOGI(TAG,"SYNC UART1 baud=%lu parity=%d bits=%d TXlevel=%d RXlevel=%d",(unsigned long)actual_baud,actual_parity,actual_bits,gpio_get_level(GPIO_NUM_3),gpio_get_level(GPIO_NUM_2));int written=uart_write_bytes(U,(char*)&q,1);esp_err_t sent=uart_wait_tx_done(U,pdMS_TO_TICKS(100));ESP_LOGI(TAG,"sync sent bytes=%d drain=%s",written,esp_err_to_name(sent));if(!ack(1500)){boot_mode(true);uart_flush_input(U);uart_write_bytes(U,(char*)&q,1);uart_wait_tx_done(U,pdMS_TO_TICKS(100));if(!ack(1500))goto done;}stage="erase-command";progress("Стирання Flash STM32",20,true);if(!cmd(0x43))goto done;stage="erase";uint8_t er[2]={0xff,0x00};uart_write_bytes(U,(char*)er,2);uart_wait_tx_done(U,pdMS_TO_TICKS(100));if(!ack(20000))goto done;
 progress("Запис Flash STM32",30,true);
 for(size_t off=0;off<len;){size_t want=len-off>256?256:len-off,pad=(4-(want&3))&3,n=want+pad;if(fseek(staged,off,SEEK_SET)||fread(img,1,n,staged)!=n)goto done;stage="write-command";if(!cmd(0x31))goto done;stage="address";if(!addr(BASE+off))goto done;uint8_t l=n-1,sum=l;uart_write_bytes(U,(char*)&l,1);for(size_t i=0;i<n;i++){uart_write_bytes(U,(char*)&img[i],1);sum^=img[i];}uart_write_bytes(U,(char*)&sum,1);uart_wait_tx_done(U,pdMS_TO_TICKS(100));stage="write-data";if(!ack(4000))goto done;off+=want;progress("Запис Flash STM32",30+(unsigned)(40*off/len),true);}
 stage="verify";progress("Читання і перевірка Flash",70,true);
 for(size_t off=0;off<len;){uint8_t check[256];size_t n=len-off>256?256:len-off;if(!cmd(0x11)||!addr(BASE+off))goto done;uint8_t rq[2]={(uint8_t)(n-1),(uint8_t)~(n-1)};uart_write_bytes(U,(char*)rq,2);uart_wait_tx_done(U,pdMS_TO_TICKS(100));if(!ack(1500))goto done;for(size_t j=0;j<n;j++){if(!rb(&check[j],1500))goto done;}if(fseek(staged,off,SEEK_SET)||fread(img,1,n,staged)!=n||memcmp(check,img,n)!=0){ESP_LOGE(TAG,"verify mismatch at %u",(unsigned)off);goto done;}off+=n;progress("Читання і перевірка Flash",70+(unsigned)(25*off/len),true);}
 ok=true;
done:ESP_LOGI(TAG,"flash ok=%d stage=%s bytes=%u",ok,stage,(unsigned)len);if(ok){progress("Запуск STM32",97,true);boot_mode(false);}c.parity=UART_PARITY_DISABLE;ESP_ERROR_CHECK(uart_param_config(U,&c));uart_flush(U);uart_transport_set_flash_mode(false);fclose(staged);if(!ok){progress("Помилка прошивки",0,false);char m[128];snprintf(m,sizeof(m),"STM32 bootloader failed at %s",stage);return progress_stream?end_stream(false,m):httpd_resp_send_err(r,HTTPD_500_INTERNAL_SERVER_ERROR,m);}gpio_set_level(RESET,0);vTaskDelay(pdMS_TO_TICKS(120));gpio_set_level(RESET,1);progress("Готово: Flash перевірено, STM32 запущено",100,false);return progress_stream?end_stream(true,"Flash звірено; STM32 запущено"):httpd_resp_sendstr(r,"{\"ok\":true,\"device\":\"STM32F103\"}");
}
