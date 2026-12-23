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

@Composable
internal fun ModsScreen() {
    val context = LocalContext.current
    val pt = context.resources.configuration.locales[0].language == "pt"
    fun tr(br: String, en: String) = if (pt) br else en
    val config = remember(context) { File(context.filesDir, "gow3port/gow3.ini") }
    var ini by remember { mutableStateOf(Gow3Ini.read(config)) }
    var failed by remember { mutableStateOf(false) }
    fun save(changes: Map<String,String>) {
        failed = !Gow3Ini.write(config,changes)
        if (!failed) ini = ini + changes
    }
    val res = ini["render_resolution"] ?: "720p"
    val fps = ini["fps_limit"] ?: "60"
    val shadows = ini["gow2018_shadows"] ?: "sun"
    val fogOff = ini["gow2018_fog_off"] != "0"
    val low = ini["gow2018_low"] == "1"
    val reflections = ini["gow2018_reflections"] ?: "auto"
    val ao = ini["gow2018_ao"] != "0"
    val dof = ini["gow2018_dof"] != "0"
    val ssr = ini["gow2018_ssr"] != "0"
    val aniso = ini["gow2018_aniso_cap"] ?: "0"
    val mip = ini["gow2018_mip_bias"] ?: "0"
    val colors = LauncherColors
    ScreenColumn {
        Text("Bachata S4  ·  0.2.8", color=colors.textPrimary, fontSize=22.sp, fontWeight=FontWeight.Bold)
        Text("GOD OF WAR   /   CUSA07408   ·   01.35",color=colors.gold,fontSize=12.sp)
        Text(tr("Correção de memória de 39 bits sempre ativa. O jogo usa o novo endereço após validar o eboot.",
            "The 39-bit memory fix is always on. The new address is applied after eboot validation."),color=colors.textMuted)
        Toggle(tr("Filtrar efeitos translúcidos", "Filter translucent effects"), ini["gow2018_filter_alpha"] != "0") {
            save(mapOf("gow2018_filter_alpha" to if(it) "1" else "0"))
        }
        Toggle(tr("Filtrar efeitos aditivos", "Filter additive effects"), ini["gow2018_filter_add"] != "0") {
            save(mapOf("gow2018_filter_add" to if(it) "1" else "0"))
        }
        Toggle(tr("Filtrar faixas na cena", "Filter scene streaks"), ini["gow2018_filter_geometry"] != "0") {
            save(mapOf("gow2018_filter_geometry" to if(it) "1" else "0"))
        }
        Text(tr("Os filtros podem ocultar partículas. Reinicie o jogo após alterar.",
            "Filters may hide particles. Restart the game after changes."), color=colors.textMuted)
        Toggle(tr("Driver importado · iniciar sem cache de pipelines", "Imported driver · start without pipeline caches"), ini["gow2018_cold_boot"] == "1") {
            save(mapOf("gow2018_cold_boot" to if(it) "1" else "0"))
        }
        Text(tr("Para falhas ao abrir o jogo. Usa um compilador e pode causar engasgos. Reinicie o jogo.",
            "For startup crashes. Uses one compiler worker and may cause stutter. Restart the game."), color=colors.textMuted)
        Text(tr("Iluminação e GPU", "Lighting and GPU"),color=colors.gold,fontWeight=FontWeight.Bold)
        val balanced = ini["gow2018_readback_mode"] == "3"
        Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(6.dp)) {
            Choice(tr("5 · HDR A assíncrono","5 · Async HDR A"),!balanced,Modifier.weight(1f)) {
                save(mapOf("gow2018_readback_mode" to "5"))
            }
            Choice(tr("3 · Equilibrado","3 · Balanced"),balanced,Modifier.weight(1f)) {
                save(mapOf("gow2018_readback_mode" to "3"))
            }
        }
        Text(tr("O modo 5 usa a iluminação do quadro anterior. Se a exposição oscilar, teste o modo 3.",
            "Mode 5 uses lighting from the previous frame. Try mode 3 if exposure flickers."),color=colors.textMuted)
        Toggle(tr("VRS seletivo 2×2 (experimental)", "Selective 2×2 VRS (experimental)"),ini["gow2018_selective_vrs55"] == "1") {
            save(mapOf("gow2018_selective_vrs55" to if(it) "1" else "0"))
        }
        Text(tr("Aplica VRS só aos pares de shaders selecionados. Se as cores mudarem, desative e reinicie o jogo.",
            "Uses VRS only on selected shader pairs. Disable and restart if colors change."),color=colors.textMuted)
        Toggle(tr("Ampliar VRS seletivo", "Expand selective VRS"),ini["gow2018_expand56"] == "1") {
            save(mapOf("gow2018_expand56" to if(it) "1" else "0"))
        }
        Text(tr("Requer VRS seletivo. Desligue para voltar ao perfil R55. Reinicie o jogo.",
            "Requires selective VRS. Disable to restore the R55 profile. Restart the game."),color=colors.textMuted)
        Toggle(tr("Verificar layout das texturas em 720p", "Check 720p texture layouts"),ini["gow2018_layout57"] != "0") {
            save(mapOf("gow2018_layout57" to if(it) "1" else "0"))
        }
        Text(tr("Evita reutilizar imagens com organização de memória diferente. Reinicie o jogo.",
            "Avoid reusing images with different memory layouts. Restart the game."),color=colors.textMuted)
        Toggle(tr("Testar formatos padrão em 720p", "Test default formats at 720p"),ini["gow2018_compat_views56"] == "1") {
            save(mapOf("gow2018_compat_views56" to if(it) "1" else "0"))
        }
        Text(tr("Desativa as listas especiais de formatos da Turnip sem mudar a resolução. Reinicie o jogo.",
            "Disables the extra Turnip format lists without changing resolution. Restart the game."),color=colors.textMuted)
        Toggle(tr("Medir tempo da GPU por passe","Measure GPU time per pass"),ini["gow2018_gpu_timing"] != "0") {
            save(mapOf("gow2018_gpu_timing" to if(it) "1" else "0"))
        }
        Text(tr("Tempo a cada 23 quadros e trabalho por shader a cada 115. Os CSV ficam nos logs. Reinicie o jogo após alterar.",
            "Timing every 23 frames and per-shader work every 115. CSV files are included in logs. Restart the game after changes."),color=colors.textMuted)
        Toggle(tr("Capturar shaders mais caros", "Capture most expensive shaders"),ini["gow2018_spv_export"] == "1") {
            save(mapOf("gow2018_spv_export" to if(it) "1" else "0"))
        }
        Text(tr("Mede desenhos e despachos na GPU. Inclui tempos e shaders no ZIP de logs dos últimos 2 minutos. Pode reduzir o FPS. Reinicie o jogo para aplicar.",
            "Times draws and dispatches on the GPU. Includes timings and shaders from the last 2 minutes in the log ZIP. May reduce FPS. Restart to apply."),color=colors.textMuted)
        Toggle(tr("Pré-compilar pipelines salvos antes do gameplay", "Precompile saved pipelines before gameplay"),ini["gow2018_pipeline_precompile"] == "1") {
            save(mapOf("gow2018_pipeline_precompile" to if(it) "1" else "0"))
        }
        Text(tr("Compila em paralelo os pipelines que já estão no cache antes do primeiro quadro. Estados novos ainda compilam no primeiro uso. Usa CPU extra durante o carregamento; reinicie para aplicar.",
            "Compiles cached pipelines in parallel before the first frame. New states still compile on first use. Uses extra CPU while loading; restart to apply."),color=colors.textMuted)
        Toggle(tr("Preparação paralela de desenhos", "Parallel draw preparation"), ini["gow2018_test_pipe"] != "0") {
            save(mapOf("gow2018_test_pipe" to if(it) "1" else "0"))
        }
        Toggle(tr("Turnip · Desativar LRZ", "Turnip · Disable LRZ"), ini["gow2018_depth_fix"] == "1") {
            save(mapOf("gow2018_depth_fix" to if(it) "1" else "0"))
        }
        Text(tr("Perfis do Bachata","Bachata presets"),color=colors.gold,fontWeight=FontWeight.Bold)
        for ((label,mode,reduced) in listOf(
            Triple(tr("720p · Gráficos baixos","720p · Low graphics"),"720p",true),
            Triple(tr("540p · Gráficos baixos","540p · Low graphics"),"540p",true))) {
            val profile = mapOf("render_resolution" to mode,"gow2018_fog_off" to if(reduced) "1" else "0",
                "gow2018_shadows" to if(reduced) "sun" else "all","gow2018_low" to "0","fps_limit" to "30")
            val selected = fps=="30" && res==mode && fogOff==reduced && shadows==profile["gow2018_shadows"] && !low
            Choice(label,selected,Modifier.fillMaxWidth()) { save(profile) }
        }
        Text(tr("Os perfis usam 30 FPS. Para desbloquear, ative 60 FPS abaixo. As mudanças valem ao reiniciar o jogo.",
            "Presets use 30 FPS. Enable 60 FPS below to unlock. Restart the game to apply changes."),color=colors.textMuted,fontSize=13.sp)
        Text(tr("Resolução","Resolution"),color=colors.gold)
        Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(5.dp)) {
            for (v in listOf("360p","540p","720p","native"))
                Choice(if(v=="native") "1080p" else v,res==v,Modifier.weight(1f)) { save(mapOf("render_resolution" to v)) }
        }
        if (res=="720p") {
            Text(tr("Reflexos e refração · experimental","Reflections and refraction · experimental"),color=colors.gold)
            Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(5.dp)) {
                for ((v,label) in listOf("auto" to "720p","540p" to "540p","360p" to "360p"))
                    Choice(label,reflections==v,Modifier.weight(1f)) { save(mapOf("gow2018_reflections" to v)) }
            }
            Text(tr("Reduz apenas as quatro superfícies de reflexo/refração. Se aparecerem artefatos, volte a 720p e reinicie.",
                "Reduces only the four reflection/refraction surfaces. If artifacts appear, restore 720p and restart."),color=colors.textMuted)
        }
        Text(tr("Filtro anisotrópico · limite","Anisotropic filtering · cap"),color=colors.gold)
        Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(5.dp)) {
            for ((v,label) in listOf("0" to tr("Original","Original"),"4" to "4x","2" to "2x","1" to "1x"))
                Choice(label,aniso==v,Modifier.weight(1f)) { save(mapOf("gow2018_aniso_cap" to v)) }
        }
        Text(tr("Detalhe de texturas · amostragem","Texture detail · sampling"),color=colors.gold)
        Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(5.dp)) {
            for ((v,label) in listOf("0" to tr("Original","Original"),"1" to tr("Baixo","Low"),"2" to tr("Mínimo","Minimum")))
                Choice(label,mip==v,Modifier.weight(1f)) { save(mapOf("gow2018_mip_bias" to v)) }
        }
        Text(tr("Usa mipmaps mais simples; não reduz o tamanho dos arquivos ou garante economia de RAM.",
            "Uses coarser mipmaps; does not reduce file size or guarantee RAM savings."),color=colors.textMuted)
        Toggle(tr("Oclusão de ambiente (SSAO)", "Ambient occlusion (SSAO)"),ao) {
            save(mapOf("gow2018_ao" to if(it) "1" else "0"))
        }
        if (ao) {
            Toggle(tr("Reflexos em espaço de tela (SSR)", "Screen-space reflections (SSR)"),ssr) {
                save(mapOf("gow2018_ssr" to if(it) "1" else "0"))
            }
        } else {
            Text(tr("SSAO desativado: SSR também usa o caminho desligado do jogo.",
                "SSAO off: SSR also uses the game's disabled path."),color=colors.textMuted)
        }
        Toggle(tr("Profundidade de campo (DOF) · experimental","Depth of field (DOF) · experimental"),dof) {
            save(mapOf("gow2018_dof" to if(it) "1" else "0"))
        }
        Text(tr("Usa o caminho de câmera sem DOF; o passe de pós-processamento compartilhado continua ativo.",
            "Uses the camera's no-DOF path; shared post-processing remains active."),color=colors.textMuted)
        Text(tr("Sombras","Shadows"),color=colors.gold)
        Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(5.dp)) {
            for ((v,label) in listOf("all" to tr("Todas","All"),"sun" to tr("Só sol","Sun only"),"off" to tr("Sem","Off")))
                Choice(label,shadows==v,Modifier.weight(1f)) { save(mapOf("gow2018_shadows" to v)) }
        }
        Toggle(tr("Desativar névoa volumétrica","Disable volumetric fog"),fogOff) { save(mapOf("gow2018_fog_off" to if(it) "1" else "0")) }
        Text(tr("Patches adicionais","Additional patches"),color=colors.gold,fontWeight=FontWeight.Bold)
        Toggle("60 FPS · illusion",fps=="60") { save(mapOf("fps_limit" to if(it) "60" else "30")) }
        Toggle(stringResource(R.string.gow2018_low),low) { save(mapOf("gow2018_low" to if(it) "1" else "0")) }
        if (failed) Text(stringResource(R.string.patch_save_failed),color=colors.gold)
        Text("Bachata S4 · illusion · TL431",color=colors.textMuted,fontSize=12.sp)
    }
}

@Composable
private fun Choice(label:String,selected:Boolean,modifier:Modifier,onClick:()->Unit) {
    Text((if(selected) "✓ " else "")+label,modifier.background(if(selected) LauncherColors.crimson else LauncherColors.navSurface,
        RoundedCornerShape(10.dp)).clickable(onClick=onClick).padding(horizontal=8.dp,vertical=13.dp),
        color=LauncherColors.textPrimary,fontSize=14.sp,fontWeight=FontWeight.SemiBold)
}

@Composable
private fun Toggle(label:String,selected:Boolean,onChange:(Boolean)->Unit) {
    Row(Modifier.fillMaxWidth(),verticalAlignment=Alignment.CenterVertically) {
        Text(label,Modifier.weight(1f),color=LauncherColors.textPrimary)
        Switch(checked=selected,onCheckedChange=onChange)
    }
}
