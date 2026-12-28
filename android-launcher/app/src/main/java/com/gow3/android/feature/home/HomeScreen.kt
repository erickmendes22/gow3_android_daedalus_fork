package com.gow3.android.feature.home

import android.content.Context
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
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.gow3.android.R
import com.gow3.android.ui.components.LauncherColors
import com.gow3.android.ui.components.ScreenColumn
import java.io.File

@Composable
internal fun HomeScreen(
    onStartGame: () -> Unit,
    onChooseGameFolder: () -> Unit,
    onChooseUpdateFolder: () -> Unit,
    onInstallBasePkg: () -> Unit,
    onInstallUpdatePkg: () -> Unit,
    pkgInstallBusy: Boolean,
    pkgInstallMessage: String?,
    pkgGeneration: Int,
    logs: com.gow3.android.data.LogManager,
    saves: com.gow3.android.data.SaveManager,
) {
    val context = LocalContext.current
    val pt = context.resources.configuration.locales[0].language == "pt"

    var canLoad by remember { mutableStateOf(ro.cobrabm.fexdroid.GameActivity.canLoadFromLauncher()) }
    androidx.compose.runtime.LaunchedEffect(canLoad) {
        while (canLoad) {
            kotlinx.coroutines.delay(1000)
            canLoad = ro.cobrabm.fexdroid.GameActivity.canLoadFromLauncher()
        }
    }
    var gameDir by remember(pkgGeneration) { mutableStateOf(currentGameDir(context)) }
    var updateDir by remember(pkgGeneration) { mutableStateOf(currentUpdateDir(context)) }

    val lifecycleOwner = LocalLifecycleOwner.current
    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_RESUME) {
                canLoad = ro.cobrabm.fexdroid.GameActivity.canLoadFromLauncher()
                gameDir = currentGameDir(context)
                updateDir = currentUpdateDir(context)
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }

    ScreenColumn(horizontalAlignment = Alignment.CenterHorizontally) {
        val version = context.packageManager.getPackageInfo(context.packageName, 0).versionName.orEmpty()
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            androidx.compose.foundation.Image(androidx.compose.ui.res.painterResource(R.drawable.gow2018_mark), null, Modifier.height(44.dp))
            Column(Modifier.weight(1f)) {
                Text(stringResource(R.string.gow2018_title), color = LauncherColors.textPrimary,
                    fontFamily = FontFamily.Serif, fontSize = 19.sp, fontWeight = FontWeight.Bold)
                Text(version, color = LauncherColors.textMuted, fontSize = 12.sp)
            }
        }
        Spacer(Modifier.height(16.dp))
        if (canLoad) {
            PkgAction(if (pt) "Carregar estado" else "Load state", {
                ro.cobrabm.fexdroid.GameActivity.returnToSlot(context, true)
            }, !pkgInstallBusy, Modifier.fillMaxWidth())
            Spacer(Modifier.height(8.dp))
            PkgAction(if (pt) "Continuar sessão atual" else "Continue current session", {
                ro.cobrabm.fexdroid.GameActivity.returnToSlot(context, false)
            }, !pkgInstallBusy, Modifier.fillMaxWidth())
        }
        Spacer(Modifier.height(12.dp))
        var expanded by remember(gameDir) { mutableStateOf(true) }
        val manage = if (pt) "Pastas e instalação" else "Folders and installation"
        if (!canLoad) PkgAction(manage + if (expanded) "  −" else "  +", { expanded = !expanded }, true, Modifier.fillMaxWidth())
        if (expanded && !canLoad) {
            Spacer(Modifier.height(8.dp))
            GameFoldersCard(gameDir, updateDir, onChooseGameFolder, onChooseUpdateFolder)
            Spacer(Modifier.height(12.dp))
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                PkgAction(stringResource(R.string.pkg_install), onInstallBasePkg, !pkgInstallBusy, Modifier.weight(1f))
                PkgAction(stringResource(R.string.pkg_update), onInstallUpdatePkg, !pkgInstallBusy, Modifier.weight(1f))
            }
        }
        if (pkgInstallMessage != null) {
            Text(pkgInstallMessage, color = LauncherColors.textMuted, fontSize = 12.sp)
        }
        Spacer(Modifier.height(16.dp))
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            PkgAction(stringResource(R.string.view_logs), {
                val preview = listOf("launcher.log", "android-game.log", "pipeline-precompile.log", "previous-game.log", "first-build.log")
                    .map { File(logs.logsDir(), it) }.filter { it.isFile }.joinToString("\n\n") { f ->
                        f.name + "\n" + runCatching {
                            java.io.RandomAccessFile(f, "r").use { input ->
                                val bytes = ByteArray(minOf(input.length(), 6000L).toInt())
                                input.seek(input.length() - bytes.size)
                                input.readFully(bytes)
                                String(bytes, Charsets.UTF_8)
                            }
                        }.getOrDefault("…")
                    }
                android.app.AlertDialog.Builder(context).setTitle(R.string.log_runtime_logs)
                    .setMessage(preview).setPositiveButton(R.string.log_export) { _, _ -> logs.exportFromGame() }
                    .setNegativeButton(android.R.string.cancel, null).show()
            }, true, Modifier.weight(1f))
            PkgAction(stringResource(R.string.log_export), { logs.exportFromGame() }, true, Modifier.weight(1f))
        }
        com.gow3.android.feature.about.SaveActions(saves)
        Spacer(Modifier.height(24.dp))
    }
}

@Composable
private fun PkgAction(label: String, action: () -> Unit, enabled: Boolean, modifier: Modifier = Modifier) {
    Text(
        text = label,
        textAlign = androidx.compose.ui.text.style.TextAlign.Center,
        color = if (enabled) LauncherColors.textPrimary else LauncherColors.textMuted,
        fontSize = 13.sp,
        fontWeight = FontWeight.Bold,
        modifier = modifier
            .clip(RoundedCornerShape(10.dp))
            .background(LauncherColors.navSurface)
            .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = 0.55f)), RoundedCornerShape(10.dp))
            .clickable(enabled = enabled, onClick = action)
            .padding(horizontal = 10.dp, vertical = 15.dp),
    )
}

private fun currentGameDir(context: Context): String? =
    context.getSharedPreferences("gow3", Context.MODE_PRIVATE).getString("game_dir", null)

private fun currentUpdateDir(context: Context): String? =
    context.getSharedPreferences("gow3", Context.MODE_PRIVATE).getString("update_dir", null)

@Composable
private fun LaunchButton(onClick: () -> Unit, enabled: Boolean) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .height(64.dp)
            .clip(RoundedCornerShape(12.dp))
            .background(Brush.linearGradient(listOf(Color(0xFF21617C), Color(0xFF103B50), Color(0xFF21617C))))
            .border(BorderStroke(1.dp, LauncherColors.gold), RoundedCornerShape(12.dp))
            .clickable(enabled = enabled, onClick = onClick)
            .padding(vertical = 10.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.Center,
    ) {
        Text(stringResource(R.string.start_game_button), color = if (enabled) LauncherColors.textPrimary else LauncherColors.textMuted,
            fontFamily = FontFamily.Serif, fontSize = 22.sp, fontWeight = FontWeight.Bold)
    }
}
