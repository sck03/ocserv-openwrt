package dev.opentunnel.vpn.ui.screens

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.TrendingDown
import androidx.compose.material.icons.rounded.TrendingUp
import androidx.compose.material3.Button
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import dev.opentunnel.vpn.data.AppLanguage
import dev.opentunnel.vpn.data.SortDirection
import dev.opentunnel.vpn.data.TrafficSortBy
import dev.opentunnel.vpn.util.HapticHelper
import dev.opentunnel.vpn.util.Strings

@Composable
internal fun SortControlsBar(
    sortBy: TrafficSortBy,
    sortDirection: SortDirection,
    lang: AppLanguage,
    hapticEnabled: Boolean,
    onSortByChange: (TrafficSortBy) -> Unit,
    onToggleSortDirection: () -> Unit,
) {
    val context = LocalContext.current

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(top = 4.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        LazyRow(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.weight(1f),
        ) {
            items(TrafficSortBy.entries) { option ->
                val isSelected = sortBy == option
                val label = when (option) {
                    TrafficSortBy.TOTAL_TRAFFIC -> Strings.trafficSortTotal(lang)
                    TrafficSortBy.DOWNLOAD -> Strings.trafficSortDownload(lang)
                    TrafficSortBy.UPLOAD -> Strings.trafficSortUpload(lang)
                    TrafficSortBy.DOWNLOAD_SPEED -> "↓ ${Strings.trafficSortDownloadSpeed(lang)}"
                    TrafficSortBy.UPLOAD_SPEED -> "↑ ${Strings.trafficSortUploadSpeed(lang)}"
                    TrafficSortBy.APP_NAME -> Strings.trafficSortName(lang)
                }

                Surface(
                    shape = RoundedCornerShape(10.dp),
                    color = if (isSelected) MaterialTheme.colorScheme.secondaryContainer else MaterialTheme.colorScheme.surfaceContainer,
                    border = BorderStroke(
                        1.dp,
                        if (isSelected) MaterialTheme.colorScheme.secondary.copy(alpha = 0.5f) else MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.3f),
                    ),
                    modifier = Modifier
                        .clip(RoundedCornerShape(10.dp))
                        .clickable {
                            if (hapticEnabled) HapticHelper.performClick(context, true)
                            onSortByChange(option)
                        },
                ) {
                    Text(
                        text = label,
                        style = MaterialTheme.typography.labelSmall.copy(
                            fontWeight = if (isSelected) FontWeight.Bold else FontWeight.Normal,
                            color = if (isSelected) MaterialTheme.colorScheme.onSecondaryContainer else MaterialTheme.colorScheme.onSurfaceVariant,
                        ),
                        modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
                    )
                }
            }
        }

        Spacer(Modifier.width(8.dp))

        // Direction Toggle Button
        Surface(
            shape = RoundedCornerShape(10.dp),
            color = MaterialTheme.colorScheme.surfaceContainerHigh,
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.35f)),
            modifier = Modifier
                .clip(RoundedCornerShape(10.dp))
                .clickable {
                    if (hapticEnabled) HapticHelper.performClick(context, true)
                    onToggleSortDirection()
                },
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(4.dp),
                modifier = Modifier.padding(horizontal = 8.dp, vertical = 5.dp),
            ) {
                Icon(
                    imageVector = if (sortDirection == SortDirection.DESCENDING) Icons.Rounded.TrendingDown else Icons.Rounded.TrendingUp,
                    contentDescription = if (sortDirection == SortDirection.DESCENDING) Strings.trafficSortOrderDesc(lang) else Strings.trafficSortOrderAsc(lang),
                    tint = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.size(16.dp),
                )
                Text(
                    text = if (sortDirection == SortDirection.DESCENDING) Strings.trafficSortOrderDesc(lang) else Strings.trafficSortOrderAsc(lang),
                    style = MaterialTheme.typography.labelSmall.copy(fontWeight = FontWeight.Medium),
                    color = MaterialTheme.colorScheme.onSurface,
                )
            }
        }
    }
}
