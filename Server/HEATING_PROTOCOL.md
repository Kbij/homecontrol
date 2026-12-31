# Heating protocol (ports 5679 and 5680)

Port 5679 is described first. The app uses port 5680, with a login: see the end.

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
| `{"type":"setSchedule","roomId":"...","schedule":[{"days":[1,2,3,4,5],"time":"06:30","setTemperature":21}]}` | `rooms` or `error` |
| `{"type":"setScheduleEnabled","roomId":"...","enabled":false}` | `rooms` or `error` |
| `{"type":"history","requestId":1,"roomId":"...","minutes":1440}` | `history` |
| `{"type":"ping"}` (every 30 s) | `{"type":"pong"}` |

    {"type":"rooms","rooms":[{"roomId":"1CDBD4F06A2C","name":"Living","temperature":20.56,"ageSeconds":12,
      "setTemperature":20.5,"heaterOn":true,"heaterOutput":0,"learning":false,
      "scheduleEnabled":true,"schedule":[{"days":[1,2,3,4,5],"time":"06:30","setTemperature":21},
      {"days":[1,2,3,4,5,6,7],"time":"22:30","setTemperature":17}]}]}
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
- `schedule`: the set temperature for each time of the week. Sorted by time; an empty list without schedule.
  - `time` is `HH:MM` (00:00 to 23:59) in the local time of the server. `days`: 1 is Monday, 7 is Sunday. The server always
    sends `days`; without `days` in `setSchedule`, the time is valid every day.
  - The same time can occur more than once, but not on the same day.
  - At each time the server changes `setTemperature` of the room. It stays valid until the next time in the schedule, also
    when that is some days later. A `setTemperature` from the admin tool or the app is valid until the next time too.
  - `setSchedule` replaces the complete schedule, and an empty list removes it: the set temperature then stays as it is.
    At most 50 times, 10 to 26 °C, rounded to 0.1. A schedule with an invalid value is refused completely.
  - A new schedule works immediately, but a manual set temperature is kept when the current period did not change.
  - After a restart the server uses the schedule again, also when the set temperature was changed manually.
- `scheduleEnabled`: false when the schedule is switched off, for example in summer. The server keeps the schedule, and it
  can still be changed. The set temperature stays as it is and can only be changed manually, so the heater can still
  switch on. After enabling, the schedule works immediately.
- `history`: `minutes` is limited to 1 to 44640. At most 500 points, averaged. Empty for an unknown room.
  - `t`: time, `v`: measured temperature, `s`: set temperature.
  - `h`: part of the measurements in this point with the heater on, 0 to 1. Up to about 4 hours a point is one
    measurement, so `h` is 0 or 1; over a longer period it can be 0.4.
  - `s` and `h` are null for measurements from before the server stored them.
  - There are no points while a sensor is silent. The heater is off from 120 s after the last measurement.
- A set temperature that changes more than 0.5 works from the next measurement on. The PID thermostat handles a smaller
  change at its next cycle, 20 to 60 minutes at most.

## App (port 5680)

For the phone app in `HeatingApp`. A separate port with a login, for the LAN or a VPN. The contents are signed but not
encrypted: **never make this port reachable from the internet.** Port 5679 stays the same, without login.

The login and the signatures are those of rgb-clock (`rgbclock/REMOTE_PROTOCOL.md`, "Aanmelden" and "Berichten na het
aanmelden"), protocol 1. HMAC is HMAC-SHA256, hex is lowercase, the password is used as UTF-8 bytes.

1. Server, directly after the connection: `{"type":"hello","protocol":1,"nonce":"<16 random bytes, hex>"}`
2. App: `{"type":"login","clientId":"<uuid>","nonce":"<16 random bytes, hex>","mac":"<hex HMAC(password, "client" + both)>"}`
   - `both` = `":" + nonce of the server + ":" + nonce of the app + ":" + clientId`
   - `clientId`: 1 to 64 letters, digits or `-`. A new login with the same `clientId` closes the old connection.
3. Server: `{"type":"welcome","mac":"<hex HMAC(password, "server" + both)>"}`
   - Wrong password: `{"type":"error","code":"wrong_password"}`, then close. Other mistakes: `invalid_login`.
4. From then on every line, in both directions, is `<mac> <JSON>` (64 hex characters and one space):
   - `session` = HMAC(password, "session" + both), 32 binary bytes
   - `mac` = hex HMAC(session, direction + number + ":" + JSON), over exactly the bytes on the line
   - direction `C` from the app, `S` from the server; number is a decimal counter per direction that starts at 0
   - A wrong `mac` closes the connection.

The login has to finish within 10 s, with at most 512 bytes per line until then. After it, the limits of port 5679 apply:
64 kB per line, and closed after 90 s without messages. The app sends a ping every 30 s.

The JSON is the same as for the admin tool. The app only uses `subscribe`, `setTemperature`, `setSchedule`,
`setScheduleEnabled` and `ping`; the server ignores other types on this port, and certainly `temperature`.

Test values: password `correct-horse-battery`, nonce of the server `000102030405060708090a0b0c0d0e0f`, nonce of the app
`f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff`, clientId `phone-1`:

| | Hex |
|---|---|
| `mac` in `login` | `dd7111f78d1000c6045962a181c0467204f5b1f9419a1165ddb188e837f81165` |
| `mac` in `welcome` | `dde0f1a6e8824f7372b0e15ed52c0f80b2d8632d44fb181a0c76971f3f019d9a` |
| `session` | `cec568661afab1dfdd74eb6a927bce8804372fe71e5d636adbb406b0b25448d3` |
| First line of the app, for `{"id":1,"cmd":"ping"}` | `4c2a745c5b7f4f3232c75fa9baf5244f7a0d2ee676de1b3b4d9dc726d82dfe4d` |

The server only opens this port with `--apppassword` in its configuration, of at least 12 characters.
