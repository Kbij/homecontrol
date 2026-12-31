-- Database of the heating server (kiosk.lan). Separate from HC_DB, which belongs to the GPS server.
-- Safe to run again: it never drops or changes an existing table.
-- A database made before Temperature.setTemperature existed also needs HC_HEATING_state.sql, once.
-- A database made before Room.ScheduleEnabled existed: run this again when RoomSchedule is missing, and always
-- HC_HEATING_schedule_days.sql, once. Do it before the new server starts: that server needs them.
-- Temperature.date and RoomHeaterState.date are in UTC.

CREATE DATABASE IF NOT EXISTS HC_HEATING DEFAULT CHARACTER SET utf8mb4;

-- Name NULL: not named yet. HeaterOutput (0..7) NULL: no relais connected.
CREATE TABLE IF NOT EXISTS HC_HEATING.Room (
  idRoom int NOT NULL AUTO_INCREMENT,
  Name varchar(45) DEFAULT NULL,
  RoomId varchar(45) CHARACTER SET ascii COLLATE ascii_bin NOT NULL,
  HeaterOutput tinyint unsigned DEFAULT NULL,
  SetTemperature decimal(4,1) NOT NULL DEFAULT 16.0,
  ScheduleEnabled tinyint(1) NOT NULL DEFAULT 1,
  PRIMARY KEY (idRoom),
  UNIQUE KEY RoomId_UNIQUE (RoomId),
  CONSTRAINT Room_HeaterOutput CHECK (HeaterOutput BETWEEN 0 AND 7),
  CONSTRAINT Room_SetTemperature CHECK (SetTemperature BETWEEN 10 AND 26)
);

-- The set temperature for each time of the week. minute: of the day, local time of the server.
-- days: bits, 1 is Monday, 64 is Sunday
CREATE TABLE IF NOT EXISTS HC_HEATING.RoomSchedule (
  idRoom int NOT NULL,
  minute smallint unsigned NOT NULL,
  setTemperature decimal(4,1) NOT NULL,
  days tinyint unsigned NOT NULL DEFAULT 127,
  PRIMARY KEY (idRoom, minute, days),
  CONSTRAINT RoomSchedule_Room FOREIGN KEY (idRoom) REFERENCES Room (idRoom),
  CONSTRAINT RoomSchedule_minute CHECK (minute < 1440),
  CONSTRAINT RoomSchedule_days CHECK (days BETWEEN 1 AND 127),
  CONSTRAINT RoomSchedule_setTemperature CHECK (setTemperature BETWEEN 10 AND 26)
);

-- sensorAddress: MAC address of the ESP32, 12 uppercase hex digits
CREATE TABLE IF NOT EXISTS HC_HEATING.TemperatureSensor (
  idTemperatureSensor int NOT NULL AUTO_INCREMENT,
  idRoom int NOT NULL,
  sensorAddress varchar(45) CHARACTER SET ascii COLLATE ascii_bin NOT NULL,
  calibration decimal(4,2) NOT NULL DEFAULT 0.00,
  PRIMARY KEY (idTemperatureSensor),
  UNIQUE KEY sensorAddress_UNIQUE (sensorAddress),
  CONSTRAINT TemperatureSensor_Room FOREIGN KEY (idRoom) REFERENCES Room (idRoom)
);

-- setTemperature, heater: state of the room after this measurement
CREATE TABLE IF NOT EXISTS HC_HEATING.Temperature (
  idTemperature bigint NOT NULL AUTO_INCREMENT,
  idSensor int NOT NULL,
  temperature decimal(4,2) NOT NULL,
  setTemperature decimal(4,1) DEFAULT NULL,
  heater tinyint(1) DEFAULT NULL,
  date datetime NOT NULL,
  PRIMARY KEY (idTemperature),
  KEY TempSearch (idSensor, date)
);

CREATE TABLE IF NOT EXISTS HC_HEATING.RoomHeaterState (
  idRoomHeaterState bigint NOT NULL AUTO_INCREMENT,
  idRoom int NOT NULL,
  heater tinyint(1) NOT NULL,
  date datetime NOT NULL,
  PRIMARY KEY (idRoomHeaterState),
  KEY HeaterSearch (idRoom, date)
);

-- Used by the existing protocol on port 5678, same structure as in HC_DB
CREATE TABLE IF NOT EXISTS HC_HEATING.Client (
  idClient int NOT NULL AUTO_INCREMENT,
  clientName varchar(45) COLLATE utf8mb4_bin DEFAULT NULL,
  lastMessage datetime DEFAULT NULL,
  batteryLevel int DEFAULT NULL,
  locationInterval int DEFAULT NULL,
  adminCode varchar(45) COLLATE utf8mb4_bin DEFAULT NULL,
  geofenceLat double DEFAULT NULL,
  geofenceLon double DEFAULT NULL,
  geofenceRadius double DEFAULT NULL,
  geofenceCreatedAt datetime DEFAULT NULL,
  geofenceUpdatedAt datetime DEFAULT NULL,
  PRIMARY KEY (idClient),
  UNIQUE KEY clientName_UNIQUE (clientName)
);

CREATE TABLE IF NOT EXISTS HC_HEATING.Location (
  idLocation int NOT NULL AUTO_INCREMENT,
  idClient int NOT NULL,
  latitude decimal(8,5) NOT NULL,
  longitude decimal(8,5) NOT NULL,
  accuracy int NOT NULL,
  timestamp datetime NOT NULL,
  PRIMARY KEY (idLocation),
  KEY idxLocation (idClient, timestamp)
);
