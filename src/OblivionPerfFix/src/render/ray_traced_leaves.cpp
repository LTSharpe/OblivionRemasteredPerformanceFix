// RayTracedLeavesFix (S-157; a game bug fix; public tree, default 0 until the release; read at start, 0 = nothing patched): about
// two dozen kinds of trees have no leaves for ray tracing. Water that is ray traced mirrors them as bare trunks, and the light
// that ray tracing works out passes through their crowns.
//
// The cause. Unreal draws the full tree with Nanite, but ray tracing uses a simplified copy, the mesh's "fallback". It was
// made when the game was built, by a reduction that throws away small loose pieces first, and the leaves of these trees are
// thousands of small loose cards: under 15 % of their area is left, on many of them nothing.
//
// The repair. The same file holds the tree's coarsest Nanite level, always loaded with it (root page 0), and that still has
// leaves. While such a mesh loads, before the engine uploads anything, its leaf section gets new triangles made from it:
//   1. is it one of them?  Cheap numbers first; then the heads of the root page's clusters, which rule out most walls, rocks and
//      ground (GlanceAtPage: too few pieces to be loose leaves). What is left is decoded (leaf_decode.cpp) and three limits decide per
//      section: at least 50 m2 of leaves in the page, less than 15 % of that in the copy, made of loose pieces.
//   2. the crown (leaf_crown.cpp): the page's leaves kept inside the mesh's bounds, bare parts of the crown filled with cards
//      where the Nanite hierarchy says there are leaves, and everything held to an area that stops as much light as the real
//      crown. Shrinking pieces towards their centre to keep a crown's density is an idea of Epic's (Unreal Engine 5.6).
//   3. the engine's buffers (leaf_mesh_buffers.cpp).
// No list of trees: trees of mods with the same fault can be repaired too (not tested). While Nanite is on, nothing you see directly is
// drawn from this copy; the ray traced light on it changes, because light no longer passes through these crowns.
//
// Fail safe. The code of the running exe must show the memory layout this was written for (Prove), or nothing is patched. Every
// mesh is checked again before anything is read through a pointer, and everything is decided before the first write. If the
// very first mesh that gets this far does not have the expected layout the fix turns itself off; later ones are left alone.
// Any thread may load meshes: no lock, no shared state but counters; work memory is taken per call and given back at its end.
#include "ray_traced_leaves.h"

#include "site_patch.h"

#include <malloc.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

namespace opf {
namespace {
using namespace leaf;

// ---- what the exe's code must look like (build 19115871) ----
// FStaticMeshLODResources::InitResources (exe+0x3755625): asks IsRayTracingAllowed, then mesh+184h bit 20h (bSupportRayTracing),
// the render data at mesh+0E0h, its Nanite resources at +40h, their page states' count at +70h.
constexpr char kRayTracingQuestion[] =
    "E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 85 F6 0F 84 ?? ?? ?? ?? F6 86 84 01 00 00 20 0F 84 ?? ?? ?? ?? 48 8B 86 E0 00 00 00 48 85 C0 "
    "74 ?? 48 8B 40 40 83 78 70 00 7E";
constexpr char kIsRayTracingAllowed[] = "80 3D ?? ?? ?? ?? 01 0F 93 C0 C3";  // cmp byte ptr [GRayTracingMode],1; setae al; ret
// The same function (exe+0x37554DD): each buffer of the LOD at its offset, asked for by its flag at +54h.
constexpr char kLodBuffers[] =
    "48 8D 8F 90 01 00 00 E8 ?? ?? ?? ?? F6 47 54 10 74 ?? 48 8B 8F 10 02 00 00 48 8D 55 ?? 48 83 E9 80 E8 ?? ?? ?? ?? 48 8B 8F 10 02 00 00 "
    "48 83 E9 80 E8 ?? ?? ?? ?? 48 8D 55 ?? 48 8D 8F 88 00 00 00 E8 ?? ?? ?? ?? 48 8D 8F 88 00 00 00 E8 ?? ?? ?? ?? 48 8D 55 ?? "
    "48 8D 8F 10 01 00 00 E8 ?? ?? ?? ?? 48 8D 8F 10 01 00 00 E8 ?? ?? ?? ?? F6 47 54 08 74 ?? 48 8D 55 ?? 48 8D 8F 50 01 00 00 E8 ?? ?? ?? ?? "
    "48 8D 8F 50 01 00 00 E8 ?? ?? ?? ?? F6 47 54 02 74 ?? 48 8B 8F 10 02 00 00 48 8D 55 ?? E8 ?? ?? ?? ?? 48 8B 8F 10 02 00 00 "
    "E8 ?? ?? ?? ?? F6 47 54 01 74 ?? 48 8D 55 ?? 48 8D 8F D0 01 00 00 E8 ?? ?? ?? ?? 48 8D 8F D0 01 00 00 E8 ?? ?? ?? ?? F6 47 54 04 74";
// FStaticMeshRenderData::Serialize (+0x340): the end of its loop over the LODs (count at +8), then the bounds: centre +48h, half size +60h.
constexpr char kRenderDataBounds[] =
    "FF C6 49 83 C7 08 41 3B 76 08 0F 8C ?? ?? ?? ?? 49 8D 56 48 48 8B CF E8 ?? ?? ?? ?? 48 8B C8 49 8D 56 60 E8";
constexpr ptrdiff_t kRenderDataSpan = 0x800;
// Nanite::FResources::Serialize (exe+0x35D9EBD): page states +68h, hierarchy nodes +48h, root offsets +58h, ..., root page count +88h.
constexpr char kNaniteArrays[] =
    "48 8D 57 68 48 8B CB E8 ?? ?? ?? ?? 48 8D 57 48 48 8B CB E8 ?? ?? ?? ?? 48 8D 57 58 48 8B CB E8 ?? ?? ?? ?? 48 8D 57 78 48 8B CB "
    "E8 ?? ?? ?? ?? 48 8D 57 38 48 8B CB E8 ?? ?? ?? ?? 48 8B 4B 08 48 8D 97 88 00 00 00";
constexpr size_t kNaniteStatesCall = 7, kNaniteNodesCall = 19;
// and further on in it: the input's triangle count +98h, vertex count +9Ch
constexpr char kNaniteInputs[] =
    "48 8D 97 98 00 00 00 4C 8B 01 49 8D 40 04 48 3B 41 08 77 ?? 41 8B 00 89 02 48 8B 43 08 48 83 00 04 EB ?? F6 06 01 48 8B CB 75 ?? 48 8B 03 "
    "41 B8 04 00 00 00 FF 90 70 01 00 00 EB ?? E8 ?? ?? ?? ?? 48 8B 4B 08 48 8D 97 9C 00 00 00";
constexpr size_t kNaniteInputsAt = 0x10F;
// The array of page states: elements of 20 bytes. The array of nodes: elements of 0D0h bytes, read by the function its loop calls.
constexpr char kStatesArray[] =
    "48 89 5C 24 18 48 89 74 24 20 57 48 83 EC 20 48 63 42 0C 48 8B DA 4C 8B 09 48 8B F1 4C 8D 04 80 48 63 42 08 49 C1 E0 02 48 8D 14 80 48 C1 E2 02";
constexpr char kNodesArray[] = "40 53 56 57 48 83 EC 20 48 63 42 0C 48 8B FA 4C 8B 09 48 8B F1 4C 69 C0 D0 00 00 00 48 63 42 08 48 69 D0 D0 00 00 00";
constexpr char kNodesLoop[] = "48 63 C3 48 8B CE 48 69 D0 D0 00 00 00 48 03 17 E8 ?? ?? ?? ?? FF C3 3B 5F 08 7C E4";
constexpr size_t kNodesLoopAt = 0x190, kNodesLoopCall = 16;
// One node: four children, their page and cluster words at +0C0h, half sizes at +80h
constexpr char kNode[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 48 8B D9 48 8D B2 C0 00 00 00 48 8D 7A 08 "
    "41 BE 04 00 00 00 48 8D AA 80 00 00 00";

// ---- the parts of the layout only this file reads ----
constexpr size_t kDataBoundsCenter = 0x48, kDataBoundsExtent = 0x60, kDataWithBounds = 0x80;  // FStaticMeshRenderData: 3 doubles each
constexpr size_t kNanRootData = 0x00, kNanNodes = 0x48, kNanRootOffsets = 0x58, kNanPageStates = 0x68, kNanRootPages = 0x88;  // Nanite::FResources
constexpr size_t kStateOffset = 0, kStateSize = 4, kStateBytes = 20;                          // FPageStreamingState: BulkOffset, BulkSize
constexpr uint16_t kPageMagic = 0x464E;  // the first two bytes of a page's fixup part
constexpr uint32_t kMaxPageBytes = 65536, kMaxPages = 1u << 20, kMaxUsedNodes = 16384, kMaxCrownTrunk = 4096;
constexpr float kFar = 1.0e6f;

enum : int { kUnproven = 0, kProven = 1, kTurnedOff = 2 };
std::atomic<int> g_state{kUnproven};  // of the memory layout: no mesh seen yet, one passed every check, the first one did not
EngineMemory g_engine;
bool (*g_rayTracing)() = nullptr;     // IsRayTracingAllowed
void* DefaultAlloc(size_t bytes) { return _aligned_malloc(bytes, 16); }
void* (*g_workAlloc)(size_t) = &DefaultAlloc;
void (*g_workFree)(void*) = &_aligned_free;
MeshLoadPatch g_patch;
bool g_installed = false;
double g_ticksToUs = 0.0;

std::atomic<uint64_t> g_calls{0}, g_noRayTracing{0}, g_looked{0}, g_glanced{0}, g_healthy{0}, g_many{0}, g_repaired{0}, g_refused{0};
struct Spent {
    std::atomic<uint64_t> calls{0}, ticks{0}, longest{0};
};
Spent g_spent[2];                     // [1]: on the game thread, where it would hold up a frame; [0]: on all others
DWORD g_gameThread = 0;               // the thread that installs us at start-up: the process's first, which becomes the game thread
uint64_t g_loggedCalls = 0;           // monitor thread
struct Reason {
    std::atomic<const char*> text{nullptr};
    std::atomic<uint32_t> count{0};
};
Reason g_reasons[32];                 // why meshes were left alone; in order of appearance
std::atomic<uint32_t> g_lines{0};
constexpr uint32_t kMaxLines = 200;   // repaired or refused meshes with a line of their own

template <class T> T Rd(const void* p, size_t off)
{
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
    return v;
}

void CountReason(const char* why)
{
    g_refused.fetch_add(1, std::memory_order_relaxed);
    for (Reason& r : g_reasons) {
        const char* have = r.text.load(std::memory_order_acquire);
        if (!have && r.text.compare_exchange_strong(have, why)) have = why;  // on failure `have` is what another thread put there
        if (strcmp(have, why) == 0) {
            r.count.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
}

struct WorkMemory {  // given back on every way out
    void* block = nullptr;
    explicit WorkMemory(size_t bytes) : block(g_workAlloc(bytes)) {}
    ~WorkMemory()
    {
        if (block) g_workFree(block);
    }
    WorkMemory(const WorkMemory&) = delete;
    WorkMemory& operator=(const WorkMemory&) = delete;
};

struct ScanWork {  // for every mesh that is worth a look
    Cut cut;
    PieceWork pieces;
};

struct EngineArray {  // a TArray
    const uint8_t* data = nullptr;
    uint32_t num = 0;
};
bool ReadArray(const uint8_t* at, size_t elementBytes, uint32_t most, EngineArray* out)
{
    const int32_t num = Rd<int32_t>(at, 8), max = Rd<int32_t>(at, 12);
    out->data = Rd<const uint8_t*>(at, 0);
    if (!out->data || num < 1 || max < num || static_cast<uint32_t>(num) > most) return false;
    out->num = static_cast<uint32_t>(num);
    return ReadableRange(out->data, out->num * elementBytes);
}

struct NaniteView {
    RootPage page;
    const HierarchyNode* nodes = nullptr;
    uint32_t nodeCount = 0;
    bool opened = false;  // the hierarchy was read
};

// The mesh's root page, every number checked against the arrays it points into.
Refusal OpenRootPage(const MeshView& view, NaniteView* out)
{
    const uint8_t* const n = view.nanite;
    EngineArray root, states;
    if (!ReadArray(n + kNanRootData, 1, 1u << 30, &root)) return {"its Nanite root data cannot be read", true};
    if (!ReadArray(n + kNanPageStates, kStateBytes, kMaxPages, &states)) return {"its list of Nanite pages cannot be read", true};
    const int32_t rootPages = Rd<int32_t>(n, kNanRootPages);
    if (rootPages < 1 || static_cast<uint32_t>(rootPages) > states.num) return {"its number of Nanite root pages makes no sense", true};
    const uint32_t offset = Rd<uint32_t>(states.data, kStateOffset), size = Rd<uint32_t>(states.data, kStateSize);
    if (size < 8 || size > kMaxPageBytes || static_cast<uint64_t>(offset) + size > root.num) return {"its Nanite root page does not lie in its root data", true};
    if (Rd<uint16_t>(root.data, offset) != kPageMagic) return {"its Nanite root page does not start like one", true};
    if (rootPages != 1) return {"it has more than one Nanite root page", false};
    out->page.bytes = root.data + offset;
    out->page.size = size;
    out->page.sectionCount = view.sectionCount;
    return {};
}

// Its hierarchy, the same way. Every node is read (up to a few hundred KB), so this is asked for the first mesh, which has to prove the
// layout, and after that only for a mesh that gets a crown.
Refusal OpenHierarchy(const MeshView& view, NaniteView* out)
{
    const uint8_t* const n = view.nanite;
    EngineArray nodes, offsets;
    if (!ReadArray(n + kNanNodes, sizeof(HierarchyNode), kMaxPages, &nodes)) return {"its Nanite hierarchy cannot be read", true};
    if (!ReadArray(n + kNanRootOffsets, sizeof(uint32_t), kMaxPages, &offsets) || Rd<uint32_t>(offsets.data, 0) >= nodes.num)
        return {"its Nanite hierarchy has no root", true};
    if (Rd<uint32_t>(nodes.data, offsetof(HierarchyNode, misc2)) == 0) return {"its Nanite hierarchy starts with an unused node", true};
    for (uint32_t i = 0; i < nodes.num; ++i) {
        const uint8_t* const node = nodes.data + static_cast<size_t>(i) * sizeof(HierarchyNode);
        for (size_t child = 0; child < 4; ++child)
            if (Rd<uint32_t>(node, offsetof(HierarchyNode, misc2) + child * 4) == ~0u &&
                Rd<uint32_t>(node, offsetof(HierarchyNode, misc1) + child * 16 + 12) >= nodes.num)
                return {"its Nanite hierarchy points past its end", true};
    }
    out->opened = true;
    out->nodes = nodes.num <= kMaxUsedNodes ? reinterpret_cast<const HierarchyNode*>(nodes.data) : nullptr;  // none: a crown without cards
    out->nodeCount = out->nodes ? nodes.num : 0;
    return {};
}

// The three corners of a triangle of the ray tracing mesh. false = an index past the vertices.
bool Triangle(const MeshView& view, uint32_t firstIndex, float out[3][3])
{
    for (uint32_t corner = 0; corner < 3; ++corner) {
        const uint32_t vertex = IndexAt(view, firstIndex + corner);
        if (vertex >= view.vertices) return false;
        PositionAt(view, vertex, out[corner]);
    }
    return true;
}

// Triangles and area of each section of the ray tracing mesh. The facts are kept per material index: that is how the
// clusters name their section.
Refusal MeasureSections(const MeshView& view, SectionFacts* facts)
{
    double area[kMaxSections] = {};
    for (uint32_t i = 0; i < view.sectionCount; ++i) {
        const MeshSection& s = view.sections[i];
        if (s.material >= view.sectionCount) return {"a section's material index is past its number of sections", false};
        facts[s.material].fallbackTriangles += s.triangles;
        for (uint32_t t = 0; t < s.triangles; ++t) {
            float p[3][3];
            if (!Triangle(view, s.firstIndex + t * 3, p)) return {"an index is past its vertices", true};
            const double a[3] = {static_cast<double>(p[1][0]) - p[0][0], static_cast<double>(p[1][1]) - p[0][1], static_cast<double>(p[1][2]) - p[0][2]};
            const double b[3] = {static_cast<double>(p[2][0]) - p[0][0], static_cast<double>(p[2][1]) - p[0][1], static_cast<double>(p[2][2]) - p[0][2]};
            const double c[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
            area[s.material] += 0.5 * std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
        }
    }
    for (uint32_t m = 0; m < view.sectionCount; ++m) facts[m].fallbackArea = static_cast<float>(area[m]);
    return {};
}

// The mesh's bounds, which the crown is kept inside. They must be real, and the ray tracing mesh must fit them: on the known
// trees it reaches up to 1.13 times as far as the box; a box that has nothing to do with the mesh would cut the crown away.
Refusal ReadBounds(const MeshView& view, float center[3], float extent[3])
{
    if (!ReadableRange(view.data, kDataWithBounds)) return {"its bounds cannot be read", true};
    for (size_t k = 0; k < 3; ++k) {
        const double c = Rd<double>(view.data, kDataBoundsCenter + k * 8), e = Rd<double>(view.data, kDataBoundsExtent + k * 8);
        if (!(std::fabs(c) < kFar) || !(e > 0) || !(e < kFar)) return {"its bounds are empty or no numbers", false};  // also a NaN
        center[k] = static_cast<float>(c);
        extent[k] = static_cast<float>(e);
        if (!(extent[k] > 0)) return {"its bounds are empty or no numbers", false};
    }
    for (uint32_t v = 0; v < view.vertices; ++v) {
        float p[3];
        PositionAt(view, v, p);
        for (int k = 0; k < 3; ++k)
            if (!(std::fabs(p[k] - center[k]) <= extent[k] * 1.25f + 100.f)) return {"its triangles do not fit its bounds", false};
    }
    return {};
}

struct Repair {  // what is known about a mesh when its line is written
    MeshView view;
    NaniteView nanite;
    SectionFacts facts[kMaxSections];
    float center[3] = {}, extent[3] = {};
    uint32_t count = 0;                     // of picked sections
    uint32_t section[kMaxSections] = {};    // their places in view.sections
    const Cut* cut = nullptr;
    const Crown* crowns = nullptr;
    int64_t start = 0;                      // QueryPerformanceCounter when the look at the mesh began (without LeafDump's writing)
};

int64_t Now()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}


// Every section except `leaves`, as loose triangles: the trunk and the branches.
uint32_t TrunkTriangles(const MeshView& view, uint32_t leaves, float (*out)[3][3])
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < view.sectionCount; ++i) {
        const MeshSection& s = view.sections[i];
        if (i == leaves) continue;
        for (uint32_t t = 0; t < s.triangles; ++t, ++count)
            if (count < kMaxCrownTrunk) Triangle(view, s.firstIndex + t * 3, out[count]);  // the indices were checked by MeasureSections
    }
    return count;  // more than fit: BuildCrown then makes no cards and does not look at them
}

// The picked sections get their crowns. nullptr = done; else why the mesh is as the game made it.
const char* RepairMesh(const uint8_t* mesh, Repair* r, Cut* cut)
{
    const MeshView& view = r->view;
    // Such a mesh can have tables made with the game that name its triangles by number (random points for effects), and collision
    // may be made from its arrays. Both would no longer fit. A mesh of a mod, if any: the setting is off unless its maker sets it.
    if (view.cpuAccess) return "its data is also kept for the processor, where other code may count on the old triangles";
    for (uint32_t m = 0; m < view.sectionCount; ++m) {
        if (!r->facts[m].picked) continue;
        uint32_t found = 0;
        for (uint32_t i = 0; i < view.sectionCount; ++i)
            if (view.sections[i].material == m) {
                r->section[r->count] = i;
                ++found;
            }
        if (found != 1) return "two of its sections share the material of its leaves";
        ++r->count;
    }
    if (!r->nanite.opened)
        if (const Refusal no = OpenHierarchy(view, &r->nanite)) return no.why;
    if (const Refusal no = ReadBounds(view, r->center, r->extent)) return no.why;
    if (const Why why = DecodeAttributes(r->nanite.page, cut); why != Why::kOk) return WhyText(why);

    const size_t workBytes = (CrownWorkBytes() + 15) & ~static_cast<size_t>(15);
    const size_t trunkBytes = (kMaxCrownTrunk * sizeof(float[3][3]) + 15) & ~static_cast<size_t>(15);
    const WorkMemory memory(workBytes + trunkBytes + r->count * sizeof(Crown));
    if (!memory.block) return "no memory for the work";
    uint8_t* const block = static_cast<uint8_t*>(memory.block);
    float(*const trunk)[3][3] = reinterpret_cast<float(*)[3][3]>(block + workBytes);
    Crown* const crowns = reinterpret_cast<Crown*>(block + workBytes + trunkBytes);
    NewLeaves leaves[kMaxSections];
    for (uint32_t i = 0; i < r->count; ++i) {
        CrownInput in;
        in.cut = cut;
        in.material = view.sections[r->section[i]].material;
        memcpy(in.center, r->center, sizeof in.center);
        memcpy(in.extent, r->extent, sizeof in.extent);
        in.nodes = r->nanite.nodes;
        in.nodeCount = r->nanite.nodeCount;
        in.trunk = trunk;
        in.trunkCount = TrunkTriangles(view, r->section[i], trunk);
        Crown* const crown = new (&crowns[i]) Crown;
        if (const Why why = BuildCrown(in, reinterpret_cast<CrownWork*>(block), crown); why != Why::kOk) return WhyText(why);
        leaves[i].section = r->section[i];
        leaves[i].vertices = crown->vertices;
        leaves[i].vertexCount = crown->vertexCount;
        leaves[i].triangles = crown->indices;
        leaves[i].triangleCount = crown->triangleCount;
    }
    if (const char* const why = CheckNewLeaves(view, leaves, r->count)) return why;
    r->cut = cut;
    r->crowns = crowns;
    static_cast<void>(mesh);
    static constexpr char name[] = "";
    if (!ReplaceSections(view, leaves, r->count, g_engine)) return "its arrays did not grow as asked";
    const double us = static_cast<double>(Now() - r->start) * g_ticksToUs;
    if (g_lines.fetch_add(r->count, std::memory_order_relaxed) < kMaxLines)
        for (uint32_t i = 0; i < r->count; ++i) {
            const MeshSection& s = view.sections[r->section[i]];
            Log("[leaves] repaired a mesh of %u triangles for ray tracing (%u in full)%s%s: its leaves had %u triangles, %.1f m2; now %u triangles, "
                "%.1f m2, %u of them in %u cards, pieces at %.0f %% of their size; %.0f us",
                view.triangles, view.inputTriangles, name[0] ? " " : "", name, s.triangles, static_cast<double>(r->facts[s.material].fallbackArea) / 1.0e4,
                crowns[i].triangleCount, static_cast<double>(crowns[i].areaCm2) / 1.0e4, crowns[i].triangleCount - r->facts[s.material].cutTriangles,
                crowns[i].cards, static_cast<double>(crowns[i].pieceScale) * 100.0, us);
        }
    return nullptr;
}

LeavesOutcome Leave(const Refusal& no)
{
    int unproven = kUnproven;
    if (no.layout && g_state.compare_exchange_strong(unproven, kTurnedOff)) {
        Log("[leaves] RayTracedLeavesFix: the first mesh does not look like this version of the game's (%s): off until the next start, nothing was changed", no.why);
        return LeavesOutcome::kOff;
    }
    CountReason(no.why);
    return LeavesOutcome::kRefused;
}

// One mesh whose render data has just been read.
LeavesOutcome Visit(uint8_t* mesh)
{
    if (g_state.load(std::memory_order_relaxed) == kTurnedOff) return LeavesOutcome::kOff;
    if (!g_rayTracing()) {  // asked for every mesh: the renderer sets it when it starts, and the first meshes load earlier
        g_noRayTracing.fetch_add(1, std::memory_order_relaxed);
        return LeavesOutcome::kOff;
    }
    Repair r;
    r.start = Now();
    if (!FindNanite(mesh, &r.view)) return LeavesOutcome::kOrdinary;
    if (const Refusal no = OpenSections(&r.view)) return no.layout ? Leave(no) : LeavesOutcome::kOrdinary;
    if (!r.view.triangles || !WorthALook(r.view.triangles, r.view.inputTriangles)) return LeavesOutcome::kOrdinary;
    g_looked.fetch_add(1, std::memory_order_relaxed);
    if (const Refusal no = OpenRootPage(r.view, &r.nanite)) return Leave(no);
    const Glance glance = GlanceAtPage(r.nanite.page, PickLimits{}.minPieceShare);
    if (glance == Glance::kManyMaterials) {  // merged ground, as far as seen; no fault of the mesh, so no refusal
        g_many.fetch_add(1, std::memory_order_relaxed);
        return LeavesOutcome::kNotRead;
    }
    // The first mesh goes the whole way even so: it has to show that the memory looks as expected.
    const bool proven = g_state.load(std::memory_order_relaxed) == kProven;
    if (proven && glance == Glance::kNoLoosePieces) {
        g_glanced.fetch_add(1, std::memory_order_relaxed);
        g_healthy.fetch_add(1, std::memory_order_relaxed);
        return LeavesOutcome::kHealthy;
    }
    if (const Refusal no = CheckBuffers(&r.view)) return Leave(no);
    if (!proven)
        if (const Refusal no = OpenHierarchy(r.view, &r.nanite)) return Leave(no);

    const WorkMemory memory(sizeof(ScanWork));
    if (!memory.block) return Leave({"no memory for the work", false});
    ScanWork* const work = static_cast<ScanWork*>(memory.block);
    if (const Why why = DecodePositions(r.nanite.page, &work->cut); why != Why::kOk) return Leave({WhyText(why), false});
    if (const Refusal no = MeasureSections(r.view, r.facts)) return Leave(no);
    int unproven = kUnproven;
    g_state.compare_exchange_strong(unproven, kProven);
    if (!PickSections(work->cut, r.view.sectionCount, PickLimits{}, &work->pieces, r.facts)) {
        g_healthy.fetch_add(1, std::memory_order_relaxed);
        return LeavesOutcome::kHealthy;
    }
    if (const char* const why = RepairMesh(mesh, &r, &work->cut)) {
        if (g_lines.fetch_add(1, std::memory_order_relaxed) < kMaxLines)
            Log("[leaves] a mesh of %u triangles for ray tracing (%u in full) lost its leaves and stays as the game made it: %s", r.view.triangles, r.view.inputTriangles, why);
        return Leave({why, false});
    }
    g_repaired.fetch_add(1, std::memory_order_relaxed);
    return LeavesOutcome::kRepaired;
}

// Called by the stub: rcx = the UStaticMesh, rdx = the archive its render data was just serialized with.
void LeavesHook(uint8_t* mesh, const uint8_t* archive)
{
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    g_calls.fetch_add(1, std::memory_order_relaxed);
    if (mesh && ArchiveLoads(archive)) Visit(mesh);
    QueryPerformanceCounter(&t1);
    const uint64_t ticks = static_cast<uint64_t>(t1.QuadPart - t0.QuadPart);
    Spent& spent = g_spent[GetCurrentThreadId() == g_gameThread];
    spent.calls.fetch_add(1, std::memory_order_relaxed);
    spent.ticks.fetch_add(ticks, std::memory_order_relaxed);
    uint64_t longest = spent.longest.load(std::memory_order_relaxed);
    while (ticks > longest && !spent.longest.compare_exchange_weak(longest, ticks, std::memory_order_relaxed)) {
    }
}

// nullptr = the exe's code reads and writes the memory at the places this file and leaf_mesh_buffers.cpp use.
const char* Prove(const GameModule& game, const MeshLoadSite& site, bool (**isAllowed)())
{
    const auto codeIs = [&game](const uint8_t* at, const char* bytes) {
        const Pattern pattern = ParsePattern(bytes);
        return game.text.Contains(at) && pattern.size() <= static_cast<size_t>(game.text.end - at) && MatchesAt(at, pattern);
    };
    uint8_t* const question = OneMatch(game.text, kRayTracingQuestion);
    if (!question) return "the engine's question whether ray tracing is on not found exactly once";
    uint8_t* const allowed = RipTarget(question, 1, 5);
    if (!codeIs(allowed, kIsRayTracingAllowed) || !game.data.Contains(RipTarget(allowed, 2, 7))) return "IsRayTracingAllowed is not the code we know";
    if (!OneMatch(game.text, kLodBuffers)) return "the code that makes a mesh's buffers not found exactly once";
    const uint8_t* const serialize = RipTarget(site.cmp - 5, 1, 5);  // FStaticMeshRenderData::Serialize, called right before the site
    const uint8_t* const bounds = OneMatch(game.text, kRenderDataBounds);
    if (!bounds || bounds < serialize || bounds - serialize > kRenderDataSpan) return "the code that reads a mesh's bounds not found in its place";
    uint8_t* const arrays = OneMatch(game.text, kNaniteArrays);
    if (!arrays) return "the code that reads Nanite data not found exactly once";
    const uint8_t* const states = RipTarget(arrays + kNaniteStatesCall, 1, 5);
    const uint8_t* const nodes = RipTarget(arrays + kNaniteNodesCall, 1, 5);
    if (!codeIs(arrays + kNaniteInputsAt, kNaniteInputs) || !codeIs(states, kStatesArray) || !codeIs(nodes, kNodesArray) ||
        !codeIs(nodes + kNodesLoopAt, kNodesLoop) || !codeIs(RipTarget(const_cast<uint8_t*>(nodes) + kNodesLoopAt + kNodesLoopCall, 1, 5), kNode))
        return "the code that reads Nanite data is not the code we know";
    *isAllowed = reinterpret_cast<bool (*)()>(allowed);
    return nullptr;
}


}  // namespace

bool InstallRayTracedLeaves(bool beforeGameCode, const wchar_t* iniPath)
{
    if (g_installed) return true;
    if (!beforeGameCode) {
        Log("[leaves] RayTracedLeavesFix: can only be installed at start-up (loaded late here), not installed");
        return false;
    }
    const GameModule& game = Game();
    MeshLoadSite site;
    bool (*isAllowed)() = nullptr;
    const char* why = FindMeshLoadSite(game, &site);
    if (!why) why = Prove(game, site, &isAllowed);
    if (!why) {
        g_engine = site.memory;
        g_rayTracing = isAllowed;
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        g_ticksToUs = 1.0e6 / static_cast<double>(frequency.QuadPart);
        g_gameThread = GetCurrentThreadId();
        why = InstallMeshLoadHook(site, &LeavesHook, &g_patch);
    }
    if (why) {
        Log("[leaves] RayTracedLeavesFix: %s: not installed", why);
        return false;
    }
    static_cast<void>(iniPath);
    g_installed = true;
    Log("[leaves] RayTracedLeavesFix on: trees that lost their leaves for ray tracing get them back while they load (UStaticMesh::Serialize exe+0x%llX, "
        "IsRayTracingAllowed exe+0x%llX%s)",
        static_cast<unsigned long long>(site.cmp - game.base), static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(isAllowed) - game.base),
        g_patch.unwind ? "" : "; no unwind info: crash stacks stop there");
    return true;
}

void LogRayTracedLeavesStats()
{
    if (!g_installed) return;
    const uint64_t calls = g_calls.load();
    if (calls == g_loggedCalls) return;
    g_loggedCalls = calls;
    char reasons[512] = "";
    size_t used = 0;
    for (const Reason& r : g_reasons) {
        const char* const text = r.text.load(std::memory_order_acquire);
        if (!text || used >= sizeof reasons) break;
        const int n = snprintf(reasons + used, sizeof reasons - used, "%s%u: %s", used ? "; " : " (", r.count.load(), text);
        if (n < 0) break;
        used += static_cast<size_t>(n);
    }
    const auto count = [](const std::atomic<uint64_t>& n) { return static_cast<unsigned long long>(n.load()); };
    const auto ms = [](const Spent& s) { return static_cast<double>(s.ticks.load()) * g_ticksToUs / 1000.0; };
    const auto longest = [](const Spent& s) { return static_cast<double>(s.longest.load()) * g_ticksToUs; };
    Log("[leaves] since the start: %llu meshes loaded (%llu before or without ray tracing), %llu of them much simplified for ray tracing: %llu repaired, "
        "%llu fine (%llu seen at a glance), %llu not read (more than three materials in one group of triangles), %llu left alone%s%s; "
        "time on the game thread %.1f ms in %llu meshes, longest %.0f us; on other threads %.1f ms in %llu, longest %.0f us",
        static_cast<unsigned long long>(calls), count(g_noRayTracing), count(g_looked), count(g_repaired), count(g_healthy), count(g_glanced), count(g_many),
        count(g_refused), reasons, used ? ")" : "", ms(g_spent[1]), count(g_spent[1].calls), longest(g_spent[1]), ms(g_spent[0]), count(g_spent[0].calls),
        longest(g_spent[0]));
}

// ---- self-test ----
void RayTracedLeavesTestReset(const LeavesTestHooks* hooks)
{
    g_state = kUnproven;
    for (std::atomic<uint64_t>* const c : {&g_calls, &g_noRayTracing, &g_looked, &g_glanced, &g_healthy, &g_many, &g_repaired, &g_refused}) *c = 0;
    for (Spent& s : g_spent) s.calls = s.ticks = s.longest = 0;
    for (Reason& r : g_reasons) {
        r.text = nullptr;
        r.count = 0;
    }
    g_lines = 0;
    g_engine = hooks ? hooks->engine : EngineMemory{};
    g_rayTracing = hooks ? hooks->rayTracing : nullptr;
    g_workAlloc = hooks && hooks->workAlloc ? hooks->workAlloc : &DefaultAlloc;
    g_workFree = hooks && hooks->workFree ? hooks->workFree : &_aligned_free;
    g_gameThread = hooks ? hooks->gameThread : 0;
    MeshBuffersTestFakes(hooks != nullptr);
}

LeavesOutcome RayTracedLeavesTestVisit(uint8_t* mesh) { return Visit(mesh); }
void RayTracedLeavesTestHook(uint8_t* mesh, const uint8_t* archive) { LeavesHook(mesh, archive); }

uint32_t RayTracedLeavesTestCount(const char* reason)
{
    for (const Reason& r : g_reasons) {
        const char* const text = r.text.load();
        if (text && strcmp(text, reason) == 0) return r.count.load();
    }
    return 0;
}

LeavesTestCounts RayTracedLeavesTestCounted()
{
    return {g_glanced.load(), g_many.load(), g_spent[1].calls.load(), g_spent[0].calls.load(), g_spent[1].longest.load(), g_spent[0].longest.load()};
}

bool RayTracedLeavesTestTurnedOff() { return g_state.load() == kTurnedOff; }

const char* RayTracedLeavesTestProve(const GameModule& game, const uint8_t** isAllowed)
{
    MeshLoadSite site;
    if (const char* const why = FindMeshLoadSite(game, &site)) return why;
    bool (*allowed)() = nullptr;
    const char* const why = Prove(game, site, &allowed);
    *isAllowed = reinterpret_cast<const uint8_t*>(allowed);
    return why;
}

uint8_t* RayTracedLeavesTestPatched(uint8_t* saved)
{
    if (g_patch.at) memcpy(saved, g_patch.saved, kLoadCmpSize);
    return g_patch.at;
}

}  // namespace opf
