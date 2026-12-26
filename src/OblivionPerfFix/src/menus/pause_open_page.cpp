// PauseOpenPageFirst (worker pauseopen 2026-12-23; S-051 / S-071, pause menu open): Esc opens the player menu on System at once, instead of
// building the Character page first, which nobody sees.
//
// What happens (build 19115871). The pause key opens the player menu like any other: the old engine's open block (in its interface
// update, exe+0x65D74D0) picks the statistics tab for it, updates all player pages (call exe+0x65D9779), and inside that the statistics
// menu posts Display_Stats_Menu_Handler (exe+0x6798930; handler exe+0x47298E0): the view model VPlayerMenuViewModel gets page 0
// (SetCurrentPage exe+0x492D130, called at exe+0x47296CA) and the menu is shown, so its script builds the Character page with the skill
// list. Right after it the block posts Show_Pause_Menu (exe+0x48C3830) or, for the help key, Show_Help_Menu (exe+0x48C36F0), whose handler
// sets page 6 (System) or 5 (Help): the page just built is put aside and the wanted one is built, all in one frame (about 75 ms at 4K).
//
// The fix: the same two sets with the same values, the second one before the menu is shown. From the page itself (System) on it is the order of
// every other opening, whose page is set before the show.
//  - What the block will post after the call is worked out in front of it from the same inputs in the same order (PauseOpenRule): the
//    statistics tab and the help key's bit -> 5; else the pause action pressed (the game's own question, exe+0x673EA30, which only
//    compares) -> 6; anything else: nothing.
//  - That note travels with the post: every post of the statistics menu's show writes it (its first call, exe+0x679894B), so an old one
//    cannot be left over.
//  - When the old engine's last tab was another one, the block refreshes the statistics menu first (call exe+0x65D9590), and that posts a
//    show too, before the call above. So the note is made there as well, but only when the block's own tests for going on (exe+0x65D95C2 to
//    0x65D9660) hold, asked in its order; in the states in which it would not go on, no pause page would follow.
//  - Then the show is posted twice in one opening: the game asks for "shown already" only in the tile, not in the post. The second one's page
//    0 changes nothing in the game's order (the page is 0 already); after ours it would turn the visible menu to Character and
//    build that page after all. So while an early page waits for its pause or help message, that one set is left out.
//  - Inventory, magic and map each close the whole menu when their hide message meets page 5 or 6, and do nothing at page 0. They post
//    one, right after the statistics show, only if their "shown" flag is still set. So the early page is used only when all three
//    flags are 0; where the flag is, is read from the code of each menu's own hide function. The refresh hides all three itself (exe+0x656BA80)
//    and so clears the flags: a flag seen in front of it still counts at the call after it.
//  - UI mods: only the game's own menu shell (WBP_ModernMenu_Player_C, told by its class fingerprint) is opened this way; any
//    other class: the game's order, one log line. The fingerprint covers sizes, properties and script lengths of the shell only: a mod
//    that changes just its layout or values, or replaces one page's class, is opened early too. The shell is looked up as the show itself does it (exe+0x470F320): in the UI subsystem's
//    WidgetsMap, by native class and name. What it finds there is the live menu object, not a class.
// The page setter of the pause and help handlers is watched: the early page must be followed by it. If it is not within two frames (it
// cannot be, as far as the code reads), the page is put back, the miss is logged and the key stays out for the session.
// Nothing of ours is written to the game's objects; all page sets go through the game's setter. Live: 0 = the game's order.
// Lab: 2 = every second opening runs the game's order and the end states are compared.
#include "common.h"

#include <atomic>

namespace opf {
namespace {

// The open block's on-show refreshes (exe+0x65D9588), the first for the statistics tab 3EBh
constexpr char kRefresh[] = "81 FF EB 03 00 00 75 07 E8 ?? ?? ?? ?? EB ?? 81 FF EA 03 00 00 75 07 E8";
constexpr size_t kRefreshCall = 8;
// Its tests for going on (exe+0x65D95C2): action 0Fh or a tab; [player+848h] == 0; player vtable +360h(0) == 0; the top menu is the
// interface's own (a call with the menus and 0); the menu mode [r14+10h] == 1; the menu stack [r14+178h] empty; the player's cell
// (vtable +2D8h) not null; a flag; the pause menu not closing (a call)
constexpr char kGoesOn[] =
    "BA 0F 00 00 00 44 8D 42 F2 49 8B CF E8 ?? ?? ?? ?? 85 C0 75 08 85 FF 0F 84 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 80 B9 48 08 00 00 00 0F 85 ?? ?? ?? ?? "
    "48 8B 01 33 D2 FF 90 60 03 00 00 84 C0 0F 85 ?? ?? ?? ?? 33 D2 49 8B CE E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 41 80 7E 10 01 0F 85 ?? ?? ?? ?? "
    "49 8D B6 78 01 00 00 83 3E 00 0F 85 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 90 D8 02 00 00 48 85 C0 0F 84 ?? ?? ?? ?? 80 3D ?? ?? ?? ?? 00 "
    "0F 85 ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 0F 85";
constexpr size_t kGoAsk = 12, kGoPlayer = 29, kGoTop = 73, kGoPlayer2 = 113, kGoFlag = 138, kGoPause = 151;
constexpr size_t kModeAt = 0x10, kStackAt = 0x178, kBusyAt = 0x848, kBusySlot = 0x360 / 8, kCellSlot = 0x2D8 / 8;
constexpr char kTop[] = "48 89 5C 24 08 57 48 83 EC 20 4C 8B D1 48 8B FA 33 C9 44 8B C9";  // exe+0x65DC580: compares two menus, writes nothing
constexpr char kPause[] = "40 53 48 83 EC 30 B9 F5 03 00 00 E8";                         // exe+0x6727D50: the pause menu's "closing" byte
// Its update of all player pages (exe+0x65D9774): mov byte [r14+10h],3; call; test edi,edi; jne (also MapIconBuildOnce's call)
constexpr char kAll[] = "41 C6 46 10 03 E8 ?? ?? ?? ?? 85 FF 75";
constexpr size_t kAllCall = 5;
constexpr char kAllFn[] = "48 83 EC 38 B2 01 33 C9 E8";  // exe+0x656C200: takes no arguments (sets its own first)
// What it posts after that (exe+0x65D97B2): tab 3EBh; bit 1 of [r15+A0h]: Show_Help_Menu; else action 1Dh pressed: Show_Pause_Menu
constexpr char kRule[] =
    "81 FF EB 03 00 00 0F 85 ?? ?? ?? ?? 41 8B 87 A0 00 00 00 D1 E8 A8 01 74 30 8B 1D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B C8 48 8D 05 ?? ?? ?? ?? "
    "48 89 44 24 20 4C 8D 0D ?? ?? ?? ?? 44 8B C3 33 D2 E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? BA 1D 00 00 00 44 8D 42 E4 49 8B CF E8 ?? ?? ?? ?? 85 C0 "
    "0F 84 ?? ?? ?? ?? 8B 1D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B C8 48 8D 05";
constexpr size_t kRuleHelp = 39, kRuleAsk = 85, kRulePause = 112;
constexpr size_t kHelpKeyAt = 0xA0;
constexpr char kAsk[] = "40 53 55 56 41 57 48 83 EC 28 45 8B F8 48 8B F1 83 FA 1D";  // exe+0x673EA30 (keys, action, how)
// A menu's tile by its number (exe+0x66F1F80) and the menu of a tile (exe+0x66F1F30)
constexpr char kTileById[] = "8D 81 17 FC FF FF 83 F8 32 77 1D 0F B7 05 ?? ?? ?? ?? 81 C1 17 FC FF FF 3B C1 76 0C 48 8B 05 ?? ?? ?? ?? 48 8B 04 C8 C3 33 C0 C3";
constexpr char kMenuOf[] =
    "40 53 48 83 EC 20 48 8B D9 48 85 C9 74 17 66 90 48 8B 43 20 48 85 C0 74 11 48 83 78 20 00 74 05 48 8B D8 EB EB 48 85 DB 74 1D 48 8B 13 48 8B CB "
    "FF 52 18 3D 89 03 00 00 75 0D 48 8B 83 88 00 00 00";
// A menu's hide (its vtable slot +B0h): close the tile; cmp byte [menu+shown],0; je; mov byte [menu+shown],0; post
constexpr char kHide[] = "40 57 48 83 EC 30 48 8B F9 E8 ?? ?? ?? ?? 80 BF ?? ?? ?? ?? 00 74 ?? C6 87 ?? ?? ?? ?? 00 48 89 5C 24 40";
constexpr size_t kHideSlot = 0xB0 / 8, kHideFlag = 16, kHideFlag2 = 25;
constexpr uint32_t kOthers[] = {0x3EA, 0x3FE, 0x3FF};  // inventory, magic, map
// The statistics menu's show post (exe+0x6798930): its first call, then the handler and the show byte 1 in the command it makes
constexpr char kPost[] = "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 30 4C 8B F1 E8 ?? ?? ?? ?? 8B 2D ?? ?? ?? ?? 49 8B 7E 10";
constexpr size_t kPostCall = 27, kPostCommand = 0x9B;
constexpr char kPostShow[] = "48 8D 05 ?? ?? ?? ?? 48 89 43 18 C6 43 20 01";
// The menu's show / hide (exe+0x47296C2): its SetCurrentPage, then IsVisible; the statistics handler passes page 0 (exe+0x4729949)
constexpr char kShow[] = "0F B6 54 24 70 48 8B C8 E8 ?? ?? ?? ?? 48 8D 4C 24 20 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 84 C0 0F 85";
constexpr size_t kShowSet = 8, kShowVisible = 26, kShowPage = 0x65;  // +65h: the hide's first GetCurrentPage
constexpr char kPush[] = "4C 8B C5 40 0F B6 D6 48 8B CF E8 ?? ?? ?? ?? 40 0F B6 D6 48 8B CF E8";  // ... then the show itself: rdi the subsystem, rbp the menu's name
constexpr size_t kPushAt = 0x27, kPushCall = 10;
// ... which makes the look-up key (exe+0x470F332): the menu's native class (a StaticClass function, exe+0x466DB10) and the name
constexpr char kKey[] = "48 8B F1 E8 ?? ?? ?? ?? 4C 8B C3 48 89 44 24 60 48 8D 54 24 60 48 8D 4C 24 20 E8";
constexpr size_t kKeyNative = 3;
// ... and finds the menu object (exe+0x470F3AA): WidgetsMap at [subsystem+90h], a TMap<FWidgetContext, UUserWidget*> with 20h bytes per entry:
// the key {native class +0, name +8}, the object at +10h. Then it asks whether the object is of the native class (exe+0x1090C90, which
// reads the object's class at [object+10h]).
constexpr char kEntry[] =
    "48 8D 8E ?? ?? ?? ?? 41 33 D0 4C 8D 44 24 20 E8 ?? ?? ?? ?? 83 F8 FF 0F 84 ?? ?? ?? ?? 33 FF 48 63 D8 48 C1 E3 05 48 03 9E ?? ?? ?? ?? 48 8D 5B 10 "
    "48 0F 44 DF 48 85 DB 0F 84 ?? ?? ?? ?? 48 39 3B 74 ?? E8 ?? ?? ?? ?? 48 8B D0 48 8B CB E8";
constexpr size_t kEntryOff = 3, kEntryOff2 = 41, kEntryNative = 67, kEntryIsA = 78;
constexpr char kNative[] = "4C 8B DC 48 83 EC 78 48 8B 05 ?? ?? ?? ?? 48 85 C0 0F 85";  // the StaticClass function: gives back its variable once that is set
constexpr size_t kNativeVar = 7;
constexpr char kIsA[] = "48 8B 01 48 85 C0 74 ?? 48 8B 40 10 48 85 C0 74 ?? 48 85 D2";
constexpr char kStats[] = "C6 44 24 20 00 4C 8D 05 ?? ?? ?? ?? 40 0F B6 D7 48 8B CB E8";
constexpr size_t kStatsCall = 19;
constexpr char kGetter[] = "0F B6 81 ?? ?? ?? ?? C3";  // IsVisible exe+0x4921900, GetCurrentPage exe+0x491C880
constexpr char kSetter[] = "48 89 74 24 10 57 48 83 EC 30 0F B6 FA 48 8B F1 38 91 ?? ?? ?? ?? 74";  // exe+0x492D130
constexpr size_t kSetterPage = 18;
// The pause and the help handler's own set
constexpr char kPauseSet[] = "B2 06 48 8B C8 E8 ?? ?? ?? ?? C6 83 E2 00 00 00 01", kHelpSet[] = "B2 05 48 8B C8 E8 ?? ?? ?? ?? C6 83 E2 00 00 00 01";
constexpr size_t kPageSetCall = 5;

constexpr size_t kMapNum = 0x08, kMapStride = 0x20, kMapNative = 0x00, kMapName = 0x08, kMapWidget = 0x10;
constexpr size_t kObjClass = 0x10;  // UObject: its class
constexpr uint64_t kShellPrint = 0xBCD7EB0EA821AFAAull;  // WBP_ModernMenu_Player_C of build 19115871 without mods (as in map_open_split.cpp)
// GUObjectArray, as the other files here use it
constexpr size_t kObjIndex = 0x0C, kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kItemSerial = 16;
constexpr int32_t kChunkItems = 64 * 1024, kItemDead = (1 << 21) | (1 << 28) | (1 << 29);
constexpr int kWaitFrames = 2;

using VoidFn = void (*)();
using ShowFn = uint64_t (*)(void* menu);
using SetFn = void (*)(uint8_t* viewModel, uint8_t page);
using TopFn = bool (*)(const uint8_t* menus, void* menu);
using BoolFn = bool (*)();
using AskFn = int (*)(const uint8_t* keys, int action, int how);
using TileFn = void* (*)(uint32_t id);
using MenuFn = const uint8_t* (*)(void* tile);
using BusyFn = bool (*)(void* player, int);
using CellFn = void* (*)(void* player);

struct {
    VoidFn refresh;
    ShowFn show;
    SetFn set;
} g_game;
std::atomic<VoidFn> g_all{nullptr};  // what the "all pages" call reaches after ours: the game's function or MapIconBuildOnce's hook
uint8_t* g_mem = nullptr;            // +0 the refresh's stub, +32 the "all pages" call's, +64 the page set's, +96 / +112 jumps to PostHook / PauseHook
constexpr size_t kMem = 128;
PauseOpenPageSites g_sites;
uint8_t* g_objArray = nullptr;
std::atomic<int> g_mode{1};
std::atomic<bool> g_out{false};  // an early page was not followed: out for the session
uint64_t g_print = kShellPrint;
int g_asked = 0;             // old-engine thread, inside the two calls: the page the block will post after them (0 = none)
bool g_marked = false;       // old-engine thread: a menu was marked shown (or not readable) in front of the refresh, which clears the mark
std::atomic<int> g_note{0};  // with the last statistics show posted
// game thread: the early page that waits for its pause or help message
struct {
    uint8_t* vm;
    int page, frames;
    int32_t index, serial;
} g_wait{};
std::atomic<uint64_t> g_c[kPopCounts]{};
uint64_t g_logged = 0;
uint32_t g_lines = 0;
void Count(int c) { g_c[c].fetch_add(1, std::memory_order_relaxed); }

// ---- old-engine thread ----
const Pattern& HideShape()
{
    static const Pattern p = ParsePattern(kHide);
    return p;
}
// The three other menus' "shown" flags: 0 all off, 1 one is on, -1 not readable (a menu whose hide is not the game's)
int OthersShown()
{
    const Pattern& shape = HideShape();
    __try {
        for (const uint32_t id : kOthers) {
            void* const tile = reinterpret_cast<TileFn>(g_sites.tileById)(id);
            const uint8_t* const menu = tile ? reinterpret_cast<MenuFn>(g_sites.menuOf)(tile) : nullptr;
            if (!menu) continue;  // not made yet: the game asks it for nothing either
            const uint8_t* const hide = (*reinterpret_cast<const uint8_t* const* const*>(menu))[kHideSlot];
            uint32_t at = 0, at2 = 0;
            if (!MatchesAt(hide, shape)) return -1;
            memcpy(&at, hide + kHideFlag, 4), memcpy(&at2, hide + kHideFlag2, 4);
            if (at != at2 || at < 0x20 || at > 0x1000) return -1;
            if (menu[at]) return 1;
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// Will the open block go on after its refresh? Its own tests in its own order, so each is only asked in a state in which the block asks it
// as well. [player+848h], the busy question and the flag were 0 a moment ago (the block asks them before the refresh too); asked again as it does.
bool GoesOn(const uint8_t* menus)
{
    uint8_t* const player = *g_sites.player;
    if (!player || player[kBusyAt] || (*reinterpret_cast<const BusyFn* const*>(player))[kBusySlot](player, 0)) return false;
    if (!reinterpret_cast<TopFn>(g_sites.top)(menus, nullptr)) return false;
    if (menus[kModeAt] != 1 || *reinterpret_cast<const uint32_t*>(menus + kStackAt) != 0) return false;
    if (!(*reinterpret_cast<const CellFn* const*>(player))[kCellSlot](player)) return false;
    return !*g_sites.flag && !reinterpret_cast<BoolFn>(g_sites.pause)();
}

int NoteFor(const uint8_t* keys, uint32_t tab)
{
    if (g_mode.load(std::memory_order_relaxed) == 0 || g_out.load(std::memory_order_relaxed)) return 0;
    if (tab != kPauseOpenTab) return 0;
    uint32_t help = 0;
    memcpy(&help, keys + kHelpKeyAt, 4);
    const int page = PauseOpenRule(tab, help, (help >> 1 & 1) || reinterpret_cast<AskFn>(g_sites.ask)(keys, 0x1D, 1) != 0);
    if (!page) return 0;
    const int shown = OthersShown();
    if (shown) return Count(shown > 0 ? kPopShown : kPopFlagUnread), 0;
    return page;
}

// the refresh of the statistics tab (another tab was the last one): r15 = the keys, r14 = the menus
void RefreshHook(const uint8_t* keys, const uint8_t* menus)
{
    if (g_mode.load(std::memory_order_relaxed) != 0) {
        g_marked = OthersShown() != 0;  // whether or not the block will go on: the refresh posts that menu's hide either way
        if (GoesOn(menus)) g_asked = NoteFor(keys, kPauseOpenTab);
        else Count(kPopNotGoing);
    }
    g_game.refresh();
    g_asked = 0;
}
// the update of all player pages; edi = the tab
void AllHook(const uint8_t* keys, [[maybe_unused]] const uint8_t* menus, uint32_t tab)
{
    g_asked = g_marked ? 0 : NoteFor(keys, tab);  // marked: refused and counted at the refresh; one note for both shows
    g_marked = false;
    g_all.load(std::memory_order_relaxed)();
    g_asked = 0;
}
// the statistics menu's show post, from anywhere: every one writes the note
uint64_t PostHook(void* menu)
{
    g_note.store(g_asked, std::memory_order_release);
    return g_game.show(menu);
}

// ---- game thread ----
template <class T> bool Rd(const void* p, T* v)
{
    __try {
        memcpy(v, p, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool Identity(const uint8_t* o, int32_t* index, int32_t* serial)  // the object's place in GUObjectArray; false: not (any more) a live object
{
    const uint8_t* const* chunks = nullptr;
    const uint8_t *chunk = nullptr, *there = nullptr;
    int32_t num = 0, i = -1, flags = 0;
    if (!g_objArray || !Rd(o + kObjIndex, &i) || !Rd(g_objArray + kArrayNum, &num) || i < 0 || i >= num || !Rd(g_objArray + kArrayChunks, &chunks) || !chunks ||
        !Rd(chunks + i / kChunkItems, &chunk) || !chunk)
        return false;
    const uint8_t* const item = chunk + kItemSize * (i % kChunkItems);
    if (!Rd(item, &there) || there != o || !Rd(item + kItemFlags, &flags) || (flags & kItemDead) || !Rd(item + kItemSerial, serial)) return false;
    *index = i;
    return true;
}
// The class of the menu object the subsystem will show under this name; null when it is not told unambiguously (*why). The game finds the object by
// both parts of the key, so both are compared here: another menu may have the same name under another native class, and a freed entry
// still holds its old name (its first 8 bytes, the class, are the free list's numbers by then).
// The native class is read where the game's own StaticClass function keeps it; the show has called that a moment ago.
const uint8_t* ShellClass(const uint8_t* subsystem, const uint64_t* name, const char** why)
{
    const uint8_t *data = nullptr, *native = nullptr, *widget = nullptr, *cls = nullptr;
    int32_t num = 0, index = -1, serial = 0;
    uint64_t want = 0;
    if (!Rd(subsystem + g_sites.widgetsOff, &data) || !Rd(subsystem + g_sites.widgetsOff + kMapNum, &num) || !Rd(name, &want) || !Rd(g_sites.nativeClass, &native) || !data ||
        !native || num <= 0 || num > 256)
        return *why = "the list is empty or not readable", nullptr;
    int found = 0;
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* const entry = data + kMapStride * i;
        const uint8_t* k = nullptr;
        uint64_t n = 0;
        if (!Rd(entry + kMapNative, &k) || k != native || !Rd(entry + kMapName, &n) || n != want) continue;
        if (++found > 1 || !Rd(entry + kMapWidget, &widget)) return *why = "more than one entry, or not readable", nullptr;
    }
    if (!widget) return *why = found ? "the entry is empty" : "no entry", nullptr;
    // The list keeps its objects alive, so this only refuses one the game is just throwing away
    if (g_objArray && !Identity(widget, &index, &serial)) return *why = "the object is not a live one", nullptr;
    if (!Rd(widget + kObjClass, &cls) || !cls) return *why = "the object has no class", nullptr;
    return cls;
}
bool Visible(const uint8_t* vm) { return vm[g_sites.visibleOff] != 0; }
uint8_t Page(const uint8_t* vm) { return vm[g_sites.pageOff]; }

void Lost(const char* why, bool putBack)
{
    int32_t index = -1, serial = 0;
    const bool alive = Identity(g_wait.vm, &index, &serial) && index == g_wait.index && serial == g_wait.serial;
    const bool back = putBack && alive && Visible(g_wait.vm) && Page(g_wait.vm) == g_wait.page;
    Log("[pausepage] page %d set early was not followed by its menu message: %s; %s; PauseOpenPageFirst out until the game is started again", g_wait.page, why,
        back ? "page 0 set again" : "nothing to put back");
    uint8_t* const vm = g_wait.vm;
    g_wait = {};
    Count(kPopLost);
    g_out.store(true, std::memory_order_relaxed);
    if (back) g_game.set(vm, 0);
}

// SetCurrentPage in the menu's show: vm, the page passed in, the subsystem and the menu's name
void SetHook(uint8_t* vm, uint8_t page, [[maybe_unused]] uint8_t* subsystem, const uint64_t* name)
{
    if (page != 0 || !vm) return g_game.set(vm, page);  // inventory (1): not the statistics menu's
    const int asked = g_note.exchange(0, std::memory_order_acquire);
    if (g_wait.page) {
        if (vm == g_wait.vm && Visible(vm) && Page(vm) == g_wait.page) return Count(kPopLeftOut);  // the second show of the same opening
        Lost("the menu was shown again, or closed, before it", false);
    }
    g_game.set(vm, 0);
    if (!asked) return;
    const int mode = g_mode.load(std::memory_order_relaxed);
    if (mode == 0 || g_out.load(std::memory_order_relaxed)) return;
    if (Visible(vm)) return Count(kPopVisible);
    const char* why = "";
    const uint8_t* const cls = ShellClass(subsystem, name, &why);
    if (!cls) {
        if (g_c[kPopNoClass].fetch_add(1, std::memory_order_relaxed) == 0) Log("[pausepage] the player menu was not found in the game's list of menus (%s): the pause menu opens in the game's order", why);
        return;
    }
    if (const uint64_t print = MenuClassPrint(cls); print != g_print) {
        if (g_c[kPopOtherClass].fetch_add(1, std::memory_order_relaxed) == 0)
            Log("[pausepage] the player menu is not the game's own (class fingerprint %016llX): the pause menu opens in the game's order", static_cast<unsigned long long>(print));
        return;
    }
    g_wait = {vm, asked, 0, -1, 0};
    Identity(vm, &g_wait.index, &g_wait.serial);
    g_game.set(vm, static_cast<uint8_t>(asked));
    const uint64_t n = g_c[kPopEarly].fetch_add(1, std::memory_order_relaxed) + 1;
    const uint32_t most = 5;
    if (g_lines < most) ++g_lines, Log("[pausepage] the menu opens on page %d at once, the Character page is not built first (#%llu)", asked, static_cast<unsigned long long>(n));
}

// SetCurrentPage in the pause menu's and the help menu's message
void PauseHook(uint8_t* vm, uint8_t page)
{
    if (!g_wait.page) Count(kPopGame);
    else if (vm == g_wait.vm && page == g_wait.page) g_wait = {}, Count(kPopFollowed);
    else Lost("the message came for another page", false);
    g_game.set(vm, page);
}

bool Fail(const char* why)
{
    Log("[pausepage] %s: PauseOpenPageFirst not installed", why);
    return false;
}
uint8_t* Only(const GameModule& game, const char* pattern)
{
    const auto hits = FindAll(game.text, ParsePattern(pattern));
    return hits.size() == 1 ? hits[0] : nullptr;
}
bool Calls(const uint8_t* fn, const uint8_t* to, size_t span)  // a short wrapper that calls or jumps to `to`
{
    for (size_t i = 0; i + 5 <= span; ++i)
        if ((fn[i] == 0xE8 || fn[i] == 0xE9) && RipTarget(fn + i, 1, 5) == to) return true;
    return false;
}

}  // namespace

int PauseOpenRule(uint32_t tab, uint32_t helpKey, bool pausePressed)
{
    if (tab != kPauseOpenTab) return 0;  // another tab, or none ("last tab")
    if (helpKey >> 1 & 1) return 5;
    return pausePressed ? 6 : 0;
}

const char* PauseOpenPageDiscover(const GameModule& game, PauseOpenPageSites* out)
{
    *out = {};
    uint8_t* const refresh = Only(game, kRefresh);
    uint8_t* const goes = Only(game, kGoesOn);
    uint8_t* const all = Only(game, kAll);
    uint8_t* const rule = Only(game, kRule);
    if (!refresh) return "the open block's refresh of the statistics menu";
    if (!goes) return "the open block's tests for going on";
    if (!all) return "the open block's update of all pages";
    if (!rule) return "the open block's pause and help messages";
    const uint8_t* const block = PrimaryFunction(game, refresh);
    if (!block || PrimaryFunction(game, goes) != block || PrimaryFunction(game, all) != block || PrimaryFunction(game, rule) != block ||
        !(refresh < goes && goes < all && all < rule))
        return "the open block (its parts are not in one function in this order)";
    out->refresh = refresh + kRefreshCall;
    out->all = all + kAllCall;
    out->allFn = RipTarget(out->all, 1, 5);
    if (game.text.Contains(out->allFn) && !MatchesAt(out->allFn, ParsePattern(kAllFn))) return "the update of all pages";
    out->ask = RipTarget(rule + kRuleAsk, 1, 5);
    if (!game.text.Contains(out->ask) || !MatchesAt(out->ask, ParsePattern(kAsk)) || RipTarget(goes + kGoAsk, 1, 5) != out->ask) return "the open block's question for a key";
    uint8_t* const player = RipTarget(goes + kGoPlayer, 3, 7);
    out->top = RipTarget(goes + kGoTop, 1, 5);
    out->flag = RipTarget(goes + kGoFlag, 2, 7);
    out->pause = RipTarget(goes + kGoPause, 1, 5);
    if (!game.data.Contains(player) || RipTarget(goes + kGoPlayer2, 3, 7) != player || !game.data.Contains(out->flag)) return "the open block's player and flag";
    if (!game.text.Contains(out->top) || !MatchesAt(out->top, ParsePattern(kTop)) || !game.text.Contains(out->pause) || !MatchesAt(out->pause, ParsePattern(kPause)))
        return "the open block's menu questions";
    out->player = reinterpret_cast<uint8_t**>(player);
    out->tileById = Only(game, kTileById);
    out->menuOf = Only(game, kMenuOf);
    if (!out->tileById || !out->menuOf) return "the old engine's menu look-up";
    uint8_t* const show = Only(game, kShow);
    uint8_t* const showFn = show ? PrimaryFunction(game, show) : nullptr;
    if (!showFn || !MatchesAt(show + kPushAt, ParsePattern(kPush))) return "the player menu's show";
    out->show = show + kShowSet;
    out->set = RipTarget(out->show, 1, 5);
    const uint8_t* const visible = RipTarget(show + kShowVisible, 1, 5);
    const uint8_t* const getter = RipTarget(show + kShowPage, 1, 5);
    const Pattern get = ParsePattern(kGetter);
    if (!game.text.Contains(out->set) || !MatchesAt(out->set, ParsePattern(kSetter)) || !game.text.Contains(visible) || !MatchesAt(visible, get) || !game.text.Contains(getter) ||
        !MatchesAt(getter, get))
        return "the player menu's page setter";
    int32_t got = 0;
    memcpy(&out->pageOff, out->set + kSetterPage, 4), memcpy(&out->visibleOff, visible + 3, 4), memcpy(&got, getter + 3, 4);
    if (got != out->pageOff || out->pageOff < 0x30 || out->pageOff > 0x1000 || out->visibleOff < 0x30 || out->visibleOff > 0x1000) return "the player menu's page and visibility";
    const uint8_t* const push = RipTarget(show + kPushAt + kPushCall, 1, 5);
    const Pattern keyShape = ParsePattern(kKey), entryShape = ParsePattern(kEntry);
    const uint8_t *key = nullptr, *entry = nullptr;
    int keys = 0, entries = 0;
    if (game.text.Contains(push))
        for (size_t i = 0; i < 0x100; ++i) {
            if (MatchesAt(push + i, keyShape)) key = push + i, ++keys;
            if (MatchesAt(push + i, entryShape)) entry = push + i, ++entries;
        }
    if (keys != 1 || entries != 1) return "the player menu's look-up in the list of menus";
    const uint8_t* const native = RipTarget(key + kKeyNative, 1, 5);
    const uint8_t* const isA = RipTarget(entry + kEntryIsA, 1, 5);
    int32_t again = 0;
    memcpy(&out->widgetsOff, entry + kEntryOff, 4), memcpy(&again, entry + kEntryOff2, 4);
    if (again != out->widgetsOff || out->widgetsOff < 0x30 || out->widgetsOff > 0x1000) return "the list of menus";
    if (RipTarget(entry + kEntryNative, 1, 5) != native || !game.text.Contains(native) || !MatchesAt(native, ParsePattern(kNative)) || !game.text.Contains(isA) ||
        !MatchesAt(isA, ParsePattern(kIsA)))
        return "the player menu's native class";
    uint8_t* const nativeVar = RipTarget(native + kNativeVar, 3, 7);
    if (!game.data.Contains(nativeVar)) return "the player menu's native class (its variable)";
    out->nativeClass = reinterpret_cast<uint8_t**>(nativeVar);
    uint8_t* const stats = Only(game, kStats);
    if (!stats || RipTarget(stats + kStatsCall, 1, 5) != showFn) return "the statistics menu's message";
    out->handler = PrimaryFunction(game, stats);
    out->handlerCall = stats + kStatsCall;
    uint8_t* const post = Only(game, kPost);
    if (!post || !MatchesAt(post + kPostCommand, ParsePattern(kPostShow)) || !out->handler || RipTarget(post + kPostCommand, 3, 7) != out->handler)
        return "the statistics menu's show post";
    out->post = post + kPostCall;
    uint8_t* const pause = Only(game, kPauseSet);
    uint8_t* const help = Only(game, kHelpSet);
    if (!pause || !help || RipTarget(pause + kPageSetCall, 1, 5) != out->set || RipTarget(help + kPageSetCall, 1, 5) != out->set) return "the pause and help menus' page";
    const uint8_t* const pausePost = RipTarget(rule + kRulePause, 3, 7);
    const uint8_t* const helpPost = RipTarget(rule + kRuleHelp, 3, 7);
    if (!game.text.Contains(pausePost) || !game.text.Contains(helpPost) || !Calls(pausePost, PrimaryFunction(game, pause), 0x80) || !Calls(helpPost, PrimaryFunction(game, help), 0x80))
        return "the pause and help menus' messages";
    out->pauseSet = pause + kPageSetCall;
    out->helpSet = help + kPageSetCall;
    return nullptr;
}

bool InstallPauseOpenPageFirst(bool beforeGameCode)
{
    if (g_mem) return true;
    if (!beforeGameCode) return Fail("start-up only (loaded late here)");
    const GameModule& game = Game();
    PauseOpenPageSites s;
    if (const char* const why = PauseOpenPageDiscover(game, &s)) {
        Log("[pausepage] %s not found by its pattern (changed by an update or by another mod)", why);
        return Fail("code not found");
    }
    uint8_t* const mem = AllocNearGame(kMem);
    if (!mem) return Fail("no memory near the game's code");
    memset(mem, 0xCC, kMem);
    const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    const auto stub = [&](size_t at, std::initializer_list<uint8_t> regs, void* hook) {
        size_t n = at;
        for (const uint8_t b : regs) mem[n++] = b;
        memcpy(mem + n, jmp, sizeof jmp), memcpy(mem + n + sizeof jmp, &hook, 8);
    };
    stub(0, {0x49, 0x8B, 0xCF, 0x49, 0x8B, 0xD6}, reinterpret_cast<void*>(&RefreshHook));                  // mov rcx,r15; mov rdx,r14
    stub(32, {0x49, 0x8B, 0xCF, 0x49, 0x8B, 0xD6, 0x44, 0x8B, 0xC7}, reinterpret_cast<void*>(&AllHook));   // ...; mov r8d,edi
    stub(64, {0x4C, 0x8B, 0xC7, 0x4C, 0x8B, 0xCD}, reinterpret_cast<void*>(&SetHook));                     // mov r8,rdi; mov r9,rbp
    stub(96, {}, reinterpret_cast<void*>(&PostHook));
    stub(112, {}, reinterpret_cast<void*>(&PauseHook));
    constexpr int kSites = 6;
    uint8_t* const site[kSites] = {s.pauseSet, s.helpSet, s.show, s.post, s.all, s.refresh};  // the first note can only come once all are in
    const uint8_t* const to[kSites] = {mem + 112, mem + 112, mem + 64, mem + 96, mem + 32, mem};
    uint8_t code[kSites][5], was[kSites][5];
    bool ok = true;
    for (int i = 0; i < kSites; ++i) {
        const int64_t d = to[i] - (site[i] + 5);
        const int32_t r = static_cast<int32_t>(d);
        code[i][0] = 0xE8;
        memcpy(code[i] + 1, &r, 4);
        ok = ok && d == r && site[i][0] == 0xE8;
    }
    DWORD old;
    if (!ok || !VirtualProtect(mem, kMem, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return Fail("stubs");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, kMem);
    g_game = {reinterpret_cast<VoidFn>(RipTarget(s.refresh, 1, 5)), reinterpret_cast<ShowFn>(RipTarget(s.post, 1, 5)), reinterpret_cast<SetFn>(s.set)};
    g_all.store(reinterpret_cast<VoidFn>(s.allFn));
    g_sites = s;
    g_objArray = FindObjectArrayFromDtor();
    for (int i = 0; i < kSites; ++i) {
        memcpy(was[i], site[i], 5);
        if (WriteCode(site[i], code[i])) continue;
        for (int j = 0; j < i; ++j) WriteCode(site[j], was[j]);
        FreeOwnCode(mem);  // start-up: nothing runs it
        return Fail("could not write a call site (another mod's hook there?)");
    }
    g_mem = mem;
    const auto rva = [&](const uint8_t* p) { return static_cast<unsigned long long>(p - game.base); };
    Log("[pausepage] installed: statistics refresh exe+0x%llX, all pages exe+0x%llX (%s), show post exe+0x%llX, page set exe+0x%llX, pause / help page exe+0x%llX / 0x%llX, SetCurrentPage exe+0x%llX (page +0x%X, visible +0x%X)%s",
        rva(s.refresh), rva(s.all), game.text.Contains(s.allFn) ? "the game's" : "behind another hook", rva(s.post), rva(s.show), rva(s.pauseSet), rva(s.helpSet), rva(s.set), s.pageOff, s.visibleOff,
        g_objArray ? "" : "; the object list was not found: a missed page would not be put back");
    return true;
}

// MapIconBuildOnce patches the same "all pages" call. Ours stays the outer one, since it needs the open block's registers: installed
// second, it finds ours there, looks behind it, and hands its hook over instead of writing the call.
uint8_t* PauseOpenPageBehind(uint8_t* target) { return g_mem && target == g_mem + 32 ? reinterpret_cast<uint8_t*>(g_all.load()) : target; }
void PauseOpenPageChain(void* hook) { g_all.store(reinterpret_cast<VoidFn>(hook)); }

// game thread, at the end of every frame
void PauseOpenPageFrameEnd()
{
    if (!g_mem) return;
    if (g_wait.page && ++g_wait.frames > kWaitFrames) Lost("two frames passed", true);
}

void SetPauseOpenPageFirst(int mode)
{
    if (mode > 1) mode = 1;
    if (g_mem && g_mode.exchange(mode) != mode) Log("[pausepage] PauseOpenPageFirst %d", mode);
}

void LogPauseOpenPageFirstStats()
{
    uint64_t c[kPopCounts], sum = 0;
    for (int i = 0; i < kPopCounts; ++i) sum += c[i] = g_c[i].load();
    if (!g_mem || sum == g_logged) return;
    g_logged = sum;
    const auto n = [&](int i) { return static_cast<unsigned long long>(c[i]); };
    Log("[pausepage] pause and help menu: page set early %llu, followed %llu, did not follow %llu; a second show's page left out %llu; opened in the game's order %llu; early page refused: "
        "the game would not go on %llu, another menu still marked shown %llu, its mark not readable %llu, menu already open %llu, menu class not known %llu, not the game's own %llu%s",
        n(kPopEarly), n(kPopFollowed), n(kPopLost), n(kPopLeftOut), n(kPopGame), n(kPopNotGoing), n(kPopShown), n(kPopFlagUnread), n(kPopVisible), n(kPopNoClass), n(kPopOtherClass),
        g_out.load() ? "; out for this session" : "");
}

bool PauseOpenPageInfoNow(PauseOpenPageInfo* out)
{
    if (!g_mem) return false;
    *out = {g_mem, g_sites, {}, g_wait.page, g_out.load(), reinterpret_cast<uint8_t*>(g_all.load())};
    for (int i = 0; i < kPopCounts; ++i) out->c[i] = g_c[i].load();
    return true;
}
void PauseOpenPageTestSet(uint64_t print, uint8_t* objArray, bool backIn)
{
    if (print) g_print = print;
    g_objArray = objArray;
    if (backIn) g_out.store(false);
}
void PauseOpenPageTestReset()  // the self-test put the game's bytes back
{
    if (g_mem) FreeOwnCode(g_mem);
    g_mem = nullptr;
    g_wait = {};
    g_note = 0;
    g_marked = false;
    g_out = false;
    g_print = kShellPrint;
}

}  // namespace opf
