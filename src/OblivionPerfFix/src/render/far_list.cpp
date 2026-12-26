// WaterFarTrees (S-153 / S-157): far trees and far land that only the ray traced water
// sees, written straight into each frame's ray tracing scene list. Nothing is made in the world: no copies, nothing to save.
//   WaterFarTreesCount  (maintainer's test builds, as WaterFarTreesTest) 1 = every scene is read, checked and counted; the numbers go to the log. Alone it changes nothing in a frame.
//   WaterFarTrees       1 = the far trees, the border trees, the far land's twins, their shade and the lift are written by the DLL.
//                       Acts only while the water takes ray hits (WaterReflectionFogFix on, WaterReflectionRayTraced 1 or 2).
//   WaterFarTreesTest   0 = all of it; 1 = only the trees, land and lift still from a test script's copies in the world;
//                       2 = as 0 without shade (one twin with 20h per group, land twins 20h); 3 = as 0, and the small trees inside the
//                       ring that the engine dropped for their small angle join the border twins (20h, no shade); 4 = as 0, pieces
//                       named one by one; 5 = as 0, but by size against distance and out to 2 km (Rule::byAngle); 6 = as 0, and an eighth
//                       of the kept groups per scene is decided anew and compared: the proof that keeping changes nothing ("proofdiff").
// Installed at start-up, only with the key on AND the water ray traced at that moment (render/water_far_start.cpp), then live. Else not one
// byte of the game is touched. (A test build with the count on at the start gets all parts too, so
// that WaterFarTrees can be switched on later in the same game: FarListAtStart.)
//
// WHAT IS WRITTEN (WaterFarTrees 1), all in the scene init task, before the engine counts the list:
//   in place   a tree group of which the engine keeps no plant alive: its entry's mask becomes 20h (far) plus its own shadow bit, the
//              entry names OUR bit list with the far trees (the engine's own list is never written) and ends after the last one
//   twins      a tree group partly alive: the engine's entry stays; new entries behind the engine's own, copies of the entry (same
//              shape, same places in the scene's own list) with OUR bit list: one for the far trees (20h + the group's shadow bit), one
//              for the border trees (20h). Each twin gets the source entry's command lines again, with the twin's number
//   land       every far land entry (mask exactly 20h, a list of object numbers) gets a twin with OUR matrices (the piece's place from
//              the scene's list, 1.5 m lower), mask 28h, first place -1, no place list: so the engine does not lift it. The original
//              is lifted 3 km by the engine as before. WaterFarLandFit 1 or 2: a second twin at the piece's own place (g_landFit)
//   the lift   the far height (render thread's copy) is held at 3 km for this scene (render/water_reflection_fog.cpp)
//   Nothing with a GPU buffer of places (+30h) is ever copied. Twins are never sources: sources are the engine's entries only.
// ALL OR NOTHING per scene: everything is read, decided and checked first; the lists are grown (the engine's own allocator), the lift is
// taken, and only then is the first byte written. No far land, land that cannot be twinned, the water not ray traced, the gate, no
// memory: the scene is the game's (counted with its reason). More than the limits, a failed read or a fault: off until the next start.
// MEMORY: twins' bit lists and matrices are read by the engine's upload task after this hook has returned. They lie in a buffer of
// ours per ray tracing scene (four slots), which is written again only at that scene's next frame (the engine has waited for the
// upload by then: FRayTracingScene::Reset).
// THE SECOND HOOK (step 2): most far trees stand in groups the engine does not take at all (their bounds lie beyond the circle). A
// sweep (a slice per scene) keeps a list of such groups (number + object). Before the engine gathers the objects for ray tracing, the
// hook sets their bit in the view's map (atomic OR) after repeating the engine's earlier tests (flags, smallest and largest draw
// distance), at most 48 new groups and about 3,000 new plants per scene. The engine then makes the entry itself and culls every plant.
// Such a group counts as dead whatever the engine's bits say: it never adds to the near scene. Every scene whose map got our bits either
// is ours or loses those entries again (mask 0): also when the key went off, a read failed or the pass was busy in between (LeaveAsked).
// What the bits cost the engine lies in its gather function: that call is timed too (log line "gather:").
//
// Where: the scene init task (UE 5.3 DeferredShadingRenderer.cpp, "RayTracingSceneInitTask"). Its closure holds the view and the scene; the
// call of FRayTracingScene::BuildInitializationData in it leads to us, with the closure as a third argument. At that point the entry list
// and the view's list of command lines are final, and nobody reads them before the task is done. We run before the engine's function, so
// also before RtDeadInstanceTrim, which sits inside it (render/rt_dead_trim.cpp).
//
// One pass, laid out for the later steps:  read -> decide -> (shade: step 3) -> (twins: steps 3 and 4) -> the engine's function.
//   read    the scene's entries, each tree group's object (its cached entry must equal the scene's: shape, first place, count) and the
//           object's ball per tree, the engine's bit per tree, the culling numbers of this frame, the command lines per entry
//   decide  per tree, a pure function (Classify, DecideGroup; self-tested): near = the engine's alone; border = engine bit 1 and any part
//           of the ball outside the ring (a twin without shadow); far = engine bit 0, part of the ball outside the ring, middle within the
//           limit (a twin with shadow, or the group changed in place when no tree of it is live). The ring is the engine's circle less 2 m.
//           No tree is in two sets. A tree wholly inside the ring without the engine's bit (dropped for its small angle) is in none.
//           A dead group with a second (decal) entry gets a far twin with its own bit list: the two entries share the engine's bits.
// The scene holds 270,000 to 440,000 plants, most of them grass. A small memory per object number says how many balls of a group are of
// tree size and where the first and the last one lie; it is renewed when the group's memory changes, and every 4,096 scenes. Groups without
// a tree are skipped at once, the others walked from the first to the last. At most 2,500 balls are read anew per scene (a load, a
// travel): the groups that must wait are counted as "pending" and are left out of that scene. (Measured: 26,000 balls read anew
// in one scene cost 4 ms, a sweep slice of 20,000 balls 3.6 ms. Hence the small shares, and hence the memory of an asked group's sets:
// a group the engine took only because we asked is big and is decided anew only when the camera has moved 50 cm, a share per scene.)
// Behind the loading screen the shares are eight times as big. A remembered group is known by its object, its balls, its first place and
// its bounds; what is kept of an asked group names that memory (Memo::id, Memo::read), never only an object number.
// While writing, a group is not looked up at all when nothing about it changed since the last scene (Keep, Stands): same object, entry and
// bounds, same bits from the engine, the camera has not come as far as the nearest line one of its pieces is measured against (Slack), and no
// piece has a size between the limit's smallest ball of then and of now. Its sets then stay where they are, in the scene's own memory: the
// ones a new look would give. The one thing not seen at once: pieces that change places INSIDE an object, with the same count and bounds. That
// is why every group the engine takes itself is looked up again after 128 scenes all the same (the log counts the ones that had changed:
// turnchanged). A group taken because we asked, and one without big pieces, is read again only every 4,096 scenes (about 68 s at 60 a second);
// only test 6 (proofdiff) looks at kept asked groups. In which range of a group its big pieces lie is that old for every group.
// The comparison itself costs next to nothing, waiting for the memory it reads does (measured: 0.1 us a group, 0.3 ms a
// scene): what the next groups need is fetched ahead (Ahead), and what is kept of a group is two lines of 64 bytes.
// A world without far land (houses, dungeons): the scene is the game's, and only the entries' masks are read until far land is there again.
// The safety limit moves a little at a time in plain play. Where pieces must come and go anyway and nobody has seen them yet (behind and after
// a loading screen, after a journey, a jump of the view, a switched key: Arrive) it is set in one go, from a count of all pieces by their size
// (LimitSet), and while a menu, the map or a dialogue holds the game it stands still: their pictures are taken from other places.
// Single pieces (no group: merged entries with an object number per piece) are in no set; they are counted, and written to the dump.
// What counts (far buildings and rocks belong to it as well): a piece of any cached group whose places come from the
// scene's own list and that reflection rays see as solid (mask bit 01h), whatever its solid flag, BY ITS SIZE: a ball of at least 2.5 m
// (IsWanted, one number; the safety limit raises it 10 to 100 cm at a time before it shortens the reach: no visible step). Trees, buildings and rocks are not
// told apart, and "tree" below means any such piece. No names. Far land: entries with mask exactly 20h whose pieces carry object numbers.
// Once a second, in 16 slices over 16 scenes or more: the objects the engine did NOT take into the list, for trees within the limit. While
// writing every 0.75 s, but only every 2 s while the camera, the number of objects and the rule stay the same, and at once at an arrival.
//
// Everything is read defensively. Offsets come from the code that uses them (patterns, all or nothing at start). A read that faults or a
// check that does not hold switches the key off until the next start, with one log line; the engine's function always runs.
// Acts only with culling mode 3, culling by group numbers off and a circle of 100 to 900 m; else the scene is only counted as "gated".
//
// Scene init task: BuildHook. The gather task: GatherHook. Monitor thread: SetFarList (keys, report every 5 s).
#include "site_patch.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <intrin.h>

namespace opf {
namespace {

constexpr char kTag[] = "farlist";
#define OPF_FARLIST_SAY "[%s] "

// ---- sites and offsets, each from the code that uses it ----
// the scene init task's body: rbx = the closure (+0 view, +8 scene); the call of BuildInitializationData; the view's place for the result
constexpr char kClosure[] = "40 53 48 83 EC 70 48 8B D9 48 8D 54 24 20 48 8B 49 08 E8 ?? ?? ?? ?? 48 8B 0B 48 8B D0 48 81 C1 ?? ?? 00 00 E8";
constexpr size_t kClosureCall = 0x12, kClosureInit = 0x20;
// BuildInitializationData: the entry list's address and length
constexpr char kBuild[] = "40 53 48 83 EC 40 48 8B 81 ?? ?? 00 00 48 8B DA 48 89 44 24 30 48 8D 54 24 30 8B 81 ?? ?? 00 00";
constexpr size_t kBuildList = 9, kBuildNum = 28, kBuildSize = 0x60;
// ... and its call of the function that counts the entries (RtDeadInstanceTrim's first site; the target may be that key's stub already)
constexpr char kBuildCall[] = "8B 41 04 48 8B CB 66 0F 7F 44 24 30 89 44 24 20 E8";
// where the add-instances task is made: the view's culling numbers, its command lines, its list of objects to renew
constexpr char kTask[] = "49 8D 87 ?? ?? 00 00 8B 51 38 49 8B 4C 24 58 C1 EA 03 80 E2 01 49 89 48 50 49 89 40 60 49 8D 8F ?? ?? 00 00 49 8D 87 ?? ?? 00 00 41 88 50 68 49 89 48 78 49 89 80 80 00 00 00";
constexpr size_t kTaskCull = 3, kTaskCmds = 32, kTaskDirty = 39;
// the add-instances task: the scene's objects, their proxies, their ray tracing flags; then the group numbers and the culling flags it asks
constexpr char kPrims[] = "4C 63 56 10 49 8B 4D 00 4D 8B FA 44 89 54 24 ?? 48 8B 81 ?? ?? 00 00 4A 8B 3C D0 48 8B 81 ?? ?? 00 00 48 89 7C 24 ?? 4E 8B 24 D0 48 8B 81 ?? ?? 00 00";
constexpr size_t kPrimsList = 19, kPrimsProxies = 30, kPrimsFlags = 46, kPrimsSearch = 0x300;
constexpr char kGroupIds[] = "49 8B 45 00 48 8B 88 ?? ?? 00 00 42 83 3C B9 FF";
constexpr size_t kGroupIdsAt = 7;
constexpr char kUseGroups[] = "80 7A 4B 00", kMode[] = "80 3A 00 0F 84";
// the per-plant culling of one group: the objects' bounds (chunks of 1,024, 48h each), the object's smallest ball, its balls (38h each)
constexpr char kCull[] = "48 8B 0F 48 98 48 8B 91 ?? ?? 00 00 48 8D 34 C0 4A 8B 0C C2 48 8B 29 48 8B 4F 10 0F 10 5C F5 00 48 63 81 ?? ?? 00 00 0F 10 6C F5 10 F2 0F 10 4C F5 30";
constexpr size_t kCullBounds = 8, kCullSmallest = 35, kCullBefore = 0x80, kCullAfter = 0x240;
constexpr char kBalls[] = "48 6B D0 38 48 03 91 ?? ?? 00 00", kBallNum[] = "3B 99 ?? ?? 00 00 7C";
constexpr size_t kBallsAt = 7, kBallNumAt = 2;
constexpr char kMinDraw[] = "F3 0F 10 54 F5 38", kRadius[] = "F3 0F 10 43 04", kOrigin[] = "F2 0F 5C 7B 18", kAll[] = "80 7B 48 00", kByOr[] = "80 7B 49 00";
// the scene update writes an object's cached entry (its shape, its object number, its bounds byte and mask) ...
constexpr char kCachedWrite[] = "48 8B 80 90 00 00 00 48 89 83 ?? ?? 00 00 8B 83 ?? ?? 00 00 48 8B 6C 24 30 89 83 ?? ?? 00 00 0F B6 47 28 88 83 ?? ?? 00 00 0F B6 47 2A 88 83 ?? ?? 00 00";
constexpr size_t kCachedShape = 10, kCachedNumber = 27, kCachedMask = 37, kCachedBounds = 47;
// ... and a moved object's place: chunks of 1,024, 80h each
constexpr char kPlaceWrite[] = "49 8B 86 ?? ?? 00 00 48 8B 14 C8 49 63 C8 48 C1 E1 07 48 8B 02 0F 29 04 08 0F 29 4C 08 10 0F 29 54 08 20";
constexpr size_t kPlaceAt = 3;
// the gather task asks the view's ray tracing bit of an object (its own words, or the pointer 10h behind them), then takes the object
constexpr char kSeen[] = "4D 8D 84 24 ?? ?? 00 00 49 8B 40 10 48 85 C0 4C 0F 45 C0 8B C3 85 DB 79 03 8D 43 1F C1 F8 05 8B CB 48 63 D0 83 E1 1F 41 8B 04 90 0F A3 C8 0F 83 ?? ?? ?? ?? 49 8B 85 ?? ?? 00 00 4E 8B 34 D0";
constexpr size_t kSeenAt = 4, kSeenPrims = 55;
// the renderer takes the scene's ray tracing scene: FScene + this
constexpr char kRtScene[] = "48 8B 7B 58 48 8B 83 ?? ?? 00 00 48 81 C7 ?? ?? 00 00 83 7D ?? 01 48 89 45 ?? 48 89 7D ??";
constexpr size_t kRtSceneAt = 14;
// the upload joins an entry's mask (+61h) with its flags (+63h)
constexpr char kMaskRead[] = "41 0F B6 40 61 41 0F B6 48 63 45 0F B6 60 60 C1 E1 08 0B C8";
// the task that gathers the objects for ray tracing: its body's call of the gather function (scene, view, result)
constexpr char kGather[] = "40 53 48 83 EC 30 48 8B D9 33 D2 48 8D 4C 24 20 41 B8 10 01 00 00 E8 ?? ?? ?? ?? 4C 8B 43 10 48 8B 53 08 48 8B 0B E8 ?? ?? ?? ?? 48 8D 4C 24 20 E8";
constexpr size_t kGatherCall = 0x26, kGatherSize = 0x460;
constexpr char kGatherHead[] = "48 8B C4 4C 89 40 18 55 56 41 54 41 55 41 57 48 8D 68 A1 48 81 EC 00 01 00 00 4C 8B E2 4D 8D 78 38";
// the visibility set-up asks the view: any hidden objects (a set: used - free > 0), a "show only" set; then it fills the culling numbers
constexpr char kHidden[] = "48 8D 8A ?? ?? 00 00 88 45 ?? 8B 82 ?? ?? 00 00 2B 82 ?? ?? 00 00 85 C0 0F 9F 45 ?? 0F B6 82 ?? ?? 00 00 88 45 ?? E8";
constexpr size_t kHiddenCull = 3, kHiddenNum = 12, kHiddenFree = 18, kHiddenShowOnly = 31;
// FMemory::Malloc(Count, Alignment) and FMemory::Free(Original), as render/leaf_mesh_buffers.cpp finds them (the same GMalloc)
constexpr char kMalloc[] =
    "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 8B DA 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 ?? E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? "
    "48 8B 01 44 8B C3 48 8B D7 48 8B 5C 24 30 48 83 C4 20 5F 48 FF 60 28";
constexpr size_t kMallocG1 = 15, kMallocG2 = 32;
constexpr char kFree[] =
    "48 85 C9 74 ?? 53 48 83 EC 20 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 ?? E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? "
    "48 8B 01 48 8B D3 FF 50 48 48 83 C4 20 5B C3";
constexpr size_t kFreeG1 = 13, kFreeG2 = 30;

struct Layout {
    uint32_t viewCmds = 0, viewCull = 0, viewInit = 0, viewSeen = 0;  // FViewInfo: command lines (TArray), culling numbers, the init data, a bit per object
    uint32_t rtList = 0;                                           // FRayTracingScene: the entries (TArray)
    uint32_t sceneRt = 0;                                          // FScene: its ray tracing scene
    uint32_t prims = 0, transforms = 0, proxies = 0, bounds = 0, rtFlags = 0, groupIds = 0;  // FScene, per object
    uint32_t infoCached = 0, infoBalls = 0, infoSmallest = 0;      // FPrimitiveSceneInfo: cached entry, a ball per plant, the smallest one
};
struct Sites {
    uint8_t *closure = nullptr, *call = nullptr, *build = nullptr, *seen = nullptr;
    uint8_t *gatherCall = nullptr, *gather = nullptr, *alloc = nullptr, *release = nullptr;  // the write part's (FindWrite)
    uint32_t viewHidden = 0, viewHiddenFree = 0, viewShowOnly = 0;
};

// ---- engine layouts ----
struct Arr { const uint8_t* data; int32_t num, max; };            // TArray
struct Entry {                                                     // FRayTracingGeometryInstance, 68h
    const void* shape;                                             // +00
    const void* matrices; int32_t matrixNum; uint32_t pad0;        // +08 own places
    int32_t basePlace; uint32_t pad1;                              // +18 first place in the scene's own list, -1 = a list or none
    const uint32_t* places; int32_t placeNum; uint32_t pad2;       // +20
    const void* gpuPlaces;                                         // +30 a counted GPU buffer: such an entry must never be copied
    uint32_t entries;                                              // +38
    uint32_t userData;                                             // +3C the object's number (cached groups)
    const uint32_t* userList; int32_t userNum; uint32_t pad3;      // +40 an object number per piece (merged entries)
    const uint32_t* bits; int32_t bitWords; uint32_t pad4;         // +50 the engine's bit per plant: 1 = in the near scene
    uint8_t localBounds, mask, layer, flags; uint8_t pad5[4];      // +60
};
static_assert(sizeof(Entry) == 0x68 && offsetof(Entry, basePlace) == 0x18 && offsetof(Entry, gpuPlaces) == 0x30 && offsetof(Entry, entries) == 0x38 &&
              offsetof(Entry, userData) == 0x3C && offsetof(Entry, userList) == 0x40 && offsetof(Entry, bits) == 0x50 && offsetof(Entry, mask) == 0x61 &&
              offsetof(Entry, flags) == 0x63);
struct Line { const void* command; uint32_t entry; uint8_t hidden; uint8_t pad[3]; };  // FVisibleRayTracingMeshCommand
static_assert(sizeof(Line) == 16);
struct Ball { double o[3], e[3], r; };                             // FBoxSphereBounds
static_assert(sizeof(Ball) == 0x38);
struct PrimBounds { Ball b; float minDraw, maxDraw, maxCull, pad; };  // FPrimitiveBounds
static_assert(sizeof(PrimBounds) == 0x48);
struct CullIn {                                                    // FRayTracingCullingParameters
    uint8_t mode; uint8_t pad0[3];
    float radius, farRadius, angle, ratio, ratioSq;
    double origin[3], dir[3];
    uint8_t all, byOr, farField, useGroups, minDraw; uint8_t pad1[3];
};
static_assert(sizeof(CullIn) == 0x50 && offsetof(CullIn, radius) == 4 && offsetof(CullIn, origin) == 0x18 && offsetof(CullIn, all) == 0x48 &&
              offsetof(CullIn, useGroups) == 0x4B);
constexpr size_t kMatrixSize = 0x80, kMatrixPlace = 0x60;          // FMatrix (doubles), its translation row
constexpr uint8_t kFarMask = 0x20, kOpaque = 0x08;                 // the far field's mask; ERayTracingInstanceFlags::ForceOpaque
constexpr uint8_t kSolidMask = 0x01;                               // the mask bit reflection rays ask for (opaque and cut-out pieces)
constexpr uint8_t kShadowMask = 0x08;                              // the mask bit a sun shadow ray asks for
constexpr float kLiftCm = 300000.f;                                // the far height while a scene is ours: 3 km, as the proof
constexpr double kLandLower = 150.;                                // cm the land's twins lie below the land
constexpr size_t kMatrixZ = 0x70;                                  // FMatrix: the translation's z
constexpr uint8_t kPrimExcluded = 0x01, kPrimCached = 0x08, kPrimFar = 0x20, kPrimStatic = 0x80;  // ERayTracingPrimitiveFlags

// ---- decide: pure ----
enum Kind : uint8_t { kNone, kNear, kBorder, kFar, kInside, kBeyond, kTooNear, kSmall, kKinds };
struct Rule {
    double v[3] = {};                           // the camera (the culling's view origin)
    double ring = 29800.;                       // cm: the engine's circle less 2 m (near rays end up to 2 m early)
    double limit = 100000.;                     // cm: far trees up to here (ball's middle)
    double minBall = 250.;                      // cm: smaller pieces do not count (IsWanted); the safety limit may raise it
    bool byAngle = false;                       // WaterFarTreesTest 5: minBall is meant at 1 km, less nearer (never under 2.5 m), more beyond
    bool minDrawOn = true;                      // the engine leaves out a plant nearer than its group's smallest draw distance
    bool insideToo = false;                     // WaterFarTreesTest 3: trees inside the ring without the engine's bit join the border set
};
constexpr double kRingLess = 200.;
constexpr uint32_t kTreeCap = 12000;            // more far and border pieces than this: the safety limit gets coarser
constexpr int kLimitMaxM = 1000, kLimitMinM = 400;
constexpr double kBaseBall = 250.;              // cm: the smallest ball that ever counts; the memory of where a group's pieces lie is kept for it
constexpr int kBallMax = 1300;                  // cm: the safety limit raises the smallest ball up to here, only then it shortens the reach
constexpr uint32_t kLimitHold = 92;             // % of the cap: from here to the cap the limit stays where it is
constexpr uint32_t kRoundLeast = 4, kRoundBack = 16, kRoundMost = 64;  // scenes between two steps (every asked group is decided anew in between; back: slower)
constexpr double kAngleAt = 100000.;            // cm: Rule::byAngle measures the smallest ball at this distance
constexpr int kFarReach = 2;                    // ... and reaches this many times as far

// THE RULE BY SIZE, the one place: does a piece with this ball, at this squared distance, count at all?
inline bool IsWanted(const Rule& r, double radius, double d2)
{
    if (!r.byAngle) return radius >= r.minBall;
    return radius >= kBaseBall && radius * radius * (kAngleAt * kAngleAt) >= r.minBall * r.minBall * d2;
}

// Whether a ball reaches out of the ring: distance + radius > ring, without a root. d2 = the squared distance.
inline bool Outside(const Rule& r, double d2, double radius)
{
    const double in = r.ring - radius;
    return in < 0. || d2 > in * in;
}

// One tree. oldLost: by the design's first rule (ball crosses the ring) the tree would have been in no set.
Kind Classify(const Rule& r, const Ball& b, bool bit, float minDraw, bool* oldLost)
{
    *oldLost = false;
    const double dx = b.o[0] - r.v[0], dy = b.o[1] - r.v[1], dz = b.o[2] - r.v[2];
    const double d2 = dx * dx + dy * dy + dz * dz;
    if (!IsWanted(r, b.r, d2)) return kSmall;
    if (r.minDrawOn && minDraw > 0.f) {         // the engine measures to a point half the box beside the middle
        const double ex = dx + 0.5 * b.e[0], ey = dy + 0.5 * b.e[1], ez = dz + 0.5 * b.e[2];
        if (ex * ex + ey * ey + ez * ez < static_cast<double>(minDraw) * minDraw) return kTooNear;
    }
    const bool partOutside = Outside(r, d2, b.r);
    if (bit) {
        if (!partOutside) return kNear;
        *oldLost = d2 >= (r.ring + b.r) * (r.ring + b.r);
        return kBorder;
    }
    if (!partOutside) return kInside;
    return d2 <= r.limit * r.limit ? kFar : kBeyond;
}

// How far (cm) the camera may go in any direction before Classify can say something else of this ball: its distance changes by no more than
// the camera moves, so the nearest of the lines it is measured against tells. (Not for `oldLost`, which only counts.)
double Slack(const Rule& r, const Ball& b, bool bit, float minDraw)
{
    if (b.r < (r.byAngle ? kBaseBall : r.minBall)) return 1e30;  // too small wherever the camera stands
    const double dx = b.o[0] - r.v[0], dy = b.o[1] - r.v[1], dz = b.o[2] - r.v[2], d = std::sqrt(dx * dx + dy * dy + dz * dz);
    double most = std::fabs(d - (r.ring - b.r));
    const auto line = [&most](double off) { off = std::fabs(off); if (off < most) most = off; };
    if (!bit) line(d - r.limit);
    if (r.byAngle) line(d - b.r * kAngleAt / r.minBall);
    if (r.minDrawOn && minDraw > 0.f) {
        const double ex = dx + 0.5 * b.e[0], ey = dy + 0.5 * b.e[1], ez = dz + 0.5 * b.e[2];
        line(std::sqrt(ex * ex + ey * ey + ez * ez) - static_cast<double>(minDraw));
    }
    return most;
}

struct GroupPlan {
    uint32_t n[kKinds] = {};
    uint32_t live = 0;                          // plants with the engine's bit, trees or not
    uint32_t lastFar = 0, lastBorder = 0;       // place of the last such tree + 1: where a group changed in place, or a twin, ends
    uint32_t oldLost = 0;
    uint32_t insideTaken = 0;                   // of n[kInside]: in the border set (Rule::insideToo)
    uint8_t action = 0;                         // what step 3 does
    double under = 0., over = 1e30;             // the largest ball that was too small to count, the smallest that was not: any smallest ball behind
                                                // the first and up to the second takes the same pieces (not with Rule::byAngle)
};
enum : uint8_t { kLeave = 0, kInPlace = 1, kTwinFar = 2, kTwinBorder = 4 };

inline uint32_t Ones(uint32_t v)
{
    v -= v >> 1 & 0x55555555u;
    v = (v & 0x33333333u) + (v >> 2 & 0x33333333u);
    return ((v + (v >> 4)) & 0x0F0F0F0Fu) * 0x01010101u >> 24;
}

// One group. bits = nullptr: every plant counts as live (a group of one, which gets no bit list). farBits / borderBits: nullptr, or
// (n + 31) / 32 words that get this group's two sets (step 3 writes them into the entry or the twins). first, end: where its trees lie;
// every plant outside is known to be small.
// allDead: a group the engine took only because the second hook asked: none of its plants counts as alive, whatever its bits say.
// slack: nullptr, or how far the camera may go before these sets can change while the engine's bits stay the same (Slack).
void DecideGroup(const Rule& r, const Ball* balls, uint32_t n, const uint32_t* bits, float minDraw, bool hasSecond, uint32_t* farBits,
                 uint32_t* borderBits, GroupPlan* out, uint32_t first = 0, uint32_t end = ~0u, bool allDead = false, double* slack = nullptr)
{
    GroupPlan p;
    double most = 1e30;
    const uint32_t words = (n + 31) / 32;
    if (farBits) memset(farBits, 0, words * 4);
    if (borderBits) memset(borderBits, 0, words * 4);
    if (end > n) end = n;
    if (allDead) p.live = 0;
    else if (!bits) p.live = n;
    else {
        for (uint32_t i = 0; i < n / 32; ++i) p.live += Ones(bits[i]);
        if (n % 32) p.live += Ones(bits[n / 32] & ((1u << (n % 32)) - 1));  // the engine sets the bits past the last plant
    }
    p.n[kSmall] = n - (end > first ? end - first : 0);
    for (uint32_t i = first; i < end; ++i) {
        const bool bit = !allDead && (!bits || (bits[i / 32] >> (i % 32) & 1));
        bool old;
        if (balls[i].r >= r.minBall) { if (balls[i].r < p.over) p.over = balls[i].r; }
        else if (balls[i].r > p.under) p.under = balls[i].r;
        const Kind k = Classify(r, balls[i], bit, minDraw, &old);
        ++p.n[k];
        p.oldLost += old;
        if (slack) {
            const double s = Slack(r, balls[i], bit, minDraw);
            if (s < most) most = s;
        }
        if (k == kFar) {
            p.lastFar = i + 1;
            if (farBits) farBits[i / 32] |= 1u << (i % 32);
        } else if (k == kBorder || (k == kInside && r.insideToo)) {
            p.insideTaken += k == kInside;
            p.lastBorder = i + 1;
            if (borderBits) borderBits[i / 32] |= 1u << (i % 32);
        }
    }
    if (p.n[kFar]) p.action = static_cast<uint8_t>(p.live || hasSecond ? kTwinFar : kInPlace);  // a second entry shares the bit memory: a twin with its own bits
    if (p.n[kBorder] || p.insideTaken) p.action = static_cast<uint8_t>(p.action | kTwinBorder);
    if (slack) *slack = most;
    *out = p;
}

// The safety limit: the smallest ball that counts (cm), then the reach (m). It moves a little at a time, and never faster than the asked
// groups are decided anew (`round` scenes between two steps; each group follows in its turn), so that no crowd of trees goes or comes in
// one frame (measured: an older step from 6 to 9 m took 1,800 pieces out at once). Over the cap: 10 cm per step, up to 100 cm the
// further it is over. From 92 % to the cap: it stays. Under that, once nothing waits any more (`settled`): back, the reach first.
struct Limit { int radiusM = kLimitMaxM, ball = static_cast<int>(kBaseBall); uint32_t rest = 0; };
bool LimitStep(Limit* l, uint64_t pieces, bool settled, uint32_t round)  // true = it moved
{
    round = round < kRoundLeast ? kRoundLeast : round > kRoundMost ? kRoundMost : round;
    if (l->rest < kRoundMost) ++l->rest;
    if (l->rest < round) return false;
    if (pieces > kTreeCap) {
        uint64_t over = (pieces - kTreeCap) * 100 / kTreeCap;
        if (over > 30) over = 30;
        const int step = 10 + static_cast<int>(over) * 3;
        if (l->ball < kBallMax) l->ball = l->ball + step < kBallMax ? l->ball + step : kBallMax;
        else if (l->radiusM > kLimitMinM) l->radiusM = l->radiusM - step / 2 > kLimitMinM ? l->radiusM - step / 2 : kLimitMinM;
        else return false;
    } else if (settled && l->rest >= kRoundBack && pieces * 100 < static_cast<uint64_t>(kTreeCap) * kLimitHold) {
        const int step = pieces * 100 < static_cast<uint64_t>(kTreeCap) * 60 ? 20 : 5, least = static_cast<int>(kBaseBall);
        if (l->radiusM < kLimitMaxM) l->radiusM = l->radiusM + step < kLimitMaxM ? l->radiusM + step : kLimitMaxM;
        else if (l->ball > least) l->ball = l->ball - step > least ? l->ball - step : least;
        else return false;
    } else return false;
    l->rest = 0;
    return true;
}
// After a load, a journey, a jump of the view or scenes that were the game's nobody has seen the pieces yet that would come and go: there the
// smallest ball is set in one go, from a count of every piece by its size (made by one sweep over all objects). Small steps are for plain play.
constexpr int kSizeStep = 10;                   // cm per class; class k = balls from kBaseBall + k steps on, the last class = everything from kBallMax on
constexpr int kSizes = (kBallMax - static_cast<int>(kBaseBall)) / kSizeStep + 1;
constexpr uint32_t kLimitAim = 96;              // % of the cap the count is brought under: inside the band in which the limit then stays
// The class of one piece; -1 = too small wherever the limit stands.
inline int SizeClass(const Rule& r, double radius, double d2)
{
    if (!(radius >= kBaseBall)) return -1;
    const double at = r.byAngle ? radius * kAngleAt / std::sqrt(d2 > 1. ? d2 : 1.) : radius;
    if (!(at >= kBaseBall)) return -1;
    return at >= kBallMax ? kSizes - 1 : static_cast<int>((at - kBaseBall) / kSizeStep);
}
bool LimitSet(Limit* l, const uint32_t (&size)[kSizes])  // true = it moved
{
    uint64_t least[kSizes], sum = 0;            // pieces that count with a smallest ball at the start of this class
    for (int k = kSizes - 1; k >= 0; --k) least[k] = sum += size[k];
    int now = (l->ball - static_cast<int>(kBaseBall)) / kSizeStep;
    now = now < 0 ? 0 : now >= kSizes ? kSizes - 1 : now;
    if (l->radiusM == kLimitMaxM && least[now] <= kTreeCap && (l->ball <= static_cast<int>(kBaseBall) || least[now] * 100 >= static_cast<uint64_t>(kTreeCap) * kLimitHold)) return false;
    int k = 0;
    while (k < kSizes - 1 && least[k] * 100 > static_cast<uint64_t>(kTreeCap) * kLimitAim) ++k;
    const int ball = static_cast<int>(kBaseBall) + k * kSizeStep;
    if (ball == l->ball && l->radiusM == kLimitMaxM) return false;
    l->ball = ball;
    l->radiusM = kLimitMaxM;                    // still too many at the largest ball: the reach comes back in small steps, as in plain play
    l->rest = 0;
    return true;
}
// This scene's rule.
inline void LimitRule(const Limit& l, bool byAngle, Rule* r)
{
    r->limit = l.radiusM * 100. * (byAngle ? kFarReach : 1);
    r->minBall = l.ball;
    r->byAngle = byAngle;
}

// Whether the list way acts with these culling numbers; else the frame is the game's (asked again every frame, not a failed read).
enum : uint8_t { kGateNone = 0, kGateMode, kGateGroups, kGateRadius, kGateNoBits, kGateNoMem, kGates };
constexpr const char* kGateText[kGates] = {"", "culling mode not 3", "culling by group numbers", "circle not 100 to 900 m", "no bit per plant (per-plant culling off)", "no memory for our lists"};
uint8_t Gate(const CullIn& c)
{
    if (c.mode != 3) return kGateMode;
    if (c.useGroups) return kGateGroups;
    if (!(c.radius >= 10000.f && c.radius <= 90000.f)) return kGateRadius;
    return kGateNone;
}

// ---- one scene's numbers ----
#define OPF_FARLIST_COUNTS(X) \
    X(entries) X(groups) X(cand) X(treeGroups) X(farTrees) X(border) X(nearTrees) X(inside) X(beyond) X(tooNear) X(smallPlants) X(oldLost) \
    X(inPlace) X(deadBack) X(twinFar) X(twinBorder) X(twinEntries) X(twinDead) X(lines) X(secondTwin) X(secondTrees) \
    X(singles) X(singlesNear) X(others) X(walked) X(renewed) X(pending) \
    X(gpu30) X(gpuTree) X(second) X(differ) X(odd) X(noBits) \
    X(landGroups) X(landPieces) X(landPlaced) X(landInside) X(landLines) X(landGpu) X(copyGroups) X(copyPlants) \
    X(entryNum) X(entryMax) X(entryNeed) X(lineNum) X(lineMax) X(lineNeed) X(grow) X(objects) \
    X(noLines) X(insideTaken) X(askedSeen) X(landNoLines) X(landOdd) X(landMask) X(twice) X(debugData) X(planGroups) \
    X(kept) X(keptOld) X(waited) X(askWalked) X(allNear) X(same) X(looked) X(turns) X(turnChanged) X(proofLooked) X(proofDiff) X(scanned) X(cycLists) X(cycGroups) X(cycLand) X(cycSweep) \
    X(wrGroups) X(wrInPlace) X(wrTwins) X(wrLines) X(wrLand) X(wrLandPieces) X(wrFar) X(wrBorder) X(wrNeutral) X(wrGrew) X(wrLineDiff) \
    X(wrLandSeen)
struct Tally {
#define X(n) uint64_t n = 0;
    OPF_FARLIST_COUNTS(X)
#undef X
    uint8_t gate = 0;
    double v[3] = {};
    float radius = 0.f;
};

struct Rec { char kind; uint8_t bit; uint32_t prim, plant; double x, y, z, r, d; };
constexpr size_t kRecCap = 80000, kMissCap = 20000;

constexpr uint32_t kSoloCap = 2000;             // of these at most so many single pieces, so that they cannot push out trees

// Why the engine did not take a group: its bit was set (it saw the group and dropped it itself), it is past its largest draw distance, or
// nearer than its smallest; kOpen = none of these: a second hook would bring it back.
enum Miss : uint8_t { kOpen, kPastDraw, kNearDraw, kBitSet, kMisses };
struct SweepNums {
    uint64_t objects = 0, groups[kMisses] = {}, trees[kMisses] = {}, inside = 0, ones = 0;
    uint64_t noShapeGroups = 0, noShapeTrees = 0;  // of all of these: the cached shape is empty (streamed; renewed when the object is next seen)
    uint64_t noEntry = 0, oddBalls = 0;         // objects within reach with a cached entry that says nothing, or without a ball per plant
    uint64_t solos = 0;                         // static objects that are no group: whether they are cut out cannot be read here
    uint32_t missN = 0;
    bool cut = false, noBits = false;           // the list of missing trees was full; the view's bits were not as known
    bool candCut = false;                       // more candidates for the second hook than its list holds
    uint32_t began = 0;                         // the scene (Work::sceneNo) this sweep began in
    uint32_t size[kSizes] = {};                 // pieces by size that stand where the far or the border set takes them (only while Work::arriving)
};
struct Sweep : SweepNums {                      // the objects the engine did not take, 1/16 of the scene per scene
    int64_t at = -1;                            // next object, -1 = resting
    uint64_t total = 0, started = 0;
    uint32_t candN = 0;                         // groups the second hook may ask for, found so far
    double v[3] = {}; uint32_t stamp = 0;       // the camera and the rule when it began
    double ball = 0.;                           // ... and the smallest ball
};
struct SweepDone : SweepNums { uint64_t sweeps = 0; };
// A tree group the engine did not take: its number, its size, its object. Behind them what the second hook found when it last measured it
// (kAsk...): that stands while the camera has not come as far as the nearest line it was measured against. The object is compared every time.
struct Cand {
    uint32_t prim; uint32_t plants; const void* info;
    float v[3] = {}, slack = -1.f;              // the camera then; cm it may move, under 0 = not measured yet
    uint8_t say = 0;
};
enum : uint8_t { kAskYes = 0, kAskNothing, kAskPast, kAskNear };  // ask for it; nothing of it between ring and limit; past its largest draw distance; nearer than its smallest
constexpr uint32_t kAskAgain = 64;              // every candidate is measured again after so many scenes, whatever happens
constexpr uint32_t kCandCap = 4096;
constexpr double kCandMargin = 5000.;           // cm: a candidate has a tree within the limit + this, reaching out of the ring - this
constexpr uint64_t kSweepEvery = 750000, kSweepRest = 2000000;  // us from one sweep's begin to the next (with the second hook): something changed / nothing did
constexpr double kSweepMove = 1000.;            // cm the camera moves before the shorter time holds (kCandMargin is five times that)
constexpr uint32_t kAskNew = 48;                // groups the second hook asks for anew per scene; those of the scene before go on
constexpr uint32_t kAskPlants = 3000;           // ... and about this many plants of new groups (the engine makes their entries in its gather task)
constexpr uint32_t kLoadFactor = 8;             // behind the loading screen every share per scene is this many times as big
constexpr float kNoMaxDraw = 1e30f;             // a largest draw distance above this is none (the engine: FLT_MAX)

struct Memo {                                   // what is known of a group's balls, per object number
    const void *info, *balls;
    uint32_t num;
    int32_t base;                               // the group's first place in the scene's list
    uint32_t trees, first, end;                 // balls of tree size; the first one, the last one + 1
    float maxBall;                              // the largest of them, cm
    float at[4];                                // the group's bounds: middle, radius
    uint32_t id, read;                          // unique per group remembered here; unique per reading of its balls (0 = never read)
};
constexpr uint32_t kMemoChunk = 1024;           // objects per block of this memory: a scene that grows copies nothing and forgets nothing
constexpr uint32_t kNewBalls = 2500;            // balls read anew per scene (at least one group)
constexpr uint32_t kSweepBalls = 2500;          // balls one slice of the sweep looks at; then it goes on in the next scene
constexpr uint32_t kAskBalls = 2500;            // balls of asked groups decided anew per scene, about; twice this is the most
constexpr double kKeepMove = 50.;               // cm the camera may move before an asked group's sets are decided anew
constexpr uint32_t kKeepPeriodMost = 1024;      // while the camera moves, every asked group's turn comes at least every so many scenes
constexpr uint32_t kMemoScenes = 4096;          // every group is read again after so many scenes, whatever happens (256 cost 1,100 to 1,500 balls per scene)

// What one scene does to one tree group, and to one far land entry. Offsets into the scene's slot: the memory may still move while deciding.
struct Plan {
    int32_t entry;                              // the group's place in the list
    uint32_t n, lastFar, lastBorder, nFar, nBorder;
    uint32_t farOff, borderOff;                 // words into the slot's bits: (n + 31) / 32 words each
    uint32_t placeOff;                          // test 4: words into the slot's bits, a place per piece of each set
    uint8_t action, asked, second, pad;         // asked: taken only because the second hook asked; second: a decal entry follows
};
struct LandPlan { int32_t entry; uint32_t pieces; size_t matOff; };  // bytes into the slot's matrices
// One group as it was last looked up, so that the next scenes need not go to its object, its balls and the memory of them again (measured:
// 2,800 groups at about 0.2 us each, still camera, nothing new: 0.7 ms per scene). In order of first sight, found by the
// object number (Work::keepAt). It stands while the object, the entry (shape, first place, count, asked, second entry), the group's bounds
// and the engine's bits are the same, no piece can have crossed a line that changes its set (`slack`) and no piece has a size between the
// limit's smallest ball of then and of now (`under`, `over`): so the sets are the ones a new look would give. An object whose pieces are
// ordered anew is a new object in the engine's list (compared by its address, never read through). Pieces that change inside the same
// object with the same count and bounds are seen only at the group's next turn: a share of the engine's own groups per scene is looked up all
// the same (kLookAgain; the log counts the turns that found other sets: "turnchanged"); asked groups when their balls are read again
// (kMemoScenes). A group without a piece of tree size is not even asked for its bounds. Only an asked group's sets may be older (kKeepMove, its turn): none of its pieces counts as alive.
// THE KEPT BLOCK: these two lines of 64 bytes, and the sets, which stay where the twins and the groups in place read them (Slot::bits). A
// group that stands costs one comparison and no copy; what the comparison reads is fetched some groups ahead (Ahead): without
// that 290 us a scene were spent here, most of it waiting for memory.
enum : uint8_t { kUnknown = 0, kNoTrees, kAllNear, kSets };
struct alignas(64) Keep {
    const void* info;                           // the engine's object: compared, never read through
    const void* shape;
    double at[4];                               // the group's bounds: middle, radius
    int32_t base;
    uint32_t n;
    float minDraw;
    uint32_t prim;                              // the object number
    float v[3], slack;                          // the camera when the sets were decided; cm it may move before any piece can change its set
    float under, over;                          // GroupPlan's, rounded to the safe side
    uint32_t stamp, gen;                        // the rule they were decided with (all but its smallest ball); the ray tracing scene it is of (Work::keepGen)
    uint32_t off;                               // kSets: its place in the slot's bits, (n + 31) / 32 words each: the far set, the border set, the engine's bits of then
    uint32_t nFar, nBorder, lastFar, lastBorder;  // as they are written (test 2: one set; test 3: with the pieces inside the ring)
    uint32_t seen;                              // the scene it was last looked up in
    uint8_t kind, asked, second, hasBits, action, live, pad[2];
};
static_assert(sizeof(Keep) == 128);
struct KeepMemo { uint32_t id, read; };         // of its Memo; only looked at when the group is
constexpr uint32_t kMaxKeeps = 16384;           // groups remembered; then the ones not met for a while make room
constexpr uint32_t kLookAgain = 128;            // every group is looked up again after so many scenes, whatever happens (about 22 of 2,800 per scene)
constexpr float kNoSlack = 1e30f;               // nothing the camera does changes it
constexpr size_t kSetsFull = 1u << 20;          // words of sets in a slot from which on the ones nobody owns any more are thrown out (Tidy)
constexpr uint32_t kProofShare = 8;             // test 6: one group in so many is decided anew in every scene and compared
// The twins' memory of one ray tracing scene, and of the sets of the groups that are kept (they stay from frame to frame). The engine reads
// it after the hook (its upload task); it is written again only by the same scene's next frame (the engine has waited for the upload by
// then), or, as the least recently used of the four, by a scene that has none yet.
struct Slot {
    const void* scene = nullptr;
    uint64_t stamp = 0;
    uint32_t* bits = nullptr; size_t bitCap = 0;       // words
    uint8_t* matRaw = nullptr; uint8_t* mats = nullptr; size_t matCap = 0;  // bytes, 64-byte aligned
};
constexpr int kSlots = 4;
constexpr uint64_t kSlotRest = 64;              // a slot goes to another scene only after so many scenes without its own
// "more than the limits": off until the next start
constexpr size_t kMaxPlans = 16384, kMaxLand = 16384, kMaxLandPieces = 65536, kMaxNewLines = 262144, kMaxBitWords = 4u << 20;
// why a scene stayed the game's
enum : uint8_t { kOurs = 0, kRefGate, kRefWater, kRefNoLand, kRefLand, kRefMemory, kRefGrow, kRefNoLift, kRefTwice, kRefDebug, kRefCopies, kRefLandMask, kRefs };
constexpr const char* kRefText[kRefs] = {"", "gate", "water", "noland", "landodd", "memory", "grow", "nolift", "twice", "debugdata", "copies", "landmask"};

struct Work {                                   // our own memory, under g_pass
    uint32_t* marks = nullptr; size_t markWords = 0;   // objects that have an entry in this scene's list
    Plan* plans = nullptr; size_t planCap = 0, planN = 0;
    LandPlan* lands = nullptr; size_t landCap = 0, landN = 0;
    int32_t *twinA = nullptr, *twinB = nullptr; size_t twinCapA = 0, twinCapB = 0;  // per entry: its twins' places in the list, 0 = none
    Slot slots[kSlots];
    Slot* slot = nullptr;                       // this scene's
    uint64_t slotClock = 0;
    size_t matUsed = 0;                         // bytes of the slot's matrices, decided so far
    uint64_t landPieces = 0, newLines = 0;      // what the plans add
    bool memFail = false;                       // no memory for a plan: this scene is the game's
    const char* over = nullptr;                 // more than the limits: off
    uint8_t mode = 0;                           // this scene's write mode (kWrite...)
    uint8_t landFit = 0;                        // this scene's WaterFarLandFit: 0 = one land twin, 1 = a second, seen one at the land's own height, 2 = that one shades too
    uint32_t landFitWas = 0;                    // the key's number at the last scene
    Cand *cand = nullptr, *candDone = nullptr;  // the sweep's list being made; the last full one is read under g_candLock
    uint32_t candDoneN = 0;
    const uint32_t* asked = nullptr;            // objects the second hook asked for, for this scene's view (under g_askLock); or nullptr
    uint32_t askedBits = 0, askedN = 0;
    Memo** memo = nullptr; size_t memoCap = 0;  // blocks of kMemoChunk objects, made when first needed; memoCap = how many blocks
    Keep* keeps = nullptr; KeepMemo* keepMemo = nullptr; uint32_t keepN = 0, keepHand = 0;  // the groups as last looked up (VirtualAlloc)
    uint32_t* keepAt = nullptr; size_t keepAtCap = 0;  // per object: its place in `keeps` + 1, 0 = none
    uint32_t memoIds = 0, memoReads = 0;
    const void* keepScene = nullptr;            // the ray tracing scene `keeps` is of
    const Slot* keepSlot = nullptr;             // ... and the slot their sets lie in
    bool loading = false;                       // behind the loading screen: bigger shares per scene
    bool wrote = false;                         // Commit has begun to change this scene's entries
    uint32_t sceneNo = 0;
    size_t setUsed = 0, setsFull = kSetsFull;   // words of the slot's bits the kept sets take; from how many on they are tidied up
    uint32_t* trial = nullptr; size_t trialCap = 0;  // the sets of one group while it is decided
    int32_t* outs = nullptr; size_t outCap = 0, outN = 0;  // entries the engine made only because we asked: they leave the frame unless changed in place
    bool menu = false, wasLoading = false;      // a menu or the map holds the game; the last scene was behind the loading screen
    bool proof = false;                         // test 6
    bool hadLand = false;                       // the last scene had something with the far field's bit
    bool sweeping = false, swept = false;       // a slice runs in this scene; it was a sweep's last one
    bool arriving = false;                      // after a load, a journey, a jump of the view, scenes that were the game's: the limit is set by a count
    uint32_t arriveAt = 0, tail = 0;            // the last scene with a reason for it; scenes behind its end in which pieces may still come and go for it
    bool follow = false;                        // the limit was set, and the sweep that lists the groups to ask for by the new size has not ended yet
    double cam[3] = {}; bool camKnown = false;  // the last scene's camera
    uint8_t modeWas = 0;                        // ... and its write mode
    bool stepped = false;                       // the limit took a small step after the last scene
    uint64_t landedAt = 0, firstUs = 0, lastUs = 0;  // the loading screen's end; from there: the first scene of ours, the last change
    uint32_t keepGen = 1, ruleStamp = 0, period = 1;
    double ruleWas[3] = {}; uint8_t ruleFlags = 0;
    uint64_t lastPieces = 0; bool lastPiecesKnown = false;  // of the last scene that was ours
    uint64_t fillSince = 0;                     // since when groups wait to be read, asked for or decided; 0 = none
    uint64_t askWalked = 0;                     // balls of asked groups decided anew in this scene
    uint16_t* lines = nullptr; size_t lineCap = 0;     // command lines per entry
    Rec* recs = nullptr; size_t recN = 0; bool recFull = false, dump = false;
    Rec *miss = nullptr, *missDone = nullptr;
    Sweep sweep;
    SweepDone done;
    Limit limit;
};

// This scene's slot: its own, else one that no scene has used for a while (another scene's upload may still read a fresh one).
Slot* SlotFor(Work* w, const void* rtScene)
{
    ++w->slotClock;
    Slot* old = nullptr;
    for (Slot& s : w->slots) {
        if (s.scene == rtScene) { s.stamp = w->slotClock; return &s; }
        if (!old || s.stamp < old->stamp) old = &s;
    }
    if (old->scene && w->slotClock - old->stamp < kSlotRest) return nullptr;
    old->scene = rtScene;
    old->stamp = w->slotClock;
    return old;
}
bool FitBits(Slot* s, size_t words)
{
    if (words <= s->bitCap && s->bits) return true;
    const size_t want = words + words / 2 + 1024;
    void* const q = s->bits ? HeapReAlloc(GetProcessHeap(), 0, s->bits, want * 4) : HeapAlloc(GetProcessHeap(), 0, want * 4);
    if (!q) return false;
    s->bits = static_cast<uint32_t*>(q);
    s->bitCap = want;
    return true;
}
size_t g_testMatsMost = 0;                      // self-test: more bytes of matrices than this get no memory (0 = no such limit)
bool FitMats(Slot* s, size_t bytes)             // 64-byte aligned: the engine reads the matrices with aligned loads
{
    if (g_testMatsMost && bytes > g_testMatsMost) return false;
    if (bytes <= s->matCap && s->mats) return true;
    const size_t want = bytes + bytes / 2 + 64 * kMatrixSize;
    uint8_t* const raw = static_cast<uint8_t*>(HeapAlloc(GetProcessHeap(), 0, want + 64));
    if (!raw) return false;
    uint8_t* const mats = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(raw) + 63) & ~uintptr_t{63});
    if (s->mats && s->matCap) memcpy(mats, s->mats, s->matCap);
    if (s->matRaw) HeapFree(GetProcessHeap(), 0, s->matRaw);
    s->matRaw = raw;
    s->mats = mats;
    s->matCap = want;
    return true;
}

using BuildFn = void* (*)(void* rtScene, void* out);
using GatherFn = void (*)(void* scene, void* view, void* result);
using NowFn = uint64_t (*)();
struct EngineMem {                              // FMemory::Malloc(Count, Alignment), FMemory::Free(Original)
    void* (*alloc)(size_t bytes, uint32_t alignment) = nullptr;
    void (*release)(void* block) = nullptr;
};
enum : uint8_t { kWriteOff = 0, kWriteAll, kWriteTrees, kWriteNoShade, kWriteInside, kWriteCompact, kWriteAngle, kWriteProof };  // WaterFarTrees with WaterFarTreesTest 0 to 6

uint64_t QpcUs()
{
    static LARGE_INTEGER f = {};
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<uint64_t>(c.QuadPart / f.QuadPart) * 1000000u + static_cast<uint64_t>(c.QuadPart % f.QuadPart) * 1000000u / static_cast<uint64_t>(f.QuadPart);
}

uint64_t ThreadCycles() { ULONG64 c = 0; QueryThreadCycleTime(GetCurrentThread(), &c); return c; }  // this thread's own time, without waits

Layout g_layout;
BuildFn g_build = nullptr;
GatherFn g_gather = nullptr;
NowFn g_now = &QpcUs;
EngineMem g_mem;                                // set only when the write part is installed
float (*g_ownLift)(float cm) = &FarWorldSceneOwn;           // the far height for a scene of ours (self-test: fakes)
bool (*g_wanted)() = &FarWorldWanted;                       // does the water take ray hits at all
void (*g_farDone)(bool done) = &FarSceneDone;               // around the engine's function when the scene is ours
float (*g_shadeFirst)(void* entries, int32_t num) = &FarSceneShadeFirst;  // test 1: the copies' lift and shade, before our twins
bool g_installed = false, g_writeInstalled = false;
std::atomic<int> g_mode{0};                     // WaterFarTreesCount
std::atomic<int> g_write{kWriteOff};            // WaterFarTrees and WaterFarTreesTest
std::atomic<bool> g_lastOurs{false};            // the last scene was written by us: the second hook asks only then
std::atomic<int> g_limitM{kLimitMaxM};          // how far the pass reaches (safety limit, test 5), for the second hook
std::atomic<uint64_t> g_waitNow{0};             // groups the second hook left for the next scenes
std::atomic<uint32_t> g_settled{0};             // scenes of ours in a row in which no group waited and the safety limit stood still
constexpr uint32_t kSettled = 90;               // ... from so many on the log calls the water settled (pictures are taken only then)
// WaterFarLandFit: the far land a second time, at its own height, for the water's rays only. Today's land twin lies 1.5 m under the land,
// so that a ray starting under coarse far land (at a shore, at the 300 m line) still meets land; but everything that stands on the land
// then hangs 1.5 m over what the water shows of it, and its shadow starts that much beside it. 1 = each far land entry gets a second twin:
// the same shape and lines, the piece's place as the scene has it, mask 20h alone (far rays meet it, shadow rays never do). A ray from
// above meets it first; a ray from under it passes its back and goes on to the lower twin as before, so no ray that meets land today
// stops meeting it. The lower twin stays the land that shades. 2 = the second twin shades too (28h). Set by the monitor thread
// (SetFarLandFit), read once per scene.
std::atomic<uint32_t> g_landFit{0};
int (*g_loadingNow)() = &LoadingScreenNow;      // 1 = behind the loading screen (self-test: a fake)
bool (*g_menuNow)() = &MenuFreezeNow;           // a menu, the map or a dialogue holds the game (self-test: a fake)
constexpr double kViewJump = 5000.;             // cm between two scenes: a jump of the view, no way anybody rides
constexpr uint32_t kTail = 64;                  // scenes after an arrival whose changes still belong to it (each asked group's turn at most)
constexpr uint64_t kLandedFor = 5000000;        // us after the loading screen in which changes are timed
// the last load as the log tells it: ms from the loading screen's end to the first scene of ours and to the last change; the limit; pieces
struct Landed { std::atomic<uint32_t> serial{0}, firstMs{0}, lastMs{0}, ball{0}, pieces{0}; } g_landed;
std::atomic<int> g_lastRef{-1};                 // why the last scene stayed the game's (kRef...), kOurs = it was ours, -1 = none yet
uint32_t g_viewHidden = 0, g_viewHiddenFree = 0, g_viewShowOnly = 0;  // FViewInfo: the set of hidden objects (used, free), "show only" set
SRWLOCK g_candLock = SRWLOCK_INIT;              // the sweep's finished list of candidates (g_work.candDone, candDoneN)
SRWLOCK g_askLock = SRWLOCK_INIT;               // what the second hook asked for
struct Asked {
    const void* view = nullptr;                 // the view whose map got the bits
    uint32_t *now = nullptr, *before = nullptr; // a bit per object: this scene, the scene before
    size_t words = 0;
    uint32_t bits = 0, n = 0;                   // objects the bit lists are for; groups asked for
    bool pending = false;                       // asked, and that view's scene has not come yet
    int skipped = 0;
    double limit = 0., ring = 0.; bool minDraw = false; uint32_t turn = 0;  // what the candidates were last measured with; counts the scenes
} g_asked;
std::atomic<uint64_t> s_askScenes{0}, s_askGroups{0}, s_askNew{0}, s_askWait{0}, s_askPastDraw{0}, s_askNear{0}, s_askStale{0}, s_askSet{0}, s_askBusy{0}, s_askNoMap{0},
    s_askHidden{0}, s_askUs{0}, s_askWorstUs{0}, s_askCyc{0}, s_askWorstCyc{0}, s_askPlants{0}, s_left{0};
// the engine's gather function: without a group of ours, with such groups, with new ones among them
struct GatherSum { std::atomic<uint64_t> n{0}, us{0}, worst{0}, cyc{0}, worstCyc{0}; } s_gather[3];
std::atomic<const char*> g_broken{nullptr};
std::atomic<int> g_dumpWant{0}, g_dumpDone{0};
SRWLOCK g_pass = SRWLOCK_INIT;                  // one scene at a time; a second one at the same moment is not counted
Work g_work;

struct Sums {
    uint64_t scenes = 0, busy = 0, noLand = 0, gated[kGates] = {};
    uint64_t writeScenes = 0, ours = 0, refused[kRefs] = {}, wrUsSum = 0, wrUsWorst = 0, wrMostTwins = 0, wrMostLines = 0, wrMostPieces = 0;
    Tally sum, last;
    uint64_t farMost = 0, setMost = 0, insideMost = 0, singlesMost = 0, usSum = 0, usWorst = 0, worstWalked = 0, worstNew = 0, sliceWorst = 0, growScenes = 0;
    SweepDone sweep;
    int limitM = kLimitMaxM, ballCm = static_cast<int>(kBaseBall), ballLeast = 1 << 30, ballMost = 0;
    uint64_t scanned = 0, scanCycSum = 0, timed = 0;  // scenes without far land: only their entries' masks were read; scenes whose time counts
    uint64_t arriveScenes = 0, arriveJump = 0, stepJump = 0, playCycWorst = 0, playScenes = 0;  // apart from plain play: loads, journeys, jumps of the view, switched keys
    uint64_t ballSteps = 0, ballSets = 0, mostJump = 0, askShort = 0, askShortMost = 0, fillMostUs = 0, cycSum = 0, cycWorst = 0;
};
SRWLOCK g_sumLock = SRWLOCK_INIT;
Sums g_sums;                                    // since the last report, under g_sumLock
int g_seenMode = 0, g_seenDump = 0, g_ticks = 0, g_seenWrite = 0, g_seenRef = -2, g_seenSettled = -1;  // monitor thread
uint32_t g_seenLanded = 0;
const char* g_saidBroken = nullptr;
int g_seenFit = 0;                              // WaterFarLandFit as last read; monitor thread
bool g_saidFitIdle = false;

// WaterFarLandFit's rule: the key is 0, 1 or 2; anything else counts as 0 (*bad says so).
inline uint32_t LandFitRule(int fit, bool* bad)
{
    *bad = fit < 0 || fit > 2;
    return *bad ? 0u : static_cast<uint32_t>(fit);
}
inline int LandFitOf(uint32_t key) { return static_cast<int>(key & 0xFF); }

// ---- read ----
inline const uint8_t* At(const void* base, size_t off) { return static_cast<const uint8_t*>(base) + off; }
template <class T> inline T Rd(const void* base, size_t off) { T v; memcpy(&v, At(base, off), sizeof v); return v; }
template <class T> inline void Wr(void* base, size_t off, T v) { memcpy(static_cast<uint8_t*>(base) + off, &v, sizeof v); }
// A group of pieces we may take from: reflection rays see it as solid, it is no far field, its places come from the scene's own list.
// (Whether it is forced opaque does not matter: most far tree groups are.)
inline bool IsGroup(const Entry& g) { return (g.mask & kSolidMask) && !(g.mask & kFarMask) && g.basePlace != -1 && !g.matrixNum && g.entries; }
inline double Dist(const double a[3], const double b[3]) { const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return std::sqrt(x * x + y * y + z * z); }
inline double Dist2(const double a[3], const double b[3]) { const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return x * x + y * y + z * z; }
inline bool Finite3(const double a[3]) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); }

// An element of one of the scene's chunked per-object arrays (TScenePrimitiveArray: chunks of 1,024), or nullptr.
const uint8_t* Chunked(const uint8_t* scene, uint32_t off, uint32_t i, size_t size)
{
    const Arr chunks = Rd<Arr>(scene, off);
    const uint32_t n = Rd<uint32_t>(scene, off + sizeof(Arr));
    if (i >= n || !chunks.data || static_cast<int32_t>(i >> 10) >= chunks.num) return nullptr;
    const uint8_t* const chunk = Rd<const uint8_t*>(chunks.data, static_cast<size_t>(i >> 10) * 8);
    if (!chunk) return nullptr;
    const uint8_t* const data = Rd<const uint8_t*>(chunk, 0);
    return data ? data + static_cast<size_t>(i & 1023) * size : nullptr;
}

// The same for many objects in a row: the block of 1,024 it looked at last is remembered.
struct Rows {
    const uint8_t* scene; uint32_t off; size_t size;
    uint32_t block = ~0u; const uint8_t* data = nullptr; uint32_t n = 0;
    const uint8_t* At(uint32_t i)
    {
        if (i >> 10 != block) {
            const uint8_t* const first = Chunked(scene, off, i & ~1023u, size);
            n = Rd<uint32_t>(scene, off + sizeof(Arr));
            data = first;
            block = i >> 10;
        }
        return data && i < n ? data + static_cast<size_t>(i & 1023) * size : nullptr;
    }
};
inline void Fetch(const void* p) { _mm_prefetch(static_cast<const char*>(p), _MM_HINT_T0); }  // a wrong address does no harm

int g_testFailFit = 0;                          // self-test: the n-th growth from now on gets no memory
bool Fit(void** p, size_t* cap, size_t need, size_t elem)
{
    if (need <= *cap && *p) return true;
    if (g_testFailFit && !--g_testFailFit) return false;
    const size_t want = need + need / 2 + 64;
    void* const q = *p ? HeapReAlloc(GetProcessHeap(), 0, *p, want * elem) : HeapAlloc(GetProcessHeap(), 0, want * elem);
    if (!q) return false;
    *p = q;
    *cap = want;
    return true;
}

inline void Push(Work* w, char kind, uint8_t bit, uint32_t prim, uint32_t plant, const Ball& b, double d)
{
    if (w->recN >= kRecCap) { w->recFull = true; return; }
    w->recs[w->recN++] = Rec{kind, bit, prim, plant, b.o[0], b.o[1], b.o[2], b.r, d};
}

// Two entries of one object (the second holds its decal parts and shares the first one's bit memory).
inline bool SameObject(const Entry& a, const Entry& b)
{
    return a.userData == b.userData && a.shape == b.shape && a.basePlace == b.basePlace && a.entries == b.entries && a.bits == b.bits && a.layer != b.layer;
}

// The object's cached entry and its balls, if they are this entry's. (The engine copies the cached entry into the list.)
inline const Ball* BallsOf(const Layout& L, const Arr& prims, const Entry& e)
{
    if (e.userData >= static_cast<uint32_t>(prims.num)) return nullptr;
    const uint8_t* const info = Rd<const uint8_t*>(prims.data, static_cast<size_t>(e.userData) * 8);
    if (!info) return nullptr;
    const Entry c = Rd<Entry>(info, L.infoCached);
    if (c.shape != e.shape || c.basePlace != e.basePlace || c.entries != e.entries) return nullptr;
    const Arr balls = Rd<Arr>(info, L.infoBalls);
    if (!balls.data || balls.num < 0 || static_cast<uint32_t>(balls.num) != e.entries) return nullptr;
    return reinterpret_cast<const Ball*>(balls.data);
}

// A table that grows and stays zero where nothing was written yet.
template <class T> bool FitTable(T** table, size_t* cap, size_t n)
{
    if (*table && n <= *cap) return true;
    const size_t want = n + n / 2 + 64;
    void* const q = *table ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, *table, want * sizeof(T)) : HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, want * sizeof(T));
    if (!q) return false;
    *table = static_cast<T*>(q);
    *cap = want;
    return true;
}
// The memory for this many objects. The balls' memory is a table of blocks: growing copies the table only, what is known stays, and the
// blocks do not move.
bool FitMemo(Work* w, size_t objects) { return FitTable(&w->memo, &w->memoCap, objects / kMemoChunk + 1) && FitTable(&w->keepAt, &w->keepAtCap, objects + 1); }
// One object's place in such a table of blocks; its block is made when first needed (all zero). nullptr = no memory.
template <class T> T* InTable(T** table, uint32_t prim)
{
    T*& block = table[prim / kMemoChunk];
    if (!block) block = static_cast<T*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, kMemoChunk * sizeof(T)));
    return block ? block + prim % kMemoChunk : nullptr;
}

// The group at this object number as last looked up, or nullptr.
inline const Keep* KeepOf(const Work* w, uint32_t prim)
{
    const uint32_t at = prim < w->keepAtCap ? w->keepAt[prim] : 0;
    const Keep* const k = at ? &w->keeps[at - 1] : nullptr;
    return k && k->prim == prim && k->gen == w->keepGen && k->kind != kUnknown ? k : nullptr;
}
// Its place to write down what is looked up now; kUnknown when nothing of this scene is known of it. nullptr = none free.
Keep* KeepFor(Work* w, uint32_t prim)
{
    if (!w->keeps && !(w->keeps = static_cast<Keep*>(VirtualAlloc(nullptr, kMaxKeeps * sizeof(Keep), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)))) return nullptr;
    if (!w->keepMemo && !(w->keepMemo = static_cast<KeepMemo*>(VirtualAlloc(nullptr, kMaxKeeps * sizeof(KeepMemo), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)))) return nullptr;
    if (prim >= w->keepAtCap) return nullptr;
    uint32_t at = w->keepAt[prim];
    if (!at || w->keeps[at - 1].prim != prim) {
        at = 0;
        if (w->keepN < kMaxKeeps) at = ++w->keepN;
        for (int i = 0; !at && i < 64; ++i) {   // full: one that was not met for longer than every group's turn takes
            const uint32_t h = w->keepHand++ % kMaxKeeps;
            const Keep& old = w->keeps[h];
            if (w->sceneNo - old.seen <= 2 * kLookAgain) continue;
            if (old.prim < w->keepAtCap && w->keepAt[old.prim] == h + 1) w->keepAt[old.prim] = 0;
            at = h + 1;
        }
        if (!at) return nullptr;
        w->keeps[at - 1] = Keep{};
        w->keeps[at - 1].prim = prim;
        w->keepAt[prim] = at;
    }
    Keep* const k = &w->keeps[at - 1];
    if (k->gen != w->keepGen) { k->gen = w->keepGen; k->kind = kUnknown; }  // its sets were the other scene's
    return k;
}

// Room in this scene's slot for a group's two sets and the engine's bits: the room it has, or a new one behind all others. The slot's memory
// may move here: offsets only. false = none (`w` says why: the scene is the game's).
bool SetsRoom(Work* w, uint32_t words, uint32_t* off)
{
    const size_t need = w->setUsed + 3 * static_cast<size_t>(words);
    if (need > kMaxBitWords) { w->over = "more groups or plants to take than the limits"; return false; }
    if (!FitBits(w->slot, need)) { w->memFail = true; return false; }
    *off = static_cast<uint32_t>(w->setUsed);
    w->setUsed = need;
    return true;
}
bool SetsFor(Work* w, Keep* k, uint32_t words, uint32_t* off)
{
    if (k->kind == kSets && (k->n + 31) / 32 == words) { *off = k->off; return true; }
    k->kind = kUnknown;                         // until it is written down (Note)
    if (!SetsRoom(w, words, &k->off)) return false;
    *off = k->off;
    return true;
}
// At a scene's start, once in a long while: rooms nobody owns any more (groups that changed their size or made room for others) are thrown out.
// The sets that are kept move into new memory; nobody reads the old one: the engine has waited for this scene's last upload.
void Tidy(Work* w)
{
    if (w->setUsed <= w->setsFull) return;
    size_t live = 0;
    for (uint32_t i = 0; i < w->keepN; ++i)
        if (w->keeps[i].gen == w->keepGen && w->keeps[i].kind == kSets) live += 3 * static_cast<size_t>((w->keeps[i].n + 31) / 32);
    if (live * 2 > w->setUsed) { w->setsFull = 2 * w->setUsed; return; }
    const size_t want = live + live / 2 + 1024;
    uint32_t* const q = static_cast<uint32_t*>(HeapAlloc(GetProcessHeap(), 0, want * 4));
    if (!q) return;
    size_t at = 0;
    for (uint32_t i = 0; i < w->keepN; ++i) {
        Keep& k = w->keeps[i];
        if (k.gen != w->keepGen || k.kind != kSets) continue;
        const size_t words = 3 * static_cast<size_t>((k.n + 31) / 32);
        memcpy(q + at, w->slot->bits + k.off, words * 4);
        k.off = static_cast<uint32_t>(at);
        at += words;
    }
    HeapFree(GetProcessHeap(), 0, w->slot->bits);
    w->slot->bits = q;
    w->slot->bitCap = want;
    w->setUsed = at;
    w->setsFull = 4 * at > kSetsFull ? 4 * at : kSetsFull;
}

// What a scene writes for one group.
struct Take { uint32_t nFar, nBorder, lastFar, lastBorder; uint8_t action, live; };
Take TakeOf(const GroupPlan& p, uint8_t mode, bool second, uint32_t* farBits, const uint32_t* borderBits, uint32_t words)
{
    Take t{p.n[kFar], p.n[kBorder] + p.insideTaken, p.lastFar, p.lastBorder, p.action, static_cast<uint8_t>(p.live != 0)};
    if (mode == kWriteNoShade && farBits && (p.action & kTwinBorder)) {  // without shade: one set, one twin with 20h
        for (uint32_t k = 0; k < words; ++k) farBits[k] |= borderBits[k];
        if (t.lastBorder > t.lastFar) t.lastFar = t.lastBorder;
        t.action = static_cast<uint8_t>(p.live || second ? kTwinFar : kInPlace);
        t.nFar += t.nBorder;
        t.nBorder = 0;
    }
    return t;
}
inline bool SameTake(const Keep& k, const Take& t)
{
    return k.nFar == t.nFar && k.nBorder == t.nBorder && k.lastFar == t.lastFar && k.lastBorder == t.lastBorder && k.action == t.action && k.live == t.live;
}

// What was just looked up is written down: the group is known by this from now on (Stands).
inline void Note(const Work* w, Keep* k, const Entry& g, const void* info, const PrimBounds& pb, bool asked, bool second, uint8_t kind)
{
    k->info = info; k->shape = g.shape; k->base = g.basePlace; k->n = g.entries;
    memcpy(k->at, pb.b.o, 24); k->at[3] = pb.b.r; k->minDraw = pb.minDraw;
    k->asked = asked; k->second = second; k->hasBits = g.bits != nullptr; k->kind = kind;
    k->seen = w->sceneNo;
}
inline float RoundUp(double v) { const float f = static_cast<float>(v); return static_cast<double>(f) < v ? std::nextafter(f, 3e38f) : f; }
inline float RoundDown(double v) { const float f = static_cast<float>(v); return static_cast<double>(f) > v ? std::nextafter(f, -3e38f) : f; }
// ... with what the camera and the rule are now. slack: cm; one is taken off for the rounding.
inline void Decided(const Work* w, Keep* k, const Rule& r, double slack, double under, double over)
{
    for (int i = 0; i < 3; ++i) k->v[i] = static_cast<float>(r.v[i]);
    k->stamp = w->ruleStamp;
    k->slack = slack > 1. ? static_cast<float>(slack - 1.) : 0.f;
    k->under = RoundUp(under);
    k->over = RoundDown(over);
}
inline double Moved2(const Keep& k, const Rule& r) { const double x = k.v[0] - r.v[0], y = k.v[1] - r.v[1], z = k.v[2] - r.v[2]; return x * x + y * y + z * z; }
// The rule of then takes the same pieces as the one of now, seen from the same place.
inline bool SameRule(const Work& w, const Keep& k, const Rule& r)
{
    return k.stamp == w.ruleStamp && (r.byAngle || (static_cast<double>(k.under) < r.minBall && r.minBall <= static_cast<double>(k.over)));
}
inline bool Within(const Keep& k, const Rule& r) { const double s = k.slack; return Moved2(k, r) <= s * s; }

// Is the entry still the group that was looked up, and may its sets be taken as they are? info, pb: its object and bounds now. share: this scene may still
// decide asked groups anew. kAnew = no; kTurn = yes, but it is looked up again all the same; kOlder = an asked group that waits for its turn;
// kNear50 = an asked group, the camera has moved less than kKeepMove; kStays = the sets are the ones a new look gives.
enum Stand : uint8_t { kAnew, kTurn, kOlder, kNear50, kStays };
inline Stand Stands(const Work& w, const Keep& k, const Entry& g, const void* info, const PrimBounds* pb, bool asked, bool second, const Rule& r, bool share)
{
    if (!info || k.info != info || k.shape != g.shape || k.base != g.basePlace || k.n != g.entries || k.asked != static_cast<uint8_t>(asked) || k.second != static_cast<uint8_t>(second) ||
        k.hasBits != static_cast<uint8_t>(g.bits != nullptr)) return kAnew;
    const uint32_t words = (g.entries + 31) / 32;
    if (g.bits ? g.bitWords <= 0 || static_cast<uint32_t>(g.bitWords) < words : g.entries > 1) return kAnew;
    const bool turn = (g.userData + w.sceneNo) % kLookAgain == 0;
    if (k.kind == kNoTrees) return turn ? kTurn : kStays;
    if (!pb || memcmp(k.at, pb->b.o, 24) || k.at[3] != pb->b.r || k.minDraw != pb->minDraw) return kAnew;
    const bool rule = SameRule(w, k, r), exact = rule && Within(k, r);
    if (asked) {
        if (exact || (rule && Moved2(k, r) <= kKeepMove * kKeepMove)) return turn ? kTurn : exact ? kStays : kNear50;
        if (share && (g.userData + w.sceneNo) % w.period == 0) return kAnew;
        return turn ? kTurn : kOlder;
    }
    if (!exact) return kAnew;
    if (k.kind == kSets && g.bits) {
        const uint32_t* const then = w.slot->bits + k.off + 2 * static_cast<size_t>(words);
        for (uint32_t i = 0; i < words; ++i)
            if (g.bits[i] != then[i]) return kAnew;
    }
    return turn ? kTurn : kStays;
}

// The memory the next entries' comparisons read, asked for in time: in three steps, each needs what the one before has fetched.
inline void Ahead(const Work* w, const Entry* e, int32_t num, int32_t i, const Arr& prims, Rows* bounds, Rows* places)
{
    if (i + 24 < num) {
        const uint32_t p = e[i + 24].userData;
        if (p < static_cast<uint32_t>(prims.num)) Fetch(prims.data + static_cast<size_t>(p) * 8);
        if (p < w->keepAtCap) Fetch(w->keepAt + p);
    }
    if (i + 16 < num) {
        const Entry& g = e[i + 16];
        if (g.mask == kFarMask && g.basePlace == -1) { if (g.userList && g.userNum > 0) Fetch(g.userList); }
        else if (const uint32_t at = g.userData < w->keepAtCap ? w->keepAt[g.userData] : 0) { Fetch(&w->keeps[at - 1]); Fetch(w->keeps[at - 1].v); }
    }
    if (i + 8 < num) {
        const Entry& g = e[i + 8];
        if (g.mask == kFarMask && g.basePlace == -1) {
            const uint32_t p = g.userList && g.userNum > 0 ? g.userList[0] : g.userData;
            if (const uint8_t* const m = p < static_cast<uint32_t>(prims.num) ? places->At(p) : nullptr) { Fetch(m); Fetch(m + 64); }
        } else if (const uint32_t at = g.userData < w->keepAtCap ? w->keepAt[g.userData] : 0) {
            const Keep& k = w->keeps[at - 1];
            if (k.kind == kNoTrees) return;     // its bounds are not asked for
            if (const uint8_t* const b = bounds->At(g.userData)) { Fetch(b); Fetch(b + offsetof(PrimBounds, minDraw)); }
            if (k.kind == kSets && !k.asked && g.bits && w->slot) { Fetch(g.bits); Fetch(w->slot->bits + k.off + 2 * static_cast<size_t>((k.n + 31) / 32)); }
        }
    }
}

// Where the trees of one group lie, from the memory; read anew when the group is not the one remembered, or when its turn comes.
// *budget: balls that may still be read anew in this scene. nullptr = not known yet, and nothing left to read it with.
const Memo* TreesOf(Work* w, uint32_t prim, const void* info, const Ball* balls, uint32_t n, int32_t base, const Ball& group, double minBall, uint32_t* budget, uint64_t* renewed)
{
    if (!*budget && !w->memo[prim / kMemoChunk]) return nullptr;
    Memo* const m = InTable(w->memo, prim);
    if (!m) return nullptr;
    const float at[4] = {static_cast<float>(group.o[0]), static_cast<float>(group.o[1]), static_cast<float>(group.o[2]), static_cast<float>(group.r)};
    const bool known = m->read && m->info == info && m->balls == balls && m->num == n && m->base == base && !memcmp(m->at, at, sizeof at);
    if (known && (w->sceneNo + prim) % kMemoScenes) return m;
    if (!*budget) return known ? m : nullptr;
    uint32_t trees = 0, first = 0, end = 0;
    double most = 0.;
    for (uint32_t i = 0; i < n; ++i) {
        if (!(balls[i].r >= minBall)) continue;
        if (!trees++) first = i;
        end = i + 1;
        if (balls[i].r > most) most = balls[i].r;
    }
    const uint32_t id = known ? m->id : ++w->memoIds;
    *m = Memo{info, balls, n, base, trees, first, end, static_cast<float>(most) + 1.f, {at[0], at[1], at[2], at[3]}, id, ++w->memoReads};
    if (!m->read) m->read = ++w->memoReads;     // 0 stays "never read"
    *budget = n < *budget ? *budget - n : 0;
    *renewed += n;
    return m;
}

// Does a slice of the sweep run in this scene? Starts a new sweep when it is time for one.
bool SweepBegin(const Arr& prims, const Rule& rule, Work* w, uint64_t now)
{
    Sweep& s = w->sweep;
    if (s.at >= 0) return true;
    // with the second hook the list must follow a travel quickly; while nothing changed it is looked through less often, and at an arrival
    // one sweep follows the other until the limit is set
    const bool still = static_cast<uint64_t>(prims.num) == s.total && s.stamp == w->ruleStamp && s.ball == rule.minBall && Dist2(s.v, rule.v) <= kSweepMove * kSweepMove;
    const uint64_t rest = !g_writeInstalled ? 1000000u : w->arriving && !w->loading && !w->menu && g_lastOurs.load(std::memory_order_relaxed) ? 0u : still && !w->loading ? kSweepRest : kSweepEvery;
    if (s.started && now - s.started < rest) return false;
    s = Sweep{};
    s.at = 0;
    memcpy(s.v, rule.v, sizeof s.v);
    s.stamp = w->ruleStamp;
    s.ball = rule.minBall;
    s.began = w->sceneNo;
    s.started = now ? now : 1;
    s.total = static_cast<uint64_t>(prims.num);
    return true;
}

// One slice of the sweep over the objects the engine did not take. used: balls this scene has looked at already: a scene with much work of
// its own gives the sweep less (at least a quarter of its share).
void SweepSlice(const Layout& L, const void* view, const uint8_t* scene, const Arr& prims, const Arr& flags, const Rule& rule, Work* w, uint64_t used)
{
    Sweep& s = w->sweep;
    // the view's bit per object: 1 = the engine looked at it for this scene
    const uint8_t* const own = At(view, L.viewSeen);
    const uint32_t* const other = Rd<const uint32_t*>(own, 16);
    const uint32_t* const seen = Rd<int32_t>(own, 24) != prims.num ? nullptr : other ? other : reinterpret_cast<const uint32_t*>(own);
    s.noBits |= !seen;
    // 1/16 of the scene as it is now (a sweep begun in a small scene, the main menu, crawled through the world for minutes)
    const int64_t step = prims.num > 16 ? (static_cast<int64_t>(prims.num) + 15) / 16 : 1;
    int64_t end = s.at + step;
    if (end > prims.num) end = prims.num;
    const bool census = w->arriving;            // every piece by its size, also those of groups the engine has taken
    const uint32_t most = kSweepBalls * (w->loading ? kLoadFactor : 1), share = census ? most : used < most - most / 4 ? most - static_cast<uint32_t>(used) : most / 4;
    uint32_t budget = share;
    uint64_t looked = 0;
    const auto miss = [&](char kind, uint8_t why, int64_t p, uint32_t i, const Ball& b, double d2) {
        if (s.missN < kMissCap && w->miss) w->miss[s.missN++] = Rec{kind, why, static_cast<uint32_t>(p), i, b.o[0], b.o[1], b.o[2], b.r, std::sqrt(d2)};
        else s.cut = true;
    };
    Rule soon = rule;
    soon.minBall -= 50.;
    int64_t p = s.at;
    for (; p < end && looked < share; ++p) {
        ++s.objects;
        const uint8_t f = flags.data[p];
        if (f & (kPrimExcluded | kPrimFar)) continue;
        // a group taken only because the second hook asked is still one the engine would not take
        const bool asked = w->asked && static_cast<uint32_t>(p) < w->askedBits && (w->asked[static_cast<size_t>(p) / 32] >> (static_cast<uint32_t>(p) % 32) & 1);
        // taken by the engine itself: not missing, but still a candidate for the second hook, so that its trees do not drop out of
        // the water for a sweep's time when its bounds leave the circle
        const bool taken = !asked && (w->marks[static_cast<size_t>(p) / 32] >> (static_cast<uint32_t>(p) % 32) & 1);
        if (taken && !w->cand) continue;
        if (!(f & kPrimCached)) {               // no group: a single piece, or something that moves
            if (taken || !(f & kPrimStatic)) continue;
            const uint8_t* const at = Chunked(scene, L.bounds, static_cast<uint32_t>(p), sizeof(PrimBounds));
            if (!at) continue;
            const Ball b = Rd<Ball>(at, 0);
            const double d2 = Dist2(b.o, rule.v);
            if (!IsWanted(rule, b.r, d2) || d2 > rule.limit * rule.limit || !Outside(rule, d2, b.r)) continue;
            if (s.solos++ < kSoloCap) miss('O', 0, p, 0, b, d2);
            continue;
        }
        // its bounds first: they lie side by side for all objects, the object itself does not
        const uint8_t* const pbAt = Chunked(scene, L.bounds, static_cast<uint32_t>(p), sizeof(PrimBounds));
        if (!pbAt) continue;
        const PrimBounds pb = Rd<PrimBounds>(pbAt, 0);
        const double gd = Dist(pb.b.o, rule.v);
        if (gd - pb.b.r > rule.limit + kCandMargin) continue;
        if (taken && gd + pb.b.r <= rule.ring - kCandMargin) continue;  // wholly inside the ring: never one to ask for
        const uint8_t* const info = Rd<const uint8_t*>(prims.data, static_cast<size_t>(p) * 8);
        if (!info) continue;
        const Entry c = Rd<Entry>(info, L.infoCached);
        if (!c.entries) { s.noEntry += !taken; continue; }
        if (!IsGroup(c) || c.gpuPlaces) continue;
        const Arr balls = Rd<Arr>(info, L.infoBalls);
        if (!balls.data || balls.num < 0 || static_cast<uint32_t>(balls.num) != c.entries) { s.oddBalls += !taken; continue; }
        const Ball* const b = reinterpret_cast<const Ball*>(balls.data);
        uint64_t renewed = 0;
        if (!budget) budget = 1;                // the slice ends by "looked", not by a group left out
        const Memo* const m = TreesOf(w, static_cast<uint32_t>(p), info, b, c.entries, c.basePlace, pb.b, kBaseBall, &budget, &renewed);
        if (!m) break;                          // no memory: this object again in the next scene
        looked += renewed + (m->end - m->first);
        if (!m->trees) continue;
        const double ex = pb.b.o[0] + 0.5 * pb.b.e[0] - rule.v[0], ey = pb.b.o[1] + 0.5 * pb.b.e[1] - rule.v[1], ez = pb.b.o[2] + 0.5 * pb.b.e[2] - rule.v[2];
        const Miss why = taken ? kOpen : !asked && seen && (seen[p / 32] >> (p % 32) & 1)                                                                          ? kBitSet
                         : pb.maxCull > 0.f && static_cast<double>(pb.maxCull) < gd                                                                ? kPastDraw
                         : rule.minDrawOn && pb.minDraw > 0.f && ex * ex + ey * ey + ez * ez < static_cast<double>(pb.minDraw) * pb.minDraw ? kNearDraw
                                                                                                                                                   : kOpen;
        uint32_t wanted = 0;
        bool near1 = false;                     // a tree a little beyond the limit or a little inside the ring: soon one of ours
        for (uint32_t i = m->first; i < m->end; ++i) {
            const double d2 = Dist2(b[i].o, rule.v);
            if (census && why == kOpen && d2 <= rule.limit * rule.limit && Outside(rule, d2, b[i].r)) {
                const int k = SizeClass(rule, b[i].r, d2);
                if (k >= 0) ++s.size[k];
            }
            // a candidate already a little before the safety limit's smallest ball comes down to it
            if (!IsWanted(soon, b[i].r, d2)) continue;
            if (d2 <= (rule.limit + kCandMargin) * (rule.limit + kCandMargin) && (rule.ring - kCandMargin - b[i].r < 0. || d2 > (rule.ring - kCandMargin - b[i].r) * (rule.ring - kCandMargin - b[i].r))) near1 = true;
            if (taken) {
                if (near1 && !census) break;
                continue;
            }
            if (d2 > rule.limit * rule.limit || !IsWanted(rule, b[i].r, d2)) continue;
            if (!Outside(rule, d2, b[i].r)) { ++s.inside; continue; }
            ++wanted;
            miss('M', why, p, i, b[i], d2);
        }
        if (near1 && why != kBitSet && w->cand) {
            if (s.candN < kCandCap) w->cand[s.candN++] = Cand{static_cast<uint32_t>(p), c.entries, info};
            else s.candCut = true;
        }
        if (taken || !wanted) continue;
        ++s.groups[why];
        s.trees[why] += wanted;
        s.ones += c.entries == 1;
        if (!c.shape) { ++s.noShapeGroups; s.noShapeTrees += wanted; }
    }
    s.at = p;
    if (p >= prims.num) {
        const uint64_t sweeps = w->done.sweeps + 1;
        static_cast<SweepNums&>(w->done) = s;
        w->done.sweeps = sweeps;
        Rec* const full = w->miss;              // the two lists change places: nothing is copied
        w->miss = w->missDone;
        w->missDone = full;
        AcquireSRWLockExclusive(&g_candLock);   // ... and the candidates for the second hook
        Cand* const cands = w->cand;
        w->cand = w->candDone;
        w->candDone = cands;
        w->candDoneN = s.candN;
        ReleaseSRWLockExclusive(&g_candLock);
        s.at = -1;
        w->swept = true;
    }
}

// Is this scene one of an arrival (LimitSet)? Behind the loading screen; another ray tracing scene; the scene before was not ours (a house, the
// key, a setting); another test value; the view jumped. A sweep of its own then begins at once, and again when the loading screen goes. While a menu, the map or a
// dialogue holds the game nothing begins and nothing ends: their pictures are taken from other places.
void Arrive(Work* w, const Rule& rule, const void* rtScene)
{
    if (w->menu) {
        if (w->arriving) w->arriveAt = w->sceneNo + 1;  // no sweep with a slice from this scene is a whole one
        return;
    }
    const bool jumped = w->camKnown && Dist2(w->cam, rule.v) > kViewJump * kViewJump;
    memcpy(w->cam, rule.v, sizeof w->cam);
    w->camKnown = true;
    const bool landed = w->wasLoading && !w->loading, switched = w->modeWas != w->mode;
    w->modeWas = w->mode;
    if (!w->loading && !landed && !jumped && !switched && w->keepScene == rtScene && g_lastOurs.load(std::memory_order_relaxed)) return;
    if (!w->arriving || landed) w->sweep = Sweep{};
    if (!w->arriving) w->limit.radiusM = kLimitMaxM;  // a step at a time from here, if the largest ball does not do (LimitSet)
    w->arriving = true;
    w->arriveAt = w->sceneNo;
}

// Test 6: a group whose sets were taken as they are is decided anew from its object, every ball of it, and compared with them. This is the
// proof that the comparison (Stands) misses nothing; "proofdiff" in the log must stay 0.
void Prove(const Layout& L, const Arr& prims, const Entry& g, const Keep& k, const PrimBounds* pb, bool asked, bool second, const Rule& rule, Work* w, Tally* t)
{
    const uint32_t words = (g.entries + 31) / 32;
    void* p = w->trial;
    if (!Fit(&p, &w->trialCap, 2 * static_cast<size_t>(words), 4)) return;
    w->trial = static_cast<uint32_t*>(p);
    ++t->proofLooked;
    const Ball* const b = BallsOf(L, prims, g);
    if (!b || !pb) { ++t->proofDiff; return; }
    GroupPlan plan;
    uint32_t *const farBits = w->trial, *const borderBits = farBits + words;
    DecideGroup(rule, b, g.entries, g.bits, pb->minDraw, second && !asked, farBits, borderBits, &plan, 0, ~0u, asked);
    const Take a = TakeOf(plan, w->mode, second && !asked, farBits, borderBits, words);
    const bool same = k.kind == kSets ? SameTake(k, a) && !memcmp(farBits, w->slot->bits + k.off, 2 * static_cast<size_t>(words) * 4) : a.action == kLeave;
    t->proofDiff += !same;
}

// The whole pass over one scene: read, decide, count. Writes nothing but our own memory. false = a read faulted; *why = a check that
// does not hold (both switch the key off). (No C++ objects: __try needs a plain frame.)
bool Pass(const Layout& L, const void* view, const void* rtScene, Work* w, Tally* t, const char** why, uint64_t now, uint64_t* sliceUs)
{
    __try {
        const uint64_t c0 = __rdtsc();          // where the time goes (log: "parts")
        // ---- read: the frame's lists and numbers
        const Arr list = Rd<Arr>(rtScene, L.rtList), cmds = Rd<Arr>(view, L.viewCmds);
        const CullIn c = Rd<CullIn>(view, L.viewCull);
        const uint8_t* const scene = At(rtScene, 0) - L.sceneRt;
        const Arr prims = Rd<Arr>(scene, L.prims), proxies = Rd<Arr>(scene, L.proxies), flags = Rd<Arr>(scene, L.rtFlags);
        if (list.num < 0 || list.num > list.max || list.num > 4000000 || (list.num && !list.data)) { *why = "the scene's entry list is not as known"; return true; }
        if (cmds.num < 0 || cmds.num > cmds.max || cmds.num > 16000000 || (cmds.num && !cmds.data)) { *why = "the view's list of command lines is not as known"; return true; }
        if (prims.num < 0 || prims.num > 8000000 || prims.num != proxies.num || prims.num != flags.num || (prims.num && (!prims.data || !flags.data))) {
            *why = "the scene's object lists are not as known";
            return true;
        }
        if (c.mode > 3 || !std::isfinite(c.radius) || !Finite3(c.origin) || c.all > 1 || c.byOr > 1 || c.useGroups > 1 || c.minDraw > 1) { *why = "the view's culling numbers are not as known"; return true; }
        memcpy(t->v, c.origin, sizeof t->v);
        t->radius = c.radius;
        t->entryNum = static_cast<uint64_t>(list.num); t->entryMax = static_cast<uint64_t>(list.max);
        t->lineNum = static_cast<uint64_t>(cmds.num); t->lineMax = static_cast<uint64_t>(cmds.max);
        t->objects = static_cast<uint64_t>(prims.num);
        t->gate = Gate(c);
        if (t->gate) return true;
        Rule rule;
        memcpy(rule.v, c.origin, sizeof rule.v);
        rule.ring = static_cast<double>(c.radius) - kRingLess;
        rule.minDrawOn = c.minDraw != 0;
        rule.insideToo = w->mode == kWriteInside;
        const Entry* const e = reinterpret_cast<const Entry*>(list.data);
        if (w->mode) {
            // the engine's debug list (one line per entry, a debug view) would not know our twins: such a scene is the game's
            const Arr dbg = Rd<Arr>(rtScene, L.rtList + sizeof(Arr));
            t->debugData = dbg.num > 0 || Rd<uint8_t>(rtScene, L.rtList + 2 * sizeof(Arr)) != 0;
            // asked twice for the same list (no new frame between): its last entry is a twin of ours. Nothing is added a second time
            if (list.num > 0) {
                const Entry& last = e[list.num - 1];
                const Slot& s = *w->slot;
                const uint8_t* const lb = reinterpret_cast<const uint8_t*>(last.bits);
                const uint8_t* const lm = static_cast<const uint8_t*>(last.matrices);
                const uint8_t* const lp = reinterpret_cast<const uint8_t*>(last.places);
                const uint8_t *const b0 = reinterpret_cast<const uint8_t*>(s.bits), *const b1 = reinterpret_cast<const uint8_t*>(s.bits + s.bitCap);
                t->twice = (s.bits && ((lb >= b0 && lb < b1) || (lp >= b0 && lp < b1))) || (s.mats && lm >= s.mats && lm < s.mats + s.matCap);
            }
            if (t->debugData || t->twice) w->mode = kWriteOff;  // counted only
        }
        // a world without far land (houses, dungeons, the main menu), known from the scene before: only look whether it has come back
        if (w->mode && w->mode != kWriteTrees && !w->dump && !w->hadLand) {
            int32_t i = 0;
            while (i < list.num && !(e[i].mask & kFarMask)) ++i;
            if (i == list.num) {
                t->scanned = 1;
                w->sweep = Sweep{};
                return true;
            }
        }
        ++w->sceneNo;
        if (w->mode) Arrive(w, rule, rtScene);
        LimitRule(w->limit, w->mode == kWriteAngle, &rule);

        void* p = w->marks;
        if (!Fit(&p, &w->markWords, static_cast<size_t>(prims.num) / 32 + 1, 4)) { t->gate = kGateNoMem; return true; }
        w->marks = static_cast<uint32_t*>(p);
        memset(w->marks, 0, (static_cast<size_t>(prims.num) / 32 + 1) * 4);
        p = w->lines;
        if (!Fit(&p, &w->lineCap, static_cast<size_t>(list.num) + 1, 2)) { t->gate = kGateNoMem; return true; }
        w->lines = static_cast<uint16_t*>(p);
        memset(w->lines, 0, (static_cast<size_t>(list.num) + 1) * 2);

        if (!FitMemo(w, static_cast<size_t>(prims.num))) { t->gate = kGateNoMem; return true; }
        // another scene: object numbers mean other groups there; another slot: the sets are not in it
        if (w->keepScene != rtScene || (w->mode && w->keepSlot != w->slot)) {
            w->keepScene = rtScene;
            w->setUsed = 0;
            ++w->keepGen;
        }
        if (w->mode) w->keepSlot = w->slot;
        if (w->mode) Tidy(w);
        const uint32_t more = w->loading ? kLoadFactor : 1, askShare = kAskBalls * more;
        uint32_t budget = kNewBalls * more;
        {                                       // another rule (a test value, the reach): what was kept is decided anew. The smallest ball is none of it:
                                                // only the groups with a piece between the old and the new one change (SameRule)
            const uint8_t rf = static_cast<uint8_t>((rule.minDrawOn ? 1 : 0) | (rule.insideToo ? 2 : 0) | (rule.byAngle ? 4 : 0) | (w->mode == kWriteNoShade ? 8 : 0));
            const double byAngle = rule.byAngle ? rule.minBall : 0.;
            if (w->ruleWas[0] != rule.ring || w->ruleWas[1] != rule.limit || w->ruleWas[2] != byAngle || w->ruleFlags != rf) ++w->ruleStamp;
            w->ruleWas[0] = rule.ring; w->ruleWas[1] = rule.limit; w->ruleWas[2] = byAngle; w->ruleFlags = rf;
        }
        w->sweeping = SweepBegin(prims, rule, w, now);
        const bool marks = w->sweeping || w->dump;  // which objects have an entry: only the sweep and the list of every group ask
        w->askWalked = 0;

        // the command lines per entry: a twin needs its source's lines again
        const Line* const line = reinterpret_cast<const Line*>(cmds.data);
        for (int32_t i = 0; i < cmds.num; ++i) {
            if (line[i].entry >= static_cast<uint32_t>(list.num)) { *why = "a command line names an entry outside the list"; return true; }
            if (w->lines[line[i].entry] != 0xFFFF) ++w->lines[line[i].entry];
        }

        if (w->mode) {
            p = w->twinA;
            if (!Fit(&p, &w->twinCapA, static_cast<size_t>(list.num) + 1, 4)) w->memFail = true;
            w->twinA = static_cast<int32_t*>(p);
            p = w->twinB;                       // a size of its own: one of the two may have grown without the other
            if (!Fit(&p, &w->twinCapB, static_cast<size_t>(list.num) + 1, 4)) w->memFail = true;
            w->twinB = static_cast<int32_t*>(p);
            p = w->outs;
            if (!Fit(&p, &w->outCap, static_cast<size_t>(list.num) + 1, 4)) w->memFail = true;
            w->outs = static_cast<int32_t*>(p);
            p = w->plans;
            if (!Fit(&p, &w->planCap, static_cast<size_t>(list.num) + 1, sizeof(Plan))) w->memFail = true;
            w->plans = static_cast<Plan*>(p);
            if (w->memFail) w->mode = kWriteOff;
        }
        Rows boundRows{scene, L.bounds, sizeof(PrimBounds)}, placeRows{scene, L.transforms, kMatrixSize};

        const uint64_t c1 = __rdtsc();
        t->cycLists = c1 - c0;

        // ---- read and decide, entry by entry
        for (int32_t i = 0; i < list.num; ++i) {
            if (w->mode) Ahead(w, e, list.num, i, prims, &boundRows, &placeRows);
            const Entry& g = e[i];
            ++t->groups;
            t->entries += g.entries;
            t->gpu30 += g.gpuPlaces != nullptr;
            const bool merged = g.userList && g.userNum > 0;
            // taken by the engine only because the second hook asked: never a part of the near scene
            bool asked = false;
            if (merged) {
                if (static_cast<uint32_t>(g.userNum) < g.entries) { *why = "a merged entry has fewer object numbers than pieces"; return true; }
                for (uint32_t k = 0; marks && k < g.entries; ++k)
                    if (g.userList[k] < static_cast<uint32_t>(prims.num)) w->marks[g.userList[k] / 32] |= 1u << (g.userList[k] % 32);
            } else if (g.userData < static_cast<uint32_t>(prims.num) && (flags.data[g.userData] & kPrimCached)) {
                if (marks) w->marks[g.userData / 32] |= 1u << (g.userData % 32);
                asked = w->asked && g.userData < w->askedBits && (w->asked[g.userData / 32] >> (g.userData % 32) & 1);
                if (asked && w->mode && g.mask && !(g.mask & kFarMask)) w->outs[w->outN++] = i;  // out of the frame, unless it is changed in place
            }

            if (g.mask & kFarMask) {            // the far field
                if (g.mask != kFarMask) { ++t->landMask; continue; }  // the engine gives the far field exactly this one bit (RayTracingInstanceMask.cpp)
                if (g.basePlace == -1) {        // far land: pieces with an object number each; step 4 gives each entry a twin with own places
                    const uint64_t l0 = __rdtsc();
                    ++t->landGroups;
                    t->landPieces += g.entries;
                    t->landLines += w->lines[i];
                    t->landGpu += g.gpuPlaces != nullptr;
                    for (uint32_t k = 0; k < g.entries && !w->mode; ++k) {  // where the pieces lie: asked while only counting
                        const uint32_t prim = merged ? g.userList[k] : g.userData;
                        const uint8_t* const m = Chunked(scene, L.transforms, prim, kMatrixSize);
                        const uint8_t* const pbAt = Chunked(scene, L.bounds, prim, sizeof(PrimBounds));
                        if (!m || !pbAt) continue;
                        double at[3];
                        memcpy(at, m + kMatrixPlace, sizeof at);
                        if (!Finite3(at)) continue;
                        ++t->landPlaced;
                        const Ball b = Rd<Ball>(pbAt, 0);
                        t->landInside += std::fabs(at[0] - b.o[0]) <= b.e[0] + 1. && std::fabs(at[1] - b.o[1]) <= b.e[1] + 1. && std::fabs(at[2] - b.o[2]) <= b.e[2] + 1.;
                    }
                    // the twin's plan: our own matrices, each piece's place from the scene's list, 1.5 m lower. Any land entry that
                    // cannot be twinned makes the whole scene the game's (land with holes would show sky).
                    if (w->mode && w->mode != kWriteTrees && g.entries) {
                        const uint16_t ln = w->lines[i];
                        bool ok = !g.gpuPlaces && !g.localBounds && !g.matrixNum && !g.matrices && !g.bits && g.shape && (merged || g.userData < static_cast<uint32_t>(prims.num));
                        if (ok && (!ln || ln == 0xFFFF)) { ok = false; ++t->landNoLines; }
                        if (w->landN >= kMaxLand || w->landPieces + g.entries > kMaxLandPieces) { w->over = "more far land than the limits"; ok = false; }
                        const size_t off = w->matUsed;
                        // WaterFarLandFit: a second block of matrices right behind the first, for the seen twin (at 0: one block, as ever)
                        const size_t copies = w->landFit ? size_t{2} : size_t{1}, block = static_cast<size_t>(g.entries) * kMatrixSize;
                        if (ok && !FitMats(w->slot, off + copies * block)) { w->memFail = true; ok = false; }
                        for (uint32_t k = 0; ok && k < g.entries; ++k) {
                            const uint32_t prim = merged ? g.userList[k] : g.userData;
                            const uint8_t* const m = placeRows.At(prim);
                            if (!m) { ok = false; break; }
                            double mat[16];
                            memcpy(mat, m, sizeof mat);
                            for (const double x : mat) ok = ok && std::isfinite(x);
                            if (copies == 2) {  // the piece's place as the scene has it, before the 1.5 m: bit for bit
                                double up[16];
                                memcpy(up, mat, sizeof up);
                                memcpy(w->slot->mats + off + block + static_cast<size_t>(k) * kMatrixSize, up, sizeof up);
                            }
                            mat[kMatrixZ / 8] -= kLandLower;
                            memcpy(w->slot->mats + off + static_cast<size_t>(k) * kMatrixSize, mat, sizeof mat);
                        }
                        void* q = w->lands;
                        if (ok && !Fit(&q, &w->landCap, w->landN + 1, sizeof(LandPlan))) { w->memFail = true; ok = false; }
                        w->lands = static_cast<LandPlan*>(q);
                        if (ok) {
                            w->lands[w->landN++] = LandPlan{i, g.entries, off};
                            w->matUsed = off + copies * block;
                            w->landPieces += g.entries;
                            w->newLines += ln * copies;  // the seen twin gets the entry's lines once more
                        } else if (!w->memFail && !w->over) ++t->landOdd;
                    }
                    t->cycLand += __rdtsc() - l0;
                } else {                        // a far-marked group of plants: not the game's (a test script's copies, while they stand)
                    ++t->copyGroups;
                    t->copyPlants += g.entries;
                    if (w->dump && !merged && !g.matrixNum) {
                        const Ball* const b = BallsOf(L, prims, g);
                        if (b)
                            for (uint32_t k = 0; k < g.entries; ++k)
                                Push(w, 'C', static_cast<uint8_t>(!g.bits || (g.bitWords > static_cast<int32_t>(k / 32) && (g.bits[k / 32] >> (k % 32) & 1))), g.userData, k, b[k], Dist(b[k].o, rule.v));
                    }
                }
                continue;
            }
            // single pieces that are not forced opaque: in no set, but a tree among them would be missed (said by the count alone and in the file)
            if (merged && (!w->mode || w->dump) && g.mask && !(g.flags & kOpaque) && !(i > 0 && e[i - 1].userList == g.userList)) {
                for (uint32_t k = 0; k < g.entries; ++k) {
                    const uint8_t* const at = Chunked(scene, L.bounds, g.userList[k], sizeof(PrimBounds));
                    if (!at) continue;
                    const Ball b = Rd<Ball>(at, 0);
                    const double d2 = Dist2(b.o, rule.v);
                    if (!IsWanted(rule, b.r, d2)) continue;
                    const bool out = Outside(rule, d2, b.r);
                    if (out && d2 > rule.limit * rule.limit) continue;
                    ++(out ? t->singles : t->singlesNear);
                    if (w->dump) Push(w, out ? 'S' : 'T', 1, g.userList[k], k, b, std::sqrt(d2));
                }
                continue;
            }
            if (g.mask && !(g.flags & kOpaque) && !merged && g.entries && (g.basePlace == -1 || g.matrixNum)) ++t->others;  // places of its own: things that move
            // a group of pieces whose places come from the scene's own list: trees, buildings, rocks (the rule is by size)
            if (merged || !IsGroup(g) || !g.shape) continue;
            if (g.gpuPlaces) { ++t->gpuTree; continue; }
            if (i > 0 && SameObject(e[i - 1], g)) { ++t->second; continue; }
            t->askedSeen += asked;
            const bool hasSecond = i + 1 < list.num && SameObject(g, e[i + 1]);
            const uint32_t words = (g.entries + 31) / 32;
            uint32_t farOff = 0;                // the two sets of this group, in the scene's slot
            const Ball* b = nullptr;
            const Memo* m = nullptr;
            Take take{};
            const PrimBounds* const pbAt = reinterpret_cast<const PrimBounds*>(boundRows.At(g.userData));
            const Keep* const as = w->mode && !w->dump ? KeepOf(w, g.userData) : nullptr;
            const void* const info = g.userData < static_cast<uint32_t>(prims.num) ? Rd<const void*>(prims.data, static_cast<size_t>(g.userData) * 8) : nullptr;
            const Stand stand = as ? Stands(*w, *as, g, info, pbAt, asked, hasSecond, rule, w->askWalked < 2 * askShare) : kAnew;
            if (stand > kTurn) {
                // nothing changed since it was looked up: what was decided then, where it was put then
                ++t->cand;
                if (w->proof && stand == kStays && (g.userData + w->sceneNo) % kProofShare == 0) Prove(L, prims, g, *as, pbAt, asked, hasSecond, rule, w, t);
                if (as->kind == kNoTrees) continue;
                if (as->kind == kAllNear) { ++t->allNear; continue; }
                take = Take{as->nFar, as->nBorder, as->lastFar, as->lastBorder, as->action, as->live};
                farOff = as->off;
                if (asked) { ++t->kept; t->keptOld += stand == kOlder; }
                else ++t->same;
            } else {                            // the object itself, its balls, their memory
                // never seen, and this scene's share is used up: it waits, without a look at its object
                if (w->mode && !w->dump && !as && !budget && w->keepN < kMaxKeeps) { ++t->pending; continue; }
                ++t->looked;
                t->turns += stand == kTurn && !asked && as->kind != kNoTrees;  // decided anew below: these are the ones turnChanged can name
                b = BallsOf(L, prims, g);
                if (!b) { ++t->differ; continue; }
                if (g.bits) {
                    if (g.bitWords <= 0 || static_cast<uint32_t>(g.bitWords) < words) { ++t->odd; continue; }
                } else if (g.entries > 1) { ++t->noBits; continue; }
                if (!pbAt) { ++t->differ; continue; }
                const PrimBounds pb = Rd<PrimBounds>(pbAt, 0);  // the group's own ball and its smallest draw distance
                const uint64_t readWas = t->renewed;
                m = TreesOf(w, g.userData, info, b, g.entries, g.basePlace, pb.b, kBaseBall, &budget, &t->renewed);
                if (!m) { ++t->pending; continue; }
                if (w->mode && !w->dump && !as && t->renewed == readWas) budget = m->end - m->first < budget ? budget - (m->end - m->first) : 0;  // its balls were known: walking them counts
                ++t->cand;
                Keep* const kp = w->mode ? KeepFor(w, g.userData) : nullptr;
                if (!m->trees) {
                    t->smallPlants += g.entries;
                    t->turnChanged += stand == kTurn && as->kind != kNoTrees;
                    if (kp) { Note(w, kp, g, info, pb, asked, hasSecond, kNoTrees); Decided(w, kp, rule, kNoSlack, 0., 1e30); }
                    continue;
                }
                if (!asked && w->mode && !w->dump && !rule.insideToo) {
                    // Wholly inside the ring, by the group's own ball: every piece is the engine's alone, nothing to walk. Only while
                    // writing (measured: 10,000 to 11,600 balls walked per scene at the lake, 0.4 to 0.8 ms; the count alone
                    // still walks them all, for its numbers of near pieces and of pieces inside the ring).
                    const double reach = rule.ring - pb.b.r - static_cast<double>(m->maxBall), d2 = Dist2(pb.b.o, rule.v);
                    if (reach > 0. && d2 <= reach * reach) {
                        ++t->allNear;
                        if (kp) { Note(w, kp, g, info, pb, asked, hasSecond, kAllNear); Decided(w, kp, rule, reach - std::sqrt(d2), 0., 1e30); }
                        continue;
                    }
                }
                uint32_t *farBits = nullptr, *borderBits = nullptr;  // decided on the side, then written down
                if (w->mode) {
                    p = w->trial;
                    if (!Fit(&p, &w->trialCap, 2 * static_cast<size_t>(words), 4)) { w->memFail = true; continue; }
                    w->trial = static_cast<uint32_t*>(p);
                    farBits = w->trial;
                    borderBits = farBits + words;
                }
                GroupPlan plan;
                double slack = 0.;
                bool decide = true;
                KeepMemo* const km = kp ? &w->keepMemo[kp - w->keeps] : nullptr;
                if (asked && kp) {
                    // An asked group is changed in place whatever else: the engine's own entry must not stay in the near scene. Its sets
                    // depend on nothing the engine decides per frame (none of its pieces counts as alive): they are decided anew when the
                    // group changed, or, a share per scene, when the camera moved or the rule changed.
                    const bool known = kp->kind == kSets && kp->asked && km->id == m->id && kp->n == g.entries && kp->minDraw == pb.minDraw;
                    const bool current = known && km->read == m->read && SameRule(*w, *kp, rule) && (Within(*kp, rule) || Moved2(*kp, rule) <= kKeepMove * kKeepMove);
                    const bool room = w->askWalked < 2 * askShare;
                    const bool turn = !known || (g.userData + w->sceneNo) % w->period == 0;
                    decide = !current && room && turn;
                    if (!decide && !known) { ++t->waited; continue; }  // not known yet and this scene's share is used up: it leaves this frame (Commit)
                    if (!decide) {
                        ++t->kept;
                        t->keptOld += !current;
                        take = Take{kp->nFar, kp->nBorder, kp->lastFar, kp->lastBorder, kp->action, kp->live};
                        farOff = kp->off;
                    } else w->askWalked += m->end - m->first;
                }
                if (decide) {
                    DecideGroup(rule, b, g.entries, g.bits, pb.minDraw, hasSecond && !asked, farBits, borderBits, &plan, m->first, m->end, asked, kp ? &slack : nullptr);
                    t->walked += m->end - m->first;
                    take = TakeOf(plan, w->mode, hasSecond && !asked, farBits, borderBits, words);
                    if (w->mode) {
                        const size_t both = 2 * static_cast<size_t>(words) * 4;
                        if (stand == kTurn && !asked && !(as->kind == kSets ? SameTake(*as, take) && !memcmp(w->slot->bits + as->off, farBits, both) : take.action == kLeave)) ++t->turnChanged;
                        if (!(kp ? SetsFor(w, kp, words, &farOff) : SetsRoom(w, words, &farOff))) continue;
                        uint32_t* const store = w->slot->bits + farOff;
                        memcpy(store, farBits, both);
                        if (g.bits) memcpy(store + 2 * static_cast<size_t>(words), g.bits, static_cast<size_t>(words) * 4);
                    }
                    if (kp) {
                        km->id = m->id; km->read = m->read;
                        kp->nFar = take.nFar; kp->nBorder = take.nBorder; kp->lastFar = take.lastFar; kp->lastBorder = take.lastBorder; kp->action = take.action; kp->live = take.live;
                        Decided(w, kp, rule, slack, plan.under, plan.over);
                    }
                    t->nearTrees += plan.n[kNear]; t->inside += plan.n[kInside]; t->beyond += plan.n[kBeyond]; t->tooNear += plan.n[kTooNear]; t->smallPlants += plan.n[kSmall];
                    t->oldLost += plan.oldLost; t->insideTaken += plan.insideTaken;
                }
                if (kp) Note(w, kp, g, info, pb, asked, hasSecond, kSets);
            }
            const uint32_t nFar = take.nFar, nBorder = take.nBorder;
            const uint16_t ln = w->lines[i];
            // no command line found = no twin (Lumen's own table is not cleared for a shape part without a line), and nothing in place
            if (take.action != kLeave && (!ln || ln == 0xFFFF)) { ++t->noLines; take.action = kLeave; }
            t->farTrees += nFar; t->border += nBorder;
            t->treeGroups += take.action != kLeave;
            t->planGroups += take.action != kLeave;
            if (w->mode && take.action != kLeave) {
                if (w->planN >= kMaxPlans) w->over = "more groups or plants to take than the limits";
                else {
                    w->plans[w->planN++] = Plan{i, g.entries, take.lastFar, take.lastBorder, nFar, nBorder, farOff, farOff + words, 0, take.action, static_cast<uint8_t>(asked), static_cast<uint8_t>(hasSecond), 0};
                    w->newLines += static_cast<uint64_t>(ln) * (((take.action & kTwinFar) != 0) + ((take.action & kTwinBorder) != 0));
                }
            }
            if (take.action & kInPlace) { ++t->inPlace; t->deadBack += take.lastFar - nFar; }
            if ((take.action & kTwinFar) && !take.live && hasSecond) { ++t->secondTwin; t->secondTrees += nFar; }
            if (take.action & kTwinFar) { ++t->twinFar; t->twinEntries += take.lastFar; t->twinDead += take.lastFar - nFar; t->lines += ln; }
            if (take.action & kTwinBorder) { ++t->twinBorder; t->twinEntries += take.lastBorder; t->twinDead += take.lastBorder - nBorder; t->lines += ln; }
            if (w->dump && b && m)              // a scene that writes its sets looks every group up
                for (uint32_t k = m->first; k < m->end; ++k) {
                    const bool bit = !asked && (!g.bits || (g.bits[k / 32] >> (k % 32) & 1));
                    bool old;
                    const Kind kind = Classify(rule, b[k], bit, pbAt->minDraw, &old);
                    if (kind == kFar || kind == kBorder || kind == kNear || kind == kInside) Push(w, "?NBFI"[kind], static_cast<uint8_t>(bit), g.userData, k, b[k], Dist(b[k].o, rule.v));
                }
        }
        if (w->mode == kWriteCompact) {         // test 4: behind all sets, a place per piece of each set; only for this scene
            size_t at = w->setUsed;
            for (size_t k = 0; k < w->planN; ++k) { w->plans[k].placeOff = static_cast<uint32_t>(at); at += static_cast<size_t>(w->plans[k].nFar) + w->plans[k].nBorder; }
            if (at > kMaxBitWords) w->over = "more groups or plants to take than the limits";
            else if (!FitBits(w->slot, at)) w->memFail = true;
        }
        w->hadLand = t->landGroups || t->landMask || t->copyGroups;
        const uint64_t c2 = __rdtsc();
        t->cycGroups = c2 - c1 - t->cycLand;
        // one group that differs is left out; many: the layout is not the one we know
        if (t->differ > 8 && t->differ * 100 > t->cand + t->differ) { *why = "the scene's entries do not equal their objects' cached entries"; return true; }
        if (t->odd > 8 && t->odd * 100 > t->cand + t->odd) { *why = "the plant groups' bit lists are not as known"; return true; }
        if (t->noBits > 8 && t->noBits * 100 > t->cand + t->noBits) t->gate = kGateNoBits;
        if (w->over) { *why = w->over; return true; }
        if (w->newLines > kMaxNewLines) { *why = "more command lines to add than the limit"; return true; }
        // the share of asked groups decided anew: about kAskBalls per scene, every group in its turn
        t->askWalked = w->askWalked;
        if (w->askWalked > askShare) { if (w->period < kKeepPeriodMost) w->period *= 2; }
        else if (w->askWalked < askShare / 4 && w->period > 1) w->period /= 2;

        // what the twins need (written by Commit, if the scene is ours)
        const uint64_t landCopies = w->mode && w->landFit ? 2u : 1u;  // WaterFarLandFit: two twins per far land entry
        t->entryNeed = t->entryNum + t->twinFar + t->twinBorder + t->landGroups * landCopies;
        t->lineNeed = t->lineNum + t->lines + t->landLines * landCopies;
        t->grow = t->entryNeed > t->entryMax || t->lineNeed > t->lineMax;

        // ---- the objects the engine did not take, a slice per scene
        const uint64_t s0 = g_now();
        if (w->sweeping) SweepSlice(L, view, scene, prims, flags, rule, w, t->walked + t->renewed);
        *sliceUs = g_now() - s0;
        t->cycSweep = __rdtsc() - c2;
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

// Makes room for `need` elements in one of the engine's plain arrays (TArray: data, num, max), with the engine's own allocator, as
// the engine itself would: new memory, the elements copied, the old memory given back. Nobody else reads the list at this moment.
bool Grow(uint8_t* arr, size_t elem, size_t need, uint64_t* grew)
{
    const Arr a = Rd<Arr>(arr, 0);
    if (need <= static_cast<size_t>(a.max)) return true;
    if (!g_mem.alloc || !g_mem.release || need > 0x7FFFFF00u / elem) return false;
    const size_t max = need + need / 4 + 64;
    uint8_t* const p = static_cast<uint8_t*>(g_mem.alloc(max * elem, 16));
    if (!p) return false;
    if (a.num > 0 && a.data) memcpy(p, a.data, static_cast<size_t>(a.num) * elem);
    Wr(arr, 0, static_cast<const uint8_t*>(p));
    Wr(arr, offsetof(Arr, max), static_cast<int32_t>(max));
    if (a.data) g_mem.release(const_cast<uint8_t*>(a.data));
    ++*grew;
    return true;
}

// A scene that stays the game's: every entry of a group the engine took only because we asked leaves the frame (mask 0: no ray sees it), also
// one that a write cut short had changed already; `twins` (Commit's marks, or nullptr) names the engine's dead groups it had changed: they had
// no live piece, so without a mask they are what they were. (In a scene of ours Commit does this with Pass's short list, Work::outs.)
// (No C++ objects: __try needs a plain frame.)
bool Neutral(const Layout& L, const void* rtScene, const uint32_t* asked, uint32_t askedBits, const int32_t* twins, int32_t num, uint64_t* count)
{
    if (!asked && !twins) return true;
    __try {
        const Arr list = Rd<Arr>(rtScene, L.rtList);
        const uint8_t* const scene = At(rtScene, 0) - L.sceneRt;
        const Arr flags = Rd<Arr>(scene, L.rtFlags);
        if (num > list.num) num = list.num;
        Entry* const e = const_cast<Entry*>(reinterpret_cast<const Entry*>(list.data));
        for (int32_t i = 0; i < num; ++i) {
            Entry& g = e[i];
            if (twins && twins[i] == -1) { g.mask = 0; ++*count; continue; }
            if (!asked || (g.userList && g.userNum > 0) || g.userData >= askedBits || g.userData >= static_cast<uint32_t>(flags.num)) continue;
            if (!(asked[g.userData / 32] >> (g.userData % 32) & 1) || !(flags.data[g.userData] & kPrimCached) || !g.mask) continue;
            g.mask = 0;
            ++*count;
        }
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

// Test 4: the places of a set's pieces in the scene's list, one by one (first place + the piece's number). Returns how many.
uint32_t Places(uint32_t* out, const uint32_t* bits, uint32_t last, int32_t base)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < last; ++i)
        if (bits[i / 32] >> (i % 32) & 1) out[n++] = static_cast<uint32_t>(base) + i;
    return n;
}
// An entry that names its pieces one by one, as the engine's merged entries do (UE 5.3 RayTracingInstanceBufferUtil.cpp: first place
// -1 and a list of places; the object number stays the one for all): no bit list, no dead place.
inline void ByPlaces(Entry* e, const uint32_t* places, uint32_t n)
{
    e->places = places; e->placeNum = static_cast<int32_t>(n);
    e->basePlace = -1;
    e->bits = nullptr; e->bitWords = 0;
    e->entries = n;
}

// A group in place: far trees only, by our own bit list (the engine's own stays as it is) or, test 4, by their places.
inline void InPlace(Entry* g, const Plan& pl, const Slot& s, uint8_t mask, bool compact)
{
    if (compact) {
        uint32_t* const places = s.bits + pl.placeOff;
        ByPlaces(g, places, Places(places, s.bits + pl.farOff, pl.lastFar, g->basePlace));
    } else {
        if (g->bits) { g->bits = s.bits + pl.farOff; g->bitWords = static_cast<int32_t>((pl.n + 31) / 32); }
        g->entries = pl.lastFar;
    }
    g->mask = mask;
}

// THE WRITE. Everything was read, decided and checked by Pass; the plans lie in `w`. Order: room in both lists, the lift (with
// a test script's land, test 1: its lift and shade on the engine's own entries, before any twin exists), groups in place,
// twins, land twins, the twins' command lines, asked groups that stay unused, and last the two lists' new lengths.
// *ref = why the scene stays the game's (then nothing but a list's room was changed). false = a fault.
bool Commit(const Layout& L, const void* view, const void* rtScene, Work* w, Tally* t, uint8_t* ref)
{
    __try {
        uint8_t* const listAt = const_cast<uint8_t*>(At(rtScene, L.rtList));
        uint8_t* const cmdsAt = const_cast<uint8_t*>(At(view, L.viewCmds));
        const int32_t n0 = Rd<Arr>(listAt, 0).num, c0 = Rd<Arr>(cmdsAt, 0).num;
        size_t twins = w->landN * (w->landFit ? size_t{2} : size_t{1});  // WaterFarLandFit: two twins per far land entry
        for (size_t k = 0; k < w->planN; ++k) twins += ((w->plans[k].action & kTwinFar) != 0) + ((w->plans[k].action & kTwinBorder) != 0);
        if (!Grow(listAt, sizeof(Entry), static_cast<size_t>(n0) + twins, &t->wrGrew) || !Grow(cmdsAt, sizeof(Line), static_cast<size_t>(c0) + w->newLines, &t->wrGrew)) {
            *ref = kRefGrow;
            return true;
        }
        const Arr list = Rd<Arr>(listAt, 0), cmds = Rd<Arr>(cmdsAt, 0);
        Entry* const e = const_cast<Entry*>(reinterpret_cast<const Entry*>(list.data));
        Line* const line = const_cast<Line*>(reinterpret_cast<const Line*>(cmds.data));
        const float lift = w->mode == kWriteTrees ? g_shadeFirst(e, n0) : g_ownLift(kLiftCm);
        if (!(lift > 0.f) || (w->mode != kWriteTrees && lift != kLiftCm)) {
            *ref = kRefNoLift;
            return true;
        }
        const bool shade = w->mode != kWriteNoShade, compact = w->mode == kWriteCompact;
        const Slot& s = *w->slot;
        memset(w->twinA, 0, static_cast<size_t>(n0) * 4);
        memset(w->twinB, 0, static_cast<size_t>(n0) * 4);
        w->wrote = true;
        int32_t next = n0;
        for (size_t k = 0; k < w->planN; ++k) {
            const Plan& pl = w->plans[k];
            if (k + 12 < w->planN) {
                const uint8_t* const next1 = reinterpret_cast<const uint8_t*>(&e[w->plans[k + 12].entry]);
                Fetch(next1);
                Fetch(next1 + 64);
            }
            Entry& g = e[pl.entry];
            const uint8_t farMask = static_cast<uint8_t>(kFarMask | (shade ? g.mask & kShadowMask : 0));  // the shadow bit only if the group has it
            if (pl.action == kInPlace) {        // most groups: nothing but the entry itself
                w->twinA[pl.entry] = -1;        // before the first change: a write cut short is undone by this mark (Neutral)
                InPlace(&g, pl, s, farMask, compact);
                ++t->wrInPlace;
                ++t->wrGroups;
                t->wrFar += pl.nFar;
                continue;
            }
            const Entry src = g;
            const int32_t words = static_cast<int32_t>((pl.n + 31) / 32);
            uint32_t* const farPlaces = s.bits + pl.placeOff;  // test 4 only: Pass made the room
            if (pl.action & kInPlace) {
                w->twinA[pl.entry] = -1;
                InPlace(&g, pl, s, farMask, compact);
                ++t->wrInPlace;
            } else if (pl.action & kTwinFar) {
                Entry tw = src;
                if (compact) ByPlaces(&tw, farPlaces, Places(farPlaces, s.bits + pl.farOff, pl.lastFar, src.basePlace));
                else { tw.bits = s.bits + pl.farOff; tw.bitWords = words; tw.entries = pl.lastFar; }
                tw.mask = farMask;
                e[next] = tw;
                w->twinA[pl.entry] = next++;
                ++t->wrTwins;
            }
            if (pl.action & kTwinBorder) {      // the real entry gives the shade, once: no shadow bit here
                Entry tw = src;
                if (compact) ByPlaces(&tw, farPlaces + pl.nFar, Places(farPlaces + pl.nFar, s.bits + pl.borderOff, pl.lastBorder, src.basePlace));
                else { tw.bits = s.bits + pl.borderOff; tw.bitWords = words; tw.entries = pl.lastBorder; }
                tw.mask = kFarMask;
                e[next] = tw;
                w->twinB[pl.entry] = next++;
                ++t->wrTwins;
            }
            ++t->wrGroups;
            t->wrFar += pl.nFar;
            t->wrBorder += pl.nBorder;
        }
        for (size_t k = 0; k < w->landN; ++k) {  // own matrices, no place in the scene's list: the engine does not lift it
            const LandPlan& ld = w->lands[k];
            Entry tw = e[ld.entry];
            tw.matrices = s.mats + ld.matOff; tw.matrixNum = static_cast<int32_t>(ld.pieces);
            tw.basePlace = -1; tw.places = nullptr; tw.placeNum = 0;
            tw.entries = ld.pieces; tw.bits = nullptr; tw.bitWords = 0;
            tw.mask = static_cast<uint8_t>(shade ? kFarMask | kShadowMask : kFarMask);
            e[next] = tw;
            w->twinA[ld.entry] = next++;
            ++t->wrLand;
            t->wrLandPieces += ld.pieces;
            if (w->landFit) {                   // WaterFarLandFit: the seen twin, the second block of matrices (the land's own height)
                Entry up = tw;
                up.matrices = s.mats + ld.matOff + static_cast<size_t>(ld.pieces) * kMatrixSize;
                // far rays alone meet it; it shades only at 2 (and never without shade, test 2). The lower twin stays the land that shades
                up.mask = static_cast<uint8_t>(w->landFit == 2 && shade ? kFarMask | kShadowMask : kFarMask);
                e[next] = up;
                w->twinB[ld.entry] = next++;    // a land entry has no border twin: the loop below gives this one the entry's lines again
                ++t->wrLandSeen;
            }
        }
        int32_t ln = c0;
        for (int32_t i = 0; i < c0; ++i) {      // each twin gets its source's lines again, the hidden mark included
            const Line l = line[i];
            const int32_t a = w->twinA[l.entry], b = w->twinB[l.entry];
            if (a > 0 && ln < cmds.max) { line[ln] = l; line[ln++].entry = static_cast<uint32_t>(a); }
            if (b > 0 && ln < cmds.max) { line[ln] = l; line[ln++].entry = static_cast<uint32_t>(b); }
        }
        t->wrLines = static_cast<uint64_t>(ln - c0);
        t->wrLineDiff = t->wrLines != w->newLines;
        for (size_t k = 0; k < w->outN; ++k) {  // what the engine made only because we asked, and what we did not change in place
            Entry& g = e[w->outs[k]];
            if (w->twinA[w->outs[k]] == -1 || !g.mask) continue;
            g.mask = 0;
            ++t->wrNeutral;
        }
        Wr(listAt, offsetof(Arr, num), next);
        Wr(cmdsAt, offsetof(Arr, num), ln);
        *ref = kOurs;
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

bool ReadClosure(void** closure, const void** view, const void** rtScene)
{
    __try {
        *view = closure[0];
        *rtScene = closure[1];
        return *view && *rtScene;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

uint64_t Total(const uint64_t (&v)[kMisses]) { uint64_t n = 0; for (const uint64_t x : v) n += x; return n; }


// A scene that is not ours, whatever the reason (the key went off, the far list did, another scene held the pass): if the second hook has
// set bits for it, the engine took those groups for us only, and they leave the frame again. Decided by what was asked, not by the keys.
void LeaveAsked(void** closure, void* rtSceneArg)
{
    if (!g_writeInstalled) return;
    const void *view = nullptr, *rtScene = nullptr;
    AcquireSRWLockExclusive(&g_askLock);
    if (g_asked.pending && g_asked.now && ReadClosure(closure, &view, &rtScene) && rtScene == rtSceneArg && g_asked.view == view) {
        uint64_t left = 0;
        Neutral(g_layout, rtScene, g_asked.now, g_asked.bits, nullptr, 0x7FFFFFFF, &left);  // a fault here: the frame goes on as it is
        s_left.fetch_add(left, std::memory_order_relaxed);
        g_asked.pending = false;
        g_asked.n = 0;
    }
    ReleaseSRWLockExclusive(&g_askLock);
}

// One ray tracing scene: read, decide, count, and (WaterFarTrees) write. true = the scene is ours: the scene's hook behind the
// engine's function must not ask for the far height or shade a second time.
bool Scene(void** closure, void* rtSceneArg)
{
    if (!TryAcquireSRWLockExclusive(&g_pass)) {
        LeaveAsked(closure, rtSceneArg);
        AcquireSRWLockExclusive(&g_sumLock);
        ++g_sums.busy;
        ReleaseSRWLockExclusive(&g_sumLock);
        return false;
    }
    AcquireSRWLockExclusive(&g_askLock);        // what the second hook asked for this scene stays as it is until we are done
    if (g_broken.load(std::memory_order_relaxed)) {  // the second hook failed while we came here: this scene is the game's
        ReleaseSRWLockExclusive(&g_askLock);
        ReleaseSRWLockExclusive(&g_pass);
        LeaveAsked(closure, rtSceneArg);
        return false;
    }
    Work& w = g_work;
    const uint64_t cyc0 = ThreadCycles();
    const uint64_t t0 = g_now();
    const void *view = nullptr, *rtScene = nullptr;
    const char* why = nullptr;
    Tally t;
    uint64_t sliceUs = 0, writeUs = 0;
    const int write = g_writeInstalled ? g_write.load(std::memory_order_relaxed) : kWriteOff;
    uint8_t ref = kOurs;
    const int want = g_dumpWant.load(std::memory_order_relaxed);
    w.dump = want != g_dumpDone.load(std::memory_order_relaxed);
    w.recN = 0;
    w.recFull = false;
    w.planN = w.landN = 0;
    w.matUsed = 0;
    w.outN = 0;
    w.sweeping = w.swept = false;
    w.landPieces = w.newLines = 0;
    w.memFail = w.wrote = false;
    w.over = nullptr;
    w.loading = g_loadingNow() == 1;
    w.menu = g_menuNow();
    if (w.loading) w.landedAt = 0;
    else if (w.wasLoading && write) { w.landedAt = t0 ? t0 : 1; w.firstUs = w.lastUs = 0; }
    w.asked = nullptr;
    w.askedBits = w.askedN = 0;
    w.slot = nullptr;
    w.proof = write == kWriteProof;
    w.mode = static_cast<uint8_t>(w.proof ? kWriteAll : write);
    {                                           // WaterFarLandFit, once per scene: the pass and the write must agree. Test 1 has no land twins of ours
        const uint32_t fit = g_landFit.load(std::memory_order_relaxed);
        w.landFit = w.mode && w.mode != kWriteTrees ? static_cast<uint8_t>(LandFitOf(fit)) : 0;
        if (fit != w.landFitWas) {              // the land the water shows moves: the test kit's "settled" counts anew
            w.landFitWas = fit;
            g_settled.store(0, std::memory_order_relaxed);
        }
    }
    if (!w.miss) w.miss = static_cast<Rec*>(HeapAlloc(GetProcessHeap(), 0, kMissCap * sizeof(Rec)));
    if (!w.missDone) w.missDone = static_cast<Rec*>(HeapAlloc(GetProcessHeap(), 0, kMissCap * sizeof(Rec)));
    if (g_writeInstalled && !w.cand) w.cand = static_cast<Cand*>(HeapAlloc(GetProcessHeap(), 0, kCandCap * sizeof(Cand)));
    if (g_writeInstalled && !w.candDone) w.candDone = static_cast<Cand*>(HeapAlloc(GetProcessHeap(), 0, kCandCap * sizeof(Cand)));
    if (w.dump && !w.recs) w.recs = static_cast<Rec*>(HeapAlloc(GetProcessHeap(), 0, kRecCap * sizeof(Rec)));
    if (w.dump && !w.recs) w.dump = false;
    bool ours = false;
    if (!ReadClosure(closure, &view, &rtScene) || rtScene != rtSceneArg) why = "the scene init task's closure is not as known";
    else {
        if (g_asked.view == view && g_asked.n && g_asked.now) {
            w.asked = g_asked.now;
            w.askedBits = g_asked.bits;
            w.askedN = g_asked.n;
        }
        if (g_asked.view == view) g_asked.pending = false;
        if (w.mode && !g_wanted()) { ref = kRefWater; w.mode = kWriteOff; }  // the water takes no ray hits: nothing of ours would be seen
        if (w.mode && !(w.slot = SlotFor(&w, rtScene))) { ref = kRefMemory; w.mode = kWriteOff; }
        const uint8_t mode = w.mode;            // Pass may give the scene back (debug list, asked twice, no memory)
        if (ref == kRefWater && !w.dump && !g_mode.load(std::memory_order_relaxed)) t.scanned = 1;  // nobody would see it and nobody counts: no work
        else if (!Pass(g_layout, view, rtScene, &w, &t, &why, t0, &sliceUs)) why = "a ray tracing scene could not be read";
        if (!why && write) {
            const bool land = write != kWriteTrees;
            if (!ref)
                ref = t.gate ? kRefGate : t.twice ? kRefTwice : t.debugData ? kRefDebug : w.memFail ? kRefMemory
                      // our lift would raise far-marked groups that are not the game's, or far land we do not know, 3 km into the sky, with no twin in their place
                      : land && t.copyGroups ? kRefCopies : land && t.landMask ? kRefLandMask : land && t.landOdd ? kRefLand : land && !w.landN ? kRefNoLand : kOurs;
            if (ref == kRefTwice) ours = g_lastOurs.load(std::memory_order_relaxed);  // already written by the first call
            else {
                if (!ref) {
                    w.mode = mode;
                    const uint64_t w0 = g_now();
                    if (!Commit(g_layout, view, rtScene, &w, &t, &ref)) why = "a ray tracing scene could not be written";
                    writeUs = g_now() - w0;
                }
                ours = !why && ref == kOurs;
                if (!ours && land) g_ownLift(0.f);  // the game's scene: no lift of ours stays
                g_lastOurs.store(ours, std::memory_order_relaxed);
                g_lastRef.store(why ? -1 : ref, std::memory_order_relaxed);
            }
        }
    }
    // the game's scene, also with the key off, after a failed read or a write cut short: what we asked for leaves it
    if (!ours && ref != kRefTwice && (w.asked || w.wrote) && !Neutral(g_layout, rtScene, w.asked, w.askedBits, w.wrote ? w.twinA : nullptr, 0x7FFFFFFF, &t.wrNeutral) && !why)
        why = "a ray tracing scene could not be written";
    const uint64_t waitNow = g_waitNow.load(std::memory_order_relaxed), pieces = t.farTrees + t.border;
    if (w.menu && w.tail < 2) w.tail = 2;       // the menu's scenes and the first one behind it: another place's picture, no jump in play
    const bool mine = !why && ours && ref == kOurs, filling = t.pending || t.waited || waitNow, arrival = w.arriving || w.tail || w.loading;
    bool moved = false, set = false;
    uint64_t jump = 0, fillUs = 0;
    if (mine) {
        jump = !w.lastPiecesKnown ? 0 : pieces > w.lastPieces ? pieces - w.lastPieces : w.lastPieces - pieces;
        if (filling && !w.loading) { if (!w.fillSince) w.fillSince = t0; fillUs = g_now() - w.fillSince; }
        else w.fillSince = 0;
        w.lastPieces = pieces;
    }
    if (ref != kRefTwice) w.lastPiecesKnown = mine;
    if (why) g_broken.store(why, std::memory_order_relaxed);
    else if (!t.gate) {
        if (w.swept) w.follow = false;
        // only scenes of ours: the count alone sees none of the asked groups and would let the limit run back
        if (mine && !w.menu) {
            if (w.arriving) {
                if (w.swept) {
                    // The whole sweep lies behind the last reason: else its count is of two places, good enough only where nobody sees it.
                    const bool whole = static_cast<int32_t>(w.done.began - w.arriveAt) >= 0;
                    if (whole || w.loading) set = LimitSet(&w.limit, w.done.size);
                    if (whole) { w.arriving = false; w.tail = kTail; }
                    // the list of groups to ask for was made by the old size: the next sweep begins at once
                    if (set) { w.sweep = Sweep{}; w.follow = true; }
                }
            } else if (!(w.tail && (t.keptOld || w.follow))) {
                // No small step on top of the one that was just set: asked groups follow it by a share per scene, and what they still hold would
                // count as too many (the ball overshot by 10 to 100 cm a step). At most as long as the arrival's tail.
                moved = LimitStep(&w.limit, pieces, !filling, w.period);
            }
        }
        g_limitM.store(w.limit.radiusM * (write == kWriteAngle ? kFarReach : 1), std::memory_order_relaxed);
    }
    if (ref != kRefTwice) g_settled.store(mine && !filling && !moved && !set && !w.arriving && !(w.tail && w.follow) ? g_settled.load(std::memory_order_relaxed) + 1 : 0, std::memory_order_relaxed);
    const bool stepped = w.stepped;             // what changes in this scene is the small step taken after the last one
    if (mine) {
        w.stepped = moved;
        if (w.tail && !w.arriving) --w.tail;
    }
    if (w.landedAt) {                           // after a loading screen: when did our scenes begin, when did the last piece come or go for it
        const uint64_t since = g_now() - w.landedAt;
        if (mine && !w.firstUs && since < kLandedFor) w.firstUs = since + 1;  // later than that (the key was off meanwhile): not this load's
        if (mine && (filling || set || moved || stepped || t.keptOld || jump > kTreeCap / 100)) w.lastUs = since;  // also the limit's small steps
        if (since >= kLandedFor) {
            if (w.firstUs) {
                g_landed.firstMs.store(static_cast<uint32_t>(w.firstUs / 1000), std::memory_order_relaxed);
                g_landed.lastMs.store(static_cast<uint32_t>(w.lastUs / 1000), std::memory_order_relaxed);
                g_landed.ball.store(static_cast<uint32_t>(w.limit.ball), std::memory_order_relaxed);
                g_landed.pieces.store(static_cast<uint32_t>(pieces), std::memory_order_relaxed);
                g_landed.serial.fetch_add(1, std::memory_order_release);
            }
            w.landedAt = 0;
        }
    }
    w.wasLoading = w.loading;
    const uint64_t us = g_now() - t0, cyc = ThreadCycles() - cyc0;
    AcquireSRWLockExclusive(&g_sumLock);
    Sums& s = g_sums;
    if (!why) {
        ++s.scenes;
        if (t.gate) ++s.gated[t.gate];
        else if (t.scanned) { ++s.scanned; s.noLand += ref != kRefWater; }
        else {
#define X(n) s.sum.n += t.n;
            OPF_FARLIST_COUNTS(X)
#undef X
            s.noLand += !t.landGroups;
            s.growScenes += t.grow;
            if (t.farTrees > s.farMost) s.farMost = t.farTrees;
            if (t.farTrees + t.border > s.setMost) s.setMost = t.farTrees + t.border;
            if (t.inside > s.insideMost) s.insideMost = t.inside;
            if (t.singles > s.singlesMost) s.singlesMost = t.singles;
        }
        if (!t.gate && !t.scanned && w.askedN > t.askedSeen && ref != kRefTwice) {  // the engine did not take a group although its bit was set
            ++s.askShort;
            if (w.askedN - t.askedSeen > s.askShortMost) s.askShortMost = w.askedN - t.askedSeen;
        }
        if (mine) {
            s.ballSteps += moved;
            s.ballSets += set;
            s.arriveScenes += arrival;
            uint64_t& most = arrival ? s.arriveJump : s.mostJump;
            if (jump > most) most = jump;
            if (stepped && !arrival && jump > s.stepJump) s.stepJump = jump;
            if (fillUs > s.fillMostUs) s.fillMostUs = fillUs;
            if (w.limit.ball < s.ballLeast) s.ballLeast = w.limit.ball;
            if (w.limit.ball > s.ballMost) s.ballMost = w.limit.ball;
        }
        if (write) {
            ++s.writeScenes;
            s.ours += ours;
            ++s.refused[ref];
            if (ours && ref == kOurs) {
                s.wrUsSum += writeUs;
                if (writeUs > s.wrUsWorst) s.wrUsWorst = writeUs;
                if (t.wrTwins + t.wrLand + t.wrLandSeen > s.wrMostTwins) s.wrMostTwins = t.wrTwins + t.wrLand + t.wrLandSeen;
                if (t.wrLines > s.wrMostLines) s.wrMostLines = t.wrLines;
                if (t.wrFar + t.wrBorder > s.wrMostPieces) s.wrMostPieces = t.wrFar + t.wrBorder;
            }
        }
        s.last = t;
        if (t.scanned) {                        // only looked whether the far land is back: a time of its own
            s.scanCycSum += cyc;
        } else if (!w.dump) {                   // a scene that wrote the file is not a scene's normal time
            ++s.timed;
            s.usSum += us;
            s.cycSum += cyc;
            if (cyc > s.cycWorst) s.cycWorst = cyc;
            if (mine && !arrival) {
                ++s.playScenes;
                if (cyc > s.playCycWorst) s.playCycWorst = cyc;
            }
            if (us > s.usWorst) { s.usWorst = us; s.worstWalked = t.walked; s.worstNew = t.renewed; }
            if (sliceUs > s.sliceWorst) s.sliceWorst = sliceUs;
        }
        s.sweep = w.done;
        s.limitM = w.limit.radiusM;
        s.ballCm = w.limit.ball;
    }
    ReleaseSRWLockExclusive(&g_sumLock);
    ReleaseSRWLockExclusive(&g_askLock);
    ReleaseSRWLockExclusive(&g_pass);
    return ours && !why;
}

// The scene init task: the engine's call of BuildInitializationData, with the task's closure handed on by the stub.
// read -> decide -> shade -> twins (all in Scene), then the engine's function, with RtDeadInstanceTrim and the scene's own hook in it.
void* BuildHook(void* rtScene, void* out, void** closure)
{
    bool ours = false;
    const int write = g_write.load(std::memory_order_relaxed);
    // the key went off (or the far list did) after a scene of ours: the far height goes back at once, not after its 60 drawn frames
    if ((!write || g_broken.load(std::memory_order_relaxed)) && g_lastOurs.exchange(false, std::memory_order_relaxed)) g_ownLift(0.f);
    if ((g_mode.load(std::memory_order_relaxed) || write) && !g_broken.load(std::memory_order_relaxed)) ours = Scene(closure, rtScene);
    else LeaveAsked(closure, rtScene);
    if (!ours) return g_build(rtScene, out);
    g_farDone(true);                            // the lift and the shade of this scene are decided: the scene's hook leaves them alone
    void* const r = g_build(rtScene, out);
    g_farDone(false);
    return r;
}

// Where one candidate stands now, and how far the camera may go before that can change: the distance to the nearest line it was measured
// against (one cm is taken off for the rounding). A group that moves or grows as the same object is seen at its next turn (kAskAgain).
void Measure(const PrimBounds& pb, const CullIn& c, double limit, double ring, Cand* q)
{
    const double gd = Dist(pb.b.o, c.origin);
    double slack = std::fabs(gd - pb.b.r - limit);
    const auto line = [&slack](double away) { away = std::fabs(away); if (!(away >= slack)) slack = away; };
    line(gd + pb.b.r - ring);
    q->say = kAskYes;
    if (gd - pb.b.r > limit || gd + pb.b.r <= ring) q->say = kAskNothing;
    else {
        if (pb.maxCull > 0.f && pb.maxCull < kNoMaxDraw) {
            line(gd - static_cast<double>(pb.maxCull));
            if (gd > static_cast<double>(pb.maxCull)) q->say = kAskPast;
        }
        if (q->say == kAskYes && c.minDraw && pb.minDraw > 0.f) {
            const double ex = pb.b.o[0] + 0.5 * pb.b.e[0] - c.origin[0], ey = pb.b.o[1] + 0.5 * pb.b.e[1] - c.origin[1], ez = pb.b.o[2] + 0.5 * pb.b.e[2] - c.origin[2];
            const double d2 = ex * ex + ey * ey + ez * ez;
            line(std::sqrt(d2) - static_cast<double>(pb.minDraw));
            if (d2 < static_cast<double>(pb.minDraw) * pb.minDraw) q->say = kAskNear;
        }
    }
    for (int i = 0; i < 3; ++i) q->v[i] = static_cast<float>(c.origin[i]);
    q->slack = slack > 1. ? static_cast<float>(slack - 1.) : 0.f;
}

// THE SECOND HOOK's work, before the engine gathers the objects for ray tracing: the bit of every far group we want and the engine
// would not look at is set in the view's map. The engine's earlier tests are repeated here (the bit stands for them too): the object
// is still the one at that number, it is a cached group, not shut out of ray tracing, no far field; not past its largest draw
// distance; not nearer than its smallest; and the view hides no objects at all (else we ask for nothing). The engine does the rest.
// false = a read faulted. (No C++ objects: __try needs a plain frame.)
bool Ask(const Layout& L, const uint8_t* scene, const void* view, uint32_t* freshOut)
{
    volatile bool held = false;                 // g_candLock is ours: a fault must give it back
    __try {
        Asked& a = g_asked;
        if (a.pending && a.view != view && a.skipped < 8) {  // another view's scene has not come yet: its record stays
            ++a.skipped;
            s_askBusy.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        a.view = view;
        a.pending = false;
        a.skipped = 0;
        a.n = 0;
        uint32_t* const was = a.before;
        a.before = a.now;
        a.now = was;
        const uint32_t beforeBits = a.bits;
        a.bits = 0;
        g_waitNow.store(0, std::memory_order_relaxed);
        if (g_write.load(std::memory_order_relaxed) == kWriteOff || !g_lastOurs.load(std::memory_order_relaxed)) return true;
        const Arr prims = Rd<Arr>(scene, L.prims), proxies = Rd<Arr>(scene, L.proxies), flags = Rd<Arr>(scene, L.rtFlags);
        const CullIn c = Rd<CullIn>(view, L.viewCull);
        if (prims.num <= 0 || prims.num > 8000000 || prims.num != proxies.num || prims.num != flags.num || !prims.data || !flags.data || Gate(c) || !Finite3(c.origin)) return true;
        if (Rd<int32_t>(view, g_viewHidden) - Rd<int32_t>(view, g_viewHiddenFree) > 0 || Rd<uint8_t>(view, g_viewShowOnly)) {
            s_askHidden.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        const uint8_t* const own = At(view, L.viewSeen);
        uint32_t* const other = Rd<uint32_t*>(own, 16);
        if (Rd<int32_t>(own, 24) != prims.num) {
            s_askNoMap.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        uint32_t* const map = other ? other : const_cast<uint32_t*>(reinterpret_cast<const uint32_t*>(own));
        const size_t words = static_cast<size_t>(prims.num) / 32 + 1;
        if (words > a.words || !a.now || !a.before) {
            const size_t want = words + words / 2 + 256;
            uint32_t* const n1 = static_cast<uint32_t*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, want * 4));
            uint32_t* const n2 = static_cast<uint32_t*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, want * 4));
            if (!n1 || !n2) {
                if (n1) HeapFree(GetProcessHeap(), 0, n1);
                if (n2) HeapFree(GetProcessHeap(), 0, n2);
                return true;
            }
            if (a.before && beforeBits) memcpy(n2, a.before, (static_cast<size_t>(beforeBits) / 32 + 1 < a.words ? static_cast<size_t>(beforeBits) / 32 + 1 : a.words) * 4);
            if (a.now) HeapFree(GetProcessHeap(), 0, a.now);
            if (a.before) HeapFree(GetProcessHeap(), 0, a.before);
            a.now = n1;
            a.before = n2;
            a.words = want;
        }
        memset(a.now, 0, words * 4);
        a.bits = static_cast<uint32_t>(prims.num);
        if (!TryAcquireSRWLockShared(&g_candLock)) {
            s_askBusy.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        held = true;
        const uint32_t more = g_loadingNow() == 1 ? kLoadFactor : 1;
        uint64_t plants = 0;
        const double limit = g_limitM.load(std::memory_order_relaxed) * 100., ring = static_cast<double>(c.radius) - kRingLess;
        Cand* const cand = g_work.candDone;     // what was measured is written into it: only here, and only under g_askLock
        const uint32_t candN = cand ? g_work.candDoneN : 0;
        const bool anew = a.limit != limit || a.ring != ring || a.minDraw != (c.minDraw != 0);  // other lines: every candidate is measured again
        a.limit = limit; a.ring = ring; a.minDraw = c.minDraw != 0;
        ++a.turn;
        Rows bounds{scene, L.bounds, sizeof(PrimBounds)};
        uint32_t fresh = 0, n = 0;
        uint64_t wait = 0, past = 0, near1 = 0, stale = 0, set = 0;
        for (uint32_t k = 0; k < candN; ++k) {
            if (k + 16 < candN) {               // what is asked of every candidate in every scene, fetched ahead
                const uint32_t next = cand[k + 16].prim;
                if (next < static_cast<uint32_t>(prims.num)) { Fetch(prims.data + static_cast<size_t>(next) * 8); Fetch(flags.data + next); Fetch(map + next / 32); }
            }
            const uint32_t p = cand[k].prim;
            if (p >= static_cast<uint32_t>(prims.num) || Rd<const void*>(prims.data, static_cast<size_t>(p) * 8) != cand[k].info) { ++stale; continue; }
            const uint8_t f = flags.data[p];
            if (!(f & kPrimCached) || (f & (kPrimExcluded | kPrimFar))) { ++stale; continue; }
            Cand& q = cand[k];
            const double mx = q.v[0] - c.origin[0], my = q.v[1] - c.origin[1], mz = q.v[2] - c.origin[2];
            if (anew || !(q.slack >= 0.f) || mx * mx + my * my + mz * mz > static_cast<double>(q.slack) * q.slack || (p + a.turn) % kAskAgain == 0) {
                q.slack = -1.f;
                const PrimBounds* const at = reinterpret_cast<const PrimBounds*>(bounds.At(p));
                if (!at) { ++stale; continue; }
                Measure(Rd<PrimBounds>(at, 0), c, limit, ring, &q);
            }
            if (q.say == kAskNothing) continue;  // nothing of it between the ring and the limit now
            if (q.say == kAskPast) { ++past; continue; }
            if (q.say == kAskNear) { ++near1; continue; }
            const uint32_t bit = 1u << (p % 32);
            if (map[p / 32] & bit) { ++set; continue; }  // the engine looks at it by itself: its own group, not an asked one
            const bool again = a.before && p < beforeBits && (a.before[p / 32] & bit);
            if (!again) {                       // the engine makes a new group's entry itself, in its gather task: a share per scene
                if (fresh >= kAskNew * more || (fresh && plants + cand[k].plants > kAskPlants * static_cast<uint64_t>(more))) { ++wait; continue; }
                ++fresh;
                plants += cand[k].plants;
            }
            // our note first: a fault after it still lets the scene's hook take the group out again
            a.now[p / 32] |= bit;
            a.n = ++n;
            a.pending = true;
            // the engine's fade pass may write other bits of the same word at this moment: an atomic OR
            InterlockedOr(reinterpret_cast<volatile LONG*>(&map[p / 32]), static_cast<LONG>(bit));
        }
        ReleaseSRWLockShared(&g_candLock);
        held = false;
        *freshOut = fresh;
        g_waitNow.store(wait, std::memory_order_relaxed);
        s_askPlants.fetch_add(plants, std::memory_order_relaxed);
        s_askScenes.fetch_add(1, std::memory_order_relaxed);
        s_askGroups.fetch_add(n, std::memory_order_relaxed);
        s_askNew.fetch_add(fresh, std::memory_order_relaxed);
        s_askWait.fetch_add(wait, std::memory_order_relaxed);
        s_askPastDraw.fetch_add(past, std::memory_order_relaxed);
        s_askNear.fetch_add(near1, std::memory_order_relaxed);
        s_askStale.fetch_add(stale, std::memory_order_relaxed);
        s_askSet.fetch_add(set, std::memory_order_relaxed);
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        if (held) ReleaseSRWLockShared(&g_candLock);
        return false;
    }
}

inline void Most(std::atomic<uint64_t>& worst, uint64_t v)
{
    uint64_t was = worst.load(std::memory_order_relaxed);
    while (v > was && !worst.compare_exchange_weak(was, v, std::memory_order_relaxed)) {}
}

// The task that gathers the objects for ray tracing: its call of the gather function (scene, view, result). The engine's own work for the
// groups we ask for lies in that function (it makes a new group's entry there, on this thread, while the renderer waits): it is timed too.
void GatherHook(void* scene, void* view, void* result)
{
    if (!g_writeInstalled || !scene || !view || (!g_mode.load(std::memory_order_relaxed) && !g_write.load(std::memory_order_relaxed)) || g_broken.load(std::memory_order_relaxed)) {
        g_gather(scene, view, result);
        return;
    }
    const uint64_t t0 = g_now(), c0 = ThreadCycles();
    uint32_t fresh = 0;
    AcquireSRWLockExclusive(&g_askLock);
    if (!Ask(g_layout, static_cast<const uint8_t*>(scene), view, &fresh))  // said before the lock is given back: the scene's hook asks behind it
        g_broken.store("the objects for ray tracing could not be read before the engine gathers them", std::memory_order_relaxed);
    const uint32_t n = g_asked.view == view ? g_asked.n : 0;
    ReleaseSRWLockExclusive(&g_askLock);
    const uint64_t t1 = g_now(), c1 = ThreadCycles();
    s_askUs.fetch_add(t1 - t0, std::memory_order_relaxed);
    s_askCyc.fetch_add(c1 - c0, std::memory_order_relaxed);
    Most(s_askWorstUs, t1 - t0);
    Most(s_askWorstCyc, c1 - c0);
    g_gather(scene, view, result);
    const uint64_t t2 = g_now(), c2 = ThreadCycles();
    GatherSum& g = s_gather[fresh ? 2 : n ? 1 : 0];
    g.n.fetch_add(1, std::memory_order_relaxed);
    g.us.fetch_add(t2 - t1, std::memory_order_relaxed);
    g.cyc.fetch_add(c2 - c1, std::memory_order_relaxed);
    Most(g.worst, t2 - t1);
    Most(g.worstCyc, c2 - c1);
}

inline uint32_t U32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }

const char* Find(const GameModule& game, Sites* outSites, Layout* outLayout)
{
    Sites s;
    Layout l;
    s.closure = OneMatch(game.text, kClosure);
    if (!s.closure) return "the scene init task's body not found once";
    s.call = s.closure + kClosureCall;
    s.build = RipTarget(s.call, 1, 5);
    if (!game.text.Contains(s.build) || !game.text.Contains(s.build + kBuildSize) || !MatchesAt(s.build, ParsePattern(kBuild))) return "the scene's build function not as known";
    if (!OneMatch({s.build, s.build + kBuildSize}, kBuildCall)) return "the scene's build function does not hold the call that counts the entries";
    l.rtList = U32(s.build + kBuildList);
    if (U32(s.build + kBuildNum) != l.rtList + 8) return "the scene's entry list not as known";
    l.viewInit = U32(s.closure + kClosureInit);
    const uint8_t* const task = OneMatch(game.text, kTask);
    if (!task) return "the place that makes the add-instances task not found once";
    l.viewCull = U32(task + kTaskCull);
    l.viewCmds = U32(task + kTaskCmds);
    if (!(l.viewCmds < l.viewCull && l.viewCull + sizeof(CullIn) <= l.viewInit && l.viewInit < U32(task + kTaskDirty) && U32(task + kTaskDirty) < l.viewCmds + 0x400))
        return "the view's ray tracing fields not in the known order";
    uint8_t* const prims = OneMatch(game.text, kPrims);
    if (!prims || !game.text.Contains(prims + kPrimsSearch)) return "the add-instances task's object lookups not found once";
    l.prims = U32(prims + kPrimsList);
    l.proxies = U32(prims + kPrimsProxies);
    l.rtFlags = U32(prims + kPrimsFlags);
    const uint8_t* const place = OneMatch(game.text, kPlaceWrite);
    if (!place) return "the scene update's write of an object's place not found once";
    l.transforms = U32(place + kPlaceAt);       // UE 5.3 FScene: Primitives, PrimitiveTransforms (chunked, 18h), PrimitiveSceneProxies, PrimitiveBounds
    if (l.transforms != l.prims + sizeof(Arr) || l.proxies != l.transforms + 0x18) return "the scene's object lists not in the known order";
    const Section taskBody{prims, prims + kPrimsSearch};
    const uint8_t* const groupIds = OneMatch(taskBody, kGroupIds);
    if (!groupIds || !OneMatch(taskBody, kUseGroups) || !OneMatch(taskBody, kMode)) return "the add-instances task's culling questions not as known";
    l.groupIds = U32(groupIds + kGroupIdsAt);
    if (l.groupIds != l.rtFlags + sizeof(Arr)) return "the scene's ray tracing flags and group numbers not in the known order";
    uint8_t* const cull = OneMatch(game.text, kCull);
    if (!cull || !game.text.Contains(cull - kCullBefore) || !game.text.Contains(cull + kCullAfter)) return "the per-plant culling not found once";
    l.bounds = U32(cull + kCullBounds);
    l.infoSmallest = U32(cull + kCullSmallest);
    if (l.bounds != l.proxies + sizeof(Arr)) return "the scene's object bounds not where known";
    const Section cullBody{cull - kCullBefore, cull + kCullAfter};
    const uint8_t *const balls = OneMatch(cullBody, kBalls), *const ballNum = OneMatch(cullBody, kBallNum);
    if (!balls || !ballNum) return "an object's balls not as known";
    l.infoBalls = U32(balls + kBallsAt);
    if (U32(ballNum + kBallNumAt) != l.infoBalls + 8 || l.infoSmallest != l.infoBalls + sizeof(Arr) || l.infoBalls < sizeof(Entry)) return "an object's balls not where known";
    const uint8_t* const cached = OneMatch(game.text, kCachedWrite);
    if (!cached) return "the place that writes an object's cached entry not found once";
    l.infoCached = U32(cached + kCachedShape);
    if (U32(cached + kCachedNumber) != l.infoCached + offsetof(Entry, userData) || U32(cached + kCachedMask) != l.infoCached + offsetof(Entry, mask) ||
        U32(cached + kCachedBounds) != l.infoCached + offsetof(Entry, localBounds) || l.infoCached + sizeof(Entry) != l.infoBalls)  // its balls follow it
        return "an object's cached entry not as known";
    const uint8_t* const seen = OneMatch(game.text, kSeen);
    if (!seen) return "the place that asks the view's bit per object not found once";
    l.viewSeen = U32(seen + kSeenAt);
    if (U32(seen + kSeenPrims) != l.prims || l.viewSeen >= l.viewCmds) return "the view's bit per object not as known";
    s.seen = const_cast<uint8_t*>(seen);
    for (const char* const p : {kMinDraw, kRadius, kOrigin, kAll, kByOr})
        if (!OneMatch(cullBody, p)) return "the culling numbers' layout not as known";
    const uint8_t* const rt = OneMatch(game.text, kRtScene);
    if (!rt) return "the place where the renderer takes the ray tracing scene not found once";
    l.sceneRt = U32(rt + kRtSceneAt);
    if (l.sceneRt <= l.groupIds) return "the ray tracing scene's place in the scene not as known";
    if (!OneMatch(game.text, kMaskRead)) return "the code that uploads an entry's mask not as known";
    *outSites = s;
    *outLayout = l;
    return nullptr;
}

// What only the write part needs (WaterFarTrees): the second hook's call, the engine's allocator, the view's hidden-object sets.
const char* FindWrite(const GameModule& game, const Layout& l, Sites* s)
{
    uint8_t* const task = OneMatch(game.text, kGather);
    if (!task) return "the task that gathers the objects for ray tracing not found once";
    s->gatherCall = task + kGatherCall;
    s->gather = RipTarget(s->gatherCall, 1, 5);
    if (!game.text.Contains(s->gather) || !game.text.Contains(s->gather + kGatherSize) || !MatchesAt(s->gather, ParsePattern(kGatherHead))) return "the gather function not as known";
    if (!s->seen || s->seen < s->gather || s->seen >= s->gather + kGatherSize) return "the gather function does not hold the question for the view's bit per object";
    const uint8_t* const hidden = OneMatch(game.text, kHidden);
    if (!hidden) return "the place that asks the view for hidden objects not found once";
    s->viewHidden = U32(hidden + kHiddenNum);
    s->viewHiddenFree = U32(hidden + kHiddenFree);
    s->viewShowOnly = U32(hidden + kHiddenShowOnly);
    if (U32(hidden + kHiddenCull) != l.viewCull || s->viewHiddenFree != s->viewHidden + 0x2C || s->viewShowOnly <= s->viewHiddenFree || s->viewShowOnly >= l.viewSeen)
        return "the view's sets of hidden objects not as known";
    const auto mallocs = FindAllCallable(game.text, ParsePattern(kMalloc), "FMemory::Malloc", kMallocG1);
    const auto frees = FindAllCallable(game.text, ParsePattern(kFree), "FMemory::Free", kFreeG1);
    if (mallocs.empty() || frees.empty()) return "FMemory::Malloc / Free not found";
    uint8_t* const gmalloc = RipTarget(mallocs[0] + kMallocG1, 3, 7);
    bool same = game.data.Contains(gmalloc);
    for (uint8_t* const m : mallocs) same = same && RipTarget(m + kMallocG1, 3, 7) == gmalloc && RipTarget(m + kMallocG2, 3, 7) == gmalloc;
    for (uint8_t* const r : frees) same = same && RipTarget(r + kFreeG1, 3, 7) == gmalloc && RipTarget(r + kFreeG2, 3, 7) == gmalloc;
    if (!same) return "FMemory::Malloc and Free do not use one GMalloc in the game's data";
    s->alloc = mallocs[0];
    s->release = frees[0];
    return nullptr;
}

void Report()
{
    AcquireSRWLockExclusive(&g_sumLock);
    const Sums s = g_sums;
    g_sums = Sums{};
    ReleaseSRWLockExclusive(&g_sumLock);
    // a thread's cycles per microsecond, from the processor's counter against the clock since the last report
    static uint64_t tscWas = 0, usWas = 0;
    static double perUs = 0.;
    const uint64_t tsc = __rdtsc(), usNow = QpcUs();
    if (usWas && usNow > usWas + 100000) perUs = static_cast<double>(tsc - tscWas) / static_cast<double>(usNow - usWas);
    if (!usWas || usNow > usWas + 100000) { tscWas = tsc; usWas = usNow; }
    const auto cpu = [](uint64_t cycles) { return perUs > 0. ? static_cast<double>(cycles) / perUs : -1.; };  // -1 = not known yet
    if (!s.scenes && !s.busy) return;
    uint64_t gated = 0;
    for (int i = 1; i < kGates; ++i) gated += s.gated[i];
    const uint64_t counted = s.scenes - gated - s.scanned;
    const double n = counted ? static_cast<double>(counted) : 1.;
    const auto m = [n](uint64_t v) { return static_cast<double>(v) / n; };
    const Tally& a = s.sum;
    Log("[%s] count: scenes=%llu counted=%llu gated=%llu busy=%llu noland=%llu place=(%.1f,%.1f,%.1f)m circle=%.0fm limit=%dm smallestball=%dcm | trees far=%.0f farmost=%llu border=%.0f near=%.0f inside=%.0f "
        "beyond=%.0f toonear=%.0f small=%.0f oldlost=%.1f | groups entries=%.0f plants=%.0f cand=%.0f wanted=%.0f inplace=%.0f deadback=%.0f twinfar=%.0f twinborder=%.0f "
        "twinentries=%.0f twindead=%.0f twinlines=%.0f",
        kTag, s.scenes, counted, gated, s.busy, s.noLand, s.last.v[0] / 100., s.last.v[1] / 100., s.last.v[2] / 100., static_cast<double>(s.last.radius) / 100., s.limitM, s.ballCm,
        m(a.farTrees), s.farMost, m(a.border), m(a.nearTrees), m(a.inside), m(a.beyond), m(a.tooNear), m(a.smallPlants), m(a.oldLost), m(a.groups), m(a.entries), m(a.cand),
        m(a.treeGroups), m(a.inPlace), m(a.deadBack), m(a.twinFar), m(a.twinBorder), m(a.twinEntries), m(a.twinDead), m(a.lines));
    Log("[%s] checks: differ=%.4f odd=%.4f nobits=%.4f gpu30=%.1f gpu30tree=%.4f second=%.1f secondtwins=%.1f secondtrees=%.1f | growth listentries=%llu+%.0f/%llu "
        "listlines=%llu+%.0f/%llu growscenes=%llu | land landgroups=%.0f landpieces=%.0f landplaced=%.0f landinside=%.0f landlines=%.0f landgpu30=%.1f | copies copygroups=%.0f copyplants=%.0f | objects=%llu",
        kTag, m(a.differ), m(a.odd), m(a.noBits), m(a.gpu30), m(a.gpuTree), m(a.second), m(a.secondTwin), m(a.secondTrees), s.last.entryNum,
        m(a.entryNeed) - m(a.entryNum), s.last.entryMax, s.last.lineNum, m(a.lineNeed) - m(a.lineNum), s.last.lineMax, s.growScenes, m(a.landGroups), m(a.landPieces),
        m(a.landPlaced), m(a.landInside), m(a.landLines), m(a.landGpu), m(a.copyGroups), m(a.copyPlants), s.last.objects);
    const SweepDone& w = s.sweep;
    Log("[%s] missing: sweeps=%llu sweepobjects=%llu missgroups=%llu misstrees=%llu | open: missopengroups=%llu missopen=%llu | misspastdrawgroups=%llu misspastdraw=%llu misstooneargroups=%llu "
        "misstoonear=%llu missbitsetgroups=%llu missbitset=%llu | of all: missnoshapegroups=%llu missnoshape=%llu missones=%llu | missinside=%llu missnoentry=%llu missoddballs=%llu missnobits=%d "
        "misscut=%d misssolos=%llu",
        kTag, w.sweeps, w.objects, Total(w.groups), Total(w.trees), w.groups[kOpen], w.trees[kOpen], w.groups[kPastDraw], w.trees[kPastDraw], w.groups[kNearDraw], w.trees[kNearDraw],
        w.groups[kBitSet], w.trees[kBitSet], w.noShapeGroups, w.noShapeTrees, w.ones, w.inside, w.noEntry, w.oddBalls, w.noBits ? 1 : 0, w.cut ? 1 : 0, w.solos);
    Log("[%s] pass: setmost=%llu insidemost=%llu | singles=%.1f singlesmost=%llu singlesnear=%.1f others=%.1f | walked=%.0f newballs=%.0f pending=%.2f | time mean=%.0fus worst=%lluus "
        "worstwalked=%llu worstnew=%llu sliceworst=%lluus passcpumean=%.0fus passcpuworst=%.0fus | parts partlists=%.0fus partgroups=%.0fus partland=%.0fus partsweep=%.0fus | lookedup=%.1f same=%.1f%s%s",
        kTag, s.setMost, s.insideMost, m(a.singles), s.singlesMost, m(a.singlesNear), m(a.others), m(a.walked), m(a.renewed), m(a.pending),
        s.timed ? static_cast<double>(s.usSum) / static_cast<double>(s.timed) : 0., s.usWorst, s.worstWalked, s.worstNew, s.sliceWorst,
        cpu(s.timed ? s.cycSum / s.timed : 0), cpu(s.cycWorst), cpu(counted ? a.cycLists / counted : 0), cpu(counted ? a.cycGroups / counted : 0), cpu(counted ? a.cycLand / counted : 0),
        cpu(counted ? a.cycSweep / counted : 0), m(a.looked), m(a.same), gated ? " | gated: " : "",
        s.gated[kGateMode] ? kGateText[kGateMode] : s.gated[kGateGroups] ? kGateText[kGateGroups] : s.gated[kGateRadius] ? kGateText[kGateRadius] : s.gated[kGateNoBits] ? kGateText[kGateNoBits] : s.gated[kGateNoMem] ? kGateText[kGateNoMem] : "");
    if (g_writeInstalled) {                     // the engine's own function behind the second hook: what do our groups cost there?
        double v[3][5];
        for (int i = 0; i < 3; ++i) {
            const uint64_t k = s_gather[i].n.exchange(0), d = k ? k : 1;
            v[i][0] = static_cast<double>(k);
            v[i][1] = static_cast<double>(s_gather[i].us.exchange(0)) / static_cast<double>(d);
            v[i][2] = static_cast<double>(s_gather[i].worst.exchange(0));
            v[i][3] = cpu(s_gather[i].cyc.exchange(0) / d);
            v[i][4] = cpu(s_gather[i].worstCyc.exchange(0));
        }
        Log("[%s] gather: without groups of ours gathernone=%.0f mean=%.0fus worst=%.0fus cpumean=%.0fus cpuworst=%.0fus | with known ones gatherknown=%.0f knownmean=%.0fus knownworst=%.0fus "
            "knowncpumean=%.0fus knowncpuworst=%.0fus | with new ones gathernew=%.0f newmean=%.0fus newworst=%.0fus newcpumean=%.0fus newcpuworst=%.0fus | lefttaken=%llu",
            kTag, v[0][0], v[0][1], v[0][2], v[0][3], v[0][4], v[1][0], v[1][1], v[1][2], v[1][3], v[1][4], v[2][0], v[2][1], v[2][2], v[2][3], v[2][4], s_left.exchange(0));
    }
    if (!s.writeScenes) return;
    // WaterFarTrees: what was really written (means per counted scene, so that "written" equals "decided" only when no scene was refused)
    const uint64_t askScenes = s_askScenes.exchange(0), askUs = s_askUs.exchange(0);
    const double an = askScenes ? static_cast<double>(askScenes) : 1.;
    const auto am = [an](std::atomic<uint64_t>& v) { return static_cast<double>(v.exchange(0)) / an; };
    char refused[256] = "";
    size_t at = 0;
    for (int i = 1; i < kRefs; ++i)
        if (s.refused[i] && at < sizeof refused - 40) at += static_cast<size_t>(snprintf(refused + at, sizeof refused - at, "%s%s=%llu", at ? " " : "", kRefText[i], s.refused[i]));
    const double askGroups = am(s_askGroups);
    Log("[%s] written: writescenes=%llu ours=%llu refusedscenes=%llu | writtengroups=%.1f decidedgroups=%.1f writtenpieces=%.0f writtenfar=%.0f writtenborder=%.0f writteninplace=%.1f writtentwins=%.1f "
        "writtenlines=%.0f landtwins=%.1f landtwinpieces=%.0f landseen=%.1f neutral=%.1f nolines=%.1f insidetaken=%.0f grew=%llu linediff=%llu mosttwins=%llu mostlines=%llu mostpieces=%llu | "
        "asked: askscenes=%llu askgroups=%.1f askedseen=%.1f asknew=%.2f askwait=%.2f askpastdraw=%.1f asktoonear=%.1f askstale=%.1f askset=%.1f askbusy=%llu asknomap=%llu askhidden=%llu "
        "candcut=%d kept=%.1f keptold=%.1f waited=%.2f askwalked=%.0f allnear=%.1f | writetime writemean=%.0fus writeworst=%lluus askmean=%.0fus askworst=%lluus askcpumean=%.0fus askcpuworst=%.0fus | limit ballmin=%d ballmax=%d ballsteps=%llu mostjump=%llu "
        "askplants=%.0f askshort=%llu askshortmost=%llu filllongest=%.0fms%s%s",
        kTag, s.writeScenes, s.ours, s.writeScenes - s.ours, m(a.wrGroups), m(a.planGroups), m(a.wrFar + a.wrBorder), m(a.wrFar), m(a.wrBorder), m(a.wrInPlace), m(a.wrTwins), m(a.wrLines),
        m(a.wrLand), m(a.wrLandPieces), m(a.wrLandSeen), m(a.wrNeutral), m(a.noLines), m(a.insideTaken), a.wrGrew, a.wrLineDiff, s.wrMostTwins, s.wrMostLines, s.wrMostPieces, askScenes, askGroups,
        m(a.askedSeen), am(s_askNew), am(s_askWait), am(s_askPastDraw), am(s_askNear), am(s_askStale), am(s_askSet), s_askBusy.exchange(0), s_askNoMap.exchange(0), s_askHidden.exchange(0),
        w.candCut ? 1 : 0, m(a.kept), m(a.keptOld), m(a.waited), m(a.askWalked), m(a.allNear), s.ours ? static_cast<double>(s.wrUsSum) / static_cast<double>(s.ours) : 0., s.wrUsWorst, static_cast<double>(askUs) / an, s_askWorstUs.exchange(0),
        cpu(s_askCyc.exchange(0) / (askScenes ? askScenes : 1)), cpu(s_askWorstCyc.exchange(0)), s.ballMost ? s.ballLeast : 0, s.ballMost, s.ballSteps, s.mostJump, am(s_askPlants), s.askShort,
        s.askShortMost, static_cast<double>(s.fillMostUs) / 1000.,
        at ? " | refused: " : "", refused);
    // plain play apart from arrivals (loads, journeys, jumps of the view, switched keys: there pieces must come and go), and the kept sets' proofs
    Log("[%s] steady: playscenes=%llu playcpuworst=%.0fus stepjump=%llu | arrivescenes=%llu arrivejump=%llu ballsets=%llu | scanned=%llu scancpumean=%.1fus | turns=%.1f turnchanged=%llu prooflooked=%llu proofdiff=%llu",
        kTag, s.playScenes, cpu(s.playCycWorst), s.stepJump, s.arriveScenes, s.arriveJump, s.ballSets, s.scanned, cpu(s.scanned ? s.scanCycSum / s.scanned : 0), m(a.turns), a.turnChanged, a.proofLooked,
        a.proofDiff);
}

}  // namespace

FarListParts FarListAtStart(int count, int trees, int world, int shade)
{
    const bool any = count || trees;
    return {any, any, any || world > 0 || shade != 0};
}

bool InstallFarList(bool beforeGameCode, bool write)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log(OPF_FARLIST_SAY "%s: WaterFarTrees unavailable", kTag, why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    Sites s;
    Layout l;
    if (const char* const why = Find(game, &s, &l)) return fail(why);
    const char* const noWrite = write ? FindWrite(game, l, &s) : nullptr;
    if (noWrite) return fail(noWrite);          // nothing to do here without the write part: no byte is changed
    uint8_t before[5];
    memcpy(before, s.call, sizeof before);
    StubWriter w;
    w.B({0x49, 0x89, 0xD8});                    // mov r8, rbx: the task's closure (view, scene)
    w.Jump(reinterpret_cast<const void*>(&BuildHook));
    uint8_t* const stub = MakeStub(w);
    if (!stub) return fail("no memory near the game for the stub");
    g_layout = l;
    g_build = reinterpret_cast<BuildFn>(s.build);
    if (!PointSite(s.call, 0xE8, stub)) {
        FreeOwnCode(stub);
        return fail("could not write the hook");
    }
    g_installed = true;
    Log(OPF_FARLIST_SAY "installed (off): the scene init task's call exe+0x%X of exe+0x%X; view: command lines +%Xh, culling +%Xh; ray tracing scene: entries +%Xh, at scene +%Xh; "
        "scene: objects +%Xh, places +%Xh, bounds +%Xh, flags +%Xh; object: cached entry +%Xh, balls +%Xh; view: a bit per object +%Xh (every offset read from code)",
        kTag, static_cast<unsigned>(s.call - game.base), static_cast<unsigned>(s.build - game.base), l.viewCmds, l.viewCull, l.rtList, l.sceneRt, l.prims, l.transforms,
        l.bounds, l.rtFlags, l.infoCached, l.infoBalls, l.viewSeen);
    if (!write) return true;
    // the write part (WaterFarTrees): the second hook, the engine's allocator. Off, both hooks only hand on.
    const auto failWrite = [&](const char* why) {
        WriteCode(s.call, before);              // both hooks or none; the first stub stays, nobody calls it
        g_installed = false;
        return fail(why);
    };
    StubWriter w2;
    w2.Jump(reinterpret_cast<const void*>(&GatherHook));
    uint8_t* const stub2 = MakeStub(w2);
    if (!stub2) return failWrite("no memory near the game for the second stub");
    g_gather = reinterpret_cast<GatherFn>(s.gather);
    g_mem.alloc = reinterpret_cast<decltype(g_mem.alloc)>(s.alloc);
    g_mem.release = reinterpret_cast<decltype(g_mem.release)>(s.release);
    g_viewHidden = s.viewHidden;
    g_viewHiddenFree = s.viewHiddenFree;
    g_viewShowOnly = s.viewShowOnly;
    if (!PointSite(s.gatherCall, 0xE8, stub2)) {
        FreeOwnCode(stub2);
        return failWrite("could not write the second hook");
    }
    g_writeInstalled = true;
    Log(OPF_FARLIST_SAY "the write part is installed (off): the gather task's call exe+0x%X of exe+0x%X; view: hidden objects +%Xh / +%Xh, show only +%Xh; the engine's allocator exe+0x%X / exe+0x%X",
        kTag, static_cast<unsigned>(s.gatherCall - game.base), static_cast<unsigned>(s.gather - game.base), s.viewHidden, s.viewHiddenFree, s.viewShowOnly,
        static_cast<unsigned>(s.alloc - game.base), static_cast<unsigned>(s.release - game.base));
    return true;
}

// Monitor thread, every second: the keys, a request for the sets, whose the scenes are, the report every 5 s.
void SetFarList(int count, int dump, int trees, int test)
{
    if (!g_installed) {
        return;
    }
    if (const char* const why = g_broken.load(); why && why != g_saidBroken) {
        g_saidBroken = why;
        Log(OPF_FARLIST_SAY "%s: WaterFarTrees switched itself off until the next start; from the next scene on the frames are the game's", kTag, why);
    }
    const int mode = count == 1;
    if (mode != g_seenMode) {
        Report();                               // what the value until now counted
        g_seenMode = mode;
        g_ticks = 0;
        g_mode.store(mode, std::memory_order_relaxed);
    }
    const int write = trees != 1 ? kWriteOff : test == 1 ? kWriteTrees : test == 2 ? kWriteNoShade : test == 3 ? kWriteInside : test == 4 ? kWriteCompact : test == 5 ? kWriteAngle : test == 6 ? kWriteProof : kWriteAll;
    const int keys = (trees == 1 ? 16 : 0) + (test & 15);  // every change of either key is said, also one that changes nothing
    if (keys != g_seenWrite) {
        if (mode) Report();
        g_seenWrite = keys;
        g_seenRef = -2;
        if (!g_writeInstalled)
            Log(OPF_FARLIST_SAY "WaterFarTrees=%d: the write part is not installed (a place in the game was not found): nothing is written", kTag, trees == 1);
        else {
            g_write.store(write, std::memory_order_relaxed);
            g_settled.store(0, std::memory_order_relaxed);
            g_seenSettled = -1;
            Log("[%s] WaterFarTrees=%d: %s", kTag, trees == 1, write == kWriteOff ? "the game's frames, nothing is written"
                : "far trees, buildings, rocks and far land are written into the ray tracing scenes, for the ray traced water only");
        }
    }
    if (g_writeInstalled && write != kWriteOff) {  // whose the scenes are, said when it changes
        const int ref = g_lastRef.load(std::memory_order_relaxed);
        if (ref != g_seenRef && ref >= 0) {
            g_seenRef = ref;
            if (ref == kOurs) Log(OPF_FARLIST_SAY "the ray tracing scenes are ours: far pieces and far land for the water are written", kTag);
            else Log(OPF_FARLIST_SAY "the ray tracing scenes are the game's (%s): nothing is written", kTag, kRefText[ref]);
        }
        if (const uint32_t n = g_landed.serial.load(std::memory_order_acquire); n != g_seenLanded) {
            g_seenLanded = n;
            Log(OPF_FARLIST_SAY "after the loading screen: first scene of ours after %u ms, last change of the far pieces after %u ms (looked at for %u ms); smallest ball %u cm, %u pieces", kTag,
                g_landed.firstMs.load(std::memory_order_relaxed), g_landed.lastMs.load(std::memory_order_relaxed), static_cast<unsigned>(kLandedFor / 1000), g_landed.ball.load(std::memory_order_relaxed),
                g_landed.pieces.load(std::memory_order_relaxed));
        }
        const int settled = g_settled.load(std::memory_order_relaxed) >= kSettled;
        if (mode && settled != g_seenSettled) {  // only while counting: a line for the test kit, not for a player's log
            g_seenSettled = settled;
            Log(OPF_FARLIST_SAY "the far pieces are %s", kTag, settled ? "settled: no group waits, the safety limit stands still" : "being filled in, or a scene was not ours");
        }
    }
    if (dump > 0 && dump != g_seenDump) {
        g_seenDump = dump;
        g_dumpWant.store(dump, std::memory_order_relaxed);
    }
    if (mode && ++g_ticks >= 5) {
        g_ticks = 0;
        Report();
    }
}


// Monitor thread, every second: WaterFarLandFit. Every change is said, with what it does; a value outside the rule is said and counts as 0.
// Nothing is stored unless the write part of WaterFarTrees is in the game: the key is a part of that one and does nothing alone.
void SetFarLandFit(int fit)
{
    bool same = fit == g_seenFit, off = !fit;
    if (same) return;
    if (!g_writeInstalled) {                    // WaterFarTrees was not installed at start-up, or a place in the game was not found
        if (!off && !g_saidFitIdle) {
            g_saidFitIdle = true;
            Log(OPF_FARLIST_SAY "WaterFarLandFit=%d does nothing until the next start: it is a part of WaterFarTrees, which is not in the game", kTag, fit);
        }
        return;
    }
    g_seenFit = fit;
    bool bad = false;
    uint32_t key = LandFitRule(fit, &bad);
    if (bad) Log(OPF_FARLIST_SAY "WaterFarLandFit=%d is not 0, 1 or 2: taken as 0", kTag, fit);
    g_landFit.store(key, std::memory_order_relaxed);
    g_settled.store(0, std::memory_order_relaxed);
    g_seenSettled = -1;
    static const char* const kSay[] = {
        "one land twin per far land entry, 1.5 m under the land, as before",
        "each far land entry gets a second twin at the land's own height that only the water's far rays meet (mask 20h); the land that shades stays the lower one",
        "each far land entry gets a second twin at the land's own height, and it shades as well (mask 28h)"};
    Log(OPF_FARLIST_SAY "WaterFarLandFit=%d: %s; acts in scenes that WaterFarTrees writes", kTag, LandFitOf(key), kSay[LandFitOf(key)]);
}

// ---- self-test ----
namespace {
int g_testBuilds = 0;
void* g_testArgs[2] = {};
void* TestBuild(void* rtScene, void* out)
{
    ++g_testBuilds;
    g_testArgs[0] = rtScene;
    g_testArgs[1] = out;
    return out;
}
uint64_t g_testNow = 0;
uint64_t TestNow() { return g_testNow; }

// the write part's fakes: the engine's allocator, the far height, the shade pass, the engine's two functions
struct TestWrite {
    void* own[16] = {};
    int allocs = 0, frees = 0, foreign = 0;
    void* lastForeign[2] = {};
    bool failAlloc = false;
    int liftCalls = 0, liftZero = 0;
    float liftGives = kLiftCm;
    bool wanted = true;
    int shadeCalls = 0, shadeNum = 0, shadeListNum = 0;
    void* shadeEntries = nullptr;
    float shadeGives = 0.f;
    bool shadeMarks = false;
    char order[24] = {};
    int orderN = 0;
    const uint8_t *rtList = nullptr, *cmds = nullptr;  // the made-up scene's two lists (TArray)
    int32_t seenNum = 0, seenLines = 0;                // ... as the engine's function met them
    bool inner = false, innerAsked = false;            // the engine's function reaches the scene's hook (RtDeadInstanceTrim 1, the copies' shade 1)
    int gathers = 0;
    void* gatherArgs[3] = {};
    const uint32_t* map = nullptr;
    uint32_t mapAtGather = 0;
} g_tw;
void TwOrder(char c) { if (g_tw.orderN < 23) g_tw.order[g_tw.orderN++] = c; }
void* TwAlloc(size_t bytes, uint32_t alignment)
{
    if (g_tw.failAlloc) return nullptr;
    void* const p = _aligned_malloc(bytes, alignment ? alignment : 16);
    for (void*& o : g_tw.own)
        if (!o) { o = p; break; }
    ++g_tw.allocs;
    return p;
}
void TwFree(void* p)
{
    ++g_tw.frees;
    for (void*& o : g_tw.own)
        if (o == p) { _aligned_free(p); o = nullptr; return; }
    if (g_tw.foreign < 2) g_tw.lastForeign[g_tw.foreign] = p;  // one of the made-up scene's static arrays: "given back to the engine"
    ++g_tw.foreign;
}
float TwOwnLift(float cm)
{
    if (!(cm > 0.f)) { ++g_tw.liftZero; return 0.f; }
    ++g_tw.liftCalls;
    TwOrder('L');
    return g_tw.liftGives;
}
bool TwWanted() { return g_tw.wanted; }
float TwShadeFirst(void* entries, int32_t num)
{
    ++g_tw.shadeCalls;
    g_tw.shadeEntries = entries;
    g_tw.shadeNum = num;
    g_tw.shadeListNum = Rd<Arr>(g_tw.rtList, 0).num;
    TwOrder('S');
    if (g_tw.shadeMarks && g_tw.shadeGives > 0.f)  // as the copies' shade pass: every entry whose mask is exactly 20h gets the shadow bit
        for (int32_t i = 0; i < num; ++i)
            if (static_cast<Entry*>(entries)[i].mask == kFarMask) static_cast<Entry*>(entries)[i].mask = kFarMask | kShadowMask;
    return g_tw.shadeGives;
}
void TwFarDone(bool done) { TwOrder(done ? 'D' : 'd'); }
void* TwBuild(void* rtScene, void* out)
{
    TwOrder('B');
    const Arr list = Rd<Arr>(g_tw.rtList, 0);
    g_tw.seenNum = list.num;
    g_tw.seenLines = Rd<Arr>(g_tw.cmds, 0).num;
    if (g_tw.inner) {
        int32_t num = list.num;
        g_tw.innerAsked = RtDeadTrimTestScene(const_cast<uint8_t*>(list.data), &num, 1, 1, kLiftCm);
    }
    return TestBuild(rtScene, out);
}
void TwGather(void* scene, void* view, void* result)
{
    ++g_tw.gathers;
    g_tw.gatherArgs[0] = scene; g_tw.gatherArgs[1] = view; g_tw.gatherArgs[2] = result;
    g_tw.mapAtGather = g_tw.map ? g_tw.map[0] : 0;
}
int g_testLoading = 0;
int TestLoading() { return g_testLoading; }
void ForgetMemo(Work* w)                        // every object unknown again; the blocks stay
{
    for (size_t i = 0; w->memo && i < w->memoCap; ++i)
        if (w->memo[i]) memset(w->memo[i], 0, kMemoChunk * sizeof(Memo));
    ++w->keepGen;
    w->setUsed = 0;
}
bool g_testMenu = false;
bool TestMenu() { return g_testMenu; }
void ForgetWay(Work* w)                         // no arrival under way, no scene before this one
{
    w->arriving = w->camKnown = w->wasLoading = w->hadLand = w->stepped = w->follow = false;
    w->arriveAt = w->tail = 0;
    w->landedAt = w->firstUs = w->lastUs = 0;
}
const char* g_testWriteBad = "farlist: the write part's tests did not run";
}  // namespace

const char* FarListTestWrite() { return g_testWriteBad; }

const char* FarListFind(const GameModule& game, uint32_t rva[2], uint32_t offs[15])
{
    Sites s;
    Layout l;
    if (const char* const why = Find(game, &s, &l)) return why;
    rva[0] = static_cast<uint32_t>(s.call - game.base);
    rva[1] = static_cast<uint32_t>(s.build - game.base);
    const uint32_t o[15] = {l.viewCmds, l.viewCull, l.viewInit, l.rtList, l.sceneRt, l.prims, l.transforms, l.proxies, l.bounds, l.rtFlags, l.groupIds, l.infoCached, l.infoBalls, l.infoSmallest, l.viewSeen};
    memcpy(offs, o, sizeof o);
    return nullptr;
}

// The write part's places in the exe: the gather task's call and its function, the allocator's two functions; the view's three offsets.
const char* FarListFindWrite(const GameModule& game, uint32_t rva[4], uint32_t offs[3])
{
    Sites s;
    Layout l;
    if (const char* const why = Find(game, &s, &l)) return why;
    if (const char* const why = FindWrite(game, l, &s)) return why;
    rva[0] = static_cast<uint32_t>(s.gatherCall - game.base);
    rva[1] = static_cast<uint32_t>(s.gather - game.base);
    rva[2] = static_cast<uint32_t>(s.alloc - game.base);
    rva[3] = static_cast<uint32_t>(s.release - game.base);
    offs[0] = s.viewHidden; offs[1] = s.viewHiddenFree; offs[2] = s.viewShowOnly;
    return nullptr;
}

namespace {
// A small world for the long way (FarListTestWay): 24 groups with an object, pieces, bounds and an engine's bit list of their own, and one far land piece.
struct WayWorld {
    static constexpr int kGroups = 24, kNums = 32, kLand = 30, kPieces = 80, kList = 160, kLines = 400;
    struct Group {
        Ball balls[kPieces]; uint32_t bits[3], n; int32_t base; float minDraw; int num, shape, body; uint8_t mask; bool there, decal, asked;
    } g[kGroups];
    uint8_t body[kGroups][2][0x90], view[0x100], scene[2][0x200], mats[kNums][kMatrixSize];  // two objects per group: "made anew" is the other one
    const uint8_t* infos[kNums];
    uint8_t flags[kNums];
    PrimBounds bounds[kNums];
    Arr boundChunk, matChunk;
    const Arr *boundChunks[1], *matChunks[1];
    Entry entries[kList];
    Line lines[kLines];
    uint32_t bits[2][kGroups][3], asked[2], askedN, land[1];  // the engine's bit lists lie elsewhere in every second scene
    int shapes[2];
    double cam[3];
    // The scene as the engine makes it: objects, bounds, the list and its command lines, from the groups as they are now.
    void Lay(const Layout& L, int turn)
    {
        const auto put = [](uint8_t* at, size_t off, auto v) { memcpy(at + off, &v, sizeof v); };
        memset(infos, 0, sizeof infos); memset(flags, 0, sizeof flags); memset(bounds, 0, sizeof bounds);
        memset(entries, 0, sizeof entries); memset(lines, 0, sizeof lines);
        asked[0] = asked[1] = askedN = 0;
        int32_t n = 0, ln = 0;
        for (int p = 0; p < kNums; ++p) {
            for (int i = 0; i < kGroups; ++i) {
                Group& q = g[i];
                if (q.num != p) continue;
                Entry c{};
                c.shape = &shapes[q.shape]; c.basePlace = q.base; c.entries = q.n; c.userData = static_cast<uint32_t>(p); c.mask = q.mask; c.flags = kOpaque;
                put(body[i][q.body], L.infoCached, c);
                put(body[i][q.body], L.infoBalls, Arr{reinterpret_cast<const uint8_t*>(q.balls), static_cast<int32_t>(q.n), static_cast<int32_t>(q.n)});
                infos[p] = body[i][q.body];
                flags[p] = kPrimCached;
                double lo[3] = {1e30, 1e30, 1e30}, hi[3] = {-1e30, -1e30, -1e30};
                for (uint32_t k = 0; k < q.n; ++k)
                    for (int a = 0; a < 3; ++a) {
                        if (q.balls[k].o[a] - q.balls[k].r < lo[a]) lo[a] = q.balls[k].o[a] - q.balls[k].r;
                        if (q.balls[k].o[a] + q.balls[k].r > hi[a]) hi[a] = q.balls[k].o[a] + q.balls[k].r;
                    }
                Ball& b = bounds[p].b;
                double d2 = 0.;
                for (int a = 0; a < 3; ++a) { b.o[a] = 0.5 * (lo[a] + hi[a]); b.e[a] = 0.5 * (hi[a] - lo[a]); d2 += b.e[a] * b.e[a]; }
                b.r = std::sqrt(d2);
                bounds[p].minDraw = q.minDraw;
                if (!q.there) continue;
                memcpy(bits[turn & 1][i], q.bits, sizeof q.bits);
                if (q.n > 1) { c.bits = bits[turn & 1][i]; c.bitWords = static_cast<int32_t>((q.n + 31) / 32); }
                for (int k = 0; k < (q.decal ? 2 : 1); ++k) {
                    c.layer = static_cast<uint8_t>(k);
                    lines[ln++] = Line{&lines[0], static_cast<uint32_t>(n), 0, {}};
                    if (i % 3 == 0) lines[ln++] = Line{&lines[1], static_cast<uint32_t>(n), 1, {}};
                    entries[n++] = c;
                }
                if (q.asked) { asked[p / 32] |= 1u << (p % 32); ++askedN; }
            }
            if (p != kLand) continue;
            land[0] = kLand;
            flags[p] = kPrimFar;
            infos[p] = body[0][0];
            Entry c{};
            c.shape = &shapes[0]; c.basePlace = -1; c.entries = 1; c.userList = land; c.userNum = 1; c.mask = kFarMask; c.flags = kOpaque;
            lines[ln++] = Line{&lines[0], static_cast<uint32_t>(n), 0, {}};
            entries[n++] = c;
        }
        memset(view, 0, sizeof view);
        CullIn cull{};
        cull.mode = 3; cull.radius = 30000.f; cull.minDraw = 1; cull.byOr = 1; cull.all = 1;
        memcpy(cull.origin, cam, sizeof cull.origin);
        put(view, L.viewCull, cull);
        put(view, L.viewSeen, ~uint32_t{0});
        put(view, L.viewSeen + 24, int32_t{kNums});
        put(view, L.viewCmds, Arr{reinterpret_cast<const uint8_t*>(lines), ln, kLines});
        boundChunk = Arr{reinterpret_cast<const uint8_t*>(bounds), kNums, 1024};
        matChunk = Arr{reinterpret_cast<const uint8_t*>(mats), kNums, 1024};
        boundChunks[0] = &boundChunk; matChunks[0] = &matChunk;
        for (uint8_t* const s : {scene[0], scene[1]}) {
            memset(s, 0, sizeof scene[0]);
            put(s + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(entries), n, kList});
            put(s, L.prims, Arr{reinterpret_cast<const uint8_t*>(infos), kNums, kNums});
            put(s, L.proxies, Arr{reinterpret_cast<const uint8_t*>(infos), kNums, kNums});
            put(s, L.rtFlags, Arr{flags, kNums, kNums});
            put(s, L.bounds, Arr{reinterpret_cast<const uint8_t*>(boundChunks), 1, 1});
            put(s, L.bounds + sizeof(Arr), uint32_t{kNums});
            put(s, L.transforms, Arr{reinterpret_cast<const uint8_t*>(matChunks), 1, 1});
            put(s, L.transforms + sizeof(Arr), uint32_t{kNums});
        }
    }
};
// What one scene holds behind our hook: every entry with what its lists say (not where they lie), every command line, the sums.
struct WayShot { int32_t n, lines; uint64_t far1, border, groups, neutral; Entry e[WayWorld::kList]; uint32_t bits[WayWorld::kList][3]; double mat[16]; Line l[WayWorld::kLines]; };
enum WayBlind { kSeesAll = 0, kNotMoved, kNotSmallest, kNotBounds, kNotObject, kNotBits, kWayBlinds };

// A long made-up way, every scene of it twice: by the pass with everything it keeps, and by a second one that forgets everything before each
// scene, so that it decides every group anew from its pieces. Meanwhile the camera walks, stands and jumps, the engine's bits change, groups go
// and come back, move, are made anew at the same number, get another shape, more or fewer pieces, another first place, another number, a second
// entry, are asked for or not, the smallest ball changes, the ray tracing scene changes, and the kept sets are tidied up. The two frames must
// say the same, entry by entry, bit by bit. Then the same way with one of the comparison's questions answered "nothing changed" on purpose:
// that must be found, or this test could not find a real fault. Uses the made-up layout and the fakes of FarListTestRun.
const char* FarListTestWay()
{
    static WayWorld W;
    static WayShot kept, anew, last;
    static Work other;
    const Layout& L = g_layout;
    const Asked keepAsked = g_asked;
    const int keepWrite = g_write.load();
    const uint8_t *const keepList = g_tw.rtList, *const keepCmds = g_tw.cmds;
    const char* bad = nullptr;
    static char text[160];
    uint32_t seed = 1;
    const auto rnd = [&seed](uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; };
    int outBox = 0, at = 0, step = 0;
    double ball = 250.;
    const auto start = [&](uint32_t s) {
        seed = s;
        memset(static_cast<void*>(&W), 0, sizeof W);
        for (int i = 0; i < WayWorld::kNums; ++i) { const double m[4] = {i * 1000., -i * 500., 100., 1.}; memcpy(W.mats[i] + kMatrixPlace, m, sizeof m); }
        for (int i = 0; i < WayWorld::kGroups; ++i) {
            WayWorld::Group& q = W.g[i];
            const double far1 = 3000. + rnd(100000), turn = rnd(6283) / 1000., cx = far1 * std::cos(turn), cy = far1 * std::sin(turn);
            const bool little = i % 8 == 7;     // nothing of tree size in it
            for (Ball& b : q.balls) {
                b.o[0] = cx + rnd(12000) - 6000.; b.o[1] = cy + rnd(12000) - 6000.; b.o[2] = rnd(2000) - 1000.;
                b.r = little ? 50. + rnd(180) : 120. + rnd(1200);
                b.e[0] = b.e[1] = b.e[2] = b.r * 0.6;
            }
            q.n = 1 + rnd(WayWorld::kPieces);
            for (uint32_t& b : q.bits) b = i % 3 ? 0u : rnd(1u << 24) * 257u;  // most groups have no live piece, as far away in the game
            q.base = 1000 * i; q.num = i; q.mask = static_cast<uint8_t>(i % 11 == 5 ? 0x02 : i % 2 ? 0x09 : 0x01); q.there = true;
        }
        ball = 250.; at = 0; step = 0;
        ForgetMemo(&g_work); ForgetMemo(&other);
        ForgetWay(&g_work); ForgetWay(&other);
        g_work.keepScene = other.keepScene = nullptr;
    };
    const auto shot = [&](WayShot* o) {
        memset(static_cast<void*>(o), 0, sizeof *o);
        const Arr list = Rd<Arr>(W.scene[at] + L.sceneRt, L.rtList), cmds = Rd<Arr>(W.view, L.viewCmds);
        o->n = list.num; o->lines = cmds.num;
        const Tally& t = g_sums.sum;
        o->far1 = t.farTrees; o->border = t.border; o->groups = t.planGroups; o->neutral = t.wrNeutral;
        const uint32_t *const b0 = g_work.slot ? g_work.slot->bits : nullptr, *const b1 = b0 ? b0 + g_work.slot->bitCap : nullptr;
        for (int i = 0; i < list.num && i < WayWorld::kList; ++i) {
            Entry& e = o->e[i];
            e = Rd<Entry>(list.data, static_cast<size_t>(i) * sizeof(Entry));
            if (e.bits) memcpy(o->bits[i], e.bits, static_cast<size_t>(e.bitWords > 3 ? 3 : e.bitWords) * 4);
            if (e.bits >= b0 && e.bits < b1) e.bits = nullptr;
            if (e.matrices) { memcpy(o->mat, e.matrices, sizeof o->mat); e.matrices = nullptr; }
        }
        for (int i = 0; i < cmds.num && i < WayWorld::kLines; ++i) o->l[i] = Rd<Line>(cmds.data, static_cast<size_t>(i) * sizeof(Line));
    };
    // one scene; blind: the question whose answer is made "nothing changed" for every kept group
    const auto scene = [&](WayShot* o, int blind) {
        W.Lay(L, step);
        g_tw.rtList = W.scene[at] + L.sceneRt + L.rtList; g_tw.cmds = W.view + L.viewCmds;
        g_tw.orderN = 0;
        g_asked.view = W.view; g_asked.now = W.asked; g_asked.bits = WayWorld::kNums; g_asked.n = W.askedN; g_asked.pending = true;
        g_work.limit = Limit{}; g_work.limit.ball = static_cast<int>(ball);
        g_work.period = 1;
        for (uint32_t i = 0; blind && i < g_work.keepN; ++i) {
            Keep& k = g_work.keeps[i];
            if (k.gen != g_work.keepGen || k.prim >= static_cast<uint32_t>(WayWorld::kGroups)) continue;
            const PrimBounds& pb = W.bounds[k.prim];
            if (blind == kNotMoved) {
                for (int a = 0; a < 3; ++a) k.v[a] = static_cast<float>(W.cam[a]);
            } else if (blind == kNotSmallest) { k.under = 0.f; k.over = 1e30f; }
            else if (blind == kNotBounds) { memcpy(k.at, pb.b.o, 24); k.at[3] = pb.b.r; k.minDraw = pb.minDraw; }
            else if (blind == kNotObject) k.info = W.infos[k.prim];
            else if (k.kind == kSets && g_work.slot) {
                for (const Entry& now : W.entries)
                    if (now.shape && !now.userList && now.userData == k.prim && now.entries == k.n && now.bits)
                        memcpy(g_work.slot->bits + k.off + 2 * static_cast<size_t>((k.n + 31) / 32), now.bits, static_cast<size_t>((k.n + 31) / 32) * 4);
            }
        }
        g_lastOurs = true;
        g_sums = Sums{};
        void* closure[2] = {W.view, W.scene[at] + L.sceneRt};
        BuildHook(closure[1], &outBox, closure);
        g_testNow += 16000;
        shot(o);
        return g_sums.ours == 1 && !g_broken.load() && !g_sums.sum.pending && !g_sums.sum.waited && !g_sums.sum.wrLineDiff;
    };
    constexpr int kEvents = 16;
    int happened[kEvents] = {}, tidied = 0, changed = 0;
    uint64_t same = 0, looked = 0, proved = 0;
    // the next place and what happens there
    const auto next = [&] {
        ++step;
        const uint32_t walk = rnd(100);
        if (walk >= 30) {                       // else the camera stands: a kept answer is as old as the way allows
            const double by = walk >= 97 ? 8000. : 100. + rnd(walk >= 80 ? 2900u : 400u), turn = rnd(6283) / 1000.;
            W.cam[0] += by * std::cos(turn); W.cam[1] += by * std::sin(turn);
            for (int a = 0; a < 2; ++a) if (std::fabs(W.cam[a]) > 30000.) W.cam[a] *= 0.3;  // a journey back
        }
        if (rnd(100) >= 60) return;
        const int what = static_cast<int>(rnd(kEvents));
        WayWorld::Group& q = W.g[rnd(WayWorld::kGroups)];
        if (what == 9 && rnd(6)) return;        // the ray tracing scene changes seldom: everything kept goes with it
        ++happened[what];
        switch (what) {
        case 0: case 1: q.bits[0] ^= 1u << rnd(32); q.bits[1] ^= 1u << rnd(32); break;  // the engine's own answer changes
        case 2: q.there = !q.there || rnd(3); break;
        case 3: { const double x = rnd(6000) - 3000., y = rnd(6000) - 3000.; for (Ball& b : q.balls) { b.o[0] += x; b.o[1] += y; } break; }  // it moves, as the same object
        case 4: {                               // made anew at the same number, its pieces in another order: only the object's address tells
            q.body ^= 1;
            for (uint32_t i = 0; i + 1 < q.n; i += 2) { const Ball b = q.balls[i]; q.balls[i] = q.balls[i + 1]; q.balls[i + 1] = b; }
            break;
        }
        case 5: q.shape ^= 1; break;
        case 6: case 7: case 8: q.n = 1 + rnd(WayWorld::kPieces); break;
        case 9: at ^= 1; break;
        case 10: q.base += 100; break;
        case 11: { WayWorld::Group& r = W.g[rnd(WayWorld::kGroups)]; const int n = q.num; q.num = r.num; r.num = n; break; }
        case 12: q.decal = !q.decal; break;
        case 13: q.asked = !q.asked && rnd(2); break;
        case 14: ball = 250. + 10. * rnd(60); break;
        default: q.minDraw = rnd(2) ? 0.f : 20000.f + 1000.f * static_cast<float>(rnd(40)); break;
        }
    };
    g_write = kWriteProof;                      // the frame of test 0, and every eighth kept group is proved besides
    start(1);
    for (int i = 0; i < 4000 && !bad; ++i) {
        next();
        g_work.setsFull = 300;
        if (i % 97 == 50 && g_work.slot && FitBits(g_work.slot, g_work.setUsed + 1000)) g_work.setUsed += 1000;  // rooms nobody owns
        const size_t used = g_work.setUsed;
        const uint32_t gen = g_work.keepGen;
        const bool ok = scene(&kept, kSeesAll);
        tidied += gen == g_work.keepGen && g_work.setUsed < used;
        same += g_sums.sum.same + g_sums.sum.kept + g_sums.sum.allNear;
        looked += g_sums.sum.looked;
        proved += g_sums.sum.proofLooked;
        const bool proof = !g_sums.sum.proofDiff;
        changed += memcmp(&kept, &last, sizeof kept) != 0;
        memcpy(static_cast<void*>(&last), &kept, sizeof last);
        std::swap(g_work, other);
        ForgetMemo(&g_work);
        const bool ok2 = scene(&anew, kSeesAll);
        const bool all = !g_sums.sum.same && !g_sums.sum.kept;
        std::swap(g_work, other);
        if (!ok || !ok2 || !all || !proof || memcmp(&kept, &anew, sizeof kept)) {
            snprintf(text, sizeof text, "farwrite: the long way, step %d: %s", i, !ok || !ok2 ? "a scene was not ours, or a group waited" : !all ? "the second pass did not forget" : !proof ? "test 6 finds a difference" : "the kept frame is not the one a new look at everything gives");
            bad = text;
        }
    }
    bool every = true;
    for (int i = 0; i < kEvents; ++i) every = every && happened[i] >= 5;
    if (!bad && (!every || tidied < 10 || changed < 1000 || same < looked / 2 || proved < 1000)) bad = "farwrite: the long way does not hold what it should: every kind of change, sets tidied up, frames that differ, many groups not looked up";
    g_write = kWriteAll;
    for (int blind = 1; blind < kWayBlinds && !bad; ++blind) {
        int wrong = 0;
        start(static_cast<uint32_t>(blind) + 1);
        for (int i = 0; i < 700; ++i) {
            next();
            scene(&kept, blind);
            std::swap(g_work, other);
            ForgetMemo(&g_work);
            scene(&anew, kSeesAll);
            std::swap(g_work, other);
            wrong += memcmp(&kept, &anew, sizeof kept) != 0;
        }
        if (!wrong) {
            snprintf(text, sizeof text, "farwrite: the long way does not find a pass that misses a change (kind %d)", blind);
            bad = text;
        }
    }
    g_asked = keepAsked;
    g_write = keepWrite;
    g_tw.rtList = keepList; g_tw.cmds = keepCmds;
    g_broken = nullptr;
    g_sums = Sums{};
    for (Work* const w : {&g_work, &other}) { ForgetMemo(w); ForgetWay(w); w->keepScene = nullptr; w->limit = Limit{}; w->sweep = Sweep{}; w->done = SweepDone{}; w->candDoneN = 0; w->lastPiecesKnown = false; w->fillSince = 0; }
    for (Slot& sl : g_work.slots)
        if (sl.scene == W.scene[0] + L.sceneRt || sl.scene == W.scene[1] + L.sceneRt) sl.scene = nullptr;
    return bad;
}
}  // namespace

// The decide part alone, then the whole pass over a made-up scene. nullptr = all good, else the failing case.
const char* FarListTestRun()
{
    const char* bad = nullptr;
    const auto ck = [&](bool ok, const char* what) { if (!ok && !bad) bad = what; };

    // ---- Classify: the three sets and the ring (circle 300 m -> ring 298 m)
    Rule r;
    const auto ball = [](double dist, double radius) { Ball b{}; b.o[0] = dist; b.r = radius; b.e[0] = b.e[1] = b.e[2] = radius * 0.6; return b; };
    bool old = true;
    ck(Classify(r, ball(10000, 500), true, 0.f, &old) == kNear && !old, "farlist: a live tree wholly inside the ring is the engine's alone");
    ck(Classify(r, ball(29300, 500), true, 0.f, &old) == kNear, "farlist: ... also when its ball just touches the ring from inside");
    ck(Classify(r, ball(29301, 500), true, 0.f, &old) == kBorder && !old, "farlist: a live tree with a part of its ball outside the ring is a border tree");
    ck(Classify(r, ball(30400, 500), true, 0.f, &old) == kBorder && old, "farlist: a live tree wholly outside the ring is a border tree too (the first rule lost it)");
    ck(Classify(r, ball(30299, 500), true, 0.f, &old) == kBorder && !old, "farlist: ... and the first rule's loss starts where the ball leaves the ring");
    ck(Classify(r, ball(29301, 500), false, 0.f, &old) == kFar && !old, "farlist: a tree without the engine's bit and a part outside the ring is a far tree");
    ck(Classify(r, ball(29300, 500), false, 0.f, &old) == kInside, "farlist: a tree without the engine's bit wholly inside the ring is in no set");
    ck(Classify(r, ball(100000, 500), false, 0.f, &old) == kFar && Classify(r, ball(100001, 500), false, 0.f, &old) == kBeyond, "farlist: far trees end at the limit, by the ball's middle");
    ck(Classify(r, ball(50000, 249), false, 0.f, &old) == kSmall && Classify(r, ball(50000, 250), false, 0.f, &old) == kFar, "farlist: a ball under 2.5 m is no tree");
    ck(Classify(r, ball(50000, 500), false, 60000.f, &old) == kTooNear && Classify(r, ball(50000, 500), true, 60000.f, &old) == kTooNear, "farlist: a tree nearer than its group's smallest draw distance is in no set");
    r.minDrawOn = false;
    ck(Classify(r, ball(50000, 500), false, 60000.f, &old) == kFar, "farlist: ... unless the engine does not ask for that distance");
    r.minDrawOn = true;
    r.v[0] = 1000; r.v[1] = -2000; r.v[2] = 500;
    Ball away = ball(1000, 500);
    away.o[1] = -2000 + 40000;
    ck(Classify(r, away, false, 0.f, &old) == kFar, "farlist: distances are measured from the camera");
    r = Rule{};
    for (double d = 20000; d < 110000 && !bad; d += 37) {  // no tree in two sets or in none that should be in one
        const Kind live = Classify(r, ball(d, 700), true, 0.f, &old), dead = Classify(r, ball(d, 700), false, 0.f, &old);
        const bool part = d + 700 > r.ring;
        ck((live == kBorder) == part && (live == kNear) == !part && (dead == kFar) == (part && d <= r.limit) && (dead == kInside) == !part, "farlist: every tree with a part outside the ring is in exactly one set");
    }

    // ---- DecideGroup: in place against twins
    Ball trees[5] = {ball(10000, 500), ball(29700, 500), ball(40000, 500), ball(120000, 500), ball(30400, 500)};
    uint32_t bits[1] = {0xFFFFFFE0u | 1u | 2u | 16u};  // as the engine: the bits past the last plant are set
    uint32_t farBits[1] = {~0u}, borderBits[1] = {~0u};
    GroupPlan p;
    DecideGroup(r, trees, 5, bits, 0.f, false, farBits, borderBits, &p);
    ck(p.n[kNear] == 1 && p.n[kBorder] == 2 && p.n[kFar] == 1 && p.n[kBeyond] == 1 && p.live == 3 && p.oldLost == 1 && p.lastFar == 3 && p.lastBorder == 5 &&
           p.action == (kTwinFar | kTwinBorder) && farBits[0] == 4 && borderBits[0] == (2u | 16u),
       "farlist: a group partly inside the ring: a far twin and a border twin, each ending after its last tree");
    Ball deadGroup[3] = {ball(50000, 600), ball(55000, 100), ball(60000, 600)};
    uint32_t none[1] = {0xFFFFFFF8u};
    DecideGroup(r, deadGroup, 3, none, 0.f, false, farBits, borderBits, &p);
    ck(p.n[kFar] == 2 && p.n[kSmall] == 1 && !p.live && p.lastFar == 3 && p.action == kInPlace && farBits[0] == 5 && !borderBits[0], "farlist: a group without a live plant is changed in place");
    DecideGroup(r, deadGroup, 3, none, 0.f, true, nullptr, nullptr, &p);
    ck(p.action == kTwinFar && p.n[kFar] == 2, "farlist: ... but gets a twin with its own bits when a second entry shares its bit memory");
    DecideGroup(r, trees, 5, bits, 0.f, false, farBits, borderBits, &p, 1, 3);
    ck(p.live == 3 && p.n[kFar] == 1 && p.n[kBorder] == 1 && p.n[kSmall] == 3 && !p.n[kNear] && farBits[0] == 4 && borderBits[0] == 2, "farlist: only the plants from the first to the last tree are looked at; the live ones are counted from the bits");
    {
        static uint32_t many[3] = {0x80000001u, 0xFFFFFFFFu, 0xFFFFFFFFu};
        static Ball tiny[70];
        DecideGroup(r, tiny, 70, many, 0.f, false, nullptr, nullptr, &p, 0, 0);
        ck(p.live == 2 + 32 + 6 && p.n[kSmall] == 70 && p.action == kLeave, "farlist: live plants of a group over several words, without the bits past the last plant");
    }
    {                                           // between which smallest balls the sets stay as they are
        const Ball sizes[4] = {ball(50000, 300), ball(55000, 480), ball(60000, 700), ball(10000, 455)};
        const uint32_t some[1] = {0xFFFFFFF0u | 4u};
        Rule at;
        at.minBall = 460.;
        uint32_t f0[1], b0[1], f1[1], b1[1];
        DecideGroup(at, sizes, 4, some, 0.f, false, f0, b0, &p);
        ck(p.under == 455. && p.over == 480., "farlist: a group's answer stands between its largest ball that is too small and its smallest that is not, wherever they lie");
        const GroupPlan first = p;
        Work rw{};
        Keep kept{};
        kept.stamp = rw.ruleStamp; kept.under = RoundUp(first.under); kept.over = RoundDown(first.over);
        int out = 0;
        for (int m = 250; m <= 1000; ++m) {
            at.minBall = m;
            DecideGroup(at, sizes, 4, some, 0.f, false, f1, b1, &p);
            const bool equal = f0[0] == f1[0] && b0[0] == b1[0] && p.action == first.action && p.lastFar == first.lastFar;
            if (SameRule(rw, kept, at)) ck(equal && m > 455 && m <= 480, "farlist: ... and is never taken for another one");
            else ++out;
            if (m <= 300 || m > 480) ck(!equal, "farlist: (outside it these sets do change)");
        }
        ck(out == 751 - 25, "farlist: ... nor given up inside it");
        ck(RoundUp(0.1) >= 0.1 && RoundDown(0.1) <= 0.1 && RoundUp(16777217.) >= 16777217. && RoundDown(16777217.) <= 16777217. && RoundDown(1e30) <= 1e30, "farlist: the two are rounded to the safe side");
    }
    r.v[0] = 123.; r.v[1] = -456.; r.v[2] = 78.;  // squared distances say the same as distances
    for (double d = 100; d < 40000 && !bad; d += 7.3) {
        const Ball b = ball(d, 250. + d / 9.);
        const double dist = Dist(b.o, r.v);
        ck(Outside(r, dist * dist, b.r) == (dist + b.r > r.ring) && Outside(r, dist * dist, 30000.), "farlist: the ring by squared distances");
    }
    r = Rule{};
    for (int k = 0; k < 4 && !bad; ++k) {       // how far the camera may go before a ball can change its set: whatever the direction, not sooner
        Rule at;
        at.byAngle = (k & 1) != 0; at.minBall = at.byAngle ? 600. : 300.; at.limit = at.byAngle ? 200000. : 100000.;
        const float least = k & 2 ? 40000.f : 0.f;
        for (double d = 5000; d < 230000 && !bad; d += 1733)
            for (const double rad : {240., 299., 700., 1500.})
                for (const bool bit : {false, true}) {
                    const Ball b = ball(d, rad);
                    const Kind was = Classify(at, b, bit, least, &old);
                    const double go = Slack(at, b, bit, least);
                    for (int way = 0; way < 6 && go < 1e29; ++way) {
                        Rule moved = at;
                        moved.v[way / 2] += (way & 1 ? -1. : 1.) * (go - 0.01);
                        ck(go <= 0.01 || Classify(moved, b, bit, least, &old) == was, "farlist: within its slack a piece stays in its set");
                    }
                }
    }
    {
        Rule moved = r;
        moved.v[0] = 401.;
        ck(Slack(r, trees[1], true, 0.f) == 400. && Classify(r, trees[1], true, 0.f, &old) == kBorder && Classify(moved, trees[1], true, 0.f, &old) == kNear && Slack(r, ball(50000, 249), true, 0.f) > 1e29,
           "farlist: ... and just behind it the border tree is the engine's alone; a small ball never counts");
        double slack = 0.;
        DecideGroup(r, trees, 5, bits, 0.f, false, nullptr, nullptr, &p, 0, 5, false, &slack);
        ck(slack == 400., "farlist: a group's slack is its nearest piece's");
    }
    {                                           // what the keys' values at start-up put into the game (also a test build's start with the count on, WaterFarTrees 0)
        const FarListParts off = FarListAtStart(0, 0, 0, 0), count = FarListAtStart(1, 0, 0, 0), trees1 = FarListAtStart(0, 1, 0, 0), world = FarListAtStart(0, 0, 3000, 0), shade = FarListAtStart(0, 0, 0, 1);
        ck(!off.count && !off.write && !off.lift, "farlist: every key 0 at the start: nothing is installed");
        ck(count.count && count.write && count.lift && trees1.count && trees1.write && trees1.lift, "farlist: the count or WaterFarTrees on at the start: every part, so that each key works when it is switched on later");
        ck(!world.count && !world.write && world.lift && !shade.count && shade.lift, "farlist: a test script's copies alone: only the far height");
    }
    DecideGroup(r, deadGroup, 1, nullptr, 0.f, false, nullptr, nullptr, &p);
    ck(p.live == 1 && p.n[kBorder] == 1 && p.action == kTwinBorder && p.lastBorder == 1, "farlist: a group of one has no bit list and counts as live");
    Ball faraway[2] = {ball(150000, 600), ball(160000, 600)};
    uint32_t none2[1] = {0xFFFFFFFCu};
    DecideGroup(r, faraway, 2, none2, 0.f, false, nullptr, nullptr, &p);
    ck(p.action == kLeave && p.n[kBeyond] == 2, "farlist: a group beyond the limit is left alone");

    // ---- the safety limit: a little at a time, never a crowd of trees in one frame
    Limit lim;
    ck(!LimitStep(&lim, kTreeCap + 1, true, 4) && !LimitStep(&lim, kTreeCap + 1, true, 4) && !LimitStep(&lim, kTreeCap + 1, true, 4) && lim.ball == 250, "farlist: the limit waits until the asked groups have had their turn");
    ck(LimitStep(&lim, kTreeCap + 1, true, 4) && lim.ball == 260 && lim.radiusM == 1000, "farlist: ... then the smallest ball grows by 10 cm, the reach stays");
    for (int i = 0; i < 9; ++i) LimitStep(&lim, kTreeCap + 1, true, 10);
    ck(lim.ball == 260, "farlist: many asked groups: a longer wait between two steps");
    ck(LimitStep(&lim, kTreeCap + 1, true, 10) && lim.ball == 270, "farlist: ... of as many scenes as a round takes");
    for (int i = 0; i < 4; ++i) LimitStep(&lim, kTreeCap * 3, false, 1);
    ck(lim.ball == 370, "farlist: far over the cap: 100 cm at most, also while groups still wait");
    int steps = 0, most = 0;
    for (int i = 0; i < 4000 && lim.ball < kBallMax; ++i) { const int was = lim.ball; steps += LimitStep(&lim, kTreeCap * 11 / 10, true, 4); if (lim.ball - was > most) most = lim.ball - was; }
    ck(lim.ball == kBallMax && lim.radiusM == 1000 && steps == 24 && most == 40, "farlist: 10 % over: 40 cm per step up to the largest");
    for (int i = 0; i < 4; ++i) LimitStep(&lim, kTreeCap + 1, true, 4);
    ck(lim.radiusM == 995, "farlist: only then the reach goes back, 5 m per step");
    for (int i = 0; i < 4000; ++i) LimitStep(&lim, kTreeCap * 2, true, 4);
    ck(lim.radiusM == kLimitMinM && lim.ball == kBallMax && !LimitStep(&lim, kTreeCap * 2, true, 4), "farlist: the limit never goes under 400 m");
    for (int i = 0; i < 1000; ++i) LimitStep(&lim, kTreeCap * 92 / 100, true, 4);
    ck(lim.radiusM == kLimitMinM, "farlist: from 92 % to the cap the limit stays: no back and forth");
    for (int i = 0; i < 1000; ++i) LimitStep(&lim, 0, false, 4);
    ck(lim.radiusM == kLimitMinM, "farlist: ... and it does not come back while groups still wait to be read or asked for");
    lim.rest = 0;
    for (int i = 0; i < 15; ++i) LimitStep(&lim, kTreeCap * 9 / 10, true, 4);
    ck(lim.radiusM == kLimitMinM && LimitStep(&lim, kTreeCap * 9 / 10, true, 4) && lim.radiusM == kLimitMinM + 5, "farlist: under 92 % it comes back 5 m per 16 scenes, the reach first");
    for (int i = 0; i < 16 * 30; ++i) LimitStep(&lim, 0, true, 4);
    ck(lim.radiusM == kLimitMaxM && lim.ball == kBallMax, "farlist: ... up to 1 km (20 m per step under 60 %)");
    for (int i = 0; i < 16 * 54; ++i) LimitStep(&lim, 0, true, 4);
    ck(lim.radiusM == kLimitMaxM && lim.ball == 250 && !LimitStep(&lim, 0, true, 4), "farlist: ... then the size, down to 2.5 m");
    {                                           // the limit set in one go, from a count by size
        uint32_t size[kSizes] = {};
        Limit l3;
        size[0] = kTreeCap;
        ck(!LimitSet(&l3, size) && l3.ball == 250, "farlist: as many pieces as the cap: nothing to set");
        size[kSizes - 1] = 1;
        ck(LimitSet(&l3, size) && l3.ball == 260 && !LimitSet(&l3, size), "farlist: one more: the smallest class goes, in one go, and that stands");
        for (uint32_t& s : size) s = 0;
        for (int k = 0; k < kSizes - 1; ++k) size[k] = 300;  // 31,500 pieces, evenly by size
        const auto left = [&](int from) { uint64_t n = 0; for (int k = (from - 250) / kSizeStep; k < kSizes; ++k) n += size[k]; return n; };
        l3 = Limit{};
        ck(LimitSet(&l3, size) && left(l3.ball) * 100 <= kTreeCap * kLimitAim && left(l3.ball - 10) * 100 > kTreeCap * kLimitAim && l3.radiusM == kLimitMaxM, "farlist: far too many: just under 96 % of the cap at once");
        const int at = l3.ball;
        l3.ball = at + 10;
        ck(left(l3.ball) * 100 >= kTreeCap * kLimitHold && !LimitSet(&l3, size) && l3.ball == at + 10, "farlist: a limit inside its band stays, as in plain play");
        l3.ball = 1000;
        ck(LimitSet(&l3, size) && l3.ball == at, "farlist: from the place before, far too coarse: back in one go");
        l3.radiusM = 500;
        ck(LimitSet(&l3, size) && l3.ball == at && l3.radiusM == kLimitMaxM, "farlist: ... and the reach too");
        for (uint32_t& s : size) s = 0;
        size[kSizes - 1] = kTreeCap * 2;
        l3 = Limit{};
        ck(LimitSet(&l3, size) && l3.ball == kBallMax && l3.radiusM == kLimitMaxM && !LimitSet(&l3, size), "farlist: too many of the very largest: the largest smallest ball; the reach is left to the small steps");
        // the classes say the same as the rule: counted from a class on = the pieces the rule takes at that smallest ball, by size and by size against distance
        for (int k = 0; k < 2; ++k) {
            Rule cr;
            cr.byAngle = k == 1;
            for (uint32_t& s : size) s = 0;
            static Ball lot[600];
            uint32_t seed = 7;
            for (Ball& b : lot) {
                seed = seed * 1664525u + 1013904223u;
                b = ball(30000 + (seed >> 8) % 160000, 200. + (seed >> 4) % 1300 + 0.5);
                const int c0 = SizeClass(cr, b.r, Dist2(b.o, cr.v));
                if (c0 >= 0) ++size[c0];
            }
            bool all = true;
            for (int m = 250; m <= kBallMax; m += kSizeStep) {
                cr.minBall = m;
                uint64_t n = 0;
                for (const Ball& b : lot) n += IsWanted(cr, b.r, Dist2(b.o, cr.v));
                all = all && n == left(m);
            }
            ck(all, "farlist: the count by size equals what the rule takes, for every smallest ball the limit can be set to");
        }
    }
    {
        Rule lr;
        Limit l2;
        l2.ball = 600; l2.radiusM = 700;
        LimitRule(l2, false, &lr);
        ck(lr.minBall == 600. && lr.limit == 70000. && !lr.byAngle, "farlist: the limit's numbers become the rule's");
        LimitRule(l2, true, &lr);
        ck(lr.limit == 140000. && lr.byAngle && Classify(lr, ball(50000, 299), false, 0.f, &old) == kSmall && Classify(lr, ball(50000, 301), false, 0.f, &old) == kFar &&
               Classify(lr, ball(130000, 700), false, 0.f, &old) == kSmall && Classify(lr, ball(130000, 800), false, 0.f, &old) == kFar && Classify(lr, ball(30000, 249), false, 0.f, &old) == kSmall &&
               Classify(lr, ball(30000, 251), false, 0.f, &old) == kFar && Classify(lr, ball(141000, 2000), false, 0.f, &old) == kBeyond,
           "farlist: test 5: 6 m at 1 km means 3 m at 500 m and 7.8 m at 1.3 km, never under 2.5 m, out to twice the reach");
    }
    {                                           // the rule by size, whatever the solid flag
        Rule big;
        ck(IsWanted(big, 250., 1e10) && !IsWanted(big, 249.9, 1e6), "farlist: a piece counts from a ball of 2.5 m");
        big.minBall = 600.;
        ck(IsWanted(big, 600., 1e10) && !IsWanted(big, 599., 1e6), "farlist: ... or from the size the safety limit has stepped to");
        Entry g{};
        g.mask = 0x09; g.basePlace = 5; g.entries = 3; g.flags = kOpaque;
        ck(IsGroup(g), "farlist: a forced opaque group is a group of ours (most far trees, every building and rock)");
        g.flags = 0;
        ck(IsGroup(g), "farlist: ... and so is a cut-out one");
        g.mask = 0x02; ck(!IsGroup(g), "farlist: a group that reflection rays do not see as solid is none");
        g.mask = 0x29; ck(!IsGroup(g), "farlist: a far field group is none");
        g.mask = 0x09; g.basePlace = -1; ck(!IsGroup(g), "farlist: places of its own: none");
        g.basePlace = 5; g.matrixNum = 1; ck(!IsGroup(g), "farlist: own matrices: none");
        g.matrixNum = 0; g.entries = 0; ck(!IsGroup(g), "farlist: an empty group: none");
    }

    // ---- the gate
    CullIn c{};
    c.mode = 3; c.radius = 30000.f;
    ck(Gate(c) == kGateNone, "farlist: culling mode 3 with a 300 m circle is taken");
    c.mode = 2; ck(Gate(c) == kGateMode, "farlist: another culling mode: the game's frame");
    c.mode = 3; c.useGroups = 1; ck(Gate(c) == kGateGroups, "farlist: culling by group numbers: the game's frame");
    c.useGroups = 0; c.radius = 95000.f; ck(Gate(c) == kGateRadius, "farlist: a circle over 900 m: the game's frame");
    c.radius = 9000.f; ck(Gate(c) == kGateRadius, "farlist: a circle under 100 m: the game's frame");

    // ---- the whole pass over a made-up scene
    const Layout keepLayout = g_layout;
    const BuildFn keepBuild = g_build;
    const NowFn keepNow = g_now;
    int (*const keepLoading)() = g_loadingNow;
    bool (*const keepMenu)() = g_menuNow;
    g_loadingNow = &TestLoading;
    g_menuNow = &TestMenu;
    Layout& L = g_layout;
    L = Layout{};
    L.viewCmds = 0x00; L.viewCull = 0x10; L.viewInit = 0x60; L.viewSeen = 0x60;
    L.rtList = 0x08; L.sceneRt = 0x100;
    L.prims = 0x00; L.transforms = 0x10; L.proxies = 0x28; L.bounds = 0x38; L.rtFlags = 0x50; L.groupIds = 0x60;
    L.infoCached = 0x08; L.infoBalls = 0x70; L.infoSmallest = 0x80;
    g_build = &TestBuild;
    g_now = &TestNow;
    constexpr int kObjs = 6;
    alignas(16) static uint8_t view[0x100], scene[0x200], info[kObjs][0x90], flags[kObjs], matrices[kObjs][kMatrixSize];
    static const uint8_t* infos[kObjs];
    static const uint8_t* proxies[kObjs];
    static PrimBounds bounds[kObjs];
    static Arr boundChunk, matrixChunk;
    static const Arr* boundChunks[1];
    static const Arr* matrixChunks[1];
    static Entry entries[8];
    static Line lines[8];
    static Ball balls0[5], balls1[3], balls5[3];
    static uint32_t bits0[1], bits1[1], users[2];
    struct Snapshot { uint8_t view[0x100], scene[0x200], info[kObjs][0x90], flags[kObjs]; Entry entries[8]; Line lines[8]; Ball b0[5], b1[3], b5[3]; uint32_t bits0, bits1, users[2]; PrimBounds bounds[kObjs]; };
    static Snapshot before, after;
    const auto put = [](uint8_t* at, size_t off, auto v) { memcpy(at + off, &v, sizeof v); };
    const auto snap = [&](Snapshot* s) {
        memcpy(s->view, view, sizeof view); memcpy(s->scene, scene, sizeof scene); memcpy(s->info, info, sizeof info); memcpy(s->flags, flags, sizeof flags);
        memcpy(s->entries, entries, sizeof entries); memcpy(s->lines, lines, sizeof lines); memcpy(s->b0, balls0, sizeof balls0); memcpy(s->b1, balls1, sizeof balls1);
        memcpy(s->b5, balls5, sizeof balls5); s->bits0 = bits0[0]; s->bits1 = bits1[0]; memcpy(s->users, users, sizeof users); memcpy(s->bounds, bounds, sizeof bounds);
    };
    void* closure[2] = {view, scene + L.sceneRt};
    void* sceneArg = closure[1];
    int outBox = 0;
    const auto build = [&](int cullMode) {
        memset(view, 0, sizeof view); memset(scene, 0, sizeof scene); memset(info, 0, sizeof info); memset(matrices, 0, sizeof matrices);
        memset(entries, 0, sizeof entries); memset(bounds, 0, sizeof bounds);
        CullIn cull{};
        cull.mode = static_cast<uint8_t>(cullMode); cull.radius = 30000.f; cull.minDraw = 1; cull.byOr = 1; cull.all = 1;
        put(view, L.viewCull, cull);
        put(view, L.viewSeen, uint32_t{0x1F});    // the engine saw every object but the last
        put(view, L.viewSeen + 24, int32_t{kObjs});
        memcpy(balls0, trees, sizeof balls0);
        memcpy(balls1, deadGroup, sizeof balls1);
        balls5[0] = ball(70000, 600); balls5[1] = ball(20000, 600); balls5[2] = ball(80000, 100);
        bits0[0] = bits[0]; bits1[0] = none[0];
        users[0] = 3; users[1] = 4;
        const auto object = [&](int i, uint32_t n, const Ball* b, uint8_t mask, uint8_t entryFlags, uint8_t primFlags, int32_t base) {
            Entry ce{};
            ce.shape = &info[i]; ce.basePlace = base; ce.entries = n; ce.userData = static_cast<uint32_t>(i); ce.mask = mask; ce.flags = entryFlags;
            put(info[i], L.infoCached, ce);
            put(info[i], L.infoBalls, Arr{reinterpret_cast<const uint8_t*>(b), static_cast<int32_t>(n), static_cast<int32_t>(n)});
            infos[i] = info[i]; proxies[i] = info[i]; flags[i] = primFlags;
            bounds[i].b = ball(30000, 5000);
            const double at[3] = {30000, 100, -100};
            memcpy(matrices[i] + kMatrixPlace, at, sizeof at);
            return ce;
        };
        Entry e0 = object(0, 5, balls0, 0x09, 0, kPrimCached, 100);
        e0.bits = bits0; e0.bitWords = 1;
        Entry e1 = object(1, 3, balls1, 0x09, 0, kPrimCached, 200);
        e1.bits = bits1; e1.bitWords = 1;
        Entry e2 = object(2, 3, balls1, 0x02, 0, kPrimCached, 300);  // not seen as solid by reflection rays: no group of ours
        e2.bits = bits1; e2.bitWords = 1;
        object(3, 1, balls1, kFarMask, kOpaque, kPrimFar, -1);
        object(4, 1, balls1, kFarMask, kOpaque, kPrimFar, -1);
        Entry land{};                                                       // far land: two pieces with an object number each
        land.shape = &info[3]; land.basePlace = -1; land.entries = 2; land.userList = users; land.userNum = 2; land.mask = kFarMask; land.flags = kOpaque;
        object(5, 3, balls5, 0x09, 0, kPrimCached, 400);                    // a tree group the engine did not take
        entries[0] = e0; entries[1] = e1; entries[2] = e2; entries[3] = land;
        lines[0] = Line{&lines[0], 0, 0, {}}; lines[1] = Line{&lines[0], 0, 0, {}}; lines[2] = Line{&lines[0], 1, 0, {}}; lines[3] = Line{&lines[0], 3, 0, {}}; lines[4] = Line{&lines[0], 2, 0, {}};
        put(view, L.viewCmds, Arr{reinterpret_cast<const uint8_t*>(lines), 5, 8});
        put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(entries), 4, 8});
        put(scene, L.prims, Arr{reinterpret_cast<const uint8_t*>(infos), kObjs, kObjs});
        put(scene, L.proxies, Arr{reinterpret_cast<const uint8_t*>(proxies), kObjs, kObjs});
        put(scene, L.rtFlags, Arr{flags, kObjs, kObjs});
        boundChunk = Arr{reinterpret_cast<const uint8_t*>(bounds), kObjs, 1024};
        matrixChunk = Arr{reinterpret_cast<const uint8_t*>(matrices), kObjs, 1024};
        boundChunks[0] = &boundChunk; matrixChunks[0] = &matrixChunk;
        put(scene, L.bounds, Arr{reinterpret_cast<const uint8_t*>(boundChunks), 1, 1});
        put(scene, L.bounds + sizeof(Arr), uint32_t{kObjs});
        put(scene, L.transforms, Arr{reinterpret_cast<const uint8_t*>(matrixChunks), 1, 1});
        put(scene, L.transforms + sizeof(Arr), uint32_t{kObjs});
        g_sums = Sums{};
        g_work.sweep = Sweep{}; g_work.done = SweepDone{}; g_work.limit = Limit{};
        ForgetMemo(&g_work);
        g_work.sceneNo = 0;
        g_work.lastPiecesKnown = false; g_work.fillSince = 0;
        ForgetWay(&g_work);
        g_testLoading = 0;
        g_testMenu = false;
        g_broken = nullptr;
        g_testBuilds = 0;
        g_testNow = 5000000;
        snap(&before);
    };
    const auto run = [&] {
        const bool ok = BuildHook(sceneArg, &outBox, closure) == &outBox && g_testArgs[0] == sceneArg && g_testArgs[1] == &outBox;
        g_testNow += 16000;
        return ok;
    };
    const auto same = [&] { snap(&after); return !memcmp(&before, &after, sizeof before); };

    build(3);
    g_mode = 0;
    void* wild[2] = {reinterpret_cast<void*>(uintptr_t{0x1000}), reinterpret_cast<void*>(uintptr_t{0x2000})};
    ck(BuildHook(wild[1], &outBox, reinterpret_cast<void**>(uintptr_t{0x3000})) == &outBox && g_testBuilds == 1 && !g_broken && !g_sums.scenes && same(),
       "farlist: key 0 reads nothing and touches nothing; the engine's function runs with its own arguments");
    g_mode = 1;
    ck(run() && g_testBuilds == 2 && !g_broken && g_sums.scenes == 1, "farlist: key 1: the scene is counted and the engine's function runs once");
    {
        const Tally& t = g_sums.sum;
        ck(t.farTrees == 3 && t.border == 2 && t.nearTrees == 1 && t.beyond == 1 && t.smallPlants == 1 && t.oldLost == 1 && !t.inside, "farlist: the made-up scene's three sets");
        ck(t.cand == 2 && t.treeGroups == 2 && t.inPlace == 1 && t.deadBack == 1 && t.twinFar == 1 && t.twinBorder == 1 && t.twinEntries == 8 && t.twinDead == 5 && t.lines == 4,
           "farlist: one group in place with one dead plant back; two twins with their entries, dead plants and command lines");
        ck(t.landGroups == 1 && t.landPieces == 2 && t.landPlaced == 2 && t.landInside == 2 && t.landLines == 1 && !t.copyGroups, "farlist: the far land's pieces and their places");
        ck(t.entryNum == 4 && t.entryNeed == 7 && t.entryMax == 8 && t.lineNum == 5 && t.lineNeed == 10 && t.lineMax == 8 && t.grow == 1 && g_sums.growScenes == 1,
           "farlist: what the lists would need: 3 more entries fit, 5 more lines do not");
        ck(t.walked == 8 && t.renewed == 8 && !t.pending && !t.singles && !t.singlesNear && !t.others && g_sums.setMost == 5, "farlist: how many balls were walked and read anew; no single piece");
        ck(!t.differ && !t.odd && !t.noBits && !t.gpu30 && !t.second && g_sums.noLand == 0, "farlist: no check fails on a sound scene");
    }
    ck(same(), "farlist: counting writes nothing into the scene, the view or the objects");
    for (int i = 0; i < 8; ++i) run();
    ck(g_work.done.sweeps == 1 && g_work.done.objects == kObjs && g_work.done.groups[kOpen] == 1 && g_work.done.trees[kOpen] == 1 && Total(g_work.done.trees) == 1 && g_work.done.inside == 1 && g_work.done.missN == 1 &&
           g_work.missDone[0].kind == 'M' && g_work.missDone[0].prim == 5 && !g_work.done.noShapeTrees && !g_work.done.solos && !g_work.done.cut && !g_work.done.noBits,
       "farlist: the sweep finds the tree group the engine did not take: one far tree, one inside the ring, the small plant not");
    ck(g_work.sweep.at < 0 && same(), "farlist: ... and rests until a second has passed");
    g_testNow += 1000000;
    for (int i = 0; i < 6; ++i) run();
    ck(g_work.done.sweeps == 2, "farlist: the next sweep starts a second after the last one started");
    ck(g_sums.sum.renewed == 11 - 3 && g_sums.sum.farTrees == 3 * g_sums.scenes && g_sums.sum.walked == 8 * g_sums.scenes, "farlist: a known group is not read again: the counts stay, only its trees are walked");
    // the memory: a group whose balls lie elsewhere, or that turned into another one, is read again at once; every group after 4,096 scenes
    static Ball moved[3];
    memcpy(moved, balls1, sizeof moved);
    moved[0].r = 100.;
    g_sums = Sums{};
    put(info[1], L.infoBalls, Arr{reinterpret_cast<const uint8_t*>(moved), 3, 3});
    snap(&before);
    ck(run() && g_sums.sum.renewed == 3 && g_sums.sum.farTrees == 2 && g_sums.sum.walked == 6 && same(), "farlist: new balls are read at once, and the walk starts at the first tree");
    moved[1].r = 700.;                          // changed in place: seen when the group's turn comes
    snap(&before);
    g_sums = Sums{};
    for (uint32_t i = 0; i < kMemoScenes; ++i) run();
    ck(g_sums.sum.renewed >= 8 && InTable(g_work.memo, 1)->trees == 2 && InTable(g_work.memo, 1)->first == 1 && same(), "farlist: every group is read again within 4,096 scenes");
    {                                           // what may be read anew in one scene is limited: a group waits, and is known later
        Work small{};
        ck(FitMemo(&small, 4), "farlist: no memory for the test");
        small.sceneNo = 1;
        uint32_t left = 4;
        uint64_t renewed = 0;
        const Ball g0 = ball(30000, 5000), g1 = ball(40000, 5000);
        const Memo* const one = TreesOf(&small, 0, info[0], balls0, 5, 100, g0, 250., &left, &renewed);
        ck(one && one->trees == 5 && one->first == 0 && one->end == 5 && !left && renewed == 5, "farlist: the first group is always read, however big");
        ck(!TreesOf(&small, 1, info[1], balls1, 3, 200, g0, 250., &left, &renewed) && renewed == 5, "farlist: then the scene's share is used up: an unknown group waits");
        ck(!TreesOf(&small, kMemoChunk + 1, info[1], balls1, 3, 200, g0, 250., &left, &renewed) && !small.memo[1], "farlist: ... also one whose block of memory is not made yet");
        ck(TreesOf(&small, 0, info[0], balls0, 5, 100, g0, 250., &left, &renewed) == one && renewed == 5, "farlist: ... and a known one is still known");
        left = 100;
        const Memo* const two = TreesOf(&small, 1, info[1], balls1, 3, 200, g0, 250., &left, &renewed);
        ck(two && two->trees == 2 && two->first == 0 && two->end == 3 && left == 97, "farlist: in the next scene it is read");
        const uint32_t id1 = two->id, read1 = two->read;
        ck(id1 && read1 && one->id != id1, "farlist: every remembered group has a number of its own");
        ck(TreesOf(&small, 1, info[1], balls1, 3, 201, g0, 250., &left, &renewed) && left == 94 && two->id != id1 && two->read != read1, "farlist: another first place in the scene's list is another group");
        const uint32_t id2 = two->id;
        ck(TreesOf(&small, 1, info[1], balls1, 3, 201, g1, 250., &left, &renewed) && left == 91 && two->id != id2, "farlist: ... and so are other bounds, with everything else the same");
        const uint32_t id3 = two->id, read3 = two->read;
        small.sceneNo = kMemoScenes - 1;
        ck(TreesOf(&small, 1, info[1], balls1, 3, 201, g1, 250., &left, &renewed) && left == 88 && two->id == id3 && two->read != read3, "farlist: read again in its turn: the same group, but read anew");
        ck(FitMemo(&small, 1000000) && small.memoCap > 900 && InTable(small.memo, 1) == two && two->id == id3 && InTable(small.memo, 999999) && !InTable(small.memo, 999999)->read,
           "farlist: a scene with many more objects: nothing is copied, nothing forgotten");
        for (size_t i = 0; i < small.memoCap; ++i)
            if (small.memo[i]) HeapFree(GetProcessHeap(), 0, small.memo[i]);
        HeapFree(GetProcessHeap(), 0, small.memo);
        HeapFree(GetProcessHeap(), 0, small.keepAt);
    }
    // the sweep's reasons, one by one
    const auto sweep = [&](const char* what, Miss why, uint64_t noShape) {
        snap(&before);
        for (int i = 0; i < 8; ++i) run();
        ck(g_work.done.sweeps == 1 && g_work.done.trees[why] == 1 && g_work.done.groups[why] == 1 && Total(g_work.done.trees) == 1 && g_work.done.noShapeTrees == noShape &&
               g_work.missDone[0].bit == why && same(), what);
    };
    build(3); put(view, L.viewSeen, uint32_t{0x3F}); sweep("farlist: a group whose bit is set was seen by the engine and dropped by it", kBitSet, 0);
    build(3); bounds[5].maxCull = 20000.f; sweep("farlist: a group past its largest draw distance", kPastDraw, 0);
    build(3); bounds[5].minDraw = 50000.f; sweep("farlist: a group nearer than its smallest draw distance", kNearDraw, 0);
    build(3); put(info[5], L.infoCached, static_cast<const void*>(nullptr)); sweep("farlist: a group whose cached shape was emptied is still counted, and named", kOpen, 1);
    build(3);
    {
        static uint32_t outside[1] = {0x3F};
        put(view, L.viewSeen + 16, static_cast<const uint32_t*>(outside));
        sweep("farlist: the view's bits behind the pointer count when there is one", kBitSet, 0);
        build(3);
        put(view, L.viewSeen + 24, int32_t{kObjs + 1});
        for (int i = 0; i < 8; ++i) run();
        ck(g_work.done.noBits && g_work.done.trees[kOpen] == 1, "farlist: bits for another number of objects are not used, and that is said");
    }
    build(3);                                   // a static single piece the engine did not take
    flags[5] = kPrimStatic;
    bounds[5].b = ball(50000, 700);
    snap(&before);
    for (int i = 0; i < 8; ++i) run();
    ck(g_work.done.solos == 1 && !Total(g_work.done.trees) && g_work.done.missN == 1 && g_work.missDone[0].kind == 'O' && same(), "farlist: a static single piece the engine did not take is counted on its own");
    build(3);                                   // merged entries: single pieces with an object number each
    users[0] = 3; users[1] = 4;
    entries[3].mask = 0x09; entries[3].flags = 0;
    bounds[3].b = ball(32000, 700); bounds[4].b = ball(10000, 700);
    entries[4] = entries[3];
    entries[4].layer = 1;                       // their decal parts share the list of numbers
    put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(entries), 5, 8});
    snap(&before);
    ck(run() && g_sums.sum.singles == 1 && g_sums.sum.singlesNear == 1 && g_sums.singlesMost == 1 && g_sums.sum.farTrees == 3 && same(),
       "farlist: cut-out single pieces: one reaches out of the ring, one is wholly inside; their second entry is not counted again");
    entries[3].flags = entries[4].flags = kOpaque;
    ck(run() && g_sums.sum.singles == 1, "farlist: solid single pieces are not counted");

    build(3);                                   // a second entry of the same object (its decals)
    entries[2] = entries[1];
    entries[2].layer = 1;
    lines[4].entry = 2;
    snap(&before);
    ck(run() && g_sums.sum.second == 1 && g_sums.sum.inPlace == 0 && g_sums.sum.secondTwin == 1 && g_sums.sum.secondTrees == 2 && g_sums.sum.twinFar == 2 && g_sums.sum.farTrees == 3 && same(),
       "farlist: a dead group with a second entry is counted once and gets a twin");
    build(3);                                   // an entry that is not its object's cached entry
    entries[1].entries = 2;
    snap(&before);
    ck(run() && g_sums.sum.differ == 1 && g_sums.sum.farTrees == 1 && g_sums.sum.cand == 1 && !g_broken, "farlist: one group that differs from its object is left out");
    build(3);                                   // a bit list that is too short
    entries[0].bitWords = 0;
    snap(&before);
    ck(run() && g_sums.sum.odd == 1 && g_sums.sum.farTrees == 2 && !g_broken, "farlist: a group with a short bit list is left out");
    build(3);                                   // an entry with places from the graphics card: never a source
    entries[0].gpuPlaces = &outBox;
    snap(&before);
    ck(run() && g_sums.sum.gpuTree == 1 && g_sums.sum.gpu30 == 1 && g_sums.sum.farTrees == 2 && same(), "farlist: an entry with a GPU buffer of places is counted and never a source");
    build(2);                                   // another culling mode
    ck(run() && g_sums.scenes == 1 && g_sums.gated[kGateMode] == 1 && !g_sums.sum.farTrees && !g_broken && same(), "farlist: another culling mode: the scene is the game's, nothing counted");
    build(3);                                   // no far land: counted, and said
    entries[3].mask = 0x01;
    snap(&before);
    ck(run() && g_sums.noLand == 1 && g_sums.sum.landGroups == 0, "farlist: a scene without far land is named as such");
    // refusals that switch the key off: nothing written, the engine's function still runs
    const auto refused = [&](const char* what) {
        snap(&before);
        const int builds = g_testBuilds;
        ck(run() && g_broken && g_testBuilds == builds + 1 && same(), what);
        const uint64_t scenes = g_sums.scenes;
        ck(run() && g_sums.scenes == scenes && g_testBuilds == builds + 2, "farlist: once off, no scene is read any more");
    };
    build(3); lines[2].entry = 4; refused("farlist: a command line that names no entry: off");
    build(3); put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(entries), 9, 8}); refused("farlist: a list longer than its memory: off");
    build(3); put(scene, L.proxies, Arr{reinterpret_cast<const uint8_t*>(proxies), kObjs - 1, kObjs}); refused("farlist: object lists of different lengths: off");
    build(3); put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(uintptr_t{0x1000}), 4, 8}); refused("farlist: an unreadable entry list: off");
    build(3); infos[0] = reinterpret_cast<const uint8_t*>(uintptr_t{0x1000}); refused("farlist: an unreadable object: off");
    build(3); { CullIn cull = Rd<CullIn>(view, L.viewCull); cull.mode = 9; put(view, L.viewCull, cull); } refused("farlist: culling numbers that make no sense: off");
    build(3); sceneArg = scene; refused("farlist: a closure that does not hold the call's scene: off");
    sceneArg = closure[1];
    build(3);
    for (int i = 0; i < 2; ++i) { entries[i].shape = &outBox; }
    ck(run() && g_sums.sum.differ == 2 && !g_broken, "farlist: two groups that differ are still only left out (the layout is given up above 8 and 1 %)");

    {                                           // the limits of "left out" against "off": 8 and 1 %
        static Entry many[1100];
        static Line none1[1];
        const auto lot = [&](int bad1, bool shortBits) {
            build(3);
            for (int i = 0; i < 1100; ++i) {
                many[i] = entries[1];
                if (i < bad1) { if (shortBits) many[i].bitWords = 0; else many[i].bits = nullptr; }
            }
            put(view, L.viewCmds, Arr{reinterpret_cast<const uint8_t*>(none1), 0, 1});
            put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(many), 1100, 1100});
            snap(&before);
            return run() && same();
        };
        ck(lot(11, true) && !g_broken && g_sums.sum.odd == 11 && g_sums.sum.farTrees == 1089 * 2, "farlist: 11 short bit lists of 1,100 are left out");
        ck(lot(12, true) && g_broken, "farlist: 12 of 1,100 (over 1 %) switch the key off");
        ck(lot(11, false) && !g_broken && !g_sums.gated[kGateNoBits] && g_sums.sum.noBits == 11, "farlist: 11 groups without a bit list are left out");
        ck(lot(12, false) && !g_broken && g_sums.gated[kGateNoBits] == 1, "farlist: with 12 the scene is the game's");
    }

    // ================= the write part (WaterFarTrees): steps 2, 3 and 4 =================
    {
        const char* wbad = nullptr;
        static char wtext[1500];                // every check that fails, once each: one build tells them all, not only the first
        wtext[0] = 0;
        const auto wk = [&](bool ok, const char* what) {
            if (ok) return;
            wbad = wtext;
            const size_t at = strlen(wtext);
            if (!strstr(wtext, what)) snprintf(wtext + at, sizeof wtext - at, "%s%s", at ? " | " : "", what);
        };
        const EngineMem keepMem = g_mem;
        const auto keepLift = g_ownLift;
        const auto keepWanted = g_wanted;
        const auto keepShade = g_shadeFirst;
        const auto keepDone = g_farDone;
        const GatherFn keepGather = g_gather;
        const uint32_t keepHid[3] = {g_viewHidden, g_viewHiddenFree, g_viewShowOnly};
        g_mem.alloc = &TwAlloc; g_mem.release = &TwFree;
        g_ownLift = &TwOwnLift; g_wanted = &TwWanted; g_shadeFirst = &TwShadeFirst; g_farDone = &TwFarDone; g_gather = &TwGather;
        g_build = &TwBuild;
        g_viewHidden = 0x80; g_viewHiddenFree = 0x84; g_viewShowOnly = 0x88;
        g_writeInstalled = true;
        g_mode = 1;
        uint8_t* const listAt = scene + L.sceneRt + L.rtList;
        uint8_t* const cmdsAt = view + L.viewCmds;
        static uint32_t bits5[1];
        // a fresh made-up scene and fresh fakes; the DLL's own memory of the scene before stays (as in the game)
        const auto fresh = [&](int cullMode, int write) {
            build(cullMode);
            for (void*& o : g_tw.own)
                if (o) { _aligned_free(o); o = nullptr; }
            g_tw = TestWrite{};
            g_tw.rtList = listAt; g_tw.cmds = cmdsAt; g_tw.map = reinterpret_cast<const uint32_t*>(view + L.viewSeen);
            lines[1].hidden = 1;
            bits5[0] = 0xFFFFFFF8u;
            g_write = write;
            g_lastOurs = false;
            g_lastRef = -1;
            g_asked.view = nullptr; g_asked.n = 0; g_asked.pending = false; g_asked.bits = 0;
            g_work.candDoneN = 0;
            g_work.period = 1;
            snap(&before);
        };
        // the next frame of the same scene, as the engine makes it: the lists emptied and filled again, their memory kept
        const auto frame = [&] {
            Entry* const e = const_cast<Entry*>(reinterpret_cast<const Entry*>(Rd<Arr>(listAt, 0).data));
            memcpy(e, before.entries, 4 * sizeof(Entry));
            Wr(listAt, offsetof(Arr, num), int32_t{4});
            Wr(cmdsAt, offsetof(Arr, num), int32_t{5});
            bits0[0] = before.bits0; bits1[0] = before.bits1; bits5[0] = 0xFFFFFFF8u;
            put(view, L.viewSeen, uint32_t{0x1F});
            g_tw.orderN = 0; memset(g_tw.order, 0, sizeof g_tw.order);
            g_sums = Sums{};
        };
        const auto E = [&](int i) { return Rd<Entry>(Rd<Arr>(listAt, 0).data, static_cast<size_t>(i) * sizeof(Entry)); };
        const auto Ln = [&](int i) { return Rd<Line>(Rd<Arr>(cmdsAt, 0).data, static_cast<size_t>(i) * sizeof(Line)); };
        const auto listNum = [&] { return Rd<Arr>(listAt, 0).num; };
        const auto lineNum = [&] { return Rd<Arr>(cmdsAt, 0).num; };
        const auto inSlot = [&](const void* p) {
            for (const Slot& sl : g_work.slots)
                if (sl.scene == closure[1]) {
                    const uint8_t* const q = static_cast<const uint8_t*>(p);
                    return (q >= reinterpret_cast<const uint8_t*>(sl.bits) && q < reinterpret_cast<const uint8_t*>(sl.bits + sl.bitCap)) || (q >= sl.mats && q < sl.mats + sl.matCap);
                }
            return false;
        };
        const auto order = [&](const char* want) { return !strcmp(g_tw.order, want); };
        // the engine's own entries of the made-up scene, untouched (but the group changed in place)
        const auto engineSame = [&](bool inPlace1) {
            Entry e1 = before.entries[1];
            const Entry now1 = E(1);
            if (inPlace1) { e1.entries = 3; e1.mask = 0x28; e1.bits = now1.bits; }
            return (!inPlace1 || (inSlot(now1.bits) && now1.bits[0] == 5u)) && !memcmp(&before.entries[0], Rd<Arr>(listAt, 0).data, sizeof(Entry)) && !memcmp(&now1, &e1, sizeof(Entry)) &&
                   !memcmp(&before.entries[2], Rd<Arr>(listAt, 0).data + 2 * sizeof(Entry), 2 * sizeof(Entry)) && bits0[0] == before.bits0 && bits1[0] == before.bits1;
        };

        // ---- key 0: not one byte
        fresh(3, kWriteOff);
        g_mode = 0;
        wk(run() && same() && !g_tw.liftCalls && !g_tw.liftZero && !g_tw.shadeCalls && order("B") && !g_sums.scenes, "farwrite: WaterFarTrees 0 and the count off: nothing read, not one byte written, the engine's function runs");
        g_mode = 1;
        wk(run() && same() && !g_tw.liftCalls && !g_tw.allocs && g_sums.scenes == 1 && !g_sums.writeScenes, "farwrite: WaterFarTrees 0 with the count on: counted, not one byte written");
        GatherHook(scene, view, &outBox);
        wk(same() && g_tw.gathers == 1 && g_tw.gatherArgs[0] == scene && g_tw.gatherArgs[1] == view && g_tw.gatherArgs[2] == &outBox && !g_asked.n, "farwrite: key 0: the second hook asks for nothing and hands on its arguments");

        // ---- all of it (WaterFarTrees 1, test 0): one group in place, two twins, the land's twin, their lines, the lift
        fresh(3, kWriteAll);
        wk(run() && !g_broken && g_sums.ours == 1 && g_sums.refused[kOurs] == 1 && g_lastOurs.load() && g_lastRef.load() == kOurs, "farwrite: the made-up scene is ours");
        wk(order("LDBd") && g_tw.liftCalls == 1 && !g_tw.liftZero && !g_tw.shadeCalls, "farwrite: order: read and decide, the lift, the twins, and only then the engine's function, with the scene's hook told that the lift stands");
        wk(g_tw.seenNum == 7 && g_tw.seenLines == 10 && listNum() == 7 && lineNum() == 10, "farwrite: the engine's function meets 3 more entries and 5 more lines");
        wk(engineSame(true), "farwrite: the engine's entries stay as they are; the dead group is changed in place: mask 20h + its own shadow bit, a bit list of ours (the engine's is not written), ending after its last far tree");
        {
            const Entry e0 = before.entries[0], tf = E(4), tb = E(5), tl = E(6), land = before.entries[3];
            wk(tf.shape == e0.shape && tf.basePlace == e0.basePlace && tf.userData == e0.userData && tf.flags == e0.flags && tf.layer == e0.layer && !tf.gpuPlaces && tf.entries == 3 &&
                   tf.mask == 0x28 && tf.bitWords == 1 && tf.bits != e0.bits && inSlot(tf.bits) && tf.bits[0] == 4,
               "farwrite: the far twin: the source's shape and places, our own bit list in our memory, 20h + the group's shadow bit, ending after the last far tree");
            wk(tb.shape == e0.shape && tb.basePlace == e0.basePlace && tb.entries == 5 && tb.mask == 0x20 && tb.bitWords == 1 && inSlot(tb.bits) && tb.bits != tf.bits && tb.bits[0] == (2u | 16u),
               "farwrite: the border twin: 20h without the shadow bit (the real entry shades, once), its own bits");
            double m0[16], m1[16], src0[16], src1[16];
            memcpy(src0, matrices[3], sizeof src0); memcpy(src1, matrices[4], sizeof src1);
            const bool mats = tl.matrices && inSlot(tl.matrices) && !(reinterpret_cast<uintptr_t>(tl.matrices) & 15);
            if (mats) { memcpy(m0, tl.matrices, sizeof m0); memcpy(m1, static_cast<const uint8_t*>(tl.matrices) + kMatrixSize, sizeof m1); }
            src0[14] -= 150.; src1[14] -= 150.;
            wk(mats && !memcmp(m0, src0, sizeof m0) && !memcmp(m1, src1, sizeof m1) && m0[12] == 30000. && m0[14] == -250., "farwrite: the land twin's matrices are ours: each piece's place from the scene's list, 1.5 m lower");
            wk(tl.shape == land.shape && tl.matrixNum == 2 && tl.basePlace == -1 && !tl.places && !tl.placeNum && !tl.gpuPlaces && tl.entries == 2 && tl.userList == land.userList && tl.userNum == 2 &&
                   !tl.bits && tl.mask == 0x28 && tl.flags == land.flags,
               "farwrite: the land twin: mask 28h, first place -1, no place list (so the engine does not lift it), the object numbers kept");
            const Line a = Ln(5), b = Ln(6), c2 = Ln(7), d = Ln(8), l5 = Ln(9);
            wk(a.entry == 4 && b.entry == 5 && c2.entry == 4 && d.entry == 5 && l5.entry == 6 && a.command == lines[0].command && !a.hidden && !b.hidden && c2.hidden == 1 && d.hidden == 1 && !l5.hidden,
               "farwrite: each twin gets its source's command lines again, with its own number and the hidden mark");
            bool first5 = true;
            for (int i = 0; i < 5; ++i) { const Line o = Ln(i); first5 = first5 && !memcmp(&o, &before.lines[i], sizeof o); }
            wk(first5 && g_tw.allocs == 1 && g_tw.foreign == 1 && g_tw.lastForeign[0] == lines && Rd<Arr>(cmdsAt, 0).max >= 10 && Rd<Arr>(listAt, 0).data == reinterpret_cast<const uint8_t*>(entries),
               "farwrite: the command list grew with the engine's allocator (copied, the old memory given back); the entry list had room and stayed");
            const Tally& t = g_sums.sum;
            wk(t.wrGroups == 2 && t.planGroups == 2 && t.wrInPlace == 1 && t.wrTwins == 2 && t.wrLand == 1 && t.wrLandPieces == 2 && t.wrLines == 5 && t.wrFar == 3 && t.wrBorder == 2 && t.wrGrew == 1 &&
                   !t.wrLineDiff && !t.wrNeutral && !t.noLines && g_sums.wrMostTwins == 3 && g_sums.wrMostLines == 5 && g_sums.wrMostPieces == 5,
               "farwrite: what was written is counted: groups, in place, twins, lines, land, pieces");
        }
        // ---- the key switched off after a scene of ours
        {
            g_write = kWriteOff;
            g_mode = 0;
            frame();
            wk(run() && g_tw.liftZero == 1 && !g_lastOurs.load() && listNum() == 4 && lineNum() == 5 && order("B"), "farwrite: the key switched off: the far height goes back at once, also with the count off; nothing is written");
            wk(run() && g_tw.liftZero == 1, "farwrite: ... once");
            g_write = kWriteAll;
            g_mode = 1;
            frame();
            wk(run() && g_lastOurs.load() && listNum() == 7, "farwrite: ... and on again");
        }
        // ---- two frames in a row: the same again, in the same memory, no growth
        const uint32_t* const bitsWas = E(4).bits;
        const void* const matsWas = E(6).matrices;
        frame();
        wk(run() && listNum() == 7 && lineNum() == 10 && engineSame(true) && E(4).bits == bitsWas && E(4).bits[0] == 4 && E(5).bits[0] == 18 && E(6).matrices == matsWas && E(6).mask == 0x28 &&
               g_tw.allocs == 1 && !g_sums.sum.wrGrew && g_sums.ours == 1 && order("LDBd"),
           "farwrite: the next frame: the same twins, written into the same memory of ours, nothing grows a second time");
        // ---- asked twice for one list (no new frame): nothing is added again, and no twin is ever a source
        g_tw.orderN = 0; memset(g_tw.order, 0, sizeof g_tw.order);
        g_sums = Sums{};
        wk(run() && listNum() == 7 && lineNum() == 10 && g_sums.refused[kRefTwice] == 1 && !g_sums.sum.wrTwins && order("DBd") && g_lastOurs.load() && !g_broken,
           "farwrite: asked twice for the same list: nothing is added a second time, twins are never sources, the lift stands");
        // ---- a scene that shrinks: only the dead group and the land are left
        frame();
        {
            Entry* const e = const_cast<Entry*>(reinterpret_cast<const Entry*>(Rd<Arr>(listAt, 0).data));
            e[0] = before.entries[1]; e[1] = before.entries[3];
            Wr(listAt, offsetof(Arr, num), int32_t{2});
            Line* const ln = const_cast<Line*>(reinterpret_cast<const Line*>(Rd<Arr>(cmdsAt, 0).data));
            ln[0].entry = 0; ln[1].entry = 1;
            Wr(cmdsAt, offsetof(Arr, num), int32_t{2});
            wk(run() && listNum() == 3 && lineNum() == 3 && E(0).mask == 0x28 && E(0).entries == 3 && E(0).bits[0] == 5 && bits1[0] == before.bits1 && E(2).matrixNum == 2 && E(2).mask == 0x28 && Ln(2).entry == 2 &&
                   g_sums.sum.wrTwins == 0 && g_sums.sum.wrLand == 1 && !g_broken,
               "farwrite: a scene that shrinks: the twins follow the list's new length");
            ln[0].entry = 0; ln[1].entry = 0;  // as build() made them
        }
        // ---- WaterFarLandFit: the far land a second time, at its own height, for the water's far rays alone
        {
            bool bf = false;
            // the rule
            wk(LandFitRule(0, &bf) == 0u && !bf && LandFitRule(1, &bf) == 1u && !bf && LandFitRule(2, &bf) == 2u && !bf, "farwrite: landfit: the rule: 0, 1 and 2 are themselves");
            wk(LandFitRule(3, &bf) == 0u && bf && LandFitRule(-1, &bf) == 0u && bf, "farwrite: landfit: the rule: any other value is 0, and said");
            // what one scene holds, without where our own lists lie
            struct FitShot { int32_t n, ln; Entry e[9]; uint32_t bit0[9]; double mat[9][2][16]; Line l[14]; };
            static FitShot fit0, fit1, fit0b;
            const auto fitShot = [&](FitShot* o) {
                memset(static_cast<void*>(o), 0, sizeof *o);
                o->n = listNum(); o->ln = lineNum();
                for (int i = 0; i < o->n && i < 9; ++i) {
                    Entry g = E(i);
                    if (g.bits && g.bitWords > 0) o->bit0[i] = g.bits[0];
                    if (g.matrices && g.matrixNum > 0) memcpy(o->mat[i], g.matrices, static_cast<size_t>(g.matrixNum < 2 ? g.matrixNum : 2) * kMatrixSize);
                    g.bits = nullptr; g.matrices = nullptr;
                    memcpy(&o->e[i], &g, sizeof g);
                }
                for (int i = 0; i < o->ln && i < 14; ++i) { const Line one = Ln(i); memcpy(&o->l[i], &one, sizeof one); }
            };
            // ---- key 0: the frame of ever
            fresh(3, kWriteAll);
            g_landFit = 0u;
            wk(run() && !g_broken && g_sums.ours == 1 && listNum() == 7 && lineNum() == 10 && E(6).mask == 0x28 && E(6).matrixNum == 2 && g_sums.sum.wrLand == 1 && !g_sums.sum.wrLandSeen &&
                   g_sums.sum.entryNeed - g_sums.sum.entryNum == 3 && g_sums.sum.lineNeed - g_sums.sum.lineNum == 5 && g_sums.wrMostTwins == 3 && engineSame(true),
               "farwrite: landfit: key 0: one land twin, 3 more entries and 5 more lines as ever");
            fitShot(&fit0);
            // ---- key 1, switched on between two frames
            frame();
            g_landFit = 1u;
            g_settled = 50u;
            wk(run() && !g_broken && g_sums.ours == 1 && order("LDBd") && g_tw.seenNum == 8 && g_tw.seenLines == 11 && listNum() == 8 && lineNum() == 11,
               "farwrite: landfit: key 1: the engine's function meets one more entry and one more line than at key 0");
            wk(g_settled.load() <= 1u, "farwrite: landfit: a change of the key: the far pieces count as settled anew");
            fitShot(&fit1);
            wk(fit1.n == 8 && fit1.ln == 11 && !memcmp(fit1.e, fit0.e, 7 * sizeof(Entry)) && !memcmp(fit1.bit0, fit0.bit0, 7 * sizeof(uint32_t)) && !memcmp(fit1.mat, fit0.mat, 7 * sizeof fit0.mat[0]) &&
                   !memcmp(fit1.l, fit0.l, 10 * sizeof(Line)) && engineSame(true),
               "farwrite: landfit: key 1 leaves every entry, matrix and line of key 0 as it is: the lower land twin still 28h and 1.5 m down");
            {
                const Entry lo = E(6), up = E(7), land = before.entries[3];
                double u0[16] = {}, u1[16] = {}, l0[16] = {}, s0[16], s1[16];
                memcpy(s0, matrices[3], sizeof s0); memcpy(s1, matrices[4], sizeof s1);
                const bool upMats = up.matrices && lo.matrices && inSlot(up.matrices) && !(reinterpret_cast<uintptr_t>(up.matrices) & 15) &&
                                    up.matrices == static_cast<const uint8_t*>(lo.matrices) + 2 * kMatrixSize;
                if (upMats) { memcpy(u0, up.matrices, sizeof u0); memcpy(u1, static_cast<const uint8_t*>(up.matrices) + kMatrixSize, sizeof u1); memcpy(l0, lo.matrices, sizeof l0); }
                wk(upMats && !memcmp(u0, s0, sizeof u0) && !memcmp(u1, s1, sizeof u1) && u0[12] == 30000. && u0[14] == -100. && l0[14] == -250.,
                   "farwrite: landfit: the seen twin's matrices: a second block right behind the first, each piece's place as the scene has it, bit for bit");
                wk(up.shape == land.shape && up.matrixNum == 2 && up.basePlace == -1 && !up.places && !up.placeNum && !up.gpuPlaces && up.entries == 2 && up.userList == land.userList && up.userNum == 2 &&
                       !up.bits && !up.bitWords && up.flags == land.flags && up.layer == land.layer && up.mask == 0x20 && lo.mask == 0x28,
                   "farwrite: landfit: the seen twin: the land twin's shape, pieces and object numbers, own matrices (the engine does not lift it), mask 20h alone: no shadow ray meets it");
                const Line a = Ln(9), b = Ln(10);
                wk(a.entry == 6 && b.entry == 7 && b.command == a.command && b.hidden == a.hidden, "farwrite: landfit: the seen twin gets the land entry's command line once more, with its own number");
                const Tally& t = g_sums.sum;
                wk(t.wrLand == 1 && t.wrLandSeen == 1 && t.wrLandPieces == 2 && t.wrTwins == 2 && t.wrLines == 6 && !t.wrLineDiff && t.entryNeed - t.entryNum == 4 && t.lineNeed - t.lineNum == 6 &&
                       g_sums.wrMostTwins == 4 && Rd<Arr>(listAt, 0).data == reinterpret_cast<const uint8_t*>(entries),
                   "farwrite: landfit: counted: one seen twin, its line and the needs with it, planned lines equal written ones; a list with room for 8 entries stays where it is");
            }
            // ---- and off again: the third scene is the first
            frame();
            g_landFit = 0u;
            wk(run() && !g_broken && g_sums.ours == 1 && listNum() == 7 && lineNum() == 10 && !g_sums.sum.wrLandSeen, "farwrite: landfit: key 0 again: one land twin");
            fitShot(&fit0b);
            wk(!memcmp(&fit0, &fit0b, sizeof fit0), "farwrite: landfit: 0, 1, 0 over three frames: the third frame is the first again, entry by entry, matrix by matrix, line by line");
            // ---- key 2: the seen twin shades too; never without shade (test 2)
            frame();
            g_landFit = 2u;
            wk(run() && listNum() == 8 && E(7).mask == 0x28 && E(7).matrixNum == 2 && E(6).mask == 0x28 && g_sums.sum.wrLandSeen == 1, "farwrite: landfit: key 2: the seen twin shades as well (28h)");
            fresh(3, kWriteNoShade);
            g_landFit = 2u;
            {
                const bool ran = run() && g_sums.ours == 1;
                const int n = listNum();
                wk(ran && n >= 6 && E(n - 1).mask == 0x20 && E(n - 2).mask == 0x20 && E(n - 1).matrixNum == 2 && E(n - 2).matrixNum == 2 && g_sums.sum.wrLandSeen == 1 && !g_sums.sum.wrLineDiff,
                   "farwrite: landfit: test 2 (no shade): both land twins 20h, also at key 2");
            }
            // ---- test 1 has no land twins of ours, so no seen one either
            fresh(3, kWriteTrees);
            g_tw.shadeGives = kLiftCm; g_tw.shadeMarks = true;
            g_landFit = 1u;
            wk(run() && listNum() == 6 && lineNum() == 9 && !E(4).matrixNum && !E(5).matrixNum && !g_sums.sum.wrLand && !g_sums.sum.wrLandSeen && !g_sums.sum.wrLineDiff,
               "farwrite: landfit: test 1 (land from a script's copies): no land twin of ours and no seen one");
            // ---- all or nothing: no memory for the second block of matrices; no room in the engine's list
            fresh(3, kWriteAll);
            g_landFit = 1u;
            g_testMatsMost = 3 * kMatrixSize;   // the first block (2 pieces) fits, both do not
            wk(run() && same() && !g_broken && g_sums.refused[kRefMemory] == 1 && !g_sums.ours && !g_tw.liftCalls && !g_lastOurs.load(),
               "farwrite: landfit: no memory for the second block of matrices: nothing is written, not the first twin either: the game's frame");
            fresh(3, kWriteAll);
            g_landFit = 0u;
            wk(run() && g_sums.ours == 1 && listNum() == 7 && E(6).matrixNum == 2, "farwrite: landfit: ... and key 0 asks for no more memory than ever");
            g_testMatsMost = 0;
            fresh(3, kWriteAll);
            put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(entries), 4, 7});
            snap(&before);
            g_landFit = 1u;
            wk(run() && !g_broken && g_sums.ours == 1 && listNum() == 8 && lineNum() == 11 && Rd<Arr>(listAt, 0).max >= 8 && Rd<Arr>(listAt, 0).data != reinterpret_cast<const uint8_t*>(entries) &&
                   engineSame(true) && E(6).mask == 0x28 && E(7).mask == 0x20 && E(7).matrixNum == 2 && Ln(10).entry == 7 && g_sums.sum.wrGrew == 2,
               "farwrite: landfit: a list with room for the first land twin only grows with the engine's allocator before anything is written");
            fresh(3, kWriteAll);
            put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(entries), 4, 7});
            snap(&before);
            g_landFit = 1u;
            g_tw.failAlloc = true;
            wk(run() && same() && !g_broken && g_sums.refused[kRefGrow] == 1 && !g_sums.ours && !g_tw.liftCalls,
               "farwrite: landfit: ... and without memory from the engine nothing is written at all: no frame with the lower twin alone");
            // ---- the key as the monitor thread hands it over
            g_landFit = 0u;
            g_seenFit = 0; g_saidFitIdle = false;
            g_settled = 50u;
            SetFarLandFit(1);
            wk(g_landFit.load() == 1u && g_settled.load() == 0u, "farwrite: landfit: the key from the ini is stored; the far pieces count as settled anew");
            g_settled = 50u;
            SetFarLandFit(1);
            wk(g_landFit.load() == 1u && g_settled.load() == 50u, "farwrite: landfit: ... the same value again changes nothing");
            SetFarLandFit(2);
            wk(g_landFit.load() == 2u, "farwrite: landfit: ... 2");
            SetFarLandFit(3);
            wk(g_landFit.load() == 0u, "farwrite: landfit: ... a value outside the rule: 0");
            SetFarLandFit(1);
            g_writeInstalled = false;
            SetFarLandFit(2);
            wk(g_landFit.load() == 1u && g_saidFitIdle, "farwrite: landfit: ... without the write part of WaterFarTrees nothing is stored, and it is said");
            g_writeInstalled = true;
            SetFarLandFit(0);
            wk(g_landFit.load() == 0u, "farwrite: landfit: ... and 0 again");
            g_seenFit = 0; g_saidFitIdle = false;
            g_work.landFitWas = 0;
        }
        // ---- growth of both lists
        fresh(3, kWriteAll);
        put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(entries), 4, 4});
        put(view, L.viewCmds, Arr{reinterpret_cast<const uint8_t*>(lines), 5, 5});
        snap(&before);
        wk(run() && !g_broken && g_tw.allocs == 2 && g_tw.foreign == 2 && g_tw.lastForeign[0] == entries && g_tw.lastForeign[1] == lines && listNum() == 7 && lineNum() == 10 &&
               Rd<Arr>(listAt, 0).max >= 7 && Rd<Arr>(cmdsAt, 0).max >= 10 && Rd<Arr>(listAt, 0).data != reinterpret_cast<const uint8_t*>(entries) && engineSame(true) && E(4).bits[0] == 4 &&
               E(6).matrixNum == 2 && Ln(9).entry == 6 && g_sums.sum.wrGrew == 2,
           "farwrite: both lists full: both grow with the engine's allocator, the engine's entries and lines are copied, the twins follow");
        // ---- all or nothing: every refusal leaves the frame the game's
        fresh(3, kWriteAll);
        put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(entries), 4, 4});
        snap(&before);
        g_tw.failAlloc = true;
        wk(run() && same() && !g_broken && g_sums.refused[kRefGrow] == 1 && !g_sums.ours && !g_tw.liftCalls && g_tw.liftZero == 1 && order("B") && !g_lastOurs.load(),
           "farwrite: no memory from the engine for a longer list: nothing is written, no lift, the scene's hook is not told anything");
        fresh(3, kWriteAll);
        g_tw.liftGives = 0.f;
        wk(run() && !g_broken && g_sums.refused[kRefNoLift] == 1 && listNum() == 4 && lineNum() == 5 && engineSame(false) && order("LB"), "farwrite: the far height cannot be held: no entry is changed, none added");
        fresh(3, kWriteAll);
        g_tw.wanted = false;
        wk(run() && same() && g_sums.refused[kRefWater] == 1 && !g_tw.liftCalls && g_tw.liftZero == 1 && order("B"), "farwrite: the water takes no ray hits (WaterReflectionRayTraced 0, the haze fix off): the game's frame");
        fresh(2, kWriteAll);
        wk(run() && same() && g_sums.refused[kRefGate] == 1 && !g_tw.liftCalls && order("B"), "farwrite: the gate (another culling mode): the game's frame");
        fresh(3, kWriteAll);
        entries[3].mask = 0x01;
        snap(&before);
        wk(run() && same() && g_sums.refused[kRefNoLand] == 1 && !g_tw.liftCalls && g_tw.liftZero == 1, "farwrite: no far land in the scene (interior, main menu, far field off): nothing is written, trees alone would stand before sky");
        fresh(3, kWriteAll);
        entries[3].gpuPlaces = &outBox;
        snap(&before);
        wk(run() && same() && g_sums.refused[kRefLand] == 1 && g_sums.sum.landOdd == 1 && !g_tw.liftCalls, "farwrite: a land entry with a GPU buffer of places is never copied, and then nothing is written at all");
        fresh(3, kWriteAll);
        entries[3].localBounds = 1;
        snap(&before);
        wk(run() && same() && g_sums.refused[kRefLand] == 1, "farwrite: a land entry that scales by its bounds cannot have own matrices: the game's frame");
        fresh(3, kWriteAll);
        lines[3].entry = 2;
        snap(&before);
        wk(run() && same() && g_sums.refused[kRefLand] == 1 && g_sums.sum.landNoLines == 1, "farwrite: a land entry without a command line gets no twin: the game's frame");
        fresh(3, kWriteAll);
        users[1] = kObjs + 50;
        snap(&before);
        wk(run() && same() && g_sums.refused[kRefLand] == 1, "farwrite: a land piece without a place in the scene's list: the game's frame");
        fresh(3, kWriteAll);
        put(scene + L.sceneRt, L.rtList + sizeof(Arr), Arr{reinterpret_cast<const uint8_t*>(entries), 4, 4});
        snap(&before);
        wk(run() && same() && g_sums.refused[kRefDebug] == 1, "farwrite: the engine's debug list is in use (a debug view): the game's frame");
        // ---- single groups left out, the rest written
        fresh(3, kWriteAll);
        entries[0].gpuPlaces = &outBox;
        snap(&before);
        wk(run() && listNum() == 5 && lineNum() == 6 && g_sums.sum.gpuTree == 1 && g_sums.sum.wrTwins == 0 && g_sums.sum.wrInPlace == 1 && E(4).matrixNum == 2 && !E(4).gpuPlaces,
           "farwrite: a group with a GPU buffer of places is never a source; the others are written");
        fresh(3, kWriteAll);
        lines[0].entry = 2; lines[1].entry = 2;
        snap(&before);
        wk(run() && listNum() == 5 && g_sums.sum.noLines == 1 && g_sums.sum.wrGroups == 1 && g_sums.sum.planGroups == 1, "farwrite: a group without a command line gets no twin");
        fresh(3, kWriteAll);                    // the shadow bit comes from the group, it is never added
        entries[0].mask = 0x01; entries[1].mask = 0x01;
        snap(&before);
        wk(run() && E(4).mask == 0x20 && E(5).mask == 0x20 && E(1).mask == 0x20 && E(6).mask == 0x28, "farwrite: a group that casts no shadow in the game gets none from us: twin and in place 20h");
        fresh(3, kWriteAll);                    // a dead group with a second (decal) entry: a twin with its own bits, the pair untouched
        entries[2] = entries[1];
        entries[2].layer = 1;
        lines[4].entry = 2;
        snap(&before);
        wk(run() && listNum() == 8 && lineNum() == 11 && engineSame(false) && E(6).userData == 1 && E(6).mask == 0x28 && E(6).entries == 3 && inSlot(E(6).bits) && E(6).bits[0] == 5 && E(6).layer == 0 &&
               E(7).matrixNum == 2 && Ln(9).entry == 6 && Ln(10).entry == 7,
           "farwrite: a dead group whose bit memory a second entry shares: a far twin with its own bits, the engine's two entries untouched");
        // ---- test 2: without shade, one twin with 20h
        fresh(3, kWriteNoShade);
        wk(run() && listNum() == 6 && lineNum() == 8 && E(4).mask == 0x20 && E(4).entries == 5 && E(4).bits[0] == (4u | 2u | 16u) && E(1).mask == 0x20 && E(1).entries == 3 && E(5).matrixNum == 2 &&
               E(5).mask == 0x20 && g_sums.sum.wrFar == 5 && !g_sums.sum.wrBorder && !g_tw.allocs,
           "farwrite: test 2: far and border pieces in one twin with 20h, the group in place and the land twin 20h too");
        // ---- test 3: the small-angle pieces inside the ring join the border twin
        fresh(3, kWriteInside);
        balls0[3] = ball(20000, 500);
        snap(&before);
        wk(run() && listNum() == 7 && E(5).mask == 0x20 && E(5).bits[0] == (2u | 8u | 16u) && E(4).bits[0] == 4 && g_sums.sum.insideTaken == 1 && g_sums.sum.wrBorder == 3,
           "farwrite: test 3: a piece inside the ring without the engine's bit joins the border twin (20h, no shade)");
        fresh(3, kWriteAll);
        balls0[3] = ball(20000, 500);
        snap(&before);
        wk(run() && E(5).bits[0] == (2u | 16u) && g_sums.sum.inside == 1 && !g_sums.sum.insideTaken, "farwrite: ... and is in no set without test 3");
        // ---- while writing, a group wholly inside the ring is not walked at all; the count alone walks it
        fresh(3, kWriteAll);
        bounds[0].b = ball(10000, 5000);        // group 0 "lies" within 150 m: its border trees are not found (made up: the bounds lie)
        snap(&before);
        wk(run() && g_sums.sum.allNear == 1 && listNum() == 5 && g_sums.sum.wrInPlace == 1 && !g_sums.sum.wrTwins && g_sums.sum.walked == 3, "farwrite: a group wholly inside the ring by its bounds is the engine's alone, unwalked");
        fresh(3, kWriteOff);
        bounds[0].b = ball(10000, 5000);
        snap(&before);
        wk(run() && !g_sums.sum.allNear && g_sums.sum.walked == 8 && g_sums.sum.border == 2 && same(), "farwrite: ... the count alone still walks it");
        fresh(3, kWriteAll);
        g_mode = 0;
        wk(run() && !g_sums.sum.allNear && listNum() == 7 && E(4).bits[0] == 4 && E(5).bits[0] == 18 && E(6).matrixNum == 2, "farwrite: count off: the same frame as with the count on");
        g_mode = 1;
        // ---- test 4: pieces named one by one
        fresh(3, kWriteCompact);
        wk(run() && !g_broken && g_lastOurs.load() && listNum() == 7 && lineNum() == 10 && !memcmp(&before.entries[0], entries, sizeof(Entry)) && bits0[0] == before.bits0 && bits1[0] == before.bits1,
           "farwrite: test 4: as many entries and lines as test 0; the engine's bit memory is not written at all");
        {
            const Entry ip = E(1), tf = E(4), tb = E(5), tl = E(6);
            wk(ip.basePlace == -1 && ip.placeNum == 2 && ip.entries == 2 && !ip.bits && !ip.bitWords && inSlot(ip.places) && ip.places[0] == 200 && ip.places[1] == 202 && ip.mask == 0x28 && ip.userData == 1 &&
                   ip.shape == before.entries[1].shape,
               "farwrite: test 4: the group in place names its two far pieces by their places in the scene's list, first place -1, no bit list");
            wk(tf.basePlace == -1 && tf.placeNum == 1 && tf.entries == 1 && !tf.bits && inSlot(tf.places) && tf.places[0] == 102 && tf.mask == 0x28 && tf.userData == 0 && !tf.matrixNum && !tf.gpuPlaces,
               "farwrite: test 4: the far twin names its one far piece");
            wk(tb.basePlace == -1 && tb.placeNum == 2 && tb.entries == 2 && !tb.bits && inSlot(tb.places) && tb.places != tf.places && tb.places[0] == 101 && tb.places[1] == 104 && tb.mask == 0x20,
               "farwrite: test 4: the border twin names its two border pieces, no shadow bit");
            wk(tl.matrixNum == 2 && tl.mask == 0x28 && Ln(5).entry == 4 && Ln(6).entry == 5 && Ln(9).entry == 6 && g_sums.sum.wrFar == 3 && g_sums.sum.wrBorder == 2, "farwrite: test 4: land twins and command lines as in test 0");
            const uint32_t* const was = tf.places;
            frame();
            wk(run() && listNum() == 7 && E(4).places == was && E(4).places[0] == 102 && E(1).places[1] == 202 && E(5).places[1] == 104, "farwrite: test 4: the next frame writes the same, into the same memory");
            g_sums = Sums{};
            g_tw.orderN = 0; memset(g_tw.order, 0, sizeof g_tw.order);
            wk(run() && listNum() == 7 && g_sums.refused[kRefTwice] == 1 && order("DBd"), "farwrite: test 4: asked twice for the same list: nothing is added again");
        }
        fresh(3, kWriteCompact);
        g_farDone = &FarSceneDone;
        g_tw.inner = true;
        wk(run() && !g_tw.innerAsked && listNum() == 7 && E(1).entries == 2 && E(4).entries == 1 && E(5).entries == 2 && E(6).entries == 2 && E(0).entries == 5 && E(3).mask == 0x20,
           "farwrite: test 4 with RtDeadInstanceTrim and the copies' shade: entries without a bit list are not cut, nothing is shaded twice");
        g_farDone = &TwFarDone;
        // ---- test 1 (step 3): only the trees; land and lift from a test script's copies, their shade first
        fresh(3, kWriteTrees);
        g_tw.shadeGives = kLiftCm; g_tw.shadeMarks = true;
        wk(run() && order("SDBd") && g_tw.shadeCalls == 1 && g_tw.shadeNum == 4 && g_tw.shadeListNum == 4 && g_tw.shadeEntries == entries && !g_tw.liftCalls && !g_tw.liftZero,
           "farwrite: test 1: the copies' lift and shade run on the engine's own entries before any twin exists");
        wk(listNum() == 6 && lineNum() == 9 && E(3).mask == 0x28 && E(4).mask == 0x28 && E(5).mask == 0x20 && E(1).mask == 0x28 && !E(4).matrixNum && !E(5).matrixNum && !g_sums.sum.wrLand,
           "farwrite: test 1: the trees' twins only; the shade pass never touched our border twin (20h); no land twin");
        fresh(3, kWriteTrees);
        wk(run() && order("SB") && g_sums.refused[kRefNoLift] == 1 && listNum() == 4 && lineNum() == 5 && engineSame(false) && !g_tw.liftZero, "farwrite: test 1 without the copies: no lift, nothing written, the far height left alone");
        // ---- with RtDeadInstanceTrim 1 and the copies' shade 1 inside the engine's function (the real scene's hook)
        fresh(3, kWriteAll);
        g_farDone = &FarSceneDone;
        g_tw.inner = true;
        wk(run() && !g_tw.innerAsked && listNum() == 7 && E(0).entries == 5 && E(1).entries == 3 && E(1).mask == 0x28 && E(3).mask == 0x20 && E(4).entries == 3 && E(4).mask == 0x28 && E(5).entries == 5 &&
               E(5).mask == 0x20 && E(6).entries == 2 && E(6).mask == 0x28 && E(1).bits[0] == 5 && bits1[0] == before.bits1,
           "farwrite: RtDeadInstanceTrim cuts nothing we made live, and the scene's hook neither asks for the lift again nor shades our 20h twins or the game's lifted land");
        fresh(3, kWriteTrees);
        g_farDone = &FarSceneDone;
        g_tw.inner = true; g_tw.shadeGives = kLiftCm; g_tw.shadeMarks = true;
        wk(run() && !g_tw.innerAsked && E(5).mask == 0x20 && E(5).entries == 5 && E(4).entries == 3 && E(3).mask == 0x28, "farwrite: test 1 with the copies' shade on: the border twin stays 20h through the engine's function");
        fresh(3, kWriteAll);
        g_farDone = &FarSceneDone;
        g_tw.inner = true; g_tw.wanted = false;
        wk(run() && g_tw.innerAsked && listNum() == 4, "farwrite: a scene that is not ours: the scene's hook decides the far height itself, as before");
        g_farDone = &TwFarDone;
        // ---- a write that faults: off, the engine's function runs, the lift goes back
        {
            Entry* const ro = static_cast<Entry*>(VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
            wk(ro != nullptr, "farwrite: no memory for the test");
            if (ro) {
                fresh(3, kWriteAll);
                memcpy(ro, entries, 4 * sizeof(Entry));
                put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(ro), 4, 8});
                DWORD was = 0;
                VirtualProtect(ro, 0x10000, PAGE_READONLY, &was);
                const int builds = g_testBuilds;
                wk(run() && g_broken && g_testBuilds == builds + 1 && order("LB") && g_tw.liftZero == 1 && !g_lastOurs.load() && Rd<Arr>(listAt, 0).num == 4,
                   "farwrite: a list that cannot be written: off until the next start, the engine's function runs, the far height goes back");
                wk(run() && g_testBuilds == builds + 2 && g_tw.liftCalls == 1, "farwrite: once off, nothing is tried again");
                VirtualFree(ro, 0, MEM_RELEASE);
            }
        }
        {                                       // a write cut short in the middle: what was changed is undone, no twin is seen
            uint8_t* const two = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x2000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
            wk(two != nullptr, "farwrite: no memory for the test");
            if (two) {
                fresh(3, kWriteAll);
                Entry* const at = reinterpret_cast<Entry*>(two + 0x1000 - 6 * sizeof(Entry));  // room for the first group's two twins; the land's twin falls on a page that cannot be written
                memcpy(at, entries, 4 * sizeof(Entry));
                put(scene + L.sceneRt, L.rtList, Arr{reinterpret_cast<const uint8_t*>(at), 4, 8});
                DWORD was = 0;
                VirtualProtect(two + 0x1000, 0x1000, PAGE_READONLY, &was);
                wk(run() && g_broken && listNum() == 4 && lineNum() == 5 && E(1).mask == 0 && E(0).mask == 0x09 && E(3).mask == 0x20 && bits1[0] == before.bits1 && !g_lastOurs.load(),
                   "farwrite: a write that faults in the middle: off, the dead group already changed stays out of the frame (it had no live piece), no twin is in the list");
                VirtualFree(two, 0, MEM_RELEASE);
            }
        }
        {                                       // one of the two lists of twins gets no memory: the next scene must not trust the other's size
            fresh(3, kWriteAll);
            if (g_work.twinA) HeapFree(GetProcessHeap(), 0, g_work.twinA);
            if (g_work.twinB) HeapFree(GetProcessHeap(), 0, g_work.twinB);
            g_work.twinA = static_cast<int32_t*>(HeapAlloc(GetProcessHeap(), 0, 8)); g_work.twinB = static_cast<int32_t*>(HeapAlloc(GetProcessHeap(), 0, 8));
            g_work.twinCapA = g_work.twinCapB = 2;
            g_testFailFit = 1;
            wk(run() && same() && !g_broken && g_sums.refused[kRefMemory] == 1 && g_work.twinCapA == 2 && g_work.twinCapB >= 5 && !g_testFailFit, "farwrite: no memory for a list of twins: the game's frame");
            wk(run() && g_work.twinCapA >= 5 && g_sums.ours == 1 && listNum() == 7, "farwrite: ... and the next scene grows it before it is used");
            g_testFailFit = 0;
        }
        {                                       // far-marked groups that our lift would raise without a twin
            fresh(3, kWriteAll);
            entries[2].mask = kFarMask;
            snap(&before);
            wk(run() && same() && g_sums.refused[kRefCopies] == 1 && !g_tw.liftCalls, "farwrite: a far-marked group with places from the scene's list (a test script's copies) stands: the game's frame, with a reason of its own");
            fresh(3, kWriteTrees);
            entries[2].mask = kFarMask;
            g_tw.shadeGives = kLiftCm;
            wk(run() && !g_sums.refused[kRefCopies] && g_sums.ours == 1, "farwrite: ... test 1 wants just those copies");
            fresh(3, kWriteAll);
            entries[2].mask = 0x21;
            snap(&before);
            wk(run() && same() && g_sums.refused[kRefLandMask] == 1, "farwrite: a far group with other mask bits is not known: the game's frame");
        }
        {                                       // test 5: by size against distance, out to 2 km
            fresh(3, kWriteAngle);
            balls0[3] = ball(120000, 500);
            snap(&before);
            wk(run() && g_sums.ours == 1 && E(4).entries == 4 && E(4).bits[0] == 12 && g_limitM.load() == 2000, "farwrite: test 5: a big tree at 1.2 km joins the far twin, and the second hook asks that far");
            fresh(3, kWriteAll);
            wk(run() && E(4).bits[0] == 4 && g_limitM.load() == 1000, "farwrite: ... not without test 5");
        }
        {                                       // more than the limits: off
            static uint32_t manyUsers[kMaxLandPieces + 1];
            for (uint32_t& u : manyUsers) u = 3;
            fresh(3, kWriteAll);
            entries[3].userList = manyUsers; entries[3].userNum = static_cast<int32_t>(kMaxLandPieces + 1); entries[3].entries = static_cast<uint32_t>(kMaxLandPieces + 1);
            snap(&before);
            wk(run() && g_broken && same() && !g_tw.liftCalls, "farwrite: more far land than the limits: off until the next start, nothing written");
        }
        // ---- nothing changed since the last scene: no group is looked up again, and the frame is the same to the byte as by a new look
        {
            struct Shot { int32_t n, lines; Entry e[8]; Line l[14]; uint32_t bits[8], in; };
            static Shot first, now, anew;
            const auto shot = [&](Shot* o) {
                memset(o, 0, sizeof *o);
                o->n = listNum(); o->lines = lineNum(); o->in = bits1[0];
                for (int i = 0; i < o->n && i < 8; ++i) {
                    o->e[i] = E(i);
                    if (o->e[i].bits) o->bits[i] = o->e[i].bits[0];
                    if (inSlot(o->e[i].bits)) o->e[i].bits = nullptr;  // which room of ours it is does not matter, what stands in it does
                }
                for (int i = 0; i < o->lines && i < 14; ++i) o->l[i] = Ln(i);
            };
            const auto moveTo = [&](double x) { CullIn cull = Rd<CullIn>(view, L.viewCull); cull.origin[0] = x; put(view, L.viewCull, cull); };
            fresh(3, kWriteAll);
            wk(run() && g_sums.sum.looked == 2 && !g_sums.sum.same && g_sums.sum.walked == 8, "farwrite: the first scene looks every group up");
            shot(&first);
            uint64_t looked = 0;
            for (int i = 0; i < static_cast<int>(kLookAgain); ++i) {
                frame();
                wk(run() && g_sums.ours == 1 && g_sums.sum.looked + g_sums.sum.same == 2 && g_sums.sum.farTrees == 3 && g_sums.sum.border == 2 && g_sums.sum.planGroups == 2, "farwrite: ... the next ones take what was decided, the numbers stay");
                shot(&now);
                wk(!memcmp(&now, &first, sizeof now), "farwrite: ... and write the same frame to the byte");
                looked += g_sums.sum.looked;
            }
            wk(looked == 2, "farwrite: every group is looked up again once in 128 scenes, whatever happens");
            frame();
            bits0[0] = before.bits0 & ~2u;      // the engine drops the tree at the ring's edge
            wk(run() && g_sums.sum.looked == 1 && g_sums.sum.same == 1 && E(4).bits[0] == (4u | 2u) && E(5).bits[0] == 16u, "farwrite: another bit from the engine: that group is decided anew at once");
            frame();
            wk(run() && g_sums.sum.looked == 1 && (shot(&now), !memcmp(&now, &first, sizeof now)), "farwrite: ... and back");
            moveTo(390.);
            frame();
            wk(run() && !g_sums.sum.looked && g_sums.sum.same == 2 && (shot(&now), !memcmp(&now, &first, sizeof now)), "farwrite: the camera moves less than the nearest piece leaves room for (4 m): nothing is looked up");
            moveTo(410.);
            frame();
            wk(run() && g_sums.sum.looked == 1 && g_sums.sum.same == 1 && E(5).bits[0] == 16u, "farwrite: ... and past it that group is decided anew: the tree is wholly inside the ring now");
            // Along a line of 201 places with one jump in it: once with everything kept from the first place to the last, once with everything
            // forgotten before each place, and the frames compared to the byte. So an answer is as old as the way allows.
            static Shot kept[201];
            const auto placeAt = [](int i) { return i <= 100 ? i * 43. : (200 - i) * 43. - 2000.; };
            uint64_t same2 = 0, noticed = 0;
            moveTo(0.);
            ForgetMemo(&g_work);
            frame();
            run();
            for (int i = 0; i <= 200; ++i) {
                moveTo(placeAt(i));
                frame();
                run();
                same2 += g_sums.sum.same;
                uint64_t turns = 0;             // looked up because its turn has come, not because a line was reached
                for (int k = 0; k < 2; ++k) turns += (before.entries[k].userData + g_work.sceneNo) % kLookAgain == 0;
                noticed += g_sums.sum.looked > turns;
                if (i == 10) wk(g_sums.sum.looked > turns, "farwrite: 4.3 m in ten steps: the piece 4 m from its line is noticed by the way since it was looked at, not by its turn");
                shot(&kept[i]);
            }
            wk(same2 > 300 && noticed > 2, "farwrite: ... most groups were not looked up on the way, and more than one line was noticed outside the regular turn");
            for (int i = 0; i <= 200; ++i) {
                moveTo(placeAt(i));
                ForgetMemo(&g_work);
                frame();
                run();
                shot(&anew);
                wk(g_sums.ours == 1 && g_sums.sum.looked == 2 && !memcmp(&kept[i], &anew, sizeof anew), "farwrite: at every place the frame is the one a new look at everything gives");
            }
            {                                   // can that comparison fail? The same way with the way already gone forgotten after each step
                int wrong = 0;
                moveTo(0.);
                ForgetMemo(&g_work);
                frame();
                run();
                for (int i = 0; i <= 200; ++i) {
                    moveTo(placeAt(i));
                    frame();
                    run();
                    for (uint32_t k = 0; k < g_work.keepN; ++k) g_work.keeps[k].v[0] = static_cast<float>(placeAt(i));
                    shot(&now);
                    wrong += memcmp(&now, &kept[i], sizeof now) != 0;
                }
                wk(wrong > 0, "farwrite: ... and it would show a kept answer that forgets how far the camera has come");
                ForgetMemo(&g_work);
            }
            {                                   // the engine made the object anew: another address at the same number, everything else the same
                moveTo(0.);
                frame();
                run();
                frame();
                run();
                Keep* const kp = g_work.keepAt[before.entries[0].userData] ? &g_work.keeps[g_work.keepAt[before.entries[0].userData] - 1] : nullptr;
                wk(kp && kp->info == info[0], "farwrite: a group is remembered with its object");
                while ((before.entries[0].userData + g_work.sceneNo + 1) % kLookAgain == 0 || (before.entries[1].userData + g_work.sceneNo + 1) % kLookAgain == 0) { frame(); run(); }
                if (kp) kp->info = &outBox;
                frame();
                wk(run() && g_sums.sum.looked == 1 && g_sums.sum.same == 1 && kp && kp->info == info[0], "farwrite: ... and another object at the same number is looked up at once");
            }
            moveTo(0.);
            frame();
            run();
            {                                   // the shape was streamed anew: a changed entry of the same object
                put(info[0], L.infoCached, static_cast<const void*>(&info[2]));
                frame();
                Entry* const e = const_cast<Entry*>(reinterpret_cast<const Entry*>(Rd<Arr>(listAt, 0).data));
                e[0].shape = &info[2];
                wk(run() && g_sums.sum.looked == 1 && E(4).shape == &info[2] && E(4).bits[0] == 4, "farwrite: a new shape: looked up, and the twins carry it");
            }
            fresh(3, kWriteAll);                // the sweep over the objects the engine did not take
            for (int i = 0; i < 6; ++i) { wk(!g_work.done.sweeps, "farwrite: (the first sweep is under way)"); frame(); run(); }
            wk(g_work.done.sweeps == 1 && !g_work.arriving && g_work.tail == kTail - 1, "farwrite: the first scenes of ours are an arrival; it ends with the sweep that began in the first one");
            for (int i = 0; i < 114; ++i) { frame(); run(); }
            wk(g_work.done.sweeps == 1 && !g_work.tail, "farwrite: camera, scene and rule unchanged: one sweep in 2 s");
            for (int i = 0; i < 20; ++i) { frame(); run(); }
            wk(g_work.done.sweeps == 2, "farwrite: ... then the next");
            moveTo(1100.);
            for (int i = 0; i < 50; ++i) { frame(); run(); }
            wk(g_work.done.sweeps == 3 && !g_work.arriving, "farwrite: the camera moved more than 10 m: three quarters of a second; no arrival");
        }
        const auto engineTakes5 = [&](uint32_t n, const uint32_t* bitList, const Ball* its = nullptr) {  // the engine answers our bit: the group's cached entry enters the list
            Entry c5 = Rd<Entry>(info[5], L.infoCached);
            c5.entries = n;
            put(info[5], L.infoCached, c5);
            put(info[5], L.infoBalls, Arr{reinterpret_cast<const uint8_t*>(its ? its : balls5), static_cast<int32_t>(n), static_cast<int32_t>(n)});
            Entry* const e = const_cast<Entry*>(reinterpret_cast<const Entry*>(Rd<Arr>(listAt, 0).data));
            e[4] = c5;
            e[4].bits = bitList; e[4].bitWords = bitList ? 1 : 0;
            Wr(listAt, offsetof(Arr, num), int32_t{5});
            Line* const ln = const_cast<Line*>(reinterpret_cast<const Line*>(Rd<Arr>(cmdsAt, 0).data));
            ln[5] = Line{&lines[0], 4, 0, {}};
            Wr(cmdsAt, offsetof(Arr, num), int32_t{6});
        };
        // ---- the order of events of a long test in the game, by the keys as the monitor thread sets them: only the count on at the start, WaterFarTrees
        // switched on in the running game, to and fro, the water's rays off and on, wrong culling numbers, a long frame, a house, a load
        {
            fresh(3, kWriteOff);
            g_installed = true;
            g_writeInstalled = FarListAtStart(1, 0, 0, 0).write;
            g_seenMode = g_seenWrite = g_seenDump = g_ticks = 0;
            g_seenRef = -2; g_seenSettled = -1;
            g_mode = 0;
            const auto keys = [&](int trees) { g_sums = Sums{}; SetFarList(1, 0, trees, 0); g_sums = Sums{}; };
            bool land = true;
            const auto one = [&] {              // one frame: the gather task, the engine's answer, the scene init task
                frame();
                GatherHook(scene, view, &outBox);
                if (g_asked.n) engineTakes5(3, bits5);
                if (!land) const_cast<Entry*>(reinterpret_cast<const Entry*>(Rd<Arr>(listAt, 0).data))[3].mask = 0x01;
                return run();
            };
            const auto ours = [&](const char* what) { wk(one() && !g_broken && g_sums.ours == 1 && g_lastRef.load() == kOurs && g_sums.sum.wrGroups >= 2 && g_sums.sum.wrLand == 1, what); };
            const auto notOurs = [&](uint8_t why, const char* what) { wk(one() && !g_broken && !g_sums.ours && g_lastRef.load() == why && !g_sums.sum.wrGroups && listNum() <= 5 && E(1).mask == 0x09, what); };
            const auto culling = [&](auto change) { CullIn cull = Rd<CullIn>(view, L.viewCull); const CullIn was = cull; change(&cull); put(view, L.viewCull, cull); return was; };
            keys(0);
            for (int i = 0; i < 20; ++i) wk(one() && g_sums.scenes == 1 && !g_sums.writeScenes && listNum() == 4, "farlist, in play: the count alone on at the start: counted, nothing written");
            keys(1);
            wk(g_write.load() == kWriteAll, "farlist, in play: WaterFarTrees switched on in the running game acts, also when only the count was on at the start");
            for (int i = 0; i < 110; ++i) ours("farlist, in play: ... and every scene from the next one on is ours");
            wk(g_settled.load() >= kSettled && g_asked.n == 1, "farlist, in play: ... the group the engine leaves out is asked for, and the pieces settle");
            for (int i = 0; i < 10; ++i) {
                keys(0);
                for (int k = 0; k <= i % 3; ++k) wk(one() && !g_sums.writeScenes && listNum() == 4 && E(1).mask == 0x09, "farlist, in play: 0 and 1 in quick turn: at 0 the frame is the game's");
                keys(1);
                for (int k = 0; k <= i % 2; ++k) ours("farlist, in play: ... at 1 ours at once");
            }
            g_tw.wanted = false;                // WaterReflectionRayTraced 0
            for (int i = 0; i < 5; ++i) notOurs(kRefWater, "farlist, in play: the water takes no ray hits: the game's frame");
            wk(!g_sums.scanned && g_sums.sum.groups, "farlist, in play: ... counted all the same, as long as the count is on");
            g_mode = 0;
            for (int i = 0; i < 5; ++i) notOurs(kRefWater, "farlist, in play: ... also with the count off");
            wk(g_sums.scanned == 1 && !g_sums.sum.groups, "farlist, in play: ... then without any work");
            g_mode = 1;
            keys(0); one(); keys(1);
            notOurs(kRefWater, "farlist, in play: ... also after the key went to and fro meanwhile");
            g_tw.wanted = true;
            for (int i = 0; i < 100; ++i) ours("farlist, in play: the water's rays on again: ours at once");
            wk(g_settled.load() >= kSettled, "farlist, in play: ... and settled again");
            for (int i = 0; i < 3; ++i) {
                const CullIn was = culling([i](CullIn* in) { if (!i) in->mode = 2; else if (i == 1) in->useGroups = 1; else in->radius = 95000.f; });
                for (int k = 0; k < 5; ++k) notOurs(kRefGate, "farlist, in play: culling numbers we do not know: the game's frame");
                put(view, L.viewCull, was);
                ours("farlist, in play: ... and the right ones again: ours at once");
            }
            g_testNow += 3000000;
            ours("farlist, in play: after a frame of 3 s");
            land = false;                       // through a door: no far land
            for (int i = 0; i < 40; ++i) {
                notOurs(kRefNoLand, "farlist, in play: in a house: the game's frame");
                if (i) wk(g_sums.scanned == 1 && !g_sums.sum.groups && !g_sums.sum.looked && g_sums.noLand == 1 && !g_sums.timed, "farlist, in play: ... and from the second one on only the entries' masks are read");
            }
            keys(0); one(); keys(1);
            notOurs(kRefNoLand, "farlist, in play: ... also with the key switched there");
            land = true;
            for (int i = 0; i < 100; ++i) ours("farlist, in play: out of the house again: ours at once");
            wk(g_settled.load() >= kSettled, "farlist, in play: ... and settled");
            {                                   // a save is loaded: another scene, another ray tracing scene, the same numbers mean other groups
                static uint8_t scene2[sizeof scene];
                frame();
                memcpy(scene2, scene, sizeof scene2);
                void* closure2[2] = {view, scene2 + L.sceneRt};
                g_asked.view = nullptr; g_asked.n = 0; g_asked.pending = false;
                const bool ran = BuildHook(closure2[1], &outBox, closure2) == &outBox;
                wk(ran && !g_broken && g_lastOurs.load() && g_sums.ours == 1 && g_sums.sum.looked == 2 && !g_sums.sum.same && Rd<Arr>(scene2 + L.sceneRt, L.rtList).num == 7 && g_work.keepScene == closure2[1],
                   "farlist, in play: another scene (a load): ours from its first frame on, everything looked up anew");
                ours("farlist, in play: ... and back in the first one");
            }
            keys(0);
            g_installed = false;
            g_writeInstalled = true;
            g_seenMode = g_seenWrite = g_seenDump = g_ticks = 0;
            g_seenRef = -2; g_seenSettled = -1;
            g_mode = 1;
        }
        // ---- an arrival: 20,000 pieces at once. The limit is set in one go from a count, and that is told apart from plain play; a menu holds it still
        {
            constexpr uint32_t kCrowd = 20000;
            static Ball crowdBalls[kCrowd];
            static uint32_t crowdBits[kCrowd / 32 + 1];  // the engine keeps none of them alive
            for (uint32_t i = 0; i < kCrowd; ++i) crowdBalls[i] = ball(40000. + i * 2.5, 255. + (i % 100) * 10.);
            struct Seen { uint64_t arrive = 0, play = 0, step = 0, steps = 0, sets = 0, pieces = 0, notOurs = 0; } o;
            const auto moveTo = [&](double x) { CullIn cull = Rd<CullIn>(view, L.viewCull); cull.origin[0] = x; put(view, L.viewCull, cull); };
            const auto go = [&](int n, bool there = true) {
                for (int i = 0; i < n; ++i) {
                    frame();
                    put(view, L.viewSeen, uint32_t{0x3F});  // the engine takes the group by itself
                    if (there) {
                        engineTakes5(kCrowd, crowdBits, crowdBalls);
                        const_cast<Entry*>(reinterpret_cast<const Entry*>(Rd<Arr>(listAt, 0).data))[4].bitWords = kCrowd / 32 + 1;
                    }
                    run();
                    if (g_sums.arriveJump > o.arrive) o.arrive = g_sums.arriveJump;
                    if (g_sums.mostJump > o.play) o.play = g_sums.mostJump;
                    if (g_sums.stepJump > o.step) o.step = g_sums.stepJump;
                    o.steps += g_sums.ballSteps; o.sets += g_sums.ballSets; o.notOurs += g_sums.ours != 1;
                    o.pieces = g_sums.sum.farTrees + g_sums.sum.border;
                }
            };
            const auto wanted = [&](double x) {  // what the rule takes of all pieces now, one by one
                uint64_t n = 0;
                Rule now;
                now.v[0] = x; now.minBall = g_work.limit.ball;
                const auto count = [&](const Ball& b) { const double d2 = Dist2(b.o, now.v); n += b.r >= now.minBall && d2 <= now.limit * now.limit && Outside(now, d2, b.r); };
                for (const Ball& b : crowdBalls) count(b);
                for (const Ball& b : balls0) count(b);
                for (const Ball& b : balls1) count(b);
                return n;
            };
            fresh(3, kWriteAll);
            // build() gives every group the ball of 50 m at 300 m. Seen from 200 m on, group 1 (pieces at 500 and 600 m) would then lie wholly inside
            // the ring by its ball: not walked and not counted, two pieces fewer than the rule takes. The engine's balls hold their pieces; so do these.
            bounds[0].b = ball(65000, 56000); bounds[1].b = ball(55000, 6000); bounds[5].b = ball(65000, 30000);
            const auto holds = [&](int g, const Ball* b, uint32_t n) {
                for (uint32_t i = 0; i < n; ++i)
                    if (std::fabs(b[i].o[0] - bounds[g].b.o[0]) + b[i].r > bounds[g].b.r) return false;
                return true;
            };
            wk(holds(0, balls0, 5) && holds(1, balls1, 3) && holds(5, crowdBalls, kCrowd), "farwrite: (each made-up group's own ball holds its pieces)");
            go(1);
            wk(!o.notOurs && o.pieces == kCrowd + 5 && g_work.arriving, "farwrite: 20,000 pieces come at once");
            go(40);
            wk(!o.notOurs && o.sets == 1 && !o.steps && g_work.limit.ball == 680 && o.pieces == 11400 && o.pieces == wanted(0.), "farwrite: an arrival: the smallest ball is set once, from the count of one sweep, and what is then taken is what was counted");
            wk(o.arrive == kCrowd + 5 - 11400 && !o.play && !o.step && !g_work.arriving, "farwrite: ... the pieces that go for it are told as an arrival's, not as a jump in play");
            g_testMenu = true;
            o = Seen{};
            moveTo(20000.);
            go(300);
            wk(!o.notOurs && !o.sets && !o.steps && g_work.limit.ball == 680 && !g_work.arriving && !o.play && o.arrive > 100, "farwrite: a menu's or the map's picture from another place: the limit stands still, and it is no jump in play");
            g_testMenu = false;
            moveTo(0.);
            go(40);
            wk(!o.sets && !o.steps && g_work.limit.ball == 680 && !g_work.arriving && !o.play && o.pieces == 11400, "farwrite: ... and back in play all is as it was");
            go(1, false);
            wk(o.play == 11400, "farwrite: a crowd that goes in plain play is named as such");
            go(40);                             // (the limit came back by one step of 20 cm meanwhile)
            wk(g_work.limit.ball == 660 && o.pieces == 11800, "farwrite: (it is there again)");
            o = Seen{};
            moveTo(20000.);                     // a journey within the same world, without a loading screen
            go(40);
            wk(o.sets == 1 && !o.steps && !g_work.arriving, "farwrite: the view jumps by 200 m: the limit is set in one go again, and the arrival ends");
            wk(!o.play && o.arrive > 100, "farwrite: ... its pieces are told as an arrival's, not as a jump in play");
            wk(g_work.limit.ball == 550 && o.pieces <= kTreeCap && o.pieces * 100 >= kTreeCap * static_cast<uint64_t>(kLimitHold), "farwrite: ... from a count at the new place: 5.5 m, into the band where the limit stays");
            static char taken[120];
            snprintf(taken, sizeof taken, "farwrite: ... and what is taken is what the rule takes there (%llu, by the rule %llu)", o.pieces, wanted(20000.));
            wk(o.pieces == wanted(20000.), taken);
            g_testLoading = 1;                  // a loading screen, and another place behind it
            const uint32_t landed = g_landed.serial.load();
            go(10);
            moveTo(0.);
            go(10);
            wk(g_work.arriving && !o.steps && !o.play && !g_work.landedAt, "farwrite: behind the loading screen everything is an arrival's");
            g_testLoading = 0;
            go(1);
            wk(g_work.arriving && g_work.sweep.began == g_work.sceneNo && g_work.landedAt, "farwrite: the loading screen goes: a sweep of its own begins at once");
            go(330);
            wk(!g_work.arriving && o.sets == 2 && !o.steps && !o.play && !o.notOurs && g_work.limit.ball == 680, "farwrite: ... it sets the limit once, and nothing is a jump in play");
            wk(g_landed.serial.load() == landed + 1 && !g_work.landedAt && g_landed.ball.load() == 680 && g_landed.pieces.load() == 11400, "farwrite: ... and five seconds later the log gets the limit and the pieces");
            wk(g_landed.lastMs.load() > 0 && g_landed.lastMs.load() < 1000, "farwrite: ... and the time of the last change");
            // small steps are for plain play: the crowd grows a little under the camera's way
            o = Seen{};
            g_work.limit.ball = 620;            // 12,600 pieces
            go(200);
            wk(o.steps > 0 && !o.sets && o.pieces <= kTreeCap, "farwrite: a little over the cap in plain play: small steps bring it under");
            wk(o.step > 0 && o.step <= 800 && o.play >= o.step && !o.arrive, "farwrite: ... and the largest one is named, as play's");
            o = Seen{};
            g_write = kWriteNoShade;
            go(20);
            wk(!o.play && !o.steps && !o.notOurs && g_work.tail && !g_work.arriving, "farwrite: another test value in play: an arrival too, its jump is not play's");
        }
        // ---- a menu whose first picture comes before the game says that a menu is open: the picture's place looks like a jump of the view, and an
        // arrival begins. The sweep under way when the menu closes (at any of its slices: 8 cases) has counted the crowd at the picture's place,
        // where another limit would be right: it must not set it. The crowd is the FIRST object here, so that its slice is one of the menu's
        {
            constexpr uint32_t kCrowd = 20000;
            static Ball crowdBalls[kCrowd];
            static uint32_t crowdBits[kCrowd / 32 + 1];
            for (uint32_t i = 0; i < kCrowd; ++i) crowdBalls[i] = ball(40000. + i * 2.5, 255. + (i % 100) * 10.);
            uint64_t sets = 0, small = 0, pieces = 0, notOurs = 0, play = 0;
            const auto go = [&](double x, int n) {
                CullIn cull = Rd<CullIn>(view, L.viewCull);
                cull.origin[0] = x;
                put(view, L.viewCull, cull);
                for (int i = 0; i < n; ++i) {
                    frame();
                    run();
                    sets += g_sums.ballSets; small += g_sums.ballSteps; notOurs += g_sums.ours != 1;
                    pieces = g_sums.sum.farTrees + g_sums.sum.border;
                    if (g_sums.mostJump > play) play = g_sums.mostJump;
                }
            };
            fresh(3, kWriteAll);
            Entry c0 = Rd<Entry>(info[0], L.infoCached);
            c0.entries = kCrowd;
            put(info[0], L.infoCached, c0);
            put(info[0], L.infoBalls, Arr{reinterpret_cast<const uint8_t*>(crowdBalls), static_cast<int32_t>(kCrowd), static_cast<int32_t>(kCrowd)});
            entries[0].entries = kCrowd; entries[0].bits = crowdBits; entries[0].bitWords = kCrowd / 32 + 1;
            bounds[0].b = ball(65000, 56000); bounds[1].b = ball(55000, 6000);
            snap(&before);                      // frame() puts these entries into every scene
            go(0., 120);
            wk(!notOurs && sets == 1 && !small && g_work.limit.ball == 680 && pieces == 11400 && !g_work.arriving && !g_work.tail, "farwrite: (the crowd as the first object: the same limit)");
            sets = play = 0;
            bool open = true;
            int mixed = 0;
            for (int late = 0; late < 8; ++late) {
                go(22000., 1);                  // the menu's first picture, the flag still off
                open = open && g_work.arriving;
                g_testMenu = true;
                for (int i = 0; i < 46 + late; ++i) go(i < 40 && i % 2 ? 0. : 20000., 1);
                g_testMenu = false;
                mixed += g_work.sweep.at > 0;
                go(0., 100);
                open = open && !g_work.arriving;
            }
            wk(open && mixed >= 4, "farwrite: (a menu's picture before the menu's flag is an arrival, and most of these menus close in the middle of a sweep)");
            wk(!sets && !small && !notOurs && !play && g_work.limit.ball == 680 && pieces == 11400, "farwrite: ... no count of two places sets the limit");
        }
        // ---- an arrival with a crowd the second hook asked for: such groups follow a new smallest ball by shares. Until the last one has, their
        // sets of the old size count, and no small step may go on top of the limit that was set
        {
            constexpr uint32_t kCrowd = 20000;
            static Ball crowdBalls[kCrowd];
            static uint32_t crowdBits[kCrowd / 32 + 1];
            for (uint32_t i = 0; i < kCrowd; ++i) crowdBalls[i] = ball(40000. + i * 2.5, 255. + (i % 100) * 10.);
            const auto moveTo = [&](double x) { CullIn cull = Rd<CullIn>(view, L.viewCull); cull.origin[0] = x; put(view, L.viewCull, cull); };
            uint64_t sets = 0, small = 0, oldSets = 0, pieces = 0, notOurs = 0;
            const auto scene1 = [&](uint32_t period) {  // period: how long the asked group waits for its turn
                frame();
                GatherHook(scene, view, &outBox);
                if (g_asked.n) {
                    engineTakes5(kCrowd, crowdBits, crowdBalls);
                    const_cast<Entry*>(reinterpret_cast<const Entry*>(Rd<Arr>(listAt, 0).data))[4].bitWords = kCrowd / 32 + 1;
                }
                g_work.period = period;
                run();
                sets += g_sums.ballSets; small += g_sums.ballSteps; oldSets += g_sums.sum.keptOld != 0; notOurs += g_sums.ours != 1;
                pieces = g_sums.sum.farTrees + g_sums.sum.border;
            };
            fresh(3, kWriteAll);
            {                                   // the group as the engine holds it, before it is asked for
                Entry c5 = Rd<Entry>(info[5], L.infoCached);
                c5.entries = kCrowd;
                put(info[5], L.infoCached, c5);
                put(info[5], L.infoBalls, Arr{reinterpret_cast<const uint8_t*>(crowdBalls), static_cast<int32_t>(kCrowd), static_cast<int32_t>(kCrowd)});
                bounds[0].b = ball(65000, 56000); bounds[1].b = ball(55000, 6000); bounds[5].b = ball(65000, 30000);
            }
            for (int i = 0; i < 150; ++i) scene1(1);
            wk(!notOurs && g_asked.n == 1 && sets == 1 && !small && g_work.limit.ball == 680 && pieces == 11400 && !g_work.tail, "farwrite: a crowd that was asked for: the limit is set from the count before the group is even in the list");
            // (its turn has just been when the view jumps, so that it keeps its old sets for the 60 scenes looked at)
            for (int i = 0; i < 64 && (5 + g_work.sceneNo) % 64 != 0; ++i) scene1(1);
            g_work.limit.ball = 250; g_work.limit.rest = 0;
            scene1(1);
            wk(pieces == kCrowd + 5 && !small, "farwrite: (it holds the sets of a much smaller ball: 20,000 pieces)");
            sets = small = oldSets = 0;
            moveTo(6000.);
            bool atOnce = false;
            int ball1 = 0;
            for (int i = 0; i < 55; ++i) {
                const uint64_t was = sets;
                scene1(64);
                if (was && !ball1) { ball1 = g_work.limit.ball; atOnce = g_work.sweep.began == g_work.sceneNo; }
            }
            wk(sets == 1 && atOnce && !g_work.arriving, "farwrite: the view jumps: the limit is set once, and the next sweep begins in the scene after it");
            wk(oldSets >= 40 && pieces > kTreeCap, "farwrite: (the group still holds its old sets, more than the cap)");
            wk(!small && g_work.limit.ball == ball1 && ball1 > 600, "farwrite: ... no small step goes on top of the limit while the asked group still follows");
            for (int i = 0; i < 40; ++i) scene1(1);
            wk(!small && g_work.limit.ball == ball1 && pieces <= kTreeCap && pieces * 100 >= kTreeCap * static_cast<uint64_t>(kLimitHold) && !notOurs, "farwrite: ... and when it has followed the count is in the band: nothing to step back");
        }
        // ---- test 6: kept groups are decided anew and compared, and a wrong one is found
        {
            uint64_t looked = 0, diff = 0;
            const auto proofs = [&](int n) { looked = diff = 0; for (int i = 0; i < n; ++i) { frame(); run(); looked += g_sums.sum.proofLooked; diff += g_sums.sum.proofDiff; } };
            fresh(3, kWriteAll);
            proofs(40);
            wk(!looked && !diff, "farwrite: (test 0 proves nothing)");
            fresh(3, kWriteProof);
            proofs(40);
            wk(looked >= 8 && !diff && g_sums.ours == 1 && listNum() == 7 && E(4).bits[0] == 4 && E(5).bits[0] == 18 && E(6).mask == 0x28, "farwrite: test 6: the frame of test 0, every kept group proved once in 8 scenes, no difference");
            const Keep* const k = KeepOf(&g_work, 0);
            wk(k && k->kind == kSets && g_work.slot, "farwrite: (the first group's kept sets)");
            if (k && g_work.slot) {
                g_work.slot->bits[k->off] ^= 8;
                proofs(8);
                wk(diff == 1, "farwrite: ... and one wrong bit in a kept set is found");
                g_work.slot->bits[k->off] ^= 8;
                const_cast<Keep*>(k)->lastBorder = 4;
                proofs(8);
                wk(diff == 1, "farwrite: ... and so is a twin that ends too early");
            }
            ForgetMemo(&g_work);
        }
        // ---- a long made-up way, every scene twice: with all that is kept, and by somebody who forgets everything
        if (const char* const way = FarListTestWay()) wk(false, way);
        // ---- the twins' memory: one slot per scene; another scene's fresh slot is never taken
        {
            static Work lw;
            lw = Work{};
            int a1 = 0, b1 = 0, c1 = 0, d1 = 0, e1 = 0;
            Slot* const sa = SlotFor(&lw, &a1);
            wk(sa && SlotFor(&lw, &b1) && SlotFor(&lw, &c1) && SlotFor(&lw, &d1) && SlotFor(&lw, &a1) == sa, "farwrite: each scene has its own memory for twins, the same from frame to frame");
            wk(!SlotFor(&lw, &e1), "farwrite: a fifth scene gets none while the four are fresh (their upload may still read it)");
            Slot* sb = nullptr;
            for (Slot& sl : lw.slots)
                if (sl.scene == &b1) sb = &sl;
            for (uint64_t i = 0; i < kSlotRest; ++i) SlotFor(&lw, &a1);
            wk(SlotFor(&lw, &e1) == sb && sb && sb->scene == &e1, "farwrite: ... and takes the one whose scene has not come for 64 scenes");
            Slot mem{};
            wk(FitBits(&mem, 10) && mem.bits && mem.bitCap >= 10 && FitMats(&mem, 3 * kMatrixSize) && mem.mats && !(reinterpret_cast<uintptr_t>(mem.mats) & 63), "farwrite: the slot's memory; matrices 64-byte aligned");
            if (mem.bits && mem.mats) {
                mem.bits[9] = 77; mem.mats[100] = 9;
                const size_t cap = mem.matCap;
                wk(FitBits(&mem, 100000) && mem.bits[9] == 77 && FitMats(&mem, cap + 1) && mem.mats[100] == 9 && !(reinterpret_cast<uintptr_t>(mem.mats) & 63), "farwrite: ... keeps what was decided when it grows");
            }
            if (mem.bits) HeapFree(GetProcessHeap(), 0, mem.bits);
            if (mem.matRaw) HeapFree(GetProcessHeap(), 0, mem.matRaw);
        }

        // ================= the second hook (step 2) =================
        static Ball away5[1];
        away5[0] = ball(150000, 600);
        fresh(3, kWriteAll);
        wk(run() && g_lastOurs.load(), "farwrite: a first scene of ours");
        for (int i = 0; i < 10; ++i) { frame(); run(); }  // the sweep: the group the engine did not take, and the two it took near the ring
        wk(g_work.candDone && g_work.candDoneN == 3 && g_work.candDone[0].prim == 0 && g_work.candDone[1].prim == 1 && g_work.candDone[2].prim == 5 && g_work.candDone[2].info == info[5],
           "farwrite: the sweep lists the groups the second hook may ask for: those not taken, and those taken near the ring (so that none drops out for a sweep's time)");
        frame();
        GatherHook(scene, view, &outBox);
        wk(g_tw.gathers == 1 && g_tw.mapAtGather == 0x3F && g_asked.n == 1 && g_asked.view == view && g_asked.now && g_asked.now[0] == 0x20 && g_tw.gatherArgs[0] == scene && g_tw.gatherArgs[2] == &outBox && !g_broken,
           "farwrite: the second hook sets the bit of the group the engine would not look at, before the engine's gather; groups the engine sees itself are not asked for");
        engineTakes5(3, bits5);
        wk(run() && listNum() == 8 && g_sums.sum.askedSeen == 1 && E(4).mask == 0x28 && E(4).entries == 1 && inSlot(E(4).bits) && E(4).bits[0] == 1 && bits5[0] == 0xFFFFFFF8u && g_sums.sum.wrInPlace == 2 && !g_sums.sum.wrNeutral && E(5).userData == 0 && E(7).matrixNum == 2,
           "farwrite: the asked group is changed in place: its far tree lives for the far rays only, the tree inside the ring and the small plant not");
        frame();                                // a group of one has no bit list: it would count as live
        GatherHook(scene, view, &outBox);
        engineTakes5(1, nullptr);
        wk(run() && E(4).mask == 0x28 && E(4).entries == 1 && !E(4).bits && g_sums.sum.wrInPlace == 2 && listNum() == 8, "farwrite: an asked group of one (no bit list) is treated as far, in place: it never joins the near scene");
        frame();
        put(view, L.viewSeen, uint32_t{0x3F});    // the engine sees it itself now: not asked, an ordinary live group of one
        GatherHook(scene, view, &outBox);
        engineTakes5(1, nullptr);
        wk(!g_asked.n && run() && E(4).mask == 0x09 && listNum() == 9 && E(7).userData == 5 && E(7).mask == 0x20 && E(7).entries == 1 && inSlot(E(7).bits) && E(7).bits[0] == 1,
           "farwrite: the same group taken by the engine itself is not ours to change: a border twin as for any live piece");
        frame();                                // asked, but nothing of it is wanted in this scene: it leaves the frame
        GatherHook(scene, view, &outBox);
        engineTakes5(1, nullptr, away5);
        wk(g_asked.n == 1 && run() && E(4).mask == 0 && g_sums.sum.wrNeutral == 1 && listNum() == 8, "farwrite: an asked group with nothing to show gets mask 0: the engine took it only for us");
        // the kept sets of an asked group: decided once, used again while the camera stands, decided anew when it moved
        {
            const auto askedFrame = [&] { frame(); GatherHook(scene, view, &outBox); engineTakes5(3, bits5); return run(); };
            const auto moveTo = [&](double x, double y = 0.) { CullIn cull = Rd<CullIn>(view, L.viewCull); cull.origin[0] = x; cull.origin[1] = y; put(view, L.viewCull, cull); };
            wk(askedFrame() && g_sums.sum.askWalked == 2 && !g_sums.sum.kept && E(4).mask == 0x28 && E(4).entries == 1 && E(4).bits[0] == 1, "farwrite: an asked group is decided when it is first seen");
            wk(askedFrame() && !g_sums.sum.askWalked && g_sums.sum.kept == 1 && !g_sums.sum.keptOld && !g_sums.sum.walked && g_sums.sum.same == 2 && !g_sums.sum.looked && E(4).mask == 0x28 && E(4).entries == 1 && E(4).bits[0] == 1 && g_sums.sum.wrInPlace == 2,
               "farwrite: ... and not again while nothing changed: its kept sets are written, and so are the engine's own groups' as they were decided");
            moveTo(40.);
            wk(askedFrame() && !g_sums.sum.askWalked && g_sums.sum.kept == 1, "farwrite: ... nor after 40 cm");
            moveTo(-9500.);                     // 95 m back: the tree inside the ring (200 m) now reaches out of it
            wk(askedFrame() && g_sums.sum.askWalked == 2 && !g_sums.sum.kept && E(4).entries == 2 && E(4).bits[0] == 3, "farwrite: the camera moved: decided anew, and the tree that left the ring joins the far set");
            g_work.period = 4;                  // many asked groups: every group in its turn only
            int anew = 0, stale = 0;
            for (int i = 0; i < 8; ++i) {
                moveTo(-9500., 400. * (i + 1));  // each step longer than the tree at the ring's edge leaves room for
                wk(askedFrame() && E(4).mask == 0x28 && E(4).entries == 2 && E(4).bits[0] == 3, "farwrite: a group that waits for its turn is written with the sets it had");
                anew += g_sums.sum.askWalked != 0;
                stale += g_sums.sum.keptOld != 0;
                g_work.period = 4;
            }
            wk(anew == 2 && stale == 6, "farwrite: while the camera moves each asked group is decided anew in its turn, a share per scene");
            g_work.period = 1;
            moveTo(0.);
            g_work.askWalked = 0;
            wk(askedFrame() && g_sums.sum.askWalked == 2 && E(4).entries == 1 && E(4).bits[0] == 1, "farwrite: back at the start: as at first");
            g_work.limit.ball = 900;            // 9 m: the 6 m tree no longer counts
            wk(askedFrame() && g_sums.sum.askWalked == 2 && E(4).mask == 0 && g_sums.sum.wrNeutral == 1, "farwrite: another rule (the safety limit stepped): decided anew");
            g_work.limit = Limit{};
            wk(askedFrame() && E(4).mask == 0x28 && E(4).entries == 1, "farwrite: ... and back");
            wk(askedFrame() && g_sums.sum.kept == 1 && !g_sums.sum.askWalked, "farwrite: (kept again)");
            balls5[0] = ball(70000, 100); balls5[2] = ball(80000, 600);  // another group at the same number, in the same memory
            bounds[5].b = ball(31000, 5000);
            wk(askedFrame() && !g_sums.sum.kept && g_sums.sum.askWalked == 2 && E(4).bits[0] == 4, "farwrite: another group at that number (its bounds tell): never the kept sets of the one before");
            wk(askedFrame() && g_sums.sum.kept == 1, "farwrite: (kept again, the new one)");
            g_work.keepScene = nullptr;         // as if another ray tracing scene had been here in between
            wk(askedFrame() && !g_sums.sum.kept && g_sums.sum.askWalked == 2 && E(4).bits[0] == 4, "farwrite: another ray tracing scene: nothing kept is used");
            balls5[0] = ball(70000, 600); balls5[2] = ball(80000, 100);
            bounds[5].b = ball(30000, 5000);
            wk(askedFrame() && E(4).bits[0] == 1 && g_sums.mostJump + g_sums.arriveJump == 0 && g_sums.ballMost == 250 && !g_sums.askShort, "farwrite: (as at first); no jump, no group left out");
            // asked, and the scene is not ours after all: the group leaves the frame, whatever the reason
            const auto left = [&](const char* what) { wk(Rd<Entry>(Rd<Arr>(listAt, 0).data, 4 * sizeof(Entry)).mask == 0 && !g_asked.pending && listNum() == 5 && E(1).mask == 0x09, what); };
            const auto asks = [&] { frame(); g_broken = nullptr; g_write = kWriteAll; g_mode = 1; g_lastOurs = true; GatherHook(scene, view, &outBox); engineTakes5(3, bits5); wk(g_asked.pending && g_asked.n == 1, "farwrite: (asked)"); };
            asks(); g_write = kWriteOff; g_mode = 0; run(); left("farwrite: asked, then the key and the count go off: the group leaves the game's frame");
            asks(); g_write = kWriteOff; run(); left("farwrite: ... the same with the count still on");
            asks(); g_broken = "made up"; run(); left("farwrite: ... and when the far list switched itself off in between");
            asks();
            AcquireSRWLockExclusive(&g_pass);
            BuildHook(sceneArg, &outBox, closure);
            ReleaseSRWLockExclusive(&g_pass);
            wk(g_sums.busy == 1, "farwrite: (another scene holds the pass)");
            left("farwrite: ... and when another scene holds the pass at that moment");
            asks();
            const_cast<Line*>(reinterpret_cast<const Line*>(Rd<Arr>(cmdsAt, 0).data))[2].entry = 77;
            run();
            const_cast<Line*>(reinterpret_cast<const Line*>(Rd<Arr>(cmdsAt, 0).data))[2].entry = 1;
            wk(g_broken.load() != nullptr, "farwrite: (a list that is not as known)");
            left("farwrite: ... and when the scene cannot be read as known");
            asks(); g_tw.wanted = false; run(); g_tw.wanted = true; left("farwrite: ... and when the water takes no ray hits");
            asks(); g_tw.wanted = false; g_mode = 0; run(); g_tw.wanted = true; g_mode = 1; left("farwrite: ... also with the count off, when nothing is read at all");
            g_broken = nullptr; g_write = kWriteAll; g_mode = 1;
            // the engine leaves an asked group out: said
            ForgetWay(&g_work);                 // (no arrival under way)
            g_work.hadLand = true;
            frame(); g_lastOurs = true; GatherHook(scene, view, &outBox);
            wk(g_settled.load() == 0, "farwrite: a scene that was not ours: not settled");
            wk(g_asked.n == 1 && run() && g_settled.load() == 1 && g_sums.askShort == 1 && g_sums.askShortMost == 1, "farwrite: an asked group that is not in the scene's list is counted");
            static Work kw;
            kw = Work{};
            wk(FitMemo(&kw, 3 * kMaxKeeps), "farwrite: no memory for the test");
            static Slot ks;
            ks = Slot{};
            kw.slot = &ks;
            uint32_t o1 = 99, o2 = 99, again = 99;
            Keep* const one = KeepFor(&kw, 7);
            const auto room = [&](Keep* k, uint32_t words, uint32_t* off) {  // its two sets and the engine's bits, filled with something of its own
                if (!k || !SetsFor(&kw, k, words, off)) return false;
                k->kind = kSets; k->n = words * 32;
                for (uint32_t i = 0; i < 3 * words; ++i) ks.bits[k->off + i] = k->prim * 1000 + i;
                return true;
            };
            const auto holds = [&](const Keep* k) {
                bool ok = k->off + 3 * ((k->n + 31) / 32) <= kw.setUsed;
                for (uint32_t i = 0; ok && i < 3 * ((k->n + 31) / 32); ++i) ok = ks.bits[k->off + i] == k->prim * 1000 + i;
                return ok;
            };
            wk(one && one->kind == kUnknown && !KeepOf(&kw, 7) && room(one, 3, &o1) && room(one, 3, &again) && !o1 && !again && kw.setUsed == 9 && KeepFor(&kw, 7) == one, "farwrite: a group keeps its place and its room: the two sets and the engine's bits");
            Keep* const two = KeepFor(&kw, 8);
            wk(two && two != one && !KeepOf(&kw, 8) && room(two, 2, &o2) && o2 == 9 && kw.setUsed == 15, "farwrite: ... the next group gets the room behind it, and is not known until it is decided");
            if (one && two && o2 == 9) {
                wk(KeepOf(&kw, 7) == one && KeepOf(&kw, 8) == two && !KeepOf(&kw, 9), "farwrite: ... then it is");
                Tidy(&kw);
                wk(kw.setUsed == 15, "farwrite: few sets: nothing is tidied up");
                for (const uint32_t words : {5u, 3u, 5u, 3u}) wk(room(one, words, &o1), "farwrite: (a group that changes its size gets another room)");
                kw.setsFull = 1;
                wk(kw.setUsed == 63 && holds(one) && holds(two), "farwrite: ... its old one belongs to nobody");
                Tidy(&kw);
                wk(kw.setUsed == 15 && one->off == 0 && two->off == 9 && holds(one) && holds(two) && kw.setsFull == kSetsFull && ks.bitCap >= 15, "farwrite: ... until they are thrown out: every set that is kept is the same behind it");
                kw.setsFull = 1;
                Tidy(&kw);
                wk(kw.setUsed == 15 && kw.setsFull == 30, "farwrite: ... and not while more than half is in use");
                ++kw.keepGen; kw.setUsed = 0;   // another scene
                wk(!KeepOf(&kw, 7) && KeepFor(&kw, 8) == two && two->kind == kUnknown && room(two, 2, &o2) && !o2 && kw.setUsed == 6, "farwrite: another scene: nothing is known, and no old room is used");
                kw.sceneNo = 1000;
                bool all = true;
                for (uint32_t i = 0; i < kMaxKeeps; ++i) { Keep* const k = KeepFor(&kw, 100 + i); if (i < kMaxKeeps - 2) all = all && k; if (k) { k->seen = kw.sceneNo; k->kind = kSets; } }
                wk(all && kw.keepN == kMaxKeeps && !KeepFor(&kw, 60 + kMaxKeeps * 2), "farwrite: every place taken by a group just met: a new one gets none, and is decided without");
                kw.sceneNo += 2 * kLookAgain + 1;
                Keep* const late = KeepFor(&kw, 60 + kMaxKeeps * 2);
                uint32_t known = 0;
                for (uint32_t i = 0; i < kMaxKeeps; ++i) known += KeepOf(&kw, 100 + i) != nullptr;
                wk(late && late->prim == 60 + kMaxKeeps * 2 && known >= kMaxKeeps - 3 && known < kMaxKeeps, "farwrite: ... a group not met for a while makes room, and is not found any more");
            }
            for (void* const q : {static_cast<void*>(ks.bits), static_cast<void*>(kw.keepAt), static_cast<void*>(kw.memo)})
                if (q) HeapFree(GetProcessHeap(), 0, q);
            for (void* const q : {static_cast<void*>(kw.keeps), static_cast<void*>(kw.keepMemo)})
                if (q) VirtualFree(q, 0, MEM_RELEASE);
            kw = Work{};
        }
        frame();                                // asked, and then the scene is refused: the game's frame, the asked group out of it
        GatherHook(scene, view, &outBox);
        engineTakes5(1, nullptr);
        {
            Entry* const e = const_cast<Entry*>(reinterpret_cast<const Entry*>(Rd<Arr>(listAt, 0).data));
            e[3].mask = 0x01;                   // no far land
            wk(run() && g_sums.refused[kRefNoLand] == 1 && listNum() == 5 && E(4).mask == 0 && E(1).mask == 0x09 && E(1).entries == 3 && g_sums.sum.wrNeutral == 1 && !g_lastOurs.load(),
               "farwrite: a refused scene with an asked group: nothing of ours is written, and the group we asked for leaves the game's frame");
        }
        frame();
        GatherHook(scene, view, &outBox);
        wk(!g_asked.n && g_tw.mapAtGather == 0x1F, "farwrite: after a scene that was not ours the second hook asks for nothing");
        // the engine's earlier tests, repeated one by one
        const auto ask = [&](const char* what, bool asked) {
            g_lastOurs = true;
            g_work.candDone[0] = Cand{5, 0, info[5]};
            g_work.candDoneN = 1;
            GatherHook(scene, view, &outBox);
            wk((g_asked.n == 1) == asked && g_tw.mapAtGather == (asked ? 0x3Fu : 0x1Fu) && !g_broken, what);
        };
        fresh(3, kWriteAll); ask("farwrite: a candidate that passes every test is asked for", true);
        fresh(3, kWriteAll); infos[5] = info[4]; ask("farwrite: another object at that number: not asked", false);
        fresh(3, kWriteAll); flags[5] = kPrimCached | kPrimExcluded; ask("farwrite: an object shut out of ray tracing: not asked", false);
        fresh(3, kWriteAll); flags[5] = kPrimStatic; ask("farwrite: no cached group (wrong type): not asked", false);
        fresh(3, kWriteAll); flags[5] = kPrimCached | kPrimFar; ask("farwrite: a far field object: not asked", false);
        fresh(3, kWriteAll); bounds[5].maxCull = 20000.f; ask("farwrite: past its largest draw distance: not asked", false);
        fresh(3, kWriteAll); bounds[5].maxCull = 40000.f; ask("farwrite: within its largest draw distance: asked", true);
        fresh(3, kWriteAll); bounds[5].minDraw = 60000.f; ask("farwrite: nearer than its smallest draw distance: not asked", false);
        fresh(3, kWriteAll); bounds[5].b = ball(200000, 5000); ask("farwrite: nothing of it within the limit: not asked", false);
        fresh(3, kWriteAll); bounds[5].b = ball(10000, 5000); ask("farwrite: wholly inside the ring: not asked", false);
        fresh(3, kWriteAll); put(view, size_t{0x80}, int32_t{3}); put(view, size_t{0x84}, int32_t{1}); ask("farwrite: the view hides objects: nothing is asked for", false);
        fresh(3, kWriteAll); put(view, size_t{0x80}, int32_t{3}); put(view, size_t{0x84}, int32_t{3}); ask("farwrite: a set of hidden objects that is empty does not count", true);
        fresh(3, kWriteAll); put(view, size_t{0x88}, uint8_t{1}); ask("farwrite: the view shows only chosen objects: nothing is asked for", false);
        fresh(3, kWriteAll); put(view, L.viewSeen + 24, int32_t{kObjs + 1}); ask("farwrite: a bit map for another number of objects: nothing is asked for", false);
        fresh(2, kWriteAll); ask("farwrite: the gate (culling mode): nothing is asked for", false);
        fresh(3, kWriteOff); ask("farwrite: WaterFarTrees 0: nothing is asked for", false);
        fresh(3, kWriteAll);
        {
            static uint32_t outside[1];
            outside[0] = 0x1F;
            put(view, L.viewSeen + 16, static_cast<uint32_t*>(outside));
            g_tw.map = outside;
            ask("farwrite: the view's bits behind the pointer are the ones written", true);
            wk(outside[0] == 0x3F && Rd<uint32_t>(view, L.viewSeen) == 0x1F, "farwrite: ... and the inline words stay");
        }
        {                                       // a candidate's answer stands until the camera has gone as far as the nearest line, or its turn comes
            const auto moveTo = [&](double x) { CullIn cull = Rd<CullIn>(view, L.viewCull); cull.origin[0] = x; put(view, L.viewCull, cull); };
            const auto asksNow = [&] { put(view, L.viewSeen, uint32_t{0x1F}); g_lastOurs = true; GatherHook(scene, view, &outBox); return g_asked.n == 1; };
            fresh(3, kWriteAll);
            g_asked.turn = 0;
            ask("farwrite: (asked, 50 cm inside the limit)", true);
            bounds[5].b = ball(105000 - 50, 5000);
            g_work.candDone[0].slack = -1.f;
            wk(asksNow() && g_work.candDone[0].slack > 48.f && g_work.candDone[0].slack <= 49.f, "farwrite: 50 cm from the limit: the answer stands for 49 cm");
            moveTo(-48.);
            wk(asksNow(), "farwrite: ... 48 cm further it still stands");
            moveTo(-51.);
            wk(!asksNow() && g_work.candDone[0].say == kAskNothing, "farwrite: ... and past the line it is measured again: nothing of it within the limit");
            moveTo(0.);
            wk(asksNow() && !g_broken, "farwrite: ... and back");
            CullIn cull = Rd<CullIn>(view, L.viewCull);
            bounds[5].b = ball(33000, 5000);
            g_work.candDone[0].slack = -1.f;
            wk(asksNow(), "farwrite: (32 m outside the ring)");
            cull.radius = 60000.f;
            put(view, L.viewCull, cull);
            wk(!asksNow(), "farwrite: another circle: every answer is measured again at once");
            cull.radius = 30000.f;
            put(view, L.viewCull, cull);
            wk(asksNow(), "farwrite: ... and back");
            g_asked.turn = 0;
            bounds[5].b = ball(200000, 5000);   // the group itself goes away, as the same object
            int held = 0;
            for (uint32_t i = 0; i < kAskAgain; ++i) held += asksNow();
            wk(held == static_cast<int>(kAskAgain) - 5 - 1 && !g_asked.n, "farwrite: a group that moves as the same object is noticed at its turn, once in 64 scenes");
            // whatever the numbers and the direction: within its room no answer changes
            CullIn c0{};
            c0.mode = 3; c0.radius = 30000.f; c0.minDraw = 1;
            uint32_t seed = 11;
            const auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return static_cast<double>(seed >> 8) / 16777216.; };
            int wrong = 0, crossed = 0, says[4] = {};
            for (int i = 0; i < 20000; ++i) {
                PrimBounds pb{};
                pb.b.o[0] = 1000. + rnd() * 110000.; pb.b.o[1] = (rnd() - 0.5) * 20000.; pb.b.o[2] = (rnd() - 0.5) * 3000.;
                pb.b.e[0] = pb.b.e[1] = pb.b.e[2] = rnd() * 500.;
                pb.b.r = rnd() * 8000.;
                pb.maxCull = rnd() < 0.5 ? 0.f : static_cast<float>(rnd() * 120000.);
                pb.minDraw = rnd() < 0.5 ? 0.f : static_cast<float>(rnd() * 60000.);
                Cand q{0, 0, nullptr};
                Measure(pb, c0, 100000., 29800., &q);
                ++says[q.say];
                const double far1 = std::sqrt(pb.b.o[0] * pb.b.o[0] + pb.b.o[1] * pb.b.o[1] + pb.b.o[2] * pb.b.o[2]);
                for (int way = 0; way < 3; ++way) {  // towards it, away from it, sideways
                    double d[3] = {pb.b.o[0] / far1, pb.b.o[1] / far1, pb.b.o[2] / far1};
                    if (way == 1) for (double& x : d) x = -x;
                    if (way == 2) { const double x = d[0]; d[0] = -d[1]; d[1] = x; }
                    for (const double by : {q.slack * 0.999, q.slack + 30.}) {
                        CullIn c1 = c0;
                        for (int k = 0; k < 3; ++k) c1.origin[k] = d[k] * by;
                        Cand q1{0, 0, nullptr};
                        Measure(pb, c1, 100000., 29800., &q1);
                        (by > q.slack ? crossed : wrong) += q1.say != q.say;
                    }
                }
            }
            wk(!wrong && crossed > 1000 && says[kAskYes] > 500 && says[kAskNothing] > 500 && says[kAskPast] > 500 && says[kAskNear] > 500, "farwrite: within its room no candidate's answer changes, and a little behind it many do");
        }
        {                                       // many candidates: at most 48 new groups per scene, those of the scene before go on
            constexpr int kBig = 100;
            static const uint8_t* bigInfos[kBig];
            static uint8_t bigFlags[kBig];
            static PrimBounds bigBounds[kBig];
            static Arr bigChunk;
            static const Arr* bigChunks[1];
            const auto big = [&](int n) {
                for (int i = 0; i < kBig; ++i) {
                    bigInfos[i] = i < kObjs ? infos[i] : info[2];
                    bigFlags[i] = i < kObjs ? flags[i] : kPrimCached;
                    bigBounds[i] = bounds[5];
                }
                put(scene, L.prims, Arr{reinterpret_cast<const uint8_t*>(bigInfos), n, kBig});
                put(scene, L.proxies, Arr{reinterpret_cast<const uint8_t*>(bigInfos), n, kBig});
                put(scene, L.rtFlags, Arr{bigFlags, n, kBig});
                bigChunk = Arr{reinterpret_cast<const uint8_t*>(bigBounds), n, 1024};
                bigChunks[0] = &bigChunk;
                put(scene, L.bounds, Arr{reinterpret_cast<const uint8_t*>(bigChunks), 1, 1});
                put(scene, L.bounds + sizeof(Arr), static_cast<uint32_t>(n));
                put(view, L.viewSeen + 24, int32_t{n});
            };
            fresh(3, kWriteAll);
            big(kBig);
            g_lastOurs = true;
            for (int i = kObjs; i < kBig; ++i) g_work.candDone[i - kObjs] = Cand{static_cast<uint32_t>(i), 0, info[2]};
            g_work.candDoneN = kBig - kObjs;
            const auto mapOnes = [&] { uint32_t n = 0; for (int i = 0; i < 4; ++i) n += Ones(Rd<uint32_t>(view, L.viewSeen + 4 * static_cast<size_t>(i))); return n; };
            const auto clearMap = [&] { for (int i = 0; i < 4; ++i) put(view, L.viewSeen + 4 * static_cast<size_t>(i), uint32_t{0}); };
            const auto a_reset = [&] { g_asked.n = 0; g_asked.bits = 0; g_asked.pending = false; };  // nothing was asked for before
            clearMap();
            GatherHook(scene, view, &outBox);
            wk(g_asked.n == kAskNew && mapOnes() == kAskNew, "farwrite: at most 48 new groups are asked for in one scene");
            clearMap();
            GatherHook(scene, view, &outBox);
            wk(g_asked.n == kBig - kObjs && mapOnes() == kBig - kObjs, "farwrite: ... those of the scene before go on, and the next 46 join");
            clearMap();
            GatherHook(scene, view, &outBox);
            wk(g_asked.n == kBig - kObjs && !g_broken, "farwrite: ... and all of them stay asked for");
            clearMap();
            a_reset();
            for (int i = 0; i < kBig - kObjs; ++i) g_work.candDone[i].plants = 1000;
            GatherHook(scene, view, &outBox);
            wk(g_asked.n == 3 && g_waitNow.load() == kBig - kObjs - 3, "farwrite: ... and no more new groups than about 3,000 plants per scene");
            clearMap();
            a_reset();
            for (int i = 0; i < kBig - kObjs; ++i) g_work.candDone[i].plants = 9000;
            GatherHook(scene, view, &outBox);
            wk(g_asked.n == 1, "farwrite: ... the first always goes, however big");
            clearMap();
            a_reset();
            g_testLoading = 1;
            for (int i = 0; i < kBig - kObjs; ++i) g_work.candDone[i].plants = 100;
            GatherHook(scene, view, &outBox);
            wk(g_asked.n == kBig - kObjs && !g_waitNow.load(), "farwrite: ... behind the loading screen eight times as many");
            g_testLoading = 0;
            {                                   // a read that faults after a first group was asked for
                uint8_t* const two = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x2000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
                wk(two != nullptr, "farwrite: no memory for the test");
                if (two) {
                    fresh(3, kWriteAll);
                    flags[4] = kPrimCached;
                    memcpy(two + 0x1000, &bounds[5], sizeof(PrimBounds));
                    boundChunk.data = two + 0x1000 - 5 * sizeof(PrimBounds);
                    DWORD was = 0;
                    VirtualProtect(two, 0x1000, PAGE_NOACCESS, &was);
                    g_lastOurs = true;
                    put(view, L.viewSeen, uint32_t{0x0F});
                    g_work.candDone[0] = Cand{5, 3, info[5]}; g_work.candDone[1] = Cand{4, 3, info[4]};
                    g_work.candDoneN = 2;
                    GatherHook(scene, view, &outBox);
                    wk(g_broken && g_asked.n == 1 && g_asked.pending && g_tw.gathers == 1 && g_tw.mapAtGather == 0x2F, "farwrite: a fault while asking: off, the engine's gather still runs");
                    const bool free1 = TryAcquireSRWLockExclusive(&g_candLock) != 0;
                    if (free1) ReleaseSRWLockExclusive(&g_candLock);
                    wk(free1, "farwrite: ... no lock stays held");
                    engineTakes5(3, bits5);
                    wk(run() && E(4).mask == 0 && listNum() == 5, "farwrite: ... and the group asked for before the fault leaves the frame");
                    VirtualFree(two, 0, MEM_RELEASE);
                }
            }
            // the count part's sweep keeps up with a world that grows while it runs (seen in a test: a sweep begun in the main menu)
            fresh(3, kWriteOff);
            big(17);
            run();
            const int64_t at17 = g_work.sweep.at;
            big(kBig);
            int runs = 1;
            while (g_work.done.sweeps == 0 && runs < 60) { run(); ++runs; }
            wk(at17 == 2 && g_work.done.sweeps == 1 && runs <= 17 && g_work.done.objects == kBig, "farwrite: a sweep begun in a small scene takes 1/16 of the scene as it is now: done in 16 slices, not 50");
        }
        for (void*& o : g_tw.own)
            if (o) { _aligned_free(o); o = nullptr; }
        g_testWriteBad = wbad;
        g_mem = keepMem; g_ownLift = keepLift; g_wanted = keepWanted; g_shadeFirst = keepShade; g_farDone = keepDone; g_gather = keepGather;
        g_viewHidden = keepHid[0]; g_viewHiddenFree = keepHid[1]; g_viewShowOnly = keepHid[2];
        g_writeInstalled = false;
        g_write = kWriteOff;
        g_lastOurs = false;
        g_lastRef = -1;
        g_asked.view = nullptr; g_asked.n = 0; g_asked.pending = false; g_asked.bits = 0;
        g_work.candDoneN = 0;
        for (Slot& sl : g_work.slots) sl.scene = nullptr;
        s_askScenes = s_askGroups = s_askNew = s_askWait = s_askPastDraw = s_askNear = s_askStale = s_askSet = s_askBusy = s_askNoMap = s_askHidden = s_askUs = s_askWorstUs = s_askCyc = s_askWorstCyc = s_askPlants = s_left = 0;
        uint64_t timed = 0;
        for (GatherSum& gs : s_gather) { timed += gs.n; gs.n = gs.us = gs.worst = gs.cyc = gs.worstCyc = 0; }
        wk(timed > 20, "farwrite: the engine's gather function is timed");
        g_testWriteBad = wbad;
        g_waitNow = 0;
        g_settled = 0;
        g_limitM = kLimitMaxM;
    }

    g_mode = 0;
    g_broken = nullptr;
    ForgetMemo(&g_work);
    g_work.keepScene = nullptr;
    g_work.lastPiecesKnown = false; g_work.fillSince = 0;
    ForgetWay(&g_work);
    g_sums = Sums{};
    g_work.sweep = Sweep{}; g_work.done = SweepDone{}; g_work.limit = Limit{};
    g_layout = keepLayout;
    g_build = keepBuild;
    g_now = keepNow;
    g_loadingNow = keepLoading;
    g_menuNow = keepMenu;
    return bad;
}

// Installs on Game() (the self-test's mapped exe), checks the stub and where the call leads, puts the bytes back.
const char* FarListTestInstall()
{
    Sites s;
    Layout l;
    if (const char* const why = Find(Game(), &s, &l)) return why;
    uint8_t before[5];
    memcpy(before, s.call, 5);
    const char* bad = InstallFarList(false, true) ? "farlist: installed although the game runs already" : nullptr;
    if (!bad && memcmp(s.call, before, 5)) bad = "farlist: bytes changed by a refused install";
    if (!bad) bad = FindWrite(Game(), l, &s);
    uint8_t before2[5] = {};
    if (!bad) memcpy(before2, s.gatherCall, 5);
    if (!bad && !InstallFarList(true, FarListAtStart(1, 0, 0, 0).write)) bad = "farlist: install failed";  // a test build's start: the count on, WaterFarTrees 0
    if (!bad) {
        const uint8_t* const stub = RipTarget(s.call, 1, 5);
        const uint8_t head[] = {0x49, 0x89, 0xD8, 0xFF, 0x25, 0, 0, 0, 0};
        const void* target = nullptr;
        if (s.call[0] != 0xE8 || !IsOwnCode(stub) || memcmp(stub, head, sizeof head)) bad = "farlist: the call does not lead to a stub that hands on the closure";
        else {
            memcpy(&target, stub + sizeof head, 8);
            if (target != reinterpret_cast<const void*>(&BuildHook)) bad = "farlist: the stub does not lead to the hook";
        }
        if (!bad && reinterpret_cast<uint8_t*>(g_build) != s.build) bad = "farlist: the engine's function is not the call's old target";
        if (!bad && g_mode.load() != 0) bad = "farlist: installed but not off";
        if (!bad) {
            for (const int key : {1, 2, 0, -1, 1}) {
                SetFarList(key, 0, 0, 0);
                if (g_mode.load() != (key == 1 ? 1 : 0)) bad = "farlist: the key's values";
            }
            SetFarList(0, 0, 0, 0);
            SetFarList(1, 0, 1, 0);
            if (!bad && (g_mode.load() != 1 || g_write.load() != kWriteAll)) bad = "farlist: only the count on at the start: WaterFarTrees switched on later does nothing";
            SetFarList(0, 0, 0, 0);
        }
        // the write part: the gather task's call leads to a stub that leads to the second hook; the engine's allocator; off
        const uint8_t* const stub2 = RipTarget(s.gatherCall, 1, 5);
        const uint8_t head2[] = {0xFF, 0x25, 0, 0, 0, 0};
        if (!bad && (!g_writeInstalled || s.gatherCall[0] != 0xE8 || !IsOwnCode(stub2) || memcmp(stub2, head2, sizeof head2))) bad = "farlist: the gather task's call does not lead to our stub";
        if (!bad) {
            memcpy(&target, stub2 + sizeof head2, 8);
            if (target != reinterpret_cast<const void*>(&GatherHook)) bad = "farlist: the second stub does not lead to the second hook";
        }
        if (!bad && (reinterpret_cast<uint8_t*>(g_gather) != s.gather || reinterpret_cast<uint8_t*>(g_mem.alloc) != s.alloc || reinterpret_cast<uint8_t*>(g_mem.release) != s.release))
            bad = "farlist: the gather function or the engine's allocator is not the one found";
        if (!bad && g_write.load() != kWriteOff) bad = "farlist: the write part installed but not off";
        if (!bad) {
            const int want[9][3] = {{1, 0, kWriteAll}, {1, 1, kWriteTrees}, {1, 2, kWriteNoShade}, {1, 3, kWriteInside}, {1, 4, kWriteCompact}, {1, 5, kWriteAngle}, {1, 6, kWriteProof}, {1, 7, kWriteAll}, {0, 2, kWriteOff}};
            for (const auto& k : want) {
                SetFarList(0, 0, k[0], k[1]);
                if (g_write.load() != k[2]) bad = "farlist: the values of WaterFarTrees and WaterFarTreesTest";
            }
            SetFarList(0, 0, 2, 0);
            if (g_write.load() != kWriteOff) bad = "farlist: WaterFarTrees acts only as 1";
            SetFarList(0, 0, 0, 0);
        }
        if (!bad && (g_viewHidden != s.viewHidden || !g_viewHidden || g_viewHiddenFree != g_viewHidden + 0x2C || !g_viewShowOnly)) bad = "farlist: the view's hidden-object sets";
    }
    WriteCode(s.call, before);
    if (s.gatherCall) WriteCode(s.gatherCall, before2);
    if (!bad && (memcmp(s.call, before, 5) || (s.gatherCall && memcmp(s.gatherCall, before2, 5)))) bad = "farlist: bytes not put back";
    g_installed = g_writeInstalled = false;
    g_seenMode = g_seenDump = g_ticks = g_seenWrite = 0;
    g_seenRef = -2;
    g_seenSettled = -1;
    g_mode = 0;
    g_write = kWriteOff;
    g_mem = EngineMem{};
    g_gather = nullptr;
    return bad;
}

}  // namespace opf
