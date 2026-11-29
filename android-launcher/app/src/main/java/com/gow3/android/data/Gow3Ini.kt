package com.gow3.android.data

import java.io.File

/**
 * gow3.ini 的安全读写器（key=value 行，`#` 注释），与 Java 前端的
 * SettingsDialog.load()/save() 语义一致：整文件重写，保留其他所有行
 * （注释、空行、未修改的键），在原位替换被修改的键，并在末尾追加缺失的键。
 * 写入先写临时文件再原子重命名，因此失败绝不会破坏原文件。这是 launcher
 * 唯一的启动参数持久化通道；游戏（Gow3Settings::Load）、run-gow3.sh 和
 * 游戏内菜单共享同一文件。
 */
internal object Gow3Ini {
    private const val MALI_PROFILE_VERSION = "mali_performance_defaults_v1"
    private const val MALI_READBACK_VERSION = "mali_beta_readback_defaults_v1"

    @Synchronized
    fun applyMaliPerformanceDefaults(path: File, isMali: () -> Boolean): Boolean {
        val existing = read(path)
        val applyGraphics = existing[MALI_PROFILE_VERSION] != "1"
        val applyReadback = existing[MALI_READBACK_VERSION] != "1"
        if ((!applyGraphics && !applyReadback) || !isMali()) return true
        val updates = mutableMapOf<String, String>()
        if (applyGraphics) {
            updates.putAll(mapOf(
                MALI_PROFILE_VERSION to "1",
                "render_resolution" to "360p",
                "restart_unconfirmed" to "0",
                "patch_disable_ssao" to "1",
                "patch_disable_motion_blur" to "1",
                "patch_disable_dof" to "1",
                "patch_disable_bloom" to "1",
                "patch_disable_soft_particles" to "1",
                "disable_dynamic_shadows" to "1",
            ))
        }
        if (applyReadback) {
            // Older Mali builds forced the readback switch off at launch
            // and could write that forced value back to the settings file.
            updates[MALI_READBACK_VERSION] = "1"
            updates["stale_readback"] = "1"
        }
        return write(path, updates)
    }

    /** 将 key=value 行解析为映射；`#` 注释和空行被忽略。文件缺失 -> 返回空映射。 */
    fun read(path: File): Map<String, String> {
        if (!path.isFile) return emptyMap()
        val values = LinkedHashMap<String, String>()
        try {
            path.forEachLine { line ->
                val eq = line.indexOf('=')
                if (eq > 0 && !line.startsWith("#")) {
                    values[line.substring(0, eq).trim()] = line.substring(eq + 1).trim()
                }
            }
        } catch (_: Exception) {
            return emptyMap()
        }
        return values
    }

    /**
     * 应用 `updates` 后整体重写 `path`（被修改的键替换其所在行，缺失的键追加到
     * 末尾；其余行原样保留）。成功返回 true；任何失败都会保持原文件不变并返回 false。
     */
    @Synchronized
    fun write(path: File, updates: Map<String, String>): Boolean {
        val lines = try {
            if (path.exists()) path.readLines(Charsets.UTF_8) else emptyList()
        } catch (_: Exception) {
            return false
        }
        // Home may save a single option before runtime installation. Once the
        // packaged defaults exist, seed missing keys on every write as well.
        val existing = read(path)
        val pending = LinkedHashMap(read(File(path.parentFile, "gow3.default.ini"))
            .filterKeys { it !in existing })
        pending.putAll(updates)
        val out = mutableListOf<String>()
        val written = mutableSetOf<String>()
        for (line in lines) {
            val eq = line.indexOf('=')
            val key = if (eq > 0 && !line.startsWith("#")) line.substring(0, eq).trim() else null
            if (key != null && pending.containsKey(key)) {
                if (written.add(key)) out.add("$key=${pending.getValue(key)}")
            } else {
                out.add(line)
            }
        }
        for ((k, v) in pending) if (k !in written) out.add("$k=$v")
        val temporary = File(path.path + ".tmp")
        return try {
            temporary.parentFile?.mkdirs()
            temporary.writeText(out.joinToString("\n") + "\n", Charsets.UTF_8)
            if (temporary.renameTo(path)) {
                true
            } else {
                temporary.delete()
                false
            }
        } catch (_: Exception) {
            temporary.delete()
            false
        }
    }
}
