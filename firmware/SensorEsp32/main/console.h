// Keyboard input from the serial port (USB). Only use it from one task.
#pragma once

#include <cstddef>

namespace console {

// Installs the USB driver, call first.
void start();

// Waits for a key. Skips Enter and spaces.
char waitKey();

// Reads a line. Empty lines are skipped unless allowEmpty. secret: shows '*'.
// Returns false after Esc, or after 60 s without a key.
bool readLine(const char* prompt, char* out, size_t size, bool secret, bool allowEmpty);

}  // namespace console
