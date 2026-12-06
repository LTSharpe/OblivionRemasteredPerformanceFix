// RiddenHorseRemovalFix self-test (S-066), included by selftest.cpp: discovery on the mapped exe (build 19115871): the
// Destroy_Actor handler's AActor::Destroy call (target shape checked), the dismount command's Unreal handler with its docking
// offsets, the undock request, the dock's end (weak Get) and the undock swap (horse class); not found with no copy of the
// site's pattern or with a call target that is not AActor::Destroy; not installed once game code runs; the install (only
// the call's 4 target bytes change; the stub is mov r9,rdi + a jump to the hook); the hook's decision on fake objects.
#pragma once
namespace riddenhorse {

// ---- fake objects ----
constexpr uint32_t kCtrl = 0x2D0, kComp = 0xF48, kWeak = 0x1B4, kState = 0x1B0, kRider = 0xE30, kPcPawn = 0x2D8;
alignas(16) static uint8_t g_pcClass[0x100], g_pcBase[0x100], g_aiClass[0x100], g_horseClass[0x100], g_dockClass[0x100];
alignas(16) static uint8_t g_riderProp[0x100], g_root[0x400];
static bool g_requestMoves = false;
alignas(16) static uint8_t g_pc[0x400], g_ai[0x400], g_horse[0x1000], g_otherHorse[0x1000], g_rider[0x1000], g_comp[0x400];
static int g_destroyed = 0, g_requests = 0;
static void* g_destroyedWhat = nullptr;
static bool g_requestSwaps = false;

struct Name {
    uint32_t index, number;
};
static Name* FakeFName(Name* out, const wchar_t* text, int)
{
    out->number = 0;
    out->index = wcscmp(text, L"PlayerController") == 0 ? 10 : wcscmp(text, L"Rider") == 0 ? 11 : 0;
    return out;
}
static void SetPtr(uint8_t* at, size_t off, const void* v) { memcpy(at + off, &v, 8); }
static void SetName(uint8_t* obj, uint32_t index)
{
    const Name n{index, 0};
    memcpy(obj + 0x18, &n, 8);
}
static bool FakeDestroy(void* actor, bool, bool)
{
    ++g_destroyed;
    g_destroyedWhat = actor;
    return true;
}
static uint8_t FakeRequest(void* comp, bool quick)
{
    if (comp == g_comp && quick) ++g_requests;
    if (g_requestSwaps) SetPtr(g_horse, kCtrl, g_ai), SetPtr(g_pc, kPcPawn, g_rider), SetPtr(g_rider, kCtrl, g_pc);
    if (g_requestMoves) {  // the undock placed the rider 20 m away (at the hidden horse)
        const double at[3] = {1000.0, 2000.0, 300.0};
        memcpy(g_root + 0x280, at, sizeof at);
    }
    return 1;
}
static uint8_t* FakeWeakGet(const void* weak) { return *reinterpret_cast<uint8_t* const*>(weak); }
static uint8_t* FakeDockClass() { return g_dockClass; }
static uint8_t* FakeHorseClass() { return g_horseClass; }
static int g_routed = 0;
static void* g_routedWhat = nullptr;
static uint32_t g_routedReason = 0;
static void FakeRouteEndPlay(void* actor, uint32_t reason)
{
    ++g_routed;
    g_routedWhat = actor;
    g_routedReason = reason;
}

static void Reset(uint8_t state)
{
    for (uint8_t* p : {g_pcClass, g_pcBase, g_aiClass, g_horseClass, g_dockClass, g_riderProp}) memset(p, 0, 0x100);
    memset(g_pc, 0, sizeof g_pc), memset(g_ai, 0, sizeof g_ai), memset(g_horse, 0, sizeof g_horse);
    memset(g_otherHorse, 0, sizeof g_otherHorse), memset(g_rider, 0, sizeof g_rider), memset(g_comp, 0, sizeof g_comp);
    SetName(g_pcClass, 20), SetPtr(g_pcClass, 0x40, g_pcBase), SetName(g_pcBase, 10);  // BP_AltarPlayerController_C : PlayerController
    SetName(g_aiClass, 21);                                                             // an AI controller class
    SetName(g_horseClass, 22), SetPtr(g_horseClass, 0x50, g_riderProp);                 // the horse class declares Rider
    const Name rider{11, 0};
    memcpy(g_riderProp + 0x20, &rider, 8);
    const int32_t size = 8, off = kRider;
    memcpy(g_riderProp + 0x34, &size, 4), memcpy(g_riderProp + 0x44, &off, 4);
    SetName(g_dockClass, 23);
    SetPtr(g_pc, 0x10, g_pcClass), SetPtr(g_ai, 0x10, g_aiClass), SetPtr(g_rider, 0x10, g_dockClass);
    SetPtr(g_horse, 0x10, g_horseClass), SetPtr(g_otherHorse, 0x10, g_horseClass);
    // riding: the player controller on the horse, the horse's AI controller on the rider
    SetPtr(g_horse, kCtrl, g_pc), SetPtr(g_pc, kPcPawn, g_horse), SetPtr(g_horse, kRider, g_rider), SetPtr(g_rider, kCtrl, g_ai);
    SetPtr(g_rider, kComp, g_comp), SetPtr(g_comp, kWeak, g_horse);
    g_comp[kState] = state;
    g_destroyed = g_requests = 0;
    g_destroyedWhat = nullptr;
    g_requestSwaps = false;
    g_requestMoves = false;
    memset(g_root, 0, sizeof g_root);
    const double at[3] = {3000.0, 2000.0, 300.0};
    memcpy(g_root + 0x280, at, sizeof at);
    SetPtr(g_rider, 0x1A0, g_root);
}
static void Fakes(bool on)
{
    opf::RiddenHorseTestFakes f{};
    f.destroy = reinterpret_cast<void*>(&FakeDestroy);
    f.request = reinterpret_cast<void*>(&FakeRequest);
    f.weakGet = reinterpret_cast<void*>(&FakeWeakGet);
    f.dockClass = reinterpret_cast<void*>(&FakeDockClass);
    f.horseClass = reinterpret_cast<void*>(&FakeHorseClass);
    f.fname = reinterpret_cast<void*>(&FakeFName);
    f.routeEndPlay = reinterpret_cast<void*>(&FakeRouteEndPlay);
    f.ctrlOff = kCtrl, f.compOff = kComp, f.weakOff = kWeak, f.stateOff = kState;
    f.on = on;
    opf::RiddenHorseTestSetup(&f);
}
// one case: the kept count's change, the hook's result
static bool Case(void* ctrl, void* pawn, uint64_t* keptDelta)
{
    opf::RiddenHorseStats a{}, b{};
    opf::RiddenHorseRemovalState(nullptr, &a);
    const bool r = opf::RiddenHorseTestWrap(ctrl, pawn);
    opf::RiddenHorseRemovalState(nullptr, &b);
    *keptDelta = b.kept - a.kept;
    return r;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    RiddenHorseInfo d{};
    const bool found = RiddenHorseRemovalDiscover(game, &d);
    const uint8_t* const b = game.base;
    Check(found && d.handler == b + 0x47282D0 && d.site == b + 0x47284F8 && d.destroy == b + 0x2DB6E60 && d.quick == b + 0x4736C80 &&
              d.request == b + 0x48CAD40 && d.dockEnd == b + 0x4854FE0 && d.weakGet == b + 0x1126290 &&
              d.dockClass == b + 0x46B19E0 && d.undockSwap == b + 0x4853A30 && d.horseClass == b + 0x46B3F20,
          "riddenhorse: Destroy_Actor exe+0x47282D0 (Destroy call exe+0x47284F8 -> AActor::Destroy exe+0x2DB6E60), dismount "
          "handler exe+0x4736C80, request exe+0x48CAD40, weak Get exe+0x1126290, horse class exe+0x46B3F20");
    Check(found && d.travelSite == b + 0x387176E && d.routeEndPlay == b + 0x2DC7830,
          "riddenhorse: the seamless travel's RouteEndPlay(actor, LevelTransition) call exe+0x387176E -> exe+0x2DC7830");
    Check(found && d.combatSite2 == b + 0x470C050, "riddenhorse: the combat-set handler's second GetWorld call exe+0x470C050");
    Check(found && d.combatSite == b + 0x470BF1C && d.getWorld == b + 0x2DC0350 && d.playWorld == b + 0x37E3350 &&
              d.engine == b + 0x927E7D8,
          "riddenhorse: the combat-set handler's GetWorld call exe+0x470BF1C -> exe+0x2DC0350; GEngine exe+0x927E7D8, "
          "GetCurrentPlayWorld exe+0x37E3350 (as Destroy_Actor's handler reads them)");
    Check(found && d.ctrlOff == 0x2D0 && d.compOff == 0xF48 && d.stateOff == 0x1B0 && d.weakOff == 0x1B4,
          "riddenhorse: offsets Controller +0x2D0, docking component +0xF48, state +0x1B0, dock actor +0x1B4");
    if (!found) return;
    {
        GameModule g0 = game;
        g0.text.begin = d.site + 1;  // past the only copy of the site's pattern
        RiddenHorseInfo x{};
        Check(!RiddenHorseRemovalDiscover(g0, &x) && LogContains("[riddenhorse] Destroy_Actor's handler not found (0 matches"),
              "riddenhorse: no copy of the site's pattern: not found, one log line");
    }
    {  // the call retargeted to another function of the game (its rel32 points at the dismount handler instead)
        const uint8_t orig[4] = {d.site[1], d.site[2], d.site[3], d.site[4]};
        const int32_t other = static_cast<int32_t>(d.quick - (d.site + 5));
        uint8_t patch[4];
        memcpy(patch, &other, 4);
        const bool setUp = WriteCode(d.site + 1, patch);
        RiddenHorseInfo x{};
        const bool again = setUp && RiddenHorseRemovalDiscover(game, &x);
        if (setUp) WriteCode(d.site + 1, orig);
        Check(setUp && !again && LogContains("[riddenhorse] the handler's destroy call does not go to AActor::Destroy"),
              "riddenhorse: a call target that is not AActor::Destroy: not found, one log line");
    }
    uint8_t handler[0x240];
    memcpy(handler, d.handler, sizeof handler);
    Check(!InstallRiddenHorseRemovalFix(false, true) && !RiddenHorseRemovalState(nullptr, nullptr),
          "riddenhorse: not installed once game code runs (start-up only)");
    {  // the install's failure paths: the travel call not written, the first call put back (or not)
        uint8_t travel[5];
        memcpy(travel, d.travelSite, 5);
        RiddenHorseTestFailInstall(true, false);
        const bool r1 = !InstallRiddenHorseRemovalFix(true, true);
        const bool back1 = memcmp(d.handler, handler, sizeof handler) == 0 && memcmp(d.travelSite, travel, 5) == 0 &&
                           !RiddenHorseRemovalState(nullptr, nullptr);
        Check(r1 && back1 && LogContains("[riddenhorse] could not write the seamless travel's call: RiddenHorseRemovalFix not installed"),
              "riddenhorse: the travel call not written: the Destroy_Actor call put back, nothing installed, one line");
        RiddenHorseTestFailInstall(true, true);
        const bool r2 = !InstallRiddenHorseRemovalFix(true, true);
        RiddenHorseInfo half{};
        const bool reportedInstalled = RiddenHorseRemovalState(&half, nullptr);
        const bool kept = !reportedInstalled && half.stub && d.site[0] == 0xE8 &&
                          d.site + 5 + *reinterpret_cast<const int32_t*>(d.site + 1) == half.stub &&
                          memcmp(d.travelSite, travel, 5) == 0;
        SetRiddenHorseRemovalFix(true);  // a half install stays off
        Reset(4), Fakes(false);
        RiddenHorseTestWrap(g_pc, g_horse);
        Check(r2 && kept && g_destroyed == 1 && g_destroyedWhat == g_pc && g_requests == 0 &&
                  LogContains("the stubs stay with the fix off"),
              "riddenhorse: the first call not put back either: the stub stays with the key off, AActor::Destroy as stock");
        RiddenHorseTestFailInstall(false, false);
        RiddenHorseTestUninstall();
        Check(memcmp(d.handler, handler, sizeof handler) == 0 && memcmp(d.travelSite, travel, 5) == 0,
              "riddenhorse: test set-up undone (both calls as the game has them)");
    }
    Check(InstallRiddenHorseRemovalFix(true, true), "ridden horse removal fix installed");
    RiddenHorseInfo s{};
    if (!Installed(RiddenHorseRemovalState(&s, nullptr), "RiddenHorseRemovalFix (Destroy_Actor's destroy call)")) return;
    const uint8_t* const target = d.site + 5 + *reinterpret_cast<const int32_t*>(d.site + 1);
    Check(d.site[0] == 0xE8 && target == s.stub, "riddenhorse: the handler's AActor::Destroy call goes to the stub");
    const size_t at = static_cast<size_t>(d.site - d.handler);
    bool restSame = true;
    for (size_t i = 0; i < sizeof handler; ++i)
        if ((i < at + 1 || i >= at + 5) && d.handler[i] != handler[i]) restSame = false;
    Check(restSame, "riddenhorse: only the call's 4 target bytes changed in the handler");
    uint8_t want[32] = {};
    const size_t n = RiddenHorseTestBuildStub(want, RiddenHorseTestWrapAddress());
    Check(n == 17 && memcmp(s.stub, want, n) == 0 && s.stub[0] == 0x49 && s.stub[1] == 0x89 && s.stub[2] == 0xF9,
          "riddenhorse: the stub is mov r9,rdi; jmp [rip+0] -> the hook (17 bytes)");
    Check(InstallRiddenHorseRemovalFix(true, true), "riddenhorse: second installation finds the fix in place");

    // the hook's decision on fake objects
    uint64_t kept = 0;
    Reset(4), Fakes(true);
    SetPtr(g_horse, kCtrl, g_ai);
    Case(g_ai, g_horse, &kept);
    Check(g_destroyed == 1 && g_destroyedWhat == g_ai && g_requests == 0 && kept == 0,
          "riddenhorse: an AI controller (a horse nobody rides, any NPC): destroyed as stock, nothing else");
    Reset(4), Fakes(true);
    SetPtr(g_pc, kPcPawn, g_rider);
    Case(g_pc, g_rider, &kept);  // the player's own character (not a horse) with the player controller
    Check(g_destroyed == 1 && g_destroyedWhat == g_pc && g_requests == 0 && kept == 0,
          "riddenhorse: a pawn that is not a horse with the player controller: AActor::Destroy as stock");
    Reset(4), Fakes(true);
    g_requestSwaps = true;
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 1 && g_destroyed == 1 && g_destroyedWhat == g_ai && kept == 0 &&
              *reinterpret_cast<uint8_t**>(g_pc + kPcPawn) == g_rider,
          "riddenhorse: the ridden horse, an undock that swaps at once: one request, then the horse's own controller destroyed");
    Reset(4), Fakes(true);
    g_requestSwaps = g_requestMoves = true;
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 1 && g_destroyed == 1 && LogContains("[riddenhorse] WARNING: the request moved the rider 2000 units"),
          "riddenhorse: a request that moves the rider more than 5 m: a WARNING line with the distance");
    Reset(4), Fakes(true);
    const bool r = Case(g_pc, g_horse, &kept);
    Check(!r && g_requests == 1 && g_destroyed == 0 && kept == 1,
          "riddenhorse: the ridden horse, the controllers not swapped yet: one request, the player controller's Destroy skipped (counted)");
    Reset(0), Fakes(true);
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 0 && g_destroyed == 0 && kept == 1, "riddenhorse: dock state 0: no request (as the command's handler), kept");
    Reset(4), Fakes(true);
    SetPtr(g_rider, kCtrl, nullptr);
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 0 && g_destroyed == 0 && kept == 1, "riddenhorse: the rider has no controller: no request, kept");
    Reset(4), Fakes(true);
    SetPtr(g_rider, kCtrl, g_pc);
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 0 && g_destroyed == 0 && kept == 1, "riddenhorse: the rider's controller is a player controller: no request, kept");
    Reset(4), Fakes(true);
    g_ai[0x0B] = 0x20;  // flags +8: 0x20000000 (gone)
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 0 && g_destroyed == 0 && kept == 1, "riddenhorse: the rider's controller is being destroyed: no request, kept");
    Reset(4), Fakes(true);
    SetPtr(g_horse, kRider, nullptr);
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 0 && g_destroyed == 0 && kept == 1, "riddenhorse: no rider: no request, kept");
    Reset(4), Fakes(true);
    SetPtr(g_comp, kWeak, g_otherHorse);
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 0 && g_destroyed == 0 && kept == 1, "riddenhorse: the rider docked to another horse: no request, kept");
    Reset(4), Fakes(true);
    SetPtr(g_rider, 0x10, g_aiClass);  // a rider that is not of the docking class
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 0 && g_destroyed == 0 && kept == 1, "riddenhorse: a rider of another class: no request, kept");
    Reset(4), Fakes(false);
    Case(g_pc, g_horse, &kept);
    Check(g_requests == 0 && g_destroyed == 1 && g_destroyedWhat == g_pc && kept == 0,
          "riddenhorse: key off: AActor::Destroy on the player controller as stock");
    // the seamless travel's end-play loop: RouteEndPlay(actor, LevelTransition) of the horse the player controller possesses
    {
        RiddenHorseStats t0{}, t1{};
        auto reset = [](uint8_t state) {
            Reset(state);
            Fakes(true);
            g_routed = 0;
            g_routedWhat = nullptr;
            g_rider[0x5D] = 0x10;  // the rider still plays (kept by the travel)
        };
        reset(4);
        g_requestSwaps = true;
        RiddenHorseRemovalState(nullptr, &t0);
        RiddenHorseTestTravel(g_horse, 1);
        RiddenHorseRemovalState(nullptr, &t1);
        Check(g_requests == 1 && g_routed == 1 && g_routedWhat == g_horse && g_routedReason == 1 &&
                  *reinterpret_cast<uint8_t**>(g_pc + kPcPawn) == g_rider && t1.travelChecks == t0.travelChecks + 1 &&
                  LogContains("the travel ends the horse") && g_destroyed == 0,
              "riddenhorse: the travel ends the ridden horse: one undock request first (the player controller on the rider), "
              "then RouteEndPlay as stock");
        reset(4);
        RiddenHorseTestTravel(g_horse, 3);  // RemovedFromWorld
        RiddenHorseTestTravel(g_horse, 0);  // Destroyed
        Check(g_requests == 0 && g_routed == 2, "riddenhorse: other end-play reasons: RouteEndPlay only");
        reset(4);
        SetPtr(g_horse, kCtrl, g_ai);  // a horse nobody rides
        RiddenHorseTestTravel(g_horse, 1);
        RiddenHorseTestTravel(g_rider, 1);  // a character (not a horse)
        Check(g_requests == 0 && g_routed == 2, "riddenhorse: a horse with an AI controller, a character: RouteEndPlay only");
        reset(5);  // an undock under way
        RiddenHorseTestTravel(g_horse, 1);
        Check(g_requests == 0 && g_routed == 1 && LogContains("WARNING: the travel ends the horse"),
              "riddenhorse: dock state 5 (undock under way): no second request, RouteEndPlay, a WARNING line");
        reset(4);
        g_rider[0x5D] = 0x18;  // the rider ends play too (not kept)
        RiddenHorseTestTravel(g_horse, 1);
        Check(g_requests == 0 && g_routed == 1, "riddenhorse: the rider ends play too: no request, RouteEndPlay");
        reset(4);
        SetPtr(g_rider, kCtrl, nullptr);
        RiddenHorseTestTravel(g_horse, 1);
        Check(g_requests == 0 && g_routed == 1, "riddenhorse: the rider has no controller: no request, RouteEndPlay");
        Reset(4), Fakes(false);
        g_routed = 0;
        g_rider[0x5D] = 0x10;
        RiddenHorseTestTravel(g_horse, 1);
        Check(g_requests == 0 && g_routed == 1, "riddenhorse: key off: RouteEndPlay only");
    }
    // the combat-set handler's world: a pawn without a world gets the play world; with a world, untouched; no play world: stock
    {
        static uint8_t world[0x40], play[0x40], pawn[0x40];
        static uint8_t* worldOf = nullptr;
        static uint8_t* playOut = nullptr;
        static int playCalls = 0;
        static void* engineObj = pawn;  // any non-null engine
        struct F {
            static uint8_t* GetWorld(const void*) { return worldOf; }
            static uint8_t* PlayWorld(void*, void*) { ++playCalls; return playOut; }
        };
        RiddenHorseTestWorldFakes(reinterpret_cast<void*>(&F::GetWorld), reinterpret_cast<void*>(&F::PlayWorld), &engineObj);
        Reset(4), Fakes(true);
        RiddenHorseStats w0{}, w1{};
        RiddenHorseRemovalState(nullptr, &w0);
        worldOf = world, playOut = play, playCalls = 0;
        void* const r1 = RiddenHorseTestCombatWorld(pawn, false);
        Check(r1 == world && playCalls == 0, "riddenhorse: combat set, a pawn with a world: its world, the play world not asked");
        worldOf = nullptr;
        void* const r2 = RiddenHorseTestCombatWorld(pawn, false);
        RiddenHorseRemovalState(nullptr, &w1);
        Check(r2 == play && playCalls == 1 && w1.worldless == w0.worldless + 1 &&
                  LogContains("[riddenhorse] combat-set update for the pawn"),
              "riddenhorse: combat set, a pawn without a world: the play world, counted, logged");
        playOut = nullptr;
        void* const r3 = RiddenHorseTestCombatWorld(pawn, false);
        Check(r3 == nullptr, "riddenhorse: combat set, no play world either: the game's null (stock)");
        playOut = play;
        playCalls = 0;
        void* const rAdd = RiddenHorseTestCombatWorld(pawn, true);
        Check(rAdd == nullptr && playCalls == 0, "riddenhorse: combat set, an ADD for a pawn without a world: the game's null (only a remove is redirected)");
        playOut = play;
        Fakes(false);
        void* const r4 = RiddenHorseTestCombatWorld(pawn, false);
        Check(r4 == nullptr, "riddenhorse: combat set with the key off: the game's value");
        RiddenHorseTestWorldFakes(s.getWorld, s.playWorld, reinterpret_cast<void**>(s.engine));
        uint8_t cs[32] = {};
        const size_t cn = RiddenHorseTestBuildCombatStub(cs, s.stub);
        const uint8_t* const site3 = d.combatSite + 5 + *reinterpret_cast<const int32_t*>(d.combatSite + 1);
        const uint8_t* const site4 = d.combatSite2 + 5 + *reinterpret_cast<const int32_t*>(d.combatSite2 + 1);
        Check(cn == 17 && cs[0] == 0x48 && cs[1] == 0x8B && cs[2] == 0xD6 && d.combatSite[0] == 0xE8 && site3 == s.stub + 64 &&
                  d.combatSite2[0] == 0xE8 && site4 == site3 && memcmp(site3, cs, 9) == 0,
              "riddenhorse: both of the combat-set handler's GetWorld calls go to one stub mov rdx,rsi; jmp [rip+0] (the add/remove flag)");
    }
    LogRiddenHorseRemovalStats();
    Check(LogContains("[riddenhorse] after the skipped Destroy: the player controller"),
          "riddenhorse: the stats line reports where the player controller is after a skipped Destroy");
    // the found functions back, key off (later tests do not use them; the installed hook calls AActor::Destroy as stock)
    RiddenHorseTestFakes back{};
    back.destroy = s.destroy, back.request = s.request, back.weakGet = s.weakGet, back.dockClass = s.dockClass;
    back.horseClass = s.horseClass, back.fname = reinterpret_cast<void*>(FindFNameCtor());
    back.routeEndPlay = nullptr;  // keeps the found AActor::RouteEndPlay
    back.ctrlOff = s.ctrlOff, back.compOff = s.compOff, back.weakOff = s.weakOff, back.stateOff = s.stateOff, back.on = false;
    RiddenHorseTestSetup(&back);
}

}  // namespace riddenhorse
