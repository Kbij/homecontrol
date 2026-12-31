/*
 * MainTest.cpp
 *
 *  Created on: Mar 28, 2016
 *      Author: koen
 */

#include "gtest/gtest.h"
#include <glog/logging.h>
#include <gflags/gflags.h>

// The Database tests only run with -dbserver. They change data: only use them on a test database.
DEFINE_string(dbserver, "", "Database server for the Database tests");
DEFINE_int32(dbport, 3306, "Database port");
DEFINE_string(dbname, "HC_HEATING", "Database");
DEFINE_string(dbuser, "root", "Database user");
DEFINE_string(dbpassword, "", "Database password");

GTEST_API_ int main(int argc, char **argv)
{
	testing::InitGoogleTest(&argc, argv);
	google::SetVersionString("1.0.0");
	google::ParseCommandLineFlags(&argc, &argv, true);
	google::InitGoogleLogging("Home Control Test");
	if (FLAGS_dbserver.empty())
	{
		std::string filter = testing::GTEST_FLAG(filter);
		testing::GTEST_FLAG(filter) = filter + (filter.find('-') == std::string::npos ? "-" : ":") + "Database.*";
	}

	FLAGS_logtostderr=1;
	int result = RUN_ALL_TESTS();

	google::ShutdownGoogleLogging();
	google::ShutDownCommandLineFlags();
	return result;
}
