/*
 * HeatingController.cpp
 */

#include "Logic/HeatingController.h"
#include "Logic/HeaterListenerIf.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <glog/logging.h>

namespace
{
// Weight of a new measurement: with one every 30 s, noise is averaged over a few minutes
const double FILTER_ALPHA = 0.2;

const double MIN_MEASUREMENT = -20.0;
const double MAX_MEASUREMENT = 50.0;

// Anything on the network can send a sensor id: don't let the database grow without limit
const size_t MAX_SENSORS = 64;
const size_t MAX_DROPPABLE_JOBS = 10000;
const int LOAD_RETRY_SECONDS = 5;
const size_t MAX_NAME_LENGTH = 45;
const size_t MAX_SCHEDULE_POINTS = 50;

bool isSensorId(const std::string& id)
{
	return id.size() == 12 && id.find_first_not_of("0123456789ABCDEF") == std::string::npos;
}

// Characters, not bytes: the text is UTF-8
size_t textLength(const std::string& text)
{
	return std::count_if(text.begin(), text.end(), [](char c){ return (c & 0xC0) != 0x80; });
}

bool isRoomName(const std::string& name)
{
	return name.find_first_not_of(' ') != std::string::npos && textLength(name) <= MAX_NAME_LENGTH &&
		   std::none_of(name.begin(), name.end(), [](char c){ return (unsigned char) c < 32; });
}
}

namespace LogicNs {

HeatingController::Room::Room(const DalNs::HeatingRoom& config, PidGainStorageIf* gainStorage):
	Config(config),
	Thermostat(config.RoomId, gainStorage),
	Demand(false),
	HasTemperature(false),
	Temperature(0),
	LastMeasurement(),
	Expired(false),
	HeaterOn(false),
	SetTemperatureUnsaved(false),
	ScheduleStart(-1),
	ScheduleTemperature(0)
{
	Thermostat.registerListener(this);
	Thermostat.setPointChanged(std::time(nullptr), config.SetTemperature);
}

HeatingController::HeatingController(DalNs::HeatingDalIf* dal, HeaterListenerIf* heater, Clock clock, PidGainStorageIf* gainStorage,
									 LocalClock localClock):
	mDal(dal),
	mHeater(heater),
	mClock(clock),
	mGainStorage(gainStorage),
	mLocalClock(localClock),
	mLoaded(false),
	mStop(false)
{
	mDatabaseThread = std::thread(&HeatingController::databaseThread, this);
	mTimerThread = std::thread(&HeatingController::timerThread, this);
}

HeatingController::~HeatingController()
{
	{
		std::lock_guard<std::mutex> lock(mJobMutex);
		mStop = true;
	}
	mJobChanged.notify_all();
	mTimerThread.join();
	mDatabaseThread.join();
}

void HeatingController::registerListener(HeatingListenerIf* listener)
{
	std::lock_guard<std::mutex> lock(mListenerMutex);
	mListeners.insert(listener);
}

void HeatingController::unRegisterListener(HeatingListenerIf* listener)
{
	std::lock_guard<std::mutex> lock(mListenerMutex);
	mListeners.erase(listener);
}

void HeatingController::notify(const std::vector<RoomState>& changed)
{
	std::lock_guard<std::mutex> lock(mListenerMutex);
	for (auto listener: mListeners)
	{
		for (const auto& room: changed) listener->roomChanged(room);
	}
}

MeasurementResult HeatingController::measurement(const std::string& sensorId, double temperature)
{
	MeasurementResult result = MeasurementResult();
	// 85 is the power-on value of a DS18B20. Written so that NaN is refused too.
	if (!isSensorId(sensorId) || !(temperature >= MIN_MEASUREMENT && temperature <= MAX_MEASUREMENT))
	{
		LOG(WARNING) << "Measurement refused, sensor: " << sensorId.substr(0, 20) << ", temperature: " << temperature;
		return result;
	}
	result.Accepted = true;

	{
		std::lock_guard<std::mutex> lock(mMutex);
		auto sensorIt = mSensors.find(sensorId);
		if (sensorIt == mSensors.end())
		{
			// The next measurement will find it
			if (mLoaded && mNewSensors.count(sensorId) == 0)
			{
				if (mSensors.size() + mNewSensors.size() >= MAX_SENSORS)
				{
					LOG(ERROR) << "Too many sensors, ignoring new sensor: " << sensorId;
					return result;
				}
				LOG(INFO) << "New sensor: " << sensorId;
				mNewSensors.insert(sensorId);
				addJob([this, sensorId]
				{
					try
					{
						mDal->addSensor(sensorId);
						applyConfig(mDal->loadConfig());
					}
					catch (const std::exception& ex)
					{
						LOG(ERROR) << "Unable to add sensor: " << ex.what();
					}
					std::lock_guard<std::mutex> lock(mMutex);
					mNewSensors.erase(sensorId);
				});
			}
			return result;
		}

		const TimePoint now = mClock();
		Sensor& sensor = sensorIt->second;
		const double calibrated = temperature + sensor.Calibration;
		// After an interruption the old value says nothing anymore
		const bool filter = sensor.HasValue && isFresh(sensor.LastMeasurement);
		sensor.Value = filter ? FILTER_ALPHA * calibrated + (1 - FILTER_ALPHA) * sensor.Value : calibrated;
		sensor.HasValue = true;
		sensor.LastMeasurement = now;

		Room& room = *mRooms.at(sensor.RoomId);
		double sum = 0;
		int count = 0;
		for (const auto& other: mSensors)
		{
			if (other.second.RoomId == sensor.RoomId && other.second.HasValue && isFresh(other.second.LastMeasurement))
			{
				sum += other.second.Value;
				++count;
			}
		}
		room.Temperature = sum / count;
		room.HasTemperature = true;
		room.LastMeasurement = now;
		room.Expired = false;

		const time_t timestamp = std::time(nullptr);
		// Without relais there is no response to learn from
		if (room.Config.HeaterOutput != DalNs::NO_HEATER_OUTPUT) room.Thermostat.temperatureChanged(timestamp, room.Temperature);
		else room.Demand = false;
		switchHeater(room, room.Demand);

		const double value = sensor.Value;
		const double setTemperature = room.Config.SetTemperature;
		const bool heaterOn = room.HeaterOn;
		addJob([this, sensorId, value, setTemperature, heaterOn, timestamp]
		{
			mDal->writeTemperature(sensorId, value, setTemperature, heaterOn, timestamp);
		}, true);

		result.HasRoom = true;
		result.Room = state(room);
	}

	notify({result.Room});
	return result;
}

// Sends the command to the relais; an "on" may only be the result of a new measurement
void HeatingController::switchHeater(Room& room, bool on)
{
	const int output = room.Config.HeaterOutput;
	const bool heaterOn = on && output != DalNs::NO_HEATER_OUTPUT;
	if (mHeater && output != DalNs::NO_HEATER_OUTPUT)
	{
		if (heaterOn) mHeater->heaterOn(output); else mHeater->heaterOff(output);
	}

	if (heaterOn != room.HeaterOn)
	{
		room.HeaterOn = heaterOn;
		LOG(INFO) << "Room: " << room.Config.RoomId << ", heater " << (heaterOn ? "on" : "off");
		const std::string roomId = room.Config.RoomId;
		const time_t timestamp = std::time(nullptr);
		addJob([this, roomId, heaterOn, timestamp]{ mDal->writeHeaterState(roomId, heaterOn, timestamp); }, true);
	}
}

void HeatingController::checkTimeouts()
{
	std::vector<RoomState> changed;
	{
		std::lock_guard<std::mutex> lock(mMutex);
		for (auto& item: mRooms)
		{
			Room& room = *item.second;
			if (room.HasTemperature && !room.Expired && !isFresh(room.LastMeasurement))
			{
				LOG(WARNING) << "Room: " << room.Config.RoomId << ", no measurement for " << RELAIS_TIMEOUT_SECONDS << " seconds";
				room.Expired = true;
				room.Demand = false;
				switchHeater(room, false);
				changed.push_back(state(room));
			}
		}
	}
	if (!changed.empty()) notify(changed);
}

std::vector<RoomState> HeatingController::rooms()
{
	std::lock_guard<std::mutex> lock(mMutex);
	std::vector<RoomState> result;
	for (const auto& roomId: mRoomOrder) result.push_back(state(*mRooms.at(roomId)));
	return result;
}

std::string HeatingController::setTemperature(const std::string& roomId, double temperature)
{
	if (!std::isfinite(temperature)) return "Invalid temperature";
	return changeSetPoint(roomId, [temperature](double){ return temperature; });
}

std::string HeatingController::changeSetTemperature(const std::string& roomId, double delta)
{
	return changeSetPoint(roomId, [delta](double current){ return current + delta; });
}

std::string HeatingController::changeSetPoint(const std::string& roomId, std::function<double(double)> change)
{
	RoomState changed;
	{
		std::lock_guard<std::mutex> lock(mMutex);
		auto it = mRooms.find(roomId);
		if (it == mRooms.end()) return "Unknown room";

		Room& room = *it->second;
		double value = std::round(change(room.Config.SetTemperature) * 10) / 10;
		value = std::min(std::max(value, MIN_SET_TEMPERATURE), MAX_SET_TEMPERATURE);
		setPoint(room, value);
		changed = state(room);
	}
	notify({changed});
	return "";
}

// The heater reacts on the next measurement
void HeatingController::setPoint(Room& room, double value)
{
	const std::string roomId = room.Config.RoomId;
	room.Config.SetTemperature = value;
	room.Thermostat.setPointChanged(std::time(nullptr), value);
	LOG(INFO) << "Room: " << roomId << ", set temperature: " << value;
	addJob([this, roomId]{ saveSetTemperature(roomId); });
}

int64_t HeatingController::localMinutes()
{
	const time_t now = std::time(nullptr);
	std::tm local = std::tm();
	localtime_r(&now, &local);
	return timegm(&local) / 60;
}

void HeatingController::checkSchedules()
{
	std::vector<RoomState> changed;
	{
		std::lock_guard<std::mutex> lock(mMutex);
		for (auto& item: mRooms)
		{
			if (followSchedule(*item.second)) changed.push_back(state(*item.second));
		}
	}
	if (!changed.empty()) notify(changed);
}

// Returns true when the set temperature changed
bool HeatingController::followSchedule(Room& room)
{
	const std::vector<DalNs::SchedulePoint>& schedule = room.Config.Schedule;
	if (schedule.empty() || !room.Config.ScheduleEnabled)
	{
		room.ScheduleStart = -1;
		return false;
	}

	// The last time that passed can be up to a week ago
	const int64_t now = mLocalClock();
	const int64_t today = now / MINUTES_PER_DAY;
	int64_t start = -1;
	double value = 0;
	for (int64_t day = today - 7; day <= today; ++day)
	{
		const int weekday = (day + 3) % 7; // 1 January 1970 was a Thursday, 0 is Monday
		for (const auto& point: schedule)
		{
			const int64_t time = day * MINUTES_PER_DAY + point.Minute;
			if ((point.Days & (1 << weekday)) == 0 || time > now) continue;
			start = time;
			value = point.SetTemperature;
		}
	}
	if (start == room.ScheduleStart && value == room.ScheduleTemperature) return false;

	room.ScheduleStart = start;
	room.ScheduleTemperature = value;
	if (value == room.Config.SetTemperature) return false;
	LOG(INFO) << "Room: " << room.Config.RoomId << ", next part of the schedule";
	setPoint(room, value);
	return true;
}

void HeatingController::setSchedule(const std::string& roomId, const std::vector<DalNs::SchedulePoint>& schedule, ResultCallback callback)
{
	addJob([this, roomId, schedule, callback]
	{
		std::string error;
		try
		{
			error = applyScheduleChange(roomId, schedule);
		}
		catch (const std::exception& ex)
		{
			LOG(ERROR) << "Unable to save schedule: " << ex.what();
			error = "Database error";
		}
		callback(error);
	});
}

// On the database thread, so two changes never run at the same time
std::string HeatingController::applyScheduleChange(const std::string& roomId, std::vector<DalNs::SchedulePoint> schedule)
{
	{
		std::lock_guard<std::mutex> lock(mMutex);
		if (mRooms.count(roomId) == 0) return "Unknown room";
	}
	if (schedule.size() > MAX_SCHEDULE_POINTS) return "Too many times in the schedule";
	std::map<int, int> usedDays; // For each minute
	for (auto& point: schedule)
	{
		if (point.Minute < 0 || point.Minute >= MINUTES_PER_DAY) return "Invalid time in the schedule";
		if (point.Days <= 0 || point.Days > DalNs::ALL_DAYS) return "Invalid days in the schedule";
		if (usedDays[point.Minute] & point.Days) return "The same time occurs twice on one day in the schedule";
		usedDays[point.Minute] |= point.Days;
		// Written so that NaN is refused too
		if (!(point.SetTemperature >= MIN_SET_TEMPERATURE && point.SetTemperature <= MAX_SET_TEMPERATURE))
		{
			return "Invalid temperature in the schedule";
		}
		point.SetTemperature = std::round(point.SetTemperature * 10) / 10;
	}
	std::sort(schedule.begin(), schedule.end(), [](const DalNs::SchedulePoint& a, const DalNs::SchedulePoint& b)
	{
		return a.Minute != b.Minute ? a.Minute < b.Minute : a.Days < b.Days;
	});

	mDal->saveSchedule(roomId, schedule);

	RoomState changed;
	{
		std::lock_guard<std::mutex> lock(mMutex);
		Room& room = *mRooms.at(roomId);
		room.Config.Schedule = schedule;
		LOG(INFO) << "Room: " << roomId << ", new schedule, times: " << schedule.size();
		followSchedule(room);
		changed = state(room);
	}
	notify({changed});
	return "";
}

void HeatingController::setScheduleEnabled(const std::string& roomId, bool enabled, ResultCallback callback)
{
	addJob([this, roomId, enabled, callback]
	{
		std::string error;
		try
		{
			error = applyScheduleEnabled(roomId, enabled);
		}
		catch (const std::exception& ex)
		{
			LOG(ERROR) << "Unable to save schedule: " << ex.what();
			error = "Database error";
		}
		callback(error);
	});
}

std::string HeatingController::applyScheduleEnabled(const std::string& roomId, bool enabled)
{
	{
		std::lock_guard<std::mutex> lock(mMutex);
		if (mRooms.count(roomId) == 0) return "Unknown room";
	}

	mDal->saveScheduleEnabled(roomId, enabled);

	RoomState changed;
	{
		std::lock_guard<std::mutex> lock(mMutex);
		Room& room = *mRooms.at(roomId);
		room.Config.ScheduleEnabled = enabled;
		LOG(INFO) << "Room: " << roomId << ", schedule " << (enabled ? "enabled" : "disabled");
		followSchedule(room);
		changed = state(room);
	}
	notify({changed});
	return "";
}

void HeatingController::saveSetTemperature(const std::string& roomId)
{
	double value;
	{
		std::lock_guard<std::mutex> lock(mMutex);
		Room& room = *mRooms.at(roomId);
		value = room.Config.SetTemperature;
		room.SetTemperatureUnsaved = false;
	}
	try
	{
		mDal->saveSetTemperature(roomId, value);
	}
	catch (const std::exception& ex)
	{
		LOG(ERROR) << "Unable to save set temperature, will retry: " << ex.what();
		std::lock_guard<std::mutex> lock(mMutex);
		mRooms.at(roomId)->SetTemperatureUnsaved = true;
	}
}

void HeatingController::setRoom(const RoomChange& change, ResultCallback callback)
{
	addJob([this, change, callback]
	{
		std::string error;
		try
		{
			error = applyRoomChange(change);
		}
		catch (const std::exception& ex)
		{
			LOG(ERROR) << "Unable to save room: " << ex.what();
			error = "Database error";
		}
		callback(error);
	});
}

// On the database thread, so two changes never run at the same time
std::string HeatingController::applyRoomChange(const RoomChange& change)
{
	DalNs::HeatingRoom config;
	{
		std::lock_guard<std::mutex> lock(mMutex);
		auto it = mRooms.find(change.RoomId);
		if (it == mRooms.end()) return "Unknown room";
		config = it->second->Config;

		if (change.ChangeName)
		{
			if (change.HasName && !isRoomName(change.Name)) return "Invalid name";
			config.HasName = change.HasName;
			config.Name = change.HasName ? change.Name : "";
		}
		if (change.ChangeHeaterOutput)
		{
			if (change.HeaterOutput != DalNs::NO_HEATER_OUTPUT)
			{
				if (change.HeaterOutput < 0 || change.HeaterOutput > 7) return "Invalid heater output";
				for (const auto& other: mRooms)
				{
					if (other.first != change.RoomId && other.second->Config.HeaterOutput == change.HeaterOutput)
					{
						return "Heater output is used by another room";
					}
				}
			}
			config.HeaterOutput = change.HeaterOutput;
		}
	}

	mDal->saveRoom(config);

	RoomState changed;
	{
		std::lock_guard<std::mutex> lock(mMutex);
		Room& room = *mRooms.at(change.RoomId);
		if (room.Config.HeaterOutput != config.HeaterOutput)
		{
			// The next measurement switches the new output
			switchHeater(room, false);
			room.Config.HeaterOutput = config.HeaterOutput;
		}
		room.Config.HasName = config.HasName;
		room.Config.Name = config.Name;
		LOG(INFO) << "Room: " << change.RoomId << ", name: " << config.Name << ", heater output: " << config.HeaterOutput;
		changed = state(room);
	}
	notify({changed});
	return "";
}

void HeatingController::history(const std::string& roomId, int minutes, int maxPoints, HistoryCallback callback)
{
	addJob([this, roomId, minutes, maxPoints, callback]
	{
		std::vector<DalNs::TemperaturePoint> points;
		try
		{
			points = mDal->history(roomId, minutes, maxPoints);
		}
		catch (const std::exception& ex)
		{
			LOG(ERROR) << "Unable to read history: " << ex.what();
		}
		callback(points);
	});
}

bool HeatingController::isFresh(TimePoint measurement) const
{
	return mClock() - measurement < std::chrono::seconds(RELAIS_TIMEOUT_SECONDS);
}

RoomState HeatingController::state(const Room& room) const
{
	RoomState result;
	result.RoomId = room.Config.RoomId;
	result.HasName = room.Config.HasName;
	result.Name = room.Config.Name;
	result.HasTemperature = room.HasTemperature;
	result.Temperature = room.Temperature;
	result.AgeSeconds = room.HasTemperature ? std::chrono::duration_cast<std::chrono::seconds>(mClock() - room.LastMeasurement).count() : 0;
	result.SetTemperature = room.Config.SetTemperature;
	result.HeaterOn = room.HeaterOn;
	result.HeaterOutput = room.Config.HeaterOutput;
	result.Learning = room.Config.HeaterOutput != DalNs::NO_HEATER_OUTPUT && room.Thermostat.inAutoTune();
	result.Schedule = room.Config.Schedule;
	result.ScheduleEnabled = room.Config.ScheduleEnabled;
	return result;
}

// Adds what is new; for existing rooms and sensors the values in memory are the right ones
void HeatingController::applyConfig(const DalNs::HeatingConfig& config)
{
	std::vector<RoomState> added;
	{
		std::lock_guard<std::mutex> lock(mMutex);
		for (const auto& room: config.Rooms)
		{
			if (mRooms.count(room.RoomId) == 0)
			{
				mRooms[room.RoomId].reset(new Room(room, mGainStorage));
				mRoomOrder.push_back(room.RoomId);
				added.push_back(state(*mRooms[room.RoomId]));
			}
		}
		for (const auto& sensor: config.Sensors)
		{
			if (mSensors.count(sensor.SensorId) == 0)
			{
				mSensors[sensor.SensorId] = {sensor.RoomId, sensor.Calibration, false, 0, TimePoint()};
			}
		}
	}
	if (!added.empty()) notify(added);
}

bool HeatingController::tryLoad()
{
	try
	{
		applyConfig(mDal->loadConfig());
		std::lock_guard<std::mutex> lock(mMutex);
		mLoaded = true;
		LOG(INFO) << "Configuration loaded, rooms: " << mRooms.size() << ", sensors: " << mSensors.size();
		return true;
	}
	catch (const std::exception& ex)
	{
		LOG(ERROR) << "Unable to load the configuration, will retry: " << ex.what();
		return false;
	}
}

void HeatingController::addJob(Job job, bool droppable)
{
	std::lock_guard<std::mutex> lock(mJobMutex);
	if (droppable && mJobs.size() >= MAX_DROPPABLE_JOBS)
	{
		LOG_EVERY_N(ERROR, 100) << "Database too slow, measurement not stored";
		return;
	}
	mJobs.push_back(job);
	mJobChanged.notify_all();
}

void HeatingController::flush()
{
	std::mutex mutex;
	std::condition_variable changed;
	bool done = false;
	addJob([&]
	{
		std::lock_guard<std::mutex> lock(mutex);
		done = true;
		changed.notify_all();
	});
	std::unique_lock<std::mutex> lock(mutex);
	changed.wait(lock, [&]{ return done; });
}

void HeatingController::databaseThread()
{
	std::unique_lock<std::mutex> lock(mJobMutex);
	while (!mStop)
	{
		lock.unlock();
		bool loaded = tryLoad();
		lock.lock();
		if (loaded) break;
		mJobChanged.wait_for(lock, std::chrono::seconds(LOAD_RETRY_SECONDS), [this]{ return mStop; });
	}

	while (true)
	{
		mJobChanged.wait(lock, [this]{ return mStop || !mJobs.empty(); });
		if (mStop) return;
		Job job = mJobs.front();
		mJobs.pop_front();
		lock.unlock();
		try
		{
			job();
		}
		catch (const std::exception& ex)
		{
			LOG(ERROR) << "Database: " << ex.what();
		}
		lock.lock();
	}
}

void HeatingController::timerThread()
{
	int seconds = 0;
	std::unique_lock<std::mutex> lock(mJobMutex);
	while (!mJobChanged.wait_for(lock, std::chrono::seconds(1), [this]{ return mStop; }))
	{
		lock.unlock();
		checkTimeouts();
		checkSchedules();
		if (++seconds % 10 == 0)
		{
			std::lock_guard<std::mutex> roomLock(mMutex);
			for (auto& item: mRooms)
			{
				if (item.second->SetTemperatureUnsaved)
				{
					item.second->SetTemperatureUnsaved = false;
					const std::string roomId = item.first;
					addJob([this, roomId]{ saveSetTemperature(roomId); });
				}
			}
		}
		lock.lock();
	}
}

} /* namespace LogicNs */
