#include "common/arm64_exact_store.h"
#include "common/mali_disjoint_policy.h"
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <unistd.h>
#include <fcntl.h>
using Common::Arm64ExactStore::Decode;
using namespace Common::MaliDisjointPolicy;
struct Entry { uint64_t address, size; bool valid=true, watched=true; };
int main() {
    std::array<uint64_t,31> regs{};
    regs[0]=0x1122334455667788ull; regs[1]=0x1000; regs[2]=0x8877665544332211ull;
    auto vector=[](unsigned n,uint64_t* d){d[0]=100+n;d[1]=200+n;return true;};
    auto test=[&](uint32_t op,uint64_t fault,uint64_t address,uint64_t size,bool wb=false,uint64_t next=0){
        auto x=Decode(op,regs,0x2000,fault,vector);assert(x && x->address==address && x->Size()==size && x->writeback==wb);
        if(wb) assert(x->next_base==next);
        return *x;
    };
    test(0xf9000420,0x1008,0x1008,8);
    test(0xf8008c20,0x1008,0x1008,8,true,0x1008);
    test(0xf8008420,0x1000,0x1000,8,true,0x1008);
    test(0x3c810420,0x1000,0x1000,16,true,0x1010);
    test(0x29008820,0x1004,0x1004,8);
    auto pair=test(0xa9008820,0x1010,0x1008,16);assert(pair.data[0]==regs[0]&&pair.data[2]==regs[2]);
    test(0xa9810820,0x1010,0x1010,16,true,0x1010);
    test(0xa8810820,0x1000,0x1000,16,true,0x1010);
    test(0x2d008820,0x1004,0x1004,8);
    test(0x6d008820,0x1008,0x1008,16);
    auto qpair=test(0xad008820,0x1020,0x1010,32);assert(qpair.data[0]==100&&qpair.data[1]==200&&qpair.data[2]==102&&qpair.data[3]==202);
    test(0xac810820,0x1000,0x1000,32,true,0x1020);
    for(auto op:{0xa8000820u,0xa9400820u,0xc89ffc20u,0xc85ffc20u,0xf9400020u,0xf8008421u})
        assert(!Decode(op,regs,0x2000,0x1000,vector));
    regs[1]=0x1ff0;assert(!Decode(0xad000820,regs,0,0x1ff0,vector));
    regs[1]=0x1001;assert(!Decode(0xf9000020,regs,0,0x1001,vector));
    regs[1]=0x1000;assert(!Decode(0x3d800020,regs,0,0x1000,[](unsigned,uint64_t*){return false;}));
    regs[2]=1;test(0xf8227820,0x1008,0x1008,8);test(0x3ca27820,0x1010,0x1010,16);
    test(0x3d800420,0x1010,0x1010,16);test(0x3c9f0020,0xff0,0xff0,16);
    constexpr uint64_t page=0x10b9a02000, tex=page+0xc00;
    std::vector<Entry> entries={{tex,4}};
    assert(Classify(entries,page+0x820,32)==Decision::Allow);
    assert(Classify(entries,page+0x850,32)==Decision::Allow);
    assert(Classify(entries,tex,4)==Decision::Conflict);
    assert(Classify(entries,tex-16,32)==Decision::Conflict);
    assert(Classify(entries,page+0xff0,32)==Decision::InvalidRange);
    entries.push_back({page+0xe00,64});assert(Classify(entries,page+0x820,32)==Decision::Allow);
    assert(Classify(entries,page+0xe10,8)==Decision::Conflict);entries.back().watched=false;
    assert(Classify(entries,page+0x820,32)==Decision::Unwatched);entries.pop_back();
    std::mt19937_64 rng(2010841);unsigned accepted=0,rejected=0;
    for(unsigned i=0;i<200000;++i){
        uint64_t addr=page+(rng()%4096),size=1ull<<(rng()%6);
        bool ok=addr+size<=page+4096 && !(addr<tex+4 && tex<addr+size);
        assert((Classify(entries,addr,size)==Decision::Allow)==ok);ok?++accepted:++rejected;
    }
    // Real shared backing: the protected view stays read-only throughout.
    char path[]="/tmp/gow3-page-XXXXXX";int fd=mkstemp(path);unlink(path);assert(fd>=0);assert(ftruncate(fd,4096)==0);
    auto* guest=static_cast<unsigned char*>(mmap(nullptr,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0));
    auto* backing=static_cast<unsigned char*>(mmap(nullptr,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0));
    assert(guest!=MAP_FAILED&&backing!=MAP_FAILED);std::memset(backing,0xa5,4096);assert(mprotect(guest,4096,PROT_READ)==0);
    uint32_t old=0x12345678,new_value=0x87654321;std::memcpy(backing+0xc00,&old,4);
    auto start=std::chrono::steady_clock::now();uint64_t checksum=0;
    for(unsigned i=0;i<1000000;i++){
        uint64_t offset=i&1?0x820:0x850;regs[1]=page+offset;
        auto store=Decode(0xad000820,regs,0,regs[1],vector);assert(store&&Classify(entries,store->address,store->Size())==Decision::Allow);
        std::memcpy(backing+offset,store->data.data(),32);checksum+=guest[offset];
    }
    auto elapsed=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/1000000;
    uint32_t pixel;std::memcpy(&pixel,guest+0xc00,4);assert(pixel==old);
    // A real write to the protected guest view must still fault.
    struct rlimit no_core{0,0};setrlimit(RLIMIT_CORE,&no_core);auto child=fork();assert(child>=0);
    if(!child){*reinterpret_cast<volatile unsigned char*>(guest+0xc00)=0;_exit(0);}
    int status;waitpid(child,&status,0);assert(WIFSIGNALED(status)&&WTERMSIG(status)==SIGSEGV);
    std::memcpy(backing+0xc00,&new_value,4);std::memcpy(&pixel,guest+0xc00,4);assert(pixel==new_value);
    assert(guest[0x820]==100 && guest[0x850]==100);munmap(guest,4096);munmap(backing,4096);close(fd);
    std::printf("PASS: ARM64 opcode cases, 200000 range checks (%u accepted / %u rejected), real page protection and publication\n",accepted,rejected);
    std::printf("Host synthetic: decode + classify + backing write %.2f ns/op; checksum %llu\n",elapsed,(unsigned long long)checksum);
}
