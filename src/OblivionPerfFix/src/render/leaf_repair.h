// S-157 (RayTracedLeavesFix): the two halves of the leaf repair that need no game: reading the coarsest leaves out of a
// mesh's own Nanite root page (leaf_decode.cpp) and turning them into a crown that stops as much light as the real one
// (leaf_crown.cpp). Pure functions on memory the caller has checked: no engine call, no allocation, no log, no global
// state, any thread. render/ray_traced_leaves.cpp holds the hook, the buffers of the engine and the setting.
// Layout: Unreal Engine 5.3's Nanite page format (credit: Epic Games).
#pragma once

#include <cstdint>

namespace opf::leaf {

constexpr uint32_t kMaxSections = 16;          // material sections of one mesh; more = not looked at
constexpr uint32_t kMaxCutTriangles = 4096;    // all sections of a root page's cut together
constexpr uint32_t kMaxCutVertices = 8192;
constexpr uint32_t kMaxNewTriangles = 2048;    // one repaired section
constexpr uint32_t kMaxNewVertices = 4096;

// Why a mesh or section stays as the game made it. Append only; WhyText() has one plain sentence for each.
enum class Why : uint8_t {
    kOk = 0,
    kPageTable, kPageHeader, kStream, kCluster, kVertexRef, kStrip, kMaterial, kAttributes, kValues, kTooBig,  // decode
    kBounds, kEmpty,                                                                                          // crown
};
const char* WhyText(Why why);  // leaf_decode.cpp

struct Vertex {  // the same 76 bytes as the lab's leaf files
    float pos[3], normal[3], tangent[4];  // tangent[3] = the sign of the bitangent
    uint8_t rgba[4];
    float uv[4][2];                       // channels the mesh does not have are 0
};
static_assert(sizeof(Vertex) == 76);

// ---- leaf_decode.cpp ----
struct RootPage {
    const uint8_t* bytes = nullptr;  // page 0 inside RootData (caller: PageStreamingStates[0].BulkOffset / BulkSize checked against RootData.Num)
    uint32_t size = 0;
    uint32_t sectionCount = 0;       // material sections of LOD 0; every material index must be below it
};
struct Cut {  // the clusters of the root page that are leaves there, one triangle list; triangles in page order
    uint32_t vertexCount = 0, triangleCount = 0, uvChannels = 0;
    Vertex vertices[kMaxCutVertices];
    uint32_t indices[kMaxCutTriangles][3];
    uint8_t material[kMaxCutTriangles];
};
// First pass: positions, indices and materials (enough for the pick). Second pass: normals, colours, uvs, tangents.
// Every read is checked against page.size; anything unexpected ends with a Why and an unusable *out.
Why DecodePositions(const RootPage& page, Cut* out);
Why DecodeAttributes(const RootPage& page, Cut* inOut);

// The rule: which section of the mesh lost its leaves. fallbackArea2 and the cut's areas are in cm2.
struct SectionFacts {
    uint32_t fallbackTriangles = 0;
    float fallbackArea = 0.f;
    float cutArea = 0.f;             // filled by PickSections
    uint32_t cutTriangles = 0, pieces = 0;
    bool picked = false;
};
struct PickLimits {
    float minAreaCm2 = 500000.f;     // T2: 50 m2
    float maxKept = 0.15f;           // T3: fallback area below this share of the cut's
    float minPieceShare = 0.3f;      // T4: loose cards: pieces per triangle
};
struct PieceWork {  // scratch of FindPieces
    uint32_t point[kMaxCutVertices], parent[kMaxCutVertices], piece[kMaxCutVertices], table[2 * kMaxCutVertices];
};
// Connected pieces over the given triangles: corners closer than 0.01 cm (rounded grid) are one point. Writes the piece of each
// vertex (vertices no triangle uses: 0xFFFFFFFF) and returns the number of pieces. work->point[v] is then the vertex that stands
// for all vertices at the place of v (leaf_crown.cpp counts every place once).
uint32_t FindPieces(const Vertex* vertices, uint32_t vertexCount, const uint32_t (*indices)[3], uint32_t triangleCount, PieceWork* work, uint32_t* pieceOfVertex);
// T1 for the whole mesh (cheap, before any decoding): fallback triangles x 100 < input triangles and fallback triangles <= 20,000.
bool WorthALook(uint32_t fallbackTriangles, uint32_t inputTriangles);
// What the heads of the page's clusters say about T4 without decoding anything (about 2 KB of the page are read). An exact answer, not a
// guess: kNoLoosePieces only when PickSections with this minPieceShare cannot pick a section, whatever the areas are;
// kManyMaterials only when DecodePositions cannot succeed.
enum class Glance : uint8_t {
    kLook,           // may be one of them, or something in the page is not as expected: the decoder has to say
    kNoLoosePieces,  // every section has too few pieces for loose leaves
    kManyMaterials,  // a cluster has more than three materials; Nanite keeps those in a table of their own, which is not read here
};
Glance GlanceAtPage(const RootPage& page, float minPieceShare);
// T2 to T4 for every section; returns how many are picked.
uint32_t PickSections(const Cut& cut, uint32_t sectionCount, const PickLimits& limits, PieceWork* work, SectionFacts* sections);

// ---- leaf_crown.cpp ----
struct HierarchyNode {  // Nanite's FPackedHierarchyNode in memory, 4 children
    float lodBounds[4][4];
    struct { float center[3]; uint32_t minMaxError; } misc0[4];  // low half MinLODError, high half MaxParentLODError (half floats)
    struct { float extent[3]; uint32_t child; } misc1[4];
    uint32_t misc2[4];                                            // 0 = unused, ~0 = inner node, else page / clusters of a group
};
static_assert(sizeof(HierarchyNode) == 208);
struct CrownInput {
    const Cut* cut = nullptr;
    uint32_t material = 0;                    // the picked section
    float center[3] = {}, extent[3] = {};     // the mesh's bounds
    const HierarchyNode* nodes = nullptr;     // may be null: no cards, the rest still runs
    uint32_t nodeCount = 0;
    const float (*trunk)[3][3] = nullptr;     // the fallback's triangles of all other sections (LOD 0)
    uint32_t trunkCount = 0;
    float limit = 0.36f;                      // allowed leaf area, share of the surface of the bounds
};
struct Crown {
    uint32_t vertexCount = 0, triangleCount = 0, cards = 0;
    float areaCm2 = 0.f, pieceScale = 1.f;
    float boxMin[3] = {}, boxMax[3] = {};
    Vertex vertices[kMaxNewVertices];
    uint32_t indices[kMaxNewTriangles][3];
};
struct CrownWork;                  // scratch, defined in leaf_crown.cpp
uint32_t CrownWorkBytes();         // the caller allocates it (16-byte aligned), any content
Why BuildCrown(const CrownInput& in, CrownWork* work, Crown* out);

}  // namespace opf::leaf
