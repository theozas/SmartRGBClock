#pragma once

typedef enum
{
    CLOCK_EFFECT_BASIC = 0,
    CLOCK_EFFECT_MINUTE_TRAIL,
} clock_effect_t;

int minute_to_led_index(int minute);
int hour_to_led_index(int hour);

void clock_manager_init(void);
void clock_manager_set_effect(clock_effect_t effect);
void clock_manager_update(int hour, int minute);
