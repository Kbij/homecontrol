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
	Heating(): mSeconds(1000)
	{
		mDal.addRoom(A, 0, 20);
		mDal.addRoom(B, 3, 20);
	}
	void start()
	{
		mController.reset(new HeatingController(&mDal, &mHeater, [this]
		{
			return HeatingController::TimePoint(std::chrono::seconds(mSeconds.load()));
		}));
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

	std::atomic_int mSeconds;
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
