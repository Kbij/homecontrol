/*
 * HeatingServer.cpp
 */

#include "Comm/HeatingServer.h"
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
		mSubscribed(false)
	{
	}

	tcp::socket& socket() { return mSocket; }
	bool subscribed() const { return mSubscribed; }
	std::chrono::steady_clock::time_point lastReceived() const { return mLastReceived; }

	// The object exists long before a client connects: the idle time starts here
	void start()
	{
		mLastReceived = std::chrono::steady_clock::now();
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
		if (!mSocket.is_open()) return;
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
	bool receive(const std::string& line)
	{
		Json::Value message;
		try
		{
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

	void handle(const Json::Value& message)
	{
		if (!message["type"].isString()) return;
		const std::string type = message["type"].asString();
		if (type == "temperature") temperature(message);
		else if (type == "subscribe") subscribe();
		else if (type == "ping") ping();
		else if (type == "setTemperature") setTemperature(message);
		else if (type == "setRoom") setRoom(message);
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

		std::weak_ptr<HeatingSession> weak = shared_from_this();
		std::shared_ptr<boost::asio::io_context> context = mServer->mContext;
		mServer->mController->setRoom(change, [weak, context](const std::string& error)
		{
			boost::asio::post(*context, [weak, error]
			{
				if (auto self = weak.lock()) self->finished(error);
			});
		});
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
};

HeatingServer::HeatingServer(LogicNs::HeatingController* controller, int port, int idleTimeoutSeconds):
	mController(controller),
	mIdleTimeoutSeconds(idleTimeoutSeconds),
	mContext(std::make_shared<boost::asio::io_context>()),
	mAcceptor(*mContext, tcp::endpoint(tcp::v4(), port)),
	mTimer(*mContext),
	mSessions(),
	mBroadcastPending(false),
	mThread()
{
	LOG(INFO) << "Heating server on port: " << this->port();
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
	const auto limit = std::chrono::steady_clock::now() - std::chrono::seconds(mIdleTimeoutSeconds);
	for (const auto& session: std::set<SessionPtr>(mSessions))
	{
		if (session->lastReceived() < limit) session->close("no messages received");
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
		message["rooms"].append(value);
	}
	return toLine(message);
}

} /* namespace CommNs */
