# Heating protocol (port 5679)

Internal protocol between the server, the ESP32 sensors and the Windows admin tool. There is no
authentication: **never make this port reachable from the internet.** The protocol of the Android app on port
5678 is separate and has not changed.

TCP, one JSON object per line, UTF-8, ends with `\n`, at most 64 kB. Ignore unknown types and unknown members.
Invalid JSON or a line that is too long closes the connection. The server closes a connection after 90 s without
messages. Times are Unix seconds (UTC), temperatures are in °C.

## Sensor

Sends a measurement every 30 s:

    {"type":"temperature","sensorId":"1CDBD4F06A2C","seq":17,"temperature":20.56}

`sensorId` is the wifi MAC address, 12 uppercase hex digits. The answer comes immediately, also when the database is
not available:

    {"type":"ack","seq":17,"accepted":true,"name":"Living","setTemperature":20.5,"heaterOn":true}

- `accepted` is false for values outside -20 to 50, so also for 85 (power-on value of the DS18B20).
- `name` is null without a name. `name` and `setTemperature` are null for the first measurement of a new sensor.
- **Every accepted measurement keeps the heating on for 120 s.** Only send a new, successful measurement. Never
  repeat an old value and never store measurements to send them later.
- No ack within 10 s: close the connection hard, drop that measurement, reconnect, and send a new measurement.
  At most one measurement may be waiting for its ack.
- A new connection with the same `sensorId` replaces the old one.

A new sensor automatically gets its own room, without name and without relais.

## Admin tool

| Request | Answer |
|---|---|
| `{"type":"subscribe"}` | `rooms`, and again after each change |
| `{"type":"setTemperature","roomId":"...","setTemperature":20.5}` | `rooms` or `error`. Limited to 10 to 26, steps of 0.1 |
| `{"type":"setRoom","roomId":"...","name":"Living","heaterOutput":0}` | `rooms` or `error` |
| `{"type":"history","requestId":1,"roomId":"...","minutes":1440}` | `history` |
| `{"type":"ping"}` (every 30 s) | `{"type":"pong"}` |

    {"type":"rooms","rooms":[{"roomId":"1CDBD4F06A2C","name":"Living","temperature":20.56,"ageSeconds":12,
      "setTemperature":20.5,"heaterOn":true,"heaterOutput":0,"learning":false}]}
    {"type":"history","requestId":1,"roomId":"...","points":[{"t":1798708800,"v":20.56,"s":20.5,"h":1}]}
    {"type":"error","message":"Unknown room"}

(Each message is one line; the example is split to make it readable.)

- `roomId` is an opaque text.
- `temperature` and `ageSeconds` are null without measurement, `name` without name, `heaterOutput` without relais.
- `heaterOn` is what the server asked the relais to do. It is always false without `heaterOutput`, and becomes false
  120 s after the last measurement.
- `learning`: the PID thermostat is still measuring how the room responds. It then switches on 0.15 below and off 0.15
  above the set temperature, for some hours up to 36 hours of heating.
- `setRoom`: a missing `name` or `heaterOutput` stays the same, null clears it. A name has 1 to 45 characters. An
  output (0 to 7) can only belong to one room.
- `history`: `minutes` is limited to 1 to 44640. At most 500 points, averaged. Empty for an unknown room.
  - `t`: time, `v`: measured temperature, `s`: set temperature.
  - `h`: part of the measurements in this point with the heater on, 0 to 1. Up to about 4 hours a point is one
    measurement, so `h` is 0 or 1; over a longer period it can be 0.4.
  - `s` and `h` are null for measurements from before the server stored them.
  - There are no points while a sensor is silent. The heater is off from 120 s after the last measurement.
- A set temperature that changes more than 0.5 works from the next measurement on. The PID thermostat handles a smaller
  change at its next cycle, 20 to 60 minutes at most.
