/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
#include <stdlib.h>
#if defined(_WIN32) || defined(__NT__)
__declspec(dllimport) void __stdcall Sleep(unsigned long);
#endif

/* Host process, entered through testmain.c; no core or fake host is needed. */
int main(int argc, char **argv)
{
    volatile int *bad = (volatile int *)0;
    if (argc != 2) return 2;
#if defined(_WIN32) || defined(__NT__)
    /* Give the observer time to sample the process list before the fault. */
    Sleep(200);
#endif
    if (argv[1][0] == 'c') *bad = 1;
    if (argv[1][0] == 'a') abort();
    return 37;
}
