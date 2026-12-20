// GhostRemainsFix self-test, included by selftest.cpp: the install on the mapped exe (ProcessEvent, FName's constructor and
// the object array found; nothing written in the game's code; not installed without NpcCreationPacing's frame hook); then
// with fakes (names, a GUObjectArray, ProcessEvent, a clock): the engine's SpawnSystemAttached found by name and its Func
// set, the thunk run as before, only a component with the ghost's effect noted, that effect started again once when it
// rests somewhere else (and not when it did not move, never rests, is gone, or the key is off), and the refusals (two
// candidates, a Func outside the game's code, a getter of another shape).
#pragma once
namespace ghostfx {

static const wchar_t* const kTestNames[] = {L"SpawnSystemAttached", L"NiagaraFunctionLibrary", L"NiagaraComponent",
                                             L"Asset", L"ObjectProperty", L"ReinitializeSystem",
                                             L"K2_GetComponentLocation", L"NS_Ghost_DeadBody_01", L"SceneComponent",
                                             L"NS_Ghost_Idle_01", L"StaticMeshComponent"};
static bool g_lateNames = false;  // false: only the first two names exist (the ghost's effect is not loaded)
struct TName {
    uint32_t index, number;
};
static TName* TestFName(TName* out, const wchar_t* name, int)
{
    out->index = out->number = 0;
    for (uint32_t i = 0; i < sizeof kTestNames / sizeof kTestNames[0]; ++i)
        if (wcscmp(kTestNames[i], name) == 0 && (i < 2 || g_lateNames)) out->index = i + 1;
    return out;
}
static void SetName(uint8_t* obj, uint32_t idx) { memcpy(obj + 0x18, &idx, 4); }

static int g_thunkCalls = 0;
static void* g_thunkReturns = nullptr;
static void FakeThunk(void*, uint8_t*, void* result)
{
    ++g_thunkCalls;
    if (result) memcpy(result, &g_thunkReturns, 8);
}

static uint8_t* g_getLocFn = nullptr;
static uint8_t* g_reinitFn = nullptr;
static double g_place[3] = {0, 0, 0};
static int g_locCalls = 0, g_reinits = 0;
static void* g_reinitOn = nullptr;
static void FakeProcessEvent(void* obj, void* fn, void* parms)
{
    if (fn == g_getLocFn) {
        ++g_locCalls;
        memcpy(parms, g_place, sizeof g_place);
    } else if (fn == g_reinitFn) {
        ++g_reinits;
        g_reinitOn = obj;
    }
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    (void)game;
    {
        GhostRemainsInfo x{};
        Check(!ApplyGhostRemainsFix(false) && !GhostRemainsFixState(&x) &&
                  LogContains("[ghostfx] NpcCreationPacing's frame hook is not installed: GhostRemainsFix not installed"),
              "ghostfx: without NpcCreationPacing's frame hook: not installed, one log line");
    }
    Check(ApplyGhostRemainsFix(true), "ghost remains fix installed");
    GhostRemainsInfo s{};
    if (!Installed(GhostRemainsFixState(&s), "GhostRemainsFix (the engine's attached-effect spawn function)")) return;
    Check(s.processEvent == FindProcessEvent() && s.processEvent && s.func == nullptr && s.assetOffset == -1,
          "ghostfx: UObject::ProcessEvent found; nothing set before the first frames");
    Check(ApplyGhostRemainsFix(true), "ghostfx: second installation finds the fix in place");

    // ---- fakes ----
    static uint8_t lib[0x100], fn[0x100], dup[0x100], niagaraCls[0x100], sceneCls[0x100], assetProp[0x100], fieldCls[0x20];
    static uint8_t reinit[0x100], getLoc[0x100], comp[0x100], asset[0x100], otherAsset[0x100], meshCls[0x100], meshComp[0x100];
    for (uint8_t* o : {lib, fn, dup, niagaraCls, sceneCls, assetProp, reinit, getLoc, comp, asset, otherAsset, meshCls, meshComp})
        memset(o, 0, 0x100);
    memset(fieldCls, 0, sizeof fieldCls);
    auto put = [](uint8_t* o, size_t off, const void* v) { memcpy(o + off, &v, 8); };
    auto put32 = [](uint8_t* o, size_t off, uint32_t v) { memcpy(o + off, &v, 4); };
    void* const thunk = reinterpret_cast<void*>(&FakeThunk);
    SetName(lib, 2);        // NiagaraFunctionLibrary
    SetName(fn, 1);         // SpawnSystemAttached: native
    put(fn, 0x20, lib);
    put32(fn, 0xB0, 0x04422401);
    put(fn, 0xD8, thunk);
    SetName(niagaraCls, 3);
    put(niagaraCls, 0x40, sceneCls);
    put(niagaraCls, 0x48, reinit);
    put(niagaraCls, 0x50, assetProp);
    put32(fieldCls, 0, 5);  // FFieldClass name: ObjectProperty
    put(assetProp, 0x08, fieldCls);
    put32(assetProp, 0x20, 4);  // Asset
    put32(assetProp, 0x34, 8);
    put32(assetProp, 0x44, 0x90);
    SetName(reinit, 6);     // ReinitializeSystem: native, no parameters
    put32(reinit, 0xB0, 0x04020401);
    SetName(sceneCls, 9);
    put(sceneCls, 0x48, getLoc);
    SetName(getLoc, 7);     // K2_GetComponentLocation: native, one parameter of 24 bytes
    put32(getLoc, 0xB0, 0x54020401);
    getLoc[0xB4] = 1;
    { const uint16_t ps = 24; memcpy(getLoc + 0xB6, &ps, 2); }
    SetName(asset, 8);      // NS_Ghost_DeadBody_01
    SetName(otherAsset, 10);
    put(comp, 0x10, niagaraCls);
    put32(comp, 0x0C, 4);
    put(comp, 0x90, asset);
    SetName(meshCls, 11);
    put(meshCls, 0x40, sceneCls);
    put(meshComp, 0x10, meshCls);
    put32(meshComp, 0x0C, 7);
    g_getLocFn = getLoc;
    g_reinitFn = reinit;
    struct Item {
        void* obj;
        int32_t flags, cluster, serial, pad;
    };
    static Item items[12];
    static Item* chunks[1] = {items};
    static uint8_t array[0x40];
    memset(items, 0, sizeof items);
    memset(array, 0, sizeof array);
    items[0].obj = lib;
    items[1].obj = fn;
    items[2].obj = niagaraCls;
    items[3].obj = sceneCls;
    items[4].obj = comp;
    items[4].serial = 3;
    items[5].obj = asset;
    items[6].obj = otherAsset;
    items[7].obj = meshComp;
    int32_t num = 8;
    put(array, 0x10, chunks);
    memcpy(array + 0x24, &num, 4);
    const uint8_t* const textLo = reinterpret_cast<const uint8_t*>(&FakeThunk) - 16;
    static uint64_t clock = 1000000;
    auto setup = [&] {
        GhostRemainsTestSetup(reinterpret_cast<void*>(&TestFName), array, reinterpret_cast<void*>(&FakeProcessEvent), textLo,
                              textLo + 64, &clock);
        put(fn, 0xD8, thunk);
        g_thunkCalls = g_locCalls = g_reinits = 0;
        g_reinitOn = nullptr;
        g_lateNames = false;
    };
    auto frames = [](int n) { for (int i = 0; i < n; ++i) GhostRemainsFrameEnd(); };
    auto state = [] { GhostRemainsInfo x{}; GhostRemainsFixState(&x); return x; };
    auto place = [](double x, double y, double z) { g_place[0] = x; g_place[1] = y; g_place[2] = z; };
    using Native = void (*)(void*, uint8_t*, void*);
    const Native over = reinterpret_cast<Native>(s.hook);
    auto spawn = [&](void* returns) {  // a blueprint's SpawnSystemAttached call, as UFunction::Func is called
        g_thunkReturns = returns;
        void* got = reinterpret_cast<void*>(~0ull);
        over(nullptr, nullptr, &got);
        return got == returns;
    };
    setup();
    SetGhostRemainsFixEnabled(true);

    // ---- the function found and set; nothing looked at while the ghost's effect is not loaded ----
    frames(1);
    GhostRemainsInfo a = state();
    void* funcNow = nullptr;
    memcpy(&funcNow, fn + 0xD8, 8);
    Check(a.func == fn && funcNow == a.hook && a.walks == 1 && !a.namesReady &&
              LogContains("[ghostfx] NiagaraFunctionLibrary.SpawnSystemAttached (object 1) runs through the fix"),
          "ghostfx: SpawnSystemAttached found by name, its Func set");
    frames(200);
    Check(state().walks == 1, "ghostfx: later frames: no new walk");
    Check(spawn(comp) && g_thunkCalls == 1 && state().deaths == 0,
          "ghostfx: the ghost's effect not loaded (its names do not exist): the thunk runs, nothing noted");
    g_lateNames = true;
    frames(64);
    Check(state().namesReady, "ghostfx: the names are found once they exist");

    // ---- a ghost's remains effect that moves and comes to rest: one restart ----
    place(1601, -1300, 47);
    Check(spawn(comp) && g_thunkCalls == 2 && state().deaths == 1 && state().assetOffset == 0x90,
          "ghostfx: the thunk runs and returns as before; a component with the ghost's effect is noted (Asset at +0x90)");
    frames(1);
    Check(g_locCalls == 1, "ghostfx: the place is read at the first frame after the effect was made");
    frames(64);
    Check(g_locCalls == 5, "ghostfx: then only every 16th frame");
    place(1612, -1346, -47);
    clock += 1200;
    frames(16);
    clock += 900;
    frames(16);
    Check(g_reinits == 0, "ghostfx: at rest for 0.9 s only: not yet");
    clock += 300;
    frames(16);
    Check(g_reinits == 0, "ghostfx: at rest for 1.2 s but made 2.4 s ago: not yet");
    clock += 200;
    frames(16);
    a = state();
    Check(g_reinits == 1 && g_reinitOn == comp && a.redrawn == 1 && a.unmoved == 0,
          "ghostfx: at rest somewhere else, 2.6 s after it was made: ReinitializeSystem once, on that component");
    const int locBefore = g_locCalls;
    clock += 5000;
    frames(64);
    Check(g_reinits == 1 && g_locCalls == locBefore, "ghostfx: once per effect; the component is not watched any more");

    // ---- never at rest: given up after 30 s; did not move: left alone ----
    spawn(comp);
    frames(1);
    for (int i = 0; i < 70; ++i) {
        place(1612 + i * 3.0, -1346, -47);
        clock += 500;
        frames(16);
    }
    a = state();
    Check(g_reinits == 1 && a.gaveUp == 1, "ghostfx: an effect that never rests: given up after 30 s, nothing called");
    spawn(comp);
    frames(1);
    clock += 4000;
    frames(16);
    a = state();
    Check(g_reinits == 1 && a.unmoved == 1 && a.deaths == 3, "ghostfx: an effect that did not move: nothing called");

    // ---- not noted: another effect, another kind of component, no component, no result, the key off ----
    put(comp, 0x90, otherAsset);
    const bool r1 = spawn(comp);
    put(comp, 0x90, asset);
    const bool r2 = spawn(meshComp);
    const bool r3 = spawn(nullptr);
    over(nullptr, nullptr, nullptr);
    SetGhostRemainsFixEnabled(false);
    Check(LogContains("[ghostfx] GhostRemainsFix off"), "ghostfx: switched off live: logged");
    const bool r4 = spawn(comp);
    SetGhostRemainsFixEnabled(true);
    Check(r1 && r2 && r3 && r4 && state().deaths == 3 && g_thunkCalls == 9,
          "ghostfx: another effect, another component class, none, no result, or the key off: the thunk runs, nothing noted");

    // ---- the component is destroyed before it rests: dropped ----
    place(1601, -1300, 47);
    spawn(comp);
    frames(1);
    place(1612, -1346, -47);
    clock += 1500;
    frames(16);
    items[4].flags = 1 << 21;
    clock += 3000;
    const int locDead = g_locCalls;
    frames(32);
    items[4].flags = 0;
    frames(32);
    Check(g_reinits == 1 && g_locCalls == locDead, "ghostfx: the component is being destroyed: dropped, nothing called on it");

    // ---- refusals at the walk ----
    setup();
    SetName(dup, 1);
    put(dup, 0x20, lib);
    items[8].obj = dup;
    num = 9;
    memcpy(array + 0x24, &num, 4);
    frames(1);
    memcpy(&funcNow, fn + 0xD8, 8);
    Check(state().func == nullptr && funcNow == thunk && LogContains("(expected 1): nothing done"),
          "ghostfx: two SpawnSystemAttached in the library: nothing set, one log line");
    frames(640);
    Check(state().walks == 1, "ghostfx: a failed walk is not repeated while the object array is the same");
    clock += 130000;
    frames(65);
    Check(state().walks == 2, "ghostfx: ... and is tried again after two minutes");
    num = 8;
    memcpy(array + 0x24, &num, 4);
    items[8].obj = nullptr;
    setup();
    put(fn, 0xD8, reinterpret_cast<void*>(&clock));  // a Func outside the game's code (somebody else's hook)
    frames(1);
    memcpy(&funcNow, fn + 0xD8, 8);
    Check(state().func == nullptr && funcNow == &clock && LogContains("[ghostfx] SpawnSystemAttached has another shape"),
          "ghostfx: SpawnSystemAttached's Func is not in the game's code: left alone, one log line");
    setup();
    put32(fn, 0xB0, 0x04422001);  // not native
    frames(1);
    Check(state().func == nullptr, "ghostfx: SpawnSystemAttached not native: left alone");
    put32(fn, 0xB0, 0x04422401);
    setup();
    getLoc[0xB4] = 2;  // the getter with another shape
    frames(1);
    g_lateNames = true;
    frames(64);
    place(1601, -1300, 47);
    spawn(comp);
    frames(1);
    clock += 4000;
    place(1612, -1346, -47);
    frames(32);
    Check(state().deaths == 1 && g_locCalls == 0 && g_reinits == 0 &&
              LogContains("[ghostfx] K2_GetComponentLocation not found or of another shape"),
          "ghostfx: K2_GetComponentLocation of another shape: never called, nothing done, one log line");
    getLoc[0xB4] = 1;

    // ---- back to the real ones ----
    put(fn, 0xD8, thunk);
    GhostRemainsTestSetup(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    LogGhostRemainsFixStats();
}

}  // namespace ghostfx
