package com.koen.heating

import android.app.Application
import android.content.Context
import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.koen.heating.data.ALL_DAYS
import com.koen.heating.data.DraftEntry
import com.koen.heating.data.HeatingClient
import com.koen.heating.data.HeatingEvent
import com.koen.heating.data.Room
import com.koen.heating.data.ScheduleEntry
import com.koen.heating.data.findProblem
import com.koen.heating.data.sameSchedule
import com.koen.heating.data.sameTemperature
import com.koen.heating.data.stepTemperature
import com.koen.heating.data.toSchedule
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.util.UUID

/** The schedule that is being edited. Nothing is sent before saving. */
data class ScheduleEditor(
    val roomId: String,
    val original: List<ScheduleEntry>,
    val draft: List<DraftEntry>,
    val nextId: Int,
    val saving: Boolean = false,
    val error: String? = null,
) {
    val changed: Boolean get() = draft.any { it.days.isEmpty() } || !sameSchedule(draft.toSchedule(), original)
}

/** Everything here runs on the main thread. */
class HeatingViewModel(application: Application) : AndroidViewModel(application) {
    private val preferences = application.getSharedPreferences("settings", Context.MODE_PRIVATE)

    var host by mutableStateOf(preferences.getString(KEY_HOST, null) ?: DEFAULT_HOST)
        private set
    var port by mutableStateOf(preferences.getInt(KEY_PORT, DEFAULT_PORT))
        private set
    /** Empty: a port without login */
    var password by mutableStateOf(preferences.getString(KEY_PASSWORD, null) ?: "")
        private set
    private val clientId = preferences.getString(KEY_CLIENT_ID, null)
        ?: UUID.randomUUID().toString().also { preferences.edit().putString(KEY_CLIENT_ID, it).apply() }

    /** null until the first answer of the server. Stays visible while there is no connection. */
    var rooms by mutableStateOf<List<Room>?>(null)
        private set
    /** [SystemClock.elapsedRealtime] of [rooms] */
    var receivedAt = 0L
        private set
    var online by mutableStateOf(false)
        private set
    /** Why there is no connection, null while connecting for the first time */
    var problem by mutableStateOf<String?>(null)
        private set
    /** Shown once, then [onMessageShown] */
    var message by mutableStateOf<String?>(null)
        private set
    var editor by mutableStateOf<ScheduleEditor?>(null)
        private set

    private class Change(val temperature: Double, val sent: Boolean)

    /** Chosen with + and -, not yet confirmed by the server. By room id. */
    private val changes = mutableStateMapOf<String, Change>()
    private val changeJobs = mutableMapOf<String, Job>()

    private var client: HeatingClient? = null
    private var connectionJob: Job? = null
    private var stopJob: Job? = null
    private var saveJob: Job? = null

    fun onStart() {
        stopJob?.cancel()
        if (connectionJob?.isActive != true) connect()
    }

    fun onStop() {
        // Android may end the app any moment now, so don't wait for more taps
        changes.filterValues { !it.sent }.keys.forEach { sendTemperature(it, 0) }
        stopJob = viewModelScope.launch {
            delay(STOP_DELAY_MS)
            disconnect()
        }
    }

    fun onMessageShown() {
        message = null
    }

    fun setServer(newHost: String, newPort: Int, newPassword: String) {
        if (newHost == host && newPort == port && newPassword == password) return
        host = newHost
        port = newPort
        password = newPassword
        preferences.edit().putString(KEY_HOST, newHost).putInt(KEY_PORT, newPort).putString(KEY_PASSWORD, newPassword).apply()
        disconnect()
        rooms = null
        problem = null
        connect()
    }

    private fun connect() {
        val newClient = HeatingClient(host, port, password, clientId)
        client = newClient
        connectionJob = viewModelScope.launch { newClient.events().collect(::onEvent) }
    }

    private fun disconnect() {
        connectionJob?.cancel()
        connectionJob = null
        client = null
        onOffline()
    }

    private fun onEvent(event: HeatingEvent) {
        when (event) {
            is HeatingEvent.Rooms -> onRooms(event.rooms)
            is HeatingEvent.Refused -> onRefused(event.message)
            is HeatingEvent.Disconnected -> {
                problem = event.reason
                onOffline()
            }
        }
    }

    private fun onRooms(newRooms: List<Room>) {
        receivedAt = SystemClock.elapsedRealtime()
        rooms = newRooms
        online = true
        problem = null
        for ((roomId, change) in changes.toMap()) {
            val room = newRooms.find { it.roomId == roomId }
            if (room == null || change.sent && sameTemperature(room.setTemperature, change.temperature)) dropChange(roomId)
        }
        editor?.let { current ->
            val schedule = newRooms.find { it.roomId == current.roomId }?.schedule
            if (schedule == null) {
                closeEditor()
                message = "Deze kamer bestaat niet meer"
            } else if (current.saving && sameSchedule(schedule, current.draft.toSchedule())) {
                closeEditor()
                message = "Schema opgeslagen"
            }
        }
    }

    private fun onRefused(reason: String) {
        changes.filterValues { it.sent }.keys.forEach(::dropChange)
        if (editor?.saving == true) saveFailed("De server weigert het schema: $reason")
        else message = "De server weigert: $reason"
    }

    private fun onOffline() {
        online = false
        if (changes.isNotEmpty()) {
            changes.keys.toList().forEach(::dropChange)
            message = "De temperatuur is misschien niet aangepast, er is geen verbinding"
        }
        if (editor?.saving == true) saveFailed("Verbinding verbroken, het schema is misschien niet opgeslagen")
    }

    // ---- Temperature ----

    fun chosenTemperature(room: Room): Double? = changes[room.roomId]?.temperature ?: room.setTemperature
    fun isChanging(room: Room): Boolean = room.roomId in changes

    fun changeTemperature(room: Room, up: Boolean) {
        if (!online) return
        changes[room.roomId] = Change(stepTemperature(chosenTemperature(room) ?: START_TEMPERATURE, up), sent = false)
        sendTemperature(room.roomId, TAP_DELAY_MS)
    }

    /** Waits for more taps first, so the server only gets the last temperature. */
    private fun sendTemperature(roomId: String, waitMs: Long) {
        changeJobs[roomId]?.cancel()
        changeJobs[roomId] = viewModelScope.launch {
            delay(waitMs)
            val temperature = changes[roomId]?.temperature ?: return@launch
            changes[roomId] = Change(temperature, sent = true)
            val sent = client?.setTemperature(roomId, temperature) == true
            if (sent) delay(ANSWER_TIMEOUT_MS)  // onRooms cancels this when the server confirms
            message = if (sent) "De server bevestigt de temperatuur niet" else "Niet verstuurd, er is geen verbinding"
            changes.remove(roomId)
        }
    }

    private fun dropChange(roomId: String) {
        changeJobs.remove(roomId)?.cancel()
        changes.remove(roomId)
    }

    // ---- Schedule ----

    /** The switch follows the answer of the server. */
    fun setScheduleEnabled(roomId: String, enabled: Boolean) {
        viewModelScope.launch {
            if (client?.setScheduleEnabled(roomId, enabled) != true) message = "Niet verstuurd, er is geen verbinding"
        }
    }

    fun openEditor(room: Room) {
        val schedule = room.schedule ?: return
        val draft = schedule.mapIndexed { index, entry ->
            DraftEntry(index, entry.minutes, entry.setTemperature, entry.days.toSet())
        }
        editor = ScheduleEditor(room.roomId, schedule, draft, draft.size)
    }

    fun closeEditor() {
        saveJob?.cancel()
        editor = null
    }

    fun addEntry(minutes: Int) = edit {
        val temperature = it.draft.lastOrNull()?.temperature ?: START_TEMPERATURE
        it.copy(draft = it.draft + DraftEntry(it.nextId, minutes, temperature, ALL_DAYS.toSet()), nextId = it.nextId + 1)
    }

    fun updateEntry(entry: DraftEntry) = edit { current ->
        current.copy(draft = current.draft.map { if (it.id == entry.id) entry else it })
    }

    fun removeEntry(id: Int) = edit { current -> current.copy(draft = current.draft.filter { it.id != id }) }

    private fun edit(change: (ScheduleEditor) -> ScheduleEditor) {
        val current = editor ?: return
        if (!current.saving) editor = change(current).copy(error = null)
    }

    fun saveSchedule() {
        val current = editor ?: return
        if (current.saving) return
        findProblem(current.draft)?.let {
            saveFailed(it)
            return
        }
        editor = current.copy(saving = true, error = null)
        saveJob = viewModelScope.launch {
            if (client?.setSchedule(current.roomId, current.draft.toSchedule()) != true) {
                saveFailed("Niet verstuurd, er is geen verbinding")
                return@launch
            }
            delay(ANSWER_TIMEOUT_MS)  // onRooms closes the editor when the server confirms
            saveFailed("De server bevestigt het schema niet")
        }
    }

    private fun saveFailed(reason: String) {
        editor = editor?.copy(saving = false, error = reason)
        saveJob?.cancel()
    }

    companion object {
        const val DEFAULT_HOST = "kiosk.lan"
        const val DEFAULT_PORT = 5679
        private const val KEY_HOST = "host"
        private const val KEY_PORT = "port"
        private const val KEY_PASSWORD = "password"
        private const val KEY_CLIENT_ID = "clientId"
        private const val START_TEMPERATURE = 20.0
        private const val TAP_DELAY_MS = 700L
        private const val ANSWER_TIMEOUT_MS = 5_000L
        private const val STOP_DELAY_MS = 5_000L
    }
}
