package com.gow3.android

import com.gow3.android.data.LogArchive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.util.zip.ZipInputStream

class LogArchiveTest {

    private fun tempDir(): File {
        val dir = java.nio.file.Files.createTempDirectory("logarchive-test").toFile()
        dir.deleteOnExit()
        return dir
    }

    private fun makeLogs(root: File): File {
        val logs = File(root, "logs").apply { mkdirs() }
        File(logs, "android-game.log").writeText("Texture integrity: title=CUSA01623\n")
        val nested = File(logs, "turnip").apply { mkdirs() }
        File(nested, "driver.log").writeText("turnip main\n")
        return logs
    }

    private fun zipEntries(zip: File): Map<String, String> {
        val entries = HashMap<String, String>()
        ZipInputStream(zip.inputStream()).use { stream ->
            while (true) {
                val entry = stream.nextEntry ?: break
                if (entry.isDirectory) continue
                entries[entry.name] = stream.readBytes().toString(Charsets.UTF_8)
            }
        }
        return entries
    }

    private fun listFiles(dir: File): Map<String, String> {
        val root = dir.parentFile ?: dir
        return dir.walkTopDown().filter { it.isFile }
            .associate { it.relativeTo(root).invariantSeparatorsPath to it.readText() }
    }

    @Test
    fun `hasLogs is true for a non-empty logs tree`() {
        assertTrue(LogArchive.hasLogs(makeLogs(tempDir())))
    }

    @Test
    fun `hasLogs is false for missing and empty directories`() {
        val dir = tempDir()
        assertFalse(LogArchive.hasLogs(File(dir, "missing")))
        File(dir, "logs").mkdirs()
        assertFalse(LogArchive.hasLogs(File(dir, "logs")))
    }

    @Test
    fun `pack round-trips the logs tree contents`() {
        val dir = tempDir()
        val logs = makeLogs(dir)
        val zip = File(dir, "export.zip")
        LogArchive.pack(logs, zip)
        assertTrue(zip.isFile)
        assertEquals(listFiles(logs), zipEntries(zip))
    }

    @Test
    fun `pack keeps the logs prefix on every entry`() {
        val dir = tempDir()
        val zip = File(dir, "export.zip")
        LogArchive.pack(makeLogs(dir), zip)
        val entries = zipEntries(zip).keys
        assertTrue(entries.contains("logs/android-game.log"))
        assertTrue(entries.contains("logs/turnip/driver.log"))
        assertTrue(entries.all { it.startsWith("logs/") })
    }

    @Test
    fun `pack does not modify the source log files`() {
        val dir = tempDir()
        val logs = makeLogs(dir)
        val before = listFiles(logs)
        LogArchive.pack(logs, File(dir, "export.zip"))
        assertEquals(before, listFiles(logs))
    }

    @Test
    fun `graphics summary ranks valid shader timings and does not infer GPU savings from resolution`() {
        val dir = tempDir()
        val logs = makeLogs(dir)
        File(logs, "android-game.log").writeText(
            "GOW2018 profile: test\n" +
                "GOW2018 CPU memory fault window: 512 KiB\n" +
                "GOW2018 buffers: id=45 fusedFaults=22770\n" +
                "Stall: 50.0 ms frame; waits: readback 0.0 ms\n" +
                "       ms in: resident 0.0, protect 51.0, image create 0.0\n" +
                "       GPU thread page faults 0 (process 14), protection faults 0; protect calls 236 (25052 pages)\n"
        )
        val work = File(logs, "work55").apply { mkdirs() }
        val header = "frame,start_mono_us,kind,ps_or_cs,vs,targets,width,height,local_x,local_y,local_z,calls,zero_ticks,ns,stats_valid,ia_vertices,ia_primitives,vs_invocations,fs_invocations,cs_invocations,zero_work,groups,invalid_group_calls,direct_requested_groups,ns_per_vs,ns_per_fs,ns_per_cs,ns_per_group,zero_work_ns,work_without_ticks,timed_vs,timed_fs,timed_cs,timed_groups,vs_draw_ns,fs_draw_ns,cs_dispatch_ns"
        File(work, "work55-0.csv").writeText(
            "$header\n" +
                "1,1,draw,00000000000000aa,0000000000000001,5,1280,720,0,0,0,10,0,4000000,1,1000,500,1000,100000,0,0,,,,0,40,0,,0,0,1000,100000,0,,0,4000000,0\n" +
                "1,1,dispatch,00000000000000cc,0000000000000000,0,1280,720,8,8,1,2,0,800000,1,0,0,0,0,4096,0,64,0,64,,,,12500,0,0,0,0,4096,64,0,0,800000\n" +
                "2,2,draw,00000000000000aa,0000000000000001,5,1280,720,0,0,0,8,0,2000000,1,900,450,900,50000,0,0,,,,0,40,0,,0,0,900,50000,0,,0,2000000,0\n" +
                "2,2,draw,00000000000000bb,0000000000000002,1,640,360,0,0,0,1,0,900000,0,1,1,1,1000,0,0,,,,0,900,0,,0,0,1,1000,0,,0,900000,0\n"
        )
        File(logs, "graphics-summary.txt").writeText("stale summary\n")
        val zip = File(dir, "summary.zip")
        LogArchive.pack(logs, zip)
        val entries = zipEntries(zip)
        val summary = entries.getValue("logs/graphics-summary.txt")
        assertTrue(summary.contains("Work55 per-shader timing | validFrames=2 validRows=3 invalidRows=1"))
        assertTrue(summary.contains("00000000000000aa"))
        assertTrue(summary.contains("GPU savings vs baseline | not estimated"))
        assertTrue(summary.contains("resolution unchanged"))
        assertFalse(summary.contains("720p->540p"))
        assertTrue(summary.contains("Synthetic CPU fault-window estimate"))
        assertTrue(summary.contains("configured=512 KiB; fused protection-window hits=22770 across 1 buffer reports"))
        assertTrue(summary.contains("conservative saved=2.16ms/stall"))
        assertTrue(summary.contains("extra dirty coverage=0KiB"))
        assertFalse(summary.contains("stale summary"))
    }

    @Test
    fun `stamp uses the yyyyMMdd-HHmmss layout`() {
        assertTrue(LogArchive.stamp().matches(Regex("""\d{8}-\d{6}""")))
    }
}
