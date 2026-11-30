/* Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng. */
/* Compile the suite with main=RdcuTestMain and link this entry point.
 * Keeping Windows and CRT headers here avoids polluting the core's fakes.
 */
#undef main
#include "nopopup.h"

#ifdef RDCU_TEST_MAIN_ARGS
extern int RdcuTestMain(int argc, char **argv);

int main(int argc, char **argv)
{
    RdcuTestNoPopup();
    return RdcuTestMain(argc, argv);
}
#else
extern int RdcuTestMain(void);

int main(void)
{
    RdcuTestNoPopup();
    return RdcuTestMain();
}
#endif
