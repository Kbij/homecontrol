// SensorEsp32 - remote temperature sensor on an ESP32-C3, replaces the Arduino sensor.
// Test version: reads a DS18B20 and reports the temperature on the serial port (USB).

#include "ds18b20.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

const char* TAG = "sensor";

constexpr gpio_num_t kOneWire = GPIO_NUM_7;  // XIAO D5
constexpr uint32_t kIntervalMs = 5000;

void reportTemperature()
{
    float temperature = 0;
    const esp_err_t err = ds18b20::read(kOneWire, temperature);

    switch (err) {
    case ESP_OK:
        ESP_LOGI(TAG, "Temperature: %.2f C", temperature);
        break;
    case ESP_ERR_NOT_FOUND:
        ESP_LOGE(TAG, "No DS18B20 found on D5 (GPIO%d): check the wiring", kOneWire);
        break;
    case ESP_ERR_INVALID_STATE:
        ESP_LOGE(TAG, "Data line D5 (GPIO%d) stays low: check for a short circuit and the 4k7 pull-up", kOneWire);
        break;
    default:
        ESP_LOGE(TAG, "Error reading the DS18B20: %s", esp_err_to_name(err));
        break;
    }
}

}  // namespace

extern "C" void app_main()
{
    ESP_ERROR_CHECK(ds18b20::init(kOneWire));

    while (true) {
        reportTemperature();
        vTaskDelay(pdMS_TO_TICKS(kIntervalMs));
    }
}
