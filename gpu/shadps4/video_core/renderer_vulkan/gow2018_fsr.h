// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>

namespace Gow2018 {
struct Profile {
    unsigned w, h, ow, oh;
    constexpr bool valid() const {
        return (ow == 1280 && oh == 720 && ((w == 960 && h == 540) || (w == 854 && h == 480) || (w == 640 && h == 360))) ||
               (ow == 1920 && oh == 1080 && ((w == 1280 && h == 720) || (w == 960 && h == 540)));
    }
    // MRT4 stores current NDC minus projected previous NDC. FSR needs
    // current -> previous in pixels, with Y increasing down the screen.
    constexpr std::array<float,2> scale() const { return {-0.5f*w, 0.5f*h}; }
    constexpr unsigned phases() const { return w*2 == ow ? 32 : (ow == 1280 && w == 960 ? 14 : 18); }
};

// Advance at the scene boundary, never from the asynchronous presentation thread.
struct History {
    unsigned phase{};
    bool ready{};
    std::uint64_t last{};
    bool restart(std::uint64_t flip, float dt) const {
        return !ready || flip != last+1 || !(dt>0 && dt<150);
    }
    bool inputs(bool color, bool depth, bool motion, bool alias, std::uint64_t source,
                std::uint64_t display) {
        if (!color || !depth || !motion || alias || source != display) {
            drop();
            return false;
        }
        return true;
    }
    template<class Validate, class Record>
    bool dispatch(Validate validate, Record record) {
        if (!validate() || !record()) {
            drop();
            return false;
        }
        return true;
    }
    void accept(std::uint64_t flip, Profile p) {
        last=flip;
        ready=true;
        phase=(phase+1)%p.phases();
    }
    void drop() { ready=false; phase=0; }
};
}
