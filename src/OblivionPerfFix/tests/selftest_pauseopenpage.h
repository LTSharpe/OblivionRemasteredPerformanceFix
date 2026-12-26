// PauseOpenPageFirst self-test (pauseopen 2026-12-23, S-051 / S-071), included by selftest.cpp: discovery on the mapped exe, the rule over all inputs,
// fail closed on changed bytes, then the six patched calls run as the game runs them (the open block's registers, the statistics show's post,
// the player menu's show with a fake view model and the game's own SetCurrentPage, the pause and help handlers' page set), and at the
// end the call shared with MapIconBuildOnce in both install orders, both fixes really installed. The old engine's menus are fakes behind the
// game's own look-ups and hide functions.
#pragma once
namespace pauseopenpage {

using namespace opf;
alignas(16) static uint8_t g_vm[0x140];
static uint8_t* g_mem = nullptr;
static int g_sent = 0, g_shows = 0, g_refreshes = 0, g_alls = 0, g_busy = 0, g_cell = 1, g_noteAtShow = 0;
static bool g_postInRefresh = true;
static uint8_t* g_clears = nullptr;  // the "shown" mark the refresh clears: the game's (exe+0x656BA80) posts its show, then hides the other three menus
static void Broadcast(void* self, const void*) { g_sent += self == g_vm + 0x28; }
static uint64_t FakeShow(void* menu) { return ++g_shows, reinterpret_cast<uint64_t>(menu); }  // Menu::Show, the post function's first call
static uint64_t Post() { return reinterpret_cast<uint64_t (*)(void*)>(g_mem + 96)(g_vm + 1); }
static void FakeRefresh()
{
    if (++g_refreshes, g_postInRefresh) Post();
    if (g_clears) *g_clears = 0;
}
static void FakeAll() { ++g_alls, Post(); }
static bool Busy(void*, int) { return g_busy != 0; }
static void* Cell(void*) { return g_cell ? g_vm : nullptr; }
static uint64_t TileType(void*) { return 0x389; }

inline void Run(const GameModule& game)
{
    PauseOpenPageSites s;
    const char* const why = PauseOpenPageDiscover(game, &s);
    if (why) printf("    not found: %s\n", why);
    Check(!why, "PauseOpenPageFirst: its call sites found by pattern");
    if (why) return;
    uint8_t* const b = game.base;
    const bool known = game.timeDateStamp == 0xF19077A4u;
    if (known) {
        Check(s.refresh == b + 0x65D9590 && s.all == b + 0x65D9779 && s.allFn == b + 0x656C200 && s.post == b + 0x679894B && s.show == b + 0x47296CA && s.pauseSet == b + 0x48C3888 &&
                  s.helpSet == b + 0x48C3748 && s.set == b + 0x492D130,
              "PauseOpenPageFirst: refresh exe+0x65D9590, all pages exe+0x65D9779, show post exe+0x679894B, page set exe+0x47296CA, pause / help exe+0x48C3888 / 0x48C3748, SetCurrentPage exe+0x492D130");
        Check(s.ask == b + 0x673EA30 && s.top == b + 0x65DC580 && s.flag == b + 0x94831EC && s.pause == b + 0x6727D50 && s.tileById == b + 0x66F1F80 && s.menuOf == b + 0x66F1F30 &&
                  s.player == reinterpret_cast<uint8_t**>(b + 0x941F708) && s.handler == b + 0x47298E0 && s.handlerCall == b + 0x472995C && s.pageOff == 0x110 && s.visibleOff == 0x112 &&
                  s.widgetsOff == 0x90 && s.nativeClass == reinterpret_cast<uint8_t**>(b + 0x92E8CA8),
              "PauseOpenPageFirst: the block's questions, the menu look-up, player exe+0x941F708, handler exe+0x47298E0, page +0x110, visible +0x112, menu list +0x90, native class exe+0x92E8CA8");
    }
    {   // the note travels with the post: no third place may post this handler (one posts show, one hide)
        int refs = 0;
        for (const uint8_t* q = game.text.begin; q + 7 <= game.text.end; ++q)
            if ((q[0] == 0x48 || q[0] == 0x4C) && q[1] == 0x8D && (q[2] & 0xC7) == 0x05 && RipTarget(q, 3, 7) == s.handler) ++refs;
        Check(refs == 2, "PauseOpenPageFirst: the statistics handler is posted from two places only (show and hide)");
    }
    {   // the rule against the open block's own branches, over all tabs, both key bits and the bits beside them
        int bad = 0, n = 0;
        for (const uint32_t tab : {0u, 1u, 0x3E9u, 0x3EAu, 0x3EBu, 0x3ECu, 0x3FEu, 0x3FFu, 0xFFFFFFFFu})
            for (uint32_t help = 0; help < 8; ++help)
                for (const bool pressed : {false, true}) {
                    int want = 0;                                       // exe+0x65D977E on:
                    if (tab == 0) want = 0;                             // Open_Last_Tab
                    else if (tab != 0x3EB) want = 0;                    // nothing
                    else if (help == 2 || help == 3 || help == 6 || help == 7) want = 5;  // Show_Help_Menu
                    else if (pressed) want = 6;                         // Show_Pause_Menu
                    bad += PauseOpenRule(tab, help, pressed) != want, ++n;
                }
        Check(bad == 0 && n == 144, "PauseOpenPageFirst: the page the block's next message sets, over all inputs");
    }
    constexpr int kSites = 6;
    uint8_t* const site[kSites] = {s.refresh, s.all, s.post, s.show, s.pauseSet, s.helpSet};
    uint8_t stock[kSites][5];
    for (int i = 0; i < kSites; ++i) memcpy(stock[i], site[i], 5);
    const auto restore = [&] {
        for (int i = 0; i < kSites; ++i) WriteCode(site[i], stock[i]);
        PauseOpenPageTestReset();
    };
    auto refused = [&](const uint8_t* at, uint8_t was, uint8_t to, const char* what) {
        const uint8_t orig[1] = {was}, changed[1] = {to};
        const bool setUp = *at == was && WriteCode(const_cast<uint8_t*>(at), changed);
        PauseOpenPageInfo x{};
        const bool no = setUp && !InstallPauseOpenPageFirst(true);
        if (setUp) WriteCode(const_cast<uint8_t*>(at), orig);
        bool same = true;
        for (int i = 0; i < kSites; ++i) same = same && memcmp(site[i], stock[i], 5) == 0;
        Check(no && !PauseOpenPageInfoNow(&x) && same, what);
    };
    if (known) {
        refused(b + 0x65D97C1, 0xA0, 0x98, "PauseOpenPageFirst: another help key in the open block: not installed, nothing written");
        refused(b + 0x65D97FC, 0x1D, 0x1E, "PauseOpenPageFirst: another pause action: not installed, nothing written");
        refused(b + 0x65D961C, 0x01, 0x02, "PauseOpenPageFirst: another menu mode in the open block: not installed, nothing written");
        refused(b + 0x65D95EC, 0x00, 0x01, "PauseOpenPageFirst: another question to the player: not installed, nothing written");
        refused(b + 0x67989D9, 0x01, 0x00, "PauseOpenPageFirst: the post of a hide instead of a show: not installed, nothing written");
        refused(b + 0x472994D, 0x00, 0x01, "PauseOpenPageFirst: the statistics message sets another page: not installed, nothing written");
        refused(b + 0x48C3884, 0x06, 0x04, "PauseOpenPageFirst: the pause message sets another page: not installed, nothing written");
        refused(b + 0x492D142, 0x10, 0x18, "PauseOpenPageFirst: setter and getter on different fields: not installed, nothing written");
        refused(b + 0x66F1F64, 0x89, 0x88, "PauseOpenPageFirst: another menu look-up: not installed, nothing written");
        refused(b + 0x470F3DA, 0x10, 0x08, "PauseOpenPageFirst: another place of the menu object in its entry: not installed, nothing written");
        refused(b + 0x1090C9B, 0x10, 0x18, "PauseOpenPageFirst: the list's value is not asked for its class at +10h: not installed, nothing written");
    }
    Check(!InstallPauseOpenPageFirst(false), "PauseOpenPageFirst: loaded late: not installed");

    uint8_t* const code = AllocNearGame(192);
    Check(code != nullptr, "PauseOpenPageFirst: test code");
    if (!code) return;
    const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    void* const fakes[3] = {reinterpret_cast<void*>(&FakeRefresh), reinterpret_cast<void*>(&FakeAll), reinterpret_cast<void*>(&FakeShow)};
    for (int i = 0; i < 3; ++i) memcpy(code + 16 * i, jmp, 6), memcpy(code + 16 * i + 6, &fakes[i], 8);
    // the open block: rcx = the keys for r15, rdx = the site's target, r8 = the menus for r14, r9d = the tab for edi
    const uint8_t block[] = {0x41, 0x57, 0x41, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x4C, 0x8B, 0xF9, 0x4D, 0x8B, 0xF0, 0x41, 0x8B, 0xF9, 0xFF, 0xD2,
                             0x48, 0x83, 0xC4, 0x20, 0x5F, 0x41, 0x5E, 0x41, 0x5F, 0xC3};
    // the player menu's show: rcx = the view model, dl = the page, r8 = the subsystem for rdi, r9 = the name for rbp, the target on the stack
    const uint8_t show[] = {0x57, 0x55, 0x48, 0x83, 0xEC, 0x28, 0x49, 0x8B, 0xF8, 0x49, 0x8B, 0xE9, 0x48, 0x8B, 0x44, 0x24, 0x60, 0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x28, 0x5D, 0x5F, 0xC3};
    memcpy(code + 64, block, sizeof block), memcpy(code + 112, show, sizeof show);
    DWORD old;
    VirtualProtect(code, 192, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), code, 192);
    const auto redirect = [&](uint8_t* at, const uint8_t* to) {
        uint8_t c[5] = {0xE8};
        const int32_t r = static_cast<int32_t>(to - (at + 5));
        memcpy(c + 1, &r, 4);
        WriteCode(at, c);
    };
    const auto blockAt = reinterpret_cast<void (*)(uint8_t*, uint8_t*, uint8_t*, uint32_t)>(code + 64);
    const auto showAt = reinterpret_cast<void (*)(uint8_t*, uint8_t, uint8_t*, const uint64_t*, uint8_t*)>(code + 112);

    // ---- the old engine's side: keys, menus, player, the three other menus
    alignas(8) static uint8_t keys[0x1A00], menus[0x1A0], player[0x900];
    static void* playerVt[0x368 / 8];
    playerVt[0x360 / 8] = reinterpret_cast<void*>(&Busy), playerVt[0x2D8 / 8] = reinterpret_cast<void*>(&Cell);
    void* const pv = playerVt;
    memcpy(player, &pv, 8);
    menus[0x10] = 1;
    alignas(8) static uint8_t tiles[3][0x90], others[3][0x200];
    static void* tileVt[4];
    static void* otherVt[3][0xB8 / 8];
    static void* table[0x32];
    tileVt[3] = reinterpret_cast<void*>(&TileType);
    constexpr uint32_t kId[3] = {0x3EA, 0x3FE, 0x3FF}, kFlag[3] = {0x9C, 0xAC, 0x1B8}, kHideRva[3] = {0x676D6B0, 0x6775420, 0x6563350};
    for (int i = 0; i < 3; ++i) {
        void *const tv = tileVt, *const ov = otherVt[i], *const m = others[i];
        otherVt[i][0xB0 / 8] = b + kHideRva[i];
        memcpy(tiles[i], &tv, 8), memcpy(tiles[i] + 0x88, &m, 8), memcpy(others[i], &ov, 8);
        table[kId[i] - 0x3E9] = tiles[i];
    }
    uint16_t* const tableN = reinterpret_cast<uint16_t*>(RipTarget(s.tileById + 11, 3, 7));
    void*** const tableAt = reinterpret_cast<void***>(RipTarget(s.tileById + 28, 3, 7));
    DWORD p1 = 0, p2 = 0;
    VirtualProtect(s.player, 8, PAGE_READWRITE, &p1);
    VirtualProtect(tableAt, 16, PAGE_READWRITE, &p2);
    uint8_t* const playerWas = *s.player;
    const uint16_t nWas = *tableN;
    void** const tableWas = *tableAt;
    *s.player = player, *tableN = 0x32, *tableAt = table;

    // ---- the game thread's side: view model, subsystem with its list of menus, the object list. Laid out as in the running game (probe of
    // 2026-12-24): an entry is {native class, name} -> the live menu OBJECT, whose class is at +10h of the object.
    static void* vmVt[16];
    vmVt[0x38 / 8] = reinterpret_cast<void*>(&Broadcast);
    alignas(8) static uint8_t shell[0x100], modShell[0x100], shellCls[0x100], modCls[0x100], native[0x40], otherNative[0x40];
    alignas(8) static uint8_t sub[0x130], entries[3 * 0x20], array[0x40], items[24 * 8];
    static uint8_t* chunk[1];
    const uint64_t name = 0x1234500000077ull;
    shellCls[0x58] = 0x40, modCls[0x58] = 8;  // two class sizes
    const auto object = [](uint8_t* o, int32_t index, const void* cls) { memcpy(o + 0x0C, &index, 4), memcpy(o + 0x10, &cls, 8); };
    object(shell, 6, shellCls), object(modShell, 7, modCls);
    const auto entry = [&](int i, const void* key, uint64_t n, const void* widget) {
        memcpy(entries + 0x20 * i, &key, 8), memcpy(entries + 0x20 * i + 8, &n, 8), memcpy(entries + 0x20 * i + 0x10, &widget, 8);
    };
    const auto menuList = [&](const void* widget, int num) {
        entry(0, native, 0x99, modShell), entry(1, native, name, widget), entry(2, native, 0x98, modShell);
        void* const e = entries;
        memcpy(sub + s.widgetsOff, &e, 8), memcpy(sub + s.widgetsOff + 8, &num, 4);
    };
    menuList(shell, 3);
    DWORD p3 = 0;
    VirtualProtect(s.nativeClass, 8, PAGE_READWRITE, &p3);
    uint8_t* const nativeWas = *s.nativeClass;  // not set in the mapped exe: the game's first question for it makes the class
    *s.nativeClass = native;
    chunk[0] = items;
    void* const ch = chunk;
    const int32_t eight = 8, serial = 77;
    memcpy(array + 0x10, &ch, 8), memcpy(array + 0x24, &eight, 4);
    void* const vmp = g_vm;
    memcpy(items + 24 * 5, &vmp, 8), memcpy(items + 24 * 5 + 16, &serial, 4);
    void *const shellp = shell, *const modp = modShell;
    memcpy(items + 24 * 6, &shellp, 8), memcpy(items + 24 * 7, &modp, 8);
    const auto vm = [&](uint8_t page, uint8_t last, bool visible) {
        memset(g_vm, 0, sizeof g_vm);
        void* const v = vmVt;
        const int32_t five = 5;
        memcpy(g_vm + 0x28, &v, 8), memcpy(g_vm + 0x0C, &five, 4);
        g_vm[0x110] = page, g_vm[0x111] = last, g_vm[0x112] = visible;
        g_sent = 0;
    };

    redirect(s.refresh, code), redirect(s.all, code + 16), redirect(s.post, code + 32);
    Check(InstallPauseOpenPageFirst(true) && InstallPauseOpenPageFirst(true), "PauseOpenPageFirst: installed behind other hooks on its calls; a second install finds it in place");
    PauseOpenPageInfo info{};
    if (Installed(PauseOpenPageInfoNow(&info), "PauseOpenPageFirst")) {
        g_mem = info.mem;
        const auto to = [&](uint8_t* at) { return RipTarget(at, 1, 5); };
        Check(to(s.refresh) == g_mem && to(s.all) == g_mem + 32 && to(s.show) == g_mem + 64 && to(s.post) == g_mem + 96 && to(s.pauseSet) == g_mem + 112 && to(s.helpSet) == g_mem + 112 &&
                  info.all == code + 16,
              "PauseOpenPageFirst: the six calls go to our stubs, the shared one goes on to what it held");
        const uint64_t print = MenuClassPrint(shellCls);
        Check(print != MenuClassPrint(shell) && print != MenuClassPrint(modCls), "PauseOpenPageFirst: (the menu object taken for its class has another fingerprint, as in the game on 2026-12-24)");
        PauseOpenPageTestSet(print, array, true);
        SetPauseOpenPageFirst(1);
        const auto count = [&](int c) {
            PauseOpenPageInfo x{};
            PauseOpenPageInfoNow(&x);
            return static_cast<int>(x.c[c]);
        };
        const auto press = [&](bool help, bool pause) {  // the key state as the game reads it (keyboard: [keys+8] 1, action 1Dh = [keys+80h] 2)
            keys[8] = 1;
            const uint32_t h = help ? 2 : 0, p = pause ? 2 : 0;
            memcpy(keys + 0xA0, &h, 4), memcpy(keys + 0x80, &p, 4);
        };
        const auto oldEngine = [&](bool otherTab, uint32_t tab) {  // the open block: the refresh when another tab was the last one, then all pages
            if (otherTab) blockAt(keys, to(s.refresh), menus, tab);
            blockAt(keys, to(s.all), menus, tab);
        };
        const auto display = [&] {  // the statistics show's message; the game makes the menu visible after its page set
            showAt(g_vm, 0, sub, &name, to(s.show));
            const int page = g_vm[0x110];
            g_vm[0x112] = 1;
            return page;
        };
        const auto message = [&](uint8_t page) { reinterpret_cast<void (*)(uint8_t*, uint8_t)>(to(page == 5 ? s.helpSet : s.pauseSet))(g_vm, page); };

        press(false, true);
        vm(6, 0, false), oldEngine(false, 0x3EB);
        int first = display();
        Check(first == 6 && g_vm[0x111] == 0 && g_sent == 4, "PauseOpenPageFirst: Esc, last tab Statistics: page 0, then 6 before the menu is shown, both through the game's setter with its broadcasts");
        g_sent = 0, message(6);
        Check(g_vm[0x110] == 6 && g_vm[0x111] == 0 && g_sent == 0 && count(kPopEarly) == 1 && count(kPopFollowed) == 1, "PauseOpenPageFirst: Show_Pause_Menu finds the page set: followed, nothing sent; +0x111 = 0 as in the game");
        vm(1, 1, false), oldEngine(true, 0x3EB);
        first = display();
        const int second = display();
        message(6);
        Check(first == 6 && second == 6 && g_vm[0x111] == 0 && count(kPopLeftOut) == 1 && count(kPopFollowed) == 2, "PauseOpenPageFirst: Esc after the inventory: two shows posted, the second one's page 0 left out: the Character page is never shown");
        {   // the first show is handled before the second is posted
            vm(1, 1, false);
            blockAt(keys, to(s.refresh), menus, 0x3EB);
            const int a = display();
            blockAt(keys, to(s.all), menus, 0x3EB);
            const int c = display();
            message(6);
            vm(6, 0, true);
            const int later = display();
            Check(a == 6 && c == 6 && later == 0 && count(kPopLost) == 0, "PauseOpenPageFirst: ... in the other interleaving too, and no note is left over for a later show");
        }
        press(true, true);
        vm(2, 2, false), oldEngine(true, 0x3EB);
        first = display(), message(5);
        Check(first == 5 && g_vm[0x110] == 5 && g_vm[0x111] == 0 && count(kPopFollowed) == 4, "PauseOpenPageFirst: Help: page 5");
        press(false, false);
        vm(6, 0, false), oldEngine(true, 0x3EB);
        Check(display() == 0, "PauseOpenPageFirst: the statistics tab's own key: page 0 as in the game");
        press(false, true);
        vm(6, 0, false), oldEngine(false, 0);
        Check(display() == 0, "PauseOpenPageFirst: \"last tab\": the game's order");
        vm(6, 0, false), Post();
        Check(display() == 0, "PauseOpenPageFirst: a show posted from elsewhere: the game's order");
        vm(6, 0, false), oldEngine(false, 0x3EB), Post();
        Check(display() == 0, "PauseOpenPageFirst: ... and it replaces a note not used yet");
        vm(6, 0, false), oldEngine(false, 0x3EB);
        showAt(g_vm, 1, sub, &name, to(s.show));
        Check(g_vm[0x110] == 1 && g_vm[0x111] == 1, "PauseOpenPageFirst: the inventory's show passes with its page");
        vm(6, 0, true), oldEngine(false, 0x3EB);
        Check(display() == 0 && count(kPopVisible) == 1, "PauseOpenPageFirst: the menu already open: the game's order, counted");
        vm(6, 0, true), message(6);
        Check(count(kPopGame) == 1 && g_vm[0x110] == 6, "PauseOpenPageFirst: a pause message without an early page is the game's, counted");

        // ---- refusals on the old engine's side
        const char* const names[3] = {"PauseOpenPageFirst: the inventory still marked shown: the game's order, counted", "PauseOpenPageFirst: the magic menu still marked shown: the game's order, counted",
                                      "PauseOpenPageFirst: the map still marked shown: the game's order, counted"};
        for (int i = 0; i < 3 && known; ++i) {
            const int before = count(kPopShown);
            others[i][kFlag[i]] = 1;
            vm(6, 0, false), oldEngine(false, 0x3EB);
            Check(display() == 0 && count(kPopShown) == before + 1, names[i]);
            others[i][kFlag[i]] = 0;
        }
        for (int i = 0; i < 3 && known; ++i) {  // the marked menu was the last tab: the refresh clears the mark and posts that menu's hide between the two shows
            static const char* const what[3] = {"PauseOpenPageFirst: the inventory marked shown, cleared by the refresh: both shows in the game's order, in both interleavings, counted once",
                                                "PauseOpenPageFirst: ... the magic menu", "PauseOpenPageFirst: ... the map"};
            const int before = count(kPopShown), early = count(kPopEarly), lost = count(kPopLost);
            uint8_t* const mark = &others[i][kFlag[i]];
            g_clears = mark;
            *mark = 1, vm(1, 1, false), oldEngine(true, 0x3EB);  // the game thread behind: both shows posted before the first is handled
            const int a = display(), c = display();              // the hide's message comes between them: at page 0 it does nothing
            message(6);
            const int once = count(kPopShown) - before;
            *mark = 1, vm(1, 1, false);
            blockAt(keys, to(s.refresh), menus, 0x3EB);
            const int d = display();
            blockAt(keys, to(s.all), menus, 0x3EB);
            const int e = display();
            message(6);
            Check(a == 0 && c == 0 && d == 0 && e == 0 && *mark == 0 && once == 1 && count(kPopEarly) == early && count(kPopLost) == lost, what[i]);
            *mark = 1, vm(1, 1, false), menus[0x10] = 3;  // the refresh runs where the block would stop: the mark still counts if it goes on after all
            blockAt(keys, to(s.refresh), menus, 0x3EB);
            menus[0x10] = 1;
            blockAt(keys, to(s.all), menus, 0x3EB);
            const int f = display();
            message(6);
            g_clears = nullptr;
            vm(6, 0, false), oldEngine(false, 0x3EB);  // the next opening is early again
            const int next = display();
            message(6);
            Check(f == 0 && next == 6 && count(kPopLost) == lost, "PauseOpenPageFirst: ... also if the block would not have gone on; the next opening is early again");
        }
        void* const hideWas = otherVt[1][0xB0 / 8];
        otherVt[1][0xB0 / 8] = b + 0x656C200;
        vm(6, 0, false), oldEngine(false, 0x3EB);
        Check(display() == 0 && count(kPopFlagUnread) == 1, "PauseOpenPageFirst: a menu whose hide is not the game's: the game's order, counted");
        otherVt[1][0xB0 / 8] = nullptr;
        vm(6, 0, false), oldEngine(false, 0x3EB);
        Check(display() == 0 && count(kPopFlagUnread) == 2, "PauseOpenPageFirst: ... an unreadable one too");
        otherVt[1][0xB0 / 8] = hideWas;
        table[kId[0] - 0x3E9] = nullptr;
        vm(6, 0, false), oldEngine(false, 0x3EB);
        first = display(), message(6);
        Check(first == 6, "PauseOpenPageFirst: a menu never made counts as not shown");
        table[kId[0] - 0x3E9] = tiles[0];
        {   // the refresh in a state in which the open block would not go on: no pause page follows
            const auto stays = [&](const char* what) {
                const int before = count(kPopNotGoing), early = count(kPopEarly);
                vm(6, 0, false);
                blockAt(keys, to(s.refresh), menus, 0x3EB);
                Check(display() == 0 && count(kPopNotGoing) == before + 1 && count(kPopEarly) == early, what);
            };
            uint32_t* const stack = reinterpret_cast<uint32_t*>(menus + 0x178);
            menus[0x10] = 3, stays("PauseOpenPageFirst: refresh in another menu mode: no early page"), menus[0x10] = 1;
            stack[0] = 1, stays("PauseOpenPageFirst: refresh with a menu on the stack: no early page"), stack[0] = 0;
            g_cell = 0, stays("PauseOpenPageFirst: refresh, the player without a cell: no early page"), g_cell = 1;
            g_busy = 1, stays("PauseOpenPageFirst: refresh, the player busy: no early page"), g_busy = 0;
            player[0x848] = 1, stays("PauseOpenPageFirst: refresh, the player's other state: no early page"), player[0x848] = 0;
            *s.player = nullptr, stays("PauseOpenPageFirst: refresh, no player: no early page"), *s.player = player;
            DWORD fp = 0;
            VirtualProtect(s.flag, 1, PAGE_READWRITE, &fp);
            const uint8_t flagWas = *s.flag;
            *s.flag = 1, stays("PauseOpenPageFirst: refresh, the block's flag set: no early page"), *s.flag = flagWas;
            VirtualProtect(s.flag, 1, fp, &fp);
            const uint8_t yes[3] = {0xB0, 0x01, 0xC3}, no[3] = {0x30, 0xC0, 0xC3};  // mov al,1; ret / xor al,al; ret
            uint8_t was[3];
            memcpy(was, s.pause, 3);
            WriteCode(s.pause, yes), stays("PauseOpenPageFirst: refresh, the pause menu closing: no early page"), WriteCode(s.pause, was);
            memcpy(was, s.top, 3);
            WriteCode(s.top, no), stays("PauseOpenPageFirst: refresh under another top menu: no early page"), WriteCode(s.top, was);
        }

        // ---- refusals on the game thread
        menuList(modShell, 3);
        vm(6, 0, false), oldEngine(false, 0x3EB);
        Check(display() == 0 && count(kPopOtherClass) == 1 && LogContains("[pausepage] the player menu is not the game's own"), "PauseOpenPageFirst: a UI mod's menu class: the game's order, one log line");
        int noMenu = 0;
        const auto noShell = [&](const char* what) {
            vm(6, 0, false), oldEngine(false, 0x3EB);
            Check(display() == 0 && count(kPopNoClass) == ++noMenu, what);
        };
        const auto stillEarly = [&](const char* what) {
            vm(6, 0, false), oldEngine(false, 0x3EB);
            const int page = display();
            message(6);
            Check(page == 6 && count(kPopNoClass) == noMenu && count(kPopOtherClass) == 1, what);
        };
        menuList(nullptr, 3), noShell("PauseOpenPageFirst: no menu object: the game's order");
        Check(LogContains("[pausepage] the player menu was not found in the game's list of menus (the entry is empty)"), "PauseOpenPageFirst: ... one log line says why");
        menuList(shell, 3), entry(2, native, name, shell), noShell("PauseOpenPageFirst: the menu not told unambiguously: the game's order");
        menuList(shell, 1), noShell("PauseOpenPageFirst: the menu not in the list: the game's order");
        menuList(shell, 3), entry(0, otherNative, name, modShell), stillEarly("PauseOpenPageFirst: same name, other native class in front: the right one is taken, the page is early");
        menuList(modShell, 3), entry(0, otherNative, name, shell);
        vm(6, 0, false), oldEngine(false, 0x3EB);
        Check(display() == 0 && count(kPopOtherClass) == 2, "PauseOpenPageFirst: ... and the game's class under the other native class does not vouch for a UI mod's menu");
        menuList(shell, 3), entry(1, otherNative, name, shell), noShell("PauseOpenPageFirst: the name under another native class only: the game's order");
        const uint64_t freeEntry = 0xFFFFFFFFFFFFFFFFull;  // a freed entry: two list numbers over the class, the old name and object behind them
        menuList(shell, 3), entry(0, nullptr, name, modShell), memcpy(entries, &freeEntry, 8);
        vm(6, 0, false), oldEngine(false, 0x3EB);
        first = display(), message(6);
        Check(first == 6 && count(kPopNoClass) == noMenu, "PauseOpenPageFirst: a freed entry with the same name is passed over");
        menuList(shell, 3), *s.nativeClass = nullptr, noShell("PauseOpenPageFirst: the native class not made yet: the game's order"), *s.nativeClass = native;
        const int32_t dead = 1 << 29, live = 0;
        memcpy(items + 24 * 6 + 8, &dead, 4), noShell("PauseOpenPageFirst: a menu object the game is throwing away: the game's order"), memcpy(items + 24 * 6 + 8, &live, 4);
        object(shell, 6, nullptr), noShell("PauseOpenPageFirst: a menu object without a class: the game's order"), object(shell, 6, shellCls);

        // ---- live switch
        vm(6, 0, false), oldEngine(false, 0x3EB);
        SetPauseOpenPageFirst(0);
        Check(display() == 0, "PauseOpenPageFirst: switched off after the post (the planted fault): the game's order");
        vm(6, 0, false), oldEngine(true, 0x3EB);
        Check(display() == 0, "PauseOpenPageFirst: off: the game's order");
        SetPauseOpenPageFirst(1);
        vm(6, 0, false), oldEngine(true, 0x3EB);
        first = display();
        SetPauseOpenPageFirst(0);
        const int kept = display();
        message(6);
        Check(first == 6 && kept == 6, "PauseOpenPageFirst: switched off between the two shows: the second is still left out");
        SetPauseOpenPageFirst(1);

        // ---- an early page nobody follows
        vm(6, 0, false), oldEngine(false, 0x3EB), display();
        PauseOpenPageFrameEnd(), PauseOpenPageFrameEnd();
        const bool waits = g_vm[0x110] == 6 && count(kPopLost) == 0;
        PauseOpenPageFrameEnd();
        Check(waits && g_vm[0x110] == 0 && count(kPopLost) == 1 && LogContains("was not followed by its menu message"), "PauseOpenPageFirst: not followed within two frames: page 0 put back, counted, logged");
        vm(6, 0, false), oldEngine(true, 0x3EB);
        Check(display() == 0, "PauseOpenPageFirst: ... and out for the session");
        const auto again = [&] { PauseOpenPageTestSet(0, array, true); };
        again();
        vm(6, 0, false), oldEngine(false, 0x3EB), display();
        const int32_t gone = 78;
        memcpy(items + 24 * 5 + 16, &gone, 4);
        for (int i = 0; i < 3; ++i) PauseOpenPageFrameEnd();
        Check(g_vm[0x110] == 6 && count(kPopLost) == 2, "PauseOpenPageFirst: ... a view model that is another object by now is left alone");
        memcpy(items + 24 * 5 + 16, &serial, 4);
        again();
        vm(6, 0, false), oldEngine(false, 0x3EB), display();
        g_vm[0x112] = 0;
        Post();
        Check(display() == 0 && count(kPopLost) == 3, "PauseOpenPageFirst: the menu closed before its message, then shown again: a miss, the new show is the game's");
        again();
        vm(6, 0, false), oldEngine(false, 0x3EB), display(), message(5);
        Check(g_vm[0x110] == 5 && count(kPopLost) == 4, "PauseOpenPageFirst: a message for another page: a miss, the message's page holds");
        again();
        Check(g_refreshes > 0 && g_alls > 0 && Post() == reinterpret_cast<uint64_t>(g_vm + 1), "PauseOpenPageFirst: the post's first call gets its menu and gives back its result");
        LogPauseOpenPageFirstStats();
        Check(LogContains("[pausepage] pause and help menu: page set early"), "PauseOpenPageFirst: the stats line");
    }
    restore();

    // ---- the call shared with MapIconBuildOnce, both fixes really installed, both orders. The update of all pages itself is a fake here
    // (a jump over its first bytes, written after both installs, which check them).
    MapIconBuildOnceSites m;
    if (known && MapIconBuildOnceFind(game, &m) && m.fourth) {
        struct Kept {
            uint8_t* at;
            uint8_t bytes[7];
        };
        std::vector<Kept> kept;
        for (uint8_t* at : {m.ui, m.show, m.page2, m.page4, m.all, m.buildPage, m.buildCur, m.tear, m.inst[0], m.inst[1], m.inst[2], m.inst[3], m.post, m.updBuild, m.setF, m.setS, m.allFn}) {
            Kept k{at, {}};
            memcpy(k.bytes, at, 7);
            kept.push_back(k);
        }
        redirect(s.refresh, code), redirect(s.post, code + 32);
        const bool ours = InstallPauseOpenPageFirst(true), theirs = InstallMapIconBuildOnce(true);
        PauseOpenPageInfo x{};
        PauseOpenPageInfoNow(&x);
        g_mem = x.mem;
        uint8_t* const mapHook = x.all;
        Check(ours && theirs && RipTarget(s.all, 1, 5) == x.mem + 32 && mapHook != b + 0x656C200 && !game.text.Contains(mapHook),
              "PauseOpenPageFirst before MapIconBuildOnce: both installed, our stub keeps the shared call and goes on to the map fix's hook");
        uint8_t toFake[7] = {0xE9, 0, 0, 0, 0, 0x90, 0x90};
        const int32_t r = static_cast<int32_t>(code + 16 - (b + 0x656C200 + 5));
        memcpy(toFake + 1, &r, 4);
        const auto esc = [&](int want, const char* what) {
            PauseOpenPageTestSet(MenuClassPrint(shellCls), array, true);
            const int before = g_alls;
            const uint32_t none = 0, two = 2;
            keys[8] = 1, memcpy(keys + 0xA0, &none, 4), memcpy(keys + 0x80, &two, 4);
            vm(6, 0, false);
            blockAt(keys, RipTarget(s.all, 1, 5), menus, 0x3EB);
            showAt(g_vm, 0, sub, &name, RipTarget(s.show, 1, 5));
            Check(g_alls == before + 1 && g_vm[0x110] == want, what);
            g_vm[0x112] = 1;
            reinterpret_cast<void (*)(uint8_t*, uint8_t)>(RipTarget(s.pauseSet, 1, 5))(g_vm, 6);
        };
        if (ours && theirs) {
            WriteCode(b + 0x656C200, toFake);
            SetPauseOpenPageFirst(1), SetMapIconBuildOnce(1);
            esc(6, "... both on: the update runs once, the page is early");
            SetMapIconBuildOnce(0), esc(6, "... MapIconBuildOnce off: the same");
            SetPauseOpenPageFirst(0), SetMapIconBuildOnce(1), esc(0, "... PauseOpenPageFirst off: the update runs once, the game's order");
            // the other order (the one in the game): the map fix holds the call, ours comes second
            for (const Kept& k : kept)
                if (k.at == m.allFn) WriteCode(k.at, k.bytes);
            restore();
            redirect(s.all, mapHook), redirect(s.refresh, code), redirect(s.post, code + 32);
            const bool second = InstallPauseOpenPageFirst(true);
            PauseOpenPageInfoNow(&x);
            g_mem = x.mem;
            Check(second && x.all == mapHook && RipTarget(s.all, 1, 5) == x.mem + 32, "PauseOpenPageFirst after MapIconBuildOnce: our stub on the shared call goes on to the map fix's hook");
            WriteCode(b + 0x656C200, toFake);
            SetPauseOpenPageFirst(1), SetMapIconBuildOnce(1);
            esc(6, "... both on: the update runs once, the page is early");
            SetMapIconBuildOnce(0), esc(6, "... MapIconBuildOnce off: the same");
            SetPauseOpenPageFirst(0), SetMapIconBuildOnce(1), esc(0, "... PauseOpenPageFirst off: the update runs once, the game's order");
        }
        SetMapIconBuildOnce(0);
        restore();
        bool back = true;
        for (const Kept& k : kept) WriteCode(k.at, k.bytes), back = back && memcmp(k.at, k.bytes, 7) == 0;
        Check(back, "PauseOpenPageFirst: (the game's bytes are back)");
    }
    *s.player = playerWas, *tableN = nWas, *tableAt = tableWas, *s.nativeClass = nativeWas;
    VirtualProtect(s.nativeClass, 8, p3, &p3);
    VirtualProtect(tableAt, 16, p2, &p2);
    VirtualProtect(s.player, 8, p1, &p1);
    FreeOwnCode(code);
}

}  // namespace pauseopenpage
