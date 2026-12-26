// RtDeadInstanceTrim (S-046): plants that ray tracing has already sorted out still take their place in the ray tracing scene.
// A group of plants near the edge of the 300 m circle enters the scene as a whole. For each plant outside, the engine only clears a bit; the
// entry is still written (without a shape), uploaded, and given to the graphics card's tree build. 0 = the game's way; 1 = each group ends
// after its last live plant; 2 = changes nothing, only counts. Installed at start-up, then live.
//
// How: both calls of CreateRayTracingSceneWithGeometryInstances (UE 5.3 RayTracingInstanceBufferUtil.cpp) lead to us. At that point the
// tasks that test the plants are done, and nothing has been counted or written yet. For a group with a bit list, the number of entries
// (NumTransforms) becomes the place of its last set bit + 1. The engine then builds its sums from the new numbers, and fills the
// list later from the same array, so everything agrees. Nothing else in the group is touched.
//
// The same scene: an entry without a shape can never be hit, so leaving it out changes no ray. A live plant keeps its number in its group,
// because only the end is cut (shaders use that number); the groups' places in the material table count shapes, not plants. The second
// entry of a plant with decals shares the first one's bit list: both are cut to the same number, the list itself is only read.
//
// The scene never becomes empty: in a layer whose groups would all go to 0, one entry stays (without a shape, as the game writes it).
// With no entry at all the engine would make the list's buffer but never write it. (There are two layers, base and decals; one entry kept in
// a decal layer without live decals is normal.)
//
// Left alone: groups without a bit list (single objects), groups whose places come from the graphics card, and groups whose list is too
// short for their number of plants. If most lists look like that, the key switches itself off. A list may be longer: so it is after a cut,
// should the engine ask twice for the same scene; the second time changes nothing.
//
// The cut is ours; Epic's versions up to 5.7 pass whole groups on. (5.6 can compact the list on the graphics card, off by default.)
// RtSceneBufferKeep (streaming/rt_scene_keep.cpp) works in the function after this one and takes a smaller scene as it is.
//
// Scene init task or render thread: the hook. Monitor thread: the key and the statistics.
#include "site_patch.h"

#include <atomic>
#include <bit>
#include <cstdio>

namespace opf {
namespace {

constexpr char kTag[] = "rtdead";

// the two calls: the scene's prepared data, and its creation when nothing was prepared
constexpr char kPrepared[] = "8B 41 04 48 8B CB 66 0F 7F 44 24 30 89 44 24 20 E8 ?? ?? ?? ?? 48 8B C3 48 83 C4 40 5B C3";
constexpr size_t kPreparedCall = 0x10;
constexpr char kCreated[] = "8B 41 04 48 8D 4C 24 40 66 0F 7F 44 24 30 89 44 24 20 E8 ?? ?? ?? ?? 48 8D 44 24 40 4C 8B CB 4C 8B C7";
constexpr size_t kCreatedCall = 0x12;
constexpr char kFunction[] =
    "48 89 5C 24 18 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 B0 FE FF FF 48 81 EC 50 02 00 00 8B 72 08";
constexpr size_t kFunctionSize = 0x86F;
// The layout of a group (FRayTracingGeometryInstance, 68h bytes), from the function's own loop ...
constexpr char kStride[] = "48 6B FA 68";                    // imul rdi,rdx,68h
constexpr char kPlaces[] = "83 7F 18 FF";                    // the first scene place, -1 = a list or none
constexpr char kGpuPlaces[] = "48 83 7F 30 00";              // places from the graphics card
constexpr char kEntries[] = "8B 47 38";                      // the number of entries
constexpr char kLayer[] = "0F B6 4F 62";                     // the layer
// ... and from the place that makes the bit list: (entries + 31) / 32 words, its address and length stored at +50h
constexpr char kBits[] = "44 8B 47 38 4D 8B 75 20 41 83 C0 1F C0 E8 05 24 01 41 C1 E8 05";
constexpr char kBitsStored[] = "0F 11 47 50";
constexpr size_t kBitsSearch = 0xB0;

constexpr size_t kGroupSize = 0x68;
struct Group {                                  // the fields used here
    uint8_t before30[0x30];
    const void* gpuPlaces;
    uint32_t entries;
    uint8_t before50[0x14];
    const uint32_t* bits;
    int32_t bitWords;
    uint8_t before61[5];
    uint8_t mask;                               // the kinds of rays that see the group
    uint8_t layer;
    uint8_t rest[5];
};
static_assert(sizeof(Group) == kGroupSize && offsetof(Group, gpuPlaces) == 0x30 && offsetof(Group, entries) == 0x38 && offsetof(Group, bits) == 0x50 &&
              offsetof(Group, bitWords) == 0x58 && offsetof(Group, mask) == 0x61 && offsetof(Group, layer) == 0x62);
struct GroupList { Group* data; int32_t num; };  // TArrayView

using SceneFn = void* (*)(void* out, GroupList* groups, uint64_t layers, uint64_t slots, uint64_t missSlots, uint64_t callableSlots);

constexpr uint32_t kLayers = 8;                 // more: left alone (the game has 2: base and decals)

struct Count {                                  // one scene
    uint64_t entries = 0, live = 0, cut = 0;    // live: only counted in mode 2
    uint32_t groups = 0, masked = 0, dead = 0, odd = 0, kept = 0;
    bool layersOk = true;
};

SceneFn g_scene = nullptr;
bool g_installed = false;
std::atomic<int> g_mode{0};
std::atomic<const char*> g_refused{nullptr};
struct Sums { uint64_t scenes = 0, entries = 0, live = 0, cut = 0, groups = 0, masked = 0, dead = 0, odd = 0, kept = 0, most = 0; };
SRWLOCK g_lock = SRWLOCK_INIT;
Sums g_sums;                                    // since the last report, under g_lock
int g_seenMode = 0;                             // monitor thread
const char* g_seenRefused = nullptr;

// The far world of the ray traced water (S-153 / S-157). WaterFarTrees (render/far_list.cpp) decides in the scene init task whether a scene
// holds far land at its real height; the far height (render/water_reflection_fog.cpp) must fit to that. Every scene that it did NOT decide
// asks FarWorldScene here, which gives the far height back to the game. With the game's own water none of that is installed: one look at a null pointer.
// Shade() works for the copies of the maintainer's test builds and for the self-test; WaterFarTrees gives its own twins their shadow bit itself.
constexpr char kMaskRead[] = "41 0F B6 40 61 41 0F B6 48 63 45 0F B6 60 60 C1 E1 08 0B C8";  // the upload joins the mask at +61h and the flags at +63h
constexpr uint8_t kFarMask = 0x20, kShadowBit = 0x08;
using FarSceneFn = float (*)();
FarSceneFn g_liftFn = &FarWorldScene;           // cm this scene is lifted, 0 = the game's (self-test: a fake)
std::atomic<int> g_shade{0};
std::atomic<bool> g_shadeBroken{false};
bool g_maskKnown = false;                       // the upload reads the mask where Group has it
std::atomic<uint64_t> s_liftScenes{0}, s_liftFar{0}, s_liftPieces{0}, s_liftShaded{0};
float g_testLifted = 0.f;                       // self-test
int g_testFarAsked = 0;
float TestFarScene() { ++g_testFarAsked; return g_testLifted; }

// The far groups of one scene: counted, and given the shadow bit when asked. (No C++ objects: __try needs a plain frame.)
bool Shade(const GroupList& list, bool write, uint32_t* count, uint64_t* pieces)
{
    __try {
        for (int32_t i = 0; i < list.num; ++i) {
            Group& g = list.data[i];
            if (g.mask != kFarMask) continue;
            ++*count;
            *pieces += g.entries;
            if (write) g.mask = kFarMask | kShadowBit;
        }
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

// The scene init task of render/far_list.cpp (WaterFarTrees) has decided this scene's lift, and has let the shade pass run before it
// added its twins: the scene's hook that follows on this thread leaves FarScene out. Else every 20h twin of ours would become 28h.
thread_local bool t_farDone = false;

float FarScene(GroupList* groups)
{
    const float lifted = g_liftFn();
    if (!(lifted > 0.f) || !groups || groups->num <= 0 || !groups->data || g_shadeBroken.load(std::memory_order_relaxed)) return lifted > 0.f ? lifted : 0.f;
    const bool write = g_shade.load(std::memory_order_relaxed) == 1 && g_maskKnown;
    uint32_t count = 0;
    uint64_t pieces = 0;
    if (!Shade(*groups, write, &count, &pieces)) {
        g_shadeBroken.store(true, std::memory_order_relaxed);
        return lifted;
    }
    s_liftScenes.fetch_add(1, std::memory_order_relaxed);
    s_liftFar.fetch_add(count, std::memory_order_relaxed);
    s_liftPieces.fetch_add(pieces, std::memory_order_relaxed);
    if (write) s_liftShaded.fetch_add(count, std::memory_order_relaxed);
    return lifted;
}


// Whether the group has a bit list that is long enough; odd = it has one that is not.
bool Masked(const Group& g, bool* odd)
{
    *odd = false;
    if (!g.bits || g.bitWords <= 0 || !g.entries || g.gpuPlaces) return false;
    if (static_cast<uint32_t>(g.bitWords) >= (g.entries - 1) / 32 + 1) return true;
    *odd = true;
    return false;
}

// The place of the last live plant + 1, or 0. The bits past the last plant are set by the engine and mean nothing.
uint32_t LiveEnd(const Group& g)
{
    uint32_t w = (g.entries - 1) / 32;
    const uint32_t used = (g.entries - 1) % 32 + 1;
    uint32_t v = g.bits[w] & (used == 32 ? ~0u : (1u << used) - 1);
    while (!v) {
        if (!w) return 0;
        v = g.bits[--w];
    }
    return w * 32 + 32 - static_cast<uint32_t>(std::countl_zero(v));
}
uint32_t Live(const Group& g)
{
    uint32_t n = 0;
    const uint32_t last = (g.entries - 1) / 32, used = (g.entries - 1) % 32 + 1;
    for (uint32_t w = 0; w < last; ++w) n += static_cast<uint32_t>(std::popcount(g.bits[w]));
    return n + static_cast<uint32_t>(std::popcount(g.bits[last] & (used == 32 ? ~0u : (1u << used) - 1)));
}

// Reads the whole scene first; writes only when everything was readable and in order. (No C++ objects: __try needs a plain frame.)
bool Trim(const GroupList& list, uint32_t layers, bool write, Count* c)
{
    __try {
        uint64_t after[kLayers] = {};
        bool had[kLayers] = {};
        if (!layers || layers > kLayers) { c->layersOk = false; return true; }
        for (int32_t i = 0; i < list.num; ++i) {
            const Group& g = list.data[i];
            if (g.layer >= layers) { c->layersOk = false; return true; }
            ++c->groups;
            c->entries += g.entries;
            bool odd;
            uint32_t end = g.entries;
            if (Masked(g, &odd)) {
                ++c->masked;
                end = LiveEnd(g);
                c->dead += end == 0;
                if (!write) c->live += Live(g);
            } else if (!write) c->live += g.entries;
            c->odd += odd;
            c->cut += g.entries - end;
            after[g.layer] += end;
            had[g.layer] = had[g.layer] || g.entries;
        }
        if (c->odd > 8 && c->odd > c->masked) return true;  // not the lists we know: Hook refuses
        for (uint32_t l = 0; l < layers; ++l)
            if (had[l] && !after[l]) { ++c->kept; --c->cut; }
        if (!write || !c->cut) return true;
        for (int32_t i = 0; i < list.num; ++i) {
            Group& g = list.data[i];
            bool odd;
            if (!Masked(g, &odd)) continue;
            uint32_t end = LiveEnd(g);
            if (!end && !after[g.layer]) end = 1, after[g.layer] = 1;  // the layer's first group with entries keeps one
            if (end != g.entries) g.entries = end;
        }
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

void* SceneHook(void* out, GroupList* groups, uint64_t layers, uint64_t slots, uint64_t missSlots, uint64_t callableSlots)
{
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (mode && groups && groups->num > 0 && groups->data && !g_refused.load(std::memory_order_relaxed)) {
        Count c;
        const char* why = nullptr;
        if (!Trim(*groups, static_cast<uint8_t>(layers), mode == 1, &c)) why = "a plant group could not be read";
        else if (!c.layersOk) why = "a scene with other layers than known";
        else if (c.odd > 8 && c.odd > c.masked) why = "the plant groups' bit lists are not as known";
        if (why) g_refused.store(why, std::memory_order_relaxed);
        else {
            AcquireSRWLockExclusive(&g_lock);
            Sums& s = g_sums;
            ++s.scenes;
            s.entries += c.entries; s.live += c.live; s.cut += c.cut;
            s.groups += c.groups; s.masked += c.masked; s.dead += c.dead; s.odd += c.odd; s.kept += c.kept;
            if (c.entries > s.most) s.most = c.entries;
            ReleaseSRWLockExclusive(&g_lock);
        }
    }
    if (!t_farDone) FarScene(groups);           // the far height for this frame (unless render/far_list.cpp has decided it already)
    return g_scene(out, groups, layers, slots, missSlots, callableSlots);
}

struct Sites { uint8_t *prepared = nullptr, *created = nullptr, *function = nullptr; };

const char* Find(const GameModule& game, Sites* out)
{
    Sites s;
    uint8_t* const a = OneMatch(game.text, kPrepared);
    uint8_t* const b = OneMatch(game.text, kCreated);
    if (!a || !b) return "the ray tracing scene's two calls not found";
    s.prepared = a + kPreparedCall;
    s.created = b + kCreatedCall;
    s.function = RipTarget(s.prepared, 1, 5);
    if (s.function != RipTarget(s.created, 1, 5)) return "the ray tracing scene's two calls lead to different functions";
    if (!game.text.Contains(s.function) || !game.text.Contains(s.function + kFunctionSize) || !MatchesAt(s.function, ParsePattern(kFunction)))
        return "the function that counts the scene's entries not as known";
    const Section body{s.function, s.function + kFunctionSize};
    for (const char* const p : {kStride, kPlaces, kGpuPlaces, kEntries, kLayer})
        if (FindAll(body, ParsePattern(p)).empty()) return "a plant group's layout not as known";
    uint8_t* const bits = OneMatch(game.text, kBits);
    if (!bits || !game.text.Contains(bits + kBitsSearch) || !OneMatch({bits, bits + kBitsSearch}, kBitsStored)) return "the plant groups' bit lists not as known";
    *out = s;
    return nullptr;
}

}  // namespace

bool InstallRtDeadTrim(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[%s] %s: RtDeadInstanceTrim unavailable, whole plant groups stay in the ray tracing scene", kTag, why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    Sites s;
    if (const char* const why = Find(game, &s)) return fail(why);
    StubWriter w;
    w.Jump(reinterpret_cast<const void*>(&SceneHook));
    uint8_t* const stub = MakeStub(w);
    uint8_t* const at[2] = {s.prepared, s.created};
    uint8_t before[2][5];
    int written = 0;
    if (stub) {
        g_scene = reinterpret_cast<SceneFn>(s.function);
        for (; written < 2; ++written) {
            memcpy(before[written], at[written], 5);
            if (!PointSite(at[written], 0xE8, stub)) break;
        }
    }
    if (written != 2) {
        while (written-- > 0) WriteCode(at[written], before[written]);
        if (stub) FreeOwnCode(stub);
        return fail("could not write the hooks");
    }
    g_installed = true;
    g_maskKnown = OneMatch(game.text, kMaskRead) != nullptr;
    Log("[%s] installed (off): calls exe+0x%X and exe+0x%X of exe+0x%X", kTag, static_cast<unsigned>(s.prepared - game.base),
        static_cast<unsigned>(s.created - game.base), static_cast<unsigned>(s.function - game.base));
    return true;
}

// Monitor thread, with the periodic statistics (none while the key is 0): means per scene, one scene per rendered frame.
void LogRtDeadTrimStats()
{
    if (!g_installed || !g_seenMode) return;
    AcquireSRWLockExclusive(&g_lock);
    const Sums s = g_sums;
    g_sums = Sums{};
    ReleaseSRWLockExclusive(&g_lock);
    if (!s.scenes) return;                      // no ray tracing scene was made
    const double n = static_cast<double>(s.scenes);
    char live[64] = "";
    if (g_seenMode == 2) snprintf(live, sizeof live, ", %.0f of them live", static_cast<double>(s.live) / n);
    Log("[%s] ray tracing scenes since the last report: %llu, mean %.0f entries (most %llu)%s, %.0f %s; mean %.0f groups, %.0f with a bit list, %.0f of those without a live plant, "
        "%.1f with a short list left alone%s", kTag, s.scenes, static_cast<double>(s.entries) / n, s.most, live, static_cast<double>(s.cut) / n,
        g_seenMode == 2 ? "could be cut (count only)" : "cut", static_cast<double>(s.groups) / n, static_cast<double>(s.masked) / n, static_cast<double>(s.dead) / n,
        static_cast<double>(s.odd) / n, s.kept ? "; one entry kept in a layer that would have been empty" : "");
}

// Monitor thread, every second.
void SetRtDeadTrim(int key)
{
    if (!g_installed) return;
    if (const char* const why = g_refused.load(); why && why != g_seenRefused) {
        g_seenRefused = why;
        Log("[%s] %s: RtDeadInstanceTrim switched itself off until the next start", kTag, why);
    }
    const int mode = key <= 0 ? 0 : key == 2 ? 2 : 1;
    if (mode == g_seenMode) return;
    LogRtDeadTrimStats();                       // what the value until now did
    g_mode.store(mode, std::memory_order_relaxed);
    g_seenMode = mode;
    AcquireSRWLockExclusive(&g_lock);
    g_sums = Sums{};
    ReleaseSRWLockExclusive(&g_lock);
    Log("[%s] RtDeadInstanceTrim=%d: %s", kTag, key, mode == 0 ? "whole plant groups, as the game" : mode == 1 ? "plant groups end after their last live plant" : "count only, nothing is changed");
}

// render/far_list.cpp, scene init task, test 1 of the maintainer's test builds only: the lift for the copies and their shade on the engine's
// own entries (`num` of them, 68h each), before its twins are added. Returns the cm the scene is lifted for them, 0 = the game's.
float FarSceneShadeFirst(void* entries, int32_t num)
{
    GroupList list{static_cast<Group*>(entries), num};
    return FarScene(&list);
}
// ... and around the engine's function it calls afterwards: the scene's hook on this thread does not ask a second time.
void FarSceneDone(bool done) { t_farDone = done; }

// ---- self-test ----
const char* RtDeadTrimFind(const GameModule& game, uint32_t rva[3])
{
    Sites s;
    if (const char* const why = Find(game, &s)) return why;
    rva[0] = static_cast<uint32_t>(s.prepared - game.base);
    rva[1] = static_cast<uint32_t>(s.created - game.base);
    rva[2] = static_cast<uint32_t>(s.function - game.base);
    return nullptr;
}

namespace {
int g_testScenes = 0;
uint64_t g_testArgs[5] = {};
void* TestScene(void* out, GroupList*, uint64_t layers, uint64_t slots, uint64_t missSlots, uint64_t callableSlots)
{
    ++g_testScenes;
    const uint64_t a[5] = {layers, slots, missSlots, callableSlots, 0};
    memcpy(g_testArgs, a, sizeof a);
    return out;
}
}  // namespace

const char* RtDeadTrimTestRun()                 // nullptr = all good, else the failing case
{
    const auto keep = g_scene;
    g_scene = &TestScene;
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };
    constexpr int kMax = 64;
    static Group groups[kMax], copy[kMax];
    static uint32_t bits[kMax][16];
    GroupList list{groups, 0};
    const auto reset = [&](int mode) {
        memset(groups, 0, sizeof groups);
        memset(bits, 0, sizeof bits);
        list.num = 0;
        g_sums = Sums{};
        g_refused = nullptr;
        g_mode = mode;
        g_testScenes = 0;
    };
    const auto add = [&](uint32_t entries, bool masked, uint8_t layer = 0) -> Group& {
        Group& g = groups[list.num];
        memset(&g, 0xC5, sizeof g);
        g.gpuPlaces = nullptr;
        g.entries = entries;
        g.layer = layer;
        g.bits = masked ? bits[list.num] : nullptr;
        g.bitWords = masked ? static_cast<int32_t>((entries + 31) / 32) : 0;
        if (masked && entries % 32) bits[list.num][entries / 32] = ~0u << (entries % 32);  // as the engine: the bits past the last plant are set
        ++list.num;
        return g;
    };
    const auto live = [&](int g, uint32_t plant) { bits[g][plant / 32] |= 1u << (plant % 32); };
    int out = 0;
    const auto run = [&](uint64_t layers = 1) { return SceneHook(&out, &list, 0xFFFFFF00 | layers, 2, 3, 4) == &out; };

    // every length and every last live plant against a plain loop
    for (uint32_t n = 1; n <= 100; ++n)
        for (uint32_t last = 0; last <= n; ++last) {
            reset(1);
            add(5, false);                      // keeps the layer from being empty
            Group& g = add(n, true);
            if (last) live(1, last - 1);
            if (last > 3) live(1, last / 2), live(1, 0);
            run();
            ck(g.entries == last && groups[0].entries == 5, "rtdead: a group ends after its last live plant");
        }
    // only the number of entries changes, and only in groups with a bit list
    reset(1);
    add(1, false);
    add(200, true); live(1, 70);
    add(64, true);                              // dead
    add(64, true); live(3, 63);                 // full
    add(90, true); live(4, 10); groups[4].gpuPlaces = &out;  // places from the graphics card
    add(90, true); live(5, 10); groups[5].bitWords = 2;      // a list that is too short
    add(90, true); live(6, 10); groups[6].bitWords = 4;      // ... longer than needed
    add(40, true); groups[7].bits = groups[1].bits; groups[7].entries = 200; groups[7].bitWords = 7;  // the decal copy: the same list
    memcpy(copy, groups, sizeof copy);
    static uint32_t bitsBefore[kMax][16];
    memcpy(bitsBefore, bits, sizeof bits);
    ck(run() && g_testScenes == 1 && g_testArgs[0] == 0xFFFFFF01 && g_testArgs[1] == 2 && g_testArgs[2] == 3 && g_testArgs[3] == 4, "rtdead: the engine's function gets its own arguments");
    const uint32_t want[8] = {1, 71, 0, 64, 90, 90, 11, 71};
    for (int i = 0; i < 8; ++i) {
        ck(groups[i].entries == want[i], "rtdead: single objects, card-placed groups and short lists stay; decal copies are cut alike");
        copy[i].entries = groups[i].entries;
    }
    ck(!memcmp(copy, groups, sizeof copy) && !memcmp(bitsBefore, bits, sizeof bits), "rtdead: nothing but the number of entries is written");
    ck(g_sums.scenes == 1 && g_sums.entries == 1 + 200 + 64 + 64 + 270 + 200 && g_sums.cut == 129 + 64 + 79 + 129 && g_sums.dead == 1 && g_sums.odd == 1 && g_sums.masked == 5 && !g_refused, "rtdead: counted");
    // the same array again
    memcpy(copy, groups, sizeof copy);
    run();
    ck(!memcmp(copy, groups, sizeof copy) && !g_refused, "rtdead: a second call changes nothing more");
    // count only
    reset(2);
    add(1, false);
    add(200, true); live(1, 70); live(1, 3);
    add(64, true);
    memcpy(copy, groups, sizeof copy);
    run();
    ck(!memcmp(copy, groups, sizeof copy) && g_sums.entries == 265 && g_sums.live == 3 && g_sums.cut == 129 + 64 && g_sums.dead == 1, "rtdead: 2 counts and changes nothing");
    reset(0);
    add(200, true);
    run();
    ck(groups[0].entries == 200 && g_sums.scenes == 0 && g_testScenes == 1, "rtdead: 0 does nothing");
    // never an empty scene, layer by layer
    reset(1);
    add(200, true); add(64, true); add(33, true);
    run();
    ck(groups[0].entries == 1 && groups[1].entries == 0 && groups[2].entries == 0 && g_sums.kept == 1 && g_sums.cut == 296 && !(groups[0].bits[0] & 1), "rtdead: nothing live: one dead entry stays");
    memcpy(copy, groups, sizeof copy);
    run();
    ck(!memcmp(copy, groups, sizeof copy), "rtdead: ... also when asked twice");
    reset(1);
    add(200, true, 0); live(0, 9); add(64, true, 1); add(33, true, 1); add(7, true, 2); live(3, 6);
    run(4);
    ck(groups[0].entries == 10 && groups[1].entries == 1 && groups[2].entries == 0 && groups[3].entries == 7 && g_sums.kept == 1, "rtdead: ... in every layer, a layer without groups is fine");
    reset(1);
    run();
    ck(g_testScenes == 1 && g_sums.scenes == 0, "rtdead: no groups at all: the engine's own way");
    // what switches it off, with nothing changed
    const auto refused = [&](uint64_t layers, const char* what) {
        memcpy(copy, groups, sizeof copy);
        run(layers);
        ck(!memcmp(copy, groups, sizeof copy) && g_refused && g_testScenes == 1, what);
    };
    reset(1); add(200, true); add(5, true, 3); refused(2, "rtdead: a layer that does not exist: refused, nothing cut");
    reset(1); add(200, true); refused(0, "rtdead: no layers: refused");
    reset(1); add(200, true); refused(9, "rtdead: more layers than known: refused");
    reset(1); add(200, true); add(90, true); groups[1].bits = reinterpret_cast<const uint32_t*>(uintptr_t{0x1000}); refused(1, "rtdead: an unreadable list: refused, nothing cut");
    reset(1); add(200, true);
    for (int i = 0; i < 9; ++i) { add(90, true); groups[i + 1].bitWords = 2; }
    refused(1, "rtdead: mostly unknown lists: refused, nothing cut");
    reset(0);
    g_scene = keep;
    return bad;
}


// self-test of render/far_list.cpp: the scene's hook as the engine's function would reach it, with this key's value, a made-up lift and
// the copies' shade as given; the engine's function behind it is a fake. Returns whether the hook asked for the lift itself.
bool RtDeadTrimTestScene(void* entries, int32_t* num, int trim, int shade, float lifted)
{
    const auto keepScene = g_scene;
    const auto keepFar = g_liftFn;
    const bool keepKnown = g_maskKnown;
    const int keepMode = g_mode.load(), keepShade = g_shade.load();
    g_scene = &TestScene;
    g_liftFn = &TestFarScene;
    g_maskKnown = true;
    g_mode = trim;
    g_shade = shade;
    g_testLifted = lifted;
    g_testFarAsked = 0;
    GroupList list{static_cast<Group*>(entries), *num};
    int out = 0;
    SceneHook(&out, &list, 2, 2, 3, 4);
    const bool asked = g_testFarAsked != 0;
    g_scene = keepScene;
    g_liftFn = keepFar;
    g_maskKnown = keepKnown;
    g_mode = keepMode;
    g_shade = keepShade;
    g_refused = nullptr;
    g_shadeBroken = false;
    g_sums = Sums{};
    s_liftScenes = s_liftFar = s_liftPieces = s_liftShaded = 0;
    return asked;
}

// Installs on Game() (the self-test's mapped exe), checks where the calls lead, puts the bytes back.
const char* RtDeadTrimTestInstall()
{
    Sites s;
    if (const char* const why = Find(Game(), &s)) return why;
    uint8_t* const at[2] = {s.prepared, s.created};
    uint8_t before[2][5];
    for (int i = 0; i < 2; ++i) memcpy(before[i], at[i], 5);
    const char* bad = InstallRtDeadTrim(false) ? "rtdead: installed although the game runs already" : nullptr;
    for (int i = 0; i < 2 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "rtdead: bytes changed by a refused install";
    if (!bad && !InstallRtDeadTrim(true)) bad = "rtdead: install failed";
    for (int i = 0; i < 2 && !bad; ++i) {
        const uint8_t* const stub = RipTarget(at[i], 1, 5);
        const void* target;
        if (at[i][0] != 0xE8 || !IsOwnCode(stub)) { bad = "rtdead: a call does not lead to its hook"; break; }
        memcpy(&target, stub + 6, 8);
        if (target != reinterpret_cast<const void*>(&SceneHook)) bad = "rtdead: a stub does not lead to its hook";
    }
    if (!bad && g_mode != 0) bad = "rtdead: installed but not off";
    if (!bad) {
        for (const int key : {1, 2, 7, 0, -1}) {
            SetRtDeadTrim(key);
            if (g_mode != (key <= 0 ? 0 : key == 2 ? 2 : 1)) bad = "rtdead: the key's values";
        }
    }
    SetRtDeadTrim(0);
    for (int i = 0; i < 2; ++i) WriteCode(at[i], before[i]);
    for (int i = 0; i < 2 && !bad; ++i)
        if (memcmp(at[i], before[i], 5)) bad = "rtdead: bytes not put back";
    g_installed = false;
    return bad;
}

}  // namespace opf
