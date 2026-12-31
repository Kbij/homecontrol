// The PID thermostat on a simulated room, with the same samples and filter as in HeatingController
#include "Logic/JsonFilePidGainStorage.h"
#include "Logic/PidGainStorageIf.h"
#include "Logic/SelfLearningPidThermostat.h"
#include "Logic/ThermostatListenerIf.h"
#include "gtest/gtest.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <random>

using namespace LogicNs;

namespace
{
const int HOUR = 3600;
const int DAY = 24 * HOUR;

struct House
{
	double RoomSeconds;     // Time constant of the room
	double RadiatorSeconds; // Delay between the relais and the heat
	double Power;           // Temperature rise with the heater always on
	double DeadSeconds;     // Valves and burner: no heat at all until the relais was on this long
	double MaxDeviation;    // Allowed after two weeks
};
// Heats 7 degrees an hour: the dead time and the minimum pulse are long for such a room
const House FAST = {4.0 * HOUR, 240, 30, 300, 0.8};
const House NORMAL = {15.0 * HOUR, 900, 35, 300, 0.4};
const House LONG_DEAD_TIME = {15.0 * HOUR, 900, 35, 600, 0.4};
const House SLOW = {40.0 * HOUR, 2700, 35, 300, 0.4}; // Floor heating

class MemoryStorage: public PidGainStorageIf
{
public:
	bool loadPidState(const std::string& id, PidLearnedState& state)
	{
		if (mStates.count(id) == 0) return false;
		state = mStates[id];
		return true;
	}
	void savePidState(const std::string& id, const PidLearnedState& state) { mStates[id] = state; }
	std::map<std::string, PidLearnedState> mStates;
};

struct Result
{
	double Mean, Min, Max;
	double OnHours;
	int Switches;
};

class Simulation: public ThermostatListenerIf
{
public:
	Simulation(const House& house, double start, double setPoint, PidGainStorageIf* storage = nullptr):
		mHouse(house), mRoom(start), mHeat(0), mFiltered(start), mTime(1800000000), mOn(false), mOnSeconds(0), mSwitches(0), mRandom(1), mSetPoint(setPoint)
	{
		mThermostat.reset(new SelfLearningPidThermostat("room", storage));
		mThermostat->registerListener(this);
		mThermostat->setPointChanged(mTime, setPoint);
	}
	void heaterOn() { set(true); }
	void heaterOff() { set(false); }

	void setPoint(double value) { mSetPoint = value; mThermostat->setPointChanged(mTime, value); }
	// The relais drops without measurements
	void silent(int seconds) { set(false); for (int i = 0; i < seconds; i += 30) physics(); mFiltered = mRoom; }
	Result run(int seconds)
	{
		Result result = {0, 100, -100, 0, 0};
		mSwitches = 0;
		int samples = seconds / 30;
		for (int i = 0; i < samples; ++i)
		{
			physics();
			// Steps of a DS18B20, with noise
			double measured = std::round((mRoom + std::normal_distribution<double>(0, 0.03)(mRandom)) / 0.0625) * 0.0625;
			mFiltered += 0.2 * (measured - mFiltered);
			mThermostat->temperatureChanged(mTime, mFiltered);
			result.Mean += (mRoom - mSetPoint) / samples;
			result.Min = std::min(result.Min, mRoom - mSetPoint);
			result.Max = std::max(result.Max, mRoom - mSetPoint);
			if (mOn) result.OnHours += 30.0 / HOUR;
		}
		result.Switches = mSwitches;
		return result;
	}
	int learn(int maxSeconds)
	{
		int seconds = 0;
		while (mThermostat->inAutoTune() && seconds < maxSeconds) { run(30); seconds += 30; }
		return seconds;
	}
	SelfLearningPidThermostat& thermostat() { return *mThermostat; }
	double room() const { return mRoom; }
	bool on() const { return mOn; }
private:
	void set(bool on) { if (on != mOn) ++mSwitches; mOn = on; }
	void physics()
	{
		mTime += 30;
		double outside = 5 + 4 * std::sin(2 * M_PI * mTime / DAY);
		mOnSeconds = mOn ? mOnSeconds + 30 : 0;
		mHeat += ((mOnSeconds > mHouse.DeadSeconds ? 1 : 0) - mHeat) * 30 / mHouse.RadiatorSeconds;
		mRoom += (outside + mHouse.Power * mHeat - mRoom) * 30 / mHouse.RoomSeconds;
	}
	House mHouse;
	double mRoom, mHeat, mFiltered;
	time_t mTime;
	bool mOn;
	int mOnSeconds;
	int mSwitches;
	std::mt19937 mRandom;
	double mSetPoint;
	std::unique_ptr<SelfLearningPidThermostat> mThermostat;
};

void print(const char* name, Simulation& s, const Result& r)
{
	printf("%-22s mean %+.2f min %+.2f max %+.2f on %.1fh switches %d | Kp %.2f Ti %.0f Td %.0f cycle %.0f\n", name, r.Mean, r.Min, r.Max,
		   r.OnHours, r.Switches, s.thermostat().learnedKp(), s.thermostat().learnedTiSec(), s.thermostat().learnedTdSec(), s.thermostat().outputCycleLengthSec());
}
}

class PidHouse: public testing::TestWithParam<House> {};
INSTANTIATE_TEST_SUITE_P(Houses, PidHouse, testing::Values(FAST, NORMAL, LONG_DEAD_TIME, SLOW));

TEST_P(PidHouse, LearnsAndStaysStable)
{
	Simulation s(GetParam(), 18, 20);
	int learned = s.learn(3 * DAY);
	printf("learned in %.1f h\n", learned / 3600.0);
	EXPECT_LT(learned, 36 * HOUR);
	const double ti = s.thermostat().learnedTiSec();
	print("first day", s, s.run(DAY));
	s.run(12 * DAY);
	Result r = s.run(2 * DAY);
	print("day 14-15", s, r);
	EXPECT_NEAR(0, r.Mean, 0.1);
	EXPECT_LT(r.Max, GetParam().MaxDeviation);
	EXPECT_GT(r.Min, -GetParam().MaxDeviation);
	EXPECT_LT(r.Switches, 2 * 200);
	EXPECT_GT(s.thermostat().learnedTiSec(), ti / 2.3);

	s.setPoint(17);
	s.run(2 * DAY);
	s.setPoint(20);
	r = s.run(DAY);
	print("step 17 -> 20", s, r);
	EXPECT_LT(r.Max, 1.0);
}

TEST_P(PidHouse, InterruptionDoesNotOverheat)
{
	Simulation s(GetParam(), 18, 20);
	s.learn(3 * DAY);
	s.run(3 * DAY);
	s.silent(6 * HOUR);
	Result r = s.run(DAY);
	print("after 6 h silence", s, r);
	EXPECT_LT(r.Max, 1.0);
}

TEST(PidThermostat, WarmRoomDoesNotEndTheLearning)
{
	MemoryStorage storage;
	Simulation s({1e9, 900, 35, 300, 0}, 22, 16, &storage); // Stays 22 degrees
	s.run(4 * DAY);
	EXPECT_TRUE(s.thermostat().inAutoTune());
	EXPECT_TRUE(storage.mStates.empty());
}

TEST(PidThermostat, LowerSetPointStopsTheHeater)
{
	Simulation s(NORMAL, 18, 20);
	s.learn(3 * DAY);
	s.run(DAY);
	for (int i = 0; i < 1000 && !s.on(); ++i) s.run(30);
	ASSERT_TRUE(s.on());
	s.setPoint(16);
	s.run(30);
	EXPECT_FALSE(s.on());
	s.setPoint(23);
	s.run(30);
	EXPECT_TRUE(s.on());
}

TEST(PidThermostat, LearnedStateIsUsedAfterRestart)
{
	MemoryStorage storage;
	double kp;
	{
		Simulation s(NORMAL, 18, 20, &storage);
		s.learn(3 * DAY);
		s.run(HOUR);
		kp = s.thermostat().learnedKp();
	}
	Simulation s(NORMAL, 20, 20, &storage);
	EXPECT_FALSE(s.thermostat().inAutoTune());
	EXPECT_EQ(kp, s.thermostat().learnedKp());
	Result r = s.run(DAY);
	print("after restart", s, r);
	EXPECT_LT(r.Max, 1.0);
}

TEST(PidThermostat, StorageOnDisk)
{
	const std::string directory = testing::TempDir() + "hcserver_pid_test";
	JsonFilePidGainStorage storage(directory);
	const std::string file = directory + "/pid_1CDBD4F06A2C.json";
	std::remove(file.c_str());
	PidLearnedState state;
	EXPECT_FALSE(storage.loadPidState("1CDBD4F06A2C", state));
	storage.savePidState("1CDBD4F06A2C", {0.7, 11946, 862, 5430, 0.28});
	ASSERT_TRUE(JsonFilePidGainStorage(directory).loadPidState("1CDBD4F06A2C", state));
	EXPECT_DOUBLE_EQ(0.7, state.kp);
	EXPECT_DOUBLE_EQ(0.28, state.referenceAmplitude);
	for (const char* damaged: {"", "[]", "5", "{", R"({"kp":"x","tiSec":1,"tdSec":1,"referencePeriodSec":1,"referenceAmplitude":1})"})
	{
		std::ofstream(file) << damaged;
		EXPECT_FALSE(storage.loadPidState("1CDBD4F06A2C", state)) << damaged;
	}
	std::remove(file.c_str());
}
