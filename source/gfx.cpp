// Графічний шар на deko3d — рідному графічному API Switch. Раніше був OpenGL (Mesa через SDL2): з deko3d програма
// майже втричі менша (Mesa сама займала близько 6 МБ), а шейдери зібрані заздалегідь (uam, romfs/shaders), тож на старті
// нічого не компілюється. NanoVG малює через порт Adubbz (source/dk, zlib).
#include "gfx_impl.hpp"
#include "bridge.hpp"
#include "sys.hpp"
#include "dk/nanovg_dk.h"
#include "gfx_arena.hpp"
#include <new>
#include <deko3d.hpp>
#include <optional>
#include <functional>
#include <algorithm>
#include <vector>
#include <cmath>
#include <cstring>

namespace gfx {
uint32_t generation = 1;

NVGcontext* vg = nullptr;

namespace {
// Буфери кадру завжди 1080p: у руках малюємо в лівий верхній кут 1280×720 і показуємо лише його (crop), у доці — весь.
constexpr int FBW = 1920, FBH = 1080, NUM_FB = 2;

std::optional<dk::UniqueDevice> dev;
dk::UniqueQueue queue;
std::optional<CMemPool> poolImages, poolCode, poolData;
std::optional<nvg::DkRenderer> renderer;
dk::UniqueCmdBuf cmd;
CCmdMemRing<NUM_FB + 1> cmdMem;
dk::Image fb[NUM_FB]; CMemPool::Handle fbMem[NUM_FB];
dk::Image depth; CMemPool::Handle depthMem;
dk::UniqueSwapchain swapchain;
int slot = -1;
bool docked = false, resizePending = true;
int pixelW = W, pixelH = H;
std::function<void()> g_underlay;
bool g_underlayHidden = false;

// Ціль, у яку зараз малюємо (екран, прихований кадр чи мініатюра): фон-шейдер після своїх проходів повертається до неї
dk::Image* curColor = nullptr; dk::Image* curDepth = nullptr; int curW = W, curH = H;

void bindTarget(dk::Image* color, dk::Image* depthImg, int w, int h) {
    curColor = color; curDepth = depthImg; curW = w; curH = h;
    dk::ImageView cv{ *color };
    if (depthImg) { dk::ImageView dv{ *depthImg }; cmd.bindRenderTargets(&cv, &dv); }
    else cmd.bindRenderTargets(&cv);
    cmd.setViewports(0, { { 0.f, 0.f, float(w), float(h), 0.f, 1.f } });
    cmd.setScissors(0, { { 0, 0, u32(w), u32(h) } });
}

// Почати малювання в ціль: очистити, намалювати під інтерфейсом (шейдерний фон), далі — NanoVG розміром vw×vh
void beginPass(dk::Image* color, dk::Image* depthImg, int w, int h, const std::function<void()>& under, float vw, float vh, float ratio, float clearA = 1.f) {
    cmdMem.begin(cmd);
    cmd.barrier(DkBarrier_Full, DkInvalidateFlags_Image);     // прохід може читати текстуру, намальовану щойно попереднім
    bindTarget(color, depthImg, w, h);
    cmd.clearColor(0, DkColorMask_RGBA, 0.f, 0.f, 0.f, clearA);
    if (depthImg) cmd.clearDepthStencil(true, 1.f, 0xFF, 0);
    if (under) under();
    queue.submitCommands(cmdMem.end(cmd));
    nvgBeginFrame(vg, vw, vh, ratio);
}

void initImage(dk::Image& img, CMemPool::Handle& mem, int w, int h, DkImageFormat fmt, u32 flags) {
    dk::ImageLayout layout;
    dk::ImageLayoutMaker{ *dev }.setFlags(flags).setFormat(fmt).setDimensions(w, h).initialize(layout);
    mem = poolImages->allocate(layout.getSize(), layout.getAlignment());
    img.initialize(layout, mem.getMemBlock(), mem.getOffset());
}

// Прочитати поточну ціль у rgba W×H, рядки знизу вгору: так їх чекають Bridge і кадр фону для екрана блокування (lock_bg.hpp)
void readTarget(uint8_t* out) {
    const size_t bytes = size_t(curW) * curH * 4;
    CMemPool::Handle buf = poolData->allocate(u32(bytes), DK_IMAGE_LINEAR_STRIDE_ALIGNMENT);
    if (!buf) { memset(out, 0, size_t(W) * H * 4); return; }
    cmdMem.begin(cmd);
    dk::ImageView view{ *curColor };
    cmd.copyImageToBuffer(view, { 0, 0, 0, u32(curW), u32(curH), 1 }, { buf.getGpuAddr(), 0, 0 });
    queue.submitCommands(cmdMem.end(cmd));
    queue.waitIdle();
    const uint8_t* px = (const uint8_t*)buf.getCpuAddr();
    for (int y = 0; y < H; ++y) {
        const int sy = (2 * y + 1) * curH / (2 * H);
        const uint8_t* row = px + size_t(sy) * curW * 4;
        uint8_t* dst = out + size_t(H - 1 - y) * W * 4;
        if (curW == W) memcpy(dst, row, size_t(W) * 4);
        else for (int x = 0; x < W; ++x) memcpy(dst + 4 * x, row + 4 * ((2 * x + 1) * curW / (2 * W)), 4);
    }
    buf.destroy();
}

// Прихований кадр (кадр фону для екрана блокування): окрема ціль 1280×720, без показу
int hiddenId = 0;
dk::Image hiddenDepth; CMemPool::Handle hiddenDepthMem;
}

bool init() {
    sys::startupMark("device");                               // пристрій і буфери кадру
    dev.emplace(dk::DeviceMaker{}.create());
    queue = dk::QueueMaker{ *dev }.setFlags(DkQueueFlags_Graphics).create();
    poolImages.emplace(*dev, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, 16 << 20);
    poolCode.emplace(*dev, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code, 1 << 20);
    poolData.emplace(*dev, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, 4 << 20);
    cmd = dk::CmdBufMaker{ *dev }.create();
    if (!cmdMem.allocate(*poolData, 0x10000)) return false;

    initImage(depth, depthMem, FBW, FBH, DkImageFormat_Z24S8, DkImageFlags_UsageRender | DkImageFlags_HwCompression);
    std::array<DkImage const*, NUM_FB> fbs{};
    for (int i = 0; i < NUM_FB; i++) {
        initImage(fb[i], fbMem[i], FBW, FBH, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression);
        fbs[i] = &fb[i];
    }
    swapchain = dk::SwapchainMaker{ *dev, nwindowGetDefault(), fbs }.create();
    if (!swapchain) return false;
    resizePending = true;

    renderer.emplace(*dev, queue, *poolImages, *poolCode, *poolData);
    vg = nvgCreateDk(&*renderer, NVG_ANTIALIAS | NVG_STENCIL_STROKES);
    if (!vg) return false;
    sys::startupMark("nanovg");                               // NanoVG і його шейдери (готові .dksh з romfs)
    { char arena[200]; gfxArenaDescribe(arena, sizeof arena); sys::log("gfx: arena %lu MB after init (%s)", (unsigned long)(gfxArenaMapped() >> 20), arena); }
    return loadFonts();
}

void topoForget();                                            // ресурси «Топографії» (нижче): шейдери, буфер, карти

void shutdown() {
    if (queue) queue.waitIdle();
    // Усе, що тримає шматки пулів, — звільнити, поки пули живі: інакше їх нищить уже знищений пул (той, хто перезапускає графіку)
    topoForget();
    cmdMem.~CCmdMemRing(); new (&cmdMem) CCmdMemRing<NUM_FB + 1>();
    hiddenId = 0;
    if (vg) nvgDeleteDk(vg);
    vg = nullptr;
    renderer.reset();
    swapchain = {};
    for (auto& m : fbMem) m.destroy();
    depthMem.destroy(); hiddenDepthMem.destroy();
    cmd = {};
    poolData.reset(); poolCode.reset(); poolImages.reset();
    queue = {};
    dev.reset();
}

bool ready() { return vg != nullptr; }

// Відпустити відеокарту цілком: пристрій, черга, пули, кадрові буфери, NanoVG — і віддати їхні сторінки системі
void release() {
    if (!vg) return;
    const u64 t0 = armGetSystemTick();
    shutdown();
    const u64 freed = gfxArenaRelease();
    generation++;                                             // усі наявні картинки тепер порожні
    sys::log("gfx: released %lu MB in %d ms (generation %u)", (unsigned long)(freed >> 20),
             int(armTicksToNs(armGetSystemTick() - t0) / 1'000'000ULL), unsigned(generation));
}
bool acquire() {
    if (vg) return true;
    const u64 t0 = armGetSystemTick();
    const bool ok = init();
    sys::log("gfx: acquired %s in %d ms", ok ? "ok" : "FAILED", int(armTicksToNs(armGetSystemTick() - t0) / 1'000'000ULL));
    return ok;
}
void setDocked(bool value) { if (value != docked) { docked = value; resizePending = true; } }
void setUnderlay(std::function<void()> f) { g_underlay = std::move(f); }
void hideUnderlay(bool on) { g_underlayHidden = on; }

void beginFrame() {
    if (resizePending && swapchain) {
        resizePending = false;
        pixelW = docked ? FBW : W; pixelH = docked ? FBH : H;
        swapchain.setCrop(0, 0, pixelW, pixelH);
        sys::log("UI surface %dx%d (deko3d)", pixelW, pixelH);
    }
    slot = swapchain ? queue.acquireImage(swapchain) : -1;
    beginPass(&fb[slot < 0 ? 0 : slot], &depth, pixelW, pixelH, g_underlayHidden ? nullptr : g_underlay, W, H, float(pixelW) / W);   // без ланцюжка кадрів — у нікуди, не падаємо
}

void endFrame(bool capture) {
    nvgEndFrame(vg);
    if (capture) {
        bridge::Bytes pixels(W * H * 4);
        readTarget(pixels.data());                            // Bridge чекає RGBA W×H, рядки знизу вгору
        bridge::screenshot(std::move(pixels));
    }
    if (slot >= 0) queue.presentImage(swapchain, slot);
    slot = -1;
}

void finishFrame() { if (queue) queue.waitIdle(); }

void beginHidden() {
    if (!hiddenId) {
        hiddenId = renderer->CreateRenderTexture(W, H, DkImageFormat_RGBA8_Unorm, 0);
        initImage(hiddenDepth, hiddenDepthMem, W, H, DkImageFormat_Z24S8, DkImageFlags_UsageRender);
    }
    beginPass(renderer->GetImage(hiddenId), &hiddenDepth, W, H, g_underlayHidden ? nullptr : g_underlay, W, H, 1.f);
}

void endHidden(std::vector<uint8_t>& rgba) {
    nvgEndFrame(vg);
    rgba.resize(size_t(W) * H * 4);
    readTarget(rgba.data());
}

// ---------- фон «Топографія» шейдером ----------
// «Карту висот» (шум) рахуємо рідко, у половинній роздільності і смужками по кілька рядків за кадр; на екран щокадру
// йде дешевий шейдер ліній з двох карт і плавного переходу між ними. Шейдери — source/dk/shaders/topo_*.glsl.
namespace {
constexpr int FW = 640, FH = 360;
constexpr float TOPO_STEP = .5f;
CShader topoVs, topoFieldFs, topoLinesFs;
CMemPool::Handle topoUbo;
int topoTex[3] = {};
bool topoFailed = false, topoReady = false;
int topoA = 0, topoB = 1, topoN = 2, topoRows = 0;
float topoT0 = -1e9f;

bool topoInit() {
    if (topoFailed) return false;
    if (topoReady) return true;
    bool ok = topoVs.load(*poolCode, "romfs:/shaders/topo_vsh.dksh") && topoFieldFs.load(*poolCode, "romfs:/shaders/topo_field_fsh.dksh") &&
              topoLinesFs.load(*poolCode, "romfs:/shaders/topo_lines_fsh.dksh");
    if (ok) {
        topoUbo = poolData->allocate(256, DK_UNIFORM_BUF_ALIGNMENT);
        // 32-бітні числа: з 16-бітними на пологих ділянках висота мінялась від пікселя до пікселя менше, ніж крок точності,
        // і лінії рвались на пунктир
        for (int& t : topoTex) { t = renderer->CreateRenderTexture(FW, FH, DkImageFormat_R32_Float, 0); ok = ok && t; }
    }
    if (!ok || !topoUbo) { topoFailed = true; sys::log("topo: shaders unavailable"); return false; }   // фон тоді — суцільний колір (bg.cpp)
    topoReady = true; topoT0 = -1e9f;
    return true;
}

void topoState() {
    cmd.bindColorState(dk::ColorState{});                     // без змішування
    cmd.bindColorWriteState(dk::ColorWriteState{});
    cmd.bindRasterizerState(dk::RasterizerState{}.setCullMode(DkFace_None));
    cmd.bindDepthStencilState(dk::DepthStencilState{}.setDepthTestEnable(false).setDepthWriteEnable(false));
    cmd.bindVtxAttribState({});
    cmd.bindVtxBufferState({});
}

// Рядки [from, to) карти висот на мить t; потім знову ціль кадру (bindTarget її cur* не міняли — тут їх не чіпаємо)
void fieldRows(int tex, float t, int from, int to) {
    if (from >= to) return;
    dk::ImageView fv{ *renderer->GetImage(topoTex[tex]) };
    cmd.bindRenderTargets(&fv);
    cmd.setViewports(0, { { 0.f, 0.f, float(FW), float(FH), 0.f, 1.f } });
    cmd.setScissors(0, { { 0, u32(FH - to), u32(FW), u32(to - from) } });   // рядки рахуємо знизу: смужки йдуть так само, як шум у шейдері
    topoState();
    cmd.bindShaders(DkStageFlag_GraphicsMask, { topoVs, topoFieldFs });
    const float params[4] = { t, 0, 0, 0 };
    cmd.pushConstants(topoUbo.getGpuAddr(), topoUbo.getSize(), 0, sizeof params, params);
    cmd.bindUniformBuffer(DkStage_Fragment, 0, topoUbo.getGpuAddr(), topoUbo.getSize());
    cmd.draw(DkPrimitive_Triangles, 3, 1, 0, 0);
    bindTarget(curColor, curDepth, curW, curH);
}

void topoLines(float t, float k) {
    cmd.barrier(DkBarrier_Fragments, DkInvalidateFlags_Image);   // усі карти, записані до цього, — дописані (один бар'єр на кадр)
    topoState();
    cmd.bindShaders(DkStageFlag_GraphicsMask, { topoVs, topoLinesFs });
    const float params[4] = { t, k, 0, 0 };
    cmd.pushConstants(topoUbo.getGpuAddr(), topoUbo.getSize(), 0, sizeof params, params);
    cmd.bindUniformBuffer(DkStage_Fragment, 0, topoUbo.getGpuAddr(), topoUbo.getSize());
    const DkResHandle a = renderer->TextureHandle(cmd, topoTex[topoA], 0), b = renderer->TextureHandle(cmd, topoTex[topoB], 0);
    cmd.bindTextures(DkStage_Fragment, 0, { a, b });
    cmd.draw(DkPrimitive_Triangles, 3, 1, 0, 0);
}
}

void drawTopoRaw(float t) {
    if (!topoInit()) return;
    fieldRows(topoA, t, 0, FH);
    topoLines(t, 0);                                          // k = 0 — лише карта A
    topoT0 = -1e9f;                                           // карту зайняли — живий фон порахує свої заново
}

void drawTopo(float t) {
    if (!topoInit()) return;
    if (t < topoT0 || t >= topoT0 + 2 * TOPO_STEP) {          // перший кадр або стрибок часу
        topoT0 = t; topoRows = 0;
        fieldRows(topoA, t, 0, FH);
        fieldRows(topoB, t + TOPO_STEP, 0, FH);
    } else if (t >= topoT0 + TOPO_STEP) {                     // дійшли до B: далі перехід B → N
        fieldRows(topoN, topoT0 + 2 * TOPO_STEP, topoRows, FH);
        const int free = topoA;
        topoA = topoB; topoB = topoN; topoN = free;
        topoT0 += TOPO_STEP; topoRows = 0;
    }
    const float k = std::clamp((t - topoT0) / TOPO_STEP, 0.f, 1.f);
    const int rows = std::min(FH, int(std::ceil(k * 1.1f * FH)));
    fieldRows(topoN, topoT0 + 2 * TOPO_STEP, topoRows, rows);
    topoRows = std::max(topoRows, rows);
    topoLines(t, k);
}

bool topoAvailable() { return !topoFailed; }

void topoForget() {
    topoVs.~CShader(); new (&topoVs) CShader();
    topoFieldFs.~CShader(); new (&topoFieldFs) CShader();
    topoLinesFs.~CShader(); new (&topoLinesFs) CShader();
    topoUbo.destroy();
    for (int& t : topoTex) t = 0;                             // це текстури рендерера — зникнуть разом з ним
    topoReady = false; topoFailed = false; topoT0 = -1e9f;
}

// ---------- мініатюра в окрему текстуру ----------
Image renderThumb(int tw, int th, const std::function<void()>& under, const std::function<void()>& draw, bool transparent) {
    if (!vg || tw <= 0 || th <= 0) return {};
    const int id = renderer->CreateRenderTexture(tw, th, DkImageFormat_RGBA8_Unorm, transparent ? NVG_IMAGE_PREMULTIPLIED : 0);
    if (!id) return {};
    dk::Image thumbDepth; CMemPool::Handle thumbDepthMem;
    initImage(thumbDepth, thumbDepthMem, tw, th, DkImageFormat_Z24S8, DkImageFlags_UsageRender);   // трафарет — NanoVG без нього не заповнить складні контури
    beginPass(renderer->GetImage(id), &thumbDepth, tw, th, under, float(tw), float(th), 1.f, transparent ? 0.f : 1.f);
    nvgScale(vg, float(tw) / W, float(th) / H);
    if (draw) draw();
    nvgEndFrame(vg);
    queue.waitIdle();                                         // далі глибина цієї мініатюри вже не потрібна
    thumbDepthMem.destroy();
    Image img; img.id = id; img.w = tw; img.h = th; img.gen = generation;           // рядок 0 — верх, як у картинок: перевертати не треба
    return img;
}

} // namespace gfx
