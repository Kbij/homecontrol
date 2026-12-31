/*
 * Server.cpp
 *
 *  Created on: Mar 30, 2016
 *      Author: koen
 */

#include "Server.h"
#include "Client.h"
#include "ServerSocketIf.h"
#include "SocketFactoryIf.h"
#include "ClientSocketIf.h"
#include "ClientListenerIf.h"
#include "CommListenerIf.h"
#include "CommObjects/CommObjectIf.h"
#include "CommObjects/LocationInterval.h"
#include "CommObjects/AdminCapability.h"
#include "DAL/HomeControlDalIf.h"
#include <glog/logging.h>


namespace
{
const int MAINTENANCE_INTERVAL_MS = 2000;
}

namespace CommNs {

Server::Server(SocketFactoryIf* factory, int port, DalNs::HomeControlDalIf* dal):
	mDataMutex(),
	mSocketFactory(factory),
	mDal(dal),
	mServerSocket(nullptr),
	mCommListeners(),
	mClients(),
	mMaintenancehreadRunning(),
	mMaintenanceThread(nullptr),
	mMaintenancePending(false)

{
	mServerSocket = factory->createServerSocket(this, port);
	startMaintenanceThread();
}

Server::~Server()
{
	stopMaintenanceThread();
	// Stop the TCP thread first: clients may only be deleted when no handler can still run.
	delete mServerSocket;
	for(auto client: mClients)
	{
		delete client;
	}
	mClients.clear();
}

void Server::registerCommListener(CommListenerIf* listener)
{
	if (listener)
	{
		std::lock_guard<std::mutex> lock(mDataMutex);
		mCommListeners.insert(listener);
	}
}

void Server::unRegisterCommListener(CommListenerIf* listener)
{
	if (listener)
	{
		std::lock_guard<std::mutex> lock(mDataMutex);
		mCommListeners.erase(listener);
	}
}

void Server::sendObject(const std::string name, CommObjectIf* object)
{
	if (object)
	{
		std::string json = object->json();
		std::vector<uint8_t> jsonFrame(json.begin(),json.end());
		uint8_t objectId = object->objectId();
		delete object;

		// Callers can be on any thread, and a client can only be used safely on the TCP thread.
		// Don't lock mDataMutex in the caller: receiveObject holds it while calling listeners,
		// and those call back into sendObject.
		mSocketFactory->post([this, name, objectId, jsonFrame]()
		{
			std::lock_guard<std::mutex> lock(mDataMutex);
			for(auto client: mClients)
			{
				if (client->name() == name)
				{
					client->sendFrame(objectId, jsonFrame);
				}
			}
		});
	}
}

Client* Server::newClient()
{
	std::lock_guard<std::mutex> lock(mDataMutex);

	Client* client = new Client(mSocketFactory->createClientSocket(), this);
	mClients.push_back(client);
	return client;
}

void Server::clientAuthenticated(const Client* client, const std::string& name)
{
	std::lock_guard<std::mutex> lock(mDataMutex);
	bool wasAlreadyConnected = false;
	for(const auto& serverClient: mClients)
	{
		if (serverClient != client)
		{
			if (serverClient->name() == name)
			{
				wasAlreadyConnected = true;
			}
		}
	}

	if (!wasAlreadyConnected)
	{
		for(const auto& listener: mCommListeners)
		{
			listener->clientConnected(name);
		}
	}
}

void Server::receiveObject(const std::string name, const CommObjectIf* object)
{
	std::lock_guard<std::mutex> lock(mDataMutex);

	for(const auto& listener: mCommListeners)
	{
		listener->receiveObject(name, object);
	}
}

void Server::startMaintenanceThread()
{
	if (!mMaintenancehreadRunning)
	{
		mMaintenancehreadRunning = true;
		mMaintenanceThread = new std::thread(&Server::maintenanceThread, this);
	}
}

void Server::stopMaintenanceThread()
{
	mMaintenancehreadRunning = false;

    if (mMaintenanceThread)
    {
    	mMaintenanceThread->join();
    	delete mMaintenanceThread;
    	mMaintenanceThread = nullptr;
    }
}

void Server::maintenanceThread()
{
	while(mMaintenancehreadRunning)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(MAINTENANCE_INTERVAL_MS));

		// Clients are only touched on the TCP thread, so this thread just triggers the work.
		// Skip a round when the previous one has not run yet, so that a busy TCP thread doesn't
		// get a backlog of rounds that would each count as 2 seconds of inactivity.
		if (!mMaintenancePending.exchange(true))
		{
			mSocketFactory->post([this]()
			{
				mMaintenancePending = false;
				runMaintenance();
			});
		}
	}

	LOG(INFO) << "Maintenance thread stopped";
}

void Server::runMaintenance()
{
	std::lock_guard<std::mutex> lock(mDataMutex);

	std::vector<Client*> deletedClients;
	auto clientIt = mClients.begin();
	while (clientIt !=  mClients.end())
	{
		if ((*clientIt)->isInactive(MAINTENANCE_INTERVAL_MS))
		{
			LOG(INFO) << "Deleting client [" << (*clientIt) << "]: " << (*clientIt)->name() << " because it is inactive";
			// Always queue for deletion, regardless of name: the old
			// `name() != ""` guard here compared against the wrong
			// sentinel (the never-authenticated default name is
			// "Unknown", never ""), so a client that somehow ended up
			// with an empty name was erased from mClients but never
			// pushed to deletedClients - meaning it was never deleted,
			// its destructor (which closes the socket) never ran, and
			// the TCP connection leaked forever. Every inactive client
			// must be deleted; whether we *notify* listeners is a
			// separate decision, handled below.
			deletedClients.push_back(*clientIt);

			clientIt = mClients.erase(clientIt);

		}
		else
		{
			if (mDal && (*clientIt)->name() != "Unknown")
			{
				int interval = mDal->locationInterval((*clientIt)->name());
				if (interval != (*clientIt)->locationInterval())
				{
					LOG(INFO) << "Location interval change for client: " << (*clientIt)->name() << ", interval: " << interval;
					(*clientIt)->locationInterval(interval);

					//Sendint the new location to the client
					LocationInterval locationInterval(interval);
					std::string json = locationInterval.json();
					std::vector<uint8_t> jsonFrame(json.begin(),json.end());
					(*clientIt)->sendFrame(locationInterval.objectId(), jsonFrame);
				}

				// Same poll-and-push pattern as locationInterval above: adminCode is
				// only ever read here to decide whether to *notify* the client that
				// admin mode is available - it is not itself a security check. Every
				// actual privileged request re-checks adminCode live against the
				// database (see AdminController), so a stale/racy read of this flag
				// can never grant access, only affect whether the UI offers it.
				bool isAdmin = !mDal->adminCode((*clientIt)->name()).empty();
				if (isAdmin != (*clientIt)->isAdmin())
				{
					LOG(INFO) << "Admin capability change for client: " << (*clientIt)->name() << ", isAdmin: " << isAdmin;
					(*clientIt)->isAdmin(isAdmin);

					AdminCapability adminCapability(isAdmin);
					std::string adminJson = adminCapability.json();
					std::vector<uint8_t> adminJsonFrame(adminJson.begin(),adminJson.end());
					(*clientIt)->sendFrame(adminCapability.objectId(), adminJsonFrame);
				}
			}

			clientIt++;
		}
	}

	//There could be multiple sockets to the client; check if there is a active socket
	for(auto deletedClient: deletedClients)
	{
		bool clientStillConnected = false;
		for(const auto& client: mClients)
		{
			if (deletedClient->name() == client->name() && deletedClient != client)
			{
				LOG(INFO) << "Client still has an active connection open: " << client->name() << ", not sending clientDisconnected";
				clientStillConnected = true;
			}
		}

		// Only notify listeners for clients that actually completed the
		// handshake and got a real name (clientConnected() was only ever
		// fired for those, in clientAuthenticated()) - a client still
		// stuck on "Unknown" (handshake timeout) or "" never authenticated,
		// so it should not generate a clientDisConnected either.
		bool wasAuthenticated = deletedClient->name() != "Unknown" && !deletedClient->name().empty();

		if (!clientStillConnected && wasAuthenticated)
		{
			for(const auto& listener: mCommListeners)
			{
				listener->clientDisConnected(deletedClient->name());
			}
		}

		VLOG(3) << "Deleting client: " << deletedClient->name() << ", addr: " << deletedClient;
		delete deletedClient;
		VLOG(3) << "Client deleted";
	}
}
} /* namespace CommNs */
