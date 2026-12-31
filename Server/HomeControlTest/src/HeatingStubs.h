#ifndef HEATINGSTUBS_H_
#define HEATINGSTUBS_H_
#include "DAL/HeatingDalIf.h"
#include "Logic/HeaterListenerIf.h"
#include <atomic>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// Database in memory
class HeatingDalStub: public DalNs::HeatingDalIf
{
public:
	HeatingDalStub(): mFail(false), mSaved(0) {};

	void addRoom(const std::string& id, int output, double setTemperature)
	{
		mConfig.Rooms.push_back({id, false, "", output, setTemperature, {}, true});
		mConfig.Sensors.push_back({id, id, 0});
	}
	DalNs::HeatingConfig loadConfig() { check(); return mConfig; }
	void addSensor(const std::string& sensorId) { check(); addRoom(sensorId, DalNs::NO_HEATER_OUTPUT, 16); }
	void saveRoom(const DalNs::HeatingRoom& room)
	{
		check();
		for (auto& r: mConfig.Rooms) if (r.RoomId == room.RoomId) r = room;
	}
	void saveSetTemperature(const std::string& roomId, double value)
	{
		check();
		for (auto& r: mConfig.Rooms) if (r.RoomId == roomId) r.SetTemperature = value;
		++mSaved;
	}
	void saveSchedule(const std::string& roomId, const std::vector<DalNs::SchedulePoint>& schedule)
	{
		check();
		for (auto& r: mConfig.Rooms) if (r.RoomId == roomId) r.Schedule = schedule;
	}
	void saveScheduleEnabled(const std::string& roomId, bool enabled)
	{
		check();
		for (auto& r: mConfig.Rooms) if (r.RoomId == roomId) r.ScheduleEnabled = enabled;
	}
	void writeTemperature(const std::string&, double temperature, double setTemperature, bool heaterOn, time_t)
	{
		check();
		mTemperatures.push_back(temperature);
		mStates.push_back({setTemperature, heaterOn});
	}
	void writeHeaterState(const std::string&, bool on, time_t) { check(); mHeaterStates.push_back(on); }
	std::vector<DalNs::TemperaturePoint> history(const std::string&, int, int) { check(); return mHistory; }

	DalNs::HeatingConfig mConfig;
	std::vector<double> mTemperatures;
	std::vector<std::pair<double, bool>> mStates; // Stored with each temperature
	std::vector<bool> mHeaterStates;
	std::vector<DalNs::TemperaturePoint> mHistory;
	std::atomic_bool mFail;
	std::atomic_int mSaved; // Set temperatures
private:
	void check() { if (mFail) throw std::runtime_error("database down (test)"); }
};

class HeaterStub: public LogicNs::HeaterListenerIf
{
public:
	void heaterOn(uint8_t output) { add("on" + std::to_string(output)); }
	void heaterOff(uint8_t output) { add("off" + std::to_string(output)); }
	std::vector<std::string> take()
	{
		std::lock_guard<std::mutex> lock(mMutex);
		std::vector<std::string> result;
		result.swap(mCommands);
		return result;
	}
private:
	void add(const std::string& command)
	{
		std::lock_guard<std::mutex> lock(mMutex);
		mCommands.push_back(command);
	}
	std::mutex mMutex;
	std::vector<std::string> mCommands;
};

#endif
