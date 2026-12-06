// OwnerScanHint (worker s058cut, 2026-12-03; S-058): when the old engine asks "which dialogue topic holds this topic
// info" for the info records of its start-up data load, the topic that held the previous info is checked first.
//
// What the game does (game behaviour, also without OblivionPerfFix; our reading of build 19115871): the function at
// exe+0x684DB60 (info) walks the data handler's topic list ([exe+0x9480018]+0xF8, nodes {topic, next}, stopping at the
// first node with no topic) and for each topic its list of info arrays (topic +0x50, nodes {array, next}, stopping at a
// node with no array; array: items at +0x10, count at +0x1C) for the FIRST non-null entry whose form id (+0x10) equals
// the info's; the topic is returned when that entry is the info itself, else the walk goes on with the next topic; null
// when no topic qualifies. A linear walk over every topic and every info before the answer. The info's reset (vtable
// slot 6 of the topic info, exe+0x6825710) calls it to take the info out of its topic before the record is read again;
// at start-up that happens for each info record a later plugin repeats (about 20,000 with the game's own plugins), so the
// walks add up to about 0.4 s on the old engine's thread while the start-up screen is black and the game thread waits
// (findings `gapfix`, `s058probe`).
//
// What this does: the function's entry jumps to ours. For calls from that reset (its call site is matched; every other
// caller runs the game's walk untouched) on the same thread, the topic the previous call returned (the "hint") is checked
// first with the game's own per-topic test (its info arrays in the same order, the first entry with the info's id must be
// the info itself). If it passes, that topic is returned; else the game's walk runs and its answer becomes the next hint.
// The records of one topic come one after another in a plugin, so nearly every call is answered by the hint.
// Identical when an info is held by at most one topic, which is how the game keeps them: an info enters a topic's array
// through its reset (which first takes it out of the topic holding it, found by this very function) and keeps its slot
// index in one field (+0x40), so it is never in two topics at once. If it were (the case a hint could answer
// differently: the game would return the earlier topic in the list), the lab compare mode counts it: on every call the
// game's walk runs and the hint's answer is compared. Hints are used only during the start-up burst: the first gap of
// more than 2 s between two reset calls ends them for good (no topic is freed during the data load; later calls run the
// game's walk), and a call from any other caller clears the thread's hint.
//
// Key OwnerScanHint: 0 = the game's walk every time; 1 = the hint. Start-up install only (version.dll route); with it
// installed 1 -> 0 live goes back to the game's walk. Lab: 2 = compare (the game's walk runs and its answer is used; the
// hint's answer is compared; mismatches counted and logged), with the calls timed.
#include "common.h"

#include <atomic>
#include <intrin.h>

namespace opf {
namespace {

// exe+0x684DB60 matched whole (the walk, its fields and its return of the topic when the first id match is the info)
constexpr char kScan[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 48 8B 3D ?? ?? ?? ?? 48 8B E9 48 81 C7 F8 00 00 00 74 66 "
    "48 8B 37 48 85 F6 74 5E 48 8B 7F 08 4C 8D 5E 50 8B 5D 10 4D 85 DB 74 41 90 4D 8B 13 4D 85 D2 74 38 45 8B 4A 1C 4D 8B "
    "5B 08 45 85 C9 74 26 33 C0 45 85 C9 74 1F 41 3B C1 73 13 49 8B 4A 10 4C 8B 04 C1 4D 85 C0 74 06 41 39 58 10 74 0F FF "
    "C0 41 3B C1 72 E6 4D 85 DB 75 C0 45 33 C0 4C 3B C5 74 1C 48 85 FF 75 9A 33 C0 48 8B 5C 24 08 48 8B 6C 24 10 48 8B 74 "
    "24 18 48 8B 7C 24 20 C3 48 8B C6 EB E6";
constexpr size_t kHandlerMov = 0x14;  // mov rdi,[rip+disp32]: the data handler pointer (7 bytes)
constexpr size_t kPrologue = 10;      // mov [rsp+8],rbx; mov [rsp+10h],rbp: moved to the trampoline
// the info reset's call (exe+0x6825710): mov rbx,rcx; unless flag 0x4000, if the info's slot index (+0x40) is not
// 0xFFFF, call the walk; if a topic, take the info out of it. (The info's destructor exe+0x6825450 has the same call after
// writing its vtable, "48 89 01" instead of "48 8B D9": not matched, so destruction always runs the game's walk.)
constexpr char kResetSite[] =
    "48 8B D9 8B 41 0C C1 E8 0E A8 01 75 ?? B8 FF FF 00 00 66 39 41 40 74 15 E8 ?? ?? ?? ?? 48 85 C0 74 0B 48 8B D0 48 8B CB E8";
constexpr size_t kResetCall = 0x18;
constexpr uint32_t kTopicArrays = 0x50, kItems = 0x10, kCount = 0x1C, kFormId = 0x10;

struct LinkNode {
    uint8_t* item;
    LinkNode* next;
};
using ScanFn = uint8_t* (*)(uint8_t* info);

bool g_installed = false;
std::atomic<int> g_mode{0};
ScanFn g_orig = nullptr;
void* g_site = nullptr;               // the reset's return address
std::atomic<bool> g_open{true};       // hints allowed (one-way: closed by the first gap > 2 s between reset calls)
std::atomic<int64_t> g_lastQpc{0};
int64_t g_gapTicks = 0;
thread_local uint8_t* t_hint = nullptr;
std::atomic<uint64_t> s_calls{0}, s_hits{0}, s_misses{0}, s_other{0}, s_compared{0}, s_mismatch{0}, s_ticks{0}, s_lines{0};

// The game's per-topic test: the first non-null entry of the topic's info arrays with the info's id is the info itself.
bool TopicHolds(const uint8_t* topic, const uint8_t* info)
{
    const uint32_t id = *reinterpret_cast<const uint32_t*>(info + kFormId);
    const LinkNode* n = reinterpret_cast<const LinkNode*>(topic + kTopicArrays);
    for (;;) {
        const uint8_t* const arr = n->item;
        if (!arr) return false;
        const uint32_t count = *reinterpret_cast<const uint32_t*>(arr + kCount);
        const LinkNode* const next = n->next;
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* const e = (*reinterpret_cast<uint8_t* const* const*>(arr + kItems))[i];
            if (e && *reinterpret_cast<const uint32_t*>(e + kFormId) == id) return e == info;
        }
        if (!next) return false;
        n = next;
    }
}

}  // namespace

// The entry's target (public for the self-test; the self-test passes the return address it wants to stand for).
uint8_t* OwnerScanHintCall(uint8_t* info, void* returnAddress)
{
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (mode == 0) return g_orig(info);
    if (returnAddress != g_site) {
        t_hint = nullptr;
        s_other.fetch_add(1, std::memory_order_relaxed);
        return g_orig(info);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const int64_t last = g_lastQpc.exchange(now.QuadPart, std::memory_order_relaxed);
    if (last && now.QuadPart - last > g_gapTicks && g_open.load(std::memory_order_relaxed)) {
        g_open = false;
        Log("[ownerhint] the start-up burst of info resets is over (a gap of %.1f s): the game's walk from now on",
            static_cast<double>(now.QuadPart - last) / static_cast<double>(g_gapTicks) * 2.0);
    }
    if (!g_open.load(std::memory_order_relaxed)) {
        t_hint = nullptr;
        return g_orig(info);
    }
    s_calls.fetch_add(1, std::memory_order_relaxed);
    uint8_t* const hint = t_hint;
    if (hint && TopicHolds(hint, info)) {
        s_hits.fetch_add(1, std::memory_order_relaxed);
        return hint;
    }
    uint8_t* const r = g_orig(info);
    s_misses.fetch_add(1, std::memory_order_relaxed);
    t_hint = r;
    return r;
}

namespace {

uint8_t* ScanHook(uint8_t* info) { return OwnerScanHintCall(info, _ReturnAddress()); }

struct Found {
    uint8_t* fn = nullptr;
    uint8_t* site = nullptr;  // the reset's return address
    uint8_t** handler = nullptr;
};

bool Discover(const GameModule& game, Found* f, const char** why)
{
    const auto hits = FindAll(game.text, ParsePattern(kScan));
    if (hits.size() != 1) { *why = "the topic-of-info walk was not found once"; return false; }
    uint8_t* const fn = hits[0];
    uint8_t** const handler = reinterpret_cast<uint8_t**>(RipTarget(fn + kHandlerMov, 3, 7));
    if (!game.data.Contains(handler)) { *why = "its data handler pointer is not in .data"; return false; }
    const auto sites = FindAll(game.text, ParsePattern(kResetSite));
    uint8_t* site = nullptr;
    int n = 0;
    for (uint8_t* s : sites)
        if (RipTarget(s + kResetCall, 1, 5) == fn) site = s + kResetCall + 5, ++n;
    if (n != 1) { *why = "the info reset's call of the walk was not found once"; return false; }
    f->fn = fn;
    f->site = site;
    f->handler = handler;
    return true;
}

bool Patch(const Found& f, const char** why)
{
    uint8_t* const region = AllocNearGame(64);
    if (!region) { *why = "no memory near the game's code"; return false; }
    memcpy(region, f.fn, kPrologue);
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(region + kPrologue, jmpAbs, sizeof jmpAbs);
    uint8_t* const back = f.fn + kPrologue;
    memcpy(region + kPrologue + sizeof jmpAbs, &back, sizeof back);
    uint8_t* const stub = region + 32;
    memcpy(stub, jmpAbs, sizeof jmpAbs);
    void* const hook = reinterpret_cast<void*>(&ScanHook);
    memcpy(stub + sizeof jmpAbs, &hook, sizeof hook);
    DWORD old;
    if (!VirtualProtect(region, 64, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(region);
        *why = "could not make the stubs executable";
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), region, 64);
    const int64_t rel = stub - (f.fn + 5);
    if (rel != static_cast<int32_t>(rel)) { FreeOwnCode(region); *why = "out of reach"; return false; }
    g_orig = reinterpret_cast<ScanFn>(region);
    uint8_t bytes[5] = {0xE9};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(bytes + 1, &rel32, 4);
    if (!WriteCode(f.fn, bytes)) { *why = "could not write the entry"; return false; }
    return true;
}

int ModeOf(int key)
{
    return key == 1 ? 1 : 0;
}

void InitClock()
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_gapTicks = 2 * f.QuadPart;  // 2 s
}

}  // namespace

bool InstallOwnerScanHint(bool beforeGameCode, int key)
{
    if (g_installed) return true;
    if (key == 0) {
        Log("[ownerhint] OwnerScanHint off in OblivionPerfFix.ini (takes a restart to switch on)");
        return false;
    }
    if (!beforeGameCode) {
        Log("[ownerhint] OwnerScanHint: only installed when the game starts (loaded late here), not installed");
        return false;
    }
    const GameModule& game = Game();
    Found f;
    const char* why = "";
    if (!Discover(game, &f, &why)) {
        Log("[ownerhint] OwnerScanHint not installed: %s", why);
        return false;
    }
    InitClock();
    g_site = f.site;
    g_mode = ModeOf(key);
    if (!Patch(f, &why)) {
        Log("[ownerhint] OwnerScanHint not installed: %s", why);
        return false;
    }
    g_installed = true;
    Log("[ownerhint] topic-of-info walk exe+0x%X (info reset's call returns to exe+0x%X): installed, %s",
        static_cast<unsigned>(f.fn - game.base), static_cast<unsigned>(f.site - game.base),
        g_mode == 1 ? "last topic checked first" : "compare (the game's walk kept, the hint compared)");
    return true;
}

bool OwnerScanHintInstalled() { return g_installed; }

void SetOwnerScanHint(int key)
{
    const int mode = ModeOf(key);
    if (!g_installed || g_mode.load() == mode) return;
    g_mode = mode;
    // Hints belong to one uninterrupted start-up burst: any live change ends them for good (else a 1 -> 0 -> 1 switch before
    // the first reset call would leave the 2 s cut-off without a first time, and hints could run outside the burst).
    if (g_open.exchange(false)) Log("[ownerhint] OwnerScanHint now %d (the start-up hints are over: the game's walk from now on)", mode);
    else Log("[ownerhint] OwnerScanHint now %d", mode);
}

void LogOwnerScanHintStats()
{
    if (!g_installed) return;
    const uint64_t calls = s_calls.exchange(0), hits = s_hits.exchange(0), misses = s_misses.exchange(0), other = s_other.exchange(0);
    const uint64_t cmp = s_compared.exchange(0), mis = s_mismatch.exchange(0), ticks = s_ticks.exchange(0);
    if (!calls && !other) return;
    (void)cmp;
    (void)mis;
    (void)ticks;
    Log("[ownerhint] since last report: %llu info resets (%llu answered by the hint, %llu by the game's walk), %llu other callers",
        static_cast<unsigned long long>(calls), static_cast<unsigned long long>(hits), static_cast<unsigned long long>(misses),
        static_cast<unsigned long long>(other));
}

// self-test
bool OwnerScanHintTestDiscover(const GameModule& game, uint32_t rva[3])
{
    Found f;
    const char* why = "";
    if (!Discover(game, &f, &why)) {
        printf("    OwnerScanHint discover: %s\n", why);
        return false;
    }
    rva[0] = static_cast<uint32_t>(f.fn - game.base);
    rva[1] = static_cast<uint32_t>(f.site - game.base);
    rva[2] = static_cast<uint32_t>(reinterpret_cast<uint8_t*>(f.handler) - game.base);
    return true;
}
// Patches the mapped exe's entry (the self-test then calls OwnerScanHintCall with the reset's return address).
bool OwnerScanHintTestInstall(const GameModule& game, int mode, void** site)
{
    Found f;
    const char* why = "";
    if (!Discover(game, &f, &why)) return false;
    InitClock();
    g_site = f.site;
    *site = f.site;
    g_mode = ModeOf(mode);
    if (!g_installed) {
        if (!Patch(f, &why)) return false;
        g_installed = true;
    }
    return true;
}
uint8_t* OwnerScanHintTestOrig(uint8_t* info) { return g_orig(info); }
void OwnerScanHintTestReset(int mode)
{
    g_mode = ModeOf(mode);
    t_hint = nullptr;
    g_open = true;
    g_lastQpc = 0;
}
void OwnerScanHintTestCounts(uint64_t* hits, uint64_t* misses, uint64_t* compared, uint64_t* mismatch)
{
    *hits = s_hits.exchange(0);
    *misses = s_misses.exchange(0);
    *compared = s_compared.exchange(0);
    *mismatch = s_mismatch.exchange(0);
    s_calls = 0;
    s_other = 0;
    s_ticks = 0;
}
bool OwnerScanHintTestOpen() { return g_open.load(); }
void OwnerScanHintTestAge(int64_t ticks) { g_lastQpc = g_lastQpc.load() - ticks; }

}  // namespace opf
