-- Adds the state of the room to each measurement, for the graph in the admin tool. Run once, before the new server
-- starts. Only for a database made before these columns were in HC_HEATING.sql. Older measurements keep NULL.

ALTER TABLE HC_HEATING.Temperature
  ADD COLUMN setTemperature decimal(4,1) DEFAULT NULL AFTER temperature,
  ADD COLUMN heater tinyint(1) DEFAULT NULL AFTER setTemperature;
