#include "update.h"

#include <cstdio>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "wifi.h"

#if !CONFIG_PARTITION_TABLE_CUSTOM || !CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "sdkconfig is from before the update over wifi: delete the file sdkconfig and build again"
#endif

namespace update {
namespace {

const char* TAG = "update";
constexpr int kTrialSeconds = 180;  // a new version must be on the network by then

esp_err_t reply(httpd_req_t* req, const char* status, const char* text)
{
    ESP_LOGI(TAG, "%s", text);
    httpd_resp_set_status(req, status);
    httpd_resp_sendstr(req, text);
    return ESP_FAIL;  // closes the connection, also when the upload was not read to the end
}

void restartTask(void*)
{
    vTaskDelay(pdMS_TO_TICKS(1000));  // lets the HTTP answer go out
    esp_restart();
}

esp_err_t onUpdate(httpd_req_t* req)
{
    // A web page can't send this type to another host without permission, so a malicious web page
    // in a browser in the home network can't install firmware
    char type[32] = "";
    httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof(type));
    if (strcmp(type, "application/octet-stream") != 0) {
        return reply(req, "415 Unsupported Media Type", "Use Content-Type application/octet-stream\n");
    }

    const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
    if (!slot || req->content_len == 0 || req->content_len > slot->size) {
        return reply(req, "400 Bad Request", "No file, or file too large\n");
    }
    ESP_LOGI(TAG, "Receiving %u bytes into %s", static_cast<unsigned>(req->content_len), slot->label);

    esp_ota_handle_t ota = 0;
    esp_err_t err = esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota);
    if (err != ESP_OK) return reply(req, "500 Internal Server Error", esp_err_to_name(err));

    static char buf[2048];  // the server handles one request at a time
    size_t left = req->content_len;
    int timeouts = 0;
    while (left > 0) {
        const int n = httpd_req_recv(req, buf, left < sizeof(buf) ? left : sizeof(buf));
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 6) continue;
        if (n <= 0) {
            esp_ota_abort(ota);
            return reply(req, "400 Bad Request", "Upload interrupted, nothing changed\n");
        }
        timeouts = 0;
        err = esp_ota_write(ota, buf, n);
        if (err != ESP_OK) {
            esp_ota_abort(ota);
            return reply(req, "400 Bad Request", "Not a valid firmware file, nothing changed\n");
        }
        left -= n;
    }
    err = esp_ota_end(ota);  // verifies the checksum of the whole image
    if (err != ESP_OK) return reply(req, "400 Bad Request", "File is damaged, nothing changed\n");

    esp_app_desc_t desc;
    if (esp_ota_get_partition_description(slot, &desc) != ESP_OK ||
        strcmp(desc.project_name, esp_app_get_description()->project_name) != 0) {
        return reply(req, "400 Bad Request", "Firmware of another project, nothing changed\n");
    }
    err = esp_ota_set_boot_partition(slot);
    if (err != ESP_OK) return reply(req, "500 Internal Server Error", esp_err_to_name(err));

    ESP_LOGI(TAG, "Update OK, restarting");
    httpd_resp_sendstr(req, "Update OK, restarting\n");
    xTaskCreate(restartTask, "restart", 2048, nullptr, 5, nullptr);
    return ESP_OK;
}

esp_err_t onStatus(httpd_req_t* req)
{
    const wifi::Statistics wifi = wifi::statistics();
    const esp_app_desc_t* app = esp_app_get_description();
    char text[256];
    // Reset reasons: 1 = power on, 3 = restart by the firmware, 4 to 7 = crash or watchdog, 9 = power dip
    snprintf(text, sizeof(text),
             "uptime: %lld s\nreset reason: %d\nwifi rssi: %d dBm\nwifi disconnects: %d (last reason %d)\n"
             "firmware: %s %s in %s\n",
             esp_timer_get_time() / 1000000, static_cast<int>(esp_reset_reason()), wifi.rssi, wifi.disconnects,
             wifi.lastReason, app->date, app->time, esp_ota_get_running_partition()->label);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, text);
}

bool onTrial()
{
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
           state == ESP_OTA_IMG_PENDING_VERIFY;
}

// Keeps a new version only if it is still reachable for the next update. A crash or
// reset during the trial also brings the previous version back (bootloader rollback).
void trialTask(void*)
{
    int online = 0;
    for (int s = 0; s < kTrialSeconds; ++s) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        online = wifi::isConnected() ? online + 1 : 0;
        if (online >= 20) {
            esp_ota_mark_app_valid_cancel_rollback();
            ESP_LOGI(TAG, "New version works, kept");
            vTaskDelete(nullptr);
        }
    }
    ESP_LOGE(TAG, "New version has no network, going back to the previous one");
    esp_ota_mark_app_invalid_rollback_and_reboot();
    vTaskDelete(nullptr);  // only reached if there is no previous version
}

}  // namespace

void start()
{
    httpd_handle_t server = nullptr;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    cfg.max_open_sockets = 2;
    cfg.lru_purge_enable = true;
    const esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP server failed: %s", esp_err_to_name(err));
        return;  // stays on trial, so the previous version comes back at the next reset
    }
    httpd_uri_t uri{};
    uri.uri = "/update";
    uri.method = HTTP_POST;
    uri.handler = onUpdate;
    httpd_register_uri_handler(server, &uri);
    uri.uri = "/status";
    uri.method = HTTP_GET;
    uri.handler = onStatus;
    httpd_register_uri_handler(server, &uri);

    if (onTrial()) xTaskCreate(trialTask, "trial", 3072, nullptr, 2, nullptr);
}

void printStatus()
{
    const esp_app_desc_t* d = esp_app_get_description();
    printf("Firmware: %s %s in %s%s\n", d->date, d->time,
           esp_ota_get_running_partition()->label, onTrial() ? " (on trial)" : "");
}

}  // namespace update
