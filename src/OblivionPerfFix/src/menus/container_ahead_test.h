// Self-test of ContainerSlateAhead (container_ahead.h) with fakes; part of menu_pageahead.cpp, after TabPageSlateTestSteps. It uses the fakes of
// TabPagePartsTestSteps (made hints and rows), TabPageAheadTestSteps (the input component) and MapPageSlateTestSteps (the widgets: the menu -> 1, 2;
// 1 -> 3, 4; 2 (excluded) -> 5, 6 (excluded)).
namespace {
alignas(8) uint8_t g_caRoot[2][0x40];  // the menu object, and another one
int CaChildren(void* w, void** out, int max)
{
    if (w == g_caRoot[0] || w == g_caRoot[1]) return out[0] = &g_slW[1], out[1] = &g_slW[2], 2;
    return SlTestChildren(w, out, max);
}
}  // namespace
int ContainerAheadTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) ++fails, Log("[container] self-test FAILED: %s", what);
    };
    const State saved = g;
    const tp::St savedTp = tp::st;
    const ch::St savedCh = ch::st;
    const TabPageSites savedSites = tp::g_sites;
    const pt::HintSt savedPtHints = pt::hs;
    const NameId savedHint = hn::h.name;
    const sl::St savedS = sl::s;
    const sl::Cnt savedC[sl::kSets] = {sl::hs[0].c, sl::hs[1].c, sl::hs[2].c};
    const bool savedKeys = ca::g_keySites.load();
    const int savedMap = sl::mode.load(), savedTab = sl::tabMode.load(), savedCont = sl::contMode.load(), savedMode = ca::g_mode.load(), savedParts = ca::g_parts.load();
    const ca::St savedCa = ca::st;
    const pt::HintSt savedHints = ca::hs;
    pt::RowSt savedRows[ca::kMaxLists];
    for (int i = 0; i < ca::kMaxLists; ++i) savedRows[i] = ca::rows[i];
    g = State{};
    g_testOn = true;
    static uint8_t world[8], world2[8], lp[8];
    alignas(8) static uint8_t rootCls[0x40], hintCls[0x40], rowCls[0x40], treeCls[0x40], partCls[0x40], rootTree[2][0x40], part[4][0x40], tree[4][0x40], strange[0x40];
    const auto name = [](uint8_t* c, uint32_t n) { const NameId id{n, 0}; memcpy(c + kObjName, &id, 8); };
    const auto put = [](uint8_t* o, size_t at, const void* p) { memcpy(o + at, &p, 8); };
    name(hintCls, 79), name(rowCls, 80), name(treeCls, 81), name(partCls, 82), name(rootCls, 90);
    // menu -> its widget tree -> a part (0: the footer, 1 and 2: the two sides' lists, 3: the other menu's footer) -> that part's widget tree = the owner of its hints or rows
    for (int m = 0; m < 2; ++m) put(g_caRoot[m], kObjClass, rootCls), put(rootTree[m], kObjClass, treeCls), put(rootTree[m], kObjOuter, g_caRoot[m]);
    for (int i = 0; i < 4; ++i) put(part[i], kObjClass, partCls), put(part[i], kObjOuter, rootTree[i == 3]), put(tree[i], kObjClass, treeCls), put(tree[i], kObjOuter, part[i]);
    put(strange, kObjClass, treeCls);  // the tree of some other menu
    for (auto& o : g_ppObj) put(o, kObjClass, rowCls);
    void* const root = g_caRoot[0];
    g_testImage = &TestImage, g_testVt = &TestVt, g_testComp = g_tComp, g_testCompSize = 0x100;
    g_testFreeBind = [](void*) { ++g_tpFreed; };
    pt::testMake = &PpMake;
    ch::testSig = [](void*) { return g_ppSig; };
    g_slVt[0x100 / 8] = reinterpret_cast<void*>(&FakeSync), g_slVt[0x108 / 8] = reinterpret_cast<void*>(&FakeRebuilt);
    sl::Held& cont = sl::hs[sl::kSetCont];
    int hints = 0, rows = 0;  // what the last opening got from us
    auto frame = [&] {
        const uint64_t took = MenuPageAheadFrameEdge();
        MenuPageAheadFrameEnd();
        return took;
    };
    auto frames = [&](int n) { while (n-- > 0) frame(); };
    auto session = [&](int value, int parts) {  // the other keys off; no container opened yet
        g = State{};
        tp::st = tp::St{}, ch::st = ch::St{}, pt::hs = pt::HintSt{}, ca::st = ca::St{}, ca::hs = pt::HintSt{"[container]"};
        for (pt::RowSt& r : ca::rows) r = pt::RowSt{"[container]"};
        g.orig = &TestOrig;
        hn::h.name = NameId{79, 0}, g.nTree = NameId{81, 0}, ca::st.nRoot = NameId{90, 0}, ca::st.nRow = NameId{80, 0};
        tp::g_sites = TabPageSites{kTpKeys, &TpRemoveAt, &TpBind};
        SetMenuPageAhead(0, 32, 0, 0, 0), SetMapPageAhead(0, 2, 0), SetMenuHintAhead(0), SetCharPageAhead(0), SetTabPageAhead(0);
        g_testWorld = world, g_testDepth = 0, g_testFade = 0, g_testGameUp = 1, g_testUe4ss = 0, g_testNamed = 0, g_testFreeze = 0, g_testNowUs = 5000;
        g_testPrebuildHeld = false, g_testSinceOpenUs = 0, g_testBuildMs = 9, g_testAgeUs = 0, g_testDead = nullptr, g_testUnrooted = 0;
        g_testNeverRoot = root, g_testRootTouched = false;
        g_tImg = 1, g_tStock = g_tMade = g_ppMade = 0, g_ppRowBinds = g_ppRowWrites = false, g_ppSig = 0x51;
        g_tpRemoved = g_tpBound = g_tpFreed = 0;
        ch::testShell = false, ch::testEpoch = 0, ch::testInput = 0, ch::testSlate = nullptr, ch::testIcons = 0;
        pt::testSet = 0, pt::testHintPrint = pt::testRowPrint = 0x77, pt::testPartMs = 0.5;
        ca::testUp = false, ca::testRootPrint = 0x77, ca::testAddUs = 0, ca::testMs = 6, ca::testLookMs = 1;
        sl::s = sl::St{};
        sl::s.vtSync = 0x100, sl::s.vtRebuilt = 0x108, sl::s.found = true, sl::s.myOff = static_cast<int>(offsetof(FakeW, pair));
        sl::testChildren = &CaChildren, sl::testDenied = &SlTestDenied, sl::testTake = &SlTestTake, sl::testRelease = &SlTestRelease;
        sl::testOldSlate = nullptr, sl::testParent = nullptr, sl::testRelMs = 0;
        for (int i = 0; i < 8; ++i) g_slW[i] = FakeW{g_slVt, i, {}}, g_slW2[i] = FakeW{g_slVt, i, {}}, g_slW3[i] = FakeW{g_slVt, i, {}};
        g_slReleased = 0, g_slTraceN = 0, g_slStray = false, g_slPairCheck = false, g_slAddIn = -1, sl::nRel = 0;
        for (int k = 0; k < sl::kSets; ++k) {
            const sl::Use u(k);
            sl::ResetHeld();
            sl::hp->c = sl::Cnt{};
        }
        sl::mode.store(0), sl::tabMode.store(0), sl::contMode.store(value && (parts & ca::kSlate) ? 1 : 0);
        ca::g_mode.store(value), ca::g_parts.store(parts), ca::g_keySites.store(true);
        TestComp(3, 60, 2);
        TpHeader(g_tpOwn, 5, 20);
        frame();
    };
    const auto ours = [](void* o) { return o >= static_cast<void*>(g_ppObj) && o < static_cast<void*>(g_ppObj + 64); };
    auto hint = [&](int at = 0) { return CreateHook(tree[at], hintCls, 0, g_testWorld, lp); };
    auto row = [&](int side = 0) { return CreateHook(tree[1 + side], rowCls, 0, g_testWorld, lp); };
    auto take = [&](void* w) { MenuPageAheadBeforeTake(w), MenuPageAheadAfterTake(w); };
    auto trace = [&]() { g_slTrace[g_slTraceN] = 0; return std::string_view(g_slTrace, static_cast<size_t>(g_slTraceN)); };
    const auto pairs = [&](std::initializer_list<int> ids, bool set) {
        for (int i : ids)
            if ((g_slW[i].pair[0] != 0) != set) return false;
        return true;
    };
    // an opening as the game does it: the menu's take, inside it its parts' takes and then its hints; the rows later in the same frame. true = its held calls were waiting for the takes
    auto open = [&](int nHints, int rowsA, int rowsB = 0) {
        g_testNamed = 1, hints = rows = 0, g_slTraceN = 0;
        MenuPageAheadBeforeTake(root);
        const bool armed = cont.armed;
        take(&g_slW[5]), take(&g_slW[1]);
        for (int i = 0; i < nHints; ++i) hints += ours(hint());
        ca::testUp = true;
        MenuPageAheadAfterTake(root);
        for (int i = 0; i < rowsA; ++i) rows += ours(row(0));
        for (int i = 0; i < rowsB; ++i) rows += ours(row(1));
        frame();
        return armed;
    };
    auto close = [&] { ca::testUp = false, g_testNamed = 0, frame(); };
    auto ready = [&](int value = 1, int parts = 7) {  // opened once, closed, all made
        session(value, parts);
        open(7, 8), frames(5), close(), frames(14);
        return ca::RowsHeld() == 8 && ca::hs.n == 7 && cont.page == root;
    };

    // ---- learn, make, hand out
    session(1, 7);
    frames(20);
    check(ca::RowsHeld() == 0 && ca::hs.n == 0 && !cont.page && g_ppMade == 0, "nothing before the first opening");
    check(!open(7, 8) && hints == 0 && rows == 0 && g_tStock == 15, "the first opening is the game's own");
    check(ca::st.root.obj == root && ca::hs.want == 7 && ca::rows[0].want == 8 && ca::rows[0].askOuter.obj == tree[1], "learnt: the menu, seven hints, eight rows of the first side");
    frames(10);
    check(g_ppMade == 0 && !cont.page, "nothing while it is open");
    close();
    check(frame() == 0 && frame() == 0 && g_ppMade == 0, "nothing in the first two frames after the close");
    check(frame() > 0 && ca::RowsHeld() == 1 && ca::rows[0].checked, "the session's first row alone in its frame, reported as work");
    check(TestNum(0x40) == 3 && TpOwnThere(5), "the player's key events untouched by it");
    {
        bool two = true;
        for (const int n : {3, 5, 7, 8}) frame(), two = two && ca::RowsHeld() == n && ca::hs.n == 0;
        check(two, "then two rows per frame");
        two = true;
        for (const int n : {2, 4, 6, 7}) frame(), two = two && ca::hs.n == n && ca::RowsHeld() == 8 && !ca::st.looked;
        check(two, "then two hints per frame");
    }
    check(frame() > 0 && ca::st.looked && !cont.page, "then a frame for noting the menu's memory");
    check(frame() > 0 && cont.page == root && cont.n == 2 && cont.nRec == 8 && cont.guard && cont.kept && g_slTraceN == 0 && ca::st.built == 1, "then the drawing objects: two parts, no call made (all held)");
    check(pairs({1, 3, 4, 5}, false) && sl::SetNow() == sl::kSetMap, "their widgets look as without Slate; the set in use is the map's again");
    check(frame() == 0 && g_ppMade == 15 && g_tStock == 15, "nothing more: all is there");
    g_slPairCheck = true;
    check(open(7, 8) && hints == 7 && rows == 8 && g_tStock == 15, "the next opening gets all of it, the game makes none");
    g_slPairCheck = false;
    check(trace() == "S5R5S3R3S4R4S1R1" && pairs({1, 3, 4, 5}, true) && cont.c.adopted == 2 && !cont.page && !cont.armed && g_slReleased == 0, "the held calls are made at each part's take, in the game's order; the set is closed");
    check(!g_testRootTouched && g_testUnrooted == 15 && sl::nRel == 0, "the menu itself is never rooted or un-rooted; the fifteen others lose our root flag at the hand-out");
    frames(5), close(), frames(13);
    check(ca::RowsHeld() == 8 && ca::hs.n == 7 && cont.page == root && ca::st.built == 2, "and again after the next close");

    // ---- opened again too soon
    session(1, 7), open(7, 8), frames(5), close();
    check(!open(7, 8) && hints == 0 && rows == 0 && g_tStock == 30, "opened again at once: the game's own");
    frames(5), close(), frames(6);
    check(ca::RowsHeld() == 7 && ca::hs.n == 0, "half ready");
    check(!open(7, 8) && rows == 7 && hints == 0 && g_tStock == 38 && g_slTraceN == 0, "what is ready is handed out, the game makes the rest");
    frames(5), close(), frames(11);
    check(ca::hs.n == 7 && ca::st.looked && !cont.page && !open(7, 8) && rows == 8 && hints == 7 && !cont.page, "opened before the drawing objects are made: rows and hints only");

    // ---- each reason to let go: found at the opening, and at a frame's end
    const auto gone = [&] { return ca::RowsHeld() == 0 && ca::hs.n == 0 && !cont.page && !cont.armed && g_slReleased == 2 && g_slTraceN == 0 && !g_testRootTouched && sl::nRel == 0; };
    const auto refuse = [&](auto what, const char* text) {
        const bool had = ready();
        what();
        check(had && !open(7, 8) && hints == 0 && rows == 0 && gone(), text);
        g_testDead = nullptr;
    };
    const auto let = [&](auto what, const char* text) {
        const bool had = ready();
        what();
        MenuPageAheadFrameEnd(), MenuPageAheadFrameEnd();
        check(had && gone(), text);
        g_testDead = nullptr;
    };
    refuse([&] { ch::testInput = 1; }, "keyboard or pad changed: the game's own opening, all given back before the take");
    refuse([&] { ch::testEpoch = 1; }, "a setting or the language changed: the game's own opening");
    refuse([&] { pt::testSet = 1; }, "the settings were opened: the game's own opening");
    refuse([&] { g_testWorld = world2; }, "another world: the game's own opening");
    refuse([&] { g_testUe4ss = 1; }, "UE4SS loaded: the game's own opening");
    refuse([&] { ca::g_mode.store(0), sl::contMode.store(0); }, "key off: the game's own opening");
    let([&] { ch::testInput = 1; }, "keyboard or pad changed: let go");
    frames(13);
    check(ca::RowsHeld() == 8 && ca::hs.n == 7 && cont.page == root && ca::hs.sp[0].input == 1, "and made again for the other device");
    let([&] { ch::testEpoch = 1; }, "a setting changed: let go");
    let([&] { pt::testSet = 1; }, "the settings were opened: let go");
    frames(13);
    check(open(7, 8) && hints == 7 && rows == 8, "made again after the settings, and handed out");
    let([&] { g_testWorld = world2; }, "another world: let go");
    let([&] { g_testUe4ss = 1; }, "UE4SS loaded: let go");
    frames(20);
    check(ca::RowsHeld() == 0 && ca::hs.n == 0 && !cont.page, "and nothing is made with it at value 1");
    let([&] { ca::g_mode.store(0), sl::contMode.store(0); }, "key off live: let go");
    let([&] { g_testDead = lp; }, "the player is gone: let go");
    let([&] { g_testDead = root; }, "the menu object is gone: let go");
    check(!ca::st.root.obj && ca::rows[0].want == 0, "and forgotten");
    let([&] { g_testFreeze = 1; }, "a loading screen: let go");
    g_testFreeze = 0, frames(20);
    check(ca::RowsHeld() == 0 && ca::hs.n == 0 && !cont.page, "nothing in the first moments after it");
    ca::testAddUs = 2000000, frames(14);
    check(ca::RowsHeld() == 8 && ca::hs.n == 7 && cont.page == root, "then made again, the menu is still the same object");
    check(ready(), "ready for a loading screen that is seen in its first frame");
    g_testFreeze = 1, MenuPageAheadFrameEnd();
    check(gone(), "all is given back in that first frame: the old world may be thrown away in the next");

    // ---- given back over several frames; the menu is opened in between
    check(ready(), "ready for a slow give-back");
    sl::testRelMs = 3, ch::testInput = 1;
    MenuPageAheadFrameEnd(), MenuPageAheadFrameEnd();
    check(ca::st.leaving && cont.page == root && g_slReleased == 1 && pairs({1, 3, 4}, true) && pairs({5}, false), "3 ms use a frame up: one part given back, the other still looks as without Slate");
    check(frame() == 0 && g_slReleased == 2 && !cont.page && !ca::st.leaving, "the other one in the next frame; nothing is made beside it");
    check(ready(), "ready for an opening in between");
    sl::testRelMs = 3, ch::testInput = 1;
    MenuPageAheadFrameEnd(), MenuPageAheadFrameEnd();
    check(g_slReleased == 1 && !open(7, 8) && gone() && !ca::st.leaving, "opened in between: the rest is given back before the take, no held call is made");

    // ---- the menu was written to after the build
    check(ready(), "ready for a write");
    g_tImg = 4;
    check(open(7, 8) && cont.c.changed == 2 && cont.c.adopted == 0 && g_slReleased == 2 && g_slTraceN == 0 && hints == 7 && rows == 8, "parts written to since: given back at their takes, none of their calls made by us; rows and hints still fit");
    session(1, 7), open(7, 8), frames(5), close(), frames(12);
    g_tImg = 3;
    check(ca::st.looked && frame() > 0 && !cont.page && ca::st.tries == 1, "the menu was not at rest between noting and making: not made");
    frames(29);
    check(!cont.page, "not tried again at once");
    frames(3);
    check(cont.page == root && ca::st.built == 1 && ca::st.notBuilt == 0, "the second try, half a second later, makes them");

    // ---- a row that was written to, one that has Slate
    check(ready(), "ready for a written row");
    g_ppSig = 0x52;
    check(open(7, 8) && rows == 0 && hints == 7 && ca::rows[0].refused == 1 && ca::RowsHeld() == 0, "a row was written to: the game's own rows");
    check(ready(), "ready for a row with Slate");
    ch::testSlate = ca::rows[0].row[0].obj;
    check(open(7, 8) && rows == 0 && hints == 7, "a row has Slate: the game's own rows");
    check(ready(), "ready for a hint with Slate");
    ch::testSlate = ca::hs.sp[0].w.obj, MenuPageAheadFrameEnd();
    check(ca::hs.stopped && ca::hs.n == 0, "a waiting hint got Slate: none in this session any more");

    // ---- something took an inner widget out of the closed menu and it was freed, while its part's root lives on
    check(ready(), "ready for an inner widget that goes");
    g_testDead = &g_slW[3], ch::testInput = 1;
    MenuPageAheadFrameEnd(), MenuPageAheadFrameEnd();
    check(!cont.page && g_slReleased == 2 && cont.c.gone == 1 && pairs({3}, false) && pairs({1, 4, 5}, true), "let go: nothing is written to the widget that went, the others get their pointers back");
    g_testDead = nullptr;
    check(ready(), "ready for the same at an opening");
    g_testDead = &g_slW[3], g_tImg = 4;
    check(open(7, 8) && cont.c.changed == 2 && cont.c.adopted == 0 && cont.c.gone == 1 && g_slReleased == 2 && g_slTraceN == 0 && pairs({3}, false) && pairs({1, 4, 5}, true), "at an opening: its part is given back, nothing is written to it, none of its calls is made");
    g_testDead = nullptr;

    // ---- a part of the last opening that dies late
    session(1, 7), open(7, 8), frames(5), close();
    sl::testOldSlate = &g_slW[3], frames(13);
    check(ca::RowsHeld() == 8 && !cont.page && ca::st.tries == 1 && !sl::s.contStopped && !sl::s.stopped && g_slReleased == 0, "an inner widget still has its old drawing objects: nothing is built, nothing is stopped");
    sl::testOldSlate = nullptr, frames(32);
    check(cont.page == root, "built once it is gone");
    session(1, 7), open(7, 8), frames(5), close();
    sl::testOldSlate = &g_slW[3], frames(120);
    check(!cont.page && ca::st.tries == ca::kTries && ca::st.notBuilt == 1, "it never goes: three tries, then not after this close");
    sl::testOldSlate = nullptr;
    open(7, 8), frames(5), close(), frames(14);
    check(cont.page == root, "but after the next one");

    // ---- something else takes a held part, or adds to one, while the menu is closed
    check(ready(), "ready for a foreign take");
    take(&g_slW[6]);
    check(cont.page == root, "a widget of the part left to the game: nothing of ours");
    take(&g_slW[3]);
    check(!cont.page && g_slReleased == 2 && g_slTraceN == 0 && ca::st.foreign == 1 && ca::RowsHeld() == 8, "a held widget is taken by itself: all drawing objects are given back before, rows and hints stay");
    frames(20);
    check(!cont.page, "not made again at once");
    frames(14);
    check(cont.page == root, "but later");
    check(ready(), "ready for an added widget");
    sl::testParent = [](void* w) -> void* { return static_cast<FakeW*>(w)->id == 7 ? &g_slW[2] : nullptr; };
    take(&g_slW[7]);
    check(cont.page == root && cont.c.earlyAdds == 0, "added to the part left to the game: nothing of ours");
    sl::testParent = [](void* w) -> void* { return static_cast<FakeW*>(w)->id == 7 ? &g_slW[4] : nullptr; };
    take(&g_slW[7]);
    check(cont.c.earlyAdds == 1 && sl::s.contStopped && !sl::s.stopped, "added to a held part: the container's drawing objects stop for the session, the other pages' keys do not");
    {
        const sl::Use u(sl::kSetCont);
        check(sl::AddedSince(cont.r[0], &g_slW[7]) && !sl::AddedSince(cont.r[0], &g_slW[4]), "the added widget keeps its end script, the held ones have none to run");
    }
    MenuPageAheadFrameEnd(), MenuPageAheadFrameEnd();
    check(!cont.page && g_slReleased == 2 && g_slTraceN == 0 && ca::RowsHeld() == 8, "given back, rows and hints stay");
    open(7, 8), frames(5), close(), frames(40);
    check(!cont.page && ca::RowsHeld() == 8 && ca::hs.n == 7, "from then on rows and hints only");
    // the menu was taken past us
    check(ready(), "ready for a take past us");
    ca::testUp = true, take(root);
    check(!cont.page && sl::s.contStopped && sl::s.leaked == 2 && g_slReleased == 0 && g_slTraceN == 0 && ca::st.opens == 1, "the menu has drawing objects that are not ours: nothing is touched, off for this session");

    // ---- the frame's room, menus, the parts one by one
    session(1, 7), open(7, 8), frames(5), close();
    g_testNowUs = 13600, frames(10);
    check(g_ppMade == 0 && ca::st.noRoom == 1, "13.6 ms of work in the frame: nothing, counted once");
    g_testNowUs = 5000, frames(10);
    check(ca::hs.n == 7 && ca::st.looked && !cont.page, "room again: rows, hints and the noting");
    g_testNowUs = 9000, frames(3);
    check(!cont.page, "9 ms of work + 1.25 x 6 > 16: no drawing objects");
    g_testNowUs = 8000;
    check(frame() > 0 && cont.page == root && ca::st.worstFrame == 14 && ca::st.longFrames == 0, "8 ms: made, the frame's length is noted");
    session(1, 7), open(7, 8), frames(5), close(), g_testNamed = 1, frames(20);
    check(g_ppMade == 0 && !cont.page, "another menu is open: nothing");
    g_testNamed = 0, frames(13);
    check(cont.page == root, "made after it closed");
    session(1, ca::kRows), open(7, 8), frames(5), close(), frames(40);
    check(ca::RowsHeld() == 8 && ca::hs.n == 0 && !cont.page && !open(7, 8) && rows == 8 && hints == 0, "part 1 alone: rows");
    session(1, ca::kHints), open(7, 8), frames(5), close(), frames(40);
    check(ca::RowsHeld() == 0 && ca::hs.n == 7 && !cont.page && !open(7, 8) && rows == 0 && hints == 7, "part 2 alone: hints");
    session(1, ca::kSlate), open(7, 8), frames(5), close(), frames(40);
    check(ca::RowsHeld() == 0 && ca::hs.n == 0 && cont.page == root && open(7, 8) && rows == 0 && hints == 0 && cont.c.adopted == 2, "part 4 alone: drawing objects");
    check(ready(), "ready for a part switched off");
    ca::g_parts.store(ca::kRows | ca::kHints), sl::contMode.store(0), frames(3);
    check(!cont.page && g_slReleased == 2 && ca::RowsHeld() == 8 && ca::hs.n == 7, "part 4 switched off live: only its things go");
    ca::g_parts.store(ca::kHints), frame();
    check(ca::RowsHeld() == 0 && ca::hs.n == 7, "part 1 switched off live");

    // ---- shop after chest, two sides, other numbers
    check(ready(), "ready for fewer rows");
    check(open(7, 3) && rows == 3 && ca::RowsHeld() == 5, "a container with three things: three rows");
    frames(5);
    check(ca::RowsHeld() == 0 && ca::rows[0].want == 3 && ca::rows[0].let == 5, "the others are let go a few frames later");
    close(), frames(14);
    check(ca::RowsHeld() == 3 && open(5, 10, 2) && rows == 3 && hints == 5 && ca::hs.n == 0, "more rows than ready, a second side, fewer hints: the game makes the rest, the hint left over goes");
    check(ca::rows[0].want == 10 && ca::rows[1].want == 2 && ca::rows[1].askOuter.obj == tree[2] && ca::hs.want == 5, "learnt for both sides");
    frames(5), close(), frames(16);
    check(ca::rows[0].n == 10 && ca::rows[1].n == 2 && ca::hs.n == 5 && open(5, 10, 2) && rows == 12 && hints == 5, "both sides made and handed out, each its own");
    frames(5);
    check(!ours(row(1)) && !ours(row(0)) && !ours(hint()) && ca::rows[1].want == 2, "later rows and hints of the open menu are the game's own, and not counted");
    session(1, 7), open(7, 8), frames(5);
    (void)row(1), (void)row(1);
    check(ca::rows[1].want == 0, "a side first shown later needs no rows at the next opening");
    session(1, 7), open(20, 40), frames(5), close(), frames(40);
    check(ca::RowsHeld() == pt::kRowRoom && ca::hs.n == pt::kMaxHints, "at most sixteen rows and twelve hints");
    // another menu object: forgotten and learnt anew
    check(ready(), "ready for another menu object");
    g_testNamed = 1;
    MenuPageAheadBeforeTake(g_caRoot[1]);
    check(gone() && ca::st.root.obj == g_caRoot[1] && !ours(hint(3)), "another container menu: all let go");
    ca::testUp = true, MenuPageAheadAfterTake(g_caRoot[1]);
    check(ca::hs.want == 1 && ca::hs.args.outer.obj == tree[3] && ca::rows[0].want == 0 && !ours(row(0)) && ca::rows[0].want == 0, "learnt from the new one; the old one's rows are no longer ours");

    // ---- only the game's own classes
    session(1, 7), ca::testRootPrint = 0, open(7, 8), frames(5), close(), frames(40);
    check(g_ppMade == 0 && !cont.page && ca::st.listLogged, "a menu that is not on the list: nothing");
    session(1, 7), pt::testRowPrint = 0, open(7, 8), frames(5), close(), frames(40);
    check(ca::RowsHeld() == 0 && ca::hs.n == 7 && cont.page == root, "a row class that is not on the list: no rows");
    session(1, 7), pt::testHintPrint = 0, open(7, 8), frames(5), close(), frames(40);
    check(ca::RowsHeld() == 8 && ca::hs.n == 0 && cont.page == root, "a hint class that is not on the list: no hints");
    session(1, 7), ca::g_keySites.store(false), open(7, 8), frames(5), close(), frames(40);
    check(ca::RowsHeld() == 0 && g_ppMade == 7 && ca::hs.n == 7 && cont.page == root && !ca::st.rowsOff, "the key events' place is not known: no rows, hints and drawing objects stay");
    session(1, 7), g_ppRowBinds = true, open(7, 8), frames(5), close(), frames(3);
    check(g_ppMade == 1 && ca::st.rowsOff && ca::RowsHeld() == 0 && TestNum(0x40) == 3, "a row that binds key events: taken off again");
    g_ppRowBinds = false, frames(40);
    check(ca::RowsHeld() == 0 && ca::hs.n == 7 && cont.page == root, "no rows in this session then, the rest stays");
    session(1, 7), g_ppRowWrites = true, open(7, 8), frames(5), close(), frames(40);
    check(ca::st.rowsOff && ca::RowsHeld() == 0 && g_ppMade == 8, "a row that writes to its menu: one try, no rows in this session (the seven others are hints)");

    // ---- the lab values, and whose hint it is
    session(2, 7), g_testUe4ss = 1, open(7, 8), frames(5), close(), frames(40);
    check(g_ppMade == 0 && !cont.page && !open(7, 8) && g_tStock == 30, "value 2: the second opening is the game's own");
    frames(5), close(), frames(14);
    check(open(7, 8) && rows == 8 && hints == 7, "value 2: the third has all, with UE4SS too");
    session(3, 7), g_testUe4ss = 1, ca::testRootPrint = pt::testRowPrint = pt::testHintPrint = 0, open(7, 8), frames(5), close(), frames(14);
    check(open(7, 8) && rows == 8 && hints == 7, "value 3: any class, with UE4SS");
    session(1, 7);
    SetTabPageAhead(1);
    tp::testView = tp::View{}, tp::testView.ok = true, tp::testView.cur = tp::testView.next = 0;
    pt::hs.print = 0x11;
    open(7, 0);
    check(pt::hs.stock == 0 && !pt::hs.args.known && ca::hs.args.outer.obj == tree[0], "the container's hints are not counted for the player menu's pages");
    check(ca::hs.print == 0x77 && pt::hs.print == 0x11, "a container hint seen first fills the container's print, not the player menu's");
    (void)CreateHook(strange, hintCls, 0, world, lp);
    check(pt::hs.asked == 1 && ca::hs.args.outer.obj == tree[0] && ca::hs.want == 7, "another menu's hint is not the container's");
    tp::testView = tp::View{}, SetTabPageAhead(0);

    // ---- all three sets at once
    session(1, 7);
    {
        Spare a, b;
        a.w = Weak{&g_slW2[0], 0, 0}, b.w = Weak{&g_slW3[0], 0, 0}, a.image = b.image = 1, a.treeN = b.treeN = 7;
        sl::mode.store(1), sl::tabMode.store(1);
        check(!sl::Build(a, false), "three sets: the map's");
        const sl::Use u(sl::kSetTab);
        check(!sl::Build(b, false), "three sets: the waiting tab page's");
    }
    open(7, 8), frames(5), close(), frames(14);
    const auto whole = [&](int set, void* page) { return sl::hs[set].page == page && sl::hs[set].n == 2 && sl::hs[set].nRec == 8 && !sl::hs[set].armed && sl::hs[set].c.adopted == 0 && sl::hs[set].c.released == 0; };
    check(cont.page == root && whole(sl::kSetMap, &g_slW2[0]) && whole(sl::kSetTab, &g_slW3[0]), "three sets: the container's is built while both others are held");
    check(open(7, 8) && cont.c.adopted == 2 && !cont.page && whole(sl::kSetMap, &g_slW2[0]) && whole(sl::kSetTab, &g_slW3[0]) && g_slW2[1].pair[0] == 0 && g_slW3[1].pair[0] == 0, "three sets: opened, the others are still whole");
    sl::mode.store(0), sl::tabMode.store(0);

    // ---- the setter: a lab key for now
    session(0, 7);
    SetContainerSlateAhead(1, 0xFF);
    check(ca::Mode() == 0 && sl::contMode.load() == 0, "public build: it stays off whatever the ini says");

    for (int k = 0; k < sl::kSets; ++k) {
        const sl::Use u(k);
        sl::ResetHeld();
        sl::hp->c = savedC[k];
    }
    ca::g_keySites.store(savedKeys);
    cont.guard = cont.kept = false, cont.img = nullptr;
    sl::nRel = 0, sl::s = savedS, sl::mode.store(savedMap), sl::tabMode.store(savedTab), sl::contMode.store(savedCont);
    sl::testChildren = nullptr, sl::testDenied = nullptr, sl::testTake = nullptr, sl::testRelease = nullptr, sl::testParent = nullptr, sl::testOldSlate = nullptr, sl::testRelMs = 0;
    g_slPairCheck = false;
    ca::g_mode.store(savedMode), ca::g_parts.store(savedParts), ca::st = savedCa, ca::hs = savedHints;
    for (int i = 0; i < ca::kMaxLists; ++i) ca::rows[i] = savedRows[i];
    ca::testUp = false, ca::testRootPrint = 0, ca::testAddUs = 0, ca::testMs = ca::testLookMs = -1;
    ch::testShell = false, ch::testEpoch = 0, ch::testInput = 0, ch::testSlate = nullptr, ch::testIcons = 0, ch::testSig = nullptr;
    pt::testMake = nullptr, pt::testSet = 0, pt::testRowPrint = pt::testHintPrint = 0, pt::testPartMs = -1;
    g_ppRowBinds = g_ppRowWrites = false, g_testNeverRoot = nullptr, g_testRootTouched = false, g_testDead = nullptr;
    g_testNamed = 0, g_testMenuPage = -1, g_testSinceOpenUs = 0, g_testBuildMs = -1, g_testUe4ss = -1, g_testGameUp = -1, g_testAgeUs = 0, g_testNowUs = -1, g_testPrebuildHeld = false;
    g_testFreeBind = nullptr, g_tImg = 1, g_testVt = nullptr, g_testImage = nullptr, g_testComp = nullptr, g_testCompSize = 0;
    g_testWorld = nullptr, g_testFreeze = -2, g_testFade = 0, g_testDepth = -1, g_testOn = false;
    g_mode.store(0), g_mapMode.store(0);
    g = saved;
    tp::st = savedTp, ch::st = savedCh, tp::g_sites = savedSites, pt::hs = savedPtHints, hn::h.name = savedHint;
    return fails;
}
