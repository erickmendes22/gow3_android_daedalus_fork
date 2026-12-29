// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <vector>
#include <initializer_list>
#include <cstring>
namespace Gow57 {
using W=uint32_t;
inline bool movable(W op,W mode) {
    if ((mode&65536) && (op==61 || op==12 || (op>=86 && op<=98)))return true;
    return op==65 || op==79 || op==80 || op==81 || op==82 || op==83 ||
        (op>=109 && op<=116) || op==124 || (op>=126 && op<=148) ||
        (op>=154 && op<=191) || (op>=194 && op<=205);
}
// Stable dependency ordering inside a single straight-line run. All memory
// operations retain relative order except plain loads in selected runs. Control flow and derivatives stay fixed.
inline bool ordered(const W* p,W mode) {
    if ((mode&262144u) && (*p&65535)==61 && (*p>>16)==4)return false;
    return !movable(*p&65535,0);
}
inline bool order(std::vector<W>& code,W mode) {
    if (!mode || code.size()<6 || code[0]!=0x07230203 || !code[3] || code[3]>1048576) return false;
    std::vector<W> level(code[3],0),tmp;
    struct Item { W offset, depth, key; };
    std::vector<Item> items;
    const W limit=(mode&524288u)?2u+((mode>>4)&7):(8u<<((mode>>4)&7));
    bool changed=false;
    for (W i=5;i<code.size();) {
        W n=code[i]>>16;
        if (!n || n>code.size()-i) return false;
        if (!movable(code[i]&65535,mode)) { i+=n; continue; }
        const W start=i;
        const auto fence=[&](W pos){
            if(!(mode&262144u))return false;
            W op=code[pos]&65535;
            return op==12 || (op>=87 && op<=98) || (op==61 && (code[pos]>>16)!=4);
        };
        if(fence(i)){ i+=n;continue; }
        items.clear(); W last=0;
        while(i<code.size() && movable(code[i]&65535,mode) && !fence(i) && items.size()<limit) {
            n=code[i]>>16;
            if(n<4 || n>code.size()-i || code[i+2]>=level.size())return false;
            W depth=1;
            for(W j=3;j<n;j++){
                W id=code[i+j];
                if(id<level.size())depth=std::max(depth,1+level[id]);
            }
            // Preserve order of every load, image operation and extended instruction.
            if(ordered(&code[i],mode)){depth=std::max(depth,last+1);last=depth;}
            level[code[i+2]]=depth;
            W key=(mode&2)?(code[i]&65535):0;
            if (mode&4)key=code[i+2]*((mode>>7)*2u+0x9e3779b9u);
            items.push_back({i,depth,key}); i+=n;
        }
        for(auto m:items)level[code[m.offset+2]]=0;
        if(items.size()<2)continue;
        if(mode&131072u) {
            W next=0;
            for(auto it=items.rbegin();it!=items.rend();++it){
                W at=it->offset, rank=level[code[at+2]]+1;
                if(ordered(&code[at],mode)){rank=std::max(rank,next+1);next=rank;}
                it->depth=~rank;
                for(W j=3;j<(code[at]>>16);++j) {
                    W id=code[at+j];
                    if(id<level.size())level[id]=std::max(level[id],rank);
                }
            }
            for(W j=start;j<i;++j)if(code[j]<level.size())level[code[j]]=0;
        }
        std::sort(items.begin(),items.end(),[mode](Item a,Item b){
            if(a.depth!=b.depth)return a.depth<b.depth;
            if(a.key!=b.key)return (mode&8)?a.key>b.key:a.key<b.key;
            return (mode&1)?a.offset>b.offset:a.offset<b.offset;
        });
        tmp.clear();
        for(auto m:items){
            const auto first=code.begin()+m.offset;
            tmp.insert(tmp.end(),first,first+(*first>>16));
        }
        if(!std::equal(tmp.begin(),tmp.end(),code.begin()+start)){
            std::copy(tmp.begin(),tmp.end(),code.begin()+start);changed=true;
        }
    }
    return changed;
}
}

namespace Gow57 {
inline bool enabled() {
    static const bool active=std::getenv("GOW2018_SCHEDULE57")!=nullptr;
    return active;
}
struct Entry { W shader, words, signature, mode; };
inline constexpr Entry entries[]={
        {0x03ef4724, 1437, 0x9d765e03u, 1},
        {0x0636fecd, 7712, 0xa58980c3u, 12},
        {0x08da5de0, 1479, 0xe6770af3u, 458785},
        {0x0c0821f3, 4483, 0x6fb15f00u, 589873},
        {0x1001f50a, 3692, 0x04c3a7aau, 196672},
        {0x10a9fbe3, 2207, 0xad20cfcfu, 65537},
        {0x1ec2004d, 2635, 0xbb67e7f3u, 65548},
        {0x22304504, 18480, 0x6b4fe312u, 196650},
        {0x2b5ba6df, 6434, 0x62e111a3u, 131106},
        {0x347e86aa, 2461, 0xb4e6ad08u, 1},
        {0x39db1181, 25052, 0x92dce186u, 4},
        {0x3a10cf77, 1437, 0xe2be2d29u, 1},
        {0x3fc2e8e7, 7487, 0x67b6c4f0u, 458796},
        {0x40883607, 3951, 0x41ba4d92u, 196620},
        {0x42ba6f62, 9834, 0x27a2207cu, 10},
        {0x47a2553a, 4483, 0xc0f94eecu, 721020},
        {0x5741fa66, 1437, 0xb9c17f8fu, 1},
        {0x5cadb8bf, 8040, 0x4ae3c968u, 983164},
        {0x6dfae2f0, 4560, 0x1bbd68f3u, 65537},
        {0x700eff7f, 2493, 0x7cd386b6u, 524289},
        {0x7141ab56, 3727, 0x763741afu, 65600},
        {0x74ee7cd0, 8394, 0xcff2f9dfu, 2},
        {0x7605787f, 5724, 0x164c67b2u, 2},
        {0x77a8eb18, 8009, 0x56d6d079u, 327682},
        {0x788c8697, 16943, 0x8e07227eu, 458768},
        {0x86d83dbb, 2393, 0x55b6b6eeu, 1},
        {0x8e52e8f0, 5077, 0x6159529au, 458801},
        {0x9775f639, 7193, 0xb36c00abu, 589946},
        {0x9ba4b2a3, 3692, 0x8ca8a656u, 196673},
        {0xa78f6982, 7187, 0xf533e3a1u, 196672},
        {0xa8f70e3b, 3680, 0xaddbe0b3u, 852012},
        {0xa9edd531, 8416, 0x0dd1ac2eu, 196626},
        {0xad7f16ea, 3843, 0x93a4af48u, 458764},
        {0xaf0f9b88, 2264, 0x585f36a4u, 1},
        {0xb15f7fbe, 20984, 0x354a477bu, 720915},
        {0xbbad6a08, 31126, 0x196ef232u, 60},
        {0xbd0dd279, 3852, 0xe2bd689cu, 983100},
        {0xbe9dcbe1, 4005, 0x18a3ab2bu, 196676},
        {0xc34f87d7, 4001, 0x82732a32u, 983089},
        {0xc3f80bc5, 3576, 0xe35449d5u, 458804},
        {0xc6d0b871, 9274, 0xd0cfdbefu, 196684},
        {0xc8c22d99, 15660, 0xddd26d14u, 65568},
        {0xd127d058, 6515, 0xf13113fau, 524362},
        {0xd4eee789, 7412, 0xb5fedaf4u, 65612},
        {0xe55d6ae0, 5800, 0x8964560eu, 196624},
        {0xe691125b, 6068, 0x46be1ed2u, 131136},
        {0xe691125b, 6068, 0x9f70bd96u, 131136},
        {0xe691125b, 6068, 0xea52478eu, 131136},
        {0xf4fcbb5a, 4695, 0x5b105de4u, 131073},
        {0xf50915d7, 4171, 0x950d15bcu, 196641},
        {0xf5eeee1e, 2863, 0x17509b6au, 1},
        {0xf6282446, 7207, 0x5a873358u, 196612},
        {0xf6531655, 4495, 0xf0c1e669u, 65563},
        {0xf7b9ea89, 2863, 0x47f87b1cu, 1},
        {0xffa1cb1e, 3593, 0x03bb8d13u, 65568},
};
// The tiled list compactor uses local IDs 0..8 as class counter owners.
// With two valid rows the original swizzle excludes IDs 0..3. Keep the
// interior mapping and enumerate only that partial group in row order.
inline bool tiles58(uint64_t id) {
    return id == 0x417fd8da && std::getenv("GOW2018_TILES58") != nullptr;
}
inline bool remap58(std::vector<W>& code) {
    if (code.size() != 4799 || code[3] != 752) return false;
    W hash = 2166136261u;
    for (W word : code) hash = (hash ^ word) * 16777619u;
    if (hash != 0x0b5c826au) return false;
    // This exact module has u32 type 10, bool type 3, lane 186,
    // group origin (202,207), tile height 221 and constants 2,3,7.
    // Rename only the two swizzled sums. All uses, including bounds
    // tests and linear indices, see the same selected coordinates.
    constexpr W add = (5u << 16) | 128u;
    constexpr W select = (6u << 16) | 169u;
    if (code[1429] != add || code[1434] != add ||
        code[1431] != 222 || code[1436] != 223) return false;
    code[1431] = 752;
    code[1436] = 753;
    code.insert(code.begin() + 1439, {
        add, 10, 754, 207, 195,
        (5u << 16) | 170u, 3, 755, 754, 221, // baseY + 2 == tile height
        (5u << 16) | 199u, 10, 756, 186, 284, // lane & 7
        (5u << 16) | 194u, 10, 757, 186, 197, // lane >> 3
        add, 10, 758, 202, 756,
        add, 10, 759, 207, 757,
        select, 10, 222, 755, 758, 752,
        select, 10, 223, 755, 759, 753
    });
    code[3] = 760;
    return true;
}

// R87 runs after the original schedule, including on disk-cache warmup.
// Both signatures include the entire module, including descriptor layout.
// A permutation or scheduler change must leave the previous code intact.
struct Profile87 { W shader, words, mode; uint64_t before, after; };
inline constexpr Profile87 profiles87[] = {
    {0x02cd57bbu, 8684, 196673, 0x5444b3d726860467ull, 0x94c4671036091e93ull},
    {0x02cd57bbu, 8684, 196673, 0x5b7095ad36cb0b8aull, 0x36629d6f91042a06ull},
    {0x02cd57bbu, 8684, 196673, 0xa2841d3c592ebba0ull, 0x6eb2d3f4d6f5d736ull},
    {0x02cd57bbu, 8684, 196673, 0xa8af404171ecf2e6ull, 0x70db486c01d54f82ull},
    {0x02cd57bbu, 8684, 196673, 0xe4ba97dc0892578eull, 0xff0ff10abf1e374aull},
    {0x02cd57bbu, 8684, 196673, 0xf997cf150e26469dull, 0x5177c7db38c826a9ull},
    {0x2213b4bau, 14457, 196609, 0x33b504f3641bf5cfull, 0x3a74e2770007d5a9ull},
    {0x58713bf8u, 2055, 524353, 0x10ee988e553d30adull, 0xce5d61069b5d0c65ull},
    {0x719ac81du, 4835, 65580, 0x03d2dce1748e7c24ull, 0x8c6e1e38c5a63b30ull},
    {0x9ba4b2a3u, 3692, 524332, 0x4c6b742cc3312888ull, 0x5810cc59dd6d5344ull},
    {0xa8f70e3bu, 3680, 65537, 0x66716c5bdae677cfull, 0x3fe4fcd5ae793bcbull},
    {0xac0cf907u, 3857, 131137, 0x1912ae9324cff347ull, 0x814930c7d2cac9cdull},
    {0xad3e8d87u, 11321, 44, 0x2f9628de467c5889ull, 0x5af60685b60cacd9ull},
    {0xad3e8d87u, 11321, 44, 0x46f6a5c8fc54bd8dull, 0xfeede854defaaf05ull},
    {0xc6d0b871u, 9274, 131116, 0x81d1fce15b085409ull, 0x07da366779dfc63bull},
    {0xc8c22d99u, 15660, 65601, 0x134d716997869908ull, 0x11ecfc48049f0efcull},
    {0xf50915d7u, 4171, 65601, 0x91ab3b08b7787a00ull, 0xf0239c4b7ff9e22eull},
};
inline uint64_t fingerprint87(const std::vector<W>& code) {
    uint64_t value = 14695981039346656037ull;
    for (W word : code) value = (value ^ word) * 1099511628211ull;
    return value;
}
inline bool targeted87(uint64_t id) {
    for (const auto& row : profiles87) if (id == row.shader) return true;
    return false;
}
inline bool try87(std::vector<W>& code, uint64_t id, const Profile87& row) {
    if (id != row.shader || code.size() != row.words ||
        fingerprint87(code) != row.before) return false;
    auto next = code;
    if (!order(next, row.mode) || fingerprint87(next) != row.after) return false;
    code.swap(next);
    return true;
}
// Exact post-R57 module only. LocalSize = (64,1,1), %88 = LocalInvocationID.x.
// For lanes 0..63, (lane*6554)>>16 is floor(lane/10), the remainder
// is always <10, and the first five rows are precisely lanes <50.
// Keep the workgroup shape, shared memory, barriers and fetches unchanged.
inline bool tile89(std::vector<W>& code,uint64_t id) {
    if (id!=0x2b5ba6df || code.size()!=6434 || code[3]!=1011 ||
        fingerprint87(code)!=0x7958a68324a3f6edull) return false;
    auto next=code;
    const W limit=next[3]++;
    next[2318]=(5u<<16)|176u; // OpULessThan, same boolean result %105
    next[2321]=88;
    next[2322]=limit;
    next.erase(next.begin()+2298,next.begin()+2308);
    next.insert(next.begin()+2174,{(4u<<16)|43u,10u,limit,50u});
    if (!order(next,720897u) || fingerprint87(next)!=0xc7202813d4ec36a1ull) return false;
    code.swap(next);
    static std::atomic_flag logged{};
    if (!logged.test_and_set(std::memory_order_relaxed))
        std::fprintf(stderr,"GOW89 tile predicate selected\n");
    return true;
}
inline bool apply87(std::vector<W>& code, uint64_t id) {
    if (!enabled()) return false;
    for (const auto& row : profiles87) {
        if (!try87(code, id, row)) continue;
        static std::atomic<unsigned> hits{};
        const auto count = hits.fetch_add(1, std::memory_order_relaxed) + 1;
        if (count <= 32 || !(count % 128))
            std::fprintf(stderr, "GOW87 optimized=%u shader=%08x words=%zu mode=%u\n",
                         count, W(id), code.size(), row.mode);
        return true;
    }
    return false;
}

// Match the entire module after the earlier schedules. A cache hit and a
// fresh compilation must produce identical words. Never chain two entries.
inline constexpr Profile87 profiles90[] = {
    {0x04476fa2u, 15683, 524332, 0x75c6701ac6f04b83ull, 0xda484499f442fbe3ull},
    {0x19ccd2fbu, 4125, 196673, 0xf8da8aa8565eac2cull, 0x2767f0487ef1a85eull},
    {0x1a0cbb24u, 9125, 65601, 0x31ef96dadf40dee6ull, 0x9a2e2f954091eb32ull},
    {0x1a0cbb24u, 9125, 65601, 0x6c86f789335ea5fdull, 0x9c318931845a851dull},
    {0x2284cc6au, 18022, 131137, 0xf73ed85d4733934eull, 0x49488afbb23c229eull},
    {0x275a17abu, 3867, 720972, 0x259b36f8dab06714ull, 0x81e6bd6d816d7cb0ull},
    {0x2928a54du, 5514, 65580, 0x4d6d1d392cf45269ull, 0x65c86ee802beb1d7ull},
    {0x2f0badd7u, 5919, 131073, 0x5eefff7bbeb67646ull, 0xdcc178c72d229d30ull},
    {0x3b20bb15u, 21607, 720972, 0x7afa003b5320035aull, 0x613c0f79f35f996cull},
    {0x4f774430u, 3734, 1, 0x63822444d635f42bull, 0xb24c0904f7e8e5fdull},
    {0x5aaf6262u, 21530, 131074, 0xce6b930edf0236e6ull, 0x74966feb0ec7ac26ull},
    {0x7141ab56u, 3727, 1, 0xf35f18393579999dull, 0x9a82c321d34590f1ull},
    {0x7e5599a1u, 7691, 131148, 0x52287d62d4b43190ull, 0xd2dd104a15700e7cull},
    {0xa64a8844u, 4015, 720972, 0xd5be6e4d55620cd4ull, 0xb421a8f3a3279f94ull},
    {0xb000835bu, 7950, 65568, 0xef583ead9dfda7d7ull, 0x6480704aa82858d9ull},
    {0xcb004ce6u, 17064, 196609, 0x84a5ee71f11e4770ull, 0x42b1693b2d2a8616ull},
    {0xeaa12ab6u, 15186, 65537, 0x4c6a7d7723786d92ull, 0x47fbe2198c87e41aull},
    {0xf4dd8677u, 16084, 720972, 0x77a8b7d6b7ab96bdull, 0xfdf2f57583d9e64dull},
};
inline bool targeted90(uint64_t id) {
    for (const auto& row : profiles90) if (id == row.shader) return true;
    return false;
}
inline bool apply90(std::vector<W>& code,uint64_t id) {
    if (!enabled()) return false;
    for (const auto& row : profiles90)
        if (try87(code,id,row)) return true;
    return false;
}
// Remove an already true left input of OpLogicalAnd only on exact modules.
// In directly guarded blocks the only incoming edge tests that input.
// For depth cutouts, the edge is bypass || !sampleRejected. The first
// phi returns true on bypass and !sampleRejected on the other edge.
// Preserve both branches, derivatives, texture operations and demotes.
struct Guard91 {
    W shader, words, mode, count;
    uint64_t before, after;
    W offsets[12];
};
inline constexpr Guard91 guards91[] = {
    {0x03ef4724u, 1437, 0, 1, 0xb2c95cf73a67f109ull, 0x459aae1612153e0cull, {1387}},
    {0x0e2f1fb6u, 1498, 0, 1, 0xbcfe588f1fef9dcfull, 0x9e37cdd47378d844ull, {1448}},
    {0x11b8c154u, 2189, 0, 1, 0x265c0520692ce5aeull, 0x74686e107e459da9ull, {2139}},
    {0x22304504u, 18096, 1, 10, 0x67067ff8beec3607ull, 0xc5f15d8503a0ab42ull, {17019, 14244, 13706, 13159, 12691, 12649, 9760, 8444, 7953, 7911}},
    {0x3a10cf77u, 1437, 0, 1, 0x42cd4f0da62e59d7ull, 0x78d8a74737121c56ull, {1387}},
    {0x4cce254eu, 791, 0, 1, 0x8da8a028ff7df762ull, 0x1e6008083697133dull, {754}},
    {0x4e666ee8u, 19558, 720972, 10, 0x126fd24f134cd149ull, 0xd529dd635e4262f9ull, {18420, 15463, 14813, 14154, 13569, 13522, 10521, 9065, 8462, 8420}},
    {0x572ce611u, 1543, 0, 1, 0x2c8818a9fff19c39ull, 0x66678856cb333539ull, {1493}},
    {0x5741fa66u, 1437, 0, 1, 0x8feb78656d04fa45ull, 0x226875c915f8c100ull, {1387}},
    {0x5fe5af59u, 27042, 196609, 2, 0x9aafe4a1f2405574ull, 0x9e061336d3b950aaull, {26750, 8930}},
    {0x962f9378u, 1437, 0, 1, 0x237f298c309c60b6ull, 0x727150f4649f9bf9ull, {1387}},
    {0x9ec17c26u, 15695, 131116, 10, 0xa9cf2933b17a7abbull, 0x6d733d758027bd0full, {14618, 11833, 11295, 10748, 10275, 10233, 7344, 6028, 5537, 5495}},
    {0xa9edd531u, 8416, 196609, 2, 0x617e45f75d76bbfcull, 0x70818e098b240efaull, {5495, 3527}},
    {0xb15f7fbeu, 20984, 65601, 10, 0xf8290f5af72ecc57ull, 0xf5519b099ab726a2ull, {19800, 16941, 16324, 15698, 15151, 15104, 12066, 10650, 10080, 10038}},
    {0xe97b3b64u, 1437, 0, 1, 0x992c382fa2515758ull, 0xe898ea500fd0f237ull, {1387}},
    {0xf004c2e5u, 1759, 0, 1, 0x5e89809fcf9cd941ull, 0x0fcf80923e249462ull, {1466}},
    {0xf3401786u, 10406, 65568, 3, 0xb37f1e4dbea97835ull, 0xba1a9719065a4c7full, {7159, 5469, 5380}},
};
inline bool targeted91(uint64_t id) {
    for (const auto& row : guards91) if (row.shader==id) return true;
    return false;
}
inline bool fold91(std::vector<W>& code,uint64_t id,const Guard91& row) {
    if (id!=row.shader || code.size()!=row.words || !row.count || row.count>12 ||
        fingerprint87(code)!=row.before) return false;
    auto next=code;
    // Descending offsets keep the remaining instruction positions stable.
    size_t end=next.size();
    for (W i=0;i<row.count;++i) {
        const size_t pos=row.offsets[i];
        if (pos<5 || pos>end || end-pos<5 || next[pos]!=((5u<<16)|167u)) return false;
        next[pos]=(4u<<16)|83u; // OpCopyObject; keep type, result and right operand.
        next.erase(next.begin()+pos+3);
        end=pos;
    }
    if (row.mode && !order(next,row.mode)) return false;
    if (fingerprint87(next)!=row.after) return false;
    code.swap(next);
    return true;
}
inline bool apply91(std::vector<W>& code,uint64_t id) {
    if (!enabled()) return false;
    for (const auto& row : guards91)
        if (id==row.shader) return fold91(code,id,row);
    return false;
}
// The HDR alpha channel carries signed view depth. Only repair pixels
// whose exact material tag identifies clear sky. Preserve signed effects.
// Work on the original module before scheduling, for both cold and warm loads.
inline bool sky95(std::vector<W>& code) {
    if(code.size()!=7187 || code[3]!=1125) return false;
    W sig=2166136261u;
    for(W w:code) sig=(sig^w)*16777619u;
    if(sig!=0xf533e3a1u) return false;
    std::vector<W> ops,constants;
    W next=code[3];
    auto emit=[&](W op,W type,std::initializer_list<W> args) {
        const W id=next++;
        ops.insert(ops.end(),{(W(args.size()+3)<<16)|op,type,id});
        ops.insert(ops.end(),args.begin(),args.end());
        return id;
    };
    auto literal=[&](W type,W bits) {
        const W id=next++;
        constants.insert(constants.end(),{(4u<<16)|43, type,id,bits});
        return id;
    };
    auto real=[&](float f) { W bits; std::memcpy(&bits,&f,sizeof(bits)); return literal(8,bits); };
    auto component=[&](W v,W c) { return emit(81,8,{v,c}); };
    auto both=[&](W a,W b) { return emit(167,3,{a,b}); };
    const W zero=31, dark=real(.01f), farZ=real(9000.f);
    const W z=component(490,3), g=component(490,1);
    // A stale tile can carry a distant surface, even where the guest
    // material buffer contains no surface. Its colour need not be black.
    const W mismatch=both(emit(186,3,{z,zero}),emit(184,3,{z,farZ}));
    // Far depth alone is ambiguous. Require corroboration from at least
    // two bright, far neighbours locally. Never chase a distant light.
    const W dimFar=both(emit(186,3,{z,farZ}),emit(184,3,{g,real(.04f)}));
    const W candidate=emit(166,3,{mismatch,dimFar});
    const W check=next++,repair=next++,finish=next++,join=next++;
    ops.insert(ops.end(),{(3u<<16)|247,join,0,(4u<<16)|250,candidate,check,join,
                          (2u<<16)|248,check});
    // fs_img11 is RGBA8 UNORM. Require the complete 0x000099ff tag.
    const W mat=emit(61,77,{97});
    const W tag=emit(95,20,{mat,175,2,30});
    const W green=component(tag,1);
    const W rg=both(emit(186,3,{component(tag,0),real(.999f)}),
                    both(emit(186,3,{green,real(.599f)}),emit(184,3,{green,real(.601f)})));
    const W ba=both(emit(180,3,{component(tag,2),zero}),emit(180,3,{component(tag,3),zero}));
    const W sky=both(rg,ba);
    ops.insert(ops.end(),{(3u<<16)|247,finish,0,(4u<<16)|250,sky,repair,finish,
                          (2u<<16)|248,repair});
    // Bound each fetch to the image. Reject foreground neighbours and
    // leave the sample alone if none carry a far-plane depth.
    unsigned w=1280,h=720;
    const char* res=std::getenv("GOW148_SKY_NATIVE");
    if (!res) res=std::getenv("GOW129_VIEWPORT");
    if (!res && std::getenv("GOW2018_FSR")) res=std::getenv("GOW3_RENDER_RES");
    if (res) {
        if (std::sscanf(res,"%ux%u",&w,&h)!=2 || !((w==1920&&h==1080)||(w==1280&&h==720)||(w==754&&h==424) || (w==854&&h==480)||
            (w==960&&h==540)||(w==640&&h==360))) return false;
    }
    // R148: a single axial tap distance leaves wide trails near moving
    // silhouettes. Only enter a wider ring if the previous one was empty.
    // Average the first supported ring instead of copying the last (+X) tap.
    const W width=literal(10,w),height=literal(10,h);
    const W one=real(1.f),negFar=real(-9000.f);
    const W black=emit(80,20,{zero,zero,zero,zero});
    const W doubleG=emit(129,8,{g,g});
    const W threshold=emit(169,8,{dimFar,emit(129,8,{doubleG,real(.02f)}),dark});
    const W minimum=emit(169,8,{dimFar,one,zero});
    W result=490, predecessor=repair, found=0;
    for (unsigned radius : {1u,2u,4u,8u}) {
        W more=0,merge=0;
        if (found) {
            more=next++; merge=next++;
            ops.insert(ops.end(),{(3u<<16)|247,merge,0,(4u<<16)|250,found,merge,more,
                                  (2u<<16)|248,more});
        }
        const W delta=literal(10,((13*h+360)/720)*radius);
        const W x[]={emit(130,10,{173,delta}),173,emit(128,10,{173,delta})};
        const W y[]={emit(130,10,{174,delta}),174,emit(128,10,{174,delta})};
        W total=black,count=zero,alpha=zero;
        for (int j=0;j<3;++j) for(int i=0;i<3;++i) {
            if (i==1 && j==1) continue;
            if (radius==1 && i!=1 && j!=1) continue;
            const W valid=both(emit(176,3,{x[i],width}),emit(176,3,{y[j],height}));
            const W uv=emit(80,14,{emit(169,10,{valid,x[i],173}),emit(169,10,{valid,y[j],174})});
            const W pixel=emit(95,20,{487,uv,2,30});
            const W depth=component(pixel,3);
            const W far=emit(166,3,{emit(186,3,{depth,farZ}),emit(184,3,{depth,negFar})});
            const W ok=both(valid,both(far,emit(186,3,{component(pixel,1),threshold})));
            const W mask=emit(80,23,{ok,ok,ok,ok});
            total=emit(129,20,{total,emit(169,20,{mask,pixel,black})});
            count=emit(129,8,{count,emit(169,8,{ok,one,zero})});
            alpha=emit(169,8,{ok,depth,alpha}); // signed depth must not average to zero
        }
        const W any=emit(186,3,{count,minimum});
        const W inv=emit(136,8,{one,emit(169,8,{any,count,one})});
        const W mean=emit(142,20,{total,inv});
        const W color=emit(82,20,{alpha,mean,3});
        const W local=emit(169,20,{emit(80,23,{any,any,any,any}),color,490});
        if (!merge) {
            result=local;
        } else {
            ops.insert(ops.end(),{(2u<<16)|249,merge,(2u<<16)|248,merge});
            result=emit(245,20,{result,predecessor,local,more});
            predecessor=merge;
        }
        // A dim far input already has far depth even on a miss. Only
        // the first ring needs an explicit hit test for these pixels.
        if (radius!=8) {
            const W zOut=component(result,3);
            found=radius==1 ? any :
                emit(166,3,{emit(186,3,{zOut,farZ}),emit(184,3,{zOut,negFar})});
        }
    }
    ops.insert(ops.end(),{(2u<<16)|249,finish,(2u<<16)|248,finish});
    const W recovered=emit(245,20,{result,predecessor,490,check});
    ops.insert(ops.end(),{(2u<<16)|249,join,(2u<<16)|248,join});
    const W corrected=emit(245,20,{recovered,finish,490,117});
    auto out=code;
    W fn=0,at=0,refs=0,edges=0;
    for(W i=5;i<out.size();) {
        const W n=out[i]>>16,op=out[i]&65535;
        if(!n || i+n>out.size()) return false;
        if(op==54 && !fn) fn=i;
        if(op==88 && n==7 && out[i+2]==490) at=i+n;
        if(op==81 && n==5 && out[i+3]==490) {out[i+3]=corrected; ++refs;}
        if(op==245) for(W j=4;j<n;j+=2) if(out[i+j]==117){out[i+j]=join;++edges;}
        i+=n;
    }
    if(!fn || at<=fn || refs!=3 || edges!=5) return false;
    out.insert(out.begin()+at,ops.begin(),ops.end());
    out.insert(out.begin()+fn,constants.begin(),constants.end());
    out[3]=next;
    code.swap(out);
    std::fprintf(stderr,"GOW95 sky depth recovery shader=a78f6982 rings=4 rev=149\n");
    return true;
}
inline bool useSky95(uint64_t id) {
    static const bool active=std::getenv("GOW95_SKY_720")!=nullptr;
    return active && id==0xa78f6982ULL;
}
// Permit contraction only on single-use products feeding user varyings.
// Backward closure rejects position, branches, memory addresses, phis,
// non-arithmetic consumers and any value shared with those paths.
inline bool material102(uint64_t id) {
    return id==0x41a05242 || id==0x719ac81d || id==0x5f895df0 || id==0x02cd57bb ||
           id==0x756d264b || id==0x3fe585d4 || id==0xe9c859f0 || id==0x8e37d92a;
}
template<class Words>
inline bool fragment102(const Words& w) {
    if (!enabled() || w.size()<6 || w[0]!=0x07230203) return false;
    for (size_t i=5;i<w.size();) {
        const W n=w[i]>>16;
        if (!n || n>w.size()-i) return false;
        if ((w[i]&65535)==15) return n>=4 && w[i+1]==4;
        i+=n;
    }
    return false;
}
inline unsigned varyings102(std::vector<W>& w, bool fragment=false) {
    if (w.size()<6 || w[0]!=0x07230203 || !w[3] || w[3]>65536 || w.size()>131072) return 0;
    const W bound=w[3];
    struct Info {
        W location{~W{0}}; bool output{}, ptr{}, strict{}, mul{}, reject{}, live{}, relax{};
        W uses{};
    };
    std::vector<Info> ids(bound);
    std::vector<W> body;
    bool entry=false, function=false;
    W outputs=0;
    for (W i=5;i<w.size();) {
        const W op=w[i]&65535, n=w[i]>>16;
        if (!n || n>w.size()-i) return 0;
        auto p=w.data()+i;
        if (op==15) {
            if (entry || n<4 || p[1]!=(fragment?4u:0u)) return 0;
            entry=true;
        }
        if (op==71 && n>=3 && p[1]<bound) {
            if (p[2]==30 && n==4) ids[p[1]].location=p[3];
            if (p[2]==42 && n==3) ids[p[1]].strict=true;
        }
        if (op==59 && n>=4 && p[2]<bound && p[3]==3) {
            auto& v=ids[p[2]];
            if (fragment && v.location>=5) return 0;
            if (v.location<5) outputs|=1u<<v.location;
            // Exclude fragment motion vectors (location 4) and built-ins.
            v.output=fragment ? v.location<4 : v.location!=~W{0};
        }
        if (op==54) {
            if (function) return 0;
            function=true;
        }
        if (function) {
            body.push_back(i);
            if (op==65 && n>=5 && p[2]<bound && p[3]<bound)
                ids[p[2]].ptr=ids[p[3]].output;
            if (op==133 && n==5 && p[2]<bound) ids[p[2]].mul=true;
            // Phi operands can be back edges, outside reverse instruction order.
            if (op==245) for (W k=3;k<n;k+=2) if (p[k]<bound) ids[p[k]].reject=true;
        }
        i+=n;
    }
    if (!entry || !function || (fragment && outputs!=31)) return 0;
    for (auto it=body.rbegin();it!=body.rend();++it) {
        const W* p=w.data()+*it;
        const W op=*p&65535, n=*p>>16;
        if (op==62 && n==3 && p[1]<bound && p[2]<bound &&
            (ids[p[1]].output || ids[p[1]].ptr)) {
            ids[p[2]].live=true;
            ++ids[p[2]].uses;
            continue;
        }
        const bool math=n>=4 && p[2]<bound &&
            (op==129 || op==131 || op==133 || op==136 || op==127 ||
             op==80 || op==81 || op==148 || op==142 || op==79 || op==12);
        const bool safe=math && ids[p[2]].live && !ids[p[2]].reject;
        for (W k=math?3:1;k<n;++k) if (p[k]<bound) {
            auto& arg=ids[p[k]];
            ++arg.uses;
            if (safe) arg.live=true;
            else arg.reject=true;
        }
    }
    unsigned pairs=0;
    for (W i:body) {
        auto p=w.data()+i;
        const W op=*p&65535;
        if ((op!=129 && op!=131) || (*p>>16)!=5 || p[2]>=bound) continue;
        auto& sum=ids[p[2]];
        if (!sum.strict || !sum.live || sum.reject) continue;
        for (W k=3;k<=4;++k) if (p[k]<bound) {
            auto& m=ids[p[k]];
            if (!m.mul || m.uses!=1 || !m.strict || m.reject || !m.live) continue;
            sum.relax=m.relax=true;
            ++pairs;
            break;
        }
    }
    if (!pairs) return 0;
    size_t dst=5;
    for (size_t i=5;i<w.size();) {
        const W n=w[i]>>16;
        if (!(n==3 && (w[i]&65535)==71 && w[i+2]==42 && w[i+1]<bound && ids[w[i+1]].relax)) {
            if (dst!=i) std::memmove(w.data()+dst,w.data()+i,n*sizeof(W));
            dst+=n;
        }
        i+=n;
    }
    w.resize(dst);
    return pairs;
}

// Exact pre/post fingerprints, using the same checks for cold and warm modules.
inline constexpr Profile87 compute109[] = {
    {0x36a43e99u,21259,202179,0xb2a09bedf9aadaefull,0xa805b0a1e0e4bcd9ull},
    {0x4939957cu,4519,723855,0x711434c890601ff2ull,0xe99aebbeb512928ull},
    {0x4939957cu,4519,723855,0x5d72e4f31bcd053aull,0x3056895c2995a1b8ull},
    {0x4939957cu,4519,723855,0xcc7ebf1b49ab98daull,0x1f91ab52d1f2c6c8ull},
    {0x4939957cu,4519,723855,0x27260b0a35ad9422ull,0x2bab7d5c94126c38ull},
};
inline bool fixed110(uint64_t id) {
    return id==0x69045f31 || id==0x4dd38678 || id==0x4cce254e;
}

// Only exact post-schedule modules. Keep all original bounds checks and stores.
inline bool work110(std::vector<W>& code,uint64_t id) {
    if (!fixed110(id)) return false;
    const auto sig=fingerprint87(code);
    std::vector<W> w;
    uint64_t expected{};
    if (id==0x69045f31 && code.size()==1195 && sig==0x78198f83d38477b1ull) {
        // Constant 4x4x4 volume fill. Replace the per-slice lane permutation
        // with LocalInvocationID. Every texel has exactly one writer.
        w=code;
        w[1038]=73; w[1043]=75; w[1048]=71;
        w.erase(w.begin()+1014,w.begin()+1019);
        w.erase(w.begin()+969,w.begin()+989);
        w.erase(w.begin()+949,w.begin()+959);
        w.erase(w.begin()+862,w.begin()+899);
        expected=0x77185fb2797361c7ull;
    } else if (id==0x4dd38678 && code.size()==1841 &&
               (sig==0xe77dd4fae5bb8618ull || sig==0x02b174626f46de0bull)) {
        // Fuse complementary selections and carry each true edge into
        // the final Phi. Never execute either arm speculatively.
        w=code;
        constexpr unsigned a=1393,b=1630,c=1669,d=1767;
        for (unsigned i=0;i<4;++i) {
            w[d+7*i+5]=w[b+7*i+7];
            w[d+7*i+6]=w[a+12];
        }
        w[a+5]=w[b+1]=w[d-1];
        w[a+10]=w[c+1];
        w.erase(w.begin()+b+2,w.begin()+c);
        w.erase(w.begin()+a,w.begin()+a+4);
        expected=sig==0xe77dd4fae5bb8618ull ? 0x981fcfefeb967f1eull : 0xde69fda6de42e865ull;
    } else if (id==0x4cce254e && code.size()==790 && sig==0x1e6008083697133dull) {
        // Guard both the source load and destination store with the
        // intersection of the two unsigned buffer bounds.
        w.assign(code.begin(),code.begin()+725);
        w.insert(w.end(),{5u<<16|172,3,77,69,76,5u<<16|172,3,80,67,76,
                          5u<<16|167,3,81,77,80,3u<<16|247,62,0,
                          4u<<16|250,81,59,62,2u<<16|248,59});
        w.insert(w.end(),code.begin()+739,code.begin()+749);
        w.insert(w.end(),code.begin()+767,code.begin()+776);
        w.insert(w.end(),{2u<<16|249,62,2u<<16|248,62});
        w.insert(w.end(),code.begin()+784,code.end());
        expected=0xa70a5d19058bdc35ull;
    } else return false;
    if (fingerprint87(w)!=expected) return false;
    code.swap(w);
    return true;
}

// Called only on an isolated single-instance vertex variant without
// fragment consumers. Retain position, clipping and all rasterized draws.
inline bool depth110(std::vector<W>& code,uint64_t id) {
    const bool first=id==0x43139654 && code.size()==3644;
    if (!first && !(id==0xd81b9b00 && code.size()==6063)) return false;
    if (fingerprint87(code)!=(first?0x602d6c1186384921ull:0xccf769ef32d17692ull)) return false;
    auto w=code;
    if (first) w.erase(w.begin()+3606,w.begin()+3638);
    else if (w.size()==6063) w.erase(w.begin()+5929,w.begin()+6057);
    else return false;
    if (!order(w,first?131894:132506) ||
        fingerprint87(w)!=(first?0x8b3cc7d2656e5641ull:0x6344c7eb33502b77ull)) return false;
    code.swap(w);
    return true;
}
// Post-R110 signatures. Reject a changed module or a different permutation.
// Preserve all accesses, arithmetic, target count and workgroup geometry.
inline constexpr Profile87 schedules111[]={
    {0xf6282446u,7207,590089,0xea050aca99863008ull,0xeab2541f9d5f781aull},
    {0xe691125bu,6068,202143,0xd0f7621ce940a530ull,0x5fb5be24a11c80faull},
    {0x08da5de0u,1479,131894,0xa3005b93a0866aefull,0x7503b3083231a277ull},
    {0x40883607u,3831,661790,0x18ae68adbf7a2dcfull,0x15a1dc2de89f12e1ull},
    {0x9288f24cu,3795,725499,0xf7efa88e87bd00c0ull,0xcf66cafcef344daeull},
    {0xf6531655u,4345,594409,0x2c71b75f339fa8a3ull,0x29917d36aef8406full},
    {0xf03d9e45u,15520,525932,0xe6731f4f1e6ef725ull,0x56e5eabc7f2d2937ull},
    {0x1507ef50u,3868,589925,0xe915ce5c2e6a0ef9ull,0xc47dfa0b8e37a27full},
    {0x43451fcau,19572,661790,0x33675f1f31975177ull,0x6b15356fc76371f3ull},
    {0xc8c22d99u,15624,596637,0xc5dfa4f528ffdb8bull,0x5946f4d497a382a1ull},
    {0xa9edd531u,8318,595733,0x433e046bb7fe941full,0xefc3e9d9a7f662d3ull},
};
inline bool experimental115() {
    static const bool allow = std::getenv("GOW115_SCHEDULE111") != nullptr;
    return allow;
}
inline bool candidate(uint64_t id) {
    if (enabled() && experimental115()) for (const auto& row:schedules111) if (row.shader==id) return true;
    if(enabled() && (fixed110(id) || material102(id))) return true;
    if(useSky95(id)) return true;
    if (tiles58(id)) return true;
    if(!enabled())return false;
    if (id==0x36a43e99 || id==0x4939957c) return true;
    if (targeted87(id) || targeted90(id) || targeted91(id)) return true;
    for(auto entry:entries)if(entry.shader==id)return true;
    return false;
}
inline void prepareOriginal(std::vector<W>& code,uint64_t id) {
    if(useSky95(id) && sky95(code)) return;
    if (tiles58(id)) {
        const bool patched = remap58(code);
        std::fprintf(stderr, "GOW58 tile list shader=%08x remapped=%d words=%zu\n",
                     W(id), int(patched), code.size());
        return;
    }
    if(!candidate(id))return;
    W signature=2166136261u;
    for(auto w:code)signature=(signature^w)*16777619u;
    for(auto entry:entries) {
        if(entry.shader!=id || entry.words!=code.size() || entry.signature!=signature)continue;
        auto copy=code;
        if(order(copy,entry.mode)){
            code.swap(copy);
            std::fprintf(stderr,"GOW57 schedule shader=%08x mode=%u words=%zu\n",entry.shader,entry.mode,code.size());
        }
        if (!tile89(code,id)) apply87(code, id);
        apply90(code,id);
        apply91(code,id);
        return;
    }
    const bool changed87 = apply87(code, id);
    const bool changed90 = apply90(code,id);
    if (apply91(code,id) || changed90 || changed87) return;
    static std::atomic<unsigned> misses{};
    if(misses.fetch_add(1,std::memory_order_relaxed)<32)
        std::fprintf(stderr,"GOW57 original shader=%08x words=%zu\n",W(id),code.size());
}

inline void prepare(std::vector<W>& code,uint64_t id) {
    if (id==0x2b5ba6df && std::getenv("GOW111_NO_TAA")) return;
    prepareOriginal(code,id);
    if (enabled() && work110(code,id))
        std::fprintf(stderr,"GOW110 fixed compute=%08x words=%zu\n",W(id),code.size());
    if (enabled() && (id==0x36a43e99 || id==0x4939957c)) {
        for (auto& row : compute109) {
            if (!try87(code,id,row)) continue;
            std::fprintf(stderr,"GOW109 compute=%08x mode=%u\n",W(id),row.mode);
            break;
        }
    }
    const bool fragment=fragment102(code);
    if (enabled() && (material102(id) || fragment)) {
        const unsigned pairs=varyings102(code,fragment);
        static std::atomic<unsigned> reports{};
        if (pairs && reports.fetch_add(1,std::memory_order_relaxed)<12)
            std::fprintf(stderr,"GOW102 material pairs=%u shader=%08x\n",pairs,W(id));
    }
    // The linked fragment was measured after material varying packing.
    if (fragment && enabled() && id==0x29d05fd1) {
        constexpr Profile87 mrt109{0x29d05fd1u,3860,68377,0xbc9a0d1822b44841ull,0x3051a5c2bd667f05ull};
        if (try87(code,id,mrt109))
            std::fprintf(stderr,"GOW109 MRT shader=%08x\n",W(id));
    }
    if (enabled() && experimental115()) for (const auto& row:schedules111) {
        if (!try87(code,id,row)) continue;
        std::fprintf(stderr,"GOW111 schedule=%08x mode=%u\n",W(id),row.mode);
        break;
    }
}
}
