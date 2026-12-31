#include "Comm/HeatingServer.h"
#include "Comm/CommServerIf.h"
#include "CommObjects/CommObjectIf.h"
#include "CommObjects/TemperatureMonitoring.h"
#include "CommObjects/TemperatureUp.h"
#include "Logic/CommRouter.h"
#include "HeatingStubs.h"
#include "gtest/gtest.h"
#include <json/json.h>
#include <sys/socket.h>

namespace
{
const std::string A = "AAAAAAAAAAAA";

class TestClient
{
public:
	explicit TestClient(int port): mSocket(mContext)
	{
		mSocket.connect({boost::asio::ip::address_v4::loopback(), (unsigned short) port});
		timeval timeout = {5, 0};
		setsockopt(mSocket.native_handle(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	}
	void send(const std::string& text) { boost::asio::write(mSocket, boost::asio::buffer(text)); }
	// Null when the connection was closed
	Json::Value receive()
	{
		while (mData.find('\n') == std::string::npos)
		{
			char buffer[4096];
			ssize_t n = ::recv(mSocket.native_handle(), buffer, sizeof(buffer), 0);
			if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) throw std::runtime_error("nothing received");
			if (n <= 0) return Json::Value();
			mData.append(buffer, n);
		}
		std::string line = mData.substr(0, mData.find('\n'));
		mData.erase(0, line.size() + 1);
		Json::Value value;
		Json::Reader().parse(line, value);
		return value;
	}
	Json::Value ask(const std::string& text) { send(text + "\n"); return receive(); }
private:
	boost::asio::io_context mContext;
	boost::asio::ip::tcp::socket mSocket;
	std::string mData;
};

class HeatingServerTest: public testing::Test
{
protected:
	HeatingServerTest(): mController(prepare(), &mHeater), mServer(&mController, 0, 2) { mController.flush(); }
	DalNs::HeatingDalIf* prepare() { mDal.addRoom(A, 0, 20.5); return &mDal; }
	HeatingDalStub mDal;
	HeaterStub mHeater;
	LogicNs::HeatingController mController;
	CommNs::HeatingServer mServer;
};
}

TEST_F(HeatingServerTest, Measurement)
{
	TestClient sensor(mServer.port());
	// Split over two packets, and with a Windows line end
	sensor.send(R"({"type":"temperature","sensorId":"AAAAAAAAAAAA",)");
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	Json::Value ack = sensor.ask(R"("seq":17,"temperature":18.5,"unknown":[1]})" "\r");
	EXPECT_EQ("ack", ack["type"].asString());
	EXPECT_EQ(17, ack["seq"].asInt());
	EXPECT_TRUE(ack["accepted"].asBool());
	EXPECT_TRUE(ack["name"].isNull());
	EXPECT_EQ(20.5, ack["setTemperature"].asDouble());
	EXPECT_TRUE(ack["heaterOn"].asBool());

	EXPECT_FALSE(sensor.ask(R"({"type":"temperature","sensorId":"AAAAAAAAAAAA","seq":18,"temperature":85.0})")["accepted"].asBool());
	EXPECT_FALSE(sensor.ask(R"({"type":"temperature","sensorId":"AAAAAAAAAAAA","temperature":"18"})")["accepted"].asBool());
}

TEST_F(HeatingServerTest, SubscribeAndChange)
{
	TestClient tool(mServer.port());
	Json::Value room = tool.ask(R"({"type":"subscribe"})")["rooms"][0];
	EXPECT_EQ(A, room["roomId"].asString());
	EXPECT_TRUE(room.isMember("temperature") && room["temperature"].isNull() && room["ageSeconds"].isNull());
	EXPECT_EQ(0, room["heaterOutput"].asInt());
	EXPECT_TRUE(room["learning"].asBool());

	room = tool.ask(R"({"type":"setTemperature","roomId":"AAAAAAAAAAAA","setTemperature":21})")["rooms"][0];
	EXPECT_EQ(21, room["setTemperature"].asDouble());
	room = tool.ask(R"({"type":"setRoom","roomId":"AAAAAAAAAAAA","name":"Café","heaterOutput":null})")["rooms"][0];
	EXPECT_EQ("Café", room["name"].asString());
	EXPECT_TRUE(room["heaterOutput"].isNull());
	room = tool.ask(R"({"type":"setRoom","roomId":"AAAAAAAAAAAA","name":null})")["rooms"][0];
	EXPECT_TRUE(room["name"].isNull());

	mController.measurement(A, 18.123);
	room = tool.receive()["rooms"][0];
	EXPECT_EQ(18.12, room["temperature"].asDouble());

	EXPECT_EQ("error", tool.ask(R"({"type":"setTemperature","roomId":"x","setTemperature":21})")["type"].asString());
	EXPECT_EQ("error", tool.ask(R"({"type":"setTemperature","roomId":"AAAAAAAAAAAA","setTemperature":null})")["type"].asString());
	EXPECT_EQ("error", tool.ask(R"({"type":"setRoom","roomId":"AAAAAAAAAAAA","heaterOutput":-1})")["type"].asString());
	EXPECT_EQ("error", tool.ask(R"({"type":"setRoom","roomId":"AAAAAAAAAAAA","heaterOutput":8})")["type"].asString());
	EXPECT_EQ("pong", tool.ask(R"({"type":"nonsense"})" "\n" R"({"type":"ping"})")["type"].asString());
}

TEST_F(HeatingServerTest, HistoryIsAlwaysAnswered)
{
	TestClient tool(mServer.port());
	mDal.mHistory = {{1798708800, 20.555, false, 0, 0}, {1798708830, 20.6, true, 20.5, 0.4}};
	Json::Value answer = tool.ask(R"({"type":"history","requestId":7,"roomId":"AAAAAAAAAAAA","minutes":60})");
	EXPECT_EQ(7, answer["requestId"].asInt());
	EXPECT_EQ(1798708800, answer["points"][0]["t"].asInt64());
	EXPECT_TRUE(answer["points"][0].isMember("s") && answer["points"][0]["s"].isNull() && answer["points"][0]["h"].isNull());
	EXPECT_EQ(20.5, answer["points"][1]["s"].asDouble());
	EXPECT_EQ(0.4, answer["points"][1]["h"].asDouble());
	mDal.mFail = true;
	answer = tool.ask(R"({"type":"history","requestId":8,"roomId":"x","minutes":999999999})");
	EXPECT_EQ(8, answer["requestId"].asInt());
	EXPECT_TRUE(answer["points"].isArray() && answer["points"].empty());
}

TEST_F(HeatingServerTest, BadInputClosesOnlyThatConnection)
{
	TestClient good(mServer.port());
	for (const std::string& bad: {std::string("hello\n"), std::string("[]\n"), std::string(5000, '[') + "\n", std::string(70000, 'x')})
	{
		TestClient client(mServer.port());
		client.send(bad);
		EXPECT_TRUE(client.receive().isNull());
	}
	EXPECT_EQ("pong", good.ask(R"({"type":"ping"})")["type"].asString());
}

TEST_F(HeatingServerTest, SilentAndReplacedConnectionsAreClosed)
{
	const std::string measurement = R"({"type":"temperature","sensorId":"AAAAAAAAAAAA","seq":1,"temperature":18})";
	TestClient first(mServer.port());
	first.ask(measurement);
	TestClient second(mServer.port());
	second.ask(measurement);
	EXPECT_TRUE(first.receive().isNull());
	EXPECT_EQ("ack", second.ask(measurement)["type"].asString());
	EXPECT_TRUE(second.receive().isNull()); // Idle timeout is 2 seconds in this test
}

TEST_F(HeatingServerTest, IdleTimeStartsWhenTheClientConnects)
{
	// Longer than the idle timeout without any client
	std::this_thread::sleep_for(std::chrono::milliseconds(2500));
	TestClient client(mServer.port());
	std::this_thread::sleep_for(std::chrono::milliseconds(1200));
	EXPECT_EQ("pong", client.ask(R"({"type":"ping"})")["type"].asString());
}

namespace
{
class CommServerStub: public CommNs::CommServerIf
{
public:
	void registerCommListener(CommNs::CommListenerIf*) {};
	void unRegisterCommListener(CommNs::CommListenerIf*) {};
	void sendObject(const std::string name, CommNs::CommObjectIf* object)
	{
		mSent.push_back(name + ":" + std::to_string(object->objectId()));
		mLastJson = object->json();
		delete object;
	}
	std::vector<std::string> mSent;
	std::string mLastJson;
};
}

TEST_F(HeatingServerTest, AppOnPort5678SeesTheSameRooms)
{
	CommServerStub app;
	LogicNs::CommRouter router(&app, &mController);
	mController.measurement(A, 18);
	EXPECT_TRUE(app.mSent.empty());
	router.receiveObject("app", std::unique_ptr<CommNs::CommObjectIf>(new CommNs::TemperatureMonitoring(R"({"monitoringEnabled":true})")).get());
	mController.measurement(A, 18);
	router.receiveObject("app", std::unique_ptr<CommNs::CommObjectIf>(new CommNs::TemperatureUp(R"({"roomId":"AAAAAAAAAAAA"})")).get());
	EXPECT_NE(std::string::npos, app.mLastJson.find("20.69999") == std::string::npos ? app.mLastJson.find("20.7") : 0) << app.mLastJson;
	router.clientDisConnected("app");
	mController.measurement(A, 18);
	EXPECT_EQ(std::vector<std::string>({"app:21", "app:22", "app:23"}), app.mSent);
}
