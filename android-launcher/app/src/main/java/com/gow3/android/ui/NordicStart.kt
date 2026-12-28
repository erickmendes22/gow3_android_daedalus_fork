package com.gow3.android.ui

import android.content.Context
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CutCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.*
import androidx.compose.ui.text.font.*
import androidx.compose.ui.unit.*
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.gow3.android.R
import com.gow3.android.data.*
import com.gow3.android.ui.components.LauncherColors
import ro.cobrabm.fexdroid.GameActivity
import ro.cobrabm.fexdroid.GpuDriverManager
import ro.cobrabm.fexdroid.Resolution2018
import java.io.File

@Composable
internal fun NordicStart(busy:Boolean, play:()->Unit, graphics:()->Unit, driver:()->Unit,
                         warm:()->Unit, status:String?, language:()->Unit) {
    val context=LocalContext.current
    val prefs=context.getSharedPreferences("gow3",Context.MODE_PRIVATE)
    val file=File(context.filesDir,"gow3port/gow3.ini")
    var ini by remember { mutableStateOf(Gow3Ini.read(file)) }
    var slot by remember { mutableStateOf(GameActivity.canLoadFromLauncher()) }
    var title by remember { mutableStateOf(GameSfo.title(prefs.getString("game_dir",null))) }
    val owner=LocalLifecycleOwner.current
    DisposableEffect(owner) {
        val observer=LifecycleEventObserver { _,e ->
            if(e==Lifecycle.Event.ON_RESUME){
                ini=Gow3Ini.read(file)
                slot=GameActivity.canLoadFromLauncher()
                title=GameSfo.title(prefs.getString("game_dir",null))
            }
        }
        owner.lifecycle.addObserver(observer)
        onDispose { owner.lifecycle.removeObserver(observer) }
    }
    LaunchedEffect(slot){while(slot){kotlinx.coroutines.delay(1000);slot=GameActivity.canLoadFromLauncher()}}
    val raw=ini["render_resolution"]
    val output=Resolution2018.output(raw).let { if(it=="native") "1080p" else it }
    val quality=Resolution2018.quality(raw)
    val summary=output+(if(quality=="off") "" else " · GSR2")+" · "+(ini["fps_limit"]?:"60")+" FPS"
    val colors=LauncherColors
    BoxWithConstraints(Modifier.fillMaxSize().background(colors.backgroundBottom)){
        val hero=maxOf(375.dp,maxHeight-207.dp)
        Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()),horizontalAlignment=Alignment.CenterHorizontally){
            Box(Modifier.fillMaxWidth().height(hero)){
                Image(painterResource(R.drawable.nordic_cover),null,Modifier.fillMaxSize(),contentScale=ContentScale.Crop,alignment=Alignment.TopCenter)
                Box(Modifier.fillMaxSize().background(Brush.verticalGradient(listOf(Color(0x44051420),Color.Transparent,Color.Transparent,colors.backgroundBottom))))
                Row(Modifier.fillMaxWidth().padding(22.dp),horizontalArrangement=Arrangement.SpaceBetween){
                    Text("◇  DAEDALUS",color=colors.gold,letterSpacing=2.sp,fontSize=13.sp,fontWeight=FontWeight.Bold)
                    Text(context.resources.configuration.locales[0].toLanguageTag().uppercase(),color=Color.White,
                        modifier=Modifier.clickable(onClick=language),fontSize=12.sp)
                }
                Column(Modifier.align(Alignment.TopCenter).padding(top=68.dp),horizontalAlignment=Alignment.CenterHorizontally){
                    Text("GOD OF WAR",color=Color(0xfffaf6eb),fontSize=37.sp,fontFamily=FontFamily.Serif,fontWeight=FontWeight.Bold)
                    Text("────   2018   ────",color=colors.gold,fontSize=13.sp,letterSpacing=2.sp)
                }
                Column(Modifier.align(Alignment.BottomCenter).padding(horizontal=23.dp,vertical=9.dp),horizontalAlignment=Alignment.CenterHorizontally){
                    Text(listOfNotNull(title,summary).joinToString("   ·   "),color=Color.White,fontSize=13.sp,fontWeight=FontWeight.Bold)
                    Spacer(Modifier.height(10.dp))
                    val shape=CutCornerShape(18.dp)
                    Box(Modifier.fillMaxWidth().height(58.dp).clip(shape)
                        .background(Brush.verticalGradient(listOf(Color(0xffffebba),Color(0xffc99c5a))))
                        .border(2.dp,Color(0xffffe4aa),shape)
                        .clickable(enabled=!busy){if(slot)GameActivity.returnToSlot(context,false) else play()},
                        contentAlignment=Alignment.Center){
                        Text("▶   "+stringResource(if(slot) R.string.resume_session else R.string.launch_button),
                            color=Color(0xff142129),fontSize=18.sp,letterSpacing=2.sp,fontWeight=FontWeight.Bold)
                    }
                }
            }
            if(slot) NordicLink(R.drawable.ic_restore,stringResource(R.string.restore_session),stringResource(R.string.session_only),true){GameActivity.returnToSlot(context,true)}
            NordicLink(R.drawable.ic_tune,stringResource(R.string.graphics_title),if (quality=="off") output else stringResource(Resolution2018.presets(Resolution2018.output(raw))[if (quality=="q") 1 else 2]),true,graphics)
            val selection=GpuDriverManager.selected(context)
            NordicLink(R.drawable.ic_settings,stringResource(R.string.gpu_driver_title),when {
                selection.startsWith("custom:")->stringResource(R.string.custom_vulkan)
                selection=="system"->stringResource(R.string.gpu_driver_system)
                selection=="gen8"->stringResource(R.string.gpu_driver_bundled)
                selection=="adreno7xx"->stringResource(R.string.gpu_driver_adreno7xx)
                selection=="auto"->stringResource(R.string.auto_driver_label)
                else->selection
            },true,driver)
            NordicLink(R.drawable.ic_frames,stringResource(R.string.warm_title),
                status?:stringResource(R.string.warm_note),!busy && !slot,warm)
        }
    }
}

@Composable
private fun NordicLink(icon:Int,name:String,value:String,enabled:Boolean,action:()->Unit){
    Row(Modifier.fillMaxWidth().clickable(enabled=enabled,onClick=action).heightIn(min=65.dp)
        .padding(horizontal=26.dp,vertical=8.dp),verticalAlignment=Alignment.CenterVertically){
        Image(painterResource(icon),null,Modifier.size(23.dp),colorFilter=androidx.compose.ui.graphics.ColorFilter.tint(LauncherColors.gold))
        Column(Modifier.weight(1f).padding(horizontal=15.dp)){
            Text(name,color=if(enabled) Color.White else LauncherColors.textMuted,fontWeight=FontWeight.Bold,fontSize=16.sp)
            Text(value,color=LauncherColors.textMuted,fontSize=13.sp)
        }
        Text("›",color=Color(0xffa6e3f2),fontSize=25.sp)
    }
    Box(Modifier.fillMaxWidth(.86f).height(1.dp).background(Color(0x333e7288)))
}
