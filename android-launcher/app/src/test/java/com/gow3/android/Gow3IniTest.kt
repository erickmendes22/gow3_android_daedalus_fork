package com.gow3.android

import org.junit.Test
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import com.gow3.android.data.Gow3Ini
import java.io.File

class Gow3IniTest {

    private fun tempDir(): File {
        val dir = java.nio.file.Files.createTempDirectory("gow3ini-test").toFile()
        dir.deleteOnExit()
        return dir
    }

    @Test
    fun `Mali update migrates 720p once and lets the user change it later`() {
        val file = File(tempDir(), "gow3.ini")
        file.writeText("render_resolution=540p\nrender_resolution=720p\npatch_disable_bloom=0\nfps_limit=30\nrestart_unconfirmed=1\n")

        assertTrue(Gow3Ini.applyMaliPerformanceDefaults(file) { true })
        val migrated = Gow3Ini.read(file)
        assertEquals("360p", migrated["render_resolution"])
        assertEquals("30", migrated["fps_limit"])
        assertEquals("0", migrated["restart_unconfirmed"])
        for (key in listOf("patch_disable_ssao", "patch_disable_motion_blur", "patch_disable_dof",
            "patch_disable_bloom", "patch_disable_soft_particles", "disable_dynamic_shadows")) {
            assertEquals("1", migrated[key])
        }

        assertTrue(Gow3Ini.write(file, mapOf("render_resolution" to "720p", "patch_disable_bloom" to "0")))
        assertTrue(Gow3Ini.applyMaliPerformanceDefaults(file) { error("already migrated") })
        assertEquals("720p", Gow3Ini.read(file)["render_resolution"])
        assertEquals("0", Gow3Ini.read(file)["patch_disable_bloom"])
    }

    @Test
    fun `Mali defaults seed a fresh installation and skip other GPUs`() {
        val file = File(tempDir(), "gow3.ini")
        assertTrue(Gow3Ini.applyMaliPerformanceDefaults(file) { false })
        assertFalse(file.exists())
        assertTrue(Gow3Ini.applyMaliPerformanceDefaults(file) { true })
        assertEquals("360p", Gow3Ini.read(file)["render_resolution"])
        assertEquals("1", Gow3Ini.read(file)["stale_readback"])
    }

    @Test
    fun `Mali upgrade enables Beta readback once and preserves current graphics choices`() {
        val file = File(tempDir(), "gow3.ini")
        file.writeText("mali_performance_defaults_v1=1\nrender_resolution=540p\npatch_disable_bloom=0\nstale_readback=0\n")
        assertTrue(Gow3Ini.applyMaliPerformanceDefaults(file) { true })
        val migrated = Gow3Ini.read(file)
        assertEquals("540p", migrated["render_resolution"])
        assertEquals("0", migrated["patch_disable_bloom"])
        assertEquals("1", migrated["stale_readback"])

        assertTrue(Gow3Ini.write(file, mapOf("stale_readback" to "0")))
        assertTrue(Gow3Ini.applyMaliPerformanceDefaults(file) { error("already migrated") })
        assertEquals("0", Gow3Ini.read(file)["stale_readback"])
    }

    @Test
    fun `read parses keys and ignores comments and blanks`() {
        val file = File(tempDir(), "gow3.ini")
        file.writeText(
            "# gow3 settings\n\n" +
                "upscaler=fsr3\n" +
                "fps_limit = 60\n" +
                "# a comment line\n" +
                "skip_intro=0\n",
        )
        val values = Gow3Ini.read(file)
        assertEquals(3, values.size)
        assertEquals("fsr3", values["upscaler"])
        assertEquals("60", values["fps_limit"])
        assertEquals("0", values["skip_intro"])
    }

    @Test
    fun `read returns empty map for missing file`() {
        val values = Gow3Ini.read(File(tempDir(), "does-not-exist.ini"))
        assertTrue(values.isEmpty())
    }

    @Test
    fun `write replaces existing key in place and keeps other lines`() {
        val dir = tempDir()
        val file = File(dir, "gow3.ini")
        file.writeText("# header\nupscaler=fsr3\nfps_limit=60\n\nskip_intro=0\n")
        val ok = Gow3Ini.write(file, mapOf("fps_limit" to "0"))
        assertTrue(ok)
        val content = file.readText()
        assertEquals("# header\nupscaler=fsr3\nfps_limit=0\n\nskip_intro=0\n", content)
    }

    @Test
    fun `write appends missing keys at the end`() {
        val dir = tempDir()
        val file = File(dir, "gow3.ini")
        file.writeText("upscaler=fsr3\n")
        val ok = Gow3Ini.write(file, mapOf("debug_camera" to "1", "skip_intro" to "1"))
        assertTrue(ok)
        assertEquals("upscaler=fsr3\ndebug_camera=1\nskip_intro=1\n", file.readText())
    }

    @Test
    fun `write preserves comments and blank lines`() {
        val dir = tempDir()
        val file = File(dir, "gow3.ini")
        file.writeText("# keep me\nupscaler=fsr3\n\n# and me\nfps_limit=60\n")
        val ok = Gow3Ini.write(file, mapOf("upscaler" to "off"))
        assertTrue(ok)
        assertEquals("# keep me\nupscaler=off\n\n# and me\nfps_limit=60\n", file.readText())
    }

    @Test
    fun `write leaves original untouched when temp write fails`() {
        val dir = tempDir()
        val file = File(dir, "gow3.ini")
        file.writeText("upscaler=fsr3\nfps_limit=60\n")
        // 让临时路径不可写：用目录占据它，使临时写入失败。
        val tmp = File(dir, "gow3.ini.tmp")
        assertTrue(tmp.mkdir())
        val ok = Gow3Ini.write(file, mapOf("fps_limit" to "0"))
        assertFalse(ok)
        assertEquals("upscaler=fsr3\nfps_limit=60\n", file.readText())
    }

    @Test
    fun `write creates missing parent directory`() {
        val dir = tempDir()
        val nested = File(dir, "gow3port")
        val file = File(nested, "gow3.ini")
        val ok = Gow3Ini.write(file, mapOf("upscaler" to "fsr3"))
        assertTrue(ok)
        assertEquals("upscaler=fsr3\n", file.readText())
    }
    @Test
    fun `write fills packaged defaults without resetting choices`() {
        val dir = tempDir()
        File(dir, "gow3.default.ini").writeText(
            "render_resolution=720p\nengine_fps=120\nframes_queued=2\n")
        val file = File(dir, "gow3.ini")
        file.writeText("# user settings\nengine_fps=240\ncustom_key=keep\n")
        assertTrue(Gow3Ini.write(file, mapOf("show_fps" to "1")))
        val values = Gow3Ini.read(file)
        assertEquals("720p", values["render_resolution"])
        assertEquals("240", values["engine_fps"])
        assertEquals("2", values["frames_queued"])
        assertEquals("keep", values["custom_key"])
        val first = file.readText()
        assertTrue(first.startsWith("# user settings\n"))
        assertTrue(Gow3Ini.write(file, mapOf("show_fps" to "1")))
        assertEquals(first, file.readText())
        assertTrue(Gow3Ini.write(file, mapOf("render_resolution" to "480p")))
        assertEquals("480p", Gow3Ini.read(file)["render_resolution"])
    }

}
