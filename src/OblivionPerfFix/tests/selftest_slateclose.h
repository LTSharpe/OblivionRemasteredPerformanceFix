// SlateCloseFast self-test (S-051), included by selftest.cpp: discovery on the mapped exe, the three entry jumps, then each part on
// fakes: the two panel lists against a plain model of the game's walk (random adds and removals, entries bound weakly that die in
// the middle, empty and double entries, a list being broadcast), the object list against the game's search, the drawing data's queue.
#pragma once
#include <random>
#include <vector>
#include <cstring>
namespace slateclose {

struct Entry { uint8_t* inst; int32_t size, pad; };
struct List { Entry* data; int32_t num, max, threshold, locks; };
struct ObjArray { void** data; int32_t num, max; };

static uint8_t *g_app, *g_ref;
static int32_t g_freeze = 0;
static int64_t g_work = 5000;
static int g_walks = 0, g_searches = 0, g_shrinks = 0;
static std::vector<void*> g_destroyed;
static int g_renderer, g_otherRenderer;
static void** g_rawVt = nullptr;
static void** g_weakVt = nullptr;

template <class T> static void Put(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }
static bool Same(const uint8_t* i, const void* o) { return reinterpret_cast<bool (*)(const void*, const void*)>((*reinterpret_cast<void** const*>(i))[4])(i, o); }
static bool Compactable(const uint8_t* i) { return reinterpret_cast<bool (*)(const void*)>((*reinterpret_cast<void** const*>(i))[5])(i); }

// TMulticastDelegateBase::RemoveAll as read in the exe, on arrays with room to spare
static void SwapOut(List* l, int32_t i, int32_t n, bool) { (void)n; l->data[i] = l->data[l->num - 1], --l->num; }
static void Shrink(List* l, int32_t n) { ++g_shrinks; l->max = n; }
static int32_t WalkOut(List* l, const void* obj)
{
    int32_t n = 0;
    if (l->locks > 0) {
        for (int32_t i = 0; i < l->num; ++i) {
            Entry& e = l->data[i];
            if (e.size && e.inst && Same(e.inst, obj)) e.size = 0, ++n;
        }
        if (n) l->threshold = 0;
        return n;
    }
    for (int32_t i = 0; i < l->num;) {
        const Entry& e = l->data[i];
        if (e.size && e.inst && !Same(e.inst, obj) && !Compactable(e.inst)) ++i;
        else SwapOut(l, i, 1, false), ++n;
    }
    l->threshold = (std::max)(2, 2 * l->num);
    if (l->max != l->num) l->max = l->num;
    return n;
}
static int32_t GameWalk(List* l, const void* obj) { ++g_walks; return WalkOut(l, obj); }
static void GameObjShrink(ObjArray* a) { a->max = a->num; }
static void Search(uint8_t* obj)  // UGCObjectReferencer::RemoveObject: from the front
{
    uint8_t* const sets = *reinterpret_cast<uint8_t**>(g_ref + 0x28);
    ObjArray* const a = reinterpret_cast<ObjArray*>(sets + (obj[8] ? 0x38 : 0x28));
    for (int32_t i = 0; i < a->num; ++i)
        if (a->data[i] == obj) {
            a->data[i] = a->data[a->num - 1], --a->num, a->max = a->num;
            break;
        }
    obj[9] = 0;
}
static void GameSearch(uint8_t* obj)
{
    ++g_searches;
    if (obj[9]) Search(obj);
}
static void Destroy(void* renderer, void* data) { if (renderer == &g_renderer) g_destroyed.push_back(data); else g_destroyed.push_back(nullptr); }

static uint8_t* Inst(void** vt, const void* obj)
{
    static uint64_t handle = 1;
    uint8_t* const i = new uint8_t[0x30]();
    Put(i, 0, vt), Put(i, 0x10, handle++), Put(i, 0x18, obj), i[0x20] = 1;
    return i;
}
// Add as in the engine: every so often it first clears away what is empty or gone
static void Add(List* l, uint8_t* inst)
{
    if (--l->threshold <= l->num) {
        const int32_t had = l->num;
        for (int32_t i = 0; i < l->num;)
            if (l->data[i].size && l->data[i].inst && !Compactable(l->data[i].inst)) ++i;
            else SwapOut(l, i, 1, false);
        l->threshold = (std::max)(2, 2 * l->num);
        if (had > l->threshold) l->max = l->num;
    }
    l->data[l->num++] = {inst, 3, 0}, l->max = (std::max)(l->max, l->num);
}
static void* Obj(size_t i) { return reinterpret_cast<void*>(0x100000 + i * 0x340); }
static List* ListAt(size_t off) { return reinterpret_cast<List*>(g_app + off); }
static bool Equal(const List& a, const List& b)
{
    return a.num == b.num && a.max == b.max && a.threshold == b.threshold && a.locks == b.locks && memcmp(a.data, b.data, sizeof(Entry) * static_cast<size_t>(a.num)) == 0;
}
static opf::SlateCloseCounts Counts()
{
    opf::SlateCloseCounts c{};
    opf::SlateCloseTestCounts(&c);
    return c;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    printf("--- SlateCloseFast\n");
    SlateCloseInfo i{};
    const int parts = SlateCloseDiscover(game, &i);
    if (!Installed(parts == 7, "SlateCloseFast (a closing menu's panels)")) return;
    Check(i.removeAll == game.base + 0xED2E40 && i.swap == game.base + 0xDA1A20 && i.shrink == game.base + 0xDA2DD0 && reinterpret_cast<uint8_t*>(i.app) == game.base + 0x9116170,
          "slateclose: RemoveAll exe+0xED2E40, its RemoveAtSwap +0xDA1A20 and Shrink +0xDA2DD0, the application +0x9116170");
    Check(i.removeObject == game.base + 0xFBBC90 && i.objShrink == game.base + 0xDA2A40 && reinterpret_cast<uint8_t*>(i.referencer) == game.base + 0x91085D8,
          "slateclose: RemoveObject exe+0xFBBC90, the referencer +0x91085D8");
    Check(i.destroy == game.base + 0x2AD6670, "slateclose: DestroyCachedFastPathElementData exe+0x2AD6670");
    {
        uint8_t* const at[3] = {i.removeAll, i.removeObject, i.destroy};
        const size_t n[3] = {5, 5, 6};
        uint8_t was[3][8];
        for (int k = 0; k < 3; ++k) memcpy(was[k], at[k], 8);
        Check(!InstallSlateCloseFast(false) && memcmp(was[0], at[0], 8) == 0, "slateclose: loaded late: not installed, nothing written");
        const bool ok = InstallSlateCloseFast(true);
        bool jumps = ok;
        for (int k = 0; ok && k < 3; ++k) {
            int32_t rel = 0;
            memcpy(&rel, at[k] + 1, 4);
            const uint8_t *const hook = at[k] + 5 + rel, *const slot = hook - 64;
            uint8_t* back = nullptr;
            memcpy(&back, slot + n[k] + 6, 8);
            jumps = jumps && at[k][0] == 0xE9 && hook[0] == 0xFF && hook[1] == 0x25 && memcmp(slot, was[k], n[k]) == 0 && back == at[k] + n[k] && memcmp(at[k] + n[k], was[k] + n[k], 8 - n[k]) == 0;
        }
        SlateCloseTestSetup(nullptr);
        Check(jumps, "slateclose: installed: three entry jumps, each stub goes back behind the replaced bytes");
        Check(memcmp(was[0], at[0], 8) == 0 && memcmp(was[1], at[1], 8) == 0 && memcmp(was[2], at[2], 8) == 0, "slateclose: ... and the game's bytes back afterwards");
        uint8_t other = 0x90;
        WriteCode(i.removeObject + 5, std::span<const uint8_t>(&other, 1));
        const bool two = SlateCloseDiscover(game, nullptr) == 5 && InstallSlateCloseFast(true) && i.removeObject[0] == was[1][0] && i.removeAll[0] == 0xE9;
        SlateCloseTestSetup(nullptr);
        WriteCode(i.removeObject + 5, std::span<const uint8_t>(was[1] + 5, 1));
        Check(two && LogContains("[slateclose] SlateCloseFast: UGCObjectReferencer::RemoveObject not found as known: this part stays the game's way"),
              "slateclose: one place not as known: the other two still work, one log line");
    }

    // --- fakes: AddRaw's three little functions with the exe's bytes, and a weak binding's (alive while the byte at +20h is set)
    static uint8_t* const code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    const uint8_t same[] = {0x48, 0x39, 0x51, 0x18, 0x0F, 0x94, 0xC0, 0xC3}, safe[] = {0xB0, 0x01, 0xC3}, alive[] = {0x8A, 0x41, 0x20, 0xC3},
                  comp[] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x01, 0xFF, 0x50, 0x30, 0x84, 0xC0, 0x0F, 0x94, 0xC0, 0x48, 0x83, 0xC4, 0x28, 0xC3};
    memcpy(code, same, sizeof same), memcpy(code + 32, comp, sizeof comp), memcpy(code + 64, safe, sizeof safe), memcpy(code + 96, alive, sizeof alive);
    static void* raw[8] = {nullptr, nullptr, nullptr, nullptr, code, code + 32, code + 64};
    static void* weak[8] = {nullptr, nullptr, nullptr, nullptr, code, code + 32, code + 96};
    g_rawVt = raw, g_weakVt = weak;
    g_app = new uint8_t[0x200](), g_ref = new uint8_t[0x40]();
    Put<void*>(g_app, 0x20, &g_renderer);
    static uint8_t* app;
    static uint8_t* referencer;
    app = g_app, referencer = g_ref;
    SlateCloseTest t{};
    t.app = &app, t.referencer = &referencer;
    t.removeAll = reinterpret_cast<void*>(&GameWalk), t.swap = reinterpret_cast<void*>(&SwapOut), t.shrink = reinterpret_cast<void*>(&Shrink);
    t.removeObject = reinterpret_cast<void*>(&GameSearch), t.objShrink = reinterpret_cast<void*>(&GameObjShrink), t.destroy = reinterpret_cast<void*>(&Destroy);
    t.freeze = &g_freeze, t.work = &g_work;
    constexpr int kRoom = 20000;
    std::vector<Entry> mem[2] = {std::vector<Entry>(kRoom), std::vector<Entry>(kRoom)}, model(kRoom);
    const auto fresh = [&](int mode) {
        SlateCloseTestSetup(&t);
        SetSlateCloseFast(mode, 7);
        *ListAt(0xF0) = {mem[0].data(), 0, 0, 0, 0}, *ListAt(0xD8) = {mem[1].data(), 0, 0, 0, 0};
        g_walks = g_searches = g_shrinks = 0, g_destroyed.clear(), g_freeze = 0;
    };
    // one removal by the hook and one by the model of the game's walk, from the same list
    const auto both = [&](List* l, const void* obj) {
        List m = *l;
        memcpy(model.data(), l->data, sizeof(Entry) * static_cast<size_t>(l->num));
        m.data = model.data();
        const int32_t want = WalkOut(&m, obj), got = SlateCloseTestRemoveAll(l, obj);
        return want == got && Equal(*l, m);
    };

    constexpr int kTop = 1;
    // --- a closing menu: 8000 panels, 1500 go, two windows bound weakly
    for (int mode = 1; mode <= kTop; ++mode) {
        fresh(mode);
        List* const l = ListAt(0xF0);
        for (int k = 0; k < 8000; ++k) Add(l, k % 4000 == 10 ? Inst(g_weakVt, Obj(100000 + k)) : Inst(g_rawVt, Obj(k)));
        bool equal = true;
        for (int k = 0; k < 1500; ++k) equal = both(l, Obj(6000 - k)) && equal;
        Check(equal && l->num == 6500 && g_walks == 0 && Counts().byPosition == 1500 && Counts().differ == 0,
              mode == 1 ? "slateclose: 1500 of 8000 panels: the same list after each, never a walk" : "slateclose: lab 2: compared with the walk, no difference");
        // one of the windows is gone: the next removal throws it out too, by the game's walk
        l->data[10].inst[0x20] = 0;
        const bool died = both(l, Obj(3000)) && g_walks == 1 && l->num == 6498;
        const bool on = both(l, Obj(3001)) && g_walks == 1 && l->num == 6497;
        Check(died && on, "slateclose: a weak entry that dies in the middle: the game's walk takes it out too, then by position again");
    }
    // --- the rules, one by one
    fresh(1);
    List* l = ListAt(0xF0);
    for (int k = 0; k < 40; ++k) Add(l, Inst(g_rawVt, Obj(k)));
    Check(both(l, Obj(5)) && g_walks == 1, "slateclose: a short list: the game's walk");
    for (int k = 100; k < 300; ++k) Add(l, Inst(g_rawVt, Obj(k)));
    Check(both(l, Obj(120)) && g_walks == 1 && both(l, Obj(299)) && g_walks == 1, "slateclose: ... long enough: by position, the last one too");
    Check(both(l, Obj(9999)) && g_walks == 2, "slateclose: an object that is not in the list: the game's walk");
    l->locks = 1;
    const bool locked = both(l, Obj(130)) && g_walks == 3 && l->data[0].inst != nullptr;
    l->locks = 0;
    const bool empty = both(l, Obj(131)) && g_walks == 4 && both(l, Obj(132)) && g_walks == 4;
    Check(locked && empty, "slateclose: a list being broadcast: left alone; its empty entry goes with the game's next walk, then by position again");
    Add(l, Inst(g_rawVt, Obj(140)));
    const bool twice = both(l, Obj(140)) && g_walks == 5 && both(l, Obj(141)) && g_walks == 6;
    Check(twice, "slateclose: an object in the list twice: the game's walk takes both");
    SetSlateCloseFast(0, 7);
    const bool off = both(l, Obj(142)) && g_walks == 7;
    Add(l, Inst(g_rawVt, Obj(400)));
    SetSlateCloseFast(1, 7);
    int walks = g_walks;
    for (int k = 0; k < 300; ++k) both(l, Obj(9999));  // (the pause after the double entry)
    walks = g_walks;
    Check(off && both(l, Obj(400)) && both(l, Obj(143)) && g_walks == walks, "slateclose: switched off and on again: a new index, the same list");
    List elsewhere{model.data() + 10000, 0, 0, 0, 0};
    for (int k = 0; k < 100; ++k) Add(&elsewhere, Inst(g_rawVt, Obj(k)));
    walks = g_walks;
    Check(SlateCloseTestRemoveAll(&elsewhere, Obj(50)) == 1 && g_walks == walks + 1, "slateclose: any other list: the game's walk");
    app = nullptr;
    Check(SlateCloseTestRemoveAll(&elsewhere, Obj(51)) == 1 && g_walks == walks + 2, "slateclose: no application: the game's walk");
    app = g_app;

    // --- a window dies, then many panels are added: the engine's Add clears it away and moves the last entry to its place
    fresh(1);
    l = ListAt(0xF0);
    uint8_t* const window = Inst(g_weakVt, Obj(500000));
    for (int k = 0; k < 200; ++k) Add(l, k == 50 ? window : Inst(g_rawVt, Obj(k)));
    bool moved = both(l, Obj(60)) && g_walks == 0;
    window[0x20] = 0;
    const int32_t had = l->num;
    int added = 0;
    for (; added < 1000 && l->num == had + added; ++added) Add(l, Inst(g_rawVt, Obj(1000 + added)));
    const bool cleared = l->num < had + added;
    for (int k = 0; k < 50; ++k) moved = both(l, Obj(1000 + k)) && moved;
    for (int k = 150; k < 199; ++k) moved = both(l, Obj(k)) && moved;
    Check(cleared && moved && g_walks == 0, "slateclose: the list cleared away while panels were added: noticed, a new index, the same list");

    // --- a long random life of both lists
    fresh(1);
    std::mt19937 rng(1225);
    size_t next = 0;
    int bad = 0;
    std::vector<size_t> in[2];
    std::vector<uint8_t*> windows;
    for (int step = 0; step < 30000; ++step) {
        const int w = static_cast<int>(rng() % 2);
        List* const x = ListAt(w ? 0xD8 : 0xF0);
        const uint32_t r = rng() % 1000;
        if (r < 490 || in[w].size() < 100) {
            in[w].push_back(next), Add(x, Inst(g_rawVt, Obj(next++)));
        } else if (r < 980) {
            const size_t k = rng() % in[w].size();
            bad += !both(x, Obj(in[w][k]));
            in[w][k] = in[w].back(), in[w].pop_back();
        } else if (r < 984) {
            bad += !both(x, Obj(9000000 + step));
        } else if (r < 986) {
            windows.push_back(Inst(g_weakVt, Obj(8000000 + step))), Add(x, windows.back());
        } else if (r < 995 && !windows.empty()) {
            windows[rng() % windows.size()][0x20] = 0;
        } else if (r < 997) {
            x->locks = 1;
            const size_t k = rng() % in[w].size();
            bad += !both(x, Obj(in[w][k]));
            in[w][k] = in[w].back(), in[w].pop_back();
            x->locks = 0;
        } else if (r == 997) {
            Add(x, Inst(g_rawVt, Obj(in[w][rng() % in[w].size()])));  // bound twice
        }
        if (x->num > 9000) break;
    }
    Check(bad == 0 && Counts().byPosition > 1000, "slateclose: 30000 random steps on both lists: after each removal the same as the game's walk, bit by bit");

    // --- the object list
    for (int mode = 0; mode <= 1; ++mode) {
        fresh(mode);
        uint8_t* const sets = new uint8_t[0x80]();
        InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(sets));
        Put(g_ref, 0x28, sets);
        static void *general[600], *others[600], *mGeneral[600], *mOthers[600];
        ObjArray *const a = reinterpret_cast<ObjArray*>(sets + 0x28), *const b = reinterpret_cast<ObjArray*>(sets + 0x38);
        *a = {general, 0, 600}, *b = {others, 0, 600};
        std::vector<uint8_t*> objs;
        for (int k = 0; k < 1000; ++k) {
            uint8_t* const o = new uint8_t[16]();
            o[8] = k % 5 == 0, o[9] = 1;
            ObjArray* const x = o[8] ? b : a;
            if (x->num < 600) x->data[x->num++] = o, objs.push_back(o);
        }
        bool equal = true;
        for (int k = 0; k < 400; ++k) {
            const size_t at = rng() % objs.size();
            uint8_t* const o = objs[at];
            objs[at] = objs.back(), objs.pop_back();
            ObjArray m[2] = {{mGeneral, a->num, a->max}, {mOthers, b->num, b->max}};
            memcpy(mGeneral, general, sizeof general), memcpy(mOthers, others, sizeof others);
            ObjArray& x = o[8] ? m[1] : m[0];
            for (int32_t j = 0; j < x.num; ++j)
                if (x.data[j] == o) {
                    x.data[j] = x.data[x.num - 1], --x.num, x.max = x.num;
                    break;
                }
            SlateCloseTestRemoveObject(o);
            equal = equal && !o[9] && a->num == m[0].num && b->num == m[1].num && a->max == m[0].max && b->max == m[1].max &&
                    !memcmp(general, mGeneral, sizeof(void*) * static_cast<size_t>(a->num)) && !memcmp(others, mOthers, sizeof(void*) * static_cast<size_t>(b->num));
        }
        uint8_t gone[16] = {};
        SlateCloseTestRemoveObject(gone);  // not in the list (+9 clear): the game's function returns at once
        Check(equal && Counts().objects == (mode ? 400 : 0) && g_searches == (mode ? 1 : 401),
              mode ? "slateclose: objects taken out of both lists from the end: the same lists as the game's search" : "slateclose: key 0: the game's search");
        DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(sets));
    }

    // --- the drawing data
    int data[6000];
    fresh(1);
    for (int k = 0; k < 300; ++k) SlateCloseTestDestroy(&g_renderer, &data[k]);
    const bool wait = g_destroyed.empty() && Counts().waiting == 300;
    SlateCloseFrameEdge();
    const bool some = g_destroyed.size() == 40;
    int frames = 1;
    for (; Counts().waiting && frames < 50; ++frames) SlateCloseFrameEdge();
    bool order = g_destroyed.size() == 300;
    for (size_t k = 0; order && k < 300; ++k) order = g_destroyed[k] == &data[k];
    Check(wait && some && order && frames == 8, "slateclose: drawing data of 300 panels: 40 a frame, in order, each once");
    fresh(1);
    for (int k = 0; k < 5000; ++k) SlateCloseTestDestroy(&g_renderer, &data[k]);
    const bool full = Counts().waiting == 4096 && g_destroyed.size() == 904;
    g_freeze = 1, SlateCloseFrameEdge();
    Check(full && !Counts().waiting && g_destroyed.size() == 5000, "slateclose: ... more than 4096: the rest at once; behind a loading screen: all at once");
    fresh(1);
    for (int k = 0; k < 100; ++k) SlateCloseTestDestroy(&g_renderer, &data[k]);
    SetSlateCloseFast(0, 7);
    SlateCloseTestDestroy(&g_renderer, &data[100]);
    const bool direct = g_destroyed.size() == 1;
    for (int k = 0; k < 3; ++k) SlateCloseFrameEdge();
    Check(direct && g_destroyed.size() == 101, "slateclose: ... switched off: new ones at once, the waiting ones still go");
    fresh(1);
    for (int k = 0; k < 100; ++k) SlateCloseTestDestroy(&g_renderer, &data[k]);
    Put<void*>(g_app, 0x20, &g_otherRenderer), SlateCloseFrameEdge();
    const bool changed = g_destroyed.empty() && !Counts().waiting;
    Put<void*>(g_app, 0x20, &g_renderer);
    for (int k = 0; k < 100; ++k) SlateCloseTestDestroy(&g_renderer, &data[k]);
    app = nullptr, SlateCloseFrameEdge();
    Check(changed && g_destroyed.empty() && !Counts().waiting, "slateclose: ... the renderer or the application gone (the game ends): never handed over");
    app = g_app;

    SlateCloseTestSetup(nullptr);
}

}  // namespace slateclose
