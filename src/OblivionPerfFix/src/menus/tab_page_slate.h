// TabPageSlateAhead (S-051, worker invslate 2026-12-25; lab key, default 0; meant to become a part of TabPageAhead 1): the drawing objects
// (Slate) of the Inventory or Magic page that waits for its page change, made in a quiet frame of that wait. Part of menu_pageahead.cpp (included
// there once, inside namespace opf, after tab_page_parts.h). Not a header for others.
//
// It is MapPageSlateAhead's method (namespace sl, menu_pageahead.cpp) with a second set of held calls: in the frame of the change the game takes the
// page (UWidget::TakeWidget_Private): per widget RebuildWidget (the Slate objects), then SynchronizeProperties (copied properties) and
// OnWidgetRebuilt (start scripts: PreConstruct / Construct). Ahead runs only RebuildWidget, for the largest subtrees of the waiting page that hold no
// class of sl::kDeny and only classes whose RebuildWidget is on the audited list (sl::kAllowBuild; value 2, lab: the deny list alone, classes
// logged). The two other calls are held and made at the change, at each subtree's take, in the order the game makes them. So in the frame of the
// change stay: every start script in the game's order, every copied property, and everything that reads content (the game fills the page after it
// took it). The page itself gets no Slate ahead, so the game takes it as always.
//
// When: at a frame's edge while the page waits, after its item rows, if the frame's work so far plus 1.25 x the last build stays under 14 ms
// (pt::kQuietMs). One try per waiting page. Not in the frame the page was made in.
// Fallback = the game's way, in every case below the page's own rules stay as they are (tab_page_ahead.h):
//   - the page is let go for any reason (menu closed, another page, world, loading screen, setting, keyboard / pad, any write to it, two seconds):
//     its Slate is given back over the next frame ends (sl::OnDrop; 2 ms a frame, not beside another page's make), the page stays rooted until then;
//   - a subtree the game does not take at the change: given back when the page's own take returns, its calls never made;
//   - a subtree one of whose objects was written to since its Slate was made (a start script of this change that ran before it; sl::NoteRoot):
//     given back right before its take, the game builds it;
//   - anything the build does not know (a held call outside its subtree, a widget that already had Slate, a nested take before its root, more calls
//     than room): given back, and both Slate keys stop for the session with a log line;
//   - a UI mod's page is not made ahead at all (the page's fingerprints), and a class with another RebuildWidget is left to the change;
//   - a start script of this change added a widget to a part not taken yet (sl::NoteAdded; the part had Slate too early): both Slate keys stop for
//     the session, that part is given back and the added widget's end script runs;
//   - UE4SS loaded: not at value 1 of TabPageAhead (as hints and rows; lab values 3 and 4 do, the test rig needs UE4SS); never at value 2 of
//     TabPageAhead, whose comparison with a page made at that moment would see the Slate pointers.
// Lab counters (one line per change, both arms): the page's own take in ms, split into copied properties, start scripts and the rest (drawing
// objects), and what was adopted. See LabTook.
namespace {
namespace ts {
// inventory, magic, before the first build of that page was timed: the map page's 1710 widgets took 3.7 to 5.4 ms (measured, run inv) and the inventory has about as
// many; the magic page has 1611 objects against 4289, so about 2 ms, taken with room to spare (estimated). One slow build must not stop the rest
constexpr double kStartMs[2] = {5.5, 3.5}, kEstMax = 9;
constexpr double kLongMs = 16;  // a quiet frame's length with frame generation: a build must not make its frame longer
struct St {
    double est[2] = {kStartMs[0], kStartMs[1]}, lastMs = 0;  // per page kind: one is far larger than the other
    double worstFrame = 0;   // the longest frame (its work) with a build
    uint64_t longFrames = 0;  // of kLongMs or more
    const void* tried = nullptr;  // the waiting page a build was tried for
    uint64_t triedMade = 0;       // and its make (the same address may come again)
    bool roomNoted = false;
    uint64_t built = 0, given = 0, noRoom = 0, refused = 0, logged = 0, lastFrame = 0;
    double lastBefore = 0;
    const char* lastWhy = "";
};
St st;
double testMs = -1;  // self-test: what a build took

int Value() { return sl::tabMode.load(std::memory_order_relaxed); }
bool On()
{
    const int m = tp::Mode();
    if (!Value() || !tp::Making() || m == 2) return false;
    return m >= 3 || !Ue4ssLoaded();
}
bool Wanted()
{
    const sl::Use u(sl::kSetTab);
    return On() && sl::Wanted();
}
bool Built(const void* page)
{
    const sl::Use u(sl::kSetTab);
    return sl::BuiltFor(page);
}
// at a frame's edge while a page waits (after its rows); true = built now
bool Step()
{
    Spare& sp = tp::st.sp;
    if (!sp.w.obj || tp::st.madeNow || !Wanted()) return false;
    if (st.tried == sp.w.obj && st.triedMade == tp::st.madeUs) return false;  // built, or refused: once per waiting page
    if (tp::st.v.closing || tp::st.v.closeAsked) return false;
    const int kind = tp::st.kind == kMagic ? 1 : 0;
    const double frame = pt::FrameMs();
    if (frame < 0 || frame + kIdleMargin * st.est[kind] > pt::kQuietMs) {
        if (!st.roomNoted) ++st.noRoom;
        st.roomNoted = true;
        st.lastWhy = "no room in the frame";
        return false;  // asked again at the next edge
    }
    st.tried = sp.w.obj, st.triedMade = tp::st.madeUs, st.roomNoted = false;
    const sl::Use u(sl::kSetTab);
    sl::hp->img = &tp::g_img, sl::hp->guard = true;
    const uint64_t t0 = NowUs();
    const char* const why = sl::Build(sp, false);
    const double ms = g_testOn && testMs >= 0 ? testMs : static_cast<double>(NowUs() - t0) / 1000.0;
    if (why) {
        ++st.refused, st.lastWhy = why;
        if (Value() >= 2 || tp::Mode() >= 2 || st.refused <= 3) Log("[tabpage] %s page's Slate not built ahead: %s", tp::kName[tp::st.kind], why);
        return false;
    }
    ++st.built, st.lastMs = ms, st.lastFrame = tp::st.frame, st.lastBefore = frame, st.lastWhy = "";
    st.est[kind] = std::max(std::min(ms, kEstMax), 0.8 * st.est[kind]);
    st.worstFrame = std::max(st.worstFrame, frame + ms), st.longFrames += frame + ms >= kLongMs;
    if (frame + ms >= kIdleRedMs) Log("[tabpage] a frame in which a page's Slate was built ahead has %.1f ms of work", frame + ms);
    return true;
}
// the hand-out: the held calls are made at each subtree's take of this change
void Given(void* page)
{
    const sl::Use u(sl::kSetTab);
    if (!sl::BuiltFor(page)) return;
    sl::Arm(page);
    ++st.given;
}
// the waiting page is let go: true = its Slate is given back over the next frame ends and the root flag is cleared after the last one
bool Drop(const Weak& page)
{
    const sl::Use u(sl::kSetTab);
    return sl::OnDrop(page);
}
// the waiting page was found dead: its Slate is given back at once (the objects are still there: the page is rooted)
void Gone(const void* page)
{
    const sl::Use u(sl::kSetTab);
    sl::ReleaseNow(page);
}
void FrameEnd()  // after tp::FrameEnd: the key switched off while a page with Slate waits
{
    if (tp::st.sp.w.obj && Built(tp::st.sp.w.obj) && !Wanted()) tp::Drop(&tp::st.dropsOther, "TabPageSlateAhead off");
}
void Stats()  // also with the key at 0: what was built before it was switched off is told, not kept until it is on again
{
    const sl::Cnt& c = sl::hs[sl::kSetTab].c;
    const uint64_t sum = st.built + st.given + st.noRoom + st.refused + c.adopted + c.changed + c.notAdopted + c.released + c.armedLost + c.earlyAdds + c.partAdds;
    if (sum == st.logged) return;
    st.logged = sum;
    const auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    Log("[tabpage] page Slate ahead (TabPageSlateAhead %d): built %llu (last %d subtrees, %d widgets, %d held calls, %.2f ms), pages handed out with it %llu, subtrees adopted %llu (last change's held calls %.2f ms), "
        "written to since the build and left to the game %llu, not adopted %llu, given back %llu, no room in a frame at %llu pages, not built %llu (last: %s), page take missed %llu, expected inventory %.1f, magic %.1f ms; longest frame with a build %.1f ms, %.0f ms or more %llu; "
        "longest give-back in a frame %.2f ms; widgets added to a part before its take %llu, within a part before their panel's turn %llu%s",
        Value(), u(st.built), c.lastRoots, c.lastWidgets, c.lastRecs, st.lastMs, u(st.given), u(c.adopted), c.lastReplayMs, u(c.changed), u(c.notAdopted), u(c.released), u(st.noRoom), u(st.refused), *st.lastWhy ? st.lastWhy : "none",
        u(c.armedLost), st.est[0], st.est[1], st.worstFrame, kLongMs, u(st.longFrames), c.relWorstMs, u(c.earlyAdds), u(c.partAdds), sl::s.stopped ? "; off for this session" : "");
}
}  // namespace ts
}  // namespace
