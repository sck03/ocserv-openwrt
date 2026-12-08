package dev.opentunnel.vpn.ui.screens

import dev.opentunnel.vpn.core.*
import dev.opentunnel.vpn.data.*
import dev.opentunnel.vpn.ui.theme.ThemeMode
import kotlinx.coroutines.flow.StateFlow

data class ConnectionUiState(
    val status: TunnelStatus,
    val trafficStats: StateFlow<TrafficStats>,
    val speedHistory: StateFlow<SpeedSnapshot>,
)

data class ProfileUiState(
    val profile: VpnProfile,
    val profiles: List<VpnProfile>,
)

data class TrafficMonitorState(
    val appTrafficSummary: AppTrafficSummary = AppTrafficSummary(),
    val appTrafficEntries: List<AppTrafficEntry> = emptyList(),
    val appTrafficPaused: Boolean = false,
    val trafficSortBy: TrafficSortBy = TrafficSortBy.TOTAL_TRAFFIC,
    val trafficSortDirection: SortDirection = SortDirection.DESCENDING,
    val trafficFilterMode: TrafficFilterMode = TrafficFilterMode.ALL,
    val trafficSearchQuery: String = "",
    val hasUsageAccessPermission: Boolean = true,
)

data class ConnectionActions(
    val onToggleConnection: () -> Unit,
    val onStatisticsVisibilityChanged: (Any, Boolean) -> Unit,
)

data class ProfileActions(
    val onSelectProfile: (String) -> Unit,
    val onOpenProfile: () -> Unit,
    val onOpenProfileManagement: () -> Unit,
    val onOpenSplitTunnel: () -> Unit,
    val onOpenSplitNetworks: () -> Unit = {},
)

data class SettingsActions(
    val onThemeMode: (ThemeMode) -> Unit,
    val onAppLanguage: (AppLanguage) -> Unit,
    val onDynamicColor: (Boolean) -> Unit,
    val onBypassLocalNetworks: (Boolean) -> Unit,
    val onConnectOnBoot: (Boolean) -> Unit,
    val onReconnectOnNetworkChange: (Boolean) -> Unit,
    val onShowStatsInNotification: (Boolean) -> Unit,
    val onVerboseLogging: (Boolean) -> Unit,
    val onHapticFeedbackEnabled: (Boolean) -> Unit,
)

data class TrafficMonitorActions(
    val onSortByChange: (TrafficSortBy) -> Unit = {},
    val onToggleSortDirection: () -> Unit = {},
    val onFilterModeChange: (TrafficFilterMode) -> Unit = {},
    val onSearchQueryChange: (String) -> Unit = {},
    val onResetTrafficStats: () -> Unit = {},
    val onPauseTrafficMonitoring: () -> Unit = {},
    val onResumeTrafficMonitoring: () -> Unit = {},
    val onGrantUsageAccess: () -> Unit = {},
    val onRefreshPermission: () -> Unit = {},
    val onTrafficVisibilityChanged: (Boolean) -> Unit,
)
