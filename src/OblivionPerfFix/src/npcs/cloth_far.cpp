// ClothBuildFar ([Fixes] ClothBuildFar=1; goblin 2026-12-24, S-005): the old mesh cloth of a far character is not built inside
// its creation but later, one piece a frame, when there is room for it.
//
// Found (play of 2026-12-24, the big bridge; earlier plays the same): a character's skeletal mesh components with clothing data
// (USkeletalMeshComponent's own cloth, not the Chaos cloth components of ClothBuildDefer) build it when they register:
// OnRegister ends in RecreateClothingActors, which makes the simulation and all of its levels on the game thread (a goblin
// shaman: body about 6-7 ms, helmet and cape together about 5-8; differences between forms in the play logs, no piece was timed
// alone). All pieces fall into the frame of the create, at 100 m and more, where the cloth's own level rule leaves it switched off.
//
// The rule (menus/unfreeze_cloth_walk.cpp's entry hook on RecreateClothingActors asks here before every call):
//   held (the call is not passed on) when it is the component's first build (no simulation) and its mesh has clothing data; it
//     comes inside a character create or a CreateAhead build; the world runs and NpcCreationPacing may hold work back; the
//     character is farther from the player than 60 m (times the component's scale when that is above 1); not a spare of CreateAhead
//     built with room for its cloth too (create_ahead.cpp: a create next to the player may take it). Its state is then the
//     one the game has before the first call: no simulation, which every reader tests for (cloth tick, bounds, write-back,
//     OnUnregister). At most 64 at once; more: built as the game does.
//   built later, once per frame at NpcCreationPacing's frame end (after the frame cap's wait, before CreateAhead's step, whose
//     one piece of work it then was), by the game's own function with the component's state of that moment:
//       shown  drawn on screen in the last 3 frames, with a size on screen measured since the hold, at a level of detail whose
//              cloth level exists: all its owner's pieces, now. The size is what tells a normal draw from ray tracing: within
//              r.RayTracing.DynamicGeometryLastRenderTimeUpdateDistance (50 m) of the camera ray tracing sets the on-screen time
//              too (UE 5.3 DeferredShadingRenderer.cpp), also off screen or behind a hill, but only the normal draw (and shadow
//              gathering, for the same view) measures the size and picks the level (UpdateMinDesiredLODLevel). A character never
//              drawn that way keeps size 0 and level 0, which reads as "the finest"; it waits for room like any other
//       jump   nearer than 30 m and beyond 60 m the frame before (a teleport; a spare taken by a near create, checked right after
//              the create): all, now
//       force  nearer than 30 m: one a frame, no room asked
//       room   between 30 and 60 m: one a frame when the largest work of the last 4 frames + the piece's cost stays within 18 ms
//              (22 ms nearer than 45 m); no frame cap: one a frame
//     Beyond 60 m it waits. Nothing is built in a menu, a loading screen or a fast travel.
//   A later call for a held component (another mesh, the walk at a menu's close) leaves it held while it is beyond 30 m and
//     builds it as the game does when it is nearer. A component that is gone or not registered any more is forgotten.
// The cloth starts from the pose of its build, as in the game: a new simulation resets on its first step.
//
// Sites (build 19115871, each found by pattern; else not available, one log line): the cloth level rule is read from the two
// GetLODIndex getters exe+0x53AF740 / exe+0x53AF790 (component PredictedLODLevel +0x7B0; asset LodMap +0xB0 / +0xB8, LodData count
// +0xA8), the size on screen (MaxDistanceFactor +0x7B4) from UpdateLODStatus_Internal exe+0x3090D30, the engine's
// only writer of it, LastRenderTimeOnScreen from WasRecentlyRendered (npc_pacing.cpp), MarkRenderTransformDirty from cloth_defer.cpp.
#include "common.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace opf {
namespace {
// mov r8,[rcx+Asset]; mov eax,-1; test r8,r8; je; mov rdx,[rcx+Comp]; test rdx,rdx; je; movsxd rcx,[rdx+Predicted]; test ecx,ecx;
// js; cmp ecx,[r8+LodMapNum]; jge; mov rdx,rcx; mov rcx,[r8+LodMap]; mov r9d,[rcx+rdx*4]; test r9d,r9d; js; cmp r9d,[r8+LodDataNum];
// cmovl eax,r9d; ret
constexpr char kLevelRule[] =
    "4C 8B 41 ?? B8 FF FF FF FF 4D 85 C0 74 3B 48 8B 51 ?? 48 85 D2 74 32 48 63 8A ?? ?? 00 00 85 C9 78 27 41 3B 88 ?? ?? 00 00 "
    "7D 1E 48 8B D1 49 8B 88 ?? ?? 00 00 44 8B 0C 91 45 85 C9 78 0B 45 3B 88 ?? ?? 00 00 41 0F 4C C1 C3";
constexpr size_t kLevelPredicted = 26, kLevelMapNum = 37, kLevelMap = 49, kLevelNum = 65;
// UpdateLODStatus_Internal: test rcx,rcx (the mesh object); je; mov eax,[rcx+its size]; mov [rdi+MaxDistanceFactor],eax;
// mov eax,[rdi+ForcedLodModel]; test eax,eax; jle; dec eax
constexpr char kDrawnSize[] = "48 85 C9 74 09 8B 41 ?? 89 87 ?? ?? 00 00 8B 87 ?? ?? 00 00 85 C0 7E ?? FF C8";
constexpr size_t kSizeAt = 10, kForcedAt = 16;

constexpr double kHoldCm = 6000.0, kForceCm = 3000.0;  // 60 m, 30 m
constexpr double kRoomFarMs = 18.0, kRoomNearMs = 22.0;  // between them: the outer half, the inner half (a slower cap: its period)
constexpr double kPieceFirstMs = 8.0;                  // a mesh whose cloth was never timed
constexpr int kMaxHeld = 64, kMaxCost = 64, kHist = 4, kDraws = 3;
constexpr double kGapS = 1.0;                          // no step for this long: the work history starts anew

enum Why { kRoom, kForce, kShown, kJump, kWalk, kOff, kWhys };

struct Held {
    uint64_t weak;
    uint8_t* comp;        // compared with the weak pointer's object
    const uint8_t* owner; // compared only
    const uint8_t* mesh;  // compared only (its cost)
    double heldS;
    double dist, limit;   // the last distance; the last factor of the two lines (the scale, at least 1)
    bool wasFar;          // at the last look: beyond the 60 m line
    float lastDrawn;
    float size0;          // its size on screen when it was held (or when its mesh was changed): the same value = not drawn since
    int draws, missed;
    bool rtOnly;          // counted: 3 on-screen times, no size measured
};
struct Cost {
    const uint8_t* mesh;
    float ms[kHist];
    int n, at;
};
struct State {
    ClothFarEnv env{};
    ClothFarSites s{};
    bool ready = false;
    const ClothFarFakes* fakes = nullptr;
    std::atomic<int> key{0};
    std::atomic<bool> labLog{false}, labAny{false};
    Held held[kMaxHeld]{};
    int n = 0;
    int createDepth = 0;
    Cost cost[kMaxCost]{};
    int nCost = 0, costNext = 0;
    double hookMs = 0.0;       // all builds passed on to the game, ms (CreateAhead takes them out of a form's cost)
    // the work of the last frames without our own
    double callS = 0.0, callMs = 0.0;
    float work[kHist]{};
    int nWork = 0, workAt = 0;
    bool built = false;        // the last step built: the frame now ending carried it
    std::atomic<int> nHeld{0};
    std::atomic<uint64_t> holds{0}, built_[kWhys]{}, gone{0}, full{0}, outside{0}, outsideUs{0}, after22{0}, afterMaxUs{0};
    std::atomic<uint64_t> rtOnly{0};
} g;

template <typename T> T Rd(const uint8_t* p, size_t off)
{
    T v{};
    __try { memcpy(&v, p + off, sizeof v); } __except (EXCEPTION_EXECUTE_HANDLER) { v = T{}; }
    return v;
}
uint32_t Disp32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
double NowS()
{
    if (g.fakes) return *g.fakes->clockS;
    static const double inv = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1.0 / static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * inv;
}
bool OnGt() { return g.fakes || NpcPacingOnGameThread(); }
int PacingState() { return g.fakes ? *g.fakes->pacing : NpcPacingState(); }  // 0 off, 1 on, 2 on and this frame may hold work back
// inside a build of CreateAhead: 1 = its cloth may wait, 2 = a spare that keeps it
int Ahead() { return g.fakes && g.fakes->building ? *g.fakes->building : CreateAheadBuilding(); }
bool Playing()
{
    if (g.fakes) return *g.fakes->freeze == 0;
    int32_t named = 0, mode = 0;
    return ReadMenuFreeze(&named, &mode) && named == 0 && mode == 0;
}
double CapMs() { return g.fakes ? *g.fakes->capMs : NpcPacingCapPeriodUs() / 1000.0; }
bool ActorPos(const uint8_t* a, double* p) { return a && (g.fakes ? g.fakes->actorPos(a, p) : NpcPacingActorPos(a, p, p + 1, p + 2)); }
bool PlayerPos(double* p)
{
    if (!g.fakes) return NpcPacingPlayerPos(p, p + 1, p + 2);
    memcpy(p, g.fakes->player, 3 * sizeof(double));
    return true;
}

// The distance from the player to the component's owner (its own transform is not set yet while it registers); the owner's place
// not known: the component's. false: not known.
bool Distance(const uint8_t* comp, double* out)
{
    double a[3], p[3];
    if (!PlayerPos(p)) return false;
    if (!ActorPos(Rd<const uint8_t*>(comp, g.env.ownerOff), a))
        for (int i = 0; i < 3; ++i) a[i] = Rd<double>(comp, g.env.xfOff + 0x20 + 8 * static_cast<size_t>(i));
    const double d = std::sqrt((a[0] - p[0]) * (a[0] - p[0]) + (a[1] - p[1]) * (a[1] - p[1]) + (a[2] - p[2]) * (a[2] - p[2]));
    if (!std::isfinite(d)) return false;
    *out = d;
    return true;
}
double Scale(const uint8_t* comp)  // the largest axis of its world scale, at least 1
{
    double m = 1.0;
    for (int i = 0; i < 3; ++i) {
        const double s = std::fabs(Rd<double>(comp, g.env.xfOff + 0x40 + 8 * static_cast<size_t>(i)));
        if (std::isfinite(s) && s < 1000.0) m = std::max(m, s);
    }
    return m;
}
float Drawn(const uint8_t* comp) { return Rd<float>(comp, g.s.lastOnScreenOff); }
float Size(const uint8_t* comp) { return Rd<float>(comp, g.s.sizeOff); }  // 0 until a normal draw measured it
void NotDrawnYet(Held& h, const uint8_t* comp)
{
    h.lastDrawn = Drawn(comp);
    h.size0 = Size(comp);
    h.draws = h.missed = 0;
}

// The game would make cloth actors in a call now (RecreateClothingActors' own tests)
bool WouldBuild(const uint8_t* comp)
{
    if (!(Rd<uint8_t>(comp, g.env.regFlagOff) & 1) || !(Rd<uint8_t>(comp, g.env.allowOff) & 2)) return false;
    const uint8_t* const w = Rd<const uint8_t*>(comp, g.env.worldOff);
    return w && (Rd<uint8_t>(w, g.env.bitOff) & g.env.bitMask) && Rd<void*>(w, g.env.sceneOff);
}
// The engine's own cloth level rule: true = one of the mesh's clothing assets has a cloth level for the component's current level
// of detail (GetLODIndex >= 0), so its cloth would move
bool ClothLevelValid(uint8_t* comp)
{
    uint8_t* const mesh = g.env.getMesh(comp);
    if (!mesh) return false;
    const uint8_t* const arr = Rd<const uint8_t*>(mesh, g.env.numOff - 8);
    const int32_t num = std::min(Rd<int32_t>(mesh, g.env.numOff), 64);
    const int32_t lod = Rd<int32_t>(comp, g.s.predictedOff);
    if (!arr || lod < 0) return false;
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* const a = Rd<const uint8_t*>(arr, 8 * static_cast<size_t>(i));
        if (!a || lod >= Rd<int32_t>(a, g.s.mapNumOff)) continue;
        const uint8_t* const map = Rd<const uint8_t*>(a, g.s.mapOff);
        const int32_t level = map ? Rd<int32_t>(map, 4 * static_cast<size_t>(lod)) : -1;
        if (level >= 0 && level < Rd<int32_t>(a, g.s.lodNumOff)) return true;
    }
    return false;
}

void NoteCost(const uint8_t* mesh, double ms)
{
    if (!mesh) return;
    Cost* c = nullptr;
    for (int i = 0; i < g.nCost && !c; ++i)
        if (g.cost[i].mesh == mesh) c = &g.cost[i];
    if (!c) {
        c = &g.cost[g.nCost < kMaxCost ? g.nCost++ : (g.costNext = (g.costNext + 1) % kMaxCost)];
        *c = {};
        c->mesh = mesh;
    }
    c->ms[c->at] = static_cast<float>(ms);
    c->at = (c->at + 1) % kHist;
    if (c->n < kHist) ++c->n;
}
double CostMs(const uint8_t* mesh)
{
    for (int i = 0; i < g.nCost; ++i)
        if (g.cost[i].mesh == mesh) {
            float m = 0.0f;
            for (int k = 0; k < g.cost[i].n; ++k) m = std::max(m, g.cost[i].ms[k]);
            return m;
        }
    return kPieceFirstMs;
}
double WorkMs(uint64_t sleepUs)
{
    if (!g.nWork) return std::max(0.0, CapMs() - static_cast<double>(sleepUs) / 1000.0);
    float m = 0.0f;
    for (int i = 0; i < g.nWork; ++i) m = std::max(m, g.work[i]);
    return m;
}

int Find(const uint8_t* comp)
{
    for (int i = 0; i < g.n; ++i)
        if (g.held[i].comp == comp) return i;
    return -1;
}
void Forget(int i)
{
    g.held[i] = g.held[--g.n];
    g.nHeld.store(g.n, std::memory_order_relaxed);
}

inline void LogBuild(const Held&, Why, double, double) {}

// One look at entry i: false = it is gone (or needs no build any more) and was forgotten
bool Look(int i)
{
    Held& h = g.held[i];
    uint8_t* const c = g.env.getWeak(&h.weak);
    bool keep = c && c == h.comp && (Rd<uint8_t>(c, g.env.regFlagOff) & 1) && !Rd<void*>(c, g.env.simOff);
    if (keep) {
        const uint8_t* const mesh = g.env.getMesh(c);
        keep = mesh && Rd<int32_t>(mesh, g.env.numOff) > 0;
        if (mesh != h.mesh) NotDrawnYet(h, c);  // another mesh: the game set its level back to 0 and kept the old size
        h.mesh = mesh;
    }
    if (!keep) {
        g.gone.fetch_add(1, std::memory_order_relaxed);
        Forget(i);
        return false;
    }
    h.owner = Rd<const uint8_t*>(c, g.env.ownerOff);
    h.limit = Scale(c);
    if (!Distance(c, &h.dist)) h.dist = 0.0;  // not known: as near
    return true;
}

// Builds entry i by the game's own function and forgets it; its ms
double BuildAt(int i, Why why, double work)
{
    const Held h = g.held[i];
    Forget(i);
    const double t0 = NowS();
    g.env.build(h.comp);
    const double ms = (NowS() - t0) * 1000.0;
    // a transform update at the frame's end hands the renderer the bounds that now include the cloth, as after a registration
    // with the cloth built
    if (g.s.mark) reinterpret_cast<void (*)(uint8_t*)>(g.s.mark)(h.comp);
    if (Rd<void*>(h.comp, g.env.simOff)) NoteCost(h.mesh, ms);
    g.built_[why].fetch_add(1, std::memory_order_relaxed);
    LogBuild(h, why, ms, work);
    return ms;
}

void DropHistory()
{
    g.callS = g.callMs = 0.0;
    g.nWork = g.workAt = 0;
    g.built = false;
}
void Track(double now, uint64_t sleepUs)
{
    const double ours = g.callMs + (g.fakes ? 0.0 : CreateAheadCallBuildMs());  // both ran in the last call, inside this frame
    if (g.callS > 0.0 && now - g.callS < kGapS) {
        const double all = std::max(0.0, (now - g.callS) * 1000.0 - static_cast<double>(sleepUs) / 1000.0);
        g.work[g.workAt] = static_cast<float>(std::max(0.0, all - ours));
        g.workAt = (g.workAt + 1) % kHist;
        if (g.nWork < kHist) ++g.nWork;
        if (g.built) {
            const uint64_t us = static_cast<uint64_t>(all * 1000.0);
            if (us > g.afterMaxUs.load(std::memory_order_relaxed)) g.afterMaxUs.store(us, std::memory_order_relaxed);
            if (us >= 22000) g.after22.fetch_add(1, std::memory_order_relaxed);
        }
    } else {
        g.nWork = g.workAt = 0;
    }
    g.callS = now;
    g.callMs = 0.0;
    g.built = false;
}
}  // namespace

bool ClothFarLocate(const GameModule& game, ClothFarSites* out, const char** why)
{
    *out = {};
    const auto hits = FindAll(game.text, ParsePattern(kLevelRule));
    if (hits.empty() || hits.size() > 2) {
        *why = "the cloth level rule was not found";
        return false;
    }
    out->levelFn = hits[0];
    out->predictedOff = Disp32(hits[0] + kLevelPredicted);
    out->mapNumOff = Disp32(hits[0] + kLevelMapNum);
    out->mapOff = Disp32(hits[0] + kLevelMap);
    out->lodNumOff = Disp32(hits[0] + kLevelNum);
    for (const uint8_t* h : hits)
        if (Disp32(h + kLevelPredicted) != out->predictedOff || Disp32(h + kLevelMapNum) != out->mapNumOff ||
            Disp32(h + kLevelMap) != out->mapOff || Disp32(h + kLevelNum) != out->lodNumOff) {
            *why = "the two cloth level rules differ";
            return false;
        }
    const auto size = FindAll(game.text, ParsePattern(kDrawnSize));
    if (size.size() == 1) out->sizeOff = Disp32(size[0] + kSizeAt);
    // the class: ForcedLodModel, MinLodModel, PredictedLODLevel, MaxDistanceFactor, 4 bytes each
    if (size.size() != 1 || out->sizeOff != out->predictedOff + 4 || Disp32(size[0] + kForcedAt) + 8 != out->predictedOff) {
        *why = "the component's size on screen was not found";
        return false;
    }
    if (out->mapNumOff != out->mapOff + 8 || out->predictedOff % 4 || out->lodNumOff % 4) {
        *why = "the cloth level rule's layout was not recognised";
        return false;
    }
    out->lastOnScreenOff = FindLastRenderTimeOnScreen(game);
    if (!out->lastOnScreenOff) {
        *why = "the component's render time was not found";
        return false;
    }
    out->mark = FindMarkRenderTransformDirty(game);
    if (!out->mark) {
        *why = "MarkRenderTransformDirty was not found";
        return false;
    }
    return true;
}

bool ClothFarInstall(const ClothFarEnv& env)
{
    const GameModule& game = Game();
    const char* why = "";
    ClothFarSites s;
    if (!env.worldOff || !env.xfOff || !env.ownerOff) why = "RecreateClothingActors' own tests were not read";
    else if (ClothFarLocate(game, &s, &why)) {
        g.env = env;
        g.s = s;
        g.ready = true;
        Log("[clothfar] ready: cloth level rule exe+0x%X (predicted level +0x%X, level map +0x%X, levels +0x%X), last drawn +0x%X, "
            "size on screen +0x%X, MarkRenderTransformDirty exe+0x%X",
            static_cast<unsigned>(s.levelFn - game.base), s.predictedOff, s.mapOff, s.lodNumOff, s.lastOnScreenOff, s.sizeOff,
            static_cast<unsigned>(s.mark - game.base));
        return true;
    }
    Log("[clothfar] %s: ClothBuildFar not available", why);
    return false;
}

void SetClothBuildFar(int on)
{
    const int v = on ? 1 : 0;
    if (g.key.exchange(v) == v) return;
    if (v && !g.ready)
        Log("[clothfar] ClothBuildFar 1: not available (see above), or a restart is needed: UnfreezeClothSkip, UnfreezeClothCarry and "
            "this key were all 0 when the game started");
    else
        Log("[clothfar] ClothBuildFar %d%s", v, v ? "" : ": nothing more is held; what is held is built one piece a frame");
}
bool ClothFarOn() { return g.ready && g.key.load(std::memory_order_relaxed) != 0; }
double ClothFarCreateBuildMs() { return g.hookMs; }

// RecreateClothingActors' entry hook, before the game's function. legacy: the component has a cloth simulation or its mesh has
// clothing data. true = held: the call is not passed on.
bool ClothFarHold(uint8_t* comp, bool legacy)
{
    if (!g.ready || (!g.n && !g.key.load(std::memory_order_relaxed)) || !OnGt()) return false;
    const bool on = g.key.load(std::memory_order_relaxed) != 0;
    int i = Find(comp);
    if (i >= 0 && g.env.getWeak(&g.held[i].weak) != comp) {  // another object at a dead one's address
        g.gone.fetch_add(1, std::memory_order_relaxed);
        Forget(i);
        i = -1;
    }
    if (!legacy || Rd<void*>(comp, g.env.simOff)) {
        if (i >= 0) {  // its mesh has no cloth any more
            g.gone.fetch_add(1, std::memory_order_relaxed);
            Forget(i);
        }
        return false;
    }
    double dist = 0.0;
    const bool known = Distance(comp, &dist);
    const double scale = Scale(comp);
    if (i >= 0) {
        // still far: stays held (the walk at a menu's close, another mesh). The key off too: ClothFarFrame builds it, one piece a frame
        // (built here, the walk would make every held piece in one frame)
        if (known && dist > kForceCm * scale) return true;
        const Held h = g.held[i];
        Forget(i);
        g.built_[kWalk].fetch_add(1, std::memory_order_relaxed);
        LogBuild(h, kWalk, 0.0, 0.0);
        return false;
    }
    if (!on || !known || PacingState() != 2 || !Playing() || !WouldBuild(comp)) return false;
    if (dist <= kHoldCm * scale && !g.labAny.load(std::memory_order_relaxed)) return false;
    const int ahead = Ahead();
    if (ahead == 2 || (!g.createDepth && !ahead)) return false;
    if (g.n == kMaxHeld) {
        g.full.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    Held h{};
    g.env.makeWeak(&h.weak, comp);
    if (!h.weak) return false;
    h.comp = comp;
    h.owner = Rd<const uint8_t*>(comp, g.env.ownerOff);
    h.mesh = g.env.getMesh(comp);
    h.heldS = NowS();
    h.dist = dist;
    h.limit = scale;
    h.wasFar = dist > kHoldCm * scale;
    NotDrawnYet(h, comp);
    g.held[g.n++] = h;
    g.nHeld.store(g.n, std::memory_order_relaxed);
    g.holds.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// ... after the game's function ran for a component with cloth: its time. first: it had no simulation before.
void ClothFarBuilt(uint8_t* comp, bool first, double ms)
{
    if (!g.ready || !OnGt() || !Rd<void*>(comp, g.env.simOff)) return;
    g.hookMs += ms;
    NoteCost(g.env.getMesh(comp), ms);
    if (!first || !g.key.load(std::memory_order_relaxed) || g.createDepth || Ahead()) return;
    double d = 0.0;
    if (!Playing() || !Distance(comp, &d) || d <= kHoldCm * Scale(comp)) return;
    g.outside.fetch_add(1, std::memory_order_relaxed);
    g.outsideUs.fetch_add(static_cast<uint64_t>(ms * 1000.0), std::memory_order_relaxed);
}

void ClothFarCreateBegin() { ++g.createDepth; }
// Right after a create: a piece that stood beyond the 60 m line and is now nearer than 30 m (the create took a spare, or its place
// was not set while it registered) is built in this frame, as the game does.
void ClothFarCreateEnd()
{
    if (g.createDepth > 0) --g.createDepth;
    if (!g.ready || !g.n || g.createDepth || !OnGt() || !Playing()) return;
    for (int i = 0; i < g.n;) {
        if (!Look(i)) continue;
        if (g.held[i].wasFar && g.held[i].dist < kForceCm * g.held[i].limit && WouldBuild(g.held[i].comp)) BuildAt(i, kJump, 0.0);
        else ++i;
    }
}

// npc_pacing.cpp's frame-end hook, game thread, after the cap's wait and before CreateAheadFrame. Returns the time it took to
// build (ms); *piece: it built something, this frame's one piece of our work.
double ClothFarFrame(uint64_t sleepUs, bool travel, bool* piece)
{
    *piece = false;
    if (!g.ready || !OnGt()) return 0.0;
    const bool on = g.key.load(std::memory_order_relaxed) != 0 && PacingState() != 0;
    if ((!on && !g.n) || travel || !Playing()) {
        DropHistory();
        return 0.0;
    }
    const double now = NowS();
    Track(now, sleepUs);
    if (!g.n) return 0.0;
    const double work = WorkMs(sleepUs);
    const uint8_t* shown[kMaxHeld];
    int nShown = 0;
    for (int i = 0; i < g.n;) {
        if (!Look(i)) continue;
        Held& h = g.held[i++];
        const float t = Drawn(h.comp);
        if (t != h.lastDrawn) {
            h.lastDrawn = t;
            h.missed = 0;
            if (h.draws < kDraws) ++h.draws;
        } else if (++h.missed > 1) {  // one look without a new time is let pass (the render thread writes it)
            h.draws = 0;
        }
        if (h.draws < kDraws) continue;
        if (Size(h.comp) == h.size0) {  // ray tracing alone set the time: no normal draw, so its level says nothing
            if (!h.rtOnly) g.rtOnly.fetch_add(1, std::memory_order_relaxed);
            h.rtOnly = true;
        } else if (ClothLevelValid(h.comp)) {
            shown[nShown++] = h.owner ? h.owner : h.comp;
        }
    }
    double ms = 0.0;
    int builds = 0;
    for (int i = 0; i < g.n;) {  // what may not wait: all of it now
        Held& h = g.held[i];
        const bool jump = h.wasFar && h.dist < kForceCm * h.limit;
        bool seen = false;
        for (int k = 0; k < nShown && !seen; ++k) seen = shown[k] == (h.owner ? h.owner : h.comp);
        h.wasFar = h.dist > kHoldCm * h.limit;
        if ((!jump && !seen) || !WouldBuild(h.comp)) {
            ++i;
            continue;
        }
        ms += BuildAt(i, seen ? kShown : kJump, work);
        ++builds;
    }
    if (!builds) {  // else the nearest that must come, or has room
        const double cap = CapMs();
        int best = -1;
        Why why = kRoom;
        for (int i = 0; i < g.n; ++i) {
            const Held& h = g.held[i];
            const double d = h.dist / h.limit;
            if ((best >= 0 && d >= g.held[best].dist / g.held[best].limit) || !WouldBuild(h.comp)) continue;
            if (on && d >= kForceCm) {
                if (d > kHoldCm && !g.labAny.load(std::memory_order_relaxed)) continue;
                const double limit = std::max(d < (kHoldCm + kForceCm) / 2.0 ? kRoomNearMs : kRoomFarMs, cap);
                if (cap > 0.0 && work + CostMs(h.mesh) > limit) continue;
                why = kRoom;
            } else {
                why = on ? kForce : kOff;
            }
            best = i;
        }
        if (best >= 0) {
            ms += BuildAt(best, why, work);
            ++builds;
        }
    }
    g.callMs = ms;
    g.built = *piece = builds != 0;
    return ms;
}

void LogClothFarStats()
{
    static uint64_t last = 0;
    uint64_t b[kWhys], sum = 0;
    for (int i = 0; i < kWhys; ++i) sum += b[i] = g.built_[i].load();
    const uint64_t holds = g.holds.load(), gone = g.gone.load(), full = g.full.load(), outside = g.outside.load();
    const uint64_t key = holds + sum + gone + full + outside + g.rtOnly.load();
    if (key == last) return;
    last = key;
    Log("[clothfar] held %d; holds %llu, built %llu (room %llu, force %llu, shown %llu, jump %llu, walk %llu, switched off %llu), in ray "
        "tracing only (not seen) %llu, gone unbuilt %llu, table full %llu, not held outside a create %llu (%.1f ms); frame with a build: "
        "max %.1f ms, >= 22 ms: %llu",
        g.nHeld.load(), holds, sum, b[kRoom], b[kForce], b[kShown], b[kJump], b[kWalk], b[kOff],
        static_cast<unsigned long long>(g.rtOnly.load()), gone, full, outside,
        static_cast<double>(g.outsideUs.load()) / 1000.0, static_cast<double>(g.afterMaxUs.load()) / 1000.0, g.after22.load());
}

// ---- self-test ----
void ClothFarTestSetup(const ClothFarEnv* env, const ClothFarSites* s, const ClothFarFakes* fakes)
{
    static ClothFarEnv keepEnv;
    static ClothFarSites keepSites;
    static bool keepReady = false;
    if (env && !g.fakes) {
        keepEnv = g.env;
        keepSites = g.s;
        keepReady = g.ready;
    }
    g.n = g.createDepth = g.nCost = g.costNext = 0;
    g.nHeld.store(0);
    g.hookMs = 0.0;
    DropHistory();
    for (std::atomic<uint64_t>* c : {&g.holds, &g.gone, &g.full, &g.outside, &g.outsideUs, &g.after22, &g.afterMaxUs, &g.rtOnly}) c->store(0);
    for (auto& c : g.built_) c.store(0);
    g.key.store(0);
    g.labAny.store(false);
    g.fakes = env ? fakes : nullptr;
    g.env = env ? *env : keepEnv;
    g.s = env ? *s : keepSites;
    g.ready = env ? true : keepReady;
}
void ClothFarTestAny(bool any) { g.labAny.store(any); }
ClothFarTestCounts ClothFarTestRead()
{
    ClothFarTestCounts c{};
    c.held = g.n;
    c.holds = static_cast<int>(g.holds.load());
    c.room = static_cast<int>(g.built_[kRoom].load());
    c.force = static_cast<int>(g.built_[kForce].load());
    c.shown = static_cast<int>(g.built_[kShown].load());
    c.jump = static_cast<int>(g.built_[kJump].load());
    c.walk = static_cast<int>(g.built_[kWalk].load());
    c.off = static_cast<int>(g.built_[kOff].load());
    c.gone = static_cast<int>(g.gone.load());
    c.full = static_cast<int>(g.full.load());
    c.outside = static_cast<int>(g.outside.load());
    c.rtOnly = static_cast<int>(g.rtOnly.load());
    return c;
}
}  // namespace opf
