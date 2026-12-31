package com.koen.heating.ui

import android.os.SystemClock
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.koen.heating.BuildConfig
import com.koen.heating.HeatingViewModel
import com.koen.heating.data.MAX_TEMPERATURE
import com.koen.heating.data.MIN_TEMPERATURE
import com.koen.heating.data.Room
import com.koen.heating.data.STALE_SECONDS
import kotlinx.coroutines.delay
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

private val DUTCH = Locale("nl", "BE")

fun formatTemperature(temperature: Double?): String =
    if (temperature == null) "–" else String.format(DUTCH, "%.1f°", temperature)

@Composable
fun HeatingScreen(viewModel: HeatingViewModel) {
    val snackbar = remember { SnackbarHostState() }
    LaunchedEffect(viewModel.message) {
        viewModel.message?.let {
            snackbar.showSnackbar(it)
            viewModel.onMessageShown()
        }
    }
    val editor = viewModel.editor
    val room = viewModel.rooms?.find { it.roomId == editor?.roomId }
    if (editor != null && room != null) ScheduleScreen(viewModel, editor, room, snackbar) else RoomsScreen(viewModel, snackbar)
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun RoomsScreen(viewModel: HeatingViewModel, snackbar: SnackbarHostState) {
    var showSettings by rememberSaveable { mutableStateOf(false) }
    // The server only sends changes, so the age of a measurement has to grow here
    var now by remember { mutableLongStateOf(SystemClock.elapsedRealtime()) }
    LaunchedEffect(viewModel.rooms) {
        while (true) {
            now = SystemClock.elapsedRealtime()
            delay(5_000)
        }
    }

    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text("Verwarming") },
                actions = {
                    IconButton(onClick = { showSettings = true }) { Icon(Icons.Default.Settings, "Instellingen") }
                },
            )
        },
        snackbarHost = { SnackbarHost(snackbar) },
    ) { padding ->
        Column(Modifier.padding(padding).fillMaxSize()) {
            val rooms = viewModel.rooms
            if (!viewModel.online && (rooms != null || viewModel.problem != null)) OfflineBanner(viewModel)
            when {
                rooms == null -> if (viewModel.problem == null) Centered { CircularProgressIndicator() }
                rooms.isEmpty() -> Centered { Text("Nog geen kamers") }
                else -> LazyColumn(
                    contentPadding = PaddingValues(16.dp),
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    items(rooms, key = { it.roomId }) { room ->
                        RoomCard(viewModel, room, room.ageSeconds?.plus((now - viewModel.receivedAt).coerceAtLeast(0) / 1000.0))
                    }
                }
            }
        }
    }
    if (showSettings) SettingsDialog(viewModel) { showSettings = false }
}

@Composable
private fun Centered(content: @Composable () -> Unit) =
    Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) { content() }

@Composable
fun OfflineBanner(viewModel: HeatingViewModel) {
    Surface(color = MaterialTheme.colorScheme.errorContainer, modifier = Modifier.fillMaxWidth()) {
        Text(
            "Geen verbinding met ${viewModel.host}" + (viewModel.problem?.let { ": $it" } ?: ""),
            Modifier.padding(horizontal = 16.dp, vertical = 10.dp),
            style = MaterialTheme.typography.bodyMedium,
        )
    }
}

@Composable
private fun RoomCard(viewModel: HeatingViewModel, room: Room, ageSeconds: Double?) {
    val stale = ageSeconds == null || ageSeconds >= STALE_SECONDS
    val muted = MaterialTheme.colorScheme.onSurfaceVariant
    Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainer)) {
        Column(Modifier.padding(start = 20.dp, top = 16.dp, end = 12.dp, bottom = 8.dp)) {
            Text(
                room.displayName,
                style = MaterialTheme.typography.titleLarge,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    formatTemperature(room.temperature),
                    Modifier.weight(1f),
                    fontSize = 46.sp,
                    fontWeight = FontWeight.Light,
                    maxLines = 1,
                    color = if (stale || !viewModel.online) muted else MaterialTheme.colorScheme.onSurface,
                )
                TemperatureStepper(
                    temperature = viewModel.chosenTemperature(room),
                    changing = viewModel.isChanging(room),
                    enabled = viewModel.online,
                    label = "Ingesteld",
                ) { up -> viewModel.changeTemperature(room, up) }
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                val (status, color) = when {
                    !viewModel.online -> "Toestand onbekend" to muted
                    stale -> formatNoData(ageSeconds) to MaterialTheme.colorScheme.error
                    room.heaterOn -> "Verwarmt" to MaterialTheme.colorScheme.primary
                    else -> "Verwarming uit" to muted
                }
                Text(status, Modifier.weight(1f), color = color, style = MaterialTheme.typography.bodyMedium)
                if (room.supportsSchedule) {
                    TextButton(onClick = { viewModel.openEditor(room) }) {
                        Text(
                            when {
                                room.schedule.isNullOrEmpty() -> "Schema: geen"
                                room.scheduleEnabled == true -> "Schema: aan"
                                else -> "Schema: uit"
                            }
                        )
                    }
                }
            }
        }
    }
}

/** − temperature +, also used in the schedule. */
@Composable
fun TemperatureStepper(
    temperature: Double?,
    changing: Boolean,
    enabled: Boolean,
    label: String?,
    onStep: (up: Boolean) -> Unit,
) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        StepButton("−", "Kouder", enabled && (temperature == null || temperature > MIN_TEMPERATURE)) { onStep(false) }
        Column(Modifier.widthIn(min = 72.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Text(
                formatTemperature(temperature),
                style = MaterialTheme.typography.titleLarge,
                textAlign = TextAlign.Center,
                maxLines = 1,
                color = if (changing) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface,
            )
            if (label != null) {
                Text(
                    label,
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
        StepButton("+", "Warmer", enabled && (temperature == null || temperature < MAX_TEMPERATURE)) { onStep(true) }
    }
}

@Composable
private fun StepButton(sign: String, description: String, enabled: Boolean, onClick: () -> Unit) {
    FilledTonalIconButton(
        onClick = onClick,
        enabled = enabled,
        modifier = Modifier.size(52.dp).semantics { contentDescription = description },
    ) { Text(sign, fontSize = 26.sp) }
}

private fun formatNoData(seconds: Double?): String = when {
    seconds == null -> "Nog geen meting"
    seconds < 7_200 -> "Geen meting sinds ${(seconds / 60).toInt()} min"
    seconds < 172_800 -> "Geen meting sinds ${(seconds / 3_600).toInt()} uur"
    else -> "Geen meting sinds ${(seconds / 86_400).toInt()} dagen"
}

@Composable
private fun SettingsDialog(viewModel: HeatingViewModel, onClose: () -> Unit) {
    var host by rememberSaveable { mutableStateOf(viewModel.host) }
    var port by rememberSaveable { mutableStateOf(viewModel.port.toString()) }
    // Not saveable: that would write the password to disk outside the settings
    var password by remember { mutableStateOf(viewModel.password) }
    val portNumber = port.toIntOrNull()?.takeIf { it in 1..65535 }
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text("Instellingen") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(
                    host, { host = it.trim() },
                    label = { Text("Server") },
                    singleLine = true,
                    isError = host.isEmpty(),
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
                )
                OutlinedTextField(
                    port, { port = it.trim() },
                    label = { Text("Poort") },
                    singleLine = true,
                    isError = portNumber == null,
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                )
                OutlinedTextField(
                    password, { password = it.trim() },
                    label = { Text("Wachtwoord") },
                    supportingText = { Text("Leeg voor poort ${HeatingViewModel.DEFAULT_PORT}") },
                    singleLine = true,
                    visualTransformation = PasswordVisualTransformation(),
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                )
                Text(
                    "Versie ${BuildConfig.VERSION_NAME}, gebouwd op " +
                        SimpleDateFormat("d MMM yyyy HH:mm", DUTCH).format(Date(BuildConfig.BUILD_TIME)),
                    style = MaterialTheme.typography.bodySmall,
                )
            }
        },
        confirmButton = {
            TextButton(
                enabled = host.isNotEmpty() && portNumber != null,
                onClick = {
                    viewModel.setServer(host, portNumber!!, password)
                    onClose()
                },
            ) { Text("Opslaan") }
        },
        dismissButton = { TextButton(onClick = onClose) { Text("Annuleren") } },
    )
}
