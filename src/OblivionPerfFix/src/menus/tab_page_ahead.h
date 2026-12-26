// TabPageAhead (S-051, worker tabpage 2026-12-24; public tree, default 0): the Magic or Inventory page made in the moment between the key
// press and the page change. Part of menu_pageahead.cpp (included there once, inside namespace opf, after char_page_ahead.h, whose menu
// state it uses). Not a header for others.
//
// What the game does (its menu scripts): a press of the previous / next page key sets the menu's BufferPage (the page to come) and
// InTabSwitchTransition and notes the time. The menu's Tick waits until 0.2 s have passed, clears InTabSwitchTransition and tells the old
// engine; its answer, some frames later, sets CurrentPage, and a page that is not there yet is made in that frame: the object
// (CreateInstanceInternal, 10-12 ms for the inventory, 4-7 for magic), then its Slate, its data, the figure. A click on a tab sets the same
// two values and leaves the time alone, so the next Tick sends the change at once.
//
// The key: while BufferPage differs from CurrentPage and that page's slot is empty, the page object is made at a frame's edge (its picture is
// handed over, the frame-rate cap's wait comes next) by the same call with the same arguments. When the game asks for its page it gets this one.
// Object only: no Slate, no Construct, no data; scroll, selection and items are set by the game when it shows the page, as always.
//   a press:  made once BufferPage has stayed the same for 0.1 s (pages passed over faster than that cost nothing).
//   a click, or the change already sent: made at this edge.
//   not in a frame that would come over 25 ms with it: asked again at the next edge, else the game makes its page.
// It goes before the map's and the Character page's makers and keeps them out while a switch is on its way.
//
// Key events: a page binds its Enhanced Input events when it is made (HoldBinds takes them off, Rebind puts them back at the hand-out). A part
// of the Inventory page also has old-style key events in a second array (KeyBindings). During our create that array's header is empty; what was
// added is thrown away with the game's own function, the old header goes back, and at the hand-out the game's own bind function is called
// for the same part: earlier equal entries are replaced then, as when the game makes the page (tab_page_sites.cpp).
//
// With TabPageSlateAhead the waiting page's plain drawing objects are made in a later quiet frame of the wait (tab_page_slate.h).
// Let go (the game makes its own page): another page is asked for, the menu closes, another menu / world / player, a loading screen, a setting
// or input type changed, any write to the waiting page, two seconds without a page change, the key off.
// Only the game's own classes: menu, page class and page parts must be on the list (kPrints).
namespace {
namespace tp {
constexpr uint64_t kSettleUs = 100000, kGiveUpUs = 2000000;
constexpr double kStartMs[2] = {12.2, 6.5};  // inventory, magic: the longest seen in the logs of 2026-12-11 (pages made behind loading screens)
constexpr double kMaxEstMs = 14;  // one slow make (the first after a load) must not refuse every later one
constexpr int kMaxKeyObjs = 4;
constexpr int kKeyBytes = 0x60, kKeyDelegate = 0x48, kKeyKind = 0x58, kKeyDynamic = 3;  // FInputKeyBinding (UE 5.3 InputComponent.h, read in exe+0x3242A70)
constexpr const char* kName[2] = {"inventory", "magic"};

// the game's own classes (build 19115871), by kind: read in the hidden runs "tabs" (magic) and "tabs2" (inventory), 2026-12-24
struct Print {
    uint64_t shell, pageCls, page;
};
constexpr Print kPrints[2] = {{0xBCD7EB0EA821AFAAull, 0x40A5AE4472036067ull, 0xEEC8C99FFEB31777ull}, {0xBCD7EB0EA821AFAAull, 0xB0D990E518B919D6ull, 0x99A70B867A3B28A5ull}};

struct View {  // the player menu now
    bool ok = false;
    int cur = -1, next = -1;  // CurrentPage (-1 not readable, -2 closed), BufferPage
    bool wait = false, closing = false, closeAsked = false;
    double input = 0;  // LastTabSwitchInputTime
};
struct St {
    NameId nNext, nWait, nInput, nCloseAsked, nSettings;
    const uint8_t* cls = nullptr;  // the menu class the offsets below belong to
    int oNext = -1, oWait = -1, oInput = -1, oClosing = -1, oCloseAsked = -1, oSlot[2] = {-1, -1};
    bool no = false, stopped = false;
    bool kindOff[2] = {};
    const void* shell = nullptr;  // the menu the waiting page was made for
    Weak outer, lp;               // the game instance and its player (they stay the same for the session)
    const void* printShell = nullptr;
    const void* printCls[2] = {};
    uint64_t shellPrint = 0, clsPrint[2] = {}, pagePrint[2] = {};
    bool printLogged[2] = {}, listLogged[2] = {};
    View v;
    uint64_t sinceUs = 0;  // the announcement as it is now
    bool press = false, failed = false, roomNoted = false;
    Spare sp;
    int kind = -1;  // of sp
    Weak keyObj[kMaxKeyObjs];
    int nKeyObj = 0, nKeys = 0;
    uint64_t madeUs = 0;
    double est[2] = {kStartMs[0], kStartMs[1]};
    uint64_t frame = 1, nameFrame = 0;
    int bindOff = -1;
    bool madeNow = false;
    double lastMs = 0, lastCreateMs = 0, lastHandMs = 0;
    uint64_t made = 0, used = 0, stock = 0, noRoom = 0, refused = 0, passed = 0, dropsClose = 0, dropsWorld = 0, dropsOther = 0, late = 0, extra = 0,
             longFrames = 0, logged = 0;
    const char* lastWhy = "";
};
St st;
ImgRec g_img;
TabPageSites g_sites;  // written once before the key's value is set
// self-test seams (testSlate, testInput, testEpoch, testShell: namespace ch)
View testView;
void* testSlot[2] = {};
const Print* testPrint = nullptr;
uint64_t testAddUs = 0;  // added to an announcement's age
double testMs = -1;      // what a make took

int Mode() { return g_tabMode.load(std::memory_order_acquire); }
bool On() { return Mode() != 0; }
bool Making() { return Mode() >= 1 && Mode() <= 3 && !st.stopped && !st.no; }  // 4 (lab): times only
int PageOf(int k) { return k == kInv ? 1 : 2; }
int KindOfPage(int page) { return page == 1 ? kInv : page == 2 ? kMagic : -1; }
uint64_t Age(uint64_t us) { return NowUs() + testAddUs - us; }

// ---- the menu's values
int PropOfSize(const uint8_t* cls, const NameId& name, int bytes)  // PropOffset, only for a property of this size
{
    for (int depth = 0; cls && depth < 24; ++depth, cls = Ptr(cls, kStructSuper)) {
        const uint8_t* f = Ptr(cls, kStructProps);
        for (int i = 0; f && i < 2048; ++i, f = Ptr(f, kFieldNext)) {
            NameId n;
            int32_t off = -1, size = 0;
            if (!Rd(f + kFieldName, &n) || !(n == name)) continue;
            return Rd(f + kPropOffset, &off) && Rd(f + kPropElemSize, &size) && size == bytes && off > 0 && off < 0x10000 ? off : -1;
        }
    }
    return -1;
}
bool Offsets(const uint8_t* cls)
{
    if (cls == st.cls) return !st.no;
    if (!PagePropNames()) return false;
    const auto name = [](NameId& n, const wchar_t* t) {
        if (!n.valid()) g.fname(&n, t, 0);
        return n.valid();
    };
    if (!name(st.nNext, L"BufferPage") || !name(st.nWait, L"InTabSwitchTransition") || !name(st.nInput, L"LastTabSwitchInputTime") || !name(st.nCloseAsked, L"CloseMenuRequest") ||
        !g.nClosing.valid())
        return false;  // 0 until the menu's class is loaded; asked again
    name(st.nSettings, L"SettingsMenu");
    st.cls = cls;
    st.oNext = PropOfSize(cls, st.nNext, 1), st.oWait = PropOfSize(cls, st.nWait, 1), st.oInput = PropOfSize(cls, st.nInput, 8);
    st.oClosing = PropOfSize(cls, g.nClosing, 1), st.oCloseAsked = PropOfSize(cls, st.nCloseAsked, 1);
    for (int k = 0; k < 2; ++k) st.oSlot[k] = PropOfSize(cls, g_nPageProp[k], 8);
    st.no = st.oNext < 0 || st.oWait < 0 || st.oInput < 0 || st.oClosing < 0 || st.oCloseAsked < 0 || st.oSlot[0] < 0 || st.oSlot[1] < 0;
    if (st.no)
        Log("[tabpage] the player menu has no BufferPage, InTabSwitchTransition, LastTabSwitchInputTime, IsPlayerMenuClosing, CloseMenuRequest or page slot of the expected kind "
            "(a UI mod?): pages are made the game's way");
    return !st.no;
}
View Look()
{
    if (g_testOn) return testView;
    View v;
    const uint8_t* const s = static_cast<uint8_t*>(MenuPrebuildShellSeen());
    const uint8_t* const cls = Ptr(s, kObjClass);
    if (!cls || !Offsets(cls)) return v;
    uint8_t next = 0xFF, wait = 0, closing = 0, asked = 0;
    v.cur = MenuPageNow();
    v.ok = Rd(s + st.oNext, &next) && Rd(s + st.oWait, &wait) && Rd(s + st.oInput, &v.input) && Rd(s + st.oClosing, &closing) && Rd(s + st.oCloseAsked, &asked) && next <= kPageSystem &&
           wait <= 1 && closing <= 1 && asked <= 1;
    v.next = next, v.wait = wait == 1, v.closing = closing == 1, v.closeAsked = asked == 1;
    return v;
}
bool SlotEmpty(int k)  // the menu has no such page yet; not readable = false
{
    void* page = &page;
    if (g_testOn) return !testSlot[k];
    const uint8_t* const s = static_cast<uint8_t*>(MenuPrebuildShellSeen());
    return s && Ptr(s, kObjClass) == st.cls && st.oSlot[k] >= 0 && Rd(s + st.oSlot[k], &page) && !page;
}
// the kind of the page that is on its way and will have to be made; -1 = none
int Wanted()
{
    const View& v = st.v;
    if (!v.ok || v.cur < 0 || v.closing || v.next == v.cur) return -1;
    const int k = KindOfPage(v.next);
    return k >= 0 && SlotEmpty(k) ? k : -1;
}

// ---- old-style key events (UInputComponent::KeyBindings)
struct Arr {
    uint8_t* data = nullptr;
    int32_t num = 0, max = 0;
};
void KeysAside(uint8_t* comp, Arr* was)  // the array looks empty to the create
{
    const Arr none;
    memcpy(was, comp + g_sites.keys, sizeof *was), memcpy(comp + g_sites.keys, &none, sizeof none);
}
void KeysTaken(uint8_t* comp, Arr* added)  // what the create added, taken out: the array is empty again
{
    KeysAside(comp, added);
}
void KeysBack(uint8_t* comp, const Arr& was) { memcpy(comp + g_sites.keys, &was, sizeof was); }
// the widgets the added entries belong to (each once, in order), then the entries destroyed; nullptr = understood
const char* KeysRead(Arr& a, Weak* objs, int* n)
{
    const char* why = nullptr;
    *n = 0;
    if (a.num < 0 || a.num > a.max || a.max > 4096 || (a.num && !a.data)) return "the old-style key events are not an array";  // left alone
    for (int i = 0; i < a.num && !why; ++i) {
        const uint8_t* const e = a.data + static_cast<size_t>(i) * kKeyBytes;
        uint8_t kind = 0;
        int32_t weak[2] = {-1, 0};
        if (!Rd(e + kKeyKind, &kind) || kind != kKeyDynamic || !Rd(Ptr(e, kKeyDelegate), &weak)) {
            why = "an old-style key event of another kind";
            break;
        }
        Weak w;
        w.index = weak[0], w.serial = weak[1];
        w.obj = g_testOn ? reinterpret_cast<void*>(static_cast<intptr_t>(weak[0])) : static_cast<void*>(Ptr(ItemAt(weak[0]), 0));
        if (!Live(w)) {
            why = "an old-style key event of an unknown object";
            break;
        }
        bool have = false;
        for (int j = 0; j < *n; ++j) have = have || objs[j].obj == w.obj;
        if (have) continue;
        if (*n == kMaxKeyObjs) why = "old-style key events of too many parts";
        else objs[(*n)++] = w;
    }
    if (a.num) g_sites.removeAt(&a, 0, a.num, true);
    if (a.data && g_freeMem) g_freeMem(a.data);
    a = Arr{};
    return why;
}
int Num(const void* comp, int off)  // lab lines: an array's length (-1: not known)
{
    int32_t n = -1;
    return comp && off > 0 && Rd(static_cast<const uint8_t*>(comp) + off + 8, &n) ? n : -1;
}

// ---- the list of the game's own classes
bool OnList(int k, bool withTree, uint64_t tree)
{
    if (Mode() >= 2) return true;  // lab: any class, logged
    const Print& p = testPrint ? *testPrint : kPrints[k];
    return p.page && p.shell == st.shellPrint && p.pageCls == st.clsPrint[k] && (withTree ? p.page == tree : !st.pagePrint[k] || p.page == st.pagePrint[k]);
}
void ReadPrints(int k, const void* cls)
{
    const uint8_t* const sc = Ptr(MenuPrebuildShellSeen(), kObjClass);
    if (sc && sc != st.printShell) st.printShell = sc, st.shellPrint = ClassPrint(sc);
    if (cls != st.printCls[k]) st.printCls[k] = cls, st.clsPrint[k] = ClassPrint(static_cast<const uint8_t*>(cls)), st.pagePrint[k] = 0;
}
uint64_t WalkPrint(int n)  // the fingerprint of the tree the last walk left in g_tree: TreePrint's value without a second walk
{
    if (g_testOn) return 0x5EEDull;
    uint64_t h = Mix(0x13198A2E03707344ull, static_cast<uint64_t>(n));
    for (int i = 0; i < n; ++i) h = Mix(h, InfoOf(Ptr(g_tree[i], kObjClass)).print);
    return h;
}
void NotePrint(int k, uint64_t page)
{
    if (!st.pagePrint[k]) st.pagePrint[k] = page;
    if (st.printLogged[k]) return;
    st.printLogged[k] = true;
    Log("[tabpage] fingerprints: menu %016llX, %s page class %016llX, page %016llX (%s)", static_cast<unsigned long long>(st.shellPrint), kName[k],
        static_cast<unsigned long long>(st.clsPrint[k]), static_cast<unsigned long long>(page),
        Mode() >= 2 ? "lab: any is taken" : OnList(k, true, page) ? "on the list" : "NOT on the list: the game makes this page itself");
}

// ---- letting go: the root flag, and the held events deleted
void Drop(uint64_t* counter, const char* why)
{
    if (!st.sp.w.obj) return;
    FreeBinds(st.sp.bind);
    if (!ts::Drop(st.sp.w)) SetRoot(st.sp.w, false);  // with Slate built ahead (TabPageSlateAhead) it stays rooted until that is given back
    st.sp = Spare{};
    pt::PageGone();  // its item rows go with it
    st.nKeyObj = st.nKeys = 0;
    ++*counter;
    st.lastWhy = why;
    if (Mode() >= 2) Log("[tabpage] %s page let go (%s)", kName[st.kind], why);
    st.kind = -1;
}

// ---- the page
// The game's create without a trace on the player's old-style key events: they are set aside around it. comp: the input component; the
// component is left as before but for the Enhanced Input events (HoldBinds' part, snapped by the caller with the array already empty).
// objs / n: the parts that had such events. *why: not understood.
struct KeyGuard {
    uint8_t* comp;
    Arr was;
    bool on;
    explicit KeyGuard(uint8_t* c) : comp(c), on(c && g_sites.keys > 0)
    {
        if (on) KeysAside(comp, &was);
    }
    const char* Take(Weak* objs, int* n, int* keys)  // after the create, before HoldBinds
    {
        *n = *keys = 0;
        if (!on) return nullptr;
        Arr added;
        KeysTaken(comp, &added);
        *keys = added.num;
        return KeysRead(added, objs, n);
    }
    ~KeyGuard()
    {
        if (on) KeysBack(comp, was);
    }
    KeyGuard(const KeyGuard&) = delete;
};
// outer and player from the menu's pages; the settings page or what was seen earlier in the session when none of the four is there
const char* Owner(void* shell, const uint8_t* sc, Args* a)
{
    if (!g_testOn && !ShellOwner(shell, sc, a)) return st.outer = a->outer, st.lp = a->lp, nullptr;
    if (st.outer.obj && st.lp.obj && LiveArg(st.outer) && LiveArg(st.lp)) return a->outer = st.outer, a->lp = st.lp, nullptr;
    if (g_testOn || !st.nSettings.valid()) return "the game instance and its player are not known yet";
    const int off = PropOffset(sc, st.nSettings);  // Esc's menu: only the System page is there
    void* const page = off >= 0 ? Ptr(shell, static_cast<size_t>(off)) : nullptr;
    void* const inst = page ? Ptr(page, kObjOuter) : nullptr;
    bool is = false;
    for (const uint8_t* c = Ptr(inst, kObjClass); c && !is; c = Ptr(c, kStructSuper)) is = NameOf(c) == g_nGameInst;
    const int lo = is ? PropOffset(Ptr(inst, kObjClass), g_nLocalPlayers) : -1;
    int32_t num = 0;
    if (lo < 0 || !Rd(static_cast<uint8_t*>(inst) + lo + 8, &num) || num != 1) return "the game instance and its player are not known yet";
    a->outer = RefOrTest(inst), a->lp = RefOrTest(Ptr(Ptr(inst, static_cast<size_t>(lo)), 0));
    if (!a->outer.obj || !a->lp.obj) return "the game instance or its player is gone";
    return st.outer = a->outer, st.lp = a->lp, nullptr;
}
const char* Off(int k, const char* why)  // this kind is not tried again in this session
{
    st.kindOff[k] = true;
    Log("[tabpage] %s page made ahead but not kept: %s; this page is off for the session", kName[k], why);
    return why;
}
void* testCls[2] = {};
const char* Build(int k)  // nullptr = made
{
    void* const shell = MenuPrebuildShellSeen();
    if (!shell && !g_testOn) return "no player menu";
    const uint8_t* const sc = Ptr(shell, kObjClass);
    if (!PagePropNames()) return "a name is not known yet";
    void* const cls = g_testOn ? testCls[k] : ShellPageClass(sc, k);
    if (!cls) {
        st.kindOff[k] = true;
        Log("[tabpage] the player menu has another %s page class (a UI mod?): that page is made the game's way", kName[k]);
        return "another page class";
    }
    Args a;
    a.cls = RefOrTest(cls);
    if (const char* const why = Owner(shell, sc, &a)) return why;
    if (!a.cls.obj) return "the page class is gone";
    void* const w = WorldNow(a.lp.obj);
    const Weak ww = RefOrTest(w);
    if (!ww.obj) return "the player's world is not readable";
    if (!g_testOn && !InputComponentNow(a.lp.obj)) return "the player's input component is not readable";
    ReadPrints(k, cls);
    if (!OnList(k, false, 0)) {
        if (!st.listLogged[k])
            Log("[tabpage] no %s page is made ahead: menu %016llX with page class %016llX is not on the list of the game's own (or their values are not known yet)", kName[k],
                static_cast<unsigned long long>(st.shellPrint), static_cast<unsigned long long>(st.clsPrint[k]));
        st.listLogged[k] = true;
        return "the menu's or the page's class is not on the list";
    }
    // not counted against MenuPageAheadMB: the game makes the same page itself a moment later, so the most memory in use stays the same
    int size = 0;
    uint8_t* const comp = MapComp(a.lp.obj, &size);
    if (g_sites.keys + 16 > size) return "the input component is smaller than expected";
    const uint64_t t0 = NowUs();
    uint64_t t1 = 0;
    void* obj = nullptr;
    Spare s;
    Weak objs[kMaxKeyObjs];
    int nObj = 0, nKeys = 0;
    {
        KeyGuard keys(comp);
        if (!SnapComp(comp, size, g_snap)) return "the input component cannot be compared";
        g.building = true;
        obj = g_testMake ? g_testMake(k) : g.orig(a.outer.obj, a.cls.obj, 0, w, a.lp.obj);
        g.building = false;
        t1 = NowUs();
        const char* why = keys.Take(objs, &nObj, &nKeys);
        if (!obj) return "CreateInstanceInternal returned nothing";
        const char* const other = HoldBinds(g_snap, &s.bind);
        if (why || other) {  // the page stays unrooted: garbage at the next collection. Its key events may still be connected until then:
            Spare dead;          // marked as closing, so that they do nothing
            dead.w = RefOrTest(obj);
            if (dead.w.obj) MarkClosing(dead);
            FreeBinds(s.bind);
            return Off(k, why ? why : other);
        }
    }
    s.image = ImageOf(obj, &s.treeN, g_img);
    s.print = WalkPrint(s.treeN);
    if (g_treeCut) return FreeBinds(s.bind), Off(k, "its tree is larger than the walk's limit");
    NotePrint(k, s.print);
    if (!OnList(k, true, s.print) || s.print != st.pagePrint[k]) return FreeBinds(s.bind), Off(k, "its parts are not the game's own (a UI mod?)");
    s.w = RefOrTest(obj);
    s.outer = a.outer, s.cls = a.cls, s.world = ww, s.lp = a.lp;
    if (!s.w.obj || !SetRoot(s.w, true)) return FreeBinds(s.bind), "the new page is not in the object array";
    s.epoch = ch::Epoch(), s.input = ch::Input(obj), s.inputComp = RefOrTest(InputComponentNow(a.lp.obj));
    if (s.bind.n) st.bindOff = s.bind.off;
    const uint64_t t2 = NowUs();
    const int nTree = s.treeN;  // g_tree still holds the page's objects
    s.ms = g_testOn && testMs >= 0 ? testMs : static_cast<double>(t2 - t0) / 1000.0;
    st.sp = s, st.kind = k, st.shell = shell, st.madeUs = t2;
    st.nKeyObj = nObj, st.nKeys = nKeys;
    for (int i = 0; i < nObj; ++i) st.keyObj[i] = objs[i];
    st.lastMs = s.ms, st.lastCreateMs = static_cast<double>(t1 - t0) / 1000.0;
    pt::PageMade(k, nTree);  // where its item rows will hang
    ++st.made;
    if (Mode() >= 2 || st.made <= 3)
        Log("[tabpage] %s page made ahead: %.2f ms (create %.2f), %d objects, %d key events and %d old-style ones of %d part%s held", kName[k], s.ms, st.lastCreateMs, s.treeN, s.bind.n, nKeys, nObj,
            nObj == 1 ? "" : "s");
    return nullptr;
}

// ---- the announcement
void NoteView()
{
    const View v = Look();
    // CurrentPage alone (the answer to the change before) neither starts the 0.1 s anew nor turns a press into a click
    const bool next = v.next != st.v.next, page = next || v.cur != st.v.cur, key = v.input != st.v.input;
    if (page || key) {
        if (next || key) st.sinceUs = NowUs();
        st.failed = st.roomNoted = false;
        if (next) st.press = false;
        if (key && v.next != v.cur) st.press = true;
    }
    st.v = v;
}
// at a frame's edge (or, without one, at the frame end); true = a page of this key is on its way: the other makers wait
bool Step(bool menu)
{
    st.madeNow = false;
    NoteView();
    if (!menu || !Making() || ch::Depth() > 0) return false;
    const int k = Wanted();
    if (k < 0 || st.kindOff[k] || Age(st.sinceUs) > kGiveUpUs) return false;
    if (st.sp.w.obj && st.kind != k) Drop(&st.passed, "another page was asked for");
    if (st.sp.w.obj || st.failed) return true;
    if (k == kInv && !g_sites.keys) return false;  // its old-style key events could not be held
    if (st.v.closeAsked) return false;  // the menu closes behind this change
    if (g_testOn ? g_testPrebuildHeld : MenuPrebuildHoldsTree()) return false;
    if (g.spare[k].w.obj) return false;  // MenuPageAhead has one (it lets it go at this change)
    if (st.v.wait && st.press && Age(st.sinceUs) < kSettleUs) return true;
    const int64_t since = g_testOn ? g_testNowUs : NpcPacingSinceCapEndUs();
    double frame = since >= 0 ? static_cast<double>(since) / 1000.0 : 0;
    if (!g.atEdge || since < 0) frame = std::max(frame, g.busyN ? g.busyMs[(g.busyAt + 9) % 10] : 0.0);  // this frame's work is still to come
    if (frame + kIdleMargin * st.est[k] > kIdleBudgetMs) {
        st.lastWhy = "no room in the frame";
        if (!st.roomNoted) ++st.noRoom;
        st.roomNoted = true;
        return true;  // asked again at the next edge
    }
    if (const char* const why = Build(k)) {
        st.failed = true, st.lastWhy = why, ++st.refused;
        if (Mode() >= 2) Log("[tabpage] %s page not made ahead: %s", kName[k], why);
        return true;
    }
    st.est[k] = std::max(std::min(st.lastMs, kMaxEstMs), 0.8 * st.est[k]);
    st.madeNow = true;
    if (frame + st.lastMs >= kIdleRedMs && ++st.longFrames <= 10) Log("[tabpage] a frame in which a page was made ahead has %.1f ms of work", frame + st.lastMs);
    return true;
}

// ---- the hand-out
const char* Why(void* outer, void* cls, void* world, void* lp)  // nullptr = hand out
{
    const Spare& s = st.sp;
    if (!Making()) return "off";
    if (cls != s.cls.obj || outer != s.outer.obj || world != s.world.obj || lp != s.lp.obj) return "other arguments than the waiting page's";
    if (!g_testOn && (Ptr(s.w.obj, kObjOuter) != outer || MenuPrebuildShellSeen() != st.shell)) return "another menu";
    if (!Live(s.w)) return "the waiting page is gone";
    if (ch::Slate(s.w.obj)) return "the waiting page has Slate";
    if (s.epoch != ch::Epoch()) return "a setting was changed since it was made";
    if (ch::Input(s.w.obj) != s.input) return "keyboard / pad changed since it was made";
    if (InputComponentNow(lp) != s.inputComp.obj || (s.inputComp.obj && !Live(s.inputComp))) return "the player's input component changed since it was made";
    if (!ImageSame(s.w.obj, s.image, s.treeN, g_img)) return kWhyImage;
    for (int i = 0; i < st.nKeyObj; ++i)
        if (!Live(st.keyObj[i])) return "a part with old-style key events is gone";
    const char* why = RebindRoom(s.bind);
    if (why == kNoRoom) why = GrowRoom(s.bind);  // the last test: everything else fits
    return why;
}
void BindKeys(uint8_t* comp)  // the old-style key events of the page's parts, bound by the game's function
{
    const int off = st.bindOff;
    for (int i = 0; i < st.nKeyObj; ++i) {
        void* const o = st.keyObj[i].obj;
        const int n0 = Num(comp, off);
        g_sites.bind(g_testOn ? o : Ptr(o, kObjClass), comp, o);
        const int n1 = Num(comp, off);
        if (n0 < 0 || n1 <= n0) continue;
        // the part has Enhanced Input events as well: those came back with the page's own; the second set is deleted
        uint64_t* data = nullptr;
        if (!Rd(comp + off, &data)) continue;
        *reinterpret_cast<volatile int32_t*>(comp + off + 8) = n0;
        for (int j = n0; j < n1; ++j) g_testFreeBind ? g_testFreeBind(reinterpret_cast<void*>(data[j])) : static_cast<void>(FreeOne(reinterpret_cast<void*>(data[j])));
        if (st.extra++ == 0) Log("[tabpage] a part of the page has %d key events of both kinds: bound once", n1 - n0);
    }
}
void* Create(void* outer, void* cls, uint64_t name, void* world, void* lp, bool* handled)
{
    if (!g_testOn && (!g.namesReady || !g.cls[kInv].valid() || !g.cls[kMagic].valid()) && st.nameFrame != st.frame) st.nameFrame = st.frame, MakeNames();
    const int any = KindOf(cls);
    if (any < 0 || name != 0) return nullptr;
    if (outer && lp && (st.outer.obj != outer || st.lp.obj != lp)) st.outer = RefOrTest(outer), st.lp = RefOrTest(lp);  // every page of the menu has the same
    if (any != kInv && any != kMagic) return nullptr;
    const int k = any;
    if (ch::Depth() > 0 || !ch::ShellUp() || MenuPageNow() != PageOf(k) || !SlotEmpty(k)) return nullptr;  // not a page change of the open menu
    const uint64_t t0 = NowUs();
    uint8_t* const comp = [&] { int size = 0; return MapComp(lp, &size); }();
    void* page = nullptr;
    const char* why = st.sp.w.obj ? st.kind == k ? Why(outer, cls, world, lp) : "it is another page" : nullptr;
    if (st.sp.w.obj && !why) {
        page = st.sp.w.obj;
        Rebind(st.sp.bind);  // its key events back at the end of the component's list: where the game's create puts them
        if (comp && st.nKeyObj) BindKeys(comp);
        SetRoot(st.sp.w, false);  // from here the menu's page slot holds it, as its own new page
        const int keys = st.nKeys;
        pt::PageGiven();
        ts::Given(page);  // TabPageSlateAhead: its subtrees' held calls are made at their takes in this change
        st.sp = Spare{}, st.kind = -1, st.nKeyObj = st.nKeys = 0;
        ++st.used;
        st.lastHandMs = static_cast<double>(NowUs() - t0) / 1000.0;
        if (Mode() >= 2 || st.used <= 3)
            Log("[tabpage] %s page given to the game: %.2f ms, made %.0f ms before, %d old-style key events bound again", kName[k], st.lastHandMs, static_cast<double>(t0 - st.madeUs) / 1000.0, keys);
        *handled = true;
        return page;
    }
    ++st.stock;
    if (why) {
        ++st.refused;
        Drop(&st.dropsOther, why);  // never a waiting page beside the game's own
    }
    if (ModeOf(k) != 0) return nullptr;  // MenuPageAhead is on for this page: its part of the hook makes and notes it
    *handled = true;
    page = g.orig(outer, cls, name, world, lp);
    const double ms = g_testOn && testMs >= 0 ? testMs : static_cast<double>(NowUs() - t0) / 1000.0;
    if (page) st.est[k] = std::max(std::min(ms, kMaxEstMs), 0.8 * st.est[k]);
    if (page && !st.pagePrint[k] && !st.stopped) {  // once per session: the page as made
        ReadPrints(k, cls);
        const uint64_t p = TreePrint(page);
        if (!g_treeCut) NotePrint(k, p);
    }
    return page;
}

void Loading() { Drop(&st.dropsWorld, "a loading screen"), pt::Loading(); }
void FrameEnd()  // every frame end while the key is on (or a page waits)
{
    const int at = (g.busyAt + 9) % 10;
    NoteView();
    (void)at;
    ++st.frame;
    Spare& s = st.sp;
    if (!s.w.obj) return;
    const View& v = st.v;
    const int page = PageOf(st.kind);
    if (!Making()) Drop(&st.dropsOther, "off");
    else if (!Live(s.w)) ts::Gone(s.w.obj), Drop(&st.dropsOther, "gone");  // its Slate back now; then Drop takes the root flag off whatever the page is (S3-2)
    else if (ch::Slate(s.w.obj)) {
        Drop(&st.dropsOther, "it got Slate outside the hand-out");
        st.stopped = true;
        Log("[tabpage] the waiting page got Slate outside the hand-out: off for this session");
    } else if (!v.ok || v.cur < 0 || v.closing || (!g_testOn && MenuPrebuildShellSeen() != st.shell)) Drop(&st.dropsClose, "the menu closes");
    else if (v.next != page) Drop(&st.passed, "another page was asked for");
    else if (!SlotEmpty(st.kind)) Drop(&st.dropsOther, "the menu has that page already");
    else if (!LiveArg(s.lp) || WorldNow(s.lp.obj) != s.world.obj) Drop(&st.dropsWorld, "another world");
    else if (s.epoch != ch::Epoch()) Drop(&st.dropsOther, "a setting was changed");
    else if (Age(st.madeUs) > kGiveUpUs) Drop(&st.late, "no page change within two seconds");
}
void Stats()
{
    const uint64_t sum = st.made + st.used + st.stock + st.noRoom + st.refused + st.passed + st.dropsClose + st.dropsOther;
    if (!On() || sum == st.logged) return;
    st.logged = sum;
    const auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    Log("[tabpage] pages made in the wait %llu, handed out %llu, made by the game %llu; no room in a frame at %llu changes, refused %llu; let go: another page asked for %llu, "
        "menu closed %llu, loading or world %llu, no change came %llu, other %llu; frames of 28 ms or more with a make %llu; last make %.2f ms, hand-out %.2f ms; expected inventory %.1f, magic %.1f ms; "
        "last: %s%s%s%s",
        u(st.made), u(st.used), u(st.stock), u(st.noRoom), u(st.refused), u(st.passed), u(st.dropsClose), u(st.dropsWorld), u(st.late), u(st.dropsOther), u(st.longFrames), st.lastMs, st.lastHandMs,
        st.est[0], st.est[1], *st.lastWhy ? st.lastWhy : "nothing refused", st.stopped || st.no ? "; off for this session" : "", st.kindOff[0] ? "; no inventory page this session" : "",
        st.kindOff[1] ? "; no magic page this session" : "");
}
}  // namespace tp
}  // namespace
