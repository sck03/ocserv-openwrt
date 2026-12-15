package dev.opentunnel.vpn.core

import org.junit.Assert.*
import org.junit.Test

class TrafficWindowTest {
    @Test fun expiresUidsMissingAcrossRebases() {
        val window = TrafficWindow(100)
        window.sample(1000) { _, _ -> mapOf(1 to UidTrafficBytes(1000, 0)) }
        window.sample(1100) { _, _ -> emptyMap() }
        window.sample(1200) { _, _ -> emptyMap() }
        assertEquals(7L, window.sample(1210) { _, _ -> mapOf(1 to UidTrafficBytes(7, 0)) }!![1]!!.rxBytes)
    }
    @Test fun rebasingPreservesCountersAndBoundsQueries() {
        val window = TrafficWindow(100)
        val ranges = mutableListOf<Long>()
        fun query(start: Long, end: Long): Map<Int, UidTrafficBytes> {
            ranges.add(end - start)
            return mapOf(1 to UidTrafficBytes(end - start, (end - start) * 2))
        }
        for (now in 1000L..2000L step 10) {
            val bytes = window.sample(now, ::query)!!.getValue(1)
            assertEquals(now - 900, bytes.rxBytes)
            assertEquals((now - 900) * 2, bytes.txBytes)
        }
        assertTrue(ranges.all { it <= 200 })
    }
    @Test fun longPauseAndClockChangesPreserveCollectedTotalsWithoutQueryingTheGap() {
        val window = TrafficWindow(100)
        fun read(start: Long, end: Long): Map<Int, UidTrafficBytes> {
            assertTrue(end - start <= 200)
            return mapOf(1 to UidTrafficBytes(end - start, 0))
        }
        window.sample(1000, ::read)
        assertEquals(150L, window.sample(1050, ::read)!![1]!!.rxBytes)
        assertEquals(150L, window.sample(10000, ::read)!![1]!!.rxBytes)
        assertEquals(160L, window.sample(10010, ::read)!![1]!!.rxBytes)
        assertEquals(160L, window.sample(5000, ::read)!![1]!!.rxBytes)
    }
    @Test fun failedSecondQueryDoesNotCommitTheRebase() {
        val window = TrafficWindow(100)
        fun read(start: Long, end: Long) = mapOf(1 to UidTrafficBytes(end - start, 0))
        window.sample(1000, ::read)
        assertNull(window.sample(1100) { start, end -> if (start == 1000L) null else read(start, end) })
        assertEquals(200L, window.sample(1100, ::read)!![1]!!.rxBytes)
        assertEquals(210L, window.sample(1110, ::read)!![1]!!.rxBytes)
    }
    @Test fun missingUidAcrossRebaseAndCounterResetCannotCreateSpikes() {
        val window = TrafficWindow(100)
        window.sample(1000) { _, _ -> mapOf(1 to UidTrafficBytes(1000, 0)) }
        window.sample(1100) { start, _ -> if (start == 1000L) emptyMap() else mapOf(1 to UidTrafficBytes(1200, 0)) }
        assertEquals(1200L, window.sample(1110) { _, _ -> mapOf(1 to UidTrafficBytes(9000, 0)) }!![1]!!.rxBytes)
        assertEquals(1210L, window.sample(1120) { _, _ -> mapOf(1 to UidTrafficBytes(9010, 0)) }!![1]!!.rxBytes)
        assertEquals(1210L, window.sample(1130) { _, _ -> mapOf(1 to UidTrafficBytes(5, 0)) }!![1]!!.rxBytes)
        assertEquals(1215L, window.sample(1140) { _, _ -> mapOf(1 to UidTrafficBytes(10, 0)) }!![1]!!.rxBytes)
    }
}
