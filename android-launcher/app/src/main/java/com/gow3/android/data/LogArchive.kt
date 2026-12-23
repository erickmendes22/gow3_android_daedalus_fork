package com.gow3.android.data

import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

/**
 * 纯日志归档逻辑：将 launcher 运行时的 `logs/` 目录树打包成 `.zip`，条目保留
 * `logs/` 前缀（例如 `logs/android-game.log`）。
 *
 * 保持不依赖 Android，以便宿主端 JVM 测试可以直接验证它，与 [SaveArchive]
 * 思路一致。导出是只读的：日志目录树绝不会被修改、截断或删除，只对打包时
 * 已存在于磁盘上的文件做快照。
 */
internal object LogArchive {

    private const val ROOT = "logs"

    /** 当目录中至少含一个日志文件时为 true。 */
    fun hasLogs(logs: File): Boolean =
        logs.isDirectory && logs.walkTopDown().any { it.isFile }

    /** `yyyyMMdd-HHmmss`，与存档导出使用相同的时间戳格式。 */
    fun stamp(now: Date = Date()): String = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(now)

    /** 将整个 [logs] 目录树写入 [target] 的 zip，条目保留 `logs/` 前缀。 */
    // Build on export only. Keep the full native trace alongside this bounded index.
    private fun graphicsSummary(file: File): ByteArray? {
        if (!file.isFile) return null
        val header = linkedSetOf<String>()
        val samples = linkedSetOf<String>()
        val windows = java.util.ArrayDeque<String>()
        var unresolved = 0L
        var indexed = 0L
        var wrongSource = 0L
        var errors = 0L
        var seen = false
        var frameReports = 0
        var lastShader = "none"
        var lastStage = "launch"
        var lastLine = ""
        val counts = Regex("indexed=([0-9]+) unresolved=([0-9]+)")
        file.forEachLine { line ->
            if (line.isNotBlank()) lastLine = line.take(220)
            when {
                line.startsWith("GOW 2018 | ") -> lastStage = line.take(100)
                line.startsWith("GOW2018 CUSA") -> lastStage = "eboot checked"
                line.startsWith("Runtime: SystemService: splash screen hidden") -> lastStage = "splash hidden"
                line.startsWith("GOW2018 SRT: hash=") -> {
                    lastShader = line.substringAfter("hash=").substringBefore(' ').take(20)
                    if (frameReports == 0) lastStage = "shader processing"
                }
                line.startsWith("Frame stats:") -> {
                    ++frameReports
                    lastStage = "frame statistics"
                }
                line.startsWith("Host fault") || line.startsWith("Guest fault") || line.startsWith("STOP:") -> lastStage = "runtime fault or stop"
            }
            when {
                line.startsWith("GOW49 ") || line.startsWith("GOW48 ") || line.startsWith("GOW47 ") || line.startsWith("GOW2018 effects:") || line.startsWith("GOW2018 DMA:") || line.startsWith("GOW2018 GPU: dynamic constants=") || line.startsWith("GOW2018 profile:") -> {
                    seen = true
                    header.add(line.take(300))
                }
                line.startsWith("Bachata S4 ") || line.startsWith("GOW2018 CUSA") ||
                line.startsWith("Bionic: driver=") || line.startsWith("Vulkan: Adreno") ||
                line.startsWith("Pipeline warm-up: ") -> if (header.size < 16) header.add(line.take(300))
                line.startsWith("GOW2018 SRT:") -> {
                    counts.find(line)?.let { m ->
                        indexed += m.groupValues[1].toLong()
                        val missed = m.groupValues[2].toLong()
                        unresolved += missed
                        if (missed > 0 && samples.size < 320) samples.add(line.take(300))
                    }
                }
                (line.startsWith("GOW2018 bind:") || line.startsWith("GOW2018 table:") || line.startsWith("GOW2018 tables:") || line.startsWith("GOW2018 rejected:")) && samples.size < 640 -> samples.add(line.take(300))
                line.startsWith("GOW2018 buffers") || line.startsWith("Wait profile:") || line.startsWith("GPU: deferred image") ||
                line.startsWith("GOW63 ") || line.startsWith("GOW62 ") || line.startsWith("GOW2018 stability:") || line.contains("<Critical>") ||
                line.startsWith("Failed allocating image") ||
                line.startsWith("GOW2018 capture:") || line.startsWith("GOW2018 swizzle:") ||
                line.startsWith("GOW2018: PRT guard") || line.startsWith("GOW2018: sparse map rejected") ||
                line.startsWith("GOW2018: batch failure") || line.startsWith("GOW2018: sparse mapping") ||
                line.startsWith("Exit ") || line.startsWith("GOW2018 window:") || line.startsWith("Frame stats:") ||
                line.startsWith("Host fault") || line.startsWith("Guest fault") || line.startsWith("STOP:") -> {
                    if (windows.size == 80) windows.removeFirst()
                    windows.addLast(line.take(420))
                }
                line.contains("Sharp source was not flatenned") -> wrongSource++
            }
            if (line.contains("<Error>") || line.contains("<Critical>")) errors++
        }
        if (!seen) return null
        return buildString {
            appendLine("GOW 2018 | GPU | " + file.name)
            appendLine("Boot | lastStage=$lastStage frameReports=$frameReports lastSrt=$lastShader")
            appendLine("Last log line | $lastLine")
            header.forEach { appendLine(it) }
            appendLine("Shader compilation | indexed=$indexed unresolved=$unresolved missingWords=$wrongSource")
            appendLine("Native error lines=$errors")
            appendLine("Recent windows | null bindings may be intentional")
            windows.forEach { appendLine(it) }
            appendLine("Samples | missingMask indicates unresolved descriptor words")
            samples.forEach { appendLine(it) }
        }.toByteArray(Charsets.UTF_8)
    }

    fun pack(logs: File, target: File, includeGpu: Boolean = false) {
        val root = logs.parentFile ?: throw IllegalStateException("logs has no parent directory")
        ZipOutputStream(target.outputStream().buffered()).use { zip ->
            val summary = runCatching { graphicsSummary(File(logs, "android-game.log")) }.getOrNull()
            if (summary != null && !File(logs, "graphics-summary.txt").exists()) {
                zip.putNextEntry(ZipEntry("logs/graphics-summary.txt"))
                zip.write(summary)
                zip.closeEntry()
            }
            val inventory = (if (includeGpu) listOf("gpu-capture") else emptyList()).mapNotNull { name ->
                val dir = File(logs, name)
                if (!dir.isDirectory) return@mapNotNull null
                val grids = dir.listFiles()?.count { it.name.endsWith(".raw") && it.length() > 0 } ?: 0
                val complete = File(dir, "complete.txt").takeIf { it.isFile }?.readText()?.trim() ?: "pending"
                "$name raw=$grids $complete traceBytes=${File(dir, "passes.txt").length()}"
            }
            if (inventory.isNotEmpty()) {
                zip.putNextEntry(ZipEntry("logs/capture-inventory.txt"))
                zip.write(inventory.joinToString("\n").toByteArray())
                zip.closeEntry()
            }
            val shaders = File(root, "r49-shaders")
            if (File(shaders, "include").isFile) {
                val selected = Regex("([a-f0-9]{16}-[0-9]{1,20}[.]spv|window-[0-9]{1,2}[.]csv)")
                shaders.listFiles()?.filter { it.isFile && it.name.matches(selected) && it.length() in 1L..8388608L }
                    ?.forEach { shader ->
                        zip.putNextEntry(ZipEntry("logs/shaders-r49/${shader.name}"))
                        shader.inputStream().use { it.copyTo(zip) }
                        zip.closeEntry()
                    }
            }
            logs.walkTopDown().onEnter { dir ->
                dir == logs || !dir.name.startsWith("gpu-capture") ||
                    (includeGpu && dir == File(logs, "gpu-capture"))
            }.forEach { file ->
                if (file.name in setOf("capture-inventory.txt", "capture.pending", "request")) return@forEach
                val relative = file.relativeTo(root).invariantSeparatorsPath
                if (file.isDirectory) {
                    zip.putNextEntry(ZipEntry("$relative/"))
                    zip.closeEntry()
                } else {
                    zip.putNextEntry(ZipEntry(relative))
                    file.inputStream().use { it.copyTo(zip) }
                    zip.closeEntry()
                }
            }
        }
    }
}
