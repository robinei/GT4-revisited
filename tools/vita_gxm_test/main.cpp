// PlayStation Vita: the engine's GXM core on its own (docs/VITA.md, stages 0 and 3): a gradient over the whole screen, a
// spinning triangle and a paletted (P8) checkerboard whose palette cycles, drawn with the precompiled shaders of
// render/gxm/shaders. Logs the time between frames; any button quits (or 20 s).

#include "base/log.h"
#include "render/gxm/gxm_device.h"
#include "render/gxm/shaders/generated/color_f_gxp.h"
#include "render/gxm/shaders/generated/color_v_gxp.h"
#include "render/gxm/shaders/generated/texture_f_gxp.h"
#include "render/gxm/shaders/generated/texture_v_gxp.h"

#include <SDL3/SDL.h>
#include <psp2/kernel/processmgr.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

extern "C" {
int _newlib_heap_size_user = 64 * 1024 * 1024;
}

namespace {

using namespace gt3r::render::gxm;

struct ColorVertex {
    float x, y, z;
    uint32_t rgba; // ABGR in memory: R in the low byte
};
struct TexVertex {
    float x, y, z;
    float u, v;
    uint32_t rgba;
};

uint32_t rgba(unsigned r, unsigned g, unsigned b, unsigned a = 255) { return r | g << 8 | b << 16 | a << 24; }

unsigned reg(SceGxmShaderPatcherId id, const char* name) {
    const SceGxmProgramParameter* p = sceGxmProgramFindParameterByName(sceGxmShaderPatcherGetProgramFromId(id), name);
    return p ? sceGxmProgramParameterGetResourceIndex(p) : 0;
}

void set_matrix(SceGxmContext* ctx, SceGxmShaderPatcherId id, const float m[16]) {
    const SceGxmProgramParameter* p = sceGxmProgramFindParameterByName(sceGxmShaderPatcherGetProgramFromId(id), "transform");
    void* uniforms = nullptr;
    sceGxmReserveVertexDefaultUniformBuffer(ctx, &uniforms);
    sceGxmSetUniformDataF(uniforms, p, 0, 16, m);
}

template <class V>
void draw(Device& dev, const V* vertices, unsigned vertex_count, const uint16_t* indices, unsigned index_count) {
    auto* v = static_cast<V*>(dev.frame_alloc(sizeof(V) * vertex_count));
    auto* i = static_cast<uint16_t*>(dev.frame_alloc(sizeof(uint16_t) * index_count));
    if (!v || !i) return;
    std::memcpy(v, vertices, sizeof(V) * vertex_count);
    std::memcpy(i, indices, sizeof(uint16_t) * index_count);
    sceGxmSetVertexStream(dev.context(), 0, v);
    sceGxmDraw(dev.context(), SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, i, index_count);
}

} // namespace

int main(int, char**) {
    SDL_Init(SDL_INIT_GAMEPAD);
    Device dev;
    if (!dev.create()) {
        LOG_ERROR("gxm test: no device");
        sceKernelExitProcess(1);
        return 1;
    }

    // Programs: colour, and textured with alpha blending.
    const SceGxmShaderPatcherId color_v = dev.register_program(gt3r::render::gxm::shaders::color_v_gxp);
    const SceGxmShaderPatcherId color_f = dev.register_program(gt3r::render::gxm::shaders::color_f_gxp);
    const SceGxmShaderPatcherId tex_v = dev.register_program(gt3r::render::gxm::shaders::texture_v_gxp);
    const SceGxmShaderPatcherId tex_f = dev.register_program(gt3r::render::gxm::shaders::texture_f_gxp);
    const SceGxmVertexAttribute color_attrs[] = {
        {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, uint16_t(reg(color_v, "position"))},
        {0, 12, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, uint16_t(reg(color_v, "color"))},
    };
    const SceGxmVertexStream color_stream = {sizeof(ColorVertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    const SceGxmVertexAttribute tex_attrs[] = {
        {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, uint16_t(reg(tex_v, "position"))},
        {0, 12, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, uint16_t(reg(tex_v, "texcoord"))},
        {0, 20, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, uint16_t(reg(tex_v, "color"))},
    };
    const SceGxmVertexStream tex_stream = {sizeof(TexVertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    SceGxmBlendInfo alpha{};
    alpha.colorMask = SCE_GXM_COLOR_MASK_ALL;
    alpha.colorFunc = SCE_GXM_BLEND_FUNC_ADD, alpha.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    alpha.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA, alpha.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    alpha.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE, alpha.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
    SceGxmVertexProgram* color_vp = dev.vertex_program(color_v, color_attrs, 2, &color_stream, 1);
    SceGxmFragmentProgram* color_fp = dev.fragment_program(color_f, color_v);
    SceGxmVertexProgram* tex_vp = dev.vertex_program(tex_v, tex_attrs, 3, &tex_stream, 1);
    SceGxmFragmentProgram* tex_fp = dev.fragment_program(tex_f, tex_v, &alpha);
    if (!color_vp || !color_fp || !tex_vp || !tex_fp) {
        LOG_ERROR("gxm test: no programs");
        sceKernelExitProcess(1);
        return 1;
    }

    // A 64 x 64 P8 checkerboard of 256 index bands, and its palette, in video memory.
    constexpr unsigned kTex = 64;
    auto* indices8 = static_cast<uint8_t*>(dev.cdram().allocate(kTex * kTex, SCE_GXM_TEXTURE_ALIGNMENT));
    auto* palette = static_cast<uint32_t*>(dev.cdram().allocate(256 * 4, SCE_GXM_PALETTE_ALIGNMENT));
    for (unsigned y = 0; y < kTex; ++y)
        for (unsigned x = 0; x < kTex; ++x) indices8[y * kTex + x] = ((x / 8 + y / 8) & 1) ? uint8_t((x + y) * 2) : 0;
    SceGxmTexture texture;
    sceGxmTextureInitLinear(&texture, indices8, SCE_GXM_TEXTURE_FORMAT_P8_ABGR, kTex, kTex, 0);
    sceGxmTextureSetPalette(&texture, palette);
    sceGxmTextureSetMinFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetMagFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);

    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const uint16_t quad[6] = {0, 1, 2, 2, 1, 3};
    const uint16_t tri[3] = {0, 1, 2};
    std::vector<double> intervals;
    const uint64_t start = SDL_GetTicksNS();
    uint64_t last = start;
    bool quit = false;
    for (unsigned frame = 0; !quit && SDL_GetTicksNS() - start < 20'000'000'000ull; ++frame) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) SDL_OpenGamepad(e.gdevice.which);
            if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_QUIT) quit = true;
        }
        const float t = float(frame) / 60.0f;
        // The palette cycles: index 0 dark, the others a moving rainbow.
        palette[0] = rgba(20, 20, 40);
        for (unsigned i = 1; i < 256; ++i) {
            const float h = float(i) / 40.0f + t;
            palette[i] = rgba(unsigned(127 + 127 * std::sin(h)), unsigned(127 + 127 * std::sin(h + 2.1f)), unsigned(127 + 127 * std::sin(h + 4.2f)));
        }

        dev.begin_frame();
        SceGxmContext* ctx = dev.context();
        sceGxmSetVertexProgram(ctx, color_vp);
        sceGxmSetFragmentProgram(ctx, color_fp);
        set_matrix(ctx, color_v, identity);
        const ColorVertex background[4] = {{-1, 1, 0.5f, rgba(30, 60, 120)}, {1, 1, 0.5f, rgba(30, 60, 120)},
                                           {-1, -1, 0.5f, rgba(10, 10, 20)}, {1, -1, 0.5f, rgba(10, 10, 20)}};
        draw(dev, background, 4, quad, 6);

        const float c = std::cos(t), s = std::sin(t), aspect = 544.0f / 960.0f;
        const float spin[16] = {c * aspect, s, 0, 0, -s * aspect, c, 0, 0, 0, 0, 1, 0, -0.45f, 0, 0, 1};
        set_matrix(ctx, color_v, spin);
        const ColorVertex triangle[3] = {{0, 0.6f, 0.5f, rgba(255, 60, 60)}, {-0.52f, -0.3f, 0.5f, rgba(60, 255, 60)},
                                         {0.52f, -0.3f, 0.5f, rgba(60, 60, 255)}};
        draw(dev, triangle, 3, tri, 3);

        sceGxmSetVertexProgram(ctx, tex_vp);
        sceGxmSetFragmentProgram(ctx, tex_fp);
        sceGxmSetFragmentTexture(ctx, 0, &texture);
        set_matrix(ctx, tex_v, identity);
        const float x0 = 0.15f, x1 = 0.15f + 0.6f * aspect * 1.6f, y0 = 0.5f, y1 = -0.5f;
        const TexVertex board[4] = {{x0, y0, 0.5f, 0, 0, rgba(255, 255, 255)}, {x1, y0, 0.5f, 1, 0, rgba(255, 255, 255)},
                                    {x0, y1, 0.5f, 0, 1, rgba(255, 255, 255, 200)}, {x1, y1, 0.5f, 1, 1, rgba(255, 255, 255, 200)}};
        draw(dev, board, 4, quad, 6);
        dev.end_frame();

        const uint64_t now = SDL_GetTicksNS();
        if (frame > 0) intervals.push_back(double(now - last) / 1e6);
        last = now;
        if (frame % 120 == 119) {
            std::vector<double> sorted = intervals;
            std::sort(sorted.begin(), sorted.end());
            LOG_INFO("gxm test: frame %u, interval median %.2f ms, max %.2f ms", frame + 1, sorted[sorted.size() / 2], sorted.back());
            intervals.clear();
        }
    }
    dev.destroy();
    SDL_Quit();
    sceKernelExitProcess(0);
    return 0;
}
