/*
 * MySql.h
 *
 * Thin C++ layer on the MariaDB C client, which also supports MySQL 8.
 */

#ifndef DAL_MYSQL_H_
#define DAL_MYSQL_H_
#include <string>
#include <vector>
#include <stdint.h>

struct st_mysql;

namespace DalNs {

struct DbConfig
{
	std::string Server;
	int Port;
	std::string Db;
	std::string User;
	std::string Password;
};

class DbValue
{
public:
	DbValue(): mNull(true) {};
	explicit DbValue(const std::string& text): mNull(false), mText(text) {};

	bool isNull() const { return mNull; };
	const std::string& str() const { return mText; };
	operator int() const { return (int) toInt64(); };
	operator int64_t() const { return toInt64(); };
	operator double() const;
private:
	int64_t toInt64() const;
	bool mNull;
	std::string mText;
};

typedef std::vector<DbValue> DbRow;
typedef std::vector<DbRow> DbRows;

// Quoted and escaped, ready to use in a statement
std::string quoteSql(const std::string& text);

// Not thread safe. All methods throw std::runtime_error on failure.
class MySqlConnection
{
public:
	explicit MySqlConnection(const DbConfig& config);
	~MySqlConnection();
	MySqlConnection(const MySqlConnection&) = delete;
	MySqlConnection& operator=(const MySqlConnection&) = delete;

	DbRows query(const std::string& statement);
private:
	st_mysql* mHandle;
};

} /* namespace DalNs */

#endif /* DAL_MYSQL_H_ */
