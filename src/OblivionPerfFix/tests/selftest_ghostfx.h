// GhostRemainsFix self-test, included by selftest.cpp: the install on the mapped exe (ProcessEvent, FName's constructor, the
// object array and the freeze subsystem found; nothing written in the game's code; not installed without NpcCreationPacing's
// frame hook); then with fakes (names, a GUObjectArray, ProcessEvent, a clock, the freeze state): the engine's
// SpawnSystemAttached found by name and its Func set, the thunk run as before, only a component with the ghost's effect noted,
// that effect started again only where it rests somewhere else, and once more if the body then moves on (not just after its
// start, not when it did not move, never rests, is gone, is another one, the world stands still or the key is off), and the refusals.
#pragma once
namespace ghostfx {

static const wchar_t* const kTestNames[] = {L"SpawnSystemAttached", L"NiagaraFunctionLibrary", L"NiagaraComponent",
                                             L"Asset", L"ObjectProperty", L"ReinitializeSystem",
                                             L"K2_GetComponentLocation", L"NS_Ghost_DeadBody_01", L"SceneComponent",
                                             L"NS_Ghost_Idle_01", L"StaticMeshComponent"};
static int g_namesMade = 0;  // only the first two names exist from the start; the others when asked for with FNAME_Add (1)
struct TName {
    uint32_t index, number;
};
static TName* TestFName(TName* out, const wchar_t* name, int findType)
{
    out->index = out->number = 0;
    for (uint32_t i = 0; i < sizeof kTestNames / sizeof kTestNames[0]; ++i)
        if (wcscmp(kTestNames[i], name) == 0 && (i < 2 || findType == 1)) {
            out->index = i + 1;
            if (i >= 2) ++g_namesMade;
        }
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
static int g_peCalls = 0;
static int g_faultOn = 0;  // 1 = the place getter faults, 2 = ReinitializeSystem
static void FakeProcessEvent(void* obj, void* fn, void* parms)
{
    ++g_peCalls;
    if ((g_faultOn == 1 && fn == g_getLocFn) || (g_faultOn == 2 && fn == g_reinitFn)) RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 0, nullptr);
    if (fn == g_getLocFn) {
        ++g_locCalls;
        memcpy(parms, g_place, sizeof g_place);
    } else if (fn == g_reinitFn) {
        ++g_reinits;
        g_reinitOn = obj;
    }
}

static bool g_freezeKnown = true;
static int g_named = 0, g_freezeMode = 0;
static bool FakeFreeze(int32_t* named, int32_t* mode)
{
    if (!g_freezeKnown) return false;
    *named = g_named;
    *mode = g_freezeMode;
    return true;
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
    static Item items[24];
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
                              textLo + 64, &clock, &FakeFreeze);
        put(fn, 0xD8, thunk);
        g_thunkCalls = g_locCalls = g_reinits = 0;
        g_reinitOn = nullptr;
        g_peCalls = g_faultOn = g_namesMade = 0;
        g_freezeKnown = true;
        g_named = g_freezeMode = 0;
    };
    auto frames = [](int n) {  // game frames of 16 ms
        for (int i = 0; i < n; ++i) {
            clock += 16;
            GhostRemainsFrameEnd();
        }
    };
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
    Check(a.func == fn && funcNow == a.hook && a.walks == 1 &&
              LogContains("[ghostfx] NiagaraFunctionLibrary.SpawnSystemAttached (object 1) runs through the fix"),
          "ghostfx: SpawnSystemAttached found by name, its Func set");
    Check(a.namesReady && g_namesMade == 6, "ghostfx: the names of the effect and of the getters are made in the same frame (none has to exist yet)");
    frames(200);
    Check(state().walks == 1 && g_peCalls == 0 && state().worldMs == 0, "ghostfx: later frames with nothing noted: no new walk, no call, no clock");

    // ---- a ghost's remains effect that moves and comes to rest: started again there ----
    place(1601, -1300, 47);
    Check(spawn(comp) && g_thunkCalls == 1 && state().deaths == 1 && state().assetOffset == 0x90,
          "ghostfx: the thunk runs and returns as before; a component with the ghost's effect is noted (Asset at +0x90)");
    frames(1);
    Check(g_locCalls == 1 && g_reinits == 0, "ghostfx: the place is read at the first frame after the effect was made, nothing restarted");
    place(1601, -1300, 137);  // the blueprint's own lift, one tick after the spawn
    frames(1);
    frames(1);
    Check(g_reinits == 0 && g_locCalls == 3, "ghostfx: the second and third frame: read, nothing restarted just after the start");
    const int loc3 = g_locCalls;
    frames(16);
    Check(g_locCalls == loc3 + 4, "ghostfx: then the place is read every 4th frame");
    for (int i = 0; i < 40; ++i) {  // pushed back and falling for 0.64 s
        place(1601 + i * 0.5, -1300 - i * 1.2, 137 - i * 4.6);
        frames(1);
    }
    Check(g_reinits == 0, "ghostfx: while the body moves: nothing");
    place(1612, -1346, -47);
    frames(16);
    Check(g_reinits == 0, "ghostfx: at rest for a quarter of a second: not yet");
    frames(12);
    Check(g_reinits == 1 && g_reinitOn == comp && state().redrawn == 1,
          "ghostfx: at rest for 0.3 s somewhere else: started again there, once, on that component");
    frames(40);
    Check(g_reinits == 1, "ghostfx: still at rest: nothing more");
    place(1612, -1330, -47);  // 16 units
    frames(30);
    Check(g_reinits == 1, "ghostfx: 16 units further: left as it is");
    place(1650, -1346, -47);  // the ragdoll slides on
    frames(30);
    Check(g_reinits == 2 && state().redrawn == 2, "ghostfx: the body moved on (38 units): a second restart at rest");
    const int locBefore = g_locCalls;
    place(1800, -1346, -47);
    frames(600);
    Check(g_reinits == 2 && g_locCalls == locBefore, "ghostfx: two restarts at rest at most; the component is not watched any more");

    // ---- straight down only; nothing to do at rest; never at rest ----
    place(100, 100, 137);
    spawn(comp);
    frames(10);
    place(100, 100, 43);
    frames(30);
    Check(g_reinits == 3 && state().redrawn == 3, "ghostfx: a body that only dropped straight down (94 units): started again at rest too");
    frames(400);
    const int before = g_reinits;
    const uint64_t unmovedBefore = state().unmoved;
    place(100, 100, 47);  // remains met after a load: the blueprint's lift, then nothing
    spawn(comp);
    frames(1);
    place(100, 100, 137);
    frames(2);
    place(101, 100, 130);
    frames(400);
    a = state();
    Check(g_reinits == before + 1 && a.redrawn == 4 && a.unmoved == unmovedBefore,
          "ghostfx: remains that only get the blueprint's lift (met after a load): started again at rest, 83 units up");
    place(100, 100, 47);
    spawn(comp);
    frames(1);
    place(102, 100, 47);  // 2 units
    frames(400);
    Check(g_reinits == before + 1 && state().unmoved == unmovedBefore + 1,
          "ghostfx: remains that moved 2 units: not needed at rest, nothing called");
    spawn(comp);
    frames(3);
    const int moving = g_reinits;
    for (int i = 0; i < 2000; ++i) {
        place(i * 3.0, 0, 0);
        frames(1);
    }
    Check(g_reinits == moving && state().gaveUp == 1, "ghostfx: an effect that never rests: given up after 30 s, nothing called");

    // ---- the world stands still (a menu, a loading screen, or not known): no time passes, nothing is read or called ----
    place(0, 0, 137);
    spawn(comp);
    frames(3);
    place(20, 0, 90);
    frames(4);
    const int frozenLoc = g_locCalls, frozenReinit = g_reinits;
    const uint64_t frozenMs = state().worldMs;
    g_named = 1;
    frames(300);
    g_named = 0;
    g_freezeMode = 1;
    frames(300);
    g_freezeMode = 0;
    g_freezeKnown = false;
    frames(300);
    Check(g_locCalls == frozenLoc && g_reinits == frozenReinit && state().worldMs == frozenMs,
          "ghostfx: the inventory, a loading screen or an unknown freeze state for 4.8 s each in mid-fall: the clock stands, nothing called");
    g_freezeKnown = true;
    place(40, 0, 43);
    frames(8);
    Check(g_reinits == frozenReinit, "ghostfx: the world goes on: the body falls on, not yet");
    frames(40);
    Check(g_reinits == frozenReinit + 1, "ghostfx: ... and rests: one restart, there");
    const uint64_t ms0 = state().worldMs;
    clock += 5000;
    frames(1);
    Check(state().worldMs == ms0 + 100, "ghostfx: a frame of 5 s counts as 100 ms");
    frames(400);

    // ---- not noted: another effect, another kind of component, no component, no result, the key off ----
    const uint64_t deaths0 = state().deaths;
    const int thunks0 = g_thunkCalls;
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
    Check(r1 && r2 && r3 && r4 && state().deaths == deaths0 && g_thunkCalls == thunks0 + 5,
          "ghostfx: another effect, another component class, none, no result, or the key off: the thunk runs, nothing noted");

    // ---- off and on again with a note ----
    place(0, 0, 0);
    spawn(comp);
    frames(1);
    const int offReinit = g_reinits, offPe = g_peCalls;
    SetGhostRemainsFixEnabled(false);
    frames(20);
    Check(g_peCalls == offPe, "ghostfx: switched off with a note: nothing called");
    SetGhostRemainsFixEnabled(true);
    frames(60);
    Check(g_peCalls == offPe && g_reinits == offReinit && !state().broken, "ghostfx: ... and on again: the note is gone, nothing faulted");
    spawn(comp);
    frames(1);
    const int offLoc = g_locCalls;
    SetGhostRemainsFixEnabled(false);
    SetGhostRemainsFixEnabled(true);  // within one frame
    frames(2);
    Check(g_reinits == offReinit && g_locCalls == offLoc + 2 && !state().broken,
          "ghostfx: off and on within one frame: the note goes on (its place read), nothing faulted");
    frames(400);

    // ---- the component is destroyed, replaced by another object at its place, or has another effect now: dropped ----
    auto dropped = [&](auto&& change, auto&& undo) {
        spawn(comp);
        frames(1);
        const int pe = g_peCalls;
        change();
        frames(40);
        undo();
        frames(40);
        return g_peCalls == pe;
    };
    Check(dropped([&] { items[4].flags = 1 << 21; }, [&] { items[4].flags = 0; }), "ghostfx: the component is being destroyed: dropped, nothing called on it");
    Check(dropped([&] { items[4].serial = 9; }, [&] { items[4].serial = 3; }), "ghostfx: the serial number changed: dropped, nothing called");
    Check(dropped([&] { put(comp, 0x90, otherAsset); }, [&] { put(comp, 0x90, asset); }),
          "ghostfx: the same address and serial with another effect: dropped, nothing called");

    // ---- nine ghosts at once; more than 32 ----
    static uint8_t nine[9][0x100];
    for (int i = 0; i < 9; ++i) {
        memcpy(nine[i], comp, 0x100);
        put32(nine[i], 0x0C, 12 + i);
        items[12 + i].obj = nine[i];
    }
    num = 21;
    memcpy(array + 0x24, &num, 4);
    const int nineReinit = g_reinits;
    place(0, 0, 137);
    for (auto& c : nine) spawn(c);
    frames(10);
    place(60, 0, 43);
    frames(40);
    Check(g_reinits == nineReinit + 9 && state().evicted == 0, "ghostfx: nine ghosts at once: each started again at rest");
    frames(400);
    for (int i = 0; i < 33; ++i) spawn(nine[i % 9]);
    Check(state().evicted == 1 && LogContains("[ghostfx] more than 32 ghost remains effects watched at once"),
          "ghostfx: the 33rd effect at once takes the oldest one's place: counted, one log line");
    num = 8;
    memcpy(array + 0x24, &num, 4);
    frames(8);

    // ---- watch only (the lab compares it) ----
    setup();
    frames(1);
    GhostRemainsTestMode(2);
    place(0, 0, 47);
    spawn(comp);
    frames(10);
    place(500, 0, 43);
    frames(400);
    Check(g_reinits == 0 && state().deaths == 1, "ghostfx: watch only: noted, never started again");
    GhostRemainsTestMode(0);

    // ---- a faulting call: one line, nothing more ----
    for (int which = 1; which <= 2; ++which) {
        setup();
        frames(1);
        place(0, 0, 137);
        spawn(comp);
        frames(2);
        g_faultOn = which;
        place(0, 0, 43);  // comes to rest elsewhere: the next read, or the restart there, faults
        frames(30);
        const int calls = g_peCalls;
        spawn(comp);
        frames(60);
        Check(state().broken && g_reinits == 0 && g_peCalls == calls && state().deaths == 1 &&
                  LogContains(which == 1 ? "[ghostfx] the component's place faulted: GhostRemainsFix does nothing more this session"
                                         : "[ghostfx] ReinitializeSystem faulted: GhostRemainsFix does nothing more this session"),
              which == 1 ? "ghostfx: the place getter faults: one log line, no further call" : "ghostfx: ReinitializeSystem faults: one log line, no further call");
    }

    // ---- ReinitializeSystem with a parameter ----
    setup();
    reinit[0xB4] = 1;
    frames(1);
    place(0, 0, 137);
    spawn(comp);
    frames(2);
    place(0, 0, 43);  // comes to rest elsewhere: a restart is due
    frames(30);
    Check(g_reinits == 0 && state().deaths == 1 && LogContains("[ghostfx] ReinitializeSystem not found or of another shape"),
          "ghostfx: ReinitializeSystem with a parameter: never called, one log line");
    reinit[0xB4] = 0;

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
    for (int i = 0; i < 8; ++i) {
        clock += 130000;
        frames(65);
    }
    Check(state().walks == 5, "ghostfx: ... five times at most");
    num = 8;
    memcpy(array + 0x24, &num, 4);
    items[8].obj = nullptr;
    setup();
    put(fn, 0xD8, reinterpret_cast<void*>(&clock));  // a Func outside the game's code (somebody else's hook)
    frames(1);
    memcpy(&funcNow, fn + 0xD8, 8);
    Check(state().func == nullptr && funcNow == &clock && LogContains("[ghostfx] SpawnSystemAttached is already taken by another mod"),
          "ghostfx: SpawnSystemAttached's Func is not in the game's code: left alone, one log line");
    setup();
    put32(fn, 0xB0, 0x04422001);  // not native
    frames(1);
    Check(state().func == nullptr && LogContains("[ghostfx] SpawnSystemAttached has another shape"),
          "ghostfx: SpawnSystemAttached not native: left alone, one log line");
    put32(fn, 0xB0, 0x04422401);
    setup();
    getLoc[0xB4] = 2;  // the getter with another shape
    frames(1);
    spawn(comp);
    frames(40);
    Check(state().deaths == 1 && g_locCalls == 0 && g_reinits == 0 &&
              LogContains("[ghostfx] K2_GetComponentLocation not found or of another shape"),
          "ghostfx: K2_GetComponentLocation of another shape: never called, nothing done, one log line");
    getLoc[0xB4] = 1;

    // ---- back to the real ones ----
    put(fn, 0xD8, thunk);
    GhostRemainsTestSetup(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    LogGhostRemainsFixStats();
}

}  // namespace ghostfx
