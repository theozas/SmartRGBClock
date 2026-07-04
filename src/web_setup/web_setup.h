#pragma once

#include "esp_err.h"

#define WEB_SETUP_AP_SSID "SmartClock Setup"
#define WEB_SETUP_AP_PASSWORD "smartclock123"
#define WEB_SETUP_AP_IP "192.168.4.1"

esp_err_t web_setup_start(void);
