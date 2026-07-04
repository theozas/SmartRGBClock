#include "sensor_manager.h"

#include "esp_log.h"

static const char *TAG = "sensor_manager";

void sensor_manager_init(void)
{
    ESP_LOGI(TAG, "Internal sensor disabled, using dummy values");
}

void sensor_manager_read(sensor_data_t *sensor)
{
    if (sensor == NULL) {
        return;
    }

    sensor->inside_temp = 24.0f;
    sensor->humidity = 45.0f;
    sensor->valid = true;

    ESP_LOGI(TAG, "Dummy internal sensor: inside=%.1fC humidity=%.1f%%RH",
             sensor->inside_temp, sensor->humidity);
}
