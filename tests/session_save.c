#define _GNU_SOURCE
#include "../src/runtime_savedata.c"
#undef _DEFAULT_SOURCE
#include "../src/runtime_time.c"
#include <assert.h>
static const char *test_dir;
const char *runtime_file_user_dir(void){return test_dir;}
static int64_t check(int64_t stamp,int offset,int daylight) {
    __typeof__(&save_utc_to_local) from=(__typeof__(from))runtime_time_resolve("-o5uEDpN+oY#libkernel");
    __typeof__(&save_local_to_utc) to=(__typeof__(to))runtime_time_resolve("0NTHN1NKONI#libkernel");
    assert(from && to);
    int64_t local=0,back=0;
    struct {int32_t dst,guard;} d={0,123456};
    SaveClockInfo z={0};
    assert(!from(stamp,&local,&z,&d.dst));
    assert(local==stamp+offset && z.utc==stamp && z.standard==offset-daylight && z.daylight==daylight);
    assert(d.dst==daylight && d.guard==123456);
    assert(!to(local,daylight>0,&back,&z,&d.dst) && back==stamp && z.utc==stamp && d.guard==123456);
    assert(!from(stamp,NULL,NULL,NULL) && !to(local,-1,NULL,NULL,NULL));
    return local;
}
static void zone(const char *name){assert(!setenv("TZ",name,1));tzset();}
int main(int argc,char **argv) {
    assert(argc==2); test_dir=argv[1];
    zone("UTC"); check(-1,0,0);check(2208988800LL,0,0);
    zone("America/New_York");check(1730611800,-14400,3600);check(1730615400,-18000,0);
    zone("Asia/Kathmandu");check(1800000000,20700,0);
    zone("America/Sao_Paulo");
    int64_t local=check(0x6b31004f,-10800,0);
    assert(save_utc_to_local(INT64_MAX,NULL,NULL,NULL)!=0);
    runtime_savedata_configure("CUSA07408"); assert(!save_initialize(NULL));
    Setup2 setup={.user=1,.size=33554400}; uint64_t previous=0;
    assert(!setup2(&setup,&previous) && !previous);
    unsigned char marker[8]={1,2,3,4,5,6,7,8},copy[8]={0};
    Chunk2 parts[]={{&local,8,0,{0}},{marker,8,33554392,{0}}};
    Transfer2 transfer={.user=1,.data=parts,.count_or_slot=2};
    assert(!set2(&transfer)); Sync2 sync={.user=1}; Event2 event;
    assert(!sync2(&sync) && !event2(NULL,&event) && event.user==1);
    assert(!setup2(&setup,&previous) && previous==setup.size);
    transfer.count_or_slot=0;
    parts[0].buf=copy; assert(!get2(&transfer) && !memcmp(&local,copy,8));
    parts[0].offset=33554392;assert(!get2(&transfer) && !memcmp(marker,copy,8));
    parts[0].offset++;assert(set2(&transfer)==ERR_PARAMETER);
    puts("PASS clock imports, DST fold, guest layout, write, sync, reopen and read");
}
