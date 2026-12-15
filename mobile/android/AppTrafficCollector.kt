package dev.opentunnel.vpn.core

import dev.opentunnel.vpn.data.AppSettings
import dev.opentunnel.vpn.data.AppTrafficEntry
import dev.opentunnel.vpn.data.AppTrafficSummary
import dev.opentunnel.vpn.data.SplitTunnelMode
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext

data class AppMetadata(val packageName: String, val uid: Int, val label: String, val isSystem: Boolean)

/** Demand controls the timer itself. Counter queries, including reset/load, never run on the caller's UI thread. */
class AppTrafficCollector(
    private val statsProvider: TrafficStatsProvider,
    private val dispatcher: CoroutineDispatcher = Dispatchers.IO,
    private val sampleIntervalMs: Long = 5000L,
) {
    private data class Demand(val visible: Boolean = false, val paused: Boolean = false)
    private class Counter(var baseline: Long, var previous: Long = baseline, var rate: Long = 0, var zeroTicks: Int = 0) {
        fun sample(value: Long, elapsed: Long, reset: Boolean, rebaseRate: Boolean): Long {
            if (reset || value < baseline) baseline = value
            if (reset || rebaseRate || value < previous) { previous = value; rate = 0; zeroTicks = 0 }
            val delta = (value - previous).coerceAtLeast(0)
            val raw = (delta.toDouble() * 1000 / elapsed).toLong()
            rate = if (delta == 0L) {
                if (++zeroTicks >= 2) 0 else (rate * 0.35).toLong()
            } else {
                zeroTicks = 0
                if (rate == 0L) raw else (raw * 0.65 + rate * 0.35).toLong()
            }
            previous = value
            return (value - baseline).coerceAtLeast(0)
        }
    }
    private class Tracker(members: List<AppMetadata>, bytes: UidTrafficBytes?, val firstSeen: Long) {
        var label = members.joinToString(" / ") { it.label }
            private set
        var packageNames = members.map { it.packageName }
            private set
        var apps = members
            set(value) {
                if (field == value) return
                field = value
                label = value.joinToString(" / ") { it.label }
                packageNames = value.map { it.packageName }
            }
        val rx = Counter(bytes?.rxBytes ?: 0)
        val tx = Counter(bytes?.txBytes ?: 0)
        var hasBaseline = bytes != null
        var interrupted = false
        var sampledAt = firstSeen
        var lastActive = 0L
    }

    private val scope = CoroutineScope(SupervisorJob() + dispatcher)
    private val mutex = Mutex()
    private val demand = MutableStateFlow(Demand())
    val paused = demand.map { it.paused }.distinctUntilChanged()
    private val _entries = MutableStateFlow<List<AppTrafficEntry>>(emptyList())
    val entries = _entries.asStateFlow()
    private val _summary = MutableStateFlow(AppTrafficSummary())
    val summary = _summary.asStateFlow()
    private val trackers = linkedMapOf<Int, Tracker>()
    private var sessionStart = statsProvider.getElapsedRealtime()
    private var hadPermission = statsProvider.hasPermission()
    private var rebaseRates = false
    @Volatile private var settings = AppSettings()

    init {
        require(sampleIntervalMs > 0)
        scope.launch {
            demand.map { it.visible && !it.paused }.distinctUntilChanged().collectLatest { active ->
                if (active) {
                    mutex.withLock { rebaseRates = true }
                    while (isActive) { tick(); delay(sampleIntervalMs) }
                }
            }
        }
    }

    fun updateSettings(settings: AppSettings) { this.settings = settings }
    fun start() { demand.update { it.copy(visible = true) } }
    fun stop() { demand.update { it.copy(visible = false) } }
    fun pause() { demand.update { it.copy(paused = true) } }
    fun resume() { demand.update { it.copy(paused = false) } }
    fun destroy() { scope.cancel() }

    suspend fun loadApps(packages: List<AppMetadata>) = withContext(dispatcher) {
        mutex.withLock {
            val apps = packages.filter { it.uid > 0 }.distinctBy { it.packageName }
                .sortedBy { it.packageName }.groupBy { it.uid }.filterValues { members -> members.any { !it.isSystem } }
            trackers.keys.retainAll(apps.keys)
            val missing = apps.filter { (uid, members) ->
                trackers[uid]?.apps?.none { old -> members.any { it.packageName == old.packageName } } != false
            }
            if (missing.isNotEmpty()) {
                val bulk = statsProvider.getAllUidStats()
                currentCoroutineContext().ensureActive()
                val now = statsProvider.getElapsedRealtime()
                missing.forEach { (uid, members) -> trackers[uid] = Tracker(members, bulk?.get(uid), now) }
            }
            apps.forEach { (uid, members) -> trackers[uid]?.apps = members }
        }
    }

    suspend fun reset() = withContext(dispatcher) {
        mutex.withLock {
            val bulk = statsProvider.getAllUidStats()
            currentCoroutineContext().ensureActive()
            sessionStart = statsProvider.getElapsedRealtime()
            trackers.replaceAll { uid, old -> Tracker(old.apps, bulk?.get(uid), sessionStart) }
            hadPermission = statsProvider.hasPermission()
            _entries.value = emptyList()
            _summary.value = AppTrafficSummary(sessionStartTime = sessionStart)
        }
    }

    suspend fun tick() = withContext(dispatcher) {
        mutex.withLock {
            if (trackers.isEmpty()) {
                _entries.value = emptyList()
                _summary.value = AppTrafficSummary(sessionStartTime = sessionStart)
                return@withLock
            }
            val permission = statsProvider.hasPermission()
            val reset = permission != hadPermission
            val bulk = statsProvider.getAllUidStats()
            currentCoroutineContext().ensureActive()
            if (bulk == null) {
                rebaseRates = true
                _entries.value = _entries.value.map { it.copy(rxRate = 0, txRate = 0, totalRate = 0, isActive = false) }
                _summary.value = _summary.value.copy(available = false, currentRxRate = 0, currentTxRate = 0, activeAppsCount = 0)
                return@withLock
            }
            val now = statsProvider.getElapsedRealtime()
            val currentSettings = settings
            var rxTotal = 0L
            var txTotal = 0L
            var rxRate = 0L
            var txRate = 0L
            var activeApps = 0
            val snapshot = trackers.values.map { tracker ->
                val app = tracker.apps.first()
                val current = bulk[app.uid]
                val elapsed = (now - tracker.sampledAt).coerceAtLeast(1)
                val initialize = current != null && (!tracker.hasBaseline || reset)
                val rebase = rebaseRates || tracker.interrupted || current == null
                val rx = tracker.rx.sample(current?.rxBytes ?: tracker.rx.previous, elapsed, initialize, rebase)
                val tx = tracker.tx.sample(current?.txBytes ?: tracker.tx.previous, elapsed, initialize, rebase)
                if (current != null) tracker.hasBaseline = true
                tracker.interrupted = current == null
                tracker.sampledAt = now
                val active = tracker.rx.rate > 0 || tracker.tx.rate > 0
                if (active) { tracker.lastActive = now; activeApps++ }
                rxTotal += rx; txTotal += tx
                rxRate += tracker.rx.rate; txRate += tracker.tx.rate
                // Android applies per-app allow/deny lists to UIDs. One selected
                // package selects the whole shared UID in either list mode.
                val routed = !currentSettings.splitTunnelEnabled ||
                    (tracker.packageNames.any { it in currentSettings.selectedPackages } ==
                        (currentSettings.splitTunnelMode == SplitTunnelMode.INCLUDE_SELECTED))
                AppTrafficEntry(packageName = app.packageName, uid = app.uid, label = tracker.label, isSystem = false,
                    packageNames = tracker.packageNames,
                    isVpnRouted = routed, rxBytes = rx, txBytes = tx, totalBytes = rx + tx,
                    rxRate = tracker.rx.rate, txRate = tracker.tx.rate, totalRate = tracker.rx.rate + tracker.tx.rate,
                    trafficSharePercent = 0f, firstSeenTime = tracker.firstSeen, lastActiveTime = tracker.lastActive, isActive = active)
            }
            val total = rxTotal + txTotal
            _entries.value = if (total == 0L) snapshot else snapshot.map {
                it.copy(trafficSharePercent = (it.totalBytes.toDouble() * 100 / total).toFloat().coerceIn(0f, 100f))
            }
            _summary.value = AppTrafficSummary(totalRxBytes = rxTotal, totalTxBytes = txTotal, totalBytes = total,
                currentRxRate = rxRate, currentTxRate = txRate, activeAppsCount = activeApps,
                totalAppsCount = trackers.size, sessionStartTime = sessionStart)
            hadPermission = permission
            rebaseRates = false
        }
    }
}
