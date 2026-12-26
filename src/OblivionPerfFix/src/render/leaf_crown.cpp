// S-157 (RayTracedLeavesFix): from the leaves of a mesh's Nanite root page to a crown that stops about as much light as the
// real one. Interface and limits: leaf_repair.h. Pure function on memory: no engine call, no allocation, no log.
//
// The root page holds the coarsest leaves, a few hundred large triangles. Put into the ray tracing mesh as they are they are
// wrong in two ways: parts of the crown are bare (the simplifier dropped whole branches), others are far too dense. In order:
//  1. Clamp: every corner into the mesh's bounds.
//  2. Cards for the bare parts. The Nanite hierarchy, in memory at load, has one box for each group of clusters, and the boxes
//     of the finest level show where the original has geometry. Leaf area per box comes from a 32^3 sum table; a box with too
//     little, or with a bare upper half, is empty. A box the fallback mesh's trunk and branches run through in all three
//     directions is trunk, not leaves. The rest is merged on a coarse grid until the number of cards fits, and each merged box
//     gets two crossed upright triangles of the missing area, which look like the nearest good leaves (the donors).
//  3. Limit: leaf area at most 0.36 x the surface of the bounds. Too much: every connected piece of the root page's leaves
//     shrinks towards its own centre. The cards keep their size, or the tops would be empty again.
// The numbers were chosen offline against the finest leaves of 34 plants. The same steps exist as an
// offline script, and the results are compared with it: so the types and the order of the sums here are the script's.
//
// Damaged data: every index comes from a checked count or goes through ToCell, every loop ends at a count checked before. The one
// loop that could take long, boxes times trunk triangles, has a limit for the product too.
// A hierarchy that cannot be used means no cards, not a refusal.
//
// Credit: the layout of the hierarchy is Unreal Engine 5.3's (Epic Games); shrinking connected leaves towards their centre is
// what UE 5.6 does at cook time (FoliageOverOcclusionBias).
#include "leaf_repair.h"

#include <emmintrin.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace opf::leaf {
namespace {

constexpr uint32_t kMaxNodes = 16384;   // 4 boxes each; the largest of the 34 plants has 1,066
constexpr uint32_t kMaxBoxes = 8192;    // finest boxes; largest 1,763
constexpr uint32_t kMaxTrunk = 4096;    // triangles of the other sections; largest 768
constexpr uint32_t kMaxTrunkTests = 2000000;  // empty boxes x trunk triangles; the 34 plants stay below 750,000
constexpr uint32_t kMaxCards = 400, kMaxWithCards = 900;  // cards; cut and cards together
constexpr uint32_t kMaxCells = kMaxCards / 2;
constexpr int kGrid = 32;               // the sum table's cells along an edge of the bounds
constexpr int kDots = 6;                // a triangle's area goes to the grid in 28 points, 6 steps along an edge
constexpr uint32_t kDotCount = (kDots + 1) * (kDots + 2) / 2;
struct DotWeights {                     // each point's share of the triangle's three corners
    float of[kDotCount][3] = {};
    constexpr DotWeights()
    {
        for (int i = 0, n = 0; i <= kDots; ++i)
            for (int j = 0; j <= kDots - i; ++j, ++n) {
                of[n][0] = static_cast<float>(i / double(kDots));
                of[n][1] = static_cast<float>(j / double(kDots));
                of[n][2] = static_cast<float>((kDots - i - j) / double(kDots));
            }
    }
};
constexpr DotWeights kDotWeights;
constexpr float kFar = 1e7f;            // cm; no mesh is 100 km large

constexpr double kWant = .45;           // leaf area a box should hold, share of the mean area of its sides
constexpr double kEmptyShare = .35;     // empty: less than this share of what it should hold
constexpr double kHalfShare = .2;       // the same for the upper half of a box that is not empty
constexpr double kTrunkSpan = .40;      // trunk: its edges reach over this share of the box on all three axes
constexpr double kTrunkVote = .25;      // a merged box is trunk when its trunk boxes weigh four times the others
constexpr float kLargestBox = .5f;      // a box larger than this share of the mesh says nothing about where leaves are
constexpr float kMargin = 1.05f;
constexpr double kNeedShare = .2;       // no card for less than this share of what the merged box should hold
constexpr float kMergeCells = 16.f, kMergeStep = 1.2f;
constexpr int kMergeTries = 12;
constexpr int kMergeLow = -2, kMergeSide = 22;  // cell numbers -2 to 19: a box's centre may lie 5 % + 1 cm outside
constexpr float kDonorShape = .25f, kDonorSize = .5f;
constexpr double kCardsShare = .6;      // the cards alone may take this share of the allowed area
constexpr float kDefaultLimit = .36f;

struct Box {
    float center[3], extent[3];
    uint16_t cell;
    bool trunk;
};
struct Cell {  // boxes merged to one
    double vote, want;
    float low[3], high[3];
    uint32_t boxes;
};
struct Card {
    double corner[3][3];
    uint32_t donor;  // triangle of the cut
};
struct Donor {
    float middle[3], normal[3];
    uint32_t triangle;
};

}  // namespace

struct CrownWork {
    alignas(16) float trunkLow[3][kMaxTrunk], trunkHigh[3][kMaxTrunk];
    uint32_t trunkTriangle[kMaxTrunk];
    uint32_t sum[kGrid + 1][kGrid + 1][kGrid + 1];
    PieceWork pieceWork;
    uint32_t newIndex[kMaxCutVertices];
    uint32_t piece[kMaxNewVertices], piecePoints[kMaxNewVertices];
    double pieceSum[kMaxNewVertices][3];
    bool pointSeen[kMaxNewVertices];
    Box boxes[kMaxBoxes];
    uint16_t cellAt[kMergeSide * kMergeSide * kMergeSide];
    Cell cells[kMaxCells];
    float uvArea[kMaxWithCards], uvSorted[kMaxWithCards];
    Donor donors[kMaxWithCards];
    Card cards[kMaxCards];
};
static_assert(alignof(CrownWork) <= 16);

namespace {

// Half float to float. Infinity and NaN stay what they are.
float FromHalf(uint32_t half)
{
    const uint32_t sign = (half & 0x8000u) << 16, exponent = half >> 10 & 31, fraction = half & 0x3FFu;
    if (!exponent) {
        const float small = static_cast<float>(fraction) * (1.f / 16777216.f);  // 2^-24
        return sign ? -small : small;
    }
    const uint32_t bits = sign | (exponent == 31 ? 0x7F800000u : (exponent + 112) << 23) | fraction << 13;
    float value;
    memcpy(&value, &bits, 4);
    return value;
}

// Whole part of value inside [low, high], both >= 0; anything that is no number: low.
template <class T> int ToCell(T value, int low, int high)
{
    if (!(value > static_cast<T>(low))) return low;
    return value >= static_cast<T>(high) ? high : static_cast<int>(value);
}
template <class T> int ToCellUp(T value, int low, int high)  // rounded up
{
    const int cell = ToCell(value, low, high);
    return cell < high && static_cast<T>(cell) < value ? cell + 1 : cell;
}

template <class T> double TriangleArea(const T* a, const T* b, const T* c)
{
    const double u[3] = {double(b[0]) - a[0], double(b[1]) - a[1], double(b[2]) - a[2]};
    const double v[3] = {double(c[0]) - a[0], double(c[1]) - a[1], double(c[2]) - a[2]};
    const double x = u[1] * v[2] - u[2] * v[1], y = u[2] * v[0] - u[0] * v[2], z = u[0] * v[1] - u[1] * v[0];
    return std::sqrt(x * x + y * y + z * z) / 2;
}

template <class T> T SideArea(const T e[3])  // mean area of a box's three sides, from its half size
{
    return 4 * (e[0] * e[1] + e[0] * e[2] + e[1] * e[2]) / 3;
}

// The picked section and the numbers its steps share.
struct Section {
    Crown* out;
    uint32_t triangles;                   // of the cut; cards come behind them
    float center[3], extent[3], low[3], high[3], largest;
    float step[3];                        // size of a cell of the sum table
    float unit;                           // cm2 of one count in it
    const float* Corner(uint32_t triangle, int corner) const { return out->vertices[out->indices[triangle][corner]].pos; }
};

// Copies the section's triangles and the vertices they use (in the order of the cut) to the front of *out.
Why CopySection(const CrownInput& in, CrownWork* work, Crown* out)
{
    const Cut& cut = *in.cut;
    if (cut.vertexCount > kMaxCutVertices || cut.triangleCount > kMaxCutTriangles) return Why::kTooBig;
    constexpr uint32_t kUnused = ~0u, kUsed = 0;
    std::fill_n(work->newIndex, cut.vertexCount, kUnused);
    uint32_t triangles = 0, vertices = 0;
    for (uint32_t t = 0; t < cut.triangleCount; ++t) {
        if (cut.material[t] != in.material) continue;
        if (triangles == kMaxNewTriangles) return Why::kTooBig;
        for (int k = 0; k < 3; ++k) {
            const uint32_t v = cut.indices[t][k];
            if (v >= cut.vertexCount) return Why::kVertexRef;
            work->newIndex[v] = kUsed;
            out->indices[triangles][k] = v;
        }
        ++triangles;
    }
    if (!triangles) return Why::kEmpty;
    for (uint32_t v = 0; v < cut.vertexCount; ++v) {
        if (work->newIndex[v] == kUnused) continue;
        if (vertices == kMaxNewVertices) return Why::kTooBig;
        const Vertex& from = cut.vertices[v];
        for (const float p : from.pos)
            if (!(std::fabs(p) < kFar)) return Why::kValues;
        work->newIndex[v] = vertices;
        out->vertices[vertices++] = from;
    }
    for (uint32_t t = 0; t < triangles; ++t)
        for (uint32_t& index : out->indices[t]) index = work->newIndex[index];
    out->vertexCount = vertices;
    out->triangleCount = triangles;
    return Why::kOk;
}

// Leaf area per grid cell, then the sums from the low corner. All counts together stay below 2^30.
bool FillGrid(Section* s, CrownWork* work)
{
    double total = 0;
    for (uint32_t t = 0; t < s->triangles; ++t) total += TriangleArea(s->Corner(t, 0), s->Corner(t, 1), s->Corner(t, 2));
    s->unit = static_cast<float>(total) / 1073741824.f;
    if (!(s->unit > 0)) return false;
    memset(work->sum, 0, sizeof work->sum);
    const __m128 low = _mm_setr_ps(s->low[0], s->low[1], s->low[2], 0), step = _mm_setr_ps(s->step[0], s->step[1], s->step[2], 1);
    const __m128 zero = _mm_setzero_ps(), last = _mm_set1_ps(kGrid - 1);
    for (uint32_t t = 0; t < s->triangles; ++t) {
        const float *a = s->Corner(t, 0), *b = s->Corner(t, 1), *c = s->Corner(t, 2);
        const uint32_t count = static_cast<uint32_t>(static_cast<float>(TriangleArea(a, b, c)) / s->unit / static_cast<float>(kDotCount));
        const __m128 va = _mm_setr_ps(a[0], a[1], a[2], 0), vb = _mm_setr_ps(b[0], b[1], b[2], 0), vc = _mm_setr_ps(c[0], c[1], c[2], 0);
        for (const float(&weight)[3] : kDotWeights.of) {
            const __m128 ab = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(weight[0]), va), _mm_mul_ps(_mm_set1_ps(weight[1]), vb));
            const __m128 dot = _mm_add_ps(ab, _mm_mul_ps(_mm_set1_ps(weight[2]), vc));
            const __m128 cell = _mm_div_ps(_mm_sub_ps(dot, low), step);
            alignas(16) int32_t at[4];  // 0 to 31 whatever the numbers were: max and min return their second value for a NaN
            _mm_store_si128(reinterpret_cast<__m128i*>(at), _mm_cvttps_epi32(_mm_min_ps(_mm_max_ps(cell, zero), last)));
            work->sum[at[0] + 1][at[1] + 1][at[2] + 1] += count;
        }
    }
    for (int x = 1; x <= kGrid; ++x) {
        uint32_t plane[kGrid + 1] = {};
        for (int y = 1; y <= kGrid; ++y) {
            uint32_t* const here = work->sum[x][y];
            const uint32_t* const before = work->sum[x - 1][y];
            for (int z = 1; z <= kGrid; ++z) here[z] += here[z - 1];
            for (int z = 1; z <= kGrid; ++z) {
                plane[z] += here[z];
                here[z] = before[z] + plane[z];
            }
        }
    }
    return true;
}

template <class T> float LeafArea(const Section& s, const CrownWork* work, const T center[3], const T extent[3])
{
    int a[3], b[3];
    for (int k = 0; k < 3; ++k) {
        a[k] = ToCell((center[k] - extent[k] - s.low[k]) / s.step[k] + T(.25), 0, kGrid - 1);
        b[k] = ToCellUp((center[k] + extent[k] - s.low[k]) / s.step[k] - T(.25), a[k] + 1, kGrid);
    }
    const auto& sum = work->sum;
    const uint32_t count = (sum[b[0]][b[1]][b[2]] - sum[a[0]][b[1]][b[2]] - sum[b[0]][a[1]][b[2]] + sum[a[0]][a[1]][b[2]]) -
                           (sum[b[0]][b[1]][a[2]] - sum[a[0]][b[1]][a[2]] - sum[b[0]][a[1]][a[2]] + sum[a[0]][a[1]][a[2]]);
    return static_cast<float>(count) * s.unit;
}

// The boxes of the finest level that are bare, and the bare upper halves of the others. Returns their number, 0 = no cards.
uint32_t FindEmptyBoxes(const Section& s, const CrownInput& in, CrownWork* work)
{
    if (!in.nodes || !in.nodeCount || in.nodeCount > kMaxNodes) return 0;
    const auto isGroup = [](uint32_t misc2) { return misc2 != 0 && misc2 != ~0u; };
    // Finest = its own error is below the smallest parent error of all groups. Asking for the -1 of an original cluster is not
    // enough: some meshes were cooked with their finest levels cut away.
    float smallest = INFINITY;
    for (uint32_t n = 0; n < in.nodeCount; ++n)
        for (int i = 0; i < 4; ++i) {
            if (!isGroup(in.nodes[n].misc2[i])) continue;
            const float parent = FromHalf(in.nodes[n].misc0[i].minMaxError >> 16);
            if (std::isnan(parent)) return 0;  // a damaged table
            smallest = std::min(smallest, parent);
        }
    const float emptyShare = static_cast<float>(kEmptyShare * kWant), halfShare = static_cast<float>(kHalfShare * kWant);
    uint32_t finest = 0, found = 0;
    for (uint32_t n = 0; n < in.nodeCount; ++n)
        for (int i = 0; i < 4; ++i) {
            const HierarchyNode& node = in.nodes[n];
            if (!isGroup(node.misc2[i])) continue;
            const float own = FromHalf(node.misc0[i].minMaxError & 0xFFFF), parent = FromHalf(node.misc0[i].minMaxError >> 16);
            if (!(own < smallest) || !(parent < 65504.f)) continue;  // infinite = the root group, the whole mesh
            Box box = {};
            bool good = true;
            for (int k = 0; k < 3; ++k) {
                const float c = box.center[k] = node.misc0[i].center[k], e = box.extent[k] = node.misc1[i].extent[k];
                good = good && std::fabs(c - s.center[k]) <= s.extent[k] * kMargin + 1.f && e >= 0 && e <= kLargestBox * s.largest;  // false for a NaN
            }
            if (!good) continue;
            if (++finest > kMaxBoxes) return 0;
            if (!(LeafArea(s, work, box.center, box.extent) < emptyShare * SideArea(box.extent))) {
                box.center[2] += box.extent[2] * .5f;
                box.extent[2] *= .5f;
                if (!(LeafArea(s, work, box.center, box.extent) < halfShare * SideArea(box.extent))) continue;
            }
            work->boxes[found++] = box;
        }
    return found;
}

// Bounds of the trunk's triangles, for the quick look in IsTrunk. Triangles with unusable numbers are left out.
uint32_t PrepareTrunk(const CrownInput& in, CrownWork* work)
{
    uint32_t count = 0;
    for (uint32_t t = 0; t < in.trunkCount; ++t) {
        const float(&triangle)[3][3] = in.trunk[t];
        bool good = true;
        for (int k = 0; k < 3; ++k) {
            const float a = triangle[0][k], b = triangle[1][k], c = triangle[2][k];
            good = good && std::fabs(a) < kFar && std::fabs(b) < kFar && std::fabs(c) < kFar;
            work->trunkLow[k][count] = std::min(a, std::min(b, c));
            work->trunkHigh[k][count] = std::max(a, std::max(b, c));
        }
        if (good) work->trunkTriangle[count++] = t;
    }
    for (uint32_t t = count; t % 4; ++t)  // fill up the last four with triangles that are nowhere
        for (int k = 0; k < 3; ++k) {
            work->trunkLow[k][t] = kFar;
            work->trunkHigh[k][t] = -kFar;
        }
    return count;
}

// Do the parts of the trunk's edges inside the box (+ 5 % + 1 cm) reach over 0.4 of its size on all three axes?
bool IsTrunk(const Box& box, const CrownInput& in, const CrownWork* work, uint32_t trunkCount)
{
    float low[3], high[3], need[3];
    __m128 lows[3], highs[3];
    for (int k = 0; k < 3; ++k) {
        low[k] = box.center[k] - box.extent[k] * kMargin - 1.f;
        high[k] = box.center[k] + box.extent[k] * kMargin + 1.f;
        need[k] = 2 * box.extent[k];
        lows[k] = _mm_set1_ps(low[k]);
        highs[k] = _mm_set1_ps(high[k]);
    }
    // the fourth lane is always inside and never counts
    const __m128 boxLow = _mm_setr_ps(low[0], low[1], low[2], -1.f), boxHigh = _mm_setr_ps(high[0], high[1], high[2], 1.f);
    const __m128 tiny = _mm_set1_ps(1e-6f), noSign = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
    __m128 from = _mm_set1_ps(kFar), to = _mm_set1_ps(-kFar);
    for (uint32_t first = 0; first < trunkCount; first += 4) {
        __m128 touch = _mm_castsi128_ps(_mm_set1_epi32(-1));
        for (int k = 0; k < 3; ++k)
            touch = _mm_and_ps(touch, _mm_and_ps(_mm_cmple_ps(_mm_load_ps(&work->trunkLow[k][first]), highs[k]), _mm_cmpge_ps(_mm_load_ps(&work->trunkHigh[k][first]), lows[k])));
        const int mask = _mm_movemask_ps(touch);
        if (!mask) continue;
        for (uint32_t i = 0; i < 4; ++i) {
            if (!(mask >> i & 1)) continue;
            const float(&triangle)[3][3] = in.trunk[work->trunkTriangle[first + i]];
            for (int edge = 0; edge < 3; ++edge) {
                const float *p = triangle[edge], *q = triangle[(edge + 1) % 3];
                const __m128 a = _mm_setr_ps(p[0], p[1], p[2], 0), b = _mm_setr_ps(q[0], q[1], q[2], 0);
                __m128 d = _mm_sub_ps(b, a);
                const __m128 flat = _mm_cmplt_ps(_mm_and_ps(d, noSign), tiny);
                d = _mm_or_ps(_mm_and_ps(flat, tiny), _mm_andnot_ps(flat, d));
                const __m128 t0 = _mm_div_ps(_mm_sub_ps(boxLow, a), d), t1 = _mm_div_ps(_mm_sub_ps(boxHigh, a), d);
                alignas(16) float in0[4], in1[4];
                _mm_store_ps(in0, _mm_min_ps(t0, t1));
                _mm_store_ps(in1, _mm_max_ps(t0, t1));
                const float enter = std::max(std::max(in0[0], std::max(in0[1], in0[2])), 0.f), leave = std::min(std::min(in1[0], std::min(in1[1], in1[2])), 1.f);
                if (!(enter <= leave)) continue;
                const __m128 p0 = _mm_add_ps(a, _mm_mul_ps(d, _mm_set1_ps(enter))), p1 = _mm_add_ps(a, _mm_mul_ps(d, _mm_set1_ps(leave)));
                from = _mm_min_ps(from, _mm_min_ps(p0, p1));
                to = _mm_max_ps(to, _mm_max_ps(p0, p1));
            }
        }
        alignas(16) float reach[4];
        _mm_store_ps(reach, _mm_sub_ps(to, from));
        bool all = true;
        for (int k = 0; k < 3; ++k) all = all && static_cast<double>(std::min(reach[k], need[k]) / (need[k] + .1f)) >= kTrunkSpan;
        if (all) return true;
    }
    return false;
}

// Merges the empty boxes on a grid coarse enough for at most maxCells of them, without the trunk's. Returns the number of
// cells, in the order of their place (z, then y, then x). Cells without boxes are left out.
uint32_t MergeBoxes(const Section& s, CrownWork* work, uint32_t boxCount, uint32_t maxCells)
{
    float size = 2 * s.largest / kMergeCells;
    uint32_t cells = 0;
    for (int attempt = 0;; ++attempt, size *= kMergeStep) {
        if (attempt == kMergeTries) return 0;
        memset(work->cellAt, 0, sizeof work->cellAt);
        cells = 0;
        for (uint32_t b = 0; b < boxCount; ++b) {
            Box& box = work->boxes[b];
            uint32_t at = 0;
            for (int k = 2; k >= 0; --k) {
                const float place = (box.center[k] - s.low[k]) / size;
                const int cell = place < 0 ? -ToCellUp(-place, 0, -kMergeLow) : ToCell(place, 0, kMergeSide - 1 + kMergeLow);
                at = at * kMergeSide + static_cast<uint32_t>(cell - kMergeLow);
            }
            box.cell = static_cast<uint16_t>(at);
            if (!work->cellAt[at]) work->cellAt[at] = 1, ++cells;
        }
        if (cells <= maxCells) break;
    }
    uint32_t next = 0;
    for (uint16_t& at : work->cellAt)
        if (at) at = static_cast<uint16_t>(next++);
    for (uint32_t c = 0; c < cells; ++c) work->cells[c] = {0, 0, {kFar, kFar, kFar}, {-kFar, -kFar, -kFar}, 0};
    for (uint32_t b = 0; b < boxCount; ++b) {
        Box& box = work->boxes[b];
        box.cell = work->cellAt[box.cell];
        Cell& cell = work->cells[box.cell];
        const float side = SideArea(box.extent);
        cell.vote += box.trunk ? -kTrunkVote * side : side;
        if (box.trunk) continue;
        cell.want += static_cast<float>(kWant) * side;
        ++cell.boxes;
        for (int k = 0; k < 3; ++k) {
            cell.low[k] = std::min(cell.low[k], box.center[k] - box.extent[k]);
            cell.high[k] = std::max(cell.high[k], box.center[k] + box.extent[k]);
        }
    }
    uint32_t kept = 0;
    for (uint32_t c = 0; c < cells; ++c)
        if (work->cells[c].boxes && work->cells[c].vote > 0) work->cells[kept++] = work->cells[c];
    return kept;
}

// Triangles that show a good piece of the leaf texture: well shaped there and at least half as large as the one at the 75 %
// rank. A sliver or a few texels blown up to a card would be a flat patch.
uint32_t FindDonors(const Section& s, CrownWork* work)
{
    uint32_t shaped = 0;
    float largest = 0;
    for (uint32_t t = 0; t < s.triangles; ++t) {
        const uint32_t* const index = s.out->indices[t];
        const float *uv0 = s.out->vertices[index[0]].uv[0], *uv1 = s.out->vertices[index[1]].uv[0], *uv2 = s.out->vertices[index[2]].uv[0];
        const float a[2] = {uv1[0] - uv0[0], uv1[1] - uv0[1]}, b[2] = {uv2[0] - uv0[0], uv2[1] - uv0[1]}, c[2] = {a[0] - b[0], a[1] - b[1]};
        const float area = std::fabs(a[0] * b[1] - a[1] * b[0]);
        const float side = std::max(std::max(a[0] * a[0] + a[1] * a[1], b[0] * b[0] + b[1] * b[1]), c[0] * c[0] + c[1] * c[1]);
        const bool good = std::isfinite(side) && area >= kDonorShape * side;  // false for a NaN
        work->uvArea[t] = good ? area : -1.f;
        if (!good) continue;
        work->uvSorted[shaped++] = area;
        largest = std::max(largest, area);
    }
    if (!(largest > 0)) return 0;
    float* const rank = work->uvSorted + shaped * 3 / 4;
    std::nth_element(work->uvSorted, rank, work->uvSorted + shaped);
    const float least = kDonorSize * *rank;
    uint32_t count = 0;
    for (uint32_t t = 0; t < s.triangles; ++t) {
        if (work->uvArea[t] < 0 || !(work->uvArea[t] >= least)) continue;
        const float *a = s.Corner(t, 0), *b = s.Corner(t, 1), *c = s.Corner(t, 2);
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        const float length = std::max(std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1e-9f);
        Donor& donor = work->donors[count++];
        donor.triangle = t;
        for (int k = 0; k < 3; ++k) {
            donor.normal[k] = n[k] / length;
            donor.middle[k] = (a[k] + b[k] + c[k]) / 3;
        }
    }
    return count;
}

// Two crossed cards for every merged box that misses enough leaves. Returns the number of cards.
uint32_t PlaceCards(const Section& s, CrownWork* work, uint32_t cellCount, uint32_t donorCount)
{
    const double root3 = std::sqrt(3.0);
    uint32_t cards = 0, placed = 0;
    for (uint32_t c = 0; c < cellCount; ++c) {
        const Cell& cell = work->cells[c];
        double center[3], extent[3];
        for (int k = 0; k < 3; ++k) {
            center[k] = (static_cast<double>(cell.low[k]) + cell.high[k]) / 2;
            extent[k] = (static_cast<double>(cell.high[k]) - cell.low[k]) / 2;
        }
        const double side = SideArea(extent);
        const double need = std::min(cell.want, kWant * side) - std::min<double>(LeafArea(s, work, center, extent), kEmptyShare * kWant * side);
        if (!(need >= kNeedShare * kWant * side)) continue;
        // the two nearest donors, the earlier one if equally near
        double near0 = INFINITY, near1 = INFINITY;
        uint32_t donor0 = 0, donor1 = 0;
        for (uint32_t d = 0; d < donorCount; ++d) {
            const double x = work->donors[d].middle[0] - center[0], y = work->donors[d].middle[1] - center[1], z = work->donors[d].middle[2] - center[2];
            const double distance = x * x + y * y + z * z;
            if (distance < near0) near1 = near0, donor1 = donor0, near0 = distance, donor0 = d;
            else if (distance < near1) near1 = distance, donor1 = d;
        }
        if (donorCount == 1) donor1 = donor0;
        const double radius = std::sqrt(need / 2 * 4 / (3 * root3));  // of an equal-sided triangle of half the missing area
        for (uint32_t n = 0; n < 2; ++n) {
            const Donor& donor = work->donors[n ? donor1 : donor0];
            // level direction in the donor's plane; the second card stands across it
            double along[2] = {donor.normal[1], -static_cast<double>(donor.normal[0])};
            const double length = std::sqrt(along[0] * along[0] + along[1] * along[1]);
            if (length > 1e-3) along[0] /= length, along[1] /= length;
            else along[0] = 1, along[1] = 0;
            if (n) {
                const double x = along[0];
                along[0] = -along[1];
                along[1] = x;
            }
            const double tip = (placed + n) & 1 ? -radius : radius, wide = radius * root3 / 2;  // tip up and down in turn
            Card& card = work->cards[cards++];
            card.donor = donor.triangle;
            const double corner[3][3] = {{0, 0, tip}, {along[0] * wide, along[1] * wide, -tip / 2}, {-along[0] * wide, -along[1] * wide, -tip / 2}};
            for (int i = 0; i < 3; ++i)
                for (int k = 0; k < 3; ++k) {
                    const double inBox = std::clamp(center[k] + corner[i][k], center[k] - extent[k] * 1.05, center[k] + extent[k] * 1.05);
                    card.corner[i][k] = std::clamp<double>(inBox, s.low[k], s.high[k]);
                }
        }
        ++placed;
    }
    return cards;
}

uint32_t MakeCards(const Section& section, const CrownInput& in, CrownWork* work)
{
    Section s = section;
    if (s.triangles + 2 > kMaxWithCards) return 0;
    const uint32_t maxCells = std::min(kMaxCards, kMaxWithCards - s.triangles) / 2;
    const uint32_t trunkGiven = in.trunk ? in.trunkCount : 0;
    if (trunkGiven > kMaxTrunk || !FillGrid(&s, work)) return 0;
    const uint32_t boxes = FindEmptyBoxes(s, in, work);
    if (!boxes) return 0;
    const uint32_t trunk = trunkGiven ? PrepareTrunk(in, work) : 0;
    if (static_cast<uint64_t>(boxes) * trunk > kMaxTrunkTests) return 0;  // would hold up the loading thread
    if (trunk)
        for (uint32_t b = 0; b < boxes; ++b) work->boxes[b].trunk = IsTrunk(work->boxes[b], in, work, trunk);
    const uint32_t cells = MergeBoxes(s, work, boxes, maxCells);
    if (!cells) return 0;
    const uint32_t donors = FindDonors(s, work);
    return donors ? PlaceCards(s, work, cells, donors) : 0;
}

// Middle of every connected piece: the mean of its points, each counted once however many vertices share it.
bool FindMiddles(const Crown& crown, CrownWork* work, uint32_t pieces)
{
    if (pieces > crown.vertexCount) return false;
    memset(work->pieceSum, 0, pieces * sizeof work->pieceSum[0]);
    memset(work->piecePoints, 0, pieces * sizeof work->piecePoints[0]);
    memset(work->pointSeen, 0, crown.vertexCount);
    for (uint32_t v = crown.vertexCount; v-- > 0;) {
        const uint32_t piece = work->piece[v], point = work->pieceWork.point[v];
        if (piece >= pieces || point >= crown.vertexCount) return false;
        if (work->pointSeen[point]) continue;
        work->pointSeen[point] = true;
        ++work->piecePoints[piece];
        for (int k = 0; k < 3; ++k) work->pieceSum[piece][k] += crown.vertices[v].pos[k];
    }
    for (uint32_t p = 0; p < pieces; ++p)
        for (double& sum : work->pieceSum[p]) sum /= std::max(work->piecePoints[p], 1u);
    return true;
}

// Writes the cards behind the cut: everything but the position is the donor's, the front is the side its normals point to.
void AppendCards(Crown* out, const CrownWork* work, uint32_t cards, double scale)
{
    for (uint32_t c = 0; c < cards; ++c) {
        const Card& card = work->cards[c];
        const uint32_t* const from = out->indices[card.donor];
        double corner[3][3], normal[3] = {};
        for (int k = 0; k < 3; ++k) {
            const double middle = (card.corner[0][k] + card.corner[1][k] + card.corner[2][k]) / 3;
            for (int i = 0; i < 3; ++i) {
                corner[i][k] = middle + (card.corner[i][k] - middle) * scale;
                normal[k] += out->vertices[from[i]].normal[k];
            }
        }
        const uint32_t first = out->vertexCount;
        for (int i = 0; i < 3; ++i) {
            Vertex& vertex = out->vertices[first + i];
            vertex = out->vertices[from[i]];
            for (int k = 0; k < 3; ++k) vertex.pos[k] = static_cast<float>(corner[i][k]);
        }
        const double u[3] = {corner[1][0] - corner[0][0], corner[1][1] - corner[0][1], corner[1][2] - corner[0][2]};
        const double v[3] = {corner[2][0] - corner[0][0], corner[2][1] - corner[0][1], corner[2][2] - corner[0][2]};
        const double facing = (u[1] * v[2] - u[2] * v[1]) * normal[0] + (u[2] * v[0] - u[0] * v[2]) * normal[1] + (u[0] * v[1] - u[1] * v[0]) * normal[2];
        uint32_t* const index = out->indices[out->triangleCount++];
        index[0] = first;
        index[1] = first + (facing < 0 ? 2 : 1);
        index[2] = first + (facing < 0 ? 1 : 2);
        out->vertexCount += 3;
    }
}

}  // namespace

uint32_t CrownWorkBytes() { return sizeof(CrownWork); }

Why BuildCrown(const CrownInput& in, CrownWork* work, Crown* out)
{
    out->vertexCount = out->triangleCount = out->cards = 0;
    out->areaCm2 = 0;
    out->pieceScale = 1;
    for (int k = 0; k < 3; ++k) out->boxMin[k] = out->boxMax[k] = 0;

    Section s = {out};
    double low[3], high[3];
    for (int k = 0; k < 3; ++k) {
        const float c = in.center[k], e = in.extent[k];
        if (!(std::fabs(c) < kFar) || !(e > 0 && e < kFar)) return Why::kBounds;
        s.center[k] = c;
        s.extent[k] = e;
        s.low[k] = c - e;
        s.high[k] = c + e;
        s.step[k] = 2 * e / kGrid;
        s.largest = std::max(s.largest, e);
        low[k] = static_cast<double>(c) - e;
        high[k] = static_cast<double>(c) + e;
        if (!(s.step[k] > 0)) return Why::kBounds;
    }
    const auto refuse = [out](Why why) { out->vertexCount = out->triangleCount = out->cards = 0; return why; };
    if (const Why why = CopySection(in, work, out); why != Why::kOk) return refuse(why);
    s.triangles = out->triangleCount;

    // the pieces as the mesh has them, before the clamp can press two of them together
    const uint32_t pieces = FindPieces(out->vertices, out->vertexCount, out->indices, out->triangleCount, &work->pieceWork, work->piece);
    for (uint32_t v = 0; v < out->vertexCount; ++v)
        for (int k = 0; k < 3; ++k) out->vertices[v].pos[k] = static_cast<float>(std::clamp<double>(out->vertices[v].pos[k], low[k], high[k]));
    double cutArea = 0;
    for (uint32_t t = 0; t < s.triangles; ++t) cutArea += TriangleArea(s.Corner(t, 0), s.Corner(t, 1), s.Corner(t, 2));
    if (!(cutArea > 0)) return refuse(Why::kEmpty);

    const uint32_t cards = out->vertexCount + 3 * kMaxCards <= kMaxNewVertices ? MakeCards(s, in, work) : 0;
    double cardArea = 0;
    for (uint32_t c = 0; c < cards; ++c) cardArea += TriangleArea(work->cards[c].corner[0], work->cards[c].corner[1], work->cards[c].corner[2]);

    const double allowed = (in.limit > 0 ? in.limit : kDefaultLimit) * 8.0 *
                           (static_cast<double>(s.extent[0]) * s.extent[1] + static_cast<double>(s.extent[0]) * s.extent[2] + static_cast<double>(s.extent[1]) * s.extent[2]);
    double cardScale = 1;
    if (cutArea + cardArea > allowed) {
        if (cardArea > 0) cardScale = std::min(1.0, std::sqrt(kCardsShare * allowed / cardArea));
        const double pieceScale = std::min(1.0, std::sqrt((allowed - cardArea * cardScale * cardScale) / cutArea));
        if (!FindMiddles(*out, work, pieces)) return refuse(Why::kVertexRef);
        for (uint32_t v = 0; v < out->vertexCount; ++v)
            for (int k = 0; k < 3; ++k) {
                const double middle = work->pieceSum[work->piece[v]][k];
                out->vertices[v].pos[k] = static_cast<float>(middle + (out->vertices[v].pos[k] - middle) * pieceScale);
            }
        out->pieceScale = static_cast<float>(pieceScale);
    }
    AppendCards(out, work, cards, cardScale);
    out->cards = cards;

    double area = 0;
    for (uint32_t t = 0; t < out->triangleCount; ++t) area += TriangleArea(s.Corner(t, 0), s.Corner(t, 1), s.Corner(t, 2));
    out->areaCm2 = static_cast<float>(area);
    for (int k = 0; k < 3; ++k) out->boxMin[k] = out->boxMax[k] = out->vertices[0].pos[k];
    for (uint32_t v = 1; v < out->vertexCount; ++v)
        for (int k = 0; k < 3; ++k) {
            out->boxMin[k] = std::min(out->boxMin[k], out->vertices[v].pos[k]);
            out->boxMax[k] = std::max(out->boxMax[k], out->vertices[v].pos[k]);
        }
    return Why::kOk;
}

}  // namespace opf::leaf
