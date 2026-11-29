// SPDX-License-Identifier: GPL-2.0-or-later
#include "ub2_aot_host.h"
#include <assert.h>
int main(void) {
    assert(ub2_aot_missing(0x119fffUL)==0); // Adreno 640 log: CPU HWCAP
    assert(ub2_aot_missing(UB2_AOT_REQUIRED)==0);
    assert(ub2_aot_missing(0)==UB2_AOT_REQUIRED);
    for (unsigned i=0;i<16;++i) {
        const unsigned long bit=1UL<<i;
        assert(ub2_aot_missing(UB2_AOT_REQUIRED & ~bit)==(UB2_AOT_REQUIRED & bit));
    }
    return 0;
}
