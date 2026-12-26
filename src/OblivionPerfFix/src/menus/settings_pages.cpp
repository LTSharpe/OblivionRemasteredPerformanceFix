// SettingsPagesSpread (S-051 / S-071, worker setpages 2026-12-23): the rows of a settings page are made over several
// frames, and the pages not shown yet are filled in the spare time of the frames before their first click.
//
// What the game does (build 19115871, read in its scripts and code): a settings page is a WBP_Modern_Settings_SettingsPanel_C.
// The menu makes one empty panel per tab when it opens. The first time a tab is shown, UCommonActivatableWidget's
// NativeOnActivated (exe+0x398ACE0) calls the panel's script event BP_OnActivated, which runs `if !IsPopulated:
// Populate(Data)`: every category label and every row (up to ~40 widgets, about 1.5 ms each) is made in that one call, in the
// frame of the click. A waste in the game, also without the mod.
//
// The key: entry detours; no game file is changed (one script function is cut short for the length of our own call, see E).
//   A NativeOnActivated. For a settings page that has no rows yet we call the page's own script functions in Populate's order
//     (Clear; per category HaveAnySettingsForCurrentPlatform, CreateSettingCategoryWidget, CreateSettingWidget per row) for the
//     first screenful (kFirst children), set the page's own IsPopulated flag, then let the original run: the game's script
//     finds the page populated and goes on as always. The other rows follow at the next frame ends (below the fold).
//   B VNavigableScrollBox's "next row" and "previous row" (exe+0x45B7020 / +0x45B7310, read-only searches). While a page is
//     unfinished, an answer that the missing rows could change (none found, or wrapped round) finishes the page at once and
//     asks again, so keys and pad reach every row at any moment.
//   C Altar's command setter (exe+0x48F7F10). Making a row sends the saved option through it; the game runs the command when
//     the console variable differs. A page made ahead must not do that before the player opens it: a command whose value is
//     what the variable has passes, any other is not run, the page is cleared and filled again only up to that row. The rest
//     is made at the click, in the game's order, commands included.
//   D UVModernSettingWidget::ApplyNewValue (exe+0x48DB1F0), and C for "reset" (which sends every row's default through it): a
//     change by the player while an opened page is unfinished finishes the page first, so Reset All and a preset meet all rows.
//   E The key lists (Keyboard & Mouse, Controller; step 2): one class of their own, WBP_Modern_Settings_RebindPanel_ScrollBox_C, whose
//     Populate(RebindDataTable) makes the whole list in one call and has no function per row. It only reads the table and reads its
//     length again at every row, so we call that same Populate several times, each time with the table's row array narrowed to the
//     next few rows: kFirstKeys in the click, the rest at the next frame ends. Populate begins with the page's Clear, which must not
//     run for the later calls: for the length of that one call the first two bytes of Clear's script say "return, nothing"
//     (EX_Return 04h, EX_Nothing 0Bh; UE 5.3 ProcessLocalScriptFunction ends there). If a script mod adds or removes a table row in
//     one of these calls, the table is put right and the game makes the list in its one call. Everything a row does (binding, Construct,
//     its entry in the rebind subsystem) is the game's. Key lists are never made before their first show: making a key row adds
//     missing entries to the saved bindings, puts the saved keys back into the live input mapping and enters the row in the set
//     the "no key bound" warning walks; before the visit none of that is the game's behaviour.
//     Two detours more: VRebindGlobalSubsystem::RegisterListeningWidget (exe+0x4926450, a row starts to wait for a key) and the key
//     row's RevertBindingToDefault (exe+0x48F1EB0, Reset and Reset All) finish every opened page first. A late row of one list
//     would otherwise put the saved key back over a key just changed on the other list.
//     A check that fails inside one of these two, in B, C or D never empties the page there (the game is working with one of its
//     rows): the page is given to the game at the next frame end.
//   Work at the frame's end, before the frame-rate cap's wait (SettingsPagesFrameEdge, from NpcCreationPacing's hook): first the
//     rest of pages the player has opened, then the first screenful of the pages next to the shown one, then their rest, only
//     as far as the frame has room. It starts from the settings menu's own activation, so also when the menu opens on Save & Load
//     or on a key list; if the menu is not as known, from the first page shown. Until the player has opened a settings or key page
//     only the first screenfuls are made: closing the menu takes all its rows down in one frame, and a short stop at Save & Load
//     has none in the game.
// A page made ahead is compared at its first show with what a fresh one would be: the saved options (a fingerprint of the
// settings object's map), every row's value, any setting changed since. A difference: cleared and made at the click.
//
// Checked before the first use of a panel class: its name, its properties and functions by name and kind, the parameter block
// sizes, and the size of each script function (a UI mod that changed one of them gets the game's own way, one log line).
// Not covered: the menu's own object, header and footer, made in the frame of the open (the larger part of that frame by estimate).
// A pool of empty rows made before the open was designed and left out: about 3 ms of 25-40.
// A script mod that hooks Populate itself is not called while the key is on. A widget added to an unfinished page by someone else:
// the game makes that page anew (BP_OnActivated runs again) and every later one, until the page's class is loaded again.
//
// Closing (setclose 2026-12-24): the game takes all rows of a closed page apart in one frame (155 rows after a visit to every tab: 55 to 73 ms).
// F VNavigableScrollBox::ClearChildren (exe+0x45AD260), called by the page's own Clear from its Destruct. When the page's Slate wrapper is
//     dying (UWidget::MyGCWidget without a strong reference: a close, not a refill), one shared reference to each row's wrapper is taken
//     first. The page is empty at once as ever; the rows' wrappers are let go at the next frame ends, up to 3 ms a frame, at least 1/30 of
//     them, rows of opened pages first, a page's rows from the last to the first as UPanelWidget::ClearChildren takes them (UE 5.3).
//     Each row then dies the game's way (~SObjectWidget: NativeDestruct, then ReleaseSlateResources), only later: its Destruct script
//     runs after the page's Clear has ended, not inside it. UMG's container holds a closed page the same way for one tick (ReleasedWidgets).
//     Pages made ahead that the player went past (Drop) are held the same way and wait for a frame with room.
//     Not held: a row with the focus or under the mouse, all rows while a mouse button is down (a slider being dragged has the
//     capture), and behind a loading screen. All let go at once, before it happens: a settings page or menu opens, a setting is sent, a key
//     row waits for a key or goes back to its default, a loading screen, the key is switched off. When the game ends in between they stay.

// [Fixes] SettingsPagesSpread: 0 off (default: no hook), 1 on, lab 2 = also compare each page at its first show with the
// game's own rows (made right after ours) and log the differences. Start-up install when != 0, then live.
#include "common.h"

#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <intrin.h>
#include <vector>

namespace opf {
namespace {

// UCommonActivatableWidget::NativeOnActivated (exe+0x398ACE0): push rdi; sub rsp,20h; cmp [rcx+348h],0 (bIsActive);
// mov rdi,rcx; je; cmp [rcx+408h],0. One match.
constexpr char kActivated[] = "40 57 48 83 EC 20 80 B9 48 03 00 00 00 48 8B F9 0F 84 ?? ?? ?? ?? 80 B9 08 04 00 00 00";
// VNavigableScrollBox's focus step (exe+0x45ADC70, this = the widget + 410h; run right after a page's activation): whole body.
// +9F calls "next", +C0 "previous"; the nearer one becomes the focused row, a tie takes "next".
constexpr char kFocusStep[] =
    "40 53 57 48 83 EC 28 48 8D B9 F0 FB FF FF 48 8B D9 48 8B CF E8 ?? ?? ?? ?? C6 43 5B 01 48 85 FF 74 28 E8 ?? ?? ?? ?? "
    "48 8B 57 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 12 48 8B C8 48 8B 42 30 4C 39 04 C8 75 05 48 8B CF EB 02 33 C9 "
    "48 89 6C 24 50 48 89 74 24 20 E8 ?? ?? ?? ?? 8B 9B C8 00 00 00 48 8B CF 8B D3 E8 ?? ?? ?? ?? 84 C0 0F 85 ?? ?? ?? ?? "
    "48 8B 8F D0 04 00 00 E8 ?? ?? ?? ?? 83 F8 01 75 04 33 DB EB 76 8D 43 01 48 8B CF 48 8D 54 24 40 89 44 24 40 40 32 F6 "
    "BD 3F 42 0F 00 E8 ?? ?? ?? ?? 84 C0 74 09 8B 6C 24 40 40 B6 01 2B EB 8D 43 FF 48 8B CF 48 8D 54 24 48 89 44 24 48 "
    "E8 ?? ?? ?? ?? 84 C0 74 21";
constexpr size_t kFocusNext = 0x9F, kFocusPrev = 0xC0;
// both searches' entry (the scroll box at +4D0h, its index in rsi); +4D8h is the focused row
constexpr char kNavEntry[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 20 48 8B F9 4C 8B FA 48 8B 89 D0 04 00 00 "
    "BE 01 00 00 00 E8";
// UVModernSettingWidget::SetSettingRow (exe+0x48F5220): the row's sub-type (+132h in the row struct, +62Ah in the widget), the
// settings object (+34 call), its saved options map (+41 call), the saved value (+634h) and the row's value set from it.
constexpr char kSetRow[] =
    "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 0F B6 A9 2A 06 00 00 48 8B D9 0F B6 B2 32 01 00 00 "
    "48 81 C1 F8 04 00 00 48 8B FA E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 74 4E 48 8B C8 E8 ?? ?? ?? ?? F3 0F 10 05 ?? ?? ?? ?? "
    "4C 8D 44 24 30 48 8B D0 F3 0F 11 44 24 30 48 8B CB E8 ?? ?? ?? ?? 84 C0 74 24 F3 0F 10 4C 24 30 41 B1 01 45 33 C0 "
    "F3 0F 11 8B 34 06 00 00";
constexpr size_t kSetRowInstance = 0x34, kSetRowSaved = 0x41, kSetRowApply = 0x7F;
// UVModernSettingWidget::ApplyNewValue(value, notify, init) (exe+0x48DB1F0), the call right after kSetRow's bytes
constexpr char kApplyEntry[] = "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 50 48 8B D9 0F 29 74 24 40 0F B6 89 60 05 00 00";
constexpr char kSavedGetter[] = "48 8D 81 ?? ?? ?? ?? C3";  // lea rax,[rcx+1C8h]; ret
// the row's current value as a float, by its kind at +560h (exe+0x48E2C90, a leaf that only reads)
constexpr char kRowValue[] =
    "0F B6 91 60 05 00 00 83 EA 01 74 34 83 EA 01 74 26 83 EA 01 74 15 83 FA 01 74 04 0F 57 C0 C3 66 0F 6E 81 F0 05 00 00 "
    "0F 5B C0 C3 66 0F 6E 81 D8 05 00 00 0F 5B C0 C3 F3 0F 10 81 A8 05 00 00 C3 66 0F 6E 81 90 05 00 00 0F 5B C0 C3";
// Altar's command setter (exe+0x48F7F10) up to its call of GetCommandValue; one of its FMemory::Free calls at +151h
constexpr char kSetterEntry[] =
    "48 8B C4 55 41 54 48 8B EC 48 83 EC 58 48 89 58 08 0F B6 DA 48 89 70 10 33 F6 48 89 78 18 4C 89 70 20 4C 8B F1 "
    "48 8B 05 ?? ?? ?? ?? 48 85 C0 74 25 8B 40 08 A9 00 00 00 60 75 1B 48 8B 0D ?? ?? ?? ?? 33 D2 E8 ?? ?? ?? ?? 48 8B F8 "
    "48 85 C0 74 08 8B 48 08 EB 03 48 8B FE 49 8B D6 48 8D 4D D8 E8";
constexpr size_t kSetterGet = 0x60, kSetterFree = 0x151;
constexpr char kSetterFreeSite[] = "4D 85 C9 74 08 49 8B C9 E8";
constexpr char kGetCommand[] = "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 48 8B D9 48 8D 4C 24 30 E8";
constexpr char kFreeEntry[] = "48 85 C9 74 ?? 53 48 83 EC 20 48 8B D9";
constexpr size_t kStolenActivated = 6, kStolenNav = 5, kStolenSetter = 6, kStolenApply = 5;
// VRebindGlobalSubsystem::RegisterListeningWidget(widget, selector) (exe+0x4926450): its list of waiting widgets at +D0h
constexpr char kListenEntry[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 48 8D B9 D0 00 00 00 48 8B DA 48 8B 07 49 8B E8";
// UVModernRebindSettingWidget::RevertBindingToDefault(save) (exe+0x48F1EB0): push rbp; push r14; sub rsp,58h; ...; the settings object;
// cmp [row+500h],0
constexpr char kRevertEntry[] = "40 55 41 56 48 83 EC 58 44 0F B6 F2 48 8B E9 E8 ?? ?? ?? ?? 48 85 C0 0F 84 ?? ?? ?? ?? 80 BD 00 05 00 00 00 0F 84";
constexpr size_t kStolenListen = 5, kStolenRevert = 8, kRevertInstance = 0x0F;
// VNavigableScrollBox::ClearChildren (exe+0x45AD260), whole: its focus list, then [this+4D0h] (the UScrollBox)->ClearChildren (+318h), no focused row
constexpr char kClearChildren[] =
    "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8B 8B D0 04 00 00 48 8B 01 FF 90 18 03 00 00 C7 83 D8 04 00 00 00 00 00 00 48 83 C4 20 5B C3";
constexpr size_t kStolenClear = 6;
// UWidget::GetCachedWidget: cmp [rcx+MyGCWidget],0 ... mov rax,[rcx+MyGCWidget+8] (as MenuPrebuildLoad)
constexpr char kGetCached[] =
    "40 53 48 83 EC 20 48 83 B9 ?? ?? 00 00 00 48 8B DA 4C 8B C9 0F 84 ?? ?? ?? ?? 48 8B 81 ?? ?? 00 00 48 85 C0 0F 84";

constexpr size_t kActive = 0x348;                             // UCommonActivatableWidget::bIsActive
constexpr size_t kPanelScroll = 0x4D0, kPanelFocus = 0x4D8;   // VNavigableScrollBox: its UScrollBox, the focused row
constexpr size_t kRowSub = 0x62A, kRowSaved = 0x634, kRowKind = 0x560;  // UVModernSettingWidget

// UE 5.3 reflection as this build has it (as hdr_menu.cpp)
constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kStructChildren = 0x48, kStructProps = 0x50, kStructScript = 0x60, kStructScriptNum = 0x68;
constexpr uint8_t kExReturn = 0x04, kExNothing = 0x0B, kExPushFlow = 0x4C;  // EExprToken (UE 5.3 Script.h)
constexpr size_t kFieldClass = 0x08, kFieldNext = 0x18, kFieldName = 0x20;
constexpr size_t kPropElementSize = 0x34, kPropOffset = 0x44, kStructPropStruct = 0x70, kArrayPropInner = 0x78;
constexpr size_t kBoolByteOffset = 0x71, kBoolByteMask = 0x72, kBoolFieldMask = 0x73;
constexpr size_t kFuncNext = 0x28, kFnNumParms = 0xB4, kFnParmsSize = 0xB6;
constexpr int32_t kItemDying = (1 << 21) | (1 << 28);  // EInternalObjectFlags Garbage | Unreachable (UE 5.3)

constexpr int kFirst = 11;           // one label and ten rows: a screenful at every resolution (the menu scales with the height)
constexpr int kFirstKeys = 14;       // key lists: their rows' height is not known, so three more than a settings page's screenful
constexpr int kMaxPages = 16, kMaxCats = 16, kMaxRows = 192;
constexpr int kMinRowsAFrame = 4;    // a page the player opened: at least this many rows a frame until it is whole
constexpr int64_t kRestUs = 6000, kRestMaxUs = 10000;
constexpr int kMinRowsBusy = 2;      // ... in a frame whose own work is already over kBusyUs, and then only up to kLateUs in all
constexpr int64_t kBusyUs = 18000, kLateUs = 26000;
constexpr int64_t kMarginUs = 2000;  // left free before the cap's wait ends
constexpr int64_t kAheadMaxUs = 8000, kUncappedTotalUs = 14000, kUncappedMaxUs = 5000;
constexpr int64_t kHeavyOverUs = 3000;  // a display row (monitor, resolution) may take the frame this far over its period
constexpr int64_t kHeavyRowUs = 5000;
constexpr int kHeavyWaits = 60;
constexpr uint64_t kQuietUs = 1000000;  // pages made ahead are filled again once no setting changed for this long
constexpr int kMaxRefills = 3;
constexpr uint8_t kSubResolution = 1, kSubHdrGame = 5, kSubMonitor = 9;
constexpr size_t kMaxParms = 1024;
constexpr int kMaxHeld = 400;            // rows of closed pages held at once; more: the others go with the close, as in the game
constexpr int64_t kLetGoUs = 3000;       // of a frame, for letting them go
constexpr int kLetGoFrames = 30;         // at least 1/30 of them a frame
constexpr int64_t kDropRoomUs = 3000;    // a page made ahead is given back in a frame with this much room ...
constexpr int kDropWaits = 60;           // ... or after so many frames without

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
struct Weak {
    void* obj = nullptr;
    int32_t index = -1, serial = 0;
};
struct FStr {
    wchar_t* data;
    int32_t num, max;
};
struct TArr {
    uint8_t* data;
    int32_t num, max;
};
struct CmdPair {
    FStr name, value;
};
using ActivatedFn = void (*)(void* self);
using NavFn = bool (*)(void* self, int32_t* out);
using SetterFn = bool (*)(const CmdPair* pair, bool force);
using ApplyFn = void (*)(void* row, float value, bool notify, bool init);
using ListenFn = uint64_t (*)(void* subsystem, void* widget, void* selector);
using RevertFn = uint64_t (*)(void* row, bool save);
using GetCommandFn = FStr* (*)(FStr* out, const CmdPair* pair);
using FreeFn = void (*)(void* p);
using ValueFn = float (*)(void* row);
using ClearChildrenFn = void (*)(void* page);
using InstanceFn = uint8_t* (*)();
using FNameFn = void* (*)(void* out, const wchar_t* name, int findType);
using ProcessEventFn = void (*)(void* obj, void* fn, void* parms);

struct Names {
    NameId panel, data, populated, widgets, settings, subType, hidden, platform, clear, haveAny, makeLabel, makeRow, populate, onActivated,
        ubergraph, destruct, slots, content, slot, parent, barVisibility, setBar, locked, modified, arrayProp, structProp, boolProp,
        objectProp, enumProp, byteProp, intProp, enabled, visibility, padding;
};
struct KeyNames {  // of the key lists; looked up on their own, so that one missing leaves the settings pages alone
    NameId panel, table, rows, widgets, listen, reset, broadcast, ubergraph, binding, unbinding, getIndex, setIndex;
};
struct KeyLayout {  // of the key lists' class
    Weak cls;  // kept when the class is refused later: pages noted before still need it
    uint32_t table = 0, widgets = 0, populated = 0, listen = 0;
    uint8_t populatedMask = 0, populatedBit = 0, listenMask = 0;
    uint8_t *clear = nullptr, *populate = nullptr, *onActivated = nullptr, *clearCode = nullptr;
    const uint8_t* tableClass = nullptr;
    uint32_t tableRows = 0, rowStride = 0;
};
struct Layout {  // of the panel class, by name
    uint32_t data = 0, widgets = 0, populated = 0, catStride = 0, catSettings = 0;
    uint8_t populatedMask = 0, populatedBit = 0;  // the bits the flag owns (FFh for a plain bool), the value for true
    uint8_t *clear = nullptr, *haveAny = nullptr, *makeLabel = nullptr, *makeRow = nullptr, *onActivated = nullptr;
    // of the row table's and the scroll box's classes, at the first page
    const uint8_t* tableClass = nullptr;
    uint32_t tableRows = 0, rowStride = 0, rowHidden = 0, rowPlatform = 0, rowSub = 0;
    uint8_t rowHiddenMask = 0;
    const uint8_t* scrollClass = nullptr;
    uint32_t slots = 0, bar = 0;
    uint8_t* setBar = nullptr;
};
struct Table {
    uint8_t* table = nullptr;
    uint8_t* rows = nullptr;
    int32_t num = 0;
};
struct Page {
    Weak w;
    uint8_t* panel = nullptr;
    bool started = false;  // Begin has run and the rows are ours
    bool visited = false, done = false;
    bool gameWay = false;  // left to the game (no more work of ours)
    bool whole = false;    // one of its rows changed a setting while the page was open: no frame may end before the page is whole
    bool key = false;      // a key list: its table is t[0], made in windows of its own Populate
    const char* redo = nullptr;  // a check failed inside a call of the game's: made anew by the game at a frame's end
    int cat = 0, row = -1, children = 0;  // next to make: row -1 = the category's label
    int stopCat = -1, stopRow = -1;       // ahead: make nothing from here on
    uint8_t* data = nullptr;
    int cats = 0;
    Table t[kMaxCats];
    uint64_t print = 0;
    uint32_t epoch = 0;
    float value[kMaxRows] = {};
    int rows = 0;
    int refills = 0, order = 0, waits = 0;
    // for the log
    int ahead = 0, click = 0, after = 0;
    int64_t clickUs = 0, checkUs = 0, longestUs = 0;
    int longCat = 0, longRow = 0, longSub = 0;
    uint64_t shownUs = 0;
    int64_t frameUs = -1, frameMaxUs = 0;
    int windows = 0;
    bool logged = false, clickEdge = false;
};
struct State {
    ActivatedFn activated = nullptr;
    NavFn next = nullptr, prev = nullptr;
    SetterFn setter = nullptr;
    ApplyFn apply = nullptr;
    ListenFn listen = nullptr;
    RevertFn revert = nullptr;  // both or none: without them the key lists stay the game's
    GetCommandFn getCommand = nullptr;
    FreeFn free = nullptr;
    ValueFn value = nullptr;
    InstanceFn instance = nullptr;
    uint32_t savedOff = 0;
    FNameFn fname = nullptr;
    ClearChildrenFn clearChildren = nullptr;  // with gcOff, or none: a closing page is the game's
    uint32_t gcOff = 0;                       // UWidget::MyGCWidget {wrapper, its reference counts}
    ProcessEventFn processEvent = nullptr;
    uint8_t* objArray = nullptr;
    uint8_t* focus = nullptr;
    bool installed = false;
    Names n;
    bool namesReady = false;
    NameId objectPtrProp;   // may not exist
    Weak cls;               // the panel class the layout belongs to
    Layout l;
    Weak badCls;            // a panel class that is not the game's
    KeyNames kn;
    bool keyNamesReady = false;
    Weak keyCls, badKey;    // the key lists' class, as above
    KeyLayout k;
    double keyUs = 1300;    // one key row (recent, decaying maximum)
    NameId menuName, pageSwitcher, getSwitcher;
    Weak switcher;          // the open menu's widget switcher, from the menu itself
    bool openEdge = false;  // the next frame end is that of the menu's opening
    Page p[kMaxPages];
    int count = 0;
    Page* build = nullptr;  // the page whose functions run now
    bool held = false;      // ... and one of its rows wanted to change a setting
    uint32_t epoch = 1;     // counts setting changes
    uint64_t changeUs = 0;
    uint8_t* shown = nullptr;
    int nextDist = 1;       // the focus step's "next" answer
    Weak menu;
    uint32_t menuLocked = 0, menuModified = 0;
    uint8_t menuLockedMask = 0;
    bool discover = false;
    bool menuSaid = false;
    double lightUs = 2000, heavyUs = 8000;  // recent maxima of one row
    uint32_t heavySubs = (1u << kSubResolution) | (1u << kSubMonitor);
    uint64_t edges = 0;
    uint64_t pages = 0, rowsAhead = 0, rowsClick = 0, rowsAfter = 0, refilled = 0, gameWays = 0, heldCount = 0, finishes = 0, logged = 0;
    int heldLogs = 0, wholeLogs = 0;
    int dropWaits = 0;
    NameId hovered, anyFocus, focusInside;    // UWidget's own functions
};
State g;
std::atomic<int> g_mode{0};
struct Held {  // rows of closed pages, by their Slate wrapper's reference counts (we own one reference of each); no destructor: it would run after Slate is gone
    struct Row {
        uint8_t* ctrl;
        bool shown;
    } row[kMaxHeld];
    int n, most;    // now, and at the last close
    bool fresh;     // taken in this frame: none goes at its end
    bool letting;   // one is being let go
    bool dropping;  // our own Clear of a page never shown
    int64_t lastUs;
    uint64_t taken, notTaken;
};
Held g_held;
std::atomic<bool> g_closeSpread{true};  // lab SettingsCloseSpread
uint8_t* g_clearSite = nullptr;
uint8_t g_clearWas[kStolenClear] = {};
SettingsPagesTest g_test{};
bool g_testOn = false;

uint64_t Now()
{
    if (g_testOn) return g_test.now();
    static const LARGE_INTEGER f = [] {
        LARGE_INTEGER x;
        QueryPerformanceFrequency(&x);
        return x;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<uint64_t>(c.QuadPart / f.QuadPart * 1000000 + c.QuadPart % f.QuadPart * 1000000 / f.QuadPart);
}
int64_t WorkUs() { return g_testOn ? g_test.work() : NpcPacingSinceCapEndUs(); }
double PeriodUs() { return g_testOn ? g_test.period() : NpcPacingCapPeriodUs(); }
bool OnGt() { return g_testOn || NpcPacingOnGameThread(); }

template <class T> bool Rd(const void* p, T* out)
{
    if (!p) return false;
    __try {
        memcpy(out, p, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
uint8_t* Ptr(const void* p, size_t off)
{
    uint8_t* v = nullptr;
    return p && Rd(static_cast<const uint8_t*>(p) + off, &v) ? v : nullptr;
}
template <class T> T Val(const void* p, size_t off, T fallback = T{})
{
    T v{};
    return p && Rd(static_cast<const uint8_t*>(p) + off, &v) ? v : fallback;
}
NameId NameOf(const void* obj) { return Val<NameId>(obj, kObjName); }
uint8_t* ItemAt(int32_t i)
{
    int32_t num = 0;
    if (!g.objArray || i < 0 || !Rd(g.objArray + 0x24, &num) || i >= num) return nullptr;
    const uint8_t* const chunk = Ptr(Ptr(g.objArray, 0x10), static_cast<size_t>(i >> 16) * 8);
    return chunk ? const_cast<uint8_t*>(chunk) + static_cast<size_t>(i & 0xFFFF) * 0x18 : nullptr;
}
Weak WeakOf(void* obj)
{
    Weak w;
    if (g_testOn) {
        w.obj = obj, w.serial = g_test.serial(obj);
        return w;
    }
    int32_t i = -1;
    if (!obj || !Rd(static_cast<uint8_t*>(obj) + kObjIndex, &i)) return w;
    uint8_t* const it = ItemAt(i);
    if (!it || Ptr(it, 0) != obj) return w;
    w.obj = obj, w.index = i, w.serial = Val<int32_t>(it, 0x10);
    return w;
}
bool Live(const Weak& w)
{
    if (!w.obj) return false;
    if (g_testOn) return g_test.live(w.obj) && g_test.serial(w.obj) == w.serial;
    uint8_t* const it = ItemAt(w.index);
    if (!it || Ptr(it, 0) != w.obj || (Val<int32_t>(it, 0x08, kItemDying) & kItemDying)) return false;
    const int32_t s = Val<int32_t>(it, 0x10);
    return s == w.serial || !w.serial;  // 0: noted before the object had a serial number
}

// ---- reflection ----------------------------------------------------------------------------------------------------
bool MakeNames()
{
    if (g.namesReady) return true;
    Names& n = g.n;
    struct { NameId* id; const wchar_t* text; } all[] = {
        {&n.panel, L"WBP_Modern_Settings_SettingsPanel_C"}, {&n.data, L"Data"}, {&n.populated, L"IsPopulated"},
        {&n.widgets, L"SettingsWidget"}, {&n.settings, L"Settings"}, {&n.subType, L"SubType"}, {&n.hidden, L"bIsHiddenInUI"},
        {&n.platform, L"PlatformFlag"}, {&n.clear, L"Clear"}, {&n.haveAny, L"HaveAnySettingsForCurrentPlatform"},
        {&n.makeLabel, L"CreateSettingCategoryWidget"}, {&n.makeRow, L"CreateSettingWidget"}, {&n.populate, L"Populate"},
        {&n.onActivated, L"BP_OnActivated"}, {&n.ubergraph, L"ExecuteUbergraph_WBP_Modern_Settings_SettingsPanel"},
        {&n.destruct, L"Destruct"}, {&n.slots, L"Slots"}, {&n.content, L"Content"}, {&n.slot, L"Slot"}, {&n.parent, L"Parent"},
        {&n.barVisibility, L"ScrollBarVisibility"}, {&n.setBar, L"SetScrollBarVisibility"}, {&n.locked, L"bIsSettingsLocked"},
        {&n.modified, L"ModifiedSettingWidgets"}, {&n.arrayProp, L"ArrayProperty"}, {&n.structProp, L"StructProperty"},
        {&n.boolProp, L"BoolProperty"}, {&n.objectProp, L"ObjectProperty"}, {&n.enumProp, L"EnumProperty"},
        {&n.byteProp, L"ByteProperty"}, {&n.intProp, L"IntProperty"}, {&n.enabled, L"bIsEnabled"}, {&n.visibility, L"Visibility"},
        {&n.padding, L"Padding"},
    };
    for (auto& e : all) {
        if (!e.id->valid()) g.fname(e.id, e.text, 0);  // FNAME_Find: none until the class is loaded
        if (!e.id->valid()) return false;
    }
    return g.namesReady = true;
}
NameId KindOf(const uint8_t* prop) { return Val<NameId>(Ptr(prop, kFieldClass), 0); }
// the property `name` of `st` or a parent, of kind `kind` (and, if given, `size` bytes)
const uint8_t* FindProp(const uint8_t* st, const NameId& name, const NameId& kind, int32_t size = 0)
{
    for (int depth = 0; st && depth < 24; ++depth, st = Ptr(st, kStructSuper)) {
        const uint8_t* f = Ptr(st, kStructProps);
        for (int k = 0; f && k < 4096; ++k, f = Ptr(f, kFieldNext)) {
            if (!(Val<NameId>(f, kFieldName) == name)) continue;
            return KindOf(f) == kind && (!size || Val<int32_t>(f, kPropElementSize) == size) ? f : nullptr;
        }
    }
    return nullptr;
}
// an object reference: UE 5 names its kind ObjectProperty, or ObjectPtrProperty for a TObjectPtr member
const uint8_t* FindObjProp(const uint8_t* st, const NameId& name)
{
    const uint8_t* const o = FindProp(st, name, g.n.objectProp, 8);
    if (o) return o;
    if (!g.objectPtrProp.valid()) g.fname(&g.objectPtrProp, L"ObjectPtrProperty", 0);
    return g.objectPtrProp.valid() ? FindProp(st, name, g.objectPtrProp, 8) : nullptr;
}
uint32_t Off(const uint8_t* prop) { return static_cast<uint32_t>(Val<int32_t>(prop, kPropOffset)); }
const uint8_t* FindByteProp(const uint8_t* st, const NameId& name)
{
    const uint8_t* const e = FindProp(st, name, g.n.enumProp, 1);
    return e ? e : FindProp(st, name, g.n.byteProp, 1);
}
// the function `name` declared by `cls` itself or a parent: `parms` parameters in `size` bytes and, if given, a script of `script` bytes
uint8_t* FindFn(const uint8_t* cls, const NameId& name, int parms, int size, int script, int* gotScript = nullptr)
{
    for (int depth = 0; cls && depth < 24; ++depth, cls = Ptr(cls, kStructSuper)) {
        uint8_t* f = Ptr(cls, kStructChildren);
        for (int k = 0; f && k < 4096; ++k, f = Ptr(f, kFuncNext)) {
            if (!(NameOf(f) == name)) continue;
            const int32_t got = Val<int32_t>(f, kStructScriptNum, -1);
            if (gotScript) *gotScript = got;
            if (Val<uint8_t>(f, kFnNumParms, 255) != parms || (size >= 0 && Val<uint16_t>(f, kFnParmsSize) != size)) return nullptr;
            return script < 0 || got == script ? f : nullptr;
        }
    }
    return nullptr;
}

bool BadClass(uint8_t* cls, const char* what, int got = -1, int want = -1)
{
    g.badCls = WeakOf(cls);
    if (got >= 0)
        Log("[setpages] the settings page is not the game's own (%s: script of %d bytes, the game's has %d): its rows are made the game's way", what, got, want);
    else
        Log("[setpages] the settings page is not as known (%s): its rows are made the game's way", what);
    return false;
}

// The panel class's properties and functions (once per class). False = not a settings page, or not the game's.
bool ResolveClass(uint8_t* cls)
{
    if (g.cls.obj == cls && Live(g.cls)) return true;
    if (g.badCls.obj == cls && Live(g.badCls)) return false;
    if (!MakeNames()) {
        // the panel's own name exists only when its class is loaded: then a missing one is worth a line
        static bool said = false;
        if (g.n.panel.valid() && NameOf(cls) == g.n.panel && !said) said = true, Log("[setpages] a name of the settings page is missing: its rows are made the game's way");
        return false;
    }
    const Names& n = g.n;
    if (!(NameOf(cls) == n.panel)) return false;
    Layout l;
    const uint8_t* const data = FindProp(cls, n.data, n.arrayProp, 0x10);
    const uint8_t* const inner = Ptr(data, kArrayPropInner);
    const uint8_t* const cat = inner && KindOf(inner) == n.structProp ? Ptr(inner, kStructPropStruct) : nullptr;
    const uint8_t* const catSettings = FindObjProp(cat, n.settings);
    const uint8_t* const widgets = FindProp(cls, n.widgets, n.arrayProp, 0x10);
    const uint8_t* const pop = FindProp(cls, n.populated, n.boolProp);
    if (!data || !cat || !catSettings || !widgets || !pop) return BadClass(cls, "a property");
    l.data = Off(data), l.widgets = Off(widgets), l.catStride = static_cast<uint32_t>(Val<int32_t>(inner, kPropElementSize));
    l.catSettings = Off(catSettings);
    l.populated = Off(pop) + Val<uint8_t>(pop, kBoolByteOffset);
    l.populatedMask = Val<uint8_t>(pop, kBoolFieldMask);
    l.populatedBit = Val<uint8_t>(pop, kBoolByteMask);
    if (!l.populatedMask || !l.populatedBit || (l.populatedBit & ~l.populatedMask) || l.catStride < 0x10 || l.catStride > kMaxParms - 8 || l.catSettings + 8 > l.catStride) return BadClass(cls, "the category's layout");
    struct { const NameId* name; int parms, size, script; uint8_t** out; const char* text; } fns[] = {
        {&n.populate, 1, 0x10, 1071, nullptr, "Populate"},
        {&n.clear, 0, 0, 65, &l.clear, "Clear"},
        {&n.haveAny, 2, -1, 472, &l.haveAny, "HaveAnySettingsForCurrentPlatform"},
        {&n.makeLabel, 1, static_cast<int>(l.catStride), 297, &l.makeLabel, "CreateSettingCategoryWidget"},
        {&n.makeRow, 1, -1, 974, &l.makeRow, "CreateSettingWidget"},
        {&n.onActivated, 0, 0, -1, &l.onActivated, "BP_OnActivated"},
        {&n.ubergraph, 1, 4, 1263, nullptr, "ExecuteUbergraph"},
        {&n.destruct, 0, 0, 18, nullptr, "Destruct"},
    };
    for (auto& f : fns) {
        int got = -1;
        uint8_t* const fn = FindFn(cls, *f.name, f.parms, f.size, f.script, &got);
        if (!fn) return BadClass(cls, f.text, f.script >= 0 && got != f.script ? got : -1, f.script);
        if (f.out) *f.out = fn;
    }
    if (Val<uint16_t>(l.haveAny, kFnParmsSize) != l.catStride + 1) return BadClass(cls, "HaveAnySettingsForCurrentPlatform's parameters");
    l.rowStride = Val<uint16_t>(l.makeRow, kFnParmsSize);
    if (l.rowStride < 0x133 || l.rowStride > kMaxParms) return BadClass(cls, "CreateSettingWidget's parameters");
    g.l = l;
    g.cls = WeakOf(cls);
    Log("[setpages] settings page class known: category %u bytes, row %u bytes", l.catStride, l.rowStride);
    return true;
}
bool Find1(NameId& id, const wchar_t* text)
{
    if (!id.valid()) g.fname(&id, text, 0);
    return id.valid();
}
bool BadKeys(uint8_t* cls, const char* what, int got = -1, int want = -1)
{
    g.badKey = WeakOf(cls);
    if (got >= 0)
        Log("[setpages] the key lists' page is not the game's own (%s: script of %d bytes, the game's has %d): made the game's way", what, got, want);
    else
        Log("[setpages] the key lists' page is not as known (%s): made the game's way", what);
    return false;
}
// The key lists' class (Keyboard & Mouse, Controller), as ResolveClass. Script sizes: in memory, as the panel's below (in the
// game's package the same scripts are larger).
bool ResolveKeyClass(uint8_t* cls)
{
    if (!g.listen || !g.revert) return false;
    if (g.keyCls.obj == cls && Live(g.keyCls)) return true;
    if (g.badKey.obj == cls && Live(g.badKey)) return false;
    KeyNames& n = g.kn;
    if (!Find1(n.panel, L"WBP_Modern_Settings_RebindPanel_ScrollBox_C") || !(NameOf(cls) == n.panel)) return false;
    if (!g.keyNamesReady) {
        struct { NameId* id; const wchar_t* text; } all[] = {
            {&n.table, L"RebindDataTable"}, {&n.rows, L"RebindSettings"}, {&n.widgets, L"WidgetArray"}, {&n.listen, L"ListenState"},
            {&n.reset, L"ResetBindingsToDefault"}, {&n.broadcast, L"BroadcastNavigationIndexChanged"},
            {&n.ubergraph, L"ExecuteUbergraph_WBP_Modern_Settings_RebindPanel_ScrollBox"}, {&n.binding, L"Binding"}, {&n.unbinding, L"Unbinding"},
            {&n.getIndex, L"GetCurrentWidgetIndex"}, {&n.setIndex, L"SetNavigationIndex"},
        };
        bool ok = MakeNames();
        for (auto& e : all) ok = Find1(*e.id, e.text) && ok;
        if (!ok) return BadKeys(cls, "a name");
        g.keyNamesReady = true;
    }
    KeyLayout k;
    const uint8_t *const table = FindObjProp(cls, n.table), *const widgets = FindProp(cls, n.widgets, g.n.arrayProp, 0x10),
                  *const pop = FindProp(cls, g.n.populated, g.n.boolProp), *const lis = FindProp(cls, n.listen, g.n.boolProp);
    if (!table || !widgets || !pop || !lis) return BadKeys(cls, "a property");
    k.table = Off(table), k.widgets = Off(widgets);
    k.populated = Off(pop) + Val<uint8_t>(pop, kBoolByteOffset), k.populatedMask = Val<uint8_t>(pop, kBoolFieldMask), k.populatedBit = Val<uint8_t>(pop, kBoolByteMask);
    k.listen = Off(lis) + Val<uint8_t>(lis, kBoolByteOffset), k.listenMask = Val<uint8_t>(lis, kBoolFieldMask);
    if (!k.populatedMask || !k.populatedBit || (k.populatedBit & ~k.populatedMask) || !k.listenMask) return BadKeys(cls, "a flag");
    struct { const NameId* name; int parms, size, script; uint8_t** out; const char* text; } fns[] = {
        {&g.n.populate, 1, 8, 1518, &k.populate, "Populate"},
        {&g.n.clear, 0, 0, 552, &k.clear, "Clear"},
        {&n.reset, 0, 0, 435, nullptr, "ResetBindingsToDefault"},
        {&n.broadcast, 1, 4, 443, nullptr, "BroadcastNavigationIndexChanged"},
        {&n.ubergraph, 1, 4, 609, nullptr, "ExecuteUbergraph"},
        {&n.binding, 0, 0, 225, nullptr, "Binding"},
        {&n.unbinding, 0, 0, 409, nullptr, "Unbinding"},
        {&g.n.onActivated, 0, 0, 18, &k.onActivated, "BP_OnActivated"},
        {&g.n.destruct, 0, 0, 18, nullptr, "Destruct"},
    };
    for (auto& f : fns) {
        int got = -1;
        uint8_t* const fn = FindFn(cls, *f.name, f.parms, f.size, f.script, &got);
        if (!fn) return BadKeys(cls, f.text, got != f.script ? got : -1, f.script);
        if (f.out) *f.out = fn;
    }
    k.clearCode = Ptr(k.clear, kStructScript);
    if (Val<uint8_t>(k.clearCode, 0) != kExPushFlow) return BadKeys(cls, "Clear's first step");
    k.cls = g.keyCls = WeakOf(cls);
    g.k = k;
    Log("[setpages] key lists' page class known");
    return true;
}
bool ResolveKeyTable(const uint8_t* table)
{
    const uint8_t* const cls = Ptr(table, kObjClass);
    if (cls && cls == g.k.tableClass) return true;
    const uint8_t* const rows = FindProp(cls, g.kn.rows, g.n.arrayProp, 0x10);
    const uint8_t* const inner = Ptr(rows, kArrayPropInner);
    const int32_t stride = inner && KindOf(inner) == g.n.structProp ? Val<int32_t>(inner, kPropElementSize) : 0;
    if (stride < 8 || stride > 0x2000) return false;
    g.k.tableRows = Off(rows), g.k.rowStride = static_cast<uint32_t>(stride), g.k.tableClass = cls;
    return true;
}
bool ResolveTable(const uint8_t* table)
{
    const uint8_t* const cls = Ptr(table, kObjClass);
    if (cls && cls == g.l.tableClass) return true;
    const uint8_t* const rows = FindProp(cls, g.n.settings, g.n.arrayProp, 0x10);
    const uint8_t* const inner = Ptr(rows, kArrayPropInner);
    const uint8_t* const st = inner && KindOf(inner) == g.n.structProp ? Ptr(inner, kStructPropStruct) : nullptr;
    const uint8_t *const sub = FindByteProp(st, g.n.subType), *const hid = FindProp(st, g.n.hidden, g.n.boolProp),
                  *const plat = FindProp(st, g.n.platform, g.n.intProp, 4);
    if (!st || !sub || !hid || !plat || Val<int32_t>(inner, kPropElementSize) != static_cast<int32_t>(g.l.rowStride)) return false;
    g.l.tableRows = Off(rows), g.l.rowSub = Off(sub), g.l.rowPlatform = Off(plat);
    g.l.rowHidden = Off(hid) + Val<uint8_t>(hid, kBoolByteOffset), g.l.rowHiddenMask = Val<uint8_t>(hid, kBoolFieldMask);
    if (g.l.rowSub != 0x132 || g.l.rowPlatform + 4 > g.l.rowStride || g.l.rowHidden >= g.l.rowStride) return false;  // 132h: as SetSettingRow reads it
    g.l.tableClass = cls;
    return true;
}
bool ResolveScroll(const uint8_t* scroll)
{
    const uint8_t* const cls = Ptr(scroll, kObjClass);
    if (cls && cls == g.l.scrollClass) return true;
    const uint8_t *const slots = FindProp(cls, g.n.slots, g.n.arrayProp, 0x10), *const bar = FindByteProp(cls, g.n.barVisibility);
    uint8_t* const set = FindFn(cls, g.n.setBar, 1, 1, -1);
    if (!slots || !bar || !set) return false;
    g.l.slots = Off(slots), g.l.bar = Off(bar), g.l.setBar = set;
    g.l.scrollClass = cls;
    return true;
}

// ---- a page's objects ----------------------------------------------------------------------------------------------
// (Live: after the menu's classes were unloaded, another page's class may lie at the old address)
bool IsKey(const uint8_t* panel) { return Live(g.k.cls) && Ptr(panel, kObjClass) == g.k.cls.obj; }
bool Populated(const uint8_t* panel)
{
    if (IsKey(panel)) return (Val<uint8_t>(panel, g.k.populated) & g.k.populatedMask) != 0;
    return (Val<uint8_t>(panel, g.l.populated) & g.l.populatedMask) != 0;
}
void SetPopulated(uint8_t* panel, bool on)
{
    const bool key = IsKey(panel);
    uint8_t* const b = panel + (key ? g.k.populated : g.l.populated);
    const uint8_t mask = key ? g.k.populatedMask : g.l.populatedMask, bit = key ? g.k.populatedBit : g.l.populatedBit;
    *b = static_cast<uint8_t>((*b & ~mask) | (on ? bit : 0));  // as FBoolProperty writes it: 1, never FFh
}
bool Listening(const uint8_t* keyPanel) { return (Val<uint8_t>(keyPanel, g.k.listen) & g.k.listenMask) != 0; }  // a row waits for a key
int ChildCount(const uint8_t* panel) { return Val<TArr>(Ptr(panel, kPanelScroll), g.l.slots).num; }
void Call(void* obj, void* fn, void* parms) { g.processEvent(obj, fn, parms); }

// a fingerprint of the saved options: UAltarGameUserSetting's TMap<FString, FString> (entries 28h apart, used ones by the bit
// array at +10h). Any change of a saved option changes it. 0 = not readable.
uint64_t SavedPrint()
{
    uint8_t* const obj = g.instance ? g.instance() : nullptr;
    if (!obj) return 0;
    const uint8_t* const m = obj + g.savedOff;
    uint64_t h = 1469598103934665603ull;
    __try {
        const uint8_t* const e = *reinterpret_cast<uint8_t* const*>(m);
        const int32_t num = *reinterpret_cast<const int32_t*>(m + 8);
        const uint32_t* const far_ = *reinterpret_cast<const uint32_t* const*>(m + 0x20);
        const uint32_t* const bits = far_ ? far_ : reinterpret_cast<const uint32_t*>(m + 0x10);
        const int32_t nbits = *reinterpret_cast<const int32_t*>(m + 0x28);
        if (num < 0 || num > 4096 || nbits < num || (num && !e)) return 0;
        for (int32_t i = 0; i < num; ++i) {
            if (!(bits[i >> 5] >> (i & 31) & 1)) continue;
            for (int k = 0; k < 2; ++k) {
                const FStr& s = reinterpret_cast<const FStr*>(e + static_cast<size_t>(i) * 0x28)[k];
                if (s.num < 0 || s.num > 4096) return 0;
                for (int32_t c = 0; c < s.num; ++c) h = (h ^ s.data[c]) * 1099511628211ull;
                h = (h ^ 0x10000u ^ static_cast<uint32_t>(k)) * 1099511628211ull;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return h ? h : 1;
}
// every row's value now, into v; the number of rows (-1: too many)
int RowValues(const uint8_t* panel, float* v)
{
    const TArr a = Val<TArr>(panel, g.l.widgets);
    if (a.num < 0 || a.num > kMaxRows) return -1;
    for (int32_t i = 0; i < a.num; ++i) {
        uint8_t* const w = Ptr(a.data, static_cast<size_t>(i) * 8);
        v[i] = w ? g.value(w) : 0.f;
    }
    return a.num;
}
Page* Find(const void* panel)
{
    for (int i = 0; i < g.count; ++i)
        if (g.p[i].panel == panel) return Live(g.p[i].w) ? &g.p[i] : nullptr;
    return nullptr;
}
void Forget(int i)
{
    if (g.p[i].panel == g.shown) g.shown = nullptr;
    g.p[i] = g.p[--g.count];
    g.p[g.count] = Page{};
}
Page* Track(uint8_t* panel)
{
    for (int i = g.count - 1; i >= 0; --i)
        if (g.p[i].panel == panel || !Live(g.p[i].w)) Forget(i);
    if (g.count == kMaxPages) return nullptr;
    Page* const p = &g.p[g.count];
    *p = Page{};
    p->panel = panel;
    p->key = IsKey(panel);
    p->w = WeakOf(panel);
    if (!p->w.obj) return nullptr;
    ++g.count;
    return p;
}
// ---- F: a closed page's rows ---------------------------------------------------------------------------------------
bool CloseSpreadOn() { return g.clearChildren && g.gcOff && g_mode.load(std::memory_order_relaxed) && g_closeSpread.load(std::memory_order_relaxed); }
bool Loading()  // or not known. (a menu's named freeze counts first, as in the hitch ledger: the main menu is no loading screen)
{
    int32_t named = 0, mode = 0;
    if (g_testOn) return g_test.loading && g_test.loading();
    return !ReadMenuFreeze(&named, &mode) || (mode == 1 && named == 0);
}
bool MouseDown()  // whatever Slate widget has the capture then
{
    if (g_testOn) return g_test.mouse && g_test.mouse();
    using KeyStateFn = SHORT(WINAPI*)(int);
    static const KeyStateFn state = [] {  // (the DLL does not import user32)
        const HMODULE u = GetModuleHandleW(L"user32.dll");
        return u ? reinterpret_cast<KeyStateFn>(GetProcAddress(u, "GetAsyncKeyState")) : nullptr;
    }();
    if (!state) return true;  // not known: as in the game
    for (int key : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON})
        if (state(key) & 0x8000) return true;
    return false;
}
// one shared reference more, if there is one (TSharedPtr's Pin): the counts are at +8 (shared) and +0Ch (weak)
bool TakeRef(uint8_t* ctrl)
{
    if (!ctrl) return false;
    auto* const shared = reinterpret_cast<std::atomic<int32_t>*>(ctrl + 8);
    int32_t n = shared->load(std::memory_order_relaxed);
    while (n > 0)
        if (shared->compare_exchange_weak(n, n + 1, std::memory_order_acq_rel, std::memory_order_relaxed)) return true;
    return false;
}
void DropRef(uint8_t* ctrl)
{
    using DestroyFn = void (*)(void*);
    using DeleteFn = void* (*)(void*, unsigned);
    if (reinterpret_cast<std::atomic<int32_t>*>(ctrl + 8)->fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    void** const vt = *reinterpret_cast<void***>(ctrl);
    reinterpret_cast<DestroyFn>(vt[0])(ctrl);
    if (reinterpret_cast<std::atomic<int32_t>*>(ctrl + 12)->fetch_sub(1, std::memory_order_acq_rel) == 1) reinterpret_cast<DeleteFn>(vt[1])(ctrl, 1);
}
void LetGoOne()
{
    int at = 0;
    while (at < g_held.n && !g_held.row[at].shown) ++at;
    if (at == g_held.n) at = 0;
    uint8_t* const ctrl = g_held.row[at].ctrl;
    --g_held.n;
    memmove(&g_held.row[at], &g_held.row[at + 1], sizeof g_held.row[0] * static_cast<size_t>(g_held.n - at));  // out of the list first: its Destruct is the game's script
    const uint64_t t0 = Now();
    DropRef(ctrl);
    g_held.lastUs = static_cast<int64_t>(Now() - t0);
}
void LetGoAll([[maybe_unused]] const char* why)
{
    if (!g_held.n || g_held.letting) return;
    g_held.letting = true;
    while (g_held.n) LetGoOne();
    g_held.letting = false;
    g_held.most = 0;
}
// the frame's end: some of them
void LetGoSome(int64_t work, double period)
{
    if (!g_held.n) return;
    if (!CloseSpreadOn()) return LetGoAll("switched off");
    if (Loading()) return LetGoAll("a loading screen");
    if (g_held.fresh) {  // the closing frame itself is long enough
        g_held.fresh = false;
        return;
    }
    const int least = (std::max)(2, (g_held.most + kLetGoFrames - 1) / kLetGoFrames);
    const int64_t room = work < 0 ? kLetGoUs : (period > 0 ? static_cast<int64_t>(period) - work - kMarginUs : kUncappedTotalUs - work);
    const int64_t lim = (std::min)(kLetGoUs, room);
    const uint64_t t0 = Now();
    g_held.letting = true;
    for (int n = 0; g_held.n && (n < least || static_cast<int64_t>(Now() - t0) + g_held.lastUs <= lim); ++n) LetGoOne();
    g_held.letting = false;
    if (!g_held.n) g_held.most = 0;
}
// a row that would still get a call from Slate (focus lost, mouse gone): it goes with the close, as in the game
struct RowFns {
    const uint8_t* cls = nullptr;
    uint8_t *hovered = nullptr, *anyFocus = nullptr, *focusInside = nullptr;
};
bool InUse(uint8_t* w, const RowFns& f)
{
    for (uint8_t* fn : {f.hovered, f.anyFocus, f.focusInside}) {
        alignas(16) uint8_t block[16] = {};
        Call(w, fn, block);
        if (block[0]) return true;
    }
    return false;
}
enum NotHeld : unsigned { kOff, kFilling, kPageAlive, kLetting, kLoading, kMouse, kNoNames, kNoList, kNoRows, kRowFns, kRowInUse, kFull, kNoWrapper, kNotHeldCount };
int Refuse([[maybe_unused]] NotHeld why)  // lab: named in the closing frame's lines
{
    return 0;
}
int HoldRows(uint8_t* panel, bool shown)
{
    if (g_held.letting) return Refuse(kLetting);
    if (Loading()) return Refuse(kLoading);
    if (MouseDown()) return Refuse(kMouse);
    if (!Find1(g.hovered, L"IsHovered") || !Find1(g.anyFocus, L"HasAnyUserFocus") || !Find1(g.focusInside, L"HasFocusedDescendants")) return Refuse(kNoNames);
    if (!ResolveScroll(Ptr(panel, kPanelScroll))) return Refuse(kNoList);
    const TArr slots = Val<TArr>(Ptr(panel, kPanelScroll), g.l.slots);
    if (slots.num <= 0 || slots.num > 2 * kMaxHeld) return Refuse(kNoRows);
    const uint8_t* const pContent = FindObjProp(Ptr(Ptr(slots.data, 0), kObjClass), g.n.content);
    if (!pContent) return Refuse(kNoList);
    RowFns known[4];
    int classes = 0, taken = 0;
    for (int i = slots.num - 1; i >= 0; --i) {  // the order the game takes them out in; LetGoOne keeps it
        uint8_t* const w = Ptr(Ptr(slots.data, static_cast<size_t>(i) * 8), Off(pContent));
        uint8_t* const ctrl = w ? Ptr(w, g.gcOff + 8) : nullptr;
        if (!ctrl) {
            Refuse(kNoWrapper);
            continue;
        }
        const uint8_t* const cls = Ptr(w, kObjClass);
        const RowFns* f = nullptr;
        for (int k = 0; k < classes && !f; ++k)
            if (known[k].cls == cls) f = &known[k];
        if (!f) {
            RowFns& x = known[classes < 4 ? classes++ : 3];
            x = {cls, FindFn(cls, g.hovered, 1, 1, -1), FindFn(cls, g.anyFocus, 1, 1, -1), FindFn(cls, g.focusInside, 1, 1, -1)};
            f = &x;
        }
        const bool fns = f->hovered && f->anyFocus && f->focusInside;
        if (!fns || InUse(w, *f) || g_held.n == kMaxHeld || !TakeRef(ctrl)) {
            Refuse(!fns ? kRowFns : g_held.n == kMaxHeld ? kFull : Val<int32_t>(ctrl, 8) > 0 ? kRowInUse : kNoWrapper);
            ++g_held.notTaken;
            continue;
        }
        g_held.row[g_held.n++] = {ctrl, shown};
        ++taken;
    }
    g_held.taken += static_cast<uint64_t>(taken);
    if (taken) g_held.fresh = true, g_held.most = (std::max)(g_held.most, g_held.n);
    return taken;
}
bool Dying(const uint8_t* panel)
{
    const uint8_t* const ctrl = Ptr(panel, g.gcOff + 8);
    return ctrl && Val<int32_t>(ctrl, 8, 1) == 0;
}
bool OwnPage(const uint8_t* self)  // a settings page or key list as known (not one a mod changed)
{
    const uint8_t* const cls = Ptr(self, kObjClass);
    return cls && ((cls == g.cls.obj && Live(g.cls)) || (cls == g.keyCls.obj && Live(g.keyCls)));
}
void ClearChildrenHook(void* self)
{
    uint8_t* const page = static_cast<uint8_t*>(self);
    if (page && CloseSpreadOn() && OnGt() && OwnPage(page) && (g_held.dropping || (!g.build && Dying(page)))) {
        const Page* const p = Find(page);
        [[maybe_unused]] const int n = HoldRows(page, !g_held.dropping && (!p || p->visited));
    }
    g.clearChildren(self);
}
void ClearRows(Page& p)
{
    Page* const was = g.build;
    g.build = &p;
    Call(p.panel, p.key ? g.k.clear : g.l.clear, nullptr);  // the page's own Clear: its rows out, IsPopulated false
    g.build = was;
    p.started = p.done = p.whole = false;
    p.cat = 0, p.row = -1, p.children = 0, p.rows = 0;
}
// someone else added a widget to a page we have not finished
bool DataSame(const Page& p);
bool Foreign(const Page& p) { return p.started && Populated(p.panel) && ChildCount(p.panel) > p.children && DataSame(p); }
// the rest of this page is the game's: emptied, so the game's own activation (or, once shown, its own event now) makes it whole
void GameWay(Page& p, const char* why, bool now)
{
    ++g.gameWays;
    if (g.logged++ < 40) Log("[setpages] page %d: %s: made the game's way", p.order, why);
    if (p.key) {
        if (g.keyCls.obj) Log("[setpages] the key lists are made the game's way from now on");
        g.badKey = g.keyCls.obj ? g.keyCls : g.badKey;
        g.keyCls = Weak{};
    } else if (Foreign(p) && g.cls.obj) {
        Log("[setpages] something else adds rows to the settings pages: from now on they are made the game's way");
        g.badCls = g.cls;
        g.cls = Weak{};
    }
    ClearRows(p);
    p.gameWay = true;
    if (now) {
        Page* const was = g.build;
        g.build = &p;
        Call(p.panel, p.key ? g.k.onActivated : g.l.onActivated, nullptr);
        g.build = was;
        p.done = true;
    }
}
// The same from inside a call of the game's (a key, a change, a key being bound): the game is working with one of the page's rows, so
// nothing is taken away there. The rows stay, the frame's end does it.
void GameWayLater(Page& p, const char* why)
{
    p.redo = why;
    p.gameWay = true;
}
// Clear, IsPopulated and the note of the page's data
bool Begin(Page& p)
{
    const TArr data = Val<TArr>(p.panel, g.l.data);
    const uint8_t* const scroll = Ptr(p.panel, kPanelScroll);
    if (!data.data || data.num <= 0 || data.num > kMaxCats || !ResolveScroll(scroll)) return false;
    p.data = data.data, p.cats = data.num;
    for (int c = 0; c < p.cats; ++c) {
        uint8_t* const table = Ptr(data.data, c * static_cast<size_t>(g.l.catStride) + g.l.catSettings);
        p.t[c] = Table{table, nullptr, 0};
        if (!table) continue;
        if (!ResolveTable(table)) return false;
        const TArr rows = Val<TArr>(table, g.l.tableRows);
        if (rows.num < 0 || rows.num > kMaxRows || (rows.num && !rows.data)) return false;
        p.t[c].rows = rows.data, p.t[c].num = rows.num;
    }
    ClearRows(p);
    if (ChildCount(p.panel) != 0) return false;
    SetPopulated(p.panel, true);
    p.started = true;
    p.print = SavedPrint();
    p.epoch = g.epoch;
    return true;
}
bool DataSame(const Page& p)
{
    if (p.key) {
        const TArr rows = Val<TArr>(p.t[0].table, g.k.tableRows);
        return Ptr(p.panel, g.k.table) == p.t[0].table && rows.data == p.t[0].rows && rows.num == p.t[0].num;
    }
    const TArr data = Val<TArr>(p.panel, g.l.data);
    if (data.data != p.data || data.num != p.cats) return false;
    for (int c = 0; c < p.cats; ++c) {
        uint8_t* const table = Ptr(data.data, c * static_cast<size_t>(g.l.catStride) + g.l.catSettings);
        if (table != p.t[c].table) return false;
        if (!table) continue;
        const TArr rows = Val<TArr>(table, g.l.tableRows);
        if (rows.data != p.t[c].rows || rows.num != p.t[c].num) return false;
    }
    return true;
}
// our rows are all there and nobody else's
bool Intact(const Page& p) { return Populated(p.panel) && ChildCount(p.panel) == p.children; }

// the next row's sub-type (0 for a label or a row the page will not show)
int NextSub(const Page& p)
{
    if (p.cat >= p.cats || p.row < 0 || p.row >= p.t[p.cat].num) return 0;
    const uint8_t* const r = p.t[p.cat].rows + static_cast<size_t>(p.row) * g.l.rowStride;
    if ((Val<uint8_t>(r, g.l.rowHidden) & g.l.rowHiddenMask) || !(Val<int32_t>(r, g.l.rowPlatform) & 1)) return 0;  // bit 0 = PC
    return Val<uint8_t>(r, g.l.rowSub);
}
bool Heavy(int sub) { return sub > 0 && sub < 32 && (g.heavySubs >> sub & 1); }
// ahead work ends here: a row that changed a setting when made, or the game's own HDR row (it reports a change by itself)
bool Parked(const Page& p) { return (p.cat == p.stopCat && p.row == p.stopRow) || NextSub(p) == kSubHdrGame || p.refills > kMaxRefills; }

enum StepResult { kMade, kEnd, kHeld, kFailed };

// ---- the key lists -------------------------------------------------------------------------------------------------
// an empty page and a list that Populate can be run on. False = nothing touched, the game's own activation makes the page
bool BeginKeys(Page& p)
{
    uint8_t* const table = Ptr(p.panel, g.k.table);
    if (!ResolveScroll(Ptr(p.panel, kPanelScroll)) || !ResolveKeyTable(table)) return false;
    const TArr rows = Val<TArr>(table, g.k.tableRows);
    if (!rows.data || rows.num <= 0 || rows.num > kMaxRows || rows.max < rows.num || ChildCount(p.panel) != 0 || Val<TArr>(p.panel, g.k.widgets).num != 0) return false;
    p.t[0] = Table{table, rows.data, rows.num};
    p.cats = 1;
    p.started = true;
    p.epoch = g.epoch;
    return true;
}
bool WriteBytes(uint8_t* at, const void* from, size_t n)
{
    __try {
        memcpy(at, from, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// left / right on a key list tells every row there is which of its two keys is chosen: rows made later get it from an earlier one
void CopyKeyColumn(const Page& p, int from)
{
    const TArr a = Val<TArr>(p.panel, g.k.widgets);
    const auto row = [&](int i) { return Ptr(a.data, static_cast<size_t>(i) * 8); };
    alignas(16) uint8_t v[16] = {};
    int i = 0;
    for (; i < from; ++i) {  // group labels have no such function
        uint8_t* const w = row(i);
        uint8_t* const get = FindFn(Ptr(w, kObjClass), g.kn.getIndex, 1, 4, -1);
        if (!get) continue;
        Call(w, get, v);
        break;
    }
    int32_t index = 0;
    memcpy(&index, v, 4);
    if (i == from || !index) return;
    for (i = from; i < a.num; ++i) {
        uint8_t* const w = row(i);
        uint8_t* const set = FindFn(Ptr(w, kObjClass), g.kn.setIndex, 1, 4, -1);
        if (!set) continue;
        memset(v, 0, sizeof v);
        memcpy(v, &index, 4);
        Call(w, set, v);
    }
}
// The next n rows by the page's own Populate, which sees only them (and, after the first window, does not empty the page).
// A script mod may add a row to the table when it sees Populate called. The array then says how much room there really is, so the new row
// goes over the row behind the window and the engine need not move the block (it would copy only the window's rows). The rows behind come
// back from our copy, the added one goes, and the game makes the list in one call: the mod's hook runs again, on the whole table.
StepResult KeyWindow(Page& p, int n, int64_t* us)
{
    *us = 0;
    const bool first = p.children == 0;
    if (!DataSame(p) || (first ? Populated(p.panel) : !Intact(p))) return kFailed;
    uint8_t* const header = p.t[0].table + g.k.tableRows;
    const TArr all = Val<TArr>(header, 0);
    n = (std::min)(n, all.num - p.children);
    const int widgets = Val<TArr>(p.panel, g.k.widgets).num;
    if (n <= 0 || widgets != p.children) return kFailed;
    uint8_t* const code = g.k.clearCode;
    const uint8_t stop[2] = {kExReturn, kExNothing};
    uint8_t was[2] = {};
    // Clear's script still the one the class check read (the class is alive: the page is)
    if (Ptr(g.k.clear, kStructScript) != code || !Rd(code, &was) || was[0] != kExPushFlow) return kFailed;
    const TArr part{all.data + static_cast<size_t>(p.children) * g.k.rowStride, n, all.max - p.children};
    static std::vector<uint8_t> behind;
    behind.resize(static_cast<size_t>(all.num - p.children - n) * g.k.rowStride);
    if (!WriteBytes(behind.data(), part.data + static_cast<size_t>(n) * g.k.rowStride, behind.size()) || !WriteBytes(header, &part, sizeof part)) return kFailed;
    if (!first && !WriteBytes(code, stop, 2)) {
        WriteBytes(header, &all, sizeof all);
        return kFailed;
    }
    const uint64_t t0 = Now();
    alignas(16) uint8_t block[16] = {};
    memcpy(block, &p.t[0].table, 8);
    g.build = &p;
    Call(p.panel, g.k.populate, block);
    g.build = nullptr;
    if (!first) WriteBytes(code, was, 2);
    const TArr after = Val<TArr>(header, 0);
    const bool kept = after.data == part.data && after.num == n;
    if (after.data == part.data) {
        TArr whole = all;
        if (!kept) {  // (rows taken out: those behind move up)
            const int left = (std::min)((std::max)(after.num, 0), n);
            WriteBytes(part.data + static_cast<size_t>(left) * g.k.rowStride, behind.data(), behind.size());
            whole.num -= n - left;
        }
        WriteBytes(header, &whole, sizeof whole);
    }
    if (!kept) Log("[setpages] something else changes the key lists' table while a list is made (%d rows, now %d)", n, after.num);
    ++p.windows;
    const int had = p.children;
    if (!kept || !Populated(p.panel) || ChildCount(p.panel) != had + n || Val<TArr>(p.panel, g.k.widgets).num != had + n) return kFailed;
    p.children = had + n;
    p.done = p.children == all.num;
    if (!first) CopyKeyColumn(p, had);
    const int64_t took = static_cast<int64_t>(Now() - t0);
    *us = took;
    g.keyUs = (std::max)(static_cast<double>(took) / n, g.keyUs * 0.9);
    if (took > p.longestUs) p.longestUs = took, p.longCat = 0, p.longRow = had, p.longSub = n;
    return kMade;
}

// Makes the page's next child (a label or a row), as Populate would. Rows the page does not show make nothing and are passed.
StepResult Step(Page& p, int64_t* us)
{
    alignas(16) static uint8_t block[kMaxParms + 16];
    *us = 0;
    if (!Intact(p) || !DataSame(p)) return kFailed;
    const uint64_t t0 = Now();
    for (int guard = 0; guard < 4096; ++guard) {
        if (p.cat >= p.cats) {
            p.done = true;
            *us = static_cast<int64_t>(Now() - t0);
            return kEnd;
        }
        if (!p.visited && Parked(p)) {
            *us = static_cast<int64_t>(Now() - t0);
            return kEnd;
        }
        const int cat = p.cat, row = p.row, sub = NextSub(p);
        const uint8_t* const c = p.data + static_cast<size_t>(cat) * g.l.catStride;
        g.build = &p;
        g.held = false;
        if (row < 0) {
            memset(block, 0, sizeof block);
            memcpy(block, c, g.l.catStride);
            Call(p.panel, g.l.haveAny, block);
            if (block[g.l.catStride] & 1) {
                memset(block, 0, sizeof block);
                memcpy(block, c, g.l.catStride);
                Call(p.panel, g.l.makeLabel, block);
                p.row = 0;
            } else {
                ++p.cat;
            }
        } else if (row >= p.t[cat].num) {
            ++p.cat, p.row = -1;
        } else {
            memset(block, 0, sizeof block);
            memcpy(block, p.t[cat].rows + static_cast<size_t>(row) * g.l.rowStride, g.l.rowStride);
            Call(p.panel, g.l.makeRow, block);
            ++p.row;
        }
        g.build = nullptr;
        if (g.held) {  // the page is emptied and filled again only up to this row
            g.held = false;
            ClearRows(p);
            p.stopCat = cat, p.stopRow = row;
            *us = static_cast<int64_t>(Now() - t0);
            return kHeld;
        }
        const int now = ChildCount(p.panel);
        if (now == p.children) continue;
        if (now != p.children + 1 || !Populated(p.panel)) return kFailed;
        p.children = now;
        const int64_t took = static_cast<int64_t>(Now() - t0);
        *us = took;
        if (took > p.longestUs) p.longestUs = took, p.longCat = cat, p.longRow = row, p.longSub = sub;
        if (Heavy(sub)) g.heavyUs = (std::max)(static_cast<double>(took), g.heavyUs * 0.9);
        else if (took > kHeavyRowUs) {  // one slow row says nothing about the next: only a kind of row is remembered as slow
            if (sub > 0 && sub < 32) g.heavySubs |= 1u << sub;
        } else g.lightUs = (std::max)(static_cast<double>(took), g.lightUs);
        return kMade;
    }
    return kFailed;
}
void SetBar(Page& p)
{
    uint8_t* const scroll = Ptr(p.panel, kPanelScroll);
    if (Val<uint8_t>(scroll, g.l.bar) != 1) return;  // Collapsed: Hidden from now on, as Populate ends
    uint8_t v[16] = {2};
    Call(scroll, g.l.setBar, v);
}
void NoteValues(Page& p)
{
    p.rows = RowValues(p.panel, p.value);
}
bool Finish(Page& p, int* made)
{
    int64_t us = 0;
    if (p.key && !p.done) {
        const int had = p.children;
        if (KeyWindow(p, p.t[0].num - had, &us) == kFailed) return false;
        *made += p.children - had;
    }
    while (!p.done) {
        const StepResult r = Step(p, &us);
        if (r == kFailed) return false;
        if (r == kMade) ++*made;
    }
    return true;
}
// a page made ahead, at its first show: is it what the game would make now?
const char* StaleWhy(const Page& p)
{
    if (!Intact(p)) return "its rows changed";
    if (!DataSame(p)) return "its table changed";
    if (p.epoch != g.epoch) return "a setting changed";
    if (!p.print || SavedPrint() != p.print) return "a saved option changed";
    static float now[kMaxRows];
    const int n = RowValues(p.panel, now);
    if (n != p.rows || n < 0) return "its number of rows changed";
    for (int i = 0; i < n; ++i)
        if (!(std::fabs(now[i] - p.value[i]) <= 1e-5f * (std::max)(1.f, std::fabs(now[i])))) return "a row's value changed";
    return nullptr;
}

// ---- the menu around the pages -------------------------------------------------------------------------------------
// the page switcher's UWidgetSwitcher a page sits in, through the page's slot
uint8_t* SwitcherOf(const uint8_t* panel)
{
    const uint8_t* const pSlot = FindObjProp(Ptr(panel, kObjClass), g.n.slot);
    const uint8_t* const slot = pSlot ? Ptr(panel, Off(pSlot)) : nullptr;
    const uint8_t* const pParent = FindObjProp(Ptr(slot, kObjClass), g.n.parent);
    return pParent ? Ptr(slot, Off(pParent)) : nullptr;
}
// The menu a page belongs to (FindMenu). Not over the page's own Outer: a widget created for a player belongs to the game instance (UE 5.3
// UUserWidget::CreateWidgetInstance). The switcher was placed in the designer: its Outers are the page switcher's widget tree, the
// page switcher, the menu's widget tree, the menu.
bool NoteMenu(uint8_t* o)
{
    const uint8_t* const cls = Ptr(o, kObjClass);
    const uint8_t* const lock = FindProp(cls, g.n.locked, g.n.boolProp);
    const uint8_t* const mod = lock ? FindProp(cls, g.n.modified, g.n.arrayProp, 0x10) : nullptr;
    if (!mod) return false;
    g.menu = WeakOf(o);
    g.menuLocked = Off(lock) + Val<uint8_t>(lock, kBoolByteOffset);
    g.menuLockedMask = Val<uint8_t>(lock, kBoolFieldMask);
    g.menuModified = Off(mod);
    return true;
}
void FindMenu(uint8_t* panel)
{
    uint8_t* o = SwitcherOf(panel);
    for (int i = 0; o && i < 12; ++i, o = Ptr(o, kObjOuter))
        if (NoteMenu(o)) return;
    if (!g.menuSaid) g.menuSaid = true, Log("[setpages] the settings menu around a page was not found: no page is made ahead");
    g.menu = Weak{};
}
bool MenuOpen() { return Live(g.menu) && Val<uint8_t>(g.menu.obj, kActive) != 0; }
bool MenuLocked() { return (Val<uint8_t>(g.menu.obj, g.menuLocked) & g.menuLockedMask) != 0; }
// a page is given back: empty if the player has not seen it, so the game fills it should it ever be shown. `hold`: its rows go later (F)
void Drop(int i, bool hold = false)
{
    Page& p = g.p[i];
    if (!p.visited && p.started && Live(p.w)) {
        g_held.dropping = hold;
        ClearRows(p);
        g_held.dropping = false;
    }
    Forget(i);
}
// the other tabs' panels: what the switcher of the shown page holds, or that of the menu when it opened on a page of another kind
void Discover()
{
    g.discover = false;
    const Page* const s = Find(g.shown);
    const uint8_t* const parent = s ? SwitcherOf(s->panel) : Live(g.switcher) ? static_cast<uint8_t*>(g.switcher.obj) : nullptr;
    if (!parent) return;
    const uint8_t* const pSlots = FindProp(Ptr(parent, kObjClass), g.n.slots, g.n.arrayProp, 0x10);
    const TArr slots = pSlots ? Val<TArr>(parent, Off(pSlots)) : TArr{};
    if (slots.num <= 0 || slots.num > 64) return;
    const uint8_t* const pContent = FindObjProp(Ptr(Ptr(slots.data, 0), kObjClass), g.n.content);
    if (!pContent) return;
    const auto content = [&](int i) { return Ptr(Ptr(slots.data, static_cast<size_t>(i) * 8), Off(pContent)); };
    for (int k = g.count - 1; k >= 0; --k) {  // pages of a menu closed before: nobody will open them
        Page& p = g.p[k];
        bool here = p.visited && p.started && !p.done;
        for (int i = 0; i < slots.num && !here; ++i) here = content(i) == p.panel;
        if (!here) Drop(k);
    }
    for (int i = 0; i < slots.num; ++i) {
        uint8_t* const w = content(i);
        if (!w) continue;
        Page* p = Find(w);
        if (!p && ResolveClass(Ptr(w, kObjClass)) && !Populated(w)) p = Track(w);  // settings pages only: key lists wait for their visit
        if (p) p->order = i;
    }
}
bool IsMenu(const uint8_t* cls) { return Find1(g.menuName, L"WBP_Modern_SettingsMenu_C") && NameOf(cls) == g.menuName && MakeNames(); }
// The settings menu was activated and has made its pages: the work ahead starts from it, whatever page it opened on. If one of these is
// not as known, the first settings page or key list shown starts it (StartShown).
void MenuShown(uint8_t* menu)
{
    g.openEdge = true;
    if (!Find1(g.pageSwitcher, L"PageSwitcher") || !Find1(g.getSwitcher, L"GetSwitcher")) return;
    const uint8_t* const prop = FindObjProp(Ptr(menu, kObjClass), g.pageSwitcher);
    uint8_t* const pages = prop ? Ptr(menu, Off(prop)) : nullptr;
    uint8_t* const get = FindFn(Ptr(pages, kObjClass), g.getSwitcher, 1, 8, -1);
    if (!get || !NoteMenu(menu)) return;
    alignas(16) uint8_t block[16] = {};
    Call(pages, get, block);
    uint8_t* sw = nullptr;
    memcpy(&sw, block, 8);
    if (!sw) return;
    g.switcher = WeakOf(sw);
    if (const Page* const s = Find(g.shown); s && SwitcherOf(s->panel) != sw) g.shown = nullptr;  // of a menu closed before
    Discover();
}
Page* PickAhead(uint32_t skip)
{
    const Page* const s = Find(g.shown);
    const int at = s ? s->order : 0;
    Page* best = nullptr;
    int bestKey = 0;
    for (int i = 0; i < g.count; ++i) {
        Page& p = g.p[i];
        if (p.visited || p.done || p.gameWay || (skip >> i & 1) || !Live(p.w)) continue;
        if (p.started && p.epoch != g.epoch) continue;
        if (p.started && Parked(p)) continue;
        if (p.refills > kMaxRefills) continue;
        if (!s && p.children >= kFirst) continue;  // no settings or key page opened yet: the closing would take the rest down unseen
        const int d = p.order - at;
        const int key = (p.children >= kFirst ? 1000 : 0) + (d > 0 ? 2 * d - 1 : -2 * d);  // +1, -1, +2, -2; screenfuls first
        if (!best || key < bestKey) best = &p, bestKey = key;
    }
    return best;
}

// ---- hook A: a page's activation -----------------------------------------------------------------------------------

void StartShown(uint8_t* panel)
{
    const uint64_t t0 = Now();
    Page* p = Find(panel);
    if (p && p->started && !p->visited) {
        const char* const why = StaleWhy(*p);
        p->checkUs = static_cast<int64_t>(Now() - t0);
        if (why) {
            ++g.refilled;
            if (g.logged++ < 40) Log("[setpages] page %d made ahead (%d rows) is made again at its first show: %s", p->order, p->children, why);
            ClearRows(*p);
            p->ahead = 0;
        }
    }
    if (!p && !(p = Track(panel))) return;
    p->visited = true;
    g.shown = panel;
    g.discover = true;
    FindMenu(panel);
    if (p->gameWay) return;
    int64_t us = 0;
    if (p->key) {
        if (!BeginKeys(*p)) {
            p->gameWay = true;
            Log("[setpages] key list: its table or its page is not as known: made the game's way");
            return;
        }
        ++g.pages;
        p->shownUs = t0;
        p->clickEdge = true;
        if (KeyWindow(*p, kFirstKeys, &us) == kFailed) return GameWay(*p, "a key list could not be made in parts", false);
        p->click += p->children, g.rowsClick += p->children;
        p->clickUs = static_cast<int64_t>(Now() - t0);
        return;
    }
    ++g.pages;
    p->shownUs = t0;
    p->clickEdge = true;
    if (!p->started && !Begin(*p)) return GameWay(*p, "its data is not as known", false);
    while ((p->children < kFirst || p->whole) && !p->done) {
        const StepResult r = Step(*p, &us);
        if (r == kFailed) return GameWay(*p, "a row could not be made", false);
        if (r == kMade) ++p->click, ++g.rowsClick;
    }
    SetBar(*p);
    p->clickUs = static_cast<int64_t>(Now() - t0);
}

Page* Unfinished(const void* self)  // an opened page whose rows are not all there yet
{
    if (!g.count || g.build || !OnGt()) return nullptr;
    Page* const p = Find(self);
    return p && p->visited && p->started && !p->done && !p->gameWay ? p : nullptr;
}

void ActivatedHook(void* self)
{
    if (g_held.n && self && OnGt() && Val<uint8_t>(self, kActive)) {  // no old row beside the new ones
        const uint8_t* const cls = Ptr(self, kObjClass);
        if (cls && (OwnPage(static_cast<uint8_t*>(self)) || NameOf(cls) == g.n.panel || (g.kn.panel.valid() && NameOf(cls) == g.kn.panel) || IsMenu(cls)))
            LetGoAll("a settings page opens");
    }
    if (self && !g.build && OnGt() && Val<uint8_t>(self, kActive)) {
        uint8_t* const cls = Ptr(self, kObjClass);
        const int mode = g_mode.load(std::memory_order_relaxed);
        const bool ours = cls && (mode || g.count) && (ResolveClass(cls) || ResolveKeyClass(cls));
        Page* const p = Find(self);
        if (p && !p->visited && (!mode || !ours)) {  // made ahead, then switched off (or the class refused): the game makes it
            Drop(static_cast<int>(p - g.p));
        } else if (ours) {
            if (mode && (p ? !p->visited : !Populated(static_cast<uint8_t*>(self)))) {
                StartShown(static_cast<uint8_t*>(self));
            } else if (mode && p && !Populated(static_cast<uint8_t*>(self)) && !p->gameWay) {  // emptied and shown again
                Forget(static_cast<int>(p - g.p));
                StartShown(static_cast<uint8_t*>(self));
            } else if (p) {
                g.shown = p->panel;
                g.discover = true;
            }
        }
        else if (cls && mode && IsMenu(cls)) {  // the settings menu itself: its activation makes the pages and shows the first one
            g.activated(self);
            if (Val<uint8_t>(self, kActive)) MenuShown(static_cast<uint8_t*>(self));
            return;
        }
    }
    g.activated(self);
    if (Page* const p = Unfinished(self); p && Foreign(*p)) GameWay(*p, "something else added a row", true);
}

// ---- hook B: the row searches --------------------------------------------------------------------------------------
bool FinishForNav(Page& p)
{
    ++g.finishes;
    int made = 0;
    const bool ok = Finish(p, &made);
    p.after += made, g.rowsAfter += made;
    if (!ok) GameWayLater(p, "a row could not be made");
    return true;
}
bool NextFrom(void* self, int32_t* out, const uint8_t* from)
{
    bool ok = g.next(self, out);
    Page* const p = Unfinished(self);
    if (!p || !out) return ok;
    const int32_t cur = Val<int32_t>(self, kPanelFocus);
    if ((!ok || *out <= cur) && FinishForNav(*p)) ok = g.next(self, out);
    if (from == g.focus + kFocusNext + 5) g.nextDist = ok ? *out - cur : 1 << 20;
    return ok;
}
bool PrevFrom(void* self, int32_t* out, const uint8_t* from)
{
    bool ok = g.prev(self, out);
    Page* const p = Unfinished(self);
    if (!p || !out) return ok;
    const int32_t cur = Val<int32_t>(self, kPanelFocus);
    // the focus step takes the nearer of the two and "next" on a tie: with "next" one row away the answer here does not matter
    const bool matters = from == g.focus + kFocusPrev + 5 ? g.nextDist > 1 : !ok || *out >= cur;
    if (matters && FinishForNav(*p)) ok = g.prev(self, out);
    return ok;
}
__declspec(noinline) bool NextHook(void* self, int32_t* out) { return NextFrom(self, out, static_cast<const uint8_t*>(_ReturnAddress())); }
__declspec(noinline) bool PrevHook(void* self, int32_t* out) { return PrevFrom(self, out, static_cast<const uint8_t*>(_ReturnAddress())); }

// ---- hooks C and D: the command setter, a row's new value ----------------------------------------------------------
// the player changes a setting while an opened page is unfinished: its other rows must be there to follow (Reset All goes over the
// page's row list, whose length its loop reads again at every row; a preset's broadcasts reach the rows there are)
void FinishForChange()
{
    for (int i = 0; i < g.count; ++i)
        if (Page* const p = Unfinished(g.p[i].panel)) FinishForNav(*p);
}
void ApplyHook(void* row, float value, bool notify, bool init)
{
    if (!init) FinishForChange();
    g.apply(row, value, notify, init);
}
// a row begins to wait for a key; a key row goes back to its default (one row, or every row by Reset All, whose loop reads the page's
// list again at each row): all opened pages are finished first, so all rows take part and none comes later with the saved keys
uint64_t ListenHook(void* subsystem, void* widget, void* selector)
{
    if (OnGt()) LetGoAll("a row waits for a key");
    FinishForChange();
    return g.listen(subsystem, widget, selector);
}
uint64_t RevertHook(void* row, bool save)
{
    if (OnGt()) LetGoAll("a key goes back to its default");
    FinishForChange();
    return g.revert(row, save);
}
bool SameText(const FStr& a, const FStr& b)
{
    const wchar_t *const x = a.data && a.num > 0 ? a.data : L"", *const y = b.data && b.num > 0 ? b.data : L"";
    return wcscmp(x, y) == 0;
}
// the variable's value as text ("0.500000") against the command's ("0.5"): the same text, or the same number
bool SameValue(const FStr& a, const FStr& b)
{
    if (SameText(a, b)) return true;
    if (!a.data || !b.data || a.num < 2 || b.num < 2) return false;
    wchar_t *ea = nullptr, *eb = nullptr;
    const double x = wcstod(a.data, &ea), y = wcstod(b.data, &eb);
    if (ea == a.data || eb == b.data || *ea || *eb || !std::isfinite(x) || !std::isfinite(y)) return false;
    return std::fabs(x - y) <= 1e-5 * (std::max)(1.0, std::fabs(y));
}
bool SetterHook(const CmdPair* pair, bool force)
{
    if (!pair || !OnGt()) return g.setter(pair, force);
    LetGoAll("a setting is sent");
    constexpr bool probe = false;
    if (!g.count && !probe) return g.setter(pair, force);
    FinishForChange();  // nothing while one of our rows is being made
    FStr live{};
    g.getCommand(&live, pair);
    const bool same = SameValue(live, pair->value);
    Page* const p = g.build;
    if (p && !p->visited && (!same || force)) {
        g.held = true;
        ++g.heldCount;
        if (g.heldLogs++ < 12)
            Log("[setpages] page %d, category %d, row %d wants to set %.60ls to %.40ls (now %.40ls): not before the page is opened; its rows are made ahead up to there",
                p->order, p->cat, p->row, pair->name.data ? pair->name.data : L"", pair->value.data ? pair->value.data : L"", live.data ? live.data : L"");
        if (live.data) g.free(live.data);
        return true;  // "already so": the row goes no further with it
    }
    // a real change while pages wait: they are made again (the language command has no variable: only the player's own counts)
    if (!same && !(p && pair->name.data && wcsncmp(pair->name.data, L"culture=", 8) == 0)) ++g.epoch, g.changeUs = Now();
    // A row of the opened page changes a setting while it is made. A later row may change it back (the game's "Quality Level" row does
    // that with "Custom"): in the game both happen in one frame, so the rest of the page comes in this frame too. By number, not by
    // text ("10" is "10.00"); a command without a variable (the language) says nothing about a change.
    if (p && !same && live.num > 1 && !p->whole) {
        p->whole = true;
        if (g.wholeLogs++ < 12)
            Log("[setpages] page %d, category %d, row %d changes %.60ls from %.40ls to %.40ls while it is made: the page is finished in this frame, as the game does",
                p->order, p->cat, p->row, pair->name.data ? pair->name.data : L"", live.data ? live.data : L"", pair->value.data ? pair->value.data : L"");
    }
    if (live.data) g.free(live.data);
    return g.setter(pair, force);
}

// ---- the frame's end -----------------------------------------------------------------------------------------------
// the rest of a page the player opened: at least kMinRowsAFrame rows, more while the frame has room, fewer when it is long already;
// all of it once a row has changed a setting (Page::whole)
int64_t StepVisited(Page& p, int64_t work, double period)
{
    const int64_t room = work < 0 ? 0 : period > 0 ? static_cast<int64_t>(period) - work - kMarginUs : kUncappedTotalUs - work;
    const bool busy = work > kBusyUs;
    const int least = busy ? kMinRowsBusy : kMinRowsAFrame;
    const int64_t lim = (std::min)(kRestMaxUs, (std::max)(busy ? kLateUs - work : kRestUs, room));
    int64_t spent = 0;
    if (p.key) {  // one call per frame: it cannot be stopped half way
        const int had = p.children;
        const StepResult r = KeyWindow(p, (std::max)(least, static_cast<int>(static_cast<double>(lim) / (1.25 * g.keyUs))), &spent);
        if (r != kFailed) p.after += p.children - had, g.rowsAfter += p.children - had;
        else if (!Populated(p.panel)) p.gameWay = p.done = true;  // the menu was closed: emptied by the game
        else if (Listening(p.panel)) GameWayLater(p, "a key list could not be made in parts");
        else GameWay(p, "a key list could not be made in parts", true);
        return spent;
    }
    for (int n = 0; !p.done; ++n) {
        const bool heavy = Heavy(NextSub(p));
        if (!p.whole && n > 0 && heavy) break;
        if (!p.whole && n >= least && spent + static_cast<int64_t>(1.25 * g.lightUs) > lim) break;
        int64_t us = 0;
        const StepResult r = Step(p, &us);
        spent += us;
        if (r == kFailed) {
            if (!Populated(p.panel)) {  // the menu was closed: emptied by the game
                p.gameWay = p.done = true;
                break;
            }
            GameWay(p, "its rows or table changed", true);
            break;
        }
        if (r == kMade) ++p.after, ++g.rowsAfter;
        if (heavy && !p.whole) break;
    }
    return spent;
}
}  // namespace

// may a row of `est` us be made ahead now? (work: the frame so far, spent: of it ours, period 0 = no cap)
bool SettingsPagesFits(int64_t work, int64_t spent, double period, double est, bool heavy)
{
    const int64_t e = static_cast<int64_t>(est);
    if (heavy) return spent == 0 && (work < 0 || work + e <= static_cast<int64_t>((std::max)(period, 16667.0)) + kHeavyOverUs);
    if (work < 0) return spent + e <= kUncappedMaxUs;
    if (period > 0) return work + spent + e <= static_cast<int64_t>(period) - kMarginUs && spent + e <= kAheadMaxUs;
    return work + spent + e <= kUncappedTotalUs && spent + e <= kUncappedMaxUs;
}

namespace {
int64_t StepAhead(int64_t work, double period)
{
    int64_t spent = 0;
    uint32_t skip = 0;
    for (int guard = 0; guard < 64; ++guard) {
        Page* const p = PickAhead(skip);
        if (!p) break;
        const uint32_t bit = 1u << (p - g.p);
        const bool heavy = p->started && Heavy(NextSub(*p));
        // a display row that found no room for kHeavyWaits frames may make one frame of at most kLateUs: better than in the click
        const bool late = heavy && spent == 0 && p->waits >= kHeavyWaits && work + static_cast<int64_t>(1.25 * g.heavyUs) <= kLateUs;
        if (!late && !SettingsPagesFits(work, spent, period, 1.25 * (heavy ? g.heavyUs : g.lightUs), heavy)) {
            if (!heavy) break;
            ++p->waits;
            skip |= bit;  // a display row waits for a calmer frame; the other pages go on
            continue;
        }
        if (!p->started) {
            const uint64_t t0 = Now();
            if (Populated(p->panel) || !Begin(*p)) {
                if (!Populated(p->panel)) GameWay(*p, "its data is not as known", false);
                else p->gameWay = true;
                continue;
            }
            spent += static_cast<int64_t>(Now() - t0);
        }
        int64_t us = 0;
        const StepResult r = Step(*p, &us);
        spent += us;
        if (r == kFailed) {
            if (!Populated(p->panel)) p->gameWay = true;  // emptied by the game (closed)
            else {
                ClearRows(*p);
                ++p->refills;
            }
            continue;
        }
        if (r == kHeld) break;
        if (r == kMade) ++p->ahead, ++g.rowsAhead;
        if (r == kMade && p->children == 1) SetBar(*p);
        NoteValues(*p);
        if (heavy) break;
    }
    return spent;
}

void LogPage(Page& p)
{
    if (!p.visited || p.logged || p.clickEdge || !(p.done || p.gameWay)) return;
    p.logged = true;
}


int64_t Edge()
{
    const int mode = g_mode.load(std::memory_order_relaxed);
    ++g.edges;
    const int64_t work = WorkUs();
    const double period = PeriodUs();
    g.lightUs = (std::max)(1000.0, g.lightUs * 0.98);
    bool click = g.openEdge;
    g.openEdge = false;
    for (int i = g.count - 1; i >= 0; --i) {
        Page& p = g.p[i];
        if (!Live(p.w) || (p.started && !Populated(p.panel) && !p.gameWay)) {  // closed: the panel's own Destruct emptied it
            Forget(i);
            continue;
        }
        if (p.redo) {
            if (!Populated(p.panel)) p.redo = nullptr;  // closed meanwhile
            else if (!p.key || !Listening(p.panel)) {
                const char* const why = p.redo;
                p.redo = nullptr;
                GameWay(p, why, true);
            }
        }
        if (p.clickEdge) p.clickEdge = false, p.frameUs = work, click = true;
        else {
            if (p.visited && !p.logged) p.frameMaxUs = (std::max)(p.frameMaxUs, work);  // (the frame its last rows came in)
            LogPage(p);
        }
    }
    if (!g.count) return 0;
    if (!mode) {  // switched off: what the player sees is finished now, what he has not seen is given back
        int64_t spent = 0;
        const uint64_t t0 = Now();
        for (int i = g.count - 1; i >= 0; --i) {
            Page& p = g.p[i];
            int made = 0;
            if (p.redo) continue;  // a key is being bound: later
            if (p.visited && !p.done && !p.gameWay && !Finish(p, &made)) GameWay(p, "a row could not be made", true);
            else if (!p.visited && p.started) ClearRows(p);
            Forget(i);
        }
        spent = static_cast<int64_t>(Now() - t0);
        return spent;
    }
    if (click) return 0;  // the click's own frame: its rows are made
    int64_t spent = 0;
    if (Page* const s = Find(g.shown); s && s->visited && s->started && !s->done && !s->gameWay) return StepVisited(*s, work, period);
    for (int i = 0; i < g.count; ++i)
        if (Page& p = g.p[i]; p.visited && p.started && !p.done && !p.gameWay) return StepVisited(p, work, period);
    const bool open = MenuOpen();
    if (open && g.discover && !MenuLocked()) Discover();  // (also makes the settings pages' class known when a key list was shown first)
    if (!open || !g.cls.obj) {  // closed (or the class refused): what was made ahead is given back, one filled page a frame
        if (!open) g.discover = true;
        for (int i = g.count - 1; i >= 0; --i) {
            if (g.p[i].visited) continue;
            const bool filled = g.p[i].started, hold = filled && !open && CloseSpreadOn();
            if (hold) {  // (F) its rows after those of the pages before it, in a frame with room: the player may be opening another menu page now
                const int64_t room = work < 0 ? kDropRoomUs : (period > 0 ? static_cast<int64_t>(period) - kMarginUs : kUncappedTotalUs) - work;
                if (g_held.n || ((room < kDropRoomUs || MouseDown()) && ++g.dropWaits < kDropWaits)) break;
                g.dropWaits = 0;
            }
            Drop(i, hold);
            if (filled) break;
        }
        return 0;
    }
    if (MenuLocked()) return 0;
    const uint64_t now = Now();
    // pages made ahead that no longer are what a fresh one would be: emptied and filled again once the player rests
    if (now - g.changeUs >= kQuietUs) {
        const uint64_t print = g.edges % 32 == 0 ? SavedPrint() : 0;
        for (int i = 0; i < g.count; ++i) {
            Page& p = g.p[i];
            if (p.visited || !p.started || p.gameWay || (p.epoch == g.epoch && (!print || print == p.print))) continue;
            const uint64_t t0 = Now();
            ClearRows(p);
            ++p.refills;
            ++g.refilled;
            p.ahead = 0;
            p.stopCat = p.stopRow = -1;
            return static_cast<int64_t>(Now() - t0);  // one page a frame
        }
    }
    spent += StepAhead(work, period);
    return spent;
}

void BuildSlot(uint8_t* fn, size_t n, void* hook, uint8_t* slot)
{
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    uint8_t* const resume = fn + n;
    memcpy(slot, fn, n);
    memcpy(slot + n, jmpAbs, 6);
    memcpy(slot + n + 6, &resume, 8);
    memcpy(slot + 64, jmpAbs, 6);
    memcpy(slot + 64 + 6, &hook, 8);
}
}  // namespace

uint64_t SettingsPagesFrameEdge()
{
    if (!g.installed || (!g.count && !g_held.n) || g.build) return 0;
    const uint64_t t0 = Now();
    LetGoSome(WorkUs(), PeriodUs());  // first, and with no page tracked too: that is the state right after a close
    if (g.count) Edge();
    return Now() - t0;
}

const char* SettingsPagesDiscover(const GameModule& game, SettingsPagesInfo* out)
{
    SettingsPagesInfo i{};
    const auto one = [&](const char* pattern) -> uint8_t* {
        const auto m = FindAll(game.text, ParsePattern(pattern));
        return m.size() == 1 ? m[0] : nullptr;
    };
    if (!(i.activated = one(kActivated))) return "UCommonActivatableWidget::NativeOnActivated";
    if (!(i.focus = one(kFocusStep))) return "the settings page's focus step";
    i.next = RipTarget(i.focus + kFocusNext, 1, 5);
    i.prev = RipTarget(i.focus + kFocusPrev, 1, 5);
    for (uint8_t* f : {i.next, i.prev})
        if (!game.text.Contains(f) || !MatchesAt(f, ParsePattern(kNavEntry))) return "the next / previous row search";
    if (i.next == i.prev) return "the next / previous row search";
    if (!(i.setRow = one(kSetRow))) return "UVModernSettingWidget::SetSettingRow";
    i.instance = RipTarget(i.setRow + kSetRowInstance, 1, 5);
    uint8_t* const saved = RipTarget(i.setRow + kSetRowSaved, 1, 5);
    if (!game.text.Contains(i.instance) || !game.text.Contains(saved) || !MatchesAt(saved, ParsePattern(kSavedGetter))) return "the saved options";
    memcpy(&i.savedOff, saved + 3, 4);
    if (i.savedOff != 0x1C8) return "the saved options' place";
    i.apply = RipTarget(i.setRow + kSetRowApply, 1, 5);
    if (uint8_t* const behind = QualityCustomBehind(i.apply)) i.apply = behind;  // QualityCustomFix is in that call: the game's function behind it
    if (i.setRow[kSetRowApply] != 0xE8 || !game.text.Contains(i.apply) || !MatchesAt(i.apply, ParsePattern(kApplyEntry))) return "ApplyNewValue";
    if (!(i.value = one(kRowValue))) return "a row's current value";
    i.setter = one(kSetterEntry);
    if (!i.setter || i.setter[kSetterGet] != 0xE8 || !MatchesAt(i.setter + kSetterFree, ParsePattern(kSetterFreeSite)))
        return "Altar's command setter";
    i.getCommand = RipTarget(i.setter + kSetterGet, 1, 5);
    i.free = RipTarget(i.setter + kSetterFree + 8, 1, 5);
    if (!game.text.Contains(i.getCommand) || !MatchesAt(i.getCommand, ParsePattern(kGetCommand))) return "GetCommandValue";
    if (!game.text.Contains(i.free) || !MatchesAt(i.free, ParsePattern(kFreeEntry))) return "FMemory::Free";
    // the key lists' two; without them only those lists stay the game's way
    i.listen = one(kListenEntry), i.revert = one(kRevertEntry);
    if (i.revert && RipTarget(i.revert + kRevertInstance, 1, 5) != i.instance) i.revert = nullptr;
    // the closing pages' rows; without them only the closing stays the game's way
    i.clearChildren = one(kClearChildren);
    if (uint8_t* const c = one(kGetCached)) {
        int32_t a = 0, b = 0;
        memcpy(&a, c + 9, 4), memcpy(&b, c + 29, 4);
        if (a >= 0x40 && a <= 0x400 && b == a + 8) i.gcOff = static_cast<uint32_t>(a);
    }
    if (out) *out = i;
    return nullptr;
}

// F, on its own: if it does not work out, only the closing stays the game's way
static void InstallClearChildren(const SettingsPagesInfo& i)
{
    if (!i.clearChildren || !i.gcOff) {
        Log("[setpages] %s not found by its pattern: closing the menu stays the game's way", i.gcOff ? "the page's ClearChildren" : "UWidget::GetCachedWidget");
        return;
    }
    uint8_t* const slot = AllocNearGame(96);
    if (!slot) return Log("[setpages] no trampoline memory: closing the menu stays the game's way");
    BuildSlot(i.clearChildren, kStolenClear, reinterpret_cast<void*>(&ClearChildrenHook), slot);
    const int64_t rel = (slot + 64) - (i.clearChildren + 5);
    const int32_t rel32 = static_cast<int32_t>(rel);
    DWORD old;
    VirtualProtect(slot, 96, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), slot, 96);
    g.clearChildren = reinterpret_cast<ClearChildrenFn>(slot);
    g.gcOff = i.gcOff;
    uint8_t code[kStolenClear] = {0xE9, 0, 0, 0, 0, 0x90};
    memcpy(code + 1, &rel32, 4);
    memcpy(g_clearWas, i.clearChildren, kStolenClear);
    if (rel != rel32 || !WriteCode(i.clearChildren, code)) {
        g.clearChildren = nullptr;
        Log("[setpages] the page's ClearChildren could not be hooked: closing the menu stays the game's way");
        return;
    }
    g_clearSite = i.clearChildren;
    Log("[setpages] ... and for closing: a page's ClearChildren exe+0x%llX, UWidget::MyGCWidget +0x%X", static_cast<unsigned long long>(i.clearChildren - Game().base), i.gcOff);
}

bool InstallSettingsPages(bool beforeGameCode)
{
    if (!beforeGameCode) {
        Log("[setpages] SettingsPagesSpread needs the start-up install and NpcCreationPacing (its frame end): not installed");
        return false;
    }
    const GameModule& game = Game();
    SettingsPagesInfo i{};
    if (const char* why = SettingsPagesDiscover(game, &i)) {
        Log("[setpages] SettingsPagesSpread: %s not found by its pattern: not installed", why);
        return false;
    }
    g.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    g.objArray = FindObjectArrayFromDtor();
    g.processEvent = reinterpret_cast<ProcessEventFn>(FindProcessEvent());
    if (!g.fname || !g.objArray || !g.processEvent) {
        Log("[setpages] SettingsPagesSpread: FName %s, GUObjectArray %s, ProcessEvent %s: not installed", g.fname ? "found" : "NOT found",
            g.objArray ? "found" : "NOT found", g.processEvent ? "found" : "NOT found");
        return false;
    }
    constexpr int kMaxHooks = 7;
    const int kHooks = i.listen && i.revert ? 7 : 5;
    if (kHooks == 5)
        Log("[setpages] %s not found by its pattern: the key lists (Keyboard & Mouse, Controller) are made the game's way",
            i.listen ? "RevertBindingToDefault" : "RegisterListeningWidget");
    struct { uint8_t* fn; size_t n; void* hook; } h[kMaxHooks] = {
        {i.activated, kStolenActivated, reinterpret_cast<void*>(&ActivatedHook)},
        {i.next, kStolenNav, reinterpret_cast<void*>(&NextHook)},
        {i.prev, kStolenNav, reinterpret_cast<void*>(&PrevHook)},
        {i.setter, kStolenSetter, reinterpret_cast<void*>(&SetterHook)},
        {i.apply, kStolenApply, reinterpret_cast<void*>(&ApplyHook)},
        {i.listen, kStolenListen, reinterpret_cast<void*>(&ListenHook)},
        {i.revert, kStolenRevert, reinterpret_cast<void*>(&RevertHook)},
    };
    uint8_t* const region = AllocNearGame(kHooks * 96);
    if (!region) {
        Log("[setpages] SettingsPagesSpread: no trampoline memory: not installed");
        return false;
    }
    for (int k = 0; k < kHooks; ++k) {
        BuildSlot(h[k].fn, h[k].n, h[k].hook, region + k * 96);
        const int64_t rel = (region + k * 96 + 64) - (h[k].fn + 5);
        if (rel != static_cast<int32_t>(rel)) {
            Log("[setpages] SettingsPagesSpread: the trampoline is out of jump range: not installed");
            return false;
        }
    }
    DWORD old;
    VirtualProtect(region, kHooks * 96, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, kHooks * 96);
    g.activated = reinterpret_cast<ActivatedFn>(region);
    g.next = reinterpret_cast<NavFn>(region + 96);
    g.prev = reinterpret_cast<NavFn>(region + 2 * 96);
    g.setter = reinterpret_cast<SetterFn>(region + 3 * 96);
    g.apply = reinterpret_cast<ApplyFn>(region + 4 * 96);
    if (kHooks == 7) g.listen = reinterpret_cast<ListenFn>(region + 5 * 96), g.revert = reinterpret_cast<RevertFn>(region + 6 * 96);
    g.getCommand = reinterpret_cast<GetCommandFn>(i.getCommand);
    g.free = reinterpret_cast<FreeFn>(i.free);
    g.value = reinterpret_cast<ValueFn>(i.value);
    g.instance = reinterpret_cast<InstanceFn>(i.instance);
    g.savedOff = i.savedOff;
    g.focus = i.focus;
    uint8_t orig[kMaxHooks][8];
    for (int k = 0; k < kHooks; ++k) {
        memcpy(orig[k], h[k].fn, h[k].n);
        uint8_t code[8];
        memset(code, 0x90, sizeof code);
        code[0] = 0xE9;
        const int32_t rel = static_cast<int32_t>((region + k * 96 + 64) - (h[k].fn + 5));
        memcpy(code + 1, &rel, 4);
        if (WriteCode(h[k].fn, std::span<const uint8_t>(code, h[k].n))) continue;
        while (--k >= 0) WriteCode(h[k].fn, std::span<const uint8_t>(orig[k], h[k].n));  // all or none
        Log("[setpages] SettingsPagesSpread: a hook could not be written: not installed");
        return false;
    }
    g.installed = true;
    Log("[setpages] SettingsPagesSpread installed: page activation exe+0x%llX, next / previous row exe+0x%llX / +0x%llX, command setter exe+0x%llX, new value exe+0x%llX",
        static_cast<unsigned long long>(i.activated - game.base), static_cast<unsigned long long>(i.next - game.base),
        static_cast<unsigned long long>(i.prev - game.base), static_cast<unsigned long long>(i.setter - game.base),
        static_cast<unsigned long long>(i.apply - game.base));
    if (kHooks == 7)
        Log("[setpages] ... and for the key lists: waiting for a key exe+0x%llX, back to default exe+0x%llX", static_cast<unsigned long long>(i.listen - game.base),
            static_cast<unsigned long long>(i.revert - game.base));
    FindFreezeSubsystem();
    InstallClearChildren(i);
    return true;
}

void SetSettingsPages(int mode)
{
    if (g.installed || g_testOn) g_mode.store(mode, std::memory_order_relaxed);
}

int SettingsPagesHeld() { return g_held.n; }

void LogSettingsPagesStats()
{
    static uint64_t last = 0;
    const uint64_t now = g.pages + g.rowsAhead + g.refilled + g.gameWays + g_held.taken;
    if (now == last) return;
    last = now;
    Log("[setpages] %llu settings pages opened; rows made ahead %llu, at the click %llu, after it %llu; pages made again %llu, the game's way %llu, "
        "finished early for a key or a change %llu; commands kept back %llu; rows of closed pages let go later %llu, with the close %llu", static_cast<unsigned long long>(g.pages), static_cast<unsigned long long>(g.rowsAhead),
        static_cast<unsigned long long>(g.rowsClick), static_cast<unsigned long long>(g.rowsAfter), static_cast<unsigned long long>(g.refilled),
        static_cast<unsigned long long>(g.gameWays), static_cast<unsigned long long>(g.finishes), static_cast<unsigned long long>(g.heldCount),
        static_cast<unsigned long long>(g_held.taken), static_cast<unsigned long long>(g_held.notTaken));
}


// ---- self-test seams -----------------------------------------------------------------------------------------------
void SettingsPagesTestSetup(const SettingsPagesTest* t)
{
    if (g_clearSite) WriteCode(g_clearSite, g_clearWas), g_clearSite = nullptr;
    g = State{};
    g_held = Held{};
    g_closeSpread.store(true, std::memory_order_relaxed);
    g_mode.store(0, std::memory_order_relaxed);
    g_testOn = t != nullptr;
    if (!t) return;
    g_test = *t;
    g.installed = true;
    g.activated = reinterpret_cast<ActivatedFn>(t->activated);
    g.next = reinterpret_cast<NavFn>(t->next);
    g.prev = reinterpret_cast<NavFn>(t->prev);
    g.setter = reinterpret_cast<SetterFn>(t->setter);
    g.apply = reinterpret_cast<ApplyFn>(t->apply);
    g.listen = reinterpret_cast<ListenFn>(t->listen);
    g.revert = reinterpret_cast<RevertFn>(t->revert);
    g.getCommand = reinterpret_cast<GetCommandFn>(t->getCommand);
    g.free = reinterpret_cast<FreeFn>(t->free);
    g.value = reinterpret_cast<ValueFn>(t->value);
    g.instance = reinterpret_cast<InstanceFn>(t->instance);
    g.savedOff = 0x1C8;
    g.fname = reinterpret_cast<FNameFn>(t->fname);
    g.processEvent = reinterpret_cast<ProcessEventFn>(t->processEvent);
    g.focus = static_cast<uint8_t*>(t->focus);
    g.clearChildren = reinterpret_cast<ClearChildrenFn>(t->clearChildren);
    g.gcOff = t->gcOff;
}
void SettingsPagesTestClearChildren(void* page) { ClearChildrenHook(page); }
void SettingsPagesTestActivate(void* panel) { ActivatedHook(panel); }
bool SettingsPagesTestNav(bool next, void* panel, int32_t* out, bool fromFocus)
{
    const uint8_t* const from = fromFocus ? g.focus + (next ? kFocusNext : kFocusPrev) + 5 : nullptr;
    return next ? NextFrom(panel, out, from) : PrevFrom(panel, out, from);
}
bool SettingsPagesTestSetter(const void* pair, bool force) { return SetterHook(static_cast<const CmdPair*>(pair), force); }
void SettingsPagesTestApply(void* row, float value, bool init) { ApplyHook(row, value, false, init); }
void SettingsPagesTestListen(void* subsystem, void* row) { ListenHook(subsystem, row, nullptr); }
void SettingsPagesTestRevert(void* row) { RevertHook(row, false); }
bool SettingsPagesTestSame(const wchar_t* a, const wchar_t* b)
{
    const auto str = [](const wchar_t* s) { return FStr{const_cast<wchar_t*>(s), static_cast<int32_t>(wcslen(s)) + 1, 0}; };
    return SameValue(str(a), str(b));
}
void SettingsPagesTestCounts(SettingsPagesCounts* c)
{
    c->tracked = g.count, c->ahead = static_cast<int>(g.rowsAhead), c->click = static_cast<int>(g.rowsClick), c->after = static_cast<int>(g.rowsAfter);
    c->refilled = static_cast<int>(g.refilled), c->gameWays = static_cast<int>(g.gameWays), c->held = static_cast<int>(g.heldCount);
    c->finishes = static_cast<int>(g.finishes);
}

}  // namespace opf
