#if defined(__ANDROID__) && !defined(GOW_SESSION_LAB)
#define GOW_SESSION_LAB 1
#endif
/* PS4 virtual memory: direct (physical) pool, flexible memory, reservations,
 * protection changes and queries. One sparse memfd backs the whole direct
 * pool, so any mapping of any physical range aliases the same storage.
 * Windows: a pagefile-backed section plays the memfd's part, and the PS4 user range is
 * reserved as one placeholder that views of the section replace (VirtualAlloc2/MapViewOfFile3,
 * as shadPS4 does); see the "host mappings" section below.
 * Guest addresses are placed below 1 TiB (PS4 user range): GPU descriptors
 * encode 40-bit addresses, so host-default 0x7f... addresses would not fit. */
#define _GNU_SOURCE
#include "runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif
/* sceKernelGetDirectMemorySize on retail PS4: 5056 MiB. GOW3_DMEM_MB raises it (the resolution
 * patches above 1080p need about 4 GiB more; run.sh sets it). */
static uint64_t pool_size_bytes(void) {
    static uint64_t size;
    if (!size) {
        const char *env = getenv("GOW3_DMEM_MB");
        uint64_t mb = env ? strtoull(env, NULL, 10) : 0;
        if (mb < 5056 || mb > 16384) mb = 5056;
        size = mb * 1024 * 1024;
    }
    return size;
}
#define POOL_SIZE pool_size_bytes()
#define FLEXIBLE_SIZE (UINT64_C(448) * 1024 * 1024)
#define PAGE UINT64_C(16384)
#define USER_MIN UINT64_C(0x1000000000)
#define USER_MAX UINT64_C(0xfc00000000)
#define LIMIT 4096
#define INVALID ((int32_t)UINT32_C(0x80020016))
#define NO_MEMORY ((int32_t)UINT32_C(0x8002000c))
#define ACCESS ((int32_t)UINT32_C(0x8002000d))
#define NO_SPACE ((int32_t)UINT32_C(0x80020023))
#define MAP_FIXED_FLAG 0x10
#define MAP_NO_OVERWRITE 0x80
enum { KIND_RESERVED=1, KIND_DIRECT, KIND_FLEXIBLE };
typedef struct { uint64_t start, size; int type, used; } Block;
typedef struct { uintptr_t start, end; int kind, prot, type; uint64_t phys; char name[32]; } Vma;
typedef struct {
    uintptr_t start, end; uint64_t offset; int32_t protection, memory_type;
    uint32_t flags; char name[32];
} VirtualQueryInfo; /* flags: flexible, direct, stack, pooled, committed */
typedef struct { void *start; uint64_t offset, length; int8_t prot, type; int16_t reserved; int32_t operation; } BatchEntry;
_Static_assert(sizeof(VirtualQueryInfo)==72,"PS4 virtual query info layout");
_Static_assert(sizeof(BatchEntry)==32,"PS4 batch map entry layout");

/* Region table lock. Lookups (GPU per-draw queries, VirtualQuery, GPU page
 * protection) share it; map/unmap/protect take it exclusively. Both nest: code
 * under the lock may write guest memory, and a GPU-tracked page then faults into
 * runtime_memory_gpu_protect on the same thread. Readers nest because glibc's
 * default rwlock prefers readers; a thread holding it exclusively skips relocking. */
static pthread_rwlock_t lock=PTHREAD_RWLOCK_INITIALIZER;
static __thread unsigned exclusive_depth;
/* Odd while a writer holds the lock; readers' region caches are valid for one even value. */
static uint64_t table_generation;
static void write_lock(void) {
    if (!exclusive_depth++) { pthread_rwlock_wrlock(&lock); __atomic_add_fetch(&table_generation,1,__ATOMIC_ACQ_REL); }
}
static void write_unlock(void) {
    if (!--exclusive_depth) { __atomic_add_fetch(&table_generation,1,__ATOMIC_RELEASE); pthread_rwlock_unlock(&lock); }
}
static void read_lock(void) { if (!exclusive_depth) pthread_rwlock_rdlock(&lock); }
static void read_unlock(void) { if (!exclusive_depth) pthread_rwlock_unlock(&lock); }
static Block blocks[LIMIT];
static Vma *vmas; static size_t vma_count, vma_capacity;
#ifndef _WIN32
static int pool_fd=-1;
#endif
static unsigned char *backing_base; /* second view of the pool: host writes bypass guest/GPU page protection */
#define FLEX_SPAN (UINT64_C(1024) * 1024 * 1024)
static uint64_t flex_bitmap[FLEX_SPAN/PAGE/64];
/* GPU hooks (gow3gpu): notified outside the lock, in order, after each operation. */
typedef void (*GpuRange)(uintptr_t address, uint64_t size);
static GpuRange hook_map, hook_unmap, hook_invalidate;
enum { HOOK_MAP, HOOK_UNMAP, HOOK_INVALIDATE };
typedef struct { int kind; uintptr_t address; uint64_t size; } PendingHook;
/* BatchMap2 can submit thousands of ranges in a single locked operation.
 * Never call GPU code to make room while the VMA lock is held. */
static PendingHook initial_hooks[64];
static PendingHook *pending=initial_hooks;
static size_t pending_capacity=sizeof(initial_hooks)/sizeof(*initial_hooks);
static size_t pending_head, pending_count;
static size_t allocations, maps, flexible_maps, protects, queries;
static uint64_t live_bytes, flexible_bytes;

static int valid_alignment(uint64_t a) { return a >= PAGE && a <= POOL_SIZE && !(a & (a-1)); }
static uint64_t align_up(uint64_t n, uint64_t a) { return (n+a-1) & ~(a-1); }
static int host_prot(int prot) {
    /* GPU read/write bits (0x10/0x20) need host access for the future GPU backend. */
    return ((prot & 0x11) ? PROT_READ : 0) | ((prot & 0x22) ? PROT_WRITE|PROT_READ : 0) | ((prot & 4) ? PROT_EXEC|PROT_READ : 0);
}
#ifdef _WIN32
/* ---- host mappings (Windows) ----
 * [USER_MIN,USER_MAX) is covered by regions, each one placeholder or one view of the
 * section. Mapping a range carves it out as a single placeholder first: views overlapping
 * it are unmapped, placeholders coalesced and split, and the parts of views outside the
 * range mapped again with the page protections they had (GPU page tracking included). */
typedef struct { uintptr_t start, end; uint64_t phys; int mapped; } HostRegion;
typedef struct { uintptr_t start, end; DWORD protect; } ProtRun;
static HostRegion *regions; static size_t region_count, region_capacity;
static HANDLE section;
static DWORD win_prot(int prot) {
    if (prot & PROT_EXEC) return (prot & PROT_WRITE) ? PAGE_EXECUTE_READWRITE : (prot & PROT_READ) ? PAGE_EXECUTE_READ : PAGE_EXECUTE;
    if (prot & PROT_WRITE) return PAGE_READWRITE;
    return (prot & PROT_READ) ? PAGE_READONLY : PAGE_NOACCESS;
}
static void win_fail(const char *what, uintptr_t address, uint64_t size) {
    fprintf(stderr,"STOP: %s failed at %p (+0x%" PRIx64 "), error %lu\n",what,(void *)address,size,GetLastError());
    exit(21);
}
static size_t region_index(uintptr_t a) { /* first region with end > a */
    size_t lo=0, hi=region_count;
    while (lo<hi) { size_t mid=(lo+hi)/2; if (regions[mid].end<=a) lo=mid+1; else hi=mid; }
    return lo;
}
static void region_insert(size_t at, HostRegion r) {
    if (region_count==region_capacity) {
        size_t capacity=region_capacity ? region_capacity*2 : 256;
        HostRegion *next=realloc(regions,capacity*sizeof(*regions));
        if (!next) { fputs("Out of memory (host regions)\n",stderr); exit(1); }
        regions=next; region_capacity=capacity;
    }
    memmove(regions+at+1,regions+at,(region_count-at)*sizeof(*regions));
    regions[at]=r; ++region_count;
}
static void region_erase(size_t at, size_t n) {
    memmove(regions+at,regions+at+n,(region_count-at-n)*sizeof(*regions)); region_count-=n;
}
/* The guest range is reserved before anything else can be placed there (runtime_start). */
void runtime_memory_reserve(void) {
    if (region_count) return;
    if (!VirtualAlloc2(NULL,(void *)USER_MIN,USER_MAX-USER_MIN,MEM_RESERVE|MEM_RESERVE_PLACEHOLDER,PAGE_NOACCESS,NULL,0))
        win_fail("reserving the PS4 address range (link with --disable-high-entropy-va)",USER_MIN,USER_MAX-USER_MIN);
    region_insert(0,(HostRegion){USER_MIN,USER_MAX,0,0});
}
static void view_map(const HostRegion *r, DWORD protect) {
    DWORD initial=protect==PAGE_NOACCESS ? PAGE_READWRITE : protect, old;
    if (!MapViewOfFile3(section,GetCurrentProcess(),(void *)r->start,r->phys,r->end-r->start,MEM_REPLACE_PLACEHOLDER,initial,NULL,0))
        win_fail("MapViewOfFile3",r->start,r->end-r->start);
    if (initial!=protect && !VirtualProtect((void *)r->start,r->end-r->start,protect,&old))
        win_fail("VirtualProtect",r->start,r->end-r->start);
}
static size_t save_protections(uintptr_t start, uintptr_t end, ProtRun **runs, size_t count, size_t *capacity) {
    for (uintptr_t at=start; at<end;) {
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery((void *)at,&m,sizeof(m))) win_fail("VirtualQuery",at,0);
        uintptr_t next=(uintptr_t)m.BaseAddress+m.RegionSize;
        if (next>end) next=end;
        if (count==*capacity) { *capacity=*capacity ? *capacity*2 : 16; *runs=realloc(*runs,*capacity*sizeof(**runs)); }
        (*runs)[count++]=(ProtRun){at,next,m.Protect};
        at=next;
    }
    return count;
}
/* Leaves [a,b) as exactly one unmapped placeholder; returns its region index. */
static size_t carve_host(uintptr_t a, uintptr_t b) {
    size_t first=region_index(a), last=first;
    if (first==region_count || regions[first].start>a) win_fail("guest range outside the reservation",a,b-a);
    while (last<region_count && regions[last].start<b) ++last;
    if (regions[last-1].end<b) win_fail("guest range outside the reservation",a,b-a);
    uintptr_t lo=regions[first].start, hi=regions[last-1].end;
    HostRegion left=regions[first], right=regions[last-1];
    int keep_left=left.mapped && lo<a, keep_right=right.mapped && b<hi;
    if (first==last-1 && !left.mapped && lo==a && hi==b) return first;
    ProtRun *runs=NULL; size_t nruns=0, capacity=0, left_runs=0;
    if (keep_left) left_runs=nruns=save_protections(lo,a,&runs,nruns,&capacity);
    if (keep_right) nruns=save_protections(b,hi,&runs,nruns,&capacity);
    for (size_t i=first;i<last;++i) if (regions[i].mapped) {
        if (!UnmapViewOfFile2(GetCurrentProcess(),(void *)regions[i].start,MEM_PRESERVE_PLACEHOLDER))
            win_fail("UnmapViewOfFile2",regions[i].start,regions[i].end-regions[i].start);
    }
    if (last-first>1 && !VirtualFree((void *)lo,hi-lo,MEM_RELEASE|MEM_COALESCE_PLACEHOLDERS))
        win_fail("coalescing placeholders",lo,hi-lo);
    region_erase(first,last-first);
    region_insert(first,(HostRegion){lo,hi,0,0});
    size_t at=first;
    if (lo<a) {
        if (!VirtualFree((void *)lo,a-lo,MEM_RELEASE|MEM_PRESERVE_PLACEHOLDER)) win_fail("splitting a placeholder",lo,a-lo);
        regions[at].end=a;
        region_insert(at+1,(HostRegion){a,hi,0,0});
        if (keep_left) {
            regions[at].phys=left.phys; regions[at].mapped=1;
            view_map(&regions[at],PAGE_READWRITE);
        }
        ++at;
    }
    if (b<hi) {
        if (!VirtualFree((void *)a,b-a,MEM_RELEASE|MEM_PRESERVE_PLACEHOLDER)) win_fail("splitting a placeholder",a,b-a);
        regions[at].end=b;
        region_insert(at+1,(HostRegion){b,hi,0,0});
        if (keep_right) {
            regions[at+1].phys=right.phys+(b-right.start); regions[at+1].mapped=1;
            view_map(&regions[at+1],PAGE_READWRITE);
        }
    }
    for (size_t i=0;i<nruns;++i) {
        DWORD old;
        if (runs[i].protect!=PAGE_READWRITE && !VirtualProtect((void *)runs[i].start,runs[i].end-runs[i].start,runs[i].protect,&old))
            win_fail("restoring page protection",runs[i].start,runs[i].end-runs[i].start);
    }
    (void)left_runs;
    free(runs);
    return at;
}
static int host_map(uintptr_t address, uint64_t size, int prot, int reserved, uint64_t phys) {
    size_t i=carve_host(address,address+size);
    if (reserved) return 0;
    regions[i].phys=phys; regions[i].mapped=1;
    view_map(&regions[i],win_prot(prot));
    return 0;
}
static int host_unmap(uintptr_t address, uint64_t size) { carve_host(address,address+size); return 0; }
static int host_protect(uintptr_t address, uint64_t size, int prot) {
    DWORD protect=win_prot(prot), old;
    uintptr_t end=address+size;
    for (size_t i=region_index(address); i<region_count && regions[i].start<end; ++i) {
        if (!regions[i].mapped) continue;
        uintptr_t a=regions[i].start>address ? regions[i].start : address, b=regions[i].end<end ? regions[i].end : end;
        if (!VirtualProtect((void *)a,b-a,protect,&old)) return -1;
    }
    return 0;
}
/* Released pages read as zero when reused, like the memfd's punched holes. */
static void host_discard(uint64_t phys, uint64_t size) { memset(backing_base+phys,0,size); }
/* Direct memory occupies [0,POOL_SIZE) of the section, flexible memory [POOL_SIZE,+FLEX_SPAN). */
static int pool(void) {
    if (backing_base) return 0;
    runtime_memory_reserve();
    uint64_t bytes=POOL_SIZE+FLEX_SPAN;
    section=CreateFileMapping2(INVALID_HANDLE_VALUE,NULL,FILE_MAP_ALL_ACCESS,PAGE_EXECUTE_READWRITE,SEC_COMMIT,bytes,NULL,NULL,0);
    if (!section) { fprintf(stderr,"Runtime: cannot create %" PRIu64 " MiB of guest memory (error %lu); is the page file large enough?\n",bytes>>20,GetLastError()); return -1; }
    backing_base=MapViewOfFile3(section,GetCurrentProcess(),NULL,0,bytes,0,PAGE_READWRITE,NULL,0);
    return backing_base ? 0 : -1;
}
#else
/* Direct memory occupies [0,POOL_SIZE) of the memfd, flexible memory [POOL_SIZE,+FLEX_SPAN). */
static int pool(void) {
    if (pool_fd>=0) return 0;
    pool_fd=memfd_create("gow3-guest-memory", MFD_CLOEXEC);
    if (pool_fd<0 || ftruncate(pool_fd,(off_t)(POOL_SIZE+FLEX_SPAN))) return -1;
    void *view=mmap(NULL,POOL_SIZE+FLEX_SPAN,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_NORESERVE,pool_fd,0);
    if (view==MAP_FAILED) return -1;
    backing_base=view;
    return 0;
}
/* Android reserves the streaming window before the JIT and Vulkan start. */
static int host_map(uintptr_t address, uint64_t size, int prot, int reserved, uint64_t phys) {
    void *mapped = !reserved
        ? mmap((void *)address,size,prot,MAP_SHARED|MAP_FIXED,pool_fd,(off_t)phys)
        : mmap((void *)address,size,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE|MAP_FIXED,-1,0);
    return mapped==MAP_FAILED ? -1 : 0;
}
static int host_unmap(uintptr_t address, uint64_t size) { return munmap((void *)address,size); }
static int host_protect(uintptr_t address, uint64_t size, int prot) { return mprotect((void *)address,size,prot); }
static void host_discard(uint64_t phys, uint64_t size) {
    fallocate(pool_fd,FALLOC_FL_PUNCH_HOLE|FALLOC_FL_KEEP_SIZE,(off_t)phys,(off_t)size);
}
#endif
static void queue_hook(int kind, uintptr_t address, uint64_t size) {
    GpuRange hook = kind==HOOK_MAP ? hook_map : kind==HOOK_UNMAP ? hook_unmap : hook_invalidate;
    if (!hook) return;
    if (pending_count==pending_capacity) {
        size_t cap=pending_capacity;
        PendingHook *next=cap<=SIZE_MAX/sizeof(*next)/2 ? malloc(2*cap*sizeof(*next)) : NULL;
        if (!next) {
            fprintf(stderr,"STOP: cannot allocate GPU notifications at %zu entries\n",cap);
            exit(21);
        }
        memcpy(next,pending+pending_head,(cap-pending_head)*sizeof(*next));
        memcpy(next+cap-pending_head,pending,pending_head*sizeof(*next));
        if (pending!=initial_hooks) free(pending);
        pending=next;
        pending_head=0;
        pending_capacity=2*cap;
        fprintf(stderr,"GPU memory notifications: capacity %zu, kind %d\n",pending_capacity,kind);
    }
    pending[(pending_head+pending_count)&(pending_capacity-1)]=(PendingHook){kind,address,size};
    ++pending_count;
}
/* Runs queued GPU notifications; callers invoke it after dropping the lock. */
static void flush_hooks(void) {
    for (;;) {
        // No VMA mutation occurs here. Do not bump table_generation or
        // invalidate GPU region caches for each streamed notification.
        if (!exclusive_depth) pthread_rwlock_wrlock(&lock);
        if (!pending_count) { if (!exclusive_depth) pthread_rwlock_unlock(&lock); return; }
        PendingHook h=pending[pending_head];
        pending_head=(pending_head+1)&(pending_capacity-1);
        --pending_count;
        GpuRange hook = h.kind==HOOK_MAP ? hook_map : h.kind==HOOK_UNMAP ? hook_unmap : hook_invalidate;
        if (!exclusive_depth) pthread_rwlock_unlock(&lock);
        if (hook) hook(h.address,h.size);
    }
}
static int flex_test(uint64_t page) { return (int)((flex_bitmap[page/64]>>(page%64))&1); }
static void flex_set(uint64_t first, uint64_t count, int used) {
    for (uint64_t p=first;p<first+count;++p) {
        if (used) flex_bitmap[p/64]|=UINT64_C(1)<<(p%64); else flex_bitmap[p/64]&=~(UINT64_C(1)<<(p%64));
    }
}
static uint64_t flex_alloc(uint64_t size) {
    uint64_t pages=size/PAGE, total=FLEX_SPAN/PAGE, run=0;
    for (uint64_t p=0;p<total;++p) {
        run = flex_test(p) ? 0 : run+1;
        if (run==pages) { flex_set(p+1-pages,pages,1); return POOL_SIZE+(p+1-pages)*PAGE; }
    }
    return UINT64_MAX;
}
static void flex_free(uint64_t phys, uint64_t size) {
    flex_set((phys-POOL_SIZE)/PAGE,size/PAGE,0);
    host_discard(phys,size);
}
static size_t vma_index(uintptr_t a) { /* first VMA with end > a */
    size_t lo=0, hi=vma_count;
    while (lo<hi) { size_t mid=(lo+hi)/2; if (vmas[mid].end<=a) lo=mid+1; else hi=mid; }
    return lo;
}
static int vma_insert(size_t at, Vma v) {
    if (vma_count==vma_capacity) {
        size_t capacity=vma_capacity ? vma_capacity*2 : 256;
        Vma *next=realloc(vmas,capacity*sizeof(*vmas));
        if (!next) return -1;
        vmas=next; vma_capacity=capacity;
    }
    memmove(vmas+at+1,vmas+at,(vma_count-at)*sizeof(*vmas));
    vmas[at]=v; ++vma_count; return 0;
}
static void vma_erase(size_t at, size_t n) {
    memmove(vmas+at,vmas+at+n,(vma_count-at-n)*sizeof(*vmas)); vma_count-=n;
}
static int split_at(uintptr_t a) {
    size_t i=vma_index(a);
    if (i==vma_count || vmas[i].start>=a) return 0;
    Vma right=vmas[i];
    right.start=a;
    if (right.kind==KIND_DIRECT) right.phys+=a-vmas[i].start;
    vmas[i].end=a;
    return vma_insert(i+1,right);
}
/* Range [start,end) split on its edges; returns the first index inside it. */
static size_t carve(uintptr_t start, uintptr_t end, int *error) {
    *error = split_at(start) || split_at(end);
    return vma_index(start);
}
static int covered(uintptr_t start, uintptr_t end, int allow_reserved) {
    size_t i=vma_index(start); uintptr_t at=start;
    for (; at<end; ++i) {
        if (i==vma_count || vmas[i].start>at || (!allow_reserved && vmas[i].kind==KIND_RESERVED)) return 0;
        at=vmas[i].end;
    }
    return 1;
}
static int overlaps(uintptr_t start, uintptr_t end, int ignore_reserved) {
    for (size_t i=vma_index(start); i<vma_count && vmas[i].start<end; ++i)
        if (!ignore_reserved || vmas[i].kind!=KIND_RESERVED) return 1;
    return 0;
}
/* First-fit search in the PS4 user range, starting from the hint. */
static uintptr_t find_free(uintptr_t hint, uint64_t size, uint64_t alignment) {
    uintptr_t at=align_up(hint<USER_MIN ? USER_MIN : hint, alignment);
    for (size_t i=vma_index(at); at+size<=USER_MAX; ++i) {
        if (i==vma_count || vmas[i].start>=at+size) return at;
        at=align_up(vmas[i].end,alignment);
    }
    return 0;
}
static void drop_range(uintptr_t start, uintptr_t end) {
    int error; size_t i=carve(start,end,&error), n=0;
    while (i+n<vma_count && vmas[i+n].end<=end && vmas[i+n].start>=start) {
        if (vmas[i+n].kind==KIND_FLEXIBLE) {
            flexible_bytes-=vmas[i+n].end-vmas[i+n].start;
            flex_free(vmas[i+n].phys,vmas[i+n].end-vmas[i+n].start);
        }
        ++n;
    }
    vma_erase(i,n);
}
/* GOW 01.35 requests a 472 GiB PRT aperture and suggests 0x9900000000
 * for worker stacks. Reserve the active slice on the host as well. Its
 * active pages include offsets through 0x3e86000000 at startup. Place
 * these below the 39-bit ceiling, above the 64 GiB arena. The Bachata
 * fixed page is reserved independently below the streaming aperture. */
#define GOW_PRT_SIZE UINT64_C(0x7600000000)
#define GOW_PRT_BASE UINT64_C(0x2100000000)
#define GOW_HOST_END UINT64_C(0x6000000000)
#define GOW_SPARSE UINT64_MAX
#ifndef _WIN32
/* Reserve before returning the PRT base. The R16 collision at offset
 * 0x3818800000 is outside the old temporary 0x3dfa000000 probe. No
 * physical backing is committed until the guest installs each page.
 * Only the streaming interval and the exact fixed scratch range are
 * owned. Sparse gaps always require NOREPLACE. */
#define GOW_FIXED_START UINT64_C(0x3380000000)
#define GOW_FIXED_END   UINT64_C(0x3380010000)
static int fixed_owned;
static void release_fixed(void) {
    if (fixed_owned) munmap((void*)GOW_FIXED_START,GOW_FIXED_END-GOW_FIXED_START);
    fixed_owned=0;
}
#define GOW_GUARD (UINT64_MAX-1)
static uintptr_t guard_start, guard_end;
static uintptr_t early_base, early_lo, early_hi;
// R99: the gap between the old two guards receives real streaming
// writes. No unowned pages may remain anywhere in the active span.
static int prt_claim(uintptr_t start, uintptr_t end) {
    void *want=(void*)start;
    void *got=mmap(want,end-start,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|
                   MAP_NORESERVE|MAP_FIXED_NOREPLACE,-1,0);
    if (got==want) return 1;
    if (got!=MAP_FAILED) munmap(got,end-start);
    return 0;
}
// R63: both crashes stream below the old +0x2600000000 guard. The latest
// trace maps a 256 KiB tile starting exactly at +0x4210000000, so the
// exclusive guard end must extend past that tile (not stop at its start).
// Keep the lower streaming band inside every accepted Android layout.
// The guard must already own it when FEX and the Vulkan driver start.
// R148: keep R147 as the smallest legal guard. Prefer the entire low
// range starting at guest offset zero, with the boot page outside it.
#define GOW_PRT_REQUIRED_LO UINT64_C(0x1100000000)
#define GOW_PRT_REQUIRED_HI UINT64_C(0x4220000000)
static int full_prt_window(uintptr_t lo, uintptr_t hi) {
    return lo<=GOW_PRT_REQUIRED_LO && hi>=GOW_PRT_REQUIRED_HI;
}
int runtime_memory_prt_ready(void) {
    return fixed_owned && early_base && full_prt_window(early_lo,early_hi);
}
void runtime_memory_reserve(void) {
    if (early_base || guard_start) return;
    // R100: FEX or Vulkan can otherwise take the fixed boot page before
    // direct_map. Never replace an existing host mapping to acquire it.
    if (!prt_claim(GOW_FIXED_START,GOW_FIXED_END)) {
        fprintf(stderr,"GOW2018: PRT fixed scratch busy before CPU init\n");
        return;
    }
    fixed_owned=1;
    // Probe only before JIT/Vulkan startup. Keep the upper Android address
    // space available to the linker. Do not replace or partially own a mapping.
    const uintptr_t step=UINT64_C(0x10000000);
    const uintptr_t first=align_up(GOW_FIXED_END,step);
    const struct { uintptr_t lo,hi; } spans[]={
        {0,UINT64_C(0x4600000000)}, {0,UINT64_C(0x4300000000)},
        {0,GOW_PRT_REQUIRED_HI}, {UINT64_C(0x800000000),GOW_PRT_REQUIRED_HI},
        {GOW_PRT_REQUIRED_LO,GOW_PRT_REQUIRED_HI},
    };
    for(size_t w=0;w<sizeof(spans)/sizeof(spans[0]);++w) {
        const uintptr_t lo=spans[w].lo,hi=spans[w].hi;
        for(uintptr_t base=first;base+hi<=0x8000000000ULL;base+=step) {
            uintptr_t start=base+lo, end=base+hi;
            if(!prt_claim(start,end)) continue;
            early_base=base; early_lo=lo; early_hi=hi;
            printf("GOW2018: PRT guard early base=%p start=%p end=%p continuous=1 scratch64K=1\n",
                   (void*)base,(void*)start,(void*)end);
            return;
        }
    }
    release_fixed();
}
static uintptr_t reserve_prt(uint64_t size, uint64_t alignment) {
    const struct { uintptr_t lo, hi; } windows[]={
        // R19 streaming reaches +0x41dd000000, beyond the old guard.
        // Prefer a complete window, then narrower ranges retaining both
        // +0x3818800000 and the high streaming pages before legacy fallbacks.
        {early_lo,early_hi},
        {0x1e00000000ULL,0x4400000000ULL},
        {0x2000000000ULL,0x4300000000ULL},
        {GOW_PRT_REQUIRED_LO,GOW_PRT_REQUIRED_HI},
        {0x2400000000ULL,0x4400000000ULL},
        {0x2600000000ULL,0x4300000000ULL},
        {0x26a0000000ULL,0x4210000000ULL},
        {0x2600000000ULL,0x4200000000ULL},
        {0x2700000000ULL,0x4400000000ULL},
        // R20 streamed from +0x3104800000 through the previous high
        // offsets. Slide in 256 MiB steps to fit between host mappings.
        // Include the tiles just below +0x3000000000 in the R23 trace.
        {0x2ff0000000ULL,0x4300000000ULL},
        {0x2ff0000000ULL,0x4210000000ULL},
        {0x3000000000ULL,0x4300000000ULL},
        {0x3100000000ULL,0x4200000000ULL},
        {0x3200000000ULL,0x4300000000ULL},
        // R24: both crashes rejected the same 131 tiles between
        // +0x35ce140000 and +0x3730140000. Every fallback must own them.
        {0x3400000000ULL,0x4210000000ULL},
        {0x2700000000ULL,0x4100000000ULL},
        {0x3200000000ULL,0x4000000000ULL},
        {0x35c0000000ULL,0x4000000000ULL},
        {0x35c0000000ULL,0x3f00000000ULL},
        {0x35c0000000ULL,0x3e40000000ULL},
    };
    const uintptr_t step=alignment>0x10000000ULL ? alignment : 0x10000000ULL;
    unsigned conflicts=0;
    for (size_t w=0;w<sizeof(windows)/sizeof(*windows);++w) {
        if (!w && !early_base) continue;
#ifdef __ANDROID__
        if (getenv("GOW3_ANDROID_PORT") && !full_prt_window(windows[w].lo,windows[w].hi))
            continue;
#endif
        if (!w && (align_up(early_base,alignment)!=early_base || overlaps(GOW_FIXED_START,early_base+size,0))) {
            munmap((void*)(early_base+early_lo),early_hi-early_lo);
            early_base=0;
            release_fixed();
            return 0;
        }
        size_t span=windows[w].hi-windows[w].lo;
        for (uintptr_t at=w ? align_up(GOW_PRT_BASE,alignment) : early_base;
             at>=GOW_PRT_BASE && at<=0x8000000000ULL-windows[w].hi;at+=step) {
            if (!w && at!=early_base) break;
            if (overlaps(at,at+size,0)) continue;
            uintptr_t start=at+windows[w].lo, end=start+span;
            if (start<GOW_FIXED_END && end>GOW_FIXED_START) continue;
            const int boot=!w && fixed_owned;
            if (boot && at<GOW_FIXED_END) return 0;
            void *want=(void*)start;
            void *got=!w ? want : mmap(want,span,PROT_NONE,
                MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE|MAP_FIXED_NOREPLACE,-1,0);
            if (got!=want) {
                if (got!=MAP_FAILED) munmap(got,span);
                ++conflicts;
                continue;
            }
            if (!w) early_base=0;
            // Both reservations are ours. The gap between them is not.
            // A full low guard must not publish a zero-sized sparse VMA.
            size_t idx=vma_index(boot ? GOW_FIXED_START : at), first_idx=idx, before=vma_count;
            if ((boot && vma_insert(idx++,(Vma){GOW_FIXED_START,GOW_FIXED_END,KIND_RESERVED,0,0,GOW_GUARD,{0}})) ||
                (at<start && vma_insert(idx++,(Vma){at,start,KIND_RESERVED,0,0,GOW_SPARSE,{0}})) ||
                vma_insert(idx++,(Vma){start,end,KIND_RESERVED,0,0,GOW_GUARD,{0}}) ||
                vma_insert(idx,(Vma){end,at+size,KIND_RESERVED,0,0,GOW_SPARSE,{0}})) {
                if (vma_count>before) vma_erase(first_idx,vma_count-before);
                if (boot) release_fixed();
                munmap((void*)start,span);
                return 0;
            }
            guard_start=start; guard_end=end;
            printf("GOW2018: PRT guard base=%p start=%p end=%p retries=%u\n",
                   (void*)at,want,(void*)end,conflicts);
            return at;
        }
    }
    fprintf(stderr,"GOW2018: PRT guard unavailable retries=%u\n",conflicts);
    return 0;
}
#endif
static uintptr_t prt_aperture;
static int sparse_reservation(size_t i) {
    return i<vma_count && vmas[i].kind==KIND_RESERVED && vmas[i].phys==GOW_SPARSE;
}
/* Places a host mapping; with MAP_FIXED it replaces what the guest had there. */
static int32_t place(void **inout, uint64_t size, int prot, int flags, uint64_t alignment,
                     int kind, int type, uint64_t phys) {
    uintptr_t address=(uintptr_t)*inout;
#ifndef _WIN32
    if (!(flags & MAP_FIXED_FLAG)) {
        if (kind==KIND_RESERVED && size==GOW_PRT_SIZE) {
            address=reserve_prt(size,alignment);
            if (!address) return NO_MEMORY;
            *inout=(void *)address;
            prt_aperture=address;
            printf("GOW2018: sparse PRT reservation %p, %" PRIu64 " bytes\n",*inout,size);
            return 0;
        }
        if (address>=GOW_HOST_END) address=USER_MIN;
    }
#endif
    if (flags & MAP_FIXED_FLAG) {
        if (!address || address%PAGE) return INVALID;
        if ((flags & MAP_NO_OVERWRITE) && overlaps(address,address+size,1)) return NO_MEMORY;
    } else {
        address=find_free(address,size,alignment);
        if (!address) return NO_MEMORY;
    }
#ifndef _WIN32
    size_t vi=vma_index(address);
    const int inside=vi<vma_count && vmas[vi].start<=address;
    const int guarded=inside && vmas[vi].kind==KIND_RESERVED && vmas[vi].phys==GOW_GUARD;
    const int aperture=prt_aperture && address>=prt_aperture && address-prt_aperture<GOW_PRT_SIZE;
    // A released streaming page becomes a hole. Reclaim it only if still free.
    const int sparse=(inside && sparse_reservation(vi)) || (aperture && !inside);
    /* Above the normal arena accept only unused sparse pages. Never
     * replace an Android mapping there, even on old kernels. */
    uintptr_t limit=(sparse || guarded || aperture) ? UINT64_C(0x8000000000) : GOW_HOST_END;
    if (address>=limit || size>limit-address) {
        fprintf(stderr,"GOW2018: map exceeds host range %p size=%" PRIu64 "\n",(void*)address,size);
        return NO_MEMORY;
    }
    if (guarded && (address+size>vmas[vi].end || kind==KIND_RESERVED)) return NO_MEMORY;
    if (aperture && inside && !guarded && !sparse &&
        !covered(address,address+size,0)) return NO_MEMORY;
    if (sparse) {
        if (kind==KIND_RESERVED || (inside ? address+size>vmas[vi].end :
            (vi<vma_count && address+size>vmas[vi].start))) return NO_MEMORY;
        void *mapped=mmap((void*)address,size,host_prot(prot),MAP_SHARED|MAP_FIXED_NOREPLACE,pool_fd,(off_t)phys);
        if (mapped==MAP_FAILED) {
            fprintf(stderr,"GOW2018: sparse map rejected %p size=%" PRIu64
                    " errno=%d offset=%#" PRIxPTR " guard=[%p,%p)\n",
                    (void*)address,size,errno,address-prt_aperture,(void*)guard_start,(void*)guard_end);
            return NO_MEMORY;
        }
        if (mapped!=(void*)address) { munmap(mapped,size); return NO_MEMORY; }
    } else if (host_map(address,size,host_prot(prot),kind==KIND_RESERVED,phys)) return NO_MEMORY;
    if ((guarded || sparse) && aperture) {
        static unsigned prt_log_count;
        if (prt_log_count++<4 || (address-prt_aperture)==UINT64_C(0x3818800000))
            printf("GOW2018: sparse mapping %p size=%" PRIu64 " offset=%#" PRIxPTR "\n",(void*)address,size,address-prt_aperture);
    }
#else
    if (host_map(address,size,host_prot(prot),kind==KIND_RESERVED,phys)) return NO_MEMORY;
#endif
    void *mapped=(void *)address;
    drop_range(address,address+size);
    if (vma_insert(vma_index(address),(Vma){address,address+size,kind,prot,type,phys,{0}})) return NO_MEMORY;
    if (kind==KIND_FLEXIBLE) flexible_bytes+=size;
    if (kind!=KIND_RESERVED) queue_hook(HOOK_MAP,address,size);
    *inout=mapped;
    return 0;
}
static int block_type(uint64_t phys) {
    for (int i=0;i<LIMIT;++i)
        if (blocks[i].used && phys>=blocks[i].start && phys-blocks[i].start<blocks[i].size) return blocks[i].type;
    return -1;
}
static int direct_range_allocated(uint64_t phys, uint64_t size) {
    for (uint64_t at=phys; at<phys+size;) {
        int found=0;
        for (int i=0;i<LIMIT;++i) if (blocks[i].used && at>=blocks[i].start && at-blocks[i].start<blocks[i].size) {
            at=blocks[i].start+blocks[i].size; found=1; break;
        }
        if (!found) return 0;
    }
    return 1;
}

static ABI uint64_t direct_size(void) { return POOL_SIZE; }
static ABI int32_t direct_allocate(int64_t low, int64_t high, uint64_t size,
                                  uint64_t alignment, int type, int64_t *out) {
    if (!alignment) alignment = PAGE;
    if (!out || low < 0 || high < 0 || !size || size % PAGE || !valid_alignment(alignment) || type < 0 || type > 10)
        return INVALID;
    uint64_t end = (uint64_t)high < POOL_SIZE ? (uint64_t)high : POOL_SIZE;
    if ((uint64_t)low >= end || size > end - (uint64_t)low) return NO_SPACE;
    write_lock();
    if (pool()) { write_unlock(); return NO_MEMORY; }
    uint64_t start = align_up((uint64_t)low, alignment);
    int slot = -1;
    for (int i=0; i<LIMIT; ++i) if (!blocks[i].used) { slot=i; break; }
    for (;;) {
        if (slot<0 || start > end || size > end-start) { write_unlock(); return NO_SPACE; }
        int overlap = 0;
        for (int i=0; i<LIMIT; ++i) {
            Block b = blocks[i];
            if (b.used && start < b.start+b.size && b.start < start+size) {
                start = align_up(b.start+b.size, alignment); overlap = 1; break;
            }
        }
        if (!overlap) break;
    }
    blocks[slot] = (Block){start, size, type, 1}; *out = (int64_t)start;
    ++allocations; live_bytes += size;
    write_unlock();
    printf("Runtime: direct allocation offset=0x%" PRIx64 ", size=%" PRIu64 " bytes, type=%d\n", start, size, type);
    return 0;
}
static int32_t map_direct_locked(void **out, uint64_t size, int prot, int flags, int64_t physical, uint64_t alignment) {
    if (!alignment) alignment=PAGE;
    if (!out || physical < 0 || (uint64_t)physical % PAGE || !size || size % PAGE || !valid_alignment(alignment) ||
        (prot & ~0x37)) return INVALID;
    if (!direct_range_allocated((uint64_t)physical,size)) return INVALID;
    int32_t result=place(out,size,prot,flags,alignment,KIND_DIRECT,block_type((uint64_t)physical),(uint64_t)physical);
    if (!result) ++maps;
    return result;
}
static ABI int32_t direct_map(void **out, uint64_t size, int prot, int flags, int64_t physical, uint64_t alignment) {
    write_lock();
    int32_t result=map_direct_locked(out,size,prot,flags,physical,alignment);
    write_unlock();
    flush_hooks();
    if (!result) printf("Runtime: mapped direct memory %p, size=%" PRIu64 ", prot=0x%x\n", *out, size, prot);
    return result;
}
static ABI int32_t direct_map_named(void **out, uint64_t size, int prot, int flags, int64_t physical,
                                    uint64_t alignment, const char *name) {
    (void)name; return direct_map(out,size,prot,flags,physical,alignment);
}
static int32_t unmap_locked(uintptr_t start, uint64_t size, int notify) {
    if (start%PAGE || !size) return INVALID;
    uint64_t end=start+align_up(size,PAGE);
    for (size_t i=vma_index(start); i<vma_count && vmas[i].start<end; ++i)
        if (notify && vmas[i].kind!=KIND_RESERVED) {
            uintptr_t a=vmas[i].start>start ? vmas[i].start : start, b=vmas[i].end<end ? vmas[i].end : end;
            queue_hook(HOOK_UNMAP,a,b-a);
        }
#ifndef _WIN32
    // R21: an unmapped PRT tile was reclaimed by the host before the next
    // upload. Keep the address reserved between uses. Only replace a range
    // still fully owned by our guard or direct mappings, never a hole.
    const int scratch=fixed_owned && start>=GOW_FIXED_START && end<=GOW_FIXED_END;
    if (((guard_start && start>=guard_start && end<=guard_end) || scratch) &&
        start<end && covered(start,end,1)) {
        int owned=1;
        for (size_t j=vma_index(start);j<vma_count && vmas[j].start<end;++j) {
            if (vmas[j].kind!=KIND_DIRECT &&
                !(vmas[j].kind==KIND_RESERVED && vmas[j].phys==GOW_GUARD)) {
                owned=0; break;
            }
        }
        if (owned) {
            int error;
            size_t i=carve(start,end,&error);
            if (!error && !host_map(start,end-start,0,1,0)) {
                size_t next=vma_index(end);
                if (i && vmas[i-1].end==start && vmas[i-1].kind==KIND_RESERVED &&
                    vmas[i-1].phys==GOW_GUARD) start=vmas[--i].start;
                if (next<vma_count && vmas[next].start==end && vmas[next].kind==KIND_RESERVED &&
                    vmas[next].phys==GOW_GUARD) end=vmas[next++].end;
                vmas[i]=(Vma){start,end,KIND_RESERVED,0,0,GOW_GUARD,{0}};
                if (next>i+1) vma_erase(i+1,next-i-1);
                return 0;
            }
        }
    }
#endif
    for (size_t i=vma_index(start); i<vma_count && vmas[i].start<end; ++i) {
        uintptr_t a=vmas[i].start>start ? vmas[i].start : start, b=vmas[i].end<end ? vmas[i].end : end;
        if (!sparse_reservation(i) && host_unmap(a,b-a)) return INVALID;
    }
    drop_range(start,end);
    return 0;
}
static ABI int32_t direct_unmap(void *address, uint64_t size) {
    /* The GPU forgets the range before it disappears (as shadPS4's early GPU unmap). */
    if (hook_unmap && !((uintptr_t)address%PAGE) && size) hook_unmap((uintptr_t)address,align_up(size,PAGE));
    write_lock();
    int32_t result=unmap_locked((uintptr_t)address,size,0);
    write_unlock();
    return result;
}
static ABI int32_t direct_release(uint64_t start, uint64_t size) {
    if (start % PAGE || size % PAGE) return INVALID;
    if (!size) return 0;
    write_lock();
    if (!direct_range_allocated(start,size)) { write_unlock(); return INVALID; }
    /* Mappings of released physical pages disappear with them. */
    for (size_t i=0; i<vma_count;) {
        Vma v=vmas[i];
        uint64_t length=v.end-v.start;
        if (v.kind==KIND_DIRECT && v.phys<start+size && start<v.phys+length) {
            uint64_t a=v.phys>start ? v.phys : start, b=v.phys+length<start+size ? v.phys+length : start+size;
            unmap_locked(v.start+(a-v.phys),b-a,1);
            i=vma_index(v.start);
            continue;
        }
        ++i;
    }
    for (int i=0; i<LIMIT; ++i) {
        Block *b=&blocks[i];
        if (!b->used || b->start>=start+size || start>=b->start+b->size) continue;
        uint64_t a=b->start>start ? b->start : start, e=b->start+b->size<start+size ? b->start+b->size : start+size;
        Block left=*b, right=*b;
        left.size=a-b->start; right.start=e; right.size=b->start+b->size-e;
        b->used=0;
        if (left.size) *b=left;
        if (right.size) for (int j=0;j<LIMIT;++j) if (!blocks[j].used) { blocks[j]=right; break; }
        live_bytes-=e-a;
    }
    host_discard(start,size); /* zero on reuse */
    write_unlock();
    flush_hooks();
    return 0;
}
static int32_t map_flexible_locked(void **inout, uint64_t size, int prot, int flags) {
    if (!inout || !size || size%PAGE || (prot & ~0x37)) return INVALID;
    if (flexible_bytes+size>FLEXIBLE_SIZE || pool()) return NO_MEMORY;
    uint64_t phys=flex_alloc(size);
    if (phys==UINT64_MAX) return NO_MEMORY;
    int32_t result=place(inout,size,prot,flags,PAGE,KIND_FLEXIBLE,0,phys);
    if (result) flex_free(phys,size); else ++flexible_maps;
    return result;
}
static ABI int32_t map_flexible(void **inout, uint64_t size, int prot, int flags) {
    write_lock();
    int32_t result=map_flexible_locked(inout,size,prot,flags);
    write_unlock();
    flush_hooks();
    if (!result) printf("Runtime: mapped flexible memory %p, size=%" PRIu64 ", prot=0x%x\n", *inout, size, prot);
    else fprintf(stderr,"Runtime: flexible map of %" PRIu64 " bytes failed (0x%x), in use=%" PRIu64 "\n",
                 size, (unsigned)result, flexible_bytes);
    return result;
}
static ABI int32_t map_flexible_named(void **inout, uint64_t size, int prot, int flags, const char *name) {
    (void)name; return map_flexible(inout,size,prot,flags);
}
static ABI int32_t release_flexible(void *address, uint64_t size) { return direct_unmap(address,size); }
/* POSIX mmap as libc uses it: anonymous memory from the flexible pool. File mappings fail with
 * ENODEV (no guest file descriptor can be mapped). */
static ABI void *posix_mmap(void *address, uint64_t size, int prot, int flags, int fd, int64_t offset) {
    if (!(flags & 0x1000) || fd!=-1 || offset) { *runtime_errno()=19; return (void *)-1; }
    void *out=address;
    int32_t r=map_flexible(&out,(size+PAGE-1)&~(PAGE-1),prot,flags & 0x10);
    if (r) { *runtime_errno()=12; return (void *)-1; }
    return out;
}
static ABI int32_t posix_msync(void *address, uint64_t size, int flags) { (void)address; (void)size; (void)flags; return 0; }
static ABI int32_t reserve_range(void **inout, uint64_t size, int flags, uint64_t alignment) {
    if (!alignment) alignment=PAGE;
    if (!inout || !size || size%PAGE || !valid_alignment(alignment)) return INVALID;
    write_lock();
    if ((flags & MAP_FIXED_FLAG) && overlaps((uintptr_t)*inout,(uintptr_t)*inout+size,0)) {
        write_unlock(); return NO_MEMORY;
    }
    int32_t result=place(inout,size,0,flags,alignment,KIND_RESERVED,0,0);
    write_unlock();
    if (!result) printf("Runtime: reserved virtual range %p, size=%" PRIu64 "\n", *inout, size);
    return result;
}
static int32_t protect_locked(uintptr_t start, uint64_t size, int prot, int type) {
    uintptr_t end=start+align_up(size,PAGE);
    start&=~(uintptr_t)(PAGE-1);
    if ((prot & ~0x37) || !covered(start,end,0)) return INVALID;
    if (host_protect(start,end-start,host_prot(prot))) return INVALID;
    int error; size_t i=carve(start,end,&error);
    if (error) return NO_MEMORY;
    for (; i<vma_count && vmas[i].start<end; ++i) { vmas[i].prot=prot; if (type>=0) vmas[i].type=type; }
    queue_hook(HOOK_INVALIDATE,start,end-start);
    ++protects;
    return 0;
}
static ABI int32_t kernel_mprotect(const void *address, uint64_t size, int prot) {
    write_lock();
    int32_t result=protect_locked((uintptr_t)address,size,prot,-1);
    write_unlock();
    flush_hooks();
    return result;
}
static ABI int32_t query_protection(void *address, void **start, void **end, uint32_t *prot) {
    read_lock();
    size_t i=vma_index((uintptr_t)address);
    if (i==vma_count || vmas[i].start>(uintptr_t)address || vmas[i].kind==KIND_RESERVED) {
        read_unlock(); return ACCESS;
    }
    /* Report the whole contiguous run with identical protection. */
    size_t first=i, last=i;
    while (first && vmas[first-1].end==vmas[first].start && vmas[first-1].kind!=KIND_RESERVED && vmas[first-1].prot==vmas[i].prot) --first;
    while (last+1<vma_count && vmas[last+1].start==vmas[last].end && vmas[last+1].kind!=KIND_RESERVED && vmas[last+1].prot==vmas[i].prot) ++last;
    if (start) *start=(void *)vmas[first].start;
    if (end) *end=(void *)vmas[last].end;
    if (prot) *prot=(uint32_t)vmas[i].prot;
    __atomic_add_fetch(&queries,1,__ATOMIC_RELAXED);
    read_unlock();
    return 0;
}
static ABI int32_t virtual_query(const void *address, int flags, VirtualQueryInfo *info, uint64_t info_size) {
    if (!info || info_size!=sizeof(*info)) return INVALID;
    read_lock();
    size_t i=vma_index((uintptr_t)address);
    if (i==vma_count || (vmas[i].start>(uintptr_t)address && !(flags & 1))) { read_unlock(); return ACCESS; }
    Vma v=vmas[i];
    memset(info,0,sizeof(*info));
    info->start=v.start; info->end=v.end;
    info->offset=v.kind==KIND_DIRECT ? v.phys : 0;
    info->protection=v.prot; info->memory_type=v.type;
    info->flags=(v.kind==KIND_FLEXIBLE ? 1u : 0) | (v.kind==KIND_DIRECT ? 2u : 0) | (v.kind!=KIND_RESERVED ? 16u : 0);
    strcpy(info->name, v.name[0] ? v.name : v.kind==KIND_RESERVED ? "reserved" : v.kind==KIND_DIRECT ? "direct" : "flexible");
    __atomic_add_fetch(&queries,1,__ATOMIC_RELAXED);
    read_unlock();
    return 0;
}
static ABI int32_t direct_memory_type(uint64_t phys, int *type, void **start, void **end) {
    read_lock();
    for (int i=0;i<LIMIT;++i) if (blocks[i].used && phys>=blocks[i].start && phys-blocks[i].start<blocks[i].size) {
        if (type) *type=blocks[i].type;
        if (start) *start=(void *)(uintptr_t)blocks[i].start;
        if (end) *end=(void *)(uintptr_t)(blocks[i].start+blocks[i].size);
        read_unlock(); return 0;
    }
    read_unlock();
    return ACCESS;
}
#ifndef _WIN32
static uint64_t prt_batch_saved;
static int prt_batch_run(BatchEntry *e, int count, int flags) {
    if (count<2 || !(flags&MAP_FIXED_FLAG) || e->operation ||
        !e->start || (uintptr_t)e->start%PAGE || !e->length ||
        e->length%PAGE || e->offset%PAGE || ((uint8_t)e->prot&~0x37) ||
        e->offset>=POOL_SIZE || e->length>POOL_SIZE-e->offset) return 0;
    uintptr_t start=(uintptr_t)e->start;
    if (start<guard_start || start>=guard_end || e->length>guard_end-start) return 0;
    size_t vi=vma_index(start);
    if (vi>=vma_count || vmas[vi].start>start ||
        vmas[vi].kind!=KIND_RESERVED || vmas[vi].phys!=GOW_GUARD ||
        e->length>vmas[vi].end-start) return 0;
    // Require one physical allocation, any other arrangement uses old path.
    uint64_t physical_end=0;
    int type=-1;
    for (int i=0;i<LIMIT;++i) if (blocks[i].used && e->offset>=blocks[i].start &&
        e->offset-blocks[i].start<blocks[i].size) {
        physical_end=blocks[i].start+blocks[i].size; type=blocks[i].type; break;
    }
    if (type<0 || e->length>physical_end-e->offset) return 0;
    uint64_t total=e->length;
    int n=1;
    for (;n<count && n<64;++n) {
        const BatchEntry *x=&e[n];
        if (x->operation || x->prot!=e->prot || (uintptr_t)x->start!=start+total ||
            x->offset!=e->offset+total || !x->length || x->length%PAGE ||
            x->length>physical_end-e->offset-total ||
            x->length>vmas[vi].end-start-total) break;
        total+=x->length;
    }
    if (n<2) return 0;
    // Reserve room first, preserving individual guest VMA and notification
    // boundaries exactly. A failed mmap falls back to individual entries.
    if (vma_capacity-vma_count<(size_t)n+2) return 0;
    if (host_map(start,total,host_prot((uint8_t)e->prot),0,e->offset)) return 0;
    drop_range(start,start+total);
    for (int i=0;i<n;++i) {
        uintptr_t at=(uintptr_t)e[i].start;
        vma_insert(vma_index(at),(Vma){at,at+e[i].length,KIND_DIRECT,(uint8_t)e[i].prot,type,e[i].offset,{0}});
        queue_hook(HOOK_MAP,at,e[i].length);
    }
    maps+=n;
    prt_batch_saved+=n-1;
    static uint64_t next_report=1;
    if (prt_batch_saved>=next_report) {
        printf("GOW63 PRT host maps omitted=%" PRIu64 "\n",prt_batch_saved);
        next_report=prt_batch_saved+1024;
    }
    return n;
}
#endif
static ABI int32_t batch_map2(BatchEntry *entries, int count, int *processed, int flags) {
    if (!entries || count<0) return INVALID;
    int32_t result=0; int done=0;
    write_lock();
    for (; done<count; ++done) {
        BatchEntry *e=&entries[done];
#ifndef _WIN32
        int joined=prt_batch_run(e,count-done,flags);
        if (joined) { done+=joined-1; continue; }
#endif
        switch (e->operation) {
        case 0: result=map_direct_locked(&e->start,e->length,(uint8_t)e->prot,flags,(int64_t)e->offset,0); break;
        case 1: result=unmap_locked((uintptr_t)e->start,e->length,1); break;
        case 2: result=protect_locked((uintptr_t)e->start,e->length,(uint8_t)e->prot,-1); break;
        case 3: result=map_flexible_locked(&e->start,e->length,(uint8_t)e->prot,flags); break;
        case 4: result=protect_locked((uintptr_t)e->start,e->length,(uint8_t)e->prot,e->type); break;
        default: result=INVALID;
        }
        if (result) break;
    }
    write_unlock();
    flush_hooks();
    if (result && done<count) {
        static unsigned errors;
        if (__atomic_fetch_add(&errors,1,__ATOMIC_RELAXED)<16)
            fprintf(stderr,"GOW2018: batch failure %d/%d op=%d address=%p bytes=%" PRIu64 " result=%#x\n",
                    done,count,entries[done].operation,entries[done].start,entries[done].length,(unsigned)result);
    }
    if (processed) *processed=done;
    return result;
}
static ABI int32_t batch_map(BatchEntry *entries, int count, int *processed) {
    return batch_map2(entries,count,processed,MAP_FIXED_FLAG);
}
static ABI int32_t set_virtual_range_name(const void *address, uint64_t size, const char *name) {
    if (!name) return (int32_t)0x8002000e;
    size_t length=strnlen(name,32);
    if (length>=32) return (int32_t)0x8002003f;
    uintptr_t start=(uintptr_t)address & ~(uintptr_t)(PAGE-1);
    if (!size || size>UINT64_MAX-(PAGE-1)) return INVALID;
    size=align_up(size,PAGE);
    if (start<USER_MIN || start>=USER_MAX || size>USER_MAX-start) return INVALID;
    uintptr_t end=start+size;
    write_lock();
    if (!covered(start,end,1)) { write_unlock(); return INVALID; }
    int error;
    size_t i=carve(start,end,&error);
    if (error) { write_unlock(); return NO_MEMORY; }
    for (; i<vma_count && vmas[i].start<end; ++i) {
        memset(vmas[i].name,0,sizeof(vmas[i].name));
        memcpy(vmas[i].name,name,length);
    }
    write_unlock();
    return 0;
}
static ABI int32_t base_console(void) { return 0; }
static ABI int32_t mtype_protect(const void *addr, uint64_t size, int type, int prot) {
    (void)type; /* Host protection has no PS4 cache-type equivalent. */
    return kernel_mprotect(addr,size,prot);
}
/* The game reserves its own range and maps backing separately. */
static struct { uintptr_t address; uint64_t size; } prt[4];
static ABI int32_t set_prt(int id,void *base,uint64_t size) {
    uintptr_t address=(uintptr_t)base;
    if (id<0 || id>=4 || address<USER_MIN || address>=USER_MAX ||
        address%4096 || size>USER_MAX-address) return INVALID;
    write_lock();
    prt[id].address=address;
    prt[id].size=size;
    write_unlock();
    printf("GOW2018: PRT aperture %d, %" PRIu64 " bytes\n",id,size);
    return 0;
}
/* No PS4 kernel page counters are available on Bionic. */
static ABI int32_t no_page_stats(void) { return (int32_t)0x8002002d; }
static const RuntimeExport exports[]={
    {"sceKernelSetPrtAperture",set_prt},{"sceKernelGetPageTableStats",no_page_stats},
    {"sceKernelIsNeoMode",base_console}, {"sceKernelIsProspero",base_console},
    {"sceKernelSetVirtualRangeName",set_virtual_range_name},
    {"sceKernelCheckedReleaseDirectMemory",direct_release}, {"sceKernelMtypeprotect",mtype_protect},
    {"mmap",posix_mmap}, {"msync",posix_msync},
    {"sceKernelGetDirectMemorySize",direct_size}, {"sceKernelAllocateDirectMemory",direct_allocate},
    {"sceKernelMapDirectMemory",direct_map}, {"sceKernelMapNamedDirectMemory",direct_map_named},
    {"sceKernelReleaseDirectMemory",direct_release}, {"sceKernelMunmap",direct_unmap}, {"munmap",direct_unmap},
    {"sceKernelMapFlexibleMemory",map_flexible}, {"sceKernelMapNamedFlexibleMemory",map_flexible_named},
    {"sceKernelReleaseFlexibleMemory",release_flexible}, {"sceKernelReserveVirtualRange",reserve_range},
    {"sceKernelMprotect",kernel_mprotect}, {"sceKernelQueryMemoryProtection",query_protection},
    {"sceKernelVirtualQuery",virtual_query}, {"sceKernelGetDirectMemoryType",direct_memory_type},
    {"sceKernelBatchMap",batch_map}, {"sceKernelBatchMap2",batch_map2},
};
uintptr_t runtime_memory_resolve(const char *name) {
    /* Direct-memory NIDs are exercised by test_runtime.c before names are loaded. */
    if (!strcmp(name, "pO96TwzOm5E#libkernel")) return (uintptr_t)direct_size;
    if (!strcmp(name, "rTXw65xmLIA#libkernel")) return (uintptr_t)direct_allocate;
    if (!strcmp(name, "L-Q3LEjIbgA#libkernel")) return (uintptr_t)direct_map;
    if (!strcmp(name, "MBuItvba6z8#libkernel")) return (uintptr_t)direct_release;
    if (!strcmp(name, "cQke9UuBQOk#libkernel")) return (uintptr_t)direct_unmap;
    return RUNTIME_LOOKUP(exports,name);
}
#ifndef _WIN32
/* CUSA07408 01.35 audio handles point into the image's slot table.
 * RVA 3905ba sign-extends the stored low dword before dereferencing it.
 * Keep the whole relocated image in positive int32 space, independently
 * of the stacks, FEX thunks and general-purpose low allocator. */
void *runtime_image_map(size_t size) {
    const uintptr_t limit=UINT64_C(0x80000000);
    if (!size || size>limit) return NULL;
    for (uintptr_t base=0x400000; base<=limit-size; base+=0x400000) {
        void *p=mmap((void*)base,size,PROT_READ|PROT_WRITE,
                     MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
        if (p==MAP_FAILED) continue;
        if ((uintptr_t)p==base) return p;
        munmap(p,size);
    }
    return NULL;
}
#endif
/* Host-owned memory the guest can see (image, stacks, trampolines) lives in
 * [LOW_MIN, USER_MIN): PS4 code packs pointers into 40-bit fields. */
#define LOW_MIN UINT64_C(0x0800000000)
static uintptr_t low_next=LOW_MIN;
void *runtime_low_map(size_t size, int prot) {
    size=align_up(size,PAGE);
    write_lock();
#ifdef _WIN32
    void *p=NULL;
    while (!p && low_next+size<=USER_MIN) {
        p=VirtualAlloc((void *)low_next,size,MEM_RESERVE|MEM_COMMIT,win_prot(prot));
        low_next+=size+UINT64_C(65536); /* unmapped gap catches overruns; allocation granularity */
    }
    write_unlock();
    return p;
#else
    void *p=MAP_FAILED;
    while (low_next+size<=USER_MIN) {
        p=mmap((void *)low_next,size,prot,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
        low_next+=size+PAGE; /* unmapped gap catches overruns */
        if (p!=MAP_FAILED) break;
    }
    write_unlock();
    return p==MAP_FAILED ? NULL : p;
#endif
}
/* ---- GPU library interface (gpu/shim/gow3gpu.cpp) ---- */
/* Optimizations switched off at run time (diagnostics): the number in the file named by
 * GOW3_TOGGLE_FILE, re-read every 250 ms. Bits: 1 region cache, 2 fetch shader cache,
 * 4 page tracking early exit, 8 pending-op poll limit, 16 threaded Vulkan recording,
 * 32 texture descriptor cache, 64 lock-free upload check, 128 image lookup cache,
 * 256 buffer uploads on the recording thread, 512 barrier tracker insert memo,
 * 1024 texture binding memo, 2048 page-granular read tracking for barriers,
 * 4096 resource sharps read by the draw-preparation workers,
 * 8192 prepared draws from the draw-preparation workers,
 * 16384 small read-only buffer copies on the recording thread,
 * 32768 hot pages (opt-in with GOW3_HOT_PAGES=1),
 * 65536 unprotect the 256 KiB window around a guest write fault (GOW3_FAULT_WINDOW KiB),
 * 131072 large guest memory copies split across copy threads (GOW3_COPY_THREADS),
 * 262144 with GOW3_ASYNC_FENCES=1: wait for guest copies at fences again,
 * 524288 small guest copies batched for the copy threads instead of the recording thread,
 * 1073741824 the lock-free UpdateImage path for clean, tracked images. */
/* Bits 32 and up: the draw pipeline and related GPU thread work (gpu/shim/gow3_toggles.h). */
uint64_t runtime_disabled_optimizations;
/* Speculative readers of guest memory (GPU draw-preparation workers) register a recovery
 * point: a fault on that thread jumps back to it instead of terminating (probe.c). */
__thread sigjmp_buf *runtime_fault_recover;
static void *toggle_watcher(void *path) {
    for (unsigned long long last=ULLONG_MAX;;) {
        FILE *f=fopen(path,"r");
        unsigned long long value=0;
        if (f) { if (fscanf(f,"%llu",&value)!=1) value=0; fclose(f); }
        if (value!=last) {
            __atomic_store_n(&runtime_disabled_optimizations,(uint64_t)value,__ATOMIC_RELEASE);
            printf("Runtime: disabled optimizations mask=%llu\n",value);
            last=value;
        }
#ifdef _WIN32
        compat_sleep_ns(250000000);
#else
        struct timespec t={0,250000000}; nanosleep(&t,NULL);
#endif
    }
    return NULL;
}
void runtime_memory_set_gpu_hooks(GpuRange map, GpuRange unmap, GpuRange invalidate) {
    const char *toggles=getenv("GOW3_TOGGLE_FILE");
    static pthread_t watcher;
    if (toggles && !watcher) pthread_create(&watcher,NULL,toggle_watcher,(void *)toggles);
    write_lock();
    hook_map=map; hook_unmap=unmap; hook_invalidate=invalidate;
    for (size_t i=0;i<vma_count;++i) if (vmas[i].kind!=KIND_RESERVED) queue_hook(HOOK_MAP,vmas[i].start,vmas[i].end-vmas[i].start);
    write_unlock();
    flush_hooks();
}
/* Writes through the backing view; 0 when part of the range has no backing. */
int runtime_memory_write_backing(uintptr_t address, const void *data, uint64_t size) {
    read_lock();
    int ok=1;
    for (uintptr_t at=address, end=address+size; at<end && ok;) {
        size_t i=vma_index(at);
        if (i==vma_count || vmas[i].start>at || vmas[i].kind==KIND_RESERVED) { ok=0; break; }
        uint64_t n=(vmas[i].end<end ? vmas[i].end : end)-at;
        memcpy(backing_base+vmas[i].phys+(at-vmas[i].start),(const unsigned char *)data+(at-address),n);
        at+=n;
    }
    read_unlock();
    return ok;
}
/* Per-thread cache of recently found regions for the GPU's per-draw queries:
 * entries hold for as long as the table generation they were read at. */
typedef struct { uint64_t generation; uintptr_t start, end; int kind; } CachedRegion;
// The producer clamps guest constants and then copies them. Keep a direct
// index for both operations. Never turn a multi-VMA prefix into one region.
static __thread CachedRegion region_cache[8];
static __thread CachedRegion region_index132[256];
static __thread unsigned region_cache_next;
static inline CachedRegion *region_slot132(uintptr_t address) {
    const uintptr_t k=address>>15;
    return &region_index132[(k ^ (k>>8) ^ (k>>16)) & 255];
}
static inline __attribute__((always_inline)) const CachedRegion *cached_region(uintptr_t address) {
    const uint64_t generation=__atomic_load_n(&table_generation,__ATOMIC_ACQUIRE);
    if (generation & 1) return NULL;
    CachedRegion *slot=region_slot132(address);
    if (slot->generation==generation && address>=slot->start && address<slot->end)
        return slot;
    for (unsigned i=0;i<8;++i) {
        const CachedRegion *c=&region_cache[i];
        if (c->generation==generation && c->start<=address && address<c->end) {
            *slot=*c;
            return slot;
        }
    }
    return NULL;
}
/* Called under the read lock after a lookup of address. */
static void cache_region(size_t i, uintptr_t address) {
    uint64_t generation=__atomic_load_n(&table_generation,__ATOMIC_ACQUIRE);
    if (i==vma_count || (generation & 1)) return;
    const CachedRegion c={generation,vmas[i].start,vmas[i].end,vmas[i].kind};
    region_cache[region_cache_next++ % 8]=c;
    *region_slot132(address)=c;
}
/* Mapped length from address, up to size, across adjacent mappings. */
uint64_t runtime_memory_clamp(uintptr_t address, uint64_t size) {
    const CachedRegion *c=(runtime_disabled_optimizations & 1) ? NULL : cached_region(address);
    if (c && c->kind!=KIND_RESERVED && size<=c->end-address) return size;
    /* Keep the original eight-entry lookup for small hot sets. A descriptor
     * may span several adjacent mappings. Cache only the verified mapped
     * prefix, never its protection, backing, or a negative result. */
    typedef struct { uint64_t generation; uintptr_t start, end; } Prefix;
    static __thread Prefix prefixes[256];
    const uintptr_t key=address >> 14;
    Prefix *slot=&prefixes[(key ^ (key >> 8) ^ (key >> 16)) & 255];
    const int enabled=!(runtime_disabled_optimizations & 1);
    if (enabled) {
        uint64_t epoch=__atomic_load_n(&table_generation,__ATOMIC_ACQUIRE);
        if (!(epoch & 1) && slot->generation==epoch && slot->start<=address &&
            address<slot->end && size<=slot->end-address) return size;
    }
    read_lock();
    size_t first=vma_index(address);
    if (first<vma_count && vmas[first].start<=address) cache_region(first,address);
    uint64_t length=0;
    for (size_t i=first; i<vma_count && length<size; ++i) {
        if (vmas[i].start>address+length || vmas[i].kind==KIND_RESERVED) break;
        length=vmas[i].end-address;
    }
    if (enabled && length && !exclusive_depth && address+length>vmas[first].end) {
        slot->start=vmas[first].start;
        slot->end=address+length;
        slot->generation=__atomic_load_n(&table_generation,__ATOMIC_RELAXED);
    }
    read_unlock();
    return length<size ? length : size;
}
/* Region around address: [start,end) mapped or a gap; 0 past the last mapping. */
int runtime_memory_region(uintptr_t address, uintptr_t *start, uintptr_t *end, int *mapped) {
    const CachedRegion *c=(runtime_disabled_optimizations & 1) ? NULL : cached_region(address);
    if (c) { *start=c->start; *end=c->end; *mapped=c->kind!=KIND_RESERVED; return 1; }
    read_lock();
    size_t i=vma_index(address);
    int found=i<vma_count;
    if (found && vmas[i].start<=address) {
        cache_region(i,address);
        *start=vmas[i].start; *end=vmas[i].end; *mapped=vmas[i].kind!=KIND_RESERVED;
    } else if (found) {
        *start=i ? vmas[i-1].end : 0; *end=vmas[i].start; *mapped=0;
    }
    read_unlock();
    return found;
}
/* GPU page tracking: restrict host access, never beyond the guest's own protection. */
void runtime_memory_gpu_protect(uintptr_t address, uint64_t size, int read, int write) {
    read_lock();
    for (size_t i=vma_index(address); i<vma_count && vmas[i].start<address+size; ++i) {
        if (vmas[i].kind==KIND_RESERVED) continue;
        uintptr_t a=vmas[i].start>address ? vmas[i].start : address;
        uintptr_t b=vmas[i].end<address+size ? vmas[i].end : address+size;
        int guest=host_prot(vmas[i].prot);
        int want=(read ? PROT_READ : 0)|(write ? PROT_WRITE|PROT_READ : 0)|(guest & PROT_EXEC);
        const int effective=guest & want;
#if defined(__linux__)
        // mprotect can span adjacent mappings with identical effective
        // permissions. Never bridge a reservation, a hole or a guest boundary
        // with different permissions. Retry separately if a combined call fails.
        size_t last=i;
        uintptr_t end=b;
        while (end<address+size && last+1<vma_count) {
            const Vma *next=&vmas[last+1];
            if (next->start!=end || next->kind==KIND_RESERVED) break;
            const int prot=host_prot(next->prot);
            if ((prot & ((want & ~PROT_EXEC) | (prot & PROT_EXEC)))!=effective) break;
            ++last;
            end=next->end<address+size ? next->end : address+size;
        }
        if (last!=i && !host_protect(a,end-a,effective)) {
            i=last;
            continue;
        }
#endif
        host_protect(a,b-a,effective);
    }
    read_unlock();
}
/* Host view of a guest range, for the GPU backend: the range must be mapped. */
int runtime_memory_is_mapped(uintptr_t address, uint64_t size) {
    const CachedRegion *c=(runtime_disabled_optimizations & 1) ? NULL : cached_region(address);
    if (c && c->kind!=KIND_RESERVED && size<=c->end-address) return 1;
    read_lock();
    int result=covered(address,address+size,0);
    read_unlock();
    return result;
}
void runtime_memory_report(void) {
    printf("Runtime: direct memory allocations=%zu, maps=%zu, live=%" PRIu64 ", budget=%" PRIu64 "\n",
           allocations, maps, live_bytes, POOL_SIZE);
    printf("Runtime: flexible maps=%zu, in use=%" PRIu64 ", protects=%zu, queries=%zu, regions=%zu\n",
           flexible_maps, flexible_bytes, protects, queries, vma_count);
}


#if defined(GOW_SESSION_LAB) && defined(__linux__)
#include "runtime_pool_slot.inc"
int runtime_session_pool(int load,void *context) {
    (void)context;
    const uint64_t limit=POOL_SIZE+FLEX_SPAN;
    slot_quiesced=1;
    int rc=load?load_stopped_pool(limit):save_stopped_pool(limit);
    slot_quiesced=0;
    return rc;
}
void runtime_session_drop_pool(void) { delete_pool_slot(); }
#endif
