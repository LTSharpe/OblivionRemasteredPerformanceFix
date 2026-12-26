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

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <intrin.h>
#include <utility>
#include <vector>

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
    bool carried;     // MapOpenSplitIcons: kept past the pairing run's end; the widget's GUObjectArray item then
    int32_t objIndex, objSerial;
    const void* objClass;
};
constexpr int kMaxPending = 4;
Pending g_pend[kMaxPending];
int g_numPend = 0;
int g_inFlush = 0;
bool g_window = false;  // inside the frame's pairing run
struct Stats {
    uint64_t kept, dropped, droppedEntries, flushed, flushedEntries, late, sizeKept, sizeZoomRestored, notKept, centreNow;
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

// ---- MapOpenSplitIcons (worker mapzero, 2026-12-15; S-051): the split open's kept lists wait for the replay ----
// MapOpenSplit (menus/map_open_split.cpp) holds the map open's UI context push for one frame, so that the markers are attached
// after frame 1 was drawn. But the list the shell's show brought before that push was still kept here, and the end of the
// pairing run built it, inside frame 1 (9.7 ms of 16 split opens; the replayed push then found equal icons and did nothing).
// With [Fixes] MapOpenSplitIcons 1 the lists of an open whose push is held stay kept until the replay: one frame edge later, after
// frame 1's draw was handed over and before frame 2's input and world tick. The push's own ClearAllMapIcons + list then drop
// and replace them, as in the stock order (in stock both come in one pairing run, and the earlier list is dropped unseen).
// Not the window held open (review mapopensplitrev S3-8): g_window ends with the run. A clear, list or size pass that comes
// in between is handled as one outside any run: a clear drops the kept list, a list is built at once.
// Anything that could see the icons still finds them built, in stock order (the same flush-first hooks, "early" in the log).
// Let through without building, because the answer does not depend on the icons (seen in every open with a gamepad): the hover
// finder when no marker of the list can lie under the cursor (CarryFinderMisses), the hover event with no icon, and the quiet
// events whose body is the audited one (QuietShape). The map widget is held by its GUObjectArray item (index, serial number and
// class; a widget nobody holds weakly has no serial number: another map widget at the same address and index within this one
// frame would need a full collection and a second open in it): gone = the list is let go. The entries hold values, a string and a text reference (no UObject): nothing else can be collected.
struct Carry {
    bool armed = false;              // the push is held: this pairing run's end leaves the lists
    bool on = false;                 // from that run's end to the replay
    const uint8_t* array = nullptr;  // GUObjectArray (null: self-test, every widget counts as alive)
    int readers = 0;                 // let through without building
    int early = 0, earlyWhy = 0;     // lists built before the replay, and for what (kWhy*)
    int gone = 0;                    // lists whose map widget was gone
} g_carry;
constexpr int kWhyEvent = 1000, kWhySafety = 2000, kWhyWork = 2001;  // below 1000: a notification id; 1000 + an event's kind
MapIconWork g_work{};                // every list built so far (entries, time) and every list that reused its icons
constexpr int32_t kItemGone = (1 << 21) | (1 << 28) | (1 << 29);  // garbage, unreachable, pending kill (UE 5.3 EInternalObjectFlags)
// The widget's GUObjectArray item if it is this live object: its index and serial number.
bool CarryItem(Pending* p)
{
    const uint8_t* const obj = p->self;
    if (!g_carry.array) return true;
    __try {
        int32_t idx, num, flags;
        memcpy(&idx, obj + 0xC, 4);
        memcpy(&num, g_carry.array + 0x24, 4);
        if (idx < 0 || idx >= num) return false;
        const uint8_t* const* const chunks = *reinterpret_cast<const uint8_t* const* const*>(g_carry.array + 0x10);
        const uint8_t* const item = chunks[idx >> 16] + static_cast<size_t>(idx & 0xFFFF) * 24;
        memcpy(&flags, item + 8, 4);
        if (*reinterpret_cast<const uint8_t* const*>(item) != obj || (flags & kItemGone)) return false;
        p->objIndex = idx;
        memcpy(&p->objSerial, item + 16, 4);
        memcpy(&p->objClass, obj + 0x10, 8);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CarryAlive(const Pending& p)
{
    if (!g_carry.array) return true;
    __try {  // by the item: the widget's own memory may be gone
        const uint8_t* const* const chunks = *reinterpret_cast<const uint8_t* const* const*>(g_carry.array + 0x10);
        const uint8_t* const item = chunks[p.objIndex >> 16] + static_cast<size_t>(p.objIndex & 0xFFFF) * 24;
        int32_t flags, serial;
        memcpy(&flags, item + 8, 4);
        memcpy(&serial, item + 16, 4);
        return *reinterpret_cast<const uint8_t* const*>(item) == p.self && !(flags & kItemGone) &&
               (p.objSerial == 0 || serial == p.objSerial) && *reinterpret_cast<const void* const*>(p.self + 0x10) == p.objClass;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void CarryNeeded(int why)
{
    if (g_carry.on && g_numPend && !g_carry.earlyWhy) g_carry.earlyWhy = why;
}

// ---- MapHiddenListLater (worker mapcold, 2026-12-15; S-051): the list of the map that is not on screen waits past the open ----
// The map page holds a world map and a local map widget on a page switcher. The view model keeps the last local list, so once
// the local map was shown in a session, every later open also brings that list (32 markers: 3-4 ms, 10-11 ms with new icons),
// and it was built in the open's first frame: the next native call on the OTHER map widget (InitializeMapWidget_WorldMap)
// flushed every kept list (findings "mapcold"). With [Fixes] MapHiddenListLater 1 a list for a map widget that (a) sits on a
// switcher page that is not the active one, (b) has no icons and never had any since it was made, is set aside. It is built
//   - before the first native call or event on that widget (its own icons could be read or changed): the focus events of a page
//     switch come first, then every reader; natives of the icon filter or of an icon, and anything without MapPopupSpread's
//     bit 16, count as "on that widget" too;
//   - when its page has become the active one (checked after the actor tick, before Slate draws, and at the frame end);
//   - otherwise at a frame end from the third frame on, when the last frame's busy time + the list's estimated cost (per entry:
//     a kept or spare icon is ready or not) leaves room (kLaterRoomMs), and MenuPageAhead built no spare page at that frame end.
// Never forced while the page stays hidden (review mapcoldrev S2-1: a build at a fixed last frame made a 30 ms frame nobody
// needed): nothing can look at the icons then. It is one list at most, its entries hold values only, and it goes with its widget.
// Lab: 2 = never in a calm frame, so that a page that comes up DURING the wait can be tested at leisure.
// (maplocal2, 2026-12-15) An open on the LOCAL page sets the world map's list aside (112 markers, ~10 ms). Two things were missing there:
// the world list is followed by the size pass (UpdateIconsSizeSmoothly), which counted as "its map was touched" and built the list at
// once in 40 of 40 opens: the pass now waits with its list, as for every kept list (Pending::size). And 10 ms do not fit into one calm
// frame: more than kLaterSliceMs of it is built in parts, one per calm frame, in the list's order (UpdateOrCreateMapIcons is a plain loop
// over the entries, then the icon filter's own pass over all icons, which ends the same); the size pass comes after the last part.
// Whatever needs the map while it is partly built gets the rest at once; a clear drops the rest and clears what is there.
// Cleared before that (the close, a new list): never built, as a kept list. The other widget's calls leave it alone: a map
// widget's icons live in its own canvas, set and widget tree. Unhooked Blueprint reads of the widget: TriggerCenterOnPlayer's
// PlayerIcon.Type, which counts only while the widget has the navigation focus (GetIsFocussed), never on a hidden page.
// L2 (+ 4; firstopen 2026-12-17, S-051): in the session's first open on the local page the game calls SetMapZoom and
// RequestMapPositionUpdateWithGeometryValidation on the hidden WORLD map widget right after the local map's focus, and that built the
// 112 markers set aside (11-12 ms in the open's second frame), whose very next call is the widget's clear: in stock they are made,
// the two natives run on them, and the clear removes them before anything is drawn (the page is hidden). With + 4 these two natives
// (by name, on the audited exe only) let the list pass while nothing of it is built, the widget has no icons and its page is hidden;
// the clear then drops it as any set-aside list, and the game's next list is set aside again (built in calm frames or when the page
// comes up). Audit (mapshrink): SetMapZoom writes the zoom (+0x580) and the hover (+0x608) and calls the size pass and the hover finder;
// RequestMapPositionUpdateWithGeometryValidation writes +0x770 / +0x780 and moves the canvas; neither reads the icon set itself, and
// every inner call that does is a hooked build point. If anything needs the list before the clear ("owed"), it is built as stock
// would have had it: with the zoom of when the game sent the list (set aside; review revL2 S3-1: stock built it then), its recorded
// size pass after, then the zoom of now back (only if the build left the zoom it was given; S3-2: a zoom written during it stays).
struct Later {
    bool on = false;
    Pending p{};
    int32_t index = -1, serial = 0;
    uint64_t at = 0;    // g_frame when it was set aside
    int done = 0;       // entries built so far (parts in calm frames)
    bool passed = false;  // L2: SetMapZoom / the position request let it pass (no clear since)
    int passId = -1;      // ... the first of them
    float zoomAt[3]{};    // the zoom (+0x580, +0x630, +0x634) when the list was set aside (LaterTake), for an owed build
} g_later;
uint64_t g_laterBuiltAt = 0;   // g_frame of the last build
// outermost map lists built in the session (KeepLoop): all, world ones not built by MapHiddenListLater in a calm frame, local ones
// likewise (mapsplitfirst: C2's stop rule, MapOpenSplit's check of its page reading)
uint64_t g_listsBuilt = 0, g_worldListsBuilt = 0, g_localListsBuilt = 0;
bool g_laterCalmBuild = false;  // LaterBuild is building the set-aside list in a calm frame
int g_listTotal = 0;           // a part is being built: the whole list's count (else 0)
bool g_listMore = false;       // ... and more parts come
constexpr double kLaterSliceMs = 4;
constexpr int kLaterSliceMin = 8;
std::atomic<int> g_laterKey{0};
constexpr uint64_t kLaterMin = 3;
constexpr double kLaterRoomMs = 22;  // busy time of the last frame + the estimate: 6 ms below a frame that shows as a drop
constexpr double kIconWarmMs = 0.1, kIconColdMs = 0.4;  // per marker: a kept or spare icon (0.09-0.1), a new one (0.32-0.37)
struct LaterStats {
    uint64_t held, calm, shown, needed, dropped, gone, entries, noRoom, pageBuild, parts;
    uint64_t passed, passDropped, owedBuilt;  // L2: calls let pass, passed lists dropped by the clear, built though passed
} g_ls{};
double g_laterScale = 1;             // the last build's time against its estimate, 1..4 (a slower PC)
void LaterBuild(uint64_t* why, int part = 0);  // build it now (after the MapIconKeep helpers below); part > 0: that many entries only
void LaterDrop(uint64_t* why);
bool LaterFor(const uint8_t* self) { return g_later.on && g_later.p.self == self; }
bool LaterPass(uint8_t* self, int id, int mode);  // L2, below


// ---- MapShownListParts (worker mapicons, 2026-12-25; S-051): the shown world map's markers in parts when they have to be made ----
// A marker with no kept icon (MapIconKeep) and no spare (MapIconAhead) costs ~0.4 ms, and the list of the map ON screen was always built in
// one frame: 362 markers, 176 ms (run join0). With [Fixes] MapShownListParts 1 such a list (the world map's, more than kShownMissing
// markers not ready) is built in parts: the first in the frame it would have been built in (kShownFirstUs, at least one step), then one at
// each frame end until all are there (kShownPartMs at least, up to kShownMaxMs when the frame has room). Order: the player's own markers, then
// by distance from the player, on whom the map opens (what the first picture shows; without a player marker: the list's order).
// NOT the same picture as in stock for those frames (far markers appear a little later), and for that one opening two overlapping
// markers of the same level can lie the other way round (the canvas draws them in the order they were added). So: default 0.
// What may run on the map while markers are missing (everything else gets the rest at once, as MapHiddenListLater's waiting list):
//   - the hover finder: markers of the rest within reach of the cursor are built before it runs (kShownNear on top of its own reach);
//   - the audited readers (GetPlayerPosition: the player's marker is in the first part; IsIconInLeftHalfOfView: asks about one icon), and
//     HandleMouseMove, SetMapZoom and the position request, which read no icon (see OnceQuietId, MapPopupSpreadMouseQuiet (c), LaterPass;
//     the event OnZoomChanged that a zoom sends has a body nobody has read, so a player's zoom still gets the rest at once);
//   - a size pass (UpdateIconsSizeSmoothly): runs on the icons that are there; it runs again after every part with the zoom it had last;
//   - the quiet and pointer events, and the hover event with an icon: OnIconHovered changes that icon's slot and shows its own popup
//     (read in the icon class's Blueprint code).
// A clear drops the rest; the icons there are kept for the list that follows (MapIconKeepInOpen), whose first part then holds every marker
// that was on the map (told by type and place, ShownHad), also those made early at the cursor: none that was shown goes away. A close
// before all are there: MapIconAhead makes the missing number as spares in calm frames, for the next opening (AheadTopUpBegin).
// The local map's list (about 30 markers, laid out against its capture cameras) is never split. Nor is any list of a map that is not the
// game's own (ShownStock: the print of the map pages, their maps and marker classes, MapOpenSplitMapStock): the quiet events are known by
// name only, and a map mod's own body may walk all markers.
struct Shown {
    bool on = false;
    Pending p{};           // the entries in the order they are built (our copy)
    int32_t index = -1, serial = 0;
    int done = 0;
    bool fresh = false;    // the first part was built in this frame: the next comes one frame end later
    int frames = 0;        // frame ends that built a part
    double longestMs = 0;  // the longest of those parts
    double sizeMs = 0, sizeMaxMs = 0;  // the size pass after a part: the last one's time, the longest
} g_shown;
struct ShownHad {  // a clear took a list of which only a part was there: that part's markers
    struct At {
        uint8_t place[16], type;
    };
    const uint8_t* self = nullptr;
    std::vector<At> at;
} g_shownHad;
struct ShownStats {
    uint64_t lists, entries, steps, frames, finished, atCursor, needed, dropped, gone, notStock;
} g_ss{};
std::atomic<int> g_shownKey{0};
constexpr int kShownMissing = 16;       // so many markers to be made anew still go in one frame (~6 ms)
constexpr int kShownStep = 8;           // markers per call of the game's loop
constexpr uint64_t kShownFirstUs = 8000;
constexpr double kShownPartMs = 4, kShownMaxMs = 10;
constexpr double kShownNear = 64;       // the finder compares half an icon's size, which a marker not made yet does not have
uint64_t g_shownFirstUs = kShownFirstUs;  // self-test: 0 = one step
bool g_testShownStep = false;             // self-test: one step per frame end
bool g_shownPart = false;                 // ShownBuild is building a part that is not the first
double g_shownLastMs = 0;                 // what the last frame end's part cost (it is in the next frame's busy time)
bool ShownFor(const uint8_t* self) { return g_shown.on && g_shown.p.self == self; }
bool ShownTake(Pending& p);               // true: its first part is built, the rest waits
void ShownRest(int why);                  // the whole rest now
void ShownDrop(uint64_t* why);
bool ShownIdOk(int id);                   // a native that may run on the map while markers are missing (2: after ShownNear)
bool ShownNeeds(uint8_t* self, int id, int mode);
bool ShownEventOk(uint8_t kind, const void* self, const void* fn);

void MarkBuilt(uint8_t* self, uint8_t flag);  // reuse (bit 4): this widget's icons were just built by a list (with this flag)
void RunKept(Pending& p, int from = 0, bool more = false);
void MarkPart(uint8_t* self);
// Run kept work i in stock order: the list, then the recorded size pass with the inputs it had then. parts: nothing that needs every
// marker follows, so MapShownListParts may build a part only.
void Flush(int i, bool parts = false)
{
    Pending p = TakePend(i);
    if (p.carried && !CarryAlive(p)) {  // the map went away in between (a world teardown): nothing to build the icons in
        ++g_carry.gone;
        DestroyList(p.list);
        return;
    }
    if (g_carry.on) {
        ++g_carry.early;
        if (!g_carry.earlyWhy) g_carry.earlyWhy = kWhyWork;
    }
    if (parts && ShownTake(p)) return;
    RunKept(p);
}
// the recorded size pass, with the zoom it was called with; the zoom of now back after it
void RunSize(const Pending& p)
{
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
void NoteSize(Pending& p)  // the size pass of now, to be run (again) after the list
{
    p.size = true;
    memcpy(&p.zoom[0], p.self + kOffZoom, 4);
    memcpy(&p.zoom[1], p.self + kOffZoomMin, 4);
    memcpy(&p.zoom[2], p.self + kOffZoomMax, 4);
}
// from / more: MapHiddenListLater's parts: the entries from `from` to p.list.num - 1; more = the rest comes later (no size pass yet, the
// entries stay the caller's)
void RunKept(Pending& p, int from, bool more)
{
    ++g_inFlush;
    const uint64_t t0 = NowUs();
    if (from || more) {
        TArr part{p.list.data + static_cast<size_t>(from) * 0x50, p.list.num - from, p.list.num - from};
        g_origLoop(p.self, &part, p.flag);
    } else {
        g_origLoop(p.self, &p.list, p.flag);
    }
    if (p.size && !more) RunSize(p);
    const uint64_t us = NowUs() - t0;
    g_st.flushUs += us;
    ++g_st.flushed;
    g_st.flushedEntries += static_cast<uint64_t>(p.list.num - from);
    ++g_work.lists;
    g_work.entries += static_cast<uint64_t>(p.list.num - from);
    g_work.us += us;
    MarkBuilt(p.self, p.flag);
    if (more) MarkPart(p.self);  // not the whole list: never kept for an equal one
    else DestroyList(p.list);
    --g_inFlush;
}
void FlushAll(bool parts = false)
{
    while (g_numPend) Flush(0, parts);
}

// ---- reuse (bit 4) state ----
struct WState {
    uint8_t* self;
    bool clean;         // built by a list, nothing but quiet events since
    bool clearPending;  // a ClearAllMapIcons held
    uint8_t flag;       // the UpdateOrCreateMapIcons flag (!IsWorldMap) the icons were built with (M-S1)
    bool built;         // MapHiddenListLater: icons were built in it since it was made (reset at its close)
    bool moved;         // MapLocalListOnce: the map was centred on the player since the build (its icons untouched)
    uint64_t place;     // MapLocalListOnce: what the local icons' positions were projected through (MapLocalPlacement; 0 = not known)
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
    g_ws[g_numWs] = WState{self, false, false, 0, false, false, 0};
    return &g_ws[g_numWs++];
}
struct ReuseStats {
    uint64_t held, reused, reusedEntries, heldRun, fbCount, fbHole, fbEntry, fbDiscover, fbGuard, fbFlag, propMismatch, onceQuiet, onceHoverNull,
        mouseQuietEv, mouseQuietNative, closeNotHeld;
} g_rs{};
bool KeepInOpen(uint8_t* self);  // MapIconKeepInOpen, below
bool g_clearPartial = false;     // the running clear ends a list of which only a part was built (MapHiddenListLater)
void RunClear(uint8_t* self)
{
    ++g_inFlush;
    if (!KeepInOpen(self)) g_origClear(self);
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
// ---- MapLocalListOnce (worker maplocal2, 2026-12-15; S-051): an open that lands on the local map page ----
// The game builds the local map's markers (32, 3.5-4.5 ms) in the opening frame, clears them three frames later and builds the same ones
// again. With [Fixes] MapLocalListOnce 1:
//   1 (lab: 2 alone): the opening frame's local list waits while the game works on the OTHER map widget (InitializeMapWidget_WorldMap and
//     what follows it: the first such call built it at once). It is built before anything touches its own widget, at the pairing run's end,
//     or, when MapOpenSplit holds the open's activation (MapOpenSplitIcons), with that activation, before the page is drawn for the first time
//     with any opacity. Why the other widget cannot see it: as for MapHiddenListLater (above), the other way round; the one unhooked
//     read of the widget, TriggerCenterOnPlayer's PlayerIcon.Type, counts only with the navigation focus, which the activation gives, and
//     that begins with an event of this widget (built first).
//   2 (lab: 3 alone): the second list takes the icons that are there (MapPopupSpread's reuse: equal entries, no hovered icon, no
//     filter). It was refused because centring on the player counts as a change: GetPlayerPosition (a reader, audited for maponce) and
//     RequestMapPositionUpdateWithGeometryValidation (exe+0x492A1D0, whole body read: hides the map canvas until its size is known, stores the
//     position at +0x770 and a flag at +0x780; the tick then moves the canvas, not an icon). A local icon also depends on where the two
//     capture components stand (GetLocalMapCoordinates projects through them when the icon is made): both lists must have been laid out against the same
//     placement (MapLocalPlacement, map_local_capture.cpp: needs one of MapLocalCaptureLazy / MapLocalCaptureOnce), else rebuilt as before.
std::atomic<int> g_localOnce{0};  // bits
bool LocalOnce(int bit) { return (g_localOnce.load(std::memory_order_relaxed) & bit) != 0; }
int g_idPlayerPos = -1, g_idRequestPos = -1;  // table ids
int g_idSetZoom = -1;  // MapHiddenListLater + 4 (L2): SetMapZoom's table id, audited exe only
void MarkPart(uint8_t* self) { Ws(self, true)->clean = false; }
struct LocalOnceStats {
    uint64_t waited, reused, movedOther;
} g_lo{};
void FlushSeen(const uint8_t* self, int why, bool parts);  // below
uint64_t (*g_testPlace)() = nullptr;  // self-test
bool MapWidgetId(int id) { return (id >= 2 && id <= 10) || (id >= 100 && id < g_mapIdEnd); }
void MarkBuilt(uint8_t* self, uint8_t flag)
{
    WState* const w = Ws(self, true);
    w->clean = true;
    w->flag = flag;
    w->built = true;
    w->moved = false;
    w->place = flag == 1 && LocalOnce(2) ? (g_testPlace ? g_testPlace() : MapLocalPlacement()) : 0;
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
    if (g_numPend || g_later.on || g_shown.on) return true;
    for (int i = 0; i < g_numWs; ++i)
        if (g_ws[i].clearPending) return true;
    return false;
}
void DrainAll()
{
    RunHeldClears();
    ShownRest(kWhySafety);
    FlushAll();
    LaterBuild(&g_ls.needed);
}

// ---- hooks ----
// Before-call notification from the stubs (the function's registers restored afterwards): the readers flush.
int g_idClearThunk = -1, g_idIconsThunk = -1, g_idSizeThunk = -1;  // table ids of the three natives the hooks decide on
// MapPopupSpreadMouseQuiet (see the block before PeHook): the key, and HandleMouseMove's notification id (audited table only)
std::atomic<int> g_mouseQuiet{0};
bool MouseQuietOn() { return g_mouseQuiet.load(std::memory_order_relaxed) != 0; }
int g_idMouseMove = -1;
// MapOpenSplitIcons: what the hover finder (exe+0x491CE60) compares for each icon (exe+0x4917D90, its one helper; both read
// only): |icon anchor x map size x zoom - the cursor in map space| against half the icon's cached size + the cursor's radius,
// on both axes. The anchor is the entry's position / map size for the world map's lists (flag 0), so the answer "no icon" is
// known from the list alone when every entry is farther than that. Sizes: a new icon has none before its first paint (0), a
// kept one (MapIconKeep) that of its last paint: the largest of the kept icons is used for every entry.
struct HitFns {
    const float* (*cachedGeometry)(const void* widget) = nullptr;                  // UWidget::GetCachedGeometry (size first)
    const double* (*slotPosition)(const void* slot, double* out) = nullptr;        // UCanvasPanelSlot::GetPosition
    const double* (*toMap)(const void* map, double* out, const double* pos) = nullptr;  // the map widget's view -> map space
} g_hit;
constexpr uint32_t kOffMapSize = 0x570, kOffCursorRadius = 0x528, kOffCursorSlot = 0x620;
void LargestKeptIcon(float* w, float* h);  // MapIconKeep: the kept icons' largest cached size (0 when none)
// The finder's reach around the cursor in map space; false = the map has no cursor slot. The callers guard against faults.
struct CursorReach {
    double x, y, tx, ty;
    float zoom, radius, w, h;
};
bool CursorReachOf(const uint8_t* self, CursorReach* r)
{
    const void* const slot = *reinterpret_cast<const void* const*>(self + kOffCursorSlot);
    if (!slot) return false;
    double pos[2] = {}, cur[2] = {};
    g_hit.slotPosition(slot, pos);
    g_hit.toMap(self, cur, pos);
    memcpy(&r->zoom, self + kOffZoom, 4);
    memcpy(&r->radius, self + kOffCursorRadius, 4);
    LargestKeptIcon(&r->w, &r->h);
    r->x = cur[0], r->y = cur[1];
    r->tx = r->w * 0.5 + r->radius + 1.0, r->ty = r->h * 0.5 + r->radius + 1.0;  // + 1: the anchor's round trip through the map size
    return true;
}
// Is this marker out of the finder's reach? (not a number: no)
bool OutOfReach(const CursorReach& r, const uint8_t* e, double more)
{
    if (e[0x30] >= 13 && e[0x30] <= 15) return true;  // the player, ... : the finder skips these types
    double at[2];
    memcpy(at, e, 16);
    const double dx = r.x - at[0] * r.zoom, dy = r.y - at[1] * r.zoom, tx = r.tx + more, ty = r.ty + more;
    return dx > tx || dx < -tx || dy > ty || dy < -ty;
}
bool CarryFinderMisses(const uint8_t* self)
{
    const int i = FindPend(self);
    if (i < 0) return true;  // no list waits for this map widget: the finder walks the icons it has
    const Pending& p = g_pend[i];
    if (p.flag != 0 || !g_hit.cachedGeometry) return false;
    __try {
        if (*reinterpret_cast<const void* const*>(self + kOffHover) || IconCount(self) != 0) return false;
        CursorReach r{};
        if (!CursorReachOf(self, &r)) return false;
        for (int k = 0; k < p.list.num; ++k)
            if (!OutOfReach(r, p.list.data + static_cast<size_t>(k) * 0x50, 0)) return false;  // near (or not a number)
        MS_EV("carry: finder let through, cursor %.1f %.1f, radius %.1f, icon %.1f x %.1f", r.x, r.y, r.radius, r.w, r.h);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void PreCall(uint8_t* self, int id, uint8_t* a2)
{
    (void)self;
    (void)a2;
    if (!IsGt()) return;
    const int mode = EffMode();
    if (!mode) {
        if (!g_inFlush && Outstanding()) CarryNeeded(kWhySafety), DrainAll();
        return;
    }
    if (g_inFlush) return;  // inside a list, clear or size pass we run
    if (id == g_idClearThunk || id == g_idIconsThunk || id == g_idSizeThunk) return;  // the hooks below decide
    if (g_later.on && (LaterFor(self) || !(mode & 16) || !MapWidgetId(id)) && !LaterPass(self, id, mode))
        LaterBuild(&g_ls.needed);  // MapHiddenListLater (+ 4: two natives may pass, LaterPass)
    if (g_shown.on && ShownNeeds(self, id, mode)) ShownRest(id);  // MapShownListParts
    if ((mode & 16) && MapWidgetId(id)) {  // maponce: a native of one map widget, called on it (rcx = that widget)
        // Kept lists are built first (the native sees the built icons, as stock), and only then is the call recorded: Flush's
        // MarkBuilt marks a widget clean, which would forget a call on a widget whose own list was pending (review maponcerev S2-1)
        if (g_numPend) {
            if (g_carry.on && id == 2 && CarryFinderMisses(self)) ++g_carry.readers;  // MapOpenSplitIcons
            else {
                FlushSeen(self, id, ShownIdOk(id));
                if (g_shown.on && ShownNeeds(self, id, mode)) ShownRest(id);  // the finder: the markers at the cursor
            }
        }
        WState* const w = Ws(self, false);
        const bool mouse = id == g_idMouseMove && MouseQuietOn();  // MapPopupSpreadMouseQuiet (c): HandleMouseMove
        if ((OnceQuietId(id) || mouse) && !(w && w->clearPending)) {  // a reader that leaves the icons as they are
            ++(mouse ? g_rs.mouseQuietNative : g_rs.onceQuiet);
            MS_EV("pre %d %s once-quiet self %p hover %p", id, IdName(id), self, *reinterpret_cast<void* const*>(self + kOffHover));
        } else if (id >= 0 && (id == g_idPlayerPos || id == g_idRequestPos) && LocalOnce(2) && w && w->clean && !w->clearPending &&
                   w->flag == 1) {  // MapLocalListOnce: centring on the player
            w->moved = true;
            MS_EV("pre %d %s centres the map, icons kept clean", id, IdName(id));
        } else {
            MS_EV("pre %d %s disturbs self %p", id, IdName(id), self);
            DisturbOne(self);
        }
        return;
    }
    MS_EV("pre %d %s DISTURB pend %d", id, IdName(id), g_numPend);
    if (g_numPend) CarryNeeded(id), FlushAll();  // built first, then recorded (S2-1, as above)
    Disturb();
}

// A call or event on map widget self: the kept lists are built first. With MapLocalListOnce the local map's list waits on while the call is
// on the other map widget.
void FlushSeen(const uint8_t* self, int why, bool parts)
{
    for (int i = 0; i < g_numPend;) {
        if (LocalOnce(1) && g_pend[i].flag == 1 && g_pend[i].self != self) {
            ++g_lo.waited;
            ++i;
        } else {
            CarryNeeded(why);
            Flush(i, parts || g_pend[i].self != self);  // takes it out
        }
    }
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
                            // Blueprint that is not the audited one (an ordinary event), 5 no-op event, 6 pointer event
                            // (5 / 6: quiet only with MapPopupSpreadMouseQuiet), 0 other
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
// ---- MapPopupSpreadMouseQuiet (worker mapspreadrace 2026-12-13, S-051; findings "mapa1", "mapspreadrace") ----
// While the map is open, Slate sends the map widget a mouse move every frame (FSlateApplication's synthesized moves; about 40
// per second with the cursor still, 0.18-0.58 s after every open: not player input). With bit 16 alone each of them counts as
// a change of that map widget, so when the first ones land before the map's equal-list rebuild (frame C) its held list is
// refused and every marker is built anew (170-224 ms, 1 to 5 opens in 16-17; findings "mapa1"). The calls of that burst, read
// in the game (build 19115871) and in UE 5.3:
//   (a) OnMouseEnter, OnMouseMove, BP_OnHovered, OnMapPivotChanged: UFunctions with no Blueprint body that are not native.
//       UObject::ProcessEvent returns before doing anything for those (UE 5.3 ScriptCore.cpp: "else if (Function->Script.Num()
//       == 0) return;"), so they write nothing. Kind 5, checked per UFunction (FUNC_Native clear, script length 0).
//   (b) the MapImage's MouseEventDelegate (Kismet: three LetValueOnPersistentFrame from Target (LocalVariable), InGeometry
//       and InMouseEvent (LocalOutVariable: by-reference parameters; raw bytes checked), ExecuteUbergraph N; at N one
//       EX_FinalFunction HandleMouseMove(InGeometry, InMouseEvent), then PopExecutionFlow): nothing but the native, which is
//       notified on its own (c). Kind 6, shape checked once per UFunction (PointerEventShape).
//   (c) HandleMouseMove (exe+0x491F930, from its exec thunk): unless +0x5E0 is set, turns the cursor's screen position into
//       map space through the MapImage's cached geometry (+0x4D0) and zoom / map size (+0x580, +0x570 / +0x578), sets the
//       MapImage canvas slot's (+0x610) alignment and position (exe+0x4932490 > SetAlignment / SetPosition, only when the
//       pivot moved; it then fires OnMapPositionChanged (an audited quiet event) and OnMapPivotChanged (a)) and the cursor
//       slot's (+0x620) position. It reads no icon, filter or hover field and writes none of what a list, clear or reuse
//       decision reads (+0x4D0's children, +0x4D8, +0x4E8, +0x570..+0x584, the icon set, +0x608, +0x628, +0x630 / +0x634, the
//       filter, the icons): the icons sit in the map image's canvas at anchors in map space (UpdateOrCreateMapIcon
//       exe+0x493F390: SetAnchors(position / map size), position 0), so the slot's pivot and position do not change them.
//       Notified as before (pending lists built first); with this key it counts as a quiet reader (no held clear pending).
//   (d) the MapImage's HoverDelegate (same event shape; at N one EX_LocalVirtualFunction SetFilterFocusState(False), then
//       PopExecutionFlow). SetFilterFocusState's body (299 bytes, shape checked: FilterFocusBodyOk) compares the argument
//       with IsNavigatingOnFilter and returns when equal; else it stores it and calls NavigateToWidget (UI focus). False is
//       what every map open sets, so on the open's pointer burst it does nothing; after the filter row had the focus its
//       effects arrive through hooked paths: the map widget's focus events (audited quiet), the filter's OnFilterFocussed
//       broadcast (an event on the map widget: kind 0, disturbs) and any filter native (wrapped: disturbs). Kind 6, only
//       when the object's class is the event's own class (the virtual call resolves on it).
// A pointer move that hovers a marker still disturbs (OnCursorHoverIcon with an icon); drag, zoom, filter and every other
// map native or event still do. A shape that differs (a game update, a map mod's Blueprint) leaves those events ordinary.
constexpr size_t kFnFlags = 0xB0;         // UFunction::FunctionFlags (UE 5.3; NumParms +0xB4 follows)
constexpr uint32_t kFuncNative = 0x400;   // FUNC_Native
constexpr size_t kStructChildren = 0x48, kFieldNext = 0x28;  // UStruct::Children, UField::Next (UE 5.3)
NameId g_nameMouseMove{}, g_nameFilterFocus{}, g_nameNavigate{}, g_nameNotEqualBool{}, g_nameGetSubsystem{};
NameId g_nameDesiredFocus{}, g_nameInputMethod{};  // MapOpenSplitIcons (QuietShape)
int g_ptrStep = 0;  // the first pointer-shape check that failed (lab log)
template <class T>
T Rd(const uint8_t* p)
{
    T v;
    memcpy(&v, p, sizeof v);
    return v;
}
bool NameIs(const void* obj, const NameId& n)
{
    NameId x{};
    memcpy(&x, static_cast<const uint8_t*>(obj) + kObjName, sizeof x);
    return SameName(x, n);
}
// (a) a UFunction with no Blueprint body that is not native: ProcessEvent does nothing with it
bool NoOpEvent(const void* fn)
{
    __try {
        const uint8_t* const f = static_cast<const uint8_t*>(fn);
        return !(Rd<uint32_t>(f + kFnFlags) & kFuncNative) && Rd<int>(f + kStructScript + 8) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
const uint8_t* PtrFailP(int step)
{
    g_ptrStep = step;
    return nullptr;
}
bool PtrFail(int step)
{
    g_ptrStep = step;
    return false;
}
const uint8_t* UberAt(const uint8_t* f, const uint8_t* ub, int n, int need);
// The pointer events' common part: event script and the ubergraph code at N (null = not the audited shape); need = bytes at N.
const uint8_t* PointerEventAt(const uint8_t* f, const uint8_t** evOut, int need)
{
    const uint8_t* const s = Rd<const uint8_t*>(f + kStructScript);
    if (!s || Rd<int>(f + kStructScript + 8) != 72) return PtrFailP(1);
    for (int i = 0; i < 3; ++i)
        if (s[18 * i] != 0x64 || s[18 * i + 9] != (i ? 0x48 : 0x00) || !Rd<const void*>(s + 18 * i + 1)) return PtrFailP(2);
    if (s[54] != 0x46 || s[63] != 0x1D || s[68] != 0x16 || s[69] != 0x04 || s[70] != 0x0B || s[71] != 0x53) return PtrFailP(3);
    const uint8_t* const u = UberAt(f, Rd<const uint8_t*>(s + 55), Rd<int>(s + 64), need);
    if (u) *evOut = s;
    return u;
}
// The class's ubergraph code at N, run by the event f, with the head and the end PopExecutionFlow needs (null = not that shape).
const uint8_t* UberAt(const uint8_t* f, const uint8_t* ub, int n, int need)
{
    const uint8_t* const fo = Rd<const uint8_t*>(f + kObjOuter);
    if (!ub || !fo || !NameIs(ub, g_nameUbergraph) || Rd<const uint8_t*>(ub + kObjOuter) != fo || !NameIs(fo, g_nameMapClass))
        return PtrFailP(4);
    const uint8_t* const u = Rd<const uint8_t*>(ub + kStructScript);
    const int nu = Rd<int>(ub + kStructScript + 8);
    if (!u || n < 6 || nu < n + need || u[0] != 0x4C || u[5] != 0x4E) return PtrFailP(5);
    // where the PopExecutionFlow at N continues: the ubergraph's PushExecutionFlow target, Return, Nothing, EndOfScript (0x20EF
    // in the game's Blueprint; review mapspreadrace S3-5)
    const uint32_t t = Rd<uint32_t>(u + 1);
    if (t < 6 || t + 3 > static_cast<uint32_t>(nu) || u[t] != 0x04 || u[t + 1] != 0x0B || u[t + 2] != 0x53) return PtrFailP(6);
    return u + n;
}
const uint8_t* FindChildFn(const uint8_t* cls, const NameId& n)
{
    const uint8_t* p = Rd<const uint8_t*>(cls + kStructChildren);
    for (int i = 0; p && i < 4096; ++i, p = Rd<const uint8_t*>(p + kFieldNext))
        if (NameIs(p, n)) return p;
    return nullptr;
}
// (d) SetFilterFocusState's Blueprint (Kismet listing of WBP_Modern_MapWidget_C, UE 5.3 opcodes, pointers 8 bytes, jump
// offsets 4): 0 LetBool ret = CallMath NotEqual_BoolBool(New, IsNavigatingOnFilter); 38 JumpIfNot 296 (ret); 52 LetBool
// IsNavigatingOnFilter = New; 71 JumpIfNot 197 (IsNavigatingOnFilter); 85 LetObj = GetGameInstanceSubsystem; 115 Let =
// ObjToInterfaceCast(MapIconFilter); 151 Context->NavigateToWidget; 192 Jump 296; 197 / 227 / 255 the same for Self; 296
// Return, 298 EndOfScript. The only instance write is IsNavigatingOnFilter (52), reached only when the argument differs.
constexpr uint16_t kFfsOps[][2] = {  // FilterFocusBodyOk: opcode per instruction start (and operand tags)
    {0, 0x14},   {1, 0x00},   {10, 0x68},  {19, 0x00},  {28, 0x01},  {37, 0x16},  {38, 0x07},  {43, 0x00},  {52, 0x14},
    {53, 0x01},  {62, 0x00},  {71, 0x07},  {76, 0x01},  {85, 0x5F},  {86, 0x00},  {95, 0x68},  {104, 0x17}, {105, 0x20},
    {114, 0x16}, {115, 0x0F}, {124, 0x00}, {133, 0x52}, {142, 0x01}, {151, 0x19}, {152, 0x00}, {173, 0x1C}, {182, 0x00},
    {191, 0x16}, {192, 0x06}, {197, 0x5F}, {198, 0x00}, {207, 0x68}, {216, 0x17}, {217, 0x20}, {226, 0x16}, {227, 0x0F},
    {236, 0x00}, {245, 0x52}, {254, 0x17}, {255, 0x19}, {256, 0x00}, {277, 0x1C}, {286, 0x00}, {295, 0x16}, {296, 0x04},
    {297, 0x0B}, {298, 0x53}};
bool FilterFocusBodyOk(const uint8_t* cls)
{
    const uint8_t* const fn = FindChildFn(cls, g_nameFilterFocus);
    if (!fn || Rd<const uint8_t*>(fn + kObjOuter) != cls) return PtrFail(20);
    const uint8_t* const s = Rd<const uint8_t*>(fn + kStructScript);
    if (!s || Rd<int>(fn + kStructScript + 8) != 299) return PtrFail(21);
    for (const auto& o : kFfsOps)
        if (s[o[0]] != o[1]) return PtrFail(22);
    if (Rd<uint32_t>(s + 39) != 296 || Rd<uint32_t>(s + 72) != 197 || Rd<uint32_t>(s + 193) != 296) return PtrFail(23);
    const void* const nav = Rd<const void*>(s + 29);  // IsNavigatingOnFilter, the one instance variable written (52)
    if (!nav || Rd<const void*>(s + 54) != nav || Rd<const void*>(s + 77) != nav || Rd<const void*>(s + 20) != Rd<const void*>(s + 63) ||
        Rd<const void*>(s + 2) != Rd<const void*>(s + 44))
        return PtrFail(24);
    const uint8_t* const calls[5] = {Rd<const uint8_t*>(s + 11), Rd<const uint8_t*>(s + 96), Rd<const uint8_t*>(s + 208),
                                     Rd<const uint8_t*>(s + 174), Rd<const uint8_t*>(s + 278)};
    for (const uint8_t* c : calls)
        if (!c) return PtrFail(25);
    if (!NameIs(calls[0], g_nameNotEqualBool) || !NameIs(calls[1], g_nameGetSubsystem) || !NameIs(calls[2], g_nameGetSubsystem) ||
        !NameIs(calls[3], g_nameNavigate) || !NameIs(calls[4], g_nameNavigate))
        return PtrFail(26);
    return true;
}
// ubergraph code: SetFilterFocusState(False) on the object itself, then PopExecutionFlow, with the audited function body
bool FilterFocusFalseAt(const uint8_t* f, const uint8_t* c)
{
    if (c[0] != 0x45 || Rd<uint32_t>(c + 1) != g_nameFilterFocus.index || Rd<uint32_t>(c + 9) != g_nameFilterFocus.number ||
        c[13] != 0x28 || c[14] != 0x16 || c[15] != 0x4D)
        return PtrFail(12);
    return FilterFocusBodyOk(Rd<const uint8_t*>(f + kObjOuter));
}
// (b) / (d): 1 = the MouseEventDelegate shape, 2 = the HoverDelegate shape, 0 = neither (g_ptrStep says where it differed)
int PointerEventShape(const void* fn)
{
    g_ptrStep = 0;
    __try {
        const uint8_t* const f = static_cast<const uint8_t*>(fn);
        const uint8_t* s = nullptr;
        if (const uint8_t* const c = PointerEventAt(f, &s, 29); c && c[0] == 0x1C) {
            const uint8_t* const hm = Rd<const uint8_t*>(c + 1);
            if (!hm || !NameIs(hm, g_nameMouseMove) || !(Rd<uint32_t>(hm + kFnFlags) & kFuncNative)) return PtrFail(10), 0;
            if (c[9] != 0x00 || Rd<const void*>(c + 10) != Rd<const void*>(s + 19) || c[18] != 0x00 ||
                Rd<const void*>(c + 19) != Rd<const void*>(s + 37) || c[27] != 0x16 || c[28] != 0x4D)
                return PtrFail(11), 0;
            return 1;
        }
        if (g_ptrStep) return 0;
        const uint8_t* const c = PointerEventAt(f, &s, 16);
        return c && FilterFocusFalseAt(f, c) ? 2 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_ptrStep = 99;
        return 0;
    }
}
// Kind of an otherwise ordinary event for this key: 5 no-op (a), 6 pointer event (b, d), 0 other.
uint8_t MouseKindOf(const void* fn)
{
    const bool noop = NoOpEvent(fn);
    const int shape = noop ? 0 : PointerEventShape(fn);
    return noop ? 5 : shape ? 6 : 0;
}
// A cached kind 5 / 6 read again cheaply on every hit (review mapspreadrace S3-6: a UFunction freed and another made at the
// same address, e.g. the class reloaded after GC, must not stay quiet): still not native, script length still 0 / 72.
bool MouseKindStill(const void* fn, uint8_t kind)
{
    __try {
        const uint8_t* const f = static_cast<const uint8_t*>(fn);
        return !(Rd<uint32_t>(f + kFnFlags) & kFuncNative) && Rd<int>(f + kStructScript + 8) == (kind == 5 ? 0 : 72);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// (d)'s virtual call resolves on the object's class: kind 6 counts only on an object of the event's own class
bool OwnClass(const void* self, const void* fn)
{
    __try {
        return Rd<const void*>(static_cast<const uint8_t*>(self) + kObjClass) ==
               Rd<const void*>(static_cast<const uint8_t*>(fn) + kObjOuter);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// MapOpenSplitIcons: the quiet events that come while a list waits (every open: GetDesiredFocusTarget, the focus events; with a
// gamepad also the input method's), let through only with the audited Blueprint body (Kismet, UE 5.3 opcodes), which reads no icon:
//   no body and not native: ProcessEvent does nothing (NoOpEvent; also the pointer events of that kind);
//   BP_GetDesiredFocusTarget: ReturnValue = Self; return (22 bytes);
//   OnMapInputMethodChanged: the parameter, then the class's ubergraph (at 5994 in the game's): SetFilterFocusState(False), the code
//   there and that function's own body checked as for MapPopupSpreadMouseQuiet (d) (its effects come through hooked calls).
// Any other event, or a body another mod replaced: the icons are built first. Read at every such event (a few per open).
bool QuietShape(const void* self, const void* fn)
{
    if (NoOpEvent(fn)) return true;
    __try {
        const uint8_t* const f = static_cast<const uint8_t*>(fn);
        const uint8_t* const s = Rd<const uint8_t*>(f + kStructScript);
        const int n = Rd<int>(f + kStructScript + 8);
        if (!s || (Rd<uint32_t>(f + kFnFlags) & kFuncNative)) return false;
        if (n == 22 && NameIs(fn, g_nameDesiredFocus)) return s[0] == 0x5F && s[10] == 0x17 && s[11] == 0x04 && s[21] == 0x53;
        if (n != 36 || !NameIs(fn, g_nameInputMethod) || s[0] != 0x64 || s[18] != 0x46 || s[27] != 0x1D || s[32] != 0x16 ||
            s[33] != 0x04 || s[34] != 0x0B || s[35] != 0x53)
            return false;
        const uint8_t* const c = UberAt(f, Rd<const uint8_t*>(s + 19), Rd<int>(s + 28), 16);
        return c && FilterFocusFalseAt(f, c) && OwnClass(self, fn);  // (the virtual call resolves on the object's class)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CarryEventOk(uint8_t kind, const void* self, const void* fn, const void* params)
{
    return g_carry.on && (EffMode() & 16) &&
           ((kind == 2 && QuietShape(self, fn)) || (kind == 3 && NullHoverEvent(params)) || (kind == 5 && NoOpEvent(fn)));
}
void PeHook(void* self, void* fn, void* params)
{
    if (IsGt() && !EffMode()) {
        if (!g_inFlush && Outstanding()) CarryNeeded(kWhySafety), DrainAll();
    } else if (IsGt()) {
        int k = 0;
        while (k < g_numPe && g_peFns[k] != fn) ++k;
        if (k == g_numPe && k < 64) {
            g_peFns[k] = fn;
            g_peKind[k] = KindOf(fn);
            if (!g_peKind[k]) g_peKind[k] = MouseKindOf(fn);  // MapPopupSpreadMouseQuiet's kinds 5 / 6 (counted only with the key)
            ++g_numPe;
        }
        uint8_t kind = k < 64 ? g_peKind[k] : KindOf(fn);
        if (k < 64 && (kind == 5 || kind == 6) && !MouseKindStill(fn, kind)) kind = g_peKind[k] = 0;  // S3-6
        if (!g_inFlush && kind != 1 && LaterFor(static_cast<uint8_t*>(self))) LaterBuild(&g_ls.needed);  // MapHiddenListLater
        const bool partsOk = ShownEventOk(kind, self, fn);  // MapShownListParts: markers may be missing during this event
        if (!g_inFlush && kind != 1 && !partsOk && ShownFor(static_cast<uint8_t*>(self))) ShownRest(kWhyEvent + kind);
        if (g_numPend && !g_inFlush && kind != 1) {  // built first, then recorded (S2-1: Flush marks clean)
            if (CarryEventOk(kind, self, fn, params)) ++g_carry.readers;  // MapOpenSplitIcons
            else FlushSeen(static_cast<uint8_t*>(self), kWhyEvent + kind, partsOk);
        }
        bool hoverEv = kind == 3;
        if (!g_inFlush && (kind == 0 || kind >= 3)) {
            if (!(EffMode() & 16)) Disturb();
            else if (hoverEv && NullHoverEvent(params)) ++g_rs.onceHoverNull;  // maponce: does nothing, see kHoverEv
            else if (MouseQuietOn() && (kind == 5 || (kind == 6 && OwnClass(self, fn))))
                ++g_rs.mouseQuietEv;                                               // MapPopupSpreadMouseQuiet (a), (b), (d)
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
        g_fname(&g_nameMouseMove, L"HandleMouseMove", 0);  // MapPopupSpreadMouseQuiet's shape checks (a name not found: no match)
        g_fname(&g_nameFilterFocus, L"SetFilterFocusState", 0);
        g_fname(&g_nameNavigate, L"NavigateToWidget", 0);
        g_fname(&g_nameNotEqualBool, L"NotEqual_BoolBool", 0);
        g_fname(&g_nameGetSubsystem, L"GetGameInstanceSubsystem", 0);
        g_fname(&g_nameDesiredFocus, L"BP_GetDesiredFocusTarget", 0);   // MapOpenSplitIcons (QuietShape)
        g_fname(&g_nameInputMethod, L"OnMapInputMethodChanged", 0);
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
// MapPlayerTurnReuse (worker mapcold, 2026-12-15; S-051): the map's data command sends the list a second time one or two frames
// after the open, sometimes with one value changed: the player marker's rotation (+0x3C). The first list is made before the
// menu's data holds the facing: at a session's first open it has a start value (143.5), after a save load it had the facing of the
// open before the load (5.286 = 302.9 degrees, the list after it 2.614 = 149.8, the real one; mapcold d1, findings "mapall"). One entry differing meant: every marker removed and made again
// (50 ms for 112). With [Fixes] MapPlayerTurnReuse 1 a list that is equal but for that one value of its one player entry (type
// 14) keeps the icons, and the player's icon gets the new entry the way the game gives a new icon its entry: the Blueprint's
// own SetProperties(entry) (OnIconCreated calls it; it stores the entry and runs UpdateMapIcon: switcher, brush, quest colour,
// rotation, each set from the entry alone). Anything else differing: cleared and built anew, as before.
std::atomic<int> g_turnKey{0};
uint64_t g_turns = 0;
bool PlayerTurnOnly(const uint8_t* a, const uint8_t* b)
{
    return a[0x30] == 14 && b[0x30] == 14 && memcmp(a, b, 0x18) == 0 && memcmp(a + 0x28, b + 0x28, 4) == 0 &&
           memcmp(a + 0x30, b + 0x30, 2) == 0 && memcmp(a + 0x34, b + 0x34, 6) == 0 && TextEq(a + 0x18, b + 0x18);
}
void* IconSetProperties(const void* icon);           // the icon's Blueprint SetProperties (one 0x50-byte parameter), or nullptr
void (*g_testSetProps)(void* icon, const uint8_t* entry) = nullptr;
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
        int player = -1, turned = -1;  // turned: the player entry whose rotation alone differs (MapPlayerTurnReuse)
        void* setProps = nullptr;
        for (int i = 0; i < n; ++i) {
            const uint8_t* const key = data + i * 0x60;
            if (!SparseAllocated(self, kOffMap + 0x10, kOffMap + 0x20, i) || !*reinterpret_cast<void* const*>(key + 0x50)) {
                ++g_rs.fbHole;
                return false;
            }
            if (EntryEq(key, arr->data + static_cast<size_t>(i) * 0x50)) {
            } else if (turned < 0 && g_turnKey.load(std::memory_order_relaxed) &&
                       PlayerTurnOnly(key, arr->data + static_cast<size_t>(i) * 0x50) &&
                       (setProps = IconSetProperties(*reinterpret_cast<void* const*>(key + 0x50))) != nullptr) {
                turned = i;
            } else {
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
        if (turned >= 0) {  // MapPlayerTurnReuse: "our run", so that the icon's natives are not taken for a change
            void* const icon = *reinterpret_cast<void* const*>(data + turned * 0x60 + 0x50);
            alignas(16) uint8_t parm[0x50];
            memcpy(parm, arr->data + static_cast<size_t>(turned) * 0x50, 0x50);  // ProcessEvent leaves its parameters to the caller
            ++g_inFlush;
            __try {
                if (g_testSetProps) g_testSetProps(icon, parm);
                else reinterpret_cast<PeFn>(g_processEvent)(icon, setProps, parm);
            } __finally {  // also on a fault (caught below): left raised, every map hook would pass through for the session
                --g_inFlush;
            }
            ++g_turns;
        }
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
    bool inOpen = false;  // MapIconKeepInOpen: kept by a clear while the map is open, its list still to come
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
// a closed map: a later widget at the same address has no kind until its own first list (review maplocalrev S2-1 B)
void ForgetFlag(const uint8_t* self)
{
    for (int i = 0; i < 8; ++i)
        if (g_selfFlag[i].self == self) {
            memmove(g_selfFlag + i, g_selfFlag + i + 1, (7 - i) * sizeof g_selfFlag[0]);
            g_selfFlag[7] = {};
            return;
        }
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
    // MapIconKeepInOpen: clears while the map was open whose icons were kept; those icons: kept, handed to the list that followed, not
    // asked for by it, carried to the next open (the map closed before its list), gone without a list (0 unless switched off);
    // clears of an already empty map (nothing to keep, the waiting icons stay)
    uint64_t inOpen, inOpenKept, inOpenHanded, inOpenLeft, inOpenCarried, inOpenGone, inOpenEmpty;
} g_ks{};
bool g_listLeftovers = false;  // DropKind at the end of a list: what that list did not ask for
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
void LargestKeptIcon(float* w, float* h)  // MapOpenSplitIcons (CarryFinderMisses, under its __try)
{
    *w = *h = 0;
    for (int i = 0; i < g_numKept; ++i) {
        if (!LiveItem(g_kept[i].obj, nullptr)) continue;
        const float* const g = g_hit.cachedGeometry(g_kept[i].obj);
        if (!g) continue;
        if (!(g[0] <= *w)) *w = g[0];  // (a NaN stays: then nothing is let through)
        if (!(g[1] <= *h)) *h = g[1];
    }
}
// Same object as when serial was noted? The engine gives an object its serial number only when the first weak pointer to it is
// made (0 until then), so a noted 0 says nothing; the callers also compare the object (and its class, or hold it rooted).
bool SameSerial(const KItem* it, int32_t serial) { return it->serial == serial || !serial; }
void Unroot(const Kept& k)
{
    KItem* const it = KItemAt(k.index);
    if (it && it->object == k.obj && SameSerial(it, k.serial)) _InterlockedAnd(reinterpret_cast<volatile long*>(&it->flags), ~kRootBit);
}
NameId NameOf(const void* obj);
void DropAt(int i)
{
    if (g_kept[i].inOpen) ++(g_listLeftovers ? g_ks.inOpenLeft : g_ks.inOpenGone);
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
// mapbuild13 (S-051 design L2, findings mapdesign F3): the cache was a linear scan of up to 384 entries on every call (PropOff
// ~5.1 ms per kept map open at 363 icons, ~5 ms per close with CollectTree / SlateWhyNot); now an open-addressing table on the
// same key (class pointer, name pointer) with the same contents: the first look-up of a key walks the class chain as before
// and stores the result (found or not), every later one returns it. Same offsets, same sizes, same "not found" line once per key
// (results identical; only the search for the cached entry is faster). Game thread only, as before.
struct PropKey {
    const void* cls;
    const char* name;
    int off, size;
};
constexpr int kPropSlots = 2048;               // power of two; filled up to kPropMax (load <= 3/4)
constexpr int kPropMax = kPropSlots * 3 / 4;
PropKey g_props[kPropSlots];
int g_numProps = 0;
uint32_t PropSlot(const void* cls, const char* name)
{
    uint64_t h = reinterpret_cast<uintptr_t>(cls) * 0x9E3779B97F4A7C15ull ^ reinterpret_cast<uintptr_t>(name) * 0xC2B2AE3D27D4EB4Full;
    h ^= h >> 29;
    return static_cast<uint32_t>(h) & (kPropSlots - 1);
}
// the cached entry of (cls, name), or nullptr (then *slot = the free slot to store it in, or -1 when the table is full)
const PropKey* PropCacheFind(const void* cls, const char* name, int* slot)
{
    *slot = -1;
    if (!cls || !name) return nullptr;  // never stored (a null key marks a free slot)
    for (uint32_t i = PropSlot(cls, name), n = 0; n < static_cast<uint32_t>(kPropSlots); i = (i + 1) & (kPropSlots - 1), ++n) {
        const PropKey& k = g_props[i];
        if (!k.cls) {
            if (g_numProps < kPropMax) *slot = static_cast<int>(i);
            return nullptr;
        }
        if (k.cls == cls && k.name == name) return &k;
    }
    return nullptr;
}
bool PropCacheAdd(int slot, const void* cls, const char* name, int off, int size)
{
    if (slot < 0 || slot >= kPropSlots || !cls || !name || g_props[slot].cls) return false;
    g_props[slot] = PropKey{cls, name, off, size};
    ++g_numProps;
    return true;
}
int PropOff(const void* obj, const char* name, int* size = nullptr, bool quiet = false)
{
    const uint8_t* cls = nullptr;
    __try {
        cls = *reinterpret_cast<const uint8_t* const*>(static_cast<const uint8_t*>(obj) + kObjClass);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    int slot = -1;
    if (const PropKey* const k = PropCacheFind(cls, name, &slot)) {
        if (size) *size = k->size;
        return k->off;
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
    const bool stored = PropCacheAdd(slot, cls, name, off, sz);
    if (off < 0 && !quiet && stored) Log("[mapkeep] property %s not found on class %p", name, cls);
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

// close (or, with MapIconKeepInOpen, a clear while the map is open): the game's clear, then its icons are kept (game thread, from ClearHook)
void KeepClear(uint8_t* self, uint8_t flag, bool inOpen = false)
{
    ++(inOpen ? g_ks.inOpen : g_ks.closes);
    if (!inOpen && IconCount(self) == 0) {
        // the map closes between a clear while it was open and the list after it: those icons are what this close would keep
        bool carried = false;
        for (int i = 0; i < g_numKept; ++i)
            if (g_kept[i].inOpen && g_kept[i].flag == flag) {
                g_kept[i].inOpen = false;
                ++g_ks.inOpenCarried;
                carried = true;
            }
        if (carried) return g_origClear(self);
    }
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
    if (!g_clearPartial) {
        DropKind(flag);  // a second close of the same kind without an open between: the older set goes
    } else {  // the list had taken only some of them: the others are still the last open's, for the next list (review maplocalrev2 S2-4)
        for (int i = 0; i < g_numKept; ++i)
            if (g_kept[i].flag == flag && g_kept[i].inOpen && !inOpen) g_kept[i].inOpen = false, ++g_ks.inOpenCarried;
    }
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
        g_kept[g_numKept++] = Kept{icons[i], idx, it->serial, cls, nm, flag, pins[i], inOpen};
        if (pins[i].ctrl) ++slateNow;
        pins[i] = Pin{};
        ++g_ks.kept;
        if (inOpen) ++g_ks.inOpenKept;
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
// lab MapIconKeepFault 1-3 (4-5: ShiftedCameras, 6: MapLocalCaptureFault, 7: LaterBuild): one deliberate mistake in the next list that takes back icons kept by a clear while the map was open, and only
// with the verify mode on, whose fresh build then replaces them: proves that the compare can fail. 1 = the first icon keeps a field
// the reset would have restored (opacity 0.5), 2 = its build half after the canvas add is left out, 3 = the first two icons swapped.
// 0 in the public build: FaultIs is false and the branches go.
inline bool FaultIs(int) { return false; }
void FaultBegin() {}
void FaultOnce() {}
// the add hook (bit 16): the icon's pending build half after AddChildToCanvas (game thread)
void* AddIconHook(void* canvas, void* content)
{
    void* const r = g_origAdd(canvas, content);
    if (g_numPendBuild && content && IsGt())
        for (int i = 0; i < g_numPendBuild; ++i)
            if (g_pendBuild[i] == content) {
                g_pendBuild[i] = g_pendBuild[--g_numPendBuild];
                ++g_ks.slateAfterAdd;
                if (FaultIs(2)) FaultOnce();
                else ReplayBuild(content);
                break;
            }
    return r;
}
// an icon taken out of our keeping, renamed into the new map: its held Slate and fields as stock has them right after CreateWidget
// (HandOut's kept icons and MapIconAhead's spares alike)
void FinishHandOut(void* owner, void* obj, Pin pin, const VIcon& tpl)
{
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
        if (FaultIs(1)) {
            const int off = PropOff(obj, "RenderOpacity");
            if (off > 0) *reinterpret_cast<float*>(static_cast<uint8_t*>(obj) + off) = 0.5f;
            FaultOnce();
        } else {
            ResetToFresh(obj, tpl);
        }
        g_pendBuild[g_numPendBuild++] = obj;
    } else {
        ResetToFresh(obj, tpl);  // as stock leaves a new icon before OnIconCreated (S2-2)
    }
    if (g_numHanded < 1024) {
        g_handedPin[g_numHanded] = pin;
        pin = Pin{};
        g_handedList[g_numHanded++] = obj;
    }
    QueueRelease(pin);
    ++g_ks.handed;
    g_usedThisList = true;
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
        if (!it || it->object != k.obj || !SameSerial(it, k.serial) || (it->flags & kBadItem) || PtrField(k.obj, kObjClass) != k.cls) {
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
        const bool inOpen = k.inOpen;
        Unroot(k);
        g_kept[i] = g_kept[--g_numKept];
        if (!ok) {
            ++g_ks.renameFail;
            if (inOpen) ++g_ks.inOpenGone;
            QueueRelease(pin);
            return nullptr;  // unrooted: the game makes a new one
        }
        const NameId got = NameOf(obj);
        if ((got.index != want.index || got.number != want.number) && !FaultIs(3)) {  // the name is taken in the new tree: stock would differ
            ++g_ks.nameDiff;
            if (inOpen) ++g_ks.inOpenGone;
            __try {
                g_rename(obj, nullptr, Outermost(owner), kRenFlags);  // out of the tree again, unrooted: GC takes it
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
            QueueRelease(pin);
            return nullptr;
        }
        if (inOpen) ++g_ks.inOpenHanded;
        FinishHandOut(owner, obj, pin, *tpl);
        return obj;
    }
    return nullptr;
}
// ---- shared by the three levers below (worker mapcold, 2026-12-15; game thread) ----
// a UFunction of obj's class chain by name (Children +0x48, Next +0x28), or nullptr
void* FindFunc(const void* obj, const char* name)
{
    if (!obj || !g_kpool.load(std::memory_order_acquire)) return nullptr;
    __try {
        for (const uint8_t* c = *reinterpret_cast<const uint8_t* const*>(static_cast<const uint8_t*>(obj) + kObjClass); c;
             c = *reinterpret_cast<const uint8_t* const*>(c + 0x40))
            for (const uint8_t* f = *reinterpret_cast<const uint8_t* const*>(c + 0x48); f; f = *reinterpret_cast<const uint8_t* const*>(f + 0x28)) {
                char nm[96];
                KName(f, nm, sizeof nm);
                if (!_stricmp(nm, name)) return const_cast<uint8_t*>(f);
            }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return nullptr;
}
bool FuncShape(const void* fn, int parms, int size)
{
    if (!fn) return false;
    __try {
        return *(static_cast<const uint8_t*>(fn) + kFnNumParms) == parms &&
               *reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(fn) + kFnParmsSize) == size;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void* IconSetProperties(const void* icon)
{
    if (g_testSetProps) return const_cast<void*>(icon);
    if (!g_processEvent) return nullptr;
    void* const fn = FindFunc(icon, "SetProperties");
    if (FuncShape(fn, 1, 0x50)) return fn;
    static bool logged = false;
    if (!logged) Log("[mapspread] MapPlayerTurnReuse: the icon's SetProperties is not the known one: the list is built anew, as without the key");
    logged = true;
    return nullptr;
}
// 1 = w sits on a page of a widget switcher that is not the active one, 0 = on screen as far as the switchers go, -1 = not readable
int (*g_testHidden)(const void* w) = nullptr;
int HiddenPage(void* w)
{
    if (g_testHidden) return g_testHidden(w);
    bool seen = false;
    for (int d = 0; w && d < 48; ++d) {
        void* const slot = PtrField(w, PropOff(w, "Slot", nullptr, true));
        void* const parent = slot ? PtrField(slot, PropOff(slot, "Parent", nullptr, true)) : nullptr;
        if (!parent) {  // the root of a user widget's tree: its outer is the WidgetTree, whose outer is that user widget
            void* const tree = PtrField(w, kObjOuter);
            void* const user = PtrField(tree, kObjOuter);
            if (!user || user == w || !IsUserWidget(user)) break;
            w = user;
            continue;
        }
        const int ai = PropOff(parent, "ActiveWidgetIndex", nullptr, true);
        if (ai >= 0) {
            seen = true;
            const int so = PropOff(parent, "Slots", nullptr, true);
            if (so < 0) return -1;
            __try {
                const int active = *reinterpret_cast<const int*>(static_cast<const uint8_t*>(parent) + ai);
                void* const* const sl = *reinterpret_cast<void* const* const*>(static_cast<const uint8_t*>(parent) + so);
                const int ns = *reinterpret_cast<const int*>(static_cast<const uint8_t*>(parent) + so + 8);
                if (!sl || active < 0 || active >= ns || ns > 256) return -1;
                if (sl[active] != slot) return 1;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                return -1;
            }
        }
        w = parent;
    }
    return seen ? 0 : -1;
}

// ---- MapHiddenListLater (see Later) ----
bool LaterAlive()
{
    KItem* const it = KItemAt(g_later.index);
    return it && it->object == g_later.p.self && SameSerial(it, g_later.serial) && !(it->flags & kBadItem);
}
void LaterDrop(uint64_t* why)
{
    if (!g_later.on) return;
    ++*why;
    Pending p = g_later.p;
    g_later = Later{};
    DestroyList(p.list);
}
// the waiting list's estimated cost: icons ready for it (kept ones of its kind, spares) and icons to be made
int g_testReady = -1;
int AheadLeft();
double LaterEstimate(int n)
{
    int ready = g_testReady >= 0 ? g_testReady : AheadLeft();
    if (g_testReady < 0)
        for (int i = 0; i < g_numKept; ++i) ready += g_kept[i].flag == g_later.p.flag;
    if (ready > n) ready = n;
    return (ready * kIconWarmMs + (n - ready) * kIconColdMs) * g_laterScale;
}
// L2 (+ 4, see Later): can it act at all? Bit 4, MapPopupSpread + 16 and both natives' ids known (the audited exe). The one test for
// LaterPass and for MapOpenSplit's readiness and frame-2 prediction (review revL2 S2-1: not the ini bit alone; else = value 1).
bool MapHiddenListPasses()
{
    return (g_laterKey.load(std::memory_order_relaxed) & 4) && (g_mode.load(std::memory_order_relaxed) & 16) && g_idSetZoom >= 0 &&
           g_idRequestPos >= 0;
}
// L2: may this native on the widget whose list is set aside run without that list?
bool LaterPass(uint8_t* self, int id, int mode)
{
    if (!MapHiddenListPasses() || !(mode & 16) || id < 0 || (id != g_idSetZoom && id != g_idRequestPos)) return false;
    if (!LaterFor(self) || g_later.done || !LaterAlive() || IconCount(self) != 0 || HiddenPage(self) != 1) return false;
    if (!g_later.passed) g_later.passed = true, g_later.passId = id;
    ++g_ls.passed;
    MS_EV("pre %d %s passes the list set aside", id, IdName(id));
    return true;
}
void LaterBuild(uint64_t* why, int part)
{
    if (!g_later.on) return;
    if (!LaterAlive()) return LaterDrop(&g_ls.gone);  // the map went away: nothing to build the icons in
    // L2: owed after a pass: the list (and its recorded size pass) with the zoom of when it was set aside, as stock built it then
    const bool owed = g_later.passed;
    const int owedId = g_later.passId;
    float zoomAt[3], zoomNow[3]{};
    memcpy(zoomAt, g_later.zoomAt, sizeof zoomAt);
    const int from = g_later.done, total = g_later.p.list.num;
    const bool more = part > 0 && from + part < total;
    const int n = more ? part : total - from;
    ++*(more ? &g_ls.parts : why);
    g_ls.entries += static_cast<uint64_t>(n);
    Pending p = g_later.p;
    const uint64_t at = g_later.at;
    const double est = LaterEstimate(n);
    const MapIconWork work = g_work;
    if (more) g_later.done += n, p.list.num = from + n;
    else g_later = Later{};
    g_laterBuiltAt = g_frame;
    const uint64_t t0 = NowUs();
    if (from || more) g_listTotal = total;
    g_listMore = more;
    g_laterCalmBuild = why == &g_ls.calm;
    float* const zf[3] = {reinterpret_cast<float*>(p.self + kOffZoom), reinterpret_cast<float*>(p.self + kOffZoomMin),
                          reinterpret_cast<float*>(p.self + kOffZoomMax)};
    bool zoomSet = false;
    if (owed) {
        if (!from) ++g_ls.owedBuilt;
        for (int k = 0; k < 3; ++k) memcpy(&zoomNow[k], zf[k], 4), zoomSet |= memcmp(&zoomNow[k], &zoomAt[k], 4) != 0;
        if (zoomSet)
            for (int k = 0; k < 3; ++k) memcpy(zf[k], &zoomAt[k], 4);
    }
    RunKept(p, from, more);
    if (zoomSet) {  // the zoom of now back, unless the build wrote one itself (a handler; review revL2 S3-2): that one stays, as in stock
        bool kept = true;
        for (int k = 0; k < 3; ++k) kept &= memcmp(zf[k], &zoomAt[k], 4) == 0;
        if (kept)
            for (int k = 0; k < 3; ++k) memcpy(zf[k], &zoomNow[k], 4);
    }
    g_laterCalmBuild = false;
    g_listTotal = 0;
    g_listMore = false;
    g_work = work;  // not a part of the open: MapOpenSplit reads g_work as the open's icon cost (review mapcoldrev S3-5)
    const double ms = (NowUs() - t0) / 1000.0;
    if (est > 0) {
        const double s = (g_laterScale + ms / (est / g_laterScale)) / 2;
        g_laterScale = s < 1 ? 1 : s > 4 ? 4 : s;
    }
    static int logged = 0;
    if (logged++ < 6)
        Log("[mapspread] MapHiddenListLater: the hidden map's %d markers%s built %llu frames later (%s), %.1f ms (estimated %.1f)", n,
            more ? " (a part of them)" : from ? " (the last part)" : "", static_cast<unsigned long long>(g_frame - at), why == &g_ls.calm ? "a calm frame" : why == &g_ls.shown ? "its page came up"
            : "its map was touched", ms, est);
    static int owedLogged = 0;
    if (owed && !from && owedLogged++ < 6)
        Log("[mapspread] MapHiddenListLater + 4: the list let pass by %s was needed before its clear (%s): built with the zoom of before that call%s",
            owedId == g_idSetZoom ? "SetMapZoom" : "the position request", why == &g_ls.calm ? "a calm frame" : why == &g_ls.shown ? "its page came up"
            : "its map was touched", zoomSet ? " (it had changed)" : "");
}
// LoopHook, in the frame's pairing run: true = set aside
bool LaterTake(uint8_t* self, const TArr* arr, uint8_t flag)
{
    if (!g_laterKey.load(std::memory_order_relaxed) || g_later.on || !g_objArray || (!g_peSlot && !g_testAnyCaller)) return false;
    const WState* const w = Ws(self, false);
    if ((w && w->built) || IconCount(self) != 0 || HiddenPage(self) != 1) return false;
    int32_t idx = -1;
    KItem* const it = LiveItem(self, &idx);
    if (!it) return false;
    Pending p{};
    p.self = self;
    p.list = CopyList(*arr);
    p.flag = flag;
    if (!p.list.data) return false;  // out of memory: as without the key
    g_later.on = true;
    g_later.p = p;
    g_later.index = idx;
    g_later.serial = it->serial;
    g_later.at = g_frame;
    memcpy(&g_later.zoomAt[0], self + kOffZoom, 4);  // L2: an owed build uses the zoom of now (review revL2 S3-1)
    memcpy(&g_later.zoomAt[1], self + kOffZoomMin, 4);
    memcpy(&g_later.zoomAt[2], self + kOffZoomMax, 4);
    ++g_ls.held;
    return true;
}
double g_lastBusyMs = -1;  // the newest whole frame's interval without the frame cap's wait
double g_testBusyMs = -1;  // self-test
int64_t g_testPageUs = -1;
void LaterStep(bool frameEnd)
{
    if (frameEnd) {
        static uint64_t last = 0;
        const uint64_t now = NowUs();
        const double iv = last ? (now - last) / 1000.0 : -1, sl = static_cast<double>(NpcPacingLastSleepUs()) / 1000.0;
        g_lastBusyMs = g_testBusyMs >= 0 ? g_testBusyMs : iv > sl ? iv - sl : iv;
        last = now;
    }
    if (!g_later.on || g_inFlush) return;
    if (!LaterAlive()) return LaterDrop(&g_ls.gone);
    if (HiddenPage(g_later.p.self) != 1) return LaterBuild(&g_ls.shown);
    if (!frameEnd) return;
    const int key = g_laterKey.load(std::memory_order_relaxed);
    if (!key) return LaterBuild(&g_ls.needed);
    if ((key & 3) == 2 || g_frame - g_later.at < kLaterMin || g_lastBusyMs < 0) return;  // 2: lab, see above (+ 4: L2)
    if (g_shown.on) return;  // MapShownListParts: the map on screen first
    int32_t named = 0, mode = 0;
    if (g_testBusyMs < 0 && ReadMenuFreeze(&named, &mode) && mode == 1) return;  // a loading screen: the map is about to go
    if ((g_testPageUs >= 0 ? g_testPageUs : static_cast<int64_t>(MenuPageAheadEndUs())) > 1000) ++g_ls.pageBuild;  // a spare page was made just now
    else {  // the whole rest if it is short, else as much as a part may take
        const int left = g_later.p.list.num - g_later.done;
        int n = left;
        while (n > kLaterSliceMin && (LaterEstimate(n) > kLaterSliceMs || g_lastBusyMs + LaterEstimate(n) > kLaterRoomMs)) --n;
        if (g_lastBusyMs + LaterEstimate(n) > kLaterRoomMs) ++g_ls.noRoom;
        else LaterBuild(&g_ls.calm, n < left ? n : 0);
    }
}

// ---- MapShownListParts (see Shown) ----
const char* AheadCurrent();
bool ShownAlive()
{
    KItem* const it = KItemAt(g_shown.index);
    return it && it->object == g_shown.p.self && SameSerial(it, g_shown.serial) && !(it->flags & kBadItem);
}
void ShownDrop(uint64_t* why)
{
    if (!g_shown.on) return;
    ++*why;
    Pending p = g_shown.p;
    g_shown = Shown{};
    DestroyList(p.list);
}
// markers of a world list that no kept icon and no spare is there for
int ShownMissing(int total)
{
    int ready = g_testReady;
    if (ready < 0) {
        ready = AheadLeft() > 0 && !AheadCurrent() ? AheadLeft() : 0;
        if (!g_dropSlices)
            for (int i = 0; i < g_numKept; ++i) ready += g_kept[i].flag == 0;
    }
    return total - ready;
}
ShownHad ShownThere()  // the markers of the waiting list that are on the map
{
    ShownHad h;
    h.self = g_shown.p.self;
    h.at.resize(static_cast<size_t>(g_shown.done));
    for (size_t i = 0; i < h.at.size(); ++i) {
        const uint8_t* const e = g_shown.p.list.data + i * 0x50;
        memcpy(h.at[i].place, e, 16);
        h.at[i].type = e[0x30];
    }
    return h;
}
// The order the entries are built in: the player's own markers (types 13 to 15), then those that were on the map before a clear (had), then
// the others; in each group by distance from the player, equal ones as in the list. Returns how many the first part must hold (0: any).
int ShownOrder(TArr& a, const ShownHad* had)
{
    struct Key {
        int group;
        double far2;
        int at;
    };
    const size_t n = static_cast<size_t>(a.num);
    double c[2] = {}, at[2];
    bool player = false;
    for (size_t i = 0; i < n && !player; ++i)
        if (a.data[i * 0x50 + 0x30] == 14) memcpy(c, a.data + i * 0x50, 16), player = true;
    std::vector<Key> k(n);
    int must = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* const e = a.data + i * 0x50;
        memcpy(at, e, 16);
        const double d = player ? (at[0] - c[0]) * (at[0] - c[0]) + (at[1] - c[1]) * (at[1] - c[1]) : 0;
        const bool own = e[0x30] >= 13 && e[0x30] <= 15;
        const bool was = !own && had && std::any_of(had->at.begin(), had->at.end(), [&](const ShownHad::At& h) { return h.type == e[0x30] && !memcmp(h.place, e, 16); });
        must += had && (own || was);
        k[i] = Key{own ? 0 : was ? 1 : 2, d >= 0 && d < 1e300 ? d : 1e300, static_cast<int>(i)};  // (not a number: last)
    }
    std::stable_sort(k.begin(), k.end(), [](const Key& x, const Key& y) { return x.group != y.group ? x.group < y.group : x.far2 < y.far2; });
    const std::vector<uint8_t> was(a.data, a.data + n * 0x50);  // moved as bytes, as the engine moves its array elements
    for (size_t i = 0; i < n; ++i) memcpy(a.data + i * 0x50, was.data() + static_cast<size_t>(k[i].at) * 0x50, 0x50);
    return must;
}
// the next n entries (0 = all that are left); the size pass is the caller's unless these were the last
void ShownBuild(int n)
{
    const int from = g_shown.done, total = g_shown.p.list.num;
    if (n <= 0 || n > total - from) n = total - from;
    const bool more = from + n < total;
    Pending p = g_shown.p;
    p.list.num = from + n;
    const bool firstPart = g_shown.fresh;
    const MapIconWork work = g_work;
    if (more) g_shown.done += n;
    else g_shown = Shown{};
    ++g_ss.steps;
    g_ss.entries += static_cast<uint64_t>(n);
    g_listTotal = total;
    g_listMore = more;
    g_laterCalmBuild = g_shownPart = from > 0;
    RunKept(p, from, more);
    g_laterCalmBuild = g_shownPart = false;
    g_listTotal = 0;
    g_listMore = false;
    if (!firstPart) g_work = work;             // only the first part is a part of the open (LaterBuild, review mapcoldrev S3-5)
    else if (from) g_work.lists = work.lists;  // ... and one list
    MarkPart(p.self);                          // its order is not the list's: a list like it is never taken for unchanged
}
void ShownSize()
{
    if (!g_shown.on || !g_shown.p.size) return;
    const Pending p = g_shown.p;
    const uint64_t t0 = NowUs();
    ++g_inFlush;
    RunSize(p);
    --g_inFlush;
    g_shown.sizeMs = (NowUs() - t0) / 1000.0;
    if (g_shown.sizeMs > g_shown.sizeMaxMs) g_shown.sizeMaxMs = g_shown.sizeMs;
}
// Is the map self the game's own? Its page (the object up the outer chain that holds both map pages) is asked for the print MapOpenSplit
// allows. No page found: no.
int g_testShownStock = 1;  // self-test
bool ShownStock(uint8_t* self)
{
    if (g_testAnyCaller) return g_testShownStock != 0;
    void* o = PtrField(self, kObjOuter);
    for (int d = 0; o && d < 8; ++d, o = PtrField(o, kObjOuter)) {
        const int at = PropOff(o, "WorldMapPage", nullptr, true);
        if (at < 0) continue;
        void* const part = PtrField(o, at);
        return part && PtrField(part, PropOff(part, "MapWidget", nullptr, true)) == self && MapOpenSplitMapStock(o, reinterpret_cast<void*>(g_fname));
    }
    return false;
}
bool ShownLog()
{
    static int logged = 0;
    return logged++ < 12;
}
bool ShownTake(Pending& p)
{
    if (!g_shownKey.load(std::memory_order_relaxed) || g_shown.on || p.flag != 0 || !(EffMode() & 16) || !g_hit.cachedGeometry || !g_objArray)
        return false;
    const int total = p.list.num, missing = ShownMissing(total);
    if (missing <= kShownMissing || IconCount(p.self) != 0 || HiddenPage(p.self) == 1) return false;
    if (!ShownStock(p.self)) {
        if (!g_ss.notStock++) Log("[mapspread] MapShownListParts: the map is not the one of the game version we know (a map or UI mod?): its markers are made at once, as with 0");
        return false;
    }
    int32_t idx = -1;
    KItem* const it = LiveItem(p.self, &idx);
    if (!it) return false;
    const int had = ShownOrder(p.list, g_shownHad.self == p.self ? &g_shownHad : nullptr);  // those on the map before the clear: they stay
    g_shownHad = ShownHad{};
    g_shown = Shown{};
    g_shown.on = g_shown.fresh = true;
    g_shown.p = p;
    g_shown.index = idx;
    g_shown.serial = it->serial;
    ++g_ss.lists;
    const uint64_t t0 = NowUs();
    do ShownBuild(kShownStep);
    while (g_shown.on && (g_shown.done < had || NowUs() - t0 < g_shownFirstUs));
    const int now = g_shown.on ? g_shown.done : total;
    ShownSize();
    if (!g_shown.on) ++g_ss.finished;
    if (ShownLog())
        Log("[mapspread] MapShownListParts: %d markers on the map shown, %d not ready: the %d nearest the player made now, %.1f ms, the rest in parts", total,
            missing, now, (NowUs() - t0) / 1000.0);
    return true;
}
void ShownRest(int why)
{
    if (!g_shown.on) return;
    if (!ShownAlive()) return ShownDrop(&g_ss.gone);
    const int left = g_shown.p.list.num - g_shown.done, frames = g_shown.frames;
    ++g_ss.needed;
    g_laterBuiltAt = g_frame;
    const uint64_t t0 = NowUs();
    ShownBuild(0);
    if (ShownLog())
        Log("[mapspread] MapShownListParts: the last %d markers made at once, %.1f ms, after %d parts: %s needs them all", left, (NowUs() - t0) / 1000.0,
            frames, MapPopupSpreadReaderName(why));
}
// Before the hover finder: the waiting markers within reach of the cursor. false = not known (then all of them).
bool ShownNear()
{
    int m = 0;
    __try {
        CursorReach r{};
        if (!CursorReachOf(g_shown.p.self, &r)) return false;
        uint8_t* const d = g_shown.p.list.data;
        uint8_t e[0x50];
        for (int k = g_shown.done; k < g_shown.p.list.num; ++k) {
            if (OutOfReach(r, d + static_cast<size_t>(k) * 0x50, kShownNear)) continue;
            uint8_t* const to = d + static_cast<size_t>(g_shown.done + m) * 0x50;  // to the front of the rest, the others move up
            memcpy(e, d + static_cast<size_t>(k) * 0x50, 0x50);
            memmove(to + 0x50, to, static_cast<size_t>(k - g_shown.done - m) * 0x50);
            memcpy(to, e, 0x50);
            ++m;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!m) return true;
    g_ss.atCursor += static_cast<uint64_t>(m);
    ShownBuild(m);
    ShownSize();
    return true;
}
bool ShownIdOk(int id)
{
    return id == 2 || id == 6 || id == 10 || (id >= 100 && (id == g_idMouseMove || id == g_idPlayerPos || id == g_idRequestPos || id == g_idSetZoom));
}
// Does this native need every marker? (one of the icon filter or of an icon: yes; of the page's other map: no)
bool ShownNeeds(uint8_t* self, int id, int mode)
{
    if (!(mode & 16) || !MapWidgetId(id)) return true;
    if (!ShownFor(self)) return false;
    if (!ShownIdOk(id)) return true;
    return id == 2 && (!ShownAlive() || !ShownNear());
}
bool ShownEventOk(uint8_t kind, const void* self, const void* fn)
{
    return (EffMode() & 16) && (kind == 2 || kind == 3 || kind == 5 || (kind == 6 && OwnClass(self, fn)));
}
// Frame end, after LaterStep(true) (g_lastBusyMs: the frame that has just ended): the next part. Always one step at least, so that the
// map is complete after a bounded number of frames.
void ShownStep()
{
    if (!g_shown.on || g_inFlush) return;
    if (!ShownAlive()) return ShownDrop(&g_ss.gone);
    if (!g_shownKey.load(std::memory_order_relaxed)) return ShownRest(kWhySafety);
    if (g_shown.fresh) {
        g_shown.fresh = false;
        g_shownLastMs = 0;
        return;
    }
    int32_t named = 0, mode = 0;
    if (g_testBusyMs < 0 && ReadMenuFreeze(&named, &mode) && mode == 1) return;  // a loading screen: the map is about to go
    // the size pass that follows the part takes its time off the part's (its last time: it grows with the markers there)
    const double size = g_shown.p.size ? g_shown.sizeMs : 0;
    double ms = g_lastBusyMs >= 0 ? kLaterRoomMs - (g_lastBusyMs - g_shownLastMs) - size : 0;
    if (ms < kShownPartMs) ms = kShownPartMs;
    if (ms > kShownMaxMs - size) ms = kShownMaxMs - size;
    const int total = g_shown.p.list.num, frames = ++g_shown.frames;
    double longest = g_shown.longestMs;
    const double sizeMax = g_shown.sizeMaxMs;
    ++g_ss.frames;
    g_laterBuiltAt = g_frame;
    const uint64_t t0 = NowUs();
    double one = 0, all = 0;
    do {
        ShownBuild(kShownStep);
        const double t = (NowUs() - t0) / 1000.0;
        one = t - all, all = t;
    } while (g_shown.on && !g_testShownStep && all + one <= ms);
    ShownSize();
    g_shownLastMs = (NowUs() - t0) / 1000.0;
    if (g_shownLastMs > longest) longest = g_shownLastMs;
    if (g_shown.on) {
        g_shown.longestMs = longest;
        return;
    }
    ++g_ss.finished;
    if (ShownLog())
        Log("[mapspread] MapShownListParts: all %d markers are on the map after %d parts, the longest %.1f ms (the size pass in it up to %.1f ms)", total, frames,
            longest, sizeMax);
}

// ---- MapIconAhead (worker mapcold, 2026-12-15; S-051; design mapdesign L4) ----
// The first map open after every door, fast travel and save load makes each marker's icon anew: MapIconKeep's kept icons
// belong to the world that was left (their player context, their cached world) and go when the loading screen begins. A new
// icon costs ~0.37 ms (its widget tree from the class archetype ~0.25, its Slate tree ~0.1) against ~0.1 for a kept one: 42 ms
// for 112 markers, plus 10 ms for a local list of 32 (findings "mapcold").
// With [Fixes] MapIconAhead 1 (needs MapIconKeep) as many icons as the last world map list needed are made behind the loading screen,
// once the player's controller is in the destination world (a travel inside one world: once its area is in, StreamBehindDestinationUp), at
// most g_aheadSliceUs per frame, a quarter of that once the fade to the game has begun, until the loading screen's freeze ends: the game's own UUserWidget::CreateInstanceInternal with the arguments its CreateWidget passes (class, the world and
// the local player; outer /Engine/Transient and no name until the icon is used), then the game's own UWidget::TakeWidget.
// Like the kept icons they are rooted and their Slate tree is held by our reference. At a build of the map's list an icon no
// kept one serves gets a spare: renamed into the map's widget tree to exactly the name the game asks for (tested first:
// REN_Test; a taken name or any doubt = the game's own CreateWidget), then finished as a kept icon is (FinishHandOut:
// NativeDestruct, the new-icon fields, the rebuild after the canvas add).
// Are they what the game would make now? Per list, the first icon a spare could serve is still the game's own, and its
// new-icon fields must equal those the first spare had when it was made (a changed UI scale or setting): else all spares go.
// The controller and the world must be the ones they were made for. All go: at the next loading screen (made again behind it),
// after a loading screen that ended unseen (a fade to the game that is not the own one: an interior's freeze ends ~0.5 s before its fade,
// so one more is expected then), when a setting they could depend on was really changed (mapicondrop 2026-12-25, AheadSettings below;
// before, every look at the settings page let them go, and Esc builds that page), with the key off. Nothing is
// made before the session's first map open (no class, no player known). Nothing of the game's state changes: icons without
// data that are in no tree and not shown.
// Before the session's first map opening (mapfirst, 2026-12-15) there is no last list. Then the number comes from the old engine's own
// marker lists (map_marker_count.cpp: the places known now in the world the map would show; asked until two reads kFirstApart frames
// apart agree), and the marker class and the player from the map page that MapPageAhead has made behind the same loading screen
// (AheadFirst). That page's map parts and marker class must be the game's own (MapOpenSplitMapStock), else nothing is made. Without a
// page, a number or a loaded game: nothing, as before. Not opened for kFirstKeepUs: they go. The first list that is built is the
// "last list" from then on.
// Known misses, all safe (the game makes its icons as without the key): a second travel under the same loading screen (the
// world is not looked at again once all are made; the hand-out finds another world and lets them go); no controller in the
// loading screen's first frame (the world being left is not known then, so they can be made in it); a travel that keeps the
// world object with StreamBehindLoadingScreen off and no frame of its fade under the freeze (none made, logged); a save with other known places than the last one's (too many or too few).
// Bits (mapsplitfirst, 2026-12-17; S-051 levers L1 and C2 of the mapindoor-red design): 1 = on as above. + 2 (L1): the local map's
// list gets spares too (as many as its last list had), and MapIconsReady counts only the list of the map the open shows: on the local
// page with MapHiddenListLater on, the world map's list is set aside and built later in calm frames, so the world list's count is the
// wrong test there (7 of 7 first opens after a door were refused for "too few spare markers": the local list had taken 2-5 of the world
// count's spares just before the decision). + 4 (C2): spares still missing when the loading screen's freeze ends are made after it,
// kFinishUs per frame end (after LaterStep, judged on the frame just ended): freely while the screen's fade is still to come, after it
// only once kFinishCalm frames in a row left room (busy + kFinishUs <= kLaterRoomMs, MapHiddenListLater's room) and no spare page was
// made in that frame end, until the count is reached, the spares go, or any map list is built after the screen (the game then made the
// rest itself; for good); and MapIconsReady accepts up to kShortMax missing ones (MapOpenSplit's prediction adds 0.4 ms each and decides). Spares are
// the same objects either way; what is made later is made by the same calls, for the same world, controller and class.
using CreateInternalFn = void* (*)(void* outer, void* cls, uint64_t name, void* world, void* lp);
using TakeWidgetFn = void* (*)(void* widget, Pin* out);
CreateInternalFn g_createInternal = nullptr;
TakeWidgetFn g_takeWidget = nullptr;
std::atomic<bool> g_aheadWanted{false};
std::atomic<int> g_aheadKey{0};
constexpr int kMaxAhead = 512, kAheadAfter = 31;  // frames behind the loading screen first (MenuPageAhead's rule: 31)
uint64_t g_aheadSliceUs = 8000;
struct ObjRef {
    void* obj = nullptr;
    int32_t index = -1, serial = 0;
};
struct Ahead {
    ObjRef lp, cls;
    void* holder = nullptr;  // /Engine/Transient (GTransientPackage: never collected)
    int last[2] = {};        // markers of the last list per kind (world, local)
    bool first = false;      // last[0] is the old engine's count: no list was built yet
    int firstSeen = -1, firstAt = 0;  // the count's last read and its frame
    bool firstEnd = false;   // the last read of this screen (the fade began) is done
    int reads = 0, changes = 0;  // this screen's reads, and the changes after the first spares were asked for
    uint64_t readUs = 0, readMaxUs = 0;  // the last read's time, the longest
    uint64_t endUs = 0;      // when the loading screen ended
    uint64_t handedAtEnd = 0;  // spares used in the session by then
    uint64_t listsAtEnd = 0;   // map lists built in the session by then (C2 stops at the next one)
    bool inLoad = false, done = false, stale = false;
    int frames = 0;
    uint32_t fadeAtStart = 0, fadeNow = 0;  // fadeNow: the count the spares are good for
    bool fadeOwed = false;   // the freeze ended before the screen's own fade: one more is still to come
    void* worldAtStart = nullptr;
    void *world = nullptr, *pc = nullptr;
    uint32_t epoch = 0;      // AheadSettings when they were made
    uint64_t againUs = 0;    // != 0: a setting took them away; made again kAgainUs after the last change (AheadAgain)
    uint32_t againEpoch = 0; // AheadSettings at that last change
    bool refused = false;    // one could not be made (the class holds state, a fault, ...): none are tried again before the next loading screen
    int topTotal = 0;        // != 0: the map closed before all of a list of so many markers was there (MapShownListParts; AheadTopUp)
    int topUp = 0;           // != 0: so many spares are made for its next opening (known a frame end after the close)
    uint64_t topLists = 0;   // map lists built in the session by that close
    VIcon tpl{};             // the new-icon fields of the first spare
    int n = 0;
    Kept sp[kMaxAhead]{};
    int listState = 0;       // this list: 0 not asked, 1 the game's own is being compared, 2 spares allowed, 3 not
    uint64_t us = 0;
    int made = 0, slices = 0;
} g_ah;
struct AheadStats {
    uint64_t made, handed, dropped, screens, nameTaken, renameFail, nameDiff, text, compared, differs, stale, refused, us;
    const char* why;
} g_as{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, ""};
ObjRef RefOf(void* obj)
{
    ObjRef r;
    if (KItem* const it = LiveItem(obj, &r.index)) r.obj = obj, r.serial = it->serial;
    else r.index = -1;
    return r;
}
bool RefLive(const ObjRef& r)
{
    const KItem* const it = r.obj ? KItemAt(r.index) : nullptr;
    return it && it->object == r.obj && SameSerial(it, r.serial) && !(it->flags & kBadItem);
}
void* (*g_testPc)(void* lp) = nullptr;       // self-test: the controller of a local player (nullptr: the local player itself)
void* (*g_testWorldOf)(void* pc) = nullptr;
// The settings a spare could be out of date for. Every setting the menu applies runs a console command; char_page_sites.cpp counts those that
// ran with another value than the last time and could touch a marker (a size of texts, the language, any name not known; not picture settings:
// nothing of a marker that was never drawn depends on them, its Slate tree is laid out and painted anew each frame; not sound, camera,
// mouse and pad, ...: SettingsCommandMattersToMarker). Looking at the settings changes nothing, so
// nothing goes. Without that hook (another game version): every opening of the settings page, as before.
// Kept markers (MapIconKeep) already live on through every change of a setting and come back by the same path (FinishHandOut).
int64_t g_testSettings = -1;  // self-test: the count
bool g_testSettingsReal = true;
bool AheadSettingsReal() { return g_testSettings >= 0 ? g_testSettingsReal : SettingsChangeCounted(); }
uint32_t AheadSettings()
{
    if (g_testSettings >= 0) return static_cast<uint32_t>(g_testSettings);
    return SettingsChangeCounted() ? SettingsMarkerChangeCount() : MenuPrebuildSettingsEpoch();
}
const char* AheadSettingsWhy() { return AheadSettingsReal() ? "a setting was changed" : "the settings were opened"; }
void* PcOf(void* lp) { return g_testPc ? g_testPc(lp) : PtrField(lp, PropOff(lp, "PlayerController", nullptr, true)); }
void* WorldOf(void* pc)  // the outer chain up to the object of class World; not the seamless travel's transition map
{
    if (g_testWorldOf) return g_testWorldOf(pc);
    void* o = pc;
    for (int d = 0; o && d < 6; ++d, o = PtrField(o, kObjOuter)) {
        char nm[96];
        KName(PtrField(o, kObjClass), nm, sizeof nm);
        if (strcmp(nm, "World")) continue;
        KName(o, nm, sizeof nm);
        return strcmp(nm, "L_SeamlessTransition") ? o : nullptr;
    }
    return nullptr;
}
void AheadDropOne()
{
    Kept& k = g_ah.sp[--g_ah.n];
    Unroot(k);            // garbage from now on, as an icon the game's clear dropped
    QueueRelease(k.pin);  // its Slate in slices at frame ends (KeepFrameEnd), all at once behind a loading screen
    k = Kept{};
    ++g_as.dropped;
}
void AheadStale(const char* why)
{
    if (g_ah.n && !g_ah.stale) {
        ++g_as.stale;
        g_as.why = why;
        Log("[mapkeep] MapIconAhead: %d spare map icons go, %d per frame: %s", g_ah.n, kDropPerFrame, why);
    }
    g_ah.stale = true;
}
// the name's exact text (None and anything but plain ASCII: false; then the game makes the icon)
bool NameText(NameId n, wchar_t* out, size_t size)
{
    if (g_testPc) return swprintf_s(out, size, L"%u_%u", n.index, n.number) > 0;
    uint8_t fake[0x20] = {};
    memcpy(fake + 0x18, &n, 8);
    char t[160];
    KName(fake, t, sizeof t);
    const size_t len = strlen(t);
    if (!n.index || !len || len + 1 > size || strchr(t, '?')) return false;
    for (size_t i = 0; i <= len; ++i) out[i] = static_cast<wchar_t>(static_cast<unsigned char>(t[i]));
    return true;
}
const char* AheadOne(void* world)
{
    void* ic = nullptr;
    __try {
        ic = g_createInternal(g_ah.holder, g_ah.cls.obj, 0, world, g_ah.lp.obj);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "CreateInstanceInternal faulted";
    }
    int32_t idx = -1;
    KItem* const it = LiveItem(ic, &idx);
    if (!it) return "CreateInstanceInternal returned nothing";
    if (!g_ah.n) {
        memset(&g_ah.tpl, 0, sizeof g_ah.tpl);
        g_ah.tpl.cls = g_ah.cls.obj;
        SnapIcon(ic, g_ah.tpl, false);
    }
    Pin ref{}, pin{};
    g_takeWidget(ic, &ref);
    const bool held = TakePin(ic, &pin);
    ReleasePin(ref);
    if (!held) return "TakeWidget left no Slate tree";  // the icon is garbage, nothing holds it
    if (!g_ah.n && SlateWhyNot(ic, nullptr) != kSlateOk) {  // class-wide conditions, on the first one
        ReleasePin(pin);
        return "the icon class binds input or holds state in its Slate";
    }
    _InterlockedOr(reinterpret_cast<volatile long*>(&it->flags), kRootBit);
    g_ah.sp[g_ah.n++] = Kept{ic, idx, it->serial, g_ah.cls.obj, NameOf(ic), 0, pin};
    ++g_ah.made;
    ++g_as.made;
    return nullptr;
}
bool AheadPages() { return (g_aheadKey.load(std::memory_order_relaxed) & 2) != 0; }   // L1, see the bits above
bool AheadFinish() { return (g_aheadKey.load(std::memory_order_relaxed) & 4) != 0; }  // C2
constexpr int kShortMax = 4;          // C2: spares that may be missing at a split first open (else one, the list's first icon)
constexpr uint64_t kFinishUs = 2000;  // C2: per frame after the loading screen (a quarter slice, as in its fade)
int AheadWant()
{
    // the last world list's count: one more than it takes (the first stays the game's); 0 = no world list known yet (the session's first
    // opening is still to come: AheadFirst). L1: + the last local list's count (its first icon stays the game's too)
    const int w = g_ah.last[0], l = w > 0 && AheadPages() ? g_ah.last[1] : 0;
    return w + l < kMaxAhead ? w + l : kMaxAhead;
}
int AheadLeft() { return g_ah.stale || g_ah.inLoad ? 0 : g_ah.n; }
int g_testLoad = -1, g_testDestUp = -1;
// ---- before the session's first map opening: class, player, holder and number (S-051, mapfirst)
constexpr int kFirstApart = 5;                             // frames between two reads of the count that must agree (more when a read is slow)
constexpr uint64_t kFirstKeepUs = 30ull * 60 * 1000000;   // as MapPageAhead's first page
void* (*g_testFirstPage)(void** lp, void** world) = nullptr;  // self-test: the spare page (its map at +0x100), the player, the world
int (*g_testCount)() = nullptr;                            // self-test: the old engine's count
bool g_testStock = true;                                   // self-test: the page's map parts are the game's own
uint64_t g_testAgeUs = 0;                                  // self-test: added to the first spares' age
int FirstCount(const char** why)
{
    const uint64_t t0 = NowUs();
    const int n = g_testCount ? g_testCount() : MapMarkerCount(why);
    g_ah.readUs = NowUs() - t0;
    if (g_ah.readUs > g_ah.readMaxUs) g_ah.readMaxUs = g_ah.readUs;
    g_ah.firstAt = g_ah.frames;
    ++g_ah.reads;
    return n;
}
// time to read again? The screen's first read at once; a read of 1 ms or more is repeated less often (on average at most about 0.2 ms
// a frame); a failed one keeps the same distance (it fails while the game rewrites the lists, so asking every frame would only cost)
bool FirstDue()
{
    const int slow = g_testCount ? 0 : static_cast<int>(g_ah.readUs / 1000);
    return !g_ah.reads || g_ah.frames - g_ah.firstAt >= kFirstApart * (1 + slow);
}
// Two equal reads prove only that nothing changed between them: the save's discovered places may be read in later, after a stable
// but smaller number. So the number is read on while the loading screen's freeze lasts (a door into a
// building: it ends before the fade), and once more if the fade begins in it; two equal reads again (at the fade's
// start one, if it is larger) change it. More places: the missing markers are made in the same steps. Fewer: the surplus waits
// unused until the next loading screen.
void AheadRecount(bool fading)
{
    if (!g_ah.first || g_ah.firstEnd || (!fading && !FirstDue())) return;
    g_ah.firstEnd = fading;
    const char* why = "";
    const int n = FirstCount(&why), was = g_ah.last[0], now = n < kMaxAhead ? n : kMaxAhead;
    const bool same = n == g_ah.firstSeen;
    g_ah.firstSeen = n;
    if (n <= 0 || now == was || (!same && !(fading && now > was))) return;
    if (++g_ah.changes <= 8)
        Log("[mapkeep] MapIconAhead: %d places known on the map instead of %d, at frame %d of the loading screen%s", now, was, g_ah.frames,
            fading ? " (its fade begins)" : "");
    const bool complete = g_ah.done && g_ah.n >= AheadWant();  // not after a marker that could not be made (was = last[0]: the same without L1)
    g_ah.last[0] = now;
    if (complete && g_ah.n < AheadWant()) g_ah.done = false;
}
const char* AheadFirst(bool* wait)  // nullptr: class, player, holder and last[0] are set; *wait: ask again next frame
{
    *wait = true;
    void *lp = nullptr, *pageWorld = nullptr;
    void* const page = g_testFirstPage ? g_testFirstPage(&lp, &pageWorld) : g_testPc ? nullptr : MapPageAheadFirstSpare(&lp, &pageWorld);
    if (!page) return "no markers known from a map opening in this session, and no map page was made ahead for a first one (MapPageAhead)";
    if (WorldOf(PcOf(lp)) != pageWorld) return "the map page made ahead is of another world";
    const char* why = "";
    if (FirstDue()) {
        const int n = FirstCount(&why);
        const bool same = n >= 0 && n == g_ah.firstSeen;
        g_ah.firstSeen = n;
        if (n <= 0) return n < 0 ? why : "no place is known on the map yet";  // 0: the save may not be read in yet, asked again
        if (!same) return "the number of markers is not settled yet";
    } else {
        return g_ah.firstSeen < 0 ? "the places known on the map could not be read yet"
               : g_ah.firstSeen ? "the number of markers is not settled yet"
                                : "no place is known on the map yet";
    }
    *wait = false;
    if (g_testFirstPage ? !g_testStock : !MapOpenSplitMapStock(page, FindFNameCtor())) return "the map or its marker class is not the game's own (a UI mod?)";
    void* const part = g_testFirstPage ? nullptr : PtrField(page, PropOff(page, "WorldMapPage", nullptr, true));
    void* const map = g_testFirstPage ? PtrField(page, 0x100) : PtrField(part, PropOff(part, "MapWidget", nullptr, true));
    const ObjRef cls = RefOf(PtrField(map, 0x4E8)), player = RefOf(lp);
    if (!map || !cls.obj || !player.obj) return "the map page made ahead has no marker class";
    void* const h = Outermost(map);
    char hn[64];
    KName(h, hn, sizeof hn);
    if (!g_testHolderOk && strcmp(hn, "/Engine/Transient")) return "the map page made ahead is not in the transient package";
    g_ah.cls = cls, g_ah.lp = player, g_ah.holder = h;
    g_ah.last[0] = g_ah.firstSeen < kMaxAhead ? g_ah.firstSeen : kMaxAhead;
    g_ah.first = true;
    Log("[mapkeep] MapIconAhead: no map opened yet: %d places known on the map, at frame %d of the loading screen (a read %.2f ms)", g_ah.firstSeen,
        g_ah.frames, g_ah.readUs / 1000.0);
    return nullptr;
}
// another loading screen's fade since the spares' own one
bool AheadOtherFade(uint32_t fade) { return fade != g_ah.fadeNow && !(g_ah.fadeOwed && fade == g_ah.fadeNow + 1); }
// C2: after the loading screen, the spares it had no time for (bit 4; see the bits above). At a frame end, never in a loading screen.
const char* AheadCurrent();
struct AheadFinishStats {  // this screen's finishing (reset when its freeze ends)
    uint64_t steps, made, us;
} g_af{};
bool g_afOpen = false;  // this screen's finishing has begun and not been logged
bool g_afDue = false;   // AheadFrameEnd: a step may run at this frame end, after LaterStep (AheadFrameEndLate)
int g_afCalm = 0;       // frames in a row since the screen with room (-1: the frame that just ended was still the screen's)
constexpr int kFinishCalm = 3;  // C2: so many frames with room in a row before a step (none while the screen is still up)
uint64_t g_finishUs = kFinishUs;  // self-test: a longer step
void AheadFinishLog(const char* how)
{
    if (!g_afOpen) return;
    g_afOpen = false;
    static int logged = 0;
    if (logged++ < 6)
        Log("[mapkeep] MapIconAhead: after the loading screen %d spare map icons there of %d asked for (%s); made after it %llu in %llu frames, %.1f ms",
            g_ah.n, AheadWant(), how, static_cast<unsigned long long>(g_af.made), static_cast<unsigned long long>(g_af.steps), g_af.us / 1000.0);
}
double g_testFinishBusyMs = -1;  // self-test: the last frame's busy time
// A changed setting took the spares away: C2 makes them again, by the same calls and in the same small steps, kAgainUs after the last
// change. Only where C2 could have made them (bit 4, this screen's world is known, no map list built since: after one the kept icons
// serve), and only while real changes are counted: with the settings page's openings alone, a change made on the open page would not show.
constexpr uint64_t kAgainUs = 1000000;
uint64_t g_againUs = kAgainUs;  // self-test: shorter
// MapShownListParts: a map closed before all its markers were there keeps only those that were made (MapIconKeep), and the preparing had ended
// at its first list: every quick look at the map would show the rest late again. So C2 makes as many spares as the next opening will
// lack, by the same steps in calm frames, until a map list is built or a loading screen comes. Needs + 4 and the count of real changes.
void AheadTopUpNote(int total)  // the close
{
    if (total <= 0 || !AheadFinish() || g_ah.refused || !AheadSettingsReal()) return;
    g_ah.topTotal = total;
    g_ah.topUp = 0;
    g_ah.topLists = g_listsBuilt;
}
bool AheadTopUp()  // still wanted?
{
    if (g_ah.topTotal && (g_ah.refused || !AheadFinish() || g_listsBuilt != g_ah.topLists)) g_ah.topTotal = g_ah.topUp = 0;
    return g_ah.topTotal != 0;
}
void AheadTopUpBegin()  // a frame end after the close (its icons are kept by then), not in a loading screen
{
    if (g_ah.topUp || !AheadTopUp()) return;
    int need = g_ah.topTotal;
    if (!g_dropSlices)
        for (int i = 0; i < g_numKept; ++i) need -= g_kept[i].flag == 0;
    if (need > kMaxAhead) need = kMaxAhead;
    void* const pc = RefLive(g_ah.lp) ? PcOf(g_ah.lp.obj) : nullptr;
    void* const world = pc ? WorldOf(pc) : nullptr;
    if (need <= 0 || !world || !RefLive(g_ah.cls) || !g_ah.holder) {
        g_ah.topTotal = 0;
        return;
    }
    g_ah.topUp = need;
    if (g_ah.n && !g_ah.stale && (pc != g_ah.pc || world != g_ah.world)) AheadStale("made for another world or player controller");
    g_ah.pc = pc, g_ah.world = world;
    if (!g_ah.n && !g_ah.stale) g_ah.epoch = AheadSettings();  // none there: the new ones are made for now
    if (g_ah.stale) g_ah.againUs = NowUs(), g_ah.againEpoch = AheadSettings();  // AheadAgain: once the old ones are gone
    g_ah.done = false;
    g_af = AheadFinishStats{};
    g_afCalm = 0;
    static int logged = 0;
    if (logged++ < 12)
        Log("[mapkeep] MapIconAhead: the map closed before all its %d markers were made: %d spare map icons are held for the next opening, the missing ones made in calm frames",
            g_ah.topTotal, need);
}
void AheadAgain()
{
    if (!g_ah.againUs || !g_ah.stale || g_ah.n) return;
    const bool top = AheadTopUp() && g_ah.topUp;
    if (!AheadFinish() || g_ah.refused || !AheadSettingsReal() ||
        (!top && (!g_ah.slices || g_as.handed != g_ah.handedAtEnd || g_listsBuilt != g_ah.listsAtEnd))) {
        g_ah.againUs = 0;
        return;
    }
    if (const uint32_t now = AheadSettings(); now != g_ah.againEpoch) {
        g_ah.againEpoch = now, g_ah.againUs = NowUs();
        return;
    }
    if (NowUs() - g_ah.againUs < g_againUs) return;
    g_ah.againUs = 0;
    g_ah.stale = g_ah.done = false;
    g_ah.made = 0;
    g_ah.epoch = g_ah.againEpoch;
    g_af = AheadFinishStats{};
    g_afCalm = 0;
    if (!top) Log("[mapkeep] MapIconAhead: %d spare map icons are made again in calm frames: a setting was changed", AheadWant());
}
// C2's step at a frame end, after LaterStep(true): g_lastBusyMs is the frame that has just ended. While the screen is still up (its fade
// to come: an interior's freeze ends ~0.5 s before it) each frame end may take kFinishUs; after it only once kFinishCalm frames in a
// row left room (busy + kFinishUs <= kLaterRoomMs, MapHiddenListLater's room), never in a frame end that built a spare page or the
// hidden list. It stops for good at the first map list built after the screen (an open: the game made what was missing).
void AheadFinishStep()
{
    // made for this screen's world and controller in a slice of it (slices > 0), none failed (done), no list built since its end
    const bool top = AheadTopUp() && g_ah.topUp;  // or: for the next opening of a map that closed too early (AheadTopUpBegin)
    const bool used = !top && (g_as.handed != g_ah.handedAtEnd || g_listsBuilt != g_ah.listsAtEnd);
    const int want = top ? g_ah.topUp : AheadWant();
    const bool all = (top ? g_ah.n : g_ah.made) >= want;
    if (!AheadFinish() || g_ah.done || g_ah.stale || (!g_ah.slices && !top) || all || used) {
        if (used) g_ah.done = true;  // for good: the spares left serve the next opens
        if (top && all) g_ah.topTotal = g_ah.topUp = 0, g_ah.done = true;
        return AheadFinishLog(all ? "all made" : used ? "a map list was built" : "stopped");
    }
    const double busy = g_testFinishBusyMs >= 0 ? g_testFinishBusyMs : g_lastBusyMs;
    const bool room = busy >= 0 && busy + kFinishUs / 1000.0 <= kLaterRoomMs;
    if (!g_ah.fadeOwed) {  // the screen is gone: only after calm frames
        g_afCalm = room ? g_afCalm + 1 : 0;
        if (g_afCalm < kFinishCalm) return;
    }
    if (g_testFinishBusyMs < 0 && MenuPageAheadEndUs() > 1000) return;  // a spare page was made in this frame end
    if (g_laterBuiltAt == g_frame && g_testFinishBusyMs < 0) return;   // the hidden map's list was built in this frame
    if (g_ah.n && g_ah.sp[0].cls != g_ah.cls.obj) return;             // a list of another marker class came since: the hand-out lets them go
    if (AheadCurrent()) return;  // another world or controller, or the settings: the hand-out lets them go
    if (!RefLive(g_ah.lp) || !RefLive(g_ah.cls) || !g_ah.holder) return;
    g_afOpen = true;
    const uint64_t t0 = NowUs();
    ++g_af.steps;
    uint64_t one = 0;  // the last icon's time: no icon begun that would end past the step's time
    while ((top ? g_ah.n : g_ah.made) < want && g_ah.n < kMaxAhead && NowUs() - t0 + one < g_finishUs) {
        const uint64_t ti = NowUs();
        if (const char* const why = AheadOne(g_ah.world)) {
            g_ah.done = g_ah.refused = true;
            ++g_as.refused;
            Log("[mapkeep] MapIconAhead: no more spare map icons after the loading screen: %s", why);
            AheadStale(why);  // the ones made go kDropPerFrame per frame end, as other drops after the screen
            g_as.why = why;
            break;
        }
        one = NowUs() - ti;
        ++g_af.made;
    }
    if (!top && g_ah.made >= want) g_ah.done = true;
    const uint64_t us = NowUs() - t0;
    g_af.us += us;
    g_as.us += us;
}
void AheadFrameEnd()
{
    const bool key = g_aheadKey.load(std::memory_order_relaxed) && KeepSlate(g_keepMode.load(std::memory_order_relaxed)) && g_createInternal &&
                     g_takeWidget;
    if (!key && !g_ah.n && !g_ah.inLoad) return;
    int32_t named = 0, mode = 0;
    const bool loading = g_testLoad >= 0 ? g_testLoad == 1 : ReadMenuFreeze(&named, &mode) && mode == 1;
    bool hooked = false;
    const uint32_t fade = g_fadeCalls(&hooked);
    if (!loading) {
        if (g_ah.inLoad) {
            g_ah.inLoad = false;
            g_ah.endUs = NowUs();
            g_ah.handedAtEnd = g_as.handed;
            g_ah.listsAtEnd = g_listsBuilt;
            g_af = AheadFinishStats{};
            g_afCalm = -1;
            g_ah.fadeNow = fade;
            g_ah.fadeOwed = hooked && fade == g_ah.fadeAtStart;
            if (key && !g_ah.done && !AheadWant() && g_ah.frames >= kAheadAfter) ++g_as.refused;  // before the first map opening: g_as.why says what was missing
            if (key && !g_ah.done && !g_ah.made && AheadWant() && g_ah.frames >= kAheadAfter) g_as.why = "the controller was in no other world than before", ++g_as.refused;
            if (key)
                Log("[mapkeep] MapIconAhead: %d spare map icons made behind the loading screen in %d frames, %.1f ms (%d asked for)%s%s%s",
                    g_ah.made, g_ah.slices, g_ah.us / 1000.0, AheadWant(), *g_as.why ? "; " : "", g_as.why,
                    g_ah.fadeOwed ? " (the screen's fade still to come)" : "");
            if (key && g_ah.reads)
                Log("[mapkeep] MapIconAhead: the places known on the map were read %d times (longest %.2f ms), changed %d times", g_ah.reads,
                    g_ah.readMaxUs / 1000.0, g_ah.changes);
        }
        if (g_ah.n && !g_ah.stale) {
            if (!key) AheadStale("the key is off");
            else if (AheadOtherFade(fade)) AheadStale("a loading screen ended unseen");
            else if (const uint32_t now = AheadSettings(); now != g_ah.epoch) {
                AheadStale(AheadSettingsWhy());
                g_ah.againUs = NowUs(), g_ah.againEpoch = now;
            }
            else if (g_ah.first && NowUs() + g_testAgeUs - g_ah.endUs > kFirstKeepUs) AheadStale("no map opened for half an hour");
        }
        if (key) AheadTopUpBegin();
        // the same for a change while none is there (they were just let go, or the first new one waits for calm frames): without this the
        // new ones would never be made, since AheadCurrent refuses them. Not when none could be made (refused): that stays so
        if (key && !g_ah.n && !g_ah.stale && !g_ah.refused && (g_ah.slices || g_ah.topUp) && AheadSettingsReal())
            if (const uint32_t now = AheadSettings(); now != g_ah.epoch) g_ah.stale = true, g_ah.againUs = NowUs(), g_ah.againEpoch = now;
        if (fade != g_ah.fadeNow) {
            if (g_ah.fadeOwed) g_afCalm = -1;  // the frame that just ended was still the screen's
            g_ah.fadeNow = fade, g_ah.fadeOwed = false;
        }
        if (g_ah.stale)
            for (int i = 0; i < kDropPerFrame && g_ah.n; ++i) AheadDropOne();
        if (g_ah.stale && key) AheadAgain();
        else if (key)
            g_afDue = true;  // C2 (bit 4): the rest of this screen's spares in frames with room, after LaterStep (AheadFrameEndLate)
        return;
    }
    if (!g_ah.inLoad) {  // the screen's first frame: the old world's spares go at once, as the kept icons
        AheadFinishLog("a new loading screen");
        g_afDue = false;
        g_ah.inLoad = true;
        g_ah.done = false;
        g_ah.frames = g_ah.made = g_ah.slices = 0;
        g_ah.us = 0;
        g_ah.fadeAtStart = fade;
        g_as.why = "";
        while (g_ah.n) AheadDropOne();
        g_ah.stale = g_ah.refused = false;
        g_ah.againUs = 0;
        g_ah.topTotal = g_ah.topUp = 0;
        if (g_ah.first) g_ah.first = false, g_ah.last[0] = 0, g_ah.cls = g_ah.lp = ObjRef{};  // still no map opening: read again
        g_ah.firstSeen = -1, g_ah.firstEnd = false;
        g_ah.reads = g_ah.changes = 0;
        g_ah.readUs = g_ah.readMaxUs = 0;
        g_ah.worldAtStart = RefLive(g_ah.lp) ? WorldOf(PcOf(g_ah.lp.obj)) : nullptr;
        ++g_as.screens;
    }
    ++g_ah.frames;
    if (!key || g_ah.frames < kAheadAfter) return;
    const char* why = nullptr;
    const uint64_t t0 = NowUs();
    AheadRecount(fade != g_ah.fadeAtStart);  // before the session's first map opening: its time counts in this frame's step
    if (g_ah.done) {
        if (g_ah.first) g_ah.us += NowUs() - t0;
        return;
    }
    if (hooked && !AheadWant()) {  // before the session's first map opening: the old engine's count, the spare page's marker class
        bool wait = false;
        why = AheadFirst(&wait);
        g_as.why = why ? why : "";
        if (why && wait) {
            g_ah.us += NowUs() - t0;
            return;
        }
    }
    const int want = AheadWant();
    if (!why && !hooked) why = "no fade-to-game hook";
    else if (!why && (!RefLive(g_ah.lp) || !RefLive(g_ah.cls) || !g_ah.holder)) why = "the local player or the icon class is gone";
    if (why) {
        g_ah.done = true;
        g_as.why = why;
        ++g_as.refused;
        return;
    }
    void* const pc = PcOf(g_ah.lp.obj);
    void* const world = pc ? WorldOf(pc) : nullptr;
    const bool fading = fade != g_ah.fadeAtStart;
    // the controller is not in the destination world yet: asked again next frame. The same world as before: there once the area is in
    if (!world || (world == g_ah.worldAtStart && !fading && !(g_testDestUp >= 0 ? g_testDestUp == 1 : StreamBehindDestinationUp()))) return;
    if (g_ah.n && (world != g_ah.world || pc != g_ah.pc)) {  // moved on while they were made: again from the start
        while (g_ah.n) AheadDropOne();
        g_ah.made = 0;
    }
    g_ah.world = world;
    g_ah.pc = pc;
    g_ah.epoch = AheadSettings();
    const uint64_t slice = fading ? g_aheadSliceUs / 4 : g_aheadSliceUs;
    ++g_ah.slices;
    while (g_ah.n < want && NowUs() - t0 < slice)
        if ((why = AheadOne(world)) != nullptr) {
            g_ah.done = g_ah.refused = true;
            g_as.why = why;
            ++g_as.refused;
            while (g_ah.n) AheadDropOne();
            Log("[mapkeep] MapIconAhead: no spare map icons at this loading screen: %s", why);
            break;
        }
    if (g_ah.n >= want) g_ah.done = true;
    const uint64_t us = NowUs() - t0;
    g_ah.us += us;
    g_as.us += us;
}
void AheadListBegin() { g_ah.listState = 0; }
// the spares still belong to the present: nullptr, or why not (asked at the first hand-out of each list and by MapIconsReady)
const char* AheadCurrent()
{
    void* const pc = RefLive(g_ah.lp) ? PcOf(g_ah.lp.obj) : nullptr;
    if (!pc || pc != g_ah.pc) return "made for another player controller";
    if (WorldOf(pc) != g_ah.world) return "made for another world";
    if (AheadOtherFade(g_fadeCalls(nullptr))) return "a loading screen ended since";
    if (AheadSettings() != g_ah.epoch) return AheadSettingsReal() ? "a setting was changed since" : "the settings were opened since";
    return nullptr;
}
// CreateIconHook, no kept icon fits: may a spare serve this one?
bool AheadWants(void* owner, void* cls)
{
    if (!g_ah.n || g_ah.stale || g_ah.inLoad || g_inVerifyFresh || g_listFlag < 0 || owner != g_listSelf || !IsGt()) return false;
    if (g_ah.listState == 1) g_ah.listState = 3;  // the first one was not compared (the game made none): no spares in this list
    return g_ah.listState != 3 && cls == g_ah.cls.obj && g_aheadKey.load(std::memory_order_relaxed) != 0;
}
void* AheadHand(void* owner, void* cls, uint64_t name)
{
    if (g_ah.listState == 0) {
        if (const char* const why = AheadCurrent()) {
            g_ah.listState = 3;
            AheadStale(why);
            return nullptr;
        }
        g_ah.listState = 1;  // this one is the game's own (CreateIconHook -> AheadCompare)
        return nullptr;
    }
    NameId want;
    memcpy(&want, &name, 8);
    wchar_t text[160];
    if (!NameText(want, text, 160)) {
        ++g_as.text;
        return nullptr;
    }
    const int to = g_testTreeOff ? g_testTreeOff : PropOff(owner, "WidgetTree");
    void* const tree = PtrField(owner, to);
    if (!tree) return nullptr;
    const Kept k = g_ah.sp[g_ah.n - 1];
    KItem* const it = KItemAt(k.index);
    if (!it || it->object != k.obj || !SameSerial(it, k.serial) || (it->flags & kBadItem) || PtrField(k.obj, kObjClass) != cls) {
        AheadStale("a spare is gone");
        return nullptr;
    }
    bool ok = false;
    __try {
        if (!g_rename(k.obj, text, tree, kRenFlags | 2)) {  // REN_Test: the name is taken in the map's tree (a rename would be fatal)
            ++g_as.nameTaken;
            return nullptr;
        }
        ok = g_rename(k.obj, text, tree, kRenFlags);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    --g_ah.n;
    g_ah.sp[g_ah.n] = Kept{};
    Unroot(k);
    Pin pin = k.pin;
    const NameId got = NameOf(k.obj);
    if (!ok || got.index != want.index || got.number != want.number) {
        ++(ok ? g_as.nameDiff : g_as.renameFail);
        __try {
            g_rename(k.obj, nullptr, g_ah.holder, kRenFlags);  // out of the tree again, unrooted: garbage
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        QueueRelease(pin);
        return nullptr;
    }
    ++g_as.handed;
    FinishHandOut(owner, k.obj, pin, g_ah.tpl);
    return k.obj;
}
// the game's own new icon against the spares' template
void AheadCompare(void* icon, void* cls)
{
    if (g_ah.listState != 1) return;
    static VIcon now;
    memset(&now, 0, sizeof now);
    now.cls = cls;
    SnapIcon(icon, now, false);
    ++g_as.compared;
    for (int f = kNumSlotFields; f < kNumVFields; ++f)
        if (now.sizes[f] != g_ah.tpl.sizes[f] || (now.sizes[f] > 0 && memcmp(now.bytes[f], g_ah.tpl.bytes[f], now.sizes[f]))) {
            ++g_as.differs;
            g_ah.listState = 3;
            Log("[mapkeep] MapIconAhead: a new icon's %s%s%s differs from the spares'", kVFields[f].child ? kVFields[f].child : "",
                kVFields[f].child ? "." : "", kVFields[f].prop);
            AheadStale("a new icon is not as the spares were made");
            return;
        }
    g_ah.listState = 2;
}
// after each outermost list of the game's: what the next loading screen needs
void AheadNoteList(uint8_t* self, int num, uint8_t flag)
{
    if (!g_aheadKey.load(std::memory_order_relaxed) || !g_createInternal || flag > 1 || num <= 0) return;
    if (g_ah.first && flag == 0) {
        g_ah.first = false;
        Log("[mapkeep] MapIconAhead: the session's first world map list has %d markers (%d counted before it); spares used %llu, %d left%s%s", num,
            g_ah.last[0], g_as.handed - g_ah.handedAtEnd, AheadLeft(), g_ah.stale ? ", let go: " : "", g_ah.stale ? g_as.why : "");
    }
    g_ah.last[flag] = num < kMaxAhead ? num : kMaxAhead;
    void* const cls = PtrField(self, 0x4E8);
    if (!RefLive(g_ah.cls) || g_ah.cls.obj != cls) g_ah.cls = RefOf(cls);
    if (!RefLive(g_ah.lp)) {
        void* const fn = g_testPc ? nullptr : FindFunc(self, "GetOwningPlayer");  // BlueprintCallable, one result: the controller
        if (g_testPc || FuncShape(fn, 1, 8)) {
            void* pc = nullptr;
            if (!g_testPc) reinterpret_cast<PeFn>(g_processEvent)(self, fn, &pc);
            void* const lp = g_testPc ? g_testPc(nullptr) : PtrField(pc, PropOff(pc, "Player", nullptr, true));
            if (lp) g_ah.lp = RefOf(lp);
        }
    }
    if (!g_ah.holder) {
        void* const h = Outermost(self);
        char hn[64];
        KName(h, hn, sizeof hn);
        if (g_testHolderOk || !strcmp(hn, "/Engine/Transient")) g_ah.holder = h;
    }
}
void* CreateIconHook(void* owner, void* cls, uint64_t name)
{
    if (IsGt() && KeepOn(g_keepMode.load(std::memory_order_relaxed)) && !g_inVerifyFresh && g_listFlag >= 0 && owner == g_listSelf)
        if (void* const k = HandOut(owner, cls, name)) return k;
    const bool spares = AheadWants(owner, cls);
    if (spares)
        if (void* const k = AheadHand(owner, cls, name)) return k;
    void* const r = g_origCreate(owner, cls, name);
    if (spares && r) AheadCompare(r, cls);  // the list's first icon that a spare could serve: the game's own, compared
    // every icon the game makes while the key is on: the state a new icon has (off: none noted, the templates were dropped at
    // the switch, #84; the first new icon of each class after switching on notes its template again)
    if (r && IsGt() && KeepOn(g_keepMode.load(std::memory_order_relaxed))) NoteFresh(r, cls);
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
            if (!KeepOn(want)) g_numFresh = 0;  // #84: no template outlives the off time (a setting may change meanwhile)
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
    if (!g_keepReady || ret != g_destructRet) return false;
    const int fl = FlagOf(self);
    ForgetFlag(self);
    if (!KeepOn(g_keepMode.load(std::memory_order_relaxed)) || fl < 0) return false;
    KeepClear(self, static_cast<uint8_t>(fl));
    return true;
}
// MapIconKeepInOpen (maplocal 2026-12-15, S-051): the game clears a map's icons while the map is open and builds the list anew right
// after (the local map about 0.1 s after the open, when it centres on the player). Those icons are kept as at a close, so the
// list that follows takes them back (same name = same entry, same kind) instead of making each one new; what it does not ask
// for goes after it. The game can clear twice before that list comes (a kept, not yet built list is thrown away and asked for again in the
// same frame: both other 112-marker cases of mapcold's d1): an empty map has nothing to keep and must not count as "a second close",
// which would drop the waiting icons (review maplocalrev S2-1). Needs MapIconKeep with its Slate part.
std::atomic<bool> g_keepInOpen{false};
bool KeepInOpen(uint8_t* self)
{
    if (!g_keepInOpen.load(std::memory_order_relaxed) || !g_keepReady || g_inVerifyFresh) return false;
    if (!KeepOn(g_keepMode.load(std::memory_order_relaxed)) || !KeepSlate(g_keepMode.load(std::memory_order_relaxed))) return false;
    const int fl = FlagOf(self);
    if (fl < 0 || fl > 1 || g_listFlag >= 0) return false;  // never inside a list being built
    if (IconCount(self) <= 0) {
        ++g_ks.inOpenEmpty;
        return false;  // the game's clear; icons that wait for their list go on waiting
    }
    KeepClear(self, static_cast<uint8_t>(fl), true);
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
        if (pf < 0) g_numHanded = 0;
        if (pf < 0 && !g_shownPart) AheadListBegin();  // (MapShownListParts: the first new icon was compared in the first part) outermost list only (a nested one must not lose the outer one's held Slate)
    }
    g_usedThisList = false;
    if (pf < 0 && !g_inVerifyFresh) FaultBegin();
    g_realLoop(self, arr, flag);
    if (pf < 0) FaultOnce();
    const bool used = g_usedThisList;
    g_listFlag = pf;
    g_listSelf = ps;
    g_usedThisList = pu;
    if (g_inVerifyFresh) return;
    if (pf < 0) {
        ++g_listsBuilt;
        if (!g_laterCalmBuild && flag == 0) ++g_worldListsBuilt;
        if (!g_laterCalmBuild && flag == 1) ++g_localListsBuilt;
    }
    if (pf < 0) AheadNoteList(self, g_listTotal ? g_listTotal : arr ? arr->num : 0, flag);  // MapIconAhead: how many icons the next loading screen makes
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
    if (KeepOn(g_keepMode.load(std::memory_order_relaxed)) && !g_dropSlices && !g_listMore) {  // g_listMore: the next part may ask for them
        g_listLeftovers = true;
        DropKind(flag);  // the open's build of this kind took what it needed: the rest is what stock's clear dropped
        g_listLeftovers = false;
    }
    (void)before;
    (void)used;
    (void)arr;
}

// ret: the game's call site (ClearHook's return address); a parameter so the self-test can name the close call
void ClearHookAt(uint8_t* self, const void* ret)
{
    if (!IsGt() || g_inFlush) return g_origClear(self);
    const int mode = EffMode();
    if (!mode) {
        if (Outstanding()) DrainAll();  // stock order: kept work first
        if (KeepAtClose(self, ret)) return;  // MapIconKeep: the game's clear, then its icons kept
        return g_origClear(self);
    }
    const bool partial = (LaterFor(self) && g_later.done > 0) || ShownFor(self);
    const bool closeClear = g_destructRet && ret == g_destructRet;
    if (closeClear) g_shownHad = ShownHad{};
    if (ShownFor(self)) {  // MapShownListParts: the rest is never built
        if (closeClear) AheadTopUpNote(g_shown.p.list.num);  // the next opening's missing markers are prepared
        else g_shownHad = ShownThere();                   // the list that follows shows at least these
        ShownDrop(&g_ss.dropped);
    }
    if (LaterFor(self)) {  // MapHiddenListLater: never built (or only a part of it), never seen
        if (g_later.passed) ++g_ls.passDropped;  // L2: the passed natives' list goes as in stock, unseen
        LaterDrop(&g_ls.dropped);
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
    // The map's close (ClearAllMapIcons from NativeDestruct, g_destructRet, set only while MapIconKeep is installed) is never
    // held. A widget can still be clean at the close (an open with no pointer event at all, e.g. a gamepad player's, or
    // MapPopupSpreadMouseQuiet); a held close clear ran later through RunHeldClears and skipped MapIconKeep's KeepAtClose:
    // no icons kept, the next open built every marker fresh (chain r3 phase N, no pointer event, key off: frame A 189-218 ms
    // on 7 of 7 next opens instead of ~110; our bug since 2.0.1). No equal list follows a close, so holding it gains nothing;
    // the stock game runs it at once too.
    if (closeClear) w->built = false;  // MapHiddenListLater: the next widget at this address is a new one
    if ((mode & 4) && g_window && w->clean && !closeClear && ReuseGuards(self)) {
        w->clearPending = true;
        ++g_rs.held;
        MS_EV("clear HELD");
        return;
    }
    MS_EV("clear RUN");
    if ((mode & 4) && w->clean) ++(closeClear ? g_rs.closeNotHeld : g_rs.fbGuard);
    w->clean = false;
    g_clearPartial = partial;
    const bool keptIcons = KeepAtClose(self, ret) ||  // MapIconKeep: the game's clear, then its icons kept
                           (!closeClear && KeepInOpen(self));  // MapIconKeepInOpen: the same for a clear while the map is open
    g_clearPartial = false;
    if (keptIcons) return;
    g_origClear(self);
}
void ClearHook(uint8_t* self) { ClearHookAt(self, _ReturnAddress()); }

// MapLocalListOnce: do the local map's capture components stand elsewhere than at the build? Not known at either time: yes after the
// map was centred (only this key would keep those icons), no otherwise (as without the key).
bool PlacedElsewhere(const WState& w)
{
    const uint64_t now = g_testPlace ? g_testPlace() : MapLocalPlacement();
    return w.place && now ? w.place != now : w.moved;
}
inline bool FaultOn(int) { return false; }

// "Update Icons" of the LOCAL map centres the map on the player right after its list (TriggerCenterOnPlayer): only if the widget's PlayerIcon
// has the player's type 14, which the player's marker sets when it is made. That read is the Blueprint's own, no hook sees it. With the list
// held back and no marker made before, the centring was left out: the session's first map opened inside a building or dungeon (its
// first local list is empty, the filled one comes last) showed empty parchment (2026-12-16, worker mapinframe). Such a list is built at
// once, as in the game. Once the marker is known the centring reads the player's position through a native, which builds a held list first.
int (*g_testPlayer)(const uint8_t* self) = nullptr;  // self-test
bool PlayerKnown(const uint8_t* self)
{
    if (g_testPlayer) return g_testPlayer(self) != 0;
    if (g_testAnyCaller) return true;
    const int off = PropOff(self, "PlayerIcon", nullptr, true);
    __try {
        return off > 0 && self[off + 0x30] == 14;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CentresNext(uint8_t* self, uint8_t flag)
{
    if (flag != 1 || PlayerKnown(self)) return false;
    if (LocalOnce(1) && !Ws(self, false)) return false;  // MapLocalListOnce: the page's first list, made before it can have the focus: nothing centres
    if (++g_st.centreNow <= 5 && !g_testAnyCaller) Log("[mapspread] the local map's list is built at once: its player marker is not there yet, and the game centres on it next");
    return true;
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
            else if (flag == 1 && LocalOnce(2) && PlacedElsewhere(*ws) && !FaultOn(4)) ++g_lo.movedOther;  // MapLocalListOnce
            else if (TryReuse(self, arr)) {  // the icons stay (clean), with the new entries
                MS_EV("list REUSED");
                if (ws->moved) ++g_lo.reused, ws->moved = false;
                ++g_work.reused;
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
    if (LaterFor(self)) LaterBuild(&g_ls.needed);
    if (ShownFor(self)) ShownRest(kWhyWork);
    const int at = FindPend(self);
    if (at >= 0) Flush(at);  // stock order: the earlier list first
    if ((mode & 1) && (mode & 16) && g_window && thunkCopy && arr->num > 0 && LaterTake(self, arr, flag)) {  // MapHiddenListLater
        MS_EV("list set aside (its page is hidden)");
        return;
    }
    if ((mode & 1) && g_window && thunkCopy && arr->num > 0 && !CentresNext(self, flag)) {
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
    const uint64_t t0 = NowUs();
    g_origLoop(self, arr, flag);
    ++g_work.lists;
    g_work.entries += static_cast<uint64_t>(arr->num > 0 ? arr->num : 0);
    g_work.us += NowUs() - t0;
    --g_inFlush;
    MarkBuilt(self, flag);
}

void SizeHook(uint8_t* self)
{
    MS_EV("size%s", g_inFlush ? " (in our run)" : "");
    const int mode = IsGt() && !g_inFlush ? EffMode() : 0;
    if (!mode && IsGt() && !g_inFlush && Outstanding()) DrainAll();
    if (mode && LaterFor(self)) {
        if (Pending& p = g_later.p; !p.size && !g_later.done && IconCount(self) == 0) {  // as for a kept list, below
            NoteSize(p);
            ++g_st.sizeKept;
            MS_EV("size waits with the list set aside");
            return;
        }
        LaterBuild(&g_ls.needed);
    }
    if (mode && ShownFor(self)) NoteSize(g_shown.p);  // MapShownListParts: now on the icons there (below), again after each part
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
            NoteSize(p);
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
// map size, and the map-moving / drag / input natives (not argued). Correction (mapa1 / mapspreadrace 2026-12-13): they do not
// run "only on player input": HandleMouseMove runs from the MapImage's mouse-move binding on every Slate mouse move, which
// Slate also synthesizes each frame while the map is open (about 40 per second with the cursor still, from 0.18-0.58 s after
// every open). Its audit is with MapPopupSpreadMouseQuiet (before PeHook); the others are still not argued.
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
                if (strcmp(name, "GetPlayerPosition") == 0 && s.mapAudited) g_idPlayerPos = id;  // MapLocalListOnce: audited exe only
                if (strcmp(name, "RequestMapPositionUpdateWithGeometryValidation") == 0 && s.mapAudited) g_idRequestPos = id;
                if (strcmp(name, "SetMapZoom") == 0 && s.mapAudited) g_idSetZoom = id;  // MapHiddenListLater + 4: audited exe only
                if (strcmp(name, "HandleMouseMove") == 0 && s.mapAudited) g_idMouseMove = id;  // MouseQuiet (c): audited exe only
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
// MapIconAhead: UUserWidget::CreateInstanceInternal without its first 18 bytes (MenuPageAhead may have detoured them already) and
// UWidget::TakeWidget, told from functions of the same shape by its callee holding the tail FindSlateOffsets found
constexpr char kCreateInternalTail[] =
    "48 81 EC C8 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 B0 00 00 00 4C 8B BD 20 01 00 00 4D 8B E1 49 8B D8 48 8B FA 4C "
    "8B F1 48 85 D2 0F 84";
constexpr size_t kCreateInternalTailAt = 18;
constexpr char kTakeWidgetBytes[] =
    "40 53 48 83 EC 30 48 8D 44 24 48 48 8B DA 48 89 44 24 28 4C 8D 44 24 20 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 E8 ?? ?? ?? ?? "
    "48 8B C3 48 83 C4 30 5B C3";
constexpr size_t kTakeWidgetCallAt = 36;
const char* FindAhead(const GameModule& game, uint8_t** create, uint8_t** take)
{
    const auto c = FindAll(game.text, ParsePattern(kCreateInternalTail));
    if (c.size() != 1) return "UUserWidget::CreateInstanceInternal";
    uint8_t* const at = c[0] - kCreateInternalTailAt;
    if (!game.text.Contains(at) || !(MatchesAt(at, ParsePattern("40 55 53 57 41 54 41 56 41 57 48 8D AC 24")) || at[0] == 0xE9 ||
                                     (at[0] == 0xFF && at[1] == 0x25)))
        return "UUserWidget::CreateInstanceInternal's start";
    const auto tail = FindAll(game.text, ParsePattern(kTakeTailBytes));
    if (tail.size() != 1) return "UWidget::TakeWidget_Private's tail";
    uint8_t* hit = nullptr;
    int n = 0;
    for (uint8_t* h : FindAll(game.text, ParsePattern(kTakeWidgetBytes))) {
        uint8_t* const to = RipTarget(h + kTakeWidgetCallAt, 1, 5);
        if (to < tail[0] && tail[0] - to < 0x800) hit = h, ++n;
    }
    if (n != 1) return "UWidget::TakeWidget";
    *create = at;
    *take = hit;
    return nullptr;
}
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
        if (g_addReady && g_aheadWanted.load()) {
            uint8_t *mk = nullptr, *tk = nullptr;
            if (const char* const miss2 = FindAhead(game, &mk, &tk)) {
                Log("[mapkeep] MapIconAhead: %s not found: no spare map icons", miss2);
            } else {
                g_createInternal = reinterpret_cast<CreateInternalFn>(mk);
                g_takeWidget = reinterpret_cast<TakeWidgetFn>(tk);
                Log("[mapkeep] MapIconAhead ready: CreateInstanceInternal exe+0x%llX, TakeWidget exe+0x%llX",
                    static_cast<unsigned long long>(mk - game.base), static_cast<unsigned long long>(tk - game.base));
            }
        }
        if (g_addReady) Log("[mapkeep] MapIconKeep Slate offsets: MyGCWidget +0x%X, vtable SynchronizeProperties +0x%X, OnWidgetRebuilt "
            "+0x%X, NativeDestruct +0x%X", gc, sy, rb, de);
    }
}
// MapOpenSplitIcons: the hover finder's helper (called at +0x33) and the three functions it calls, with every field it reads at
// the place and offset CarryFinderMisses uses. False = not recognised: then the finder never passes (the icons are built first).
bool FindHitFns(const GameModule& game, const uint8_t* finder, HitFns* out)
{
    if (!finder || finder[0x33] != 0xE8) return false;
    const uint8_t* const h = RipTarget(const_cast<uint8_t*>(finder) + 0x33, 1, 5);
    if (!game.text.Contains(h) || !game.text.Contains(h + 0x200)) return false;
    const struct { size_t at; const char* bytes; } want[] = {
        {0x18, "48 83 7A 30 00"},                    // the icon's slot
        {0x98, "F3 44 0F 10 8F 80 05 00 00"},        // zoom
        {0xA4, "F2 0F 10 BF 70 05 00 00"},           // the map's size, both axes
        {0xAC, "F2 44 0F 10 97 78 05 00 00"},
        {0xE2, "48 8B 8F 20 06 00 00"},              // the cursor's canvas slot
        {0x112, "F3 0F 10 8F 28 05 00 00"},          // the cursor's radius
        {0x18D, "F2 0F 58 C1 66 0F 2F E0 77"},       // |dx| > half width + radius: no hit
        {0x1A0, "F2 0F 58 C1 66 0F 2F D0 77"},       // |dy| > half height + radius: no hit
    };
    for (const auto& w : want)
        if (!MatchesAt(h + w.at, ParsePattern(w.bytes))) return false;
    uint8_t* const b = const_cast<uint8_t*>(h);
    if (b[0xC3] != 0xE8 || b[0xED] != 0xE8 || b[0xFD] != 0xE8) return false;
    uint8_t* const geo = RipTarget(b + 0xC3, 1, 5);
    uint8_t* const pos = RipTarget(b + 0xED, 1, 5);
    uint8_t* const map = RipTarget(b + 0xFD, 1, 5);
    if (!game.text.Contains(geo) || !game.text.Contains(pos) || !game.text.Contains(map)) return false;
    out->cachedGeometry = reinterpret_cast<decltype(out->cachedGeometry)>(geo);
    out->slotPosition = reinterpret_cast<decltype(out->slotPosition)>(pos);
    out->toMap = reinterpret_cast<decltype(out->toMap)>(map);
    return true;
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
    if (!FindHitFns(game, s.entries[0], &g_hit)) {
        g_hit = HitFns{};
        Log("[mapspread] MapOpenSplitIcons: the hover finder's helper was not recognised: a gamepad's split open builds the markers in its first frame");
    }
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
void SetMapLocalListOnce(int mode)  // live
{
    const int bits = mode ? 3 : 0;
    if (g_localOnce.exchange(bits) != bits) Log("[mapspread] MapLocalListOnce %d", mode);
}
void SetMapIconKeepInOpen(bool on)
{
    if (g_keepInOpen.exchange(on) != on) Log("[mapkeep] MapIconKeepInOpen %d%s", on ? 1 : 0, on && !g_keepReady ? " (needs MapIconKeep: no effect yet)" : "");
}
namespace {
void TakeMapNames(int mode)  // no limit of tries: the game can begin long after our set-up (#128)
{
    if (((g_keepReady && KeepOn(mode)) || g_installed) && TakeGameNames(g_kpool))  // also for PlayerKnown (MapPopupSpread alone)
        Log("[mapkeep] FName pool at exe+0x%X", static_cast<unsigned>(g_kpool.load() - Game().base));
}
}  // namespace
bool MapIconKeepTestTick()  // self-test: true = one round without the name table has taken it
{
    const uint8_t* const kept = g_kpool.exchange(nullptr);
    const bool si = g_installed;
    g_installed = true;
    TakeMapNames(1);
    g_installed = si;
    return g_kpool.exchange(kept) != nullptr;
}
void SetMapIconKeep(int raw)
{
    const int mode = MapIconKeepMode(raw);
    if (!g_installed) g_keepWanted.store(KeepOn(mode));
    TakeMapNames(mode);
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
void SetMapPopupSpreadMouseQuiet(int on)
{
    on = on ? 1 : 0;
    const int was = g_mouseQuiet.exchange(on, std::memory_order_relaxed);
    if (was != on)
        Log("[mapspread] MapPopupSpreadMouseQuiet=%d (the open map's per-frame pointer events %s)", on,
            on ? "no longer count as marker changes (needs MapPopupSpread with 16)" : "count as marker changes, as before");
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
        MapLocalCaptureStep(true, g_frame, -1, false);
        return;
    }
    MS_EV("win end pend %d held %d carry %d", g_numPend, ClearHeld(), g_carry.armed);
    g_window = false;
    MapLocalCaptureStep(false, g_frame, g_lastBusyMs, !g_later.on && !g_shown.on && g_frame - g_laterBuiltAt >= 2);  // MapLocalCaptureOnce
    RunHeldClears();
    const bool carry = g_carry.armed;
    g_carry.armed = false;
    if (carry && g_numPend && (g_mode.load(std::memory_order_relaxed) & 1)) {  // MapOpenSplitIcons: until the replay
        for (int i = g_numPend - 1; i >= 0; --i) {
            g_pend[i].carried = CarryItem(&g_pend[i]);
            if (!g_pend[i].carried) Flush(i);  // not a live object of the array (cannot happen): built now, as without the key
        }
        g_carry.on = g_numPend > 0;
        return;
    }
    if (g_numPend) FlushAll(true);  // MapShownListParts: nothing has asked for the icons yet
}

// MapOpenSplitIcons, called by MapOpenSplit on the game thread. Arm: the open's push is held (inside the open command, so inside
// the pairing run): that run's end leaves the kept lists. End: the replay begins (or the hold is given up): from here on the
// lists are kept work of the replay's own pairing scope again; drop = no replay comes (the shell or its UI subsystem is gone):
// the lists that waited are let go, nobody will see that map (review mapzerorev S3-4).
void MapPopupSpreadCarryArm(const uint8_t* objArray)
{
    if (!g_installed) return;
    const uint8_t* const arr = objArray;
    g_carry = Carry{};
    g_carry.array = arr;
    g_carry.armed = true;
}
MapIconCarry MapPopupSpreadCarryEnd(bool drop)
{
    MapIconCarry r{};
    if (!g_installed) return r;
    r.waiting = g_numPend;
    if (drop && g_carry.on)
        while (g_numPend) {
            Pending p = TakePend(0);
            ++g_carry.gone;
            DestroyList(p.list);
        }
    g_carry.armed = false;
    g_carry.on = false;
    r.readers = g_carry.readers;
    r.early = g_carry.early;
    r.earlyWhy = g_carry.earlyWhy;
    r.gone = g_carry.gone;
    // the lists keep their carried mark: their widget is checked again when they are built
    g_carry.readers = g_carry.early = g_carry.earlyWhy = g_carry.gone = 0;
    return r;
}
MapIconWork MapPopupSpreadWork() { return g_work; }

// mapcold (S-051): live switches. MapIconAhead finds its two functions at the start only when it is on then.
void SetMapColdKeys(int playerTurnReuse, int iconAhead, int hiddenListLater)
{
    const int t = playerTurnReuse != 0, a = iconAhead > 0 ? (iconAhead & 7) | 1 : iconAhead != 0;  // MapIconAhead: 1 + bits 2 (L1), 4 (C2)
    const int base = hiddenListLater != 0;
    const int l = base ? base | (hiddenListLater & 4) : 0;  // + 4: L2 (SetMapZoom / the position request pass the set-aside list)
    if (a && !g_installed) g_aheadWanted.store(true);
    const int wt = g_turnKey.exchange(t), wa = g_aheadKey.exchange(a), wl = g_laterKey.exchange(l);
    if (g_installed && (wt != t || wa != a || wl != l))
        Log("[mapkeep] MapPlayerTurnReuse %d, MapIconAhead %d%s, MapHiddenListLater %d", t, a,
            a && !g_createInternal ? " (not ready: needs MapIconKeep, and to be on when the game starts)" : "", l);
}
void SetMapShownListParts(int on)  // live
{
    const int v = on != 0;
    if (g_shownKey.exchange(v) != v && g_installed) Log("[mapspread] MapShownListParts %d", v);
}
// MapOpenSplit (after a loading screen): are the next open's markers ready, so that its second frame only fills them in?
// nullptr = yes, else the reason. need = markers of the last list of the map the open shows, have = spares left.
// shown: the map page the open shows (0 world, 1 local, -1 not known: the world map's list, as without bit 2). L1 (bit 2): on the
// local page with MapHiddenListLater on, the world map's list is set aside and built later in calm frames with its own estimate,
// so only the local list counts (the last one's count; none known yet = the world list, as before). *local: that was the case.
// C2 (bit 4): up to kShortMax missing (else one: the list's first icon is the game's own).
// MapHiddenListLater + 4 (L2): the world list is set aside on the local page even in the session's first open there (no local list known
// yet), so the local page's test holds then too, with need = the local list's count (0 = not known: nothing has to be ready). Only when
// L2 can act (MapHiddenListPasses: on another exe, ids unknown, the world list is built in frame 2: the world test, as with 1).
const char* MapIconsReadyFor(int shown, int usedByOpen, int* need, int* have, bool* local)
{
    const int lk = g_laterKey.load(std::memory_order_relaxed);
    const bool loc = shown == 1 && AheadPages() && lk && (g_ah.last[1] > 0 || MapHiddenListPasses());  // review revL2 S2-1
    if (local) *local = loc;
    *need = loc ? g_ah.last[1] : g_ah.last[0];
    // local page: the local list is built in the opening frame before the decision and has taken its spares then (usedByOpen: the spares
    // handed out since the open command began, when a local list was built in it; review revsplitfirst S3-1)
    *have = AheadLeft() + (loc && usedByOpen > 0 ? usedByOpen : 0);
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (!g_installed || (mode & 21) != 21) return "MapPopupSpread is not on with 1 + 4 + 16";
    if (!KeepSlate(g_keepMode.load(std::memory_order_relaxed))) return "MapIconKeep is off";
    if (!g_aheadKey.load(std::memory_order_relaxed) || !g_createInternal || !g_takeWidget) return "MapIconAhead is off";
    if (!g_laterKey.load(std::memory_order_relaxed) && g_ah.last[1] > 0) return "the local map's markers would take the spares (MapHiddenListLater is off)";
    if (*need <= 0 && !loc) return "no map opened yet in this session";
    if (g_ah.first && !g_laterKey.load(std::memory_order_relaxed)) return "the local map's markers would take the spares (MapHiddenListLater is off)";
    if (*have <= 0 && *need > 0) return "no spare markers";
    if (AheadLeft() > 0 && (!RefLive(g_ah.cls) || g_ah.sp[0].cls != g_ah.cls.obj)) return "the spares are of another marker class";
    if (AheadLeft() > 0)
        if (const char* const why = AheadCurrent()) return why;
    if (*have < *need - (AheadFinish() ? kShortMax : 1)) return "too few spare markers";
    return nullptr;
}
const char* MapIconsReady(int* need, int* have) { return MapIconsReadyFor(-1, 0, need, have, nullptr); }
bool MapHiddenListLaterPasses() { return MapHiddenListPasses(); }
uint64_t MapHiddenListOwedBuilt() { return g_ls.owedBuilt; }
uint64_t MapSpreadListsBuilt(int kind) { return kind == 0 ? g_worldListsBuilt : kind == 1 ? g_localListsBuilt : g_listsBuilt; }
uint64_t MapSpreadSparesHanded() { return g_as.handed; }
uint32_t MapIconAheadSettings() { return AheadSettings(); }
int MapIconsAhead()
{
    const bool key = g_aheadKey.load(std::memory_order_relaxed) && KeepSlate(g_keepMode.load(std::memory_order_relaxed)) && g_createInternal && g_takeWidget;
    const bool top = !g_ah.inLoad && AheadTopUp() && g_ah.topUp;
    const int want = top ? g_ah.topUp : AheadWant();
    const bool coming = key && !g_ah.done && !g_ah.stale && (g_ah.inLoad || (AheadFinish() && (g_ah.slices || top)));
    return coming && want > g_ah.n ? want : g_ah.n;
}
int MapSpreadHiddenPage(const void* w) { return w ? HiddenPage(const_cast<void*>(w)) : -1; }
const char* MapIconAheadTestFind(const GameModule& game, uint8_t** create, uint8_t** take) { return FindAhead(game, create, take); }
const char* MapPopupSpreadReaderName(int why)  // for the log: what made the icons be built early
{
    return why == 0 ? "-" : why < kWhyEvent ? "a map function" : why < kWhySafety ? "a map event" : why == kWhySafety ? "the key off" : "another list or the frame's end";
}

// C2 (bit 4): AheadFinishStep after LaterStep(true), which has just measured the frame that ended (review revsplitfirst S2-1)
void AheadFrameEndLate()
{
    if (!g_afDue) return;
    g_afDue = false;
    AheadFinishStep();
}

// Post-actor tick and the next frame's start: kept work should never get here.
void MapPopupSpreadPostTick()
{
    if (!g_installed) return;
    RunHeldClears();
    LaterStep(false);
    if (!g_numPend || g_carry.on) return;  // MapOpenSplitIcons: the split open's lists wait for the replay at this frame's end
    g_st.late += static_cast<uint64_t>(g_numPend);
    FlushAll();
}

void MapPopupSpreadFrameEnd(uint64_t frame)
{
    if (!g_installed) return;
    g_frame = frame;
    AheadFrameEnd();  // MapIconAhead: before KeepFrameEnd, which releases the Slate trees it lets go
    KeepFrameEnd();
    RunHeldClears();
    LaterStep(true);
    ShownStep();          // MapShownListParts: the next part of the map on screen
    AheadFrameEndLate();  // C2: after LaterStep, whose busy time is the frame that has just ended
    g_carry.armed = g_carry.on = false;  // the replay ran before this (frame edge or FrameRun's start): never a second frame
    if (g_numPend) {
        g_st.late += static_cast<uint64_t>(g_numPend);
        FlushAll();
    }
}

void LogMapPopupSpreadStats()
{
    static uint64_t keepLogged = 0;  // rev P-3: the [mapkeep] lines only when something changed
    const uint64_t keepSum = g_ks.closes + g_ks.inOpen + g_ks.handed + g_ks.dropped + g_ks.slateReleased + g_ks.slatePinned;
    const bool keepNew = keepSum != keepLogged;
    keepLogged = keepSum;
    static uint64_t coldLogged = 0;  // mapcold (S-051)
    const uint64_t coldSum = g_as.made + g_as.handed + g_as.dropped + g_as.refused + g_ls.held + g_turns + g_ls.passed + g_ss.lists + g_ss.steps;
    if (coldSum != coldLogged) {
        coldLogged = coldSum;
        Log("[mapkeep] MapIconAhead: spare icons made %llu (%.1f ms, %llu loading screens), used %llu, let go %llu, %d now; first new icons "
            "compared %llu, different %llu; refused %llu, name taken %llu, name not usable %llu, rename failed %llu, name differs %llu%s%s",
            g_as.made, g_as.us / 1000.0, g_as.screens, g_as.handed, g_as.dropped, g_ah.n, g_as.compared, g_as.differs, g_as.refused, g_as.nameTaken,
            g_as.text, g_as.renameFail, g_as.nameDiff, *g_as.why ? "; last: " : "", g_as.why);
        Log("[mapspread] MapPlayerTurnReuse: lists kept with only the player turned %llu; MapHiddenListLater: lists set aside %llu (%llu "
            "markers built: calm frame %llu (in %llu more parts), page shown %llu, map touched %llu), never built %llu, map gone %llu; frames without room "
            "%llu, with a spare page made %llu; + 4: calls let pass %llu, their lists dropped by the clear %llu, needed before it %llu",
            g_turns, g_ls.held, g_ls.entries, g_ls.calm, g_ls.parts, g_ls.shown, g_ls.needed, g_ls.dropped, g_ls.gone, g_ls.noRoom, g_ls.pageBuild,
            g_ls.passed, g_ls.passDropped, g_ls.owedBuilt);
        if (g_ss.lists)
            Log("[mapspread] MapShownListParts: lists built in parts %llu (%llu markers in %llu steps, %llu frame ends), complete that way %llu, the rest at once "
                "%llu, cleared before that %llu, map gone %llu; markers made early at the cursor %llu; lists of a map that is not the game's own %llu",
                g_ss.lists, g_ss.entries, g_ss.steps, g_ss.frames, g_ss.finished, g_ss.needed, g_ss.dropped, g_ss.gone, g_ss.atCursor, g_ss.notStock);
        if (g_lo.waited + g_lo.reused + g_lo.movedOther)
            Log("[mapspread] MapLocalListOnce: calls on the other map that a local list waited over %llu; second lists that took the icons there %llu, "
                "not (another placement) %llu",
                g_lo.waited, g_lo.reused, g_lo.movedOther);
    }
    if (keepNew && g_ks.inOpen)
        Log("[mapkeep] cleared while the map was open (MapIconKeepInOpen): %llu x, icons kept %llu: taken back by the list after it %llu, not "
            "asked for %llu, left for the next open %llu, gone without a list %llu; clears of an empty map %llu",
            g_ks.inOpen, g_ks.inOpenKept, g_ks.inOpenHanded, g_ks.inOpenLeft, g_ks.inOpenCarried, g_ks.inOpenGone, g_ks.inOpenEmpty);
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
        "%llu, discovery %llu, guards %llu, close clears not held %llu, Properties not matching %llu; once: quiet reads %llu, null hover events %llu; "
        "MouseQuiet %d: quiet pointer events %llu, quiet HandleMouseMove %llu",
        g_mode.load(), static_cast<unsigned long long>(g_st.kept), static_cast<unsigned long long>(g_st.dropped),
        static_cast<unsigned long long>(g_st.droppedEntries), static_cast<unsigned long long>(g_st.flushed),
        static_cast<unsigned long long>(g_st.flushedEntries), g_st.flushUs / 1000.0, static_cast<unsigned long long>(g_st.notKept),
        static_cast<unsigned long long>(g_st.sizeKept), static_cast<unsigned long long>(g_st.sizeZoomRestored),
        static_cast<unsigned long long>(g_st.late), static_cast<unsigned long long>(g_rs.held),
        static_cast<unsigned long long>(g_rs.reused), static_cast<unsigned long long>(g_rs.reusedEntries),
        static_cast<unsigned long long>(g_rs.heldRun), static_cast<unsigned long long>(g_rs.fbCount),
        static_cast<unsigned long long>(g_rs.fbHole), static_cast<unsigned long long>(g_rs.fbEntry),
        static_cast<unsigned long long>(g_rs.fbFlag), static_cast<unsigned long long>(g_rs.fbDiscover),
        static_cast<unsigned long long>(g_rs.fbGuard), static_cast<unsigned long long>(g_rs.closeNotHeld),
        static_cast<unsigned long long>(g_rs.propMismatch),
        static_cast<unsigned long long>(g_rs.onceQuiet), static_cast<unsigned long long>(g_rs.onceHoverNull), g_mouseQuiet.load(),
        static_cast<unsigned long long>(g_rs.mouseQuietEv), static_cast<unsigned long long>(g_rs.mouseQuietNative));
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
char t_trace[16];  // L2 tests: 'L' a list, 'S' a size pass, in order, with the zoom each saw
float t_traceZ[16];
int t_traceN = 0;
const uint8_t* t_traceOnly = nullptr;  // the widget traced (nullptr = none)
bool t_loopWrite = false;               // review revL2 S3-2: the traced widget's list build writes this zoom (a handler)
float t_loopWriteZoom = 0;
void Trace(char c, const uint8_t* self)
{
    if (!self || self != t_traceOnly || t_traceN >= 16) return;
    t_trace[t_traceN] = c;
    memcpy(&t_traceZ[t_traceN++], self + kOffZoom, 4);
}
void FakeLoop(uint8_t* self, TArr* arr, uint8_t)
{
    Trace('L', self);
    if (t_loopWrite && self && self == t_traceOnly) memcpy(self + kOffZoom, &t_loopWriteZoom, 4);
    ++t_loops;
    t_loopN = arr->num;
    t_lastData = arr->data;
    t_lastType1 = arr->num > 1 ? arr->data[0x50 + 0x30] : 0;
    (void)self;
}
void FakeSize(uint8_t* self)
{
    Trace('S', self);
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
            // a local list while the widget has no player marker yet: built at once (the game centres on it next), not held; the world map's
            // and one with the marker known: held; MapLocalListOnce: a widget's very first list still waits, the next one does not
            static int s_player;
            g_testPlayer = [](const uint8_t*) { return s_player; };
            const int wasOnce = g_localOnce.load();
            auto held = [&](int player, uint8_t kind, int once, bool second) {
                buildMap();
                g_numWs = 0;
                s_player = player;
                g_localOnce.store(once);
                g_mode.store(5);
                MapPopupSpreadPairing(true);
                if (second) Ws(map, true);
                t_loops = 0;
                LoopHook(map, &l, kind);
                const int r = g_numPend == 1 && t_loops == 0 ? 1 : g_numPend == 0 && t_loops == 1 ? 0 : -1;
                MapPopupSpreadPairing(false);
                return t_loops == 1 ? r : -1;
            };
            const bool centre = held(0, 1, 0, false) == 0 && held(0, 1, 0, true) == 0 && held(1, 1, 0, true) == 1 && held(0, 0, 0, true) == 1 && held(0, 1, 1, false) == 1 &&
                                held(0, 1, 1, true) == 0;
            g_testPlayer = nullptr;
            g_localOnce.store(wasOnce);
            g_numWs = 0;
            check(centre);
        }
        // 18 (mapspreadrace, MapPopupSpreadMouseQuiet) in mode 20, between the build and the clear: (a) a no-op event (not
        // native, no script) keeps the widget clean (held + reused) with the key and disturbs without it; a native one or one
        // with another script disturbs; (c) HandleMouseMove's id keeps it clean with the key, not without, and not with the
        // widget's clear held; (b) / (d) the two pointer-event shapes keep it clean, one changed byte of each (event, ubergraph,
        // SetFilterFocusState's body) makes an ordinary event, and (d) only counts on an object of the event's own class
        {
            const int savedNumPe = g_numPe, savedId = g_idMouseMove, savedKey = g_mouseQuiet.load();
            const PeFn savedOrig = g_origPe;
            const NameId savedNames[7] = {g_nameUbergraph, g_nameMapClass, g_nameMouseMove, g_nameFilterFocus,
                                          g_nameNavigate,  g_nameNotEqualBool, g_nameGetSubsystem};
            g_nameUbergraph = NameId{0x7201, 0};
            g_nameMapClass = NameId{0x7202, 0};
            g_nameMouseMove = NameId{0x7203, 0};
            g_nameFilterFocus = NameId{0x7204, 0};
            g_nameNavigate = NameId{0x7205, 0};
            g_nameNotEqualBool = NameId{0x7206, 0};
            g_nameGetSubsystem = NameId{0x7207, 0};
            g_origPe = [](void*, void*, void*) {};
            g_idMouseMove = 120;
            auto putPtr = [](uint8_t* at, const void* v) { memcpy(at, &v, 8); };
            auto setName = [](uint8_t* o, const NameId& n) { memcpy(o + kObjName, &n, sizeof n); };
            auto setScript = [&](uint8_t* fn, const uint8_t* sc, int n) {
                putPtr(fn + kStructScript, sc);
                memcpy(fn + kStructScript + 8, &n, 4);
            };
            alignas(16) static uint8_t cls[0x80], otherCls[0x80], ubFn[0x100], hmFn[0x100], ffsFn[0x100], noopFn[0x100],
                nativeFn[0x100], scriptFn[0x100], evMove[0x100], evHov[0x100], callFn[3][0x40];
            alignas(16) static uint8_t ub[200], evM[72], evH[72], body[299], other5[5];
            static uint8_t props[8][8];
            memset(cls, 0, sizeof cls);
            memset(otherCls, 0, sizeof otherCls);
            for (uint8_t* o : {ubFn, hmFn, ffsFn, noopFn, nativeFn, scriptFn, evMove, evHov}) memset(o, 0, 0x100);
            const int savedEnd = g_mapIdEnd;
            g_mapIdEnd = 165;  // id 120 inside the map table
            memset(callFn, 0, sizeof callFn);
            memset(ub, 0, sizeof ub);
            memset(body, 0, sizeof body);
            setName(cls, g_nameMapClass);
            putPtr(cls + kStructChildren, ffsFn);
            setName(ffsFn, g_nameFilterFocus);
            putPtr(ffsFn + kObjOuter, cls);
            setScript(ffsFn, body, 299);
            setName(ubFn, g_nameUbergraph);
            putPtr(ubFn + kObjOuter, cls);
            setScript(ubFn, ub, 200);
            setName(hmFn, g_nameMouseMove);
            const uint32_t native = kFuncNative;
            memcpy(hmFn + kFnFlags, &native, 4);
            memcpy(nativeFn + kFnFlags, &native, 4);
            setScript(scriptFn, other5, 5);
            setName(callFn[0], g_nameNotEqualBool);
            setName(callFn[1], g_nameGetSubsystem);
            setName(callFn[2], g_nameNavigate);
            // S3-8 (review mapspreadrace): the Blueprint bytes come from the game's own dump (build 19115871: the two MapImage
            // events, the ubergraph's head, code at 5339 / 5323 and its return at 0x20EF, SetFilterFocusState), pointers and
            // names zeroed and filled in here, so an opcode the checker gets wrong fails this test (the first build's 0x00 /
            // 0x48 and 0x1B / 0x45 errors passed a test written from the checker's own constants)
        static const uint8_t kGoldEvMove[72] = {0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x46, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x16, 0x04,
            0x0B, 0x53};
        static const uint8_t kGoldEvHover[72] = {0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x46, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x16, 0x04,
            0x0B, 0x53};
        static const uint8_t kGoldUbHead[6] = {0x4C, 0x00, 0x00, 0x00, 0x00, 0x4E};
        static const uint8_t kGoldUbMove[29] = {0x1C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x4D};
        static const uint8_t kGoldUbHover[16] = {0x45, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x28, 0x16, 0x4D};
        static const uint8_t kGoldUbTail[3] = {0x04, 0x0B, 0x53};
        static const uint8_t kGoldFfs[299] = {0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x07, 0x28, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x14, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x07, 0xC5, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5F, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x17, 0x20, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x0F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x52, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x19, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x13, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x06, 0x28, 0x01, 0x00, 0x00, 0x5F, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x17, 0x20, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x16, 0x0F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x52, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x17, 0x19, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x13, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1C, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x04, 0x0B,
            0x53};
            const int nM = 10, nH = 50, nT = 190;
            memcpy(ub, kGoldUbHead, 6);
            const uint32_t tailAt = nT;
            memcpy(ub + 1, &tailAt, 4);  // PushExecutionFlow: where PopExecutionFlow continues (Return, Nothing, EndOfScript)
            memcpy(ub + nT, kGoldUbTail, 3);
            for (int e = 0; e < 2; ++e) {  // the events: three persistent lets, ExecuteUbergraph(N), Return, EndOfScript
                uint8_t* const ev = e ? evH : evM;
                memcpy(ev, e ? kGoldEvHover : kGoldEvMove, 72);
                for (int i = 0; i < 3; ++i) {
                    putPtr(ev + 18 * i + 1, props[i]);
                    putPtr(ev + 18 * i + 10, props[3 + i]);
                }
                putPtr(ev + 55, ubFn);
                memcpy(ev + 64, e ? &nH : &nM, 4);
                uint8_t* const fo = e ? evHov : evMove;
                putPtr(fo + kObjOuter, cls);
                setScript(fo, ev, 72);
            }
            uint8_t* c = ub + nM;  // FinalFunction HandleMouseMove(InGeometry, InMouseEvent), PopExecutionFlow
            memcpy(c, kGoldUbMove, 29);
            putPtr(c + 1, hmFn);
            putPtr(c + 10, props[1]);
            putPtr(c + 19, props[2]);
            c = ub + nH;  // LocalVirtualFunction SetFilterFocusState(False), PopExecutionFlow
            memcpy(c, kGoldUbHover, 16);
            memcpy(c + 1, &g_nameFilterFocus.index, 4);
            memcpy(c + 5, &g_nameFilterFocus.index, 4);
            memcpy(c + 9, &g_nameFilterFocus.number, 4);
            memcpy(body, kGoldFfs, 299);
            for (int at : {29, 54, 77}) putPtr(body + at, props[6]);  // IsNavigatingOnFilter
            for (int at : {20, 63}) putPtr(body + at, props[7]);      // the argument
            for (int at : {2, 44}) putPtr(body + at, props[5]);       // the comparison's result
            putPtr(body + 11, callFn[0]);
            putPtr(body + 96, callFn[1]);
            putPtr(body + 208, callFn[1]);
            putPtr(body + 174, callFn[2]);
            putPtr(body + 278, callFn[2]);
            const bool shapes = PointerEventShape(evMove) == 1 && PointerEventShape(evHov) == 2 && PointerEventShape(scriptFn) == 0 &&
                                NoOpEvent(noopFn) && !NoOpEvent(nativeFn) && !NoOpEvent(scriptFn);
            void* noArgs[2] = {nullptr, nullptr};
            // kind 0 event / 1 native call: run one build, the call, then clear + equal list; 0 = reused, 11 = built again
            auto run = [&](int key, void* fn, uint8_t* selfCls, bool heldFirst) {
                buildMap();
                memcpy(icons[0] + 0x3A8, keys, 0x50);
                memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
                g_numWs = 0;
                g_numPe = 0;
                g_mouseQuiet.store(key);
                g_mode.store(20);
                MapPopupSpreadPairing(true);
                MarkBuilt(map, 1);
                MapPopupSpreadPairing(false);
                MapPopupSpreadPairing(true);
                t_clears = t_loops = 0;
                if (heldFirst) ClearHook(map);
                if (fn) {
                    uint8_t* const keepCls = Rd<uint8_t*>(map + kObjClass);
                    if (selfCls) putPtr(map + kObjClass, selfCls);
                    PeHook(map, fn, noArgs);
                    putPtr(map + kObjClass, keepCls);
                } else {
                    PreCall(map, 120, nullptr);
                }
                if (!heldFirst) ClearHook(map);
                LoopHook(map, &l, 1);
                MapPopupSpreadPairing(false);
                return t_clears * 10 + t_loops;
            };
            const int a1 = run(1, noopFn, nullptr, false), a0 = run(0, noopFn, nullptr, false), aN = run(1, nativeFn, nullptr, false),
                      aS = run(1, scriptFn, nullptr, false);
            const int c1 = run(1, nullptr, nullptr, false), c0 = run(0, nullptr, nullptr, false), cH = run(1, nullptr, nullptr, true);
            const int b1 = run(1, evMove, cls, false), b0 = run(0, evMove, cls, false), d1 = run(1, evHov, cls, false),
                      dC = run(1, evHov, otherCls, false);
            ub[nM + 28] = 0x4E;  // the move event's ubergraph changed
            const int bX = run(1, evMove, cls, false);
            ub[nM + 28] = 0x4D;
            evH[63] = 0x1E;  // the hover event's script changed
            const int dE = run(1, evHov, cls, false);
            evH[63] = 0x1D;
            body[52] = 0x0F;  // SetFilterFocusState's body changed
            const int dB = run(1, evHov, cls, false);
            body[52] = 0x14;
            putPtr(body + 278, callFn[0]);  // another function called where NavigateToWidget was
            const int dF = run(1, evHov, cls, false);
            putPtr(body + 278, callFn[2]);
            const int d2 = run(1, evHov, cls, false);  // restored: quiet again
            const int d0 = run(0, evHov, cls, false);  // (d) without the key: disturbs
            const int bC = run(1, evMove, otherCls, false);  // (b) on an object of another class: disturbs (class check on kind 6)
            ub[nT] = 0x0B;  // the ubergraph's return after the pushed flow changed (S3-5)
            const int bT = run(1, evMove, cls, false);
            ub[nT] = 0x04;
            setName(hmFn, g_nameNavigate);  // another function where HandleMouseMove was
            const int bN = run(1, evMove, cls, false);
            setName(hmFn, g_nameMouseMove);
            memset(hmFn + kFnFlags, 0, 4);  // HandleMouseMove not native
            const int bV = run(1, evMove, cls, false);
            memcpy(hmFn + kFnFlags, &native, 4);
            setName(ubFn, g_nameNavigate);  // check 4: not the class's ubergraph
            const int b4 = run(1, evMove, cls, false);
            setName(ubFn, g_nameUbergraph);
            // the close's clear (return address g_destructRet) is never held, with or without the key: run now, the list built
            // again (11); from another call site held and reused (0) as before
            static const uint8_t closeSite[2] = {0, 0};
            const uint8_t* const savedRet = g_destructRet;
            g_destructRet = closeSite;
            auto runClose = [&](int key, const void* ret) {
                buildMap();
                memcpy(icons[0] + 0x3A8, keys, 0x50);
                memcpy(icons[1] + 0x3A8, keys + 0x60, 0x50);
                g_numWs = 0;
                g_mouseQuiet.store(key);
                g_mode.store(20);
                MapPopupSpreadPairing(true);
                MarkBuilt(map, 1);
                MapPopupSpreadPairing(false);
                MapPopupSpreadPairing(true);
                t_clears = t_loops = 0;
                ClearHookAt(map, ret);
                LoopHook(map, &l, 1);
                MapPopupSpreadPairing(false);
                return t_clears * 10 + t_loops;
            };
            const int e1 = runClose(1, closeSite), e0 = runClose(0, closeSite), eO = runClose(1, closeSite + 1);
            g_destructRet = savedRet;
            if (!(shapes && a1 == 0 && a0 == 11 && aN == 11 && aS == 11 && c1 == 0 && c0 == 11 && cH == 11 && b1 == 0 && b0 == 11 &&
                  d1 == 0 && dC == 11 && bX == 11 && dE == 11 && dB == 11 && dF == 11 && d2 == 0 && e1 == 11 && e0 == 11 && eO == 0 &&
                  d0 == 11 && bC == 11 && bT == 11 && bN == 11 && bV == 11 && b4 == 11))
                printf("      mousequiet test: shapes %d (move %d hover %d step %d) a %d %d %d %d c %d %d %d b %d %d d %d %d bX %d dE %d dB %d dF %d d2 %d e %d %d %d new %d %d %d %d %d %d\n",
                       shapes ? 1 : 0, PointerEventShape(evMove), PointerEventShape(evHov), g_ptrStep, a1, a0, aN, aS, c1, c0, cH, b1, b0,
                       d1, dC, bX, dE, dB, dF, d2, e1, e0, eO, d0, bC, bT, bN, bV, b4);
            g_numPe = savedNumPe;
            g_origPe = savedOrig;
            g_idMouseMove = savedId;
            g_mapIdEnd = savedEnd;
            g_mouseQuiet.store(savedKey);
            g_nameUbergraph = savedNames[0];
            g_nameMapClass = savedNames[1];
            g_nameMouseMove = savedNames[2];
            g_nameFilterFocus = savedNames[3];
            g_nameNavigate = savedNames[4];
            g_nameNotEqualBool = savedNames[5];
            g_nameGetSubsystem = savedNames[6];
            check(shapes && a1 == 0 && a0 == 11 && aN == 11 && aS == 11 && c1 == 0 && c0 == 11 && cH == 11 && b1 == 0 && b0 == 11 &&
                  d1 == 0 && dC == 11 && bX == 11 && dE == 11 && dB == 11 && dF == 11 && d2 == 0 && e1 == 11 && e0 == 11 && eO == 0 &&
                  d0 == 11 && bC == 11 && bT == 11 && bN == 11 && bV == 11 && b4 == 11);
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

// MapOpenSplitIcons: the kept list of a split open waits for the replay, with fakes as above; a bit per failed check.
namespace {
const void* t_hitSlot = nullptr;
double t_cursor[2] = {};
float t_iconSize[2] = {};
const float* FakeGeometry(const void*) { return t_iconSize; }
const double* FakeSlotPos(const void* slot, double* out)
{
    t_hitSlot = slot;
    out[0] = t_cursor[0] - 10, out[1] = t_cursor[1] - 20;
    return out;
}
const double* FakeToMap(const void*, double* out, const double* pos)
{
    out[0] = pos[0] + 10, out[1] = pos[1] + 20;
    return out;
}
}  // namespace
int MapSpreadCarryTestLogic()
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
    const PeFn spe = g_origPe;
    const HitFns sh = g_hit;
    const int sm = g_mode.load(), snp = g_numPe, sIdEnd = g_mapIdEnd;
    const bool si = g_installed;
    const Stats sst = g_st;
    const MapIconWork sw = g_work;
    const ReuseStats srs = g_rs;
    const NameId sn[9] = {g_nameDesiredFocus, g_nameInputMethod, g_nameUbergraph, g_nameMapClass, g_nameMouseMove,
                          g_nameFilterFocus, g_nameNotEqualBool, g_nameGetSubsystem, g_nameNavigate};
    g_origClear = &FakeClear;
    g_origLoop = &FakeLoop;
    g_origSize = &FakeSize;
    g_free = &FakeFree;
    g_copyEntry = &FakeCopy;
    g_origPe = [](void*, void*, void*) {};
    g_testGt = true;
    g_testAnyCaller = true;
    g_installed = true;
    g_mapIdEnd = 165;
    g_hit = HitFns{&FakeGeometry, &FakeSlotPos, &FakeToMap};
    alignas(16) static uint8_t self[0x700], other[0x700], slot[0x40];
    alignas(16) static uint8_t e1[2 * 0x50], e2[3 * 0x50];
    memset(e1, 0, sizeof e1);
    memset(e2, 0, sizeof e2);
    const double at1[2][2] = {{100, 200}, {400, 300}};
    for (int i = 0; i < 2; ++i) memcpy(e1 + i * 0x50, at1[i], 16), e1[i * 0x50 + 0x30] = 1;
    const void* const str = slot;  // each entry owns a string (counted by FakeFree)
    for (int i = 0; i < 2; ++i) memcpy(e1 + i * 0x50 + 0x40, &str, 8);
    for (int i = 0; i < 3; ++i) memcpy(e2 + i * 0x50 + 0x40, &str, 8);
    TArr p1{e1, 2, 2}, p2{e2, 3, 3};
    uint8_t* const map = self;
    const float zoom = 2.0f, radius = 5.0f;
    auto reset = [&](int mode) {
        while (g_numPend) {
            Pending p = TakePend(0);
            DestroyList(p.list);
        }
        memset(self, 0, sizeof self);
        memset(other, 0, sizeof other);
        memcpy(self + kOffZoom, &zoom, 4);
        memcpy(self + kOffCursorRadius, &radius, 4);
        const void* sp = slot;
        memcpy(self + kOffCursorSlot, &sp, 8);
        t_cursor[0] = 5000, t_cursor[1] = 5000;
        t_iconSize[0] = t_iconSize[1] = 0;
        g_numWs = 0;
        g_numPe = 0;
        g_mode.store(mode);
        g_carry = Carry{};
        t_loops = t_clears = t_frees = t_sizes = t_loopN = 0;
    };
    // the open command's run: the list is kept, the push is held (armed or not), the run ends, the post-tick safety point
    auto run1 = [&](int mode, bool arm, const uint8_t* arr = nullptr, uint8_t flag = 0) {
        reset(mode);
        MapPopupSpreadPairing(true);
        LoopHook(map, &p1, flag);
        if (arm) MapPopupSpreadCarryArm(arr);
        MapPopupSpreadPairing(false);
        MapPopupSpreadPostTick();
    };
    // the replay: the push's clear and list (or a push that brings none) in its own pairing scope
    auto replay = [&](bool update, bool drop = false) {
        const MapIconCarry c = MapPopupSpreadCarryEnd(drop);
        if (!drop) {
            MapPopupSpreadPairing(true);
            if (update) ClearHook(map), LoopHook(map, &p2, 0);
            MapPopupSpreadPairing(false);
        }
        return c;
    };
    // 1: not armed (split off or refused, MapPopupSpread alone): built at the run's end, as before
    run1(21, false);
    check(t_loops == 1 && t_loopN == 2 && g_numPend == 0 && !g_carry.on);
    // 2: armed: nothing in the first frame; the replay drops the list unseen and builds the push's own one, once
    const uint64_t late0 = g_st.late;
    run1(21, true);
    const bool waits = t_loops == 0 && g_numPend == 1 && g_carry.on && !g_window && g_st.late == late0;
    MapIconCarry c = replay(true);
    check(waits && c.waiting == 1 && c.early == 0 && c.readers == 0 && t_loops == 1 && t_loopN == 3 && t_clears == 1 && t_frees == 5 &&
          g_numPend == 0 && !g_carry.on);
    // 3: a push that brings no list: the waiting one is built at the replay's end; the next run is an ordinary one
    run1(21, true);
    c = replay(false);
    const bool built3 = t_loops == 1 && t_loopN == 2 && g_numPend == 0 && c.waiting == 1;
    MapPopupSpreadPairing(true);
    LoopHook(map, &p2, 0);
    MapPopupSpreadPairing(false);
    check(built3 && t_loops == 2 && g_numPend == 0);
    // 4: no replay comes: built at the next frame end at the latest (counted late), never a second frame
    run1(21, true);
    MapPopupSpreadFrameEnd(g_frame);
    check(t_loops == 1 && g_numPend == 0 && !g_carry.on && g_st.late == late0 + 1);
    // 5: the replay is dropped (the shell is gone): the list is let go; a list of the run still going (armed, not waiting) is kept
    run1(21, true);
    c = replay(false, true);
    const bool letGo = t_loops == 0 && t_frees == 2 && g_numPend == 0 && c.waiting == 1 && c.early == 0 && c.gone == 1 && !g_carry.on;
    reset(21);
    MapPopupSpreadPairing(true);
    LoopHook(map, &p1, 0);
    MapPopupSpreadCarryArm(nullptr);
    c = MapPopupSpreadCarryEnd(true);
    const bool inRun = g_numPend == 1 && c.gone == 0;
    MapPopupSpreadPairing(false);
    check(letGo && inRun && t_loops == 1 && g_numPend == 0);
    // 6: anything that could see the icons finds them built: a map native (7), an unknown native (150), an icon / filter native
    // (170), an ordinary event; then the push's clear and list run after it, in stock order
    {
        alignas(16) static uint8_t fn[0x100];
        memset(fn, 0, sizeof fn);
        const NameId nm{0x7201, 0};
        memcpy(fn + kObjName, &nm, sizeof nm);
        static const uint8_t body[8] = {0x0B, 0x53};  // some Blueprint body (without one an event does nothing: check 7)
        const void* const bp = body;
        const int two = 2;
        memcpy(fn + kStructScript, &bp, 8);
        memcpy(fn + kStructScript + 8, &two, 4);
        bool ok = true;
        const int ids[4] = {7, 150, 170, 0};
        for (const int id : ids) {
            run1(21, true);
            if (id) PreCall(map, id, nullptr);
            else PeHook(map, fn, nullptr);
            const bool first = t_loops == 1 && t_loopN == 2 && g_numPend == 0;
            c = replay(true);
            ok &= first && t_loops == 2 && t_loopN == 3 && c.waiting == 0 && c.early == 1 && c.readers == 0 &&
                  c.earlyWhy == (id ? id : kWhyEvent);
        }
        check(ok);
    }
    // 7: the hover events and the quiet events: no icon -> let through; with an icon, or a body that is not the audited one -> built
    {
        alignas(16) static uint8_t fn[0x100], cls[0x80], ub[0x100], ffs[0x100], call[3][0x40];
        static uint8_t ev[36], df[22], code[64], body[299], prop[3][8];
        memset(fn, 0, sizeof fn);
        memset(ffs, 0, sizeof ffs);
        memset(code, 0, sizeof code);
        memset(body, 0, sizeof body);
        memset(call, 0, sizeof call);
        memset(cls, 0, sizeof cls);
        memset(ub, 0, sizeof ub);
        memset(ev, 0, sizeof ev);
        memset(df, 0, sizeof df);
        g_nameDesiredFocus = NameId{0x7202, 0};
        g_nameInputMethod = NameId{0x7203, 0};
        g_nameUbergraph = NameId{0x7204, 0};
        g_nameMapClass = NameId{0x7205, 0};
        const void* q = cls;
        memcpy(cls + kObjName, &g_nameMapClass, sizeof(NameId));
        memcpy(fn + kObjOuter, &q, 8);
        memcpy(ub + kObjOuter, &q, 8);
        memcpy(ub + kObjName, &g_nameUbergraph, sizeof(NameId));
        g_nameFilterFocus = NameId{0x7206, 0};
        g_nameNotEqualBool = NameId{0x7207, 0};
        g_nameGetSubsystem = NameId{0x7208, 0};
        g_nameNavigate = NameId{0x7209, 0};
        auto put = [](uint8_t* at, const void* v) { memcpy(at, &v, 8); };
        auto put4 = [](uint8_t* at, uint32_t v) { memcpy(at, &v, 4); };
        int n = sizeof code;
        put(ub + kStructScript, code);
        memcpy(ub + kStructScript + 8, &n, 4);
        // the ubergraph: its head (where PopExecutionFlow goes on: 60), SetFilterFocusState(False) at 20
        const int at20 = 20;
        code[0] = 0x4C, code[1] = 60, code[5] = 0x4E, code[60] = 0x04, code[61] = 0x0B, code[62] = 0x53;
        code[at20] = 0x45, code[at20 + 13] = 0x28, code[at20 + 14] = 0x16, code[at20 + 15] = 0x4D;
        put4(code + at20 + 1, g_nameFilterFocus.index);
        put4(code + at20 + 5, g_nameFilterFocus.index);
        // SetFilterFocusState's body, as FilterFocusBodyOk wants it (its opcodes are tested against the game's bytes elsewhere)
        for (const auto& o : kFfsOps) body[o[0]] = static_cast<uint8_t>(o[1]);
        put4(body + 39, 296), put4(body + 72, 197), put4(body + 193, 296);
        for (const int at : {29, 54, 77}) put(body + at, prop[0]);
        for (const int at : {20, 63}) put(body + at, prop[1]);
        for (const int at : {2, 44}) put(body + at, prop[2]);
        memcpy(call[0] + kObjName, &g_nameNotEqualBool, sizeof(NameId));
        memcpy(call[1] + kObjName, &g_nameGetSubsystem, sizeof(NameId));
        memcpy(call[2] + kObjName, &g_nameNavigate, sizeof(NameId));
        put(body + 11, call[0]), put(body + 96, call[1]), put(body + 208, call[1]), put(body + 174, call[2]), put(body + 278, call[2]);
        memcpy(ffs + kObjName, &g_nameFilterFocus, sizeof(NameId));
        put(ffs + kObjOuter, cls);
        put(ffs + kStructScript, body);
        put4(ffs + kStructScript + 8, 299);
        put(cls + kStructChildren, ffs);
        const void* clsPtr = cls;
        auto event = [&](uint8_t kind, void* params) {  // 1 = let through, 0 = built first
            run1(21, true);
            memcpy(map + kObjClass, &clsPtr, 8);
            g_peFns[0] = fn;
            g_peKind[0] = kind;
            g_numPe = 1;
            PeHook(map, fn, params);
            const bool pass = t_loops == 0 && g_numPend == 1 && g_carry.readers == 1;
            const bool built = t_loops == 1 && g_numPend == 0 && g_carry.readers == 0;
            replay(true);
            return pass && t_loops == 1 ? 1 : built && t_loops == 2 ? 0 : -1;
        };
        void* none[2] = {nullptr, nullptr};
        void* icon[2] = {other, nullptr};
        check(event(3, none) == 1 && event(3, icon) == 0 && event(3, nullptr) == 0 && event(4, none) == 0);
        const int pointer = event(5, none);  // a pointer event without a body
        const int empty = event(2, none);    // no body, not native: ProcessEvent does nothing
        const uint32_t native = kFuncNative;
        memcpy(fn + kFnFlags, &native, 4);
        const int nativeEv = event(2, none) + event(5, none);
        memset(fn + kFnFlags, 0, 4);
        // BP_GetDesiredFocusTarget: ReturnValue = Self
        df[0] = 0x5F, df[10] = 0x17, df[11] = 0x04, df[21] = 0x53;
        q = df;
        memcpy(fn + kStructScript, &q, 8);
        n = 22;
        memcpy(fn + kStructScript + 8, &n, 4);
        const int wrongName = event(2, none);
        memcpy(fn + kObjName, &g_nameDesiredFocus, sizeof(NameId));
        const int focus = event(2, none);
        df[10] = 0x00;  // returns something else
        const int focusOther = event(2, none);
        // OnMapInputMethodChanged
        ev[0] = 0x64, ev[18] = 0x46, ev[27] = 0x1D, ev[32] = 0x16, ev[33] = 0x04, ev[34] = 0x0B, ev[35] = 0x53;
        q = ub;
        memcpy(ev + 19, &q, 8);
        n = at20;
        memcpy(ev + 28, &n, 4);
        q = ev;
        memcpy(fn + kStructScript, &q, 8);
        n = 36;
        memcpy(fn + kStructScript + 8, &n, 4);
        memcpy(fn + kObjName, &g_nameInputMethod, sizeof(NameId));
        const int method = event(2, none);
        // another Blueprint at any checked place: the code there, its argument, the body of SetFilterFocusState, another class
        auto changed = [&](uint8_t* at) {
            ++*at;
            const int r = event(2, none);
            --*at;
            return r;
        };
        int methodOther = changed(code + at20) | changed(code + at20 + 1) | changed(code + at20 + 13) | changed(code + at20 + 15) | changed(code) |
                          changed(code + 60) | changed(body + 38) | changed(body + 52) | changed(body + 72);
        put4(ffs + kStructScript + 8, 298);
        methodOther |= event(2, none);
        put4(ffs + kStructScript + 8, 299);
        clsPtr = ub;  // the widget's class is not the event's own
        methodOther |= event(2, none);
        clsPtr = cls;
        methodOther |= event(2, none) == 1 ? 0 : 1;
        check(pointer == 1 && empty == 1 && nativeEv == 0 && wrongName == 0 && focus == 1 && focusOther == 0 && method == 1 && methodOther == 0);
    }
    // 8: the hover finder: let through only when no marker of the list can lie under the cursor (position x zoom 2, radius 5,
    // half the largest kept icon); not for the local map's list, with a hovered icon, without the cursor or the helper, nor in a
    // mode that does not tell the readers apart
    {
        auto finder = [&](double x, double y, int mode = 21, uint8_t flag = 0, void (*edit)(uint8_t*) = nullptr) {
            run1(mode, true, nullptr, flag);
            t_cursor[0] = x, t_cursor[1] = y;
            if (edit) edit(self);
            PreCall(map, 2, nullptr);
            return g_numPend == 1 && t_loops == 0 && g_carry.readers == 1 ? 1 : g_numPend == 0 && t_loops == 1 && g_carry.earlyWhy == 2 ? 0 : -1;
        };
        const bool far_ = finder(5000, 5000) == 1 && t_hitSlot == slot && finder(207, 400) == 1 && finder(200, 393) == 1 && finder(800, 607) == 1;
        const bool near_ = finder(200, 400) == 0 && finder(205, 396) == 0 && finder(800, 605) == 0 && finder(std::numeric_limits<double>::quiet_NaN(), 400) == 0;
        const bool rest = finder(5000, 5000, 5) == 0 && finder(5000, 5000, 21, 1) == 0 &&
                          finder(5000, 5000, 21, 0, [](uint8_t* m) { memcpy(m + kOffHover, &m, 8); }) == 0 &&
                          finder(5000, 5000, 21, 0, [](uint8_t* m) { memset(m + kOffCursorSlot, 0, 8); }) == 0 &&
                          finder(5000, 5000, 21, 0, [](uint8_t*) { g_hit = HitFns{}; }) == 0;
        g_hit = HitFns{&FakeGeometry, &FakeSlotPos, &FakeToMap};
        e1[0x30] = 13;  // the player's marker: the finder never returns it
        const bool player = finder(200, 400) == 1;
        e1[0x30] = 1;
        // a kept icon (MapIconKeep) comes back with the size of its last paint: 40 x 10 -> 25 / 10 from the marker, + 1
        uint8_t* const sArr = g_objArray;
        const int sKept = g_numKept;
        const Kept sk0 = g_kept[0];
        alignas(16) static uint8_t arr8[0x40], item8[2 * 24];
        static uint8_t* chunk8[1];
        chunk8[0] = item8;
        const void* q = chunk8;
        memcpy(arr8 + 0x10, &q, 8);
        const int two = 2, one = 1;
        memcpy(arr8 + 0x24, &two, 4);
        q = other;
        memcpy(item8 + 24, &q, 8);
        g_objArray = arr8;
        auto sized8 = [&](double x, double y) {
            run1(21, true);
            memcpy(other + 0xC, &one, 4);
            g_numKept = 1;
            g_kept[0].obj = other;
            t_iconSize[0] = 40, t_iconSize[1] = 10;
            t_cursor[0] = x, t_cursor[1] = y;
            PreCall(map, 2, nullptr);
            g_numKept = 0;
            return g_numPend == 1;
        };
        const bool sizes = !sized8(225, 400) && sized8(227, 400) && !sized8(200, 410) && sized8(200, 412);
        g_objArray = sArr;
        g_numKept = sKept;
        g_kept[0] = sk0;
        check(far_ && near_ && rest && player && sizes);
        run1(21, true);
        PreCall(other, 2, nullptr);  // the finder of another map widget: its own icons (none wait)
        check(g_numPend == 1 && t_loops == 0);
        replay(true);
    }
    // 9: in between, outside any run: a clear drops the list unseen; a size pass waits with its list; another list runs after it
    run1(21, true);
    ClearHook(map);
    const bool dropped = t_loops == 0 && t_clears == 1 && t_frees == 2 && g_numPend == 0;
    c = replay(false);
    const bool none9 = c.waiting == 0 && c.early == 0 && t_loops == 0;
    run1(21, true);
    SizeHook(map);
    const bool sized = t_sizes == 0 && g_numPend == 1;
    replay(false);
    const bool sizedThen = t_loops == 1 && t_sizes == 1;
    run1(21, true);
    LoopHook(map, &p2, 0);
    const bool second = t_loops == 2 && t_loopN == 3 && g_numPend == 0;
    c = replay(false);
    check(dropped && none9 && sized && sizedThen && second && c.early == 1 && c.earlyWhy == kWhyWork && t_loops == 2);
    // 10: MapPopupSpread switched off in between: the next hook builds the list first; with no hook, the frame's end does
    run1(21, true);
    g_mode.store(0);
    PreCall(map, 2, nullptr);
    c = MapPopupSpreadCarryEnd(false);
    check(t_loops == 1 && g_numPend == 0 && c.early == 1 && c.earlyWhy == kWhySafety);
    // 11: the map widget goes away in between (garbage, another object at its index, a new serial number): the list is let go,
    // nothing is built; a widget that is not in the array at all is never made to wait
    {
        alignas(16) static uint8_t arr[0x40], items[4 * 24];
        static uint8_t* chunks[1];
        auto world = [&] {
            memset(arr, 0, sizeof arr);
            memset(items, 0, sizeof items);
            chunks[0] = items;
            const void* q = chunks;
            memcpy(arr + 0x10, &q, 8);
            const int num = 4, serial = 77;
            memcpy(arr + 0x24, &num, 4);
            q = self;
            memcpy(items + 2 * 24, &q, 8);
            memcpy(items + 2 * 24 + 16, &serial, 4);
        };
        auto scene = [&](void (*edit)(uint8_t*), bool inArray = true) {
            reset(21);
            world();
            const int index = inArray ? 2 : 3;
            memcpy(self + 0xC, &index, 4);
            MapPopupSpreadPairing(true);
            LoopHook(map, &p1, 0);
            MapPopupSpreadCarryArm(arr);
            MapPopupSpreadPairing(false);
            const bool waits11 = g_numPend == 1;
            if (edit) edit(items + 2 * 24);
            MapPopupSpreadCarryEnd(false);
            MapPopupSpreadPairing(true);
            MapPopupSpreadPairing(false);
            const int gone = MapPopupSpreadCarryEnd(false).gone;
            return (waits11 ? 100 : 0) + t_loops * 10 + gone;
        };
        const bool alive = scene(nullptr) == 110;
        const bool garbage = scene([](uint8_t* it) { const int f = 1 << 21; memcpy(it + 8, &f, 4); }) == 101 && t_frees == 2;
        const bool reused = scene([](uint8_t* it) { memset(it, 0, 8); }) == 101;
        const bool serial = scene([](uint8_t* it) { const int v = 78; memcpy(it + 16, &v, 4); }) == 101;
        const bool notIn = scene(nullptr, false) == 10;
        check(alive && garbage && reused && serial && notIn);
    }
    // 12: two map widgets with a list each: both wait; a reader on either builds both, in order; the replay's push replaces its own
    // widget's list only, the other one's is built at that run's end
    auto two = [&] {
        reset(21);
        memcpy(other + kOffZoom, &zoom, 4);
        MapPopupSpreadPairing(true);
        LoopHook(map, &p1, 0);
        LoopHook(other, &p2, 0);
        MapPopupSpreadCarryArm(nullptr);
        MapPopupSpreadPairing(false);
        return g_numPend == 2 && t_loops == 0;
    };
    const bool wait12 = two();
    PreCall(other, 7, nullptr);
    const bool both12 = t_loops == 2 && t_loopN == 3 && g_numPend == 0 && g_carry.early == 2;
    replay(false);
    const bool again12 = two();
    c = replay(true);
    check(wait12 && both12 && again12 && c.waiting == 2 && c.early == 0 && t_loops == 2 && t_frees == 2 + 3 + 3 && g_numPend == 0);
    g_numPend = 0;
    g_numWs = 0;
    g_carry = Carry{};
    g_window = false;
    g_mode.store(sm);
    g_numPe = snp;
    g_mapIdEnd = sIdEnd;
    g_installed = si;
    g_testGt = g_testAnyCaller = false;
    g_origClear = scl;
    g_origLoop = sl;
    g_origSize = ss;
    g_free = sf;
    g_copyEntry = sc;
    g_origPe = spe;
    g_hit = sh;
    g_st = sst;
    g_work = sw;
    g_rs = srs;
    g_nameDesiredFocus = sn[0];
    g_nameInputMethod = sn[1];
    g_nameUbergraph = sn[2];
    g_nameMapClass = sn[3];
    g_nameMouseMove = sn[4];
    g_nameFilterFocus = sn[5];
    g_nameNotEqualBool = sn[6];
    g_nameGetSubsystem = sn[7];
    g_nameNavigate = sn[8];
    return fail;
}
// The distance rule (CarryFinderMisses) against the game's own helper (exe+0x4917D90, its code copied next to the exe with its six
// calls redirected to fakes) on random maps: where the rule says "no icon", the helper must say so too. Bit 1: no copy; 2: the rule
// passed a marker the helper finds; 4: the rule refuses far markers; 8: too few of each kind.
namespace {
// MapShownListParts on fakes: the loop notes each entry's own number (kept in its text length field) and fills the icon count
int t_shIds[256];
int t_shN = 0, t_shLoops = 0, t_shSizes = 0;
float t_shZoom = 0;
void ShownLoopFake(uint8_t* self, TArr* arr, uint8_t)
{
    ++t_shLoops;
    for (int i = 0; i < arr->num && t_shN < 256; ++i) memcpy(&t_shIds[t_shN++], arr->data + static_cast<size_t>(i) * 0x50 + 0x48, 4);
    *reinterpret_cast<int*>(self + kOffMap + 8) += arr->num;
}
void ShownSizeFake(uint8_t* self)
{
    ++t_shSizes;
    memcpy(&t_shZoom, self + kOffZoom, 4);
}
void ShownClearFake(uint8_t* self) { memset(self + kOffMap + 8, 0, 4); }
int t_shHidden = 0;
}  // namespace
int MapShownPartsTestLogic()
{
    int fail = 0, checks = 0;
    auto check = [&](bool c) {
        ++checks;
        if (!c && !fail) fail = checks;
    };
    const LoopFn sl = g_origLoop;
    const SizeFn ss = g_origSize;
    const FreeFn sf = g_free;
    const CopyFn sc = g_copyEntry;
    const ClearFn scl = g_origClear;
    const PeFn spe = g_origPe;
    const HitFns sh = g_hit;
    const int sm = g_mode.load(), snp = g_numPe, sIdEnd = g_mapIdEnd, sk = g_shownKey.load(), sLater = g_laterKey.load(), sLocal = g_localOnce.load();
    const int sMove = g_idMouseMove, sPos = g_idPlayerPos, sReq = g_idRequestPos, sZoomId = g_idSetZoom;
    static const void* sfn[64];
    static uint8_t skd[64];
    memcpy(sfn, g_peFns, sizeof sfn), memcpy(skd, g_peKind, sizeof skd);
    NameId snames[kNumQuiet];
    memcpy(snames, g_nameQuiet, sizeof snames);
    const uint8_t* const sret = g_destructRet;
    const int sAhead = g_aheadKey.load(), sTop[2] = {g_ah.topTotal, g_ah.topUp};
    const int64_t sSet = g_testSettings;
    const bool si = g_installed;
    const Stats sst = g_st;
    const MapIconWork sw = g_work;
    const ReuseStats srs = g_rs;
    const ShownStats sss = g_ss;
    const uint64_t sfrm = g_frame;
    uint8_t* const sarr = g_objArray;
    g_origClear = &ShownClearFake;
    g_origLoop = &ShownLoopFake;
    g_origSize = &ShownSizeFake;
    g_free = &FakeFree;
    g_copyEntry = &FakeCopy;
    g_origPe = [](void*, void*, void*) {};
    g_testGt = g_testAnyCaller = g_installed = true;
    g_testHidden = [](const void*) { return t_shHidden; };
    g_testBusyMs = 50;  // no room: the smallest part
    g_testShownStep = true;
    g_shownFirstUs = 0;
    g_laterKey.store(0);
    g_localOnce.store(0);
    g_mapIdEnd = 165;
    g_idMouseMove = 120, g_idPlayerPos = 113, g_idRequestPos = 138, g_idSetZoom = 143;
    g_hit = HitFns{&FakeGeometry, &FakeSlotPos, &FakeToMap};
    constexpr int kN = 40;
    alignas(16) static uint8_t self[0x700], other[0x700], slot[0x40], array[0x40], e[kN * 0x50], fn[3][0x100];
    static KItem items[4];
    static KItem* chunks[1];
    chunks[0] = items;
    KItem** cp = chunks;
    memset(array, 0, sizeof array);
    memcpy(array + 0x10, &cp, 8);
    const int32_t four = 4;
    memcpy(array + 0x24, &four, 4);
    g_objArray = array;
    memset(e, 0, sizeof e);
    memset(fn, 0, sizeof fn);
    const void* const str = slot;
    for (int i = 0; i < kN; ++i) {  // a row of markers 100 apart; the player stands at number 20 and comes late in the list
        const double at[2] = {i == 37 ? 2000.0 : 100.0 * i, 0};
        memcpy(e + i * 0x50, at, 16);
        e[i * 0x50 + 0x30] = i == 37 ? 14 : 1;
        memcpy(e + i * 0x50 + 0x40, &str, 8);
        memcpy(e + i * 0x50 + 0x48, &i, 4);
    }
    TArr list{e, kN, kN};
    const float zoom = 1.0f, zoom2 = 3.0f, radius = 5.0f;
    auto reset = [&](int key, int ready) {
        if (g_shown.on) ShownDrop(&g_ss.dropped);
        while (g_numPend) {
            Pending p = TakePend(0);
            DestroyList(p.list);
        }
        memset(self, 0, sizeof self);
        memset(other, 0, sizeof other);
        memset(items, 0, sizeof items);
        const int32_t one = 1;
        memcpy(self + kObjIndexOff, &one, 4);
        items[1].object = self;
        items[1].serial = 77;
        memcpy(self + kOffZoom, &zoom, 4);
        memcpy(self + kOffCursorRadius, &radius, 4);
        const void* sp = slot;
        memcpy(self + kOffCursorSlot, &sp, 8);
        t_cursor[0] = t_cursor[1] = 1e6;
        t_iconSize[0] = t_iconSize[1] = 0;
        g_numWs = 0;
        g_shownHad = ShownHad{};
        g_mode.store(21);
        g_carry = Carry{};
        g_testShownStock = 1;
        g_shownKey.store(key);
        g_testReady = ready;
        t_shHidden = 0;
        t_shN = t_shLoops = t_shSizes = t_frees = 0;
    };
    auto openMap = [&](uint8_t flag = 0, bool size = false) {  // the open's pairing run: clear, list (and its size pass)
        MapPopupSpreadPairing(true);
        ClearHook(self);
        LoopHook(self, &list, flag);
        if (size) SizeHook(self);
        MapPopupSpreadPairing(false);
    };
    auto ends = [&](int n) {
        for (int i = 0; i < n; ++i) MapPopupSpreadFrameEnd(g_frame + 1);
    };
    auto each = [&](int from) {  // every marker exactly once since entry `from` of the record
        bool seen[kN] = {};
        for (int i = from; i < t_shN; ++i) {
            if (t_shIds[i] < 0 || t_shIds[i] >= kN || seen[t_shIds[i]]) return false;
            seen[t_shIds[i]] = true;
        }
        return t_shN - from == kN;
    };
    // 1: off: one build of the whole list in its own order, as before
    reset(0, 0);
    openMap();
    bool order = true;
    for (int i = 0; i < kN; ++i) order &= t_shIds[i] == i;
    check(t_shLoops == 1 && t_shN == kN && order && !g_shown.on && t_frees == kN);
    // 2: on, nothing ready: the player's marker and the seven nearest first; nothing more at this frame's end; then a part per frame end,
    // each marker once, the copy freed once
    reset(1, 0);
    openMap();
    bool nearest = g_shown.on && t_shN == 8 && t_shIds[0] == 37;
    for (int i = 1; i < 8; ++i) nearest &= t_shIds[i] >= 16 && t_shIds[i] <= 24;
    ends(1);
    const bool sameFrame = t_shN == 8;
    ends(1);
    const bool second = t_shN == 16 && t_frees == 0;
    ends(3);
    check(nearest && sameFrame && second && !g_shown.on && each(0) && t_frees == kN);
    // 3: enough ready: one build (16 missing still go at once, 17 do not); the local map's list and a hidden page: one build
    reset(1, kN - 16), openMap();
    const bool enough = t_shLoops == 1 && t_shN == kN;
    reset(1, kN - 17), openMap();
    const bool tooFew = g_shown.on && t_shN == 8;
    reset(1, 0), openMap(1);
    const bool local = t_shLoops == 1 && t_shN == kN;
    reset(1, 0), t_shHidden = 1, openMap();
    check(enough && tooFew && local && t_shLoops == 1 && t_shN == kN);
    // 4: the hover finder: a waiting marker at the cursor is there before it runs, nothing else; none near: nothing
    reset(1, 0), openMap();
    PreCall(self, 2, nullptr);
    const bool noneNear = t_shN == 8;
    t_cursor[0] = 300, t_cursor[1] = 0;
    PreCall(self, 2, nullptr);
    const bool atCursor = t_shN == 9 && t_shIds[8] == 3 && g_shown.on;
    ends(5);
    check(noneNear && atCursor && each(0) && !g_shown.on);
    // 5: natives that read no waiting marker pass, on this map or on the page's other one; any other gets them all first, in one go
    {
        reset(1, 0), openMap();
        for (const int id : {6, 10, 113, 120, 138, 143}) PreCall(self, id, nullptr);
        PreCall(other, 150, nullptr);
        bool ok = t_shN == 8 && g_shown.on;
        for (const int id : {3, 150, 170}) {
            reset(1, 0), openMap();
            PreCall(self, id, nullptr);
            ok &= each(0) && !g_shown.on && t_shLoops == 2;
        }
        check(ok);
    }
    // 6: events: quiet and hover ones pass, any other gets them all; a quiet event inside the open's run lets the first part be built
    {
        for (int i = 0; i < 3; ++i) g_peFns[i] = fn[i];
        g_peKind[0] = 2, g_peKind[1] = 3, g_peKind[2] = 0;
        g_numPe = 3;
        void* icon = slot;
        reset(1, 0), openMap();
        PeHook(self, fn[0], nullptr), PeHook(self, fn[1], &icon), PeHook(other, fn[2], nullptr);
        const bool pass = t_shN == 8 && g_shown.on;
        PeHook(self, fn[2], nullptr);
        const bool rest = each(0) && !g_shown.on;
        reset(1, 0);
        MapPopupSpreadPairing(true);
        LoopHook(self, &list, 0);
        PeHook(self, fn[0], nullptr);
        const bool inRun = t_shN == 8 && g_shown.on && g_numPend == 0;
        MapPopupSpreadPairing(false);
        reset(1, 0);
        MapPopupSpreadPairing(true);
        LoopHook(self, &list, 0);
        PeHook(self, fn[2], nullptr);
        const bool whole = t_shLoops == 1 && t_shN == kN;
        MapPopupSpreadPairing(false);
        // the pointer's events (the kinds as MouseKindOf gives them): one without a body passes; the two pointer shapes only on a map of the
        // event's own class
        static uint8_t cls[0x40], otherCls[0x40];
        const void *own = cls, *foreign = otherCls;
        const int len = 72;
        memcpy(fn[1] + kStructScript + 8, &len, 4);
        g_peKind[0] = 5, g_peKind[1] = 6;
        bool pointer = true;
        for (const void* const of : {own, foreign}) {
            memcpy(fn[1] + kObjOuter, &of, 8);
            reset(1, 0), openMap();
            memcpy(self + kObjClass, &own, 8);
            PeHook(self, fn[0], nullptr);
            pointer &= t_shN == 8 && g_shown.on;
            PeHook(self, fn[1], nullptr);
            pointer &= of == own ? t_shN == 8 && g_shown.on : each(0) && !g_shown.on;
        }
        // each quiet event told by its name, as the game sends it, and one of another name with a body of its own
        static uint8_t ev[0x100], body[8];
        bool byName = true;
        for (int i = 0; i < kNumQuiet; ++i) g_nameQuiet[i] = NameId{0x7300u + static_cast<uint32_t>(i), 0};
        for (int i = 0; i <= kNumQuiet; ++i) {
            const NameId n{i < kNumQuiet ? 0x7300u + static_cast<uint32_t>(i) : 0u, 0};
            const void* const script = body;
            const int five = 5;
            memset(ev, 0, sizeof ev);
            memcpy(ev + kObjName, &n, sizeof n), memcpy(ev + kStructScript, &script, 8), memcpy(ev + kStructScript + 8, &five, 4);
            reset(1, 0), openMap();
            g_numPe = 0;
            PeHook(self, ev, nullptr);
            byName &= i < kNumQuiet ? g_peKind[0] == 2 && t_shN == 8 && g_shown.on : g_peKind[0] == 0 && each(0) && !g_shown.on;
        }
        check(pass && rest && inRun && whole && pointer && byName);
    }
    // 7: the game clears and sends the list again two frames later: the rest of the first is let go, and the new first part shows
    // at least what was there, in the same order; also a far marker that was made early because the pointer was on it
    {
        reset(1, 0), openMap();
        ends(3);
        const int had = t_shN;
        openMap();
        bool ok = had == 24 && t_shN == 2 * had && g_shown.on && t_frees == kN;
        for (int i = 0; ok && i < had; ++i) ok = t_shIds[i] == t_shIds[had + i];
        ends(3);
        ok = ok && each(had) && !g_shown.on && t_frees == 2 * kN;
        reset(1, 0), openMap();
        t_cursor[0] = 300, t_cursor[1] = 0;
        PreCall(self, 2, nullptr);
        const bool early = t_shN == 9 && t_shIds[8] == 3;
        openMap();
        bool there = t_shN == 25 && g_shown.on;  // nine must be there: two steps
        for (int i = 0; there && i < 9; ++i) {
            bool found = false;
            for (int k = 9; k < 9 + 9; ++k) found |= t_shIds[k] == t_shIds[i];
            there = found;
        }
        ends(4);
        check(ok && early && there && each(9) && !g_shown.on);
    }
    // 8: the map goes away, or closes: nothing more is built, the copy is freed
    reset(1, 0), openMap();
    items[1].serial = 78;
    ends(3);
    const bool gone = t_shN == 8 && !g_shown.on && t_frees == kN;
    reset(1, 0), openMap();
    ClearHook(self);
    ends(3);
    const bool cleared = t_shN == 8 && !g_shown.on && t_frees == kN && g_ah.topTotal == sTop[0];
    // ... a close: MapIconAhead is told how many markers the next opening needs (+ 4 only, and only when the settings are counted)
    {
        g_destructRet = slot;
        g_testSettings = 1, g_testSettingsReal = true;
        g_ah.topTotal = g_ah.topUp = 0;
        g_aheadKey.store(1);
        reset(1, 0), openMap();
        ClearHookAt(self, slot);
        const bool without = g_ah.topTotal == 0 && !g_shown.on;
        g_aheadKey.store(5);
        reset(1, 0), openMap();
        ClearHookAt(self, slot);
        const bool with = g_ah.topTotal == kN && g_ah.topUp == 0 && !g_shown.on && !g_shownHad.self;
        g_ah.topTotal = 0;
        reset(1, 0), openMap();
        ends(6);  // all there
        ClearHookAt(self, slot);
        check(gone && cleared && without && with && g_ah.topTotal == 0);
        g_ah.topTotal = sTop[0], g_ah.topUp = sTop[1];
        g_destructRet = sret, g_testSettings = sSet, g_aheadKey.store(sAhead);
    }
    // 9: the size pass: after the first part with the zoom it was called with; one that comes in between runs at once and
    // again after each later part with its own zoom; the map's zoom is left as it is
    {
        reset(1, 0);
        openMap(0, true);
        const bool first = t_shSizes == 1 && t_shZoom == zoom;
        memcpy(self + kOffZoom, &zoom2, 4);
        ends(2);
        const bool then = t_shSizes == 2 && t_shZoom == zoom;
        SizeHook(self);
        const bool between = t_shSizes == 3 && t_shZoom == zoom2 && t_shN == 16;
        ends(3);
        float now;
        memcpy(&now, self + kOffZoom, 4);
        check(first && then && between && t_shSizes == 6 && t_shZoom == zoom2 && now == zoom2 && !g_shown.on);
    }
    // 10: the key or MapPopupSpread switched off meanwhile: the rest comes at once
    reset(1, 0), openMap();
    ends(1);
    g_shownKey.store(0);
    ends(1);
    const bool keyOff = each(0) && !g_shown.on;
    reset(1, 0), openMap();
    g_mode.store(0);
    PreCall(self, 6, nullptr);
    check(keyOff && each(0) && !g_shown.on);
    // 11: with room in the frame a part goes on past one step
    reset(1, 0), openMap();
    g_testShownStep = false, g_testBusyMs = 5;
    ends(2);
    const bool goesOn = each(0) && !g_shown.on && t_shLoops == 5;
    // ... but not past the time the size pass takes after it
    reset(1, 0), openMap(0, true);
    ends(1);
    g_shown.sizeMs = 20;
    ends(1);
    check(goesOn && t_shN == 16 && g_shown.on && g_shown.sizeMs < 20);
    // 12: a map that is not the game's own (a map mod): one build in the list's own order, nothing waits
    reset(1, 0);
    g_testShownStock = 0;
    openMap();
    bool foreignMap = t_shLoops == 1 && t_shN == kN && !g_shown.on;
    for (int i = 0; i < kN; ++i) foreignMap &= t_shIds[i] == i;
    check(foreignMap);
    reset(0, 0);
    g_testShownStep = false, g_testBusyMs = -1, g_testReady = -1, g_testHidden = nullptr, g_shownFirstUs = kShownFirstUs;
    g_origLoop = sl, g_origSize = ss, g_free = sf, g_copyEntry = sc, g_origClear = scl, g_origPe = spe;
    g_hit = sh, g_mode.store(sm), g_numPe = snp, g_mapIdEnd = sIdEnd, g_shownKey.store(sk), g_laterKey.store(sLater), g_localOnce.store(sLocal);
    g_idMouseMove = sMove, g_idPlayerPos = sPos, g_idRequestPos = sReq, g_idSetZoom = sZoomId;
    memcpy(g_peFns, sfn, sizeof sfn), memcpy(g_peKind, skd, sizeof skd), memcpy(g_nameQuiet, snames, sizeof snames);
    g_installed = si, g_objArray = sarr;
    g_testGt = g_testAnyCaller = false;
    g_numWs = 0, g_carry = Carry{}, g_shownHad = ShownHad{};
    g_st = sst, g_work = sw, g_rs = srs, g_ss = sss, g_frame = sfrm;
    return fail;
}

namespace {
double t_anchor[2] = {};
const void* FakeStaticClass() { return t_anchor; }
bool FakeIsA(const void*, const void*) { return true; }
const double* FakeAnchors(const void*, double* out)
{
    out[0] = t_anchor[0], out[1] = t_anchor[1];
    return out;
}
}  // namespace
int MapSpreadTestFinderRule(const GameModule& game)
{
    Sites s;
    HitFns h;
    if (!Discover(game, &s) || !FindHitFns(game, s.entries[0], &h)) return 1;
    const uint8_t* const src = RipTarget(const_cast<uint8_t*>(s.entries[0]) + 0x33, 1, 5);
    constexpr size_t kLen = 0x214, kThunks = 0x220;
    uint8_t* const code = AllocNearGame(0x280);
    if (!code || src[kLen - 1] != 0xC3) return 1;
    memcpy(code, src, kLen);
    const struct { size_t at; void* fn; } calls[6] = {
        {0x32, reinterpret_cast<void*>(&FakeStaticClass)}, {0x3E, reinterpret_cast<void*>(&FakeIsA)}, {0x93, reinterpret_cast<void*>(&FakeAnchors)},
        {0xC3, reinterpret_cast<void*>(&FakeGeometry)}, {0xED, reinterpret_cast<void*>(&FakeSlotPos)}, {0xFD, reinterpret_cast<void*>(&FakeToMap)}};
    for (int i = 0; i < 6; ++i) {
        uint8_t* const th = code + kThunks + i * 12;  // mov rax, fn; jmp rax
        th[0] = 0x48, th[1] = 0xB8, th[10] = 0xFF, th[11] = 0xE0;
        memcpy(th + 2, &calls[i].fn, 8);
        if (code[calls[i].at] != 0xE8) return 1;
        const int32_t rel = static_cast<int32_t>(th - (code + calls[i].at + 5));
        memcpy(code + calls[i].at + 1, &rel, 4);
    }
    for (const size_t d : {0x11E, 0x16D, 0x186}) {  // 0.5 and the sign mask, by rip
        int32_t rel;
        memcpy(&rel, code + d, 4);
        const int64_t moved = rel + (src - code);
        if (moved != static_cast<int32_t>(moved)) return 1;
        rel = static_cast<int32_t>(moved);
        memcpy(code + d, &rel, 4);
    }
    DWORD old;
    if (!VirtualProtect(code, 0x280, PAGE_EXECUTE_READ, &old)) return 1;
    FlushInstructionCache(GetCurrentProcess(), code, 0x280);
    const auto helper = reinterpret_cast<bool (*)(const void*, const void*, float*)>(code);
    const HitFns sh = g_hit;
    const int snk = g_numKept, sNum = g_numPend;
    const Kept sk0 = g_kept[0];
    const Pending sp0 = g_pend[0];
    uint8_t* const sArr = g_objArray;
    alignas(16) static uint8_t map[0x700], icon[0x100], slot[0x40], arr[0x40], item[2 * 24], e[0x50];  // zero: called once
    static uint8_t* chunk[1];
    auto put = [](uint8_t* at, const void* v) { memcpy(at, &v, 8); };
    auto putF = [](uint8_t* at, float v) { memcpy(at, &v, 4); };
    put(icon + 0x30, slot);
    put(map + kOffCursorSlot, slot);
    chunk[0] = item;  // the icon is also the one kept icon, so that its size counts
    put(arr + 0x10, chunk);
    const int two = 2, one = 1;
    memcpy(arr + 0x24, &two, 4);
    put(item + 24, icon);
    memcpy(icon + 0xC, &one, 4);
    g_objArray = arr;
    g_numKept = 1;
    g_kept[0].obj = icon;
    g_hit = HitFns{&FakeGeometry, &FakeSlotPos, &FakeToMap};
    g_pend[0] = Pending{};
    g_pend[0].self = map;
    g_pend[0].list = TArr{e, 1, 1};
    g_numPend = 1;
    e[0x30] = 1;
    uint64_t seed = 0x2545F4914F6CDD1Dull;
    auto rnd = [&](double lo, double hi) {
        seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
        return lo + (hi - lo) * (static_cast<double>(seed >> 11) / 9007199254740992.0);
    };
    int fail = 0, passes = 0, hits = 0, edge = 0;
    for (int k = 0; k < 200000; ++k) {
        const double size[2] = {rnd(500, 9000), rnd(500, 9000)}, at[2] = {rnd(0, size[0]), rnd(0, size[1])};
        const float zoom = static_cast<float>(rnd(0.2, 4)), radius = static_cast<float>(rnd(0, 40));
        memcpy(map + kOffMapSize, size, 16);
        putF(map + kOffZoom, zoom);
        putF(map + kOffCursorRadius, radius);
        memcpy(e, at, 16);
        for (int a = 0; a < 2; ++a) {
            t_anchor[a] = at[a] / size[a];  // UpdateOrCreateMapIcon's SetAnchors
            t_iconSize[a] = k & 1 ? static_cast<float>(rnd(0, 80)) : 0.0f;
            // most cursors close to the limit, some anywhere
            const double lim = t_iconSize[a] * 0.5 + radius, side = rnd(-1, 1) < 0 ? -1.0 : 1.0;
            t_cursor[a] = at[a] * zoom + (k % 5 ? side * rnd(0, lim + 3) : rnd(-3000, 3000));
        }
        float dist = 0;
        const bool hit = helper(map, icon, &dist), pass = CarryFinderMisses(map);
        double over = 0;
        for (int a = 0; a < 2; ++a) {
            const double d = t_cursor[a] - at[a] * zoom, o = (d < 0 ? -d : d) - (t_iconSize[a] * 0.5 + radius);
            if (o > over) over = o;
        }
        if (pass && hit) fail |= 2;
        if (!pass && over > 1.01) fail |= 4;
        if (pass) ++passes;
        if (hit) ++hits;
        if (!pass && !hit) ++edge;
    }
    if (passes < 20000 || hits < 20000 || edge < 100) fail |= 8;
    if (fail) printf("    finder rule: let through %d, helper hits %d, built although no hit %d\n", passes, hits, edge);
    g_pend[0] = sp0;
    g_numPend = sNum;
    g_kept[0] = sk0;
    g_numKept = snk;
    g_objArray = sArr;
    g_hit = sh;
    return fail;
}
bool MapSpreadTestHitFns(const GameModule& game, uint32_t rva[3])  // self-test: the finder's helper on the mapped exe
{
    Sites s;
    HitFns h;
    if (!Discover(game, &s) || !FindHitFns(game, s.entries[0], &h)) return false;
    rva[0] = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(h.cachedGeometry) - game.base);
    rva[1] = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(h.slotPosition) - game.base);
    rva[2] = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(h.toMap) - game.base);
    return true;
}

// Self-test seam for the pacing simulator (selftest_mapopensplit.h): a fake map widget whose lists call back when they are built.
namespace {
void (*t_builtCb)(int entries) = nullptr;
alignas(16) uint8_t t_pcMap[0x700];
alignas(16) uint8_t t_pcList[4 * 0x50];
struct PcSaved {
    LoopFn loop;
    SizeFn size;
    ClearFn clear;
    FreeFn free;
    CopyFn copy;
    int mode;
    bool installed;
    Stats st;
    ReuseStats rs;
    MapIconWork work;
} t_pcSaved;
void PcLoop(uint8_t*, TArr* a, uint8_t)
{
    if (t_builtCb) t_builtCb(a->num);
}
}  // namespace
void MapSpreadTestBegin(void (*built)(int entries))
{
    t_pcSaved = PcSaved{g_origLoop, g_origSize, g_origClear, g_free, g_copyEntry, g_mode.load(), g_installed, g_st, g_rs, g_work};
    g_origLoop = &PcLoop;
    g_origSize = [](uint8_t*) {};
    g_origClear = [](uint8_t*) {};
    g_free = [](void*) {};
    g_copyEntry = &FakeCopy;
    g_testGt = g_testAnyCaller = g_installed = true;
    memset(t_pcMap, 0, sizeof t_pcMap);
    t_builtCb = built;
    g_numWs = 0;
    g_carry = Carry{};
    g_mode.store(17);  // drop + once (no reuse: the fake map has no icons to compare)
}
void MapSpreadTestList(int entries)
{
    TArr a{t_pcList, entries, entries};
    LoopHook(t_pcMap, &a, 0);
}
void MapSpreadTestClear() { ClearHook(t_pcMap); }
void MapSpreadTestReader(int id) { PreCall(t_pcMap, id, nullptr); }
int MapSpreadTestPending() { return g_numPend; }
void MapSpreadTestEnd()
{
    g_numPend = 0;
    g_numWs = 0;
    g_window = false;
    g_carry = Carry{};
    g_testGt = g_testAnyCaller = false;
    t_builtCb = nullptr;
    g_origLoop = t_pcSaved.loop;
    g_origSize = t_pcSaved.size;
    g_origClear = t_pcSaved.clear;
    g_free = t_pcSaved.free;
    g_copyEntry = t_pcSaved.copy;
    g_mode.store(t_pcSaved.mode);
    g_installed = t_pcSaved.installed;
    g_st = t_pcSaved.st;
    g_rs = t_pcSaved.rs;
    g_work = t_pcSaved.work;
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
// mapbuild13 (L2): the property-offset cache on fake keys against a plain list of the same entries: the same name on two classes
// at different offsets, keys that land on the same slot, a full table (no store, the walk's answer every time), null keys never
// stored; the real table is saved and put back. Returns a bit per failed check.
int MapIconKeepPropCacheTest()
{
    int fail = 0, bit = 1;
    auto check = [&](bool c) {
        if (!c) fail |= bit;
        bit <<= 1;
    };
    static PropKey saved[kPropSlots];
    memcpy(saved, g_props, sizeof g_props);
    const int savedN = g_numProps;
    memset(g_props, 0, sizeof g_props);
    g_numProps = 0;
    static const char kA[] = "WidgetTree", kB[] = "Slots", kC[] = "Content";
    const char* const names[3] = {kA, kB, kC};
    static uint8_t classes[700][16];
    struct Ref {
        const void* cls;
        const char* name;
        int off, size;
    };
    static Ref ref[2100];
    int nref = 0;
    // 1: same name, two classes, other offsets; 2: found again with its size
    int slot = -1;
    check(!PropCacheFind(classes[0], kA, &slot) && slot >= 0 && PropCacheAdd(slot, classes[0], kA, 0x100, 8));
    check(!PropCacheFind(classes[1], kA, &slot) && slot >= 0 && PropCacheAdd(slot, classes[1], kA, 0x228, 8));
    const PropKey* k0 = PropCacheFind(classes[0], kA, &slot);
    const PropKey* k1 = PropCacheFind(classes[1], kA, &slot);
    check(k0 && k1 && k0->off == 0x100 && k1->off == 0x228 && k0->size == 8);
    // 3: a "not found" entry (-1) is cached as such
    check(!PropCacheFind(classes[0], kB, &slot) && PropCacheAdd(slot, classes[0], kB, -1, 0));
    const PropKey* kn = PropCacheFind(classes[0], kB, &slot);
    check(kn && kn->off == -1);
    ref[nref++] = {classes[0], kA, 0x100, 8};
    ref[nref++] = {classes[1], kA, 0x228, 8};
    ref[nref++] = {classes[0], kB, -1, 0};
    // 4: fill up to the cap with keys spread and colliding (adjacent class addresses, three names), all found with their values
    bool allAdded = true;
    for (int c = 0; c < 700 && g_numProps < kPropMax; ++c)
        for (int n = 0; n < 3 && g_numProps < kPropMax; ++n) {
            if (PropCacheFind(classes[c], names[n], &slot)) continue;
            const int off = 0x30 + c * 8 + n, size = 4 + n;
            if (!PropCacheAdd(slot, classes[c], names[n], off, size)) allAdded = false;
            ref[nref++] = {classes[c], names[n], off, size};
        }
    check(allAdded && g_numProps == kPropMax);
    bool same = true;
    for (int r = 0; r < nref; ++r) {
        const PropKey* const k = PropCacheFind(ref[r].cls, ref[r].name, &slot);
        if (!k || k->off != ref[r].off || k->size != ref[r].size) same = false;
    }
    check(same);
    // 5: full: a new key is not found and gets no slot (PropOff then walks the class every time, as the old full list did)
    static uint8_t extra[16];
    check(!PropCacheFind(extra, kA, &slot) && slot == -1 && !PropCacheAdd(slot, extra, kA, 1, 1));
    // 6: null class or name: never found, never stored
    check(!PropCacheFind(nullptr, kA, &slot) && slot == -1 && !PropCacheFind(classes[0], nullptr, &slot) && slot == -1);
    // 7: a slot already taken is not overwritten
    int taken = -1;
    for (int i = 0; i < kPropSlots && taken < 0; ++i)
        if (g_props[i].cls) taken = i;
    check(taken >= 0 && !PropCacheAdd(taken, extra, kA, 1, 1));
    memcpy(g_props, saved, sizeof g_props);
    g_numProps = savedN;
    return fail;
}
// hand-out by name and kind into the new map's tree (delegates emptied, root removed), leftovers dropped after the build,
// everything dropped after a loading screen; returns a bit per failed check
int MapIconKeepTestLogic()
{
    int fail = 0, checks = 0;  // the number of the first failed check (from 1): more checks than bits
    auto check = [&](bool c) {
        ++checks;
        if (!c && !fail) fail = checks;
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
    // 3b: MapIconKeepInOpen: a clear while the map is open (not the close's call): off = the game's clear alone; on = its icons kept and
    // handed back to the list that follows, not counted as a close; never inside a list being built
    {
        icon(0, 11, 2);
        setupMap(self, 1);
        put(0, 0);
        t_knwant = 0;
        KeepLoop(self, &arr, 1);
        const bool sopen = g_keepInOpen.load();
        g_keepInOpen = false;
        t_clears = 0;
        RunClear(self);
        check(t_clears == 1 && g_numKept == 0 && !rooted(0));
        g_keepInOpen = true;
        RunClear(self);
        check(t_clears == 2 && g_numKept == 0);  // without the Slate part (mode 1): the game's clear
        const int m0 = g_keepMode.load();
        const bool sSlate = g_slateReady, sAdd = g_addReady;
        auto* const sWhy = g_testSlateWhy;
        g_keepMode.store(5);
        g_slateReady = g_addReady = true;
        g_testSlateWhy = &FakeWhy;
        t_knoSlate = objs[0];  // kept without its Slate (case 12 covers that part)
        const uint64_t c0 = g_ks.closes, o0 = g_ks.inOpen;
        g_listFlag = 1;
        check(!KeepInOpen(self) && t_clears == 2);
        g_listFlag = -1;
        RunClear(self);
        check(t_clears == 3 && g_numKept == 1 && rooted(0) && g_ks.closes == c0 && g_ks.inOpen == o0 + 1);
        setupMap(self, 0);
        t_kwant[0] = 11;
        t_knwant = 1;
        t_kcreates = 0;
        KeepLoop(self, &arr, 1);
        check(t_kgot[0] == objs[0] && t_kcreates == 0 && g_numKept == 0 && !rooted(0));
        // S2-1 A: clear (2 icons kept), the same frame's second clear finds the map empty, then the list: both taken back. Through
        // ClearHook's own path (ClearHookAt with another return address than the close's)
        auto listed = [&](uint8_t* m, int kind) {  // a map of this kind with icons 0 and 2 (names 11, 13)
            icon(0, 11, 2), icon(2, 13, 2);
            setupMap(m, 2);
            put(0, 0), put(1, 2);
            t_knwant = 0;
            KeepLoop(m, &arr, static_cast<uint8_t>(kind));
        };
        auto list2 = [&](uint8_t* m, int kind, uint32_t a, uint32_t b) {
            t_kwant[0] = a, t_kwant[1] = b;
            t_knwant = 2;
            t_kcreates = 0;
            KeepLoop(m, &arr, static_cast<uint8_t>(kind));
        };
        const int smode2 = g_mode.load();
        const uint8_t* const other = retMark + 1;
        const int sws = g_numWs;
        g_mode = 1;  // without its bit 4: no clear is held (that part has its own tests)
        g_testSlateWhy = [](void*) { return static_cast<int>(kSlateHover); };  // no held Slate here (case 12 covers it)
        g_ks = KeepStats{};
        listed(self, 1);
        t_clears = 0;
        ClearHookAt(self, other);
        check(t_clears == 1 && g_numKept == 2 && g_ks.inOpen == 1);
        setupMap(self, 0);
        ClearHookAt(self, other);
        RunClear(self);
        check(t_clears == 3 && g_numKept == 2 && rooted(0) && rooted(2) && g_ks.inOpen == 1 && g_ks.inOpenEmpty == 2);
        list2(self, 1, 11, 13);
        check(t_kgot[0] == objs[0] && t_kgot[1] == objs[2] && t_kcreates == 0 && g_numKept == 0 && g_ks.inOpenHanded == 2 && g_ks.inOpenGone == 0);
        // a different second list: 13 is not asked for, 14 is new; the key off between the clear and the list changes nothing
        listed(self, 1);
        RunClear(self);
        g_keepInOpen = false;
        setupMap(self, 0);
        list2(self, 1, 14, 11);
        check(t_kgot[0] == t_kfresh[0] && t_kgot[1] == objs[0] && t_kcreates == 1 && g_numKept == 0 && !rooted(2) && g_ks.inOpenLeft == 1 &&
              g_ks.inOpenGone == 0);
        g_keepInOpen = true;
        // the map closes between the clear and its list: the icons stay for the next open, which takes them
        listed(self, 1);
        RunClear(self);
        setupMap(self, 0);
        check(KeepAtClose(self, retMark) && g_numKept == 2 && rooted(0) && g_ks.inOpenCarried == 2 && FlagOf(self) == -1);
        setupMap(self2, 0);
        list2(self2, 1, 11, 13);
        check(t_kgot[0] == objs[0] && t_kgot[1] == objs[2] && g_numKept == 0 && g_ks.inOpenGone == 0);
        // S2-1 B: a closed map's address used again by a new map: its first clear (empty or not) has no kind, the last close's set stays
        listed(self, 0);
        check(KeepAtClose(self, retMark) && g_numKept == 2 && FlagOf(self) == -1);
        setupMap(self, 0);
        RunClear(self);
        check(g_numKept == 2 && rooted(0) && rooted(2) && !KeepAtClose(self, retMark) && g_numKept == 2);
        list2(self, 0, 11, 13);
        check(t_kgot[0] == objs[0] && t_kgot[1] == objs[2] && t_kcreates == 0 && g_numKept == 0);
        // both kinds kept side by side: the local map's double clear leaves the world map's set alone
        listed(self, 0);
        KeepAtClose(self, retMark);
        icon(1, 12, 2);
        setupMap(self2, 1);
        put(0, 1);
        t_knwant = 0;
        KeepLoop(self2, &arr, 1);
        RunClear(self2);
        setupMap(self2, 0);
        RunClear(self2);
        check(g_numKept == 3);
        t_kwant[0] = 12;
        t_knwant = 1;
        KeepLoop(self2, &arr, 1);
        check(t_kgot[0] == objs[1] && g_numKept == 2 && rooted(0) && rooted(2));
        while (g_numKept) DropAt(g_numKept - 1);
        // a list built in parts (MapHiddenListLater) had taken one of the two kept icons when the map closed: the other one stays too, and
        // the next open takes both
        listed(self, 0);
        KeepAtClose(self, retMark);
        setupMap(self2, 0);
        t_kwant[0] = 11;
        t_knwant = 1;
        t_kcreates = 0;
        g_listMore = true;
        KeepLoop(self2, &arr, 0);
        g_listMore = false;
        const bool one = t_kgot[0] == objs[0] && t_kcreates == 0 && g_numKept == 1 && rooted(2);
        setupMap(self2, 1);
        put(0, 0);
        g_later = Later{};
        g_later.on = true;
        g_later.p.self = self2;
        g_later.done = 1;
        const LaterStats sls = g_ls;
        ClearHookAt(self2, retMark);
        g_ls = sls;
        check(one && !g_later.on && !g_clearPartial && g_numKept == 2 && rooted(0) && rooted(2));
        setupMap(self, 0);
        list2(self, 0, 11, 13);
        check(t_kgot[0] == objs[0] && t_kgot[1] == objs[2] && t_kcreates == 0 && g_numKept == 0);
        // forgetting one widget keeps the others' kinds, with no older entry of the same widget left behind
        memset(g_selfFlag, 0, sizeof g_selfFlag);
        NoteFlag(self, 1), NoteFlag(self2, 0), NoteFlag(cls, 1);
        ForgetFlag(self);
        NoteFlag(cls, 0);
        ForgetFlag(self2);
        check(FlagOf(self) == -1 && FlagOf(self2) == -1 && FlagOf(cls) == 0 && !g_selfFlag[1].self);
        memset(g_selfFlag, 0, sizeof g_selfFlag);
        g_mode = smode2;
        g_numWs = sws;
        g_keepMode.store(m0);
        g_slateReady = sSlate, g_addReady = sAdd;
        g_testSlateWhy = sWhy;
        t_knoSlate = nullptr;
        g_keepInOpen = sopen;
    }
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
    t_knwant = 0;
    KeepLoop(self, &arr, 1);
    KeepLoop(self2, &arr, 1);
    KeepAtClose(self, retMark);
    setupMap(self2, 1);
    put(0, 1);
    check(KeepAtClose(self2, retMark) && g_numKept == 1 && g_kept[0].obj == objs[1] && !rooted(0) && rooted(1));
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
    // 14 (#84, MikalaiKryvusha): on -> off -> (a setting changes) -> on. Switched off at a frame end the class templates go and
    // icons made while off note none; switched on again, nothing is reused until the first icon the game makes of the class
    // notes its template anew
    {
        g_keepWant.store(-1);
        g_keepMode.store(21);
        CreateIconHook(self, cls, 99);
        const bool notedOn = FreshOf(cls) != nullptr;
        g_keepWant.store(0);
        KeepFrameEnd();
        const bool goneAtOff = FreshOf(cls) == nullptr && g_keepMode.load() == 0;
        CreateIconHook(self, cls, 99);
        const bool noneWhileOff = FreshOf(cls) == nullptr;
        g_keepWant.store(21);
        KeepFrameEnd();
        const bool noneAtOn = FreshOf(cls) == nullptr && g_keepMode.load() == 21;
        CreateIconHook(self, cls, 99);
        check(notedOn && goneAtOff && noneWhileOff && noneAtOn && FreshOf(cls) != nullptr);
        g_keepMode.store(0);
        g_keepWant.store(-1);
    }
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

// ---- mapcold (S-051): MapPlayerTurnReuse, MapHiddenListLater, MapIconAhead on fakes ----
namespace {
uint8_t t_cobj[40][0x100];       // the fakes' objects: 0 local player, 1 icon class, 2.. made ahead
KItem t_citems[64];
FakeCtrl t_cctrl[40];
int t_cmade = 0, t_cstock = 0, t_ctakes = 0, t_cgone = 0;
bool t_ctaken = false, t_cwrongName = false, t_cmakeFails = false, t_cstockOdd = false;
uint32_t t_cfade = 0;
void *t_cpc = nullptr, *t_cworld = nullptr;
int t_chidden = 1;
const void* t_cself = nullptr;
uint8_t t_cstockObj[0x100];
wchar_t t_ctext[160];
std::vector<uint32_t> t_cstockNames;
uint32_t ColdFade(bool* hooked)
{
    if (hooked) *hooked = true;
    return t_cfade;
}
void ColdDestroy(uint8_t*) { ++t_cgone; }
void ColdDelete(uint8_t*, uint32_t) {}
void* t_cvt[2] = {reinterpret_cast<void*>(&ColdDestroy), reinterpret_cast<void*>(&ColdDelete)};
void* ColdMake(void* outer, void* cls, uint64_t name, void* world, void* lp)
{
    if (t_cmakeFails || name || world != t_cworld || lp != t_cobj[0] || 2 + t_cmade >= 40) return nullptr;
    const int i = 2 + t_cmade++;
    uint8_t* const o = t_cobj[i];
    memset(o, 0, 0x100);
    memcpy(o + kObjIndexOff, &i, 4);
    memcpy(o + kObjClass, &cls, 8);
    memcpy(o + kObjOuter, &outer, 8);
    const NameId n{0x9000u + static_cast<uint32_t>(i), 0};
    memcpy(o + kObjName, &n, 8);
    t_citems[i] = KItem{};
    t_citems[i].object = o;
    t_citems[i].serial = 500 + i;
    return o;
}
void* ColdTake(void* w, Pin* out)
{
    ++t_ctakes;
    const int i = static_cast<int>((static_cast<uint8_t*>(w) - t_cobj[0]) / 0x100);
    t_cctrl[i] = FakeCtrl{t_cvt, 1, 1};  // the returned reference; the widget itself holds only a weak one
    void *so = &t_cctrl[i], *c = &t_cctrl[i];
    memcpy(static_cast<uint8_t*>(w) + 0xA0, &so, 8);
    memcpy(static_cast<uint8_t*>(w) + 0xA8, &c, 8);
    *out = Pin{static_cast<uint8_t*>(so), static_cast<uint8_t*>(c)};
    return out;
}
bool ColdRename(void* obj, const wchar_t* name, void* outer, uint32_t flags)
{
    if (flags & 2) return !t_ctaken;
    if (outer) memcpy(static_cast<uint8_t*>(obj) + kObjOuter, &outer, 8);
    if (name) {
        unsigned a = 0, b = 0;
        swscanf_s(name, L"%u_%u", &a, &b);
        const NameId n{a, t_cwrongName ? b + 1 : b};
        memcpy(static_cast<uint8_t*>(obj) + kObjName, &n, 8);
    }
    return true;
}
void* ColdStock(void*, void* cls, uint64_t name)
{
    ++t_cstock;
    memset(t_cstockObj, 0, sizeof t_cstockObj);
    memcpy(t_cstockObj + kObjClass, &cls, 8);
    memcpy(t_cstockObj + kObjName, &name, 8);
    if (t_cstockOdd) g_ah.tpl.sizes[kNumSlotFields] = 4;  // as if a new icon's first field read another size than the spares'
    return t_cstockObj;
}
int t_csetProps = 0;
float t_crot = 0;
void ColdSetProps(void*, const uint8_t* e)
{
    ++t_csetProps;
    memcpy(&t_crot, e + 0x3C, 4);
}
}  // namespace
int MapColdTestLogic()
{
    int fail = 0, checks = 0;  // the number of the first failed check (from 1): more checks than bits
    auto check = [&](bool c) {
        ++checks;
        if (!c && !fail) fail = checks;
    };
    // ---- MapIconAhead ----
    const CreateFn scr = g_origCreate;
    const LoopFn srl = g_realLoop, sol = g_origLoop;
    const RenameFn srn = g_rename;
    const SizeFn sos = g_origSize;
    const ClearFn soc = g_origClear;
    const FreeFn sfr = g_free;
    const CopyFn sco = g_copyEntry;
    const RehashFn srh = g_rehash;
    const PeFn spe = g_origPe;
    const AddFn sad = g_origAdd;
    uint8_t* const sarr = g_objArray;
    auto* const sfade = g_fadeCalls;
    const int skm = g_keepMode.load(), sm = g_mode.load(), sgc = g_gcWidgetOff, sIdEnd = g_mapIdEnd, snp = g_numPe, snf = g_numFresh;
    const bool sslate = g_slateReady, sadd = g_addReady, si = g_installed, sh = g_testHolderOk;
    auto* const swhy = g_testSlateWhy;
    auto* const srep = g_testReplay;
    const int sto = g_testTreeOff, sco2 = g_canvasOff;
    const Stats sst = g_st;
    const ReuseStats srs = g_rs;
    const KeepStats sks = g_ks;
    const AheadStats sas = g_as;
    const LaterStats sls = g_ls;
    const MapIconWork sw = g_work;
    const uint64_t sfrm = g_frame, sturns = g_turns;
    const double slater = g_laterScale;
    static KItem* chunks[1];
    alignas(16) static uint8_t array[0x40], self[0xC00], other[0xC00], tree[0x40], canvas[0x200], holder[0x40];
    memset(array, 0, sizeof array);
    memset(self, 0, sizeof self);
    memset(other, 0, sizeof other);
    memset(canvas, 0, sizeof canvas);
    memset(holder, 0, sizeof holder);
    memset(t_citems, 0, sizeof t_citems);
    chunks[0] = t_citems;
    KItem** cp = chunks;
    memcpy(array + 0x10, &cp, 8);
    const int32_t numItems = 64;
    memcpy(array + 0x24, &numItems, 4);
    auto reg = [&](uint8_t* o, int32_t i) {
        memcpy(o + kObjIndexOff, &i, 4);
        t_citems[i].object = o;
        t_citems[i].serial = 900 + i;
        t_citems[i].flags = 0;
    };
    memset(t_cobj, 0, sizeof t_cobj);
    t_cmade = t_cstock = t_ctakes = t_cgone = 0;
    reg(t_cobj[0], 0), reg(t_cobj[1], 1), reg(self, 60), reg(other, 61);
    auto ptr = [](uint8_t* at, const void* p) { memcpy(at, &p, 8); };
    ptr(self + 0x4E8, t_cobj[1]), ptr(self + kObjOuter, holder), ptr(self + 0x48, tree), ptr(self + 0x4D0, canvas);
    static FakeCtrl canvasCtrl;
    canvasCtrl = FakeCtrl{t_cvt, 1, 1};
    g_gcWidgetOff = 0xA0;
    g_canvasOff = 0x4D0;
    ptr(canvas + 0x90, &canvasCtrl), ptr(canvas + 0x98, &canvasCtrl);
    g_objArray = array;
    g_testGt = true;
    g_fadeCalls = &ColdFade;
    g_createInternal = &ColdMake;
    g_takeWidget = &ColdTake;
    g_origCreate = &ColdStock;
    g_rename = &ColdRename;
    g_realLoop = [](uint8_t* s, TArr*, uint8_t) {
        for (int i = 0; i < t_knwant; ++i) {
            t_kgot[i] = CreateIconHook(s, PtrField(s, 0x4E8), t_kwant[i]);
            AddIconHook(nullptr, t_kgot[i]);
        }
    };
    g_origAdd = [](void*, void*) -> void* { return nullptr; };
    g_testSlateWhy = [](void*) { return static_cast<int>(kSlateOk); };
    g_testReplay = [](void*) {};
    g_testTreeOff = 0x48;
    g_testHolderOk = true;
    g_slateReady = g_addReady = true;
    g_keepMode.store(21);
    g_numFresh = 0;
    g_aheadSliceUs = 1000000;
    g_aheadKey.store(1);
    static uint8_t pcA[8], pcB[8], worldA[8], worldB[8];
    t_cpc = pcA, t_cworld = worldA;
    g_testPc = [](void* lp) -> void* { return lp ? t_cpc : static_cast<void*>(t_cobj[0]); };
    g_testWorldOf = [](void*) -> void* { return t_cworld; };
    g_ah = Ahead{};
    g_as = AheadStats{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, ""};
    t_cfade = 5;
    g_testDestUp = 0;
    auto frames = [&](int load, int n) {
        g_testLoad = load;
        for (int i = 0; i < n; ++i) AheadFrameEnd(), KeepFrameEnd(), AheadFrameEndLate();
    };
    auto name = [](uint32_t a, uint32_t b) {
        const NameId n{a, b};
        uint64_t v;
        memcpy(&v, &n, 8);
        return v;
    };
    auto list = [&](int num, uint8_t flag, int asks) {
        TArr a{nullptr, num, num};
        t_knwant = asks;
        t_cstock = 0;
        KeepLoop(self, &a, flag);
    };
    auto rooted = [&](int i) { return (t_citems[i].flags & kRootBit) != 0; };
    // 1: a loading screen before any map open makes nothing; a list notes the counts, the class, the player, the holder
    frames(1, 40), frames(0, 1);
    check(g_ah.n == 0 && t_cmade == 0 && g_as.refused == 1);
    for (int i = 0; i < 4; ++i) t_kwant[i] = name(21 + i, i);
    list(7, 0, 1), list(2, 1, 1);
    check(g_ah.last[0] == 7 && g_ah.last[1] == 2 && g_ah.cls.obj == t_cobj[1] && g_ah.lp.obj == t_cobj[0] && g_ah.holder == holder && t_cstock == 1);
    // 2: behind the screen: nothing in the first 30 frames, nothing while the controller is in the old world, then the world list's 7
    frames(1, 45);
    const bool waited = g_ah.n == 0 && t_cmade == 0 && MapIconsAhead() == 7;  // CharPageAhead counts those still to be made
    t_cworld = worldB, t_cpc = pcB;
    frames(1, 1);
    check(waited && g_ah.n == 7 && MapIconsAhead() == 7 && t_cmade == 7 && t_ctakes == 7 && rooted(2) && rooted(8) && t_cctrl[2].shared == 1 && g_ah.done);
    // 3: the fade comes: they stay. A list of three: the first is the game's own, the next two are spares under the asked names
    ++t_cfade;
    frames(1, 1), frames(0, 2);
    const bool stay = g_ah.n == 7;
    // MapIconsReady (asked by MapOpenSplit after a loading screen): yes, then one reason at a time
    g_installed = true;
    g_mode.store(21), g_laterKey.store(1);
    int need = 0, have = 0;
    bool asked = !MapIconsReady(&need, &have) && need == 7 && have == 7;
    auto refuses = [&](const char* what) {
        const char* const r = MapIconsReady(&need, &have);
        return r && strstr(r, what);
    };
    auto with = [&](auto& var, auto val, const char* what) {  // what nullptr: still ready
        const auto was = var;
        var = val;
        const bool ok = what ? refuses(what) : !MapIconsReady(&need, &have);
        var = was;
        return ok;
    };
    g_mode.store(5), asked = asked && refuses("MapPopupSpread"), g_mode.store(21);
    g_keepMode.store(0), asked = asked && refuses("MapIconKeep"), g_keepMode.store(21);
    g_aheadKey.store(0), asked = asked && refuses("MapIconAhead"), g_aheadKey.store(1);
    g_laterKey.store(0), asked = asked && refuses("MapHiddenListLater") && with(g_ah.last[1], 0, nullptr), g_laterKey.store(1);
    asked = asked && with(g_ah.last[0], 0, "no map opened") && with(g_ah.last[0], 8, nullptr) && with(g_ah.last[0], 9, "too few") &&
            with(g_ah.stale, true, "no spare") && with(g_ah.inLoad, true, "no spare") && with(g_ah.sp[0].cls, static_cast<void*>(holder), "marker class") &&
            with(t_cpc, static_cast<void*>(pcA), "controller") && with(t_cworld, static_cast<void*>(worldA), "another world") &&
            with(t_cfade, t_cfade + 1, "loading screen") && with(g_ah.epoch, g_ah.epoch + 1, "setting") && !MapIconsReady(&need, &have);
    // mapsplitfirst: bit 2 (L1) the shown page's list, bit 4 (C2) up to four missing; here world 7, local 2, 7 spares
    {
        bool sfLoc = false;
        int sfN = 0;
        auto sfReady = [&](int sfShown, int sfKey, int sfWorld, int sfLocal, int sfUsed = 0) {
            const int sfK = g_aheadKey.load(), sfW = g_ah.last[0], sfL = g_ah.last[1];
            g_aheadKey.store(sfKey), g_ah.last[0] = sfWorld, g_ah.last[1] = sfLocal;
            int sfH = 0;
            const char* const sfR = MapIconsReadyFor(sfShown, sfUsed, &sfN, &sfH, &sfLoc);
            g_aheadKey.store(sfK), g_ah.last[0] = sfW, g_ah.last[1] = sfL;
            return sfR != nullptr;  // true = refused
        };
        const bool sfL1 = sfReady(1, 1, 12, 2) && sfN == 12 && !sfLoc &&    // bit 2 off: the world list's count, as before (too few)
                        !sfReady(1, 3, 12, 2) && sfN == 2 && sfLoc &&     // local page: the local list's
                        sfReady(0, 3, 12, 2) && sfN == 12 && !sfLoc &&    // world page: as before
                        sfReady(-1, 3, 12, 2) && sfN == 12 && !sfLoc &&   // page not known: as before
                        sfReady(1, 3, 12, 0) && sfN == 12 && !sfLoc &&    // no local list known yet: the world list's
                        sfReady(1, 3, 12, 9) && !sfReady(1, 3, 12, 9, 2) && // local page: the spares its list took in the open count (S3-1)
                        sfReady(0, 3, 12, 2, 5);                          // world page: they do not
        g_laterKey.store(0);
        const bool sfL1off = sfReady(1, 3, 7, 2) && sfN == 7 && !sfLoc;     // MapHiddenListLater off: as before (refused)
        g_laterKey.store(1);
        // review revL2 S2-1: + 4 changes the local page's test only while L2 can act (MapHiddenListLaterPasses: ids known, + 16)
        g_laterKey.store(5), g_idSetZoom = 143, g_idRequestPos = 138;
        const bool l2Ready = !sfReady(1, 3, 12, 0) && sfN == 0 && sfLoc && MapHiddenListLaterPasses() &&
                             MapOpenSplitTestIconUsLoad(0, 7, true) == 3200;  // no local list known: ready, need 0, 8 cold markers
        const bool l2Known = sfReady(1, 3, 12, 32) && sfN == 32 && sfLoc;     // a local list known: as before (too few)
        g_idSetZoom = g_idRequestPos = -1;                                    // another game version: the same answers as value 1
        const bool l2Off = !MapHiddenListLaterPasses() && sfReady(1, 3, 12, 0) && sfN == 12 && !sfLoc &&
                           MapOpenSplitTestIconUsLoad(0, 7, true) != 3200 && sfReady(1, 3, 12, 32) && sfN == 32 && sfLoc;
        g_laterKey.store(1);
        const bool l2As1 = sfReady(1, 3, 12, 0) && sfN == 12 && !sfLoc && sfReady(1, 3, 12, 32) && sfN == 32 && sfLoc;
        const bool sfL2 = l2Ready && l2Known && l2Off && l2As1;
        const bool sfC2 = sfReady(0, 1, 9, 2) && !sfReady(0, 5, 11, 2) && sfReady(0, 5, 12, 2) && !sfReady(0, 5, 9, 2);
        // the spares asked for: the world list's count, + the local list's with bit 2; none while no world list is known
        const int sfK0 = g_aheadKey.load(), sfW0 = g_ah.last[0];
        const int sfA1 = AheadWant();
        g_aheadKey.store(3);
        const int sfA3 = AheadWant();
        g_ah.last[0] = 0;
        const int sfA0 = AheadWant();
        g_ah.last[0] = sfW0, g_aheadKey.store(sfK0);
        asked = asked && sfL1 && sfL1off && sfL2 && sfC2 && sfA1 == 7 && sfA3 == 9 && sfA0 == 0;
    }
    g_laterKey.store(0);
    check(asked);
    g_ah.sp[5].serial = 0;  // noted before its first weak pointer: still the same object, its root goes at the hand-out
    list(7, 0, 3);
    uint8_t* const g1 = static_cast<uint8_t*>(t_kgot[1]);
    check(stay && t_cstock == 1 && t_kgot[0] == t_cstockObj && g_ah.n == 5 && g1 == t_cobj[8] && t_kgot[2] == t_cobj[7] && NameOf(g1).index == 22 &&
          NameOf(g1).number == 1 && PtrField(g1, kObjOuter) == tree && !rooted(8) && !rooted(7) && rooted(6) && g_as.handed == 2 && g_numPendBuild == 0);
    // 4: a name taken in the tree: the game makes it, the spare stays; a rename that gives another name: backed out
    t_ctaken = true;
    list(7, 0, 2);
    const bool takenOk = g_ah.n == 5 && t_cstock == 2 && g_as.nameTaken == 1;
    t_ctaken = false;
    t_cwrongName = true;
    list(7, 0, 2);
    check(takenOk && g_ah.n == 4 && t_cstock == 2 && g_as.nameDiff == 1 && PtrField(t_cobj[6], kObjOuter) == holder && !rooted(6));
    t_cwrongName = false;
    // 5: the game's own new icon is not as the spares were made: all stock, the spares go at the frame ends
    t_cstockOdd = true;
    list(7, 0, 3);
    t_cstockOdd = false;
    const bool refused = t_cstock == 3 && g_ah.stale && g_ah.n == 4;
    frames(0, 1);
    check(refused && g_ah.n == 0 && !rooted(2) && g_as.differs == 1);
    // 6: another controller than the one they were made for
    frames(1, 31);
    t_cworld = worldA, t_cpc = pcA;
    frames(1, 2);
    ++t_cfade;
    frames(0, 1);
    const int had = g_ah.n;
    t_cpc = pcB;
    list(7, 0, 3);
    check(had == 7 && t_cstock == 3 && g_ah.stale);
    frames(0, 1);
    // 7: made, then the next loading screen begins: all go in its first frame; the fade before the controller arrives: made in the fade
    frames(1, 31);
    t_cworld = worldB;
    t_cmade = 0;
    frames(1, 1);
    const int had2 = g_ah.n;
    ++t_cfade;
    frames(0, 1), frames(1, 1);
    const bool gone = g_ah.n == 0;
    frames(1, 31);  // (the world is still B: the old one of this screen)
    ++t_cfade;
    t_cworld = worldA;
    frames(1, 2), frames(0, 1);
    const bool inFade = had2 == 7 && gone && g_ah.n == 7;
    // a travel inside one world: nothing until its area is in; the freeze ends before the fade: that fade is its own, the next is not
    frames(1, 1), frames(1, 40);
    const bool same0 = g_ah.n == 0;
    g_testDestUp = 1;
    frames(1, 1);
    g_testDestUp = 0;
    frames(0, 3);
    const bool same1 = g_ah.n == 7 && !AheadCurrent();
    ++t_cfade;
    const bool same2 = !AheadCurrent();
    frames(0, 2);
    const bool same3 = g_ah.n == 7 && !AheadCurrent();
    ++t_cfade;
    const bool same4 = AheadCurrent() != nullptr;
    frames(0, 1);
    check(inFade && same0 && same1 && same2 && same3 && same4 && g_ah.n == 0);
    // 8: the constructor gives nothing: none kept, no second try at this screen; the key off lets them go
    t_cmade = 0;
    t_cmakeFails = true;
    frames(1, 31);
    t_cworld = worldB;
    frames(1, 3);
    t_cmakeFails = false;
    frames(1, 2);
    const bool none = g_ah.n == 0 && g_ah.done;
    ++t_cfade;
    frames(0, 1);
    frames(1, 31);
    t_cworld = worldA;
    frames(1, 1);
    ++t_cfade;
    frames(0, 1);
    const int had3 = g_ah.n;
    g_aheadKey.store(0);
    frames(0, 1);
    check(none && had3 == 7 && g_ah.n == 0);
    frames(0, 4);
    // ---- before the session's first map opening (mapfirst): the count and the spare page stand in for the last list
    {
        g_aheadKey.store(1);
        static uint8_t page[0x200];
        static void* pageWorld;
        static bool pageThere;
        static int counted, countAsked;
        auto session = [&] {  // a new session: nothing learnt, the title's world
            while (g_ah.n) AheadDropOne();
            g_ah = Ahead{};
            g_as = AheadStats{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, ""};
            memset(t_cobj[2], 0, sizeof t_cobj - 2 * sizeof t_cobj[0]);
            t_cmade = 0, countAsked = 0, counted = 6, pageThere = true, g_testStock = true;
            t_cworld = worldA, t_cpc = pcA, pageWorld = worldB;
        };
        ptr(page + 0x100, self);
        g_testFirstPage = [](void** lp, void** w) -> void* { return *lp = t_cobj[0], *w = pageWorld, pageThere ? page : nullptr; };
        g_testCount = [] { return ++countAsked, counted; };
        auto load = [&] {  // one loading screen into world B
            frames(1, 31);
            t_cworld = worldB, t_cpc = pcB;
            frames(1, 12);
            ++t_cfade;
            frames(0, 1);
        };
        // 9: six markers counted, twice the same: six spares; the first opening's list takes them (its first marker is the game's own)
        session();
        frames(1, 31);
        const bool noWorld = g_ah.n == 0 && countAsked == 0;  // the controller is still in the title's world
        t_cworld = worldB, t_cpc = pcB;
        frames(1, 3);
        const bool once = g_ah.n == 0 && countAsked == 1;
        frames(1, 3);
        const bool six = g_ah.n == 6 && g_ah.first && countAsked == 2 && g_ah.holder == holder;
        ++t_cfade;
        frames(0, 2);
        g_laterKey.store(1);
        const bool ready = !MapIconsReady(&need, &have) && need == 6 && have == 6;
        g_laterKey.store(0);
        const bool later = refuses("MapHiddenListLater");
        list(6, 0, 4);
        check(noWorld && once && six && ready && later && t_cstock == 1 && g_as.handed == 3 && !g_ah.first && g_ah.last[0] == 6);
        // 10: the list differs from the count: more markers than spares (the rest are the game's), fewer (the rest stay for the next list)
        session();
        counted = 2;
        load();
        list(4, 0, 4);
        const bool more = t_cstock == 2 && g_as.handed == 2 && g_ah.n == 0;
        session();
        load();
        list(3, 0, 3);
        check(more && t_cstock == 1 && g_as.handed == 2 && g_ah.n == 4 && g_ah.last[0] == 3);
        // 11: a UI mod's map or marker class; no page; nothing known on the map; a count that never settles: nothing is made
        session();
        g_testStock = false;
        load();
        const bool mod = t_cmade == 0 && strstr(g_as.why, "UI mod") && !g_ah.first;
        session();
        pageThere = false;
        load();
        const bool noPage = t_cmade == 0 && strstr(g_as.why, "no map page") && g_as.refused == 1;
        session();
        counted = 0;
        load();
        const bool noPlace = t_cmade == 0 && strstr(g_as.why, "no place");
        session();
        g_testCount = [] { return ++countAsked; };
        load();
        const bool restless = t_cmade == 0 && strstr(g_as.why, "not settled");
        g_testCount = [] { return ++countAsked, counted; };
        list(4, 0, 2);
        check(mod && noPage && noPlace && restless && t_cstock == 2);
        // 12: the load is broken off (back to the title without another world): nothing; the next one makes them
        session();
        pageThere = false;  // MapPageAhead made no page: the controller never left the old world
        frames(1, 40), frames(0, 2);
        const bool aborted = g_ah.n == 0 && t_cmade == 0;
        pageThere = true;
        load();
        const bool again = g_ah.n == 6;
        // 13: a second load before the first opening: the old spares go, counted anew for the new game
        counted = 9, pageWorld = worldA;
        frames(1, 1);
        const bool went = g_ah.n == 0 && !g_ah.last[0] && !g_ah.first;
        frames(1, 31);
        t_cworld = worldA, t_cpc = pcA;
        frames(1, 12);
        ++t_cfade;
        frames(0, 1);
        check(aborted && again && went && g_ah.n == 9 && g_ah.first && g_ah.world == worldA);
        // 14: no map opened for half an hour: let go, and not used
        g_testAgeUs = kFirstKeepUs + 1000000;
        frames(0, 1);
        const bool old = g_ah.n == 0 && strstr(g_as.why, "half an hour");
        g_testAgeUs = 0;
        list(9, 0, 2);
        check(old && t_cstock == 2);
        // 15: the count is stable but too small at first (the save's places come later): the missing markers are made; a last look when
        // the fade begins; fewer places: none thrown away
        session();
        counted = 3;
        frames(1, 31);
        t_cworld = worldB, t_cpc = pcB;
        frames(1, 12);
        const bool few = g_ah.n == 3 && g_ah.done;
        counted = 9;
        frames(1, 5);
        const bool notYet = g_ah.n == 3;  // read once: not settled
        frames(1, 6);
        const bool more9 = g_ah.n == 9 && g_ah.last[0] == 9 && g_ah.changes == 1 && g_ah.done;
        counted = 12;
        ++t_cfade;
        frames(1, 1);
        const bool atFade = g_ah.n == 12 && g_ah.last[0] == 12;
        const int asks = countAsked;
        counted = 14;
        frames(1, 8), frames(0, 1);
        check(few && notYet && more9 && atFade && countAsked == asks && g_ah.n == 12);
        session();
        load();
        counted = 4, pageWorld = worldA;  // the next game knows fewer places, and loses one behind its screen
        frames(1, 31);
        t_cworld = worldA, t_cpc = pcA;
        frames(1, 12);
        counted = 3;
        frames(1, 12);
        check(g_ah.n == 4 && g_ah.last[0] == 3 && g_ah.changes == 1);
        // 16: a marker that cannot be made ends it for this screen, also when the count grows afterwards
        session();
        t_cmakeFails = true;
        frames(1, 31);
        t_cworld = worldB, t_cpc = pcB;
        frames(1, 12);
        t_cmakeFails = false;
        counted = 9;
        frames(1, 12);
        check(g_ah.n == 0 && t_cmade == 0 && g_ah.done);
        // 17: the count cannot be read at first: asked again at the usual distance, not every frame; readable again = made
        session();
        counted = -1;
        frames(1, 31);
        t_cworld = worldB, t_cpc = pcB;
        frames(1, 12);
        const bool spaced = g_ah.n == 0 && !g_ah.first && countAsked == 3 && g_ah.reads == 3;  // frames 1, 6, 11
        counted = 6;
        frames(1, 12);
        check(spaced && g_ah.n == 6 && g_ah.first && countAsked >= 5);
        // 18 (mapsplitfirst C2, bit 4): the screen ends before a spare is made: they are made after it only once kFinishCalm frames in a
        // row had room (none in a frame without room), at once while the screen is still up (its fade to come), never once a map list has
        // been built since the screen's end (for good); without bit 4 none. The step's time is not tested (wall time: g_finishUs 1 s here).
        {
            const uint64_t sfSlice0 = g_aheadSliceUs;
            g_finishUs = 1000000;
            auto sfShort = [&](int sfKey, bool fadeFirst) {
                session();
                g_aheadKey.store(sfKey);
                g_aheadSliceUs = 0;  // no time in the screen's slices
                frames(1, 31);
                t_cworld = worldB, t_cpc = pcB;
                frames(1, 12);
                if (fadeFirst) ++t_cfade;  // else the freeze ends with the screen's fade still to come
                g_testFinishBusyMs = 21;   // 21 + 2 > 22: no room
                frames(0, 1);
                return g_ah.n;
            };
            const bool sfNoneAt = sfShort(5, true) == 0 && g_ah.slices > 0 && !g_ah.done && g_ah.last[0] == 6;
            frames(0, 2);
            const bool sfNoRoom = g_ah.n == 0;
            g_testFinishBusyMs = 5;
            frames(0, kFinishCalm - 1);
            const bool sfCalm = g_ah.n == 0;  // one calm frame short
            frames(0, 1);
            const bool sfFinished = g_ah.n == 6 && g_ah.done && g_ah.made == 6;
            frames(0, 2);
            const bool sfOnce = g_ah.n == 6;
            sfShort(5, true);
            g_testFinishBusyMs = 5;
            ++g_listsBuilt;  // a map list since the screen's end: the game made the rest
            frames(0, kFinishCalm + 1);
            const bool sfUsed = g_ah.n == 0 && g_ah.done;
            const bool sfUp = sfShort(5, false) == 6;  // the screen still up: no room test
            const bool sfOff = sfShort(1, true) == 0;
            g_testFinishBusyMs = 5;
            frames(0, kFinishCalm + 2);
            const bool sfOffNone = g_ah.n == 0;
            g_testFinishBusyMs = -1, g_aheadSliceUs = sfSlice0, g_finishUs = kFinishUs;
            g_aheadKey.store(1);
            check(sfNoneAt && sfNoRoom && sfCalm && sfFinished && sfOnce && sfUsed && sfUp && sfOff && sfOffNone);
            // 19 (mapicondrop): a look at the settings lets nothing go; a changed setting lets all go, and they are made again after the last
            // change (not while changes still come, not without bit 4, not after a map list, not when only openings of the page are counted)
            g_finishUs = 1000000;
            g_testSettings = 40, g_testSettingsReal = true, g_againUs = 0;
            auto stHeld = [&](int stKey) {  // six spares after the screen, room in every frame
                session();
                g_aheadKey.store(stKey);
                frames(1, 31);
                t_cworld = worldB, t_cpc = pcB;
                frames(1, 12);
                ++t_cfade;
                g_testFinishBusyMs = 5;
                frames(0, 2);
                return g_ah.n == 6 && !g_ah.stale;
            };
            const bool stLook = stHeld(5) && (frames(0, 20), g_ah.n == 6 && !g_ah.stale && !AheadCurrent());
            ++g_testSettings;
            const char* const stWhy = AheadCurrent();
            frames(0, 1);  // six are fewer than kDropPerFrame: gone in one frame end, and the wait is over at once here
            const bool stGone = stWhy && strstr(stWhy, "setting") && g_ah.n == 0;
            frames(0, kFinishCalm + 2);
            const bool stAgain = g_ah.n == 6 && !g_ah.stale && !AheadCurrent() && g_ah.epoch == 41;
            g_againUs = 3600000000ull;  // the wait is not over: none yet
            ++g_testSettings;
            frames(0, 1);
            ++g_testSettings;  // changes still come
            frames(0, kFinishCalm + 4);
            const bool stWait = g_ah.n == 0 && g_ah.stale && g_ah.againEpoch == 43;
            g_againUs = 0;
            frames(0, kFinishCalm + 2);
            const bool stThen = g_ah.n == 6 && g_ah.epoch == 43;
            ++g_testSettings;
            frames(0, 1);  // gone, and the wait is over
            const bool stNoneYet = g_ah.n == 0 && !g_ah.stale;
            ++g_testSettings;  // changed again before the first new one was made
            frames(0, kFinishCalm + 4);
            const bool stTwice = stNoneYet && g_ah.n == 6 && g_ah.epoch == 45;
            auto stNone = [&](int stKey, bool stReal, bool stList) {
                g_testSettingsReal = stReal;
                const bool held = stHeld(stKey);
                ++g_testSettings;
                if (stList) ++g_listsBuilt;
                frames(0, kFinishCalm + 6);
                g_testSettingsReal = true;
                return held && g_ah.n == 0 && g_ah.stale;
            };
            const bool stNo4 = stNone(1, true, false), stOldRule = stNone(5, false, false), stUsed = stNone(5, true, true);
            check(stLook && stGone && stAgain && stWait && stThen && stTwice && stNo4 && stOldRule && stUsed);
            // 20: a marker that could not be made behind the screen is not tried again after a changed setting; the next screen tries anew
            {
                session();
                g_aheadKey.store(5);
                t_cmakeFails = true;
                frames(1, 31);
                t_cworld = worldB, t_cpc = pcB;
                frames(1, 12);
                ++t_cfade;
                t_cmakeFails = false;
                frames(0, 2);
                const bool no = g_ah.refused && g_ah.n == 0 && t_cmade == 0;
                ++g_testSettings;
                frames(0, kFinishCalm + 6);
                const bool still = g_ah.n == 0 && t_cmade == 0 && !g_ah.againUs;
                frames(1, 1);
                check(no && still && !g_ah.refused);
            }
            // 21: the map closed before all its markers were there (MapShownListParts): as many spares as the next opening lacks, in calm
            // frames; none once a list was built; after a changed setting too; the next loading screen forgets it
            {
                int kept0 = 0;
                for (int i = 0; i < g_numKept; ++i) kept0 += g_kept[i].flag == 0;
                auto tuUsed = [&] {  // six spares, then an opening that took them
                    const bool held = stHeld(5);
                    while (g_ah.n) AheadDropOne();
                    ++g_listsBuilt;
                    frames(0, kFinishCalm + 3);
                    return held && g_ah.n == 0 && g_ah.done;
                };
                const bool tuEnd = tuUsed();
                AheadTopUpNote(4 + kept0);
                frames(0, 1);
                const bool tuNotYet = g_ah.n == 0 && g_ah.topUp == 4 && MapIconsAhead() == 4;
                frames(0, kFinishCalm + 3);
                const bool tuMade = g_ah.n == 4 && !g_ah.topTotal && !g_ah.topUp && g_ah.done && !AheadCurrent();
                frames(0, kFinishCalm + 3);
                const bool tuOnce = g_ah.n == 4;
                const bool tuEnd2 = tuUsed();
                AheadTopUpNote(4 + kept0);
                ++g_listsBuilt;  // opened again before they were made
                frames(0, kFinishCalm + 6);
                const bool tuOpened = g_ah.n == 0 && !g_ah.topTotal;
                const bool tuEnd3 = tuUsed();
                AheadTopUpNote(4 + kept0);
                frames(0, 1);
                ++g_testSettings;  // changed before the first was made
                frames(0, kFinishCalm + 6);
                const bool tuSetting = g_ah.n == 4 && !g_ah.stale && g_ah.epoch == static_cast<uint32_t>(g_testSettings);
                AheadTopUpNote(9 + kept0);
                frames(1, 1);
                check(tuEnd && tuNotYet && tuMade && tuOnce && tuEnd2 && tuOpened && tuEnd3 && tuSetting && !g_ah.topTotal && !g_ah.topUp);
            }
            g_testSettings = -1, g_againUs = kAgainUs;
            g_testFinishBusyMs = -1, g_finishUs = kFinishUs;
            g_aheadKey.store(1);
        }
        g_testFirstPage = nullptr, g_testCount = nullptr, g_testStock = true;
        g_aheadKey.store(0);
        frames(0, 4);
    }
    g_testLoad = g_testDestUp = -1;
    g_createInternal = nullptr;
    g_takeWidget = nullptr;
    g_testPc = nullptr;
    g_testWorldOf = nullptr;
    g_aheadSliceUs = 8000;
    g_ah = Ahead{};
    g_as = sas;
    g_origCreate = scr, g_realLoop = srl, g_rename = srn, g_origAdd = sad, g_fadeCalls = sfade;
    g_keepMode.store(skm), g_gcWidgetOff = sgc, g_numFresh = snf, g_canvasOff = sco2;
    g_slateReady = sslate, g_addReady = sadd, g_testHolderOk = sh, g_testSlateWhy = swhy, g_testReplay = srep, g_testTreeOff = sto;
    g_ks = sks;
    memset(g_selfFlag, 0, sizeof g_selfFlag);

    // ---- MapHiddenListLater ----
    g_origClear = &FakeClear, g_origLoop = &FakeLoop, g_origSize = &FakeSize, g_free = &FakeFree, g_copyEntry = &FakeCopy;
    g_rehash = &FakeRehash;
    g_origPe = [](void*, void*, void*) {};
    g_testAnyCaller = true, g_installed = true;
    g_mapIdEnd = 165;
    t_cself = self;
    g_testHidden = [](const void* w) { return w == t_cself ? t_chidden : 0; };  // the other map's page is on screen
    alignas(16) static uint8_t e1[3 * 0x50];
    memset(e1, 0, sizeof e1);
    for (int i = 0; i < 3; ++i) ptr(e1 + i * 0x50 + 0x40, holder), e1[i * 0x50 + 0x30] = static_cast<uint8_t>(i + 1);
    TArr p1{e1, 3, 3}, p2{e1, 2, 2};
    g_later = Later{};
    auto fresh = [&](int mode, int key) {
        while (g_numPend) {
            Pending p = TakePend(0);
            DestroyList(p.list);
        }
        memset(self + 0x590, 0, 0x40), memset(other + 0x590, 0, 0x40);
        t_citems[60].flags = 0;
        LaterDrop(&g_ls.dropped);
        g_numWs = g_numPe = 0;
        g_carry = Carry{};
        g_mode.store(mode), g_laterKey.store(key);
        g_frame = 100;
        g_laterScale = 1, g_testBusyMs = 5, g_testReady = 3;
        g_ls = LaterStats{};
        t_chidden = 1;
        t_loops = t_clears = t_frees = t_loopN = 0;
    };
    // the open's first frame: the hidden map's list, then the other map's native and its own list
    auto open = [&] {
        MapPopupSpreadPairing(true);
        ClearHook(self), LoopHook(self, &p1, 1);
        PreCall(other, 122, nullptr);
        ClearHook(other), LoopHook(other, &p2, 0);
        MapPopupSpreadPairing(false);
        MapPopupSpreadPostTick();
    };
    // 9: without the key the other map's native builds the hidden list (the finding); with it only the shown map's list is built
    fresh(21, 0);
    open();
    const int offLoops = t_loops;
    fresh(21, 1);
    open();
    check(offLoops == 2 && t_loops == 1 && t_loopN == 2 && g_later.on && g_ls.held == 1);
    // 10: not in the next two frames; the third is calm: built once, with its own list. Busy frames: never forced, however long;
    // the cost counts per entry (three new icons 1.2 ms, ready ones 0.3); a frame end with a spare page made, and the lab's 2: not
    MapPopupSpreadFrameEnd(101), MapPopupSpreadFrameEnd(102);
    const bool two = t_loops == 1;
    MapPopupSpreadFrameEnd(103);
    const bool calm = t_loops == 2 && t_loopN == 3 && !g_later.on && g_ls.calm == 1 && t_frees == 5;
    fresh(21, 1);
    open();
    g_testBusyMs = 22;
    for (int f = 101; f < 400; ++f) MapPopupSpreadFrameEnd(f);
    const bool busy = t_loops == 1 && g_later.on && g_ls.noRoom == 297;
    g_testBusyMs = 21, g_testReady = 0;
    MapPopupSpreadFrameEnd(400);
    const bool cold = t_loops == 1;
    g_testPageUs = 9000, g_testReady = 3;
    MapPopupSpreadFrameEnd(401);
    const bool page = t_loops == 1 && g_ls.pageBuild == 1;
    g_testPageUs = -1;
    const MapIconWork before = g_work;
    MapPopupSpreadFrameEnd(402);
    const bool ready = t_loops == 2 && g_ls.calm == 1 && g_work.lists == before.lists && g_work.entries == before.entries;
    fresh(21, 2);
    open();
    for (int f = 101; f < 400; ++f) MapPopupSpreadFrameEnd(f);
    const bool hold = t_loops == 1 && g_later.on;
    t_chidden = 0;
    MapPopupSpreadPostTick();
    check(two && calm && busy && cold && page && ready && hold && t_loops == 2 && g_ls.shown == 1);
    // 11: its page comes up: built after the actor tick of that frame, before anything is drawn
    fresh(21, 1);
    open();
    t_chidden = 0;
    MapPopupSpreadPostTick();
    check(t_loops == 2 && t_loopN == 3 && g_ls.shown == 1);
    // 12: a native or an event of its own widget: built first; an event of the other one: not
    fresh(21, 1);
    open();
    static uint8_t fnObj[0x100];
    PeHook(other, fnObj, nullptr);
    const bool notOther = t_loops == 1;
    PreCall(self, 113, nullptr);
    const bool byNative = t_loops == 2 && g_ls.needed == 1;
    fresh(21, 1);
    open();
    PeHook(self, fnObj, nullptr);
    check(notOther && byNative && t_loops == 2 && g_ls.needed == 1);
    // 12b (maplocal2): the size pass right after a list set aside waits with it (the world map's list when the local page opens) and
    // runs after the list with the zoom of then; a second one builds it
    fresh(21, 1);
    auto openSized = [&] {
        MapPopupSpreadPairing(true);
        ClearHook(self), LoopHook(self, &p1, 0), SizeHook(self);
        PreCall(other, 122, nullptr);
        ClearHook(other), LoopHook(other, &p2, 1);
        MapPopupSpreadPairing(false);
        MapPopupSpreadPostTick();
    };
    const int sizes0 = t_sizes;
    openSized();
    const bool sizeWaits = t_loops == 1 && g_later.on && g_later.p.size && t_sizes == sizes0;
    MapPopupSpreadFrameEnd(101), MapPopupSpreadFrameEnd(102), MapPopupSpreadFrameEnd(103);
    const bool sizeRan = t_loops == 2 && t_loopN == 3 && t_sizes == sizes0 + 1 && !g_later.on;
    fresh(21, 1);
    openSized();
    SizeHook(self);
    check(sizeWaits && sizeRan && t_loops == 2 && g_ls.needed == 1 && t_sizes == sizes0 + 3);
    // 12c: a long list in parts, one per calm frame, in order, the size pass after the last; touched half-way: the rest at once;
    // cleared half-way: the rest is never built and the game's clear runs
    {
        static uint8_t big[60 * 0x50];
        memset(big, 0, sizeof big);
        for (int i = 0; i < 60; ++i) ptr(big + i * 0x50 + 0x40, holder), big[i * 0x50 + 0x30] = static_cast<uint8_t>(i + 1);
        TArr pb{big, 60, 60};
        auto openBig = [&] {
            fresh(21, 1);
            g_testReady = 0;  // 0.4 ms each: ten in one part
            MapPopupSpreadPairing(true);
            ClearHook(self), LoopHook(self, &pb, 0), SizeHook(self);
            MapPopupSpreadPairing(false);
        };
        openBig();
        const int sz = t_sizes;
        MapPopupSpreadFrameEnd(101), MapPopupSpreadFrameEnd(102);
        bool parts = true;
        for (int k = 0; k < 6; ++k) {
            MapPopupSpreadFrameEnd(103 + k);
            parts = parts && t_loops == k + 1 && t_loopN == 10 && t_lastType1 == k * 10 + 2 && g_later.on == (k < 5) && t_sizes == sz + (k == 5);
        }
        parts = parts && g_ls.parts == 5 && g_ls.calm == 1 && g_ls.entries == 60 && t_frees == 60;
        openBig();
        MapPopupSpreadFrameEnd(101), MapPopupSpreadFrameEnd(102), MapPopupSpreadFrameEnd(103);
        PreCall(self, 113, nullptr);
        const bool rest = t_loops == 2 && t_loopN == 50 && !g_later.on && g_ls.needed == 1;
        openBig();
        MapPopupSpreadFrameEnd(101), MapPopupSpreadFrameEnd(102), MapPopupSpreadFrameEnd(103);
        const int clears = t_clears;
        ClearHook(self);
        check(parts && rest && t_loops == 1 && t_clears == clears + 1 && !g_later.on && g_ls.dropped == 1 && t_frees == 60);
    }
    // 12d: MapLocalListOnce: the shown local map's list waits over the other map's calls and events, not over its own, and not past the
    // run's end; held by the split (carry) it waits for the replay. Without the key the other map's call builds it
    {
        auto openLocal = [&](int key, bool carry) {
            fresh(21, 1);
            t_chidden = 0;  // self = the local map, on screen
            g_localOnce.store(key);
            MapPopupSpreadPairing(true);
            ClearHook(self), LoopHook(self, &p1, 1);
            PreCall(other, 122, nullptr);
            PeHook(other, fnObj, nullptr);
            const int at = t_loops;
            if (carry) MapPopupSpreadCarryArm(nullptr);
            MapPopupSpreadPairing(false);
            return at;
        };
        const bool off = openLocal(0, false) == 1;
        const bool on = openLocal(1, false) == 0 && t_loops == 1 && t_loopN == 3;
        const bool held = openLocal(1, true) == 0 && t_loops == 0 && g_numPend == 1;
        MapPopupSpreadCarryEnd(false);
        MapPopupSpreadPairing(true);
        PeHook(self, fnObj, nullptr);
        const bool own = t_loops == 1 && g_numPend == 0;
        MapPopupSpreadPairing(false);
        // centring on the player keeps the icons for the second, equal list if the capture components stand where they stood
        static uint64_t place;
        g_testPlace = [] { return place; };
        g_idPlayerPos = 113, g_idRequestPos = 138;
        auto centre = [&](int key, uint64_t p, uint64_t first = 7, bool moves = true) {
            place = first;
            openLocal(key, false);
            if (moves) PreCall(self, 113, nullptr), PreCall(self, 138, nullptr);
            place = p;
            const WState* const w = Ws(self, false);
            if (!w || !w->clean || w->moved != moves) return 0;
            const uint64_t wasOther = g_lo.movedOther;  // the second list through the hook itself, its clear held
            MapPopupSpreadPairing(true);
            Ws(self, true)->clearPending = true;
            LoopHook(self, &p1, 1);
            MapPopupSpreadPairing(false);
            return g_lo.movedOther == wasOther ? 2 : 1;
        };
        const bool keep = centre(3, 7) == 2 && centre(3, 8) == 1 && centre(1, 7) == 0 && centre(3, 0) == 1 && centre(3, 0, 0) == 1 && centre(3, 7, 0) == 1 &&
                          centre(3, 8, 7, false) == 1 && centre(3, 7, 7, false) == 2 && centre(3, 0, 0, false) == 2;
        centre(3, 7);
        PreCall(self, 143, nullptr);  // another change (zoom): not clean any more
        const bool zoom = !Ws(self, false)->clean;
        g_testPlace = nullptr;
        g_idPlayerPos = g_idRequestPos = -1;
        g_localOnce.store(0);
        check(off && on && held && own && keep && zoom);
    }
    // 13: cleared before it was built (the close): never built, its copy freed; the widget gone: the same
    fresh(21, 1);
    open();
    ClearHook(self);
    const bool cleared = t_loops == 1 && !g_later.on && g_ls.dropped == 1 && t_frees == 5;
    fresh(21, 1);
    open();
    t_citems[60].flags = 1 << 29;
    MapPopupSpreadPostTick();
    check(cleared && t_loops == 1 && g_ls.gone == 1 && !g_later.on && t_frees == 5);
    // 14: not set aside: a page on screen or not readable, a widget that had icons before, no bit 16; the key off builds it at once
    bool stock = true;
    for (int h = -1; h <= 0; ++h) {
        fresh(21, 1);
        t_chidden = h;
        open();
        stock = stock && t_loops == 2 && g_ls.held == 0;
    }
    fresh(21, 1);
    MarkBuilt(self, 1);
    open();
    stock = stock && g_ls.held == 0 && t_loops == 2;
    fresh(5, 1);
    open();
    stock = stock && g_ls.held == 0 && t_loops == 2;
    fresh(21, 1);
    open();
    g_mode.store(0);
    PreCall(other, 122, nullptr);
    check(stock && t_loops == 2 && !g_later.on);
    // ---- L2 (MapHiddenListLater + 4; firstopen 2026-12-17): SetMapZoom (143) / the position request (138) pass the set-aside list ----
    {
        g_idSetZoom = 143, g_idRequestPos = 138;
        t_traceOnly = self;  // the hidden map's own lists and size passes (the other map's kept list is built when a native of a map runs)
        const float z0 = 1.5f, z1 = 2.5f, z2 = 3.5f;
        auto setZoom = [&](float z) { memcpy(self + kOffZoom, &z, 4); };
        auto zoomIs = [&](float z) { return memcmp(self + kOffZoom, &z, 4) == 0; };
        auto traced = [&](const char* want, float a, float b, float c) {
            const float zs[3] = {a, b, c};
            const int n = static_cast<int>(strlen(want));
            if (t_traceN != n) return false;
            for (int k = 0; k < n; ++k)
                if (t_trace[k] != want[k] || memcmp(&t_traceZ[k], &zs[k], 4) != 0) return false;
            return true;
        };
        // the world list set aside on the local page (its size pass waits with it), the local map's native and list
        auto aside = [&](int mode, int key, bool sized) {
            fresh(mode, key);
            setZoom(z0);
            MapPopupSpreadPairing(true);
            ClearHook(self), LoopHook(self, &p1, 0);
            if (sized) SizeHook(self);
            PreCall(other, 122, nullptr);
            ClearHook(other), LoopHook(other, &p2, 1);
            t_traceN = 0;
        };
        auto close = [&] {
            MapPopupSpreadPairing(false);
            MapPopupSpreadPostTick();
        };
        // 15: the order found (T1/T3): 143, 138, then clear + list + size three times: nothing built in the open, the last list once in a
        // calm frame (as every later open), the passed list dropped by the clear; stock (mode 0) builds the same last list at the same zoom
        auto found = [&](int mode, int key) {
            aside(mode, key, true);
            PreCall(self, 143, nullptr), PreCall(self, 138, nullptr);
            for (int k = 0; k < 3; ++k) ClearHook(self), LoopHook(self, &p1, 0), SizeHook(self);
            close();
            int lists = 0;
            for (int k = 0; k < t_traceN; ++k) lists += t_trace[k] == 'L';
            return lists;
        };
        const int stockLoops = found(0, 0);
        const int stockN = t_loopN, stockT = t_lastType1;
        const bool stockZ = t_traceN > 0 && t_trace[t_traceN - 1] == 'S' && t_traceZ[t_traceN - 1] == z0;
        const bool inOpen = found(21, 5) == 0 && g_ls.passed == 2 && g_ls.passDropped == 1 && g_ls.dropped == 3 && g_later.on;
        MapPopupSpreadFrameEnd(101), MapPopupSpreadFrameEnd(102), MapPopupSpreadFrameEnd(103);
        check(stockLoops == 3 && stockZ && inOpen && !g_later.on && g_ls.calm == 1 && g_ls.owedBuilt == 0 && t_loopN == stockN &&
              t_lastType1 == stockT && traced("LS", z0, z0, 0));
        // 16: owed: 143 passes, the native sets z1, its hover finder (2) needs the list: built with z0 and its size pass with z0, z1 after
        aside(21, 5, true);
        PreCall(self, 143, nullptr);
        setZoom(z1);
        PreCall(self, 2, nullptr);
        close();
        check(traced("LS", z0, z0, 0) && zoomIs(z1) && g_ls.owedBuilt == 1 && g_ls.needed == 1 && g_ls.passed == 1 && !g_later.on);
        // 17: its page comes up after a pass: built "shown" with z0
        aside(21, 5, true);
        PreCall(self, 138, nullptr);
        setZoom(z1);
        t_chidden = 0;
        close();
        check(traced("LS", z0, z0, 0) && zoomIs(z1) && g_ls.shown == 1 && g_ls.owedBuilt == 1);
        // 18: no pass: bit 4 off, another id, the page not hidden, a part built, ids not known (another exe), mode without bit 16, icons
        // there (review revL2 S3-5); the set-aside list built as with value 1, at the zoom of its set-aside
        bool noPass = true;
        auto built = [&](int key, int id, int hidden, int done, int mode, bool icons = false) {
            aside(21, key, false);
            close();
            if (done) g_later.done = done;
            t_chidden = hidden;
            if (mode) g_mode.store(mode);
            if (icons) *reinterpret_cast<int*>(self + kOffMap + 8) = 1;
            PreCall(self, id, nullptr);
            if (icons) *reinterpret_cast<int*>(self + kOffMap + 8) = 0;
            return t_loops == 2 && g_ls.passed == 0 && !g_later.on && (done || traced("L", z0, 0, 0));
        };
        noPass = built(1, 143, 1, 0, 0) && built(5, 122, 1, 0, 0) && built(5, 143, -1, 0, 0) && built(5, 138, 1, 1, 0) && built(5, 143, 1, 0, 5) &&
                 built(5, 143, 1, 0, 0, true) && built(5, 138, 1, 0, 0, true);
        g_idSetZoom = g_idRequestPos = -1;
        noPass = noPass && built(5, 143, 1, 0, 0) && built(5, 138, 1, 0, 0);
        g_idSetZoom = 143, g_idRequestPos = 138;
        check(noPass);
        // 19: a nested size pass after a pass, its list's own size pass recorded before: the list (z0) and that pass (z0), then the native's (z1)
        aside(21, 5, true);
        PreCall(self, 143, nullptr);
        setZoom(z1);
        SizeHook(self);
        close();
        check(traced("LSS", z0, z0, z1) && zoomIs(z1) && g_ls.owedBuilt == 1);
        // 20: two passes: the zoom of the first counts
        aside(21, 5, false);
        PreCall(self, 143, nullptr);
        setZoom(z1);
        PreCall(self, 138, nullptr);
        setZoom(z2);
        PreCall(self, 2, nullptr);
        close();
        check(traced("L", z0, 0, 0) && zoomIs(z2) && g_ls.passed == 2 && g_ls.owedBuilt == 1);
        // 22 (review revL2 S3-5): owed, needed by an event on the widget (OnMapPositionChanged comes before the hover finder in T1's
        // SetMapZoom): built with z0 and its size pass with z0, z1 after
        {
            static uint8_t evFn[0x100] = {};
            aside(21, 5, true);
            PreCall(self, 143, nullptr);
            setZoom(z1);
            PeHook(self, evFn, nullptr);
            close();
            check(traced("LS", z0, z0, 0) && zoomIs(z1) && g_ls.owedBuilt == 1 && g_ls.needed == 1 && g_ls.passed == 1 && !g_later.on);
        }
        // 23 (S3-1): the zoom changed by an unhooked write between the set-aside and the pass: the owed build uses the set-aside's zoom
        aside(21, 5, true);
        setZoom(z1);
        PreCall(self, 143, nullptr);
        setZoom(z2);
        PreCall(self, 2, nullptr);
        close();
        check(traced("LS", z0, z0, 0) && zoomIs(z2) && g_ls.owedBuilt == 1);
        // 24 (S3-2): a zoom written during the owed build (a handler) stays; without it the zoom of before the build comes back
        aside(21, 5, false);
        PreCall(self, 143, nullptr);
        setZoom(z1);
        t_loopWrite = true, t_loopWriteZoom = z2;
        PreCall(self, 2, nullptr);
        t_loopWrite = false;
        close();
        check(traced("L", z0, 0, 0) && zoomIs(z2) && g_ls.owedBuilt == 1);
        // 21: the widget gone while passed: dropped as gone, nothing built
        aside(21, 5, false);
        PreCall(self, 143, nullptr);
        t_citems[60].flags = 1 << 29;
        PreCall(self, 143, nullptr);
        const bool passGone = t_traceN == 0 && g_ls.gone == 1 && g_ls.passed == 1 && g_ls.owedBuilt == 0 && !g_later.on;
        t_citems[60].flags = 0;
        close();
        check(passGone);
        setZoom(0);
        g_idSetZoom = g_idRequestPos = -1;
        t_traceOnly = nullptr;
    }
    g_later = Later{};
    g_laterKey.store(0);
    g_testHidden = nullptr;
    g_testBusyMs = -1, g_testReady = -1;

    // ---- MapPlayerTurnReuse ----
    g_testSetProps = &ColdSetProps;
    alignas(16) static uint8_t set[2 * 0x60], icons[2][0x900], cls2[0x40], mapCls[0x40];
    auto turn = [&](int key, int mutate) {  // mutate: 0 rotation, 1 rotation + position, 2 another entry's value, 3 nothing
        fresh(21, 0);
        g_turnKey.store(key);
        t_csetProps = 0, t_crot = 0;
        memset(set, 0, sizeof set), memset(icons, 0, sizeof icons);
        memset(self + 0x640, 0, 0xC00 - 0x640);
        static const wchar_t* const str[2] = {L"a", L"b"};
        alignas(16) static uint8_t now[2 * 0x50];
        memset(now, 0, sizeof now);
        for (int i = 0; i < 2; ++i) {
            uint8_t* const k = set + i * 0x60;
            const double at = 10.0 + i;
            memcpy(k, &at, 8);
            k[0x30] = i ? 14 : 3;
            ptr(k + 0x40, str[i]);
            const int two2 = 2;
            memcpy(k + 0x48, &two2, 4), memcpy(k + 0x4C, &two2, 4);
            memcpy(now + i * 0x50, k, 0x50);
            ptr(k + 0x50, icons[i]);
            ptr(icons[i] + kObjClass, cls2);
            memcpy(icons[i] + 0x3A8, k, 0x50);
        }
        ptr(self + kObjClass, mapCls);
        memcpy(self + 0x828, set + 0x60, 0x50);
        uint8_t* const d = set;
        memcpy(self + kOffMap, &d, 8);
        const int n = 2;
        memcpy(self + kOffMap + 8, &n, 4);
        self[kOffMap + 0x10] = 3;
        const float rot = 2.5f;
        if (mutate < 2) memcpy(now + 0x50 + 0x3C, &rot, 4);
        if (mutate == 1) now[0x50] ^= 1;
        if (mutate == 2) now[0x3C] ^= 1;
        TArr a{now, 2, 2};
        MarkBuilt(self, 0);
        MapPopupSpreadPairing(true);
        ClearHook(self);
        LoopHook(self, &a, 0);
        MapPopupSpreadPairing(false);
    };
    auto stored = [&] {
        float r[3];
        memcpy(&r[0], set + 0x60 + 0x3C, 4), memcpy(&r[1], icons[1] + 0x3A8 + 0x3C, 4), memcpy(&r[2], self + 0x828 + 0x3C, 4);
        return r[0] == 2.5f && r[1] == 2.5f && r[2] == 2.5f;
    };
    OffCache spc[4], spl[4];
    memcpy(spc, g_propCache, sizeof spc), memcpy(spl, g_playerCache, sizeof spl);
    memset(g_propCache, 0, sizeof g_propCache), memset(g_playerCache, 0, sizeof g_playerCache);
    // 15: only the player turned: no clear, no build, the new entry everywhere, the game's SetProperties run once with it
    turn(1, 0);
    check(t_clears == 0 && t_loops == 0 && t_csetProps == 1 && t_crot == 2.5f && stored());
    // 16: the key off, another value of the player's or of another entry: cleared and built; an equal list: kept, no call
    turn(0, 0);
    bool anew = t_clears == 1 && t_loops == 1 && t_csetProps == 0;
    turn(1, 1);
    anew = anew && t_clears == 1 && t_loops == 1 && t_csetProps == 0;
    turn(1, 2);
    anew = anew && t_clears == 1 && t_loops == 1 && t_csetProps == 0;
    turn(1, 3);
    check(anew && t_clears == 0 && t_loops == 0 && t_csetProps == 0);
    // 17: a fault inside SetProperties: the list is built anew and the hooks stay on
    g_testSetProps = [](void*, const uint8_t*) { RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 0, nullptr); };
    turn(1, 0);
    check(g_inFlush == 0 && t_clears == 1 && t_loops == 1);
    memcpy(g_propCache, spc, sizeof spc), memcpy(g_playerCache, spl, sizeof spl);
    fresh(21, 0);
    g_turnKey.store(0);
    g_testSetProps = nullptr;

    g_origLoop = sol, g_origSize = sos, g_origClear = soc, g_free = sfr, g_copyEntry = sco, g_rehash = srh, g_origPe = spe;
    g_objArray = sarr;
    g_mode.store(sm);
    g_installed = si, g_testGt = g_testAnyCaller = false;
    g_mapIdEnd = sIdEnd, g_numPe = snp, g_numWs = 0;
    g_st = sst, g_rs = srs, g_ls = sls, g_work = sw, g_frame = sfrm, g_turns = sturns, g_laterScale = slater;
    g_carry = Carry{};
    return fail;
}

}  // namespace opf
