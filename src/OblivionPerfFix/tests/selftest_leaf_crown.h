// Self-test of leaf_crown.cpp (RayTracedLeavesFix, S-157), included by selftest.cpp: BuildCrown on made-up trees. No game data
// and no game exe; the comparison with the offline scripts on the real plants is done in the lab.
#pragma once

#include "../src/render/leaf_repair.h"

#include <cmath>
#include <memory>
#include <random>
#include <vector>

namespace leafcrown {
using namespace opf::leaf;

constexpr uint32_t kFine = 0x3C000000u;    // half floats: own error 0, parent error 1 = a group of the finest level
constexpr uint32_t kCoarse = 0x40003C00u;  // own error 1, parent error 2
constexpr uint32_t kGroup = 0x00001008u;   // any value that is neither 0 (unused) nor ~0 (inner node)

struct Free { void operator()(void* p) const { _aligned_free(p); } };

struct Tree {
    std::unique_ptr<Cut> cut = std::make_unique<Cut>();
    std::unique_ptr<Crown> out = std::make_unique<Crown>();
    std::unique_ptr<void, Free> work{_aligned_malloc(CrownWorkBytes(), 16)};
    std::vector<HierarchyNode> nodes;
    std::vector<float> trunk;  // 9 per triangle
    CrownInput in;
    uint32_t slot = 0;

    explicit Tree(float halfSize = 100.f)
    {
        memset(work.get(), 0xA5, CrownWorkBytes());  // any content is allowed
        in.cut = cut.get();
        in.material = 1;
        for (float& e : in.extent) e = halfSize;
    }
    // one leaf: a right-angled triangle with two sides of `size` in the plane z = const, three vertices of its own
    void Leaf(float x, float y, float z, float size, uint8_t material = 1)
    {
        const uint32_t v = cut->vertexCount, t = cut->triangleCount++;
        const float corner[3][2] = {{0, 0}, {1, 0}, {0, 1}};
        for (uint32_t i = 0; i < 3; ++i) {
            Vertex& vertex = cut->vertices[v + i];
            vertex = {};
            vertex.pos[0] = x + corner[i][0] * size;
            vertex.pos[1] = y + corner[i][1] * size;
            vertex.pos[2] = z;
            vertex.normal[1] = t & 1 ? -1.f : 1.f;
            vertex.tangent[0] = 1;
            vertex.tangent[3] = -1;
            vertex.rgba[0] = static_cast<uint8_t>(t);
            vertex.rgba[1] = static_cast<uint8_t>(i);
            for (auto& uv : vertex.uv) uv[0] = corner[i][0], uv[1] = corner[i][1];
            cut->indices[t][i] = v + i;
        }
        cut->material[t] = material;
        cut->vertexCount += 3;
    }
    void Group(float x, float y, float z, float half, uint32_t errors = kFine)
    {
        if (slot % 4 == 0) nodes.push_back({});
        HierarchyNode& node = nodes.back();
        const uint32_t i = slot++ % 4;
        const float center[3] = {x, y, z};
        for (int k = 0; k < 3; ++k) node.misc0[i].center[k] = center[k], node.misc1[i].extent[k] = half;
        node.misc0[i].minMaxError = errors;
        node.misc1[i].child = ~0u;
        node.misc2[i] = kGroup;
    }
    void Trunk(float x0, float y0, float z0, float x1, float y1, float z1, float x2, float y2, float z2)
    {
        for (const float v : {x0, y0, z0, x1, y1, z1, x2, y2, z2}) trunk.push_back(v);
    }
    Why Build()
    {
        in.nodes = nodes.empty() ? nullptr : nodes.data();
        in.nodeCount = static_cast<uint32_t>(nodes.size());
        in.trunk = trunk.empty() ? nullptr : reinterpret_cast<const float(*)[3][3]>(trunk.data());
        in.trunkCount = static_cast<uint32_t>(trunk.size() / 9);
        return BuildCrown(in, static_cast<CrownWork*>(work.get()), out.get());
    }
    float Surface() const { return 8 * (in.extent[0] * in.extent[1] + in.extent[0] * in.extent[2] + in.extent[1] * in.extent[2]); }
    float CardArea() const
    {
        double area = 0;
        for (uint32_t t = out->triangleCount - out->cards; t < out->triangleCount; ++t) {
            const float *a = out->vertices[out->indices[t][0]].pos, *b = out->vertices[out->indices[t][1]].pos, *c = out->vertices[out->indices[t][2]].pos;
            const double u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            area += std::sqrt(std::pow(u[1] * v[2] - u[2] * v[1], 2) + std::pow(u[2] * v[0] - u[0] * v[2], 2) + std::pow(u[0] * v[1] - u[1] * v[0], 2)) / 2;
        }
        return static_cast<float>(area);
    }
    // everything a caller may rely on, whatever the input was
    bool Sound(Why why) const
    {
        const Crown& c = *out;
        if (why != Why::kOk) return !c.vertexCount && !c.triangleCount && !c.cards;
        if (!c.triangleCount || c.triangleCount > kMaxNewTriangles || c.vertexCount > kMaxNewVertices || c.cards > 400 || c.cards > c.triangleCount) return false;
        if (c.cards && c.triangleCount > 900) return false;
        if (!std::isfinite(c.areaCm2) || !(c.pieceScale > 0 && c.pieceScale <= 1)) return false;
        if (c.areaCm2 > in.limit * Surface() * 1.001f) return false;
        for (uint32_t t = 0; t < c.triangleCount; ++t)
            for (const uint32_t index : c.indices[t])
                if (index >= c.vertexCount) return false;
        for (uint32_t v = 0; v < c.vertexCount; ++v)
            for (int k = 0; k < 3; ++k) {
                const float p = c.vertices[v].pos[k];
                if (!(std::fabs(p - in.center[k]) <= in.extent[k] + .01f) || p < c.boxMin[k] || p > c.boxMax[k]) return false;
            }
        return true;
    }
};

// 5 x 5 leaves low in the tree with one group box around each corner of the crown's lower half, and four bare boxes on top
static void LeafyBelow(Tree* tree)
{
    for (int x = -2; x <= 2; ++x)
        for (int y = -2; y <= 2; ++y) tree->Leaf(x * 36.f - 14, y * 36.f - 14, -50, 28);
    for (const float x : {-40.f, 40.f})
        for (const float y : {-40.f, 40.f}) {
            tree->Group(x, y, -50, 30);
            tree->Group(x, y, 60, 20);
        }
}

static bool Near(double a, double b, double tolerance) { return std::fabs(a - b) <= tolerance; }

// Same input, same bytes, whatever the scratch memory held.
static bool Repeats(Tree* tree, Why why)
{
    const auto first = std::make_unique<Crown>(*tree->out);
    memset(tree->work.get(), 0x5A, CrownWorkBytes());
    return tree->Build() == why && !memcmp(first.get(), tree->out.get(), offsetof(Crown, vertices)) &&
           !memcmp(first->vertices, tree->out->vertices, first->vertexCount * sizeof(Vertex)) &&
           !memcmp(first->indices, tree->out->indices, first->triangleCount * sizeof first->indices[0]);
}

// Corners of the cards that lie in the box (5 % larger, as the rule allows).
static uint32_t CardCornersIn(const Tree& tree, float x, float y, float z, float half)
{
    const Crown& c = *tree.out;
    uint32_t inside = 0;
    for (uint32_t v = c.vertexCount - 3 * c.cards; v < c.vertexCount; ++v) {
        const float* const p = c.vertices[v].pos;
        const float reach = half * 1.05f + .01f;
        inside += std::fabs(p[0] - x) <= reach && std::fabs(p[1] - y) <= reach && std::fabs(p[2] - z) <= reach;
    }
    return inside;
}

static void CutTests()
{
    {
        Tree tree;
        tree.Leaf(0, 0, 0, 10, 0);  // another section's
        tree.Leaf(-20, 5, 30, 20);
        tree.Leaf(40, 5, 30, 20);
        const Why why = tree.Build();
        const Crown& c = *tree.out;
        Check(why == Why::kOk && c.triangleCount == 2 && c.vertexCount == 6 && !c.cards && c.pieceScale == 1 && Near(c.areaCm2, 400, .01) &&
                  !memcmp(c.vertices, tree.cut->vertices + 3, 6 * sizeof(Vertex)) && c.indices[1][2] == 5 && c.boxMin[0] == -20 && c.boxMax[0] == 60 && tree.Sound(why),
              "leafcrown: below the limit only the picked section is copied, nothing is moved");
    }
    {
        // two triangles with a common edge and six vertices, and a single leaf: the two are one piece with four points
        Tree tree;
        tree.Leaf(0, 0, 0, 40);
        tree.Leaf(0, 0, 0, 40);
        float* const corner = tree.cut->vertices[3].pos;
        corner[0] = corner[1] = 60;
        tree.Leaf(-60, -60, 20, 40);
        tree.in.limit = 1600.f / tree.Surface();  // half of the 3,200 cm2
        const Why why = tree.Build();
        const Crown& c = *tree.out;
        const double s = std::sqrt(.5);
        Check(why == Why::kOk && Near(c.pieceScale, s, 1e-5) && Near(c.areaCm2, 1600, .1) && Near(c.vertices[0].pos[0], 25 - 25 * s, 1e-3) && Near(c.vertices[3].pos[0], 25 + 35 * s, 1e-3) &&
                  Near(c.vertices[6].pos[0], -60 + 40 / 3. * (1 - s), 1e-3) && tree.Sound(why),
              "leafcrown: above the limit every connected piece shrinks towards the mean of its points, each counted once");
    }
    {
        Tree tree;
        tree.Leaf(80, 0, 0, 60);
        const Why why = tree.Build();
        Check(why == Why::kOk && tree.out->vertices[1].pos[0] == 100 && tree.out->vertices[0].pos[0] == 80 && tree.Sound(why), "leafcrown: corners outside the bounds are moved onto them");
    }
    int bad = 0;
    for (int i = 0; i < 9; ++i) {
        Tree tree;
        tree.Leaf(0, 0, 0, 20);
        Why want = Why::kBounds;
        switch (i) {
        case 0: tree.in.extent[1] = 0; break;
        case 1: tree.in.extent[2] = -5; break;
        case 2: tree.in.extent[0] = NAN; break;
        case 3: tree.in.center[0] = INFINITY; break;
        case 4: tree.cut->indices[0][1] = 3, want = Why::kVertexRef; break;
        case 5: tree.cut->vertices[1].pos[2] = NAN, want = Why::kValues; break;
        case 6: tree.in.material = 2, want = Why::kEmpty; break;
        case 7: tree.cut->indices[0][1] = 0, want = Why::kEmpty; break;  // no area
        case 8: tree.cut->triangleCount = kMaxCutTriangles + 1, want = Why::kTooBig; break;
        }
        const Why why = tree.Build();
        if (why != want || !tree.Sound(why)) bad |= 1 << i;
    }
    if (bad) printf("  leafcrown: failed refusals 0x%X\n", bad);
    Check(!bad, "leafcrown: unusable bounds, indices, positions and empty sections are refused");
}

static void CardTests()
{
    {
        Tree tree;
        LeafyBelow(&tree);
        const Why why = tree.Build();
        const Crown& c = *tree.out;
        uint32_t inside[4], n = 0;
        for (const float x : {-40.f, 40.f})
            for (const float y : {-40.f, 40.f}) inside[n++] = CardCornersIn(tree, x, y, 60, 20);
        Check(why == Why::kOk && c.cards == 8 && c.triangleCount == 33 && c.pieceScale == 1 && inside[0] == 6 && inside[1] == 6 && inside[2] == 6 && inside[3] == 6 && tree.Sound(why),
              "leafcrown: two cards in each bare box, none in the leafy ones");
        Check(Near(tree.CardArea(), 4 * .45 * 1600, 1), "leafcrown: the cards have the area the boxes miss");
        bool copied = true, front = true, two = true;
        for (uint32_t v = 75; v < c.vertexCount; v += 6) two = two && c.vertices[v].rgba[0] != c.vertices[v + 3].rgba[0];
        Check(two, "leafcrown: the two cards of a box look like two different leaves");
        for (uint32_t t = 25; t < c.triangleCount; ++t) {
            const uint32_t first = 75 + (t - 25) * 3;
            const uint32_t donor = c.vertices[first].rgba[0];
            for (uint32_t i = 0; i < 3 && copied; ++i)
                copied = donor < 25 && !memcmp(c.vertices[first + i].normal, tree.cut->vertices[donor * 3 + i].normal, sizeof(Vertex) - offsetof(Vertex, normal));
            const float *a = c.vertices[c.indices[t][0]].pos, *b = c.vertices[c.indices[t][1]].pos, *d = c.vertices[c.indices[t][2]].pos;
            // only the y part of the card's normal counts: the leaves' normals point along y
            const float y = (b[2] - a[2]) * (d[0] - a[0]) - (b[0] - a[0]) * (d[2] - a[2]);
            if (std::fabs(y) > 1) front = front && y * c.vertices[first].normal[1] > 0;
        }
        Check(copied, "leafcrown: a card has its donor's normals, tangents, colours and uvs");
        Check(front, "leafcrown: a card faces the way its normals point");
        Check(Repeats(&tree, why), "leafcrown: the same input gives the same bytes");
    }
    {
        Tree tree;
        LeafyBelow(&tree);
        tree.Trunk(20, 20, 40, 60, 60, 80, 20, 60, 60);      // right through the box at 40, 40
        tree.Trunk(-40, -40, 0, -40, -40, 100, -39, -40, 50);  // a thin upright stem in the one at -40, -40
        tree.Trunk(NAN, 0, 0, 1, 1, 1, 2, INFINITY, 2);
        const Why why = tree.Build();
        Check(why == Why::kOk && tree.out->cards == 6 && CardCornersIn(tree, 40, 40, 60, 20) == 0 && CardCornersIn(tree, -40, -40, 60, 20) == 6 && tree.Sound(why),
              "leafcrown: a box full of trunk stays as it is, one with a thin stem gets cards");
    }
    {
        Tree tree;
        for (int x = -1; x <= 1; ++x)
            for (int y = -1; y <= 1; ++y) tree.Leaf(x * 27.f - 13, y * 27.f - 13, -20, 26);
        tree.Group(0, 0, 0, 40);
        const Why why = tree.Build();
        bool above = true;
        for (uint32_t v = 27; v < tree.out->vertexCount; ++v) above = above && tree.out->vertices[v].pos[2] >= -1.01f;
        Check(why == Why::kOk && tree.out->cards == 2 && above && tree.Sound(why), "leafcrown: a box with leaves only below gets cards in its upper half");
    }
    {
        Tree tree;
        for (int i = 0; i < 9; ++i) tree.Leaf(-90.f + i * 20, -90, -95, 15);
        for (int i = 0; i < 512; ++i) tree.Group((i & 7) * 22.f - 77, (i >> 3 & 7) * 22.f - 77, (i >> 6) * 22.f - 77, 10);
        const Why why = tree.Build();
        const uint32_t cards = tree.out->cards;
        Check(why == Why::kOk && cards > 20 && cards <= 400 && tree.Sound(why), "leafcrown: 512 bare boxes are merged until the cards fit");
        tree.in.limit = .05f;
        const Why again = tree.Build();
        const float allowed = .05f * tree.Surface();
        Check(again == Why::kOk && tree.out->cards == cards && Near(tree.CardArea(), .6 * allowed, .002 * allowed) && tree.out->areaCm2 <= allowed * 1.001f && tree.Sound(again),
              "leafcrown: the cards alone take at most 0.6 of the allowed area");
        // the room up to 900 triangles: 10 of them, then none
        tree.in.limit = .36f;
        while (tree.cut->triangleCount < 890) tree.Leaf(-90.f + tree.cut->triangleCount % 9 * 20, -90, -95, 1);
        const Why few = tree.Build();
        const bool ten = few == Why::kOk && tree.out->triangleCount <= 900 && tree.Sound(few);
        while (tree.cut->triangleCount < 899) tree.Leaf(0, 0, -95, 1);
        const Why none = tree.Build();
        Check(ten && none == Why::kOk && !tree.out->cards && tree.out->triangleCount == 899, "leafcrown: cut and cards together stay within 900 triangles");
    }
    {
        // the most cards there can be: 200 boxes, each in a cell of its own; one more and they are merged
        uint32_t cards[2];
        bool sound = true;
        for (uint32_t extra = 0; extra < 2; ++extra) {
            Tree tree;
            tree.Leaf(-95, -95, -95, 4);
            for (uint32_t i = 0; i < 200 + extra; ++i) tree.Group(i % 8 * 12.5f - 43.75f, i / 8 % 8 * 12.5f - 43.75f, i / 64 * 12.5f - 43.75f, 5);
            const Why why = tree.Build();
            cards[extra] = tree.out->cards;
            sound = sound && why == Why::kOk && tree.Sound(why);
        }
        Check(sound && cards[0] == 400 && cards[1] > 20 && cards[1] < 400, "leafcrown: 200 bare boxes get 400 cards, 201 are merged first");
    }
    {
        // two small boxes merged to a wide one: together they ask for 0.203 and 0.197 of what the wide one would hold
        uint32_t cards[2];
        for (int far_ = 0; far_ < 2; ++far_) {
            Tree tree;
            tree.Leaf(-95, -95, -95, 4);
            const float to = far_ ? 10.75f : 10.55f;
            tree.Group(2, 2, 2, 2);
            tree.Group(to, to, to, 2);
            cards[far_] = tree.Build() == Why::kOk ? tree.out->cards : 99;
        }
        Check(cards[0] == 2 && cards[1] == 0, "leafcrown: no card for less than a fifth of what the merged box should hold");
    }
    {
        // 512 bare boxes against a trunk of many triangles: 512 x 3,906 are tested, 512 x 3,907 are too many
        uint32_t cards[2];
        for (uint32_t more = 0; more < 2; ++more) {
            Tree tree;
            tree.Leaf(-95, -95, -95, 4);
            for (int i = 0; i < 512; ++i) tree.Group((i & 7) * 22.f - 77, (i >> 3 & 7) * 22.f - 77, (i >> 6) * 22.f - 77, 10);
            for (uint32_t i = 0; i < 3906 + more; ++i) tree.Trunk(99, 99, 99, 99.5f, 99, 99, 99, 99.5f, 99);
            const Why why = tree.Build();
            cards[more] = why == Why::kOk && tree.Sound(why) ? tree.out->cards : 999;
        }
        Check(cards[0] > 20 && cards[0] <= 400 && cards[1] == 0, "leafcrown: too many boxes times trunk triangles: no cards, the loading thread is not held up");
    }
    int bad = 0;
    for (int i = 0; i < 9; ++i) {
        Tree tree;
        LeafyBelow(&tree);
        switch (i) {
        case 0: tree.nodes.clear(); break;
        case 1: memset(tree.nodes.data(), 0, tree.nodes.size() * sizeof(HierarchyNode)); break;
        case 2: memset(tree.nodes.data(), 0xFF, tree.nodes.size() * sizeof(HierarchyNode)); break;
        case 3: for (auto& node : tree.nodes) for (auto& misc : node.misc0) misc.minMaxError = 0x7C000000u; break;  // root groups only
        case 4: tree.nodes[1].misc0[2].minMaxError = 0x7E000000u; break;                                            // a NaN among the parent errors
        case 5: for (auto& node : tree.nodes) for (auto& misc : node.misc0) misc.minMaxError = 0x3C007E00u; break;  // own errors NaN
        case 6: for (auto& node : tree.nodes) for (auto& misc : node.misc1) misc.extent[1] = -1; break;
        case 7: for (auto& node : tree.nodes) for (auto& misc : node.misc0) misc.center[0] = 1e30f; break;
        case 8: for (uint32_t v = 0; v < tree.cut->vertexCount; ++v) tree.cut->vertices[v].uv[0][0] = NAN; break;   // no donor
        }
        const Why why = tree.Build();
        if (why != Why::kOk || tree.out->cards || tree.out->triangleCount != 25 || !tree.Sound(why)) bad |= 1 << i;
    }
    {
        Tree tree;
        LeafyBelow(&tree);
        tree.Group(0, 0, 0, 90, kCoarse);        // a coarse level's box: no leaves asked for
        tree.Group(0, 0, 0, 100, 0x7C003C00u);   // the root group
        for (const uint32_t noGroup : {0u, ~0u}) {  // an unused slot and an inner node
            tree.Group(0, 0, 70, 10);
            tree.nodes.back().misc2[(tree.slot - 1) % 4] = noGroup;
        }
        if (tree.Build() != Why::kOk || tree.out->cards != 8) bad |= 1 << 9;
    }
    if (bad) printf("  leafcrown: failed hierarchies 0x%X\n", bad);
    Check(!bad, "leafcrown: no hierarchy, all zero, all ones, only coarse, NaN or damaged numbers: no cards, the leaves still come out");
}

// Random damage. Hierarchy and trunk end right before a page that cannot be read, so a step too far stops the test.
static void DamageTest()
{
    constexpr size_t kPage = 0x1000;
    Tree tree;
    LeafyBelow(&tree);
    for (int i = 0; i < 120; ++i) tree.Group((i % 6) * 30.f - 75, (i / 6 % 5) * 30.f - 60, 70.f - i / 30 * 12.f, 9);
    for (int i = 0; i < 40; ++i) tree.Trunk(i - 20.f, 0, -90, i - 20.f, 5, 90, i - 15.f, -30, 40);
    const size_t nodeBytes = tree.nodes.size() * sizeof(HierarchyNode), trunkBytes = tree.trunk.size() * sizeof(float);
    const size_t nodePages = (nodeBytes + kPage - 1) / kPage, trunkPages = (trunkBytes + kPage - 1) / kPage;
    uint8_t* const base = static_cast<uint8_t*>(VirtualAlloc(nullptr, (nodePages + trunkPages + 2) * kPage, MEM_RESERVE, PAGE_NOACCESS));
    uint8_t* const trunkBase = base ? base + (nodePages + 1) * kPage : nullptr;
    if (!base || !VirtualAlloc(base, nodePages * kPage, MEM_COMMIT, PAGE_READWRITE) || !VirtualAlloc(trunkBase, trunkPages * kPage, MEM_COMMIT, PAGE_READWRITE)) {
        if (base) VirtualFree(base, 0, MEM_RELEASE);
        Check(false, "leafcrown: memory for the damage test");
        return;
    }
    auto* const nodes = reinterpret_cast<HierarchyNode*>(base + nodePages * kPage - nodeBytes);
    auto* const trunk = reinterpret_cast<float*>(trunkBase + trunkPages * kPage - trunkBytes);
    const auto clean = std::make_unique<Cut>(*tree.cut);
    std::mt19937 random(157);
    const auto pick = [&random](size_t count) { return static_cast<size_t>(random() % count); };
    const float odd[] = {NAN, INFINITY, -INFINITY, -1e30f, 3e38f, 0.f, 1e-40f, 9.9e6f};
    tree.in.nodes = nodes;
    tree.in.nodeCount = static_cast<uint32_t>(tree.nodes.size());
    tree.in.trunk = reinterpret_cast<const float(*)[3][3]>(trunk);
    tree.in.trunkCount = static_cast<uint32_t>(tree.trunk.size() / 9);
    int unsound = 0, withCards = 0, refused = 0;
    constexpr int kRounds = 3000;
    for (int round = 0; round < kRounds; ++round) {
        memcpy(nodes, tree.nodes.data(), nodeBytes);
        memcpy(trunk, tree.trunk.data(), trunkBytes);
        *tree.cut = *clean;
        for (int k = 0; k < 3; ++k) tree.in.center[k] = 0, tree.in.extent[k] = 100;
        const int amount = 1 << pick(8);
        for (int i = 0; i < amount; ++i) {
            uint32_t* const word = reinterpret_cast<uint32_t*>(nodes) + pick(nodeBytes / 4);
            if (random() & 1) *word = random();
            else memcpy(word, &odd[pick(8)], 4);
            if (round & 1) trunk[pick(trunkBytes / 4)] = odd[pick(8)];
            if (round & 2) tree.cut->vertices[pick(clean->vertexCount)].uv[0][pick(2)] = odd[pick(8)];
        }
        if (round % 16 == 5) tree.cut->vertices[pick(clean->vertexCount)].pos[pick(3)] = odd[pick(8)];
        if (round % 16 == 6) tree.cut->indices[pick(clean->triangleCount)][pick(3)] = random();
        if (round % 16 == 7) tree.in.extent[pick(3)] = odd[pick(8)];
        if (round % 16 == 8) tree.in.center[pick(3)] = odd[pick(8)];
        if (round % 16 == 9) tree.in.extent[pick(3)] = std::ldexp(1.f, static_cast<int>(pick(40)) - 30);
        const Why why = BuildCrown(tree.in, static_cast<CrownWork*>(tree.work.get()), tree.out.get());
        unsound += !tree.Sound(why);
        refused += why != Why::kOk;
        withCards += tree.out->cards > 0;
    }
    // more than are looked at: not touched at all, there is nothing behind the last one
    memcpy(nodes, tree.nodes.data(), nodeBytes);
    memcpy(trunk, tree.trunk.data(), trunkBytes);
    *tree.cut = *clean;
    for (int k = 0; k < 3; ++k) tree.in.center[k] = 0, tree.in.extent[k] = 100;
    const auto noCards = [&tree] { return BuildCrown(tree.in, static_cast<CrownWork*>(tree.work.get()), tree.out.get()) == Why::kOk && !tree.out->cards; };
    const uint32_t nodeCount = tree.in.nodeCount;
    tree.in.nodeCount = 16385;
    const bool manyNodes = noCards();
    tree.in.nodeCount = nodeCount;
    tree.in.trunkCount = 4097;
    Check(manyNodes && noCards(), "leafcrown: a hierarchy or trunk larger than is looked at gives no cards");
    VirtualFree(base, 0, MEM_RELEASE);
    printf("  leafcrown: %d damaged trees: %d refused, %d with cards, %d unsound\n", kRounds, refused, withCards, unsound);
    Check(!unsound && refused > 50 && withCards > 200, "leafcrown: damaged hierarchy, trunk, uvs, positions, indices and bounds: limits kept, nothing read past the end");
}
}  // namespace leafcrown

static void LeafCrownRun()
{
    leafcrown::CutTests();
    leafcrown::CardTests();
    leafcrown::DamageTest();
}
