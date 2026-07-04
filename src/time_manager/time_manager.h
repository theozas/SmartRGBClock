#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "freertos/FreeRTOS.h"

void time_manager_init(void);
bool time_manager_sync(TickType_t timeout_ticks);
bool time_manager_has_synced(void);
void time_manager_get_time_string(char *buffer, size_t buffer_size);
