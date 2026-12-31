-- Adds the days of the week to the schedule, and a switch to disable it. Run once, before the new server starts. Only for
-- a database made before Room.ScheduleEnabled was in HC_HEATING.sql. The previous server also works with these columns.
-- HC_HEATING.sql can have made RoomSchedule with days already; then only the first statement is needed.

ALTER TABLE HC_HEATING.Room
  ADD COLUMN ScheduleEnabled tinyint(1) NOT NULL DEFAULT 1 AFTER SetTemperature;

ALTER TABLE HC_HEATING.RoomSchedule
  ADD COLUMN days tinyint unsigned NOT NULL DEFAULT 127,
  DROP PRIMARY KEY,
  ADD PRIMARY KEY (idRoom, minute, days),
  ADD CONSTRAINT RoomSchedule_days CHECK (days BETWEEN 1 AND 127);
