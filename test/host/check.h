#pragma once
#include <cstdio>
#include <cstdlib>
extern int checks;
#define CHECK(x)                                                       \
    do {                                                               \
        checks++;                                                      \
        if (!(x)) {                                                    \
            fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1);                                                   \
        }                                                              \
    } while (0)
