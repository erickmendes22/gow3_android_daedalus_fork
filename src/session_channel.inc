/* One private stdin pipe per launch. No requests from shared storage.
 * 'ready' advertises support only after all device providers are bound. */
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef struct {
    int (*change)(int load,void *ctx);
    int (*erase)(void *ctx);
    void *ctx;
} SessionChannel;

static int session_channel(SessionChannel c,int input,FILE *output) {
    if (!c.change || !c.erase) return ENOTSUP;
    if (fprintf(output,"GOW.SLOT READY\n")<0 || fflush(output)) return EIO;
    unsigned long long last=0;
    int saved=0;
    char line[96];
    size_t length=0;
    for (;;) {
        char byte;
        ssize_t n=read(input,&byte,1);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return n<0?errno:0;
        if (length<sizeof(line)-1) line[length++]=byte;
        if (byte!='\n') continue;
        int valid=length && line[length-1]=='\n';
        line[length]=0;
        length=0;
        if (!valid) continue;
        unsigned long long id;
        char op,tail;
        if(sscanf(line,"GOW.SLOT %llu %c%c",&id,&op,&tail)!=3 || tail!='\n' || !id || id<=last)
            continue;
        last=id;
        int rc=EINVAL;
        if (op=='S') {
            rc=c.change(0,c.ctx);
            if (!rc) saved=1;
        } else if(op=='L') {
            rc=saved?c.change(1,c.ctx):ENOENT;
        } else if(op=='D') {
            rc=saved?c.erase(c.ctx):ENOENT;
            if (!rc) saved=0;
        }
        if(fprintf(output,"GOW.SLOT %llu %d %d\n",id,rc,saved)<0 || fflush(output)) return EIO;
    }
}
