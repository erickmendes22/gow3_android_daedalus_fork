// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>

namespace Vulkan {
// Called in submission order by the scheduler's priority worker. Keep all
// source grids even when the heuristic mistakes camera motion for a flash.
struct GowFlashScan {
    using U64 = unsigned long long;
    static constexpr unsigned Width = 96, Height = 54;
    struct Pixel { unsigned char r, g, b; };
    using Frame = std::array<Pixel, Width * Height>;
    Frame older{}, previous{};
    U64 last{};
    unsigned consecutive{}, lastGrid{};
    bool header{};

    void Push(const char* path, U64 flip, unsigned grid, const unsigned char* data,
              bool packed10, bool swapRB) {
        if (flip != last + 1) consecutive = 0;
        unsigned bright = 0, yellow = 0, white = 0, dark = 0;
        unsigned left = Width, top = Height, right = 0, bottom = 0;
        for (unsigned i = 0; i < previous.size(); ++i) {
            const auto* p = data + i * 4;
            Pixel c{p[0], p[1], p[2]};
            if (packed10) {
                c.r = (p[0] >> 2) | (p[1] << 6);
                c.g = (p[1] >> 4) | (p[2] << 4);
                c.b = (p[2] >> 6) | (p[3] << 2);
            }
            if (swapRB) std::swap(c.r, c.b);
            const Pixel a = older[i], b = previous[i];
            older[i] = b;
            previous[i] = c;
            if (consecutive < 2) continue;
            const auto luma = [](Pixel v) { return (v.r * 3 + v.g * 6 + v.b) / 10; };
            const int d1 = luma(b) - luma(a), d2 = luma(b) - luma(c);
            if (d1 < -48 && d2 < -48) ++dark;
            if (d1 <= 48 || d2 <= 48) continue;
            ++bright;
            if (b.r > 160 && b.g > 135 && b.b + 40 < std::min(b.r,b.g)) ++yellow;
            if (std::min({b.r,b.g,b.b}) >= 190) ++white;
            left = std::min(left, i % Width);
            right = std::max(right, i % Width);
            top = std::min(top, i / Width);
            bottom = std::max(bottom, i / Width);
        }
        if (consecutive >= 2) {
            if (auto* out = std::fopen(path, header ? "a" : "w")) {
                if (!header) std::fputs("flip,grid,bright,yellow,white,dark,left,top,right,bottom\n",out);
                header = true;
                std::fprintf(out,"%llu,%u,%u,%u,%u,%u,%d,%d,%d,%d\n",last,lastGrid,
                    bright,yellow,white,dark,bright ? int(left) : -1,bright ? int(top) : -1,
                    bright ? int(right) : -1,bright ? int(bottom) : -1);
                std::fclose(out);
            }
        }
        ++consecutive;
        last = flip;
        lastGrid = grid;
    }
};
} // namespace Vulkan
