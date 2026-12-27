#pragma once
#include <stdint.h>
#ifdef __ANDROID__
extern void guest_session_wait(uintptr_t,uintptr_t,uintptr_t,uintptr_t);
#define SLOT_WAIT(a,b,c,d) guest_session_wait((uintptr_t)(a),(uintptr_t)(b),(uintptr_t)(c),(uintptr_t)(d))
#define SLOT_WAKE() guest_session_wait(0,0,0,0)
#else
#define SLOT_WAIT(a,b,c,d) ((void)0)
#define SLOT_WAKE() ((void)0)
#endif
