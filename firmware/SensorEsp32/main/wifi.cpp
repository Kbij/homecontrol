#include "wifi.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "console.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hostname.h"
#include "nvs.h"

namespace wifi {
namespace {

const char* TAG = "wifi";
constexpr uint64_t kRetryUs = 5 * 1000 * 1000;

struct Network {
    char ssid[33];
    char password[64];
};

Network s_network{};
char s_hostname[kHostnameSize] = "";
esp_netif_t* s_netif = nullptr;
esp_timer_handle_t s_retryTimer = nullptr;
std::atomic<bool> s_connected{false};
std::atomic<int> s_disconnects{0};
std::atomic<int> s_lastReason{0};
std::atomic<bool> s_configuring{false};  // no reconnecting: a scan fails while connecting

// WPA needs 8 to 63 characters. A stored value must never make esp_wifi_set_config() fail, that
// would restart the ESP32 over and over.
bool isValidPassword(const char* password)
{
    const size_t length = strlen(password);
    return length == 0 || (length >= 8 && length <= 63);
}

// One blob, so the name and the password always belong together
bool load(Network& network)
{
    nvs_handle_t handle;
    if (nvs_open("wifi", NVS_READONLY, &handle) != ESP_OK) return false;
    size_t size = sizeof(network);
    const bool ok = nvs_get_blob(handle, "network", &network, &size) == ESP_OK && size == sizeof(network);
    nvs_close(handle);
    if (!ok) return false;
    network.ssid[sizeof(network.ssid) - 1] = '\0';
    network.password[sizeof(network.password) - 1] = '\0';
    return network.ssid[0] != '\0' && isValidPassword(network.password);
}

esp_err_t save(const Network& network)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("wifi", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(handle, "network", &network, sizeof(network));
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

bool loadHostname()
{
    nvs_handle_t handle;
    if (nvs_open("wifi", NVS_READONLY, &handle) != ESP_OK) return false;
    size_t size = sizeof(s_hostname);
    const bool ok = nvs_get_str(handle, "hostname", s_hostname, &size) == ESP_OK && s_hostname[0] != '\0';
    nvs_close(handle);
    return ok;
}

esp_err_t saveHostname()
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("wifi", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_str(handle, "hostname", s_hostname);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

void connectToStoredNetwork()
{
    if (s_network.ssid[0] != '\0' && !s_configuring) esp_wifi_connect();
}

void onWifiEvent(void*, esp_event_base_t, int32_t id, void* data)
{
    if (id == WIFI_EVENT_STA_START) {
        connectToStoredNetwork();
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        if (s_configuring) return;
        // 201 = network not found, 15 or 204 = usually a wrong password
        const auto* event = static_cast<const wifi_event_sta_disconnected_t*>(data);
        s_lastReason = event->reason;
        ++s_disconnects;
        ESP_LOGW(TAG, "Not connected to '%s' (reason %d), trying again in 5 s", s_network.ssid, event->reason);
        esp_timer_stop(s_retryTimer);
        esp_timer_start_once(s_retryTimer, kRetryUs);
    }
}

void onIpEvent(void*, esp_event_base_t, int32_t id, void* data)
{
    if (id == IP_EVENT_STA_GOT_IP) {
        const auto* event = static_cast<const ip_event_got_ip_t*>(data);
        ESP_LOGI(TAG, "Connected, IP address " IPSTR, IP2STR(&event->ip_info.ip));
        s_connected = true;
    } else if (id == IP_EVENT_STA_LOST_IP) {
        s_connected = false;
    }
}

// Nearby networks, strongest first, each name once. Hidden networks are left out.
std::vector<wifi_ap_record_t> scan()
{
    esp_err_t err = ESP_FAIL;
    for (int i = 0; i < 5; ++i) {  // a connection attempt may still be stopping
        err = esp_wifi_scan_start(nullptr, true);
        if (err != ESP_ERR_WIFI_STATE) break;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    uint16_t count = 30;
    std::vector<wifi_ap_record_t> found(count);
    if (err == ESP_OK) err = esp_wifi_scan_get_ap_records(&count, found.data());
    if (err != ESP_OK) {
        printf("Scan failed: %s\n", esp_err_to_name(err));
        return {};
    }
    found.resize(count);
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.rssi > b.rssi; });

    std::vector<wifi_ap_record_t> networks;
    for (const auto& ap : found) {
        const bool known = std::any_of(networks.begin(), networks.end(), [&ap](const auto& other) {
            return strcmp(reinterpret_cast<const char*>(ap.ssid), reinterpret_cast<const char*>(other.ssid)) == 0;
        });
        if (ap.ssid[0] != '\0' && !known) networks.push_back(ap);
    }
    return networks;
}

void printNetworks(const std::vector<wifi_ap_record_t>& networks)
{
    for (size_t i = 0; i < networks.size(); ++i) {
        printf("%3u: ", static_cast<unsigned>(i + 1));
        // Anyone nearby picks these names: no control characters to the terminal
        for (const uint8_t* p = networks[i].ssid; *p; ++p) putchar(*p < ' ' || *p == 127 ? '?' : *p);
        printf(" (%d dBm%s)\n", networks[i].rssi, networks[i].authmode == WIFI_AUTH_OPEN ? ", open" : "");
    }
    if (networks.empty()) printf("No networks found\n");
}

bool askPassword(Network& network)
{
    while (console::readLine("Password (empty = open network): ", network.password,
                             sizeof(network.password), true, true)) {
        if (isValidPassword(network.password)) return true;
        printf("A password has 8 to 63 characters\n");
    }
    return false;
}

// Returns false when the user cancels
bool chooseNetwork(Network& network)
{
    while (true) {
        printf("\nScanning (2.4 GHz)...\n");
        const auto networks = scan();
        printNetworks(networks);
        printf("  0: type the name (hidden network)\n  r: scan again\nEsc: cancel\n");

        while (true) {
            char input[4];
            if (!console::readLine("Choice + Enter: ", input, sizeof(input), false, false)) return false;
            if (strcmp(input, "r") == 0) break;
            if (strcmp(input, "0") == 0) {
                return console::readLine("Network name: ", network.ssid, sizeof(network.ssid), false, false) &&
                       askPassword(network);
            }

            char* end = nullptr;
            const long number = strtol(input, &end, 10);
            if (*end != '\0' || number < 1 || number > static_cast<long>(networks.size())) {
                printf("Not in the list\n");
                continue;
            }
            const auto& ap = networks[number - 1];
            memcpy(network.ssid, ap.ssid, sizeof(network.ssid));
            return ap.authmode == WIFI_AUTH_OPEN || askPassword(network);
        }
    }
}

}  // namespace

void start(const char* defaultHostname)
{
    if (!loadHostname()) snprintf(s_hostname, sizeof(s_hostname), "%s", defaultHostname);
    if (!load(s_network)) {
        s_network = Network{};
        ESP_LOGW(TAG, "No network stored: press n to choose one");
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_netif = esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(esp_netif_set_hostname(s_netif, s_hostname));

    esp_timer_create_args_t timer = {};
    timer.callback = [](void*) { connectToStoredNetwork(); };
    timer.name = "wifi_retry";
    ESP_ERROR_CHECK(esp_timer_create(&timer, &s_retryTimer));

    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onWifiEvent, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, onIpEvent, nullptr));

    // The fields may use their full size, a terminating zero is not required
    wifi_config_t config = {};
    memcpy(config.sta.ssid, s_network.ssid, strlen(s_network.ssid));
    memcpy(config.sta.password, s_network.password, strlen(s_network.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
    // Without a stored network the radio is only used to scan
    ESP_ERROR_CHECK(esp_wifi_start());
    // With modem sleep the sensor misses packets. It has a power supply, so keep the radio on.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
}

void setHostname(const char* hostname)
{
    if (strcmp(hostname, s_hostname) == 0) return;

    snprintf(s_hostname, sizeof(s_hostname), "%s", hostname);
    esp_err_t err = saveHostname();
    if (err == ESP_OK) err = esp_netif_set_hostname(s_netif, s_hostname);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Name in the network becomes '%s' at the next DHCP renewal or restart", s_hostname);
    } else {
        ESP_LOGE(TAG, "Setting the host name failed: %s", esp_err_to_name(err));
    }
}

bool isConnected()
{
    return s_connected;
}

void printStatus()
{
    printf("Host name: %s\n", s_hostname);
    esp_netif_ip_info_t ip = {};
    wifi_ap_record_t ap = {};
    if (s_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK && esp_netif_get_ip_info(s_netif, &ip) == ESP_OK) {
        printf("Wifi: '%s', IP address " IPSTR ", %d dBm\n", s_network.ssid, IP2STR(&ip.ip), ap.rssi);
    } else if (s_network.ssid[0] != '\0') {
        printf("Wifi: not connected to '%s'\n", s_network.ssid);
    } else {
        printf("Wifi: no network stored, press n to choose one\n");
    }
}

Statistics statistics()
{
    wifi_ap_record_t ap = {};
    const bool known = s_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    return {known ? ap.rssi : 0, s_disconnects, s_lastReason};
}

bool configure()
{
    s_configuring = true;
    if (!s_connected) {
        esp_timer_stop(s_retryTimer);
        esp_wifi_disconnect();
    }

    Network network = {};
    const bool chosen = chooseNetwork(network);

    s_configuring = false;
    if (!s_connected) connectToStoredNetwork();
    if (!chosen) {
        printf("Cancelled\n");
        return false;
    }
    const esp_err_t err = save(network);
    if (err != ESP_OK) {
        printf("Not saved: %s\n", esp_err_to_name(err));
        return false;
    }
    printf("Saved\n");
    return true;
}

}  // namespace wifi
