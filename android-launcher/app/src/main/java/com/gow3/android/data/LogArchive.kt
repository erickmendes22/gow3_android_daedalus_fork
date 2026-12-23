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

    private data class ShaderKey(val kind: String, val shader: String, val vertex: String)
    private data class ShaderWork(
        var ns: Double = 0.0,
        var calls: Double = 0.0,
        var invocations: Double = 0.0,
        val perFrameNs: MutableMap<String, Double> = HashMap(),
    )

    /** Summarizes the per-shader timestamp CSVs without changing or replacing the raw files. */
    private fun workSummary(workDir: File): String? {
        if (!workDir.isDirectory) return null
        val files = workDir.listFiles()?.filter { it.isFile && it.name.matches(Regex("work55-[0-9]+[.]csv")) }
            .orEmpty()
        if (files.isEmpty()) return null
        val shaders = HashMap<ShaderKey, ShaderWork>()
        val frameTotals = HashMap<String, DoubleArray>() // draw VS, draw FS, direct CS, indirect CS
        val fullSizeFsByFrame = HashMap<String, Double>()
        val validFrames = HashSet<String>()
        var validRows = 0L
        var invalidRows = 0L
        files.forEach { file ->
            runCatching {
                file.bufferedReader().useLines { lines ->
                    val iterator = lines.iterator()
                    if (!iterator.hasNext()) return@useLines
                    val columns = iterator.next().split(',').withIndex().associate { it.value to it.index }
                    fun field(row: List<String>, name: String): String = row.getOrNull(columns[name] ?: -1).orEmpty()
                    fun number(row: List<String>, name: String): Double = field(row, name).toDoubleOrNull() ?: 0.0
                    while (iterator.hasNext()) {
                        val row = iterator.next().split(',')
                        if (field(row, "stats_valid") != "1") { invalidRows++; continue }
                        val frame = field(row, "frame")
                        val kind = field(row, "kind")
                        val shader = field(row, "ps_or_cs")
                        val vertex = field(row, "vs")
                        if (frame.isEmpty() || kind.isEmpty() || shader.isEmpty()) continue
                        val vsNs = number(row, "vs_draw_ns")
                        val fsNs = number(row, "fs_draw_ns")
                        val csNs = number(row, "cs_dispatch_ns")
                        val totals = frameTotals.getOrPut(frame) { DoubleArray(4) }
                        when (kind) {
                            "draw", "draw_indirect" -> {
                                totals[0] += vsNs
                                totals[1] += fsNs
                                if (kind == "draw" && field(row, "width") == "1280" && field(row, "height") == "720")
                                    fullSizeFsByFrame[frame] = (fullSizeFsByFrame[frame] ?: 0.0) + fsNs
                            }
                            "dispatch" -> totals[2] += csNs
                            "dispatch_indirect" -> totals[3] += csNs
                        }
                        val measuredNs = when (kind) {
                            "draw" -> fsNs
                            "draw_indirect" -> fsNs + vsNs
                            "dispatch", "dispatch_indirect" -> csNs
                            else -> 0.0
                        }
                        if (measuredNs > 0.0) {
                            val key = ShaderKey(kind, shader, vertex)
                            val work = shaders.getOrPut(key) { ShaderWork() }
                            work.ns += measuredNs
                            work.calls += number(row, "calls")
                            work.invocations += if (kind.startsWith("dispatch")) number(row, "cs_invocations")
                                else number(row, "fs_invocations")
                            work.perFrameNs[frame] = (work.perFrameNs[frame] ?: 0.0) + measuredNs
                        }
                        validRows++
                        validFrames.add(frame)
                    }
                }
            }
        }
        if (validRows == 0L) return null
        fun percentile(values: List<Double>, p: Double): Double {
            if (values.isEmpty()) return 0.0
            val ordered = values.sorted()
            return ordered[((ordered.size - 1) * p).toInt()]
        }
        fun ms(values: List<Double>): String =
            "p50=${"%.3f".format(Locale.US, percentile(values, .50) / 1e6)}ms p90=${"%.3f".format(Locale.US, percentile(values, .90) / 1e6)}ms"
        val drawVs = frameTotals.values.map { it[0] }
        val drawFs = frameTotals.values.map { it[1] }
        val directCs = frameTotals.values.map { it[2] }
        val indirectCs = frameTotals.values.map { it[3] }
        val fullSizeFs = fullSizeFsByFrame.values.filter { it > 0.0 }
        val topFragment = shaders.entries.filter { it.key.kind == "draw" }
            .sortedByDescending { it.value.ns }.take(5)
        val topCompute = shaders.entries.filter { it.key.kind == "dispatch" || it.key.kind == "dispatch_indirect" }
            .sortedByDescending { it.value.ns }.take(5)
        return buildString {
            appendLine("Work55 per-shader timing | validFrames=${validFrames.size} validRows=$validRows invalidRows=$invalidRows")
            appendLine("GPU timestamp sums per frame (command intervals, not wall-frame time) | drawVS ${ms(drawVs)} drawFS ${ms(drawFs)} dispatch ${ms(directCs)} indirectDispatch ${ms(indirectCs)}")
            appendLine("Top fragment shader work | hash,vs,meanMs/frame,p90Ms/frame,meanInvocations/frame")
            topFragment.forEach { (key, value) ->
                val frameNs = value.perFrameNs.values.toList()
                appendLine("${key.shader},${key.vertex},${"%.4f".format(Locale.US, value.ns / validFrames.size / 1e6)},${"%.4f".format(Locale.US, percentile(frameNs, .90) / 1e6)},${"%.0f".format(Locale.US, value.invocations / validFrames.size)}")
            }
            appendLine("Top compute shader work | kind,hash,meanMs/frame,p90Ms/frame,meanInvocations/frame")
            topCompute.forEach { (key, value) ->
                val frameNs = value.perFrameNs.values.toList()
                appendLine("${key.kind},${key.shader},${"%.4f".format(Locale.US, value.ns / validFrames.size / 1e6)},${"%.4f".format(Locale.US, percentile(frameNs, .90) / 1e6)},${"%.0f".format(Locale.US, value.invocations / validFrames.size)}")
            }
            if (fullSizeFs.isNotEmpty()) {
                val estimated = fullSizeFs.map { it * (1.0 - (960.0 * 540.0) / (1280.0 * 720.0)) }
                appendLine("Synthetic scene 720p->540p fragment estimate | 1280x720 FS ${ms(fullSizeFs)}; estimated saved ${ms(estimated)}; cumulative=${"%.2f".format(Locale.US, estimated.sum() / 1e6)}ms/${estimated.size} frames")
                appendLine("Estimate only: pixel-proportional shader work; fixed costs and changed overdraw excluded. Confirm with a same-route 540p run.")
            }
        }
    }

    /** Projects a 512 KiB fault window from the latest complete high-cost stall block. */
    private fun faultWindowSummary(file: File): String? {
        var protectMs: Double? = null
        var protectCalls: Long? = null
        var protectPages: Long? = null
        var latest: Triple<Double, Long, Long>? = null
        val protectTime = Regex("(?:^|, )protect ([0-9]+(?:[.][0-9]+)?)(?:,|$)")
        val protectCount = Regex("protect calls ([0-9]+) [(]([0-9]+) pages[)]")
        file.forEachLine { line ->
            if (line.startsWith("Stall:")) {
                protectMs = null
                protectCalls = null
                protectPages = null
            }
            if (line.startsWith("       ms in:")) {
                protectTime.find(line)?.groupValues?.get(1)?.toDoubleOrNull()?.let { protectMs = it }
            }
            if (line.startsWith("       GPU thread page faults")) {
                protectCount.find(line)?.let { match ->
                    protectCalls = match.groupValues[1].toLongOrNull()
                    protectPages = match.groupValues[2].toLongOrNull()
                }
            }
            val ms = protectMs
            val calls = protectCalls
            val pages = protectPages
            if (ms != null && calls != null && pages != null && calls > 0 && pages > 0) {
                latest = Triple(ms, calls, pages)
            }
        }
        val (observedMs, observedCalls, pages) = latest ?: return null
        // Synthetic sequential 4 KiB stream: one first-write fault per aligned window.
        // The 512 KiB candidate covers 128 tracked pages per fault. Only 25% of the
        // measured protect time is credited to saved fault boundaries as a conservative
        // allowance for page-count work and unrelated protection costs.
        val candidateCalls = (pages + 127L) / 128L
        val avoided = (observedCalls - candidateCalls).coerceAtLeast(0)
        val savedMs = observedMs * 0.25 * avoided / observedCalls
        val basePages = ((pages + 63L) / 64L) * 64L
        val candidatePages = ((pages + 127L) / 128L) * 128L
        val extraDirtyBytes = (candidatePages - basePages).coerceAtLeast(0) * 4096L
        return "Synthetic CPU fault-window estimate | observed protect=${"%.2f".format(Locale.US, observedMs)}ms calls=$observedCalls pages=$pages; 256KiB->512KiB sequential model calls=$observedCalls->$candidateCalls avoided=$avoided; conservative saved=${"%.2f".format(Locale.US, savedMs)}ms/stall; extra dirty coverage=${extraDirtyBytes / 1024}KiB; locality assumption, confirm with same-scene device A/B."
    }

    /** 将整个 [logs] 目录树写入 [target] 的 zip，条目保留 `logs/` 前缀。 */
    // Build on export only. Keep the full native trace alongside this bounded index.
    private fun graphicsSummary(file: File, workDir: File): ByteArray? {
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
        var cpuCoreReports = 0
        var cpuFaultWindowKiB: Long? = null
        var faultWindowReports = 0
        var fusedFaults = 0L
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
                line.startsWith("GOW CPU command-thread sampled core residency:") -> ++cpuCoreReports
                line.startsWith("GOW2018 CPU memory fault window:") ->
                    cpuFaultWindowKiB = Regex("([0-9]+) KiB").find(line)?.groupValues?.get(1)?.toLongOrNull()
                line.startsWith("GOW2018 buffers:") -> {
                    faultWindowReports++
                    Regex("fusedFaults=([0-9]+)").find(line)?.groupValues?.get(1)?.toLongOrNull()?.let { fusedFaults += it }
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
                line.startsWith("GOW CPU command-thread sampled core residency:") ||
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
        val cpuWindowText = cpuFaultWindowKiB?.let { "$it KiB" } ?: "not recorded"
        return buildString {
            appendLine("GOW 2018 | GPU | " + file.name)
            appendLine("Boot | lastStage=$lastStage frameReports=$frameReports lastSrt=$lastShader")
            appendLine("Last log line | $lastLine")
            header.forEach { appendLine(it) }
            appendLine("Shader compilation | indexed=$indexed unresolved=$unresolved missingWords=$wrongSource")
            appendLine(if (cpuCoreReports > 0) "CPU core attribution | sampled command-thread residency reports=$cpuCoreReports; this is not system-wide per-core utilization"
                else "CPU core attribution | unavailable in this run; per-core CPU load was not recorded")
            appendLine("CPU fault-window activation | configured=$cpuWindowText; fused protection-window hits=$fusedFaults across $faultWindowReports buffer reports")
            faultWindowSummary(file)?.let { appendLine(it) }
            appendLine("Native error lines=$errors")
            appendLine("Recent windows | null bindings may be intentional")
            windows.forEach { appendLine(it) }
            appendLine("Samples | missingMask indicates unresolved descriptor words")
            samples.forEach { appendLine(it) }
            workSummary(workDir)?.let { appendLine(it) }
        }.toByteArray(Charsets.UTF_8)
    }

    fun pack(logs: File, target: File, includeGpu: Boolean = false) {
        val root = logs.parentFile ?: throw IllegalStateException("logs has no parent directory")
        ZipOutputStream(target.outputStream().buffered()).use { zip ->
            val summary = runCatching { graphicsSummary(File(logs, "android-game.log"), File(logs, "work55")) }.getOrNull()
            if (summary != null) {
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
                if (relative == "logs/graphics-summary.txt" && summary != null) return@forEach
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
