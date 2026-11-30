// Generation-bound index memo. Caller holds the VMA read or write lock.
#pragma once
#include <stdint.h>
#include <stddef.h>
typedef struct { uint64_t generation; uintptr_t start, end; size_t index; } RuntimeBackingEntry;
typedef struct { RuntimeBackingEntry entries[64]; unsigned probes, hits, cooldown; } RuntimeBackingMemo;
/* Cold streams should not pay for repeated unproductive memo probes. */
static inline int runtime_backing_should_probe(RuntimeBackingMemo *memo) {
    if (!memo->cooldown) return 1;
    --memo->cooldown;
    return 0;
}
static inline void runtime_backing_record(RuntimeBackingMemo *memo, int hit) {
    memo->hits+=(unsigned)(hit!=0);
    if (++memo->probes==256) {
        if (memo->hits<64) memo->cooldown=1024;
        memo->probes=memo->hits=0;
    }
}
static inline unsigned runtime_backing_slot(uintptr_t address) {
    const uintptr_t page=address>>12;
    return (unsigned)((page^(page>>6)^(page>>12))&63u);
}
static inline size_t runtime_backing_lookup(const RuntimeBackingMemo *memo, uint64_t generation,
                                            uintptr_t address, size_t miss) {
    if (generation & 1) return miss;
    const RuntimeBackingEntry *e=&memo->entries[runtime_backing_slot(address)];
    return e->generation==generation && e->start<=address && address<e->end && e->index<miss ? e->index : miss;
}
static inline void runtime_backing_remember(RuntimeBackingMemo *memo, uint64_t generation,
                                            uintptr_t address, uintptr_t start, uintptr_t end, size_t index) {
    if (generation & 1) return;
    memo->entries[runtime_backing_slot(address)]=(RuntimeBackingEntry){generation,start,end,index};
}
