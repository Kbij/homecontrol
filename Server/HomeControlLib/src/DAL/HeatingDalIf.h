/*
 * HeatingDalIf.h
 *
 * Storage of the heating: rooms, sensors and measurements.
 */

#ifndef DAL_HEATINGDALIF_H_
#define DAL_HEATINGDALIF_H_
#include <ctime>
#include <string>
#include <vector>

namespace DalNs {

const int NO_HEATER_OUTPUT = -1;

const int ALL_DAYS = 0x7F;

struct SchedulePoint
{
	SchedulePoint(int minute, double setTemperature, int days = ALL_DAYS):
		Minute(minute), SetTemperature(setTemperature), Days(days) {};

	int Minute; // Of the day, local time: 0..1439
	double SetTemperature;
	int Days; // Bit 0 is Monday, bit 6 is Sunday
};

struct HeatingRoom
{
	std::string RoomId;
	bool HasName;
	std::string Name;
	int HeaterOutput; // 0..7, or NO_HEATER_OUTPUT
	double SetTemperature;
	std::vector<SchedulePoint> Schedule; // Sorted by time
	bool ScheduleEnabled;
};

struct HeatingSensor
{
	std::string SensorId;
	std::string RoomId;
	double Calibration;
};

struct HeatingConfig
{
	std::vector<HeatingRoom> Rooms;
	std::vector<HeatingSensor> Sensors;
};

struct TemperaturePoint
{
	time_t Timestamp;
	double Temperature;
	bool HasState; // false for measurements from before the state was stored
	double SetTemperature;
	double HeaterOn; // Part of the measurements with the heater on: 0..1
};

// All methods throw a std::exception on failure. Only used from one thread.
class HeatingDalIf
{
public:
	virtual ~HeatingDalIf() {};

	virtual HeatingConfig loadConfig() = 0;
	// Adds the sensor with a new room: without name and without relais
	virtual void addSensor(const std::string& sensorId) = 0;
	// Name and heater output
	virtual void saveRoom(const HeatingRoom& room) = 0;
	virtual void saveSetTemperature(const std::string& roomId, double setTemperature) = 0;
	// Replaces the complete schedule
	virtual void saveSchedule(const std::string& roomId, const std::vector<SchedulePoint>& schedule) = 0;
	virtual void saveScheduleEnabled(const std::string& roomId, bool enabled) = 0;
	// With the state of the room after this measurement
	virtual void writeTemperature(const std::string& sensorId, double temperature, double setTemperature, bool heaterOn,
								  time_t timestamp) = 0;
	virtual void writeHeaterState(const std::string& roomId, bool heaterOn, time_t timestamp) = 0;
	// Averaged to at most maxPoints
	virtual std::vector<TemperaturePoint> history(const std::string& roomId, int minutes, int maxPoints) = 0;
};

} /* namespace DalNs */

#endif /* DAL_HEATINGDALIF_H_ */
