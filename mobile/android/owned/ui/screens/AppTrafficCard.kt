package dev.opentunnel.vpn.ui.screens

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Android
import androidx.compose.material.icons.rounded.ArrowDownward
import androidx.compose.material.icons.rounded.ArrowUpward
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.opentunnel.vpn.data.AppLanguage
import dev.opentunnel.vpn.data.AppTrafficEntry
import dev.opentunnel.vpn.data.InstalledApps
import dev.opentunnel.vpn.ui.theme.MonoNumberStyle
import dev.opentunnel.vpn.util.Formatters
import dev.opentunnel.vpn.util.Strings
import java.util.Locale

@Composable
internal fun AppTrafficCard(
    entry: AppTrafficEntry,
    lang: AppLanguage,
    modifier: Modifier = Modifier,
) {
    val context = LocalContext.current
    val scheme = MaterialTheme.colorScheme

    val icon by produceState<ImageBitmap?>(null, entry.packageName) {
        value = InstalledApps.icon(context, entry.packageName)
    }

    Surface(
        shape = RoundedCornerShape(18.dp),
        color = if (entry.isActive) {
            scheme.surfaceContainer.copy(alpha = 0.64f)
        } else {
            scheme.surfaceContainerLow.copy(alpha = 0.54f)
        },
        border = BorderStroke(
            1.dp,
            if (entry.isActive) {
                scheme.primary.copy(alpha = 0.24f)
            } else {
                scheme.outlineVariant.copy(alpha = 0.15f)
            },
        ),
        tonalElevation = 0.dp,
        modifier = modifier.fillMaxWidth(),
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(14.dp),
        ) {
            // Top Line: Icon + App Name + Package + Split Badge + Total Data
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                // App Icon
                Box(
                    modifier = Modifier
                        .size(44.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(scheme.surfaceContainerHighest),
                    contentAlignment = Alignment.Center,
                ) {
                    val bitmap = icon
                    if (bitmap != null) {
                        Image(
                            bitmap = bitmap,
                            contentDescription = null,
                            modifier = Modifier.size(32.dp),
                        )
                    } else {
                        Icon(
                            imageVector = Icons.Rounded.Android,
                            contentDescription = null,
                            tint = scheme.onSurfaceVariant,
                            modifier = Modifier.size(24.dp),
                        )
                    }
                }

                Spacer(Modifier.width(12.dp))

                // App Name & Package
                Column(
                    modifier = Modifier.weight(1f),
                ) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                    ) {
                        Text(
                            text = entry.label,
                            style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.Bold),
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f, fill = false),
                        )

                        if (entry.isActive) {
                            Box(
                                modifier = Modifier
                                    .size(7.dp)
                                    .clip(CircleShape)
                                    .background(scheme.primary)
                            )
                        }
                    }

                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                    ) {
                        Text(
                            text = if (entry.packageNames.size > 1) Strings.trafficSharedUid(lang, entry.packageNames.size) else entry.packageName,
                            style = MaterialTheme.typography.labelSmall,
                            color = scheme.onSurfaceVariant.copy(alpha = 0.8f),
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f, fill = false),
                        )

                        // Split Tunnel Routing Tag
                        Surface(
                            shape = RoundedCornerShape(4.dp),
                            color = if (entry.isVpnRouted) scheme.primaryContainer.copy(alpha = 0.6f) else scheme.surfaceContainerHighest,
                        ) {
                            Text(
                                text = if (entry.isVpnRouted) Strings.trafficVpnRouted(lang) else Strings.trafficBypassed(lang),
                                style = MaterialTheme.typography.labelSmall.copy(fontSize = 9.sp, fontWeight = FontWeight.SemiBold),
                                color = if (entry.isVpnRouted) scheme.onPrimaryContainer else scheme.onSurfaceVariant,
                                modifier = Modifier.padding(horizontal = 4.dp, vertical = 2.dp),
                            )
                        }
                    }
                }

                Spacer(Modifier.width(8.dp))

                // Total Data Amount
                Column(
                    horizontalAlignment = Alignment.End,
                ) {
                    Text(
                        text = Formatters.bytes(entry.totalBytes),
                        style = MonoNumberStyle.copy(
                            fontSize = 15.sp,
                            fontWeight = FontWeight.Bold,
                            color = if (entry.totalBytes > 0) scheme.primary else scheme.onSurfaceVariant,
                        ),
                    )
                    Text(
                        text = String.format(Locale.US, "%.1f%%", entry.trafficSharePercent),
                        style = MonoNumberStyle.copy(
                            fontSize = 11.sp,
                            color = scheme.onSurfaceVariant.copy(alpha = 0.8f),
                        ),
                    )
                }
            }

            Spacer(Modifier.height(10.dp))

            // Linear Progress Bar for Traffic Share
            LinearProgressIndicator(
                progress = { (entry.trafficSharePercent / 100f).coerceIn(0f, 1f) },
                strokeCap = StrokeCap.Round,
                color = scheme.primary,
                trackColor = scheme.surfaceContainerHighest,
                modifier = Modifier
                    .fillMaxWidth()
                    .height(5.dp)
                    .clip(RoundedCornerShape(3.dp)),
            )

            Spacer(Modifier.height(10.dp))

            // Bottom Metrics: Downloaded vs Uploaded & Live Rates
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(10.dp))
                    .background(scheme.surfaceContainerLowest.copy(alpha = 0.45f))
                    .padding(horizontal = 10.dp, vertical = 6.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                // Download Metric
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    Icon(
                        imageVector = Icons.Rounded.ArrowDownward,
                        contentDescription = null,
                        tint = scheme.primary,
                        modifier = Modifier.size(13.dp),
                    )
                    Text(
                        text = Formatters.bytes(entry.rxBytes),
                        style = MonoNumberStyle.copy(fontSize = 12.sp, fontWeight = FontWeight.Medium),
                        color = scheme.onSurface,
                    )
                    if (entry.rxRate > 0) {
                        Text(
                            text = "(${Formatters.rate(entry.rxRate)})",
                            style = MonoNumberStyle.copy(fontSize = 11.sp, fontWeight = FontWeight.Bold),
                            color = scheme.primary,
                        )
                    }
                }

                // Upload Metric
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    Icon(
                        imageVector = Icons.Rounded.ArrowUpward,
                        contentDescription = null,
                        tint = scheme.tertiary,
                        modifier = Modifier.size(13.dp),
                    )
                    Text(
                        text = Formatters.bytes(entry.txBytes),
                        style = MonoNumberStyle.copy(fontSize = 12.sp, fontWeight = FontWeight.Medium),
                        color = scheme.onSurface,
                    )
                    if (entry.txRate > 0) {
                        Text(
                            text = "(${Formatters.rate(entry.txRate)})",
                            style = MonoNumberStyle.copy(fontSize = 11.sp, fontWeight = FontWeight.Bold),
                            color = scheme.tertiary,
                        )
                    }
                }
            }
        }
    }
}
