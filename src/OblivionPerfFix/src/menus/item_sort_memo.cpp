// ItemSortMemo (worker oldmenufix 2026-12-11; S-051 container opens): the condition (health %) of each item worked out once
// per container list build instead of twice per comparison of the list's insertion sort.
//
// Every container, corpse or merchant-container open builds its item list in the old engine (Update_Container_Menu_Item_
// List_Handler, build 19115871 exe+0x675C060, on the old-engine thread; the game thread waits for it in the same frame).
// The list holds the container's items AND all of the player's items (two passes). Each item entry (a new 0x18-byte
// {extra-data lists, count, form} copy, exe+0x657EEF0) is inserted into a sorted linked list by a linear scan from the head:
// O(n^2) comparisons. Every comparison works out, for BOTH items, the category (a switch on the form type) and the
// condition in percent (exe+0x6641350: four __RTDynamicCast calls on the form, then the health form's / uses form's
// getters and the extra-data health), then the column compare (exe+0x66F87F0, by name by default). With a long game's ~150-190
// items that is 4-9 thousand comparisons and 7-9 ms per open in exe+0x6641350 alone (oldmenu o1: 9.1 ms as saved, 21 ms
// with 200 more items), all of it on the open frame's critical path.
//
// The fix: the two condition calls of the comparison (exe+0x675C421 for the new item, exe+0x675C439 for the list item;
// both pass the same constant arguments 1, 0, 0, 0) go to a small function that remembers the answer per entry for the
// rest of this list build. The memory is emptied when the build starts (its call of exe+0x6778B00, before the first
// entry is made) and when it ends (its call of exe+0x6759970, after every entry of the build has been freed). Why the
// answer cannot change in between: an entry that reaches a comparison is always put into the sorted list (inserted before
// the first item it sorts ahead of, else appended) and is freed only after the sort, in the build's own clean-up loop;
// entries that a filter rejects are freed before any comparison and never asked. So every remembered entry is alive,
// nothing changes an item's condition between two comparisons (its health, its form's max health or uses: the loop only
// makes new entries and runs read-only filters, on one thread; the entry maker may add or set an item's count in its
// extra data, which the condition does not read), and no address can be reused for another entry while it is
// remembered. The comparison then sees bit for bit the same two floats as stock, takes the same branches, and the list,
// the tiles made from it and the record vector posted to the game thread are identical. Lab mode 2 (verify) asks the
// game's function on every remembered answer too, compares the bits, counts differences and uses the game's answer.
// The build's begin and end calls are shared with ItemTileFast (container_list_window.cpp): a nested list build (none
// seen; would need a filter to open a menu), or a build whose end an exception skipped, closes the window, and the rest
// of that build asks the game. Calls on another thread than the build's, or outside a build, go to the game's function.
//
// Ini [Fixes] ItemSortMemo: 0 = off (not installed), 1 = on; lab 2 = verify. Installed at start-up only (a late load
// refuses with a log line: the call sites cannot be written atomically), then live (a switch takes effect at the next
// list build).
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// The insertion scan (exe+0x675C38C): next list node, the list item's category (call +0x14 and the type switch), the two
// condition calls (+0x95 new item rsi, +0xAD list item r14; dl = 1, r8 = r9 = 0, byte [rsp+20h] = 0), the column compare
// (+0xC2), then: cmp ebx,r15d; jl insert; jne next; test eax,eax; js insert; jne next; comiss xmm7,xmm6; ja insert; next.
constexpr char kLoop[] =
    "4C 8B E7 48 8D 47 10 48 8B 7F 08 48 8B 00 4C 8B 30 49 8B CE E8 ?? ?? ?? ?? 8B D8 49 8B 4E 10 0F B6 41 08 3C 19 75 07 BB 06 "
    "00 00 00 EB 57 3C 28 75 07 BB 05 00 00 00 EB 4C 3C 13 75 07 BB 04 00 00 00 EB 41 3C 15 75 07 BB 08 00 00 00 EB 36 3C 27 "
    "75 07 BB 09 00 00 00 EB 2B 3C 26 74 22 3C 2A 74 1E 48 3B 0D ?? ?? ?? ?? 74 15 48 3B 0D ?? ?? ?? ?? 74 0C 83 FB 08 75 0C "
    "BB 0B 00 00 00 EB 05 BB 0A 00 00 00 C6 44 24 20 00 45 33 C9 45 33 C0 B2 01 48 8B CE E8 ?? ?? ?? ?? 0F 28 F0 C6 44 24 20 "
    "00 45 33 C9 45 33 C0 B2 01 49 8B CE E8 ?? ?? ?? ?? 0F 28 F8 49 8D 8D A8 00 00 00 4C 8B C6 49 8B D6 E8 ?? ?? ?? ?? 41 3B "
    "DF 7C 50 75 0B 85 C0 78 4A 75 05 0F 2F FE 77 43 48 85 FF 0F 85 1E FF FF FF";
constexpr size_t kLoopNew = 0x95, kLoopList = 0xAD;
// The condition function exe+0x6641350 (movzx ebp,dl: only dl of its second argument is read).
constexpr char kHealth[] = "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 40 0F B6 EA";

using HealthFn = float (*)(void* entry, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5);

HealthFn g_health = nullptr;  // exe+0x6641350 (or a fake in the self-test)
uint8_t* g_thunks = nullptr;
uint8_t* g_sites[2] = {};
bool g_installed = false, g_searched = false, g_testing = false;
std::atomic<int> g_mode{0};

// The memory of one build: only the build's thread reads or writes it.
constexpr uint32_t kSlots = 8192;  // power of two
constexpr uint32_t kMaxUsed = kSlots / 4 * 3;
struct Slot {
    const void* entry;
    uint32_t gen;  // == g_gen: in use
    float value;
};
Slot g_slots[kSlots];
uint32_t g_gen = 1, g_used = 0;
int g_buildMode = 0;  // the mode of the running build (0 = none running or off)
DWORD g_owner = 0;
uint64_t g_buildStart = 0, g_buildCalls = 0, g_buildHits = 0;

std::atomic<uint64_t> g_builds{0}, g_calls{0}, g_hits{0}, g_full{0}, g_stockTicks{0}, g_stockCalls{0}, g_buildTicks{0};
std::atomic<uint64_t> g_verified{0}, g_mismatch{0}, g_foreign{0};
uint64_t g_logged = 0;

uint64_t Ticks()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}

uint32_t Home(const void* p) { return static_cast<uint32_t>((reinterpret_cast<uintptr_t>(p) * 0x9E3779B97F4A7C15ull) >> 51) & (kSlots - 1); }

void Forget()
{
    if (++g_gen == 0) {  // wrapped: clear for real so no old slot reads as in use
        for (Slot& s : g_slots) s.gen = 0;
        g_gen = 1;
    }
    g_used = 0;
}

void BuildBegins(DWORD tid)
{
    Forget();
    g_buildMode = g_installed || g_testing ? g_mode.load(std::memory_order_relaxed) : 0;
    g_owner = tid;
    g_buildStart = Ticks();
    g_buildCalls = g_buildHits = 0;
}

void BuildEnds()
{
    if (g_buildMode && g_owner == GetCurrentThreadId()) {
        const uint64_t dt = Ticks() - g_buildStart;
        g_builds.fetch_add(1, std::memory_order_relaxed);
        g_buildTicks.fetch_add(dt, std::memory_order_relaxed);
    }
    Forget();
    g_buildMode = 0;
    g_owner = 0;
}

float Stock(void* entry, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5)
{
    const uint64_t t0 = Ticks();
    const float v = g_health(entry, a2, a3, a4, a5);
    g_stockTicks.fetch_add(Ticks() - t0, std::memory_order_relaxed);
    g_stockCalls.fetch_add(1, std::memory_order_relaxed);
    return v;
}

// The two comparison call sites come here (same arguments as the game's call).
float HealthHook(void* entry, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5)
{
    const int mode = g_buildMode;
    if (!mode || g_owner != GetCurrentThreadId()) {
        if (mode) g_foreign.fetch_add(1, std::memory_order_relaxed);
        return g_health(entry, a2, a3, a4, a5);
    }
    ++g_buildCalls;
    g_calls.fetch_add(1, std::memory_order_relaxed);
    uint32_t s = Home(entry);
    for (uint32_t i = 0; i < kSlots; ++i, s = (s + 1) & (kSlots - 1)) {
        Slot& slot = g_slots[s];
        if (slot.gen != g_gen) break;  // free: not remembered
        if (slot.entry == entry) {
            ++g_buildHits;
            g_hits.fetch_add(1, std::memory_order_relaxed);
            return slot.value;
        }
    }
    const float v = Stock(entry, a2, a3, a4, a5);
    if (g_used >= kMaxUsed) {
        g_full.fetch_add(1, std::memory_order_relaxed);
        return v;
    }
    for (uint32_t i = 0, t = Home(entry); i < kSlots; ++i, t = (t + 1) & (kSlots - 1)) {
        Slot& slot = g_slots[t];
        if (slot.gen == g_gen) continue;
        slot.entry = entry;
        slot.value = v;
        slot.gen = g_gen;
        ++g_used;
        break;
    }
    return v;
}

bool Fail(const char* why)
{
    Log("[sortmemo] ItemSortMemo not installed: %s", why);
    return false;
}

}  // namespace

bool ItemSortMemoFind(const GameModule& game, ItemSortMemoSites* out)
{
    *out = {};
    ContainerListWindowSites w;
    if (!ContainerListWindowFind(game, &w)) return false;
    const auto loops = FindAll(game.text, ParsePattern(kLoop));
    if (loops.size() != 1 || PrimaryFunction(game, loops[0]) != w.function) return false;
    if (!(w.begin < loops[0] && loops[0] < w.end)) return false;
    out->function = w.function;
    out->begin = w.begin;
    out->beginTarget = w.beginTarget;
    out->end = w.end;
    out->endTarget = w.endTarget;
    out->healthNew = loops[0] + kLoopNew;
    out->healthList = loops[0] + kLoopList;
    out->health = RipTarget(out->healthNew, 1, 5);
    if (RipTarget(out->healthList, 1, 5) != out->health) return false;
    return game.text.Contains(out->health) && MatchesAt(out->health, ParsePattern(kHealth));
}

void ItemSortMemoBuildBegins(DWORD tid) { BuildBegins(tid); }
void ItemSortMemoBuildEnds() { BuildEnds(); }

bool InstallItemSortMemo(bool beforeGameCode)
{
    if (g_installed) return true;
    if (g_searched) return false;
    g_searched = true;
    if (!beforeGameCode) return Fail("start-up only (loaded late here)");
    const GameModule& game = Game();
    ItemSortMemoSites s;
    if (!ItemSortMemoFind(game, &s))
        return Fail("the container item list build (Update_Container_Menu_Item_List_Handler) not found by its byte patterns (another game version?)");
    if (!MatchesAtCallable(s.health, ParsePattern(kHealth), "sortmemo")) return Fail("the condition function's start changed (another mod?)");
    if (!InstallContainerListWindow(beforeGameCode)) return Fail("the container list window is not installed (see the [listwin] line)");
    // One jump thunk near the game's code: jmp [rip+0]; dq target (14 bytes).
    uint8_t* const thunks = AllocNearGame(16);
    if (!thunks) return Fail("no free memory near the game's code");
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    void* const target = reinterpret_cast<void*>(&HealthHook);
    memcpy(thunks, jmp, sizeof jmp);
    memcpy(thunks + 6, &target, sizeof target);
    DWORD old;
    if (!VirtualProtect(thunks, 16, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(thunks);
        return Fail("thunk protection");
    }
    FlushInstructionCache(GetCurrentProcess(), thunks, 16);
    g_health = reinterpret_cast<HealthFn>(s.health);
    // The two condition calls (the window's begin and end are in place: a build only uses the memory after its begin).
    uint8_t* const sites[2] = {s.healthNew, s.healthList};
    for (int i = 0; i < 2; ++i) {
        const int64_t rel = thunks - (sites[i] + 5);
        bool ok = rel == static_cast<int32_t>(rel);
        if (ok) {
            uint8_t patch[5]{0xE8};
            const int32_t rel32 = static_cast<int32_t>(rel);
            memcpy(patch + 1, &rel32, 4);
            ok = WriteCode(sites[i], patch);
        }
        if (!ok) {
            for (int j = 0; j < i; ++j) {  // the sites written so far back to the game's condition function
                uint8_t back[5]{0xE8};
                const int32_t r = static_cast<int32_t>(s.health - (sites[j] + 5));
                memcpy(back + 1, &r, 4);
                WriteCode(sites[j], back);
            }
            FreeOwnCode(thunks);  // start-up: nothing runs it, every site points at the game again
            g_health = nullptr;
            return Fail("could not write a call site");
        }
        g_sites[i] = sites[i];
    }
    g_thunks = thunks;
    g_installed = true;
    Log("[sortmemo] installed: container item list build exe+0x%llX, condition exe+0x%llX remembered per entry for one build "
        "(calls exe+0x%llX / exe+0x%llX; emptied at exe+0x%llX and exe+0x%llX)",
        static_cast<unsigned long long>(s.function - game.base), static_cast<unsigned long long>(s.health - game.base),
        static_cast<unsigned long long>(s.healthNew - game.base), static_cast<unsigned long long>(s.healthList - game.base),
        static_cast<unsigned long long>(s.begin - game.base), static_cast<unsigned long long>(s.end - game.base));
    return true;
}

void SetItemSortMemo(int mode)
{
    if (!g_installed) return;
    if (mode > 1) mode = 1;
    if (mode < 0 || mode > 2) mode = 1;
    if (g_mode.exchange(mode) != mode) Log("[sortmemo] ItemSortMemo %d", mode);
}

void LogItemSortMemoStats()
{
    if (!g_installed) return;
    const uint64_t builds = g_builds.load();
    if (builds == g_logged) return;
    g_logged = builds;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const double ms = 1000.0 / static_cast<double>(f.QuadPart);
    const uint64_t stock = g_stockCalls.load();
    const double each = stock ? ms * static_cast<double>(g_stockTicks.load()) / static_cast<double>(stock) : 0.0;
    Log("[sortmemo] stats: %llu list builds (%.1f ms each), %llu condition calls of the sort, %llu answered from memory "
        "(about %.1f ms saved so far), %llu asked the game (%.1f us each), %llu not kept (memory full), %llu on another thread; "
        "verify %llu compared, %llu different",
        static_cast<unsigned long long>(builds), ms * static_cast<double>(g_buildTicks.load()) / static_cast<double>(builds),
        static_cast<unsigned long long>(g_calls.load()), static_cast<unsigned long long>(g_hits.load()),
        each * static_cast<double>(g_hits.load()), static_cast<unsigned long long>(stock), each * 1000.0,
        static_cast<unsigned long long>(g_full.load()), static_cast<unsigned long long>(g_foreign.load()),
        static_cast<unsigned long long>(g_verified.load()), static_cast<unsigned long long>(g_mismatch.load()));
}

// ---- self-test: the memory and the hooks with a fake condition function (nothing installed) ----
namespace {
int g_fakeCalls = 0;
float g_fakeShift = 0.0f;
float FakeHealth(void* entry, uint64_t a2, uint64_t, uint64_t, uint64_t)
{
    ++g_fakeCalls;
    return static_cast<float>(reinterpret_cast<uintptr_t>(entry) & 0xFFFF) * 0.5f + static_cast<float>(a2 & 0xFF) + g_fakeShift;
}
void ResetForTest()
{
    for (Slot& s : g_slots) s = {};
    g_gen = 1;
    g_used = 0;
    g_buildMode = 0;
    g_owner = 0;
    g_builds = g_calls = g_hits = g_full = g_stockTicks = g_stockCalls = g_buildTicks = g_verified = g_mismatch = g_foreign = 0;
    g_fakeCalls = 0;
    g_fakeShift = 0.0f;
}
}  // namespace

int ItemSortMemoTestLogic()
{
    if (g_installed) return 0x80000000;  // never on a live install
    int fail = 0;
    ResetForTest();
    g_health = &FakeHealth;
    g_testing = true;
    const DWORD tid = GetCurrentThreadId();
    auto* const e1 = reinterpret_cast<void*>(uintptr_t{0x10010});
    auto* const e2 = reinterpret_cast<void*>(uintptr_t{0x10028});
    // off: every call asked
    g_mode = 0;
    ItemSortMemoBuildBegins(tid);
    if (g_buildMode != 0) fail |= 1;
    HealthHook(e1, 1, 0, 0, 0);
    HealthHook(e1, 1, 0, 0, 0);
    if (g_fakeCalls != 2 || g_hits.load() != 0) fail |= 2;
    ItemSortMemoBuildEnds();
    if (g_buildMode != 0 || g_owner != 0) fail |= 4;
    // on: asked once per entry per build, the same float
    g_mode = 1;
    g_fakeCalls = 0;
    ItemSortMemoBuildBegins(tid);
    const float a = HealthHook(e1, 1, 0, 0, 0);
    const float b = HealthHook(e2, 1, 0, 0, 0);
    const float a2 = HealthHook(e1, 1, 0, 0, 0);
    const float b2 = HealthHook(e2, 1, 0, 0, 0);
    if (g_fakeCalls != 2 || a != a2 || b != b2 || a != FakeHealth(e1, 1, 0, 0, 0) || g_hits.load() != 2) fail |= 8;
    g_fakeCalls = 0;
    // a new answer after the build ends: the next build asks again
    ItemSortMemoBuildEnds();
    g_fakeShift = 7.0f;
    ItemSortMemoBuildBegins(tid);
    const float a3 = HealthHook(e1, 1, 0, 0, 0);
    if (g_fakeCalls != 1 || a3 != a + 7.0f) fail |= 16;
    ItemSortMemoBuildEnds();
    // outside a build: always asked
    g_fakeCalls = 0;
    HealthHook(e1, 1, 0, 0, 0);
    HealthHook(e1, 1, 0, 0, 0);
    if (g_fakeCalls != 2) fail |= 32;
    // many entries: kept up to 3/4 of the memory, the rest asked every time; every answer right
    ItemSortMemoBuildBegins(tid);
    g_fakeCalls = 0;
    for (int pass = 0; pass < 2; ++pass)
        for (uintptr_t i = 0; i < kSlots; ++i) {
            void* const e = reinterpret_cast<void*>(0x200000 + i * 0x18);
            if (HealthHook(e, 1, 0, 0, 0) != FakeHealth(e, 1, 0, 0, 0)) fail |= 64;
        }
    // pass 1 asks all kSlots, pass 2 the (kSlots - kMaxUsed) not kept; plus the check calls (2 * kSlots)
    if (g_used != kMaxUsed || g_fakeCalls != static_cast<int>(kSlots + (kSlots - kMaxUsed) + 2 * kSlots)) fail |= 128;
    ItemSortMemoBuildEnds();
    // a build on one thread does not serve another thread
    g_mode = 1;
    ItemSortMemoBuildBegins(tid);
    HealthHook(e1, 1, 0, 0, 0);
    g_owner ^= 1;
    g_fakeCalls = 0;
    HealthHook(e1, 1, 0, 0, 0);
    if (g_fakeCalls != 1 || g_foreign.load() != 1) fail |= 512;
    g_owner ^= 1;
    ItemSortMemoBuildEnds();
    g_mode = 0;
    ResetForTest();
    g_health = nullptr;
    g_testing = false;
    return fail;
}

}  // namespace opf
