package com.koen.heating.data

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put
import java.io.IOException
import java.security.MessageDigest
import java.security.SecureRandom
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec

/** Trying again makes no sense before the user changes the settings. */
class LoginRefusedException(message: String) : IOException(message)

private fun hmac(key: ByteArray, text: ByteArray): ByteArray = Mac.getInstance("HmacSHA256").run {
    init(SecretKeySpec(key, "HmacSHA256"))
    doFinal(text)
}

private fun ByteArray.toHex() = joinToString("") { "%02x".format(it) }

/**
 * Login with a password, the same as in rgb-clock: see "App" in Server/HEATING_PROTOCOL.md. The password never goes over
 * the network, and every message is signed. The contents are not encrypted.
 */
class Handshake(password: String, serverNonce: String, appNonce: String, clientId: String) {
    private val key = password.toByteArray()
    private val both = ":$serverNonce:$appNonce:$clientId"

    val loginMac = hmac(key, "client$both".toByteArray()).toHex()
    val welcomeMac = hmac(key, "server$both".toByteArray()).toHex()
    val session = Session(hmac(key, "session$both".toByteArray()))
}

/** Signs and checks the messages of one connection. One thread at a time may sign, and one may check. */
class Session(private val key: ByteArray) {
    private var sent = 0L
    private var received = 0L

    fun sign(message: String): String = "${mac('C', sent++, message.toByteArray())} $message"

    fun check(line: ByteArray): String {
        if (line.size <= MAC_LENGTH || line[MAC_LENGTH] != ' '.code.toByte()) throw IOException("ongeldig antwoord van de server")
        val message = line.copyOfRange(MAC_LENGTH + 1, line.size)
        val expected = mac('S', received++, message).toByteArray()
        if (!MessageDigest.isEqual(expected, line.copyOf(MAC_LENGTH))) throw IOException("antwoord van de server klopt niet")
        return message.toString(Charsets.UTF_8)
    }

    private fun mac(direction: Char, number: Long, message: ByteArray) =
        hmac(key, "$direction$number:".toByteArray() + message).toHex()

    private companion object {
        const val MAC_LENGTH = 64
    }
}

/** Throws when the password is wrong, or when the server doesn't know the password. */
fun login(password: String, clientId: String, readLine: () -> ByteArray, writeLine: (String) -> Unit): Session {
    fun read(type: String): JsonObject {
        val json = Json.parseToJsonElement(readLine().toString(Charsets.UTF_8)).jsonObject
        val received = json.text("type")
        if (received == "error" && json.text("code") == "wrong_password") throw LoginRefusedException("het wachtwoord klopt niet")
        if (received != type) throw IOException("aanmelden mislukt: ${json.text("code") ?: "onverwacht antwoord"}")
        return json
    }

    val hello = read("hello")
    if (hello.text("protocol") != "1") throw LoginRefusedException("de app en de server passen niet bij elkaar")
    val nonce = ByteArray(16).also { SecureRandom().nextBytes(it) }.toHex()
    val handshake = Handshake(password, hello.text("nonce").orEmpty(), nonce, clientId)
    writeLine(buildJsonObject {
        put("type", "login")
        put("clientId", clientId)
        put("nonce", nonce)
        put("mac", handshake.loginMac)
    }.toString())
    val mac = read("welcome").text("mac").orEmpty()
    if (!MessageDigest.isEqual(handshake.welcomeMac.toByteArray(), mac.toByteArray())) {
        throw LoginRefusedException("dit is niet de juiste server")
    }
    return handshake.session
}

private fun JsonObject.text(name: String) = this[name]?.jsonPrimitive?.contentOrNull
