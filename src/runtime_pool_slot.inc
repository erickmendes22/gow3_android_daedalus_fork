/* Linux/Android, same-process physical RAM component only.
 * Include after runtime_memory.c in the stopped-runtime test harness.
 * The coordinator must park all guest and host writers before entry.
 * The VMA lock only serializes changes to the memory layout.
 * The live path preserves all aliases and per-page GPU protections. */
#include <sys/stat.h>

typedef struct {
    int image;
    uint64_t size;
    uint64_t bitmap[sizeof(flex_bitmap)/sizeof(uint64_t)];
    Block allocated[LIMIT];
    size_t count;
    Vma regions[];
} PoolSlot;

static PoolSlot *ram_slot;
static _Thread_local int slot_quiesced;

static void drop_pool_image(PoolSlot *s) {
    if (s) { close(s->image); free(s); }
}

static void delete_pool_slot(void) {
    write_lock();
    PoolSlot *old=ram_slot;
    ram_slot=NULL;
    write_unlock();
    drop_pool_image(old);
}

/* Copy physical extents once even if mapped at many guest addresses.
 * Preserve holes, including the >4 GiB flexible region. Never read
 * through guest virtual addresses with GPU page protections. */
static int copy_pool_file(int src, off_t size, uint64_t budget, int seal) {
    int fd;
    if (slot_quiesced && seal) {
        const char *dir=getenv("TMPDIR");
        char name[4096];
        if(!dir || snprintf(name,sizeof(name),"%s/slot.XXXXXX",dir)>=(int)sizeof(name)) {errno=EINVAL;return -1;}
        fd=mkstemp(name);
        if(fd<0) return -1;
        if(unlink(name)) { close(fd); return -1; }
        fcntl(fd,F_SETFD,FD_CLOEXEC);
        seal=0;
    } else fd=memfd_create("guest-pool-slot",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    if (fd<0) return -1;
    if (ftruncate(fd,size)) goto fail;
    unsigned char *buf=malloc(65536);
    if (!buf) goto fail;
    for (off_t cursor=0;cursor<size;) {
        off_t at=lseek(src,cursor,SEEK_DATA);
        if (at<0 && errno==ENXIO) break;
        if (at<cursor || at>=size) goto bad;
        off_t end=lseek(src,at,SEEK_HOLE);
        if (end<=at || end>size) goto bad;
        if ((uint64_t)(end-at)>budget) { errno=ENOSPC; goto bad; }
        budget-=end-at;
        while (at<end) {
            ssize_t n=pread(src,buf,end-at>65536?65536:end-at,at);
            if (n<0 && errno==EINTR) continue;
            if (n<=0) goto bad;
            for (ssize_t written=0;written<n;) {
                ssize_t k=pwrite(fd,buf+written,n-written,at+written);
                if (k<0 && errno==EINTR) continue;
                if (k<=0) goto bad;
                written+=k;
            }
            at+=n;
        }
        cursor=end;
    }
    free(buf);
    if (seal && fcntl(fd,F_ADD_SEALS,F_SEAL_WRITE|F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL)<0) goto fail;
    return fd;
bad:
    free(buf);
fail:
    { int error=errno?errno:EIO; close(fd); errno=error; return -1; }
}

static int pool_ready(void) {
    return pool_fd>=0 && backing_base && !pending_count &&
           (slot_quiesced || (!hook_map && !hook_unmap && !hook_invalidate));
}

static int save_stopped_pool(uint64_t budget) {
    if (exclusive_depth) return EBUSY;
    write_lock();
    int result=EBUSY;
    if (!pool_ready()) goto done;
    result=ENOMEM;
    if (vma_count>(SIZE_MAX-sizeof(PoolSlot))/sizeof(Vma)) goto done;
    PoolSlot *s=malloc(sizeof(*s)+sizeof(Vma)*vma_count);
    if (!s) goto done;
    s->size=POOL_SIZE+FLEX_SPAN;
    s->count=vma_count;
    if (vma_count) memcpy(s->regions,vmas,vma_count*sizeof(Vma));
    memcpy(s->allocated,blocks,sizeof(blocks));
    memcpy(s->bitmap,flex_bitmap,sizeof(flex_bitmap));
    s->image=copy_pool_file(pool_fd,s->size,budget,1);
    if (s->image<0) { result=errno; free(s); goto done; }
    drop_pool_image(ram_slot);
    ram_slot=s;
    result=0;
done:
    write_unlock();
    return result;
}

static int bind_pool_region(const Vma *v,int fd) {
    if (v->kind==KIND_RESERVED) return 0;
    return mmap((void*)v->start,v->end-v->start,host_prot(v->prot),
                MAP_SHARED|MAP_FIXED,fd,v->phys)==MAP_FAILED ? errno : 0;
}

static int load_stopped_pool(uint64_t budget) {
    if (exclusive_depth) return EBUSY;
    write_lock();
    PoolSlot *s=ram_slot;
    int result=ENOENT;
    if (!s) goto done;
    result=EBUSY;
    if (!pool_ready()) goto done;
    result=ESTALE;
    if (s->size!=POOL_SIZE+FLEX_SPAN || s->count!=vma_count ||
        (vma_count && memcmp(s->regions,vmas,vma_count*sizeof(Vma))) ||
        memcmp(s->allocated,blocks,sizeof(blocks)) ||
        memcmp(s->bitmap,flex_bitmap,sizeof(flex_bitmap))) goto done;
    if(slot_quiesced) {
        // Determine the union before changing RAM. Include pages dirtied
        // since capture, which must become zero when absent from the slot.
        size_t pages=(s->size+4095)/4096;
        unsigned char *used=calloc(pages,1);
        if(!used) {result=ENOMEM;goto done;}
        int sources[]={pool_fd,s->image};
        result=0;
        for(int i=0;i<2 && !result;i++) {
            for(off_t pos=0;(uint64_t)pos<s->size;) {
                off_t a=lseek(sources[i],pos,SEEK_DATA);
                if(a<0 && errno==ENXIO) break;
                off_t b=a<0?-1:lseek(sources[i],a,SEEK_HOLE);
                if(a<pos || b<=a || (uint64_t)b>s->size) {result=EIO;break;}
                memset(used+a/4096,1,(b+4095)/4096-a/4096);
                pos=b;
            }
        }
        if(!result) {
            unsigned char *view=mmap(NULL,s->size,PROT_READ,MAP_PRIVATE,s->image,0);
            if(view==MAP_FAILED) result=errno;
            else {
                for(size_t i=0;i<pages;) {
                    if(!used[i]) {i++;continue;}
                    size_t a=i;
                    while(i<pages && used[i]) i++;
                    memcpy(backing_base+a*4096,view+a*4096,(i-a)*4096);
                }
                munmap(view,s->size);
            }
        }
        free(used);
        goto done;
    }
    int next=copy_pool_file(s->image,s->size,budget,0);
    if (next<0) { result=errno; goto done; }
    void *view=mmap(NULL,s->size,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_NORESERVE,next,0);
    if (view==MAP_FAILED) { result=errno; close(next); goto done; }
    for (size_t i=0;i<vma_count;i++) {
        result=bind_pool_region(&vmas[i],next);
        if (result) {
            /* Never resume a partially rebound VM. */
            for (size_t j=0;j<=i;j++)
                if (bind_pool_region(&vmas[j],pool_fd)) abort();
            munmap(view,s->size);
            close(next);
            goto done;
        }
    }
    munmap(backing_base,s->size);
    close(pool_fd);
    pool_fd=next;
    backing_base=view;
    result=0;
done:
    write_unlock();
    return result;
}
