// TransientHeapKeepMB (maplocal3 2026-12-16, S-051): free memory blocks for the pictures' short-lived textures are kept, up to a size.
//
// UE places the textures that live only within a frame on large memory blocks ("transient heaps", 128 MB or more each). A block
// that no frame has used for 16 frames is destroyed (UE 5.3 RHICoreTransientResourceAllocator.cpp, FRHITransientHeapCache::GarbageCollect,
// called once per frame from FD3D12Adapter::EndFrame; the 16 is a read-only console variable). The two pictures of the local map page
// need one block more than the world alone. After a door or a jump nearly every local open (and nearly every close of the map) makes a
// new one of 128 MB, and the render thread waits 4-5 ms for Windows; before the first of them in a session none of 10 opens did (one
// capture, review4; why is not known). Counted once: 138 blocks made in a 13 min session, 134 of them 128 MB.
//
// What this does: right before the engine's own clean-up it looks at the free blocks the clean-up would destroy now and makes as many
// of them as fit into the key's size look one frame too young. The engine's function then runs as always and destroys the rest. The kept
// ones come up again at the next frame's clean-up, so nothing is remembered between frames and 0 gives them all back at once.
//
// Same result: the engine hands free blocks out from the end of its list, and a block goes to the end when it is returned. A block kept
// beyond its 16 frames is nearer to the front than every block the engine itself would still have, so it is taken only when the engine
// would otherwise have made a new one. The blocks hold nothing across frames: the engine writes every such texture before it reads it,
// and it takes used blocks itself all the time. So the pictures are the same; only the waiting for a new block is gone.
//
// Memory: at most the key's size of video memory more than the game. Given back (0) under MemoryRelief and while the game's video memory
// plus the size is over Windows' budget for the game (CommandAllocatorTrim's step, as GpuPoolKeepMB).
//
// Found by bytes: GarbageCollect by its start, its age test (latency +1Ch, last use +70h, frame count +B8h), the size it takes off the sum
// (+28h), its list (+A8h, number +B0h); Acquire by the same list walked from its end. Its lock must be Windows' EnterCriticalSection (it can be
// entered twice). The function is virtual: the table slots that hold it are pointed at the hook. Start-up install when > 0, then live.
#include "common.h"

#include <windows.h>

#include <atomic>
#include <cstring>

namespace opf {
namespace {

constexpr char kPrologue[] =
    "40 53 48 81 EC 80 00 00 00 48 8D 59 70 48 89 7C 24 68 4C 89 6C 24 58 4C 8B E9 48 8B CB FF 15 ?? ?? ?? ?? 33 FF "
    "89 BC 24 90 00 00 00 41 39 BD B0 00 00 00";
constexpr size_t kLockCall = 29;
constexpr char kListLea[] = "4D 8D B5 A8 00 00 00";  // lea r14,[r13+A8h]
// mov rcx,[r14]; mov eax,[r13+1Ch]; mov r15,[rbx+rcx]; add rax,[r15+70h]; cmp rax,[r13+B8h]; ja; mov rax,[r15+28h]; sub [r13+C0h],rax
constexpr char kAgeTest[] =
    "49 8B 0E 41 8B 45 1C 4C 8B 3C 0B 49 03 47 70 49 3B 85 B8 00 00 00 0F 87 ?? ?? ?? ?? 49 8B 47 28 49 29 85 C0 00 00 00";
constexpr char kCycleInc[] = "48 FF 81 B8 00 00 00";  // inc qword [rcx+B8h]
// Acquire: mov r10d,[r15+B0h]; sub r10d,1; js; mov r11,[r15+A8h]; movsxd rdx,r10d; lea rcx,[r11+rdx*8]; nop; mov rdi,[rcx]; mov rax,[rdi+28h]
constexpr char kAcquire[] =
    "45 8B 97 B0 00 00 00 41 83 EA 01 78 ?? 4D 8B 9F A8 00 00 00 49 63 D2 49 8D 0C D3 0F 1F 00 48 8B 39 48 8B 47 28";
constexpr size_t kSpan = 0x300;
constexpr int kMaxSlots = 8;

constexpr uint32_t kLatency = 0x1C, kCs = 0x70, kFree = 0xA8, kFreeNum = 0xB0, kCycle = 0xB8;
constexpr uint32_t kHeapSize = 0x28, kHeapLast = 0x70;
constexpr int32_t kMaxFree = 4096;
constexpr int kMaxHeld = 16;  // remembered for the counters only

using GcFn = void (*)(void*);
GcFn g_orig = nullptr;
GcFn g_testOrig = nullptr;  // self-test only
bool g_installed = false;
std::atomic<uint64_t> g_limit{0};
int g_limitMB = 0;
bool g_tight = false;  // monitor thread

std::atomic<uint64_t> g_heldBytes{0}, g_heldMost{0}, g_used{0}, g_passed{0};
const void* g_heldPtr[kMaxHeld];  // the clean-up's thread only (one per frame, under the cache's lock)
int g_heldN = 0;

// under the cache's lock: the free blocks the clean-up would destroy now, as many as fit, made one frame too young.
// Returns how many of the ones kept last time the engine has taken since.
uint64_t Keep(uint8_t* c, uint64_t limit)
{
    const uint64_t latency = *reinterpret_cast<const uint32_t*>(c + kLatency), cycle = *reinterpret_cast<const uint64_t*>(c + kCycle);
    uint8_t* const* const list = *reinterpret_cast<uint8_t* const* const*>(c + kFree);
    const int32_t n = *reinterpret_cast<const int32_t*>(c + kFreeNum);
    const void* now[kMaxHeld] = {};
    int nowN = 0;
    uint64_t held = 0, passed = 0;
    if (list && n > 0 && n <= kMaxFree && latency >= 1)
        for (int32_t i = 0; i < n; ++i) {
            uint8_t* const heap = list[i];
            uint64_t& last = *reinterpret_cast<uint64_t*>(heap + kHeapLast);
            if (last + latency > cycle) continue;  // the engine keeps it itself
            const uint64_t size = *reinterpret_cast<const uint64_t*>(heap + kHeapSize);
            if (held + size > limit) { ++passed; continue; }  // it goes, as in the game
            last = cycle - latency + 1;
            held += size;
            if (nowN < kMaxHeld) now[nowN++] = heap;
        }
    uint64_t used = 0;  // held last time, not among the old free ones now: taken by the engine (only Acquire takes one out before the clean-up)
    for (int i = 0; limit && i < g_heldN; ++i) {
        bool still = false;
        for (int k = 0; k < nowN; ++k) still |= now[k] == g_heldPtr[i];
        if (!still) ++used;
    }
    memcpy(g_heldPtr, now, sizeof now[0] * static_cast<size_t>(nowN));
    g_heldN = nowN;
    if (used) g_used.fetch_add(used, std::memory_order_relaxed);
    if (passed) g_passed.fetch_add(passed, std::memory_order_relaxed);
    g_heldBytes.store(held, std::memory_order_relaxed);
    if (held > g_heldMost.load(std::memory_order_relaxed)) g_heldMost.store(held, std::memory_order_relaxed);
    return used;
}

void Hook(void* self)
{
    const GcFn orig = g_testOrig ? g_testOrig : g_orig;
    const uint64_t limit = g_limit.load(std::memory_order_relaxed);
    if (limit || g_heldN) {
        auto* const cs = reinterpret_cast<CRITICAL_SECTION*>(static_cast<uint8_t*>(self) + kCs);
        EnterCriticalSection(cs);  // the cache's own lock (its functions take it themselves)
        [[maybe_unused]] const uint64_t used = Keep(static_cast<uint8_t*>(self), limit);
        LeaveCriticalSection(cs);
    }
    orig(self);
}

bool In(const Section& text, uint8_t* fn, const char* pattern)
{
    const Pattern p = ParsePattern(pattern);
    if (!fn || fn < text.begin || fn >= text.end) return false;
    const size_t avail = static_cast<size_t>(text.end - fn);
    const size_t span = avail < kSpan ? avail : kSpan;
    if (p.size() == 0 || span < p.size()) return false;
    for (uint8_t* q = fn; q + p.size() <= fn + span; ++q)
        if (MatchesAt(q, p)) return true;
    return false;
}

}  // namespace

const char* TransientHeapKeepFind(const GameModule& game, TransientHeapKeepSites* out)
{
    TransientHeapKeepSites s;
    const auto a = FindAll(game.text, ParsePattern(kPrologue));
    if (a.size() != 1) return "the blocks' clean-up not found once";
    s.collect = a[0];
    if (!In(game.text, s.collect, kListLea) || !In(game.text, s.collect, kAgeTest) || !In(game.text, s.collect, kCycleInc))
        return "the clean-up's age test is not as expected";
    if (!GameImportIsEnterCriticalSection(game, RipTarget(s.collect + kLockCall, 2, 6))) return "the clean-up's lock is not EnterCriticalSection";
    const auto q = FindAll(game.text, ParsePattern(kAcquire));
    if (q.size() != 1) return "the function that hands the blocks out is not as expected";
    s.acquire = q[0];
    const uint64_t want = reinterpret_cast<uint64_t>(s.collect);
    for (uint8_t* p = game.rdata.begin; p + 8 <= game.rdata.end; p += 8) {
        if (*reinterpret_cast<const uint64_t*>(p) != want) continue;
        if (s.slotCount == kMaxSlots) return "more table slots than expected";
        s.slots[s.slotCount++] = reinterpret_cast<void**>(p);
    }
    if (!s.slotCount) return "no table slot holds the clean-up";
    *out = s;
    return nullptr;
}

bool InstallTransientHeapKeep(bool beforeGameCode)
{
    if (g_installed) return true;
    if (!beforeGameCode) { Log("[heapkeep] TransientHeapKeepMB: only installed while the game starts"); return false; }
    TransientHeapKeepSites s;
    if (const char* const why = TransientHeapKeepFind(Game(), &s)) { Log("[heapkeep] TransientHeapKeepMB: %s: not installed", why); return false; }
    g_orig = reinterpret_cast<GcFn>(s.collect);
    for (int i = 0; i < s.slotCount; ++i)
        if (!WritePointer(s.slots[i], reinterpret_cast<void*>(&Hook))) {
            for (int k = 0; k < i; ++k) WritePointer(s.slots[k], s.collect);
            Log("[heapkeep] TransientHeapKeepMB: could not write a table slot: not installed");
            return false;
        }
    g_installed = true;
    Log("[heapkeep] TransientHeapKeepMB installed: the clean-up exe+0x%X in %d table slots, Acquire exe+0x%X",
        static_cast<unsigned>(s.collect - Game().base), s.slotCount, static_cast<unsigned>(s.acquire - Game().base));
    return true;
}

// the size to apply now: 0 under memory relief or while the game's video memory plus the size is over its budget
int TransientHeapKeepBudgetStep(int mb, bool relief, uint64_t vram, uint64_t vramBudget)
{
    const bool was = g_tight;
    g_tight = mb > 0 && AllocatorTrimTightStep(g_tight, vram, vramBudget, static_cast<uint64_t>(mb) << 20, false);
    if (g_tight != was && g_installed)
        Log(g_tight ? "[heapkeep] video memory %.2f GB + %d MB is over the %.2f GB budget: nothing kept"
                    : "[heapkeep] video memory %.2f GB leaves room for %d MB again (budget %.2f GB)",
            vram / 1073741824.0, mb, vramBudget / 1073741824.0);
    return relief || g_tight ? 0 : mb;
}

void SetTransientHeapKeep(int mb, bool relief)  // monitor thread, once a second
{
    if (!g_installed) return;
    uint64_t vram = 0, budget = 0;
    LatestGameVram(&vram, &budget);
    if (mb != g_limitMB) {
        g_limitMB = mb;
        if (mb) Log("[heapkeep] TransientHeapKeepMB=%d: free blocks up to this size are kept (game: destroyed after 16 unused frames)", mb);
        else Log("[heapkeep] TransientHeapKeepMB=0: free blocks are destroyed after 16 unused frames, as the game does");
    }
    g_limit.store(static_cast<uint64_t>(TransientHeapKeepBudgetStep(mb, relief, vram, budget)) << 20, std::memory_order_relaxed);
}

void LogTransientHeapKeepStats()
{
    if (!g_installed) return;
    const uint64_t used = g_used.exchange(0), passed = g_passed.exchange(0), held = g_heldBytes.load(), most = g_heldMost.exchange(held);
    if (used || most)
        Log("[heapkeep] kept %.0f MB of free blocks (most %.0f); taken again by the engine %llu times (each a new block and its wait saved); "
            "%llu did not fit and went", held / 1048576.0, most / 1048576.0, static_cast<unsigned long long>(used),
            static_cast<unsigned long long>(passed));
}

// ---- self-test: a fake cache; the engine's clean-up and Acquire written after UE 5.3's source ----
namespace {
struct FakeHeap {
    alignas(8) uint8_t b[0x80];
};
constexpr int kFakeMax = 12;
uint8_t* g_fakeList[kFakeMax];
int g_fakeGone = 0;
uint64_t& U64(uint8_t* p, uint32_t at) { return *reinterpret_cast<uint64_t*>(p + at); }
int32_t& I32(uint8_t* p, uint32_t at) { return *reinterpret_cast<int32_t*>(p + at); }
uint8_t* FakeTake(uint8_t* c, int32_t i)
{
    uint8_t* const h = g_fakeList[i];
    int32_t& n = I32(c, kFreeNum);
    for (int32_t k = i; k + 1 < n; ++k) g_fakeList[k] = g_fakeList[k + 1];
    --n;
    return h;
}
void FakeCollect(void* self)
{
    uint8_t* const c = static_cast<uint8_t*>(self);
    auto* const cs = reinterpret_cast<CRITICAL_SECTION*>(c + kCs);
    EnterCriticalSection(cs);
    for (int32_t i = 0; i < I32(c, kFreeNum); ++i)
        if (U64(g_fakeList[i], kHeapLast) + static_cast<uint32_t>(I32(c, kLatency)) <= U64(c, kCycle)) { FakeTake(c, i--); ++g_fakeGone; }
    ++U64(c, kCycle);
    LeaveCriticalSection(cs);
}
uint8_t* FakeAcquire(uint8_t* c, uint64_t size)
{
    for (int32_t i = I32(c, kFreeNum) - 1; i >= 0; --i)
        if (size <= U64(g_fakeList[i], kHeapSize)) return FakeTake(c, i);
    return nullptr;  // the engine makes a new one
}
void FakeForfeit(uint8_t* c, uint8_t* h)
{
    U64(h, kHeapLast) = U64(c, kCycle);
    g_fakeList[I32(c, kFreeNum)++] = h;
}
}  // namespace

int TransientHeapKeepTestLogic()
{
    constexpr uint64_t M = 1ull << 20;
    const uint64_t limit = g_limit.load();
    alignas(16) uint8_t c[0x100] = {};
    FakeHeap h[4] = {};
    auto* const cs = reinterpret_cast<CRITICAL_SECTION*>(c + kCs);
    InitializeCriticalSection(cs);
    uint8_t* const* const list = g_fakeList;
    memcpy(c + kFree, &list, sizeof list);
    int bad = 0;
    const auto want = [&](int bit, bool ok) { if (!ok) bad |= 1 << bit; };
    const auto reset = [&](int n, uint64_t size) {
        I32(c, kLatency) = 16;
        I32(c, kFreeNum) = 0;
        U64(c, kCycle) = 100;
        for (int i = 0; i < n; ++i) {
            U64(h[i].b, kHeapSize) = size;
            FakeForfeit(c, h[i].b);
        }
        g_fakeGone = 0;
        g_heldN = 0;
        g_used = 0;
        g_passed = 0;
    };
    const auto frames = [&](int n) { for (int i = 0; i < n; ++i) Hook(c); };
    g_testOrig = &FakeCollect;
    g_limit = 0;
    reset(1, 128 * M);
    frames(16);
    want(0, g_fakeGone == 0);
    frames(1);
    want(1, g_fakeGone == 1 && U64(c, kCycle) == 117);  // key off: gone at the 17th clean-up, as in the game
    g_limit = 128 * M;
    reset(1, 128 * M);
    frames(16);
    want(2, g_heldN == 0);  // young: the engine's own keeping, not counted
    frames(1000);
    want(3, g_fakeGone == 0 && I32(c, kFreeNum) == 1 && g_heldN == 1 && g_heldBytes.load() == 128 * M && U64(c, kCycle) == 1116);
    g_limit = 0;
    frames(1);
    want(4, g_fakeGone == 1 && I32(c, kFreeNum) == 0 && g_used.load() == 0);  // switched off: gone at the next clean-up
    g_limit = 128 * M;
    reset(3, 128 * M);
    frames(40);
    want(5, g_fakeGone == 2 && I32(c, kFreeNum) == 1 && list[0] == h[0].b);  // one fits
    FakeForfeit(c, h[1].b);
    want(6, FakeAcquire(c, 64 * M) == h[1].b);  // a block the engine still has itself is handed out before the kept one
    want(7, FakeAcquire(c, 64 * M) == h[0].b && FakeAcquire(c, 64 * M) == nullptr);  // the kept one only instead of a new one
    frames(1);
    want(8, g_used.load() == 1 && g_heldN == 0);
    FakeForfeit(c, h[0].b);
    frames(16);
    want(9, g_heldN == 0 && g_fakeGone == 2);  // back in the engine's own 16 frames
    frames(1);
    want(10, g_heldN == 1 && g_fakeGone == 2);
    reset(2, 128 * M);
    U64(h[0].b, kHeapSize) = 512 * M;  // a block over the size goes, a later one that fits stays
    frames(20);
    want(11, g_fakeGone == 1 && I32(c, kFreeNum) == 1 && list[0] == h[1].b);
    reset(1, 128 * M);
    I32(c, kLatency) = 0;
    frames(1);
    want(12, g_fakeGone == 1);  // an unexpected latency: the engine's function alone
    // the budget step
    constexpr uint64_t G = 1ull << 30;
    g_tight = false;
    want(13, TransientHeapKeepBudgetStep(128, false, 8 * G, 14 * G) == 128);
    want(14, TransientHeapKeepBudgetStep(128, true, 8 * G, 14 * G) == 0);
    want(15, TransientHeapKeepBudgetStep(128, false, 14 * G - 64 * M, 14 * G) == 0);
    want(16, TransientHeapKeepBudgetStep(128, false, 14 * G - 300 * M, 14 * G) == 0);  // it ends 512 MB below, not at once
    want(17, TransientHeapKeepBudgetStep(128, false, 13 * G, 14 * G) == 128);
    g_tight = false;
    g_testOrig = nullptr;
    g_limit = limit;
    g_heldN = 0;
    g_heldBytes = 0;
    g_heldMost = 0;
    g_used = 0;
    g_passed = 0;
    DeleteCriticalSection(cs);
    return bad;
}

}  // namespace opf
