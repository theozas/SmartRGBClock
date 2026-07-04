#include "display_manager.h"

#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "../weather_icons_64x64_lvgl.h"

#define PIN_SCK   19
#define PIN_MOSI  18
#define PIN_CS    21
#define PIN_DC    2
#define PIN_RST   1

#define LCD_HOST SPI2_HOST
#define LCD_W 128
#define LCD_H 160

#define COL_BG       lv_color_hex(0x000000)
#define COL_WHITE    lv_color_hex(0xFFFFFF)
#define COL_GREY     lv_color_hex(0xA0A0A0)
#define COL_CLOUD    lv_color_hex(0xD8D8D8)
#define COL_SUN      lv_color_hex(0xFFD21F)
#define COL_RAIN     lv_color_hex(0x00AEEF)
#define COL_GREEN    lv_color_hex(0x00E676)
#define COL_BLUE     lv_color_hex(0x4FC3F7)
#define COL_RED      lv_color_hex(0xFF5252)

static spi_device_handle_t spi;
static lv_disp_draw_buf_t draw_buf;
static lv_color_t buf1[LCD_W * 40];
static bool display_ready;
static const char *TAG = "display_manager";

static void lcd_cmd(uint8_t cmd)
{
    gpio_set_level(PIN_DC, 0);
    spi_transaction_t t = {
        .length = 8,
        .tx_buffer = &cmd,
    };
    spi_device_transmit(spi, &t);
}

static void lcd_data(const void *data, int len)
{
    gpio_set_level(PIN_DC, 1);
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = data,
    };
    spi_device_transmit(spi, &t);
}

static void lcd_reset(void)
{
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(100));
}

static void lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    uint8_t data[4];

    lcd_cmd(0x2A);
    data[0] = x0 >> 8;
    data[1] = x0 & 0xFF;
    data[2] = x1 >> 8;
    data[3] = x1 & 0xFF;
    lcd_data(data, 4);

    lcd_cmd(0x2B);
    data[0] = y0 >> 8;
    data[1] = y0 & 0xFF;
    data[2] = y1 >> 8;
    data[3] = y1 & 0xFF;
    lcd_data(data, 4);

    lcd_cmd(0x2C);
}

static void lcd_init(void)
{
    gpio_set_direction(PIN_DC, GPIO_MODE_OUTPUT);
    gpio_set_direction(PIN_RST, GPIO_MODE_OUTPUT);

    spi_bus_config_t buscfg = {
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_W * LCD_H * 2,
    };

    spi_bus_initialize(LCD_HOST, &buscfg, SPI_DMA_CH_AUTO);

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 20 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = PIN_CS,
        .queue_size = 7,
    };

    spi_bus_add_device(LCD_HOST, &devcfg, &spi);

    lcd_reset();

    lcd_cmd(0x01);
    vTaskDelay(pdMS_TO_TICKS(150));

    lcd_cmd(0x11);
    vTaskDelay(pdMS_TO_TICKS(150));

    uint8_t colmod = 0x05;
    lcd_cmd(0x3A);
    lcd_data(&colmod, 1);

    uint8_t madctl = 0xC8;
    lcd_cmd(0x36);
    lcd_data(&madctl, 1);

    lcd_cmd(0x29);
    vTaskDelay(pdMS_TO_TICKS(100));
}

static void lvgl_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p)
{
    int32_t w = area->x2 - area->x1 + 1;
    int32_t h = area->y2 - area->y1 + 1;

    lcd_set_window(area->x1, area->y1, area->x2, area->y2);
    lcd_data(color_p, w * h * 2);

    lv_disp_flush_ready(drv);
}

static void lv_tick_task(void *arg)
{
    (void)arg;
    lv_tick_inc(1);
}

static void prepare_screen(void)
{
    lv_obj_t *screen = lv_scr_act();
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, COL_BG, 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(screen, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_all(screen, 0, 0);
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, int x, int y, lv_color_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, color, 0);
    lv_obj_set_style_text_font(label, LV_FONT_DEFAULT, 0);
    lv_obj_set_pos(label, x, y);
    return label;
}

static lv_obj_t *make_center_label(lv_obj_t *parent, const char *text, int y, lv_color_t color)
{
    lv_obj_t *label = make_label(parent, text, 0, y, color);
    lv_obj_set_width(label, LCD_W);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    return label;
}

static lv_obj_t *make_rect(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t color)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_style_bg_color(obj, color, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, 4, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

static const lv_img_dsc_t *icon_for_condition(const char *condition, uint32_t *color_hex)
{
    *color_hex = 0xD8D8D8;

    if (strcmp(condition, "RAIN") == 0) {
        *color_hex = 0x00AEEF;
        return &weather_rain_64;
    }
    if (strcmp(condition, "SUNNY") == 0) {
        *color_hex = 0xFFD21F;
        return &weather_sunny_64;
    }
    if (strcmp(condition, "PARTLY") == 0) {
        *color_hex = 0xFFD21F;
        return &weather_partly_cloudy_64;
    }
    if (strcmp(condition, "THUNDER") == 0 || strcmp(condition, "STORM") == 0 || strcmp(condition, "LIGHTNING") == 0) {
        *color_hex = 0xFFD21F;
        return &weather_thunder_64;
    }
    if (strcmp(condition, "FOG") == 0) {
        *color_hex = 0xA0A0A0;
        return &weather_wind_1_64;
    }
    if (strcmp(condition, "SNOW") == 0) {
        *color_hex = 0xFFFFFF;
        return &weather_snow_64;
    }

    return &weather_cloud_64;
}

static void draw_weather_icon(lv_obj_t *parent, const lv_img_dsc_t *src, uint32_t color_hex)
{
    lv_obj_t *img = lv_img_create(parent);
    lv_img_set_src(img, src);
    lv_obj_set_size(img, 64, 64);
    lv_obj_set_pos(img, 32, 35);
    lv_obj_set_style_img_recolor(img, lv_color_hex(color_hex), 0);
    lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
}

static void draw_offline_icon(lv_obj_t *parent)
{
    lv_obj_t *wifi = make_label(parent, LV_SYMBOL_WIFI, 6, 61, COL_RED);
    lv_obj_set_style_text_font(wifi, LV_FONT_DEFAULT, 0);

    static const lv_point_t slash_points[] = {{7, 82}, {28, 58}};
    lv_obj_t *slash = lv_line_create(parent);
    lv_line_set_points(slash, slash_points, 2);
    lv_obj_set_style_line_color(slash, COL_RED, 0);
    lv_obj_set_style_line_width(slash, 3, 0);
    lv_obj_set_style_line_rounded(slash, true, 0);
}

void display_manager_init(void)
{
    if (display_ready) {
        return;
    }

    lcd_init();
    lv_init();

    lv_disp_draw_buf_init(&draw_buf, buf1, NULL, LCD_W * 40);

    static lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = LCD_W;
    disp_drv.ver_res = LCD_H;
    disp_drv.flush_cb = lvgl_flush_cb;
    disp_drv.draw_buf = &draw_buf;
    lv_disp_drv_register(&disp_drv);

    const esp_timer_create_args_t tick_timer_args = {
        .callback = &lv_tick_task,
        .name = "lv_tick"
    };

    esp_timer_handle_t tick_timer;
    esp_timer_create(&tick_timer_args, &tick_timer);
    esp_timer_start_periodic(tick_timer, 1000);

    display_ready = true;
}

void display_manager_task(void)
{
    lv_timer_handler();
}

void display_show_weather(const char *location, const weather_data_t *weather, const sensor_data_t *sensor, const char *time_text)
{
    ESP_LOGI(TAG, "Weather screen shown: location='%s', outside=%.1f, condition='%s', inside=%.1f, humidity=%.1f, time='%s'",
             location, weather->outside_temp, weather->condition, sensor->inside_temp, sensor->humidity, time_text);
    prepare_screen();

    lv_obj_t *screen = lv_scr_act();
    make_center_label(screen, location, 6, COL_WHITE);

    lv_obj_t *line1 = make_rect(screen, 6, 27, 116, 2, COL_GREY);
    lv_obj_set_style_radius(line1, 0, 0);

    uint32_t icon_color;
    const lv_img_dsc_t *icon = icon_for_condition(weather->condition, &icon_color);
    draw_weather_icon(screen, icon, icon_color);

    char buf[32];
    snprintf(buf, sizeof(buf), "%.0f\xC2\xB0""C", weather->outside_temp);
    make_center_label(screen, buf, 101, COL_SUN);

    make_center_label(screen, weather->condition, 120, COL_BLUE);

    lv_obj_t *line2 = make_rect(screen, 6, 138, 116, 2, COL_GREY);
    lv_obj_set_style_radius(line2, 0, 0);

    snprintf(buf, sizeof(buf), "%s", time_text);
    make_center_label(screen, buf, 144, COL_GREEN);
    if (weather->offline) {
        draw_offline_icon(screen);
    }
}

void display_show_setup(const char *ap_ssid, const char *ap_password, const char *setup_ip)
{
    ESP_LOGI(TAG, "Setup screen shown: ap_ssid='%s', setup_ip='%s'", ap_ssid, setup_ip);
    prepare_screen();

    lv_obj_t *screen = lv_scr_act();
    make_center_label(screen, "SETUP MODE", 4, COL_WHITE);

    lv_obj_t *line1 = make_rect(screen, 6, 24, 116, 2, COL_GREY);
    lv_obj_set_style_radius(line1, 0, 0);

    make_center_label(screen, "WiFi network:", 34, COL_BLUE);
    make_center_label(screen, ap_ssid, 52, COL_SUN);

    make_center_label(screen, "Password:", 78, COL_BLUE);
    make_center_label(screen, ap_password, 96, COL_GREEN);

    make_center_label(screen, "Open browser:", 116, COL_BLUE);
    make_center_label(screen, setup_ip, 134, COL_WHITE);
}

void display_show_boot(void)
{
    prepare_screen();

    lv_obj_t *screen = lv_scr_act();
    make_center_label(screen, "SMARTCLOCK", 44, COL_WHITE);
    make_center_label(screen, "BOOTING", 72, COL_BLUE);
}

void display_show_error(const char *message)
{
    prepare_screen();

    lv_obj_t *screen = lv_scr_act();
    make_center_label(screen, "ERROR", 44, COL_RED);
    make_center_label(screen, message, 72, COL_WHITE);
}
