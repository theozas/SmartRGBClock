#include "config_manager.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"

#define CONFIG_NAMESPACE "smartclock"
#define KEY_LOCATION "location"
#define KEY_WIFI_SSID "wifi_ssid"
#define KEY_WIFI_PASSWORD "wifi_pass"

static const char *TAG = "config_manager";

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool decode_url_encoding(char *text)
{
    char *read = text;
    char *write = text;
    bool decoded = false;

    while (*read != '\0') {
        if (*read == '+') {
            *write++ = ' ';
            read++;
            decoded = true;
        } else if (*read == '%' && read[1] != '\0' && read[2] != '\0') {
            int high = hex_value(read[1]);
            int low = hex_value(read[2]);
            if (high >= 0 && low >= 0) {
                *write++ = (char)((high << 4) | low);
                read += 3;
                decoded = true;
            } else {
                *write++ = *read++;
            }
        } else {
            *write++ = *read++;
        }
    }

    *write = '\0';
    return decoded;
}

static void set_defaults(app_config_t *config)
{
    memset(config, 0, sizeof(*config));
    strncpy(config->location, "GALWAY, IE", sizeof(config->location) - 1);
}

bool config_load(app_config_t *config)
{
    set_defaults(config);

    nvs_handle_t nvs;
    esp_err_t err = nvs_open(CONFIG_NAMESPACE, NVS_READONLY, &nvs);
    if (err != ESP_OK) {
        return false;
    }

    size_t location_len = sizeof(config->location);
    size_t ssid_len = sizeof(config->wifi_ssid);
    size_t password_len = sizeof(config->wifi_password);

    bool loaded = true;
    if (nvs_get_str(nvs, KEY_LOCATION, config->location, &location_len) != ESP_OK) {
        loaded = false;
    }
    if (nvs_get_str(nvs, KEY_WIFI_SSID, config->wifi_ssid, &ssid_len) != ESP_OK) {
        loaded = false;
    }
    if (nvs_get_str(nvs, KEY_WIFI_PASSWORD, config->wifi_password, &password_len) != ESP_OK) {
        loaded = false;
    }

    nvs_close(nvs);

    if (decode_url_encoding(config->location)) {
        ESP_LOGI(TAG, "Decoded saved location: '%s'", config->location);
    }

    if (config->wifi_ssid[0] == '\0') {
        loaded = false;
    }

    return loaded;
}

esp_err_t config_save(const app_config_t *config)
{
    app_config_t decoded_config = *config;
    if (decode_url_encoding(decoded_config.location)) {
        ESP_LOGI(TAG, "Location decoded before saving: '%s'", decoded_config.location);
    }

    nvs_handle_t nvs;
    esp_err_t err = nvs_open(CONFIG_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_str(nvs, KEY_LOCATION, decoded_config.location);
    if (err == ESP_OK) {
        err = nvs_set_str(nvs, KEY_WIFI_SSID, decoded_config.wifi_ssid);
    }
    if (err == ESP_OK) {
        err = nvs_set_str(nvs, KEY_WIFI_PASSWORD, decoded_config.wifi_password);
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }

    nvs_close(nvs);
    return err;
}

esp_err_t config_factory_reset(void)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(CONFIG_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_erase_all(nvs);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }

    nvs_close(nvs);
    return err;
}
