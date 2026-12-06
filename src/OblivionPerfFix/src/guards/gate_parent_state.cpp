// GateParentStateFix: an Oblivion gate (and its map marker) left in the world while the main quest has not opened it (game bug).
//
// Every Oblivion gate of the game data is a chain of "enable parent" links (Oblivion.esm: 99 chains, none with the
// "opposite" flag): its map marker (type 11, hidden until discovered) -> the gate -> sometimes a spawn marker -> a root
// marker that starts disabled. The quests open a gate only by enabling a root (MQ03 / MQ06 / MQ10 stage scripts) or, for
// the 80 random gates, by the gate's own OnLoad script enabling its parent once MQ03 has allowed open gates. A reference
// always takes its parent's enable state when it is initialised, and Enable() / Disable() pass a change down to every
// child; the engine's own "sync with the enable parent" (build 19115871 exe+0x658D8B0) runs for each reference of a cell
// when the cell is attached (exe+0x66564D0). The gates are persistent references, which are attached at a load, not in
// play, so a gate or marker that ends up enabled under a disabled parent during play stays so until the next load: the
// gate stands in the world and its marker is revealed and discovered by the HUD's map-marker pass (exe+0x66FC120, which
// only tests the marker's own disabled flag), weeks of game time before the main quest allows it. Seen in a player's saves
// (S-113): three Blackwood random gates and their markers enabled under disabled roots from one session on, and the Anvil
// MQ11 gate marker discovered at MQ02. The path that enables them is not known yet; the fix names it in the log.
//
// The fix (only Oblivion-gate chains: a map marker of type 11 and the references above it; one direction only):
//  - the HUD's map-marker pass treats a gate marker whose chain has a member ENABLED under a parent whose own state says
//    disabled (parent disabled, or enabled with the opposite flag) as disabled (no reveal, no discover, no compass icon), and
//    after the pass, on the OblivionThread, the topmost such member gets the game's own Disable(), which passes the state
//    down to its children: what the engine's sync does for the same reference when its cell is attached. A chain that is
//    consistent is never touched, so the game is unchanged wherever it already follows the rule;
//  - the game's SetDisabled (exe+0x6612310: sets or clears the reference's disabled flag 0x800, then MarkChanged
//    0x40000001) is replaced by the same two steps plus a note of enabling calls under a disabled parent (any reference)
//    and of disabling calls on chain members with children: the calling code (8 return addresses) for the log line of a
//    later correction, so play logs show which code path left a gate enabled.
// Not covered on purpose: a member DISABLED under an enabled parent (the game may hide a closed gate on its own; no such
// case was seen). Scripts that enable or disable other parented references (Shivering Isles map markers, SE08 knights,
// MS92 ...; 46 script lines in Oblivion.esm) are outside the scope: no script toggles a non-root member of a gate chain.
// A mod that opens a gate by enabling the gate or its marker directly (its root left off) would be undone the same way;
// such a mod needs GateParentStateFix=0 (none of the game's own plugins does: rev-s113fix checked all 15).
// Budget (rev-s113fix S2-1): a reference corrected 3 times within 60 s is left to the game for the rest of the session
// (one log line; its gate map marker stays held back), so an unknown path that enables it again and again cannot turn one
// stuck gate into an Enable / Disable cycle (3D load, OnLoad script, creature) every frame.
// Cost: one call per map marker per frame (the flag test); an ENABLED gate marker also reads the disabled flags of its
// chain members, cached by the last full pass (2-3 references, no extra-data reads), so a break written outside SetDisabled
// cannot reveal or discover it in between (rev-s113fix S3-2); the full chain walk (2-3 extra-data reads per gate marker)
// runs when SetDisabled saw a relevant call, for a gate marker not yet cached, or once a second.
#include "common.h"

#include <atomic>
#include <cstring>
#include <windows.h>

namespace opf {
namespace {

// The engine's sync of a reference with its enable parent (build 19115871 exe+0x658D8B0), the source of every other address:
//   48 89 5C 24 18 48 89 6C 24 20 41 56 48 83 EC 20 48 8B D9
//   48 81 C1 88 00 00 00         add rcx,88h          the reference's extra data list
//   E8 [GetEnableParent]          +0x1A
//   48 8B E8 48 85 C0 74 ?? 48 89 74 24 30 48 8B C8 48 89 7C 24 38
//   E8 [self]                     +0x34                 sync the parent first
//   8B 7D 0C                      mov edi,[rbp+0Ch]     the parent's form flags
//   48 8D 8B 88 00 00 00 C1 EF 0B 40 80 E7 01 40 0F B6 F7
//   E8 [IsOpposite]               +0x4E
//   84 C0 74 08 40 80 F6 01 40 0F B6 FE 8B 4B 0C 8B 45 0C 48 8B 74 24 30 C1 E9 0B C1 E8 0B 32 C8 F6 C1 01 74 14
//   48 8B CB 40 84 FF 74 07
//   E8 [Disable]                  +0x7F
//   EB 05
//   E8 [Enable]                   +0x86
constexpr const char* kSync =
    "48 89 5C 24 18 48 89 6C 24 20 41 56 48 83 EC 20 48 8B D9 48 81 C1 88 00 00 00 E8 ?? ?? ?? ?? 48 8B E8 48 85 C0 74 ?? "
    "48 89 74 24 30 48 8B C8 48 89 7C 24 38 E8 ?? ?? ?? ?? 8B 7D 0C 48 8D 8B 88 00 00 00 C1 EF 0B 40 80 E7 01 40 0F B6 F7 "
    "E8 ?? ?? ?? ?? 84 C0 74 08 40 80 F6 01 40 0F B6 FE 8B 4B 0C 8B 45 0C 48 8B 74 24 30 C1 E9 0B C1 E8 0B 32 C8 F6 C1 01 "
    "74 14 48 8B CB 40 84 FF 74 07 E8 ?? ?? ?? ?? EB 05 E8 ?? ?? ?? ??";
constexpr size_t kSyncParent = 0x1A, kSyncSelf = 0x34, kSyncOpposite = 0x4E, kSyncDisable = 0x7F, kSyncEnable = 0x86;
// GetEnableParent (exe+0x6617350): GetExtraData(list, 3Fh), +0x18
constexpr const char* kGetParent = "48 83 EC 28 B2 3F E8 ?? ?? ?? ?? 48 85 C0 74 09 48 8B 40 18 48 83 C4 28 C3 48 83 C4 28 C3";
// IsOpposite (exe+0x6619380): GetExtraData(list, 3Fh), byte +0x20 & 1
constexpr const char* kOpposite = "48 83 EC 28 B2 3F E8 ?? ?? ?? ?? 48 85 C0 74 0B 0F B6 40 20 24 01 48 83 C4 28 C3 48 83 C4 28 C3";
// GetEnableChildren (exe+0x6617330, 0x20 before GetEnableParent): GetExtraData(list, 40h), +0x18 (the list head) or null
constexpr const char* kChildren = "48 83 EC 28 B2 40 E8 ?? ?? ?? ?? 48 8B D0 48 8D 48 18 33 C0 48 85 D2 48 0F 45 C1 48 83 C4 28 C3";
// Disable() (exe+0x657C050) starts by returning when the reference is already disabled: push rdi; sub rsp,50h;
// mov eax,[rcx+0Ch]; mov rdi,rcx; shr eax,0Bh; test al,1; jnz
constexpr const char* kDisable = "40 57 48 83 EC 50 8B 41 0C 48 8B F9 C1 E8 0B A8 01 0F 85";
// SetDisabled (exe+0x6612310), whole:
//   44 8B 41 0C        mov r8d,[rcx+0Ch]     41 8B C0 mov eax,r8d    0F BA F0 0B btr eax,0Bh    41 0F BA E8 0B bts r8d,0Bh
//   84 D2 test dl,dl   BA 01 00 00 40 mov edx,40000001h   44 0F 44 C0 cmove r8d,eax   44 89 41 0C mov [rcx+0Ch],r8d
//   48 8B 01 mov rax,[rcx]   48 FF A0 80 00 00 00 jmp [rax+80h]      (MarkChanged)
constexpr const char* kSetDisabled =
    "44 8B 41 0C 41 8B C0 0F BA F0 0B 41 0F BA E8 0B 84 D2 BA 01 00 00 40 44 0F 44 C0 44 89 41 0C 48 8B 01 48 FF A0 80 00 00 00";
// The HUD update's map-marker loop (exe+0x66FC5B4 in exe+0x66FC120): r14 = the entry {marker data, reference}
//   4C 8B 30 mov r14,[rax]   4D 85 F6 0F 84 ???????? test r14,r14; jz    48 8B 40 08 48 89 45 ?? (next node)
//   49 8B 4E 08 mov rcx,[r14+8]   8B 41 0C mov eax,[rcx+0Ch]   C1 E8 0B shr eax,0Bh   A8 01 test al,1   <- +0x14, 12 bytes
//   0F 85 ????????  jnz next (disabled: skipped)
//   48 8B 01 FF 90 18 03 00 00   the position (the reveal / discover distance follows)
constexpr const char* kLoop =
    "4C 8B 30 4D 85 F6 0F 84 ?? ?? ?? ?? 48 8B 40 08 48 89 45 ?? 49 8B 4E 08 8B 41 0C C1 E8 0B A8 01 0F 85 ?? ?? ?? ?? "
    "48 8B 01 FF 90 18 03 00 00";
constexpr size_t kLoopTest = 0x14, kLoopTestLen = 12;
// The HUD update's own start (a .pdata function; its one vtable slot is wrapped)
constexpr const char* kHudStart =
    "48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 54 41 55 41 56 41 57 48 8D A8 ?? ?? ?? ?? 48 81 EC ?? ?? ?? ??";

constexpr uint32_t kDisabledFlag = 0x800;
constexpr size_t kFlagsOff = 0x0C, kFormIdOff = 0x10, kBaseOff = 0x50, kExtraOff = 0x88;
constexpr size_t kParentOff = 0x18, kParentFlagsOff = 0x20;  // in the enable-parent extra data (type 3Fh)
constexpr size_t kMarkerTypeOff = 0x1A;                       // in the map marker's data (the HUD's own type getter)
constexpr uint16_t kGateMarkerType = 11;                      // "Oblivion gate" map marker
constexpr int kMaxDepth = 8;
constexpr uint64_t kFullPassMs = 1000;
constexpr int kBudget = 3;                // corrections of one reference ...
constexpr uint64_t kBudgetMs = 60000;     // ... within this window, then it is left to the game for the session

using GetExtraFn = uint8_t* (*)(void* list, uint8_t type);
using RefFn = void (*)(void* ref);
using MarkFn = void (*)(void* ref, uint32_t what);
using HudFn = void (*)(void* hud);

struct Event {
    const uint8_t* ref;
    uint64_t tick;
    uint8_t disabled;
    uint8_t frames;
    void* stack[8];
};
constexpr int kEvents = 64;

struct Queued {
    uint8_t* member;  // topmost enabled member under a disabled parent
    uint8_t* marker;
};
constexpr int kQueue = 16;

struct State {
    bool installed = false;
    uint8_t* setDisabled = nullptr;
    uint8_t* sync = nullptr;
    uint8_t* loopTest = nullptr;
    uint8_t* hud = nullptr;
    void** hudSlot = nullptr;
    uint8_t* stubs = nullptr;
    bool unwind = false;
    GetExtraFn getExtra = nullptr;
    RefFn disable = nullptr;
    HudFn hudOriginal = nullptr;
} s;

std::atomic<bool> g_on{false};
std::atomic<bool> g_dirty{true};
std::atomic<uint64_t> g_corrected{0}, g_heldBack{0}, g_enableUnderDisabled{0}, g_offOt{0}, g_passes{0}, g_givenUp{0};
uint64_t g_loggedCorrected = 0, g_loggedHeld = 0, g_loggedGivenUp = 0;
std::atomic<int> g_lines{0};
constexpr int kLines = 40;  // detailed correction lines per session (the minute line counts the rest)

SRWLOCK g_eventLock = SRWLOCK_INIT;
Event g_events[kEvents] = {};
int g_eventNext = 0;

// Chain members seen by the HUD pass (persistent references: never freed while the game runs). Insert-only, lock-free.
constexpr int kSet = 1024;
std::atomic<uintptr_t> g_set[kSet] = {};

// HUD-thread state (the pass and the repair run on the thread that runs the HUD update)
bool g_full = false;
uint64_t g_lastFull = 0;
Queued g_queue[kQueue] = {};
int g_queued = 0;
// Each gate marker's chain as the last walk saw it: member i (0 = the marker), its parent and the opposite flag. Between
// full passes an enabled gate marker's chain is checked from these (flag reads only). Persistent references.
struct Chain {
    const uint8_t* marker;
    uint8_t n;
    uint8_t opposite;  // bit i: member i's link is opposite
    uint8_t* member[kMaxDepth];
    const uint8_t* parent[kMaxDepth];
};
constexpr int kChains = 256;
Chain g_chains[kChains] = {};
// The correction budget per reference (S2-1): oldest entry replaced when full.
struct Budget {
    const uint8_t* ref;
    uint64_t first;
    int count;
    bool givenUp;
};
constexpr int kBudgets = 16;
Budget g_budget[kBudgets] = {};
uint64_t (*g_now)() = &GetTickCount64;
int g_testOt = 0;  // self-test: 1 = counts as the OblivionThread, 2 = does not
thread_local int t_ot = -1;

uint32_t Flags(const uint8_t* ref) { return *reinterpret_cast<const uint32_t*>(ref + kFlagsOff); }
bool Disabled(const uint8_t* ref) { return (Flags(ref) & kDisabledFlag) != 0; }
uint32_t FormId(const uint8_t* ref) { return ref ? *reinterpret_cast<const uint32_t*>(ref + kFormIdOff) : 0; }
uint32_t BaseId(const uint8_t* ref)
{
    const uint8_t* base = ref ? *reinterpret_cast<uint8_t* const*>(ref + kBaseOff) : nullptr;
    return FormId(base);
}

// The enable parent and its "opposite" flag (the game's own GetExtraData; null when the reference has none)
uint8_t* Parent(const uint8_t* ref, bool* opposite)
{
    uint8_t* const x = s.getExtra(const_cast<uint8_t*>(ref + kExtraOff), 0x3F);
    if (!x) return nullptr;
    *opposite = (x[kParentFlagsOff] & 1) != 0;
    return *reinterpret_cast<uint8_t**>(x + kParentOff);
}
bool HasChildren(const uint8_t* ref)
{
    uint8_t* const x = s.getExtra(const_cast<uint8_t*>(ref + kExtraOff), 0x40);
    if (!x) return false;
    const auto* const head = reinterpret_cast<void* const*>(x + 0x18);
    return head[0] || head[1];
}
// The state the parent gives its child: disabled = parent disabled XOR opposite
bool ParentSaysDisabled(const uint8_t* parent, bool opposite) { return Disabled(parent) != opposite; }

uintptr_t Hash(uintptr_t p) { return (p >> 4) * 0x9E3779B97F4A7C15ull >> 54; }  // 10 bits
bool InSet(const uint8_t* ref)
{
    const uintptr_t p = reinterpret_cast<uintptr_t>(ref);
    for (uintptr_t i = Hash(p), n = 0; n < kSet; ++n, i = (i + 1) & (kSet - 1)) {
        const uintptr_t v = g_set[i].load(std::memory_order_relaxed);
        if (v == p) return true;
        if (!v) return false;
    }
    return false;
}
void AddToSet(const uint8_t* ref)
{
    const uintptr_t p = reinterpret_cast<uintptr_t>(ref);
    for (uintptr_t i = Hash(p), n = 0; n < kSet; ++n, i = (i + 1) & (kSet - 1)) {
        uintptr_t v = g_set[i].load(std::memory_order_relaxed);
        if (v == p) return;
        if (!v && g_set[i].compare_exchange_strong(v, p, std::memory_order_relaxed)) return;
        if (v == p) return;
    }
}

void Note(const uint8_t* ref, bool disabled)
{
    Event e{};
    e.ref = ref;
    e.tick = g_now();
    e.disabled = disabled;
    // the game's frames from SetDisabled's caller on (ours, inlined or not, are dropped)
    void* raw[14];
    const USHORT n = RtlCaptureStackBackTrace(0, 14, raw, nullptr);
    const GameModule& game = Game();
    USHORT i = 0;
    while (i < n && !(raw[i] >= game.base && static_cast<uint8_t*>(raw[i]) < game.base + game.sizeOfImage)) ++i;
    for (; i < n && e.frames < 8; ++i) e.stack[e.frames++] = raw[i];
    AcquireSRWLockExclusive(&g_eventLock);
    g_events[g_eventNext] = e;
    g_eventNext = (g_eventNext + 1) % kEvents;
    ReleaseSRWLockExclusive(&g_eventLock);
}

// SetDisabled's replacement: the game's two steps, then (fix on) the notes.
void SetDisabledHook(uint8_t* ref, uint8_t disabled)
{
    const uint32_t before = Flags(ref);
    *reinterpret_cast<uint32_t*>(ref + kFlagsOff) = disabled ? (before | kDisabledFlag) : (before & ~kDisabledFlag);
    if (g_on.load(std::memory_order_relaxed)) {
        if (!disabled) {
            bool opposite = false;
            const uint8_t* const parent = Parent(ref, &opposite);
            if (parent && ParentSaysDisabled(parent, opposite)) {
                g_enableUnderDisabled.fetch_add(1, std::memory_order_relaxed);
                Note(ref, false);
                g_dirty.store(true, std::memory_order_relaxed);
            }
        } else if (!(before & kDisabledFlag) && InSet(ref) && HasChildren(ref)) {
            Note(ref, true);
            g_dirty.store(true, std::memory_order_relaxed);
        }
    }
    const auto mark = reinterpret_cast<MarkFn>((*reinterpret_cast<void* const* const*>(ref))[0x80 / sizeof(void*)]);
    mark(ref, 0x40000001);
}

Chain* FindChain(const uint8_t* marker, bool add)
{
    const uintptr_t p = reinterpret_cast<uintptr_t>(marker);
    for (uintptr_t i = Hash(p) & (kChains - 1), n = 0; n < kChains; ++n, i = (i + 1) & (kChains - 1)) {
        if (g_chains[i].marker == marker) return &g_chains[i];
        if (!g_chains[i].marker) {
            if (!add) return nullptr;
            g_chains[i].marker = marker;
            return &g_chains[i];
        }
    }
    return nullptr;  // full (more than 256 gate markers): walked every time
}

// The topmost chain member above (and including) ref that is enabled although its parent says disabled; null if none.
// remember (the HUD pass, ref = a gate marker): the members go into the set SetDisabled's notes look at, and the chain
// into the marker's cache entry.
uint8_t* BrokenMember(uint8_t* ref, bool remember)
{
    uint8_t* top = nullptr;
    uint8_t* m = ref;
    Chain* const c = remember ? FindChain(ref, true) : nullptr;
    Chain walk{};
    walk.marker = ref;
    for (int d = 0; d < kMaxDepth && m; ++d) {
        if (remember) AddToSet(m);
        bool opposite = false;
        uint8_t* const parent = Parent(m, &opposite);
        if (!parent) break;
        walk.member[walk.n] = m;
        walk.parent[walk.n] = parent;
        if (opposite) walk.opposite |= static_cast<uint8_t>(1u << walk.n);
        ++walk.n;
        if (!Disabled(m) && ParentSaysDisabled(parent, opposite)) top = m;
        m = parent;
    }
    if (remember && m) AddToSet(m);
    if (c) *c = walk;
    return top;
}

// The same answer from the marker's cache entry (flag reads only); a marker not cached yet is walked now.
uint8_t* BrokenMemberCached(uint8_t* marker)
{
    const Chain* const c = FindChain(marker, false);
    if (!c) return BrokenMember(marker, true);
    uint8_t* top = nullptr;
    for (int i = 0; i < c->n; ++i)
        if (!Disabled(c->member[i]) && ParentSaysDisabled(c->parent[i], (c->opposite >> i) & 1)) top = c->member[i];
    return top;
}

Budget* FindBudget(const uint8_t* ref) {
    for (auto& b : g_budget)
        if (b.ref == ref) return &b;
    return nullptr;
}
bool GivenUp(const uint8_t* ref)
{
    const Budget* const b = FindBudget(ref);
    return b && b->givenUp;
}
// Counts a correction of ref; false = the budget is spent (3 within 60 s): leave it to the game from now on.
bool Spend(const uint8_t* ref, uint64_t now)
{
    Budget* b = FindBudget(ref);
    if (!b) {
        b = &g_budget[0];
        for (auto& x : g_budget) {
            if (!x.ref) { b = &x; break; }
            if (!x.givenUp && (b->givenUp || x.first < b->first)) b = &x;  // replace the oldest (never a given-up one if avoidable)
        }
        *b = {ref, now, 0, false};
    }
    if (b->givenUp) return false;
    if (now - b->first > kBudgetMs) {
        b->first = now;
        b->count = 0;
    }
    if (b->count >= kBudget) {
        b->givenUp = true;
        return false;
    }
    ++b->count;
    return true;
}

bool Queue(uint8_t* member, uint8_t* marker)
{
    for (int i = 0; i < g_queued; ++i)
        if (g_queue[i].marker == marker) return true;
    if (g_queued >= kQueue) return false;
    g_queue[g_queued++] = {member, marker};
    return true;
}

// The HUD loop's disabled test (the stub passes the entry's reference and marker data): true = skip the marker.
bool MarkerSkip(uint8_t* ref, const uint8_t* data)
{
    const bool disabled = Disabled(ref);  // the game's own test
    if (!g_on.load(std::memory_order_relaxed) || !data) return disabled;
    if (*reinterpret_cast<const uint16_t*>(data + kMarkerTypeOff) != kGateMarkerType) return disabled;
    for (int i = 0; i < g_queued; ++i)
        if (g_queue[i].marker == ref) return true;
    uint8_t* top;
    if (g_full) {
        // A disabled marker's chain is checked too: its gate may stand enabled in the world under a disabled parent (marker
        // skipped as in stock; only the gate gets corrected).
        top = BrokenMember(ref, true);
    } else {
        if (disabled) return true;
        // An enabled gate marker is checked every frame from its cached chain (S3-2): a break that bypasses SetDisabled
        // must not let the marker be revealed or discovered before the next full pass.
        top = BrokenMemberCached(ref);
    }
    if (!top) return disabled;
    if (GivenUp(top)) return true;  // left to the game (budget spent): its marker stays held back, no more corrections
    if (!disabled) g_heldBack.fetch_add(1, std::memory_order_relaxed);
    Queue(top, ref);
    return true;
}

bool OnOt()
{
    if (g_testOt) return g_testOt == 1;
    if (t_ot >= 0) return t_ot == 1;
    using DescFn = HRESULT(WINAPI*)(HANDLE, PWSTR*);
    static const auto desc = reinterpret_cast<DescFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
    PWSTR name = nullptr;
    int ot = 0;
    if (desc && SUCCEEDED(desc(GetCurrentThread(), &name)) && name) {
        ot = wcscmp(name, L"OblivionThread") == 0 ? 1 : 0;
        LocalFree(name);
    }
    t_ot = ot;
    return ot == 1;
}

// "exe+0x1234 <- exe+0x5678 ..." for the newest note about ref (empty if none)
void Calls(const uint8_t* ref, char* out, size_t cap, uint64_t now)
{
    out[0] = 0;
    if (!ref) return;
    Event e{};
    bool found = false;
    AcquireSRWLockShared(&g_eventLock);
    for (int k = 1; k <= kEvents; ++k) {
        const Event& x = g_events[(g_eventNext - k + kEvents) % kEvents];
        if (x.ref == ref) {
            e = x;
            found = true;
            break;
        }
    }
    ReleaseSRWLockShared(&g_eventLock);
    if (!found) return;
    const GameModule& game = Game();
    size_t n = static_cast<size_t>(snprintf(out, cap, "%s %.1f s ago from ", e.disabled ? "disabled" : "enabled",
                                            static_cast<double>(now - e.tick) / 1000.0));
    for (int i = 0; i < e.frames && n + 24 < cap; ++i) {
        const auto* p = static_cast<const uint8_t*>(e.stack[i]);
        if (p >= game.base && p < game.base + game.sizeOfImage)
            n += static_cast<size_t>(snprintf(out + n, cap - n, "%sexe+0x%llX", i ? " <- " : "",
                                              static_cast<unsigned long long>(p - game.base)));
        else
            n += static_cast<size_t>(snprintf(out + n, cap - n, "%s%p", i ? " <- " : "", p));
    }
}

void Repair()
{
    const int n = g_queued;
    g_queued = 0;
    if (!n) return;
    if (!OnOt()) {
        if (g_offOt.fetch_add(1) == 0) Log("[gateparent] the HUD update ran off the OblivionThread: no correction made there");
        return;
    }
    const uint64_t now = g_now();
    for (int i = 0; i < n; ++i) {
        uint8_t* const marker = g_queue[i].marker;
        for (int round = 0; round < kMaxDepth; ++round) {
            uint8_t* const top = BrokenMember(marker, false);
            if (!top) break;
            bool opposite = false;
            uint8_t* const parent = Parent(top, &opposite);
            const uint8_t* root = parent;
            for (int d = 0; d < kMaxDepth && root; ++d) {
                bool o = false;
                const uint8_t* const up = Parent(root, &o);
                if (!up) break;
                root = up;
            }
            const uint32_t before = Flags(top);
            char mine[320], theirs[320];
            Calls(top, mine, sizeof mine, now);
            Calls(parent, theirs, sizeof theirs, now);
            if (!Spend(top, now)) {
                g_givenUp.fetch_add(1, std::memory_order_relaxed);
                Log("[gateparent] %08X (base %08X, chain root %08X, gate map marker %08X) was enabled again under its disabled enable "
                    "parent %08X after %d corrections within %llu s: left to the game for the rest of the session (not corrected "
                    "again; its gate map marker stays hidden). Its last state change: %s",
                    FormId(top), BaseId(top), FormId(root), FormId(marker), FormId(parent), kBudget,
                    static_cast<unsigned long long>(kBudgetMs / 1000), mine[0] ? mine : "none seen since start");
                break;
            }
            s.disable(top);
            const uint32_t after = Flags(top);
            g_corrected.fetch_add(1, std::memory_order_relaxed);
            if (g_lines.fetch_add(1, std::memory_order_relaxed) < kLines)
                Log("[gateparent] corrected: %08X (base %08X) was enabled under its disabled enable parent %08X%s (chain root %08X, "
                    "gate map marker %08X): disabled again with the game's own Disable (flags %08X -> %08X, marker now %s). "
                    "Its last state change: %s. Its parent's: %s",
                    FormId(top), BaseId(top), FormId(parent), opposite ? " (opposite)" : "", FormId(root), FormId(marker), before,
                    after, Disabled(marker) ? "disabled" : "STILL ENABLED",
                    mine[0] ? mine : "none seen since start (from the load, or written outside SetDisabled)",
                    theirs[0] ? theirs : "none seen since start");
            if (!Disabled(top)) break;  // Disable refused (should not happen): no endless loop
        }
    }
    g_dirty.store(true, std::memory_order_relaxed);  // check again on the next pass
}

void HudHook(void* hud)
{
    if (g_on.load(std::memory_order_relaxed)) {
        const uint64_t now = g_now();
        g_full = g_dirty.exchange(false, std::memory_order_relaxed) || now - g_lastFull >= kFullPassMs;
        if (g_full) {
            g_lastFull = now;
            g_passes.fetch_add(1, std::memory_order_relaxed);
        }
    } else {
        g_full = false;
        g_queued = 0;
    }
    s.hudOriginal(hud);
    g_full = false;
    if (g_on.load(std::memory_order_relaxed)) Repair();
}

bool Fail(const char* why)
{
    Log("[gateparent] %s: GateParentStateFix not installed", why);
    return false;
}

// The loop stub: saves the volatile registers the loop may hold, calls MarkerSkip(rcx = reference, rdx = marker data),
// restores them, reloads rcx and sets the flags as the game's test did (ZF clear = skip).
constexpr size_t kLoopStubAt = 16, kLoopCodeLen = 112;   // in the stub block; code bytes before the hook pointer
constexpr size_t kUnwindAt = 144, kTableAt = 160;         // the loop stub's unwind info and its RUNTIME_FUNCTION
// Its unwind info (rev-s113fix S4-1; a crash inside MarkerSkip must leave a stack that walks into the HUD update): a normal
// prolog, push rdx / r8 / r9 / r10 / r11 (1, 3, 5, 7, 9) and sub rsp,80h (16); the xmm saves are volatile registers (no
// codes). Codes in reverse order: {offset, op | info << 4}; UWOP_PUSH_NONVOL 0, UWOP_ALLOC_SMALL 2 ((0x80 - 8) / 8 = 15).
constexpr uint8_t kLoopUnwind[16] = {
    0x01, 16, 6, 0x00,               // version 1, no flags; prolog 16 bytes; 6 codes; no frame register
    16, 0x02 | (15 << 4),            // sub rsp,80h
    9, 0x00 | (11 << 4),             // push r11
    7, 0x00 | (10 << 4),             // push r10
    5, 0x00 | (9 << 4),              // push r9
    3, 0x00 | (8 << 4),              // push r8
    1, 0x00 | (2 << 4),              // push rdx
};
size_t BuildLoopStub(uint8_t* out, const void* hook)
{
    static const uint8_t pre[] = {
        0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53,  // push rdx, r8, r9, r10, r11
        0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00,              // sub rsp,80h
        0x0F, 0x11, 0x44, 0x24, 0x20, 0x0F, 0x11, 0x4C, 0x24, 0x30, 0x0F, 0x11, 0x54, 0x24, 0x40,  // movups xmm0-2
        0x0F, 0x11, 0x5C, 0x24, 0x50, 0x0F, 0x11, 0x64, 0x24, 0x60, 0x0F, 0x11, 0x6C, 0x24, 0x70,  // movups xmm3-5
        0x49, 0x8B, 0x4E, 0x08,                                // mov rcx,[r14+8]
        0x49, 0x8B, 0x16,                                      // mov rdx,[r14]
        0xFF, 0x15, 0x00, 0x00, 0x00, 0x00,                    // call [rip+disp] (patched)
        0x0F, 0x10, 0x44, 0x24, 0x20, 0x0F, 0x10, 0x4C, 0x24, 0x30, 0x0F, 0x10, 0x54, 0x24, 0x40,
        0x0F, 0x10, 0x5C, 0x24, 0x50, 0x0F, 0x10, 0x64, 0x24, 0x60, 0x0F, 0x10, 0x6C, 0x24, 0x70,
        0x48, 0x81, 0xC4, 0x80, 0x00, 0x00, 0x00,              // add rsp,80h
        0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A,  // pop r11, r10, r9, r8, rdx
        0x49, 0x8B, 0x4E, 0x08,                                // mov rcx,[r14+8]
        0xA8, 0x01,                                            // test al,1
        0xC3,                                                  // ret
    };
    static_assert(sizeof pre == kLoopCodeLen, "the loop stub's code length (unwind table)");
    memcpy(out, pre, sizeof pre);
    const size_t call = 9 + 7 + 30 + 4 + 3;  // the call's offset
    const int32_t disp = static_cast<int32_t>(sizeof pre - (call + 6));
    memcpy(out + call + 2, &disp, 4);
    memcpy(out + sizeof pre, &hook, sizeof hook);
    return sizeof pre + sizeof hook;
}

}  // namespace

bool GateParentStateDiscover(const GameModule& game, GateParentStateInfo* out)
{
    *out = {};
    const auto syncs = FindAll(game.text, ParsePattern(kSync));
    const auto setters = FindAll(game.text, ParsePattern(kSetDisabled));
    const auto loops = FindAll(game.text, ParsePattern(kLoop));
    out->syncMatches = syncs.size();
    out->setterMatches = setters.size();
    out->loopMatches = loops.size();
    if (syncs.size() != 1 || setters.size() != 1 || loops.size() != 1) return false;
    uint8_t* const sync = syncs[0];
    if (RipTarget(sync + kSyncSelf, 1, 5) != sync) return false;
    uint8_t* const getParent = RipTarget(sync + kSyncParent, 1, 5);
    uint8_t* const opposite = RipTarget(sync + kSyncOpposite, 1, 5);
    uint8_t* const disable = RipTarget(sync + kSyncDisable, 1, 5);
    uint8_t* const enable = RipTarget(sync + kSyncEnable, 1, 5);
    for (const uint8_t* p : {getParent, opposite, disable, enable})
        if (!game.text.Contains(p)) return false;
    if (!MatchesAt(getParent, ParsePattern(kGetParent)) || !MatchesAt(opposite, ParsePattern(kOpposite)) ||
        !MatchesAt(getParent - 0x20, ParsePattern(kChildren)) || !MatchesAt(disable, ParsePattern(kDisable)))
        return false;
    uint8_t* const getExtra = RipTarget(getParent + 6, 1, 5);
    if (RipTarget(opposite + 6, 1, 5) != getExtra || RipTarget(getParent - 0x20 + 6, 1, 5) != getExtra || !game.text.Contains(getExtra))
        return false;
    // the SetDisabled found is the one Enable() calls (first 0x80 bytes of Enable)
    bool called = false;
    for (const uint8_t* p = enable; p < enable + 0x80 && !called; ++p)
        if (p[0] == 0xE8 && RipTarget(p, 1, 5) == setters[0]) called = true;
    if (!called) return false;
    uint8_t* const loop = loops[0];
    uint8_t* const hud = PrimaryFunction(game, loop);
    if (!hud || !MatchesAt(hud, ParsePattern(kHudStart))) return false;
    void** slot = nullptr;
    size_t slots = 0;
    for (uint8_t* q = game.rdata.begin; q + 8 <= game.rdata.end; q += 8)
        if (*reinterpret_cast<uint8_t* const*>(q) == hud) {
            slot = reinterpret_cast<void**>(q);
            ++slots;
        }
    out->slotMatches = slots;
    if (slots != 1) return false;
    out->sync = sync;
    out->setDisabled = setters[0];
    out->getExtra = getExtra;
    out->disable = disable;
    out->enable = enable;
    out->loopTest = loop + kLoopTest;
    out->hud = hud;
    out->hudSlot = slot;
    return true;
}

bool InstallGateParentStateFix(bool beforeGameCode)
{
    if (s.installed) return true;
    if (!beforeGameCode) return Fail("only installed while the game starts");
    const GameModule& game = Game();
    GateParentStateInfo d{};
    if (!GateParentStateDiscover(game, &d)) {
        Log("[gateparent] the enable-parent sync, SetDisabled, the HUD's map-marker loop or its vtable slot not found as expected "
            "(%zu / %zu / %zu / %zu matches; changed by an update or by another mod)",
            d.syncMatches, d.setterMatches, d.loopMatches, d.slotMatches);
        return Fail("code not found");
    }
    // stubs: [0] jmp [rip] -> SetDisabledHook (16 bytes), [16] the loop stub, [144] its unwind info, [160] its RUNTIME_FUNCTION
    uint8_t* const stubs = AllocNearGame(256);
    if (!stubs) return Fail("no memory near the game's code");
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    void* const setHook = reinterpret_cast<void*>(&SetDisabledHook);
    memcpy(stubs, jmp, sizeof jmp);
    memcpy(stubs + 6, &setHook, sizeof setHook);
    const size_t loopLen = BuildLoopStub(stubs + kLoopStubAt, reinterpret_cast<void*>(&MarkerSkip));
    static_assert(kLoopStubAt + kLoopCodeLen + 8 <= kUnwindAt && kUnwindAt + sizeof kLoopUnwind <= kTableAt &&
                  kTableAt + sizeof(RUNTIME_FUNCTION) <= 256, "stub block layout");
    memcpy(stubs + kUnwindAt, kLoopUnwind, sizeof kLoopUnwind);
    auto* const table = reinterpret_cast<RUNTIME_FUNCTION*>(stubs + kTableAt);
    table->BeginAddress = static_cast<DWORD>(kLoopStubAt);
    table->EndAddress = static_cast<DWORD>(kLoopStubAt + kLoopCodeLen);
    table->UnwindData = static_cast<DWORD>(kUnwindAt);
    DWORD old;
    if (!VirtualProtect(stubs, 256, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stubs);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stubs, kLoopStubAt + loopLen);
    const int64_t relSet = stubs - (d.setDisabled + 5), relLoop = stubs + kLoopStubAt - (d.loopTest + 5);
    if (relSet != static_cast<int32_t>(relSet) || relLoop != static_cast<int32_t>(relLoop)) {
        FreeOwnCode(stubs);
        return Fail("stub out of reach");
    }
    // crash stacks walk through the loop stub into the HUD update (registered before the loop can reach it)
    const bool unwind = RtlAddFunctionTable(table, 1, reinterpret_cast<DWORD64>(stubs)) != FALSE;
    auto undo = [&](const char* why) {
        if (unwind) RtlDeleteFunctionTable(table);
        FreeOwnCode(stubs);
        return Fail(why);
    };
    s.getExtra = reinterpret_cast<GetExtraFn>(d.getExtra);
    s.disable = reinterpret_cast<RefFn>(d.disable);
    s.hudOriginal = reinterpret_cast<HudFn>(d.hud);
    uint8_t setPatch[5]{0xE9};
    const int32_t s32 = static_cast<int32_t>(relSet);
    memcpy(setPatch + 1, &s32, 4);
    uint8_t loopPatch[kLoopTestLen]{0xE8, 0, 0, 0, 0, 0x0F, 0x1F, 0x80, 0, 0, 0, 0};  // call stub; 7-byte nop
    const int32_t l32 = static_cast<int32_t>(relLoop);
    memcpy(loopPatch + 1, &l32, 4);
    uint8_t setOrig[5], loopOrig[kLoopTestLen];
    memcpy(setOrig, d.setDisabled, sizeof setOrig);
    memcpy(loopOrig, d.loopTest, sizeof loopOrig);
    if (!WriteCode(d.setDisabled, setPatch)) return undo("could not write SetDisabled's entry");
    if (!WriteCode(d.loopTest, loopPatch)) {
        WriteCode(d.setDisabled, setOrig);
        return undo("could not write the HUD loop's test");
    }
    if (!WritePointer(d.hudSlot, reinterpret_cast<void*>(&HudHook))) {
        WriteCode(d.loopTest, loopOrig);
        WriteCode(d.setDisabled, setOrig);
        return undo("could not write the HUD update's vtable slot");
    }
    s.setDisabled = d.setDisabled;
    s.sync = d.sync;
    s.loopTest = d.loopTest;
    s.hud = d.hud;
    s.hudSlot = d.hudSlot;
    s.stubs = stubs;
    s.unwind = unwind;
    s.installed = true;
    Log("[gateparent] SetDisabled exe+0x%llX, enable-parent sync exe+0x%llX (Disable exe+0x%llX, GetExtraData exe+0x%llX), HUD "
        "update exe+0x%llX (slot exe+0x%llX, map-marker test exe+0x%llX): fix installed (loop stub unwind info %s)",
        static_cast<unsigned long long>(d.setDisabled - game.base), static_cast<unsigned long long>(d.sync - game.base),
        static_cast<unsigned long long>(d.disable - game.base), static_cast<unsigned long long>(d.getExtra - game.base),
        static_cast<unsigned long long>(d.hud - game.base),
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(d.hudSlot) - game.base),
        static_cast<unsigned long long>(d.loopTest - game.base), unwind ? "registered" : "NOT registered: crash stacks stop there");
    return true;
}

void SetGateParentStateFix(bool on)
{
    if (!s.installed) return;
    if (on) g_dirty = true;
    if (g_on.exchange(on) != on)
        Log("[gateparent] %s", on ? "Oblivion gates and their map markers follow their enable parents (a gate the quest has not "
                                    "opened is disabled again)"
                                  : "the game's own handling of gate enable states");
}

void LogGateParentStateStats()
{
    if (!s.installed) return;
    const uint64_t c = g_corrected.load(), h = g_heldBack.load(), g = g_givenUp.load();
    if (c == g_loggedCorrected && h == g_loggedHeld && g == g_loggedGivenUp) return;
    g_loggedCorrected = c;
    g_loggedHeld = h;
    g_loggedGivenUp = g;
    Log("[gateparent] gate chain members disabled again: %llu; gate map markers held back: %llu; enabling calls under a disabled "
        "parent seen (any reference, scripts included): %llu; references left to the game after repeated re-enabling: %llu",
        static_cast<unsigned long long>(c), static_cast<unsigned long long>(h),
        static_cast<unsigned long long>(g_enableUnderDisabled.load()), static_cast<unsigned long long>(g));
}

uint64_t GateParentStateGivenUp() { return g_givenUp.load(); }

bool GateParentStateState(GateParentStateInfo* out, uint64_t* corrected, uint64_t* heldBack)
{
    if (!s.installed) return false;
    if (out) {
        *out = {};
        out->setDisabled = s.setDisabled;
        out->sync = s.sync;
        out->getExtra = reinterpret_cast<uint8_t*>(s.getExtra);
        out->disable = reinterpret_cast<uint8_t*>(s.disable);
        out->loopTest = s.loopTest;
        out->hud = s.hud;
        out->hudSlot = s.hudSlot;
        out->stubs = s.stubs;
        out->unwind = s.unwind;
    }
    if (corrected) *corrected = g_corrected.load();
    if (heldBack) *heldBack = g_heldBack.load();
    return true;
}

void GateParentStateTestSetup(void* getExtra, void* disable, void* hudOriginal, uint64_t (*clock)(), int onOt)
{
    static GateParentStateInfo real{};
    static bool saved = false;
    if (getExtra || disable || hudOriginal) {
        if (!saved) {
            real.getExtra = reinterpret_cast<uint8_t*>(s.getExtra);
            real.disable = reinterpret_cast<uint8_t*>(s.disable);
            real.hud = reinterpret_cast<uint8_t*>(s.hudOriginal);
            saved = true;
        }
        if (getExtra) s.getExtra = reinterpret_cast<GetExtraFn>(getExtra);
        if (disable) s.disable = reinterpret_cast<RefFn>(disable);
        if (hudOriginal) s.hudOriginal = reinterpret_cast<HudFn>(hudOriginal);
    } else if (saved) {
        s.getExtra = reinterpret_cast<GetExtraFn>(real.getExtra);
        s.disable = reinterpret_cast<RefFn>(real.disable);
        s.hudOriginal = reinterpret_cast<HudFn>(real.hud);
        saved = false;
    }
    g_now = clock ? clock : &GetTickCount64;
    g_testOt = onOt;
    g_corrected = 0;
    g_heldBack = 0;
    g_enableUnderDisabled = 0;
    g_offOt = 0;
    g_givenUp = 0;
    g_lines = 0;
    g_queued = 0;
    memset(g_chains, 0, sizeof g_chains);
    memset(g_budget, 0, sizeof g_budget);
    g_lastFull = 0;
    g_dirty = true;
    for (auto& v : g_set) v.store(0);
    AcquireSRWLockExclusive(&g_eventLock);
    memset(g_events, 0, sizeof g_events);
    g_eventNext = 0;
    ReleaseSRWLockExclusive(&g_eventLock);
}

void GateParentStateTestSetDisabled(void* ref, uint8_t disabled) { SetDisabledHook(static_cast<uint8_t*>(ref), disabled); }
bool GateParentStateTestMarker(void* ref, const void* data) { return MarkerSkip(static_cast<uint8_t*>(ref), static_cast<const uint8_t*>(data)); }
void GateParentStateTestHud(void* hud) { HudHook(hud); }
size_t GateParentStateTestLoopStub(uint8_t* out, const void* hook) { return BuildLoopStub(out, hook); }

}  // namespace opf
