// Self-test of RayTracedLeavesFix (S-157), included by selftest.cpp after selftest_leaf_decode.h: leavestest::Run(game). No game
// data. Fake meshes with the engine's layout at the proven offsets (vertex arrays with the test's own functions and allocator), a
// root page from the decoder's page writer and a small hierarchy go through the whole hook: repaired (one and two leaf sections, 16
// and 32-bit indices), left alone, refused, out of memory at every step, the first mesh with another layout. On the mapped exe: the
// code patterns, the install (bytes put back).
#pragma once

#include "../src/render/ray_traced_leaves.h"

#include <malloc.h>

#include <array>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace leavestest {
using namespace opf::leaf;
using opf::LeavesOutcome;
using Tri = std::array<float, 9>;

template <class T> T Get(const void* p, size_t off)
{
    T v;
    memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
    return v;
}
template <class T> void Put(void* p, size_t off, T v) { memcpy(static_cast<uint8_t*>(p) + off, &v, sizeof v); }

struct Array {  // a fake TStaticMeshVertexData<T>: the engine's fields, then the test's own
    void** vtable = nullptr;
    void* vtable2 = nullptr;
    uint8_t* data = nullptr;
    int32_t num = 0, max = 0;
    uint32_t cpu = 0, stride = 0;
    bool stuck = false;  // ResizeBuffer does not grow
};

inline int g_blocks = 0, g_failAt = -1;       // engine blocks and work blocks alive; the allocation that fails (0 = the next one)
inline bool Fails() { return g_failAt >= 0 && g_failAt-- == 0; }
inline void* EngineAlloc(size_t bytes, uint32_t) { return Fails() ? nullptr : (++g_blocks, malloc(bytes)); }
inline void EngineFree(void* p) { --g_blocks; free(p); }
inline void* WorkAlloc(size_t bytes)
{
    if (Fails()) return nullptr;
    void* const p = _aligned_malloc(bytes, 16);
    if (p) { memset(p, 0xCD, bytes); ++g_blocks; }  // any content must do
    return p;
}
inline void WorkFree(void* p) { --g_blocks; _aligned_free(p); }
inline bool g_rays = true;
inline int g_asked = 0;
inline bool RayTracing() { ++g_asked; return g_rays; }

inline void Resize(void* self, uint32_t count, uint32_t)
{
    Array* const a = static_cast<Array*>(self);
    if (a->stuck && static_cast<int32_t>(count) > a->num) return;
    a->data = static_cast<uint8_t*>(realloc(a->data, static_cast<size_t>(count) * a->stride));
    a->num = a->max = static_cast<int32_t>(count);
}
inline uint32_t Stride(void* self) { return static_cast<Array*>(self)->stride; }
inline uint8_t* Data(void* self) { return static_cast<Array*>(self)->data; }
inline void* g_vtable[7] = {nullptr, reinterpret_cast<void*>(&Resize), nullptr, nullptr, reinterpret_cast<void*>(&Stride), reinterpret_cast<void*>(&Stride), reinterpret_cast<void*>(&Data)};

struct SourceSection {
    uint32_t material = 0;
    std::vector<Tri> triangles;
};
struct Source {  // a mesh as the package holds it
    std::string name = "fake";
    uint32_t inputTriangles = 0;
    float center[3] = {}, extent[3] = {};
    std::vector<SourceSection> sections;
    std::vector<uint8_t> page, nodes;
};

struct Mesh {
    uint8_t mesh[0x200] = {}, data[0x80] = {}, nanite[0xB0] = {}, lod[0x240] = {}, states[20] = {};
    uint8_t* lods[1] = {};
    std::vector<uint8_t> sections, root, nodes;
    uint32_t rootOffsets[1] = {}, vertices = 0, indices = 0;
    bool wide = false;
    Array pos, tan, uv, col;
    Mesh() = default;
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;
    ~Mesh()
    {
        for (Array* const a : {&pos, &tan, &uv, &col}) free(a->data);
        for (const size_t ib : {0x190, 0x1D0}) free(Get<uint8_t*>(lod, ib + 0x20));
    }
    const uint8_t* Section(size_t i) const { return sections.data() + i * 0x1C; }
    uint32_t Index(uint32_t i, size_t buffer = 0x190) const
    {
        const uint8_t* const at = Get<const uint8_t*>(lod, buffer + 0x20);
        return wide ? Get<uint32_t>(at, i * size_t{4}) : Get<uint16_t>(at, i * size_t{2});
    }
};

inline void MakeArray(Array* a, uint32_t stride, uint32_t count)
{
    a->vtable = g_vtable;
    a->stride = stride;
    a->num = a->max = static_cast<int32_t>(count);
    a->data = static_cast<uint8_t*>(malloc(static_cast<size_t>(count) * stride));
    for (size_t i = 0; i < static_cast<size_t>(count) * stride; ++i) a->data[i] = static_cast<uint8_t>(i * 7);
}

// The mesh as the game's loader leaves it: two uv channels as halves, 8-byte tangents, colours, a depth-only index buffer.
inline void Build(Mesh& m, const Source& s, bool wide)
{
    uint32_t triangles = 0;
    for (const SourceSection& x : s.sections) triangles += static_cast<uint32_t>(x.triangles.size());
    const uint32_t v = m.vertices = triangles * 3;
    m.indices = v;
    m.wide = wide;
    Put<uint8_t>(m.mesh, 0x184, uint8_t{0x20});
    Put<uint8_t*>(m.mesh, 0xE0, m.data);
    m.lods[0] = m.lod;
    Put<uint8_t**>(m.data, 0x00, m.lods);
    Put<int32_t>(m.data, 0x08, 1);
    Put<uint8_t*>(m.data, 0x40, m.nanite);
    for (size_t k = 0; k < 3; ++k) {
        Put<double>(m.data, 0x48 + 8 * k, s.center[k]);
        Put<double>(m.data, 0x60 + 8 * k, s.extent[k]);
    }
    // Nanite: the root page behind 16 other bytes, one page state, the hierarchy
    m.root.assign(16, 0x11);
    m.root.insert(m.root.end(), s.page.begin(), s.page.end());
    m.nodes = s.nodes;
    Put<uint32_t>(m.states, 0, 16u);
    Put<uint32_t>(m.states, 4, static_cast<uint32_t>(s.page.size()));
    const auto array = [&m](size_t at, const void* p, size_t count) {
        Put<const void*>(m.nanite, at, p);
        Put<int32_t>(m.nanite, at + 8, static_cast<int32_t>(count));
        Put<int32_t>(m.nanite, at + 12, static_cast<int32_t>(count));
    };
    array(0x00, m.root.data(), m.root.size());
    array(0x48, m.nodes.data(), m.nodes.size() / 208);
    array(0x58, m.rootOffsets, 1);
    array(0x68, m.states, 1);
    Put<int32_t>(m.nanite, 0x88, 1);
    Put<uint32_t>(m.nanite, 0x98, s.inputTriangles);
    Put<uint32_t>(m.nanite, 0x9C, s.inputTriangles / 2);
    // the LOD
    m.sections.assign(s.sections.size() * 0x1C, 0);
    Put<uint8_t*>(m.lod, 0x30, m.sections.data());
    Put<int32_t>(m.lod, 0x38, static_cast<int32_t>(s.sections.size()));
    Put<uint32_t>(m.lod, 0x54, 0x40u | 1u | 8u);
    MakeArray(&m.pos, 12, v);
    MakeArray(&m.tan, 8, v);
    MakeArray(&m.uv, 4, v * 2);
    MakeArray(&m.col, 4, v);
    uint32_t first = 0;
    for (size_t i = 0; i < s.sections.size(); ++i) {
        const uint32_t count = static_cast<uint32_t>(s.sections[i].triangles.size());
        uint8_t* const at = m.sections.data() + i * 0x1C;
        Put<uint32_t>(at, 0x00, s.sections[i].material);
        Put<uint32_t>(at, 0x04, first * 3);
        Put<uint32_t>(at, 0x08, count);
        Put<uint32_t>(at, 0x0C, first * 3);
        Put<uint32_t>(at, 0x10, count ? (first + count) * 3 - 1 : first * 3);
        if (count) memcpy(m.pos.data + first * size_t{36}, s.sections[i].triangles.data(), count * size_t{36});
        first += count;
    }
    const auto buffer = [&m](size_t at, size_t obj, size_t ptr, Array* a) {
        Put<Array*>(m.lod, at + obj, a);
        Put<uint8_t*>(m.lod, at + ptr, a->data);
    };
    buffer(0x110, 0x20, 0x28, &m.pos);
    buffer(0x88, 0x40, 0x60, &m.tan);
    buffer(0x88, 0x50, 0x68, &m.uv);
    buffer(0x150, 0x18, 0x28, &m.col);
    Put<uint32_t>(m.lod, 0x110 + 0x30, 12u);
    Put<uint32_t>(m.lod, 0x110 + 0x34, v);
    Put<uint32_t>(m.lod, 0x88 + 0x70, 8u);
    Put<uint32_t>(m.lod, 0x88 + 0x74, 4u);
    Put<uint32_t>(m.lod, 0x88 + 0x78, 2u);
    Put<uint32_t>(m.lod, 0x88 + 0x7C, v);
    Put<uint32_t>(m.lod, 0x150 + 0x30, 4u);
    Put<uint32_t>(m.lod, 0x150 + 0x34, v);
    for (const size_t ib : {0x190, 0x1D0}) {
        const size_t unit = wide ? 4 : 2;
        uint8_t* const mem = static_cast<uint8_t*>(malloc(v * unit));
        for (uint32_t i = 0; i < v; ++i) memcpy(mem + i * unit, &i, unit);
        Put<uint8_t*>(m.lod, ib + 0x20, mem);
        Put<int32_t>(m.lod, ib + 0x28, static_cast<int32_t>(v * unit));
        Put<int32_t>(m.lod, ib + 0x2C, static_cast<int32_t>(v * unit));
        Put<int32_t>(m.lod, ib + 0x38, static_cast<int32_t>(v));
        Put<uint8_t>(m.lod, ib + 0x3C, static_cast<uint8_t>(wide));
    }
}

// Every byte of the mesh, pointers and buffer contents included
inline std::vector<uint8_t> Everything(const Mesh& m)
{
    std::vector<uint8_t> all;
    const auto add = [&all](const void* p, size_t n) { all.insert(all.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
    add(m.mesh, sizeof m.mesh);
    add(m.data, sizeof m.data);
    add(m.nanite, sizeof m.nanite);
    add(m.lod, sizeof m.lod);
    add(m.states, sizeof m.states);
    add(m.sections.data(), m.sections.size());
    add(m.root.data(), m.root.size());
    add(m.nodes.data(), m.nodes.size());
    for (const Array* const a : {&m.pos, &m.tan, &m.uv, &m.col}) {
        add(a, sizeof *a);
        if (a->data && !(reinterpret_cast<uintptr_t>(a->data) & 1)) add(a->data, static_cast<size_t>(a->num) * a->stride);
    }
    for (const size_t ib : {0x190, 0x1D0}) add(Get<const uint8_t*>(m.lod, ib + 0x20), m.indices * size_t{m.wide ? 4u : 2u});
    return all;
}

// Loose leaves over a box of about 2.5 x 5 x 10 m, in `materials` sections: material 0 is the trunk. pieces: so many of the 60 leaves of a
// section are loose, the others hang on one before them.
inline Source Tree(uint32_t leafMaterials, uint32_t pieces = 60)
{
    std::mt19937 rng(157);
    std::vector<leafdecode::FakeCluster> clusters;
    for (uint32_t m = 1; m <= leafMaterials; ++m) {
        leafdecode::FakeCluster c = leafdecode::Loose(rng, pieces, 2, 0);
        for (uint32_t t = pieces; t < 60; ++t) {
            const uint32_t n = c.made;
            leafdecode::Own o = c.own[t % pieces * 3];
            for (uint32_t k = 0; k < 3; ++k) o.pos[k] = leafdecode::Below(rng, c.posBits[k]);
            c.New(o);
            c.Triangle(n - 2, n - 1, n);
        }
        for (int k = 0; k < 3; ++k) c.posStart[k] = 0;
        c.precision = 10;  // 1/4 cm
        c.Materials(60, 0, m, 0, 0);
        clusters.push_back(std::move(c));
    }
    Source s;
    s.page = leafdecode::Write(clusters, 2).bytes;
    s.inputTriangles = 100000;
    const float size[3] = {256, 512, 1024};
    for (int k = 0; k < 3; ++k) s.center[k] = s.extent[k] = size[k] / 2;
    s.sections.push_back({0, {{100, 200, 0, 140, 200, 0, 120, 200, 900}, {100, 200, 0, 100, 260, 0, 120, 200, 900}}});
    for (uint32_t m = 1; m <= leafMaterials; ++m) s.sections.push_back({m, {{10, 10, 10, 20, 10, 10, 10, 20, 10}}});
    s.nodes.assign(208, 0);
    HierarchyNode node = {};
    node.misc2[0] = 1;                       // one group: no finest boxes to fill
    node.misc0[0].minMaxError = 0x7C00u << 16;
    node.misc1[0].child = ~0u;
    memcpy(s.nodes.data(), &node, sizeof node);
    return s;
}

// The repaired mesh is what the two pure halves make of the same page, written behind the old data
inline bool RepairedRight(const Mesh& m, const Source& s, const std::vector<uint8_t>& trunkBefore, uint32_t oldVertices)
{
    const auto cut = std::make_unique<Cut>();
    const auto crown = std::make_unique<Crown>();
    std::unique_ptr<void, void (*)(void*)> work(_aligned_malloc(CrownWorkBytes(), 16), _aligned_free);
    RootPage page;
    page.bytes = s.page.data();
    page.size = static_cast<uint32_t>(s.page.size());
    page.sectionCount = static_cast<uint32_t>(s.sections.size());
    if (DecodePositions(page, cut.get()) != Why::kOk || DecodeAttributes(page, cut.get()) != Why::kOk) return false;
    uint32_t vertex = oldVertices, index = oldVertices;
    bool ok = memcmp(m.Section(0), trunkBefore.data(), 0x1C) == 0;
    for (uint32_t i = 1; ok && i < s.sections.size(); ++i) {
        std::vector<Tri> trunk;
        for (uint32_t k = 0; k < s.sections.size(); ++k)
            if (k != i) trunk.insert(trunk.end(), s.sections[k].triangles.begin(), s.sections[k].triangles.end());
        CrownInput in;
        in.cut = cut.get();
        in.material = s.sections[i].material;
        memcpy(in.center, s.center, 12);
        memcpy(in.extent, s.extent, 12);
        in.nodes = reinterpret_cast<const HierarchyNode*>(s.nodes.data());
        in.nodeCount = static_cast<uint32_t>(s.nodes.size() / 208);
        in.trunk = reinterpret_cast<const float(*)[3][3]>(trunk.data());
        in.trunkCount = static_cast<uint32_t>(trunk.size());
        if (BuildCrown(in, static_cast<CrownWork*>(work.get()), crown.get()) != Why::kOk) return false;
        const uint8_t* const at = m.Section(i);
        ok = Get<uint32_t>(at, 0) == s.sections[i].material && Get<uint32_t>(at, 4) == index && Get<uint32_t>(at, 8) == crown->triangleCount &&
             Get<uint32_t>(at, 0xC) == vertex && Get<uint32_t>(at, 0x10) == vertex + crown->vertexCount - 1;
        for (uint32_t v = 0; ok && v < crown->vertexCount; ++v) {
            const uint8_t* const color = m.col.data + (vertex + v) * size_t{4};
            const uint8_t* const rgba = crown->vertices[v].rgba;
            ok = memcmp(m.pos.data + (vertex + v) * size_t{12}, crown->vertices[v].pos, 12) == 0 && color[0] == rgba[2] && color[1] == rgba[1] &&
                 color[2] == rgba[0] && color[3] == rgba[3] && Get<uint16_t>(m.uv.data, (vertex + v) * size_t{8}) == ToHalf(crown->vertices[v].uv[0][0]) &&
                 Get<uint16_t>(m.uv.data, (vertex + v) * size_t{8} + 6) == ToHalf(crown->vertices[v].uv[1][1]);
        }
        for (uint32_t t = 0; ok && t < crown->triangleCount * 3; ++t)
            ok = m.Index(index + t) == vertex + crown->indices[t / 3][t % 3] && m.Index(index + t, 0x1D0) == m.Index(index + t);
        vertex += crown->vertexCount;
        index += crown->triangleCount * 3;
    }
    for (uint32_t i = 0; ok && i < oldVertices; ++i) ok = m.Index(i) == i;
    for (const size_t ib : {0x190, 0x1D0}) ok = ok && Get<int32_t>(m.lod, ib + 0x38) == static_cast<int32_t>(index);
    ok = ok && m.pos.num == static_cast<int32_t>(vertex) && m.tan.num == m.pos.num && m.col.num == m.pos.num && m.uv.num == 2 * m.pos.num &&
         Get<uint32_t>(m.lod, 0x110 + 0x34) == vertex && Get<uint32_t>(m.lod, 0x88 + 0x7C) == vertex && Get<uint32_t>(m.lod, 0x150 + 0x34) == vertex &&
         Get<uint8_t*>(m.lod, 0x110 + 0x28) == m.pos.data && Get<uint8_t*>(m.lod, 0x88 + 0x60) == m.tan.data && Get<uint8_t*>(m.lod, 0x88 + 0x68) == m.uv.data &&
         Get<uint8_t*>(m.lod, 0x150 + 0x28) == m.col.data;
    return ok;
}

inline const opf::LeavesTestHooks kHooks = {{&EngineAlloc, &EngineFree}, &RayTracing, &WorkAlloc, &WorkFree, nullptr, GetCurrentThreadId()};
inline void Fresh()
{
    opf::RayTracedLeavesTestReset(&kHooks);
    g_blocks = 0;
    g_failAt = -1;
    g_rays = true;
}
// Visits the mesh; it must come out with this outcome and not one byte changed.
inline bool Untouched(Mesh& m, LeavesOutcome want)
{
    const std::vector<uint8_t> before = Everything(m);
    const int blocks = g_blocks;
    const LeavesOutcome got = opf::RayTracedLeavesTestVisit(m.mesh);
    const bool same = Everything(m) == before && g_blocks == blocks;
    if (got != want || !same) printf("    leaves: outcome %d, expected %d%s\n", static_cast<int>(got), static_cast<int>(want), same ? "" : ", mesh or memory changed");
    return got == want && same;
}

inline void Fakes()
{
    const Source one = Tree(1), two = Tree(2);
    for (int form = 0; form < 4; ++form) {
        const Source& s = form & 1 ? two : one;
        Fresh();
        Mesh m;
        Build(m, s, (form & 2) != 0);
        const uint32_t before = m.vertices;
        const std::vector<uint8_t> trunk(m.Section(0), m.Section(0) + 0x1C);
        const LeavesOutcome got = opf::RayTracedLeavesTestVisit(m.mesh);
        const bool ok = got == LeavesOutcome::kRepaired && g_blocks == 0 && RepairedRight(m, s, trunk, before);
        if (!ok) printf("    leaves: form %d outcome %d blocks %d\n", form, static_cast<int>(got), g_blocks);
        static constexpr const char* const kNames[4] = {"leaves: one leaf section, 16-bit indices: repaired with the crown of its own root page, old data kept",
                                                        "leaves: two leaf sections in one mesh, 16-bit indices: each gets its own crown", "leaves: one leaf section, 32-bit indices",
                                                        "leaves: two leaf sections, 32-bit indices"};
        Check(ok, kNames[form]);
    }
    {
        Mesh m;
        Build(m, two, false);
        bool ok = true;
        int failures = 0;
        for (int i = 0; i < 8; ++i) {
            Fresh();
            g_failAt = i;
            const std::vector<uint8_t> before = Everything(m);
            const LeavesOutcome got = opf::RayTracedLeavesTestVisit(m.mesh);
            if (g_failAt >= 0) {  // more allocations asked for than there are: this one went through
                ok = ok && got == LeavesOutcome::kRepaired;
                break;
            }
            ++failures;
            ok = ok && got == LeavesOutcome::kRefused && Everything(m) == before && g_blocks == 0;
        }
        Check(ok && failures == 4, "leaves: each of the four allocations failing leaves the mesh as it was to the byte, and nothing leaks");
    }
    {
        Fresh();
        Mesh m;
        Build(m, one, false);
        m.uv.stuck = true;
        const uint32_t v = m.vertices;
        const bool ok = opf::RayTracedLeavesTestVisit(m.mesh) == LeavesOutcome::kRefused && g_blocks == 0 && m.pos.num == static_cast<int32_t>(v) &&
                        m.tan.num == m.pos.num && m.col.num == m.pos.num && Get<uint32_t>(m.lod, 0x110 + 0x34) == v && Get<uint32_t>(m.Section(1), 8) == 1 &&
                        Get<int32_t>(m.lod, 0x190 + 0x38) == static_cast<int32_t>(v) && opf::RayTracedLeavesTestCount("its arrays did not grow as asked") == 1;
        Check(ok, "leaves: a vertex array that does not grow: everything goes back to the old size");
    }
    {
        Fresh();
        Mesh m;
        Build(m, one, false);
        g_rays = false;
        g_asked = 0;
        bool ok = Untouched(m, LeavesOutcome::kOff) && Untouched(m, LeavesOutcome::kOff) && g_asked == 2;
        g_rays = true;
        uint8_t archive[0x30] = {};
        const std::vector<uint8_t> before = Everything(m);
        opf::RayTracedLeavesTestHook(m.mesh, archive);  // saving
        opf::RayTracedLeavesTestHook(nullptr, archive);
        ok = ok && Everything(m) == before && g_asked == 2;
        archive[0x28] = 1;
        opf::RayTracedLeavesTestHook(m.mesh, archive);
        ok = ok && g_asked == 3 && m.pos.num > static_cast<int32_t>(m.vertices);
        Check(ok, "leaves: asked for each mesh whether ray tracing is on; nothing without it or for a saving archive");
    }
    {
        // both sides of what makes a mesh one of these
        const auto left = [&](const char* what, LeavesOutcome want, auto change) {
            Fresh();
            Source s = one;
            change(s);
            Mesh m;
            Build(m, s, false);
            const bool ok = Untouched(m, want);
            if (!ok) printf("    leaves: %s\n", what);
            return ok;
        };
        bool ok = left("as many triangles as it should have", LeavesOutcome::kOrdinary, [](Source& s) { s.inputTriangles = 300; });
        ok = left("no Nanite data", LeavesOutcome::kOrdinary, [](Source& s) { s.inputTriangles = 0; }) && ok;
        ok = left("its leaves are still there", LeavesOutcome::kHealthy, [](Source& s) { s.sections[1].triangles[0] = {0, 0, 0, 2000, 0, 0, 0, 2000, 0}; }) && ok;
        ok = left("its leaf section has no triangles", LeavesOutcome::kHealthy, [](Source& s) { s.sections[1].triangles.clear(); }) && ok;
        ok = left("bounds of zero size", LeavesOutcome::kRefused, [](Source& s) { s.extent[1] = 0; }) && ok;
        ok = left("bounds that are no number", LeavesOutcome::kRefused, [](Source& s) { s.center[2] = std::numeric_limits<float>::quiet_NaN(); }) && ok;
        ok = left("bounds far from the mesh", LeavesOutcome::kRefused, [](Source& s) { s.center[0] = 5000; }) && ok;
        ok = left("a page cut short", LeavesOutcome::kRefused, [](Source& s) { s.page.resize(s.page.size() / 2); }) && ok;
        ok = left("two sections with the material of its leaves", LeavesOutcome::kRefused, [](Source& s) { s.sections.push_back(s.sections[1]); }) && ok;
        ok = left("a material index past the sections", LeavesOutcome::kRefused, [](Source& s) { s.sections[0].material = 2; }) && ok;
        Fresh();
        Mesh m;
        Build(m, one, false);
        Put<uint8_t>(m.mesh, 0x184, uint8_t{0});
        ok = Untouched(m, LeavesOutcome::kOrdinary) && ok;
        Check(ok, "leaves: healthy meshes, other meshes and unusable ones stay as they are");
    }
    {
        // Too few loose pieces: seen from the page's head alone, but only once a mesh has shown that the memory looks as expected
        const Source loose = Tree(1, 18), joined = Tree(1, 17);  // 60 leaves: 0.3 and 0.283 pieces a leaf
        bool ok = true;
        for (const bool proven : {false, true}) {
            Fresh();
            Mesh good, atLimit, under, broken;
            Build(good, one, false);
            Build(atLimit, loose, false);
            Build(under, joined, false);
            Build(broken, joined, false);
            Put<uint32_t>(broken.lod, 0x110 + 0x30, 16);  // a fault in a part that is then not looked at
            if (proven) ok = opf::RayTracedLeavesTestVisit(good.mesh) == LeavesOutcome::kRepaired && ok;
            ok = Untouched(under, LeavesOutcome::kHealthy) && opf::RayTracedLeavesTestCounted().glanced == (proven ? 1u : 0u) && ok;
            if (proven) {
                g_failAt = 0;                             // it asks for no memory
                ok = Untouched(broken, LeavesOutcome::kHealthy) && opf::RayTracedLeavesTestCounted().glanced == 2 && g_failAt == 0 && ok;
                g_failAt = -1;
            }
            ok = opf::RayTracedLeavesTestVisit(atLimit.mesh) == LeavesOutcome::kRepaired && opf::RayTracedLeavesTestCounted().glanced == (proven ? 2u : 0u) && ok;
        }
        Fresh();
        Mesh broken;
        Build(broken, joined, false);
        Put<uint32_t>(broken.lod, 0x110 + 0x30, 16);
        ok = Untouched(broken, LeavesOutcome::kOff) && opf::RayTracedLeavesTestTurnedOff() && ok;
        Check(ok, "leaves: 18 loose pieces of 60 leaves: repaired; 17: seen at a glance, without memory or buffers; the first mesh is checked in full even so");
    }
    {
        // More than three materials in a cluster: a count of its own, never "left alone", never a reason to turn the fix off
        leafdecode::FakeCluster a, b;
        std::mt19937 rng(3);
        a = leafdecode::Loose(rng, 60, 2, 0);
        b = a;
        a.Materials(20, 20, 0, 1, 2);
        b.materialBits = 0xFE000000u;
        Source three = Tree(2), four = three;
        three.page = leafdecode::Write({a}, 2).bytes;
        four.page = leafdecode::Write({a, b}, 2).bytes;
        bool ok = true;
        for (const bool proven : {false, true}) {
            Fresh();
            Mesh good, m, n;
            Build(good, one, false);
            Build(m, four, false);
            Build(n, three, false);
            if (proven) opf::RayTracedLeavesTestVisit(good.mesh);
            ok = Untouched(m, LeavesOutcome::kNotRead) && opf::RayTracedLeavesTestCounted().many == 1 && !opf::RayTracedLeavesTestTurnedOff() &&
                 opf::RayTracedLeavesTestCount(WhyText(Why::kMaterial)) == 0 && ok;
            const LeavesOutcome got = opf::RayTracedLeavesTestVisit(n.mesh);
            ok = got != LeavesOutcome::kNotRead && got != LeavesOutcome::kOff && opf::RayTracedLeavesTestCounted().many == 1 && ok;
        }
        Check(ok, "leaves: three materials in a cluster are read; with more the mesh is counted by itself and stays as it is");
    }
    {
        // The time is kept apart for the game thread and the others
        Fresh();
        uint8_t archive[0x30] = {};
        archive[0x28] = 1;
        Mesh here, there;
        Build(here, one, false);
        Build(there, one, false);
        opf::RayTracedLeavesTestHook(here.mesh, archive);
        const opf::LeavesTestCounts first = opf::RayTracedLeavesTestCounted();
        std::thread([&] { opf::RayTracedLeavesTestHook(there.mesh, archive); }).join();
        const opf::LeavesTestCounts both = opf::RayTracedLeavesTestCounted();
        Check(first.onGameThread == 1 && first.elsewhere == 0 && first.longestOnGameThread > 0 && both.onGameThread == 1 && both.elsewhere == 1 && both.longestElsewhere > 0 &&
                  both.longestOnGameThread == first.longestOnGameThread,
              "leaves: calls and their time are counted for the game thread and for the other threads");
    }
    {
        // "Allow CPU Access": set on all arrays of a mesh; each alone must do, and a healthy mesh with it is just healthy
        bool ok = true;
        for (int i = 0; i < 6; ++i) {
            Fresh();
            Mesh m;
            Build(m, one, false);
            Array* const arrays[4] = {&m.pos, &m.tan, &m.uv, &m.col};
            if (i < 4) arrays[i]->cpu = 1;
            else Put<uint8_t>(m.lod, (i == 4 ? 0x190 : 0x1D0) + 0x30, uint8_t{1});
            ok = Untouched(m, LeavesOutcome::kRefused) && !opf::RayTracedLeavesTestTurnedOff() &&
                 opf::RayTracedLeavesTestCount("its data is also kept for the processor, where other code may count on the old triangles") == 1 && ok;
        }
        Fresh();
        Source s = one;
        s.sections[1].triangles[0] = {0, 0, 0, 2000, 0, 0, 0, 2000, 0};
        Mesh m;
        Build(m, s, false);
        m.pos.cpu = 1;
        ok = Untouched(m, LeavesOutcome::kHealthy) && ok;
        Check(ok, "leaves: a mesh whose data the processor keeps is left alone, whichever array says so");
    }
    {
        // numbers that contradict the layout: as the first mesh each turns the fix off, later each only leaves that mesh alone
        struct Fault {
            const char* what;
            void (*make)(Mesh&);
        };
        static constexpr Fault kFaults[] = {
            {"root data shorter than the page", [](Mesh& m) { Put<int32_t>(m.nanite, 8, 100); }},
            {"root data without a pointer", [](Mesh& m) { Put<uint64_t>(m.nanite, 0, 0); }},
            {"more root data than its array holds", [](Mesh& m) { Put<int32_t>(m.nanite, 12, 1); }},
            {"unreadable page states", [](Mesh& m) { Put<uint64_t>(m.nanite, 0x68, 0x10000); }},
            {"no page states", [](Mesh& m) { Put<int32_t>(m.nanite, 0x70, 0); }},
            {"no root pages", [](Mesh& m) { Put<int32_t>(m.nanite, 0x88, 0); }},
            {"more root pages than pages", [](Mesh& m) { Put<int32_t>(m.nanite, 0x88, 2); }},
            {"a page over 64 KB", [](Mesh& m) { Put<uint32_t>(m.states, 4, 65537); }},
            {"a page offset near 4 GB", [](Mesh& m) { Put<uint32_t>(m.states, 0, 0xFFFFFFF0u); }},
            {"a page without its mark", [](Mesh& m) { m.root[16] ^= 1; }},
            {"no hierarchy", [](Mesh& m) { Put<int32_t>(m.nanite, 0x50, 0); }},
            {"unreadable hierarchy", [](Mesh& m) { Put<uint64_t>(m.nanite, 0x48, 0x10000); }},
            {"hierarchy root past its end", [](Mesh& m) { m.rootOffsets[0] = 1; }},
            {"unused first node", [](Mesh& m) { Put<uint32_t>(m.nodes.data(), 0xC0, 0); }},
            {"a child past the hierarchy's end", [](Mesh& m) { Put<uint32_t>(m.nodes.data(), 0xC4, ~0u); Put<uint32_t>(m.nodes.data(), 0x80 + 16 + 12, 1); }},
            {"nine LODs", [](Mesh& m) { Put<int32_t>(m.data, 8, 9); }},
            {"a position stride of 16", [](Mesh& m) { Put<uint32_t>(m.lod, 0x110 + 0x30, 16); }},
            {"a section's vertex range past the vertices", [](Mesh& m) { Put<uint32_t>(m.sections.data(), 0x10, m.vertices); }},
            {"an index past the vertices", [](Mesh& m) { Put<uint16_t>(Get<uint8_t*>(m.lod, 0x190 + 0x20), 2, uint16_t{60000}); }},
        };
        bool first = true, later = true;
        for (const Fault& f : kFaults) {
            for (const bool proven : {false, true}) {
                Fresh();
                Mesh good, m;
                Build(good, one, false);
                Build(m, one, false);
                f.make(m);
                if (proven) opf::RayTracedLeavesTestVisit(good.mesh);
                const bool ok = Untouched(m, proven ? LeavesOutcome::kRefused : LeavesOutcome::kOff) && opf::RayTracedLeavesTestTurnedOff() == !proven &&
                                (proven || Untouched(good, LeavesOutcome::kOff));
                if (!ok) printf("    leaves: %s, %s\n", f.what, proven ? "after a good mesh" : "first mesh");
                (proven ? later : first) = (proven ? later : first) && ok;
            }
        }
        Check(first, "leaves: a first mesh with another layout (19 ways) turns the fix off, the next good mesh is not touched");
        Check(later, "leaves: the same after a good mesh: only that mesh is left alone");
    }
    {
        Fresh();
        Source s = one;
        s.nodes.assign(208 * 3, 0);
        HierarchyNode node = {};
        node.misc2[0] = 1;
        for (size_t i = 0; i < 3; ++i) memcpy(s.nodes.data() + i * 208, &node, sizeof node);
        Mesh m;
        Build(m, s, false);
        Put<int32_t>(m.nanite, 0x88, 2);
        uint8_t states[40];
        memcpy(states, m.states, 20);
        memcpy(states + 20, m.states, 20);
        Put<const void*>(m.nanite, 0x68, states);
        Put<int32_t>(m.nanite, 0x70, 2);
        Put<int32_t>(m.nanite, 0x74, 2);
        Check(Untouched(m, LeavesOutcome::kRefused) && !opf::RayTracedLeavesTestTurnedOff(), "leaves: a mesh with two root pages is left alone, the fix stays on");
    }
    opf::RayTracedLeavesTestReset(nullptr);
}


inline void OnTheExe(const opf::GameModule& game)
{
    if (game.timeDateStamp != 0xF19077A4u) return;
    const uint8_t* allowed = nullptr;
    const char* why = opf::RayTracedLeavesTestProve(game, &allowed);
    const bool found = !why && allowed == game.base + 0x26E2FC0;
    if (why) printf("    leaves: %s\n", why);
    Check(found, "leaves: the exe's code shows the memory layout; IsRayTracingAllowed found");
    if (!found) return;
    // one byte of that code another one: the hierarchy's element size, an LOD buffer's offset, the half size of the bounds
    bool refused = true;
    for (const uint32_t rva : {0x35B0910u + 24, 0x37554DDu + 3, 0x375AE7Fu + 3, 0x3755625u + 24}) {
        uint8_t* const at = game.base + rva;
        DWORD old;
        VirtualProtect(at, 1, PAGE_EXECUTE_READWRITE, &old);
        *at ^= 0x40;
        refused = opf::RayTracedLeavesTestProve(game, &allowed) != nullptr && refused;
        *at ^= 0x40;
        VirtualProtect(at, 1, old, &old);
    }
    Check(refused && !opf::RayTracedLeavesTestProve(game, &allowed), "leaves: code that uses other offsets is refused");

    uint8_t* const site = game.base + 0x375B45F;
    const uint8_t want[7] = {0x81, 0x7F, 0x40, 0xEB, 0x00, 0x00, 0x00};
    uint8_t saved[7] = {};
    const bool off = memcmp(site, want, 7) == 0 && !opf::RayTracedLeavesTestPatched(saved);
    Check(off, "leaves: nothing is patched before RayTracedLeavesFix is installed");
    const bool late = !opf::InstallRayTracedLeaves(false, nullptr) && memcmp(site, want, 7) == 0;
    const bool installed = opf::InstallRayTracedLeaves(true, nullptr);
    uint8_t* const patched = opf::RayTracedLeavesTestPatched(saved);
    bool ok = late && installed && patched == site && memcmp(saved, want, 7) == 0 && site[0] == 0xE8 && site[5] == 0x90 && site[6] == 0x90;
    if (ok) {
        const uint8_t* const stub = site + 5 + Get<int32_t>(site, 1);
        ok = memcmp(stub + 20, want, 7) == 0 && stub[27] == 0xC3 && Get<uint64_t>(stub, 32) != 0;
    }
    Check(ok, "leaves: installed at start-up only: the instruction after the render data is read calls the stub, which ends with that instruction");
    if (patched) {
        DWORD old;
        VirtualProtect(patched, 7, PAGE_EXECUTE_READWRITE, &old);
        memcpy(patched, saved, 7);
        VirtualProtect(patched, 7, old, &old);
    }
}

inline void Run(const opf::GameModule& game)
{
    Fakes();
    OnTheExe(game);
}

}  // namespace leavestest
