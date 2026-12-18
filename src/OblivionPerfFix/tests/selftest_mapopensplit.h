// MapOpenSplit self-test (mapopensplit 2026-12-14, S-051 D5), included by selftest.cpp after selftest_mapbuildonce.h (uses
// MboPatchClean and the pacing queue fakes): the sites are found by their patterns at the known places on the mapped exe
// (build 19115871), the entry detours and the held call sit on instruction starts with no branch into their bytes, and the
// split works with NpcCreationPacing's queue simulator: the open command's push held, the run ended at its boundary, the
// push at the next frame edge before the queue, the queue on in stock order, S == E again; the replay points (a pop,
// another session, another push), the reorder check, the fade hold, the prediction and the guards. Nothing is installed.
#pragma once

static void MapOpenSplitRun(const GameModule& game)
{
    MapOpenSplitSites s{};
    const char* const why = MapOpenSplitFindSites(game, &s);
    if (game.timeDateStamp == 0xF19077A4u) {
        uint8_t* const b = game.base;
        Check(!why && s.exec == b + 0x4590DA0 && s.execSlot == reinterpret_cast<void**>(b + 0x8613408) && s.handler == b + 0x4734F00,
              "MapOpenSplit: the handler-call command's Execute exe+0x4590DA0 (slot exe+0x8613408), the map open handler exe+0x4734F00");
        Check(!why && s.show == b + 0x470F320 && s.siteCall == b + 0x470F4B8 && s.push == b + 0x45B46C0 && s.pop == b + 0x45B8950,
              "MapOpenSplit: the shell show exe+0x470F320, the held call exe+0x470F4B8 -> push exe+0x45B46C0, pop exe+0x45B8950");
        Check(!why && s.menuMode == b + 0x48CE8E0 && s.set[0] == b + 0x4930840 && s.set[1] == b + 0x4970500 && s.set[2] == b + 0x4938180 &&
                  s.setOff[0] == 0x151 && s.setOff[1] == 0x129 && s.setOff[2] == 0x112,
              "MapOpenSplit: menu mode exe+0x48CE8E0, setters exe+0x4930840 / 0x4970500 / 0x4938180 on +0x151 / +0x129 / +0x112");
        Check(!why && s.tick == b + 0x2B559E0 && s.tickComp == 0x2E8 && s.tickFlags == 0x325 && s.tickStatus == 0x2EC,
              "MapOpenSplit: UUMGSequencePlayer::Tick exe+0x2B559E0 (compensation +0x2E8, flags +0x325, status +0x2EC)");
    } else {
        printf("      (MapOpenSplit: another game build, discovery: %s)\n", why ? why : "all found");
        Check(true, "MapOpenSplit: discovery ran on another build");
    }
    if (!why) {
        bool start = false, ok = true;
        const struct { uint8_t* fn; size_t len; } entries[] = {{s.push, 6}, {s.pop, 5}, {s.set[0], 10}, {s.set[1], 10}, {s.set[2], 10}, {s.tick, 6}};
        for (const auto& e : entries)
            if (!MboPatchClean(game, e.fn, e.fn, e.len, &start) || !start) ok = false;
        Check(ok, "MapOpenSplit: no branch into the six entry detours' replaced bytes (push 6, pop 5, setters 10, tick 6)");
        uint8_t* const fn = PrimaryFunction(game, s.siteCall);
        const bool siteOk = s.siteCall[0] == 0xE8 && fn == s.show && MboPatchClean(game, fn, s.siteCall, 5, &start) && start;
        Check(siteOk, "MapOpenSplit: the held call is a call on an instruction start of the shell show");
        // the push's first 6 bytes (push rbp; push r13; push r14) move to the trampoline unchanged: no rip-relative operand
        Check(s.push[0] == 0x40 && s.push[1] == 0x55 && s.push[2] == 0x41 && s.push[3] == 0x55 && s.push[4] == 0x41 && s.push[5] == 0x56,
              "MapOpenSplit: the push's replaced bytes are three register pushes (position independent)");
    }

    // the prediction (empty rings: the seeds r1 11, p 9 / 33 after a load, tail 1, b2 14, stock A+1 / A+2 / A+3 14 / 16 / 14 ms)
    MapOpenSplitTestFakes f{};
    MapOpenSplitTestSetup(f);
    MapOpenSplitPrediction pr = MapOpenSplitTestPredict(12000, false);
    Check(pr.f1 == 23000 && pr.f2 == 24000 && pr.f3 == 16000 && pr.f4 == 14000 && pr.stock == 33000,
          "MapOpenSplit: prediction from the seeds (t1 12: frames 23 / 24 / 16 (A+1 + the capture pair) / 14, stock 33 ms)");
    pr = MapOpenSplitTestPredict(12000, true);
    Check(pr.f1 == 25000 && pr.f2 == 53000 && pr.stock == 59000, "MapOpenSplit: the first open after a load predicts its 33 ms marker attach (without MapOpenSplitIcons)");
    // the arm rule (namespace rule): the measured shapes of mapzero2, and each limit
    {
        auto worth = [](uint64_t f1, uint64_t f2, uint64_t stock, uint64_t margin = 2000, int fg = 0) {
            return MapOpenSplitTestWorth(MapOpenSplitPrediction{f1, f2, 16000, 14000, stock}, margin, fg);
        };
        bool both = true;  // whatever frame generation says
        for (const int fg : {0, 1, -1, 2})
            both = both && !worth(18000, 18000, 20900, 2000, fg) && worth(18000, 18000, 21000, 2000, fg) && worth(20000, 20000, 27900, 2000, fg) && worth(25900, 25900, 28000, 2000, fg) &&
                   worth(26000, 20000, 30000, 2000, fg) == (fg == 0) && worth(20000, 26000, 30000, 2000, fg) == (fg == 0) && worth(27900, 20000, 30000, 0, fg);
        Check(both,
              "MapOpenSplit rule: an open predicted under 21 ms (28 less the 7 ms its present step adds; spareup) stays stock; a longer one "
              "is split when both frames end under 28 ms less the margin");
        {  // review S2-3: a refusal of an open of 21-28 ms (short before spareup) never counts toward forgetting the samples
            auto counts = [](uint64_t f1, uint64_t f2, uint64_t stock, int fg) {
                return MapOpenSplitTestCounts(MapOpenSplitPrediction{f1, f2, 16000, 14000, stock}, 2000, fg);
            };
            bool ok = true;
            for (const int fg : {0, 1, -1, 2})
                ok = ok && !counts(18000, 18000, 20900, fg) && !counts(26000, 26000, 27900, fg) && !counts(20000, 20000, 27900, fg) &&
                     counts(27000, 27000, 30000, fg) && !counts(20000, 20000, 30000, fg);
            ok = ok && counts(45400, 16300, 50900, 0) && !counts(45400, 16300, 27999, 0);
            Check(ok, "MapOpenSplit (review S2-3): only a refusal of an open predicted >= 28 ms counts toward forgetting the split's samples; "
                      "the 21-28 ms band reset the count as 'short' did");
        }
        Check(worth(30800, 28400, 50900) && worth(44000, 44000, 52000) && !worth(44001, 30000, 60000) && !worth(30000, 44001, 60000) &&
                  worth(44000, 30000, 48000) && !worth(44000, 30000, 47999) && worth(30000, 40000, 34000) && !worth(30000, 40000, 33999) &&
                  worth(24500, 29800, 37400) && worth(27500, 39000, 44200) && !worth(45400, 16300, 50900),
              "MapOpenSplit rule: else, with AMD's frame generation on, only when frame 1 gets 4 ms shorter, with frame 1 up to 44 and "
              "frame 2 up to 44 ms whatever frame 2 gains (30.8 / 28.4 for 50.9, 24.5 / 29.8 for 37.4 split; 45.4 stock)");
        // which state it is: watched, AMD's library loaded, quiet, another maker's library loaded, a swap-chain layer (-1 = not looked)
        Check(FrameGenStateRule(true, true, false, false, 0) == 0 && FrameGenStateRule(true, true, false, true, 1) == 0 &&
                  FrameGenStateRule(true, true, true, false, 0) == 1 && FrameGenStateRule(true, true, true, true, 0) == 2 &&
                  FrameGenStateRule(true, true, true, false, 1) == 2 && FrameGenStateRule(true, true, true, false, -1) == 2 &&
                  FrameGenStateRule(false, false, true, false, 0) == 2 && FrameGenStateRule(false, true, false, false, 0) == -1 && FrameGenState() == 2,
              "frame generation state: off only with AMD's seen off, no other maker's library and no swap-chain layer loaded; here, with nothing watched, not known");
        bool strict = true;
        for (const int fg : {1, -1, 2})
            strict = strict && !worth(30800, 28400, 50900, 2000, fg) && !worth(28000, 20000, 60000, 0, fg) && !worth(20000, 28000, 60000, 0, fg) &&
                     worth(27000, 27000, 60000, 0, fg);
        Check(strict, "MapOpenSplit rule: frame generation off, not seen, or another maker's perhaps on: split only when both frames end under 28 ms");
        // real samples (mapzero2, both icon keys on): rest 9, push 0.1, icons 11.2 ms; t1 21 -> 30 / 26.3 for 42.3 ms
        MapOpenSplitTestSetup(f);
        SetMapOpenSplit(1, 2);
        SetMapOpenSplitIcons(1);
        for (int i = 0; i < 4; ++i) MapOpenSplitTestSample(false, 10000, 100, 11200), MapOpenSplitTestSample(true, 9000, 100, 11200);
        pr = MapOpenSplitTestPredict(21000, false);
        Check(pr.f1 == 30000 && pr.f2 == 26300 && pr.stock == 42300 && MapOpenSplitTestWorth(pr, 2000, 0),
              "MapOpenSplit: prediction from measured opens: the icon build counts once (30.0 / 26.3 ms for 42.3 unsplit)");
        // the first open after a loading screen: a ready spare counts as a kept icon, a missing one 0.4 ms; not ready = 40 ms of icons
        MapOpenSplitTestAfterLoad(1, 112, 111);
        pr = MapOpenSplitTestPredict(23500, true);
        Check(pr.f1 == 34500 && pr.f2 == 32600 && pr.stock == 48100 && MapOpenSplitTestWorth(pr, 2000, 0),
              "MapOpenSplit: first open after a load, its markers ready, no such open seen yet: 34.5 / 32.6 ms for 48.1 unsplit, split");
        MapOpenSplitTestAfterLoad(0, 112, 0);
        pr = MapOpenSplitTestPredict(23500, true);
        Check(pr.f2 == 61000 && !MapOpenSplitTestWorth(pr, 2000, 0), "MapOpenSplit: first open after a load, its markers not ready: frame 2 61 ms, not split");
        MapOpenSplitTestAfterLoad(1, 112, 111);
        const MapOpenSplitPrediction keptBefore = MapOpenSplitTestPredict(21000, false);
        for (int i = 0; i < 4; ++i) MapOpenSplitTestSampleLoad(13000, 200, 14000, 17000);
        const MapOpenSplitPrediction keptAfter = MapOpenSplitTestPredict(21000, false), own = MapOpenSplitTestPredict(23500, true);
        MapOpenSplitTestRefusedLoad(true);
        MapOpenSplitTestRefused(true);  // the two kinds count apart: neither has two yet
        const uint64_t still = MapOpenSplitTestPredict(23500, true).f1;
        MapOpenSplitTestRefused(false);
        MapOpenSplitTestRefusedLoad(true);
        pr = MapOpenSplitTestPredict(23500, true);
        Check(own.f1 == 36500 && own.f2 == 32600 && own.stock == 52100 && keptBefore.f1 == keptAfter.f1 && keptBefore.f2 == keptAfter.f2 && still == 36500 &&
                  pr.f1 == 34500 && pr.f2 == 32600 && MapOpenSplitTestPredict(21000, false).f1 == keptBefore.f1,
              "MapOpenSplit: the first opens after a load have samples of their own (a kept open's estimate does not move), dropped after two refusals of their own");
        // one bad first open does not decide the next: the smaller of two; an open with few markers (3.5 ms) does not lower the floor of 0.1 ms each
        MapOpenSplitTestSampleLoad(60000, 900, 14000, 65000);
        MapOpenSplitTestSampleLoad(13000, 200, 3500, 17000);
        pr = MapOpenSplitTestPredict(23500, true);
        Check(pr.f1 == 36500 && pr.f2 == 29800, "MapOpenSplit: with two first opens seen the shorter one counts, the icons never under 0.1 ms each (36.5 / 29.8 ms)");
        {  // mapsplitfirst L1: on the local page with its own test the icons are the local list's count (6 x 0.1 + 1 missing x 0.4 ms), not the
           // first opens' samples (world page: at least 11.6 ms here); the rest of the prediction is the same
            MapOpenSplitTestAfterLoad(1, 6, 5);
            MapOpenSplitTestShown(1, true);
            const MapOpenSplitPrediction loc = MapOpenSplitTestPredict(23500, true);
            MapOpenSplitTestShown(0, false);
            MapOpenSplitTestAfterLoad(1, 112, 111);
            const MapOpenSplitPrediction wor = MapOpenSplitTestPredict(23500, true);
            MapOpenSplitTestShown(-2, false);
            Check(loc.f1 == wor.f1 && wor.f2 > loc.f2 && wor.f2 - loc.f2 == wor.stock - loc.stock && wor.f2 - loc.f2 >= 10600 && wor.f2 == pr.f2,
                  "MapOpenSplit (MapIconAhead bit 2): a first open on the local page predicts its own list's icons only (frame 1 the same)");
        }
        // a slow spell in the split's samples refuses; after two refusals in a row they are dropped, the stock samples decide
        for (int i = 0; i < 8; ++i) MapOpenSplitTestSample(true, 30000, 100, 11200);
        const bool slow = !MapOpenSplitTestWorth(MapOpenSplitTestPredict(21000, false), 2000, 0);
        MapOpenSplitTestRefused(true);
        MapOpenSplitTestRefused(false);
        MapOpenSplitTestRefused(true);
        const bool kept = !MapOpenSplitTestWorth(MapOpenSplitTestPredict(21000, false), 2000, 0);
        MapOpenSplitTestRefused(true);
        Check(slow && kept && MapOpenSplitTestWorth(MapOpenSplitTestPredict(21000, false), 2000, 0),
              "MapOpenSplit: two refusals in a row drop the split's own samples, so a slow spell cannot keep the key off");
        // the allow-list: the stock pair only
        const uint64_t sh = 0xBCD7EB0EA821AFAAull, pg = 0x26D669899689B9B5ull;
        const uint64_t mp = MapOpenSplitTestStockMapPrint();
        Check(mp && MapOpenSplitTestPrint(sh, pg, mp) && !MapOpenSplitTestPrint(sh ^ 1, pg, mp) && !MapOpenSplitTestPrint(sh, pg ^ 1, mp) &&
                  !MapOpenSplitTestPrint(sh, pg, mp ^ 1) && !MapOpenSplitTestPrint(sh, pg, 0) && !MapOpenSplitTestPrint(0, 0, 0) && !MapOpenSplitTestPrint(sh, 0, mp),
              "MapOpenSplit: the allow-list holds the stock shell, page and map parts only: another print of any (a UI mod) or a missing part is refused");
    }
    MapOpenSplitTestOff();

    // the pacing hooks call the key at their places (a lost call line = no replay, or a replay after input)
    {
        auto calls = [](const void* code, const void* fn) {
            const uint8_t* const h = static_cast<const uint8_t*>(code);
            const uint8_t* const t = static_cast<const uint8_t*>(fn);
            for (int i = 0; h && i + 5 <= 0x4000; ++i)
                if (h[i] == 0xE8 && h + i + 5 + *reinterpret_cast<const int32_t*>(h + i + 1) == t) return true;
            return false;
        };
        const void* const cap = NpcPacingMaxTickHookCode();
        const bool edgeOk = calls(cap, reinterpret_cast<const void*>(&MapOpenSplitFrameEdge)) && calls(cap, reinterpret_cast<const void*>(&MapOpenSplitEdgeReplay));
        const void* const fs = reinterpret_cast<const void*>(&MapOpenSplitFrameStart);
        const bool startOk = calls(NpcPacingFrameRunCode(), fs) || calls(NpcPacingRunHookCode(), fs);
        const bool sesOk = calls(NpcPacingRunHookCode(), reinterpret_cast<const void*>(&MapOpenSplitBeforeSession));
        Check(calls(cap, reinterpret_cast<const void*>(&MenuPageAheadFrameEdge)) && calls(cap, reinterpret_cast<const void*>(&LedgerSleepWork)),
              "MapPageAheadIdle: MaxTickRateHook makes the spare page after the frame's picture, and HitchLedger counts it as work");
        const void* const pics = reinterpret_cast<const void*>(&MapLocalCaptureEdge);
        Check(calls(cap, pics) && (calls(NpcPacingFrameRunCode(), pics) || calls(NpcPacingRunHookCode(), pics)),
              "MapLocalCaptureInsideLater: MaxTickRateHook takes the pair the opening frame left out, FrameRun is its fallback");
        Check(edgeOk && startOk && sesOk,
              "MapOpenSplit: MaxTickRateHook calls its bookkeeping and replay, FrameRun its fallback, RunSessionHook its other-session replay");
    }

    // the key's own entry detours on test memory: the three steal shapes (6: two register pushes / sub; 5: mov [rsp+8],rbx;
    // 10: sub + cmp, the je after the trampoline reads the flags across its jump), run through hook and trampoline
    {
        uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        bool ok = mem != nullptr;
        if (ok) {
            static const uint8_t f6[] = {0x40, 0x56, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x8D, 0x04, 0x11, 0x48, 0x83, 0xC4, 0x40, 0x5E, 0xC3};
            static const uint8_t f5[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x8D, 0x04, 0x11, 0x48, 0x8B, 0x5C, 0x24, 0x08, 0xC3};
            static const uint8_t f10[] = {0x48, 0x83, 0xEC, 0x38, 0x38, 0x91, 0x10, 0x00, 0x00, 0x00, 0x74, 0x0D, 0x88, 0x91, 0x10, 0x00,
                                          0x00, 0x00, 0xB0, 0x01, 0x48, 0x83, 0xC4, 0x38, 0xC3, 0x30, 0xC0, 0x48, 0x83, 0xC4, 0x38, 0xC3};
            memcpy(mem, f6, sizeof f6);
            memcpy(mem + 64, f5, sizeof f5);
            memcpy(mem + 128, f10, sizeof f10);
            using Add = uint64_t (*)(uint64_t, uint64_t);
            using Set = uint8_t (*)(uint8_t*, uint8_t);
            static Add t6 = nullptr, t5 = nullptr;
            static Set t10 = nullptr;
            struct H {
                static uint64_t h6(uint64_t a, uint64_t b) { return t6(a, b) + 100; }
                static uint64_t h5(uint64_t a, uint64_t b) { return t5(a, b) + 200; }
                static uint8_t h10(uint8_t* p, uint8_t v) { return static_cast<uint8_t>(t10(p, v) + 10); }
            };
            t6 = reinterpret_cast<Add>(MapOpenSplitTestDetour(mem, 6, reinterpret_cast<void*>(&H::h6), mem + 4096));
            t5 = reinterpret_cast<Add>(MapOpenSplitTestDetour(mem + 64, 5, reinterpret_cast<void*>(&H::h5), mem + 4096 + 64));
            t10 = reinterpret_cast<Set>(MapOpenSplitTestDetour(mem + 128, 10, reinterpret_cast<void*>(&H::h10), mem + 4096 + 128));
            ok = t6 && t5 && t10;
            if (ok) {
                uint8_t obj[0x20] = {};
                obj[0x10] = 3;
                const uint64_t r6 = reinterpret_cast<Add>(mem)(5, 7), r5 = reinterpret_cast<Add>(mem + 64)(5, 7);
                const uint8_t same = reinterpret_cast<Set>(mem + 128)(obj, 3);
                const uint8_t changed = reinterpret_cast<Set>(mem + 128)(obj, 9);
                ok = r6 == 112 && r5 == 212 && same == 10 && changed == 11 && obj[0x10] == 9;
            }
            VirtualFree(mem, 0, MEM_RELEASE);
        }
        Check(ok, "MapOpenSplit: its entry detours (6, 5 and 10 bytes) run hook, trampoline and the rest of the function correctly");
    }
}

// ---- with the pacing queue simulator (called from the pacing block, after its fakes are set up) ----
static void* g_mosHandlerTag = reinterpret_cast<void*>(0x5150);
static uint8_t g_mosVm[3][0x200];
static uint64_t g_mosShell[16];                 // the "widget" (identity passes by seam)
static uint64_t g_mosSub[16];                   // the "subsystem"
static int g_mosPushes = 0, g_mosTicks = 0;
static int g_mosPushSetsHud = -1;               // the fake push calls the HUD setter with this value (-1 = no)
static bool g_mosPushInOpenTwice = false;       // the fake open command pushes a second widget after the setters
static bool g_mosStockOrder = true;             // the fake handler: push in the show, then the setters (the game's order)
static uint64_t g_mosLastTi[2] = {};
static int g_mosIcons = 0, g_mosPushIcons = 0;  // MapOpenSplitIcons: entries of the list the show brings / of the push's own clear + list
static uint64_t MosPush(void* sub, const uint64_t* ti)
{
    ++g_mosPushes;
    g_mosLastTi[0] = ti[0], g_mosLastTi[1] = ti[1];
    g_pcSeq.push_back(sub == g_mosSub ? 9001 : 9002);
    g_pcClock += 8000;
    if (g_mosPushIcons) MapSpreadTestClear(), MapSpreadTestList(g_mosPushIcons);
    if (g_mosPushSetsHud >= 0) reinterpret_cast<uint64_t (*)(uint8_t*, uint8_t)>(MapOpenSplitTestHook(3))(g_mosVm[0], static_cast<uint8_t>(g_mosPushSetsHud));
    return 0x77;
}
static uint64_t MosPop(void*, void*)
{
    g_pcSeq.push_back(9003);
    return 0;
}
template <int K> static uint64_t MosSet(uint8_t* vm, uint8_t v)
{
    g_pcSeq.push_back(9101 + K);
    vm[0x100] = v;
    return 0;
}
static void MosTick(uint8_t*, float) { ++g_mosTicks; }
static uint64_t MosExec(void* cmd)  // the "original" handler-call Execute: the map open handler
{
    g_pcSeq.push_back(static_cast<FakeCmd*>(cmd)->id);
    using PushHook = uint64_t (*)(void*, const uint64_t*);
    using SetHook = uint64_t (*)(uint8_t*, uint8_t);
    const uint64_t ti[2] = {reinterpret_cast<uint64_t>(g_mosShell), 0x1234};
    if (g_mosIcons) MapSpreadTestList(g_mosIcons);  // the list the shell's show brings before the push
    reinterpret_cast<PushHook>(MapOpenSplitTestHook(1))(g_mosSub, ti);
    for (int k = 0; k < 3; ++k) reinterpret_cast<SetHook>(MapOpenSplitTestHook(3 + k))(g_mosVm[k], 1);
    if (g_mosPushInOpenTwice) {
        const uint64_t ti2[2] = {reinterpret_cast<uint64_t>(g_mosVm), 0};
        reinterpret_cast<PushHook>(MapOpenSplitTestHook(1))(g_mosVm, ti2);
    }
    g_pcClock += 2000;
    return 0x28;
}
static uint64_t g_mosT1 = 12000;  // the frame's time at the decision
static int MosClock(uint64_t* e)
{
    *e = g_mosT1;
    return 1;
}

static void MapOpenSplitPacingRun(void* runHook, void* endHook)
{
    using RunHook = uint8_t (*)(void*, int32_t);
    using EndHook = void (*)(void*, void*, uint64_t, uint64_t);
    auto run = reinterpret_cast<RunHook>(runHook);
    auto end = reinterpret_cast<EndHook>(endHook);
    static uint8_t mgr[0x100] = {};
    g_pcOpenHook = MapOpenSplitTestHook(0);
    MapOpenSplitTestFakes f{};
    f.handler = g_mosHandlerTag;
    f.exec = reinterpret_cast<void*>(&MosExec);
    f.push = reinterpret_cast<void*>(&MosPush);
    f.pop = reinterpret_cast<void*>(&MosPop);
    f.set[0] = reinterpret_cast<void*>(&MosSet<0>);
    f.set[1] = reinterpret_cast<void*>(&MosSet<1>);
    f.set[2] = reinterpret_cast<void*>(&MosSet<2>);
    f.tick = reinterpret_cast<void*>(&MosTick);
    f.setOff[0] = f.setOff[1] = f.setOff[2] = 0x100;
    f.tickComp = 0x40, f.tickFlags = 0x48, f.tickStatus = 0x4C;
    f.identity = 1;
    f.input = 0;
    f.frameClock = &MosClock;
    auto setup = [&]() {
        MapOpenSplitTestSetup(f);
        SetMapOpenSplit(1, 2);
        g_mosPushes = 0, g_mosTicks = 0, g_mosPushSetsHud = -1, g_mosPushInOpenTwice = false;
        g_mosIcons = g_mosPushIcons = 0;
        memset(g_mosVm, 0, sizeof g_mosVm);
        g_pcSeq.clear();
        g_pcDeadlock = false;
    };
    auto edge = [&]() {  // the cap hook: bookkeeping, then the replay point
        MapOpenSplitFrameEdge();
        NpcPacingTestFrameEdge();
        MapOpenSplitEdgeReplay();
    };
    // frame A: generic 1, the map open 2, generic 3, end; frame B: end
    auto postOpenFrame = [&]() {
        PcPost(kFakeGeneric, 9501, 100, 0, 0x99);
        PcPost(kFakeOpen, 9502, 0, 0, reinterpret_cast<uintptr_t>(g_mosHandlerTag));
        PcPost(kFakeGeneric, 9503, 100, 0, 0x99);
        PcPost(kFakeEnd, 0, 0);
    };
    auto settle = [&]() {  // a few plain frames: the queue and S / E back to rest
        for (int k = 0; k < 3; ++k) {
            edge();
            PcPost(kFakeEnd, 0, 0);
            run(mgr, -1);
            end(mgr, nullptr, 2, 0);
        }
    };

    settle();  // the earlier pacing tests' queue at rest first

    // 1. the split: frame A ends at the open command (setters ran, push held), the push runs at frame B's edge, then 9503
    setup();
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const std::vector<int> seqA = g_pcSeq;
    const MapOpenSplitTestState a = MapOpenSplitTestRead();
    const NpcPacingTestState pa = NpcPacingTestRead();
    Check(seqA == std::vector<int>({9501, 9502, 9101, 9102, 9103}) && a.held && g_mosPushes == 0 && pa.S == pa.E + 1 && !g_pcDeadlock,
          "MapOpenSplit: frame A runs the open command with its push held (menu mode and visibility set) and ends there; S / E owe one");
    edge();
    const MapOpenSplitTestState b = MapOpenSplitTestRead();
    PcPost(kFakeEnd, 0, 0);
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const NpcPacingTestState pb = NpcPacingTestRead();
    Check(!b.held && b.lastPoint == 0 && g_mosPushes == 1 && g_mosLastTi[0] == reinterpret_cast<uint64_t>(g_mosShell) && g_mosLastTi[1] == 0x1234 &&
              g_pcSeq == std::vector<int>({9501, 9502, 9101, 9102, 9103, 9001, 9503}) && pb.S == pb.E && !g_pcDeadlock,
          "MapOpenSplit: the held push runs at frame B's edge with its arguments, before the queue; the queue goes on in order; S == E");
    // the fade hold: frame B's Slate tick, a playing player of the held shell takes the blocked path; the next tick runs
    {
        alignas(8) uint8_t player[0x80] = {};
        *reinterpret_cast<void**>(player + 0x20) = g_mosShell;
        *reinterpret_cast<int32_t*>(player + 0x4C) = 1;
        auto tick = reinterpret_cast<void (*)(uint8_t*, float)>(MapOpenSplitTestHook(6));
        tick(player, 0.016f);
        const float comp = *reinterpret_cast<float*>(player + 0x40);
        alignas(8) uint8_t other[0x80] = {};
        *reinterpret_cast<int32_t*>(other + 0x4C) = 1;
        tick(other, 0.016f);  // another widget's player: runs
        alignas(8) uint8_t beginning[0x80] = {};
        *reinterpret_cast<void**>(beginning + 0x20) = g_mosShell;
        *reinterpret_cast<int32_t*>(beginning + 0x4C) = 1;
        beginning[0x48] = 2;
        tick(beginning, 0.016f);  // beginning play: runs (the engine's own path)
        const int ticksB = g_mosTicks;
        edge();
        tick(player, 0.016f);
        Check(comp == 0.016f && ticksB == 2 && g_mosTicks == 3 && MapOpenSplitTestRead().fadeFrame == 0,
              "MapOpenSplit: in frame B the shell's playing fades carry their time (blocked path), others run; frame C runs them");
    }
    settle();

    // the menu character's refresh that ran right before the replay counts in frame 2, and in the next predictions (its largest of four)
    {
        setup();
        MapOpenSplitTestFg(0);
        const uint64_t t1Was = g_mosT1;
        g_mosT1 = 24000;
        edge();
        postOpenFrame();
        run(mgr, -1);
        end(mgr, nullptr, 2, 0);
        const bool held = MapOpenSplitTestRead().held;
        MapOpenSplitFrameEdge();
        NpcPacingTestFrameEdge();
        MapOpenSplitEdgeReplay(1500);  // (the map's pictures count the same way: MapLocalCaptureInsideLater)
        uint64_t replay = 0, moved = 0;
        MapOpenSplitTestMoved(&replay, &moved);
        const uint64_t f2Is = MapOpenSplitTestPredict(24000, false).f2;
        Check(held && moved == 1500 && replay >= 1500 && replay < 1500 + 100000,
              "MapOpenSplit: the menu character's refresh moved behind frame 1 counts in frame 2's time");
        MapOpenSplitTestMovedSample(5000);
        const uint64_t f2More = MapOpenSplitTestPredict(24000, false).f2;
        Check(f2More == f2Is + 3500, "MapOpenSplit: frame 2's prediction takes the largest of the last moved refreshes");
        g_mosT1 = t1Was;
        settle();
    }

    // 2. key off: the open runs as stock (push inside the command, then the setters), nothing held, nothing ended
    setup();
    SetMapOpenSplit(0, 2);
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    Check(g_pcSeq == std::vector<int>({9501, 9502, 9001, 9101, 9102, 9103, 9503}) && !MapOpenSplitTestRead().held &&
              NpcPacingTestRead().S == NpcPacingTestRead().E,
          "MapOpenSplit: off: the map open command runs as stock (push, then the setters), the run goes on");
    settle();

    // 3. refusals: identity fails / two keys held / a prediction over the limit: stock
    setup();
    MapOpenSplitTestSetIdentity(0, 0);
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const bool idStock = g_pcSeq == std::vector<int>({9501, 9502, 9001, 9101, 9102, 9103, 9503});
    settle();
    setup();
    MapOpenSplitTestSetIdentity(1, 2);
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const bool inStock = g_pcSeq == std::vector<int>({9501, 9502, 9001, 9101, 9102, 9103, 9503});
    settle();
    setup();
    MapOpenSplitTestFg(0);
    g_mosT1 = 34000;  // predicted frame 1 = 45 ms: over the 44 ms limit
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const bool prStock = g_pcSeq == std::vector<int>({9501, 9502, 9001, 9101, 9102, 9103, 9503});
    const int whyF1 = MapOpenSplitTestWhy();
    settle();
    // 43 / 24 ms for 53 unsplit: split with AMD's frame generation on, as in the game with it off or not seen (and with the real
    // answer here, where no frame generation library is loaded: not known)
    bool fgOk = true;
    int whyFg[4] = {};
    for (int i = 0; i < 4; ++i) {
        setup();
        MapOpenSplitTestFg(i == 0 ? 0 : i == 1 ? 1 : i == 2 ? -1 : -2);
        g_mosT1 = 32000;
        edge();
        postOpenFrame();
        run(mgr, -1);
        end(mgr, nullptr, 2, 0);
        whyFg[i] = MapOpenSplitTestWhy();
        fgOk = fgOk && MapOpenSplitTestRead().held == (i == 0);
        edge();
        settle();
    }
    Check(fgOk && whyFg[0] == 0 && whyFg[1] != 0 && whyFg[1] == whyFg[2] && whyFg[2] == whyFg[3] && whyF1 != 0 && whyF1 != whyFg[1],
          "MapOpenSplit: 43 + 24 ms for 53 is split only while AMD's frame generation is seen on; each refusal has its own reason");
    // the first open after a loading screen: split with its markers ready and the normal rule passed; as in the game when they are not
    // ready (self-test's word), without MapOpenSplitIcons, with the real question (no spares here) and when the rule says no
    {
        const struct { int ready, icons; uint64_t t1; } c[] = {{1, 1, 24000}, {0, 1, 24000}, {-1, 0, 24000}, {-1, 1, 24000}, {1, 1, 34000}};
        bool held[5] = {};
        int why[5] = {}, next[5] = {};
        const char* not_[5] = {};
        for (int i = 0; i < 5; ++i) {
            setup();
            SetMapOpenSplitIcons(c[i].icons);
            MapOpenSplitTestFg(0);
            MapOpenSplitTestAfterLoad(c[i].ready, 112, 111);
            g_mosT1 = c[i].t1;
            edge();
            postOpenFrame();
            run(mgr, -1);
            end(mgr, nullptr, 2, 0);
            held[i] = MapOpenSplitTestRead().held;
            why[i] = MapOpenSplitTestWhy();
            not_[i] = MapOpenSplitTestNotReady();
            edge();
            settle();
            // the open after it is a kept one again, whatever the markers
            g_mosT1 = 24000;
            edge();
            postOpenFrame();
            run(mgr, -1);
            end(mgr, nullptr, 2, 0);
            next[i] = MapOpenSplitTestWhy();
            edge();
            settle();
        }
        SetMapOpenSplitIcons(0);
        Check(held[0] && !why[0] && !not_[0] && next[0] != why[1], "MapOpenSplit: the first open after a load is split when its markers are ready and the rule passes");
        Check(!held[1] && why[1] && not_[1] && !held[2] && why[2] == why[1] && not_[2] && !strcmp(not_[2], "MapOpenSplitIcons is off") && !held[3] &&
                  why[3] == why[1] && not_[3] && strcmp(not_[3], not_[2]) && next[1] != why[1] && next[2] != why[1] && next[3] != why[1],
              "MapOpenSplit: ... as in the game when they are not ready, MapOpenSplitIcons is off or the icon code says no; the open after it is judged as any other");
        Check(!held[4] && why[4] && why[4] != why[1] && !not_[4], "MapOpenSplit: ... and when the rule says no (its first frame over 44 ms), with that reason");
    }
    setup();
    // the unsplit open = 26 ms. spareup: no longer "short" (26 + 7 >= 28); with the margin at its top (10) the split's frames
    // do not end under 18 ms and frame generation is not seen here: the rule refuses, stock (the short case is the rule test above)
    SetMapOpenSplit(1, 10);
    g_mosT1 = 5000;
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const bool shortStock = g_pcSeq == std::vector<int>({9501, 9502, 9001, 9101, 9102, 9103, 9503});
    g_mosT1 = 12000;
    SetMapOpenSplit(1, 2);
    settle();
    Check(idStock && inStock && prStock && shortStock && NpcPacingTestRead().S == NpcPacingTestRead().E,
          "MapOpenSplit: a failed identity check, two inputs held, a prediction over the limit, or an open the rule refuses: stock");

    // 4. flush before observe: a pop, another pairing session, another push replay the held push first
    setup();
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    reinterpret_cast<uint64_t (*)(void*, void*)>(MapOpenSplitTestHook(2))(g_mosSub, nullptr);
    const MapOpenSplitTestState p1 = MapOpenSplitTestRead();
    const bool popOk = !p1.held && p1.lastPoint == 3 && g_pcSeq.size() >= 7 && g_pcSeq[5] == 9001 && g_pcSeq[6] == 9003 && p1.fadeFrame == 0;
    settle();
    setup();
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    run(mgr, 5);  // another session (not a level flow) on the game thread
    const MapOpenSplitTestState p2 = MapOpenSplitTestRead();
    const bool sesOk = !p2.held && p2.lastPoint == 4 && g_mosPushes == 1;
    settle();
    setup();
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    {
        const uint64_t ti[2] = {reinterpret_cast<uint64_t>(g_mosVm), 0};
        reinterpret_cast<uint64_t (*)(void*, const uint64_t*)>(MapOpenSplitTestHook(1))(g_mosVm, ti);
    }
    const MapOpenSplitTestState p3 = MapOpenSplitTestRead();
    const bool pushOk = !p3.held && p3.lastPoint == 2 && g_pcSeq.size() >= 7 && g_pcSeq[5] == 9001 && g_pcSeq[6] == 9002;
    settle();
    // a second push inside the open command after the hold (the handler pushes another widget): replayed there, no end
    setup();
    g_mosPushInOpenTwice = true;
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const bool twiceOk = !MapOpenSplitTestRead().held && g_pcSeq == std::vector<int>({9501, 9502, 9101, 9102, 9103, 9001, 9002, 9503}) &&
                         NpcPacingTestRead().S == NpcPacingTestRead().E;
    settle();
    Check(popOk && sesOk && pushOk && twiceOk && NpcPacingTestRead().S == NpcPacingTestRead().E && !g_pcDeadlock,
          "MapOpenSplit: a pop, another session or another push (also inside the open command) runs the held push first");

    // 5. the reorder check: the replayed push writes another menu-mode value: the values of the open are set again, disarmed
    setup();
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    g_mosPushSetsHud = 0;
    edge();
    g_mosPushSetsHud = -1;
    const MapOpenSplitTestState m = MapOpenSplitTestRead();
    PcPost(kFakeEnd, 0, 0);
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const bool restored = g_mosVm[0][0x100] == 1 && g_mosVm[1][0x100] == 1 && g_mosVm[2][0x100] == 1;
    settle();
    g_pcSeq.clear();
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    Check(m.disarmed && restored && g_pcSeq == std::vector<int>({9501, 9502, 9001, 9101, 9102, 9103, 9503}),
          "MapOpenSplit: a menu-mode write during the replay restores the open's values and disarms (later opens stock)");
    settle();
    Check(NpcPacingTestRead().S == NpcPacingTestRead().E && !g_pcDeadlock, "MapOpenSplit: the pacing queue at rest after the split tests");

    // 6. MapOpenSplitIcons with the real pairing scopes: the show's list (2 markers) and the push's clear + list (3 markers);
    // a list of n built = 9200 + n
    MapSpreadTestBegin([](int n) { g_pcSeq.push_back(9200 + n); });
    auto icons = [&](int split, int carry, int pushIcons) {
        setup();
        SetMapOpenSplit(split, 2);
        SetMapOpenSplitIcons(carry);
        g_mosIcons = 2, g_mosPushIcons = pushIcons;
        edge();
        postOpenFrame();
        run(mgr, -1);
        MapPopupSpreadPostTick();
        end(mgr, nullptr, 2, 0);
    };
    auto after = [&](bool edgeToo = true) {  // frame B
        if (edgeToo) edge();
        PcPost(kFakeEnd, 0, 0);
        run(mgr, -1);
        end(mgr, nullptr, 2, 0);
    };
    using Seq = std::vector<int>;
    icons(1, 1, 3);
    const bool frameA = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103}) && MapSpreadTestPending() == 1;
    edge();
    const bool atEdge = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9001, 9203}) && MapSpreadTestPending() == 0;
    const MapOpenSplitTestState is = MapOpenSplitTestRead();
    after(false);
    Check(frameA && atEdge && g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9001, 9203, 9503}) && is.iconsF1 == 0 && is.iconsReplay == 3 &&
              is.iconsEarly == 0 && NpcPacingTestRead().S == NpcPacingTestRead().E,
          "MapOpenSplitIcons: no marker is built in the split open's first frame; the replay drops the show's list and builds the push's, before the queue");
    settle();
    icons(1, 0, 3);  // the key off: as before (the show's list at the first frame's run end)
    const bool offA = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9202});
    after();
    const bool offB = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9202, 9001, 9203, 9503});
    settle();
    icons(0, 1, 3);  // MapOpenSplit off (or refused): the stock order, built at the run's end
    const bool noSplit = g_pcSeq == Seq({9501, 9502, 9001, 9101, 9102, 9103, 9503, 9203}) && MapSpreadTestPending() == 0;
    settle();
    setup();
    MapOpenSplitTestSetIdentity(0, 0);
    SetMapOpenSplitIcons(1);
    g_mosIcons = 2, g_mosPushIcons = 3;
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const bool refused = g_pcSeq == Seq({9501, 9502, 9001, 9101, 9102, 9103, 9503, 9203}) && MapSpreadTestPending() == 0;
    settle();
    Check(offA && offB && noSplit && refused, "MapOpenSplitIcons: off, the split off, or the split refused: the markers are built at the first frame's run end as before");
    icons(1, 1, 3);
    MapSpreadTestReader(7);  // a map function that could see the markers, in frame A
    const bool readA = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9202});
    edge();
    const MapOpenSplitTestState er = MapOpenSplitTestRead();
    after(false);
    const bool readB = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9202, 9001, 9203, 9503});
    settle();
    icons(1, 1, 0);  // a push that brings no list of its own: the show's list is built at the replay
    after();
    const bool noList = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9001, 9202, 9503}) && MapSpreadTestPending() == 0;
    settle();
    Check(readA && readB && er.iconsF1 == 2 && er.iconsReplay == 3 && er.iconsEarly == 1 && noList,
          "MapOpenSplitIcons: a reader in the first frame finds the markers built (counted early); a push without a list: the show's list at the replay");
    icons(1, 1, 3);  // MapOpenSplitIcons switched off while the list waits: the replay goes on as begun
    SetMapOpenSplitIcons(0);
    after();
    const bool live1 = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9001, 9203, 9503}) && MapSpreadTestPending() == 0;
    settle();
    icons(1, 0, 3);  // and on while a push is held without it: nothing waits
    SetMapOpenSplitIcons(1);
    after();
    const bool live2 = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9202, 9001, 9203, 9503}) && MapSpreadTestPending() == 0;
    settle();
    Check(live1 && live2, "MapOpenSplitIcons: switched while a push is held: the open ends as it began, no list is left");
    icons(1, 1, 3);  // the shell goes away before the replay: no push, the list is let go (nobody will see that map)
    MapOpenSplitTestSetIdentity(0, 0);
    edge();
    MapOpenSplitTestSetIdentity(1, 0);
    const bool gone = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103}) && MapSpreadTestPending() == 0 && !MapOpenSplitTestRead().held;
    settle();
    icons(1, 1, 3);  // a pop before the edge (Back): the push runs there, its markers with it
    reinterpret_cast<uint64_t (*)(void*, void*)>(MapOpenSplitTestHook(2))(g_mosSub, nullptr);
    const bool popIcons = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9001, 9203, 9003}) && MapSpreadTestPending() == 0;
    settle();
    icons(1, 1, 3);
    run(mgr, 5);  // another pairing session
    const Seq sesSeq = g_pcSeq;  // (the simulator then runs its queue in that session)
    const bool sesIcons = sesSeq.size() >= 7 && Seq(sesSeq.begin(), sesSeq.begin() + 7) == Seq({9501, 9502, 9101, 9102, 9103, 9001, 9203}) &&
                          MapSpreadTestPending() == 0;
    settle();
    setup();  // a second push inside the open command: the replay runs inside the run, whose end builds the markers
    SetMapOpenSplitIcons(1);
    g_mosIcons = 2, g_mosPushIcons = 0, g_mosPushInOpenTwice = true;
    edge();
    postOpenFrame();
    run(mgr, -1);
    end(mgr, nullptr, 2, 0);
    const Seq twiceSeq = g_pcSeq;
    const bool twiceIcons = g_pcSeq == Seq({9501, 9502, 9101, 9102, 9103, 9001, 9002, 9503, 9202}) && MapSpreadTestPending() == 0;
    settle();
    if (!gone || !popIcons || !sesIcons || !twiceIcons) {
        printf("    dropped %d, pop %d, session %d, second push %d; session:", gone, popIcons, sesIcons, twiceIcons);
        for (const int v : sesSeq) printf(" %d", v);
        printf("; second push:");
        for (const int v : twiceSeq) printf(" %d", v);
        printf("\n");
    }
    Check(gone && popIcons && sesIcons && twiceIcons && NpcPacingTestRead().S == NpcPacingTestRead().E && !g_pcDeadlock,
          "MapOpenSplitIcons: a dropped replay, a pop, another session and a second push leave no list waiting");
    g_mosIcons = g_mosPushIcons = 0;
    MapSpreadTestEnd();
    MapOpenSplitTestOff();
    g_pcOpenHook = nullptr;
}
