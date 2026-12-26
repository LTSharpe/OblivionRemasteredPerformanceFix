// MenuPreviewRefreshOnce self-test (mapplay 2026-12-15, S-051), included by selftest.cpp: the two sites found by their patterns at
// the known places on the mapped exe (build 19115871), the call site's stub run on test memory, and the holding rule on fake
// script frames: the refreshes of one activation (no item, weapon + quiver, weapon + torch), the last one the only one run, and
// every case that must stay as in the game. Nothing is installed.
#pragma once

static std::vector<int> g_proSeq;          // refreshes run: the flags, +100 x the character's number
static void (*g_proScript)() = nullptr;    // what the fake activation runs
static uint8_t g_proObj[4][0x40];          // two characters, the box, the shell
static uint8_t g_proCls[4][0x80];          // their classes (the box's holds the functions)
static uint8_t g_proFn[6][0x80];           // DisplayPlayerPreview, EnableInventoryCamera, ShowInventoryCharacter, Force..., two others
static uint8_t g_proFrame[6][0xA0];
static uint8_t g_proCam[3][0x80], g_proCamCls[2][0x80], g_proCamProp[2][0x80];  // controller, camera manager, a view target; classes; properties
static uint8_t g_proProp[0x80];            // the character's bIsInItemPreviewMode: byte 0x38, bit 4
static bool g_proNames = true;
static uint8_t g_proSvc[0x400];            // the screenshot service
static void ProPicture(uint8_t captured, int32_t pixels) { g_proSvc[0x388] = captured, memcpy(g_proSvc + 0x3A0, &pixels, 4); }

static void ProRefresh(void* self, uint8_t flags) { g_proSeq.push_back(flags + (self == g_proObj[1] ? 100 : 0)); }
static void (*ProPick(void*))(void*, uint8_t) { return &ProRefresh; }
static void ProActivated(void*) { if (g_proScript) g_proScript(); }
static uint64_t* ProFName(uint64_t* out, const wchar_t* name, int)
{
    static const wchar_t* const names[] = {L"DisplayPlayerPreview", L"EnableInventoryCamera", L"ShowInventoryCharacter", L"ForceRefreshItemBodyParts",
                                           L"BP_InventoryPlayer_C", L"bIsInItemPreviewMode", L"PlayerCameraManager", L"ViewTarget",
                                           L"NewEquippedShield", L"NewEquippedWeapon", L"NewEquippedQuiver", L"NewEquippedTorch"};
    *out = 0;
    for (uint32_t i = 0; g_proNames && i < 12; ++i)
        if (!wcscmp(names[i], name)) *out = 500 + i;
    return out;
}
template <class T> static void ProPut(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }
static void ProWorld()
{
    memset(g_proObj, 0, sizeof g_proObj), memset(g_proCls, 0, sizeof g_proCls), memset(g_proFn, 0, sizeof g_proFn);
    for (int i = 0; i < 4; ++i) ProPut<void*>(g_proObj[i], 0x10, g_proCls[i]);
    for (int i = 0; i < 2; ++i) ProPut<uint64_t>(g_proCls[i], 0x18, 504);
    const int32_t len[6] = {568, 703, 337, 84, 41, 42};
    for (int i = 0; i < 6; ++i) {
        ProPut<uint64_t>(g_proFn[i], 0x18, i < 4 ? 500ull + i : 600ull + i);
        ProPut<int32_t>(g_proFn[i], 0x68, len[i]);
    }
    memset(g_proProp, 0, sizeof g_proProp);
    ProPut<uint64_t>(g_proProp, 0x20, 505), ProPut<int32_t>(g_proProp, 0x44, 0x37);
    g_proProp[0x71] = 1, g_proProp[0x72] = 4;
    for (int i = 0; i < 2; ++i) ProPut<void*>(g_proCls[i], 0x50, g_proProp);
    for (int i = 0; i < 2; ++i) {  // controller +0x40 -> manager +0x40 -> the world's camera
        ProPut<void*>(g_proCam[i], 0x10, g_proCamCls[i]), ProPut<void*>(g_proCamCls[i], 0x50, g_proCamProp[i]);
        ProPut<uint64_t>(g_proCamProp[i], 0x20, 506ull + i), ProPut<int32_t>(g_proCamProp[i], 0x44, 0x40);
        ProPut<void*>(g_proCam[i], 0x40, g_proCam[i + 1]);
    }
    PreviewRefreshOnceTestController(g_proCam[0]);
    ProPut<void*>(g_proCls[2], 0x48, g_proFn[4]);  // the box's functions: another, 1, 2, 3
    ProPut<void*>(g_proFn[4], 0x28, g_proFn[1]);
    ProPut<void*>(g_proFn[1], 0x28, g_proFn[2]);
    ProPut<void*>(g_proFn[2], 0x28, g_proFn[3]);
}
// a call of RefreshAppearance from script functions `fns` (innermost first; the box is the object of each)
static void ProCall(std::initializer_list<int> fns, int who = 0, uint8_t flags = 15)
{
    memset(g_proFrame, 0, sizeof g_proFrame);
    int i = 0;
    for (const int f : fns) {
        ProPut<void*>(g_proFrame[i], 0x10, g_proFn[f]);
        ProPut<void*>(g_proFrame[i], 0x18, g_proObj[2]);
        if (i) ProPut<void*>(g_proFrame[i - 1], 0x78, g_proFrame[i]);
        ++i;
    }
    PreviewRefreshOnceTestRefresh(g_proObj[who], flags, g_proFrame[0]);
}
static void ProFirst() { ProCall({1, 4, 0, 5}); }   // EnableInventoryCamera < Init or Enable Box Preview < DisplayPlayerPreview < InitPreview
static void ProItem() { ProCall({3, 5}); }          // ForceRefreshItemBodyParts < the character's event (a delegate: its own stack)
static void ProLast() { ProCall({3, 2, 0, 5}); }    // ForceRefreshItemBodyParts < ShowInventoryCharacter < DisplayPlayerPreview

static void PreviewRefreshOnceRun(const GameModule& game)
{
    PreviewRefreshOnceSites s;
    const char* const why = PreviewRefreshOnceFind(game, &s);
    if (game.timeDateStamp == 0xF19077A4u) {
        uint8_t* const b = game.base;
        Check(!why && s.call == b + 0x46B2B7E && s.slot == 0xAA8 && s.activated == b + 0x48EBDD0 && s.activatedSlot == reinterpret_cast<void**>(b + 0x7C81E10) &&
                  s.effect == 0xCF0,
              "MenuPreviewRefreshOnce: RefreshAppearance's virtual call exe+0x46B2B7E (+0xAA8), the menu shell's activation exe+0x48EBDD0 (slot exe+0x7C81E10), "
              "the running effect +0xCF0");
        uint8_t *owner = nullptr, *service = nullptr;
        Check(PreviewRefreshLaterFind(game, &owner, &service) && owner == b + 0x48BACA0 && service == b + 0x48BD0D0,
              "MenuPreviewRefreshLater: the screenshot service's two getters in the menus' picture request (exe+0x48BACA0, exe+0x48BD0D0)");
    } else {
        printf("      (MenuPreviewRefreshOnce: another game build, discovery: %s)\n", why ? why : "all found");
        Check(true, "MenuPreviewRefreshOnce: discovery ran on another build");
    }
    if (!why) {
        bool start = false;
        uint8_t* const fn = PrimaryFunction(game, s.call);
        const bool clean = fn && MboPatchClean(game, fn, s.call, 6, &start) && start;
        Check(clean, "MenuPreviewRefreshOnce: the patched call is one instruction, no branch into its bytes");
    }
    // the stub: rbx of the thunk arrives as the third argument, rcx and edx pass through
    {
        uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        bool ok = mem != nullptr;
        if (ok) {
            struct H {
                static uint64_t f(uint64_t a, uint8_t b, uint64_t c) { return a * 10000 + b * 100 + c; }
            };
            FigureRefreshStub(mem, reinterpret_cast<void*>(&H::f));
            // push rbx; sub rsp,20h; mov rbx,r8; mov r8d,0; mov rax,stub; call rax; add rsp,20h; pop rbx; ret
            uint8_t code[] = {0x53, 0x48, 0x83, 0xEC, 0x20, 0x49, 0x8B, 0xD8, 0x41, 0xB8, 0, 0, 0, 0, 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,
                              0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3};
            memcpy(code + 16, &mem, 8);
            memcpy(mem + 64, code, sizeof code);
            ok = reinterpret_cast<uint64_t (*)(uint64_t, uint8_t, uint64_t)>(mem + 64)(7, 15, 42) == 71542;
            VirtualFree(mem, 0, MEM_RELEASE);
        }
        Check(ok, "MenuPreviewRefreshOnce: the call site's stub hands over the character, the flags and the script frame");
    }
    using Seq = std::vector<int>;
    auto run = [](int mode, void (*script)()) {
        PreviewRefreshOnceTestOff();
        PreviewRefreshOnceTestSetup(&ProPick, &ProActivated, reinterpret_cast<void*>(&ProFName));
        SetPreviewRefreshOnce(mode);
        ProWorld();
        g_proScript = script;
        g_proSeq.clear();
        PreviewRefreshOnceTestActivate(g_proObj[3]);
        return g_proSeq;
    };
    const uint32_t gtWas = NpcPacingTestGameThread(GetCurrentThreadId());
    const Seq bare = run(1, [] { ProFirst(), g_proSeq.push_back(-1), ProLast(); });
    const Seq bow = run(1, [] { ProFirst(), ProItem(), ProItem(), g_proSeq.push_back(-1), ProLast(); });
    const Seq all = run(1, [] { ProFirst(), ProItem(), ProItem(), ProItem(), g_proSeq.push_back(-1), ProLast(), ProItem(); });
    Check(bare == Seq({-1, 15}) && bow == Seq({-1, 15}) && all == Seq({-1, 15, 15}) && !PreviewRefreshOnceTestDisarmed(),
          "MenuPreviewRefreshOnce: with no item, weapon + quiver, or weapon + quiver + torch only the last refresh runs; later ones as in the game");
    const Seq off = run(0, [] { ProFirst(), ProItem(), ProLast(); });
    Check(off == Seq({15, 15, 15}), "MenuPreviewRefreshOnce: off: every refresh runs");
    const Seq other = run(1, [] { ProFirst(), ProCall({3, 5}, 1), ProLast(); });
    const Seq flags = run(1, [] { ProFirst(), ProCall({3, 5}, 0, 2), ProLast(); });
    Check(other == Seq({15, 115, 15}) && flags == Seq({15, 2, 15}),
          "MenuPreviewRefreshOnce: another character or other flags: the held refresh runs first, in the game's order");
    // a status effect's look running on the character: every refresh; one that begins between two of them: the held one first
    const Seq effect = run(1, [] { ProPut<void*>(g_proObj[0], 0x30, g_proObj[3]), ProFirst(), ProItem(), ProLast(); });
    const Seq effectLate = run(1, [] { ProFirst(), ProPut<void*>(g_proObj[0], 0x30, g_proObj[3]), g_proSeq.push_back(-1), ProItem(), ProLast(); });
    const bool effectArmed = !PreviewRefreshOnceTestDisarmed();
    Check(effect == Seq({15, 15, 15}) && effectLate == Seq({-1, 15, 15, 15}) && effectArmed,
          "MenuPreviewRefreshOnce: nothing is held while a status effect's look runs on the character");
    const Seq noLast = run(1, [] { ProFirst(), ProItem(); });
    const bool dis = PreviewRefreshOnceTestDisarmed();
    g_proSeq.clear();
    g_proScript = [] { ProFirst(), ProLast(); };
    PreviewRefreshOnceTestActivate(g_proObj[3]);
    Check(noLast == Seq({15}) && dis && g_proSeq == Seq({15, 15}),
          "MenuPreviewRefreshOnce: no later refresh in the activation: the held one runs at its end, then off for the session");
    const Seq onlyItems = run(1, [] { ProItem(), ProLast(); });
    const Seq noDisplay = run(1, [] { ProCall({1, 4, 5}), ProLast(); });
    const Seq begin = run(1, [] { ProCall({4, 5}), ProLast(); });
    Check(onlyItems == Seq({15, 15}) && noDisplay == Seq({15, 15}) && begin == Seq({15, 15}),
          "MenuPreviewRefreshOnce: nothing is held unless the camera call came from DisplayPlayerPreview");
    // a UI mod's versions: another script length of any of the four functions, another character class, names not known yet
    bool modded = true;
    for (int f = 0; f < 4; ++f) {
        static int s_f;
        s_f = f;
        const Seq m = run(1, [] { ProPut<int32_t>(g_proFn[s_f], 0x68, 999), ProFirst(), ProLast(); });
        modded = modded && m == Seq({15, 15});
    }
    const Seq cls = run(1, [] { ProPut<uint64_t>(g_proCls[0], 0x18, 777), ProFirst(), ProLast(); });
    g_proNames = false;
    const Seq names = run(1, [] { ProFirst(), ProLast(); });
    g_proNames = true;
    Check(modded && cls == Seq({15, 15}) && names == Seq({15, 15}),
          "MenuPreviewRefreshOnce: a changed Blueprint function, another character class or unknown names: as in the game");
    // outside an activation (a tab's own event, an item shown in the inventory) and on another thread
    run(1, [] {});
    g_proSeq.clear();
    ProFirst(), ProItem(), ProLast();
    const bool outside = g_proSeq == Seq({15, 15, 15});
    NpcPacingTestGameThread(0);
    const Seq thread = run(1, [] { ProFirst(), ProLast(); });
    Check(outside && thread == Seq({15, 15}), "MenuPreviewRefreshOnce: outside a menu activation or on another thread: as in the game");
    // MenuPreviewRefreshLater: the last refresh of a page that does not show the character waits for the frame's end
    NpcPacingTestGameThread(GetCurrentThreadId());
    auto later = [](int once, int on, uint8_t itemMode, void (*script)()) {
        PreviewRefreshOnceTestOff();
        PreviewRefreshOnceTestSetup(&ProPick, &ProActivated, reinterpret_cast<void*>(&ProFName));
        SetPreviewRefreshOnce(once);
        SetPreviewRefreshLater(on);
        ProWorld();
        ProPicture(0, 0);
        PreviewRefreshOnceTestService([]() -> uint8_t* { return g_proSvc; }, [](uint8_t* o) -> uint8_t* { return o; });
        g_proObj[0][0x38] = itemMode;
        g_proScript = script;
        g_proSeq.clear();
        PreviewRefreshOnceTestActivate(g_proObj[3]);
        g_proSeq.push_back(-2);  // the frame's draw
        PreviewRefreshFrameEdge();
        PreviewRefreshFrameEdge();  // (the fallback point: nothing more)
        return g_proSeq;
    };
    void (*const open)() = [] { ProFirst(), ProItem(), ProLast(); };
    Check(later(1, 1, 4, open) == Seq({-2, 15}), "MenuPreviewRefreshLater: a page without the character: its one refresh runs after the frame's draw, once");
    Check(later(1, 1, 0xFB, open) == Seq({15, -2}) && later(1, 0, 4, open) == Seq({15, -2}) && later(0, 1, 4, open) == Seq({15, 15, 15, -2}),
          "MenuPreviewRefreshLater: a page that shows the character, the key off, or MenuPreviewRefreshOnce off: where it was");
    Check(later(1, 1, 4, [] { ProPut<uint64_t>(g_proProp, 0x20, 999), ProFirst(), ProLast(); }) == Seq({15, -2}),
          "MenuPreviewRefreshLater: the character's item-preview flag not found: where it was");
    Check(later(1, 1, 4, [] { ProPut<void*>(g_proCam[1], 0x40, g_proObj[2]), ProFirst(), ProLast(); }) == Seq({15, -2}) &&
              later(1, 1, 4, [] { PreviewRefreshOnceTestController(nullptr), ProFirst(), ProLast(); }) == Seq({15, -2}),
          "MenuPreviewRefreshLater: the view already at the preview box, or not readable: where it was");
    // the screenshot service has a picture: the box switches its camera a tick after the request, perhaps before this frame's draw
    const bool atHold = later(1, 1, 4, [] { ProFirst(), ProPicture(1, 100), ProLast(); }) == Seq({15, -2});
    const bool atRequest = later(1, 1, 4, [] { ProPicture(1, 100), ProFirst(), ProPicture(0, 0), ProLast(); }) == Seq({15, -2});  // (emptied in between)
    const bool notYet = later(1, 1, 4, [] { ProPicture(1, 0), ProFirst(), ProLast(); }) == Seq({-2, 15});  // asked for, not there yet: the normal open
    const bool old = later(1, 1, 4, [] { ProPicture(0, 100), ProFirst(), ProLast(); }) == Seq({-2, 15});   // an old one the service does not give out
    const bool noService = later(1, 1, 4, [] { PreviewRefreshOnceTestService(nullptr, nullptr), ProFirst(), ProLast(); }) == Seq({15, -2}) &&
                           later(1, 1, 4, [] { PreviewRefreshOnceTestService([]() -> uint8_t* { return nullptr; }, nullptr), ProFirst(), ProLast(); }) == Seq({15, -2});
    Check(atHold && atRequest && notYet && old && noService,
          "MenuPreviewRefreshLater: the menus' background picture there at the box's request or at the hold, or not readable: where it was; only asked for: at the frame's end");
    Check(later(1, 1, 4, [] { ProFirst(), ProLast(), g_proSeq.push_back(-1), ProCall({3, 5}, 1); }) == Seq({-1, 15, 115, -2}),
          "MenuPreviewRefreshLater: another refresh in the same frame runs the waiting one first");
    later(1, 1, 4, [] {});
    g_proSeq.clear();
    g_proScript = [] { ProFirst(), ProLast(); };
    PreviewRefreshOnceTestActivate(g_proObj[3]);
    const bool waits = PreviewRefreshOnceTestWaiting() && g_proSeq.empty();
    g_proScript = [] { g_proSeq.push_back(-1); };
    PreviewRefreshOnceTestActivate(g_proObj[3]);
    Check(waits && g_proSeq == Seq({15, -1}) && !PreviewRefreshOnceTestWaiting(), "MenuPreviewRefreshLater: a second menu activation runs the waiting one first");
    {   // TabPageAhead's question: is this the refresh of a page that shows the figure, with nothing a later refresh would undo?
        PreviewRefreshOnceTestOff();
        PreviewRefreshOnceTestSetup(&ProPick, &ProActivated, reinterpret_cast<void*>(&ProFName));
        static uint8_t worn[4][0x80];  // the figure's four actors at +0x20, +0x28, +0x30 and, the shield, +0x08
        auto fresh = [&] {
            ProWorld();
            memset(worn, 0, sizeof worn);
            const int32_t at[4] = {0x08, 0x20, 0x28, 0x30};
            for (int i = 0; i < 4; ++i) ProPut<uint64_t>(worn[i], 0x20, 508ull + i), ProPut<int32_t>(worn[i], 0x44, at[i]), ProPut<void*>(worn[i], 0x18, i < 3 ? worn[i + 1] : nullptr);
            ProPut<void*>(g_proProp, 0x18, worn[0]);
        };
        auto ask = [&](std::initializer_list<int> fns, int who = 0) {
            memset(g_proFrame, 0, sizeof g_proFrame);
            int i = 0;
            for (const int f : fns) {
                ProPut<void*>(g_proFrame[i], 0x10, g_proFn[f]), ProPut<void*>(g_proFrame[i], 0x18, g_proObj[2]);
                if (i) ProPut<void*>(g_proFrame[i - 1], 0x78, g_proFrame[i]);
                ++i;
            }
            return PreviewRefreshPageShow(g_proObj[who], g_proFrame[0]);
        };
        fresh();
        Check(PreviewRefreshShown(g_proObj[0]) == 1 && PreviewRefreshShown(g_proObj[2]) == -1 && ask({3, 2, 0, 5}), "page change's refresh: ShowInventoryCharacter under DisplayPlayerPreview, the figure shown, no shield: may wait");
        Check(!ask({3, 5}) && !ask({3, 2, 5}) && !ask({3, 2, 0, 5}, 2), "page change's refresh: from another script, or another character: not");
        ProPut<void*>(g_proObj[0], 0x08, g_proObj[3]);
        const bool shieldAlone = ask({3, 2, 0, 5});
        ProPut<void*>(g_proObj[0], 0x28, g_proObj[3]);
        Check(!shieldAlone && ask({3, 2, 0, 5}), "page change's refresh: a shield alone: not; with a quiver (its script refreshes first): may wait");
        fresh();
        g_proObj[0][0x38] = 4;
        Check(PreviewRefreshShown(g_proObj[0]) == 0 && !ask({3, 2, 0, 5}), "page change's refresh: a page that hides the figure: not");
        fresh();
        ProPut<int32_t>(g_proFn[2], 0x68, 338);
        Check(!ask({3, 2, 0, 5}), "page change's refresh: a script of another length (a UI mod): not");
        fresh();
        ProPut<uint64_t>(worn[2], 0x20, 900);
        ProPut<void*>(g_proObj[0], 0x08, g_proObj[3]);
        Check(!ask({3, 2, 0, 5}), "page change's refresh: the figure's items not readable: not");
    }
    PreviewRefreshOnceTestOff();
    NpcPacingTestGameThread(gtWas);
    g_proScript = nullptr;
}
