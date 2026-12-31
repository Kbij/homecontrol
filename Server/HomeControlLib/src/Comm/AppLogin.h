/*
 * AppLogin.h
 *
 * The login and the signatures of the app port, see HEATING_PROTOCOL.md. The same as protocol 1 of rgb-clock.
 */

#ifndef COMM_APPLOGIN_H_
#define COMM_APPLOGIN_H_
#include <cstdint>
#include <string>

namespace CommNs {

const int APP_PROTOCOL_VERSION = 1;
const size_t APP_MIN_PASSWORD_LENGTH = 12;
const size_t APP_MAC_LENGTH = 64; // Hex characters

struct AppLogin
{
	AppLogin(const std::string& password, const std::string& serverNonce, const std::string& appNonce, const std::string& clientId);

	std::string ClientMac;
	std::string ServerMac;
	std::string SessionKey; // Binary
};

// 16 random bytes in hex. Throws a std::exception without randomness.
std::string createNonce();
// The number and the direction prevent that a message is repeated, removed or sent back
std::string messageMac(const std::string& sessionKey, char direction, uint64_t number, const std::string& json);
bool equalConstantTime(const std::string& a, const std::string& b);

} /* namespace CommNs */

#endif /* COMM_APPLOGIN_H_ */
