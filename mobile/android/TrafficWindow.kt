package dev.opentunnel.vpn.core

data class UidTrafficBytes(val rxBytes: Long, val txBytes: Long)
interface TrafficStatsProvider {
    /** Null means unavailable. Missing UIDs have no new observation, never zero. */
    fun getAllUidStats(): Map<Int, UidTrafficBytes>?
    fun getElapsedRealtime(): Long
    fun hasPermission(): Boolean = true
}

/** Bounded queries with overlapping rebases; the collector serializes access. */
internal class TrafficWindow(private val hour: Long = 3_600_000L) {
    private var start: Long? = null
    private var sampledAt = 0L
    private var baseline = emptyMap<Int, UidTrafficBytes>()
    private var previous = emptyMap<Int, UidTrafficBytes>()

    fun sample(now: Long, query: (Long, Long) -> Map<Int, UidTrafficBytes>?): Map<Int, UidTrafficBytes>? {
        val freshStart = (now - hour).coerceAtLeast(0)
        val interrupted = start != null && (now < sampledAt || now - sampledAt > hour)
        val from = if (interrupted) freshStart else start ?: freshStart
        val raw = query(from, now) ?: return null
        val current = if (interrupted) raw.mapValues { (uid, bytes) -> previous[uid] ?: bytes }
            else raw.mapValues { (uid, bytes) ->
                val before = baseline[uid]
                val last = previous[uid]
                if (last == null) bytes else if (before == null) last else
                    UidTrafficBytes(last.rxBytes + (bytes.rxBytes - before.rxBytes).coerceAtLeast(0),
                        last.txBytes + (bytes.txBytes - before.txBytes).coerceAtLeast(0))
            }
        val rebase = interrupted || now - from >= 2 * hour
        // Both observations use the same end time. Do not commit a partial rebase.
        val nextBaseline = if (rebase && !interrupted) query(freshStart, now) ?: return null else raw
        baseline = if (rebase) nextBaseline else baseline + raw
        start = if (rebase) freshStart else from
        sampledAt = now
        previous = nextBaseline.filterKeys { it !in previous } + previous + current
        return current
    }
}
