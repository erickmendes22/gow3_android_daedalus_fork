"""Source contracts for R18's bounded read-only CPU fast paths."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
BUF = ROOT / "gpu/shadps4/video_core/buffer_cache"
CPP = (BUF / "buffer_cache.cpp").read_text()
HDR = (BUF / "buffer_cache.h").read_text()
SH = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()

class R18(unittest.TestCase):
    def test_inline_copy_is_limited_to_resolved_stream(self):
        begin = CPP.index("void BufferCache::SmallGuestCopy(")
        end = CPP.index("void BufferCache::ExtendWriteFault", begin)
        body = CPP[begin:end]
        self.assertIn("item.run == &RunResolvedImageCopy", body)
        self.assertIn("item.size && item.size <= 4096", body)
        self.assertIn("static_cast<Buffer*>(&stream_buffer)", body)
        self.assertIn("scheduler.RecordHostCopy", body)
        self.assertIn("Gow3Copy::QueueCopy(item)", body)
        self.assertIn("GOW3_MALI_INLINE_RESOLVED_SMALL_COPY:-1", SH)

    def test_cache_reuse_preserves_all_identity_checks(self):
        self.assertIn("std::array<std::array<ImmutableConstant, 2>, 128>", HDR)
        begin = CPP.index("u64 BufferCache::CopyImmutableConstants(")
        end = CPP.index("BufferCache::ObtainBuffer(", begin)
        body = CPP[begin:end]
        for check in ("entry.tick == tick", "entry.hash == hash",
                      "entry.size == size", "entry.offset % alignment == 0",
                      "std::memcmp(entry.bytes.data(), data, size) == 0"):
            self.assertIn(check, body)
        self.assertLess(body.index("stream_buffer.Copy(data, size, alignment);",
                                  body.index("auto& entry = set[0]")),
                        body.index("entry.tick = scheduler.CurrentTick()"))

if __name__ == "__main__":
    unittest.main()
