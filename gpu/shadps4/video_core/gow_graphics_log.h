// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>

namespace GowGraphicsLog {
enum Kind : unsigned { EmptyBuffer, ShortBuffer, EmptyTexture, InvalidTexture, MissingPage, Table, Count };
inline constexpr const char* names[] = {"empty-buffer", "short-buffer", "empty-texture",
                                        "invalid-texture", "dma-miss", "image-table"};
inline constexpr const char* stages[] = {"fragment", "tess-control", "tess-eval",
                                         "vertex", "geometry", "compute", "other"};
inline std::atomic<unsigned> totals[Count]{}, examples[Count]{}, packets{}, window{};
inline std::atomic<std::uint64_t> recorded[Count][256]{};
inline std::atomic<unsigned> srtRuns{}, srtFault{}, srtNull{}, dmaScans{}, dmaOverflow{};
inline std::atomic<unsigned> batches{}, partialMaps{}, staleWrites{}, downloads{}, readRequests{}, writeRequests{};
inline std::atomic<std::uint64_t> inlineCopies{};
inline std::atomic<std::uint64_t> downloadBytes{}, earlyBytes{};
inline std::atomic<unsigned> earlyIssued{}, earlyHits{}, earlyWaits{}, earlyInvalid{}, fusedFaults{};
inline std::atomic<unsigned> skipAlpha{}, skipAdd{}, skipGeometry{}, fastSkips{}, geometryCandidates{};
inline std::atomic<unsigned> emptyTables{}, missingSharp{};
inline std::atomic<std::uint64_t> tableKeys[512]{};

// A null binding may be intentional. Record the descriptor's missing-word mask
// separately. Sample distinct slots instead of printing per draw.
inline void Record(Kind kind, unsigned stage, std::uint64_t hash, unsigned slot,
                   std::uint64_t addr, std::uint64_t requested, std::uint64_t bound,
                   unsigned missing = 0) {
    using namespace std;
    totals[kind].fetch_add(1, memory_order_relaxed);
    if (kind == Table && !bound) emptyTables.fetch_add(1, memory_order_relaxed);
    if (kind == EmptyTexture && missing == 0xff) missingSharp.fetch_add(1, memory_order_relaxed);
    if (kind == Table) {
        // Log the first populated and the first empty occurrence independently.
        // Fluctuating masks from one dispatch must not exhaust the sample budget.
        const uint64_t id = (hash ^ (uint64_t(slot) << 36) ^ (uint64_t(stage) << 48) ^
                             (uint64_t(bound != 0) << 54)) | (1ULL << 63);
        const auto bucket = (id * 0x9e3779b97f4a7c15ULL) >> 55;
        for (unsigned j = 0; j < 8; ++j) {
            auto& entry = tableKeys[(bucket+j)&511];
            auto old = entry.load(memory_order_relaxed);
            if (old == id) return;
            if (!old && entry.compare_exchange_strong(old, id, memory_order_relaxed)) break;
            if (old == id || j == 7) return;
        }
        if (examples[kind].fetch_add(1, memory_order_relaxed) < 192) {
            fprintf(stderr, "GOW2018 bind: window=%u kind=image-table stage=%s hash=%#llx slot=%u validMask=%#llx requested=%llu bound=%llu\n",
                window.load(memory_order_relaxed), stages[stage < 6 ? stage : 6],
                (unsigned long long)hash, slot, (unsigned long long)addr,
                (unsigned long long)requested, (unsigned long long)bound);
        }
        return;
    }
    if (examples[kind].load(memory_order_relaxed) >= 64) return;
    const uint64_t key = (hash * 0x9e3779b97f4a7c15ULL ^ (uint64_t(slot) << 16) ^
                          (uint64_t(stage) << 8) ^ missing ^
                          (kind == MissingPage ? (addr >> 14) : kind == Table ? addr : 0)) | (1ULL << 63);
    auto& last = recorded[kind][(key ^ (key >> 16) ^ (key >> 32)) & 255];
    if (last.load(memory_order_relaxed) == key || last.exchange(key, memory_order_relaxed) == key)
        return;
    if (examples[kind].fetch_add(1, memory_order_relaxed) >= 64) return;
    fprintf(stderr, "GOW2018 bind: window=%u kind=%s stage=%s hash=%#llx slot=%u addr=%#llx requested=%llu bound=%llu missingMask=%#x\n",
            window.load(memory_order_relaxed), names[kind], stages[stage < 6 ? stage : 6],
            (unsigned long long)hash, slot, (unsigned long long)addr,
            (unsigned long long)requested, (unsigned long long)bound, missing);
}
template<class Fetch>
inline unsigned Missing(const Fetch& fetch, unsigned count) {
    unsigned result = 0;
    for (unsigned i=0; i<count; ++i)
        if (fetch.offsets[i] == 0xffffu) result |= 1u << i;
    return result;
}
inline void Report() {
    using namespace std;
    const auto n = window.fetch_add(1, memory_order_relaxed);
    fprintf(stderr,"GOW2018 buffers: id=%u readRequests=%u writeRequests=%u batches=%u downloads=%u transferBytes=%llu staleWrites=%u partialMaps=%u inlineCopies=%llu prefetched=%u hits=%u hitWaits=%u invalidated=%u prefetchBytes=%llu fusedFaults=%u\n",
            n,readRequests.exchange(0),writeRequests.exchange(0),batches.exchange(0),
            downloads.exchange(0),(unsigned long long)downloadBytes.exchange(0),
            staleWrites.exchange(0),partialMaps.exchange(0),(unsigned long long)inlineCopies.exchange(0),
            earlyIssued.exchange(0), earlyHits.exchange(0), earlyWaits.exchange(0),
            earlyInvalid.exchange(0), (unsigned long long)earlyBytes.exchange(0), fusedFaults.exchange(0));
    unsigned values[Count]{};
    for (unsigned i = 0; i < Count; ++i) values[i] = totals[i].exchange(0, memory_order_relaxed);
    fprintf(stderr, "GOW2018 window: id=%u emptyBuf=%u shortened=%u emptyTex=%u invalidTex=%u dmaPages=%u tableBinds=%u emptyTables=%u missingSharp=%u queueReg=%u srtRuns=%u srtFault=%u srtNull=%u dmaScans=%u dmaOverflow=%u skipAlpha=%u skipAdd=%u skipGeometry=%u fastSkips=%u geometryCandidates=%u\n",
            n, values[0], values[1], values[2], values[3], values[4], values[5],
            emptyTables.exchange(0), missingSharp.exchange(0), packets.exchange(0, memory_order_relaxed),
            srtRuns.exchange(0), srtFault.exchange(0), srtNull.exchange(0),
            dmaScans.exchange(0), dmaOverflow.exchange(0), skipAlpha.exchange(0), skipAdd.exchange(0),
            skipGeometry.exchange(0), fastSkips.exchange(0), geometryCandidates.exchange(0));
}
} // namespace GowGraphicsLog
