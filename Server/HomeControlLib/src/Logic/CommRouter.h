/*
 * CommRouter.h
 *
 *  Created on: Jun 4, 2016
 *      Author: koen
 *
 * Connects the rooms to the clients on port 5678 (Android app). The sensors and the Windows
 * admin tool use CommNs::HeatingServer.
 */

#ifndef LOGIC_COMMROUTER_H_
#define LOGIC_COMMROUTER_H_
#include "Comm/CommListenerIf.h"
#include "Logic/HeatingController.h"
#include <map>
#include <mutex>
#include <set>
#include <string>

namespace CommNs
{
class CommServerIf;
}
namespace LogicNs {

class CommRouter: public CommNs::CommListenerIf, public HeatingListenerIf
{
public:
	CommRouter(CommNs::CommServerIf* server, HeatingController* controller);
	virtual ~CommRouter();

	//CommListenerIf
	void clientConnected(const std::string& name);
	void clientDisConnected(const std::string& name);
	void receiveObject(const std::string name, const CommNs::CommObjectIf* object);

	//HeatingListenerIf
	void roomChanged(const RoomState& room);
private:
	void sendRooms(const std::string& client);

	CommNs::CommServerIf* mCommServer;
	HeatingController* mController;
	std::mutex mDataMutex;
	std::set<std::string> mMonitoringClients;
	std::map<std::string, RoomState> mLastStates;
};

} /* namespace LogicNs */

#endif /* LOGIC_COMMROUTER_H_ */
