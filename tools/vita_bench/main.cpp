// PlayStation Vita: the race step's cost on the device (docs/VITA.md, stage 0).
//
// Runs gt4tool's state-hash race (six computer-driven cars at Tsukuba) headless and times every step. An exact build
// (GT3R_EE_NATIVE off) runs it once; a native build runs it twice, rounding to nearest and then toward zero (the VFP's
// FPSCR, set on this thread, which the race runs on). The disc is the first .iso or .chd in ux0:data/gt4r/; the results go on the screen
// and into ux0:data/gt4r/bench-<variant>.txt. The final state hash of an exact run should equal gt4tool's on a computer.

#include "gt4r/disc/disc.h"
#include "gt4r/race/simulation.h"
#include "gt4r/sim/ai/run.h"
#include "gt4r/sim/session.h"

#include <SDL3/SDL.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>

#include <algorithm>
#include <bit>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

// The newlib heap, and the main thread's stack (the step's frames are deep): ATTRIBUTE2=12 in param.sfo gives the app the
// extended memory these need.
extern "C" {
int _newlib_heap_size_user = 300 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024;
}

namespace {

using namespace gt4r;

#if GT3R_EE_NATIVE
constexpr bool kNative = true;
#else
constexpr bool kNative = false;
#endif
constexpr double kSeconds = 60.0;
const std::vector<std::string> kCars = {"_1100_standard_type11_49", "z_act_70", "n360_67", "midget2_d_type_98", "s500_63", "ka_01"};

struct Fnv {
    u64 h = 0xcbf29ce484222325ull;
    void byte(u8 b) { h = (h ^ b) * 0x100000001b3ull; }
    void word(u32 w) {
        for (int i = 0; i < 4; ++i) byte(u8(w >> (8 * i)));
    }
    void f(float v) { word(std::bit_cast<u32>(v)); }
    void v3(const course::Vec3& v) { f(v.x), f(v.y), f(v.z); }
};

// gt4tool's per-car state hash (tools/gt4tool/cmd_platform.cpp), so the two can be compared.
u64 state_hash(const race::CarState& c) {
    Fnv h;
    h.v3(c.position), h.v3(c.right), h.v3(c.up), h.v3(c.forward), h.v3(c.velocity);
    h.f(c.speed), h.f(c.engine_rpm), h.word(u32(c.gear)), h.f(c.course_v), h.word(u32(c.lap));
    for (const race::WheelState& w : c.wheels) h.v3(w.center), h.f(w.spin), h.f(w.travel);
    return h.h;
}

u32 fpscr() {
    u32 v;
    asm volatile("vmrs %0, fpscr" : "=r"(v));
    return v;
}
void set_fpscr(u32 v) { asm volatile("vmsr fpscr, %0" : : "r"(v)); }
constexpr u32 kRoundMask = 3u << 22, kRoundZero = 3u << 22; // FPSCR.RMode

struct Screen {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    std::vector<std::string> lines;

    void show(const std::string& status = {}) {
        if (!renderer) return;
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
        SDL_SetRenderScale(renderer, 2, 2);
        float y = 4;
        for (const std::string& l : lines) SDL_RenderDebugText(renderer, 4, y, l.c_str()), y += 10;
        if (!status.empty()) SDL_RenderDebugText(renderer, 4, y + 6, status.c_str());
        SDL_SetRenderScale(renderer, 1, 1);
        SDL_RenderPresent(renderer);
        SDL_PumpEvents();
    }
    void add(const std::string& l) {
        lines.push_back(l);
        SDL_Log("%s", l.c_str());
        show();
    }
};

std::string format(const char* f, auto... a) {
    char b[256];
    std::snprintf(b, sizeof b, f, a...);
    return b;
}

std::string find_disc() {
    for (const char* pattern : {"*.iso", "*.ISO", "*.chd", "*.CHD"}) {
        int n = 0;
        char** found = SDL_GlobDirectory("ux0:data/gt4r", pattern, 0, &n);
        std::string path = found && n > 0 ? std::string("ux0:data/gt4r/") + found[0] : "";
        SDL_free(found);
        if (!path.empty()) return path;
    }
    return {};
}

void run(Screen& screen, Disc& disc, const char* variant, u32 round) {
    set_fpscr((fpscr() & ~kRoundMask) | round);
    screen.add(format("%s: FPSCR %08x", variant, unsigned(fpscr())));
    std::vector<u64> steps; // ns
    steps.reserve(size_t(kSeconds * 60) + 8);
    u64 last_hash = 0;
    u64 resume = 0; // when the step after the callback began (the callback's own time is left out)
    const u64 start = SDL_GetTicksNS();
    u64 first_step = 0;
    const sim::ai::FieldRun result = sim::ai::run_field(disc, "tsukuba", kCars, 99, {}, kSeconds, [&](const sim::Session& s, const sim::ai::Field&) {
        const u64 now = SDL_GetTicksNS();
        if (resume) steps.push_back(now - resume);
        else first_step = now;
        Fnv all;
        for (const race::CarState& c : s.cars()) {
            const u64 h = state_hash(c);
            for (int i = 0; i < 8; ++i) all.byte(u8(h >> (8 * i)));
        }
        last_hash = all.h;
        if (steps.size() % 120 == 0) screen.show(format("%s: %.0f s of %.0f", variant, s.time(), kSeconds));
        resume = SDL_GetTicksNS();
    });
    if (steps.empty()) {
        screen.add(format("%s: no steps", variant));
        return;
    }
    std::vector<u64> sorted = steps;
    std::sort(sorted.begin(), sorted.end());
    double sum = 0;
    for (u64 t : steps) sum += double(t);
    const auto ms = [](double ns) { return ns / 1e6; };
    const double mean = sum / double(steps.size());
    const std::string summary = format("%s: %zu steps, mean %.3f ms, median %.3f, 99%% %.3f, max %.3f; setup %.2f s",
                                       variant, steps.size(), ms(mean), ms(double(sorted[sorted.size() / 2])),
                                       ms(double(sorted[sorted.size() * 99 / 100])), ms(double(sorted.back())),
                                       double(first_step - start) / 1e9);
    screen.add(summary);
    screen.add(format("  end %.2f s  hash %016llx", result.seconds, static_cast<unsigned long long>(last_hash)));
    std::string laps;
    for (const sim::ai::CarRun& r : result.cars) {
        laps += format("  %-26s", r.car.c_str());
        for (double l : r.laps) laps += format(" %.4f", l);
        laps += "\n";
    }
    if (FILE* f = std::fopen(format("ux0:data/gt4r/bench-%s.txt", variant).c_str(), "w")) {
        std::fprintf(f, "%s\nend %.2f s  %016llx\n%s", summary.c_str(), result.seconds, static_cast<unsigned long long>(last_hash), laps.c_str());
        std::fprintf(f, "steps (us):");
        for (u64 t : steps) std::fprintf(f, " %llu", static_cast<unsigned long long>(t / 1000));
        std::fprintf(f, "\n");
        std::fclose(f);
    }
}

} // namespace

int main(int, char**) {
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    Screen screen;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        screen.window = SDL_CreateWindow("GT4R bench", 960, 544, 0);
        if (screen.window) screen.renderer = SDL_CreateRenderer(screen.window, nullptr);
    }
    screen.add(format("GT4 Revisited race step benchmark (%s)", kNative ? "native floats" : "exact floats"));
    screen.add(format("ARM %d MHz, bus %d MHz", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency()));
    const std::string path = find_disc();
    if (path.empty()) {
        screen.add("No .iso or .chd in ux0:data/gt4r/");
    } else {
        screen.add("Disc: " + path);
        try {
            const std::unique_ptr<Disc> disc = Disc::open(path);
            if (!disc) {
                screen.add("Could not open the disc");
            } else {
#if GT3R_EE_NATIVE
                run(screen, *disc, "native-nearest", 0);
                run(screen, *disc, "native-zero", kRoundZero);
#else
                run(screen, *disc, "exact", fpscr() & kRoundMask);
#endif
            }
        } catch (const std::exception& e) {
            screen.add(std::string("Error: ") + e.what());
        }
    }
    screen.add("Done. Press any button to exit.");
    for (SDL_Gamepad* pad = nullptr;;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pad) pad = SDL_OpenGamepad(e.gdevice.which);
            if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_QUIT) {
                SDL_Quit();
                sceKernelExitProcess(0);
                return 0;
            }
        }
        screen.show();
        SDL_Delay(50);
    }
}
