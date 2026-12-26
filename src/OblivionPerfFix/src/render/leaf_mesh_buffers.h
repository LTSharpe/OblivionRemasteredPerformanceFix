// S-157 (RayTracedLeavesFix): the half of the leaf repair that knows the engine's objects. Where a
// mesh is met while it loads, what its simplified copy for ray tracing (the "fallback" mesh of a Nanite mesh) looks like in
// memory, and how sections of it are given new triangles. What the new triangles are is not decided here.
//
// Where: UStaticMesh::Serialize, the instruction after its call of FStaticMeshRenderData::Serialize, on whichever thread loads
// the package. Nothing else can see the render data yet; the engine uploads the buffers later (PostLoad), so the vertex
// buffers, the index buffers and the ray tracing geometry are all made from the changed arrays.
// What ReplaceSections writes: the vertex arrays (positions, tangents, uvs, colours) grow through the engine's own
// ResizeBuffer; the main and the depth-only index arrays are made again with the engine's allocator, with the new triangles
// behind the old ones; each replaced section's first index, triangle count and vertex range point to its new part. The old
// triangles stay in the buffers, unused. Nothing else is written.
// Fail safe: everything is checked before the first write; any surprise is a Refusal, and the mesh stays as the game made it.
// All offsets are proven from the code of build 19115871 and checked again on every mesh.
#pragma once

#include "common.h"
#include "leaf_repair.h"

namespace opf::leaf {

struct EngineMemory {  // FMemory::Malloc(Count, Alignment) and FMemory::Free(Original)
    void* (*alloc)(size_t bytes, uint32_t alignment) = nullptr;
    void (*release)(void* block) = nullptr;
};

// ---- the place where a loaded mesh is met ----
constexpr size_t kLoadCmpSize = 7, kLoadStubBlock = 64;  // the replaced instruction; our stub with its unwind info
struct MeshLoadSite {
    uint8_t* cmp = nullptr;  // the instruction that is replaced
    EngineMemory memory;
};
const char* FindMeshLoadSite(const GameModule& game, MeshLoadSite* out);  // nullptr = found; else what is missing
using MeshLoadFn = void (*)(uint8_t* mesh, const uint8_t* archive);
struct MeshLoadPatch {
    uint8_t* at = nullptr;  // nullptr = not installed
    uint8_t saved[kLoadCmpSize] = {};
    bool unwind = false;    // the stub's unwind info is registered
};
const char* InstallMeshLoadHook(const MeshLoadSite& site, MeshLoadFn hook, MeshLoadPatch* out);  // nullptr = installed
void BuildMeshLoadStub(uint8_t* out, const uint8_t* cmp, const void* hook);                      // the stub's kLoadStubBlock bytes
bool ArchiveLoads(const uint8_t* archive);                                                       // reading, not saving

// ---- a mesh as the game made it ----
struct Refusal {
    const char* why = nullptr;  // nullptr = nothing against it
    bool layout = false;        // true: the memory is not what this version of the game has there (wrong offsets, not another kind of mesh)
    explicit operator bool() const { return why != nullptr; }
};
struct VertexArray {  // one TStaticMeshVertexData<T>
    uint8_t* obj = nullptr;
    void (*resize)(void* self, uint32_t count, uint32_t flags) = nullptr;
    uint8_t* (*data)(void* self) = nullptr;
    uint32_t stride = 0, num = 0;
    uint8_t* ptr = nullptr;
    bool cpuAccess = false;  // the engine keeps the data after the upload
};
struct MeshSection {
    uint8_t* at = nullptr;
    uint32_t material = 0, firstIndex = 0, triangles = 0;
};
struct MeshView {
    // FindNanite
    uint8_t *mesh = nullptr, *data = nullptr, *nanite = nullptr;  // UStaticMesh, FStaticMeshRenderData, Nanite::FResources
    uint32_t inputTriangles = 0, inputVertices = 0;               // of the model Nanite was built from
    // OpenSections
    uint8_t* lod = nullptr;                                       // the one FStaticMeshLODResources
    uint32_t lodFlags = 0, sectionCount = 0, triangles = 0;       // triangles: of all sections
    MeshSection sections[kMaxSections];
    // CheckBuffers
    uint32_t vertices = 0, indices = 0, texCoords = 0;
    bool fullUv = false, highTangent = false, hasColor = false, hasDepth = false, wide = false, depthWide = false;
    bool cpuAccess = false;  // "Allow CPU Access": other code may read the arrays later and name triangles by their old numbers
    const uint8_t* indexData = nullptr;
    VertexArray pos, tan, uv, col;
};
bool FindNanite(uint8_t* mesh, MeshView* out);  // false = a mesh without Nanite data
Refusal OpenSections(MeshView* view);           // cheap: one LOD, its flags and its sections
Refusal CheckBuffers(MeshView* view);           // the vertex and index buffers
uint32_t IndexAt(const MeshView& view, uint32_t i);                    // i < view.indices; after CheckBuffers
void PositionAt(const MeshView& view, uint32_t vertex, float out[3]);  // vertex < view.vertices

// ---- the change ----
struct NewLeaves {  // what one section becomes; triangles name vertices of this list
    uint32_t section = 0;  // place in MeshView::sections
    const Vertex* vertices = nullptr;
    uint32_t vertexCount = 0;
    const uint32_t (*triangles)[3] = nullptr;
    uint32_t triangleCount = 0;
};
const char* CheckNewLeaves(const MeshView& view, const NewLeaves* leaves, uint32_t count);  // nullptr = they can be written
// After CheckBuffers and CheckNewLeaves. false = nothing of the mesh changed (an array did not grow as asked; its arrays may
// have moved, the buffers' own pointers are right either way).
bool ReplaceSections(const MeshView& view, const NewLeaves* leaves, uint32_t count, const EngineMemory& memory);

uint16_t ToHalf(float f);  // IEEE 754 binary16, round to nearest even; beyond its range: the largest finite value

// ---- self-test ----
void MeshBuffersTestFakes(bool on);  // the vertex arrays' vtables are the test's own, not the game's
uint32_t MeshBuffersTestStride(uint8_t* obj);  // the stride of a vertex array whose vtable is the game's, 0 = not recognised

}  // namespace opf::leaf
