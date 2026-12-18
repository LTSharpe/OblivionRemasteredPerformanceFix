// MapOpenPageFirst self-test (maptouch, S-051), included by selftest.cpp: discovery on the mapped exe, fail closed on changed bytes, then
// the five patched calls and jumps run as the game runs them: the open block's call with its key word in r15, the post inside it, the handler's
// read with a fake view model and the game's own SetCurrentPage. The two calls go to fakes through jumps put on the sites before the
// install, as MapIconBuildOnce's hook sits on the first one in the game.
#pragma once
namespace mapopenpage {

alignas(16) static uint8_t g_vm[0x260];
static int g_seen = 0, g_posts = 0, g_refreshes = 0;
static uint64_t g_arg[4];
static bool g_shows = true;  // the refresh shows the menu
static uint8_t* g_mem = nullptr;
static int g_cell = 1, g_cellAsked = 0;  // the player's cell; how often it was asked for
static void* FakeCell(void*) { return ++g_cellAsked, g_cell ? g_vm : nullptr; }
static void FakeBroadcast(void* self, const void*) { g_seen += self == g_vm + 0x28; }
static uint64_t FakePost(void* bus, void* object, uint64_t id, const void* name, void* handler)
{
    ++g_posts;
    g_arg[0] = reinterpret_cast<uint64_t>(bus), g_arg[1] = reinterpret_cast<uint64_t>(object), g_arg[2] = id, g_arg[3] = reinterpret_cast<uint64_t>(handler);
    return name == g_vm ? 0x77 : 0;
}
alignas(16) static uint8_t g_widget[0x800];
static void* g_containerVt[0x300 / 8];
static void* g_container[1];
static int g_requests = 0, g_vis = -1;
static void FakeRequest(uint8_t* w, const void*) { g_requests += w == g_widget; }
static void FakeVis(void* c, uint8_t v) { if (c == g_container) g_vis = v; }
static uint64_t Post() { return reinterpret_cast<uint64_t (*)(void*, void*, uint64_t, const void*, void*)>(g_mem + 32)(g_vm + 1, g_vm + 2, 3, g_vm, g_vm + 4); }
static uint64_t FakeRefresh()
{
    ++g_refreshes;
    if (g_shows) Post();
    return 0x66;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    MapOpenPageSites s;
    const char* const why = MapOpenPageDiscover(game, &s);
    if (why) printf("    not found: %s\n", why);
    Check(!why, "MapOpenPageFirst: its call sites found by pattern");
    if (why) return;
    if (game.timeDateStamp == 0xF19077A4u)
        Check(s.refresh == game.base + 0x65D95BD && s.post == game.base + 0x656333B && s.read == game.base + 0x4734F6A && s.set == game.base + 0x492D0B0 && s.update == game.base + 0x473928A &&
                  s.page == game.base + 0x4733D46 && s.player == reinterpret_cast<void**>(game.base + 0x941F708) &&
                  reinterpret_cast<uint8_t*>(s.pause) == game.base + 0x6727D50 &&
                  s.handler == game.base + 0x4734F00 && s.pageOff == 0xE0 && s.lastOff == 0x238,
              "MapOpenPageFirst: refresh exe+0x65D95BD, post exe+0x656333B, read exe+0x4734F6A, page messages exe+0x473928A / 0x4733D46, SetCurrentPage exe+0x492D0B0, page +0xE0, last map +0x238, player exe+0x941F708, pause menu exe+0x6727D50");
    if (game.timeDateStamp == 0xF19077A4u)
        Check(s.request == game.base + 0x46A6E29 && s.requestFn == game.base + 0x492A1D0 && s.reqContainer == 0x4D0 && s.reqVisSlot == 0x2C8 && s.reqFlag == 0x780 &&
                  s.reqPos == 0x770 && s.request[0] == 0xE8,
              "MapOpenPageFirst: the map's position request exe+0x492A1D0, its one call exe+0x46A6E29, container +0x4D0, SetVisibility slot +0x2C8, waiting flag +0x780, position +0x770");
    {   // the position request is called from its exec thunk only: every direct call or jump to it
        int calls = 0;
        for (const uint8_t* q = game.text.begin; q + 5 <= game.text.end; ++q)
            if ((q[0] == 0xE8 || q[0] == 0xE9) && RipTarget(q, 1, 5) == s.requestFn) ++calls;
        Check(calls == 1, "MapOpenPageFirst: the map's position request is called from one place only");
    }
    {   // the note travels with the post: there must be no other post of this handler. Every place that takes its address:
        int refs = 0;
        for (const uint8_t* q = game.text.begin; q + 7 <= game.text.end; ++q)
            if ((q[0] == 0x48 || q[0] == 0x4C) && q[1] == 0x8D && (q[2] & 0xC7) == 0x05 && RipTarget(q, 3, 7) == s.handler) ++refs;
        Check(refs == 1, "MapOpenPageFirst: Show_Map_Menu's handler is posted from one place only");
    }
    uint8_t* const site[6] = {s.refresh, s.post, s.read, s.update, s.page, s.request};
    uint8_t stock[6][5];
    for (int i = 0; i < 6; ++i) memcpy(stock[i], site[i], 5);
    auto refused = [&](const uint8_t* at, uint8_t was, uint8_t to, const char* what) {
        const uint8_t orig[1] = {was}, changed[1] = {to};
        const bool setUp = *at == was && WriteCode(const_cast<uint8_t*>(at), changed);
        MapOpenPageInfo x{};
        const bool no = setUp && !InstallMapOpenPageFirst(true);
        if (setUp) WriteCode(const_cast<uint8_t*>(at), orig);
        bool same = true;
        for (int i = 0; i < 6; ++i) same = same && memcmp(site[i], stock[i], 5) == 0;
        Check(no && !MapOpenPageFirstInfo(&x) && same, what);
    };
    refused(s.read + 6, 0x02, 0x03, "MapOpenPageFirst: another page limit in the handler: not installed, nothing written");
    refused(s.set + 17, 0xE0, 0xE8, "MapOpenPageFirst: setter and getter on different fields: not installed, nothing written");
    refused(s.refresh + 0x65D96EE - 0x65D95BD, 0x01, 0x02, "MapOpenPageFirst: another key bit in the open block: not installed, nothing written");
    refused(game.base + (0x4733D2B - 0x4734F00) + (s.handler - game.base), 0x01, 0x00, "MapOpenPageFirst: another rule for the last map page: not installed, nothing written");
    refused(s.refresh + 0x65D961C - 0x65D95BD, 0x01, 0x02, "MapOpenPageFirst: another menu mode in the open block: not installed, nothing written");
    refused(s.refresh + 0x65D962C - 0x65D95BD, 0x00, 0x01, "MapOpenPageFirst: another menu stack test in the open block: not installed, nothing written");
    refused(s.refresh + 0x65D9641 - 0x65D95BD, 0x00, 0x01, "MapOpenPageFirst: another question to the player: not installed, nothing written");
    refused(reinterpret_cast<const uint8_t*>(s.pause) + 7, 0xF5, 0xF6, "MapOpenPageFirst: another menu than the pause menu: not installed, nothing written");
    refused(s.update - 0x473928A + 0x4739271, 0x01, 0x02, "MapOpenPageFirst: another page message handler: not installed, nothing written");
    Check(!InstallMapOpenPageFirst(false), "MapOpenPageFirst: loaded late: not installed");

    uint8_t* const code = AllocNearGame(128);
    Check(code != nullptr, "MapOpenPageFirst: test code");
    if (!code) return;
    const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    void* const fakes[2] = {reinterpret_cast<void*>(&FakeRefresh), reinterpret_cast<void*>(&FakePost)};
    for (int i = 0; i < 2; ++i) memcpy(code + 16 * i, jmp, 6), memcpy(code + 16 * i + 6, &fakes[i], 8);
    // the open block's call: rcx = the key state to hold in r15, rdx = the site's target, r8 = the menus to hold in r14. push r15; push r14; sub rsp,28h;
    // mov r15,rcx; mov r14,r8; call rdx; add rsp,28h; pop r14; pop r15; ret
    const uint8_t block[] = {0x41, 0x57, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x28, 0x4C, 0x8B, 0xF9, 0x4D, 0x8B, 0xF0, 0xFF, 0xD2, 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5E, 0x41, 0x5F, 0xC3};
    memcpy(code + 64, block, sizeof block);
    DWORD old;
    VirtualProtect(code, 128, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), code, 128);
    for (int i = 0; i < 2; ++i) {  // the open block's refresh and the post go to the fakes
        uint8_t* const at = site[i];
        uint8_t c[5] = {0xE8};
        const int32_t r = static_cast<int32_t>(code + 16 * i - (at + 5));
        memcpy(c + 1, &r, 4);
        WriteCode(at, c);
    }
    Check(InstallMapOpenPageFirst(true) && InstallMapOpenPageFirst(true), "MapOpenPageFirst: installed behind another hook on the same call; a second install finds it in place");
    MapOpenPageInfo mi{};
    if (Installed(MapOpenPageFirstInfo(&mi), "MapOpenPageFirst")) {
        g_mem = mi.mem;
        Check(RipTarget(s.refresh, 1, 5) == mi.mem && RipTarget(s.post, 1, 5) == mi.mem + 32 && RipTarget(s.read, 1, 5) == mi.mem + 48 && s.refresh[0] == 0xE8 && s.post[0] == 0xE8 &&
                  s.read[0] == 0xE8 && RipTarget(s.update, 1, 5) == mi.mem + 64 && RipTarget(s.page, 1, 5) == mi.mem + 80 && s.update[0] == 0xE9 && s.page[0] == 0xE9 &&
                  RipTarget(s.request, 1, 5) == mi.mem + 96 && s.request[0] == 0xE8,
              "MapOpenPageFirst: the four calls and two jumps go to our hooks");
        alignas(8) static uint8_t keys[0x100];
        static void* vt[16];
        vt[0x38 / 8] = reinterpret_cast<void*>(&FakeBroadcast);
        const auto refreshAt = reinterpret_cast<uint64_t (*)(uint8_t*, uint8_t*, uint8_t*)>(code + 64);
        // the old engine's menus (mode 1, empty stack) and player, whose pointer in the exe is ours while this runs; the game's own look-up of the pause
        // menu runs on the mapped file's empty tile list: no pause menu
        alignas(8) static uint8_t menus[0x1A0];
        static void* playerVt[0x2E0 / 8];
        static void* player[1];
        playerVt[0x2D8 / 8] = reinterpret_cast<void*>(&FakeCell), player[0] = playerVt;
        menus[0x10] = 1;
        DWORD playerProt = 0;
        VirtualProtect(s.player, 8, PAGE_READWRITE, &playerProt);
        void* const playerWas = *s.player;
        *s.player = player;
        const auto refresh = [&](uint8_t* k, uint8_t* to) { return refreshAt(k, to, menus); };
        const auto handler = reinterpret_cast<uint64_t (*)(uint8_t*)>(mi.mem + 48);
        auto state = [&](uint8_t page, uint8_t last) {
            memset(g_vm, 0, sizeof g_vm);
            void** const v = vt;
            memcpy(g_vm + 0x28, &v, 8);
            g_vm[0xE0] = page, g_vm[0x238] = last;
            g_seen = 0;
        };
        auto open = [&](uint32_t pressed, uint8_t page, uint8_t last) {  // refresh, post, then the handler; returns the page the handler reads
            memcpy(keys + 0x98, &pressed, 4);
            state(page, last);
            const uint64_t r = refresh(keys, mi.mem);
            const uint8_t before = g_vm[0xE0];
            return r == 0x66 && before == page ? static_cast<int>(handler(g_vm) & 0xFF) : -1;
        };
        Check(open(2, 3, 1) == 1 && g_vm[0xE0] == 1 && g_vm[0x238] == 1 && g_seen >= 2, "MapOpenPageFirst: map asked, the quest log left over: world map set before the handler reads it, the game's broadcasts sent");
        Check(open(2, 3, 0) == 0 && g_vm[0xE0] == 0 && g_vm[0x238] == 0, "MapOpenPageFirst: map asked, quest log left over, last map the local one: local map");
        Check(open(2, 0, 1) == 1 && g_vm[0xE0] == 1, "MapOpenPageFirst: the session's first opening (page 0, last map 1): world map");
        Check(open(2, 1, 1) == 1 && g_seen == 0 && open(2, 0, 0) == 0 && g_seen == 0, "MapOpenPageFirst: the right page already: nothing sent");
        Check(open(0xFFFFFFFD, 3, 1) == 3 && g_vm[0xE0] == 3 && g_seen == 0, "MapOpenPageFirst: the quest log asked for: page untouched");
        Check(open(0, 1, 1) == 1 && g_vm[0xE0] == 1 && g_seen == 0, "MapOpenPageFirst: the quest log asked for with a map left over: page untouched");
        // the messages that follow in the same run, as the game posts them: the old engine's left-over page, then Set_Map_Page
        const auto update = reinterpret_cast<void (*)(uint8_t*, uint8_t)>(mi.mem + 64), setPage = reinterpret_cast<void (*)(uint8_t*, uint8_t)>(mi.mem + 80);
        open(2, 3, 1);
        g_seen = 0;
        update(g_vm, 3);
        const bool kept = g_vm[0xE0] == 1 && g_seen == 0;
        setPage(g_vm, 1);
        Check(kept && g_seen == 0 && g_vm[0xE0] == 1, "MapOpenPageFirst: the left-over page's message is left out, Set_Map_Page finds the page set: nothing sent");
        update(g_vm, 3);
        Check(g_vm[0xE0] == 3 && g_seen >= 2, "MapOpenPageFirst: after Set_Map_Page a quest page message goes through");
        open(2, 3, 1);
        update(g_vm, 3);
        update(g_vm, 3);
        Check(g_vm[0xE0] == 3, "MapOpenPageFirst: one message is left out, never a second");
        open(2, 3, 1);
        open(0, 1, 1);
        update(g_vm, 3);
        Check(g_vm[0xE0] == 3, "MapOpenPageFirst: the next opening (the quest log) ends the wait: its message goes through");
        open(2, 1, 1);
        update(g_vm, 3);
        Check(g_vm[0xE0] == 3, "MapOpenPageFirst: no page set early: the message goes through, as in the game");
        state(3, 1);
        setPage(g_vm, 1);
        Check(g_vm[0xE0] == 1, "MapOpenPageFirst: Set_Map_Page alone works as in the game");
        state(3, 1);
        Check((handler(g_vm) & 0xFF) == 3 && g_vm[0xE0] == 3, "MapOpenPageFirst: one note serves one opening only");
        {   // a note whose opening never reached the handler, then an opening after the map's own tab (no refresh): the old note is gone
            const uint32_t map = 2;
            memcpy(keys + 0x98, &map, 4);
            refresh(keys, mi.mem);
            const uint64_t r = Post();
            state(3, 1);
            Check(r == 0x77 && (handler(g_vm) & 0xFF) == 3 && g_vm[0xE0] == 3, "MapOpenPageFirst: a later post without a refresh replaces an unused note");
            g_shows = false;
            refresh(keys, mi.mem);
            g_shows = true;
            Post();
            state(3, 1);
            Check((handler(g_vm) & 0xFF) == 3 && g_vm[0xE0] == 3, "MapOpenPageFirst: a refresh that does not show the menu leaves nothing behind");
        }
        Check(g_arg[0] == reinterpret_cast<uint64_t>(g_vm + 1) && g_arg[1] == reinterpret_cast<uint64_t>(g_vm + 2) && g_arg[2] == 3 && g_arg[3] == reinterpret_cast<uint64_t>(g_vm + 4),
              "MapOpenPageFirst: the post gets its five arguments");
        {   // review K1: refreshes after which the open block does not go on to Set_Map_Page: the note stays off, the page as the game leaves it
            auto left = [&](const char* what) {
                MapOpenPageInfo a{}, b{};
                MapOpenPageFirstInfo(&a);
                const int page = open(2, 3, 1);
                update(g_vm, 3);
                MapOpenPageFirstInfo(&b);
                Check(page == 3 && g_vm[0xE0] == 3 && g_seen == 0 && b.notMap == a.notMap + 1 && b.early == a.early && b.dropped == a.dropped && b.lost == a.lost, what);
            };
            uint32_t* const stack = reinterpret_cast<uint32_t*>(menus + 0x178);
            g_cellAsked = 0;
            stack[0] = 1;
            left("MapOpenPageFirst: the player menu already open (stack top 1): left to the game");
            menus[0x10] = 3;
            left("MapOpenPageFirst: the player menu open and menu mode: left to the game");
            stack[0] = 0x3F5;
            left("MapOpenPageFirst: another menu on the stack: left to the game");
            stack[0] = 0;
            left("MapOpenPageFirst: an empty stack outside mode 1: left to the game");
            Check(g_cellAsked == 0, "MapOpenPageFirst: ... and the player is not asked then, as in the open block");
            menus[0x10] = 1;
            g_cell = 0;
            left("MapOpenPageFirst: the player without a cell: left to the game");
            g_cell = 1;
            *s.player = nullptr;
            left("MapOpenPageFirst: no player: left to the game");
            *s.player = player;
            uint8_t no[3] = {0xB0, 0x01, 0xC3}, was[3];  // mov al,1; ret: the pause menu closing
            uint8_t* const pause = reinterpret_cast<uint8_t*>(s.pause);
            memcpy(was, pause, 3);
            WriteCode(pause, no);
            left("MapOpenPageFirst: the pause menu closing: left to the game");
            WriteCode(pause, was);
            Check(open(2, 3, 1) == 1, "MapOpenPageFirst: ... and back in the normal state the page is set again");
            setPage(g_vm, 1);
            MapOpenPageInfo a{}, b{};
            MapOpenPageFirstInfo(&a);
            open(2, 3, 1);
            open(0, 1, 1);
            MapOpenPageFirstInfo(&b);
            Check(b.lost == a.lost + 1 && LogContains("[mappage] Set_Map_Page did not follow"), "MapOpenPageFirst: an opening without its Set_Map_Page is counted and logged");
        }
        SetMapOpenPageFirst(false);
        Check(open(2, 3, 1) == 3 && g_vm[0xE0] == 3 && g_seen == 0, "MapOpenPageFirst: switched off (the planted fault): the quest log stays, as in the game");
        SetMapOpenPageFirst(true);
        Check(open(2, 3, 1) == 1, "MapOpenPageFirst: switched on again");
        MapOpenPageInfo after{};
        MapOpenPageFirstInfo(&after);
        Check(after.early == 9 && after.right == 3 && after.dropped == 2 && after.notMap == 7 && after.unread == 0 && after.waited == 0 && after.posts == static_cast<uint64_t>(g_posts), "MapOpenPageFirst: the counts");
        {   // the map's position request (mapcentrefix): a widget with a fake container whose SetVisibility is recorded
            const auto request = reinterpret_cast<void (*)(uint8_t*, const void*)>(mi.mem + 96);
            void* const gameRequest = MapOpenPageTestSwapRequest(reinterpret_cast<void*>(&FakeRequest));  // the game's function would read a real widget
            Check(gameRequest == s.requestFn, "MapOpenPageFirst: the hook goes on to the game's position request");
            g_containerVt[s.reqVisSlot / 8] = reinterpret_cast<void*>(&FakeVis), g_container[0] = g_containerVt;
            void* const c = g_container;
            memcpy(g_widget + s.reqContainer, &c, 8);
            const double was[2] = {1.0, 2.0}, now[2] = {-689.1, -1053.5};
            auto widget = [&](uint8_t flag) { memcpy(g_widget + s.reqPos, was, 16), g_widget[s.reqFlag] = flag, g_vis = -1, g_requests = 0; };
            auto untouched = [&](uint8_t flag) { return g_requests == 1 && g_vis == -1 && g_widget[s.reqFlag] == flag && memcmp(g_widget + s.reqPos, was, 16) == 0; };
            setPage(g_vm, 1);
            open(2, 1, 1);
            widget(1), request(g_widget, now);
            Check(untouched(1), "MapOpenPageFirst: position request after an opening without an early page: the game's function");
            Check(open(2, 3, 1) == 1, "MapOpenPageFirst: (an opening with the page set early)");
            widget(0), request(g_widget, now);
            Check(untouched(0), "MapOpenPageFirst: position request, nothing waiting: the game's function");
            widget(1), request(g_widget, now);
            Check(g_requests == 0 && g_vis == 2 && g_widget[s.reqFlag] == 1 && memcmp(g_widget + s.reqPos, now, 16) == 0,
                  "MapOpenPageFirst: a request while one waits, page set early: it waits instead (map hidden, newest position kept, flag set)");
            SetMapOpenPageFirst(false);
            widget(1), request(g_widget, now);
            Check(untouched(1), "MapOpenPageFirst: ... switched off: the game's function");
            SetMapOpenPageFirst(true);
            setPage(g_vm, 1);
            open(2, 1, 1);
            widget(1), request(g_widget, now);
            Check(untouched(1), "MapOpenPageFirst: ... the next opening (page right already) ends it");
            MapOpenPageInfo w{};
            MapOpenPageFirstInfo(&w);
            Check(w.waited == 1, "MapOpenPageFirst: one request made to wait, counted");
            MapOpenPageTestSwapRequest(gameRequest);
        }
        *s.player = playerWas;
        VirtualProtect(s.player, 8, playerProt, &playerProt);
        LogMapOpenPageFirstStats();
        Check(LogContains("[mappage] player menu shown for the map or the quest log:"), "MapOpenPageFirst: the stats line");
    }
    for (int i = 0; i < 6; ++i) WriteCode(site[i], stock[i]);
    FreeOwnCode(code);
}

}  // namespace mapopenpage
