#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_http_server.h"
#include "device_access.h"
#include "esp_log.h"

#ifndef CONFIG_ESP_WIFI_SSID
#define CONFIG_ESP_WIFI_SSID "TP-LINK_B524_EXT"
#endif
#ifndef CONFIG_ESP_WIFI_PASSWORD
#define CONFIG_ESP_WIFI_PASSWORD "51820459"
#endif
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "telemetry.h"
#include "storage.h"
#include "history.h"
#include "clock_service.h"
#include "calibration.h"
#include "dashboard_config.h"
#include "stream_config.h"
#include "flow_config.h"
#include "boot_guard.h"
extern const uint8_t _binary_dashboard_js_start[],_binary_dashboard_js_end[];
static esp_err_t send_blob(httpd_req_t *req,const uint8_t *start,const uint8_t *end){size_t len=(size_t)(end-start-1);return httpd_resp_send(req,(const char*)start,len);}
static esp_err_t dashboard_script(httpd_req_t *req){httpd_resp_set_type(req,"application/javascript");httpd_resp_set_hdr(req,"Cache-Control","public, max-age=86400");return send_blob(req,_binary_dashboard_js_start,_binary_dashboard_js_end);}
#include "restart.h"
#include "ota_update.h"
#include "uart_transport.h"
#include "stm32_flash.h"
#include "stm32_pins.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include <stdatomic.h>

static const char *TAG = "webserver";
#define SETUP_LED_GPIO GPIO_NUM_48
#define BOOT_BUTTON_GPIO GPIO_NUM_0
static volatile bool wifi_setup_mode;
static volatile bool wifi_scanning;
static volatile bool wifi_restart_pending;
static rmt_channel_handle_t setup_led_channel;
static rmt_encoder_handle_t setup_led_encoder;
static SemaphoreHandle_t setup_led_lock;

static char wifi_ssid[33] = CONFIG_ESP_WIFI_SSID;
static char wifi_password[65] = CONFIG_ESP_WIFI_PASSWORD;
static char wifi_saved_ssid[33] = "";

static void setup_led_set(uint8_t red, uint8_t green, uint8_t blue)
{
    if (!setup_led_encoder) return;
    if (setup_led_lock) xSemaphoreTake(setup_led_lock, portMAX_DELAY);
    uint8_t grb[3] = { green, red, blue };
    rmt_transmit_config_t tx = { .loop_count = 0 };
    /* The LED is only a status indicator. Do not block the Wi-Fi/server tasks
       waiting for a peripheral that may be absent or electrically different. */
    rmt_transmit(setup_led_channel, setup_led_encoder, grb, sizeof(grb), &tx);
    if (setup_led_lock) xSemaphoreGive(setup_led_lock);
}

static void setup_mode_start(void)
{
    wifi_setup_mode = true;
    setup_led_set(0, 32, 0);
    wifi_config_t ap = {0};
    snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "Heat Pump WiFi");
    /* WPA2 requires at least 8 characters; 1304 is the requested base code. */
    snprintf((char *)ap.ap.password, sizeof(ap.ap.password), "13040000");
    ap.ap.ssid_len = strlen((char *)ap.ap.ssid);
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.max_connection = 2;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_LOGW(TAG, "Wi-Fi setup mode active: connect to Heat Pump WiFi, password 13040000, open http://192.168.4.1/");
}

static void boot_button_task(void *arg)
{
    bool pressed = false;
    TickType_t started = 0;
    for (;;) {
        bool down = gpio_get_level(BOOT_BUTTON_GPIO) == 0;
        if (down && !pressed) { pressed = true; started = xTaskGetTickCount(); }
        if (!down) pressed = false;
        if (pressed && !wifi_setup_mode && (xTaskGetTickCount() - started) >= pdMS_TO_TICKS(2000)) setup_mode_start();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void led_heartbeat_task(void *arg)
{
    bool state = false;
    for (;;) {
        if (wifi_setup_mode) {
            /* Setup mode: fast visible heartbeat, 4 flashes per second. */
            setup_led_set(0, 32, 0);
            vTaskDelay(pdMS_TO_TICKS(125));
            setup_led_set(0, 0, 0);
            vTaskDelay(pdMS_TO_TICKS(125));
            continue;
        } else {
            state = !state;
            setup_led_set(0, state ? 16 : 0, 0);
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

static void load_wifi_from_sd(void)
{
    nvs_handle_t nv = 0;
    if (nvs_open("wifi", NVS_READONLY, &nv) == ESP_OK) {
        size_t n = sizeof(wifi_ssid);
        if (nvs_get_str(nv, "ssid", wifi_ssid, &n) == ESP_OK) {
            strncpy(wifi_saved_ssid, wifi_ssid, sizeof(wifi_saved_ssid) - 1);
            n = sizeof(wifi_password); (void)nvs_get_str(nv, "password", wifi_password, &n);
            nvs_close(nv);
            ESP_LOGI(TAG, "Wi-Fi configuration loaded from NVS: SSID=%s", wifi_ssid);
            return;
        }
        nvs_close(nv);
    }
    FILE *f = fopen("/sdcard/heatpump/wifi.conf", "r");
    if (!f) {
        f = fopen("/sdcard/heatpump/wifi.conf", "w");
        if (f) {
            fprintf(f, "SSID=%s\nPASSWORD=%s\n", wifi_ssid, wifi_password);
            fclose(f);
            ESP_LOGI(TAG, "Wi-Fi configuration saved to SD");
        }
        return;
    }
    char line[96];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "SSID=", 5) == 0) {
            line[strcspn(line, "\r\n")] = 0;
            strncpy(wifi_ssid, line + 5, sizeof(wifi_ssid) - 1);
            wifi_ssid[sizeof(wifi_ssid) - 1] = '\0';
        } else if (strncmp(line, "PASSWORD=", 9) == 0) {
            line[strcspn(line, "\r\n")] = 0;
            strncpy(wifi_password, line + 9, sizeof(wifi_password) - 1);
            wifi_password[sizeof(wifi_password) - 1] = '\0';
        }
    }
    fclose(f);
    ESP_LOGI(TAG, "Wi-Fi configuration loaded from SD: SSID=%s", wifi_ssid);
}
static httpd_handle_t server;
static int led_state;

extern const uint8_t _binary_index_html_start[];
extern const uint8_t _binary_index_html_end[];
extern const uint8_t _binary_manifest_json_start[];
extern const uint8_t _binary_manifest_json_end[];
extern const uint8_t _binary_settings_html_start[];
extern const uint8_t _binary_settings_html_end[];
extern const uint8_t _binary_sd_html_start[];
extern const uint8_t _binary_sd_html_end[];
/*
static const char wifi_setup_html[] __attribute__((unused)) =
    "<!doctype html><html lang='uk'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>HeatPump · Wi-Fi</title><style>*{box-sizing:border-box}body{margin:0;min-height:100vh;font:15px system-ui,-apple-system,sans-serif;color:#eaf4f7;background:radial-gradient(circle at 20% 0,#16465a 0,#09151f 44%,#061018 100%);padding:24px 14px}.shell{max-width:560px;margin:auto}.brand{display:flex;gap:12px;align-items:center;margin:10px 4px 22px}.logo{width:46px;height:46px;border-radius:14px;background:linear-gradient(135deg,#55e1bd,#2687a0);display:grid;place-items:center;font-size:24px;box-shadow:0 8px 24px #20a58d44}.brand b{font-size:17px}.brand small{display:block;color:#91afbb;margin-top:3px}.card{background:#102330dd;border:1px solid #31536599;border-radius:24px;padding:24px;box-shadow:0 24px 70px #0008;backdrop-filter:blur(16px)}h1{margin:0;font-size:28px;letter-spacing:-.5px}p{color:#9db7c2;line-height:1.55}.intro{margin:8px 0 22px}.toolbar{display:flex;align-items:center;justify-content:space-between;margin:0 0 9px}.label{font-weight:700}.scanbtn{width:auto!important;margin:0!important;padding:8px 12px!important;background:#193d4d!important;color:#91ead4;border:1px solid #397286!important;font-size:13px!important}.networks{display:grid;gap:8px;max-height:260px;overflow:auto;padding-right:3px}.network{display:flex;align-items:center;gap:12px;padding:13px 14px;border:1px solid #284555;background:#0c1b27;border-radius:14px;cursor:pointer;transition:.15s}.network:hover,.network.selected{border-color:#58dcbf;background:#123342;transform:translateY(-1px)}.wifi{font-size:21px;color:#62e2c1}.nname{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;font-weight:650}.rssi{font-size:12px;color:#91adba;min-width:63px;text-align:right}.bar{height:5px;width:42px;background:#254451;border-radius:9px;overflow:hidden;margin-top:5px}.bar i{display:block;height:100%;background:#5bdfc2;border-radius:9px}.empty{padding:22px;text-align:center;border:1px dashed #385968;border-radius:14px;color:#91adba}.field{display:block;margin-top:20px;color:#a9c1c9;font-size:13px;font-weight:600}.field input{display:block;width:100%;margin-top:7px;padding:13px 14px;border:1px solid #365767;border-radius:11px;background:#091923;color:#f3fbff;font:inherit;outline:0}.field input:focus{border-color:#5bdcc0;box-shadow:0 0 0 3px #5bdcc022}.save{width:100%;margin-top:20px;padding:14px;border:0;border-radius:12px;background:linear-gradient(100deg,#55dfbd,#42b8d1);color:#06251f;font-weight:800;font-size:15px;cursor:pointer}.save:disabled{opacity:.55}.status{min-height:22px;margin:15px 0 0;text-align:center;font-size:13px;color:#82d9c3}@media(max-width:420px){.card{padding:18px}h1{font-size:24px}}</style></head>"
    "<body><main class='shell'><div class='brand'><div class='logo'>⚡</div><div><b>HeatPump Control</b><small>Підключення контролера</small></div></div><section class='card'><h1>Налаштування Wi-Fi</h1><p class='intro'>Оберіть мережу зі списку та введіть її пароль. Дані збережуться на SD-карті без шифрування.</p><div class='toolbar'><span class='label'>Доступні мережі</span><button type='button' class='scanbtn' onclick='scan()'>↻ Оновити</button></div><div id='nets' class='networks'><div class='empty'>Сканування мереж...</div></div><form method='post' action='/api/wifi-config' onsubmit='save.disabled=true;status.textContent=\'Збереження...\''><input id='ssid' name='ssid' type='hidden' required><label class='field'>Пароль мережі<input name='password' type='password' maxlength='64' placeholder='Введіть пароль Wi-Fi' autocomplete='off'></label><button id='save' class='save'>Зберегти та підключити</button></form><div id='status' class='status'></div></section></main><script>async function scan(){let n=document.getElementById(\'nets\'),st=document.getElementById(\'status\');n.innerHTML=\'<div class="empty">Пошук мереж...</div>\';st.textContent=\'\';try{let r=await fetch(\'/api/wifi-scan\',{cache:\'no-store\'}),a=await r.json();n.innerHTML=\'\';if(!a.length){n.innerHTML=\'<div class="empty">Мережі не знайдені</div>\';return}a.forEach((x,i)=>{let q=Math.max(8,Math.min(100,2*(x.rssi+100))),d=document.createElement(\'div\');d.className=\'network\'+(i?\'\':\' selected\');d.innerHTML=\'<span class="wifi">⌁</span><span class="nname">\'+x.ssid+\'</span><span class="rssi">\'+x.rssi+\' dBm<div class="bar"><i style="width:\'+q+\'%"></i></div></span>\';d.onclick=()=>{document.querySelectorAll(\'.network\').forEach(e=>e.classList.remove(\'selected\'));d.classList.add(\'selected\');document.getElementById(\'ssid\').value=x.ssid};n.appendChild(d);if(!i)document.getElementById(\'ssid\').value=x.ssid});st.textContent=\'Знайдено мереж: \'+a.length}catch(e){n.innerHTML=\'<div class="empty">Помилка сканування</div>\';st.textContent=\'Спробуйте оновити список\'}}scan();</script></body></html>";

*/
static const char wifi_setup_html[] __attribute__((unused)) =
    "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width'><title>HeatPump Wi-Fi</title>"
    "<style>body{margin:0;padding:22px 14px;background:linear-gradient(135deg,#07131d,#12384a);color:#eaf6f7;font:15px system-ui}.card{max-width:560px;margin:auto;background:#102631ee;border:1px solid #4b7480;border-radius:24px;padding:25px;box-shadow:0 22px 60px #0008}h1{margin:0;font-size:28px}p{color:#a9c1c9;line-height:1.5}.toolbar{display:flex;justify-content:space-between;align-items:center;margin-top:24px}.scan{background:#214c5b;color:#8cebd3;border:1px solid #4e8992;border-radius:9px;padding:9px}.net{display:flex;align-items:center;gap:12px;padding:13px;margin-top:8px;background:#0b1a25;border:1px solid #294856;border-radius:13px;cursor:pointer}.net.sel{border-color:#5de0c0;background:#143a46}.name{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;font-weight:700}.sig{font-size:12px;color:#9cb6bd;text-align:right}.bar{height:5px;width:55px;background:#294651;border-radius:5px;margin-top:4px}.bar i{display:block;height:100%;background:#5de0c0;border-radius:5px}input,.save{width:100%;padding:13px;margin-top:8px;box-sizing:border-box;border-radius:10px;font:inherit}input{background:#081720;color:white;border:1px solid #416371}.save{border:0;background:linear-gradient(100deg,#5ce0bf,#46bfd3);font-weight:800;cursor:pointer}.status{text-align:center;color:#83ddc4;min-height:20px;margin-top:14px}</style></head>"
    "<body><section class='card'><h1>Налаштування Wi-Fi</h1><p>Оберіть мережу зі списку. Рівень сигналу показано в dBm.</p><div class='toolbar'><b>Знайдені мережі</b><button class='scan' type='button' onclick='scan()'>↻ Оновити</button></div><div id='list'>Сканування...</div><form method='post' action='/api/wifi-config' onsubmit='document.getElementById(\'save\').disabled=true'><input id='ssid' name='ssid' type='hidden' required><input name='password' type='password' maxlength='64' placeholder='Пароль Wi-Fi'><button id='save' class='save'>Зберегти та підключити</button></form><div id='status' class='status'></div></section><script>async function scan(){let l=document.getElementById(\'list\');l.textContent=\'Сканування...\';try{let a=await (await fetch(\'/api/wifi-scan\')).json();l.innerHTML=\'\';a.forEach((x,i)=>{let d=document.createElement(\'div\');d.className=\'net\'+(i?\'\':\' sel\');let q=Math.max(8,Math.min(100,2*(x.rssi+100)));d.innerHTML=\'<span>◉</span><span class=name>\'+x.ssid+\'</span><span class=sig>\'+x.rssi+\' dBm<div class=bar><i style=width:\'+q+\'%></i></div></span>\';d.onclick=()=>{document.querySelectorAll(\'.net\').forEach(e=>e.classList.remove(\'sel\'));d.classList.add(\'sel\');document.getElementById(\'ssid\').value=x.ssid};l.appendChild(d);if(!i)document.getElementById(\'ssid\').value=x.ssid});document.getElementById(\'status\').textContent=\'Знайдено мереж: \'+a.length}catch(e){l.textContent=\'Помилка сканування\'}}scan();</script></body></html>";

static const char wifi_setup_html_normal[] =
    "<!doctype html><meta charset='utf-8'><meta name='viewport' content='width=device-width'><title>HeatPump Wi-Fi</title>"
    "<style>body{font:16px system-ui;background:#07151f;color:#eef;padding:18px}.card{max-width:560px;margin:auto;background:#102b3a;padding:22px;border-radius:18px}button,input{font:inherit;border-radius:9px;padding:12px;margin-top:10px}button{background:#1d5668;color:#fff;border:1px solid #69e0c3;cursor:pointer}button:active{background:#62e0bd;color:#06251e;transform:scale(.97)}button:disabled{opacity:.55}.save{width:100%;background:#44c9a8;color:#06251e;font-weight:700}.net{padding:12px;margin:7px 0;border:1px solid #376071;border-radius:9px;cursor:pointer}.net.sel{border-color:#62e0bd;background:#174454}.row{display:flex;gap:8px;align-items:center}.row input{flex:1}.status{min-height:24px;color:#8de7ca;margin-top:12px}</style>"
    "<section class=card><h1>Налаштування Wi‑Fi</h1><p>Точка: <b>Heat Pump WiFi</b> · адреса: <b>192.168.4.1</b></p>"
    "<p>Збережена мережа: <b id=saved>завантаження...</b></p><button type=button onclick=scan()>Оновити список мереж</button><div id=list>Натисніть «Оновити список мереж»</div>"
    "<form method=post action=/api/wifi-config onsubmit=submitForm(event)><input id=ssid name=ssid placeholder='SSID мережі' required maxlength=32><div class=row><input id=pw name=password type=password placeholder='Пароль Wi‑Fi' maxlength=64><button type=button onclick=togglePw()>Показати</button></div><button id=save class=save type=submit>ЗБЕРЕГТИ І ПІДКЛЮЧИТИ</button></form><div id=status class=status></div></section>"
    "<script>async function init(){status.textContent='Крок 1/4: читаю збережену мережу...';try{let x=await(await fetch('/api/wifi-saved')).json();saved.textContent=x.ssid;status.textContent='Крок 2/4: виберіть мережу або введіть SSID'}catch(e){saved.textContent='не прочитано';status.textContent='Готово до налаштування'}}function togglePw(){pw.type=pw.type==='password'?'text':'password';event.target.textContent=pw.type==='password'?'Показати':'Сховати'}async function scan(){status.textContent='Крок 1/4: сканую Wi-Fi мережі...';try{let a=await(await fetch('/api/wifi-scan',{cache:'no-store'})).json();list.innerHTML='';a.forEach(x=>{let d=document.createElement('div');d.className='net';d.textContent=x.ssid+' ('+x.rssi+' dBm)';d.onclick=()=>{document.querySelectorAll('.net').forEach(n=>n.classList.remove('sel'));d.classList.add('sel');ssid.value=x.ssid;status.textContent='Крок 2/4: вибрано '+x.ssid};list.appendChild(d)});status.textContent='Крок 2/4: виберіть мережу і введіть пароль'}catch(e){status.textContent='Крок 1 ПОМИЛКА: '+e}}async function submitForm(e){e.preventDefault();if(!ssid.value){status.textContent='ПОМИЛКА: спочатку виберіть або введіть SSID';return}save.disabled=true;status.textContent='Крок 3/4: передаю SSID і пароль...';try{let r=await fetch('/api/wifi-config',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(new FormData(e.target))});let t=await r.text();if(!r.ok)throw Error(t);status.textContent='Крок 4/4: збережено у памʼять ESP32. Перезапуск через 2 секунди...';}catch(x){status.textContent='ПОМИЛКА ЗБЕРЕЖЕННЯ: '+x;save.disabled=false}}init();scan();</script>";

static esp_err_t wifi_scan_get(httpd_req_t *req)
{
    if (!wifi_setup_mode) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Wi-Fi setup mode is not active");
    wifi_scanning = true;
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(150));
    wifi_scan_config_t scan = { .show_hidden = true, .scan_type = WIFI_SCAN_TYPE_ACTIVE };
    esp_err_t err = esp_wifi_scan_start(&scan, true);
    if (err != ESP_OK) { wifi_scanning = false; return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Wi-Fi scan failed"); }
    uint16_t count = 0;
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_num(&count));
    if (count > 40) count = 40;
    wifi_ap_record_t *records = calloc(count ? count : 1, sizeof(*records));
    if (!records) { wifi_scanning = false; return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory"); }
    uint16_t actual = count;
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&actual, records));
    char *json = calloc(1, 4096);
    if (!json) { free(records); wifi_scanning = false; return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory"); }
    size_t used = 0;
    json[used++] = '[';
    for (uint16_t i = 0; i < actual && used + 100 < 4096; ++i) {
        if (!records[i].ssid[0]) continue;
        if (used > 1) json[used++] = ',';
        used += snprintf(json + used, 4096 - used, "{\"ssid\":\"");
        for (char *p = (char *)records[i].ssid; *p && used + 8 < 4096; ++p) {
            if (*p == '\\' || *p == '"') json[used++] = '\\';
            json[used++] = *p;
        }
        used += snprintf(json + used, 4096 - used, "\",\"rssi\":%d}", records[i].rssi);
    }
    json[used++] = ']'; json[used] = '\0';
    free(records);
    wifi_scanning = false;
    httpd_resp_set_type(req, "application/json");
    esp_err_t result = httpd_resp_sendstr(req, json);
    free(json);
    return result;
}

static void form_value(const char *body, const char *key, char *out, size_t size)
{
    out[0] = '\0';
    const char *p = strstr(body, key);
    if (!p || (p != body && p[-1] != '&')) return;
    p += strlen(key);
    if (*p != '=') return;
    p++;
    size_t n = 0;
    while (*p && *p != '&' && n + 1 < size) {
        char c = *p++;
        if (c == '+') c = ' ';
        else if (c == '%' && p[0] && p[1]) {
            unsigned value;
            if (sscanf(p, "%2x", &value) == 1) { c = (char)value; p += 2; }
        }
        out[n++] = c;
    }
    out[n] = '\0';
}

static esp_err_t wifi_saved_get(httpd_req_t *req)
{
    char out[96];
    snprintf(out, sizeof(out), "{\"ssid\":\"%s\"}", wifi_saved_ssid[0] ? wifi_saved_ssid : "немає");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, out);
}

static esp_err_t wifi_setup_post(httpd_req_t *req)
{
    if (!wifi_setup_mode) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Wi-Fi setup mode is not active");
    if (req->content_len <= 0 || req->content_len > 256)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid form");
    char body[257], ssid[33], password[65];
    int n = httpd_req_recv(req, body, req->content_len);
    if (n <= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Cannot read form");
    body[n] = '\0';
    form_value(body, "ssid", ssid, sizeof(ssid));
    form_value(body, "password", password, sizeof(password));
    if (!ssid[0] || strlen(ssid) > 32 || strlen(password) > 64)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "SSID or password is invalid");

    nvs_handle_t nv;
    if (nvs_open("wifi", NVS_READWRITE, &nv) != ESP_OK ||
        nvs_set_str(nv, "ssid", ssid) != ESP_OK ||
        nvs_set_str(nv, "password", password) != ESP_OK ||
        nvs_commit(nv) != ESP_OK) {
        if (nv) nvs_close(nv);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Не вдалося зберегти Wi-Fi у NVS");
    }
    nvs_close(nv);
    FILE *f = fopen("/sdcard/heatpump/wifi.conf", "w");
    if (f) { fprintf(f, "SSID=%s\nPASSWORD=%s\n", ssid, password); fclose(f); }
    strncpy(wifi_saved_ssid, ssid, sizeof(wifi_saved_ssid) - 1);
    strncpy(wifi_ssid, ssid, sizeof(wifi_ssid) - 1);
    wifi_ssid[sizeof(wifi_ssid) - 1] = '\0';
    strncpy(wifi_password, password, sizeof(wifi_password) - 1);
    wifi_password[sizeof(wifi_password) - 1] = '\0';
    ESP_LOGI(TAG, "Wi-Fi credentials saved to SD for SSID=%s; rebooting", wifi_ssid);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr(req, "{\"ok\":true,\"message\":\"Wi-Fi збережено. Перезапуск через 2 секунди\"}");
    wifi_restart_pending = true;
    return ESP_OK;
}

static void wifi_restart_task(void *arg)
{
    for (;;) {
        if (wifi_restart_pending) {
            wifi_restart_pending = false;
            vTaskDelay(pdMS_TO_TICKS(2200));
            esp_restart();
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Connecting to Wi-Fi...");
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *event = data;
        ESP_LOGW(TAG, "Wi-Fi disconnected (reason=%u); reconnecting...", event->reason);
        if (!wifi_scanning) esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Connected. Open http://" IPSTR "/", IP2STR(&event->ip_info.ip));
        clock_start();
        ESP_LOGI(TAG, "Netmask: " IPSTR ", gateway: " IPSTR,
                 IP2STR(&event->ip_info.netmask), IP2STR(&event->ip_info.gw));
    }
}

static void wifi_init(void)
{
    rmt_tx_channel_config_t led_channel = {
        .gpio_num = SETUP_LED_GPIO,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10000000,
        .mem_block_symbols = 64,
        .trans_queue_depth = 2,
    };
    ESP_ERROR_CHECK(rmt_new_tx_channel(&led_channel, &setup_led_channel));
    rmt_bytes_encoder_config_t led_encoder = {
        .bit0 = { .duration0 = 3, .level0 = 1, .duration1 = 9, .level1 = 0 },
        .bit1 = { .duration0 = 8, .level0 = 1, .duration1 = 4, .level1 = 0 },
        .flags.msb_first = 1,
    };
    ESP_ERROR_CHECK(rmt_new_bytes_encoder(&led_encoder, &setup_led_encoder));
    ESP_ERROR_CHECK(rmt_enable(setup_led_channel));
    setup_led_lock = xSemaphoreCreateMutex();
    setup_led_set(0, 0, 0);
    gpio_config_t boot = {.pin_bit_mask = 1ULL << BOOT_BUTTON_GPIO, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&boot));
    xTaskCreate(boot_button_task, "boot_setup", 2048, NULL, 5, NULL);
    xTaskCreate(led_heartbeat_task, "led_heartbeat", 2048, NULL, 2, NULL);
    xTaskCreate(wifi_restart_task, "wifi_restart", 2048, NULL, 3, NULL);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *sta_netif = esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(esp_netif_set_hostname(sta_netif, "Heat-Pump-WiFi"));
    esp_netif_create_default_wifi_ap();

    /* Use DHCP: a fixed address caused a collision with another device on
       192.168.0.21. The assigned address is printed in the serial log. */

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL));

    wifi_config_t wifi_config = { 0 };
    strncpy((char *)wifi_config.sta.ssid, wifi_ssid, sizeof(wifi_config.sta.ssid) - 1);
    strncpy((char *)wifi_config.sta.password, wifi_password, sizeof(wifi_config.sta.password) - 1);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_OPEN;

    if (wifi_ssid[0] == '\0') {
        /* Без збереженої мережі завжди піднімаємо локальну точку налаштування. */
        setup_mode_start();
    } else {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    }
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
}

static esp_err_t index_get_handler(httpd_req_t *req)
{
    ESP_LOGI(TAG, "HTTP GET /");
    if (wifi_setup_mode) {
        httpd_resp_set_type(req, "text/html; charset=utf-8");
        return httpd_resp_sendstr(req, wifi_setup_html_normal);
    }
    const size_t len = (size_t)(_binary_index_html_end - _binary_index_html_start);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return send_blob(req,_binary_index_html_start,_binary_index_html_end);
}

static esp_err_t manifest_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/manifest+json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return send_blob(req, _binary_manifest_json_start, _binary_manifest_json_end);
}

static esp_err_t status_get_handler(httpd_req_t *req)
{
    char body[64];
    snprintf(body, sizeof(body), "{\"led\":%s}", led_state ? "true" : "false");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

static esp_err_t led_post_handler(httpd_req_t *req)
{
    char body[32] = {0};
    if (req->content_len <= 0 || req->content_len >= (int)sizeof(body)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request body");
        return ESP_FAIL;
    }
    int received = httpd_req_recv(req, body, req->content_len);
    if (received <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Could not read request body");
        return ESP_FAIL;
    }
    body[received] = '\0';
    if (strstr(body, "true") != NULL || strstr(body, "1") != NULL) {
        led_state = 1;
    } else if (strstr(body, "false") != NULL || strstr(body, "0") != NULL) {
        led_state = 0;
    } else {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expected {\"on\":true} or {\"on\":false}");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Web UI LED state: %s (logical only; GPIO not configured)", led_state ? "ON" : "OFF");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, led_state ? "{\"led\":true}" : "{\"led\":false}");
}

static esp_err_t settings_get(httpd_req_t *req)
{
    httpd_resp_set_type(req,"text/html; charset=utf-8");
    httpd_resp_set_hdr(req,"Cache-Control","no-store");
    return httpd_resp_send(req,(const char *)_binary_settings_html_start,
                           (size_t)(_binary_settings_html_end - _binary_settings_html_start));
}
static esp_err_t sd_get(httpd_req_t *req)
{
    httpd_resp_set_type(req,"text/html; charset=utf-8");
    httpd_resp_set_hdr(req,"Cache-Control","no-store");
    return httpd_resp_send(req,(const char *)_binary_sd_html_start,
                           (size_t)(_binary_sd_html_end - _binary_sd_html_start));
}
static atomic_bool restart_pending;
static const esp_partition_t *restart_target;
static bool restart_rollback;
static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(500));
    bool flushed=telemetry_pause(3000)&&storage_prepare_restart(5000);
    if(flushed||restart_rollback){
        ESP_LOGI(TAG,"Restart requested; archive synchronized=%d, rollback=%d",flushed,restart_rollback);
        vTaskDelay(pdMS_TO_TICKS(200));
        if(restart_rollback){
            esp_err_t err=esp_ota_mark_app_invalid_rollback_and_reboot();
            ESP_LOGE(TAG,"Rollback failed: %s",esp_err_to_name(err));
        }else if(!restart_target||esp_ota_set_boot_partition(restart_target)==ESP_OK){
            esp_restart();
        }
    }
    ESP_LOGE(TAG,"Restart cancelled: archive could not be synchronized");
    telemetry_resume();atomic_store(&restart_pending,false);vTaskDelete(NULL);
}
esp_err_t app_schedule_restart(const esp_partition_t *target,bool rollback)
{
    if(atomic_exchange(&restart_pending,true))return ESP_ERR_INVALID_STATE;
    restart_target=target;restart_rollback=rollback;
    if(xTaskCreate(restart_task,"safe_restart",4096,NULL,4,NULL)!=pdPASS){atomic_store(&restart_pending,false);return ESP_ERR_NO_MEM;}
    return ESP_OK;
}
bool app_restart_pending(void){return atomic_load(&restart_pending);}
static esp_err_t restart_post(httpd_req_t *req)
{
    char type[64],origin[160],host[128],expected[160];
    if(httpd_req_get_hdr_value_str(req,"Content-Type",type,sizeof(type))!=ESP_OK||strncmp(type,"application/json",16))return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"application/json required");
    if(httpd_req_get_hdr_value_len(req,"Origin")){
        if(httpd_req_get_hdr_value_str(req,"Origin",origin,sizeof(origin))!=ESP_OK||httpd_req_get_hdr_value_str(req,"Host",host,sizeof(host))!=ESP_OK)return httpd_resp_send_err(req,HTTPD_403_FORBIDDEN,"Invalid origin");
        snprintf(expected,sizeof(expected),"http://%s",host);
        if(strcmp(origin,expected))return httpd_resp_send_err(req,HTTPD_403_FORBIDDEN,"Cross-origin write rejected");
    }
    if(req->content_len!=2)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Expected empty JSON object");
    char body[2];int n=0;
    while(n<2){int received=httpd_req_recv(req,body+n,2-n);if(received<=0)return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Incomplete body");n+=received;}
    if(memcmp(body,"{}",2))return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Expected empty JSON object");
    if(app_restart_pending()){httpd_resp_set_status(req,"409 Conflict");return httpd_resp_sendstr(req,"Restart already pending");}
    if(app_schedule_restart(NULL,false)!=ESP_OK)return httpd_resp_send_err(req,HTTPD_500_INTERNAL_SERVER_ERROR,"Cannot start restart task");
    char json[160];snprintf(json,sizeof(json),"{\"restarting\":true,\"before_boot_id\":%lu,\"before_restart_uptime_ms\":%lld}",(unsigned long)telemetry_boot_id(),(long long)(esp_timer_get_time()/1000));
    httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");
    return httpd_resp_sendstr(req,json);
}
static void start_webserver(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 40;
    config.max_open_sockets = 12;
    config.stack_size = 8192;
    config.lru_purge_enable = true;
    config.send_wait_timeout = 30;
    config.recv_wait_timeout = 5;
    ESP_ERROR_CHECK(httpd_start(&server, &config));
    device_access_start();

    const httpd_uri_t index_uri = { .uri = "/", .method = HTTP_GET, .handler = index_get_handler };
    const httpd_uri_t manifest_uri = { .uri = "/manifest.json", .method = HTTP_GET, .handler = manifest_get_handler };
    const httpd_uri_t status_uri = { .uri = "/api/status", .method = HTTP_GET, .handler = status_get_handler };
    const httpd_uri_t led_uri = { .uri = "/api/led", .method = HTTP_POST, .handler = led_post_handler };
    const httpd_uri_t wifi_setup_uri = { .uri = "/api/wifi-config", .method = HTTP_POST, .handler = wifi_setup_post };
    const httpd_uri_t wifi_scan_uri = { .uri = "/api/wifi-scan", .method = HTTP_GET, .handler = wifi_scan_get };
    const httpd_uri_t wifi_saved_uri = { .uri = "/api/wifi-saved", .method = HTTP_GET, .handler = wifi_saved_get };
    const httpd_uri_t stm32_flash_uri = { .uri = "/api/stm32/flash", .method = HTTP_POST, .handler = stm32_flash_post };
    const httpd_uri_t stm32_progress_uri = { .uri = "/api/stm32/progress", .method = HTTP_GET, .handler = stm32_progress_get };
    const httpd_uri_t boot1_uri = { .uri = "/api/stm32/boot1", .method = HTTP_GET, .handler = stm32_gpio_boot1_get };
    const httpd_uri_t boot0_uri = { .uri = "/api/stm32/boot0", .method = HTTP_GET, .handler = stm32_gpio_boot0_get };
    const httpd_uri_t reset_uri = { .uri = "/api/stm32/reset", .method = HTTP_GET, .handler = stm32_gpio_reset_get };
    const httpd_uri_t boot_toggle_uri = { .uri = "/api/stm32/boot-toggle", .method = HTTP_GET, .handler = stm32_gpio_boot_toggle_get };
    const httpd_uri_t reset_toggle_uri = { .uri = "/api/stm32/reset-toggle", .method = HTTP_GET, .handler = stm32_gpio_reset_toggle_get };
    const httpd_uri_t telemetry_uri = { .uri = "/api/telemetry", .method = HTTP_GET, .handler = telemetry_get };
    const httpd_uri_t flow_get_uri = { .uri = "/api/flow", .method = HTTP_GET, .handler = flow_get };
    const httpd_uri_t flow_post_uri = { .uri = "/api/flow", .method = HTTP_POST, .handler = flow_post };
    const httpd_uri_t storage_uri = { .uri = "/api/storage", .method = HTTP_GET, .handler = storage_status };
    const httpd_uri_t history_uri = { .uri = "/api/history", .method = HTTP_GET, .handler = history_get };
    const httpd_uri_t settings_uri = { .uri = "/settings", .method = HTTP_GET, .handler = settings_get };
    const httpd_uri_t cal_get = { .uri = "/api/calibration", .method = HTTP_GET, .handler = calibration_get };
    const httpd_uri_t cal_post = { .uri = "/api/calibration", .method = HTTP_POST, .handler = calibration_post };
    const httpd_uri_t restart_uri = { .uri = "/api/restart", .method = HTTP_POST, .handler = restart_post };
    ESP_ERROR_CHECK(device_access_register(server,&restart_uri));
    const httpd_uri_t ota_get = {.uri="/api/ota/status",.method=HTTP_GET,.handler=ota_status};
    const httpd_uri_t ota_upload_uri = {.uri="/api/ota/upload",.method=HTTP_POST,.handler=ota_upload};
    const httpd_uri_t ota_confirm_uri = {.uri="/api/ota/confirm",.method=HTTP_POST,.handler=ota_confirm};
     const httpd_uri_t ota_recovery = {.uri="/api/ota/recovery",.method=HTTP_POST,.handler=ota_enter_recovery};
    ESP_ERROR_CHECK(device_access_register(server,&ota_get));
     ESP_ERROR_CHECK(device_access_register(server,&ota_recovery));
     ESP_ERROR_CHECK(device_access_register(server,&ota_upload_uri));
     ESP_ERROR_CHECK(device_access_register(server,&ota_confirm_uri));
    ESP_ERROR_CHECK(device_access_register(server,&settings_uri));
    const httpd_uri_t dashboard_get={.uri="/api/dashboard",.method=HTTP_GET,.handler=dashboard_config_get};
    const httpd_uri_t dashboard_post={.uri="/api/dashboard",.method=HTTP_POST,.handler=dashboard_config_post};
    const httpd_uri_t dashboard_js={.uri="/dashboard.js",.method=HTTP_GET,.handler=dashboard_script};
    ESP_ERROR_CHECK(device_access_register(server,&dashboard_get));
    ESP_ERROR_CHECK(device_access_register(server,&dashboard_post));
    ESP_ERROR_CHECK(device_access_register(server,&dashboard_js));
    const httpd_uri_t stream_read={.uri="/api/stream",.method=HTTP_GET,.handler=stream_get};
    const httpd_uri_t stream_write={.uri="/api/stream",.method=HTTP_POST,.handler=stream_post};
    ESP_ERROR_CHECK(device_access_register(server,&stream_read));
    ESP_ERROR_CHECK(device_access_register(server,&stream_write));
    ESP_ERROR_CHECK(device_access_register(server,&flow_get_uri));
    ESP_ERROR_CHECK(device_access_register(server,&flow_post_uri));
    ESP_ERROR_CHECK(device_access_register(server,&cal_get));
    ESP_ERROR_CHECK(device_access_register(server,&cal_post));
    ESP_ERROR_CHECK(device_access_register(server, &history_uri));
    ESP_ERROR_CHECK(device_access_register(server, &storage_uri));
    ESP_ERROR_CHECK(device_access_register(server, &telemetry_uri));
    ESP_ERROR_CHECK(device_access_register(server, &index_uri));
    ESP_ERROR_CHECK(device_access_register(server, &manifest_uri));
    ESP_ERROR_CHECK(device_access_register(server, &status_uri));
    ESP_ERROR_CHECK(device_access_register(server, &led_uri));
    ESP_ERROR_CHECK(device_access_register(server, &wifi_setup_uri));
    ESP_ERROR_CHECK(device_access_register(server, &wifi_scan_uri));
    /* Setup must work from the temporary AP before the user has a stored
       local HTTPS session. The handlers self-disable outside setup mode. */
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &wifi_setup_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &wifi_scan_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &wifi_saved_uri));
    ESP_ERROR_CHECK(device_access_register(server, &stm32_flash_uri));
    ESP_ERROR_CHECK(device_access_register(server, &stm32_progress_uri));
    const httpd_uri_t stm32_erase_uri = {.uri="/api/stm32/erase",.method=HTTP_POST,.handler=stm32_erase_post};
    ESP_ERROR_CHECK(device_access_register(server,&stm32_erase_uri));
    ESP_ERROR_CHECK(device_access_register(server, &boot1_uri));
    ESP_ERROR_CHECK(device_access_register(server, &boot0_uri));
    ESP_ERROR_CHECK(device_access_register(server, &reset_uri));
    ESP_ERROR_CHECK(device_access_register(server, &boot_toggle_uri));
    ESP_ERROR_CHECK(device_access_register(server, &reset_toggle_uri));
    const httpd_uri_t sd_uri = {.uri="/sd",.method=HTTP_GET,.handler=sd_get};
    const httpd_uri_t files_uri = {.uri="/api/sd/files",.method=HTTP_GET,.handler=storage_files};
    const httpd_uri_t file_uri = {.uri="/api/sd/file",.method=HTTP_GET,.handler=storage_file};
    ESP_ERROR_CHECK(device_access_register(server,&sd_uri));
    ESP_ERROR_CHECK(device_access_register(server,&files_uri));
    ESP_ERROR_CHECK(device_access_register(server,&file_uri));
    ESP_LOGI(TAG, "HTTP server started");
}

void app_main(void)
{
    ESP_LOGI(TAG, "Web server boot; reset reason=%d", (int)esp_reset_reason());
    stm32_pins_init();
    if (strcmp(CONFIG_ESP_WIFI_SSID, "YOUR_WIFI_SSID") == 0 ||
        strlen(CONFIG_ESP_WIFI_SSID) == 0) {
        ESP_LOGE(TAG, "Wi-Fi is not configured! Set SSID/password in menuconfig -> ESP32 Web Server Configuration; rebuild and flash.");
    }
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    ESP_ERROR_CHECK(boot_guard_begin());
    calibration_init();
    ota_update_init();
    storage_init();
    for (int wait = 0; wait < 100 && !storage_ready(); ++wait)
        vTaskDelay(pdMS_TO_TICKS(100));
    load_wifi_from_sd();
    telemetry_init();
    uart_transport_init();
    stream_config_init();
    flow_config_init();
    wifi_init();
    start_webserver();
    /* Підтверджуємо запуск лише після ініціалізації основних сервісів. */
    ESP_ERROR_CHECK(boot_guard_mark_ready());
    /* Repeat status so opening the monitor after boot still shows the IP. */
    while (true) {
        esp_netif_ip_info_t info = {0};
        esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        wifi_ap_record_t ap;
        if (netif && esp_wifi_sta_get_ap_info(&ap) == ESP_OK &&
            esp_netif_get_ip_info(netif, &info) == ESP_OK && info.ip.addr) {
            ESP_LOGI(TAG, "HTTP server running: http://" IPSTR "/ | RSSI=%d dBm | free heap=%lu",
                     IP2STR(&info.ip), ap.rssi, (unsigned long)esp_get_free_heap_size());
        } else {
            ESP_LOGW(TAG, "HTTP server started; waiting for Wi-Fi/IP | free heap=%lu",
                     (unsigned long)esp_get_free_heap_size());
        }
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}
