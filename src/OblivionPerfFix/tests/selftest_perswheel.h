// PersuasionWheelResetFix self-test (S-130), included by selftest.cpp: discovery on the mapped exe (build 19115871: the
// handler's call exe+0x473232E to SetWheelInitializingData exe+0x4938870, tolerance 1e-8), fail closed on a changed setter
// byte (not installed, nothing written, one log line), the install (call -> stub -> hook), then the hook with a fake setter
// and fake view-model / data structs: unchanged data is marked changed (the stored last int becomes ~new) and the setter
// runs; changed data, a MaxAward change above the tolerance, a change inside the tolerance (equal), a changed flag, a cone
// or a share, unreadable arrays, a null view model and the switch-off pass through untouched; a NaN MaxAward and other array
// lengths count as equal (as in the game); fail closed on a changed compare in the setter's changed path exe+0x490B5A0;
// the detail-line cap.
#pragma once
#include <limits>
namespace perswheel {

static int g_setterCalls = 0;
static uint8_t* g_lastVm = nullptr;
static const uint8_t* g_lastData = nullptr;
static void FakeSetter(uint8_t* vm, const uint8_t* data)
{
    ++g_setterCalls;
    g_lastVm = vm;
    g_lastData = data;
}

// FWheelInitializingData: wedges TArray (8 bytes used), shares TArray (4 ints), MaxAward, two flags, last int
struct Wheel {
    uint8_t* wedges;
    int32_t wn, wm;
    int32_t* shares;
    int32_t sn, sm;
    float maxAward;
    uint8_t flagA, flagB, pad[2];
    int32_t last;
};
static_assert(offsetof(Wheel, shares) == 0x10 && offsetof(Wheel, maxAward) == 0x20 && offsetof(Wheel, flagA) == 0x24 &&
                  offsetof(Wheel, flagB) == 0x25 && offsetof(Wheel, last) == 0x28,
              "FWheelInitializingData layout");

static int LogCount(const char* text)
{
    opf::LogFlush();
    int n = 0;
    if (FILE* f = _wfsopen(L"selftest.log", L"r", _SH_DENYNO)) {
        char line[1024];
        while (fgets(line, sizeof line, f)) n += strstr(line, text) != nullptr;
        fclose(f);
    }
    return n;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    uint8_t* site = nullptr;
    uint8_t* setter = nullptr;
    float tol = 0;
    const bool found = PersuasionWheelResetDiscover(game, &site, &setter, &tol);
    Check(found && site == game.base + 0x473232E && setter == game.base + 0x4938870 && tol == 1e-8f,
          "perswheel: the handler's call exe+0x473232E reaches SetWheelInitializingData exe+0x4938870 (MaxAward tolerance 1e-8)");
    if (!found) return;
    uint8_t before[5];
    memcpy(before, site, sizeof before);
    {
        uint8_t* const b = setter + 0x21;  // lea r11,[rcx+0E0h]: the stored struct's offset -> 0E8h
        const uint8_t orig[1] = {b[0]}, changed[1] = {0xE8};
        const bool setUp = orig[0] == 0xE0 && b[-1] == 0x99 && WriteCode(b, changed);
        Check(setUp, "perswheel: test set-up, the setter's struct offset changed");
        if (setUp) {
            PersuasionWheelResetInfo x{};
            const bool refused = !ApplyPersuasionWheelResetFix();
            WriteCode(b, orig);
            Check(refused && memcmp(site, before, sizeof before) == 0 && !PersuasionWheelResetFixInfo(&x) &&
                      LogContains("[perswheel] code not found: PersuasionWheelResetFix not installed"),
                  "perswheel: a changed setter byte: not installed, nothing written, one log line");
        }
    }
    {
        uint8_t* const b = setter + 0x13A + 58;  // the last compare's `jz` (74) -> jnz (75)
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x75};
        const bool setUp = orig[0] == 0x74 && WriteCode(b, changed);
        Check(setUp, "perswheel: test set-up, the setter's last compare changed");
        if (setUp) {
            const bool refused = !ApplyPersuasionWheelResetFix();
            WriteCode(b, orig);
            Check(refused && memcmp(site, before, sizeof before) == 0, "perswheel: a changed compare: not installed, nothing written");
        }
    }
    {
        // the changed path exe+0x490B5A0: its compare of the int +0x28 (`cmp [rbx+28h],eax`) -> +0x2C
        uint8_t* const b = game.base + 0x490B5A0 + 0x12B + 44;
        const uint8_t orig[1] = {b[0]}, changed[1] = {0x2C};
        const bool setUp = orig[0] == 0x28 && b[-1] == 0x43 && b[-2] == 0x39 && WriteCode(b, changed);
        Check(setUp, "perswheel: test set-up, the changed path's int compare changed");
        if (setUp) {
            const bool refused = !ApplyPersuasionWheelResetFix();
            WriteCode(b, orig);
            Check(refused && memcmp(site, before, sizeof before) == 0 &&
                      LogContains("[perswheel] the setter's changed path (exe+0x490B5A0) does not compare as known"),
                  "perswheel: a changed compare in the setter's changed path: not installed, nothing written, one log line");
        }
    }

    Check(ApplyPersuasionWheelResetFix(), "persuasion wheel reset fix installed");
    PersuasionWheelResetInfo pi{};
    if (!Installed(PersuasionWheelResetFixInfo(&pi), "PersuasionWheelResetFix (persuasion wheel)")) return;
    Check(pi.call == site && site[0] == 0xE8 && RipTarget(site, 1, 5) == pi.stub && pi.stub[0] == 0xFF && pi.stub[1] == 0x25 &&
              *reinterpret_cast<void* const*>(pi.stub + 6) == pi.hook && pi.setter == setter,
          "perswheel: the handler's call goes to the stub, the stub to the hook, the hook keeps the setter");
    Check(ApplyPersuasionWheelResetFix(), "perswheel: second installation finds the fix in place");

    // ---- the hook with fakes ----
    using HookFn = void (*)(uint8_t*, const uint8_t*);
    const auto hook = reinterpret_cast<HookFn>(pi.hook);
    PersuasionWheelResetTestSetup(reinterpret_cast<void*>(&FakeSetter));
    alignas(16) static uint8_t vm[0x160];
    static uint8_t sWedges[8], nWedges[8];
    static int32_t sShares[4], nShares[4];
    Wheel* const stored = reinterpret_cast<Wheel*>(vm + 0xE0);
    static Wheel in{};
    auto reset = [&] {
        memset(vm, 0, sizeof vm);
        const uint8_t w[8] = {1, 7, 2, 7, 3, 7, 0, 7};
        const int32_t s[4] = {100, 75, 50, 25};
        memcpy(sWedges, w, 8);
        memcpy(nWedges, w, 8);
        memcpy(sShares, s, 16);
        memcpy(nShares, s, 16);
        *stored = Wheel{sWedges, 4, 4, sShares, 4, 4, 25.0f, 1, 0, {0, 0}, 0x1234};
        in = Wheel{nWedges, 4, 4, nShares, 4, 4, 25.0f, 1, 0, {0, 0}, 0x1234};
        g_setterCalls = 0;
    };
    const auto data = reinterpret_cast<const uint8_t*>(&in);
    reset();
    hook(vm, data);
    PersuasionWheelResetFixInfo(&pi);
    Check(g_setterCalls == 1 && g_lastVm == vm && g_lastData == data && stored->last == ~0x1234 && in.last == 0x1234 &&
              stored->maxAward == 25.0f && pi.sends == 1 && pi.resent == 1,
          "perswheel: unchanged data (net-zero round): the stored last int becomes ~new, the setter runs (its changed path)");
    Check(LogContains("[perswheel] wheel data unchanged (MaxAward 25): sent as changed"), "perswheel: one detail line");
    reset();
    in.maxAward = 28.0f;
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == 0x1234, "perswheel: MaxAward changed: passed through, nothing written");
    reset();
    stored->maxAward = 1e-9f;
    in.maxAward = 0.5e-8f;  // 4e-9 apart: equal by the setter's rule
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == ~0x1234, "perswheel: MaxAward within the setter's tolerance: equal, marked");
    reset();
    stored->maxAward = 0.0f;
    in.maxAward = 2e-8f;
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == 0x1234, "perswheel: MaxAward beyond the tolerance: passed through");
    reset();
    in.flagB = 1;
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == 0x1234, "perswheel: a flag changed: passed through");
    reset();
    in.last = 0x1235;
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == 0x1234, "perswheel: the last int changed: passed through");
    reset();
    nWedges[5] = 6;
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == 0x1234, "perswheel: a cone entry changed: passed through");
    reset();
    nShares[3] = 100;
    nShares[0] = 25;
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == 0x1234, "perswheel: the shares changed: passed through");
    reset();
    stored->wedges = nullptr;
    hook(vm, data);
    PersuasionWheelResetFixInfo(&pi);
    Check(g_setterCalls == 1 && stored->last == 0x1234 && pi.unread == 1, "perswheel: an empty stored array: left to the game");
    reset();
    stored->shares = reinterpret_cast<int32_t*>(static_cast<uintptr_t>(0x10));  // unreadable
    hook(vm, data);
    PersuasionWheelResetFixInfo(&pi);
    Check(g_setterCalls == 1 && stored->last == 0x1234 && pi.unread == 2, "perswheel: an unreadable array: left to the game");
    reset();
    hook(nullptr, data);
    Check(g_setterCalls == 1 && g_lastVm == nullptr, "perswheel: no view model: the setter is called as by the game");
    reset();
    stored->maxAward = std::numeric_limits<float>::quiet_NaN();
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == ~0x1234, "perswheel: a NaN MaxAward (stored): equal by comiss/ja, marked");
    reset();
    stored->maxAward = std::numeric_limits<float>::quiet_NaN();
    in.maxAward = std::numeric_limits<float>::quiet_NaN();
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == ~0x1234, "perswheel: NaN on both sides: equal, marked");
    reset();
    stored->wn = 6;
    stored->sn = 5;
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == ~0x1234,
          "perswheel: other array lengths with equal first entries: equal (the game compares no length), marked");
    {
        const int linesBefore = LogCount("[perswheel] wheel data unchanged");
        for (int i = 0; i < 12; ++i) {
            reset();
            hook(vm, data);
        }
        const int after = LogCount("[perswheel] wheel data unchanged");
        Check(after == 8 && linesBefore < 8,
              "perswheel: detail lines capped at 8 per session (the stats line counts the rest)");
    }
    reset();
    SetPersuasionWheelResetFixEnabled(false);
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == 0x1234, "perswheel: switched off: the game's call, nothing written");
    SetPersuasionWheelResetFixEnabled(true);
    reset();
    hook(vm, data);
    Check(g_setterCalls == 1 && stored->last == ~0x1234, "perswheel: switched on again: marked");
    LogPersuasionWheelResetFixStats();
    Check(LogContains("[perswheel] persuasion wheel:"), "perswheel: the stats line");
    PersuasionWheelResetTestSetup(nullptr);
}

}  // namespace perswheel
