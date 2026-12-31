/*
 * Server.h
 *
 *  Created on: Mar 30, 2016
 *      Author: koen
 */

#ifndef COMM_SERVER_H_
#define COMM_SERVER_H_
#include "CommServerIf.h"
#include "ClientListenerIf.h"
#include <set>
#include <mutex>
#include <list>
#include <thread>
#include <atomic>
namespace DalNs
{
class HomeControlDalIf;
}
namespace CommNs
{
class ServerSocketIf;
class SocketFactoryIf;
class CommListenerIf;
class Client;

class Server: public ClientListenerIf, public CommServerIf
{
public:
	Server(SocketFactoryIf* factory, int port, DalNs::HomeControlDalIf* dal);
	virtual ~Server();

	//CommServerIf
	void registerCommListener(CommListenerIf* listener);
	void unRegisterCommListener(CommListenerIf* listener);
	// Server takes ownership
	void sendObject(const std::string name, CommObjectIf* object);

	// ClientListenerIf
	Client* newClient();
	void clientAuthenticated(const Client* client, const std::string& name);
	void receiveObject(const std::string name, const CommObjectIf* object);

private:
	mutable std::mutex mDataMutex;
	SocketFactoryIf* mSocketFactory;
	DalNs::HomeControlDalIf* mDal;
	ServerSocketIf* mServerSocket;
	std::set<CommListenerIf*> mCommListeners;
	std::list<Client*> mClients;
	bool mMaintenancehreadRunning;
	std::thread* mMaintenanceThread;
	std::atomic<bool> mMaintenancePending;


	void startMaintenanceThread();
	void stopMaintenanceThread();
	void maintenanceThread();
	void runMaintenance();


};

} /* namespace CommNs */

#endif /* COMM_SERVER_H_ */
