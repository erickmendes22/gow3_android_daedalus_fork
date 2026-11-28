/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <stdint.h>
/* Max direct pool is 16 GiB plus 1 GiB flexible. Coarse physical bits are
 * monotonic for the process: a backing write may bypass virtual protection. */
#define UB2_PHYS_WINDOW_SHIFT 16u
#define UB2_PHYS_LIMIT (UINT64_C(17) << 30)
#define UB2_PHYS_WORDS (UB2_PHYS_LIMIT >> (UB2_PHYS_WINDOW_SHIFT + 6))
static inline int ub2_phys_span(uint64_t lo, uint64_t size, uint64_t* first, uint64_t* last) {
    if (!size || lo >= UB2_PHYS_LIMIT || size > UB2_PHYS_LIMIT - lo) return 0;
    *first = lo >> UB2_PHYS_WINDOW_SHIFT;
    *last = (lo + size - 1) >> UB2_PHYS_WINDOW_SHIFT;
    return 1;
}
static inline int ub2_overlaps(uint64_t a, uint64_t ae, uint64_t b, uint64_t be) {
    return a < be && b < ae;
}
static inline void ub2_mark_physical(uint64_t* bits, uint64_t lo, uint64_t size) {
    uint64_t a,z;
    if (!ub2_phys_span(lo,size,&a,&z)) return;
    for (uint64_t w=a; w<=z; ++w)
        __atomic_fetch_or(&bits[w>>6],UINT64_C(1)<<(w&63),__ATOMIC_RELEASE);
}
static inline int ub2_physical_clean(const uint64_t* bits, uint64_t lo, uint64_t size) {
    uint64_t a,z;
    if (!ub2_phys_span(lo,size,&a,&z)) return 0;
    for (uint64_t w=a; w<=z; ++w)
        if (__atomic_load_n(&bits[w>>6],__ATOMIC_ACQUIRE)&(UINT64_C(1)<<(w&63))) return 0;
    return 1;
}
