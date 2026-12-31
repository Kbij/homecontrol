package com.koen.heating

import com.koen.heating.data.DraftEntry
import com.koen.heating.data.ScheduleEntry
import com.koen.heating.data.findProblem
import com.koen.heating.data.sameSchedule
import com.koen.heating.data.stepTemperature
import com.koen.heating.data.toSchedule
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class RoomTest {
    @Test
    fun stepsToTheNextHalfDegree() {
        assertEquals(21.0, stepTemperature(20.5, true), 0.0)
        assertEquals(20.0, stepTemperature(20.5, false), 0.0)
        assertEquals(20.5, stepTemperature(20.3, true), 0.0)
        assertEquals(20.0, stepTemperature(20.3, false), 0.0)
        assertEquals(26.0, stepTemperature(26.0, true), 0.0)
        assertEquals(10.0, stepTemperature(10.0, false), 0.0)
    }

    @Test
    fun findsScheduleProblems() {
        val week = DraftEntry(0, 420, 20.0, setOf(1, 2, 3, 4, 5))
        assertNull(findProblem(emptyList()))
        assertNull(findProblem(listOf(week, week.copy(id = 1, days = setOf(6, 7)))))
        assertNotNull(findProblem(listOf(week, week.copy(id = 1, days = setOf(5, 6)))))
        assertNotNull(findProblem(listOf(week.copy(days = emptySet()))))
        assertNotNull(findProblem(List(51) { DraftEntry(it, it, 20.0, setOf(1)) }))
    }

    @Test
    fun sortsAndComparesSchedules() {
        val schedule = listOf(DraftEntry(0, 1320, 16.0, setOf(7, 1)), DraftEntry(1, 425, 20.5, setOf(2))).toSchedule()
        assertEquals(listOf(ScheduleEntry("07:05", 20.5, listOf(2)), ScheduleEntry("22:00", 16.0, listOf(1, 7))), schedule)
        assertTrue(sameSchedule(schedule, schedule.reversed()))
        assertFalse(sameSchedule(schedule, schedule.drop(1)))
    }
}
