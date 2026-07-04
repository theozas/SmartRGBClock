#pragma once

#include <stdbool.h>

#define SENSOR_ENABLED 0

typedef struct
{
    float inside_temp;
    float humidity;
    bool valid;
} sensor_data_t;

void sensor_manager_init(void);
void sensor_manager_read(sensor_data_t *sensor);
