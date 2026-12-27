package com.gow3.android.feature.mods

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
import com.gow3.android.ui.components.LauncherColors
import com.gow3.android.ui.components.ScreenColumn
import java.io.File

/** EBOOT and rendering patches live here; device, cache and diagnostic controls are in Settings. */
@Composable
internal fun ModsScreen() {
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

    val fps = ini["fps_limit"] ?: "60"
    val shadows = ini["gow2018_shadows"] ?: "sun"
    val fogOff = ini["gow2018_fog_off"] != "0"
    val low = ini["gow2018_low"] == "1"
    val noMirrors = ini["gow2018_no_mirrors"] == "1"
    val visibility = ini["gow2018_visibility"] != "0"
    val reflections = ini["gow2018_reflections"] ?: "auto"
    val ao = ini["gow2018_ao"] != "0"
    val dof = ini["gow2018_dof"] != "0"
    val ssr = ini["gow2018_ssr"] != "0"
    val colors = LauncherColors

    ScreenColumn {
        Text("Bachata S4  ·  0.2.8", color = colors.textPrimary, fontSize = 22.sp, fontWeight = FontWeight.Bold)
        Text("GOD OF WAR   /   CUSA07408   ·   01.35", color = colors.gold, fontSize = 12.sp)
        Text(tr("Correção de memória de 39 bits sempre ativa.", "The 39-bit memory fix is always on."), color = colors.textMuted)
        Text(tr("CPU · R61 evita regravar descritores iguais. No último log, a otimização estava ativa. A preparação especulativa de draws usa 0 workers no Android.",
            "CPU · R61 skips unchanged descriptor writes and was active in the latest log. Speculative draw preparation uses 0 workers on Android."), color = colors.textMuted)

        Text(tr("Filtros de efeitos", "Effect filters"), color = colors.gold, fontWeight = FontWeight.Bold)
        Toggle(tr("Filtrar efeitos translúcidos", "Filter translucent effects"), ini["gow2018_filter_alpha"] != "0") {
            save(mapOf("gow2018_filter_alpha" to if (it) "1" else "0"))
        }
        Toggle(tr("Filtrar efeitos aditivos", "Filter additive effects"), ini["gow2018_filter_add"] != "0") {
            save(mapOf("gow2018_filter_add" to if (it) "1" else "0"))
        }
        Toggle(tr("Filtrar faixas na cena", "Filter scene streaks"), ini["gow2018_filter_geometry"] != "0") {
            save(mapOf("gow2018_filter_geometry" to if (it) "1" else "0"))
        }
        Text(tr("Os filtros podem ocultar partículas. Reinicie o jogo após alterar.",
            "Filters may hide particles. Restart the game after changes."), color = colors.textMuted)

        Text(tr("Iluminação e GPU", "Lighting and GPU"), color = colors.gold, fontWeight = FontWeight.Bold)
        val balanced = ini["gow2018_readback_mode"] == "3"
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Choice(tr("5 · HDR A assíncrono", "5 · Async HDR A"), !balanced, Modifier.weight(1f)) {
                save(mapOf("gow2018_readback_mode" to "5"))
            }
            Choice(tr("3 · Equilibrado", "3 · Balanced"), balanced, Modifier.weight(1f)) {
                save(mapOf("gow2018_readback_mode" to "3"))
            }
        }
        Text(tr("O modo 5 usa a iluminação do quadro anterior. Se a exposição oscilar, teste o modo 3.",
            "Mode 5 uses lighting from the previous frame. Try mode 3 if exposure flickers."), color = colors.textMuted)
        Toggle(tr("VRS seletivo 2×2", "Selective 2×2 VRS"), ini["gow2018_selective_vrs55"] == "1") {
            save(mapOf("gow2018_selective_vrs55" to if (it) "1" else "0"))
        }
        Text(tr("Usa os 14 pares seguros do R68; a expansão extra do R69 não é aplicada. Reinicie após alterar.",
            "Uses R68’s 14 safe pairs; R69’s extra expansion is not applied. Restart after changing."), color = colors.textMuted)
        val res = ini["render_resolution"] ?: "720p"
        Text(tr("Qualidade dos modelos", "Model quality"), color = colors.gold, fontWeight = FontWeight.Bold)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
            for ((value, label) in listOf("0" to tr("Original", "Original"), "1" to tr("Média", "Medium"), "2" to tr("Baixa", "Low"), "3" to tr("Mín.", "Min"))) {
                Choice(label, (ini["gow2018_model_lod"] ?: "0") == value, Modifier.weight(1f)) {
                    save(mapOf("gow2018_model_lod" to value))
                }
            }
        }
        Text(tr("Antecipa as trocas de malha em grupos compatíveis, um nível por vez. Em Mín., algumas transições ficam mais curtas e podem ficar visíveis. Reinicie o jogo.",
            "Switches eligible groups to the next mesh earlier. Min shortens some transitions and may cause visible popping. Restart the game."), color = colors.textMuted)
        Text(tr("Resolução da cena", "Scene resolution"), color = colors.gold, fontWeight = FontWeight.Bold)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
            for ((value, label) in listOf("720p" to "720p", "540p" to "540p", "360p" to "360p")) {
                Choice(label, res == value, Modifier.weight(1f)) {
                    save(mapOf("render_resolution" to value))
                }
            }
        }
        Text(tr("Afeta a carga de pixels dos passes MRT e de profundidade. O ganho real de GPU deve ser conferido com tempos do mesmo cenário no log.",
            "Changes pixel work in MRT and depth passes. Confirm actual GPU gains with same-scene timings in the log."), color = colors.textMuted, fontSize = 13.sp)
        Toggle(tr("Descartar desenhos invisíveis", "Cull invisible draws"), visibility) {
            save(mapOf("gow2018_visibility" to if (it) "1" else "0"))
        }
        Text(tr("Testa os limites de modelos compatíveis contra a câmera atual e usa consultas de visibilidade do jogo. Sem confirmação, mantém o desenho. Reinicie para aplicar.",
            "Tests supported mesh bounds against the current camera and uses game visibility queries. Uncertain draws are kept. Restart to apply."), color = colors.textMuted)
        Toggle(tr("Desativar espelhos e SSR", "Disable mirrors and SSR"), noMirrors) {
            save(mapOf("gow2018_no_mirrors" to if (it) "1" else "0"))
        }
        if (noMirrors) Text(tr("Preserva a iluminação e a refração. Reflexos incorporados aos materiais podem permanecer. Reinicie para aplicar.",
            "Keeps lighting and refraction. Material reflections may remain. Restart to apply."), color = colors.textMuted)
        if (res == "720p") {
            Text(tr(if (noMirrors) "Refração" else "Reflexos e refração", if (noMirrors) "Refraction" else "Reflections and refraction"), color = colors.gold)
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                for ((value, label) in listOf("auto" to "720p", "540p" to "540p", "360p" to "360p", "288p" to "288p")) {
                    Choice(label, reflections == value, Modifier.weight(1f)) {
                        save(mapOf("gow2018_reflections" to value))
                    }
                }
            }
            if (!noMirrors) Text(tr("Reduz as quatro superfícies de reflexo/refração. Se aparecerem artefatos, volte a 720p e reinicie.",
                "Reduces the four reflection/refraction surfaces. If artifacts appear, restore 720p and restart."), color = colors.textMuted)
        }
        Toggle(tr("Oclusão de ambiente (SSAO)", "Ambient occlusion (SSAO)"), ao) {
            save(mapOf("gow2018_ao" to if (it) "1" else "0"))
        }
        if (ao && !noMirrors) Toggle(tr("Reflexos em espaço de tela (SSR)", "Screen-space reflections (SSR)"), ssr) {
            save(mapOf("gow2018_ssr" to if (it) "1" else "0"))
        }
        Toggle(tr("Profundidade de campo (DOF)", "Depth of field (DOF)"), dof) {
            save(mapOf("gow2018_dof" to if (it) "1" else "0"))
        }
        Text(tr("Sombras", "Shadows"), color = colors.gold)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
            for ((value, label) in listOf("all" to tr("Todas", "All"), "sun" to tr("Só sol", "Sun only"), "off" to tr("Sem", "Off"))) {
                Choice(label, shadows == value, Modifier.weight(1f)) { save(mapOf("gow2018_shadows" to value)) }
            }
        }
        Toggle(tr("Desativar névoa volumétrica", "Disable volumetric fog"), fogOff) {
            save(mapOf("gow2018_fog_off" to if (it) "1" else "0"))
        }
        Text(tr("Patches adicionais", "Additional patches"), color = colors.gold, fontWeight = FontWeight.Bold)
        Toggle("60 FPS · illusion", fps == "60") { save(mapOf("fps_limit" to if (it) "60" else "30")) }
        Toggle(stringResource(R.string.gow2018_low), low) { save(mapOf("gow2018_low" to if (it) "1" else "0")) }
        if (failed) Text(stringResource(R.string.patch_save_failed), color = colors.gold)
        Text("Bachata S4 · illusion · TL431", color = colors.textMuted, fontSize = 12.sp)
    }
}

@Composable
private fun Choice(label: String, selected: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Text((if (selected) "✓ " else "") + label,
        modifier.background(if (selected) LauncherColors.crimson else LauncherColors.navSurface,
            RoundedCornerShape(10.dp)).clickable(onClick = onClick).padding(horizontal = 8.dp, vertical = 13.dp),
        color = LauncherColors.textPrimary, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
}

@Composable
private fun Toggle(label: String, selected: Boolean, onChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Text(label, Modifier.weight(1f), color = LauncherColors.textPrimary)
        Switch(checked = selected, onCheckedChange = onChange)
    }
}
