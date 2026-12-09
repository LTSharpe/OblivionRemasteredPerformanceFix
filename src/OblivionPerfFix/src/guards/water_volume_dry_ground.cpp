// WaterVolumeDryGroundFix: no swimming and no splash on dry ground inside a water volume (game bug, issue #64).
//
// The remaster marks "water" for gameplay with VWaterVolume actors (physics volumes with the water flag) and draws water
// with Water plugin actors (AWaterBody: lake, river, ocean). The two do not always cover the same ground. In Tamriel
// (build 19115871) the volume of the pond north-west of Skingrad is a box over the whole exterior cell (-18, 3) up to the
// pond's height, and the road beside the town wall is a little lower than that height; the volume of the lake east of the
// Imperial City reaches at least 750 units south of the lake into cell (19, 16), over a meadow about 100 units lower than
// its top. There the game takes a character for one in water: a jump posts the water splash on the player
// (char_fol_water_splash, from the movement component's immersion function exe+0x481A2E0 -> exe+0x47FFAF0), and on the
// meadow the player swims on grass. Both also happen without OblivionPerfFix. Measurements: issue #64.
//
// How the engine decides: when a primitive component's overlaps change, it looks for its physics volume among the volumes
// it overlaps and asks each one through the virtual APhysicsVolume::IsOverlapInVolume(component) (exe+0x3586200; the
// volume's vtable slot +0x758): true when the volume acts on contact (flag byte +0x2DC, bit 1) or the component's place
// (ComponentToWorld translation +0x280) is inside the volume's root component's (+0x1A0) collision.
//
// The fix: the .rdata slots that hold that function (the vtables of the physics volume classes, which all inherit it) get
// a hook that calls the game's function and changes a "true" to "false" only when all of this holds:
//   - the volume is a water volume (flag byte +0x2DC, bit 0; the immersion function tests it the same way);
//   - the volume is in the world L_Tamriel (volume -> outer level -> outer world, by name) and its top (its root
//     component's Bounds, USceneComponent +0x108 origin / +0x120 extent) is above sea level (more than 100 uu): the 36
//     volumes of ponds and lakes that were surveyed (issue #64; only the two places above change). The sea's own volume
//     (top at 0, with Lake Rumare and the rivers) is not touched: a swimmer in Lake Rumare overlaps that volume and no
//     water body's collision, so the rule below must not be applied to it;
//   - the component is a primitive component whose overlap list (UPrimitiveComponent's TArray<FOverlapInfo> at +0x3B8,
//     count +0x3C0, 0xF0 bytes each, the other component's weak pointer at +0xD8; UPrimitiveComponent's
//     GetOverlappingComponents exe+0x30349A0 reads it so) names the volume's own root component: the list is current and
//     the component is really in the volume;
//   - no entry of that list belongs to a water body actor (the entry's component -> owner +0xA8 -> class chain has
//     "WaterBody"): in drawn water a character's capsule overlaps the body's collision component (LakeCollisionComponent
//     in a lake), on the dry ground it does not.
// Then the component is not in that volume for the engine: it keeps (or returns to) the volume it would have without it,
// so the character walks, and the immersion function sees no water volume. Anything else is answered as the game does.
// Components without overlap events, other worlds, volumes that are not water: untouched.
//
// Not identical to the stock game on purpose (a game bug fix, ini key WaterVolumeDryGroundFix, on, switchable live).
// Start-up install: the function by byte pattern (once), the overlap list layout pinned on GetOverlappingComponents' loop
// (once; its call gives FWeakObjectPtr::Get), then the slots. The FName pool is found later by the monitor thread; until
// then the hook answers as the game does.
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// APhysicsVolume::IsOverlapInVolume (exe+0x3586200), whole function to its first return:
//   40 57                    push rdi
//   48 83 EC 50              sub  rsp,50h
//   F6 81 DC 02 00 00 02     test byte [rcx+2DCh],2           ; acts on contact
//   48 8B FA                 mov  rdi,rdx
//   0F 85 B4 00 00 00        jne  -> true
//   0F 57 C0                 xorps xmm0,xmm0
//   48 89 5C 24 68           mov  [rsp+68h],rbx
//   48 8B 99 A0 01 00 00     mov  rbx,[rcx+1A0h]              ; root component
//   F2 0F 11 44 24 30 / 0F 11 44 24 20
//   48 85 DB / 0F 84 84 00 00 00                              ; no root -> true
//   E8 rel32                 call UPrimitiveComponent's class
//   48 8B 53 10 ... 75 61    the root's class is a primitive component's, else -> true
//   F3 0F 10 05 rel32 ... 0F 10 87 80 02 00 00 ... 0F 10 87 90 02 00 00   the component's place (+0x280, +0x290)
//   FF 90 D0 07 00 00        call [rax+7D0h]                  ; the root's distance to that place
//   84 C0 / 74 0E / F3 0F 10 44 24 60 / 0F 57 C9 / 0F 2E C1 / 74 0D      found and 0 -> true
//   48 8B 5C 24 68 / 32 C0 / 48 83 C4 50 / 5F / C3            false
constexpr char kIsOverlap[] =
    "40 57 48 83 EC 50 F6 81 DC 02 00 00 02 48 8B FA 0F 85 B4 00 00 00 0F 57 C0 48 89 5C 24 68 48 8B 99 A0 01 00 00 F2 0F 11 "
    "44 24 30 0F 11 44 24 20 48 85 DB 0F 84 84 00 00 00 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 6E 48 "
    "8B C8 48 8B 42 30 4C 39 04 C8 75 61 F3 0F 10 05 ?? ?? ?? ?? 4C 8D 4C 24 20 48 8B 03 4C 8D 44 24 60 F3 0F 11 44 24 60 48 "
    "8D 54 24 38 0F 10 87 80 02 00 00 48 8B CB 0F 11 44 24 38 0F 10 87 90 02 00 00 F2 0F 11 44 24 48 FF 90 D0 07 00 00 84 C0 "
    "74 0E F3 0F 10 44 24 60 0F 57 C9 0F 2E C1 74 0D 48 8B 5C 24 68 32 C0 48 83 C4 50 5F C3";

// UPrimitiveComponent::GetOverlappingComponents' loop (exe+0x30349F7 in the function exe+0x30349A0):
//   49 8B B7 B8 03 00 00     mov  rsi,[r15+3B8h]              ; OverlappingComponents data
//   49 63 87 C0 03 00 00     movsxd rax,dword [r15+3C0h]      ; count
//   4C 69 F8 F0 00 00 00     imul r15,rax,0F0h                ; one FOverlapInfo
//   4C 03 FE / 49 3B F7 / 0F 84 rel32
//   0F 1F 84 00 00 00 00 00
//   48 8D 8E D8 00 00 00     lea  rcx,[rsi+0D8h]              ; the other component's weak pointer
//   E8 rel32                 call FWeakObjectPtr::Get
constexpr char kOverlapLoop[] =
    "49 8B B7 B8 03 00 00 49 63 87 C0 03 00 00 4C 69 F8 F0 00 00 00 4C 03 FE 49 3B F7 0F 84 ?? ?? ?? ?? 0F 1F 84 00 00 00 00 "
    "00 48 8D 8E D8 00 00 00 E8";
constexpr size_t kOverlapLoopCall = 0x30;
// FWeakObjectPtr::Get (exe+0x1126290), its start (as render/water_rebuild_skip.cpp).
constexpr char kWeakGet[] = "44 8B 49 04 45 85 C9 74 44 8B 01 85 C0 78 3E 3B 05";

constexpr size_t kVolFlags = 0x2DC, kVolRoot = 0x1A0;           // APhysicsVolume: flag byte (bit 0 water), AActor root
constexpr size_t kObjClass = 0x10, kObjOuter = 0x20;            // UObjectBase
constexpr size_t kSuper = 0x40;                                 // UStruct::SuperStruct
constexpr size_t kOverlaps = 0x3B8, kOverlapsNum = 0x3C0;       // UPrimitiveComponent::OverlappingComponents
constexpr size_t kOverlapSize = 0xF0, kOverlapComponent = 0xD8;
constexpr size_t kComponentOwner = 0xA8;                        // UActorComponent's owner (render/water_rebuild_skip.cpp)
constexpr size_t kBoundsOriginZ = 0x118, kBoundsExtentZ = 0x130;  // USceneComponent::Bounds (FBoxSphereBounds at +0x108)
constexpr double kMinTop = 100.0;                               // uu above the sea's level (the lowest surveyed pond: 714)
constexpr int32_t kMaxOverlaps = 4096;
constexpr int kMaxSlots = 32;
constexpr char kWorldName[] = "L_Tamriel";
constexpr char kWaterBodyClass[] = "WaterBody";
constexpr char kPrimitiveClass[] = "PrimitiveComponent";

using IsOverlapFn = bool (*)(const void* volume, const void* component);
using WeakGetFn = void* (*)(const void* weak);

struct State {
    uint8_t* fn = nullptr;             // the game's IsOverlapInVolume
    uint8_t* loop = nullptr;           // the pinned overlap loop
    WeakGetFn weakGet = nullptr;
    void** slots[kMaxSlots] = {};
    int numSlots = 0;
} g;
std::atomic<IsOverlapFn> g_orig{nullptr};
std::atomic<bool> g_enabled{false};
std::atomic<const uint8_t*> g_pool{nullptr};
std::atomic<uint64_t> g_dry{0};  // answers changed
uint64_t g_dryLogged = 0;
std::atomic<bool> g_firstLogged{false};
// class verdict caches: a UClass is 8-byte aligned, the low two bits carry the verdict (1 yes, 2 no)
std::atomic<uintptr_t> g_waterBodyClasses[16], g_primitiveClasses[16];
std::atomic<uint32_t> g_cacheNext{0};

bool NameIs(const uint8_t* pool, const void* obj, const char* want)
{
    const uint32_t index = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(obj) + 0x18);
    const uint32_t number = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(obj) + 0x1C);
    const uint8_t* const block = *reinterpret_cast<const uint8_t* const*>(pool + 16 + (index >> 16) * 8);
    if (!block || number != 0) return false;
    const uint8_t* const e = block + (index & 0xFFFF) * 2;
    const uint16_t hdr = *reinterpret_cast<const uint16_t*>(e);
    const size_t n = hdr >> 6;
    if (n != strlen(want) || (hdr & 1)) return false;
    return memcmp(e + 2, want, n) == 0;
}

// Whether the object's class is, or derives from, the class of that name.
bool ClassChainHas(const uint8_t* pool, const void* obj, const char* name, std::atomic<uintptr_t>* cache)
{
    const void* const cls = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + kObjClass);
    const uintptr_t key = reinterpret_cast<uintptr_t>(cls);
    if (!key || (key & 3)) return false;
    for (int i = 0; i < 16; ++i) {
        const uintptr_t e = cache[i].load(std::memory_order_acquire);
        if ((e & ~uintptr_t{3}) == key) return (e & 3) == 1;
    }
    bool has = false;
    const void* c = cls;
    for (int depth = 0; c && depth < 32; ++depth) {
        if (NameIs(pool, c, name)) {
            has = true;
            break;
        }
        c = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(c) + kSuper);
    }
    cache[g_cacheNext.fetch_add(1, std::memory_order_relaxed) & 15].store(key | (has ? 1u : 2u), std::memory_order_release);
    return has;
}

// The rule of the header. Reads game objects the engine is using in this very call (game thread).
bool OnDryGround(const uint8_t* pool, const uint8_t* volume, const uint8_t* component)
{
    if (!(volume[kVolFlags] & 1)) return false;
    const void* const root = *reinterpret_cast<void* const*>(volume + kVolRoot);
    const uint8_t* const level = *reinterpret_cast<const uint8_t* const*>(volume + kObjOuter);
    if (!root || !level) return false;
    const uint8_t* const world = *reinterpret_cast<const uint8_t* const*>(level + kObjOuter);
    if (!world || !NameIs(pool, world, kWorldName)) return false;
    const uint8_t* const rootAt = static_cast<const uint8_t*>(root);
    const double top = *reinterpret_cast<const double*>(rootAt + kBoundsOriginZ) + *reinterpret_cast<const double*>(rootAt + kBoundsExtentZ);
    if (!(top > kMinTop)) return false;
    if (!ClassChainHas(pool, component, kPrimitiveClass, g_primitiveClasses)) return false;
    const uint8_t* const list = *reinterpret_cast<const uint8_t* const*>(component + kOverlaps);
    const int32_t num = *reinterpret_cast<const int32_t*>(component + kOverlapsNum);
    if (!list || num <= 0 || num > kMaxOverlaps) return false;
    bool sawVolume = false;
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* const other = static_cast<const uint8_t*>(g.weakGet(list + i * kOverlapSize + kOverlapComponent));
        if (!other) continue;
        if (other == root) {
            sawVolume = true;
            continue;
        }
        const void* const owner = *reinterpret_cast<void* const*>(other + kComponentOwner);
        if (owner && ClassChainHas(pool, owner, kWaterBodyClass, g_waterBodyClasses)) return false;  // drawn water here
    }
    return sawVolume;
}

bool Hook(const void* volume, const void* component)
{
    const bool in = g_orig.load(std::memory_order_relaxed)(volume, component);
    if (!in || !component || !g_enabled.load(std::memory_order_relaxed)) return in;
    const uint8_t* const pool = g_pool.load(std::memory_order_acquire);
    if (!pool || !OnDryGround(pool, static_cast<const uint8_t*>(volume), static_cast<const uint8_t*>(component))) return in;
    g_dry.fetch_add(1, std::memory_order_relaxed);
    if (!g_firstLogged.load(std::memory_order_relaxed) && !g_firstLogged.exchange(true)) {
        const double* const at = reinterpret_cast<const double*>(static_cast<const uint8_t*>(component) + 0x280);
        Log("[drywater] first component inside a water volume of %s without a water body around it (volume %p, at %.0f, %.0f, "
            "%.0f): not in water", kWorldName, volume, at[0], at[1], at[2]);
    }
    return false;
}

bool Discover(const GameModule& game, State* d, const char** why)
{
    const auto fns = FindAll(game.text, ParsePattern(kIsOverlap));
    if (fns.size() != 1) {
        *why = fns.empty() ? "the physics volume's inside test was not found (changed by an update or by another mod)"
                           : "the physics volume's inside test was found more than once";
        return false;
    }
    const auto loops = FindAll(game.text, ParsePattern(kOverlapLoop));
    if (loops.size() != 1) {
        *why = "the overlap list's layout was not confirmed (GetOverlappingComponents' loop)";
        return false;
    }
    uint8_t* const weakGet = RipTarget(loops[0] + kOverlapLoopCall, 1, 5);
    if (!game.text.Contains(weakGet) || !MatchesAt(weakGet, ParsePattern(kWeakGet))) {
        *why = "the weak pointer getter differs";
        return false;
    }
    d->fn = fns[0];
    d->loop = loops[0];
    d->weakGet = reinterpret_cast<WeakGetFn>(weakGet);
    d->numSlots = 0;
    int found = 0;
    for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
        if (*p != d->fn && *p != reinterpret_cast<void*>(&Hook)) continue;
        if (found < kMaxSlots) d->slots[found] = p;
        ++found;
    }
    if (found == 0 || found > kMaxSlots) {
        *why = found ? "more vtable slots hold the inside test than expected" : "no vtable slot holds the inside test";
        return false;
    }
    d->numSlots = found;
    return true;
}

}  // namespace

bool WaterVolumeDryGroundDiscover(const GameModule& game, WaterVolumeDryGroundInfo* out)
{
    State d{};
    const char* why = "";
    if (!Discover(game, &d, &why)) return false;
    out->fn = d.fn;
    out->loop = d.loop;
    out->weakGet = reinterpret_cast<uint8_t*>(d.weakGet);
    out->numSlots = d.numSlots;
    out->firstSlot = d.slots[0];
    out->hook = reinterpret_cast<void*>(&Hook);
    return true;
}

bool InstallWaterVolumeDryGroundFix()
{
    if (g.numSlots) return true;
    const GameModule& game = Game();
    State d{};
    const char* why = "";
    if (!Discover(game, &d, &why)) {
        Log("[drywater] %s: WaterVolumeDryGroundFix not installed", why);
        return false;
    }
    g_orig.store(reinterpret_cast<IsOverlapFn>(d.fn));
    g.weakGet = d.weakGet;
    for (int i = 0; i < d.numSlots; ++i) {
        if (*d.slots[i] == reinterpret_cast<void*>(&Hook)) continue;
        if (!WritePointer(d.slots[i], reinterpret_cast<void*>(&Hook))) {
            for (int k = 0; k < i; ++k) WritePointer(d.slots[k], d.fn);
            Log("[drywater] could not write a vtable slot: WaterVolumeDryGroundFix not installed");
            return false;
        }
    }
    g = d;
    Log("[drywater] physics volume inside test exe+0x%llX in %d vtable slot(s) (first exe+0x%llX), overlap list +0x%zX / 0x%zX "
        "bytes each (loop exe+0x%llX): a component inside a water volume of %s with no water body around it is not in water; "
        "installed",
        static_cast<unsigned long long>(d.fn - game.base), d.numSlots,
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(d.slots[0]) - game.base), kOverlaps, kOverlapSize,
        static_cast<unsigned long long>(d.loop - game.base), kWorldName);
    return true;
}

void SetWaterVolumeDryGroundFix(bool enabled) { g_enabled.store(enabled, std::memory_order_relaxed); }

// Monitor thread, about once a second: finds the FName pool (once), logs the count when it has grown by a tenth or more.
void WaterVolumeDryGroundTick()
{
    if (!g.numSlots) return;
    if (!g_pool.load(std::memory_order_acquire)) {
        if (const uint8_t* p = FindFNamePool(Game())) g_pool.store(p, std::memory_order_release);
    }
    const uint64_t n = g_dry.load(std::memory_order_relaxed);
    if (n == g_dryLogged || (g_dryLogged && n < g_dryLogged + g_dryLogged / 10 + 600)) return;
    Log("[drywater] inside tests answered \"not in water\" on dry ground: %llu so far", static_cast<unsigned long long>(n));
    g_dryLogged = n;
}

bool WaterVolumeDryGroundState(WaterVolumeDryGroundInfo* out, uint64_t* dry)
{
    if (!g.numSlots) return false;
    out->fn = g.fn;
    out->loop = g.loop;
    out->weakGet = reinterpret_cast<uint8_t*>(g.weakGet);
    out->numSlots = g.numSlots;
    out->firstSlot = g.slots[0];
    out->hook = reinterpret_cast<void*>(&Hook);
    if (dry) *dry = g_dry.load();
    return true;
}

// Self-test only: the hook with a fake game function, weak getter and name pool; nullptr restores nothing (tests end there).
bool WaterVolumeDryGroundTestCall(void* fakeOrig, void* fakeWeakGet, const uint8_t* fakePool, const void* volume,
                                  const void* component)
{
    g_orig.store(reinterpret_cast<IsOverlapFn>(fakeOrig));
    g.weakGet = reinterpret_cast<WeakGetFn>(fakeWeakGet);
    g_pool.store(fakePool);
    for (auto& c : g_waterBodyClasses) c.store(0);
    for (auto& c : g_primitiveClasses) c.store(0);
    return Hook(volume, component);
}

}  // namespace opf
