/*
 * CommRouter.cpp
 *
 *  Created on: Jun 4, 2016
 *      Author: koen
 */

#include "Logic/CommRouter.h"
#include "Comm/CommServerIf.h"
#include "CommObjects/RoomTemperature.h"
#include "CommObjects/RoomList.h"
#include "CommObjects/SetTemperature.h"
#include "CommObjects/TemperatureMonitoring.h"
#include "CommObjects/TemperatureUp.h"
#include "CommObjects/TemperatureDown.h"
#include <glog/logging.h>

namespace
{
const double SET_TEMP_DELTA = 0.2;

std::string displayName(const LogicNs::RoomState& room)
{
	return room.HasName ? room.Name : room.RoomId;
}
}

namespace LogicNs {

CommRouter::CommRouter(CommNs::CommServerIf* server, HeatingController* controller):
	mCommServer(server),
	mController(controller),
	mDataMutex(),
	mMonitoringClients(),
	mLastStates()
{
	mCommServer->registerCommListener(this);
	mController->registerListener(this);
}

CommRouter::~CommRouter()
{
	mController->unRegisterListener(this);
	mCommServer->unRegisterCommListener(this);
}

void CommRouter::clientConnected(const std::string& name)
{
	LOG(INFO) << "Client connected: " << name;
}

void CommRouter::clientDisConnected(const std::string& name)
{
	std::lock_guard<std::mutex> lock(mDataMutex);
	LOG(INFO) << "Client disconnected, disable monitoring for: " << name;
	mMonitoringClients.erase(name);
}

void CommRouter::receiveObject(const std::string name, const CommNs::CommObjectIf* object)
{
	if (const CommNs::TemperatureMonitoring* monitoring = dynamic_cast<const CommNs::TemperatureMonitoring*>(object))
	{
		LOG(INFO) << (monitoring->monitoringEnabled() ? "Enable" : "Disable") << " monitoring for: " << name;
		std::lock_guard<std::mutex> lock(mDataMutex);
		if (monitoring->monitoringEnabled())
		{
			mMonitoringClients.insert(name);
			sendRooms(name);
		}
		else
		{
			mMonitoringClients.erase(name);
		}
	}
	else if (const CommNs::TemperatureUp* up = dynamic_cast<const CommNs::TemperatureUp*>(object))
	{
		mController->changeSetTemperature(up->roomId(), SET_TEMP_DELTA);
	}
	else if (const CommNs::TemperatureDown* down = dynamic_cast<const CommNs::TemperatureDown*>(object))
	{
		mController->changeSetTemperature(down->roomId(), -SET_TEMP_DELTA);
	}
}

void CommRouter::roomChanged(const RoomState& room)
{
	// The protocol can't tell that there is no temperature yet
	if (!room.HasTemperature) return;

	std::lock_guard<std::mutex> lock(mDataMutex);
	auto last = mLastStates.find(room.RoomId);
	const bool listChanged = last == mLastStates.end() || displayName(last->second) != displayName(room);
	const bool setTemperatureChanged = !listChanged && last->second.SetTemperature != room.SetTemperature;
	mLastStates[room.RoomId] = room;

	for (const auto& client: mMonitoringClients)
	{
		if (listChanged)
		{
			sendRooms(client);
		}
		else if (setTemperatureChanged)
		{
			mCommServer->sendObject(client, new CommNs::SetTemperature(room.RoomId, room.SetTemperature));
		}
		else
		{
			mCommServer->sendObject(client, new CommNs::RoomTemperature(room.RoomId, room.Temperature));
		}
	}
}

// Caller must hold mDataMutex
void CommRouter::sendRooms(const std::string& client)
{
	CommNs::RoomList* roomList = new CommNs::RoomList();
	for (const auto& room: mController->rooms())
	{
		if (!room.HasTemperature) continue;
		CommNs::Room newRoom;
		newRoom.RoomId = room.RoomId;
		newRoom.RoomName = displayName(room);
		newRoom.RoomTemperature = room.Temperature;
		newRoom.SetTemperature = room.SetTemperature;
		roomList->addRoom(newRoom);
	}
	//CommServer takes ownership of the object (and free's the object)
	mCommServer->sendObject(client, roomList);
}

} /* namespace LogicNs */
