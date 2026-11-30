from pathlib import Path
import unittest
R=Path(__file__).resolve().parents[1]
V=R/"gpu/shadps4/video_core/renderer_vulkan"
T=V.parent/"texture_cache"
S=(V/"vk_scheduler.cpp").read_text()
H=(V/"vk_scheduler.h").read_text()
C=(T/"texture_cache.cpp").read_text()
D=(V/"vk_rasterizer.cpp").read_text()
RT=(V/"vk_runtime.cpp").read_text()
class R10Priorities(unittest.TestCase):
    def test_real_submission_history_and_wait_caller(self):
        self.assertIn("work_semaphore.TraceSubmission(submit_history)",S)
        self.assertIn("work_semaphore.Wait(tick, caller)",S)
        self.assertIn("DumpSubmissionHistory(tick)",(V/"vk_semaphore.cpp").read_text())
        self.assertIn("ASSERT(num_wait_semas < wait_semas.size())",H)
        a=S.split("wait_stage_masks = {",1)[1].split("};",1)[0]
        self.assertEqual(a.count("eAllCommands"),4)
    def test_tiny_first_preserves_all_other_copies(self):
        a=D.split("void Rasterizer::ProcessDownloadImages()",1)[1].split("bool Rasterizer::IsMapped",1)[0]
        self.assertLess(a.index("ProcessDownloadImages(true)"),a.index("ProcessDownloadImages();"))
        self.assertLess(a.index("SubmitPendingReadbacks(true)"),a.index("ProcessDownloadImages();"))
        self.assertIn("if (tiny_only && !tiny(image_id))",C)
        self.assertIn("GOW3_TINY_CONSUMER",C)
        self.assertIn("GOW3_TINY_PRODUCER",D)
    def test_budget_wait_releases_locks_and_reselects(self):
        a=C.split("pending_readbacks.RequiredTickForSpace(size)",1)[1].split("if (auto copy",1)[0]
        self.assertLess(a.index("readback_lock.unlock()"),a.index("scheduler.Wait(required)"))
        self.assertLess(a.index("scheduler.Wait(required)"),a.index("it = download_images.begin()"))
        self.assertIn("pending_readbacks.HasExactVersion",C)
        self.assertIn("if (upcoming_writes) ++gpu_write_epoch",(T/"image.cpp").read_text())
        self.assertIn("image.last_readback_tick, image.image_uid, image.alias_generation",C)
        self.assertNotIn("image.last_readback_tick == scheduler.CurrentTick()",C)
    def test_clean_eviction_keeps_pending_guest_readbacks(self):
        policy=C.split("bool TextureCache::CanKeepReadbacksOnFree",1)[1].split("void TextureCache::FreeImage",1)[0]
        for guard in ("mali_exact_readback_ranges && deferred_readbacks", "ImageFlagBits::GpuDirty | ImageFlagBits::GpuModified", "!image.binding.is_bound && !image.binding.is_target"):
            self.assertIn(guard,policy)
        free=C.split("void TextureCache::FreeImage",1)[1].split("void TextureCache::DeleteImage",1)[0]
        self.assertIn("if (!keep_readbacks) {\n        ResolveReadbacks",free)
        self.assertIn("if (!keep_readbacks) {\n        CancelReadbacks",free)
        unmap=C.split("void TextureCache::UnmapMemory",1)[1].split("ImageId TextureCache::ResolveDepthOverlap",1)[0]
        self.assertLess(unmap.index("CancelReadbacks"),unmap.index("FreeImage"))
        refresh=C.split("void TextureCache::RefreshImage",1)[1].split("void TextureCache::MaybeSubmitTextureBatch",1)[0]
        self.assertIn("!mali_exact_readback_ranges || maybe_cpu_dirty || (is_gpu_modified && !is_gpu_dirty)",refresh)
        self.assertLess(refresh.index("ReadbackSource::ImageRefresh"),refresh.index("XXH3_64bits"))
        self.assertIn("buffer_cache.ObtainBufferForImage",refresh)
    def test_descriptor_and_upload_paths(self):
        self.assertIn("if (!same_descriptors && !writes.empty())",S)
        self.assertIn("if (!same_push) cmdbuf.pushConstants",S)
        self.assertIn("RecordGraphicsOrdered",D)
        self.assertIn("stripe.bufferOffset += u64(y) * row_bytes",RT)
        self.assertIn("stripe.imageOffset.y += static_cast<s32>(y)",RT)
        self.assertIn("constexpr u64 stripe_budget = 16_MB",RT)
        self.assertIn("rgba184.extent.height = 184", (T/"image.cpp").read_text())
    def test_r11_preserves_strict_cpu_faults_and_canonical_state(self):
        header=(T/"texture_cache.h").read_text()
        self.assertIn("stale_readbacks || mali_exact_readback_ranges",header)
        self.assertIn("stale_readbacks && !UsesMaliStaleReadbacks() && source == ReadbackSource::CpuWrite",C)
        self.assertIn("source == ReadbackSource::BufferForImage",C)
        self.assertNotIn("source == ReadbackSource::ImageRefresh ||",C)
        self.assertIn("source == ReadbackSource::ImageFree",C)
        self.assertIn("const std::array<u64,3> payload{std::bit_cast<u64>(info.buffer),info.offset,info.range};",S)
        self.assertIn("const std::array<u64,2> payload{std::bit_cast<u64>(info.imageView),static_cast<u32>(info.imageLayout)};",S)
        self.assertIn("append(payload.data(), sizeof(payload))",S)
        self.assertNotIn("append(w.pImageInfo,",S)
        self.assertIn("scheduler.RecordRenderingBarrier([this, memory = buffer_dependency",RT)
        self.assertIn("mali_batch_commands >= command_budget",C)
        self.assertIn("mali_batch_tick != tick",C)
    def test_r11_tiny_prefetch_publication_and_dma_dependency(self):
        pre=C.split("void TextureCache::PrefetchTinyReadback",1)[1].split("TextureCache::TakeTinyPrefetch",1)[0]
        self.assertIn("scheduler.Flush();",pre)
        self.assertNotIn("WatchReadback<true>",pre)
        self.assertNotIn("TryWriteBacking",pre)
        self.assertNotIn("download_images.erase",pre)
        self.assertIn("pending_readbacks.NewestTick() > pre.tick",C)
        self.assertIn("pre.epoch != image.gpu_write_epoch",C)
        self.assertIn("copy_tick, copy->staging",C)
        self.assertIn("tracked_image.last_readback_tick = copy_tick",C)
        self.assertEqual(D.count("texture_cache.PrefetchTinyReadback(cb_descs[0].first)"),2)
        reset=D.split("void Rasterizer::ResetBindings",1)[1].split("bool Rasterizer::IsComputeMetaClear",1)[0]
        self.assertIn("runtime.CompleteUntrackedShaderAccess(is_compute)",reset)
        dependency=RT.split("void Runtime::CompleteUntrackedShaderAccess",1)[1].split("void Runtime::FlushBarriers",1)[0]
        self.assertIn("eShaderWrite",dependency)
        self.assertIn("FlushBarriers(true);",dependency)
    def test_r11_crash_breadcrumbs_without_gpu_waits(self):
        sem=(V/"vk_semaphore.cpp").read_text()
        sem_h=(V/"vk_semaphore.h").read_text()
        trace=S.split("void Scheduler::TraceWork",1)[1].split("void Scheduler::FlushNativeDrawBatch",1)[0]
        self.assertIn("summary.first_seq = seq",trace)
        self.assertIn("summary.last_seq = seq",trace)
        self.assertIn("std::array<WorkSummary, WorkKinds> categories",sem_h)
        self.assertIn("GOW3_SUBMIT_CATEGORY",sem)
        self.assertIn("GOW3_READBACK_FAILURE",sem)
        self.assertNotIn("waitSemaphores",trace)
        self.assertNotIn("printf",trace)
        self.assertIn("ReadbackWaitScope wait_context",C)
        self.assertIn("TraceWork(5, guest_base",RT)
        self.assertIn("TraceWork(10, dispatch_hash",D)
        self.assertIn("RetireReadbacks(false)",C)
    def test_r11_forced_split_and_bounded_black_probe(self):
        p=(V/"vk_presenter.cpp").read_text()
        a=(V/"vk_swapchain_ahb.cpp").read_text()
        b=RT.split("void Runtime::FlushBarriers",1)[1]
        self.assertIn("force_buffer_barrier && scheduler.RenderingAttachmentDependency().srcStageMask",b)
        self.assertIn("memory_dependencies[memory_count++] = attachment_memory",b)
        self.assertIn("visual_frame % 120 == 0",p)
        self.assertIn("GOW3_MALI_BLACK_SOURCE",p)
        self.assertIn("GOW3_MALI_BLACK_AHB",a)
        self.assertIn("GOW3_MALI_BLACK_DELIVERY",a)
        self.assertIn("mali_perf_sample, visual_sample",p)
    def test_r12_physical_prefetch_and_graphics_cache(self):
        pre=C.split("void TextureCache::PrefetchTinyReadback",1)[1].split("TextureCache::TakeTinyPrefetch",1)[0]
        take=C.split("TextureCache::TakeTinyPrefetch",1)[1].split("void TextureCache::ProcessDownloadImages",1)[0]
        self.assertIn("IsMaliExposureReadback(i)",pre)
        self.assertIn("i.resources.levels >= 1",C)
        self.assertIn("ImageFlagBits::CpuDirty | ImageFlagBits::GpuDirty",pre)
        self.assertIn("ImageFlagBits::CpuDirty | ImageFlagBits::GpuDirty",take)
        self.assertIn("pre.uid != image.image_uid",take)
        self.assertIn("pre.generation != image.alias_generation",take)
        self.assertIn("pre.epoch != image.gpu_write_epoch",take)
        self.assertIn("pre.backing != std::bit_cast<u64>(image.GetImage())",take)
        self.assertIn("tiny_prefetch_filter[reason]",pre)
        self.assertNotIn("WatchReadback<true>",pre)
        self.assertIn("GraphicsResourceCacheEnabled() || NativeDrawBatchEnabled()",S)
        self.assertIn("!NativeDrawBatchEnabled() && !GraphicsResourceCacheEnabled()",H)
        self.assertIn("scheduler.GraphicsResourceCacheEnabled()", (V/"vk_pipeline_common.cpp").read_text())
        self.assertIn("scheduler.RecordBatchState",D.split("void Rasterizer::EmitIndexBuffer()",1)[1].split("void Rasterizer::ResolveIndexBuffer",1)[0])
        self.assertIn("scheduler.RecordGraphicsOrdered([=, this]",D)
    def test_r13_cached_pipelines_and_no_redundant_dma_preflush(self):
        ser=(V/"vk_pipeline_serialization.cpp").read_text()
        pc=(V/"vk_pipeline_cache.cpp").read_text()
        self.assertIn("if (!has_keys && indexed)",ser)
        self.assertIn("SeedMaliWarmupCache(*private_cache)",ser)
        self.assertIn("MergeMaliWarmupCache(*warm.mali_worker_cache)",ser)
        self.assertIn("if (publish_ready_now) return;",ser)
        self.assertIn("PumpWarmUp(true)",pc)
        self.assertIn("mergePipelineCaches(cache, *pipeline_cache)",pc)
        self.assertIn("mergePipelineCaches(*pipeline_cache, cache)",pc)
        self.assertIn("needs_flush |= IsBufferAccessed(dst, dst_min, dst_max - dst_min, true)",RT)
        self.assertIn("mali_dma_access_pending = true;\n            runtime.PrepareUntrackedShaderAccess();",D)
        self.assertEqual(D.count("if (mali_dma_access_pending) {"),5)
        self.assertEqual(D.count("runtime.CompleteUntrackedShaderAccess(is_compute)"),1)
        self.assertIn("GOW3_MALI_PREPARE_CACHED_PIPELINES=${GOW3_MALI_PREPARE_CACHED_PIPELINES:-1}",(R/"tools/android/bionic/run-bionic.sh").read_text())
    def test_r13_partial_linear_upload_and_tiling_dependencies(self):
        self.assertIn("partial_linear_upload ? first_upload_byte : 0",C)
        self.assertIn("!image.info.props.is_tiled",C)
        self.assertIn("copy.bufferOffset = copy.bufferOffset - source_begin + offset",C)
        tile=(T/"tile_manager.cpp").read_text()
        self.assertIn("runtime.IsBufferAccessed(in_buffer, in_offset, info.guest_size)",tile)
        self.assertIn("runtime.IsBufferAccessed(out_buffer, out_offset, info.guest_size, true)",tile)
        self.assertIn("runtime.AccessBuffer(in_buffer, in_offset, info.guest_size",tile)
        self.assertIn("return !image_barriers.empty();",RT)
        self.assertIn("last_state.pl_stage |= dst_stage",(T/"image.cpp").read_text())
    def test_default_linear_upload_only_trims_the_unused_suffix(self):
        r=C.split("static const char partial_linear_mode",1)[1].split("runtime.UploadImage",1)[0]
        self.assertIn("const bool beta_linear_prefix = first_upload_byte == 0",r)
        self.assertIn("num_layers == 1 && image.info.num_samples == 1",r)
        self.assertIn("!image.info.props.is_depth && !image.info.props.is_block",r)
        self.assertIn("!image.info.props.is_volume",r)
        self.assertIn("block_size * 8 == image.info.num_bits",r)
        self.assertIn("(partial_linear_mode == '1' || beta_linear_prefix)",r)
        self.assertIn("last_upload_byte <= image.info.guest_size",r)
        self.assertIn("GOW3_MALI_PARTIAL_LINEAR_UPLOAD:-2",
                      (R/"tools/android/bionic/run-bionic.sh").read_text())
    def test_r13_padded_exposure_exact_bytes(self):
        policy=C.split("static bool IsMaliExposureReadback",1)[1].split("TextureCache::TextureCache",1)[0]
        self.assertIn("i.pitch >= 1",policy)
        self.assertNotIn("i.pitch == 1",policy)
        self.assertIn("i.num_bits == 32",policy)
        self.assertIn("i.guest_size >= 4",policy)
        self.assertIn("if (mali && IsMaliExposureReadback(i)) return 4;",policy)
        self.assertIn("ImageDownloadBytes(i, mali_exact_readback_ranges) <= 64",C)
        self.assertIn("const u64 size = ImageDownloadBytes(image.info, mali_exact_readback_ranges)",C)
        self.assertEqual(C.count("const u32 download_size = ImageDownloadBytes(image.info, mali_exact_readback_ranges)"),2)
        self.assertEqual(C.count(".bufferRowLength = compact_exposure ? 0u : image.info.pitch"),2)
        self.assertIn("GOW3_MALI_EXPOSURE_COPY",C)
        self.assertIn("pre.copy.size != size",C)
        self.assertIn("WatchReadback<true>",C)
    def test_heavy_submit_breadcrumbs_and_compressed_copy_footprint(self):
        self.assertIn("info.diagnostic_upload_bytes = upload_bytes",C)
        self.assertIn("info.diagnostic_upload_bytes >= 16ull * 1024 * 1024",S)
        for phase in ("callback-begin","callback-end","recorder-begin","recorder-end",
                      "host-copies-end","throttle-end","driver-submit-begin","driver-submit-end",
                      "new-command-buffer","complete"):
            self.assertIn(f'heavy_phase("{phase}")',S)
        self.assertIn("((row_length + block[0] - 1) / block[0])",RT)
        self.assertIn("((height + block[1] - 1) / block[1])",RT)
        self.assertIn("partial_linear_upload = partial_linear_enabled &&",C)
    def test_image_copy_never_faults_on_unrelated_readback(self):
        bc=(V.parent/"buffer_cache/buffer_cache.cpp").read_text()
        mem=(R/"src/runtime_memory.c").read_text()
        p=bc.split("BufferCache::ObtainBufferForImage(",1)[1].split("bool BufferCache::IsRegionCpuModified",1)[0]
        self.assertLess(p.index("ResolveReadbacks("),p.index("IsRegionGpuModified("))
        self.assertLess(p.index("IsRegionGpuModified("),p.index("resolved_backing ="))
        self.assertIn("return ObtainBuffer(device_addr, size, false)",p)
        self.assertIn("resolved_backing ? &RunResolvedImageCopy : &RunGuestCopy",p)
        self.assertIn("memory->CopyResolvedImageBacking",p)
        impl=mem.split("void runtime_memory_read_backing_sparse",1)[1].split("int runtime_memory_write_backing",1)[0]
        self.assertLess(impl.index("read_lock();"),impl.index("memcpy(dst,backing_base"))
        self.assertLess(impl.index("memcpy(dst,backing_base"),impl.index("read_unlock();"))
        self.assertIn("memset(dst,0,n)",impl)
        self.assertNotIn("(void *)address",impl)
        pool=(V/"vk_resource_pool.cpp").read_text()
        self.assertIn("Ub2ResourceReuse::FindOrRefresh",pool)
        self.assertIn("return work_semaphore->KnownGpuTick();",pool)
        self.assertIn("ticks[*found] = work_semaphore->CurrentTick();",pool)
        reuse=(V/"ub2_resource_reuse.h").read_text()
        self.assertLess(reuse.index("Find(ticks,hint,completed)"),reuse.index("Find(ticks,hint,refresh())"))
    def test_resolved_image_copy_on_protected_sparse_pages(self):
        import shutil
        import subprocess
        import tempfile
        compiler=shutil.which("cc")
        if not compiler:
            self.skipTest("host C compiler unavailable")
        source=(R/"src/runtime_memory.c").read_text()
        start=source.index("void runtime_memory_read_backing_sparse(")
        impl=source[start:source.index("\n}\n",start)+3]
        fixture=(R/"tests/mali_resolved_image_backing_fixture.c").read_text()
        with tempfile.TemporaryDirectory() as tmp:
            src=Path(tmp)/"test.c"
            out=Path(tmp)/"test"
            src.write_text(fixture.replace("/* REAL_IMPLEMENTATION */",impl))
            subprocess.run([compiler,"-std=c11","-Wall","-Wextra","-Werror","-pthread",str(src),"-o",str(out)],check=True)
            subprocess.run([str(out)],check=True,timeout=10)
    def test_r14_resolved_stream_and_hash_readback(self):
        bc=(V.parent/"buffer_cache/buffer_cache.cpp").read_text()
        source=C.split("bool TextureCache::ResolveReadbacks",1)[1].split("const auto resolve",1)[0]
        self.assertIn("source == ReadbackSource::BufferForImage || source == ReadbackSource::ImageFree",source)
        self.assertNotIn("source == ReadbackSource::ImageRefresh ||",source)
        stream=bc.split("BufferCache::ObtainBuffer(",1)[1].split("BufferCache::ObtainBufferRanges",1)[0]
        self.assertLess(stream.index("ResolveReadbacks("),stream.index("IsRegionGpuModified("))
        self.assertLess(stream.index("IsRegionGpuModified("),stream.index("CopyResolvedImageBacking"))
        self.assertIn("resolved_backing ? &RunResolvedImageCopy : &RunGuestCopy",stream)
        self.assertIn("item.run == &RunResolvedImageCopy",bc)
        host=H.split("void RecordHostCopy",1)[1].split("void SignalAfterHostCopies",1)[0]
        self.assertIn("RecordBatchState(std::move(command))",host)
        self.assertIn("host_copies_done.store",host)
        self.assertIn("GOW3_MALI_SMALL_READBACK",C)
        self.assertIn("rgb_mean=%.2f rgb_peak=%u",(V/"vk_presenter.cpp").read_text())
    def test_r15_padded_rows_and_partial_descriptor_updates(self):
        self.assertIn("PublishReadbackRows(entry.address",C)
        self.assertIn("staging.mapped + offset, row_bytes",C)
        self.assertIn("copy->row_bytes, copy->row_pitch",C)
        self.assertIn("HasLargeReadback(scheduler.CurrentTick(), 128_KB)",C)
        self.assertIn("last_graphics_write_ends.swap(ends)",S)
        self.assertIn("last_graphics_resource_key.begin() + old_begin",S)
        self.assertIn("partial_writes_skipped",S)
        self.assertIn("FlushNativeDrawBatch(current_cmdbuf)",S.split("void Scheduler::SyncRecording()",1)[1].split("void Scheduler::RecorderThread",1)[0])
        self.assertIn("scheduler.RecordGraphicsOrdered([this, image = src->GetImage()",RT)
    def test_r15_immutable_constants_and_attachmentless_area(self):
        bc=(V.parent/"buffer_cache/buffer_cache.cpp").read_text()
        immutable=bc.split("u64 BufferCache::CopyImmutableConstants",1)[1].split("BufferCache::ObtainBuffer(",1)[0]
        self.assertIn("entry.tick == tick",immutable)
        self.assertIn("std::memcmp(entry.bytes.data(), data, size) == 0",immutable)
        self.assertIn("entry.tick = scheduler.CurrentTick()",immutable)
        self.assertIn("size <= ImmutableConstantMaxBytes && !is_texel_buffer",bc)
        self.assertIn("unique_writes && last_graphics_unique_writes",S)
        self.assertIn("effective_state.width <= render_state.width",S)
        self.assertIn("!work_semaphore.IsFree(signal_value - MaxAndroidInFlightSubmissions)",S)
    def test_r15_overlapping_image_transitions_are_ordered(self):
        transit=RT.split("bool Runtime::Transit(",1)[1].split("Runtime::TransferMark::TransferMark",1)[0]
        self.assertIn("p.image == n.image",transit)
        self.assertIn("overlap(a.baseMipLevel",transit)
        self.assertIn("overlap(a.baseArrayLayer",transit)
        self.assertLess(transit.index("if (chained) FlushBarriers();"),transit.index("image_barriers.insert"))
        self.assertIn("scheduler.TraceWork(12, addr",RT)
    def test_dma_ranges_split_at_real_arena_end_and_peer_history(self):
        bc=(V.parent/"buffer_cache/buffer_cache.cpp").read_text()
        dma=bc.split("void BufferCache::SynchronizeDmaBuffers()",1)[1].split("const Buffer* BufferCache::GetArena",1)[0]
        self.assertIn("while (addr < end)",dma)
        self.assertIn("DmaArenaChunk(addr, end, arena->cpu_addr, arena->SizeBytes(), block_size)",dma)
        self.assertIn("buffer_cache.PopulateFaultRange(start, end)",(V.parent/"buffer_cache/fault_manager.cpp").read_text())
        self.assertIn("SynchronizeMemory(arena, addr, bytes",dma)
        self.assertIn("addr += bytes",dma)
        self.assertIn("Guest DMA upload outside owning arena",bc)
        self.assertIn("copy.size <= dst->SizeBytes() - copy.dstOffset",RT)
        sem=(V/"vk_semaphore.cpp").read_text()
        self.assertIn("GOW3_SUBMIT_PEER",sem)
        self.assertIn("peer->DumpLocalSubmissionHistory(peer->KnownGpuTick() + 1)",sem)
        self.assertIn("std::unique_lock registry{history_registry_mutex, std::try_to_lock}",sem)
        self.assertIn("std::unique_lock lock{trace_mutex, std::try_to_lock}",sem)
    def test_dma_arena_chunk_compiles_and_handles_cross_boundary(self):
        import subprocess
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            out=Path(tmp)/"dma_arena"
            subprocess.run(["c++","-std=c++20","-Wall","-Wextra","-Werror",
                            "-I"+str(R/"gpu/shadps4"),str(R/"tests/test_mali_dma_arena_chunk.cpp"),
                            "-o",str(out)],check=True)
            subprocess.run([str(out)],check=True,timeout=10)
    def test_mali_save_overlay_preserves_original_and_frame_ownership(self):
        p=(V/"vk_presenter.cpp").read_text()
        body=p.split("void Presenter::Present(Frame*",1)[1].split("// gow3: the game frame is blitted",1)[0]
        self.assertIn("Gow3Overlay::Visible()",body)
        self.assertLess(body.index("cmdbuf.copyImage(frame->image"),body.index("Gow3Overlay::Render(cmdbuf, ui->image_view"))
        self.assertLess(body.index("Gow3Overlay::Render(cmdbuf, ui->image_view"),body.index("cmdbuf.copyImageToBuffer(readback_image"))
        self.assertIn("readback_image = ui->image",body)
        reuse=p.split("Frame* Presenter::PrepareLastFrame()",1)[1].split("static vk::Format",1)[0]
        self.assertIn("if (!claimed) return nullptr",reuse)
        self.assertIn("if (swapchain.UsesCpuPresentation()) return frame;",reuse)
        self.assertIn("PublishReadbackRows(entry.download.guest_address",C)
        self.assertIn("CountUploadWork(copy.size)",RT)
        self.assertIn("CountUploadWork(info.guest_size)",(T/"tile_manager.cpp").read_text())
if __name__=="__main__": unittest.main()
