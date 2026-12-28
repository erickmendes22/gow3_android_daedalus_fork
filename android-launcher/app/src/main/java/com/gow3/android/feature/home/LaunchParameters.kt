package com.gow3.android.feature.home

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import ro.cobrabm.fexdroid.Resolution2018
import com.gow3.android.R
import com.gow3.android.data.LaunchParam
import com.gow3.android.data.LaunchParams
import com.gow3.android.ui.components.LauncherColors

@Composable
internal fun GameFoldersCard(
    gameDir: String?,
    updateDir: String?,
    onChooseGameFolder: () -> Unit,
    onChooseUpdateFolder: () -> Unit,
) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .clip(androidx.compose.foundation.shape.CutCornerShape(14.dp))
            .background(LauncherColors.surface)
            .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = 0.5f)), androidx.compose.foundation.shape.CutCornerShape(14.dp))
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .clip(androidx.compose.foundation.shape.CutCornerShape(7.dp))
                    .clickable(onClick = onChooseGameFolder)
                    .padding(vertical = 14.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(stringResource(R.string.game_folder_label), color = LauncherColors.textMuted, fontSize = 13.sp)
                Text(stringResource(R.string.change_button), color = LauncherColors.gold, fontSize = 11.sp, fontWeight = FontWeight.SemiBold, letterSpacing = 0.3.sp)
            }
            Text(
                gameDir?.let { java.io.File(it).name } ?: stringResource(R.string.game_folder_not_selected),
                color = if (gameDir != null) LauncherColors.textPrimary else LauncherColors.textMuted,
                fontSize = 13.sp,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                softWrap = false,
            )
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .clip(androidx.compose.foundation.shape.CutCornerShape(7.dp))
                    .clickable(onClick = onChooseUpdateFolder)
                    .padding(vertical = 14.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(stringResource(R.string.update_folder_label), color = LauncherColors.textMuted, fontSize = 13.sp)
                Text(stringResource(R.string.change_button), color = LauncherColors.gold, fontSize = 11.sp, fontWeight = FontWeight.SemiBold, letterSpacing = 0.3.sp)
            }
            Text(
                updateDir?.let { java.io.File(it).name } ?: stringResource(R.string.update_folder_not_set),
                color = if (updateDir != null) LauncherColors.textPrimary else LauncherColors.textMuted,
                fontSize = 13.sp,
                fontWeight = FontWeight.SemiBold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                softWrap = false,
            )
            Text(stringResource(R.string.update_folder_description), color = LauncherColors.textMuted, fontSize = 10.sp)
        }
    }
}

@Composable
internal fun LaunchSettings(ini: Map<String, String>, graphics: Boolean, save: (String, String) -> Unit) {
    val context = LocalContext.current
    val groups = LaunchParams.all.filter { param ->
        when (param.key) {
            "render_resolution", "fps_limit" -> graphics
            "show_fps", "android_fullscreen" -> !graphics
            "hud_mode", "overlay_corner", "overlay_scale" -> !graphics && ini["show_fps"] == "1"
            else -> false
        }
    }.groupBy { it.groupRes }
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .clip(androidx.compose.foundation.shape.CutCornerShape(14.dp))
            .background(LauncherColors.surface)
            .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = 0.5f)), androidx.compose.foundation.shape.CutCornerShape(14.dp))
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        groups.forEach { (titleRes, params) ->
            Column(verticalArrangement = Arrangement.spacedBy(9.dp)) {
                Text(context.getString(titleRes), color = LauncherColors.gold, fontFamily = FontFamily.Serif, fontSize = 9.sp, fontWeight = FontWeight.Bold, letterSpacing = 1.sp)
                params.forEach { param ->
                    if (param.key != "render_resolution") ParamRow(param, ini, save)
                    else {
                        val raw = ini[param.key]
                        val output = Resolution2018.output(raw)
                        ParamRow(param, ini) { key, value ->
                            save(key, Resolution2018.encode(value, Resolution2018.quality(raw)))
                        }
                        val presets = Resolution2018.presets(output)
                        if (presets.size > 1) {
                            Text(stringResource(R.string.gsr_title), color = LauncherColors.gold,
                                fontSize = 13.sp, fontWeight = FontWeight.Bold)
                            val modes = listOf("off", "q", "p")
                            presets.forEachIndexed { index, label ->
                                val selected = Resolution2018.quality(raw) == modes[index]
                                com.gow3.android.ui.NordicChoice(stringResource(label), selected, Modifier.fillMaxWidth()) {
                                    save(param.key, Resolution2018.encode(output, modes[index]))
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun ParamRow(param: LaunchParam, values: Map<String, String>, save: (String, String) -> Unit) {
    val context = LocalContext.current
    var showInfo by remember { mutableStateOf(false) }
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 2.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp),
            modifier = Modifier.weight(1f),
        ) {
            Text(context.getString(param.labelRes), color = LauncherColors.textMuted, fontSize = 13.sp)
            if (param.descriptionRes != null) {
                Text(
                    "ⓘ",
                    color = LauncherColors.gold,
                    fontSize = 13.sp,
                    lineHeight = 13.sp,
                    modifier = Modifier
                        .clip(RoundedCornerShape(4.dp))
                        .clickable { showInfo = true }
                        .padding(2.dp),
                )
            }
        }
        if (param.options.size == 2 && param.options[0].value == "0" && param.options[1].value == "1") {
            Switch(
                colors = androidx.compose.material3.SwitchDefaults.colors(
                    checkedThumbColor = LauncherColors.gold, checkedTrackColor = LauncherColors.crimson,
                    uncheckedThumbColor = LauncherColors.textMuted, uncheckedTrackColor = LauncherColors.navSurface),
                checked = LaunchParams.valueOf(values, param) == "1",
                onCheckedChange = { save(param.key, if (it) "1" else "0") },
            )
        } else {
            var expanded by remember { mutableStateOf(false) }
            Box(Modifier.widthIn(max=185.dp)) {
                Text(
                    selectedLabel(context, values, param) + "  ▾",
                    color = LauncherColors.textPrimary,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier
                        .clip(androidx.compose.foundation.shape.CutCornerShape(7.dp))
                        .background(LauncherColors.navSurface)
                        .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = 0.35f)), androidx.compose.foundation.shape.CutCornerShape(7.dp))
                        .clickable { expanded = true }
                        .padding(horizontal = 12.dp, vertical = 8.dp),
                )
                DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false },
                    modifier = Modifier.background(LauncherColors.navSurface)
                        .border(1.dp, LauncherColors.gold.copy(alpha = 0.6f))) {
                    param.options.forEach { option ->
                        DropdownMenuItem(
                            text = { Text(context.getString(option.labelRes),
                                color = if (option == LaunchParams.selectedOption(values, param))
                                    LauncherColors.gold else LauncherColors.textPrimary) },
                            onClick = {
                                expanded = false
                                save(param.key, option.value)
                            },
                        )
                    }
                }
            }
        }
    }
    if (showInfo && param.descriptionRes != null) {
        ParamInfoDialog(
            title = context.getString(param.labelRes),
            message = context.getString(param.descriptionRes),
            onDismiss = { showInfo = false },
        )
    }
}

/** 当前值对应的本地化展示名；未知值回退到原始值。 */
private fun selectedLabel(context: android.content.Context, values: Map<String, String>, param: LaunchParam): String {
    val option = LaunchParams.selectedOption(values, param)
    return option?.let { context.getString(it.labelRes) } ?: LaunchParams.valueOf(values, param)
}

@Composable
private fun ParamInfoDialog(title: String, message: String, onDismiss: () -> Unit) {
    Dialog(onDismissRequest = onDismiss) {
        Column(
            modifier = Modifier
                .widthIn(max = 340.dp)
                .clip(androidx.compose.foundation.shape.CutCornerShape(14.dp))
                .background(LauncherColors.surface)
                .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = 0.5f)), androidx.compose.foundation.shape.CutCornerShape(14.dp))
                .padding(20.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Text(title, color = LauncherColors.gold, fontFamily = FontFamily.Serif, fontSize = 14.sp, fontWeight = FontWeight.Bold, letterSpacing = 0.6.sp)
            Text(message, color = LauncherColors.textMuted, fontSize = 13.sp, lineHeight = 19.sp)
            Text(
                stringResource(R.string.dialog_ok),
                color = LauncherColors.textPrimary,
                fontSize = 12.sp,
                fontWeight = FontWeight.SemiBold,
                letterSpacing = 0.4.sp,
                modifier = Modifier
                    .align(Alignment.End)
                    .clip(androidx.compose.foundation.shape.CutCornerShape(7.dp))
                    .background(LauncherColors.navSurface)
                    .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = 0.45f)), androidx.compose.foundation.shape.CutCornerShape(7.dp))
                    .clickable(onClick = onDismiss)
                    .padding(horizontal = 20.dp, vertical = 10.dp),
            )
        }
    }
}
