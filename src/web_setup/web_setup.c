#include "web_setup.h"

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/ip4_addr.h"

#include "config_manager/config_manager.h"

static const char *TAG = "web_setup";
static httpd_handle_t server;
static bool netif_ready;

static const char setup_page[] =
    "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>SmartClock Setup</title></head><body>"
    "<h1>SmartClock Setup</h1>"
    "<form method='post' action='/save'>"
    "<label>Location</label><br><input name='location' maxlength='63' value='GALWAY, IE'><br><br>"
    "<label>WiFi SSID</label><br><input name='ssid' maxlength='63'><br><br>"
    "<label>WiFi Password</label><br><input name='password' maxlength='63' type='password'><br><br>"
    "<button type='submit'>Save and reboot</button>"
    "</form></body></html>";

static void ensure_network_stack(void)
{
    if (netif_ready) {
        return;
    }

    esp_err_t netif_err = esp_netif_init();
    if (netif_err != ESP_OK && netif_err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(netif_err);
    }

    esp_err_t event_loop_err = esp_event_loop_create_default();
    if (event_loop_err != ESP_OK && event_loop_err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(event_loop_err);
    }

    netif_ready = true;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void copy_form_value(char *dest, size_t dest_size, const char *body, const char *key)
{
    char pattern[24];
    snprintf(pattern, sizeof(pattern), "%s=", key);
    const char *start = strstr(body, pattern);
    if (start == NULL) {
        dest[0] = '\0';
        return;
    }
    start += strlen(pattern);
    const char *end = strchr(start, '&');
    const char *source_end = end == NULL ? start + strlen(start) : end;
    size_t written = 0;

    while (start < source_end && written + 1 < dest_size) {
        if (*start == '+') {
            dest[written++] = ' ';
            start++;
        } else if (*start == '%' && start + 2 < source_end) {
            int high = hex_value(start[1]);
            int low = hex_value(start[2]);
            if (high >= 0 && low >= 0) {
                dest[written++] = (char)((high << 4) | low);
                start += 3;
            } else {
                dest[written++] = *start++;
            }
        } else {
            dest[written++] = *start++;
        }
    }
    dest[written] = '\0';
}

static esp_err_t index_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, setup_page, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t save_handler(httpd_req_t *req)
{
    ESP_LOGI(TAG, "Web form submitted");

    char body[256] = {0};
    int received = httpd_req_recv(req, body, sizeof(body) - 1);
    if (received <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No form data");
    }

    app_config_t config = {0};
    copy_form_value(config.location, sizeof(config.location), body, "location");
    copy_form_value(config.wifi_ssid, sizeof(config.wifi_ssid), body, "ssid");
    copy_form_value(config.wifi_password, sizeof(config.wifi_password), body, "password");

    if (config.location[0] == '\0') {
        strncpy(config.location, "GALWAY, IE", sizeof(config.location) - 1);
    }

    ESP_LOGI(TAG, "Location decoded before saving: '%s'", config.location);
    ESP_LOGI(TAG, "Saving config: location='%s', wifi_ssid='%s'", config.location, config.wifi_ssid);
    esp_err_t err = config_save(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to save config: %s", esp_err_to_name(err));
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Save failed");
    }

    ESP_LOGI(TAG, "Config saved");
    ESP_LOGI(TAG, "Reboot requested");
    httpd_resp_sendstr(req, "Saved. Rebooting...");
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
    return ESP_OK;
}

static esp_err_t start_server(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.uri_match_fn = httpd_uri_match_wildcard;

    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        return err;
    }

    httpd_uri_t index_uri = {
        .uri = "/*",
        .method = HTTP_GET,
        .handler = index_handler,
        .user_ctx = NULL,
    };
    httpd_register_uri_handler(server, &index_uri);

    httpd_uri_t save_uri = {
        .uri = "/save",
        .method = HTTP_POST,
        .handler = save_handler,
        .user_ctx = NULL,
    };
    httpd_register_uri_handler(server, &save_uri);

    return ESP_OK;
}

esp_err_t web_setup_start(void)
{
    ensure_network_stack();

    ESP_LOGI(TAG, "AP mode start");
    ESP_LOGI(TAG, "AP SSID='%s'", WEB_SETUP_AP_SSID);
    ESP_LOGI(TAG, "AP password='%s'", WEB_SETUP_AP_PASSWORD);
    ESP_LOGI(TAG, "AP IP='%s'", WEB_SETUP_AP_IP);

    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap();
    esp_netif_ip_info_t ip_info;
    IP4_ADDR(&ip_info.ip, 192, 168, 4, 1);
    IP4_ADDR(&ip_info.gw, 192, 168, 4, 1);
    IP4_ADDR(&ip_info.netmask, 255, 255, 255, 0);
    ESP_ERROR_CHECK(esp_netif_dhcps_stop(ap_netif));
    ESP_ERROR_CHECK(esp_netif_set_ip_info(ap_netif, &ip_info));
    ESP_ERROR_CHECK(esp_netif_dhcps_start(ap_netif));

    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_config));

    wifi_config_t ap_config = {0};
    strncpy((char *)ap_config.ap.ssid, WEB_SETUP_AP_SSID, sizeof(ap_config.ap.ssid));
    strncpy((char *)ap_config.ap.password, WEB_SETUP_AP_PASSWORD, sizeof(ap_config.ap.password));
    ap_config.ap.ssid_len = strlen(WEB_SETUP_AP_SSID);
    ap_config.ap.channel = 1;
    ap_config.ap.max_connection = 4;
    ap_config.ap.authmode = WIFI_AUTH_WPA_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    esp_err_t server_err = start_server();
    if (server_err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP server failed to start: %s", esp_err_to_name(server_err));
    } else {
        ESP_LOGI(TAG, "Setup page ready at http://%s/", WEB_SETUP_AP_IP);
    }

    return server_err;
}
