#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>

struct BinaryInfo {
    static constexpr std::array<uint8_t, 7> signature_ref = {'O', 'r', 'b', 'S', 'h', 'd', 'r'};
    std::array<uint8_t, 7> signature{};
    uint8_t version = 1;
    uint32_t pssl_or_cg : 1;
    uint32_t cached : 1;
    uint32_t type : 4;
    uint32_t source_type : 2;
    uint32_t length : 24;
    uint8_t chunk_usage_base_offset_in_dw{};
    uint8_t num_input_usage_slots{};
    uint8_t is_srt : 1;
    uint8_t is_srt_used_info_valid : 1;
    uint8_t is_extended_usage_info : 1;
    uint8_t reserved2 : 5;
    uint8_t reserved3{};
    uint64_t shader_hash{};
    uint32_t crc32{};
    bool valid() const { return signature == signature_ref; }
};

constexpr uint32_t SearchLimit = 0x4000;
constexpr uint32_t DrawsPerFrame = 1500; // R73 late stable windows
constexpr uint32_t Frames = 120;
constexpr uint32_t Programs = 32;
constexpr uint32_t SubmissionDraws = 100;

using Code = std::array<uint32_t, SearchLimit>;
struct Entry {
    const uint32_t* code{};
    const BinaryInfo* info{};
    uint32_t first{}, second{};
    uint32_t epoch{};
};

const BinaryInfo* baseline(const uint32_t* code, uint64_t& probes) {
    for (uint32_t i = 0; i < SearchLimit; ++i) {
        const auto* info = reinterpret_cast<const BinaryInfo*>(code + i);
        ++probes;
        if (info->valid()) return info;
    }
    return nullptr;
}

const BinaryInfo* cached(const uint32_t* code, std::array<Entry, 512>& entries,
                         uint32_t epoch, uint64_t& probes, uint64_t& hits) {
    // Mirror SearchBinaryInfo's direct metadata token fast path.
    constexpr uint32_t token = 0xBEEB03FF;
    if (code[0] == token) {
        const auto* info = reinterpret_cast<const BinaryInfo*>(code + (code[1] + 1) * 2);
        if (info->valid()) return info;
    }
    const auto address = reinterpret_cast<uintptr_t>(code);
    const auto set = (((address >> 8) ^ (address >> 15) ^ (address >> 21)) & 127) * 4;
    for (uint32_t way = 0; way < 4; ++way) {
        const auto& entry = entries[set + way];
        if (entry.epoch == epoch && entry.code == code &&
            entry.first == code[0] && entry.second == code[1] &&
            entry.info && entry.info->valid()) {
            ++hits;
            return entry.info;
        }
    }
    for (uint32_t i = 0; i < SearchLimit; ++i) {
        const auto* info = reinterpret_cast<const BinaryInfo*>(code + i);
        ++probes;
        if (info->valid()) {
            static thread_local uint32_t victim[128]{};
            const uint32_t way = victim[set / 4]++ & 3;
            entries[set + way] = {code, info, code[0], code[1], epoch};
            return info;
        }
    }
    return nullptr;
}

template <bool UseCache>
double run(const std::array<const uint32_t*, Programs>& shaders,
           uint64_t& checksum, uint64_t& probes, uint64_t& hits) {
    std::array<Entry, 512> entries{};
    uint32_t epoch = 1;
    const auto start = std::chrono::steady_clock::now();
    for (uint32_t frame = 0; frame < Frames; ++frame) {
        for (uint32_t draw = 0; draw < DrawsPerFrame; ++draw) {
            if constexpr (UseCache) {
                if ((draw % SubmissionDraws) == 0) ++epoch;
            }
            const uint32_t program = (draw / 20 + frame * 3) % Programs;
            for (uint32_t stage = 0; stage < 2; ++stage) {
                const auto* code = shaders[(program * 2 + stage) % Programs];
                const auto* info = UseCache
                    ? cached(code, entries, epoch, probes, hits)
                    : baseline(code, probes);
                if (!info) std::abort();
                checksum += info->shader_hash + program + stage;
            }
        }
    }
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
}

int main(int argc, char** argv) {
    const uint32_t base_offset = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 512;
    std::array<std::unique_ptr<Code>, Programs> storage{};
    std::array<const uint32_t*, Programs> shaders{};
    for (uint32_t p = 0; p < Programs; ++p) {
        storage[p] = std::make_unique<Code>();
        const uint32_t offset = base_offset + (p * 113) % 2048;
        std::fill(storage[p]->begin(), storage[p]->end(), 0x31415926u + p);
        auto* info = reinterpret_cast<BinaryInfo*>(storage[p]->data() + offset);
        *info = BinaryInfo{};
        info->signature = BinaryInfo::signature_ref;
        info->shader_hash = 0x1234567812345678ull + p;
        shaders[p] = storage[p]->data();
    }
    uint64_t base_checksum = 0, cache_checksum = 0, base_probes = 0, cache_probes = 0, hits = 0;
    const double base_ms = run<false>(shaders, base_checksum, base_probes, hits);
    const double cache_ms = run<true>(shaders, cache_checksum, cache_probes, hits);
    const double saved_ms_per_frame = (base_ms - cache_ms) / Frames;
    const bool checksum_equal = base_checksum == cache_checksum;
    std::printf("draws=%u programs=%u stages=2 submission_draws=%u base_offset_dw=%u lookups=%u "
                "baseline_ms=%.3f cached_ms=%.3f saved_ms_per_frame=%.3f "
                "probes_baseline=%llu probes_cached=%llu hits=%llu checksum_equal=%d\n",
                DrawsPerFrame * Frames, Programs, SubmissionDraws, base_offset,
                DrawsPerFrame * Frames * 2, base_ms, cache_ms, saved_ms_per_frame,
                (unsigned long long)base_probes, (unsigned long long)cache_probes,
                (unsigned long long)hits, checksum_equal);
    return checksum_equal && saved_ms_per_frame >= 1.0 ? 0 : 1;
}
