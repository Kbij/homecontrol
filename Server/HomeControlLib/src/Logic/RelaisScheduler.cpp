/*
 * RelaisScheduler.cpp
 */

#include "Logic/RelaisScheduler.h"
#include <glog/logging.h>

namespace LogicNs {

RelaisScheduler::RelaisScheduler(HeaterListenerIf* target, std::chrono::milliseconds interval):
	mTarget(target),
	mInterval(interval),
	mMutex(),
	mChanged(),
	mOrder(),
	mCommands(),
	mStop(false),
	mThread(&RelaisScheduler::run, this)
{
}

RelaisScheduler::~RelaisScheduler()
{
	{
		std::lock_guard<std::mutex> lock(mMutex);
		mStop = true;
	}
	mChanged.notify_all();
	mThread.join();
}

void RelaisScheduler::heaterOn(uint8_t heaterOutput)
{
	schedule(heaterOutput, true);
}

void RelaisScheduler::heaterOff(uint8_t heaterOutput)
{
	schedule(heaterOutput, false);
}

void RelaisScheduler::schedule(uint8_t heaterOutput, bool on)
{
	std::lock_guard<std::mutex> lock(mMutex);
	if (mCommands.find(heaterOutput) == mCommands.end()) mOrder.push_back(heaterOutput);
	mCommands[heaterOutput] = on;
	mChanged.notify_all();
}

void RelaisScheduler::run()
{
	std::unique_lock<std::mutex> lock(mMutex);
	while (true)
	{
		mChanged.wait(lock, [this]{ return mStop || !mOrder.empty(); });
		if (mStop) return;

		uint8_t output = mOrder.front();
		mOrder.pop_front();
		bool on = mCommands[output];
		mCommands.erase(output);

		lock.unlock();
		try
		{
			if (on) mTarget->heaterOn(output); else mTarget->heaterOff(output);
		}
		catch (const std::exception& ex)
		{
			LOG(ERROR) << "Relais " << (int) output << ": " << ex.what();
		}
		lock.lock();

		mChanged.wait_for(lock, mInterval, [this]{ return mStop; });
	}
}

} /* namespace LogicNs */
