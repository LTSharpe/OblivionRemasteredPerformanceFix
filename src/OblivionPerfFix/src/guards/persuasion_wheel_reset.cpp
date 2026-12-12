// PersuasionWheelResetFix (S-130, worker s130fix 2026-12-09): the persuasion wheel's cones stop turning and all show the
// same colour after a round that left the NPC's disposition where it started (game bug, also without this fix).
//
// What happens (findings s130repro, s130fix; build 19115871). At the start of a persuasion and after each finished round
// (all four cones used) the old engine's persuasion menu lays out the next round (exe+0x67ADE90: the cones' reactions and
// shares, the round's MaxAward from the disposition) and queues Send_Wheel_Initialize_Data_Handler. That handler
// (exe+0x47321A0, game thread) copies the data into an FWheelInitializingData and hands it to
// VPersuasionMenuViewModel::SetWheelInitializingData (exe+0x4938870). The setter is the usual view-model setter: it
// compares the new data with the stored copy (view model +0xE0: 4 two-byte cone entries, 4 shares, MaxAward within 1e-8,
// two flags, one int) and only if something differs stores it and broadcasts the field (and one more). The wheel widget's
// binding on that field (UpdateInitWheel: ResetGameData + SetQuartersData; RotationIndex 0, the four used-cone masks off,
// the clicked flags re-armed) is what readies the wheel for the next round. The cones' order comes from a fixed seed, so
// for the same NPC the only thing that changes between rounds is the disposition-derived data: a round that ends at the
// disposition it started from, or so close that the coarse MaxAward comes out the same (in play most often at high
// disposition, around 75-79 where MaxAward is 3-4 and a round barely moves it, and at the floor of 0; at 100 the game greys
// out Start) produces identical data,
// nothing is broadcast, and the wheel keeps the finished round's state: all cones grey, no rotation, and picks that only
// finish the round. Re-opening the persuasion screen clears it (activation) until the next such round.
//
// The fix: the handler's one call to the setter (exe+0x473232E) goes to a hook. When the new data equals the stored copy
// by the setter's own rules (and only then), the hook makes the stored copy's last int differ from the new one before the
// setter runs; the game's own setter then takes its "changed" path: stores the same data and broadcasts both fields, so
// the wheel is readied exactly as after any round whose disposition changed. Data that differs: the call passes through
// unchanged. The view model's blueprint-callable setter (its exec thunk) is not touched. Live switch: off = the game's call.
// The last int (+0x28) is the NPC's base form id (set in exe+0x67ADE90); the setter's copy to view model +0x148 reads the
// NEW data, and the changed path (exe+0x490B5A0, which repeats the compare, then assigns the whole struct) overwrites the
// marked int before it broadcasts, all inside one synchronous game-thread call: the marked value is never seen. The
// changed path's compare is pattern-checked too (kAssignCmp), so a game update that changed it turns the fix off.
#include "common.h"

#include <atomic>
#include <cmath>

namespace opf {
namespace {

// The handler's call (build 19115871: exe+0x473230E; the call at +0x20 = exe+0x473232E):
//   48 8D 55 D0              lea rdx,[rbp-30h]           (the FWheelInitializingData on the stack)
//   41 0F B6 46 34 88 45 F4  41 0F B6 46 35 88 45 F5  41 8B 46 38 89 45 F8  F3 0F 11 45 F0
//   E8 [setter]              call SetWheelInitializingData (rcx = the view model)
//   48 8B 4D E0 48 85 C9 74 05 E8   (frees the struct's arrays)
constexpr const char* kSite =
    "48 8D 55 D0 41 0F B6 46 34 88 45 F4 41 0F B6 46 35 88 45 F5 41 8B 46 38 89 45 F8 F3 0F 11 45 F0 E8 ?? ?? ?? ?? "
    "48 8B 4D E0 48 85 C9 74 05 E8";
constexpr size_t kSiteCall = 32;
// The setter's head (exe+0x4938870): r11 = view model + 0xE0 (the stored struct), the three plain copies (+0x141, +0x143,
// +0x148), then the first array reads.
constexpr const char* kSetterHead =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 30 0F B6 42 25 4C 8D 99 E0 00 00 00 "
    "88 81 41 01 00 00 4C 8B D2 0F B6 42 24 48 8B E9 88 81 43 01 00 00 8B 42 28 89 81 48 01 00 00 48 8B 12 4D 8B 03 "
    "49 8B 73 10 4D 8B 72 10";
// Its last compares and the changed path (head + 0x13A): MaxAward |stored - new| > [tolerance] -> changed; the two flags;
// the int (+0x28): equal -> return; else the assign-and-broadcast call (rcx = view model, rdx = stored, r8 = new).
constexpr const char* kSetterTail =
    "F3 41 0F 10 43 20 F3 41 0F 5C 42 20 0F 54 05 ?? ?? ?? ?? 0F 2F 05 ?? ?? ?? ?? 77 20 41 0F B6 42 24 41 38 43 24 75 15 "
    "41 0F B6 42 25 41 38 43 25 75 0A 41 8B 42 28 41 39 43 28 74 ?? F2 0F 10 05 ?? ?? ?? ?? 4C 8D 4C 24 20 8B 05 ?? ?? ?? ?? "
    "4D 8B C2 49 8B D3 F2 0F 11 44 24 20 48 8B CD 89 44 24 28 E8";
constexpr size_t kTailAt = 0x13A, kTailMask = 12, kTailTol = 19;  // the andps with the fabs mask, the comiss with the tolerance
// The changed path exe+0x490B5A0 (the setter's last call; rbx = stored, rsi = new): its own compare of MaxAward (same mask and
// tolerance constants as the setter), the two flags and the int +0x28 (jnz -> assign + broadcast). At +0x12B.
constexpr const char* kAssignCmp =
    "F3 0F 5C 46 20 0F 54 05 ?? ?? ?? ?? 0F 2F 05 ?? ?? ?? ?? 77 ?? 0F B6 46 24 38 43 24 75 ?? 0F B6 46 25 38 43 25 75 ?? "
    "8B 46 28 39 43 28 75";
constexpr size_t kAssignCmpAt = 0x12B, kAssignMask = 5, kAssignTol = 12;
constexpr size_t kStored = 0xE0;  // the view model's WheelInitializingData

// FWheelInitializingData (the layout both compares read)
constexpr size_t kWedges = 0x00, kShares = 0x10, kMaxAward = 0x20, kFlagA = 0x24, kFlagB = 0x25, kLastInt = 0x28;

using SetterFn = void (*)(uint8_t* viewModel, const uint8_t* data);

uint8_t* g_site = nullptr;
uint8_t* g_stub = nullptr;
SetterFn g_setter = nullptr;
float g_tolerance = 1e-8f;
std::atomic<bool> g_enabled{true};
std::atomic<uint64_t> g_sends{0}, g_resent{0}, g_unread{0};
uint64_t g_sendsLogged = 0;
uint32_t g_detailLines = 0;

// 1 = equal by the setter's rules, 0 = differs, -1 = a read failed (then nothing is changed)
int SameAsStored(const uint8_t* stored, const uint8_t* in, float tolerance, float* maxAward)
{
    __try {
        const uint8_t* const sw = *reinterpret_cast<const uint8_t* const*>(stored + kWedges);
        const uint8_t* const iw = *reinterpret_cast<const uint8_t* const*>(in + kWedges);
        const int32_t* const ss = *reinterpret_cast<const int32_t* const*>(stored + kShares);
        const int32_t* const is = *reinterpret_cast<const int32_t* const*>(in + kShares);
        if (!sw || !iw || !ss || !is) return -1;
        *maxAward = *reinterpret_cast<const float*>(in + kMaxAward);
        for (int i = 0; i < 8; ++i)
            if (sw[i] != iw[i]) return 0;
        for (int i = 0; i < 4; ++i)
            if (ss[i] != is[i]) return 0;
        // the setter: changed if |stored - new| > tolerance (comiss; a NaN difference counts as equal there too)
        const float d = std::fabs(*reinterpret_cast<const float*>(stored + kMaxAward) - *maxAward);
        if (d > tolerance) return 0;
        if (stored[kFlagA] != in[kFlagA] || stored[kFlagB] != in[kFlagB]) return 0;
        if (*reinterpret_cast<const int32_t*>(stored + kLastInt) != *reinterpret_cast<const int32_t*>(in + kLastInt)) return 0;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool MarkChanged(uint8_t* stored, const uint8_t* in)
{
    __try {
        *reinterpret_cast<int32_t*>(stored + kLastInt) = ~*reinterpret_cast<const int32_t*>(in + kLastInt);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The handler's call (game thread)
void WheelDataHook(uint8_t* viewModel, const uint8_t* data)
{
    if (g_enabled.load(std::memory_order_relaxed) && viewModel && data) {
        g_sends.fetch_add(1, std::memory_order_relaxed);
        float maxAward = 0;
        const int same = SameAsStored(viewModel + kStored, data, g_tolerance, &maxAward);
        if (same == 1 && MarkChanged(viewModel + kStored, data)) {
            g_resent.fetch_add(1, std::memory_order_relaxed);
            if (g_detailLines < 8) {
                ++g_detailLines;
                Log("[perswheel] wheel data unchanged (MaxAward %.0f): sent as changed, the wheel is readied for the next round",
                    maxAward);
            }
        } else if (same < 0) {
            g_unread.fetch_add(1, std::memory_order_relaxed);
        }
    }
    g_setter(viewModel, data);
}

bool Fail(const char* why)
{
    Log("[perswheel] %s: PersuasionWheelResetFix not installed", why);
    return false;
}

}  // namespace

bool PersuasionWheelResetDiscover(const GameModule& game, uint8_t** site, uint8_t** setter, float* tolerance)
{
    const auto sites = FindAll(game.text, ParsePattern(kSite));
    if (sites.size() != 1) {
        Log("[perswheel] the wheel data handler's call not found (%zu matches; changed by an update or by another mod)",
            sites.size());
        return false;
    }
    uint8_t* const call = sites[0] + kSiteCall;
    uint8_t* const target = RipTarget(call, 1, 5);
    if (!game.text.Contains(target) || !MatchesAt(target, ParsePattern(kSetterHead)) ||
        !MatchesAt(target + kTailAt, ParsePattern(kSetterTail))) {
        Log("[perswheel] the handler's call does not reach SetWheelInitializingData as known (exe+0x%llX)",
            static_cast<unsigned long long>(target - game.base));
        return false;
    }
    // the changed path: the setter's last call, whose own compare must use the same constants and compare the int +0x28
    const size_t tailLen = ParsePattern(kSetterTail).size();
    uint8_t* const assign = RipTarget(target + kTailAt + tailLen - 1, 1, 5);
    if (!game.text.Contains(assign) || !MatchesAt(assign + kAssignCmpAt, ParsePattern(kAssignCmp)) ||
        RipTarget(assign + kAssignCmpAt + kAssignMask, 3, 7) != RipTarget(target + kTailAt + kTailMask, 3, 7) ||
        RipTarget(assign + kAssignCmpAt + kAssignTol, 3, 7) != RipTarget(target + kTailAt + kTailTol, 3, 7)) {
        Log("[perswheel] the setter's changed path (exe+0x%llX) does not compare as known",
            static_cast<unsigned long long>(assign - game.base));
        return false;
    }
    const float* const tol = reinterpret_cast<const float*>(RipTarget(target + kTailAt + kTailTol, 3, 7));
    if (!game.rdata.Contains(tol) || !(*tol > 0.0f && *tol < 1e-3f)) {
        Log("[perswheel] the setter's MaxAward tolerance is not where expected");
        return false;
    }
    *site = call;
    *setter = target;
    *tolerance = *tol;
    return true;
}

bool ApplyPersuasionWheelResetFix()
{
    const GameModule& game = Game();
    if (g_stub) {
        Log("[perswheel] already installed");
        return true;
    }
    uint8_t* call = nullptr;
    uint8_t* setter = nullptr;
    float tol = 0;
    if (!PersuasionWheelResetDiscover(game, &call, &setter, &tol)) return Fail("code not found");
    // stub: jmp [rip+0]; dq hook
    uint8_t* const stub = AllocNearGame(16);
    if (!stub) return Fail("no memory near the game's code");
    const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    void* const hook = reinterpret_cast<void*>(&WheelDataHook);
    memcpy(stub, jmp, sizeof jmp);
    memcpy(stub + sizeof jmp, &hook, sizeof hook);
    DWORD old;
    if (!VirtualProtect(stub, 16, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, 16);
    const int64_t rel = stub - (call + 5);
    if (rel != static_cast<int32_t>(rel)) {
        FreeOwnCode(stub);
        return Fail("stub out of reach");
    }
    g_setter = reinterpret_cast<SetterFn>(setter);
    g_tolerance = tol;
    uint8_t patch[5]{0xE8};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &r32, 4);
    if (!WriteCode(call, patch)) {
        FreeOwnCode(stub);
        return Fail("could not write the handler's call");
    }
    g_site = call;
    g_stub = stub;
    Log("[perswheel] wheel data handler's call exe+0x%llX -> SetWheelInitializingData exe+0x%llX (view model +0x%zX, "
        "MaxAward tolerance %g): unchanged round data is sent as changed: fix installed",
        static_cast<unsigned long long>(call - game.base), static_cast<unsigned long long>(setter - game.base), kStored,
        static_cast<double>(tol));
    return true;
}

void SetPersuasionWheelResetFixEnabled(bool enabled)
{
    if (!g_stub) return;
    if (g_enabled.exchange(enabled) != enabled) Log("[perswheel] PersuasionWheelResetFix %s", enabled ? "on" : "off");
}

void LogPersuasionWheelResetFixStats()
{
    const uint64_t sends = g_sends.load();
    if (!g_stub || sends == g_sendsLogged) return;
    Log("[perswheel] persuasion wheel: %llu round set-ups while on, %llu with unchanged data sent as changed (wheel readied), "
        "%llu unreadable (left to the game)",
        static_cast<unsigned long long>(sends), static_cast<unsigned long long>(g_resent.load()),
        static_cast<unsigned long long>(g_unread.load()));
    g_sendsLogged = sends;
}

bool PersuasionWheelResetFixInfo(PersuasionWheelResetInfo* out)
{
    if (!g_stub) return false;
    out->call = g_site;
    out->stub = g_stub;
    out->setter = reinterpret_cast<void*>(g_setter);
    out->hook = reinterpret_cast<void*>(&WheelDataHook);
    out->tolerance = g_tolerance;
    out->sends = g_sends.load();
    out->resent = g_resent.load();
    out->unread = g_unread.load();
    return true;
}

void PersuasionWheelResetTestSetup(void* fakeSetter)
{
    static SetterFn real = nullptr;
    if (fakeSetter) {
        if (!real) real = g_setter;
        g_setter = reinterpret_cast<SetterFn>(fakeSetter);
    } else if (real) {
        g_setter = real;
        real = nullptr;
    }
    g_sends = g_resent = g_unread = 0;
    g_sendsLogged = 0;
    g_detailLines = 0;
}

}  // namespace opf
