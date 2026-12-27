#pragma once
#include <pthread.h>
#include <errno.h>
#include <stdint.h>
typedef struct SlotTxn SlotTxn;
int slot_lock(SlotTxn*,pthread_mutex_t*);
int slot_region(SlotTxn*,void*,size_t,int);
int slot_cursor(SlotTxn*,int);
#define SLOT_TRY(expr) do { int slot_rc=(expr); if(slot_rc) return slot_rc; } while(0)
#define HOLD(m) SLOT_TRY(slot_lock(tx,&(m)))
#define SAME(x) SLOT_TRY(slot_region(tx,&(x),sizeof(x),1))
#define COPY(x) SLOT_TRY(slot_region(tx,&(x),sizeof(x),0))
