#include "time_manager.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "esp_log.h"
#include "esp_sntp.h"
#include "freertos/task.h"

static const char *TAG = "time_manager";
static bool sntp_started;
static bool time_synced;

void time_manager_init(void)
{
    setenv("TZ", "GMT0IST,M3.5.0/1,M10.5.0", 1);
    tzset();
    ESP_LOGI(TAG, "Timezone set for Ireland");
}

bool time_manager_sync(TickType_t timeout_ticks)
{
    if (!sntp_started) {
        ESP_LOGI(TAG, "Starting SNTP");
        esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
        esp_sntp_setservername(0, "pool.ntp.org");
        esp_sntp_init();
        sntp_started = true;
    }

    TickType_t start = xTaskGetTickCount();
    while ((xTaskGetTickCount() - start) < timeout_ticks) {
        time_t now = 0;
        time(&now);
        if (now > 1700000000) {
            if (!time_synced) {
                ESP_LOGI(TAG, "Time synced once; local RTC timekeeping will continue offline");
            }
            time_synced = true;
            ESP_LOGI(TAG, "SNTP time sync success");
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }

    ESP_LOGI(TAG, "SNTP time sync timeout");
    return false;
}

bool time_manager_has_synced(void)
{
    return time_synced;
}

void time_manager_get_time_string(char *buffer, size_t buffer_size)
{
    if (buffer == NULL || buffer_size == 0) {
        return;
    }

    time_t now;
    time(&now);
    if (!time_synced && now > 1700000000) {
        time_synced = true;
        ESP_LOGI(TAG, "Time synced once; local RTC timekeeping will continue offline");
    }
    if (!time_synced) {
        snprintf(buffer, buffer_size, "--:--");
        return;
    }

    struct tm local_time;
    localtime_r(&now, &local_time);
    strftime(buffer, buffer_size, "%H:%M", &local_time);
}
