package com.gow3.android.data

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.provider.OpenableColumns
import com.gow3.android.R
import java.io.File
import java.io.FileInputStream

/** 一次日志导出尝试的结果。Cancelled 表示用户在文件选择器中退出了。 */
internal sealed class LogResult {
    data class Success(val message: String) : LogResult()
    object Cancelled : LogResult()
    data class Failed(val message: String) : LogResult()
}

/**
 * 负责 God of War (2018) 运行时日志：将 `logs/` 目录树（例如 GameActivity 写入的
 * `android-game.log`）导出为玩家通过 Storage Access Framework 选择的 `.zip`。
 * 只读取 `filesDir/gow3port/logs`；运行时、gow3.ini、运行时安装、存档和游戏文件
 * 绝不被修改。导出是只读快照，因此导出期间运行游戏只会捕获当时已刷盘的字节。
 */
internal class LogManager(private val activity: Activity) {

    companion object {
        /** 区别于 GameFolderManager 的 1001/1002 和 SaveManager 的 1004/1005。 */
        const val REQUEST_EXPORT = 1006
        private const val DEFAULT_EXPORT_NAME = "GOW2018-Logs"
    }

    /** 由 [launchExport] 设置，由 [onActivityResult] 消费。 */
    private var pending: ((LogResult) -> Unit)? = null

    /** launcher 的运行时日志目录，即 GameActivity 写入 `android-game.log` 的目录。 */
    fun logsDir(): File = ro.cobrabm.fexdroid.Diagnostics.directory(activity)

    /**
     * 打开系统“另存为”选择器。当没有日志时，立即以失败调用 [onResult]，且不显示
     * 选择器。其他情况下，结果通过 activity 的 legacy 回调经由 [onActivityResult] 到达。
     */
    fun exportFromGame() {
        launchExport { result ->
            val text = when (result) {
                is LogResult.Success -> result.message
                is LogResult.Failed -> result.message
                LogResult.Cancelled -> return@launchExport
            }
            android.widget.Toast.makeText(activity, text, android.widget.Toast.LENGTH_LONG).show()
        }
    }

    private var captureChoice: String? = null

    fun launchExport(onResult: (LogResult) -> Unit) {
        val dir = File(logsDir(), "gpu-capture")
        val token = runCatching { File(dir, "capture.pending").readText() }.getOrNull()
        if (token.isNullOrBlank() || File(dir, "complete.txt").length() == 0L) {
            openExport(null, onResult)
            return
        }
        val pt = activity.resources.configuration.locales[0].language == "pt"
        android.app.AlertDialog.Builder(activity)
            .setTitle(if (pt) "Incluir a captura da GPU?" else "Include the GPU capture?")
            .setNegativeButton(if (pt) "Só logs" else "Logs only") { _, _ -> openExport(null, onResult) }
            .setPositiveButton(if (pt) "Incluir captura" else "Include capture") { _, _ -> openExport(token, onResult) }
            .setOnCancelListener { onResult(LogResult.Cancelled) }
            .show()
    }

    private fun openExport(token: String?, onResult: (LogResult) -> Unit) {
        captureChoice = token
        ro.cobrabm.fexdroid.Diagnostics.record(activity, "Log export requested")
        if (!LogArchive.hasLogs(logsDir())) {
            onResult(LogResult.Failed(activity.getString(R.string.log_no_logs)))
            return
        }
        val intent = Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "application/zip"
            putExtra(Intent.EXTRA_TITLE, "$DEFAULT_EXPORT_NAME-${LogArchive.stamp()}.zip")
        }
        pending = onResult
        try {
            activity.startActivityForResult(intent, REQUEST_EXPORT)
        } catch (ex: Exception) {
            pending = null
            onResult(LogResult.Failed(activity.getString(R.string.no_file_picker_fmt, ex.message ?: activity.getString(R.string.unknown_error))))
        }
    }

    /** @return 当请求属于我们且已被消费时返回 true。 */
    fun onActivityResult(requestCode: Int, resultCode: Int, intent: Intent?): Boolean {
        if (requestCode != REQUEST_EXPORT) return false
        val token = captureChoice
        captureChoice = null
        val callback = pending
        pending = null

        val uri = intent?.data
        if (resultCode != Activity.RESULT_OK || uri == null) {
            callback?.invoke(LogResult.Cancelled)
            return true
        }
        Thread {
            val result = exportTo(uri, token)
            activity.runOnUiThread { callback?.invoke(result) }
        }.start()
        return true
    }

    /**
     * 先把日志目录树打包成临时 zip（SAF 流不可 seek），再复制到选择器返回的 URI。
     * 无论成功或失败，临时文件始终会被删除。
     */
    private fun exportTo(uri: Uri, token: String?): LogResult {
        val logs = logsDir()
        if (!LogArchive.hasLogs(logs)) return LogResult.Failed(activity.getString(R.string.log_no_logs))
        val temporary = File(activity.cacheDir, "gow2018-${System.nanoTime()}.zip")
        return try {
            val marker = File(logs, "gpu-capture/capture.pending")
            if (token != null) check(marker.readText() == token)
            ro.cobrabm.fexdroid.Diagnostics.exportState(activity)
            LogArchive.pack(logs, temporary, token != null)
            if (token != null) check(marker.readText() == token)
            val output = activity.contentResolver.openOutputStream(uri)
                ?: return LogResult.Failed(activity.getString(R.string.log_write_failed))
            output.use { out ->
                FileInputStream(temporary).use { it.copyTo(out) }
            }
            if (token != null && runCatching { marker.readText() }.getOrNull() == token) marker.delete()
            LogResult.Success(activity.getString(R.string.log_exported_fmt, displayName(uri) ?: activity.getString(R.string.selected_location)))
        } catch (ex: Exception) {
            LogResult.Failed(activity.getString(R.string.log_export_failed_fmt, ex.message ?: activity.getString(R.string.unknown_error)))
        } finally {
            temporary.delete()
        }
    }

    /** Provider 的显示名称，回退到 URI 的最后一段。 */
    private fun displayName(uri: Uri): String? {
        try {
            activity.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
                val column = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (column >= 0 && cursor.moveToFirst()) {
                    val name = cursor.getString(column)
                    if (!name.isNullOrEmpty()) return name
                }
            }
        } catch (_: Exception) {
            // 回退到 URI 段。
        }
        val segment = uri.lastPathSegment ?: return null
        return segment.substringAfterLast('/').takeIf { it.isNotEmpty() }
    }
}