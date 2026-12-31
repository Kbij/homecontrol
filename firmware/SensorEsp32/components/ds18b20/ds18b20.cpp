#include "ds18b20.h"

#include <cstddef>
#include <cstdint>

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/gpio_ll.h"

namespace ds18b20 {
namespace {

const char* TAG = "ds18b20";

constexpr uint8_t kSkipRom = 0xCC;
constexpr uint8_t kConvertT = 0x44;
constexpr uint8_t kReadScratchpad = 0xBE;

constexpr size_t kScratchpadSize = 9;
constexpr uint32_t kConversionMs = 800;  // 12 bits: at most 750 ms

portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

// The pin is open drain: level 1 releases the line, the pull-up makes it high.
// The bit functions run from IRAM, a flash cache miss would disturb the timing.
// Interrupts are only disabled during the time critical part of a bit.

inline __attribute__((always_inline)) void setLine(gpio_num_t pin, uint32_t level)
{
    gpio_ll_set_level(&GPIO, pin, level);
}

inline __attribute__((always_inline)) bool getLine(gpio_num_t pin)
{
    return gpio_ll_get_level(&GPIO, pin) != 0;
}

esp_err_t IRAM_ATTR busReset(gpio_num_t pin)
{
    setLine(pin, 1);
    esp_rom_delay_us(10);
    if (!getLine(pin)) return ESP_ERR_INVALID_STATE;

    setLine(pin, 0);
    esp_rom_delay_us(480);

    portENTER_CRITICAL(&s_lock);
    setLine(pin, 1);
    esp_rom_delay_us(70);
    const bool present = !getLine(pin);
    portEXIT_CRITICAL(&s_lock);

    esp_rom_delay_us(410);
    if (!getLine(pin)) return ESP_ERR_INVALID_STATE;
    return present ? ESP_OK : ESP_ERR_NOT_FOUND;
}

void IRAM_ATTR writeBit(gpio_num_t pin, bool bit)
{
    portENTER_CRITICAL(&s_lock);
    setLine(pin, 0);
    esp_rom_delay_us(bit ? 6 : 60);
    setLine(pin, 1);
    portEXIT_CRITICAL(&s_lock);
    esp_rom_delay_us(bit ? 64 : 10);
}

bool IRAM_ATTR readBit(gpio_num_t pin)
{
    portENTER_CRITICAL(&s_lock);
    setLine(pin, 0);
    esp_rom_delay_us(3);
    setLine(pin, 1);
    // The sensor holds its bit until 15 us after the start of the slot
    esp_rom_delay_us(9);
    const bool bit = getLine(pin);
    portEXIT_CRITICAL(&s_lock);
    esp_rom_delay_us(55);
    return bit;
}

void writeByte(gpio_num_t pin, uint8_t value)
{
    for (int i = 0; i < 8; ++i) {
        writeBit(pin, (value >> i) & 1);
    }
}

uint8_t readByte(gpio_num_t pin)
{
    uint8_t value = 0;
    for (int i = 0; i < 8; ++i) {
        if (readBit(pin)) value |= 1 << i;
    }
    return value;
}

uint8_t crc8(const uint8_t* data, size_t length)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1) ? (crc >> 1) ^ 0x8C : crc >> 1;
        }
    }
    return crc;
}

esp_err_t decodeScratchpad(const uint8_t* data, float& temperature)
{
    if (crc8(data, kScratchpadSize - 1) != data[kScratchpadSize - 1]) return ESP_ERR_INVALID_CRC;

    // Only zeros has a valid CRC, but the low bits of the configuration register are always 1
    if ((data[4] & 0x9F) != 0x1F) return ESP_ERR_INVALID_RESPONSE;

    auto raw = static_cast<int16_t>((data[1] << 8) | data[0]);

    // 85 C with 0x0C in byte 6 is the power-on value: the sensor did not measure (e.g. power dip).
    // A real measurement of 85 C has 0x10 in byte 6.
    if (raw == 0x0550 && data[6] == 0x0C) return ESP_ERR_INVALID_RESPONSE;

    // The lowest bits are undefined when the sensor is configured for less than 12 bits
    const int unusedBits = 3 - ((data[4] >> 5) & 0x03);
    raw &= static_cast<int16_t>(~((1 << unusedBits) - 1));

    temperature = raw / 16.0f;
    return ESP_OK;
}

}  // namespace

esp_err_t init(gpio_num_t pin)
{
    ESP_RETURN_ON_FALSE(GPIO_IS_VALID_OUTPUT_GPIO(pin), ESP_ERR_INVALID_ARG, TAG, "invalid pin");

    // Release the line before the pin becomes an output
    ESP_RETURN_ON_ERROR(gpio_set_level(pin, 1), TAG, "set level failed");

    // The internal pull-up is too weak for the bus, it only avoids a floating line without a sensor
    gpio_config_t config = {};
    config.pin_bit_mask = 1ULL << pin;
    config.mode = GPIO_MODE_INPUT_OUTPUT_OD;
    config.pull_up_en = GPIO_PULLUP_ENABLE;
    return gpio_config(&config);
}

esp_err_t read(gpio_num_t pin, float& temperature)
{
    // No logging here: a missing sensor is reported by the caller
    esp_err_t err = busReset(pin);
    if (err != ESP_OK) return err;
    writeByte(pin, kSkipRom);
    writeByte(pin, kConvertT);
    vTaskDelay(pdMS_TO_TICKS(kConversionMs));

    err = busReset(pin);
    if (err != ESP_OK) return err;
    writeByte(pin, kSkipRom);
    writeByte(pin, kReadScratchpad);

    uint8_t scratchpad[kScratchpadSize];
    for (uint8_t& value : scratchpad) value = readByte(pin);
    return decodeScratchpad(scratchpad, temperature);
}

}  // namespace ds18b20
