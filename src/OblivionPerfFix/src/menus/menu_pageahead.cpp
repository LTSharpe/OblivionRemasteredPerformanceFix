// MenuPageAhead (S-051 stage 2, worker menupageahead 2026-12-11; lab key, public default 0 until built, reviewed and
// measured): one never-shown spare of each player-menu page (inventory, magic, character / stats) is made behind a loading
// screen and handed to the game when its menu opens, so the open does not make the page's objects.
//
// What the game does (UE 5.3 UMG + CommonUI, build 19115871; our measurements of the menu open):
// the player menu shell WBP_ModernMenu_Player_C throws its pages away at every close (BP_OnDeactivated ->
// Remove Sub Menu Widgets). At the next open its Construct runs InstantiateMenu(PageEnum), which calls
// WidgetBlueprintLibrary::Create(Self, <page class>, GetOwningPlayer()) -> CreateWidget(PC) ->
// UUserWidget::CreateInstanceInternal(Outer = GameInstance, Class, Name None, World = PC's world, LocalPlayer)
// (exe+0x2BE2950; UE 5.3 UserWidget.cpp 2177-2221: NewObject, SetPlayerContext, Initialize = the page's whole widget tree
// instanced, every nested OnInitialized), then player_switcher.AddChild(page) (the page's Slate and Construct) and the
// delegate binds. The Create call is ~16.6 ms per inventory open on a long-played save (sampler).
//
// The key (this version = stage 2a, "P1 only"): behind a loading screen (freeze mode 1, from its 31st frame, before its
// fade-to-game, once the player controller is in the screen's destination world), the game thread calls the same
// CreateInstanceInternal with the Outer, Class and LocalPlayer learnt at this session's last stock open of that page,
// Name None and the controller's world now (every door / save load / fast travel is a new UWorld: review S1-1); the spare
// keeps the arguments it was made with (H2 compares with those, S1-2), one page per frame, and keeps the object
// alive (FUObjectItem RootSet, as UObject::AddToRoot). At the next open, the detour on CreateInstanceInternal sees the same
// class with the same arguments, called inside the player menu's push take (the open), and returns the spare instead of
// making a new one (RemoveFromRoot first): the game then does AddChild, Construct and the binds on it exactly as on its own
// new page. The page's Slate, PreConstruct / Construct, MVVM first binding run, list rows, activation and data command
// all still run at the open, in stock order: nothing of the page is shown, ticked or bound before the hand-out.
// What differs from stock: the object was made a few seconds to minutes earlier (its Initialize / nested OnInitialized ran
// then; audit item A1 below) and its object name has another number suffix (internal only).
//
// Why P1 only first: P1 builds no Slate, so CommonUI's action router never sees the spare (a binding registered before
// Slate exists stays in the widget's own list until NotifyUserWidgetConstructed: UE 5.3 CommonUIActionRouterBase.cpp
// 163-196, 498-510), no Construct-time bind exists (G16: OnInteractWithItem is bound in Construct, F6), and the hidden
// item-details panel difference seen with a pre-built tree (G11) comes from a pre-built Slate / Construct, which P1 does
// not do. Stage 2b (the page's Slate and Construct ahead, ~15.9 ms more) needs the router hold (design-ready 4.3): lab
// switch MenuPageAheadSlate, NOT implemented in this version (RouterHoldReady() returns false; see the TODO there).
//
// A drop of a spare is RemoveFromRoot only: the object becomes garbage like the pages every stock close throws away, and
// is freed by the next GC: no teardown work in any frame (the MenuPrebuildLoad map +145 ms failure was a teardown in the
// open frame). Drops: next loading screen's start (the spare is made again behind it), the pause / settings root taken
// (G10: footer / hint glyphs, language), the spare found with Slate (someone else took it: key off for the session),
// the controller's world no longer the spare's (frame end; S1-1), a stock page of the spare's kind made (tab switch,
// refusal; S1-3: a held spare never lives next to a live page of its class). RAM cap: log-only (S2-2).
//
// Guards at the hand-out (any failing = stock create; the spare stays for a later open or is dropped by the rules above):
//   H1 game thread; not our own build (re-entry).
//   H2 class pointer == the spare's class; Name argument None; Outer, World and LocalPlayer == those the spare was made with.
//   H3 inside the push take of WBP_ModernMenu_Player_C (menu_prebuild.cpp's TakeWidget_Private detour counts it): the open.
//      Tab switches (InstantiateMenu through Get Menu Widget while the menu shows) get a stock page unless the lab switch
//      MenuPageAheadTabs is set (TODO: check the native guard that defers ActivateCurrentPageWidget first, design-ready 2).
//   H4 the spare still live (weak index + serial), no Slate (MyGCWidget invalid), not marked garbage.
//   H5 no settings root taken since the spare was made (settings epoch).
//   H6 input type (keyboard / pad) unchanged since the build. H7 the player controller's InputComponent the same object
//      (the page bound its 22 Enhanced Input events there at Initialize; a new component would leave them on the old one).
//   MakeStockState(): the one place that makes the spare's state equal stock before it is returned (P1: nothing to do;
//      Open (G11): the hidden-panel rule drops in here for stage 2b).
// Audit items for the reviewer (not checked in code):
//   A1 Initialize-time reads: the page classes' native NativeOnInitialized (VAltar* C++) and Blueprint OnInitialized of
//      every nested widget. The Blueprint dumps of the inventory page have no
//      OnInitialized event; the native ones are not audited yet (Ghidra: vtable slot of NativeOnInitialized per class).
//   A2 objects created by the page's Initialize that register themselves globally (subsystems, tickers, MVVM views:
//      UE 5.3 MVVM views initialise their sources at Construct, not Initialize).
//   A3 the spare as a GC root: mark cost (G18) and what it keeps alive (its tree; view models it may reference).
//
// [Fixes] MenuPageAhead: 0 off (default), 1 on, 2 on + verify log (every build, hand-out and refusal with its values, for
// the MH.sig compare against stock: lab ItemListProbe / OldMenuProbe signature lines after the data command). Start-up
// install when != 0 (needs NpcCreationPacing's frame end and menu_prebuild.cpp's TakeWidget_Private detour), then live.
// MenuPageAheadMB (default 32): RAM cap of all spares together (private bytes across each build); log-only for now (the
// delta across a loading-screen build includes the streaming threads' allocations: review S2-2).
// Lab-only: MenuPageAheadIdle (0; the idle-open-menu build, user decision 1b, NOT implemented: TODO),
// MenuPageAheadTabs (0; hand-out at tab switches), MenuPageAheadSlate (0; stage 2b, NOT implemented: needs the router hold).
#include "common.h"

#include <psapi.h>
#include "idle_estimate.h"

#include <atomic>
#include <cstdio>
#include <algorithm>
#include <intrin.h>

#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <string_view>

namespace opf {
bool ReadMenuFreeze(int32_t* namedFreezes, int32_t* mode);  // loading/fade_hook.cpp
int MenuPrebuildShellTakeDepth();                           // menu_prebuild.cpp: inside the player menu's push take
uint32_t MenuPrebuildSettingsEpoch();                       // menu_prebuild.cpp: settings root takes seen so far
void* MenuPrebuildShellNow();                               // menu_prebuild.cpp: the shell whose push take runs (or nullptr)
void* MenuPrebuildShellSeen();                              // menu_prebuild.cpp: the player menu last seen at a take, while it lives
void* MenuPrebuildTakeFn();                                 // menu_prebuild.cpp: UWidget::TakeWidget (nullptr if not installed)

namespace {

constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kFieldNext = 0x18, kFieldName = 0x20, kStructProps = 0x50, kPropOffset = 0x44;
constexpr size_t kItemFlags = 0x08;
constexpr int32_t kItemRootSet = 1 << 30;      // EInternalObjectFlags::RootSet (UE 5.3 ObjectMacros.h)
constexpr int32_t kItemGarbage = 1 << 21;      // EInternalObjectFlags::Garbage (UE 5.3)
constexpr int32_t kItemUnreachable = 1 << 28;  // EInternalObjectFlags::Unreachable (UE 5.3)
constexpr int kAfterFrames = 30;               // as MenuLoadPreload / MenuPrebuildLoad: from the loading screen's 30th frame

// UUserWidget::CreateInstanceInternal exe+0x2BE2950 (UE 5.3 UserWidget.cpp 2177): push rbp; push rbx; push rdi; push r12;
// push r14; push r15; lea rbp,[rsp-0C8h]; sub rsp,1C8h; mov rax,[__security_cookie]; xor rax,rsp; mov [rbp+0B0h],rax;
// mov r15,[rbp+120h] (LocalPlayer, 5th argument); mov r12,r9 (World); mov rbx,r8 (Name); mov rdi,rdx (Class);
// mov r14,rcx (Outer); test rdx,rdx; je; call (class check). One match in build 19115871 (Ghidra 2026-12-11).
constexpr char kCreateInternal[] =
    "40 55 53 57 41 54 41 56 41 57 48 8D AC 24 38 FF FF FF 48 81 EC C8 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 "
    "48 89 85 B0 00 00 00 4C 8B BD 20 01 00 00 4D 8B E1 49 8B D8 48 8B FA 4C 8B F1 48 85 D2 0F 84";
constexpr size_t kStolen = 18;  // the six pushes and the lea: position independent

using CreateFn = void* (*)(void* outer, void* cls, uint64_t name, void* world, void* localPlayer);
using FNameFn = void* (*)(void* out, const wchar_t* name, int findType);

// kMap (MapPageAhead, S-051 2b, worker mappageahead 2026-12-14): the map / journal page of the same shell, governed by its
// own key (MapPageAhead) and its own guards (bind hold, fresh image, class fingerprint allow-list; see MapPageAhead below)
enum Kind { kInv, kMagic, kStats, kMap, kKinds };
constexpr const wchar_t* kClassNames[kKinds] = {L"WBP_OriginalMenu_Inventory_C", L"WBP_ModernMenu_MagicMenu_C",
                                                L"WBP_ModernMenu_StatsContent_C", L"WBP_Modern_MapQuestMenu_C"};
constexpr const char* kKindName[kKinds] = {"inventory", "magic", "character", "map"};

// ---- MapPageAhead: bind hold (the Enhanced Input events the page binds at Initialize, UE 5.3 UserWidget.cpp 1444-1450)
constexpr int kMaxBinds = 128;      // entries one page may append (the map page: ~24 seen in the Blueprint dumps)
constexpr int kSnapBytes = 0x1000;  // the input component's object bytes compared across the build
constexpr int kSnapArrays = 24;     // TArray-shaped headers whose leading entries are compared
constexpr int kSnapElems = 1024;
struct BindStash {
    void* comp = nullptr;  // the player controller's InputComponent the entries came from
    int off = -1;          // the TArray<TUniquePtr<FEnhancedInputActionEventBinding>> header in it (found by the diff)
    int n = 0;
    void* e[kMaxBinds] = {};
};
// ---- MapPageAhead: the fresh-image check and the verify signature walk the page's widget tree
constexpr int kMaxTree = 8192;  // the inventory page has more than 4096 objects (hidden run "tabs", 2026-12-24)

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
struct Weak {
    void* obj = nullptr;
    int32_t index = -1, serial = 0;
};
struct Args {  // learnt at the last stock open of the page; used only to make spares (world: for the log only)
    Weak outer, cls, world, lp;
    bool known = false;
};
struct Spare {
    Weak w;
    // S1-1 / S1-2 (review pageaheadrev 2026-12-11): the arguments this spare was made with; H2 compares a call with these,
    // never with the last learnt g.args (which a refusal re-learns). world = the controller's world at the build (the
    // destination world of the loading screen), not a recorded one: every door, save load and fast travel is a new UWorld.
    Weak outer, cls, world, lp;
    uint32_t epoch = 0;  // settings epoch at the build (H5)
    int input = -1;      // input type at the build (H6)
    Weak inputComp;  // the player controller's InputComponent at the build (H7), as a weak reference (a new component at
                     // the old address fails it): the page's NativeOnInitialized binds its Enhanced Input events there
                     // (UE 5.3 UserWidget.cpp 1444-1450)
    double ms = 0, mb = 0;
    // G16 closing mark: the bool properties IsPlayerMenuClosing of the page and of its inv_main_part (what the page's own
    // SetIsPlayerMenuClosing writes, inv-all.txt 4149-4153), set while held, put back to the values Initialize left at the
    // hand-out (MakeStockState). nullptr = the class has none.
    uint8_t* closing[2] = {nullptr, nullptr};
    uint8_t closingWas[2] = {0, 0};
    // kMap only: the binds taken off the input component right after the build (put back at the hand-out), the image
    // hash of the whole page tree right after that (compared at the hand-out), the class fingerprint at the build
    BindStash bind;
    uint64_t image = 0;
    int treeN = 0;
    uint64_t print = 0;
    bool idle = false;  // made in an idle frame of the open map (D2), not behind a loading screen
};
struct State {
    CreateFn orig = nullptr;  // trampoline
    FNameFn fname = nullptr;
    uint8_t* objArray = nullptr;
    int gcOff = -1;
    bool installed = false;
    bool building = false;
    bool namesReady = false;  // the PlayerController, World, InputComponent and tree names made (the optional ones are asked at frame ends)
    bool allClasses = false;  // every page class name made (until then MakeNames is asked again inside an open)
    NameId cls[kKinds];
    NameId nPc, nWorld, nClosing, nMainPart, nInputComp, nTransition;
    using GetSubFn = void* (*)(void* widget);
    using GetTypeFn = uint8_t (*)(void* subsystem);
    GetSubFn getSub = nullptr;
    GetTypeFn getType = nullptr;
    bool closingMark = true;  // lab: MenuPageAheadTabs bit 2 clears it (G16 test H without the mark)
    Args args[kKinds];
    Spare spare[kKinds];
    bool inLoad = false;
    int loadFrames = 0;
    uint32_t fadeAtStart = 0;
    void* worldAtStart = nullptr;  // the controller's world at the loading screen's first frame (S1-1: build only once it changed)
    bool waitLogged = false;
    bool loadDone = false;  // nothing more to build at this loading screen
    bool tried[kKinds] = {};  // one try per page per loading screen (a failed create is not repeated every frame)
    bool stopped = false;
    int capTrips = 0;
    bool idleLogged = false, slateLogged = false;
    uint64_t builds = 0, used = 0, dropsLoad = 0, dropsSettings = 0, dropsGone = 0, dropsWorld = 0, dropsStock = 0, refusals = 0,
             skips = 0, logged = 0;
    double lastBuildMs = 0, lastMb = 0;
    const char* lastSkip = "";
    const char* lastRefusal = "";
    // ---- MapPageAhead (kMap)
    NameId nTree, nRoot, nSlots, nContent;  // UUserWidget::WidgetTree, UWidgetTree::RootWidget, UPanelWidget::Slots, UPanelSlot::Content
    Weak mapLive;              // the map page the last map open made or was given (the shown one while the map is open)
    void* mapOpenWorld = nullptr;  // the world argument of that create
    uint64_t mapOpenUs = 0;    // when
    bool idleTried = false;    // one idle build try per map open
    bool mapStopped = false;   // the bind hold met something it does not know: map spares off for the session
    bool printLogged = false;
    uint64_t lastPrint = 0, lastShellPrint = 0;  // fingerprints seen at the last stock map open (logged in mode 2)
    IdleEstimate mapEst;       // the last idle builds' cost (the idle budget's estimate; idleest: ageing rule)
    bool idleBlockNoted = false;  // this open was counted as refused by the estimate alone
    uint64_t idleSlowLogs = 0;    // slow idle build lines written (capped: IdleEstimate::LogDue)
    uint64_t lastFrameUs = 0;
    double busyMs[10] = {};    // the last 10 frames' busy time (interval minus the cap's wait), menus and world alike
    double intMs[10] = {};
    int busyAt = 0, busyN = 0;
    double workMs = -1;        // MenuHintAhead: the newest frame's game-thread work (its processor time, at most busyMs)
    uint64_t workCycles = 0, workTsc = 0;  // the thread's cycle count and the clock at the last frame end (0 = none)
    uint64_t mapBuilds = 0, mapIdleBuilds = 0, mapUsed = 0, mapImageRefusals = 0, mapBindRefusals = 0, mapPrintRefusals = 0,
             bindsHeld = 0, bindsLeaked = 0, idleSkips = 0, bindsFreed = 0, treeCuts = 0, verifies = 0, verifyDiffs = 0,
             ue4ssSkips = 0;
    double loadBuildMs = 0;    // the last map build behind a loading screen (the idle estimate before any idle build)
    int idleLogFrames = 0;     // the idle build's frame and the next: their intervals logged
    int bindOff = -1;          // the bind array's offset in the input component (learnt at a hold; lab census)
    uint8_t* censusComp = nullptr;  // lab: the component of the open map's controller (census at the close)
    bool censusOpen = false;
    bool classesLogged = false;
    // before the session's first map opening (mapfirst): args[kMap] read from the player menu (FirstArgs), not from a stock opening
    bool first = false;        // ... and no map opening since
    Weak firstShell;           // the player menu args[kMap] was read from (args: weak notes too, nothing is kept alive by them)
    bool firstNo = false;      // a class that is not the game's own was found: not tried again this session
    uint64_t firstEndUs = 0;   // when the loading screen that made the held first spare ended
    uint64_t firstOld = 0;     // first spares let go because no map was opened for kFirstKeepUs
    double firstMs = 0;        // what they cost behind the last loading screen (page and its Slate)
    const char* firstWhy = "";
    double lastBindMs = 0, lastImageMs = 0, lastHandMs = 0;
    const char* lastIdleSkip = "";
    // the player menu's page on screen (MenuPageNow): the spare is made again in idle frames of any page but System (mapmargin)
    int menuPage = -1;
    uint64_t menuPageUs = 0;       // since when
    void* menuWorld = nullptr;     // the controller's world then
    uint64_t systemDrops = 0, roomGrown = 0, menuIdleBuilds = 0;
    // idle builds at the frame's edge (MenuPageAheadFrameEdge)
    uint64_t edges = 0, edgesSeen = 0, edgeBuilds = 0, edgeUs = 0;
    bool edgeDue = false;          // the frame end left the idle step to this frame's edge
    int idlePage = -1;             // the page the last idle build was made on
    bool atEdge = false, idleAtEdge = false;
};
State g;
std::atomic<int> g_mode{0}, g_capMb{32}, g_idle{0}, g_tabs{0}, g_slate{0};
std::atomic<int> g_mapMode{0}, g_mapIdle{1};  // MapPageAhead, MapPageAheadIdle
std::atomic<int> g_charMode{0};  // CharPageAhead (namespace ch, char_page_ahead.h): with it on, the character kind is its own
std::atomic<int> g_tabMode{0};   // TabPageAhead (namespace tp, tab_page_ahead.h)
int ModeOf(int k)
{
    if (k == kStats && g_charMode.load(std::memory_order_relaxed) != 0) return 0;
    return (k == kMap ? g_mapMode : g_mode).load(std::memory_order_relaxed);
}
// The class fingerprints (shell, page) of the stock game this key may make the map page ahead for (allow-list: a UI mod
// that replaces either Blueprint changes its fingerprint, and the map is then made as stock with one log line). Filled
// from verify runs (MapPageAhead=2 logs both values at a stock map open); mode 2 / 3 (lab) allow any fingerprint and
// log it. {0, 0} = an unused slot.
struct PrintPair {
    uint64_t shell, page;
};
// game build 19115871 (Steam 2026-12): the stock shell WBP_ModernMenu_Player_C and page tree WBP_Modern_MapQuestMenu_C
// (3653 objects, 56 classes), logged by the game check 2026-12-14 in two sessions (5 stock opens, same pair)
constexpr PrintPair kMapPrints[] = {{0xBCD7EB0EA821AFAAull, 0x693943B08ECA89BFull}};
// the same stock pair with the page class alone (ClassPrint, map_open_split.cpp's kPrints): checked before the first page is made
constexpr PrintPair kMapPageCls[] = {{0xBCD7EB0EA821AFAAull, 0x26D669899689B9B5ull}};
DWORD g_gt = 0;
// self-test seams
int g_testFreeze = -2;  // -2 = the game's
uint32_t g_testFade = 0;
bool g_testOn = false;
void* (*g_testMake)(int kind) = nullptr;
int g_testDepth = -1;  // -1 = the real shell take depth
const void* g_testDead = nullptr;  // self-test: this object is gone (Live)
int g_testUnrooted = 0;            // self-test: root flags taken off
const void* g_testNeverRoot = nullptr;  // self-test: an object of the game whose root flag is not ours to touch
bool g_testRootTouched = false;    // it was
void* g_testWorld = nullptr;  // WorldNow under the self-test
bool g_testPrebuildHeld = false;
int g_testGameUp = -1;        // self-test: MapMarkerGameUp()
uint64_t g_testShellPrint = 0, g_testPagePrint = 0;  // self-test: the stock menu's and page class's fingerprints (its ClassPrint = the address)
uint64_t g_testAgeUs = 0;     // self-test: added to a first spare's age
int g_testMenuPage = -1;      // self-test: MenuPageNow()
int64_t g_testNowUs = -1;     // self-test: the frame's work so far (NpcPacingSinceCapEndUs)
int32_t g_testNamed = 0;  // named freezes under the self-test (> 0: a menu)

bool IsGt()
{
    if (g_testOn) return true;
    if (g_gt) return GetCurrentThreadId() == g_gt;
    PWSTR name = nullptr;
    bool gt = false;
    if (SUCCEEDED(GetThreadDescription(GetCurrentThread(), &name)) && name) {
        gt = wcscmp(name, L"GameThread") == 0;
        LocalFree(name);
    }
    if (gt) g_gt = GetCurrentThreadId();
    return gt;
}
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
NameId NameOf(const void* obj)
{
    NameId n;
    if (obj) Rd(static_cast<const uint8_t*>(obj) + kObjName, &n);
    return n;
}
uint8_t* ItemAt(int32_t i)
{
    int32_t num = 0;
    if (!g.objArray || i < 0 || !Rd(g.objArray + 0x24, &num) || i >= num) return nullptr;
    const uint8_t* const table = Ptr(g.objArray, 0x10);
    uint8_t* const chunk = table ? Ptr(table, static_cast<size_t>(i >> 16) * 8) : nullptr;
    return chunk ? chunk + static_cast<size_t>(i & 0xFFFF) * 0x18 : nullptr;
}
Weak WeakOf(void* obj)
{
    Weak w;
    int32_t i = -1, s = 0;
    if (!obj || !Rd(static_cast<uint8_t*>(obj) + kObjIndex, &i)) return w;
    uint8_t* const it = ItemAt(i);
    if (!it || Ptr(it, 0) != obj) return w;
    Rd(it + 0x10, &s);
    w.obj = obj, w.index = i, w.serial = s;
    return w;
}
bool Live(const Weak& w)
{
    if (g_testOn) return w.obj && w.obj != g_testDead;
    uint8_t* const it = ItemAt(w.index);
    int32_t s = 0, f = 0;
    return w.obj && it && Ptr(it, 0) == w.obj && Rd(it + 0x10, &s) && s == w.serial && Rd(it + kItemFlags, &f) &&
           !(f & (kItemGarbage | kItemUnreachable));
}
// as Live, for an object noted before it had a serial number (0: the engine gives one at the first weak pointer to the object). Only for
// what lives long by itself: the game instance, its player, the player menu and a class it names
bool LiveArg(Weak& w)
{
    if (!g_testOn && w.obj && !w.serial) {
        const Weak now = WeakOf(w.obj);
        if (now.obj && now.index == w.index) w.serial = now.serial;
    }
    return Live(w);
}
bool SetRoot(const Weak& w, bool on)
{
    if (g_testOn) return g_testRootTouched |= w.obj && w.obj == g_testNeverRoot, g_testUnrooted += !on, true;
    uint8_t* const it = ItemAt(w.index);
    if (!it || Ptr(it, 0) != w.obj) return false;
    volatile long* const f = reinterpret_cast<volatile long*>(it + kItemFlags);
    if (on) _InterlockedOr(f, kItemRootSet);
    else _InterlockedAnd(f, ~kItemRootSet);
    return true;
}
bool HasSlate(void* w)
{
    if (g_testOn) return false;
    uint8_t* const ctrl = Ptr(w, static_cast<size_t>(g.gcOff) + 8);
    int32_t n = 0;
    return ctrl && Rd(ctrl + 8, &n) && n > 0;
}
size_t PrivateBytes()
{
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof pm;
    return K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof pm) ? pm.PrivateUsage : 0;
}
int PropOffset(const uint8_t* st, const NameId& name)
{
    for (int depth = 0; st && depth < 24; ++depth, st = Ptr(st, kStructSuper)) {
        const uint8_t* f = Ptr(st, kStructProps);
        for (int k = 0; f && k < 2048; ++k, f = Ptr(f, kFieldNext)) {
            NameId fn;
            if (!Rd(f + kFieldName, &fn) || !(fn == name)) continue;
            int32_t off = -1;
            return Rd(f + kPropOffset, &off) && off >= 0 && off < 0x10000 ? off : -1;
        }
    }
    return -1;
}
bool MakeNames()
{
    if (!g.fname) return false;
    bool all = true;
    for (int k = 0; k < kKinds; ++k) {
        if (!g.cls[k].valid()) g.fname(&g.cls[k], kClassNames[k], 0);  // FNAME_Find: 0 until the class loads
        all = all && g.cls[k].valid();
    }
    if (!g.nPc.valid()) g.fname(&g.nPc, L"PlayerController", 0);
    if (!g.nWorld.valid()) g.fname(&g.nWorld, L"World", 0);
    if (!g.nClosing.valid()) g.fname(&g.nClosing, L"IsPlayerMenuClosing", 0);  // may stay 0 (then no mark)
    if (!g.nMainPart.valid()) g.fname(&g.nMainPart, L"inv_main_part", 0);
    if (!g.nInputComp.valid()) g.fname(&g.nInputComp, L"InputComponent", 0);
    if (!g.nTransition.valid()) g.fname(&g.nTransition, L"L_SeamlessTransition", 0);  // may stay 0 (then only the change test)
    // MapPageAhead's tree walk (the fresh-image check)
    if (!g.nTree.valid()) g.fname(&g.nTree, L"WidgetTree", 0);
    if (!g.nRoot.valid()) g.fname(&g.nRoot, L"RootWidget", 0);
    if (!g.nSlots.valid()) g.fname(&g.nSlots, L"Slots", 0);
    if (!g.nContent.valid()) g.fname(&g.nContent, L"Content", 0);
    // the class names: a page class not loaded yet only keeps that kind from being learnt (the map class must not hold
    // back the player-menu pages, nor they the map: mappageahead)
    (void)all;
    g.allClasses = true;
    for (int k = 0; k < kKinds; ++k) g.allClasses = g.allClasses && g.cls[k].valid();
    g.namesReady = g.nPc.valid() && g.nWorld.valid() && g.nInputComp.valid() && g.nTree.valid() && g.nRoot.valid() &&
                   g.nSlots.valid() && g.nContent.valid();
    return g.namesReady;
}
int InputTypeOf(void* widget)
{
    if (g_testOn) return 0;
    if (!g.getSub || !g.getType || !widget) return -1;
    __try {
        void* const sub = g.getSub(widget);
        return sub ? g.getType(sub) : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
// the byte of a one-byte bool property named IsPlayerMenuClosing on obj (Blueprint bools are whole bytes), or nullptr
uint8_t* ClosingByte(void* obj)
{
    if (!obj || !g.nClosing.valid()) return nullptr;
    const int off = PropOffset(Ptr(obj, kObjClass), g.nClosing);
    uint8_t v = 2;
    uint8_t* const p = off >= 0 ? static_cast<uint8_t*>(obj) + off : nullptr;
    return p && Rd(p, &v) && v <= 1 ? p : nullptr;
}
// G16 for a P1 spare: CanInterract (= !IsPlayerMenuClosing && IsInTopMostFocusedStack(list)) guards the 22 Enhanced Input
// events every page binds on the player's input component at NativeOnInitialized (UE 5.3 UserWidget.cpp 1444-1450;
// g11.md section 6 row 2), i.e. a spare is bound from creation on, as every dead stock page is until GC. Dead stock pages
// are marked closing by the shell; the spare is marked here the same way (the two writes of the page's own
// SetIsPlayerMenuClosing), and unmarked at the hand-out. Magic / character pages: no such property found = no mark
// (TODO: audit their Blueprint dumps for unguarded input handlers, g11.md 6 last line).
void MarkClosing(Spare& s)
{
    if (g_testOn || !g.closingMark) return;
    void* const page = s.w.obj;
    const int mo = g.nMainPart.valid() ? PropOffset(Ptr(page, kObjClass), g.nMainPart) : -1;
    void* const mainPart = mo >= 0 ? Ptr(page, static_cast<size_t>(mo)) : nullptr;
    void* const objs[2] = {page, mainPart};
    for (int i = 0; i < 2; ++i) {
        s.closing[i] = ClosingByte(objs[i]);
        if (!s.closing[i]) continue;
        s.closingWas[i] = *s.closing[i];
        *s.closing[i] = 1;
    }
}
void UnmarkClosing(Spare& s)
{
    for (int i = 0; i < 2; ++i)
        if (s.closing[i]) *s.closing[i] = s.closingWas[i];
}
int KindOf(void* cls)
{
    for (int k = 0; k < kKinds; ++k)
        if (g.args[k].known && g.args[k].cls.obj == cls) return k;
    const NameId n = NameOf(cls);
    if (!n.valid()) return -1;
    for (int k = 0; k < kKinds; ++k)
        if (g.cls[k].valid() && n == g.cls[k]) return k;
    return -1;
}
// The local player's controller's InputComponent now (AActor::InputComponent, a UPROPERTY), or nullptr
void* InputComponentNow(void* lp)
{
    if (g_testOn) return nullptr;
    const int off = PropOffset(Ptr(lp, kObjClass), g.nPc);
    void* const pc = off >= 0 ? Ptr(lp, static_cast<size_t>(off)) : nullptr;
    const int io = pc ? PropOffset(Ptr(pc, kObjClass), g.nInputComp) : -1;
    return io >= 0 ? Ptr(pc, static_cast<size_t>(io)) : nullptr;
}
// The local player's world now: LocalPlayer.PlayerController -> outer chain to the object of class World
void* WorldNow(void* lp)
{
    if (g_testOn) return g_testWorld;
    static const uint8_t* lastCls = nullptr;  // GT only; the local player's class does not change: one property walk
    static int lastOff = -1;
    const uint8_t* const lc = Ptr(lp, kObjClass);
    if (lc != lastCls || lastOff < 0) {  // a miss (names not made yet) is asked again
        lastOff = PropOffset(lc, g.nPc);
        lastCls = lastOff >= 0 ? lc : nullptr;
    }
    const int off = lastOff;
    void* o = off >= 0 ? Ptr(lp, static_cast<size_t>(off)) : nullptr;
    for (int d = 0; o && d < 6; ++d, o = Ptr(o, kObjOuter))
        if (NameOf(Ptr(o, kObjClass)) == g.nWorld) return o;
    return nullptr;
}

void FreeBinds(BindStash& b);
namespace sl {
bool OnDrop(const Weak& w);
}
void DropSpare(int k, uint64_t* counter, const char* why)
{
    Spare& s = g.spare[k];
    if (!s.w.obj) return;
    // a map spare's binds were taken off the input component at the build: they are not given back (the dropped page's
    // handlers never run, as if it had never been made); the binding objects are deleted (S3-1)
    FreeBinds(s.bind);
    // garbage like a page a stock close threw away: freed by the next GC, no work here; with Slate built ahead
    // (MapPageSlateAhead) the page stays rooted until that Slate is given back over the next frame ends
    if (!(k == kMap && sl::OnDrop(s.w))) SetRoot(s.w, false);
    s = Spare{};
    ++*counter;
    if (ModeOf(k) >= 2) Log("[pageahead] %s spare let go (%s)", kKindName[k], why);
}
void DropAll(uint64_t* counter, const char* why)
{
    for (int k = 0; k < kKinds; ++k) DropSpare(k, counter, why);
}

// ======================================================================================================================
// MapPageAhead helpers (kMap). Layouts: UStruct (UE 5.3, no editor data) SuperStruct 0x40, Children 0x48 (UField list,
// UField::Next 0x28), ChildProperties 0x50 (FField list), PropertiesSize 0x58, Script 0x60 (TArray<uint8>); FField
// ClassPrivate 0x08, Next 0x18, NamePrivate 0x20; FProperty ArrayDim 0x30, ElementSize 0x34, PropertyFlags 0x38, Offset 0x44;
// FFieldClass CastFlags 0x10. The same offsets the other reflection walks of this DLL use (menu_prebuild.cpp, map_spread.cpp).
constexpr size_t kStructChildren = 0x48, kFieldNextObj = 0x28, kStructSize = 0x58, kStructScript = 0x60;
constexpr size_t kFieldClass = 0x08, kPropArrayDim = 0x30, kPropElemSize = 0x34, kPropFlags = 0x38, kFieldClassCast = 0x10;

uint64_t Mix(uint64_t h, uint64_t v)
{
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    h *= 0xFF51AFD7ED558CCDull;
    return h ^ (h >> 33);
}

// A class's fingerprint: per struct of its chain the size, per property its offset / size / count / flags / field class,
// per function its bytecode length; no names (FName numbers differ between sessions), no pointers. A Blueprint replaced or
// edited by a mod changes it.
uint64_t ClassPrint(const uint8_t* cls)
{
    if (g_testOn) return reinterpret_cast<uint64_t>(cls);
    uint64_t h = 0x6A09E667F3BCC908ull;
    for (int depth = 0; cls && depth < 32; ++depth, cls = Ptr(cls, kStructSuper)) {
        int32_t size = 0;
        Rd(cls + kStructSize, &size);
        h = Mix(h, static_cast<uint32_t>(size) | static_cast<uint64_t>(depth) << 40);
        const uint8_t* f = Ptr(cls, kStructProps);
        for (int k = 0; f && k < 4096; ++k, f = Ptr(f, kFieldNext)) {
            int32_t dim = 0, es = 0, off = 0;
            uint64_t flags = 0, cast = 0;
            Rd(f + kPropArrayDim, &dim), Rd(f + kPropElemSize, &es), Rd(f + kPropOffset, &off), Rd(f + kPropFlags, &flags);
            Rd(Ptr(f, kFieldClass) + kFieldClassCast, &cast);
            h = Mix(h, static_cast<uint64_t>(static_cast<uint32_t>(off)) | static_cast<uint64_t>(static_cast<uint32_t>(es)) << 32);
            h = Mix(h, flags ^ (cast * 31) ^ static_cast<uint64_t>(static_cast<uint32_t>(dim)) << 56);
        }
        int nf = 0;
        const uint8_t* fn = Ptr(cls, kStructChildren);
        for (; fn && nf < 8192; ++nf, fn = Ptr(fn, kFieldNextObj)) {
            int32_t num = -1, max = -1;
            Rd(fn + kStructScript + 8, &num), Rd(fn + kStructScript + 12, &max);
            h = Mix(h, num >= 0 && num <= max && max < (1 << 24) ? static_cast<uint32_t>(num) : 0xFFFFFFFFu);
        }
        h = Mix(h, static_cast<uint64_t>(nf) << 20);
    }
    return h;
}

// per-class offsets of the four tree properties and the class's fingerprint (GT only; 512 classes, then uncached: the map page has
// 56, the Character, Inventory and Magic pages have their own)
struct ClsInfo {
    const uint8_t* cls = nullptr;
    int tree = -1, root = -1, slots = -1, content = -1;
    uint64_t print = 0;
};
constexpr int kClsCache = 512;
ClsInfo g_clsCache[kClsCache];
int g_clsN = 0;
ClsInfo g_clsTmp;
const ClsInfo& InfoOf(const uint8_t* cls)
{
    for (int i = 0; i < g_clsN; ++i)
        if (g_clsCache[i].cls == cls) return g_clsCache[i];
    ClsInfo c;
    c.cls = cls;
    c.tree = PropOffset(cls, g.nTree), c.root = PropOffset(cls, g.nRoot), c.slots = PropOffset(cls, g.nSlots);
    c.content = PropOffset(cls, g.nContent);
    c.print = ClassPrint(cls);
    if (g_clsN < kClsCache) return g_clsCache[g_clsN++] = c;
    return g_clsTmp = c;
}

// The page's widget tree, pre-order, children in slot order: every user widget's WidgetTree object and root, every panel's
// slots and their content. The same walk on a fresh stock page and on a spare gives the same order.
void* g_tree[kMaxTree];
int (*g_testTree)(void* root, void** out, int max) = nullptr;
// The memory the fresh image covers, noted while ImageOf walks the tree: per object its bytes from the class pointer on, per panel its
// array of slots (the only part of the walk that is not in an object). Comparing needs no second walk then (mapmargin, see ImageSame).
struct ImgSeg {
    const uint8_t* p;
    uint32_t bytes;
};
constexpr int kMaxSeg = 2 * kMaxTree;
struct ImgRec {
    ImgSeg seg[kMaxSeg];
    int n = 0, tree = 0;
    bool full = false;
    const void* page = nullptr;  // whose record it is
};
ImgRec g_mapImg, g_charImg;  // one per page that may be held at the same time (the map's, CharPageAhead's)
ImgRec* g_segInto = nullptr;  // the record ImageOf's walk fills (nullptr: no record)
void AddSeg(ImgRec& r, const void* p, size_t bytes)
{
    if (!p || bytes < 8) return;
    if (r.n >= kMaxSeg) r.full = true;
    else r.seg[r.n++] = {static_cast<const uint8_t*>(p), static_cast<uint32_t>(bytes)};
}
bool g_treeCut = false;  // the last CollectTree stopped at a cap (objects, stack, slots): its image / fingerprint is partial
int CollectTree(void* root, void** out, int max)
{
    g_treeCut = false;
    if (g_testTree) return g_testTree(root, out, max);
    void* st[512];
    int sp = 0, n = 0;
    st[sp++] = root;
    while (sp > 0) {
        if (n >= max) {
            g_treeCut = true;
            break;
        }
        void* const o = st[--sp];
        if (!o) continue;
        out[n++] = o;
        const ClsInfo c = InfoOf(Ptr(o, kObjClass));  // a copy: the cache may move the temporary
        if (c.tree >= 0) {
            void* const wt = Ptr(o, static_cast<size_t>(c.tree));
            if (wt && n < max) {
                out[n++] = wt;
                const ClsInfo& w = InfoOf(Ptr(wt, kObjClass));
                void* const r = w.root >= 0 ? Ptr(wt, static_cast<size_t>(w.root)) : nullptr;
                if (r && sp < 512) st[sp++] = r;
                else if (r) g_treeCut = true;
            }
        }
        if (c.slots >= 0) {
            uint8_t* data = nullptr;
            int32_t num = 0;
            Rd(static_cast<uint8_t*>(o) + c.slots, &data), Rd(static_cast<uint8_t*>(o) + c.slots + 8, &num);
            if (!data || num < 0 || num > 4096) {
                g_treeCut = g_treeCut || num > 4096;
                continue;
            }
            if (g_segInto) AddSeg(*g_segInto, data, static_cast<size_t>(num) * 8);
            // slots in order: push their contents in reverse so the first slot's subtree comes first
            const int first = n;
            for (int i = 0; i < num && n < max; ++i) out[n++] = Ptr(data, static_cast<size_t>(i) * 8);
            if (n >= max) g_treeCut = true;
            for (int i = n - 1; i >= first; --i) {
                const ClsInfo& s = InfoOf(Ptr(out[i], kObjClass));
                void* const content = s.content >= 0 ? Ptr(out[i], static_cast<size_t>(s.content)) : nullptr;
                if (content && sp < 512) st[sp++] = content;
                else if (content) g_treeCut = true;
            }
        }
    }
    return n;
}

// The fresh-image hash: every object of the tree, its bytes from the class pointer (past vtable, flags and index) to its class's
// PropertiesSize, plus every panel's array of slots. Nothing may write to a spare while it is held (no Slate, never constructed, binds
// taken off): any change refuses the hand-out.
// Speed (mapmargin 2026-12-15): the hand-out's check was 1.1 ms of the open's frame (3653 objects found again by name-looked-up offsets,
// one multiply after the other). Now the walk is made once, when the image is taken, and the check hashes the noted memory, four words side
// by side. It answers at least what the second walk answered: every pointer the walk follows (the widget tree, its root, a panel's slots,
// a slot's content) and every class pointer lies in the hashed memory, so with an equal hash a new walk gives the same objects.
bool SegHashOf(const ImgSeg* seg, int count, uint64_t* out)
{
    constexpr uint64_t kA = 0xC2B2AE3D27D4EB4Full, kB = 0x9E3779B185EBCA87ull;
    uint64_t a = 1, b = 2, c = 3, d = 4;
    __try {
        for (int i = 0; i < count; ++i) {
            if (i + 6 < count) _mm_prefetch(reinterpret_cast<const char*>(seg[i + 6].p), _MM_HINT_T0);
            const auto* w = reinterpret_cast<const uint64_t*>(seg[i].p);
            uint32_t n = seg[i].bytes / 8;
            a = (a ^ n) * kB;
            for (; n >= 4; n -= 4, w += 4) {
                a = _rotl64(a + w[0] * kA, 31) * kB;
                b = _rotl64(b + w[1] * kA, 31) * kB;
                c = _rotl64(c + w[2] * kA, 31) * kB;
                d = _rotl64(d + w[3] * kA, 31) * kB;
            }
            for (; n; --n, ++w) d = _rotl64(d + *w * kA, 31) * kB;
            b ^= _rotl64(d, 17);  // the lanes' order over the segments counts too
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    *out = Mix(Mix(Mix(Mix(0x243F6A8885A308D3ull, a), b), c), d);
    return true;
}
bool SegHash(const ImgRec& r, uint64_t* out) { return SegHashOf(r.seg, r.n, out); }
uint64_t (*g_testImage)(void* page, int* n) = nullptr;
uint64_t ImageOf(void* page, int* nOut, ImgRec& r = g_mapImg)
{
    if (g_testImage) return g_testImage(page, nOut);
    r.n = 0, r.full = false, r.page = nullptr;
    g_segInto = &r;
    const int n = CollectTree(page, g_tree, kMaxTree);
    g_segInto = nullptr;
    *nOut = n;
    for (int i = 0; i < n; ++i) {
        const uint8_t* const o = static_cast<const uint8_t*>(g_tree[i]);
        int32_t size = 0;
        Rd(Ptr(o, kObjClass) + kStructSize, &size);
        AddSeg(r, o ? o + kObjClass : nullptr, size < 0x30 || size > 0x10000 ? 8 : static_cast<size_t>(size) - kObjClass);
    }
    g_treeCut = g_treeCut || r.full;
    uint64_t h = 0;
    if (g_treeCut || !SegHash(r, &h)) return 0;  // no record: no hand-out
    r.page = page, r.tree = n;
    return h;
}
// Is the page still as its image was taken? (the newest image in a record is its owner's held spare's: at its build or its Slate's)
bool ImageSame(void* page, uint64_t image, int treeN, const ImgRec& r = g_mapImg)
{
    if (g_testImage) {
        int n = 0;
        return g_testImage(page, &n) == image && n == treeN && !g_treeCut;
    }
    uint64_t h = 0;
    return page && page == r.page && treeN == r.tree && SegHash(r, &h) && h == image;
}

// The page fingerprint for the allow-list: every tree object's class fingerprint, in tree order (a mod replacing a nested
// widget Blueprint, e.g. the map widget, changes it as well as one replacing the page)
uint64_t TreePrint(void* page)
{
    if (g_testOn) return 0x5EEDull;
    const int n = CollectTree(page, g_tree, kMaxTree);
    uint64_t h = Mix(0x13198A2E03707344ull, static_cast<uint64_t>(n));
    for (int i = 0; i < n; ++i) h = Mix(h, InfoOf(Ptr(g_tree[i], kObjClass)).print);
    return h;
}
bool PrintAllowed(uint64_t shell, uint64_t page)
{
    for (const PrintPair& p : kMapPrints)
        if (p.page && p.page == page && p.shell == shell) return true;
    return false;
}

// ======================================================================================================================
// MapPageSlateAhead (S-051 2b P2, worker mappagep2 2026-12-14): the held map spare's nested widgets get their Slate ahead.
//
// What stock does at the map open (UE 5.3 Widget.cpp UWidget::TakeWidget_Private, UserWidget.cpp RebuildWidget /
// OnWidgetRebuilt): the shell's Construct adds the page (AddChild -> BuildSlot -> page->TakeWidget()); TakeWidget_Private
// finds no Slate (MyWidget invalid), so RebuildWidget builds the Slate of the page and, through each panel's BuildSlot and
// each user widget's RebuildWidget, of every nested widget: per widget RebuildWidget (the Slate objects), then, in
// TakeWidget_Private's newly-created branch, SynchronizeProperties (UMG properties onto the Slate widget) and
// OnWidgetRebuilt (user widgets: BuildNavigation, NativePreConstruct, NativeConstruct = the Blueprints' PreConstruct /
// Construct). ~7.4 ms of frame A at 112 markers (mapsplitprobe M-S3), Construct included.
//
// The key: in a later frame than the spare's own create (behind the same loading screen, or an idle frame of the open map
// with its own estimate), the maximal subtrees of the spare's widget tree that hold no class of kSlDeny (activatable
// widgets: CommonUI's router hears their RebuildWidget; widgets whose RebuildWidget reaches outside the tree: dynamic
// materials, async loads, list-view entry pools, retainer render targets, viewports) get TakeWidget() each, with the
// SynchronizeProperties / OnWidgetRebuilt calls of TakeWidget_Private's tail HELD: the tail's two virtual calls go through
// our thunks (patched the first time this runs, never at start-up), which, only while this build runs on the game thread,
// record (widget, call) in order instead of calling. So ahead runs only RebuildWidget: Slate objects for a tree that is in
// no window (never painted, ticked, hovered or focused); no Construct, no binding, no navigation. One shared reference per
// subtree root keeps it alive. The page itself gets no Slate (H4 unchanged), so the open still takes the page as stock.
// At the open (the spare handed out as P1 does), the page's RebuildWidget reaches each subtree root through its parent's
// BuildSlot; TakeWidget_Private finds the root's Slate and returns it without the tail; the moment it returns (our
// callback in MenuPrebuildLoad's TakeWidget_Private detour, before BuildSlot continues) the root's held calls are made in
// their recorded order = the order stock makes them inside that subtree, at the place in the open where stock makes them.
// Every UObject-side call of the open is the same call in the same order; only the RebuildWidget calls of those subtrees
// ran earlier. Differences, all internal: a nested Construct sees its later siblings already with Slate (UMG setters push
// to Slate then and SynchronizeProperties re-applies the same values afterwards, so the end state is the same); RichText
// decorator objects and Slate allocations made earlier.
//
// Not used / given back (the stock build then runs at the open): a subtree not taken at the open (released at the frame
// end); any spare drop (released over the next frame ends while the page stays rooted, then the drop's RootSet clear); the
// fresh image re-taken after the build (any write to the spare refuses the hand-out as before); a record outside the
// subtree being built, a root found with Slate before the build, or more records than room: the build is released and the
// lever stops for the session. Release = the nested user widgets' SObjectWidget::WidgetObject cleared (their teardown then
// runs no NativeDestruct: they were never constructed, as SObjectWidget::ResetWidget skips a null object), then
// ReleaseSlateResources(true) on the root and on each of those user widgets (UMG's own release: Slate pointers and slots
// reset; ResetWidget would have released a user widget's content, UPanelSlot leaves it to that), then our reference dropped.
namespace sl {
// TakeWidget_Private's tail (call [rax+SynchronizeProperties]; call [rax+OnWidgetRebuilt]) and SObjectWidget::ResetWidget
// (call [rax+NativeDestruct]; mov dl,1; call [rax+ReleaseSlateResources]; WidgetObject = null), the same bytes MapIconKeep
// reads its offsets from (map_spread.cpp); one match each in build 19115871
constexpr char kTailBytes[] = "48 8B 06 48 8B CE FF 90 ?? ?? 00 00 48 8B 06 48 8B CE FF 90 ?? ?? 00 00 48 8B 4D ?? 48 8B 45";
constexpr char kResetBytes[] =
    "48 8B 8B ?? ?? 00 00 48 8B 01 FF 90 ?? ?? 00 00 48 8B 8B ?? ?? 00 00 B2 01 48 8B 01 FF 90 ?? ?? 00 00 48 C7 83 ?? ?? 00 00 00 00 00 00";
constexpr size_t kSite1 = 6, kSite2 = 18;  // the two FF 90 calls in kTailBytes
constexpr int kMaxRoots = 256, kMaxRec = 8192, kMaxRel = 512, kRelPerFrame = 24;
// a dropped tab page's Slate comes back in an open menu: at most this long per frame (one subtree at least), and not in a frame whose edge just
// made something of 1 ms or more (another page was asked for: its make falls in the same picture), for 10 frames at the longest
constexpr double kRelMs = 2.0;
constexpr uint64_t kRelEdgeUs = 1000;
constexpr int kRelHoldFrames = 10;
// classes whose subtrees are not built ahead (any class in a widget's chain with one of these names)
constexpr const wchar_t* kDeny[] = {L"CommonActivatableWidget", L"CommonActionWidget", L"CommonLazyImage", L"CommonLazyWidget",
                                    L"CommonLoadGuard",         L"CommonVideoPlayer",  L"CommonBoundActionBar", L"RetainerBox",
                                    L"ListViewBase",            L"Viewport",           L"NativeWidgetHost",     L"MenuAnchor",
                                    L"WebBrowser",              L"CommonBorder",       L"ComboBoxString",       L"ComboBoxKey",
                                    L"CommonWidgetCarouselNavBar"};
// S2-3 (review mappagep2rev): mode 1 builds a widget ahead only when its class's RebuildWidget (vtable slot next to
// OnWidgetRebuilt) is one we audited: a fingerprint of the target's first 48 bytes (a game update or a mod that patches it
// changes the print: that class is then left to the open). Mode 2 (lab) uses the deny list alone and logs every class's
// target for the audit. Filled from the audit of build 19115871 (notes-mappagep2 "S2-3 audit").
// Each target was read (Ghidra, 2026-12-14): it only makes this widget's own Slate, binds delegates to itself and builds
// its slots (the UMG ones are stock 5.3; the VAltar text blocks wrap the CommonUI text in an STextScroller; AnalogSlider
// binds OnInputMethodChanged, which its ReleaseSlateResources unbinds).
constexpr uint64_t kAllowBuild[] = {
    0xD8BE117EEF2D3342ull,  // UUserWidget (all WBP_*)
    0x21EC4CCF55D6DBFDull,  // AnalogSlider
    0xC5646E655E3776ADull,  // Border
    0x7DF21B6D1394035Dull,  // Button
    0xDBECAD29C41274C0ull,  // CanvasPanel
    0xE29B8084E98A53C1ull,  // CommonButtonInternalBase
    0x72D67615A8383D00ull,  // HorizontalBox
    0x089297093C4BBBDEull,  // Image
    0x923C84833026641Cull,  // InvalidationBox
    0x3DEECEE476523928ull,  // NamedSlot
    0x1C411EE9F1B58AC8ull,  // Overlay
    0xC5A590E46E612F46ull,  // ScaleBox
    0x7C449E36BEBB71EAull,  // ScrollBox
    0x9A2C03780ED443AEull,  // SizeBox
    0x5F0F387E61BC89CBull,  // Spacer
    0xD9B332ABBF7E836Dull,  // TextBlock
    0xB8432F09E20F861Eull,  // VAltarRichTextBlock
    0xBE04E2EA9369A1A6ull,  // VAltarTextBlock
    0x896BE9F346EF826Eull,  // VerticalBox
    0x4906531B2D9E6078ull,  // WidgetSwitcher
};
constexpr int kDenyN = static_cast<int>(sizeof kDeny / sizeof kDeny[0]);
using TakeFn = void* (*)(void* self, void* ret);
using VFn = void (*)(void* self);
using RelFn = void (*)(void* self, bool children);

struct Root {
    void* w = nullptr;  // the subtree's root widget
    Weak wk;            // the same, for the liveness check before a give-back (S3-1)
    uint8_t* obj = nullptr;  // our shared reference to the Slate it returned (TSharedRef: object, controller)
    uint8_t* ctrl = nullptr;
    int32_t shared = 0;  // the controller's shared count right after the build (ours + the widget's own, if any)
    int rec0 = 0, rec1 = 0;  // its held calls: rec[rec0, rec1)
    int node = 0;            // index in the selection walk (lab log)
    bool done = false;
    uint64_t image = 0;      // a guarded set: its subtree's memory right after the build (0: not known), noted in seg[seg0, seg1)
    int seg0 = 0, seg1 = 0;
};
struct Rec {
    void* w;
    uint8_t what;  // 0 SynchronizeProperties, 1 OnWidgetRebuilt
    bool stashed;  // (OnWidgetRebuilt records) the widget's MyWidget / MyGCWidget set aside in pair, zero in the widget
    uint8_t pair[32];
    Weak wk;  // a kept page's widget: is it still there? (RecLive)
};
constexpr int kHash = 2 * kMaxTree;  // node -> index (open addressing; a power of two)
struct Cnt {  // per set: what the stats line of its key shows
    uint64_t builds = 0, roots = 0, recs = 0, replays = 0, adopted = 0, notAdopted = 0, released = 0, armedLost = 0, earlyTakes = 0, changed = 0;
    uint64_t earlyAdds = 0, partAdds = 0;  // see NoteAdded
    uint64_t gone = 0;                     // widgets of a kept page that went while its Slate waited (RecLive)
    double relMs = 0, relWorstMs = 0;      // a frame's give-backs of dropped pages: the last, the longest
    double lastMb = 0, lastMs = 0, lastReplayMs = 0, replayMsOpen = 0;
    int lastRoots = 0, lastWidgets = 0, lastRecs = 0;
};
struct Held {
    void* page = nullptr;
    int n = 0;
    Root r[kMaxRoots];
    int nRec = 0;
    Rec rec[kMaxRec];
    bool armed = false;  // handed out: replay at each root's take
    int armedFrames = 0;
    int widgets = 0;  // nodes covered by the roots
    // not cleared by ResetHeld: the set's counters, its page's image record (nullptr: the map's), and the last selection walk
    // (widgets in pre-order with their parent, the clean flags, node -> index, and after a build the held root of each widget;
    // BeforeTake reads it for as long as the set is held, so each set has its own)
    Cnt c;
    ImgRec* img = nullptr;
    bool guard = false;  // see NoteRoot
    bool kept = false;   // the page is the game's own and lives on after its Slate went (the container's menu): see OldSlate
    bool added = false;  // a widget was added below a held root while nothing was handed out (AddedTo)
    int replay = -1;     // the held call that is being made now (index in rec), -1: none
    ImgSeg seg[kMaxSeg];
    int nSeg = 0;
    void* node[kMaxTree];
    int parent[kMaxTree];
    int hashIx[kHash];
    bool clean[kMaxTree];
    int rootOf[kMaxTree];
    int nNode = 0;
};
struct Rel {  // a root waiting for its release (and, with page set, the page to un-root once its last root went)
    Root r;
    int set = 0;  // whose counters its release belongs to
    Weak page;
    bool unroot = false;
};
struct St {
    // discovery (install) and patch (first build)
    uint8_t* tail = nullptr;
    int vtSync = 0, vtRebuilt = 0, vtRelease = 0, wobj = 0;
    int myOff = -1;  // UWidget::MyWidget (TWeakPtr, then MyGCWidget: 32 bytes), from GetCachedWidget
    TakeFn take = nullptr;
    bool found = false, patched = false, stopped = false;
    bool contStopped = false;  // the container's set alone: what it meets says nothing about a fresh page
    // the build
    bool recording = false;
    bool overflow = false;
    NameId deny[kDenyN];
    bool denyMade = false;
    bool triedLoad = false, idleTried = false;
    double est[4] = {0, 0, 0, 0};
    int estAt = 0;
    // stats
    uint64_t idleBuilds = 0, refused = 0, skips = 0, stillSlate = 0, leaked = 0, restoreClash = 0;  // the rest: Cnt, per set
    const char* lastSkip = "";
};
// Three sets: the map page's spare, the Inventory or Magic page that waits for its page change (worker invslate 2026-12-25;
// TabPageSlateAhead, tab_page_slate.h), and the container's menu between two openings (worker contahead 2026-12-25;
// ContainerSlateAhead, container_ahead.h). Each has its own roots, held calls and walk; all can be held at the same time (a map
// spare keeps its Slate until the map opens). Everything below works on the set hp points at: the map's unless a caller chose
// another with Use; the take callbacks and the frame end go through every set. One game thread, so no lock.
constexpr int kSetMap = 0, kSetTab = 1, kSetCont = 2, kSets = 3;
Held hs[kSets];
Held* hp = &hs[kSetMap];
struct Use {
    Held* const was;
    explicit Use(int set) : was(hp) { hp = &hs[set]; }
    ~Use() { hp = was; }
    Use(const Use&) = delete;
};
int SetNow() { return static_cast<int>(hp - hs); }
St s;
void ResetHeld() { hp->page = nullptr, hp->n = 0, hp->nRec = 0, hp->armed = false, hp->armedFrames = 0, hp->widgets = 0, hp->nSeg = 0, hp->replay = -1, hp->added = false; }  // no 140 KB temporary
Rel rel[kMaxRel];
int nRel = 0;
std::atomic<int> mode{0};     // MapPageSlateAhead
std::atomic<int> tabMode{0};  // TabPageSlateAhead: 0 off, 1 the audited classes, 2 (lab) the deny list alone, each class logged
std::atomic<int> contMode{0};  // ContainerSlateAhead's drawing objects: 0 off, 1 the audited classes
int ModeNow() { return (hp == &hs[kSetCont] ? contMode : hp == &hs[kSetTab] ? tabMode : mode).load(std::memory_order_relaxed); }
// this set's switch-off for the session, and its names in the log
bool Stopped() { return s.stopped || (SetNow() == kSetCont && s.contStopped); }
void SetOff() { (SetNow() == kSetCont ? s.contStopped : s.stopped) = true; }
const char* MomentName() { return SetNow() == kSetCont ? "container open" : SetNow() == kSetTab ? "page change" : "map open"; }
const char* KeyName() { return SetNow() == kSetCont ? "ContainerSlateAhead's drawing objects" : SetNow() == kSetTab ? "MapPageSlateAhead and TabPageSlateAhead (met at a waiting tab page)" : "MapPageSlateAhead"; }
// self-test seams
int (*testChildren)(void* w, void** out, int max) = nullptr;
bool (*testDenied)(void* w) = nullptr;
void (*testTake)(void* root) = nullptr;     // records the root subtree's tail calls through the thunks
void (*testRelease)(void* root) = nullptr;  // the release of one root (counted)
bool testHasSlate = false;
const void* testOldSlate = nullptr;      // the one widget whose Slate of the last opening is still alive
void* (*testParent)(void* w) = nullptr;  // the panel a widget hangs in
double testRelMs = 0;                    // what the release of one root takes
uint64_t testEdgeUs = 0;                 // what the edge before this frame end took

void VCall(void* w, int off) { reinterpret_cast<VFn>((*reinterpret_cast<void***>(w))[off / 8])(w); }
// the tail's thunks: record while our build runs on the game thread, else the virtual call the tail makes
void Record(void* w, uint8_t what)
{
    if (hp->nRec < kMaxRec) {
        Rec& r = hp->rec[hp->nRec++];
        r.w = w, r.what = what, r.stashed = false;
        r.wk = !hp->kept ? Weak{} : g_testOn ? Weak{w, 0, 0} : WeakOf(w);
    } else {
        s.overflow = true;
    }
}
// S2-1 (review mappagep2rev): stock sets MyWidget right after RebuildWidget, just before the widget's own
// SynchronizeProperties (UE 5.3 Widget.cpp 966-1031); UMG getters (visibility, enabled, desired size, IsConstructed) read
// the Slate widget once it exists. So a built-ahead widget's MyWidget / MyGCWidget are moved aside (the weak references
// move with the bytes, no count changes) and put back right before its held SynchronizeProperties at the open: every
// Construct then sees the same widgets with and without Slate as stock.
void Stash(Rec& r)
{
    if (s.myOff < 0 || r.stashed) return;
    uint8_t* const at = static_cast<uint8_t*>(r.w) + s.myOff;
    memcpy(r.pair, at, 32);
    memset(at, 0, 32);
    r.stashed = true;
}
// The map's and the tab page's pages are spares of ours, which nobody can take a child from. The kept page is the game's live object: something may
// remove a widget from it while its Slate waits, and garbage collection then frees that widget, though the subtree's root lives. Such a widget is
// never read or written again (its set-aside weak references are lost with it: a few bytes).
bool LiveSl(const Weak& w);
bool RecLive(const Rec& r) { return !hp->kept || !r.wk.obj || LiveSl(r.wk); }  // no wk: Build refuses the set in the frame it was made
void Restore(Rec& r)
{
    if (!r.stashed) return;
    if (!RecLive(r)) {
        r.stashed = false;
        if (hp->c.gone++ < 3) Log("[pageahead] %s: a widget of a held part is gone: nothing is written to it", KeyName());
        return;
    }
    uint8_t* const at = static_cast<uint8_t*>(r.w) + s.myOff;
    for (int i = 0; i < 32; ++i)
        if (at[i]) {  // something gave the widget other Slate meanwhile: keep it, leave ours aside (counted, an error)
            ++s.restoreClash;
            return;
        }
    memcpy(at, r.pair, 32);
    r.stashed = false;
}
DWORD recThread = 0;
// the call the tail makes (what: 0 SynchronizeProperties, 1 OnWidgetRebuilt)
void Call(void* w, int what)
{
    const int off = what ? s.vtRebuilt : s.vtSync;
    VCall(w, off);
}
void SyncThunk(void* w)
{
    if (s.recording && GetCurrentThreadId() == recThread) return Record(w, 0);
    Call(w, 0);
}
void RebuiltThunk(void* w)
{
    if (s.recording && GetCurrentThreadId() == recThread) {
        Record(w, 1);
        if (!s.overflow) Stash(hp->rec[hp->nRec - 1]);
        return;
    }
    Call(w, 1);
}

// discovery on the (mapped) exe; nullptr or why not
const char* Discover(const GameModule& game, uint8_t** tail, int* sync, int* rebuilt, int* release, int* wobj)
{
    const auto t = FindAll(game.text, ParsePattern(kTailBytes));
    if (t.size() != 1) return "UWidget::TakeWidget_Private's tail";
    const auto r = FindAll(game.text, ParsePattern(kResetBytes));
    if (r.size() != 1) return "SObjectWidget::ResetWidget";
    int32_t sy, rb, de, rl, w1, w2, w3;
    memcpy(&sy, t[0] + kSite1 + 2, 4), memcpy(&rb, t[0] + kSite2 + 2, 4);
    memcpy(&de, r[0] + 12, 4), memcpy(&rl, r[0] + 30, 4);
    memcpy(&w1, r[0] + 3, 4), memcpy(&w2, r[0] + 19, 4), memcpy(&w3, r[0] + 37, 4);
    if (w1 != w2 || w1 != w3 || w1 < 0x100 || w1 > 0x800 || (w1 & 7)) return "SObjectWidget::WidgetObject's offset";
    for (const int32_t v : {sy, rb, de, rl})
        if (v < 0x100 || v > 0x800 || (v & 7)) return "a widget vtable slot";
    if (sy == rb || sy == rl || rb == rl || de == rl) return "distinct widget vtable slots";
    // RebuildWidget is declared right before OnWidgetRebuilt (UE 5.3 Widget.h): its call earlier in the same function
    const int32_t build = rb - 8;
    bool sawBuild = false;
    for (const uint8_t* q = t[0] - 0x600; q < t[0] && !sawBuild; ++q)
        sawBuild = q[0] == 0xFF && q[1] == 0x90 && memcmp(q + 2, &build, 4) == 0;
    if (!sawBuild) return "UWidget::RebuildWidget's slot";
    *tail = t[0], *sync = sy, *rebuilt = rb, *release = rl, *wobj = w1;
    return nullptr;
}
// UWidget::MyWidget: declared right before MyGCWidget (UE 5.3 Widget.h 1166-1169); UWidget::GetCachedWidget reads both
// (MyGCWidget first): its body must address gc - 0x10 and gc - 0x08. -1 = not confirmed.
constexpr char kGetCachedBytes[] =
    "40 53 48 83 EC 20 48 83 B9 ?? ?? 00 00 00 48 8B DA 4C 8B C9 0F 84 ?? ?? ?? ?? 48 8B 81 ?? ?? 00 00 48 85 C0 0F 84";
int MyWidgetOff(const GameModule& game, int gc)
{
    const auto c = FindAll(game.text, ParsePattern(kGetCachedBytes));
    if (c.size() != 1 || gc < 0x40) return -1;
    int32_t a = 0;
    memcpy(&a, c[0] + 9, 4);
    if (a != gc) return -1;
    const int32_t m0 = gc - 0x10, m1 = gc - 8;
    bool s0 = false, s1 = false;
    for (const uint8_t* q = c[0] + 40; q < c[0] + 0x150; ++q) {  // the MyWidget path follows the MyGCWidget one (~+0xE4)
        s0 = s0 || memcmp(q, &m0, 4) == 0;
        s1 = s1 || memcmp(q, &m1, 4) == 0;
    }
    return s0 && s1 ? m0 : -1;
}
// the tail's two calls -> call [rip+slot] to our thunks (6 bytes each, the same length); game thread, first build only
bool Patch()
{
    if (s.patched) return true;
    uint8_t* const site1 = s.tail + kSite1;
    uint8_t* const site2 = s.tail + kSite2;
    int32_t d1 = 0, d2 = 0;
    memcpy(&d1, site1 + 2, 4), memcpy(&d2, site2 + 2, 4);
    if (site1[0] != 0xFF || site1[1] != 0x90 || site2[0] != 0xFF || site2[1] != 0x90 || d1 != s.vtSync || d2 != s.vtRebuilt) {
        Log("[pageahead] MapPageSlateAhead: TakeWidget_Private's tail changed since start-up (another hook?): off for this session");
        return false;
    }
    uint8_t* const slots = AllocNearGame(16);
    if (!slots) {
        Log("[pageahead] MapPageSlateAhead: no memory near the game for the thunk slots: off for this session");
        return false;
    }
    void* const a = reinterpret_cast<void*>(&SyncThunk);
    void* const b = reinterpret_cast<void*>(&RebuiltThunk);
    memcpy(slots, &a, 8), memcpy(slots + 8, &b, 8);
    const int64_t r1 = slots - (site1 + 6), r2 = (slots + 8) - (site2 + 6);
    if (r1 != static_cast<int32_t>(r1) || r2 != static_cast<int32_t>(r2)) {
        Log("[pageahead] MapPageSlateAhead: thunk slots out of reach: off for this session");
        return false;
    }
    uint8_t c1[6] = {0xFF, 0x15}, c2[6] = {0xFF, 0x15};
    const int32_t q1 = static_cast<int32_t>(r1), q2 = static_cast<int32_t>(r2);
    memcpy(c1 + 2, &q1, 4), memcpy(c2 + 2, &q2, 4);
    if (!WriteCode(site1, std::span<const uint8_t>(c1, 6)) || !WriteCode(site2, std::span<const uint8_t>(c2, 6))) {
        Log("[pageahead] MapPageSlateAhead: the tail could not be written: off for this session");
        return false;
    }
    s.patched = true;
    Log("[pageahead] MapPageSlateAhead: TakeWidget_Private's tail exe+0x%llX through our thunks (SynchronizeProperties +0x%X, "
        "OnWidgetRebuilt +0x%X; held only while a spare's Slate is built)",
        static_cast<unsigned long long>(s.tail - Game().base), s.vtSync, s.vtRebuilt);
    return true;
}

bool IsUserWidget(void* w) { return InfoOf(Ptr(w, kObjClass)).tree >= 0; }
// the fingerprint of a widget's RebuildWidget (0: not in the exe's code)
uint8_t* BuildTarget(void* w)
{
    void** const vt = *reinterpret_cast<void***>(w);
    uint8_t* const f = vt ? static_cast<uint8_t*>(vt[(s.vtRebuilt - 8) / 8]) : nullptr;
    return f && Game().text.Contains(f) && Game().text.Contains(f + 47) ? f : nullptr;
}
uint64_t BuildPrint(void* w)
{
    const uint8_t* const f = BuildTarget(w);
    if (!f) return 0;
    uint64_t hsh = 0xCBF29CE484222325ull;
    for (int i = 0; i < 48; ++i) hsh = (hsh ^ f[i]) * 0x100000001B3ull;
    return hsh;
}
struct AllowMemo {
    const void* cls;
    bool ok;
};
AllowMemo allowMemo[128];
int nAllowMemo = 0;
bool Allowed(void* w)
{
    if (testDenied || ModeNow() >= 2) return true;
    const void* const cls = Ptr(w, kObjClass);
    for (int i = 0; i < nAllowMemo; ++i)
        if (allowMemo[i].cls == cls) return allowMemo[i].ok;
    const uint64_t pr = BuildPrint(w);
    bool ok = false;
    for (const uint64_t a : kAllowBuild) ok = ok || (a != 0 && a == pr);
    if (nAllowMemo < 128) allowMemo[nAllowMemo++] = AllowMemo{cls, ok};
    return ok;
}
bool Denied(void* w)
{
    if (testDenied) return testDenied(w);
    if (!Allowed(w)) return true;
    if (!s.denyMade) {
        bool all = true;
        for (int i = 0; i < kDenyN; ++i) {
            if (!s.deny[i].valid()) g.fname(&s.deny[i], kDeny[i], 0);  // FNAME_Find: 0 = no such class in the game
            all = all && s.deny[i].valid();
        }
        s.denyMade = all;  // a class not loaded yet is asked again at the next build
    }
    for (const uint8_t* c = Ptr(w, kObjClass); c; c = Ptr(c, kStructSuper)) {
        const NameId n = NameOf(c);
        for (int i = 0; i < kDenyN; ++i)
            if (s.deny[i].valid() && n == s.deny[i]) return true;
    }
    return false;
}
// a widget's UMG children: a user widget's tree root, a panel's slot contents (in slot order)
int Children(void* w, void** out, int max)
{
    if (testChildren) return testChildren(w, out, max);
    const ClsInfo c = InfoOf(Ptr(w, kObjClass));
    int n = 0;
    if (c.tree >= 0) {
        void* const wt = Ptr(w, static_cast<size_t>(c.tree));
        const ClsInfo& t = InfoOf(Ptr(wt, kObjClass));
        void* const r = wt && t.root >= 0 ? Ptr(wt, static_cast<size_t>(t.root)) : nullptr;
        if (r && n < max) out[n++] = r;
    }
    if (c.slots >= 0) {
        uint8_t* data = nullptr;
        int32_t num = 0;
        Rd(static_cast<uint8_t*>(w) + c.slots, &data), Rd(static_cast<uint8_t*>(w) + c.slots + 8, &num);
        for (int i = 0; data && i < num && i < 4096 && n < max; ++i) {
            void* const slot = Ptr(data, static_cast<size_t>(i) * 8);
            const ClsInfo& sc = InfoOf(Ptr(slot, kObjClass));
            void* const content = slot && sc.content >= 0 ? Ptr(slot, static_cast<size_t>(sc.content)) : nullptr;
            if (content) out[n++] = content;
        }
    }
    return n;
}
// the selection walk: widgets in pre-order with their parent; a subtree is clean when no widget in it is denied; the
// roots are the clean subtrees whose parent is not clean (the page itself never: it is taken at the open as stock).
// The walk's arrays are the current set's (Held).
uint32_t HashOf(const void* p)
{
    const uint64_t v = reinterpret_cast<uint64_t>(p) >> 3;
    return static_cast<uint32_t>((v * 0x9E3779B97F4A7C15ull) >> 40) & (kHash - 1);
}
bool walkCut = false;
int Walk(void* page)
{
    walkCut = false;
    int stack[512], sp = 0;
    hp->nNode = 0;
    hp->node[hp->nNode] = page, hp->parent[hp->nNode] = -1, ++hp->nNode;
    stack[sp++] = 0;
    void* ch[256];
    while (sp > 0) {
        const int i = stack[--sp];
        const int n = Children(hp->node[i], ch, 256);
        if (n >= 256) walkCut = true;
        const int first = hp->nNode;
        for (int k = 0; k < n; ++k) {
            if (hp->nNode >= kMaxTree) {
                walkCut = true;
                break;
            }
            hp->node[hp->nNode] = ch[k], hp->parent[hp->nNode] = i, ++hp->nNode;
        }
        for (int k = hp->nNode - 1; k >= first; --k) {  // first child's subtree first: pre-order
            if (sp >= 512) {
                walkCut = true;
                break;
            }
            stack[sp++] = k;
        }
    }
    // children always have larger indices than their parent: the clean flags bottom-up over the parent links
    for (int i = 0; i < hp->nNode; ++i) hp->clean[i] = !Denied(hp->node[i]);
    hp->clean[0] = false;
    for (int& x : hp->hashIx) x = -1;
    for (int i = 0; i < hp->nNode; ++i) {
        uint32_t k = HashOf(hp->node[i]);
        while (hp->hashIx[k] >= 0) k = (k + 1) & (kHash - 1);
        hp->hashIx[k] = i;
    }
    for (int i = hp->nNode - 1; i > 0; --i)
        if (!hp->clean[i]) hp->clean[hp->parent[i]] = false;
    return hp->nNode;
}
// the node index of w (-1: not in the last walk); is node i inside the subtree of node r
int IndexOf(void* w)
{
    if (!hp->nNode) return -1;  // a set that was never walked
    for (uint32_t k = HashOf(w), d = 0; d < kHash && hp->hashIx[k] >= 0; k = (k + 1) & (kHash - 1), ++d)
        if (hp->node[hp->hashIx[k]] == w) return hp->hashIx[k];
    return -1;
}
bool InSubtree(int i, int r)
{
    for (int d = 0; i >= 0 && d < 512; ++d, i = hp->parent[i])
        if (i == r) return true;
    return false;
}
// UWidget::Slot and UPanelSlot::Parent (both UPROPERTY, UE 5.3 Widget.h / PanelSlot.h), for the guarded set. Read once; every build checks
// them on its own walk: a widget in a panel must lead to that panel.
int oSlot = -1, oParent = -1;
void* ParentOf(void* w)  // the panel a widget hangs in; nullptr: none, or not known
{
    if (g_testOn) return testParent ? testParent(w) : nullptr;
    void* const slot = oSlot > 0 ? Ptr(w, static_cast<size_t>(oSlot)) : nullptr;
    return slot && oParent > 0 ? Ptr(slot, static_cast<size_t>(oParent)) : nullptr;
}
bool ParentsKnown()  // after Walk
{
    if (g_testOn) return true;
    for (int i = 1; i < hp->nNode; ++i) {
        void* const up = hp->node[hp->parent[i]];
        if (IsUserWidget(up)) continue;  // the root of a user widget's tree hangs in no slot
        if (oSlot <= 0 || oParent <= 0) {
            static NameId nSlot, nParent;
            if (!nSlot.valid()) g.fname(&nSlot, L"Slot", 0);
            if (!nParent.valid()) g.fname(&nParent, L"Parent", 0);
            if (!nSlot.valid() || !nParent.valid()) return false;
            oSlot = PropOffset(Ptr(hp->node[i], kObjClass), nSlot);
            void* const slot = oSlot > 0 ? Ptr(hp->node[i], static_cast<size_t>(oSlot)) : nullptr;
            oParent = slot ? PropOffset(Ptr(slot, kObjClass), nParent) : -1;
        }
        if (ParentOf(hp->node[i]) == up) return true;
        oSlot = oParent = -1;
        return false;
    }
    return true;  // no panel at all: nothing can be added to one
}
int32_t SharedOf(const uint8_t* ctrl)
{
    int32_t n = 0;
    return ctrl && Rd(ctrl + 8, &n) ? n : 0;
}
// TSharedRef's release: the last shared reference destroys the object (controller vtable[0]), the last weak deletes it
void Unpin(Root& r)
{
    uint8_t* const c = r.ctrl;
    r.obj = nullptr, r.ctrl = nullptr;
    if (!c) return;
    using CtrlFn = void (*)(uint8_t*);
    using CtrlDelFn = void (*)(uint8_t*, uint32_t);
    if (_InterlockedDecrement(reinterpret_cast<volatile long*>(c + 8)) == 0) {
        void** const vt = *reinterpret_cast<void***>(c);
        reinterpret_cast<CtrlFn>(vt[0])(c);
        if (_InterlockedDecrement(reinterpret_cast<volatile long*>(c + 12)) == 0) reinterpret_cast<CtrlDelFn>(vt[1])(c, 1);
    }
}
void Stop(const char* why)
{
    SetOff();  // the map's and the tab page's together: what one met, the other would meet; the container's alone
    Log("[pageahead] %s: %s: off for this session", KeyName(), why);
}
// S3-1's liveness: as Live, but a serial of 0 at the build only means none was handed out yet (UE gives an object its weak
// serial on the first weak pointer to it, later): then the slot's object pointer and flags decide (game check 2026-12-14:
// 52 of 112 roots of a dropped spare got a serial meanwhile and were wrongly taken for gone)
bool LiveSl(const Weak& w)
{
    if (g_testOn || w.serial != 0) return Live(w);
    uint8_t* const it = ItemAt(w.index);
    int32_t f = 0;
    return w.obj && it && Ptr(it, 0) == w.obj && Rd(it + kItemFlags, &f) && !(f & (kItemGarbage | kItemUnreachable));
}
// is the Slate a widget's MyWidget names still alive (a shared reference left)
bool MyAlive(const void* w)
{
    if (s.myOff < 0 || g_testOn) return false;
    uint8_t* const ctrl = Ptr(w, static_cast<size_t>(s.myOff) + 8);
    return ctrl && SharedOf(ctrl) > 0;
}
// the kept page's parts lived before: one of them still has Slate of the last opening (a part that dies late). A build now would mix the two
bool OldSlate(void* w) { return g_testOn ? w == testOldSlate : HasSlate(w) || MyAlive(w); }
// was this user widget below the root added after the build? Then the change's own scripts added it, it was taken at once (its panel had Slate)
// and its start script ran, so its end script must run too. Only while the set is handed out (before that no script of the page has run, and a
// queued root's walk is gone), or once a widget was seen being added to the kept page (AddedTo).
bool AddedSince(const Root& r, void* o) { return (hp->armed || hp->added) && r.rec1 > r.rec0 && IndexOf(o) < 0; }
// a root's Slate given back (see above); game thread
void ReleaseRoot(Root& r)
{
    ++hp->c.released;
    if (r.ctrl && !LiveSl(r.wk)) {  // S3-1: the widget went (garbage): touch nothing, its widgets' memory may be gone; our reference stays (leaked, counted)
        ++s.leaked;
        Log("[pageahead] %s: a held subtree's root is gone: its Slate left alone", KeyName());
        r.obj = r.ctrl = nullptr;
        return;
    }
    for (int k = r.rec0; k < r.rec1; ++k) Restore(hp->rec[k]);  // the widgets' own pointers back first (ResetWidget's view)
    if (testRelease) {
        testRelease(r.w);
        r.obj = r.ctrl = nullptr;
        return;
    }
    if (!r.ctrl) return;
    // A kept page's user widget that something took out of the panel meanwhile is not in the tree any more, but its Slate still hangs in ours: the same for it.
    // (1) every nested user widget's SObjectWidget loses its object, so its teardown routes no NativeDestruct; (2) UMG's
    // own release on the root and on each of those user widgets (SObjectWidget::ResetWidget would have released a user
    // widget's content with ReleaseSlateResources(true), and UPanelSlot leaves user-widget contents to it: with (1) that
    // falls to us); (3) our reference. A user widget the change's scripts added (AddedSince) keeps its object: its Slate goes with (3) and its
    // end script runs then, as when the game rebuilds a panel
    const int n = CollectTree(r.w, g_tree, kMaxTree);
    static void* uw[kMaxTree];  // game thread only
    int nu = 0;
    int all = n;
    for (int k = r.rec0; hp->kept && k < r.rec1; ++k) {
        const Rec& x = hp->rec[k];
        if (x.what != 1 || !RecLive(x) || !IsUserWidget(x.w)) continue;
        int i = 0;
        while (i < all && g_tree[i] != x.w) ++i;
        if (i == all && all < kMaxTree) g_tree[all++] = x.w;
    }
    for (int i = 0; i < all; ++i) {
        void* const o = g_tree[i];
        if (!IsUserWidget(o) || AddedSince(r, o)) continue;
        uw[nu++] = o;
        uint8_t* const sw = Ptr(o, static_cast<size_t>(g.gcOff));
        uint8_t* const sc = Ptr(o, static_cast<size_t>(g.gcOff) + 8);
        if (!sw || SharedOf(sc) <= 0 || Ptr(sw, static_cast<size_t>(s.wobj)) != o) continue;
        *reinterpret_cast<void**>(sw + s.wobj) = nullptr;
    }
    __try {
        reinterpret_cast<RelFn>((*reinterpret_cast<void***>(r.w))[s.vtRelease / 8])(r.w, true);
        for (int i = 0; i < nu; ++i)
            if (uw[i] != r.w) reinterpret_cast<RelFn>((*reinterpret_cast<void***>(uw[i]))[s.vtRelease / 8])(uw[i], true);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("[pageahead] %s: ReleaseSlateResources faulted: off for this session, with the other pages' Slate ahead", KeyName());
        s.stopped = true;
    }
    Unpin(r);
    // S2-4: every widget of the subtree must now be without Slate, so a later take rebuilds and constructs it as stock
    int alive = 0;
    for (int k = r.rec0; k < r.rec1; ++k)
        if (hp->rec[k].what == 1 && RecLive(hp->rec[k]) && MyAlive(hp->rec[k].w)) ++alive;
    if (alive) {
        s.stillSlate += static_cast<uint64_t>(alive);
        Stop("a given-back widget kept its Slate");
    }
}
// queue every root of the held set (page: un-root it once they are all released); the set is cleared. Only for a spare
// that was never handed out (its widgets are in no live tree); the records' pairs go back at once
void QueueAll(const Weak& page, bool unroot)
{
    int last = -1;
    for (int i = 0; i < hp->n; ++i) {
        Root& r = hp->r[i];
        if (LiveSl(r.wk))  // a root that went: its widgets' memory may be gone
            for (int k = r.rec0; k < r.rec1; ++k) Restore(hp->rec[k]);
        if (r.done || !r.ctrl) continue;
        if (nRel >= kMaxRel) {  // no room: release now (never leave a pinned tree without an owner)
            ReleaseRoot(r);
            continue;
        }
        rel[nRel] = Rel{};
        rel[nRel].r = r, rel[nRel].set = SetNow();
        rel[nRel].r.rec0 = rel[nRel].r.rec1 = 0;  // the records are gone with the set
        last = nRel++;
    }
    if (unroot) {
        if (last >= 0) rel[last].page = page, rel[last].unroot = true;
        else SetRoot(page, false);
    }
    ResetHeld();
}
// frame end: a few queued releases (the rest next frame); the page's RootSet clear after its last root
void ReleaseSome(int budget, double maxMs = 1e9)
{
    int done = 0;
    double ms = 0;
    const uint64_t t0 = NowUs();
    Cnt* c = nullptr;
    while (nRel > 0 && done < budget && (!done || ms < maxMs)) {
        c = &hs[rel[0].set].c;
        Rel x = rel[0];
        memmove(rel, rel + 1, sizeof(Rel) * static_cast<size_t>(nRel - 1));
        --nRel;
        {
            const Use u(x.set);
            ReleaseRoot(x.r);
        }
        // without asking whether the page still lives, as the map's path does (S3-2): a page marked as garbage meanwhile would stay rooted for the
        // session. A rooted object is never freed, so the slot is still its own (SetRoot looks)
        if (x.unroot) SetRoot(x.page, false);
        ++done;
        ms = g_testOn ? done * testRelMs : static_cast<double>(NowUs() - t0) / 1000.0;
    }
    if (c) c->relMs = ms, c->relWorstMs = std::max(c->relWorstMs, ms);
}
// a kept page's Slate given back over several frame ends, straight from the set (never through the queue above): until its turn a subtree's
// widgets look as without Slate, so a take in between is the game's own; after its turn they are without. true = all gone, the set is free
bool GiveSome(int budget, double maxMs)
{
    int done = 0, left = 0;
    double ms = 0;
    const uint64_t t0 = NowUs();
    for (int i = 0; i < hp->n; ++i) {
        if (!hp->r[i].ctrl) continue;
        if (done >= budget || (done && ms >= maxMs)) {
            ++left;
            continue;
        }
        ReleaseRoot(hp->r[i]);
        ++done;
        ms = g_testOn ? done * testRelMs : static_cast<double>(NowUs() - t0) / 1000.0;
    }
    if (done) hp->c.relMs = ms, hp->c.relWorstMs = std::max(hp->c.relWorstMs, ms);
    if (left) return false;
    ResetHeld();
    return true;
}
// The guard of a set (the waiting tab page's, worker invslate 2026-12-25; the container's too). The game takes a page's parts one after the other, and a part's
// start script runs before the next part's RebuildWidget. Such a script may write to a widget of a later part: add a child, set a text or a
// look. The game's RebuildWidget of that later part then sees the write; Slate made ahead did not. So the memory of every object below a
// held root (the page's fresh image, per subtree: ImageOf's walk and hash) is noted right after its Slate was made, and compared right
// before the root's take: any change = that subtree's Slate is given back there and the game builds it as always. Writes to the page between
// the build and the hand-out are the page's own check (ImageSame); this one covers the scripts of the change itself.
ImgRec subImg;  // ImageOf's record for one subtree (scratch)
void NoteRoot(Root& r)
{
    r.image = 0, r.seg0 = r.seg1 = hp->nSeg;
    int n = 0;
    const uint64_t im = ImageOf(r.w, &n, subImg);
    if (g_testImage) {
        r.image = im;
        return;
    }
    if (!im || hp->nSeg + subImg.n > kMaxSeg) return;  // not known: its take gives it back
    memcpy(hp->seg + hp->nSeg, subImg.seg, sizeof(ImgSeg) * static_cast<size_t>(subImg.n));
    hp->nSeg += subImg.n;
    r.seg1 = hp->nSeg, r.image = im;
}
bool RootSame(const Root& r)
{
    if (!r.image) return false;
    if (g_testImage) {
        int n = 0;
        return g_testImage(r.w, &n) == r.image;
    }
    uint64_t h = 0;
    return SegHashOf(hp->seg + r.seg0, r.seg1 - r.seg0, &h) && h == r.image;
}
double EstMs()
{
    double m = 0;
    for (double x : s.est) m = x > m ? x : m;
    return 1.25 * (m > 0 ? m : 8.0);  // before any build: the probe's page Slate take (7.4 ms at 112 markers) rounded up
}
bool Wanted() { return ModeNow() != 0 && s.found && !Stopped(); }
bool BuiltFor(const void* page) { return page && hp->page == page; }
constexpr const char* kLateSlate = "a part still has the last opening's drawing objects";
// one build for the held map spare (frame end; behind a loading screen or an idle map frame); nullptr = built
const char* Build(Spare& sp, bool idle)
{
    void* const page = sp.w.obj;
    if (Stopped()) return "stopped for this session";
    if (!page) return "no spare";
    if (hp->page || hp->armed) return "a Slate set is still held";
    if (testTake == nullptr && !Patch()) {
        s.stopped = true;
        return "the tail could not be pointed at the thunks";
    }
    if (!Live(sp.w) || HasSlate(page)) return "the spare is gone or has Slate";
    const uint64_t t0 = NowUs();
    ImgRec& img = hp->img ? *hp->img : g_mapImg;
    if (!ImageSame(page, sp.image, sp.treeN, img)) return "the spare changed since it was made";
    nAllowMemo = 0;
    const int nn = Walk(page);
    if (walkCut) return "the widget tree is larger than the selection walk's caps";
    // the roots, in walk order
    ResetHeld();
    if (hp->kept)  // every widget, not only the roots: an old one that dies later would take the new one's pointers with it
        for (int i = 1; i < nn; ++i)
            if (OldSlate(hp->node[i])) return kLateSlate;  // not a fault: asked again later
    for (int i = 1; i < nn && hp->n < kMaxRoots; ++i) {
        if (!hp->clean[i] || hp->clean[hp->parent[i]]) continue;
        if (!testHasSlate && !testTake && (HasSlate(hp->node[i]) || MyAlive(hp->node[i]))) {  // MyWidget: any widget (S3-3)
            ResetHeld();
            Stop("a widget of the spare already had Slate");
            return "a widget of the spare already had Slate";
        }
        hp->r[hp->n] = Root{};  // a slot of an earlier set: no stale done flag or reference
        hp->r[hp->n].w = hp->node[i];
        hp->r[hp->n].wk = g_testOn ? Weak{hp->node[i], 0, 0} : WeakOf(hp->node[i]);
        hp->r[hp->n].node = i;
        ++hp->n;
    }
    if (!hp->n) {
        ResetHeld();
        return "no subtree without an activatable or excluded widget";
    }
    if (hp->guard && !ParentsKnown()) {
        ResetHeld();
        return "the panel of a widget cannot be read";
    }
    hp->page = page;
    s.overflow = false;
    recThread = GetCurrentThreadId();
    const size_t mem0 = g_testOn ? 0 : PrivateBytes();
    const char* bad = nullptr;
    for (int i = 0; i < hp->n && !bad; ++i) {
        Root& r = hp->r[i];
        r.rec0 = hp->nRec;
        s.recording = true;
        if (testTake) {
            testTake(r.w);
            r.obj = static_cast<uint8_t*>(r.w), r.ctrl = static_cast<uint8_t*>(r.w);
        } else {
            uint8_t* ref[2] = {nullptr, nullptr};
            __try {
                s.take(r.w, ref);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                bad = "TakeWidget faulted";
            }
            r.obj = ref[0], r.ctrl = ref[1];
            r.shared = SharedOf(r.ctrl);
        }
        s.recording = false;
        r.rec1 = hp->nRec;
        if (bad) break;
        if (!r.ctrl && !testTake) bad = "TakeWidget returned no Slate";
        else if (s.overflow) bad = "more held calls than room";
        else if (r.rec1 - r.rec0 < 2 || hp->rec[r.rec1 - 1].w != r.w || hp->rec[r.rec1 - 1].what != 1)
            bad = "the root's own calls are not the last held ones";
        for (int k = r.rec0; k < r.rec1 && !bad; ++k)
            if (!InSubtree(IndexOf(hp->rec[k].w), r.node)) bad = "a held call for a widget outside the subtree";
            else if (hp->kept && !hp->rec[k].wk.obj) bad = "a widget that cannot be watched";
        hp->widgets += (r.rec1 - r.rec0) / 2;
    }
    s.recording = false;
    if (bad) {
        // give everything back now (we are at a frame end) and stop: the build met something it does not know
        for (int i = 0; i < hp->n; ++i)
            if (hp->r[i].ctrl) ReleaseRoot(hp->r[i]);
        for (int k = 0; k < hp->nRec; ++k) Restore(hp->rec[k]);
        ResetHeld();
        Stop(bad);
        return bad;
    }
    // which root each walked widget belongs to (S3-4: a nested widget taken before its root)
    for (int i = 0; i < nn; ++i) hp->rootOf[i] = -1;
    for (int i = 0; i < hp->n; ++i) hp->rootOf[hp->r[i].node] = i;
    for (int i = 1; i < nn; ++i)
        if (hp->rootOf[i] < 0 && hp->parent[i] >= 0) hp->rootOf[i] = hp->rootOf[hp->parent[i]];
    if (hp->guard)
        for (int i = 0; i < hp->n; ++i) NoteRoot(hp->r[i]);
    // the fresh image now includes the Slate pointers: from here any write to the spare refuses the hand-out as before
    if (!hp->kept) sp.image = ImageOf(page, &sp.treeN, img);  // the kept page is the game's: it may write to it, each subtree has its own check
    const double ms = (NowUs() - t0) / 1000.0;
    ++hp->c.builds;
    if (idle) ++s.idleBuilds, s.est[s.estAt++ & 3] = ms;
    hp->c.roots += static_cast<uint64_t>(hp->n), hp->c.recs += static_cast<uint64_t>(hp->nRec);
    hp->c.lastMs = ms, hp->c.lastRoots = hp->n, hp->c.lastWidgets = hp->widgets, hp->c.lastRecs = hp->nRec;
    hp->c.lastMb = g_testOn ? 0 : (static_cast<double>(PrivateBytes()) - static_cast<double>(mem0)) / 1048576.0;
    if (SetNow() == kSetCont) {
        if (hp->c.builds <= 3)
            Log("[container] drawing objects of the closed container menu made ahead: %d subtrees, %d widgets (%d held calls) of %d, %.2f ms, %+.1f MB", hp->n, hp->widgets, hp->nRec, nn, ms, hp->c.lastMb);
    } else if (SetNow() == kSetTab) {
        if (ModeNow() >= 2 || hp->c.builds <= 3)
            Log("[tabpage] waiting page's Slate built ahead: %d subtrees, %d widgets (%d held calls) of %d, %.2f ms, %+.1f MB", hp->n, hp->widgets, hp->nRec, nn, ms, hp->c.lastMb);
    } else if (ModeNow() >= 2 || hp->c.builds <= 3)
        Log("[pageahead] map spare's Slate built ahead%s: %d subtrees, %d widgets (%d held calls) of %d, %.2f ms, %+.1f MB",
            idle ? " (idle menu frame)" : "", hp->n, hp->widgets, hp->nRec, nn, ms, hp->c.lastMb);
    return nullptr;
}
// the hand-out: replay at each root's take in this open
void Arm(void* page)
{
    if (!BuiltFor(page)) return;
    hp->armed = true;
    hp->armedFrames = 0;
    hp->c.replayMsOpen = 0;
}
// A take of a widget the build did not see, in the change (guarded set). UPanelWidget::AddChild builds the child at once when the panel has Slate
// (UE 5.3, OnSlotAdded > BuildSlot > TakeWidget). In the game a panel has none before its part of the page is built, and the child is built with
// it. Two cases by the panel the widget hangs in:
//   - its part is not taken yet: the child's start script ran too early, and it runs again when the part is given back (it was written to) and the
//     game builds it. Its end script runs in between (AddedSince). Not the game's sequence, so both Slate keys stop for the session;
//   - its part's held calls are being made and the panel's turn has not come: the start script runs once, but earlier than in the game. Counted.
// A widget below the panel's own children whose script runs right now finds the panel with Slate in the game too: nothing to count.
void NoteAdded(void* self)
{
    void* p = self;
    int ix = -1;
    for (int d = 0; ix < 0 && d < 64; ++d) {
        p = ParentOf(p);
        if (!p) return;
        ix = IndexOf(p);
    }
    const int ri = ix >= 0 ? hp->rootOf[ix] : -1;
    if (ri < 0) return;
    const Root& r = hp->r[ri];
    if (!r.done) {
        ++hp->c.earlyAdds;
        SetOff();
        Log("[pageahead] %s: a widget was added to a part of the page before the game took that part (counted; %s: off for this session)", MomentName(), KeyName());
        return;
    }
    if (hp->replay < r.rec0 || hp->replay >= r.rec1 || InSubtree(IndexOf(hp->rec[hp->replay].w), ix)) return;
    for (int k = r.rec0; k < hp->replay; ++k)
        if (hp->rec[k].w == p && hp->rec[k].what == 1) return;  // the panel's turn is over
    if (hp->c.partAdds++ < 3) Log("[pageahead] %s: a widget was added to a panel of the same part before that panel's turn: its start script ran earlier than in the game", MomentName());
}
// The kept page while it is closed (nothing handed out): is self, about to be taken, one of the held widgets (1), or a new child of a held
// panel (2: that panel has Slate, so the child is built and its start script runs now; in the game it would come with the next opening)?
// Asked at every take of the game, so only the panel self hangs in is looked at: a new child is always taken before what is below it.
int AddedTo(void* self)
{
    if (!hp->page || hp->armed) return 0;
    const int ix = IndexOf(self);
    if (ix >= 0) return hp->rootOf[ix] >= 0 && hp->r[hp->rootOf[ix]].ctrl ? 1 : 0;
    void* const p = ParentOf(self);
    const int up = p ? IndexOf(p) : -1;
    if (up < 0 || hp->rootOf[up] < 0 || !hp->r[hp->rootOf[up]].ctrl) return 0;
    ++hp->c.earlyAdds;
    hp->added = true;
    return 2;
}
// MenuPrebuildLoad's TakeWidget_Private detour, before the original (game thread): a root's own pair back, so the take
// finds its Slate (its children stay aside until their held calls); a nested widget taken before its root is counted
void BeforeTake1(void* self)
{
    if (!hp->armed || s.recording || GetCurrentThreadId() != recThread) return;
    for (int i = 0; i < hp->n; ++i) {
        Root& r = hp->r[i];
        if (r.w != self) continue;
        if (!r.done && hp->guard && !RootSame(r)) {  // written to since its Slate was made: given back here, the take builds it as the game does
            ++hp->c.changed;
            if (r.ctrl) ReleaseRoot(r);
            r.done = true;
            return;
        }
        if (!r.done) Restore(hp->rec[r.rec1 - 1]);
        return;
    }
    const int ix = IndexOf(self);
    if (ix < 0 && hp->guard) return NoteAdded(self);
    const int ri = ix >= 0 ? hp->rootOf[ix] : -1;
    if (ri >= 0 && !hp->r[ri].done) {  // S3-4: its Slate back so it is taken once (built ahead), its calls stay with the root
        ++hp->c.earlyTakes;
        for (int k = hp->r[ri].rec0; k < hp->r[ri].rec1; ++k)
            if (hp->rec[k].w == self && hp->rec[k].what == 1) Restore(hp->rec[k]);
        Log("[pageahead] %s: a widget of a held subtree was taken before its root (counted; the lever stops after this open)", MomentName());
        SetOff();
    }
}
void BeforeTake(void* self)
{
    for (int i = 0; i < kSets; ++i)
        if (hs[i].armed) {
            const Use u(i);
            BeforeTake1(self);
        }
}
// after the original returned (game thread)
void AfterTake1(void* self)
{
    if (!hp->armed || s.recording || GetCurrentThreadId() != recThread) return;  // recThread: the game thread of the build
    if (self == hp->page) {
        // the page's own take returned: every root it reached was replayed; the others are given back now
        int left = 0;
        for (int i = 0; i < hp->n; ++i) left += hp->r[i].done ? 0 : 1;
        hp->c.notAdopted += static_cast<uint64_t>(left);
        hp->c.lastReplayMs = hp->c.replayMsOpen;
        hp->c.lastRoots = hp->n;
        if (ModeNow() >= 2 || left)
            Log("[pageahead] %s: %d of %d Slate subtrees adopted, held calls made %.2f ms%s", MomentName(), hp->n - left, hp->n, hp->c.replayMsOpen,
                left ? "; the rest given back now (a later take builds them as stock)" : "");
        for (int i = 0; i < hp->n; ++i)  // now, not at the frame end: a take of one before then would skip its held calls
            if (!hp->r[i].done && hp->r[i].ctrl) ReleaseRoot(hp->r[i]);
        ResetHeld();
        return;
    }
    for (int i = 0; i < hp->n; ++i) {
        Root& r = hp->r[i];
        if (r.w != self || r.done) continue;
        const uint64_t t0 = NowUs();
        r.done = true;
        Stash(hp->rec[r.rec1 - 1]);  // the root's pair aside again until its own SynchronizeProperties
        for (int k = r.rec0; k < r.rec1; ++k) {
            Rec& x = hp->rec[k];
            hp->replay = k;
            if (x.what == 0)  // stock: MyWidget is set right before the widget's SynchronizeProperties
                for (int m = k + 1; m < r.rec1; ++m)
                    if (hp->rec[m].w == x.w && hp->rec[m].what == 1) {
                        Restore(hp->rec[m]);
                        break;
                    }
            if (testTake) {
                (x.what ? RebuiltThunk : SyncThunk)(x.w);  // recording is off: the fake's vtable
                continue;
            }
            Call(x.w, x.what);
        }
        hp->replay = -1;
        for (int k = r.rec0; k < r.rec1; ++k) Restore(hp->rec[k]);  // none left aside (a widget without a Sync record)
        if (testTake) r.obj = r.ctrl = nullptr;
        else Unpin(r);  // the take's return value holds the Slate now, then the parent's slot
        ++hp->c.adopted, ++hp->c.replays;
        hp->c.replayMsOpen += (NowUs() - t0) / 1000.0;
        return;
    }
}
void AfterTake(void* self)
{
    for (int i = 0; i < kSets; ++i)
        if (hs[i].armed) {
            const Use u(i);
            AfterTake1(self);
        }
}
// a spare found gone: its roots given back now (their widgets are in no live tree)
void ReleaseNow(const void* page)
{
    if (!BuiltFor(page) || hp->armed) return;
    for (int i = 0; i < hp->n; ++i)
        if (hp->r[i].ctrl) ReleaseRoot(hp->r[i]);
    ResetHeld();
}
// the kept page was taken past us (it has Slate, but its held subtrees were not adopted): its state is not known, so nothing of it is touched
void Forget()
{
    s.leaked += static_cast<uint64_t>(hp->n);
    Stop("the page was taken without its held subtrees being adopted");
    ResetHeld();
}
bool OnDrop(const Weak& w)
{
    if (!BuiltFor(w.obj) || hp->armed) return false;
    QueueAll(w, true);
    return true;
}
// frame end (game thread): queued releases; an armed set whose page was never taken
void FrameEnd1()
{
    if (hp->armed && ++hp->armedFrames > 120) {
        ++hp->c.armedLost;
        // S2-2: give back now, not at a later frame end (the page could be taken in between and adopt unconstructed
        // Slate); a page that has Slate already was taken past us: its state is unknown, so touch nothing and stop
        const bool pageTaken = !g_testOn && (HasSlate(hp->page) || MyAlive(hp->page));
        if (pageTaken) {
            s.leaked += static_cast<uint64_t>(hp->n);
            Stop("the handed-out page was taken without its held subtrees being adopted");
        } else {
            Log("[pageahead] %s: the page's take did not come within 120 frames: its Slate subtrees given back", MomentName());
            for (int i = 0; i < hp->n; ++i)
                if (!hp->r[i].done && hp->r[i].ctrl) ReleaseRoot(hp->r[i]);
        }
        ResetHeld();
    }
}
void FrameEnd()
{
    static int held = 0;
    if (nRel > 0 && rel[0].set == kSetTab) {  // in an open menu, the next page may be on its way (this frame's work counts it: pt::FrameMs)
        if ((g_testOn ? testEdgeUs : g.edgeUs) >= kRelEdgeUs && held < kRelHoldFrames) ++held;
        else held = 0, ReleaseSome(kRelPerFrame, kRelMs);
    } else {
        held = 0;
        ReleaseSome(kRelPerFrame);
    }
    for (int i = 0; i < kSets; ++i) {
        const Use u(i);
        FrameEnd1();
    }
}
}  // namespace sl

// ---- the bind hold. UUserWidget::NativeOnInitialized binds the widget class's input events on the owning player
// controller's InputComponent (UInputDelegateBinding::BindInputDelegates -> UEnhancedInputComponent::BindAction, which
// appends a TUniquePtr<FEnhancedInputActionEventBinding> to EnhancedActionEventBindings; UE 5.3 UserWidget.cpp 1444-1450,
// EnhancedInputActionDelegateBinding.cpp 13-25, EnhancedInputComponent.h 436-441). Around our create the component's bytes
// are compared: exactly one TArray header may change, by entries appended at its end that are pointers to objects with a
// vtable in the exe; those entries are moved into the spare and Num set back (the component then is as before the build:
// the spare reacts to no input). At the hand-out they are appended again at the end, which is where the game's own create
// at that moment puts them. Anything else changed: the build is not kept and map spares stop for the session.
struct CompSnap {
    uint8_t* comp = nullptr;
    int size = 0;
    uint8_t b[kSnapBytes];
    int nArr = 0;
    int off[kSnapArrays];
    int num[kSnapArrays];
    uint64_t el[kSnapArrays][kSnapElems];
};
CompSnap g_snap;
constexpr int kEmptyArr = 1 << 16;  // HoldBinds: ids of empty arrays (offset + this)
uint8_t g_after[kSnapBytes];
bool (*g_testVt)(uint64_t vt) = nullptr;
bool VtInExe(uint64_t vt)
{
    if (g_testVt) return g_testVt(vt);
    return (vt & 7) == 0 && Game().rdata.Contains(reinterpret_cast<const void*>(vt));
}
bool ReadBytes(const uint8_t* p, uint8_t* out, int n)
{
    __try {
        memcpy(out, p, static_cast<size_t>(n));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// size: the component's object size (its class's PropertiesSize); false = cannot be compared
bool SnapComp(uint8_t* comp, int size, CompSnap& s)
{
    s.comp = comp, s.size = size, s.nArr = 0;
    if (!comp || size < 0x40 || size > kSnapBytes || !ReadBytes(comp, s.b, size)) return false;
    for (int o = 0x28; o + 16 <= size; o += 8) {
        uint64_t ptr;
        int32_t num, max;
        memcpy(&ptr, s.b + o, 8), memcpy(&num, s.b + o + 8, 4), memcpy(&max, s.b + o + 12, 4);
        if (num < 0 || num > max || max > (1 << 20) || (ptr & 7) || ((ptr != 0) != (max > 0))) continue;
        if (!ptr && !num && !max) continue;  // an empty array (or zero bytes): no slot; HoldBinds sees a change in one
        if (s.nArr == kSnapArrays) return false;  // more array-shaped fields than we compare: do not guess
        const int j = s.nArr;
        const int lead = num < kSnapElems ? num : kSnapElems;
        if (lead && !ReadBytes(reinterpret_cast<const uint8_t*>(ptr), reinterpret_cast<uint8_t*>(s.el[j]), lead * 8)) continue;
        s.off[j] = o, s.num[j] = num;
        ++s.nArr;
    }
    return true;
}
// nullptr = understood (out filled, the entries taken off); else why not (nothing written)
const char* HoldBinds(CompSnap& s, BindStash* out)
{
    *out = BindStash{};
    if (!ReadBytes(s.comp, g_after, s.size)) return "the input component is no longer readable";
    int arr = -1;
    for (int o = 0; o < s.size; ++o) {
        if (g_after[o] == s.b[o]) continue;
        int j = -1;
        for (int i = 0; i < s.nArr && j < 0; ++i)
            if (o >= s.off[i] && o < s.off[i] + 16) j = i;
        if (j < 0 && o >= 0x28) {  // an empty array that got its first entries: its 8-aligned header was all zero
            const int a = 0x28 + ((o - 0x28) & ~7);
            for (int w = a - 8; w <= a && j < 0; w += 8) {
                if (w < 0x28 || w + 16 > s.size || o >= w + 16) continue;
                bool zero = true;
                for (int q = 0; q < 16; ++q) zero = zero && s.b[w + q] == 0;
                uint64_t np;
                int32_t nn, nm;
                memcpy(&np, g_after + w, 8), memcpy(&nn, g_after + w + 8, 4), memcpy(&nm, g_after + w + 12, 4);
                if (zero && np && !(np & 7) && nn > 0 && nn <= nm && nm <= (1 << 20)) j = kEmptyArr + w;  // now a header
            }
        }
        if (j < 0) return "the input component changed outside its arrays";
        if (arr >= 0 && arr != j) return "two of the input component's arrays changed";
        arr = j;
    }
    if (arr < 0) return nullptr;  // nothing bound
    const bool empty = arr >= kEmptyArr;
    const int o = empty ? arr - kEmptyArr : s.off[arr];
    uint64_t ptr;
    int32_t num, max;
    memcpy(&ptr, g_after + o, 8), memcpy(&num, g_after + o + 8, 4), memcpy(&max, g_after + o + 12, 4);
    const int num0 = empty ? 0 : s.num[arr], n = num - num0;
    if (n <= 0 || n > kMaxBinds || max < num || !ptr) return "an input component array changed in another way than by appended entries";
    uint64_t* const data = reinterpret_cast<uint64_t*>(ptr);
    const int lead = num0 < kSnapElems ? num0 : kSnapElems;
    for (int i = 0; i < lead; ++i) {
        uint64_t v = 0;
        if (empty || !Rd(data + i, &v) || v != s.el[arr][i]) return "the input component's earlier entries moved";
    }
    for (int i = 0; i < n; ++i) {
        uint64_t e = 0, vt = 0;
        if (!Rd(data + num0 + i, &e) || !e || (e & 7) || !Rd(reinterpret_cast<const void*>(e), &vt) || !VtInExe(vt))
            return "an appended entry is not a bind object";
        out->e[i] = reinterpret_cast<void*>(e);
    }
    out->comp = s.comp, out->off = o, out->n = n;
    *reinterpret_cast<volatile int32_t*>(s.comp + o + 8) = num0;  // Num back: the entries now live only in the spare
    return nullptr;
}
constexpr const char* kNoRoom = "no room in the input component's array for the page's binds";
// the stash can be appended again (room in the array's allocation: the game never shrinks it on a remove, UE 5.3
// EnhancedInputComponent.cpp 43-65); nullptr = yes
const char* RebindRoom(const BindStash& b)
{
    if (b.n == 0) return nullptr;
    if (!b.comp || b.off < 0) return "the bind stash lost its component";
    uint64_t ptr = 0;
    int32_t num = 0, max = 0;
    if (!Rd(static_cast<uint8_t*>(b.comp) + b.off, &ptr) || !Rd(static_cast<uint8_t*>(b.comp) + b.off + 8, &num) ||
        !Rd(static_cast<uint8_t*>(b.comp) + b.off + 12, &max))
        return "the input component's array is not readable";
    if (!ptr || num < 0 || num > max) return "the input component's array is not as left";
    if (max - num < b.n) return kNoRoom;
    return nullptr;
}
// No room: other pages bound their events since the spare was made (the game never takes a closed page's binds out, so the array only
// grows). The game's own create would grow the array at this moment, inside BindAction (TArray::Add -> ResizeGrow -> FMemory::Realloc);
// the same is done here: a larger buffer of the game's allocator, the entries copied, the old one freed, slack as UE 5.3's
// DefaultCalculateSlackGrow (3/8 more + 16). Game thread, at the same point of the open; nullptr = there is room now.
using MallocFn = void* (*)(size_t size, uint32_t align);
using FreeFn = void (*)(void* p);
MallocFn g_malloc = nullptr;
FreeFn g_freeMem = nullptr;
const char* GrowRoom(const BindStash& b)
{
    if (!g_malloc || !g_freeMem || !b.comp || b.off < 0) return kNoRoom;
    uint8_t* const hdr = static_cast<uint8_t*>(b.comp) + b.off;
    uint8_t* old = nullptr;
    int32_t num = 0, max = 0;
    if (!Rd(hdr, &old) || !Rd(hdr + 8, &num) || !Rd(hdr + 12, &max) || !old || num < 0 || num > max || max > (1 << 20)) return kNoRoom;
    const int32_t need = num + b.n, cap = need + 3 * need / 8 + 16;
    uint8_t* const p = static_cast<uint8_t*>(g_malloc(static_cast<size_t>(cap) * 8, 0));
    if (!p) return kNoRoom;
    if (!ReadBytes(old, p, num * 8)) {
        g_freeMem(p);
        return kNoRoom;
    }
    memcpy(hdr, &p, 8), memcpy(hdr + 12, &cap, 4);
    g_freeMem(old);
    if (g.roomGrown++ < 3) Log("[pageahead] the input component's bind array was full (%d of %d): grown to %d, as the game's own page would", num, max, cap);
    return nullptr;
}
// FMemory::Malloc (exe+0xE268A0 and its copies) and ::Free (exe+0xE26500), both through the same GMalloc; not found: a full array refuses the spare
void FreeBinds(BindStash& b);
void FindMemory(const GameModule& game)
{
    constexpr char kMalloc[] =
        "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 8B DA 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 ?? E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? "
        "48 8B 01 44 8B C3 48 8B D7 48 8B 5C 24 30 48 83 C4 20 5F 48 FF 60 28";
    constexpr char kFree[] =
        "48 85 C9 74 2E 53 48 83 EC 20 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 0C E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8B 01 48 8B "
        "D3 FF 50 48 48 83 C4 20 5B C3";
    constexpr size_t kMallocG = 15, kFreeG = 13;
    const auto m = FindAllCallable(game.text, ParsePattern(kMalloc), "FMemory::Malloc", kMallocG);
    const auto f = FindAllCallable(game.text, ParsePattern(kFree), "FMemory::Free", kFreeG);
    bool same = !m.empty() && !f.empty();
    for (uint8_t* x : m) same = same && RipTarget(x + kMallocG, 3, 7) == RipTarget(m[0] + kMallocG, 3, 7);
    for (uint8_t* x : f) same = same && RipTarget(x + kFreeG, 3, 7) == RipTarget(m[0] + kMallocG, 3, 7);
    g_malloc = same ? reinterpret_cast<MallocFn>(m[0]) : nullptr;
    g_freeMem = same ? reinterpret_cast<FreeFn>(f[0]) : nullptr;
    if (!same) Log("[pageahead] FMemory::Malloc / Free not found by their patterns (%zu / %zu): a full bind array refuses the spare", m.size(), f.size());
}
void Rebind(BindStash& b)
{
    if (b.n == 0) return;
    // the room was tested before the hand-out; a verify run (mode 2) made two stock pages since, whose binds may have used it
    const char* why = RebindRoom(b);
    if (why == kNoRoom) why = GrowRoom(b);
    if (why) {
        Log("[pageahead] the spare's binds could not be put back (%s): deleted, this page's keys do not answer until it is opened again", why);
        FreeBinds(b);
        return;
    }
    uint64_t* data = nullptr;
    int32_t num = 0;
    Rd(static_cast<uint8_t*>(b.comp) + b.off, &data), Rd(static_cast<uint8_t*>(b.comp) + b.off + 8, &num);
    for (int i = 0; i < b.n; ++i) data[num + i] = reinterpret_cast<uint64_t>(b.e[i]);
    *reinterpret_cast<volatile int32_t*>(static_cast<uint8_t*>(b.comp) + b.off + 8) = num + b.n;
    g.bindsHeld += static_cast<uint64_t>(b.n);
    b = BindStash{};
}
// S3-1 (review mappageaheadrev): a dropped spare's held binding objects are deleted as their TUniquePtr would: the first
// virtual of FInputBindingHandle is its destructor (UE 5.3 EnhancedInputComponent.h 125-135), so vtable slot 0 is MSVC's
// scalar deleting destructor; flag 1 = destroy and free. Game thread. A slot outside the exe's code: left (counted).
void (*g_testFreeBind)(void* e) = nullptr;
bool FreeOne(void* e)
{
    __try {
        void* const* const vt = *static_cast<void* const* const*>(e);
        void* const dtor = vt[0];
        if (!Game().text.Contains(dtor)) return false;
        reinterpret_cast<void*(__fastcall*)(void*, unsigned)>(dtor)(e, 1u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void FreeBinds(BindStash& b)
{
    for (int i = 0; i < b.n; ++i) {
        void* const e = b.e[i];
        b.e[i] = nullptr;
        if (!e) continue;
        if (g_testFreeBind) {
            g_testFreeBind(e);
            ++g.bindsFreed;
        } else if (FreeOne(e)) {
            ++g.bindsFreed;
        } else {
            ++g.bindsLeaked;
        }
    }
    b.n = 0;
}

// ---- the idle-map rule (D2, user 2026-12-14: pieces of up to ~6-9 ms from 0.3 s after the open, those frames under 28 ms)
constexpr int kPageMap = 3, kPageSystem = 6;  // the player menu's CurrentPage
constexpr double kIdleBudgetMs = 25.0;  // busy time + the build's estimate stays under this (GpuMenuShotSpare's rule)
constexpr double kIdleCalmMs = 20.0;    // the last 10 frame intervals all this or shorter
constexpr double kIdleDefaultEstMs = 12.0;
constexpr uint64_t kIdleAfterUs = 300000;
struct IdleView {
    bool keyOn = false, idleOn = false, stopped = false, spare = false, known = false, mapShown = false, inTake = false,
         tried = false, sameWorld = false, menu = false, redRisk = false;
    uint64_t sinceOpenUs = 0;
    int calmFrames = 0;
    double busyMaxMs = 0, estMs = 0, nowMs = -1;
};
constexpr const char* kIdleNoRoom = "no room (busy time + the build's estimate over the budget)";
constexpr const char* kIdleRedRisk = "a repeat of the slow build set aside would make a red frame (busy time + it over 28 ms)";
constexpr double kIdleRedMs = 28.0;  // the yardstick's red line: the guard and the back-off use it without margin
const char* IdleRule(const IdleView& v)
{
    if (!v.keyOn || !v.idleOn) return "off";
    if (v.stopped) return "map spares stopped for this session";
    if (v.spare) return "a spare is held";
    if (!v.known) return "the map page not opened yet this session";
    if (!v.menu || !v.mapShown) return "no page of the player menu it may be made on is open";
    if (v.inTake) return "inside a take";
    if (v.tried) return "tried once in this open";
    if (!v.sameWorld) return "not in the world this menu was opened in";
    if (v.sinceOpenUs < kIdleAfterUs) return "too soon after the open";
    if (v.calmFrames < 10) return "the last frames were not calm";
    if (v.busyMaxMs + v.estMs > kIdleBudgetMs) return kIdleNoRoom;
    if (v.nowMs >= 0 && v.nowMs + v.estMs > kIdleBudgetMs) return "no room left in this frame";
    if (v.redRisk) return kIdleRedRisk;
    return nullptr;
}
constexpr double kIdleMargin = 1.25;  // one game check build took 13.9 ms against an estimate of ~11.5 (its frame 28.4 ms)
double IdleStartEstMs() { return g.loadBuildMs > kIdleDefaultEstMs ? g.loadBuildMs : kIdleDefaultEstMs; }  // S3-5: the build behind the last screen
double IdleEstMs(double busyMs = 0)  // busyMs: the frame's work before the build (IdleEstimate::Est)
{
    const double m = g.mapEst.Est(busyMs, kIdleRedMs);
    return kIdleMargin * (m > 0 ? m : IdleStartEstMs());
}
// idleest: an open refused by the estimate alone (its calm frames would fit a build at the default start estimate, 12 ms x
// 1.25) counts toward setting the largest sample aside (idle_estimate.h; with an empty window the last loading-screen build is
// set aside instead); a build is slow when its cost alone would refuse the next try (admission, 1.25 margin), over when busy +
// its cost is over the 28 ms red line (back-off and guard, no margin)
bool IdleBlockedByEstOnly(double busyMaxMs) { return busyMaxMs + kIdleMargin * kIdleDefaultEstMs <= kIdleBudgetMs; }
bool IdleSlow(double busyMaxMs, double ms) { return busyMaxMs + kIdleMargin * ms > kIdleBudgetMs; }
bool IdleOver(double busyMaxMs, double ms) { return busyMaxMs + ms >= kIdleRedMs; }
// S2-2 (review mappageaheadrev): a Lua UI mod (UE4SS) that watches new map pages would see the idle spare while the live
// map is open. MapPageAheadIdle 1 = idle builds unless UE4SS is loaded, 2 = always (the lab's bench runs UE4SS), 0 = never.
bool IdleAllowed(int idle, bool ue4ss) { return idle >= 2 || (idle == 1 && !ue4ss); }
int8_t g_testUe4ss = -1;
bool Ue4ssLoaded()
{
    if (g_testUe4ss >= 0) return g_testUe4ss != 0;
    static uint64_t lastUs = 0;
    static bool loaded = false;
    const uint64_t now = NowUs();
    if (!lastUs || now - lastUs > 5000000) {  // once every 5 s: modules do not come and go in play
        lastUs = now;
        loaded = GetModuleHandleW(L"UE4SS.dll") != nullptr;
    }
    return loaded;
}

// Stage 2b (MenuPageAheadSlate): the CommonUI router hold of design-ready 4.3.
// Open (stage 2b): find in Ghidra (no strings in the shipping exe for these):
//   - UCommonUIActionRouterBase::HandleActivatableWidgetRebuilding (bound by the router's Initialize with
//     UCommonActivatableWidget::OnRebuilding.AddUObject; OnRebuilding is a static multicast broadcast in
//     UCommonActivatableWidget::RebuildWidget, UE 5.3 CommonActivatableWidget.cpp 229-238: find RebuildWidget through the
//     class's vtable, then the static delegate's invocation list -> the router's handler);
//   - the router's Tick (the two Num() tests before ProcessRebuiltWidgets) -> offsets of RebuiltWidgetsPendingNodeAssignment
//     (TArray<TWeakObjectPtr>, 8-byte elements) and PendingWidgetRegistrations (stride from GetOrCreatePendingRegistration);
//   - then: Num of both before a P2 / P3 piece, move the appended tails into the spare's stash after it, append them back
//     at the hand-out in stock order (activatables pre-order, registrations post-order); CommonUI.DumpActivatableTree
//     spare vs stock equal. Until then the Slate stage is refused.
// Found 2026-12-11 (Ghidra, menupageahead; K = read from the binary + the UE 5.3 header's member order, not yet checked at
// run time): UCommonUIActionRouterBase is 0x170 bytes (GetPrivateStaticClassBody call in exe+0x3951990), constructor
// exe+0x3965300 (vtable exe+0x78672E8) zeroes 0x38..0x97 = AnalogCursor 0x38, TickHandle 0x48, PendingWidgetRegistrations
// 0x58 (TArray, element FPendingWidgetRegistration 0x30: weak ptr 8, TArray 16, bool + pad 8, TArray 16),
// RebuiltWidgetsPendingNodeAssignment 0x68 (TArray<TWeakObjectPtr>, 8), RootNodes 0x78, ActiveRootNode 0x88, then makes
// PersistentActions at 0x98. bIsActivatableTreeEnabled is the byte at 0x30. The constructor binds only AHUD::OnShowDebugInfo
// (exe+0x39901A0) and the "showdebug ActionRouter" completion (exe+0x3992980); OnRebuilding is bound in Initialize (a
// vtable slot of USubsystem::Initialize: not identified yet). Still to do: confirm 0x58 / 0x68 from the router's Tick (two
// Num tests before ProcessRebuiltWidgets) and with a run-time dump of a live router (find it as the outer-less object of a
// class whose chain has CommonUIActionRouterBase), then write the hold.
[[maybe_unused]] constexpr size_t kRouterPendingRegs = 0x58, kRouterRebuilt = 0x68, kPendingRegStride = 0x30;  // K, unchecked
bool RouterHoldReady() { return false; }

// Open (G11): the one place where the spare's state is made equal to stock before it is returned. P1 (objects only): the
// spare is in the state CreateInstanceInternal returns it in (Initialize done, no Slate), as a stock page at this point;
// nothing to do. Stage 2b (Slate + Construct ahead): the hidden-panel rule (the hidden item-details panel:
// sub-tab image tile opacity 1 vs 0 with a pre-built page) goes here. Mode 2 logs the hand-out so the MH.sig lines after
// the data command can be compared with a stock open in the same state.
// Stage 2b additions from g11.md (2026-12-11) for when Slate / Construct run ahead: (1) never let the spare's widgets be
// ticked while held (UUMGSequenceTickManager runs a started SelectFadeIn to its end in a long loading-screen frame: the
// likely cause of the sub-tab button 0 "Select" tile opacity 1 vs stock 0); (2) lab-switchable step here: replay button
// 0's SetIsActive / SelectFadeIn state at the hand-out; (3) the MH.sig verify compare ignores DesiredSize of Collapsed
// subtrees (a layout cache, g11.md 4.4).
void MakeStockState(int k, Spare& s)
{
    (void)k;
    UnmarkClosing(s);  // G16 mark off: the page's IsPlayerMenuClosing bytes back to what Initialize left
}

// G16 (a spare must ignore item actions while the live page is open). P1: the spare never ran Construct, where the
// inventory's OnInteractWithItem is bound on VInventoryMenuViewModel (F6), and has no Slate (checked every frame end:
// a spare with Slate is dropped and the key stops). Open (stage 2b): a spare with Construct done must show no current list
// item (its list never got data) or be refused while a live page of its class is open; test H counts
// RegisterSendClickOnItemHandler calls against stock.
bool SpareInert(int k)
{
    return g.spare[k].w.obj && !HasSlate(g.spare[k].w.obj);
}

// ---- MapPageAhead: test seams for the bind hold
uint8_t* g_testComp = nullptr;  // the fake input component (its size: g_testCompSize)
int g_testCompSize = 0;
uint64_t g_testSig = 0;

// the input component the page binds to, and its object size (its class's PropertiesSize)
uint8_t* MapComp(void* lp, int* size)
{
    if (g_testOn) {
        *size = g_testCompSize;
        return g_testComp;
    }
    uint8_t* const c = static_cast<uint8_t*>(InputComponentNow(lp));
    int32_t s = 0;
    *size = c && Rd(Ptr(c, kObjClass) + kStructSize, &s) ? s : 0;
    return c;
}

// A pointer-free value signature of the tree for the lab verify compare (MapPageAhead=2): the bytes of every tree object
// as in ImageOf, minus 8-byte words that look like user-space pointers or weak-object handles (those differ between two
// fresh instances); classes and tree order included. A fresh stock page and a handed-out spare in the same state give the
// same value; the log lines are compared offline (MH.sig method).
uint64_t ValueSig(void* page, int* nOut)
{
    if (g_testOn) {
        *nOut = 1;
        return g_testSig;
    }
    const int n = CollectTree(page, g_tree, kMaxTree);
    *nOut = n;
    uint64_t h = Mix(0xA4093822299F31D0ull, static_cast<uint64_t>(n));
    for (int i = 0; i < n; ++i) {
        const uint8_t* const o = static_cast<const uint8_t*>(g_tree[i]);
        const uint8_t* const cls = Ptr(o, kObjClass);
        int32_t size = 0;
        Rd(cls + kStructSize, &size);
        h = Mix(h, reinterpret_cast<uint64_t>(cls));
        if (size < 0x30 || size > 0x10000) continue;
        __try {
            const uint64_t* const w = reinterpret_cast<const uint64_t*>(o + 0x28);
            const int words = (size - 0x28) / 8;
            for (int k = 0; k < words; ++k) {
                const uint64_t v = w[k];
                if (v >= 0x10000 && v < 0x800000000000ull) continue;  // a pointer or an {index, serial} pair: instance-specific
                h = Mix(h, v ^ static_cast<uint64_t>(k) << 48);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            h = Mix(h, 0xBADull);
        }
    }
    return h;
}

// S2-1 (review mappageaheadrev): the lab verify compare at one open. The spare and a throw-away stock page made by the same
// call with the same arguments right before the hand-out: both trees in pre-order, object by object (same class), every
// 8-byte word from past the UObject header to PropertiesSize. Equal words; pointers (or {index, serial} handles) to the
// object at the same tree position on both sides; other pointers on both sides (heap data of each page: counted, not
// followed); the rest are value differences, logged (first 24). Lab mode 2 only.
void* g_tree2[kMaxTree];
struct PtrIdx {
    uint64_t p;
    int i;
};
PtrIdx g_ixA[kMaxTree], g_ixB[kMaxTree];
int IndexTree(void** tree, int n, PtrIdx* ix)
{
    for (int i = 0; i < n; ++i) ix[i] = PtrIdx{reinterpret_cast<uint64_t>(tree[i]), i};
    std::sort(ix, ix + n, [](const PtrIdx& a, const PtrIdx& b) { return a.p < b.p; });
    return n;
}
int TreeIndexOf(const PtrIdx* ix, int n, uint64_t v)
{
    const PtrIdx* const e = ix + n;
    const PtrIdx* const f = std::lower_bound(ix, e, v, [](const PtrIdx& a, uint64_t x) { return a.p < x; });
    if (f != e && f->p == v) return f->i;
    // an {index, serial} weak handle of a tree object
    const int32_t idx = static_cast<int32_t>(v & 0xFFFFFFFFu);
    if (idx <= 0 || (v >> 32) == 0) return -1;
    uint8_t* const it = ItemAt(idx);
    void* const o = it ? Ptr(it, 0) : nullptr;
    if (!o) return -1;
    const PtrIdx* const g2 = std::lower_bound(ix, e, reinterpret_cast<uint64_t>(o), [](const PtrIdx& a, uint64_t x) { return a.p < x; });
    return g2 != e && g2->p == reinterpret_cast<uint64_t>(o) ? g2->i : -1;
}
bool LooksPtr(uint64_t v) { return (v & 7) == 0 && v >= 0x100000000ull && v < 0x800000000000ull; }
struct CmpOut {
    int nA = 0, nB = 0, objs = 0, classDiffs = 0;
    uint64_t same = 0, treePtrs = 0, otherPtrs = 0, diffs = 0;
    bool cut = false;
};
// differences recorded by one compare (tree index, offset) and checked by the next (stock vs stock)
struct DiffAt {
    int i, off;
    uint64_t a, b;
    bool alsoStock;
};
DiffAt g_diffs[4096];
int g_nDiffs = 0;
CmpOut ComparePages(void* spare, void* stock, bool record = false, uint64_t* alsoInBoth = nullptr)
{
    CmpOut r;
    if (record) g_nDiffs = 0;
    if (alsoInBoth) *alsoInBoth = 0;
    r.nA = CollectTree(spare, g_tree, kMaxTree);
    r.cut = g_treeCut;
    r.nB = CollectTree(stock, g_tree2, kMaxTree);
    r.cut = r.cut || g_treeCut;
    IndexTree(g_tree, r.nA, g_ixA), IndexTree(g_tree2, r.nB, g_ixB);
    const int n = r.nA < r.nB ? r.nA : r.nB;
    int logged = 0;
    for (int i = 0; i < n; ++i) {
        const uint8_t* const a = static_cast<const uint8_t*>(g_tree[i]);
        const uint8_t* const b = static_cast<const uint8_t*>(g_tree2[i]);
        const uint8_t* const ca = Ptr(a, kObjClass);
        if (ca != Ptr(b, kObjClass)) {
            ++r.classDiffs;
            continue;
        }
        int32_t size = 0;
        Rd(ca + kStructSize, &size);
        if (size < 0x30 || size > 0x10000) continue;
        ++r.objs;
        for (int off = 0x28; off + 8 <= size; off += 8) {
            uint64_t va = 0, vb = 0;
            if (!Rd(a + off, &va) || !Rd(b + off, &vb)) break;
            if (va == vb) {
                ++r.same;
                continue;
            }
            const int xa = TreeIndexOf(g_ixA, r.nA, va);
            if (xa >= 0 && xa == TreeIndexOf(g_ixB, r.nB, vb)) {
                ++r.treePtrs;
                continue;
            }
            if (LooksPtr(va) && LooksPtr(vb)) {
                ++r.otherPtrs;
                continue;
            }
            ++r.diffs;
            if (record && g_nDiffs < 4096) g_diffs[g_nDiffs++] = DiffAt{i, off, va, vb, false};
            if (alsoInBoth)
                for (int q = 0; q < g_nDiffs; ++q)
                    if (g_diffs[q].i == i && g_diffs[q].off == off) {
                        ++*alsoInBoth;
                        g_diffs[q].alsoStock = true;
                        break;
                    }
            if (record && logged++ < 24) {
                char cn[96] = "?";
                Log("[pageahead] verify: value difference at tree object %d (%s) +0x%X: spare %016llX, stock %016llX", i, cn,
                    off, static_cast<unsigned long long>(va), static_cast<unsigned long long>(vb));
            }
        }
    }
    return r;
}
// S2-1: a throw-away stock page at this open (lab mode 2), compared with the spare about to be handed out; its binds are
// held and deleted (as a dropped spare's), the page left unrooted (garbage)
void (*g_verifyMade)() = nullptr;  // TabPageAhead: called after each page made here (its old-style key events are taken out)
void VerifyAtHandOut(void* spare, void* outer, void* cls, void* world, void* lp, int k = kMap)
{
    int size = 0;
    uint8_t* const comp = MapComp(lp, &size);
    const bool snap = SnapComp(comp, size, g_snap);
    const uint64_t t0 = NowUs();
    g.building = true;
    void* const stock = g_testMake ? g_testMake(k) : g.orig(outer, cls, 0, world, lp);
    g.building = false;
    if (g_verifyMade) g_verifyMade();
    if (!stock) return;
    BindStash t;
    const char* why = snap ? HoldBinds(g_snap, &t) : "not compared";
    if (!why) FreeBinds(t);
    if (g_testOn) return;
    const CmpOut c = ComparePages(spare, stock, true);
    // a second stock page made now, compared with the first: words that differ between two stock pages too are
    // per-instance (identities, counters), not state the spare could have missed
    const bool snap2 = SnapComp(comp, size, g_snap);
    g.building = true;
    void* const stock2 = g.orig(outer, cls, 0, world, lp);
    g.building = false;
    if (g_verifyMade) g_verifyMade();
    if (stock2) {
        BindStash t2;
        if (snap2 && !HoldBinds(g_snap, &t2)) FreeBinds(t2);
        uint64_t both = 0;
        const CmpOut c2 = ComparePages(stock2, stock, false, &both);
        Log("[pageahead] %s verify: two stock pages made now differ in %llu words (classes %d, objects %d / %d); of the spare's %llu "
            "differences %llu are among them (per-instance), %llu are not", kKindName[k],
            static_cast<unsigned long long>(c2.diffs), c2.classDiffs, c2.nA, c2.nB, static_cast<unsigned long long>(c.diffs),
            static_cast<unsigned long long>(both), static_cast<unsigned long long>(c.diffs - both));
    }
    int ns = 0, nt = 0;
    const uint64_t ss = ValueSig(spare, &ns), st = ValueSig(stock, &nt);
    ++g.verifies;
    g.verifyDiffs += c.diffs + static_cast<uint64_t>(c.classDiffs) + (c.nA != c.nB ? 1 : 0);
    Log("[pageahead] %s verify at the hand-out (spare vs a stock page made now, %.1f ms): objects %d / %d, classes differ %d, "
        "words equal %llu, same-position pointers %llu, other pointers %llu, VALUE DIFFERENCES %llu%s; sigs %016llX / %016llX; "
        "throw-away binds %s", kKindName[k],
        (NowUs() - t0) / 1000.0, c.nA, c.nB, c.classDiffs, static_cast<unsigned long long>(c.same),
        static_cast<unsigned long long>(c.treePtrs), static_cast<unsigned long long>(c.otherPtrs),
        static_cast<unsigned long long>(c.diffs), c.cut ? " (TREE TRUNCATED)" : "", static_cast<unsigned long long>(ss),
        static_cast<unsigned long long>(st), why ? why : "held and deleted");
}
// lab census (coordinator 2026-12-14): the size of the player controller's Enhanced Input binding array at each map open
// and close (stock pages' binds may never be removed)
void Census(const char* when, uint8_t* comp, int grew, double ms = -1)
{
    (void)when, (void)comp, (void)grew, (void)ms;
}
double g_lastStockMs = 0;  // lab: the last stock map create's own time (the stage a hand-out replaces)
// a stock map create with its binds counted (the hold's diff, Num put straight back: the entries never left the array)
void* StockMapCreate(void* outer, void* cls, uint64_t name, void* world, void* lp, int* grew)
{
    *grew = -1;
    return g.orig(outer, cls, name, world, lp);
}

void NoteMapOpen(void* page, void* world)
{
    g.mapLive = g_testOn ? Weak{page, 0, 0} : WeakOf(page);
    g.mapOpenWorld = world;
    g.mapOpenUs = NowUs();
    g.idleTried = false;
    sl::s.idleTried = false;
    g.idleBlockNoted = false;
}

constexpr const char* kWhyImage = "the spare changed since it was made (fresh-image check)";
// nullptr = hand out; else why not (H1-H7; the map adds M2 fresh image, M3 room for its binds)
const char* HandOutWhy(int k, void* outer, void* cls, uint64_t name, void* world, void* lp)
{
    const Spare& s = g.spare[k];
    if (!s.w.obj) return "no spare";
    if (cls != s.cls.obj || outer != s.outer.obj || world != s.world.obj || lp != s.lp.obj) return "other arguments than the spare's (H2)";
    if (name != 0) return "a named create (H2)";
    if (Ptr(s.w.obj, kObjOuter) != outer && !g_testOn) return "the spare's outer differs (H2)";
    const int depth = g_testDepth >= 0 ? g_testDepth : MenuPrebuildShellTakeDepth();
    if (depth <= 0 && !(g_tabs.load(std::memory_order_relaxed) & 1)) return "not inside the player menu's open (H3)";
    if (!Live(s.w)) return "spare gone (H4)";
    if (!SpareInert(k)) return "spare has Slate (H4)";
    if (s.epoch != MenuPrebuildSettingsEpoch()) return "settings opened since the build (H5)";
    if (InputTypeOf(s.w.obj) != s.input) return "input type changed since the build (H6)";
    if (InputComponentNow(lp) != s.inputComp.obj || (s.inputComp.obj && !Live(s.inputComp))) return "the player's input component changed since the build (H7)";
    if (k == kMap) {
        if (!ImageSame(s.w.obj, s.image, s.treeN)) return kWhyImage;
        const char* why = RebindRoom(s.bind);
        if (why == kNoRoom) why = GrowRoom(s.bind);  // the last test: everything else fits
        if (why) return why;
    }
    return nullptr;
}


// ======================================================================================================================
// MenuHintAhead (S-051, worker mapshell 2026-12-14; public tree, default 0 until released; review mapshellrev PASS, its
// S3-1..7 applied): the player menu's
// footer hints (WBP_Modern_Menu_Player_BoundAction_C, one per bound action shown: 7 at a map open) made ahead as objects.
//
// What the game does (UE 5.3 CommonUI CommonBoundActionBar.cpp 63-82 / 126-312, DynamicEntryBoxBase.cpp 358-388,
// UserWidget.cpp 2103-2125; our HintCreateLog, mappagep2 2026-12-14): inside the player menu's push take the footer's bound
// action bar (OnWidgetRebuilt -> HandleDeferredDisplayUpdate) makes one entry per shown binding through its entry pool:
// CreateWidget(bar) -> UUserWidget::CreateInstanceInternal(Outer = the footer's WidgetTree, the hint class, Name None,
// World = the footer's world, LocalPlayer = the footer's), then the entry's Slate (pool) and SetRepresentedAction (the data).
// The game makes 7 NEW objects at every open and 7 more at every close (the old ones become garbage): the outer is the same
// footer WidgetTree (WBP_Modern_Menu_Player_Footer_C 'modern_footer', kept for the session) at every open we logged.
//
// The key: once a stock open showed the creates, in calm frames outside loading screens and the open's take (one per
// frame end, newest frame's busy time <= kHintCalmMs), the game thread calls the same CreateInstanceInternal with the
// arguments learnt at the last stock open (outer, class, local player) and the controller's world now, and keeps the object
// alive (RootSet), up to the most creates seen in one open (<= 8). At the next open, the detour sees a hint create with
// the same class, outer, world, local player and Name None inside the player menu's push take and returns the oldest
// spare instead of making one: the pool then takes its Slate, calls SetRepresentedAction and adds it, exactly as on its own
// new object. Nothing of the hint's Slate, Construct, binding data, input-action widget or panel is made ahead.
// What differs from stock: the object was made earlier (its Initialize ran then: UUserWidget::Initialize, CommonButtonBase's
// internal root button with delegates bound to itself; the hint Blueprint has no OnInitialized event and no Enhanced Input
// event, so nothing is bound on the controller; the native class VAltarBoundActionButton overrides neither Initialize nor
// NativeOnInitialized: of its 181 vtable slots only the destructor and NativeDestruct differ from UCommonBoundActionButton's,
// review mapshellrev) and its object name has another number suffix (the class's unique-name counter advanced earlier;
// internal only, never shown or saved).
// Guards at the hand-out (any failing = stock create): game thread, not our own build; class / outer / world / local player
// == the spare's, Name None; inside the player menu's push take (the open; the close's creates stay stock); the spare live
// and without Slate; no settings root taken since it was made (key rebinds, hint and language settings); input type
// unchanged since it was made (read through the getter pair of VAltarMenu / VAltarWidget::OnInputMethodChanged
// exe+0x48C2BD0: the widget's input subsystem, then that subsystem's current input type; MenuPrebuildDiscover finds them);
// in mode 1 the class fingerprint on the allow-list (kHintPrints: a UI mod's replaced hint class is made as stock).
// Spares are made only in world frames with no menu, dialogue or main menu up (no named freeze) and while the HUD layout
// that holds the learnt footer has Slate (the live UI: not on the title screen, not for an old UI after a save load), and
// let go (RootSet clear only: garbage like the game's own old hints, no work) at a loading screen's start, a world change,
// a settings open, an input-type change, a new footer learnt at a stock open (review mapshellrev S3-1), the key switched
// off, or a hint found with Slate (then the key stops for the session).
// [Fixes] MenuHintAhead: 0 off (default), 1 on; lab builds also 2 on + verify log (at the first hand-out of each open a
// stock hint is made and compared word by word, the fingerprints logged), 3 on + timing log, no verify, 4 timing log only,
// nothing made (the stock arm of an A/B), 5 = 2 without the input-type guard (review mapshellrev game case 3: does the
// spare depend on the input type?); the public build treats 2-5 as 1. Set at start-up (the install, with
// MenuPageAhead's CreateInstanceInternal detour and MenuPrebuildLoad's take detour), then switchable live.
namespace hn {
constexpr int kMax = 8;
// The calm rule (mapdiff 2026-12-15): a spare is made only after a frame in which the game thread itself worked at most this
// long. Its work = the thread's own processor time, at most the frame minus the cap's wait (the cap's wait may spin). Before,
// the frame minus the cap's wait was the measure: at 4K with frame generation that includes the game thread's waits for the
// render thread (~17.7 ms every frame), so some gaps between two opens never saw a calm frame (2 of 8) and the open was stock.
constexpr double kHintCalmMs = 14.0;
// The red-frame guard: the whole frame (waits included) plus the dearest of the last 4 builds must stay under this, and so
// must a repeat of the worst build seen (IdleEstimate).
constexpr double kHintRedMs = 28.0;
constexpr double kHintStartEstMs = 1.0;  // before any build was timed (0.36-0.78 ms measured)
// fingerprints of the stock hint class (ClassPrint), game build 19115871; from the mode-2 log (one value in two sessions)
constexpr uint64_t kHintPrints[] = {0xF4D7CD339EC894E0ull};  // mapshell chain 2026-12-14 (mode-2 log, two sessions)
struct HSpare {
    Weak w, outer, cls, world, lp;
    uint32_t epoch = 0;
    int input = -1;
};
struct HState {
    NameId name;               // the hint class's name
    Args args;                 // learnt at a stock create inside an open
    Weak layout;               // the outermost user widget above the learnt footer (the HUD layout): Slate = the live UI
    uint64_t print = 0;        // the learnt class's fingerprint
    HSpare sp[kMax];
    int n = 0, want = 0;
    int takeCreates = 0;       // hint creates seen this frame inside an open (the 'want' of the next open)
    int takeOut = 0, takeStock = 0;
    double takeOutMs = 0, takeStockMs = 0;
    bool verifiedThisOpen = false;
    bool inLoad = false, stopped = false, printLogged = false;
    uint64_t builds = 0, used = 0, stock = 0, refusals = 0, drops = 0, skips = 0, verifies = 0, verifyDiffs = 0;
    const char* lastRefusal = "";
    const char* lastDrop = "";
    double lastBuildMs = 0;
    uint64_t logged = 0;
    IdleEstimate est;          // the last builds' cost (the red-frame guard)
    bool estBlocked = false;   // a calm frame of this gap was refused by the estimate alone
    // per gap between two opens (lab log): world frames with spares wanted, those calm by the old measure and by this one,
    // those the guard refused, spares made
    int gapFrames = 0, gapOldCalm = 0, gapCalm = 0, gapGuard = 0, gapMade = 0;
    bool builtLast = false;    // the last frame end made a spare: the frame that ends now held that build
    double gapBuiltMax = 0;    // the longest such frame of the gap (without the cap's wait)
};
HState h;
std::atomic<int> mode{0};
void* (*testMake)() = nullptr;  // self-test: replaces the build's create
int testBusy = -1;              // self-test: the newest frame's game-thread work in ms (-1 = the real one)
int testWall = -1;              // self-test: the newest frame's time without the cap's wait (-1 = testBusy)
double testBuildMs = -1;        // self-test: a build's cost
int testPrint = 1;              // self-test: PrintOk's answer
uint32_t testEpoch = 0;         // self-test: the settings epoch
int testInput = 0;              // self-test: the input type
void* testSlate = nullptr;      // self-test: the one object that has Slate
bool testLayout = true;         // self-test: the layout has Slate

uint32_t Epoch() { return g_testOn ? testEpoch : MenuPrebuildSettingsEpoch(); }
int Input(void* w) { return g_testOn ? testInput : InputTypeOf(w); }
bool Slate(void* w) { return g_testOn ? (w && w == testSlate) : HasSlate(w); }
// the outer of the outermost WidgetTree above a footer WidgetTree: the layout user widget the player menu lives in
Weak LayoutOf(void* outer)
{
    if (g_testOn) return Weak{outer, 0, 0};
    if (!g.nTree.valid() && g.fname) g.fname(&g.nTree, L"WidgetTree", 0);  // MenuPageAhead's names may not be made (its modes 0)
    void* layout = nullptr;
    void* o = outer;
    for (int d = 0; o && d < 16; ++d, o = Ptr(o, kObjOuter)) {
        if (!g.nTree.valid() || !(NameOf(Ptr(o, kObjClass)) == g.nTree)) continue;
        if (void* const up = Ptr(o, kObjOuter)) layout = up;
    }
    return layout ? WeakOf(layout) : Weak{};
}
bool LayoutLive()
{
    if (g_testOn) return testLayout;
    return h.layout.obj && Live(h.layout) && HasSlate(h.layout.obj);
}

bool IsHint(void* cls)
{
    if (!cls) return false;
    if (h.args.known && cls == h.args.cls.obj) return true;
    if (!h.name.valid()) {
        if (g_testOn || !g.fname) return false;
        g.fname(&h.name, L"WBP_Modern_Menu_Player_BoundAction_C", 0);  // 0 until the class is loaded: asked again
        if (!h.name.valid()) return false;
    }
    return NameOf(cls) == h.name;
}
bool PrintOk(uint64_t p)
{
    if (g_testOn) return testPrint != 0;
    if (mode.load(std::memory_order_relaxed) >= 2) return true;
    for (uint64_t x : kHintPrints)
        if (x && x == p) return true;
    return false;
}
void Drop(int i, const char* why)
{
    SetRoot(h.sp[i].w, false);  // garbage like the game's own old hints: freed by the next GC
    for (int j = i; j + 1 < h.n; ++j) h.sp[j] = h.sp[j + 1];
    h.sp[--h.n] = HSpare{};
    ++h.drops;
    h.lastDrop = why;
}
void DropAll(const char* why)
{
    const bool any = h.n > 0;
    while (h.n) Drop(h.n - 1, why);
    if (any && mode.load(std::memory_order_relaxed) >= 2) Log("[pageahead] hints: spares let go (%s)", why);
}
const char* HandOutWhy(const HSpare& s, void* outer, void* cls, uint64_t name, void* world, void* lp, int depth)
{
    if (name != 0) return "a named create";
    if (cls != s.cls.obj || outer != s.outer.obj || world != s.world.obj || lp != s.lp.obj) return "other arguments than the spare's";
    if (depth <= 0) return "not inside the player menu's open";
    if (!Live(s.w)) return "spare gone";
    if (Slate(s.w.obj)) return "spare has Slate";
    if (s.epoch != Epoch()) return "settings opened since the build";
    if (Input(s.w.obj) != s.input && mode.load(std::memory_order_relaxed) != 5) return "input type changed since the build";
    if (!PrintOk(h.print)) return "class not on the allow-list (mode switched live?)";  // review mapshellrev S3-3
    return nullptr;
}
// lab mode 2: a stock hint made now, compared with the spare (and a second stock one with the first: per-instance words)
void Verify(void* spare, void* outer, void* cls, void* world, void* lp)
{
    if (g_testOn) return;
    g.building = true;
    void* const a = g.orig(outer, cls, 0, world, lp);
    void* const b = a ? g.orig(outer, cls, 0, world, lp) : nullptr;
    g.building = false;
    if (!a || !b) return;
    const CmpOut c = ComparePages(spare, a, true);
    uint64_t both = 0;
    const CmpOut c2 = ComparePages(b, a, false, &both);
    ++h.verifies;
    const uint64_t own = c.diffs - both + static_cast<uint64_t>(c.classDiffs) + (c.nA != c.nB ? 1 : 0);
    h.verifyDiffs += own;
    Log("[pageahead] hints verify (spare vs a stock hint made now): objects %d / %d, classes differ %d, words equal %llu, "
        "same-position pointers %llu, other pointers %llu, value differences %llu, of them per-instance (two stock hints "
        "differ there too) %llu: SPARE-ONLY %llu%s",
        c.nA, c.nB, c.classDiffs, static_cast<unsigned long long>(c.same), static_cast<unsigned long long>(c.treePtrs),
        static_cast<unsigned long long>(c.otherPtrs), static_cast<unsigned long long>(c.diffs),
        static_cast<unsigned long long>(both), static_cast<unsigned long long>(own), c.cut || c2.cut ? " (TREE TRUNCATED)" : "");
}
// the detour's part for hint creates (game thread); nullptr = not a hint (the caller goes on), else the object
void* Create(void* outer, void* cls, uint64_t name, void* world, void* lp, bool* handled)
{
    *handled = false;
    const int m = mode.load(std::memory_order_relaxed);
    if (m == 0 || h.stopped || !IsHint(cls)) return nullptr;
    *handled = true;
    const int depth = g_testDepth >= 0 ? g_testDepth : MenuPrebuildShellTakeDepth();
    const uint64_t t0 = NowUs();
    if (depth > 0) ++h.takeCreates;
    if (h.n > 0 && m != 4) {
        const char* why = HandOutWhy(h.sp[0], outer, cls, name, world, lp, depth);
        if (!why) {
            void* const obj = h.sp[0].w.obj;
            if ((m == 2 || m == 5) && !h.verifiedThisOpen) {
                h.verifiedThisOpen = true;
                Verify(obj, outer, cls, world, lp);
            }
            SetRoot(h.sp[0].w, false);  // from here the bar's pool holds it, as its own new entry
            for (int j = 0; j + 1 < h.n; ++j) h.sp[j] = h.sp[j + 1];
            h.sp[--h.n] = HSpare{};
            ++h.used;
            ++h.takeOut;
            h.takeOutMs += (NowUs() - t0) / 1000.0;
            return obj;
        }
        if (depth > 0) {  // only an open's refusal counts (the close's creates are stock by design)
            ++h.refusals;
            h.lastRefusal = why;
            if (m >= 2) Log("[pageahead] hint made as stock at an open: %s", why);
        }
    }
    void* const r = g_testOn && testMake ? testMake() : g.orig(outer, cls, name, world, lp);
    if (depth > 0) {
        ++h.stock;
        ++h.takeStock;
        h.takeStockMs += (NowUs() - t0) / 1000.0;
    }
    // learn the arguments at a stock open (name None; the footer's world is the controller's)
    if (r && depth > 0 && name == 0) {
        // WorldNow needs the PlayerController / World names: MenuPageAhead and MapPageAhead make them only when one of them
        // is on (MenuHintAhead alone would never learn); a few look-ups, only inside an open until made
        if (!g_testOn && (!g.nPc.valid() || !g.nWorld.valid())) MakeNames();
        Args a;
        a.outer = g_testOn ? Weak{outer, 0, 0} : WeakOf(outer);
        a.cls = g_testOn ? Weak{cls, 0, 0} : WeakOf(cls);
        a.world = g_testOn ? Weak{world, 0, 0} : WeakOf(world);
        a.lp = g_testOn ? Weak{lp, 0, 0} : WeakOf(lp);
        a.known = a.outer.obj && a.cls.obj && a.world.obj && a.lp.obj && WorldNow(lp) == world;
        if (a.known) {
            // a new footer (the shell made again without a loading screen): the old spares can never be handed out and
            // would keep the old UI alive (review mapshellrev S3-1)
            if (h.args.known && h.args.outer.obj != outer && h.n) DropAll("a new footer learnt at a stock open");
            if (!h.args.known || h.args.outer.obj != outer) h.layout = LayoutOf(outer);
            if (!h.args.known || h.args.outer.obj != outer || h.args.world.obj != world) {
                h.print = ClassPrint(static_cast<const uint8_t*>(cls));
                if (m >= 2 || (!PrintOk(h.print) && !h.printLogged)) {
                    h.printLogged = h.printLogged || !PrintOk(h.print);
                    Log("[pageahead] hints seen at a stock open: outer %p, world %p, class fingerprint %016llX (%s)", outer, world,
                        static_cast<unsigned long long>(h.print), PrintOk(h.print) ? "allowed" : "NOT on the allow-list: made as stock (a UI mod?)");
                }
            }
            h.args = a;
        }
    }
    return r;
}
// game thread, MenuPageAheadFrameEnd (every frame): bookkeeping, drops, one build
// workMs = the newest frame's game-thread work, wallMs = that frame without the cap's wait (waits for other threads included)
void FrameEnd(bool loadScreen, bool menuUp, double workMs, double wallMs)
{
    const int m = mode.load(std::memory_order_relaxed);
    if (h.builtLast) h.builtLast = false, h.gapBuiltMax = std::max(h.gapBuiltMax, wallMs);
    // the open that just ran (its creates were counted in its frame)
    if (h.takeCreates > 0) {
        h.want = h.takeCreates < kMax ? (h.takeCreates > h.want ? h.takeCreates : h.want) : kMax;
        if (m >= 2)
            Log("[pageahead] hints at an open: %d created, %d spares handed out (%.3f ms), %d made as stock (%.3f ms)", h.takeCreates,
                h.takeOut, h.takeOutMs, h.takeStock, h.takeStockMs);
        if (m >= 2)
            Log("[pageahead] hints gap before this open: %d world frames with spares wanted, calm by frame-minus-cap-wait %d, calm by "
                "game-thread work %d, refused by the 28 ms guard %d, spares made %d (longest frame with one %.1f ms)", h.gapFrames, h.gapOldCalm, h.gapCalm, h.gapGuard, h.gapMade, h.gapBuiltMax);
        h.gapBuiltMax = 0;
        h.gapFrames = h.gapOldCalm = h.gapCalm = h.gapGuard = h.gapMade = 0;
        if (h.estBlocked) h.est.NoteBlocked();  // the estimate ages (idle_estimate.h), one count per gap
        h.estBlocked = false;
        h.takeCreates = h.takeOut = h.takeStock = 0;
        h.takeOutMs = h.takeStockMs = 0;
        h.verifiedThisOpen = false;
    }
    if (m == 0 || h.stopped) {
        if (h.n) DropAll("key off");
        return;
    }
    if (m == 4) {  // lab timing arm: stock creates timed, nothing made or handed out
        if (h.n) DropAll("timing arm (4)");
        return;
    }
    if (loadScreen) {
        if (!h.inLoad && h.n) DropAll("next loading screen");
        h.inLoad = true;
        return;
    }
    h.inLoad = false;
    const uint64_t drops0 = h.drops;
    for (int i = h.n - 1; i >= 0; --i) {
        HSpare& s = h.sp[i];
        if (!Live(s.w)) {
            Drop(i, "gone");
            continue;
        }
        if (Slate(s.w.obj)) {
            DropAll("a spare hint got Slate outside the hand-out: off for this session");
            h.stopped = true;
            Log("[pageahead] hints: a spare got Slate outside the hand-out: MenuHintAhead off for this session");
            return;
        }
        if (s.epoch != Epoch()) Drop(i, "settings opened");
        else if (!Live(s.lp) || WorldNow(s.lp.obj) != s.world.obj) Drop(i, "the controller's world is no longer the spare's");
        else if (Input(s.w.obj) != s.input && m != 5) Drop(i, "input type changed");
        else if (s.outer.obj != h.args.outer.obj) Drop(i, "another footer learnt");
    }
    if (h.drops != drops0 && m >= 2)
        Log("[pageahead] hints: %llu spares let go (%s)", static_cast<unsigned long long>(h.drops - drops0), h.lastDrop);
    // one build per frame end, in calm frames, outside the open's take
    if (h.n >= h.want || !h.args.known) return;
    if ((g_testDepth >= 0 ? g_testDepth : MenuPrebuildShellTakeDepth()) > 0) return;
    // only in a world frame with no menu, dialogue or main menu up, and while the learnt footer's HUD layout is on screen
    // (title screen / an old UI after a save load: nothing made; review mapshellrev S3-2)
    if (!h.layout.obj && !g_testOn && Live(h.args.outer)) h.layout = LayoutOf(h.args.outer.obj);  // a miss: asked again
    if (menuUp || !LayoutLive()) return;
    const double busy = testBusy >= 0 ? testBusy : workMs;
    const double wall = testBusy >= 0 ? (testWall >= 0 ? testWall : testBusy) : wallMs;
    if (busy <= 0 || wall <= 0) return;
    ++h.gapFrames;
    h.gapOldCalm += wall <= kHintCalmMs;
    if (busy > kHintCalmMs) return;
    ++h.gapCalm;
    // no spare build may push a frame to 28 ms: the newest whole frame, or this one so far if it is already longer
    const int64_t since = g_testOn ? -1 : NpcPacingSinceCapEndUs();
    const double frame = std::max(wall, since >= 0 ? static_cast<double>(since) / 1000.0 : 0.0);
    const double estMs = h.est.Max() > 0 ? h.est.Max() : kHintStartEstMs;
    if (frame + estMs >= kHintRedMs || h.est.RedRisk(frame, kHintRedMs)) {
        ++h.gapGuard;
        h.estBlocked = h.estBlocked || frame + kHintStartEstMs < kHintRedMs;
        return;
    }
    const Args& a = h.args;
    if (!g_testOn && (!Live(a.outer) || !Live(a.cls) || !Live(a.lp))) {
        h.args.known = false;
        return;
    }
    // the controller's world now (at the learning open the footer's world was the controller's; every door / load is a new
    // UWorld, so a spare made after it carries the new one, and H2 compares it with the open's call)
    void* const w = WorldNow(a.lp.obj);
    if (!w) return;
    const Weak ww = g_testOn ? Weak{w, 0, 0} : WeakOf(w);
    if (!ww.obj) return;
    if (!PrintOk(h.print)) return;
    const uint64_t t0 = NowUs();
    g.building = true;
    void* const obj = g_testOn && testMake ? testMake() : g.orig(a.outer.obj, a.cls.obj, 0, w, a.lp.obj);
    g.building = false;
    h.lastBuildMs = g_testOn && testBuildMs >= 0 ? testBuildMs : (NowUs() - t0) / 1000.0;
    h.est.Add(h.lastBuildMs, false, frame + h.lastBuildMs >= kHintRedMs);
    if (!obj) {
        ++h.skips;
        return;
    }
    HSpare s;
    s.w = g_testOn ? Weak{obj, 0, 0} : WeakOf(obj);
    s.outer = a.outer, s.cls = a.cls, s.world = ww, s.lp = a.lp;
    if (!s.w.obj || !SetRoot(s.w, true)) {
        ++h.skips;
        return;  // not rooted: garbage
    }
    s.epoch = Epoch();
    s.input = Input(obj);
    h.sp[h.n++] = s;
    ++h.builds;
    ++h.gapMade;
    h.builtLast = true;
    if (m >= 2 && (h.builds <= 16 || h.builds % 64 == 0))
        Log("[pageahead] hint made ahead: %p (%d of %d), %.3f ms", obj, h.n, h.want, h.lastBuildMs);
}
void Stats()
{
    if (!mode.load(std::memory_order_relaxed)) return;
    const uint64_t sum = h.builds + h.used + h.stock + h.refusals + h.drops + h.skips + h.verifies;
    if (sum == h.logged) return;
    h.logged = sum;
    Log("[pageahead] hints: made %llu (last %.3f ms), handed out %llu, made as stock in opens %llu, refused %llu (last: %s), let go "
        "%llu (last: %s), not made %llu, held %d of %d; verifies %llu with %llu spare-only differences%s",
        static_cast<unsigned long long>(h.builds), h.lastBuildMs, static_cast<unsigned long long>(h.used),
        static_cast<unsigned long long>(h.stock), static_cast<unsigned long long>(h.refusals), h.lastRefusal,
        static_cast<unsigned long long>(h.drops), h.lastDrop, static_cast<unsigned long long>(h.skips), h.n, h.want,
        static_cast<unsigned long long>(h.verifies), static_cast<unsigned long long>(h.verifyDiffs), h.stopped ? "; off for this session" : "");
}
}  // namespace hn

void FirstOpened(const char* why);  // below (before the session's first map opening)
namespace ch {  // CharPageAhead (char_page_ahead.h, included further down)
void* Create(void* outer, void* cls, uint64_t name, void* world, void* lp, bool* handled);
}
namespace tp {  // TabPageAhead (tab_page_ahead.h, included further down)
void* Create(void* outer, void* cls, uint64_t name, void* world, void* lp, bool* handled);
}
namespace ts {  // TabPageSlateAhead: the waiting page's Slate ahead (tab_page_slate.h, included further down)
void Given(void* page);
bool Drop(const Weak& page);
void Gone(const void* page);
}
namespace pt {  // its smaller parts: key hints and item rows (tab_page_parts.h, included further down)
void* Create(void* outer, void* cls, uint64_t name, void* world, void* lp);
int HintsHeld();
void PageMade(int kind, int objects);
void PageGone();
void PageGiven();
void Loading();
}
namespace ca {  // ContainerSlateAhead (container_ahead.h, included further down)
bool On();
bool Holds();
void* Create(void* outer, void* cls, uint64_t name, void* world, void* lp, bool* mine);
void BeforeTake(void* self);
void AfterTake(void* self);
int HintsHeld();
int RowsHeld();
double SlateMb();
}
void* CreateBody(void* outer, void* cls, uint64_t name, void* world, void* lp, [[maybe_unused]] void* caller)
{
    bool cont = false;  // a row or hint of the container's menu
    if (!g.building && cls && ca::On() && IsGt())
        if (void* const r = ca::Create(outer, cls, name, world, lp, &cont)) return r;
    if (!g.building && cls && !cont && g_tabMode.load(std::memory_order_acquire) != 0 && IsGt())  // first: a page change's hints are none of MenuHintAhead's
        if (void* const r = pt::Create(outer, cls, name, world, lp)) return r;
    if (!g.building && cls && hn::mode.load(std::memory_order_relaxed) != 0 && IsGt()) {
        bool handled = false;
        void* const r = hn::Create(outer, cls, name, world, lp, &handled);
        if (handled) return r;
    }
    if (!g.building && cls && g_charMode.load(std::memory_order_relaxed) != 0 && IsGt()) {
        bool handled = false;
        void* const r = ch::Create(outer, cls, name, world, lp, &handled);
        if (handled) return r;
    }
    if (!g.building && cls && g_tabMode.load(std::memory_order_acquire) != 0 && IsGt()) {
        bool handled = false;
        void* const r = tp::Create(outer, cls, name, world, lp, &handled);
        if (handled) return r;
    }
    const CreateFn plain = g.orig;
    if (g.building || !cls || !IsGt() || (g_mode.load(std::memory_order_relaxed) == 0 && g_mapMode.load(std::memory_order_relaxed) == 0))
        return plain(outer, cls, name, world, lp);
    const int depth = g_testDepth >= 0 ? g_testDepth : MenuPrebuildShellTakeDepth();
    if ((!g.namesReady || !g.allClasses) && depth > 0) MakeNames();  // only inside an open: a few look-ups
    const int k = KindOf(cls);
    if (k < 0 || ModeOf(k) == 0) return plain(outer, cls, name, world, lp);
    const int m = ModeOf(k);
    if (g.spare[k].w.obj) {
        const uint64_t t0 = NowUs();
        const char* why = HandOutWhy(k, outer, cls, name, world, lp);
        if (!why) {
            void* const page = g.spare[k].w.obj;
            if (k == kMap) {
                FirstOpened(nullptr);
                if (m == 2) VerifyAtHandOut(page, outer, cls, world, lp);  // S2-1: a stock page made now, compared (lab; 3 = timing, none)
                const int n = g.spare[k].bind.n;
                uint8_t* const comp = static_cast<uint8_t*>(g.spare[k].bind.comp);
                Rebind(g.spare[k].bind);  // the page's binds back at the end of the component's list: where this create puts them
                sl::Arm(page);  // MapPageSlateAhead: its subtrees' held calls are made at their takes in this open
                NoteMapOpen(page, world);
                ++g.mapUsed;
                g.censusComp = comp ? comp : g.censusComp;
                Census("open (spare handed out)", g.censusComp, n, (NowUs() - t0) / 1000.0);
                g.censusOpen = true;
            }
            MakeStockState(k, g.spare[k]);
            SetRoot(g.spare[k].w, false);  // from here the shell's page property holds it, as its own new page
            const bool idle = g.spare[k].idle;
            g.spare[k] = Spare{};
            ++g.used;
            if (k == kMap) g.lastHandMs = (NowUs() - t0) / 1000.0;
            if (m >= 2) {
                if (k == kMap) {
                    int n = 0;
                    const uint64_t sig = m == 2 ? ValueSig(page, &n) : 0;
                    Log("[pageahead] map page handed out: %p (made %s), checks %.2f ms; verify sig %016llX n %d", page,
                        idle ? "in an idle menu frame" : "behind a loading screen", g.lastHandMs,
                        static_cast<unsigned long long>(sig), n);
                } else {
                    Log("[pageahead] %s page handed out: %p", kKindName[k], page);
                }
            }
            return page;
        }
        ++g.refusals;
        g.lastRefusal = why;
        if (k == kMap && why == kWhyImage) ++g.mapImageRefusals;
        if (k == kMap && depth > 0) FirstOpened(why);
        if (k == kMap && strstr(why, "binds")) ++g.mapBindRefusals;
        if (m >= 2) Log("[pageahead] %s page made as stock: %s", kKindName[k], why);
    }
    int grew = -1;
    void* const r = k == kMap ? StockMapCreate(outer, cls, name, world, lp, &grew) : g.orig(outer, cls, name, world, lp);
    if (k == kMap && r && depth > 0) {
        FirstOpened(g.firstOld ? "the page made ahead was let go (too old)" : "none was made ahead");
        Census("open (stock)", g.censusComp, grew, g_lastStockMs);
        g.censusOpen = true;
    }
    // S1-3: a stock page of this kind exists now (tab switch, refusal): the spare must never live next to a live page of its
    // class (its input handlers would see the same actions) and then be handed out later; let it go (RootSet clear only)
    if (r && g.spare[k].w.obj) DropSpare(k, &g.dropsStock, "a stock page of this kind was made");
    // learn the arguments at a stock open (inside the player menu's push take; name None)
    if (r && name == 0 && depth > 0) {
        Args a;
        a.outer = WeakOf(outer), a.cls = WeakOf(cls), a.world = WeakOf(world), a.lp = WeakOf(lp);
        a.known = a.outer.obj && a.cls.obj && a.world.obj && a.lp.obj;
        if (a.known && (!g.args[k].known || g.args[k].world.obj != world || g.args[k].outer.obj != outer))
            Log("[pageahead] %s page seen at a stock open: may be made ahead (outer %p, world %p)", kKindName[k], outer, world);
        if (a.known) g.args[k] = a;
        if (k == kMap) {
            NoteMapOpen(r, world);
            // the fingerprints of this stock open's classes (the allow-list compares them; a fresh page: its tree as made)
            void* const shell = MenuPrebuildShellNow();
            g.lastShellPrint = shell ? ClassPrint(Ptr(shell, kObjClass)) : 0;
            g.lastPrint = TreePrint(r);
            if (g_treeCut && g.treeCuts++ < 3) Log("[pageahead] map page tree larger than the walk's caps: no map spare (tree truncated)");
            const bool ok = PrintAllowed(g.lastShellPrint, g.lastPrint);
            if (m >= 2 || (!ok && !g.printLogged)) {
                int n = 0;
                const uint64_t sig = m >= 2 ? ValueSig(r, &n) : 0;
                Log("[pageahead] map page made as stock at an open: fingerprints shell %016llX page %016llX (%s)%s; verify sig %016llX n %d",
                    static_cast<unsigned long long>(g.lastShellPrint), static_cast<unsigned long long>(g.lastPrint),
                    ok ? "on the allow-list" : "NOT on the allow-list", ok || m >= 2 ? "" : ": the map is made as stock (a UI mod?)",
                    static_cast<unsigned long long>(sig), n);
                g.printLogged = g.printLogged || !ok;
            }
        }
    }
    return r;
}

void* CreateHook(void* outer, void* cls, uint64_t name, void* world, void* lp) { return CreateBody(outer, cls, name, world, lp, nullptr); }

// ---- before the session's first map opening (S-051, worker mapfirst 2026-12-15)
// The first map opening of a session was always made as in the game: what a spare needs was learnt at a map opening. All of it can
// be read at a loading screen's start from the player menu itself, which the game makes and pushes once at the title screen:
//  * the page's class: the type of the menu's own property MapQuestMenu (what its InstantiateMenu creates and stores there; the
//    class is loaded with the menu's). Menu and page class must have the game's own fingerprints, and the made page's whole tree too
//    (Build), else nothing is made or kept and the opening is the game's.
//  * the outer: the one of the page that first push made (the menu's other page properties). Every page is made by the same
//    call (WidgetBlueprintLibrary::Create with the menu's player -> UE 5.3 CreateWidget(PlayerController): the game instance).
//  * the local player: the game instance's only one.
// Everything else is as for any spare: the world, the input component and the input type are those of the moment it is made, and the
// hand-out compares all arguments with the game's own call. Only behind loading screens of a loaded game (MapMarkerGameUp), in
// the 8 ms steps' order of MenuPageAheadFrameEnd. Not opened for kFirstKeepUs: let go (made again at the next loading screen or in an open menu).
constexpr size_t kPropClass = 0x70;  // FObjectProperty::PropertyClass (the first member after FProperty's 0x70 bytes, UE 5.3)
constexpr uint64_t kFirstKeepUs = 30ull * 60 * 1000000;
NameId g_nPageProp[kKinds], g_nGameInst, g_nLocalPlayers;  // the menu's page properties (kKinds order), UGameInstance, its LocalPlayers
Weak RefOrTest(void* o) { return g_testOn ? Weak{o, 0, 0} : WeakOf(o); }
bool GameUp() { return g_testGameUp >= 0 ? g_testGameUp == 1 : MapMarkerGameUp(); }
uint64_t FirstPagePrint(uint64_t shell, uint64_t pageCls)  // the stock page tree's fingerprint for this menu and page class; 0 = not the game's own
{
    if (g_testOn) return shell == g_testShellPrint && pageCls == g_testPagePrint ? 0x5EED : 0;
    for (const PrintPair& c : kMapPageCls)
        for (const PrintPair& p : kMapPrints)
            if (c.page && c.shell == shell && c.page == pageCls && p.shell == shell) return p.page;
    return 0;
}
// The look-ups MapPageAhead's FirstArgs and CharPageAhead share: the names, the class of the menu's own page property (its type), the game
// instance (the outer of any page the menu holds) with its only local player.
bool PagePropNames()
{
    constexpr const wchar_t* kProps[kKinds] = {L"INVENTORYMENU", L"MAGICMENU", L"STATSMENU", L"MapQuestMenu"};
    if (!g_testOn) {
        if (!MakeNames()) return false;
        for (int k = 0; k < kKinds; ++k)
            if (!g_nPageProp[k].valid()) g.fname(&g_nPageProp[k], kProps[k], 0);
        if (!g_nGameInst.valid()) g.fname(&g_nGameInst, L"GameInstance", 0);
        if (!g_nLocalPlayers.valid()) g.fname(&g_nLocalPlayers, L"LocalPlayers", 0);
    }
    return true;
}
uint8_t* ShellPageClass(const uint8_t* sc, int k)  // the menu's own properties (not a parent's); nullptr = none, or not of the kind's name
{
    uint8_t* cls = nullptr;
    for (const uint8_t* f = Ptr(sc, kStructProps); f && !cls; f = Ptr(f, kFieldNext)) {
        NameId n;
        if (Rd(f + kFieldName, &n) && n == g_nPageProp[k]) cls = Ptr(f, kPropClass);
    }
    return cls && RefOrTest(cls).obj && NameOf(cls) == g.cls[k] ? cls : nullptr;
}
const char* ShellOwner(void* shell, const uint8_t* sc, Args* a)  // a->outer, a->lp; nullptr = read, else why not
{
    void* inst = nullptr;
    for (int k = 0; k < kKinds && !inst; ++k) {
        const int off = g_nPageProp[k].valid() ? PropOffset(sc, g_nPageProp[k]) : -1;
        void* const page = off >= 0 ? Ptr(shell, static_cast<size_t>(off)) : nullptr;
        void* const o = page && RefOrTest(page).obj ? Ptr(page, kObjOuter) : nullptr;
        for (const uint8_t* c = Ptr(o, kObjClass); c && !inst; c = Ptr(c, kStructSuper))
            if (NameOf(c) == g_nGameInst) inst = o;
    }
    if (!inst) return "no page of the player menu to read the game instance from";
    const int lo = PropOffset(Ptr(inst, kObjClass), g_nLocalPlayers);
    int32_t num = 0;
    if (lo < 0 || !Rd(static_cast<uint8_t*>(inst) + lo + 8, &num) || num != 1) return "not exactly one local player";
    a->outer = RefOrTest(inst), a->lp = RefOrTest(Ptr(Ptr(inst, static_cast<size_t>(lo)), 0));
    return a->outer.obj && a->lp.obj ? nullptr : "the game instance or its local player is gone";
}
// args[kMap] from the player menu (a loading screen's first frame); nullptr = read, else why not
const char* FirstArgs()
{
    if (!PagePropNames()) return "a name is not known yet";
    if (!g_nPageProp[kMap].valid() || !g_nGameInst.valid() || !g_nLocalPlayers.valid()) return "a name is not known yet";
    void* const shell = MenuPrebuildShellSeen();
    if (!shell) return "the game has not made its player menu yet";
    const uint8_t* const sc = Ptr(shell, kObjClass);
    uint8_t* const cls = ShellPageClass(sc, kMap);
    if (!cls) {
        g.firstNo = true;
        return "the player menu has another map page class (a UI mod?)";
    }
    const uint64_t sp = ClassPrint(sc), pp = FirstPagePrint(sp, ClassPrint(cls));
    if (!pp) {
        g.firstNo = true;
        Log("[pageahead] no map page before the first map opening: menu %016llX, page class %016llX are not the game's own (a UI mod?)",
            static_cast<unsigned long long>(sp), static_cast<unsigned long long>(ClassPrint(cls)));
        return "the menu's or the map page's class is not the game's own (a UI mod?)";
    }
    Args a;
    a.cls = RefOrTest(cls);
    if (const char* const no = ShellOwner(shell, sc, &a)) return no;
    a.known = true;
    g.args[kMap] = a;
    g.firstShell = RefOrTest(shell);
    g.lastShellPrint = sp, g.lastPrint = pp;
    g.first = true;
    return nullptr;
}
// read behind an earlier loading screen, and all of it still there? Then it stays: closing the menu empties its page properties, so after
// an inventory, say, owner and player could not be read again (FirstArgs) until the next page is made
bool FirstKept()
{
    Args& a = g.args[kMap];
    return g.first && a.known && g.firstShell.obj && MenuPrebuildShellSeen() == g.firstShell.obj && LiveArg(g.firstShell) && LiveArg(a.outer) &&
           LiveArg(a.cls) && LiveArg(a.lp);
}
bool FirstWanted() { return g_mapMode.load(std::memory_order_relaxed) != 0 && !g.firstNo && !g.mapStopped && (g.first || !g.args[kMap].known); }
// a map opening took the first spare, or went on without it: one line, then everything is as after any opening
void FirstOpened(const char* why)
{
    if (!g.first) return;
    g.first = false;
    Log("[pageahead] the session's first map opening: %s%s (first spares made behind the loading screen %.1f ms, let go unused after %d min: %llu)",
        why ? "page made by the game: " : "the page made ahead is used", why ? why : "", g.firstMs, static_cast<int>(kFirstKeepUs / 60000000),
        static_cast<unsigned long long>(g.firstOld));
}

constexpr const char* kWaitWorld = "the controller is not in the loading screen's destination world yet";
// one spare of kind k (frame end; behind a loading screen, or for the map in an idle frame of the open map: idle);
// nullptr = made, kWaitWorld = not yet (no try), else why not
const char* Build(int k, bool idle = false)
{
    Args& a = g.args[k];
    if (!a.known) return "page not opened yet this session";
    if (!g_testOn) {
        if (!LiveArg(a.outer) || !LiveArg(a.cls) || !LiveArg(a.lp)) {
            a.known = false;
            return "recorded outer / class / local player gone";
        }
        if (!InputComponentNow(a.lp.obj)) return "the player controller's InputComponent not readable (H7)";
    }
    // S1-1: the controller's world now, once it is the loading screen's destination (changed since the screen's first frame
    // and not the seamless-travel transition map); else wait (not a try). A fast travel inside the same world keeps the world:
    // there once its area is in (StreamBehindDestinationUp). Idle map frames: the world of this map open.
    void* const w = WorldNow(a.lp.obj);
    if (idle) {
        if (!w || (w != g.mapOpenWorld && (g.menuPage < 0 || w != g.menuWorld))) return "not in the world this menu was opened in";
    } else if (!w || (w == g.worldAtStart && !StreamBehindDestinationUp()) || (g.nTransition.valid() && !g_testOn && NameOf(w) == g.nTransition)) {
        return kWaitWorld;
    }
    const Weak ww = g_testOn ? Weak{w, 0, 0} : WeakOf(w);
    if (!ww.obj) return kWaitWorld;
    // the map: only for the stock classes (allow-list; lab verify mode 2 makes it for any and logs the fingerprints)
    if (k == kMap && ModeOf(kMap) < 2 && !PrintAllowed(g.lastShellPrint, g.lastPrint)) return "the map classes are not on the allow-list";
    int compSize = 0;
    uint8_t* const comp = k == kMap ? MapComp(a.lp.obj, &compSize) : nullptr;
    if (k == kMap && !SnapComp(comp, compSize, g_snap)) return "the input component cannot be compared (bind hold)";
    const size_t m0 = PrivateBytes();
    int32_t n0 = 0, n1 = 0;
    if (g.objArray) Rd(g.objArray + 0x24, &n0);
    const uint64_t t0 = NowUs();
    g.building = true;
    void* const obj = g_testMake ? g_testMake(k) : g.orig(a.outer.obj, a.cls.obj, 0, w, a.lp.obj);
    g.building = false;
    const uint64_t t1 = NowUs();
    if (!obj) return "CreateInstanceInternal returned nothing";
    Spare s;
    if (k == kMap) {
        // the bind hold first (same call, no input in between), then the page's fingerprint and fresh image
        if (const char* why = HoldBinds(g_snap, &s.bind)) {
            g.mapStopped = true;  // the page is left unrooted (garbage, its binds as a closed stock page's); not again this session
            Log("[pageahead] map page made ahead but not kept: %s; map spares off for this session", why);
            return why;
        }
        s.print = TreePrint(obj);
        if (s.print != g.lastPrint) {
            FreeBinds(s.bind);
            if (g.first) g.first = false, g.firstNo = true, a.known = false;  // a part of the page is not the game's own: not tried again
            return "the made page's classes differ from the last open's";
        }
        s.image = ImageOf(obj, &s.treeN);
        if (g_treeCut) {
            FreeBinds(s.bind);
            if (g.first) g.first = false, g.firstNo = true, a.known = false;
            ++g.treeCuts;
            return "the page tree is larger than the walk's caps (tree truncated)";
        }
        s.idle = idle;
        if (s.bind.n) g.bindOff = s.bind.off;
    }
    const uint64_t t2 = NowUs();
    const double ms = (t2 - t0) / 1000.0;
    const double mb = (static_cast<double>(PrivateBytes()) - static_cast<double>(m0)) / (1024.0 * 1024.0);
    if (g.objArray) Rd(g.objArray + 0x24, &n1);
    s.w = g_testOn ? Weak{obj, 0, 0} : WeakOf(obj);
    s.outer = a.outer, s.cls = a.cls, s.world = ww, s.lp = a.lp;
    if (!s.w.obj || !SetRoot(s.w, true)) {
        FreeBinds(s.bind);
        return "the new page is not in the object array";
    }
    s.epoch = MenuPrebuildSettingsEpoch();
    s.input = InputTypeOf(obj);
    s.inputComp = g_testOn ? Weak{InputComponentNow(a.lp.obj), 0, 0} : WeakOf(InputComponentNow(a.lp.obj));
    s.ms = ms, s.mb = mb;
    if (k != kMap) MarkClosing(s);  // the map's binds are held instead (G16 for the map)
    g.spare[k] = s;
    ++g.builds;
    g.lastBuildMs = ms, g.lastMb = mb;
    if (k == kMap) {
        ++g.mapBuilds;
        if (idle) {
            ++g.mapIdleBuilds;
            if (g.menuPage >= 0 && g.menuPage != kPageMap) ++g.menuIdleBuilds;
            if (g.first) g.firstEndUs = NowUs();  // made now: its half hour starts here
            g.idleLogFrames = 2;  // S3-5: this frame's interval and the next one's in the log
        } else {
            g.loadBuildMs = ms;
            if (g.first) g.firstMs = ms;
        }
        g.lastBindMs = (t1 - t0) / 1000.0, g.lastImageMs = (t2 - t1) / 1000.0;
    }
    if (ModeOf(k) >= 2 || g.builds <= 3)
        Log("[pageahead] %s page made ahead in world %p%s: %.2f ms (create %.2f), %+.1f MB private (process%s), %d new object slots%s",
            kKindName[k], w, idle ? " (idle menu frame)" : "", ms, (t1 - t0) / 1000.0, mb, idle ? "" : ", streaming included",
            n1 - n0, k == kMap ? "; binds held" : "");
    if (k == kMap && ModeOf(k) >= 2)
        Log("[pageahead] map spare: %d binds held at +0x%X, tree %d objects, image %016llX, fingerprint %016llX", s.bind.n,
            s.bind.off, s.treeN, static_cast<unsigned long long>(s.image), static_cast<unsigned long long>(s.print));
    // S2-2 (review): the private-bytes delta across a build behind a loading screen also counts the streaming threads'
    // allocations, so it would trip falsely; the cap is log-only until test 6 measures a spare's own memory
    double total = 0;
    for (const Spare& x : g.spare) total += x.w.obj ? x.mb : 0;
    if (total > g_capMb.load(std::memory_order_relaxed) && g.capTrips++ < 3)
        Log("[pageahead] spares' private-bytes deltas %.1f MB > MenuPageAheadMB %d (log only: the delta includes the loading "
            "screen's streaming)", total, g_capMb.load(std::memory_order_relaxed));
    return nullptr;
}

bool BuildSlot(uint8_t* fn, size_t n, void* hook, uint8_t* slot)
{
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    uint8_t* const resume = fn + n;
    memcpy(slot, fn, n);
    memcpy(slot + n, jmpAbs, 6);
    memcpy(slot + n + 6, &resume, 8);
    memcpy(slot + 64, jmpAbs, 6);
    memcpy(slot + 64 + 6, &hook, 8);
    return true;
}

}  // namespace

// discovery on the (mapped) exe: CreateInstanceInternal by its prologue (exactly one match); nullptr or why not
const char* MenuPageAheadDiscover(const GameModule& game, uint8_t** create)
{
    const auto c = FindAll(game.text, ParsePattern(kCreateInternal));
    if (c.size() != 1) return "UUserWidget::CreateInstanceInternal";
    *create = c[0];
    return nullptr;
}

static uint8_t* g_createAt = nullptr;  // CreateInstanceInternal, once detoured
uint8_t* MenuPageAheadCreateAt() { return g_createAt; }
bool InstallMenuPageAhead(bool beforeGameCode, bool takeHooked, int mode)
{
    if (!beforeGameCode) {
        Log("[pageahead] MenuPageAhead, MapPageAhead, MenuHintAhead, CharPageAhead and TabPageAhead need the start-up install and NpcCreationPacing "
            "(its frame end; not 0 when the game starts): not installed");
        return false;
    }
    if (!takeHooked) {
        Log("[pageahead] MenuPageAhead needs MenuPrebuildLoad's TakeWidget_Private detour (the player menu's open), which is "
            "not installed (MenuBuildProbe owns that entry?): not installed");
        return false;
    }
    const GameModule& game = Game();
    uint8_t* create = nullptr;
    if (const char* why = MenuPageAheadDiscover(game, &create)) {
        Log("[pageahead] MenuPageAhead: %s not found by its pattern: not installed", why);
        return false;
    }
    // the offset MenuPrebuildLoad's install found: discovery cannot run again here, its TakeWidget_Private pattern no longer
    // matches once that function is detoured (pageaheadm 2026-12-11: the key never installed in the game)
    uint8_t *gs = nullptr, *gt = nullptr;
    const int gc = MenuPrebuildGcOffset(&gs, &gt);
    if (gc < 0) {
        Log("[pageahead] MenuPageAhead: MyGCWidget's offset not found: not installed");
        return false;
    }
    g.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    g.objArray = FindObjectArrayFromDtor();
    if (!g.fname || !g.objArray) {
        Log("[pageahead] MenuPageAhead: FName %s, GUObjectArray %s: not installed", g.fname ? "found" : "NOT found",
            g.objArray ? "found" : "NOT found");
        return false;
    }
    uint8_t* const region = AllocNearGame(96);
    if (!region) {
        Log("[pageahead] MenuPageAhead: no trampoline memory: not installed");
        return false;
    }
    BuildSlot(create, kStolen, reinterpret_cast<void*>(&CreateHook), region);
    DWORD old;
    VirtualProtect(region, 96, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, 96);
    const int64_t rel = (region + 64) - (create + 5);
    if (rel != static_cast<int32_t>(rel)) {
        Log("[pageahead] MenuPageAhead: the trampoline is out of jump range: not installed");
        return false;
    }
    g.orig = reinterpret_cast<CreateFn>(region);
    g.gcOff = gc;
    g_createAt = create;
    g.getSub = reinterpret_cast<State::GetSubFn>(gs);
    g.getType = reinterpret_cast<State::GetTypeFn>(gt);
    uint8_t code[kStolen];
    memset(code, 0x90, sizeof code);
    code[0] = 0xE9;
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(code + 1, &rel32, 4);
    if (!WriteCode(create, std::span<const uint8_t>(code, kStolen))) return false;
    g.installed = true;
    FindMemory(game);
    g_mode.store(mode, std::memory_order_relaxed);
    Log("[pageahead] MenuPageAhead %d (MapPageAhead set next): CreateInstanceInternal exe+0x%llX hooked, MyGCWidget +0x%X", mode,
        static_cast<unsigned long long>(create - game.base), gc);
    // MapPageSlateAhead's sites: found now (unpatched bytes), patched at its first build
    sl::s.take = reinterpret_cast<sl::TakeFn>(MenuPrebuildTakeFn());
    if (const char* why = sl::Discover(game, &sl::s.tail, &sl::s.vtSync, &sl::s.vtRebuilt, &sl::s.vtRelease, &sl::s.wobj))
        Log("[pageahead] MapPageSlateAhead: %s not found by its pattern: the map spare is made without Slate", why);
    else if (!sl::s.take)
        Log("[pageahead] MapPageSlateAhead: UWidget::TakeWidget not known: the map spare is made without Slate");
    else if ((sl::s.myOff = sl::MyWidgetOff(game, gc)) < 0)
        Log("[pageahead] MapPageSlateAhead: UWidget::MyWidget's offset not confirmed: the map spare is made without Slate");
    else
        sl::s.found = true;
    return true;
}

// MenuPrebuildLoad's TakeWidget_Private detour, after the original returned (game thread): MapPageSlateAhead's replays
void MenuPageAheadAfterTake(void* self)
{
    sl::AfterTake(self);
    ca::AfterTake(self);
}
void MenuPageAheadBeforeTake(void* self)
{
    ca::BeforeTake(self);  // ContainerSlateAhead: the container menu's opening hands out its held Slate
    sl::BeforeTake(self);
}
int MapPageSlateMyOff(const GameModule& game, int gc) { return sl::MyWidgetOff(game, gc); }  // self-test
// self-test: MapPageSlateAhead's discovery on the mapped exe
const char* MapPageSlateDiscover(const GameModule& game, uint8_t** tail, int* sync, int* rebuilt, int* release, int* wobj)
{
    return sl::Discover(game, tail, sync, rebuilt, release, wobj);
}

void SetMenuPageAhead(int mode, int capMb, int idle, int tabs, int slate)
{
    g_capMb.store(capMb > 0 ? capMb : 32, std::memory_order_relaxed);
    g_idle.store(idle, std::memory_order_relaxed);
    g_tabs.store(tabs, std::memory_order_relaxed);
    g.closingMark = !(tabs & 2);  // lab: bit 2 = no G16 closing mark (test H without it)
    g_slate.store(slate, std::memory_order_relaxed);
    if (g.installed || g_testOn) g_mode.store(mode, std::memory_order_relaxed);
}

// self-test seams of the idle rule
static bool g_testShown = false;
static uint64_t g_testSinceOpenUs = 0;
static double g_testBuildMs = -1;  // self-test: the idle build's cost (>= 0) instead of the fake build's
// the frame's interval and busy time (interval minus the cap's wait) into the ring of the last 10 (the idle rule's calm
// and room tests)
// ---- the page the player menu shows (mapmargin, 2026-12-15). A spare was made only behind loading screens and in an open map, so after a
// look at the System page (which lets it go: settings may change there) the next map opening had none until a map had been open again: 6 of
// the 10 openings without one in the last chain. Now any page but System will do, once per page shown, under the same idle rule.
// 0 character, 1 inventory, 2 magic, 3 map, 4 quests, 5 help, 6 system (the menu's own CurrentPage); -1 = not readable (no menu seen yet, a
// property not there): then only an open map counts, as before; -2 = the menu is closed or closing: nothing is made in those frames.
static int MenuPageNow()
{
    if (g_testOn) return g_testMenuPage;
    static NameId nPage, nActive;
    static const uint8_t* cls = nullptr;
    static int offPage = -1, offActive = -1;
    uint8_t* const shell = static_cast<uint8_t*>(MenuPrebuildShellSeen());
    if (!shell || !g.fname) return -1;
    if (const uint8_t* const c = Ptr(shell, kObjClass); c != cls) {
        if (!nPage.valid()) g.fname(&nPage, L"CurrentPage", 0);
        if (!nActive.valid()) g.fname(&nActive, L"bIsActive", 0);
        if (!nPage.valid() || !nActive.valid()) return -1;
        cls = c, offPage = PropOffset(c, nPage), offActive = PropOffset(c, nActive);
        if (offPage < 0 || offActive < 0)
            Log("[pageahead] the player menu's page cannot be read (CurrentPage %d, bIsActive %d): a map page is made in an open map only", offPage, offActive);
    }
    uint8_t page = 0xFF, active = 0;
    if (offPage < 0 || offActive < 0 || !Rd(shell + offPage, &page) || !Rd(shell + offActive, &active) || active > 1 || page > kPageSystem) return -1;
    return active ? page : -2;
}
static void NoteMenuPage()
{
    const int page = g_mapMode.load(std::memory_order_relaxed) ? MenuPageNow() : -1;
    if (page == g.menuPage) return;
    g.menuPage = page;
    if (page < 0) return;
    g.menuPageUs = NowUs();
    g.menuWorld = g.args[kMap].known ? WorldNow(g.args[kMap].lp.obj) : nullptr;
    g.idleTried = false;  // one try per page shown
    sl::s.idleTried = false;
    // System shown again (its Slate is kept while the menu is open, so the take that counts settings opens is not seen): what is
    // changed there could not be in a spare made before
    if (page == kPageSystem && g.spare[kMap].w.obj) ++g.systemDrops, DropSpare(kMap, &g.dropsSettings, "the System page is shown");
}

static void NoteFrame()
{
    const uint64_t now = NowUs();
    if (!g_testOn && g.lastFrameUs) {
        const double iv = (now - g.lastFrameUs) / 1000.0;
        const double sl = static_cast<double>(NpcPacingLastSleepUs()) / 1000.0;
        g.intMs[g.busyAt] = iv;
        g.busyMs[g.busyAt] = iv > sl ? iv - sl : 0;
        // MenuHintAhead's calm measure: the thread's own processor time. QueryThreadCycleTime counts at the processor's
        // constant time-stamp rate, so its share of the interval's time stamps is the share of the time the thread ran.
        g.workMs = -1;
        ULONG64 cy = 0;
        if ((hn::mode.load(std::memory_order_relaxed) == 0 && g_charMode.load(std::memory_order_relaxed) == 0) || !QueryThreadCycleTime(GetCurrentThread(), &cy)) {
            g.workCycles = 0;
        } else {
            const uint64_t tsc = __rdtsc();
            if (g.workCycles && tsc > g.workTsc && cy >= g.workCycles)
                g.workMs = std::min(g.busyMs[g.busyAt], iv * static_cast<double>(cy - g.workCycles) / static_cast<double>(tsc - g.workTsc));
            g.workCycles = cy;
            g.workTsc = tsc;
        }
        g.busyAt = (g.busyAt + 1) % 10;
        g.busyN = g.busyN < 10 ? g.busyN + 1 : 10;
        if (g.idleLogFrames > 0) {
            Log("[pageahead] map idle build: %s frame interval %.1f ms (busy %.1f ms); menu page %d, %s", g.idleLogFrames == 2 ? "its" : "the next",
                iv, iv > sl ? iv - sl : 0.0, g.idlePage, g.idleAtEdge ? "made after the frame's picture" : "made before the frame's picture");
            --g.idleLogFrames;
        }
    }
    g.lastFrameUs = now;
}
static void FillCalm(IdleView& v)  // the last ten frames and this one so far
{
    for (int i = 0; i < g.busyN; ++i) {  // newest first
        const int at = (g.busyAt + 9 - i) % 10;
        if (g.intMs[at] > kIdleCalmMs) break;
        ++v.calmFrames;
    }
    for (int i = 0; i < g.busyN; ++i) v.busyMaxMs = g.busyMs[i] > v.busyMaxMs ? g.busyMs[i] : v.busyMaxMs;
    const int64_t since = g_testOn ? g_testNowUs : NpcPacingSinceCapEndUs();  // at the edge: this whole frame's work
    v.nowMs = since >= 0 ? static_cast<double>(since) / 1000.0 : -1;
}
#include "char_page_ahead.h"  // namespace ch: CharPageAhead (S-051), the Character page and its skill rows
#include "tab_page_ahead.h"   // namespace tp: TabPageAhead (S-051), the Magic or Inventory page made between the press and the page change
#include "tab_page_parts.h"   // namespace pt: its smaller parts, key hints and item rows made ahead, lab counters
#include "tab_page_slate.h"   // namespace ts: TabPageSlateAhead, the waiting page's Slate made ahead (sl's second set)
#include "container_ahead.h"  // namespace ca: ContainerSlateAhead, the container menu's rows, hints and Slate made after a close for the next opening (sl's third set)
namespace {
}  // namespace
// D2: one map spare made in an idle frame of the open player menu (one try per page shown; the rule above).
// Where in the frame (mapmargin round 5, 2026-12-15). Until now this ran at the frame end's hook, which is the START of the next frame, before
// the world ticks: that frame's picture then came later by the whole build. Read back from 141 idle builds: with frame generation off the
// gap before that picture was the frame cap's 16.7 ms + the build (median 28.0, 13 of 28 at 28 ms or more), while the game thread's own frame
// was only 18.5 ms long. Now it runs after the frame's picture is handed over, before the frame-rate cap's wait, which is shortened by as much:
// the next picture is late only by what does not fit the wait (MapOpenSplit's replay uses the same place). No such edge seen: as before.
static bool MapIdleStep(bool menu)  // true = it made something or tried to: nothing else is made in this frame
{
    IdleView v;
    v.keyOn = g_mapMode.load(std::memory_order_relaxed) != 0;
    const int idle = g_mapIdle.load(std::memory_order_relaxed);
    v.idleOn = IdleAllowed(idle, idle == 1 && Ue4ssLoaded());
    if (v.keyOn && idle == 1 && !v.idleOn && g.ue4ssSkips++ == 0)
        Log("[pageahead] MapPageAheadIdle 1: UE4SS is loaded, so the spare map page is made behind loading screens only "
            "(a Lua mod could see a second map page while the menu is open; MapPageAheadIdle=2 makes it in the open menu anyway)");
    if (!v.keyOn || !v.idleOn) return false;
    v.stopped = g.mapStopped || g.stopped;
    v.spare = g.spare[kMap].w.obj != nullptr;
    v.known = g.args[kMap].known;
    v.menu = menu;
    v.mapShown = g.menuPage != -1 ? g.menuPage >= 0 && g.menuPage != kPageSystem : Live(g.mapLive) && (g_testOn ? g_testShown : HasSlate(g.mapLive.obj));
    v.inTake = (g_testDepth >= 0 ? g_testDepth : MenuPrebuildShellTakeDepth()) > 0;
    v.tried = g.idleTried;
    void* const worldNow = g.args[kMap].known ? WorldNow(g.args[kMap].lp.obj) : nullptr;
    v.sameWorld = worldNow && (worldNow == g.mapOpenWorld || (g.menuPage >= 0 && worldNow == g.menuWorld));
    v.sinceOpenUs = g_testOn ? g_testSinceOpenUs : NowUs() - (g.menuPage >= 0 ? std::max(g.mapOpenUs, g.menuPageUs) : g.mapOpenUs);
    FillCalm(v);
    v.redRisk = g.mapEst.RedRisk(v.nowMs > v.busyMaxMs ? v.nowMs : v.busyMaxMs, kIdleRedMs);
    v.estMs = IdleEstMs(v.nowMs > v.busyMaxMs ? v.nowMs : v.busyMaxMs);
    // MapPageSlateAhead: a held spare without its Slate gets it as a piece of its own (same rule, its own estimate and try)
    if (v.spare && sl::Wanted() && !sl::BuiltFor(g.spare[kMap].w.obj)) {
        IdleView p = v;
        p.spare = false, p.tried = sl::s.idleTried, p.estMs = sl::EstMs();
        if (IdleRule(p)) return false;
        sl::s.idleTried = true;
        if (const char* why = sl::Build(g.spare[kMap], true)) {
            ++sl::s.skips;
            sl::s.lastSkip = why;
            if (sl::mode.load(std::memory_order_relaxed) >= 2 || sl::s.skips <= 3)
                Log("[pageahead] map spare's Slate not built in the open menu: %s", why);
        }
        return true;
    }
    if (const char* why = IdleRule(v)) {
        if (v.mapShown && v.menu) g.lastIdleSkip = why;
        if (why == kIdleNoRoom && !g.idleBlockNoted && IdleBlockedByEstOnly(v.busyMaxMs)) {
            g.idleBlockNoted = true;  // one count per open
            const double was = g.mapEst.NoteBlocked(&g.loadBuildMs);
            if (was > 0 && IdleEstimate::LogDue(g.mapEst.asides))
                Log("[pageahead] idle map estimate: the %.2f ms build set aside after %d opens refused by it alone (busy %.1f ms); "
                    "estimate now %.1f ms (set-asides %llu)", was, g.mapEst.gap, v.busyMaxMs, IdleEstMs(),
                    static_cast<unsigned long long>(g.mapEst.asides));
        }
        return false;
    }
    g.idleTried = true;
    const IdleCause c0 = IdleCauseNow();
    const bool probe = g.mapEst.asideSinceBuild > 0;
    if (const char* why = Build(kMap, true)) {
        ++g.idleSkips;
        g.lastIdleSkip = why;
        if (ModeOf(kMap) >= 2 || g.idleSkips <= 3) Log("[pageahead] map page not made in the open menu: %s", why);
        return true;
    }
    const double ms = g_testOn && g_testBuildMs >= 0 ? g_testBuildMs : g.lastBuildMs;
    g.idlePage = g.menuPage, g.idleAtEdge = g.atEdge;
    g.edgeBuilds += g.atEdge;
    const bool slow = IdleSlow(v.busyMaxMs, ms), over = IdleOver(v.busyMaxMs, ms);
    const double before = v.estMs;
    const bool grew = g.mapEst.Add(ms, slow, over);
    if (slow && IdleEstimate::LogDue(g.mapEst.slowBuilds)) {
        ++g.idleSlowLogs;
        char why[200];
        IdleCauseText(c0, IdleCauseNow(), ms, why, sizeof why);
        Log("[pageahead] slow idle map build: %.2f ms (create %.2f, image %.2f; estimate was %.1f, busy %.1f)%s, idle build #%llu: "
            "%s; %s; next estimate %.1f ms, set aside after %d refused opens%s", ms, g.lastBindMs, g.lastImageMs, before, v.busyMaxMs,
            probe ? " [probe after a set-aside]" : "", static_cast<unsigned long long>(g.mapIdleBuilds), why,
            over ? "over the 28 ms red line" : "under the red line", IdleEstMs(),
            g.mapEst.gap, grew ? " (gap doubled)" : "");
    }
    return true;
}

// game thread, MaxTickRateHook: the frame's picture is handed over, the frame-rate cap's wait comes next
__declspec(noinline) uint64_t MenuPageAheadFrameEdge()  // not inlined: the self-test finds its call in MaxTickRateHook
{
    if (!g.installed && !g_testOn) return 0;
    if (!IsGt()) return 0;
    ++g.edges;
    if (!g.edgeDue) return ca::Edge();  // in the world, no menu up: ContainerSlateAhead's pieces (it asks itself whether the last frame ended there)
    g.edgeDue = false;
    const uint64_t t0 = NowUs();
    NoteMenuPage();  // the page as this frame left it: just opened, turned or closed = not now
    ch::NotePage();
    int32_t named = 0, mode = 0;
    const bool read = g_testFreeze == -2 ? ReadMenuFreeze(&named, &mode) : (mode = g_testFreeze, named = g_testNamed, g_testFreeze >= 0);
    if (!read || named <= 0 || mode != 0) return 0;
    const uint64_t builds = g.edgeBuilds;
    g.atEdge = true;
    const bool tab = tp::On() && tp::Step(true);  // a page announced for the next moment goes first and keeps the others out
    const bool part = tp::On() && pt::Edge(tab);  // its smaller parts: item rows while a page waits, else a key hint
    const bool slate = tab && ts::Step();         // then the waiting page's Slate, if this frame still has room (TabPageSlateAhead)
    const bool chMade = !tab && !part && !MapIdleStep(true) && ch::MenuStep(true);  // one piece per frame over all
    g.atEdge = false;
    g.edgeUs = NowUs() - t0;
    return g.edgeBuilds != builds || chMade || part || slate || (tab && tp::st.madeNow) ? std::max<uint64_t>(g.edgeUs, 1) : 0;
}

uint64_t g_endUs = 0;
uint64_t MenuPageAheadEndUs() { return g_endUs; }
// one frame of a loading screen: a page (or the map page's Slate) of the older keys
static void LoadStep(uint32_t fade, bool hooked)
{
    // S2-3: one frame after MenuPrebuildLoad's build (its frame 30), and nothing while it holds a whole tree (that tree is
    // handed out at the open, so a page spare would never be used)
    if (g.loadDone || g.loadFrames < kAfterFrames + 1 || g.stopped) return;
    if (g_testOn ? g_testPrebuildHeld : MenuPrebuildHoldsTree()) return;
    if (fade != g.fadeAtStart) {  // the loading screen started to end: nothing more (the world must not wait)
        g.loadDone = true;
        return;
    }
    if (!hooked && !g_testOn) {
        g.loadDone = true;
        ++g.skips;
        g.lastSkip = "no fade-to-game hook";
        if (g.skips <= 3) Log("[pageahead] nothing made ahead at this loading screen: %s", g.lastSkip);
        return;
    }
    if (!g_testOn && !MakeNames()) {
        g.loadDone = true;
        return;
    }
    // one page per frame (P1 is one ~16 ms call), inventory first
    for (int k = 0; k < kKinds; ++k) {
        if (g.spare[k].w.obj || !g.args[k].known || g.tried[k] || ModeOf(k) == 0 || (k == kMap && g.mapStopped)) continue;
        if (k == kMap && g.first && !GameUp()) return;  // the title screen's own loading: asked again next frame
        const char* const why = Build(k);
        if (why == kWaitWorld) {  // not a try: asked again next frame until the fade starts
            if (ModeOf(k) >= 2 && !g.waitLogged) Log("[pageahead] waiting: %s", why);
            g.waitLogged = true;
            return;
        }
        g.tried[k] = true;
        if (why) {
            if (k == kMap) g.firstWhy = why;
            ++g.skips;
            g.lastSkip = why;
            if (ModeOf(k) >= 2 || g.skips <= 3) Log("[pageahead] %s page not made ahead: %s", kKindName[k], why);
        }
        return;
    }
    // MapPageSlateAhead: the map spare's Slate in the next frame, once per loading screen (a piece of its own)
    if (sl::Wanted() && g.spare[kMap].w.obj && !sl::BuiltFor(g.spare[kMap].w.obj) && !sl::s.triedLoad) {
        sl::s.triedLoad = true;
        if (const char* why = sl::Build(g.spare[kMap], false)) {
            ++sl::s.skips;
            sl::s.lastSkip = why;
            if (sl::mode.load(std::memory_order_relaxed) >= 2 || sl::s.skips <= 3)
                Log("[pageahead] map spare's Slate not built ahead: %s", why);
        } else if (g.first) {
            g.firstMs += sl::hs[0].c.lastMs;
        }
        return;
    }
    g.loadDone = true;
}

// game thread, NpcCreationPacing's frame end
void MenuPageAheadFrameEnd()
{
    struct Took {
        uint64_t t0 = NowUs();
        ~Took() { g_endUs = NowUs() - t0 + g.edgeUs, g.edgeUs = 0; }  // with the build at the edge just before this frame
    } took;
    if (!g.installed && !g_testOn) return;
    if (!IsGt()) return;
    NoteFrame();
    sl::FrameEnd();
    NoteMenuPage();
    const int m = g_mode.load(std::memory_order_relaxed);
    const int mm = g_mapMode.load(std::memory_order_relaxed);
    // spares held: still live, still without Slate (G16 / H4), settings not opened since (H5)
    for (int k = 0; k < kKinds; ++k) {
        Spare& s = g.spare[k];
        if (!s.w.obj) continue;
        if (!Live(s.w)) {
            if (k == kMap) sl::ReleaseNow(s.w.obj);  // its Slate given back in this frame (the objects are still there)
            SetRoot(s.w, false);  // S3-2: the slot may still hold the object (marked garbage): never rooted for the session
            FreeBinds(s.bind);
            s = Spare{};
            ++g.dropsGone;
            continue;
        }
        if (!SpareInert(k)) {
            DropAll(&g.dropsGone, "a spare got Slate outside the hand-out: off for this session");
            g.stopped = true;
            Log("[pageahead] a spare page got Slate outside the hand-out: key off for this session");
            break;
        }
        if (s.epoch != MenuPrebuildSettingsEpoch()) {
            DropSpare(k, &g.dropsSettings, "settings opened (G10)");
            continue;
        }
        // S1-1: no spare outlives its world; a world change during the loading screen makes it again in the new one
        if (!LiveArg(s.lp) || WorldNow(s.lp.obj) != s.world.obj) {
            DropSpare(k, &g.dropsWorld, "the controller's world is no longer the spare's");
            g.tried[k] = false;
            if (g.inLoad) g.loadDone = false;  // the fade test below still ends the screen's builds
        }
    }
    // lab census: the map closed (its page lost Slate or is gone)
    if (g.censusOpen && !g_testOn && (!Live(g.mapLive) || !HasSlate(g.mapLive.obj))) {
        g.censusOpen = false;
        Census("close", g.censusComp, -1);
    }
    // switched off live: let the spares of that key go (no work: garbage for the next GC)
    for (int k = 0; k < kKinds; ++k)
        if (ModeOf(k) == 0 && g.spare[k].w.obj) DropSpare(k, &g.dropsGone, "key off");
    // MapPageSlateAhead switched off live: a spare with Slate built ahead is let go (made again without it)
    if (g.spare[kMap].w.obj && sl::BuiltFor(g.spare[kMap].w.obj) && !sl::Wanted())
        DropSpare(kMap, &g.dropsGone, "MapPageSlateAhead off");
    // MenuHintAhead: its own schedule (any frame outside loading screens), independent of the page keys
    if (hn::mode.load(std::memory_order_relaxed) != 0 || hn::h.n > 0 || hn::h.takeCreates > 0) {
        int32_t hnNamed = 0, hnMode = 0;
        const bool hr = g_testFreeze == -2 ? ReadMenuFreeze(&hnNamed, &hnMode)
                                           : (hnMode = g_testFreeze, hnNamed = g_testNamed, g_testFreeze >= 0);
        // without the freeze subsystem nothing is made (a menu or the main menu could not be told apart from the world)
        hn::FrameEnd(hr && hnMode == 1, !hr || hnNamed > 0, g.workMs, g.busyN ? g.busyMs[(g.busyAt + 9) % 10] : -1);
    }
    if (ca::On() || ca::Holds()) {  // ContainerSlateAhead: its own schedule too, whatever the page keys are
        int32_t caNamed = 0, caMode = 0;
        const bool cr = g_testFreeze == -2 ? ReadMenuFreeze(&caNamed, &caMode) : (caMode = g_testFreeze, caNamed = g_testNamed, g_testFreeze >= 0);
        ca::FrameEnd(cr && caMode == 1, cr && caNamed <= 0 && caMode == 0);
    }
    const bool chOn = ch::On();
    if (chOn || ch::Holds()) ch::FrameEnd();
    const bool tabOn = tp::On();
    if (tabOn || tp::st.sp.w.obj) tp::FrameEnd();
    if (tabOn || pt::Holds()) pt::FrameEnd();
    if (tabOn || tp::st.sp.w.obj) ts::FrameEnd();
    if (m == 0 && mm == 0 && !chOn && !tabOn) return;
    if (g_idle.load(std::memory_order_relaxed) && !g.idleLogged) {
        g.idleLogged = true;  // Open: build in an idle open-menu frame (>= 0.3 s after the open, last frame
                              // <= 9 ms, world paused; one ~25 ms frame); not in this version
        Log("[pageahead] MenuPageAheadIdle: not in this build (spares are made behind loading screens only)");
    }
    if (g_slate.load(std::memory_order_relaxed) && !g.slateLogged) {
        g.slateLogged = true;
        Log("[pageahead] MenuPageAheadSlate: %s", RouterHoldReady() ? "router hold ready" : "needs the CommonUI router hold, not in this build: objects only");
    }
    int32_t named = 0, mode = 0;
    const bool read = g_testFreeze == -2 ? ReadMenuFreeze(&named, &mode) : (mode = g_testFreeze, named = g_testNamed, g_testFreeze >= 0);
    if (!read || mode != 1) {
        if (g.inLoad && g.first && g.spare[kMap].w.obj) g.firstEndUs = NowUs();
        if (g.inLoad && FirstWanted() && !g.spare[kMap].w.obj && *g.firstWhy && ++g.skips <= 3)
            Log("[pageahead] no map page before the first map opening: %s", g.firstWhy);
        g.inLoad = false;
        if (g.first && g.spare[kMap].w.obj && NowUs() + g_testAgeUs - g.firstEndUs > kFirstKeepUs) {
            DropSpare(kMap, &g.firstOld, "no map opened for half an hour");
            Log("[pageahead] the map page made ahead is let go: no map opened for %d minutes (made again at the next loading screen or in an open menu)",
                static_cast<int>(kFirstKeepUs / 60000000));
        }
        const bool menu = read && named > 0 && mode == 0;  // D2: the open menu's idle frames (a named freeze: a menu)
        g.edgeDue = menu && g.edges != g.edgesSeen;         // an edge came since the last frame end: the step runs at this frame's
        g.edgesSeen = g.edges;
        if (!g.edgeDue && !(tabOn && tp::Step(menu)) && !MapIdleStep(menu) && menu) ch::MenuStep(true);
        if (chOn && read && named <= 0 && mode == 0) ch::WorldStep();
        return;
    }
    bool hooked = false;
    const uint32_t fade = g_testOn ? g_testFade : FadeToGameCalls(&hooked);
    if (!g.inLoad) {
        g.inLoad = true;
        g.loadFrames = 0;
        g.fadeAtStart = fade;
        g.loadDone = false;
        g.waitLogged = false;
        g.worldAtStart = nullptr;
        if (!g_testOn && !g.namesReady) MakeNames();  // PlayerController / World names for WorldNow (a few look-ups)
        g.firstWhy = "";
        if (FirstWanted()) {  // no map opening yet: from the player menu, now (the world being left must be known below)
            const char* no = nullptr;
            if (!FirstKept()) {
                g.args[kMap] = Args{}, g.first = false;
                no = FirstArgs();
            }
            if (no) g.firstWhy = no;
            else g.firstWhy = "no game was loaded behind this loading screen";
        }
        if (tabOn) tp::Loading();
        if (chOn) ch::LoadStart();  // the set let go; its arguments from the player menu if no opening taught them yet
        for (const Args& a : g.args)
            if (a.known && !g.worldAtStart) g.worldAtStart = WorldNow(a.lp.obj);
        if (chOn && !g.worldAtStart) g.worldAtStart = ch::StartWorld();
        for (bool& t : g.tried) t = false;
        sl::s.triedLoad = false;
        DropAll(&g.dropsLoad, "next loading screen");  // made again behind it
    }
    ++g.loadFrames;
    LoadStep(fade, hooked);
    // CharPageAhead, once the pages of the other keys are done (or stopped): behind the same screen, after them
    if (chOn && (g.loadDone || g.stopped) && g.loadFrames > kAfterFrames && !(g_testOn ? g_testPrebuildHeld : MenuPrebuildHoldsTree()))
        ch::LoadStep(fade != g.fadeAtStart, hooked || g_testOn);
}

// MapIconAhead, before the session's first map opening: the held spare page (its world map holds the marker class), the local
// player and the world it was made for; nullptr = none (or a map was opened: that list's own data is used then)
void* MapPageAheadFirstSpare(void** lp, void** world)
{
    Spare& s = g.spare[kMap];
    if (!g.first || !s.w.obj || !IsGt() || !Live(s.w) || !LiveArg(s.lp)) return nullptr;
    *lp = s.lp.obj, *world = s.world.obj;
    return s.w.obj;
}

void SetMenuHintAhead(int mode)
{
    if (mode > 1) mode = 1;  // modes 2-5 (verify, timing) are lab only (review mapshellrev S3-3)
    if (g.installed || g_testOn) hn::mode.store(mode, std::memory_order_relaxed);
}

// the place of the input component's old-style key events, looked for once: TabPageAhead and ContainerSlateAhead read it on the game thread
static bool KeySitesFound()
{
    static int found = -1;
    if (found < 0) found = TabPageFindSites(Game(), &tp::g_sites);
    return found > 0;
}
// monitor thread (and the start-up). Nothing is patched: the key lives in MenuPageAhead's hook, which MapPageAhead installs by default
void SetTabPageAhead(int mode)
{
    if (mode > 1) mode = 1;  // values 2 to 4 (compare, any class with times, times only) are lab only
    static bool looked = false, said = false;
    if (mode && !g.installed && !g_testOn) {
        if (!said) Log("[tabpage] TabPageAhead is on, but the hook it needs (MapPageAhead's) was not installed when the game started: pages are made the game's way (it takes a restart, with NpcCreationPacing not 0)");
        said = true;
        mode = 0;
    }
    if (mode && !looked && !g_testOn) {
        looked = true;
        const bool ok = KeySitesFound();
        Log("[tabpage] TabPageAhead %d%s: magic page can be made ahead, inventory page %s", mode, tp::kPrints[0].page && tp::kPrints[1].page ? "" : " (the values of the game's own pages are not known yet: at 1 nothing is made)",
            ok ? "too (its old-style key events can be held)" : "NOT (the place of its old-style key events was not found by its bytes): made the game's way");
    }
    g_tabMode.store(mode, std::memory_order_release);
    SetMenuFigurePageLater(mode >= 1 && mode <= 3 && (pt::g_parts.load() & pt::kFigure));
}

// TabPageSlateAhead (lab key for now; monitor thread, live): 0 off, 1 the audited classes, 2 (lab) the deny list alone. In a public build the
// part stays off until it has been run and reviewed.
void SetTabPageSlateAhead(int value)
{
    value = 0;
    value = value < 0 ? 0 : value > 2 ? 2 : value;
    if (sl::tabMode.exchange(value, std::memory_order_relaxed) != value) Log("[tabpage] TabPageSlateAhead=%d", value);
}
// ContainerSlateAhead (lab key for now; monitor thread, live): 0 off, 1 the game's own classes, 2 (lab) every second opening the game's, with
// comparisons, 3 (lab) any class, with UE4SS and times. In a public build it stays off until it has been run and reviewed.
void SetContainerSlateAhead(int value, int parts)
{
    value = 0;
    value = value < 0 ? 0 : value > 3 ? 3 : value;
    parts &= ca::kAllParts;
    static bool said = false;
    if (value && !g.installed && !g_testOn) {
        if (!said) Log("[container] ContainerSlateAhead is on, but the hook it needs (MapPageAhead's) was not installed when the game started: containers open the game's way (it takes a restart, with NpcCreationPacing not 0)");
        said = true;
        value = 0;
    }
    if (value && !g_testOn) {  // for the check of the session's first row; without it no rows, as TabPageAhead makes no Inventory page then
        static bool told = false;
        const bool ok = KeySitesFound();
        ca::g_keySites.store(ok, std::memory_order_relaxed);
        if (!ok && !told) told = true, Log("[container] the place of the old-style key events was not found by its bytes: item rows are made the game's way (key hints and drawing objects as set)");
    }
    const int wasParts = ca::g_parts.exchange(parts, std::memory_order_relaxed);
    sl::contMode.store(value && (parts & ca::kSlate) ? 1 : 0, std::memory_order_relaxed);
    if (ca::g_mode.exchange(value, std::memory_order_acq_rel) != value || (value && wasParts != parts)) Log("[container] ContainerSlateAhead=%d, parts %d", value, parts);
}
void SetMapPageAhead(int mode, int idle, int slate)
{
    g_mapIdle.store(idle, std::memory_order_relaxed);
    sl::mode.store(slate, std::memory_order_relaxed);
    if (g.installed || g_testOn) g_mapMode.store(mode, std::memory_order_relaxed);
}

void LogMenuPageAheadStats()
{
    if (!g.installed) return;
    hn::Stats();
    ch::Stats();
    tp::Stats();
    pt::Stats();
    ts::Stats();
    ca::Stats();
    static uint64_t mapLogged = 0;
    const uint64_t ms = g.mapBuilds + g.mapUsed + g.mapImageRefusals + g.mapBindRefusals + g.idleSkips + g.bindsLeaked + g.bindsFreed +
                        g.verifies + g.treeCuts + (g.mapStopped ? 1 : 0) + g.mapEst.asides;
    if (g_mapMode.load(std::memory_order_relaxed) && ms != mapLogged) {
        mapLogged = ms;
        Log("[pageahead] map: made %llu (%llu in the open menu, %llu of them after the frame's picture), used %llu, refused for a changed spare %llu, for no room for its "
            "binds %llu; binds given back %llu, deleted with dropped spares %llu (not deletable %llu); not made in the open menu "
            "%llu (last: %s); trees truncated %llu; verifies %llu with %llu differences; last build: create + bind hold %.2f ms, "
            "image %.2f ms; last hand-out checks %.2f ms; idle estimate %.1f ms (slow builds %llu, set aside %llu, gap %d)%s",
            static_cast<unsigned long long>(g.mapBuilds), static_cast<unsigned long long>(g.mapIdleBuilds),
            static_cast<unsigned long long>(g.edgeBuilds),
            static_cast<unsigned long long>(g.mapUsed), static_cast<unsigned long long>(g.mapImageRefusals),
            static_cast<unsigned long long>(g.mapBindRefusals), static_cast<unsigned long long>(g.bindsHeld),
            static_cast<unsigned long long>(g.bindsFreed), static_cast<unsigned long long>(g.bindsLeaked),
            static_cast<unsigned long long>(g.idleSkips), g.lastIdleSkip, static_cast<unsigned long long>(g.treeCuts),
            static_cast<unsigned long long>(g.verifies), static_cast<unsigned long long>(g.verifyDiffs), g.lastBindMs,
            g.lastImageMs, g.lastHandMs, IdleEstMs(), static_cast<unsigned long long>(g.mapEst.slowBuilds),
            static_cast<unsigned long long>(g.mapEst.asides), g.mapEst.gap, g.mapStopped ? "; map spares off for this session" : "");
    }
    static uint64_t slLogged = 0;
    const uint64_t ss = sl::hs[0].c.builds + sl::hs[0].c.adopted + sl::hs[0].c.notAdopted + sl::hs[0].c.released + sl::s.skips + sl::hs[0].c.armedLost;
    if (sl::mode.load(std::memory_order_relaxed) && ss != slLogged) {
        slLogged = ss;
        Log("[pageahead] map Slate ahead: built %llu (%llu in the open menu; last %d subtrees, %d widgets, %d held calls, %.2f ms), "
            "subtrees adopted at an open %llu (last open's held calls %.2f ms), not adopted %llu, given back %llu, not built %llu "
            "(last: %s), page take missed %llu%s",
            static_cast<unsigned long long>(sl::hs[0].c.builds), static_cast<unsigned long long>(sl::s.idleBuilds), sl::hs[0].c.lastRoots,
            sl::hs[0].c.lastWidgets, sl::hs[0].c.lastRecs, sl::hs[0].c.lastMs, static_cast<unsigned long long>(sl::hs[0].c.adopted), sl::hs[0].c.lastReplayMs,
            static_cast<unsigned long long>(sl::hs[0].c.notAdopted), static_cast<unsigned long long>(sl::hs[0].c.released),
            static_cast<unsigned long long>(sl::s.skips), sl::s.lastSkip, static_cast<unsigned long long>(sl::hs[0].c.armedLost),
            sl::s.stopped ? "; off for this session" : "");
    }
    const uint64_t sum = g.builds + g.used + g.dropsLoad + g.dropsSettings + g.dropsGone + g.dropsWorld + g.dropsStock + g.refusals + g.skips;
    if (sum == g.logged) return;
    g.logged = sum;
    Log("[pageahead] made %llu, used %llu, made as stock %llu (last: %s), let go at a loading screen %llu, at a settings "
        "open %llu, at a world change %llu, at a stock page of its kind %llu, other %llu, not made %llu (last: %s); last made "
        "%.2f ms %+.1f MB%s",
        static_cast<unsigned long long>(g.builds), static_cast<unsigned long long>(g.used), static_cast<unsigned long long>(g.refusals),
        g.lastRefusal, static_cast<unsigned long long>(g.dropsLoad), static_cast<unsigned long long>(g.dropsSettings),
        static_cast<unsigned long long>(g.dropsWorld), static_cast<unsigned long long>(g.dropsStock), static_cast<unsigned long long>(g.dropsGone), static_cast<unsigned long long>(g.skips), g.lastSkip, g.lastBuildMs, g.lastMb,
        g.stopped ? "; off for this session" : "");
}

// ---- self-test: the loading-screen schedule and the hand-out rules with fakes
namespace {
uint8_t g_fakeObj[kKinds][0x40];
int g_tMade = 0;
void* TestMake(int k)
{
    ++g_tMade;
    return g_fakeObj[k];
}
uint8_t g_fakeStock[0x40];
int g_tStock = 0;
void* TestOrig(void*, void*, uint64_t, void*, void*)
{
    ++g_tStock;
    return g_fakeStock;
}
}  // namespace
int MenuPageAheadTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            ++fails;
            Log("[pageahead] self-test FAILED: %s", what);
        }
    };
    const State saved = g;
    g = State{};
    g_testOn = true;
    g_testMake = &TestMake;
    g_tMade = 0;
    g_testDepth = 0;
    auto frames = [](int freeze, int n) {
        g_testFreeze = freeze;
        for (int i = 0; i < n; ++i) MenuPageAheadFrameEnd();
    };
    static uint8_t outer[8], cls[kKinds][8], world0[8], world[8], world2[8], world3[8], lp[8];
    for (int k = 0; k < kKinds; ++k) {
        g.args[k].outer.obj = outer, g.args[k].cls.obj = cls[k], g.args[k].world.obj = world0, g.args[k].lp.obj = lp;
        g.args[k].known = k != kStats;  // the character page not opened yet this session
    }
    g.orig = &TestOrig;
    g_tStock = 0;
    g_testWorld = world0;  // the world the page was opened in (learnt); every loading screen goes to a new UWorld
    SetMenuPageAhead(1, 32, 0, 0, 0);
    frames(0, 10);
    check(g_tMade == 0, "nothing made in the world");
    frames(1, 1);  // the loading screen's first frame: the controller still in world0
    g_testWorld = world;  // travelled to the destination
    frames(1, kAfterFrames - 1);
    check(g_tMade == 0, "nothing made before the loading screen's 31st frame (S2-3: MenuPrebuildLoad builds at its 30th)");
    frames(1, 1);
    check(g_tMade == 1 && g.spare[kInv].w.obj && g.spare[kInv].world.obj == world,
          "the inventory page made first, in the destination world (S1-1), one page per frame");
    frames(1, 5);
    check(g_tMade == 2 && g.spare[kMagic].w.obj && !g.spare[kStats].w.obj, "magic next; no page never opened this session");
    frames(0, 3);
    check(g.spare[kInv].w.obj && g.spare[kMagic].w.obj, "spares held in the world");
    // hand-out rules (against the spare's own arguments, S1-2)
    check(HandOutWhy(kInv, outer, cls[kInv], 0, world, lp) != nullptr, "no hand-out outside the player menu's open (H3)");
    g_testDepth = 1;
    check(HandOutWhy(kInv, outer, cls[kMagic], 0, world, lp) != nullptr, "no hand-out to another class (H2)");
    check(HandOutWhy(kInv, outer, cls[kInv], 5, world, lp) != nullptr, "no hand-out to a named create (H2)");
    check(HandOutWhy(kInv, outer, cls[kInv], 0, world2, lp) != nullptr, "no hand-out into another world (H2)");
    check(HandOutWhy(kInv, outer, cls[kInv], 0, world0, lp) != nullptr, "no hand-out into the learnt (old) world (S1-1)");
    g.args[kInv].world.obj = world2;  // a refusal re-learnt other arguments: the spare keeps its own (S1-2)
    check(HandOutWhy(kInv, outer, cls[kInv], 0, world2, lp) != nullptr, "the re-learnt world does not pass H2 (S1-2)");
    g.args[kInv].world.obj = world0;
    check(HandOutWhy(kInv, outer, cls[kInv], 0, world, lp) == nullptr, "hand-out at the open with the spare's arguments");
    check(HandOutWhy(kStats, outer, cls[kStats], 0, world, lp) != nullptr, "no hand-out without a spare");
    g.spare[kInv].input = 1;
    check(HandOutWhy(kInv, outer, cls[kInv], 0, world, lp) != nullptr, "no hand-out after an input type change (H6)");
    g.spare[kInv].input = 0;
    g.spare[kInv].inputComp = Weak{lp, 0, 0};
    check(HandOutWhy(kInv, outer, cls[kInv], 0, world, lp) != nullptr, "no hand-out after an InputComponent change (H7)");
    g.spare[kInv].inputComp = Weak{};
    g_testDepth = 0;
    g_tabs.store(1);
    check(HandOutWhy(kInv, outer, cls[kInv], 0, world, lp) == nullptr, "tab switch hand-out with the lab switch");
    g_tabs.store(0);
    // the hand-out path of CreateHook: the spare returned, RootSet cleared, slot emptied, no stock create
    g_testDepth = 1;
    check(CreateHook(outer, cls[kInv], 0, world, lp) == g_fakeObj[kInv] && !g.spare[kInv].w.obj && g.used == 1 && g_tStock == 0,
          "CreateHook hands the spare out");
    check(CreateHook(outer, cls[kInv], 0, world, lp) == g_fakeStock && g_tStock == 1, "the next open of that page is stock");
    // S1-3: a refused create of a held kind makes a stock page; the spare is let go
    check(CreateHook(outer, cls[kMagic], 0, world2, lp) == g_fakeStock && !g.spare[kMagic].w.obj && g.dropsStock == 1,
          "a stock page of a held kind lets the spare go (S1-3)");
    g_testDepth = 0;
    // next loading screen: spares let go at its start, made again from its 31st frame in the new destination
    frames(1, 1);
    g_testWorld = world2;
    frames(1, kAfterFrames + 2);
    check(g_tMade == 4 && g.spare[kInv].world.obj == world2 && g.spare[kMagic].world.obj == world2, "made again behind the new loading screen");
    // S1-1: the world changes again during the same loading screen: dropped and made again in the new one
    g_testWorld = world3;
    frames(1, 1);
    check(g.dropsWorld == 2 && g_tMade == 5 && g.spare[kInv].world.obj == world3, "a world change during the screen: made again (S1-1)");
    frames(1, 2);
    check(g_tMade == 6 && g.spare[kMagic].world.obj == world3, "both made again in the new world");
    // in the world: a spare never outlives its world
    frames(0, 2);
    g_testWorld = world;
    frames(0, 1);
    check(!g.spare[kInv].w.obj && !g.spare[kMagic].w.obj && g.dropsWorld == 4, "spares let go when the world is no longer theirs");
    // a loading screen whose world does not change: nothing made (waiting, not a try)
    frames(1, kAfterFrames + 5);
    check(g_tMade == 6 && !g.spare[kInv].w.obj, "nothing made while the controller stays in the screen's first world");
    // S2-3: MenuPrebuildLoad holds a whole tree: no page made
    frames(0, 2);
    frames(1, 1);
    g_testWorld = world2;
    g_testPrebuildHeld = true;
    frames(1, kAfterFrames + 3);
    check(g_tMade == 6, "nothing made while MenuPrebuildLoad holds a tree (S2-3)");
    g_testPrebuildHeld = false;
    // a loading screen whose fade started before the 31st frame: nothing made
    frames(0, 2);
    frames(1, 1);
    g_testWorld = world3;
    frames(1, 2);
    g_testFade = 9;
    frames(1, kAfterFrames + 2);
    check(g_tMade == 6, "nothing made once the loading screen started to end");
    // key off live: spares let go, nothing made
    g_testFade = 0;
    frames(0, 2);
    SetMenuPageAhead(0, 32, 0, 0, 0);
    frames(1, 1);
    g_testWorld = world;
    frames(1, kAfterFrames + 2);
    check(g_tMade == 6 && !g.spare[kInv].w.obj, "nothing made with the key off");
    g_testWorld = nullptr;
    g_testPrebuildHeld = false;
    g_testFreeze = -2;
    g_testFade = 0;
    g_testOn = false;
    g_testMake = nullptr;
    g_testDepth = -1;
    g_mode.store(0);
    g = saved;
    return fails;
}

// ---- self-test (MapPageAhead): the bind hold, the idle rule and the map's build / hand-out with fakes
namespace {
alignas(8) uint8_t g_tComp[0x100];
alignas(8) uint64_t g_tArr[64], g_tArr2[8];
alignas(8) uint64_t g_tBind[8][2];  // fake bind objects: {vtable, x}
bool g_tAppend = false;
uint64_t g_tImg = 1;
bool TestVt(uint64_t vt) { return vt == 0x1111; }
void TestComp(int num, int max, int num2)
{
    memset(g_tComp, 0, sizeof g_tComp);
    uint64_t p = reinterpret_cast<uint64_t>(g_tArr), p2 = reinterpret_cast<uint64_t>(g_tArr2);
    memcpy(g_tComp + 0x40, &p, 8), memcpy(g_tComp + 0x48, &num, 4), memcpy(g_tComp + 0x4C, &max, 4);
    const int max2 = 8;
    memcpy(g_tComp + 0x60, &p2, 8), memcpy(g_tComp + 0x68, &num2, 4), memcpy(g_tComp + 0x6C, &max2, 4);
    for (int i = 0; i < 64; ++i) g_tArr[i] = 0x7000 + static_cast<uint64_t>(i);
    for (int i = 0; i < 8; ++i) g_tBind[i][0] = 0x1111;
}
int32_t TestNum(int off) { int32_t n; memcpy(&n, g_tComp + off + 8, 4); return n; }
void TestAppend(int n)  // what BindAction does: entries at the end, Num up
{
    int32_t num = TestNum(0x40);
    for (int i = 0; i < n; ++i) g_tArr[num + i] = reinterpret_cast<uint64_t>(g_tBind[i]);
    num += n;
    memcpy(g_tComp + 0x48, &num, 4);
}
void* TestMakeMap(int k)
{
    ++g_tMade;
    if (k == kMap && g_tAppend) TestAppend(3);
    return g_fakeObj[k];
}
uint64_t TestImage(void*, int* n)
{
    *n = 7;
    return g_tImg;
}
}  // namespace
int MapPageAheadTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            ++fails;
            Log("[pageahead] map self-test FAILED: %s", what);
        }
    };
    const State saved = g;
    g = State{};
    g_testOn = true;
    g_testVt = &TestVt;
    // bind hold: appended entries taken off and put back at the end
    TestComp(3, 16, 2);
    BindStash b;
    check(SnapComp(g_tComp, 0x100, g_snap) && g_snap.nArr == 2, "two array headers seen in the fake component");
    TestAppend(3);
    check(!HoldBinds(g_snap, &b) && b.n == 3 && b.off == 0x40 && TestNum(0x40) == 3 && b.e[0] == g_tBind[0],
          "three appended binds taken off, Num back to 3");
    check(!RebindRoom(b), "room to put them back");
    g_tArr[3] = 0x9999;  // something else appended meanwhile (another widget's bind)
    int32_t four = 4;
    memcpy(g_tComp + 0x48, &four, 4);
    Rebind(b);
    check(TestNum(0x40) == 7 && g_tArr[4] == reinterpret_cast<uint64_t>(g_tBind[0]) && g_tArr[6] == reinterpret_cast<uint64_t>(g_tBind[2]) && b.n == 0,
          "put back at the end, after what came meanwhile");
    TestComp(3, 16, 2);
    SnapComp(g_tComp, 0x100, g_snap);
    check(!HoldBinds(g_snap, &b) && b.n == 0, "nothing bound: nothing held");
    TestComp(3, 16, 2);
    SnapComp(g_tComp, 0x100, g_snap);
    {  // an empty array (all-zero header at 0x80) gets its first two entries
        static uint64_t fresh[4];
        fresh[0] = reinterpret_cast<uint64_t>(g_tBind[0]), fresh[1] = reinterpret_cast<uint64_t>(g_tBind[1]);
        const uint64_t fp = reinterpret_cast<uint64_t>(fresh);
        const int32_t two = 2, fourMax = 4;
        memcpy(g_tComp + 0x80, &fp, 8), memcpy(g_tComp + 0x88, &two, 4), memcpy(g_tComp + 0x8C, &fourMax, 4);
        check(!HoldBinds(g_snap, &b) && b.n == 2 && b.off == 0x80 && TestNum(0x80) == 0 && b.e[1] == g_tBind[1],
              "an empty array's first entries: taken off, Num back to 0");
    }
    TestComp(3, 16, 2);
    SnapComp(g_tComp, 0x100, g_snap);
    TestAppend(2);
    g_tComp[0x90] = 1;
    check(HoldBinds(g_snap, &b) && TestNum(0x40) == 5, "a change outside the arrays: refused, nothing written");
    TestComp(3, 16, 2);
    SnapComp(g_tComp, 0x100, g_snap);
    TestAppend(2);
    int32_t three = 3;
    memcpy(g_tComp + 0x68, &three, 4);
    check(HoldBinds(g_snap, &b) != nullptr, "two arrays changed: refused");
    TestComp(3, 16, 2);
    SnapComp(g_tComp, 0x100, g_snap);
    TestAppend(2);
    g_tBind[1][0] = 0x2222;
    check(HoldBinds(g_snap, &b) != nullptr, "an appended entry without a known vtable: refused");
    g_tBind[1][0] = 0x1111;
    TestComp(3, 16, 2);
    SnapComp(g_tComp, 0x100, g_snap);
    g_tArr[1] = 0x5555;  // an earlier entry moved
    TestAppend(1);
    check(HoldBinds(g_snap, &b) != nullptr, "earlier entries moved: refused");
    TestComp(15, 16, 2);
    BindStash full;
    full.comp = g_tComp, full.off = 0x40, full.n = 2;
    check(RebindRoom(full) == kNoRoom, "no room for the binds: refused");
    {   // a full array grown with the game's allocator: entries kept, the old buffer freed, room for the binds; without the allocator refused
        const MallocFn wasM = g_malloc;
        const FreeFn wasF = g_freeMem;
        static uint64_t grown[64];
        static void* freed = nullptr;
        static size_t asked = 0;
        g_malloc = nullptr, g_freeMem = nullptr;
        check(GrowRoom(full) == kNoRoom && TestNum(0x40) == 15, "full array, no allocator: refused, nothing written");
        g_malloc = [](size_t n, uint32_t) -> void* { asked = n; return grown; };
        g_freeMem = [](void* p) { freed = p; };
        TestComp(15, 16, 2);
        full.e[0] = g_tBind[0], full.e[1] = g_tBind[1];
        int32_t cap = 0;
        const bool ok = !GrowRoom(full);
        memcpy(&cap, g_tComp + 0x4C, 4);
        check(ok && cap == 17 + 6 + 16 && asked == static_cast<size_t>(cap) * 8 && freed == g_tArr && TestNum(0x40) == 15 && grown[0] == 0x7000 &&
                  grown[14] == 0x700E && !RebindRoom(full),
              "full array: grown as the game would, entries kept, the old buffer freed");
        Rebind(full);
        check(TestNum(0x40) == 17 && grown[15] == reinterpret_cast<uint64_t>(g_tBind[0]) && grown[16] == reinterpret_cast<uint64_t>(g_tBind[1]),
              "then the binds at its end");
        g_malloc = wasM, g_freeMem = wasF;
    }
    // the idle rule (D2)
    IdleView v;
    v.keyOn = v.idleOn = v.known = v.mapShown = v.sameWorld = v.menu = true;
    v.sinceOpenUs = 400000, v.calmFrames = 10, v.busyMaxMs = 9, v.estMs = 12, v.nowMs = 5;
    check(IdleRule(v) == nullptr, "an idle open map: build");
    IdleView w = v;
    w.sinceOpenUs = 200000;
    check(IdleRule(w) != nullptr, "not before 0.3 s after the open");
    w = v, w.calmFrames = 9;
    check(IdleRule(w) != nullptr, "not after a long frame");
    w = v, w.busyMaxMs = 14;
    check(IdleRule(w) != nullptr, "not when busy time + estimate is over 25 ms");
    w = v, w.nowMs = 14;
    check(IdleRule(w) != nullptr, "not when this frame has no room left");
    w = v, w.tried = true;
    check(IdleRule(w) != nullptr, "one try per open");
    w = v, w.spare = true;
    check(IdleRule(w) != nullptr, "not while a spare is held");
    w = v, w.mapShown = false;
    check(IdleRule(w) != nullptr, "not when the map is not shown");
    w = v, w.busyMaxMs = 14;
    check(IdleRule(w) == kIdleNoRoom, "the estimate's refusal is told apart (idleest)");
    // idleest: the estimate's ageing rule (idle_estimate.h), sequences of build costs -> decisions
    {
        IdleEstimate e;
        e.Add(8, false, false), e.Add(8, false, false), e.Add(8, false, false);
        e.Add(17.1, true, IdleOver(8, 17.1));  // the mapdrift session: one slow build (8 + 17.1 = 25.1: under the red line)
        check(e.Max() == 17.1 && e.gap == 3 && e.asideSinceBuild == 0 && e.lastAside == 0, "a slow build under 28 ms keeps the gap");
        check(e.Est(8, kIdleRedMs) == 8 && e.Est(10.5, kIdleRedMs) == 8 && e.Est(11, kIdleRedMs) == 17.1,
              "one outlier among three normal builds: the next-largest is the estimate while its repeat stays under 28 ms");
        check(e.NoteBlocked() == 0 && e.NoteBlocked() == 0, "two refused opens: the slow sample stays");
        check(e.NoteBlocked() == 17.1 && e.Max() == 8 && e.asides == 1 && e.asideSinceBuild == 1 && e.lastAside == 17.1,
              "the third: set aside, estimate 8, remembered for the guard");
        check(!e.RedRisk(8, kIdleRedMs) && e.RedRisk(11, kIdleRedMs), "guard: busy 8 + 17.1 builds, busy 11 + 17.1 >= 28 does not");
        check(!e.Add(9, false, false) && e.gap == 3 && e.asideSinceBuild == 0 && e.blocked == 0 && e.lastAside == 0,
              "a fitting probe: gap 3, guard sample forgotten");
        IdleEstimate f;
        f.Add(17.1, true, false), f.Add(16, true, false);
        for (int i = 0; i < 3; ++i) f.NoteBlocked();
        check(f.Max() == 16 && f.asideSinceBuild == 1, "two slow samples: the largest goes first");
        for (int i = 0; i < 3; ++i) f.NoteBlocked();
        check(f.Max() == 0 && f.asideSinceBuild == 2 && f.lastAside == 17.1, "then the next: the start value applies, the guard keeps 17.1");
        check(f.Add(18, true, true) && f.gap == 6 && f.backoffs == 1 && f.lastAside == 18, "an over-running probe doubles the gap");
        check(!f.Add(7, false, false) && f.gap == 3 && f.lastAside == 0, "a build under the red line brings it back to 3");
        IdleEstimate c;  // review S2-2: the comfort margin alone never doubles the gap
        c.Add(14, IdleSlow(9, 14), IdleOver(9, 14));
        for (int i = 0; i < 3; ++i) c.NoteBlocked();
        check(!c.Add(14, IdleSlow(9, 14), IdleOver(9, 14)) && c.gap == 3 && c.backoffs == 0 && c.slowBuilds == 2,
              "14 ms at busy 9 (23 ms): slow by the margin, not over: gap stays 3");
        IdleEstimate z;
        check(z.NoteBlocked() == 0 && z.NoteBlocked() == 0 && z.NoteBlocked() == 0 && z.blocked == 0 && z.asides == 0,
              "nothing to set aside: no change");
        double start = 16;  // review S3-1: an empty window locked by the loading-screen build
        check(z.NoteBlocked(&start) == 0 && z.NoteBlocked(&start) == 0 && z.NoteBlocked(&start) == 16 && start == 0 &&
                  z.lastAside == 0 && z.asides == 1,
              "empty window: the loading-screen start value is set aside (not a guard sample)");
        check(IdleEstimate::LogDue(10) && !IdleEstimate::LogDue(11) && IdleEstimate::LogDue(20), "slow-build lines: 10, then every 10th");
        // machines where every build costs the same (busy 8, start estimate 12, margin 1.25), with the red-frame guard
        auto model = [&](double cost, int* overs) {
            IdleEstimate m;
            int builds = 0;
            *overs = 0;
            for (int open = 0; open < 200; ++open) {
                const double est = 1.25 * (m.Max() > 0 ? m.Max() : 12.0);
                if (8 + est > kIdleBudgetMs) {
                    if (IdleBlockedByEstOnly(8)) m.NoteBlocked();
                    continue;
                }
                if (m.RedRisk(8, kIdleRedMs)) continue;
                ++builds;
                *overs += IdleOver(8, cost) ? 1 : 0;
                m.Add(cost, IdleSlow(8, cost), IdleOver(8, cost));
            }
            return builds;
        };
        int overs = 0;
        check(model(20, &overs) == 1 && overs == 1, "every build 20 ms at busy 8 (28 ms, red): the first only, then stock");
        check(model(30, &overs) == 1 && overs == 1, "every build 30 ms: the first only (unmeasured before it), then stock");
        check(model(19, &overs) == 50 && overs == 0, "every build 19 ms (27 ms, not red): one build per 4 opens, none red");
        check(model(9, &overs) == 200 && overs == 0, "every build 9 ms: a build every open");
    }
    // the map's build behind a loading screen, its hand-out, a changed spare, the idle build
    static uint8_t outer[8], cls[8], world0[8], world[8], lp[8];
    g.args[kMap].outer.obj = outer, g.args[kMap].cls.obj = cls, g.args[kMap].world.obj = world0, g.args[kMap].lp.obj = lp;
    g.args[kMap].known = true;
    g.lastPrint = 0x5EED;  // TreePrint under the self-test
    g.orig = &TestOrig;
    g_testMake = &TestMakeMap;
    {   // the fresh image's check: the noted memory, any changed word refuses, another page or tree size too
        static uint64_t mem[3][12];
        for (int s = 0; s < 3; ++s)
            for (int q = 0; q < 12; ++q) mem[s][q] = static_cast<uint64_t>(s * 100 + q);
        g_mapImg.n = 0, g_mapImg.full = false;
        AddSeg(g_mapImg, mem[0], 96), AddSeg(g_mapImg, nullptr, 64), AddSeg(g_mapImg, mem[1], 56), AddSeg(g_mapImg, mem[2], 8);
        g_mapImg.page = mem, g_mapImg.tree = 3;
        uint64_t h0 = 0;
        check(g_mapImg.n == 3 && SegHash(g_mapImg, &h0) && ImageSame(mem, h0, 3), "fresh image: the same memory passes");
        int missed = 0;
        for (int s = 0; s < 3; ++s)
            for (int q = 0; q < (s == 0 ? 12 : s == 1 ? 7 : 1); ++q)
                for (const uint64_t bit : {1ull, 1ull << 63}) mem[s][q] ^= bit, missed += ImageSame(mem, h0, 3), mem[s][q] ^= bit;
        check(missed == 0 && ImageSame(mem, h0, 3), "fresh image: every changed bit in any noted word refuses");
        std::swap(mem[0][1], mem[0][5]);
        check(!ImageSame(mem, h0, 3), "fresh image: two words changed over refuse");
        std::swap(mem[0][1], mem[0][5]);
        mem[1][7] = 1, mem[2][1] = 1;
        check(ImageSame(mem, h0, 3) && !ImageSame(mem, h0, 4) && !ImageSame(mem[0] + 1, h0, 3), "fresh image: memory outside it does not count, another page or size refuses");
        g_mapImg.seg[1].p = nullptr;
        check(!ImageSame(mem, h0, 3), "fresh image: memory that is gone refuses");
        g_mapImg.n = 0, g_mapImg.page = nullptr;
    }
    g_testImage = &TestImage;
    g_testComp = g_tComp, g_testCompSize = 0x100;
    g_testDepth = 0;
    g_tMade = 0, g_tStock = 0;
    g_testWorld = world0;
    g_testUe4ss = 0;
    g_testFreeBind = [](void*) {};
    TestComp(3, 32, 2);
    g_tAppend = true;
    SetMenuPageAhead(0, 32, 0, 0, 0);
    SetMapPageAhead(1, 1, 0);
    auto frames = [](int freeze, int n) {
        g_testFreeze = freeze;
        for (int i = 0; i < n; ++i) MenuPageAheadFrameEnd();
    };
    frames(1, 1);
    g_testWorld = world;
    frames(1, kAfterFrames + 2);
    check(g_tMade == 0 && !g.spare[kMap].w.obj, "mode 1: no map spare for classes not on the allow-list");
    check(PrintAllowed(0xBCD7EB0EA821AFAAull, 0x693943B08ECA89BFull) && !PrintAllowed(0, 0x693943B08ECA89BFull) &&
              !PrintAllowed(0xBCD7EB0EA821AFAAull, 0),
          "the stock (shell, page) pair is on the allow-list, a changed shell or page is not");
    frames(0, 2);
    SetMapPageAhead(2, 1, 0);  // lab verify: any fingerprint (logged)
    frames(1, 1);
    g_testWorld = world0;
    frames(1, kAfterFrames + 2);
    check(g_tMade == 1 && g.spare[kMap].w.obj && g.spare[kMap].bind.n == 3 && TestNum(0x40) == 3 && g.spare[kMap].image == 1 &&
              g.spare[kMap].treeN == 7,
          "map spare made behind a loading screen, its 3 binds held, image taken");
    frames(0, 2);
    g_testDepth = 1;
    check(CreateHook(outer, cls, 0, world0, lp) == g_fakeObj[kMap] && TestNum(0x40) == 6 && g.mapUsed == 1 && g_tStock == 0 &&
              g.mapLive.obj == g_fakeObj[kMap] && !g.spare[kMap].w.obj && g_tMade == 2 && g.bindsFreed == 3,
          "map spare handed out at the open, its binds put back; mode 2: a throw-away stock page made, its binds deleted");
    g_testDepth = 0;
    // idle frames of that open map: one spare made once 0.3 s passed and the frames are calm
    for (int i = 0; i < 10; ++i) g.intMs[i] = 16.7, g.busyMs[i] = 8;
    g.busyN = 10;
    g_testShown = true;
    g_testNamed = 1;
    g_testSinceOpenUs = 100000;
    frames(0, 3);
    check(g_tMade == 2, "no idle build before 0.3 s");
    g_testUe4ss = 1;
    SetMapPageAhead(2, 1, 0);
    g_testSinceOpenUs = 400000;
    frames(0, 2);
    check(g_tMade == 2 && g.ue4ssSkips > 0, "MapPageAheadIdle 1 with UE4SS loaded: no idle build");
    g_testUe4ss = 0;
    g_testSinceOpenUs = 400000;
    frames(0, 1);
    check(g_tMade == 3 && g.spare[kMap].w.obj && g.spare[kMap].idle && g.mapIdleBuilds == 1 && TestNum(0x40) == 6,
          "an idle frame of the open map: one spare made, binds held");
    g.spare[kMap] = Spare{};  // (as if used)
    frames(0, 3);
    check(g_tMade == 3, "one idle try per open");
    // a spare changed while held: refused at the hand-out, made as stock, the spare let go
    g.idleTried = false;
    frames(0, 1);
    check(g_tMade == 4 && g.spare[kMap].w.obj, "made again after a new open");
    g_tImg = 2;
    g_testDepth = 1;
    check(CreateHook(outer, cls, 0, world0, lp) == g_fakeStock && g.mapImageRefusals == 1 && !g.spare[kMap].w.obj && g.bindsFreed == 6 &&
              g.bindsLeaked == 0,
          "a changed spare: made as stock, let go, its binds deleted");
    g_testDepth = 0;
    {   // any page of the player menu but System (mapmargin): a spare let go at the System page is made again on the next page
        g_tImg = 1;
        g_testShown = false;  // no open map
        const int made = g_tMade;
        g.idleTried = true;
        g_testMenuPage = kPageSystem;
        frames(0, 3);
        check(g_tMade == made && !g.spare[kMap].w.obj, "player menu: nothing made on the System page");
        g_testMenuPage = 1;
        g_testSinceOpenUs = 200000;
        frames(0, 2);
        check(g_tMade == made, "player menu: not before 0.3 s on the next page");
        g_testSinceOpenUs = 400000;
        frames(0, 3);
        check(g_tMade == made + 1 && g.spare[kMap].w.obj && g.spare[kMap].idle && g.menuIdleBuilds == 1, "player menu: one made on the inventory page");
        g_testMenuPage = 2;
        frames(0, 2);
        check(g_tMade == made + 1 && g.spare[kMap].w.obj, "player menu: kept on the next page");
        g_testMenuPage = kPageSystem;  // shown again without a new take: the settings count stays
        frames(0, 1);
        check(!g.spare[kMap].w.obj && g.systemDrops == 1, "player menu: let go as soon as the System page shows");
        g_testMenuPage = 0;
        g_testWorld = world;  // another world than the menu's: not made
        g.menuPage = 0, g.menuWorld = world0, g.idleTried = false;
        frames(0, 2);
        check(g_tMade == made + 1, "player menu: not in another world than the menu was opened in");
        g_testWorld = world0;
        g_testMenuPage = -2;  // the menu closing: the old map page may still have its Slate
        g_testShown = true;
        g.idleTried = false;
        frames(0, 2);
        check(g_tMade == made + 1, "player menu closed or closing: nothing made, also with the last map page still there");
        {   // the step runs at the frame's edge once one was seen, and only there; the frame's own work counts
            const State was = g;
            g_testMenuPage = 1;
            g_testWorld = world0;
            frames(0, 1);  // the page noted; no edge seen yet: made at the frame end, as before
            check(g_tMade == made + 2 && !g.idleAtEdge, "no edge seen: made at the frame end");
            g.spare[kMap] = Spare{};
            g.idleTried = false;
            MenuPageAheadFrameEdge();
            check(g_tMade == made + 2, "edge: no step that no frame end asked for");
            const int at = g_tMade;
            g.idleTried = true;
            frames(0, 1);
            check(g.edgeDue, "edge: the frame end leaves the step to the edge");
            g.idleTried = false;
            g_testNowUs = 26000;
            MenuPageAheadFrameEdge();
            check(g_tMade == at, "edge: a frame that already worked 26 ms gets no build");
            frames(0, 1);
            check(g_tMade == at, "edge: nothing at the frame end while edges come");
            g_testNowUs = 8000;
            const uint64_t took = MenuPageAheadFrameEdge();
            check(took > 0 && MenuPageAheadFrameEdge() == 0, "edge: a build is reported once (HitchLedger's work)");
            check(g_tMade == at + 1 && g.idleAtEdge && g.edgeBuilds == 1 && g.idlePage == 1, "edge: the spare made after the frame's picture");
            frames(0, 1);
            g.spare[kMap] = Spare{};
            g.idleTried = false;
            g_testMenuPage = 2;  // turned in this frame, after the frame end
            g_testSinceOpenUs = 1000;
            MenuPageAheadFrameEdge();
            check(g_tMade == at + 1, "edge: a page turned in this very frame: not now");
            g_testNowUs = -1;
            g_testSinceOpenUs = 400000;
            g_tMade = made + 1;  // the checks below go on from here
            g = was;
        }
        g_testMenuPage = -1;
        g_testShown = true;
        g.idleTried = false;
        g_testSinceOpenUs = 400000;
    }
    // idleest (review S3-3): MapIdleStep's once-per-open count, the set-aside, the probe, the slow-build line, the red guard
    {
        auto newOpen = [] { g.idleTried = false, g.idleBlockNoted = false; };  // what NoteMapOpen resets
        g.spare[kMap] = Spare{};
        g.mapEst = IdleEstimate{};
        g.mapEst.Add(17.1, true, false);  // busy 8: 8 + 1.25 x 17.1 = 29.4 > 25
        const int made0 = g_tMade;
        for (int open = 1; open <= 2; ++open) {
            newOpen();
            frames(0, 3);
            check(g_tMade == made0 && g.mapEst.blocked == open, "refused by the estimate alone: counted once per open (3 frames)");
        }
        newOpen();
        frames(0, 1);
        check(g_tMade == made0 && g.mapEst.asides == 1 && g.mapEst.lastAside == 17.1, "the third open: the 17.1 ms build set aside");
        g_testBuildMs = 18;  // the probe: slow by the margin (8 + 22.5 > 25), under the red line (26)
        const uint64_t logs0 = g.idleSlowLogs;
        frames(0, 1);
        check(g_tMade == made0 + 1 && g.mapEst.Max() == 18 && g.mapEst.gap == 3 && g.mapEst.lastAside == 0 &&
                  g.idleSlowLogs == logs0 + 1,
              "the same open's next frame: the probe made, its slow-build line written, gap 3");
        g.spare[kMap] = Spare{};
        g.mapEst = IdleEstimate{};
        g.mapEst.Add(24.1, true, false);
        for (int open = 1; open <= 3; ++open) newOpen(), frames(0, 1);
        newOpen();
        frames(0, 2);
        check(g_tMade == made0 + 1 && g.mapEst.lastAside == 24.1 && !strcmp(g.lastIdleSkip, kIdleRedRisk),
              "red guard: busy 8 + the 24.1 ms set aside >= 28: no build");
        for (int i = 0; i < 10; ++i) g.busyMs[i] = 3;
        frames(0, 1);
        check(g_tMade == made0 + 2, "busy 3 + 24.1 = 27.1: the probe made");
        for (int i = 0; i < 10; ++i) g.busyMs[i] = 8;
        // mapzero's first run: one 16.2 ms build among normal ones: the very next open builds again (it waited three opens)
        g.spare[kMap] = Spare{};
        g.mapEst = IdleEstimate{};
        for (const double ms : {9.0, 9.0, 9.0, 16.2}) g.mapEst.Add(ms, ms > 13, false);
        g_testBuildMs = 9;
        newOpen();
        frames(0, 1);
        check(g_tMade == made0 + 3 && g.mapEst.asides == 0, "one slow build among normal ones does not refuse the next open's build");
        g_testBuildMs = -1;
        g.spare[kMap] = Spare{};
    }
    // key off: nothing more
    const int madeOff = g_tMade;  // 4 + the player menu's one + the three idleest builds above
    SetMapPageAhead(0, 1, 0);
    g.idleTried = false;
    frames(0, 2);
    check(madeOff == 8 && g_tMade == madeOff, "nothing made with the key off");
    check(IdleAllowed(1, false) && !IdleAllowed(1, true) && IdleAllowed(2, true) && !IdleAllowed(0, false),
          "MapPageAheadIdle: 1 = unless UE4SS is loaded, 2 = always, 0 = never");
    // ---- before the session's first map opening (mapfirst): everything read from a fake player menu
    {
        static uint8_t shell[0x200], sc[0x100], fMap[0x80], fStats[0x80], mapCls[0x100], otherCls[0x100], stats[0x100], inst[0x200], ic[0x100],
            icUp[0x100], fLp[0x80], title[8];
        auto ptr = [](uint8_t* at, const void* p) { memcpy(at, &p, 8); };
        auto name = [](uint8_t* at, uint32_t i) {
            const NameId n{i, 0};
            memcpy(at, &n, 8);
        };
        auto num = [](uint8_t* at, int32_t val) { memcpy(at, &val, 4); };
        // the menu {its class: properties STATSMENU +0x108, MapQuestMenu +0x100 of class mapCls}, its character page (outer: the game
        // instance, a subclass of GameInstance, with one local player)
        ptr(shell + kObjClass, sc), ptr(sc + kStructProps, fStats), ptr(fStats + kFieldNext, fMap);
        name(fStats + kFieldName, 78), num(fStats + kPropOffset, 0x108);
        name(fMap + kFieldName, 79), num(fMap + kPropOffset, 0x100), ptr(fMap + kPropClass, mapCls);
        name(mapCls + kObjName, 77), name(otherCls + kObjName, 70);
        ptr(shell + 0x108, stats), ptr(stats + kObjOuter, inst), ptr(inst + kObjClass, ic);
        name(ic + kObjName, 71), ptr(ic + kStructSuper, icUp), name(icUp + kObjName, 80), ptr(icUp + kStructProps, fLp);
        name(fLp + kFieldName, 81), num(fLp + kPropOffset, 0x40);
        static void* players[1];
        players[0] = lp;
        ptr(inst + 0x40, players), num(inst + 0x48, 1);
        g_nPageProp[kStats] = NameId{78, 0}, g_nPageProp[kMap] = NameId{79, 0}, g_nGameInst = NameId{80, 0}, g_nLocalPlayers = NameId{81, 0};
        MenuPrebuildTestShellSeen(shell);
        auto session = [&] {  // a new session at the title screen: nothing learnt
            g = State{};
            g.orig = &TestOrig;
            g.cls[kMap] = NameId{77, 0};
            g_testWorld = title;
            g_testGameUp = 1;
            g_testShellPrint = reinterpret_cast<uint64_t>(sc), g_testPagePrint = reinterpret_cast<uint64_t>(mapCls);
            g_testAgeUs = 0;
            g_testDepth = 0;
            g_tMade = g_tStock = 0;
            g_tImg = 1;
            TestComp(3, 32, 2);
        };
        auto load = [&](void* to) {
            frames(1, 1);
            g_testWorld = to;
            frames(1, kAfterFrames + 2);
            frames(0, 1);
        };
        auto open = [&](void* c) {
            g_testDepth = 1;
            void* const r = CreateHook(inst, c, 0, g_testWorld, lp);
            g_testDepth = 0;
            return r;
        };
        g_tAppend = true;
        SetMapPageAhead(3, 0, 0);  // any fingerprint (the fakes' are addresses), no verify page
        session();
        g_testGameUp = 0;
        load(world0);
        check(g_tMade == 0 && g.first, "first opening: nothing made while no game is loaded (the title screen)");
        g_testGameUp = 1;
        load(world);
        check(g_tMade == 1 && g.spare[kMap].w.obj && g.spare[kMap].outer.obj == inst && g.spare[kMap].cls.obj == mapCls && g.spare[kMap].lp.obj == lp &&
                  g.spare[kMap].world.obj == world && g.first,
              "first opening: the page made behind the first game's loading screen from the player menu's own data");
        check(open(otherCls) == g_fakeStock && g.spare[kMap].w.obj && g.first, "first opening: another page opened first: the map's stays");
        check(open(mapCls) == g_fakeObj[kMap] && !g.first && g.mapUsed == 1 && TestNum(0x40) == 6, "first opening: the page is handed out, its binds back");
        session();
        load(world);
        g.spare[kMap].input = 1;
        check(open(mapCls) == g_fakeStock && !g.first && !g.spare[kMap].w.obj, "first opening: keyboard <-> pad since: the game's own page, the spare let go");
        session();
        g_testPagePrint = 1;
        load(world);
        const bool modPage = g_tMade == 0 && g.firstNo;
        session();
        ptr(fMap + kPropClass, otherCls);
        load(world);
        const bool modClass = g_tMade == 0 && g.firstNo;
        load(world0);
        check(modPage && modClass && g_tMade == 0 && open(mapCls) == g_fakeStock, "first opening: a UI mod's menu or page class: nothing made, the game's own page");
        ptr(fMap + kPropClass, mapCls);
        session();
        num(inst + 0x48, 2);
        load(world);
        const bool two = g_tMade == 0 && !g.first;
        num(inst + 0x48, 1);
        frames(1, kAfterFrames + 10), frames(0, 1);  // a load broken off: the controller stays in the old world
        check(two && g_tMade == 0 && !g.spare[kMap].w.obj, "first opening: two local players, then a load broken off: nothing made");
        load(world0);
        const bool one = g_tMade == 1 && g.spare[kMap].world.obj == world0;
        load(world);
        check(one && g_tMade == 2 && g.spare[kMap].world.obj == world && g.first, "first opening: a second load before it: the old spare goes, made again");
        g_testAgeUs = kFirstKeepUs + 1000000;
        frames(0, 1);
        check(!g.spare[kMap].w.obj && g.firstOld == 1 && g.first, "first opening: not opened for half an hour: let go");
        g_testAgeUs = 0;
        load(world0);
        check(g_tMade == 3 && g.spare[kMap].w.obj, "first opening: made again behind the next loading screen");
        // load, inventory opened and closed (the close empties the menu's page properties), a door, then the first map
        session();
        load(world);
        const bool inv = open(otherCls) == g_fakeStock;
        ptr(shell + 0x108, nullptr);
        load(world0);
        check(inv && g_tMade == 2 && g.spare[kMap].world.obj == world0 && g.first && open(mapCls) == g_fakeObj[kMap] && !g.first,
              "first opening: load, inventory, its close, a door: the page is made again from what was read before, and handed out");
        // the same, but the owner is gone, or another player menu has been made: nothing is kept, and nothing can be read
        session();
        ptr(shell + 0x108, stats);
        load(world);
        ptr(shell + 0x108, nullptr);
        g.args[kMap].outer.obj = nullptr;  // (under test: no longer alive)
        load(world0);
        const bool gone = g_tMade == 1 && !g.first && !g.spare[kMap].w.obj;
        session();
        ptr(shell + 0x108, stats);
        load(world);
        static uint8_t shell2[0x200];
        ptr(shell2 + kObjClass, sc);
        MenuPrebuildTestShellSeen(shell2);
        load(world0);
        const bool other = g_tMade == 1 && !g.first && !g.spare[kMap].w.obj;
        ptr(shell2 + 0x108, stats);
        load(world);
        check(gone && other && g_tMade == 2 && g.firstShell.obj == shell2, "first opening: owner gone or a new player menu: read again, nothing made until it can be");
        MenuPrebuildTestShellSeen(nullptr);
        for (NameId& n : g_nPageProp) n = NameId{};
        g_nGameInst = g_nLocalPlayers = NameId{};
        g_testGameUp = -1;
        g_testShellPrint = g_testPagePrint = 0;
    }
    g_testShown = false;
    g_testNamed = 0;
    g_testSinceOpenUs = 0;
    g_testUe4ss = -1;
    g_testFreeBind = nullptr;
    g_tAppend = false;
    g_tImg = 1;
    g_testVt = nullptr;
    g_testImage = nullptr;
    g_testComp = nullptr, g_testCompSize = 0;
    g_testWorld = nullptr;
    g_testFreeze = -2;
    g_testOn = false;
    g_testMake = nullptr;
    g_testDepth = -1;
    g_mode.store(0), g_mapMode.store(0);
    g = saved;
    return fails;
}

// ---- self-test (MapPageSlateAhead): the subtree choice, the held calls, their replay at the takes, the releases, with fakes
namespace {
// fake widgets: {vtable, id}; vtable slot 0x100 = SynchronizeProperties, 0x108 = OnWidgetRebuilt (they write to a trace)
char g_slTrace[256];
int g_slTraceN = 0, g_slReleased = 0;
struct FakeW {
    void** vt;
    int id;
    uint8_t pair[32];  // MyWidget / MyGCWidget (s.myOff = 16)
};
FakeW g_slW[8], g_slW2[8], g_slW3[8];  // three pages of the same shape (one per set)
FakeW* SlBase(void* w)
{
    for (FakeW* const p : {g_slW2, g_slW3})
        if (w >= static_cast<void*>(p) && w < static_cast<void*>(p + 8)) return p;
    return g_slW;
}
bool g_slPairCheck = false;
void FakeSync(void* w)
{
    if (g_slTraceN >= 250) return;
    FakeW* const f = static_cast<FakeW*>(w);
    g_slTrace[g_slTraceN++] = 'S', g_slTrace[g_slTraceN++] = static_cast<char>('0' + f->id);
    // S2-1: its own pointers back right before its Sync; a later widget of the stock tail order (4 after 3, 1 after both)
    // still without them
    if (g_slPairCheck && !f->pair[0]) g_slTrace[g_slTraceN++] = '!';
    if (g_slPairCheck && f->id == 3 && (g_slW[4].pair[0] || g_slW[1].pair[0])) g_slTrace[g_slTraceN++] = '#';
}
int g_slAddIn = -1;  // the start script of this widget adds widget 7 to a panel (sl::testParent says which)
void FakeRebuilt(void* w)
{
    if (g_slTraceN < 250) g_slTrace[g_slTraceN++] = 'R', g_slTrace[g_slTraceN++] = static_cast<char>('0' + static_cast<FakeW*>(w)->id);
    if (g_slAddIn >= 0 && static_cast<FakeW*>(w)->id == g_slAddIn) sl::BeforeTake(&SlBase(w)[7]), sl::AfterTake(&SlBase(w)[7]);
}
void* g_slVt[0x200 / 8];
// page 0 -> 1, 2; 1 -> 3, 4; 2 (excluded) -> 5, 6 (excluded); 7 = a widget outside the page
int SlTestChildren(void* w, void** out, int)
{
    const int id = static_cast<FakeW*>(w)->id;
    const int kids[8][2] = {{1, 2}, {3, 4}, {5, 6}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};
    int n = 0;
    for (int k : kids[id])
        if (k >= 0) out[n++] = &SlBase(w)[k];
    return n;
}
bool SlTestDenied(void* w) { const int id = static_cast<FakeW*>(w)->id; return id == 2 || id == 6; }
bool g_slStray = false;
void SlTestTake(void* root)  // stock TakeWidget_Private order: children's (Sync, Rebuilt) first, the root's last
{
    const int id = static_cast<FakeW*>(root)->id;
    FakeW* const page = SlBase(root);
    if (id == 1) {
        for (int c : {3, 4}) page[c].pair[0] = static_cast<uint8_t>(c + 1), sl::SyncThunk(&page[c]), sl::RebuiltThunk(&page[c]);
        if (g_slStray) sl::SyncThunk(&page[7]), sl::RebuiltThunk(&page[7]);
    }
    static_cast<FakeW*>(root)->pair[0] = static_cast<uint8_t>(id + 1);  // RebuildWidget returned: MyWidget set
    sl::SyncThunk(root), sl::RebuiltThunk(root);
}
void SlTestRelease(void*) { ++g_slReleased; }
}  // namespace
int MapPageSlateTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            ++fails;
            Log("[pageahead] map Slate self-test FAILED (set %d): %s", sl::SetNow(), what);
        }
    };
    const sl::St savedS = sl::s;
    g_testOn = true;
    g_treeCut = false;
    g_testImage = &TestImage;
    g_tImg = 5;
    g_slVt[0x100 / 8] = reinterpret_cast<void*>(&FakeSync);
    g_slVt[0x108 / 8] = reinterpret_cast<void*>(&FakeRebuilt);
    sl::s = sl::St{};
    sl::s.vtSync = 0x100, sl::s.vtRebuilt = 0x108, sl::s.found = true;
    sl::s.myOff = static_cast<int>(offsetof(FakeW, pair));
    auto pairs = [&](std::initializer_list<int> ids, bool set) {
        for (int i : ids)
            if ((g_slW[i].pair[0] != 0) != set) return false;
        return true;
    };
    sl::testChildren = &SlTestChildren, sl::testDenied = &SlTestDenied, sl::testTake = &SlTestTake, sl::testRelease = &SlTestRelease;
    auto trace = [&]() { g_slTrace[g_slTraceN] = 0; return std::string_view(g_slTrace, static_cast<size_t>(g_slTraceN)); };
    const sl::Cnt savedC[sl::kSets] = {sl::hs[0].c, sl::hs[1].c, sl::hs[2].c};
    const auto fresh = [&] {
        for (int i = 0; i < 8; ++i) g_slW[i] = FakeW{g_slVt, i, {}}, g_slW2[i] = FakeW{g_slVt, i, {}};
        g_slReleased = 0, g_slTraceN = 0, g_tImg = 5, g_slStray = false, g_slPairCheck = false;
        sl::s.stopped = sl::s.contStopped = false, sl::s.restoreClash = 0, sl::nRel = 0;
        for (int k = 0; k < sl::kSets; ++k) {
            const sl::Use u(k);
            sl::ResetHeld();
            sl::hp->c = sl::Cnt{};
        }
    };
    // every step with each of the three sets: the map page's, a waiting tab page's (TabPageSlateAhead), the container menu's (ContainerSlateAhead;
    // what is its own, a page that stays, is in ContainerAheadTestSteps)
    for (int set = 0; set < sl::kSets; ++set) {
    const sl::Use use(set);
    std::atomic<int>& key = set == sl::kSetCont ? sl::contMode : set == sl::kSetTab ? sl::tabMode : sl::mode;
    const auto off = [&] { return set == sl::kSetCont ? sl::s.contStopped && !sl::s.stopped : sl::s.stopped && !sl::s.contStopped; };  // the container's switch-off is its own
    fresh();
    key.store(1);
    check(sl::Wanted(), "the set's own key switches it on");
    Spare sp;
    sp.w = Weak{&g_slW[0], 0, 0};
    sp.image = 5, sp.treeN = 7;
    // the thunks pass through while no build runs
    g_slTraceN = 0;
    sl::SyncThunk(&g_slW[3]), sl::RebuiltThunk(&g_slW[3]);
    check(trace() == "S3R3", "the tail's thunks make the virtual calls when no build runs");
    // build: subtrees 1 (whole) and 5 (under the excluded 2); nothing called, everything held
    g_slTraceN = 0;
    check(!sl::Build(sp, false) && sl::hp->n == 2 && sl::hp->r[0].w == &g_slW[1] && sl::hp->r[1].w == &g_slW[5] && sl::hp->nRec == 8 &&
              g_slTraceN == 0 && sl::BuiltFor(&g_slW[0]),
          "two subtrees built ahead (the clean one and the clean one under an excluded widget), their calls held");
    check(pairs({1, 3, 4, 5}, false), "S2-1: the built widgets' MyWidget / MyGCWidget set aside (zero) after the build");
    check(sl::Build(sp, false) != nullptr, "no second build while a set is held");
    // the open: each root's held calls at its take, in the recorded (stock) order; the page's own take ends the set
    sl::AfterTake(&g_slW[1]);  // before the hand-out: nothing
    check(g_slTraceN == 0, "nothing replayed before the hand-out");
    sl::Arm(&g_slW[0]);
    g_slPairCheck = true;
    sl::BeforeTake(&g_slW[5]);
    sl::AfterTake(&g_slW[5]);
    sl::AfterTake(&g_slW[3]);  // not a root
    sl::BeforeTake(&g_slW[1]);
    check(pairs({1}, true) && pairs({3, 4}, false), "a root's own pointers back before its take (the take finds its Slate)");
    sl::AfterTake(&g_slW[1]);
    g_slPairCheck = false;
    check(trace() == "S5R5S3R3S4R4S1R1", "held calls made at each root's take, children first, as stock's tail would; each "
                                         "widget's pointers back right before its Sync, later ones still aside");
    check(pairs({1, 3, 4, 5}, true) && sl::s.restoreClash == 0, "all pointers back after the replay");
    sl::AfterTake(&g_slW[0]);
    check(sl::hp->c.adopted == 2 && sl::hp->c.notAdopted == 0 && !sl::hp->page && g_slReleased == 0, "both adopted, the set closed");
    // a root the open never takes: given back at the page's take, its calls never made
    g_slTraceN = 0;
    check(!sl::Build(sp, false), "built again");
    sl::Arm(&g_slW[0]);
    sl::AfterTake(&g_slW[1]);
    sl::AfterTake(&g_slW[0]);
    check(trace() == "S3R3S4R4S1R1" && sl::hp->c.notAdopted == 1 && g_slReleased == 1 && !sl::hp->page,
          "an unadopted subtree is given back at the page's take");
    // a dropped spare: its roots given back over the frame ends, then the page let go
    g_slReleased = 0;
    check(!sl::Build(sp, false), "built a third time");
    check(sl::OnDrop(sp.w) && !sl::hp->page && sl::nRel == 2, "a drop queues both roots");
    sl::ReleaseSome(1);
    check(g_slReleased == 1 && sl::nRel == 1, "one release per budget unit");
    sl::ReleaseSome(24);
    check(g_slReleased == 2 && sl::nRel == 0, "the rest at the next frame end");
    check(!sl::OnDrop(sp.w), "nothing held: the drop un-roots at once");
    check(pairs({1, 3, 4, 5}, true), "a dropped set's pointers back");
    // the same with a time limit: at least one a frame, no more once the time is used up
    check(!sl::Build(sp, false) && sl::OnDrop(sp.w) && sl::nRel == 2, "built and dropped again");
    sl::testRelMs = 3, g_slReleased = 0;
    sl::ReleaseSome(24, 2.0);
    check(g_slReleased == 1 && sl::nRel == 1 && sl::hp->c.relMs == 3, "one release of 3 ms uses a frame's 2 ms up");
    sl::ReleaseSome(24, 2.0);
    check(g_slReleased == 2 && sl::nRel == 0 && sl::hp->c.relWorstMs == 3, "the other one in the next frame");
    sl::testRelMs = 0;
    // a root that went away: nothing is written into its widgets
    for (int i = 0; i < 8; ++i) g_slW[i] = FakeW{g_slVt, i, {}};
    check(!sl::Build(sp, false), "built for a root that goes");
    g_testDead = &g_slW[1], g_slReleased = 0;
    {
        const uint64_t leaked = sl::s.leaked;
        check(sl::OnDrop(sp.w) && pairs({1, 3, 4}, false) && pairs({5}, true), "a dropped set with a root that went: its widgets are not written to, the other root's are");
        sl::ReleaseSome(24);
        check(sl::nRel == 0 && g_slReleased == 1 && sl::s.leaked == leaked + 1, "that root's Slate is left alone, the other one given back");
    }
    g_testDead = nullptr;
    for (int i = 0; i < 8; ++i) g_slW[i] = FakeW{g_slVt, i, {}};
    // S2-2: an armed set whose page take never comes: given back in that frame end, not later
    g_slReleased = 0;
    check(!sl::Build(sp, false), "built a fourth time");
    sl::Arm(&g_slW[0]);
    for (int f = 0; f < 120; ++f) sl::FrameEnd();
    check(sl::hp->armed && g_slReleased == 0, "armed: nothing given back for 120 frames");
    sl::FrameEnd();
    check(!sl::hp->page && g_slReleased == 2 && sl::nRel == 0 && sl::hp->c.armedLost == 1 && pairs({1, 3, 4, 5}, true),
          "after 120 frames without the page's take: both roots given back in that frame end, pointers back");
    // S3-4: a nested widget taken before its root: its pointers back, counted, the lever stops after the open
    check(!sl::Build(sp, false), "built a fifth time");
    sl::Arm(&g_slW[0]);
    sl::BeforeTake(&g_slW[3]);
    check(sl::hp->c.earlyTakes == 1 && pairs({3}, true) && pairs({4}, false) && off(), "an early nested take counted");
    sl::AfterTake(&g_slW[0]);
    sl::s.stopped = sl::s.contStopped = false;
    // a held call outside the subtree: everything given back, the lever stops
    g_slReleased = 0, g_slStray = true;
    check(sl::Build(sp, false) != nullptr && off() && g_slReleased == 1 && !sl::hp->page,
          "a call for a widget outside the subtree: given back and stopped for the session");
    check(sl::Build(sp, false) != nullptr && !sl::Wanted(), "stopped: no more builds");
    g_slStray = false;
    // a changed spare is not built
    sl::s.stopped = sl::s.contStopped = false;
    g_tImg = 6;
    check(sl::Build(sp, false) != nullptr && !sl::hp->page, "a spare whose image changed is not built");
    key.store(0);
    check(!sl::Wanted(), "its key off: not wanted");
    }
    // both sets at once (a map spare keeps its Slate while a tab page is built, handed out and taken)
    {
        fresh();
        sl::mode.store(1), sl::tabMode.store(1);
        Spare a, b;
        a.w = Weak{&g_slW[0], 0, 0}, b.w = Weak{&g_slW2[0], 0, 0};
        a.image = b.image = 5, a.treeN = b.treeN = 7;
        check(!sl::Build(a, false) && sl::SetNow() == sl::kSetMap && sl::hs[0].n == 2, "two sets: the map's built (the set in use is the map's unless one is chosen)");
        {
            const sl::Use u(sl::kSetTab);
            check(!sl::BuiltFor(&g_slW[0]) && !sl::Build(b, false) && sl::hp->n == 2 && sl::hp->r[0].w == &g_slW2[1] && sl::BuiltFor(&g_slW2[0]), "two sets: the tab page's built while the map's is held");
            sl::Arm(&g_slW2[0]);
        }
        check(sl::SetNow() == sl::kSetMap && sl::hs[0].n == 2 && sl::hs[0].nRec == 8 && !sl::hs[0].armed && sl::hs[1].armed, "two sets: the map's set untouched by the other's build");
        g_slTraceN = 0;
        sl::BeforeTake(&g_slW[1]), sl::AfterTake(&g_slW[1]);  // a root of the set that is not handed out: nothing
        check(g_slTraceN == 0 && pairs({1, 3, 4, 5}, false), "two sets: a take in the held (not handed out) set replays nothing");
        sl::BeforeTake(&g_slW2[5]), sl::AfterTake(&g_slW2[5]), sl::BeforeTake(&g_slW2[1]), sl::AfterTake(&g_slW2[1]), sl::AfterTake(&g_slW2[0]);
        check(trace() == "S5R5S3R3S4R4S1R1" && sl::hs[1].c.adopted == 2 && sl::hs[0].c.adopted == 0 && !sl::hs[1].page && sl::hs[0].page == &g_slW[0] && g_slReleased == 0,
              "two sets: the tab page's roots replayed and counted for it, its set closed, the map's still held");
        // the map's own walk is still its own: a nested widget of it taken early is found by it (S3-4)
        sl::Arm(&g_slW[0]);
        sl::BeforeTake(&g_slW[3]);
        check(sl::hs[0].c.earlyTakes == 1 && sl::hs[1].c.earlyTakes == 0 && sl::s.stopped, "two sets: the map's walk survived the other set's walk");
        sl::AfterTake(&g_slW[0]);
        sl::s.stopped = false;
        // both handed out in the same frame: each take replays its own set's calls only
        fresh();
        check(!sl::Build(a, false), "two sets: map built again");
        {
            const sl::Use u(sl::kSetTab);
            check(!sl::Build(b, false), "two sets: tab built again");
            sl::Arm(&g_slW2[0]);
        }
        sl::Arm(&g_slW[0]);
        sl::BeforeTake(&g_slW[5]), sl::AfterTake(&g_slW[5]);
        check(trace() == "S5R5" && sl::hs[0].c.adopted == 1 && sl::hs[1].c.adopted == 0 && g_slW2[5].pair[0] == 0, "two sets, both handed out: the map's root replays the map's calls only");
        sl::AfterTake(&g_slW[0]);
        check(g_slReleased == 1 && sl::hs[0].c.released == 1 && sl::hs[1].c.released == 0 && sl::hs[1].armed && sl::hs[1].n == 2, "two sets: the map's page take closes the map's set only");
        // a dropped tab page: its roots queued and released on its own count
        {
            const sl::Use u(sl::kSetTab);
            sl::hp->armed = false;
            check(sl::OnDrop(b.w) && sl::nRel == 2 && !sl::hp->page, "two sets: the tab page's drop queues its roots");
        }
        sl::FrameEnd();
        check(sl::nRel == 0 && sl::hs[1].c.released == 2 && sl::hs[0].c.released == 1 && sl::SetNow() == sl::kSetMap, "two sets: queued roots are released on their own set's count");
        // 120 frames without the page's take, per set
        fresh();
        check(!sl::Build(a, false), "two sets: map built a third time");
        {
            const sl::Use u(sl::kSetTab);
            check(!sl::Build(b, false), "two sets: tab built a third time");
            sl::Arm(&g_slW2[0]);
        }
        for (int f = 0; f < 121; ++f) sl::FrameEnd();
        check(sl::hs[1].c.armedLost == 1 && !sl::hs[1].page && sl::hs[0].page == &g_slW[0] && sl::hs[0].c.armedLost == 0 && g_slReleased == 2, "two sets: the armed one is given back after 120 frames, the held one stays");
        sl::mode.store(0), sl::tabMode.store(0);
    }
    fresh();
    for (int k = 0; k < sl::kSets; ++k) sl::hs[k].c = savedC[k];
    sl::testChildren = nullptr, sl::testDenied = nullptr, sl::testTake = nullptr, sl::testRelease = nullptr;
    sl::s = savedS;
    g_slPairCheck = false;
    g_tImg = 1;
    g_testImage = nullptr;
    g_testOn = false;
    return fails;
}

// ---- MenuHintAhead self-test with fakes (no game objects): learn at a stock open, spares in calm frames up to the open's
// count, hand-out in order inside the open only with the same arguments, the close's creates stock, drops at a loading
// screen / key off, nothing built in busy frames or behind a loading screen
namespace {
uint8_t g_hnFake[512][0x40];
int g_hnMade = 0;
void* HnMake() { return g_hnMade < 512 ? g_hnFake[g_hnMade++] : nullptr; }
}  // namespace
int MenuHintAheadTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            ++fails;
            Log("[pageahead] hints self-test FAILED: %s", what);
        }
    };
    const State saved = g;
    g = State{};
    g_testOn = true;
    hn::h = hn::HState{};
    hn::testMake = &HnMake;
    g_hnMade = 0;
    static uint8_t outer[8], outer2[8], cls[0x40], world[8], world2[8], lp[8], lp2[8];
    const NameId nm{1234, 0};
    memcpy(cls + kObjClass + 8, &nm, sizeof nm);  // NameOf reads +0x18
    hn::h.name = nm;
    g_testWorld = world;
    hn::mode.store(1, std::memory_order_relaxed);
    auto frame = [](int freeze, int busy) {
        g_testFreeze = freeze, hn::testBusy = busy, g_testDepth = 0;
        MenuPageAheadFrameEnd();
    };
    auto create = [&](int depth, void* o, void* w) {
        g_testDepth = depth;
        void* const r = CreateHook(o, cls, 0, w, lp);
        g_testDepth = 0;
        return r;
    };
    frame(0, 5);
    check(hn::h.n == 0 && g_hnMade == 0, "nothing made before a stock open showed the hints");
    void* first[7];
    for (int i = 0; i < 7; ++i) first[i] = create(1, outer, world);
    check(g_hnMade == 7 && first[0] == g_hnFake[0] && first[6] == g_hnFake[6] && hn::h.args.known, "a stock open: 7 stock creates, arguments learnt");
    frame(0, 5);
    check(hn::h.want == 7 && hn::h.n == 1, "the open's count learnt (7), one spare per frame end");
    frame(0, 20);
    check(hn::h.n == 1, "no spare after a busy frame");
    frame(1, 5);
    check(hn::h.n == 0, "a loading screen lets the spares go");
    frame(1, 5);
    check(hn::h.n == 0, "nothing made behind a loading screen");
    for (int i = 0; i < 12; ++i) frame(0, 5);
    check(hn::h.n == 7 && g_hnMade == 15, "spares up to the open's count, then no more");
    void* const sp0 = hn::h.sp[0].w.obj;
    void* const sp6 = hn::h.sp[6].w.obj;
    void* r = create(0, outer, world);
    check(r == g_hnFake[15] && hn::h.n == 7, "a create outside the open (the close) is stock, spares kept");
    g_testDepth = 1;
    r = CreateHook(outer, cls, 0, world, lp2);  // (another outer: the S3-1 steps below)
    g_testDepth = 0;
    check(r == g_hnFake[16] && hn::h.n == 7 && hn::h.refusals == 1, "an open's create with another local player is stock (refused)");
    r = create(1, outer, world2);
    check(r == g_hnFake[17] && hn::h.n == 7, "an open's create with another world is stock");
    void* got[8];
    for (int i = 0; i < 8; ++i) got[i] = create(1, outer, world);
    check(got[0] == sp0 && got[6] == sp6 && got[7] == g_hnFake[18] && hn::h.n == 0 && hn::h.used == 7,
          "the open gets the 7 spares in order, the 8th is stock");
    frame(0, 5);
    check(hn::h.want == 8 && hn::h.n == 1, "the next count (8 creates in that open) learnt");
    hn::mode.store(0, std::memory_order_relaxed);
    frame(0, 5);
    check(hn::h.n == 0, "key off: spares let go");
    {
        bool handled = true;
        hn::Create(outer, cls, 0, world, lp, &handled);
        check(!handled, "key off: the hint part of the detour steps aside");
    }
    // ---- review mapshellrev S3-1 .. S3-5: the guards and drops one by one
    auto fresh = [&]() {  // key on, 7 stock creates in an open, then 7 spares made
        hn::h = hn::HState{};
        hn::h.name = nm;
        hn::testPrint = 1, hn::testEpoch = 0, hn::testInput = 0, hn::testSlate = nullptr, hn::testLayout = true;
        g_testWorld = world, g_testNamed = 0;
        hn::mode.store(1, std::memory_order_relaxed);
        for (int i = 0; i < 7; ++i) create(1, outer, world);
        for (int i = 0; i < 10; ++i) frame(0, 5);
        return hn::h.n == 7 && hn::h.args.known;
    };
    check(fresh(), "S3: set-up (7 spares)");
    int made = g_hnMade;
    hn::testPrint = 0;
    r = create(1, outer, world);
    check(r == g_hnFake[made] && hn::h.n == 7 && hn::h.refusals == 1, "S3-3: a class off the allow-list is not handed out (stock)");
    frame(0, 5);
    check(hn::h.n == 7 && g_hnMade == made + 1, "S3-3: nothing made for a class off the allow-list");
    check(fresh(), "S3: set-up 2");
    hn::testEpoch = 1;
    frame(0, 5);
    check(hn::h.n == 1 && hn::h.drops == 7 && hn::h.sp[0].epoch == 1, "a settings open lets the spares go (one remade)");
    check(fresh(), "S3: set-up 3");
    hn::testInput = 1;
    frame(0, 5);
    check(hn::h.n == 1 && hn::h.drops == 7 && hn::h.sp[0].input == 1, "an input-type change lets the spares go (one remade)");
    check(fresh(), "S3: set-up 4");
    hn::testInput = 1;
    r = create(1, outer, world);
    check(hn::h.n == 7 && hn::h.refusals == 1 && hn::h.used == 0, "an input-type change in the open's frame: stock");
    check(fresh(), "S3: set-up 5");
    g_testWorld = world2;
    frame(0, 5);
    check(hn::h.n == 1 && hn::h.drops == 7 && hn::h.sp[0].world.obj == world2, "a world change lets the spares go, the next made in the new world");
    r = create(1, outer, world2);
    check(hn::h.n == 0 && hn::h.used == 1, "the new world's spare is handed out in the new world");
    check(fresh(), "S3: set-up 6");
    while (hn::h.n) hn::Drop(hn::h.n - 1, "test");
    made = g_hnMade;
    g_testNamed = 1;
    frame(0, 5);
    check(hn::h.n == 0 && g_hnMade == made, "S3-2: nothing made while a menu / the main menu holds a freeze");
    g_testNamed = 0, hn::testLayout = false;
    frame(0, 5);
    check(hn::h.n == 0 && g_hnMade == made, "S3-2: nothing made while the footer's layout has no Slate (title / old UI)");
    hn::testLayout = true;
    frame(0, 5);
    check(hn::h.n == 1, "S3-2: made again once in the world with the layout on screen");
    check(fresh(), "S3: set-up 7");
    made = g_hnMade;
    r = create(1, outer2, world);
    check(r == g_hnFake[made] && hn::h.n == 0 && hn::h.args.outer.obj == outer2 && hn::h.drops == 7,
          "S3-1: a new footer at a stock open lets the old spares go");
    for (int i = 0; i < 6; ++i) create(1, outer2, world);
    frame(0, 5);
    check(hn::h.n == 1 && hn::h.sp[0].outer.obj == outer2, "S3-1: the next spare is made for the new footer");
    r = create(1, outer2, world);
    check(r != g_hnFake[made] && hn::h.used == 1, "S3-1: and handed out at its open");
    check(fresh(), "S3: set-up 8");
    hn::testSlate = hn::h.sp[3].w.obj;
    frame(0, 5);
    check(hn::h.stopped && hn::h.n == 0, "a spare with Slate outside the hand-out stops the key");
    {
        bool handled = true;
        hn::Create(outer, cls, 0, world, lp, &handled);
        check(!handled, "stopped: the hint part of the detour steps aside");
    }
    // mapdiff: the calm rule counts the game thread's work; the guard the whole frame plus the build
    check(fresh(), "S3: set-up 10");
    while (hn::h.n > 1) hn::Drop(hn::h.n - 1, "test");
    hn::testBuildMs = 0.5;
    hn::h.est = IdleEstimate{};
    const int n0 = hn::h.n;
    hn::testWall = 18;
    frame(0, 8);
    check(hn::h.n == n0 + 1, "calm by the game thread's work in an 18 ms frame (waits for other threads): a spare is made");
    frame(0, 15);
    check(hn::h.n == n0 + 1, "15 ms of game-thread work: none");
    hn::testWall = 28;
    frame(0, 8);
    check(hn::h.n == n0 + 1, "a 27.5+ ms frame plus the build would reach 28 ms: none");
    hn::testWall = 18, hn::testBuildMs = 12;
    frame(0, 8);  // an outlier build: 18 + 12 over the line
    check(hn::h.n == n0 + 2 && hn::h.est.overs == 1, "a build that over-ran is noted");
    hn::testBuildMs = 0.5;
    frame(0, 8);
    check(hn::h.n == n0 + 2 && hn::h.estBlocked, "a repeat of it would reach 28 ms: none in an 18 ms frame");
    hn::testWall = 10;
    for (int i = 0; i < 4; ++i) hn::h.n = n0, frame(0, 8);
    hn::testWall = 18;
    hn::h.n = n0;
    frame(0, 8);
    check(hn::h.n == n0 + 1 && hn::h.est.Max() < 1, "shorter frames build again and the outlier ages out");
    hn::testWall = -1, hn::testBuildMs = -1;
    check(fresh(), "S3: set-up 9");
    hn::mode.store(4, std::memory_order_relaxed);
    frame(0, 5);
    check(hn::h.n == 0, "mode 4 (timing arm): spares let go");
    made = g_hnMade;
    for (int i = 0; i < 7; ++i) create(1, outer, world);
    frame(0, 5);
    check(hn::h.n == 0 && g_hnMade == made + 7 && hn::h.used == 0, "mode 4: stock creates only, nothing made");
    SetMenuHintAhead(3);
    check(hn::mode.load(std::memory_order_relaxed) == 1, "public: modes 2-4 read as 1");
    SetMenuPrebuildMap(1);
    check(!MenuPrebuildMapAllowed(), "public: MenuPrebuildMap is ignored (G2 as before)");
    SetMenuPrebuildMap(0);
    hn::testPrint = 1, hn::testEpoch = 0, hn::testInput = 0, hn::testSlate = nullptr, hn::testLayout = true;
    g_testNamed = 0;
    hn::mode.store(0, std::memory_order_relaxed);
    hn::h = hn::HState{};
    hn::testMake = nullptr;
    hn::testBusy = -1;
    g = saved;
    g_testFreeze = -2;
    g_testDepth = -1;
    g_testWorld = nullptr;
    g_testOn = false;
    return fails;
}

// ---- self-test (CharPageAhead): records, learning, the schedule, hand-out and letting go of page and rows with fakes
namespace {
alignas(8) uint8_t g_chObj[2][0x40];       // the made pages, in turn
alignas(8) uint8_t g_chP3[2][0x40];        // their third parts
alignas(8) uint8_t g_chRows[256][8];
int g_chMade = 0, g_chRow = 0, g_chRowBinds = 0;
uint64_t g_chRowSig = 5;
bool g_chRowNone = false;
void* ChMake(int k)
{
    if (k != kStats) return TestMakeMap(k);
    ch::testP3 = g_chP3[g_chMade % 2];
    if (g_tAppend) TestAppend(3);
    return g_chObj[g_chMade++ % 2];
}
void* ChRow(void*)
{
    if (g_chRowBinds) TestAppend(g_chRowBinds);
    ++g_chRow;
    return g_chRowNone ? nullptr : g_chRows[(g_chRow - 1) % 256];
}
uint8_t* g_chTree[2][4];  // two fake trees of three objects
int ChTree(void* root, void** out, int max)
{
    const int t = root == g_chTree[1][0];
    int n = 0;
    for (; n < 3 && n < max; ++n) out[n] = g_chTree[t][n];
    return n;
}
}  // namespace
int CharPageLiveSwitchTest(int mode)
{
    const bool was = g.installed;
    g.installed = true;
    SetCharPageAhead(mode);
    const int now = ch::Mode();
    g_charMode.store(0);
    g.installed = was;
    return now;
}
int CharPageAheadTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            ++fails;
            Log("[charpage] self-test FAILED: %s", what);
        }
    };
    const State saved = g;
    const ch::St savedSt = ch::st;
    g = State{};
    g_testOn = true;
    {   // two held pages, two records (the map's stayed valid only as long as no second image was taken)
        alignas(8) static uint64_t obj[6][8];
        static const int32_t size = 0x40;
        static uint8_t big[0x80];
        memcpy(big + kStructSize, &size, 4);
        for (int i = 0; i < 6; ++i) {
            for (int q = 0; q < 8; ++q) obj[i][q] = static_cast<uint64_t>(100 * i + q);
            void* const c = big;
            memcpy(reinterpret_cast<uint8_t*>(obj[i]) + kObjClass, &c, 8);
            g_chTree[i / 3][i % 3] = reinterpret_cast<uint8_t*>(obj[i]);
        }
        g_testTree = &ChTree;
        int nm = 0, nc = 0;
        const uint64_t m = ImageOf(obj[0], &nm), c = ImageOf(obj[3], &nc, g_charImg);
        check(m && c && nm == 3 && nc == 3 && ImageSame(obj[0], m, nm) && ImageSame(obj[3], c, nc, g_charImg), "records: the map's spare and the Character page's both valid at the same time");
        obj[4][6] ^= 1;
        check(ImageSame(obj[0], m, nm) && !ImageSame(obj[3], c, nc, g_charImg), "records: a write to one refuses that one only");
        obj[4][6] ^= 1, obj[2][6] ^= 1;
        check(!ImageSame(obj[0], m, nm) && ImageSame(obj[3], c, nc, g_charImg), "records: and the other way round");
        g_testTree = nullptr;
        g_mapImg.n = g_charImg.n = 0, g_mapImg.page = g_charImg.page = nullptr;
    }
    static uint8_t outer[8], world0[8], world[8], lp[8], strange[0x40];
    alignas(8) static uint8_t cls[0x40], rowCls[0x40], otherRow[0x40];
    const NameId name{77, 0};
    memcpy(cls + kObjName, &name, 8);
    g_testMake = &ChMake;
    g_testImage = &TestImage;
    g_testVt = &TestVt;
    g_testComp = g_tComp, g_testCompSize = 0x100;
    g_testFreeBind = [](void*) {};
    ch::testRow = &ChRow;
    ch::testSig = [](void*) { return g_chRowSig; };
    ch::Print list{0, reinterpret_cast<uint64_t>(cls), 0x5EED, reinterpret_cast<uint64_t>(rowCls)};
    static const ch::Print* listAt;
    listAt = &list;
    auto frames = [](int freeze, int n) {
        g_testFreeze = freeze;
        for (int i = 0; i < n; ++i) MenuPageAheadFrameEnd();
    };
    auto session = [&](int mode) {  // this key alone: all others 0
        g = State{};
        ch::st = ch::St{};
        g.orig = &TestOrig;
        g.cls[kStats] = name;
        SetMenuPageAhead(0, 32, 0, 0, 0);
        SetMapPageAhead(0, 1, 0);
        SetMenuHintAhead(0);
        SetCharPageAhead(mode);
        g_testWorld = world0;
        g_testDepth = 0, g_testFade = 0, g_testGameUp = 1, g_testUe4ss = 0, g_testNamed = 0, g_testMenuPage = -2, g_testNowUs = -1;
        g_testSinceOpenUs = 400000, g_testBuildMs = 9, g_testAgeUs = 0;
        g_tImg = 1, g_tAppend = true, g_tStock = 0, g_tMade = 0;
        g_chMade = g_chRow = g_chRowBinds = 0, g_chRowSig = 5;
        ch::testStats = nullptr, ch::testShell = false, ch::testPopup = false, ch::testEpoch = 0, ch::testInput = 0, ch::testSlate = nullptr;
        ch::testRowMs = 0.4, ch::testP3 = nullptr, ch::testPrint = listAt, ch::testIcons = 0;
        hn::testBusy = -1;
        TestComp(3, 60, 2);
    };
    auto calm = [](double busy) {
        for (int i = 0; i < 10; ++i) g.intMs[i] = 16.7, g.busyMs[i] = busy;
        g.busyN = 10;
    };
    auto create = [&](int depth) {
        g_testDepth = depth;
        void* const r = CreateHook(outer, cls, 0, g_testWorld, lp);
        g_testDepth = 0;
        return r;
    };
    auto learn = [&] {  // one opening by the game with its fill of 23 rows, then closed
        const bool stock = create(1) == g_fakeStock;
        ch::testP3 = strange;
        int asked = 0;
        for (int i = 0; i < 23; ++i) asked += CharPageRow(rowCls, strange) == nullptr;
        frames(0, 1);
        return stock && asked == 23;
    };
    auto load = [&](void* to) {
        frames(1, 1);
        g_testWorld = to;
        frames(1, kAfterFrames + 1);
    };
    // the list of the game's own classes
    session(1);
    ch::testPrint = nullptr;
    check(learn() && ch::st.args.known, "an opening by the game teaches the arguments");
    load(world);
    check(g_chMade == 0, "value 1: nothing is made for classes that are not on the list");
    session(1);
    list.page = 1;
    learn(), load(world);
    check(g_chMade == 0 && ch::st.args.known, "value 1: nor when the session's own page showed other parts than the list's");
    list.page = 0x5EED;
    // behind a loading screen: page, then rows by time; the key alone
    session(1);
    check(CreateHook(outer, cls, 0, world0, lp) == g_fakeStock && !ch::st.args.known, "a create outside the player menu teaches nothing");
    learn();
    frames(1, 1);
    g_testWorld = world;
    frames(1, kAfterFrames - 1);
    check(g_chMade == 0, "nothing before the loading screen's 31st frame");
    frames(1, 1);
    check(g_chMade == 1 && ch::st.sp.w.obj == g_chObj[0] && ch::st.sp.bind.n == 3 && TestNum(0x40) == 3 && ch::st.held.n == 0 && !g.spare[kStats].w.obj,
          "the page in one frame, its key events held");
    frames(1, 1);
    const int first = ch::st.held.n;
    check(first > 5 && first < 23, "then rows, 8 ms of them in a frame");
    g_testFade = 1;
    frames(1, 1);
    check(ch::st.held.n > first && ch::st.held.n <= first + 4, "2 ms of them once the screen fades");
    g_testFade = 0;
    frames(1, 3);
    check(ch::st.held.n == 23 && g_chRow == 23 && g_chMade == 1, "as many as one fill asked for, no more");
    frames(0, 20);
    check(ch::st.held.n == 23 && ch::st.sp.w.obj, "held in the world");
    check(CharPageRow(rowCls, g_chP3[0]) == nullptr && CreateHook(outer, cls, 5, world, lp) == g_fakeStock && ch::st.sp.w.obj, "a waiting page's rows are not handed out, nor the page to a named create");
    // hand-out at the opening
    check(create(1) == g_chObj[0] && TestNum(0x40) == 6 && !ch::st.sp.w.obj && ch::st.open.n == 23 && ch::st.used == 1, "the opening gets the page, its key events are back");
    ch::testShell = true, ch::testStats = g_chObj[0], g_testMenuPage = 0;
    ch::testP3 = strange;
    check(CharPageRow(rowCls, strange) == nullptr && CharPageRow(otherRow, g_chP3[0]) == nullptr && ch::st.open.n == 23, "no row for another page's list or of another class");
    ch::testP3 = g_chP3[0];
    int ready = 0;
    for (int i = 0; i < 30; ++i) ready += CharPageRow(rowCls, g_chP3[0]) != nullptr;
    check(ready == 23 && ch::st.open.n == 0 && ch::st.rowsUsed == 23, "23 ready rows, then the game's own");
    // the open menu: the next page by the map page's rule, rows after it, rows for the page in use first
    g_testNamed = 1;
    calm(8);
    frames(0, 1);
    check(g_chMade == 2 && ch::st.sp.w.obj == g_chObj[1] && ch::st.sp.idle, "a quiet menu frame: the next page");
    frames(0, 2);
    const int open1 = ch::st.open.n;
    check(open1 > 0 && open1 <= 2 * 7 && ch::st.held.n == 0 && ch::st.open.p3.obj == g_chP3[0], "then rows for the page in use, 3 ms a frame");
    frames(0, 30);
    check(ch::st.open.n == 30 && ch::st.held.n == 30, "up to one fill for each of the two pages (30 were asked for in one frame)");
    ch::testStats = nullptr;
    frames(0, 1);
    check(ch::st.open.n == 0 && !ch::st.open.page && ch::st.sp.w.obj, "the menu gave its page up: that page's unused rows are let go, the waiting page stays");
    // rows in the world: one per calm frame, never a page
    g_testNamed = 0, g_testMenuPage = -2, ch::testShell = false;
    const int held = ch::st.held.n = 5;
    hn::testBusy = 9;
    frames(0, 3);
    check(ch::st.held.n == held + 3, "a calm frame of the world: one row");
    hn::testBusy = 15;
    frames(0, 3);
    check(ch::st.held.n == held + 3, "a busy one: none");
    hn::testBusy = 9, g_testUe4ss = 1;
    frames(0, 2);
    check(ch::st.held.n == held + 3, "UE4SS loaded (MapPageAheadIdle 1): none");
    g_testUe4ss = 0;
    // letting go
    ch::testEpoch = 1;
    frames(0, 1);
    check(!ch::st.sp.w.obj && ch::st.held.n == 0 && ch::st.dropsSetting == 1 && g_chMade == 2, "a changed setting: page and rows let go, no page made in the world");
    frames(0, 5);
    check(g_chMade == 2 && ch::st.held.n == 0, "no page in the world, and no rows without one");
    // Esc lands on System: allowed there, not beside a question or while a key is set; the tab click takes it
    session(1);
    learn();
    ch::testShell = true, g_testMenuPage = kPageSystem, g_testNamed = 1, ch::testPopup = true;
    calm(8);
    frames(0, 3);
    check(g_chMade == 0, "System with a question open or a key being set: nothing");
    ch::testPopup = false;
    calm(16);
    frames(0, 3);
    check(g_chMade == 0 && ch::st.noRoom == 1 && !ch::st.tried, "no room: refused and counted once, not a used try");
    calm(8);
    frames(0, 1);
    check(g_chMade == 1 && ch::st.sp.w.obj, "room a moment later on the same page: made on System");
    frames(0, 12);
    check(ch::st.held.n == 23 && ch::st.sp.w.obj, "its rows after it; the page being System lets nothing go");
    check(create(0) == g_fakeStock && ch::st.sp.w.obj && ch::st.stock == 1, "System still the menu's page: another create, the set is not touched");
    g_testMenuPage = 0;
    ch::testStats = strange;
    check(create(0) == g_fakeStock && ch::st.sp.w.obj, "a Character page there already: not touched");
    ch::testStats = nullptr;
    check(create(0) == g_chObj[0] && ch::st.open.n == 23, "a tab click: the ready page and its rows");
    // learnt at a tab click too
    session(1);
    ch::testShell = true, g_testMenuPage = 0;
    check(create(0) == g_fakeStock && ch::st.args.known && ch::st.args.world.obj == world0, "a click on the tab teaches the arguments as an opening does");
    // refusals: each makes the game's own page and lets the set go
    for (int i = 0; i < 6; ++i) {
        session(1);
        learn(), load(world), frames(0, 1);
        const bool had = ch::st.sp.w.obj != nullptr;
        if (i == 0) g_tImg = 2;
        if (i == 1) ch::testInput = 1;
        if (i == 2) ch::testEpoch = 4;
        if (i == 3) ch::testSlate = g_chObj[0];
        if (i == 4) g_testWorld = world0;
        if (i == 5) ch::st.sp.inputComp = Weak{lp, 0, 0};
        check(had && create(1) == g_fakeStock && !ch::st.sp.w.obj && ch::st.held.n == 0 && ch::st.dropsStock == 1 && g.bindsFreed == 3,
              "changed page / pad / setting / Slate / world / input component: the game's own page, the set let go");
    }
    // a changed row is the game's, the next one is fine
    session(1);
    learn(), load(world), frames(1, 4);
    create(1);
    ch::st.open.sig[ch::st.open.n - 1] = 9;
    check(CharPageRow(rowCls, g_chP3[0]) && ch::st.rowBad == 1 && ch::st.open.n == 21, "a row that changed while it waited is passed over");
    // a row that binds keys: no rows this session, the page still
    session(1);
    learn();
    g_chRowBinds = 1;
    load(world), frames(1, 3);
    check(ch::st.rowsOff && ch::st.held.n == 0 && ch::st.sp.w.obj && TestNum(0x40) == 3, "a row that takes key events: no rows, the events taken off");
    check(create(1) == g_chObj[0], "the page is still used");
    // the game's menu and row, but another page (a UI mod's page 3): no rows for it, and none handed out
    session(1);
    learn();
    ch::testShell = true, ch::testStats = strange, g_testMenuPage = 0, g_testNamed = 1;
    list.page = 1;
    calm(8);
    frames(0, 3);
    const bool noneMade = g_chMade == 0 && g_chRow == 0 && ch::st.open.n == 0 && ch::st.rowPrint;
    list.page = 0x5EED;
    ch::st.sp = Spare{}, ch::st.tried = true;
    frames(0, 2);
    const int modRows = ch::st.open.n;
    list.page = 1;
    check(noneMade && modRows > 0 && CharPageRow(rowCls, strange) == nullptr && ch::st.open.n == modRows,
          "the game's menu and row class with another page: no rows made, none handed out");
    list.page = 0x5EED;
    check(CharPageRow(rowCls, strange) != nullptr, "with the game's page again: handed out");
    // a row that cannot be made: tried once
    session(1);
    learn();
    g_chRowNone = true;
    load(world), frames(1, 5);
    hn::testBusy = 9;
    frames(0, 5);
    check(g_chRow == 1 && ch::st.rowsOff && ch::st.sp.w.obj, "a row that cannot be made is tried once in the session, not in every frame");
    g_chRowNone = false;
    // a setting changed on the page shown: made again a second after the last change
    session(1);
    learn();
    ch::testShell = true, g_testMenuPage = kPageSystem, g_testNamed = 1;
    calm(8);
    frames(0, 1);
    check(g_chMade == 1 && ch::st.tried, "made on System");
    ch::testEpoch = 1;
    frames(0, 5);
    check(g_chMade == 1 && !ch::st.sp.w.obj && ch::st.dropsSetting == 1, "a setting changed there: let go, not made again at once");
    const uint64_t change1 = ch::st.changeUs;
    ch::testEpoch = 2;
    frames(0, 1);
    check(change1 && ch::st.changeUs >= change1 && ch::st.changeEpoch == 2, "a further change starts the wait again");
    g_testSinceOpenUs = 1100000;
    frames(0, 1);
    check(g_chMade == 2 && ch::st.sp.w.obj && !ch::st.changeUs, "a second after the last change: made again on the same page");
    ch::testInput = 1, g_testSinceOpenUs = 400000;
    frames(0, 16);
    const bool gone = !ch::st.sp.w.obj && ch::st.dropsInput == 1 && g_chMade == 2;
    g_testSinceOpenUs = 1100000;
    frames(0, 1);
    check(gone && g_chMade == 3 && ch::st.sp.w.obj, "the same after a switch between keyboard and pad");
    // memory: the map's icons and page count against the same limit
    session(1);
    learn();
    ch::testIcons = 700;  // 28 MB
    load(world), frames(1, 3);
    check(g_chMade == 0 && ch::st.noMemory > 0, "over MenuPageAheadMB with the page: not made");
    check(ch::LedgerMb(1, 375, 8, 1, 23) < 32.5 && ch::LedgerMb(1, 512, 8, 1, 46) > 32, "memory: the sizes per unit");
    session(1);
    learn();
    ch::testIcons = 602;  // 24.08 MB, then more once their number is known: rows give way first, then the page
    load(world), frames(1, 3);
    const bool full = g_chMade == 1 && ch::st.held.n == 14;
    ch::testIcons = 625;
    frames(1, 1);
    const bool fewer = ch::st.held.n == 10 && ch::st.sp.w.obj;
    frames(1, 3);
    const bool steady = ch::st.held.n == 10 && g_chRow == 14;
    ch::testIcons = 700;
    frames(1, 3);
    check(full && fewer && steady && !ch::st.sp.w.obj && ch::st.held.n == 0 && g_chMade == 1, "map icons that come later take their room from this set, and it stays so");
    check(ch::LedgerMb(1, 512, 8, 0, 0) + ch::kPageMb > 32 && ch::LedgerMb(1, 375, 8, 1, 46) > 32, "memory: beside 512 icons no page, beside 375 not two fills");
    session(1);
    const double noMap = ch::LedgerNow();
    SetMapPageAhead(1, 1, 0);
    check(ch::LedgerNow() == noMap + ch::kMapMb, "memory: the map's page counts while its key will make it again");
    SetMapPageAhead(0, 1, 0);
    // one piece per frame over both keys, after the frame's picture
    session(1);
    learn();
    SetMapPageAhead(3, 1, 0);
    g.args[kMap].outer.obj = outer, g.args[kMap].cls.obj = strange, g.args[kMap].world.obj = world0, g.args[kMap].lp.obj = lp, g.args[kMap].known = true;
    g.lastPrint = 0x5EED;
    ch::testShell = true, g_testMenuPage = 1, g_testNamed = 1;
    calm(8);
    MenuPageAheadFrameEdge();
    frames(0, 1);
    check(g.edgeDue && g_chMade == 0 && g_tMade == 0, "edges come: nothing at the frame end");
    g_testNowUs = 8000;
    MenuPageAheadFrameEdge();
    check(g_tMade == 1 && g_chMade == 0, "one piece per frame: the map's page first");
    frames(0, 1);
    check(MenuPageAheadFrameEdge() > 0 && g_tMade == 1 && g_chMade == 1, "the next frame: the Character page, reported as work before the wait");
    check(g.spare[kMap].w.obj && ch::st.sp.w.obj, "both held");
    g_testMenuPage = kPageSystem;
    frames(0, 1);
    check(!g.spare[kMap].w.obj && ch::st.sp.w.obj, "System shown: the map's rule lets its page go as before, this set stays");
    SetMapPageAhead(0, 1, 0);
    g_testNowUs = -1;
    // read from the player menu before any opening, and let go after half an hour; switched off
    session(1);
    learn();
    load(world);
    ch::st.fromShell = true;
    g_testAgeUs = kFirstKeepUs + 1000000;
    frames(0, 1);
    check(!ch::st.sp.w.obj && ch::st.dropsOld == 1, "made before any opening and not used for half an hour: let go");
    g_testAgeUs = 0;
    load(world0), frames(1, 3);
    check(ch::st.sp.w.obj && ch::st.held.n > 0, "made again behind the next loading screen");
    SetCharPageAhead(0);
    frames(0, 1);
    check(!ch::Holds() && create(1) == g_fakeStock && CharPageRow(rowCls, g_chP3[0]) == nullptr, "switched off: everything let go, the game's own way");
    SetCharPageAhead(4);
    check(ch::Mode() == 1, "public: 2 to 4 read as 1");
    SetCharPageAhead(0);
    ch::testRow = nullptr, ch::testSig = nullptr, ch::testPrint = nullptr, ch::testP3 = ch::testStats = ch::testSlate = nullptr, ch::testShell = false, ch::testRowMs = -1;
    ch::testEpoch = 0, ch::testInput = 0, ch::testIcons = 0;
    hn::testBusy = -1;
    g_testNamed = 0, g_testMenuPage = -1, g_testSinceOpenUs = 0, g_testBuildMs = -1, g_testUe4ss = -1, g_testGameUp = -1, g_testAgeUs = 0;
    g_testFreeBind = nullptr, g_tAppend = false, g_tImg = 1, g_testVt = nullptr, g_testImage = nullptr, g_testComp = nullptr, g_testCompSize = 0;
    g_testWorld = nullptr, g_testFreeze = -2, g_testFade = 0, g_testMake = nullptr, g_testDepth = -1, g_testOn = false;
    g_mode.store(0), g_mapMode.store(0);
    g = saved;
    ch::st = savedSt;
    return fails;
}

// ---- self-test (TabPageAhead): the announcement, the make, the old-style key events, hand-out and letting go with fakes
namespace {
constexpr int kTpKeys = 0xB8;
alignas(8) uint8_t g_tpKey[2][0x60];  // what a page's create adds: two entries of the same part
int32_t g_tpWeak[2] = {0x5000, 7};             // the part (its address as the fakes read it, serial)
uint8_t g_tpOwn[8];                            // the player's own entries: never touched
int g_tpRemoved = 0, g_tpBound = 0, g_tpFreed = 0;
bool g_tpBothKinds = false, g_tpKeysClean = true, g_tpNoKeys = false;
int g_tpKind = 3;
void TpHeader(const void* data, int32_t num, int32_t max)
{
    memcpy(g_tComp + kTpKeys, &data, 8), memcpy(g_tComp + kTpKeys + 8, &num, 4), memcpy(g_tComp + kTpKeys + 12, &max, 4);
}
bool TpOwnThere(int num)
{
    void* d = nullptr;
    int32_t n = 0, m = 0;
    memcpy(&d, g_tComp + kTpKeys, 8), memcpy(&n, g_tComp + kTpKeys + 8, 4), memcpy(&m, g_tComp + kTpKeys + 12, 4);
    return d == g_tpOwn && n == num && m == 20;
}
void* TpMake(int k)
{
    ++g_tMade;
    if (g_tAppend) TestAppend(3);
    if (k == kInv && !g_tpNoKeys) {
        for (int i = 0; i < 16; ++i) g_tpKeysClean = g_tpKeysClean && g_tComp[kTpKeys + i] == 0;
        for (auto& e : g_tpKey) {
            const void* const d = g_tpWeak;
            memset(e, 0, sizeof e), memcpy(e + 0x48, &d, 8), e[0x58] = static_cast<uint8_t>(g_tpKind);
        }
        TpHeader(g_tpKey, 2, 4);
    }
    return g_fakeObj[k];
}
void TpRemoveAt(void* a, int index, int count, bool)
{
    const void* d = nullptr;
    int32_t n = 0;
    memcpy(&d, a, 8), memcpy(&n, static_cast<uint8_t*>(a) + 8, 4);
    if (d == g_tpKey && index == 0 && count == n) g_tpRemoved += count;
    memset(a, 0, 16);
}
void TpBind(const void* cls, void* comp, void* o)
{
    g_tpBound += cls == o && comp == g_tComp && o == reinterpret_cast<void*>(static_cast<intptr_t>(g_tpWeak[0]));
    if (g_tpBothKinds) TestAppend(2);
}
}  // namespace
int TabPageLiveSwitchTest(int mode, bool installed)
{
    const bool was = g.installed;
    g.installed = installed;
    SetTabPageAhead(mode);
    const int now = tp::Mode();
    g_tabMode.store(0);
    g.installed = was;
    return now;
}
int TabPageAheadTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            ++fails;
            Log("[tabpage] self-test FAILED: %s", what);
        }
    };
    const State saved = g;
    const tp::St savedSt = tp::st;
    const ch::St savedCh = ch::st;
    const TabPageSites savedSites = tp::g_sites;
    g = State{};
    g_testOn = true;
    static uint8_t outer[8], world[8], world2[8], lp[8];
    alignas(8) static uint8_t cls[2][0x40];
    const NameId names[2] = {{77, 0}, {78, 0}};
    memcpy(cls[kInv] + kObjName, &names[kInv], 8), memcpy(cls[kMagic] + kObjName, &names[kMagic], 8);
    tp::testCls[0] = cls[0], tp::testCls[1] = cls[1];
    g_testMake = &TpMake;
    g_testImage = &TestImage;
    g_testVt = &TestVt;
    g_testComp = g_tComp, g_testCompSize = 0x100;
    g_testFreeBind = [](void*) { ++g_tpFreed; };
    tp::Print list[2];
    for (int k = 0; k < 2; ++k) list[k] = {0, reinterpret_cast<uint64_t>(cls[k]), 0x5EED};
    auto look = [&](int cur, int next, bool wait, bool key) {  // what the menu shows; key: a press (the time noted), else a click
        tp::testView.ok = true, tp::testView.cur = cur, tp::testView.next = next, tp::testView.wait = wait;
        if (key) tp::testView.input += 1;
        g_testMenuPage = cur;
        const int k = tp::KindOfPage(next);
        tp::testPrint = k >= 0 ? &list[k] : nullptr;
    };
    auto session = [&](int mode, int page) {  // the open menu on this page, frames with an edge, this key alone
        g = State{};
        tp::st = tp::St{};
        ch::st = ch::St{};
        g.orig = &TestOrig;
        g.cls[kInv] = names[0], g.cls[kMagic] = names[1];
        tp::g_sites = TabPageSites{kTpKeys, &TpRemoveAt, &TpBind};
        tp::st.outer = Weak{outer, 0, 0}, tp::st.lp = Weak{lp, 0, 0};  // seen at the menu's first page
        SetMenuPageAhead(0, 32, 0, 0, 0);
        SetMapPageAhead(0, 1, 0);
        SetMenuHintAhead(0);
        SetCharPageAhead(0);
        SetTabPageAhead(mode);
        g_testWorld = world, g_testDepth = 0, g_testFade = 0, g_testGameUp = 1, g_testUe4ss = 0, g_testNamed = 1, g_testFreeze = 0, g_testNowUs = 5000;
        g_testPrebuildHeld = false;
        g_testSinceOpenUs = 400000, g_testBuildMs = 9, g_testAgeUs = 0;
        g_tImg = 1, g_tAppend = true, g_tStock = g_tMade = 0;
        g_tpRemoved = g_tpBound = g_tpFreed = 0, g_tpBothKinds = false, g_tpKeysClean = true, g_tpKind = 3, g_tpWeak[0] = 0x5000, g_tpNoKeys = false;
        ch::testShell = true, ch::testEpoch = 0, ch::testInput = 0, ch::testSlate = nullptr, ch::testIcons = 0;
        tp::testView = tp::View{}, tp::testSlot[0] = tp::testSlot[1] = nullptr, tp::testAddUs = 0, tp::testMs = 10;
        TestComp(3, 60, 2);
        TpHeader(g_tpOwn, 5, 20);
        look(page, page, false, false);
        MenuPageAheadFrameEdge(), MenuPageAheadFrameEnd();
    };
    auto frame = [&] {  // one frame: its edge (picture handed over), then the start of the next
        const uint64_t took = MenuPageAheadFrameEdge();
        MenuPageAheadFrameEnd();
        return took;
    };
    auto create = [&](int k) { return CreateHook(outer, cls[k], 0, g_testWorld, lp); };
    const auto held = [] { return tp::st.sp.w.obj != nullptr; };

    // a click on Magic
    session(1, 0);
    frame();
    check(g_tMade == 0, "no page change on its way: nothing made");
    look(0, 2, true, false);
    check(frame() > 0 && g_tMade == 1 && held() && TestNum(0x40) == 3 && TpOwnThere(5), "a click: made at the frame's edge, reported as work, its key events taken off, the player's left alone");
    frame();
    check(g_tMade == 1, "one page per change");
    look(2, 2, false, false);
    check(create(kMagic) == g_fakeObj[kMagic] && TestNum(0x40) == 6 && g_tStock == 0 && !held() && g_tpBound == 0, "the game asks for it: handed out, its key events back");
    check(create(kMagic) == g_fakeStock && g_tStock == 1, "handed out once only");
    // a press on Inventory: 0.1 s
    session(1, 0);
    look(0, 1, true, true);
    frame(), frame();
    check(g_tMade == 0, "a press: nothing before 0.1 s");
    tp::testAddUs = 110000;
    frame();
    check(g_tMade == 1 && held() && g_tpKeysClean && TpOwnThere(5) && g_tpRemoved == 2 && g_tpBound == 0 && tp::st.nKeyObj == 1 && TestNum(0x40) == 3,
          "after it: made with the old-style list empty, its two entries removed, the player's list back");
    look(1, 1, false, false);
    check(create(kInv) == g_fakeObj[kInv] && g_tpBound == 1 && TpOwnThere(5) && TestNum(0x40) == 6, "handed out: the game's bind function called once for the part");
    session(1, 0);
    g_tpBothKinds = true;
    look(0, 1, false, false), frame(), look(1, 1, false, false);
    check(create(kInv) == g_fakeObj[kInv] && TestNum(0x40) == 6 && g_tpFreed == 2, "a part with key events of both kinds: the second set taken off again and freed");
    // the change already sent
    session(1, 0);
    look(0, 1, true, true), frame();
    look(0, 1, false, false), frame();
    check(g_tMade == 1, "the change sent to the game: made at once");
    // three quick presses, pages passed over
    session(1, 0);
    look(0, 1, true, true), frame(), look(0, 2, true, true), frame(), look(0, 3, true, true), frame();
    tp::testAddUs = 110000, frame(), frame();
    check(g_tMade == 0, "three quick presses to the map: nothing made for the pages passed over");
    session(1, 0);
    look(0, 1, true, true), frame(), tp::testAddUs = 110000, frame(), tp::testAddUs = 0;
    check(held() && tp::st.kind == kInv, "inventory waits");
    look(0, 2, true, true), frame();
    check(!held() && g_tMade == 1 && g_tpFreed == 3 && tp::st.passed == 1, "a further press: the page passed over is let go, the next waits its 0.1 s");
    tp::testAddUs = 110000, frame();
    check(held() && tp::st.kind == kMagic, "then the next page is made");
    // a second press while the first page is on its way in
    session(1, 0);
    look(0, 1, true, true), frame(), look(0, 1, false, false), frame(), look(0, 2, true, true), frame(), look(1, 2, true, false), frame();
    check(g_tMade == 1, "the first page's arrival does not turn the second press into a click: nothing before its 0.1 s");
    tp::testAddUs = 110000, frame();
    check(held() && tp::st.kind == kMagic, "then its page");
    // a click during a press's wait
    session(1, 0);
    look(0, 1, true, true), frame(), look(0, 2, true, false), frame();
    check(held() && tp::st.kind == kMagic, "a click during a press's wait: its page at once");
    look(0, 0, true, false), frame();
    check(!held(), "back to the page shown: let go");
    // Esc
    session(1, 0);
    look(0, 1, true, true), tp::testView.closeAsked = true, tp::testAddUs = 110000, frame();
    check(g_tMade == 0, "Esc during the wait: nothing is made");
    session(1, 0);
    look(0, 1, false, false), frame();
    tp::testView.closing = true, frame();
    check(!held() && tp::st.dropsClose == 1 && g_tpFreed == 3, "the menu closes: let go, held key events freed");
    session(1, 0);
    look(0, 2, false, false), frame(), g_testMenuPage = tp::testView.cur = -2, frame();
    check(!held(), "the menu is closed: let go");
    // the slot
    session(1, 0);
    tp::testSlot[kMagic] = world;
    look(0, 2, false, false), frame();
    check(g_tMade == 0, "a page that is there already is not made again");
    session(1, 0);
    look(0, 2, false, false), frame(), tp::testSlot[kMagic] = world, frame();
    check(!held(), "the menu got that page elsewhere: let go");
    // room in the frame
    session(1, 0);
    look(0, 1, false, false), g_testNowUs = 9800, frame();
    check(g_tMade == 0 && tp::st.noRoom == 1, "9.8 ms of work and an inventory page of 12.2 expected: over 25 ms, not made");
    frame();
    check(tp::st.noRoom == 1, "counted once per change");
    g_testNowUs = 9000, frame();
    check(g_tMade == 1, "asked again at the next edge");
    session(1, 0);
    look(0, 2, false, false), tp::testMs = 14, frame();
    check(tp::st.est[1] == 14, "a longer make raises the expected time");
    look(2, 2, false, false), create(kMagic), tp::testMs = 25, look(1, 1, false, false), create(kInv), tp::testMs = 14;
    check(tp::st.est[0] == 14, "one slow make raises it to 14 ms at most: later changes are not refused for it");
    session(1, 0);
    look(0, 2, false, false), tp::testMs = 14, frame();
    look(2, 2, false, false), create(kMagic), tp::testMs = 5, look(1, 1, false, false), create(kInv);
    check(tp::st.est[0] == 0.8 * tp::kStartMs[0], "the game's own make lowers it by a fifth at most");
    // refusals
    const auto refuse = [&](auto change, const char* what) {
        session(1, 0);
        look(0, 2, false, false), frame(), look(2, 2, false, false);
        const bool had = held();
        change();
        const void* const r = create(kMagic);
        check(had && r == g_fakeStock && !held() && g_tpFreed == 3 && TestNum(0x40) == 3, what);
    };
    refuse([] { g_tImg = 2; }, "a write to the waiting page: the game's own");
    refuse([] { g_testWorld = world2; }, "another world: the game's own");
    refuse([] { ch::testInput = 1; }, "keyboard or pad changed: the game's own");
    refuse([] { ch::testEpoch = 1; }, "a setting changed: the game's own");
    refuse([] { ch::testSlate = g_fakeObj[kMagic]; }, "it has Slate: the game's own");
    refuse([] { tp::st.stopped = true; }, "stopped: the game's own");
    session(1, 0);
    look(0, 2, false, false), frame(), look(1, 1, false, false);
    check(create(kInv) == g_fakeStock && !held(), "another page asked for: the game's own, ours let go");
    session(1, 0);
    look(0, 2, false, false), frame();
    check(create(kMagic) == g_fakeStock && held(), "a create while another page is shown is none of ours");
    look(2, 2, false, false), ch::testShell = false;
    check(create(kMagic) == g_fakeStock && held(), "nor one without the player menu");
    ch::testShell = true, g_testDepth = 1;
    check(create(kMagic) == g_fakeStock, "nor one inside the menu's opening");
    // time, loading, live switch
    session(1, 0);
    look(0, 2, false, false), frame(), tp::testAddUs = 2100000, frame();
    check(!held() && tp::st.late == 1, "no page change within two seconds: let go");
    frame();
    check(g_tMade == 1, "and not made again for the same change");
    session(1, 0);
    look(0, 2, false, false), frame(), g_testFreeze = 1, MenuPageAheadFrameEnd();
    check(!held() && tp::st.dropsWorld == 1, "a loading screen: let go");
    session(1, 0);
    look(0, 2, false, false), frame(), SetTabPageAhead(0), MenuPageAheadFrameEnd();
    check(!held() && create(kMagic) == g_fakeStock, "switched off live: let go");
    // not understood: never kept
    session(1, 0);
    g_tpKind = 1, look(0, 1, false, false), frame();
    check(!held() && tp::st.kindOff[kInv] && TpOwnThere(5) && g_tpRemoved == 2 && TestNum(0x40) == 3 && g_tpFreed == 3, "old-style key events of another kind: removed, not kept, off for the session");
    look(1, 1, false, false), look(1, 2, false, false), frame();
    check(held(), "the other page still works");
    session(1, 0);
    g_tpWeak[0] = 0, look(0, 1, false, false), frame();
    check(!held() && tp::st.kindOff[kInv], "old-style key events of an unknown part: not kept");
    session(1, 0);
    tp::g_sites = TabPageSites{}, look(0, 1, false, false), frame();
    check(g_tMade == 0, "their place not found: no inventory page");
    look(0, 2, false, false), frame();
    check(held(), "but a magic page");
    // the list
    session(1, 0);
    tp::testPrint = nullptr;
    tp::Print none{};
    look(0, 2, false, false), tp::testPrint = &none, frame(), frame();
    check(g_tMade == 0 && tp::st.listLogged[kMagic], "value 1: classes that are not on the list: nothing made");
    session(1, 0);
    list[kMagic].page = 1, look(0, 2, false, false), frame(), list[kMagic].page = 0x5EED;
    check(g_tMade == 1 && !held() && tp::st.kindOff[kMagic] && g_tpFreed == 3, "value 1: a page with other parts than the list's is not kept");
    // memory, MenuPrebuildLoad, MenuPageAhead's spare
    session(1, 0);
    SetMenuPageAhead(0, 4, 0, 0, 0), look(0, 2, false, false), frame();
    check(g_tMade == 1 && held(), "the spares' memory limit does not count for it: the game makes the same page a moment later");
    session(1, 0);
    g_testPrebuildHeld = true, look(0, 2, false, false), frame(), g_testPrebuildHeld = false;
    check(g_tMade == 0, "not beside a menu built ahead");
    // first in line: the map's page waits while a change is on its way
    session(1, 0);
    SetMapPageAhead(3, 1, 0);
    g.args[kMap].outer.obj = outer, g.args[kMap].cls.obj = world2, g.args[kMap].world.obj = world, g.args[kMap].lp.obj = lp, g.args[kMap].known = true;
    g.lastPrint = 0x5EED;
    for (int i = 0; i < 10; ++i) g.intMs[i] = 16.7, g.busyMs[i] = 8;
    g.busyN = 10;
    look(1, 2, true, true), frame(), frame();
    check(g_tMade == 0, "a press waits its 0.1 s: the map's maker stays out");
    tp::testAddUs = 110000, frame();
    check(g_tMade == 1 && held() && !g.spare[kMap].w.obj, "then the announced page alone");
    look(2, 2, false, false), create(kMagic), frame(), frame();
    check(g_tMade == 2 && g.spare[kMap].w.obj, "the change done: the map's page has its turn");
    SetMapPageAhead(0, 1, 0);
    // the key off: nothing, the same with values 2 to 4 in the public build
    session(0, 0);
    look(0, 2, false, false), frame(), look(2, 2, false, false);
    check(g_tMade == 0 && create(kMagic) == g_fakeStock, "off: the game's way");
    SetTabPageAhead(4);
    check(tp::Mode() == 1, "public: 2 to 4 read as 1");
    SetTabPageAhead(0);
    tp::testPrint = nullptr, tp::testCls[0] = tp::testCls[1] = nullptr, tp::testMs = -1, tp::testAddUs = 0, tp::testView = tp::View{}, tp::testSlot[0] = tp::testSlot[1] = nullptr;
    ch::testShell = false, ch::testEpoch = 0, ch::testInput = 0, ch::testSlate = nullptr, ch::testIcons = 0;
    g_testNamed = 0, g_testMenuPage = -1, g_testSinceOpenUs = 0, g_testBuildMs = -1, g_testUe4ss = -1, g_testGameUp = -1, g_testAgeUs = 0, g_testNowUs = -1, g_testPrebuildHeld = false;
    g_testFreeBind = nullptr, g_tAppend = false, g_tImg = 1, g_testVt = nullptr, g_testImage = nullptr, g_testComp = nullptr, g_testCompSize = 0;
    g_testWorld = nullptr, g_testFreeze = -2, g_testFade = 0, g_testMake = nullptr, g_testDepth = -1, g_testOn = false;
    g_mode.store(0), g_mapMode.store(0);
    g = saved;
    tp::st = savedSt, ch::st = savedCh, tp::g_sites = savedSites;
    return fails;
}

#include "tab_page_parts_test.h"
#include "tab_page_slate_test.h"
#include "container_ahead_test.h"

}  // namespace opf
