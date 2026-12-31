// HTTP server of the sensor: POST of a .bin to /update installs new firmware (see update.ps1),
// GET /status shows how the sensor is doing.
// There is no authentication: only for a trusted home network.
#pragma once

namespace update {

// Starts the HTTP server on port 80 and the check of a freshly installed version.
// Wifi must be started first.
void start();

void printStatus();

}  // namespace update
