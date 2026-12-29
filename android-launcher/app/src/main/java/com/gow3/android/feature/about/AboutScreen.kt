package com.gow3.android.feature.about

import android.widget.Toast
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.size
import androidx.compose.ui.res.painterResource
import com.gow3.android.ui.components.ActionButton
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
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
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.gow3.android.R
import com.gow3.android.data.LanguageManager
import com.gow3.android.data.SaveArchive
import com.gow3.android.data.SaveManager
import com.gow3.android.data.SaveResult
import com.gow3.android.ui.components.LauncherColors
import com.gow3.android.ui.components.ScreenColumn

@Composable
internal fun AboutScreen() {
    val context = LocalContext.current
    ScreenColumn {
        val version = context.packageManager.getPackageInfo(context.packageName, 0).versionName.orEmpty()
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(16.dp)) {
            Image(painterResource(R.drawable.gow2018_cover), null,
                Modifier.size(92.dp).clip(RoundedCornerShape(10.dp)))
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(5.dp)) {
                Text("DAEDALUS", color = LauncherColors.gold, fontSize = 11.sp, letterSpacing = 2.sp)
                Text(stringResource(R.string.about_title), color = LauncherColors.textPrimary,
                    fontFamily = FontFamily.Serif, fontSize = 21.sp, fontWeight = FontWeight.Bold)
                Text(stringResource(R.string.about_version_fmt, version), color = LauncherColors.gold,
                    fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
            }
        }
        Text(stringResource(R.string.about_description), color = LauncherColors.textPrimary, fontSize = 14.sp, lineHeight = 21.sp)
        Text(stringResource(R.string.nordic_credit), color = LauncherColors.gold, fontSize = 12.sp)
        Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(LauncherColors.surface)
            .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = .55f)), RoundedCornerShape(14.dp))
            .padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(stringResource(R.string.support_title), color = LauncherColors.gold, fontFamily = FontFamily.Serif,
                fontSize = 18.sp, fontWeight = FontWeight.Bold)
            Text(stringResource(R.string.support_note), color = LauncherColors.textPrimary, fontSize = 13.sp, lineHeight = 19.sp)
            ActionButton(stringResource(R.string.donate_label), true, onClick = { openDonation(context) })
        }
        GitHubCard()
        Text(stringResource(R.string.credits_label), color = LauncherColors.gold, fontFamily = FontFamily.Serif,
            fontSize = 18.sp, fontWeight = FontWeight.Bold)
        Text("zFitness · shadPS4 · Mesa Turnip · StevenMXZ", color = LauncherColors.textPrimary,
            fontSize = 13.sp, lineHeight = 19.sp)
        ContactCard()
    }
}

@Composable
internal fun SaveActions(saves: SaveManager) {
    val context = LocalContext.current
    var hasSaves by remember { mutableStateOf(SaveArchive.hasSaves(saves.savedataDir())) }
    fun refresh() { hasSaves = SaveArchive.hasSaves(saves.savedataDir()) }
    val owner=LocalLifecycleOwner.current
    DisposableEffect(owner,saves) {
        val observer=LifecycleEventObserver { _, event -> if (event==Lifecycle.Event.ON_RESUME) refresh() }
        owner.lifecycle.addObserver(observer)
        onDispose { owner.lifecycle.removeObserver(observer) }
    }
    fun toast(message: String) { Toast.makeText(context,message,Toast.LENGTH_SHORT).show() }
    Column {
        SaveCard(
            hasSaves = hasSaves,
            onExport = {
                saves.launchExport { result ->
                    when (result) {
                        is SaveResult.Success -> toast(result.message)
                        SaveResult.Cancelled -> Unit
                        is SaveResult.Failed -> toast(result.message)
                    }
                }
            },
            onImport = {
                saves.launchImport { result ->
                    when (result) {
                        is SaveResult.Success -> {
                            refresh()
                            toast(result.message)
                        }
                        SaveResult.Cancelled -> Unit
                        is SaveResult.Failed -> toast(result.message)
                    }
                }
            },
        )

    }
}

/** 语言 / Language 设置：跟随系统 / 简体中文 / English，切换后由调用方持久化并重建。 */
@Composable
internal fun LanguageSetting(onChange: (String) -> Unit) {
    val context = LocalContext.current
    val current = LanguageManager.read(context)
    val options = listOf(
        R.string.language_follow_system to LanguageManager.FOLLOW_SYSTEM,
        R.string.language_es to LanguageManager.ES,
        R.string.language_zh to LanguageManager.ZH,
        R.string.language_en to LanguageManager.EN,
        R.string.language_pt to LanguageManager.PT,
    )
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .background(LauncherColors.surface)
            .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = 0.4f)), RoundedCornerShape(12.dp))
            .padding(horizontal = 16.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text(stringResource(R.string.language_setting), color = LauncherColors.textPrimary, fontSize = 14.sp, fontWeight = FontWeight.Medium)
        Column(
            modifier = Modifier.fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            options.forEach { (labelRes, value) ->
                val selected = current == value
                Text(
                    stringResource(labelRes),
                    color = if (selected) LauncherColors.textPrimary else LauncherColors.textMuted,
                    fontSize = 12.sp,
                    fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
                    textAlign = TextAlign.Center,
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(8.dp))
                        .background(if (selected) LauncherColors.crimson else LauncherColors.navSurface)
                        .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = 0.45f)), RoundedCornerShape(8.dp))
                        .clickable { onChange(value) }
                        .padding(vertical = 10.dp, horizontal = 8.dp),
                )
            }
        }
    }
}
