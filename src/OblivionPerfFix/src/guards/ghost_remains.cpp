// GhostRemainsFix: a dead ghost's ectoplasm puddle drawn about a metre beside its remains (game bug).
//
// What happens (hidden game, build 19115871, the same without the mod). When a ghost (BP_Generic_Ghost_C) dies, its
// blueprint starts the Niagara effect NS_Ghost_DeadBody_01 on a new component attached to the actor (the engine's
// UNiagaraFunctionLibrary::SpawnSystemAttached): a mist that rises from the remains and a flat puddle on the ground.
// The body is then pushed back by the hit and drops to the ground (ghosts float about 90 units up) and comes to rest
// within about a second. The mist and the "Search" prompt are at the place of rest. The puddle is drawn once and stays
// where the effect put it during the fall: with a kill by an arrow about one puddle width (around 100 units) beside
// the remains, so the player aims at the puddle and gets no prompt. The game draws it at the right place the next time
// a menu hides the world (every inventory visit), and not before.
// Measured: 3 of 3 arrow kills in the stock game and 8 of 8 with the mod show the puddle beside the remains until the
// inventory was opened and closed; a kill by the console (no hit, no push) leaves it within about 30 units.
//
// The fix. The engine's own UNiagaraComponent::ReinitializeSystem (a BlueprintCallable function: the effect is started
// again from nothing, at the component's place of that moment) is called once on that component when it has come to
// rest somewhere else than where it was made. Tried in the game on four arrow kills, one remedy each:
// ReinitializeSystem leaves one puddle, under the mist; ResetSystem and Deactivate + Activate(reset) leave the old
// puddle and add a second one; hiding and showing the component within one frame changes nothing.
//  - The component is learned where it is made: Func of the native UFunction NiagaraFunctionLibrary.SpawnSystemAttached
//    (its exec thunk, which blueprint calls reach through UFunction::Func) is set to ours, which runs the thunk and then
//    looks at the component it returned; only one whose Asset is named NS_Ghost_DeadBody_01 is noted. (The ghost
//    blueprint's own events OnDeathVFX and Dead are called from script and never pass through their Func: tried.)
//    The UFunction is found by name in slices of the object array, on the game thread, once after start-up.
//  - Per noted component, on NpcCreationPacing's frame hook: its place (USceneComponent::K2_GetComponentLocation
//    through ProcessEvent) is read at the first frame after it was made and then every 16th frame. Once it is 2.5 s
//    old and the place has not changed by more than 1 unit for 1 s: if it is more than 5 units from the first place,
//    ReinitializeSystem is called (ProcessEvent), once. A component that did not move (remains met again after a load)
//    is left alone. Given up after 30 s, when the component is gone, or when anything has another shape.
// Everything is found by its reflected name (the classes, the property, the UFunctions; UObject::ProcessEvent and the
// FName constructor by their patterns). A name, property or function not found, or with another shape: one log line,
// nothing done. No game code is patched. Live switch: off = the game's behaviour (the thunk is still run through ours).
#include "common.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <windows.h>

namespace opf {
namespace {

// UE 5.3 layouts (as PersuasionSubtitleFix and WeaponCameraStateFix use them): UObjectBase InternalIndex +0x0C,
// ClassPrivate +0x10, NamePrivate +0x18, OuterPrivate +0x20; UStruct SuperStruct +0x40, Children +0x48,
// ChildProperties +0x50; UField Next +0x28; FField ClassPrivate +0x08 (FFieldClass: Name +0x00), Next +0x18, NamePrivate
// +0x20; FProperty ElementSize +0x34, Offset_Internal +0x44; UFunction FunctionFlags +0xB0, NumParms +0xB4, ParmsSize
// +0xB6, Func +0xD8; FFrame Node +0x10; GUObjectArray chunks +0x10, NumElements +0x24, FUObjectItem 24 bytes
// {Object, Flags, ClusterRootIndex, SerialNumber}.
constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kStructChildren = 0x48, kStructProps = 0x50, kFieldNextObj = 0x28;
constexpr size_t kFieldClass = 0x08, kFieldNext = 0x18, kFieldName = 0x20, kPropElementSize = 0x34, kPropOffset = 0x44;
constexpr size_t kFnFlags = 0xB0, kFnNumParms = 0xB4, kFnParmsSize = 0xB6, kFnFunc = 0xD8;
constexpr size_t kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kItemSerial = 16;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // EInternalObjectFlags Garbage, Unreachable, PendingKill
constexpr uint32_t kFuncNative = 0x400;
constexpr int32_t kMaxObjects = 8 * 1024 * 1024;
constexpr int kMaxDepth = 24;               // class chain followed

constexpr uint64_t kMinAgeMs = 2500;        // the body's fall and its ragdoll start (1.5 s after the death) are over
constexpr uint64_t kStillMs = 1000;         // the place unchanged for this long = at rest
constexpr uint64_t kGiveUpMs = 30000;
constexpr double kStillUnits = 1.0, kMovedUnits = 5.0;
constexpr uint32_t kCheckEveryFrames = 16;
constexpr int kMaxPending = 8;

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using NativeFn = void (*)(void* context, uint8_t* stack, void* result);
using PeFn = void (*)(void* obj, void* fn, void* parms);

// names: the first two exist from start-up (the walk needs them); the rest once the ghost's effect is loaded
enum { kNSpawn, kNLibrary, kNNiagara, kNAssetProp, kNObjProp, kNReinit, kNGetLoc, kNAsset, kNCount };
constexpr int kWalkNames = 2;
constexpr const wchar_t* kNames[kNCount] = {L"SpawnSystemAttached", L"NiagaraFunctionLibrary", L"NiagaraComponent",
                                            L"Asset",               L"ObjectProperty",         L"ReinitializeSystem",
                                            L"K2_GetComponentLocation", L"NS_Ghost_DeadBody_01"};

bool g_installed = false;
std::atomic<bool> g_enabled{true};
FNameFn g_fname = nullptr;
PeFn g_pe = nullptr;
uint8_t* g_objArray = nullptr;
Section g_text{};
NameId g_n[kNCount]{};
uint64_t* g_testClock = nullptr;

// SpawnSystemAttached's UFunction (set once: a native function of an engine module is never unloaded)
uint8_t* g_func = nullptr;
std::atomic<NativeFn> g_original{nullptr};  // its Func before: the exec thunk
std::atomic<DWORD> g_gameThread{0};         // the frame hook's thread: only calls made on it are looked at
bool g_walkNamesReady = false;
std::atomic<bool> g_lateNamesReady{false};
int32_t g_assetOffset = -1;       // UNiagaraComponent::Asset
uint8_t* g_getLoc = nullptr;      // USceneComponent::K2_GetComponentLocation (found on the first component's class chain)
uint8_t* g_reinit = nullptr;      // UNiagaraComponent::ReinitializeSystem
uint32_t g_fails = 0;
bool g_broken = false;            // a call faulted: nothing more is done this session

// The walk that finds it (as PersuasionSubtitleFix's)
constexpr int32_t kSliceDefault = 8192;
constexpr int32_t kRegrow = 2048;          // objects added since the last walk that found nothing ...
constexpr uint64_t kRewalkMs = 10000;      // ... and this long after it, before another one;
constexpr uint64_t kRewalkAnywayMs = 120000;  // or this long after it whatever the array's size (indices are reused)
constexpr uint32_t kNameTryEvery = 64;     // frames between tries while the function is not set, or names are missing
constexpr int kMaxCandidates = 4;
int32_t g_slice = kSliceDefault;
bool g_walking = false;
int32_t g_cursor = 0, g_walkNum = 0, g_lastWalkNum = 0;
uint32_t g_walks = 0, g_frameCount = 0;
uint64_t g_lastWalkMs = 0;
struct Candidate {
    uint8_t* obj;
    int32_t index, serial;
};
Candidate g_cand[kMaxCandidates]{};
int g_candN = 0;

struct Pending {
    uint8_t* comp = nullptr;
    int32_t index = -1, serial = 0;
    uint64_t t0 = 0, stillSince = 0;
    bool haveFirst = false;
    double first[3]{}, last[3]{};
};
Pending g_pending[kMaxPending]{};
uint32_t g_pendingFrame = 0;

std::atomic<uint64_t> g_spawns{0}, g_deaths{0}, g_redrawn{0}, g_unmoved{0}, g_gaveUp{0};
uint64_t g_loggedDeaths = 0, g_loggedRedrawn = 0;

// Func of NiagaraFunctionLibrary.SpawnSystemAttached: the thunk runs as before, then the component it returned is looked at
void SpawnAttached(void* context, uint8_t* stack, void* result);

bool Fail(const char* why)
{
    Log("[ghostfx] %s: GhostRemainsFix not installed", why);
    return false;
}

uint64_t NowMs() { return g_testClock ? *g_testClock : GetTickCount64(); }

template <class T> bool Rd(const void* p, T* v)
{
    if (!p) return false;
    __try {
        memcpy(v, p, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
uint8_t* Ptr(const uint8_t* p, size_t off)
{
    uint8_t* v = nullptr;
    return p && Rd(p + off, &v) ? v : nullptr;
}
NameId NameOf(const uint8_t* obj)
{
    NameId n;
    if (obj) Rd(obj + kObjName, &n);
    return n;
}

void LogFail(const char* fmt, int a = 0, const void* b = nullptr, const void* c = nullptr)
{
    if (++g_fails > 3) return;
    Log(fmt, a, b, c);
}

bool MakeNames(int from, int to)
{
    if (!g_fname) return false;
    for (int i = from; i < to; ++i) {
        if (!g_n[i].valid()) g_fname(&g_n[i], kNames[i], 0);  // FNAME_Find: 0 while nothing with that name is loaded
        if (!g_n[i].valid()) return false;
    }
    return true;
}

bool ItemOf(int32_t index, uint8_t** obj, int32_t* flags, int32_t* serial)
{
    int32_t num = 0;
    uint8_t* const* chunks = nullptr;
    if (!g_objArray || index < 0 || !Rd(g_objArray + kArrayNum, &num) || !Rd(g_objArray + kArrayChunks, &chunks) ||
        index >= num || !chunks)
        return false;
    uint8_t* chunk = nullptr;
    if (!Rd(chunks + (index >> 16), &chunk) || !chunk) return false;
    const uint8_t* item = chunk + kItemSize * (index & 0xFFFF);
    return Rd(item, obj) && Rd(item + kItemFlags, flags) && Rd(item + kItemSerial, serial);
}

// A live object: its own index leads back to it in the object array, not being destroyed; its serial number on request
bool LiveObject(const uint8_t* obj, int32_t* indexOut = nullptr, int32_t* serialOut = nullptr)
{
    int32_t index = -1, flags = 0, serial = 0;
    uint8_t* o = nullptr;
    if (!obj || !Rd(obj + kObjIndex, &index) || !ItemOf(index, &o, &flags, &serial) || o != obj || (flags & kItemDead))
        return false;
    if (indexOut) *indexOut = index;
    if (serialOut) *serialOut = serial;
    return true;
}

// A UFunction named `name` in the class chain of `cls`, or null
uint8_t* FindFunction(const uint8_t* cls, const NameId& name)
{
    for (int depth = 0; cls && depth < kMaxDepth; ++depth, cls = Ptr(cls, kStructSuper)) {
        int guard = 0;
        for (uint8_t* f = Ptr(cls, kStructChildren); f && guard < 4096; f = Ptr(f, kFieldNextObj), ++guard)
            if (NameOf(f) == name) return f;
    }
    return nullptr;
}

// A class named `name` in the class chain of the object's class
bool IsA(const uint8_t* obj, const NameId& name)
{
    const uint8_t* cls = Ptr(obj, kObjClass);
    for (int depth = 0; cls && depth < kMaxDepth; ++depth, cls = Ptr(cls, kStructSuper))
        if (NameOf(cls) == name) return true;
    return false;
}

// A native function with these parameter counts
bool NativeShape(const uint8_t* fn, uint8_t numParms, uint16_t parmsSize)
{
    uint32_t flags = 0;
    uint8_t parms = 0xFF;
    uint16_t size = 0xFFFF;
    return fn && Rd(fn + kFnFlags, &flags) && Rd(fn + kFnNumParms, &parms) && Rd(fn + kFnParmsSize, &size) &&
           (flags & kFuncNative) && parms == numParms && size == parmsSize;
}

// The object property `name` of the class itself (the blueprint's own variable): its offset, or -1
int32_t ObjectPropertyOffset(const uint8_t* cls, const NameId& name)
{
    int guard = 0;
    for (const uint8_t* p = Ptr(cls, kStructProps); p && guard < 4096; p = Ptr(p, kFieldNext), ++guard) {
        NameId n;
        if (!Rd(p + kFieldName, &n) || !(n == name)) continue;
        NameId fieldClass;
        int32_t es = 0, off = -1;
        const uint8_t* const fc = Ptr(p, kFieldClass);
        if (!fc || !Rd(fc, &fieldClass) || !(fieldClass == g_n[kNObjProp]) || !Rd(p + kPropElementSize, &es) || es != 8 ||
            !Rd(p + kPropOffset, &off) || off <= 0 || off >= 0x4000)
            return -1;
        return off;
    }
    return -1;
}

bool CallPe(uint8_t* obj, uint8_t* fn, void* parms)
{
    __try {
        g_pe(obj, fn, parms);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void Broken(const char* what)
{
    g_broken = true;
    for (auto& p : g_pending) p = Pending{};
    Log("[ghostfx] %s faulted: GhostRemainsFix does nothing more this session", what);
}

// The component's place through the engine's own getter; false = not available (the entry is dropped)
bool Place(uint8_t* comp, double out[3])
{
    if (!g_getLoc) {
        uint8_t* const fn = FindFunction(Ptr(comp, kObjClass), g_n[kNGetLoc]);
        if (!NativeShape(fn, 1, 24)) {
            LogFail("[ghostfx] K2_GetComponentLocation not found or of another shape (%d, %p): nothing done", fn ? 1 : 0, fn);
            return false;
        }
        g_getLoc = fn;
    }
    double v[3] = {0, 0, 0};
    if (!CallPe(comp, g_getLoc, v)) {
        Broken("the component's place");
        return false;
    }
    if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) return false;
    out[0] = v[0];
    out[1] = v[1];
    out[2] = v[2];
    return true;
}

double Dist(const double a[3], const double b[3])
{
    const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}

// The remains rest somewhere else than where the effect was made: the effect is started again there (once)
void Redraw(uint8_t* comp)
{
    if (!g_reinit) {
        uint8_t* const fn = FindFunction(Ptr(comp, kObjClass), g_n[kNReinit]);
        if (!NativeShape(fn, 0, 0)) {
            LogFail("[ghostfx] ReinitializeSystem not found or of another shape (%d, %p): nothing done", fn ? 1 : 0, fn);
            return;
        }
        g_reinit = fn;
    }
    if (!CallPe(comp, g_reinit, nullptr)) {
        Broken("ReinitializeSystem");
        return;
    }
    g_redrawn.fetch_add(1, std::memory_order_relaxed);
}

// Is this the ghost's remains effect? A live Niagara component whose Asset is named NS_Ghost_DeadBody_01
bool IsGhostRemains(const uint8_t* comp)
{
    if (!LiveObject(comp)) return false;
    if (g_assetOffset < 0) {
        const uint8_t* cls = Ptr(comp, kObjClass);
        for (int depth = 0; cls && depth < kMaxDepth && !(NameOf(cls) == g_n[kNNiagara]); ++depth) cls = Ptr(cls, kStructSuper);
        const int32_t off = cls && NameOf(cls) == g_n[kNNiagara] ? ObjectPropertyOffset(cls, g_n[kNAssetProp]) : -1;
        if (off < 0) {
            LogFail("[ghostfx] the spawned component is not a Niagara component with an Asset (%d, %p): nothing done", off, comp);
            return false;
        }
        g_assetOffset = off;
    } else if (!IsA(comp, g_n[kNNiagara])) return false;
    const uint8_t* const asset = Ptr(comp, static_cast<size_t>(g_assetOffset));
    return asset && NameOf(asset) == g_n[kNAsset];
}

void Note(uint8_t* comp)
{
    int32_t index = -1, serial = 0;
    if (!LiveObject(comp, &index, &serial)) return;
    Pending* slot = nullptr;
    for (auto& p : g_pending)
        if (!p.comp && !slot) slot = &p;
    if (!slot) {
        slot = &g_pending[0];  // full (more than 8 ghosts dying within seconds): the oldest gives way
        for (auto& p : g_pending)
            if (p.t0 < slot->t0) slot = &p;
    }
    *slot = Pending{};
    slot->comp = comp;
    slot->index = index;
    slot->serial = serial;
    slot->t0 = NowMs();
    g_deaths.fetch_add(1, std::memory_order_relaxed);
}

void PendingStep(bool everyEntry)
{
    const uint64_t now = NowMs();
    for (auto& p : g_pending) {
        if (!p.comp) continue;
        if (p.haveFirst && !everyEntry) continue;
        uint8_t* o = nullptr;
        int32_t flags = 0, serial = 0;
        if (!ItemOf(p.index, &o, &flags, &serial) || o != p.comp || serial != p.serial || (flags & kItemDead)) {
            p = Pending{};
            continue;
        }
        double at[3];
        if (!Place(p.comp, at)) {
            if (!g_broken) p = Pending{};
            if (g_broken) return;
            continue;
        }
        if (!p.haveFirst) {
            p.haveFirst = true;
            memcpy(p.first, at, sizeof at);
            memcpy(p.last, at, sizeof at);
            p.stillSince = now;
            continue;
        }
        if (Dist(at, p.last) > kStillUnits) {
            memcpy(p.last, at, sizeof at);
            p.stillSince = now;
        }
        if (now - p.t0 >= kMinAgeMs && now - p.stillSince >= kStillMs) {
            if (Dist(at, p.first) > kMovedUnits) Redraw(p.comp);
            else g_unmoved.fetch_add(1, std::memory_order_relaxed);
            p = Pending{};
            if (g_broken) return;
        } else if (now - p.t0 >= kGiveUpMs) {
            g_gaveUp.fetch_add(1, std::memory_order_relaxed);
            p = Pending{};
        }
    }
}

void SpawnAttached(void* context, uint8_t* stack, void* result)
{
    const NativeFn original = g_original.load(std::memory_order_relaxed);
    original(context, stack, result);
    if (!result || g_broken || !g_enabled.load(std::memory_order_relaxed) || !g_lateNamesReady.load(std::memory_order_relaxed) ||
        GetCurrentThreadId() != g_gameThread.load(std::memory_order_relaxed))
        return;
    g_spawns.fetch_add(1, std::memory_order_relaxed);
    uint8_t* comp = nullptr;
    if (Rd(result, &comp) && comp && IsGhostRemains(comp)) Note(comp);
}

// One slice of the walk: objects named "SpawnSystemAttached" whose outer is named "NiagaraFunctionLibrary".
// false = a read faulted (the walk is given up).
bool ScanSlice(int32_t from, int32_t to)
{
    const NameId want = g_n[kNSpawn], outerWant = g_n[kNLibrary];
    __try {
        uint8_t* const* const chunks = *reinterpret_cast<uint8_t* const* const*>(g_objArray + kArrayChunks);
        const uint8_t* chunk = nullptr;
        int32_t chunkIndex = -1;
        for (int32_t i = from; i < to; ++i) {
            if ((i >> 16) != chunkIndex) {
                chunkIndex = i >> 16;
                chunk = chunks[chunkIndex];
            }
            if (!chunk) continue;
            const uint8_t* const item = chunk + kItemSize * (i & 0xFFFF);
            const uint8_t* const o = *reinterpret_cast<uint8_t* const*>(item);
            if (!o) continue;
            const NameId n = *reinterpret_cast<const NameId*>(o + kObjName);
            if (!(n == want)) continue;
            const uint8_t* const outer = *reinterpret_cast<uint8_t* const*>(o + kObjOuter);
            if (!outer || !(*reinterpret_cast<const NameId*>(outer + kObjName) == outerWant)) continue;
            if (*reinterpret_cast<const int32_t*>(item + kItemFlags) & kItemDead) continue;
            if (g_candN < kMaxCandidates)
                g_cand[g_candN] = {const_cast<uint8_t*>(o), i, *reinterpret_cast<const int32_t*>(item + kItemSerial)};
            ++g_candN;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The walk is done: exactly one candidate of the right shape -> its Func is set (game thread)
bool FinishWalk()
{
    if (g_candN != 1) {
        LogFail("[ghostfx] %d objects \"SpawnSystemAttached\" in NiagaraFunctionLibrary (expected 1): nothing done", g_candN);
        return false;
    }
    uint8_t* const found = g_cand[0].obj;
    uint8_t* const func = Ptr(found, kFnFunc);
    uint32_t flags = 0;
    Rd(found + kFnFlags, &flags);
    const uint8_t* const mine = reinterpret_cast<uint8_t*>(&SpawnAttached);
    // a native function whose Func is its exec thunk in the game's code (not already replaced by somebody else)
    if (!(flags & kFuncNative) || !func || func == mine || !g_text.Contains(func)) {
        LogFail("[ghostfx] SpawnSystemAttached has another shape (flags 0x%X, Func %p): nothing done", static_cast<int>(flags), func);
        return false;
    }
    g_original = reinterpret_cast<NativeFn>(func);
    void* expected = func;
    void* const prev = InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(found + kFnFunc),
                                                         const_cast<uint8_t*>(mine), expected);
    if (prev != expected) {
        LogFail("[ghostfx] SpawnSystemAttached's Func changed while it was set: not set");
        return false;
    }
    g_func = found;
    Log("[ghostfx] NiagaraFunctionLibrary.SpawnSystemAttached (object %d) runs through the fix (its exec thunk exe+0x%llX; "
        "walk %u over %d objects)",
        g_cand[0].index, static_cast<unsigned long long>(func - Game().base), g_walks, g_walkNum);
    return true;
}

void WalkStep()
{
    if (g_func) return;  // set once
    if (!g_walking) {
        if ((g_frameCount++ % kNameTryEvery) != 0) return;
        if (!g_walkNamesReady && !(g_walkNamesReady = MakeNames(0, kWalkNames))) return;
        int32_t num = 0;
        if (!Rd(g_objArray + kArrayNum, &num) || num <= 0 || num > kMaxObjects) return;
        if (g_walks) {  // the last walk found nothing usable: again only after the array changed, or after two minutes
            const uint64_t since = NowMs() - g_lastWalkMs;
            const bool changed = num - g_lastWalkNum >= kRegrow || num < g_lastWalkNum;
            if (!(changed && since >= kRewalkMs) && since < kRewalkAnywayMs) return;
        }
        g_walking = true;
        g_cursor = 0;
        g_walkNum = num;
        g_candN = 0;
        ++g_walks;
    }
    const int32_t to = g_cursor + g_slice < g_walkNum ? g_cursor + g_slice : g_walkNum;
    const bool ok = ScanSlice(g_cursor, to);
    g_cursor = to;
    if (!ok) {
        g_walking = false;
        g_lastWalkNum = g_walkNum;
        g_lastWalkMs = NowMs();
        LogFail("[ghostfx] a read failed during the object walk (at %d): nothing done", to);
        return;
    }
    if (g_cursor < g_walkNum) return;
    g_walking = false;
    g_lastWalkNum = g_walkNum;
    g_lastWalkMs = NowMs();
    FinishWalk();
}

}  // namespace

bool ApplyGhostRemainsFix(bool frameHook)
{
    const GameModule& game = Game();
    if (g_installed) {
        Log("[ghostfx] already installed");
        return true;
    }
    if (!frameHook) return Fail("NpcCreationPacing's frame hook is not installed");
    uint8_t* const fname = FindFNameCtor();
    uint8_t* const array = FindObjectArrayFromDtor();
    uint8_t* const pe = FindProcessEvent();
    if (!fname || !array || !pe)
        return Fail(!fname ? "FName's constructor not found" : !array ? "GUObjectArray not found" : "UObject::ProcessEvent not found");
    g_fname = reinterpret_cast<FNameFn>(fname);
    g_objArray = array;
    g_pe = reinterpret_cast<PeFn>(pe);
    g_text = game.text;
    g_installed = true;
    Log("[ghostfx] installed: a dead ghost's remains effect is started again once where the body came to rest "
        "(ProcessEvent exe+0x%llX; the engine's SpawnSystemAttached is looked for in slices of the object array; nothing "
        "is written in the game's code)",
        static_cast<unsigned long long>(pe - game.base));
    return true;
}

void GhostRemainsFrameEnd()
{
    if (!g_installed || g_broken) return;
    if (!g_gameThread.load(std::memory_order_relaxed)) g_gameThread = GetCurrentThreadId();
    if (!g_enabled.load(std::memory_order_relaxed)) return;
    WalkStep();
    const uint32_t frame = ++g_pendingFrame;
    if (!g_lateNamesReady.load(std::memory_order_relaxed)) {
        // the names of the ghost's effect and of what is called on it: they exist once that effect is loaded
        if (g_func && (frame % kNameTryEvery) == 0 && MakeNames(kWalkNames, kNCount)) g_lateNamesReady = true;
        return;
    }
    PendingStep((frame % kCheckEveryFrames) == 0);
}

void SetGhostRemainsFixEnabled(bool enabled)
{
    if (!g_installed) return;
    if (g_enabled.exchange(enabled) != enabled) {
        if (!enabled)
            for (auto& p : g_pending) p = Pending{};
        Log("[ghostfx] GhostRemainsFix %s", enabled ? "on" : "off");
    }
}

void LogGhostRemainsFixStats()
{
    const uint64_t deaths = g_deaths.load(), redrawn = g_redrawn.load();
    if (!g_installed || (deaths == g_loggedDeaths && redrawn == g_loggedRedrawn)) return;
    Log("[ghostfx] %llu ghost remains effects made: drawn again at the place of rest %llu, had not moved %llu, given up "
        "%llu (%llu attached effects looked at)",
        static_cast<unsigned long long>(deaths), static_cast<unsigned long long>(redrawn),
        static_cast<unsigned long long>(g_unmoved.load()), static_cast<unsigned long long>(g_gaveUp.load()),
        static_cast<unsigned long long>(g_spawns.load()));
    g_loggedDeaths = deaths;
    g_loggedRedrawn = redrawn;
}

bool GhostRemainsFixState(GhostRemainsInfo* out)
{
    if (!g_installed) return false;
    out->hook = reinterpret_cast<void*>(&SpawnAttached);
    out->func = g_func;
    out->processEvent = reinterpret_cast<uint8_t*>(g_pe);
    out->assetOffset = g_assetOffset;
    out->namesReady = g_lateNamesReady.load();
    out->deaths = g_deaths.load();
    out->redrawn = g_redrawn.load();
    out->unmoved = g_unmoved.load();
    out->gaveUp = g_gaveUp.load();
    out->walks = g_walks;
    out->broken = g_broken;
    return true;
}

void GhostRemainsTestSetup(void* fakeFName, uint8_t* fakeArray, void* fakeProcessEvent, const void* textBegin,
                           const void* textEnd, uint64_t* clockMs)
{
    static FNameFn realFName = nullptr;
    static uint8_t* realArray = nullptr;
    static PeFn realPe = nullptr;
    static Section realText{};
    static bool saved = false;
    if (fakeFName) {
        if (!saved) {
            realFName = g_fname;
            realArray = g_objArray;
            realPe = g_pe;
            realText = g_text;
            saved = true;
        }
        g_fname = reinterpret_cast<FNameFn>(fakeFName);
        g_objArray = fakeArray;
        g_pe = reinterpret_cast<PeFn>(fakeProcessEvent);
        g_text.begin = static_cast<uint8_t*>(const_cast<void*>(textBegin));
        g_text.end = static_cast<uint8_t*>(const_cast<void*>(textEnd));
        g_testClock = clockMs;
    } else if (saved) {
        g_fname = realFName;
        g_objArray = realArray;
        g_pe = realPe;
        g_text = realText;
        g_testClock = nullptr;
        saved = false;
    }
    for (auto& n : g_n) n = NameId{};
    g_walkNamesReady = false;
    g_lateNamesReady = false;
    g_func = nullptr;
    g_original = nullptr;
    g_gameThread = 0;
    g_assetOffset = -1;
    g_getLoc = g_reinit = nullptr;
    g_fails = 0;
    g_broken = false;
    g_walking = false;
    g_cursor = g_walkNum = g_lastWalkNum = 0;
    g_walks = g_frameCount = 0;
    g_lastWalkMs = 0;
    g_candN = 0;
    for (auto& p : g_pending) p = Pending{};
    g_pendingFrame = 0;
    g_spawns = g_deaths = g_redrawn = g_unmoved = g_gaveUp = 0;
    g_loggedDeaths = g_loggedRedrawn = 0;
}

}  // namespace opf
