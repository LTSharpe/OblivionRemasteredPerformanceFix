// MenuGpuWarm self-test (S-108), included by selftest.cpp: discovery on the mapped exe (build 19115871: the player menu's
// close handler VPlayerMenuHandlersATO::CloseMenu exe+0x656F990, the pause menu's close handler exe+0x656FA00, Altar's
// legacy CloseMenu exe+0x4917520), the counting entry stubs on two fake functions of both shapes (a prologue moved, and
// `xor ecx,ecx; jmp`), then the per-frame state machine against a fake console variable: mode 1 on at the close signal and
// off at the first world frame with the value and priority found put back; mode 2 from 0.2 s after a box menu opens; the
// busy gate, the abort on late frames, the 1.5 s cap, a signal outside the mask, the key switched off while warm, a value
// set above the Engine.ini priority and a value already 1 left alone. Round 2: the input stub at
// UEnhancedPlayerInput::ProcessActionMappingEvent (exe+0x3934550) on a fake (a close press, input at all, releases and
// other actions), mode 1's rest after 5 s without input and its restart on input, mode 3 from the close press.
#pragma once
namespace gpuwarm {

struct FakeCvar {
    void** vt;
    int32_t value;
    uint32_t flags;
};
static void* g_vt[32] = {};
static int g_sets = 0;
static uint32_t FakeGetFlags(void* self) { return static_cast<FakeCvar*>(self)->flags; }
static int32_t FakeGetInt(void* self) { return static_cast<FakeCvar*>(self)->value; }
static void FakeSet(void* self, const wchar_t* v, uint32_t pri)
{
    FakeCvar* c = static_cast<FakeCvar*>(self);
    ++g_sets;
    if ((pri & 0xFF000000u) < (c->flags & 0xFF000000u)) return;  // UE: a lower priority does not change it
    c->value = _wtoi(v);
    c->flags = (c->flags & 0x00FFFFFFu) | (pri & 0xFF000000u);
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t *ato = nullptr, *pause = nullptr, *legacy = nullptr;
    const bool found = MenuGpuWarmDiscover(game, &ato, &pause, &legacy);
    Check(found && ato == game.base + 0x656F990 && pause == game.base + 0x656FA00 && legacy == game.base + 0x4917520,
          "gpuwarm: close handlers exe+0x656F990 (player menu, scope name checked) / exe+0x656FA00 (pause) / legacy CloseMenu exe+0x4917520");
    Check(MenuGpuWarmTestFindActionEvent(game) == game.base + 0x3934550,
          "gpuwarm: the input actions' update UEnhancedPlayerInput::ProcessActionMappingEvent at exe+0x3934550 (one match, both "
          "stack-slot pins)");
    uint8_t *exitH = nullptr, *bookH = nullptr;
    MenuGpuWarmTestFindHandlers(game, &exitH, &bookH);
    Check(exitH == game.base + 0x656E330 && bookH == game.base + 0x65715E0,
          "gpuwarm: container exit exe+0x656E330 / book close exe+0x65715E0 (handler shape + scope name)");

    // ---- stubs on fakes
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x2000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    Check(mem != nullptr, "gpuwarm: test memory");
    if (!mem) return;
    // A: push rbx; sub rsp,30h; lea eax,[rcx+rdx]; add rsp,30h; pop rbx; ret
    static const uint8_t fa[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x8D, 0x04, 0x11, 0x48, 0x83, 0xC4, 0x30, 0x5B, 0xC3};
    memcpy(mem, fa, sizeof fa);
    // T: lea eax,[rcx+7]; ret     B: xor ecx,ecx; jmp T
    static const uint8_t ft[] = {0x8D, 0x41, 0x07, 0xC3};
    memcpy(mem + 0x40, ft, sizeof ft);
    uint8_t* const b = mem + 0x80;
    b[0] = 0x33; b[1] = 0xC9; b[2] = 0xE9;
    const int32_t rel = static_cast<int32_t>((mem + 0x40) - (b + 7));
    memcpy(b + 3, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), mem, 0x100);
    using F2 = int (*)(int, int);
    using F1 = int (*)(int);
    Check(reinterpret_cast<F2>(mem)(3, 4) == 7 && reinterpret_cast<F1>(b)(5) == 7, "gpuwarm: fakes run before the patch");
    static volatile uint64_t ca = 0, cb = 0;
    uint8_t moved[6];
    memcpy(moved, mem, 6);
    const bool pa = MenuGpuWarmTestPatch(mem, 6, moved, 6, mem + 6, &ca, mem + 0x1000);
    static const uint8_t xorEcx[2] = {0x33, 0xC9};
    const bool pb = MenuGpuWarmTestPatch(b, 7, xorEcx, 2, mem + 0x40, &cb, mem + 0x1040);
    Check(pa && pb && mem[0] == 0xE9 && b[0] == 0xE9 && mem[5] == 0xCC && b[5] == 0xCC && b[6] == 0xCC,
          "gpuwarm: both entries jump to their stubs (rest of the moved bytes filled with int3)");
    const int ra = reinterpret_cast<F2>(mem)(30, 12), rb = reinterpret_cast<F1>(b)(99);
    const int ra2 = reinterpret_cast<F2>(mem)(1, 1);
    Check(ra == 42 && ra2 == 2 && rb == 7 && ca == 2 && cb == 1, "gpuwarm: the stubs count each call and the functions return as before");

    // the input stub: fake ProcessActionMappingEvent = mov rax,rsp; mov [rax+10h],rdx; mov eax,42; ret
    uint8_t* const fe = mem + 0xC0;
    static const uint8_t fev[] = {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x50, 0x10, 0xB8, 0x2A, 0x00, 0x00, 0x00, 0xC3};
    memcpy(fe, fev, sizeof fev);
    FlushInstructionCache(GetCurrentProcess(), fe, sizeof fev);
    constexpr uint64_t kClose = 0x0000000000123456ull, kOther = 0x0000000000654321ull;
    const size_t stubLen = MenuGpuWarmTestPressPatch(fe, mem + 0x1100, kClose, nullptr, nullptr);
    Check(stubLen > 0 && stubLen <= 192 && fe[0] == 0xE9 && fe[5] == 0xCC && fe[6] == 0xCC,
          "gpuwarm: the input stub fits its 192 bytes and the entry jumps to it");
    using FE = int (*)(void*, void*, double, int, const double*, int, void*, void*);
    alignas(8) uint8_t closeObj[0x20] = {}, otherObj[0x20] = {};
    memcpy(closeObj + 0x18, &kClose, 8);
    memcpy(otherObj + 0x18, &kOther, 8);
    const double one[4] = {1, 0, 0, 0}, zero[4] = {0, 0, 0, 0}, negZero[4] = {-0.0, -0.0, 0, 0}, y[4] = {0, 0.5, 0, 0},
                 drift[4] = {0.2, -0.24, 0.1, 0}, negZ[4] = {0, 0, -0.3, 0};
    uint64_t pr = 0, in = 0;
    auto ev = [&](void* action, const double* v, int keyEvent) {
        return reinterpret_cast<FE>(fe)(nullptr, action, 0.016, 0, v, keyEvent, nullptr, nullptr);
    };
    int rets = 0;
    rets += ev(closeObj, one, 1) == 42;   // a close press
    MenuGpuWarmTestPressPatch(nullptr, nullptr, 0, &pr, &in);
    const bool pressOne = pr == 1 && in == 1;
    rets += ev(closeObj, one, 2) == 42;   // held: input, no new press
    rets += ev(closeObj, zero, 1) == 42;  // released: nothing
    rets += ev(otherObj, one, 1) == 42;   // another action: input only
    rets += ev(nullptr, one, 1) == 42;    // no action: nothing
    rets += ev(closeObj, one, 0) == 42;   // KeyEvent None: nothing
    rets += ev(closeObj, negZero, 1) == 42;  // -0: nothing
    rets += ev(otherObj, y, 2) == 42;     // a 2D value (Y only): input
    rets += ev(closeObj, nullptr, 1) == 42;  // no value: nothing
    rets += ev(otherObj, drift, 2) == 42;    // a resting stick's raw drift (all |c| < 0.25): nothing
    rets += ev(closeObj, drift, 1) == 42;    // the same as an edge: no press, no input
    rets += ev(otherObj, negZ, 2) == 42;     // Z -0.3: input
    MenuGpuWarmTestPressPatch(nullptr, nullptr, 0, &pr, &in);
    Check(rets == 12 && pressOne && pr == 1 && in == 5,
          "gpuwarm: the input stub counts a close press (Actuated, |value| >= 0.25) and any held/actuated action with a "
          "component of at least 0.25; releases, None, -0, small drift, no action or value pass; the function returns as before");
    VirtualFree(mem, 0, MEM_RELEASE);

    // ---- state machine
    g_vt[0x18 / 8] = reinterpret_cast<void*>(&FakeGetFlags);
    g_vt[0x80 / 8] = reinterpret_cast<void*>(&FakeSet);
    g_vt[0x90 / 8] = reinterpret_cast<void*>(&FakeGetInt);
    FakeCvar cv{g_vt, 0, 0x01000020u};  // RenderThreadSafe, set by scalability (priority 1)
    uint64_t sig[kMenuGpuWarmSignals] = {}, input = 0;
    uint32_t box = 0;
    int64_t t = 1000000;
    const int64_t fr = 16667;
    int nm = 1;  // named freezes while in a menu (state 1)
    auto step = [&](int state, float gpu, int key, uint32_t mask = 3) {
        t += fr;
        MenuGpuWarmTestStep(t, state, state == 1 ? nm : 0, sig, input, box, gpu, key, mask);
    };
    uint64_t closes, warmed, gated, aborted, left;
    constexpr int KS = 2, KM = 1, KP = 3;  // key values: 2 = from the close signal (lab), 1 = the whole menu, 3 = the close press

    // mode 1: the close signal starts it, the world's first frame ends it
    MenuGpuWarmTestSetup(&cv);
    for (int i = 0; i < 5; ++i) step(0, 11, KS);
    ++box;
    for (int i = 0; i < 30; ++i) step(1, 9, KS);
    const bool offBefore = !MenuGpuWarmTestWarm() && cv.value == 0;
    ++sig[0];
    step(1, 9, KS);
    const bool onAtSignal = MenuGpuWarmTestWarm() && cv.value == 1 && (cv.flags >> 24) == 1;
    for (int i = 0; i < 18; ++i) step(1, 12, KS);
    const bool stillOn = MenuGpuWarmTestWarm();
    step(0, 20, KS);
    const bool offAtWorld = !MenuGpuWarmTestWarm() && cv.value == 0 && (cv.flags >> 24) == 1;
    for (int i = 0; i < 70; ++i) step(0, 11, KS);
    MenuGpuWarmTestCounts(&closes, &warmed, &gated, &aborted, &left);
    Check(offBefore && onAtSignal && stillOn && offAtWorld && closes == 1 && warmed == 1,
          "gpuwarm: mode 2 (lab) holds the variable from the close signal to the world's first frame, value and priority put back");

    // mode 1: a signal outside the mask starts nothing; the pause signal does
    MenuGpuWarmTestSetup(&cv);
    ++box;
    for (int i = 0; i < 10; ++i) step(1, 9, KS);
    ++sig[2];
    step(1, 9, KS);
    const bool legacyIgnored = !MenuGpuWarmTestWarm();
    ++sig[1];
    step(1, 9, KS);
    const bool pauseStarts = MenuGpuWarmTestWarm();
    // the 1.5 s cap
    for (int i = 0; i < 95; ++i) step(1, 9, KS);
    const bool cappedOff = !MenuGpuWarmTestWarm() && cv.value == 0;
    step(0, 11, KS);
    Check(legacyIgnored && pauseStarts && cappedOff, "gpuwarm: mode 2 (lab) follows the signal mask and stops 1.5 s after the request");

    // mode 1: from 0.5 s after a box menu opens (+ the gate's samples); key off while warm restores at once
    MenuGpuWarmTestSetup(&cv);
    ++box;
    for (int i = 0; i < 31; ++i) step(1, 9, KM);
    const bool m2early = !MenuGpuWarmTestWarm();
    for (int i = 0; i < 6; ++i) step(1, 9, KM);
    const bool m2on = MenuGpuWarmTestWarm() && cv.value == 1;
    step(1, 9, 0);
    const bool keyOff = !MenuGpuWarmTestWarm() && cv.value == 0;
    step(0, 11, 0);
    Check(m2early && m2on && keyOff, "gpuwarm: mode 1 starts after 0.5 s and four gate samples; switching the key off puts the value back at once");

    // mode 1 rests 5 s after the last input and starts again on input; a close press during the rest starts it too
    MenuGpuWarmTestSetup(&cv);
    ++box;
    for (int i = 0; i < 60; ++i) step(1, 9, KM);
    const bool restOn = MenuGpuWarmTestWarm();
    for (int i = 0; i < 245; ++i) step(1, 9, KM);  // just over 5 s after the open (its input)
    const bool rested = !MenuGpuWarmTestWarm() && cv.value == 0 && MenuGpuWarmTestRests() == 1;
    ++input;
    step(1, 9, KM);
    const bool again = MenuGpuWarmTestWarm() && cv.value == 1;
    for (int i = 0; i < 310; ++i) step(1, 9, KM);
    const bool rested2 = !MenuGpuWarmTestWarm() && MenuGpuWarmTestRests() == 2;
    ++sig[3];
    step(1, 9, KM);
    const bool pressWakes = MenuGpuWarmTestWarm();
    for (int i = 0; i < 20; ++i) step(1, 9, KM);
    step(0, 11, KM);
    const bool restWorldOff = !MenuGpuWarmTestWarm() && cv.value == 0;
    for (int i = 0; i < 70; ++i) step(0, 11, KM);
    Check(restOn && rested && again && rested2 && pressWakes && restWorldOff,
          "gpuwarm: mode 1 rests 5 s after the last input, starts again on input or a close press, ends at the world");

    // mode 3: nothing in the menu, on at the close press, off at the world; a press without a close ends after 1.5 s
    MenuGpuWarmTestSetup(&cv);
    ++box;
    for (int i = 0; i < 120; ++i) step(1, 9, KP);
    const bool p3off = !MenuGpuWarmTestWarm() && cv.value == 0;
    ++sig[3];
    ++input;
    step(1, 9, KP);
    const bool p3on = MenuGpuWarmTestWarm() && cv.value == 1;
    for (int i = 0; i < 20; ++i) step(1, 9, KP);
    step(0, 11, KP);
    const bool p3world = !MenuGpuWarmTestWarm() && cv.value == 0;
    for (int i = 0; i < 70; ++i) step(0, 11, KP);
    ++box;
    for (int i = 0; i < 40; ++i) step(1, 9, KP);
    ++sig[3];
    step(1, 9, KP);
    const bool p3again = MenuGpuWarmTestWarm();
    for (int i = 0; i < 95; ++i) step(1, 9, KP);
    const bool p3cap = !MenuGpuWarmTestWarm() && cv.value == 0;
    step(0, 11, KP);
    Check(p3off && p3on && p3world && p3again && p3cap, "gpuwarm: mode 3 holds the variable from the close press to the world (1.5 s cap)");

    // review 2026-12-10: the latest press counts (mode 3); the close message drops the load and ends the box state (a box
    // menu closed into a conversation); no GPU frame time = no load
    MenuGpuWarmTestSetup(&cv);
    ++box;
    for (int i = 0; i < 40; ++i) step(1, 9, KP);
    ++sig[3];
    for (int i = 0; i < 100; ++i) step(1, 9, KP);  // a Back inside a sub-page: on, then the 1.5 s cap
    const bool backCapped = !MenuGpuWarmTestWarm();
    ++sig[3];
    step(1, 9, KP);
    const bool latestOn = MenuGpuWarmTestWarm() && cv.value == 1;
    for (int i = 0; i < 16; ++i) step(1, 9, KP);
    ++sig[0];  // the old engine's close message: off now, the world's first frame is stock
    step(1, 9, KP);
    const bool offAtMessage = !MenuGpuWarmTestWarm() && cv.value == 0;
    step(1, 9, KP);
    step(0, 11, KP);
    for (int i = 0; i < 70; ++i) step(0, 11, KP);
    Check(backCapped && latestOn && offAtMessage, "gpuwarm: mode 3 follows the latest close press; the close message ends the load before the world");
    MenuGpuWarmTestSetup(&cv);
    ++box;  // a box menu over a conversation
    for (int i = 0; i < 60; ++i) step(1, 9, KM);
    const bool dlgOn = MenuGpuWarmTestWarm();
    ++sig[4];  // its exit message; the conversation (a named freeze, the world drawn) goes on
    step(1, 9, KM);
    bool dlgOff = !MenuGpuWarmTestWarm() && cv.value == 0;
    for (int i = 0; i < 120; ++i) {
        if (i % 20 == 0) ++input;
        step(1, 11, KM);
        if (MenuGpuWarmTestWarm()) dlgOff = false;
    }
    ++box;  // a new preview-box menu
    for (int i = 0; i < 40; ++i) step(1, 9, KM);
    const bool newBoxOn = MenuGpuWarmTestWarm();
    step(0, 11, KM);
    for (int i = 0; i < 70; ++i) step(0, 11, KM);
    Check(dlgOn && dlgOff, "gpuwarm: a close message ends the load and the box state (no load in the conversation behind it, input or not)");
    Check(newBoxOn, "gpuwarm: the next preview-box open starts mode 1 again");
    // a box menu over a conversation (named 1 -> 2) whose close sends none of the four messages (repair, spell purchase,
    // training): the drop of the named-freeze count (2 -> 1) ends the load and the box state
    MenuGpuWarmTestSetup(&cv);
    for (int i = 0; i < 30; ++i) step(1, 11, KM);  // the conversation
    nm = 2;
    ++box;
    for (int i = 0; i < 60; ++i) step(1, 9, KM);
    const bool svcOn = MenuGpuWarmTestWarm();
    nm = 1;
    step(1, 11, KM);
    bool svcOff = !MenuGpuWarmTestWarm() && cv.value == 0;
    for (int i = 0; i < 120; ++i) {
        if (i % 20 == 0) ++input;
        step(1, 11, KM);
        if (MenuGpuWarmTestWarm()) svcOff = false;
    }
    step(0, 11, KM);
    for (int i = 0; i < 70; ++i) step(0, 11, KM);
    Check(svcOn && svcOff, "gpuwarm: a named freeze ending inside a menu stretch (a service menu over a conversation closed) ends the load and the box state");
    MenuGpuWarmTestSetup(&cv);
    ++box;
    bool noGpuOff = true;
    for (int i = 0; i < 200; ++i) {
        step(1, -1, KM);
        if (MenuGpuWarmTestWarm()) noGpuOff = false;
    }
    ++sig[3];
    step(1, -1, KP);
    if (MenuGpuWarmTestWarm()) noGpuOff = false;
    step(0, -1, KP);
    Check(noGpuOff && cv.value == 0, "gpuwarm: without the GPU frame time modes 1 and 3 put no load on");

    // the busy gate and the abort
    MenuGpuWarmTestSetup(&cv);
    ++box;
    for (int i = 0; i < 40; ++i) step(1, 15, KS);  // 15 of 16.7 ms busy: no room (samples from 0.5 s)
    ++sig[0];
    step(1, 15, KS);
    const bool gatedOff = !MenuGpuWarmTestWarm() && cv.value == 0;
    step(0, 15, KS);
    // the abort (mode 1, input every second so it does not rest): a short spike such as the map tab's first frames
    // (g3: 8 frames of 17-35 ms GPU) keeps the load; a card that stays late drops it after a net 30 late frames
    MenuGpuWarmTestSetup(&cv);
    ++box;
    int fi = 0;
    auto run = [&](int n, float gpu) { for (int i = 0; i < n; ++i) { if (++fi % 60 == 0) ++input; step(1, gpu, KM); } };
    run(45, 9);
    const bool on2 = MenuGpuWarmTestWarm();
    run(20, 16.5f);  // late while the clock rises: kept (0.75 s grace)
    const bool graceKept = MenuGpuWarmTestWarm();
    run(30, 9);
    run(7, 17.5f);
    run(1, 35.0f);
    run(2, 18.0f);  // a page switch's spike: 10 late frames
    run(30, 9);
    const bool spikeKept = MenuGpuWarmTestWarm();
    run(29, 16.5f);
    const bool almostKept = MenuGpuWarmTestWarm();
    run(1, 16.5f);
    const bool abortedOff = !MenuGpuWarmTestWarm() && cv.value == 0;
    step(0, 11, KM);
    MenuGpuWarmTestCounts(&closes, &warmed, &gated, &aborted, &left);
    Check(gatedOff, "gpuwarm: no load on a busy card (the busy gate)");
    Check(on2 && graceKept && spikeKept && almostKept,
          "gpuwarm: late frames in the first 0.75 s of the load, a 10-frame spike (a page switch) and 29 late frames keep it");
    static char abortMsg[160];
    snprintf(abortMsg, sizeof abortMsg, "gpuwarm: a net 30 late frames after the grace drop the load (warm %d, value %d, aborted %llu)",
             abortedOff ? 0 : 1, cv.value, static_cast<unsigned long long>(aborted));
    Check(abortedOff && aborted == 1, abortMsg);
    // a card late on two frames of three (busy, not one spike) is dropped too, within ~1.5 s
    MenuGpuWarmTestSetup(&cv);
    ++box;
    fi = 0;
    run(45, 9);
    run(50, 9);  // past the grace
    const bool on3 = MenuGpuWarmTestWarm();
    int mixedAt = -1;
    for (int k = 0; k < 60 && mixedAt < 0; ++k) {
        run(2, 16.5f);
        run(1, 9);
        if (!MenuGpuWarmTestWarm()) mixedAt = k;
    }
    step(0, 11, KM);
    Check(on3 && mixedAt >= 0, "gpuwarm: a card late on two frames of three drops the load (leaky count)");

    // values that are not ours: console priority, already 1
    MenuGpuWarmTestSetup(&cv);
    cv.value = 0;
    cv.flags = 0x0B000020u;
    ++box;
    for (int i = 0; i < 10; ++i) step(1, 9, KS);
    ++sig[0];
    step(1, 9, KS);
    const bool consoleLeft = !MenuGpuWarmTestWarm() && cv.value == 0;
    step(0, 11, KS);
    cv.flags = 0x01000020u;
    cv.value = 1;
    ++box;
    for (int i = 0; i < 10; ++i) step(1, 9, KS);
    ++sig[0];
    step(1, 9, KS);
    step(0, 11, KS);
    const bool oneLeft = cv.value == 1;
    MenuGpuWarmTestCounts(&closes, &warmed, &gated, &aborted, &left);
    Check(consoleLeft && oneLeft && left == 2 && warmed == 0, "gpuwarm: a console value and a value already 1 are left alone");
    MenuGpuWarmTestReset();
}

}  // namespace gpuwarm
