package com.gow3.android

import android.Manifest
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.app.AlertDialog
import android.content.res.Configuration
import android.os.Bundle
import android.view.SurfaceHolder
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.core.view.WindowCompat
import com.gow3.android.data.GameFolderManager
import com.gow3.android.data.LanguageManager
import com.gow3.android.data.LogManager
import com.gow3.android.data.SaveManager
import com.gow3.android.data.PkgInstallManager
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import com.gow3.android.ui.LauncherScreen
import com.gow3.android.ui.components.LauncherColors
import com.gow3.android.ui.theme.Gow3LauncherTheme
import java.io.File
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

class MainActivity : ComponentActivity() {
    companion object {
        private const val REQUEST_INITIAL_STORAGE = 1015
    }
    private lateinit var gameFolderManager: GameFolderManager
    private lateinit var saveManager: SaveManager
    private lateinit var logManager: LogManager
    private lateinit var pkgInstallManager: PkgInstallManager
    private val pkgBusy = mutableStateOf(false)
    private val pkgMessage = mutableStateOf<String?>(null)
    private val pkgGeneration = mutableIntStateOf(0)
    private val precompileMessage = mutableStateOf<String?>(null)
    private val precompileExecutor = Executors.newSingleThreadExecutor { task ->
        Thread(task, "GOW2018-offline-pipeline-compile").apply { isDaemon = true }
    }
    @Volatile private var precompileHolder: SurfaceHolder? = null
    @Volatile private var precompileProcess: Process? = null
    private val precompileRunning = mutableStateOf(false)
    @Volatile private var closing = false
    private var offlineCancel: File? = null
    private fun cancelOffline() {
        val signal=offlineCancel ?: return
        if (runCatching { signal.createNewFile() || signal.exists() }.getOrDefault(false)) {
            precompileMessage.value = if (resources.configuration.locales[0].language=="pt")
                "Cancelando preparação…" else "Cancelling preparation…"
        }
    }
    private var offlineOwner: SurfaceHolder? = null

    override fun attachBaseContext(newBase: Context) {
        super.attachBaseContext(applyLanguage(newBase))
    }

    /** 按 LanguageManager 的语言覆盖（或系统语言）为 MainActivity 注入 Locale 配置。 */
    private fun applyLanguage(base: Context): Context {
        val config = Configuration(base.resources.configuration)
        config.setLocale(LanguageManager.resolve(base))
        return base.createConfigurationContext(config)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        ro.cobrabm.fexdroid.Diagnostics.start(this)
        WindowCompat.setDecorFitsSystemWindows(window, true)
        window.statusBarColor = LauncherColors.backgroundTop.toArgbCompat()
        window.navigationBarColor = LauncherColors.backgroundBottom.toArgbCompat()
        window.decorView.systemUiVisibility = 0

        gameFolderManager = GameFolderManager(this)
        saveManager = SaveManager(this)
        logManager = LogManager(this)
        pkgInstallManager = PkgInstallManager(this) { busy, message ->
            if (message != null) ro.cobrabm.fexdroid.Diagnostics.record(this, message)
            pkgBusy.value = busy
            pkgMessage.value = message
            if (!busy) pkgGeneration.intValue += 1
        }
        setContent {
            Gow3LauncherTheme(dynamicColor = false) {
                LauncherScreen(
                    onStartGame = launch@{
                        if (precompileRunning.value || pkgBusy.value) return@launch
                        ro.cobrabm.fexdroid.Diagnostics.record(this, "Start requested. Storage granted=${hasStoragePermission()} game selected=${gameFolderManager.hasGameFolder()}")
                        if (!hasStoragePermission()) {
                            ensureInitialStorage()
                        } else if (gameFolderManager.hasGameFolder()) {
                            startActivity(Intent(this, ro.cobrabm.fexdroid.GameActivity::class.java))
                        } else gameFolderManager.chooseGameFolder()
                    },
                    onChooseGameFolder = { gameFolderManager.chooseGameFolder() },
                    onChooseUpdateFolder = { gameFolderManager.chooseUpdateFolder() },
                    onInstallBasePkg = { pkgInstallManager.pickBasePkg() },
                    onInstallUpdatePkg = { pkgInstallManager.pickUpdatePkg() },
                    pkgInstallBusy = pkgBusy.value,
                    pkgInstallMessage = pkgMessage.value,
                    pkgGeneration = pkgGeneration.intValue,
                    saves = saveManager,
                    logs = logManager,
                    precompileMessage = precompileMessage.value,
                    preparing = precompileRunning.value,
                    onCancelOffline = { cancelOffline() },
                    onPrecompileSurface = { precompileHolder = it },
                    onChangeLanguage = { value ->
                        LanguageManager.set(this, value)
                        recreate()
                    },
                    onPrecompilePipelines = {
                        if (!hasStoragePermission()) {
                            ensureInitialStorage()
                        } else if (gameFolderManager.hasGameFolder()) {
                            startOfflinePipelineCompilation()
                        } else {
                            gameFolderManager.chooseGameFolder()
                        }
                    },
                )
            }
        }
        // The original targetSdk 28 storage permission must come FIRST, before
        // offering PKG installation or folder selection. A settings all-files
        // grant must not replace this runtime permission flow.
        if (savedInstanceState == null || !hasStoragePermission()) {
            window.decorView.post {
                if (!isFinishing && !isDestroyed) {
                    ensureInitialStorage()
                }
            }
        }
    }

    private fun hasStoragePermission(): Boolean =
        checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED &&
            checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED

    private fun ensureInitialStorage() {
        if (!hasStoragePermission()) {
            requestPermissions(arrayOf(Manifest.permission.READ_EXTERNAL_STORAGE,
                Manifest.permission.WRITE_EXTERNAL_STORAGE), REQUEST_INITIAL_STORAGE)
            return
        }
        if (!gameFolderManager.hasGameFolder()) showFirstRunGameSource()
    }

    private fun showFirstRunGameSource() {
        AlertDialog.Builder(this)
            .setTitle(getString(R.string.setup_title))
            .setMessage(getString(R.string.setup_message))
            .setPositiveButton(getString(R.string.pkg_install)) { _, _ -> pkgInstallManager.pickBasePkg() }
            .setNegativeButton(getString(R.string.setup_folder)) { _, _ -> gameFolderManager.chooseGameFolder() }
            .setNeutralButton(android.R.string.cancel, null)
            .setCancelable(true)
            .show()
    }

    /** Compiles cached Vulkan pipelines behind the launcher, without opening GameActivity. */
    private fun startOfflinePipelineCompilation() {
        if (ro.cobrabm.fexdroid.GameActivity.canLoadFromLauncher()) {
            precompileMessage.value = if (resources.configuration.locales[0].language == "pt")
                "Encerre a sessão antes de compilar o cache." else "End the session before compiling the cache."
            return
        }
        if (packageName != "com.daedalus.gow2018") {
            precompileMessage.value = getString(R.string.pipeline_precompile_bionic_required)
            return
        }
        if (precompileRunning.value || pkgBusy.value || closing) return
        val holder = precompileHolder
        if (holder == null || !holder.surface.isValid) {
            precompileMessage.value = getString(R.string.pipeline_precompile_surface_unavailable)
            return
        }
        val signal=File(cacheDir,"gow111-stop-"+java.util.UUID.randomUUID())
        offlineCancel=signal
        window.addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        precompileRunning.value = true
        precompileMessage.value = getString(R.string.pipeline_precompile_starting)
        precompileExecutor.execute {
            val base = File(filesDir, "gow3port")
            val cancelled = java.util.concurrent.atomic.AtomicBoolean(false)
            try {
                ro.cobrabm.fexdroid.RuntimeInstaller.ensure(this, filesDir) { message ->
                    runOnUiThread { if (!isFinishing && !isDestroyed) precompileMessage.value = message }
                }
                val bridgeResult = arrayOf("")
                val bridgeLatch = CountDownLatch(1)
                runOnUiThread {
                    try {
                        if (cancelled.get() || closing || isFinishing || isDestroyed ||
                            holder !== precompileHolder || !holder.surface.isValid) {
                            bridgeResult[0] = getString(R.string.pipeline_precompile_surface_unavailable)
                            return@runOnUiThread
                        }
                        offlineOwner = holder
                        bridgeResult[0] = ro.cobrabm.fexdroid.Gow3Present.start(
                            holder,
                            File(base, "present.sock").absolutePath,
                            getSharedPreferences("gow3", MODE_PRIVATE).getBoolean("android_fullscreen", false),
                        )
                    } catch (error: LinkageError) {
                        offlineOwner = null
                        bridgeResult[0] = error.toString()
                    } catch (error: Exception) {
                        bridgeResult[0] = error.toString()
                    } finally {
                        bridgeLatch.countDown()
                    }
                }
                if (!bridgeLatch.await(10, TimeUnit.SECONDS)) throw IllegalStateException("Display bridge start timed out")
                if (!bridgeResult[0].startsWith("bridge running:")) throw IllegalStateException(bridgeResult[0])
                check(!closing)

                val resultFile = File(filesDir, "diagnostics/pipeline-precompile.result")
                check(!resultFile.exists() || resultFile.delete())
                val logFile = ro.cobrabm.fexdroid.Diagnostics.offlineLog(this)
                ro.cobrabm.fexdroid.Diagnostics.record(this,
                    "Offline pipeline compilation requested from launcher; guest EBOOT will not run")
                val builder = ProcessBuilder("/system/bin/sh", File(base, "run-bionic.sh").absolutePath, "precompile")
                    .redirectErrorStream(true)
                val env = builder.environment()
                env.clear()
                val root = File(filesDir, "rootfs")
                val prefs = getSharedPreferences("gow3", MODE_PRIVATE)
                val gameDir = prefs.getString("game_dir", null)
                val updateDir = prefs.getString("update_dir", null)
                env["PATH"] = "/system/bin"
                env["HOME"] = File(filesDir, "home/gow3port").absolutePath
                env["LANG"] = "C.UTF-8"
                env["TMPDIR"] = File(base, "tmp").absolutePath
                env["XDG_RUNTIME_DIR"] = File(base, "tmp").absolutePath
                env["FXD_FILES"] = filesDir.absolutePath
                env["FXD_ROOT"] = root.absolutePath
                env["GOW111_CANCEL"] = signal.absolutePath
                env["GOW3_ANDROID_INPUT"] = "1"
                env["GOW3_LANGUAGE"] = if (prefs.getString("language", "en") == "pt")
                    com.gow3.android.data.GameSfo.portugueseLanguage(gameDir, updateDir) else "1"
                if (gameDir != null) env["GOW3_GAME_DIR"] = gameDir
                if (updateDir != null) env["GOW3_PATCH_DIR"] = updateDir
                ro.cobrabm.fexdroid.GpuDriverManager.configureEnvironment(this, env)
                env["GOW3_SCREEN_W"] = "1280"
                env["GOW3_SCREEN_H"] = "720"
                env["GOW3_PRESENT_SOCKET"] = File(base, "present.sock").absolutePath
                env["GOW3_DISPLAY_HZ"] = windowManager.defaultDisplay.refreshRate.toInt().coerceAtLeast(30).toString()
                env["GOW2018_CAPTURE_DIR"] = File(ro.cobrabm.fexdroid.Diagnostics.directory(this), "gpu-capture").absolutePath
                env["LD_LIBRARY_PATH"] = File(base, "arm64/lib").absolutePath + ":" + File(base, "arm64/python/lib").absolutePath
                File(base, "tmp").mkdirs()
                check(!closing)
                val process = builder.start()
                precompileProcess = process
                check(!closing)
                logFile.bufferedWriter(Charsets.UTF_8).use { output ->
                    process.inputStream.bufferedReader(Charsets.UTF_8).useLines { lines ->
                        val portuguese=resources.configuration.locales[0].language=="pt"
                        lines.forEach { line ->
                            output.write(line)
                            output.newLine()
                            if (line.startsWith("GOW111 offline ")) {
                                output.flush()
                                val count=line.substringAfterLast(' ')
                                val text=when {
                                    line.contains(" progress ") -> if (portuguese) "Preparando pipelines · $count" else "Preparing pipelines · $count"
                                    line.contains(" finishing ") -> if (portuguese) "Finalizando cache · $count" else "Finishing cache · $count"
                                    else -> if (portuguese) "Preparando o renderizador…" else "Preparing the renderer…"
                                }
                                runOnUiThread {
                                    if (!closing && offlineCancel===signal && !signal.exists()) precompileMessage.value=text
                                }
                            }
                        }
                    }
                }
                val exit = process.waitFor()
                precompileProcess = null
                val pt = resources.configuration.locales[0].language == "pt"
                val message = when (exit) {
                    0, 5 -> readPipelinePrecompileResult(resultFile, exit).ifEmpty {
                        if (pt) "Sem relatório válido. Verifique o log de cache."
                        else "Missing or invalid cache report. Check the cache log."
                    }
                    79 -> if (pt) "Preparação interrompida após 90 s sem progresso. Consulte o log offline."
                        else "Stopped after 90 seconds without progress. Check the offline log."
                    80 -> if (pt) "Preparação cancelada." else "Preparation cancelled."
                    78 -> if (pt) "O modo sem cache está ativo. Desative a recuperação sem cache e inicie o jogo antes de preparar."
                        else "Cache bypass is active. Disable cache bypass and run the game before preparing."
                    else -> getString(R.string.pipeline_precompile_failed_count, exit)
                }
                ro.cobrabm.fexdroid.Diagnostics.record(this, "Offline pipeline compilation exit=$exit $message")
                runOnUiThread { if (!isFinishing && !isDestroyed) precompileMessage.value = message }
            } catch (error: Exception) {
                val message = getString(R.string.pipeline_precompile_failed_detail, error.message ?: error.javaClass.simpleName)
                ro.cobrabm.fexdroid.Diagnostics.record(this, "Offline pipeline compilation error: $error")
                runOnUiThread { if (!isFinishing && !isDestroyed) precompileMessage.value = message }
            } finally {
                cancelled.set(true)
                precompileProcess?.destroyForcibly()
                precompileProcess = null
                runOnUiThread {
                    offlineOwner?.let { ro.cobrabm.fexdroid.Gow3Present.stopIfAttached(it) }
                    offlineOwner = null
                    window.clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                    if (!closing) signal.delete()
                    offlineCancel=null
                    precompileRunning.value = false
                }
            }
        }
    }

    private fun readPipelinePrecompileResult(file: File, exit: Int): String {
        if (!file.isFile) return ""
        val values = file.readLines().associate { line ->
            val separator = line.indexOf('=')
            if (separator <= 0) "" to "" else line.substring(0, separator) to line.substring(separator + 1)
        }
        val loaded = values["loaded"]?.toLongOrNull() ?: return ""
        val total = values["total"]?.toLongOrNull() ?: return ""
        if (loaded < 0 || loaded > total) return ""
        if ((exit == 0) != (values["status"] == "complete")) return ""
        if (exit == 0 && (total == 0L || loaded != total)) return ""
        val gcn = values["wad_gcn"]?.toIntOrNull() ?: 0
        if (exit == 0 && gcn > 0) {
            val host = values["host_only"] == "1"
            return if (resources.configuration.locales[0].language == "pt") {
                val kind = if (host) "do renderizador. As cenas ainda precisam do estado de desenho" else "do cache"
                "$gcn shaders pré-decodificados dos arquivos do jogo. $loaded pipelines $kind."
            } else {
                val kind = if (host) "renderer pipelines. Scenes still need draw state" else "cached pipelines"
                "$gcn shaders predecoded from game files. $loaded $kind."
            }
        }
        if (exit == 0 && values["host_only"] == "1") {
            return if (resources.configuration.locales[0].language == "pt")
                "Renderizador preparado ($loaded). O jogo ainda não registrou pipelines de cenas."
            else "Renderer prepared ($loaded). No scene pipelines recorded yet."
        }
        return when (values["status"]) {
            "save-failed" -> if (resources.configuration.locales[0].language == "pt")
                "Os pipelines foram preparados, mas o cache do driver não foi salvo."
                else "Pipelines were prepared but the driver cache was not saved."
            "complete" -> getString(R.string.pipeline_precompile_complete_count, loaded.toString(), total.toString())
            "partial" -> if (resources.configuration.locales[0].language == "pt")
                "Preparação parcial ($loaded/$total). Cache anterior preservado."
                else "Partial preparation ($loaded/$total). Previous cache retained."
            "empty-or-incompatible" -> getString(R.string.pipeline_precompile_empty)
            else -> ""
        }
    }

    @Deprecated("Legacy Activity Result API is required by this target SDK flow")
    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQUEST_INITIAL_STORAGE) {
            if (hasStoragePermission()) {
                ensureInitialStorage()
            } else {
                AlertDialog.Builder(this)
                    .setTitle(getString(R.string.storage_permission_title))
                    .setMessage(getString(R.string.storage_permission_message))
                    .setPositiveButton(getString(R.string.choose_again)) { _, _ -> ensureInitialStorage() }
                    .setNegativeButton(getString(R.string.dialog_ok), null)
                    .show()
            }
            return
        }
        gameFolderManager.onPermissionResult(requestCode, grantResults)
        pkgInstallManager.onPermissionResult(requestCode, grantResults)
    }

    @Deprecated("Legacy Activity Result API is required by this target SDK flow")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (saveManager.onActivityResult(requestCode, resultCode, data)) return
        if (logManager.onActivityResult(requestCode, resultCode, data)) return
        if (pkgInstallManager.onPickerResult(requestCode, resultCode, data)) return
        gameFolderManager.onFolderResult(requestCode, resultCode, data)
    }

    override fun onDestroy() {
        closing = true
        cancelOffline()
        precompileProcess?.destroyForcibly()
        precompileExecutor.shutdownNow()
        offlineOwner?.let { ro.cobrabm.fexdroid.Gow3Present.stopIfAttached(it) }
        offlineOwner = null
        super.onDestroy()
    }
}

private fun androidx.compose.ui.graphics.Color.toArgbCompat(): Int =
    android.graphics.Color.argb(
        (alpha * 255).toInt(),
        (red * 255).toInt(),
        (green * 255).toInt(),
        (blue * 255).toInt(),
    )
