/*
 * HomeControlDal.h
 *
 *  Created on: Jun 10, 2016
 *      Author: koen
 */

#ifndef DAL_HOMECONTROLDAL_H_
#define DAL_HOMECONTROLDAL_H_
#include "HomeControlDalIf.h"
#include "DAL/MySql.h"
#include <string>

namespace DalNs {

class HomeControlDal: public HomeControlDalIf
{
public:
	explicit HomeControlDal(const DbConfig& config);
	virtual ~HomeControlDal();

	int locationInterval(const std::string& clientId);

	int findDevice(const std::string& device);
	void logLocation(int deviceId, double lat, double lon, double accuracy, double batteryLevel, time_t timestamp);

	std::string adminCode(const std::string& clientId);
	std::vector<std::string> allClientNames();
	std::vector<LocationPoint> locationHistory(const std::string& clientId, int minutes);
	time_t lastMessage(const std::string& clientId);

	void updateGeofence(const std::string& clientId, double lat, double lon, double radiusMeters);
	void clearGeofence(const std::string& clientId);
	GeofenceInfo geofence(const std::string& clientId);

private:
	const DbConfig mConfig;

};

} /* namespace DalNs */

#endif /* DAL_HOMECONTROLDAL_H_ */
