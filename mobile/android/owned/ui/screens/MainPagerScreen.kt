package dev.opentunnel.vpn.ui.screens

import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.runtime.Composable
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.lifecycle.compose.LifecycleStartEffect
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.opentunnel.vpn.core.LogLine
import dev.opentunnel.vpn.core.TrafficStats
import dev.opentunnel.vpn.core.TunnelStatus
import dev.opentunnel.vpn.core.SpeedSnapshot
import dev.opentunnel.vpn.data.*
import dev.opentunnel.vpn.ui.components.OpenTunnelWorld
import dev.opentunnel.vpn.ui.theme.ThemeMode
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.launch

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun MainPagerScreen(
    connection: ConnectionUiState,
    profileState: ProfileUiState,
    traffic: TrafficMonitorState,
    connectionActions: ConnectionActions,
    profileActions: ProfileActions,
    settingsActions: SettingsActions,
    trafficActions: TrafficMonitorActions,
    logs: Flow<List<LogLine>>,
    settings: AppSettings,
    onClearLogs: () -> Unit,
) {
    // 4 Pages: 0: Home, 1: Traffic Monitor, 2: Logs, 3: Settings
    val pagerState = rememberPagerState(initialPage = 0, pageCount = { 4 })
    val statisticsPage = pagerState.settledPage in 0..1
    val statisticsOwner = remember { Any() }
    LifecycleStartEffect(statisticsPage) {
        connectionActions.onStatisticsVisibilityChanged(statisticsOwner, statisticsPage)
        onStopOrDispose { connectionActions.onStatisticsVisibilityChanged(statisticsOwner, false) }
    }
    val stats = if (statisticsPage) connection.trafficStats.collectAsStateWithLifecycle().value else TrafficStats()
    val history = if (pagerState.settledPage == 0) connection.speedHistory.collectAsStateWithLifecycle().value else SpeedSnapshot()
    val currentHistory = if (history.session == connection.status.connectedAtElapsed) history else SpeedSnapshot()
    val trafficPage = pagerState.settledPage == 1
    LifecycleStartEffect(trafficPage) {
        trafficActions.onTrafficVisibilityChanged(trafficPage)
        onStopOrDispose { trafficActions.onTrafficVisibilityChanged(false) }
    }
    val homeScrollState = rememberScrollState()
    val scope = rememberCoroutineScope()

    OpenTunnelWorld(
        pagerState = pagerState,
        stage = connection.status.stage,
        lang = settings.appLanguage,
        homeScrollProvider = { homeScrollState.value.toFloat() },
        onNavigateToPage = { index ->
            scope.launch { pagerState.animateScrollToPage(index) }
        },
    ) {
        HorizontalPager(
            state = pagerState,
            modifier = Modifier.fillMaxSize(),
        ) { page ->
            when (page) {
                0 -> HomeScreen(
                    status = connection.status,
                    stats = stats,
                    profile = profileState.profile,
                    profiles = profileState.profiles,
                    settings = settings,
                    rxHistoryList = currentHistory.rx,
                    txHistoryList = currentHistory.tx,
                    scrollState = homeScrollState,
                    onToggleConnection = connectionActions.onToggleConnection,
                    onSelectProfile = profileActions.onSelectProfile,
                    onOpenProfile = profileActions.onOpenProfile,
                    onOpenProfileManagement = profileActions.onOpenProfileManagement,
                    onOpenSplitTunnel = profileActions.onOpenSplitTunnel,
                    onOpenSplitNetworks = profileActions.onOpenSplitNetworks,
                    onOpenTrafficMonitor = {
                        scope.launch { pagerState.animateScrollToPage(1) }
                    },
                    onOpenLogs = {
                        scope.launch { pagerState.animateScrollToPage(2) }
                    },
                    onOpenSettings = {
                        scope.launch { pagerState.animateScrollToPage(3) }
                    },
                )
                1 -> AppTrafficMonitorScreen(
                    vpnStats = stats,
                    summary = if (trafficPage) traffic.appTrafficSummary.collectAsStateWithLifecycle().value
                        else traffic.appTrafficSummary.value,
                    entries = if (trafficPage) traffic.appTrafficEntries.collectAsStateWithLifecycle().value
                        else traffic.appTrafficEntries.value,
                    isPaused = traffic.appTrafficPaused,
                    sortBy = traffic.trafficSortBy,
                    sortDirection = traffic.trafficSortDirection,
                    filterMode = traffic.trafficFilterMode,
                    searchQuery = traffic.trafficSearchQuery,
                    appLanguage = settings.appLanguage,
                    hapticEnabled = settings.hapticFeedbackEnabled,
                    hasUsageAccessPermission = traffic.hasUsageAccessPermission,
                    onSortByChange = trafficActions.onSortByChange,
                    onToggleSortDirection = trafficActions.onToggleSortDirection,
                    onFilterModeChange = trafficActions.onFilterModeChange,
                    onSearchQueryChange = trafficActions.onSearchQueryChange,
                    onResetStats = trafficActions.onResetTrafficStats,
                    onPauseMonitoring = trafficActions.onPauseTrafficMonitoring,
                    onResumeMonitoring = trafficActions.onResumeTrafficMonitoring,
                    onGrantUsageAccess = trafficActions.onGrantUsageAccess,
                    onRefreshPermission = trafficActions.onRefreshPermission,
                    onBack = {
                        scope.launch { pagerState.animateScrollToPage(0) }
                    },
                )
                2 -> LogScreen(
                    logs = if (pagerState.settledPage == 2) logs.collectAsStateWithLifecycle(emptyList()).value else emptyList(),
                    appLanguage = settings.appLanguage,
                    hapticFeedbackEnabled = settings.hapticFeedbackEnabled,
                    onClear = onClearLogs,
                    onBack = {
                        scope.launch { pagerState.animateScrollToPage(0) }
                    },
                )
                3 -> SettingsScreen(
                    settings = settings,
                    onThemeMode = settingsActions.onThemeMode,
                    onAppLanguage = settingsActions.onAppLanguage,
                    onDynamicColor = settingsActions.onDynamicColor,
                    onBypassLocalNetworks = settingsActions.onBypassLocalNetworks,
                    onConnectOnBoot = settingsActions.onConnectOnBoot,
                    onReconnectOnNetworkChange = settingsActions.onReconnectOnNetworkChange,
                    onShowStatsInNotification = settingsActions.onShowStatsInNotification,
                    onVerboseLogging = settingsActions.onVerboseLogging,
                    onHapticFeedbackEnabled = settingsActions.onHapticFeedbackEnabled,
                    onOpenSplitNetworks = profileActions.onOpenSplitNetworks,
                    onBack = {
                        scope.launch { pagerState.animateScrollToPage(0) }
                    },
                )
            }
        }
    }
}
