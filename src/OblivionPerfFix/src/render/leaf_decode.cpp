// RayTracedLeavesFix (S-157), the half that reads: the coarsest leaves of a mesh out of its own Nanite root page, and the
// rule that says which section of the mesh lost its leaves for ray tracing. leaf_repair.h has the whole picture.
//
// A mesh drawn by Nanite carries its first page (at most 32 KB on the graphics card) in memory while it loads. The page holds
// 8 to 15 clusters of up to 128 triangles; those marked "leaf when only root pages are there" together are the whole mesh at
// its coarsest. For the plants this fix is about, those clusters still have about 60 to 300 % of the real leaf area, while the mesh
// made for ray tracing has next to nothing.
//
// What the page looks like (Unreal Engine 5.3's disk format, credit: Epic Games; the engine unpacks it on the graphics card
// in NaniteTranscode.usf):
//   fixups     magic, number of clusters, two lists that only matter for streaming
//   head       8 numbers: clusters, uv channels, copied vertices, where the shared tables start. Every place in the page is
//              counted from here
//   per cluster 8 numbers: where its own streams start, how many of its vertices are copies
//   clusters   7 x 16 bytes each, stored as 7 arrays: counts, bit widths, flags, materials
//   streams    positions and attributes: only for a cluster's own vertices, bit-packed, each vertex starting at a whole
//              byte. A copied vertex names a cluster of the page and which of that cluster's own vertices it is
//   triangles  strips: three bits per triangle (starts a strip, left turn, uses an old vertex) and 5 bits for each old vertex:
//              how far back it is
//
// The page is not trusted. Every read goes through Bytes, which knows the page's size; counts are compared with fixed limits
// and with the size before they are used; anything else than expected ends with a reason, and the mesh stays as the game made
// it. No heap, no locks, less than 2 KB of stack: this runs on the game's loading threads.
#include "leaf_repair.h"

#include <emmintrin.h>

#include <bit>
#include <cmath>
#include <cstring>

namespace opf::leaf {
namespace {

constexpr uint32_t kMaxPageBytes = 0x10000, kMaxPageClusters = 64;
constexpr uint32_t kClusterTriangles = 128, kClusterVertices = 256, kUvChannels = 4;
constexpr uint32_t kMagic = 0x464E;
constexpr uint32_t kHead = 32, kClusterHead = 32, kGpuHead = 16, kPackedRows = 7;  // bytes, bytes, bytes, rows of 16 bytes
constexpr uint32_t kFlagRootLeaf = 1;         // "leaf when only root pages are there"
constexpr uint32_t kSlowMaterials = 0xFE000000u;  // from here on: more than three materials, kept in a table of their own
constexpr uint32_t kMaxPosBits = 21, kMaxNormalBits = 15, kMaxColorBits = 8, kMaxUvBits = 15;
constexpr double kMaxPosition = 1e6;          // cm
constexpr double kMaxUv = 65504.0;            // the largest half float: what the mesh for ray tracing can hold
constexpr int32_t kMaxUvPrecision = 32;
constexpr uint32_t kNone = 0xFFFFFFFFu;

// The only way to the page's memory. A read past the end gives 0 and leaves ok = false.
struct Bytes {
    const uint8_t* p = nullptr;
    uint32_t size = 0;
    bool ok = true;

    bool Has(uint64_t at, uint64_t count) const { return at <= size && count <= size - at; }
    uint32_t Get(uint64_t at, uint32_t count)  // up to 4 bytes
    {
        uint32_t v = 0;
        if (Has(at, count)) memcpy(&v, p + at, count);
        else ok = false;
        return v;
    }
    uint32_t U32(uint64_t at) { return Get(at, 4); }
    uint32_t U8(uint64_t at) { return Get(at, 1); }
    uint32_t Bits(uint64_t bit, uint32_t count)  // up to 32 bits, from any bit of the page
    {
        const uint64_t at = bit >> 3;
        const uint32_t shift = static_cast<uint32_t>(bit & 7), bytes = (shift + count + 7) >> 3;
        if (!Has(at, bytes)) {
            ok = false;
            return 0;
        }
        uint64_t v = 0;
        if (size - at >= 8) memcpy(&v, p + at, 8);
        else memcpy(&v, p + at, bytes);
        return static_cast<uint32_t>((v >> shift) & ((uint64_t{1} << count) - 1));
    }
};

struct Page {
    Bytes b;                                     // from the page's head on
    uint32_t clusters = 0, uvChannels = 0, copies = 0;
    uint64_t uvRanges = 0, strips = 0, copyMasks = 0;
};

struct Cluster {
    uint32_t index = kNone, vertices = 0, triangles = 0, own = 0, copies = 0;
    uint64_t oldVertices = 0, copyClusters = 0, copyRefs = 0, positions = 0, attributes = 0;
    uint32_t copiesBefore = 0, newBefore = 0;    // the strips' counts at triangles 32, 64 and 96, 10 bits each
    uint32_t material = 0, posBits[3] = {}, posStride = 0, posPrecision = 0;
    int32_t posStart[3] = {};
    double posScale = 0.0;                       // cm per step
    uint32_t copyMask[kClusterVertices / 32] = {};
};

struct Attributes {
    uint32_t cluster = kNone, stride = 0, normalBits = 0, tangentBits = 0, colorMode = 0, uvs = 0, allColorBits = 0;
    uint32_t colorBits[4] = {}, colorMin[4] = {}, uvBits[kUvChannels][2] = {};
    int64_t uvMin[kUvChannels][2] = {}, uvGapStart[kUvChannels][2] = {}, uvGap[kUvChannels][2] = {};
    double uvScale[kUvChannels] = {};
};

Why OpenPage(const RootPage& in, Page* out)
{
    if (!in.bytes || in.size < 8 + kHead || in.size > kMaxPageBytes) return Why::kPageTable;
    if (in.sectionCount < 1 || in.sectionCount > kMaxSections) return Why::kMaterial;
    Bytes file{in.bytes, in.size};
    const uint32_t clusters = file.Get(2, 2);
    const uint64_t fixups = 8 + 16ull * file.Get(4, 2) + 8ull * file.Get(6, 2);
    if (file.Get(0, 2) != kMagic || clusters < 1 || clusters > kMaxPageClusters || !file.Has(fixups, kHead)) return Why::kPageHeader;

    Page page;
    page.b = {in.bytes + fixups, in.size - static_cast<uint32_t>(fixups)};
    Bytes& b = page.b;
    page.clusters = clusters;
    const uint64_t rows = b.U32(8);              // 16 bytes each: what the graphics card gets as it is
    page.uvChannels = b.U32(12);
    page.copies = b.U32(16);
    page.uvRanges = b.U32(20);
    page.strips = b.U32(24);
    page.copyMasks = b.U32(28);
    if (b.U32(4) != clusters || page.uvChannels > kUvChannels || rows * 16 < kGpuHead + uint64_t{kPackedRows} * 16 * clusters)
        return Why::kPageHeader;
    if (!b.Has(kHead + uint64_t{kClusterHead} * clusters, rows * 16) || !b.Has(page.uvRanges, uint64_t{32} * page.uvChannels * clusters) ||
        !b.Has(page.strips, uint64_t{kClusterTriangles / 32 * 12} * clusters) ||
        !b.Has(page.copyMasks, uint64_t{kClusterVertices / 8} * clusters) || page.copies > b.size)
        return Why::kStream;
    if (b.U32(kHead + uint64_t{kClusterHead} * clusters) != clusters) return Why::kPageHeader;  // the graphics card's own count
    *out = page;
    return b.ok ? Why::kOk : Why::kStream;
}

uint32_t Packed(Page& page, uint32_t cluster, uint32_t row, uint32_t word)
{
    return page.b.U32(kHead + uint64_t{kClusterHead} * page.clusters + kGpuHead + 16ull * (cluster + uint64_t{page.clusters} * row) + 4 * word);
}

bool InRootCut(Page& page, uint32_t cluster) { return (Packed(page, cluster, 4, 3) & kFlagRootLeaf) != 0; }

Why LoadCluster(Page& page, uint32_t index, Cluster* out)
{
    Bytes& b = page.b;
    Cluster& c = *out;
    c.index = kNone;                             // nothing usable until all checks passed
    const uint64_t head = kHead + uint64_t{kClusterHead} * index;
    c.oldVertices = b.U32(head);
    c.copyClusters = b.U32(head + 4);
    c.copyRefs = b.U32(head + 8);
    c.positions = b.U32(head + 12);
    c.attributes = b.U32(head + 16);
    c.copies = b.U32(head + 20);
    c.copiesBefore = b.U32(head + 24);
    c.newBefore = b.U32(head + 28);
    c.vertices = Packed(page, index, 0, 0) & 0x1FF;
    c.triangles = Packed(page, index, 0, 1) & 0xFF;
    const uint32_t widths = Packed(page, index, 1, 3);
    c.posPrecision = widths >> 4 & 31;
    c.posScale = std::ldexp(1.0, 8 - static_cast<int>(c.posPrecision));
    uint32_t bits = 0;
    for (uint32_t i = 0; i < 3; ++i) {
        c.posStart[i] = static_cast<int32_t>(Packed(page, index, 1, i));
        c.posBits[i] = widths >> (9 + 5 * i) & 31;
        if (c.posBits[i] > kMaxPosBits) return Why::kCluster;
        bits += c.posBits[i];
    }
    c.posStride = (bits + 7) / 8;
    c.material = Packed(page, index, 5, 3);
    if (c.vertices < 1 || c.vertices > kClusterVertices || c.triangles < 1 || c.triangles > kClusterTriangles || c.copies > c.vertices)
        return Why::kCluster;

    uint32_t copies = 0;
    for (uint32_t i = 0; i < kClusterVertices / 32; ++i) {
        const uint32_t mask = b.U32(page.copyMasks + kClusterVertices / 8 * uint64_t{index} + 4 * i);
        const uint32_t left = c.vertices > 32 * i ? c.vertices - 32 * i : 0;  // bits past the last vertex mean nothing
        c.copyMask[i] = left >= 32 ? mask : mask & ((1u << left) - 1);
        copies += static_cast<uint32_t>(std::popcount(c.copyMask[i]));
    }
    if (copies != c.copies) return Why::kVertexRef;
    c.own = c.vertices - c.copies;
    if (!b.Has(c.positions, uint64_t{c.posStride} * c.own)) return Why::kStream;
    if (c.copies && (!b.Has(c.copyRefs, c.copies) || !b.Has(c.copyRefs + page.copies, c.copies))) return Why::kStream;
    if (!b.ok) return Why::kStream;
    c.index = index;
    return Why::kOk;
}

bool IsCopy(const Cluster& c, uint32_t vertex) { return (c.copyMask[vertex >> 5] >> (vertex & 31) & 1) != 0; }

// Copied vertex number `copy` of a cluster: the cluster it comes from (loaded into *source, kept for the next one) and which of
// that cluster's own vertices it is. Copies of copies do not exist in the format. A root page has no parent to copy from.
Why FindSource(Page& page, const Cluster& c, uint32_t copy, Cluster* source, uint32_t* ownVertex)
{
    const uint32_t which = page.b.U8(c.copyRefs + copy);
    *ownVertex = page.b.U8(c.copyRefs + page.copies + copy);
    const uint32_t from = page.b.U32(c.copyClusters + 4ull * which);
    if (!page.b.ok) return Why::kStream;
    if (from >= page.clusters) return Why::kVertexRef;  // the upper 24 bits name a parent page
    if (source->index != from)
        if (const Why why = LoadCluster(page, from, source); why != Why::kOk) return why;
    return *ownVertex < source->own && source->posPrecision == c.posPrecision ? Why::kOk : Why::kVertexRef;
}

Why ReadPosition(Page& page, const Cluster& c, uint32_t ownVertex, float out[3])
{
    uint64_t bit = 8 * (c.positions + uint64_t{c.posStride} * ownVertex);
    for (uint32_t i = 0; i < 3; ++i) {
        const double v = static_cast<double>(int64_t{c.posStart[i]} + page.b.Bits(bit, c.posBits[i])) * c.posScale;
        bit += c.posBits[i];
        if (!(std::fabs(v) < kMaxPosition)) return Why::kValues;
        out[i] = static_cast<float>(v);
    }
    return page.b.ok ? Why::kOk : Why::kStream;
}

// The strips, walked from the first triangle on. A vertex is new (the next number) or old (5 bits: how far behind the newest).
// A triangle that starts a strip has 0 to 3 old vertices, and they come first. Any other one stands on an edge: its second
// corner is the last corner of the triangle before it; its first is that of the edge a left or right turn leaves open; its
// third is new or old. Every 32nd triangle starts a strip, so that the graphics card can begin there; the counts it needs for
// that are in the page and must agree with ours.
Why DecodeStrips(Page& page, const Cluster& c, uint32_t firstVertex, uint32_t (*out)[3])
{
    Bytes& b = page.b;
    uint32_t made = 0, old = 0, start = 0, left = 0, uses = 0;
    int32_t last = 0, openLeft = 0, openRight = 0;  // last corner; first corner of a left / right turn that comes next
    const auto Old = [&] { return static_cast<int32_t>(made) - 1 - static_cast<int32_t>(b.Bits(8 * c.oldVertices + 5ull * old++, 5)); };
    for (uint32_t t = 0; t < c.triangles; ++t) {
        const uint32_t word = t >> 5, bit = t & 31;
        if (bit == 0) {
            const uint64_t at = page.strips + 12ull * (uint64_t{c.index} * (kClusterTriangles / 32) + word);
            start = b.U32(at);
            left = b.U32(at + 4);
            uses = b.U32(at + 8);
            if (!(start & 1)) return Why::kStrip;
            if (word && (old != (c.copiesBefore >> (10 * word - 10) & 1023) || made != (c.newBefore >> (10 * word - 10) & 1023))) return Why::kStrip;
        }
        const bool isLeft = (left >> bit & 1) != 0, isOld = (uses >> bit & 1) != 0;
        int32_t v[3];
        if (start >> bit & 1) {
            const uint32_t oldCorners = 2u * isLeft + isOld;
            const int32_t next = static_cast<int32_t>(made);
            for (uint32_t i = 0; i < 3; ++i) v[i] = i < oldCorners ? Old() : next + static_cast<int32_t>(i - oldCorners);
            made += 3 - oldCorners;
            openRight = v[0];
            openLeft = v[1];
            last = v[2];
        } else {
            const int32_t third = isOld ? Old() : static_cast<int32_t>(made++);
            v[0] = isLeft ? openLeft : openRight;
            v[1] = isLeft ? third : last;
            v[2] = isLeft ? last : third;
            (isLeft ? openRight : openLeft) = last;
            last = third;
        }
        for (uint32_t i = 0; i < 3; ++i) {
            if (v[i] < 0 || v[i] >= static_cast<int32_t>(c.vertices)) return Why::kStrip;
            out[t][i] = firstVertex + static_cast<uint32_t>(v[i]);
        }
    }
    if (!b.ok) return Why::kStream;
    return made == c.vertices ? Why::kOk : Why::kStrip;  // vertices are numbered in the order they first appear
}

// At most how many connected pieces triangles [begin, end) of a cluster are, from the strips' bits alone. The first triangle of a piece
// shares no corner with an earlier triangle of the range. A triangle that does not start a strip stands on an edge of the one before
// it, so it is only counted as the range's first. A strip's start with old corners shares them with an earlier triangle of the
// cluster, which lies in the range when the range begins at 0. (Corners at the same place under two numbers can only make it fewer.)
uint32_t MostPieces(Page& page, uint32_t cluster, uint32_t begin, uint32_t end)
{
    uint32_t most = 0;
    for (uint32_t word = begin / 32; word * 32 < end; ++word) {
        const uint64_t at = page.strips + 12ull * (uint64_t{cluster} * (kClusterTriangles / 32) + word);
        uint32_t first = page.b.U32(at);
        if (begin == 0) first &= ~(page.b.U32(at + 4) | page.b.U32(at + 8));
        else if (word == begin / 32) first |= 1u << (begin & 31);
        if (word == begin / 32) first &= ~0u << (begin & 31);
        if (end - word * 32 < 32) first &= (1u << (end - word * 32)) - 1;
        most += static_cast<uint32_t>(std::popcount(first));
    }
    return most;
}

// Up to three materials, the triangles sorted by them: two lengths, the third takes the rest.
Why DecodeMaterials(const Cluster& c, uint32_t sectionCount, uint8_t* out)
{
    if (c.material >= kSlowMaterials) return Why::kMaterial;
    const uint32_t first = (c.material >> 18 & 127) + 1, second = c.material >> 25 & 127;
    if (first + second > c.triangles) return Why::kMaterial;
    for (uint32_t t = 0; t < c.triangles; ++t) {
        const uint32_t range = t < first ? 0u : t < first + second ? 1u : 2u;
        const uint32_t material = c.material >> (6 * range) & 63;
        if (material >= sectionCount) return Why::kMaterial;
        out[t] = static_cast<uint8_t>(material);
    }
    return Why::kOk;
}

// How a cluster's own vertices store normal, colour and uvs. Asked only for a cluster that has own vertices: one that holds
// copies alone states a width for a stream it does not have.
Why LoadAttributes(Page& page, const Cluster& c, Attributes* out)
{
    Attributes& a = *out;
    a.cluster = kNone;
    const uint32_t widths = Packed(page, c.index, 1, 3), layout = Packed(page, c.index, 5, 1), uvWidths = Packed(page, c.index, 5, 2);
    const uint32_t stated = Packed(page, c.index, 5, 0) >> 22, colors = Packed(page, c.index, 0, 3), colorMin = Packed(page, c.index, 0, 2);
    a.normalBits = widths >> 24 & 15;
    a.tangentBits = (layout >> 22 & 1) ? 1 + (widths >> 28) : 0;  // skipped: ours are made from the uvs
    a.uvs = layout >> 23 & 7;
    a.colorMode = layout >> 26 & 3;
    if (a.colorMode > 2 || a.uvs > kUvChannels) return Why::kAttributes;
    static_assert(kMaxNormalBits == 15 && kMaxUvBits == 15);      // all a 4-bit field can say
    uint32_t bits = 2 * a.normalBits + a.tangentBits;
    a.allColorBits = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        a.colorBits[i] = colors >> (4 * i) & 15;
        a.colorMin[i] = colorMin >> (8 * i) & 255;
        if (a.colorBits[i] > kMaxColorBits) return Why::kAttributes;
        a.allColorBits += a.colorBits[i];
    }
    bits += a.allColorBits;                      // at most 32
    for (uint32_t ch = 0; ch < page.uvChannels; ++ch) {
        const uint64_t range = page.uvRanges + 32ull * (uint64_t{c.index} * page.uvChannels + ch);
        for (uint32_t i = 0; i < 2; ++i) {
            a.uvBits[ch][i] = uvWidths >> (8 * ch + 4 * i) & 15;
            bits += a.uvBits[ch][i];
            a.uvMin[ch][i] = static_cast<int32_t>(page.b.U32(range + 4 * i));
            a.uvGapStart[ch][i] = page.b.U32(range + 8 + 4 * i);
            a.uvGap[ch][i] = page.b.U32(range + 16 + 4 * i);
        }
        const int32_t precision = static_cast<int32_t>(page.b.U32(range + 24));
        if (ch < a.uvs && (precision < -kMaxUvPrecision || precision > kMaxUvPrecision)) return Why::kAttributes;
        a.uvScale[ch] = ch < a.uvs ? std::ldexp(1.0, -precision) : 0.0;
    }
    if (bits != stated) return Why::kAttributes;
    a.stride = (bits + 7) / 8;
    if (!page.b.Has(c.attributes, uint64_t{a.stride} * c.own) || !page.b.ok) return Why::kStream;
    a.cluster = c.index;
    return Why::kOk;
}

Why ReadAttributes(Page& page, const Cluster& c, const Attributes& a, uint32_t ownVertex, Vertex* out)
{
    uint64_t bit = 8 * (c.attributes + uint64_t{a.stride} * ownVertex);
    const auto Next = [&](uint32_t count) {
        const uint32_t v = page.b.Bits(bit, count);
        bit += count;
        return v;
    };
    // the normal: a point of the octahedron, unfolded to a square
    const uint32_t square = Next(2 * a.normalBits), nx = square & ((1u << a.normalBits) - 1), ny = square >> a.normalBits;
    float x = 0.f, y = 0.f;
    if (a.normalBits) {
        const float step = 2.f / static_cast<float>((1u << a.normalBits) - 1);
        x = static_cast<float>(nx) * step - 1.f;
        y = static_cast<float>(ny) * step - 1.f;
    }
    const float z = 1.f - std::fabs(x) - std::fabs(y), fold = z < 0.f ? (z < -1.f ? 1.f : -z) : 0.f;
    x += x >= 0.f ? -fold : fold;
    y += y >= 0.f ? -fold : fold;
    const float scale = 1.f / std::sqrt(x * x + y * y + z * z);  // the length is never below 0.57
    out->normal[0] = x * scale;
    out->normal[1] = y * scale;
    out->normal[2] = z * scale;
    bit += a.tangentBits;
    uint64_t colors = Next(a.allColorBits);
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t v = a.colorMin[i] + static_cast<uint32_t>(colors & ((1u << a.colorBits[i]) - 1));
        colors >>= a.colorBits[i];
        if (a.colorMode && v > 255) return Why::kValues;
        out->rgba[i] = a.colorMode ? static_cast<uint8_t>(v) : 255;  // mode 0: the mesh has no colours, which means white
    }
    memset(out->uv, 0, sizeof out->uv);
    for (uint32_t ch = 0; ch < page.uvChannels && ch < a.uvs; ++ch) {
        const uint32_t both = Next(a.uvBits[ch][0] + a.uvBits[ch][1]);
        for (uint32_t i = 0; i < 2; ++i) {
            int64_t v = i ? both >> a.uvBits[ch][0] : both & ((1u << a.uvBits[ch][0]) - 1);
            if (v > a.uvGapStart[ch][i]) v += a.uvGap[ch][i];        // the largest unused stretch is left out of the numbers
            const double uv = static_cast<double>(v + a.uvMin[ch][i]) * a.uvScale[ch];
            if (!(std::fabs(uv) <= kMaxUv)) return Why::kValues;
            out->uv[ch][i] = static_cast<float>(uv);
        }
    }
    return page.b.ok ? Why::kOk : Why::kStream;
}

// Tangents from the first uv channel: the sum over a vertex's triangles, made perpendicular to the normal. The sign says on
// which side the bitangent lies. In two passes over the triangles, so that no memory for the bitangents is needed.
struct Gradient { double tangent[3], bitangent[3]; };
bool UvGradient(const Cut& cut, const uint32_t triangle[3], Gradient* out)
{
    const Vertex &a = cut.vertices[triangle[0]], &b = cut.vertices[triangle[1]], &c = cut.vertices[triangle[2]];
    const double u1 = double{b.uv[0][0]} - a.uv[0][0], v1 = double{b.uv[0][1]} - a.uv[0][1];
    const double u2 = double{c.uv[0][0]} - a.uv[0][0], v2 = double{c.uv[0][1]} - a.uv[0][1];
    const double area = u1 * v2 - u2 * v1;
    if (!(std::fabs(area) > 1e-20)) return false;
    const double scale = 1.0 / area;
    for (uint32_t i = 0; i < 3; ++i) {
        const double e1 = double{b.pos[i]} - a.pos[i], e2 = double{c.pos[i]} - a.pos[i];
        out->tangent[i] = (e1 * v2 - e2 * v1) * scale;
        out->bitangent[i] = (e2 * u1 - e1 * u2) * scale;
    }
    return true;
}

void Cross(const float a[3], const float b[3], float out[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

void MakeTangents(Cut* cut)
{
    Gradient g;
    for (uint32_t v = 0; v < cut->vertexCount; ++v)
        for (float& t : cut->vertices[v].tangent) t = 0.f;
    for (uint32_t t = 0; t < cut->triangleCount; ++t)
        if (UvGradient(*cut, cut->indices[t], &g))
            for (const uint32_t v : cut->indices[t])
                for (uint32_t i = 0; i < 3; ++i) cut->vertices[v].tangent[i] += static_cast<float>(g.tangent[i]);
    for (uint32_t v = 0; v < cut->vertexCount; ++v) {
        float *const t = cut->vertices[v].tangent, *const n = cut->vertices[v].normal;
        const double along = double{t[0]} * n[0] + double{t[1]} * n[1] + double{t[2]} * n[2];
        double p[3], square = 0.0;
        for (uint32_t i = 0; i < 3; ++i) {
            p[i] = t[i] - along * n[i];
            square += p[i] * p[i];
        }
        if (square > 1e-24) {
            const double scale = 1.0 / std::sqrt(square);
            for (uint32_t i = 0; i < 3; ++i) t[i] = static_cast<float>(p[i] * scale);
        } else {  // no usable uvs: any direction across the normal
            const float up[3] = {0.f, 0.f, 1.f}, side[3] = {1.f, 0.f, 0.f};
            float any[3];
            Cross(n, std::fabs(n[2]) < 0.9f ? up : side, any);
            const float length = std::sqrt(any[0] * any[0] + any[1] * any[1] + any[2] * any[2]);
            for (uint32_t i = 0; i < 3; ++i) t[i] = any[i] / length;
        }
    }
    for (uint32_t t = 0; t < cut->triangleCount; ++t)
        if (UvGradient(*cut, cut->indices[t], &g))
            for (const uint32_t v : cut->indices[t]) {
                Vertex& o = cut->vertices[v];
                float side[3];
                Cross(o.normal, o.tangent, side);
                o.tangent[3] += static_cast<float>(side[0] * g.bitangent[0] + side[1] * g.bitangent[1] + side[2] * g.bitangent[2]);
            }
    for (uint32_t v = 0; v < cut->vertexCount; ++v) cut->vertices[v].tangent[3] = cut->vertices[v].tangent[3] < 0.f ? -1.f : 1.f;
}

Why ReadPositions(Page& page, uint32_t sectionCount, Cut* out)
{
    Cluster cluster, source;
    for (uint32_t i = 0; i < page.clusters; ++i) {
        if (!InRootCut(page, i)) continue;
        if (const Why why = LoadCluster(page, i, &cluster); why != Why::kOk) return why;
        if (out->vertexCount + cluster.vertices > kMaxCutVertices || out->triangleCount + cluster.triangles > kMaxCutTriangles) return Why::kTooBig;
        for (uint32_t v = 0, own = 0; v < cluster.vertices; ++v) {
            Vertex& o = out->vertices[out->vertexCount + v];
            o = {};
            Why why;
            if (IsCopy(cluster, v)) {
                uint32_t ownVertex;
                why = FindSource(page, cluster, v - own, &source, &ownVertex);
                if (why == Why::kOk) why = ReadPosition(page, source, ownVertex, o.pos);
            } else {
                why = ReadPosition(page, cluster, own++, o.pos);
            }
            if (why != Why::kOk) return why;
        }
        if (const Why why = DecodeStrips(page, cluster, out->vertexCount, out->indices + out->triangleCount); why != Why::kOk) return why;
        if (const Why why = DecodeMaterials(cluster, sectionCount, out->material + out->triangleCount); why != Why::kOk) return why;
        out->vertexCount += cluster.vertices;
        out->triangleCount += cluster.triangles;
    }
    if (!page.b.ok) return Why::kStream;
    return out->triangleCount ? Why::kOk : Why::kEmpty;
}

Why ReadAllAttributes(Page& page, Cut* cut)
{
    Cluster cluster, source;
    Attributes own, copied;
    uint32_t first = 0;
    for (uint32_t i = 0; i < page.clusters; ++i) {
        if (!InRootCut(page, i)) continue;
        if (const Why why = LoadCluster(page, i, &cluster); why != Why::kOk) return why;
        if (first + cluster.vertices > cut->vertexCount) return Why::kAttributes;  // not the page the positions came from
        if (cluster.own)
            if (const Why why = LoadAttributes(page, cluster, &own); why != Why::kOk) return why;
        for (uint32_t v = 0, n = 0; v < cluster.vertices; ++v) {
            Vertex& o = cut->vertices[first + v];
            Why why;
            if (IsCopy(cluster, v)) {
                uint32_t ownVertex;
                why = FindSource(page, cluster, v - n, &source, &ownVertex);
                if (why == Why::kOk && copied.cluster != source.index) why = LoadAttributes(page, source, &copied);
                if (why == Why::kOk) why = ReadAttributes(page, source, copied, ownVertex, &o);
            } else {
                why = ReadAttributes(page, cluster, own, n++, &o);
            }
            if (why != Why::kOk) return why;
        }
        first += cluster.vertices;
    }
    if (!page.b.ok) return Why::kStream;
    return first == cut->vertexCount ? Why::kOk : Why::kAttributes;
}

// ---- pieces ----
struct GridPoint {
    int32_t x, y, z;
    bool operator==(const GridPoint&) const = default;
};
// 0.01 cm, halves to the even number. Out of range and not-a-number give one fixed value, never a trap.
GridPoint ToGrid(const float pos[3])
{
    const auto Round = [](float v) { return _mm_cvtsd_si32(_mm_set_sd(static_cast<double>(v) * 100.0)); };
    return {Round(pos[0]), Round(pos[1]), Round(pos[2])};
}
uint32_t Hash(const GridPoint& p)
{
    uint64_t h = static_cast<uint32_t>(p.x) | static_cast<uint64_t>(static_cast<uint32_t>(p.y)) << 32;
    h = (h ^ h >> 30) * 0xBF58476D1CE4E5B9ull;
    h ^= static_cast<uint32_t>(p.z);
    h = (h ^ h >> 27) * 0x94D049BB133111EBull;
    h = (h ^ h >> 32) * 0xBF58476D1CE4E5B9ull;
    return static_cast<uint32_t>(h >> 40);
}
constexpr uint32_t kTable = 2 * kMaxCutVertices;
static_assert((kTable & (kTable - 1)) == 0);
// The table is at most half full, so a search takes a step or two. A page made to defeat the hash could make it long: after this many
// steps the corner counts as a point of its own (one more piece, nothing worse), so the time stays bounded.
constexpr uint32_t kMaxSteps = 256;

uint32_t Root(uint32_t* parent, uint32_t v)
{
    while (parent[v] != v) v = parent[v] = parent[parent[v]];
    return v;
}

// material == null: all triangles, else only those of `wanted`
// work->point stays valid afterwards (leaf_crown.cpp reads it): the vertex that stands for a vertex's place
uint32_t Pieces(const Vertex* vertices, uint32_t vertexCount, const uint32_t (*indices)[3], uint32_t triangleCount, const uint8_t* material,
                uint32_t wanted, PieceWork* work, uint32_t* pieceOfVertex)
{
    if (vertexCount > kMaxCutVertices) return 0;
    for (uint32_t v = 0; v < vertexCount; ++v) work->point[v] = kNone;
    memset(work->table, 0xFF, sizeof work->table);
    for (uint32_t t = 0; t < triangleCount; ++t) {
        if (material && material[t] != wanted) continue;
        const uint32_t* const corner = indices[t];
        if (corner[0] >= vertexCount || corner[1] >= vertexCount || corner[2] >= vertexCount) continue;
        uint32_t root = kNone;
        for (uint32_t i = 0; i < 3; ++i) {
            const uint32_t v = corner[i];
            uint32_t& point = work->point[v];
            if (point == kNone) {  // the first vertex at a place stands for all others there
                const GridPoint at = ToGrid(vertices[v].pos);
                uint32_t slot = Hash(at) & (kTable - 1);
                point = v;
                for (uint32_t step = 0; step < kMaxSteps; ++step, slot = (slot + 1) & (kTable - 1)) {
                    const uint32_t other = work->table[slot];
                    if (other == kNone) {
                        work->table[slot] = v;
                        break;
                    }
                    if (ToGrid(vertices[other].pos) == at) {
                        point = other;
                        break;
                    }
                }
                if (point == v) work->parent[v] = v;
            }
            const uint32_t mine = Root(work->parent, point);
            if (root == kNone || mine == root) {
                root = mine;
            } else {  // the smaller number wins: the same input always gives the same pieces
                const uint32_t low = mine < root ? mine : root, high = mine < root ? root : mine;
                work->parent[high] = low;
                root = low;
            }
        }
    }
    uint32_t pieces = 0;
    memset(work->table, 0xFF, sizeof work->table);  // from here on: the number of the piece a point's root stands for
    for (uint32_t v = 0; v < vertexCount; ++v) {
        uint32_t piece = kNone;
        if (work->point[v] != kNone) {
            uint32_t& number = work->table[Root(work->parent, work->point[v])];
            if (number == kNone) number = pieces++;
            piece = number;
        }
        pieceOfVertex[v] = piece;
    }
    return pieces;
}

double TriangleArea(const Vertex& a, const Vertex& b, const Vertex& c)
{
    double e1[3], e2[3];
    for (uint32_t i = 0; i < 3; ++i) {
        e1[i] = double{b.pos[i]} - a.pos[i];
        e2[i] = double{c.pos[i]} - a.pos[i];
    }
    const double x = e1[1] * e2[2] - e1[2] * e2[1], y = e1[2] * e2[0] - e1[0] * e2[2], z = e1[0] * e2[1] - e1[1] * e2[0];
    return 0.5 * std::sqrt(x * x + y * y + z * z);
}

}  // namespace

const char* WhyText(Why why)
{
    switch (why) {
    case Why::kOk: return "nothing is wrong";
    case Why::kPageTable: return "the mesh's first Nanite page is missing or has an impossible size";
    case Why::kPageHeader: return "the head of the Nanite page is not as known";
    case Why::kStream: return "a part of the Nanite page lies outside the page";
    case Why::kCluster: return "a cluster has impossible counts or bit widths";
    case Why::kVertexRef: return "a copied vertex names one that is not in the page";
    case Why::kStrip: return "the triangles do not add up";
    case Why::kMaterial: return "a triangle's material is not one of the mesh's sections";
    case Why::kAttributes: return "normals, colours or uvs are not stored as known";
    case Why::kValues: return "a position, colour or uv is out of range";
    case Why::kTooBig: return "too many triangles or vertices";
    case Why::kBounds: return "the mesh's bounds are not usable";
    case Why::kEmpty: return "there are no leaves to work with";
    }
    return "unknown reason";
}

Why DecodePositions(const RootPage& in, Cut* out)
{
    out->vertexCount = out->triangleCount = out->uvChannels = 0;
    Page page;
    Why why = OpenPage(in, &page);
    if (why == Why::kOk) {
        out->uvChannels = page.uvChannels;
        why = ReadPositions(page, in.sectionCount, out);
    }
    if (why != Why::kOk) out->vertexCount = out->triangleCount = out->uvChannels = 0;
    return why;
}

Why DecodeAttributes(const RootPage& in, Cut* cut)
{
    Page page;
    Why why = OpenPage(in, &page);
    if (why == Why::kOk && (cut->vertexCount > kMaxCutVertices || cut->triangleCount > kMaxCutTriangles || cut->uvChannels != page.uvChannels))
        why = Why::kAttributes;
    if (why == Why::kOk) why = ReadAllAttributes(page, cut);
    for (uint32_t t = 0; why == Why::kOk && t < cut->triangleCount; ++t)
        for (const uint32_t v : cut->indices[t])
            if (v >= cut->vertexCount) why = Why::kAttributes;
    if (why == Why::kOk) MakeTangents(cut);
    else cut->vertexCount = cut->triangleCount = cut->uvChannels = 0;
    return why;
}

uint32_t FindPieces(const Vertex* vertices, uint32_t vertexCount, const uint32_t (*indices)[3], uint32_t triangleCount, PieceWork* work,
                    uint32_t* pieceOfVertex)
{
    return Pieces(vertices, vertexCount, indices, triangleCount, nullptr, 0, work, pieceOfVertex);
}

bool WorthALook(uint32_t fallbackTriangles, uint32_t inputTriangles)
{
    return uint64_t{fallbackTriangles} * 100 < inputTriangles && fallbackTriangles <= 20000;
}

Glance GlanceAtPage(const RootPage& in, float minPieceShare)
{
    Page page;
    if (OpenPage(in, &page) != Why::kOk) return Glance::kLook;
    uint32_t triangles[64] = {}, pieces[64] = {};  // by material index: 6 bits
    bool many = false;
    for (uint32_t c = 0; c < page.clusters; ++c) {
        if (!InRootCut(page, c)) continue;
        const uint32_t count = Packed(page, c, 0, 1) & 0xFF, materials = Packed(page, c, 5, 3);
        if (count < 1 || count > kClusterTriangles) return Glance::kLook;
        if (materials >= kSlowMaterials) {
            many = true;
            continue;
        }
        const uint32_t first = (materials >> 18 & 127) + 1, second = first + (materials >> 25 & 127);
        if (second > count) return Glance::kLook;
        const uint32_t ends[4] = {0, first, second, count};
        for (uint32_t i = 0; i < 3; ++i) {
            if (ends[i] == ends[i + 1]) continue;
            const uint32_t material = materials >> (6 * i) & 63;
            triangles[material] += ends[i + 1] - ends[i];
            pieces[material] += MostPieces(page, c, ends[i], ends[i + 1]);
        }
    }
    if (!page.b.ok) return Glance::kLook;
    if (many) return Glance::kManyMaterials;
    for (uint32_t m = 0; m < 64; ++m)  // the comparison of T4 below, with at least as many pieces
        if (triangles[m] && static_cast<float>(pieces[m]) >= minPieceShare * static_cast<float>(triangles[m])) return Glance::kLook;
    return Glance::kNoLoosePieces;
}

// The limits lie in wide gaps (measured on all 18,328 Nanite meshes with "sm_" names): among the sections picked the ray tracing mesh
// keeps at most 12 % of the cut's area, the next leafy one left alone keeps 35 %; and picked sections have at least 0.46 pieces a
// triangle, walls and pillars that lost their area at most 0.18.
uint32_t PickSections(const Cut& cut, uint32_t sectionCount, const PickLimits& limits, PieceWork* work, SectionFacts* sections)
{
    if (sectionCount > kMaxSections || cut.triangleCount > kMaxCutTriangles || cut.vertexCount > kMaxCutVertices) return 0;
    double area[kMaxSections] = {};
    for (uint32_t s = 0; s < sectionCount; ++s) {
        sections[s].cutTriangles = sections[s].pieces = 0;
        sections[s].picked = false;
    }
    for (uint32_t t = 0; t < cut.triangleCount; ++t) {
        const uint32_t s = cut.material[t];
        const uint32_t* const i = cut.indices[t];
        if (s >= sectionCount || i[0] >= cut.vertexCount || i[1] >= cut.vertexCount || i[2] >= cut.vertexCount) continue;
        area[s] += TriangleArea(cut.vertices[i[0]], cut.vertices[i[1]], cut.vertices[i[2]]);
        ++sections[s].cutTriangles;
    }
    uint32_t picked = 0;
    for (uint32_t s = 0; s < sectionCount; ++s) {
        SectionFacts& f = sections[s];
        f.cutArea = static_cast<float>(area[s]);
        // written so that a number that is none (NaN) never picks; a section the ray tracing mesh does not have cannot be repaired
        if (!f.fallbackTriangles || !f.cutTriangles || !(f.cutArea >= limits.minAreaCm2) || !(f.fallbackArea < limits.maxKept * f.cutArea)) continue;
        f.pieces = Pieces(cut.vertices, cut.vertexCount, cut.indices, cut.triangleCount, cut.material, s, work, work->piece);
        if (!(static_cast<float>(f.pieces) >= limits.minPieceShare * static_cast<float>(f.cutTriangles))) continue;
        f.picked = true;
        ++picked;
    }
    return picked;
}

}  // namespace opf::leaf