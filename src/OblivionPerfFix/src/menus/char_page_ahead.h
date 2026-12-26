// CharPageAhead (S-051, worker charpage 2026-12-23; public tree, default 0): the Character page and its skill rows made ahead.
// Part of menu_pageahead.cpp (included there once, inside namespace opf): it uses that file's create hook, bind hold, fresh image,
// class fingerprints and idle rule. Not a header for others.
//
// What the game does: the player menu throws its pages away at every close. When the Character page is wanted again (its key, a click
// on its tab), the menu's script creates it: UUserWidget::CreateInstanceInternal, 7-12 ms in our logs. While the page is set up, the
// script of its third part (WBP_ModernMenu_StatsPage3_C) empties the skill list and makes a new row per skill and heading with
// UGameplayStatics::SpawnObject (UE 5.3 GameplayStatics.cpp: NewObject, no Initialize); it writes the row's data into it and adds it to
// the list, where the row is initialised, gets its Slate and runs its Construct, which writes name, icon and value.
//
// The key keeps one set: a spare page and spare rows whose Outer is that page's third part, objects only (no Slate, no Construct, no
// data, nothing shown). At the create the game gets the spare page, at each SpawnObject a spare row. Everything the game does with its
// own new object it then does with ours, in the same frame and order, so every value is written by the game at that opening: nothing
// filled is ever kept.
//
// What differs from the game: page and row were initialised earlier (UE 5.3 UserWidget.cpp Initialize: player context from the
// nearest outer user widget, the class's widget tree instanced; a row's before instead of after its data was written, which the row's
// script has no event for), and their object names carry other numbers.
//
// Made where:  behind a loading screen after the pages of the other keys: the page in one frame, then rows (8 ms per frame, 2 ms once
//              the screen fades); in quiet frames of the open player menu, after the frame's picture and before the frame-rate cap's
//              wait: the page (the map page's rule), then rows (3 ms per frame), also for the page in use while it is shown (its
//              skill part fills the list again when it is opened); in calm frames of the world: one row per frame, never a page.
//              One piece per frame over this key and the map's.
// Handed out:  same class, outer, world, player, no name; inside the menu's push take, or with the menu alive, its page the Character
//              page and its STATSMENU empty (a tab click); the spare unchanged since it was made (image, no Slate, input type, input
//              component, room for its key events). A row: its class, its outer, its own bytes unchanged, no Slate.
// Let go:      loading screen, another world, a setting that can matter here (SettingsChangeCount, char_page_sites.cpp), another input type,
//              the game made its own page, the key off. Rows of the page in use when the menu gives that page up: a row holds its page
//              alive through its outer, so they must not wait for the page to die. A drop clears the root flag, nothing else.
//              After a setting or an input switch the page is made again on the same menu page, a second after the last change.
// Only the game's own classes: the fingerprints of menu, page class, page tree and row class are on a list (kPrints); rows ask for all four.
// RAM: the set is refused what would take all spares together over MenuPageAheadMB, the map's page and icons still to be made included,
//              and gives way when the others grow past it later (sizes per unit are estimates).
namespace {
namespace ch {
constexpr int kMaxRows = 46;      // two fills of the list
constexpr int kRowsStart = 23;    // the game's list: 21 skills and 2 headings; replaced by the number seen
constexpr int kPageCharacter = 0;
constexpr double kMenuRowsMs = 3, kLoadRowsMs = 8, kFadeRowsMs = 2;
constexpr double kRowStartMs = 0.5;   // before a row was timed (0.35 ms expected)
constexpr double kWorldCalmMs = 14, kRedMs = 28;  // as MenuHintAhead's
constexpr uint64_t kAgainUs = 1000000;

// the game's own classes (build 19115871, no mod): read from the lab log of the hidden run test1225 "pages" (2026-12-24)
struct Print {
    uint64_t shell, pageCls, page, row;
};
constexpr Print kPrints[] = {{0xBCD7EB0EA821AFAAull, 0xB7A5E117A7E2DFE5ull, 0x41E481BAFB35616Cull, 0x82C2C86CC9021101ull}};

struct RowSet {
    Weak p3;                    // the rows' outer: the page's third part
    void* page = nullptr;       // that page
    Weak row[kMaxRows];
    uint64_t sig[kMaxRows] = {};
    int n = 0;
    bool checked = false;       // the set's first row was tested for key events
    uint32_t epoch = 0;
    int input = -1;
};
struct St {
    NameId nP3, nRow, nSettings, nPopup[3], nRebind;
    Args args;
    bool fromShell = false;     // args read from the player menu, no opening seen yet
    bool no = false;            // the menu names another page class: nothing is made this session
    const void* printCls = nullptr;
    const void* printShell = nullptr;
    uint64_t shellPrint = 0, clsPrint = 0, pagePrint = 0, rowPrint = 0;
    bool printLogged = false, listLogged = false;
    Spare sp;
    RowSet held, open;          // the rows of the spare page, those of the page in use
    Weak rowCls, lastP3;
    bool stopped = false, rowsOff = false;
    bool triedLoad = false;
    uint64_t frame = 1, askFrame = 0, nameFrame = 0;
    int asked = 0, most = 0;    // rows asked for one page in one frame: now, the most seen
    int menuPage = -1;
    uint64_t menuPageUs = 0, madeUs = 0;
    void* menuWorld = nullptr;
    bool tried = false, noRoomNoted = false;  // per page shown
    uint64_t changeUs = 0;      // the set was let go for a setting or input switch: when the last change came (0 = made again since)
    uint32_t changeEpoch = 0;
    IdleEstimate est;
    double loadMs = 0, rowMs = kRowStartMs, lastMs = 0, lastHandMs = 0, lastRowMs = 0;
    bool madeInPlay = false;    // something was made since the last frame end (menu or world)
    uint64_t pages = 0, menuPages = 0, used = 0, stock = 0, rows = 0, rowsUsed = 0, rowsStock = 0, rowBad = 0, noRoom = 0, noMemory = 0,
             dropsLoad = 0, dropsWorld = 0, dropsSetting = 0, dropsInput = 0, dropsStock = 0, dropsOther = 0, dropsOld = 0, rowsLet = 0,
             longFrames = 0, logged = 0;
    const char* lastWhy = "";
};
St st;
std::atomic<int> g_rowsFixed{0};
// self-test seams
void* testStats = nullptr;      // the menu's STATSMENU
bool testShell = false;         // the menu alive with Slate
bool testPopup = false;
uint32_t testEpoch = 0;
int testInput = 0;
void* testSlate = nullptr;      // the one object that has Slate
void* (*testRow)(void* outer) = nullptr;
uint64_t (*testSig)(void* row) = nullptr;
double testRowMs = -1;
void* testP3 = nullptr;         // the third part of the made page
const Print* testPrint = nullptr;
int testIcons = 0;

int Mode() { return g_charMode.load(std::memory_order_relaxed); }
bool On() { return Mode() != 0; }
bool Making() { return Mode() >= 1 && Mode() <= 3 && !st.stopped && !st.no; }  // 4 (lab): times only
bool Holds() { return st.sp.w.obj || st.held.n || st.open.n; }
int Depth() { return g_testDepth >= 0 ? g_testDepth : MenuPrebuildShellTakeDepth(); }
bool Slate(void* w) { return g_testOn ? (w && w == testSlate) : HasSlate(w); }
int Input(void* w) { return g_testOn ? testInput : InputTypeOf(w); }
// a setting that can matter to this page was changed; without the setter's call found: the settings page was built (the older keys' rule)
uint32_t Epoch() { return g_testOn ? testEpoch : SettingsChangeCounted() ? SettingsChangeCount() : MenuPrebuildSettingsEpoch(); }
int Want()
{
    const int fixed = g_rowsFixed.load(std::memory_order_relaxed);
    const int n = fixed > 0 ? fixed : st.most > 0 ? st.most : kRowsStart;
    return n < kMaxRows ? n : kMaxRows;
}
void Names()
{
    if (g_testOn || !g.fname) return;
    if (!st.nP3.valid()) g.fname(&st.nP3, L"WBP_ModernMenu_StatsPage3_C", 0);  // 0 until the class is loaded
    if (!st.nRow.valid()) g.fname(&st.nRow, L"WBP_ModernMenu_StatsSkillEntry_C", 0);
    if (!st.nSettings.valid()) g.fname(&st.nSettings, L"SettingsMenu", 0);
    if (!st.nPopup[0].valid()) g.fname(&st.nPopup[0], L"CurrentSaveLoadPopup", 0);
    if (!st.nPopup[1].valid()) g.fname(&st.nPopup[1], L"CurrentSettingsValidationPopup", 0);
    if (!st.nPopup[2].valid()) g.fname(&st.nPopup[2], L"CurrentSettingsTimedPopup", 0);
    if (!st.nRebind.valid()) g.fname(&st.nRebind, L"RebindListenState", 0);
}

// ---- the player menu's state
bool ShellUp()  // the player menu seen last is alive and has Slate
{
    if (g_testOn) return testShell;
    void* const s = MenuPrebuildShellSeen();
    return s && HasSlate(s);
}
bool StatsNow(void** page)  // the menu's Character page object (nullptr: none); false = not readable
{
    if (g_testOn) return *page = testStats, testShell;
    static const uint8_t* cls = nullptr;
    static int off = -1;
    void* const s = MenuPrebuildShellSeen();
    const uint8_t* const c = Ptr(s, kObjClass);
    if (!c) return false;
    if (c != cls) {
        if (!PagePropNames() || !g_nPageProp[kStats].valid()) return false;
        cls = c, off = PropOffset(c, g_nPageProp[kStats]);
    }
    return off >= 0 && Rd(static_cast<uint8_t*>(s) + off, page);
}
// the game makes its Character page for the player menu now: inside the menu's push take, or (a tab click, UpdateCurrentPage in the menu's
// tick, which sets CurrentPage first) with the menu up, its page the Character page and none there yet
bool Here()
{
    if (Depth() > 0) return true;
    void* page = nullptr;
    return ShellUp() && MenuPageNow() == kPageCharacter && StatsNow(&page) && !page;
}
// System is shown: is no question open there and no key being set? Not readable = no.
bool SystemFree()
{
    if (g_testOn) return !testPopup;
    void* const s = MenuPrebuildShellSeen();
    const int so = s && st.nSettings.valid() ? PropOffset(Ptr(s, kObjClass), st.nSettings) : -1;
    uint8_t* const menu = so >= 0 ? Ptr(s, static_cast<size_t>(so)) : nullptr;
    const uint8_t* const c = Ptr(menu, kObjClass);
    static const uint8_t* cls = nullptr;
    static int off[4] = {-1, -1, -1, -1};
    if (!c) return false;
    if (c != cls) {
        for (int i = 0; i < 4; ++i) {
            const NameId& n = i < 3 ? st.nPopup[i] : st.nRebind;
            if (!n.valid()) return false;
            off[i] = PropOffset(c, n);
        }
        cls = c;
    }
    for (int i = 0; i < 3; ++i) {
        void* p = nullptr;
        if (off[i] < 0 || !Rd(menu + off[i], &p) || p) return false;
    }
    uint8_t rebind = 1;
    return off[3] >= 0 && Rd(menu + off[3], &rebind) && rebind == 0;
}
void NotePage()
{
    const int page = On() ? MenuPageNow() : -1;
    if (page == st.menuPage) return;
    st.menuPage = page;
    if (page < 0) return;
    st.menuPageUs = NowUs();
    st.menuWorld = st.args.known ? WorldNow(st.args.lp.obj) : nullptr;
    st.tried = false, st.noRoomNoted = false;  // one try per page shown (a refusal for lack of room is not a try)
}

// ---- memory: all spares together (estimates in MB; none was measured on its own)
constexpr double kMapMb = 6, kIconMb = 0.04, kHintMb = 0.07, kPageMb = 5, kRowMb = 0.2;
double LedgerMb(int maps, int icons, int hints, int pages, int rows) { return maps * kMapMb + icons * kIconMb + hints * kHintMb + pages * kPageMb + rows * kRowMb; }
// all spares now; the map's page also while it is only going to be made again, its icons with those a loading screen still has to make
double LedgerNow()
{
    const int others = (g.spare[kInv].w.obj != nullptr) + (g.spare[kMagic].w.obj != nullptr);
    const bool map = g.spare[kMap].w.obj || (g_mapMode.load(std::memory_order_relaxed) != 0 && !g.mapStopped && !g.stopped);
    return LedgerMb(map, g_testOn ? testIcons : MapIconsAhead(), hn::h.n + pt::HintsHeld() + ca::HintsHeld(), others + (st.sp.w.obj != nullptr), st.held.n + st.open.n + ca::RowsHeld()) + ca::SlateMb();
}
bool Room(double mb)
{
    if (LedgerNow() + mb <= g_capMb.load(std::memory_order_relaxed)) return true;
    ++st.noMemory;
    return false;
}

// ---- the list of the game's own classes
bool OnList(bool (*fits)(const Print&))
{
    if (Mode() >= 2) return true;  // lab: any class, logged
    if (testPrint) return fits(*testPrint);
    for (const Print& p : kPrints)
        if (p.page && fits(p)) return true;
    return false;
}
bool PageClassOk() { return OnList([](const Print& p) { return p.shell == st.shellPrint && p.pageCls == st.clsPrint && (!st.pagePrint || p.page == st.pagePrint); }); }
bool PageTreeOk(uint64_t print)
{
    if (st.pagePrint && print != st.pagePrint) return false;  // not as the game's own of this session
    static uint64_t now;
    now = print;
    return OnList([](const Print& p) { return p.shell == st.shellPrint && p.page == now; });
}
// rows only for a page that is the game's own too: all four values of one entry
bool RowClassOk()
{
    return OnList([](const Print& p) { return st.pagePrint && p.shell == st.shellPrint && p.pageCls == st.clsPrint && p.page == st.pagePrint && p.row == st.rowPrint; });
}
void ReadPrints(const void* shell, const void* cls)
{
    const uint8_t* const sc = Ptr(shell, kObjClass);
    if (sc && sc != st.printShell) st.printShell = sc, st.shellPrint = ClassPrint(sc);
    if (cls != st.printCls) st.printCls = cls, st.clsPrint = ClassPrint(static_cast<const uint8_t*>(cls)), st.pagePrint = 0;
}
void LogPrints()
{
    if (st.printLogged || !st.rowPrint || !st.pagePrint) return;
    st.printLogged = true;
    Log("[charpage] fingerprints: menu %016llX, page class %016llX, page %016llX, skill row %016llX (%s)", static_cast<unsigned long long>(st.shellPrint),
        static_cast<unsigned long long>(st.clsPrint), static_cast<unsigned long long>(st.pagePrint), static_cast<unsigned long long>(st.rowPrint),
        Mode() >= 2 ? "lab: any is taken" : PageClassOk() && PageTreeOk(st.pagePrint) && RowClassOk() ? "on the list" : "NOT on the list: the game makes page and rows itself");
}

// ---- letting go: the root flag only
void DropRows(RowSet& s)
{
    for (int i = 0; i < s.n; ++i) SetRoot(s.row[i], false);
    st.rowsLet += static_cast<uint64_t>(s.n);
    s = RowSet{};
}
void DropSet(uint64_t* counter, const char* why)
{
    if (st.held.n) DropRows(st.held);
    st.held = RowSet{};
    if (!st.sp.w.obj) return;
    FreeBinds(st.sp.bind);
    SetRoot(st.sp.w, false);
    st.sp = Spare{};
    ++*counter;
    if (Mode() >= 2) Log("[charpage] spare page let go (%s)", why);
}

// the other keys' parts grew after this set was made (the number of map icons was not known yet, the limit was lowered): this set gives way
void KeepToLimit()
{
    const auto over = [] { return LedgerNow() > g_capMb.load(std::memory_order_relaxed) + 0.01; };
    if (!Holds() || !over()) return;
    for (RowSet* s : {&st.held, &st.open})
        while (s->n && over()) SetRoot(s->row[--s->n], false), ++st.rowsLet;
    st.lastWhy = "the spares' memory limit (MenuPageAheadMB)";
    if (st.sp.w.obj && over()) DropSet(&st.dropsOther, st.lastWhy);
}

// ---- the rows
uint64_t RowSig(void* row)
{
    if (testSig) return testSig(row);
    int32_t size = 0;
    if (!Rd(Ptr(row, kObjClass) + kStructSize, &size) || size < 0x30 || size > 0x10000) return 0;
    uint64_t h = 0xBB67AE8584CAA73Bull;
    __try {
        for (int o = kObjClass; o + 8 <= size; o += 8) h = Mix(h, *reinterpret_cast<const uint64_t*>(static_cast<uint8_t*>(row) + o));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return h;
}
void* NewRow(void* outer)  // SpawnObject and the row's Initialize (the game's comes with its Slate); own creates: the hooks stay out
{
    if (testRow) return testRow(outer);
    void* const r = SpawnObjectPlain(st.rowCls.obj, outer);
    if (!r) return nullptr;
    void* const* const vt = static_cast<void* const*>(static_cast<void*>(Ptr(r, 0)));
    void* fn = nullptr;
    const int slot = WidgetInitializeSlot();
    if (slot <= 0 || !vt || !Rd(reinterpret_cast<const uint8_t*>(vt) + slot, &fn) || !Game().text.Contains(fn)) return nullptr;
    reinterpret_cast<bool (*)(void*)>(fn)(r);
    return r;
}
bool RowsReady()
{
    if (st.rowsOff || !st.rowCls.obj || !RowClassOk()) return false;
    return g_testOn || (SpawnObjectKnown() && WidgetInitializeSlot() > 0 && LiveArg(st.rowCls));
}
const char* RowsOff(const char* why)  // not tried again: each try would leave an object behind for the garbage collection
{
    st.rowsOff = true;
    Log("[charpage] skill rows are not made ahead any more in this session: %s", why);
    return why;
}
const char* MakeRow(RowSet& s)  // nullptr = made
{
    if (!LiveArg(s.p3)) return "the page's skill part is gone";
    if (s.n && s.epoch != Epoch()) return "a setting was changed since the first row";  // let go at the frame end
    const bool first = !s.checked;
    int size = 0;
    uint8_t* const comp = first ? MapComp(st.args.lp.obj, &size) : nullptr;
    if (first && !SnapComp(comp, size, g_snap)) return "the input component cannot be compared";
    g.building = true;
    void* const r = NewRow(s.p3.obj);
    g.building = false;
    if (!r) return RowsOff("the row could not be made or set up (another mod in its function table?)");
    if (first) {  // a row that takes keys, or that writes to its waiting page, is not what was read: no rows this session
        BindStash b;
        const char* why = HoldBinds(g_snap, &b);
        const bool binds = b.n > 0;
        FreeBinds(b);
        if (!why && binds) why = "a row binds key events";
        if (!why && &s == &st.held && !ImageSame(st.sp.w.obj, st.sp.image, st.sp.treeN, g_charImg)) why = "making a row changes the waiting page";
        if (why) return RowsOff(why);
        s.checked = true;
    }
    if (!s.n) s.epoch = Epoch(), s.input = Input(r);
    const Weak w = RefOrTest(r);
    const uint64_t sig = RowSig(r);
    if (!w.obj || !sig || !SetRoot(w, true)) return RowsOff("the new row is not in the object array");
    s.row[s.n] = w, s.sig[s.n] = sig, ++s.n;
    ++st.rows;
    return nullptr;
}
// rows for a set, at most budgetMs, the frame (frameMs so far) staying under limitMs; returns how many
int RowsStep(RowSet& s, double budgetMs, double frameMs, double limitMs, int most = kMaxRows)
{
    int made = 0;
    for (double spent = 0; made < most && s.n < Want() && s.p3.obj && RowsReady(); ++made) {
        const double est = kIdleMargin * st.rowMs;
        if (spent + est > budgetMs || frameMs + spent + est > limitMs || !Room(kRowMb)) break;
        const uint64_t t0 = NowUs();
        const char* const why = MakeRow(s);
        const double ms = g_testOn && testRowMs >= 0 ? testRowMs : static_cast<double>(NowUs() - t0) / 1000.0;
        spent += ms;
        st.lastRowMs = ms;
        st.rowMs = std::max(ms, 0.8 * st.rowMs);  // the slowest of the last few
        if (why) {
            st.lastWhy = why;
            if (Mode() >= 2) Log("[charpage] row not made: %s", why);
            break;
        }
    }
    if (made && Mode() >= 2 && s.n == Want())
        Log("[charpage] %d rows ready for the %s page (last %.2f ms)", s.n, &s == &st.held ? "waiting" : "open", st.lastRowMs);
    return made;
}
// the script asks for an object (UGameplayStatics::SpawnObject's one call from scripts); nullptr = the game makes it
void* Row(void* cls, void* outer)
{
    if (!On() || g.building || !cls || !outer || !IsGt()) return nullptr;
    if (cls != st.rowCls.obj || !LiveArg(st.rowCls)) {
        if (!g_testOn) {
            if (!st.nRow.valid() || !st.nP3.valid()) Names();
            if (!st.nRow.valid() || !(NameOf(cls) == st.nRow) || !st.nP3.valid() || !(NameOf(Ptr(outer, kObjClass)) == st.nP3)) return nullptr;
        } else if (outer != testP3) {
            return nullptr;
        }
        st.rowCls = RefOrTest(cls);
        st.rowPrint = ClassPrint(static_cast<const uint8_t*>(cls));
        LogPrints();
    }
    if (st.lastP3.obj != outer || st.askFrame != st.frame) st.asked = 0, st.askFrame = st.frame, st.lastP3 = RefOrTest(outer);
    st.most = std::max(st.most, ++st.asked);
    RowSet& s = st.open;
    while (s.n && outer == s.p3.obj && Making() && RowClassOk()) {
        const Weak w = s.row[s.n - 1];
        const uint64_t sig = s.sig[--s.n];
        SetRoot(w, false);  // from here the script and the list hold it, as its own new row
        if (Live(w) && !Slate(w.obj) && RowSig(w.obj) == sig && s.epoch == Epoch()) {
            ++st.rowsUsed;
            return w.obj;
        }
        ++st.rowBad;
    }
    ++st.rowsStock;
    return nullptr;
}

// ---- the page
// the arguments of the create from the player menu, at a loading screen's start (as MapPageAhead's FirstArgs); nullptr = read
const char* ReadArgs()
{
    if (!PagePropNames() || (!g_testOn && (!g_nPageProp[kStats].valid() || !g_nGameInst.valid() || !g_nLocalPlayers.valid()))) return "a name is not known yet";
    void* const shell = MenuPrebuildShellSeen();
    if (!shell) return "the game has not made its player menu yet";
    const uint8_t* const sc = Ptr(shell, kObjClass);
    uint8_t* const cls = ShellPageClass(sc, kStats);
    if (!cls) return st.no = true, "the player menu has another Character page class (a UI mod?)";
    Args a;
    a.cls = RefOrTest(cls);
    if (const char* const why = ShellOwner(shell, sc, &a)) return why;
    a.known = true;
    st.args = a;
    st.fromShell = true;
    ReadPrints(shell, cls);
    return nullptr;
}
void* FindP3(int n)  // in the tree the last walk left in g_tree (n objects); exactly one
{
    if (g_testOn) return testP3;
    void* found = nullptr;
    if (!st.nP3.valid()) return nullptr;
    for (int i = 0; i < n; ++i)
        if (g_tree[i] && NameOf(Ptr(g_tree[i], kObjClass)) == st.nP3) {
            if (found) return nullptr;
            found = g_tree[i];
        }
    return found;
}
const char* BuildPage(bool inMenu)  // nullptr = made, kWaitWorld = not yet (no try), else why not
{
    Args& a = st.args;
    if (!a.known) return "the page's arguments are not known yet";
    if (!g_testOn) {
        if (!LiveArg(a.outer) || !LiveArg(a.cls) || !LiveArg(a.lp)) return a.known = false, "recorded outer / class / local player gone";
        if (!InputComponentNow(a.lp.obj)) return "the player controller's InputComponent is not readable";
    }
    void* const w = WorldNow(a.lp.obj);
    if (inMenu) {
        if (!w || w != st.menuWorld) return "not in the world this menu was opened in";
    } else if (!w || (w == g.worldAtStart && !StreamBehindDestinationUp()) || (g.nTransition.valid() && !g_testOn && NameOf(w) == g.nTransition)) {
        return kWaitWorld;
    }
    const Weak ww = RefOrTest(w);
    if (!ww.obj) return kWaitWorld;
    if (!PageClassOk()) {
        if (!st.listLogged)
            Log("[charpage] no page is made ahead: menu %016llX with page class %016llX is not on the list of the game's own (or their values are not known yet)",
                static_cast<unsigned long long>(st.shellPrint), static_cast<unsigned long long>(st.clsPrint));
        st.listLogged = true;
        return "the menu's or the page's class is not on the list";
    }
    if (!Room(kPageMb)) return "the spares' memory limit (MenuPageAheadMB)";
    int size = 0;
    uint8_t* const comp = MapComp(a.lp.obj, &size);
    if (!SnapComp(comp, size, g_snap)) return "the input component cannot be compared";
    const size_t m0 = PrivateBytes();
    const uint64_t t0 = NowUs();
    g.building = true;
    void* const obj = g_testMake ? g_testMake(kStats) : g.orig(a.outer.obj, a.cls.obj, 0, w, a.lp.obj);
    g.building = false;
    const uint64_t t1 = NowUs();
    if (!obj) return "CreateInstanceInternal returned nothing";
    Spare s;
    if (const char* why = HoldBinds(g_snap, &s.bind)) {
        st.stopped = true;  // the page stays unrooted: garbage, as a closed one
        Log("[charpage] page made ahead but not kept: %s; off for this session", why);
        return why;
    }
    Names();
    s.print = TreePrint(obj);
    if (!PageTreeOk(s.print)) {
        FreeBinds(s.bind);
        st.stopped = true;
        Log("[charpage] page made ahead but not kept: its parts (%016llX) are not the game's own (a UI mod?); off for this session", static_cast<unsigned long long>(s.print));
        return "the made page's parts are not the game's own";
    }
    s.image = ImageOf(obj, &s.treeN, g_charImg);
    if (g_treeCut) {
        FreeBinds(s.bind);
        st.stopped = true;
        Log("[charpage] page made ahead but not kept: its tree is larger than the walk's limit; off for this session");
        return "the page's tree is larger than the walk's limit";
    }
    void* const p3 = FindP3(s.treeN);
    if (!st.pagePrint) st.pagePrint = s.print, LogPrints();
    const uint64_t t2 = NowUs();
    s.w = RefOrTest(obj);
    s.outer = a.outer, s.cls = a.cls, s.world = ww, s.lp = a.lp;
    if (!s.w.obj || !SetRoot(s.w, true)) {
        FreeBinds(s.bind);
        return "the new page is not in the object array";
    }
    s.epoch = Epoch(), s.input = Input(obj), s.inputComp = RefOrTest(InputComponentNow(a.lp.obj)), s.idle = inMenu;
    s.ms = static_cast<double>(t2 - t0) / 1000.0;
    s.mb = (static_cast<double>(PrivateBytes()) - static_cast<double>(m0)) / (1024.0 * 1024.0);
    st.sp = s;
    st.held = RowSet{};
    st.held.page = obj;
    if (p3) st.held.p3 = RefOrTest(p3);
    st.madeUs = NowUs(), st.lastMs = s.ms;
    ++st.pages, st.menuPages += inMenu;
    if (!inMenu) st.loadMs = s.ms;
    if (Mode() >= 2 || st.pages <= 3)
        Log("[charpage] page made ahead %s: %.2f ms (create %.2f), %d objects, %d key events held, skill part %s, fingerprint %016llX, %+.1f MB private (process)",
            inMenu ? "in the open menu" : "behind the loading screen", s.ms, static_cast<double>(t1 - t0) / 1000.0, s.treeN, s.bind.n, p3 ? "found" : "NOT found (no rows)",
            static_cast<unsigned long long>(s.print), s.mb);
    return nullptr;
}
const char* Why(void* outer, void* cls, uint64_t name, void* world, void* lp)  // nullptr = hand out
{
    const Spare& s = st.sp;
    if (!Making()) return "off";
    if (cls != s.cls.obj || outer != s.outer.obj || world != s.world.obj || lp != s.lp.obj || name != 0) return "other arguments than the spare's";
    if (!g_testOn && Ptr(s.w.obj, kObjOuter) != outer) return "the spare's outer differs";
    if (!Live(s.w)) return "the spare is gone";
    if (Slate(s.w.obj)) return "the spare has Slate";
    if (s.epoch != Epoch()) return "a setting was changed since it was made";
    if (Input(s.w.obj) != s.input) return "keyboard / pad changed since it was made";
    if (InputComponentNow(lp) != s.inputComp.obj || (s.inputComp.obj && !Live(s.inputComp))) return "the player's input component changed since it was made";
    if (!ImageSame(s.w.obj, s.image, s.treeN, g_charImg)) return kWhyImage;
    const char* why = RebindRoom(s.bind);
    if (why == kNoRoom) why = GrowRoom(s.bind);  // the last test: everything else fits
    return why;
}
void* Create(void* outer, void* cls, uint64_t name, void* world, void* lp, bool* handled)
{
    if (!g_testOn && (!g.namesReady || !g.cls[kStats].valid()) && (Depth() > 0 || st.nameFrame != st.frame)) st.nameFrame = st.frame, MakeNames();
    if (cls != st.args.cls.obj && KindOf(cls) != kStats) return nullptr;
    if (name != 0 || !Here()) return nullptr;  // another use of the class: as the game does it, nothing learnt
    *handled = true;
    const uint64_t t0 = NowUs();
    void* page = nullptr;
    const char* why = nullptr;
    if (st.sp.w.obj) {
        why = Why(outer, cls, name, world, lp);
    }
    if (st.sp.w.obj && !why) {
        page = st.sp.w.obj;
        Rebind(st.sp.bind);  // its key events back at the end of the component's list: where the game's create puts them
        SetRoot(st.sp.w, false);
        DropRows(st.open);
        st.open = st.held;
        st.held = RowSet{}, st.sp = Spare{};
        ++st.used;
        st.lastHandMs = static_cast<double>(NowUs() - t0) / 1000.0;
        if (Mode() >= 2) Log("[charpage] page handed out %s with %d rows: %.2f ms", Depth() > 0 ? "at the menu's opening" : "at a tab change", st.open.n, st.lastHandMs);
    } else {
        page = g.orig(outer, cls, name, world, lp);
        ++st.stock;
        DropRows(st.open);
        if (st.sp.w.obj) {
            st.lastWhy = why;
            DropSet(&st.dropsStock, why);  // never a waiting page beside one it was refused for
        }
        if (Mode() >= 2) Log("[charpage] page made by the game %s: %.2f ms (%s)", Depth() > 0 ? "at the menu's opening" : "at a tab change", static_cast<double>(NowUs() - t0) / 1000.0, why ? why : "none ready");
    }
    if (!page) return page;
    Args a;
    a.outer = RefOrTest(outer), a.cls = RefOrTest(cls), a.world = RefOrTest(world), a.lp = RefOrTest(lp);
    a.known = a.outer.obj && a.cls.obj && a.world.obj && a.lp.obj;
    if (a.known) {
        st.args = a;
        st.fromShell = false;
        ReadPrints(MenuPrebuildShellSeen() ? MenuPrebuildShellSeen() : MenuPrebuildShellNow(), cls);
        if (!st.pagePrint) st.pagePrint = TreePrint(page), LogPrints();  // once per session: the page as made
        st.menuWorld = world;
    }
    st.tried = false;
    return page;
}

// ---- when something is made
const char* NoteBuilt(const char* why)
{
    if (!why || why == kWaitWorld) return why;
    st.lastWhy = why;
    if (Mode() >= 2) Log("[charpage] page not made ahead: %s", why);
    return why;
}
bool IdleOk()
{
    const int idle = g_mapIdle.load(std::memory_order_relaxed);  // MapPageAheadIdle: 1 = not with UE4SS (a Lua mod could see a second page)
    return IdleAllowed(idle, idle == 1 && Ue4ssLoaded());
}
// the page in use, as its script's last row told: rows for its next fill
void FindOpen()
{
    void* page = nullptr;
    if (!StatsNow(&page) || !page || page == st.open.page) return;
    void* const p3 = st.lastP3.obj;
    if (!p3 || !LiveArg(st.lastP3)) return;
    if (!g_testOn && Ptr(Ptr(p3, kObjOuter), kObjOuter) != page) return;  // third part -> the page's widget tree -> the page
    DropRows(st.open);
    st.open.page = page, st.open.p3 = st.lastP3;
}
// a quiet frame of the open player menu; true = something was made (or tried)
bool MenuStep(bool menu)
{
    if (!menu || !Making() || !IdleOk() || !st.args.known || st.menuPage < 0 || Depth() > 0) return false;
    if (st.menuPage == kPageSystem && !SystemFree()) return false;
    if (g_testOn ? g_testPrebuildHeld : MenuPrebuildHoldsTree()) return false;
    IdleView v;
    v.keyOn = v.idleOn = v.known = v.menu = v.mapShown = true;
    v.sameWorld = st.menuWorld && WorldNow(st.args.lp.obj) == st.menuWorld;
    v.sinceOpenUs = g_testOn ? g_testSinceOpenUs : NowUs() - st.menuPageUs;
    FillCalm(v);
    const double frame = v.nowMs > v.busyMaxMs ? v.nowMs : v.busyMaxMs;
    const bool changing = st.changeUs && (g_testOn ? g_testSinceOpenUs : NowUs() - st.changeUs) < kAgainUs;
    if (!st.sp.w.obj && !st.tried && !changing) {
        const double e = st.est.Est(frame, kIdleRedMs);
        v.estMs = kIdleMargin * (e > 0 ? e : std::max(st.loadMs, kIdleDefaultEstMs));
        v.redRisk = st.est.RedRisk(frame, kIdleRedMs);
        const char* const why = IdleRule(v);
        if (!why) {
            st.tried = true, st.changeUs = 0;
            if (NoteBuilt(BuildPage(true))) return true;
            const double ms = g_testOn && g_testBuildMs >= 0 ? g_testBuildMs : st.lastMs;
            st.est.Add(ms, IdleSlow(v.busyMaxMs, ms), IdleOver(v.busyMaxMs, ms));
            st.madeInPlay = true;
            return true;
        }
        if ((why == kIdleNoRoom || why == kIdleRedRisk) && !st.noRoomNoted) {
            st.noRoomNoted = true, ++st.noRoom;  // once per page shown; asked again in the next frames
            if (IdleBlockedByEstOnly(v.busyMaxMs)) st.est.NoteBlocked(&st.loadMs);
        }
    }
    v.estMs = 0, v.redRisk = false;
    if (IdleRule(v)) return false;
    int made = 0;
    if (st.menuPage == kPageCharacter) {
        FindOpen();
        if (st.open.page) made = RowsStep(st.open, kMenuRowsMs, frame, kIdleBudgetMs);
    }
    if (!made && st.sp.w.obj) made = RowsStep(st.held, kMenuRowsMs, frame, kIdleBudgetMs);
    st.madeInPlay = st.madeInPlay || made;
    return made > 0;
}
// a frame end in the world, no menu up: one row for the waiting page, never a page
void WorldStep()
{
    if (!Making() || !st.sp.w.obj || hn::h.builtLast || Depth() > 0 || !IdleOk()) return;
    const double busy = g_testOn && hn::testBusy >= 0 ? hn::testBusy : g.workMs;
    const double wall = g_testOn && hn::testBusy >= 0 ? hn::testBusy : g.busyN ? g.busyMs[(g.busyAt + 9) % 10] : -1;
    if (busy <= 0 || wall <= 0 || busy > kWorldCalmMs) return;
    const int64_t since = g_testOn ? -1 : NpcPacingSinceCapEndUs();
    const double frame = std::max(wall, since >= 0 ? static_cast<double>(since) / 1000.0 : 0.0);
    if (RowsStep(st.held, kMenuRowsMs, frame, kRedMs, 1)) st.madeInPlay = true;
}
void LoadStart()  // a loading screen's first frame
{
    DropSet(&st.dropsLoad, "next loading screen");  // made again behind it
    DropRows(st.open);
    st.triedLoad = false;
    Names();
    if (!st.args.known && !st.no && Making())
        if (const char* const why = ReadArgs()) st.lastWhy = why;
}
void* StartWorld() { return st.args.known && LiveArg(st.args.lp) ? WorldNow(st.args.lp.obj) : nullptr; }
void LoadStep(bool fading, bool hooked)
{
    if (!Making() || !hooked || !st.args.known) return;
    if (st.sp.w.obj) {
        RowsStep(st.held, fading ? kFadeRowsMs : kLoadRowsMs, 0, 1e9);
        return;
    }
    if (fading || st.triedLoad || !GameUp()) return;  // the title screen's own loading: asked again next frame
    st.triedLoad = NoteBuilt(BuildPage(false)) != kWaitWorld;
}
// let go for a change made on the page shown: made again there, a second after the last change (not at each step of a slider)
void Again() { st.tried = false, st.changeUs = NowUs(), st.changeEpoch = Epoch(); }
void FrameEnd()  // every frame end while the key is on (or something is still held)
{
    const double ms = g.busyN ? g.intMs[(g.busyAt + 9) % 10] : 0;
    if (st.madeInPlay) {
        st.madeInPlay = false;
        if (ms >= kRedMs && ++st.longFrames <= 10) Log("[charpage] a frame in which something was made ahead took %.1f ms", ms);
    }
    ++st.frame;
    NotePage();
    if (!Making()) {
        if (Holds()) DropSet(&st.dropsOther, "off"), DropRows(st.open);
        return;
    }
    // the rows of the page in use: the menu gave that page up (its clean-up empties STATSMENU), or is gone
    if (st.open.page) {
        void* page = nullptr;
        if (!StatsNow(&page) || page != st.open.page || !ShellUp()) DropRows(st.open);
        else if (st.open.n && (st.open.epoch != Epoch() || st.open.input != Input(st.open.row[0].obj))) {
            const Weak p3 = st.open.p3;
            DropRows(st.open);
            st.open.page = page, st.open.p3 = p3;
        }
    }
    KeepToLimit();
    if (st.changeUs && Epoch() != st.changeEpoch) st.changeUs = NowUs(), st.changeEpoch = Epoch();  // still changing settings
    Spare& s = st.sp;
    if (!s.w.obj) return;
    if (!Live(s.w)) {
        DropSet(&st.dropsOther, "gone");
    } else if (Slate(s.w.obj)) {
        DropSet(&st.dropsOther, "it got Slate outside the hand-out");
        st.stopped = true;
        Log("[charpage] the waiting page got Slate outside the hand-out: off for this session");
    } else if (s.epoch != Epoch()) {
        DropSet(&st.dropsSetting, "a setting was changed");
        Again();
    } else if (!LiveArg(s.lp) || WorldNow(s.lp.obj) != s.world.obj) {
        DropSet(&st.dropsWorld, "another world");
        st.triedLoad = false;
    } else if (st.frame % 16 == 0 && Input(s.w.obj) != s.input) {
        DropSet(&st.dropsInput, "keyboard / pad changed");
        Again();
    } else if (st.fromShell && NowUs() + g_testAgeUs - st.madeUs > kFirstKeepUs) {
        DropSet(&st.dropsOld, "no Character page opened for half an hour");
    }
}
void Stats()
{
    if (!On()) return;
    const uint64_t sum = st.pages + st.used + st.stock + st.rows + st.rowsUsed + st.rowsStock + st.noRoom + st.dropsSetting + st.dropsOther;
    if (sum == st.logged) return;
    st.logged = sum;
    const auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    Log("[charpage] pages made ahead %llu (%llu in the open menu), used %llu, made by the game %llu; rows made ahead %llu, used %llu, made by the game %llu, changed %llu, let go %llu; "
        "no room in a quiet frame on %llu shown pages, over the memory limit %llu; let go at a loading screen %llu, another world %llu, a setting %llu, pad / keyboard %llu, "
        "the game's own page %llu, unused %llu, other %llu; frames of 28 ms or more with a make %llu; last page %.2f ms, row %.2f ms, hand-out %.2f ms; last: %s%s%s",
        u(st.pages), u(st.menuPages), u(st.used), u(st.stock), u(st.rows), u(st.rowsUsed), u(st.rowsStock), u(st.rowBad), u(st.rowsLet), u(st.noRoom), u(st.noMemory), u(st.dropsLoad),
        u(st.dropsWorld), u(st.dropsSetting), u(st.dropsInput), u(st.dropsStock), u(st.dropsOld), u(st.dropsOther), u(st.longFrames), st.lastMs, st.lastRowMs, st.lastHandMs,
        *st.lastWhy ? st.lastWhy : "nothing refused", st.stopped || st.no ? "; off for this session" : "", st.rowsOff ? "; no rows this session" : "");
}
}  // namespace ch
}  // namespace

void* CharPageRow(void* cls, void* outer) { return ch::Row(cls, outer); }
void SetCharPageAhead(int mode)
{
    if (mode > 1) mode = 1;
    if (!g_testOn && !CharPageInstalled()) {  // MenuPageAhead's hook alone is not enough: no rows, the older settings rule
        static bool said = false;
        if (mode && !said) said = true, Log("[charpage] CharPageAhead is on in the ini, but it was not installed when the game started: nothing is made ahead (it takes a restart to switch on, with NpcCreationPacing not 0)");
        mode = 0;
    }
    g_charMode.store(mode, std::memory_order_relaxed);
}
