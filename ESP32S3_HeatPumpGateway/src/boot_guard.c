#include "boot_guard.h"

#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "boot_guard";
static bool previous_ready;
static unsigned attempts;

esp_err_t boot_guard_begin(void)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("boot_guard", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    uint8_t ready = 0;
    uint32_t count = 0;
    (void)nvs_get_u8(handle, "ready", &ready);
    (void)nvs_get_u32(handle, "attempts", &count);

    previous_ready = ready != 0;
    attempts = count + 1U;

    /* До завершення самоперевірки запуск вважається незавершеним. */
    err = nvs_set_u8(handle, "ready", 0);
    if (err == ESP_OK) err = nvs_set_u32(handle, "attempts", attempts);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);

    ESP_LOGI(TAG, "Попередній запуск: %s, спроба: %u",
             previous_ready ? "успішний" : "не підтверджений", attempts);
    return err;
}

esp_err_t boot_guard_mark_ready(void)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("boot_guard", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_u8(handle, "ready", 1);
    if (err == ESP_OK) err = nvs_set_u32(handle, "attempts", 0);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    if (err == ESP_OK) ESP_LOGI(TAG, "Основна прошивка підтвердила успішний запуск");
    return err;
}

bool boot_guard_previous_was_ready(void) { return previous_ready; }
unsigned boot_guard_attempts(void) { return attempts; }
