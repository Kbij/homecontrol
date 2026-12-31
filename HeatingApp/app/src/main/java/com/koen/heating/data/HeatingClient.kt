package com.koen.heating.data

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.ProducerScope
import kotlinx.coroutines.channels.awaitClose
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.callbackFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.decodeFromJsonElement
import kotlinx.serialization.json.encodeToJsonElement
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.ConnectException
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NoRouteToHostException
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.UnknownHostException

sealed interface HeatingEvent {
    /** The state of all rooms: right after connecting and after each change. */
    data class Rooms(val rooms: List<Room>) : HeatingEvent
    /** The server refused a request. */
    data class Refused(val message: String) : HeatingEvent
    /** No connection. The client keeps trying. */
    data class Disconnected(val reason: String) : HeatingEvent
}

/**
 * Connection with the heating server: TCP, one JSON object per line, see Server/HEATING_PROTOCOL.md.
 * Reconnects as long as [events] is collected. Collect it only once; create a new client to start again.
 */
class HeatingClient(
    private val host: String,
    private val port: Int,
    /** Empty for the port without login */
    private val password: String = "",
    /** Fixed and unique for this phone */
    private val clientId: String = "app",
) {
    private val lock = Any()
    private var socket: Socket? = null
    private var output: Output? = null  // null until the login is done
    private var stopped = false

    private class Output(val socket: Socket, val session: Session?)

    fun events(): Flow<HeatingEvent> = callbackFlow {
        launch(Dispatchers.IO) {
            while (isActive) {
                val reason = try {
                    runConnection()
                } catch (e: LoginRefusedException) {
                    closeSocket()
                    send(HeatingEvent.Disconnected(describe(e)))
                    return@launch
                } catch (e: IOException) {
                    describe(e)
                } catch (e: IllegalArgumentException) {  // also a SerializationException
                    "ongeldig antwoord van de server"
                }
                closeSocket()
                send(HeatingEvent.Disconnected(reason))
                delay(RECONNECT_DELAY_MS)
            }
        }
        // Closing the socket ends a connect or read that is still waiting
        awaitClose {
            synchronized(lock) { stopped = true }
            closeSocket()
        }
    }

    suspend fun setTemperature(roomId: String, temperature: Double): Boolean = send(buildJsonObject {
        put("type", "setTemperature")
        put("roomId", roomId)
        put("setTemperature", temperature)
    })

    /** Replaces the complete schedule of the room. */
    suspend fun setSchedule(roomId: String, schedule: List<ScheduleEntry>): Boolean = send(buildJsonObject {
        put("type", "setSchedule")
        put("roomId", roomId)
        put("schedule", JSON.encodeToJsonElement(schedule))
    })

    /** The server keeps the schedule and the set temperature when it is switched off. */
    suspend fun setScheduleEnabled(roomId: String, enabled: Boolean): Boolean = send(buildJsonObject {
        put("type", "setScheduleEnabled")
        put("roomId", roomId)
        put("enabled", enabled)
    })

    private suspend fun ProducerScope<HeatingEvent>.runConnection(): String {
        val connection = connect()
        connection.tcpNoDelay = true
        val input = BufferedInputStream(connection.getInputStream())
        val session = if (password.isEmpty()) null else logIn(connection, input)
        connection.soTimeout = RECEIVE_TIMEOUT_MS
        synchronized(lock) {
            if (stopped) return "gestopt"
            output = Output(connection, session)
        }
        sendType("subscribe")
        coroutineScope {
            val ping = launch {
                while (true) {
                    delay(PING_INTERVAL_MS)
                    sendType("ping")
                }
            }
            while (true) {
                val line = readLine(input) ?: break
                parse(session?.check(line) ?: line.toString(Charsets.UTF_8))?.let { send(it) }
            }
            ping.cancel()
        }
        return "verbinding verbroken door de server"
    }

    /** The name can have several addresses, and the server only listens on IPv4. */
    private fun connect(): Socket {
        val addresses = InetAddress.getAllByName(host).sortedBy { it !is Inet4Address }
        var failure: IOException? = null
        for (address in addresses) {
            val connection = Socket()
            synchronized(lock) {
                if (stopped) throw IOException("gestopt")
                socket = connection
            }
            try {
                connection.connect(InetSocketAddress(address, port), CONNECT_TIMEOUT_MS)
                return connection
            } catch (e: IOException) {
                connection.closeQuietly()
                failure = failure ?: e
            }
        }
        throw failure ?: UnknownHostException(host)
    }

    private fun logIn(connection: Socket, input: InputStream): Session {
        connection.soTimeout = CONNECT_TIMEOUT_MS
        return try {
            login(
                password, clientId,
                readLine = { readLine(input) ?: throw IOException("verbinding verbroken door de server") },
                writeLine = { connection.getOutputStream().write((it + "\n").toByteArray()) },
            )
        } catch (e: SocketTimeoutException) {
            throw IOException("de server vraagt geen wachtwoord, klopt de poort?", e)
        }
    }

    private suspend fun sendType(type: String) = send(JsonObject(mapOf("type" to JsonPrimitive(type))))

    /** @return false when it is not sent */
    private suspend fun send(message: JsonObject): Boolean = withContext(Dispatchers.IO) {
        val current = synchronized(lock) { output } ?: return@withContext false
        try {
            // Signing and writing together: the number of the message is part of the signature
            synchronized(current) {
                val line = current.session?.sign(message.toString()) ?: message.toString()
                current.socket.getOutputStream().write((line + "\n").toByteArray())
            }
            true
        } catch (e: IOException) {
            current.socket.closeQuietly()  // also ends the read, which starts the reconnect
            false
        }
    }

    private fun closeSocket() = synchronized(lock) {
        socket?.closeQuietly()
        socket = null
        output = null
    }

    private fun Socket.closeQuietly() {
        try {
            close()
        } catch (_: IOException) {
        }
    }

    private fun describe(e: IOException) = when (e) {
        is UnknownHostException -> "server niet gevonden"
        is SocketTimeoutException -> "de server antwoordt niet"
        is ConnectException, is NoRouteToHostException -> "server niet bereikbaar"
        else -> e.message ?: "verbinding verbroken"
    }

    internal companion object {
        private const val CONNECT_TIMEOUT_MS = 5_000
        private const val RECONNECT_DELAY_MS = 5_000L
        private const val PING_INTERVAL_MS = 30_000L
        // The server answers every ping, so a longer silence means that the connection is lost
        private const val RECEIVE_TIMEOUT_MS = 40_000
        private const val MAX_LINE_LENGTH = 64 * 1024

        // encodeDefaults: also send the days when an entry is valid every day
        private val JSON = Json { ignoreUnknownKeys = true; encodeDefaults = true }

        /** null for a message this app doesn't use */
        fun parse(line: String): HeatingEvent? {
            val json = JSON.parseToJsonElement(line).jsonObject
            return when (json["type"]?.jsonPrimitive?.contentOrNull) {
                "rooms" -> HeatingEvent.Rooms(
                    JSON.decodeFromJsonElement(requireNotNull(json["rooms"]) { "no rooms" })
                )
                "hello" -> throw LoginRefusedException("de server vraagt een wachtwoord")
                "error" -> HeatingEvent.Refused(json["message"]?.jsonPrimitive?.contentOrNull ?: "onbekende fout")
                else -> null
            }
        }

        private fun readLine(input: InputStream): ByteArray? {
            val line = ByteArrayOutputStream()
            while (true) {
                val byte = input.read()
                if (byte < 0) return null
                if (byte == '\n'.code) return line.toByteArray()
                if (line.size() >= MAX_LINE_LENGTH) throw IOException("te lang antwoord van de server")
                line.write(byte)
            }
        }
    }
}
