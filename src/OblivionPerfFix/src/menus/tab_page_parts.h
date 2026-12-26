// TabPageAhead's smaller parts (S-051, worker invsteps 2026-12-24; public tree, part of TabPageAhead 1, default 0). Part of menu_pageahead.cpp
// (included there once, inside namespace opf, after tab_page_ahead.h). Not a header for others.
//
// 1. Key hints. At a page change the footer's action bar makes its hint objects anew (CreateInstanceInternal, class
//    WBP_Modern_Menu_Player_BoundAction_C, owner = the footer's widget tree). As many as one change really asked for (at most 12) are made ahead by
//    the same call, one per quiet frame of the open menu. MenuHintAhead's rules (menu_pageahead.cpp, namespace hn) with one other use: that key serves
//    the menu's opening, this store the page changes after it. Let go: settings opened or one changed, keyboard / pad changed, the menu closed, another
//    world or footer. The System page itself counts as a settings visit: its second visit in one menu raises no count (as MapPageAhead's rule). Nothing is made on it.
// 2. The figure's refresh one frame later: menu_figure.cpp (one owner of that call); TabPageFigureMayWait below says when a page change allows it.
// 3. Item rows. The list of the Inventory page makes its row objects while the page is drawn for the first time (list generator exe+0x2B70590 >
//    exe+0x2BE3430 > CreateInstanceInternal; owner = the widget tree of the page part around the list, WBP_OriginalMenu_InventoryListView_C). While a page
//    made ahead waits, the rows are made in its tree, at most five per frame, as many as the last new page asked for (at most 10). They go
//    with their page: let go with it, or handed over with it; what the list does not ask for in its first frames is let go.
//    What a row does when it is made (READ: native parent NavigationListviewEntry, its Initialize = the engine's exe+0x2BE7AC0, NativeOnInitialized not
//    replaced, no OnInitialized script, no input events in it or in its parts): nothing but its own parts. The item, texts and marks
//    are written when the game puts the item into the row, after it got it. The first row of a session is still compared: input events or a write to the page =
//    no rows for the session.
// Every object is made with the arguments the game used, and handed out only when all of them are equal; a class that is not on the list = the game's way.
// With UE4SS loaded neither hints nor rows are made: a Lua mod that listens for new objects sees them when the game makes them (lab values 2 and 3
// still do, the test rig itself needs UE4SS).
// The container's menu has stores of its own (ContainerSlateAhead, container_ahead.h) and uses the functions below that take a store: making,
// checking, handing out and letting go are the same; when to make, and when an opening counts, is each file's own.
namespace {
namespace pt {
constexpr int kHints = 1, kFigure = 2, kRows = 4, kAllParts = 7;
constexpr int kMaxHints = 12, kMaxRows = 10, kRowsPerFrame = 5;
constexpr int kRowRoom = 16;                        // a store's room for rows (the container's most)
constexpr double kQuietMs = 14;                     // work of the frame so far + what comes stays under this
constexpr double kHintStart = 0.5, kRowStart = 0.8, kEstMax = 3;  // ms expected before the first was timed; one slow one must not stop the rest
constexpr int kRowGoneFrames = 4;                   // rows the list did not ask for this long after the hand-over
constexpr uint64_t kRowPrints[] = {0xBF07BD1F50177BCDull};  // WBP_OriginalMenu_InventoryEntry_C, build 19115871 (runs inv and inv2, 2026-12-25)

struct HintSt {
    const char* tag = "[tabpage]";  // whose lines in the log
    Args args;
    uint64_t print = 0;
    hn::HSpare sp[kMaxHints];
    int n = 0, asked = 0, menuMost = 0, want = 0;
    uint32_t setEpoch = 0;
    bool setSeen = false, stopped = false, printLogged = false;
    double est = kHintStart, lastMs = 0;
    uint64_t made = 0, used = 0, stock = 0, refused = 0, let = 0;
    const char* lastLet = "";
    const char* lastNo = "";
};
struct RowSt {
    const char* tag = "[tabpage]";
    NameId nRow, nPart;
    Weak cls;
    uint64_t print = 0;
    Weak outer;               // the part's widget tree in the waiting (or just given) page
    bool given = false, off = false, checked = false, printLogged = false;
    int parts = -1, partLogs = 0;  // list parts found in the last page made ahead (exactly one is needed)
    uint64_t givenFrame = 0;
    Weak row[kRowRoom];
    uint64_t sig[kRowRoom] = {};
    int n = 0, want = 0;
    void *world = nullptr, *lp = nullptr;
    uint32_t epoch = 0;
    int input = -1;
    Weak askOuter;            // the list whose rows are counted
    int asked = 0;
    uint64_t askFrame = 0;
    double est = kRowStart, lastMs = 0;
    uint64_t made = 0, used = 0, stock = 0, refused = 0, let = 0;
    const char* lastNo = "";
};
HintSt hs;
RowSt rs;
std::atomic<int> g_parts{kAllParts};
uint64_t g_nameFrame = 0, g_logged = 0;
// self-test seams
uint32_t testSet = 0;                       // the settings page's opening count
void* (*testMake)(void* cls) = nullptr;
uint64_t testRowPrint = 0, testHintPrint = 0;
double testPartMs = -1;

bool PartOn(int part)
{
    if (!tp::Making() || !(g_parts.load(std::memory_order_relaxed) & part)) return false;
    return part == kFigure || tp::Mode() >= 2 || !Ue4ssLoaded();
}
bool Holds() { return hs.n || rs.n; }
int HintsHeld() { return hs.n; }
uint32_t SetEpoch() { return g_testOn ? testSet : MenuPrebuildSettingsEpoch(); }
bool HintListed(uint64_t p, bool any)  // any (lab values): every class is taken
{
    if (any) return true;
    if (g_testOn) return p && p == testHintPrint;
    for (const uint64_t x : hn::kHintPrints)
        if (x && x == p) return true;
    return false;
}
bool RowListed(uint64_t p, bool any)
{
    if (any) return true;
    if (g_testOn) return p && p == testRowPrint;
    for (const uint64_t x : kRowPrints)
        if (x && x == p) return true;
    return false;
}
bool Any() { return tp::Mode() >= 2; }
double FrameMs()  // this frame's work so far, at its edge; < 0 = not known
{
    const int64_t since = g_testOn ? g_testNowUs : NpcPacingSinceCapEndUs();
    return since >= 0 ? static_cast<double>(since) / 1000.0 : -1;
}
void* Make(void* outer, void* cls, void* world, void* lp)
{
    g.building = true;
    void* const r = g_testOn && testMake ? testMake(cls) : g.orig(outer, cls, 0, world, lp);
    g.building = false;
    return r;
}
double Took(uint64_t t0) { return g_testOn && testPartMs >= 0 ? testPartMs : static_cast<double>(NowUs() - t0) / 1000.0; }
double NextEst(double ms, double est) { return std::max(std::min(ms, kEstMax), 0.8 * est); }

// ---- lab: what was made in a frame of a page change

// ---- letting go: the root flag only
void DropHints(HintSt& h, const char* why, bool tell)
{
    if (!h.n) return;
    if (tell) Log("%s %d key hints let go (%s)", h.tag, h.n, why);
    h.let += static_cast<uint64_t>(h.n), h.lastLet = why;
    while (h.n) SetRoot(h.sp[--h.n].w, false), h.sp[h.n] = hn::HSpare{};
}
void DropHints(const char* why) { DropHints(hs, why, Any()); }
void DropRows(RowSt& r)
{
    r.let += static_cast<uint64_t>(r.n);
    while (r.n) SetRoot(r.row[--r.n], false), r.row[r.n] = Weak{};
    r.outer = Weak{}, r.given = false, r.world = r.lp = nullptr;
}
void DropRows() { DropRows(rs); }

// ---- key hints
const char* HintWhy(const HintSt& h, const hn::HSpare& s, void* outer, void* cls, void* world, void* lp, bool any)  // nullptr = hand out
{
    if (cls != s.cls.obj || outer != s.outer.obj || world != s.world.obj || lp != s.lp.obj) return "other arguments";
    if (!Live(s.w)) return "gone";
    if (ch::Slate(s.w.obj)) return "it has Slate";
    if (s.epoch != ch::Epoch() || SetEpoch() != h.setEpoch) return "a setting was changed or the settings were opened";
    if (ch::Input(s.w.obj) != s.input) return "keyboard / pad changed";
    if (!HintListed(h.print, any)) return "its class is not on the list";
    return nullptr;
}
// The game asks for a hint: the first that waits in h (on: may be handed out), or nullptr = it makes its own. The arguments are kept for the next ones
void* HintFor(HintSt& h, bool on, bool any, void* outer, void* cls, void* world, void* lp)
{
    ++h.asked;
    void* r = nullptr;
    if (h.n && on) {
        if (const char* const why = HintWhy(h, h.sp[0], outer, cls, world, lp, any)) {
            ++h.refused, h.lastNo = why;
            DropHints(h, why, any);
        } else {
            r = h.sp[0].w.obj;
            SetRoot(h.sp[0].w, false);  // from here the bar's pool holds it, as its own new entry
            for (int i = 0; i + 1 < h.n; ++i) h.sp[i] = h.sp[i + 1];
            h.sp[--h.n] = hn::HSpare{};
            ++h.used;
        }
    }
    if (!r) ++h.stock;
    if (h.args.known && h.args.outer.obj == outer && h.args.cls.obj == cls && h.args.lp.obj == lp) return r;
    DropHints(h, "another footer", any);
    if (!g_testOn && (!g.nPc.valid() || !g.nWorld.valid())) MakeNames();  // WorldNow's
    Args a;
    a.outer = RefOrTest(outer), a.cls = RefOrTest(cls), a.world = RefOrTest(world), a.lp = RefOrTest(lp);
    a.known = a.outer.obj && a.cls.obj && a.world.obj && a.lp.obj && WorldNow(lp) == world;
    if (a.known && (cls != h.args.cls.obj || !h.args.known)) {  // also when the last hint came before all was known: its class was not read
        h.print = g_testOn ? testHintPrint : ClassPrint(static_cast<const uint8_t*>(cls));
        if (!HintListed(h.print, any) && !h.printLogged)
            h.printLogged = true, Log("%s the key hints' class %016llX is not on the list (a UI mod?): made the game's way", h.tag, static_cast<unsigned long long>(h.print));
    }
    h.args = a;
    return r;
}
void* Hint(void* outer, void* cls, void* world, void* lp)
{
    const tp::View v = tp::Look();
    if (!v.ok || v.cur < 0 || v.closing) return nullptr;  // the closing menu's own hints: the game's
    void* const r = HintFor(hs, PartOn(kHints), Any(), outer, cls, world, lp);
    return r;
}
// one more hint for h, with the arguments the game used last; false = not possible now
bool MakeHint(HintSt& h, bool any)
{
    Args& a = h.args;
    if (!LiveArg(a.outer) || !LiveArg(a.cls) || !LiveArg(a.lp)) return h.args.known = false;
    const Weak w = RefOrTest(WorldNow(a.lp.obj));
    if (!w.obj || !ch::Room(ch::kHintMb)) return false;
    const uint64_t t0 = NowUs();
    void* const o = Make(a.outer.obj, a.cls.obj, w.obj, a.lp.obj);
    h.lastMs = Took(t0), h.est = NextEst(h.lastMs, h.est);
    hn::HSpare s;
    s.w = RefOrTest(o);
    if (!s.w.obj || !SetRoot(s.w, true)) return h.stopped = true, Log("%s a key hint could not be made ahead: none in this session", h.tag), true;
    s.outer = a.outer, s.cls = a.cls, s.world = w, s.lp = a.lp, s.epoch = ch::Epoch(), s.input = ch::Input(o);
    h.sp[h.n++] = s;
    ++h.made;
    if (any && h.n == h.want) Log("%s %d key hints ready (last %.2f ms)", h.tag, h.n, h.lastMs);
    return true;
}
// may the waiting hints of h stay? nullptr = yes
const char* HintsStale(HintSt& h)
{
    if (!h.n) return nullptr;
    const hn::HSpare& s = h.sp[0];  // all were made with the same arguments, but not in the same world or with the same device
    if (WorldNow(s.lp.obj) != s.world.obj) return "another world";
    for (int i = 0; i < h.n; ++i) {
        if (!Live(h.sp[i].w)) return "gone";
        if (h.sp[i].epoch != ch::Epoch()) return "a setting was changed";
        if (ch::Input(h.sp[i].w.obj) != h.sp[i].input) return "keyboard / pad changed";
        if (!ch::Slate(h.sp[i].w.obj)) continue;
        h.stopped = true;
        Log("%s a waiting key hint got Slate outside the hand-out: none in this session any more", h.tag);
        return "it got Slate";
    }
    return nullptr;
}
bool HintStep()  // at a frame's edge with no page on its way; true = one was made (or tried)
{
    if (hs.n >= hs.want || hs.stopped || hs.setSeen || !hs.args.known || !PartOn(kHints) || !HintListed(hs.print, Any()) || ch::Depth() > 0 || !ch::ShellUp()) return false;
    const tp::View& v = tp::st.v;
    if (!v.ok || v.cur < 0 || v.closing || v.closeAsked || v.next != v.cur) return false;
    const double frame = FrameMs();
    if (frame < 0 || frame + kIdleMargin * hs.est > kQuietMs) return false;
    return MakeHint(hs, Any());
}
void HintFrame()
{
    const tp::View& v = tp::st.v;
    if (hs.asked) {
        hs.menuMost = std::max(hs.menuMost, std::min(hs.asked, kMaxHints));
        hs.want = std::max(hs.want, hs.menuMost);
        hs.asked = 0;
    }
    if (SetEpoch() != hs.setEpoch) hs.setEpoch = SetEpoch(), hs.setSeen = true, DropHints("the settings were opened");
    if (v.ok && v.cur == kPageSystem) hs.setSeen = true, DropHints("the System page is shown");  // shown again in the same menu: the count stays
    else if (v.ok) hs.setSeen = false;
    if (!v.ok || v.cur < 0 || v.closing) {  // closed: the next opening wants what this one asked for at most
        if (hs.menuMost) hs.want = hs.menuMost, hs.menuMost = 0;
        DropHints("the menu closed");
    }
    if (!hs.n) return;
    if (!PartOn(kHints)) return DropHints("off");
    if (const char* const why = HintsStale(hs)) DropHints(why);
}

// ---- item rows
const char* RowsOff(RowSt& r, const char* why)
{
    r.off = true, r.lastNo = why;
    Log("%s no item rows are made ahead any more in this session: %s", r.tag, why);
    return why;
}
void PageMade(int k, int n)  // tp::Build kept a page; its objects are the n in g_tree
{
    DropRows();
    if (k != kInv || rs.off || !rs.want || !PartOn(kRows)) return;
    void* tree = nullptr;
    int found = 0;
    for (int i = 0; i < n && rs.nPart.valid(); ++i) {
        if (!g_tree[i] || !(NameOf(Ptr(g_tree[i], kObjClass)) == rs.nPart)) continue;
        const int off = PropOffset(Ptr(g_tree[i], kObjClass), g.nTree);
        tree = off > 0 ? const_cast<uint8_t*>(Ptr(g_tree[i], static_cast<size_t>(off))) : nullptr;
        ++found;
    }
    const bool fits = tree && found == 1;
    if (found != rs.parts && rs.partLogs < 4) {  // once per session; again only when the number changes
        rs.parts = found, ++rs.partLogs;
        Log("[tabpage] item rows: %d list part%s found in the waiting page%s", found, found == 1 ? "" : "s", fits ? "" : found == 1 ? ", without a widget tree: no rows are made ahead" : ", one is needed: no rows are made ahead (a UI mod or another game version?)");
    }
    if (!fits) return;  // the page has another shape: no rows
    rs.outer = RefOrTest(tree), rs.world = tp::st.sp.world.obj, rs.lp = tp::st.sp.lp.obj;
}
void PageGone() { DropRows(); }
void PageGiven() { rs.given = rs.outer.obj != nullptr, rs.givenFrame = tp::st.frame; }
// one more row for st, below st.outer; page: the page its list is in, as its image was taken (only asked for the session's first row). nullptr = made
const char* MakeRow(RowSt& st, void* page, uint64_t image, int treeN, const ImgRec& img)
{
    const bool first = !st.checked;
    int size = 0;
    uint8_t* const comp = first ? MapComp(st.lp, &size) : nullptr;
    void* r = nullptr;
    if (first) {  // a row that takes keys or writes to its page is not what was read: none in this session
        if (tp::g_sites.keys + 16 > size) return "the input component is smaller than expected";
        tp::KeyGuard keys(comp);
        if (!SnapComp(comp, size, g_snap)) return "the input component cannot be compared";
        r = Make(st.outer.obj, st.cls.obj, st.world, st.lp);
        Weak objs[tp::kMaxKeyObjs];
        int nObj = 0, nKeys = 0;
        const char* why = keys.Take(objs, &nObj, &nKeys);
        BindStash b;
        const char* const other = HoldBinds(g_snap, &b);
        const bool binds = b.n > 0 || nKeys > 0;
        FreeBinds(b);
        if (!why) why = other;
        if (!why && binds) why = "a row binds key events";
        if (!why && r && !ImageSame(page, image, treeN, img)) why = "making a row changes the waiting page";
        if (why) return RowsOff(st, why);
    } else {
        r = Make(st.outer.obj, st.cls.obj, st.world, st.lp);
    }
    const Weak w = RefOrTest(r);
    const uint64_t sig = r ? ch::RowSig(r) : 0;
    if (!w.obj || !sig || !SetRoot(w, true)) return RowsOff(st, "a row could not be made");
    st.checked = true;
    if (!st.n) st.epoch = ch::Epoch(), st.input = ch::Input(r);
    st.row[st.n] = w, st.sig[st.n] = sig, ++st.n;
    ++st.made;
    return nullptr;
}
// may the first waiting row of st go to the game for this call (its list is st.outer)? nullptr = yes
const char* RowWhy(const RowSt& st, const void* cls, const void* world, const void* lp, bool listed)
{
    const Weak& w = st.row[0];
    return world != st.world || lp != st.lp ? "other arguments"
           : !listed                        ? "its class is not on the list"
           : !Live(w)                       ? "gone"
           : Ptr(w.obj, kObjClass) != cls   ? "another class"
           : ch::Slate(w.obj)               ? "it has Slate"
           : st.epoch != ch::Epoch()        ? "a setting was changed"
           : ch::Input(w.obj) != st.input   ? "keyboard / pad changed"
           : ch::RowSig(w.obj) != st.sig[0] ? "it was written to"
                                            : nullptr;
}
void* TakeRow(RowSt& st)  // the first waiting row goes to the game
{
    const Weak w = st.row[0];
    SetRoot(w, false);  // from here the list holds it, as its own new row
    for (int i = 0; i + 1 < st.n; ++i) st.row[i] = st.row[i + 1], st.sig[i] = st.sig[i + 1];
    st.row[--st.n] = Weak{};
    ++st.used;
    return w.obj;
}
bool RowsStep()  // at a frame's edge while a page waits; true = rows were made
{
    if (!tp::st.sp.w.obj || tp::st.kind != kInv || tp::st.madeNow || rs.given || !rs.outer.obj || rs.off || rs.n >= rs.want || !PartOn(kRows) || !RowListed(rs.print, Any())) return false;
    if (tp::st.v.closing || tp::st.v.closeAsked || !LiveArg(rs.cls) || !Live(tp::st.sp.w) || (rs.n && rs.epoch != ch::Epoch())) return false;
    double frame = FrameMs();
    int made = 0;
    for (; frame >= 0 && made < kRowsPerFrame && rs.n < rs.want && frame + kIdleMargin * rs.est <= kQuietMs; ++made) {
        const uint64_t t0 = NowUs();
        const char* const why = MakeRow(rs, tp::st.sp.w.obj, tp::st.sp.image, tp::st.sp.treeN, tp::g_img);
        rs.lastMs = Took(t0), rs.est = NextEst(rs.lastMs, rs.est), frame += rs.lastMs;
        if (!why) continue;
        rs.lastNo = why;
        DropRows();
        return true;
    }
    if (made && tp::Mode() >= 2) Log("[tabpage] %d item rows made ahead, %d of %d (last %.2f ms)", made, rs.n, rs.want, rs.lastMs);
    return made > 0;
}
void* Row(void* outer, void* cls, void* world, void* lp)
{
    if (!ch::ShellUp() || MenuPageNow() != 1) return nullptr;
    if (!(NameOf(Ptr(outer, kObjClass)) == g.nTree) || !(NameOf(Ptr(Ptr(outer, kObjOuter), kObjClass)) == rs.nPart)) return nullptr;
    if (cls != rs.cls.obj || !LiveArg(rs.cls)) {
        rs.cls = RefOrTest(cls);
        rs.print = g_testOn ? testRowPrint : ClassPrint(static_cast<const uint8_t*>(cls));
        if (!rs.printLogged) Log("[tabpage] fingerprint: item row %016llX (%s)", static_cast<unsigned long long>(rs.print), Any() ? "lab: any is taken" : RowListed(rs.print, false) ? "on the list" : "NOT on the list: the game makes its rows itself");
        rs.printLogged = true;
    }
    if (outer != rs.askOuter.obj || !LiveArg(rs.askOuter)) rs.askOuter = RefOrTest(outer), rs.asked = 0, rs.askFrame = tp::st.frame;  // a new page: its first frame says how many rows it shows
    if (rs.askFrame == tp::st.frame) rs.want = std::min(++rs.asked, kMaxRows);
    if (rs.n && rs.given && outer == rs.outer.obj && PartOn(kRows)) {
        if (const char* const why = RowWhy(rs, cls, world, lp, RowListed(rs.print, Any()))) {
            ++rs.refused, rs.lastNo = why;
            DropRows();
        } else {
            void* const r = TakeRow(rs);
            return r;
        }
    }
    ++rs.stock;
    return nullptr;
}
void RowFrame()
{
    if (!rs.n) return;
    if (!PartOn(kRows)) return DropRows();
    if (rs.given && tp::st.frame - rs.givenFrame > static_cast<uint64_t>(kRowGoneFrames)) DropRows();  // more than the list asked for
    else if (rs.given && !ch::ShellUp()) DropRows();
}

// ---- the hook's part (before the other keys'); nullptr = the call goes on as it was
void* Create(void* outer, void* cls, uint64_t name, void* world, void* lp)
{
    if (name != 0 || !outer || ch::Depth() > 0 || !tp::Making()) return nullptr;
    if (!g_testOn && (!rs.nRow.valid() || !rs.nPart.valid() || !g.nTree.valid()) && g_nameFrame != tp::st.frame && g.fname) {
        g_nameFrame = tp::st.frame;
        g.fname(&rs.nRow, L"WBP_OriginalMenu_InventoryEntry_C", 0);  // none until the class is loaded: asked again in another frame
        g.fname(&rs.nPart, L"WBP_OriginalMenu_InventoryListView_C", 0);
        if (!g.nTree.valid()) g.fname(&g.nTree, L"WidgetTree", 0);
    }
    if (hn::IsHint(cls)) return Hint(outer, cls, world, lp);
    if (rs.nRow.valid() && rs.nPart.valid() && NameOf(cls) == rs.nRow) return Row(outer, cls, world, lp);
    return nullptr;
}
bool Edge(bool pageOnItsWay) { return pageOnItsWay ? RowsStep() : HintStep(); }
void Loading() { DropHints("a loading screen"), DropRows(), rs.askOuter = Weak{}; }
void FrameEnd()  // after tp::FrameEnd
{
    HintFrame(), RowFrame();
    if (tp::st.v.cur < 0) MenuFigurePageForget(), rs.askOuter = Weak{};  // a page lives until its menu closes: the next list may get the same address
}
void Stats()
{
    const uint64_t sum = hs.made + hs.used + hs.let + hs.refused + rs.made + rs.used + rs.let + rs.refused;
    if (!tp::On() || sum == g_logged) return;
    g_logged = sum;
    const auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    Log("[tabpage] key hints made ahead %llu, handed out %llu, made by the game %llu, refused %llu, let go %llu (last: %s), kept ready %d; item rows made ahead %llu, handed out %llu, made by the game %llu, refused %llu, "
        "let go %llu, wanted %d; last refusal: hint %s, row %s; last make: hint %.2f ms, row %.2f ms%s%s", u(hs.made), u(hs.used), u(hs.stock), u(hs.refused), u(hs.let), *hs.lastLet ? hs.lastLet : "none", hs.want,
        u(rs.made), u(rs.used), u(rs.stock), u(rs.refused), u(rs.let), rs.want, *hs.lastNo ? hs.lastNo : "none", *rs.lastNo ? rs.lastNo : "none", hs.lastMs, rs.lastMs, hs.stopped ? "; hints off for this session" : "",
        rs.off ? "; rows off for this session" : "");
}
}  // namespace pt
}  // namespace

// menu_figure.cpp, game thread, inside a refresh of the menu's figure: is this the frame in which the open menu goes from Character to Inventory or back?
// The menu shows the new page already (CurrentPage is set first), st.v is still what the last frame left. The frame's edge must be coming: the refresh runs there.
bool TabPageFigureMayWait()
{
    if (!pt::PartOn(pt::kFigure) || !g.edgeDue || ch::Depth() > 0 || !ch::ShellUp()) return false;
    const tp::View now = tp::Look(), &was = tp::st.v;
    const auto figure = [](int page) { return page == ch::kPageCharacter || page == 1; };
    return now.ok && was.ok && !now.closing && !now.closeAsked && !was.closing && figure(now.cur) && figure(was.cur) && now.cur != was.cur;
}
