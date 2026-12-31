// Name of the sensor in the network, sent to the router with DHCP.
#pragma once

#include <cstddef>

constexpr size_t kHostnameSize = 33;  // at most 32 characters

// Makes "heating-<name>" with only the characters that are allowed in a host name:
// "Badkamer één" becomes "heating-badkamer-een".
// Returns false when nothing usable is left of the name.
bool makeHostname(const char* name, char (&hostname)[kHostnameSize]);
