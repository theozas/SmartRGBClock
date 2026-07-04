#include "wifi_manager.h"

#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/event_groups.h"

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAILED_BIT BIT1

static const char *TAG = "wifi_manager";
static EventGroupHandle_t wifi_events;
static bool netif_ready;
static int retry_count;
static bool wifi_connected;

static void ensure_network_stack(void)
{
    if (netif_ready) {
        return;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t event_loop_err = esp_event_loop_create_default();
    if (event_loop_err != ESP_OK && event_loop_err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(event_loop_err);
    }

    netif_ready = true;
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_data;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_connected = false;
        ESP_LOGW(TAG, "WiFi disconnected / offline");
        if (retry_count < 5) {
            retry_count++;
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(wifi_events, WIFI_FAILED_BIT);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        retry_count = 0;
        wifi_connected = true;
        xEventGroupSetBits(wifi_events, WIFI_CONNECTED_BIT);
    }
}

bool wifi_manager_connect(const app_config_t *config, TickType_t timeout_ticks)
{
    if (config == NULL || config->wifi_ssid[0] == '\0') {
        ESP_LOGI(TAG, "WiFi connect skipped: no SSID");
        return false;
    }

    ESP_LOGI(TAG, "WiFi connect start, SSID='%s'", config->wifi_ssid);

    ensure_network_stack();

    wifi_events = xEventGroupCreate();
    if (wifi_events == NULL) {
        return false;
    }

    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_config));

    esp_event_handler_instance_t wifi_instance;
    esp_event_handler_instance_t ip_instance;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, &wifi_instance));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, &ip_instance));

    wifi_config_t wifi_config = {0};
    strncpy((char *)wifi_config.sta.ssid, config->wifi_ssid, sizeof(wifi_config.sta.ssid));
    strncpy((char *)wifi_config.sta.password, config->wifi_password, sizeof(wifi_config.sta.password));
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "WiFi driver started, waiting for connection");

    EventBits_t bits = xEventGroupWaitBits(
        wifi_events,
        WIFI_CONNECTED_BIT | WIFI_FAILED_BIT,
        pdFALSE,
        pdFALSE,
        timeout_ticks
    );

    bool connected = (bits & WIFI_CONNECTED_BIT) != 0;
    if (connected) {
        wifi_connected = true;
        ESP_LOGI(TAG, "WiFi connect success");
    } else {
        ESP_LOGI(TAG, "WiFi connect fail or timeout");
        wifi_manager_disconnect();
    }

    return connected;
}

bool wifi_manager_is_connected(void)
{
    return wifi_connected;
}

void wifi_manager_disconnect(void)
{
    wifi_connected = false;
    esp_wifi_stop();
    esp_wifi_deinit();
}
