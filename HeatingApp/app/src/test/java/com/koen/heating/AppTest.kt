package com.koen.heating

import android.graphics.Bitmap
import android.graphics.Canvas
import android.os.Looper
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.createEmptyComposeRule
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onFirst
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.SemanticsMatcher
import androidx.lifecycle.ViewModelProvider
import androidx.test.core.app.ActivityScenario
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.time.Duration
import java.util.concurrent.CopyOnWriteArrayList
import kotlin.concurrent.thread

/** Uses the real screens and connection, with a small server that answers like the heating server. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [34], qualifiers = "w411dp-h891dp-xhdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class AppTest {
    @get:Rule
    val compose = createEmptyComposeRule()

    private val server = ServerSocket(0, 5, InetAddress.getLoopbackAddress())
    private val received = CopyOnWriteArrayList<String>()
    @Volatile private var connection: Socket? = null
    @Volatile private var refuse = false
    private var setTemperature = "20.3"
    private var schedule = """[{"time":"06:30","setTemperature":21,"days":[1,2,3,4,5]}]"""
    private var enabled = "false"
    private lateinit var scenario: ActivityScenario<MainActivity>

    @Before
    fun start() {
        thread(isDaemon = true) {
            try {
                while (true) serve(server.accept())
            } catch (_: java.io.IOException) {
            }
        }
        scenario = ActivityScenario.launch(MainActivity::class.java)
        // Not through the preferences: those stay cached from one test to the next
        scenario.onActivity { ViewModelProvider(it)[HeatingViewModel::class.java].setServer("127.0.0.1", server.localPort, "") }
        waitFor(hasText("Living"))
    }

    @After
    fun stop() {
        scenario.close()
        server.close()
        connection?.close()
    }

    @Test
    fun severalTapsSendOneTemperature() {
        screenshot("rooms")
        repeat(3) { tap("Warmer") }  // 20.3 -> 20.5 -> 21.0 -> 21.5
        compose.onNodeWithText("21,5°").assertExists()
        assertEquals(0, count("setTemperature"))
        advance(800)
        waitUntil { count("setTemperature") == 1 }
        assertEquals("""{"type":"setTemperature","roomId":"A","setTemperature":21.5}""", received.last())
        waitUntil {
            var changing = true
            scenario.onActivity {
                val viewModel = ViewModelProvider(it)[HeatingViewModel::class.java]
                changing = viewModel.isChanging(viewModel.rooms!!.first())
            }
            !changing
        }
        advance(6_000)  // longer than the app waits for an answer
        compose.onNodeWithText("De server bevestigt de temperatuur niet").assertDoesNotExist()
        compose.onNodeWithText("21,5°").assertExists()
    }

    @Test
    fun refusedTemperatureGoesBack() {
        refuse = true
        tap("Kouder")
        compose.onNodeWithText("20,0°").assertExists()
        advance(800)
        waitFor(hasText("De server weigert: Test"))
        compose.onNodeWithText("20,3°").assertExists()
    }

    @Test
    fun editsTheSchedule() {
        compose.onNodeWithText("Schema: uit").performClick()
        compose.onNodeWithText("06:30").assertExists()
        compose.onNodeWithText("Opslaan").assertIsNotEnabled()
        tap("Warmer")
        compose.onAllNodesWithText("Vr").onFirst().performClick()
        compose.onNodeWithText("Tijd toevoegen").performClick()
        compose.onNodeWithText("OK").performClick()
        waitFor(hasText("07:00"))
        screenshot("schedule")
        // Both are valid on Monday, but at another time
        compose.onNodeWithText("Opslaan").performClick()
        waitFor(hasText("Schema: uit"))
        assertEquals(
            """{"type":"setSchedule","roomId":"A","schedule":[{"time":"06:30","setTemperature":21.5,"days":[1,2,3,4]},""" +
                """{"time":"07:00","setTemperature":21.5,"days":[1,2,3,4,5,6,7]}]}""",
            received.last()
        )
    }

    @Test
    fun scheduleErrorsKeepTheEditorOpen() {
        refuse = true
        compose.onNodeWithText("Schema: uit").performClick()
        compose.onNodeWithContentDescription("06:30 verwijderen").performClick()
        compose.onNodeWithText("Opslaan").performClick()
        waitFor(hasText("De server weigert het schema: Test"))
        compose.onNodeWithContentDescription("Terug").performClick()
        compose.onNodeWithText("Wijzigingen weggooien?").assertExists()
        compose.onNodeWithText("Weggooien").performClick()
        waitFor(hasText("Schema: uit"))
    }

    @Test
    fun switchesTheSchedule() {
        compose.onNodeWithText("Schema: uit").performClick()
        compose.onNode(SemanticsMatcher.expectValue(
            androidx.compose.ui.semantics.SemanticsProperties.Role, androidx.compose.ui.semantics.Role.Switch
        )).performClick()
        waitFor(hasText("Werkt meteen, zonder opslaan"))
        compose.onNodeWithContentDescription("Terug").performClick()
        waitFor(hasText("Schema: aan"))
    }

    @Test
    fun showsALostConnectionAndReconnects() {
        connection!!.close()
        waitFor(hasText("Geen verbinding met", substring = true))
        compose.onAllNodesWithContentDescription("Warmer").onFirst().assertIsNotEnabled()
        screenshot("offline")
        waitUntil(15_000) { count("subscribe") == 2 }
        waitFor(hasText("Verwarmt"))
    }

    private fun serve(socket: Socket) {
        connection = socket
        thread(isDaemon = true) {
            try {
                socket.getInputStream().bufferedReader().forEachLine { line ->
                    received += line
                    when {
                        "subscribe" in line -> Unit
                        refuse -> {
                            reply(socket, """{"type":"error","message":"Test"}""")
                            return@forEachLine
                        }
                        "setScheduleEnabled" in line -> enabled = line.substringAfter("\"enabled\":").dropLast(1)
                        "setSchedule" in line -> schedule = line.substringAfter("\"schedule\":").dropLast(1)
                        "setTemperature" in line -> setTemperature = line.substringAfter("\"setTemperature\":").dropLast(1)
                    }
                    reply(socket, """{"type":"rooms","rooms":[{"roomId":"A","name":"Living","temperature":20.56,"ageSeconds":4,""" +
                        """"setTemperature":$setTemperature,"heaterOn":true,"heaterOutput":0,"schedule":$schedule,""" +
                        """"scheduleEnabled":$enabled},{"roomId":"1CDBD4F06A2C","name":null,"temperature":17.2,"ageSeconds":4000,""" +
                        """"setTemperature":18,"heaterOn":false,"heaterOutput":null,"schedule":[],"scheduleEnabled":true}]}""")
                }
            } catch (_: java.io.IOException) {
            }
        }
    }

    private fun reply(socket: Socket, line: String) = socket.getOutputStream().write((line + "\n").toByteArray())
    private fun count(type: String) = received.count { "\"type\":\"$type\"" in it }

    // The first room is Living
    private fun tap(description: String) =
        compose.onAllNodesWithContentDescription(description).onFirst().performClick()

    private fun advance(milliseconds: Long) = shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(milliseconds))

    private fun waitFor(matcher: SemanticsMatcher) =
        waitUntil { compose.onAllNodes(matcher).fetchSemanticsNodes().isNotEmpty() }

    private fun waitUntil(timeoutMs: Long = 5_000, condition: () -> Boolean) = compose.waitUntil(timeoutMs) {
        shadowOf(Looper.getMainLooper()).idle()
        condition()
    }

    /** To look at: app/build/screenshots */
    private fun screenshot(name: String) {
        val file = File("build/screenshots/$name.png")
        file.parentFile!!.mkdirs()
        compose.waitForIdle()
        scenario.onActivity { activity ->
            val view = activity.window.decorView
            val bitmap = Bitmap.createBitmap(view.width, view.height, Bitmap.Config.ARGB_8888)
            view.draw(Canvas(bitmap))
            file.outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }
        }
    }
}
