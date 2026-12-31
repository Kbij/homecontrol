/*
 * MainApp.cpp
 *
 *  Created on: Mar 28, 2016
 *      Author: koen
 */



#include "Comm/Server.h"
#include "Comm/SocketFactory.h"
#include "Comm/AppLogin.h"
#include "Comm/HeatingServer.h"
#include "DAL/HeatingDal.h"
#include "DAL/HomeControlDal.h"
#include "DAL/ObjectWriter.h"
#include "Logic/AdminController.h"
#include "Logic/CommRouter.h"
#include "Logic/HeaterControl.h"
#include "Logic/HeatingController.h"
#include "Logic/JsonFilePidGainStorage.h"
#include "Logic/RelaisScheduler.h"
#include "Hw/I2C.h"
#include "Hw/RelaisDriver.h"
#include <string>
#include <glog/logging.h>
#include <gflags/gflags.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fstream>
#include <iostream>
#include <memory>
#include <thread>
#include <mutex>
#include <condition_variable>

DEFINE_bool(daemon, false, "Run Server as Daemon");
DEFINE_string(pidfile,"","Pid file when running as Daemon");
DEFINE_string(i2c, "", "I2C bus of the relais board, like /dev/i2c-1. Empty: no relais board");
DEFINE_string(piddir, "", "Directory for what the thermostats learned. Empty: they learn again after each restart");
DEFINE_int32(port, 5678, "Port for the Android app");
DEFINE_int32(heatingport, 5679, "Port for the sensors and the admin tool. No authentication: internal network only");
DEFINE_int32(appport, 5680, "Port for the heating app, with login. For the LAN or a VPN, not for the internet");
DEFINE_string(apppassword, "", "Password of the heating app, at least 12 characters. Empty: the app port stays closed");
// Put the passwords in a file that only the server can read, and use --flagfile
DEFINE_string(dbserver, "192.168.10.20", "Database server");
DEFINE_int32(dbport, 3306, "Port of the database server");
DEFINE_string(dbname, "HC_HEATING", "Database");
DEFINE_string(dbuser, "hc", "Database user");
DEFINE_string(dbpassword, "", "Database password");

void signal_handler(int sig);
void daemonize();

std::condition_variable exitCv;
std::mutex exitMutex;
bool exitMain = false;
int pidFilehandle;
const uint8_t RELAIS_ADDRESS = 0x08;
// The board processes one command per second, and its loop takes slightly longer
const std::chrono::milliseconds RELAIS_COMMAND_INTERVAL(1200);

void signal_handler(int sig)
{
	switch(sig)
    {
		case SIGHUP:
			LOG(WARNING) << "Received SIGHUP signal.";
			break;
		case SIGINT:
		case SIGTERM:
		case SIGKILL:
			LOG(INFO) << "Application exiting";
			{
				std::lock_guard<std::mutex> lk(exitMutex);
				exitMain = true;
				exitCv.notify_one();
			}
			break;
		default:
			LOG(WARNING) << "Unhandled signal " << strsignal(sig);
			break;
    }
}

void registerSignals()
{
    struct sigaction newSigAction;
    sigset_t newSigSet;

    /* Set signal mask - signals we want to block */
    sigemptyset(&newSigSet);
    sigaddset(&newSigSet, SIGCHLD);  /* ignore child - i.e. we don't need to wait for it */
    sigaddset(&newSigSet, SIGTSTP);  /* ignore Tty stop signals */
    sigaddset(&newSigSet, SIGTTOU);  /* ignore Tty background writes */
    sigaddset(&newSigSet, SIGTTIN);  /* ignore Tty background reads */
    sigaddset(&newSigSet, SIGKILL);  /* Netbeans terminate process */
    sigprocmask(SIG_BLOCK, &newSigSet, NULL);   /* Block the above specified signals */

    /* Set up a signal handler */
    newSigAction.sa_handler = signal_handler;
    sigemptyset(&newSigAction.sa_mask);
    newSigAction.sa_flags = 0;

    /* Signals to handle */
    sigaction(SIGHUP, &newSigAction, NULL);     /* catch hangup signal */
    sigaction(SIGTERM, &newSigAction, NULL);    /* catch term signal */
    sigaction(SIGINT, &newSigAction, NULL);     /* catch interrupt signal */
}

void daemonize()
{
    int pid, sid, i;
    char str[10];
    /* Check if parent process id is set */
    if (getppid() == 1)
    {
        /* PPID exists, therefore we are already a daemon */
        return;
    }

    /* Fork*/
    pid = fork();

    if (pid < 0)
    {
        /* Could not fork */
        exit(EXIT_FAILURE);
    }
    if (pid > 0)
    {
        /* Child created ok, so exit parent process */
        exit(EXIT_SUCCESS);
    }

    /* Get a new process group */
    sid = setsid();

    if (sid < 0)
    {
        exit(EXIT_FAILURE);
    }

    /* close all descriptors */
    for (i = getdtablesize(); i >= 0; --i)
    {
        close(i);
    }

    /* Route I/O connections */
    /* Open STDIN */
    i = open("/dev/null", O_RDWR);
    /* STDOUT */
    if(dup(i)); // if; avoid warning regarging return value
    /* STDERR */
    if(dup(i));

//    chdir(rundir); /* change running directory */

    /* Ensure only one copy */
    pidFilehandle = open(FLAGS_pidfile.c_str(), O_RDWR|O_CREAT, 0600);

    if (pidFilehandle == -1 )
    {
        /* Couldn't open lock file */
    	LOG(ERROR) << "Could not open PID lock file " << FLAGS_pidfile << ", exiting";
        exit(EXIT_FAILURE);
    }

    /* Try to lock file */
    if (lockf(pidFilehandle,F_TLOCK,0) == -1)
    {
        /* Couldn't get lock on lock file */
    	LOG(WARNING) << "Could not lock PID lock file " << FLAGS_pidfile << ", exiting";
        exit(EXIT_FAILURE);
    }

    /* Get and format PID */
    sprintf(str,"%d\n",getpid());

    /* write pid to lockfile */
    if(write(pidFilehandle, str, strlen(str)));
}

int main (int argc, char* argv[])
{
	std::string usage("HomeControl Server App. Sample usage:\n");
	usage += argv[0];

	google::SetUsageMessage(usage);
	google::SetVersionString("1.0.0");
	google::ParseCommandLineFlags(&argc, &argv, true);
	if (FLAGS_daemon)
	{
		daemonize();
	}
	registerSignals();
	int result = EXIT_SUCCESS;

    try
    {
		google::InitGoogleLogging("HC");

		LOG(INFO) << "Home Control ServerApp";
		LOG(INFO) << "======================";
		LOG(INFO) << "Build on: " << __DATE__ << ", " << __TIME__;

		const DalNs::DbConfig dbConfig = {FLAGS_dbserver, FLAGS_dbport, FLAGS_dbname, FLAGS_dbuser, FLAGS_dbpassword};
		// Destroyed in reverse order
		DalNs::ObjectWriter writer(dbConfig);
		DalNs::HomeControlDal dal(dbConfig);
		DalNs::HeatingDal heatingDal(dbConfig);

		std::unique_ptr<HwNs::I2C> i2c;
		std::unique_ptr<HwNs::RelaisDriver> relais;
		std::unique_ptr<LogicNs::HeaterControl> heaterControl;
		std::unique_ptr<LogicNs::RelaisScheduler> relaisScheduler;
		if (FLAGS_i2c != "")
		{
			LOG(INFO) << "Using I2C Bus for relais: " << FLAGS_i2c;
			i2c.reset(new HwNs::I2C(FLAGS_i2c));
			relais.reset(new HwNs::RelaisDriver(i2c.get(), RELAIS_ADDRESS, LogicNs::RELAIS_TIMEOUT_SECONDS));
			heaterControl.reset(new LogicNs::HeaterControl(relais.get()));
			relaisScheduler.reset(new LogicNs::RelaisScheduler(heaterControl.get(), RELAIS_COMMAND_INTERVAL));
		}
		else
		{
			LOG(WARNING) << "No I2C bus configured: the heaters are not switched";
		}

		std::unique_ptr<LogicNs::JsonFilePidGainStorage> gainStorage;
		if (FLAGS_piddir != "") gainStorage.reset(new LogicNs::JsonFilePidGainStorage(FLAGS_piddir));

		LogicNs::HeatingController heatingController(&heatingDal, relaisScheduler.get(), &std::chrono::steady_clock::now,
													 gainStorage.get());
		CommNs::SocketFactory factory;
		CommNs::Server server(&factory, FLAGS_port, &dal);
		server.registerCommListener(&writer);
		{
			// Admin mode (swipe-left live-location screen in HARemote)
			LogicNs::AdminController adminController(&dal, &server);
			LogicNs::CommRouter commRouter(&server, &heatingController);
			CommNs::HeatingServer heatingServer(&heatingController, FLAGS_heatingport);
			std::unique_ptr<CommNs::HeatingServer> appServer;
			if (FLAGS_apppassword.size() >= CommNs::APP_MIN_PASSWORD_LENGTH)
			{
				// The heating also works without the app
				try
				{
					appServer.reset(new CommNs::HeatingServer(&heatingController, FLAGS_appport, 90, FLAGS_apppassword));
				}
				catch (const std::exception& ex)
				{
					LOG(ERROR) << "App port " << FLAGS_appport << " not available: " << ex.what();
				}
			}
			else if (FLAGS_apppassword.empty()) LOG(INFO) << "No apppassword: the app port stays closed";
			else LOG(ERROR) << "apppassword needs at least " << CommNs::APP_MIN_PASSWORD_LENGTH << " characters: the app port stays closed";

			// Wait until application stopped by a signal handler
			std::unique_lock<std::mutex> lk(exitMutex);
			exitCv.wait(lk, []{return exitMain;});
		}
		server.unRegisterCommListener(&writer);
    }
	catch (std::exception& ex)
	{
		std::cerr << "Exception: " << ex.what() << std::endl;
		LOG(ERROR) << "Exception: " << ex.what();
		result = EXIT_FAILURE;
	}

	LOG(INFO) << "Bye...";
	google::ShutdownGoogleLogging();
	google::ShutDownCommandLineFlags();
	return result;
}
