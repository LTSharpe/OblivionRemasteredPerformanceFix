// MapCaptureAnimWakeFix (worker menuanim 2026-12-13; S-051; findings "mapcapbuildfix2", "menuanim"): the local map's scene
// captures no longer make the characters around the player animate behind the paused map.
//
// The game bug (also without this mod). UE 5.3 marks every primitive that any view draws as "rendered now": the visibility
// pass (SceneVisibility.cpp, FRelevancePacket::MarkRelevant), the shadow-caster gathering (ShadowSetup.cpp, two places)
// and the ray-traced dynamic geometry near a view (DeferredShadingRenderer.cpp) call FPrimitiveSceneInfo::
// UpdateComponentLastRenderTime (build 19115871 exe+0x21E8EB0), which writes the component's LastRenderTime (+0x384),
// LastRenderTimeOnScreen (+0x388) and its actor's LastRenderTime. A scene capture is a view like any other. A skinned mesh
// counts as recently rendered while LastRenderTime > world time - 1 s (SkinnedMeshComponent.cpp:1359) and only then ticks
// its pose and refreshes its bones every frame. While the map is open the game draws no world on screen and the old engine
// is paused, so stock stops animating the characters 1 s after the open: except that each local-map capture pair (three at
// every open, one at every page switch; map_local_capture.cpp) draws the area around the player into the map's textures,
// and the characters in it then animate fully for one more second behind the full-screen map, unseen (our test: about 420
// vs 7 kinematic writes and 30 vs 9 parallel animation evaluations per frame, game thread +5 ms and workers +20 ms per
// frame for ~80 frames after each pair). Characters should not animate while a menu pauses the game.
// Epic has not changed this in 5.4.4 - 5.7.4 or ue5-main (read 2026-12-13): 5.6+ only skips the component write for
// primitives not known to be unoccluded; captures still count.
//
// The fix. The component and actor writes are skipped while the engine renders a capture of the game's two local-map
// capture components: a CaptureScene call made by ULocalMapManager::TriggerLocalMapMode's own two calls (by return address;
// the map menu is its only caller), or, while a menu holds the game frozen (the freeze subsystem's named freezes), a call on
// a component named LocalMapSceneDepthCaptureComponent, LocalMapDepthCaptureComponent or LocalMapBaseColorCaptureComponent
// (FName number 0; a map mod that captures the game's components itself in its own paused menu). So the characters stay
// in the engine's own not-rendered mode behind the map, the state stock reaches when no capture is taken; the main view's
// own writes are untouched (frames before the open and after the close keep them as in the game). The renderer's own
// copy (FPrimitiveSceneInfo::LastRenderTime, written by the callers before the call) is left as in the game, and nothing
// the capture draws reads the component fields, so each capture renders its scene state the same way. The scene state can
// differ: a character's pose (and not-rendered-culled particles) in a capture taken more than 1 s after the world was last
// drawn on screen is the one of about that moment, not of up to 1 s after the previous capture, as in stock for any capture
// taken more than 1 s after the previous one (a page switch after a longer wait). Measured within the run-to-run floors.
// How a write is matched to a capture: (1) CaptureScene's entry (exe+0x30691B0, game thread) notes the world time
// (UWorld::TimeSeconds, as a float: the time FSceneViewFamily gets from UWorld::GetTime and the writes receive) when the
// component is one of the two (above); (2) the render thread's call of UpdateSceneCaptureContentDeferred_RenderThread (exe+0x22E9BE0,
// from exe+0x22EA96C; every deferred scene capture) is wrapped: while it runs, the times noted in the last 2 s are published
// and a depth counter is set; (3) UpdateComponentLastRenderTime's entry jumps to a stub that returns at once only when the
// depth counter is set and its time argument is one of the published times, else runs the game's code. The main view is never
// rendered inside (2), and another capture (a mod's, a character preview) matches only when taken in the same frame as a
// local-map capture (its writes for the same world time are then skipped too). Mods: a map mod that keeps the game's map
// menu (TriggerLocalMapMode) or captures the game's two components in a paused menu keeps the fix; a minimap / HUD mod that
// captures those components during play (no menu freeze) gets the stock stamps; one with its own capture components (another
// name) gets stock behaviour; a mod that calls TriggerLocalMapMode itself during play would get the fix's skip (not known to
// exist); a mod that reads the components' LastRenderTime sees the not-rendered times behind the map.
// With MapLocalCaptureLazy on, this key also removes the one extra slow frame that key adds to a world -> local page switch
// (its capture there falls inside the burst); with this key off, MapLocalCaptureLazy keeps that frame.
//
// Ini [Fixes] MapCaptureAnimWakeFix: 0 = off (nothing installed), 1 = on; installed at start-up if on, then live.
#include "common.h"

#include <intrin.h>

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// FPrimitiveSceneInfo::UpdateComponentLastRenderTime (exe+0x21E8EB0), whole: rax = ComponentForDebuggingOnly (+0x188);
// [rax+0x384] = time (xmm1); if (r8b) [rax+0x388] = time; rax = OwnerLastRenderTime (+0x18); if (rax) [rax] = time; ret
constexpr char kLrtFn[] =
    "48 8B 81 ?? ?? 00 00 F3 0F 11 88 ?? ?? 00 00 45 84 C0 74 0F 48 8B 81 ?? ?? 00 00 F3 0F 11 88 ?? ?? 00 00 48 8B 41 ?? "
    "48 85 C0 74 04 F3 0F 11 08 C3";
constexpr size_t kLrtFirst = 7;  // mov rax,[rcx+188h]: copied into the stub
// UpdateSceneCaptureContent_RenderThread (exe+0x22EA8D0): the deferred shading path's call (exe+0x22EA96C) with its ten
// arguments (four registers, six stack slots 0x20..0x48)
constexpr char kCapRtCall[] =
    "83 F8 01 0F 85 ?? ?? ?? ?? 0F B6 84 24 ?? ?? 00 00 4C 8B CB 88 44 24 48 4C 8B C5 0F B6 84 24 ?? ?? 00 00 48 8B D6 88 44 "
    "24 40 48 8B CF 48 8B 84 24 ?? ?? 00 00 48 89 44 24 38 0F B6 84 24 ?? ?? 00 00 88 44 24 30 48 8B 84 24 ?? ?? 00 00 48 89 "
    "44 24 28 48 8B 84 24 ?? ?? 00 00 48 89 44 24 20 E8";
constexpr size_t kCapRtCallAt = 0x60;
// ... its callee, UpdateSceneCaptureContentDeferred_RenderThread (exe+0x22E9BE0): prologue
constexpr char kDeferredFn[] = "40 55 53 56 57 41 54 41 55 41 56 41 57 48 81 EC ?? ?? 00 00 48 8D 6C 24";
// USceneCaptureComponent2D::CaptureScene (exe+0x30691B0): world = [this+0xB0] or GetWorld(), Scene [world+0x1E0], IsVisible
constexpr char kCaptureFn[] =
    "48 89 5C 24 10 57 48 83 EC 70 48 8B B9 ?? ?? 00 00 48 8B D9 48 85 FF 75 0D E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 74 ?? 48 83 "
    "BF ?? ?? 00 00 00 74 ?? 48 8B 03 48 8B CB FF 90 ?? ?? 00 00 84 C0 74";
constexpr size_t kCaptureWorldAt = 13;
constexpr uint8_t kCapturePrologue[5] = {0x48, 0x89, 0x5C, 0x24, 0x10};  // mov [rsp+10h],rbx: 5 bytes, no rip operand
// UPrimitiveComponent::WasRecentlyRendered(float) (exe+0x304DDE0, as npc_pacing.cpp): world [this+0xB0], DeltaTimeSeconds,
// TimeSeconds (double) [world+0x6C0], LastRenderTime [this+0x384]
constexpr char kCompRendered[] =
    "40 55 48 83 EC 30 48 8B 81 ?? ?? 00 00 48 8B E9 0F 29 74 24 20 0F 28 F1 48 85 C0 75 ?? E8 ?? ?? ?? ?? 48 85 C0 "
    "0F 84 ?? ?? ?? ?? F3 0F 10 88 ?? ?? 00 00 F3 0F 58 0D ?? ?? ?? ?? F2 0F 10 90 ?? ?? 00 00 48 8B 05 ?? ?? ?? ?? "
    "F3 0F 10 85 ?? ?? 00 00";
constexpr size_t kCompWorldAt = 9, kCompTimeAt = 63, kCompLastAt = 78;
// ULocalMapManager::TriggerLocalMapMode's two CaptureScene calls (exe+0x4844930 / +0x4844984, as map_local_capture.cpp):
// mov rcx,[rbx+0xD0 / 0xD8]; SetVisibility(true); mov rcx,[rbx+...]; call CaptureScene
constexpr char kTrigCapD[] = "48 8B 8B D0 00 00 00 45 33 C0 B2 01 48 8B 01 FF 90 D0 02 00 00 48 8B 8B D0 00 00 00 E8";
constexpr char kTrigCapB[] =
    "48 8B 8B D8 00 00 00 45 33 C0 B2 01 48 8B 01 FF 90 D0 02 00 00 48 8B 8B D8 00 00 00 E8 ?? ?? ?? ?? C6 83 00 01 00 00 01";
constexpr size_t kTrigCapCall = 0x1C;
// the components' object names (the player controller's properties LocalMapSceneDepthCaptureComponent /
// LocalMapBaseColorCaptureComponent; the exe's own subobject names LocalMapDepthCaptureComponent / ...BaseColor...)
constexpr const wchar_t* kCompNames[3] = {L"LocalMapSceneDepthCaptureComponent", L"LocalMapDepthCaptureComponent",
                                          L"LocalMapBaseColorCaptureComponent"};

constexpr int kTimes = 4;
constexpr uint32_t kNoTime = 0xFFFFFFFFu;  // a NaN: never a world time
constexpr uint64_t kLiveMs = 2000;

// Read by the stub (rip-relative), written by our C++ code: the second page of our region (read-write)
struct StubData {
    volatile int32_t depth;         // > 0 while a capture with noted times renders (render thread)
    volatile uint32_t pad;
    volatile uint32_t times[kTimes];  // the published times (float bits), kNoTime when unused
    volatile uint64_t skipped;      // writes skipped (lock inc by the stub)
};

using LrtFn = void (*)(void* sceneInfo, float time, bool onScreen);
using CaptureFn = void (*)(uint8_t* component);
using DeferredFn = void (*)(void* cmd, void* renderer, void* target, void* targetTexture, const void* eventName,
                            const void* copyInfo, bool mips, const void* mipsParams, bool clear, bool ortho);
struct NameId {
    uint32_t index = 0, number = 0;
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);

struct State {
    MapCaptureAnimSites s;
    uint8_t lrtOrig[5] = {};
    StubData* data = nullptr;
    CaptureFn captureOrig = nullptr;  // the trampoline (or a fake in the self-test)
    DeferredFn deferredOrig = nullptr;
    FNameFn fname = nullptr;
    uint32_t names[3] = {};  // FName indexes of kCompNames (0 = not found)
    const uint8_t* trigRet[2] = {};  // return addresses of Trigger's two CaptureScene calls
    uint64_t nameTriedMs = 0;
    bool installed = false, searched = false;
};
State g;
std::atomic<int> g_mode{0};
std::atomic<uint64_t> g_ring[kTimes];  // (ms << 32) | float bits; 0 = empty
std::atomic<uint32_t> g_ringNext{0};
std::atomic<uint64_t> g_noted{0}, g_renders{0}, g_bracketed{0}, g_other{0};
uint64_t g_logged = 0;
bool g_testing = false;
uint64_t g_testMs = 0;
int g_testFreeze = 1;  // self-test: 0/1 = no menu freeze / a menu freeze
bool g_freezeFound = false;
std::atomic<uint64_t> g_outside{0};  // named-component captures with no menu freeze (stamped as stock)

// A menu holds the game frozen (the freeze subsystem's named freezes; the map, inventory, dialogue...). Game thread.
bool MenuFrozen()
{
    if (g_testing) return g_testFreeze != 0;
    int32_t named = 0, mode = 0;
    return g_freezeFound && ReadMenuFreeze(&named, &mode) && named != 0;
}

uint64_t NowMs() { return g_testing ? g_testMs : GetTickCount64(); }

// ---- the game thread: CaptureScene ----
// Looks the names up (FNAME_Find: none until a name exists), again at most once a second while one is missing
void LookUpNames()
{
    if ((g.names[0] || g.names[1]) && g.names[2]) return;
    if (!g.fname) return;
    const uint64_t now = NowMs();
    if (g.nameTriedMs && now - g.nameTriedMs < 1000) return;
    g.nameTriedMs = now;
    for (int i = 0; i < 3; ++i) {
        NameId n;
        g.fname(&n, kCompNames[i], 0);
        g.names[i] = n.index;
    }
}

// One of the local map's two capture components: called from Trigger's own two CaptureScene calls (also through
// MapLocalCaptureLazy's stubs, which jump), or by its object name (number 0) while a menu holds the game frozen
bool LocalMapComponent(const uint8_t* comp, const void* ret)
{
    if (ret && (ret == g.trigRet[0] || ret == g.trigRet[1])) return true;
    LookUpNames();
    const NameId n = *reinterpret_cast<const NameId*>(comp + 0x18);  // UObject NamePrivate
    if (n.number != 0 || !n.index) return false;
    for (uint32_t k : g.names)
        if (k && k == n.index) {
            if (MenuFrozen()) return true;
            g_outside.fetch_add(1, std::memory_order_relaxed);  // e.g. a minimap mod during play: stock stamps
            return false;
        }
    return false;
}

void Note(uint8_t* comp, const void* ret)
{
    if (!comp) return;
    if (!LocalMapComponent(comp, ret)) {
        if (g_other.fetch_add(1, std::memory_order_relaxed) < 4 && !g_testing) {
        }
        return;
    }
    uint8_t* const world = *reinterpret_cast<uint8_t* const*>(comp + g.s.worldOff);
    if (!world) return;  // CaptureScene asks GetWorld(): not this component's case in the game; left as stock
    const float t = static_cast<float>(*reinterpret_cast<const double*>(world + g.s.timeOff));
    uint32_t bits;
    memcpy(&bits, &t, sizeof bits);
    const uint64_t v = (NowMs() << 32) | bits;
    for (auto& r : g_ring)  // the same time again (the two components, the pairs of one frame): refresh its stamp
        if (static_cast<uint32_t>(r.load(std::memory_order_relaxed)) == bits) {
            r.store(v, std::memory_order_release);
            g_noted.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    g_ring[g_ringNext.fetch_add(1, std::memory_order_relaxed) % kTimes].store(v, std::memory_order_release);
    g_noted.fetch_add(1, std::memory_order_relaxed);
}

void CaptureHook(uint8_t* comp)
{
    if (g_mode.load(std::memory_order_relaxed)) Note(comp, _ReturnAddress());
    g.captureOrig(comp);
}

// ---- the render thread: one scene capture's rendering ----
// Publishes the times noted in the last 2 s; true if there is one
bool Publish()
{
    const uint64_t now = NowMs();
    bool any = false;
    for (int i = 0; i < kTimes; ++i) {
        const uint64_t v = g_ring[i].load(std::memory_order_acquire);
        const bool live = v && now - (v >> 32) < kLiveMs;
        g.data->times[i] = live ? static_cast<uint32_t>(v) : kNoTime;
        any |= live;
    }
    return any;
}

void DeferredHook(void* cmd, void* renderer, void* target, void* targetTexture, const void* eventName, const void* copyInfo,
                  bool mips, const void* mipsParams, bool clear, bool ortho)
{
    g_renders.fetch_add(1, std::memory_order_relaxed);
    const bool on = g_mode.load(std::memory_order_relaxed) && Publish();
    if (on) {
        g_bracketed.fetch_add(1, std::memory_order_relaxed);
        _InterlockedIncrement(reinterpret_cast<volatile long*>(&g.data->depth));
    }
    g.deferredOrig(cmd, renderer, target, targetTexture, eventName, copyInfo, mips, mipsParams, clear, ortho);
    if (on) _InterlockedDecrement(reinterpret_cast<volatile long*>(&g.data->depth));
}

// ---- the stub at UpdateComponentLastRenderTime's entry ----
void Rel32(uint8_t* at, const void* target)  // at = the 4 bytes of a rel32 whose instruction ends at at + 4
{
    const int32_t r = static_cast<int32_t>(static_cast<const uint8_t*>(target) - (at + 4));
    memcpy(at, &r, 4);
}
// The stub: if (depth && (time == t0 || .. t3)) { lock inc skipped; ret } else { first instruction; jmp fn + 7 }.
// Uses eax and the flags only (the game's function overwrites rax itself). Returns its size.
size_t BuildLrtStub(uint8_t* p, const uint8_t* fn, StubData* data)
{
    uint8_t* const s = p;
    // cmp dword [rip+depth],0 (83 3D d32 00: the displacement counts from the end of the imm8); jne check
    {
        const int32_t r = static_cast<int32_t>(reinterpret_cast<const volatile uint8_t*>(&data->depth) - (p + 7));
        p[0] = 0x83; p[1] = 0x3D; memcpy(p + 2, &r, 4); p[6] = 0x00;
    }
    p[7] = 0x75; uint8_t* const jneAt = p + 8; p += 9;
    uint8_t* const resume = p;
    memcpy(p, fn, kLrtFirst); p += kLrtFirst;                // mov rax,[rcx+188h]
    p[0] = 0xE9; Rel32(p + 1, fn + kLrtFirst); p += 5;       // jmp fn + 7
    *jneAt = static_cast<uint8_t>(p - (jneAt + 1));
    p[0] = 0x66; p[1] = 0x0F; p[2] = 0x7E; p[3] = 0xC8; p += 4;  // movd eax,xmm1
    uint8_t* jeAt[kTimes];
    for (int i = 0; i < kTimes; ++i) {
        p[0] = 0x3B; p[1] = 0x05; Rel32(p + 2, const_cast<const uint32_t*>(&data->times[i]));  // cmp eax,[rip+t]
        p[6] = 0x74; jeAt[i] = p + 7; p += 8;                                                   // je skip
    }
    p[0] = 0xEB; p[1] = static_cast<uint8_t>(resume - (p + 2)); p += 2;  // jmp resume
    for (uint8_t* j : jeAt) *j = static_cast<uint8_t>(p - (j + 1));
    p[0] = 0xF0; p[1] = 0x48; p[2] = 0xFF; p[3] = 0x05; Rel32(p + 4, const_cast<const uint64_t*>(&data->skipped)); p += 8;  // lock inc
    p[0] = 0xC3; p += 1;  // ret
    return static_cast<size_t>(p - s);
}

void AbsJmp(uint8_t* p, const void* target)
{
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [rip+0]; the 8-byte target follows
    memcpy(p, jmp, 6);
    memcpy(p + 6, &target, 8);
}

// A 5-byte jmp rel32 at fn to `to`: one aligned qword compare-exchange when the 5 bytes share one, else before the game's code
bool WriteJmp5(uint8_t* fn, const uint8_t* to, bool beforeGameCode)
{
    const int64_t rel = to - (fn + 5);
    if (rel != static_cast<int32_t>(rel)) return false;
    uint8_t jmp[5] = {0xE9, 0, 0, 0, 0};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(jmp + 1, &rel32, sizeof rel32);
    const uintptr_t at = reinterpret_cast<uintptr_t>(fn);
    if ((at & 7) + sizeof jmp <= 8) {
        DWORD old;
        auto* q = reinterpret_cast<volatile LONG64*>(at & ~uintptr_t{7});
        if (!CodeSiteProtect(const_cast<LONG64*>(q), 8, &old)) return false;
        const LONG64 was = *q;
        LONG64 now = was;
        memcpy(reinterpret_cast<uint8_t*>(&now) + (at & 7), jmp, sizeof jmp);
        const bool ok = InterlockedCompareExchange64(q, now, was) == was;
        VirtualProtect(const_cast<LONG64*>(q), 8, old, &old);
        FlushInstructionCache(GetCurrentProcess(), const_cast<LONG64*>(q), 8);
        if (ok) RecordOwnWrite(fn, sizeof jmp);
        return ok;
    }
    return beforeGameCode && WriteCode(fn, std::span<const uint8_t>(jmp, sizeof jmp));
}

bool Fail(const char* why)
{
    Log("[mapanim] MapCaptureAnimWakeFix not installed: %s", why);
    return false;
}

}  // namespace

const char* MapCaptureAnimFind(const GameModule& game, MapCaptureAnimSites* out)
{
    MapCaptureAnimSites r;
    auto one = [&](const char* pat) -> uint8_t* {
        const auto hits = FindAll(game.text, ParsePattern(pat));
        return hits.size() == 1 ? hits[0] : nullptr;
    };
    r.lrt = one(kLrtFn);
    if (!r.lrt) return "UpdateComponentLastRenderTime";
    uint32_t comp1, comp2, last, onScreen;
    memcpy(&comp1, r.lrt + 3, 4);
    memcpy(&last, r.lrt + 11, 4);
    memcpy(&comp2, r.lrt + 23, 4);
    memcpy(&onScreen, r.lrt + 31, 4);
    if (comp1 != comp2 || onScreen != last + 4 || last > 0x1000) return "UpdateComponentLastRenderTime's layout";
    uint8_t* const call = one(kCapRtCall);
    if (!call) return "the render thread's scene capture call";
    r.rtCall = call + kCapRtCallAt;
    r.deferred = RipTarget(r.rtCall, 1, 5);
    if (!game.text.Contains(r.deferred) || !MatchesAt(r.deferred, ParsePattern(kDeferredFn)))
        return "UpdateSceneCaptureContentDeferred_RenderThread";
    r.capture = one(kCaptureFn);
    if (!r.capture || memcmp(r.capture, kCapturePrologue, sizeof kCapturePrologue) != 0) return "CaptureScene";
    uint8_t* const wr = one(kCompRendered);
    if (!wr) return "UPrimitiveComponent::WasRecentlyRendered";
    uint32_t worldA, worldB, timeOff, lastOff;
    memcpy(&worldA, r.capture + kCaptureWorldAt, 4);
    memcpy(&worldB, wr + kCompWorldAt, 4);
    memcpy(&timeOff, wr + kCompTimeAt, 4);
    memcpy(&lastOff, wr + kCompLastAt, 4);
    if (worldA != worldB || lastOff != last || worldA > 0x1000 || timeOff > 0x2000 || timeOff % 8)
        return "the component / world layout (world pointer, TimeSeconds, LastRenderTime)";
    uint8_t* const cd = one(kTrigCapD);
    uint8_t* const cb = one(kTrigCapB);
    // the calls reach CaptureScene, or a stub of ours that jumps there (MapLocalCaptureLazy installs first)
    auto reaches = [&](uint8_t* call) {
        const uint8_t* const t = RipTarget(call, 1, 5);
        return t == r.capture || IsOwnCode(t);
    };
    if (!cd || !cb || cb < cd || cb - cd > 0x200 || !reaches(cd + kTrigCapCall) || !reaches(cb + kTrigCapCall))
        return "TriggerLocalMapMode's two CaptureScene calls";
    r.trigCall[0] = cd + kTrigCapCall;
    r.trigCall[1] = cb + kTrigCapCall;
    r.worldOff = worldA;
    r.timeOff = timeOff;
    r.lastOff = lastOff;
    *out = r;
    return nullptr;
}

bool InstallMapCaptureAnim(bool beforeGameCode)
{
    if (g.installed) return true;
    if (g.searched) return false;
    g.searched = true;
    if (!beforeGameCode) return Fail("start-up only (late load)");
    const GameModule& game = Game();
    MapCaptureAnimSites s;
    if (const char* miss = MapCaptureAnimFind(game, &s)) {
        Log("[mapanim] MapCaptureAnimWakeFix not installed: %s not found (byte pattern; another game version?)", miss);
        return false;
    }
    g.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    if (!g.fname) return Fail("FName look-up not found");
    g_freezeFound = FindFreezeSubsystem();
    if (!g_freezeFound) Log("[mapanim] the freeze subsystem was not found: only the map menu's own captures count (by call site)");
    // page 0: code (stub +0, CaptureScene trampoline +128, its hook jump +160, the deferred call's jump +192); page 1: data
    uint8_t* const region = AllocNearGame(8192);
    if (!region) return Fail("no free memory near the game's code");
    uint8_t* const code = region;
    g.data = reinterpret_cast<StubData*>(region + 4096);
    g.data->depth = 0;
    for (auto& t : g.data->times) t = kNoTime;
    const size_t n = BuildLrtStub(code, s.lrt, g.data);
    // the region is released on a failure before anything points at it; after the capture call was written it stays (8 KB)
    if (n > 120) {
        VirtualFree(region, 0, MEM_RELEASE);
        g.data = nullptr;
        return Fail("stub too long");
    }
    memcpy(code + 128, kCapturePrologue, sizeof kCapturePrologue);
    AbsJmp(code + 133, s.capture + sizeof kCapturePrologue);
    AbsJmp(code + 160, reinterpret_cast<const void*>(&CaptureHook));
    AbsJmp(code + 192, reinterpret_cast<const void*>(&DeferredHook));
    DWORD old;
    VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), code, 4096);
    g.s = s;
    g.trigRet[0] = s.trigCall[0] + 5;
    g.trigRet[1] = s.trigCall[1] + 5;
    g.captureOrig = reinterpret_cast<CaptureFn>(code + 128);
    g.deferredOrig = reinterpret_cast<DeferredFn>(s.deferred);
    // order: the render-thread wrapper and the stub first (they do nothing until CaptureScene notes a time)
    const int32_t back = static_cast<int32_t>(s.deferred - (s.rtCall + 5));
    const int32_t to = static_cast<int32_t>((code + 192) - (s.rtCall + 5));
    if ((code + 192) - (s.rtCall + 5) != to) {
        VirtualFree(region, 0, MEM_RELEASE);
        g.data = nullptr;
        return Fail("our code is out of reach of the capture call");
    }
    if (!WriteCode(s.rtCall + 1, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&to), 4))) {
        VirtualFree(region, 0, MEM_RELEASE);
        g.data = nullptr;
        return Fail("the capture call could not be written (another mod hooks it?)");
    }
    memcpy(g.lrtOrig, s.lrt, sizeof g.lrtOrig);
    if (!WriteJmp5(s.lrt, code, beforeGameCode)) {
        WriteCode(s.rtCall + 1, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&back), 4));
        return Fail("UpdateComponentLastRenderTime's entry could not be written (another mod hooks it?)");
    }
    if (!WriteJmp5(s.capture, code + 160, beforeGameCode)) {
        WriteCode(s.lrt, std::span<const uint8_t>(g.lrtOrig, sizeof g.lrtOrig));
        WriteCode(s.rtCall + 1, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&back), 4));
        return Fail("CaptureScene's entry could not be written (another mod hooks it?)");
    }
    g.installed = true;
    auto rel = [&](const uint8_t* p) { return static_cast<unsigned long long>(p - game.base); };
    Log("[mapanim] installed: UpdateComponentLastRenderTime exe+0x%llX (LastRenderTime +0x%X), capture render call exe+0x%llX -> "
        "exe+0x%llX, CaptureScene exe+0x%llX (world +0x%X, TimeSeconds +0x%X)",
        rel(s.lrt), s.lastOff, rel(s.rtCall), rel(s.deferred), rel(s.capture), s.worldOff, s.timeOff);
    return true;
}

void SetMapCaptureAnim(int on)
{
    if (!g.installed) return;
    on = on ? 1 : 0;
    if (g_mode.exchange(on) != on) Log("[mapanim] MapCaptureAnimWakeFix %d", on);
}

void LogMapCaptureAnimStats()
{
    if (!g.installed) return;
    const uint64_t noted = g_noted.load(), renders = g_renders.load(), skipped = g.data->skipped;
    const uint64_t sum = noted + renders + skipped;
    if (sum == g_logged) return;
    g_logged = sum;
    Log("[mapanim] stats: %llu local-map captures noted (%llu other captures, %llu of the components outside a menu), %llu capture "
        "renders (%llu with noted times), %llu render-time writes skipped",
        static_cast<unsigned long long>(noted), static_cast<unsigned long long>(g_other.load()),
        static_cast<unsigned long long>(g_outside.load()),
        static_cast<unsigned long long>(renders), static_cast<unsigned long long>(g_bracketed.load()),
        static_cast<unsigned long long>(skipped));
}

// ---- self-tests (nothing installed) ----
namespace {
uint8_t g_fakeComp[0x400];
uint8_t g_fakeWorld[0x800];
int g_fakeCaptures = 0, g_fakeRenders = 0;
uint64_t g_fakeSkippedAtRender = 0;
void FakeCapture(uint8_t*) { ++g_fakeCaptures; }
NameId* FakeFName(NameId* out, const wchar_t* name, int)
{
    out->number = 0;
    out->index = wcscmp(name, L"LocalMapSceneDepthCaptureComponent") == 0 ? 0x111
                 : wcscmp(name, L"LocalMapBaseColorCaptureComponent") == 0 ? 0x222
                 : wcscmp(name, L"LocalMapDepthCaptureComponent") == 0     ? 0x444
                                                                           : 0;
    return out;
}
LrtFn g_testLrt = nullptr;
float g_testTime = 0;
void FakeDeferred(void*, void*, void*, void*, const void*, const void*, bool, const void*, bool, bool)
{
    ++g_fakeRenders;
    // inside the render: one write at the capture's time, one at another time
    alignas(16) static uint8_t comp[0x400];
    alignas(16) static float owner;
    alignas(16) static uint8_t info[0x200];
    *reinterpret_cast<uint8_t**>(info + 0x188) = comp;
    *reinterpret_cast<float**>(info + 0x18) = &owner;
    if (g_testLrt) {
        g_testLrt(info, g_testTime, true);
        g_testLrt(info, g_testTime + 1.0f, true);
    }
    g_fakeSkippedAtRender = g.data ? g.data->skipped : 0;
}
}  // namespace

// The stub on executable memory in front of a copy of the game function's bytes; 0 = pass
int MapCaptureAnimTestStub()
{
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!mem) return 1;
    // the game's function (build 19115871 bytes) at +256
    static const uint8_t fnBytes[] = {0x48, 0x8B, 0x81, 0x88, 0x01, 0x00, 0x00, 0xF3, 0x0F, 0x11, 0x88, 0x84, 0x03, 0x00, 0x00,
                                      0x45, 0x84, 0xC0, 0x74, 0x0F, 0x48, 0x8B, 0x81, 0x88, 0x01, 0x00, 0x00, 0xF3, 0x0F, 0x11,
                                      0x88, 0x88, 0x03, 0x00, 0x00, 0x48, 0x8B, 0x41, 0x18, 0x48, 0x85, 0xC0, 0x74, 0x04, 0xF3,
                                      0x0F, 0x11, 0x08, 0xC3};
    uint8_t* const fn = mem + 256;
    memcpy(fn, fnBytes, sizeof fnBytes);
    StubData* const data = reinterpret_cast<StubData*>(mem + 4096);
    data->depth = 0;
    data->skipped = 0;
    for (auto& t : data->times) t = kNoTime;
    const size_t n = BuildLrtStub(mem, fn, data);
    const int32_t rel = static_cast<int32_t>(mem - (fn + 5));
    fn[0] = 0xE9;
    memcpy(fn + 1, &rel, 4);
    DWORD old;
    VirtualProtect(mem, 4096, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), mem, 4096);
    const LrtFn call = reinterpret_cast<LrtFn>(fn);
    alignas(16) uint8_t comp[0x400] = {};
    alignas(16) float owner = 0;
    alignas(16) uint8_t info[0x200] = {};
    *reinterpret_cast<uint8_t**>(info + 0x188) = comp;
    *reinterpret_cast<float**>(info + 0x18) = &owner;
    auto lastRender = [&] { float f; memcpy(&f, comp + 0x384, 4); return f; };
    auto onScreen = [&] { float f; memcpy(&f, comp + 0x388, 4); return f; };
    int fails = 0, step = 0;
    auto check = [&](bool ok) { if (!ok) fails |= 1 << step; ++step; };
    check(n <= 120);
    call(info, 5.0f, true);  // 1: depth 0: the game's code (all three writes)
    check(lastRender() == 5.0f && onScreen() == 5.0f && owner == 5.0f && data->skipped == 0);
    call(info, 6.0f, false);  // 2: ... not on screen: +0x388 kept
    check(lastRender() == 6.0f && onScreen() == 5.0f && owner == 6.0f);
    float t7 = 7.0f;
    memcpy(const_cast<uint32_t*>(&data->times[2]), &t7, 4);
    call(info, 7.0f, true);  // 3: a published time, depth 0: written
    check(lastRender() == 7.0f && owner == 7.0f && data->skipped == 0);
    data->depth = 1;
    call(info, 8.0f, true);  // 4: depth 1, another time: written
    check(lastRender() == 8.0f && owner == 8.0f && data->skipped == 0);
    call(info, 7.0f, true);  // 5: depth 1, a published time: nothing written, counted
    check(lastRender() == 8.0f && onScreen() == 8.0f && owner == 8.0f && data->skipped == 1);
    *reinterpret_cast<float**>(info + 0x18) = nullptr;  // 6: no owner actor
    call(info, 9.0f, true);
    check(lastRender() == 9.0f);
    data->depth = 0;
    VirtualFree(mem, 0, MEM_RELEASE);
    return fails;
}

// CaptureScene's note and the render wrapper with fakes, the stub as above; 0 = pass
int MapCaptureAnimTestLogic()
{
    if (g.installed) return 0x80000000;  // never on a live install
    uint8_t* const mem = static_cast<uint8_t*>(VirtualAlloc(nullptr, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!mem) return 1;
    static const uint8_t fnBytes[] = {0x48, 0x8B, 0x81, 0x88, 0x01, 0x00, 0x00, 0xF3, 0x0F, 0x11, 0x88, 0x84, 0x03, 0x00, 0x00,
                                      0x45, 0x84, 0xC0, 0x74, 0x0F, 0x48, 0x8B, 0x81, 0x88, 0x01, 0x00, 0x00, 0xF3, 0x0F, 0x11,
                                      0x88, 0x88, 0x03, 0x00, 0x00, 0x48, 0x8B, 0x41, 0x18, 0x48, 0x85, 0xC0, 0x74, 0x04, 0xF3,
                                      0x0F, 0x11, 0x08, 0xC3};
    uint8_t* const fn = mem + 256;
    memcpy(fn, fnBytes, sizeof fnBytes);
    g.data = reinterpret_cast<StubData*>(mem + 4096);
    g.data->depth = 0;
    g.data->skipped = 0;
    for (auto& t : g.data->times) t = kNoTime;
    BuildLrtStub(mem, fn, g.data);
    const int32_t rel = static_cast<int32_t>(mem - (fn + 5));
    fn[0] = 0xE9;
    memcpy(fn + 1, &rel, 4);
    DWORD old;
    VirtualProtect(mem, 4096, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), mem, 4096);
    g_testing = true;
    g_testMs = 100000;
    g_testLrt = reinterpret_cast<LrtFn>(fn);
    g.captureOrig = &FakeCapture;
    g.deferredOrig = &FakeDeferred;
    g.fname = &FakeFName;
    memset(g.names, 0, sizeof g.names);
    g.nameTriedMs = 0;
    g.s.worldOff = 0xB0;
    g.s.timeOff = 0x6C0;
    for (auto& r : g_ring) r = 0;
    g_ringNext = 0;
    g_noted = g_renders = g_bracketed = g_other = 0;
    g_fakeCaptures = g_fakeRenders = 0;
    memset(g_fakeComp, 0, sizeof g_fakeComp);
    memset(g_fakeWorld, 0, sizeof g_fakeWorld);
    *reinterpret_cast<uint8_t**>(g_fakeComp + 0xB0) = g_fakeWorld;
    *reinterpret_cast<double*>(g_fakeWorld + 0x6C0) = 1234.5678;
    g_testTime = static_cast<float>(1234.5678);
    int fails = 0, step = 0;
    auto check = [&](bool ok) { if (!ok) fails |= 1 << step; ++step; };
    auto name = [&](uint32_t index, uint32_t number) {
        NameId nm{index, number};
        memcpy(g_fakeComp + 0x18, &nm, sizeof nm);
    };
    // 1: off: CaptureScene passes, nothing noted; the render passes and both writes happen
    g_mode = 0;
    name(0x111, 0);
    CaptureHook(g_fakeComp);
    DeferredHook(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false, nullptr, false, false);
    check(g_fakeCaptures == 1 && g_noted == 0 && g_fakeRenders == 1 && g_bracketed == 0 && g.data->skipped == 0);
    // 2: on, another component: passes, not noted; the render is not bracketed
    g_mode = 1;
    name(0x333, 0);
    CaptureHook(g_fakeComp);
    DeferredHook(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false, nullptr, false, false);
    check(g_fakeCaptures == 2 && g_noted == 0 && g_other == 1 && g_bracketed == 0 && g.data->skipped == 0);
    // 3: on, the depth component: noted; its render skips the write at its time only
    name(0x111, 0);
    CaptureHook(g_fakeComp);
    DeferredHook(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false, nullptr, false, false);
    check(g_fakeCaptures == 3 && g_noted == 1 && g_bracketed == 1 && g_fakeSkippedAtRender == 1 && g.data->depth == 0);
    // 4: the base-colour component in the same frame: the same time, refreshed, one ring slot
    name(0x222, 0);
    CaptureHook(g_fakeComp);
    int used = 0;
    for (auto& r : g_ring) used += r.load() != 0;
    check(g_noted == 2 && used == 1);
    // 5: name number != 0 (another instance's name): not noted
    name(0x111, 3);
    CaptureHook(g_fakeComp);
    check(g_noted == 2 && g_other == 2);
    // 6: 2 s later: the time is not published any more; the render is not bracketed
    g_testMs += kLiveMs;
    const uint64_t skippedBefore = g.data->skipped;
    DeferredHook(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false, nullptr, false, false);
    check(g_bracketed == 1 && g.data->skipped == skippedBefore);
    // 7: a live switch to 0 between the note and the render: not bracketed
    name(0x111, 0);
    CaptureHook(g_fakeComp);
    g_mode = 0;
    DeferredHook(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false, nullptr, false, false);
    check(g_bracketed == 1 && g.data->skipped == skippedBefore);
    // 8: names not found yet: nothing noted, retried after 1 s
    g_mode = 1;
    g.fname = nullptr;
    memset(g.names, 0, sizeof g.names);
    for (auto& r : g_ring) r = 0;
    CaptureHook(g_fakeComp);
    check(g_noted == 3 && g_fakeCaptures == 7);
    // 9: no world: not noted
    g.fname = &FakeFName;
    g.nameTriedMs = 0;
    *reinterpret_cast<uint8_t**>(g_fakeComp + 0xB0) = nullptr;
    const uint64_t notedBefore = g_noted;
    CaptureHook(g_fakeComp);
    check(g_noted == notedBefore && g_fakeCaptures == 8);
    // 10: five distinct times: the ring keeps the last four
    *reinterpret_cast<uint8_t**>(g_fakeComp + 0xB0) = g_fakeWorld;
    for (int i = 0; i < 5; ++i) {
        *reinterpret_cast<double*>(g_fakeWorld + 0x6C0) = 2000.0 + i;
        CaptureHook(g_fakeComp);
    }
    bool first = false, last = false;
    for (auto& r : g_ring) {
        float f;
        const uint32_t b = static_cast<uint32_t>(r.load());
        memcpy(&f, &b, 4);
        first |= f == 2000.0f;
        last |= f == 2004.0f;
    }
    check(!first && last);
    // 11: another name, but called from Trigger's call site (the return address): noted
    static uint8_t fakeCode[16];
    g.trigRet[1] = fakeCode + 5;
    name(0x999, 0);
    const uint64_t n11 = g_noted;
    Note(g_fakeComp, fakeCode + 5);
    Note(g_fakeComp, fakeCode + 6);
    check(g_noted == n11 + 1);
    // 12: the exe's own subobject name: noted
    name(0x444, 0);
    Note(g_fakeComp, nullptr);
    check(g_noted == n11 + 2);
    // 13: no menu freeze (a minimap mod during play): a named component is not noted (counted), Trigger's call still is
    g_testFreeze = 0;
    g_outside = 0;
    name(0x111, 0);
    Note(g_fakeComp, nullptr);
    Note(g_fakeComp, fakeCode + 5);
    check(g_noted == n11 + 3 && g_outside == 1);
    g_testFreeze = 1;
    g_outside = 0;
    g.trigRet[0] = g.trigRet[1] = nullptr;
    g_mode = 0;
    g_testing = false;
    g_testLrt = nullptr;
    g.captureOrig = nullptr;
    g.deferredOrig = nullptr;
    g.fname = nullptr;
    memset(g.names, 0, sizeof g.names);
    g.nameTriedMs = 0;
    g.data = nullptr;
    for (auto& r : g_ring) r = 0;
    g_ringNext = 0;
    g_noted = g_renders = g_bracketed = g_other = 0;
    VirtualFree(mem, 0, MEM_RELEASE);
    return fails;
}

}  // namespace opf
