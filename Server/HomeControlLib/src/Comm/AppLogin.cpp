/*
 * AppLogin.cpp
 */

#include "Comm/AppLogin.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <stdexcept>

namespace
{
std::string toHex(const std::string& bytes)
{
	const char digits[] = "0123456789abcdef";
	std::string result;
	for (unsigned char c: bytes)
	{
		result += digits[c >> 4];
		result += digits[c & 15];
	}
	return result;
}

std::string hmacSha256(const std::string& key, const std::string& text)
{
	unsigned char result[EVP_MAX_MD_SIZE];
	unsigned int length = 0;
	if (!HMAC(EVP_sha256(), key.data(), key.size(), reinterpret_cast<const unsigned char*>(text.data()), text.size(), result, &length))
	{
		throw std::runtime_error("HMAC failed");
	}
	return std::string(reinterpret_cast<char*>(result), length);
}
}

namespace CommNs {

AppLogin::AppLogin(const std::string& password, const std::string& serverNonce, const std::string& appNonce, const std::string& clientId)
{
	const std::string both = ":" + serverNonce + ":" + appNonce + ":" + clientId;
	ClientMac = toHex(hmacSha256(password, "client" + both));
	ServerMac = toHex(hmacSha256(password, "server" + both));
	SessionKey = hmacSha256(password, "session" + both);
}

std::string createNonce()
{
	unsigned char bytes[16];
	if (RAND_bytes(bytes, sizeof(bytes)) != 1) throw std::runtime_error("no random numbers available");
	return toHex(std::string(reinterpret_cast<char*>(bytes), sizeof(bytes)));
}

std::string messageMac(const std::string& sessionKey, char direction, uint64_t number, const std::string& json)
{
	return toHex(hmacSha256(sessionKey, direction + std::to_string(number) + ":" + json));
}

bool equalConstantTime(const std::string& a, const std::string& b)
{
	return a.size() == b.size() && CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

} /* namespace CommNs */
