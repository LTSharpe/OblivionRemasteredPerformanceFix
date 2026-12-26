// Self-test of leaf_decode.cpp (RayTracedLeavesFix, S-157), included by selftest.cpp: call leafdecode::Run(). No game data and no
// game exe: a small writer makes Nanite pages (bit-packed positions and attributes, copied vertices, strips, materials), the
// decoder has to give back what went in. Then pages with one thing wrong each, every shorter length of a page and random damage:
// all lie directly in front of memory nobody may read, so one byte too far ends the test. Then the rule's limits T1 to T4 from
// both sides, and the pieces. The comparison with the offline scripts on real meshes is done in the lab.
#pragma once

#include "../src/render/leaf_repair.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace leafdecode {
using namespace opf::leaf;

// `size` bytes that end where unreadable memory begins
struct Guarded {
    static constexpr size_t kSpan = 0x20000;
    uint8_t* base = static_cast<uint8_t*>(VirtualAlloc(nullptr, kSpan + 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Guarded()
    {
        DWORD old;
        if (base) VirtualProtect(base + kSpan, 0x1000, PAGE_NOACCESS, &old);
    }
    ~Guarded() { if (base) VirtualFree(base, 0, MEM_RELEASE); }
    Guarded(const Guarded&) = delete;
    Guarded& operator=(const Guarded&) = delete;
    const uint8_t* Put(const uint8_t* bytes, size_t size) const { return static_cast<const uint8_t*>(memcpy(base + kSpan - size, bytes, size)); }
};

// ---- the writer ----
struct Own {  // a vertex with data of its own, as stored: before the offsets of its cluster are added
    uint32_t pos[3] = {}, normal[2] = {}, color[4] = {}, uv[4][2] = {};
};
struct Vert {
    bool copy = false;
    uint32_t cluster = 0, own = 0;  // copy: from there; else own = place in FakeCluster::own
};
struct UvRange { int32_t min[2] = {}; uint32_t gapStart[2] = {}, gap[2] = {}; int32_t precision = 0; };
struct FakeCluster {
    std::vector<Vert> verts;
    std::vector<Own> own;
    uint32_t masks[4][3] = {};      // starts, left, uses an old vertex
    std::vector<uint32_t> old;      // 5 bits each
    uint32_t oldBefore = 0, newBefore = 0, triangles = 0;
    uint32_t materialBits = 0;      // all triangles material 0 unless Materials() is used
    int32_t posStart[3] = {};
    uint32_t posBits[3] = {10, 11, 12}, precision = 12;  // 12 = 2^-4 cm
    uint32_t normalBits = 8, tangentBits = 0, colorMode = 0, colorBits[4] = {}, colorMin[4] = {};
    uint32_t uvBits[4][2] = {}, uvs = 0, flags = 1;
    int32_t statedBits = -1;
    UvRange uv[4];

    void New(const Own& o)
    {
        verts.push_back({false, 0, static_cast<uint32_t>(own.size())});
        own.push_back(o);
    }
    void Copy(uint32_t cluster, uint32_t ownVertex) { verts.push_back({true, cluster, ownVertex}); }
    void Materials(uint32_t first, uint32_t second, uint32_t a, uint32_t b, uint32_t c) { materialBits = a | b << 6 | c << 12 | (first - 1) << 18 | second << 25; }
    void Begin()  // at a triangle that begins a group of 32: note the counts
    {
        const uint32_t word = triangles >> 5;
        if ((triangles & 31) || !word) return;
        oldBefore |= static_cast<uint32_t>(old.size()) << (10 * word - 10);
        newBefore |= made << (10 * word - 10);
    }
    uint32_t made = 0;
    // a triangle as a strip of its own; its old corners must come first
    void Triangle(uint32_t a, uint32_t b, uint32_t c)
    {
        Begin();
        uint32_t count = 0;
        const uint32_t base = made - 1;
        for (const uint32_t v : {a, b, c})
            if (v < base + 1) { old.push_back(base - v); ++count; }
            else ++made;
        const uint32_t word = triangles >> 5, bit = triangles & 31;
        masks[word][0] |= 1u << bit;
        masks[word][1] |= (count >> 1) << bit;
        masks[word][2] |= (count & 1) << bit;
        ++triangles;
        materialBits = (triangles - 1) << 18;
    }
};
struct FakePage {
    std::vector<uint8_t> bytes;
    size_t body = 0, packed = 0, ranges = 0, strips = 0, masks = 0, copies = 0, clusterMap = 0, clusters = 0;
    size_t Row(size_t cluster, size_t row, size_t word) const { return packed + 16 * (cluster + clusters * row) + 4 * word; }
    size_t Head(size_t cluster, size_t word) const { return body + 32 + 32 * cluster + 4 * word; }
    uint32_t Get(size_t at) const { uint32_t v; memcpy(&v, &bytes[at], 4); return v; }
    void Set(size_t at, uint32_t v) { memcpy(&bytes[at], &v, 4); }
};

struct BitWriter {
    std::vector<uint8_t>& out;
    uint32_t used = 0;
    void Put(uint32_t v, uint32_t count)
    {
        for (uint32_t i = 0; i < count; ++i, ++used) {
            if (!(used & 7)) out.push_back(0);
            out.back() |= static_cast<uint8_t>((v >> i & 1) << (used & 7));
        }
    }
    void Align() { used = (used + 7) & ~7u; }
};

inline FakePage Write(const std::vector<FakeCluster>& clusters, uint32_t uvChannels)
{
    FakePage p;
    const uint32_t n = static_cast<uint32_t>(clusters.size());
    p.clusters = n;
    const auto U16 = [&](uint32_t v) { p.bytes.push_back(static_cast<uint8_t>(v)); p.bytes.push_back(static_cast<uint8_t>(v >> 8)); };
    U16(0x464E); U16(n); U16(2); U16(1);        // two and one entries in the lists for streaming
    p.bytes.resize(8 + 2 * 16 + 8, 0xEE);
    p.body = p.bytes.size();
    const size_t rows = 1 + 7 * n + 2 * uvChannels * n;
    p.packed = p.body + 32 + 32 * n + 16;
    p.ranges = p.packed + 7 * 16 * n;
    p.bytes.resize(p.ranges + 32 * uvChannels * n);
    uint32_t copies = 0;
    for (const FakeCluster& c : clusters) for (const Vert& v : c.verts) copies += v.copy;
    const auto Here = [&] { return static_cast<uint32_t>(p.bytes.size() - p.body); };
    const auto Dword = [&](uint32_t v) { p.bytes.resize(p.bytes.size() + 4); p.Set(p.bytes.size() - 4, v); };

    p.Set(p.body + 4, n);
    p.Set(p.body + 8, static_cast<uint32_t>(rows));
    p.Set(p.body + 12, uvChannels);
    p.Set(p.body + 16, copies);
    p.Set(p.body + 20, static_cast<uint32_t>(p.ranges - p.body));
    p.Set(p.packed - 16, n);
    for (uint32_t i = 0; i < n; ++i) {           // the old vertices of the triangles
        p.Set(p.Head(i, 0), Here());
        BitWriter w{p.bytes};
        for (const uint32_t v : clusters[i].old) w.Put(v, 5);
    }
    p.strips = p.bytes.size();
    p.Set(p.body + 24, Here());
    for (const FakeCluster& c : clusters) for (const auto& word : c.masks) for (const uint32_t v : word) Dword(v);
    p.masks = p.bytes.size();
    p.Set(p.body + 28, Here());
    for (const FakeCluster& c : clusters) {
        uint32_t mask[8] = {};
        for (size_t v = 0; v < c.verts.size(); ++v) if (c.verts[v].copy) mask[v >> 5] |= 1u << (v & 31);
        for (const uint32_t v : mask) Dword(v);
    }
    p.clusterMap = p.bytes.size();               // one list for all: entry i = cluster i
    for (uint32_t i = 0; i < n; ++i) { Dword(i); p.Set(p.Head(i, 1), static_cast<uint32_t>(p.clusterMap - p.body)); }
    p.copies = p.bytes.size();
    std::vector<uint8_t> second;
    for (uint32_t i = 0; i < n; ++i) {
        p.Set(p.Head(i, 2), Here());
        for (const Vert& v : clusters[i].verts) if (v.copy) { p.bytes.push_back(static_cast<uint8_t>(v.cluster)); second.push_back(static_cast<uint8_t>(v.own)); }
    }
    p.bytes.insert(p.bytes.end(), second.begin(), second.end());
    for (uint32_t i = 0; i < n; ++i) {
        const FakeCluster& c = clusters[i];
        p.Set(p.Head(i, 3), Here());
        BitWriter w{p.bytes};
        for (const Own& o : c.own) { for (int k = 0; k < 3; ++k) w.Put(o.pos[k], c.posBits[k]); w.Align(); }
    }
    for (uint32_t i = 0; i < n; ++i) {           // the attributes come last: their last byte is the page's
        const FakeCluster& c = clusters[i];
        p.Set(p.Head(i, 4), Here());
        BitWriter w{p.bytes};
        uint32_t bits = 0;
        for (const Own& o : c.own) {
            const uint32_t from = w.used;
            w.Put(o.normal[0], c.normalBits); w.Put(o.normal[1], c.normalBits);
            w.Put(0x5A5A, c.tangentBits);
            for (int k = 0; k < 4; ++k) w.Put(o.color[k], c.colorBits[k]);
            for (uint32_t ch = 0; ch < uvChannels; ++ch) for (int k = 0; k < 2; ++k) w.Put(o.uv[ch][k], c.uvBits[ch][k]);
            bits = w.used - from;
            w.Align();
        }
        p.Set(p.Head(i, 5), static_cast<uint32_t>(c.verts.size() - c.own.size()));
        p.Set(p.Head(i, 6), c.oldBefore);
        p.Set(p.Head(i, 7), c.newBefore);
        p.Set(p.Row(i, 0, 0), static_cast<uint32_t>(c.verts.size()));
        p.Set(p.Row(i, 0, 1), c.triangles);
        uint32_t packed = 0, uvWidths = 0;
        for (int k = 0; k < 4; ++k) packed |= c.colorMin[k] << (8 * k);
        p.Set(p.Row(i, 0, 2), packed);
        p.Set(p.Row(i, 0, 3), c.colorBits[0] | c.colorBits[1] << 4 | c.colorBits[2] << 8 | c.colorBits[3] << 12);
        for (int k = 0; k < 3; ++k) p.Set(p.Row(i, 1, k), static_cast<uint32_t>(c.posStart[k]));
        p.Set(p.Row(i, 1, 3), c.precision << 4 | c.posBits[0] << 9 | c.posBits[1] << 14 | c.posBits[2] << 19 | c.normalBits << 24 |
                                  (c.tangentBits ? c.tangentBits - 1 : 0) << 28);
        p.Set(p.Row(i, 4, 3), c.flags);
        p.Set(p.Row(i, 5, 0), (c.statedBits >= 0 ? static_cast<uint32_t>(c.statedBits) : bits) << 22);
        p.Set(p.Row(i, 5, 1), (c.tangentBits ? 1u : 0u) << 22 | c.uvs << 23 | c.colorMode << 26);
        for (uint32_t ch = 0; ch < 4; ++ch) uvWidths |= (c.uvBits[ch][0] | c.uvBits[ch][1] << 4) << (8 * ch);
        p.Set(p.Row(i, 5, 2), uvWidths);
        p.Set(p.Row(i, 5, 3), c.materialBits);
        for (uint32_t ch = 0; ch < uvChannels; ++ch) memcpy(&p.bytes[p.ranges + 32 * (i * uvChannels + ch)], &c.uv[ch], sizeof(UvRange));
    }
    return p;
}

inline uint32_t Below(std::mt19937& rng, uint32_t bits) { return bits ? rng() & ((1u << bits) - 1) : 0; }

// A cluster of loose triangles with random contents in the given widths
inline FakeCluster Loose(std::mt19937& rng, uint32_t triangles, uint32_t uvChannels, uint32_t colorMode, uint32_t uvWidth = 9)
{
    FakeCluster c;
    c.colorMode = colorMode;
    c.uvs = uvChannels;
    for (int k = 0; k < 3; ++k) c.posStart[k] = static_cast<int32_t>(rng() % 20000) - 10000;
    for (int k = 0; k < 4; ++k) {
        c.colorMin[k] = colorMode ? 20 * k + 3 : 255;
        c.colorBits[k] = colorMode == 2 ? 7u - k : 0u;
    }
    for (uint32_t ch = 0; ch < uvChannels; ++ch) {
        c.uv[ch].precision = 10 + static_cast<int32_t>(ch);
        for (int k = 0; k < 2; ++k) {
            c.uvBits[ch][k] = uvWidth - (ch + k) % 2;
            c.uv[ch].min[k] = -300 + 100 * k;
            c.uv[ch].gapStart[k] = (1u << c.uvBits[ch][k]) / 2;
            c.uv[ch].gap[k] = 1000 + ch;
        }
    }
    for (uint32_t t = 0; t < triangles; ++t) {
        for (int i = 0; i < 3; ++i) {
            Own o;
            for (int k = 0; k < 3; ++k) o.pos[k] = Below(rng, c.posBits[k]);
            for (int k = 0; k < 2; ++k) o.normal[k] = Below(rng, c.normalBits);
            for (int k = 0; k < 4; ++k) o.color[k] = Below(rng, c.colorBits[k]);
            for (uint32_t ch = 0; ch < uvChannels; ++ch) for (int k = 0; k < 2; ++k) o.uv[ch][k] = Below(rng, c.uvBits[ch][k]);
            c.New(o);
        }
        c.Triangle(3 * t, 3 * t + 1, 3 * t + 2);
    }
    return c;
}

// What vertex v of a cluster must come out as (without its tangent)
inline Vertex Expected(const std::vector<FakeCluster>& clusters, uint32_t cluster, uint32_t v)
{
    const Vert& at = clusters[cluster].verts[v];
    const FakeCluster& c = clusters[at.copy ? at.cluster : cluster];
    const Own& o = c.own[at.own];
    Vertex e = {};
    for (int k = 0; k < 3; ++k) e.pos[k] = static_cast<float>(std::ldexp(static_cast<double>(c.posStart[k]) + o.pos[k], 8 - static_cast<int>(c.precision)));
    const double full = c.normalBits ? (1u << c.normalBits) - 1.0 : 1.0;
    double x = c.normalBits ? o.normal[0] * 2.0 / full - 1.0 : 0.0, y = c.normalBits ? o.normal[1] * 2.0 / full - 1.0 : 0.0;
    const double z = 1.0 - std::fabs(x) - std::fabs(y);
    if (z < 0.0) {  // the lower half of the octahedron lies in the corners of the square
        const double fx = (1.0 - std::fabs(y)) * (x >= 0.0 ? 1.0 : -1.0), fy = (1.0 - std::fabs(x)) * (y >= 0.0 ? 1.0 : -1.0);
        x = fx;
        y = fy;
    }
    const double length = std::sqrt(x * x + y * y + z * z);
    e.normal[0] = static_cast<float>(x / length);
    e.normal[1] = static_cast<float>(y / length);
    e.normal[2] = static_cast<float>(z / length);
    for (int k = 0; k < 4; ++k) e.rgba[k] = c.colorMode ? static_cast<uint8_t>(c.colorMin[k] + o.color[k]) : uint8_t{255};
    for (uint32_t ch = 0; ch < c.uvs; ++ch)
        for (int k = 0; k < 2; ++k) {
            const UvRange& r = c.uv[ch];
            const double u = o.uv[ch][k] > r.gapStart[k] ? static_cast<double>(o.uv[ch][k]) + r.gap[k] : o.uv[ch][k];
            e.uv[ch][k] = static_cast<float>(std::ldexp(u + r.min[k], -r.precision));
        }
    return e;
}

struct Decoded {
    Why positions = Why::kOk, attributes = Why::kOk;
    bool Ok() const { return positions == Why::kOk && attributes == Why::kOk; }
    bool Is(Why why) const { return positions == why || (positions == Why::kOk && attributes == why); }
};
inline Decoded Decode(const Guarded& memory, const uint8_t* bytes, size_t size, Cut* cut, uint32_t sections = 3)
{
    RootPage page{memory.Put(bytes, size), static_cast<uint32_t>(size), sections};
    Decoded d;
    d.positions = DecodePositions(page, cut);
    if (d.positions == Why::kOk) d.attributes = DecodeAttributes(page, cut);
    return d;
}

inline bool Same(const std::vector<FakeCluster>& clusters, const Cut& cut)
{
    uint32_t v = 0;
    for (uint32_t c = 0; c < clusters.size(); ++c) {
        if (!(clusters[c].flags & 1)) continue;
        for (uint32_t i = 0; i < clusters[c].verts.size(); ++i, ++v) {
            if (v >= cut.vertexCount) return false;
            const Vertex e = Expected(clusters, c, i);
            const Vertex& g = cut.vertices[v];
            if (memcmp(e.pos, g.pos, sizeof e.pos) || memcmp(e.rgba, g.rgba, 4) || memcmp(e.uv, g.uv, sizeof e.uv)) return false;
            for (int k = 0; k < 3; ++k) if (!(std::fabs(e.normal[k] - g.normal[k]) < 1e-5f)) return false;
            const float* const t = g.tangent;
            if (!(std::fabs(t[0] * t[0] + t[1] * t[1] + t[2] * t[2] - 1.f) < 1e-4f) || std::fabs(t[3]) != 1.f ||
                !(std::fabs(t[0] * g.normal[0] + t[1] * g.normal[1] + t[2] * g.normal[2]) < 1e-3f)) return false;
        }
    }
    return v == cut.vertexCount;
}

// What a decoder that said "fine" must hold, whatever the bytes were
inline bool Sound(const Cut& cut, uint32_t sections)
{
    if (!cut.triangleCount || cut.triangleCount > kMaxCutTriangles || cut.vertexCount > kMaxCutVertices || cut.uvChannels > 4) return false;
    for (uint32_t t = 0; t < cut.triangleCount; ++t) {
        if (cut.material[t] >= sections) return false;
        for (const uint32_t v : cut.indices[t]) if (v >= cut.vertexCount) return false;
    }
    for (uint32_t v = 0; v < cut.vertexCount; ++v) {
        const Vertex& o = cut.vertices[v];
        for (const float x : o.pos) if (!(std::fabs(x) <= 1e6f)) return false;
        for (const float x : o.normal) if (!(std::fabs(x) <= 1.001f)) return false;
        for (const float x : o.tangent) if (!(std::fabs(x) <= 1.001f)) return false;
        for (const auto& ch : o.uv) for (const float x : ch) if (!(std::fabs(x) <= 65504.f)) return false;
    }
    return true;
}

inline std::vector<FakeCluster> SmallPage(uint32_t uvChannels, uint32_t colorMode)
{
    std::mt19937 rng(157 + uvChannels * 10 + colorMode);
    std::vector<FakeCluster> c;
    c.push_back(Loose(rng, 4, uvChannels, colorMode));
    c.push_back(Loose(rng, 2, uvChannels, colorMode));
    c.back().flags = 0;                          // not in the cut, but copied from
    c.push_back(Loose(rng, 3, uvChannels, colorMode));
    c[0].Materials(1, 2, 2, 0, 1);               // three materials: 1, 2 and the remaining 1 triangle
    c[2].Copy(0, 5); c[2].Copy(1, 3); c[2].Copy(3, 1);  // from an earlier, a hidden and a later cluster
    c[2].Triangle(9, 10, 11);
    c[2].Triangle(10, 9, 11);                    // the same one from behind: three old vertices
    c.push_back(Loose(rng, 1, uvChannels, colorMode));
    FakeCluster onlyCopies;
    onlyCopies.uvs = uvChannels;
    for (uint32_t i = 0; i < 3; ++i) onlyCopies.Copy(0, i);
    onlyCopies.Triangle(0, 1, 2);
    onlyCopies.statedBits = 43;                  // a width for attributes it does not have, as in one of the game's ivies
    c.push_back(onlyCopies);
    c.push_back(Loose(rng, 2, uvChannels, colorMode));
    return c;
}

inline void Pages(const Guarded& memory, Cut* cut)
{
    // what goes in comes out: uv channels 0 to 4, colours none / one / per vertex
    int wrong = 0, runs = 0;
    for (uint32_t uv = 0; uv <= 4; ++uv)
        for (uint32_t color = 0; color < 3; ++color, ++runs) {
            const auto clusters = SmallPage(uv, color);
            const FakePage p = Write(clusters, uv);
            wrong += !Decode(memory, p.bytes.data(), p.bytes.size(), cut).Ok() || !Same(clusters, *cut) || cut->uvChannels != uv;
        }
    Check(runs == 15 && wrong == 0, "leafdecode: 0 to 4 uv channels x 3 colour modes, copied vertices (earlier, later and hidden cluster), a cluster of copies only");
    {
        const auto clusters = SmallPage(1, 2);
        const FakePage p = Write(clusters, 1);
        const uint8_t materials[13] = {2, 0, 0, 1};
        const bool ok = Decode(memory, p.bytes.data(), p.bytes.size(), cut).Ok();
        Check(ok && cut->triangleCount == 13 && !memcmp(cut->material, materials, 13), "leafdecode: three materials in one cluster");
    }

    // attributes wider than 64 bits: 115 as in the hemlock, then the widest the format allows (195)
    for (const bool widest : {false, true}) {
        std::mt19937 rng(115);
        std::vector<FakeCluster> clusters{Loose(rng, 5, 4, 2)};
        FakeCluster& c = clusters[0];
        if (widest) { c.normalBits = 15; c.tangentBits = 13; }
        uint32_t bits = 2 * c.normalBits + c.tangentBits + 32;
        for (int k = 0; k < 4; ++k) { c.colorBits[k] = 8; c.colorMin[k] = 0; }
        for (uint32_t ch = 0; ch < 4; ++ch) for (uint32_t k = 0; k < 2; ++k) bits += c.uvBits[ch][k] = widest ? 15 : ch * 2 + k < 3 ? 9 : 8;
        for (Own& o : c.own) {
            for (uint32_t& v : o.normal) v = Below(rng, c.normalBits);
            for (uint32_t& v : o.color) v = Below(rng, 8);
            for (uint32_t ch = 0; ch < 4; ++ch) for (uint32_t k = 0; k < 2; ++k) o.uv[ch][k] = Below(rng, c.uvBits[ch][k]);
        }
        const FakePage p = Write(clusters, 4);
        const bool ok = bits == (widest ? 195u : 115u) && Decode(memory, p.bytes.data(), p.bytes.size(), cut).Ok() && Same(clusters, *cut);
        Check(ok, widest ? "leafdecode: 195 bits a vertex, with stored tangents (skipped)" : "leafdecode: 115 bits a vertex");
    }
    // positions: 63 bits, signs, no bits at all, coarse and fine steps
    for (const uint32_t precision : {0u, 12u, 31u}) {
        std::mt19937 rng(precision);
        std::vector<FakeCluster> clusters{Loose(rng, 3, 1, 0), Loose(rng, 1, 1, 0)};
        for (FakeCluster& c : clusters) {
            c.precision = precision;
            for (int k = 0; k < 3; ++k) { c.posStart[k] = -900 + 700 * k; c.posBits[k] = precision ? 21 : 9 + k; }
        }
        for (Own& o : clusters[0].own) for (int k = 0; k < 3; ++k) o.pos[k] = Below(rng, clusters[0].posBits[k]);
        for (uint32_t& b : clusters[1].posBits) b = 0;
        for (Own& o : clusters[1].own) for (uint32_t& v : o.pos) v = 0;
        const FakePage p = Write(clusters, 1);
        Check(Decode(memory, p.bytes.data(), p.bytes.size(), cut).Ok() && Same(clusters, *cut), "leafdecode: positions of 63 and of 0 bits, coarsest / usual / finest step");
    }
    // a strip with every kind of turn; the answer was worked out by hand from the engine's unpacking (NaniteTranscode.usf, UE 5.3)
    {
        std::mt19937 rng(5);
        FakeCluster c = Loose(rng, 0, 1, 0);
        for (int i = 0; i < 13; ++i) {
            Own o;
            for (int k = 0; k < 3; ++k) o.pos[k] = Below(rng, c.posBits[k]);
            c.New(o);
        }
        // S = starts, L / R = turns, the number = old vertices:  S0 R0 R0 L0 L1 R0 S2 L0 S1 L0 S3 L1 R0
        const char* const kinds = "S0R0R0L0L1R0S2L0S1L0S3L1R0";
        for (uint32_t t = 0; t < 13; ++t) {
            const uint32_t count = static_cast<uint32_t>(kinds[2 * t + 1] - '0');
            const bool starts = kinds[2 * t] == 'S';
            c.masks[0][0] |= static_cast<uint32_t>(starts) << t;
            c.masks[0][1] |= (starts ? count >> 1 : static_cast<uint32_t>(kinds[2 * t] == 'L')) << t;
            c.masks[0][2] |= (count & 1) << t;
        }
        c.old = {5, 6, 3, 8, 1, 2, 3, 4};
        c.triangles = 13;
        c.materialBits = 12u << 18;
        constexpr uint32_t expected[13][3] = {{0, 1, 2}, {0, 2, 3}, {0, 3, 4}, {3, 5, 4}, {3, 0, 5}, {5, 0, 6}, {0, 3, 7}, {3, 8, 7}, {0, 9, 10}, {9, 11, 10}, {10, 9, 8}, {9, 7, 8}, {8, 7, 12}};
        const FakePage p = Write({c}, 1);
        Check(Decode(memory, p.bytes.data(), p.bytes.size(), cut).Ok() && cut->triangleCount == 13 && !memcmp(cut->indices, expected, sizeof expected),
              "leafdecode: strips: starts with 0 to 3 old vertices, left and right turns with new and old ones");
    }
    // the largest cluster: 256 vertices, 128 triangles, all four words of the strips
    {
        std::mt19937 rng(9);
        FakeCluster c = Loose(rng, 64, 2, 2);
        for (int i = 0; i < 64; ++i) {
            c.New(c.own[i]);
            const uint32_t v = 192 + i;
            c.Triangle(v - 1 - i % 30, v - 2 - i % 7, v);
        }
        const FakePage p = Write({c, c}, 2);
        const bool ok = Decode(memory, p.bytes.data(), p.bytes.size(), cut).Ok() && Same({c, c}, *cut) && cut->triangleCount == 256;
        bool same = ok;
        for (uint32_t t = 0; ok && t < 64; ++t)
            same = same && cut->indices[t][1] == 3 * t + 1 && cut->indices[192 + t][0] == 256 + 192 + t - 1 - t % 30 && cut->indices[192 + t][1] == 256 + 192 + t - 2 - t % 7;
        Check(same, "leafdecode: 128 triangles and 256 vertices in a cluster");
        FakePage q = p;
        q.Set(q.Head(1, 6), q.Get(q.Head(1, 6)) ^ 1u << 20);
        Check(Decode(memory, q.bytes.data(), q.bytes.size(), cut).positions == Why::kStrip, "leafdecode: refused: the strips' own counts do not agree");
        q = p;
        q.Set(q.Head(1, 7), q.Get(q.Head(1, 7)) + 1);
        Check(Decode(memory, q.bytes.data(), q.bytes.size(), cut).positions == Why::kStrip && cut->triangleCount == 0 && cut->vertexCount == 0,
              "leafdecode: refused: the strips' count of new vertices; nothing is left in the result");
    }
    // tangents: a flat square whose u runs along +x and v along +y or -y, normal up
    for (const bool mirrored : {false, true}) {
        FakeCluster c;
        c.uvs = 1;
        c.uvBits[0][0] = c.uvBits[0][1] = 5;
        c.uv[0].precision = 4;
        c.uv[0].gapStart[0] = c.uv[0].gapStart[1] = 31;
        for (uint32_t i = 0; i < 4; ++i) {
            Own o;
            const uint32_t x = i == 1 || i == 2, y = i >= 2;
            o.pos[0] = 160 * x; o.pos[1] = 160 * y;
            o.normal[0] = o.normal[1] = 128;
            o.uv[0][0] = 16 * x; o.uv[0][1] = 16 * (mirrored ? 1 - y : y);
            c.New(o);
        }
        c.Triangle(0, 1, 2);
        c.Triangle(0, 2, 3);
        const FakePage p = Write({c}, 1);
        bool ok = Decode(memory, p.bytes.data(), p.bytes.size(), cut).Ok();
        for (uint32_t v = 0; ok && v < 4; ++v) ok = cut->vertices[v].tangent[0] > 0.999f && cut->vertices[v].tangent[3] == (mirrored ? -1.f : 1.f);
        Check(ok, mirrored ? "leafdecode: tangents: mirrored uvs give the other sign" : "leafdecode: tangents follow the uvs");
    }
}

inline void Damage(const Guarded& memory, Cut* cut)
{
    const auto clusters = SmallPage(2, 2);
    const FakePage good = Write(clusters, 2);
    struct Case { const char* what; Why why; size_t at; uint32_t value; };
    const auto Word = [&](size_t at, uint32_t clear, uint32_t set) { return (good.Get(at) & ~clear) | set; };
    const std::vector<Case> cases = {
        {"magic", Why::kPageHeader, 0, 0x00064E46},
        {"no clusters", Why::kPageHeader, 0, 0x0000464E},
        {"65 clusters", Why::kPageHeader, 0, 0x0041464E},
        {"lists for streaming longer than the page", Why::kPageHeader, 4, 0xFFFFFFFF},
        {"cluster counts disagree", Why::kPageHeader, good.body + 4, 5},
        {"cluster counts disagree (graphics card's)", Why::kPageHeader, good.packed - 16, 7},
        {"5 uv channels", Why::kPageHeader, good.body + 12, 5},
        {"too few rows for the clusters", Why::kPageHeader, good.body + 8, 1 + 7 * 6 - 1},
        {"rows longer than the page", Why::kStream, good.body + 8, 0x10000000},
        {"rows: 32-bit overflow", Why::kStream, good.body + 8, 0xFFFFFFFF},
        {"number of copies", Why::kStream, good.body + 16, 0xFFFFFFF0},
        {"uv ranges outside", Why::kStream, good.body + 20, 0xFFFFFFF0},
        {"strips outside", Why::kStream, good.body + 24, 0xFFFFFFF0},
        {"copy masks outside", Why::kStream, good.body + 28, 0xFFFFFFF0},
        {"old vertices outside", Why::kStream, good.Head(2, 0), 0xFFFFFFFF},
        {"cluster list outside", Why::kStream, good.Head(4, 1), 0xFFFFFFFC},
        {"copies outside", Why::kStream, good.Head(4, 2), 0xFFFFFFFE},
        {"positions outside", Why::kStream, good.Head(0, 3), 0xFFFFFFFF},
        {"attributes outside", Why::kStream, good.Head(0, 4), 0xFFFFFFFF},
        {"number of copies of a cluster", Why::kVertexRef, good.Head(2, 5), 2},
        {"more copies than vertices", Why::kCluster, good.Head(2, 5), 13},
        {"copy mask", Why::kVertexRef, good.masks, 1},
        {"no vertices", Why::kCluster, good.Row(0, 0, 0), 0},
        {"257 vertices", Why::kCluster, good.Row(0, 0, 0), 257},
        {"no triangles", Why::kCluster, good.Row(0, 0, 1), 0},
        {"129 triangles", Why::kCluster, good.Row(0, 0, 1), 129},
        {"22 bits of position", Why::kCluster, good.Row(0, 1, 3), Word(good.Row(0, 1, 3), 31u << 14, 22u << 14)},
        {"copy from a parent page", Why::kVertexRef, good.clusterMap + 4 * 1, 0x101},
        {"copy from a cluster that is not there", Why::kVertexRef, good.clusterMap + 4 * 1, 6},
        {"copy of a cluster's vertex that is not there", Why::kVertexRef, good.copies + 6, 0xFFFFFFFF},
        {"copy from a cluster with another step", Why::kVertexRef, good.Row(1, 1, 3), Word(good.Row(1, 1, 3), 31u << 4, 13u << 4)},
        {"the first triangle starts no strip", Why::kStrip, good.strips, 0xE},
        {"an old vertex before the first", Why::kStrip, good.strips + 4, 1},
        {"more vertices than the triangles use", Why::kStrip, good.Row(0, 0, 0), 13},
        {"slow material table", Why::kMaterial, good.Row(0, 5, 3), 0xFE000000},
        {"material = number of sections", Why::kMaterial, good.Row(0, 5, 3), Word(good.Row(0, 5, 3), 63, 3)},
        {"materials longer than the cluster", Why::kMaterial, good.Row(0, 5, 3), Word(good.Row(0, 5, 3), 127u << 25, 4u << 25)},
        {"stated bits of attributes", Why::kAttributes, good.Row(0, 5, 0), good.Get(good.Row(0, 5, 0)) + (1u << 22)},
        {"colour mode 3", Why::kAttributes, good.Row(0, 5, 1), Word(good.Row(0, 5, 1), 0, 3u << 26)},
        {"5 uvs in a cluster", Why::kAttributes, good.Row(0, 5, 1), Word(good.Row(0, 5, 1), 7u << 23, 5u << 23)},
        {"9 bits of colour", Why::kAttributes, good.Row(0, 0, 3), Word(good.Row(0, 0, 3), 15, 9)},
        {"uv precision", Why::kAttributes, good.ranges + 24, 33},
        {"uv precision, negative", Why::kAttributes, good.ranges + 24, static_cast<uint32_t>(-33)},
        {"a colour above 255", Why::kValues, good.Row(0, 0, 2), 0xFFFFFFFF},
        {"a uv out of range", Why::kValues, good.ranges, 0x7FFFFFFF},
        {"a position out of range", Why::kValues, good.Row(0, 1, 0), 0x7FFFFFFF},
        {"a position out of range, negative", Why::kValues, good.Row(0, 1, 2), 0x80000000},
    };
    std::string bad;
    for (const Case& c : cases) {
        FakePage p = good;
        p.Set(c.at, c.value);
        const Decoded d = Decode(memory, p.bytes.data(), p.bytes.size(), cut);
        if (!d.Is(c.why) || cut->triangleCount || cut->vertexCount) bad += std::string(" [") + c.what + ": " + WhyText(d.Ok() ? Why::kOk : d.positions != Why::kOk ? d.positions : d.attributes) + "]";
    }
    Check(cases.size() == 47 && bad.empty(), bad.empty() ? "leafdecode: 47 pages with one wrong number each: refused with the right reason, nothing left in the result" : ("leafdecode: wrong answer for" + bad).c_str());

    {
        std::vector<uint8_t> large = good.bytes;
        large.resize(0x10000);                   // more bytes than the page needs are fine
        const bool fits = Decode(memory, large.data(), large.size(), cut).Ok();
        large.push_back(0);
        const bool over = Decode(memory, large.data(), large.size(), cut).positions == Why::kPageTable;
        Check(fits && over, "leafdecode: a page of 64 KB is read, one byte more is refused");
        const RootPage none{nullptr, 100, 3};
        Check(DecodePositions(none, cut) == Why::kPageTable && DecodeAttributes(none, cut) == Why::kPageTable, "leafdecode: no page: refused");
        const uint8_t* const b = good.bytes.data();
        const size_t n = good.bytes.size();
        Check(Decode(memory, b, n, cut, 0).positions == Why::kMaterial && Decode(memory, b, n, cut, 17).positions == Why::kMaterial && Decode(memory, b, n, cut, 16).Ok(),
              "leafdecode: 0 and 17 sections are refused, 16 are read");
    }
    {   // counts that fit cluster by cluster, but not together: 32 x 128 triangles are the most
        std::mt19937 rng(33);
        FakeCluster c = Loose(rng, 1, 0, 0);
        for (int i = 1; i < 128; ++i) c.Triangle(0, 1, 2);
        std::vector<FakeCluster> many(32, c);
        FakePage p = Write(many, 0);
        const bool most = Decode(memory, p.bytes.data(), p.bytes.size(), cut).Ok() && cut->triangleCount == kMaxCutTriangles;
        many.push_back(c);
        p = Write(many, 0);
        Check(most && p.bytes.size() <= 0x10000 && Decode(memory, p.bytes.data(), p.bytes.size(), cut).positions == Why::kTooBig, "leafdecode: 4096 triangles are read, more are refused");
        FakePage v = Write(std::vector<FakeCluster>(33, Loose(rng, 85, 0, 0)), 0);  // 33 x 255 vertices, 2805 triangles
        Check(v.bytes.size() > 0x10000 || Decode(memory, v.bytes.data(), v.bytes.size(), cut).positions == Why::kTooBig, "leafdecode: more than 8192 vertices are refused");
        for (FakeCluster& f : many) f.flags = ~1u;
        p = Write(many, 0);
        Check(Decode(memory, p.bytes.data(), p.bytes.size(), cut).positions == Why::kEmpty, "leafdecode: no cluster is a leaf of the root page: nothing to work with");
    }
    {   // the second pass on another page than the first
        const FakePage other = Write(SmallPage(1, 1), 1);
        std::mt19937 rng(3);
        const FakePage fewer = Write({Loose(rng, 2, 2, 2)}, 2);
        bool ok = DecodePositions({memory.Put(good.bytes.data(), good.bytes.size()), static_cast<uint32_t>(good.bytes.size()), 3}, cut) == Why::kOk;
        ok = ok && DecodeAttributes({memory.Put(other.bytes.data(), other.bytes.size()), static_cast<uint32_t>(other.bytes.size()), 3}, cut) == Why::kAttributes;
        ok = ok && DecodePositions({memory.Put(good.bytes.data(), good.bytes.size()), static_cast<uint32_t>(good.bytes.size()), 3}, cut) == Why::kOk;
        ok = ok && DecodeAttributes({memory.Put(fewer.bytes.data(), fewer.bytes.size()), static_cast<uint32_t>(fewer.bytes.size()), 3}, cut) == Why::kAttributes;
        Check(ok && !cut->vertexCount, "leafdecode: attributes from another page than the positions: refused");
    }

    // every shorter length
    size_t accepted = 0;
    for (size_t size = 0; size < good.bytes.size(); ++size) accepted += Decode(memory, good.bytes.data(), size, cut).Ok();
    Check(accepted == 0, "leafdecode: every shorter length of a page is refused without a read past its end");

    // random damage: 1 to 8 bytes of a good page, then random bytes behind a good head, then nothing but random bytes
    std::mt19937 rng(20261223);
    int taken = 0, unsound = 0;
    const auto Judge = [&](const std::vector<uint8_t>& bytes) {
        if (!Decode(memory, bytes.data(), bytes.size(), cut).Ok()) return;
        ++taken;
        unsound += !Sound(*cut, 3);
    };
    for (int i = 0; i < 30000; ++i) {
        std::vector<uint8_t> b = good.bytes;
        for (uint32_t k = 1 + rng() % 8; k; --k) b[rng() % b.size()] = static_cast<uint8_t>(rng());
        Judge(b);
    }
    const int damaged = taken;
    for (int i = 0; i < 10000; ++i) {
        std::vector<uint8_t> b = good.bytes;
        const size_t keep = i % 2 ? good.packed : 16;
        for (size_t k = keep; k < b.size(); ++k) b[k] = static_cast<uint8_t>(rng());
        if (i % 4 == 3) b.resize(rng() % b.size());
        Judge(b);
    }
    for (int i = 0; i < 2000; ++i) {
        std::vector<uint8_t> b(rng() % 3000);
        for (uint8_t& x : b) x = static_cast<uint8_t>(rng());
        Judge(b);
    }
    Check(unsound == 0 && damaged > 1000 && damaged < 29000, "leafdecode: 42,000 damaged and random pages: no read past the end, and what is accepted has valid indices and finite numbers");
}

// one loose triangle with two sides a and b at a right angle, away from all others
inline void Leaf(Cut* cut, float a, float b, uint8_t material, float z)
{
    const uint32_t v = cut->vertexCount, t = cut->triangleCount++;
    cut->vertexCount += 3;
    for (uint32_t i = 0; i < 3; ++i) {
        cut->vertices[v + i] = {};
        cut->vertices[v + i].pos[2] = z;
        cut->indices[t][i] = v + i;
    }
    cut->vertices[v + 1].pos[0] = a;
    cut->vertices[v + 2].pos[1] = b;
    cut->material[t] = material;
}

inline void Rule(Cut* cut, PieceWork* work)
{
    // T1: fewer than one triangle in 100, and at most 20,000
    Check(WorthALook(10, 1001) && !WorthALook(10, 1000) && WorthALook(20000, 2000001) && !WorthALook(20001, 0xFFFFFFFF) && !WorthALook(42949673, 100) && !WorthALook(0, 0),
          "leafdecode: T1: share of the triangles and the most triangles, both sides");

    const PickLimits limits;
    const auto Pick = [&](uint32_t section, float fallbackArea, uint32_t fallbackTriangles = 50) {
        SectionFacts s[3];
        s[section].fallbackTriangles = fallbackTriangles;
        s[section].fallbackArea = fallbackArea;
        const uint32_t n = PickSections(*cut, 3, limits, work, s);
        return n == 1 && s[section].picked && s[section].cutTriangles == 10;
    };
    const auto Ten = [&](float b) {
        cut->vertexCount = cut->triangleCount = 0;
        for (int i = 0; i < 10; ++i) Leaf(cut, 100.f, b, 1, static_cast<float>(10 * i));  // 50 x b cm2 each
    };
    const float below = std::nextafter(75000.f, 0.f);
    Ten(1000.f);                                 // exactly 50 m2
    Check(Pick(1, 1000.f), "leafdecode: T2: exactly 50 m2 of leaves is enough");
    Check(Pick(1, below) && !Pick(1, 75000.f) && !Pick(1, 1e9f), "leafdecode: T3: just under 15 % of the leaves left: picked; 15 %: left alone");
    Check(!Pick(1, std::numeric_limits<float>::quiet_NaN()) && !Pick(1, 0.f, 0) && !Pick(0, 0.f) && !Pick(2, 0.f),
          "leafdecode: an area that is no number, a section without triangles in either mesh: left alone");
    Ten(999.f);
    Check(!Pick(1, 1000.f), "leafdecode: T2: 49.95 m2 is not enough");

    // T4: 10 triangles in 3 pieces are loose leaves, in 2 they are a surface. Joined by place, not by number.
    const auto Join = [&](std::initializer_list<int> starts) {
        Ten(1000.f);
        int piece = -1;
        for (int i = 0; i < 10; ++i) {
            if (std::find(starts.begin(), starts.end(), i) != starts.end()) piece = i;
            cut->vertices[3 * i].pos[2] = static_cast<float>(10 * piece);  // the corner at the right angle: shared by a piece
        }
    };
    // the triangles are not flat any more: allow any area here
    const auto Loose3 = [&](uint32_t expected) {
        PickLimits any;
        any.minAreaCm2 = 1.f;
        SectionFacts s[3];
        s[1].fallbackTriangles = 5;
        const uint32_t n = PickSections(*cut, 3, any, work, s);
        return s[1].pieces == expected && n == (s[1].picked ? 1u : 0u) ? static_cast<int>(s[1].picked) : -1;
    };
    Join({0, 4, 8});
    Check(Loose3(3) == 1, "leafdecode: T4: 3 pieces of 10 triangles: picked");
    Join({0, 5});
    Check(Loose3(2) == 0, "leafdecode: T4: 2 pieces of 10 triangles: left alone");

    // two sections, one of them broken; a third section touches the leaves: it joins nothing
    Ten(1000.f);
    for (int i = 0; i < 9; ++i) {                // a trunk that connects all leaves
        Leaf(cut, 5.f, 5.f, 0, static_cast<float>(10 * i));
        cut->vertices[cut->vertexCount - 1].pos[1] = 0.f;
        cut->vertices[cut->vertexCount - 1].pos[2] = static_cast<float>(10 * i + 10);
    }
    SectionFacts s[3];
    for (SectionFacts& f : s) { f.fallbackTriangles = 9; f.fallbackArea = 100.f; }
    Check(PickSections(*cut, 3, limits, work, s) == 1 && s[1].picked && s[1].pieces == 10 && s[1].cutArea == 500000.f && !s[0].picked && s[0].cutTriangles == 9 && !s[2].picked,
          "leafdecode: only the section without leaves is picked, the trunk does not tie its leaves together");
    Check(PickSections(*cut, 17, limits, work, s) == 0, "leafdecode: 17 sections: nothing is picked");
}

// Triangles in strips as the game's pages have them: a new strip with 0 to 3 old corners, or the next triangle of the strip (a left or a
// right turn, its new corner a new or an old vertex).
inline FakeCluster Strips(std::mt19937& rng, uint32_t triangles, uint32_t newStrip, uint32_t oldCorner)  // chances in 100
{
    FakeCluster c;
    for (int k = 0; k < 3; ++k) c.posBits[k] = 3;  // few places: many vertices lie at one place
    for (; c.triangles < triangles; ++c.triangles) {
        c.Begin();
        const uint32_t word = c.triangles >> 5, bit = c.triangles & 31;
        const auto Old = [&] { c.old.push_back(rng() % (c.made < 32 ? c.made : 32)); };
        uint32_t fresh;
        if (!bit || rng() % 100 < newStrip) {
            uint32_t old = 0;
            while (old < 3 && c.made && rng() % 100 < oldCorner) { Old(); ++old; }
            c.masks[word][0] |= 1u << bit;
            c.masks[word][1] |= (old >> 1) << bit;
            c.masks[word][2] |= (old & 1) << bit;
            fresh = 3 - old;
        } else {
            const bool old = rng() % 100 < oldCorner;
            if (old) Old();
            c.masks[word][1] |= (rng() & 1) << bit;
            c.masks[word][2] |= uint32_t{old} << bit;
            fresh = !old;
        }
        c.made += fresh;
        for (; fresh; --fresh) {
            Own o;
            for (int k = 0; k < 3; ++k) o.pos[k] = Below(rng, c.posBits[k]);
            c.New(o);
        }
    }
    c.materialBits = (triangles - 1) << 18;
    return c;
}

inline void AtAGlance(const Guarded& memory, Cut* cut, PieceWork* work)
{
    const auto Look = [&](const std::vector<FakeCluster>& clusters, float share = PickLimits{}.minPieceShare) {
        const FakePage p = Write(clusters, 0);
        RootPage page;
        page.bytes = memory.Put(p.bytes.data(), p.bytes.size());
        page.size = static_cast<uint32_t>(p.bytes.size());
        page.sectionCount = 3;
        return GlanceAtPage(page, share);
    };
    const auto Sheet = [](uint32_t pieces, uint32_t triangles) {  // the first triangles stand alone, the others hang on the last of them
        FakeCluster c;
        for (uint32_t t = 0; t < triangles; ++t) {
            const uint32_t n = c.made;
            for (uint32_t i = 0; i < (t < pieces ? 3u : 1u); ++i) c.New({});
            if (t < pieces) c.Triangle(n, n + 1, n + 2);
            else c.Triangle(n - 2, n - 1, n);
        }
        return c;
    };
    Check(Look({Sheet(3, 10)}) == Glance::kLook && Look({Sheet(2, 10)}) == Glance::kNoLoosePieces, "leafdecode: at a glance: 3 pieces of 10 triangles may be loose leaves, 2 cannot be");
    // 0.3 as a float is a hair more than 0.3, so 30 of 100 is just under the rule's limit, there as here
    Check(Look({Sheet(31, 100)}) == Glance::kLook && Look({Sheet(30, 100)}) == Glance::kNoLoosePieces && Look({Sheet(4, 100), Sheet(57, 100)}) == Glance::kLook &&
              Look({Sheet(3, 100), Sheet(57, 100)}) == Glance::kNoLoosePieces,
          "leafdecode: at a glance: 31 of 100 and 30 of 100; 61 and 60 of 200 in two clusters");
    FakeCluster hidden = Sheet(10, 10);
    hidden.flags = 0;
    Check(Look({Sheet(2, 10), hidden}) == Glance::kNoLoosePieces, "leafdecode: at a glance: a cluster that is no leaf of the root page does not count");
    // ten loose triangles of material 1 behind 60 of a surface: they are what counts
    FakeCluster both = Sheet(1, 60);
    for (int i = 0; i < 10; ++i) {
        const uint32_t n = both.made;
        for (int k = 0; k < 3; ++k) both.New({});
        both.Triangle(n, n + 1, n + 2);
    }
    both.Materials(60, 10, 0, 1, 0);
    const Glance two = Look({both});
    both.Materials(70, 0, 0, 0, 0);
    Check(two == Glance::kLook && Look({both}) == Glance::kNoLoosePieces, "leafdecode: at a glance: each material by itself");
    // three materials fit in a cluster's own numbers, a fourth needs the table
    FakeCluster three = Sheet(2, 10), four = three;
    three.Materials(4, 3, 0, 1, 2);
    four.materialBits = 0xFE000000u;
    const FakePage p = Write({three, four}, 0);
    Check(Look({three}) != Glance::kManyMaterials && Look({three, four}) == Glance::kManyMaterials &&
              Decode(memory, p.bytes.data(), p.bytes.size(), cut).positions == Why::kMaterial,
          "leafdecode: at a glance: three materials in a cluster are read, more are named as what they are (the decoder refuses them)");
    RootPage none;
    FakeCluster broken = Sheet(2, 10);
    broken.materialBits = 4u << 25 | 9u << 18;
    Check(GlanceAtPage(none, 0.3f) == Glance::kLook && Look({broken}) == Glance::kLook, "leafdecode: at a glance: what is not as expected is left to the decoder");

    // the claim itself, on random surfaces, whole and damaged: whatever is let go here, the rule would not have picked
    std::mt19937 rng(1573);
    int letGo = 0, picked = 0, wrong = 0, decoded = 0;
    for (int i = 0; i < 6000; ++i) {
        std::vector<FakeCluster> clusters;
        for (uint32_t k = 1 + rng() % 3; k; --k) {
            FakeCluster c = Strips(rng, 1 + rng() % 80, rng() % 101, rng() % 101);
            const uint32_t first = 1 + rng() % c.triangles, second = rng() % (c.triangles - first + 1);
            c.Materials(first, second, rng() % 3, rng() % 3, rng() % 3);
            clusters.push_back(std::move(c));
        }
        FakePage b = Write(clusters, 0);
        if (i % 3 == 2) for (int k = 0; k < 2; ++k) b.bytes[rng() % b.bytes.size()] ^= static_cast<uint8_t>(1u << rng() % 8);
        RootPage page;
        page.bytes = memory.Put(b.bytes.data(), b.bytes.size());
        page.size = static_cast<uint32_t>(b.bytes.size());
        page.sectionCount = 3;
        const bool ok = DecodePositions(page, cut) == Why::kOk;
        if (i % 3 != 2 && !ok) ++wrong;           // the writer above makes valid pages
        decoded += ok;
        for (const float share : {0.05f, 0.1f, 0.2f, 0.3f, 0.4f, 0.6f, 0.9f}) {
            const Glance glance = GlanceAtPage(page, share);
            PickLimits any;
            any.minAreaCm2 = 0.f;
            any.maxKept = std::numeric_limits<float>::infinity();
            any.minPieceShare = share;
            SectionFacts s[3];
            for (SectionFacts& f : s) { f.fallbackTriangles = 1; f.fallbackArea = -1.f; }  // no area says no
            const uint32_t n = ok ? PickSections(*cut, 3, any, work, s) : 0;
            picked += n != 0;
            letGo += glance == Glance::kNoLoosePieces;
            wrong += glance != Glance::kLook && n != 0;
            wrong += glance == Glance::kManyMaterials && ok;
        }
    }
    if (wrong) printf("    leafdecode: glance: %d wrong, %d let go, %d picked, %d decoded\n", wrong, letGo, picked, decoded);
    Check(wrong == 0 && letGo > 5000 && picked > 5000 && decoded > 4000, "leafdecode: at a glance: 6,000 random surfaces x 7 limits: nothing is let go that the rule would have picked");
}

inline void PiecesOf(Cut* cut, PieceWork* work)
{
    std::vector<uint32_t> piece(kMaxCutVertices + 1), again(kMaxCutVertices + 1);
    cut->vertexCount = cut->triangleCount = 0;
    for (int i = 0; i < 4; ++i) Leaf(cut, 10.f, 10.f, 0, static_cast<float>(5 * i));
    cut->vertexCount += 1;                       // one that no triangle uses
    cut->vertices[12] = {};
    cut->vertices[4].pos[0] = 10.004f; cut->vertices[4].pos[2] = 0.f;   // triangle 1 touches triangle 0 (0.004 cm away)
    cut->vertices[10].pos[0] = 10.02f; cut->vertices[10].pos[2] = 0.f;  // triangle 3 does not (0.02 cm)
    uint32_t n = FindPieces(cut->vertices, cut->vertexCount, cut->indices, cut->triangleCount, work, piece.data());
    const uint32_t expected[13] = {0, 0, 0, 0, 0, 0, 1, 1, 1, 2, 2, 2, 0xFFFFFFFF};
    Check(n == 3 && !memcmp(piece.data(), expected, sizeof expected), "leafdecode: pieces: two that share a corner are one, 0.02 cm apart they are two, unused vertices have none");
    const uint32_t places[13] = {0, 1, 2, 3, 1, 5, 6, 7, 8, 9, 10, 11, 0xFFFFFFFF};
    Check(!memcmp(work->point, places, sizeof places), "leafdecode: pieces: the scratch memory names the vertex that stands for each place");
    memset(work, 0x5A, sizeof *work);
    n = FindPieces(cut->vertices, cut->vertexCount, cut->indices, cut->triangleCount, work, work->piece);
    Check(n == 3 && !memcmp(work->piece, expected, sizeof expected), "leafdecode: pieces: the same whatever the scratch memory held, also when written into it");
    cut->indices[3][1] = 13;
    n = FindPieces(cut->vertices, cut->vertexCount, cut->indices, cut->triangleCount, work, piece.data());
    Check(n == 2 && piece[9] == 0xFFFFFFFF, "leafdecode: pieces: a triangle with an impossible corner is left out");
    Check(FindPieces(cut->vertices, kMaxCutVertices + 1, cut->indices, 1, work, piece.data()) == 0, "leafdecode: pieces: more vertices than the scratch memory holds: none");

    // against the plain way (every pair of corners), on random leaves that often touch
    std::mt19937 rng(71);
    int wrong = 0;
    for (int round = 0; round < 40; ++round) {
        cut->vertexCount = 150;
        cut->triangleCount = 50;
        const uint32_t spots = 40 + round * 8;
        for (uint32_t v = 0; v < 150; ++v) {
            cut->vertices[v] = {};
            const uint32_t at = rng() % spots;
            cut->vertices[v].pos[0] = static_cast<float>(at % 7) * -0.01f;
            cut->vertices[v].pos[1] = static_cast<float>(at / 7) * 100.f;
        }
        std::vector<uint32_t> plain(150);
        for (uint32_t v = 0; v < 150; ++v) { plain[v] = v / 3; cut->indices[v / 3][v % 3] = v; }
        for (bool changed = true; changed;) {
            changed = false;
            for (uint32_t a = 0; a < 150; ++a)
                for (uint32_t b = 0; b < a; ++b)
                    if (plain[a] != plain[b] && !memcmp(cut->vertices[a].pos, cut->vertices[b].pos, 12)) {
                        const uint32_t from = std::max(plain[a], plain[b]), to = std::min(plain[a], plain[b]);
                        for (uint32_t& p : plain) if (p == from) p = to;
                        changed = true;
                    }
        }
        n = FindPieces(cut->vertices, 150, cut->indices, 50, work, piece.data());
        std::vector<uint32_t> names(plain);
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        wrong += n != names.size();
        for (uint32_t v = 0; v < 150; ++v) wrong += piece[v] != static_cast<uint32_t>(std::lower_bound(names.begin(), names.end(), plain[v]) - names.begin());
    }
    Check(wrong == 0, "leafdecode: pieces: 40 random crowns as by comparing every pair of corners");

    // the most vertices, on a regular grid, on one line and all at one place or without a valid place: right and never slow
    LARGE_INTEGER hz, t0, t1;
    QueryPerformanceFrequency(&hz);
    double worst = 0.0;
    bool ok = true;
    for (int shape = 0; shape < 4; ++shape) {
        cut->vertexCount = kMaxCutVertices;
        cut->triangleCount = kMaxCutVertices / 3;
        for (uint32_t v = 0; v < kMaxCutVertices; ++v) {
            float* const p = cut->vertices[v].pos;
            p[0] = shape == 0 ? static_cast<float>(v % 20) : shape == 1 ? 0.f : shape == 2 ? 3.f : std::numeric_limits<float>::quiet_NaN();
            p[1] = shape == 0 ? static_cast<float>(v / 20 % 20) : shape == 1 ? 0.f : 1.f;
            p[2] = shape == 0 ? static_cast<float>(v / 400) : shape == 1 ? static_cast<float>(v) * 0.01f : 1.f;
        }
        for (uint32_t t = 0; t < cut->triangleCount; ++t) for (uint32_t i = 0; i < 3; ++i) cut->indices[t][i] = 3 * t + i;
        double best = 1e9;
        for (int k = 0; k < 3; ++k) {
            QueryPerformanceCounter(&t0);
            n = FindPieces(cut->vertices, cut->vertexCount, cut->indices, cut->triangleCount, work, k ? again.data() : piece.data());
            QueryPerformanceCounter(&t1);
            best = std::min(best, 1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(hz.QuadPart));
        }
        worst = std::max(worst, best);
        ok = ok && n == (shape < 2 ? cut->triangleCount : 1u) && !memcmp(piece.data(), again.data(), 4 * kMaxCutVertices);
    }
    Check(ok && worst < 5.0, "leafdecode: pieces: 8192 vertices as a grid, a line, one place and no valid place: right, the same each time, under 5 ms");
}

inline void Run()
{
    const Guarded memory;
    const auto cut = std::make_unique<Cut>();
    const auto work = std::make_unique<PieceWork>();
    Check(memory.base != nullptr, "leafdecode: memory with an unreadable end");
    if (!memory.base) return;
    Pages(memory, cut.get());
    Damage(memory, cut.get());
    Rule(cut.get(), work.get());
    AtAGlance(memory, cut.get(), work.get());
    PiecesOf(cut.get(), work.get());
    bool texts = true;
    for (uint8_t i = 0; i <= static_cast<uint8_t>(Why::kEmpty); ++i)
        for (uint8_t k = 0; k < i; ++k) texts = texts && strcmp(WhyText(static_cast<Why>(i)), WhyText(static_cast<Why>(k))) != 0;
    Check(texts && !strcmp(WhyText(static_cast<Why>(200)), "unknown reason"), "leafdecode: every reason has its own sentence");
}

}  // namespace leafdecode