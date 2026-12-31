# SensorEsp32

Replacement of the Arduino remote sensor (`../Sensor`).
Reads a DS18B20 every 30 seconds and sends the temperature over wifi to the heating server.
The temperature is also reported on the serial port, even without wifi.

- Board: Seeed XIAO ESP32-C3
- Framework: ESP-IDF v5.5

## Wiring

| DS18B20 | XIAO ESP32-C3 |
|---------|---------------|
| GND     | GND           |
| DQ      | D5 (GPIO7)    |
| VDD     | 3V3           |

Place a 4k7 resistor between DQ and 3V3. Only one sensor on the data line is supported.

Connect the external antenna of the XIAO, without it the wifi range is very short.

## Wifi

Open the serial monitor and press `n`. Choose a network from the list and type the password. The sensor
stores them in its flash memory (NVS) and restarts. They stay after a firmware update, and are never in git.

| Key | Function |
|-----|----------|
| `s` | status: sensor id, server, wifi, host name and firmware |
| `n` | choose the wifi network (2.4 GHz only) |
| `r` | restart |
| `m` | menu |

The server is `kiosk.lan:5679`. Change it with `idf.py menuconfig`, menu `SensorEsp32`.

## Name in the network

The sensor gives its name to the router with DHCP: `heating-` and the last 6 digits of the sensor id, for
example `heating-f06a2c`. When the room has a name in HeatingAdmin, the sensor takes that name:
`Badkamer één` becomes `heating-badkamer-een`. The router sees the new name at the next DHCP renewal, or
after a restart of the sensor.

## Update over wifi

The sensor must be flashed once over USB. After that:

    idf.py build
    .\update.ps1 heating-living.lan

A damaged file or the firmware of another project is refused. When a new version has no wifi within
3 minutes, or restarts before it was connected for 20 seconds, the previous version comes back.
There is no password: every device in the home network can send an update.

`http://heating-living.lan/status` shows the wifi signal, the number of lost connections, the time since
the last restart and its reason. Better than -70 dBm is a good signal, below -80 dBm is unreliable.

## Build and run

Open this folder in VS Code with an ESP-IDF 5.5 terminal. Replace `COM4` by the port of the board:

    idf.py build
    idf.py -p COM4 flash monitor

The target (`esp32c3`) comes from `sdkconfig.defaults`. Exit the monitor with `Ctrl+]`.

## Structure

- `components/ds18b20`: driver for the sensor
- `main/main.cpp`: measures and sends, serial menu
- `main/console.cpp`: keyboard input from the serial port
- `main/wifi.cpp`: wifi connection
- `main/server_connection.cpp`: protocol with the server
- `main/hostname.cpp`: name in the network
- `main/update.cpp`: update over wifi

## Protocol

TCP port 5679, one JSON object per line:

    sensor: {"type":"temperature","sensorId":"A1B2C3D4E5F6","seq":17,"temperature":20.56}
    server: {"type":"ack","seq":17,"accepted":true,"name":"Living","setTemperature":20.5,"heaterOn":true}

The `sensorId` is the wifi MAC address. Every measurement keeps the heater on for a while, so a
measurement is never repeated or sent later. Without an `ack` within 10 seconds the sensor drops the
connection and starts again with a new measurement.
