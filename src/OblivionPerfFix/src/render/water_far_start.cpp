// WaterFarTrees (render/far_list.cpp) and RayHitSunReach (render/ray_hit_sun_reach.cpp) belong to the ray traced water, and only to it
// (S-153 / S-157), as does WaterReflectionSkyLight (render/water_sky_light.cpp). Here it is decided at start-up whether their hooks go into the game at all, and here the keys are passed on in play.
//   At the start: nothing is installed unless WaterReflectionFogFix is on, WaterReflectionRayTraced is not 0, and both really went in (another
//   version of the game may refuse them). So with the game's own water not one byte of the game's code is changed for the three keys, whatever they say. WaterReflectionSkyLight's
//   one call goes in with the ray traced water even while its key is 0 (the game's answer is handed on then), so it can be switched in play.
//   In play: a key set to 0, or the water set back to the game's: the far trees leave with the next ray tracing scene and the sun's rays at ray
//   hits are 1 km long again. Set back: both come back.
//   The water ray traced only in play, after a start without it: the hooks can only be written before the game's code runs, so one line in
//   the log says that they come after a restart.
#include "common.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace opf {
namespace {

constexpr int kSunReachKm = 5;                  // RayHitSunReach=1

struct Calls {                                  // what is installed and set (self-test: fakes)
    bool (*lift)(bool beforeGameCode);
    bool (*trees)(bool beforeGameCode, bool write);
    bool (*reach)(bool beforeGameCode);
    bool (*sky)(bool beforeGameCode);
    bool (*water)();
    void (*setTrees)(int count, int dump, int trees, int test);
    void (*setReach)(int km);
    void (*setSky)(bool on);
};
const Calls kReal{&InstallWaterFarWorld, &InstallFarList, &InstallRayHitSunReach, &InstallWaterSkyLight, &WaterTakesRayHits, &SetFarList, &SetRayHitSunReach, &SetWaterSkyLight};
Calls g_call = kReal;

struct State {
    bool trees = false, reach = false, sky = false;  // tried at the start: installed, or a line in the log says why not
    bool saidTrees = false, saidReach = false, saidSky = false;  // "after a restart" was said
};
State g_state;

bool WaterAsked(const Config& c) { return c.waterReflectionFogFix && c.waterReflectionRayTraced != 0; }

// Is the water ray traced as the game starts: by the settings, and by what the haze fix could install?
bool WaterAtStart(const Config& c)
{
    bool on = WaterAsked(c) && g_call.water();
    return on;
}

int RayHitSunReachKm(int key)
{
    return key > 0 ? kSunReachKm : 0;
}

// The far height first: without it no far land can be written, and then nothing else goes in.
bool InstallTrees(bool beforeGameCode, bool write, bool countOnly)
{
    if (!g_call.lift(beforeGameCode) && !countOnly) {
        Log("[farlist] WaterFarTrees unavailable: %s", beforeGameCode ? "the far height cannot be held (see the [waterfog] lines)" : "only installed while the game starts");
        return false;
    }
    return g_call.trees(beforeGameCode, write);
}

// The water is ray traced now, but a key that is on was not tried at the start. Returns what was said: 1 = the far trees, 2 = the sun's rays, 4 = the sky's light.
int SayLate(bool water, const Config& c)
{
    if (!water) return 0;
    const bool trees = c.waterFarTrees && !g_state.trees && !g_state.saidTrees, reach = c.rayHitSunReach > 0 && !g_state.reach && !g_state.saidReach;
    if (trees) Log("[waterfog] the water is ray traced now; its far trees and far land (WaterFarTrees) come after a restart of the game");
    const bool sky = c.waterReflectionSkyLight && !g_state.sky && !g_state.saidSky;
    if (reach) Log("[waterfog] the water is ray traced now; the shade of far hills at a low sun (RayHitSunReach) comes after a restart of the game");
    if (sky) Log("[waterfog] the water is ray traced now; the sky's light in it (WaterReflectionSkyLight) comes after a restart of the game");
    g_state.saidSky = g_state.saidSky || sky;
    g_state.saidTrees = g_state.saidTrees || trees;
    g_state.saidReach = g_state.saidReach || reach;
    return (trees ? 1 : 0) + (reach ? 2 : 0) + (sky ? 4 : 0);
}

int Set(const Config& c)
{
    const bool water = g_call.water();
    g_call.setReach(water ? RayHitSunReachKm(c.rayHitSunReach) : 0);
    g_call.setSky(c.waterReflectionSkyLight);   // acts on ray traced water passes only
    WaterFarHeightSay();
    g_call.setTrees(0, 0, c.waterFarTrees, 0);  // it asks for itself whether the water takes ray hits, once per scene
    return SayLate(water, c);
}

}  // namespace

// Start-up, after WaterReflectionFogFix and its water are set.
void StartWaterFar(bool beforeGameCode, const Config& c)
{
    const bool water = WaterAtStart(c), trees = water && c.waterFarTrees, reach = water && c.rayHitSunReach > 0;
    const FarListParts parts = FarListAtStart(0, trees, 0, 0);
    const bool count = false;
    g_state = State{};
    g_state.trees = parts.write;
    g_state.reach = reach;
    g_state.sky = water;
    if (parts.count) OPF_INSTALL("WaterFarTrees", InstallTrees(beforeGameCode, parts.write, count));
    else if (!c.waterFarTrees) Log("[farlist] WaterFarTrees off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (reach) OPF_INSTALL("RayHitSunReach", g_call.reach(beforeGameCode));
    else if (c.rayHitSunReach <= 0) Log("[sunreach] RayHitSunReach off in OblivionPerfFix.ini (takes a restart to switch on)");
    if (water) OPF_INSTALL("WaterReflectionSkyLight", g_call.sky(beforeGameCode));
    else if (c.waterReflectionSkyLight)
        Log("[waterfog] WaterReflectionSkyLight: nothing installed, %s", WaterAsked(c) ? "because the ray traced water itself is not available (see the [waterfog] lines above)"
                                                                                       : "it is for ray traced water only (WaterReflectionFogFix=1 and WaterReflectionRayTraced=1 when the game starts)");
    if (!water && (c.waterFarTrees || c.rayHitSunReach > 0))
        Log("[waterfog] %s%s%s: nothing installed, %s",
            c.waterFarTrees ? "WaterFarTrees" : "", c.waterFarTrees && c.rayHitSunReach > 0 ? " and " : "", c.rayHitSunReach > 0 ? "RayHitSunReach" : "",
            WaterAsked(c) ? "because the ray traced water itself is not available (see the [waterfog] lines above)"
                          : "they are for ray traced water only (WaterReflectionFogFix=1 and WaterReflectionRayTraced=1 when the game starts)");
    Set(c);
}

// Monitor thread, once a second, after SetWaterReflectionRayTraced.
void SetWaterFar(const Config& c) { Set(c); }

// ---- self-test ----
namespace {

struct Seen { int lift = 0, trees = 0, reach = 0, sky = 0; bool write = false; int setTrees = -1, setReach = -1, setSky = -1; } g_seen;
bool g_testLift = true, g_testWater = false;
bool TestLift(bool beforeGameCode) { ++g_seen.lift; return g_testLift && beforeGameCode; }
bool TestTrees(bool, bool write) { ++g_seen.trees; g_seen.write = write; return true; }
bool TestReach(bool) { ++g_seen.reach; return true; }
bool TestSky(bool) { ++g_seen.sky; return true; }
bool TestWater() { return g_testWater; }
void TestSetTrees(int, int, int trees, int) { g_seen.setTrees = trees; }
void TestSetReach(int km) { g_seen.setReach = km; }
void TestSetSky(bool on) { g_seen.setSky = on; }

Config Keys(bool haze, int water, int trees, int reach, bool sky = false)
{
    Config c;
    c.waterReflectionFogFix = haze;
    c.waterReflectionRayTraced = water;
    c.waterFarTrees = trees;
    c.rayHitSunReach = reach;
    c.waterReflectionSkyLight = sky;
    return c;
}

}  // namespace

const char* WaterFarStartTest(const GameModule& game)
{
    const Calls keep = g_call;
    const State keepState = g_state;
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };

    // every start: what is asked to go in
    g_call = {&TestLift, &TestTrees, &TestReach, &TestSky, &TestWater, &TestSetTrees, &TestSetReach, &TestSetSky};
    for (int haze = 0; haze < 2; ++haze)
        for (int level = 0; level < 3; ++level)
            for (int trees = 0; trees < 2; ++trees)
                for (int reach = 0; reach < 2; ++reach) {
                    const bool water = haze && level;
                    g_seen = {};
                    g_testWater = water;
                    StartWaterFar(true, Keys(haze != 0, level, trees, reach));
                    ck(g_seen.trees == (water && trees ? 1 : 0) && g_seen.lift == g_seen.trees && g_seen.write == (water && trees), "waterfarstart: WaterFarTrees goes in exactly when it is on and the water is ray traced at the start");
                    ck(g_seen.reach == (water && reach ? 1 : 0), "waterfarstart: RayHitSunReach goes in exactly when it is on and the water is ray traced at the start");
                    ck(g_seen.setReach == (water && reach ? 5 : 0) && g_seen.setTrees == trees, "waterfarstart: the keys' values at the start; 1 = 5 km");
                    ck(Set(Keys(haze != 0, level, trees, reach)) == 0, "waterfarstart: nothing about a restart when nothing was switched on");
                }
    // the sky's light: its call goes in with the ray traced water, key on or off, and the key arrives
    for (int haze = 0; haze < 2; ++haze)
        for (int level = 0; level < 3; ++level)
            for (int sky = 0; sky < 2; ++sky) {
                const bool water = haze && level;
                g_seen = {};
                g_testWater = water;
                StartWaterFar(true, Keys(haze != 0, level, 0, 0, sky != 0));
                ck(g_seen.sky == (water ? 1 : 0) && g_seen.setSky == sky && !g_seen.trees && !g_seen.reach, "waterfarstart: the call for WaterReflectionSkyLight goes in exactly when the water is ray traced at the start");
                ck(Set(Keys(haze != 0, level, 0, 0, sky == 0)) == 0 && g_seen.setSky == (sky ? 0 : 1) && g_seen.sky == (water ? 1 : 0), "waterfarstart: WaterReflectionSkyLight switched in play");
            }
    // the far height cannot be held: no far trees; the sun's rays do not need it
    g_testLift = false;
    g_testWater = true;
    g_seen = {};
    StartWaterFar(true, Keys(true, 1, 1, 1));
    ck(g_seen.lift == 1 && !g_seen.trees && g_seen.reach == 1, "waterfarstart: without the far height nothing of WaterFarTrees goes in");
    ck(Set(Keys(true, 1, 1, 1)) == 0, "waterfarstart: a failed install is not called a matter of a restart");
    g_testLift = true;

    // the settings ask for ray traced water, but the haze fix or its tracer part was refused: nothing goes in, and no word of a restart
    g_testWater = false;
    for (int level = 1; level < 3; ++level) {
        g_seen = {};
        StartWaterFar(true, Keys(true, level, 1, 1));
        ck(!g_seen.lift && !g_seen.trees && !g_seen.reach && g_seen.setReach == 0, "waterfarstart: the ray traced water was refused: something goes in all the same");
        ck(Set(Keys(true, level, 1, 1)) == 0, "waterfarstart: a refused ray traced water is not a matter of a restart");
    }
    g_testWater = true;

    // installed at the start, then switched live: either key, the water, and back
    g_seen = {};
    StartWaterFar(true, Keys(true, 1, 1, 1));
    const auto live = [&](bool water, int trees, int reach, int wantTrees, int wantKm, const char* what) {
        g_testWater = water;
        ck(Set(Keys(true, water, trees, reach)) == 0 && g_seen.setTrees == wantTrees && g_seen.setReach == wantKm, what);
    };
    live(true, 0, 1, 0, 5, "waterfarstart: WaterFarTrees off in play");
    live(true, 1, 0, 1, 0, "waterfarstart: RayHitSunReach off in play");
    live(true, 1, 1, 1, 5, "waterfarstart: both on again in play");
    live(false, 1, 1, 1, 0, "waterfarstart: the water back to the game's in play: the sun's rays are the game's too");
    live(true, 1, 1, 1, 5, "waterfarstart: the water ray traced again in play");
    ck(g_seen.trees == 1 && g_seen.lift == 1 && g_seen.reach == 1, "waterfarstart: nothing is installed in play");

    // a start with the game's water, then the water switched on in play: said once per key, nothing installed
    g_seen = {};
    g_testWater = false;
    StartWaterFar(true, Keys(true, 0, 1, 1));
    ck(Set(Keys(true, 0, 1, 1)) == 0, "waterfarstart: said something about a restart although the water is the game's");
    g_testWater = true;
    ck(Set(Keys(true, 1, 1, 1)) == 3, "waterfarstart: the water switched on in play: the restart is not said");
    ck(Set(Keys(true, 1, 1, 1)) == 0, "waterfarstart: the restart is said more than once");
    ck(!g_seen.trees && !g_seen.lift && !g_seen.reach, "waterfarstart: installed in play");
    g_testWater = false;
    StartWaterFar(true, Keys(true, 0, 0, 0));
    g_testWater = true;
    ck(Set(Keys(true, 1, 0, 0)) == 0 && Set(Keys(true, 1, 1, 0)) == 1 && Set(Keys(true, 1, 1, 1)) == 2, "waterfarstart: each key switched on in play is told on its own");
    g_testWater = false;
    StartWaterFar(true, Keys(true, 0, 0, 0, true));
    ck(Set(Keys(true, 0, 0, 0, true)) == 0 && !g_seen.sky, "waterfarstart: WaterReflectionSkyLight with the game's water: nothing goes in, no word of a restart");
    g_testWater = true;
    ck(Set(Keys(true, 1, 0, 0, true)) == 4 && Set(Keys(true, 1, 0, 0, true)) == 0 && !g_seen.sky, "waterfarstart: the water switched on in play: WaterReflectionSkyLight's restart is said once");
    // the key off at the start with the water ray traced, on in play
    StartWaterFar(true, Keys(true, 1, 0, 1));
    ck(Set(Keys(true, 1, 1, 1)) == 1, "waterfarstart: WaterFarTrees switched on in play after a start without it");

    // the same through an ini file, as main.cpp reads it
    wchar_t dir[MAX_PATH] = {}, ini[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, dir) && GetTempFileNameW(dir, L"opf", 0, ini)) {
        const auto put = [&](const wchar_t* key, const wchar_t* v) { WritePrivateProfileStringW(L"Fixes", key, v, ini); };
        put(L"WaterReflectionFogFix", L"1");
        put(L"WaterReflectionRayTraced", L"0");
        put(L"WaterFarTrees", L"1");
        put(L"RayHitSunReach", L"1");
        g_seen = {};
        g_testWater = false;
        StartWaterFar(true, LoadConfig(ini));
        ck(!g_seen.trees && !g_seen.lift && !g_seen.reach && g_seen.setReach == 0, "waterfarstart: an ini file with the game's water: something goes in");
        put(L"WaterReflectionRayTraced", L"1");
        g_seen = {};
        g_testWater = true;
        StartWaterFar(true, LoadConfig(ini));
        ck(g_seen.trees == 1 && g_seen.lift == 1 && g_seen.reach == 1 && g_seen.setReach == 5 && g_seen.setTrees == 1, "waterfarstart: an ini file with ray traced water: not all goes in");
        ck(g_seen.sky == 1 && g_seen.setSky == 0, "waterfarstart: an ini file without WaterReflectionSkyLight: it is on");
        put(L"WaterReflectionSkyLight", L"1");
        StartWaterFar(true, LoadConfig(ini));
        ck(g_seen.setSky == 1, "waterfarstart: WaterReflectionSkyLight=1 of an ini file does not arrive");
        put(L"RayHitSunReach", L"5");           // an older file of the test builds: on, and 5 km there too
        put(L"WaterFarTrees", L"0");
        g_seen = {};
        StartWaterFar(true, LoadConfig(ini));
        ck(!g_seen.trees && g_seen.reach == 1 && g_seen.setReach == 5, "waterfarstart: the values of an ini file do not arrive");
        DeleteFileW(ini);
    } else ck(false, "waterfarstart: no temp file for the ini test");

    // the real calls on the mapped exe: with the game's water, the haze fix off or both keys 0, not one byte of the game's code changes
    g_call = kReal;
    {
        const std::vector<uint8_t> was(game.text.begin, game.text.end);
        for (const Config& c : {Keys(true, 0, 1, 1), Keys(false, 1, 1, 1), Keys(false, 0, 1, 1), Keys(true, 1, 0, 0), Keys(true, 0, 1, 1, true), Keys(false, 1, 1, 1, true)}) {
            StartWaterFar(true, c);
            Set(c);
            ck(!memcmp(was.data(), game.text.begin, was.size()), "waterfarstart: the game's code changes although nothing may go in");
        }
    }
    g_call = keep;
    g_state = keepState;
    g_seen = {};
    g_testWater = false;
    return bad;
}

}  // namespace opf
