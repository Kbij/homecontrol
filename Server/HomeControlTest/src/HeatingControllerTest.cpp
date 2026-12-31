#include "Logic/HeatingController.h"
#include "Logic/RelaisScheduler.h"
#include "HeatingStubs.h"
#include "gtest/gtest.h"
#include <cmath>
#include <limits>

using namespace LogicNs;
typedef std::vector<std::string> Commands;

namespace
{
const std::string A = "AAAAAAAAAAAA";
const std::string B = "BBBBBBBBBBBB";

class Heating: public testing::Test
{
protected:
	Heating(): mSeconds(1000), mMinutes(at(0, 12, 0))
	{
		mDal.addRoom(A, 0, 20);
		mDal.addRoom(B, 3, 20);
	}
	void start()
	{
		mController.reset(new HeatingController(&mDal, &mHeater, [this]
		{
			return HeatingController::TimePoint(std::chrono::seconds(mSeconds.load()));
		}, nullptr, [this]{ return mMinutes.load(); }));
		mController->flush();
	}
	RoomState room(const std::string& id)
	{
		for (const auto& r: mController->rooms()) if (r.RoomId == id) return r;
		throw std::runtime_error("no room " + id);
	}
	std::string setRoom(const RoomChange& change)
	{
		std::string result;
		mController->setRoom(change, [&result](const std::string& error){ result = error; });
		mController->flush();
		return result;
	}

	std::string setSchedule(const std::string& id, const std::vector<DalNs::SchedulePoint>& schedule)
	{
		std::string result = "no answer";
		mController->setSchedule(id, schedule, [&result](const std::string& error){ result = error; });
		mController->flush();
		return result;
	}
	std::string enableSchedule(const std::string& id, bool enabled)
	{
		std::string result = "no answer";
		mController->setScheduleEnabled(id, enabled, [&result](const std::string& error){ result = error; });
		mController->flush();
		return result;
	}
	// Day 0 is a Saturday
	static int64_t at(int day, int hour, int minute) { return (int64_t) (20001 + day) * 1440 + hour * 60 + minute; }
	double setTemperatureAt(int day, int hour, int minute)
	{
		mMinutes = at(day, hour, minute);
		mController->checkSchedules();
		return room(A).SetTemperature;
	}

	std::atomic_int mSeconds;
	std::atomic<int64_t> mMinutes; // Local time
	HeatingDalStub mDal;
	HeaterStub mHeater;
	std::unique_ptr<HeatingController> mController;
};
}

TEST_F(Heating, EachMeasurementFeedsTheRelais)
{
	start();
	EXPECT_TRUE(mController->measurement(A, 18).Room.HeaterOn);
	mSeconds += 30;
	mController->measurement(A, 18);
	EXPECT_EQ(Commands({"on0", "on0"}), mHeater.take());
}

TEST_F(Heating, NothingElseFeedsTheRelais)
{
	start();
	mController->measurement(A, 18);
	mHeater.take();
	mController->setTemperature(A, 25);
	mController->checkTimeouts();
	mController->flush();
	EXPECT_EQ(Commands(), mHeater.take());
}

TEST_F(Heating, LearnsWithHysteresis)
{
	start();
	EXPECT_TRUE(room(A).Learning);
	EXPECT_FALSE(mController->measurement(A, 19.9).Room.HeaterOn);
	mSeconds += 200; // Restart the filter
	EXPECT_TRUE(mController->measurement(A, 19.7).Room.HeaterOn);
	mSeconds += 200;
	mController->checkTimeouts();
	EXPECT_FALSE(mController->measurement(A, 20.3).Room.HeaterOn);
}

TEST_F(Heating, NoMeasurementSwitchesOff)
{
	start();
	mController->measurement(A, 18);
	mHeater.take();
	mSeconds += 119;
	mController->checkTimeouts();
	EXPECT_TRUE(room(A).HeaterOn);
	mSeconds += 1;
	mController->checkTimeouts();
	EXPECT_FALSE(room(A).HeaterOn);
	EXPECT_EQ(120, room(A).AgeSeconds);
	mController->checkTimeouts();
	EXPECT_EQ(Commands({"off0"}), mHeater.take());
}

TEST_F(Heating, InvalidMeasurementsAreRefused)
{
	start();
	for (double value: {85.0, -127.0, 50.1, -20.1, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
	{
		EXPECT_FALSE(mController->measurement(A, value).Accepted) << value;
	}
	for (const char* id: {"", "AAAA", "aaaaaaaaaaaa", "AAAAAAAAAAA'"}) EXPECT_FALSE(mController->measurement(id, 18).Accepted) << id;
	EXPECT_EQ(Commands(), mHeater.take());
	EXPECT_FALSE(room(A).HasTemperature);
}

TEST_F(Heating, NewSensorNeverSwitchesARelais)
{
	start();
	EXPECT_TRUE(mController->measurement("1CDBD4F06A2C", 5).Accepted);
	mController->flush();
	MeasurementResult result = mController->measurement("1CDBD4F06A2C", 5);
	ASSERT_TRUE(result.HasRoom);
	EXPECT_FALSE(result.Room.HasName);
	EXPECT_FALSE(result.Room.HeaterOn);
	EXPECT_EQ(DalNs::NO_HEATER_OUTPUT, result.Room.HeaterOutput);
	EXPECT_FALSE(result.Room.Learning);
	EXPECT_EQ(Commands(), mHeater.take());
}

TEST_F(Heating, NumberOfNewSensorsIsLimited)
{
	start();
	for (int i = 0; i < 100; ++i)
	{
		char id[13];
		snprintf(id, sizeof(id), "%012X", i);
		mController->measurement(id, 20);
	}
	mController->flush();
	EXPECT_EQ(64u, mController->rooms().size());
}

TEST_F(Heating, FilterAndCalibration)
{
	mDal.mConfig.Sensors[0].Calibration = 0.5;
	start();
	EXPECT_DOUBLE_EQ(20.5, mController->measurement(A, 20).Room.Temperature);
	mSeconds += 30;
	EXPECT_DOUBLE_EQ(20.7, mController->measurement(A, 21).Room.Temperature);
}

TEST_F(Heating, MoreSensorsInARoomAreAveraged)
{
	mDal.mConfig.Sensors[1].RoomId = A;
	start();
	mController->measurement(A, 18);
	EXPECT_DOUBLE_EQ(19, mController->measurement(B, 20).Room.Temperature);
	mSeconds += 100;
	mController->measurement(B, 20);
	mSeconds += 30; // Sensor A is silent now
	EXPECT_DOUBLE_EQ(20, mController->measurement(B, 20).Room.Temperature);
}

TEST_F(Heating, SetTemperatureIsLimitedAndSaved)
{
	start();
	EXPECT_EQ("", mController->setTemperature(A, 21.54));
	mController->flush();
	EXPECT_DOUBLE_EQ(21.5, mDal.mConfig.Rooms[0].SetTemperature);
	mController->setTemperature(A, 99);
	EXPECT_DOUBLE_EQ(26, room(A).SetTemperature);
	mController->changeSetTemperature(A, -0.2);
	EXPECT_DOUBLE_EQ(25.8, room(A).SetTemperature);
	mController->setTemperature(A, -5);
	EXPECT_DOUBLE_EQ(10, room(A).SetTemperature);
	EXPECT_NE("", mController->setTemperature(A, std::nan("")));
	EXPECT_NE("", mController->setTemperature("unknown", 20));
	mController->flush();
	start(); // After a restart
	EXPECT_DOUBLE_EQ(10, room(A).SetTemperature);
}

TEST_F(Heating, SetRoom)
{
	start();
	mController->measurement(A, 18);
	mHeater.take();
	EXPECT_EQ("", setRoom({A, true, true, "Living", false, 0}));
	EXPECT_EQ("Living", room(A).Name);
	EXPECT_EQ(0, room(A).HeaterOutput);
	EXPECT_TRUE(room(A).HeaterOn);

	EXPECT_NE("", setRoom({A, false, false, "", true, 3})); // Used by B
	EXPECT_NE("", setRoom({A, false, false, "", true, 8}));
	EXPECT_NE("", setRoom({A, true, true, "  ", false, 0}));
	EXPECT_NE("", setRoom({A, true, true, std::string(46, 'x'), false, 0}));
	EXPECT_NE("", setRoom({"unknown", true, true, "x", false, 0}));
	EXPECT_EQ(Commands(), mHeater.take());

	EXPECT_EQ("", setRoom({A, false, false, "", true, 5}));
	EXPECT_EQ(Commands({"off0"}), mHeater.take());
	EXPECT_FALSE(room(A).HeaterOn);
	mController->measurement(A, 18);
	EXPECT_EQ(Commands({"on5"}), mHeater.take());
}

TEST_F(Heating, WorksWithoutDatabase)
{
	start();
	mDal.mFail = true;
	EXPECT_TRUE(mController->measurement(A, 18).Room.HeaterOn);
	EXPECT_EQ("", mController->setTemperature(A, 22));
	EXPECT_EQ("Database error", setRoom({A, true, true, "Living", false, 0}));
	EXPECT_FALSE(room(A).HasName);
	EXPECT_EQ(Commands({"on0"}), mHeater.take());
	mDal.mFail = false;
	for (int i = 0; i < 130 && mDal.mSaved == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
	mController->flush();
	EXPECT_DOUBLE_EQ(22, mDal.mConfig.Rooms[0].SetTemperature); // Retried
}

TEST_F(Heating, StoresMeasurementsAndHeaterChanges)
{
	start();
	mController->measurement(A, 18);
	mController->measurement(A, 18);
	mSeconds += 200;
	mController->checkTimeouts();
	mController->flush();
	EXPECT_EQ(2u, mDal.mTemperatures.size());
	EXPECT_EQ(std::make_pair(20.0, true), mDal.mStates.at(0));
	EXPECT_EQ(std::vector<bool>({true, false}), mDal.mHeaterStates);
}

TEST_F(Heating, FollowsTheSchedule)
{
	start();
	// Not sorted
	EXPECT_EQ("", setSchedule(A, {{22 * 60 + 30, 17}, {6 * 60 + 30, 21.04}}));
	EXPECT_DOUBLE_EQ(21, room(A).SetTemperature); // Immediately
	EXPECT_EQ(6 * 60 + 30, room(A).Schedule.at(0).Minute);
	EXPECT_DOUBLE_EQ(21, setTemperatureAt(0, 22, 29));
	EXPECT_DOUBLE_EQ(17, setTemperatureAt(0, 22, 30));
	EXPECT_DOUBLE_EQ(17, setTemperatureAt(1, 0, 0));
	EXPECT_DOUBLE_EQ(17, setTemperatureAt(1, 6, 29));
	EXPECT_DOUBLE_EQ(21, setTemperatureAt(1, 6, 31)); // The exact minute was missed
	EXPECT_DOUBLE_EQ(20, room(B).SetTemperature);
	mController->flush();
	EXPECT_DOUBLE_EQ(21, mDal.mConfig.Rooms[0].SetTemperature);
	EXPECT_EQ(Commands(), mHeater.take()); // Only a measurement switches
}

TEST_F(Heating, ManualTemperatureIsValidUntilTheNextTime)
{
	start();
	setSchedule(A, {{420, 21}, {1320, 17}});
	mController->setTemperature(A, 23);
	EXPECT_DOUBLE_EQ(23, setTemperatureAt(0, 21, 59));
	setSchedule(A, {{420, 21}, {1320, 16}}); // Another part changed
	EXPECT_DOUBLE_EQ(23, room(A).SetTemperature);
	EXPECT_DOUBLE_EQ(16, setTemperatureAt(0, 22, 0));
	mController->setTemperature(A, 23);
	setSchedule(A, {{420, 21}, {1320, 15}}); // The current part changed
	EXPECT_DOUBLE_EQ(15, room(A).SetTemperature);
	EXPECT_EQ("", setSchedule(A, {}));
	EXPECT_DOUBLE_EQ(15, setTemperatureAt(1, 12, 0));
}

TEST_F(Heating, ScheduleWithOneTimeEndsAManualTemperatureEachDay)
{
	start();
	setSchedule(A, {{420, 19}});
	mController->setTemperature(A, 23);
	EXPECT_DOUBLE_EQ(23, setTemperatureAt(1, 6, 59));
	EXPECT_DOUBLE_EQ(19, setTemperatureAt(1, 7, 0));
}

TEST_F(Heating, ScheduleWorksAfterARestart)
{
	start();
	setSchedule(A, {{420, 21}, {1320, 17}});
	mMinutes = at(0, 23, 0); // Passed while the server was down
	start();
	mController->checkSchedules();
	EXPECT_DOUBLE_EQ(17, room(A).SetTemperature);
}

TEST_F(Heating, ScheduleWithDays)
{
	const int SATURDAY = 1 << 5;
	const int WEEKDAYS = 0x1F;
	start();
	EXPECT_EQ("", setSchedule(A, {{420, 21, WEEKDAYS}, {540, 22, SATURDAY}, {1320, 17, WEEKDAYS | SATURDAY}, {420, 18, SATURDAY}}));
	EXPECT_DOUBLE_EQ(22, room(A).SetTemperature); // Saturday 12:00
	EXPECT_DOUBLE_EQ(17, setTemperatureAt(0, 22, 0));
	EXPECT_DOUBLE_EQ(17, setTemperatureAt(1, 12, 0)); // Nothing on Sunday
	EXPECT_DOUBLE_EQ(17, setTemperatureAt(2, 6, 59));
	EXPECT_DOUBLE_EQ(21, setTemperatureAt(2, 7, 0)); // Monday
	EXPECT_DOUBLE_EQ(21, setTemperatureAt(6, 7, 0)); // Friday
	EXPECT_DOUBLE_EQ(17, setTemperatureAt(7, 6, 59));
	EXPECT_DOUBLE_EQ(18, setTemperatureAt(7, 7, 0)); // Saturday
	EXPECT_DOUBLE_EQ(22, setTemperatureAt(7, 9, 0));

	// Once a week
	setSchedule(A, {{420, 19, SATURDAY}});
	EXPECT_DOUBLE_EQ(19, room(A).SetTemperature);
	mController->setTemperature(A, 23);
	EXPECT_DOUBLE_EQ(23, setTemperatureAt(14, 6, 59));
	EXPECT_DOUBLE_EQ(19, setTemperatureAt(14, 7, 0));

	EXPECT_NE("", setSchedule(A, {{420, 21, 3}, {420, 20, 2}}));
	EXPECT_NE("", setSchedule(A, {{420, 21, 0}}));
	EXPECT_NE("", setSchedule(A, {{420, 21, 128}}));
}

TEST_F(Heating, DisabledSchedule)
{
	start();
	setSchedule(A, {{420, 21}, {1320, 17}});
	EXPECT_EQ("", enableSchedule(A, false));
	EXPECT_FALSE(room(A).ScheduleEnabled);
	EXPECT_TRUE(room(B).ScheduleEnabled);
	mController->setTemperature(A, 12);
	EXPECT_DOUBLE_EQ(12, setTemperatureAt(0, 23, 0));
	EXPECT_EQ("", setSchedule(A, {{420, 21}, {1320, 18}})); // Kept for later
	mController->flush();
	start(); // Also after a restart
	EXPECT_DOUBLE_EQ(12, setTemperatureAt(1, 12, 0));
	EXPECT_EQ(2u, room(A).Schedule.size());
	EXPECT_EQ("", enableSchedule(A, true));
	EXPECT_DOUBLE_EQ(21, room(A).SetTemperature);
	EXPECT_NE("", enableSchedule("unknown", true));
	mDal.mFail = true;
	EXPECT_EQ("Database error", enableSchedule(A, false));
	EXPECT_TRUE(room(A).ScheduleEnabled);
}

TEST_F(Heating, InvalidScheduleIsRefused)
{
	start();
	EXPECT_EQ("", setSchedule(A, {{420, 21}}));
	EXPECT_NE("", setSchedule("unknown", {{420, 21}}));
	EXPECT_NE("", setSchedule(A, {{-1, 21}}));
	EXPECT_NE("", setSchedule(A, {{1440, 21}}));
	EXPECT_NE("", setSchedule(A, {{60, 21}, {60, 20}}));
	EXPECT_NE("", setSchedule(A, {{60, 9.9}}));
	EXPECT_NE("", setSchedule(A, {{60, 26.1}}));
	EXPECT_NE("", setSchedule(A, {{60, std::nan("")}}));
	std::vector<DalNs::SchedulePoint> many;
	for (int i = 0; i < 51; ++i) many.push_back({i, 20});
	EXPECT_NE("", setSchedule(A, many));
	mDal.mFail = true;
	EXPECT_EQ("Database error", setSchedule(A, {}));
	EXPECT_EQ(1u, room(A).Schedule.size());
}

TEST(RelaisScheduler, SpreadsCommandsAndKeepsTheLast)
{
	HeaterStub heater;
	RelaisScheduler scheduler(&heater, std::chrono::milliseconds(200));
	scheduler.heaterOn(0);
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	scheduler.heaterOn(1);
	scheduler.heaterOn(2);
	scheduler.heaterOff(1);
	EXPECT_EQ(Commands({"on0"}), heater.take());
	std::this_thread::sleep_for(std::chrono::milliseconds(250));
	EXPECT_EQ(Commands({"off1"}), heater.take());
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	EXPECT_EQ(Commands({"on2"}), heater.take());
	std::this_thread::sleep_for(std::chrono::milliseconds(250));
	EXPECT_EQ(Commands(), heater.take());
}
