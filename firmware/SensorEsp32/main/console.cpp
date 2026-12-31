#include "console.h"

#include <cstdio>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

namespace console {
namespace {

constexpr char kEsc = 27;
constexpr char kDelete = 127;

bool readKey(char& key, TickType_t timeout)
{
    return usb_serial_jtag_read_bytes(&key, 1, timeout) == 1;
}

}  // namespace

void start()
{
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    usb_serial_jtag_vfs_use_driver();
}

char waitKey()
{
    char key = 0;
    while (!readKey(key, portMAX_DELAY) || key <= ' ' || key >= kDelete) {}
    return key;
}

bool readLine(const char* prompt, char* out, size_t size, bool secret, bool allowEmpty)
{
    printf("%s", prompt);
    fflush(stdout);

    size_t length = 0;
    bool ok = false;
    char key = 0;
    while (readKey(key, pdMS_TO_TICKS(60 * 1000))) {
        if (key == kEsc) break;
        if (key == '\r' || key == '\n') {
            if (length == 0 && !allowEmpty) continue;
            ok = true;
            break;
        }
        if (key == '\b' || key == kDelete) {
            if (length > 0) {
                --length;
                printf("\b \b");
            }
        } else if (static_cast<unsigned char>(key) >= ' ') {
            if (length + 1 >= size) {  // refuse instead of silently cutting it off
                printf("\nToo long (max %u)", static_cast<unsigned>(size - 1));
                break;
            }
            out[length++] = key;
            putchar(secret ? '*' : key);
        }
        fflush(stdout);
    }
    out[length] = '\0';
    // Swallow what is left, such as the LF of a CR LF or the rest of a line that was too long
    while (readKey(key, pdMS_TO_TICKS(100))) {}
    printf("\n");
    return ok;
}

}  // namespace console
