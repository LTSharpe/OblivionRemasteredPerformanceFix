// MenuPrebuildLoad (S-051 stage P2, worker menuprebuild 2026-12-11; lab key, default 0 until reviewed and measured): behind
// a loading screen, the player menu's Slate is built ahead, so the first menu open after the load does not build it.
//
// What the game does (UE 5.3 CommonUI + UMG, build 19115871; our measurements and audit of the menu open):
// the player menu shell WBP_ModernMenu_Player_C (VLegacyPlayerMenu) is ONE object for the whole session, kept in its
// activatable-widget stack's pool (FUserWidgetPool). Every close releases its Slate (FUserWidgetPool::Release(w,
// bReleaseSlate = true)); the next open's push calls UWidget::TakeWidget_Private on it, which builds the whole tree again
// (RebuildWidget, SynchronizeProperties, NativePreConstruct / NativeConstruct, the Construct Blueprints, the page made by
// the page, made inside the shell's NativeConstruct: VAltarMenu::NativeConstruct exe+0x48C20B0 -> the MVVM view's first
// binding run -> UpdateCurrentPage -> ... -> InstantiateMenu, whose AddChild takes the page's Slate): 30-40 ms of the open frame on a long-played save (findings menuopen-o).
//
// The key: from the 30th frame of a loading screen (the freeze subsystem's mode 1: world frozen and hidden), once per
// loading screen, the game thread calls UWidget::TakeWidget() (exe+0x2BC1BE0, the same SObjectWidget wrapper the pool
// makes) on the pooled, inactive shell, and keeps the one shared reference it returns. At the next push the game's own
// TakeWidget_Private finds the live tree (UWidget::MyGCWidget valid) and returns it with no rebuild (UE 5.3 Widget.cpp
// 958-1036: the pool's documented "inactive widget with cached Slate" path). Our reference is let go at that frame's end,
// once the pool holds the tree. Nothing else in the open changes: show and data commands, activation, focus, screenshot.
// A tree never used is let go at the next loading screen's start (its teardown, ~10-28 ms, stays behind a loading screen).
//
// Guards (audit.md section 4; a failed guard = the stock path, i.e. no build, or the held tree let go BEFORE the push's
// take so the push builds as stock):
//   G1 the shell learnt at a stock push this session (its action-domain cache is then the stock one); still the same live
//      object; its outer is the stack whose pool's InactiveWidgets holds it (the pool's layout checked at the learning
//      push: the shell in ActiveWidgets); no Slate (MyGCWidget invalid).
//   G2 page: the view model's MenuPage at the build is a page seen at a stock push to be the inventory, magic or stats page
//      (never the map / journal, settings, codex, help: design Q3, not audited); at the push the same MenuPage.
//   G3 input type (UCommonInputSubsystem current type, through the shell's own getters) the same at the build and the push.
//   G4 bAutoActivate false on the shell.
//   G8 the view model the shell returns (GetViewModelRef) the same object at the build and the push.
//   G9 behind a loading screen only, from its 30th frame, not after its fade-to-game started; one build per loading screen.
//   G11 one shared reference held, nothing added to a window: never painted, ticked, hovered or focused.
//   G12 let go only behind a loading screen (or at the hand-out, where the pool holds the tree).
//   G10 the pause / settings root (WBP_Modern_SettingsMenu_C) taken while a tree is held (a key rebind, language or hint
//      setting may change what the footer resolved at the build): the tree is let go at that frame's end, in the pause menu,
//      never at the inventory open.
//   G1 also: the layout holding the stack (the stack's WidgetTree's outer: the HUD's primary layout) must have been on
//      screen (its Slate alive) in the last frame before the loading screen (the stack itself has Slate only while a menu
//      is shown: chains p3 / p4); a push of another object of the shell's class
//      (a save load or a return to the main menu made a new UI) is learnt at once; the held tree belongs to its own shell
//      and is let go at the next loading screen.
//   Not in the key: the preview character's RefreshAppearance runs in the shell's NativeOnActivated (exe+0x48EBDD0), i.e.
//      at the open in both arms, never inside the take (review prebuildrev, 2026-12-11): nothing of it is built ahead.
//   RAM: private bytes across the build; above MenuPrebuildMB (default 32) the tree is let go at once (still behind the
//      loading screen); the key stops for the session at the second such build (streaming allocates in the same window).
// Not in the key (verify arm / reviewer): G5 persistent bindings, G6 Tick MVVM bindings, G7 quietness of the held tree,
// G13 (container: not built). The stats page's Construct reads GetAreDetailsDisplayed; only the open stats page changes it,
// which consumes the tree, so it is not checked at the push. Their check is the verify plan (design-full 8).
//
// [Fixes] MenuPrebuildLoad: 0 off (default), 1 on, 2 on + verify log (every build / check / hand-out / replay with its
// values). Start-up install when != 0 (the TakeWidget_Private detour), then live; switched off, a tree already held is still
// handed out at the next open (the same tree stock would build) or let go at the next loading screen. MenuPrebuildMB (default 32): the RAM cap. Not installed with the lab's MenuBuildProbe (same entry).
#include "common.h"

#include <psapi.h>

#include <atomic>
#include <cstdio>
#include <cstring>

namespace opf {
bool ReadMenuFreeze(int32_t* namedFreezes, int32_t* mode);  // loading/fade_hook.cpp
void MenuPageAheadAfterTake(void* self);  // menu_pageahead.cpp (MapPageSlateAhead): after each take on the game thread
void MenuPageAheadBeforeTake(void* self);  // menu_pageahead.cpp (MapPageSlateAhead): before each take (thread checked there)

namespace {

// ---- layouts (UE 5.3, as WeaponCameraStateFix / StuckEffectLookFix use them)
constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kStructChildren = 0x48, kStructProps = 0x50, kFieldNextObj = 0x28;
constexpr size_t kFieldNext = 0x18, kFieldName = 0x20, kPropElementSize = 0x34, kPropOffset = 0x44;
constexpr size_t kFnParmsSize = 0xB6, kFnScriptNum = 0x68;
constexpr int kAfterFrames = 30;     // as MenuLoadPreload: from the loading screen's 30th frame

// ---- patterns
// UWidget::TakeWidget() exe+0x2BC1BE0: push rbx; sub rsp,30h; lea rax,[rsp+48h]; mov rbx,rdx; mov [rsp+28h],rax;
// lea r8,[rsp+20h]; lea rax,[lambda]; mov [rsp+20h],rax; call TakeWidget_Private; mov rax,rbx; add rsp,30h; pop rbx; ret
constexpr char kTakeWidget[] =
    "40 53 48 83 EC 30 48 8D 44 24 48 48 8B DA 48 89 44 24 28 4C 8D 44 24 20 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 E8 ?? ?? ?? ?? "
    "48 8B C3 48 83 C4 30 5B C3";
constexpr size_t kTakeCallAt = 36;
// UWidget::TakeWidget_Private exe+0x2BC1C20: mov rax,rsp; push rbp; push rbx; push rdi; push r12 (relocatable, 8 bytes)
constexpr char kTakePrivate[] = "48 8B C4 55 53 57 41 54";
// UWidget::GetCachedWidget (as MapPopupSpread): cmp [rcx+MyGCWidget],0 ... mov rax,[rcx+MyGCWidget+8]
constexpr char kGetCached[] =
    "40 53 48 83 EC 20 48 83 B9 ?? ?? 00 00 00 48 8B DA 4C 8B C9 0F 84 ?? ?? ?? ?? 48 8B 81 ?? ?? 00 00 48 85 C0 0F 84";
// VAltarMenu / VAltarWidget::OnInputMethodChanged exe+0x48C2BD0: the widget's input subsystem getter, the subsystem's
// current-type getter, the cached type's compare (mov [rsp+20h],rbp; push rsi; sub rsp,20h; mov rsi,rcx; call getSub;
// mov rbp,rax; test rax,rax; je; mov rcx,rax; call getType; cmp al,[rsi+cache]; je)
constexpr char kInputHandler[] =
    "48 89 6C 24 20 56 48 83 EC 20 48 8B F1 E8 ?? ?? ?? ?? 48 8B E8 48 85 C0 0F 84 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? "
    "3A 86 ?? ?? 00 00 0F 84";

// ---- names (FNAME_Find; a name not made yet stays 0 and is asked again)
enum NameIx { kNShell, kNPool, kNAutoActivate, kNGetVm, kNMenuPage, kNGetMenu, kNInv, kNMagic, kNStats, kNRoot, kNSlots, kNContent, kNInv2, kNTree, kNCount };
constexpr const wchar_t* kNames[kNCount] = {L"WBP_ModernMenu_Player_C", L"GeneratedWidgetsPool", L"bAutoActivate",
                                            L"GetViewModelRef", L"MenuPage", L"GetMenuFromEnum", L"VLegacyInventoryMenu",
                                            L"VLegacyMagicMenu", L"VLegacyStatsMenu", L"RootWidget",
                                            L"Slots", L"Content", L"VInventoryMenu", L"WidgetTree"};
struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using PeFn = void (*)(void* obj, void* fn, void* parms);
using TakePrivFn = void* (*)(void* self, void* ret, void* method);
using TakeFn = void* (*)(void* self, void* ret);
using GetSubFn = void* (*)(void* widget);
using GetTypeFn = uint8_t (*)(void* subsystem);

struct Held {
    void* slate = nullptr;
    uint8_t* ctrl = nullptr;  // TReferenceControllerBase: vtable, shared +8, weak +12
    int page = -1, input = -1;
    void* vm = nullptr;
    void* shell = nullptr;     // the shell this tree belongs to
    bool handedOut = false;
    bool settingsSeen = false;  // G10
};

struct State {
    // discovery
    TakeFn takeWidget = nullptr;
    TakePrivFn origPrivate = nullptr;  // trampoline
    GetSubFn getSub = nullptr;
    GetTypeFn getType = nullptr;
    PeFn pe = nullptr;
    FNameFn fname = nullptr;
    uint8_t* objArray = nullptr;
    int gcOff = -1;
    bool installed = false;
    NameId n[kNCount];
    bool namesReady = false;
    // the shell learnt at a stock push
    void* shell = nullptr;
    int32_t shellIndex = -1, shellSerial = 0;
    void* stack = nullptr;
    int32_t stackIndex = -1, stackSerial = 0;
    int poolOff = -1;
    uint32_t pagesOk = 0, pagesNo = 0;  // MenuPage values (bit) seen at stock pushes as an allowed / other page
    bool learnFailed = false;
    void* layout = nullptr;  // the UUserWidget whose WidgetTree holds the stack (the HUD's primary layout)
    int32_t layoutIndex = -1, layoutSerial = 0;
    bool stackOnScreen = false;  // that layout had Slate in the last frame outside a loading screen (G1: the live UI)
    NameId settingsName;  // WBP_Modern_SettingsMenu_C (G10): looked up while a tree is held, until its class exists
    // the build
    bool building = false;
    Held held;
    // loading screen
    bool inLoad = false;
    int loadFrames = 0;
    uint32_t fadeAtStart = 0;
    bool triedThisLoad = false;
    bool stopped = false;  // for the session (cap twice, a refused drop)
    int capTrips = 0;
    // stats
    uint64_t builds = 0, used = 0, dropsLoad = 0, dropsCheck = 0, dropsMenu = 0, skips = 0;
    double lastBuildMs = 0, lastMb = 0, lastDropMs = 0;
    const char* lastSkip = "";
    uint64_t logged = 0;
};
State g;
std::atomic<int> g_mode{0};
// MenuPrebuildMap (S-051, worker mapshell 2026-12-14; default 0, lab): the map page (WBP_Modern_MapQuestMenu_C in the page's
// class chain) counts as an allowed page (G2), i.e. behind a loading screen the shell is built with the map page when the
// view model's page is the map (the player last had the map open, e.g. fast travel from it). The map page's Construct
// (InitializeMap, fog, marker / player positions, the local map's render targets) then runs behind the loading screen, not
// at the open. LAB ONLY (the public build ignores the key): the first test (mapshell chain 2026-12-14, a late-game save,
// all map keys on) built the shell with the map page behind a door's loading screen in 54 ms and the render thread then
// died at once: LowLevelFatalError MaterialRenderProxy.cpp 462 'Cannot queue the Expression Cache for Material
// MaterialInstanceDynamic...' (a dynamic material made by the map page's Construct, its proxy queued while the material
// was being deleted). Do not use until that is understood.
std::atomic<int> g_capMb{32};
DWORD g_gt = 0;
// self-test seams
int g_testFreeze = -2;                 // -2 = the game's; -1 unreadable; else the mode reported
uint32_t g_testFade = 0;
bool (*g_testBuild)() = nullptr;       // replaces the build (returns true when "built")
void (*g_testDrop)(const char*) = nullptr;
int g_testShared = -1;                 // the held tree's shared count reported (-1 = the real one)

bool IsGt()
{
    if (g_testBuild) return true;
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
// FUObjectArray: chunk table +0x10, NumElements +0x24; FUObjectItem 24 bytes {Object, Flags, ClusterRootIndex, Serial}
const uint8_t* ItemAt(int32_t i)
{
    int32_t num = 0;
    if (!g.objArray || i < 0 || !Rd(g.objArray + 0x24, &num) || i >= num) return nullptr;
    const uint8_t* const table = Ptr(g.objArray, 0x10);
    const uint8_t* const chunk = table ? Ptr(table, static_cast<size_t>(i >> 16) * 8) : nullptr;
    return chunk ? chunk + static_cast<size_t>(i & 0xFFFF) * 0x18 : nullptr;
}
// the object's {index, serial} now (serial 0 = none yet: then the object is only checked by pointer and index)
bool WeakOf(void* obj, int32_t* index, int32_t* serial)
{
    int32_t i = -1, s = 0;
    if (!obj || !Rd(static_cast<uint8_t*>(obj) + kObjIndex, &i)) return false;
    const uint8_t* const it = ItemAt(i);
    if (!it || Ptr(it, 0) != obj) return false;
    Rd(it + 0x10, &s);
    *index = i;
    *serial = s;
    return true;
}
bool StillLive(void* obj, int32_t index, int32_t serial)
{
    const uint8_t* const it = ItemAt(index);
    int32_t s = 0;
    return obj && it && Ptr(it, 0) == obj && Rd(it + 0x10, &s) && s == serial;
}
bool MakeNames()
{
    if (g.namesReady) return true;
    if (!g.fname) return false;  // names already made are not asked again (until the shell's class loads: one look-up per take)
    for (int i = 0; i < kNCount; ++i) {
        if (g.n[i].valid()) continue;
        g.fname(&g.n[i], kNames[i], 0);  // FNAME_Find
        if (!g.n[i].valid()) return false;
    }
    g.namesReady = true;
    return true;
}
// a property of the struct (or a parent) by name: offset and element size; -1 if none
int PropOffset(const uint8_t* st, const NameId& name, int32_t* size = nullptr)
{
    for (int depth = 0; st && depth < 24; ++depth, st = Ptr(st, kStructSuper)) {
        const uint8_t* f = Ptr(st, kStructProps);
        for (int k = 0; f && k < 2048; ++k, f = Ptr(f, kFieldNext)) {
            NameId fn;
            if (!Rd(f + kFieldName, &fn) || !(fn == name)) continue;
            int32_t off = -1, es = -1;
            if (!Rd(f + kPropOffset, &off) || !Rd(f + kPropElementSize, &es) || off < 0 || off >= 0x10000) return -1;
            if (size) *size = es;
            return off;
        }
    }
    return -1;
}
uint8_t* FunctionOf(const uint8_t* cls, const NameId& name)
{
    for (int depth = 0; cls && depth < 24; ++depth, cls = Ptr(cls, kStructSuper))
        for (uint8_t* f = Ptr(cls, kStructChildren); f; f = Ptr(f, kFieldNextObj))
            if (NameOf(f) == name) return f;
    return nullptr;
}
bool ClassChainHas(const uint8_t* cls, const NameId& name)
{
    for (int depth = 0; cls && depth < 32; ++depth, cls = Ptr(cls, kStructSuper))
        if (NameOf(cls) == name) return true;
    return false;
}
// ProcessEvent on a getter: the object result at the UFunction's ReturnValue property (by name "ReturnValue": offset);
// args written by the caller into parms first. nullptr when not callable.
void* CallObjectGetter(void* obj, const NameId& fnName, uint8_t* parms, size_t parmsSize, int argOff = -1, uint8_t arg = 0)
{
    if (!g.pe || !obj) return nullptr;
    uint8_t* const fn = FunctionOf(Ptr(obj, kObjClass), fnName);
    uint16_t ps = 0;
    if (!fn || !Rd(fn + kFnParmsSize, &ps) || ps < 8 || ps > parmsSize) return nullptr;
    memset(parms, 0, parmsSize);
    if (argOff >= 0) parms[argOff] = arg;
    g.pe(obj, fn, parms);
    void* r = nullptr;
    memcpy(&r, parms + ps - 8, 8);  // the object return value is the last parameter (8 bytes, aligned)
    return r;
}
void* ViewModel(void* shell)
{
    alignas(16) uint8_t parms[32];
    return CallObjectGetter(shell, g.n[kNGetVm], parms, sizeof parms);
}
int MenuPageOf(void* vm)
{
    if (!vm) return -1;
    int32_t sz = 0;
    const int off = PropOffset(Ptr(vm, kObjClass), g.n[kNMenuPage], &sz);
    uint8_t v = 0;
    if (off < 0 || sz != 1 || !Rd(static_cast<uint8_t*>(vm) + off, &v) || v >= 32) return -1;
    return v;
}
int InputTypeOf(void* shell)
{
    if (!g.getSub || !g.getType || !shell) return -1;
    void* sub = nullptr;
    __try {
        sub = g.getSub(shell);
        return sub ? g.getType(sub) : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
struct Arr {
    void** data;
    int32_t num, max;
};
bool ArrayHas(const void* arr, const void* obj)
{
    Arr a{};
    if (!Rd(arr, &a) || !a.data || a.num < 0 || a.num > 4096) return false;
    for (int32_t i = 0; i < a.num; ++i) {
        void* p = nullptr;
        if (Rd(a.data + i, &p) && p == obj) return true;
    }
    return false;
}
int32_t SharedCount(const uint8_t* ctrl)
{
    if (g_testShared >= 0) return g_testShared;
    int32_t n = 0;
    return ctrl && Rd(ctrl + 8, &n) ? n : 0;
}
void ReleaseShared(uint8_t* ctrl)
{
    using DestroyFn = void (*)(void*);
    using DeleteFn = void* (*)(void*, unsigned);
    if (reinterpret_cast<std::atomic<int32_t>*>(ctrl + 8)->fetch_sub(1, std::memory_order_acq_rel) == 1) {
        void** vt = *reinterpret_cast<void***>(ctrl);
        reinterpret_cast<DestroyFn>(vt[0])(ctrl);
        if (reinterpret_cast<std::atomic<int32_t>*>(ctrl + 12)->fetch_sub(1, std::memory_order_acq_rel) == 1)
            reinterpret_cast<DeleteFn>(vt[1])(ctrl, 1);
    }
}
bool HasSlate(void* w)
{
    uint8_t* const ctrl = Ptr(w, static_cast<size_t>(g.gcOff) + 8);
    return ctrl && SharedCount(ctrl) > 0;
}
size_t PrivateBytes()
{
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof pm;
    return K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof pm) ? pm.PrivateUsage : 0;
}

// where: 0 behind a loading screen, 1 at the push (open frame), 2 in a menu frame (G10)
void Drop(const char* why, int where)
{
    if (g_testDrop) {
        g_testDrop(why);
        g.held = Held{};
        return;
    }
    if (!g.held.ctrl) return;
    uint8_t* const ctrl = g.held.ctrl;
    // our SObjectWidget's teardown runs NativeDestruct and ReleaseSlateResources on the shell: never while the shell shows
    // another tree (its MyGCWidget not ours but alive); such a tree is kept (a leak until the session ends) and the key stops
    void* const own = g.held.shell;
    if (own && Ptr(own, static_cast<size_t>(g.gcOff)) != g.held.slate && HasSlate(own)) {
        g.held = Held{};
        g.stopped = true;
        Log("[menuprebuild] held tree NOT let go (%s): the player menu has another live tree; kept, key off for this session", why);
        return;
    }
    const uint64_t t0 = NowUs();
    g.held = Held{};
    ReleaseShared(ctrl);
    g.lastDropMs = (NowUs() - t0) / 1000.0;
    (where == 0 ? g.dropsLoad : where == 1 ? g.dropsCheck : g.dropsMenu)++;
    if (g_mode.load(std::memory_order_relaxed) >= 2 || where != 0)
        Log("[menuprebuild] held tree let go (%s, %s): %.2f ms", why,
            where == 0 ? "behind the loading screen" : where == 1 ? "IN THE OPEN FRAME" : "in a menu frame", g.lastDropMs);
}

// The stack whose pool holds the shell: the shell's outer is the WidgetTree of the game's primary layout (object
// census: outer=WidgetTree), not the stack; the stacks are widgets of that tree, reached from its
// RootWidget through panels' Slots[].Content (nested user widgets are not entered). Returns the stack and its pool offset.
void* FindStack(void* tree, void* shell, int* poolOff)
{
    void* todo[256];
    int n = 0, seen = 0;
    const int ro = tree ? PropOffset(Ptr(tree, kObjClass), g.n[kNRoot]) : -1;
    if (ro < 0) return nullptr;
    if (void* const root = Ptr(tree, static_cast<size_t>(ro))) todo[n++] = root;
    while (n > 0 && seen < 512) {
        void* const w = todo[--n];
        ++seen;
        const uint8_t* const cls = Ptr(w, kObjClass);
        int32_t psz = 0;
        const int po = PropOffset(cls, g.n[kNPool], &psz);
        if (po >= 0 && psz >= 0x20 && ArrayHas(static_cast<uint8_t*>(w) + po, shell)) {  // ActiveWidgets (+0): the push added it
            *poolOff = po;
            return w;
        }
        const int so = PropOffset(cls, g.n[kNSlots]);
        if (so < 0) continue;
        Arr a{};
        if (!Rd(static_cast<uint8_t*>(w) + so, &a) || !a.data || a.num < 0 || a.num > 256) continue;
        for (int32_t i = 0; i < a.num && n < 256; ++i) {
            void* slot = nullptr;
            if (!Rd(a.data + i, &slot) || !slot) continue;
            const int co = PropOffset(Ptr(slot, kObjClass), g.n[kNContent]);
            if (void* const c = co >= 0 ? Ptr(slot, static_cast<size_t>(co)) : nullptr) todo[n++] = c;
        }
    }
    return nullptr;
}

// ---- learning the shell at a stock push (post-take, game thread)
void Learn(void* self)
{
    if (g.learnFailed || !MakeNames()) return;
    uint8_t* const cls = Ptr(self, kObjClass);
    if (!(NameOf(cls) == g.n[kNShell])) return;
    if (self != g.shell) {
        // FUserWidgetPool (UE 5.3 UserWidgetPool.h): ActiveWidgets +0, InactiveWidgets +0x10 (UPROPERTYs, declaration order)
        int poolOff = -1;
        void* const outer = FindStack(Ptr(self, kObjOuter), self, &poolOff);
        if (!outer) {
            g.learnFailed = true;
            Log("[menuprebuild] no stack of the player menu's widget tree holds it in its pool: the key stays idle");
            return;
        }
        int32_t si = -1, ss = 0, ti = -1, ts = 0;
        if (!WeakOf(self, &si, &ss) || !WeakOf(outer, &ti, &ts)) return;
        if (g.shell) g.pagesOk = g.pagesNo = 0;  // a new UI: its pages are learnt again (g.shell is not self here)
        g.shell = self, g.shellIndex = si, g.shellSerial = ss;
        g.stack = outer, g.stackIndex = ti, g.stackSerial = ts;
        // the layout on screen: the stack's outer is its WidgetTree, whose outer is the layout user widget (the stack itself
        // has Slate only while a menu is shown: chain p4)
        void* const tree = Ptr(outer, kObjOuter);
        void* const layout = tree && ClassChainHas(Ptr(tree, kObjClass), g.n[kNTree]) ? Ptr(tree, kObjOuter) : nullptr;
        int32_t li = -1, ls = 0;
        if (!layout || !WeakOf(layout, &li, &ls)) {
            g.learnFailed = true;
            Log("[menuprebuild] the player menu's stack is not in a widget tree of a live widget: the key stays idle");
            return;
        }
        g.layout = layout, g.layoutIndex = li, g.layoutSerial = ls;
        g.poolOff = poolOff;
        Log("[menuprebuild] player menu learnt: %p in stack %p (pool +0x%X), layout %p (on screen now: %d)", self, outer, poolOff, g.layout,
            HasSlate(g.layout) ? 1 : 0);
    }
    // the page this push built: allowed (inventory, magic, stats) or not
    void* const vm = ViewModel(self);
    const int page = MenuPageOf(vm);
    if (page < 0) return;
    alignas(16) uint8_t parms[32];
    // GetMenuFromEnum (native exe+0x466F920 -> 0x48E45C0): a switch over the Blueprint getters GetInventoryMenu etc., each a
    // property return: a pure getter (review prebuildrev S3-7)
    void* const pageObj = CallObjectGetter(self, g.n[kNGetMenu], parms, sizeof parms, 0, static_cast<uint8_t>(page));
    if (!pageObj) return;
    const uint8_t* const pc = Ptr(pageObj, kObjClass);
    bool isMap = false;
    const bool ok = ClassChainHas(pc, g.n[kNInv]) || ClassChainHas(pc, g.n[kNInv2]) || ClassChainHas(pc, g.n[kNMagic]) ||
                    ClassChainHas(pc, g.n[kNStats]) || isMap;
    const uint32_t bit = 1u << page;
    if (ok && !(g.pagesOk & bit)) Log("[menuprebuild] page %d seen at a stock open: may be built ahead", page);
    if (!ok && !(g.pagesNo & bit)) Log("[menuprebuild] page %d seen at a stock open: never built ahead", page);
    (ok ? g.pagesOk : g.pagesNo) |= bit;
}

// ---- the build (frame end, game thread, behind a loading screen); returns the reason it did not build, or nullptr
const char* TryBuild()
{
    if (!g.shell) return "no player menu open seen yet this session (G1)";
    if (!StillLive(g.shell, g.shellIndex, g.shellSerial) || !StillLive(g.stack, g.stackIndex, g.stackSerial)) {
        g.shell = nullptr;  // learnt again at the next stock open
        g.pagesOk = g.pagesNo = 0;
        return "the player menu or its stack is gone (G1)";
    }
    if (!g.stackOnScreen) return "its layout was not on screen in the last world frame (an old UI?) (G1)";
    if (!ArrayHas(static_cast<uint8_t*>(g.stack) + g.poolOff + 0x10, g.shell)) return "not in its pool's inactive list (G1)";
    if (HasSlate(g.shell)) return "it has Slate (G1)";
    int32_t asz = 0;
    const int aoff = PropOffset(Ptr(g.shell, kObjClass), g.n[kNAutoActivate], &asz);
    uint8_t aa = 1;
    if (aoff < 0 || asz != 1 || !Rd(static_cast<uint8_t*>(g.shell) + aoff, &aa) || aa) return "bAutoActivate (G4)";
    void* const vm = ViewModel(g.shell);
    const int page = MenuPageOf(vm);
    if (page < 0) return "no view model / page (G2)";
    if (!(g.pagesOk & (1u << page)) || (g.pagesNo & (1u << page))) return "page not an allowed one seen at a stock open (G2)";
    const int input = InputTypeOf(g.shell);
    if (input < 0) return "input type not readable (G3)";
    const size_t m0 = PrivateBytes();
    const uint64_t t0 = NowUs();
    g.building = true;
    struct {
        void* obj;
        uint8_t* ctrl;
    } ref{};
    g.takeWidget(g.shell, &ref);
    g.building = false;
    const double ms = (NowUs() - t0) / 1000.0;
    const double mb = (static_cast<double>(PrivateBytes()) - static_cast<double>(m0)) / (1024.0 * 1024.0);
    if (!ref.obj || !ref.ctrl) return "TakeWidget returned nothing";
    Held h;
    h.slate = ref.obj, h.ctrl = ref.ctrl, h.page = page, h.input = input, h.vm = vm, h.shell = g.shell;
    g.held = h;
    ++g.builds;
    g.lastBuildMs = ms, g.lastMb = mb;
    Log("[menuprebuild] built ahead: page %d, input %d, %.2f ms, %+.1f MB private", page, input, ms, mb);
    if (mb > g_capMb.load(std::memory_order_relaxed)) {
        g.stopped = ++g.capTrips >= 2;
        Drop(g.stopped ? "over MenuPrebuildMB the second time: off for this session" : "over MenuPrebuildMB: this loading screen only", 0);
    }
    return nullptr;
}

// ---- MenuUnusedPageDrop (S-051, worker mapfirst 2026-12-15; public tree, default 0 until reviewed and measured)
// The session's first player-menu open builds a page nobody sees. At the start of the process (frame 2, title screen) the
// game pushes the player menu's shell once and takes it away again before it is activated. Its Construct's first binding run
// makes the page of the view model's start value, the character page, and puts it in the page switcher. Every close
// empties the switcher (BP_OnDeactivated -> "Remove Sub Menu Widgets"), but this first one never was an open, so the page
// stays. At the first real open UWidgetSwitcher::RebuildWidget (UE 5.3 WidgetSwitcher.cpp; the same up to 5.7) builds the
// Slate of every child, hidden ones too: the whole character page is built, its Constructs run and its lists are filled twice
// by the menu's data (exe+0x472A910, exe+0x4762E30), then the close throws it away. Later opens have no such page
// (findings "mapfirst": ~34-41 ms of the first map open's 120-136 ms frame, n = 2; the same in four runs without the marker keys).
//
// The key: right before the shell's Slate is built (its TakeWidget_Private, no Slate yet), with pages in the switcher and the
// page the view model asks for not among them (GetMenuFromEnum gives none), the shell's own "Remove Sub Menu Widgets" is
// called, exactly what every close does: the pages leave the switcher and the shell's page variables are cleared. The open
// then goes on as every later open of the session: the asked page is made and added. If the asked page IS there (the
// character page opened first), nothing is touched: the game uses it, as before.
// Not run in the first map open any more, as in every later one: the unused page's Construct (its labels, StatsPage3's
// VStatsMenuViewModel::UpdateSkillsProperties, which that page's own open runs itself) and Destruct (ResetHoverData: nothing was
// hovered). The page object goes at the next garbage collection, as after a close.
// A UI mod's own player menu: its own function of that name runs, or, with a name missing, nothing happens.
enum UnusedIx { kUShell, kUGetVm, kUMenuPage, kUGetMenu, kUSlots, kUSwitcher, kUContent, kURemove, kUCount };
constexpr const wchar_t* kUnusedNames[kUCount] = {L"WBP_ModernMenu_Player_C", L"GetViewModelRef", L"MenuPage", L"GetMenuFromEnum",
                                                  L"Slots", L"player_switcher", L"Content", L"Remove Sub Menu Widgets"};
struct Unused {
    NameId n[kUCount];
    bool names = false;
    bool stopped = false;  // the shell's function left pages behind: not tried again this session
    uint32_t drops = 0, pages = 0, kept = 0, failed = 0, logged = 0, looks = 0;
    double lastMs = 0;
    const char* why = "";
};
Unused g_un;
std::atomic<int> g_unusedMode{0};

struct UnusedView {
    bool slate = false;    // the shell has its Slate: not an open's build
    int pages = -1;        // children of the page switcher (-1: not readable)
    int page = -1;         // the page asked for (-1: no view model / not readable)
    bool asked = false;    // that page is there already
    bool canCall = false;  // the shell's own function is found and takes no arguments
};
// nullptr = take the pages out; else why not ("" = nothing to do)
const char* UnusedKeep(const UnusedView& v)
{
    if (v.slate || v.pages == 0) return "";
    if (v.pages < 0) return "the page switcher is not readable";
    if (v.page < 0) return "the page asked for is not readable";
    if (v.asked) return "the page asked for is there already";
    if (!v.canCall) return "the menu's own clean-up function is not found";
    return nullptr;
}
bool UnusedNames()
{
    if (g_un.names) return true;
    if (!g.fname) return false;
    for (int i = 0; i < kUCount; ++i) {
        if (g_un.n[i].valid()) continue;
        g.fname(&g_un.n[i], kUnusedNames[i], 0);  // FNAME_Find
        if (!g_un.n[i].valid()) return false;
    }
    g_un.names = true;
    return true;
}
// the page switcher's children: the number, -1 not readable; first = the first one's widget
int SwitcherPages(void* shell, void** first = nullptr)
{
    const int so = PropOffset(Ptr(shell, kObjClass), g_un.n[kUSwitcher]);
    void* const sw = so >= 0 ? Ptr(shell, static_cast<size_t>(so)) : nullptr;
    const int lo = sw ? PropOffset(Ptr(sw, kObjClass), g_un.n[kUSlots]) : -1;
    Arr a{};
    if (lo < 0 || !Rd(static_cast<uint8_t*>(sw) + lo, &a) || a.num < 0 || a.num > 64) return -1;
    if (first && a.num > 0) {
        void* slot = nullptr;
        const int co = Rd(a.data, &slot) && slot ? PropOffset(Ptr(slot, kObjClass), g_un.n[kUContent]) : -1;
        *first = co >= 0 ? Ptr(slot, static_cast<size_t>(co)) : nullptr;
    }
    return a.num;
}
int UnusedAskedPage(void* shell)
{
    alignas(16) uint8_t parms[32];
    void* const vm = CallObjectGetter(shell, g_un.n[kUGetVm], parms, sizeof parms);
    int32_t sz = 0;
    const int off = vm ? PropOffset(Ptr(vm, kObjClass), g_un.n[kUMenuPage], &sz) : -1;
    uint8_t v = 0;
    return off >= 0 && sz == 1 && Rd(static_cast<uint8_t*>(vm) + off, &v) && v < 32 ? v : -1;
}
// game thread, before the shell's own TakeWidget_Private (the open's Slate build)
void UnusedPageDrop(void* shell)
{
    if (g_un.stopped || !UnusedNames()) return;
    UnusedView v;
    v.slate = HasSlate(shell);
    if (!v.slate) v.pages = SwitcherPages(shell);
    const int mode = g_unusedMode.load(std::memory_order_relaxed);
    uint8_t* fn = nullptr;
    if (!v.slate && v.pages != 0) {
        v.page = UnusedAskedPage(shell);
        if (v.page >= 0) {
            alignas(16) uint8_t parms[32];
            v.asked = CallObjectGetter(shell, g_un.n[kUGetMenu], parms, sizeof parms, 0, static_cast<uint8_t>(v.page)) != nullptr;
        }
        fn = FunctionOf(Ptr(shell, kObjClass), g_un.n[kURemove]);
        uint16_t ps = 1;
        v.canCall = fn && Rd(fn + kFnParmsSize, &ps) && ps == 0;
    }
    const char* const keep = UnusedKeep(v);
    (void)mode;
    if (keep) {
        if (*keep) ++g_un.kept, g_un.why = keep;
        return;
    }
    const uint64_t t0 = NowUs();
    alignas(16) uint8_t none[16] = {};
    g.pe(shell, fn, none);
    g_un.lastMs = (NowUs() - t0) / 1000.0;
    const int left = SwitcherPages(shell);
    if (left != 0) {
        ++g_un.failed;
        g_un.stopped = true;
        Log("[menuunused] MenuUnusedPageDrop: %d page(s) left after the menu's own clean-up: the open goes on as it is, off for this session", left);
        return;
    }
    ++g_un.drops;
    g_un.pages += static_cast<uint32_t>(v.pages);
    Log("[menuunused] %d unused page(s) taken out of the player menu before it was built (page asked for: %d), %.2f ms", v.pages, v.page, g_un.lastMs);
}

// ---- MenuOldHintDrop (S-051, worker mapmargin 2026-12-15; public tree, default 0 until reviewed and measured)
// Every player-menu open builds the button hints of the LAST menu at the bottom of the screen and throws them away at once. While the
// menu closes, the shell's "Set Footer in Sub Menu" fills its footer once more (7 new WBP_Modern_Menu_Player_BoundAction_C in the footer's
// BA_Box). The next open's RebuildWidget builds the Slate of all children, these too, and runs their Constructs; then the shell's own
// Construct runs UpdateCurrentPage (ubergraph 3333: CurrentPage, Clear Footer, the page's layout, Set Footer in Sub Menu, which clears again
// and adds the hints of the page that opens). So 7 hints are built, constructed, destructed and destroyed inside the open's frame and no
// frame ever shows them. Our stacks of 99 map opens: 0.9 ms for the destruction alone, in the same place every time; our take counts
// (mapframea): 14 hint builds per open for 7 hints made, in 30 of 30 opens (the second 7 cost about 2.3 ms).
//
// The key: right before the shell's Slate is built (its TakeWidget_Private, no Slate yet) the footer's own "Clear Footer" is called: exactly
// the call the open makes itself a few ms later on the same footer. The open then builds the footer empty and fills it as always.
// Not run any more for the old hints: their Construct (text block registered, visibility from the subsystem, one delegate per hint added to
// the subsystem's OnToggleInputHintVisibility and never removed, a dead entry afterwards) and Destruct (the text block unregistered). The objects
// go at the next garbage collection, as before.
// One thing a hint does to others (review mapmarginrev S3-1): native SetInputAction (exe+0x48F4470) keeps its input action's own text in the
// hint (+0x1608) and writes the page's name into the SHARED action (+0x30, the text of every hint of that action); the native Destruct
// (exe+0x48EA860) writes it back. A hint with Slate is destructed when that goes; the hints of the close have been by the next open (made
// and taken in the close's own frame, in all our traces). A hint never destructed whose action still shows the page's name would leave that
// name for the session: so nothing is taken out unless every hint's kept text is empty or equals its action's.
// Checked afterwards: if the footer is still empty when the shell's build is done (a path that does not refresh it), the shell's own
// "ForceFooterRefresh" (= Set Footer in Sub Menu for the current page, bound by the shell to its pages' refresh events) fills it, and if that
// shows hints the key is off for the session. A changed "Clear Footer" (a UI mod: another script length or arguments) or a missing name: as in
// the game.
enum FootIx { kFFooter, kFBox, kFSlots, kFClear, kFRefresh, kFContent, kFHint, kFCount };
constexpr const wchar_t* kFootNames[kFCount] = {L"modern_footer", L"BA_Box", L"Slots", L"Clear Footer", L"ForceFooterRefresh", L"Content",
                                                L"WBP_Modern_Menu_Player_BoundAction_C"};
// the hint's native Destruct (exe+0x48EA860): action = [this+A]; if valid and the kept text (this+B) is not empty: the action's text (+C) = it
constexpr char kHintDestruct[] =
    "40 53 48 83 EC 20 48 8B 81 ?? ?? 00 00 48 8B D9 48 85 C0 74 3B 8B 40 08 A9 00 00 00 60 75 31 48 81 C1 ?? ?? 00 00 48 89 7C 24 30 "
    "E8 ?? ?? ?? ?? 84 C0 75 17 48 8B 8B ?? ?? 00 00 48 8D 93 ?? ?? 00 00 48 83 C1 ?? E8";
using TextEmptyFn = bool (*)(const void* text);  // FText::IsEmpty
struct HintText {
    int32_t action = -1, kept = -1;
    uint8_t text = 0;
    TextEmptyFn empty = nullptr;
};
HintText g_ht;
constexpr int32_t kClearFooterScript = 80;  // WBP_Modern_Menu_Player_Footer_C.Clear Footer: BA_Box.ClearChildren(), BoundActionOnFooter empty
struct Foot {
    NameId n[kFCount];
    bool names = false, stopped = false;
    uint32_t drops = 0, hints = 0, kept = 0, refreshed = 0, failed = 0, logged = 0;
    uint32_t bare = 0, unread = 0;  // of the checks afterwards: the page has no hints / the footer could not be read
    double lastMs = 0;
    const char* why = "";
};
Foot g_ft;
std::atomic<int> g_footMode{0};

bool FootNames()
{
    if (g_ft.names) return true;
    if (!g.fname) return false;
    for (int i = 0; i < kFCount; ++i) {
        if (g_ft.n[i].valid()) continue;
        g.fname(&g_ft.n[i], kFootNames[i], 0);  // FNAME_Find
        if (!g_ft.n[i].valid()) return false;
    }
    g_ft.names = true;
    return true;
}
// the shell's footer and the number of hints in it (-1: not readable)
int FootHints(void* shell, void** footer)
{
    *footer = nullptr;
    const int fo = PropOffset(Ptr(shell, kObjClass), g_ft.n[kFFooter]);
    void* const f = fo >= 0 ? Ptr(shell, static_cast<size_t>(fo)) : nullptr;
    const int bo = f ? PropOffset(Ptr(f, kObjClass), g_ft.n[kFBox]) : -1;
    void* const box = bo >= 0 ? Ptr(f, static_cast<size_t>(bo)) : nullptr;
    const int lo = box ? PropOffset(Ptr(box, kObjClass), g_ft.n[kFSlots]) : -1;
    Arr a{};
    if (lo < 0 || !Rd(static_cast<uint8_t*>(box) + lo, &a) || a.num < 0 || a.num > 64) return -1;
    *footer = f;
    return a.num;
}
// an argument-less function of the object's class; script >= 0: with exactly this bytecode length
uint8_t* PlainFn(void* obj, const NameId& name, int32_t script)
{
    uint8_t* const fn = FunctionOf(Ptr(obj, kObjClass), name);
    uint16_t ps = 1;
    int32_t num = -1;
    if (!fn || !Rd(fn + kFnParmsSize, &ps) || ps != 0) return nullptr;
    return script < 0 || (Rd(fn + kFnScriptNum, &num) && num == script) ? fn : nullptr;
}
// no hint still has a page's name in its shared action (each one's kept text is the action's own again, or it never had one)
const char* HintsSafe(void* footer, int n)
{
    if (g_ht.action < 0) return "the hints' clean-up code was not found";
    void* const box = Ptr(footer, static_cast<size_t>(PropOffset(Ptr(footer, kObjClass), g_ft.n[kFBox])));
    Arr a{};
    if (!box || !Rd(static_cast<uint8_t*>(box) + PropOffset(Ptr(box, kObjClass), g_ft.n[kFSlots]), &a)) return "the footer is not readable";
    for (int i = 0; i < n; ++i) {
        uint8_t* const slot = Ptr(a.data, static_cast<size_t>(i) * 8);
        const int co = slot ? PropOffset(Ptr(slot, kObjClass), g_ft.n[kFContent]) : -1;
        uint8_t* const hint = co >= 0 ? Ptr(slot, static_cast<size_t>(co)) : nullptr;
        if (!hint || !(NameOf(Ptr(hint, kObjClass)) == g_ft.n[kFHint])) return "the footer holds something else than the game's hints (a UI mod?)";
        uint8_t* const action = Ptr(hint, static_cast<size_t>(g_ht.action));
        if (action && Ptr(action, g_ht.text) != Ptr(hint, static_cast<size_t>(g_ht.kept)) && !g_ht.empty(hint + g_ht.kept))
            return "a hint's action still shows a page's own name";
    }
    return nullptr;
}
// game thread, before the shell's own TakeWidget_Private: the number of old hints taken out (0 = as in the game)
int OldHintDrop(void* shell)
{
    if (g_ft.stopped || !FootNames() || HasSlate(shell)) return 0;
    void* footer = nullptr;
    const int n = FootHints(shell, &footer);
    if (n == 0) return 0;
    uint8_t* const clear = n > 0 ? PlainFn(footer, g_ft.n[kFClear], kClearFooterScript) : nullptr;
    const char* const keep = n < 0 ? "the footer is not readable" : HasSlate(footer) ? "the footer has its Slate"
                             : !clear ? "Clear Footer is not the game's own (a UI mod?)"
                             : !PlainFn(shell, g_ft.n[kFRefresh], -1) ? "ForceFooterRefresh is not found" : HintsSafe(footer, n);
    if (keep) {
        ++g_ft.kept, g_ft.why = keep;
        return 0;
    }
    const uint64_t t0 = NowUs();
    alignas(16) uint8_t none[16] = {};
    g.pe(footer, clear, none);
    const int left = FootHints(shell, &footer);
    g_ft.lastMs = (NowUs() - t0) / 1000.0;
    if (left != 0) {  // (cannot happen with the game's function)
        ++g_ft.failed;
        g_ft.stopped = true;
        Log("[menuhints] MenuOldHintDrop: %d hint(s) left after the footer's own clean-up: off for this session", left);
        return 0;
    }
    ++g_ft.drops;
    g_ft.hints += static_cast<uint32_t>(n);
    return n;
}
// after that take: the open filled the footer again, or the shell's own refresh does it now
void OldHintCheck(void* shell)
{
    void* footer = nullptr;
    const int now = FootHints(shell, &footer);
    if (now < 0) ++g_ft.unread;
    if (now != 0) return;
    uint8_t* const refresh = PlainFn(shell, g_ft.n[kFRefresh], -1);
    alignas(16) uint8_t none[16] = {};
    if (refresh) g.pe(shell, refresh, none);
    const int n = FootHints(shell, &footer);
    if (n == 0) {  // the page that opened has no hints
        ++g_ft.bare;
        return;
    }
    ++g_ft.refreshed;
    g_ft.stopped = true;
    Log("[menuhints] MenuOldHintDrop: the open did not fill the menu's button hints, its own refresh did now (%d): off for this session", n);
}

// ---- the TakeWidget_Private detour
bool IsSettingsRoot(void* self)
{
    if (!g.settingsName.valid() && g.fname) g.fname(&g.settingsName, L"WBP_Modern_SettingsMenu_C", 0);  // FNAME_Find
    return g.settingsName.valid() && NameOf(Ptr(self, kObjClass)) == g.settingsName;
}
// MenuPageAhead (menu_pageahead.cpp) reads these two: inside the player menu's push take (the open; its Construct makes
// the page) and the number of pause / settings root takes seen (its G10 / H5). Game thread only.
int g_shellTakeDepth = 0;
void* g_shellNow = nullptr;  // the shell whose push take runs (GT)
// the player menu last seen at a take of its own (the game makes and pushes it once at the title screen, before any opening): MapPageAhead
// reads the menu's own page classes from it before the first opening
void* g_seenShell = nullptr;
int32_t g_seenIndex = -1, g_seenSerial = 0;
void* g_testSeenShell = nullptr;
uint32_t g_settingsEpoch = 0;
std::atomic<bool> g_pageAheadWants{false};
bool IsShell(void* self)
{
    if (!g.namesReady && !MakeNames()) {
        // the shell's name alone (MakeNames needs every name; MenuPageAhead needs only this one)
        if (!g.n[kNShell].valid() && g.fname) g.fname(&g.n[kNShell], kNames[kNShell], 0);
    }
    return g.n[kNShell].valid() && NameOf(Ptr(self, kObjClass)) == g.n[kNShell];
}
void* PrivHook(void* self, void* ret, void* method)
{
    const bool gt = !g.building && IsGt();
    const bool wants = gt && g_pageAheadWants.load(std::memory_order_relaxed);
    const bool shell = wants && IsShell(self);
    if (wants && IsSettingsRoot(self)) ++g_settingsEpoch;
    if (gt && g.held.ctrl && !g.held.handedOut) {
        if (self == g.held.shell) {
            // the push is about to take the held tree: G2 / G3 / G8 / G10 now, else let it go first (the push builds as stock)
            void* const vm = ViewModel(self);
            const int page = MenuPageOf(vm), input = InputTypeOf(self);
            const char* why = vm != g.held.vm ? "view model changed (G8)" : page != g.held.page ? "page changed (G2)"
                            : input != g.held.input ? "input type changed (G3)" : g.held.settingsSeen ? "settings menu opened (G10)" : nullptr;
            if (g_mode.load(std::memory_order_relaxed) >= 2)
                Log("[menuprebuild] push: page %d/%d, input %d/%d, vm %s -> %s", g.held.page, page, g.held.input, input,
                    vm == g.held.vm ? "same" : "other", why ? why : "hand out");
            if (why) Drop(why, 1);
        } else if (!g.held.settingsSeen && IsSettingsRoot(self)) {
            g.held.settingsSeen = true;  // let go at this frame's end (G10)
        }
    }
    if (gt && g_unusedMode.load(std::memory_order_relaxed) && IsShell(self)) UnusedPageDrop(self);  // MenuUnusedPageDrop
    const int oldHints = gt && g_footMode.load(std::memory_order_relaxed) && IsShell(self) ? OldHintDrop(self) : 0;  // MenuOldHintDrop
    void* const shellWas = g_shellNow;
    if (shell) ++g_shellTakeDepth, g_shellNow = self;  // MapPageAhead: the shell's class fingerprint at a map open
    MenuPageAheadBeforeTake(self);  // MapPageSlateAhead: a held root's own Slate pointers back before its take
    void* const r = g.origPrivate(self, ret, method);
    if (oldHints) OldHintCheck(self);  // (inside the open's take still: hints it would make are the open's, as MenuHintAhead counts them)
    if (shell) --g_shellTakeDepth, g_shellNow = shellWas;
    if (shell && WeakOf(self, &g_seenIndex, &g_seenSerial)) g_seenShell = self;
    if (gt && g.held.ctrl && self == g.held.shell) {
        void* slate = nullptr;
        Rd(ret, &slate);
        if (slate == g.held.slate && !g.held.handedOut) {
            g.held.handedOut = true;
            ++g.used;
            if (g_mode.load(std::memory_order_relaxed) >= 2) Log("[menuprebuild] handed out (page %d)", g.held.page);
        }
    }
    // learn at every stock push of the shell; a push of ANOTHER shell object (a new UI after a save load or the main menu)
    // is learnt even while a tree of the old one is held (that tree is let go at the next loading screen)
    // (only with MenuPrebuildLoad on: installed for MenuPageAhead alone, the detour does no getter calls in the open)
    if (gt && ret && g_mode.load(std::memory_order_relaxed) != 0 && (!g.held.ctrl || self != g.held.shell)) Learn(self);
    // MapPageSlateAhead: a held subtree's calls when the open takes it. Not gated on gt / wants: a hand-out inside our own
    // prebuild (g.building) must still get its calls; the callee returns at once unless a set is armed, and checks the thread
    MenuPageAheadAfterTake(self);
    return r;
}

bool BuildSlot(uint8_t* fn, const Pattern& expect, void* hook, uint8_t* slot)
{
    const size_t n = expect.bytes.size();
    if (n < 5 || n > 24 || !MatchesAt(fn, expect)) return false;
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

// MenuOldHintDrop: where a hint keeps its action and that action's own text (nothing patched)
bool MenuOldHintFind(const GameModule& game)
{
    const auto hits = FindAll(game.text, ParsePattern(kHintDestruct));
    if (hits.size() != 1) return false;
    const uint8_t* const p = hits[0];
    HintText t;
    int32_t action2 = 0, kept2 = 0;
    memcpy(&t.action, p + 9, 4), memcpy(&t.kept, p + 34, 4), memcpy(&action2, p + 55, 4), memcpy(&kept2, p + 62, 4);
    t.text = p[69];
    t.empty = reinterpret_cast<TextEmptyFn>(RipTarget(p + 43, 1, 5));
    if (action2 != t.action || kept2 != t.kept || !game.text.Contains(reinterpret_cast<uint8_t*>(t.empty))) return false;
    g_ht = t;
    return true;
}

// discovery on the (mapped) exe: TakeWidget, TakeWidget_Private, MyGCWidget's offset, the input getters; nullptr or why not
const char* MenuPrebuildDiscover(const GameModule& game, uint8_t** take, uint8_t** priv, int* gcOff, uint8_t** getSub, uint8_t** getType)
{
    // the shape has 5 matches in build 19115871 (the other four call other functions): exactly one must call a function that
    // starts as TakeWidget_Private does
    const Pattern tp = ParsePattern(kTakePrivate);
    uint8_t *tw = nullptr, *p = nullptr;
    int n = 0;
    for (uint8_t* hit : FindAll(game.text, ParsePattern(kTakeWidget))) {
        uint8_t* const target = RipTarget(hit + kTakeCallAt, 1, 5);
        if (!game.text.Contains(target) || !MatchesAt(target, tp)) continue;
        ++n;
        tw = hit, p = target;
    }
    if (n != 1) return "UWidget::TakeWidget / TakeWidget_Private";
    const auto c = FindAll(game.text, ParsePattern(kGetCached));
    if (c.size() != 1) return "UWidget::GetCachedWidget";
    int32_t a, b;
    memcpy(&a, c[0] + 9, 4);
    memcpy(&b, c[0] + 29, 4);
    if (a < 0x40 || a > 0x400 || b != a + 8) return "UWidget::MyGCWidget's offset";
    const auto h = FindAll(game.text, ParsePattern(kInputHandler));
    if (h.size() != 1) return "VAltarMenu::OnInputMethodChanged";
    uint8_t* const gs = RipTarget(h[0] + 13, 1, 5);
    uint8_t* const gt = RipTarget(h[0] + 33, 1, 5);
    if (!game.text.Contains(gs) || !game.text.Contains(gt)) return "the input getters";
    *take = tw, *priv = p, *gcOff = a, *getSub = gs, *getType = gt;
    return nullptr;
}

bool InstallMenuPrebuildLoad(bool beforeGameCode, int mode, bool takeOwnedElsewhere)
{
    if (!beforeGameCode) {
        Log("[menuprebuild] MenuPrebuildLoad needs the start-up install and NpcCreationPacing (its frame end): not installed");
        return false;
    }
    if (takeOwnedElsewhere) {
        Log("[menuprebuild] MenuPrebuildLoad: TakeWidget_Private is the lab's MenuBuildProbe's: not installed");
        return false;
    }
    const GameModule& game = Game();
    uint8_t *take = nullptr, *priv = nullptr, *gs = nullptr, *gt = nullptr;
    int gc = -1;
    if (const char* why = MenuPrebuildDiscover(game, &take, &priv, &gc, &gs, &gt)) {
        Log("[menuprebuild] MenuPrebuildLoad: %s not found by its pattern: not installed", why);
        return false;
    }
    g.pe = reinterpret_cast<PeFn>(FindProcessEvent());
    g.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    g.objArray = FindObjectArrayFromDtor();
    if (!g.pe || !g.fname || !g.objArray) {
        Log("[menuprebuild] MenuPrebuildLoad: ProcessEvent %s, FName %s, GUObjectArray %s: not installed", g.pe ? "found" : "NOT found",
            g.fname ? "found" : "NOT found", g.objArray ? "found" : "NOT found");
        return false;
    }
    const Pattern pp = ParsePattern(kTakePrivate);
    uint8_t* const region = AllocNearGame(96);
    if (!region || !BuildSlot(priv, pp, reinterpret_cast<void*>(&PrivHook), region)) {
        Log("[menuprebuild] MenuPrebuildLoad: no trampoline for TakeWidget_Private: not installed");
        return false;
    }
    DWORD old;
    VirtualProtect(region, 96, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, 96);
    const int64_t rel = (region + 64) - (priv + 5);
    if (rel != static_cast<int32_t>(rel)) {
        Log("[menuprebuild] MenuPrebuildLoad: the trampoline is out of jump range: not installed");
        return false;
    }
    g.origPrivate = reinterpret_cast<TakePrivFn>(region);
    g.takeWidget = reinterpret_cast<TakeFn>(take);
    g.getSub = reinterpret_cast<GetSubFn>(gs);
    g.getType = reinterpret_cast<GetTypeFn>(gt);
    g.gcOff = gc;
    if (!MenuOldHintFind(game)) Log("[menuhints] the button hints' clean-up code was not found by its byte pattern: MenuOldHintDrop keeps them as the game does");
    uint8_t code[8];
    memset(code, 0x90, sizeof code);
    code[0] = 0xE9;
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(code + 1, &rel32, 4);
    if (!WriteCode(priv, std::span<const uint8_t>(code, pp.bytes.size()))) return false;
    g.installed = true;
    g_mode.store(mode, std::memory_order_relaxed);
    Log("[menuprebuild] MenuPrebuildLoad %d: TakeWidget_Private exe+0x%llX hooked, TakeWidget exe+0x%llX, MyGCWidget +0x%X", mode,
        static_cast<unsigned long long>(priv - game.base), static_cast<unsigned long long>(take - game.base), gc);
    return true;
}

bool MenuPrebuildOwnsTake() { return g.installed; }
// MenuPageAhead: UWidget::MyGCWidget's offset and the input getters found at this key's install (-1 when not installed). Discovery cannot run
// again once TakeWidget_Private is detoured: its prologue pattern no longer matches (pageaheadm 2026-12-11).
int MenuPrebuildGcOffset(uint8_t** getSub, uint8_t** getType)
{
    if (!g.installed) return -1;
    *getSub = reinterpret_cast<uint8_t*>(g.getSub), *getType = reinterpret_cast<uint8_t*>(g.getType);
    return g.gcOff;
}
int MenuPrebuildShellTakeDepth() { return g_shellTakeDepth; }
void* MenuPrebuildShellNow() { return g_shellNow; }
void* MenuPrebuildShellSeen()
{
    if (g_testSeenShell) return g_testSeenShell;
    // noted before its first weak pointer (serial 0): the same object in the same slot, and still of the menu's class
    const bool live = StillLive(g_seenShell, g_seenIndex, g_seenSerial) || (!g_seenSerial && Ptr(ItemAt(g_seenIndex), 0) == g_seenShell);
    return g_seenShell && live && IsShell(g_seenShell) ? g_seenShell : nullptr;
}
void MenuPrebuildTestShellSeen(void* shell) { g_testSeenShell = shell; }
uint32_t MenuPrebuildSettingsEpoch() { return g_settingsEpoch; }
void MenuPrebuildTestSettingsTake() { ++g_settingsEpoch; }
bool MenuPrebuildHoldsTree() { return g.held.ctrl != nullptr; }
void MenuPrebuildServePageAhead(bool on) { g_pageAheadWants.store(on, std::memory_order_relaxed); }
void* MenuPrebuildTakeFn() { return g.installed ? reinterpret_cast<void*>(g.takeWidget) : nullptr; }

void SetMenuUnusedPageDrop(int mode) { g_unusedMode.store(mode > 0 ? mode : 0, std::memory_order_relaxed); }
void LogMenuUnusedPageStats()
{
    if (!g.installed || g_un.drops + g_un.kept + g_un.failed == g_un.logged) return;
    g_un.logged = g_un.drops + g_un.kept + g_un.failed;
    Log("[menuunused] since start: unused pages taken out %u (in %u opens, last %.2f ms), kept %u (last: %s), failed %u", g_un.pages, g_un.drops,
        g_un.lastMs, g_un.kept, g_un.why, g_un.failed);
}

void SetMenuOldHintDrop(int mode) { g_footMode.store(mode > 0 ? 1 : 0, std::memory_order_relaxed); }
void LogMenuOldHintStats()
{
    const uint32_t sum = g_ft.drops + g_ft.kept + g_ft.failed;
    if (!g.installed || sum == g_ft.logged) return;
    g_ft.logged = sum;
    Log("[menuhints] since start: old button hints taken out before the menu's build %u (in %u opens, last %.2f ms), kept %u (last: %s), "
        "refreshed %u, failed %u, pages without hints %u, unreadable afterwards %u%s",
        g_ft.hints, g_ft.drops, g_ft.lastMs, g_ft.kept, g_ft.why, g_ft.refreshed, g_ft.failed, g_ft.bare, g_ft.unread,
        g_ft.stopped ? "; off for this session" : "");
}

bool MenuPrebuildMapAllowed()
{
    return false;
}
void SetMenuPrebuildMap(int on)
{
    (void)on;  // lab only: the public build never builds the map page (G2 as before)
}
void SetMenuPrebuildLoad(int mode, int capMb)
{
    g_capMb.store(capMb > 0 ? capMb : 32, std::memory_order_relaxed);
    if (g.installed || g_testBuild) g_mode.store(mode, std::memory_order_relaxed);
}

// game thread, NpcCreationPacing's frame end
void MenuPrebuildFrameEnd()
{
    if (!g.installed && !g_testBuild) return;
    if (!IsGt()) return;
    // a handed-out tree: ours is let go once the pool holds it
    if (g.held.ctrl && g.held.handedOut) {
        if (SharedCount(g.held.ctrl) > 1) {
            if (g_testDrop) g.held = Held{};
            else {
                uint8_t* const ctrl = g.held.ctrl;
                g.held = Held{};
                ReleaseShared(ctrl);
            }
        } else {
            g.held.handedOut = false;  // taken but not kept: still ours, never shown; let go at the next loading screen
            Log("[menuprebuild] the held tree was taken but not kept: held until the next loading screen");
        }
    }
    if (g.held.ctrl && !g.held.handedOut && g.held.settingsSeen) Drop("settings menu opened (G10)", 2);
    int32_t named = 0, mode = 0;
    const bool read = g_testFreeze == -2 ? ReadMenuFreeze(&named, &mode) : (mode = g_testFreeze, g_testFreeze >= 0);
    if (!read || mode != 1) {
        g.inLoad = false;
        // the live HUD's layout has Slate in the world: a shell whose layout has none here belongs to an old UI (a save load
        // or the main menu made a new one)
        g.stackOnScreen = g.shell && StillLive(g.layout, g.layoutIndex, g.layoutSerial) && HasSlate(g.layout);
        return;
    }
    bool hooked = false;
    const uint32_t fade = g_testBuild ? g_testFade : FadeToGameCalls(&hooked);
    if (!g.inLoad) {
        g.inLoad = true;
        g.loadFrames = 0;
        g.fadeAtStart = fade;
        g.triedThisLoad = false;
        if (g.held.ctrl) Drop("next loading screen", 0);
    }
    ++g.loadFrames;
    const int m = g_mode.load(std::memory_order_relaxed);
    if (g.triedThisLoad || g.loadFrames < kAfterFrames || g.stopped || m == 0 || g.held.ctrl) return;
    if (fade != g.fadeAtStart) {  // the loading screen has started to end (G9)
        g.triedThisLoad = true;
        return;
    }
    if (!hooked && !g_testBuild) {  // without the fade hook the end of the loading screen cannot be seen (G9)
        g.triedThisLoad = true;
        ++g.skips;
        g.lastSkip = "no fade-to-game hook (G9)";
        if (m >= 2 || g.skips <= 3) Log("[menuprebuild] not built ahead at this loading screen: %s", g.lastSkip);
        return;
    }
    g.triedThisLoad = true;
    const char* why = nullptr;
    if (g_testBuild) why = g_testBuild() ? nullptr : "test";
    else if (!MakeNames()) why = "names not made yet";
    else why = TryBuild();
    if (why) {
        ++g.skips;
        g.lastSkip = why;
        if (m >= 2 || g.skips <= 3) Log("[menuprebuild] not built ahead at this loading screen: %s", why);
    }
}

void LogMenuPrebuildStats()
{
    if (!g.installed) return;
    const uint64_t sum = g.builds + g.used + g.dropsLoad + g.dropsCheck + g.dropsMenu + g.skips;
    if (sum == g.logged) return;
    g.logged = sum;
    Log("[menuprebuild] built %llu, used %llu, let go behind a loading screen %llu, in an open frame (a check) %llu, in a menu "
        "frame (G10) %llu, skipped %llu (last: %s); last build %.2f ms %+.1f MB, last drop %.2f ms%s",
        static_cast<unsigned long long>(g.builds), static_cast<unsigned long long>(g.used), static_cast<unsigned long long>(g.dropsLoad),
        static_cast<unsigned long long>(g.dropsCheck), static_cast<unsigned long long>(g.dropsMenu), static_cast<unsigned long long>(g.skips),
        g.lastSkip, g.lastBuildMs, g.lastMb, g.lastDropMs, g.stopped ? "; off for this session" : "");
}

// ---- self-test: the loading-screen state machine with a fake freeze mode, fade counter, build and drop
namespace {
int g_tBuilds = 0, g_tDrops = 0;
bool TestBuild()
{
    ++g_tBuilds;
    static uint8_t fakeCtrl[16];
    g.held = Held{};
    g.held.slate = fakeCtrl;
    g.held.ctrl = fakeCtrl;
    return true;
}
void TestDrop(const char*) { ++g_tDrops; }
}  // namespace
int MenuPrebuildTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            ++fails;
            Log("[menuprebuild] self-test FAILED: %s", what);
        }
    };
    const State saved = g;
    g = State{};
    g_testBuild = &TestBuild;
    g_testDrop = &TestDrop;
    g_tBuilds = g_tDrops = 0;
    auto frames = [](int freeze, int n) {
        g_testFreeze = freeze;
        for (int i = 0; i < n; ++i) MenuPrebuildFrameEnd();
    };
    SetMenuPrebuildLoad(1, 32);
    frames(0, 10);
    check(g_tBuilds == 0, "no build in the world");
    frames(1, kAfterFrames - 1);
    check(g_tBuilds == 0, "no build before the loading screen's 30th frame");
    frames(1, 1);
    check(g_tBuilds == 1, "one build at the 30th frame");
    frames(1, 50);
    check(g_tBuilds == 1, "one build per loading screen");
    frames(0, 5);
    check(g_tDrops == 0 && g.held.ctrl, "the tree held in the world");
    // hand-out: the pool holds it (shared 2) -> ours let go at the frame end, no drop counted
    g.held.handedOut = true;
    g_testShared = 2;
    frames(0, 1);
    check(!g.held.ctrl && g_tDrops == 0, "let go after the hand-out once the pool holds it");
    g_testShared = -1;
    // next loading screen: builds again; the one after with the fade already moved: no build
    frames(1, kAfterFrames);
    check(g_tBuilds == 2, "built again at the next loading screen");
    frames(0, 3);
    g_testFade = 7;
    frames(1, 1);  // a new loading screen starts: the held (unused) tree let go
    check(g_tDrops == 1 && !g.held.ctrl, "an unused tree let go at the next loading screen's start");
    g_testFade = 8;  // the fade-to-game moved during the loading screen
    frames(1, kAfterFrames + 5);
    check(g_tBuilds == 2, "no build once the loading screen started to end");
    // key off: no build
    frames(0, 2);
    SetMenuPrebuildLoad(0, 32);
    frames(1, kAfterFrames + 2);
    check(g_tBuilds == 2, "no build with the key off");
    g_testFreeze = -2;
    g_testFade = 0;
    g_testBuild = nullptr;
    g_testDrop = nullptr;
    g_mode.store(0);
    g = saved;
    return fails;
}

// ---- self-test of MenuUnusedPageDrop: fake menu, switcher and view model; a fake ProcessEvent
namespace {
struct FakeUi {
    alignas(16) uint8_t shellCls[0x100]{}, shell[0x200]{}, swCls[0x100]{}, sw[0x200]{}, vmCls[0x100]{}, vm[0x100]{};
    alignas(16) uint8_t fSwitcher[0x60]{}, fSlots[0x60]{}, fPage[0x60]{}, fnVm[0x100]{}, fnMenu[0x100]{}, fnRemove[0x100]{};
    void* slots[4]{};
    int there = -1;   // the page GetMenuFromEnum knows (-1 none)
    int calls = 0;    // the clean-up's calls
    bool works = true;
};
FakeUi* g_fu = nullptr;
template <class T> void Put(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }
void FakePe(void* obj, void* fn, void* parms)
{
    auto* const out = static_cast<uint8_t*>(parms);
    if (fn == g_fu->fnVm && obj == g_fu->shell) Put<void*>(out, 0, g_fu->vm);
    else if (fn == g_fu->fnMenu) Put<void*>(out, 8, out[0] == g_fu->there ? g_fu->slots : nullptr);
    else if (fn == g_fu->fnRemove) {
        ++g_fu->calls;
        if (g_fu->works) Put<int32_t>(g_fu->sw, 0x108, 0);
    }
}
}  // namespace
int MenuUnusedPageTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) ++fails, Log("[menuunused] self-test FAILED: %s", what);
    };
    const State saved = g;
    const Unused savedUn = g_un;
    const int savedMode = g_unusedMode.load();
    static FakeUi f;
    f = FakeUi{};
    g_fu = &f;
    g_un = Unused{};
    g_unusedMode.store(1);
    g.pe = &FakePe;
    g.gcOff = 0x180;
    for (uint32_t i = 0; i < kUCount; ++i) g_un.n[i].index = 100 + i;
    g_un.names = true;
    auto prop = [](uint8_t* cls, uint8_t* field, const NameId& n, int32_t off, int32_t size) {
        Put<void*>(cls, kStructProps, field);
        Put(field, kFieldName, n);
        Put(field, kPropOffset, off);
        Put(field, kPropElementSize, size);
    };
    Put<void*>(f.shell, kObjClass, f.shellCls);
    Put<void*>(f.sw, kObjClass, f.swCls);
    Put<void*>(f.vm, kObjClass, f.vmCls);
    prop(f.shellCls, f.fSwitcher, g_un.n[kUSwitcher], 0x100, 8);
    prop(f.swCls, f.fSlots, g_un.n[kUSlots], 0x100, 16);
    prop(f.vmCls, f.fPage, g_un.n[kUMenuPage], 0x80, 1);
    Put<void*>(f.shellCls, kStructChildren, f.fnVm);
    Put<void*>(f.fnVm, kFieldNextObj, f.fnMenu);
    Put<void*>(f.fnMenu, kFieldNextObj, f.fnRemove);
    Put(f.fnVm, kObjName, g_un.n[kUGetVm]);
    Put(f.fnMenu, kObjName, g_un.n[kUGetMenu]);
    Put(f.fnRemove, kObjName, g_un.n[kURemove]);
    Put<uint16_t>(f.fnVm, kFnParmsSize, 8);
    Put<uint16_t>(f.fnMenu, kFnParmsSize, 16);
    Put<void*>(f.shell, 0x100, f.sw);
    Put<void*>(f.sw, 0x100, f.slots);
    auto open = [&](int pages, int page, int there) {
        Put<int32_t>(f.sw, 0x108, pages);
        f.vm[0x80] = static_cast<uint8_t>(page);
        f.there = there;
        f.calls = 0;
        UnusedPageDrop(f.shell);
        return f.calls;
    };
    check(open(0, 0, -1) == 0 && g_un.kept == 0, "the process's first push (an empty switcher): nothing");
    check(open(1, 3, 0) == 1 && g_un.drops == 1 && g_un.pages == 1, "the map asked for, the character page there: taken out");
    check(open(1, 0, 0) == 0 && g_un.kept == 1, "the character page asked for and there: kept");
    Put<uint16_t>(f.fnRemove, kFnParmsSize, 8);
    check(open(1, 3, 0) == 0 && !g_un.stopped, "another function of that name (with arguments): never called");
    Put<uint16_t>(f.fnRemove, kFnParmsSize, 0);
    Put<void*>(f.shellCls, kStructProps, nullptr);
    check(open(1, 3, 0) == 0, "a menu without the page switcher: nothing");
    Put<void*>(f.shellCls, kStructProps, f.fSwitcher);
    alignas(8) uint8_t live[16] = {};
    Put<int32_t>(live, 8, 1);
    Put<void*>(f.shell, 0x188, live);
    check(open(1, 3, 0) == 0, "a menu that has its Slate (already shown): nothing");
    Put<void*>(f.shell, 0x188, nullptr);
    f.works = false;
    check(open(1, 3, 0) == 1 && g_un.stopped && g_un.failed == 1, "pages left behind: off for the session");
    check(open(1, 3, 0) == 0, "and not tried again");
    g = saved;
    g_un = savedUn;
    g_unusedMode.store(savedMode);
    g_fu = nullptr;
    return fails;
}

// ---- self-test of MenuOldHintDrop: fake menu, footer and hint box; a fake ProcessEvent
namespace {
struct FakeFoot {
    alignas(16) uint8_t shellCls[0x100]{}, shell[0x200]{}, footCls[0x100]{}, foot[0x200]{}, boxCls[0x100]{}, box[0x200]{};
    alignas(16) uint8_t fFooter[0x60]{}, fBox[0x60]{}, fSlots[0x60]{}, fnClear[0x100]{}, fnRefresh[0x100]{};
    alignas(16) uint8_t slotCls[0x100]{}, fContent[0x60]{}, slot[0x200]{}, hintCls[0x100]{}, hint[0x200]{}, action[0x80]{};
    void* slots[8]{};  // 7 times the same hint
    int clears = 0, refreshes = 0, hints = 0;  // calls; the hints the shell's refresh gives
    bool works = true;
};
FakeFoot* g_ff = nullptr;
void FakeFootPe(void* obj, void* fn, void*)
{
    if (fn == g_ff->fnClear && obj == g_ff->foot) {
        ++g_ff->clears;
        if (g_ff->works) Put<int32_t>(g_ff->box, 0x108, 0);
    } else if (fn == g_ff->fnRefresh && obj == g_ff->shell) {
        ++g_ff->refreshes;
        Put<int32_t>(g_ff->box, 0x108, g_ff->hints);
    }
}
}  // namespace
int MenuOldHintTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) ++fails, Log("[menuhints] self-test FAILED: %s", what);
    };
    const State saved = g;
    const Foot savedFt = g_ft;
    const HintText savedHt = g_ht;
    static FakeFoot f;
    f = FakeFoot{};
    g_ff = &f;
    g_ft = Foot{};
    g.pe = &FakeFootPe;
    g.gcOff = 0x180;
    for (uint32_t i = 0; i < kFCount; ++i) g_ft.n[i].index = 200 + i;
    g_ft.names = true;
    auto prop = [](uint8_t* cls, uint8_t* field, const NameId& n) {
        Put<void*>(cls, kStructProps, field);
        Put(field, kFieldName, n);
        Put<int32_t>(field, kPropOffset, 0x100);
        Put<int32_t>(field, kPropElementSize, 8);
    };
    prop(f.shellCls, f.fFooter, g_ft.n[kFFooter]);
    prop(f.footCls, f.fBox, g_ft.n[kFBox]);
    prop(f.boxCls, f.fSlots, g_ft.n[kFSlots]);
    Put<void*>(f.shell, kObjClass, f.shellCls), Put<void*>(f.shell, 0x100, f.foot);
    Put<void*>(f.foot, kObjClass, f.footCls), Put<void*>(f.foot, 0x100, f.box);
    Put<void*>(f.box, kObjClass, f.boxCls), Put<void*>(f.box, 0x100, f.slots);
    Put<void*>(f.footCls, kStructChildren, f.fnClear), Put<void*>(f.shellCls, kStructChildren, f.fnRefresh);
    Put(f.fnClear, kObjName, g_ft.n[kFClear]), Put(f.fnRefresh, kObjName, g_ft.n[kFRefresh]);
    Put<int32_t>(f.fnClear, kFnScriptNum, kClearFooterScript);
    prop(f.slotCls, f.fContent, g_ft.n[kFContent]);
    Put<void*>(f.slot, kObjClass, f.slotCls), Put<void*>(f.slot, 0x100, f.hint);
    Put<void*>(f.hint, kObjClass, f.hintCls), Put(f.hintCls, kObjName, g_ft.n[kFHint]);
    for (void*& s : f.slots) s = f.slot;
    g_ht = HintText{0x100, 0x110, 0x30, [](const void* text) { return *static_cast<void* const*>(text) == nullptr; }};
    static uint8_t own, page;  // two texts
    auto open = [&](int hints) {
        Put<int32_t>(f.box, 0x108, hints);
        f.clears = f.refreshes = 0;
        return OldHintDrop(f.shell);
    };
    check(open(0) == 0 && f.clears == 0 && g_ft.kept == 0, "a footer without hints: nothing");
    check(open(7) == 7 && f.clears == 1 && g_ft.drops == 1, "7 old hints: taken out by the footer's own function");
    Put<int32_t>(f.box, 0x108, 7);  // the open filled it
    OldHintCheck(f.shell);
    check(f.refreshes == 0 && !g_ft.stopped, "the open filled the footer: nothing more");
    Put<void*>(f.hint, 0x100, f.action), Put<void*>(f.hint, 0x110, &own), Put<void*>(f.action, 0x30, &own);
    check(open(7) == 7, "hints whose actions have their own text back: taken out");
    Put<void*>(f.action, 0x30, &page);
    check(open(7) == 0 && f.clears == 0 && g_ft.kept == 1, "a hint whose shared action still shows the page's name: as in the game (its Destruct writes it back)");
    Put<void*>(f.hint, 0x110, nullptr);
    check(open(7) == 7, "a hint that kept no text has nothing to write back: taken out");
    Put(f.hintCls, kObjName, NameId{999, 0});
    check(open(7) == 0 && f.clears == 0, "another hint class (a UI mod): as in the game");
    Put(f.hintCls, kObjName, g_ft.n[kFHint]);
    g_ht.action = -1;
    check(open(7) == 0 && f.clears == 0, "the hints' clean-up code not found: as in the game");
    g_ht.action = 0x100;
    g_ft.kept = 0;
    Put<int32_t>(f.fnClear, kFnScriptNum, kClearFooterScript + 1);
    check(open(7) == 0 && f.clears == 0 && g_ft.kept == 1, "a changed Clear Footer (a UI mod): as in the game");
    Put<int32_t>(f.fnClear, kFnScriptNum, kClearFooterScript);
    Put<uint16_t>(f.fnClear, kFnParmsSize, 8);
    check(open(7) == 0 && f.clears == 0, "a Clear Footer with arguments: never called");
    Put<uint16_t>(f.fnClear, kFnParmsSize, 0);
    Put<void*>(f.shellCls, kStructChildren, nullptr);
    check(open(7) == 0 && f.clears == 0, "a menu without its footer refresh: as in the game");
    Put<void*>(f.shellCls, kStructChildren, f.fnRefresh);
    alignas(8) uint8_t live[16] = {};
    Put<int32_t>(live, 8, 1);
    Put<void*>(f.shell, 0x188, live);
    check(open(7) == 0 && f.clears == 0, "a menu that has its Slate (already shown): nothing");
    Put<void*>(f.shell, 0x188, nullptr);
    check(open(7) == 7, "taken out again");
    f.hints = 0;
    OldHintCheck(f.shell);
    check(f.refreshes == 1 && !g_ft.stopped && g_ft.bare == 1 && g_ft.refreshed == 0, "still empty, and the menu's own refresh gives none: a page without hints");
    Put<int32_t>(f.box, 0x108, 65);
    OldHintCheck(f.shell);
    check(g_ft.unread == 1 && !g_ft.stopped, "a footer not readable afterwards: counted");
    f.hints = 5;
    check(open(7) == 7, "and again");
    OldHintCheck(f.shell);
    check(f.refreshes == 1 && g_ft.stopped, "still empty, the menu's own refresh fills it: off for the session");
    check(open(7) == 0 && f.clears == 0, "and not tried again");
    g_ft.stopped = false;
    f.works = false;
    check(open(7) == 0 && g_ft.stopped && g_ft.failed == 1, "hints left behind: off for the session");
    g = saved;
    g_ft = savedFt;
    g_ht = savedHt;
    g_ff = nullptr;
    return fails;
}

}  // namespace opf
