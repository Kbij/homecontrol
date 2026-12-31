// Driver for a single, externally powered DS18B20 on its own data pin.
// An external 4k7 pull-up between the data pin and 3V3 is required.
#pragma once

#include "driver/gpio.h"
#include "esp_err.h"

namespace ds18b20 {

// Configures the data pin. Call once before read().
esp_err_t init(gpio_num_t pin);

// Starts a measurement, waits for it (about 0.8 s) and reads the result in degrees Celsius.
// The temperature is only written when ESP_OK is returned. Errors:
//  ESP_ERR_NOT_FOUND         no sensor responds
//  ESP_ERR_INVALID_STATE     the data line is stuck low
//  ESP_ERR_INVALID_CRC       the received data is corrupt
//  ESP_ERR_INVALID_RESPONSE  the data is not a completed DS18B20 measurement
esp_err_t read(gpio_num_t pin, float& temperature);

}  // namespace ds18b20
