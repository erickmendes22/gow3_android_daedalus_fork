package com.gow3.android.feature.settings

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import com.gow3.android.ui.NordicToggle as Toggle
import com.gow3.android.ui.NordicOptions
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.gow3.android.R
import com.gow3.android.data.Gow3Ini
import com.gow3.android.feature.about.LanguageSetting
import com.gow3.android.feature.home.GpuDriverCard
import com.gow3.android.feature.home.LaunchSettings
import com.gow3.android.ui.components.LauncherColors
import com.gow3.android.ui.components.ScreenColumn
import java.io.File

@Composable
internal fun SettingsScreen(
    onChangeLanguage: (String) -> Unit,
    onPrecompilePipelines: () -> Unit,
    precompileMessage: String?,
    openGraphics: () -> Unit,
) {
    val context = LocalContext.current
    val pt = context.resources.configuration.locales[0].language == "pt"
    fun tr(br: String, en: String) = if (pt) br else en
    val config = remember(context) { File(context.filesDir, "gow3port/gow3.ini") }
    var ini by remember { mutableStateOf(Gow3Ini.read(config)) }
    var failed by remember { mutableStateOf(false) }
    fun save(changes: Map<String, String>) {
        failed = !Gow3Ini.write(config, changes)
        if (!failed) ini = ini + changes
    }

    val colors = LauncherColors
    ScreenColumn {
        Text(stringResource(R.string.nav_settings), color=colors.textPrimary,fontSize=22.sp,fontWeight=FontWeight.Bold)
        Text(stringResource(R.string.graphics_title)+"    ›", Modifier.fillMaxWidth()
            .background(colors.navSurface,androidx.compose.foundation.shape.CutCornerShape(10.dp))
            .clickable(onClick=openGraphics).padding(16.dp),color=colors.gold,fontWeight=FontWeight.Bold)
        LaunchSettings(ini, graphics=false) { key, value -> save(mapOf(key to value)) }
        GpuDriverCard()
        Text(tr("Preparação offline de shaders", "Offline shader preparation"), color = colors.gold, fontWeight = FontWeight.Bold)
        Text(tr("PREPARAR PIPELINES OFFLINE", "PREPARE PIPELINES OFFLINE"),
            Modifier.fillMaxWidth().background(colors.crimson, androidx.compose.foundation.shape.CutCornerShape(10.dp))
                .clickable(onClick = onPrecompilePipelines).padding(horizontal = 16.dp, vertical = 16.dp),
            color = colors.textPrimary, fontWeight = FontWeight.Bold, fontSize = 14.sp)
        precompileMessage?.let { Text(it, color = colors.gold, fontSize = 12.sp) }
        Text(tr("Diagnóstico", "Diagnostics"), color = colors.gold, fontWeight = FontWeight.Bold)
        Toggle(tr("Medir tempo da GPU por passe", "Measure GPU time per pass"), ini["gow2018_gpu_timing"] != "0") {
            save(mapOf("gow2018_gpu_timing" to if (it) "1" else "0"))
        }
        Text(tr("Grava tempos por passe e por shader nos logs. Pode reduzir o FPS durante a medição.",
            "Writes per-pass and per-shader timings to logs. May reduce FPS while measuring."), color = colors.textMuted)
        if (failed) Text(stringResource(R.string.patch_save_failed), color = colors.gold)

        LanguageSetting(onChangeLanguage)
        val prefs = context.getSharedPreferences("gow3",0)
        var gameLang by remember { mutableStateOf(prefs.getString("game_language","auto")) }
        val languages = linkedMapOf("auto" to stringResource(R.string.follow_app),
            "17" to "Português (Brasil)", "7" to "Português (Portugal)", "1" to "English",
            "20" to "Español (Latinoamérica)", "2" to "Français", "3" to "Español (España)",
            "4" to "Deutsch", "5" to "Italiano", "8" to "Русский", "0" to "日本語", "11" to "简体中文")
        var expanded by remember { mutableStateOf(false) }
        Text(stringResource(R.string.game_language),color=colors.gold)
        Box {
            Text((languages[gameLang ?: "auto"] ?: "Auto")+"  ▾",Modifier.fillMaxWidth().clickable { expanded=true }.padding(12.dp),color=colors.textPrimary)
            androidx.compose.material3.DropdownMenu(expanded=expanded,onDismissRequest={ expanded=false }, modifier=Modifier.background(colors.navSurface)) {
                languages.forEach { (code,label) ->
                    androidx.compose.material3.DropdownMenuItem(text={Text(label, color=if (gameLang==code) colors.gold else colors.textPrimary)},onClick={
                        gameLang=code
                        prefs.edit().putString("game_language",code).apply()
                        expanded=false
                    })
                }
            }
        }
        Text(stringResource(R.string.game_language_note),color=colors.textMuted,fontSize=12.sp)

    }
}

@Composable
internal fun GraphicsScreen(back: () -> Unit) {
    val context = LocalContext.current
    val pt = context.resources.configuration.locales[0].language == "pt"
    fun tr(br: String, en: String) = if (pt) br else en
    val config = remember(context) { File(context.filesDir, "gow3port/gow3.ini") }
    var ini by remember { mutableStateOf(Gow3Ini.read(config)) }
    var failed by remember { mutableStateOf(false) }
    fun save(changes: Map<String, String>) {
        failed = !Gow3Ini.write(config, changes)
        if (!failed) ini = ini + changes
    }

    val aniso = ini["gow2018_aniso_cap"] ?: "0"
    val mip = ini["gow2018_mip_bias"] ?: "0"
    val colors = LauncherColors
    ScreenColumn {
        Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically) {
            Text("‹  "+stringResource(R.string.nav_home),Modifier.clickable(onClick=back).padding(10.dp),
                color=colors.gold,fontWeight=FontWeight.Bold)
            Text(stringResource(R.string.graphics_title),color=colors.textPrimary,
                fontFamily=androidx.compose.ui.text.font.FontFamily.Serif,fontSize=26.sp)
        }
        LaunchSettings(ini, graphics=true) { key, value -> save(mapOf(key to value)) }
        Text(tr("Texturas", "Textures"), color = colors.gold, fontWeight = FontWeight.Bold)
        Text(tr("Filtragem anisotrópica", "Anisotropic filtering"), color = colors.textPrimary)
        NordicOptions(listOf("0" to tr("Original", "Original"), "4" to "4x", "2" to "2x", "1" to "1x"), aniso) {
            save(mapOf("gow2018_aniso_cap" to it))
        }
        Text(tr("Detalhe das texturas", "Texture detail · sampling"), color = colors.textPrimary)
        NordicOptions(listOf("0" to tr("Original", "Original"), "1" to tr("Baixo", "Low"), "2" to tr("Mínimo", "Minimum")), mip) {
            save(mapOf("gow2018_mip_bias" to it))
        }
        Text(tr("Filtragem entre níveis de textura", "Texture mip filtering"), color = colors.textPrimary)
        NordicOptions(listOf("0" to tr("Original", "Original"), "1" to tr("Bilinear", "Bilinear")), (ini["gow2018_single_mip"] ?: "0")) {
            save(mapOf("gow2018_single_mip" to it))
        }
        if (failed) Text(stringResource(R.string.patch_save_failed), color = colors.gold)
    }
}
