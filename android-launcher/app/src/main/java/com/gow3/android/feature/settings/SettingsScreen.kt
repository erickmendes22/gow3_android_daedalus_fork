package com.gow3.android.feature.settings

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Switch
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

    val aniso = ini["gow2018_aniso_cap"] ?: "0"
    val mip = ini["gow2018_mip_bias"] ?: "0"
    val colors = LauncherColors
    ScreenColumn {
        Text(tr("Ajustes", "Settings"), color = colors.textPrimary, fontSize = 22.sp, fontWeight = FontWeight.Bold)
        Text(tr("Resolução, cache, driver e diagnóstico", "Resolution, cache, driver and diagnostics"), color = colors.gold, fontSize = 12.sp)

        LaunchSettings(ini) { key, value -> save(mapOf(key to value)) }
        Text(tr("A proteção de layout de texturas fica ativa automaticamente em 720p.",
            "Texture layout protection turns on automatically at 720p."), color = colors.textMuted)

        Text(tr("Texturas", "Textures"), color = colors.gold, fontWeight = FontWeight.Bold)
        Text(tr("Filtro anisotrópico · limite", "Anisotropic filtering · cap"), color = colors.textPrimary)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
            for ((value, label) in listOf("0" to tr("Original", "Original"), "4" to "4x", "2" to "2x", "1" to "1x")) {
                Choice(label, aniso == value, Modifier.weight(1f)) { save(mapOf("gow2018_aniso_cap" to value)) }
            }
        }
        Text(tr("Detalhe de texturas · amostragem", "Texture detail · sampling"), color = colors.textPrimary)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
            for ((value, label) in listOf("0" to tr("Original", "Original"), "1" to tr("Baixo", "Low"), "2" to tr("Mínimo", "Minimum"))) {
                Choice(label, mip == value, Modifier.weight(1f)) { save(mapOf("gow2018_mip_bias" to value)) }
            }
        }
        Text(tr("Usa mipmaps mais simples; não reduz o tamanho dos arquivos nem garante economia de RAM.",
            "Uses coarser mipmaps; does not reduce file size or guarantee RAM savings."), color = colors.textMuted)

        Text(tr("Filtragem entre níveis de textura", "Texture mip filtering"), color = colors.textPrimary)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
            for ((value, label) in listOf("0" to tr("Original", "Original"), "1" to tr("Bilinear", "Bilinear"))) {
                Choice(label, (ini["gow2018_single_mip"] ?: "0") == value, Modifier.weight(1f)) {
                    save(mapOf("gow2018_single_mip" to value))
                }
            }
        }
        Text(tr("Bilinear usa um nível por amostra e pode deixar as transições visíveis. Reinicie o jogo.",
            "Bilinear samples one mip level and can show transitions. Restart the game."), color = colors.textMuted)
        Text(tr("Driver e recuperação", "Driver and recovery"), color = colors.gold, fontWeight = FontWeight.Bold)
        GpuDriverCard()
        Text(tr("Cache do driver importado", "Imported driver cache"), color = colors.textPrimary)
        val recovery = ini["gow2018_cold_boot"]?.takeIf { it == "0" || it == "1" } ?: "auto"
        for ((key, title) in listOf("auto" to tr("Recuperação automática", "Automatic recovery"),
            "0" to tr("Usar cache mesmo após falha", "Use cache even after failure"),
            "1" to tr("Iniciar sem cache", "Start without cache"))) {
            Choice(title, recovery == key, Modifier.fillMaxWidth()) {
                save(mapOf("gow2018_cold_boot" to key))
            }
        }
        Text(tr("Em caso de travamento ao abrir, use a recuperação automática. Iniciar sem cache pode causar engasgos e impede a preparação offline.",
            "Use automatic recovery for startup crashes. Bypassing caches can cause stutter and blocks offline preparation."), color = colors.textMuted)
        Toggle(tr("Turnip · desativar LRZ", "Turnip · disable LRZ"), ini["gow2018_depth_fix"] == "1") {
            save(mapOf("gow2018_depth_fix" to if (it) "1" else "0"))
        }

        Text(tr("Preparação offline de shaders", "Offline shader preparation"), color = colors.gold, fontWeight = FontWeight.Bold)
        Text(tr("Reconstrói no driver os pipelines já salvos neste aparelho, sem executar o EBOOT nem entrar no gameplay. O cache é específico para este driver e GPU.",
            "Rebuilds saved pipelines on this device's driver without running the EBOOT or entering gameplay. The cache is specific to this driver and GPU."), color = colors.textMuted)
        Text(tr("COMPILAR CACHE SALVO OFFLINE", "COMPILE SAVED CACHE OFFLINE"),
            Modifier.fillMaxWidth().background(colors.crimson, RoundedCornerShape(12.dp))
                .clickable(onClick = onPrecompilePipelines).padding(horizontal = 16.dp, vertical = 16.dp),
            color = colors.textPrimary, fontWeight = FontWeight.Bold, fontSize = 14.sp)
        precompileMessage?.let { Text(it, color = colors.gold, fontSize = 12.sp) }
        Text(tr("Exige pipelines coletados em uma execução anterior. O resultado informa quantos foram carregados e compilados.",
            "Requires pipelines collected in an earlier run. The result reports how many were loaded and compiled."), color = colors.textMuted)

        Text(tr("Avançado · Afinidade da CPU", "Advanced · CPU affinity"), color = colors.gold, fontWeight = FontWeight.Bold)
        val affinity = (ini["gow2018_isolation79"] ?: "1").toIntOrNull()
            ?.takeIf { it in 0..4 }?.toString() ?: "0"
        val affinityProfiles = listOf(
            "0" to tr("0 · Automático R77 · referência", "0 · R77 automatic · reference"),
            "1" to "1 · GpuComm 6 / DrawRec 7 / VkRecorder 5",
            "2" to "2 · GpuComm 6 / DrawRec 5 / VkRecorder 7",
            "3" to "3 · GpuComm 6 / DrawRec 4-5 / VkRecorder 7",
            "4" to "4 · GpuComm 6 / DrawRec 7 / VkRecorder 4–5",
        )
        for ((value, label) in affinityProfiles) {
            Choice(label, affinity == value, Modifier.fillMaxWidth()) {
                save(mapOf("gow2018_isolation79" to value))
            }
        }
        Text(tr("Perfis 1–4 reservam o 6 para GpuComm e limitam as demais threads do processo a 0–5, exceto a indicada no 7. Reinicie o jogo após trocar.",
            "Profiles 1–4 reserve CPU 6 for GpuComm and restrict other runtime threads to 0–5 except the worker on 7. Restart the game after changes."),
            color = colors.textMuted, fontSize = 12.sp)

        Text(tr("Diagnóstico", "Diagnostics"), color = colors.gold, fontWeight = FontWeight.Bold)
        Toggle(tr("Medir tempo da GPU por passe", "Measure GPU time per pass"), ini["gow2018_gpu_timing"] != "0") {
            save(mapOf("gow2018_gpu_timing" to if (it) "1" else "0"))
        }
        Text(tr("Grava tempos por passe e por shader nos logs. Pode reduzir o FPS durante a medição.",
            "Writes per-pass and per-shader timings to logs. May reduce FPS while measuring."), color = colors.textMuted)
        if (failed) Text(stringResource(R.string.patch_save_failed), color = colors.gold)

        LanguageSetting(onChangeLanguage)
        Text("Bachata S4 · illusion · TL431", color = colors.textMuted, fontSize = 12.sp)
    }
}

@Composable
private fun Choice(label: String, selected: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Text((if (selected) "✓ " else "") + label,
        modifier.background(if (selected) LauncherColors.crimson else LauncherColors.navSurface,
            RoundedCornerShape(10.dp)).clickable(onClick = onClick).padding(horizontal = 8.dp, vertical = 13.dp),
        color = LauncherColors.textPrimary, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
}

@Composable
private fun Toggle(label: String, selected: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Text(label, Modifier.weight(1f), color = LauncherColors.textPrimary)
        Switch(checked = selected, onCheckedChange = onChange)
    }
}
