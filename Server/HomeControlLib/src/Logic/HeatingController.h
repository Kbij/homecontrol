/*
 * HeatingController.h
 *
 * Rooms, sensors and thermostats. Everything works from memory: a slow or unavailable database
 * delays the storage, but never the heating.
 *
 * Safety: the relais board switches a heater off when it gets no command for RELAIS_TIMEOUT_SECONDS.
 * Only a new, valid measurement sends an "on" command. Never repeat it for any other reason: without
 * measurements the heating must stop.
 */

#ifndef LOGIC_HEATINGCONTROLLER_H_
#define LOGIC_HEATINGCONTROLLER_H_
#include "DAL/HeatingDalIf.h"
#include "Logic/ThermostatListenerIf.h"
#include "Logic/SelfLearningPidThermostat.h"
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace LogicNs {
class HeaterListenerIf;
class PidGainStorageIf;

const int RELAIS_TIMEOUT_SECONDS = 120;
const double MIN_SET_TEMPERATURE = 10.0;
const double MAX_SET_TEMPERATURE = 26.0;
const int MINUTES_PER_DAY = 24 * 60;

struct RoomState
{
	std::string RoomId;
	bool HasName;
	std::string Name;
	bool HasTemperature;
	double Temperature;
	int AgeSeconds;
	double SetTemperature;
	bool HeaterOn;
	int HeaterOutput; // DalNs::NO_HEATER_OUTPUT when there is no relais
	bool Learning; // The thermostat is still measuring how the room responds
	std::vector<DalNs::SchedulePoint> Schedule; // Sorted by time
	bool ScheduleEnabled;
};

struct MeasurementResult
{
	bool Accepted;
	bool HasRoom; // false for a new sensor that is not stored yet
	RoomState Room;
};

struct RoomChange
{
	std::string RoomId;
	bool ChangeName;
	bool HasName;
	std::string Name;
	bool ChangeHeaterOutput;
	int HeaterOutput;
};

class HeatingListenerIf
{
public:
	virtual ~HeatingListenerIf() {};
	// Called on any thread, without locks held
	virtual void roomChanged(const RoomState& room) = 0;
};

class HeatingController
{
public:
	typedef std::chrono::steady_clock::time_point TimePoint;
	typedef std::function<TimePoint()> Clock;
	// Minutes since 1970 on a clock on the wall, so in local time
	typedef std::function<int64_t()> LocalClock;
	// Empty text when it succeeded
	typedef std::function<void(const std::string& error)> ResultCallback;
	typedef std::function<void(const std::vector<DalNs::TemperaturePoint>&)> HistoryCallback;

	// heater can be a nullptr (no relais board) and must not block
	// gainStorage can be a nullptr: every restart then learns again
	HeatingController(DalNs::HeatingDalIf* dal, HeaterListenerIf* heater, Clock clock = &std::chrono::steady_clock::now,
					  PidGainStorageIf* gainStorage = nullptr, LocalClock localClock = &HeatingController::localMinutes);
	~HeatingController();

	void registerListener(HeatingListenerIf* listener);
	void unRegisterListener(HeatingListenerIf* listener);

	MeasurementResult measurement(const std::string& sensorId, double temperature);
	std::vector<RoomState> rooms();

	// Return an error, or an empty text. The temperature is limited to MIN..MAX.
	std::string setTemperature(const std::string& roomId, double temperature);
	std::string changeSetTemperature(const std::string& roomId, double delta);

	// The callbacks run on the database thread
	void setRoom(const RoomChange& change, ResultCallback callback);
	// Replaces the complete schedule. Refused completely when something is invalid.
	void setSchedule(const std::string& roomId, const std::vector<DalNs::SchedulePoint>& schedule, ResultCallback callback);
	// Keeps the schedule and the set temperature
	void setScheduleEnabled(const std::string& roomId, bool enabled, ResultCallback callback);
	void history(const std::string& roomId, int minutes, int maxPoints, HistoryCallback callback);

	// Handles rooms without recent measurement; called every second
	void checkTimeouts();
	// Changes the set temperatures at the times in the schedules; called every second
	void checkSchedules();
	// Waits until the database work that is queued now is done (tests)
	void flush();
private:
	struct Room: public ThermostatListenerIf
	{
		Room(const DalNs::HeatingRoom& config, PidGainStorageIf* gainStorage);
		void heaterOn() { Demand = true; };
		void heaterOff() { Demand = false; };

		DalNs::HeatingRoom Config;
		SelfLearningPidThermostat Thermostat;
		bool Demand;
		bool HasTemperature;
		double Temperature;
		TimePoint LastMeasurement;
		bool Expired; // The timeout was handled
		bool HeaterOn;
		bool SetTemperatureUnsaved;
		// The part of the schedule that was used last. A manual set temperature is kept until this changes.
		int64_t ScheduleStart; // LocalClock, -1: none
		double ScheduleTemperature;
	};
	struct Sensor
	{
		std::string RoomId;
		double Calibration;
		bool HasValue;
		double Value;
		TimePoint LastMeasurement;
	};
	typedef std::function<void()> Job;

	void databaseThread();
	void timerThread();
	void addJob(Job job, bool droppable = false);
	bool tryLoad();
	void applyConfig(const DalNs::HeatingConfig& config);
	void saveSetTemperature(const std::string& roomId);
	std::string applyRoomChange(const RoomChange& change);
	std::string applyScheduleChange(const std::string& roomId, std::vector<DalNs::SchedulePoint> schedule);
	std::string applyScheduleEnabled(const std::string& roomId, bool enabled);
	bool followSchedule(Room& room);
	void setPoint(Room& room, double value);
	static int64_t localMinutes();
	bool isFresh(TimePoint measurement) const;
	RoomState state(const Room& room) const;
	std::string changeSetPoint(const std::string& roomId, std::function<double(double)> change);
	void switchHeater(Room& room, bool on);
	void notify(const std::vector<RoomState>& changed);

	DalNs::HeatingDalIf* mDal; // Only used on the database thread
	HeaterListenerIf* mHeater;
	const Clock mClock;
	PidGainStorageIf* mGainStorage;
	const LocalClock mLocalClock;

	std::mutex mMutex;
	std::map<std::string, std::unique_ptr<Room>> mRooms;
	std::vector<std::string> mRoomOrder;
	std::map<std::string, Sensor> mSensors;
	std::set<std::string> mNewSensors;
	bool mLoaded;

	std::mutex mListenerMutex;
	std::set<HeatingListenerIf*> mListeners;

	std::mutex mJobMutex;
	std::condition_variable mJobChanged;
	std::deque<Job> mJobs;
	bool mStop;
	std::thread mDatabaseThread;
	std::thread mTimerThread;
};

} /* namespace LogicNs */

#endif /* LOGIC_HEATINGCONTROLLER_H_ */
