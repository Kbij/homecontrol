/*
 * HeatingServer.h
 *
 * Internal protocol for the sensors and the Windows admin tool, see HEATING_PROTOCOL.md.
 * There is no authentication: this port may not be reachable from the internet.
 */

#ifndef COMM_HEATINGSERVER_H_
#define COMM_HEATINGSERVER_H_
#include "Logic/HeatingController.h"
#include <boost/asio.hpp>
#include <memory>
#include <set>
#include <string>
#include <thread>

namespace CommNs {
class HeatingSession;

class HeatingServer: public LogicNs::HeatingListenerIf
{
public:
	// Port 0 takes a free port
	HeatingServer(LogicNs::HeatingController* controller, int port, int idleTimeoutSeconds = 90);
	virtual ~HeatingServer();

	int port() const;

	//HeatingListenerIf
	void roomChanged(const LogicNs::RoomState& room);
private:
	friend class HeatingSession;
	typedef std::shared_ptr<HeatingSession> SessionPtr;

	void accept();
	void checkIdle();
	void run();
	void broadcastRooms();
	std::string roomsMessage();

	LogicNs::HeatingController* mController;
	const int mIdleTimeoutSeconds;
	// Shared with the callbacks of the controller, which can still arrive when the server is gone
	std::shared_ptr<boost::asio::io_context> mContext;
	boost::asio::ip::tcp::acceptor mAcceptor;
	boost::asio::steady_timer mTimer;
	// Only used on the server thread
	std::set<SessionPtr> mSessions;
	bool mBroadcastPending;
	std::thread mThread;
};

} /* namespace CommNs */

#endif /* COMM_HEATINGSERVER_H_ */
