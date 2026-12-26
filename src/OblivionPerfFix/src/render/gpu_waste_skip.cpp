// Graphics card work that changes nothing in the picture, switched off through the engine's own console variables (S-046).
// Every key is 0 by default, live, and puts the game's exact value and priority back at 0 (core/held_cvar.h has the rules: held
// at the variable's own priority, only while it reads the game's own value, set again if the game applies its settings).
// All variables are written on the game thread, once per frame at the frame-rate cap (NpcCreationPacing's hook, so the keys
// need it on at start-up). A variable missing in another game version: that key does nothing, the others go on.
//
//  LandscapeRtRefitSkip=1   r.RayTracing.Geometry.Landscape.LODsUpdateEveryFrame 0 -> -1 (Epic's "none", an official value from UE
//                           5.6 on): the nearest ground sections are refitted for ray tracing when something they are made from
//                           changed, no longer every frame. render/ground_refit.cpp adds the one check Epic's code lacks (the
//                           neighbours' levels); without it in place the variable is not touched. With ray tracing off the
//                           engine never gets there and the key has nothing to do.
//  EngineAsyncComputeOff=1  r.RDG.AsyncCompute 1 -> 0 while Lumen traces with ray generation shaders: then nothing but empty access
//                           passes and Nanite's page work goes to the async compute queue, and each trip costs a fork and a join of
//                           the queues. (With TSR, some of its passes too: moved as well.) Software Lumen and inline ray tracing do use that queue for real work: the game's value.
//                           Frame generation has a queue of its own, which this variable does not touch.
//  SkyCaptureSpread=1       ...TimeSlice.SkyCloudCubeFacePerFrame 6 -> 1: the real-time sky capture draws one face per frame and
//                           pass, not six (Epic's own steps; 22 frames per cube instead of 12). Set in the middle of a cube, that
//                           one cube is uneven until the next (22 frames); it happens when the key is switched, not in play.
#include "held_cvar.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

constexpr char kTag[] = "gpukeys";
HeldCvar g_faces{L"r.SkyLight.RealTimeReflectionCapture.TimeSlice.SkyCloudCubeFacePerFrame", kTag, 6, false, true};
HeldCvar g_ground{L"r.RayTracing.Geometry.Landscape.LODsUpdateEveryFrame", kTag, 0, false, false};
HeldCvar g_async{L"r.RDG.AsyncCompute", kTag, 1, false, true};
HeldCvar g_lumenRt{L"r.Lumen.HardwareRayTracing", kTag, 1, false, true};               // read only
HeldCvar g_lumenInline{L"r.Lumen.HardwareRayTracing.Inline", kTag, 1, false, true};    // read only
HeldCvar* const kAll[] = {&g_faces, &g_ground, &g_async, &g_lumenRt, &g_lumenInline};

constexpr int kFindTries = 20000;        // game-thread frames in which a variable not there yet is asked for
constexpr unsigned kLookEvery = 16;      // frames between looks at settled variables

struct Keys { int sky, ground, async; };
std::atomic<int> g_sky{0}, g_groundKey{0}, g_asyncKey{0};
std::atomic<bool> g_warm{false}, g_groundReady{false};
unsigned g_frame = 0;
int g_findTries = 0;
bool g_fault = false;
Keys g_seen{};                           // as last applied

// Lumen::UseHardwareRayTracing(const FSceneViewFamily&) (exe+0x1F4ABD0): IsRayTracingEnabled(), then GRHISupportsInlineRayTracing,
// or GRHISupportsRayTracing and GRHISupportsRayTracingShaders, then r.Lumen.HardwareRayTracing.
constexpr char kLumenRt[] =
    "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 84 C0 74 ?? 80 3D ?? ?? ?? ?? 00 75 ?? 80 3D ?? ?? ?? ?? 00 74 ?? 80 3D ?? ?? ?? ?? 00 "
    "74 ?? 48 89 7C 24 30 48 8B 3D ?? ?? ?? ?? E8";
struct LumenRt {
    bool (*enabled)(void*) = nullptr;
    const uint8_t *inlineRays = nullptr, *rays = nullptr, *rayShaders = nullptr;
};
LumenRt g_rt;
std::atomic<int> g_rtState{0};           // 0 not looked for, 1 found, 2 not found

bool FindLumenRt(const GameModule& game, LumenRt* out)
{
    const auto hits = FindAll(game.text, ParsePattern(kLumenRt));
    if (hits.size() != 1) return false;
    const uint8_t* const f = hits[0];
    LumenRt r;
    const uint8_t* const enabled = RipTarget(f + 9, 1, 5);
    r.enabled = reinterpret_cast<bool (*)(void*)>(const_cast<uint8_t*>(enabled));
    r.inlineRays = RipTarget(f + 18, 2, 7);
    r.rays = RipTarget(f + 27, 2, 7);
    r.rayShaders = RipTarget(f + 36, 2, 7);
    if (!game.text.Contains(enabled) || !game.data.Contains(r.inlineRays) || !game.data.Contains(r.rays) || !game.data.Contains(r.rayShaders))
        return false;
    *out = r;
    return true;
}

// Does Lumen trace with ray generation shaders now? No: software, inline ray tracing, or not known.
bool LumenUsesRayShaders()
{
    if (g_rtState.load(std::memory_order_acquire) != 1 || !g_lumenRt.c || !g_lumenInline.c) return false;
    if (!g_rt.enabled(nullptr) || g_lumenRt.Value() == 0) return false;
    if (*g_rt.inlineRays && g_lumenInline.Value() != 0) return false;
    return *g_rt.rays && *g_rt.rayShaders;
}

// Those not found yet are asked for again every frame, for a while; the keys whose variables are there work meanwhile.
void FindVars()
{
    if (g_findTries > kFindTries) return;
    void** const slot = SeparableSkinConsoleManager();
    void* const manager = slot ? *slot : nullptr;
    bool all = true;
    for (HeldCvar* v : kAll) all = (v->Find(manager) || v->dead) && all;
    if (all) {
        g_findTries = kFindTries + 1;
        return;
    }
    if (++g_findTries <= kFindTries) return;
    for (HeldCvar* v : kAll)
        if (!v->c && !v->dead) Log("[%s] %ls not found: the key that needs it does nothing", kTag, v->name);
}

void Apply(const Keys& key)
{
    const bool look = ++g_frame % kLookEvery == 0;
    // settled variables are looked at every 16th frame; a changed wish is applied at once
    const auto step = [look](HeldCvar& v, bool want, double value, bool quiet) {
        if (want == v.ours && !look && (!want || HeldCvar::Same(v.target, value))) return;
        if (!want && !v.ours) return;
        if (want && !v.ours && !look && (v.leftAlone || v.failures)) return;
        v.Step(want, value, quiet);
    };
    bool faces = key.sky == 1, quiet = false, ground = key.ground != 0 && g_groundReady.load(std::memory_order_acquire), async = false;
    // asked every 16th frame while held
    if (key.async == 1) async = !look && g_async.ours ? true : LumenUsesRayShaders();
    step(g_faces, faces, 1, quiet);
    step(g_ground, ground, -1, false);
    step(g_async, async, 0, false);
}

Keys Now()
{
    return {g_sky.load(std::memory_order_relaxed), g_groundKey.load(std::memory_order_relaxed), g_asyncKey.load(std::memory_order_relaxed)};
}

}  // namespace

// Monitor thread, once per second: the keys. Pattern searches run here, never on the game thread.
void SetGpuWasteSkip(int skyCaptureSpread, int landscapeRtRefitSkip, int engineAsyncComputeOff)
{
    constexpr int kSkyMax = 1, kGroundMax = 1, kAsyncMax = 1;
    const auto clamp = [](int v, int hi) { return v < 0 ? 0 : v > hi ? 1 : v; };
    const Keys key{clamp(skyCaptureSpread, kSkyMax), clamp(landscapeRtRefitSkip, kGroundMax), clamp(engineAsyncComputeOff, kAsyncMax)};
    if (key.sky || key.ground || key.async) {
        if (!g_warm.load(std::memory_order_relaxed)) {
            SeparableSkinConsoleManager();
            g_warm.store(true, std::memory_order_release);
            if (!NpcPacingCapHooked())
                Log("[%s] SkyCaptureSpread, LandscapeRtRefitSkip and EngineAsyncComputeOff need NpcCreationPacing (on when the game starts): nothing is changed", kTag);
        }
    }
    if (key.async && g_rtState.load(std::memory_order_relaxed) == 0) {
        const bool ok = FindLumenRt(Game(), &g_rt);
        if (!ok) Log("[%s] Lumen's hardware ray tracing question not found: EngineAsyncComputeOff does nothing", kTag);
        g_rtState.store(ok ? 1 : 2, std::memory_order_release);
    }
    g_groundReady.store(SetGroundRefit(key.ground), std::memory_order_release);
    g_sky = key.sky;
    g_groundKey = key.ground;
    g_asyncKey = key.async;
}

// Game thread, every frame, after the frame-rate cap's wait.
void GpuWasteSkipFrame()
{
    const Keys key = Now();
    if (!key.sky && !key.ground && !key.async && !g_faces.ours && !g_ground.ours && !g_async.ours && memcmp(&key, &g_seen, sizeof key) == 0) return;
    if (g_fault || !g_warm.load(std::memory_order_acquire)) return;
    __try {
        FindVars();
        Apply(key);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_fault = true;
        Log("[%s] fault while setting a console variable: SkyCaptureSpread, LandscapeRtRefitSkip and EngineAsyncComputeOff do nothing until the next start", kTag);
        return;
    }
    if (memcmp(&key, &g_seen, sizeof key) != 0) {
        g_seen = key;
        Log("[%s] SkyCaptureSpread=%d LandscapeRtRefitSkip=%d EngineAsyncComputeOff=%d", kTag, key.sky, key.ground, key.async);
    }
}

// Monitor thread, with the periodic statistics (none while every key is 0): what is in effect now.
void LogGpuWasteSkipStats()
{
    if (!g_warm.load() || !(g_sky || g_groundKey || g_asyncKey)) return;
    Log("[%s] in effect: sky faces %s, ground refits %s, async compute queue %s; sets %u %u %u", kTag, g_faces.ours ? "1" : "game's",
        g_ground.ours ? "only after a change" : "game's", g_async.ours ? "off" : "game's", g_faces.sets, g_ground.sets, g_async.sets);
    LogGroundRefitStats();
}

// ---- self-test ----
int GpuWasteSkipNamesInGame()            // how many of the five names the exe holds (exactly once each)
{
    int found = 0;
    for (const HeldCvar* v : kAll) found += HeldCvarNameInGame(v->name);
    return found;
}
bool HeldCvarNameInGame(const wchar_t* name)
{
    const GameModule& game = Game();
    const size_t n = (wcslen(name) + 1) * sizeof(wchar_t);
    int copies = 0;
    for (const uint8_t* p = game.rdata.begin; p + n <= game.rdata.end; p += 2)
        if (memcmp(p, name, n) == 0) ++copies;
    return copies == 1;
}
bool GpuWasteSkipFindLumenRt(const GameModule& game, uint32_t out[4])
{
    LumenRt r;
    if (!FindLumenRt(game, &r)) return false;
    out[0] = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(r.enabled) - game.base);
    out[1] = static_cast<uint32_t>(r.inlineRays - game.base);
    out[2] = static_cast<uint32_t>(r.rays - game.base);
    out[3] = static_cast<uint32_t>(r.rayShaders - game.base);
    return true;
}
// vars: five fake variables in kAll's order (null: everything back to the start); rt3: the fake answers for Lumen's question
void GpuWasteSkipTestSetup(void* const vars[5], bool (*enabled)(void*), const uint8_t* rt3)
{
    int i = 0;
    for (HeldCvar* v : kAll) {
        *v = HeldCvar{v->name, v->tag, v->stock, v->isFloat, v->renderThreadSafe};
        v->c = vars ? vars[i] : nullptr;
        ++i;
    }
    g_rt = LumenRt{};
    if (rt3) g_rt = LumenRt{enabled, rt3, rt3 + 1, rt3 + 2};
    g_rtState = rt3 ? 1 : 0;
    g_warm = vars != nullptr;
    g_fault = false;
    g_findTries = 0;
    g_frame = 0;
    g_seen = Keys{};
    g_sky = g_groundKey = g_asyncKey = 0;
    g_groundReady = false;
}
// the keys without the ground's code (nothing is installed in a test); ready = what its install would have answered
void GpuWasteSkipTestKeys(int sky, int ground, int async, bool ready)
{
    g_sky = sky;
    g_groundKey = ground;
    g_asyncKey = async;
    g_groundReady = ready;
}
void GpuWasteSkipTestFrame() { GpuWasteSkipFrame(); }  // the real one; a variable set to null above stays missing (no manager in a test)

}  // namespace opf
