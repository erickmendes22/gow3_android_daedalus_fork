// SPDX-License-Identifier: GPL-2.0-or-later
// Deliberately independent of the renderer, multimedia and guest CPU runtime.
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>
#include "ub2_aot_host.h"

int main(int argc, char** argv) {
    if (argc != 2 || strcmp(argv[1], "--aot-host-check")) return 8;
#if !defined(__aarch64__)
    fputs("AOT: host check executable is not AArch64\n", stderr);
    return 8;
#else
    errno = 0;
    const unsigned long caps = getauxval(AT_HWCAP);
    if (!caps && errno != 0) {
        perror("AOT: getauxval(AT_HWCAP)");
        return 8;
    }
    const unsigned long missing = ub2_aot_missing(caps);
    fprintf(stderr, "UB2_AOT_HOST profile=armv8.2 hwcap=%#lx missing=%#lx supported=%d\n",
            caps, missing, missing == 0);
    return missing ? 6 : 0;
#endif
}
