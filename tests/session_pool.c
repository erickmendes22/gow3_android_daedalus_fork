// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/runtime_memory.c"
#include "../src/runtime_pool_slot.inc"
#include <assert.h>
unsigned char *session_memory(void) {
    int64_t phys;
    void *p=(void*)USER_MIN;
    assert(!direct_allocate(0,POOL_SIZE,4*PAGE,PAGE,0,&phys));
    assert(!direct_map(&p,4*PAGE,3,MAP_FIXED_FLAG,phys,PAGE));
    return p;
}
typedef struct { uint64_t address,size,flags; } Segment;
#include "../src/session_image.inc"
static unsigned char program[65536];
static Segment layout[]={{0,8192,5},{8192,16384,6},{24576,16384,4},{40960,24576,6}};
static ImageSlot modules={NULL,program,sizeof(program),4,layout};
static int pool_op(int load,void *opaque) {
    uint64_t cap=*(uint64_t*)opaque;
    return load?load_stopped_pool(cap):save_stopped_pool(cap);
}
int session_memory_op(int load,uint64_t cap) {
    return session_image_op(&modules,load,sizeof(program),pool_op,&cap);
}
void session_memory_delete(void) { session_image_delete(&modules); delete_pool_slot(); }
unsigned char *session_program(void) { return program; }
