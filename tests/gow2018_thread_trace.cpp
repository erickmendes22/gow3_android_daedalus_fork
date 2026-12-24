#include <cassert>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

#include "gpu/shadps4/core/libraries/videoout/gow3_thread_trace.h"

int main() {
    std::string line = "321 (gow3: worker (draw)) S";
    for (int field = 4; field <= 39; ++field) {
        line += ' ';
        if (field == 14) {
            line += "120";
        } else if (field == 15) {
            line += "30";
        } else if (field == 39) {
            line += "6";
        } else {
            line += '0';
        }
    }

    Libraries::VideoOut::Gow3ThreadTrace::ParsedTaskStat parsed;
    assert(Libraries::VideoOut::Gow3ThreadTrace::ParseTaskStat(line, parsed));
    assert(parsed.name == "gow3: worker (draw)");
    assert(parsed.cpu_ticks == 150);
    assert(parsed.processor == 6);

    setenv("GOW3_THREAD_TRACE", "1", 1);
    auto& sampler = Libraries::VideoOut::Gow3ThreadTrace::Sampler::Instance();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    sampler.Report();
}
