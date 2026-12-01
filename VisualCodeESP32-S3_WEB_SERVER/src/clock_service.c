#include "clock_service.h"
#include <sys/time.h>
#include "esp_sntp.h"
#include "esp_log.h"
static void synchronized(struct timeval *tv) { ESP_LOGI("clock","Internet time synchronized, UTC=%lld",(long long)tv->tv_sec); }
void clock_start(void)
{
    static bool started;
    if(started) return;
    started=true;
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0,"pool.ntp.org");
#if CONFIG_LWIP_SNTP_MAX_SERVERS > 1
    esp_sntp_setservername(1,"time.cloudflare.com");
#endif
    esp_sntp_set_time_sync_notification_cb(synchronized);
    esp_sntp_init();
}
int64_t clock_epoch_ms(void)
{
    struct timeval tv; gettimeofday(&tv,NULL);
    return tv.tv_sec>=1760000000 ? (int64_t)tv.tv_sec*1000+tv.tv_usec/1000 : 0;
}
