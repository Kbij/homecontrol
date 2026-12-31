/*
 * RelaisScheduler.h
 *
 * The relais board only keeps the last command it received, and processes one per second. This
 * class spreads the commands, so that rooms that switch at the same time don't overwrite each other.
 */

#ifndef LOGIC_RELAISSCHEDULER_H_
#define LOGIC_RELAISSCHEDULER_H_
#include "Logic/HeaterListenerIf.h"
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace LogicNs {

class RelaisScheduler: public HeaterListenerIf
{
public:
	RelaisScheduler(HeaterListenerIf* target, std::chrono::milliseconds interval);
	virtual ~RelaisScheduler();

	// Never block. Only the last command for each output is sent.
	void heaterOn(uint8_t heaterOutput);
	void heaterOff(uint8_t heaterOutput);
private:
	void schedule(uint8_t heaterOutput, bool on);
	void run();

	HeaterListenerIf* mTarget;
	const std::chrono::milliseconds mInterval;
	std::mutex mMutex;
	std::condition_variable mChanged;
	std::deque<uint8_t> mOrder;
	std::map<uint8_t, bool> mCommands;
	bool mStop;
	std::thread mThread;
};

} /* namespace LogicNs */

#endif /* LOGIC_RELAISSCHEDULER_H_ */
