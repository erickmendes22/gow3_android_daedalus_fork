// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Linux AArch64 AT_HWCAP bit assignments. Conservative gate for the shipped
// compiler's --host armv8.2 profile: FP, ASIMD, CRC, LSE, FP16 and RDM.
// GPU model and 64-bit Android alone do not establish these capabilities.
#define UB2_AOT_REQUIRED ((1UL<<0)|(1UL<<1)|(1UL<<7)|(1UL<<8)|(1UL<<9)|(1UL<<10)|(1UL<<12))
static inline unsigned long ub2_aot_missing(unsigned long hwcap) {
    return UB2_AOT_REQUIRED & ~hwcap;
}
