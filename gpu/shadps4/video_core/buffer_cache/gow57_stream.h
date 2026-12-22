// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
namespace Gow57 {
// Under the same region lock as the CPU dirty mask. Never span regions.
// Only look one window ahead after two consecutive forward transitions.
struct Stream {
    uint16_t prev=0xffff;
    uint8_t run=0, phase=0;
    unsigned length(unsigned page,unsigned pages,unsigned limit) {
        const unsigned first=page&~63u;
        if (!pages || pages!=64 || first%pages || first>limit || limit-first<pages) {
            prev=0xffff;run=0;return pages;
        }
        if (first!=prev) {
            const unsigned part=page-first;
            run=first==unsigned(prev)+pages && part<=phase+2 && phase<=part+2 ? (run<2 ? run+1 : 2) : 0;
            prev=uint16_t(first); phase=uint8_t(part);
        }
        if(run==2 && limit-first>=2*pages){
            prev=uint16_t(first+pages);
            return 2*pages;
        }
        return pages;
    }
};
}
