/*
 * MySql.cpp
 */

#include "DAL/MySql.h"
#include <mariadb/mysql.h>
#include <cstdlib>
#include <mutex>
#include <stdexcept>

namespace
{
const unsigned int TIMEOUT_SECONDS = 5;
}

namespace DalNs {

int64_t DbValue::toInt64() const
{
	return std::strtoll(mText.c_str(), nullptr, 10);
}

DbValue::operator double() const
{
	return std::strtod(mText.c_str(), nullptr);
}

std::string quoteSql(const std::string& text)
{
	std::string result("'");
	for (char c: text)
	{
		switch (c)
		{
			case '\0': result += "\\0"; break;
			case '\n': result += "\\n"; break;
			case '\r': result += "\\r"; break;
			case '\x1a': result += "\\Z"; break;
			case '\\': result += "\\\\"; break;
			case '\'': result += "\\'"; break;
			case '"': result += "\\\""; break;
			default: result += c;
		}
	}
	return result + "'";
}

MySqlConnection::MySqlConnection(const DbConfig& config):
	mHandle(nullptr)
{
	// The implicit initialisation in mysql_init is not thread safe
	static std::once_flag initialised;
	std::call_once(initialised, []{ mysql_library_init(0, nullptr, nullptr); });

	mHandle = mysql_init(nullptr);
	if (!mHandle) throw std::runtime_error("mysql_init failed");

	mysql_options(mHandle, MYSQL_OPT_CONNECT_TIMEOUT, &TIMEOUT_SECONDS);
	mysql_options(mHandle, MYSQL_OPT_READ_TIMEOUT, &TIMEOUT_SECONDS);
	mysql_options(mHandle, MYSQL_OPT_WRITE_TIMEOUT, &TIMEOUT_SECONDS);
	mysql_options(mHandle, MYSQL_SET_CHARSET_NAME, "utf8mb4");
	// MySQL uses a self-signed certificate: encrypt, but don't verify it
	my_bool enforce = 1;
	my_bool verify = 0;
	mysql_options(mHandle, MYSQL_OPT_SSL_ENFORCE, &enforce);
	mysql_options(mHandle, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &verify);

	if (!mysql_real_connect(mHandle, config.Server.c_str(), config.User.c_str(), config.Password.c_str(),
							config.Db.c_str(), config.Port, nullptr, 0))
	{
		std::string error(mysql_error(mHandle));
		mysql_close(mHandle);
		throw std::runtime_error("Unable to connect to database: " + error);
	}
}

MySqlConnection::~MySqlConnection()
{
	mysql_close(mHandle);
}

DbRows MySqlConnection::query(const std::string& statement)
{
	if (mysql_real_query(mHandle, statement.data(), statement.size()) != 0)
	{
		throw std::runtime_error(mysql_error(mHandle));
	}

	DbRows rows;
	MYSQL_RES* result = mysql_store_result(mHandle);
	if (!result)
	{
		if (mysql_field_count(mHandle) != 0) throw std::runtime_error(mysql_error(mHandle));
		return rows; // No result set, like an INSERT
	}

	unsigned int columns = mysql_num_fields(result);
	while (MYSQL_ROW row = mysql_fetch_row(result))
	{
		unsigned long* lengths = mysql_fetch_lengths(result);
		DbRow values;
		for (unsigned int i = 0; i < columns; ++i)
		{
			values.push_back(row[i] ? DbValue(std::string(row[i], lengths[i])) : DbValue());
		}
		rows.push_back(values);
	}
	mysql_free_result(result);
	return rows;
}

} /* namespace DalNs */
