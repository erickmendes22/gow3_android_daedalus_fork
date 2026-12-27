#pragma once
typedef struct {
    void *state;
    int (*stage)(void *, int);
    void (*commit)(void *, int);
    void (*cancel)(void *, int);
    void (*clear)(void *);
} SessionPart;
