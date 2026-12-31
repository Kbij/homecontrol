/*
 * ObjectWriter.h
 *
 *  Created on: Apr 8, 2016
 *      Author: koen
 */

#ifndef DAL_OBJECTWRITER_H_
#define DAL_OBJECTWRITER_H_
#include "Comm/CommListenerIf.h"
#include "DAL/MySql.h"
#include <string>


namespace CommNs
{
class CommObjectIf;
}
namespace DalNs {

class ObjectWriter: public CommNs::CommListenerIf
{
public:
	explicit ObjectWriter(const DbConfig& config);
	virtual ~ObjectWriter();

	//CommListenerIf
	void clientConnected(const std::string& name);
	void clientDisConnected(const std::string& name);
	void receiveObject(const std::string name, const CommNs::CommObjectIf* object);
private:
	const DbConfig mConfig;
};

} /* namespace DalNs */

#endif /* DAL_OBJECTWRITER_H_ */
