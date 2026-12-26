// Self-test of TabPageSlateAhead (tab_page_slate.h) with fakes; part of menu_pageahead.cpp, after TabPagePartsTestSteps. It uses the fakes of
// TabPageAheadTestSteps (the page, the input component) and of MapPageSlateTestSteps (the widgets: 0 -> 1, 2; 1 -> 3, 4; 2 (excluded) -> 5, 6).
namespace {
int SsChildren(void* w, void** out, int max)  // the fake page has the fake widgets 1 and 2 below it
{
    if (w == g_fakeObj[kInv] || w == g_fakeObj[kMagic]) return out[0] = &g_slW[1], out[1] = &g_slW[2], 2;
    return SlTestChildren(w, out, max);
}
}  // namespace
int TabPageSlateTestSteps()
{
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) ++fails, Log("[tabpage] Slate self-test FAILED: %s", what);
    };
    const State saved = g;
    const tp::St savedSt = tp::st;
    const ch::St savedCh = ch::st;
    const TabPageSites savedSites = tp::g_sites;
    const pt::HintSt savedHints = pt::hs;
    const pt::RowSt savedRows = pt::rs;
    const int savedParts = pt::g_parts.load();
    const sl::St savedS = sl::s;
    const ts::St savedTs = ts::st;
    const sl::Cnt savedC[sl::kSets] = {sl::hs[0].c, sl::hs[1].c, sl::hs[2].c};
    const int savedValue = sl::tabMode.load(), savedMap = sl::mode.load();
    const bool savedGuard = sl::hs[sl::kSetTab].guard;
    ImgRec* const savedImg = sl::hs[sl::kSetTab].img;
    g = State{};
    g_testOn = true;
    static uint8_t outer[8], world[8], lp[8];
    alignas(8) static uint8_t cls[2][0x40];
    const NameId names[2] = {{77, 0}, {78, 0}};
    memcpy(cls[kInv] + kObjName, &names[kInv], 8), memcpy(cls[kMagic] + kObjName, &names[kMagic], 8);
    tp::testCls[0] = cls[0], tp::testCls[1] = cls[1];
    g_testMake = &TpMake, g_testImage = &TestImage, g_testVt = &TestVt, g_testComp = g_tComp, g_testCompSize = 0x100;
    g_testFreeBind = [](void*) { ++g_tpFreed; };
    g_slVt[0x100 / 8] = reinterpret_cast<void*>(&FakeSync);
    g_slVt[0x108 / 8] = reinterpret_cast<void*>(&FakeRebuilt);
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
    auto session = [&](int value, int page) {  // TabPageAhead 1 without its smaller parts, TabPageSlateAhead = value, the open menu on this page
        g = State{};
        tp::st = tp::St{}, ch::st = ch::St{}, pt::hs = pt::HintSt{}, pt::rs = pt::RowSt{}, ts::st = ts::St{};
        g.orig = &TestOrig;
        g.cls[kInv] = names[0], g.cls[kMagic] = names[1];
        tp::g_sites = TabPageSites{kTpKeys, &TpRemoveAt, &TpBind};
        tp::st.outer = Weak{outer, 0, 0}, tp::st.lp = Weak{lp, 0, 0};
        SetMenuPageAhead(0, 32, 0, 0, 0), SetMapPageAhead(0, 2, 0), SetMenuHintAhead(0), SetCharPageAhead(0);
        pt::g_parts.store(0);
        SetTabPageAhead(1);
        g_testWorld = world, g_testDepth = 0, g_testFade = 0, g_testGameUp = 1, g_testUe4ss = 0, g_testNamed = 1, g_testFreeze = 0, g_testNowUs = 5000;
        g_testPrebuildHeld = false, g_testSinceOpenUs = 400000, g_testBuildMs = 9, g_testAgeUs = 0;
        g_tImg = 1, g_tAppend = true, g_tStock = g_tMade = 0;
        g_tpRemoved = g_tpBound = g_tpFreed = 0, g_tpBothKinds = false, g_tpKeysClean = true, g_tpKind = 3, g_tpWeak[0] = 0x5000, g_tpNoKeys = false;
        ch::testShell = true, ch::testEpoch = 0, ch::testInput = 0, ch::testSlate = nullptr, ch::testIcons = 0;
        tp::testView = tp::View{}, tp::testSlot[0] = tp::testSlot[1] = nullptr, tp::testAddUs = 0, tp::testMs = 5;
        // the Slate code with its fakes, both sets empty
        sl::s = sl::St{};
        sl::s.vtSync = 0x100, sl::s.vtRebuilt = 0x108, sl::s.found = true, sl::s.myOff = static_cast<int>(offsetof(FakeW, pair));
        sl::testChildren = &SsChildren, sl::testDenied = &SlTestDenied, sl::testTake = &SlTestTake, sl::testRelease = &SlTestRelease;
        for (int i = 0; i < 8; ++i) g_slW[i] = FakeW{g_slVt, i, {}}, g_slW2[i] = FakeW{g_slVt, i, {}};
        g_slReleased = 0, g_slTraceN = 0, g_slStray = false, g_slPairCheck = false, sl::nRel = 0;
        for (int k = 0; k < sl::kSets; ++k) {
            const sl::Use u(k);
            sl::ResetHeld();
            sl::hp->c = sl::Cnt{};
        }
        sl::mode.store(0), sl::tabMode.store(value), ts::testMs = 4;
        TestComp(3, 60, 2);
        TpHeader(g_tpOwn, 5, 20);
        look(page, page);
        frame();
    };
    auto create = [&](int k) { return CreateHook(outer, cls[k], 0, g_testWorld, lp); };
    auto take = [&](void* w) { MenuPageAheadBeforeTake(w), MenuPageAheadAfterTake(w); };
    auto trace = [&]() { g_slTrace[g_slTraceN] = 0; return std::string_view(g_slTrace, static_cast<size_t>(g_slTraceN)); };
    const auto held = [] { return tp::st.sp.w.obj != nullptr; };
    const auto pairs = [&](std::initializer_list<int> ids, bool set) {
        for (int i : ids)
            if ((g_slW[i].pair[0] != 0) != set) return false;
        return true;
    };
    sl::Held& tab = sl::hs[sl::kSetTab];
    void* const page = g_fakeObj[kInv];

    // the plain case: a click on Inventory, the page in one frame, its Slate in the next, the change after it
    session(1, 0);
    look(0, 1);
    check(frame() > 0 && g_tMade == 1 && held() && ts::st.built == 0 && !tab.page, "the page is made first; no Slate in the frame of its make");
    check(frame() > 0 && ts::st.built == 1 && tab.page == page && tab.n == 2 && tab.r[0].w == &g_slW[1] && tab.r[1].w == &g_slW[5] && tab.nRec == 8 && g_slTraceN == 0 && held(),
          "the next frame's edge: two subtrees built ahead, reported as work, no call made (all held)");
    check(pairs({1, 3, 4, 5}, false) && sl::SetNow() == sl::kSetMap, "their widgets look as without Slate; the set in use is the map's again");
    check(frame() == 0 && ts::st.built == 1 && g_tMade == 1, "one build per waiting page");
    look(1, 1);
    check(create(kInv) == page && !held() && tab.armed && ts::st.given == 1 && g_tStock == 0 && g_slTraceN == 0, "the game asks for its page: ours, with its held calls waiting for the takes");
    g_slPairCheck = true;
    take(&g_slW[5]), take(&g_slW[1]);
    g_slPairCheck = false;
    check(trace() == "S5R5S3R3S4R4S1R1" && pairs({1, 3, 4, 5}, true), "at each subtree's take its held calls are made, in the game's order, every widget with its Slate from its own call on");
    take(page);
    check(tab.c.adopted == 2 && tab.c.notAdopted == 0 && !tab.page && !tab.armed && g_slReleased == 0 && sl::hs[0].c.adopted == 0, "the page's own take closes the set: both adopted, nothing given back, the map's count untouched");

    // a subtree the game does not take at the change: given back at the page's take, its calls never made
    session(1, 0), look(0, 1), frame(), frame(), look(1, 1);
    check(ts::st.built == 1 && create(kInv) == page, "built and handed out again");
    take(&g_slW[1]), take(page);
    check(trace() == "S3R3S4R4S1R1" && tab.c.notAdopted == 1 && g_slReleased == 1 && !tab.page, "a subtree not taken at the change is given back when the page's take returns");

    // a start script of this change wrote to a later subtree before its take: that one is given back there, the other is adopted
    session(1, 0), look(0, 1), frame(), frame(), look(1, 1);
    check(ts::st.built == 1 && tab.guard && create(kInv) == page && tab.armed, "built and handed out a third time, the set guarded");
    take(&g_slW[5]);
    g_tImg = 4;  // the fake image of every subtree from here on
    take(&g_slW[1]);
    check(trace() == "S5R5" && tab.c.adopted == 1 && tab.c.changed == 1 && g_slReleased == 1 && pairs({1, 3, 4}, true), "a subtree written to since its Slate was made: given back before its take, none of its held calls made by us");
    take(page);
    check(tab.c.notAdopted == 0 && g_slReleased == 1 && !tab.page, "it is not counted twice at the page's take");

    // the page is let go while it waits: its Slate is given back over the next frames, the root flag after it
    session(1, 0), look(0, 1), frame(), frame();
    check(ts::st.built == 1 && tab.page == page, "built a third time");
    look(0, 0);
    frame();
    check(!held() && tp::st.passed == 1 && !tab.page && sl::nRel == 2 && g_slTraceN == 0, "the change is taken back: the page is let go, its two subtrees queued, no call made");
    frame();
    check(sl::nRel == 0 && g_slReleased == 2 && tab.c.released == 2 && pairs({1, 3, 4, 5}, true), "they are given back at the next frame end");
    look(1, 1);
    check(create(kInv) == g_fakeStock && g_tStock == 1 && !tab.armed, "the game's own page then: nothing held for it");

    // a write to the waiting page after the build: not handed out, Slate given back
    session(1, 0), look(0, 1), frame(), frame();
    g_tImg = 9;
    look(1, 1);
    check(ts::st.built == 1 && create(kInv) == g_fakeStock && g_tStock == 1 && !held() && !tab.armed && !tab.page && sl::nRel == 2, "a page that changed after the build is not handed out; its Slate is queued to be given back");
    frame();
    check(sl::nRel == 0 && g_slReleased == 2, "and given back");

    // no room in the frame: asked again at the next edge
    session(1, 0), look(0, 1), frame();
    g_testNowUs = 9000;  // 9 ms of work + 1.25 x 5.5 > 14
    check(frame() == 0 && ts::st.built == 0 && ts::st.noRoom == 1 && held(), "9 ms of work in the frame: no build");
    frame();
    check(ts::st.noRoom == 1, "counted once per page");
    g_testNowUs = 5000;
    check(frame() > 0 && ts::st.built == 1 && ts::st.est[kInv] == 0.8 * ts::kStartMs[kInv] && ts::st.est[kMagic] == ts::kStartMs[kMagic], "room again: built; the next estimate follows the time it took");

    // each page has its own estimate: quick builds of the small one do not let the large one start where it has no room
    session(1, 0);
    ts::testMs = 2;
    look(0, 2), frame(), frame();
    check(ts::st.built == 1 && ts::st.est[kMagic] == 0.8 * ts::kStartMs[kMagic] && ts::st.est[kInv] == ts::kStartMs[kInv], "the Magic page's build moves its own estimate only");
    g_testNowUs = 13000, ts::testMs = 4;
    look(0, 0), frame(), look(0, 2), g_testNowUs = 5000, frame(), g_testNowUs = 9500, ts::st.est[kMagic] = 3, frame();
    check(ts::st.built == 2 && ts::st.worstFrame == 13.5 && ts::st.longFrames == 0, "9.5 ms and a small build fit; the frame's length is noted");

    // a start script of the change adds a widget (7) to a panel (4) of a part that is not taken yet: counted, both Slate keys stop, the part goes back
    session(1, 0), look(0, 1), frame(), frame(), look(1, 1);
    sl::testParent = [](void* w) -> void* { return static_cast<FakeW*>(w)->id == 7 ? &g_slW[4] : nullptr; };
    g_slAddIn = 5;
    check(ts::st.built == 1 && create(kInv) == page, "built for a script that adds a widget");
    take(&g_slW[5]);
    {
        const sl::Use u(sl::kSetTab);
        check(tab.c.earlyAdds == 1 && tab.c.partAdds == 0 && sl::s.stopped && sl::AddedSince(tab.r[0], &g_slW[7]) && !sl::AddedSince(tab.r[0], &g_slW[4]), "added to a part before its take: counted, stopped; its end script is not held back, the others' are");
    }
    g_tImg = 4;
    take(&g_slW[1]), take(page);
    check(trace() == "S5R5" && tab.c.changed == 1 && g_slReleased == 1 && !tab.page, "that part is given back, the game builds it");
    // the same into the excluded part (the game's own, no Slate ahead), and into a part whose calls were all made: nothing to count
    session(1, 0), look(0, 1), frame(), frame(), look(1, 1);
    sl::testParent = [](void* w) -> void* { return static_cast<FakeW*>(w)->id == 7 ? &g_slW[2] : nullptr; };
    create(kInv), take(&g_slW[5]);
    check(tab.c.earlyAdds == 0 && !sl::s.stopped, "added to a part without Slate ahead: not counted");
    sl::testParent = [](void* w) -> void* { return static_cast<FakeW*>(w)->id == 7 ? &g_slW[5] : nullptr; };
    g_slAddIn = 1;
    take(&g_slW[1]), take(page);
    check(tab.c.earlyAdds == 0 && tab.c.partAdds == 0 && tab.c.adopted == 2, "added to a part taken before: not counted");
    // within one part: to a panel whose turn has not come (counted), and to one around the script's own widget (the game has its Slate then too)
    session(1, 0), look(0, 1), frame(), frame(), look(1, 1);
    sl::testParent = [](void* w) -> void* { return static_cast<FakeW*>(w)->id == 7 ? &g_slW[4] : nullptr; };
    g_slAddIn = 3;
    create(kInv), take(&g_slW[1]), take(page);
    check(tab.c.partAdds == 1 && tab.c.earlyAdds == 0 && !sl::s.stopped, "added within the part before its panel's turn: counted");
    session(1, 0), look(0, 1), frame(), frame(), look(1, 1);
    sl::testParent = [](void* w) -> void* { return static_cast<FakeW*>(w)->id == 7 ? &g_slW[1] : nullptr; };
    create(kInv), take(&g_slW[1]), take(page);
    check(tab.c.partAdds == 0 && tab.c.earlyAdds == 0 && tab.c.adopted == 1, "added to the panel around the script's own widget: as in the game");
    g_slAddIn = -1, sl::testParent = nullptr;

    // the waiting page is found dead: its Slate goes back at once and its root flag comes off
    session(1, 0), look(0, 1), frame(), frame();
    g_testDead = page, g_testUnrooted = 0;
    check(ts::st.built == 1, "built for a page that dies");
    frame();  // with its edge: a frame end without one would make the next page at once
    check(!held() && !tab.page && sl::nRel == 0 && g_slReleased == 2 && g_testUnrooted == 1, "a dead waiting page: Slate given back in that frame, root flag off");
    g_testDead = nullptr;
    // it dies while its Slate is queued: the root flag comes off all the same
    session(1, 0), look(0, 1), frame(), frame(), look(0, 0), frame();
    g_testDead = page, g_testUnrooted = 0;
    check(sl::nRel == 2, "queued for a page that dies");
    frame();
    check(sl::nRel == 0 && g_testUnrooted == 1, "a queued page that died is not left rooted");
    g_testDead = nullptr;

    // a frame whose edge made something gives nothing back, for at most 10 frames
    session(1, 0), look(0, 1), frame(), frame(), look(0, 0), frame();
    sl::testEdgeUs = 5000;
    for (int i = 0; i < 10; ++i) frame();
    check(sl::nRel == 2 && g_slReleased == 0, "nothing is given back beside another make");
    frame();
    check(sl::nRel == 0 && g_slReleased == 2, "but not put off for ever");
    sl::testEdgeUs = 0;

    // the key switched off while a page with Slate waits: the page is let go (the game makes its own)
    session(1, 0), look(0, 1), frame(), frame();
    sl::tabMode.store(0);
    frame();
    check(ts::st.built == 1 && !held() && sl::nRel == 2 && strcmp(tp::st.lastWhy, "TabPageSlateAhead off") == 0, "switched off live: the waiting page with Slate is let go");
    frame();

    // value 0, UE4SS, a stopped Slate key: the page is made and handed out as before, without Slate
    session(0, 0), look(0, 1), frame(), frame(), look(1, 1);
    check(g_tMade == 1 && ts::st.built == 0 && !tab.page && create(kInv) == page && g_tStock == 0 && !tab.armed, "value 0: the page ahead as before, no Slate");
    session(1, 0);
    g_testUe4ss = 1;
    look(0, 1), frame(), frame(), look(1, 1);
    check(g_tMade == 1 && ts::st.built == 0 && create(kInv) == page && g_tStock == 0, "UE4SS loaded at TabPageAhead 1: no Slate ahead");
    session(1, 0);
    sl::s.stopped = true;
    look(0, 1), frame(), frame(), look(1, 1);
    check(ts::st.built == 0 && ts::st.refused == 0 && create(kInv) == page && g_tStock == 0, "the Slate code stopped for the session: no build, the page still ahead");

    // something the build does not know: everything given back, both Slate keys stop, the page is still handed out (without Slate)
    session(1, 0), look(0, 1), frame();
    g_slStray = true;
    check(frame() == 0 && ts::st.built == 0 && ts::st.refused == 1 && sl::s.stopped && !tab.page && g_slReleased == 1 && held() && pairs({1, 3, 4}, true),
          "a held call for a widget outside its subtree: given back at once, stopped for the session");
    g_slStray = false;
    frame();
    check(ts::st.refused == 1, "not tried again for this page");
    look(1, 1);
    check(create(kInv) == page && g_tStock == 0 && !tab.armed, "that page is handed out as one without Slate");

    // the Magic page too, and the map's own set stays as it was through all of it
    session(1, 0);
    {
        Spare a;
        a.w = Weak{&g_slW2[0], 0, 0}, a.image = 1, a.treeN = 7;
        sl::mode.store(1);
        check(!sl::Build(a, false) && sl::hs[0].n == 2, "the map's spare gets its Slate first");
    }
    look(0, 2), frame(), frame();
    check(g_tMade == 1 && ts::st.built == 1 && tab.page == g_fakeObj[kMagic] && sl::hs[0].page == &g_slW2[0] && sl::hs[0].nRec == 8, "the Magic page is built while the map's set is held");
    look(2, 2);
    check(create(kMagic) == g_fakeObj[kMagic] && tab.armed && !sl::hs[0].armed, "handed out: only its own set waits for takes");
    take(&g_slW[5]), take(&g_slW[1]), take(g_fakeObj[kMagic]);
    check(tab.c.adopted == 2 && !tab.page && sl::hs[0].page == &g_slW2[0] && sl::hs[0].n == 2 && sl::hs[0].c.adopted == 0 && g_slW2[1].pair[0] == 0, "taken: the map's set is still whole");
    sl::mode.store(0);

    // the setter: a lab key for now
    sl::tabMode.store(0);
    SetTabPageSlateAhead(1);
    check(ts::Value() == 0, "public build: the part stays off whatever the ini says");

    SetTabPageAhead(0);
    for (int k = 0; k < sl::kSets; ++k) {
        const sl::Use u(k);
        sl::ResetHeld();
        sl::hp->c = savedC[k];
    }
    sl::hs[sl::kSetTab].guard = savedGuard, sl::hs[sl::kSetTab].img = savedImg;
    sl::nRel = 0, sl::s = savedS, ts::st = savedTs, ts::testMs = -1, sl::tabMode.store(savedValue), sl::mode.store(savedMap);
    g_slAddIn = -1, g_testDead = nullptr, sl::testParent = nullptr, sl::testEdgeUs = 0;
    sl::testChildren = nullptr, sl::testDenied = nullptr, sl::testTake = nullptr, sl::testRelease = nullptr;
    g_slPairCheck = false, g_slStray = false;
    tp::testPrint = nullptr, tp::testCls[0] = tp::testCls[1] = nullptr, tp::testMs = -1, tp::testAddUs = 0, tp::testView = tp::View{}, tp::testSlot[0] = tp::testSlot[1] = nullptr;
    ch::testShell = false, ch::testEpoch = 0, ch::testInput = 0, ch::testSlate = nullptr, ch::testIcons = 0;
    g_testNamed = 0, g_testMenuPage = -1, g_testSinceOpenUs = 0, g_testBuildMs = -1, g_testUe4ss = -1, g_testGameUp = -1, g_testAgeUs = 0, g_testNowUs = -1, g_testPrebuildHeld = false;
    g_testFreeBind = nullptr, g_tAppend = false, g_tImg = 1, g_testVt = nullptr, g_testImage = nullptr, g_testComp = nullptr, g_testCompSize = 0;
    g_testWorld = nullptr, g_testFreeze = -2, g_testFade = 0, g_testMake = nullptr, g_testDepth = -1, g_testOn = false;
    g_mode.store(0), g_mapMode.store(0);
    g = saved;
    tp::st = savedSt, ch::st = savedCh, tp::g_sites = savedSites, pt::hs = savedHints, pt::rs = savedRows, pt::g_parts.store(savedParts);
    return fails;
}
