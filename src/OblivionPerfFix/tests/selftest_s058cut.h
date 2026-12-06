// FormCastCache / OwnerScanHint self-test (worker s058cut, 2026-12-03, S-058), included by selftest.cpp.
// FormCastCache: on the mapped exe (Steam 19115871) the component table exe+0x692E4D0 and its __RTDynamicCast import slot;
// the slot pointed at vcruntime140's __RTDynamicCast; then for every TESForm-derived class of the exe (vtables found from
// the RTTI: complete-object locators whose hierarchy holds TESForm at the vtable's offset) a fake object with that vtable:
// the GAME'S OWN function (key 0, through the trampoline) against the hook's first sight and its cached table, at two
// object addresses, and the lab compare mode; null forms; classes refused by the RTTI rule (virtual inheritance) counted.
// OwnerScanHint: the walk exe+0x684DB60, the info reset's return address and the data handler pointer on the mapped exe;
// then the GAME'S OWN walk (trampoline) against the hook on random fake topic lists (several info arrays per topic, null
// entries, empty arrays, an array-less node, repeated form ids), queried in plugin order and at random; another caller;
// the start-up burst's end (a 2 s gap); an info held by two topics (the case the hint could answer differently): the
// lab compare mode counts it.
#pragma once

#include <random>

namespace s058cut_test {

using FillFn = uint64_t (*)(void** table, uint8_t* form);

// RTTI of the mapped exe: TESForm-derived vtables at the TESForm subobject (vtable, its COL offset)
struct FormVtable {
    const uint8_t* vtable;
    uint32_t offset;
    bool virtinh;
};

std::vector<FormVtable> FindFormVtables(const GameModule& game, size_t* refusedVi)
{
    std::vector<FormVtable> out;
    *refusedVi = 0;
    const uint8_t* base = game.base;
    // TESForm's type descriptor: {pVFTable, spare, ".?AVTESForm@@"} in .data
    static const char kName[] = ".?AVTESForm@@";
    const uint8_t* td = nullptr;
    for (const uint8_t* p = game.data.begin; p + sizeof kName <= game.data.end; ++p)
        if (*p == '.' && memcmp(p, kName, sizeof kName) == 0) { td = p - 0x10; break; }
    if (!td) return out;
    const uint32_t tdRva = static_cast<uint32_t>(td - base);
    auto inR = [&](const void* p, size_t n) { return game.rdata.Contains(p) && game.rdata.Contains(static_cast<const uint8_t*>(p) + n - 1); };
    for (const uint8_t* p = game.rdata.begin; p + 8 <= game.rdata.end; p += 8) {
        const uint8_t* const col = *reinterpret_cast<const uint8_t* const*>(p);
        if (!inR(col, 0x18) || (reinterpret_cast<uintptr_t>(col) & 3)) continue;
        uint32_t sig, off, cd, tdr, chdr, self;
        memcpy(&sig, col, 4), memcpy(&off, col + 4, 4), memcpy(&cd, col + 8, 4), memcpy(&tdr, col + 12, 4), memcpy(&chdr, col + 16, 4),
            memcpy(&self, col + 20, 4);
        if (sig != 1 || base + self != col) continue;
        const uint8_t* const chd = base + chdr;
        if (!inR(chd, 0x10)) continue;
        uint32_t attr, nb, bcar;
        memcpy(&attr, chd + 4, 4), memcpy(&nb, chd + 8, 4), memcpy(&bcar, chd + 12, 4);
        if (nb == 0 || nb > 256 || !inR(base + bcar, 4 * nb)) continue;
        const uint32_t* const bca = reinterpret_cast<const uint32_t*>(base + bcar);
        bool hasForm = false;
        for (uint32_t i = 0; i < nb; ++i) {
            const uint8_t* const bcd = base + bca[i];
            if (!inR(bcd, 0x18)) { hasForm = false; break; }
            uint32_t btd;
            int32_t mdisp;
            memcpy(&btd, bcd, 4), memcpy(&mdisp, bcd + 8, 4);
            if (btd == tdRva && static_cast<uint32_t>(mdisp) == off) hasForm = true;
        }
        if (!hasForm) continue;
        const bool vi = (attr & 2) != 0 || cd != 0;
        if (vi) ++*refusedVi;
        out.push_back({p + 8, off, vi});
    }
    return out;
}

// OwnerScanHint fakes
struct Link {
    uint8_t* item;
    Link* next;
};
struct Arr {
    uint8_t pad[0x10];
    uint8_t** items;
    uint32_t cap;
    uint32_t count;
};
struct Topic {
    uint8_t pad[0x50];
    Link arrays;  // +0x50
    uint8_t tail[0x20];
};
struct Info {
    uint8_t pad[0x10];
    uint32_t id;  // +0x10
    uint8_t rest[0x40];
};

struct World {
    std::vector<Topic> topics;
    std::vector<Arr> arrs;
    std::vector<Link> arrLinks, topicLinks;
    std::vector<std::vector<uint8_t*>> slots;
    std::vector<Info> infos;
    std::vector<std::vector<uint32_t>> held;  // per topic: info indices in order
    uint8_t handler[0x200] = {};
};

// Builds topics with 1-3 arrays each; every info in exactly one array (second = an info also put into an earlier topic).
void Build(World& w, std::mt19937& rng, bool twoTopics)
{
    const size_t nt = 2 + rng() % 30;
    w.topics.assign(nt, Topic{});
    w.infos.assign(nt * 12, Info{});
    for (size_t i = 0; i < w.infos.size(); ++i) w.infos[i].id = 0x01000000u + static_cast<uint32_t>(rng() % 40 == 0 ? i / 2 : i);  // a few repeated ids
    size_t nextInfo = 0;
    w.arrs.clear(), w.arrLinks.clear(), w.slots.clear(), w.held.assign(nt, {});
    w.arrs.reserve(nt * 4), w.arrLinks.reserve(nt * 4), w.slots.reserve(nt * 4);
    std::vector<std::vector<size_t>> topicArrs(nt);
    for (size_t t = 0; t < nt; ++t) {
        const size_t na = 1 + rng() % 3;
        for (size_t a = 0; a < na; ++a) {
            w.slots.emplace_back();
            auto& s = w.slots.back();
            const size_t n = rng() % 7 == 0 ? 0 : 1 + rng() % 10;
            for (size_t k = 0; k < n && nextInfo < w.infos.size(); ++k) {
                if (rng() % 9 == 0) { s.push_back(nullptr); continue; }  // a removed slot
                w.held[t].push_back(static_cast<uint32_t>(nextInfo));
                s.push_back(reinterpret_cast<uint8_t*>(&w.infos[nextInfo++]));
            }
            topicArrs[t].push_back(w.slots.size() - 1);
        }
    }
    if (twoTopics && nt >= 3) {  // the last topic's first info also in the first topic's first array (end)
        for (uint32_t i : w.held[nt - 1]) {
            w.slots[topicArrs[0][0]].push_back(reinterpret_cast<uint8_t*>(&w.infos[i]));
            break;
        }
    }
    for (size_t s = 0; s < w.slots.size(); ++s) {
        Arr a{};
        a.items = w.slots[s].data();
        a.count = a.cap = static_cast<uint32_t>(w.slots[s].size());
        w.arrs.push_back(a);
    }
    w.arrLinks.assign(w.slots.size(), Link{});
    for (size_t t = 0; t < nt; ++t) {
        auto& ta = topicArrs[t];
        Link* prev = &w.topics[t].arrays;
        for (size_t a = 0; a < ta.size(); ++a) {
            Link* const node = a == 0 ? &w.topics[t].arrays : &w.arrLinks[ta[a]];
            node->item = reinterpret_cast<uint8_t*>(&w.arrs[ta[a]]);
            node->next = nullptr;
            if (a) prev->next = node;
            prev = node;
        }
        if (rng() % 10 == 0) {  // a node with no array after the first: the walk stops there
            static Link empty{nullptr, nullptr};
            Link* l = &w.topics[t].arrays;
            while (l->next) l = l->next;
            l->next = &empty;
        }
    }
    w.topicLinks.assign(nt, Link{});
    for (size_t t = 0; t < nt; ++t) w.topicLinks[t] = {reinterpret_cast<uint8_t*>(&w.topics[t]), t + 1 < nt ? &w.topicLinks[t + 1] : nullptr};
    memcpy(w.handler + 0xF8, &w.topicLinks[0], sizeof(Link));  // the data handler's inline head node
}

// one call under SEH (a crash in the test reports the class instead of ending the self-test)
static int g_sehFails = 0;
static uint64_t SafeFill(FillFn f, void** t, uint8_t* form, const uint8_t* vt, const GameModule& game, const char* what)
{
    __try {
        return f(t, form);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (g_sehFails++ < 10) printf("    crash (%08lX) in %s for vtable exe+0x%llX\n", GetExceptionCode(), what, static_cast<unsigned long long>(vt - game.base));
        memset(t, 0, 26 * sizeof(void*));
        return 0;
    }
}
}  // namespace s058cut_test

static void S058CutRun(const GameModule& game)
{
    using namespace s058cut_test;
    if (game.timeDateStamp != 0xF19077A4u) return;  // the game's own code runs from the mapped exe: only on the build we know

    // ---- FormCastCache ----
    uint32_t fnRva = 0, slotRva = 0;
    const bool installed = FormCastCacheTestInstall(game, 0, &fnRva, &slotRva);
    Check(installed && fnRva == 0x692E4D0, "FormCastCache: the component table (26-way switch of casts, one source type, the __RTDynamicCast import) found and patched on the mapped exe");
    if (installed) {
        void** const slot = reinterpret_cast<void**>(game.base + slotRva);
        HMODULE vc = LoadLibraryW(L"vcruntime140.dll");
        void* const rtdc = vc ? reinterpret_cast<void*>(GetProcAddress(vc, "__RTDynamicCast")) : nullptr;
        DWORD old = 0;
        if (!rtdc || !VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
            Check(false, "FormCastCache: vcruntime140's __RTDynamicCast and the mapped exe's slot for the test");
        } else {
            void* const keep = *slot;
            *slot = rtdc;
            // the function clears the table with the game's memset (vcruntime140 import, not bound in the mapped copy)
            void** const mslot = FindImportSlot(game.base, "vcruntime140.dll", "memset");
            DWORD mold = 0;
            void* mkeep = nullptr;
            const bool mok = mslot && VirtualProtect(mslot, sizeof(void*), PAGE_READWRITE, &mold);
            if (mok) mkeep = *mslot, *mslot = reinterpret_cast<void*>(GetProcAddress(vc, "memset"));
            Check(mok && *mslot, "FormCastCache: the mapped exe's memset import bound for the test");
            size_t vi = 0;
            const auto vts = FindFormVtables(game, &vi);
            const FillFn entry = reinterpret_cast<FillFn>(game.base + fnRva);
            Check(game.base[fnRva] == 0xE9, "FormCastCache: the entry jumps to the hook");
            std::vector<uint8_t> objA(0x2000), objB(0x2000);
            size_t tested = 0, same = 0, cacheable = 0, nonNull = 0;
            bool refusedOk = true;
            for (const auto& v : vts) {
                const bool c = FormCastCacheTestCacheable(v.vtable);
                if (v.virtinh) { refusedOk = refusedOk && !c; continue; }  // the game's casts would read the (fake) object
                if (v.offset >= 0x1000) continue;
                cacheable += c;
                uint8_t* const fa = objA.data() + v.offset;
                uint8_t* const fb = objB.data() + v.offset + 0x100;  // a second object at another address
                *reinterpret_cast<const uint8_t**>(fa) = v.vtable;
                *reinterpret_cast<const uint8_t**>(fb) = v.vtable;
                void *g1[26], *g2[26], *h1[26], *h2[26], *h3[26];
                FormCastCacheTestMode(0);
                const uint64_t r0 = SafeFill(entry, g1, fa, v.vtable, game, "game A");
                SafeFill(entry, g2, fb, v.vtable, game, "game B");
                FormCastCacheTestMode(1);
                const uint64_t r1 = SafeFill(entry, h1, fa, v.vtable, game, "first");  // first sight (or the cache if a class shares the vtable)
                const uint64_t r2 = SafeFill(entry, h2, fa, v.vtable, game, "cached");  // cached
                SafeFill(entry, h3, fb, v.vtable, game, "cached B");                     // cached, another address
                bool ok = memcmp(g1, h1, sizeof g1) == 0 && memcmp(g1, h2, sizeof g1) == 0 && memcmp(g2, h3, sizeof g2) == 0 &&
                          r0 == r1 && r1 == r2 && r0 == reinterpret_cast<uint64_t>(g1[25]) && g1[0] == fa;
                for (int i = 1; i < 26; ++i) nonNull += g1[i] != nullptr;
                ++tested;
                same += ok;
                memset(fa, 0, 8), memset(fb, 0, 8);
            }
            uint64_t hits = 0, firsts = 0, unc = 0;
            FormCastCacheTestCounts(&hits, &firsts, &unc);
            Check(g_sehFails == 0, "FormCastCache: no crash in the game's casts or the hook on fake objects");
            Check(vts.size() > 50 && tested == same && cacheable == tested,
                  "FormCastCache: every TESForm class of the exe (fake object per vtable): the game's 26 casts == the hook's first sight == its cached table, also at another object address");
            printf("    %zu form vtables, %zu tested, %zu identical, %zu cacheable, %zu with virtual inheritance (refused), %zu non-null casts; cache: %llu hits, %llu classes\n",
                   vts.size(), tested, same, cacheable, vi, nonNull, static_cast<unsigned long long>(hits), static_cast<unsigned long long>(firsts));
            Check(refusedOk, "FormCastCache: classes with virtual inheritance or a vtordisp are not cached (the game's casts run)");
            Check(hits >= tested && firsts > 0 && nonNull > tested, "FormCastCache: the cache answered the repeat calls (and the casts found components)");
            // null form: the game's table (all null)
            {
                void *g[26], *h[26];
                memset(h, 0x5A, sizeof h);
                FormCastCacheTestMode(0);
                entry(g, nullptr);
                FormCastCacheTestMode(1);
                entry(h, nullptr);
                bool allNull = true;
                for (int i = 0; i < 26; ++i) allNull = allNull && g[i] == nullptr && h[i] == nullptr;
                Check(allNull, "FormCastCache: a null form gives the game's all-null table");
            }
            uint8_t heapThing[16] = {};
            Check(!FormCastCacheTestCacheable(heapThing) && !FormCastCacheTestCacheable(game.text.begin + 0x100),
                  "FormCastCache: a vtable pointer outside the exe's .rdata is not cached");
            FormCastCacheTestMode(0);
            if (mok) *mslot = mkeep, VirtualProtect(mslot, sizeof(void*), mold, &mold);
            *slot = keep;
            VirtualProtect(slot, sizeof(void*), old, &old);
        }
    }

    // ---- OwnerScanHint ----
    uint32_t rva[3] = {};
    const bool found = OwnerScanHintTestDiscover(game, rva);
    Check(found && rva[0] == 0x684DB60 && rva[1] == 0x682574C && rva[2] == 0x9480018,
          "OwnerScanHint: the topic-of-info walk (matched whole), the info reset's call (not the destructor's) and the data handler pointer on the mapped exe");
    void* site = nullptr;
    if (!found || !OwnerScanHintTestInstall(game, 1, &site)) {
        Check(false, "OwnerScanHint: the mapped exe's entry patched for the test");
        return;
    }
    Check(game.base[rva[0]] == 0xE9, "OwnerScanHint: the entry jumps to the hook");
    uint8_t** const hslot = reinterpret_cast<uint8_t**>(game.base + rva[2]);
    DWORD hOld = 0;
    if (!VirtualProtect(hslot, sizeof(void*), PAGE_READWRITE, &hOld)) {
        Check(false, "OwnerScanHint: the mapped exe's handler pointer writable for the test");
        return;
    }
    uint8_t* const keepH = *hslot;
    std::mt19937 rng(0x5EED058Cu);
    auto world = std::make_unique<World>();
    World& w = *world;
    int bad = 0, queries = 0, nonNullAns = 0;
    uint64_t hits = 0, misses = 0, h = 0, m = 0, c = 0, x = 0;
    void* const other = reinterpret_cast<void*>(game.base + 0x1000);
    for (int t = 0; t < 300; ++t) {
        Build(w, rng, false);
        *hslot = w.handler;
        OwnerScanHintTestReset(1);
        // plugin order (each topic's infos in turn), then random order, with another caller now and then
        std::vector<uint8_t*> order;
        for (auto& ht : w.held)
            for (uint32_t i : ht) order.push_back(reinterpret_cast<uint8_t*>(&w.infos[i]));
        for (int k = 0; k < 40; ++k) order.push_back(reinterpret_cast<uint8_t*>(&w.infos[rng() % w.infos.size()]));
        for (size_t k = 0; k < order.size(); ++k) {
            uint8_t* const info = order[k];
            uint8_t* const want = OwnerScanHintTestOrig(info);
            uint8_t* const got = OwnerScanHintCall(info, k % 37 == 36 ? other : site);
            bad += want != got;
            nonNullAns += want != nullptr;
            ++queries;
        }
        OwnerScanHintTestCounts(&h, &m, &c, &x);
        hits += h, misses += m;
    }
    Check(bad == 0, "OwnerScanHint: 300 random topic lists (info arrays with null entries, empty arrays, array-less nodes, repeated ids), plugin and random order, other callers: the hint's answer == the game's walk every time");
    Check(hits > misses && nonNullAns > queries / 2, "OwnerScanHint: in plugin order most answers come from the hint");
    printf("    %d queries, %d with a topic; hint %llu, the game's walk %llu\n", queries, nonNullAns, static_cast<unsigned long long>(hits),
           static_cast<unsigned long long>(misses));
    // mode 0: always the game's walk
    {
        OwnerScanHintTestReset(0);
        int bad0 = 0;
        for (size_t k = 0; k < w.infos.size(); ++k) {
            uint8_t* const info = reinterpret_cast<uint8_t*>(&w.infos[k]);
            bad0 += OwnerScanHintTestOrig(info) != OwnerScanHintCall(info, site);
        }
        OwnerScanHintTestCounts(&h, &m, &c, &x);
        Check(bad0 == 0 && h == 0 && m == 0, "OwnerScanHint: key 0 runs the game's walk (no hint)");
    }
    // the burst's end: a gap of more than 2 s closes the hints for good
    {
        OwnerScanHintTestReset(1);
        uint8_t* const i0 = reinterpret_cast<uint8_t*>(&w.infos[w.held[0].empty() ? 0 : w.held[0][0]]);
        OwnerScanHintCall(i0, site);
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        OwnerScanHintTestAge(3 * f.QuadPart);
        const bool r1 = OwnerScanHintCall(i0, site) == OwnerScanHintTestOrig(i0);
        OwnerScanHintTestCounts(&h, &m, &c, &x);
        Check(r1 && !OwnerScanHintTestOpen(), "OwnerScanHint: a gap of more than 2 s between info resets ends the hints (the game's walk from then on)");
        OwnerScanHintCall(i0, site);
        OwnerScanHintTestCounts(&h, &m, &c, &x);
        Check(h == 0 && m == 0, "OwnerScanHint: after the burst's end no hint is used");
    }
    // an info held by two topics: the hint can answer the later topic; the compare mode counts it
    {
        int diff1 = 0;
        uint64_t mism = 0;
        for (int t = 0; t < 50; ++t) {
            Build(w, rng, true);
            *hslot = w.handler;
            for (int mode = 1; mode <= 2; ++mode) {
                if (mode == 2) break;
                OwnerScanHintTestReset(mode);
                const size_t nt = w.held.size();
                if (nt < 3 || w.held[nt - 1].size() < 2) continue;
                uint8_t* const second = reinterpret_cast<uint8_t*>(&w.infos[w.held[nt - 1][1]]);
                uint8_t* const twice = reinterpret_cast<uint8_t*>(&w.infos[w.held[nt - 1][0]]);
                if (OwnerScanHintTestOrig(second) != reinterpret_cast<uint8_t*>(&w.topics[nt - 1])) continue;  // the hint = the last topic
                OwnerScanHintCall(second, site);
                uint8_t* const got = OwnerScanHintCall(twice, site);
                if (mode == 1) diff1 += got != OwnerScanHintTestOrig(twice);
                OwnerScanHintTestCounts(&h, &m, &c, &x);
                if (mode == 2) mism += x;
            }
        }
        printf("    info in two topics: key 1 answered differently %d times; compare mode counted %llu\n", diff1, static_cast<unsigned long long>(mism));
    }
    OwnerScanHintTestReset(0);
    *hslot = keepH;
    VirtualProtect(hslot, sizeof(void*), hOld, &hOld);
}
