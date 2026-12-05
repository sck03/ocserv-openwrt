package dev.opentunnel.vpn.ui.screens

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.ArrowBack
import androidx.compose.material.icons.rounded.Clear
import androidx.compose.material.icons.rounded.DataUsage
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.RestartAlt
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Card
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import dev.opentunnel.vpn.core.TrafficStats
import dev.opentunnel.vpn.data.AppLanguage
import dev.opentunnel.vpn.data.AppTrafficEntry
import dev.opentunnel.vpn.data.AppTrafficSummary
import dev.opentunnel.vpn.data.SortDirection
import dev.opentunnel.vpn.data.TrafficFilterMode
import dev.opentunnel.vpn.data.TrafficSortBy
import dev.opentunnel.vpn.util.HapticHelper
import dev.opentunnel.vpn.util.RememberLazyListHaptic
import dev.opentunnel.vpn.util.Strings

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AppTrafficMonitorScreen(
    vpnStats: TrafficStats = TrafficStats(),
    summary: AppTrafficSummary,
    entries: List<AppTrafficEntry>,
    isPaused: Boolean,
    sortBy: TrafficSortBy,
    sortDirection: SortDirection,
    filterMode: TrafficFilterMode,
    searchQuery: String,
    appLanguage: AppLanguage,
    hapticEnabled: Boolean,
    hasUsageAccessPermission: Boolean = true,
    onSortByChange: (TrafficSortBy) -> Unit,
    onToggleSortDirection: () -> Unit,
    onFilterModeChange: (TrafficFilterMode) -> Unit,
    onSearchQueryChange: (String) -> Unit,
    onResetStats: () -> Unit,
    onPauseMonitoring: () -> Unit,
    onResumeMonitoring: () -> Unit,
    onGrantUsageAccess: () -> Unit = {},
    onRefreshPermission: () -> Unit = {},
    onBack: () -> Unit,
) {
    val context = LocalContext.current
    val isRtl = Strings.isRtl(appLanguage)
    val listState = rememberLazyListState()
    RememberLazyListHaptic(listState, hapticEnabled)

    // Reset scroll position to top whenever sorting or filtering changes
    LaunchedEffect(sortBy, sortDirection, filterMode) {
        listState.scrollToItem(0)
    }

    val lifecycleOwner = LocalLifecycleOwner.current
    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_RESUME) {
                onRefreshPermission()
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
        }
    }

    var showResetDialog by remember { mutableStateOf(false) }

    Scaffold(
        containerColor = Color.Transparent,
        topBar = {
            TopAppBar(
                title = {
                    Column {
                        Text(
                            text = Strings.trafficMonitorTitle(appLanguage),
                            style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold),
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                        Text(
                            text = if (summary.activeAppsCount > 0) {
                                Strings.trafficActiveApps(appLanguage, summary.activeAppsCount)
                            } else {
                                Strings.trafficTotalApps(appLanguage, summary.totalAppsCount)
                            },
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                },
                navigationIcon = {
                    IconButton(onClick = {
                        if (hapticEnabled) HapticHelper.performClick(context, true)
                        onBack()
                    }) {
                        Icon(
                            imageVector = Icons.Rounded.ArrowBack,
                            contentDescription = Strings.cancel(appLanguage),
                        )
                    }
                },
                actions = {
                    IconButton(
                        onClick = {
                            if (hapticEnabled) HapticHelper.performClick(context, true)
                            if (isPaused) {
                                onResumeMonitoring()
                            } else {
                                onPauseMonitoring()
                            }
                        }
                    ) {
                        Icon(
                            imageVector = if (isPaused) Icons.Rounded.PlayArrow else Icons.Rounded.Pause,
                            contentDescription = if (isPaused) Strings.trafficResume(appLanguage) else Strings.trafficPause(appLanguage),
                            tint = if (isPaused) MaterialTheme.colorScheme.tertiary else MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }

                    IconButton(
                        onClick = {
                            if (hapticEnabled) HapticHelper.performClick(context, true)
                            showResetDialog = true
                        }
                    ) {
                        Icon(
                            imageVector = Icons.Rounded.RestartAlt,
                            contentDescription = Strings.trafficResetStats(appLanguage),
                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                },
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = Color.Transparent,
                ),
            )
        },
    ) { paddingValues ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(paddingValues),
        ) {
            if (!hasUsageAccessPermission) {
                UsageAccessPermissionBanner(
                    lang = appLanguage,
                    onGrantPermission = {
                        if (hapticEnabled) HapticHelper.performClick(context, true)
                        onGrantUsageAccess()
                    },
                    modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp),
                )
            }
            if (hasUsageAccessPermission && !summary.available) {
                Text("统计暂不可用，已保留累计流量。 / Counters unavailable; totals retained.",
                    color = MaterialTheme.colorScheme.error,
                    modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp))
            }

            // ── Overall Summary Card ─────────────────────────────────────────
            SummaryHeaderCard(
                vpnStats = vpnStats,
                lang = appLanguage,
                isPaused = isPaused,
                modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp),
            )

            // ── Search & Filter Row ──────────────────────────────────────────
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 16.dp, vertical = 6.dp),
            ) {
                OutlinedTextField(
                    value = searchQuery,
                    onValueChange = onSearchQueryChange,
                    placeholder = {
                        Text(
                            text = Strings.trafficSearchPlaceholder(appLanguage),
                            style = MaterialTheme.typography.bodyMedium,
                        )
                    },
                    leadingIcon = {
                        Icon(
                            imageVector = Icons.Rounded.Search,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    },
                    trailingIcon = {
                        if (searchQuery.isNotEmpty()) {
                            IconButton(onClick = { onSearchQueryChange("") }) {
                                Icon(
                                    imageVector = Icons.Rounded.Clear,
                                    contentDescription = null,
                                )
                            }
                        }
                    },
                    singleLine = true,
                    shape = MaterialTheme.shapes.large,
                    modifier = Modifier.fillMaxWidth(),
                )

                Spacer(Modifier.height(8.dp))

                // Filter Chips
                LazyRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    items(TrafficFilterMode.entries) { mode ->
                        val isSelected = filterMode == mode
                        val label = when (mode) {
                            TrafficFilterMode.ALL -> Strings.trafficFilterAll(appLanguage)
                            TrafficFilterMode.ACTIVE_ONLY -> Strings.trafficFilterActive(appLanguage)
                        }
                        FilterChip(
                            selected = isSelected,
                            onClick = {
                                if (hapticEnabled) HapticHelper.performClick(context, true)
                                onFilterModeChange(mode)
                            },
                            label = { Text(label, style = MaterialTheme.typography.labelMedium) },
                            shape = MaterialTheme.shapes.medium,
                            colors = FilterChipDefaults.filterChipColors(
                                selectedContainerColor = MaterialTheme.colorScheme.primaryContainer,
                                selectedLabelColor = MaterialTheme.colorScheme.onPrimaryContainer,
                            ),
                        )
                    }
                }

                Spacer(Modifier.height(4.dp))

                Text(Strings.trafficScope(appLanguage), style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant)

                // Sort Dimension & Direction Bar
                SortControlsBar(
                    sortBy = sortBy,
                    sortDirection = sortDirection,
                    lang = appLanguage,
                    hapticEnabled = hapticEnabled,
                    onSortByChange = onSortByChange,
                    onToggleSortDirection = onToggleSortDirection,
                )
            }

            // ── Applications Traffic List ────────────────────────────────────
            if (entries.isEmpty()) {
                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(32.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Column(
                        horizontalAlignment = Alignment.CenterHorizontally,
                        verticalArrangement = Arrangement.spacedBy(12.dp),
                    ) {
                        Surface(
                            shape = CircleShape,
                            color = MaterialTheme.colorScheme.surfaceContainerHigh,
                            modifier = Modifier.size(64.dp),
                        ) {
                            Box(contentAlignment = Alignment.Center) {
                                Icon(
                                    imageVector = Icons.Rounded.DataUsage,
                                    contentDescription = null,
                                    tint = MaterialTheme.colorScheme.primary,
                                    modifier = Modifier.size(32.dp),
                                )
                            }
                        }
                        Text(
                            text = if (searchQuery.isNotEmpty()) {
                                Strings.trafficEmptyNoMatches(appLanguage, searchQuery)
                            } else {
                                Strings.trafficEmptyNoData(appLanguage)
                            },
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            textAlign = TextAlign.Center,
                        )
                    }
                }
            } else {
                LazyColumn(
                    state = listState,
                    contentPadding = PaddingValues(start = 12.dp, end = 12.dp, top = 4.dp, bottom = 100.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxSize(),
                ) {
                    items(
                        items = entries,
                        key = { it.uid },
                    ) { entry ->
                        AppTrafficCard(
                            entry = entry,
                            lang = appLanguage,
                            modifier = Modifier.fillMaxWidth(),
                        )
                    }
                }
            }
        }
    }

    // ── Reset Confirmation Dialog ────────────────────────────────────────────
    if (showResetDialog) {
        AlertDialog(
            onDismissRequest = { showResetDialog = false },
            title = {
                Text(
                    text = Strings.trafficResetConfirmTitle(appLanguage),
                    style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold),
                )
            },
            text = {
                Text(
                    text = Strings.trafficResetConfirmBody(appLanguage),
                    style = MaterialTheme.typography.bodyMedium,
                )
            },
            confirmButton = {
                TextButton(
                    onClick = {
                        if (hapticEnabled) HapticHelper.performClick(context, true)
                        showResetDialog = false
                        onResetStats()
                    }
                ) {
                    Text(
                        text = Strings.trafficResetStats(appLanguage),
                        color = MaterialTheme.colorScheme.error,
                        fontWeight = FontWeight.Bold,
                    )
                }
            },
            dismissButton = {
                TextButton(
                    onClick = { showResetDialog = false }
                ) {
                    Text(text = Strings.cancel(appLanguage))
                }
            },
        )
    }
}
