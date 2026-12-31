/*
 * HeatingServer.cpp
 */

#include "Comm/HeatingServer.h"
#include "Comm/AppLogin.h"
#include <json/json.h>
#include <glog/logging.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <istream>

using boost::asio::ip::tcp;

namespace
{
const size_t MAX_LINE = 64 * 1024;
const size_t MAX_LINE_BEFORE_LOGIN = 512;
const size_t MAX_SEND_QUEUE = 1024 * 1024;
const size_t MAX_SESSIONS = 64;
const int MAX_HISTORY_MINUTES = 44640;
const int MAX_HISTORY_POINTS = 500;

std::string toLine(const Json::Value& message)
{
	Json::StreamWriterBuilder builder;
	builder["indentation"] = "";
	builder["precision"] = 6;
	return Json::writeString(builder, message) + "\n";
}

// Enough for a display; also hides the rounding errors of the calculations
double rounded(double temperature)
{
	return std::round(temperature * 100) / 100;
}

// Letters, digits and '-'
bool isIdentifier(const std::string& text, size_t minLength, size_t maxLength)
{
	return text.size() >= minLength && text.size() <= maxLength && std::all_of(text.begin(), text.end(), [](char c)
	{
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
	});
}

// A phone can only show and change the rooms. A measurement from there could keep the heating on.
bool isAllowedForApp(const std::string& type)
{
	return type == "subscribe" || type == "setTemperature" || type == "setSchedule" || type == "setScheduleEnabled" || type == "ping";
}

// HH:MM to the minute of the day, or -1
int parseTime(const std::string& text)
{
	if (text.size() != 5 || text[2] != ':') return -1;
	for (int i: {0, 1, 3, 4}) if (text[i] < '0' || text[i] > '9') return -1;
	const int hour = (text[0] - '0') * 10 + text[1] - '0';
	const int minute = (text[3] - '0') * 10 + text[4] - '0';
	return hour < 24 && minute < 60 ? hour * 60 + minute : -1;
}

// [1..7], 1 is Monday, to bits. Without days: every day. 0 when invalid.
int parseDays(const Json::Value& days)
{
	if (days.isNull()) return DalNs::ALL_DAYS;
	if (!days.isArray()) return 0;
	int result = 0;
	for (const auto& day: days)
	{
		if (!day.isInt() || day.asInt() < 1 || day.asInt() > 7) return 0;
		result |= 1 << (day.asInt() - 1);
	}
	return result;
}

Json::Value scheduleValue(const std::vector<DalNs::SchedulePoint>& schedule)
{
	Json::Value result(Json::arrayValue);
	for (const auto& point: schedule)
	{
		const int hour = point.Minute / 60;
		const int minute = point.Minute % 60;
		Json::Value value;
		value["time"] = std::string{char('0' + hour / 10), char('0' + hour % 10), ':', char('0' + minute / 10), char('0' + minute % 10)};
		value["setTemperature"] = point.SetTemperature;
		value["days"] = Json::Value(Json::arrayValue);
		for (int day = 0; day < 7; ++day) if (point.Days & (1 << day)) value["days"].append(day + 1);
		result.append(value);
	}
	return result;
}

Json::Value nameValue(const LogicNs::RoomState& room)
{
	return room.HasName ? Json::Value(room.Name) : Json::Value();
}
}

namespace CommNs {

class HeatingSession: public std::enable_shared_from_this<HeatingSession>
{
public:
	HeatingSession(HeatingServer* server):
		mServer(server),
		mSocket(*server->mContext),
		mBuffer(MAX_LINE),
		mQueuedBytes(0),
		mLastReceived(std::chrono::steady_clock::now()),
		mSubscribed(false),
		mSecured(!server->mPassword.empty()),
		mLoggedIn(!mSecured),
		mClosing(false),
		mReceivedCount(0),
		mSentCount(0)
	{
	}

	tcp::socket& socket() { return mSocket; }
	bool subscribed() const { return mSubscribed; }
	bool loggedIn() const { return mLoggedIn; }
	std::chrono::steady_clock::time_point lastReceived() const { return mLastReceived; }

	// The object exists long before a client connects: the idle time starts here
	void start()
	{
		mLastReceived = std::chrono::steady_clock::now();
		if (mSecured)
		{
			try
			{
				mNonce = createNonce();
			}
			catch (const std::exception& ex)
			{
				close(ex.what());
				return;
			}
			Json::Value hello;
			hello["type"] = "hello";
			hello["protocol"] = APP_PROTOCOL_VERSION;
			hello["nonce"] = mNonce;
			sendRaw(toLine(hello));
		}
		read();
	}

	void read()
	{
		auto self = shared_from_this();
		boost::asio::async_read_until(mSocket, mBuffer, '\n', [self](const boost::system::error_code& error, size_t)
		{
			if (error)
			{
				// Also when the line is too long
				self->close(error.message());
				return;
			}
			std::istream stream(&self->mBuffer);
			std::string line;
			std::getline(stream, line);
			self->mLastReceived = std::chrono::steady_clock::now();
			if (self->receive(line)) self->read();
		});
	}

	void send(const std::string& line)
	{
		if (!mSecured)
		{
			sendRaw(line);
			return;
		}
		// Without the line end
		const std::string mac = messageMac(mSessionKey, 'S', mSentCount++, line.substr(0, line.size() - 1));
		sendRaw(mac + " " + line);
	}

	void sendRaw(const std::string& line)
	{
		if (!mSocket.is_open() || mClosing) return;
		if (mQueuedBytes + line.size() > MAX_SEND_QUEUE)
		{
			close("does not read");
			return;
		}
		mQueuedBytes += line.size();
		mQueue.push_back(line);
		if (mQueue.size() == 1) write();
	}

	void close(const std::string& reason)
	{
		if (!mSocket.is_open()) return;
		LOG(INFO) << "Heating client " << mName << " disconnected: " << reason;
		boost::system::error_code error;
		mSocket.close(error);
		mServer->mSessions.erase(shared_from_this());
	}

	void setName(const std::string& name) { mName = name; }

private:
	void write()
	{
		auto self = shared_from_this();
		boost::asio::async_write(mSocket, boost::asio::buffer(mQueue.front()), [self](const boost::system::error_code& error, size_t)
		{
			if (error)
			{
				self->close(error.message());
				return;
			}
			self->mQueuedBytes -= self->mQueue.front().size();
			self->mQueue.pop_front();
			if (!self->mQueue.empty()) self->write();
			else if (self->mClosing) self->close("login refused");
		});
	}

	void sendError(const std::string& text)
	{
		Json::Value message;
		message["type"] = "error";
		message["message"] = text;
		send(toLine(message));
	}

	// Returns false when the connection was closed
	bool receive(const std::string& received)
	{
		std::string line(received);
		Json::Value message;
		try
		{
			if (!mLoggedIn)
			{
				login(line);
				return mSocket.is_open() && !mClosing;
			}
			if (mSecured)
			{
				const std::string json = line.size() > APP_MAC_LENGTH ? line.substr(APP_MAC_LENGTH + 1) : "";
				if (json.empty() || line[APP_MAC_LENGTH] != ' ' ||
					!equalConstantTime(line.substr(0, APP_MAC_LENGTH), messageMac(mSessionKey, 'C', mReceivedCount, json)))
				{
					close("invalid signature");
					return false;
				}
				++mReceivedCount;
				line = json;
			}
			Json::Reader reader(Json::Features::strictMode());
			if (!reader.parse(line, message, false) || !message.isObject())
			{
				close("invalid JSON");
				return false;
			}
			handle(message);
		}
		catch (const std::exception& ex)
		{
			close(ex.what());
		}
		return mSocket.is_open();
	}

	void login(const std::string& line)
	{
		Json::Value message;
		Json::Reader reader(Json::Features::strictMode());
		if (line.size() > MAX_LINE_BEFORE_LOGIN || !reader.parse(line, message, false) || !message.isObject() ||
			message["type"] != "login" || !message["clientId"].isString() || !message["nonce"].isString() || !message["mac"].isString())
		{
			refuse("invalid_login");
			return;
		}
		const std::string clientId = message["clientId"].asString();
		const std::string appNonce = message["nonce"].asString();
		if (!isIdentifier(clientId, 1, 64) || !isIdentifier(appNonce, 32, 64))
		{
			refuse("invalid_login");
			return;
		}
		const AppLogin login(mServer->mPassword, mNonce, appNonce, clientId);
		if (!equalConstantTime(message["mac"].asString(), login.ClientMac))
		{
			refuse("wrong_password");
			return;
		}

		mClientId = clientId;
		// When the wifi failed, the previous connection of this phone still looks alive
		for (const auto& session: std::set<HeatingServer::SessionPtr>(mServer->mSessions))
		{
			if (session.get() != this && session->mClientId == mClientId) session->close("replaced by a new connection");
		}
		LOG(INFO) << "Heating client " << mName << " logged in: " << clientId;
		Json::Value welcome;
		welcome["type"] = "welcome";
		welcome["mac"] = login.ServerMac;
		sendRaw(toLine(welcome));
		mSessionKey = login.SessionKey;
		mLoggedIn = true;
	}

	// Closes when the answer is sent
	void refuse(const std::string& code)
	{
		LOG(WARNING) << "Heating client " << mName << ", login refused: " << code;
		Json::Value message;
		message["type"] = "error";
		message["code"] = code;
		sendRaw(toLine(message));
		mClosing = true;
	}

	void handle(const Json::Value& message)
	{
		if (!message["type"].isString()) return;
		const std::string type = message["type"].asString();
		if (mSecured && !isAllowedForApp(type)) return;
		if (type == "temperature") temperature(message);
		else if (type == "subscribe") subscribe();
		else if (type == "ping") ping();
		else if (type == "setTemperature") setTemperature(message);
		else if (type == "setRoom") setRoom(message);
		else if (type == "setSchedule") setSchedule(message);
		else if (type == "setScheduleEnabled") setScheduleEnabled(message);
		else if (type == "history") history(message);
	}

	void temperature(const Json::Value& message)
	{
		LogicNs::MeasurementResult result = LogicNs::MeasurementResult();
		if (message["sensorId"].isString() && message["temperature"].isNumeric())
		{
			const std::string sensorId = message["sensorId"].asString();
			result = mServer->mController->measurement(sensorId, message["temperature"].asDouble());
			if (result.Accepted && sensorId != mSensorId)
			{
				mSensorId = sensorId;
				replaceOldConnection();
			}
		}

		Json::Value ack;
		ack["type"] = "ack";
		if (message["seq"].isIntegral()) ack["seq"] = message["seq"];
		ack["accepted"] = result.Accepted;
		ack["name"] = result.HasRoom ? nameValue(result.Room) : Json::Value();
		ack["setTemperature"] = result.HasRoom ? Json::Value(result.Room.SetTemperature) : Json::Value();
		ack["heaterOn"] = result.HasRoom && result.Room.HeaterOn;
		send(toLine(ack));
	}

	// The sensor reconnected, and the old connection was not closed properly
	void replaceOldConnection()
	{
		for (const auto& session: std::set<HeatingServer::SessionPtr>(mServer->mSessions))
		{
			if (session.get() != this && session->mSensorId == mSensorId) session->close("replaced by a new connection");
		}
	}

	void subscribe()
	{
		mSubscribed = true;
		send(mServer->roomsMessage());
	}

	void ping()
	{
		Json::Value pong;
		pong["type"] = "pong";
		send(toLine(pong));
	}

	void setTemperature(const Json::Value& message)
	{
		if (!message["roomId"].isString() || !message["setTemperature"].isNumeric())
		{
			sendError("Invalid setTemperature");
			return;
		}
		finished(mServer->mController->setTemperature(message["roomId"].asString(), message["setTemperature"].asDouble()));
	}

	void setRoom(const Json::Value& message)
	{
		LogicNs::RoomChange change = LogicNs::RoomChange();
		const Json::Value& name = message["name"];
		const Json::Value& output = message["heaterOutput"];
		if (!message["roomId"].isString() || !(name.isNull() || name.isString()) || !(output.isNull() || output.isInt()))
		{
			sendError("Invalid setRoom");
			return;
		}
		change.RoomId = message["roomId"].asString();
		// A missing member stays the same, null clears it
		change.ChangeName = message.isMember("name");
		change.HasName = name.isString();
		if (change.HasName) change.Name = name.asString();
		change.ChangeHeaterOutput = message.isMember("heaterOutput");
		change.HeaterOutput = output.isNull() ? DalNs::NO_HEATER_OUTPUT : output.asInt();
		if (output.isInt() && output.asInt() < 0)
		{
			sendError("Invalid heater output");
			return;
		}

		mServer->mController->setRoom(change, finishedLater());
	}

	void setSchedule(const Json::Value& message)
	{
		const Json::Value& schedule = message["schedule"];
		bool valid = message["roomId"].isString() && schedule.isArray();
		std::vector<DalNs::SchedulePoint> points;
		if (valid)
		{
			for (const auto& point: schedule)
			{
				valid = valid && point.isObject() && point["time"].isString() && point["setTemperature"].isNumeric();
				// The controller refuses an invalid time and invalid days
				if (valid) points.push_back({parseTime(point["time"].asString()), point["setTemperature"].asDouble(), parseDays(point["days"])});
			}
		}
		if (!valid)
		{
			sendError("Invalid setSchedule");
			return;
		}
		mServer->mController->setSchedule(message["roomId"].asString(), points, finishedLater());
	}

	void setScheduleEnabled(const Json::Value& message)
	{
		if (!message["roomId"].isString() || !message["enabled"].isBool())
		{
			sendError("Invalid setScheduleEnabled");
			return;
		}
		mServer->mController->setScheduleEnabled(message["roomId"].asString(), message["enabled"].asBool(), finishedLater());
	}

	// Calls finished on the server thread, if this session still exists
	LogicNs::HeatingController::ResultCallback finishedLater()
	{
		std::weak_ptr<HeatingSession> weak = shared_from_this();
		std::shared_ptr<boost::asio::io_context> context = mServer->mContext;
		return [weak, context](const std::string& error)
		{
			boost::asio::post(*context, [weak, error]
			{
				if (auto self = weak.lock()) self->finished(error);
			});
		};
	}

	// A subscribed client gets the new state by the broadcast
	void finished(const std::string& error)
	{
		if (!error.empty()) sendError(error);
		else if (!mSubscribed && mSocket.is_open()) send(mServer->roomsMessage());
	}

	void history(const Json::Value& message)
	{
		if (!message["roomId"].isString() || !message["minutes"].isInt())
		{
			sendError("Invalid history");
			return;
		}
		const std::string roomId = message["roomId"].asString();
		const int minutes = std::min(std::max(message["minutes"].asInt(), 1), MAX_HISTORY_MINUTES);

		Json::Value answer;
		answer["type"] = "history";
		if (message["requestId"].isIntegral()) answer["requestId"] = message["requestId"];
		answer["roomId"] = roomId;
		answer["points"] = Json::Value(Json::arrayValue);

		std::weak_ptr<HeatingSession> weak = shared_from_this();
		std::shared_ptr<boost::asio::io_context> context = mServer->mContext;
		mServer->mController->history(roomId, minutes, MAX_HISTORY_POINTS,
									  [weak, context, answer](const std::vector<DalNs::TemperaturePoint>& points)
		{
			Json::Value result(answer);
			for (const auto& point: points)
			{
				Json::Value value;
				value["t"] = (Json::Int64) point.Timestamp;
				value["v"] = rounded(point.Temperature);
				value["s"] = point.HasState ? Json::Value(rounded(point.SetTemperature)) : Json::Value();
				value["h"] = point.HasState ? Json::Value(rounded(point.HeaterOn)) : Json::Value();
				result["points"].append(value);
			}
			const std::string line = toLine(result);
			boost::asio::post(*context, [weak, line]
			{
				if (auto self = weak.lock()) self->send(line);
			});
		});
	}

	HeatingServer* mServer;
	tcp::socket mSocket;
	boost::asio::streambuf mBuffer;
	std::deque<std::string> mQueue;
	size_t mQueuedBytes;
	std::chrono::steady_clock::time_point mLastReceived;
	bool mSubscribed;
	std::string mSensorId;
	std::string mName;

	// Only with password
	const bool mSecured;
	bool mLoggedIn; // Always true without password
	bool mClosing; // After the last message in the queue
	std::string mNonce;
	std::string mClientId;
	std::string mSessionKey;
	uint64_t mReceivedCount;
	uint64_t mSentCount;
};

HeatingServer::HeatingServer(LogicNs::HeatingController* controller, int port, int idleTimeoutSeconds,
							 const std::string& password, int loginTimeoutSeconds):
	mController(controller),
	mIdleTimeoutSeconds(idleTimeoutSeconds),
	mPassword(password),
	mLoginTimeoutSeconds(loginTimeoutSeconds),
	mContext(std::make_shared<boost::asio::io_context>()),
	mAcceptor(*mContext, tcp::endpoint(tcp::v4(), port)),
	mTimer(*mContext),
	mSessions(),
	mBroadcastPending(false),
	mThread()
{
	LOG(INFO) << "Heating server on port: " << this->port() << (mPassword.empty() ? "" : ", with login for the app");
	mController->registerListener(this);
	accept();
	checkIdle();
	mThread = std::thread(&HeatingServer::run, this);
}

HeatingServer::~HeatingServer()
{
	mController->unRegisterListener(this);
	mContext->stop();
	mThread.join();
	mSessions.clear();
}

int HeatingServer::port() const
{
	return mAcceptor.local_endpoint().port();
}

void HeatingServer::run()
{
	while (!mContext->stopped())
	{
		try
		{
			mContext->run();
		}
		catch (const std::exception& ex)
		{
			LOG(ERROR) << "Exception in heating server, resuming: " << ex.what();
		}
	}
}

void HeatingServer::accept()
{
	auto session = std::make_shared<HeatingSession>(this);
	mAcceptor.async_accept(session->socket(), [this, session](const boost::system::error_code& error)
	{
		if (error == boost::asio::error::operation_aborted) return;
		if (error)
		{
			LOG(ERROR) << "Accept failed: " << error.message();
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
		else if (mSessions.size() >= MAX_SESSIONS)
		{
			LOG(ERROR) << "Too many heating clients";
		}
		else
		{
			boost::system::error_code ignored;
			auto endpoint = session->socket().remote_endpoint(ignored);
			session->setName(endpoint.address().to_string() + ":" + std::to_string(endpoint.port()));
			LOG(INFO) << "Heating client " << endpoint << " connected";
			mSessions.insert(session);
			session->start();
		}
		accept();
	});
}

void HeatingServer::checkIdle()
{
	const auto now = std::chrono::steady_clock::now();
	for (const auto& session: std::set<SessionPtr>(mSessions))
	{
		const int timeout = session->loggedIn() ? mIdleTimeoutSeconds : mLoginTimeoutSeconds;
		if (session->lastReceived() < now - std::chrono::seconds(timeout)) session->close("no messages received");
	}
	mTimer.expires_after(std::chrono::seconds(1));
	mTimer.async_wait([this](const boost::system::error_code& error)
	{
		if (!error) checkIdle();
	});
}

void HeatingServer::roomChanged(const LogicNs::RoomState&)
{
	boost::asio::post(*mContext, [this]
	{
		// One message for changes that arrive together
		if (mBroadcastPending) return;
		mBroadcastPending = true;
		boost::asio::post(*mContext, [this]{ broadcastRooms(); });
	});
}

void HeatingServer::broadcastRooms()
{
	mBroadcastPending = false;
	std::string line;
	for (const auto& session: std::set<SessionPtr>(mSessions))
	{
		if (!session->subscribed()) continue;
		if (line.empty()) line = roomsMessage();
		session->send(line);
	}
}

std::string HeatingServer::roomsMessage()
{
	Json::Value message;
	message["type"] = "rooms";
	message["rooms"] = Json::Value(Json::arrayValue);
	for (const auto& room: mController->rooms())
	{
		Json::Value value;
		value["roomId"] = room.RoomId;
		value["name"] = nameValue(room);
		value["temperature"] = room.HasTemperature ? Json::Value(rounded(room.Temperature)) : Json::Value();
		value["ageSeconds"] = room.HasTemperature ? Json::Value(room.AgeSeconds) : Json::Value();
		value["setTemperature"] = room.SetTemperature;
		value["heaterOn"] = room.HeaterOn;
		value["heaterOutput"] = room.HeaterOutput == DalNs::NO_HEATER_OUTPUT ? Json::Value() : Json::Value(room.HeaterOutput);
		value["learning"] = room.Learning;
		value["schedule"] = scheduleValue(room.Schedule);
		value["scheduleEnabled"] = room.ScheduleEnabled;
		message["rooms"].append(value);
	}
	return toLine(message);
}

} /* namespace CommNs */
