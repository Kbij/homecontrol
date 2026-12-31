/*
 * HomeControlDal.cpp
 *
 *  Created on: Jun 10, 2016
 *      Author: koen
 */

#include <DAL/HomeControlDal.h>
#include <sstream>
#include <iomanip>
#include <glog/logging.h>


namespace DalNs {

HomeControlDal::HomeControlDal(const DbConfig& config):
	mConfig(config)
{
	LOG(INFO) << "SQL Server: " << config.Server << ", database: " << config.Db;
}

HomeControlDal::~HomeControlDal()
{
}

int HomeControlDal::locationInterval(const std::string& clientId)
{
	VLOG(1) << "Find location interval for client: " << clientId;
	int result = 0;
	try
	{
		std::stringstream select;
		// IFNULL: a freshly-inserted Client row (see ObjectWriter::clientConnected) has no
		// locationInterval yet, so the column is NULL until someone configures one for this
		// client - coalesce that to 0 here instead of letting the NULL->int conversion below
		// throw on every maintenance tick for a brand new client.
		select << "SELECT IFNULL(locationInterval, 0) FROM Client ";
		select << " WHERE clientName = " << quoteSql(clientId);

		MySqlConnection sess(mConfig);


		auto locationInterval = sess.query(select.str());

		if (!locationInterval.empty())
		{
			const DbRow& row = locationInterval.front();
			result = row[0];
		}
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "locationInterval, SQLException: " << ex.what();
	}

	VLOG(1) << "Location interval for client: " << clientId << ": " << result;
	return result;
}

int HomeControlDal::findDevice(const std::string& deviceName)
{
	VLOG(1) << "Find device:: " << deviceName;
	int result = -1;
	try
	{
		MySqlConnection sess(mConfig);

		std::stringstream insert;
		insert << "INSERT IGNORE INTO Client (clientName, locationInterval)";
		insert << " VALUES (" << quoteSql(deviceName) << ", 0); ";

		sess.query(insert.str());

	    std::stringstream select;
		select << "SELECT idClient  FROM Client ";
		select << " WHERE clientName = " << quoteSql(deviceName);

		auto deviceSelect = sess.query(select.str());

		const DbRow& row = deviceSelect.at(0);
		result = row[0];
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "clientConnected, SQLException: " << ex.what();
	}

	VLOG(1) << "DeviceId for client: " << deviceName << ": " << result;
	return result;
}

void HomeControlDal::logLocation(int deviceId, double lat, double lon, double accuracy, double batteryLevel, time_t timestamp)
{
	VLOG(1) << "Log location: " << deviceId;
	try
	{
		std::stringstream insertCmd;
		std::tm *tm = std::localtime(&timestamp);
		char buffer[32];
		std::strftime(buffer, 32, "%Y-%m-%d %H:%M:%S",tm);
		insertCmd << "INSERT INTO Location (idClient,  latitude, longitude, accuracy, timestamp) ";
		insertCmd << " Values (" << deviceId << ", " << lat << ", " << lon << ", " << accuracy << ", " << quoteSql(buffer) << ")";
		VLOG(1) << "insertCmd: " << insertCmd.str();

		MySqlConnection sess(mConfig);

		sess.query(insertCmd.str());

		std::stringstream update;
		update << "UPDATE Client SET lastMessage = NOW(), batteryLevel = " << batteryLevel << " Where idClient = " << deviceId;
		VLOG(1) << "update: " << update.str();
		sess.query(update.str());
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "logLocation, SQLException: " << ex.what();
	}
}

std::string HomeControlDal::adminCode(const std::string& clientId)
{
	VLOG(1) << "Find admin code for client: " << clientId;
	std::string result;
	try
	{
		std::stringstream select;
		// IFNULL: a client with no admin PIN configured has a NULL adminCode column;
		// coalesce that to "" so the string<->NULL conversion doesn't throw, same as
		// locationInterval() does above for its own nullable column.
		select << "SELECT IFNULL(adminCode, '') FROM Client ";
		select << " WHERE clientName = " << quoteSql(clientId);

		MySqlConnection sess(mConfig);

		auto adminCodeResult = sess.query(select.str());

		if (!adminCodeResult.empty())
		{
			const DbRow& row = adminCodeResult.front();
			result = row[0].str();
		}
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "adminCode, SQLException: " << ex.what();
	}

	return result;
}

std::vector<std::string> HomeControlDal::allClientNames()
{
	VLOG(1) << "Find all client names";
	std::vector<std::string> result;
	try
	{
		std::stringstream select;
		select << "SELECT clientName FROM Client ORDER BY clientName";

		MySqlConnection sess(mConfig);

		auto clientResult = sess.query(select.str());
		for (const DbRow& row : clientResult)
		{
			result.push_back(row[0].str());
		}
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "allClientNames, SQLException: " << ex.what();
	}

	return result;
}

std::vector<LocationPoint> HomeControlDal::locationHistory(const std::string& clientId, int minutes)
{
	VLOG(1) << "Location history for client: " << clientId << ", minutes: " << minutes;
	std::vector<LocationPoint> result;
	try
	{
		std::stringstream select;
		select << "SELECT latitude, longitude, UNIX_TIMESTAMP(timestamp) FROM Location ";
		select << " INNER JOIN Client ON Location.idClient = Client.idClient ";
		select << " WHERE Client.clientName = " << quoteSql(clientId) << " ";
		select << " AND timestamp >= NOW() - INTERVAL " << minutes << " MINUTE ";
		select << " ORDER BY timestamp ASC";

		MySqlConnection sess(mConfig);

		auto historyResult = sess.query(select.str());
		for (const DbRow& row : historyResult)
		{
			LocationPoint point;
			point.Latitude = row[0];
			point.Longitude = row[1];
			point.Timestamp = (time_t)(int64_t) row[2];
			result.push_back(point);
		}
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "locationHistory, SQLException: " << ex.what();
	}

	VLOG(1) << "Location history for client: " << clientId << ": " << result.size() << " points";
	return result;
}

void HomeControlDal::updateGeofence(const std::string& clientId, double lat, double lon, double radiusMeters)
{
	VLOG(1) << "Update geofence for client: " << clientId << ", lat: " << lat << ", lon: " << lon << ", radius: " << radiusMeters;
	try
	{
		std::stringstream update;
		// geofenceCreatedAt is only set the *first* time this fires for a fresh geofence
		// (i.e. while it's still NULL) - every later call (a 30-min renewal, or a repeated
		// report of the same fence) only touches geofenceUpdatedAt, leaving the original
		// creation time and center/radius alone. That's what makes CreatedAt vs. UpdatedAt
		// meaningful to show separately on the admin map (see AdminController).
		update << "UPDATE Client SET ";
		update << " geofenceLat = " << lat << ", geofenceLon = " << lon << ", geofenceRadius = " << radiusMeters << ", ";
		update << " geofenceCreatedAt = IF(geofenceCreatedAt IS NULL, NOW(), geofenceCreatedAt), ";
		update << " geofenceUpdatedAt = NOW() ";
		update << " WHERE clientName = " << quoteSql(clientId);

		MySqlConnection sess(mConfig);
		sess.query(update.str());
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "updateGeofence, SQLException: " << ex.what();
	}
}

void HomeControlDal::clearGeofence(const std::string& clientId)
{
	VLOG(1) << "Clear geofence for client: " << clientId;
	try
	{
		std::stringstream update;
		update << "UPDATE Client SET ";
		update << " geofenceLat = NULL, geofenceLon = NULL, geofenceRadius = NULL, ";
		update << " geofenceCreatedAt = NULL, geofenceUpdatedAt = NULL ";
		update << " WHERE clientName = " << quoteSql(clientId);

		MySqlConnection sess(mConfig);
		sess.query(update.str());
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "clearGeofence, SQLException: " << ex.what();
	}
}

time_t HomeControlDal::lastMessage(const std::string& clientId)
{
	VLOG(1) << "Find last message time for client: " << clientId;
	time_t result = 0;
	try
	{
		std::stringstream select;
		// IFNULL, same reasoning as locationInterval()/adminCode() above.
		select << "SELECT IFNULL(UNIX_TIMESTAMP(lastMessage), 0) FROM Client ";
		select << " WHERE clientName = " << quoteSql(clientId);

		MySqlConnection sess(mConfig);

		auto lastMessageResult = sess.query(select.str());

		if (!lastMessageResult.empty())
		{
			const DbRow& row = lastMessageResult.front();
			result = (time_t)(int64_t) row[0];
		}
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "lastMessage, SQLException: " << ex.what();
	}

	return result;
}

GeofenceInfo HomeControlDal::geofence(const std::string& clientId)
{
	GeofenceInfo result{false, 0.0, 0.0, 0.0, 0, 0};
	try
	{
		std::stringstream select;
		// IFNULL throughout, same reasoning as locationInterval()/adminCode() above; the
		// explicit "geofenceCreatedAt IS NOT NULL" column is the one field that actually
		// distinguishes "no active geofence" from "one exists with (unlikely) zero values".
		select << "SELECT IFNULL(geofenceLat, 0), IFNULL(geofenceLon, 0), IFNULL(geofenceRadius, 0), ";
		select << " IFNULL(UNIX_TIMESTAMP(geofenceCreatedAt), 0), IFNULL(UNIX_TIMESTAMP(geofenceUpdatedAt), 0), ";
		select << " (geofenceCreatedAt IS NOT NULL) ";
		select << " FROM Client WHERE clientName = " << quoteSql(clientId);

		MySqlConnection sess(mConfig);
		auto geofenceResult = sess.query(select.str());

		if (!geofenceResult.empty())
		{
			const DbRow& row = geofenceResult.front();
			result.Latitude = row[0];
			result.Longitude = row[1];
			result.RadiusMeters = row[2];
			result.CreatedAt = (time_t)(int64_t) row[3];
			result.UpdatedAt = (time_t)(int64_t) row[4];
			result.Active = ((int) row[5]) != 0;
		}
	}
	catch (std::exception &ex)
	{
		LOG(ERROR) << "geofence, SQLException: " << ex.what();
	}

	return result;
}

} /* namespace DalNs */
