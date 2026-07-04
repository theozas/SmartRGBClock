#pragma once

#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "config_manager/config_manager.h"

bool wifi_manager_connect(const app_config_t *config, TickType_t timeout_ticks);
bool wifi_manager_is_connected(void);
void wifi_manager_disconnect(void);
