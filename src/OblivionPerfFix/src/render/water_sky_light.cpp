// WaterReflectionSkyLight (waterhaze 2026-12-26, S-153 / S-157; a part of WaterReflectionRayTraced, off by default): what the ray traced
// water shows is lit by the sky at the place where the ray hits.
//
// The cause. With hardware ray tracing at the game's middle lighting mode (r.Lumen.HardwareRayTracing.LightingMode 2) a ray hit gets the
// sun, and for the light of the sky and of the surroundings what Lumen has stored on that surface. For small far things that is too
// little: under clouds pale boulders on a slope, 184 and 207 m away, had 0.84 and 0.85 of the light of the grass around them (should be 0.95 and
// 1.06; haze from 40 m). The haze's start does nothing for them. Why is not
// settled: stored light made to reach small things too did not change them, and they lost a little when all stored light was taken away.
//
// The change (2026-12-26, run dark4, the same boulders: 0.97 and 1.02; the light moved a little too much between that run's two pictures with
// this key under clouds, 2.2 grey levels at a limit of 2.0, so take it as a hint). The engine's own mode 3 gives a hit the sky's light by the way its surface looks, instead of the stored light. The number is one
// per dispatch of the reflection tracer (DispatchRayGenOrComputeShader asks Lumen::GetHardwareRayTracingLightingMode once and hands the
// answer to the shader), so this one call goes to a stub of ours. It asks the game's function and turns a 2 into a 3, but only between a
// ray traced water pass's set-up (WaterSkyLightPass, called by ParamHook in water_reflection_fog.cpp before every reflection pass) and the
// next pass. The player's setting, its variable and the function's other callers are not touched; every other pass gets the game's answer.
// The mode is only ever raised from 2: at 3 there is nothing to do, at 0 and 1 the tracer has no pass that lights hits like this.
// Epic made the sky's light at a hit a switch of its own in Unreal Engine 5.5 (r.Lumen.HardwareRayTracing.HitLighting.Skylight).
//
// The price: that sky light knows no shade. What lies under cover (a bridge from below, a forest's floor) gets it too and comes out paler
// than it is: in the same run the trees round a swamp pond by 6.5 grey levels of 255 on average (error with the haze alone 2.2), a bridge's
// two arches from below by 8 and 14. Over the whole bridge it was no nearer to right (5.7 against 5.6), at a river nearer (6.6 against 8.9).
// Hence a key of its own, off by default.
//
// Never indoors: the water's pass is the game's there (Indoors in water_reflection_fog.cpp). And never in a scene without a sky light: the
// stored light would be gone with nothing in its place. The engine's own question is asked (Lumen::ShouldHandleSkyLight: the scene has one, it
// has its picture, the show flag).
//
// Put into the game at start-up when the water is ray traced then (render/water_far_start.cpp), whatever the key says; then live both ways.
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// call Lumen::GetHardwareRayTracingLightingMode(View, bLumenGIEnabled); mov [Parameters.NearFieldLightingMode],eax; call UseReflectionCapturesForHitLighting;
// movzx eax,al; mov [..UseReflectionCaptures],eax; call GetFarFieldBias; movss [..FarFieldBias],xmm0
constexpr char kModeCall[] = "E8 ?? ?? ?? ?? 41 89 86 8C 02 00 00 E8 ?? ?? ?? ?? 0F B6 C0 41 89 86 90 02 00 00 E8 ?? ?? ?? ?? F3 41 0F 11 86 94 02 00 00";
// ... and 2Ch bytes on, in the same block, the far height's read (kFarHeight in water_reflection_fog.cpp; its address may be ours already)
constexpr char kFarRead[] = "48 8B 05 ?? ?? ?? ?? 0F 14 C6 F3 0F 10 48 04 F2 41 0F 11 86 B0 02 00 00";
constexpr size_t kFarReadAt = 0x2C, kFarReadSize = 24;
// the function: 3 without Lumen's global light, ...
constexpr char kModeHead[] = "40 57 48 83 EC 20 48 8B F9 84 D2 75 0B B8 03 00 00 00 48 83 C4 20 5F C3 48 89 5C 24 30 48 89 74 24 38 48 8B 35";
// ... else the setting, held between 0 and 3
constexpr char kModeEnd[] = "B8 03 00 00 00 3B C8 0F 4C C1 85 C0 0F 4F D8";
constexpr size_t kModeSize = 0xA0;
// Lumen::ShouldHandleSkyLight(scene, family): the scene's sky light, its texture or its live capture, the show flag, the feature level
constexpr char kSkyAsk[] = "48 83 EC 28 48 8B 81 ?? ?? 00 00 48 85 C0 74 ?? 48 83 78 08 00 75 09 80 B8 ?? ?? 00 00 00 74 ?? F7 42 34 00 00 00 08 74 ?? 83 79 08 03 7C";
constexpr uint32_t kViewFamily = 0x10, kFamilyScene = 0x28;

constexpr uint32_t kSunAndStored = 2, kSunAndSky = 3;  // Lumen::EHardwareRayTracingLightingMode

using ModeFn = uint32_t (*)(const uint8_t* view, bool lumenGi);
using SkyFn = bool (*)(const uint8_t* scene, const uint8_t* family);

ModeFn g_mode = nullptr;      // the game's
SkyFn g_sky = nullptr;        // the game's
bool g_installed = false;
std::atomic<bool> g_on{false};
bool g_now = false;           // render thread: the running reflection pass is a ray traced water pass that is to have the sky's light
std::atomic<uint64_t> s_raised{0}, s_other{0}, s_noSky{0};
std::atomic<uint32_t> s_otherMode{0};

template <class T> T At(const void* p, size_t off)
{
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
    return v;
}

// in place of the tracer's question for the lighting mode
uint32_t ModeHook(const uint8_t* view, bool lumenGi)
{
    const uint32_t mode = g_mode(view, lumenGi);
    if (!g_now) return mode;
    if (mode == kSunAndStored) {
        s_raised.fetch_add(1, std::memory_order_relaxed);
        return kSunAndSky;
    }
    s_otherMode.store(mode, std::memory_order_relaxed);
    s_other.fetch_add(1, std::memory_order_relaxed);
    return mode;
}

}  // namespace

const char* WaterSkyLightFind(const GameModule& game, WaterSkyLightSites* out)
{
    const auto calls = FindAll(game.text, ParsePattern(kModeCall));
    if (calls.size() != 1) return "the reflection tracer's question for the lighting mode not found";
    uint8_t* const call = calls[0];
    if (!game.text.Contains(call + kFarReadAt + kFarReadSize) || FindAll({call + kFarReadAt, call + kFarReadAt + kFarReadSize}, ParsePattern(kFarRead)).size() != 1)
        return "the reflection tracer's parameters are not in the known order";
    uint8_t* const mode = RipTarget(call, 1, 5);
    if (!game.text.Contains(mode) || !game.text.Contains(mode + kModeSize)) return "the lighting mode's function is not in the game's code";
    const auto head = FindAll({mode, mode + kModeSize}, ParsePattern(kModeHead)), end = FindAll({mode, mode + kModeSize}, ParsePattern(kModeEnd));
    if (head.size() != 1 || head[0] != mode || end.size() != 1) return "the lighting mode's function is not as known";
    const auto sky = FindAll(game.text, ParsePattern(kSkyAsk));
    if (sky.size() != 1) return "the engine's question for a sky light not found";
    *out = {call, mode, sky[0]};
    return nullptr;
}

bool InstallWaterSkyLight(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[waterfog] %s: WaterReflectionSkyLight unavailable", why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    WaterSkyLightSites s;
    if (const char* const why = WaterSkyLightFind(Game(), &s)) return fail(why);
    uint8_t* const stub = AllocNearGame(16);
    if (!stub) return fail("no free memory near the game's code");
    const uint8_t code[] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [the next 8 bytes]
    void* const hook = reinterpret_cast<void*>(&ModeHook);
    memcpy(stub, code, sizeof code);
    memcpy(stub + sizeof code, &hook, sizeof hook);
    DWORD old;
    if (!VirtualProtect(stub, 16, PAGE_EXECUTE_READ, &old)) { FreeOwnCode(stub); return fail("the stub's protection"); }
    FlushInstructionCache(GetCurrentProcess(), stub, 16);
    const int64_t rel = stub - (s.call + 5);
    if (rel != static_cast<int32_t>(rel)) { FreeOwnCode(stub); return fail("the stub is out of reach"); }
    uint8_t patch[5] = {0xE8};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    g_mode = reinterpret_cast<ModeFn>(s.mode);
    g_sky = reinterpret_cast<SkyFn>(s.skyAsk);
    if (!WriteCode(s.call, patch)) { FreeOwnCode(stub); return fail("could not patch the question for the lighting mode"); }
    g_installed = true;
    Log("[waterfog] the reflection tracer's question for the lighting mode exe+0x%X (exe+0x%X), for a sky light exe+0x%X: installed for WaterReflectionSkyLight",
        static_cast<unsigned>(s.call - Game().base), static_cast<unsigned>(s.mode - Game().base), static_cast<unsigned>(s.skyAsk - Game().base));
    return true;
}

// Monitor thread, once a second
void SetWaterSkyLight(bool on)
{
    if (!g_installed || g_on.exchange(on) == on) return;
    Log("[waterfog] WaterReflectionSkyLight=%d: %s", on ? 1 : 0,
        on ? "what the ray traced water shows gets the sky's light where the ray hits (while the game's lighting mode is 2, outdoors)"
           : "what the ray traced water shows has the light Lumen stored there, as the game");
}

// Render thread, before every reflection pass (ParamHook). hits: this pass is the water's, outdoors, and its ray hits stand
void WaterSkyLightPass(bool hits, const uint8_t* view)
{
    g_now = false;
    if (!hits || !g_installed || !g_on.load(std::memory_order_relaxed)) return;
    const uint8_t* const family = At<const uint8_t*>(view, kViewFamily);
    const uint8_t* const scene = family ? At<const uint8_t*>(family, kFamilyScene) : nullptr;
    if (!scene || !g_sky(scene, family)) {
        s_noSky.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_now = true;
}

void LogWaterSkyLightStats()
{
    const uint64_t raised = s_raised.exchange(0), other = s_other.exchange(0), noSky = s_noSky.exchange(0);
    if (raised || other || noSky)
        Log("[waterfog] sky light at the water's ray hits since the last report: %llu dispatches lit so, %llu left because the game's lighting mode was not 2 (last: %u), %llu water passes left because the scene has no sky light",
            raised, other, s_otherMode.load(), noSky);
}

// ---- self-test of the caller (ParamHook, in WaterReflectionRangeTestLogic): which passes it names as the water's, with the real function above ----
static const uint8_t* s_testScene = nullptr;

void WaterSkyLightTestOn(bool on)
{
    if (g_installed == on) return;  // installed for real: hands off
    g_sky = on ? static_cast<SkyFn>([](const uint8_t* scene, const uint8_t*) { s_testScene = scene; return true; }) : nullptr;
    g_installed = on;
    g_on = on;
    g_now = false;
    s_raised = s_other = s_noSky = 0;
}

const uint8_t* WaterSkyLightTestScene() { return g_now ? s_testScene : nullptr; }

// ---- self-test: installs for real on the mapped exe, with fakes in place of the game's two functions; the bytes go back at the end ----
const char* WaterSkyLightTest(const GameModule& game)
{
    if (g_installed) return "waterskylight: installed before its own test";
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    WaterSkyLightSites s;
    if (const char* const why = WaterSkyLightFind(game, &s)) return why;
    if (game.timeDateStamp == 0xF19077A4u)
        ck(s.call - game.base == 0x1F790E4 && s.mode - game.base == 0x1F29380 && s.skyAsk - game.base == 0x1F3C550,
           "waterskylight: the call exe+0x1F790E4 to exe+0x1F29380, the sky light question exe+0x1F3C550 (Steam 19115871)");

    // a changed byte in each place: refused, and nothing written
    constexpr size_t kAround = 0x20;
    const auto changed = [&](uint8_t* p) {
        const uint8_t was = *p, other = static_cast<uint8_t>(was ^ 0xFF);
        if (!WriteCode(p, {&other, 1})) return false;
        std::vector<uint8_t> before(s.call - kAround, s.call + kAround);
        WaterSkyLightSites t;
        const bool refused = WaterSkyLightFind(game, &t) && !InstallWaterSkyLight(true) && !g_installed && !memcmp(before.data(), s.call - kAround, 2 * kAround);
        return WriteCode(p, {&was, 1}) && refused;
    };
    ck(changed(s.call + 5) && changed(s.call + 7) && changed(s.call + 17) && changed(s.call + 40), "waterskylight: a changed byte after the call: refused, nothing written");
    ck(changed(s.call + kFarReadAt) && changed(s.call + kFarReadAt + 20), "waterskylight: another read behind it: refused, nothing written");
    ck(changed(s.call + 2), "waterskylight: the call goes elsewhere: refused, nothing written");
    ck(changed(s.mode) && changed(s.mode + 14) && changed(s.mode + 0x73 + 1), "waterskylight: the mode's function changed: refused, nothing written");
    ck(changed(s.skyAsk + 5) && changed(s.skyAsk + 35), "waterskylight: the sky light question changed: refused, nothing written");
    ck(!WaterSkyLightFind(game, &s), "waterskylight: found again with the bytes put back");

    const std::vector<uint8_t> was(s.call - kAround, s.call + kAround);
    ck(!InstallWaterSkyLight(false) && !memcmp(was.data(), s.call - kAround, 2 * kAround), "waterskylight: not installed once the game runs");
    ck(InstallWaterSkyLight(true) && g_installed, "waterskylight: installed");
    if (!g_installed) return bad;
    uint8_t* const stub = RipTarget(s.call, 1, 5);
    ck(s.call[0] == 0xE8 && !game.text.Contains(stub) && !memcmp(was.data(), s.call - kAround, kAround) && !memcmp(was.data() + kAround + 5, s.call + 5, kAround - 5),
       "waterskylight: only the call's target changed");
    ck(g_mode == reinterpret_cast<ModeFn>(s.mode) && g_sky == reinterpret_cast<SkyFn>(s.skyAsk), "waterskylight: the game's own functions are the ones asked");

    static uint8_t view[0x20], family[0x30], scene[8];
    static uint32_t mode;
    static bool sky, seen;
    static int skyCalls;
    const auto put = [](uint8_t* at, size_t off, const uint8_t* v) { memcpy(at + off, &v, sizeof v); };
    g_mode = [](const uint8_t* v, bool gi) { seen = v == view; return gi ? mode : 3u; };
    g_sky = [](const uint8_t* sc, const uint8_t* f) { ++skyCalls; return sc == scene && f == family && sky; };
    put(view, kViewFamily, family);
    put(family, kFamilyScene, scene);
    const auto ask = reinterpret_cast<ModeFn>(stub);  // as the tracer calls it
    // every mode, key, kind of pass and sky light: only (2, on, water, sky light) becomes 3
    for (uint32_t m = 0; m < 4; ++m)
        for (int on = 0; on < 2; ++on)
            for (int water = 0; water < 2; ++water)
                for (int light = 0; light < 2; ++light) {
                    mode = m;
                    sky = light != 0;
                    g_on = on != 0;
                    seen = false;
                    WaterSkyLightPass(water != 0, view);
                    const uint32_t want = m == 2 && on && water && light ? 3 : m;
                    ck(ask(view, true) == want && seen && ask(view, true) == want && ask(view, true) == want, "waterskylight: only a ray traced water pass with a sky light, and only mode 2 becomes 3, for all three dispatches");
                    ck(ask(view, false) == 3, "waterskylight: without Lumen's global light the game's answer stands");
                    WaterSkyLightPass(false, view);
                    ck(ask(view, true) == m, "waterskylight: the pass after it is the game's");
                }
    // counted, and switched while playing: a pass begun with the light ends with it, the next one is the game's
    sky = true;
    mode = 2;
    g_on = true;
    s_raised = s_other = s_noSky = 0;
    skyCalls = 0;
    WaterSkyLightPass(true, view);
    g_on = false;
    ck(ask(view, true) == 3 && ask(view, true) == 3 && ask(view, true) == 3, "waterskylight: switched off in the middle of a pass");
    WaterSkyLightPass(true, view);
    ck(ask(view, true) == 2 && skyCalls == 1, "waterskylight: off: the game is not asked for a sky light, and its answer stands");
    g_on = true;
    mode = 1;
    WaterSkyLightPass(true, view);
    ck(ask(view, true) == 1, "waterskylight: a lower mode is never raised");
    sky = false;
    WaterSkyLightPass(true, view);
    put(view, kViewFamily, nullptr);
    sky = true;
    WaterSkyLightPass(true, view);
    ck(!g_now, "waterskylight: a view without its family");
    put(view, kViewFamily, family);
    put(family, kFamilyScene, nullptr);
    WaterSkyLightPass(true, view);
    ck(!g_now, "waterskylight: a family without its scene");
    ck(s_raised == 3 && s_other == 1 && s_otherMode == 1 && s_noSky == 3, "waterskylight: what the log counts");

    g_on = false;
    g_now = false;
    s_raised = s_other = s_noSky = 0;
    s_otherMode = 0;
    ck(WriteCode(s.call, {was.data() + kAround, 5}) && !memcmp(was.data(), s.call - kAround, 2 * kAround), "waterskylight: bytes put back");
    FreeOwnCode(stub);
    g_mode = nullptr;
    g_sky = nullptr;
    g_installed = false;
    return bad;
}

}  // namespace opf
