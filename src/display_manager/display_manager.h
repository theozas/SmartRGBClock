#pragma once

#include "sensor_manager/sensor_manager.h"
#include "weather_manager/weather_manager.h"

void display_manager_init(void);
void display_manager_task(void);

void display_show_weather(const char *location, const weather_data_t *weather, const sensor_data_t *sensor, const char *time_text);
void display_show_setup(const char *ap_ssid, const char *ap_password, const char *setup_ip);
void display_show_boot(void);
void display_show_error(const char *message);
