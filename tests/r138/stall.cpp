// Host-only queue replay. Feed driver durations in microseconds via stdin.
// Overlap is a scheduling model, not a Vulkan or frame time measurement.
#include "gow138_ram.h"
#include "gow137_queue.h"
#include <cassert>
#include <iostream>
#include <atomic>

int main() {
    using namespace std::chrono;
    const auto profile = Gow138Ram::selected();
    const unsigned workers = profile.live_workers(8,false);
    assert(profile.live_workers(8,true)==2 && profile.live_workers(6,false)==2);
    assert(profile.startup_blocks(3071,32)==8);
    assert(profile.startup_blocks(4096,8)==8);
    assert(profile.startup_blocks(4096,10)<=10);
    const unsigned expected = profile.keep_mib==128 ? 2 : profile.keep_mib==256 ? 3 : 4;
    assert(workers==expected);
    assert(profile.startup_blocks(4096,32)==expected*4);
    std::vector<unsigned> times;
    for (unsigned us; std::cin>>us;) times.push_back(us);
    if (times.empty()) times.assign(128,12000);
    Gow137::Queue queue(workers);
    std::vector<std::shared_future<void>> tickets;
    std::vector<std::atomic<unsigned>> done(times.size());
    auto start=steady_clock::now();
    auto bind=[&](size_t i) {
        tickets[i].get();
        assert(done[i].load()==1);
    };
    for (size_t i=0;i<times.size();++i) {
        tickets.push_back(queue.Submit([&,i] {
            std::this_thread::sleep_for(microseconds(times[i]/10));
            ++done[i];
        }));
        if (i>=3) bind(i-3); // consume in order, at most four pending
    }
    for(size_t i=times.size()>3 ? times.size()-3 : 0;i<times.size();++i) bind(i);
    queue.Drain();
    for(auto& n:done) assert(n.load()==1);
    std::cout<<workers<<" workers, "<<times.size()<<" tasks, scaled replay ms "
             <<duration<double,std::milli>(steady_clock::now()-start).count()<<'\n';
}
