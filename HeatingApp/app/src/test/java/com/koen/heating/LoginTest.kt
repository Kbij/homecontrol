package com.koen.heating

import com.koen.heating.data.Handshake
import com.koen.heating.data.HeatingClient
import com.koen.heating.data.HeatingEvent
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import kotlinx.coroutines.withTimeoutOrNull
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.BufferedReader
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec

class LoginTest {
    /** The test values of REMOTE_PROTOCOL.md in rgb-clock, which uses the same login. */
    @Test
    fun sameValuesAsRgbClock() {
        val handshake = Handshake(PASSWORD, "000102030405060708090a0b0c0d0e0f", "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff", "phone-1")
        assertEquals("dd7111f78d1000c6045962a181c0467204f5b1f9419a1165ddb188e837f81165", handshake.loginMac)
        assertEquals("dde0f1a6e8824f7372b0e15ed52c0f80b2d8632d44fb181a0c76971f3f019d9a", handshake.welcomeMac)
        assertEquals(
            """4c2a745c5b7f4f3232c75fa9baf5244f7a0d2ee676de1b3b4d9dc726d82dfe4d {"id":1,"cmd":"ping"}""",
            handshake.session.sign("""{"id":1,"cmd":"ping"}""")
        )
    }

    @Test
    fun signsAfterTheLogin() = connect(PASSWORD) { client, events, socket, input ->
        socket.write(HELLO)
        val login = input.readLine()
        assertFalse(PASSWORD in login)
        assertFalse("nothing before the login is done", client.setTemperature("A", 21.5))
        val both = both(login)
        val session = hmac(PASSWORD.toByteArray(), "session$both")
        socket.write("""{"type":"welcome","mac":"${hmac(PASSWORD.toByteArray(), "server$both").hex()}"}""")
        assertEquals(signed(session, "C0", """{"type":"subscribe"}"""), input.readLine())
        socket.write(signed(session, "S0", ROOMS))
        assertEquals(HeatingEvent.Rooms(emptyList()), events.receive())

        assertTrue(client.setTemperature("A", 21.5))
        assertEquals(
            signed(session, "C1", """{"type":"setTemperature","roomId":"A","setTemperature":21.5}"""), input.readLine()
        )
        socket.write(signed(session, "S0", ROOMS))  // a repeated message
        assertEquals(HeatingEvent.Disconnected("antwoord van de server klopt niet"), events.receive())
    }

    @Test
    fun wrongPasswordIsNotTriedAgain() = connect("wrong") { _, events, socket, input ->
        socket.write(HELLO)
        input.readLine()
        socket.write("""{"type":"error","code":"wrong_password"}""")
        assertEquals(HeatingEvent.Disconnected("het wachtwoord klopt niet"), events.receive())
        assertNull(withTimeoutOrNull(5_500) { events.receive() })
    }

    @Test
    fun otherServerIsRefused() = connect(PASSWORD) { _, events, socket, input ->
        socket.write(HELLO)
        input.readLine()
        socket.write("""{"type":"welcome","mac":"${"0".repeat(64)}"}""")
        assertEquals(HeatingEvent.Disconnected("dit is niet de juiste server"), events.receive())
    }

    @Test
    fun saysThatThePasswordIsMissing() = connect("") { _, events, socket, _ ->
        socket.write(HELLO)
        assertEquals(HeatingEvent.Disconnected("de server vraagt een wachtwoord"), events.receive())
    }

    @Test
    fun saysThatThePortHasNoLogin() = connect(PASSWORD) { _, events, _, _ ->
        assertEquals(HeatingEvent.Disconnected("de server vraagt geen wachtwoord, klopt de poort?"), events.receive())
    }

    private fun connect(
        password: String, test: suspend (HeatingClient, Channel<HeatingEvent>, Socket, BufferedReader) -> Unit,
    ) = runBlocking {
        ServerSocket(0, 5, InetAddress.getLoopbackAddress()).use { server ->
            val events = Channel<HeatingEvent>(Channel.UNLIMITED)
            val client = HeatingClient("127.0.0.1", server.localPort, password, "phone-1")
            val job = launch(Dispatchers.IO) { client.events().collect { events.send(it) } }
            server.accept().use { socket ->
                socket.soTimeout = 5_000
                withTimeout(10_000) { test(client, events, socket, socket.getInputStream().bufferedReader()) }
            }
            job.cancel()
        }
    }

    private fun Socket.write(line: String) = getOutputStream().write((line + "\n").toByteArray())

    private fun both(login: String): String {
        fun value(name: String) = Regex("\"$name\":\"([^\"]*)\"").find(login)!!.groupValues[1]
        val both = ":$NONCE:${value("nonce")}:${value("clientId")}"
        assertEquals(hmac(PASSWORD.toByteArray(), "client$both").hex(), value("mac"))
        return both
    }

    private fun signed(session: ByteArray, number: String, message: String) = "${hmac(session, "$number:$message").hex()} $message"

    private fun hmac(key: ByteArray, text: String): ByteArray =
        Mac.getInstance("HmacSHA256").apply { init(SecretKeySpec(key, "HmacSHA256")) }.doFinal(text.toByteArray())

    private fun ByteArray.hex() = joinToString("") { "%02x".format(it) }

    private companion object {
        const val PASSWORD = "correct-horse-battery"
        const val NONCE = "000102030405060708090a0b0c0d0e0f"
        const val HELLO = """{"type":"hello","protocol":1,"nonce":"$NONCE"}"""
        const val ROOMS = """{"type":"rooms","rooms":[]}"""
    }
}
