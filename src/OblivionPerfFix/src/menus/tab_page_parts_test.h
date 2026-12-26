// Self-test of TabPageAhead's smaller parts (tab_page_parts.h) with fakes; part of menu_pageahead.cpp, after TabPageAheadTestSteps, whose fakes it uses.
namespace {
alignas(8) uint8_t g_ppObj[64][0x40];  // made hints and rows
int g_ppMade = 0;
bool g_ppRowBinds = false, g_ppRowWrites = false;
uint64_t g_ppSig = 0x51;
void* PpMake(void*)
{
    void* const o = g_ppObj[g_ppMade++ % 64];
    if (g_ppRowBinds) TestAppend(1);
    if (g_ppRowWrites) g_tImg = 2;
    return o;
}
}  // namespace
int TabPagePartsTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) ++fails, Log("[tabpage] self-test FAILED: %s", what);
    };
    const State saved = g;
    const tp::St savedSt = tp::st;
    const ch::St savedCh = ch::st;
    const TabPageSites savedSites = tp::g_sites;
    const pt::HintSt savedHints = pt::hs;
    const pt::RowSt savedRows = pt::rs;
    const NameId savedHint = hn::h.name;
    const int savedParts = pt::g_parts.load();
    g = State{};
    g_testOn = true;
    static uint8_t outer[8], world[8], world2[8], lp[8], footer[2][8];
    alignas(8) static uint8_t cls[2][0x40], hintCls[2][0x40], rowCls[0x40], otherRow[0x40], treeCls[0x40], partCls[0x80], partProp[0x80], part[2][0x40], tree[2][0x40];
    const auto name = [](uint8_t* c, uint32_t n) { const NameId id{n, 0}; memcpy(c + kObjName, &id, 8); };
    const auto put = [](uint8_t* o, size_t at, const void* p) { memcpy(o + at, &p, 8); };
    name(cls[kInv], 77), name(cls[kMagic], 78), name(hintCls[0], 79), name(hintCls[1], 79), name(rowCls, 80), name(otherRow, 83), name(treeCls, 81), name(partCls, 82);
    for (int i = 0; i < 2; ++i) put(tree[i], kObjClass, treeCls), put(tree[i], kObjOuter, part[i]), put(part[i], kObjClass, partCls);
    {   // the list part's class has one property, WidgetTree, at +0x30
        const NameId id{81, 0};
        const int32_t at = 0x30;
        memcpy(partProp + kFieldName, &id, 8), memcpy(partProp + kPropOffset, &at, 4), put(partCls, kStructProps, partProp);
        for (int i = 0; i < 2; ++i) put(part[i], 0x30, tree[i]);
    }
    const auto listParts = [&](std::initializer_list<int> which) {  // the made page's objects (seven, TestImage): these list parts and nothing else we know
        for (int i = 0; i < 7; ++i) g_tree[i] = nullptr;
        int at = 2;
        for (const int i : which) g_tree[at++] = part[i];
    };
    for (auto& o : g_ppObj) put(o, kObjClass, rowCls);
    tp::testCls[0] = cls[0], tp::testCls[1] = cls[1];
    g_testMake = &TpMake, g_testImage = &TestImage, g_testVt = &TestVt, g_testComp = g_tComp, g_testCompSize = 0x100;
    g_testFreeBind = [](void*) { ++g_tpFreed; };
    pt::testMake = &PpMake;
    ch::testSig = [](void*) { return g_ppSig; };
    tp::Print list[2];
    for (int k = 0; k < 2; ++k) list[k] = {0, reinterpret_cast<uint64_t>(cls[k]), 0x5EED};
    auto look = [&](int cur, int next) {  // a click: the page shown, the page to come
        tp::testView.ok = true, tp::testView.cur = cur, tp::testView.next = next, tp::testView.wait = false;
        g_testMenuPage = cur;
        const int k = tp::KindOfPage(next);
        tp::testPrint = k >= 0 ? &list[k] : nullptr;
    };
    auto frame = [&] {
        const uint64_t took = MenuPageAheadFrameEdge();
        MenuPageAheadFrameEnd();
        return took;
    };
    auto session = [&](int mode, int page) {
        g = State{};
        tp::st = tp::St{}, ch::st = ch::St{}, pt::hs = pt::HintSt{}, pt::rs = pt::RowSt{};
        g.orig = &TestOrig;
        g.cls[kInv] = NameId{77, 0}, g.cls[kMagic] = NameId{78, 0}, hn::h.name = NameId{79, 0}, g.nTree = NameId{81, 0};
        pt::rs.nRow = NameId{80, 0}, pt::rs.nPart = NameId{82, 0};
        tp::g_sites = TabPageSites{kTpKeys, &TpRemoveAt, &TpBind};
        tp::st.outer = Weak{outer, 0, 0}, tp::st.lp = Weak{lp, 0, 0};
        SetMenuPageAhead(0, 32, 0, 0, 0), SetMapPageAhead(0, 2, 0), SetMenuHintAhead(0), SetCharPageAhead(0);
        pt::g_parts.store(pt::kAllParts);
        SetTabPageAhead(mode);
        g_testWorld = world, g_testDepth = 0, g_testFade = 0, g_testGameUp = 1, g_testUe4ss = 0, g_testNamed = 1, g_testFreeze = 0, g_testNowUs = 5000;
        g_testPrebuildHeld = false, g_testSinceOpenUs = 400000, g_testBuildMs = 9, g_testAgeUs = 0;
        g_tImg = 1, g_tAppend = true, g_tStock = g_tMade = g_ppMade = 0, g_ppRowBinds = g_ppRowWrites = false, g_ppSig = 0x51;
        g_tpRemoved = g_tpBound = g_tpFreed = 0, g_tpBothKinds = false, g_tpKeysClean = true, g_tpKind = 3, g_tpWeak[0] = 0x5000, g_tpNoKeys = false;
        ch::testShell = true, ch::testEpoch = 0, ch::testInput = 0, ch::testSlate = nullptr, ch::testIcons = 0;
        tp::testView = tp::View{}, tp::testSlot[0] = tp::testSlot[1] = nullptr, tp::testAddUs = 0, tp::testMs = 5;
        pt::testSet = 0, pt::testHintPrint = pt::testRowPrint = 0x77, listParts({1}), pt::testPartMs = 0.5;
        // the lists as the self-test's own classes
        TestComp(3, 60, 2);
        TpHeader(g_tpOwn, 5, 20);
        look(page, page);
        frame();
    };
    auto hint = [&](int foot = 0, int c = 0) { return CreateHook(footer[foot], hintCls[c], 0, g_testWorld, lp); };
    auto row = [&](int t, void* c = nullptr) { return CreateHook(tree[t], c ? c : rowCls, 0, g_testWorld, lp); };
    const auto ours = [](void* o) { return o >= static_cast<void*>(g_ppObj) && o < static_cast<void*>(g_ppObj + 64); };
    // a change on which the game asks for n hints: how many it got from us
    auto change = [&](int to, int n) {
        look(to, to);
        int got = 0;
        for (int i = 0; i < n; ++i) got += ours(hint());
        frame();
        return got;
    };
    auto frames = [&](int n) { while (n-- > 0) frame(); };

    // ---- key hints
    session(1, 0);
    pt::testHintPrint = 0x77;
    frames(5);
    check(pt::hs.made == 0, "hints: none before the game asked for any");
    check(change(2, 4) == 0 && g_tStock == 4 && pt::hs.want == 4, "hints: the first change is the game's own, four asked for");
    frame();
    check(pt::hs.n == 1, "hints: one per quiet frame");
    frames(10);
    check(pt::hs.n == 4 && pt::hs.made == 4 && MenuPageAheadFrameEdge() == 0, "hints: as many as were asked for, no more");
    MenuPageAheadFrameEnd();
    check(change(0, 3) == 3 && pt::hs.n == 2 && pt::hs.made == 5 && g_tStock == 4, "hints: the next change gets them; one more is made at that frame's end when it was a quiet one");
    frames(5);
    check(pt::hs.n == 4 && change(2, 6) == 4 && g_tStock == 6 && pt::hs.want == 6, "hints: filled up again; two more than kept: the game makes those");
    frames(10);
    check(pt::hs.n == 6, "hints: then six");
    check(CreateHook(footer[0], hintCls[0], 5, world, lp) == g_fakeStock && pt::hs.n == 6, "hints: a create with a name is none of ours");
    g_testDepth = 1;
    check(!ours(hint()) && pt::hs.n == 6, "hints: the menu's opening is not served from here");
    g_testDepth = 0;
    const auto refuse = [&](auto what, const char* text) {  // six wait; something changed; the next create is the game's and all are let go
        session(1, 0);
        change(2, 6), frames(10);
        const bool had = pt::hs.n == 6;
        what();
        check(had && !ours(hint(0)) && pt::hs.n == 0, text);
    };
    refuse([&] { ch::testInput = 1; }, "hints: keyboard or pad changed: the game's own");
    refuse([&] { ch::testEpoch = 1; }, "hints: a setting or the language changed: the game's own");
    refuse([&] { pt::testSet = 1; }, "hints: the settings were opened: the game's own");
    refuse([&] { g_testWorld = world2; }, "hints: another world: the game's own");
    refuse([&] { ch::testSlate = pt::hs.sp[0].w.obj; }, "hints: the first has Slate: the game's own");
    const auto let = [&](auto what, const char* text) {  // the same, seen at the frame's end
        session(1, 0);
        change(2, 6), frames(10);
        const bool had = pt::hs.n == 6;
        what();
        MenuPageAheadFrameEnd();
        check(had && pt::hs.n == 0, text);
    };
    let([&] { ch::testInput = 1; }, "hints: keyboard or pad changed: let go at the frame's end");
    frames(8);
    check(pt::hs.n == 6, "hints: made again for the other device");
    let([&] { ch::testEpoch = 1; }, "hints: a setting changed: let go at the frame's end");
    let([&] { look(-2, -2); }, "hints: the menu closed: let go");
    check(pt::hs.want == 6, "hints: the next opening wants as many as this one asked for");
    let([&] { SetTabPageAhead(0); }, "hints: key off live: let go");
    let([&] { g_testUe4ss = 1; }, "hints: with UE4SS none is kept at value 1");
    frames(5);
    check(pt::hs.n == 0, "hints: and none made");
    let([&] { g_testFreeze = 1; }, "hints: a loading screen: let go");
    session(1, 0);
    change(2, 6), frames(10), look(6, 6), pt::testSet = 1, frames(5);
    check(pt::hs.n == 0 && pt::hs.made == 6, "hints: the settings opened on System: let go, none made there");
    look(0, 0), frames(10);
    check(pt::hs.n == 6, "hints: made again after System is left");
    look(6, 6), frames(5);
    check(pt::hs.n == 0 && pt::hs.made == 12, "hints: System a second time in the same menu, no new count: let go, none made there");
    look(0, 0), frames(10);
    check(pt::hs.n == 6 && pt::hs.made == 18, "hints: and made again");
    session(1, 0);
    change(2, 6), look(2, 0), frames(3);
    check(pt::hs.n == 0, "hints: none while a page change is on its way");
    look(0, 0), g_testNowUs = 13600, frames(3);
    check(pt::hs.n == 0, "hints: none without room in the frame");
    session(1, 0);
    pt::testHintPrint = 0, change(2, 6), frames(5);
    check(pt::hs.made == 0 && pt::hs.printLogged, "hints: a class that is not on the list: the game's way");
    session(1, 0);
    g_testWorld = nullptr, (void)hint(), frame(), g_testWorld = world;  // the first hint right at a world change: the world is not known yet
    check(!pt::hs.args.known && !pt::hs.print, "hints: a hint without a known world teaches nothing");
    change(2, 6), frames(10);
    check(pt::hs.print == 0x77 && pt::hs.n == 6, "hints: the next one is read all the same, and hints are made ahead");
    session(1, 0);
    change(2, 6);
    const bool readA = pt::hs.print == 0x77;
    pt::testHintPrint = 0x78;  // the other class's; its first hint comes before the world is known
    g_testWorld = nullptr, (void)hint(0, 1), frame(), g_testWorld = world;
    (void)hint(0, 1);
    check(readA && pt::hs.args.known && pt::hs.print == 0x78, "hints: a known class, then another one first seen without a world: read at its next hint");
    session(1, 0);
    change(2, 20), frames(20);
    check(pt::hs.n == pt::kMaxHints, "hints: at most twelve");
    check(!ours(hint(1)) && pt::hs.n == 0 && pt::hs.args.outer.obj == footer[1], "hints: another footer: the game's own, learnt anew");
    session(1, 0);
    pt::g_parts.store(pt::kAllParts & ~pt::kHints), change(2, 6), frames(8);
    check(pt::hs.made == 0, "hints: part off: none");

    // ---- item rows. The first visit teaches: tree[0]'s page asked for n rows in its first frame
    auto visit = [&](int n) {
        look(1, 1);
        (void)CreateHook(outer, cls[kInv], 0, g_testWorld, lp);
        for (int i = 0; i < n; ++i) (void)row(0);
        frame();
        look(0, 0), frame();
    };
    auto click = [&](int n) { look(0, 1), frames(n); };                                                         // Inventory asked for, n frames until it is shown
    auto show = [&] { look(1, 1); return CreateHook(outer, cls[kInv], 0, g_testWorld, lp) == g_fakeObj[kInv]; };  // the page of that wait
    session(1, 0);
    click(1);
    check(pt::rs.n == 0 && tp::st.sp.w.obj, "rows: none before the list ever asked");
    session(1, 0);
    visit(7);
    check(pt::rs.want == 7 && pt::rs.stock == 7, "rows: the first visit is the game's own, seven asked for");
    click(1);
    check(tp::st.sp.w.obj && pt::rs.n == 0 && pt::rs.outer.obj == tree[1], "rows: the frame of the page's make has none");
    frame();
    check(pt::rs.n == 5, "rows: five in the next frame");
    frame();
    check(pt::rs.n == 7 && TestNum(0x40) == 3 && TpOwnThere(5), "rows: then the rest; the player's key events untouched");
    check(!ours(row(1)), "rows: not handed out before the page is");
    check(show() && pt::rs.given, "rows: the page goes to the game, its rows with it");
    int got = 0;
    for (int i = 0; i < 7; ++i) got += ours(row(1));
    check(got == 7 && !ours(row(1)), "rows: the list gets seven, the eighth is the game's own");
    session(1, 0);
    visit(4), click(3), show();
    check(ours(row(1)) && !ours(row(0)) && !ours(row(1, otherRow)) && pt::rs.n == 3, "rows: another list or another row class: the game's own, ours stay");
    frames(6);
    check(pt::rs.n == 0 && pt::rs.let == 3, "rows: what the list did not ask for is let go after a few frames");
    session(1, 0);
    visit(30);
    check(pt::rs.want == pt::kMaxRows, "rows: at most ten");
    session(1, 0);
    visit(4), click(3), look(0, 2), frame();
    check(pt::rs.n == 0 && pt::rs.let == 4, "rows: another page asked for: they go with their page");
    const auto rowNo = [&](auto what, const char* text) {
        session(1, 0);
        visit(4), click(3);
        const bool had = pt::rs.n == 4, given = show();
        what();
        check(had && given && !ours(row(1)) && pt::rs.n == 0, text);
    };
    rowNo([&] { g_ppSig = 0x52; }, "rows: a row was written to: the game's own");
    rowNo([&] { ch::testInput = 1; }, "rows: keyboard or pad changed: the game's own");
    rowNo([&] { ch::testEpoch = 1; }, "rows: a setting changed: the game's own");
    rowNo([&] { ch::testSlate = pt::rs.row[0].obj; }, "rows: it has Slate: the game's own");
    rowNo([&] { g_testWorld = world2; }, "rows: another world: the game's own");
    session(1, 0);
    visit(4), g_ppRowBinds = true, click(3);
    check(pt::rs.off && pt::rs.n == 0 && tp::st.sp.w.obj && TestNum(0x40) == 3, "rows: a row that binds key events: taken off again, none in this session, the page stays");
    session(1, 0);
    visit(4), g_ppRowWrites = true, click(3);
    check(pt::rs.off && pt::rs.n == 0, "rows: a row that writes to its page: none in this session");
    session(1, 0);
    visit(4), click(1), g_testNowUs = 13950, click(3);
    check(tp::st.sp.w.obj && pt::rs.made == 0, "rows: no room in the frame: none, the page stays");
    session(1, 0);
    pt::testRowPrint = 0, visit(4), click(3);
    check(pt::rs.made == 0 && tp::st.sp.w.obj, "rows: a class that is not on the list: the game's way");
    session(1, 0);
    visit(4), g_testUe4ss = 1, click(3);
    check(pt::rs.made == 0 && tp::st.sp.w.obj, "rows: with UE4SS none at value 1");
    session(1, 0);
    listParts({}), visit(4), click(3);
    check(pt::rs.made == 0 && pt::rs.parts == 0 && pt::rs.partLogs == 1 && tp::st.sp.w.obj, "rows: a page without that list part: none, told once");
    session(1, 0);
    listParts({0, 1}), visit(4), click(3);
    check(pt::rs.made == 0 && pt::rs.parts == 2 && pt::rs.partLogs == 1 && tp::st.sp.w.obj, "rows: a page with two of them: none, told once");
    look(0, 2), frame(), look(0, 0), frame(), click(3);
    check(pt::rs.partLogs == 1, "rows: the same number again is not told again");
    session(1, 0);
    visit(4), click(3);
    check(pt::rs.made == 4 && pt::rs.parts == 1 && pt::rs.partLogs == 1 && pt::rs.outer.obj == tree[1], "rows: found once: made in that part's own tree");
    session(1, 0);
    visit(4), look(-2, -2), frames(2), look(1, 1);
    (void)row(0), (void)row(0), frame();
    check(pt::rs.want == 2, "rows: after the menu closed a list at the same address counts anew");
    session(1, 0);
    visit(4), pt::g_parts.store(pt::kAllParts & ~pt::kRows), click(3);
    check(pt::rs.made == 0, "rows: part off: none");

    // ---- which frame may move the figure's refresh
    const auto may = [&](int was, int now) {
        session(1, was);
        g.edgeDue = true, look(now, now);
        return TabPageFigureMayWait();
    };
    check(may(0, 1) && may(1, 0), "figure: Character to Inventory and back");
    check(!may(2, 1) && !may(3, 1) && !may(0, 2) && !may(1, 1) && !may(-2, 1), "figure: not from or to a page without it, not without a change, not at the opening");
    (void)may(0, 1), tp::testView.closing = true;
    check(!TabPageFigureMayWait(), "figure: not while the menu closes");
    (void)may(0, 1), g.edgeDue = false;
    check(!TabPageFigureMayWait(), "figure: not without the frame's end");
    (void)may(0, 1), g_testDepth = 1;
    check(!TabPageFigureMayWait(), "figure: not inside the menu's opening");
    (void)may(0, 1), g_testDepth = 0, pt::g_parts.store(pt::kAllParts & ~pt::kFigure);
    check(!TabPageFigureMayWait(), "figure: part off");
    (void)may(0, 1), g_testUe4ss = 1;
    check(TabPageFigureMayWait(), "figure: UE4SS does not matter, no object is made");
    (void)may(0, 1), SetTabPageAhead(0);
    check(!TabPageFigureMayWait(), "figure: key off");

    SetTabPageAhead(0);
    tp::testPrint = nullptr, tp::testCls[0] = tp::testCls[1] = nullptr, tp::testMs = -1, tp::testAddUs = 0, tp::testView = tp::View{}, tp::testSlot[0] = tp::testSlot[1] = nullptr;
    ch::testShell = false, ch::testEpoch = 0, ch::testInput = 0, ch::testSlate = nullptr, ch::testIcons = 0, ch::testSig = nullptr;
    pt::testMake = nullptr, pt::testSet = 0, pt::testRowPrint = pt::testHintPrint = 0, pt::testPartMs = -1;
    g_testNamed = 0, g_testMenuPage = -1, g_testSinceOpenUs = 0, g_testBuildMs = -1, g_testUe4ss = -1, g_testGameUp = -1, g_testAgeUs = 0, g_testNowUs = -1, g_testPrebuildHeld = false;
    g_testFreeBind = nullptr, g_tAppend = false, g_tImg = 1, g_testVt = nullptr, g_testImage = nullptr, g_testComp = nullptr, g_testCompSize = 0;
    g_testWorld = nullptr, g_testFreeze = -2, g_testFade = 0, g_testMake = nullptr, g_testDepth = -1, g_testOn = false;
    for (int i = 0; i < 7; ++i) g_tree[i] = nullptr;
    g_mode.store(0), g_mapMode.store(0);
    g = saved;
    tp::st = savedSt, ch::st = savedCh, tp::g_sites = savedSites, pt::hs = savedHints, pt::rs = savedRows, hn::h.name = savedHint, pt::g_parts.store(savedParts);
    return fails;
}
