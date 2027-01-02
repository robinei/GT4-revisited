# PlayStation Vita port: plan

A port of GT4 Revisited to the PS Vita, built with [vitasdk](https://vitasdk.org/). The plan replaces SDL_GPU with a
renderer written for libgxm, with steady 60 fps and no hitches as its goal. This page is the working plan: what has been
measured, what has been decided, the stages, and the open questions. Update it as the work goes on.

## The target

| | PS Vita | Consequence |
|---|---|---|
| CPU | 4 × Cortex-A9; apps get 3 (`SCE_KERNEL_CPU_MASK_USER_0..2`); 333 MHz by default, 444 MHz with `scePowerSetArmClockFrequency` | The race step and the scene build each need a core of their own |
| GPU | SGX543MP4+, tile-based, up to 222 MHz; 960 × 544 screen; 4x MSAA | Few, large draws. No compute shaders, no ray tracing |
| Memory | About 330 MB of heap in extended mode (`ATTRIBUTE2=12`), 112 MiB CDRAM, 26 MiB physically contiguous | The desktop game holds about 510 MiB of RAM in a race (below) |
| Textures | P4/P8 paletted, UBC1–5 (DXT), PVRTC, U8U8U8U8; linear, swizzled or tiled | Keep the PS2's paletted textures paletted |
| Shaders | Cg compiled to GXP | Offline with `psp2cgc`; the outputs are committed |

## Measured (2026-12-31, US 1.01, x86-64 desktop)

- **Memory:** a six-car Nürburgring race held about 510 MiB of game RAM after loading, and the GPU about 175 MiB more
  than at start-up (Vulkan, 4x MSAA, `--stats` and the log's memory lines).
- **Race step:** six AI cars at Tsukuba (`gt4tool state-hash`) took 0.24 ms a step with exact `ee::F`.
  - Scaling by the engine's GT3 figures (docs/dev/PHYSICS.md "Performance": 0.04 ms on an M-series Mac, 0.45 ms on a
    Cortex-A55) gives an estimate of 8–14 ms a step on a 444 MHz A9, against a 16.7 ms frame. To be measured on the device.
- **Native floats** (`GT3R_EE_NATIVE`, engine docs/dev/PHYSICS.md "Native floats"): the same race stepped about 2.8 times
  faster.
  - That points to roughly 3–5 ms a step on the Vita.
  - Lap times stayed alike: within 0.17 s on the first lap with round toward zero, within 1.2 s rounding to nearest.

## Decisions

- **Renderer:** a renderer written for libgxm. It owns GXM and the display, and draws both 3D and 2D. SDL's Vita 2D
  renderer cannot share GXM with it.
- **No abstraction that caps performance (2027-01-01).** The 3D is native GXM with the Vita's own data: paletted or
  compressed textures, compact vertices, static buffers written once into GPU memory, no staging copies and no CPU copies
  of GPU data. SDL_GPU is not emulated on GXM, though `gpu_gles.cpp` shows it could be done: its model of command
  buffers, transfer buffers, pipelines and std140 blocks would fix the renderer's memory use and costs at the desktop's.
  - The 2D takes SDL_Renderer's calls (`platform/vita_sdl_render.cpp`) only because they are a thin surface over a GXM
    batcher (`render/gxm/renderer2d.*`): no copies, clipping on the CPU, one draw per run of a texture and blend. A
    screen that needs more (the HUD in a race) can draw with GXM directly.
  - What was learned for the 3D shaders: psp2cgc takes uniform blocks as `uniform Struct s : BUFFER[n]` and lays them
    out as std140 does, except arrays of anything narrower than `float4`, which it packs tightly; samplers bind by
    `TEXUNIT`.
- **Shaders:** Cg compiled offline with `psp2cgc` (under wine). Only the compiled `.gxp` files go in the repository.
  Nothing is compiled at run time, so nothing stutters the way the desktop's first-use pipelines do.
- **Physics:** native floats, with round toward zero set on the thread that steps the race. The Vita's VFP sets that per
  thread in FPSCR, with flush-to-zero.
  - The cost: no online races with other builds, and no shared replays with exact builds or the disc's demonstrations.
    Replays recorded on the Vita play back on it.
- **Testing:** a real Vita for every timing; Vita3K only for correctness. Its CPU timing means nothing, and it gets MSAA
  resolves, depth formats and depth bias wrong (its `tools/autotests/expectations.txt`).
- **Platform layer:** SDL3's Vita port for everything except drawing. That covers:
  - the built-in controls as a gamepad;
  - the front and back touch panels as two touch devices;
  - the motion sensors for tilt;
  - PS TV controllers;
  - sound, threads, timers, files and the on-screen keyboard.

  SDL's video subsystem is started for its touch and keyboard events, but no SDL renderer is made.
- **Controls:** the handheld has no L2/R2/L3/R3 and no analog buttons. The default race layout uses those for throttle
  and brake (the triggers), looking back (R3) and the driving line in the GT4 preset (R3). The menus, replays and photo
  mode use them for *Find*, hiding the display, frame steps and the photo camera. The plan:
  - throttle and brake on the right stick's vertical axis, keeping analog control;
  - a Cross/Square preset beside it;
  - L2/R2/L3/R3 on the rear panel's four corners, as the Vita's own PS1 emulator does;
  - on a PS TV, SDL reports a DualShock's L2/R2 as digital, so throttle and brake stay on the stick there too.
- **Discs:** the US and other retail discs first. The US Online Public Test and Spec II 1.10 go through the same engine,
  formats and renderer, and get the same port.

## Where the code goes

The renderer is the shared engine's (`engine/gt3r/src/render`). GT3 Revisited and TT Revisited use it as well, so the
Vita backend and the seam it needs go in the engine (AGENTS.md: engine changes in the engine repository).

| Change | Repository | Kind |
|---|---|---|
| `GT3R_EE_NATIVE` | engine (+ GT4's CMake) | Upstreamable, off by default |
| CMake options to drop curl, RetroAchievements, the mod browser, online, shader mods, VR, Discord, the benchmark's child process | engine + GT4 | Upstreamable |
| The render seam: opaque `render::Texture`/`Target` handles in place of `SDL_GPUTexture*` in the public headers; the ~15 direct SDL_GPU sites behind the render API; the 2D layer routed so another backend can take it | engine + 6 GT4 files | Upstreamable, desktop unchanged |
| The GXM backend (`render/gxm/`) | engine | Vita only, new files |
| Platform code (`platform/vita*`), the toolchain, VPK packaging | engine + GT4 | Vita only, new files |
| Hooks (`#if` lines, CMake branches) | both | Kept small: these are what conflict with upstream |

### What the renderer has to replace

- `GpuContext`, `View3D`, `GpuModel`, `CinemaPass`, `GammaPass`, `ScreenBatch`: about 22,000 lines and 50 shaders on
  SDL_GPU. 14 of the shaders are compute: the ray tracing, the fluid spray, the particles.
- **No interface layer.** Game code holds the concrete types: about 2,500 references in the race code (engine and GT4)
  and about 1,500 in the app code. The Vita backend keeps that API, `DrawItem`, `DrawOptions` and `GpuModel`, and
  implements it in its own way.
  - The SDL_GPU types in the public headers become handles in the seam stage.
- **`DrawOptions` has about 67 fields.** On the Vita, the capability checks that already turn them off on OpenGL ES
  (`cinema_supported()` and the like) leave out the Cinema passes, ray tracing, shader mods, `high` depth of field and
  the spray.
- **2D** is about 1,000 SDL_Renderer calls in about 86 files: textures, `RenderGeometry`, render targets, blend and colour
  modes. The calls are few in kind, so they can be routed the way `gpu_gles.*` routes SDL_GPU's.
- **The scene model** (`scene/model.h`) is CPU-side and independent of the API. Its textures are RGBA8, so the decoders
  that expand the GS's CLUT textures need a path that keeps the indices and the palette.
- **The GS's look**, decided feature by feature:
  - the 8-bit sums;
  - the frame-buffer alpha and the stencil for the cars' reflections;
  - clipping at the guard band on the CPU;
  - the reflection cube;
  - the wet road;
  - the menus' cars drawn into their own targets.

## Stages

Each stage ends with something that runs on the device.

0. **Feasibility.**
   - The vitasdk CMake setup, and a headless race (`gt4r_engine` with a `state-hash`-like main) as a VPK.
   - Time it on the device three ways: exact, native, native with round toward zero.
   - A desktop memory census of a race (heaptrack or massif): where the 510 MiB goes.
   - A GXM triangle with a `psp2cgc` shader on Vita3K and the device.
   - *Exit:* a step time per variant on the device, a memory budget, a working shader toolchain.
1. **The game without 3D.**
   - The Vita build of `gt4r` with SDL3's Vita port and its 2D renderer. `App::gpu() == nullptr` is the existing 2D-only
     mode.
   - The platform hooks:
     - the data folder under `ux0:data/`;
     - choosing a disc without file windows;
     - memory reporting;
     - thread affinity;
     - suspend and resume;
     - the front and back touch panels.
   - Menus, movies, sound and input on the device. Measure the MPEG-2 decoder and the voice mixer there.
2. **The seam**, on desktop.
   - Handles in place of SDL_GPU types, and the direct SDL_GPU sites behind the render API.
   - A 2D layer that another backend can take.
   - The desktop's pictures and tests are unchanged.
3. **GXM core and 2D.**
   - Own GXM and the display: fixed memory pools in CDRAM and main RAM, three buffers and a display queue on vsync, no
     allocation in a frame.
   - Route the 2D layer onto it. The menus are drawn by our renderer.
4. **GXM 3D core.**
   - `GpuModel` upload: paletted or compressed textures, a compact vertex format.
   - Solid, blended and alpha-tested passes, with a small set of shader variants.
   - Courses and cars in a race.
5. **The race's features**, each with a budget in ms and MB:
   - the cars' reflections;
   - the wet road;
   - mirrors;
   - smoke and particles;
   - the HUD;
   - the menus' cars;
   - replays.
6. **60 fps that holds.**
   - The race step on its own core, overlapped with building and submitting the frame.
   - LOD and draw-distance tables, and limits on uploads per frame.
   - Always the native 960 × 544, drawn straight into the display buffers: no scaling, no dynamic resolution.
   - *Exit:* frame times on the device with no misses across a set of races.

GT3 Revisited can follow GT4 with its own Vita target once GT4 runs: a second app and package, and the GT3-only drawing
(the prize scenes' sphere maps). TT Revisited has not been looked at.

## Stage 0 so far (2027-01-01)

- Both Vita builds configure with the vitasdk toolchain file alone and build `gt4r_vita_bench.vpk` (title GT4R00001 exact,
  GT4R00002 native). Put the disc in `ux0:data/gt4r/`; results go to `ux0:data/gt4r/bench-<variant>.txt`.
- In Vita3K the exact build's 60 s Tsukuba race ends on gt4tool's desktop hash (`28dd4c59cb6cf8ea`), bit for bit on
  32-bit ARM. Vita3K's step times mean nothing; the device's are still to come.
- What the platform needed (the engine's `cmake/Vita.cmake` and `src/platform/vita_*.cpp`):
  - newlib's printf lacks C99's formats (`%zu`, `%jd`, `%td`, `%hhu`, `%a`) and shifts the arguments after one: a log line
    read a file count as a string. The printf family is wrapped with stb_sprintf.
  - pthread gives a thread 32 KiB of stack unless asked; `pthread_create` is wrapped to give 1 MiB.
  - libstdc++ sees threads only with libpthread linked whole; no target may be built position-independent.
  - newlib's `off_t` is 32 bits, so files past 2 GB are read through `sceIo`.
- The Vita's default FPSCR is `0x03000011`: flush-to-zero and default NaN already on, rounding to nearest.
- Vita3K cannot test round toward zero: after a call into an emulated module the arithmetic rounds to nearest again,
  though FPSCR still reads otherwise. On the device the two native runs should end on different hashes.

## Memory census (2027-01-01, desktop, six-car Nürburgring race at 960 × 544)

Measured with heaptrack on a RelWithDebInfo build, with `/proc` smaps and `mallinfo2` beside it. Most of the
desktop's 510 MiB is not live: glibc keeps what loading freed (`malloc_trim` takes the process from 465 to 282 MiB).

- **Live in the race: 214 MiB**, flat once loaded. **The load peak: 357 MiB**, as the course uploads, above the Vita's
  ~330 MB. The peak is what has to fit first.
- The live heap's largest parts:

  | MiB | What | Where | On the Vita |
  |---|---|---|---|
  | 68 | The occluder's ray tree over every opaque triangle (sun glare, lamp glows) | `race/occluder.cpp` | A coarse subset, or GPU visibility queries |
  | 46 | A CPU copy of the course's vertex and index buffers, kept for guard-band clipping | `render/gpu_model.cpp` (`keep`) | Positions only (−27), or none if clipping reads the buffer in main memory |
  | 11 | The course file, whole | `course_scene.cpp` | Sections read as needed |
  | 10 | The race music's ADPCM piece, whole | `audio/stream_voices.cpp` | Streamed through a ring |
  | 9 | The disc's file index | `disc/disc.cpp` | Compacted |
  | 9 | The road surface, built twice (simulation and sound) | `sim::RoadGround` | Built once, shared |
  | 7 | The road (runway), three copies | `formats/course/runway.cpp` | Shared |
  | 6 | The unpacked program | `CoreImage::decode` | Freed once its tables are read |
  | 5 | Menu fonts as RGBA8 | `menu::read_fonts` | Kept 4-bit |

- The peak holds the course in four forms at once (file, GTM1, scene model 49, flattened buffers 48) plus a staging
  vector of 76 MiB that doubles as it grows, and paletted textures expanded to RGBA8 with mips (about 91 MiB).
  - Writing uploads straight into GPU memory (−76), keeping textures paletted (−65 to −75) and freeing each scene model
    once flattened (−35 to −45) put the peak at roughly 160–190 MiB; the live items above then take the race to about
    100 MiB.
- Textures are not kept on the CPU after upload (apart from the fonts).
- The GPU side grows by 173 MiB on desktop (RGBA8 textures, 36-byte vertices, 4x MSAA targets at the desktop's size).
  A pre-lit 20-byte vertex, 16-bit indices and paletted textures shrink it to a fraction.

## Stage 1 so far (2027-01-01)

- The whole game builds as `gt4r.vpk` (title GT4R00000) and runs in Vita3K in its 2D mode on SDL's Vita renderer:
  the launcher lists the images in `ux0:data/gt4r/` (no file windows on the Vita), the disc opens, and GT4's own screens
  and sound run. `-Z "--visible, --keys, wait120,cross"` scripts it in Vita3K.
- PlayStation glyphs for the Vita's buttons; `popen` fails cleanly.
- Still to do: memory reporting, thread affinity, suspend and resume, the touch panels, the control layout.

## The native 3D: design (2027-01-01)

From a survey of what GT4 uses of the renderer (`render/` as called from `src/gt4r` and the engine's race modules).

- **The surface is small.** `View3D` (`draw`, `draw_to`, `blur_to`, `render_env_cube`, `render_offscreen`, batches,
  stats, the photo accumulation), `GpuContext` (device, 2D renderer, render scale, MSAA and settings queries,
  `Uploader`, `wrap_texture`), `GpuModel` (built from a `scene::Model`, or prepared on a thread and finished in steps;
  vertex, geometry and palette updates) and `ScreenBatch`, `GammaPass`.
- **Same headers, the Vita's own implementations.** On the Vita, CMake builds `render/gxm/*_gxm.cpp` in place of
  `gpu_context.cpp`, `view3d.cpp`, `gamma_pass.cpp` and the desktop-only passes (Cinema, mod shaders, OpenGL ES;
  `GT3R_VITA_DESKTOP_GPU_SOURCES` in `cmake/Vita.cmake`). The classes keep their public API and members.
  - The code in those files that is not about the GPU (culling, LOD choice, pass classification, model preparation,
    `GpuModel` whole, which makes its buffers through `GpuContext`) moved to shared files, so the GS's behaviour is one
    body of code. `View3D::encode` itself is shared: it draws through a `PassEncoder` (`render/pass_encoder.h`), inline
    forwards to SDL_GPU on the desktop and to GXM on the Vita (`render/gxm/pass_encoder_gxm.h`), so neither pays for
    the other.
  - SDL never defines `SDL_GPUTexture`, `SDL_GPUBuffer`, `SDL_GPUSampler` or `SDL_GPUGraphicsPipeline`, so on the Vita
    the engine defines them as its GXM objects (`render/gxm/gpu3d.h`): the headers' pointers are typed, with no casts.
- **The app's own SDL_GPU calls** (menu car stages, face targets, gap icons, batches, `SDL_WaitForGPUIdle`: about 10
  sites in `src/gt4r/app`) go through `GpuContext` helpers: `create_target`, `release_texture`, a batch begun and
  submitted. Desktop behaviour unchanged; upstreamable.
- **3D onto the 2D layer:** `wrap_texture` gives a `Renderer2D` texture over the GXM target's memory, so
  `View3D::composite`'s `SDL_RenderTexture` draws it. One device: `GpuContext::renderer2d()` is the GXM 2D renderer.
- **The tier:** the Vita's `GpuContext` reports what it has: no Cinema, no HDR, no half samples, no off-screen
  particles, no mod shaders, stencil yes. Every existing gate then leaves those out.
- **The Vita's data:**
  - Vertices: position `float3`, normal `s8x4`, UV `float2` (half is too coarse for tiled UVs), colour `u8x4`: 28
    bytes, not 36, compacted as they are written into GPU-visible memory, no staging.
  - Textures: first the existing block compression (GXM samples BC1/BC2/BC3), then the GS's own CLUT textures kept as
    P4/P8 with their palette (the decoders keep the indices; CLUT animation becomes a palette write).
  - No CPU copies of GPU data: the guard band's positions are the one copy kept (as `keep_geometry` asks), as positions.
- **Shaders:** `model.vert` and `model.frag` ported to Cg (`render/gxm/shaders/model_v.cg`, `model_f.cg`), in the
  desktop's variants less those the tier lacks, their uniform buffers the C++ structs' layout, so `encode`'s pushes
  are the desktop's bytes.
- **Order of work:**
  1. Desktop: the `GpuContext` helpers for the app's SDL_GPU sites; the shared code moved out of the four files; the
     `native_` hooks. Pictures and tests unchanged.
  2. Vita: `GpuContext` and `GpuModel` on the GXM device; `View3D::draw` for opaque and blended passes, fog, GT
     lighting; a course in a race. Then the car reflections (stencil), the wet road, mirrors, env cube.
  3. Replay and photo effects (depth of field, haze, vignette, accumulation) last, each with its budget.

## Stage 3 so far (2027-01-01)

- The 2D renderer is GXM (`render/gxm/renderer2d.cpp` behind SDL's renderer calls), at 60 FPS in the menus.
- The native 3D draws a race: Tsukuba with six cars, textured, lit, depth-tested and culled, under the HUD, in
  Vita3K. `args.txt` in the user data (one argument a line) scripts a run: `--visible`, `--screen race`,
  `--keys wait120,cross,wait900,gas=1`.
- Memory after the race loads: the heap has 90 MiB in use (215 MiB taken of its 256 MiB); the GXM pools get 88 MiB
  of CDRAM and 24 MiB of main memory, with 16 MiB left for threads' stacks. The textures are uncompressed RGBA8: the
  GS's P4/P8 textures kept paletted (GXM samples them natively) are the next saving, 4 to 8 times.
- Textures are paletted again (P4/P8, losslessly: the GS's CLUT textures decode to 16 or 256 colours), swizzled and
  mipmapped: the race's GPU memory is 32 MiB.
- The car reflections: the environment cube's six faces, GT4's own reflection scenery (its low-detail set, 200 m, no
  fog or cars), are drawn each frame before the view and sampled in the same frame.
- psp2cgc compiles a swizzled scalar (`(1.0 / 2.0).xxx`) to zero: write `float3(k, k, k)` in the Cg.
- The guard band clips as on the desktop: the CPU finds the pieces (`find_clipped`, shared with the desktop) into the
  frame's ring memory, and a Cg port of model.vert's `CLIPPED` draws them.
- Off-screen renders (the wet road's and the road reflection's buffers), the menu car stage's blur (a resample
  program) and the race's screen overlay (glare, lamp glows, weather: the 2D renderer over the view, not under the
  post grade) are drawn.
- The GXM calls only write the context's ring buffers: the GPU runs each scene later, in the order they were begun, so
  a later scene may sample what an earlier one drew without waiting.
- The in-car view's rear-view mirror draws (a second `View3D::draw`). R1 steps chase → roof → in-car.
- Comparing shots in Vita3K: a script that drives (`gas=1`) leaves the car wherever Vita3K's frame pacing let it get,
  so shots from different builds show the scene from different places. Hold the car on the grid (`brake=1`, no
  throttle) to compare builds.
- The menu car stage (`draw_to` and the blur) is not seen yet: no scripted route reaches a car page without a GT mode
  save.
- User data (config.ini, args.txt, logs, saves) lives in `ux0:data/gt4r/`, beside the disc image.
- The players start on the original race layout (no analog triggers on the Vita): Cross and Square or the right stick
  for the pedals, the left stick or the d-pad to steer.
- The CPU, bus and GPU run at 444, 222 and 222 MHz (166 the GPU crossbar), set at start-up.
- Vita3K: turn `disable-surface-sync` off in its `config.yml`. Then the environment cube reflects in place (no
  `GT3R_GXM_CUBE_COPY`) and `--shot <ux0:path> --shot-frame N` saves the frame exactly, matching the desktop's frame N.
- On the device (2027-01-01): the environment cube reflects correctly; the frame rate is far below 60. That build ran
  at the default clocks, and its log showed the controls taking 5 ms every frame, in menus too. Each binding read its
  pad through SDL, taking SDL's joystick lock every time; the pads are now read once a frame (0.68 ms to 0.07 in
  Vita3K).
- A whole-screen 3D view is drawn at the screen's own 960 x 544 and composited pixel for pixel; the 2D (480 lines)
  keeps its aspect over it, scaled to fit.
- The log has a `Frames:` line every ten seconds on the Vita: the frame's phases as means (input, update with the
  race steps, render with scene setup and the env cube, draw with the guard band search, the mirror, the rest, present)
  and the frame-to-frame spacing (up to 16.7, 33.3, 50 ms, longer). Elsewhere `GT4R_FRAME_LOG=1` turns it on.
- A `GPU:` line beside it (gxm_device.cpp): where the CPU waited (for the frame's slice, in sceGxmBeginScene, to queue
  the flip, in sceGxmFinish), each frame's submission to its flip, the flips' spacing in vblanks, scenes a frame, the
  frame ring's peak, and the 2D renderer's draws, vertices, textures made and bytes written. A long queue wait with
  flips every vblank is vsync-bound; fence or begin-scene waits with a long submit-to-flip are GPU-bound; neither with
  a low frame rate is CPU-bound. A `Clocks:` line at start-up has the clocks as the system reports them and the battery.
- The first optimizations from reading the race frame: compact normals rounded without `lround`, the encoder's second
  uniform comparison gone, the guard band's planes made once an encode, a pad's mapping read once, and the frame's clear
  of the display buffer drawn in the next scene on it (a scene less a frame: 10 to 9 in a race).
- The menus (Gran Turismo mode's map in Vita3K, `GT4R_MENU=project=gtmode,page=TopRoot,full=1,run=1,card=saved` through
  args.txt's `--env`, `GT4R_PROFILE=1` for the scopes): of a frame's CPU, the pages' texts took most (82 a frame, laid
  out again every frame, their fitting several times over), then the 37 model faces and the packing (every number
  read from its text). The layouts are now kept (`PageDrawer::lay_out`, by `Project::serial`) and integers read without
  `strtof`. The 2D itself is light there (55 draws, 1,400 vertices, no texture writes) and the GPU idle.
- Not yet on the Vita: gamma, the photo modes' accumulation.

## On the device (2027-01-01)

- **Testing over the network.** The device runs an extended vitacompanion: FTP on port 1337, commands on 1338
  (`launch GT4R00000`, `quit all`, `nosleep on`, `screen on`, `press cross`/`release cross`, `screenshot` into
  `ux0:picture/SCREENSHOT/<dir>/`).
  - A new build goes up as `ux0:app/GT4R00000/eboot.bin`, a run's arguments as `ux0:data/gt4r/args.txt`.
  - A scripted run needs `--visible`. Without it, the run reads every frame back from the GPU.
  - On the device, the Drive picker needs about 900 frames before a scripted `cross`.
  - The log is readable while the game runs; crash dumps land in `ux0:data/`.
  - `GT4R_WATCHDOG=<seconds>` stops a hung run with a core dump of every thread.
- **Two crashes fixed.**
  - **GPU crash at a license test's end.** The view's target was remade at a new size and freed the off-screen slots,
    including the wet road's picture, which was already in the frame's items. The dump showed texture reads past the
    video pool's end.
  - **Out of memory in paris_rally's attract demo.** The load peaked above the 256 MiB heap. The failed race screen
    then read freed menus.
- **Screen off.** With the screen off, the display gives no vertical blanks, and a run nobody touched stopped for
  good. The game now ticks the power every second.
- **Memory.** The heap is 272 MiB; the GPU's main-memory pool keeps its 8 MiB least and stays unused.
  - Load peaks: tsukuba 229 → 140 MiB; paris_rally 255 of 272.
  - paris_rally's live set is 141 MiB.
- **A race's frame (tsukuba, six cars, chase view, 960 × 544), frames a second:**

  | Build | fps | Race steps ms a frame | Render ms | GPU submit to flip |
  |---|---|---|---|---|
  | Exact shaders, guard band, exact floats | 19.6 | 12.2 | 23.2 | 107 ms |
  | Intent shaders (`GT3R_GXM_EXACT=1` goes back) | 30.6 | 12.3 | 19.2 | 19 ms |
  | Intent shaders, native floats, round toward zero | 46.8 | 2.4 | 17.9 | 17 ms |
  | + the leaner GXM encoder, no showroom wheels (light defaults) | 53–58 | 2.5 | 12–14 | 17 ms |

  - "Race steps" is every 1/60 s step a frame covers: three at 20 fps. One step took about 6 ms with exact floats and
    1.9 with native ones.
  - With the intent shaders and native floats the frame was CPU-bound: about 20 ms of work, 11 of it the 3D's draw
    encoding and 5–8 its scene setup. Showroom wheels (each car's showroom model, and rays to hide its rims) were most of
    the scene setup: 3.2–3.7 ms without them. The Vita takes the phones' rendering defaults now
    (`platform::light_defaults()`); per-triangle reflections and the smaller smoke picture changed neither the picture
    nor the time there.
  - With GT3R_GXM_NULL=1 (no GXM calls) the draw encoding took 7.3 of its 10.3 ms: most of it is the encoder's own work.
  - Trilinear filtering costs nothing measurable (GT3R_GXM_TRILINEAR=0).
  - Before the intent shaders: the branchless fast shaders took the interval from 57.3 to 53.3 ms, sorting the scenery
    gave about 1 fps, drawing straight into the display nothing measurable. paris_rally ran at 11–14 fps.
  - The reflection from three panels (one atlas and a warp instead of six cube faces) was slower: 16.9 fps against
    20.8. Four fewer scenes, but 60% more pixels. Shelved.
- **Per-triangle reflections** are the Vita's default (approved by eye against per-pixel). Only the cars'
  reflectivity decides, per triangle; the picture is close to the desktop's.
- **Where the GPU time goes.** `GT3R_GXM_SKIP=<fragment names>` leaves draws out and `GT3R_GXM_SERIAL=1` times each
  scene (a cube face about 0.66 ms). Cut-outs, not reflections, are the GPU's cost: leaving out `i_test` and
  `i_test_uvr` took the race's opening from 43 to 9 ms of submit-to-flip and a later frame from 17 to 7; the reflection
  is 2–5 ms.
  - **The race's opening** is slow because its camera looks down the grid with the road across the screen. Tyre marks
    (blended, no depth write) cost about 10 ms there; the rest is one cut-out layer over the whole asphalt, drawn as
    two alpha-fail halves that each cover the road.
  - Proving the alpha test away per triangle (cars' cut-out triangles 8.6k → 6.3k) and blending by a zero weight in
    place of `discard` where nothing depends on depth (`GT3R_GXM_KEEP=0` goes back) left the time as it was: the
    pixels shaded, not the `discard`, are what cost.
- **paris_rally** went from 15–20 to 23–32 fps. Its draw time was mostly the street lamps (414 rays a frame through
  the city, and the flares copied several times on the way to the 2D renderer): the Vita now tests one ray per lamp
  a frame, sends overlays indexed and once, sorts long runs by counting, and draws static scenery in buckets. What is
  left is mostly the size of the scene (about 2.5 times tsukuba's meshes) on one core, and its real cut-outs.
- **Another native port** (a static recompilation of the PS2 game, drawing through GXM) renders at the PS2's 640 ×
  448 and drops to 392, 336 or 280 lines when behind, makes up frames when late, and spreads its work over four
  cores. Its pixel programs and its planner (tests that cannot fail dropped, alpha-fail halves joined) match ours.
- **The menus.** Gran Turismo mode's map went from 33 to 57 fps with the menus' per-frame work cut. A page's first
  seconds are slow (12 fps while its pictures load).
- **Per-car work of the race step on helper threads** (`GT4R_SIM_HELPERS=1` or `2`, a bit-identical diff) changed
  nothing on the device: a step is about 2.4 ms a frame with native floats. Not merged.
- **Recording scenes on other cores** (GXM deferred contexts, `GT3R_GXM_THREADS`, 2 by default; 0 draws everything on
  the main thread). A first version froze a real Vita at the first race frame: lists were recorded into a frame's
  slice of the ring before the frame began, and its start then handed the same memory out again (Vita3K keeps lists in
  host memory, so it never showed). Fixed, and brought up on the device in stages (`GT3R_GXM_RECORD=1`, `3`, `7` with
  `GT3R_GXM_SERIAL=1` and `GT3R_GXM_THREADS_LOG`): no warning, no hang. paris_rally went from 25-33 to 32-41 fps
  (render 27-37 to 21-28 ms); tsukuba stayed at 55-57, its main thread waiting about 9 ms for the view's list.
- **Memory on the device** (02e27649 and the engine before it): paris_rally's heap after its load went from 244-255 to
  233 of 272 MiB taken (at most 143 MiB in use while loading; one load had hung at 255 before), and its mean frame
  from 29.5 to 27.8 ms; Grand Canyon now loads (226 MiB taken, 177 at most in use) and runs at 25-30 fps.
- **A cross-frame cache of each static draw's worked-out state** (pipeline, samplers, uniform blocks; keyed by content)
  was tried and dropped: on the desktop it cut the encoder's instructions by 22%, but on the device paris stayed at
  28-29 ms and tsukuba at its baseline (its switched-off run drew half the scenery, so it is no measure). With the
  recording threads the main thread waits on the GPU (paris: 20-21 ms submit to flip), not on encoding: cheaper
  encoding pays only once the main view's GPU time is under about 14 ms.
- **The opening and the backdrop** (4e013004) on the device: the opening's submit-to-flip went from 42 to 24 ms, a
  later tsukuba frame's from 16.4-17.3 to 13.5-14.2.
- **paris_rally is GPU-bound too:** `GT3R_GXM_SERIAL` puts its GPU at about 30 ms a frame, 22 of them the main view.
  Its main thread: main-view encode about 10 ms, lamp glows about 7, the env cube about 2. The lamp glows' flare
  meshes are packed once now (47% fewer instructions in them; about 4.5 ms estimated, not yet timed). The wet road's
  and reflection's scenes were about 6 ms in a desktop profile, nearly all of it OpenGL's render passes: on the Vita
  they are small GXM scenes.
- **Tsukuba's lit panels** showed rainbow cells in Vita3K: the road sheen's byte wrap, fed a hair below zero by a
  fused multiply-add in psp2cgc's floor. Fixed (the byte from exact fractions); whether the SGX's multiply-add is
  fused, and so whether a device ever showed it, is not known.

## To confirm on the device

What Vita3K cannot settle, to check on a real Vita (and strike off here):

- **Equal-depth second passes.** The reflection and decal passes pass on equal depth with another vertex program than
  the first pass; psp2cgc's `-invpos` should make them agree (they did in Vita3K).
- **The fade's dither and `FACE`.** The fragment programs take `WPOS`'s y as growing downwards and `FACE > 0` as the
  front face; a flipped dither pattern or inside-out lighting on two-sided faces would mean otherwise.
- **Memory.** The pools take what the system grants (88 MiB of CDRAM, main memory less 16 MiB in Vita3K): log the
  device's figures (`Memory:` lines) and check threads still start in a race.
- **Frame time.** A race's frame, with the six env cube faces drawn every frame, against 16.7 ms. Merging the car
  reflection pass into the diffuse one waits for this (only if the need shows).
- **The guard band's CPU time.** Finding the clipped pieces runs on the main thread each frame (the first race frame's
  draw took 40 ms against 23 without it in Vita3K, which is no measure): time it in a race.
- **Palette edges.** Mip levels are quantized to the level-0 palette with alpha weighing 16 times a colour channel,
  so cut-outs keep their edges (dark fringes round the tyres otherwise): check the tyres and fences at a distance.
- **Photos.** `read_picture` reads the view's target after the GPU finishes: save a photo from the photo mode.
- **The rounding mode** (assumed to pass: stage 0).
- **The menus' frame rate.** Gran Turismo mode's map was slow on the device: the `Frames:` lines there (update and
  render) after the text layouts are kept.
- **Grand Canyon's memory.** In Vita3K (a 209 MiB heap there) its race fails to load with `std::bad_alloc`; the
  device's heap is 272 MiB and paris_rally peaked at 255 of it. Load it on the device and read the `Memory` lines.
  r_hongkong, apricot, newyork, nurburgring and r_deepforest draw as the desktop does in Vita3K.
- **Where the race frame goes.** The `Frames:` lines in a race at 444 MHz: update (race steps), scene setup and draw
  (CPU), and present (waiting on the GPU or the display) say which side to work on.

## Working on the fork

- **Remotes:** `origin` is the fork (`robinei/GT4-revisited`, `robinei/GT3-revisited`), `upstream` the original
  repositories. Both repositories work on a `vita` branch. `.gitmodules` uses a relative URL, so the fork's GT4 finds
  the fork's engine.
- **Pushing:** engine commits go first; the GT4 commit that points at them follows.
- **Commits:**
  - One concern each, building and passing the no-disc tests on desktop.
  - Upstream's subject style.
  - Upstreamable changes, Vita-only files and hooks into existing files are never mixed in one commit.

## Tools

- **vitasdk:** `/usr/local/vitasdk`, GCC 15.2. `vdpm` has `sdl3` 3.4.22, `zlib`, `zstd`, `curl`, `mbedtls`, `libpng` and
  `freetype`. The toolchain file is `$VITASDK/share/vita.toolchain.cmake`.
- **Vita3K:**
  - `vita3k --firmware <PSVUPDAT.PUP>`, then the font package's PUP.
  - `vita3k app.vpk` installs and runs.
  - `vita3k -r <TITLEID> --frontend sdl` runs an installed app in a plain window.
  - `vita3k -s file.gxp` decompiles a shader.
- **On the device:** vitacompanion (FTP on port 1337, launch commands on 1338), `vita-parse-core` for crash dumps, ScePerf
  for CPU counters, and GPU timestamps through notifications.

## Open questions

- The step's time on the device, and whether native floats bring it within a frame together with AI, collisions and the
  scene build.
- Where the memory goes, and which savings come first:
  - paletted textures;
  - no CPU copies of GPU data;
  - the unpacked program;
  - the unpack cache.
- Which GS features each race scene keeps (stage 5).
- Whether online races between Vitas are worth keeping. Native floats rule out play with other builds.
