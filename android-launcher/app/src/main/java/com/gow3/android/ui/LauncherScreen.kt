package com.gow3.android.ui

import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import com.gow3.android.R
import com.gow3.android.data.LogManager
import com.gow3.android.data.SaveManager
import com.gow3.android.feature.about.AboutScreen
import com.gow3.android.feature.home.HomeScreen
import com.gow3.android.feature.mods.ModsScreen
import com.gow3.android.feature.settings.SettingsScreen
import com.gow3.android.ui.components.LauncherColors

private enum class LauncherTab { HOME, FILES, MODS, SETTINGS, ABOUT, DRIVER, GRAPHICS }

@Composable
internal fun LauncherScreen(
    onStartGame: () -> Unit,
    onChooseGameFolder: () -> Unit,
    onChooseUpdateFolder: () -> Unit,
    onInstallBasePkg: () -> Unit,
    onInstallUpdatePkg: () -> Unit,
    pkgInstallBusy: Boolean,
    pkgInstallMessage: String?,
    pkgGeneration: Int,
    saves: SaveManager,
    logs: LogManager,
    precompileMessage: String?,
    preparing: Boolean,
    onCancelOffline: () -> Unit = {},
    onPrecompileSurface: (SurfaceHolder?) -> Unit,
    onChangeLanguage: (String) -> Unit,
    onPrecompilePipelines: () -> Unit,
) {
    var selectedTab by remember { mutableIntStateOf(LauncherTab.HOME.ordinal) }
    val tab = LauncherTab.entries[selectedTab]

    androidx.activity.compose.BackHandler(enabled = !preparing && tab != LauncherTab.HOME) {
        selectedTab = LauncherTab.HOME.ordinal
    }
    Scaffold(
        containerColor = Color.Transparent,
        bottomBar = { if (!preparing) BottomNavigation(tab) { selectedTab = it.ordinal } },
    ) { innerPadding ->
        Box(
            modifier = Modifier
                .fillMaxSize()
                .padding(innerPadding),
        ) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(Brush.radialGradient(listOf(LauncherColors.backgroundTop, LauncherColors.backgroundBottom), radius = 950f)),
            )
            if (tab != LauncherTab.HOME || preparing) {
                Image(painterResource(R.drawable.gow2018_cover),null,Modifier.fillMaxSize().alpha(.10f),contentScale=ContentScale.Crop)
            }
            // A tiny invisible surface lets Vulkan rebuild cached pipelines while the
            // launcher stays on screen. It is never routed through GameActivity.
            AndroidView(
                factory = { context ->
                    SurfaceView(context).apply {
                        alpha = 0f
                        holder.setFixedSize(1280, 720)
                        holder.addCallback(object : SurfaceHolder.Callback {
                            override fun surfaceCreated(holder: SurfaceHolder) = onPrecompileSurface(holder)
                            override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) = Unit
                            override fun surfaceDestroyed(holder: SurfaceHolder) = onPrecompileSurface(null)
                        })
                    }
                },
                modifier = Modifier.size(1.dp).alpha(0f),
            )
            if (preparing) {
                Column(Modifier.align(Alignment.Center).padding(24.dp),
                    horizontalAlignment = Alignment.CenterHorizontally) {
                    Text(precompileMessage.orEmpty(), color = LauncherColors.gold)
                    androidx.compose.material3.TextButton(onClick = onCancelOffline) {
                        Text(stringResource(android.R.string.cancel), color = LauncherColors.gold)
                    }
                }
            } else when (tab) {
                LauncherTab.HOME -> NordicStart(pkgInstallBusy, onStartGame,
                    { selectedTab=LauncherTab.GRAPHICS.ordinal }, { selectedTab=LauncherTab.DRIVER.ordinal },
                    onPrecompilePipelines, precompileMessage) { selectedTab=LauncherTab.SETTINGS.ordinal }
                LauncherTab.GRAPHICS -> com.gow3.android.feature.settings.GraphicsScreen {
                    selectedTab=LauncherTab.HOME.ordinal
                }
                LauncherTab.DRIVER -> com.gow3.android.ui.components.ScreenColumn {
                    com.gow3.android.feature.home.GpuDriverCard()
                }
                LauncherTab.FILES -> HomeScreen(onStartGame, onChooseGameFolder, onChooseUpdateFolder, onInstallBasePkg, onInstallUpdatePkg, pkgInstallBusy, pkgInstallMessage, pkgGeneration, logs, saves)
                LauncherTab.MODS -> ModsScreen()
                LauncherTab.SETTINGS -> SettingsScreen(onChangeLanguage, onPrecompilePipelines, precompileMessage) {
                    selectedTab=LauncherTab.GRAPHICS.ordinal
                }
                LauncherTab.ABOUT -> AboutScreen()
            }
        }
    }
}

@Composable
private fun BottomNavigation(selectedTab: LauncherTab, onTabSelected: (LauncherTab) -> Unit) {
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .background(LauncherColors.backgroundBottom),
        contentAlignment = Alignment.Center,
    ) {
        Row(
            modifier = Modifier
                .widthIn(max = 420.dp)
                .background(LauncherColors.backgroundBottom)
                .padding(horizontal = 4.dp, vertical = 5.dp)
                .clip(androidx.compose.foundation.shape.CutCornerShape(12.dp))
                .background(LauncherColors.navSurface)
                .border(BorderStroke(1.dp, LauncherColors.gold.copy(alpha = 0.35f)), androidx.compose.foundation.shape.CutCornerShape(12.dp))
                .padding(4.dp),
            horizontalArrangement = Arrangement.SpaceEvenly,
        ) {
            NavItem(LauncherTab.HOME, selectedTab == LauncherTab.HOME, stringResource(R.string.nav_home), R.drawable.ic_play, onTabSelected)
            NavItem(LauncherTab.FILES, selectedTab == LauncherTab.FILES, stringResource(R.string.nav_files), R.drawable.ic_folder, onTabSelected)
            NavItem(LauncherTab.MODS, selectedTab == LauncherTab.MODS, stringResource(R.string.nav_mods), R.drawable.ic_tune, onTabSelected)
            NavItem(LauncherTab.SETTINGS, selectedTab == LauncherTab.SETTINGS || selectedTab == LauncherTab.DRIVER, stringResource(R.string.nav_settings), R.drawable.ic_settings, onTabSelected)
            NavItem(LauncherTab.ABOUT, selectedTab == LauncherTab.ABOUT, stringResource(R.string.nav_about), R.drawable.gow18_badge, onTabSelected)
        }
    }

}

@Composable
private fun RowScope.NavItem(
    tab: LauncherTab,
    selected: Boolean,
    label: String,
    icon: Int,
    onTabSelected: (LauncherTab) -> Unit,
) {
    Column(
        modifier = Modifier
            .weight(1f)
            .height(48.dp)
            .clip(androidx.compose.foundation.shape.CutCornerShape(8.dp))
            .background(if (selected) LauncherColors.crimson else Color.Transparent)
            .clickable { onTabSelected(tab) },
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.Center,
    ) {
        Image(painterResource(icon),null,Modifier.size(21.dp),
            colorFilter=if (icon==R.drawable.gow18_badge) null else
                androidx.compose.ui.graphics.ColorFilter.tint(if (selected) LauncherColors.gold else LauncherColors.textMuted))
        Text(label, color = if (selected) LauncherColors.textPrimary else LauncherColors.textMuted, fontSize = 9.sp, fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium, letterSpacing = 0.3.sp, maxLines = 1)
    }
}
