/*
 * ObjectWriter.cpp
 *
 *  Created on: Apr 8, 2016
 *      Author: koen
 */

#include "ObjectWriter.h"
#include "CommObjects/CommObjectIf.h"
#include "CommObjects/GpsLocation.h"
#include "CommObjects/MessageObject.h"
#include "CommObjects/KeepAlive.h"
#include <iostream>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <glog/logging.h>

namespace DalNs {

ObjectWriter::ObjectWriter(const DbConfig& config):
	mConfig(config)
{
}

ObjectWriter::~ObjectWriter()
{
}

void ObjectWriter::clientConnected(const std::string& name)
{
	LOG(INFO) << "Client connected: " << name;
	try
	{
		MySqlConnection sess(mConfig);

		std::stringstream insert;
		insert << "INSERT IGNORE INTO Client (clientName)";
		insert << " VALUES (" << quoteSql(name) << "); ";

		sess.query(insert.str());

		std::stringstream update;
		update << "UPDATE Client SET lastMessage = NOW() WHERE clientName = " << quoteSql(name) << ";";
		
		sess.query(update.str());
	}
	catch(const std::exception& ex)
	{
		LOG(ERROR) << "Exception on ClientConnected, Exception: " << ex.what();
	}
}

void ObjectWriter::clientDisConnected(const std::string& name)
{
	LOG(INFO) << "Client disconnected: " << name;
}

void ObjectWriter::receiveObject(const std::string name, const CommNs::CommObjectIf* object)
{
	if (object == nullptr) return;
	try
	{
		std::string insertCmd;
		int batteryLevel = -1;
		if (object->objectId() == 0)
		{
			if(const CommNs::KeepAlive* keepAlive = dynamic_cast<const CommNs::KeepAlive*> (object))
			{
				VLOG(1) << name << ", keep alive received";
				(void) keepAlive;
			}
		}

		if (object->objectId() == 10)
		{
			if(const CommNs::GpsLocation* location = dynamic_cast<const CommNs::GpsLocation*> (object))
			{
				batteryLevel = location->batteryLevel();
				VLOG(1) << name << ", location received: " << location->toString();
				std::stringstream ss;
				time_t time = location->timeStamp();
				std::tm *tm = std::localtime(&time);
				char buffer[32];
				std::strftime(buffer, 32, "%Y-%m-%d %H:%M:%S",tm);
				ss << "INSERT INTO Location (idClient,  latitude, longitude, accuracy, timestamp) ";
				ss << " SELECT idClient, " << location->latitude() << ", " << location->longitude() << ", " << location->accuracy() << ", " << quoteSql(buffer) << " FROM Client where clientName = " << quoteSql(name) << " ";
				insertCmd = ss.str();

			}
		}

		if (object->objectId() == 11)
		{
			if(const CommNs::MessageObject* message = dynamic_cast<const CommNs::MessageObject*> (object))
			{
				VLOG(1) << name << ", message received";
				(void) message;
			}
		}

		MySqlConnection sess(mConfig);

		if  (insertCmd != "")
		{
			sess.query(insertCmd);
		}
		std::stringstream update;
		update << "UPDATE Client SET lastMessage = NOW()";
		if (batteryLevel != -1)
		{
			update << ", batteryLevel = " << batteryLevel;
		}
		update << " WHERE clientName = " << quoteSql(name) << ";";

		sess.query(update.str());

	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "receiveObject, SQLException: " << ex.what();
	}

}
} /* namespace DalNs */
