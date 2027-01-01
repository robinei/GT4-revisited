#pragma once

// The frame's phases, their means over ten seconds in one log line ("Frames: ..."): where a device's frame time goes
// without the slow-frame warning's 250 ms threshold. On by default on the Vita, elsewhere with GT4R_FRAME_LOG=1.

#include "base/bytes.h"
#include "base/hitch.h"
#include "base/log.h"

#include <SDL3/SDL.h>

#include <algorithm>

namespace gt4r {

using gt3r::u64;

struct FrameLog {
    // The frame's marks, in ns, in the order the loop reaches them.
    struct Marks {
        u64 start = 0, input = 0, touch = 0, input_update = 0, input_updated = 0, update = 0, layout = 0, render = 0, present = 0, end = 0;
    };

    static bool wanted() {
#if defined(__vita__)
        return true;
#else
        return SDL_getenv("GT4R_FRAME_LOG") != nullptr;
#endif
    }

    void frame(const Marks& m, const gt3r::hitch::Work& w) {
        if (!on) return;
        const auto ms = [](u64 a, u64 b) { return b > a ? double(b - a) / 1e6 : 0.0; };
        if (!since) since = m.start;
        if (last_start) { // the pacing: start to start, in 60 Hz frames' worth (60 fps, 30, 20, slower)
            const double gap = ms(last_start, m.start);
            ++gaps[gap <= 17.5 ? 0 : gap <= 34.2 ? 1 : gap <= 50.8 ? 2 : 3];
            worst_gap = std::max(worst_gap, gap);
        }
        last_start = m.start;
        ++frames;
        worst = std::max(worst, ms(m.start, m.end));
        before_input += ms(m.start, m.input), touch += ms(m.input, m.touch), pads += ms(m.touch, m.input_update);
        input_update += ms(m.input_update, m.input_updated), menu += ms(m.input_updated, m.update);
        update += ms(m.update, m.layout), layout += ms(m.layout, m.render), render += ms(m.render, m.present);
        present += ms(m.present, m.end);
        steps += w.steps_ms, feedback += w.feedback_ms, sound += w.sound_ms, setup += w.setup_ms, draw += w.draw_ms;
        env += w.env_ms, clip += w.clip_ms, mirror += w.mirror_ms;
        const double span = ms(since, m.end);
        if (span < 10000) return;
        const double n = frames;
        LOG_INFO("Frames: %d in %.1f s (%.1f fps), worst %.1f ms; means ms: before input %.2f, input %.2f (touch %.2f, pads %.2f, "
                 "input update %.2f, menu %.2f), update %.2f (race steps %.2f, feedback %.2f, sound %.2f), layout %.2f, render %.2f "
                 "(scene setup %.2f with the env cube's %.2f, draw %.2f with the guard band search's %.2f, mirror %.2f, the rest %.2f), present %.2f; frame to frame: up to 16.7 ms %d, 33.3 %d, 50 %d, "
                 "longer %d (the longest %.1f)",
                 frames, span / 1000, 1000 * n / span, worst, before_input / n, (touch + pads + input_update + menu) / n, touch / n,
                 pads / n, input_update / n, menu / n, update / n, steps / n, feedback / n, sound / n, layout / n, render / n,
                 setup / n, env / n, draw / n, clip / n, mirror / n, std::max(0.0, render - setup - draw - mirror) / n, present / n, gaps[0], gaps[1], gaps[2], gaps[3],
                 worst_gap);
        const u64 keep = last_start;
        *this = FrameLog{};
        on = true, last_start = keep;
    }

    bool on = wanted();
    u64 since = 0, last_start = 0;
    int gaps[4] = {};
    double worst_gap = 0;
    int frames = 0;
    double worst = 0, before_input = 0, touch = 0, pads = 0, input_update = 0, menu = 0, update = 0, layout = 0, render = 0, present = 0;
    double steps = 0, feedback = 0, sound = 0, setup = 0, draw = 0, env = 0, clip = 0, mirror = 0;
};

} // namespace gt4r
