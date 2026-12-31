// Wifi station that keeps reconnecting in the background. The network is chosen on the serial
// port and stored in the flash memory (NVS) of the ESP32.
#pragma once

namespace wifi {

// Starts connecting to the stored network and returns immediately. NVS must be initialised first.
// defaultHostname is used until setHostname() has stored another name.
void start(const char* defaultHostname);

// Stores the name for the router. It is sent at the next DHCP renewal or restart.
void setHostname(const char* hostname);

// True when there is a connection with an IP address.
bool isConnected();

void printStatus();

struct Statistics {
    int rssi;           // dBm, 0 when not connected
    int disconnects;    // lost connections and failed attempts since the start
    int lastReason;     // of the last one, 0 when there was none
};
Statistics statistics();

// Asks for a network on the serial port. Returns true when it is stored: restart to use it.
bool configure();

}  // namespace wifi
