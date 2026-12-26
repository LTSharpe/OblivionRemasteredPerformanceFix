// The engine's half of the leaf repair (S-157): see leaf_mesh_buffers.h.
#include "leaf_mesh_buffers.h"

#include "site_patch.h"

#include <cmath>
#include <cstring>

namespace opf::leaf {
namespace {

// UStaticMesh::Serialize (exe+0x375B448): r9b = bCooked, r8 = r13 = the mesh, rcx = its render data, rdx = rdi = the archive,
// call FStaticMeshRenderData::Serialize; then the 7 bytes replaced, cmp dword ptr [rdi+40h],0EBh, and the jl that reads it.
constexpr char kSite[] = "44 0F B6 4D 48 4D 8B C5 49 8B 8D E0 00 00 00 48 8B D7 E8 ?? ?? ?? ?? 81 7F 40 EB 00 00 00 0F 8C";
constexpr size_t kSiteCmp = 0x17;
// FMemory::Malloc(Count, Alignment) and FMemory::Free(Original), as settings/hdr_menu.cpp finds them (the same GMalloc).
constexpr char kMalloc[] =
    "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 8B DA 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 ?? E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? "
    "48 8B 01 44 8B C3 48 8B D7 48 8B 5C 24 30 48 83 C4 20 5F 48 FF 60 28";
constexpr size_t kMallocG1 = 15, kMallocG2 = 32;
constexpr char kFree[] =
    "48 85 C9 74 ?? 53 48 83 EC 20 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 ?? E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? "
    "48 8B 01 48 8B D3 FF 50 48 48 83 C4 20 5B C3";
constexpr size_t kFreeG1 = 13, kFreeG2 = 30;
// TStaticMeshVertexData<T>: slot 1 ResizeBuffer(count, flags) (the same code for every vertex type but for three call
// targets), slot 4 GetStride, slot 5 Num, slot 6 GetDataPointer (a tagged pointer is a relative, "frozen" one).
constexpr char kResize[] =
    "48 89 5C 24 08 57 48 83 EC 20 8B 41 18 48 8B F9 8B DA 3B C2 73 42 41 F6 C0 01 75 14 48 83 C1 10 85 DB 78 5F 3B 59 0C 7E 07 "
    "8B D3 E8 ?? ?? ?? ?? 8B 57 18 48 8D 4F 10 2B 5F 18 8D 04 1A 89 41 08 8B 41 0C 2B C2 3B D8 76 2F 48 8B 5C 24 30 48 83 C4 20 5F "
    "E9 ?? ?? ?? ?? 76 1E 41 D1 E8 2B C3 41 F6 D0 48 83 C1 10 41 80 E0 01 8B D3 45 0F B6 C8 44 8B C0 E8 ?? ?? ?? ?? "
    "48 8B 5C 24 30 48 83 C4 20 5F C3";
constexpr char kStride[] = "B8 ?? 00 00 00 C3";
constexpr char kNum[] = "8B 41 18 C3";
constexpr char kDataPtr[] = "48 8B 41 10 48 83 C1 10 A8 01 74 07 48 C1 F8 18 48 03 C1 C3";

// UStaticMesh, FStaticMeshRenderData, Nanite::FResources, FArchive
constexpr size_t kMeshRenderData = 0xE0, kMeshFlags = 0x184;
constexpr uint8_t kMeshSupportRayTracing = 0x20;
constexpr size_t kDataLods = 0x00, kDataLodCount = 0x08, kDataNanite = 0x40, kDataSize = 0x48;
constexpr size_t kNanInputTriangles = 0x98, kNanInputVertices = 0x9C, kNanSize = 0xB0;
constexpr size_t kArchiveFlags = 0x28;  // bit 0 = loading
// FStaticMeshLODResources
constexpr size_t kLodSections = 0x10, kLodSectionsHeap = 0x30, kLodSectionCount = 0x38, kLodFlags = 0x54, kLodTangentUv = 0x88,
                 kLodPositions = 0x110, kLodColors = 0x150, kLodIndices = 0x190, kLodDepthIndices = 0x1D0, kLodOfflineRtNum = 0x238,
                 kLodSize = 0x240;
constexpr uint32_t kLodDepthOnly = 0x01, kLodReversed = 0x02, kLodReversedDepth = 0x04, kLodColor = 0x08, kLodWireframe = 0x10,
                   kLodInlined = 0x40;
// FStaticMeshSection
constexpr size_t kSecMaterial = 0x00, kSecFirstIndex = 0x04, kSecTriangles = 0x08, kSecMinVertex = 0x0C, kSecMaxVertex = 0x10,
                 kSecSize = 0x1C;
// FPositionVertexBuffer, FStaticMeshVertexBuffer, FColorVertexBuffer, FRawStaticIndexBuffer
constexpr size_t kPosData = 0x20, kPosPtr = 0x28, kPosStride = 0x30, kPosCount = 0x34;
constexpr size_t kTuvTanData = 0x40, kTuvUvData = 0x50, kTuvTanPtr = 0x60, kTuvUvPtr = 0x68, kTuvTanStride = 0x70, kTuvUvStride = 0x74,
                 kTuvTexCoords = 0x78, kTuvCount = 0x7C, kTuvFullUv = 0x80, kTuvHighTangent = 0x81;
constexpr size_t kColData = 0x18, kColPtr = 0x28, kColStride = 0x30, kColCount = 0x34;
constexpr size_t kIdxPtr = 0x20, kIdxNum = 0x28, kIdxMax = 0x2C, kIdxCpuAccess = 0x30, kIdxCached = 0x38, kIdx32 = 0x3C;
// TStaticMeshVertexData<T>: vtable, the resource array's vtable, then its TArray and whether the processor keeps the data
constexpr size_t kArrData = 0x10, kArrNum = 0x18, kArrMax = 0x1C, kArrCpuAccess = 0x20, kVertexDataSize = 0x28;

constexpr uint32_t kMaxMeshVertices = 4000000, kMaxMeshIndices = 60000000;  // no count below can overflow 31 bits
constexpr uint32_t kIndexAlignment = 0;  // the engine's default alignment (16 bytes for a block this size)

using StrideFn = uint32_t (*)(void* self);

bool g_testFakes = false;  // self-test: the vertex arrays' vtables are the test's own

template <class T> T Rd(const void* p, size_t off)
{
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
    return v;
}
template <class T> void Wr(void* p, size_t off, T v) { memcpy(static_cast<uint8_t*>(p) + off, &v, sizeof v); }

Refusal Other(const char* why) { return {why, false}; }  // another kind of mesh than this can handle
Refusal Wrong(const char* why) { return {why, true}; }   // not the memory layout this was written for

// One engine vertex array: its vtable must be the game's and the four slots used must hold the code we know.
Refusal Recognize(uint8_t* obj, VertexArray* out)
{
    if (!obj || !ReadableRange(obj, kVertexDataSize)) return Wrong("a vertex array object cannot be read");
    uint8_t** const vt = Rd<uint8_t**>(obj, 0);
    if (!vt) return Wrong("a vertex array has no vtable");
    // In the game's read-only data it can be read. ReadableRange would ask Windows, whose answer takes the longer the more memory lies behind
    // the address: tens of MB here, four times a mesh.
    const GameModule& game = Game();
    if (!g_testFakes && (!game.rdata.Contains(vt) || !game.rdata.Contains(vt + 6))) return Wrong("a vertex array's vtable is not in the game's read-only data");
    uint8_t* const resizeCode = vt[1];
    uint8_t* const strideCode = vt[4];
    uint8_t* const numCode = vt[5];
    uint8_t* const dataCode = vt[6];
    uint32_t stride = 0;
    if (g_testFakes) {
        if (!resizeCode || !strideCode || !dataCode) return Wrong("a vertex array's vtable is incomplete");
        stride = reinterpret_cast<StrideFn>(strideCode)(obj);
    } else {
        static const Pattern resizeBytes = ParsePattern(kResize), strideBytes = ParsePattern(kStride), numBytes = ParsePattern(kNum),
                             dataBytes = ParsePattern(kDataPtr);
        const auto isCode = [&game](const uint8_t* code, const Pattern& bytes) {
            return game.text.Contains(code) && bytes.size() <= static_cast<size_t>(game.text.end - code) && MatchesAt(code, bytes);
        };
        if (!isCode(resizeCode, resizeBytes)) return Wrong("a vertex array's ResizeBuffer is not the code we know");
        if (!isCode(strideCode, strideBytes)) return Wrong("a vertex array's GetStride is not the code we know");
        if (!isCode(numCode, numBytes)) return Wrong("a vertex array's Num is not the code we know");
        if (!isCode(dataCode, dataBytes)) return Wrong("a vertex array's GetDataPointer is not the code we know");
        stride = strideCode[1];
    }
    const uint64_t raw = Rd<uint64_t>(obj, kArrData);
    const int32_t num = Rd<int32_t>(obj, kArrNum);
    if (!raw || (raw & 1)) return Other("a vertex array's data pointer is null or tagged (frozen)");
    if (num <= 0 || Rd<int32_t>(obj, kArrMax) < num) return Wrong("a vertex array's counts make no sense");
    out->obj = obj;
    out->resize = reinterpret_cast<decltype(out->resize)>(resizeCode);
    out->data = reinterpret_cast<decltype(out->data)>(dataCode);
    out->stride = stride;
    out->num = static_cast<uint32_t>(num);
    out->ptr = reinterpret_cast<uint8_t*>(raw);
    out->cpuAccess = Rd<uint8_t>(obj, kArrCpuAccess) != 0;
    if (!ReadableRange(out->ptr, static_cast<size_t>(num) * stride)) return Wrong("a vertex array's data cannot be read");
    return {};
}

// One FRawStaticIndexBuffer in plain (untagged) storage.
Refusal CheckIndexBuffer(const uint8_t* ib, uint32_t* indices, bool* wide)
{
    const uint8_t is32 = Rd<uint8_t>(ib, kIdx32);
    if (is32 > 1) return Wrong("an index buffer's 32-bit flag is neither 0 nor 1");
    const uint64_t raw = Rd<uint64_t>(ib, kIdxPtr);
    if (!raw || (raw & 1)) return Other("an index array's data pointer is null or tagged (frozen)");
    const int32_t count = Rd<int32_t>(ib, kIdxCached), bytes = Rd<int32_t>(ib, kIdxNum);
    if (count < 3 || count > static_cast<int32_t>(kMaxMeshIndices) || count % 3 != 0) return Wrong("an index buffer's count is out of range");
    if (bytes != count * (is32 ? 4 : 2) || Rd<int32_t>(ib, kIdxMax) < bytes) return Wrong("an index buffer's counts do not agree");
    if (!ReadableRange(reinterpret_cast<const void*>(raw), static_cast<size_t>(bytes))) return Wrong("an index array cannot be read");
    *indices = static_cast<uint32_t>(count);
    *wide = is32 != 0;
    return {};
}

// FPackedNormal / FPackedRGBA16N components: round(v * max), clamped (UE 5.3 PackedNormal.h).
int8_t Pack8(float v)
{
    const float s = std::floor(v * 127.0f + 0.5f);
    return static_cast<int8_t>(s < -128.0f ? -128.0f : (s > 127.0f ? 127.0f : s));
}
int16_t Pack16(float v)
{
    const float s = std::floor(v * 32767.0f + 0.5f);
    return static_cast<int16_t>(s < -32768.0f ? -32768.0f : (s > 32767.0f ? 32767.0f : s));
}

struct Arrays {  // the four grown arrays
    uint8_t *pos = nullptr, *tan = nullptr, *uv = nullptr, *col = nullptr;
};

// The new vertices in the engine's formats, written from element `first` of each array on.
void WriteVertices(const MeshView& m, const NewLeaves& leaves, uint32_t first, const Arrays& to)
{
    for (uint32_t i = 0; i < leaves.vertexCount; ++i) {
        const Vertex& v = leaves.vertices[i];
        const size_t at = static_cast<size_t>(first) + i;
        memcpy(to.pos + at * 12, v.pos, 12);
        if (m.highTangent) {  // TangentX (w = max), then TangentZ with the bitangent's sign in w
            const int16_t t[8] = {Pack16(v.tangent[0]), Pack16(v.tangent[1]), Pack16(v.tangent[2]), 32767,
                                  Pack16(v.normal[0]),  Pack16(v.normal[1]),  Pack16(v.normal[2]),  Pack16(v.tangent[3])};
            memcpy(to.tan + at * 16, t, 16);
        } else {
            const int8_t t[8] = {Pack8(v.tangent[0]), Pack8(v.tangent[1]), Pack8(v.tangent[2]), 127,
                                 Pack8(v.normal[0]),  Pack8(v.normal[1]),  Pack8(v.normal[2]),  Pack8(v.tangent[3])};
            memcpy(to.tan + at * 8, t, 8);
        }
        for (uint32_t channel = 0; channel < m.texCoords; ++channel) {  // channels the leaves lack: zero
            const float pair[2] = {channel < 4 ? v.uv[channel][0] : 0.0f, channel < 4 ? v.uv[channel][1] : 0.0f};
            const size_t slot = at * m.texCoords + channel;
            if (m.fullUv) {
                memcpy(to.uv + slot * 8, pair, 8);
            } else {
                const uint16_t halves[2] = {ToHalf(pair[0]), ToHalf(pair[1])};
                memcpy(to.uv + slot * 4, halves, 4);
            }
        }
        if (to.col) {  // FColor in memory: B, G, R, A
            const uint8_t bgra[4] = {v.rgba[2], v.rgba[1], v.rgba[0], v.rgba[3]};
            memcpy(to.col + at * 4, bgra, 4);
        }
    }
}

// A copy of one index array with all new triangles behind the old ones, from the engine's allocator; nullptr = no memory.
uint8_t* GrownIndices(const MeshView& m, const uint8_t* ib, bool wide, const NewLeaves* leaves, uint32_t count, uint32_t newIndices,
                      const EngineMemory& memory)
{
    const size_t unit = wide ? 4 : 2;
    const size_t oldBytes = static_cast<size_t>(m.indices) * unit;
    uint8_t* const mem = static_cast<uint8_t*>(memory.alloc(static_cast<size_t>(newIndices) * unit, kIndexAlignment));
    if (!mem) return nullptr;
    memcpy(mem, Rd<const uint8_t*>(ib, kIdxPtr), oldBytes);
    uint8_t* at = mem + oldBytes;
    uint32_t base = m.vertices;
    for (uint32_t n = 0; n < count; ++n) {
        for (uint32_t t = 0; t < leaves[n].triangleCount; ++t)
            for (const uint32_t local : leaves[n].triangles[t]) {
                const uint32_t vertex = base + local;
                if (wide) {
                    memcpy(at, &vertex, 4);
                } else {
                    const uint16_t narrow = static_cast<uint16_t>(vertex);
                    memcpy(at, &narrow, 2);
                }
                at += unit;
            }
        base += leaves[n].vertexCount;
    }
    return mem;
}

// The index buffer takes the grown array; the old one goes back to the engine's allocator.
void PutIndices(uint8_t* ib, uint8_t* mem, bool wide, uint32_t indices, const EngineMemory& memory)
{
    uint8_t* const old = Rd<uint8_t*>(ib, kIdxPtr);
    const int32_t bytes = static_cast<int32_t>(indices * (wide ? 4u : 2u));
    Wr<uint8_t*>(ib, kIdxPtr, mem);
    Wr<int32_t>(ib, kIdxNum, bytes);
    Wr<int32_t>(ib, kIdxMax, bytes);
    Wr<int32_t>(ib, kIdxCached, static_cast<int32_t>(indices));
    memory.release(old);
}

// One engine array set to `count` elements by its own ResizeBuffer; its data pointer, or nullptr when it did not end up as asked.
uint8_t* Resize(const VertexArray& d, uint32_t count)
{
    d.resize(d.obj, count, 0);
    const uint64_t raw = Rd<uint64_t>(d.obj, kArrData);
    if (Rd<int32_t>(d.obj, kArrNum) != static_cast<int32_t>(count) || !raw || (raw & 1)) return nullptr;
    uint8_t* const at = d.data(d.obj);
    return at == reinterpret_cast<uint8_t*>(raw) ? at : nullptr;
}

// The stub: code, the hook's address at +32, unwind info at +40, its function table entry at +52.
constexpr size_t kStubCmp = 20, kStubSlot = 32, kStubUnwind = 40, kStubTable = 52;

}  // namespace

// ---------------------------------------------------------------------------------------------------- the place where a mesh is met
const char* FindMeshLoadSite(const GameModule& game, MeshLoadSite* out)
{
    uint8_t* const site = OneMatch(game.text, kSite);
    if (!site) return "UStaticMesh::Serialize's render data call not found exactly once";
    const auto mallocs = FindAllCallable(game.text, ParsePattern(kMalloc), "FMemory::Malloc", kMallocG1);
    const auto frees = FindAllCallable(game.text, ParsePattern(kFree), "FMemory::Free", kFreeG1);
    if (mallocs.empty() || frees.empty()) return "FMemory::Malloc / Free not found";
    uint8_t* const gmalloc = RipTarget(mallocs[0] + kMallocG1, 3, 7);
    bool same = game.data.Contains(gmalloc);
    for (uint8_t* const m : mallocs) same = same && RipTarget(m + kMallocG1, 3, 7) == gmalloc && RipTarget(m + kMallocG2, 3, 7) == gmalloc;
    for (uint8_t* const r : frees) same = same && RipTarget(r + kFreeG1, 3, 7) == gmalloc && RipTarget(r + kFreeG2, 3, 7) == gmalloc;
    if (!same) return "FMemory::Malloc and Free do not use one GMalloc in the game's data";
    out->cmp = site + kSiteCmp;
    out->memory.alloc = reinterpret_cast<decltype(out->memory.alloc)>(mallocs[0]);
    out->memory.release = reinterpret_cast<decltype(out->memory.release)>(frees[0]);
    return nullptr;
}

void BuildMeshLoadStub(uint8_t* out, const uint8_t* cmp, const void* hook)
{
    static const uint8_t kHead[] = {
        0x48, 0x83, 0xEC, 0x28,              // sub rsp,28h      (the site's stack is 16-aligned before our call)
        0x49, 0x8B, 0xCD,                    // mov rcx,r13      the mesh
        0x48, 0x8B, 0xD7,                    // mov rdx,rdi      the archive
        0xFF, 0x15, 0x10, 0x00, 0x00, 0x00,  // call [rip+10h]   the slot at +32
        0x48, 0x83, 0xC4, 0x28,              // add rsp,28h
    };
    static_assert(sizeof kHead == kStubCmp, "the replaced instruction follows the stub's head");
    static_assert(kStubCmp + kLoadCmpSize + 1 <= kStubSlot && kStubSlot + 8 <= kStubUnwind && kStubUnwind + 8 <= kStubTable &&
                      kStubTable + sizeof(RUNTIME_FUNCTION) <= kLoadStubBlock,
                  "stub block layout");
    memset(out, 0xCC, kLoadStubBlock);
    memcpy(out, kHead, sizeof kHead);
    memcpy(out + kStubCmp, cmp, kLoadCmpSize);  // cmp dword ptr [rdi+40h],0EBh: no rip-relative part, so it runs anywhere
    out[kStubCmp + kLoadCmpSize] = 0xC3;        // ret: the flags are the cmp's, for the jl that follows the site
    memcpy(out + kStubSlot, &hook, sizeof hook);
    static constexpr uint8_t kFrame[] = {4, 0x42};  // at offset 4: UWOP_ALLOC_SMALL, 28h bytes
    PutStubFrame(out, kStubTable, kStubUnwind, 0, kStubCmp, 4, kFrame);  // the frame lasts until the add rsp has run
}

const char* InstallMeshLoadHook(const MeshLoadSite& site, MeshLoadFn hook, MeshLoadPatch* out)
{
    uint8_t* const stub = AllocNearGame(kLoadStubBlock);
    if (!stub) return "no memory near the game's code";
    BuildMeshLoadStub(stub, site.cmp, reinterpret_cast<const void*>(hook));
    DWORD old;
    if (!VirtualProtect(stub, kLoadStubBlock, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return "the stub could not be made executable";
    }
    FlushInstructionCache(GetCurrentProcess(), stub, kLoadStubBlock);
    const int64_t rel = stub - (site.cmp + 5);
    if (rel != static_cast<int32_t>(rel)) {
        FreeOwnCode(stub);
        return "the stub is out of reach";
    }
    uint8_t patch[kLoadCmpSize] = {0xE8, 0, 0, 0, 0, 0x90, 0x90};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    memcpy(out->saved, site.cmp, kLoadCmpSize);
    out->unwind = RegisterStubFrames(stub, kStubTable, 1);
    if (!WriteCode(site.cmp, patch)) {
        if (out->unwind) UnregisterStubFrames(stub, kStubTable);
        FreeOwnCode(stub);
        return "the call could not be written";
    }
    out->at = site.cmp;
    return nullptr;
}

bool ArchiveLoads(const uint8_t* archive) { return archive && (Rd<uint8_t>(archive, kArchiveFlags) & 1); }

// ---------------------------------------------------------------------------------------------------- the mesh as the game made it
bool FindNanite(uint8_t* mesh, MeshView* out)
{
    uint8_t* const data = mesh ? Rd<uint8_t*>(mesh, kMeshRenderData) : nullptr;
    if (!data || !ReadableRange(data, kDataSize)) return false;
    uint8_t* const nanite = Rd<uint8_t*>(data, kDataNanite);
    if (!nanite || !ReadableRange(nanite, kNanSize)) return false;
    out->mesh = mesh;
    out->data = data;
    out->nanite = nanite;
    out->inputTriangles = Rd<uint32_t>(nanite, kNanInputTriangles);
    out->inputVertices = Rd<uint32_t>(nanite, kNanInputVertices);
    return out->inputTriangles != 0;
}

Refusal OpenSections(MeshView* v)
{
    if (!(Rd<uint8_t>(v->mesh, kMeshFlags) & kMeshSupportRayTracing)) return Other("the mesh does not support ray tracing");
    const int32_t lodCount = Rd<int32_t>(v->data, kDataLodCount);
    if (lodCount < 0 || lodCount > 8) return Wrong("its LOD count is out of range");
    if (lodCount != 1) return Other("it does not have exactly one LOD");
    uint8_t* const lods = Rd<uint8_t*>(v->data, kDataLods);
    if (!lods || !ReadableRange(lods, sizeof(void*))) return Wrong("its LOD list cannot be read");
    uint8_t* const lod = Rd<uint8_t*>(lods, 0);
    if (!lod || !ReadableRange(lod, kLodSize)) return Wrong("its LOD cannot be read");
    const uint32_t flags = Rd<uint32_t>(lod, kLodFlags);
    if (!(flags & kLodInlined)) return Other("its LOD's buffers are not inlined");
    if (flags & (kLodReversed | kLodReversedDepth | kLodWireframe)) return Other("its LOD has reversed or wireframe index buffers");
    if (Rd<int32_t>(lod, kLodOfflineRtNum) != 0) return Other("its LOD carries offline ray tracing data");
    const int32_t count = Rd<int32_t>(lod, kLodSectionCount);
    if (count < 0 || count > 1024) return Wrong("its section count is out of range");
    if (count < 1 || count > static_cast<int32_t>(kMaxSections)) return Other("it has no sections or too many");
    uint8_t* const heap = Rd<uint8_t*>(lod, kLodSectionsHeap);
    uint8_t* const sections = heap ? heap : lod + kLodSections;
    if (!ReadableRange(sections, static_cast<size_t>(count) * kSecSize)) return Wrong("its sections cannot be read");
    uint64_t triangles = 0;
    for (int32_t i = 0; i < count; ++i) {
        MeshSection& s = v->sections[i];
        s.at = sections + static_cast<size_t>(i) * kSecSize;
        s.firstIndex = Rd<uint32_t>(s.at, kSecFirstIndex);
        s.triangles = Rd<uint32_t>(s.at, kSecTriangles);
        const int32_t material = Rd<int32_t>(s.at, kSecMaterial);
        if (material < 0) return Other("a section has no material");
        if (s.firstIndex % 3 != 0 || static_cast<uint64_t>(s.firstIndex) + static_cast<uint64_t>(s.triangles) * 3 > kMaxMeshIndices)
            return Wrong("a section holds impossible numbers");
        s.material = static_cast<uint32_t>(material);
        triangles += s.triangles;
    }
    v->lod = lod;
    v->lodFlags = flags;
    v->sectionCount = static_cast<uint32_t>(count);
    v->triangles = triangles > kMaxMeshIndices ? kMaxMeshIndices : static_cast<uint32_t>(triangles);
    return {};
}

Refusal CheckBuffers(MeshView* v)
{
    uint8_t* const lod = v->lod;
    // positions
    const uint8_t* const pb = lod + kLodPositions;
    const uint32_t vertices = Rd<uint32_t>(pb, kPosCount);
    if (Rd<uint32_t>(pb, kPosStride) != 12) return Wrong("its position stride is not 12");
    if (vertices < 3 || vertices > kMaxMeshVertices) return Wrong("its vertex count is out of range");
    if (const Refusal no = Recognize(Rd<uint8_t*>(pb, kPosData), &v->pos)) return no;
    if (v->pos.stride != 12 || v->pos.num != vertices || v->pos.ptr != Rd<uint8_t*>(pb, kPosPtr)) return Wrong("its position array differs from its buffer");

    // tangents and UVs
    const uint8_t* const tb = lod + kLodTangentUv;
    const uint32_t texCoords = Rd<uint32_t>(tb, kTuvTexCoords);
    const uint8_t fullUv = Rd<uint8_t>(tb, kTuvFullUv), highTangent = Rd<uint8_t>(tb, kTuvHighTangent);
    if (Rd<uint32_t>(tb, kTuvCount) != vertices || texCoords < 1 || texCoords > 8 || fullUv > 1 || highTangent > 1)
        return Wrong("its tangent and UV buffer does not fit its positions");
    const uint32_t tanStride = highTangent ? 16u : 8u, uvStride = fullUv ? 8u : 4u;
    if (Rd<uint32_t>(tb, kTuvTanStride) != tanStride || Rd<uint32_t>(tb, kTuvUvStride) != uvStride) return Wrong("its tangent or UV stride is not the expected one");
    if (const Refusal no = Recognize(Rd<uint8_t*>(tb, kTuvTanData), &v->tan)) return no;
    if (const Refusal no = Recognize(Rd<uint8_t*>(tb, kTuvUvData), &v->uv)) return no;
    if (v->tan.stride != tanStride || v->tan.num != vertices || v->tan.ptr != Rd<uint8_t*>(tb, kTuvTanPtr)) return Wrong("its tangent array differs from its buffer");
    if (v->uv.stride != uvStride || v->uv.num != vertices * texCoords || v->uv.ptr != Rd<uint8_t*>(tb, kTuvUvPtr)) return Wrong("its UV array differs from its buffer");

    // colours: all vertices or none
    const uint8_t* const cb = lod + kLodColors;
    uint8_t* const colorObj = Rd<uint8_t*>(cb, kColData);
    const uint32_t colorCount = Rd<uint32_t>(cb, kColCount);
    v->hasColor = (v->lodFlags & kLodColor) != 0;
    if (v->hasColor) {
        if (colorCount != vertices || Rd<uint32_t>(cb, kColStride) != 4) return Wrong("its colour buffer does not fit its positions");
        if (const Refusal no = Recognize(colorObj, &v->col)) return no;
        if (v->col.stride != 4 || v->col.num != vertices || v->col.ptr != Rd<uint8_t*>(cb, kColPtr)) return Wrong("its colour array differs from its buffer");
    } else if (colorObj || colorCount) {
        return Other("it has colours without the LOD's colour flag");
    }

    // indices: the main buffer and, when the LOD has one, the depth-only buffer of the same length
    v->hasDepth = (v->lodFlags & kLodDepthOnly) != 0;
    if (const Refusal no = CheckIndexBuffer(lod + kLodIndices, &v->indices, &v->wide)) return no;
    if (v->hasDepth) {
        uint32_t depthIndices = 0;
        if (const Refusal no = CheckIndexBuffer(lod + kLodDepthIndices, &depthIndices, &v->depthWide)) return no;
        if (depthIndices != v->indices) return Other("its depth-only index buffer has another length");
    }
    v->indexData = Rd<const uint8_t*>(lod + kLodIndices, kIdxPtr);
    for (uint32_t i = 0; i < v->sectionCount; ++i) {
        const MeshSection& s = v->sections[i];
        if (static_cast<uint64_t>(s.firstIndex) + static_cast<uint64_t>(s.triangles) * 3 > v->indices) return Wrong("a section does not fit the index count");
        const uint32_t low = Rd<uint32_t>(s.at, kSecMinVertex), high = Rd<uint32_t>(s.at, kSecMaxVertex);
        if (s.triangles && (low > high || high >= vertices)) return Wrong("a section's vertex range does not fit the vertex count");
    }
    v->vertices = vertices;
    v->texCoords = texCoords;
    v->fullUv = fullUv != 0;
    v->highTangent = highTangent != 0;
    v->cpuAccess = v->pos.cpuAccess || v->tan.cpuAccess || v->uv.cpuAccess || v->col.cpuAccess || Rd<uint8_t>(lod + kLodIndices, kIdxCpuAccess) != 0 ||
                   (v->hasDepth && Rd<uint8_t>(lod + kLodDepthIndices, kIdxCpuAccess) != 0);
    return {};
}

uint32_t IndexAt(const MeshView& v, uint32_t i)
{
    return v.wide ? Rd<uint32_t>(v.indexData, static_cast<size_t>(i) * 4) : Rd<uint16_t>(v.indexData, static_cast<size_t>(i) * 2);
}

void PositionAt(const MeshView& v, uint32_t vertex, float out[3]) { memcpy(out, v.pos.ptr + static_cast<size_t>(vertex) * 12, 12); }

// ---------------------------------------------------------------------------------------------------- the change
uint16_t ToHalf(float f)
{
    uint32_t x;
    memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000u;
    const uint32_t mag = x & 0x7FFFFFFFu;
    if (mag > 0x7F800000u) return 0;                                         // a NaN (CheckNewLeaves lets none through)
    if (mag >= 0x47800000u) return static_cast<uint16_t>(sign | 0x7BFFu);    // 65536 and more
    if (mag < 0x33000000u) return static_cast<uint16_t>(sign);               // below 2^-25: zero
    const int32_t exponent = static_cast<int32_t>(mag >> 23) - 127;
    const uint32_t mantissa = (mag & 0x007FFFFFu) | 0x00800000u;             // 24 bits with the leading one
    uint32_t half = 0;
    if (exponent < -14) {                                                    // a subnormal half: its unit is 2^-24
        const uint32_t shift = static_cast<uint32_t>(-1 - exponent);         // 14..24
        const uint32_t rest = mantissa & ((1u << shift) - 1u), middle = 1u << (shift - 1u);
        half = mantissa >> shift;
        if (rest > middle || (rest == middle && (half & 1u))) ++half;
    } else {
        const uint32_t rest = mantissa & 0x1FFFu;
        half = (static_cast<uint32_t>(exponent + 15) << 10) | ((mantissa >> 13) & 0x3FFu);
        if (rest > 0x1000u || (rest == 0x1000u && (half & 1u))) ++half;      // a carry into the exponent is right
        if (half > 0x7BFFu) half = 0x7BFFu;
    }
    return static_cast<uint16_t>(sign | half);
}

const char* CheckNewLeaves(const MeshView& view, const NewLeaves* leaves, uint32_t count)
{
    if (count < 1 || count > view.sectionCount) return "there is nothing to write";
    const auto inRange = [](const float* v, int n, float limit) {
        for (int i = 0; i < n; ++i)
            if (!(std::fabs(v[i]) <= limit)) return false;  // also false for a NaN
        return true;
    };
    uint64_t vertices = view.vertices;
    uint32_t sections = 0;
    for (uint32_t n = 0; n < count; ++n) {
        const NewLeaves& l = leaves[n];
        if (l.section >= view.sectionCount || (sections >> l.section & 1)) return "a section is named twice or is not there";
        sections |= 1u << l.section;
        if (l.vertexCount < 3 || l.vertexCount > kMaxNewVertices || l.triangleCount < 1 || l.triangleCount > kMaxNewTriangles)
            return "the new leaves' counts are out of range";
        for (uint32_t i = 0; i < l.vertexCount; ++i) {
            const Vertex& v = l.vertices[i];
            if (!inRange(v.pos, 3, 1.0e6f) || !inRange(v.normal, 3, 2.0f) || !inRange(v.tangent, 4, 2.0f) || !inRange(&v.uv[0][0], 8, 65504.0f))
                return "a new vertex holds a value out of range";
        }
        for (uint32_t t = 0; t < l.triangleCount; ++t)
            for (const uint32_t index : l.triangles[t])
                if (index >= l.vertexCount) return "a new triangle names a vertex that is not there";
        vertices += l.vertexCount;
    }
    if ((!view.wide || (view.hasDepth && !view.depthWide)) && vertices > 65536) return "16-bit indices cannot name the new vertices";
    return nullptr;
}

bool ReplaceSections(const MeshView& m, const NewLeaves* leaves, uint32_t count, const EngineMemory& memory)
{
    uint32_t newVertices = m.vertices, newIndices = m.indices;
    for (uint32_t n = 0; n < count; ++n) {
        newVertices += leaves[n].vertexCount;
        newIndices += leaves[n].triangleCount * 3;
    }
    uint8_t* const lod = m.lod;
    uint8_t* const ib = lod + kLodIndices;
    uint8_t* const db = lod + kLodDepthIndices;
    // 1. the new index arrays, complete, before anything of the mesh changes
    uint8_t* const mainIndices = GrownIndices(m, ib, m.wide, leaves, count, newIndices, memory);
    uint8_t* const depthIndices = mainIndices && m.hasDepth ? GrownIndices(m, db, m.depthWide, leaves, count, newIndices, memory) : nullptr;
    if (!mainIndices || (m.hasDepth && !depthIndices)) {
        if (mainIndices) memory.release(mainIndices);
        return false;
    }
    // 2. the vertex arrays, through the engine's own ResizeBuffer; if one does not end up as asked, all go back to the old size
    Arrays to;
    to.pos = Resize(m.pos, newVertices);
    to.tan = to.pos ? Resize(m.tan, newVertices) : nullptr;
    to.uv = to.tan ? Resize(m.uv, newVertices * m.texCoords) : nullptr;
    to.col = to.uv && m.hasColor ? Resize(m.col, newVertices) : nullptr;
    const bool grown = to.uv && (!m.hasColor || to.col);
    if (!grown) {
        Resize(m.pos, m.vertices);
        if (to.pos) Resize(m.tan, m.vertices);
        if (to.tan) Resize(m.uv, m.vertices * m.texCoords);
        if (to.uv && m.hasColor) Resize(m.col, m.vertices);
    }
    Wr<uint8_t*>(lod + kLodPositions, kPosPtr, m.pos.data(m.pos.obj));  // the arrays may have moved, either way
    Wr<uint8_t*>(lod + kLodTangentUv, kTuvTanPtr, m.tan.data(m.tan.obj));
    Wr<uint8_t*>(lod + kLodTangentUv, kTuvUvPtr, m.uv.data(m.uv.obj));
    if (m.hasColor) Wr<uint8_t*>(lod + kLodColors, kColPtr, m.col.data(m.col.obj));
    if (!grown) {
        memory.release(mainIndices);
        if (depthIndices) memory.release(depthIndices);
        return false;
    }
    for (uint32_t n = 0, first = m.vertices; n < count; first += leaves[n++].vertexCount) WriteVertices(m, leaves[n], first, to);
    Wr<uint32_t>(lod + kLodPositions, kPosCount, newVertices);
    Wr<uint32_t>(lod + kLodTangentUv, kTuvCount, newVertices);
    if (m.hasColor) Wr<uint32_t>(lod + kLodColors, kColCount, newVertices);
    // 3. the index arrays
    PutIndices(ib, mainIndices, m.wide, newIndices, memory);
    if (m.hasDepth) PutIndices(db, depthIndices, m.depthWide, newIndices, memory);
    // 4. the sections: the appended triangles and their vertex range, which must be right
    uint32_t firstVertex = m.vertices, firstIndex = m.indices;
    for (uint32_t n = 0; n < count; ++n) {
        uint8_t* const s = m.sections[leaves[n].section].at;
        Wr<uint32_t>(s, kSecFirstIndex, firstIndex);
        Wr<uint32_t>(s, kSecTriangles, leaves[n].triangleCount);
        Wr<uint32_t>(s, kSecMinVertex, firstVertex);
        Wr<uint32_t>(s, kSecMaxVertex, firstVertex + leaves[n].vertexCount - 1);
        firstVertex += leaves[n].vertexCount;
        firstIndex += leaves[n].triangleCount * 3;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------- self-test
void MeshBuffersTestFakes(bool on) { g_testFakes = on; }

uint32_t MeshBuffersTestStride(uint8_t* obj)
{
    const bool fakes = g_testFakes;
    g_testFakes = false;
    VertexArray a;
    const uint32_t stride = Recognize(obj, &a) ? 0 : a.stride;
    g_testFakes = fakes;
    return stride;
}

}  // namespace opf::leaf
