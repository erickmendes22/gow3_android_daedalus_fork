from pathlib import Path
s=Path(__import__('os').environ['GPUROOT']+'/video_core/page_manager.cpp').read_text()
loop=s[s.index('        auto perms = cached_pages[page]'):s.index('    template <bool track, bool is_read>\n    void UpdatePageWatchersForRegion')]
loop=loop[:loop.index('        if (!rasterizer')] +loop[loop.index('        if constexpr (!is_read)'):]
loop=loop.replace('if constexpr (!is_read)','if constexpr (fast && !is_read)')
s=Path(__import__('os').environ['GPUROOT']+'/video_core/page_state.h').read_text()
Path('page.inc').write_text(s[s.index('namespace VideoCore'):]+'''\nusing namespace VideoCore;
constexpr u64 PM_PAGE_BITS=12,PM_PAGE_SIZE=4096;
#define RENDERER_TRACE
PageState cached_pages[1024];
char* mem;
vector<array<size_t,3>> calls;
bool use_kernel;
void Protect(u64 addr,u64 len,Core::MemoryPermission p){
 if(use_kernel){assert(mprotect(mem+addr,len,int(p))==0);}
 else calls.push_back({addr,len,size_t(p)});
}
template<bool fast,bool track,bool is_read=false>
void update(size_t page, size_t page_end) {
''' +loop)
