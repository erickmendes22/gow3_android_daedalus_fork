/* Kernel epoch values and guest ABI remain 64-bit even for dates past 2038.
 * The civil timestamp is expressed as if the local calendar were UTC. */
#include <time.h>
#include <errno.h>
typedef struct { int64_t utc; int32_t standard, daylight; } SaveClockInfo;
_Static_assert(sizeof(SaveClockInfo)==16,"guest timestamp layout");
#define CLOCK_INVALID ((int32_t)0x80020016u)
static int save_clock_fields(int64_t utc,SaveClockInfo *out) {
    time_t when=(time_t)utc;
    if((int64_t)when!=utc) return -1;
#ifdef _WIN32
    struct tm wall;
    if(localtime_s(&wall,&when)) return -1;
    int32_t total=(int32_t)compat_utc_offset(when);
#else
    struct tm wall;
    if(!localtime_r(&when,&wall)) return -1;
    int32_t total=(int32_t)wall.tm_gmtoff;
#endif
    int32_t adjust=0;
    if(wall.tm_isdst>0) {
        struct tm standard=wall;
        standard.tm_isdst=0;
        errno=0;
        time_t alt=mktime(&standard);
        if(alt==(time_t)-1 && errno) return -1;
        adjust=(int32_t)difftime(alt,when);
    }
    *out=(SaveClockInfo){utc,total-adjust,adjust};
    return 0;
}
static ABI int32_t save_utc_to_local(int64_t utc,int64_t *local,SaveClockInfo *info,int32_t *dst) {
    SaveClockInfo z;
    int64_t result;
    if(save_clock_fields(utc,&z) ||
       __builtin_add_overflow(utc,(int64_t)z.standard+z.daylight,&result)) return CLOCK_INVALID;
    if(local) *local=result;
    if(info) *info=z;
    if(dst) *dst=z.daylight;
    return 0;
}
static ABI int32_t save_local_to_utc(int64_t local,int32_t hint,int64_t *utc,SaveClockInfo *info,int32_t *dst) {
    time_t raw=(time_t)local;
    struct tm wall;
    if((int64_t)raw!=local) return CLOCK_INVALID;
#ifdef _WIN32
    if(gmtime_s(&wall,&raw)) return CLOCK_INVALID;
#else
    if(!gmtime_r(&raw,&wall)) return CLOCK_INVALID;
#endif
    time_t result;
    // A hint selects between repeated times only. Ignore a stale hint
    // when a normal date has just one valid interpretation.
    for(int pass=0;;pass++) {
        struct tm candidate=wall;
        candidate.tm_isdst=pass || hint<0 ? -1 : hint>0;
        errno=0;
        result=mktime(&candidate);
        if(result==(time_t)-1 && errno) return CLOCK_INVALID;
        if(pass || hint<0 || (candidate.tm_year==wall.tm_year && candidate.tm_yday==wall.tm_yday &&
           candidate.tm_hour==wall.tm_hour && candidate.tm_min==wall.tm_min && candidate.tm_sec==wall.tm_sec)) break;
    }
    SaveClockInfo z;
    if(save_clock_fields((int64_t)result,&z)) return CLOCK_INVALID;
    if(utc) *utc=z.utc;
    if(info) *info=z;
    if(dst) *dst=z.daylight;
    return 0;
}
