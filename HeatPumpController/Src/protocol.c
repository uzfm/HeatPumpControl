#include "protocol.h"
#include <string.h>
static UART_HandleTypeDef *u; static uint8_t rx,st,type,flags,seq,lo,payload[PROTO_MAX_PAYLOAD],frame[270]; static uint16_t pos,len; static volatile uint8_t tx_busy;static uint8_t rx_crc[4]; static uint32_t rx_started;
static uint8_t q_pending,q_type,q_flags,q_seq,q_payload[PROTO_MAX_PAYLOAD]; static uint16_t q_len;
static volatile uint8_t cmd_pending,cmd_type,cmd_seq; static uint16_t cmd_len; static uint8_t cmd_payload[PROTO_MAX_PAYLOAD];
static ProtocolMeasurements measurements;
typedef struct __attribute__((packed)){int32_t gain_ppm;int32_t offset;uint8_t flags;} CalRecord;
typedef struct __attribute__((packed)){uint32_t magic,sequence;CalRecord rec[15];uint8_t reserved[5];uint32_t crc;} CalStore;
static uint32_t transmit_interval_ms=1000u;
static CalStore cal; static uint32_t rx_frames,tx_frames,crc_errors,error_counter; static uint8_t ack_pending,ack_seq,ack_code;
#define CAL_MAGIC 0x48504331u
#define CAL_A 0x080E0000u
#define CAL_B 0x080C0000u
uint32_t Protocol_Crc32(const uint8_t *p,uint16_t n){uint32_t c=0xFFFFFFFFu;while(n--){c^=*p++;for(uint8_t i=0;i<8;i++)c=(c&1u)?(c>>1)^0xEDB88320u:c>>1;}return c^0xFFFFFFFFu;}
static uint32_t cc(const CalStore*x){return Protocol_Crc32((const uint8_t*)x,(uint16_t)(sizeof(CalStore)-4u));}
static void defaults(void){memset(&cal,0,sizeof cal);cal.magic=CAL_MAGIC;cal.sequence=1;for(uint8_t i=0;i<15;i++)cal.rec[i].gain_ppm=1000000;cal.crc=cc(&cal);}
static void load(void){const CalStore*a=(const CalStore*)CAL_A,*b=(const CalStore*)CAL_B;uint8_t va=a->magic==CAL_MAGIC&&a->crc==cc(a),vb=b->magic==CAL_MAGIC&&b->crc==cc(b);if(va&&(!vb||a->sequence>=b->sequence))memcpy(&cal,a,sizeof cal);else if(vb)memcpy(&cal,b,sizeof cal);else defaults();}
static uint8_t save(void){HAL_FLASH_Unlock();FLASH_EraseInitTypeDef e={0};uint32_t err=0;e.TypeErase=FLASH_TYPEERASE_SECTORS;e.VoltageRange=FLASH_VOLTAGE_RANGE_3;e.Sector=((cal.sequence+1u)&1u)?FLASH_SECTOR_11:FLASH_SECTOR_10;e.NbSectors=1;HAL_StatusTypeDef s=HAL_FLASHEx_Erase(&e,&err);if(s==HAL_OK){cal.sequence++;cal.crc=cc(&cal);uint32_t a=(cal.sequence&1u)?CAL_A:CAL_B;for(uint32_t i=0;i<sizeof cal;i+=4){uint32_t word=0xFFFFFFFFu;memcpy(&word,(const uint8_t*)&cal+i,4);if(HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD,a+i,word)!=HAL_OK){s=HAL_ERROR;break;}}}HAL_FLASH_Lock();return s==HAL_OK;}
static void send(uint8_t t,uint8_t f,uint8_t s,const uint8_t*p,uint16_t n){if(n>PROTO_MAX_PAYLOAD)return;if(tx_busy){if(!q_pending||t!=PROTO_MEASUREMENTS){q_pending=1;q_type=t;q_flags=f;q_seq=s;q_len=n;memcpy(q_payload,p,n);}return;}uint16_t i=0;uint32_t c;frame[i++]=0xAA;frame[i++]=0x55;frame[i++]=1;frame[i++]=t;frame[i++]=f;frame[i++]=s;frame[i++]=(uint8_t)n;frame[i++]=(uint8_t)(n>>8);memcpy(&frame[i],p,n);i+=n;c=Protocol_Crc32(&frame[2],(uint16_t)(6+n));memcpy(&frame[i],&c,4);i+=4;tx_busy=1;HAL_UART_Transmit_IT(u,frame,i);tx_frames++;}
static void process(uint8_t t,const uint8_t*p,uint16_t n,uint8_t s){uint8_t a[3]={t,s,0};if(t==PROTO_GET_MEASUREMENTS){send(PROTO_MEASUREMENTS,0,s,(uint8_t*)&measurements,sizeof measurements);return;}if(t==PROTO_GET_CALIBRATION){send(PROTO_CALIBRATION_RESULT,0,s,(uint8_t*)&cal,sizeof cal);return;}if(t==PROTO_RESET_CALIBRATION){defaults();ack_code=save()?0:6;ack_seq=s;ack_pending=1;return;}if(t==PROTO_SET_CALIBRATION&&n>=9&&p[0]<15){memcpy(&cal.rec[p[0]],&p[1],9);ack_code=save()?0:6;ack_seq=s;ack_pending=1;return;}if(t==PROTO_SET_CONFIG&&n==6&&p[1]==1){uint32_t interval;memcpy(&interval,p+2,4);if(p[0]==0){send(0x41,0,s,(uint8_t*)&transmit_interval_ms,4);return;}if(p[0]!=1||interval<100||interval>60000){a[2]=2;send(PROTO_ERROR,0,s,a,3);return;}transmit_interval_ms=interval;send(PROTO_ACK,0,s,a,3);return;}if(t==PROTO_GET_STATUS){uint32_t z[5]={HAL_GetTick()/1000u,rx_frames,tx_frames,crc_errors,error_counter};send(PROTO_STATUS,0,s,(uint8_t*)z,sizeof z);return;}a[2]=2;send(PROTO_ERROR,0,s,a,3);}
static void feed_byte(uint8_t b){
 uint32_t now=HAL_GetTick();
 if(st!=0u && (now-rx_started)>100u){st=0u;pos=0u;len=0u;}
 if(st==0u && b==0xAAu)rx_started=now;
 if(st==0)st=b==0xAA?1:0;else if(st==1)st=b==0x55?2:0;else if(st==2)st=b==1?3:0;else if(st==3){type=b;st=4;}else if(st==4){flags=b;st=5;}else if(st==5){seq=b;st=6;}else if(st==6){lo=b;st=7;}else if(st==7){len=(uint16_t)lo|((uint16_t)b<<8);pos=0;st=(len==0u)?9u:((len<=PROTO_MAX_PAYLOAD)?8u:0u);if(st==0u)error_counter++;}else if(st==8){payload[pos++]=b;if(pos==len)st=9;}else if(st==9){rx_crc[0]=b;st=10;}else if(st==10){rx_crc[1]=b;st=11;}else if(st==11){rx_crc[2]=b;st=12;}else if(st==12){rx_crc[3]=b;uint8_t h[6]={1,type,flags,seq,(uint8_t)len,(uint8_t)(len>>8)};uint8_t all[6+PROTO_MAX_PAYLOAD];uint32_t got,want;memcpy(&got,rx_crc,4);memcpy(all,h,6);memcpy(&all[6],payload,len);want=Protocol_Crc32(all,(uint16_t)(6+len));if(got==want){rx_frames++;if(!cmd_pending){cmd_type=type;cmd_seq=seq;cmd_len=len;memcpy(cmd_payload,payload,len);cmd_pending=1;}}else crc_errors++;st=0;}
}
void HAL_UART_RxCpltCallback(UART_HandleTypeDef*h){if(h==u){feed_byte(rx);HAL_UART_Receive_IT(u,&rx,1);}}
void HAL_UART_ErrorCallback(UART_HandleTypeDef*h){if(h==u){error_counter++;st=0;pos=0;len=0;rx_started=HAL_GetTick();HAL_UART_Receive_IT(u,&rx,1);}}
void HAL_UART_TxCpltCallback(UART_HandleTypeDef*h){if(h==u)tx_busy=0;}
void Protocol_Init(UART_HandleTypeDef*h){u=h;st=0;tx_busy=0;load();HAL_UART_Receive_IT(u,&rx,1);}
void Protocol_Task(void){static uint32_t last;if(st!=0u && (HAL_GetTick()-rx_started)>100u){st=0u;pos=0u;len=0u;}if(cmd_pending){uint8_t t=cmd_type,s=cmd_seq;uint16_t n=cmd_len;uint8_t p[PROTO_MAX_PAYLOAD];memcpy(p,cmd_payload,n);cmd_pending=0;if(t==0x12u){static const uint8_t info[]="HeatPumpController 1.0.0 USART1";send(0x12u,0,s,info,sizeof(info)-1u);}else process(t,p,n,s);}if(!tx_busy&&q_pending){uint8_t t=q_type,f=q_flags,s=q_seq,p[PROTO_MAX_PAYLOAD];uint16_t n=q_len;memcpy(p,q_payload,n);q_pending=0;send(t,f,s,p,n);}if(ack_pending&&!tx_busy){uint8_t a[3]={PROTO_SET_CALIBRATION,ack_seq,ack_code};send(ack_code?PROTO_ERROR:PROTO_ACK,0,ack_seq,a,3);ack_pending=0;}if(HAL_GetTick()-last>=transmit_interval_ms){last=HAL_GetTick();memcpy(&measurements.reserved[0],&rx_frames,4);memcpy(&measurements.reserved[4],&crc_errors,4);send(PROTO_MEASUREMENTS,0,0,(uint8_t*)&measurements,sizeof measurements);}}
void Protocol_SetMeasurements(const ProtocolMeasurements*m){
 if(!m)return;
 memcpy(&measurements,m,sizeof measurements);
 for(uint8_t i=0;i<10;i++){
  if(measurements.valid_mask&(1u<<i)){
    measurements.temperature[i]=measurements.temperature[i]*(float)cal.rec[i].gain_ppm/1000000.0f+(float)cal.rec[i].offset/10.0f;
  }
 }
  measurements.flow_m3h=measurements.flow_m3h*(float)cal.rec[10].gain_ppm/1000000.0f+(float)cal.rec[10].offset/1000000.0f;
  measurements.voltage_v=measurements.voltage_v*(float)cal.rec[11].gain_ppm/1000000.0f+(float)cal.rec[11].offset/10.0f;
  measurements.current_a=measurements.current_a*(float)cal.rec[12].gain_ppm/1000000.0f+(float)cal.rec[12].offset/100.0f;
  measurements.power_kw=measurements.power_kw*(float)cal.rec[13].gain_ppm/1000000.0f+(float)cal.rec[13].offset/10000.0f;
  measurements.cop=measurements.cop*(float)cal.rec[14].gain_ppm/1000000.0f+(float)cal.rec[14].offset/100.0f;
}
void Protocol_Debug(uint8_t level,uint8_t module,uint16_t code,int32_t a,int32_t b){uint8_t p[12]={0};p[0]=level;p[1]=module;memcpy(&p[2],&code,2);memcpy(&p[4],&a,4);memcpy(&p[8],&b,4);send(PROTO_DEBUG_LOG,0,0,p,12);}


