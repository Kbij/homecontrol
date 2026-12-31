#include "server_connection.h"

#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <memory>

#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"

namespace {

const char* TAG = "server";

constexpr int kConnectTimeoutS = 5;
constexpr int64_t kAckTimeoutUs = 10 * 1000 * 1000;

// Waits until the socket is readable or writable. Returns false after the timeout.
bool waitForSocket(int socket, bool forWrite, int64_t timeoutUs)
{
    if (timeoutUs <= 0) return false;

    fd_set set;
    FD_ZERO(&set);
    FD_SET(socket, &set);
    timeval timeout = {};
    timeout.tv_sec = timeoutUs / 1000000;
    timeout.tv_usec = timeoutUs % 1000000;
    return select(socket + 1, forWrite ? nullptr : &set, forWrite ? &set : nullptr, nullptr, &timeout) > 0;
}

bool connectWithTimeout(int socket, const addrinfo& address)
{
    if (::connect(socket, address.ai_addr, address.ai_addrlen) == 0) return true;
    if (errno != EINPROGRESS) return false;
    if (!waitForSocket(socket, true, kConnectTimeoutS * 1000000LL)) {
        errno = ETIMEDOUT;
        return false;
    }

    int error = 0;
    socklen_t length = sizeof(error);
    if (getsockopt(socket, SOL_SOCKET, SO_ERROR, &error, &length) != 0) return false;
    errno = error;
    return error == 0;
}

}  // namespace

bool ServerConnection::connect(const char* host, uint16_t port)
{
    if (m_socket >= 0) return true;

    char service[6];
    std::snprintf(service, sizeof(service), "%u", static_cast<unsigned>(port));
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    if (getaddrinfo(host, service, &hints, &found) != 0 || found == nullptr) {
        ESP_LOGE(TAG, "Host name %s not found", host);
        return false;
    }
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> address(found, freeaddrinfo);

    m_receivedLength = 0;
    m_socket = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (m_socket < 0) {
        ESP_LOGE(TAG, "No socket available: errno %d", errno);
        return false;
    }

    // Linger with 0 seconds: close() resets the connection and discards unsent data
    const linger hardClose = {.l_onoff = 1, .l_linger = 0};
    if (setsockopt(m_socket, SOL_SOCKET, SO_LINGER, &hardClose, sizeof(hardClose)) != 0 ||
        fcntl(m_socket, F_SETFL, fcntl(m_socket, F_GETFL, 0) | O_NONBLOCK) != 0) {
        ESP_LOGE(TAG, "Socket configuration failed: errno %d", errno);
        close();
        return false;
    }

    if (!connectWithTimeout(m_socket, *address)) {
        ESP_LOGE(TAG, "Connecting to %s:%u failed: errno %d", host, static_cast<unsigned>(port), errno);
        close();
        return false;
    }
    ESP_LOGI(TAG, "Connected to %s:%u", host, static_cast<unsigned>(port));
    return true;
}

bool ServerConnection::sendTemperature(const char* sensorId, float temperature)
{
    if (m_socket < 0) return false;

    const uint32_t seq = ++m_seq;
    char message[128];
    const int length = std::snprintf(message, sizeof(message),
        "{\"type\":\"temperature\",\"sensorId\":\"%s\",\"seq\":%" PRIu32 ",\"temperature\":%.2f}\n",
        sensorId, seq, temperature);

    if (length > 0 && static_cast<size_t>(length) < sizeof(message) &&
        sendAll(message, length) && waitForAck(seq)) {
        return true;
    }
    ESP_LOGE(TAG, "Measurement %" PRIu32 " not acknowledged, closing the connection", seq);
    close();
    return false;
}

void ServerConnection::close()
{
    if (m_socket < 0) return;
    ::close(m_socket);
    m_socket = -1;
}

bool ServerConnection::sendAll(const char* data, size_t length)
{
    // Only one small message is sent at a time, so it fits in the send buffer of the connection.
    // When it does not, the connection is stuck.
    return send(m_socket, data, length, 0) == static_cast<ssize_t>(length);
}

bool ServerConnection::waitForAck(uint32_t seq)
{
    const int64_t deadline = esp_timer_get_time() + kAckTimeoutUs;
    while (readLine(deadline)) {
        const std::unique_ptr<cJSON, decltype(&cJSON_Delete)> json(cJSON_Parse(m_line), cJSON_Delete);
        const char* type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json.get(), "type"));
        if (type == nullptr || std::strcmp(type, "ack") != 0) continue;

        const cJSON* ackSeq = cJSON_GetObjectItemCaseSensitive(json.get(), "seq");
        if (!cJSON_IsNumber(ackSeq) || ackSeq->valuedouble != seq) continue;

        const char* name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json.get(), "name"));
        if (name != nullptr) std::snprintf(m_roomName, sizeof(m_roomName), "%s", name);

        if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json.get(), "accepted"))) {
            ESP_LOGI(TAG, "Measurement %" PRIu32 " accepted, heater %s", seq,
                     cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json.get(), "heaterOn")) ? "on" : "off");
        } else {
            ESP_LOGW(TAG, "Measurement %" PRIu32 " refused by the server", seq);
        }
        return true;
    }
    return false;
}

bool ServerConnection::readLine(int64_t deadlineUs)
{
    while (true) {
        if (const void* end = std::memchr(m_received, '\n', m_receivedLength)) {
            const size_t length = static_cast<const char*>(end) - m_received;
            std::memcpy(m_line, m_received, length);
            m_line[length] = '\0';
            m_receivedLength -= length + 1;
            std::memmove(m_received, m_received + length + 1, m_receivedLength);
            return true;
        }
        if (m_receivedLength == sizeof(m_received)) {
            ESP_LOGE(TAG, "Received line is too long");
            return false;
        }

        if (!waitForSocket(m_socket, false, deadlineUs - esp_timer_get_time())) return false;
        const ssize_t count = recv(m_socket, m_received + m_receivedLength, sizeof(m_received) - m_receivedLength, 0);
        if (count <= 0) return false;  // closed by the server, or an error
        m_receivedLength += count;
    }
}
