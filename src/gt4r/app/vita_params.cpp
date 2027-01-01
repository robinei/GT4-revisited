// PlayStation Vita: the process's memory, read by the C library and the loader at start-up, and its clocks (docs/VITA.md). The game runs
// with the extended memory that ATTRIBUTE2=12 in param.sfo gives; what the heap leaves of it goes to the GPU's pools in
// main memory (render/gxm), the parameter buffer and the threads' stacks.

#if defined(__vita__)

extern "C" {
int _newlib_heap_size_user = 256 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024; // (the race's frames are deep)
}

#include <psp2/power.h>

// The clocks at their highest before anything runs: an application starts at 333 MHz (the CPU) and lower bus and GPU clocks.
__attribute__((constructor)) static void vita_clocks() {
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
}

#endif
