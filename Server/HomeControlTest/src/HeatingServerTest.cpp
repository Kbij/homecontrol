#include "Comm/HeatingServer.h"
#include "Comm/AppLogin.h"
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
		Json::Value value;
		Json::Reader().parse(receiveLine(), value);
		return value;
	}
	// Empty when the connection was closed
	std::string receiveLine()
	{
		while (mData.find('\n') == std::string::npos)
		{
			char buffer[4096];
			ssize_t n = ::recv(mSocket.native_handle(), buffer, sizeof(buffer), 0);
			if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) throw std::runtime_error("nothing received");
			if (n <= 0) return "";
			mData.append(buffer, n);
		}
		std::string line = mData.substr(0, mData.find('\n'));
		mData.erase(0, line.size() + 1);
		return line;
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

TEST_F(HeatingServerTest, Schedule)
{
	TestClient tool(mServer.port());
	Json::Value room = tool.ask(R"({"type":"subscribe"})")["rooms"][0];
	EXPECT_TRUE(room["schedule"].isArray() && room["schedule"].empty());

	const std::string begin = R"({"type":"setSchedule","roomId":"AAAAAAAAAAAA","schedule":)";
	room = tool.ask(begin + R"([{"time":"23:59","setTemperature":18.5},{"time":"00:00","setTemperature":18.5}]})")["rooms"][0];
	EXPECT_EQ(18.5, room["setTemperature"].asDouble());
	EXPECT_EQ("00:00", room["schedule"][0]["time"].asString());
	EXPECT_EQ("23:59", room["schedule"][1]["time"].asString());
	EXPECT_EQ(18.5, room["schedule"][1]["setTemperature"].asDouble());
	EXPECT_EQ(7u, room["schedule"][1]["days"].size()); // Every day
	room = tool.ask(begin + R"([{"time":"07:00","days":[7,1],"setTemperature":20}]})")["rooms"][0];
	ASSERT_EQ(2u, room["schedule"][0]["days"].size());
	EXPECT_EQ(1, room["schedule"][0]["days"][0].asInt());
	EXPECT_EQ(7, room["schedule"][0]["days"][1].asInt());
	EXPECT_TRUE(room["scheduleEnabled"].asBool());
	room = tool.ask(R"({"type":"setScheduleEnabled","roomId":"AAAAAAAAAAAA","enabled":false})")["rooms"][0];
	EXPECT_FALSE(room["scheduleEnabled"].asBool());
	EXPECT_EQ(1u, room["schedule"].size());
	EXPECT_EQ("error", tool.ask(R"({"type":"setScheduleEnabled","roomId":"AAAAAAAAAAAA","enabled":0})")["type"].asString());

	for (const char* bad: {"null}", "[1]}", R"([{"time":"24:00","setTemperature":20}]})", R"([{"time":"7:00","setTemperature":20}]})",
						   R"([{"time":"07:60","setTemperature":20}]})", R"([{"time":"07:00","setTemperature":"20"}]})", R"([{"time":"07:00"}]})",
						   R"([{"time":"07:00","setTemperature":20,"days":[]}]})", R"([{"time":"07:00","setTemperature":20,"days":[0]}]})",
						   R"([{"time":"07:00","setTemperature":20,"days":[8]}]})", R"([{"time":"07:00","setTemperature":20,"days":1}]})"})
	{
		EXPECT_EQ("error", tool.ask(begin + bad)["type"].asString()) << bad;
	}
	EXPECT_TRUE(tool.ask(begin + "[]}")["rooms"][0]["schedule"].empty());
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

TEST(AppLogin, TestValuesOfTheProtocol)
{
	CommNs::AppLogin login("correct-horse-battery", "000102030405060708090a0b0c0d0e0f", "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff", "phone-1");
	EXPECT_EQ("dd7111f78d1000c6045962a181c0467204f5b1f9419a1165ddb188e837f81165", login.ClientMac);
	EXPECT_EQ("dde0f1a6e8824f7372b0e15ed52c0f80b2d8632d44fb181a0c76971f3f019d9a", login.ServerMac);
	EXPECT_EQ("4c2a745c5b7f4f3232c75fa9baf5244f7a0d2ee676de1b3b4d9dc726d82dfe4d",
			  CommNs::messageMac(login.SessionKey, 'C', 0, R"({"id":1,"cmd":"ping"})"));
}

namespace
{
const std::string PASSWORD = "correct-horse-battery";
const std::string APP_NONCE = "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff";

class AppClient: public TestClient
{
public:
	explicit AppClient(int port): TestClient(port), mSent(0), mReceived(0) { mNonce = receive()["nonce"].asString(); }
	Json::Value login(const std::string& password = PASSWORD, const std::string& clientId = "phone-1")
	{
		CommNs::AppLogin login(password, mNonce, APP_NONCE, clientId);
		mKey = login.SessionKey;
		Json::Value answer = ask(R"({"type":"login","clientId":")" + clientId + R"(","nonce":")" + APP_NONCE + R"(","mac":")" + login.ClientMac + "\"}");
		if (answer["type"] == "welcome")
		{
			EXPECT_EQ(login.ServerMac, answer["mac"].asString());
		}
		return answer;
	}
	std::string sign(const std::string& json) { return CommNs::messageMac(mKey, 'C', mSent++, json) + " " + json + "\n"; }
	Json::Value receiveSigned()
	{
		const std::string line = receiveLine();
		if (line.empty()) return Json::Value();
		EXPECT_EQ(CommNs::messageMac(mKey, 'S', mReceived++, line.substr(65)), line.substr(0, 64));
		Json::Value value;
		Json::Reader().parse(line.substr(65), value);
		return value;
	}
	Json::Value askSigned(const std::string& json) { send(sign(json)); return receiveSigned(); }
	std::string mNonce;
private:
	std::string mKey;
	uint64_t mSent;
	uint64_t mReceived;
};

class AppServerTest: public HeatingServerTest
{
protected:
	AppServerTest(): mApp(&mController, 0, 3, PASSWORD, 1) {}
	CommNs::HeatingServer mApp;
};
}

TEST_F(AppServerTest, RoomsAndChanges)
{
	AppClient app(mApp.port());
	EXPECT_EQ("welcome", app.login()["type"].asString());
	EXPECT_EQ(A, app.askSigned(R"({"type":"subscribe"})")["rooms"][0]["roomId"].asString());
	EXPECT_EQ(21, app.askSigned(R"({"type":"setTemperature","roomId":"AAAAAAAAAAAA","setTemperature":21})")["rooms"][0]["setTemperature"].asDouble());
	EXPECT_EQ(1u, app.askSigned(R"({"type":"setSchedule","roomId":"AAAAAAAAAAAA","schedule":[{"time":"07:00","setTemperature":20}]})")["rooms"][0]["schedule"].size());
	EXPECT_FALSE(app.askSigned(R"({"type":"setScheduleEnabled","roomId":"AAAAAAAAAAAA","enabled":false})")["rooms"][0]["scheduleEnabled"].asBool());
	EXPECT_EQ("error", app.askSigned(R"({"type":"setTemperature","roomId":"x","setTemperature":21})")["type"].asString());
	mController.setTemperature(A, 22); // Changed somewhere else
	EXPECT_EQ(22, app.receiveSigned()["rooms"][0]["setTemperature"].asDouble());
}

TEST_F(AppServerTest, OtherMessagesAreIgnored)
{
	AppClient app(mApp.port());
	app.login();
	app.send(app.sign(R"({"type":"temperature","sensorId":"AAAAAAAAAAAA","seq":1,"temperature":5})"));
	app.send(app.sign(R"({"type":"setRoom","roomId":"AAAAAAAAAAAA","name":"x"})"));
	app.send(app.sign(R"({"type":"history","roomId":"AAAAAAAAAAAA","minutes":5})"));
	EXPECT_EQ("pong", app.askSigned(R"({"type":"ping"})")["type"].asString());
	mController.flush();
	EXPECT_FALSE(mController.rooms().at(0).HasTemperature);
	EXPECT_FALSE(mController.rooms().at(0).HasName);
	EXPECT_TRUE(mHeater.take().empty());
}

TEST_F(AppServerTest, RefusedLogins)
{
	AppClient wrong(mApp.port());
	EXPECT_EQ("wrong_password", wrong.login("correct-horse-batterY")["code"].asString());
	EXPECT_EQ("", wrong.receiveLine());
	for (const std::string& bad: {std::string("hello"), std::string("{}"), std::string(R"({"type":"subscribe"})"), std::string(600, ' ')})
	{
		AppClient app(mApp.port());
		EXPECT_EQ("invalid_login", app.ask(bad)["code"].asString()) << bad;
		EXPECT_EQ("", app.receiveLine());
	}
	AppClient badId(mApp.port());
	EXPECT_EQ("invalid_login", badId.login(PASSWORD, "a b")["code"].asString());
	EXPECT_NE(wrong.mNonce, badId.mNonce);
}

TEST_F(AppServerTest, WrongSignatureCloses)
{
	const std::string ping = R"({"type":"ping"})";
	AppClient plain(mApp.port());
	plain.login();
	plain.send(ping + "\n");
	EXPECT_EQ("", plain.receiveLine());

	AppClient repeated(mApp.port());
	repeated.login();
	const std::string line = repeated.sign(ping);
	repeated.send(line);
	EXPECT_EQ("pong", repeated.receiveSigned()["type"].asString());
	repeated.send(line);
	EXPECT_EQ("", repeated.receiveLine());
}

TEST_F(AppServerTest, Connections)
{
	AppClient silent(mApp.port());
	AppClient first(mApp.port());
	first.login();
	AppClient other(mApp.port());
	other.login(PASSWORD, "phone-2");
	AppClient second(mApp.port());
	second.login();
	EXPECT_EQ("", first.receiveLine()); // Replaced
	EXPECT_EQ("", silent.receiveLine()); // Not logged in within 1 second
	EXPECT_EQ("pong", other.askSigned(R"({"type":"ping"})")["type"].asString());
	EXPECT_EQ("pong", second.askSigned(R"({"type":"ping"})")["type"].asString());
}
