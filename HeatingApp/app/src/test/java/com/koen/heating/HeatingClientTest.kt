package com.koen.heating

import com.koen.heating.data.HeatingClient
import com.koen.heating.data.HeatingEvent
import com.koen.heating.data.ScheduleEntry
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.net.InetAddress
import java.net.ServerSocket

class HeatingClientTest {
    @Test
    fun readsTheRoomsOfTheServer() {
        val event = HeatingClient.parse(
            """{"rooms":[{"ageSeconds":4,"heaterOn":true,"heaterOutput":0,"learning":true,"name":"Zolder","roomId":"1CDB",
               "schedule":[{"time":"07:00","setTemperature":21,"days":[1,2]}],"scheduleEnabled":false,"setTemperature":23,
               "temperature":22.62},{"roomId":"2","name":null,"temperature":null,"ageSeconds":null,"setTemperature":null,
               "heaterOn":false,"heaterOutput":null}],"type":"rooms"}"""
        ) as HeatingEvent.Rooms
        val (attic, unknown) = event.rooms
        assertEquals("Zolder", attic.displayName)
        assertEquals(listOf(ScheduleEntry("07:00", 21.0, listOf(1, 2))), attic.schedule)
        assertTrue(attic.supportsSchedule)
        assertEquals("2", unknown.displayName)
        assertNull(unknown.temperature)
        assertNull(HeatingClient.parse("""{"type":"pong"}"""))
    }

    @Test
    fun subscribesAndSendsChanges() = runBlocking {
        ServerSocket(0, 1, InetAddress.getLoopbackAddress()).use { server ->
            val events = Channel<HeatingEvent>(Channel.UNLIMITED)
            val client = HeatingClient("127.0.0.1", server.localPort)
            val job = launch(Dispatchers.IO) { client.events().collect { events.send(it) } }
            withTimeout(10_000) {
                server.accept().use { socket ->
                    socket.soTimeout = 5_000
                    val input = socket.getInputStream().bufferedReader()
                    assertEquals("""{"type":"subscribe"}""", input.readLine())
                    socket.getOutputStream().write("{\"type\":\"rooms\",\"rooms\":[]}\n".toByteArray())
                    assertEquals(HeatingEvent.Rooms(emptyList()), events.receive())

                    assertTrue(client.setTemperature("1", 20.5))
                    assertEquals("""{"type":"setTemperature","roomId":"1","setTemperature":20.5}""", input.readLine())
                    assertTrue(client.setSchedule("1", listOf(ScheduleEntry("07:00", 21.0))))
                    assertEquals(
                        """{"type":"setSchedule","roomId":"1","schedule":""" +
                            """[{"time":"07:00","setTemperature":21.0,"days":[1,2,3,4,5,6,7]}]}""",
                        input.readLine()
                    )
                    assertTrue(client.setScheduleEnabled("1", false))
                    assertEquals("""{"type":"setScheduleEnabled","roomId":"1","enabled":false}""", input.readLine())
                }
                assertTrue(events.receive() is HeatingEvent.Disconnected)
                // Stopping also works while the client waits to reconnect
                job.cancel()
                job.join()
            }
        }
    }


    @Test
    fun triesAllAddressesOfTheServer() = runBlocking {
        // localhost is 127.0.0.1 and ::1, and only the second one answers
        ServerSocket(0, 1, InetAddress.getByName("::1")).use { server ->
            val job = launch(Dispatchers.IO) { HeatingClient("localhost", server.localPort).events().collect {} }
            server.soTimeout = 10_000
            server.accept().use { assertEquals("""{"type":"subscribe"}""", it.getInputStream().bufferedReader().readLine()) }
            job.cancel()
        }
    }
}
