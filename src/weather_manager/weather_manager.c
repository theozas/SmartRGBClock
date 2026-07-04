#include "weather_manager.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/semphr.h"

#define OPEN_METEO_URL "https://api.open-meteo.com/v1/forecast?latitude=53.2707&longitude=-9.0568&current=temperature_2m,weather_code"
#define WEATHER_CACHE_US (10LL * 60LL * 1000000LL)
#define WEATHER_HTTP_TIMEOUT_MS 8000
#define WEATHER_RESPONSE_SIZE 1024

static const char *TAG = "weather_manager";
static weather_data_t cached_weather;
static bool has_valid_weather;
static int64_t last_attempt_us;
static SemaphoreHandle_t weather_mutex;

typedef struct {
    char *buffer;
    int capacity;
    int length;
} weather_http_response_t;

static void set_dummy_weather(weather_data_t *weather)
{
    weather->outside_temp = 21.0f;
    strncpy(weather->condition, "SUNNY", sizeof(weather->condition) - 1);
    weather->condition[sizeof(weather->condition) - 1] = '\0';
    strncpy(weather->last_updated, "--:--", sizeof(weather->last_updated));
    weather->offline = true;
}

static void set_last_updated_time(weather_data_t *weather)
{
    time_t now;
    struct tm local_time;
    time(&now);
    localtime_r(&now, &local_time);
    strftime(weather->last_updated, sizeof(weather->last_updated), "%H:%M", &local_time);
}

static const char *condition_from_weather_code(int code)
{
    if (code == 0) return "SUNNY";
    if (code >= 1 && code <= 3) return "CLOUDY";
    if (code == 45 || code == 48) return "FOG";
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) return "RAIN";
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "SNOW";
    if (code >= 95 && code <= 99) return "THUNDER";
    return "UNKNOWN";
}

static esp_err_t weather_http_event_handler(esp_http_client_event_t *evt)
{
    if (evt->event_id != HTTP_EVENT_ON_DATA || evt->data == NULL || evt->data_len <= 0) return ESP_OK;
    weather_http_response_t *response = (weather_http_response_t *)evt->user_data;
    int remaining = response->capacity - response->length - 1;
    if (remaining <= 0) return ESP_OK;
    int copy_len = evt->data_len > remaining ? remaining : evt->data_len;
    memcpy(response->buffer + response->length, evt->data, copy_len);
    response->length += copy_len;
    response->buffer[response->length] = '\0';
    return ESP_OK;
}

static bool parse_weather_response(const char *json, weather_data_t *weather)
{
    cJSON *root = cJSON_Parse(json);
    if (root == NULL) {
        ESP_LOGW(TAG, "Open-Meteo JSON parse failed");
        return false;
    }
    cJSON *current = cJSON_GetObjectItem(root, "current");
    cJSON *temperature = cJSON_GetObjectItem(current, "temperature_2m");
    cJSON *weather_code = cJSON_GetObjectItem(current, "weather_code");
    bool ok = cJSON_IsNumber(temperature) && cJSON_IsNumber(weather_code);
    if (ok) {
        weather->outside_temp = (float)temperature->valuedouble;
        strncpy(weather->condition, condition_from_weather_code(weather_code->valueint), sizeof(weather->condition) - 1);
        weather->condition[sizeof(weather->condition) - 1] = '\0';
    } else {
        ESP_LOGW(TAG, "Open-Meteo JSON missing current weather fields");
    }
    cJSON_Delete(root);
    return ok;
}

static bool fetch_open_meteo(weather_data_t *weather)
{
    char response_buffer[WEATHER_RESPONSE_SIZE] = {0};
    weather_http_response_t response = {.buffer = response_buffer, .capacity = sizeof(response_buffer), .length = 0};
    esp_http_client_config_t config = {
        .url = OPEN_METEO_URL, .event_handler = weather_http_event_handler, .user_data = &response,
        .timeout_ms = WEATHER_HTTP_TIMEOUT_MS, .crt_bundle_attach = esp_crt_bundle_attach,
    };
    ESP_LOGI(TAG, "Fetching Open-Meteo weather for Galway");
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) return false;
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK || status != 200) {
        ESP_LOGW(TAG, "Open-Meteo HTTP failed: err=%s, status=%d", esp_err_to_name(err), status);
        return false;
    }
    return parse_weather_response(response_buffer, weather);
}

void weather_manager_init(void)
{
    if (weather_mutex == NULL) {
        weather_mutex = xSemaphoreCreateMutex();
    }
    configASSERT(weather_mutex != NULL);

    xSemaphoreTake(weather_mutex, portMAX_DELAY);
    set_dummy_weather(&cached_weather);
    has_valid_weather = false;
    last_attempt_us = 0;
    xSemaphoreGive(weather_mutex);
}

void weather_manager_refresh(const app_config_t *config)
{
    (void)config;
    int64_t now_us = esp_timer_get_time();
    xSemaphoreTake(weather_mutex, portMAX_DELAY);
    if (last_attempt_us != 0 && (now_us - last_attempt_us) < WEATHER_CACHE_US) {
        xSemaphoreGive(weather_mutex);
        return;
    }
    last_attempt_us = now_us;
    xSemaphoreGive(weather_mutex);

    weather_data_t online_weather = {0};
    if (fetch_open_meteo(&online_weather)) {
        online_weather.offline = false;
        set_last_updated_time(&online_weather);
        xSemaphoreTake(weather_mutex, portMAX_DELAY);
        cached_weather = online_weather;
        has_valid_weather = true;
        xSemaphoreGive(weather_mutex);
        ESP_LOGI(TAG, "Weather fetch success: temp=%.1f, condition='%s', updated=%s",
                 cached_weather.outside_temp, cached_weather.condition, cached_weather.last_updated);
        return;
    }

    xSemaphoreTake(weather_mutex, portMAX_DELAY);
    if (has_valid_weather) {
        cached_weather.offline = true;
        ESP_LOGW(TAG, "Weather fetch failed, using last known weather");
    } else {
        set_dummy_weather(&cached_weather);
        ESP_LOGW(TAG, "Weather fetch failed, using dummy because no valid weather exists yet");
    }
    xSemaphoreGive(weather_mutex);
}

void weather_manager_get_current(weather_data_t *weather)
{
    if (weather == NULL || weather_mutex == NULL) {
        return;
    }

    xSemaphoreTake(weather_mutex, portMAX_DELAY);
    *weather = cached_weather;
    xSemaphoreGive(weather_mutex);
}
