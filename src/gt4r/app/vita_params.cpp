// PlayStation Vita: the process's memory, read by the C library and the loader at start-up, and its clocks (docs/VITA.md). The game runs
// with the extended memory that ATTRIBUTE2=12 in param.sfo gives; what the heap leaves of it goes to the GPU's pools in
// main memory (render/gxm), the parameter buffer and the threads' stacks.

#if defined(__vita__)

extern "C" {
int _newlib_heap_size_user = 272 * 1024 * 1024; // (the GPU's main-memory pool, never used past a few MiB, keeps its 8 MiB least)
unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024; // (the race's frames are deep)
}

#include "base/log.h"

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

#include <atomic>
#include <cstdlib>

namespace {
int clock_results[4] = {};
std::atomic<unsigned> frames{0};
int watchdog_seconds = 0;

// GT4R_WATCHDOG=<seconds>: no frame finished in that long (a hang), the process stops on an undefined instruction, and the
// system's core dump has every thread's stack (docs/VITA.md). Nothing is logged first: the stuck thread may hold the log's lock.
int watchdog(SceSize, void*) {
    unsigned last = frames.load();
    int still = 0;
    for (;;) {
        sceKernelDelayThread(1000 * 1000);
        const unsigned now = frames.load();
        still = now == last ? still + 1 : 0;
        last = now;
        if (still >= watchdog_seconds) __builtin_trap();
    }
    return 0;
}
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

// Each frame: the system told once a second that the game is in use, so the screen stays on and the system awake through a
// replay, a demonstration or a scripted run that no one touches (the screen turned off stops the display's vertical blanks,
// which the frames wait for). The first frame starts the watchdog when GT4R_WATCHDOG asks for it, and sets round toward zero
// on this thread, the one that steps the race (docs/VITA.md): the PS2's rounding, which native floats otherwise lack.
// GT4R_FLOAT_ROUND=nearest keeps the system's rounding to nearest.
void vita_frame() {
    static Uint64 last_tick = 0;
    static bool started = false;
    if (!started) {
        started = true;
        const char* round = SDL_getenv("GT4R_FLOAT_ROUND");
        if (!round || SDL_strcmp(round, "nearest") != 0) {
            unsigned fpscr;
            asm volatile("vmrs %0, fpscr" : "=r"(fpscr));
            fpscr |= 3u << 22; // RMode: toward zero
            asm volatile("vmsr fpscr, %0" : : "r"(fpscr));
        }
        unsigned fpscr;
        asm volatile("vmrs %0, fpscr" : "=r"(fpscr));
        LOG_INFO("Floats: FPSCR 0x%08x on the race's thread", fpscr);
        if (const char* w = SDL_getenv("GT4R_WATCHDOG"); w && std::atoi(w) > 0) {
            watchdog_seconds = std::atoi(w);
            const SceUID t = sceKernelCreateThread("gt4r_watchdog", watchdog, 0x10000100, 0x4000, 0, 0, nullptr);
            if (t >= 0) sceKernelStartThread(t, 0, nullptr);
            LOG_INFO("Watchdog: a core dump after %d s without a frame", watchdog_seconds);
        }
    }
    frames.fetch_add(1, std::memory_order_relaxed);
    const Uint64 now = SDL_GetTicks();
    if (now - last_tick >= 1000) {
        last_tick = now;
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    }
}

} // namespace gt4r

#endif
