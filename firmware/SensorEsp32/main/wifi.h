// Wifi station that keeps reconnecting in the background. The network is chosen on the serial
// port and stored in the flash memory (NVS) of the ESP32.
#pragma once

namespace wifi {

// Starts connecting to the stored network and returns immediately. NVS must be initialised first.
void start();

// True when there is a connection with an IP address.
bool isConnected();

void printStatus();

// Asks for a network on the serial port. Returns true when it is stored: restart to use it.
bool configure();

}  // namespace wifi
