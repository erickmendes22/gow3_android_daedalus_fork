package com.gow3.android.ui.components

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.gow3.android.R

private data class PerformanceOption(val key: String, val label: Int, val description: Int)
private val performanceOptions = listOf(
    PerformanceOption("patch_msaa_1x", R.string.param_ub2_msaa, R.string.param_desc_ub2_msaa),
    PerformanceOption("ub2_effect_vrs", R.string.param_ub2_effect_vrs, R.string.param_desc_ub2_effect_vrs),
    PerformanceOption("ub2_texture_lod", R.string.param_ub2_texture_lod, R.string.param_desc_ub2_texture_lod),
)

/** Used by both ACTIVE launcher routes, not the retired LaunchParameters screen. */
@Composable
internal fun Ub2PerformanceOptions(
    ini: Map<String, String>,
    enabled: Boolean,
    onToggle: (String, String) -> Unit,
) {
    Column(verticalArrangement = Arrangement.spacedBy(8.dp),
        modifier = Modifier.fillMaxWidth().testTag("ub2_performance_options")) {
        Text(stringResource(R.string.ub2_performance_note),
            color = LauncherColors.textMuted, fontSize = 12.sp)
        for (option in performanceOptions) {
            Row(Modifier.fillMaxWidth().padding(vertical = 4.dp),
                verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f).padding(end = 12.dp)) {
                    Text(stringResource(option.label), color = LauncherColors.textPrimary,
                        fontWeight = FontWeight.SemiBold, fontSize = 14.sp)
                    Text(stringResource(option.description), color = LauncherColors.textMuted,
                        fontSize = 12.sp)
                }
                Switch(checked = ini[option.key] == "1", enabled = enabled,
                    modifier = Modifier.testTag(option.key),
                    onCheckedChange = { checked -> onToggle(option.key, if (checked) "1" else "0") })
            }
        }
    }
}
