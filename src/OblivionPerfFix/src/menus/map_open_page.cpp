// MapOpenPageFirst (worker maptouch 2026-12-16; S-051 map open): the map screen is told that it shows the map before it is built, as the
// game itself does on most openings.
//
// What happens (build 19115871). The map, the local map and the quest log are one page of the player menu with one view model,
// VMapMenuViewModel: CurrentPage (+0xE0: 0 local map, 1 world map, 3 quest log) and the last map page (+0x238). It keeps its values
// while the menu is closed. The old engine's open block (exe+0x65D74D0) posts Set_Map_Page (exe+0x6563550, exe+0x4733C70) before the
// player menu is shown when the last tab of the old menu was the map's. After any tab of its own (character, inventory, magic), and at
// the session's first opening, its on-show refresh (exe+0x66FB900) runs first and shows the menu (Show_Map_Menu, exe+0x4734F00) with the
// page still as it was left. When that is the quest log, or the local map at the session's start:
//  - the handler opens the player menu on its QUESTS tab and the page update right after it switches to MAP (hint keys and tab parts made
//    again, the character refreshed again);
//  - the world map is built as a page that does not show, so its list is built at a worse moment;
//  - the local map's two set-up picture pairs are taken for a page nobody sees (MapLocalCaptureLazy has to let a page it cannot call
//    the world map pass).
// All 39 such openings in five lab sessions had a present gap of 28 ms or more (median 55 ms with MapOpenSplit, 71 without).
//
// The fix. The same setter with the same value, a few commands earlier. The refresh's call in the open block (exe+0x65D95BD) notes whether
// the map or the quest log was asked for: the bit the block reads again for Set_Map_Page a moment later (exe+0x65D96E0). The block also
// refreshes in states in which it then does not go on to Set_Map_Page (review K1: the menu already open with another tab, no menu mode,
// the player without a cell, the pause menu closing): in the game such an opening stays on the quest log, so the map is noted only
// when the block's own tests for going on (exe+0x65D9618 to 0x65D9660) hold, asked in its order right before the refresh. The post of
// Show_Map_Menu (exe+0x656333B, its only one) carries that note along; every post writes it, so an old note cannot be left over. The
// handler's read of the page (exe+0x4734F6A) then first sets the page the game is about to set: the world map when the last map page
// was the world map, else the local map (the rule of Set_Map_Page's handler). What follows is the game's own order of an opening after
// the map's tab. The quest log asked for, every other way to open the menu, and a page that is already right: untouched.
// One message needs care: inside the same refresh the old engine also posts the page IT was left on (Map_Update_Page, exe+0x4739230: quest
// log = 3), after Show_Map_Menu and before Set_Map_Page. In the game's order the page is 3 already and the message does nothing; after
// ours it would turn the menu to the quest log and back. So after a page set early, the first such message with a quest page is left
// out: its tail jump into SetCurrentPage (exe+0x473928A) is ours. Set_Map_Page (its tail jump exe+0x4733D46) ends that wait, and so does
// the next Show_Map_Menu, so no later message is left out (every such message comes from a refresh, right after its Show). The messages
// with a map page pass and find the value set. Switched off in between, the one message is still left out: the page was set already.
// An opening whose Set_Map_Page never came is counted and logged at the next one ("did not follow"): expected 0.
// Where the world map lies when it opens (worker mapcentrefix 2026-12-18, S-051; our bug in the 2.0.2 candidate, never released). The page's
// map is placed by RequestMapPositionUpdateWithGeometryValidation (exe+0x492A1D0): while the map widget has no size yet (never drawn) it
// hides the map, keeps the position (+0x770) and sets a flag (+0x780); the widget's tick places it once it has a size (exe+0x492436C), and a
// request made with a size places it at once. In the game's order the map page is not shown until Set_Map_Page, so every request of the
// opening waits and the tick places the newest. Set early, the page is drawn one frame sooner: the view model's left-over position (the
// last opening's, or 0,0 in a new session) waits from the menu's build, the opening's real position comes the next frame when the map
// has a size and is placed at once, and the tick then places the older, waiting one (the map's top-left corner, or where it was last
// opened: seen 3/3 with a page made behind the loading screen). So while a request waits in an opening whose page we set early, a later
// one takes the waiting branch too: the same three writes as that branch (hidden, position, flag), and the tick places the newest, as in
// the game's order. Armed from the early set until the next opening or 2 s; a widget with nothing waiting goes to the game's code as is.
// Nothing of ours is written to the game's objects.
// Works with UI mods: their page gets the same view model in a state the game gives it on most openings. Live: off = the game's order.
#include "common.h"

#include <atomic>

namespace opf {
namespace {

// The open block's on-show refreshes (exe+0x65D9588), the last for the map's tab 3FFh (also in map_icon_build_once.cpp, whose hook may
// already sit on that call: ours then calls it)
constexpr char kRefresh[] =
    "81 FF EB 03 00 00 75 07 E8 ?? ?? ?? ?? EB ?? 81 FF EA 03 00 00 75 07 E8 ?? ?? ?? ?? EB ?? 81 FF FE 03 00 00 75 07 E8 ?? "
    "?? ?? ?? EB ?? 81 FF FF 03 00 00 75 05 E8 ?? ?? ?? ?? BA 0F 00 00 00";
constexpr size_t kRefreshCall = 0x35;
// Its page switch (exe+0x65D96E0): mov ecx,[r15+98h]; shr ecx,1; ...; test cl,1; je: page 2 (map) / page 4 (quests)
constexpr char kAsked[] =
    "41 8B 8F 98 00 00 00 D1 E9 45 33 C0 F6 C1 01 48 8B C8 74 0B 41 8D 50 02 E8 ?? ?? ?? ?? EB ?? BA 04 00 00 00 E8 ?? ?? ?? ?? EB";
// Its tests for going on to Set_Map_Page (exe+0x65D9618): the menu mode [r14+10h] == 1; the menu stack [r14+178h] empty; the player's
// cell (virtual +2D8h) not null; a flag the block has asked before the refresh too; the pause menu not closing (a call)
constexpr char kGoesOn[] =
    "41 80 7E 10 01 0F 85 ?? ?? ?? ?? 49 8D B6 78 01 00 00 83 3E 00 0F 85 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 90 D8 02 00 00 "
    "48 85 C0 0F 84 ?? ?? ?? ?? 80 3D ?? ?? ?? ?? 00 0F 85 ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 0F 85";
constexpr size_t kGoPlayer = 27, kGoPause = 65, kModeAt = 0x10, kStackAt = 0x178, kCellSlot = 0x2D8 / 8;
constexpr char kPause[] = "40 53 48 83 EC 30 B9 F5 03 00 00 E8";  // exe+0x6727D50: looks the pause menu up, returns its byte +79h (0 without one)
// The post of Show_Map_Menu (exe+0x65632FE): shown already?; mark; names; lea r9,name; lea rax,handler; [rsp+20h]; call post.
// Several menus have one of this shape: ours is told by its handler.
constexpr char kPost[] =
    "80 BF B8 01 00 00 00 75 3E C6 87 B8 01 00 00 01 48 89 5C 24 40 8B 1D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 57 10 4C 8D 0D ?? ?? ?? ?? "
    "48 8B C8 44 8B C3 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 E8 ?? ?? ?? ?? 48 8B 5C 24 40 48 83 C4 30 5F C3";
constexpr size_t kPostHandler = 49, kPostCall = 61;
// Show_Map_Menu's handler (exe+0x4734F00) and its read of the page (exe+0x4734F56): update the view model; get it; GetCurrentPage;
// cmp al,2; jb (the map's tab)
constexpr char kHandler[] = "48 89 5C 24 08 55 48 8B EC 48 83 EC 30 E8";
constexpr char kRead[] = "48 8B C8 E8 ?? ?? ?? ?? 48 8D 4D 18 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 3C 02 72 44";
constexpr size_t kReadCall = 20, kReadSpan = 0x100;
// Set_Map_Page's handler, its end (exe+0x4733D19): page >= 3: the quest log; else GetLastMapPage == 1 ? world : local; SetCurrentPage
constexpr char kRule[] =
    "83 FF 03 7C 04 B2 03 EB 0D 48 8B CB E8 ?? ?? ?? ?? 3C 01 0F 94 C2 48 8B CB 48 8B 5C 24 30 48 8B 6C 24 38 48 8B 74 24 40 "
    "48 83 C4 20 5F E9";
constexpr size_t kRuleLast = 12, kRuleSet = 45;
// Map_Update_Page's handler, its end (exe+0x473926E): 1 or 0: the last map page, sent on; else SetCurrentPage(the page) by a jump
constexpr char kUpdate[] =
    "40 80 FF 01 74 1B 40 84 FF 74 16 40 0F B6 D7 48 8B CB 48 8B 5C 24 30 48 83 C4 20 5F E9 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 0F B6 D0 48 8B CB";
constexpr size_t kUpdateSet = 28, kUpdateLast = 36;
constexpr char kGetter[] = "0F B6 81 ?? ?? ?? ?? C3";  // movzx eax,byte [rcx+d32]; ret
// VMapMenuViewModel::SetCurrentPage after its first 7 bytes (MapTitleFix's jump may be there): ja; mov [rcx+last],dl;
// cmp [rcx+page],dl; je
constexpr char kSetHead[] = "48 83 EC 38 80 FA 01";
constexpr char kSetRest[] = "77 06 88 91 ?? ?? ?? ?? 38 91 ?? ?? ?? ?? 74 61";
// RequestMapPositionUpdateWithGeometryValidation: the cached geometry's size, both halves 0 -> container->SetVisibility(Hidden), flag = 1,
// position = the request (16 bytes)
constexpr char kRequest[] =
    "48 89 5C 24 08 57 48 83 EC 40 48 8B FA 48 8B D9 E8 ?? ?? ?? ?? 0F 57 C9 4C 8B 00 4C 89 44 24 60 F3 0F 10 44 24 60 0F 2E C1 75 ?? "
    "F3 0F 10 44 24 64 0F 2E C1 75 ?? 48 8B 8B ?? ?? ?? ?? B2 02 48 8B 01 FF 90 ?? ?? ?? ?? C6 83 ?? ?? ?? ?? 01 0F 10 07 0F 11 83 ?? ?? ?? ??";
constexpr size_t kReqContainer = 57, kReqVisSlot = 68, kReqFlag = 74, kReqPos = 85;
// its exec thunk's end: the parameter's place (Stack.Code advanced), then the call (many thunks have this shape: ours calls the function above)
constexpr char kRequestCall[] =
    "48 8B 43 38 48 8D 54 24 20 48 85 C0 48 8B CE 48 0F 45 D0 48 8B 43 20 48 85 C0 40 0F 95 C7 48 03 F8 48 89 7B 20 E8";
constexpr size_t kRequestCallAt = 37;
constexpr uint8_t kHidden = 2;
constexpr uint64_t kArmMs = 2000;
constexpr uint8_t kWorld = 1, kLocal = 0;
constexpr int kMapAsked = 1;

using RefreshFn = uint64_t (*)();
using PostFn = uint64_t (*)(void* bus, void* object, uint64_t id, const void* name, void* handler);
using GetFn = uint64_t (*)(const uint8_t* viewModel);
using SetFn = void (*)(uint8_t* viewModel, uint8_t page);
using CellFn = void* (*)(void* player);
using RequestFn = void (*)(uint8_t* widget, const void* position);
using VisFn = void (*)(void* widget, uint8_t visibility);

struct {
    RefreshFn refresh;
    PostFn post;
    GetFn get;
    SetFn set;
    RequestFn request;
} g_game;
uint8_t* g_mem = nullptr;  // +0 the refresh's thunk (passes on the keys in the open block's r15 and its menus in r14), +32, +48, +64, +80, +96 jumps to the other hooks
constexpr size_t kMem = 112;
MapOpenPageSites g_sites;
std::atomic<bool> g_enabled{true};
int g_asked = 0;               // old-engine thread, inside the refresh's call
std::atomic<int> g_note{0};    // with the last Show_Map_Menu posted: kMapAsked = the map was asked for
bool g_open = false;           // game thread: ... whatever ended the wait for the message
bool g_wait = false;           // game thread: a page was set early and Set_Map_Page has not come yet
uint64_t g_armedUntil = 0;     // game thread: GetTickCount64 until which a request waits behind a waiting one (an opening whose page was set early)
std::atomic<uint64_t> g_posts{0}, g_early{0}, g_right{0}, g_unread{0}, g_dropped{0}, g_notMap{0}, g_lost{0}, g_waited{0};
uint64_t g_logged = 0;
uint32_t g_lines = 0;

bool ReadPages(const uint8_t* vm, uint8_t* page, uint8_t* last)
{
    __try {
        *page = vm[g_sites.pageOff], *last = vm[g_sites.lastOff];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Will the open block go on to Set_Map_Page after its refresh? Its own tests in its own order, so a later one is only asked in a state in
// which the block asks it as well. What is left unasked: that the map's tile exists (the refresh itself makes it).
bool GoesOn(const uint8_t* menus)
{
    if (menus[kModeAt] != 1 || *reinterpret_cast<const uint32_t*>(menus + kStackAt) != 0) return false;
    void* const player = *g_sites.player;
    if (!player || !(*reinterpret_cast<const CellFn* const*>(player))[kCellSlot](player)) return false;
    return !g_sites.pause();
}

// (old-engine thread) keys = the open block's key word, menus = its menu object, as the thunk found them
uint64_t RefreshHook(uint32_t keys, const uint8_t* menus)
{
    const bool map = keys >> 1 & 1, goes = map && GoesOn(menus);
    if (map && !goes) g_notMap.fetch_add(1, std::memory_order_relaxed);
    g_asked = goes ? kMapAsked : 0;
    const uint64_t r = g_game.refresh();
    g_asked = 0;
    return r;
}

// (old-engine thread; from anywhere, so the note is written at every post)
uint64_t PostHook(void* bus, void* object, uint64_t id, const void* name, void* handler)
{
    g_note.store(g_asked, std::memory_order_release);
    g_posts.fetch_add(1, std::memory_order_relaxed);
    return g_game.post(bus, object, id, name, handler);
}

// (game thread, in Show_Map_Menu's handler, before it picks the tab)
uint64_t ReadHook(uint8_t* vm)
{
    const int asked = g_note.exchange(0, std::memory_order_acquire);
    g_wait = false;
    g_armedUntil = 0;
    if (g_open) {
        g_open = false;
        if (g_lost.fetch_add(1, std::memory_order_relaxed) < 3) Log("[mappage] Set_Map_Page did not follow the last opening whose page was set early");
    }
    if (asked == kMapAsked && vm && g_enabled.load(std::memory_order_relaxed)) {
        uint8_t page = 0, last = 0;
        if (!ReadPages(vm, &page, &last)) {
            g_unread.fetch_add(1, std::memory_order_relaxed);
        } else if (const uint8_t want = last == kWorld ? kWorld : kLocal; page != want) {
            g_game.set(vm, want);
            g_wait = g_open = true;
            g_armedUntil = GetTickCount64() + kArmMs;
            const uint64_t n = g_early.fetch_add(1, std::memory_order_relaxed) + 1;
            const uint32_t most = 5;
            if (g_lines < most) ++g_lines, Log("[mappage] the map opens with page %u left over: page %u set before the menu is built (#%llu)", page, want, static_cast<unsigned long long>(n));
        } else {
            g_right.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return g_game.get(vm);
}

// (game thread) Map_Update_Page with a quest page
void UpdateHook(uint8_t* vm, uint8_t page)
{
    if (g_wait) {
        g_wait = false;
        g_dropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_game.set(vm, page);
}

// (game thread) Set_Map_Page
void PageHook(uint8_t* vm, uint8_t page)
{
    g_wait = g_open = false;
    g_game.set(vm, page);
}

// (game thread) the map widget's position request, from its exec thunk
void RequestHook(uint8_t* w, const void* position)
{
    if (g_armedUntil && w && w[g_sites.reqFlag] == 1) {
        if (GetTickCount64() < g_armedUntil && g_enabled.load(std::memory_order_relaxed)) {  // the waiting branch of the game's function, as it is
            void* const container = *reinterpret_cast<void**>(w + g_sites.reqContainer);
            (*reinterpret_cast<VisFn* const*>(container))[g_sites.reqVisSlot / 8](container, kHidden);
            w[g_sites.reqFlag] = 1;
            memcpy(w + g_sites.reqPos, position, 16);
            const uint64_t n = g_waited.fetch_add(1, std::memory_order_relaxed) + 1;
            (void)n;
            return;
        }
        g_armedUntil = 0;
    }
    g_game.request(w, position);
}

bool Fail(const char* why)
{
    Log("[mappage] %s: MapOpenPageFirst not installed", why);
    return false;
}

uint8_t* Only(const GameModule& game, const char* pattern)
{
    const auto hits = FindAll(game.text, ParsePattern(pattern));
    return hits.size() == 1 ? hits[0] : nullptr;
}

bool Reach(uint8_t code[5], const uint8_t* site, const uint8_t* to)  // a call or a jump, as the site has it
{
    const int64_t d = to - (site + 5);
    const int32_t r = static_cast<int32_t>(d);
    code[0] = site[0];
    memcpy(code + 1, &r, 4);
    return d == r;
}

}  // namespace

const char* MapOpenPageDiscover(const GameModule& game, MapOpenPageSites* out)
{
    *out = {};
    uint8_t* const refresh = Only(game, kRefresh);
    if (!refresh) return "the open block's refresh of the map";
    const uint8_t* const block = PrimaryFunction(game, refresh);
    const uint8_t* asked = nullptr;
    const uint8_t* goes = nullptr;
    int nAsked = 0, nGoes = 0;
    for (const uint8_t* p : FindAll(game.text, ParsePattern(kAsked)))
        if (p > refresh && PrimaryFunction(game, p) == block) asked = p, ++nAsked;
    for (const uint8_t* p : FindAll(game.text, ParsePattern(kGoesOn)))
        if (p > refresh && PrimaryFunction(game, p) == block) goes = p, ++nGoes;
    if (!block || nAsked != 1) return "the open block's choice between the map and the quest log";
    if (nGoes != 1 || goes > asked) return "the open block's tests before its page switch";
    uint8_t* const player = RipTarget(goes + kGoPlayer, 3, 7);
    uint8_t* const pause = RipTarget(goes + kGoPause, 1, 5);
    if (!game.data.Contains(player) || !game.text.Contains(pause) || !MatchesAt(pause, ParsePattern(kPause))) return "the open block's player and pause menu";
    out->player = reinterpret_cast<void**>(player);
    out->pause = reinterpret_cast<bool (*)()>(pause);
    uint8_t* const read = Only(game, kRead);
    uint8_t* const handler = read ? PrimaryFunction(game, read) : nullptr;
    if (!handler || read - handler > static_cast<ptrdiff_t>(kReadSpan) || !MatchesAt(handler, ParsePattern(kHandler))) return "Show_Map_Menu's handler";
    for (uint8_t* p : FindAll(game.text, ParsePattern(kPost))) {
        if (RipTarget(p + kPostHandler, 3, 7) != handler) continue;
        if (out->post) return "Show_Map_Menu's post (more than one)";
        out->post = p + kPostCall;
    }
    if (!out->post) return "Show_Map_Menu's post";
    uint8_t* const rule = Only(game, kRule);
    if (!rule) return "Set_Map_Page's handler";
    const uint8_t* const last = RipTarget(rule + kRuleLast, 1, 5);
    out->set = RipTarget(rule + kRuleSet, 1, 5);
    const uint8_t* const get = RipTarget(read + kReadCall, 1, 5);
    if (!game.text.Contains(last) || !game.text.Contains(get) || !game.text.Contains(out->set)) return "the view model's functions";
    if (!MatchesAt(last, ParsePattern(kGetter)) || !MatchesAt(get, ParsePattern(kGetter))) return "the view model's page getters";
    if (!MatchesAt(out->set + 7, ParsePattern(kSetRest)) || (!MatchesAt(out->set, ParsePattern(kSetHead)) && out->set[0] != 0xE9)) return "SetCurrentPage";
    memcpy(&out->pageOff, get + 3, 4), memcpy(&out->lastOff, last + 3, 4);
    int32_t setPage = 0, setLast = 0;
    memcpy(&setLast, out->set + 11, 4), memcpy(&setPage, out->set + 17, 4);
    if (setPage != out->pageOff || setLast != out->lastOff || setPage < 0x30 || setPage > 0x1000 || setLast < 0x30 || setLast > 0x1000)
        return "the view model's pages (the getters and the setter differ)";
    for (uint8_t* p : FindAll(game.text, ParsePattern(kUpdate))) {
        if (RipTarget(p + kUpdateSet, 1, 5) != out->set || RipTarget(p + kUpdateLast, 1, 5) != last) continue;
        if (out->update) return "Map_Update_Page's handler (more than one)";
        out->update = p + kUpdateSet;
    }
    if (!out->update) return "Map_Update_Page's handler";
    uint8_t* const req = Only(game, kRequest);
    if (!req) return "the map's position request";
    for (uint8_t* p : FindAll(game.text, ParsePattern(kRequestCall))) {
        if (RipTarget(p + kRequestCallAt, 1, 5) != req) continue;
        if (out->request) return "the map's position request (called from more than one place)";
        out->request = p + kRequestCallAt;
    }
    if (!out->request) return "the map's position request's call";
    out->requestFn = req;
    memcpy(&out->reqContainer, req + kReqContainer, 4), memcpy(&out->reqVisSlot, req + kReqVisSlot, 4);
    memcpy(&out->reqFlag, req + kReqFlag, 4), memcpy(&out->reqPos, req + kReqPos, 4);
    if (out->reqContainer < 0x30 || out->reqContainer > 0x2000 || out->reqVisSlot < 8 || out->reqVisSlot > 0x1000 || (out->reqVisSlot & 7) || out->reqFlag < 0x30 ||
        out->reqFlag > 0x2000 || out->reqPos < 0x30 || out->reqPos > 0x2000 || (out->reqPos & 7))
        return "the map's position request's fields";
    out->page = rule + kRuleSet;
    out->refresh = refresh + kRefreshCall;
    out->read = read + kReadCall;
    out->handler = handler;
    return nullptr;
}

bool InstallMapOpenPageFirst(bool beforeGameCode)
{
    const GameModule& game = Game();
    if (g_mem) return true;
    if (!beforeGameCode) return Fail("start-up only (loaded late here)");
    MapOpenPageSites s;
    if (const char* const why = MapOpenPageDiscover(game, &s)) {
        Log("[mappage] %s not found by its pattern (changed by an update or by another mod)", why);
        return Fail("code not found");
    }
    uint8_t* const mem = AllocNearGame(kMem);
    if (!mem) return Fail("no memory near the game's code");
    const uint8_t keys[] = {0x41, 0x8B, 0x8F, 0x98, 0, 0, 0, 0x49, 0x8B, 0xD6};  // mov ecx,[r15+98h], as the open block reads it; mov rdx,r14
    const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    memset(mem, 0xCC, kMem);
    memcpy(mem, keys, sizeof keys);
    constexpr int kSites = 6;
    void* const hooks[kSites] = {reinterpret_cast<void*>(&RefreshHook), reinterpret_cast<void*>(&PostHook), reinterpret_cast<void*>(&ReadHook), reinterpret_cast<void*>(&UpdateHook),
                                 reinterpret_cast<void*>(&PageHook), reinterpret_cast<void*>(&RequestHook)};
    uint8_t* const at[kSites] = {mem + sizeof keys, mem + 32, mem + 48, mem + 64, mem + 80, mem + 96};
    for (int i = 0; i < kSites; ++i) memcpy(at[i], jmp, sizeof jmp), memcpy(at[i] + sizeof jmp, &hooks[i], 8);
    uint8_t* const site[kSites] = {s.request, s.update, s.page, s.read, s.post, s.refresh};  // the first note can only come once all are in
    const uint8_t* const to[kSites] = {mem + 96, mem + 64, mem + 80, mem + 48, mem + 32, mem};
    uint8_t code[kSites][5], was[kSites][5];
    bool ok = true;
    for (int i = 0; i < kSites; ++i) ok = ok && Reach(code[i], site[i], to[i]);
    DWORD old;
    if (!ok || !VirtualProtect(mem, kMem, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return Fail("thunks");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, kMem);
    g_game = {reinterpret_cast<RefreshFn>(RipTarget(s.refresh, 1, 5)), reinterpret_cast<PostFn>(RipTarget(s.post, 1, 5)),
              reinterpret_cast<GetFn>(RipTarget(s.read, 1, 5)), reinterpret_cast<SetFn>(s.set), reinterpret_cast<RequestFn>(RipTarget(s.request, 1, 5))};
    g_sites = s;
    for (int i = 0; i < kSites; ++i) {
        memcpy(was[i], site[i], 5);
        if (WriteCode(site[i], code[i])) continue;
        for (int j = 0; j < i; ++j) WriteCode(site[j], was[j]);
        FreeOwnCode(mem);  // start-up: nothing runs it
        return Fail("could not write a call site (another mod's hook there?)");
    }
    g_mem = mem;
    const auto rva = [&](const uint8_t* p) { return static_cast<unsigned long long>(p - game.base); };
    Log("[mappage] installed: refresh exe+0x%llX, post exe+0x%llX, the handler's read exe+0x%llX, the two page messages' jumps exe+0x%llX / 0x%llX, SetCurrentPage exe+0x%llX (page +0x%X, last map +0x%X), the map's position request exe+0x%llX called at exe+0x%llX (waiting +0x%X / +0x%X)",
        rva(s.refresh), rva(s.post), rva(s.read), rva(s.update), rva(s.page), rva(s.set), s.pageOff, s.lastOff, rva(s.requestFn), rva(s.request), s.reqFlag, s.reqPos);
    return true;
}

void* MapOpenPageTestSwapRequest(void* fn)
{
    void* const was = reinterpret_cast<void*>(g_game.request);
    g_game.request = reinterpret_cast<RequestFn>(fn);
    return was;
}

void SetMapOpenPageFirst(bool enabled)
{
    if (g_mem && g_enabled.exchange(enabled) != enabled) Log("[mappage] MapOpenPageFirst %d", enabled ? 1 : 0);
}

void LogMapOpenPageFirstStats()
{
    const uint64_t n = g_posts.load();
    if (!g_mem || n == g_logged) return;
    g_logged = n;
    Log("[mappage] player menu shown for the map or the quest log: %llu; the map asked for after another tab: page set before the menu is built %llu (old page message left out %llu), already right %llu, unreadable %llu, Set_Map_Page did not follow %llu; the map asked for but the game will not set the page, left to it %llu; map position requests made to wait %llu",
        static_cast<unsigned long long>(n), static_cast<unsigned long long>(g_early.load()), static_cast<unsigned long long>(g_dropped.load()), static_cast<unsigned long long>(g_right.load()), static_cast<unsigned long long>(g_unread.load()),
        static_cast<unsigned long long>(g_lost.load()), static_cast<unsigned long long>(g_notMap.load()), static_cast<unsigned long long>(g_waited.load()));
}

bool MapOpenPageFirstInfo(MapOpenPageInfo* out)
{
    if (!g_mem) return false;
    *out = {g_mem, g_sites, g_posts.load(), g_early.load(), g_right.load(), g_unread.load(), g_dropped.load(), g_notMap.load(), g_waited.load(), g_lost.load()};
    return true;
}

}  // namespace opf
