package dev.opentunnel.vpn.data

import java.text.Collator

/** Pure filtering/sorting shared by the screen and behavior tests. One row measures one UID. */
fun presentAppTraffic(entries: List<AppTrafficEntry>, sortBy: TrafficSortBy, direction: SortDirection,
                      filter: TrafficFilterMode, query: String): List<AppTrafficEntry> {
    val needle = query.trim()
    val collator = Collator.getInstance()
    val byName = compareBy<AppTrafficEntry, String>(collator) { it.label }
    val value: (AppTrafficEntry) -> Long = when (sortBy) {
        TrafficSortBy.TOTAL_TRAFFIC -> { it -> it.totalBytes }
        TrafficSortBy.DOWNLOAD -> { it -> it.rxBytes }
        TrafficSortBy.UPLOAD -> { it -> it.txBytes }
        TrafficSortBy.DOWNLOAD_SPEED -> { it -> it.rxRate }
        TrafficSortBy.UPLOAD_SPEED -> { it -> it.txRate }
        TrafficSortBy.APP_NAME -> { _ -> 0L }
    }
    var order = if (sortBy == TrafficSortBy.APP_NAME) byName else compareBy(value)
    if (sortBy == TrafficSortBy.DOWNLOAD_SPEED || sortBy == TrafficSortBy.UPLOAD_SPEED)
        order = order.thenBy { it.totalBytes }
    if (direction == SortDirection.DESCENDING) order = order.reversed()
    if (sortBy != TrafficSortBy.APP_NAME) order = order.then(byName)
    return entries.filter { entry ->
        !entry.isSystem && (filter == TrafficFilterMode.ALL || entry.isActive || entry.totalBytes > 0) &&
            (needle.isEmpty() || entry.label.contains(needle, ignoreCase = true) ||
                entry.packageNames.any { it.contains(needle, ignoreCase = true) })
    }.sortedWith(order.thenBy { it.uid })
}
