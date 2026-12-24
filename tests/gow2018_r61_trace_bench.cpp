// Synthetic estimate for R61 per-draw diagnostic counter overhead.
// The R70 log records 12,877,824 draws in this sample interval.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
struct Counters { uint64_t calls{}, bytes{}, omitted{}, partial{}, checkpoints{}; };
static volatile uint64_t sink=0;
#if defined(__GNUC__)
__attribute__((noinline))
#endif
double Run(uint64_t draws,bool trace) {
    Counters c; uint64_t checksum=0;
    const auto start=std::chrono::steady_clock::now();
    for(uint64_t i=0;i<draws;++i) {
        if(trace) {
            ++c.calls; c.bytes+=128; c.omitted+=48; c.partial+=1;
            if((c.calls&32767)==0) ++c.checkpoints;
        }
        checksum+=i&63;
    }
    sink=sink+checksum+c.calls+c.bytes+c.omitted+c.partial+c.checkpoints;
    return std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-start).count();
}
int main() {
    constexpr uint64_t draws=12877824;
    std::array<double,7> on{},off{};
    for(unsigned i=0;i<on.size();++i) { on[i]=Run(draws,true); off[i]=Run(draws,false); }
    std::sort(on.begin(),on.end()); std::sort(off.begin(),off.end());
    const double saved=on[3]-off[3];
    std::printf("R61 synthetic telemetry draws=%llu trace=%.3fms quiet=%.3fms saved=%.3fms\n",
        static_cast<unsigned long long>(draws),on[3],off[3],saved);
    return saved>1.0?0:1;
}
