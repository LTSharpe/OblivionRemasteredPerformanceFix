// MapTitleFix (findings tag maptitle, worker mapmargin 2026-12-15): the map's title line (area name / date and time) is right on every
// opening (game bug, also without this fix).
//
// What happens (build 19115871). The map, the local map and the quest log are one page, WBP_Modern_MapQuestMenu_C, with one view model,
// VMapMenuViewModel, that holds which of the three shows (CurrentPage, view model +0xE0: 0 local map, 1 world map, 3 quests) and the title
// (TitleProperties, +0xE8: two FTexts, Location and Date). The page's handler for the title (OnUpdateTitleProperties) always passes it
// to the quest log, but to the two map pages only while CurrentPage is a map; its handler for CurrentPage (OnUpdateCurrentPage) does not
// catch up on a title that came while the quest log was current. The title's setter (exe+0x4937960) is the usual view-model setter: it
// broadcasts only when a text changed. After the player walked through the menu's tabs past the quest log, CurrentPage is left at 3;
// at the next opening of the map the page is made new, gets its title while CurrentPage is still 3, then CurrentPage becomes a map and
// nothing sends the title again: the map shows the text the page was designed with ("The Colovian Highlands / Second Seed 12 ...")
// until it is opened another time.
//
// The fix: an entry detour on the CurrentPage setter (exe+0x492D0B0; the old engine's two page messages, the Blueprint-callable setter and the
// page switch all end there). When it changed CurrentPage from the quest log to a map, the title's two field broadcasts follow, as the
// title's own setter makes them after a change (same field ids, same virtual call): the page's own handler then runs with the
// view model's own title.
// Not for a page change made inside the open menu (Quests tab -> Map tab, the quest page's "show on map" button; review mapround4rev T1):
// there the page is set first and the old engine is asked for the map's title after it, so the title held at that moment is still the
// journal's heading, and sending it would show it over the map until the answer comes. Those two ways are told by the caller's return
// address: exe+0x492892E (SendCurrentPageUpdated, exe+0x4928920, also the end of Map_Update_Page_Handler) and exe+0x468BDD0 (the
// Blueprint-callable setter). The opening's way (Set_Map_Page_Handler, exe+0x4733C70: title first, page after it) jumps into the setter. No text of ours, nothing written to the view model. Every other page change passes through untouched. Works with
// UI mods: a changed page gets the same event any title change gives it. Live switch: off = the game's call.
#include "common.h"

#include <atomic>
#include <intrin.h>
#pragma intrinsic(_ReturnAddress)

namespace opf {
namespace {

// VMapMenuViewModel::SetCurrentPage, whole: sub rsp,38h; cmp dl,1; ja; mov [rcx+238h],dl (the last map page); cmp [rcx+0E0h],dl; je; the field
// id on the stack; mov [rcx+0E0h],dl; call [[rcx+28h]+38h] (BroadcastFieldValueChanged) twice (the property, its getter function)
constexpr char kPageSet[] =
    "48 83 EC 38 80 FA 01 77 06 88 91 ?? ?? ?? ?? 38 91 ?? ?? ?? ?? 74 61 8B 05 ?? ?? ?? ?? F2 0F 10 05 ?? ?? ?? ?? 88 91 ?? ?? ?? ?? "
    "48 8D 54 24 20 89 44 24 28 48 8B 41 28 48 89 5C 24 30 48 8D 59 28 48 8B CB F2 0F 11 44 24 20 FF 50 38 8B 05 ?? ?? ?? ?? "
    "48 8D 54 24 20 F2 0F 10 05 ?? ?? ?? ?? 48 8B CB 89 44 24 28 48 8B 03 F2 0F 11 44 24 20 FF 50 38 48 8B 5C 24 30 48 83 C4 38 C3";
constexpr size_t kPageOffAt = 17, kPageOff2At = 39, kSteal = 7;  // cmp [rcx+d32],dl; mov [rcx+d32],dl; the first two instructions
constexpr size_t kPageId1 = 29, kPageId2 = 88;                   // movsd xmm0,[the page's field id], twice
// VMapMenuViewModel::SetTitleProperties: the stored struct at [rcx+0E8h], two text compares, then (changed) the same two-broadcast end.
// Two other view models have a setter of the same shape. The field ids tell them apart: they lie in declaration order, 16 bytes each, so the
// title's is right behind the page's, for the property and for its getter.
constexpr char kTitleSet[] =
    "48 89 5C 24 20 55 56 57 48 83 EC 30 48 8D 99 ?? ?? ?? ?? 48 8B F9 48 8B CB 45 33 C0 48 8B F2 E8 ?? ?? ?? ?? 84 C0 74 18 "
    "48 8D 4B 18 45 33 C0 48 8D 56 18 E8 ?? ?? ?? ?? 84 C0 0F 85 B6 00 00 00 F2 0F 10 05 ?? ?? ?? ?? 45 33 C0 4C 89 74 24 58 "
    "48 8B D6 4C 89 7C 24 60 48 8B CB 44 8B 3D ?? ?? ?? ?? F2 0F 11 44 24 50 E8";
constexpr size_t kTitleOffAt = 15, kTitleId1 = 0x40, kTitleId1Int = 0x5B;
constexpr char kTitleEnd[] =
    "48 8D 5F 28 48 8B 03 48 8D 54 24 20 48 8B CB F2 0F 11 44 24 20 44 89 7C 24 28 FF 50 38 8B 05 ?? ?? ?? ?? 48 8D 54 24 20 "
    "F2 0F 10 05 ?? ?? ?? ?? 48 8B CB 89 44 24 28 48 8B 03 F2 0F 11 44 24 20 FF 50 38";
constexpr size_t kTitleEndAt = 0xA9, kTitleId2Int = 0xC6, kTitleId2 = 0xD1;
// The two callers inside the menu (a call of the setter each): SendCurrentPageUpdated from its start (told by its message's name), the
// Blueprint-callable setter's last lines (one of hundreds of this shape: told by the call's target)
constexpr char kSendPage[] = "40 53 48 83 EC 60 48 8B D9 E8 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 C7 44 24 30 00 00 00 00 48 89 44 24 40 48 8D 15 ?? ?? ?? ??";
constexpr size_t kSendCall = 9, kSendName = 35;
constexpr wchar_t kSendNameText[] = L"Map_Send_Page_Updated_Handler";
constexpr char kExecPage[] = "48 03 C8 48 89 4B 20 48 8B CF E8 ?? ?? ?? ?? 48 8B 5C 24 30 48 83 C4 20 5F C3";
constexpr size_t kExecCall = 10;
constexpr size_t kNotify = 0x28, kBroadcast = 0x38;  // INotifyFieldValueChanged in the view model; its broadcast's vtable slot
constexpr uint8_t kLastMapPage = 1;                  // 0 local map, 1 world map (the page's own IsMap)

using SetPageFn = void (*)(uint8_t* viewModel, uint8_t page);

uint8_t* g_fn = nullptr;
uint8_t* g_mem = nullptr;  // the moved bytes and a jump back (0), the jump to the hook (32)
SetPageFn g_orig = nullptr;
const uint8_t* g_id1 = nullptr;
const uint8_t* g_id2 = nullptr;
const uint8_t* g_menuRet[2] = {};
int32_t g_pageOff = 0;
std::atomic<bool> g_enabled{true};
std::atomic<uint64_t> g_changes{0}, g_sent{0}, g_unread{0}, g_inMenu{0};
uint64_t g_logged = 0;
uint32_t g_lines = 0;

bool ReadPage(const uint8_t* vm, uint8_t* page)
{
    __try {
        *page = vm[g_pageOff];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void Broadcast(uint8_t* vm, const uint8_t* id)
{
    uint8_t* const notify = vm + kNotify;
    alignas(8) uint8_t field[16] = {};  // FFieldId: a name and a field index, 12 bytes, as the setters copy it to their stack
    memcpy(field, id, 12);
    using Fn = void (*)(void* self, const void* field);
    const Fn fn = *reinterpret_cast<const Fn*>(*reinterpret_cast<uint8_t* const*>(notify) + kBroadcast);
    fn(notify, field);
}

// (game thread: the old engine's page messages, the menu's own page switch)
void PageHook(uint8_t* vm, uint8_t page)
{
    const void* const caller = _ReturnAddress();  // entered by a jump: the setter's own caller
    uint8_t was = 0, now = 0;
    const bool on = g_enabled.load(std::memory_order_relaxed) && vm && page <= kLastMapPage;
    const bool read = on && ReadPage(vm, &was);
    g_orig(vm, page);
    if (!on) return;
    if (!read || !ReadPage(vm, &now)) {
        g_unread.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (was <= kLastMapPage || now != page) return;  // map to map: the title reached both map pages; or somebody changed the page again meanwhile
    if (caller == g_menuRet[0] || caller == g_menuRet[1]) {  // inside the open menu: the map's title is asked for after this
        g_inMenu.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_changes.fetch_add(1, std::memory_order_relaxed);
    Broadcast(vm, g_id1);
    Broadcast(vm, g_id2);
    g_sent.fetch_add(1, std::memory_order_relaxed);
    if (g_lines++ < 3) Log("[maptitle] the map page follows the quest log (page %u -> %u): its title sent again", was, now);
}

bool Fail(const char* why)
{
    Log("[maptitle] %s: MapTitleFix not installed", why);
    return false;
}

}  // namespace

const char* MapTitleDiscover(const GameModule& game, MapTitleSites* out)
{
    const auto p = FindAll(game.text, ParsePattern(kPageSet));
    if (p.size() != 1) return "VMapMenuViewModel::SetCurrentPage";
    const uint8_t* const pid1 = RipTarget(p[0] + kPageId1, 4, 8);
    const uint8_t* const pid2 = RipTarget(p[0] + kPageId2, 4, 8);
    std::vector<uint8_t*> t;
    for (uint8_t* x : FindAll(game.text, ParsePattern(kTitleSet)))
        if (MatchesAt(x + kTitleEndAt, ParsePattern(kTitleEnd)) && RipTarget(x + kTitleId1, 4, 8) == pid1 + 16 && RipTarget(x + kTitleId2, 4, 8) == pid2 + 16)
            t.push_back(x);
    if (t.size() != 1) return "VMapMenuViewModel::SetTitleProperties";
    int32_t page = 0, page2 = 0, title = 0;
    memcpy(&page, p[0] + kPageOffAt, 4), memcpy(&page2, p[0] + kPageOff2At, 4), memcpy(&title, t[0] + kTitleOffAt, 4);
    if (page != page2 || page < 0x30 || page > 0x1000 || title != page + 8) return "the view model's page and title (not side by side as known)";
    out->setPage = p[0];
    out->setTitle = t[0];
    out->pageOff = page;
    out->id1 = RipTarget(t[0] + kTitleId1, 4, 8);
    out->id2 = RipTarget(t[0] + kTitleId2, 4, 8);
    if (RipTarget(t[0] + kTitleId1Int, 3, 7) != out->id1 + 8 || RipTarget(t[0] + kTitleId2Int, 2, 6) != out->id2 + 8 || out->id1 == out->id2 ||
        !game.data.Contains(out->id1) || !game.data.Contains(out->id2))
        return "the title's field ids";
    const auto only = [&](const char* pattern, size_t callAt, const wchar_t* name, size_t nameAt) -> const uint8_t* {
        const uint8_t* hit = nullptr;
        for (uint8_t* x : FindAll(game.text, ParsePattern(pattern))) {
            if (RipTarget(x + callAt, 1, 5) != p[0]) continue;
            if (name) {
                const uint8_t* const s = RipTarget(x + nameAt, 3, 7);
                const size_t len = (wcslen(name) + 1) * sizeof(wchar_t);
                if (!game.rdata.Contains(s) || !game.rdata.Contains(s + len) || memcmp(s, name, len) != 0) continue;
            }
            if (hit) return nullptr;
            hit = x + callAt + 5;
        }
        return hit;
    };
    out->menuRet[0] = only(kSendPage, kSendCall, kSendNameText, kSendName);
    out->menuRet[1] = only(kExecPage, kExecCall, nullptr, 0);
    if (!out->menuRet[0] || !out->menuRet[1]) return "the page changes made inside the open menu";
    return nullptr;
}

bool ApplyMapTitleFix()
{
    const GameModule& game = Game();
    if (g_mem) {
        Log("[maptitle] already installed");
        return true;
    }
    MapTitleSites s{};
    if (const char* why = MapTitleDiscover(game, &s)) {
        Log("[maptitle] %s not found by its pattern (changed by an update or by another mod)", why);
        return Fail("code not found");
    }
    uint8_t* const mem = AllocNearGame(64);
    if (!mem) return Fail("no memory near the game's code");
    const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    const uint8_t* const back = s.setPage + kSteal;
    void* const hook = reinterpret_cast<void*>(&PageHook);
    memset(mem, 0xCC, 64);
    memcpy(mem, s.setPage, kSteal);  // position independent; the flags of its cmp survive the jump
    memcpy(mem + kSteal, jmp, sizeof jmp), memcpy(mem + kSteal + sizeof jmp, &back, 8);
    memcpy(mem + 32, jmp, sizeof jmp), memcpy(mem + 32 + sizeof jmp, &hook, 8);
    DWORD old;
    const int64_t rel = (mem + 32) - (s.setPage + 5);
    if (rel != static_cast<int32_t>(rel) || !VirtualProtect(mem, 64, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return Fail("trampoline");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, 64);
    g_orig = reinterpret_cast<SetPageFn>(mem);
    g_id1 = s.id1, g_id2 = s.id2, g_pageOff = s.pageOff;
    g_menuRet[0] = s.menuRet[0], g_menuRet[1] = s.menuRet[1];
    uint8_t code[kSteal] = {0xE9, 0, 0, 0, 0, 0x90, 0x90};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(code + 1, &r32, 4);
    if (!WriteCode(s.setPage, code)) {
        FreeOwnCode(mem);
        g_orig = nullptr;
        return Fail("could not write SetCurrentPage's entry");
    }
    g_fn = s.setPage, g_mem = mem;
    Log("[maptitle] VMapMenuViewModel::SetCurrentPage exe+0x%llX (page at +0x%X) hooked: the title is sent again when a map page follows the quest log",
        static_cast<unsigned long long>(s.setPage - game.base), s.pageOff);
    return true;
}

void SetMapTitleFix(bool enabled)
{
    if (!g_mem) return;
    if (g_enabled.exchange(enabled) != enabled) Log("[maptitle] MapTitleFix %s", enabled ? "on" : "off");
}

void LogMapTitleFixStats()
{
    const uint64_t n = g_changes.load() + g_unread.load() + g_inMenu.load();
    if (!g_mem || n == g_logged) return;
    g_logged = n;
    Log("[maptitle] map pages shown after the quest log: %llu, title sent again %llu, unreadable %llu; changed inside the open menu (left to the game) %llu",
        static_cast<unsigned long long>(g_changes.load()), static_cast<unsigned long long>(g_sent.load()),
        static_cast<unsigned long long>(g_unread.load()), static_cast<unsigned long long>(g_inMenu.load()));
}

void MapTitleTestCallers(const uint8_t** inOut)
{
    std::swap(inOut[0], g_menuRet[0]), std::swap(inOut[1], g_menuRet[1]);
}

bool MapTitleFixInfo(MapTitleInfo* out)
{
    if (!g_mem) return false;
    *out = {g_fn, g_mem, reinterpret_cast<void*>(&PageHook), g_changes.load(), g_sent.load(), g_unread.load(), g_inMenu.load()};
    return true;
}

}  // namespace opf
