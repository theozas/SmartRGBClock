#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "clock_manager/clock_manager.h"
#include "config_manager/config_manager.h"
#include "display_manager/display_manager.h"
#include "sensor_manager/sensor_manager.h"
#include "time_manager/time_manager.h"
#include "weather_manager/weather_manager.h"
#include "web_setup/web_setup.h"
#include "wifi_manager/wifi_manager.h"

#define FORCE_FACTORY_RESET 0
#define DEMO_MODE 0

static const char *TAG = "main";
static app_config_t runtime_config;
static TaskHandle_t clock_task_handle;
static TaskHandle_t display_task_handle;

static void refresh_clock_leds(void)
{
    char time_text[6];
    time_manager_get_time_string(time_text, sizeof(time_text));
    if (!time_manager_has_synced()) {
        ESP_LOGI(TAG, "clock_task tick: waiting for first time sync");
        return;
    }

    time_t now = 0;
    struct tm timeinfo = {0};
    time(&now);
    localtime_r(&now, &timeinfo);
    clock_manager_update(timeinfo.tm_hour, timeinfo.tm_min);
    ESP_LOGI(TAG, "clock_task tick: %s", time_text);
}

static void clock_task(void *arg)
{
    (void)arg;
    while (1) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        refresh_clock_leds();
    }
}

static void display_task(void *arg)
{
    (void)arg;
    char last_time_text[6] = "";
    bool redraw = true;

    while (1) {
        char time_text[6];
        time_manager_get_time_string(time_text, sizeof(time_text));
        if (ulTaskNotifyTake(pdTRUE, 0) != 0 || strcmp(last_time_text, time_text) != 0) {
            redraw = true;
        }

        if (redraw) {
            weather_data_t weather;
            sensor_data_t sensor;
            weather_manager_get_current(&weather);
            weather.offline = weather.offline || !wifi_manager_is_connected();
            sensor_manager_read(&sensor);
            display_show_weather(runtime_config.location, &weather, &sensor, time_text);
            snprintf(last_time_text, sizeof(last_time_text), "%s", time_text);
            redraw = false;
        }

        display_manager_task();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void weather_task(void *arg)
{
    (void)arg;
    while (1) {
        ESP_LOGI(TAG, "Weather update start");
        ESP_LOGI(TAG, "LED refresh before weather update");
        xTaskNotifyGive(clock_task_handle);

        weather_manager_refresh(&runtime_config);

        ESP_LOGI(TAG, "Weather update finish");
        ESP_LOGI(TAG, "LED refresh after weather update");
        xTaskNotifyGive(clock_task_handle);
        xTaskNotifyGive(display_task_handle);
        vTaskDelay(pdMS_TO_TICKS(10 * 60 * 1000));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Boot start");
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);

    if (FORCE_FACTORY_RESET) {
        ESP_LOGI(TAG, "FORCE_FACTORY_RESET enabled, clearing saved config");
        ESP_ERROR_CHECK(config_factory_reset());
    }

    display_manager_init();
    clock_manager_init();
    clock_manager_set_effect(CLOCK_EFFECT_MINUTE_TRAIL);

    display_show_boot();

    app_config_t config;
    bool has_config = config_load(&config);

    if (has_config) {
        ESP_LOGI(TAG, "Config loaded: location='%s', wifi_ssid='%s'", config.location, config.wifi_ssid);
    } else {
        ESP_LOGI(TAG, "Config missing, entering setup mode");
    }

    if (DEMO_MODE) {
        ESP_LOGI(TAG, "DEMO_MODE enabled");

        const char *location = has_config && config.location[0] != '\0' ? config.location : "GALWAY, IE";
        const char *demo_conditions[] = {
            "SUNNY",
            "CLOUDY",
            "RAIN",
            "THUNDER",
            "SNOW",
            "FOG",
            "UNKNOWN",
        };
        const float demo_temps[] = {
            21.0f,
            18.0f,
            12.0f,
            13.0f,
            2.0f,
            8.0f,
            20.0f,
        };
        const int demo_condition_count = sizeof(demo_conditions) / sizeof(demo_conditions[0]);

        int demo_hour = 12;
        int demo_minute = 0;
        int demo_condition_index = 0;

        sensor_manager_init();

        while (1) {
            demo_minute++;
            if (demo_minute >= 60) {
                demo_minute = 0;
                demo_hour++;
                if (demo_hour > 12) {
                    demo_hour = 1;
                }
            }

            weather_data_t weather = {
                .outside_temp = demo_temps[demo_condition_index],
                .last_updated = "--:--",
                .offline = false,
            };
            snprintf(weather.condition, sizeof(weather.condition), "%s", demo_conditions[demo_condition_index]);

            sensor_data_t sensor;
            sensor_manager_read(&sensor);

            char time_text[16];
            snprintf(time_text, sizeof(time_text), "%02d:%02d", demo_hour, demo_minute);
            memcpy(weather.last_updated, time_text, sizeof(weather.last_updated));
            weather.offline = strcmp(weather.condition, "UNKNOWN") == 0;

            int minute_led = minute_to_led_index(demo_minute);
            int hour_led = hour_to_led_index(demo_hour);

            ESP_LOGI(TAG, "Demo time %s", time_text);
            ESP_LOGI(TAG, "Demo condition %s", weather.condition);
            ESP_LOGI(TAG, "Mapped minute LED index %d", minute_led);
            ESP_LOGI(TAG, "Mapped hour LED index %d", hour_led);

            clock_manager_update(demo_hour, demo_minute);
            display_show_weather(location, &weather, &sensor, time_text);

            demo_condition_index++;
            if (demo_condition_index >= demo_condition_count) {
                demo_condition_index = 0;
            }

            for (int i = 0; i < 100; i++) {
                display_manager_task();
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        }
    }

    if (has_config) {
        ESP_LOGI(TAG, "Trying WiFi SSID '%s' for 15 seconds", config.wifi_ssid);
    }

    if (has_config && wifi_manager_connect(&config, pdMS_TO_TICKS(15000))) {
        ESP_LOGI(TAG, "WiFi connect success, starting weather mode");
        time_manager_init();
        time_manager_sync(pdMS_TO_TICKS(15000));
        weather_manager_init();
        sensor_manager_init();
        runtime_config = config;
        configASSERT(xTaskCreate(clock_task, "clock_task", 4096, NULL, 5, &clock_task_handle) == pdPASS);
        configASSERT(xTaskCreate(display_task, "display_task", 4096, NULL, 4, &display_task_handle) == pdPASS);
        configASSERT(xTaskCreate(weather_task, "weather_task", 6144, NULL, 3, NULL) == pdPASS);

        while (1) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }

    if (has_config) {
        ESP_LOGI(TAG, "WiFi connect failed, entering setup mode");
    }

    ESP_LOGI(TAG, "Starting setup mode");
    display_show_setup(WEB_SETUP_AP_SSID, WEB_SETUP_AP_PASSWORD, WEB_SETUP_AP_IP);
    esp_err_t setup_err = web_setup_start();
    if (setup_err != ESP_OK) {
        display_show_error("WEB SETUP FAIL");
    }

    while (1) {
        display_manager_task();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
