#include <cassert>
#include "../gpu/shadps4/video_core/renderer_vulkan/gow3_affinity.h"

int main() {
    using Gow3Affinity::Requested;
    using Gow3Affinity::Worker;
    assert(Requested(0, Worker::GpuComm).count == 0);
    assert(Requested(0, Worker::DrawRec).count == 0);
    assert(Requested(1, Worker::GpuComm).cpus[0] == 6);
    assert(Requested(1, Worker::DrawRec).cpus[0] == 7);
    assert(Requested(1, Worker::VkRecorder).cpus[0] == 5);
    assert(Requested(2, Worker::GpuComm).cpus[0] == 6);
    assert(Requested(2, Worker::DrawRec).cpus[0] == 5);
    assert(Requested(2, Worker::VkRecorder).cpus[0] == 7);
    assert(Requested(3, Worker::GpuComm).cpus[0] == 6);
    assert(Requested(3, Worker::DrawRec).cpus[0] == 4 && Requested(3, Worker::DrawRec).cpus[1] == 5);
    assert(Requested(3, Worker::VkRecorder).cpus[0] == 7);
    assert(Requested(4, Worker::GpuComm).cpus[0] == 6);
    assert(Requested(4, Worker::DrawRec).cpus[0] == 7);
    const auto recorder = Requested(4, Worker::VkRecorder);
    assert(recorder.count == 2);
    assert(recorder.cpus[0] == 4 && recorder.cpus[1] == 5);
    assert(Requested(5, Worker::GpuComm).cpus[0] == 6);
    assert(Requested(5, Worker::DrawRec).cpus[0] == 7);
    const auto pool = Requested(5, Worker::VkRecorder);
    assert(pool.count == 6);
    for (int i=0;i<6;++i) assert(pool.cpus[i] == i);
    assert(Requested(6, Worker::GpuComm).count == 0);
}
