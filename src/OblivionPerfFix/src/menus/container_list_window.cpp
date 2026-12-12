// The container list window (worker tilefastbuild 2026-12-11; S-051 container opens): the two calls of the old engine's
// container item list build (Update_Container_Menu_Item_List_Handler, build 19115871 exe+0x675C060) that bracket one list
// build, shared by ItemSortMemo and ItemTileFast so that the same call sites are written once.
//
// The begin call (exe+0x675C133, the build's call of exe+0x6778B00) comes after the build's early exits and before its first
// entry is made; the end call (exe+0x675D20E, its call of exe+0x6759970) comes after the sort, the item tiles, the stale-tile
// clean-up and the freeing of every entry of the build. Between them there is no return, no indirect jump and no jump out of
// the range (sortmemorev, 2026-12-11). Each key's "build begins" / "build ends" runs here, on the build's thread.
//
// A begin while a window is already open (a nested build, never seen; or a build whose end was skipped by an exception)
// closes the window instead: both keys run the game's own code until the next build begins. So a key's memory is only ever
// used inside one build that it saw begin.
//
// Start-up only: the end site's rel32 crosses an 8-byte boundary, so it cannot be written atomically while the old-engine
// thread may run; a late load (OBSE64 classified late) refuses with a log line.
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

// The list build's call of exe+0x6778B00 after the container cast (exe+0x675C0F1; the call at +0x42):
//   movzx edx,byte [r13+0A9h]; mov rcx,rdi; call (item count); mov ebx,eax; mov [rsp+3Ch],eax; mov dword [rsp+20h],0;
//   lea r9,..; lea r8,..; xor edx,edx; mov rcx,[r13+88h]; call __RTDynamicCast; mov rsi,rax; mov [rsp+70h],rax;
//   call exe+0x6778B00; mov dword [rsp+58h],0
constexpr char kBegin[] =
    "41 0F B6 95 A9 00 00 00 48 8B CF E8 ?? ?? ?? ?? 8B D8 89 44 24 3C C7 44 24 20 00 00 00 00 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 "
    "?? ?? ?? ?? 33 D2 49 8B 8D 88 00 00 00 E8 ?? ?? ?? ?? 48 8B F0 48 89 44 24 70 E8 ?? ?? ?? ?? C7 44 24 58 00 00 00 00";
constexpr size_t kBeginSite = 0x42;
// The build's end: mov edx,[r13+80h]; mov rcx,r13; call exe+0x6759970 (after the clean-up loop); two stores.
constexpr char kEnd[] = "41 8B 95 80 00 00 00 49 8B CD E8 ?? ?? ?? ?? C7 44 24 68 00 00 00 00 C7 44 24 6C 00 00 00 00";
constexpr size_t kEndSite = 10;

using Fn4 = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t);
Fn4 g_beginFn = nullptr, g_endFn = nullptr;
uint8_t* g_thunks = nullptr;
bool g_installed = false, g_searched = false, g_result = false;
std::atomic<DWORD> g_open{0};  // the thread of the open window (0 = none)
std::atomic<uint64_t> g_windows{0}, g_closedEarly{0};
// self-test: the key callbacks can be replaced by fakes
void (*g_testBegin)(DWORD) = nullptr;
void (*g_testEnd)() = nullptr;

void KeysBegin(DWORD tid)
{
    if (g_testBegin) return g_testBegin(tid);
    ItemSortMemoBuildBegins(tid);
    ItemTileFastBuildBegins(tid);
}

void KeysEnd()
{
    if (g_testEnd) return g_testEnd();
    ItemSortMemoBuildEnds();
    ItemTileFastBuildEnds();
}

uint64_t BeginHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    const DWORD tid = GetCurrentThreadId();
    if (g_open.load(std::memory_order_relaxed) != 0) {
        // nested build, or a build whose end never came: game's code until the next build
        g_open.store(0, std::memory_order_relaxed);
        g_closedEarly.fetch_add(1, std::memory_order_relaxed);
        KeysEnd();
    } else {
        g_open.store(tid, std::memory_order_relaxed);
        g_windows.fetch_add(1, std::memory_order_relaxed);
        KeysBegin(tid);
    }
    return g_beginFn(a, b, c, d);
}

uint64_t EndHook(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    if (g_open.load(std::memory_order_relaxed) == GetCurrentThreadId()) {
        g_open.store(0, std::memory_order_relaxed);
        KeysEnd();
    }
    return g_endFn(a, b, c, d);
}

}  // namespace

namespace {
// The first successful search's sites (tilefastm 2026-12-11): once the window is written, its begin / end calls point at our
// thunks and a second search (the second key's) would no longer see the game's targets; it gets this copy instead.
ContainerListWindowSites g_found{};
const void* g_foundBase = nullptr;
}  // namespace

bool ContainerListWindowFind(const GameModule& game, ContainerListWindowSites* out)
{
    if (g_foundBase && g_foundBase == static_cast<const void*>(game.base)) {
        *out = g_found;
        return true;
    }
    *out = {};
    const auto begins = FindAll(game.text, ParsePattern(kBegin));
    const auto ends = FindAll(game.text, ParsePattern(kEnd));
    if (begins.size() != 1 || ends.size() != 1) return false;
    uint8_t* const fn = PrimaryFunction(game, begins[0]);
    if (!fn || PrimaryFunction(game, ends[0]) != fn || !(begins[0] < ends[0])) return false;
    out->function = fn;
    out->begin = begins[0] + kBeginSite;
    out->end = ends[0] + kEndSite;
    out->beginTarget = RipTarget(out->begin, 1, 5);
    out->endTarget = RipTarget(out->end, 1, 5);
    if (!game.text.Contains(out->beginTarget) || !game.text.Contains(out->endTarget)) return false;
    g_found = *out;
    g_foundBase = game.base;
    return true;
}

bool InstallContainerListWindow(bool beforeGameCode)
{
    if (g_searched) return g_result;  // the second key shares the first one's install
    g_searched = true;
    if (!beforeGameCode) {
        Log("[listwin] container list window: start-up only (loaded late here), not installed (ItemSortMemo / ItemTileFast stay off)");
        return false;
    }
    const GameModule& game = Game();
    ContainerListWindowSites s;
    if (!ContainerListWindowFind(game, &s)) {
        Log("[listwin] container list window not installed: the container item list build (Update_Container_Menu_Item_List_Handler) "
            "not found by its byte patterns (another game version?)");
        return false;
    }
    // Two jump thunks near the game's code: jmp [rip+0]; dq target (14 bytes each, 16 apart).
    uint8_t* const thunks = AllocNearGame(32);
    if (!thunks) {
        Log("[listwin] container list window not installed: no free memory near the game's code");
        return false;
    }
    void* const targets[2] = {reinterpret_cast<void*>(&BeginHook), reinterpret_cast<void*>(&EndHook)};
    for (int i = 0; i < 2; ++i) {
        uint8_t* const t = thunks + 16 * i;
        const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
        memcpy(t, jmp, sizeof jmp);
        memcpy(t + 6, &targets[i], sizeof targets[i]);
    }
    DWORD old;
    if (!VirtualProtect(thunks, 32, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(thunks);
        Log("[listwin] container list window not installed: thunk protection");
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), thunks, 32);
    g_beginFn = reinterpret_cast<Fn4>(s.beginTarget);
    g_endFn = reinterpret_cast<Fn4>(s.endTarget);
    // The end first, then the begin: a build can only open a window when its end is in place.
    uint8_t* const sites[2] = {s.end, s.begin};
    uint8_t* const to[2] = {thunks + 16, thunks};
    uint8_t* const orig[2] = {s.endTarget, s.beginTarget};
    for (int i = 0; i < 2; ++i) {
        const int64_t rel = to[i] - (sites[i] + 5);
        bool ok = rel == static_cast<int32_t>(rel);
        if (ok) {
            uint8_t patch[5]{0xE8};
            const int32_t rel32 = static_cast<int32_t>(rel);
            memcpy(patch + 1, &rel32, 4);
            ok = WriteCode(sites[i], patch);
        }
        if (!ok) {
            for (int j = 0; j < i; ++j) {  // the sites written so far back to the game's targets
                uint8_t back[5]{0xE8};
                const int32_t r = static_cast<int32_t>(orig[j] - (sites[j] + 5));
                memcpy(back + 1, &r, 4);
                WriteCode(sites[j], back);
            }
            FreeOwnCode(thunks);  // nothing runs them: start-up, and every site points at the game again
            g_beginFn = g_endFn = nullptr;
            Log("[listwin] container list window not installed: could not write a call site");
            return false;
        }
    }
    g_thunks = thunks;
    g_installed = g_result = true;
    Log("[listwin] container list window installed: build exe+0x%llX, begins at exe+0x%llX, ends at exe+0x%llX",
        static_cast<unsigned long long>(s.function - game.base), static_cast<unsigned long long>(s.begin - game.base),
        static_cast<unsigned long long>(s.end - game.base));
    return true;
}

bool ContainerListWindowInstalled() { return g_installed; }

uint64_t ContainerListWindowsClosedEarly() { return g_closedEarly.load(std::memory_order_relaxed); }

// ---- self-test: the nesting policy with fake key callbacks and fake targets (nothing installed) ----
namespace {
int g_tBegins = 0, g_tEnds = 0;
void TestBegin(DWORD) { ++g_tBegins; }
void TestEnd() { ++g_tEnds; }
uint64_t FakeTarget(uint64_t a, uint64_t b, uint64_t, uint64_t) { return a + b; }
}  // namespace

int ContainerListWindowTestLogic()
{
    if (g_installed) return 0x80000000;  // never on a live install
    int fail = 0;
    g_testBegin = &TestBegin;
    g_testEnd = &TestEnd;
    g_beginFn = g_endFn = &FakeTarget;
    g_open = 0;
    g_tBegins = g_tEnds = 0;
    g_closedEarly = 0;
    // an ordinary build: begin -> keys begin, end -> keys end; the targets are called with the arguments
    if (BeginHook(2, 3, 0, 0) != 5 || g_tBegins != 1 || g_open.load() != GetCurrentThreadId()) fail |= 1;
    if (EndHook(4, 5, 0, 0) != 9 || g_tEnds != 1 || g_open.load() != 0) fail |= 2;
    // an end without a window: nothing
    EndHook(0, 0, 0, 0);
    if (g_tEnds != 1) fail |= 4;
    // nested: outer begin, nested begin closes (keys end), nested end and outer end do nothing; the next build is normal
    BeginHook(0, 0, 0, 0);
    BeginHook(0, 0, 0, 0);
    if (g_tBegins != 2 || g_tEnds != 2 || g_open.load() != 0 || g_closedEarly.load() != 1) fail |= 8;
    EndHook(0, 0, 0, 0);
    EndHook(0, 0, 0, 0);
    if (g_tEnds != 2) fail |= 16;
    BeginHook(0, 0, 0, 0);
    if (g_tBegins != 3 || g_open.load() != GetCurrentThreadId()) fail |= 32;
    // a build whose end never came: the next begin closes, that build runs stock, the one after is normal again
    BeginHook(0, 0, 0, 0);
    EndHook(0, 0, 0, 0);
    BeginHook(0, 0, 0, 0);
    if (g_tBegins != 4 || g_tEnds != 3 || g_closedEarly.load() != 2) fail |= 64;
    EndHook(0, 0, 0, 0);
    if (g_tEnds != 4) fail |= 128;
    // another thread's end does not close this thread's window
    BeginHook(0, 0, 0, 0);
    g_open = g_open.load() ^ 1;
    EndHook(0, 0, 0, 0);
    if (g_tEnds != 4) fail |= 256;
    g_open = 0;
    g_testBegin = nullptr;
    g_testEnd = nullptr;
    g_beginFn = g_endFn = nullptr;
    g_closedEarly = 0;
    return fail;
}

}  // namespace opf
