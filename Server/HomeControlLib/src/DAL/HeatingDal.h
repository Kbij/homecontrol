/*
 * HeatingDal.h
 */

#ifndef DAL_HEATINGDAL_H_
#define DAL_HEATINGDAL_H_
#include "DAL/HeatingDalIf.h"
#include "DAL/MySql.h"
#include <memory>

namespace DalNs {

class HeatingDal: public HeatingDalIf
{
public:
	explicit HeatingDal(const DbConfig& config);

	HeatingConfig loadConfig();
	void addSensor(const std::string& sensorId);
	void saveRoom(const HeatingRoom& room);
	void saveSetTemperature(const std::string& roomId, double setTemperature);
	void writeTemperature(const std::string& sensorId, double temperature, double setTemperature, bool heaterOn, time_t timestamp);
	void writeHeaterState(const std::string& roomId, bool heaterOn, time_t timestamp);
	std::vector<TemperaturePoint> history(const std::string& roomId, int minutes, int maxPoints);
private:
	// Keeps the connection open, and reconnects after an error
	DbRows query(const std::string& statement);

	const DbConfig mConfig;
	std::unique_ptr<MySqlConnection> mConnection;
};

} /* namespace DalNs */

#endif /* DAL_HEATINGDAL_H_ */
