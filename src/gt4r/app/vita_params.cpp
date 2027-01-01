// PlayStation Vita: the process's memory, read by the C library and the loader at start-up, and its clocks (docs/VITA.md). The game runs
// with the extended memory that ATTRIBUTE2=12 in param.sfo gives; what the heap leaves of it goes to the GPU's pools in
// main memory (render/gxm), the parameter buffer and the threads' stacks.

#if defined(__vita__)

extern "C" {
int _newlib_heap_size_user = 256 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024; // (the race's frames are deep)
}

#include "base/log.h"

#include <psp2/power.h>

namespace {
int clock_results[4] = {};
}

// The clocks at their highest before anything runs: an application starts at 333 MHz (the CPU) and lower bus and GPU clocks.
__attribute__((constructor)) static void vita_clocks() {
    clock_results[0] = scePowerSetArmClockFrequency(444);
    clock_results[1] = scePowerSetBusClockFrequency(222);
    clock_results[2] = scePowerSetGpuClockFrequency(222);
    clock_results[3] = scePowerSetGpuXbarClockFrequency(166);
}

namespace gt4r {

// The clocks as the system has them (and what setting them returned), and the battery: once the log is open.
void vita_log_clocks() {
    LOG_INFO("Clocks: CPU %d MHz, bus %d, GPU %d, GPU crossbar %d (set results %d %d %d %d); battery %d %%, %.1f C, %s",
             scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(),
             scePowerGetGpuXbarClockFrequency(), clock_results[0], clock_results[1], clock_results[2], clock_results[3],
             scePowerGetBatteryLifePercent(), scePowerGetBatteryTemp() / 100.0, scePowerIsBatteryCharging() ? "charging" : "not charging");
}

} // namespace gt4r

#endif
