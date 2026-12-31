// Connection with the heating server: TCP, one JSON object per line.
#pragma once

#include <cstddef>
#include <cstdint>

class ServerConnection {
public:
    ServerConnection() = default;
    ~ServerConnection() { close(); }
    ServerConnection(const ServerConnection&) = delete;
    ServerConnection& operator=(const ServerConnection&) = delete;

    // Connects when there is no connection yet.
    bool connect(const char* host, uint16_t port);

    // Sends one measurement and waits for the acknowledgement of the server.
    // On failure the connection is closed and the measurement is lost: never send it again, the
    // server keeps the heater on for every measurement it receives.
    bool sendTemperature(const char* sensorId, float temperature);

    // Name of the room from the last acknowledgement that had one, empty when there was none yet.
    const char* roomName() const { return m_roomName; }

    // Drops the connection immediately, data that was not delivered yet is discarded.
    void close();

private:
    bool sendAll(const char* data, size_t length);
    bool waitForAck(uint32_t seq);
    bool readLine(int64_t deadlineUs);

    int m_socket = -1;
    uint32_t m_seq = 0;
    char m_roomName[64] = "";  // a longer name is cut off
    char m_line[512];         // last received line, zero terminated
    char m_received[512];     // received data that is not processed yet
    size_t m_receivedLength = 0;
};
