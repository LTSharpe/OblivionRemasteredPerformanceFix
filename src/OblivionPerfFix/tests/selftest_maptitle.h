// MapTitleFix self-test (maptitle), included by selftest.cpp: discovery on the mapped exe (build 19115871: SetCurrentPage exe+0x492D0B0,
// SetTitleProperties exe+0x4937960, page +0xE0, title +0xE8), fail closed on a changed byte, the install, then the game's own setter through
// the detour with a fake view model whose broadcast records the field ids.
#pragma once
namespace maptitle {

static uint8_t g_seen[16][12];
static int g_nSeen = 0;
static uint8_t g_pageAt[16];
alignas(16) static uint8_t g_vm[0x260];
static int g_turnTo = -1;  // the page handler sets another page
static void FakeBroadcast(void* self, const void* field)
{
    if (self != g_vm + 0x28 || g_nSeen >= 16) return;
    g_pageAt[g_nSeen] = g_vm[0xE0];
    memcpy(g_seen[g_nSeen++], field, 12);
    if (g_turnTo >= 0) g_vm[0xE0] = static_cast<uint8_t>(g_turnTo);
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    MapTitleSites s{};
    const char* const why = MapTitleDiscover(game, &s);
    Check(!why && s.setPage == game.base + 0x492D0B0 && s.setTitle == game.base + 0x4937960 && s.pageOff == 0xE0 && s.id1 == game.base + 0x92ECE60 &&
              s.id2 == game.base + 0x92ECEB0,
          "maptitle: SetCurrentPage exe+0x492D0B0, SetTitleProperties exe+0x4937960, page +0xE0, the title's two field ids");
    if (why) return;
    Check(s.menuRet[0] == game.base + 0x492892E && s.menuRet[1] == game.base + 0x468BDD0,
          "maptitle: the two page changes inside the open menu: SendCurrentPageUpdated exe+0x492892E, the Blueprint's setter exe+0x468BDD0");
    {   // every direct way to the setter in the exe: two calls (left out), three jumps (a wrapper, the old engine's two page messages). A new one
        // would need a look at whether the title comes before or after it
        int calls = 0, jumps = 0, known = 0;
        for (const uint8_t* q = game.text.begin; q + 5 <= game.text.end; ++q) {
            if (*q != 0xE8 && *q != 0xE9) continue;
            if (RipTarget(q, 1, 5) != s.setPage) continue;
            (*q == 0xE8 ? calls : jumps)++;
            const uint64_t rva = static_cast<uint64_t>(q - game.base);
            known += rva == 0x468BDCB || rva == 0x4928929 || rva == 0x4687EE3 || rva == 0x4733D46 || rva == 0x473928A;
        }
        Check(calls == 2 && jumps == 3 && known == 5, "maptitle: five ways to the setter, all known");
    }
    uint8_t before[16];
    memcpy(before, s.setPage, sizeof before);
    auto refused = [&](uint8_t* at, uint8_t was, uint8_t to, const char* what) {
        const uint8_t orig[1] = {was}, changed[1] = {to};
        const bool setUp = *at == was && WriteCode(at, changed);
        MapTitleInfo x{};
        const bool no = setUp && !ApplyMapTitleFix();
        if (setUp) WriteCode(at, orig);
        Check(no && memcmp(s.setPage, before, sizeof before) == 0 && !MapTitleFixInfo(&x), what);
    };
    refused(s.setPage + 6, 0x01, 0x02, "maptitle: a changed page limit in SetCurrentPage: not installed, nothing written");
    refused(s.setTitle + 15, 0xE8, 0xF0, "maptitle: the title at another place: not installed, nothing written");
    refused(s.setTitle + 0xC5, 0x38, 0x40, "maptitle: another broadcast slot in SetTitleProperties: not installed, nothing written");
    refused(const_cast<uint8_t*>(s.menuRet[0]) - 6, 0xD9, 0xF9, "maptitle: a changed page change inside the menu: not installed, nothing written");
    refused(const_cast<uint8_t*>(s.menuRet[1]) + 2, 0x5C, 0x74, "maptitle: a changed Blueprint setter: not installed, nothing written");
    Check(LogContains("[maptitle] code not found: MapTitleFix not installed"), "maptitle: the log says so");
    Check(ApplyMapTitleFix(), "map title fix installed");
    MapTitleInfo mi{};
    if (!Installed(MapTitleFixInfo(&mi), "MapTitleFix (the map's title line)")) return;
    Check(mi.fn == s.setPage && s.setPage[0] == 0xE9 && RipTarget(s.setPage, 1, 5) == mi.mem + 32 && *reinterpret_cast<void* const*>(mi.mem + 38) == mi.hook &&
              memcmp(mi.mem, before, 7) == 0 && *reinterpret_cast<uint8_t* const*>(mi.mem + 13) == s.setPage + 7,
          "maptitle: entry -> hook, the moved bytes -> the rest of the setter");
    Check(ApplyMapTitleFix(), "maptitle: second installation finds the fix in place");

    // ---- the game's own setter on a fake view model ----
    // the field ids are filled at the game's start-up (all zero in the mapped file): different ones while this runs, else the page's and the
    // title's could not be told apart
    uint8_t* const ids[4] = {const_cast<uint8_t*>(s.id1) - 16, const_cast<uint8_t*>(s.id2) - 16, const_cast<uint8_t*>(s.id1), const_cast<uint8_t*>(s.id2)};
    uint8_t idsWere[4][12];
    DWORD idProt[4] = {};
    for (int i = 0; i < 4; ++i) {
        VirtualProtect(ids[i], 12, PAGE_READWRITE, &idProt[i]);
        memcpy(idsWere[i], ids[i], 12);
        memset(ids[i], 0x11 * (i + 1), 12);
    }
    static void* vt[16];
    vt[0x38 / 8] = reinterpret_cast<void*>(&FakeBroadcast);
    const auto set = reinterpret_cast<void (*)(uint8_t*, uint8_t)>(s.setPage);
    auto go = [&](uint8_t from, uint8_t to) {
        memset(g_vm, 0, sizeof g_vm);
        void** const v = vt;
        memcpy(g_vm + 0x28, &v, 8);
        g_vm[0xE0] = from, g_vm[0x238] = 0x55;
        g_nSeen = 0;
        set(g_vm, to);
        return g_nSeen;
    };
    auto title = [&](int at) { return memcmp(g_seen[at], s.id1, 12) == 0 && memcmp(g_seen[at + 1], s.id2, 12) == 0; };
    auto pageIds = [&] { return memcmp(g_seen[0], ids[0], 12) == 0 && memcmp(g_seen[1], ids[1], 12) == 0; };
    Check(go(3, 1) == 4 && title(2) && pageIds() && g_vm[0xE0] == 1 && g_vm[0x238] == 1 && g_pageAt[0] == 1 && g_pageAt[2] == 1,
          "maptitle: quest log -> world map: the page's two broadcasts as the game, then the title's two, with the new page in place");
    Check(go(3, 0) == 4 && title(2) && g_vm[0xE0] == 0, "maptitle: quest log -> local map: the same");
    Check(go(1, 3) == 2 && pageIds() && g_vm[0xE0] == 3 && g_vm[0x238] == 0x55, "maptitle: map -> quest log: the game's two broadcasts only, the last map kept");
    Check(go(1, 0) == 2 && go(0, 1) == 2 && pageIds(), "maptitle: map -> map: the game's only");
    Check(go(3, 3) == 0 && go(1, 1) == 0, "maptitle: the same page: nothing, as the game");
    {   // review T1: the same change made from inside the open menu gets no title (it would be the journal's heading). A real call through a
        // small function whose return address is put in the place of the two known ones; planted fault: with the game's own addresses
        // back the hook takes that call for an opening and sends the title
        uint8_t* const code = AllocNearGame(64);
        Check(code != nullptr, "maptitle: test code");
        if (code) {
            const uint8_t head[] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0xB8}, tail[] = {0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x28, 0xC3};  // sub rsp,28h; mov rax,fn; call rax; add rsp,28h; ret
            memcpy(code, head, 6), memcpy(code + 6, &s.setPage, 8), memcpy(code + 14, tail, sizeof tail);
            DWORD old;
            VirtualProtect(code, 64, PAGE_EXECUTE_READ, &old);
            FlushInstructionCache(GetCurrentProcess(), code, 64);
            const auto through = reinterpret_cast<void (*)(uint8_t*, uint8_t)>(code);
            auto menu = [&](uint8_t from, uint8_t to) {
                go(from, from);  // the fake view model on that page
                g_nSeen = 0;
                through(g_vm, to);
                return g_nSeen;
            };
            static const uint8_t none = 0;
            for (int i = 0; i < 2; ++i) {
                const uint8_t* ret[2] = {&none, &none};
                ret[i] = code + 16;
                MapTitleTestCallers(ret);
                const int n = menu(3, 1);
                const bool own = pageIds() && g_vm[0xE0] == 1;
                const int direct = go(3, 1);
                MapTitleTestCallers(ret);
                Check(n == 2 && own && direct == 4, i ? "maptitle: quest log -> map by the quest page's button: no title sent, an opening still gets it"
                                                      : "maptitle: quest log -> map by the menu's tab: no title sent, an opening still gets it");
            }
            Check(menu(3, 1) == 4 && title(2), "maptitle: planted fault: the same call not known as the menu's own gets the title");
            FreeOwnCode(code);
        }
    }
    g_turnTo = 3;
    Check(go(3, 1) == 2, "maptitle: a page handler that turned the page again: no title for the page that is gone");
    g_turnTo = -1;
    SetMapTitleFix(false);
    Check(go(3, 1) == 2 && pageIds(), "maptitle: switched off: the game's two broadcasts (the planted fault: no title)");
    SetMapTitleFix(true);
    Check(go(3, 1) == 4 && title(2), "maptitle: switched on again");
    for (int i = 3; i >= 0; --i) {
        memcpy(ids[i], idsWere[i], 12);
        DWORD x;
        VirtualProtect(ids[i], 12, idProt[i], &x);
    }
    LogMapTitleFixStats();
    Check(LogContains("[maptitle] map pages shown after the quest log:"), "maptitle: the stats line");
}

}  // namespace maptitle
