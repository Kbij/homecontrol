package com.koen.heating.data

import kotlinx.serialization.Serializable
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.floor
import kotlin.math.roundToInt

const val MIN_TEMPERATURE = 10.0
const val MAX_TEMPERATURE = 26.0
const val TEMPERATURE_STEP = 0.5

/** The server switches the heater off when there is no measurement for this long. */
const val STALE_SECONDS = 120.0

/** Day 1 is Monday, day 7 is Sunday. */
val ALL_DAYS = 1..7

private val TIME = Regex("([01]\\d|2[0-3]):[0-5]\\d")

/** From this time of the day (local time of the server) the room gets this temperature, on these days. */
@Serializable
data class ScheduleEntry(val time: String, val setTemperature: Double, val days: List<Int> = ALL_DAYS.toList()) {
    init {
        require(TIME.matches(time)) { "invalid time" }
        require(days.isNotEmpty() && days.all { it in ALL_DAYS }) { "invalid day" }
    }

    val minutes: Int get() = time.substringBefore(':').toInt() * 60 + time.substringAfter(':').toInt()
}

/** One room, as received from the server. */
@Serializable
data class Room(
    val roomId: String,
    val name: String? = null,
    /** null when there is no measurement yet */
    val temperature: Double? = null,
    /** Age of the measurement when this message was received */
    val ageSeconds: Double? = null,
    val setTemperature: Double? = null,
    val heaterOn: Boolean = false,
    /** null when the server doesn't support a schedule */
    val schedule: List<ScheduleEntry>? = null,
    val scheduleEnabled: Boolean? = null,
) {
    val displayName: String get() = name?.ifEmpty { null } ?: roomId
    val supportsSchedule: Boolean get() = schedule != null && scheduleEnabled != null
}

/** The next half degree up or down, so 20.3 becomes 20.5 or 20.0. */
fun stepTemperature(temperature: Double, up: Boolean): Double {
    val steps = temperature / TEMPERATURE_STEP
    // The margin keeps a rounding error from counting as a step
    val next = if (up) floor(steps + 0.01) + 1 else ceil(steps - 0.01) - 1
    return (next * TEMPERATURE_STEP).coerceIn(MIN_TEMPERATURE, MAX_TEMPERATURE)
}

fun sameTemperature(a: Double?, b: Double?): Boolean = a != null && b != null && abs(a - b) < 0.05

/** A line of the schedule while it is edited. [id] only identifies it on the screen. */
data class DraftEntry(val id: Int, val minutes: Int, val temperature: Double, val days: Set<Int>) {
    fun toEntry() = ScheduleEntry(formatMinutes(minutes), temperature, days.sorted())
}

fun formatMinutes(minutes: Int): String = "%02d:%02d".format(java.util.Locale.ROOT, minutes / 60, minutes % 60)

const val MAX_SCHEDULE_ENTRIES = 50

/** What is wrong with the schedule, or null when it can be saved. */
fun findProblem(draft: List<DraftEntry>): String? {
    if (draft.size > MAX_SCHEDULE_ENTRIES) return "Hoogstens $MAX_SCHEDULE_ENTRIES tijden zijn mogelijk"
    draft.find { it.days.isEmpty() }?.let { return "Kies minstens één dag voor ${formatMinutes(it.minutes)}" }
    draft.forEachIndexed { index, entry ->
        if (draft.drop(index + 1).any { it.minutes == entry.minutes && it.days.intersect(entry.days).isNotEmpty() }) {
            return "${formatMinutes(entry.minutes)} staat twee keer op dezelfde dag"
        }
    }
    return null
}

fun List<DraftEntry>.toSchedule(): List<ScheduleEntry> =
    map { it.toEntry() }.sortedWith(compareBy({ it.minutes }, { it.days.first() }))

/** Equal apart from the order, which the server may change. */
fun sameSchedule(a: List<ScheduleEntry>, b: List<ScheduleEntry>): Boolean {
    fun key(entry: ScheduleEntry) = Triple(entry.time, (entry.setTemperature * 10).roundToInt(), entry.days.toSet())
    return a.size == b.size && a.map(::key).toSet() == b.map(::key).toSet()
}
