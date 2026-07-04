#include "clock_manager.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "driver/rmt_tx.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#define LED_DATA_GPIO 23
#define LED_COUNT 72
#define LED_BRIGHTNESS 20
#define LED_TRAIL_10_BRIGHTNESS 1
#define LED_TRAIL_20_BRIGHTNESS 1
#define LED_TRAIL_30_BRIGHTNESS 2
#define LED_TRAIL_40_BRIGHTNESS 4
#define LED_TRAIL_50_BRIGHTNESS 5
#define LED_TRAIL_60_BRIGHTNESS 10
#define LED_CURRENT_BRIGHTNESS 20

#define MINUTE_LED_COUNT 60
#define HOUR_LED_OFFSET 60
#define HOUR_LED_COUNT 12
#define LED_BYTES_PER_PIXEL 3
#define RMT_RESOLUTION_HZ (10 * 1000 * 1000)

static const char *TAG = "clock_manager";
static rmt_channel_handle_t led_channel;
static rmt_encoder_handle_t led_encoder;
static bool leds_ready;
static uint8_t led_pixels[LED_COUNT * LED_BYTES_PER_PIXEL];
static clock_effect_t active_effect = CLOCK_EFFECT_MINUTE_TRAIL;

int minute_to_led_index(int minute)
{
    minute %= 60;
    if (minute < 0) {
        minute += 60;
    }

    if (minute == 0) {
        return 0;
    }

    return MINUTE_LED_COUNT - minute;
}

int hour_to_led_index(int hour)
{
    hour %= 12;
    if (hour < 0) {
        hour += 12;
    }

    if (hour == 0) {
        hour = 12;
    }

    return HOUR_LED_OFFSET + (HOUR_LED_COUNT - hour);
}

static void set_led_rgb(int led_index, uint8_t red, uint8_t green, uint8_t blue)
{
    if (led_index < 0 || led_index >= LED_COUNT) {
        return;
    }

    int offset = led_index * LED_BYTES_PER_PIXEL;
    led_pixels[offset + 0] = green;
    led_pixels[offset + 1] = red;
    led_pixels[offset + 2] = blue;
}

static void apply_basic_effect(int hour_led, int minute_led)
{
    set_led_rgb(minute_led, 0, LED_BRIGHTNESS, 0);
    set_led_rgb(hour_led, LED_BRIGHTNESS, 0, 0);
}

static uint8_t minute_trail_brightness(int current_minute, int trail_minute)
{
    int minutes_behind = current_minute - trail_minute;

    if (minutes_behind <= 0) {
        return 0;
    }
    if (minutes_behind == 1) {
        return LED_TRAIL_60_BRIGHTNESS;
    }
    if (minutes_behind == 2) {
        return LED_TRAIL_50_BRIGHTNESS;
    }
    if (minutes_behind == 3) {
        return LED_TRAIL_40_BRIGHTNESS;
    }
    if (minutes_behind == 4) {
        return LED_TRAIL_30_BRIGHTNESS;
    }
    if (minutes_behind == 5) {
        return LED_TRAIL_20_BRIGHTNESS;
    }

    return LED_TRAIL_10_BRIGHTNESS;
}

static void apply_minute_trail_effect(int hour_led, int minute)
{
    if (minute == 0) {
        set_led_rgb(minute_to_led_index(0), 0, LED_CURRENT_BRIGHTNESS, 0);
    } else {
        for (int trail_minute = 1; trail_minute < minute; trail_minute++) {
            uint8_t brightness = minute_trail_brightness(minute, trail_minute);
            set_led_rgb(minute_to_led_index(trail_minute), 0, brightness, 0);
        }
        set_led_rgb(minute_to_led_index(minute), 0, LED_CURRENT_BRIGHTNESS, 0);
    }

    set_led_rgb(hour_led, LED_BRIGHTNESS, 0, 0);
}

static void refresh_leds(void)
{
    if (!leds_ready) {
        return;
    }

    rmt_transmit_config_t tx_config = {
        .loop_count = 0,
    };

    esp_err_t err = rmt_transmit(led_channel, led_encoder, led_pixels, sizeof(led_pixels), &tx_config);
    if (err == ESP_OK) {
        err = rmt_tx_wait_all_done(led_channel, pdMS_TO_TICKS(100));
    }

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LED refresh failed: %s", esp_err_to_name(err));
    }
}

void clock_manager_init(void)
{
    rmt_tx_channel_config_t channel_config = {
        .gpio_num = LED_DATA_GPIO,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = RMT_RESOLUTION_HZ,
        .mem_block_symbols = 64,
        .trans_queue_depth = 4,
        .flags = {
            .invert_out = false,
            .with_dma = false,
        },
    };

    esp_err_t err = rmt_new_tx_channel(&channel_config, &led_channel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LED RMT channel init failed on GPIO%d: %s", LED_DATA_GPIO, esp_err_to_name(err));
        return;
    }

    rmt_bytes_encoder_config_t encoder_config = {
        .bit0 = {
            .level0 = 1,
            .duration0 = 3,
            .level1 = 0,
            .duration1 = 9,
        },
        .bit1 = {
            .level0 = 1,
            .duration0 = 9,
            .level1 = 0,
            .duration1 = 3,
        },
        .flags = {
            .msb_first = true,
        },
    };

    err = rmt_new_bytes_encoder(&encoder_config, &led_encoder);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LED RMT encoder init failed: %s", esp_err_to_name(err));
        return;
    }

    err = rmt_enable(led_channel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LED RMT enable failed: %s", esp_err_to_name(err));
        return;
    }

    leds_ready = true;
    memset(led_pixels, 0, sizeof(led_pixels));
    refresh_leds();
    ESP_LOGI(TAG, "LED output initialized: GPIO%d, count=%d", LED_DATA_GPIO, LED_COUNT);
    ESP_LOGI(TAG, "Clock LED effect mode: %s",
             active_effect == CLOCK_EFFECT_MINUTE_TRAIL ? "CLOCK_EFFECT_MINUTE_TRAIL" : "CLOCK_EFFECT_BASIC");
}

void clock_manager_set_effect(clock_effect_t effect)
{
    active_effect = effect;
    ESP_LOGI(TAG, "Clock LED effect mode set to %s",
             active_effect == CLOCK_EFFECT_MINUTE_TRAIL ? "CLOCK_EFFECT_MINUTE_TRAIL" : "CLOCK_EFFECT_BASIC");
}

void clock_manager_update(int hour, int minute)
{
    int minute_led = minute_to_led_index(minute);
    int hour_led = hour_to_led_index(hour);
    int display_hour = hour % 12;

    if (display_hour == 0) {
        display_hour = 12;
    }

    ESP_LOGI(TAG, "Current time %02d:%02d", hour, minute);
    ESP_LOGI(TAG, "Minute %d -> LED index %d", minute, minute_led);
    ESP_LOGI(TAG, "Hour %d -> LED index %d", display_hour, hour_led);

    memset(led_pixels, 0, sizeof(led_pixels));
    if (active_effect == CLOCK_EFFECT_MINUTE_TRAIL) {
        apply_minute_trail_effect(hour_led, minute);
    } else {
        apply_basic_effect(hour_led, minute_led);
    }
    refresh_leds();
}
