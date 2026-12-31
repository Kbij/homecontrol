package com.koen.heating.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TimePicker
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.rememberTimePickerState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.koen.heating.HeatingViewModel
import com.koen.heating.ScheduleEditor
import com.koen.heating.data.ALL_DAYS
import com.koen.heating.data.DraftEntry
import com.koen.heating.data.MAX_SCHEDULE_ENTRIES
import com.koen.heating.data.Room
import com.koen.heating.data.formatMinutes
import com.koen.heating.data.stepTemperature

private val DAY_NAMES = listOf("Ma", "Di", "Wo", "Do", "Vr", "Za", "Zo")
private const val NEW_ENTRY_MINUTES = 7 * 60

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun ScheduleScreen(viewModel: HeatingViewModel, editor: ScheduleEditor, room: Room, snackbar: SnackbarHostState) {
    var askDiscard by remember { mutableStateOf(false) }
    var addTime by remember { mutableStateOf(false) }
    var timeOf by remember { mutableStateOf<DraftEntry?>(null) }
    val back = { if (editor.changed) askDiscard = true else viewModel.closeEditor() }
    BackHandler(onBack = back)

    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text("Schema ${room.displayName}", maxLines = 1, overflow = TextOverflow.Ellipsis) },
                navigationIcon = {
                    IconButton(onClick = back) { Icon(Icons.AutoMirrored.Filled.ArrowBack, "Terug") }
                },
                actions = {
                    TextButton(
                        onClick = viewModel::saveSchedule,
                        enabled = viewModel.online && editor.changed && !editor.saving,
                    ) { Text(if (editor.saving) "Bezig…" else "Opslaan") }
                },
            )
        },
        snackbarHost = { SnackbarHost(snackbar) },
    ) { padding ->
        Column(Modifier.padding(padding).fillMaxSize()) {
            if (!viewModel.online) OfflineBanner(viewModel)
            editor.error?.let {
                Text(it, Modifier.padding(horizontal = 16.dp, vertical = 8.dp), color = MaterialTheme.colorScheme.error)
            }
            LazyColumn(contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                item { EnabledRow(viewModel, room) }
                items(editor.draft, key = { it.id }) { entry ->
                    EntryCard(
                        entry = entry,
                        enabled = !editor.saving,
                        onTime = { timeOf = entry },
                        onChange = viewModel::updateEntry,
                        onRemove = { viewModel.removeEntry(entry.id) },
                    )
                }
                item {
                    OutlinedButton(
                        onClick = { addTime = true },
                        enabled = !editor.saving && editor.draft.size < MAX_SCHEDULE_ENTRIES,
                        modifier = Modifier.fillMaxWidth(),
                    ) { Text("Tijd toevoegen") }
                }
                item {
                    Text(
                        "Een temperatuur blijft gelden tot de volgende tijd in het schema, ook als dat pas dagen later is.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
        }
    }

    if (addTime) {
        TimeDialog(NEW_ENTRY_MINUTES, onClose = { addTime = false }) { viewModel.addEntry(it) }
    }
    timeOf?.let { entry ->
        TimeDialog(entry.minutes, onClose = { timeOf = null }) { viewModel.updateEntry(entry.copy(minutes = it)) }
    }
    if (askDiscard) {
        AlertDialog(
            onDismissRequest = { askDiscard = false },
            title = { Text("Wijzigingen weggooien?") },
            text = { Text("Het schema is nog niet opgeslagen.") },
            confirmButton = { TextButton(onClick = viewModel::closeEditor) { Text("Weggooien") } },
            dismissButton = { TextButton(onClick = { askDiscard = false }) { Text("Verder bewerken") } },
        )
    }
}

/** Works at once, separate from saving the times. */
@Composable
private fun EnabledRow(viewModel: HeatingViewModel, room: Room) {
    val enabled = room.scheduleEnabled == true
    Row(verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text("Schema gebruiken", style = MaterialTheme.typography.titleMedium)
            Text(
                // Switched off is not the same as no heating
                if (enabled) "Werkt meteen, zonder opslaan"
                else "Uit: de kamer blijft op ${formatTemperature(room.setTemperature)}",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        Switch(enabled, { viewModel.setScheduleEnabled(room.roomId, it) }, enabled = viewModel.online)
    }
}

@Composable
private fun EntryCard(
    entry: DraftEntry,
    enabled: Boolean,
    onTime: () -> Unit,
    onChange: (DraftEntry) -> Unit,
    onRemove: () -> Unit,
) {
    Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainer)) {
        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                TextButton(onClick = onTime, enabled = enabled, contentPadding = PaddingValues(horizontal = 4.dp)) {
                    Text(formatMinutes(entry.minutes), style = MaterialTheme.typography.headlineSmall)
                }
                Box(Modifier.weight(1f), contentAlignment = Alignment.Center) {
                    TemperatureStepper(entry.temperature, changing = false, enabled = enabled, label = null) { up ->
                        onChange(entry.copy(temperature = stepTemperature(entry.temperature, up)))
                    }
                }
                IconButton(onClick = onRemove, enabled = enabled) {
                    Icon(Icons.Default.Delete, "${formatMinutes(entry.minutes)} verwijderen")
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                for (day in ALL_DAYS) {
                    DayToggle(DAY_NAMES[day - 1], day in entry.days, enabled, Modifier.weight(1f)) { on ->
                        onChange(entry.copy(days = if (on) entry.days + day else entry.days - day))
                    }
                }
            }
        }
    }
}

@Composable
private fun DayToggle(name: String, on: Boolean, enabled: Boolean, modifier: Modifier, onToggle: (Boolean) -> Unit) {
    val colors = MaterialTheme.colorScheme
    Box(
        modifier
            .height(44.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(if (on) colors.primary else colors.surfaceVariant)
            .toggleable(on, enabled = enabled, role = Role.Checkbox, onValueChange = onToggle),
        contentAlignment = Alignment.Center,
    ) {
        Text(name, color = if (on) colors.onPrimary else colors.onSurfaceVariant, maxLines = 1)
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun TimeDialog(minutes: Int, onClose: () -> Unit, onChosen: (Int) -> Unit) {
    val state = rememberTimePickerState(minutes / 60, minutes % 60, is24Hour = true)
    AlertDialog(
        onDismissRequest = onClose,
        text = { TimePicker(state) },
        confirmButton = {
            TextButton(onClick = {
                onChosen(state.hour * 60 + state.minute)
                onClose()
            }) { Text("OK") }
        },
        dismissButton = { TextButton(onClick = onClose) { Text("Annuleren") } },
    )
}
