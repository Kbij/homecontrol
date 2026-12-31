// Firmware update over wifi: HTTP POST of the .bin to /update (see update.ps1).
// There is no authentication: only for a trusted home network.
#pragma once

namespace update {

// Starts the HTTP server on port 80 and the check of a freshly installed version.
// Wifi must be started first.
void start();

void printStatus();

}  // namespace update
