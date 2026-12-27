#define _GNU_SOURCE
#include "../src/session_channel.inc"
#include <assert.h>
static int value=4,snapshot;
static int change(int load,void *ctx) {
    int *calls=ctx;
    ++*calls;
    if(load) value=snapshot;
    else if (*calls==2) return ENOSPC;
    else { snapshot=value; value=10; }
    return 0;
}
static int erase(void *ctx) { (void)ctx; snapshot=0; return 0; }
int main(void) {
    int calls=0;
    char in[]="GOW.SLOT 1 L\nGOW.SLOT 2 S\nGOW.SLOT 2 D\nGOW.SLOT 3 S\nGOW.SLOT 4 L\nGOW.SLOT 5 D\nGOW.SLOT 6 L\n";
    char *out=NULL;
    size_t size=0;
    int fd[2]; assert(pipe(fd)==0);
    int src=fd[0]; assert(write(fd[1],in,sizeof(in)-1)==sizeof(in)-1); close(fd[1]);
    FILE *dst=open_memstream(&out,&size);
    assert(dst);
    assert(session_channel((SessionChannel){0},src,dst)==ENOTSUP);
    assert(!session_channel((SessionChannel){change,erase,&calls},src,dst));
    fclose(dst); close(src);
    assert(calls==3 && value==4 && !snapshot);
    assert(!strcmp(out,"GOW.SLOT READY\nGOW.SLOT 1 2 0\nGOW.SLOT 2 0 1\nGOW.SLOT 3 28 1\nGOW.SLOT 4 0 1\nGOW.SLOT 5 0 0\nGOW.SLOT 6 2 0\n"));
    free(out);
}
