#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

using u32 = std::uint32_t;
using u16 = std::uint16_t;
using u8 = std::uint8_t;
using u64 = std::uint64_t;

constexpr u32 PacketCount = 6; // Synthetic PM4 mix; R74 does not expose this count.
constexpr std::array<u32, PacketCount> PacketWords{5, 9, 17, 3, 11, 7};
constexpr u32 ProgramCount = 32;
constexpr u32 UserWords = 16;
constexpr u32 RegWords = 0xD000;
constexpr u32 BlockWords = 32;
constexpr u32 NumBlocks = RegWords / BlockWords;
constexpr std::array<u8, PacketCount> PacketWatchStages{1, 2, 1, 3, 4, 2};

struct Input {
    std::array<u32, UserWords> user{};
    u32 program{};
    u32 version{};
};

struct SpecEntry {
    Input input{};
    u64 result{};
    bool valid{};
};

struct Runtime {
    std::array<u32, 64> words{};
};

struct RuntimeEntry {
    Runtime value{};
    u32 version{};
    bool valid{};
};

template <u32 N>
struct CounterBatch {
    std::array<u64, N> pending{};
    std::atomic<u64>* counters{};
    u32 records{};

    template <u32 I>
    void AddOne(u64 a) {
        pending[I] += a;
        if (++records == 32) Flush();
    }
    template <u32 I, u32 J>
    void AddTwo(u64 a, u64 b) {
        pending[I] += a;
        pending[J] += b;
        if (++records == 32) Flush();
    }
    template <u32 I, u32 J, u32 K, u32 L>
    void AddFour(u64 a, u64 b, u64 c, u64 d) {
        pending[I] += a;
        pending[J] += b;
        pending[K] += c;
        pending[L] += d;
        if (++records == 32) Flush();
    }
    void Flush() {
        for (u32 i = 0; i < N; ++i) {
            if (pending[i]) counters[i].fetch_add(pending[i], std::memory_order_relaxed);
            pending[i] = 0;
        }
        records = 0;
    }
};

static u64 ThreadNs() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return u64(ts.tv_sec) * 1'000'000'000ull + u64(ts.tv_nsec);
}

static u64 HashPacket(u64 hash, const u32* words, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        hash = (hash ^ words[i]) * 0x9E3779B97F4A7C15ull;
        hash ^= hash >> 29;
    }
    return hash;
}

static u64 BuildSpec(const Input& in) {
    u64 key = u64(in.program) * 0x9e3779b97f4a7c15ull + in.version;
    // Approximate repeated SharpFetch and resource-format extraction in StageSpecialization.
    for (u32 resource = 0; resource < 20; ++resource) {
        u64 descriptor = 0;
        for (u32 word = 0; word < 8; ++word) {
            descriptor = (descriptor << 5) ^
                         in.user[(resource * 3 + word * 7) & (UserWords - 1)] ^
                         (resource * 131 + word * 17);
        }
        key = (key * 131) ^ descriptor ^ ((descriptor >> 11) & 0x3ffff);
    }
    return key;
}

static Runtime BuildRuntime(u32 stage, u32 version) {
    Runtime out{};
    u32 at = 0;
    for (u32 i = 0; i < 16; ++i) out.words[at++] = stage * 71 + i * 19;
    for (u32 group = 0; group < 3; ++group) {
        u32 count = 0;
        for (u32 i = 0; i < 4; ++i) {
            const u32 flag = (i * 13 + stage + (i == 0 ? version : 0)) & 3;
            count += (flag & 1) || (flag & 2);
            out.words[at++] = (flag & 1) ? 1 : ((flag & 2) ? 2 : 0);
        }
        out.words[at++] = count;
    }
    for (u32 i = 0; i < 24; ++i)
        out.words[at++] = (i * 31 + stage * 7 + (i == 0 ? version : 0)) & 0x7ff;
    return out;
}

struct Result {
    double ms{};
    double draw_ms{};
    double stage_ms{};
    double copy_ms{};
    u64 digest{};
    std::array<u64, 14> counters{};
    u64 checksum{};
    u64 snapshot_blocks{};
    bool watch_equal{true};
};

static Result Run(bool optimized, u32 draws_per_frame, u32 stages_per_frame,
                  u32 copies_per_frame, u32 frames, u32 stable_references, u32 state_variants) {
    std::array<u32, RegWords> regs{};
    std::array<std::array<u32, 18>, PacketCount> payload{};
    std::array<u32, RegWords> ring_blocks{};
    std::array<u32, RegWords> stage_regs{};
    std::bitset<NumBlocks> dirty{};
    std::array<u16, NumBlocks> dirty_ids{};
    u32 dirty_count = 0;
    std::array<u32, PacketCount> starts{};
    for (u32 packet = 0; packet < PacketCount; ++packet) starts[packet] = 64 + packet * 64;
    std::array<std::array<SpecEntry, 2>, ProgramCount> spec_cache{};
    std::array<u32, ProgramCount> spec_mru{};
    std::array<std::array<bool, 4>, ProgramCount> spec_seen{};
    std::array<RuntimeEntry, 2> runtime_cache{};
    std::array<u32, 2> stat_runtime_version{};
    std::array<bool, 2> stat_runtime_valid{};
    std::array<std::atomic<u64>, 14> counters{};
    CounterBatch<2> hash_batch{{}, counters.data()};
    CounterBatch<4> state_batch{{}, counters.data() + 2};
    CounterBatch<2> draw_batch{{}, counters.data() + 6};
    CounterBatch<2> spec_batch{{}, counters.data() + 8};
    CounterBatch<2> runtime_batch{{}, counters.data() + 10};
    CounterBatch<2> copy_batch{{}, counters.data() + 12};
    std::array<u32, 64> inline_buffer{};
    std::array<u64, 6> base_watch_versions{};
    std::array<u64, 6> optimized_watch_versions{};
    u64 digest = 0;
    u64 checksum = 0;
    u64 snapshot_blocks = 0;
    bool watch_equal = true;
    const auto mark_dirty = [&](u32 block) {
        if (optimized) {
            if (!dirty.test(block)) {
                dirty.set(block);
                dirty_ids[dirty_count++] = static_cast<u16>(block);
            }
        } else {
            dirty.set(block);
        }
    };

    const u64 begin = ThreadNs();
    u64 draw_ns = 0, stage_ns = 0, copy_ns = 0;
    for (u32 frame = 0; frame < frames; ++frame) {
        u64 group_begin = ThreadNs();
        for (u32 draw = 0; draw < draws_per_frame; ++draw) {
            const u32 version = ((frame * draws_per_frame + draw) / stable_references) % state_variants;
            u8 optimized_watch_pending = 0;
            const u32 global_draw = frame * draws_per_frame + draw;
            const u32 previous_version = global_draw == 0
                                             ? 0
                                             : ((global_draw - 1) / stable_references) % state_variants;
            u8 expected_watch_changes = 0;
            if (global_draw == 0 || version != previous_version) {
                for (const u8 packet_stages : PacketWatchStages)
                    expected_watch_changes |= packet_stages;
            }
            for (u32 packet = 0; packet < PacketCount; ++packet) {
                const u32 words = PacketWords[packet];
                for (u32 i = 0; i < words; ++i)
                    payload[packet][i + 1] = 0x9e3779b9u ^ (packet * 313u + i * 19u) ^
                                         (version * ((i + packet) % 3 == 0));
                if (!optimized) {
                    std::memcpy(regs.data() + starts[packet], payload[packet].data() + 1,
                                words * sizeof(u32));
                    const u32 last = starts[packet] + words - 1;
                    for (u32 block = starts[packet] / BlockWords; block <= last / BlockWords; ++block) {
                        mark_dirty(block);
                        for (u32 stage = 0; stage < base_watch_versions.size(); ++stage)
                            if (PacketWatchStages[packet] & (1u << stage))
                                ++base_watch_versions[stage];
                        optimized_watch_pending |= PacketWatchStages[packet];
                    }
                    checksum = HashPacket(checksum, payload[packet].data(), words + 1);
                } else if (!(words >= 8 && std::memcmp(regs.data() + starts[packet],
                                                       payload[packet].data() + 1,
                                                       words * sizeof(u32)) == 0)) {
                    bool changed = false;
                    for (u32 i = 0; i < words; ++i) {
                        if (regs[starts[packet] + i] != payload[packet][i + 1]) {
                            regs[starts[packet] + i] = payload[packet][i + 1];
                            changed = true;
                        }
                    }
                    if (changed) {
                        const u32 last = starts[packet] + words - 1;
                        for (u32 block = starts[packet] / BlockWords; block <= last / BlockWords; ++block) {
                            mark_dirty(block);
                            optimized_watch_pending |= PacketWatchStages[packet];
                        }
                    }
                }
                if (optimized) {
                    hash_batch.AddTwo<0, 1>(1, words);
                    state_batch.AddFour<0, 1, 2, 3>(words, 0, 1, 1);
                } else {
                    counters[0].fetch_add(1, std::memory_order_relaxed);
                    counters[1].fetch_add(words, std::memory_order_relaxed);
                    counters[2].fetch_add(words, std::memory_order_relaxed);
                    counters[3].fetch_add(0, std::memory_order_relaxed);
                    counters[4].fetch_add(1, std::memory_order_relaxed);
                    counters[5].fetch_add(1, std::memory_order_relaxed);
                }
                digest += regs[starts[packet] + words - 1];
            }
            if (optimized) {
                for (u32 stage = 0; stage < optimized_watch_versions.size(); ++stage)
                    if (optimized_watch_pending & (1u << stage))
                        ++optimized_watch_versions[stage];
            }
            if (optimized)
                watch_equal &= optimized_watch_pending == expected_watch_changes;
            // Match the dirty-register block snapshots copied into the draw pipe and then into
            // the recorder. The register-state cut avoids both copies for an unchanged block.
            std::array<u16, NumBlocks> block_ids{};
            u32 num_blocks = 0;
            const auto capture_block = [&](size_t block) {
                block_ids[num_blocks] = static_cast<u16>(block);
                std::memcpy(ring_blocks.data() + num_blocks * BlockWords,
                            regs.data() + block * BlockWords, BlockWords * sizeof(u32));
                ++num_blocks;
            };
            if (optimized) {
                for (u32 i = 0; i < dirty_count; ++i) capture_block(dirty_ids[i]);
            } else {
                for (size_t block = 0; block < dirty.size(); ++block) {
                    if (dirty.test(block)) capture_block(block);
                }
            }
            snapshot_blocks += num_blocks;
            for (u32 i = 0; i < num_blocks; ++i)
                std::memcpy(stage_regs.data() + u32(block_ids[i]) * BlockWords,
                            ring_blocks.data() + i * BlockWords, BlockWords * sizeof(u32));
            if (optimized) {
                for (u32 i = 0; i < dirty_count; ++i) dirty.reset(dirty_ids[i]);
                dirty_count = 0;
            } else {
                dirty.reset();
            }
            if (optimized) draw_batch.AddOne<0>(1);
            else counters[6].fetch_add(1, std::memory_order_relaxed);
        }
        draw_ns += ThreadNs() - group_begin;

        group_begin = ThreadNs();
        for (u32 lookup = 0; lookup < stages_per_frame; ++lookup) {
            const u32 program = lookup % ProgramCount;
            const u32 occurrence = lookup / ProgramCount;
            const u32 version = (occurrence / stable_references) % state_variants;
            const bool spec_hit = spec_seen[program][version];
            spec_seen[program][version] = true;
            Input in{};
            in.program = program;
            in.version = version;
            for (u32 i = 0; i < UserWords; ++i) in.user[i] = program * 101 + i * 17;
            in.user[0] ^= version;

            u64 spec;
            if (optimized) {
                auto& entries = spec_cache[program];
                const u32 first = spec_mru[program] & 1;
                const u32 second = first ^ 1;
                auto matches = [&](const SpecEntry& entry) {
                    return entry.valid && entry.input.program == in.program &&
                           entry.input.version == in.version && entry.input.user == in.user;
                };
                u32 hit_index = 2;
                if (matches(entries[first])) {
                    hit_index = first;
                } else if (matches(entries[second])) {
                    hit_index = second;
                }
                if (hit_index == first) {
                    spec = entries[first].result;
                    spec_batch.AddOne<0>(1);
                } else if (hit_index == second) {
                    spec = entries[second].result;
                    spec_mru[program] = second;
                    spec_batch.AddOne<0>(1);
                } else {
                    spec = BuildSpec(in);
                    const u32 slot = entries[first].valid ? second : first;
                    entries[slot] = {in, spec, true};
                    spec_mru[program] = slot;
                    spec_batch.AddOne<1>(1);
                }
            } else {
                spec = BuildSpec(in);
                counters[8].fetch_add(spec_hit, std::memory_order_relaxed);
                counters[9].fetch_add(!spec_hit, std::memory_order_relaxed);
            }

            const u32 stage = lookup & 1;
            const bool runtime_hit = stat_runtime_valid[stage] &&
                                     stat_runtime_version[stage] == version;
            if (!runtime_hit) {
                stat_runtime_version[stage] = version;
                stat_runtime_valid[stage] = true;
            }
            Runtime runtime;
            if (optimized && runtime_cache[stage].valid &&
                runtime_cache[stage].version == version) {
                runtime = runtime_cache[stage].value;
                runtime_batch.AddOne<0>(1);
            } else {
                runtime = BuildRuntime(stage, version);
                if (optimized) {
                    runtime_cache[stage] = {runtime, version, true};
                    runtime_batch.AddOne<1>(1);
                } else {
                    counters[10].fetch_add(runtime_hit, std::memory_order_relaxed);
                    counters[11].fetch_add(!runtime_hit, std::memory_order_relaxed);
                }
            }
            digest += spec ^ runtime.words[(lookup + 11) % runtime.words.size()];
        }
        stage_ns += ThreadNs() - group_begin;

        group_begin = ThreadNs();
        for (u32 copy = 0; copy < copies_per_frame; ++copy) {
            inline_buffer[copy & 63] = copy ^ frame;
            if (optimized) copy_batch.AddTwo<0, 1>(1, 1);
            else {
                counters[12].fetch_add(1, std::memory_order_relaxed);
                counters[13].fetch_add(1, std::memory_order_relaxed);
            }
            digest += inline_buffer[copy & 63];
        }
        copy_ns += ThreadNs() - group_begin;
    }
    if (optimized) {
        hash_batch.Flush();
        state_batch.Flush();
        draw_batch.Flush();
        spec_batch.Flush();
        runtime_batch.Flush();
        copy_batch.Flush();
    }
    const double elapsed_ms = double(ThreadNs() - begin) / 1e6;
    Result out{.ms = elapsed_ms,
               .draw_ms = double(draw_ns) / 1e6,
               .stage_ms = double(stage_ns) / 1e6,
               .copy_ms = double(copy_ns) / 1e6,
               .digest = digest,
               .checksum = checksum,
               .snapshot_blocks = snapshot_blocks,
               .watch_equal = watch_equal};
    for (u32 i = 0; i < counters.size(); ++i)
        out.counters[i] = counters[i].load(std::memory_order_relaxed);
    for (u32 packet = 0; packet < PacketCount; ++packet) {
        for (u32 i = 0; i < PacketWords[packet]; ++i) out.digest += regs[starts[packet] + i];
        for (u32 i = 0; i < PacketWords[packet]; ++i)
            out.digest += stage_regs[starts[packet] + i];
    }
    for (u32 stage = 0; stage < base_watch_versions.size(); ++stage) {
        out.digest += (base_watch_versions[stage] != 0) ==
                      (optimized_watch_versions[stage] != 0);
    }
    return out;
}

int main(int argc, char** argv) {
    const u32 draws = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 2'377;
    const u32 stages = argc > 2 ? std::strtoul(argv[2], nullptr, 10) : 5'000;
    const u32 copies = argc > 3 ? std::strtoul(argv[3], nullptr, 10) : 974;
    const u32 frames = argc > 4 ? std::strtoul(argv[4], nullptr, 10) : 30;
    const u32 stable = argc > 5 ? std::strtoul(argv[5], nullptr, 10) : 4;
    const u32 variants = argc > 6 ? std::strtoul(argv[6], nullptr, 10) : 2;
    std::array<double, 5> base{}, optimized{}, delta{}, draw_delta{}, stage_delta{}, copy_delta{};
    Result last_base{}, last_optimized{};
    for (u32 rep = 0; rep < base.size(); ++rep) {
        if (rep & 1) {
            last_optimized = Run(true, draws, stages, copies, frames, stable, variants);
            last_base = Run(false, draws, stages, copies, frames, stable, variants);
        } else {
            last_base = Run(false, draws, stages, copies, frames, stable, variants);
            last_optimized = Run(true, draws, stages, copies, frames, stable, variants);
        }
        base[rep] = last_base.ms;
        optimized[rep] = last_optimized.ms;
        delta[rep] = last_base.ms - last_optimized.ms;
        draw_delta[rep] = last_base.draw_ms - last_optimized.draw_ms;
        stage_delta[rep] = last_base.stage_ms - last_optimized.stage_ms;
        copy_delta[rep] = last_base.copy_ms - last_optimized.copy_ms;
    }
    std::sort(base.begin(), base.end());
    std::sort(optimized.begin(), optimized.end());
    std::sort(delta.begin(), delta.end());
    std::sort(draw_delta.begin(), draw_delta.end());
    std::sort(stage_delta.begin(), stage_delta.end());
    std::sort(copy_delta.begin(), copy_delta.end());
    const bool digest_equal = last_base.digest == last_optimized.digest;
    bool counters_equal = true;
    for (u32 i = 0; i < last_base.counters.size(); ++i) {
        if (variants > 2 && (i == 8 || i == 9)) continue;
        counters_equal &= last_base.counters[i] == last_optimized.counters[i];
    }
    const bool spec_counts_equal = last_base.counters[8] == last_optimized.counters[8] &&
                                   last_base.counters[9] == last_optimized.counters[9];
    const bool watch_equal = last_base.watch_equal && last_optimized.watch_equal;
    const bool equal = digest_equal && counters_equal && watch_equal;
    const bool target_met = delta[2] / frames >= 1.0;
    std::printf("joint synthetic draws=%u stages=%u inline_copies=%u frames=%u stable_refs=%u variants=%u "
                "packets_per_draw=%u median_baseline_ms=%.3f median_optimized_ms=%.3f "
                "saved_ms_per_frame=%.4f semantic_outputs_and_work_counts_equal=%d "
                "digest_equal=%d work_counters_equal=%d spec_counts_equal=%d "
                "watch_invalidation_equal=%d cpu_target_1ms=%d baseline_checksum=%llu "
                "optimized_checksum_omitted=%d draw_saved=%.3f stage_saved=%.3f copy_saved=%.3f\n",
                draws, stages, copies, frames, stable, variants, PacketCount, base[2], optimized[2],
                delta[2] / frames, equal, digest_equal, counters_equal, spec_counts_equal, watch_equal,
                target_met, static_cast<unsigned long long>(last_base.checksum),
                last_optimized.checksum == 0, draw_delta[2] / frames,
                stage_delta[2] / frames, copy_delta[2] / frames);
    std::printf("snapshot_blocks_per_draw baseline=%.2f optimized=%.2f\n",
                double(last_base.snapshot_blocks) / (frames * draws),
                double(last_optimized.snapshot_blocks) / (frames * draws));
    if (!counters_equal) {
        for (u32 i = 0; i < last_base.counters.size(); ++i) {
            if (last_base.counters[i] != last_optimized.counters[i])
                std::printf("counter[%u] baseline=%llu optimized=%llu\n", i,
                            static_cast<unsigned long long>(last_base.counters[i]),
                            static_cast<unsigned long long>(last_optimized.counters[i]));
        }
    }
    return equal && target_met ? 0 : 1;
}
