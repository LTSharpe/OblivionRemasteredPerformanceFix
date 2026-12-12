// PersuasionSubtitleFix: the NPC's reaction line drawn twice while the persuasion wheel is open (game bug, issue #57).
//
// What draws the two copies (findings fix57b, gt1130b-57; build 19115871). The old engine's HUDSubtitleMenu decides once
// per frame in HUDSubtitleMenu::Update (exe+0x6767540) whether the HUD subtitle (the line shown when people talk outside a
// conversation) is shown: while a menu is up, only if the dialogue menu (type 0x3F1) exists and its tile is hidden (trait
// 0xFA1 "visible" not 2.0). That is the 2006 hand-off: opening the persuasion wheel (dialogue button 7) hides the dialogue
// tile and creates the persuasion menu (type 0x40A), so the reaction goes to the HUD subtitle, as in 2006, where the
// whole dialogue window was hidden. The Unreal side shows it through ONE view model (VHUDSubtitleViewModel) that two
// widgets are bound to: the HUD layer's subtitle (WBP_ModernHud_Subtitle inside WBP_ModernHud_PrimaryLayout, placed by
// its own bottom-anchored rule, which puts it behind the persuasion screen's name tag) and the remaster's persuasion
// screen's own subtitle (WBP_ModernMenu_Dialog_Subtitle inside WBP_ModernMenu_Persuasion, laid out with the name tag).
// Both show the line: two overlapping copies.
//
// The fix (as decided on 2026-11-30: keep the persuasion screen's line): while the persuasion menu exists and the in-game
// subtitle option (Settings > Interface > Subtitle Visibility, the cvar Altar.Subtitle.Visibility; subtitle_setting.cpp)
// is on, the HUD layer's copy is not shown. The view model drives the widget's blueprint function "Update Subtitle
// Visibility" (its MVVM binding destination; UE 5.3 calls binding destinations through UObject::ProcessEvent ->
// UFunction::Invoke -> UFunction::Func). Func of that one UFunction (normally UObject::ProcessInternal, the script VM entry
// shared by all blueprint functions) is set to ours: for an instance inside WBP_ModernHud_PrimaryLayout, while the
// persuasion menu exists and the option is on, a "show" is passed as "hide"; then the original ProcessInternal runs the
// function as before. Blueprint-to-blueprint calls never read Func (UObject::CallFunction runs the script directly), so
// only the view model's calls (and other ProcessEvent callers) meet the check. The persuasion screen's copy, the view
// model, the old engine and its queue and timers are untouched. The UFunction is found by name on the game thread in
// slices from start-up (NpcCreationPacing's frame hook; without it the key installs nothing) and checked each time a
// persuasion menu opens.
// With the option off the game already hides both copies (the view model's visibility ANDs the cvar; stock arm of the
// sub57build matrix): the key does nothing then. (Until 2.0.0 the key read the old engine's Oblivion.ini bool
// bDialogueSubtitles instead of the option, and with that bool at 0 hid the reaction even with subtitles on: our bug,
// issue #57 reopened, findings sub57.)
// Barter, training, repair and spell menus also hide the dialogue tile; they are not touched (the persuasion test). The
// persuasion menu is found with the old engine's menu look-up (the one HUDSubtitleMenu::Update's gate calls; that gate is
// located and checked, not changed). Option not known -> the key stays the game's behaviour.
#include "common.h"

#include <atomic>

namespace opf {
namespace {

// HUDSubtitleMenu::Update's gate (build 19115871: exe+0x67675F9; read only: it gives the menu look-up and proves it):
//   B9 F1 03 00 00        mov ecx,3F1h                    (DialogMenu)
//   E8 [menuTile]         call GetMenuTile                -> rbx = the dialogue tile
//   48 8B D8 48 85 C0 74 08 48 8B C8 E8 ?? (tile -> menu)
//   E8 ??                 call IsMenuMode
//   33 F6 4C 8D 6E FF 84 C0 74 ??
//   48 85 DB 0F 84 [hide]  no dialogue tile -> hide
//   BA A1 0F 00 00 48 8B CB
//   E8 [getFloat]         call Tile::GetFloat(tile, 0xFA1)
//   0F 2E 05 [two]        ucomiss xmm0,[2.0]
//   7A ?? 0F 84 [hide]    visible -> hide
constexpr const char* kGate =
    "B9 F1 03 00 00 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 08 48 8B C8 E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 33 F6 4C 8D 6E FF "
    "84 C0 74 ?? 48 85 DB 0F 84 ?? ?? ?? ?? BA A1 0F 00 00 48 8B CB E8 ?? ?? ?? ?? 0F 2E 05 ?? ?? ?? ?? 7A ?? "
    "0F 84 ?? ?? ?? ??";
constexpr size_t kGateMenuTile = 5, kGateHide1 = 44, kGateCall = 58, kGateTwo = 63, kGateHide2 = 72;
// The hide branch: movss xmm2,[1.0]; mov edx,0FA1h; mov rcx,[r14+50h]; call Tile::SetFloat
constexpr const char* kHide = "F3 0F 10 15 ?? ?? ?? ?? BA A1 0F 00 00 49 8B 4E 50 E8";
// GetMenuTile(type): lea eax,[rcx-3E9h]; cmp eax,32h; ja
constexpr const char* kMenuTile = "8D 81 17 FC FF FF 83 F8 32 77";

constexpr uint32_t kPersuasionMenu = 0x40A;

// UE 5.3 layouts (checked on the 11-23 horsecam dump, as StuckEffectLookFix and WeaponCameraStateFix use them):
// UObjectBase InternalIndex +0x0C, ClassPrivate +0x10, NamePrivate +0x18, OuterPrivate +0x20; UStruct Children +0x48,
// ChildProperties +0x50; UField Next +0x28; FField Next +0x18, NamePrivate +0x20; FProperty ElementSize +0x34,
// PropertyFlags +0x38, Offset_Internal +0x44; FBoolProperty FieldMask +0x73; UFunction FunctionFlags +0xB0, NumParms +0xB4,
// ParmsSize +0xB6, Func +0xD8; FFrame Node +0x10, Locals +0x28; GUObjectArray chunks +0x10, NumElements +0x24,
// FUObjectItem 24 bytes {Object, Flags, ClusterRootIndex, SerialNumber}.
constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructChildren = 0x48, kStructProps = 0x50, kFieldNextObj = 0x28;
constexpr size_t kFieldNext = 0x18, kFieldName = 0x20, kPropElementSize = 0x34, kPropFlags = 0x38, kPropOffset = 0x44;
constexpr size_t kBoolFieldMask = 0x73;
constexpr size_t kFnFlags = 0xB0, kFnNumParms = 0xB4, kFnParmsSize = 0xB6, kFnFunc = 0xD8;
constexpr size_t kFrameNode = 0x10, kFrameLocals = 0x28;
constexpr size_t kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kItemSerial = 16;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // EInternalObjectFlags Garbage, Unreachable, PendingKill
constexpr uint32_t kFuncNative = 0x400;
constexpr uint64_t kCpfParm = 0x80;
constexpr int32_t kMaxObjects = 8 * 1024 * 1024;

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using MenuTileFn = void* (*)(uint32_t type);
using NativeFn = void (*)(void* context, uint8_t* stack, void* result);

enum { kNVisFn, kNSubClass, kNLayoutClass, kNParam, kNSibling, kNCount };
constexpr const wchar_t* kNames[kNCount] = {L"Update Subtitle Visibility", L"WBP_ModernHud_Subtitle_C",
                                            L"WBP_ModernHud_PrimaryLayout_C", L"InVisibility", L"ShowHide"};

// Installed state
bool g_installed = false;
MenuTileFn g_menuTile = nullptr;
std::atomic<bool> g_enabled{true};

// The widget function (game thread only, except the reads in the override, which also runs on the game thread)
FNameFn g_fname = nullptr;
uint8_t* g_objArray = nullptr;
Section g_text{};             // where ProcessInternal must be (the game's code)
NameId g_n[kNCount]{};
bool g_namesReady = false;
uint8_t* g_func = nullptr;    // UFunction "Update Subtitle Visibility" whose Func is ours
int32_t g_funcIndex = -1, g_funcSerial = 0;
std::atomic<NativeFn> g_processInternal{nullptr};  // its Func before (UObject::ProcessInternal)
uint32_t g_paramOffset = 0;   // InVisibility in the frame's locals
bool g_wasOpen = false;
uint32_t g_resolveFails = 0;
bool g_widgetPart = false;    // NpcCreationPacing's frame hook is there (set at install; the self-test switches it)
// The walk over GUObjectArray that finds the function: sliced, at most kSlice items per game-thread frame, started as soon as
// the names exist (the HUD blueprint is loaded), long before a persuasion wheel can open.
constexpr int32_t kSliceDefault = 8192;
constexpr uint32_t kMaxWalks = 3;            // per session (a failed walk is retried only after the array grew, or at an opening)
constexpr int32_t kRegrow = 4096;            // objects added since the last failed walk before another one
constexpr uint32_t kNameTryEvery = 16;       // frames between name look-ups while the names do not exist yet
constexpr int kMaxCandidates = 4;
int32_t g_slice = kSliceDefault;
bool g_walking = false;
int32_t g_cursor = 0, g_walkNum = 0, g_lastWalkNum = 0;
uint32_t g_walks = 0, g_walkFrames = 0, g_frameCount = 0;
bool g_retryAtOpening = false;
uint64_t g_walkMaxUs = 0, g_walkSumUs = 0;
struct Candidate {
    uint8_t* obj;
    int32_t index, serial;
};
Candidate g_cand[kMaxCandidates]{};
int g_candN = 0;

std::atomic<uint64_t> g_hudHidden{0};    // HUD-layer shows passed as hidden during persuasion (option on)
std::atomic<uint64_t> g_resolves{0};     // UFunction found and set
uint64_t g_hudLogged = 0;

bool Fail(const char* why)
{
    Log("[persub] %s: PersuasionSubtitleFix not installed", why);
    return false;
}

template <class T> bool Rd(const void* p, T* v)
{
    if (!p) return false;
    __try {
        memcpy(v, p, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
uint8_t* Ptr(const uint8_t* p, size_t off)
{
    uint8_t* v = nullptr;
    return p && Rd(p + off, &v) ? v : nullptr;
}
NameId NameOf(const uint8_t* obj)
{
    NameId n;
    if (obj) Rd(obj + kObjName, &n);
    return n;
}

uint64_t NowUs()
{
    static const uint64_t freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return static_cast<uint64_t>(f.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return QpcToMicroseconds(static_cast<uint64_t>(c.QuadPart), freq);
}

bool PersuasionOpen() { return g_menuTile && g_menuTile(kPersuasionMenu) != nullptr; }

// The instance is the HUD layer's (its widget tree's outer is a WBP_ModernHud_PrimaryLayout_C)
bool IsHudLayer(const uint8_t* widget)
{
    const uint8_t* const tree = Ptr(widget, kObjOuter);
    const uint8_t* const layout = Ptr(tree, kObjOuter);
    const uint8_t* const cls = Ptr(layout, kObjClass);
    return cls && NameOf(cls) == g_n[kNLayoutClass];
}

// Func of "Update Subtitle Visibility" (game thread, inside ProcessEvent): a show of the HUD layer's copy becomes a hide
// while the persuasion menu exists and the subtitle option is on; then the function runs as before.
void WidgetVisibility(void* context, uint8_t* stack, void* result)
{
    const NativeFn original = g_processInternal.load(std::memory_order_relaxed);
    if (g_enabled.load(std::memory_order_relaxed)) {
        const uint8_t* const node = Ptr(stack, kFrameNode);
        uint8_t* const locals = Ptr(stack, kFrameLocals);
        uint8_t show = 0;
        if (node && node == g_func && locals && Rd(locals + g_paramOffset, &show) && show && PersuasionOpen() &&
            SubtitleOptionOn() == 1 && IsHudLayer(static_cast<const uint8_t*>(context))) {
            locals[g_paramOffset] = 0;
            g_hudHidden.fetch_add(1, std::memory_order_relaxed);
        }
    }
    original(context, stack, result);
}

bool MakeNames()
{
    if (g_namesReady) return true;
    if (!g_fname) return false;
    for (int i = 0; i < kNCount; ++i) {
        if (!g_n[i].valid()) g_fname(&g_n[i], kNames[i], 0);  // FNAME_Find: 0 while the blueprint is not loaded
        if (!g_n[i].valid()) return false;
    }
    g_namesReady = true;
    return true;
}

bool ItemOf(int32_t index, uint8_t** obj, int32_t* flags, int32_t* serial)
{
    int32_t num = 0;
    uint8_t* const* chunks = nullptr;
    if (!g_objArray || index < 0 || !Rd(g_objArray + kArrayNum, &num) || !Rd(g_objArray + kArrayChunks, &chunks) ||
        index >= num || !chunks)
        return false;
    uint8_t* chunk = nullptr;
    if (!Rd(chunks + (index >> 16), &chunk) || !chunk) return false;
    const uint8_t* item = chunk + kItemSize * (index & 0xFFFF);
    return Rd(item, obj) && Rd(item + kItemFlags, flags) && Rd(item + kItemSerial, serial);
}

// The set UFunction is still that object and still ours
bool StillOurs()
{
    if (!g_func) return false;
    uint8_t* o = nullptr;
    int32_t flags = 0, serial = 0;
    if (!ItemOf(g_funcIndex, &o, &flags, &serial) || o != g_func || (flags & kItemDead) || serial != g_funcSerial) return false;
    return Ptr(g_func, kFnFunc) == reinterpret_cast<uint8_t*>(&WidgetVisibility);
}

// The function's shape: a blueprint function (not native) with one parameter, the native-sized bool InVisibility;
// returns its offset in the frame, or -1
int32_t ParamOffset(const uint8_t* fn)
{
    uint32_t flags = 0;
    uint8_t parms = 0;
    uint16_t size = 0;
    if (!Rd(fn + kFnFlags, &flags) || !Rd(fn + kFnNumParms, &parms) || !Rd(fn + kFnParmsSize, &size)) return -1;
    if ((flags & kFuncNative) || parms != 1 || size != 1) return -1;
    const uint8_t* const p = Ptr(fn, kStructProps);
    NameId n;
    int32_t es = 0, off = -1;
    uint64_t pf = 0;
    uint8_t mask = 0;
    if (!p || !Rd(p + kFieldName, &n) || !(n == g_n[kNParam]) || !Rd(p + kPropElementSize, &es) || !Rd(p + kPropFlags, &pf) ||
        !Rd(p + kPropOffset, &off) || !Rd(p + kBoolFieldMask, &mask))
        return -1;
    if (es != 1 || !(pf & kCpfParm) || off != 0 || mask != 0xFF) return -1;
    return off;
}

// One slice of the walk: items [from, to) with plain reads inside one __try (no helper calls per item); candidates are
// objects named "Update Subtitle Visibility" whose outer is named "WBP_ModernHud_Subtitle_C" and that are not being
// destroyed. false = a read faulted (the walk is given up).
bool ScanSlice(int32_t from, int32_t to)
{
    const NameId want = g_n[kNVisFn], outerWant = g_n[kNSubClass];
    __try {
        uint8_t* const* const chunks = *reinterpret_cast<uint8_t* const* const*>(g_objArray + kArrayChunks);
        const uint8_t* chunk = nullptr;
        int32_t chunkIndex = -1;
        for (int32_t i = from; i < to; ++i) {
            if ((i >> 16) != chunkIndex) {
                chunkIndex = i >> 16;
                chunk = chunks[chunkIndex];
            }
            if (!chunk) continue;
            const uint8_t* const item = chunk + kItemSize * (i & 0xFFFF);
            const uint8_t* const o = *reinterpret_cast<uint8_t* const*>(item);
            if (!o) continue;
            const NameId n = *reinterpret_cast<const NameId*>(o + kObjName);
            if (!(n == want)) continue;
            const uint8_t* const outer = *reinterpret_cast<uint8_t* const*>(o + kObjOuter);
            if (!outer || !(*reinterpret_cast<const NameId*>(outer + kObjName) == outerWant)) continue;
            if (*reinterpret_cast<const int32_t*>(item + kItemFlags) & kItemDead) continue;
            if (g_candN < kMaxCandidates)
                g_cand[g_candN] = {const_cast<uint8_t*>(o), i, *reinterpret_cast<const int32_t*>(item + kItemSerial)};
            ++g_candN;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void LogResolveFail(const char* fmt, int a, const void* b = nullptr, const void* c = nullptr)
{
    if (++g_resolveFails > 2) return;
    Log(fmt, a, b, c);
}

// The walk is done: exactly one candidate of the right shape -> its Func is set (game thread)
bool FinishWalk()
{
    if (g_candN != 1) {
        LogResolveFail("[persub] %d objects \"Update Subtitle Visibility\" in WBP_ModernHud_Subtitle_C (expected 1): the HUD "
                       "copy stays",
                       g_candN);
        return false;
    }
    uint8_t* const found = g_cand[0].obj;
    const int32_t off = ParamOffset(found);
    uint8_t* const func = Ptr(found, kFnFunc);
    // the sibling ShowHide (same class) must run the same script entry: Func is ProcessInternal, not a native function
    uint8_t* siblingFunc = nullptr;
    for (const uint8_t* f = Ptr(Ptr(found, kObjOuter), kStructChildren); f; f = Ptr(f, kFieldNextObj))
        if (NameOf(f) == g_n[kNSibling]) siblingFunc = Ptr(f, kFnFunc);
    const uint8_t* const mine = reinterpret_cast<uint8_t*>(&WidgetVisibility);
    const bool alreadyOurs = func == mine && g_processInternal.load() && siblingFunc == reinterpret_cast<uint8_t*>(g_processInternal.load());
    if (off < 0 || !func || (!alreadyOurs && (func != siblingFunc || !g_text.Contains(func)))) {
        LogResolveFail("[persub] \"Update Subtitle Visibility\" has another shape (parameter %d, Func %p, ShowHide's %p): the HUD "
                       "copy stays",
                       off, func, siblingFunc);
        return false;
    }
    if (!alreadyOurs) {
        g_processInternal = reinterpret_cast<NativeFn>(func);
        g_paramOffset = static_cast<uint32_t>(off);
        g_func = found;  // before the swap: the override compares the frame's function with it
        void* expected = func;
        void* const prev = InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(found + kFnFunc),
                                                             const_cast<uint8_t*>(mine), expected);
        if (prev != expected) {
            g_func = nullptr;
            LogResolveFail("[persub] \"Update Subtitle Visibility\"'s Func changed while it was set: not set", 0);
            return false;
        }
    }
    g_func = found;
    g_funcIndex = g_cand[0].index;
    g_funcSerial = g_cand[0].serial;
    g_paramOffset = static_cast<uint32_t>(off);
    g_resolves.fetch_add(1, std::memory_order_relaxed);
    Log("[persub] %ls.%ls (object %d) runs through the fix (ProcessInternal exe+0x%llX); walk %u: %d objects in %u frames, "
        "longest slice %llu us, total %llu us",
        kNames[kNSubClass], kNames[kNVisFn], g_funcIndex,
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(g_processInternal.load()) - Game().base), g_walks,
        g_walkNum, g_walkFrames, static_cast<unsigned long long>(g_walkMaxUs), static_cast<unsigned long long>(g_walkSumUs));
    return true;
}

// May a (new) walk start now?
bool WalkAllowed(int32_t num)
{
    if (g_walks >= kMaxWalks) return false;
    if (g_walks == 0) return true;
    if (g_retryAtOpening) return true;           // a persuasion menu opened while the function is not ours
    return num - g_lastWalkNum >= kRegrow;       // the last walk failed: only after the array grew
}

// Once per game-thread frame: start the walk when the names exist, advance it by one slice, finish it
void WalkStep()
{
    if (!g_walking) {
        if (g_func && StillOurs()) return;
        if (!g_namesReady && (g_frameCount++ % kNameTryEvery) != 0) return;
        if (!MakeNames()) return;
        int32_t num = 0;
        if (!Rd(g_objArray + kArrayNum, &num) || num <= 0 || num > kMaxObjects || !WalkAllowed(num)) return;
        g_walking = true;
        g_retryAtOpening = false;
        g_cursor = 0;
        g_walkNum = num;
        g_candN = 0;
        g_walkFrames = 0;
        g_walkMaxUs = g_walkSumUs = 0;
        ++g_walks;
    }
    const uint64_t t0 = NowUs();
    const int32_t to = g_cursor + g_slice < g_walkNum ? g_cursor + g_slice : g_walkNum;
    const bool ok = ScanSlice(g_cursor, to);
    const uint64_t us = NowUs() - t0;
    g_walkSumUs += us;
    if (us > g_walkMaxUs) g_walkMaxUs = us;
    ++g_walkFrames;
    g_cursor = to;
    if (!ok) {
        g_walking = false;
        g_lastWalkNum = g_walkNum;
        LogResolveFail("[persub] a read failed during the object walk (at %d): the HUD copy stays", to);
        return;
    }
    if (g_cursor < g_walkNum) return;
    g_walking = false;
    g_lastWalkNum = g_walkNum;
    FinishWalk();
}

}  // namespace

bool PersuasionSubtitleDiscover(const GameModule& game, PersuasionSubtitleInfo* out)
{
    const auto gates = FindAll(game.text, ParsePattern(kGate));
    if (gates.size() != 1) {
        Log("[persub] HUD subtitle gate not found (%zu matches; changed by an update or by another mod)", gates.size());
        return false;
    }
    uint8_t* const at = gates[0];
    uint8_t* const site = at + kGateCall;
    uint8_t* const hide = RipTarget(at + kGateHide1, 2, 6);
    uint8_t* const menuTile = RipTarget(at + kGateMenuTile, 1, 5);
    uint8_t* const getFloat = RipTarget(site, 1, 5);
    const float* const two = reinterpret_cast<const float*>(RipTarget(at + kGateTwo, 3, 7));
    if (RipTarget(at + kGateHide2, 2, 6) != hide || !game.text.Contains(hide) || !MatchesAt(hide, ParsePattern(kHide))) {
        Log("[persub] the gate's hide branch differs");
        return false;
    }
    const float* const one = reinterpret_cast<const float*>(RipTarget(hide, 4, 8));
    if (!game.rdata.Contains(two) || !game.rdata.Contains(one) || *two != 2.0f || *one != 1.0f) {
        Log("[persub] the gate's visible / hidden constants differ");
        return false;
    }
    if (!game.text.Contains(menuTile) || !MatchesAt(menuTile, ParsePattern(kMenuTile)) || !game.text.Contains(getFloat)) {
        Log("[persub] the gate's menu look-up or tile read differs");
        return false;
    }
    // The gate must be the one that sends Show_Subtitle_Handler (lea r9,[name] within the next 0x200 bytes).
    bool handler = false;
    for (uint8_t* p = site; p < site + 0x200 && !handler; ++p)
        if (p[0] == 0x4C && p[1] == 0x8D && p[2] == 0x0D) {
            const char* s = reinterpret_cast<const char*>(RipTarget(p, 3, 7));
            handler = game.rdata.Contains(s) && game.rdata.Contains(s + 21) && memcmp(s, "Show_Subtitle_Handler", 22) == 0;
        }
    if (!handler) {
        Log("[persub] the gate is not followed by Show_Subtitle_Handler");
        return false;
    }
    const uint8_t* slot = nullptr;
    if (!DiscoverSubtitleOption(game, &slot, nullptr)) return false;
    out->gate = at;
    out->menuTile = menuTile;
    out->hide = hide;
    out->optionSlot = slot;
    out->widgetHook = reinterpret_cast<void*>(&WidgetVisibility);
    return true;
}

bool ApplyPersuasionSubtitleFix(bool widgetPart)
{
    const GameModule& game = Game();
    if (g_installed) {
        Log("[persub] already installed");
        return true;
    }
    PersuasionSubtitleInfo d{};
    if (!PersuasionSubtitleDiscover(game, &d)) return Fail("code not found");
    if (!widgetPart) return Fail("NpcCreationPacing's frame hook is not installed");
    if (!FindSubtitleOption()) return Fail("the Subtitle Visibility option not found");
    uint8_t* const fname = FindFNameCtor();
    uint8_t* const array = FindObjectArrayFromDtor();
    if (!fname || !array) return Fail(!fname ? "FName's constructor not found" : "GUObjectArray not found");
    g_menuTile = reinterpret_cast<MenuTileFn>(d.menuTile);
    g_fname = reinterpret_cast<FNameFn>(fname);
    g_objArray = array;
    g_text = game.text;
    g_widgetPart = true;
    g_installed = true;
    Log("[persub] persuasion menu look-up exe+0x%llX (HUD subtitle gate exe+0x%llX): fix installed; the HUD layer's "
        "\"Update Subtitle Visibility\" is looked for in slices once the HUD is loaded (nothing is written in the game's code)",
        static_cast<unsigned long long>(d.menuTile - game.base), static_cast<unsigned long long>(d.gate - game.base));
    return true;
}

void PersuasionSubtitleFrameEnd()
{
    if (!g_installed || !g_widgetPart || !g_enabled.load(std::memory_order_relaxed)) return;
    const bool open = PersuasionOpen();
    if (open && !g_wasOpen && !g_walking && !(g_func && StillOurs())) g_retryAtOpening = true;  // (re)found by the next walk
    g_wasOpen = open;
    WalkStep();
}

void SetPersuasionSubtitleFixEnabled(bool enabled)
{
    if (!g_installed) return;
    if (g_enabled.exchange(enabled) != enabled) Log("[persub] PersuasionSubtitleFix %s", enabled ? "on" : "off");
}

void LogPersuasionSubtitleFixStats()
{
    const uint64_t hud = g_hudHidden.load();
    if (!g_installed || hud == g_hudLogged) return;
    Log("[persub] persuasion: %llu HUD-layer shows kept hidden (the persuasion screen shows the line)",
        static_cast<unsigned long long>(hud));
    g_hudLogged = hud;
}

bool PersuasionSubtitleFixState(PersuasionSubtitleInfo* out, uint64_t* hudHidden)
{
    if (!g_installed) return false;
    out->menuTile = reinterpret_cast<uint8_t*>(g_menuTile);
    out->widgetHook = reinterpret_cast<void*>(&WidgetVisibility);
    out->widgetFunc = g_func;
    if (hudHidden) *hudHidden = g_hudHidden.load();
    return true;
}

void PersuasionSubtitleTestSetup(void* fakeMenuTile, void* fakeFName, uint8_t* fakeArray, const void* textBegin,
                                 const void* textEnd)
{
    static MenuTileFn realTile = nullptr;
    static FNameFn realFName = nullptr;
    static uint8_t* realArray = nullptr;
    static Section realText{};
    static bool saved = false;
    if (fakeMenuTile) {
        if (!saved) {
            realTile = g_menuTile;
            realFName = g_fname;
            realArray = g_objArray;
            realText = g_text;
            saved = true;
        }
        g_menuTile = reinterpret_cast<MenuTileFn>(fakeMenuTile);
        g_fname = reinterpret_cast<FNameFn>(fakeFName);
        g_objArray = fakeArray;
        g_text.begin = static_cast<uint8_t*>(const_cast<void*>(textBegin));
        g_text.end = static_cast<uint8_t*>(const_cast<void*>(textEnd));
    } else if (saved) {
        g_menuTile = realTile;
        g_fname = realFName;
        g_objArray = realArray;
        g_text = realText;
        saved = false;
    }
    for (auto& n : g_n) n = NameId{};
    g_namesReady = false;
    g_func = nullptr;
    g_funcIndex = -1;
    g_funcSerial = 0;
    g_processInternal = nullptr;
    g_wasOpen = false;
    g_resolveFails = 0;
    g_walking = false;
    g_cursor = g_walkNum = g_lastWalkNum = 0;
    g_walks = g_walkFrames = g_frameCount = 0;
    g_retryAtOpening = false;
    g_candN = 0;
    g_slice = kSliceDefault;
    g_hudHidden = 0;
    g_resolves = 0;
}

void PersuasionSubtitleTestSlice(int32_t items, bool widgetPart)
{
    g_slice = items > 0 ? items : kSliceDefault;
    g_widgetPart = widgetPart;
}

bool PersuasionSubtitleWalkState(uint32_t* walks, uint32_t* frames, bool* walking)
{
    if (walks) *walks = g_walks;
    if (frames) *frames = g_walkFrames;
    if (walking) *walking = g_walking;
    return g_func != nullptr;
}

}  // namespace opf
