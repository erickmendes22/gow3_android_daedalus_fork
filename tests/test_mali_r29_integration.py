# SPDX-License-Identifier: GPL-2.0-or-later
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
VK = ROOT / "gpu/shadps4/video_core/renderer_vulkan"

class MaliR29Integration(unittest.TestCase):
    def test_matrix_is_guarded_at_actual_direct_draw(self):
        source = (VK / "vk_graphics_pipeline.cpp").read_text()
        guard = source.split("GraphicsPipeline::MaliGuardedHandle", 1)[1].split("GraphicsPipeline::~", 1)[0]
        self.assertIn("Ub2Matrix::SafeRange", guard)
        self.assertIn("eStorageBuffer", guard)
        self.assertIn("w.pNext", guard)
        self.assertIn("return Handle();", guard)
        self.assertIn('binary_directory / "mali-matrix-v1"', source)
        self.assertIn("!needs_square_pass && !key.motion_vectors", source)
        raster = (VK / "vk_rasterizer.cpp").read_text()
        self.assertEqual(raster.count("pipeline->MaliGuardedHandle(set_writes, push_data)"), 1)

    def test_templates_preserve_order_and_fallback(self):
        source = (VK / "vk_scheduler.cpp").read_text()
        template = source.split("bool Scheduler::TryMaliPushTemplate", 1)[1].split("void Scheduler::BindGraphicsResourcesCached", 1)[0]
        for constraint in ("VK_API_VERSION_1_1", "vkCmdPushDescriptorSetWithTemplateKHR", "descriptorCount != 1", "w.pNext", "dstArrayElement", "entries.size() >= 8", "cache.size() >= 256"):
            self.assertIn(constraint, template)
        self.assertNotIn("vendorID", template)
        bind = source.split("void Scheduler::BindGraphicsResourcesCached", 1)[1].split("void Scheduler::AllocateWorkerCommandBuffers", 1)[0]
        self.assertLess(bind.index("FlushNativeDrawBatch(cmdbuf)"), bind.index("TryMaliPushTemplate"))
        self.assertIn("cmdbuf.pushDescriptorSetKHR", bind)
        self.assertIn("ClearMaliPushTemplates", (VK / "vk_pipeline_cache.cpp").read_text())

    def test_recorder_owns_constants_and_descriptors(self):
        source = (VK / "vk_pipeline_common.cpp").read_text()
        self.assertIn("std::memcpy(data + push_offset, &push_data, sizeof(push_data));", source)
        record = source.split("scheduler.RecordWithOwnedData", 1)[1].split("});", 1)[0]
        self.assertIn("const void* constants = data + push_offset", record)
        self.assertIn("constants, sizeof(Shader::PushData)", record)
        self.assertNotIn("stage_flags, push_data,", record)

    def test_cpp_runtime_is_staged_independently_of_cpu_backend(self):
        script = (ROOT / "tools/android/bionic/build_runtime.sh").read_text()
        stage = 'cp "$llvm/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$out/lib/"'
        self.assertEqual(script.count(stage), 1)
        self.assertLess(script.index('fi\nmkdir -p "$out/bin"'), script.index(stage))
        self.assertLess(script.index(stage), script.index('cc=('))
        self.assertLess(script.index(stage), script.index('verify_bionic.py'))
        self.assertIn('test -s "$out/lib/libc++_shared.so"', script)

    def test_native_backend_is_packaged_and_local_only(self):
        script = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn('if [ "$mode" != aot-compile ]; then', script)
        self.assertIn("--require-cache", script)
        self.assertNotIn("aot/backend:$LD_LIBRARY_PATH", script)
        self.assertIn('export BB_AOT="$aot/libgow3aot.so"', script)
        self.assertIn('stage_ub2_aot.py', (ROOT / "tools/android/bionic/build_apk.sh").read_text())
        stage = (ROOT / "tools/android/bionic/stage_ub2_aot.py").read_text()
        self.assertIn("engine <= provided(\'cpu-aot\')", stage)
        self.assertIn("DONOR_HASH", stage)
        validator = (ROOT / "tools/android/bionic/validate_apk.py").read_text()
        self.assertIn("'libgow3aot.so'", validator)
        self.assertIn("aot/bin/libbbrecomp.so", validator)
        ui = (ROOT / "android-launcher/app/src/main/java/com/gow3/android/feature/home/HomeScreen.kt").read_text()
        self.assertIn("R.string.home_cpu_aot", ui)
        self.assertNotIn('"cpu_aot"', ui)
        self.assertNotIn("aotEnabled", ui)
        self.assertNotIn("R.string.home_cpu_standard", ui)
        self.assertNotIn("R.string.home_cpu_summary", ui)
        self.assertIn("onCompileAot", ui)
        launcher = (ROOT / "android-launcher/app/src/main/java/com/gow3/android/MainActivity.kt").read_text()
        self.assertIn("requestLaunch(true)", launcher)
        self.assertIn("launchValidatedGame()", launcher)
        self.assertIn("aotBusy.value", launcher)
        self.assertIn("arm64-aot-only", validator)

if __name__ == "__main__":
    unittest.main()
