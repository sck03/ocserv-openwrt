package dev.opentunnel.vpn.core

data class SpeedSnapshot(val session: Long = 0, val revision: Long = 0, val rx: List<Long> = emptyList(), val tx: List<Long> = emptyList())

/** Bounded one-second buckets; a five-second screen-off sample spans five buckets. */
internal class SpeedHistory(private val capacity: Int = 18000) {
    init { require(capacity > 0) }
    private val chunkSize = minOf(256, capacity)
    private val chunks = (capacity - 1) / chunkSize + 1
    private val rx = Array(chunks) { LongArray(minOf(chunkSize, capacity - it * chunkSize)) }
    private val tx = Array(chunks) { LongArray(minOf(chunkSize, capacity - it * chunkSize)) }
    private val shared = BooleanArray(chunks)
    private var head = 0
    private var count = 0
    private var second = -1L
    private var epoch = 0L
    private var revision = 0L

    @Synchronized fun clear(session: Long = epoch) { head = 0; count = 0; second = -1; epoch = maxOf(epoch, session); revision++ }

    private fun put(index: Int, received: Long, sent: Long) {
        val chunk = index / chunkSize
        // Published chunks are immutable. Only a chunk touched by a new sample
        // is copied; older snapshots retain their own head, count and arrays.
        if (shared[chunk]) {
            rx[chunk] = rx[chunk].copyOf(); tx[chunk] = tx[chunk].copyOf()
            shared[chunk] = false
        }
        rx[chunk][index % chunkSize] = received
        tx[chunk][index % chunkSize] = sent
    }

    @Synchronized fun sample(elapsed: Long, received: Long, sent: Long, session: Long = 0) {
        if (session < epoch || elapsed < session) return
        if (session != epoch) clear(session)
        revision++
        val now = elapsed / 1000
        if (second > now) clear()
        if (second == now && count > 0) {
            val last = (head + count - 1) % capacity
            put(last, received, sent)
            return
        }
        val steps = if (second < 0) 1 else (now - second).coerceAtMost(capacity.toLong()).toInt()
        repeat(steps) {
            val index = (head + count) % capacity
            put(index, received, sent)
            if (count < capacity) count++ else head = (head + 1) % capacity
        }
        second = now
    }

    @Synchronized fun snapshot(): SpeedSnapshot {
        val first = head
        val length = count
        shared.fill(true)
        fun copy(source: Array<LongArray>): List<Long> {
            val values = source.copyOf()
            return object : AbstractList<Long>() {
                override val size get() = length
                override fun get(index: Int): Long {
                    if (index !in 0 until length) throw IndexOutOfBoundsException(index.toString())
                    val position = (first + index) % capacity
                    return values[position / chunkSize][position % chunkSize]
                }
            }
        }
        return SpeedSnapshot(epoch, revision, copy(rx), copy(tx))
    }
}
