package dev.opentunnel.vpn.core

import org.junit.Assert.*
import org.junit.Test

class SpeedHistoryTest {
    @Test fun publishedSnapshotsSurviveOverwriteWrapAndClear() {
        val history = SpeedHistory(513)
        repeat(513) { history.sample((it + 1) * 1000L, it.toLong(), -it.toLong()) }
        val first = history.snapshot()
        history.sample(513_900, 9999, 9999)
        val replaced = history.snapshot()
        repeat(600) { history.sample((it + 514) * 1000L, 42, 43) }
        val wrapped = history.snapshot()
        history.clear(2_000_000)
        history.sample(2_000_000, 8, 9, 2_000_000)
        assertEquals((0L..512L).toList(), first.rx)
        assertEquals(9999L, replaced.rx.last())
        assertEquals(511L, replaced.rx[511])
        assertEquals(List(513) { 42L }, wrapped.rx)
        assertEquals(listOf(8L), history.snapshot().rx)
        assertNotEquals(first.revision, replaced.revision)
    }
    @Test fun arbitraryCapacitiesMatchAReferenceRing() {
        for (capacity in listOf(1, 6, 255, 256, 257, 513)) {
            val history = SpeedHistory(capacity)
            val expected = ArrayDeque<Long>()
            repeat(1300) {
                history.sample((it + 1) * 1000L, it.toLong(), -it.toLong())
                expected.addLast(it.toLong())
                if (expected.size > capacity) expected.removeFirst()
                if (it % 7 == 0) assertEquals(expected.toList(), history.snapshot().rx)
            }
        }
    }
    @Test fun lowFrequencySamplesKeepTheTimeAxisAndStorageBounded() {
        val history = SpeedHistory(6)
        history.sample(1000, 1, 2)
        history.sample(6000, 10, 20)
        assertEquals(listOf(1L, 10L, 10L, 10L, 10L, 10L), history.snapshot().rx)
        history.sample(3_600_000, 30, 40)
        assertEquals(List(6) { 30L }, history.snapshot().rx)
        history.sample(3_600_900, 50, 60)
        assertEquals(50L, history.snapshot().rx.last())
        assertEquals(6, history.snapshot().rx.size)
        history.clear()
        assertTrue(history.snapshot().rx.isEmpty())
    }
    @Test fun aLateSampleCannotPublishAnEarlierConnection() {
        val history = SpeedHistory(8)
        history.sample(1000, 1, 2, 1000)
        history.clear(2000)
        history.sample(1500, 1000, 2000, 1000)
        assertTrue(history.snapshot().rx.isEmpty())
        history.sample(2000, 3, 4, 2000)
        assertEquals(2000L, history.snapshot().session)
        assertEquals(listOf(3L), history.snapshot().rx)
    }
}
