// Only with -dbserver, on an empty test database made with SQL/HC_HEATING.sql
#include "CommObjects/GpsLocation.h"
#include "DAL/HeatingDal.h"
#include "DAL/HomeControlDal.h"
#include "DAL/ObjectWriter.h"
#include "gtest/gtest.h"
#include <gflags/gflags.h>

DECLARE_string(dbserver);
DECLARE_int32(dbport);
DECLARE_string(dbname);
DECLARE_string(dbuser);
DECLARE_string(dbpassword);

namespace
{
DalNs::DbConfig config()
{
	return {FLAGS_dbserver, FLAGS_dbport, FLAGS_dbname, FLAGS_dbuser, FLAGS_dbpassword};
}
const std::string SENSOR = "1CDBD4F06A2C";
}

TEST(Database, Heating)
{
	DalNs::HeatingDal dal(config());
	dal.addSensor(SENSOR);
	dal.addSensor(SENSOR);
	DalNs::HeatingConfig loaded = dal.loadConfig();
	ASSERT_EQ(1u, loaded.Rooms.size());
	ASSERT_EQ(1u, loaded.Sensors.size());
	EXPECT_FALSE(loaded.Rooms[0].HasName);
	EXPECT_EQ(DalNs::NO_HEATER_OUTPUT, loaded.Rooms[0].HeaterOutput);
	EXPECT_EQ(16, loaded.Rooms[0].SetTemperature);

	DalNs::HeatingRoom room = loaded.Rooms[0];
	room.HasName = true;
	room.Name = "Koen's café \\ \"1\"";
	room.HeaterOutput = 0;
	dal.saveRoom(room);
	dal.saveSetTemperature(SENSOR, 21.5);
	loaded = dal.loadConfig();
	EXPECT_EQ(room.Name, loaded.Rooms[0].Name);
	EXPECT_EQ(0, loaded.Rooms[0].HeaterOutput);
	EXPECT_EQ(21.5, loaded.Rooms[0].SetTemperature);

	const time_t now = time(nullptr);
	for (int i = 0; i < 1200; ++i) dal.writeTemperature(SENSOR, 20 + i % 2, 21.5, i < 600, now - i * 60);
	dal.writeHeaterState(SENSOR, true, now);
	auto points = dal.history(SENSOR, 1440, 500);
	EXPECT_LE(points.size(), 500u);
	EXPECT_GT(points.size(), 390u);
	EXPECT_NEAR(now - 1199 * 60, points.front().Timestamp, 1);
	EXPECT_NEAR(now, points.back().Timestamp, 180);
	EXPECT_NEAR(20.5, points[10].Temperature, 0.51);
	EXPECT_NEAR(60, dal.history(SENSOR, 60, 500).size(), 1);
	EXPECT_TRUE(points.back().HasState);
	EXPECT_EQ(21.5, points.back().SetTemperature);
	EXPECT_EQ(1, points.back().HeaterOn);
	EXPECT_EQ(0, points.front().HeaterOn);

	// Measurements from before the state was stored
	DalNs::MySqlConnection(config()).query("UPDATE Temperature SET setTemperature = NULL, heater = NULL");
	EXPECT_FALSE(dal.history(SENSOR, 60, 500).front().HasState);
	EXPECT_TRUE(dal.history("x' OR '1'='1", 60, 500).empty());
}

TEST(Database, ClientsAndLocations)
{
	DalNs::ObjectWriter writer(config());
	DalNs::HomeControlDal dal(config());
	const std::string name = "O'Phone";
	writer.clientConnected(name);
	CommNs::GpsLocation location(R"({"Accuracy":22,"Latitude":51.0535982,"Longitude":3.6440348,"TimeStamp":"\/Date(1459800687043+0200)\/"})");
	writer.receiveObject(name, &location);
	EXPECT_EQ(std::vector<std::string>({name}), dal.allClientNames());
	EXPECT_EQ(0, dal.locationInterval(name));
	EXPECT_EQ("", dal.adminCode(name));
	EXPECT_NEAR(time(nullptr), dal.lastMessage(name), 5);
	EXPECT_GT(dal.findDevice(name), 0);
	EXPECT_EQ(1u, dal.locationHistory(name, 60 * 24 * 365 * 30).size());
	EXPECT_FALSE(dal.geofence(name).Active);
	dal.updateGeofence(name, 51.05, 3.64, 100);
	EXPECT_TRUE(dal.geofence(name).Active);
	EXPECT_EQ(100, dal.geofence(name).RadiusMeters);
	dal.clearGeofence(name);
	EXPECT_FALSE(dal.geofence(name).Active);
}

TEST(Database, WrongPasswordThrows)
{
	DalNs::DbConfig wrong = config();
	wrong.Password = "wrong";
	EXPECT_THROW(DalNs::MySqlConnection connection(wrong), std::runtime_error);
}
