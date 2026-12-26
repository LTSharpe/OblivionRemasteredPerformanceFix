// MenuFigureKeepCloth and the refresh call it shares with AppearanceRefreshCloth and MenuPreviewRefreshOnce (menufigure 2026-12-23, S-051 / S-071),
// included by selftest_clothreg.h: the sites by pattern on the mapped exe, one patch for all keys, then the keeping rule on fake cloth
// components and proxies through ClothRegisterLite's own hooks.
#pragma once
#include <array>
#include <cmath>

namespace mfg {
using namespace opf;

inline void SiteSelfTest(const GameModule& game)
{
    uint8_t* const b = game.base;
    const std::array<uint8_t, 6> stock{0xFF, 0x90, 0xA8, 0x0A, 0, 0};
    const bool known = game.timeDateStamp == 0xF19077A4u;
    uint8_t* call = nullptr;
    uint32_t slot = 0;
    FigureRefreshTestSite(nullptr, 0, false);
    const char* why = FigureRefreshFind(game, &call, &slot);
    Check(known ? !why && call == b + 0x46B2B7E && slot == 0xAA8 && !memcmp(call, stock.data(), 6) : true,
          "menu figure: RefreshAppearance's call [rax+0xAA8] exe+0x46B2B7E found once, untouched before a key asks");
    FigureClothFns f{};
    why = MenuFigureClothFind(game, &f);
    auto is = [&](auto fn, uint32_t rva) { return reinterpret_cast<uint8_t*>(fn) == b + rva; };
    if (why) printf("      (menu figure: %s not found)\n", why);
    Check(known ? !why && is(f.fill, 0x53CA0D0) && is(f.update, 0x53BFF30) && is(f.place, 0x53BBC30) && is(f.wait, 0x53C9590) && is(f.empty, 0x3084EC0) : true,
          "menu figure: the cloth proxy's fill, update, place, wait and emptying functions, and every offset's pattern, found once each");
    if (FigureRefreshFind(game, &call, &slot)) return;
    std::array<uint8_t, 6> was;
    memcpy(was.data(), call, 6);
    Check(!InstallAppearanceRefreshCloth(false) && !InstallMenuFigure(false, true) && !InstallMenuFigure(true, false) && !memcmp(call, was.data(), 6),
          "menu figure: loaded late, or without ClothRegisterLite: nothing written");
    const bool one = InstallAppearanceRefreshCloth(true);
    uint8_t first[6];
    memcpy(first, call, 6);
    const uint8_t* const stub = RipTarget(call, 1, 5);
    const uint8_t want[9] = {0x49, 0x89, 0xD8, 0xFF, 0x25, 0, 0, 0, 0};
    Check(one && first[0] == 0xE8 && first[5] == 0x90 && !memcmp(stub, want, sizeof want), "menu figure: AppearanceRefreshCloth takes the call over (call stub; nop)");
    uint8_t* again = nullptr;
    const bool two = InstallMenuFigure(true, true);
    Check(two && !memcmp(call, first, 6) && !FigureRefreshFind(game, &again, &slot) && again == call,
          "menu figure: MenuFigureKeepCloth after it: installed, the call written once, and still found for a third key");
    WriteCode(call, was);  // MenuPreviewRefreshOnce's test reads the call as the game has it
    FigureRefreshTestSite(nullptr, 0, false);
}

// ---- fakes: the menu's character, a clothing piece (its child actor), GUObjectArray, and whole cloth proxies ----
alignas(16) uint8_t g_figure[0x80], g_other[0x80], g_piece[0x80], g_link[0x80];  // g_link: the child actor component
alignas(16) uint8_t g_clsFigure[0x80], g_clsOther[0x80], g_clsPiece[0x80], g_prop[0x80];
alignas(16) uint8_t g_items[8 * 24], g_array[0x40];
uint8_t* g_chunk = g_items;
struct FakeProxy { uint8_t px[0x100], ctx[0x100], sol[0x480], evo[0x6A0], cloth[0x100]; uint8_t* cloths[1]; };
alignas(16) FakeProxy g_px[4];
int g_nextPx = 0;
std::string g_seq;
float g_dt = -1;
template <class T> void Put(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }
template <class T> T Get(const uint8_t* p, size_t off) { T v; memcpy(&v, p + off, sizeof v); return v; }

void* MakeProxy(uint8_t* comp)
{
    FakeProxy& p = g_px[g_nextPx++ & 3];
    memset(&p, 0, sizeof p);
    p.cloths[0] = p.cloth;
    Put(p.px, 0x58, comp), Put(p.px, 0x60, p.ctx + 0), Put(p.px, 0x68, p.evo + 0), Put(p.px, 0x78, p.sol + 0), Put(p.px, 0x90, p.cloths + 0);
    Put(p.px, 0x98, 1), Put(p.px, 0xDC, 3.f), Put(p.px, 0xE0, uint8_t{1}), Put(p.px, 0xE4, 0.1f);
    Put(p.sol, 0x68, p.evo + 0), Put(p.sol, 0x2B8, 5.f), Put(p.sol, 0x408, uint8_t{1}), Put(p.evo, 0x690, 5.f);
    return p.px;
}
inline uint64_t* FakeFName(uint64_t* out, const wchar_t* name, int)
{
    *out = !wcscmp(name, L"BP_InventoryPlayer_C") ? 501 : !wcscmp(name, L"ParentComponent") ? 502 : !wcscmp(name, L"SkeletalMeshAsset") ? 503 : 0;
    return out;
}
void Fill(uint8_t* ctx, const uint8_t*, float dt, float, bool init, const void* cache)
{
    g_seq += dt == 0 && !init && !cache ? 'F' : '?';
    for (int i = 0; i < 4; ++i) Put(ctx, 0x10 + 8 * i, 0.5 + i);
    for (int i = 0; i < 3; ++i) Put(ctx, 0x30 + 8 * i, 100.0 + i);
    Put(ctx, 0, dt);
}
void Place(uint8_t*, const double* at, bool reset) { g_seq += reset && at[0] == 100 && at[2] == 102 ? 'P' : '?'; }
void Update(uint8_t* sol, float dt)
{
    g_dt = dt;
    const uint8_t* const cloth = g_px[(sol - g_px[0].sol) / sizeof(FakeProxy)].cloth;
    g_seq += cloth[0x44] == 1 && Get<double>(sol, 0x290) == 0.5 && Get<double>(sol, 0x2A8) == 3.5 && Get<float>(sol, 0x2B8) == 0 ? 'U' : '?';
}
void Wait(uint8_t* px) { g_seq += 'W', Put(px, 0, uint64_t{0}); }
void Empty(uint8_t* map) { g_seq += (map - g_px[0].px) % sizeof(FakeProxy) == 8 ? 'E' : '?'; }

void Object(uint8_t* o, int32_t index, uint8_t* cls, uint8_t* outer, int32_t serial)
{
    Put(o, 0x0C, index), Put(o, 0x10, cls), Put(o, 0x20, outer);
    Put(g_items, index * 24, o), Put(g_items, index * 24 + 8, int32_t{0}), Put(g_items, index * 24 + 16, serial);
}

// ---- the figure's hair through the frames of a page change (inv28 2026-12-25). A made-up figure whose refresh does what the game's does: the four parts (hair,
// beard, moustache, eyebrows) get new components without a mesh, and the meshes come in the next TickObjects. A made-up frame in the engine's order:
// the frame's end (the cap hook) > a change before the ticks (a script) > TickObjects > the draw > a change after the draw (made up: not seen in the game).
alignas(16) uint8_t g_hFigure[0x1000], g_hCtrl[0x200], g_hHead[0x1100], g_hMap[4 * 32], g_hComp[8][0x80], g_hCls[0x80], g_hProp[0x80], g_hItems[16 * 24], g_hArray[0x40], g_hMesh[8];
uint8_t* g_hChunk = g_hItems;
void* g_hVt[0xAA8 / 8 + 1];
int g_hRound = 0, g_hRuns = 0;
bool g_hPending = false;
void HairPart(int32_t index, uint8_t* o, uint8_t* cls)
{
    static int32_t serial = 100;
    Put(o, 0x0C, index), Put(o, 0x10, cls);
    Put(g_hItems, index * 24, o), Put(g_hItems, index * 24 + 8, int32_t{0}), Put(g_hItems, index * 24 + 16, ++serial);
}
void HairRefresh(void*, uint32_t)
{
    ++g_hRuns, g_hRound ^= 4, g_hPending = true;
    for (int i = 0; i < 4; ++i) {
        uint8_t* const comp = g_hComp[g_hRound + i];
        memset(comp, 0, sizeof g_hComp[0]);
        HairPart(4 + g_hRound + i, comp, g_hCls);
        Put(g_hItems, (4 + (g_hRound ^ 4) + i) * 24 + 8, int32_t{1 << 29});  // the old one is destroyed
        Put(g_hMap, i * 32, static_cast<uint8_t>(i)), Put(g_hMap, i * 32 + 8, comp);
    }
}
int HairOn()  // parts with a mesh now
{
    int n = 0;
    for (int i = 0; i < 4; ++i) n += Get<uint8_t*>(Get<uint8_t*>(g_hMap, i * 32 + 8), 0x70) != nullptr;
    return n;
}
inline void HairSelfTest()
{
    using namespace clr;
    memset(g_hItems, 0, sizeof g_hItems), memset(g_hHead, 0, sizeof g_hHead);
    Put(g_hArray, 0x10, &g_hChunk), Put(g_hArray, 0x24, int32_t{16});
    Put(g_hCls, 0x18, uint64_t{79}), Put(g_hCls, 0x50, g_hProp + 0), Put(g_hProp, 0x20, uint64_t{503}), Put(g_hProp, 0x44, int32_t{0x70});
    HairPart(1, g_hFigure, g_clsFigure), HairPart(2, g_hHead, g_clsOther);
    g_hVt[0xAA8 / 8] = reinterpret_cast<void*>(&HairRefresh);
    Put(g_hFigure, 0, g_hVt + 0), Put(g_hFigure, 0xF58, g_hCtrl + 0);
    Put(g_hCtrl, 0xE4, int32_t{2}), Put(g_hCtrl, 0xE8, Get<int32_t>(g_hItems, 2 * 24 + 16));
    Put(g_hHead, 0x1070, g_hMap + 0), Put(g_hHead, 0x1078, int32_t{4}), Put(g_hHead, 0x1080, uint32_t{0xF});
    MenuFigurePageTestSetup([] { return true; }, [](void*, const uint8_t*) { return true; }, [](const void* who) { return who == g_hFigure ? 1 : -1; },
                            [](const void*) { return true; }, g_hArray);
    HairRefresh(nullptr, 0);  // dressed when it was made
    // `change`: 0 none, 1 before the ticks, 2 after the draw. Returns the parts in the picture; `start` = at the frame's start, where the test rig reads
    int start = 0, meshed = 0, parts = 0;
    (void)meshed, (void)parts;  // read in the lab build only
    auto frame = [&](int change) {
        MenuFigurePageEdge();
        start = HairOn();
        if (change == 1) FigureRefreshTestEntry(g_hFigure, 15, g_frame);
        if (g_hPending) { g_hPending = false; for (int i = 0; i < 4; ++i) Put(Get<uint8_t*>(g_hMap, i * 32 + 8), 0x70, g_hMesh + 0); }
        const int picture = HairOn();
        if (change == 2) FigureRefreshTestEntry(g_hFigure, 15, g_frame);
        return picture;
    };
    frame(1);  // the opening's: runs where it is
    for (int i = 0; i < 4; ++i) frame(0);
    SetMenuFigurePageLater(false);
    int runs = g_hRuns;
    const bool key0 = frame(1) == 4 && frame(0) == 4 && start == 4 && g_hRuns == runs + 1;
    const bool after0 = frame(2) == 4 && frame(0) == 4 && start == 0 && frame(0) == 4 && start == 4 && g_hRuns == runs + 2;
    Check(key0 && after0, "figure's hair, a refresh at once: in every picture; at the start of the next frame it is there after a change before the ticks, not there after one behind the draw");
    SetMenuFigurePageLater(true);
    runs = g_hRuns;
    const bool held = frame(1) == 4 && g_hRuns == runs && MenuFigurePageTestWaiting();
    const bool next = frame(0) == 4 && start == 0 && g_hRuns == runs + 1 && frame(0) == 4 && start == 4;
    Check(held && next, "figure's hair: the refresh that waits: in every picture, and at the start of the next frame as after a change behind the draw");
    MenuFigurePageEdge();
}

// kc = the cloth component of selftest_clothreg.h's kept robe (its refresh: three Blueprint rebuilds of kc)
inline void KeepSelfTest(uint8_t* kc)
{
    using namespace clr;
    memset(g_items, 0, sizeof g_items), memset(g_array, 0, sizeof g_array);
    Put(g_array, 0x10, &g_chunk), Put(g_array, 0x24, int32_t{8});
    Put(g_clsFigure, 0x18, uint64_t{501}), Put(g_clsOther, 0x18, uint64_t{77}), Put(g_clsPiece, 0x18, uint64_t{78});
    Put(g_clsPiece, 0x50, g_prop + 0), Put(g_prop, 0x20, uint64_t{502}), Put(g_prop, 0x44, int32_t{0x60});
    Object(g_figure, 1, g_clsFigure, nullptr, 11);
    Object(g_other, 2, g_clsOther, nullptr, 12);
    Object(g_piece, 3, g_clsPiece, nullptr, 13);
    Object(g_link, 4, g_clsPiece, g_figure, 14);
    Object(kc, 5, g_clsPiece, g_piece, 0);  // (no weak pointer to it yet: no serial number)
    Put(g_piece, 0x60, int32_t{4}), Put(g_piece, 0x64, int32_t{14});
    Put(g_figure, 0, g_apprVt + 0), Put(g_other, 0, g_apprVt + 0);
    for (int i = 0; i < 3; ++i) Put(kc, 0x2A0 + 8 * i, 1.0);
    *reinterpret_cast<void**>(kc) = g_vt;
    kc[g_regOff] |= 1;
    *reinterpret_cast<int32_t*>(kc + 0x928) = 1;
    Proxy(kc) = reinterpret_cast<void*>(0x70000);
    g_s = Script{kc, false, false, false, false};
    g_figureProxy = &MakeProxy;
    const FigureClothFns fns{&Fill, &Update, &Place, &Wait, &Empty};
    uint8_t* const code0 = reinterpret_cast<uint8_t*>(0x1000);
    int rules = 0;
    auto refresh = [&](uint8_t* who) {
        *reinterpret_cast<uint8_t**>(g_frame + 0x20) = code0;
        g_seq.clear();
        const int b0 = g_builds, r0 = g_rules;
        RunFigureRefresh(who, 2);
        rules = g_rules - r0;
        return g_builds - b0;
    };
    auto fresh = [&] {
        FigureRefreshTestSite(nullptr, 0xAA8, true);
        MenuFigureTestSetup(fns, reinterpret_cast<void*>(&FakeFName), g_array);
        ClothKeepRecordTestSetup(reinterpret_cast<void*>(&FakeKeptAsset), reinterpret_cast<void*>(&FakeKeptPhys), 0x920);
    };
    fresh();
    SetAppearanceRefreshCloth(0);
    SetMenuFigureKeepCloth(0);
    Check(refresh(g_figure) == 3 && rules == 3 && g_seq.empty() && !MenuFigureWants(), "menu figure 0: the piece's 3 rebuilds as in the game (3 rule sets)");
    SetMenuFigureKeepCloth(1);
    Check(refresh(g_figure) == 3 && rules == 1 && g_seq.empty(), "menu figure 1: no record yet: built, inside the cloth window (one rule set) without AppearanceRefreshCloth");
    g_keptRebuilds = 1;
    void* const p = Proxy(kc);
    FakeProxy& fp = *reinterpret_cast<FakeProxy*>(p);
    Check(refresh(g_figure) == 0 && rules == 0 && Proxy(kc) == p && g_seq == "FPUE" && g_dt == 0 && *reinterpret_cast<uint8_t**>(g_frame + 0x20) == code0 + 1,
          "menu figure 1: unchanged: left out (proxy kept, the thunk's P_FINISH done), started again as the constructor ends");
    Check(Get<float>(fp.px, 0xDC) == 0 && fp.px[0xE0] == 0 && Get<float>(fp.sol, 0x2B8) == 0 && Get<float>(fp.evo, 0x690) == 0 && fp.cloth[0x44] == 1 && fp.cloth[0x45] == 0,
          "menu figure 1: the restarted cloth: first step, both clocks at 0, reset asked, no teleport");
    Put(fp.px, 0, uint64_t{1});
    Check(refresh(g_figure) == 0 && g_seq == "WFPUE" && MenuFigureTestCounts().waited == 1, "menu figure 1: a running step is waited for first, as the game's rebuild does");
    Put(g_items, 5 * 24 + 16, int32_t{15});
    Check(refresh(g_figure) == 0, "menu figure 1: the component got its serial number since: the same component");
    Put(g_items, 5 * 24 + 16, int32_t{16});
    Check(refresh(g_figure) == 1 && refresh(g_figure) == 0, "menu figure 1: another component at the same address: built, then kept");

    // each reason to build, once; the refresh after it keeps again
    auto rebuilds = [&](auto change, auto count) {
        const MenuFigureCounts c0 = MenuFigureTestCounts();
        change();
        const int n = refresh(g_figure);
        const bool named = count(MenuFigureTestCounts()) == count(c0) + 1;
        return n == 1 && named && g_seq.empty() && refresh(g_figure) == 0;
    };
    const auto changed = [](const MenuFigureCounts& c) { return c.changed; };
    Check(rebuilds([&] { *reinterpret_cast<void**>(kc + 0x5E0) = reinterpret_cast<void*>(0xA9); }, changed), "menu figure 1: another cloth asset: built");
    Check(rebuilds([&] { *reinterpret_cast<void**>(kc + 0x7A0) = reinterpret_cast<void*>(0xB9); }, changed), "menu figure 1: another physics asset: built");
    Check(rebuilds([&] { g_keptColl[0][0] = reinterpret_cast<void*>(0xC9); }, changed), "menu figure 1: other cloth settings: built");
    Check(rebuilds([&] { Proxy(kc) = MakeProxy(kc); }, changed), "menu figure 1: a simulation this did not see built: built");
    Check(rebuilds([&] { Put(kc, 0x2B0, 1.01); }, [](const MenuFigureCounts& c) { return c.scale; }), "menu figure 1: another scale: built");
    Put(kc, 0x2B0, 1.01 + 1e-9);
    Check(refresh(g_figure) == 0, "menu figure 1: a scale that differs by rounding only: kept");
    const auto refused = [](const MenuFigureCounts& c) { return c.refused; };
    Check(rebuilds([&] { Put(static_cast<uint8_t*>(Proxy(kc)), 0x58, g_other + 0); }, refused), "menu figure 1: a simulation of another component: built");
    Check(rebuilds([&] { Put(static_cast<uint8_t*>(Proxy(kc)), 0x98, 0); }, refused), "menu figure 1: a simulation without cloths: built");
    Check(rebuilds([&] { Get<uint8_t*>(static_cast<uint8_t*>(Proxy(kc)), 0x78)[0x408] = 0; }, refused), "menu figure 1: a solver that is switched off: built");
    g_keptSetAsset = true;
    const int withAsset = refresh(g_figure);
    g_keptSetAsset = false;
    Check(withAsset == 2 && rules == 1 && refresh(g_figure) == 0,
          "menu figure 1: built for its asset earlier in the same refresh: the Blueprint's rebuild runs too, as in the game");
    kc[g_regOff] &= ~1;
    Check(refresh(g_figure) == 1, "menu figure 1: an unregistered component: the game's build");
    kc[g_regOff] |= 1;
    refresh(g_figure);

    // whose cloth it is
    Check(refresh(g_figure) == 0 && refresh(g_other) == 1, "menu figure 1: a refresh of another character: nothing left out");
    refresh(g_figure);
    Put(g_link, 0x20, g_other + 0);
    Check(refresh(g_figure) == 1 && refresh(g_figure) == 1, "menu figure 1: a part that is not on the menu's character: built, never recorded");
    Put(g_link, 0x20, g_figure + 0);
    Check(refresh(g_figure) == 1 && refresh(g_figure) == 0, "menu figure 1: back on it: recorded, then kept");
    Put(g_items, 4 * 24 + 16, int32_t{99});
    Check(refresh(g_figure) == 1, "menu figure 1: the piece's parent link is stale: built");
    Put(g_items, 4 * 24 + 16, int32_t{14});
    Put(kc, 0x20, g_figure + 0);
    Check(refresh(g_figure) == 1 && refresh(g_figure) == 0, "menu figure 1: a cloth component of the character itself: kept too");
    Put(kc, 0x20, g_piece + 0);

    {   // 16 records: other parts of the character push the oldest one out
        static uint8_t many[16][0x2C0];
        ClothInputs in{};
        refresh(g_figure);
        for (int i = 0; i < 16; ++i) {
            if (i == 15) Check(refresh(g_figure) == 0, "menu figure 1: 15 more parts noted: still kept");
            Object(many[i], 6, g_clsPiece, g_piece, 20 + i);
            in.comp = many[i], in.proxy = many[i];
            MenuFigureBuilt(many[i], &in, 'R');
        }
        Check(refresh(g_figure) == 1 && refresh(g_figure) == 0, "menu figure 1: 16 more: its record is gone: built, then kept");
    }

    // off
    SetClothRegisterLite(0);
    Check(refresh(g_figure) == 1, "menu figure 1, ClothRegisterLite off: the game's build");
    SetClothRegisterLite(3);
    refresh(g_figure);
    Check(refresh(g_figure) == 0, "menu figure 1: ClothRegisterLite back on: kept");
    SetMenuFigureKeepCloth(0);
    Check(refresh(g_figure) == 1 && rules == 1 && g_seq.empty(), "menu figure 1 -> 0 while the game runs: the game's build");
    SetMenuFigureKeepCloth(1);
    Check(refresh(g_figure) == 1 && refresh(g_figure) == 0, "menu figure 0 -> 1: the simulation built meanwhile is not the recorded one: built, then kept");
    {   // while the key is 0: built for another size, at the same address; then the size goes back
        void* const same = Proxy(kc);
        SetMenuFigureKeepCloth(0);
        Put(kc, 0x2B0, 1.05);
        --g_nextPx;
        refresh(g_figure);
        const bool there = Proxy(kc) == same;
        Put(kc, 0x2B0, 1.01);
        SetMenuFigureKeepCloth(1);
        Check(there && refresh(g_figure) == 1 && refresh(g_figure) == 0, "menu figure 0 -> 1: built meanwhile for another size at the same address: no old record, built, then kept");
    }
    {   // MenuPreviewRefreshOnce in front of it: what it lets run takes the same way
        static int s_outer = 0;
        SetFigureRefreshOuter([](void* self, uint32_t flags, const uint8_t* frame) { s_outer += frame == g_frame, RunFigureRefresh(self, flags); });
        const int b0 = g_builds;
        g_seq.clear();
        FigureRefreshTestEntry(g_figure, 2, g_frame);
        const bool through = s_outer == 1 && g_builds == b0 && g_seq == "FPUE";
        SetFigureRefreshOuter(nullptr);
        FigureRefreshTestEntry(g_figure, 2, g_frame);
        Check(through && s_outer == 1 && g_builds == b0 && g_seq == "FPUEFPUE", "menu figure 1: with another key's rule in front, and without: the same way");
    }
    SetMenuFigureKeepCloth(2);
    Check(refresh(g_figure) == 0 && g_seq == "FPUE", "menu figure: 2 reads as 1 in the public build");
    SetMenuFigureKeepCloth(0);
    {   // TabPageAhead: the refresh of a change between Character and Inventory runs at the frame's end
        static bool may = true, page = true, shieldSafe = true;
        static int shown = 1;
        const uint32_t gtWas = NpcPacingTestGameThread(GetCurrentThreadId());
        g_keptRebuilds = 3;
        fresh();
        auto start = [&] {
            may = page = shieldSafe = true, shown = 1;
            MenuFigurePageTestSetup([] { return may; }, [](void*, const uint8_t*) { return page; }, [](const void* who) { return who == g_figure ? shown : -1; },
                                    [](const void*) { return shieldSafe; }, g_array);
            FigureRefreshTestEntry(g_figure, 15, g_frame);  // the opening's: nothing ran as shown yet, so it runs
        };
        auto ran = [&](uint8_t* who, uint32_t flags = 15) {
            const int b0 = g_builds;
            FigureRefreshTestEntry(who, flags, g_frame);
            return g_builds - b0;
        };
        int b0 = g_builds;
        start();
        Check(g_builds == b0 + 3 && !MenuFigurePageTestWaiting(), "page change's refresh: the opening's runs where it is");
        const bool held = ran(g_figure) == 0 && MenuFigurePageTestWaiting();
        b0 = g_builds;
        MenuFigurePageEdge();
        const bool once = g_builds == b0 + 3 && !MenuFigurePageTestWaiting();
        MenuFigurePageEdge();
        Check(held && once && g_builds == b0 + 3, "page change's refresh: waits for the frame's end and runs there, once");
        Check(ran(g_figure) == 0 && ran(g_other) == 6 && !MenuFigurePageTestWaiting(), "page change's refresh: another refresh in the frame: the waiting one first, then that one");
        ran(g_figure), page = false;
        Check(ran(g_figure) == 6 && !MenuFigurePageTestWaiting(), "page change's refresh: a further one of the figure by another script: both run");
        page = true;
        Check(ran(g_figure, 2) == 3, "page change's refresh: other flags: at once");
        Check(ran(g_figure) == 3 && ran(g_figure) == 0, "page change's refresh: after a part of a refresh a full one is needed first");
        Put(g_items, 1 * 24 + 16, int32_t{99});
        b0 = g_builds;
        Check(MenuFigurePageEdge() == 0 && g_builds == b0 && !MenuFigurePageTestWaiting(), "page change's refresh: the figure is gone at the frame's end: nothing runs");
        Put(g_items, 1 * 24 + 16, int32_t{11});
        start(), may = false;
        Check(ran(g_figure) == 3, "page change's refresh: not such a page change: at once");
        may = true, shown = 0, ran(g_figure), MenuFigurePageEdge(), shown = 1;
        Check(ran(g_figure) == 3 && ran(g_figure) == 0, "page change's refresh: the page before hid the figure: at once");
        start(), MenuFigurePageForget();
        Check(ran(g_figure) == 3, "page change's refresh: the menu was closed since: at once");
        SetMenuFigurePageLater(false);
        Check(ran(g_figure) == 3, "page change's refresh: key off: at once");
        SetMenuFigurePageLater(true), ran(g_figure), SetMenuFigurePageLater(false);
        b0 = g_builds, MenuFigurePageEdge();
        Check(g_builds == b0 + 3, "page change's refresh: switched off while it waits: it still runs");
        start(), ran(g_figure), SetMenuFigurePageLater(true), MenuFigurePageForget();
        b0 = g_builds, MenuFigurePageEdge();
        Check(g_builds == b0 + 3, "page change's refresh: the menu closed while it waits: it still runs at the frame's end");
        start(), ran(g_figure), shieldSafe = false, g_apprFlags = 0;
        MenuFigurePageEdge();
        uint64_t n[4];
        MenuFigurePageTestCounts(n);
        Check(g_apprFlags == 7 && n[0] == 1 && n[3] == 1 && n[1] == 0 && n[2] == 0, "page change's refresh: a shield alone was put on since: its hidden state is left as its script chose it");
        shieldSafe = true;
        Check(ran(g_figure) == 3 && g_apprFlags == 15, "page change's refresh: after that one, the next full one runs at once");
        Check(ran(g_figure) == 0 && ran(g_other) == 6, "page change's refresh: and waits again; another character's runs it first");
        MenuFigurePageTestCounts(n);
        Check(n[0] == 2 && n[1] == 1 && n[2] == 0, "page change's refresh: early runs are counted apart");
        HairSelfTest();
        MenuFigurePageTestSetup(nullptr, nullptr, nullptr, nullptr, nullptr);
        NpcPacingTestGameThread(gtWas);
    }
    MenuFigureTestSetup(FigureClothFns{}, nullptr, nullptr);
    FigureRefreshTestSite(nullptr, 0, false);
    g_figureProxy = nullptr;
    g_keptRebuilds = 3;
    Put(kc, 0x0C, int32_t{0}), Put(kc, 0x10, uint64_t{0});
    *reinterpret_cast<uint8_t**>(kc + 0x20) = g_actor[6];
    Proxy(kc) = reinterpret_cast<void*>(0x70000);
}
}  // namespace mfg
