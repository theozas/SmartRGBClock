#pragma once

#include <stdbool.h>

#include "config_manager/config_manager.h"

typedef struct
{
    float outside_temp;
    char condition[32];
    char last_updated[6];
    bool offline;
} weather_data_t;

void weather_manager_init(void);
void weather_manager_refresh(const app_config_t *config);
void weather_manager_get_current(weather_data_t *weather);
