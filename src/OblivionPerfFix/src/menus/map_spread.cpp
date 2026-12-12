// MapPopupSpread (worker mapspread, 2026-11-02, findings "mapspread"; public since 1.3.0, port130k; review rev130f).
// [Fixes] MapPopupSpread = 0: not installed (start-up); 5 (default) = drop (1) + reuse (4); then live 0, 1, 4, 5. Installed at
// start-up (version.dll route: the native tables are patched before the classes register them) when every site below is found
// by pattern and the map widget's layout reads match; a mismatch leaves it off with a log line. Needs NpcCreationPacing's
// frame hooks (its pairing run is the window the kept work lives in).
//
// What the map open costs (findings "mapspread"): the map widget's Blueprint function "Update Icons" = ClearAllMapIcons;
// UpdateOrCreateMapIcons(list); UpdateIconsSizeSmoothly. Altar runs it 3-5 times in the open frame (lists of 115 / 363 /
// 363 / 363 entries, from the OT->GT pairing run in OnWorldPreActorTick) and once more in the next frame. Every run starts
// by clearing the icons the previous run created (~0.3 ms per icon: a WBP_Modern_MapIcon_C widget tree each), so in the
// open frame all but the last run's icons are created only to be removed again, before anything draws or reads them.
//
// Bit 1 (drop): inside the frame's pairing run (NpcCreationPacing's FrameRun), UpdateOrCreateMapIcons keeps a copy of its list
// (Blueprint passes its own array by reference; each entry copied with the game's FMapIconData copy constructor into zeroed
// memory) instead of creating the icons; UpdateIconsSizeSmoothly right after it (the map holds no other icon) is recorded. If
// ClearAllMapIcons comes next for that widget, the kept list is destroyed as the exec thunk would have (nothing was created,
// nothing to remove). Anything else that could see the icons first runs the kept work in stock order ("flush"): the natives
// of the map widget, icon filter and icon widget classes that can touch the icons (their native tables are patched before
// registration; see kMapNatives for the 37 map widget natives left as the game has them), the map
// widget's own natives called from C++ (hover finder, zoom iterators, player position / marker, single icon, icon position),
// any ProcessEvent on a map widget other than "Update Icons", a new list for the same widget, and the end of the pairing run
// (so the last list's icons exist before the world ticks on and long before anything is drawn). Safety flushes at the
// post-actor tick and the next frame start count as "late" (0 expected). Lists cleared before anything sees them are never
// built: the result is what stock shows.
// Bit 4 (reuse): when a map widget's icons were built by the previous list and only quiet events ran since, its
// ClearAllMapIcons is held; if the next list equals the icons' entries (all values but the per-list IconAddress string and the
// FText instance) and was built for the same kind of map (UpdateOrCreateMapIcons' !IsWorldMap flag, rev130f M-S1), the icons
// stay and take the new entries in place (icon map key, each icon's Properties, the Blueprint's PlayerIcon for type 14), else
// the held clear runs as stock. Within one map open only: the map widget is destroyed at every close (its Destruct is not a
// quiet event), so every open starts fresh, as stock (user: menus start fresh).
//
// EQUIVALENT: the icons shown are made from the same final list as stock; dropped lists' icons never existed for anything to
// see; reused icons hold the same values (only the IconAddress string instance differs). Measured (findings "mapspread",
// play1107e): map open frame -100..-300 ms of game thread; play: 6 reuses / 689 icons, 0 late, 0 Properties mismatches.
//
// Found by pattern (build 19115871 addresses in comments): the three classes' native tables by an entry's name string (the one
// {name, exec thunk} array, not the {name, construct} link info), the map's functions through their exec thunks (each call
// checked at its place in the thunk, each target's entry bytes checked), the hover finder by its own signature, ProcessEvent's
// vtable slot from a dynamic-delegate call and its function by its prologue, FName's constructor by its prologue.
// Fixed while porting (port130k): the lab key patched the icon filter's and icon widget's link-info arrays (their construct
// functions) instead of their native tables, so those natives never flushed, and missed the map table's 65th entry; and the
// ProcessEvent slot is now checked to hold ProcessEvent before it is written (M-S2).
#include "common.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <intrin.h>

namespace opf {
namespace {

std::atomic<int> g_mode{0};
int g_runMode = 0;  // the mode latched at the start of the frame's pairing run (game thread)
bool g_testGt = false;
bool IsGt() { return g_testGt || NpcPacingOnGameThread(); }

uint64_t NowUs()
{
    static const LARGE_INTEGER f = [] {
        LARGE_INTEGER x;
        QueryPerformanceFrequency(&x);
        return x;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<uint64_t>(c.QuadPart / f.QuadPart * 1000000 + c.QuadPart % f.QuadPart * 1000000 / f.QuadPart);
}

// 1 drop, 4 reuse, 16 once (maponce: the reuse also holds over the frames between the map's two builds of one open; see
// OnceQuiet); lab: 8 = event log
int Clean(int mode) { return mode < 0 ? 0 : (mode & 21); }
uint64_t g_frame = 0;  // NpcCreationPacing's frame number (MapPopupSpreadFrameEnd), game thread
#define MS_EV(...) ((void)0)

// ---- the map widget (layout pinned by the checks in Discover) ----
// Icon TMap<FMapIconData (0x50), UWidget*> at +0x590: TSparseArray data +0x590 (element 0x60, widget at +0x50), Num +0x598,
// allocation bits inline +0x5A0 / heap +0x5B0, NumBits +0x5B8, NumFreeIndices +0x5C4 (UE 5.3 TSet layout). MapIconFilter
// +0x4D8 (its "all" mask +0x598), the hovered icon +0x608; zoom +0x580, its range +0x630 / +0x634 (UpdateIconsSizeSmoothly's
// inputs). UObject: class +0x10, name +0x18.
constexpr uint32_t kOffMap = 0x590, kOffFilter = 0x4D8, kOffHover = 0x608, kFilterMask = 0x598;
// The filter's other field ClearAllMapIcons resets next to the mask (+0x5F0; both stores pinned by kClearFilter; rev130n MS-S1)
// is its count of displayed icons, not a flag: the clear zeroes it and recounts at once (exe+0x493C890 walks the filter's
// registered widgets, +1 per displayed one), each new icon's registration adds 1 (exe+0x4925640), and its only reader is
// IsFilterHasAtLeastOneDisplayedIcon (cmp [+0x5F0], 0). A reused list leaves the count of the previous equal build (the
// filter showing all, as guarded); stock's clear + rebuild recounts the same registrations: the same answer to its only
// reader. So it is not a reuse guard (requiring 0 blocked every reuse: "guards 7" in rel130p's first live check, as the
// count is never 0 with icons shown). Used by the self-test only.
constexpr uint32_t kFilterShown = 0x5F0;
constexpr uint32_t kOffZoom = 0x580, kOffZoomMin = 0x630, kOffZoomMax = 0x634;
constexpr uint32_t kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
int IconCount(const uint8_t* self)
{
    __try {
        return *reinterpret_cast<const int*>(self + kOffMap + 8) - *reinterpret_cast<const int*>(self + kOffMap + 0x34);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool SparseAllocated(const uint8_t* set, uint32_t bitsInline, uint32_t bitsPtr, int idx)
{
    const uint32_t* bits = *reinterpret_cast<const uint32_t* const*>(set + bitsPtr);
    if (!bits) bits = reinterpret_cast<const uint32_t*>(set + bitsInline);
    return (bits[idx >> 5] >> (idx & 31)) & 1;
}

// ---- game functions ----
struct TArr {
    uint8_t* data;
    int num, max;
};
struct NameId {  // FName: comparison index, number
    uint32_t index, number;
};
using LoopFn = void (*)(uint8_t* self, TArr* arr, uint8_t flag);
using SizeFn = void (*)(uint8_t* self);
using FreeFn = void (*)(void* p);
using PeFn = void (*)(void* self, void* fn, void* params);
using CopyFn = void* (*)(void* dst, const void* src);
using ClearFn = void (*)(uint8_t* self);
using RehashFn = void (*)(void* set);
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
LoopFn g_origLoop = nullptr;   // UpdateOrCreateMapIcons exe+0x493F910 (trampoline)
SizeFn g_origSize = nullptr;   // UpdateIconsSizeSmoothly exe+0x493E820 (trampoline)
ClearFn g_origClear = nullptr; // ClearAllMapIcons exe+0x49136A0 (trampoline)
FreeFn g_free = nullptr;       // FMemory::Free exe+0xE26500
CopyFn g_copyEntry = nullptr;  // FMapIconData copy constructor exe+0x490C1B0
RehashFn g_rehash = nullptr;   // the icon TSet's rehash exe+0x4929730 (what Add does when it grows)
FNameFn g_fname = nullptr;     // FName::FName(const TCHAR*, EFindName) exe+0xF3B8B0
uint8_t* g_processEvent = nullptr;  // UObject::ProcessEvent
uint32_t g_peSlotOff = 0;           // its vtable slot (0x268)
uint8_t* g_thunkReturn = nullptr;   // exe+0x46A79B7: the exec thunk's return address after its call of the loop
bool g_testAnyCaller = false;       // self-test: the loop's caller is not the exec thunk

// Our copy of a list: zeroed memory (ours), each entry built by the game's copy constructor.
TArr CopyList(const TArr& src)
{
    TArr a{};
    if (src.num <= 0) return a;
    a.data = static_cast<uint8_t*>(calloc(static_cast<size_t>(src.num), 0x50));
    if (!a.data) return a;
    for (int i = 0; i < src.num; ++i) g_copyEntry(a.data + static_cast<size_t>(i) * 0x50, src.data + static_cast<size_t>(i) * 0x50);
    a.num = a.max = src.num;
    return a;
}
// One entry's clean-up as the exec thunk does it for its own list copy (exe+0x46A79B7..0x46A7A2D): the FString's allocation
// (+0x40, FMemory) and the FText's shared reference (controller +0x20: shared count +8, weak count +0xC, DestroyObject
// vtable[0], DeleteThis vtable[1]).
void DestroyEntry(uint8_t* e)
{
    if (void* s = *reinterpret_cast<void**>(e + 0x40)) g_free(s);
    uint8_t* const ctrl = *reinterpret_cast<uint8_t**>(e + 0x20);
    if (ctrl && _InterlockedExchangeAdd(reinterpret_cast<volatile long*>(ctrl + 8), -1) == 1) {
        void** const vt = *reinterpret_cast<void***>(ctrl);
        reinterpret_cast<void (*)(void*)>(vt[0])(ctrl);
        if (_InterlockedExchangeAdd(reinterpret_cast<volatile long*>(ctrl + 0xC), -1) == 1)
            reinterpret_cast<void (*)(void*, uint32_t)>(vt[1])(ctrl, 1);
    }
}
void DestroyList(TArr& a)
{
    for (int i = 0; i < a.num; ++i) DestroyEntry(a.data + static_cast<size_t>(i) * 0x50);
    free(a.data);
    a = TArr{};
}

// ---- kept work ----
struct Pending {
    uint8_t* self;
    TArr list;
    uint8_t flag;
    bool size;        // UpdateIconsSizeSmoothly came right after the list
    float zoom[3];    // its inputs then (+0x580, +0x630, +0x634)
};
constexpr int kMaxPending = 4;
Pending g_pend[kMaxPending];
int g_numPend = 0;
int g_inFlush = 0;
bool g_window = false;  // inside the frame's pairing run
struct Stats {
    uint64_t kept, dropped, droppedEntries, flushed, flushedEntries, late, sizeKept, sizeZoomRestored, notKept;
    uint64_t flushUs;
} g_st{};

int FindPend(const uint8_t* self)
{
    for (int i = 0; i < g_numPend; ++i)
        if (g_pend[i].self == self) return i;
    return -1;
}
Pending TakePend(int i)
{
    const Pending p = g_pend[i];
    for (int k = i; k + 1 < g_numPend; ++k) g_pend[k] = g_pend[k + 1];
    --g_numPend;
    return p;
}

void MarkBuilt(uint8_t* self, uint8_t flag);  // reuse (bit 4): this widget's icons were just built by a list (with this flag)
// Run kept work i in stock order: the list, then the recorded size pass with the inputs it had then.
void Flush(int i)
{
    Pending p = TakePend(i);
    ++g_inFlush;
    const uint64_t t0 = NowUs();
    g_origLoop(p.self, &p.list, p.flag);
    if (p.size) {
        float* const z[3] = {reinterpret_cast<float*>(p.self + kOffZoom), reinterpret_cast<float*>(p.self + kOffZoomMin),
                             reinterpret_cast<float*>(p.self + kOffZoomMax)};
        float now[3];
        bool changed = false;
        for (int k = 0; k < 3; ++k) {
            now[k] = *z[k];
            changed |= memcmp(&now[k], &p.zoom[k], 4) != 0;
        }
        if (changed) {
            ++g_st.sizeZoomRestored;
            for (int k = 0; k < 3; ++k) *z[k] = p.zoom[k];
        }
        g_origSize(p.self);
        if (changed)
            for (int k = 0; k < 3; ++k) *z[k] = now[k];
    }
    g_st.flushUs += NowUs() - t0;
    ++g_st.flushed;
    g_st.flushedEntries += static_cast<uint64_t>(p.list.num);
    MarkBuilt(p.self, p.flag);
    DestroyList(p.list);
    --g_inFlush;
}
void FlushAll()
{
    while (g_numPend) Flush(0);
}

// ---- reuse (bit 4) state ----
struct WState {
    uint8_t* self;
    bool clean;         // built by a list, nothing but quiet events since
    bool clearPending;  // a ClearAllMapIcons held
    uint8_t flag;       // the UpdateOrCreateMapIcons flag (!IsWorldMap) the icons were built with (M-S1)
};
WState g_ws[8] = {};
int g_numWs = 0;
WState* Ws(uint8_t* self, bool create)
{
    for (int i = 0; i < g_numWs; ++i)
        if (g_ws[i].self == self) return &g_ws[i];
    if (!create) return nullptr;
    if (g_numWs == 8) {  // forget the oldest (widgets of closed menus)
        for (int i = 1; i < 8; ++i) g_ws[i - 1] = g_ws[i];
        --g_numWs;
    }
    g_ws[g_numWs] = WState{self, false, false, 0};
    return &g_ws[g_numWs++];
}
struct ReuseStats {
    uint64_t held, reused, reusedEntries, heldRun, fbCount, fbHole, fbEntry, fbDiscover, fbGuard, fbFlag, propMismatch, onceQuiet, onceHoverNull;
} g_rs{};
void RunClear(uint8_t* self)
{
    ++g_inFlush;
    g_origClear(self);
    --g_inFlush;
}
void RunHeldClears()
{
    for (int i = 0; i < g_numWs; ++i)
        if (g_ws[i].clearPending) {
            g_ws[i].clearPending = false;
            g_ws[i].clean = false;
            ++g_rs.heldRun;
            RunClear(g_ws[i].self);
        }
}
// Something other than a quiet event touches the map: held clears run, no icon set counts as untouched any more.
void Disturb()
{
    RunHeldClears();
    for (int i = 0; i < g_numWs; ++i) g_ws[i].clean = false;
}
// maponce (bit 16): something touched this one map widget (its own native or event): its held clear runs, its icons no longer
// count as untouched; the other map widget of the page (world / local map) keeps its state.
void DisturbOne(uint8_t* self)
{
    WState* const w = Ws(self, false);
    if (!w) return;  // never built a list: nothing held, nothing clean
    if (w->clearPending) {
        w->clearPending = false;
        ++g_rs.heldRun;
        RunClear(self);
    }
    w->clean = false;
}
int g_mapIdEnd = 0;  // notification ids of the map widget's own natives: the readers (2..10) and the table entries 100..g_mapIdEnd-1
bool MapWidgetId(int id) { return (id >= 2 && id <= 10) || (id >= 100 && id < g_mapIdEnd); }
void MarkBuilt(uint8_t* self, uint8_t flag)
{
    WState* const w = Ws(self, true);
    w->clean = true;
    w->flag = flag;
}
int EffMode() { return g_window ? g_runMode : g_mode.load(std::memory_order_relaxed); }
bool ClearHeld()
{
    for (int i = 0; i < g_numWs; ++i)
        if (g_ws[i].clearPending) return true;
    return false;
}
// maponce (bit 16): the map widget's C++ readers that leave every icon as it is (the notification ids of kEntries / callIds).
// Without bit 16 every reader counts as a change (the icons are rebuilt at the next clear, as before). With it these keep the
// icons "clean" (built by the last list, nothing else changed them), so the clear + equal list the map's data command sends
// two frames after the open reuses them (findings "maponce"). Audited in the exe (build 19115871), none writes a map widget, icon
// or filter field (only its stack, its return value and the engine's own viewport-size memo): the hover finder (exe+0x491CE60: returns the hovered icon +0x608 while it is still under the
// cursor, else the icon of the set under the cursor; the callers' hover / unhover events are ProcessEvents of the map widget and
// disturb it), GetPlayerPosition (exe+0x491D920: walks the icon set for the type-14 entry and converts its position) and
// IsIconInLeftHalfOfView (exe+0x4921520: the view's geometry, zoom and DPI against a position). With bit 16 a map widget's own
// natives and events also disturb only that widget (the page holds a world map and a local map widget; the map's virtual
// cursor hovers one of them right after the open): DisturbOne.
constexpr int kOnceQuietDefault = (1 << 2) | (1 << 6) | (1 << 10);
bool OnceQuietId(int id)
{
    int mask = kOnceQuietDefault;
    return id >= 0 && id < 31 && ((mask >> id) & 1);
}
bool Outstanding()
{
    if (g_numPend) return true;
    for (int i = 0; i < g_numWs; ++i)
        if (g_ws[i].clearPending) return true;
    return false;
}
void DrainAll()
{
    RunHeldClears();
    FlushAll();
}

// ---- hooks ----
// Before-call notification from the stubs (the function's registers restored afterwards): the readers flush.
int g_idClearThunk = -1, g_idIconsThunk = -1, g_idSizeThunk = -1;  // table ids of the three natives the hooks decide on
void PreCall(uint8_t* self, int id, uint8_t* a2)
{
    (void)self;
    (void)a2;
    if (!IsGt()) return;
    const int mode = EffMode();
    if (!mode) {
        if (!g_inFlush && Outstanding()) DrainAll();
        return;
    }
    if (g_inFlush) return;  // inside a list, clear or size pass we run
    if (id == g_idClearThunk || id == g_idIconsThunk || id == g_idSizeThunk) return;  // the hooks below decide
    if ((mode & 16) && MapWidgetId(id)) {  // maponce: a native of one map widget, called on it (rcx = that widget)
        // Kept lists are built first (the native sees the built icons, as stock), and only then is the call recorded: Flush's
        // MarkBuilt marks a widget clean, which would forget a call on a widget whose own list was pending (review maponcerev S2-1)
        if (g_numPend) FlushAll();
        const WState* const w = Ws(self, false);
        if (OnceQuietId(id) && !(w && w->clearPending)) {  // a reader that leaves the icons as they are
            ++g_rs.onceQuiet;
            MS_EV("pre %d %s once-quiet self %p hover %p", id, IdName(id), self, *reinterpret_cast<void* const*>(self + kOffHover));
        } else {
            MS_EV("pre %d %s disturbs self %p", id, IdName(id), self);
            DisturbOne(self);
        }
        return;
    }
    MS_EV("pre %d %s DISTURB pend %d", id, IdName(id), g_numPend);
    if (g_numPend) FlushAll();  // built first, then recorded (S2-1, as above)
    Disturb();
}

// ProcessEvent of the map widget class (its vtable slot): any event but "Update Icons" flushes first; the quiet events (their
// Blueprint code does not touch the icons: findings "mapspread" round 2) keep the icons clean for reuse.
constexpr const wchar_t* kUpdateIcons = L"Update Icons";
constexpr const wchar_t* kQuiet[] = {L"GetWidgetLayer",       L"IsNavigable",          L"BP_OnActivated",     L"OnFocus",
                                     L"OnUnfocus",            L"BP_OnDeactivated",     L"OnMapPositionChanged",
                                     L"OnMapInputMethodChanged", L"BP_GetDesiredFocusTarget", L"OnAddedToFocusPath",
                                     L"OnFocusReceived"};
constexpr int kNumQuiet = sizeof kQuiet / sizeof kQuiet[0];
// maponce (bit 16): the cursor hover events of the map widget class itself. Their Blueprint body (Kismet dump
// of MapWidget_C, ubergraph 5473 / 5572) casts the one parameter to WBP_Modern_MapIcon_C and stops when the
// cast fails, so a call with a null icon does nothing; only then are they quiet (a real icon runs OnIconHovered: disturbs).
// Checked by name, owning class WBP_Modern_MapWidget_C (not a subclass override) and signature (1 parameter, 8 bytes).
constexpr const wchar_t* kHoverEv[] = {L"OnCursorHoverIcon", L"OnCursorUnhoverIcon"};
constexpr const wchar_t* kMapWidgetClass = L"WBP_Modern_MapWidget_C";
constexpr size_t kFnNumParms = 0xB4, kFnParmsSize = 0xB6;  // UFunction (UE 5.3), as guards/persuasion_subtitle.cpp
constexpr const wchar_t* kUbergraph = L"ExecuteUbergraph_WBP_Modern_MapWidget";
constexpr const wchar_t* kMapIconClass = L"WBP_Modern_MapIcon_C";
constexpr size_t kStructScript = 0x60;  // UStruct Script TArray<uint8> (data, num), as in our Blueprint dump helper
NameId g_nameUpdate{}, g_nameQuiet[kNumQuiet]{}, g_nameHover[2]{}, g_nameMapClass{}, g_nameUbergraph{}, g_nameIconClass{};
bool g_hoverShapeLogged = false;
bool g_namesResolved = false;
void** g_peSlot = nullptr;
PeFn g_origPe = nullptr;
const void* g_peFns[64] = {};
uint8_t g_peKind[64] = {};  // 1 "Update Icons", 2 quiet, 3 hover event (quiet with a null icon, bit 16), 4 hover event with a
                            // Blueprint that is not the audited one (an ordinary event), 0 other
int g_numPe = 0;
bool SameName(const NameId& a, const NameId& b) { return a.index && a.index == b.index && a.number == b.number; }
// A UFunction's kind by its FName (UObject +0x18) against the names resolved with FNAME_Find (never added to the pool).
// review maponcerev S2-2: the Blueprint shape the null-icon rule rests on (Kismet, UE 5.3 opcodes; pointers 8 bytes, as in
// memory). The event: LetValueOnPersistentFrame(param), LocalFinalFunction ExecuteUbergraph(IntConst N), Return, EndOfScript
// (36 bytes). The ubergraph of the same class: PushExecutionFlow + ComputedJump at its start (the flow stack is never empty,
// so PopExecutionFlowIfNot returns), and at N: Let = DynamicCast<WBP_Modern_MapIcon_C>(the event's persistent parameter),
// Let bool = Cast, PopExecutionFlowIfNot(that bool: the Let's LocalVariable destination; seen in the game, a4), LocalVirtualFunction (OnIconHovered / OnIconUnhovered), PopExecutionFlow.
int g_shapeStep = 0;  // the first HoverShapeOk check that failed (in the log line)
const uint8_t *g_shapeS = nullptr, *g_shapeU = nullptr;
bool Fail(int step)
{
    g_shapeStep = step;
    return false;
}
bool HoverShapeOk(const void* fn)
{
    g_shapeStep = 0;
    g_shapeS = g_shapeU = nullptr;
    __try {
        const uint8_t* const f = static_cast<const uint8_t*>(fn);
        const uint8_t* s = nullptr;
        int ns = 0;
        memcpy(&s, f + kStructScript, 8);
        memcpy(&ns, f + kStructScript + 8, 4);
        g_shapeS = s;
        if (!s || ns != 36) return Fail(1);
        if (s[0] != 0x64 || s[9] != 0x00 || s[18] != 0x46 || s[27] != 0x1D || s[32] != 0x16 || s[33] != 0x04 || s[34] != 0x0B ||
            s[35] != 0x53)
            return Fail(2);
        const uint8_t* ub = nullptr;
        const void* param = nullptr;
        int n = 0;
        memcpy(&ub, s + 19, 8);
        memcpy(&param, s + 1, 8);
        memcpy(&n, s + 28, 4);
        if (!ub || !param) return Fail(3);
        NameId un{};
        const void *uo = nullptr, *fo = nullptr;
        memcpy(&un, ub + kObjName, sizeof un);
        memcpy(&uo, ub + kObjOuter, 8);
        memcpy(&fo, f + kObjOuter, 8);
        if (!SameName(un, g_nameUbergraph)) return Fail(4);
        if (uo != fo) return Fail(9);
        const uint8_t* u = nullptr;
        int nu = 0;
        memcpy(&u, ub + kStructScript, 8);
        memcpy(&nu, ub + kStructScript + 8, 4);
        if (!u || n < 6 || nu < n + 99 || u[0] != 0x4C || u[5] != 0x4E) return Fail(5);
        const uint8_t* const c = u + n;
        g_shapeU = c;
        if (c[0] != 0x0F || c[9] != 0x00 || c[18] != 0x2E || c[27] != 0x00 || c[36] != 0x0F || c[45] != 0x00 || c[65] != 0x4F ||
            c[66] != 0x00 || c[75] != 0x45 || c[98] != 0x4D)
            return Fail(6);
        const uint8_t* cls = nullptr;
        const void *castSrc = nullptr, *boolLet = nullptr, *boolPop = nullptr;
        memcpy(&cls, c + 19, 8);
        memcpy(&castSrc, c + 28, 8);
        memcpy(&boolLet, c + 46, 8);  // the Let's destination (its own property operand at +37 is null in this cooked build)
        memcpy(&boolPop, c + 67, 8);
        if (!cls) return Fail(7);
        if (castSrc != param) return Fail(10);
        if (!boolLet || boolLet != boolPop) return Fail(11);
        // the bool's value: EX_PrimitiveCast CST_ObjectToBool of the cast's destination variable, then the call's parameter end
        const void *castDst = nullptr, *castRead = nullptr;
        memcpy(&castDst, c + 10, 8);
        memcpy(&castRead, c + 57, 8);
        if (c[54] != 0x38 || c[55] != 0x01 || c[56] != 0x00 || !castDst || castRead != castDst || c[97] != 0x16) return Fail(13);
        NameId cn{};
        memcpy(&cn, cls + kObjName, sizeof cn);
        if (!SameName(cn, g_nameIconClass)) return Fail(12);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return Fail(8);
    }
}
uint8_t KindOf(const void* fn)
{
    NameId n{};
    __try {
        memcpy(&n, static_cast<const uint8_t*>(fn) + kObjName, sizeof n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    if (SameName(n, g_nameUpdate)) return 1;
    for (const NameId& q : g_nameQuiet)
        if (SameName(n, q)) return 2;
    for (const NameId& h : g_nameHover)
        if (SameName(n, h)) {
            NameId cn{};
            uint8_t parms = 0;
            uint16_t size = 0;
            __try {
                const uint8_t* const outer = *reinterpret_cast<const uint8_t* const*>(static_cast<const uint8_t*>(fn) + kObjOuter);
                if (!outer) return 0;
                memcpy(&cn, outer + kObjName, sizeof cn);
                parms = *(static_cast<const uint8_t*>(fn) + kFnNumParms);
                size = *reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(fn) + kFnParmsSize);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                return 0;
            }
            if (!SameName(cn, g_nameMapClass) || parms != 1 || size != 8) return 0;
            if (!HoverShapeOk(fn)) {  // review maponcerev S2-2: a game update changed the Blueprint: the events count as changes
                if (!g_hoverShapeLogged) {
                    g_hoverShapeLogged = true;
                    Log("[mapspread] once: OnCursorHoverIcon / OnCursorUnhoverIcon's Blueprint is not the audited one (check %d): "
                        "hover events count as changes (the map's second marker build is not skipped)", g_shapeStep);
                }
                return 4;  // a hover event whose Blueprint is not the audited one: an ordinary event (lab: see ShapeGuardOff)
            }
            return 3;
        }
    return 0;
}
// A hover event (kind 3) called with a null icon: its Blueprint body does nothing (see kHoverEv).
bool NullHoverEvent(const void* params)
{
    if (!params) return false;
    __try {
        return *static_cast<void* const*>(params) == nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void PeHook(void* self, void* fn, void* params)
{
    if (IsGt() && !EffMode()) {
        if (!g_inFlush && Outstanding()) DrainAll();
    } else if (IsGt()) {
        int k = 0;
        while (k < g_numPe && g_peFns[k] != fn) ++k;
        if (k == g_numPe && k < 64) {
            g_peFns[k] = fn;
            g_peKind[k] = KindOf(fn);
            ++g_numPe;
        }
        const uint8_t kind = k < 64 ? g_peKind[k] : KindOf(fn);
        if (g_numPend && !g_inFlush && kind != 1) FlushAll();  // built first, then recorded (S2-1: Flush marks clean)
        bool hoverEv = kind == 3;
        if (!g_inFlush && (kind == 0 || kind == 3 || kind == 4)) {
            if (!(EffMode() & 16)) Disturb();
            else if (hoverEv && NullHoverEvent(params)) ++g_rs.onceHoverNull;  // maponce: does nothing, see kHoverEv
            else DisturbOne(static_cast<uint8_t*>(self));                          // maponce: an event of this map widget
        }
    }
    g_origPe(self, fn, params);
}
// First map widget seen (game thread): its class's ProcessEvent slot, checked to hold ProcessEvent (M-S2), and the names.
bool g_peFailed = false;
void PatchPe(uint8_t* self)
{
    if (g_peSlot || g_peFailed) return;
    if (!g_namesResolved) {
        g_namesResolved = true;
        g_fname(&g_nameUpdate, kUpdateIcons, 0);  // FNAME_Find: a name not in the pool gives None (never matches)
        for (int i = 0; i < kNumQuiet; ++i) g_fname(&g_nameQuiet[i], kQuiet[i], 0);
        for (int i = 0; i < 2; ++i) g_fname(&g_nameHover[i], kHoverEv[i], 0);
        g_fname(&g_nameMapClass, kMapWidgetClass, 0);
        g_fname(&g_nameUbergraph, kUbergraph, 0);
        g_fname(&g_nameIconClass, kMapIconClass, 0);
        if (!g_nameHover[0].index || !g_nameHover[1].index || !g_nameMapClass.index || !g_nameUbergraph.index ||
            !g_nameIconClass.index)
            Log("[mapspread] once: the map's hover event, class or ubergraph names are not in this game build: hover events "
                "count as changes");
    }
    // The one slot of the widget's vtable (first 0x800 bytes) that holds ProcessEvent; it must be the slot the code calls.
    void** slot = nullptr;
    __try {
        void** const vt = *reinterpret_cast<void***>(self);
        int hits = 0;
        for (uint32_t i = 0; i < 0x800 / 8; ++i)
            if (vt[i] == g_processEvent) {
                slot = vt + i;
                ++hits;
            }
        if (hits != 1 || (g_peSlotOff && slot != vt + g_peSlotOff / 8)) slot = nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        slot = nullptr;
    }
    if (!slot) {
        g_peFailed = true;  // another mod's hook there, or not ProcessEvent: events then flush as unknown natives can't be seen
        Log("[mapspread] MapPopupSpread: the map widget's ProcessEvent slot does not hold ProcessEvent: switched off");
        g_mode = 0;
        g_runMode = 0;
        return;
    }
    g_origPe = reinterpret_cast<PeFn>(*slot);
    if (!WritePointer(slot, reinterpret_cast<void*>(&PeHook))) {
        g_peFailed = true;
        g_mode = 0;
        g_runMode = 0;
        Log("[mapspread] MapPopupSpread: the ProcessEvent slot could not be written: switched off");
        return;
    }
    g_peSlot = slot;
    Log("[mapspread] ProcessEvent of the map widget class hooked (vtable slot +0x%llX at exe+0x%llX; \"Update Icons\" %s, %d quiet "
        "events known)", static_cast<unsigned long long>((reinterpret_cast<uint8_t*>(slot) - *reinterpret_cast<uint8_t**>(self))),
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(slot) - Game().base),
        g_nameUpdate.index ? "known" : "NOT known (no drop)", [] {
            int n = 0;
            for (const NameId& q : g_nameQuiet) n += q.index != 0;
            return n;
        }());
}

// ---- reuse ----
const wchar_t* FStr(const uint8_t* fstring, int* len)
{
    const wchar_t* const s = *reinterpret_cast<const wchar_t* const*>(fstring);
    *len = *reinterpret_cast<const int*>(fstring + 8);
    return s;
}
bool StrEq(const uint8_t* a, const uint8_t* b)  // two FStrings
{
    int la, lb;
    const wchar_t* const sa = FStr(a, &la);
    const wchar_t* const sb = FStr(b, &lb);
    if (la <= 1 && lb <= 1) return true;  // empty (Num 0, or just the terminator)
    return la == lb && sa && sb && memcmp(sa, sb, static_cast<size_t>(la) * 2) == 0;
}
bool TextEq(const uint8_t* a, const uint8_t* b)  // two FTexts by their display strings (ITextData vtable [2])
{
    const uint8_t* const ta = *reinterpret_cast<const uint8_t* const*>(a);
    const uint8_t* const tb = *reinterpret_cast<const uint8_t* const*>(b);
    if (ta == tb) return true;
    if (!ta || !tb) return false;
    using GetStr = const uint8_t* (*)(const void*);
    const uint8_t* const sa = reinterpret_cast<GetStr>((*reinterpret_cast<void* const* const*>(ta))[2])(ta);
    const uint8_t* const sb = reinterpret_cast<GetStr>((*reinterpret_cast<void* const* const*>(tb))[2])(tb);
    return sa && sb && StrEq(sa, sb);
}
// equal for reuse: every FMapIconData value but IconAddress (+0x40) and the FText instance
bool EntryEq(const uint8_t* a, const uint8_t* b)
{
    return memcmp(a, b, 0x18) == 0 && memcmp(a + 0x28, b + 0x28, 4) == 0 && memcmp(a + 0x30, b + 0x30, 2) == 0 &&
           memcmp(a + 0x34, b + 0x34, 6) == 0 && memcmp(a + 0x3C, b + 0x3C, 4) == 0 && TextEq(a + 0x18, b + 0x18);
}
void ReplaceEntry(uint8_t* dst, const uint8_t* src)
{
    DestroyEntry(dst);
    memset(dst, 0, 0x50);
    g_copyEntry(dst, src);
}
// Field offsets of the entry copies, found per class by matching a unique copy and then checked on every object before use:
// the icon class's Properties (WBP_Modern_MapIcon_C: +0x3A8) and the map class's PlayerIcon (WBP_Modern_MapWidget_C: +0x828).
struct OffCache {
    const void* cls;
    int off;  // > 0 found, -1 not found
};
OffCache g_propCache[4] = {}, g_playerCache[4] = {};
int FindCopy(const uint8_t* obj, int from, int to, const uint8_t* key)
{
    int found = 0;
    for (int o = from; o + 0x50 <= to; o += 8)
        if (EntryEq(obj + o, key) && StrEq(obj + o + 0x40, key + 0x40)) {
            if (found) return -1;  // not unique
            found = o;
        }
    return found;
}
// a copy of key at obj + off: every value, the IconAddress text and the FText's shared object and controller
bool IsCopyAt(const uint8_t* obj, int off, const uint8_t* key)
{
    const uint8_t* const c = obj + off;
    return EntryEq(c, key) && StrEq(c + 0x40, key + 0x40) && memcmp(c + 0x18, key + 0x18, 0x10) == 0;
}
int CachedOff(OffCache* cache, const void* cls, const uint8_t* obj, int from, int to, const uint8_t* key, const char* what)
{
    for (int i = 0; i < 4; ++i)
        if (cache[i].cls == cls) return cache[i].off;
    int o = FindCopy(obj, from, to, key);
    if (o <= 0) o = -1;
    int slot = 0;
    while (slot < 3 && cache[slot].cls) ++slot;
    cache[slot] = OffCache{cls, o};
    Log("[mapspread] reuse: %s of class %p %s +0x%X", what, cls, o > 0 ? "at" : "NOT FOUND (no reuse for this class), searched to",
        o > 0 ? o : to);
    return o;
}
bool ReuseGuards(const uint8_t* self)
{
    const int n = IconCount(self);
    if (n <= 0) return false;
    if (*reinterpret_cast<const int*>(self + kOffMap + 0x34) != 0) return false;  // holes
    if (*reinterpret_cast<void* const*>(self + kOffHover)) return false;           // a hovered icon
    const uint8_t* const f = *reinterpret_cast<const uint8_t* const*>(self + kOffFilter);
    if (f && *reinterpret_cast<const int*>(f + kFilterMask) != 0x7FFF) return false;  // a filter active
    return true;
}
// The list against the icons; if equal, the new entries go in place. True = reused (the caller skips clear and create).
// Two passes: every check (entries, each icon's Properties copy, the PlayerIcon copy) before the first write.
int g_offs[4096];  // game thread only (pass 1 -> pass 2)
bool TryReuse(uint8_t* self, const TArr* arr)
{
    __try {
        const int n = arr->num;
        if (n <= 0 || n > 4096 || n != IconCount(self) || *reinterpret_cast<const int*>(self + kOffMap + 8) != n) {
            ++g_rs.fbCount;
            return false;
        }
        uint8_t* const data = *reinterpret_cast<uint8_t* const*>(self + kOffMap);
        int player = -1;
        for (int i = 0; i < n; ++i) {
            const uint8_t* const key = data + i * 0x60;
            if (!SparseAllocated(self, kOffMap + 0x10, kOffMap + 0x20, i) || !*reinterpret_cast<void* const*>(key + 0x50)) {
                ++g_rs.fbHole;
                return false;
            }
            if (!EntryEq(key, arr->data + static_cast<size_t>(i) * 0x50)) {
                ++g_rs.fbEntry;
                return false;
            }
            if (key[0x30] == 14) {
                if (player >= 0) {  // two player entries: leave it to stock
                    ++g_rs.fbDiscover;
                    return false;
                }
                player = i;
            }
        }
        // pass 1: every icon's Properties must be a copy of its key at its class's offset
        for (int i = 0; i < n; ++i) {
            const uint8_t* const key = data + i * 0x60;
            const uint8_t* const w = *reinterpret_cast<const uint8_t* const*>(key + 0x50);
            const void* const cls = *reinterpret_cast<const void* const*>(w + kObjClass);
            const int o = CachedOff(g_propCache, cls, w, 0x200, 0x900, key, "icon Properties");
            if (o <= 0 || !IsCopyAt(w, o, key)) {
                ++g_rs.propMismatch;
                return false;
            }
            g_offs[i] = o;
        }
        int playerOff = 0;
        if (player >= 0) {
            const uint8_t* const pkey = data + player * 0x60;
            playerOff = CachedOff(g_playerCache, *reinterpret_cast<const void* const*>(self + kObjClass), self, 0x640, 0xC00, pkey, "PlayerIcon");
            if (playerOff <= 0 || !IsCopyAt(self, playerOff, pkey)) {
                ++g_rs.fbDiscover;
                return false;
            }
        }
        // pass 2: the writes, then the set's buckets from the new key bytes (as Add's rehash does)
        for (int i = 0; i < n; ++i) {
            uint8_t* const key = data + i * 0x60;
            uint8_t* const w = *reinterpret_cast<uint8_t* const*>(key + 0x50);
            const uint8_t* const src = arr->data + static_cast<size_t>(i) * 0x50;
            ReplaceEntry(w + g_offs[i], src);
            ReplaceEntry(key, src);
            if (i == player) ReplaceEntry(self + playerOff, src);
        }
        g_rehash(self + kOffMap);
        ++g_rs.reused;
        g_rs.reusedEntries += static_cast<uint64_t>(n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++g_rs.fbDiscover;
        return false;
    }
}

// ---- MapIconKeep (worker maponce 2026-12-10; design (b) step 1 + 2c; user 2026-12-10 "Yes, keep icons"). The public key's 1 is
// the internal mode 21: keep (1) + the kept icons keep their Slate tree (4) + its rebuild replayed after the game's canvas add
// (16; the replay at the hand-out is gone: the icon's starting size differed without it, k4). The lab's 2 (verify against a
// fresh build) and 8 (Blueprint dump) stay lab-only. A change of the key is applied at the next frame end (KeepFrameEnd),
// never inside a build (k4b: the drop inside a build cost ~35 ms on that open). ----
// At a map close (ClearAllMapIcons called from the map widget's NativeDestruct, return address g_destructRet) the game's clear
// runs as stock (each icon RemoveFromParent + filter unregister, the set emptied); the icon widgets it drops are then kept
// instead of left to the next garbage collection: renamed (UObject::Rename exe+0x10935F0, name kept when free) under the
// outermost object of the map's outer chain (so no reference keeps the closed map alive) and rooted. Only icons that were
// never hovered (popup still Hidden, the class default) are kept; everything else of an icon is set again by the game below.
// At the next open, the game's UpdateOrCreateMapIcon asks CreateWidget (call at +0x11F) for a new icon named by the entry;
// when a kept icon of that class, name and map kind exists it is handed out instead: unrooted, its three icon delegates
// (OnIconHovered / Unhovered / Clicked: still bound to the closed map) emptied, renamed into the new map's WidgetTree. The
// game's own code then does all it does for a new icon: canvas add (new slot, new Slate), set add, filter register,
// OnIconCreated (delegates bound to the new map, SetProperties(Data) -> UpdateMapIcon re-derives switcher, brush, colours,
// rotation from the data; starting size; PlayerIcon). Saved: the icon's object creation and Initialize (widget tree from the
// class archetype, OnInitialized: ConstructionIsFinished, the marker colour from the class default).
// Leftovers (kept icons the open's first build of that kind did not ask for) are unrooted (the next GC takes them, as stock's
// clear would have). Dropped altogether, with a log line: a loading screen ended since the close (load, fast travel, door:
// FadeToGameCalls), the key off, the cap. 2 = verify: after a build that used kept icons the game's clear runs and the same
// list is built again fresh; per icon name the two builds are compared (class, visibility, opacity, render transform, slot
// layout / autosize / z, canvas child order, popup / switcher / size box / images, Properties) and every difference is
// logged; the fresh build stays (verify always shows stock).
std::atomic<int> g_keepMode{0};
using RenameFn = bool (*)(void* obj, const wchar_t* name, void* outer, uint32_t flags);
using CreateFn = void* (*)(void* owner, void* cls, uint64_t name);
RenameFn g_rename = nullptr;
CreateFn g_origCreate = nullptr;
LoopFn g_realLoop = nullptr;    // the loop trampoline (g_origLoop = KeepLoop while MapIconKeep is installed)
const uint8_t* g_destructRet = nullptr;
uint8_t* g_objArray = nullptr;
bool g_keepReady = false;
// the FName pool for the class / property / function names the key looks up (found on the monitor thread by SetMapIconKeep;
// the key waits for it)
std::atomic<const uint8_t*> g_kpool{nullptr};
int g_kpoolTries = 0;
// an object's (or FField's, at its address - 8) FName text at +0x18 ("map_popup", "/Engine/Transient"); "" if not readable
void KName(const void* obj, char* out, size_t size)
{
    if (!out || size < 16) return;
    out[0] = 0;
    const uint8_t* const pool = g_kpool.load(std::memory_order_acquire);
    if (!pool || !obj) return;
    __try {
        const uint32_t index = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(obj) + 0x18);
        const uint32_t number = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(obj) + 0x1C);
        if ((index >> 16) > *reinterpret_cast<const uint32_t*>(pool + 8)) return;  // past the pool's CurrentBlock (rev P-6)
        const uint8_t* const block = *reinterpret_cast<const uint8_t* const*>(pool + 16 + (index >> 16) * 8);
        if (!block) return;
        const uint8_t* const e = block + (index & 0xFFFF) * 2;
        const uint16_t hdr = *reinterpret_cast<const uint16_t*>(e);
        const size_t n = hdr >> 6;
        if (n == 0 || n + 12 >= size) return;
        for (size_t i = 0; i < n; ++i) {
            const int c = (hdr & 1) ? reinterpret_cast<const wchar_t*>(e + 2)[i] : reinterpret_cast<const char*>(e + 2)[i];
            out[i] = c >= 32 && c < 127 ? static_cast<char>(c) : '?';
        }
        out[n] = 0;
        if (number) snprintf(out + n, size - n, "_%u", number - 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = 0;
    }
}
constexpr uint32_t kRenFlags = 1 | 4 | 16 | 32;  // ForceNoResetLoaders | DoNotDirty | DontCreateRedirectors | NonTransactional
constexpr size_t kObjIndexOff = 0x0C;
struct KItem {
    void* object;
    int32_t flags, cluster, serial, pad;
};
constexpr int32_t kRootBit = 1 << 30;
constexpr int32_t kBadItem = (1 << 21) | (1 << 26) | (1 << 27) | (1 << 28) | (1 << 29);  // garbage, async, unreachable, pending kill
// MapIconKeep bit 4 (design 2c, step 2 research 12-10): a kept icon also keeps its Slate tree. The pattern is Epic's own
// FUserWidgetPool::Release(Widget, bReleaseSlate = false) (UE 5.3 UserWidgetPool.h): one shared reference to the icon's
// SObjectWidget (UWidget::MyGCWidget, a TWeakPtr: object + reference controller {vtable, shared +8, weak +0xC}) is taken
// before the close's clear; the clear's RemoveChildAt -> UCanvasPanel::OnSlotRemoved takes it out of the canvas, our
// reference keeps it alive, and UPanelSlot::ReleaseSlateResources leaves a UUserWidget content alone (UE 5.3 PanelSlot.cpp),
// so MyWidget / MyGCWidget stay valid. At the next open the game's AddChildToCanvas -> TakeWidget_Private returns the cached
// tree (no RebuildWidget, SynchronizeProperties or OnWidgetRebuilt), so at the hand-out the UObject side of what stock does
// is replayed: NativeDestruct of each user widget of the icon (parent first, as the SObjectWidget's release at the close
// would have), the reset to a new icon's fields, then per widget (children first, as TakeWidget) SynchronizeProperties and
// for user widgets OnWidgetRebuilt (BuildNavigation, NativePreConstruct, NativeConstruct = the Blueprint's PreConstruct /
// Construct). Our reference goes after the build (the canvas holds the tree then). Dropped kept icons release theirs in
// slices at frame ends (all at once behind a loading screen): stock's teardown, spread.
struct Pin {
    uint8_t* obj;
    uint8_t* ctrl;
};
}  // namespace
namespace {
int g_gcWidgetOff = 0;                               // UWidget::MyGCWidget (GetCachedWidget's first test); 0 = not found
int g_vtSync = 0, g_vtRebuilt = 0, g_vtDestruct = 0;  // vtable byte offsets (TakeWidget_Private's tail, ResetWidget)
int g_wobjOff = 0;                                   // SObjectWidget::WidgetObject (ResetWidget's loads and final store)
bool g_slateReady = false;
// bit 16 (review S2-4 switch): the rebuild's SynchronizeProperties / OnWidgetRebuilt replayed right after the game's
// AddChildToCanvas call in UpdateOrCreateMapIcon returns (the icon then has its canvas slot and Slate parent, as in stock's
// BuildSlot -> TakeWidget) instead of at the hand-out
using AddFn = void* (*)(void* canvas, void* content);
AddFn g_origAdd = nullptr;
bool g_addReady = false;
int g_canvasOff = 0x4D0;  // the map widget's icon canvas (the add call's mov rcx,[rsi+disp]; Snap reads it too)
constexpr int kMaxPend = 1024;
void* g_pendBuild[kMaxPend];
int g_numPendBuild = 0;
using CtrlFn = void (*)(uint8_t*);
using CtrlDelFn = void (*)(uint8_t*, uint32_t);
// TSharedPtr's release: the last shared reference destroys the object (vtable[0]), the last weak one deletes the controller
void ReleasePin(Pin& p)
{
    uint8_t* const c = p.ctrl;
    p = Pin{};
    if (!c) return;
    if (_InterlockedDecrement(reinterpret_cast<volatile long*>(c + 8)) == 0) {
        void** const vt = *reinterpret_cast<void***>(c);
        reinterpret_cast<CtrlFn>(vt[0])(c);
        if (_InterlockedDecrement(reinterpret_cast<volatile long*>(c + 12)) == 0) reinterpret_cast<CtrlDelFn>(vt[1])(c, 1);
    }
}
// TWeakPtr::Pin: a shared reference only while the object lives (shared count > 0)
bool TakePin(void* w, Pin* out)
{
    if (!g_gcWidgetOff || !w) return false;
    __try {
        uint8_t* const o = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(w) + g_gcWidgetOff);
        uint8_t* const c = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(w) + g_gcWidgetOff + 8);
        if (!o || !c) return false;
        volatile long* const n = reinterpret_cast<volatile long*>(c + 8);
        for (long v = *n; v > 0;) {
            const long seen = _InterlockedCompareExchange(n, v + 1, v);
            if (seen == v) {
                *out = Pin{o, c};
                return true;
            }
            v = seen;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}
uint8_t* GcWidgetOf(const void* w)
{
    if (!g_gcWidgetOff || !w) return nullptr;
    __try {
        return *reinterpret_cast<uint8_t* const*>(static_cast<const uint8_t*>(w) + g_gcWidgetOff);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
bool WeakValid(const void* w, int off)
{
    if (!w || off <= 0) return false;
    __try {
        const uint8_t* const o = *reinterpret_cast<const uint8_t* const*>(static_cast<const uint8_t*>(w) + off);
        const uint8_t* const c = *reinterpret_cast<const uint8_t* const*>(static_cast<const uint8_t*>(w) + off + 8);
        return o && c && *reinterpret_cast<const volatile long*>(c + 8) > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// review S3-14: a stale reference (the icon has another Slate tree) is freed without touching the icon: with nothing else
// holding it, the SObjectWidget's WidgetObject is cleared first, so its ResetWidget skips NativeDestruct /
// ReleaseSlateResources (UE 5.3 SObjectWidget::ResetWidget tests WidgetObject); held elsewhere: left alive (leak)
bool FreeStale(Pin& p)
{
    if (!p.ctrl || !g_wobjOff) return false;
    if (*reinterpret_cast<volatile long*>(p.ctrl + 8) != 1) return false;
    *reinterpret_cast<void**>(p.obj + g_wobjOff) = nullptr;
    ReleasePin(p);
    return true;
}
bool g_dropSlices = false;  // the kept icons are stale (a loading screen ended since the close): they go in slices at frame ends
constexpr int kDropPerFrame = 12;  // key switched off: kept icons dropped (renamed + unrooted) per frame end, ~0.1 ms each (k4b)
constexpr int kMaxRel = 2048, kRelPerFrame = 12;  // ~0.08 ms each (28 ms / 362 at a close): ~1 ms per frame (review S3-16)
Pin g_relQ[kMaxRel];
int g_numRel = 0;
struct Kept {
    void* obj;
    int32_t index, serial;
    void* cls;
    NameId name;
    uint8_t flag;
    Pin pin;  // bit 4: the icon's SObjectWidget held across the close (null: its Slate went with the clear)
};
constexpr int kMaxKept = 1024;
Kept g_kept[kMaxKept];
int g_numKept = 0;
uint32_t g_keptFade = 0;
struct SelfFlag {
    uint8_t* self;
    int flag;
};
SelfFlag g_selfFlag[8] = {};
int FlagOf(const uint8_t* self)
{
    for (const SelfFlag& f : g_selfFlag)
        if (f.self == self) return f.flag;
    return -1;
}
void NoteFlag(uint8_t* self, int flag)
{
    for (SelfFlag& f : g_selfFlag)
        if (f.self == self || !f.self) { f = {self, flag}; return; }
    memmove(g_selfFlag, g_selfFlag + 1, sizeof g_selfFlag - sizeof g_selfFlag[0]);
    g_selfFlag[7] = {self, flag};
}
int g_listFlag = -1;  // the kind (!IsWorldMap) of the list the game is building right now, -1 = none
uint8_t* g_listSelf = nullptr;
bool g_usedThisList = false, g_inVerifyFresh = false;
void* g_handedList[1024];
Pin g_handedPin[1024];  // bit 4: the hand-out's held Slate, released after the build
int g_numHanded = 0;  // icons handed out in the list being built (reset per outermost list)
struct KeepStats {
    uint64_t kept, notKept, handed, dropped, renameFail, nameDiff, verifyRuns, verifyIcons, verifyDiff, closes, verifySame,
        verifyStruct, reset, noTemplate, holderBad, verifyByPos;
    // bit 4 (Slate kept)
    uint64_t slatePinned, slateNoHover, slateNoFocus, slateNoPress, slateNoBind, slateNoOther, slateReplays, slateHit,
        slateMiss, slateSole, slateQueued, slateReleased, slateVerifyDiff, slateNoCanvas, slateAfterAdd, slateLateBuild,
        slateStaleFreed;
} g_ks{};
void QueueRelease(Pin& p)
{
    if (!p.ctrl) return;
    ++g_ks.slateQueued;
    if (g_numRel < kMaxRel) {
        g_relQ[g_numRel++] = p;
        p = Pin{};
    } else {
        ReleasePin(p);
        ++g_ks.slateReleased;
    }
}
void ReleaseQueued(int max)
{
    while (g_numRel && max-- > 0) {
        ReleasePin(g_relQ[--g_numRel]);
        ++g_ks.slateReleased;
    }
}
inline bool KeepOn(int m) { return (m & 3) != 0; }
inline bool KeepVerify(int m) { return (m & 3) == 2; }
// bit 4 only with the add hook (bit 16): the rebuild replay runs after the game's canvas add, never at the hand-out
inline bool KeepSlate(int m) { return KeepOn(m) && (m & 4) && g_slateReady && g_addReady; }
// the key as SetMapIconKeep last read it (monitor thread), applied at the next frame end (KeepFrameEnd); -1 = nothing pending
std::atomic<int> g_keepWant{-1};
// self-test overrides
uint32_t (*g_fadeCalls)(bool*) = &FadeToGameCalls;
int g_testTreeOff = 0, g_testDelegOff[3] = {}, g_testPopupOff = 0, g_testVisOff = 0;
bool g_testHolderOk = false;  // self-test: the fake holder stands for /Engine/Transient

KItem* KItemAt(int32_t idx)
{
    if (!g_objArray || idx < 0) return nullptr;
    __try {
        int32_t num;
        memcpy(&num, g_objArray + 0x24, 4);
        if (idx >= num) return nullptr;
        KItem** chunks;
        memcpy(&chunks, g_objArray + 0x10, 8);
        if (!chunks || !chunks[idx >> 16]) return nullptr;
        return chunks[idx >> 16] + (idx & 0xFFFF);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
KItem* LiveItem(void* obj, int32_t* idxOut)
{
    if (!obj) return nullptr;
    int32_t idx;
    memcpy(&idx, static_cast<uint8_t*>(obj) + kObjIndexOff, 4);
    KItem* const it = KItemAt(idx);
    if (!it || it->object != obj || (it->flags & kBadItem)) return nullptr;
    if (idxOut) *idxOut = idx;
    return it;
}
void Unroot(const Kept& k)
{
    KItem* const it = KItemAt(k.index);
    if (it && it->object == k.obj && it->serial == k.serial) _InterlockedAnd(reinterpret_cast<volatile long*>(&it->flags), ~kRootBit);
}
NameId NameOf(const void* obj);
void DropAt(int i)
{
    if (LiveItem(g_kept[i].obj, nullptr) && NameOf(g_kept[i].obj).index == g_kept[i].name.index) {
        __try {
            g_rename(g_kept[i].obj, nullptr, nullptr, kRenFlags);  // a unique name in the holder: the next close can keep that name
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    Unroot(g_kept[i]);
    QueueRelease(g_kept[i].pin);  // bit 4: the held Slate goes in slices at frame ends (KeepFrameEnd)
    g_kept[i] = g_kept[--g_numKept];
    ++g_ks.dropped;
}
void DropAll(const char* why)
{
    if (!g_numKept) return;
    Log("[mapkeep] %d kept map icons dropped: %s", g_numKept, why);
    while (g_numKept) DropAt(g_numKept - 1);
}
void DropKind(int flag)
{
    for (int i = g_numKept - 1; i >= 0; --i)
        if (g_kept[i].flag == flag) DropAt(i);
}
// a property's offset (and element size) by name on obj's class chain (FField name +0x20, Next +0x18, ElementSize +0x34,
// Offset_Internal +0x44; UStruct ChildProperties +0x50, SuperStruct +0x40), cached per (class, name)
struct PropKey {
    const void* cls;
    const char* name;
    int off, size;
};
PropKey g_props[384];
int g_numProps = 0;
int PropOff(const void* obj, const char* name, int* size = nullptr, bool quiet = false)
{
    const uint8_t* cls = nullptr;
    __try {
        cls = *reinterpret_cast<const uint8_t* const*>(static_cast<const uint8_t*>(obj) + kObjClass);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    for (int i = 0; i < g_numProps; ++i)
        if (g_props[i].cls == cls && g_props[i].name == name) {
            if (size) *size = g_props[i].size;
            return g_props[i].off;
        }
    if (!g_kpool.load(std::memory_order_acquire)) return -1;  // names not readable yet: not cached (rev P-5)
    int off = -1, sz = 0;
    __try {
        for (const uint8_t* c = cls; c && off < 0; c = *reinterpret_cast<const uint8_t* const*>(c + 0x40))
            for (const uint8_t* f = *reinterpret_cast<const uint8_t* const*>(c + 0x50); f;
                 f = *reinterpret_cast<const uint8_t* const*>(f + 0x18)) {
                char nm[96];
                KName(f + 0x08, nm, sizeof nm);
                if (!_stricmp(nm, name)) {  // FNames compare without case (mapsmoke: "icon_sizebox", not "Icon_SizeBox")
                    off = *reinterpret_cast<const int*>(f + 0x44);
                    sz = *reinterpret_cast<const int*>(f + 0x34);
                    break;
                }
            }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        off = -1;
    }
    if (g_numProps < 384) g_props[g_numProps++] = PropKey{cls, name, off, sz};
    if (off < 0 && !quiet && g_numProps < 384) Log("[mapkeep] property %s not found on class %p", name, cls);
    if (size) *size = sz;
    return off;
}
void* PtrField(const void* obj, int off)
{
    if (!obj || off < 0) return nullptr;
    __try {
        return *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + off);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
// the icon's popup (map_popup) is Hidden (2), as in the class's archetype: the icon was never hovered
bool PopupUnshown(void* icon)
{
    const int po = g_testPopupOff ? g_testPopupOff : PropOff(icon, "map_popup");
    void* const pop = PtrField(icon, po);
    if (!pop) return false;
    const int vo = g_testVisOff ? g_testVisOff : PropOff(pop, "Visibility");
    if (vo < 0) return false;
    __try {
        return static_cast<const uint8_t*>(pop)[vo] == 2;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void* Outermost(void* obj)
{
    void* o = obj;
    for (int d = 0; d < 64; ++d) {
        void* const up = PtrField(o, kObjOuter);
        if (!up) return o;
        o = up;
    }
    return nullptr;
}
NameId NameOf(const void* obj)
{
    NameId n{};
    __try {
        memcpy(&n, static_cast<const uint8_t*>(obj) + kObjName, sizeof n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

// ---- bit 4 helpers (game thread) ----
// a native bool function of the widget (UWidget IsHovered / HasAnyUserFocus / HasFocusedDescendants / IsVisible, UButton
// IsPressed: each asks the Slate widget) through ProcessEvent: 1 / 0, -1 = cannot ask (function or ProcessEvent not found)
int (*g_testCallBool)(void* obj, const char* name) = nullptr;
struct FnKey {
    const void* cls;
    const char* name;
    void* fn;
    int ret;
};
FnKey g_fns[48];
int g_numFns = 0;
int CallBool(void* obj, const char* name)
{
    if (g_testCallBool) return g_testCallBool(obj, name);
    if (!obj || !g_processEvent) return -1;
    const uint8_t* const cls = static_cast<const uint8_t*>(PtrField(obj, kObjClass));
    int at = -1;
    for (int i = 0; i < g_numFns && at < 0; ++i)
        if (g_fns[i].cls == cls && g_fns[i].name == name) at = i;
    if (at < 0) {
        if (!g_kpool.load(std::memory_order_acquire)) return -1;  // names not readable yet: not cached (rev P-5)
        void* fn = nullptr;
        int ret = -1;
        __try {
            for (const uint8_t* c = cls; c && !fn; c = *reinterpret_cast<const uint8_t* const*>(c + 0x40))
                for (const uint8_t* f = *reinterpret_cast<const uint8_t* const*>(c + 0x48); f;
                     f = *reinterpret_cast<const uint8_t* const*>(f + 0x28)) {  // UStruct::Children, UField::Next
                    char nm[96];
                    KName(f, nm, sizeof nm);
                    if (!_stricmp(nm, name)) {
                        fn = const_cast<uint8_t*>(f);
                        break;
                    }
                }
            if (fn)
                for (const uint8_t* q = *reinterpret_cast<const uint8_t* const*>(static_cast<uint8_t*>(fn) + 0x50); q;
                     q = *reinterpret_cast<const uint8_t* const*>(q + 0x18)) {
                    char pn[64];
                    KName(q + 0x08, pn, sizeof pn);
                    if (!_stricmp(pn, "ReturnValue")) {
                        ret = *reinterpret_cast<const int*>(q + 0x44);
                        break;
                    }
                }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            fn = nullptr;
        }
        if (!fn || ret < 0 || ret >= 48) {
            fn = nullptr;
            Log("[mapkeep] %s (bool) not found on class %p: icons of that class keep no Slate", name, cls);
        }
        if (g_numFns >= 48) return -1;
        g_fns[g_numFns] = FnKey{cls, name, fn, ret};
        at = g_numFns++;
    }
    if (!g_fns[at].fn) return -1;
    alignas(16) uint8_t parms[64] = {};
    reinterpret_cast<PeFn>(g_processEvent)(obj, g_fns[at].fn, parms);
    return parms[g_fns[at].ret] ? 1 : 0;
}
// the widgets of an icon's Slate tree in TakeWidget's order (children before their parent): user widgets through their
// WidgetTree's RootWidget, panels (content widgets too) through their Slots' Content
constexpr int kMaxTree = 48;
int CollectTree(void* w, void** out, int n, int depth)
{
    if (!w || depth > 10 || n >= kMaxTree) return n;
    const int to = PropOff(w, "WidgetTree", nullptr, true);
    if (to >= 0) {
        if (void* const t = PtrField(w, to)) n = CollectTree(PtrField(t, PropOff(t, "RootWidget", nullptr, true)), out, n, depth + 1);
    } else {
        const int so = PropOff(w, "Slots", nullptr, true);
        if (so >= 0) {
            void* const* sl = nullptr;
            int ns = 0;
            __try {
                sl = *reinterpret_cast<void* const* const*>(static_cast<uint8_t*>(w) + so);
                ns = *reinterpret_cast<const int*>(static_cast<uint8_t*>(w) + so + 8);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                ns = 0;
            }
            for (int i = 0; sl && i < ns && i < kMaxTree; ++i) {
                void* slot = nullptr;
                __try {
                    slot = sl[i];
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    slot = nullptr;
                }
                if (slot) n = CollectTree(PtrField(slot, PropOff(slot, "Content", nullptr, true)), out, n, depth + 1);
            }
        }
    }
    if (n < kMaxTree) out[n++] = w;
    return n;
}
bool IsUserWidget(void* w) { return PropOff(w, "WidgetTree", nullptr, true) >= 0; }
// UCommonUserWidget (UE 5.3 CommonUserWidget.h): after the bool UPROPERTY bConsumePointerInput come ActionBindings and
// ScrollRecipients (TArrays, not properties); both must be well-formed and ActionBindings empty (else its OnWidgetRebuilt /
// NativeDestruct talk to the CommonUI action router, which a cached tree would skip). Not a CommonUserWidget: true.
int CommonArraysAt(void* w)
{
    const int bo = PropOff(w, "bConsumePointerInput", nullptr, true);
    return bo < 0 ? -1 : (bo + 8) & ~7;
}
bool BindingsEmpty(void* w)
{
    const int ab = CommonArraysAt(w);
    if (ab < 0) return true;
    __try {
        for (int k = 0; k < 2; ++k) {
            const uint8_t* const a = static_cast<const uint8_t*>(w) + ab + 0x10 * k;
            void* p;
            int32_t num, max;
            memcpy(&p, a, 8);
            memcpy(&num, a + 8, 4);
            memcpy(&max, a + 12, 4);
            if (num < 0 || max < num || max > 4096 || (!p) != (max == 0)) return false;
            if (k == 0 && num) return false;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}
// why an icon about to be cleared at a close may not keep its Slate (0 = it may): the stock Slate has state the UObject side
// does not hold (hover, press, focus) or registrations a cached tree would skip (input component, CommonUI action bindings)
enum { kSlateOk = 0, kSlateHover, kSlateFocus, kSlatePress, kSlateBind, kSlateOther };
int (*g_testSlateWhy)(void* icon) = nullptr;
int SlateWhyNot(void* icon, uint8_t* map)
{
    if (g_testSlateWhy) return g_testSlateWhy(icon);
    if (PtrField(map, 0x608) == icon) return kSlateHover;  // the map's hovered icon
    if (!GcWidgetOf(icon)) return kSlateOther;
    // the icon class's layout as UE 5.3 has it: its first own property right after CommonUserWidget's two arrays
    const int ab = CommonArraysAt(icon);
    if (ab < 0 || PropOff(icon, "MapIconSizeBox", nullptr, true) != ab + 0x20) {
        static bool logged = false;
        if (!logged) Log("[mapkeep] the icon class's CommonUserWidget layout is not UE 5.3's: icons keep no Slate");
        logged = true;
        return kSlateOther;
    }
    void* t[kMaxTree];
    const int n = CollectTree(icon, t, 0, 0);
    if (n < 2 || n >= kMaxTree || t[n - 1] != icon) return kSlateOther;
    for (int i = 0; i < n; ++i)
        if (IsUserWidget(t[i])) {
            if (PtrField(t[i], PropOff(t[i], "InputComponent", nullptr, true))) return kSlateBind;
            if (!BindingsEmpty(t[i])) return kSlateBind;
        }
    if (CallBool(icon, "IsHovered") != 0) return kSlateHover;
    if (CallBool(icon, "HasAnyUserFocus") != 0 || CallBool(icon, "HasFocusedDescendants") != 0) return kSlateFocus;
    if (void* const btn = PtrField(icon, PropOff(icon, "icon_button", nullptr, true)))
        if (CallBool(btn, "IsHovered") != 0 || CallBool(btn, "IsPressed") != 0) return kSlatePress;
    return kSlateOk;
}
void CountWhyNot(int why)
{
    if (why == kSlateHover) ++g_ks.slateNoHover;
    else if (why == kSlateFocus) ++g_ks.slateNoFocus;
    else if (why == kSlatePress) ++g_ks.slateNoPress;
    else if (why == kSlateBind) ++g_ks.slateNoBind;
    else ++g_ks.slateNoOther;
}
void VCall(void* w, int vtOff)
{
    void** const vt = *reinterpret_cast<void***>(w);
    reinterpret_cast<void (*)(void*)>(vt[vtOff / 8])(w);
}

// close: the game's clear, then its icons are kept (game thread, from ClearHook)
void KeepClear(uint8_t* self, uint8_t flag)
{
    ++g_ks.closes;
    void* icons[kMaxKept];
    int n = 0;
    void* const cls = PtrField(self, 0x4E8);  // the map's icon class (UpdateOrCreateMapIcon: mov rbx,[rsi+4E8h])
    __try {
        uint8_t* const data = *reinterpret_cast<uint8_t* const*>(self + kOffMap);
        const int num = *reinterpret_cast<const int*>(self + kOffMap + 8);
        for (int i = 0; data && i < num && i < 4096 && n < kMaxKept; ++i)
            if (SparseAllocated(self, kOffMap + 0x10, kOffMap + 0x20, i))
                if (void* const ic = *reinterpret_cast<void* const*>(data + i * 0x60 + 0x50)) icons[n++] = ic;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        n = 0;
    }
    // popups first (RemoveFromParent does not touch them)
    bool unshown[kMaxKept];
    for (int i = 0; i < n; ++i) unshown[i] = PopupUnshown(icons[i]);
    // bit 4: a shared reference to each candidate's SObjectWidget before the clear (the clear would free it)
    static Pin pins[kMaxKept];
    const bool slate = cls && flag <= 1 && KeepSlate(g_keepMode.load(std::memory_order_relaxed));
    for (int i = 0; i < n; ++i) {
        pins[i] = Pin{};
        if (!slate || !unshown[i] || PtrField(icons[i], kObjClass) != cls) continue;
        const int why = SlateWhyNot(icons[i], self);
        if (why != kSlateOk) {
            CountWhyNot(why);
            continue;
        }
        if (TakePin(icons[i], &pins[i])) ++g_ks.slatePinned;
        else ++g_ks.slateNoOther;
    }
    // every pin not handed to a kept icon goes right after the clear (where stock freed that Slate)
    auto unpin = [&]() {
        for (int i = 0; i < n; ++i)
            if (pins[i].ctrl) {
                ReleasePin(pins[i]);
                ++g_ks.slateReleased;
            }
    };
    g_origClear(self);
    if (!cls || flag > 1) return unpin();
    bool hooked = false;
    g_fadeCalls(&hooked);
    if (!hooked) {  // a loading screen's end could not be seen: nothing is kept (PrepareCollisionBehindLoadingScreen's fade hook)
        static bool logged = false;
        if (!logged) Log("[mapkeep] the fade-to-game hook is not in: map icons are not kept");
        logged = true;
        return unpin();
    }
    if (g_dropSlices || (g_numKept && g_fadeCalls(nullptr) != g_keptFade)) {
        // stale kept icons still going (a loading screen ended since the last close): this close keeps nothing, as stock,
        // and drops nothing here (rev P-8: no drop inside a close or a build); the frame ends drop them in slices
        g_dropSlices = true;
        return unpin();
    }
    DropKind(flag);  // a second close of the same kind without an open between: the older set goes
    void* const holder = Outermost(self);
    if (!holder) return unpin();
    if (!g_testHolderOk) {  // only under /Engine/Transient (a world's package would be pinned across a LoadMap)
        static int holderState = 0;  // 0 unknown, 1 ok, 2 not
        static void* holderSeen = nullptr;
        if (holder != holderSeen) {
            char hn[128], hc[64];
            KName(holder, hn, sizeof hn);
            KName(PtrField(holder, kObjClass), hc, sizeof hc);
            holderState = !strcmp(hn, "/Engine/Transient") && !strcmp(hc, "Package") ? 1 : 2;
            holderSeen = holder;
            Log("[mapkeep] icon holder %s (class %s): %s", hn, hc, holderState == 1 ? "kept icons go there" : "not /Engine/Transient: nothing kept");
        }
        if (holderState != 1) {
            ++g_ks.holderBad;
            return unpin();
        }
    }
    int keptNow = 0, slateNow = 0;
    for (int i = 0; i < n; ++i) {
        int32_t idx = -1;
        KItem* const it = LiveItem(icons[i], &idx);
        if (!it || (it->flags & kRootBit) || !unshown[i] || PtrField(icons[i], kObjClass) != cls || g_numKept >= kMaxKept) {
            ++g_ks.notKept;
            continue;
        }
        const NameId nm = NameOf(icons[i]);
        bool ok = false;
        __try {
            ok = g_rename(icons[i], nullptr, holder, kRenFlags);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ok = false;
        }
        if (!ok) {
            ++g_ks.renameFail;
            continue;
        }
        const NameId now = NameOf(icons[i]);
        if (now.index != nm.index || now.number != nm.number) {  // the name was taken in the holder: left to GC, as stock
            ++g_ks.nameDiff;
            continue;
        }
        _InterlockedOr(reinterpret_cast<volatile long*>(&it->flags), kRootBit);
        g_kept[g_numKept++] = Kept{icons[i], idx, it->serial, cls, nm, flag, pins[i]};
        if (pins[i].ctrl) ++slateNow;
        pins[i] = Pin{};
        ++g_ks.kept;
        ++keptNow;
    }
    g_keptFade = g_fadeCalls(nullptr);
    unpin();
    (void)keptNow;
    (void)slateNow;
}

// open: the game's CreateWidget call in UpdateOrCreateMapIcon (owner = the map widget, the icon class, the entry's FName)
// verify (2): per icon of the build, the compared fields as bytes
struct VField {
    const char* child;  // nullptr = the icon itself, "Slot" = its canvas slot
    const char* prop;
};
// The slot's fields (first three) belong to the new canvas slot; the rest is the icon's own state, reset at a hand-out to what a
// stock-created icon of the class has right after CreateWidget (FreshOf). A bool bit field reads as its whole byte (the size
// box's bOverride_* flags share one).
constexpr VField kVFields[] = {{"Slot", "LayoutData"}, {"Slot", "bAutoSize"}, {"Slot", "ZOrder"},
                               {nullptr, "Visibility"}, {nullptr, "RenderOpacity"}, {nullptr, "RenderTransform"},
                               {nullptr, "RenderTransformPivot"}, {"map_popup", "Visibility"}, {"map_popup", "RenderTransform"},
                               {"icon_switcher", "ActiveWidgetIndex"}, {"icon_switcher", "Visibility"},
                               {"icon_switcher", "RenderTransform"}, {"icon_sizebox", "WidthOverride"},
                               {"icon_sizebox", "HeightOverride"}, {"icon_sizebox", "MinDesiredWidth"},
                               {"icon_sizebox", "MinDesiredHeight"}, {"icon_sizebox", "MaxDesiredWidth"},
                               {"icon_sizebox", "MaxDesiredHeight"}, {"icon_sizebox", "bOverride_WidthOverride"},
                               {"icon_sizebox", "bOverride_MinDesiredWidth"}, {"icon_sizebox", "bOverride_MaxDesiredWidth"},
                               {"icon_sizebox", "Visibility"}, {"icon_sizebox", "RenderTransform"},
                               {"player_sizebox", "RenderTransform"}, {"player_sizebox", "Visibility"},
                               {"quest_icon_filling", "ColorAndOpacity"}, {"playermarker_icon_filling", "ColorAndOpacity"},
                               {"Icon", "ColorAndOpacity"}, {"Icon", "RenderTransform"}, {"Icon", "Visibility"},
                               // the game's native icon class (VModern_MapIconCommonUserWidget): its size state, carried
                               // from the last open on a kept icon (k2, 12-10: the only differences mode 2 found)
                               {nullptr, "CurrentIconSize"}, {nullptr, "IconBaseSize"}};
constexpr int kNumSlotFields = 3;
constexpr int kNumVFields = sizeof kVFields / sizeof kVFields[0];
struct VIcon {
    NameId name;
    void* obj;
    void* cls;
    int child;  // index of its slot in the canvas's Slots
    uint8_t bytes[kNumVFields][64];
    int sizes[kNumVFields];
    // bit 4 verify, read from the Slate widgets (UWidget::IsVisible / IsHovered ask them): per widget of the icon's tree in
    // TakeWidget order, bit 2i visible, bit 2i+1 hovered; slateN widgets (-1 = not read)
    uint64_t slateBits;
    int slateN;
};
// one icon's fields (slot fields only when withSlot)
void SnapIcon(void* ic, VIcon& v, bool withSlot)
{
    for (int f = withSlot ? 0 : kNumSlotFields; f < kNumVFields; ++f) {
        void* const o = !kVFields[f].child ? ic : PtrField(ic, PropOff(ic, kVFields[f].child));
        int sz = 0;
        const int off = o ? PropOff(o, kVFields[f].prop, &sz) : -1;
        if (off < 0 || sz <= 0) {
            v.sizes[f] = -1;
            continue;
        }
        if (sz > 64) sz = 64;
        v.sizes[f] = sz;
        __try {
            memcpy(v.bytes[f], static_cast<uint8_t*>(o) + off, sz);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            v.sizes[f] = -1;
        }
    }
}
VIcon g_fresh[4];
int g_numFresh = 0;
const VIcon* FreshOf(const void* cls)
{
    for (int i = 0; i < g_numFresh; ++i)
        if (g_fresh[i].cls == cls) return &g_fresh[i];
    return nullptr;
}
void NoteFresh(void* ic, void* cls)
{
    // refreshed from every icon the game makes (re-review S3-a: a setting that changes what Initialize computes would
    // otherwise leave a stale template)
    int slot = -1;
    for (int i = 0; i < g_numFresh && slot < 0; ++i)
        if (g_fresh[i].cls == cls) slot = i;
    if (slot < 0) {
        if (g_numFresh >= 4) return;
        slot = g_numFresh++;
    }
    VIcon& v = g_fresh[slot];
    memset(&v, 0, sizeof v);
    v.cls = cls;
    v.obj = nullptr;
    for (int f = 0; f < kNumSlotFields; ++f) v.sizes[f] = -1;
    SnapIcon(ic, v, false);
}
// the icon's own fields back to a new icon's (the field must exist on both, with the same size)
void ResetToFresh(void* ic, const VIcon& tpl)
{
    for (int f = kNumSlotFields; f < kNumVFields; ++f) {
        if (tpl.sizes[f] <= 0) continue;
        void* const o = !kVFields[f].child ? ic : PtrField(ic, PropOff(ic, kVFields[f].child));
        int sz = 0;
        const int off = o ? PropOff(o, kVFields[f].prop, &sz) : -1;
        if (off < 0 || (sz > 64 ? 64 : sz) != tpl.sizes[f]) continue;
        __try {
            if (memcmp(static_cast<uint8_t*>(o) + off, tpl.bytes[f], tpl.sizes[f])) {
                memcpy(static_cast<uint8_t*>(o) + off, tpl.bytes[f], tpl.sizes[f]);
                ++g_ks.reset;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}
// bit 4: what stock does to a new icon's Slate, on the cached tree (see Pin): NativeDestruct of the UserWidgets (parent
// first, as SObjectWidget::ResetWidget), the reset, then per widget SynchronizeProperties and OnWidgetRebuilt (children
// first, as TakeWidget_Private's newly-created branch)
void (*g_testReplay)(void* icon) = nullptr;  // self-test: called for the build half
void ReplayDestruct(void* icon)
{
    if (g_testReplay) return;
    void* t[kMaxTree];
    const int n = CollectTree(icon, t, 0, 0);
    for (int i = n - 1; i >= 0; --i)
        if (IsUserWidget(t[i])) VCall(t[i], g_vtDestruct);
}
void ReplayBuild(void* icon)
{
    ++g_ks.slateReplays;
    if (g_testReplay) return g_testReplay(icon);
    void* t[kMaxTree];
    const int n = CollectTree(icon, t, 0, 0);
    for (int i = 0; i < n; ++i) {  // TakeWidget_Private's newly-created branch, per widget (UWidget::OnWidgetRebuilt is empty)
        VCall(t[i], g_vtSync);
        VCall(t[i], g_vtRebuilt);
    }
}
// the add hook (bit 16): the icon's pending build half after AddChildToCanvas (game thread)
void* AddIconHook(void* canvas, void* content)
{
    void* const r = g_origAdd(canvas, content);
    if (g_numPendBuild && content && IsGt())
        for (int i = 0; i < g_numPendBuild; ++i)
            if (g_pendBuild[i] == content) {
                g_pendBuild[i] = g_pendBuild[--g_numPendBuild];
                ++g_ks.slateAfterAdd;
                ReplayBuild(content);
                break;
            }
    return r;
}
void* HandOut(void* owner, void* cls, uint64_t name)
{
    if (g_dropSlices || (g_numKept && g_fadeCalls(nullptr) != g_keptFade)) {
        g_dropSlices = true;  // stale: nothing handed out, nothing dropped inside the build (rev P-8); the frame ends drop them
        return nullptr;
    }
    NameId want;
    memcpy(&want, &name, 8);
    for (int i = 0; i < g_numKept; ++i) {
        Kept& k = g_kept[i];
        if (k.flag != g_listFlag || k.cls != cls || k.name.index != want.index || k.name.number != want.number) continue;
        KItem* const it = KItemAt(k.index);
        if (!it || it->object != k.obj || it->serial != k.serial || (it->flags & kBadItem) || PtrField(k.obj, kObjClass) != k.cls) {
            DropAt(i);
            return nullptr;
        }
        const VIcon* const tpl = FreshOf(cls);
        if (!tpl) {  // no stock-created icon of this class seen yet: nothing to reset to
            ++g_ks.noTemplate;
            return nullptr;
        }
        const int to = g_testTreeOff ? g_testTreeOff : PropOff(owner, "WidgetTree");
        void* const tree = PtrField(owner, to);
        if (!tree) return nullptr;
        const char* const dn[3] = {"OnIconHovered", "OnIconUnhovered", "OnIconClicked"};
        int doff[3];
        for (int d = 0; d < 3; ++d) {
            doff[d] = g_testDelegOff[d] ? g_testDelegOff[d] : PropOff(k.obj, dn[d]);
            if (doff[d] < 0) return nullptr;
        }
        bool ok = false;
        __try {
            for (int d = 0; d < 3; ++d) *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(k.obj) + doff[d] + 8) = 0;  // InvocationList.Num
            ok = g_rename(k.obj, nullptr, tree, kRenFlags);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ok = false;
        }
        void* const obj = k.obj;
        Pin pin = k.pin;
        Unroot(k);
        g_kept[i] = g_kept[--g_numKept];
        if (!ok) {
            ++g_ks.renameFail;
            QueueRelease(pin);
            return nullptr;  // unrooted: the game makes a new one
        }
        const NameId got = NameOf(obj);
        if (got.index != want.index || got.number != want.number) {  // the name is taken in the new tree: stock would differ
            ++g_ks.nameDiff;
            __try {
                g_rename(obj, nullptr, Outermost(owner), kRenFlags);  // out of the tree again, unrooted: GC takes it
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
            QueueRelease(pin);
            return nullptr;
        }
        if (pin.ctrl && GcWidgetOf(obj) != pin.obj) {
            // the icon has another Slate now (should not happen): releasing ours would run its ResetWidget on the icon again
            // (NativeDestruct, ReleaseSlateResources of the new tree): freed without the icon when sole, else left alive
            ++g_ks.slateMiss;
            const bool freed = FreeStale(pin);
            if (freed) ++g_ks.slateStaleFreed;
            static int logged = 0;
            if (logged++ < 4)
                Log("[mapkeep] a kept icon has another Slate tree at the hand-out: its old one %s", freed ? "freed" : "left alive");
            pin = Pin{};
        }
        if (pin.ctrl && (!WeakValid(PtrField(owner, g_canvasOff), g_gcWidgetOff - 0x10) || !g_addReady || g_numPendBuild >= kMaxPend)) {
            // review S2-5: the canvas has no Slate yet, so the add would not take the tree (or the build after the add cannot be
            // queued): ours goes now (its NativeDestruct is stock's close one, late) and the icon gets stock's fresh build when
            // the canvas takes it. Nothing is replayed at the hand-out (k4: without the add hook the starting size differed).
            ++g_ks.slateNoCanvas;
            ReleasePin(pin);
            ++g_ks.slateReleased;
        }
        if (pin.ctrl) {  // the cached tree: what stock's new Slate would have run; its build half after the game's canvas add
            ReplayDestruct(obj);
            ResetToFresh(obj, *tpl);
            g_pendBuild[g_numPendBuild++] = obj;
        } else {
            ResetToFresh(obj, *tpl);  // as stock leaves a new icon before OnIconCreated (S2-2)
        }
        if (g_numHanded < 1024) {
            g_handedPin[g_numHanded] = pin;
            pin = Pin{};
            g_handedList[g_numHanded++] = obj;
        }
        QueueRelease(pin);
        ++g_ks.handed;
        g_usedThisList = true;
        return obj;
    }
    return nullptr;
}
void* CreateIconHook(void* owner, void* cls, uint64_t name)
{
    if (IsGt() && KeepOn(g_keepMode.load(std::memory_order_relaxed)) && !g_inVerifyFresh && g_listFlag >= 0 && owner == g_listSelf)
        if (void* const k = HandOut(owner, cls, name)) return k;
    void* const r = g_origCreate(owner, cls, name);
    if (r && IsGt()) NoteFresh(r, cls);  // every icon the game makes: the state a new icon has
    return r;
}

// each game-thread frame end: kept icons go (unrooted) as soon as a loading screen shows (freeze mode 1: load, fast travel,
// door, quit to the main menu) or has ended, not only at the next map open
void KeepFrameEnd()
{
    // the key's change (SetMapIconKeep, monitor thread) takes effect here, between frames, never inside a build (k4b: the drop
    // of 362 kept icons inside a build cost ~35 ms); switched on it waits for the FName pool; switched off, the kept icons go
    // in slices below
    const int want = g_keepWant.load(std::memory_order_relaxed);
    if (want >= 0 && (!KeepOn(want) || g_kpool.load(std::memory_order_acquire) || g_testGt)) {
        int expect = want;
        if (g_keepWant.compare_exchange_strong(expect, -1)) {
            g_keepMode.store(want, std::memory_order_relaxed);
            if (!KeepOn(want) && g_numKept)
                Log("[mapkeep] MapIconKeep off: %d kept map icons go, %d per frame", g_numKept, kDropPerFrame);
        }
    }
    int32_t named = 0, mode = 0;
    const bool screen = (g_numKept || g_numRel) && ReadMenuFreeze(&named, &mode) && mode == 1;
    if (g_numKept) {
        if (screen) DropAll("a loading screen began");  // behind the screen: all at once
        else if (!g_dropSlices && g_fadeCalls(nullptr) != g_keptFade) {
            g_dropSlices = true;
            Log("[mapkeep] a loading screen ended since the close: %d kept map icons go, %d per frame", g_numKept, kDropPerFrame);
        }
    }
    // switched off: the kept icons go a few per frame, each renamed to a free name as every drop (smoke s1: dropped without the
    // rename, their names stayed taken in the holder until the next garbage collection and the next closes kept nothing); still
    // rooted until their turn; switched on again meanwhile, the rest stay kept
    if (g_numKept && (g_dropSlices || !KeepOn(g_keepMode.load(std::memory_order_relaxed))))
        for (int n = 0; n < kDropPerFrame && g_numKept; ++n) DropAt(g_numKept - 1);
    if (!g_numKept) g_dropSlices = false;
    // bit 4: released Slate trees of dropped icons, a few per frame (stock's teardown, spread); all at once behind a screen
    if (g_numRel) ReleaseQueued(screen ? g_numRel : kRelPerFrame);
}
// ClearHook's stock path: at a map close (called from NativeDestruct) the icons are kept after the game's clear
bool KeepAtClose(uint8_t* self, const void* ret)
{
    if (!g_keepReady || !KeepOn(g_keepMode.load(std::memory_order_relaxed)) || ret != g_destructRet) return false;
    const int fl = FlagOf(self);
    if (fl < 0) return false;
    KeepClear(self, static_cast<uint8_t>(fl));
    return true;
}
// every list the game builds runs through here (g_origLoop while MapIconKeep is installed)
void KeepLoop(uint8_t* self, TArr* arr, uint8_t flag)
{
    if (!IsGt()) return g_realLoop(self, arr, flag);
    const int pf = g_listFlag;
    uint8_t* const ps = g_listSelf;
    const bool pu = g_usedThisList;
    g_listFlag = flag;
    g_listSelf = self;
    if (!g_inVerifyFresh) {
        NoteFlag(self, flag);
        if (pf < 0) g_numHanded = 0;  // outermost list only (a nested one must not lose the outer one's held Slate)
    }
    g_usedThisList = false;
    g_realLoop(self, arr, flag);
    const bool used = g_usedThisList;
    g_listFlag = pf;
    g_listSelf = ps;
    g_usedThisList = pu;
    if (g_inVerifyFresh) return;
    // bit 16: a handed-out icon the game did not add (cannot happen in UpdateOrCreateMapIcon): its build half now
    if (pf < 0)
        while (g_numPendBuild) {
            ++g_ks.slateLateBuild;
            ReplayBuild(g_pendBuild[--g_numPendBuild]);
        }
    // bit 4: the handed-out icons' cached Slate is in the canvas now; our reference goes
    for (int h = 0; h < g_numHanded; ++h) {
        Pin& hp = g_handedPin[h];
        if (!hp.ctrl) continue;
        if (GcWidgetOf(g_handedList[h]) == hp.obj) {
            ++g_ks.slateHit;
            if (*reinterpret_cast<volatile long*>(hp.ctrl + 8) == 1) ++g_ks.slateSole;  // nothing else holds it (no canvas Slate)
            ReleasePin(hp);
            ++g_ks.slateReleased;
        } else {
            ++g_ks.slateMiss;  // rebuilt by someone: releasing ours would destruct the icon again (review S3-14: FreeStale)
            const bool freed = FreeStale(hp);
            if (freed) ++g_ks.slateStaleFreed;
            static int logged = 0;
            if (logged++ < 4)
                Log("[mapkeep] a handed-out icon has another Slate tree after the build: its old one %s", freed ? "freed" : "left alive");
            hp = Pin{};
        }
    }
    // (the key switched off is applied at the frame end: KeepFrameEnd, which also drops what is kept then, in slices)
    const int before = g_numKept;
    if (KeepOn(g_keepMode.load(std::memory_order_relaxed)) && !g_dropSlices)
        DropKind(flag);  // the open's build of this kind took what it needed: the rest is what stock's clear dropped
    (void)before;
    (void)used;
    (void)arr;
}

void ClearHook(uint8_t* self)
{
    if (!IsGt() || g_inFlush) return g_origClear(self);
    const int mode = EffMode();
    if (!mode) {
        if (Outstanding()) DrainAll();  // stock order: kept work first
        if (KeepAtClose(self, _ReturnAddress())) return;  // MapIconKeep: the game's clear, then its icons kept
        return g_origClear(self);
    }
    const int i = FindPend(self);
    if (i >= 0) {  // kept work for this widget is removed unseen
        Pending p = TakePend(i);
        ++g_st.dropped;
        g_st.droppedEntries += static_cast<uint64_t>(p.list.num);
        DestroyList(p.list);
    }
    WState* const w = Ws(self, true);
    if (w->clearPending) {  // a second clear: the held one first
        w->clearPending = false;
        ++g_rs.heldRun;
        RunClear(self);
    }
    if ((mode & 4) && g_window && w->clean && ReuseGuards(self)) {
        w->clearPending = true;
        ++g_rs.held;
        MS_EV("clear HELD");
        return;
    }
    MS_EV("clear RUN");
    if ((mode & 4) && w->clean) ++g_rs.fbGuard;
    w->clean = false;
    if (KeepAtClose(self, _ReturnAddress())) return;  // MapIconKeep: the game's clear, then its icons kept
    g_origClear(self);
}

void LoopHook(uint8_t* self, TArr* arr, uint8_t flag)
{
    if (!IsGt() || g_inFlush) return g_origLoop(self, arr, flag);
    const int mode = EffMode();
    if (!mode) {
        if (Outstanding()) DrainAll();  // a held clear runs before this list, kept lists in their order
        return g_origLoop(self, arr, flag);
    }
    if (!g_testAnyCaller) {
        PatchPe(self);
        if (!g_mode.load(std::memory_order_relaxed)) {  // switched off by PatchPe: stock from here on
            DrainAll();
            return g_origLoop(self, arr, flag);
        }
    }
    // only Blueprint's call through the exec thunk (the only caller in this build)
    const bool thunkCopy = g_testAnyCaller || static_cast<uint8_t*>(_ReturnAddress()) == g_thunkReturn;
    if (WState* const ws = Ws(self, false); ws && ws->clearPending) {
        ws->clearPending = false;
        if ((mode & 4) && thunkCopy) {
            if (ws->flag != flag) ++g_rs.fbFlag;  // M-S1: icons made for the other kind of map are never kept
            else if (TryReuse(self, arr)) {  // the icons stay (clean), with the new entries
                MS_EV("list REUSED");
                return;
            }
            MS_EV("list not reused (count %llu holes %llu entry %llu flag %llu disc %llu prop %llu)",
                  static_cast<unsigned long long>(g_rs.fbCount), static_cast<unsigned long long>(g_rs.fbHole),
                  static_cast<unsigned long long>(g_rs.fbEntry), static_cast<unsigned long long>(g_rs.fbFlag),
                  static_cast<unsigned long long>(g_rs.fbDiscover), static_cast<unsigned long long>(g_rs.propMismatch));
        }
        ++g_rs.heldRun;
        ws->clean = false;
        RunClear(self);
    }
    const int at = FindPend(self);
    if (at >= 0) Flush(at);  // stock order: the earlier list first
    if ((mode & 1) && g_window && thunkCopy && arr->num > 0) {
        if (g_numPend == kMaxPending) FlushAll();
        Pending& p = g_pend[g_numPend++];
        p = Pending{};
        p.self = self;
        p.list = CopyList(*arr);
        p.flag = flag;
        if (!p.list.data) {  // out of memory: stock
            --g_numPend;
            g_origLoop(self, arr, flag);
            return;
        }
        ++g_st.kept;
        MS_EV("list KEPT");
        return;
    }
    MS_EV("list RUN");
    if (mode & 1) ++g_st.notKept;
    ++g_inFlush;
    g_origLoop(self, arr, flag);
    --g_inFlush;
    MarkBuilt(self, flag);
}

void SizeHook(uint8_t* self)
{
    MS_EV("size%s", g_inFlush ? " (in our run)" : "");
    const int mode = IsGt() && !g_inFlush ? EffMode() : 0;
    if (!mode && IsGt() && !g_inFlush && Outstanding()) DrainAll();
    if (mode) {
        if (WState* const ws = Ws(self, false); ws && ws->clearPending) {
            ws->clearPending = false;
            ws->clean = false;
            ++g_rs.heldRun;
            RunClear(self);
        }
        const int i = FindPend(self);
        if (i >= 0 && !g_pend[i].size && IconCount(self) == 0) {  // only the kept list's icons would be sized
            Pending& p = g_pend[i];
            p.size = true;
            memcpy(&p.zoom[0], self + kOffZoom, 4);
            memcpy(&p.zoom[1], self + kOffZoomMin, 4);
            memcpy(&p.zoom[2], self + kOffZoomMax, 4);
            ++g_st.sizeKept;
            return;
        }
        if (i >= 0) Flush(i);
    }
    g_origSize(self);
}

// ---- stubs ----
// Notification stub: save rcx/rdx/r8/r9 + xmm0-3, PreCall(rcx, id, rdx), restore, jmp target.
size_t BuildNotifyStub(uint8_t* p, int id, const void* target)
{
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> b) {
        for (uint8_t x : b) p[n++] = x;
    };
    put({0x51, 0x52, 0x41, 0x50, 0x41, 0x51});  // push rcx, rdx, r8, r9
    put({0x48, 0x83, 0xEC, 0x68});              // sub rsp, 0x68 (16-byte aligned call, 0x20 home space)
    put({0xF3, 0x0F, 0x7F, 0x44, 0x24, 0x20});  // movdqu [rsp+20h], xmm0
    put({0xF3, 0x0F, 0x7F, 0x4C, 0x24, 0x30});  // xmm1
    put({0xF3, 0x0F, 0x7F, 0x54, 0x24, 0x40});  // xmm2
    put({0xF3, 0x0F, 0x7F, 0x5C, 0x24, 0x50});  // xmm3
    put({0x4C, 0x8B, 0xC2});                    // mov r8, rdx
    put({0xBA});                                // mov edx, id
    memcpy(p + n, &id, 4);
    n += 4;
    put({0x48, 0xB8});  // mov rax, PreCall
    const void* cb = reinterpret_cast<const void*>(&PreCall);
    memcpy(p + n, &cb, 8);
    n += 8;
    put({0xFF, 0xD0});  // call rax
    put({0xF3, 0x0F, 0x6F, 0x44, 0x24, 0x20});
    put({0xF3, 0x0F, 0x6F, 0x4C, 0x24, 0x30});
    put({0xF3, 0x0F, 0x6F, 0x54, 0x24, 0x40});
    put({0xF3, 0x0F, 0x6F, 0x5C, 0x24, 0x50});
    put({0x48, 0x83, 0xC4, 0x68});              // add rsp, 0x68
    put({0x41, 0x59, 0x41, 0x58, 0x5A, 0x59});  // pop r9, r8, rdx, rcx
    put({0xFF, 0x25, 0, 0, 0, 0});              // jmp [rip]
    memcpy(p + n, &target, 8);
    n += 8;
    return n;
}
size_t BuildAbsJmp(uint8_t* p, const void* target)
{
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(p, jmpAbs, 6);
    memcpy(p + 6, &target, 8);
    return 14;
}
// Trampoline: the function's first len bytes (whole instructions, no RIP-relative operand), then jmp back to fn + len.
size_t BuildTrampoline(uint8_t* p, uint8_t* fn, size_t len)
{
    memcpy(p, fn, len);
    return len + BuildAbsJmp(p + len, fn + len);
}
bool PatchJmp(uint8_t* at, size_t len, const uint8_t* to)
{
    const int64_t rel = to - (at + 5);
    if (rel != static_cast<int32_t>(rel) || len < 5 || len > 16) return false;
    uint8_t code[16];
    memset(code, 0x90, sizeof code);
    code[0] = 0xE9;
    const int32_t r = static_cast<int32_t>(rel);
    memcpy(code + 1, &r, 4);
    return WriteCode(at, std::span<const uint8_t>(code, len));
}
bool PatchCall(uint8_t* call, const uint8_t* to)
{
    const int64_t nrel = to - (call + 5);
    if (nrel != static_cast<int32_t>(nrel)) return false;
    const int32_t r = static_cast<int32_t>(nrel);
    return WriteCode(call + 1, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&r), 4));
}

// ---- discovery (patterns; rev130f's table) ----
// Native tables: the three classes' {const char* name, FNativeFuncPtr} arrays (FNameNativePtrPair), found by their first
// entry's name (one copy in .rdata). Other arrays point at the same string: the {construct, name} link info read 8 bytes
// shifted (its "code" is a Z_Construct_UFunction: sub rsp,28h; mov rax,[static]) and a .data copy with no code; the native
// table is the one whose code is an exec thunk; its end is the first entry that is not {identifier in .rdata, code}; the
// entry before its start must not be one either.
constexpr char kConstructPro[] = "48 83 EC 28 48 8B 05";
struct NativeTable {
    uint8_t* at = nullptr;
    int count = 0;
};
bool IdentifierAt(const GameModule& game, const char* s)
{
    if (!s || !game.rdata.Contains(reinterpret_cast<const uint8_t*>(s))) return false;
    int n = 0;
    for (; n < 100 && game.rdata.Contains(reinterpret_cast<const uint8_t*>(s + n)) && s[n]; ++n) {
        const char c = s[n];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return n > 0 && n < 100 && !s[n];
}
bool PairAt(const GameModule& game, const uint8_t* q)
{
    const char* const name = *reinterpret_cast<const char* const*>(q);
    uint8_t* const code = *reinterpret_cast<uint8_t* const*>(q + 8);
    return game.text.Contains(code) && IdentifierAt(game, name);
}
NativeTable FindNativeTable(const GameModule& game, const char* first)
{
    NativeTable t;
    const size_t len = strlen(first);
    const uint8_t* str = nullptr;
    int copies = 0;
    for (const uint8_t* p = game.rdata.begin + 1; p + len + 1 <= game.rdata.end; ++p)
        if (p[-1] == 0 && p[len] == 0 && memcmp(p, first, len) == 0) {
            str = p;
            ++copies;
        }
    if (copies != 1) return t;
    int found = 0;
    for (const Section* sec : {&game.rdata, &game.data})
        for (uint8_t* q = sec->begin; q + 16 <= sec->end; q += 8) {
            if (*reinterpret_cast<const uint8_t* const*>(q) != str) continue;
            uint8_t* const code = *reinterpret_cast<uint8_t* const*>(q + 8);
            if (!game.text.Contains(code) || MatchesAt(code, ParsePattern(kConstructPro))) continue;
            t.at = q;
            ++found;
        }
    if (found != 1 || !game.rdata.Contains(t.at) || PairAt(game, t.at - 16)) return NativeTable{};
    while (t.count < 256 && game.rdata.Contains(t.at + t.count * 16 + 16) && PairAt(game, t.at + t.count * 16)) ++t.count;
    return t;
}
// Which natives get a notification stub (worker mapshrink 2026-11-11, findings "mapshrink"; Nexus report that our map hooks
// get in the way of other map mods). The icon filter's (10) and icon widget's (8) natives all are icon state: every one is
// wrapped. Of the map widget's 65, the 37 marked 0 are left as the game has them (no stub): each was read in the exe and
// (1) reads nothing the kept work or a held ClearAllMapIcons writes (the icon set +0x590.., the player icon +0x628, the
// filter, the icon widgets, the canvas' children) and (2) writes nothing they or a reuse decision read (+0x4D0, +0x4D8,
// +0x4E8, +0x570..+0x584, the set, +0x608, +0x628, +0x630 / +0x634, the filter, the icons, PlayerIcon). They are the getters
// of zoom, sizes, DPI and geometry, the getters, loads and unloads of the local map's render targets and materials (their
// own soft-pointer fields +0x638..+0x757 and the local map's material instance +0x728), IsAskingForPlayerMarker (player and
// world state, flags +0x4F0..+0x4F2) and the pure coordinate / zoom-clamp helpers. So whether they run before or after the
// kept work, and whether a held clear or reuse is pending, gives the same results as stock: they cannot affect the spread.
// Kept (1): the three the hooks decide on, every native that reads or writes the icons, the hover (+0x608), the zoom or the
// map size, and the map-moving / drag / input natives (not argued; they run only on player input with the map open).
// The list holds only for this exact table: any other map widget table (a game update adding, removing or renaming a
// native) wraps every entry, as before (log line). The self-test pins the wrapped set on the mapped exe.
struct Audited {
    const char* name;
    bool wrap;
};
constexpr Audited kMapNatives[] = {
    {"AbsoluteSpaceToMapSpace", 0}, {"AddMapZoom", 1}, {"ClampZoomValue", 0}, {"ClearAllMapIcons", 1},
    {"GetBaseColorRenderTarget", 0}, {"GetCurrentZoomValue", 0}, {"GetDPIScaling", 0}, {"GetFogMaterial", 0},
    {"GetFogRenderTarget", 0}, {"GetIsPaintSpaceGeometryValid", 0}, {"GetLocalMapMaterial", 0},
    {"GetLocalMapSobelMaterial", 0}, {"GetOriginalMapSize", 0}, {"GetPlayerPosition", 1}, {"GetResolution", 0},
    {"GetSceneDepthRenderTarget", 0}, {"GetSecondPassRenderTarget", 0}, {"GetSmallestPossibleZoomValue", 0},
    {"GetViewSize", 0}, {"GetZoomedMapSize", 0}, {"HandleMouseMove", 1}, {"InitializeMapWidget_LocalMap", 1},
    {"InitializeMapWidget_WorldMap", 1}, {"IsAskingForPlayerMarker", 0}, {"IsIconInLeftHalfOfView", 1},
    {"LoadBaseColorRenderTarget", 0}, {"LoadFogMaterial", 0}, {"LoadFogRenderTarget", 0}, {"LoadLocalMapMaterial", 0},
    {"LoadLocalMapSobelMaterial", 0}, {"LoadSceneDepthRenderTarget", 0}, {"LoadSecondPassRenderTarget", 0},
    {"LocalMapToOblivionWorld", 0}, {"MapZoomSmoothInternal", 1}, {"MouseDrag", 1}, {"OnSwitchInputMode", 1},
    {"OTAMapCoord", 0}, {"RemapCircleToSquare", 0}, {"RequestMapPositionUpdateWithGeometryValidation", 1},
    {"SetCursorPosition", 1}, {"SetMapPivot", 1}, {"SetMapPivotToViewCenter", 1}, {"SetMapPosition", 1}, {"SetMapZoom", 1},
    {"SetMapZoomSmooth", 1}, {"StartMouseDrag", 1}, {"StopMouseDrag", 1}, {"TranslateCursor", 1}, {"TranslateMap", 1},
    {"UnloadBaseColorRenderTarget", 0}, {"UnloadFogMaterial", 0}, {"UnloadFogRenderTarget", 0},
    {"UnloadLocalMapMaterial", 0}, {"UnloadLocalMapSobelMaterial", 0}, {"UnloadSceneDepthRenderTarget", 0},
    {"UnloadSecondPassRenderTarget", 0}, {"UpdateIconsSizeOnMapSetup", 1}, {"UpdateIconsSizeOnMapSwitch", 1},
    {"UpdateIconsSizeSmoothly", 1}, {"UpdateMapIconPosition", 1}, {"UpdateOrCreateMapIcon", 1},
    {"UpdateOrCreateMapIcons", 1}, {"UpdatePlayerMarkerPosition", 1}, {"ViewSpaceToAbsoluteSpace", 0},
    {"ViewSpaceToMapSpace", 0}};
constexpr int kNumMapNatives = sizeof kMapNatives / sizeof kMapNatives[0];
static_assert(kNumMapNatives == 65, "the audited map widget table has 65 natives");
// The map widget's table is the audited one: the same names in the same (sorted) order.
bool MapTableAudited(const NativeTable& t)
{
    if (t.count != kNumMapNatives) return false;
    for (int i = 0; i < t.count; ++i)
        if (strcmp(*reinterpret_cast<const char* const*>(t.at + i * 16), kMapNatives[i].name) != 0) return false;
    return true;
}
// table 0 = map widget, 1 = icon filter, 2 = icon widget
bool WrapEntry(int table, int i, bool mapAudited) { return table != 0 || !mapAudited || kMapNatives[i].wrap; }

uint8_t* ThunkIn(const NativeTable& t, const char* name)
{
    for (int i = 0; i < t.count; ++i) {
        const char* const n = *reinterpret_cast<const char* const*>(t.at + i * 16);
        if (strcmp(n, name) == 0) return *reinterpret_cast<uint8_t* const*>(t.at + i * 16 + 8);
    }
    return nullptr;
}

// The detoured entries' first bytes (checked at the derived addresses; the trampolines copy whole instructions).
constexpr char kLoopBytes[] = "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B 1A";
constexpr char kSizeBytes[] = "40 55 56 57 41 56 41 57 48 8D 6C 24 C9 48 81 EC 00 01 00 00 45 33 C0";
constexpr char kClearBytes[] = "48 8B C4 55 56 48 8D 68 A1 48 81 EC 98 00 00 00";
constexpr size_t kLoopCopy = 5, kSizeCopy = 6, kClearCopy = 5;
// Entries with a notification stub: id (as PreCall sees it), first bytes, trampoline length, what
struct Entry {
    int id;
    const char* bytes;
    size_t copy;
    const char* what;
};
const Entry kEntries[] = {
    {2, "40 55 57 48 8D 6C 24 B1 48 81 EC D8 00 00 00 48 8B 81 08 06 00 00", 8, "hover finder"},  // +0x608: the hovered icon
    {3, "40 55 56 57 41 56 41 57 48 8D 6C 24 C9 48 81 EC 00 01 00 00 4C 8D B1 90 05 00 00", 6, "UpdateIconsSizeOnMapSetup"},  // +0x590
    {4, "40 55 56 57 41 56 41 57 48 8D 6C 24 C9 48 81 EC 00 01 00 00 4C 8D B1 90 05 00 00", 6, "UpdateIconsSizeOnMapSwitch"},
    {6, "48 89 5C 24 10 48 89 74 24 18 55 57 41 54 41 55 41 57", 5, "GetPlayerPosition"},
    {7, "48 89 5C 24 08 57 48 83 EC 20 48 8B 81 28 06 00 00", 5, "UpdatePlayerMarkerPosition"},
    {10, "48 8B C4 53 48 81 EC A0 00 00 00", 11, "IsIconInLeftHalfOfView"},
};
// mapfix (2026-11-11): no inline patch on UpdateOrCreateMapIcons' exec thunk any more (was id 11). The thunk is reached only
// through its native-table pointer, which holds our table stub before the class registers (the exe has no other reference to
// it: no call, jmp or lea, one {name, thunk} pair; in game every thunk run had the table stub in front), and the stub plus
// LoopHook do everything the patch did (in modes 1/4/5 it returned at once; in mode 0 it drained what the stub had just
// drained). It was the inline patch other map mods are most likely to meet.
constexpr int kNumEntries = sizeof kEntries / sizeof kEntries[0];
// ClearAllMapIcons' exec thunk: Stack.Code += !!Stack.Code (no parameters); jmp ClearAllMapIcons
constexpr char kClearThunk[] = "48 8B 42 20 45 33 C0 48 85 C0 41 0F 95 C0 4C 03 C0 4C 89 42 20 E9";
constexpr size_t kClearThunkJmp = 0x15;
// UpdateOrCreateMapIcons' exec thunk: call UpdateOrCreateMapIcons at +0xD2 (its return +0xD7 starts the list clean-up),
// FMemory::Free at +0xF9
constexpr char kThunkCallBytes[] = "E8 ?? ?? ?? ?? 8B 74 24 28 85 F6 74 64 48 8B 7C 24 20 48 83 C7 20";
constexpr size_t kIconsThunkCall = 0xD2, kIconsThunkFree = 0xF9;
constexpr char kFreeBytes[] = "48 85 C9 74 2E 53 48 83 EC 20 48 8B D9";
constexpr size_t kSizeThunkCall = 0x72, kPlayerPosCall = 0x23, kMarkerCall = 0x79, kLeftHalfCall = 0x81;
constexpr size_t kSingleCall = 0x131, kIconPosCall = 0xBD;  // UpdateOrCreateMapIcon / UpdateMapIconPosition in their thunks
// The FMapIconData copy constructor, called in UpdateIconsSizeSmoothly at +0x1E7 (and in OnMapSetup at +0x1F7); the zoom
// reads right after it pin +0x630 / +0x580 / +0x634; the map +0x590 (lea r15,[rcx+590h]) at +0x1F.
constexpr char kSizeCopyZoom[] =
    "E8 ?? ?? ?? ?? 48 8B 5B 50 48 89 5D 17 48 85 DB 74 ?? F3 41 0F 10 8E 30 06 00 00 F3 41 0F 10 B6 80 05 00 00 F3 41 0F 10 86 "
    "34 06 00 00";
constexpr size_t kSizeCopyAt = 0x1E7, kSetupCopyAt = 0x1F7, kSizeMapAt = 0x1F;
constexpr char kSizeMap[] = "4C 8D B9 90 05 00 00";
constexpr char kCopyBytes[] = "40 53 48 83 EC 20 0F 10 02 48 8B D9 0F 11 01 48 8B 42 10 48 89 41 10";
// UpdateOrCreateMapIcons reads the filter at +0x58: mov rax,[rdi+4D8h]
constexpr char kLoopFilter[] = "48 8B 87 D8 04 00 00";
constexpr size_t kLoopFilterAt = 0x58;
// ClearAllMapIcons: the filter's reset (mov rcx,[rsi+4D8h]; mov [rcx+5F0h],0; mov [rcx+598h],7FFFh) and the icon set's
// rehash call (mov [rdi+48h],1; call rehash)
constexpr char kClearFilter[] = "48 8B 8E D8 04 00 00 C7 81 F0 05 00 00 00 00 00 00 C7 81 98 05 00 00 FF 7F 00 00";
constexpr char kClearRehash[] = "C7 47 48 01 00 00 00 E8";
constexpr size_t kClearSpan = 0x400;
constexpr char kRehashBytes[] = "48 89 5C 24 10 48 89 74 24 18 55 57 41 56 48 8B EC 48 83 EC 70 48 8B F9";
// ProcessEvent's vtable slot: the timer manager's dynamic-delegate call (mov r9,[rbx]; ...; call [r9+slot]; mov edi,r14d)
constexpr char kPeCall[] = "4C 8B 0B 45 33 C0 48 8B D0 48 8B CB 41 FF 91 ?? ?? 00 00 41 8B FE";
constexpr size_t kPeCallSlot = 0x0F;
// FName::FName(const TCHAR*, EFindName) (exe+0xF3B8B0, as HdrMenuRows finds it)
constexpr char kFNameCtor[] =
    "48 89 5C 24 08 57 48 83 EC 30 48 8B D9 48 89 54 24 20 33 C9 41 8B F8 4C 8B D2 44 8B C9 48 85 D2 74 ?? 0F B7 02 "
    "66 85 C0 74 ?? 66 0F 1F 44 00 00 48 83 C2 02 0F B7 C0 44 0B C8 0F B7 02 66 85 C0 75 ?? 41 F7 C1 80 FF FF FF "
    "0F 95 44 24 2C";

struct Sites {
    NativeTable tables[3];
    uint8_t* loop = nullptr, *size = nullptr, *clear = nullptr;
    uint8_t* entries[kNumEntries] = {};
    uint8_t* calls[2] = {};  // the single-icon and icon-position calls (in their thunks)
    uint8_t* free = nullptr, *copy = nullptr, *rehash = nullptr, *thunkReturn = nullptr, *fname = nullptr, *pe = nullptr;
    uint32_t peSlot = 0;
    bool mapAudited = false;  // the map widget's table is the audited one (kMapNatives): only its icon natives are wrapped
    const char* missing = nullptr;
};
int WrappedCount(const Sites& s)
{
    int n = 0;
    for (int t = 0; t < 3; ++t)
        for (int i = 0; i < s.tables[t].count; ++i) n += WrapEntry(t, i, s.mapAudited);
    return n;
}
uint8_t* CallTarget(const GameModule& game, uint8_t* thunk, size_t at)
{
    if (!thunk || !game.text.Contains(thunk + at + 5) || thunk[at] != 0xE8) return nullptr;
    uint8_t* const t = RipTarget(thunk + at, 1, 5);
    return game.text.Contains(t) ? t : nullptr;
}
bool Discover(const GameModule& game, Sites* s)
{
    auto miss = [&](const char* what) {
        s->missing = what;
        return false;
    };
    const char* const firsts[3] = {"AbsoluteSpaceToMapSpace", "ActivateControlFilter", "SetIconProperties"};
    for (int i = 0; i < 3; ++i) {
        s->tables[i] = FindNativeTable(game, firsts[i]);
        if (!s->tables[i].count) return miss(firsts[i]);
    }
    const NativeTable& map = s->tables[0];
    s->mapAudited = MapTableAudited(map);
    // ClearAllMapIcons
    uint8_t* const clearThunk = ThunkIn(map, "ClearAllMapIcons");
    if (!clearThunk || !MatchesAt(clearThunk, ParsePattern(kClearThunk))) return miss("ClearAllMapIcons' exec thunk");
    s->clear = RipTarget(clearThunk + kClearThunkJmp, 1, 5);
    if (!game.text.Contains(s->clear + kClearSpan) || !MatchesAt(s->clear, ParsePattern(kClearBytes))) return miss("ClearAllMapIcons");
    const Section clearBody{s->clear, s->clear + kClearSpan};
    if (FindAll(clearBody, ParsePattern(kClearFilter)).size() != 1) return miss("ClearAllMapIcons' filter reset (+0x4D8, +0x598)");
    const auto rh = FindAll(clearBody, ParsePattern(kClearRehash));
    if (rh.size() != 1) return miss("ClearAllMapIcons' rehash call");
    s->rehash = CallTarget(game, rh[0], 7);
    if (!s->rehash || !MatchesAt(s->rehash, ParsePattern(kRehashBytes))) return miss("the icon set's rehash");
    // UpdateOrCreateMapIcons through its exec thunk (the thunk itself is not patched: its table entry carries the stub)
    uint8_t* const iconsThunk = ThunkIn(map, "UpdateOrCreateMapIcons");
    if (!iconsThunk || !game.text.Contains(iconsThunk + 0x100) || !MatchesAt(iconsThunk + kIconsThunkCall, ParsePattern(kThunkCallBytes)))
        return miss("UpdateOrCreateMapIcons' exec thunk");
    s->loop = CallTarget(game, iconsThunk, kIconsThunkCall);
    s->thunkReturn = iconsThunk + kIconsThunkCall + 5;
    s->free = CallTarget(game, iconsThunk, kIconsThunkFree);
    if (!s->loop || !MatchesAt(s->loop, ParsePattern(kLoopBytes)) || !MatchesAt(s->loop + kLoopFilterAt, ParsePattern(kLoopFilter)))
        return miss("UpdateOrCreateMapIcons");
    if (!s->free || !MatchesAtCallable(s->free, ParsePattern(kFreeBytes), "FMemory::Free")) return miss("FMemory::Free");
    // the size passes
    s->size = CallTarget(game, ThunkIn(map, "UpdateIconsSizeSmoothly"), kSizeThunkCall);
    if (!s->size || !MatchesAt(s->size, ParsePattern(kSizeBytes)) || !MatchesAt(s->size + kSizeMapAt, ParsePattern(kSizeMap)) ||
        !MatchesAt(s->size + kSizeCopyAt, ParsePattern(kSizeCopyZoom)))
        return miss("UpdateIconsSizeSmoothly (+0x590, zoom +0x580 / +0x630 / +0x634)");
    uint8_t* const setup = CallTarget(game, ThunkIn(map, "UpdateIconsSizeOnMapSetup"), kSizeThunkCall);
    uint8_t* const sw = CallTarget(game, ThunkIn(map, "UpdateIconsSizeOnMapSwitch"), kSizeThunkCall);
    s->copy = CallTarget(game, s->size, kSizeCopyAt);
    if (!setup || !sw || !s->copy || CallTarget(game, setup, kSetupCopyAt) != s->copy || !MatchesAt(s->copy, ParsePattern(kCopyBytes)))
        return miss("the FMapIconData copy constructor");
    // the readers (notification stubs)
    const auto hovers = FindAll(game.text, ParsePattern(kEntries[0].bytes));
    uint8_t* const found[kNumEntries] = {
        hovers.size() == 1 ? hovers[0] : nullptr, setup, sw, CallTarget(game, ThunkIn(map, "GetPlayerPosition"), kPlayerPosCall),
        CallTarget(game, ThunkIn(map, "UpdatePlayerMarkerPosition"), kMarkerCall),
        CallTarget(game, ThunkIn(map, "IsIconInLeftHalfOfView"), kLeftHalfCall)};
    for (int i = 0; i < kNumEntries; ++i) {
        if (!found[i] || !MatchesAt(found[i], ParsePattern(kEntries[i].bytes))) return miss(kEntries[i].what);
        s->entries[i] = found[i];
    }
    uint8_t* const single = ThunkIn(map, "UpdateOrCreateMapIcon");
    uint8_t* const iconPos = ThunkIn(map, "UpdateMapIconPosition");
    if (!CallTarget(game, single, kSingleCall)) return miss("UpdateOrCreateMapIcon's call");
    if (!CallTarget(game, iconPos, kIconPosCall)) return miss("UpdateMapIconPosition's call");
    s->calls[0] = single + kSingleCall;
    s->calls[1] = iconPos + kIconPosCall;
    // ProcessEvent: the function by its prologue; its slot from a call in code when that call is unpatched (HitchLedger's tick
    // split may have rewritten it), else 0; PatchPe finds the slot in the map widget's own vtable and checks it against this.
    const auto pes = FindAll(game.text, ParsePattern(kPeCall));
    if (pes.size() == 1) {
        memcpy(&s->peSlot, pes[0] + kPeCallSlot, 4);
        if (s->peSlot == 0 || s->peSlot > 0x1000 || (s->peSlot & 7)) return miss("ProcessEvent's vtable slot");
    }
    s->pe = FindProcessEvent();
    if (!s->pe) return miss("ProcessEvent");
    const auto fn = FindAllCallable(game.text, ParsePattern(kFNameCtor), "FName's TCHAR constructor");
    if (fn.size() != 1) return miss("FName's constructor");
    s->fname = fn[0];
    return true;
}

// The wrapped entries (WrapEntry) get a notification stub; the others stay as the game has them. Ids are 100 + the entry's
// position over the three tables, wrapped or not (stable for logs and tests).
int PatchTables(const Sites& s)
{
    int n = 0, id = 100;
    g_mapIdEnd = 100 + s.tables[0].count;
    for (int ti = 0; ti < 3; ++ti) {
        const NativeTable& t = s.tables[ti];
        uint8_t* const stubs = AllocNearGame(static_cast<size_t>(t.count) * 128);
        if (!stubs) return n;
        for (int i = 0; i < t.count; ++i, ++id) {
            if (!WrapEntry(ti, i, s.mapAudited)) continue;
            void** const pair = reinterpret_cast<void**>(t.at + i * 16);
            const char* const name = static_cast<const char*>(pair[0]);
            if (ti == 0) {
                if (strcmp(name, "ClearAllMapIcons") == 0) g_idClearThunk = id;
                if (strcmp(name, "UpdateOrCreateMapIcons") == 0) g_idIconsThunk = id;
                if (strcmp(name, "UpdateIconsSizeSmoothly") == 0) g_idSizeThunk = id;
            }
            BuildNotifyStub(stubs + i * 128, id, pair[1]);
        }
        DWORD old;
        VirtualProtect(stubs, static_cast<size_t>(t.count) * 128, PAGE_EXECUTE_READ, &old);
        FlushInstructionCache(GetCurrentProcess(), stubs, static_cast<size_t>(t.count) * 128);
        for (int i = 0; i < t.count; ++i) {
            if (!WrapEntry(ti, i, s.mapAudited)) continue;
            void** const pair = reinterpret_cast<void**>(t.at + i * 16);
            if (WritePointer(pair + 1, stubs + i * 128)) ++n;
        }
    }
    return n;
}

bool g_installed = false;
// MapIconKeep's sites: UObject::Rename (its own prologue up to the REN flags / outer / name moves and the null-outer test);
// UpdateOrCreateMapIcon's CreateWidget call (+0x11F: owner rsi, class rbx = [rsi+4E8h], name rdi; the result checked for null);
// the one call of ClearAllMapIcons (in the map widget's NativeDestruct: its return address marks a close).
constexpr char kRenameBytes[] =
    "40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E1 48 81 EC C8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 07 "
    "48 8D 1D ?? ?? ?? ?? 45 8B F1 49 8B F0 4C 8B E2 48 8B F9 4D 85 C0 0F 84";
constexpr char kCreateSite[] = "4C 8B C7 48 8B D3 48 8B CE E8 ?? ?? ?? ?? 33 FF 48 8B D8 48 85 C0 74";
constexpr size_t kCreateSiteAt = 0x116, kCreateCallIn = 9;
constexpr char kIconClassLoad[] = "48 8B 9E E8 04 00 00";
// bit 4's engine sites: UWidget::GetCachedWidget (cmp [rcx+MyGCWidget],0 ... mov rax,[rcx+MyGCWidget+8]); the tail of
// UWidget::TakeWidget_Private (newly created: call [rax+SynchronizeProperties]; call [rax+OnWidgetRebuilt]); SObjectWidget::
// ResetWidget (call [rax+NativeDestruct]; mov dl,1; call [rax+ReleaseSlateResources]; WidgetObject = null)
constexpr char kGetCachedBytes[] =
    "40 53 48 83 EC 20 48 83 B9 ?? ?? 00 00 00 48 8B DA 4C 8B C9 0F 84 ?? ?? ?? ?? 48 8B 81 ?? ?? 00 00 48 85 C0 0F 84";
constexpr char kTakeTailBytes[] = "48 8B 06 48 8B CE FF 90 ?? ?? 00 00 48 8B 06 48 8B CE FF 90 ?? ?? 00 00 48 8B 4D ?? 48 8B 45";
constexpr char kResetBytes[] =
    "48 8B 8B ?? ?? 00 00 48 8B 01 FF 90 ?? ?? 00 00 48 8B 8B ?? ?? 00 00 B2 01 48 8B 01 FF 90 ?? ?? 00 00 48 C7 83 ?? ?? 00 00 00 00 00 00";
// the three offsets, or why not
const char* FindSlateOffsets(const GameModule& game, int* gc, int* sync, int* rebuilt, int* destruct, int* wobj)
{
    const auto g = FindAll(game.text, ParsePattern(kGetCachedBytes));
    if (g.size() != 1) return "UWidget::GetCachedWidget";
    int32_t a, b;
    memcpy(&a, g[0] + 9, 4);
    memcpy(&b, g[0] + 29, 4);
    if (a < 0x40 || a > 0x400 || b != a + 8) return "UWidget::MyGCWidget's offset";
    const auto t = FindAll(game.text, ParsePattern(kTakeTailBytes));
    if (t.size() != 1) return "UWidget::TakeWidget_Private's tail";
    int32_t sy, rb;
    memcpy(&sy, t[0] + 8, 4);
    memcpy(&rb, t[0] + 20, 4);
    const auto r = FindAll(game.text, ParsePattern(kResetBytes));
    if (r.size() != 1) return "SObjectWidget::ResetWidget";
    int32_t de, w1, w2, w3;
    memcpy(&de, r[0] + 12, 4);
    memcpy(&w1, r[0] + 3, 4);
    memcpy(&w2, r[0] + 19, 4);
    memcpy(&w3, r[0] + 37, 4);
    if (w1 != w2 || w1 != w3 || w1 < 0x100 || w1 > 0x800 || (w1 & 7)) return "SObjectWidget::WidgetObject's offset";
    for (const int32_t v : {sy, rb, de})
        if (v < 0x100 || v > 0x800 || (v & 7)) return "a widget vtable slot";
    if (sy == rb || sy == de || rb == de) return "distinct widget vtable slots";
    *gc = a, *sync = sy, *rebuilt = rb, *destruct = de, *wobj = w1;
    return nullptr;
}
// bit 16: the AddChildToCanvas call right after UpdateOrCreateMapIcon's CreateWidget call (between them only the IsA check):
// mov rcx,[rsi+canvas]; mov rdx,rbx; mov [rbp+x],rbx; call AddChildToCanvas
constexpr char kAddCallBytes[] = "48 8B 8E ?? ?? 00 00 48 8B D3 48 89 5D ?? E8";
uint8_t* FindAddCall(const GameModule& game, uint8_t* createSite, int* canvasOff)
{
    if (!createSite) return nullptr;
    const Pattern pat = ParsePattern(kAddCallBytes);
    uint8_t* hit = nullptr;
    for (uint8_t* p = createSite + 5; p < createSite + 0x80; ++p)
        if (game.text.Contains(p + 20) && MatchesAt(p, pat)) {
            if (hit) return nullptr;  // two: not the code we know
            hit = p;
        }
    if (!hit) return nullptr;
    int32_t c;
    memcpy(&c, hit + 3, 4);
    if (c != 0x4D0) return nullptr;  // the canvas the hand-out's Slate check reads (and the lab verify)
    *canvasOff = c;
    return hit + 14;
}
std::atomic<bool> g_keepWanted{false};
uint8_t* g_keepSingle = nullptr;  // UpdateOrCreateMapIcon, taken before the call sites are written
const char* FindKeep(const GameModule& game, const Sites& s, uint8_t** rename, uint8_t** site, uint8_t** destructRet)
{
    const auto rn = FindAll(game.text, ParsePattern(kRenameBytes));
    if (rn.size() != 1) return "UObject::Rename";
    *rename = rn[0];
    // UpdateOrCreateMapIcon: read before InstallOn redirects that call to its notification stub (k1, 12-10: read after it,
    // the search looked at the stub and the key was not installed)
    uint8_t* const single = g_keepSingle ? g_keepSingle : s.calls[0] ? RipTarget(s.calls[0], 1, 5) : nullptr;
    if (!single || !game.text.Contains(single + kCreateSiteAt + 0x20) || !MatchesAt(single + kCreateSiteAt, ParsePattern(kCreateSite)))
        return "UpdateOrCreateMapIcon's CreateWidget call";
    bool cls = false;
    const auto load = ParsePattern(kIconClassLoad);
    for (uint8_t* q = single; q < single + kCreateSiteAt && !cls; ++q) cls = MatchesAt(q, load);
    if (!cls) return "UpdateOrCreateMapIcon's icon class load (+0x4E8)";
    *site = single + kCreateSiteAt + kCreateCallIn;
    if (!game.text.Contains(RipTarget(*site, 1, 5))) return "CreateWidget";
    int n = 0;
    for (uint8_t* q = game.text.begin; q + 5 <= game.text.end; ++q)
        if (*q == 0xE8 && RipTarget(q, 1, 5) == s.clear) {
            *destructRet = q + 5;
            ++n;
        }
    return n == 1 ? nullptr : "the one call of ClearAllMapIcons";
}
void InstallKeep(const GameModule& game, const Sites& s)
{
    if (!g_keepWanted.load()) return;
    uint8_t *rename = nullptr, *site = nullptr, *ret = nullptr;
    if (const char* miss = FindKeep(game, s, &rename, &site, &ret)) {
        Log("[mapkeep] MapIconKeep: %s not found: not installed", miss);
        return;
    }
    g_objArray = FindObjectArrayFromDtor();
    uint8_t* const stub = AllocNearGame(64);
    if (!g_objArray || !stub) {
        Log("[mapkeep] MapIconKeep: %s: not installed", g_objArray ? "no memory near the game's code" : "GUObjectArray not found");
        return;
    }
    BuildAbsJmp(stub, reinterpret_cast<const void*>(&CreateIconHook));
    DWORD old;
    VirtualProtect(stub, 64, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), stub, 64);
    g_rename = reinterpret_cast<RenameFn>(rename);
    g_origCreate = reinterpret_cast<CreateFn>(RipTarget(site, 1, 5));
    g_destructRet = ret;
    g_realLoop = g_origLoop;
    g_origLoop = &KeepLoop;
    if (!PatchCall(site, stub)) {
        g_origLoop = g_realLoop;
        Log("[mapkeep] MapIconKeep: the CreateWidget call could not be written: not installed");
        return;
    }
    g_keepReady = true;
    Log("[mapkeep] MapIconKeep installed: Rename exe+0x%llX, CreateWidget call exe+0x%llX, close return exe+0x%llX",
        static_cast<unsigned long long>(rename - game.base), static_cast<unsigned long long>(site - game.base),
        static_cast<unsigned long long>(ret - game.base));
    int gc = 0, sy = 0, rb = 0, de = 0, wo = 0;
    if (const char* miss = FindSlateOffsets(game, &gc, &sy, &rb, &de, &wo)) {
        Log("[mapkeep] MapIconKeep: %s not found: kept icons keep no Slate tree (each gets a new one, as stock)", miss);
    } else if (!g_processEvent) {
        Log("[mapkeep] MapIconKeep: ProcessEvent not found: kept icons keep no Slate tree (each gets a new one, as stock)");
    } else {
        g_gcWidgetOff = gc, g_vtSync = sy, g_vtRebuilt = rb, g_vtDestruct = de, g_wobjOff = wo;
        g_slateReady = true;
        int co = 0;
        uint8_t* const add = FindAddCall(game, site, &co);
        uint8_t* const stub2 = add ? AllocNearGame(64) : nullptr;
        if (add && stub2 && add[0] == 0xE8) {
            BuildAbsJmp(stub2, reinterpret_cast<const void*>(&AddIconHook));
            DWORD o2;
            VirtualProtect(stub2, 64, PAGE_EXECUTE_READ, &o2);
            FlushInstructionCache(GetCurrentProcess(), stub2, 64);
            g_origAdd = reinterpret_cast<AddFn>(RipTarget(add, 1, 5));
            g_canvasOff = co;
            g_addReady = PatchCall(add, stub2);
        }
        if (!g_addReady)
            Log("[mapkeep] MapIconKeep: the map's AddChildToCanvas call not found: kept icons keep no Slate tree (each gets a new one, as stock)");
        else Log("[mapkeep] MapIconKeep: kept icons keep their Slate tree (rebuild replayed after the canvas add exe+0x%llX)",
                 static_cast<unsigned long long>(add - game.base));
        if (g_addReady) Log("[mapkeep] MapIconKeep Slate offsets: MyGCWidget +0x%X, vtable SynchronizeProperties +0x%X, OnWidgetRebuilt "
            "+0x%X, NativeDestruct +0x%X", gc, sy, rb, de);
    }
}
bool InstallOn(const GameModule& game, const Sites& s)
{
    constexpr size_t kSlot = 192;
    constexpr size_t kN = 3 + kNumEntries + 2;
    uint8_t* const region = AllocNearGame(kN * kSlot);
    if (!region) {
        Log("[mapspread] MapPopupSpread: no memory near the game's code: not installed");
        return false;
    }
    g_keepSingle = s.calls[0] ? RipTarget(s.calls[0], 1, 5) : nullptr;  // MapIconKeep: before the call is redirected
    g_free = reinterpret_cast<FreeFn>(s.free);
    g_copyEntry = reinterpret_cast<CopyFn>(s.copy);
    g_rehash = reinterpret_cast<RehashFn>(s.rehash);
    g_fname = reinterpret_cast<FNameFn>(s.fname);
    g_processEvent = s.pe;
    g_peSlotOff = s.peSlot;
    g_thunkReturn = s.thunkReturn;
    // build every stub first, then make the region executable, then patch
    uint8_t* const loopS = region;
    uint8_t* const sizeS = region + kSlot;
    uint8_t* const clearS = region + 2 * kSlot;
    BuildTrampoline(loopS, s.loop, kLoopCopy);
    BuildAbsJmp(loopS + 64, reinterpret_cast<const void*>(&LoopHook));
    BuildTrampoline(sizeS, s.size, kSizeCopy);
    BuildAbsJmp(sizeS + 64, reinterpret_cast<const void*>(&SizeHook));
    BuildTrampoline(clearS, s.clear, kClearCopy);
    BuildAbsJmp(clearS + 64, reinterpret_cast<const void*>(&ClearHook));
    for (int i = 0; i < kNumEntries; ++i) {
        uint8_t* const p = region + (3 + i) * kSlot;
        BuildTrampoline(p, s.entries[i], kEntries[i].copy);
        BuildNotifyStub(p + 48, kEntries[i].id, p);
    }
    const int callIds[2] = {9, 8};
    for (int c = 0; c < 2; ++c) BuildNotifyStub(region + (3 + kNumEntries + c) * kSlot, callIds[c], RipTarget(s.calls[c], 1, 5));
    DWORD old;
    VirtualProtect(region, kN * kSlot, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, kN * kSlot);
    g_origLoop = reinterpret_cast<LoopFn>(loopS);
    g_origSize = reinterpret_cast<SizeFn>(sizeS);
    g_origClear = reinterpret_cast<ClearFn>(clearS);
    int ok = 0;
    ok += PatchJmp(s.loop, kLoopCopy, loopS + 64);
    ok += PatchJmp(s.size, kSizeCopy, sizeS + 64);
    ok += PatchJmp(s.clear, kClearCopy, clearS + 64);
    for (int i = 0; i < kNumEntries; ++i) ok += PatchJmp(s.entries[i], kEntries[i].copy, region + (3 + i) * kSlot + 48);
    for (int c = 0; c < 2; ++c) ok += PatchCall(s.calls[c], region + (3 + kNumEntries + c) * kSlot);
    const int tabled = PatchTables(s);
    const int tableTotal = WrappedCount(s);
    if (ok != static_cast<int>(kN) || tabled != tableTotal) {
        // A part could not be written: never keep or hold anything (the hooks that are in pass straight through in mode 0).
        Log("[mapspread] MapPopupSpread: %d of %zu code sites, %d of %d native-table entries written: switched off", ok, kN, tabled,
            tableTotal);
        g_installed = true;
        g_mode = 0;
        return false;
    }
    g_installed = true;
    InstallKeep(game, s);
    int mapWrapped = 0;
    for (int i = 0; i < s.tables[0].count; ++i) mapWrapped += WrapEntry(0, i, s.mapAudited);
    Log("[mapspread] MapPopupSpread installed: UpdateOrCreateMapIcons exe+0x%llX, ClearAllMapIcons exe+0x%llX, %zu code sites, "
        "native-table entries wrapped: map widget %d of %d (%s), icon filter %d, icon %d",
        static_cast<unsigned long long>(s.loop - game.base), static_cast<unsigned long long>(s.clear - game.base), kN, mapWrapped,
        s.tables[0].count,
        s.mapAudited ? "the natives that touch icons; loads, unloads and getters of the local map left as they are"
                     : "all: not the audited table",
        s.tables[1].count, s.tables[2].count);
    return true;
}
bool g_offForGood = false;  // installed but switched off (a write failed or ProcessEvent's slot did not match)

}  // namespace

// Start-up only (the native tables must be patched before the classes register them). mode 0 = not installed.
bool InstallMapPopupSpread(bool beforeGameCode, int mode, bool pacingHooked)
{
    if (!mode) {
        Log("[mapspread] MapPopupSpread off in OblivionPerfFix.ini (takes a restart to switch on)");
        if (g_keepWanted.load()) Log("[mapkeep] MapIconKeep not installed: it needs MapPopupSpread != 0");
        return false;
    }
    if (!beforeGameCode) { Log("[mapspread] MapPopupSpread: start-up only (loaded late here), not installed"); return false; }
    if (!pacingHooked) { Log("[mapspread] MapPopupSpread: NpcCreationPacing's frame hooks are not installed: not installed"); return false; }
    Sites s;
    if (!Discover(Game(), &s)) {
        Log("[mapspread] MapPopupSpread: %s not found (pattern): not installed", s.missing ? s.missing : "?");
        return false;
    }
    if (!InstallOn(Game(), s)) {
        g_offForGood = true;
        return false;
    }
    SetMapPopupSpread(mode);
    return true;
}

// Monitor thread (live once installed): 0 off, 1 drop, 4 reuse, 5 both. A change takes effect at the next pairing run;
// anything kept or held is run first by the hooks in mode 0 (stock order).
void SetMapPopupSpread(int mode)
{
    if (!g_installed || g_offForGood || g_peFailed) return;
    mode = Clean(mode);
    const int was = g_mode.exchange(mode, std::memory_order_relaxed);
    if (was != mode)
        Log("[mapspread] MapPopupSpread=%d (drop %s, reuse %s, once %s)", mode, (mode & 1) ? "on" : "off", (mode & 4) ? "on" : "off",
            (mode & 20) == 20 ? "on" : (mode & 16) ? "needs reuse (4)" : "off");
}

// MapIconKeep's internal mode from the ini value. Public: 0 off, any other value = 21 (keep + the kept icons keep their Slate
// tree + its rebuild after the canvas add). Lab: the same 1 = 21; other values are the bits (2 verify, 3 = step 1 alone, 4 Slate,
// 8 one Blueprint dump, masked out here); 16 is implied by 4 (no replay at the hand-out any more)
int MapIconKeepMode(int raw)
{
    return raw ? 21 : 0;
}

// MapIconKeep: installed at start-up only when != 0 (with MapPopupSpread), then live; the monitor calls this about once a second.
// A change is applied at the next frame end (KeepFrameEnd).
void SetMapIconKeep(int raw)
{
    const int mode = MapIconKeepMode(raw);
    if (!g_installed) g_keepWanted.store(KeepOn(mode));
    if (g_keepReady && KeepOn(mode) && !g_kpool.load() && g_kpoolTries < 5) {
        const uint8_t* const pool = FindFNamePool(Game());  // core/mem.cpp: the shared scan (S-103)
        ++g_kpoolTries;
        g_kpool.store(pool, std::memory_order_release);
        if (pool) Log("[mapkeep] FName pool at exe+0x%X", static_cast<unsigned>(pool - Game().base));
        else if (g_kpoolTries < 5) Log("[mapkeep] FName pool not found (try %d of 5): map icons are not kept yet", g_kpoolTries);
        else Log("[mapkeep] FName pool not found (5 tries): MapIconKeep stays off");
    }
    static int last = 0;
    if (mode == last) return;
    last = mode;
    g_keepWant.store(mode, std::memory_order_relaxed);
    Log("[mapkeep] MapIconKeep %d (mode %d, from the next frame end)%s", raw, mode,
        g_installed && !g_keepReady && KeepOn(mode) ? " (not installed: takes a restart)"
        : g_keepReady && (mode & 4) && !(g_slateReady && g_addReady) ? " (kept icons keep no Slate tree: not found at start-up)"
                                                                      : "");
}
void SetMapOnceShapeGuard(int on)
{
    (void)on;
}
void SetMapOnceQuiet(int mask)
{
    (void)mask;
}

// NpcCreationPacing's FrameRun (game thread): begin = its main pairing run starts (kept work allowed), end = it ended:
// everything kept runs now, before the actor tick.
void MapPopupSpreadPairing(bool begin)
{
    if (!g_installed) return;
    if (begin) {
        g_runMode = g_mode.load(std::memory_order_relaxed);  // one mode for the whole run
        g_window = true;
        MS_EV("win begin");
        return;
    }
    MS_EV("win end pend %d held %d", g_numPend, ClearHeld());
    g_window = false;
    RunHeldClears();
    if (g_numPend) FlushAll();
}

// Post-actor tick and the next frame's start: kept work should never get here.
void MapPopupSpreadPostTick()
{
    if (!g_installed) return;
    RunHeldClears();
    if (!g_numPend) return;
    g_st.late += static_cast<uint64_t>(g_numPend);
    FlushAll();
}

void MapPopupSpreadFrameEnd(uint64_t frame)
{
    if (!g_installed) return;
    g_frame = frame;
    KeepFrameEnd();
    RunHeldClears();
    if (g_numPend) {
        g_st.late += static_cast<uint64_t>(g_numPend);
        FlushAll();
    }
}

void LogMapPopupSpreadStats()
{
    static uint64_t keepLogged = 0;  // rev P-3: the [mapkeep] lines only when something changed
    const uint64_t keepSum = g_ks.closes + g_ks.handed + g_ks.dropped + g_ks.slateReleased + g_ks.slatePinned;
    const bool keepNew = keepSum != keepLogged;
    keepLogged = keepSum;
    if (keepNew && (g_ks.closes || g_ks.handed))
        Log("[mapkeep] map closes %llu: icons kept %llu, not kept %llu, handed out %llu, dropped %llu, rename failed %llu, name taken "
            "%llu, fields reset %llu, no template %llu, holder refused %llu; %d kept now",
            g_ks.closes, g_ks.kept, g_ks.notKept, g_ks.handed, g_ks.dropped, g_ks.renameFail, g_ks.nameDiff, g_ks.reset, g_ks.noTemplate,
            g_ks.holderBad, g_numKept);
    if (keepNew && (g_ks.slatePinned || g_ks.slateReplays || g_ks.slateReleased))
        Log("[mapkeep] kept Slate trees: held at close %llu, not held: hovered %llu, focused %llu, pressed %llu, bindings %llu, other "
            "%llu; rebuilt after the canvas add %llu (late %llu), cache hits %llu, misses %llu; released %llu (%d waiting); no canvas "
            "Slate at the hand-out %llu, stale freed %llu",
            g_ks.slatePinned, g_ks.slateNoHover, g_ks.slateNoFocus, g_ks.slateNoPress, g_ks.slateNoBind, g_ks.slateNoOther,
            g_ks.slateAfterAdd, g_ks.slateLateBuild, g_ks.slateHit, g_ks.slateMiss, g_ks.slateReleased, g_numRel, g_ks.slateNoCanvas,
            g_ks.slateStaleFreed);
    if (!g_installed || !(g_st.kept | g_st.notKept | g_rs.held)) return;
    static uint64_t logged = ~0ull;
    const uint64_t n = g_st.kept + g_st.notKept + g_rs.held;
    if (n == logged) return;
    logged = n;
    Log("[mapspread] MapPopupSpread mode %d (since start): lists kept %llu, dropped %llu (%llu icons never built), run later %llu "
        "(%llu icons, %.1f ms), not kept %llu, size passes kept %llu (zoom restored %llu), late %llu; reuse: clears held %llu, "
        "lists reused %llu (%llu icons), held clears run %llu; not reused: count %llu, holes %llu, entry differs %llu, map kind "
        "%llu, discovery %llu, guards %llu, Properties not matching %llu; once: quiet reads %llu, null hover events %llu",
        g_mode.load(), static_cast<unsigned long long>(g_st.kept), static_cast<unsigned long long>(g_st.dropped),
        static_cast<unsigned long long>(g_st.droppedEntries), static_cast<unsigned long long>(g_st.flushed),
        static_cast<unsigned long long>(g_st.flushedEntries), g_st.flushUs / 1000.0, static_cast<unsigned long long>(g_st.notKept),
        static_cast<unsigned long long>(g_st.sizeKept), static_cast<unsigned long long>(g_st.sizeZoomRestored),
        static_cast<unsigned long long>(g_st.late), static_cast<unsigned long long>(g_rs.held),
        static_cast<unsigned long long>(g_rs.reused), static_cast<unsigned long long>(g_rs.reusedEntries),
        static_cast<unsigned long long>(g_rs.heldRun), static_cast<unsigned long long>(g_rs.fbCount),
        static_cast<unsigned long long>(g_rs.fbHole), static_cast<unsigned long long>(g_rs.fbEntry),
        static_cast<unsigned long long>(g_rs.fbFlag), static_cast<unsigned long long>(g_rs.fbDiscover),
        static_cast<unsigned long long>(g_rs.fbGuard), static_cast<unsigned long long>(g_rs.propMismatch),
        static_cast<unsigned long long>(g_rs.onceQuiet), static_cast<unsigned long long>(g_rs.onceHoverNull));
}

// ---- self-test ----
// Discovery on a module image (no writes): sites found, the three native tables' entry counts, the ProcessEvent slot offset.
const char* MapSpreadTestDiscover(const GameModule& game, MapSpreadFound* out)
{
    Sites s;
    const bool ok = Discover(game, &s);
    if (out) {
        for (int i = 0; i < 3; ++i) out->tableCounts[i] = s.tables[i].count;
        out->loop = s.loop;
        out->clear = s.clear;
        out->size = s.size;
        out->hover = s.entries[0];
        out->copy = s.copy;
        out->rehash = s.rehash;
        out->free = s.free;
        out->thunkReturn = s.thunkReturn;
        out->peSlot = s.peSlot;
        out->filterTable = s.tables[1].at;
        out->iconTable = s.tables[2].at;
        out->mapTable = s.tables[0].at;
        out->mapAudited = s.mapAudited;
        for (int t = 0; t < 3; ++t)
            for (int i = 0; i < 256; ++i) out->wrapped[t][i] = i < s.tables[t].count && WrapEntry(t, i, s.mapAudited);
        // the same sites InstallOn writes: 3 detours + kNumEntries readers (inline E9) and 2 call sites
        out->inlinePatches = 3 + kNumEntries;
        out->codeSites = 3 + kNumEntries + 2;
        static_assert(3 + kNumEntries <= 16, "inlineAt has room for every inline patch");
        out->inlineAt[0] = s.loop;
        out->inlineAt[1] = s.size;
        out->inlineAt[2] = s.clear;
        for (int i = 0; i < kNumEntries; ++i) out->inlineAt[3 + i] = s.entries[i];
        out->iconsThunk = s.tables[0].count ? ThunkIn(s.tables[0], "UpdateOrCreateMapIcons") : nullptr;
    }
    return ok ? nullptr : (s.missing ? s.missing : "?");
}

namespace {
int t_loops = 0, t_sizes = 0, t_frees = 0, t_loopN = 0, t_lastType1 = 0;
uint8_t* t_lastData = nullptr;
float t_zoomSeen = 0;
void FakeLoop(uint8_t* self, TArr* arr, uint8_t)
{
    ++t_loops;
    t_loopN = arr->num;
    t_lastData = arr->data;
    t_lastType1 = arr->num > 1 ? arr->data[0x50 + 0x30] : 0;
    (void)self;
}
void FakeSize(uint8_t* self)
{
    ++t_sizes;
    memcpy(&t_zoomSeen, self + kOffZoom, 4);
}
void FakeFree(void*) { ++t_frees; }
int t_clears = 0;
void FakeClear(uint8_t*) { ++t_clears; }
int t_rehash = 0;
void FakeRehash(void*) { ++t_rehash; }
int t_copies = 0;
void* FakeCopy(void* dst, const void* src)
{
    ++t_copies;
    memcpy(dst, src, 0x50);
    return dst;
}
}  // namespace

// Runs the keep / drop / flush / reuse state machine with fakes for the game's functions on a fake map widget; returns a bit
// per failed check (0 = all passed).
int MapSpreadTestLogic()
{
    int fail = 0, bit = 1;
    auto check = [&](bool c) {
        if (!c) fail |= bit;
        bit <<= 1;
    };
    const LoopFn sl = g_origLoop;
    const SizeFn ss = g_origSize;
    const FreeFn sf = g_free;
    const CopyFn sc = g_copyEntry;
    const ClearFn scl = g_origClear;
    const RehashFn sr = g_rehash;
    const int sm = g_mode.load();
    const bool si = g_installed;
    g_origClear = &FakeClear;
    g_origLoop = &FakeLoop;
    g_origSize = &FakeSize;
    g_free = &FakeFree;
    g_copyEntry = &FakeCopy;
    g_rehash = &FakeRehash;
    g_testGt = true;
    g_testAnyCaller = true;
    g_installed = true;
    alignas(16) static uint8_t self[0x700];
    memset(self, 0, sizeof self);
    alignas(16) static uint8_t elems[3 * 0x50];
    memset(elems, 0, sizeof elems);
    static uint8_t str[16];
    for (int i = 0; i < 3; ++i) {
        void* sp = str;
        memcpy(elems + i * 0x50 + 0x40, &sp, 8);
        elems[i * 0x50 + 0x30] = static_cast<uint8_t>(i + 1);
    }
    TArr bp{elems, 3, 3};  // Blueprint's own array: must stay untouched
    auto untouched = [&] { return bp.data == elems && bp.num == 3 && elems[0x30] == 1 && elems[0x50 + 0x30] == 2; };
    const float z1 = 1.5f, z2 = 2.5f;
    // 1: keep a copy, size kept, clear drops: nothing created, the copy destroyed (3 strings), Blueprint's array untouched
    g_mode.store(1);
    MapPopupSpreadPairing(true);
    t_loops = t_sizes = t_frees = t_copies = 0;
    LoopHook(self, &bp, 0);
    check(t_loops == 0 && t_copies == 3 && g_numPend == 1 && untouched());
    memcpy(self + kOffZoom, &z1, 4);
    SizeHook(self);
    check(t_sizes == 0 && g_pend[0].size);
    t_clears = 0;
    ClearHook(self);
    check(g_numPend == 0 && t_frees == 3 && t_loops == 0 && t_clears == 1 && untouched());
    // 2: keep, size kept, the pairing end runs both in order on the copy (same values) with the zoom of then
    t_loops = t_sizes = t_frees = 0;
    LoopHook(self, &bp, 0);
    SizeHook(self);
    memcpy(self + kOffZoom, &z2, 4);
    MapPopupSpreadPairing(false);
    check(t_loops == 1 && t_loopN == 3 && t_lastData != elems && t_lastType1 == 2 && t_sizes == 1 && t_zoomSeen == z1 && t_frees == 3);
    float back;
    memcpy(&back, self + kOffZoom, 4);
    check(back == z2 && g_numPend == 0 && untouched());
    // 3: a reader (hover finder, id 2) flushes
    MapPopupSpreadPairing(true);
    t_loops = t_frees = 0;
    LoopHook(self, &bp, 0);
    PreCall(self, 2, nullptr);
    check(t_loops == 1 && g_numPend == 0 && t_frees == 3);
    // 4: outside the pairing run nothing is kept: the game's call on Blueprint's array
    MapPopupSpreadPairing(false);
    t_loops = t_frees = t_copies = 0;
    LoopHook(self, &bp, 0);
    check(t_loops == 1 && t_lastData == elems && t_copies == 0 && g_numPend == 0);
    // 5: mode 0: stock
    g_mode.store(0);
    MapPopupSpreadPairing(true);
    t_loops = 0;
    LoopHook(self, &bp, 0);
    check(t_loops == 1 && t_lastData == elems && g_numPend == 0);
    // 6: two lists in a row without a clear: the first runs before the second is kept (a new run latches mode 1)
    g_mode.store(1);
    MapPopupSpreadPairing(false);
    MapPopupSpreadPairing(true);
    t_loops = t_frees = 0;
    LoopHook(self, &bp, 0);
    LoopHook(self, &bp, 0);
    check(t_loops == 1 && g_numPend == 1 && t_frees == 3);
    MapPopupSpreadPairing(false);
    check(t_loops == 2 && g_numPend == 0 && t_frees == 6 && untouched());
    // 7: the mode is latched for the pairing run: switched off mid-run, the kept list still runs (once) at the run's end
    g_mode.store(1);
    MapPopupSpreadPairing(true);
    t_loops = 0;
    LoopHook(self, &bp, 0);
    g_mode.store(0);
    LoopHook(self, &bp, 0);  // still mode 1 for this run: the first list runs, the second is kept
    MapPopupSpreadPairing(false);
    check(t_loops == 2 && g_numPend == 0 && untouched());
    // 8: reuse: a list equal to the icons but for IconAddress; an icon whose Properties are not a copy of its key -> no write at
    // all (pass 1 fails); then with both copies -> every entry replaced (icon Properties + key) and the set rehashed
    alignas(16) static uint8_t map[0x1000], icons[2][0x900], keys[2 * 0x60], list[2 * 0x50];
    static const wchar_t oldAddr[] = L"0x1", newAddr[] = L"0x2";
    static uint8_t mapCls[0x40], iconCls[0x40];
    auto buildMap = [&] {
        memset(map, 0, sizeof map);
        memset(icons, 0, sizeof icons);
        memset(keys, 0, sizeof keys);
        memset(list, 0, sizeof list);
        const void* p;
        p = mapCls;
        memcpy(map + kObjClass, &p, 8);
        p = keys;
        memcpy(map + kOffMap, &p, 8);
        const int two = 2, three = 3, all = 0x7FFF;
        memcpy(map + kOffMap + 8, &two, 4);      // Num
        memcpy(map + kOffMap + 0x10, &three, 4); // allocation bits 0, 1
        memcpy(map + kOffMap + 0x28, &two, 4);   // NumBits
        (void)all;
        for (int i = 0; i < 2; ++i) {
            uint8_t* const k = keys + i * 0x60;
            const double pos[2] = {100.0 * (i + 1), 50.0};
            memcpy(k, pos, 16);
            k[0x30] = 3;
            p = oldAddr;
            memcpy(k + 0x40, &p, 8);
            const int len = 4;
            memcpy(k + 0x48, &len, 4);
            p = icons[i];
            memcpy(k + 0x50, &p, 8);
            p = iconCls;
            memcpy(icons[i] + kObjClass, &p, 8);
            memcpy(list + i * 0x50, k, 0x50);
            p = newAddr;
            memcpy(list + i * 0x50 + 0x40, &p, 8);
        }
    };
    const OffCache savedProp[4] = {g_propCache[0], g_propCache[1], g_propCache[2], g_propCache[3]};
    const OffCache savedPlayer[4] = {g_playerCache[0], g_playerCache[1], g_playerCache[2], g_playerCache[3]};
    {
        buildMap();
        memcpy(icons[0] + 0x3A8, keys, 0x50);  // icon 1 has no copy of its key
        memset(g_propCache, 0, sizeof g_propCache);
        memset(g_playerCache, 0, sizeof g_playerCache);
        TArr l{list, 2, 2};
        t_copies = t_frees = t_rehash = 0;
        check(!TryReuse(map, &l) && t_copies == 0 && t_frees == 0 && t_rehash == 0);
        memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
        t_copies = t_frees = t_rehash = 0;
        const bool ok = TryReuse(map, &l);
        const wchar_t* got = nullptr;
        memcpy(&got, icons[1] + 0x3A8 + 0x40, 8);
        const wchar_t* gotKey = nullptr;
        memcpy(&gotKey, keys + 0x40, 8);
        check(ok && t_copies == 4 && t_frees == 4 && t_rehash == 1 && got == newAddr && gotKey == newAddr);
    }
    // 9: reuse through the hooks: built with flag 1 (local map), clear held in the next run, the same list -> reused (no clear,
    // no create); then built with flag 1 and the next list comes with flag 0 (world map, M-S1) -> the held clear runs, rebuilt
    {
        buildMap();
        memcpy(icons[0] + 0x3A8, keys, 0x50);
        memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
        memset(g_propCache, 0, sizeof g_propCache);
        TArr l{list, 2, 2};
        g_numWs = 0;
        g_mode.store(4);
        MapPopupSpreadPairing(true);
        MarkBuilt(map, 1);           // as after a stock build with !IsWorldMap = 1
        t_clears = t_loops = t_rehash = 0;
        ClearHook(map);              // held
        LoopHook(map, &l, 1);        // equal list, same flag -> reused
        MapPopupSpreadPairing(false);
        check(t_clears == 0 && t_loops == 0 && t_rehash == 1 && g_rs.reused >= 1);
        buildMap();
        memcpy(icons[0] + 0x3A8, keys, 0x50);
        memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
        const uint64_t fb = g_rs.fbFlag;
        MapPopupSpreadPairing(true);
        MarkBuilt(map, 1);
        t_clears = t_loops = t_rehash = 0;
        ClearHook(map);              // held
        LoopHook(map, &l, 0);        // equal list, the other map kind -> the held clear runs, then the list is built
        MapPopupSpreadPairing(false);
        check(t_clears == 1 && t_loops == 1 && t_rehash == 0 && g_rs.fbFlag == fb + 1);
        // 10: a non-quiet event (an unknown native, id 150) between the build and the next clear: no hold
        MapPopupSpreadPairing(true);
        MarkBuilt(map, 1);
        PreCall(map, 150, nullptr);
        t_clears = 0;
        ClearHook(map);
        check(t_clears == 1);
        MapPopupSpreadPairing(false);
        // 14 (maponce): a once-quiet reader (GetPlayerPosition, id 6) in a frame between the build and the clear: mode 4 does
        // not hold (as before), mode 20 holds and reuses; a reader that is not in the set (UpdatePlayerMarkerPosition, id 7) still
        // disturbs in mode 20; a quiet reader while a clear is held runs the held clear first (it would see no icons in stock)
        for (const int m : {4, 20}) {
            buildMap();
            memcpy(icons[0] + 0x3A8, keys, 0x50);
            memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
            g_mode.store(m);
            MapPopupSpreadPairing(true);
            MarkBuilt(map, 1);
            MapPopupSpreadPairing(false);
            PreCall(map, 6, nullptr);  // the frame between
            MapPopupSpreadPairing(true);
            t_clears = t_loops = t_rehash = 0;
            ClearHook(map);
            LoopHook(map, &l, 1);
            MapPopupSpreadPairing(false);
            check(m == 4 ? (t_clears == 1 && t_loops == 1 && t_rehash == 0) : (t_clears == 0 && t_loops == 0 && t_rehash == 1));
        }
        {
            buildMap();
            memcpy(icons[0] + 0x3A8, keys, 0x50);
            memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
            g_mode.store(20);
            MapPopupSpreadPairing(true);
            MarkBuilt(map, 1);
            MapPopupSpreadPairing(false);
            PreCall(map, 7, nullptr);  // UpdatePlayerMarkerPosition: not in the set
            MapPopupSpreadPairing(true);
            t_clears = t_loops = 0;
            ClearHook(map);
            LoopHook(map, &l, 1);
            MapPopupSpreadPairing(false);
            const bool hoverDisturbs = t_clears == 1 && t_loops == 1;
            MapPopupSpreadPairing(true);
            MarkBuilt(map, 1);
            t_clears = 0;
            ClearHook(map);            // held
            PreCall(map, 6, nullptr);  // a quiet reader while the clear is held: the clear runs first
            const bool heldRan = t_clears == 1;
            MapPopupSpreadPairing(false);
            check(hoverDisturbs && heldRan && OnceQuietId(2) && OnceQuietId(6) && OnceQuietId(10) && !OnceQuietId(7) &&
                  !OnceQuietId(150));
        }
        // 15 (maponce): per widget in mode 20: a non-quiet native of another map widget (id 150 inside the map table) leaves this
        // widget clean (held + reused); an icon or filter native (id 170, past the map table) disturbs every widget, as before
        {
            const int savedEnd = g_mapIdEnd;
            g_mapIdEnd = 165;
            alignas(16) static uint8_t other[0x700];
            memset(other, 0, sizeof other);
            int got[2] = {0, 0};
            for (int k = 0; k < 2; ++k) {
                buildMap();
                memcpy(icons[0] + 0x3A8, keys, 0x50);
                memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
                g_numWs = 0;
                g_mode.store(20);
                MapPopupSpreadPairing(true);
                MarkBuilt(map, 1);
                MarkBuilt(other, 1);
                MapPopupSpreadPairing(false);
                PreCall(other, k == 0 ? 150 : 170, nullptr);
                MapPopupSpreadPairing(true);
                t_clears = t_loops = 0;
                ClearHook(map);
                LoopHook(map, &l, 1);
                MapPopupSpreadPairing(false);
                got[k] = t_clears * 10 + t_loops;
            }
            g_mapIdEnd = savedEnd;
            check(got[0] == 0 && got[1] == 11 && MapWidgetId(2) && MapWidgetId(10) && !MapWidgetId(11) && !MapWidgetId(99));
        }
        // 16 (maponce): a map hover event (OnCursorHoverIcon of WBP_Modern_MapWidget_C, 1 parameter of 8 bytes) with a null icon
        // between the build and the clear keeps the widget clean in mode 20 (held + reused); with an icon it disturbs; mode 4
        // treats it as any event (disturbs); the same name owned by another class, or with another signature, is an ordinary event
        {
            const NameId savedHover0 = g_nameHover[0], savedCls = g_nameMapClass, savedUb = g_nameUbergraph,
                         savedIcon = g_nameIconClass;
            const bool savedShapeLogged = g_hoverShapeLogged;
            g_nameUbergraph = NameId{0x7105, 0};
            g_nameIconClass = NameId{0x7106, 0};
            const int savedNumPe = g_numPe;
            const PeFn savedOrig = g_origPe;
            g_nameHover[0] = NameId{0x7101, 0};
            g_nameMapClass = NameId{0x7102, 0};
            g_numPe = 0;
            g_origPe = [](void*, void*, void*) {};
            alignas(16) static uint8_t fnObj[3][0x100], clsObj[2][0x40];
            memset(fnObj, 0, sizeof fnObj);
            memset(clsObj, 0, sizeof clsObj);
            memcpy(clsObj[0] + kObjName, &g_nameMapClass, sizeof(NameId));
            const NameId otherCls{0x7103, 0};
            memcpy(clsObj[1] + kObjName, &otherCls, sizeof(NameId));
            for (int f = 0; f < 3; ++f) {
                memcpy(fnObj[f] + kObjName, &g_nameHover[0], sizeof(NameId));
                const void* o = clsObj[f == 1 ? 1 : 0];
                memcpy(fnObj[f] + kObjOuter, &o, 8);
                fnObj[f][kFnNumParms] = 1;
                const uint16_t sz = f == 2 ? 16 : 8;
                memcpy(fnObj[f] + kFnParmsSize, &sz, 2);
            }
            // the audited Blueprint shape (S2-2): event script (36 bytes) and the ubergraph's cast at N = 10
            alignas(16) static uint8_t evScript[36], ubScript[120], ubObj[0x100], iconClsObj[0x40];
            static uint8_t paramProp[8], boolProp[8];
            memset(evScript, 0, sizeof evScript);
            memset(ubScript, 0, sizeof ubScript);
            memset(ubObj, 0, sizeof ubObj);
            memset(iconClsObj, 0, sizeof iconClsObj);
            auto putPtr = [](uint8_t* at, const void* v) { memcpy(at, &v, 8); };
            const int nUb = 10;
            evScript[0] = 0x64;
            putPtr(evScript + 1, paramProp);
            evScript[9] = 0x00;
            evScript[18] = 0x46;
            putPtr(evScript + 19, ubObj);
            evScript[27] = 0x1D;
            memcpy(evScript + 28, &nUb, 4);
            evScript[32] = 0x16;
            evScript[33] = 0x04;
            evScript[34] = 0x0B;
            evScript[35] = 0x53;
            ubScript[0] = 0x4C;
            ubScript[5] = 0x4E;
            uint8_t* const cu = ubScript + nUb;
            cu[0] = 0x0F;
            cu[9] = 0x00;
            cu[18] = 0x2E;
            putPtr(cu + 19, iconClsObj);
            cu[27] = 0x00;
            putPtr(cu + 28, paramProp);
            cu[36] = 0x0F;           // Let: its property operand (cu + 37) null, as in the game
            cu[45] = 0x00;
            putPtr(cu + 46, boolProp);  // its destination: the bool PopExecutionFlowIfNot reads
            putPtr(cu + 10, iconClsObj);  // the cast's destination variable (any non-null pointer here)
            cu[54] = 0x38;
            cu[55] = 0x01;
            cu[56] = 0x00;
            putPtr(cu + 57, iconClsObj);
            cu[97] = 0x16;
            cu[65] = 0x4F;
            cu[66] = 0x00;
            putPtr(cu + 67, boolProp);
            cu[75] = 0x45;
            cu[98] = 0x4D;
            memcpy(iconClsObj + kObjName, &g_nameIconClass, sizeof(NameId));
            memcpy(ubObj + kObjName, &g_nameUbergraph, sizeof(NameId));
            putPtr(ubObj + kObjOuter, clsObj[0]);
            putPtr(ubObj + kStructScript, ubScript);
            const int nUbScript = static_cast<int>(sizeof ubScript), nEvScript = 36;
            memcpy(ubObj + kStructScript + 8, &nUbScript, 4);
            for (int f = 0; f < 3; ++f) {
                putPtr(fnObj[f] + kStructScript, evScript);
                memcpy(fnObj[f] + kStructScript + 8, &nEvScript, 4);
            }
            const bool shapeOk = HoverShapeOk(fnObj[0]);
            cu[65] = 0x4E;  // a changed Blueprint (not PopExecutionFlowIfNot): an ordinary event, one log line
            g_hoverShapeLogged = false;
            const bool shapeBad = !HoverShapeOk(fnObj[0]) && KindOf(fnObj[0]) == 4 && g_hoverShapeLogged;
            cu[65] = 0x4F;
            putPtr(cu + 28, boolProp);  // the cast reads another variable than the event's parameter
            const bool srcBad = !HoverShapeOk(fnObj[0]);
            putPtr(cu + 28, paramProp);
            const bool kinds = shapeOk && shapeBad && srcBad && KindOf(fnObj[0]) == 3 && KindOf(fnObj[1]) == 0 &&
                               KindOf(fnObj[2]) == 0;
            void* nullArg[2] = {nullptr, nullptr};
            void* iconArg[2] = {icons[0], nullptr};
            int got[5] = {0, 0, 0, 0, 0};
            for (int k = 0; k < 5; ++k) {  // 0: mode 20 null, 1: mode 20 icon, 2: mode 4 null, 3: mode 20 null, other class,
                                           // 4: mode 20 null, Blueprint not the audited one (kind 4: an ordinary event)
                if (k == 4) {
                    g_numPe = 0;
                    cu[65] = 0x4E;
                }
                buildMap();
                memcpy(icons[0] + 0x3A8, keys, 0x50);
                memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
                g_numWs = 0;
                g_mode.store(k == 2 ? 4 : 20);
                MapPopupSpreadPairing(true);
                MarkBuilt(map, 1);
                MapPopupSpreadPairing(false);
                PeHook(map, fnObj[k == 3 ? 1 : 0], k == 1 ? iconArg : nullArg);
                MapPopupSpreadPairing(true);
                t_clears = t_loops = 0;
                ClearHook(map);
                LoopHook(map, &l, 1);
                MapPopupSpreadPairing(false);
                got[k] = t_clears * 10 + t_loops;
                if (k == 4) cu[65] = 0x4F;
            }
            g_nameHover[0] = savedHover0;
            g_nameMapClass = savedCls;
            g_nameUbergraph = savedUb;
            g_nameIconClass = savedIcon;
            g_hoverShapeLogged = savedShapeLogged;
            g_numPe = savedNumPe;
            g_origPe = savedOrig;
            check(kinds && got[0] == 0 && got[1] == 11 && got[2] == 11 && got[3] == 11 && got[4] == 11 && NullHoverEvent(nullArg) &&
                  !NullHoverEvent(iconArg) && !NullHoverEvent(nullptr));
        }
        // 17 (review maponcerev S2-1): a list kept for a widget, then a non-quiet native (id 7) or event on that widget in the
        // same pairing run: the list is built first and the call is recorded after it, so the next clear + equal list is NOT
        // reused (the call may have changed the icons). Modes 5 (shipped: Disturb) and 21 (once: DisturbOne), native and event.
        {
            const int savedNumPe = g_numPe;
            const PeFn savedOrig = g_origPe;
            g_numPe = 0;
            g_origPe = [](void*, void*, void*) {};
            alignas(16) static uint8_t evFn[0x100];
            memset(evFn, 0, sizeof evFn);
            const NameId evName{0x7104, 0};
            memcpy(evFn + kObjName, &evName, sizeof(NameId));
            void* noArgs[2] = {nullptr, nullptr};
            int got[4] = {0, 0, 0, 0};
            for (int k = 0; k < 4; ++k) {  // 0: mode 5 native, 1: mode 21 native, 2: mode 5 event, 3: mode 21 event
                buildMap();
                memcpy(icons[0] + 0x3A8, keys, 0x50);
                memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
                g_numWs = 0;
                g_mode.store(k & 1 ? 21 : 5);
                MapPopupSpreadPairing(true);
                LoopHook(map, &l, 1);  // kept (drop bit)
                const bool kept = g_numPend == 1;
                if (k < 2) PreCall(map, 7, nullptr);
                else PeHook(map, evFn, noArgs);
                const bool built = g_numPend == 0;
                MapPopupSpreadPairing(false);
                MapPopupSpreadPairing(true);
                t_clears = t_loops = 0;
                ClearHook(map);
                LoopHook(map, &l, 1);
                MapPopupSpreadPairing(false);
                got[k] = kept && built ? t_clears * 10 + t_loops : -1;
            }
            g_numPe = savedNumPe;
            g_origPe = savedOrig;
            check(got[0] == 11 && got[1] == 11 && got[2] == 11 && got[3] == 11);
        }
    }
    // 12: reuse guards: no filter, or a filter showing all (mask 0x7FFF) -> ok, whatever its displayed-icon count (+0x5F0, a
    // count the clear recomputes, not a reuse condition: MS-S1); a filter mask set, or a hovered icon -> no reuse
    {
        buildMap();
        alignas(16) static uint8_t filt[0x700];
        memset(filt, 0, sizeof filt);
        const int all = 0x7FFF, one = 1;
        memcpy(filt + kFilterMask, &all, 4);
        check(ReuseGuards(map));  // no filter
        const void* p = filt;
        memcpy(map + kOffFilter, &p, 8);
        const bool okCleared = ReuseGuards(map);
        const int shown = 2;
        memcpy(filt + kFilterShown, &shown, 4);
        const bool okSecond = ReuseGuards(map);
        memcpy(filt + kFilterMask, &one, 4);
        const bool okMask = ReuseGuards(map);
        memcpy(filt + kFilterMask, &all, 4);
        p = icons[0];
        memcpy(map + kOffHover, &p, 8);
        const bool okHover = ReuseGuards(map);
        check(okCleared && okSecond && !okMask && !okHover);
        memset(map + kOffFilter, 0, 8);
        memset(map + kOffHover, 0, 8);
    }
    // 11: public values keep only the drop and reuse bits
    check(Clean(5) == 5 && Clean(7) == 5 && Clean(2) == 0 && Clean(-1) == 0 && Clean(32) == 0 && Clean(21) == 21 && Clean(16) == 16 &&
          Clean(55) == 21);
    // 13 (mapshrink): the audited map table (same names, same order) wraps only its icon natives; one name different, or one
    // entry more or less, wraps every entry; the icon filter's and icon's tables always wrap every entry
    {
        static const char* fakeNames[kNumMapNatives + 1];
        alignas(16) static uint8_t fakeTable[(kNumMapNatives + 1) * 16];
        for (int i = 0; i < kNumMapNatives; ++i) {
            fakeNames[i] = kMapNatives[i].name;
            memcpy(fakeTable + i * 16, &fakeNames[i], 8);
        }
        NativeTable ft{fakeTable, kNumMapNatives};
        const bool audited = MapTableAudited(ft);
        int wrappedMap = 0;
        for (int i = 0; i < kNumMapNatives; ++i) wrappedMap += WrapEntry(0, i, audited);
        const bool decisionWrapped = WrapEntry(0, 3, audited) && WrapEntry(0, 58, audited) && WrapEntry(0, 61, audited);
        static const char renamed[] = "GetCurrentZoomValue2";
        const char* const keep = fakeNames[5];
        fakeNames[5] = renamed;
        memcpy(fakeTable + 5 * 16, &fakeNames[5], 8);
        const bool renamedAudited = MapTableAudited(ft);
        fakeNames[5] = keep;
        memcpy(fakeTable + 5 * 16, &fakeNames[5], 8);
        const bool shorter = MapTableAudited(NativeTable{fakeTable, kNumMapNatives - 1});
        check(audited && wrappedMap == 28 && decisionWrapped && !renamedAudited && !shorter && WrapEntry(0, 5, false) &&
              WrapEntry(1, 0, true) && WrapEntry(2, 7, true) && !WrapEntry(0, 5, true));
    }
    for (int i = 0; i < 4; ++i) {
        g_propCache[i] = savedProp[i];
        g_playerCache[i] = savedPlayer[i];
    }
    g_origLoop = sl;
    g_origSize = ss;
    g_free = sf;
    g_copyEntry = sc;
    g_origClear = scl;
    g_rehash = sr;
    g_numWs = 0;
    g_numPend = 0;
    g_mode.store(sm);
    g_testGt = false;
    g_testAnyCaller = false;
    g_installed = si;
    g_window = false;
    g_st = Stats{};
    g_rs = ReuseStats{};
    return fail;
}

// ---- MapIconKeep self-test ----
namespace {
int t_kcreates = 0, t_krenames = 0;
bool t_ktaken = false;
uint8_t t_kfresh[4][0x100];
uint32_t t_kfade = 0;
uint32_t FakeFade(bool* hooked)
{
    if (hooked) *hooked = true;
    return t_kfade;
}
bool t_kfail = false;
bool FakeRename(void* obj, const wchar_t*, void* outer, uint32_t)
{
    ++t_krenames;
    if (t_kfail) return false;
    if (outer) memcpy(static_cast<uint8_t*>(obj) + kObjOuter, &outer, 8);
    if (t_ktaken || !outer) ++*reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(obj) + kObjName + 4);  // a unique name
    return true;
}
void* t_kcls = nullptr;
void* FakeCreate(void*, void* cls, uint64_t name)
{
    uint8_t* const o = t_kfresh[t_kcreates++ & 3];
    memset(o, 0, 0x100);
    memcpy(o + kObjClass, &cls, 8);
    memcpy(o + kObjName, &name, 8);
    return o;
}
uint64_t t_kwant[4];
int t_knwant = 0;
void* t_kgot[4];
bool t_kintoSet = false;  // the build puts its icons into the map's set (mode 2's fresh build is read from it)
// bit 4 fakes: a reference controller {vtable, shared, weak} per icon, its SObjectWidget pointer at +0xA0 / controller +0xA8
struct FakeCtrl {
    void** vt;
    int32_t shared, weak;
};
int t_kdestroyed = 0, t_kdeleted = 0, t_kreplays = 0;
void FakeDestroy(uint8_t*) { ++t_kdestroyed; }
void FakeDelete(uint8_t*, uint32_t) { ++t_kdeleted; }
void* t_kvt[2] = {reinterpret_cast<void*>(&FakeDestroy), reinterpret_cast<void*>(&FakeDelete)};
FakeCtrl t_kctrl[8];
uint8_t t_kslate[8][16];
void* t_knoSlate = nullptr;  // SlateWhyNot says "hovered" for this icon
int FakeWhy(void* icon) { return icon == t_knoSlate ? kSlateHover : kSlateOk; }
int t_kadds = 0, t_kreplayAfterAdd = 0;
void FakeReplay(void*)
{
    ++t_kreplays;
    if (t_kadds) ++t_kreplayAfterAdd;
}
bool t_kcanvasAdd = false;  // the build's canvas add takes a reference to a handed-out icon's cached Slate
bool t_kcallAdd = false;    // bit 16: the build calls the add hook after each create
void* FakeAdd(void*, void*)
{
    ++t_kadds;
    return nullptr;
}
void FakeBuild(uint8_t* self, TArr*, uint8_t)
{
    for (int i = 0; i < t_knwant; ++i) {
        t_kgot[i] = CreateIconHook(self, PtrField(self, 0x4E8), t_kwant[i]);
        if (t_kcanvasAdd && t_kgot[i])
            if (FakeCtrl* const c = *reinterpret_cast<FakeCtrl**>(static_cast<uint8_t*>(t_kgot[i]) + 0xA8)) ++c->shared;
        if (t_kcallAdd) AddIconHook(nullptr, t_kgot[i]);
        if (t_kintoSet) memcpy(*reinterpret_cast<uint8_t**>(self + kOffMap) + i * 0x60 + 0x50, &t_kgot[i], 8);
    }
}
}  // namespace

const char* MapIconKeepTestFind(const GameModule& game, uint8_t** rename, uint8_t** site, uint8_t** destructRet)
{
    Sites s;
    if (!Discover(game, &s)) return s.missing ? s.missing : "MapPopupSpread's sites";
    return FindKeep(game, s, rename, site, destructRet);
}
const char* MapIconKeepTestSlateFind(const GameModule& game, int* gc, int* sync, int* rebuilt, int* destruct, int* wobj)
{
    return FindSlateOffsets(game, gc, sync, rebuilt, destruct, wobj);
}
uint8_t* MapIconKeepTestAddFind(const GameModule& game, uint8_t* createSite, int* canvasOff)
{
    return FindAddCall(game, createSite, canvasOff);
}

// keep at close (only from the close's return address, only never-hovered icons of the map's class, only with the name kept),
// hand-out by name and kind into the new map's tree (delegates emptied, root removed), leftovers dropped after the build,
// everything dropped after a loading screen; returns a bit per failed check
int MapIconKeepTestLogic()
{
    int fail = 0, bit = 1;
    auto check = [&](bool c) {
        if (!c) fail |= bit;
        bit <<= 1;
    };
    const ClearFn scl = g_origClear;
    const LoopFn srl = g_realLoop;
    const RenameFn srn = g_rename;
    const CreateFn scr = g_origCreate;
    uint8_t* const sarr = g_objArray;
    const uint8_t* const sret = g_destructRet;
    const bool sready = g_keepReady;
    const int smode = g_keepMode.load();
    const int swant = g_keepWant.exchange(-1);
    auto* const sfade = g_fadeCalls;
    g_testGt = true;
    g_origClear = &FakeClear;
    g_realLoop = &FakeBuild;
    g_rename = &FakeRename;
    g_origCreate = &FakeCreate;
    g_fadeCalls = &FakeFade;
    g_keepReady = true;
    g_keepMode.store(1);
    static const uint8_t retMark[2] = {};
    g_destructRet = retMark;
    // fake objects: index +0x0C, class +0x10, name +0x18, outer +0x20; icon popup pointer +0x40, delegates +0x60/+0x70/+0x80;
    // popup visibility +0x30; the map's tree pointer +0x48
    g_testPopupOff = 0x40;
    g_testVisOff = 0x30;
    g_testDelegOff[0] = 0x60, g_testDelegOff[1] = 0x70, g_testDelegOff[2] = 0x80;
    g_testTreeOff = 0x48;
    g_testHolderOk = true;
    const int sNumFresh = g_numFresh;
    g_numFresh = 0;
    alignas(16) static uint8_t objs[8][0x100];
    alignas(16) static uint8_t popups[4][0x40];
    alignas(16) static uint8_t holder[0x100], tree[0x100], cls[0x100];
    static KItem items[16];
    static KItem* chunks[1];
    alignas(16) static uint8_t array[0x40];
    memset(objs, 0, sizeof objs);
    memset(items, 0, sizeof items);
    memset(array, 0, sizeof array);
    chunks[0] = items;
    KItem** cp = chunks;
    memcpy(array + 0x10, &cp, 8);
    const int32_t numItems = 16;
    memcpy(array + 0x24, &numItems, 4);
    g_objArray = array;
    for (int i = 0; i < 8; ++i) {
        const int32_t idx = i + 1;
        memcpy(objs[i] + kObjIndexOff, &idx, 4);
        items[idx].object = objs[i];
        items[idx].serial = 100 + i;
    }
    alignas(16) static uint8_t self[0x700], self2[0x700];
    alignas(16) static uint8_t set[4 * 0x60];
    auto setupMap = [&](uint8_t* m, int nIcons) {
        memset(m, 0, 0x700);
        memset(set, 0, sizeof set);
        void* const c = cls;
        memcpy(m + 0x4E8, &c, 8);
        void* const h = holder;
        memcpy(m + kObjOuter, &h, 8);  // the map's outer: the holder (outermost)
        void* const t = tree;
        memcpy(m + 0x48, &t, 8);
        uint8_t* const d = set;
        memcpy(m + kOffMap, &d, 8);
        memcpy(m + kOffMap + 8, &nIcons, 4);
        *reinterpret_cast<uint32_t*>(m + kOffMap + 0x10) = (1u << nIcons) - 1;
    };
    auto icon = [&](int i, uint32_t name, uint8_t vis) {
        void* const c = cls;
        memcpy(objs[i] + kObjClass, &c, 8);
        const NameId n{name, 0};
        memcpy(objs[i] + kObjName, &n, 8);
        void* const p = popups[i & 3];
        memcpy(objs[i] + 0x40, &p, 8);
        popups[i & 3][0x30] = vis;
        for (int d = 0; d < 3; ++d) *reinterpret_cast<int32_t*>(objs[i] + 0x60 + 0x10 * d + 8) = 2;  // bound to the old map
        items[i + 1].flags = 0;
    };
    auto put = [&](int slot, int i) {
        void* const o = objs[i];
        memcpy(set + slot * 0x60 + 0x50, &o, 8);
    };
    auto rooted = [&](int i) { return (items[i + 1].flags & kRootBit) != 0; };
    TArr arr{nullptr, 0, 0};
    t_knwant = 0;
    t_kcreates = 0;
    check(CreateIconHook(self, cls, 99) == t_kfresh[0] && FreshOf(cls) != nullptr);  // 0: a stock create notes the class's new-icon state
    // 1: a close: icons 0 and 2 never hovered are kept (rooted, under the holder), icon 1 (popup shown) is not
    setupMap(self, 3);
    icon(0, 11, 2), icon(1, 12, 0), icon(2, 13, 2);
    put(0, 0), put(1, 1), put(2, 2);
    t_knwant = 0;
    KeepLoop(self, &arr, 1);  // the open's list notes the map's kind
    t_clears = 0;
    check(KeepAtClose(self, retMark) && t_clears == 1 && g_numKept == 2 && rooted(0) && !rooted(1) && rooted(2) &&
          PtrField(objs[0], kObjOuter) == holder);
    // 2: not from the close: no keep (the game's clear runs in ClearHook)
    check(!KeepAtClose(self, retMark + 1) && g_numKept == 2);
    // 3: the next open's build asks for 11 and 14: 11 handed out (delegates emptied, root removed, in the new tree), 14 created;
    // 13 (not asked for) dropped after the build
    setupMap(self2, 0);
    t_kwant[0] = 11, t_kwant[1] = 14;
    t_knwant = 2;
    t_kcreates = 0;
    KeepLoop(self2, &arr, 1);
    check(t_kgot[0] == objs[0] && t_kgot[1] == t_kfresh[0] && t_kcreates == 1 && !rooted(0) && !rooted(2) && g_numKept == 0 &&
          PtrField(objs[0], kObjOuter) == tree && *reinterpret_cast<int32_t*>(objs[0] + 0x60 + 8) == 0 &&
          *reinterpret_cast<int32_t*>(objs[0] + 0x80 + 8) == 0);
    // 4: another kind's build gets nothing (world map vs local map)
    icon(0, 11, 2);
    put(0, 0);
    setupMap(self, 1);
    put(0, 0);
    KeepLoop(self, &arr, 1);
    check(KeepAtClose(self, retMark) && g_numKept == 1);
    t_kwant[0] = 11;
    t_knwant = 1;
    t_kcreates = 0;
    KeepLoop(self2, &arr, 0);
    check(t_kgot[0] == t_kfresh[0] && g_numKept == 1 && rooted(0));
    // 5: a loading screen ended since the close: nothing handed out and nothing dropped inside the build (the game creates);
    // the frame end drops them (rev P-8)
    ++t_kfade;
    t_kcreates = 0;
    KeepLoop(self2, &arr, 1);
    check(t_kgot[0] == t_kfresh[0] && g_numKept == 1 && rooted(0) && g_dropSlices);
    KeepFrameEnd();
    check(g_numKept == 0 && !rooted(0) && !g_dropSlices);
    // 6: the name was taken in the holder (Rename made it unique): not kept
    icon(0, 11, 2);
    setupMap(self, 1);
    put(0, 0);
    KeepLoop(self, &arr, 1);
    t_ktaken = true;
    check(KeepAtClose(self, retMark) && g_numKept == 0 && !rooted(0));
    t_ktaken = false;
    // 8: an icon already rooted (by the game) or a list kind > 1 is not kept; the fade hook missing keeps nothing
    icon(0, 11, 2), icon(1, 12, 2);
    setupMap(self, 2);
    put(0, 0), put(1, 1);
    t_knwant = 0;
    KeepLoop(self, &arr, 1);
    items[1].flags = kRootBit;  // objs[0] rooted by someone else
    check(KeepAtClose(self, retMark) && g_numKept == 1 && g_kept[0].obj == objs[1]);
    while (g_numKept) DropAt(g_numKept - 1);
    items[1].flags = 0;
    icon(1, 12, 2);
    setupMap(self, 1);
    put(0, 1);
    KeepLoop(self, &arr, 2);
    check(KeepAtClose(self, retMark) && g_numKept == 0);
    KeepLoop(self, &arr, 1);
    g_fadeCalls = [](bool* h) -> uint32_t {
        if (h) *h = false;
        return 0u;
    };
    check(KeepAtClose(self, retMark) && g_numKept == 0);
    g_fadeCalls = &FakeFade;
    t_kfade = 0;
    // 9: a second close of the same kind before an open: the older set goes, the newer stays
    icon(0, 11, 2), icon(1, 12, 2);
    setupMap(self, 1);
    put(0, 0);
    KeepLoop(self, &arr, 1);
    KeepAtClose(self, retMark);
    setupMap(self, 1);
    put(0, 1);
    check(KeepAtClose(self, retMark) && g_numKept == 1 && g_kept[0].obj == objs[1] && !rooted(0) && rooted(1));
    // 10: hand-out with a failing Rename: unrooted, the game creates; a name taken in the new tree: back out, unrooted, created
    t_kwant[0] = NameOf(objs[1]).index;
    t_knwant = 1;
    t_kcreates = 0;
    t_kfail = true;
    KeepLoop(self2, &arr, 1);
    t_kfail = false;
    check(t_kgot[0] == t_kfresh[0] && g_numKept == 0 && !rooted(1));
    icon(1, 12, 2);
    setupMap(self, 1);
    put(0, 1);
    KeepLoop(self, &arr, 1);
    KeepAtClose(self, retMark);
    t_kwant[0] = 12;
    t_kcreates = 0;
    t_ktaken = true;
    KeepLoop(self2, &arr, 1);
    t_ktaken = false;
    check(g_numKept == 0 && t_kgot[0] == t_kfresh[0] && !rooted(1) && PtrField(objs[1], kObjOuter) == holder);
    // 12: bit 4 (5): the close holds the Slate of icon 0 (shared 1 -> 2, the clear's canvas removal then 2 -> 1), not of icon 2
    // (hovered) and not with bit 4 off; the hand-out replays the rebuild once, the canvas add takes a reference, ours goes
    // after the build (cache hit, shared back to 1, nothing destroyed); a dropped icon's held Slate is released at the frame
    // end (destroyed + controller deleted)
    {
        while (g_numKept) DropAt(g_numKept - 1);
        const int sgc = g_gcWidgetOff;
        const bool sready2 = g_slateReady;
        g_gcWidgetOff = 0xA0;
        g_slateReady = true;
        g_testSlateWhy = &FakeWhy;
        g_testReplay = &FakeReplay;
        const AddFn sadd0 = g_origAdd;
        const bool saddr0 = g_addReady;
        g_origAdd = &FakeAdd;
        g_addReady = true;  // the Slate is kept only with the add hook (its rebuild after the canvas add)
        t_kdestroyed = t_kdeleted = t_kreplays = 0;
        auto slateOf = [&](int i) {
            t_kctrl[i] = FakeCtrl{t_kvt, 1, 1};
            uint8_t* const sw = t_kslate[i];
            FakeCtrl* const c = &t_kctrl[i];
            memcpy(objs[i] + 0xA0, &sw, 8);
            memcpy(objs[i] + 0xA8, &c, 8);
        };
        g_keepMode.store(5);
        icon(0, 11, 2), icon(2, 13, 2);
        slateOf(0), slateOf(2);
        t_knoSlate = objs[2];
        setupMap(self, 2);
        put(0, 0), put(1, 2);
        t_knwant = 0;
        KeepLoop(self, &arr, 1);
        const uint64_t hp = g_ks.slatePinned;
        check(KeepAtClose(self, retMark) && g_numKept == 2 && t_kctrl[0].shared == 2 && t_kctrl[2].shared == 1 &&
              g_ks.slatePinned == hp + 1);
        --t_kctrl[0].shared;  // the clear took icon 0 out of its canvas
        setupMap(self2, 0);
        // the new map's canvas has its Slate (MyWidget = MyGCWidget - 0x10 = +0x90 valid)
        alignas(16) static uint8_t canvas[0x100];
        static FakeCtrl cctrl;
        memset(canvas, 0, sizeof canvas);
        cctrl = FakeCtrl{t_kvt, 1, 1};
        {
            uint8_t* const cs = t_kslate[7];
            FakeCtrl* const cc = &cctrl;
            memcpy(canvas + 0x90, &cs, 8);
            memcpy(canvas + 0x98, &cc, 8);
        }
        auto withCanvas = [&](uint8_t* m) {
            uint8_t* const cv = canvas;
            memcpy(m + 0x4D0, &cv, 8);
        };
        withCanvas(self2);
        t_kwant[0] = 11;
        t_knwant = 1;
        t_kcanvasAdd = true;
        t_kcallAdd = true;
        const uint64_t hits = g_ks.slateHit;
        KeepLoop(self2, &arr, 1);
        t_kcanvasAdd = false;
        t_kcallAdd = false;
        check(t_kgot[0] == objs[0] && t_kreplays == 1 && g_ks.slateHit == hits + 1 && t_kctrl[0].shared == 1 && t_kdestroyed == 0 &&
              g_numKept == 0);
        // icon 2 (no Slate held) was dropped as a leftover: nothing to release; now a held one dropped by a load
        icon(0, 11, 2);
        slateOf(0);
        setupMap(self, 1);
        put(0, 0);
        KeepLoop(self, &arr, 1);
        KeepAtClose(self, retMark);
        --t_kctrl[0].shared;
        ++t_kfade;
        KeepFrameEnd();
        check(g_numKept == 0 && g_numRel == 0 && t_kctrl[0].shared == 0 && t_kdestroyed == 1 && t_kdeleted == 1);
        // S2-5: the new map's canvas has no Slate: the held tree goes at the hand-out (destroyed), no replay, plain reset
        icon(0, 11, 2);
        slateOf(0);
        setupMap(self, 1);
        put(0, 0);
        KeepLoop(self, &arr, 1);
        KeepAtClose(self, retMark);
        --t_kctrl[0].shared;
        setupMap(self2, 0);  // canvas pointer null
        t_kwant[0] = 11;
        t_knwant = 1;
        const int r0 = t_kreplays, d0 = t_kdestroyed;
        const uint64_t nc = g_ks.slateNoCanvas;
        KeepLoop(self2, &arr, 1);
        check(t_kgot[0] == objs[0] && t_kreplays == r0 && t_kdestroyed == d0 + 1 && g_ks.slateNoCanvas == nc + 1 && g_numKept == 0);
        // bit 16 (21): the build half runs after the game's canvas add, not at the hand-out; our reference goes after the build
        const AddFn sadd = g_origAdd;
        const bool saddr = g_addReady;
        g_origAdd = &FakeAdd;
        g_addReady = true;
        g_keepMode.store(21);
        icon(0, 11, 2);
        slateOf(0);
        setupMap(self, 1);
        put(0, 0);
        KeepLoop(self, &arr, 1);
        KeepAtClose(self, retMark);
        --t_kctrl[0].shared;
        setupMap(self2, 0);
        withCanvas(self2);
        t_kwant[0] = 11;
        t_knwant = 1;
        t_kadds = t_kreplayAfterAdd = 0;
        const int r1 = t_kreplays;
        const uint64_t aa = g_ks.slateAfterAdd;
        t_kcanvasAdd = true;
        t_kcallAdd = true;
        KeepLoop(self2, &arr, 1);
        t_kcanvasAdd = false;
        t_kcallAdd = false;
        check(t_kgot[0] == objs[0] && t_kreplays == r1 + 1 && t_kreplayAfterAdd == 1 && g_ks.slateAfterAdd == aa + 1 &&
              g_numPendBuild == 0 && t_kctrl[0].shared == 1);
        g_origAdd = sadd;
        g_addReady = saddr;
        g_keepMode.store(5);
        // bit 4 off (1): nothing held
        g_keepMode.store(1);
        icon(0, 11, 2);
        slateOf(0);
        setupMap(self, 1);
        put(0, 0);
        KeepLoop(self, &arr, 1);
        check(KeepAtClose(self, retMark) && g_numKept == 1 && t_kctrl[0].shared == 1 && g_kept[0].pin.ctrl == nullptr);
        while (g_numKept) DropAt(g_numKept - 1);
        ReleaseQueued(kMaxRel);
        // the add hook missing: nothing held at the close (the Slate tree is not kept without its rebuild after the add)
        g_addReady = false;
        g_keepMode.store(21);
        icon(0, 11, 2);
        slateOf(0);
        setupMap(self, 1);
        put(0, 0);
        KeepLoop(self, &arr, 1);
        check(KeepAtClose(self, retMark) && g_numKept == 1 && t_kctrl[0].shared == 1 && g_kept[0].pin.ctrl == nullptr);
        while (g_numKept) DropAt(g_numKept - 1);
        g_addReady = true;
        // 13: the key switched off (SetMapIconKeep) takes effect only at the frame end: a build before it still hands out; the
        // frame end then drops the kept icons (renamed, unrooted, up to 12 a frame) and queues their Slate (released in slices)
        g_keepMode.store(21);
        icon(0, 11, 2), icon(2, 13, 2);
        slateOf(0), slateOf(2);
        t_knoSlate = objs[2];  // icon 2 holds no Slate here (it is the build's leftover below)
        setupMap(self, 2);
        put(0, 0), put(1, 2);
        t_knwant = 0;
        KeepLoop(self, &arr, 1);
        KeepAtClose(self, retMark);
        --t_kctrl[0].shared;
        t_knoSlate = nullptr;
        const int keptOff = g_numKept;
        g_keepWant.store(0);
        setupMap(self2, 0);
        withCanvas(self2);
        t_kwant[0] = 11;
        t_knwant = 1;
        t_kcanvasAdd = t_kcallAdd = true;
        KeepLoop(self2, &arr, 1);  // the list of kind 1 hands icon 0 out and drops its leftovers; nothing else is dropped
        t_kcanvasAdd = t_kcallAdd = false;
        const bool handedOff = t_kgot[0] == objs[0] && KeepOn(g_keepMode.load());
        icon(2, 13, 2);
        slateOf(2);
        setupMap(self, 1);
        put(0, 2);
        t_knwant = 0;
        KeepLoop(self, &arr, 0);
        KeepAtClose(self, retMark);  // kind 0: kept beside nothing else
        --t_kctrl[2].shared;
        const int keptKind0 = g_numKept;
        const int rn0 = t_krenames;
        const int rel0 = g_numRel;
        t_kdestroyed = 0;
        KeepFrameEnd();
        check(keptOff == 2 && handedOff && keptKind0 == 1 && g_numKept == 0 && t_krenames == rn0 + 1 && !rooted(2) &&
              g_keepMode.load() == 0 && g_keepWant.load() == -1 && rel0 == 0 && t_kdestroyed == 1 && t_kctrl[2].shared == 0);
        // 13b: off with an icon still kept (its slice not yet run): a build drops nothing; the frame end does
        g_keepMode.store(21);
        icon(2, 13, 2);
        slateOf(2);
        setupMap(self, 1);
        put(0, 2);
        t_knwant = 0;
        KeepLoop(self, &arr, 0);
        KeepAtClose(self, retMark);
        --t_kctrl[2].shared;
        g_keepMode.store(0);
        KeepLoop(self2, &arr, 0);
        const int keptInBuild = g_numKept;
        KeepFrameEnd();
        check(keptInBuild == 1 && g_numKept == 0);
        g_keepWant.store(-1);
        ReleaseQueued(kMaxRel);
        t_kfade = 0;
        g_origAdd = sadd0;
        g_addReady = saddr0;
        g_gcWidgetOff = sgc;
        g_slateReady = sready2;
        g_testSlateWhy = nullptr;
        g_testReplay = nullptr;
        t_knoSlate = nullptr;
    }
    // 7: key off: no keep at close
    g_keepMode.store(0);
    icon(0, 11, 2);
    check(!KeepAtClose(self, retMark));
    while (g_numKept) DropAt(g_numKept - 1);
    g_origClear = scl, g_realLoop = srl, g_rename = srn, g_origCreate = scr, g_objArray = sarr, g_destructRet = sret;
    g_keepReady = sready, g_fadeCalls = sfade;
    g_keepMode.store(smode);
    g_keepWant.store(swant);
    g_testPopupOff = g_testVisOff = g_testTreeOff = 0;
    g_testHolderOk = false;
    g_numFresh = sNumFresh;
    g_testDelegOff[0] = g_testDelegOff[1] = g_testDelegOff[2] = 0;
    memset(g_selfFlag, 0, sizeof g_selfFlag);
    g_ks = KeepStats{};
    g_testGt = false;
    return fail;
}

}  // namespace opf
