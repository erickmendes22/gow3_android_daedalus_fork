#include <bits/stdc++.h>
#include "common/lru_cache.h"
#include "gow116_memory.h"
using namespace std;
using ImageId=unsigned;
constexpr u64 M=1<<20;
struct Image{
 struct Info{u64 guest_address=0,guest_size=0;bool tiled=false;bool IsTiled()const{return tiled;}}info;
 unsigned flags{},alias_generation{};bool dirty=false,alive=false;size_t handle{};
 bool SafeToDownload()const{return dirty;}
};
using I=Image;
struct It{int i;bool operator!=(It b)const{return i!=b.i;}
 struct State{unsigned writer=2,backing=1,writer_uid=2,backing_uid=1;};
 State value()const{return {};}};
struct Map{It find(u64){return {1};}It end(){return {0};}}alias_states;
enum ImageFlagBits{Aliased=1};
enum ReadbackSource{CacheCleanup};
bool True(unsigned v){return v;}
struct Sim{
 u64 pressure_gc_memory=5238*M,critical_gc_memory=5854*M,trigger_gc_memory=4313*M;
 u64 total_used_memory=0,gc_tick=1,now8=800,now=100,visits=0,gc_downloads=0,gc_evictions=0,creates=0,bytes=0,unprotect=0;
 Common::LeastRecentlyUsedCache<unsigned,u64> lru_cache;
 Gow116::Recent recent116;
 vector<I> slot_images=vector<I>(65536);
 std::mutex mutex;
 void ResolveReadbacks(u64,u64,bool,ReadbackSource){++visits;}
 bool IsLiveImage(unsigned id,unsigned uid){return id==uid&&slot_images[id].alive;}
 void DownloadImageMemory(unsigned,bool){}
 void FreeImage(unsigned id){
     assert(mprotect(arena + id*mb, slot_images.at(id).info.guest_size, 3)==0);
     assert(madvise(arena + id*mb, slot_images.at(id).info.guest_size, MADV_DONTNEED)==0);

 auto& im=slot_images.at(id);assert(im.alive&&!im.flags&&!(im.dirty&&im.info.tiled));
 lru_cache.Free(im.handle);if(filter)occupancy.emptied(id);im.alive=false;total_used_memory-=im.info.guest_size;unprotect+=im.info.guest_size/4096;}
 void use(unsigned id,unsigned pages){auto& im=slot_images.at(id);
 if(im.alive){lru_cache.Touch(im.handle,gc_tick);return;}
 memset(arena+id*mb,1,pages*4096);
 assert(mprotect(arena+id*mb,pages*4096,PROT_READ)==0);
 if(filter)occupancy.inserting(id);im.alive=true;im.handle=lru_cache.Insert(id,gc_tick);im.info.guest_size=pages*4096ull;im.info.guest_address=id*M;
 total_used_memory+=im.info.guest_size;++creates;bytes+=im.info.guest_size;}
 void collect(){
#include "gc.inc"
 }
};
