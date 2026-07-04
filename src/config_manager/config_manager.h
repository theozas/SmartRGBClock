#pragma once

#include <stdbool.h>
#include "esp_err.h"

typedef struct
{
    char location[64];
    char wifi_ssid[64];
    char wifi_password[64];
} app_config_t;

bool config_load(app_config_t *config);
esp_err_t config_save(const app_config_t *config);
esp_err_t config_factory_reset(void);
