/*
 * HeatingDal.cpp
 */

#include "DAL/HeatingDal.h"
#include <iomanip>
#include <sstream>

namespace DalNs {

namespace
{
std::string number(double value)
{
	std::stringstream ss;
	ss << std::fixed << std::setprecision(2) << value;
	return ss.str();
}
}

HeatingDal::HeatingDal(const DbConfig& config):
	mConfig(config),
	mConnection()
{
}

DbRows HeatingDal::query(const std::string& statement)
{
	bool reused = (bool) mConnection;
	for (;;)
	{
		try
		{
			if (!mConnection)
			{
				mConnection.reset(new MySqlConnection(mConfig));
				// All dates are stored in UTC
				mConnection->query("SET time_zone = '+00:00'");
			}
			return mConnection->query(statement);
		}
		catch (const std::exception&)
		{
			mConnection.reset();
			// MySQL closes a connection that was idle for hours: try once more with a new one
			if (!reused) throw;
			reused = false;
		}
	}
}

HeatingConfig HeatingDal::loadConfig()
{
	HeatingConfig config;
	for (const auto& row: query("SELECT RoomId, Name, HeaterOutput, SetTemperature, ScheduleEnabled FROM Room ORDER BY idRoom"))
	{
		HeatingRoom room;
		room.RoomId = row[0].str();
		room.HasName = !row[1].isNull();
		room.Name = row[1].str();
		room.HeaterOutput = row[2].isNull() ? NO_HEATER_OUTPUT : (int) row[2];
		room.SetTemperature = row[3];
		room.ScheduleEnabled = (int) row[4] != 0;
		config.Rooms.push_back(room);
	}
	for (const auto& row: query("SELECT Room.RoomId, RoomSchedule.minute, RoomSchedule.setTemperature, RoomSchedule.days "
								"FROM RoomSchedule INNER JOIN Room ON Room.idRoom = RoomSchedule.idRoom ORDER BY RoomSchedule.minute, RoomSchedule.days"))
	{
		for (auto& room: config.Rooms)
		{
			if (room.RoomId == row[0].str()) room.Schedule.push_back(SchedulePoint(row[1], row[2], row[3]));
		}
	}
	for (const auto& row: query("SELECT TemperatureSensor.sensorAddress, Room.RoomId, TemperatureSensor.calibration "
								"FROM TemperatureSensor INNER JOIN Room ON Room.idRoom = TemperatureSensor.idRoom"))
	{
		config.Sensors.push_back({row[0].str(), row[1].str(), row[2]});
	}
	return config;
}

void HeatingDal::addSensor(const std::string& sensorId)
{
	const std::string id = quoteSql(sensorId);
	query("INSERT IGNORE INTO Room (RoomId) VALUES (" + id + ")");
	query("INSERT IGNORE INTO TemperatureSensor (idRoom, sensorAddress) SELECT idRoom, " + id + " FROM Room WHERE RoomId = " + id);
}

void HeatingDal::saveRoom(const HeatingRoom& room)
{
	query("UPDATE Room SET Name = " + (room.HasName ? quoteSql(room.Name) : std::string("NULL")) +
		  ", HeaterOutput = " + (room.HeaterOutput == NO_HEATER_OUTPUT ? std::string("NULL") : std::to_string(room.HeaterOutput)) +
		  " WHERE RoomId = " + quoteSql(room.RoomId));
}

void HeatingDal::saveSetTemperature(const std::string& roomId, double setTemperature)
{
	query("UPDATE Room SET SetTemperature = " + number(setTemperature) + " WHERE RoomId = " + quoteSql(roomId));
}

void HeatingDal::saveSchedule(const std::string& roomId, const std::vector<SchedulePoint>& schedule)
{
	// An error closes the connection, which also rolls back
	query("START TRANSACTION");
	query("DELETE RoomSchedule FROM RoomSchedule INNER JOIN Room ON Room.idRoom = RoomSchedule.idRoom WHERE Room.RoomId = " + quoteSql(roomId));
	for (const auto& point: schedule)
	{
		query("INSERT INTO RoomSchedule (idRoom, minute, setTemperature, days) SELECT idRoom, " + std::to_string(point.Minute) +
			  ", " + number(point.SetTemperature) + ", " + std::to_string(point.Days) + " FROM Room WHERE RoomId = " + quoteSql(roomId));
	}
	query("COMMIT");
}

void HeatingDal::saveScheduleEnabled(const std::string& roomId, bool enabled)
{
	query("UPDATE Room SET ScheduleEnabled = " + std::string(enabled ? "1" : "0") + " WHERE RoomId = " + quoteSql(roomId));
}

void HeatingDal::writeTemperature(const std::string& sensorId, double temperature, double setTemperature, bool heaterOn, time_t timestamp)
{
	query("INSERT INTO Temperature (idSensor, temperature, setTemperature, heater, date) SELECT idTemperatureSensor, " + number(temperature) +
		  ", " + number(setTemperature) + ", " + (heaterOn ? "1" : "0") +
		  ", FROM_UNIXTIME(" + std::to_string((long long) timestamp) + ") FROM TemperatureSensor WHERE sensorAddress = " + quoteSql(sensorId));
}

void HeatingDal::writeHeaterState(const std::string& roomId, bool heaterOn, time_t timestamp)
{
	query("INSERT INTO RoomHeaterState (idRoom, heater, date) SELECT idRoom, " + std::string(heaterOn ? "1" : "0") +
		  ", FROM_UNIXTIME(" + std::to_string((long long) timestamp) + ") FROM Room WHERE RoomId = " + quoteSql(roomId));
}

std::vector<TemperaturePoint> HeatingDal::history(const std::string& roomId, int minutes, int maxPoints)
{
	// The period can start and end in the middle of a bucket, which gives one extra
	const int bucket = minutes * 60 / (maxPoints - 1) + 1;
	std::vector<TemperaturePoint> result;
	for (const auto& row: query(
			"SELECT MIN(UNIX_TIMESTAMP(Temperature.date)), AVG(Temperature.temperature), "
			"AVG(Temperature.setTemperature), AVG(Temperature.heater) FROM Temperature "
			"INNER JOIN TemperatureSensor ON TemperatureSensor.idTemperatureSensor = Temperature.idSensor "
			"INNER JOIN Room ON Room.idRoom = TemperatureSensor.idRoom "
			"WHERE Room.RoomId = " + quoteSql(roomId) +
			" AND Temperature.date >= UTC_TIMESTAMP() - INTERVAL " + std::to_string(minutes) + " MINUTE "
			"GROUP BY FLOOR(UNIX_TIMESTAMP(Temperature.date) / " + std::to_string(bucket) + ") ORDER BY 1"))
	{
		const bool hasState = !row[2].isNull() && !row[3].isNull();
		result.push_back({(time_t) (int64_t) row[0], row[1], hasState, hasState ? (double) row[2] : 0, hasState ? (double) row[3] : 0});
	}
	return result;
}

} /* namespace DalNs */
