// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cmath>
#include <cstdint>

namespace Gow2018 {
struct Profile {
    unsigned w, h, ow, oh;
    constexpr bool valid() const {
        return (ow == 1280 && oh == 720 && ((w == 960 && h == 540) || (w == 754 && h == 424) || (w == 854 && h == 480) || (w == 640 && h == 360))) ||
               (ow == 1920 && oh == 1080 && ((w == 1280 && h == 720) || (w == 960 && h == 540)));
    }
    // MRT4 stores current NDC minus projected previous NDC. FSR needs
    // current -> previous in pixels, with Y increasing down the screen.
    constexpr std::array<float,2> scale() const { return {-0.5f*w, 0.5f*h}; }
    // 113c68c5 combines camera reprojection and MRT4. Shader 2b5ba6df
    // adds this displacement directly to normalized texture coordinates.
    constexpr std::array<float,2> uvScale() const { return {float(w),float(h)}; }
    float materialBias() const { return valid() ? std::log2(float(w)/float(ow)) : 0.0f; }
    constexpr unsigned phases() const { return w == 754 ? 23 : w*2 == ow ? 32 : (ow == 1280 && w == 960 ? 14 : 18); }
};

// VideoOut presents an older buffer asynchronously. Sequence the producer
// using its own ordered G-buffer, composite and final display draws.
struct SceneOrder {
    std::uint64_t next{1}, geometry{}, composite{};
    void start() {
        if (composite) { ++next; composite=0; }
        geometry=next;
    }
    void seal() {
        if (composite) geometry=0;
        composite=next;
    }
    std::uint64_t consume() {
        auto result = geometry==next && composite==next ? next : 0;
        geometry=composite=0;
        ++next;
        return result;
    }
};

// Advance at the scene boundary, never from the asynchronous presentation thread.
// Only the ordered 8x8 guest resolve can be fused into the input decoder.
constexpr bool fuse110(Profile p, std::uint64_t serial, std::uint64_t geometry,
                       std::uint64_t composite, std::uint64_t prior, bool ready,
                       unsigned x, unsigned y, unsigned z) {
    return p.valid() && ready && serial && serial==geometry && serial==composite &&
           prior+1==serial && x==(p.w+7)/8 && y==(p.h+7)/8 && z==1;
}

template<class Scheduler>
inline void invalidateCompute110(Scheduler& recorder) {
    if constexpr (requires { recorder.NeedGowCompute({},false); }) {
        recorder.NeedGowCompute({},false);
    }
}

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
