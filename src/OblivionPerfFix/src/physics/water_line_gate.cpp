// WaterLineGate ([Fixes] WaterLineGate, default 0 until a release; worker bhlever 2026-11-30, S-012 / S-029; review revwl).
//
// 0 = off (the game's way), 1 = on, 2 = check only (the game's trace runs every time and the gate's answer is compared with
// it; differences are counted in the log). Installed at start-up when not 0 (version.dll route; lab builds always), then live.
//
// What the game does: every character's movement tick (Altar's OnMovementUpdated, exe+0x4808C30, every tick, moving or
// not, for every NPC, creature and horse) calls FindWaterLine (exe+0x4819A90, found by pattern). It sets the component's
// water line (+0x1230) to -1, asks the owner for its collision cylinder (vtable +0x640, result unused), then runs a
// multi line trace (UWorld::LineTraceMultiByChannel, channel = the moved component's object type) straight down from
// the capsule's bottom (start z = location z - (capsule half height x scale z + [+0x1148]), end z = start z - [+0x1144],
// x and y of the root component). The water line becomes the hit distance of the first hit whose actor IS-A
// APhysicsVolume (UE's class) with bWaterVolume set (+0x2DC bit 0); nothing else of the trace is used. Measured 4-6 us a
// call for a standing horse, 11-16 us for a ridden one (gt1130d, HorseMoveProbe v2), ~20-30 calls a frame near Battlehorn
// Castle, more in towns: far from any water every one of them returns -1.
//
// What this does: before the trace, a check that no water volume can be on the line: every physics volume of the world
// (UWorld::NonDefaultPhysicsVolumeList, +0x218: the engine's own list, filled by APhysicsVolume::PostInitializeComponents,
// emptied by Destroyed / EndPlay) that has bWaterVolume set has its brush component's world bounds (+0x108, origin and
// extent) compared with the line (padded by 10 units). When none of them touches it, the result is known: -1. The gate
// then writes -1 and makes the same owner call as the game, and returns without the trace. In every other case
// (a water volume's box on the line, a level in the middle of being made visible, anything unreadable, another thread)
// the game's function runs.
//
// Why identical: a line trace can only report a primitive whose collision shape the line crosses, and a shape lies inside
// its component's bounds (UBrushComponent::CalcBounds = the brush or its body setup's aggregate geometry box; the physics
// body uses the same body setup at the same transform; UE 5.3 BrushComponent.cpp). So no water volume's box on the line
// means no hit of the class the game looks for: the game's loop finds nothing and leaves -1. The trace itself writes
// nothing (a scene query; its hit array is freed); its only other effect is the owner call, which the gate repeats. The
// list's gap: a level being added registers its components (physics bodies) several frames before RouteActorInitialize
// calls PostInitializeComponents (UE 5.3 World.cpp AddToWorld 3281 / 3340), so a streamed-in volume can be in the physics
// scene but not yet in the list; while a level is pending visibility (UWorld::CurrentLevelPendingVisibility, read from
// AddToWorld's code) the gate is off. On removal the components are unregistered before EndPlay takes the volume out of
// the list (World.cpp RemoveFromWorld 3566 / 3599), so the list is never short there. The default physics volume is not
// in the list and has no collision (DefaultPhysicsVolume.cpp: NoCollision). A spawned volume is added in the same call
// that registers it (SpawnActor -> PostInitializeComponents).
//
// A volume's Destroyed removes it from the list before DestroyActor unregisters its components, in the same call; no
// movement tick runs inside that call. A list entry whose object is flagged Garbage / Unreachable but still in its slot
// counts as unknown (the game's function runs): not proven unregistered. A brush whose bounds come from its attach parent
// (bUseAttachParentBound, +0x1A2 bit 0) counts as unknown. Assumed (default off, volumes do not set it):
// bComputeBoundsOnceForGame on a moving volume.
// The list's water volumes are resolved once per frame and list state (the frame, the world and every byte of the list
// must match; the boxes are read on every call), so a call costs a few loads per water volume. Until the game's own
// function has run once (it makes a static FName on its first call) nothing is skipped. Needs NpcCreationPacing (its
// game-thread id): without it every call is the game's ("off thread" in the stats line).
// Self-check: with the key at 1, every 64th skipped trace still runs the game's function and compares; a difference turns
// the gate off for the rest of the session with one log line (never seen: that is what WaterLineGate=2 measures).
#include "common.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace opf {
namespace {

// FindWaterLine's first 0x6F bytes: prologue (9 bytes, position-independent), the -1 store to +0x1230, the owner (+0x180)
// call through vtable +0x640, the root component (+0x1A0) and its location (+0x280)
constexpr char kEntry[] =
    "4C 8B DC 55 53 49 8D 6B D8 48 81 EC 18 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 00 C7 81 30 12 00 00 00 00 80 BF "
    "4C 8D 45 88 49 89 7B 18 48 8D 55 8C 4D 89 7B E8 4C 8B F9 48 8B 89 80 01 00 00 48 8B 01 FF 90 40 06 00 00 49 8B 8F 80 01 "
    "00 00 48 8B 81 A0 01 00 00 48 85 C0 74 1B 0F 10 80 80 02 00 00";
constexpr size_t kPrologue = 9;
// at +0x93: the world (+0xB0), the capsule (+0x330), its scale z (+0x2B0), half height (+0x5C0), the offset +0x1148
constexpr size_t kMidAt = 0x93;
constexpr char kMid[] =
    "49 8B BF B0 00 00 00 48 8D 44 24 58 0F 10 00 F2 0F 10 48 10 F2 0F 11 4D 80 0F 57 C9 0F 11 44 24 70 48 8B 81 30 03 00 00 "
    "0F 10 80 B0 02 00 00 F2 0F 5A C8 F2 0F 11 44 24 68 0F 57 C0 F3 0F 59 88 C0 05 00 00 33 C0 48 89 44 24 48 48 89 44 24 50 "
    "F3 41 0F 58 8F 48 11 00 00";
constexpr size_t kLenAt = 0x1A2;  // movss xmm0,[r15+1144h]: the line's length
constexpr char kLen[] = "F3 41 0F 10 87 44 11 00 00";
constexpr size_t kWaterAt = 0x26D;  // test byte [rax+2DCh],1 (bWaterVolume) on the hit actor, then the store of the distance
constexpr char kWater[] = "F6 80 DC 02 00 00 01 75 15";
constexpr size_t kStoreAt = 0x28B;
constexpr char kStore[] = "8B 43 08 41 89 87 30 12 00 00";
// UWorld::AddPhysicsVolume (exe+0x3853700): NonDefaultPhysicsVolumeList.Add (data +0x218, Num +0x220, Max +0x224)
constexpr char kAddVolume[] =
    "48 89 5C 24 08 57 48 83 EC 20 48 8B FA 48 8B D9 48 85 D2 74 24 E8 ?? ?? ?? ?? 4C 8B 47 10 4C 8D 48 30 48 63 40 38 41 3B "
    "40 38 7F 0D 48 8B D0 49 8B 40 30 4C 39 0C D0 74 4A 33 C0 48 8D 4C 24 38 48 8B D7 48 89 44 24 38 E8 ?? ?? ?? ?? 48 63 BB "
    "20 02 00 00 8D 47 01 89 83 20 02 00 00 3B 83 24 02 00 00";
// APhysicsVolume::EndPlay (exe+0x3576ED0): RemovePhysicsVolume, then the brush component (+0x2B0) for the overlap refresh
constexpr char kEndPlay[] =
    "40 55 56 48 83 EC 28 8B EA 48 8B F1 E8 ?? ?? ?? ?? 48 85 C0 0F 84 ?? ?? ?? ?? 48 8B D6 48 8B C8 E8 ?? ?? ?? ?? 83 FD 03 "
    "74 08 85 ED 0F 85 ?? ?? ?? ?? 48 89 5C 24 40 33 D2 48 89 7C 24 48 4C 89 74 24 50 4C 8B B6 B0 02 00 00";
// USceneComponent::UpdateBounds (exe+0x308FA2B and an inlined copy): Bounds = CalcBounds(ComponentToWorld) at +0x108
constexpr char kBounds[] =
    "F6 83 A2 01 00 00 01 75 ?? 48 8B 03 4C 8D 83 60 02 00 00 48 8D 54 24 20 48 8B CB FF 90 68 05 00 00 0F 10 00 0F 11 83 "
    "08 01 00 00 0F 10 48 10 0F 11 8B 18 01 00 00 0F 10 40 20 0F 11 83 28 01 00 00";

constexpr uint32_t kWaterLine = 0x1230, kOwner = 0x180, kRoot = 0x1A0, kLoc = 0x280, kCapsule = 0x330, kScaleZ = 0x2B0,
                   kHalfHeight = 0x5C0, kOffStart = 0x1148, kOffLen = 0x1144, kWorld = 0xB0, kOwnerVt = 0x640;
constexpr uint32_t kList = 0x218, kWaterFlag = 0x2DC, kBrush = 0x2B0, kBoundsOff = 0x108;
constexpr uint32_t kAttachBound = 0x1A2;      // USceneComponent bUseAttachParentBound (bit 0, read by UpdateBounds: kBounds)
constexpr uint32_t kMinusOne = 0xBF800000u;  // -1.0f
constexpr double kPad = 10.0;                // units added to every box side
constexpr int32_t kMaxVolumes = 1024;        // more than this in the list: the game's function (never seen)
constexpr uint32_t kSampleEvery = 64;        // key 1: every 64th skip is checked against the game's function
// GUObjectArray (UE 5.3 FUObjectArray / FChunkedFixedUObjectArray): chunk table +0x10, NumElements +0x24; FUObjectItem 24
// bytes {Object, Flags, ClusterRootIndex, SerialNumber}; 64K items per chunk
constexpr size_t kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kItemSerial = 16, kChunkItems = 65536;
constexpr int32_t kItemDead = 0x60000000;  // EInternalObjectFlags::Garbage | Unreachable

using FindFn = void (*)(uint8_t* mc);
using CylFn = void (*)(void* owner, float* radius, float* halfHeight);

struct State {
    FindFn orig = nullptr;  // the trampoline (or a test fake)
    uint8_t* objArray = nullptr;
    uint32_t pending = 0;   // UWorld::CurrentLevelPendingVisibility
    bool installed = false;
    bool testThread = false;  // self-test: the caller counts as the game thread (testOffThread: it does not)
    bool testOffThread = false;
    uint64_t testFrame = 0;   // self-test: the frame number instead of NpcPacingFrame()
};
State s;
std::atomic<int> g_mode{0};
std::atomic<bool> g_selfOff{false};  // a sampled check found a difference: off until restart
bool g_ranOnce = false;               // the game's function has run once (its static FName exists): game thread only

// The water volumes of the list, resolved once per frame and list state (game thread only). Valid while the frame, the
// world and the list's bytes (every weak pointer, in order) are the same; the boxes themselves are read on every call.
struct Cache {
    bool valid = false, unknown = false;
    uint64_t frame = 0;
    const uint8_t* world = nullptr;
    const uint8_t* data = nullptr;
    int32_t num = 0;
    uint8_t entries[8 * kMaxVolumes];
    uint32_t water = 0;
    const uint8_t* brush[kMaxVolumes];
};
Cache g_cache;

// counters (game thread writes; the stats line reads and resets)
std::atomic<uint64_t> c_calls{0}, c_skips{0}, c_runNear{0}, c_runPending{0}, c_runOther{0}, c_runThread{0}, c_runFirst{0},
    c_sampled{0}, c_sampledDiff{0}, c_verified{0}, c_verifyDiff{0}, c_verifyRunDry{0}, c_verifyWet{0}, c_volumes{0},
    c_waterVolumes{0}, c_traceTicks{0}, c_traced{0}, c_gateTicks{0}, c_rebuilds{0};
std::atomic<int> g_described{0};

enum class Decision { Skip, Near, Pending, Other, Thread, First };

template <class T> T Rd(const uint8_t* p) { T v; memcpy(&v, p, sizeof v); return v; }

// TWeakObjectPtr -> the object while its slot still holds it (serial). *dead = Garbage / Unreachable flagged.
uint8_t* ResolveWeak(const uint8_t* weak, bool* dead)
{
    *dead = false;
    const int32_t idx = Rd<int32_t>(weak), serial = Rd<int32_t>(weak + 4);
    if (idx < 0 || serial == 0) return nullptr;
    if (idx >= Rd<int32_t>(s.objArray + kArrayNum)) return nullptr;
    uint8_t* const* const chunks = Rd<uint8_t* const*>(s.objArray + kArrayChunks);
    if (!chunks) return nullptr;
    const uint8_t* const chunk = chunks[idx / kChunkItems];
    if (!chunk) return nullptr;
    const uint8_t* const item = chunk + kItemSize * (idx % kChunkItems);
    uint8_t* const obj = Rd<uint8_t*>(item);
    if (!obj || Rd<int32_t>(item + kItemSerial) != serial) return nullptr;
    *dead = (Rd<int32_t>(item + kItemFlags) & kItemDead) != 0;
    return obj;
}

uint64_t Frame() { return s.testThread ? s.testFrame : NpcPacingFrame(); }

// (Re)build the cache from the list: water volumes' brush components; unknown = a flagged-dead entry, a water volume
// without a brush, or too many.
void Rebuild(const uint8_t* world, const uint8_t* data, int32_t num, uint64_t frame)
{
    Cache& c = g_cache;
    c.valid = false;
    c.unknown = false;
    c.water = 0;
    for (int32_t i = 0; i < num; ++i) {
        bool dead = false;
        const uint8_t* const vol = ResolveWeak(data + 8 * static_cast<size_t>(i), &dead);
        if (!vol) continue;                    // the slot no longer holds it: the object is gone
        if (dead) { c.unknown = true; break; }  // flagged but still there: not proven unregistered
        if (!(vol[kWaterFlag] & 1)) continue;
        const uint8_t* const brush = Rd<const uint8_t*>(vol + kBrush);
        if (!brush) { c.unknown = true; break; }
        c.brush[c.water++] = brush;
    }
    memcpy(c.entries, data, 8 * static_cast<size_t>(num));
    c.world = world;
    c.data = data;
    c.num = num;
    c.frame = frame;
    c.valid = true;
    c_rebuilds.fetch_add(1, std::memory_order_relaxed);
}

// The decision (no writes but the cache). Skip only when it is proven that no water volume's box touches the line.
Decision DecideInner(uint8_t* mc, uint32_t* volumes, uint32_t* water)
{
    const uint8_t* const world = Rd<const uint8_t*>(mc + kWorld);
    const uint8_t* const owner = Rd<const uint8_t*>(mc + kOwner);
    if (!world || !owner || !s.objArray || !s.pending) return Decision::Other;
    if (Rd<const void*>(world + s.pending)) return Decision::Pending;
    const uint8_t* const root = Rd<const uint8_t*>(owner + kRoot);
    const uint8_t* const cap = Rd<const uint8_t*>(owner + kCapsule);
    if (!cap) return Decision::Other;
    double x = 0, y = 0, z = 0;  // no root component: the game's zero vector (exe+0x8DA9F48)
    if (root) { x = Rd<double>(root + kLoc); y = Rd<double>(root + kLoc + 8); z = Rd<double>(root + kLoc + 16); }
    // the game's arithmetic (float half height x float(scale z) + offset, negated, then double)
    float t = static_cast<float>(Rd<double>(cap + kScaleZ)) * Rd<float>(cap + kHalfHeight);
    t = t + Rd<float>(mc + kOffStart);
    const double z0 = z + static_cast<double>(-t);
    const double z1 = z0 - static_cast<double>(Rd<float>(mc + kOffLen));
    const double zlo = z0 < z1 ? z0 : z1, zhi = z0 < z1 ? z1 : z0;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(zlo) || !std::isfinite(zhi)) return Decision::Other;
    const uint8_t* const data = Rd<const uint8_t*>(world + kList);
    const int32_t num = Rd<int32_t>(world + kList + 8);
    if (num < 0 || num > kMaxVolumes || (num && !data)) return Decision::Other;
    *volumes = static_cast<uint32_t>(num);
    const uint64_t frame = Frame();
    Cache& c = g_cache;
    if (!c.valid || c.frame != frame || c.world != world || c.data != data || c.num != num ||
        (num && memcmp(c.entries, data, 8 * static_cast<size_t>(num)) != 0))
        Rebuild(world, data, num, frame);
    if (c.unknown) return Decision::Other;
    *water = c.water;
    for (uint32_t i = 0; i < c.water; ++i) {
        const uint8_t* const brush = c.brush[i];
        if (brush[kAttachBound] & 1) return Decision::Other;  // bounds copied from an attach parent: not its own
        const uint8_t* const b = brush + kBoundsOff;
        const double ox = Rd<double>(b), oy = Rd<double>(b + 8), oz = Rd<double>(b + 16);
        const double ex = Rd<double>(b + 24), ey = Rd<double>(b + 32), ez = Rd<double>(b + 40);
        if (!(ex >= 0 && ey >= 0 && ez >= 0) || (ex == 0 && ey == 0 && ez == 0)) return Decision::Other;  // no box: unknown
        // separated only when proven (a NaN compares false and counts as touching)
        const bool apart = x < ox - ex - kPad || x > ox + ex + kPad || y < oy - ey - kPad || y > oy + ey + kPad ||
                           zhi < oz - ez - kPad || zlo > oz + ez + kPad;
        if (!apart) return Decision::Near;
    }
    return Decision::Skip;
}

Decision Decide(uint8_t* mc, uint32_t* volumes, uint32_t* water)
{
    if (s.testThread ? s.testOffThread : !NpcPacingOnGameThread()) return Decision::Thread;
    if (!g_ranOnce) return Decision::First;  // the game's function runs first once (its static FName is made there)
    __try {
        return DecideInner(mc, volumes, water);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_cache.valid = false;
        return Decision::Other;
    }
}

uint32_t LineBits(const uint8_t* mc) { return Rd<uint32_t>(mc + kWaterLine); }

// What the game's function leaves when nothing is hit: -1, and the owner's cylinder call (its result unused).
void SkipLikeGame(uint8_t* mc)
{
    const uint32_t m1 = kMinusOne;
    memcpy(mc + kWaterLine, &m1, 4);
    void* const owner = Rd<void*>(mc + kOwner);
    const uint8_t* const vt = Rd<const uint8_t*>(static_cast<const uint8_t*>(owner));
    float radius = 0, halfHeight = 0;
    Rd<CylFn>(vt + kOwnerVt)(owner, &radius, &halfHeight);
}

void Count(Decision d)
{
    switch (d) {
    case Decision::Skip: break;
    case Decision::Near: c_runNear.fetch_add(1, std::memory_order_relaxed); break;
    case Decision::Pending: c_runPending.fetch_add(1, std::memory_order_relaxed); break;
    case Decision::Thread: c_runThread.fetch_add(1, std::memory_order_relaxed); break;
    case Decision::First: c_runFirst.fetch_add(1, std::memory_order_relaxed); break;
    default: c_runOther.fetch_add(1, std::memory_order_relaxed); break;
    }
}

uint64_t Qpc() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return static_cast<uint64_t>(q.QuadPart); }

// The first few characters seen (game thread): the getters the skipped path relies on, as exe offsets, and the line's
// two offsets (lab evidence for the review's S3-4).
void Describe(const uint8_t* mc)
{
    if (s.testThread || g_described.load(std::memory_order_relaxed) >= 4) return;
    __try {
        const uint8_t* const owner = Rd<const uint8_t*>(mc + kOwner);
        const uint8_t* const comp = Rd<const uint8_t*>(mc + 0xB8);
        const uint8_t* const base = Game().base;
        const uint8_t* const cyl = owner ? Rd<const uint8_t*>(Rd<const uint8_t*>(owner) + kOwnerVt) : nullptr;
        const uint8_t* const chan = comp ? Rd<const uint8_t*>(Rd<const uint8_t*>(comp) + 0x5C0) : nullptr;
        static const uint8_t* seen[4] = {};
        for (const uint8_t* p : seen) if (p == cyl) return;
        const int k = g_described.fetch_add(1);
        if (k >= 4) return;
        seen[k] = cyl;
        Log("[waterline] character %d: owner's +0x640 -> exe+0x%llX, channel getter +0x5C0 -> exe+0x%llX, line start offset "
            "%.1f, length %.1f", k + 1, (unsigned long long)(cyl - base), (unsigned long long)(chan - base),
            static_cast<double>(Rd<float>(mc + kOffStart)), static_cast<double>(Rd<float>(mc + kOffLen)));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_described = 4;
    }
}

void Hook(uint8_t* mc)
{
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (mode == 0 || g_selfOff.load(std::memory_order_relaxed)) { s.orig(mc); return; }
    c_calls.fetch_add(1, std::memory_order_relaxed);
    uint32_t volumes = 0, water = 0;
    const uint64_t g0 = mode == 2 ? Qpc() : 0;
    const Decision d = Decide(mc, &volumes, &water);
    if (d != Decision::Thread) Describe(mc);
    c_volumes.fetch_add(volumes, std::memory_order_relaxed);
    c_waterVolumes.fetch_add(water, std::memory_order_relaxed);
    if (mode == 2) {  // check only: the game's function always runs; the gate's answer is compared with its result
        const uint64_t t0 = Qpc();
        s.orig(mc);
        const uint64_t t1 = Qpc();
        if (d != Decision::Thread) g_ranOnce = true;
        c_gateTicks.fetch_add(t0 - g0, std::memory_order_relaxed);
        c_traceTicks.fetch_add(t1 - t0, std::memory_order_relaxed);
        c_traced.fetch_add(1, std::memory_order_relaxed);
        c_verified.fetch_add(1, std::memory_order_relaxed);
        Count(d);
        const bool wet = LineBits(mc) != kMinusOne;
        if (wet) c_verifyWet.fetch_add(1, std::memory_order_relaxed);
        if (d == Decision::Skip) {
            c_skips.fetch_add(1, std::memory_order_relaxed);
            if (wet && c_verifyDiff.fetch_add(1, std::memory_order_relaxed) < 5) {
                const uint8_t* const owner = Rd<const uint8_t*>(mc + kOwner);
                Log("[waterline] check: the gate would have skipped a trace that found water (line %.2f; owner %p, %u volumes, "
                    "%u water)", static_cast<double>(Rd<float>(mc + kWaterLine)), static_cast<const void*>(owner), volumes, water);
            }
        } else if (!wet) {
            c_verifyRunDry.fetch_add(1, std::memory_order_relaxed);  // ran, found no water (the gate's cost of caution)
        }
        return;
    }
    Count(d);
    if (d != Decision::Skip) {
        s.orig(mc);
        if (d != Decision::Thread) g_ranOnce = true;
        return;
    }
    if (c_skips.fetch_add(1, std::memory_order_relaxed) % kSampleEvery == kSampleEvery - 1) {
        s.orig(mc);  // the sampled self-check: the game's own answer is used
        c_sampled.fetch_add(1, std::memory_order_relaxed);
        if (LineBits(mc) != kMinusOne) {
            c_sampledDiff.fetch_add(1, std::memory_order_relaxed);
            if (!g_selfOff.exchange(true))
                Log("[waterline] self-check: a trace the gate would have skipped found water (line %.2f, %u volumes, %u water): "
                    "WaterLineGate off for the rest of the session", static_cast<double>(Rd<float>(mc + kWaterLine)), volumes, water);
        }
        return;
    }
    SkipLikeGame(mc);
}

const char* ModeText(int mode)
{
    return mode == 1 ? "a character's water-line trace is skipped when no water volume can be on its line (result -1, as the "
                       "game's)"
         : mode == 2 ? "check only: every water-line trace runs; the gate's answer is compared with it"
                     : "every water-line trace runs, as in the game";
}

uint8_t* Detour(uint8_t* site, size_t prologue, void* hook)
{
    uint8_t* const region = AllocNearGame(64);
    if (!region) { Log("[waterline] no memory near the game's code"); return nullptr; }
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(region, jmpAbs, sizeof jmpAbs);
    memcpy(region + sizeof jmpAbs, &hook, sizeof hook);
    uint8_t* const tramp = region + 16;
    memcpy(tramp, site, prologue);
    memcpy(tramp + prologue, jmpAbs, sizeof jmpAbs);
    uint8_t* const back = site + prologue;
    memcpy(tramp + prologue + sizeof jmpAbs, &back, sizeof back);
    DWORD old;
    if (!VirtualProtect(region, 64, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(region);
        Log("[waterline] could not make the trampoline executable");
        return nullptr;
    }
    FlushInstructionCache(GetCurrentProcess(), region, 64);
    const int64_t rel = region - (site + 5);
    if (rel != static_cast<int32_t>(rel)) { FreeOwnCode(region); Log("[waterline] trampoline out of reach"); return nullptr; }
    return tramp;
}

uint64_t g_statFrame = 0;
}  // namespace

// Discovery (install and self-test on the mapped exe): FindWaterLine with its offsets, and the three engine sites whose
// offsets the gate reads. 0 = something not as expected (the reason in `why`).
uint8_t* WaterLineGateFind(const GameModule& game, char* why, size_t whySize)
{
    auto fail = [&](const char* text) -> uint8_t* { snprintf(why, whySize, "%s", text); return nullptr; };
    const auto fn = FindAll(game.text, ParsePattern(kEntry));
    if (fn.size() != 1) return fail("FindWaterLine not found once");
    uint8_t* const f = fn[0];
    if (!MatchesAt(f + kMidAt, ParsePattern(kMid)) || !MatchesAt(f + kLenAt, ParsePattern(kLen)) ||
        !MatchesAt(f + kWaterAt, ParsePattern(kWater)) || !MatchesAt(f + kStoreAt, ParsePattern(kStore)))
        return fail("FindWaterLine's body not as expected");
    if (FindAll(game.text, ParsePattern(kAddVolume)).size() != 1) return fail("UWorld::AddPhysicsVolume not found once");
    if (FindAll(game.text, ParsePattern(kEndPlay)).size() != 1) return fail("APhysicsVolume::EndPlay not found once");
    if (FindAll(game.text, ParsePattern(kBounds)).empty()) return fail("USceneComponent::UpdateBounds not found");
    return f;
}

// Start-up (version.dll route): the entry detour; live afterwards (SetWaterLineGate).
bool InstallWaterLineGate(bool beforeGameCode)
{
    if (s.installed) return true;
    if (!beforeGameCode) { Log("[waterline] WaterLineGate: start-up only (loaded late here), not installed"); return false; }
    char why[128] = "";
    uint8_t* const site = WaterLineGateFind(Game(), why, sizeof why);
    if (!site) { Log("[waterline] %s: WaterLineGate not installed", why); return false; }
    uint8_t* const objArray = FindObjectArrayFromDtor();
    if (!objArray) { Log("[waterline] GUObjectArray not found: WaterLineGate not installed"); return false; }
    StreamHeavySkipFields hf;
    uint8_t* const add = FindAddToWorld(false);
    if (!add || !StreamHeavySkipFindFields(add, 0x4000, &hf) || !hf.ok) {
        Log("[waterline] UWorld's pending-visibility field not found: WaterLineGate not installed");
        return false;
    }
    char hook[160];
    if (const char* d = ForeignHookOverlap(site, 5, hook, sizeof hook)) { Log("[waterline] %s: not installed", d); return false; }
    uint8_t* const tramp = Detour(site, kPrologue, reinterpret_cast<void*>(&Hook));
    if (!tramp) { Log("[waterline] WaterLineGate not installed"); return false; }
    s.orig = reinterpret_cast<FindFn>(tramp);
    s.objArray = objArray;
    s.pending = hf.pending;
    uint8_t bytes[5] = {0xE9};
    const int32_t rel32 = static_cast<int32_t>((tramp - 16) - (site + 5));
    memcpy(bytes + 1, &rel32, 4);
    if (!WriteCode(site, bytes)) { Log("[waterline] could not patch FindWaterLine: WaterLineGate not installed"); return false; }
    s.installed = true;
    g_statFrame = NpcPacingFrame();
    Log("[waterline] FindWaterLine exe+0x%X hooked (WaterLineGate installed, live; CurrentLevelPendingVisibility +0x%X)",
        static_cast<unsigned>(site - Game().base), s.pending);
    return true;
}

// Live (main.cpp's ini re-read): 0 off, 1 on, 2 check only; no-op until installed.
void SetWaterLineGate(int mode)
{
    mode = mode == 1 ? 1 : mode == 2 ? 2 : 0;
    if (!s.installed || g_mode.load() == mode) return;
    g_mode = mode;
    Log("[waterline] WaterLineGate=%d: %s%s", mode, ModeText(mode), g_selfOff.load() ? " (but off after a self-check difference)" : "");
}

// Periodic stats (StatsIntervalSeconds).
void LogWaterLineGateStats()
{
    if (!s.installed) return;
    const uint64_t frame = NpcPacingFrame();
    const double frames = static_cast<double>(frame - g_statFrame);
    g_statFrame = frame;
    const uint64_t calls = c_calls.exchange(0), skips = c_skips.exchange(0), nearRuns = c_runNear.exchange(0),
                   pend = c_runPending.exchange(0), other = c_runOther.exchange(0), sampled = c_sampled.exchange(0),
                   sdiff = c_sampledDiff.exchange(0), ver = c_verified.exchange(0), vdiff = c_verifyDiff.exchange(0),
                   dry = c_verifyRunDry.exchange(0), vols = c_volumes.exchange(0), water = c_waterVolumes.exchange(0),
                   tt = c_traceTicks.exchange(0), traced = c_traced.exchange(0), gt = c_gateTicks.exchange(0),
                   thr = c_runThread.exchange(0), first = c_runFirst.exchange(0), wet = c_verifyWet.exchange(0),
                   rebuilds = c_rebuilds.exchange(0);
    if (!calls) return;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const double fr = frames > 0 ? frames : 1.0, us = 1e6 / static_cast<double>(f.QuadPart), c = static_cast<double>(calls);
    Log("[waterline] since last report (%.0f frames): %llu water-line calls (%.1f/frame), gate says no water %.1f%% "
        "(%llu), runs: near a water volume %llu, level pending %llu, other %llu, off thread %llu, first %llu; volumes in the "
        "list %.1f (water %.1f) per call, list resolved %llu times; self-checks %llu (%llu different) (WaterLineGate=%d%s)",
        frames, (unsigned long long)calls, c / fr, 100.0 * skips / c, (unsigned long long)skips, (unsigned long long)nearRuns,
        (unsigned long long)pend, (unsigned long long)other, (unsigned long long)thr, (unsigned long long)first, vols / c,
        water / c, (unsigned long long)rebuilds, (unsigned long long)sampled,
        (unsigned long long)sdiff, g_mode.load(), g_selfOff.load() ? ", self-off" : "");
    if (ver)
        Log("[waterline] check: %llu compared, %llu where the gate would skip and the game found water (must be 0); ran and "
            "found none %llu; found water %llu; the game's function %.2f us a call (%.3f ms/frame), the gate's test %.2f us a call",
            (unsigned long long)ver, (unsigned long long)vdiff, (unsigned long long)dry, (unsigned long long)wet,
            traced ? tt * us / traced : 0.0,
            tt * us / 1000.0 / fr, gt * us / c);
}

// ---- self-test ----
void WaterLineGateTestSetup(void* fakeOrig, uint8_t* fakeObjArray, uint32_t pendingOffset)
{
    s.orig = reinterpret_cast<FindFn>(fakeOrig);
    s.objArray = fakeObjArray;
    s.pending = pendingOffset;
    s.testThread = fakeOrig != nullptr;
    s.testOffThread = false;
    s.testFrame = 0;
    s.installed = fakeOrig != nullptr;
    g_selfOff = false;
    g_ranOnce = true;
    g_cache.valid = false;
    c_skips = 0;
}
void WaterLineGateTestSetFrame(uint64_t frame) { s.testFrame = frame; }
void WaterLineGateTestSetOffThread(bool off) { s.testOffThread = off; }
void WaterLineGateTestSetRanOnce(bool ran) { g_ranOnce = ran; }
void WaterLineGateTestSetMode(int mode) { g_mode = mode; }
void WaterLineGateTestCall(uint8_t* mc) { Hook(mc); }
bool WaterLineGateTestSelfOff() { return g_selfOff.load(); }
uint64_t WaterLineGateTestVerifyDiff() { return c_verifyDiff.exchange(0); }
}  // namespace opf
