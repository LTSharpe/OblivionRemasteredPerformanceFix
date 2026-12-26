// NoMonitorCrashFix self-test (#124), included by selftest.cpp: discovery on the mapped exe (build 19115871: the window clamp's read
// at exe+0x475A337, resume 0x475A342, the "window fits" branch 0x475A4A2, Data / Num at rbp-31h / rbp-29h; the windowed resolution
// limit's read at exe+0x31AE2A3 in exe+0x31AE250, resume 0x31AE2AE), fail closed per place, then both stubs run from our own machine
// code on fake frames and a fake monitor list (index inside, at Num, negative, no list; on, off; lab builds also: held) with canary registers (the stubs leave
// everything but their documented scratch alone), then the install (each place
// becomes `jmp stub` + int3, the stub execute-read and byte-equal to one built for the real targets), the live switch and the stats.
#pragma once
namespace nomonitor {

// int Clamp(uint8_t* rbp, int64_t index, void* stub, uint64_t* out): rbp / rdi as at the site, jmp stub; the stub's two exits land
// on the pads: 1 = resume (*out = rcx, the element), 2 = the "fits" branch (*out = r8, Data).
static const uint8_t kClampCaller[] = {
    0x55, 0x57, 0x53, 0x41, 0x51,        // push rbp; push rdi; push rbx; push r9
    0x48, 0x83, 0xEC, 0x08,              // sub rsp,8
    0x48, 0x8B, 0xE9,                    // mov rbp,rcx
    0x48, 0x8B, 0xFA,                    // mov rdi,rdx
    0x41, 0xFF, 0xE0,                    // jmp r8
    0xB8, 0x01, 0x00, 0x00, 0x00,        // 18 resume pad: mov eax,1
    0xEB, 0x08,                          //    jmp tail
    0xB8, 0x02, 0x00, 0x00, 0x00,        // 25 skip pad: mov eax,2
    0x49, 0x8B, 0xC8,                    //    mov rcx,r8
    0x48, 0x83, 0xC4, 0x08,              // 33 tail: add rsp,8
    0x41, 0x59,                          //    pop r9
    0x49, 0x89, 0x09,                    //    mov [r9],rcx
    0x5B, 0x5F, 0x5D, 0xC3,              //    pop rbx; pop rdi; pop rbp; ret
};
constexpr size_t kClampResumePad = 18, kClampSkipPad = 25;
using ClampFn = int (*)(uint8_t* rbp, int64_t index, void* stub, uint64_t* out);

// uint8_t* Limit(int64_t index, uint32_t* out, void* stub): the game function's own prologue, rbx = index, rsi = out, jmp stub;
// the resume pad returns rdi (the element) through the same epilogue the stub's primary-display path uses.
static const uint8_t kLimitCaller[] = {
    0x48, 0x89, 0x5C, 0x24, 0x10,        // mov [rsp+10h],rbx
    0x48, 0x89, 0x74, 0x24, 0x18,        // mov [rsp+18h],rsi
    0x57,                                // push rdi
    0x48, 0x83, 0xEC, 0x20,              // sub rsp,20h
    0x48, 0x8B, 0xD9,                    // mov rbx,rcx
    0x48, 0x8B, 0xF2,                    // mov rsi,rdx
    0x41, 0xFF, 0xE0,                    // jmp r8
    0x48, 0x8B, 0xC7,                    // 24 resume pad: mov rax,rdi
    0x48, 0x8B, 0x5C, 0x24, 0x38,        //    mov rbx,[rsp+38h]
    0x48, 0x8B, 0x74, 0x24, 0x40,        //    mov rsi,[rsp+40h]
    0x48, 0x83, 0xC4, 0x20, 0x5F, 0xC3,  //    add rsp,20h; pop rdi; ret
};
constexpr size_t kLimitResumePad = 24;
using LimitFn = uint8_t* (*)(int64_t index, uint32_t* out, void* stub, uint64_t spare);

// A wrapper around either caller, to see which registers the stubs leave alone: sets r10 / r11, calls [target], then stores rdx, r9,
// r10, r11 into the buffer ([buffer]); rax (the result) and the stack are kept. Slots after the code: target at 56, buffer at 64.
constexpr uint64_t kCanary10 = 0x22222222ull, kCanary11 = 0x33333333ull;
static const uint8_t kWrapper[] = {
    0x48, 0x83, 0xEC, 0x28,                    //  0 sub rsp,28h
    0x41, 0xBA, 0x22, 0x22, 0x22, 0x22,        //  4 mov r10d,22222222h
    0x41, 0xBB, 0x33, 0x33, 0x33, 0x33,        // 10 mov r11d,33333333h
    0xFF, 0x15, 34, 0, 0, 0,                   // 16 call [rip+34]   -> slot at 56
    0x48, 0x8B, 0x0D, 35, 0, 0, 0,             // 22 mov rcx,[rip+35] -> slot at 64
    0x48, 0x89, 0x11,                          // 29 mov [rcx],rdx
    0x4C, 0x89, 0x49, 0x08,                    // 32 mov [rcx+8],r9
    0x4C, 0x89, 0x51, 0x10,                    // 36 mov [rcx+16],r10
    0x4C, 0x89, 0x59, 0x18,                    // 40 mov [rcx+24],r11
    0x48, 0x83, 0xC4, 0x28,                    // 44 add rsp,28h
    0xC3,                                      // 48 ret
};
static_assert(sizeof kWrapper == 49, "the wrapper's slots are at 56 / 64");

struct FakeShared {  // the layout the stubs read (no_monitor_guard.cpp's Shared)
    volatile uint8_t on, flag1, pad[6];  // flag1: the lab builds' test switch
    volatile uint64_t clampSkips, limitPrimary;
};

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    NoMonitorSites site{};
    const char *whyClamp = "", *whyLimit = "";
    const bool found = NoMonitorDiscover(game, &site, &whyClamp, &whyLimit);
    Check(found && site.clampSite == game.base + 0x475A337 && site.clampResume == game.base + 0x475A342 &&
              site.clampSkip == game.base + 0x475A4A2 && site.clampData == -0x31 && site.clampNum == -0x29,
          "nomonitor: the window clamp's monitor read at exe+0x475A337 (resume 0x475A342, 'fits' branch 0x475A4A2, Data rbp-31h, Num rbp-29h)");
    Check(found && site.limitFunction == game.base + 0x31AE250 && site.limitSite == game.base + 0x31AE2A3 &&
              site.limitResume == game.base + 0x31AE2AE && site.limitMetrics != nullptr,
          "nomonitor: the windowed resolution limit's monitor read at exe+0x31AE2A3 in exe+0x31AE250 (resume 0x31AE2AE)");
    if (!found) {
        Installed(false, "NoMonitorCrashFix (no monitor listed)");
        return;
    }
    uint8_t clampBefore[11], limitBefore[11];
    memcpy(clampBefore, site.clampSite, 11);
    memcpy(limitBefore, site.limitSite, 11);
    // fail closed: each place on its own
    {
        uint8_t* const b = site.clampSite + 7;  // imul rcx,rdi,68h -> 69h (another element size)
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x69};
        const bool setUp = orig[0] == 0x68 && WriteCode(b, changed);
        Check(setUp, "nomonitor: test set-up, the clamp's element size changed");
        if (setUp) {
            NoMonitorSites t{};
            const char *w1 = "", *w2 = "";
            const bool all = NoMonitorDiscover(game, &t, &w1, &w2);
            WriteCode(b, orig);
            Check(!all && !t.clampSite && t.limitSite == site.limitSite && strstr(w1, "was not found") != nullptr,
                  "nomonitor: another element size at the clamp: the clamp is not found, the limit still is");
        }
    }
    {
        uint8_t* const b = site.clampSkip;  // the 'fits' branch no longer starts with the metrics' clean-up
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x90};
        const bool setUp = orig[0] == 0x8B && WriteCode(b, changed);
        Check(setUp, "nomonitor: test set-up, the clamp's 'fits' branch changed");
        if (setUp) {
            NoMonitorSites t{};
            const char *w1 = "", *w2 = "";
            NoMonitorDiscover(game, &t, &w1, &w2);
            WriteCode(b, orig);
            Check(!t.clampSite && strstr(w1, "'window fits' branch") != nullptr, "nomonitor: another 'fits' branch: the clamp is not taken");
        }
    }
    {
        uint8_t* const b = site.limitFunction + 0xB4 + 10;  // mov rsi,[rsp+40h] -> [rsp+48h]: another frame
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x48};
        const bool setUp = orig[0] == 0x40 && WriteCode(b, changed);
        Check(setUp, "nomonitor: test set-up, the limit's end changed");
        if (setUp) {
            NoMonitorSites t{};
            const char *w1 = "", *w2 = "";
            NoMonitorDiscover(game, &t, &w1, &w2);
            WriteCode(b, orig);
            Check(t.clampSite == site.clampSite && !t.limitSite && strstr(w2, "end is not as known") != nullptr,
                  "nomonitor: another frame at the limit's end: the limit is not taken, the clamp still is");
        }
    }

    // both stubs run from our own code
    uint8_t* const code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    Check(code != nullptr, "nomonitor: test set-up, memory for the callers");
    if (!code) return;
    memset(code, 0xCC, 4096);
    uint8_t* const clampCaller = code, *const limitCaller = code + 0x100, *const clampStub = code + 0x200, *const limitStub = code + 0x300;
    memcpy(clampCaller, kClampCaller, sizeof kClampCaller);
    memcpy(limitCaller, kLimitCaller, sizeof kLimitCaller);
    static FakeShared sh{};
    alignas(16) static uint8_t list[3 * 0x68];
    alignas(16) static uint8_t metrics[0x80];
    alignas(16) static uint8_t frame[0x100];
    const size_t n1 = NoMonitorBuildClampStub(clampStub, site, &sh, clampCaller + kClampResumePad, clampCaller + kClampSkipPad);
    const size_t n2 = NoMonitorBuildLimitStub(limitStub, site, &sh, limitCaller + kLimitResumePad, metrics);
    Check(n1 <= 0x100 && n2 <= 0x100 && memcmp(clampStub, site.clampSite, 4) == 0 && memcmp(limitStub, "\x48\x8B\x05", 3) == 0,
          "nomonitor: the stubs fit and start with the game's own load (clamp) / the switch (limit)");
    FlushInstructionCache(GetCurrentProcess(), code, 4096);
    static uint64_t canary[4];
    uint8_t* const clampWrap = code + 0x400, *const limitWrap = code + 0x480;
    const auto makeWrapper = [&](uint8_t* at, const void* target) {
        memcpy(at, kWrapper, sizeof kWrapper);
        const void* buf = canary;
        memcpy(at + 56, &target, 8);
        memcpy(at + 64, &buf, 8);
    };
    makeWrapper(clampWrap, clampCaller);
    makeWrapper(limitWrap, limitCaller);
    FlushInstructionCache(GetCurrentProcess(), code, 4096);
    bool canariesKept = true;
    int canaryChecks = 0;
    const auto clamp = [&](uint8_t* rbpArg, int64_t index, void* stub, uint64_t* o) {
        const int r = reinterpret_cast<ClampFn>(clampWrap)(rbpArg, index, stub, o);
        canariesKept = canariesKept && canary[0] == static_cast<uint64_t>(index) && canary[1] == reinterpret_cast<uint64_t>(o) &&
                       canary[2] == kCanary10 && canary[3] == kCanary11;
        ++canaryChecks;
        return r;
    };
    const auto limit = [&](int64_t index, uint32_t* o, void* stub) {
        constexpr uint64_t kSpare = 0x5A5A5A5Aull;
        uint8_t* const r = reinterpret_cast<LimitFn>(limitWrap)(index, o, stub, kSpare);
        canariesKept = canariesKept && canary[0] == reinterpret_cast<uint64_t>(o) && canary[1] == kSpare && canary[2] == kCanary10 &&
                       canary[3] == kCanary11;
        ++canaryChecks;
        return r;
    };
    uint8_t* const rbp = frame + 0x80;
    const auto setFrame = [&](const void* data, int32_t num) {
        memset(frame, 0, sizeof frame);
        memcpy(rbp + site.clampData, &data, 8);
        memcpy(rbp + site.clampNum, &num, 4);
    };
    const auto setMetrics = [&](const void* data, int32_t num) {
        memset(metrics, 0, sizeof metrics);
        const int32_t w = 2560, h = 1440;
        memcpy(metrics, &w, 4);
        memcpy(metrics + 4, &h, 4);
        memcpy(metrics + 8, &data, 8);
        memcpy(metrics + 0x10, &num, 4);
    };
    const uint64_t L = reinterpret_cast<uint64_t>(list);
    uint64_t out = 0;
    sh.on = 1;
    sh.clampSkips = 0;
    setFrame(list, 2);
    int r1 = clamp(rbp, 1, clampStub, &out);
    Check(r1 == 1 && out == L + 0x68 && sh.clampSkips == 0, "nomonitor: clamp, index 1 of 2: the game's element, not counted");
    r1 = clamp(rbp, 0, clampStub, &out);
    Check(r1 == 1 && out == L, "nomonitor: clamp, index 0 of 2: the game's element");
    r1 = clamp(rbp, 2, clampStub, &out);
    Check(r1 == 2 && out == L && sh.clampSkips == 1, "nomonitor: clamp, index 2 of 2: the 'fits' branch with r8 = Data, counted");
    r1 = clamp(rbp, -1, clampStub, &out);
    Check(r1 == 2 && out == L && sh.clampSkips == 2, "nomonitor: clamp, index -1: the 'fits' branch");
    setFrame(nullptr, 0);
    r1 = clamp(rbp, 0, clampStub, &out);
    Check(r1 == 2 && out == 0 && sh.clampSkips == 3, "nomonitor: clamp, no list (#124's case): the 'fits' branch with r8 = 0");
    setFrame(list, 0);
    r1 = clamp(rbp, 0, clampStub, &out);
    Check(r1 == 2 && out == L && sh.clampSkips == 4, "nomonitor: clamp, an empty list with memory: the 'fits' branch");
    sh.on = 0;
    setFrame(nullptr, 0);
    r1 = clamp(rbp, 0, clampStub, &out);
    Check(r1 == 1 && out == 0 && sh.clampSkips == 4, "nomonitor: clamp, off: the game's unchecked element (address 0 + 0x30 would be read)");
    setFrame(list, 2);
    r1 = clamp(rbp, 5, clampStub, &out);
    Check(r1 == 1 && out == L + 5 * 0x68, "nomonitor: clamp, off, index 5 of 2: the game's unchecked element");

    uint32_t res[2] = {7, 7};
    sh.on = 1;
    sh.limitPrimary = 0;
    setMetrics(list, 2);
    uint8_t* e = limit(1, res, limitStub);
    Check(e == list + 0x68 && res[0] == 7 && sh.limitPrimary == 0, "nomonitor: limit, index 1 of 2: the game's element, the result untouched");
    e = limit(2, res, limitStub);
    Check(e == reinterpret_cast<uint8_t*>(res) && res[0] == 2560 && res[1] == 1440 && sh.limitPrimary == 1,
          "nomonitor: limit, index 2 of 2: the primary display's size, returned as the function does, counted");
    res[0] = res[1] = 7;
    e = limit(-1, res, limitStub);
    Check(e == reinterpret_cast<uint8_t*>(res) && res[0] == 2560 && res[1] == 1440 && sh.limitPrimary == 2, "nomonitor: limit, index -1: the primary display's size");
    setMetrics(nullptr, 0);
    res[0] = res[1] = 7;
    e = limit(0, res, limitStub);
    Check(e == reinterpret_cast<uint8_t*>(res) && res[0] == 2560 && res[1] == 1440 && sh.limitPrimary == 3,
          "nomonitor: limit, no list: the primary display's size");
    sh.on = 0;
    setMetrics(list, 2);
    e = limit(3, res, limitStub);
    Check(e == list + 3 * 0x68 && sh.limitPrimary == 3, "nomonitor: limit, off: the game's unchecked element");
    Check(canariesKept && canaryChecks >= 13, "nomonitor: both stubs leave rdx, r9, r10 and r11 alone on every path (rax, rcx and the flags are their scratch)");
    VirtualFree(code, 0, MEM_RELEASE);

    // the install on the mapped exe
    Check(InstallNoMonitorCrashFix(), "nomonitor: installed");
    NoMonitorInfo ni{};
    if (!Installed(NoMonitorCrashFixInfo(&ni) && ni.clampStub && ni.limitStub, "NoMonitorCrashFix (no monitor listed)")) return;
    const auto isJump = [](const uint8_t* at, const uint8_t* stub) {
        for (int i = 5; i < 11; ++i)
            if (at[i] != 0xCC) return false;
        return at[0] == 0xE9 && RipTarget(at, 1, 5) == stub;
    };
    Check(ni.clampSite == site.clampSite && isJump(site.clampSite, ni.clampStub) &&
              isJump(site.limitSite, ni.limitStub),
          "nomonitor: both places are `jmp stub` + 6 bytes int3");
    uint8_t want[0x100];
    NoMonitorSites orig = site;  // the builders copy the game's instructions: from the bytes saved before the install
    orig.clampSite = clampBefore;
    orig.limitSite = limitBefore;
    memset(want, 0xCC, sizeof want);
    const size_t w1 = NoMonitorBuildClampStub(want, orig, ni.shared, site.clampResume, site.clampSkip);
    const bool clampEq = memcmp(want, ni.clampStub, w1) == 0;
    memset(want, 0xCC, sizeof want);
    const size_t w2 = NoMonitorBuildLimitStub(want, orig, ni.shared, site.limitResume, site.limitMetrics);
    Check(clampEq && memcmp(want, ni.limitStub, w2) == 0, "nomonitor: the installed stubs are the ones built for the real targets");
    MEMORY_BASIC_INFORMATION mbi{};
    Check(VirtualQuery(ni.clampStub, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ, "nomonitor: the stubs are execute-read");
    Check(InstallNoMonitorCrashFix() && LogContains("[nomonitor] already installed"), "nomonitor: second installation finds it in place");
    SetNoMonitorCrashFix(true);
    Check(NoMonitorCrashFixInfo(&ni) && ni.on && LogContains("[nomonitor] NoMonitorCrashFix on"), "nomonitor: switched on, one log line");
    SetNoMonitorCrashFix(false);
    Check(NoMonitorCrashFixInfo(&ni) && !ni.on && LogContains("[nomonitor] NoMonitorCrashFix off"), "nomonitor: switched off, one log line");
    SetNoMonitorCrashFix(true);
}

}  // namespace nomonitor
