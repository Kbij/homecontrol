// SensorEsp32 - remote temperature sensor on an ESP32-C3, replaces the Arduino sensor.
// Reads a DS18B20 and sends the temperature over wifi to the heating server.

#include <cstdint>
#include <cstdio>

#include "console.h"
#include "ds18b20.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hostname.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "server_connection.h"
#include "update.h"
#include "wifi.h"

namespace {

const char* TAG = "sensor";

constexpr gpio_num_t kOneWire = GPIO_NUM_7;  // XIAO D5
constexpr uint32_t kIntervalMs = 30000;
constexpr uint32_t kRetryIntervalMs = 5000;  // after a failed measurement or transmission
constexpr uint32_t kTaskStackSize = 6144;

bool readTemperature(float& temperature)
{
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
    return err == ESP_OK;
}

char s_sensorId[13];  // wifi MAC address, set before the tasks start

void sensorTask(void*)
{
    static ServerConnection server;
    while (true) {
        // Connect before measuring, so that a measurement is never old when it is sent.
        // Without a connection it is only reported on the serial port.
        const bool connected =
            wifi::isConnected() && server.connect(CONFIG_SENSOR_SERVER_HOST, CONFIG_SENSOR_SERVER_PORT);

        float temperature = 0;
        const bool sent =
            readTemperature(temperature) && connected && server.sendTemperature(s_sensorId, temperature);

        // Without a room name the current host name stays
        char hostname[kHostnameSize];
        if (sent && makeHostname(server.roomName(), hostname)) wifi::setHostname(hostname);

        vTaskDelay(pdMS_TO_TICKS(sent ? kIntervalMs : kRetryIntervalMs));
    }
}

void printMenu()
{
    std::printf("\nSensorEsp32 %s\n"
                "  s: status\n"
                "  n: choose the wifi network\n"
                "  r: restart\n"
                "  m: this menu\n\n", s_sensorId);
}

// Menu on the serial port. The sensor keeps measuring in the meantime.
void menuTask(void*)
{
    printMenu();
    while (true) {
        switch (console::waitKey()) {
        case 's':
            std::printf("Sensor id: %s\nServer: %s:%d\n", s_sensorId, CONFIG_SENSOR_SERVER_HOST,
                        CONFIG_SENSOR_SERVER_PORT);
            wifi::printStatus();
            update::printStatus();
            break;
        case 'n':
            // Log messages would mix with the questions
            esp_log_level_set("*", ESP_LOG_NONE);
            if (wifi::configure()) {
                std::printf("Restarting...\n");
                vTaskDelay(pdMS_TO_TICKS(200));
                esp_restart();
            }
            esp_log_level_set("*", ESP_LOG_INFO);
            break;
        case 'r':
            esp_restart();
            break;
        default:
            printMenu();
            break;
        }
    }
}

void initNvs()
{
    // Contains the wifi network and the radio calibration
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void startTask(TaskFunction_t task, const char* name, UBaseType_t priority)
{
    ESP_ERROR_CHECK(xTaskCreate(task, name, kTaskStackSize, nullptr, priority, nullptr) == pdPASS
                        ? ESP_OK : ESP_ERR_NO_MEM);
}

}  // namespace

extern "C" void app_main()
{
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
    std::snprintf(s_sensorId, sizeof(s_sensorId), "%02X%02X%02X%02X%02X%02X",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    console::start();
    ESP_ERROR_CHECK(ds18b20::init(kOneWire));
    initNvs();
    char hostname[kHostnameSize];
    makeHostname(s_sensorId + 6, hostname);  // the first half of a MAC address is the manufacturer
    wifi::start(hostname);
    update::start();
    startTask(sensorTask, "sensor", 5);
    startTask(menuTask, "menu", 3);
}
