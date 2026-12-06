// FoliageDetailTrim (optional tweak, off by default): coarser Nanite detail in the main view, for foliage-heavy views
// where the graphics card, not the CPU, sets the frame time.
//
// Epic's Nanite picks, per cluster, the coarsest level of detail whose error stays under a limit measured in screen
// pixels. The game's limit at FSR Performance (r.Nanite.ViewMeshLODBias.Min -0.567) is about 1.35 output pixels. Level 1
// raises it to about 2.8 output pixels (r.Nanite.ViewMeshLODBias.Min 0.5: about 2.1 times coarser at FSR Performance,
// Quality and Balanced; 1.4 times at Native AA; no effect without a temporal upscaler) so trees, grass and rocks in the
// main view are drawn with fewer triangles. The virtual shadow maps use their own limit and are not touched by level 1.
// Measured at 4K, FSR Performance, hardware RT mode 3: about 1.4 to 1.7 ms less GPU time per frame in dense foliage
// (Aleswell, rain; clear weather measured with the equivalent r.Nanite.ViewMeshLODBias.Offset 1.5). A level 2 of our
// test builds also set r.Nanite.MinPixelsPerEdgeHW 128 (UE default 32), which left black holes on some large wall
// triangles (S-114, Arch-Mage's Quarters); it was dropped before 2.0.0: 2 or higher now acts as 1 (logged) and
// r.Nanite.MinPixelsPerEdgeHW is never set or looked up.
//
// It changes the picture on purpose: distant and fine geometry (leaves, branches, rock edges) is slightly simpler.
// Settled stills stayed within the difference between two identical frames; no popping was seen in motion.
//
// How: the variable is RenderThreadSafe, so IConsoleVariable::Set must run on the game thread (off it the render
// thread's copy is never written in a shipping build). It runs there, at every UWorld::AddToWorld call, like
// NavQueryPriority; the monitor thread only passes the key. The variable is found through the game's console manager
// (as SeparableSkinAbove4K does). The value is set at the variable's own current priority, so the priority is never
// raised: switching the key off (or 0 at the next call) puts the game's exact value back, and a later change by the game
// at a priority above ours still wins. A change by the game at the same priority (a graphics-settings apply) is undone by
// our next call. A value set above the Engine.ini [SystemSettings] priority (console, command line, code) is left alone.
// Takes a restart to switch on, then live; the value is re-checked at the next area-streaming step, not every frame.
#include "common.h"

#include <atomic>
#include <cmath>

namespace opf {
namespace {

constexpr wchar_t kMinName[] = L"r.Nanite.ViewMeshLODBias.Min";
// EConsoleVariableFlags (UE 5.3): the priority is the top byte (4 = Engine.ini [SystemSettings]); ECVF_RenderThreadSafe 0x20.
constexpr uint32_t kSetByMask = 0xFF000000u, kSetBySystemSettingsIni = 0x04000000u, kRenderThreadSafe = 0x20u;
constexpr size_t kGetFlags = 0x18, kSet = 0x80, kGetFloat = 0x98, kFindVar = 0xB8;
constexpr float kMinValue = 0.5f;        // level 1 (2 and higher act as 1)
constexpr int kMaxFindTries = 4000;      // game-thread calls
constexpr unsigned kRecheckEvery = 16;   // settled calls between value checks
constexpr int kMaxFailures = 3;

using GetFlagsFn = uint32_t (*)(void*);
using GetFloatFn = float (*)(void*);
using SetFn = void (*)(void*, const wchar_t*, uint32_t);
using FindCvarFn = void* (*)(void* manager, const wchar_t* name, bool trackFrequentCalls);

struct Var {
    const wchar_t* name;
    void* c = nullptr;
    bool ours = false;         // we hold it at our value
    float replaced = 0;        // the value we replaced
    uint32_t replacedPri = 0;  // the priority it had (we set at the same one)
    bool leftAloneLogged = false;
    int failures = 0;          // Sets without effect; after kMaxFailures no more tries (logged once)
};
Var g_min{kMinName};
std::atomic<int> g_key{0};        // monitor thread -> game thread
std::atomic<bool> g_warm{false};  // the monitor thread has looked up the console manager
int g_decided = 0, g_findTries = 0;
unsigned g_calls = 0;
bool g_gaveUp = false;
long g_sets = 0;

void** VTable(void* obj) { return *static_cast<void***>(obj); }
uint32_t Flags(void* c) { return reinterpret_cast<GetFlagsFn>(VTable(c)[kGetFlags / 8])(c); }
float Float(void* c) { return reinterpret_cast<GetFloatFn>(VTable(c)[kGetFloat / 8])(c); }
void SetFloat(void* c, float v, uint32_t priority)
{
    wchar_t text[32];
    swprintf(text, 32, L"%.9g", static_cast<double>(v));
    reinterpret_cast<SetFn>(VTable(c)[kSet / 8])(c, text, priority);
}
bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

// Game thread, SEH-guarded by the caller.
bool Find()
{
    if (g_min.c) return true;
    if (g_gaveUp) return false;
    void** const slot = SeparableSkinConsoleManager();
    void* const manager = slot ? *slot : nullptr;
    if (manager) {
        const auto find = reinterpret_cast<FindCvarFn>(VTable(manager)[kFindVar / 8]);
        void* const a = find(manager, kMinName, false);
        if (a) {
            const float va = Float(a);
            const uint32_t fa = Flags(a);
            // Layout sanity (the vtable offsets are shared with the other console-variable keys): a RenderThreadSafe
            // float with a finite, sane value.
            if (!(fa & kRenderThreadSafe) || !std::isfinite(va) || std::fabs(va) > 10.0f) {
                Log("[folitrim] %ls (flags %08X, %g) does not look as expected: FoliageDetailTrim unavailable", kMinName, fa, va);
                g_gaveUp = true;
                return false;
            }
            g_min.c = a;
            Log("[folitrim] found: %ls = %g (priority %u)", kMinName, va, (fa & kSetByMask) >> 24);
            return true;
        }
    }
    if (++g_findTries >= kMaxFindTries) {
        Log("[folitrim] the console variable not found: FoliageDetailTrim unavailable");
        g_gaveUp = true;
    }
    return false;
}

// Put the variable at `target` (want) or back to the game's value (not want, only while it still holds ours).
void Apply(Var& v, bool want, float target)
{
    const uint32_t pri = Flags(v.c) & kSetByMask;
    const float now = Float(v.c);
    if (want) {
        if (v.ours && Near(now, target)) return;  // settled
        if (v.failures >= kMaxFailures) return;
        if (pri > kSetBySystemSettingsIni) {      // console, command line or code: theirs
            if (!v.leftAloneLogged) {
                v.leftAloneLogged = true;
                Log("[folitrim] %ls is set at priority %u (above Engine.ini): left alone", v.name, pri >> 24);
            }
            v.ours = false;
            return;
        }
        if (!v.ours) { v.replaced = now; v.replacedPri = pri; }
        SetFloat(v.c, target, pri);  // at its own priority: never raised
        ++g_sets;
        v.ours = Near(Float(v.c), target);
        if (!v.ours) {
            if (++v.failures >= kMaxFailures)
                Log("[folitrim] %ls: Set has no effect (reads %g, priority %u): not tried again", v.name, Float(v.c), pri >> 24);
        } else {
            Log("[folitrim] %ls %g -> %g (priority %u kept)", v.name, v.replaced, target, pri >> 24);
        }
    } else if (v.ours) {
        v.ours = false;
        if (Near(now, target) && pri == v.replacedPri) {
            SetFloat(v.c, v.replaced, v.replacedPri);
            ++g_sets;
            Log("[folitrim] %ls put back to %g", v.name, v.replaced);
        }
    }
}

}  // namespace

// Monitor thread, once per second: the key (0 off, 1 Min 0.5; 2 or higher act as 1, logged once per value). Looks up the
// console manager once so that its pattern search never runs on the game thread.
void SetFoliageDetailTrim(int level)
{
    static int clampLogged = 0;
    if (level < 0) level = 0;
    if (level > 1) {
        if (level != clampLogged) {
            clampLogged = level;
            Log("[folitrim] FoliageDetailTrim=%d acts as 1 (level 2 was dropped: its r.Nanite.MinPixelsPerEdgeHW 128 left "
                "black holes on some walls)", level);
        }
        level = 1;
    }
    if (level && !g_warm.load(std::memory_order_relaxed)) {
        SeparableSkinConsoleManager();
        g_warm.store(true, std::memory_order_release);
    }
    g_key.store(level, std::memory_order_relaxed);
}

// Game thread, at every UWorld::AddToWorld call (StreamGranBeforeAdd); a few loads once settled.
void FoliageDetailTrimOnGameThread()
{
    const int key = g_key.load(std::memory_order_relaxed);
    if (key == g_decided && (key == 0 || ++g_calls % kRecheckEvery != 0)) return;
    if (key == 0 && !g_min.ours) { g_decided = 0; return; }
    if (g_gaveUp || !g_warm.load(std::memory_order_acquire)) return;
    __try {
        if (!Find()) return;
        Apply(g_min, key >= 1, kMinValue);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("[folitrim] fault while setting the console variable: FoliageDetailTrim off");
        g_gaveUp = true;
        g_min.ours = false;
    }
    if (key != g_decided) {
        g_decided = key;
        Log("[folitrim] FoliageDetailTrim=%d (%ld sets so far)", key, g_sets);
    }
}

void FoliageDetailTrimTestSetup(void* minCvar)
{
    g_min = Var{kMinName};
    g_min.c = minCvar;
    g_gaveUp = false;
    g_findTries = 0;
    g_decided = 0;
    g_calls = 0;
    g_sets = 0;
    g_key.store(0);
    g_warm.store(minCvar != nullptr);
}

long FoliageDetailTrimSets() { return g_sets; }

bool FoliageDetailTrimNamesInGame()
{
    const GameModule& game = Game();
    const size_t n = (wcslen(kMinName) + 1) * sizeof(wchar_t);
    for (const uint8_t* p = game.rdata.begin; p + n <= game.rdata.end; p += 2)
        if (memcmp(p, kMinName, n) == 0) return true;
    return false;
}

}  // namespace opf
