# SensorEsp32

Test project for the replacement of the Arduino remote sensor (`../Sensor`).
Reads a DS18B20 every 5 to 6 seconds and reports the temperature on the serial port. No wifi yet.

- Board: Seeed XIAO ESP32-C3
- Framework: ESP-IDF v5.5

## Wiring

| DS18B20 | XIAO ESP32-C3 |
|---------|---------------|
| GND     | GND           |
| DQ      | D5 (GPIO7)    |
| VDD     | 3V3           |

Place a 4k7 resistor between DQ and 3V3. Only one sensor on the data line is supported.

## Build and run

Open this folder in VS Code with an ESP-IDF 5.5 terminal. Replace `COM4` by the port of the board:

    idf.py build
    idf.py -p COM4 flash monitor

The target (`esp32c3`) comes from `sdkconfig.defaults`. Exit the monitor with `Ctrl+]`.

## Structure

- `components/ds18b20`: driver for the sensor
- `main`: application
