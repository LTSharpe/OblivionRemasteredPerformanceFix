// ContainerSlateAhead (S-051, worker contahead 2026-12-25; lab key, default 0, live): parts of the container's menu (chest, corpse, shop) made in the
// first quiet frames after it was closed, for its next opening. Part of menu_pageahead.cpp (included there once, inside namespace opf, after
// tab_page_slate.h). Not a header for others.
//
// What the game does. The menu (WBP_ModernMenu_Container_C, one for chests, corpses and shops) is one object that stays when it is closed; its
// drawing objects (Slate) go. At the next opening the game makes, in one frame: the menu's drawing objects anew, its key hints as new objects
// (seven, in the menu's start script), and the list's rows as new objects (the engine empties the list's store of rows with its drawing objects).
//
// The key makes three things ahead, each by the game's own call, and hands each out at the moment the game would make it:
//   1 item rows         TabPageAhead's rules (tab_page_parts.h, a store per list): as many as the last opening asked for in its first frame, at most 16.
//   2 key hints         the same file's rules: as many as the last opening asked for, at most 12.
//   4 drawing objects   MapPageSlateAhead's method with a third set (namespace sl, menu_pageahead.cpp): only the largest parts that hold no class
//                       of sl::kDeny and only audited classes; the calls that copy properties and run start scripts are held and made at the
//                       opening, at each part's take, in the game's order. So no script, no item, no text is ahead of its time. Before a part's take
//                       its memory is compared with what it was after the build: written to since = that part is the game's own.
// One thing differs from the map's and the tab page's sets: the menu is the game's object and lives on. It is never rooted, un-rooted or let
// go by us; a part whose drawing objects of the last opening are still alive only makes us wait (sl::OldSlate); what is given back is given back
// straight from the set, never through sl's queue (a queued part has its pointers back already, and an opening in between would take them up).
//
// When: at a frame's edge (the picture is handed over, the frame-rate cap's wait comes next) in the world with no menu up, from the second frame
// after the close: two rows, or two hints, or the menu's memory noted, or the drawing objects, one kind per frame, if the frame's work so far
// plus 1.25 x the last time stays under 14 ms (16 for the drawing objects). Never behind a loading screen or in its first moments after.
// Let go = the game makes its own, one line in the log: a loading screen, another world or player, a setting changed or the settings opened,
// keyboard / pad changed, another or a dead menu object, the key off, something else taking a held part, a widget added to a held part.
// Shop after chest needs no rule: it is the same object, and nothing here holds content.
// Rows only when the place of the old-style key events is known (g_keySites): else a row that binds some would not be noticed.
// Only the game's own classes at value 1 (kRootPrints, kRowPrints, hn::kHintPrints): a UI mod's menu, row or hint = the game's way. Of the menu only its
// own class is looked at, not the Blueprints inside it (their scripts are held, and each part is compared before its take). With UE4SS
// loaded nothing is made at value 1 (a Lua mod that listens for new objects sees them when the game makes them).
// Lab: 2 every second opening is the game's own, rows and hints compared with ones made now, the menu's values noted after every opening; 3 as 1 with any class
// and with UE4SS, with times. ContainerSlateAheadParts: the three numbers above added up (7).
namespace {
namespace ca {
constexpr int kRows = 1, kHints = 2, kSlate = 4, kAllParts = 7;
constexpr int kMaxLists = 4;       // the two sides, each with an item list and a spell list
constexpr int kPerFrame = 2;       // rows or hints in one frame
constexpr double kQuietMs = 14, kSlateMs = 16;             // the frame's work with what comes stays under this
constexpr double kBlockStart = 6, kBlockMax = 9;           // ms: the inventory page's took 6.0 to 6.5 (measured, run inv3)
constexpr double kLookStart = 1.5, kLookMax = 4;           // ms: 1.1 for the map page's 3653 objects (measured), this menu has about 2100 (inferred)
constexpr double kSlateMb = 4;     // for the spares' memory limit; not measured
constexpr int kAfterClose = 2;     // frames after the close before the first piece
constexpr int kGoneFrames = 4;     // an opening's rows are asked for in its first frame; what is left this long after goes
constexpr int kTries = 3, kTryGap = 30;                    // tries for the drawing objects after one close, frames between two
constexpr uint64_t kAfterLoadUs = 1500000;                 // the fade-in and the first moments after a loading screen
constexpr uint64_t kRootPrints[] = {0};                    // WBP_ModernMenu_Container_C, build 19115871: not known yet (0), at value 1 nothing is made until it is entered
constexpr uint64_t kRowPrints[] = {0xBF07BD1F50177BCDull};  // WBP_OriginalMenu_InventoryEntry_C, build 19115871 (read in five hidden runs, line "fingerprint: item row")

struct St {
    NameId nRoot, nRow;
    uint64_t frame = 1, nameFrame = 0;
    Weak root, lp;                 // the menu object, seen at its own take; the player it is opened with
    const void* rootCls = nullptr;
    uint64_t print = 0;
    bool rootLogged = false, rowLogged = false, listLogged = false;
    bool worldEdge = false;        // the last frame ended in the world with no menu up: its edge may make something
    // the opening
    bool inTake = false, up = false;
    uint64_t opens = 0, openFrame = 0, downFrame = 0;  // openFrame: 0 = no opening is being served
    uint64_t askOpen[kMaxLists] = {};                  // the last opening that asked this list for rows
    // what waits was made with
    Weak world;
    uint32_t epoch = 0, setEpoch = 0;
    int input = -1;
    // the drawing objects
    Spare sp;                      // only w, image and treeN are used
    bool looked = false, leaving = false;
    int tries = 0;
    uint64_t nextTry = 0;
    double est = kBlockStart, lookEst = kLookStart, lastMs = 0;
    bool rowsOff = false;
    uint64_t loadUs = 0;
    // counts
    uint64_t built = 0, notBuilt = 0, given = 0, lets = 0, noRoom = 0, foreign = 0, logged = 0, longFrames = 0;
    double worstFrame = 0;
    const char* lastWhy = "";
    const char* lastLet = "";
    // this closing: pieces made, their time, the longest frame with one
    int pieces = 0;
    double pieceMs = 0, pieceWorst = 0;
    bool readySaid = false, roomSaid = false;
    int rowsAsked = 0, rowsGiven = 0, hintsGiven = 0;  // of this opening
};
St st;
pt::HintSt hs{"[container]"};
pt::RowSt rows[kMaxLists] = {{"[container]"}, {"[container]"}, {"[container]"}, {"[container]"}};
ImgRec g_img;
std::atomic<int> g_mode{0}, g_parts{kAllParts};
std::atomic<bool> g_keySites{false};  // set before g_mode
// self-test seams
bool testUp = false;            // the menu has its drawing objects
uint64_t testRootPrint = 0;
uint64_t testAddUs = 0;         // added to the time since the loading screen
double testMs = -1, testLookMs = -1;

int Mode() { return g_mode.load(std::memory_order_acquire); }
bool On() { return Mode() != 0; }
bool Any() { return Mode() >= 2; }  // lab: any class, and with UE4SS
bool Making() { return On() && (Any() || !Ue4ssLoaded()); }
bool PartOn(int part) { return (g_parts.load(std::memory_order_relaxed) & part) != 0; }
bool Up(void* menu) { return g_testOn ? testUp : HasSlate(menu); }  // it has its drawing objects: it is open, or on its way out
bool SlateHeld() { return sl::hs[sl::kSetCont].page != nullptr; }
int HintsHeld() { return hs.n; }
int RowsHeld()
{
    int n = 0;
    for (const pt::RowSt& r : rows) n += r.n;
    return n;
}
bool RowsOn() { return PartOn(kRows) && !st.rowsOff && g_keySites.load(std::memory_order_relaxed); }
double SlateMb() { return SlateHeld() ? kSlateMb : 0; }
bool Holds() { return hs.n || RowsHeld() || SlateHeld(); }
bool Opening() { return st.openFrame && st.frame - st.openFrame <= static_cast<uint64_t>(kGoneFrames); }
bool Listed(const uint64_t* list, size_t n, uint64_t p, uint64_t test)
{
    if (Any()) return true;
    if (g_testOn) return p && p == test;
    for (size_t i = 0; i < n; ++i)
        if (list[i] && list[i] == p) return true;
    return false;
}
bool RootListed() { return Listed(kRootPrints, std::size(kRootPrints), st.print, testRootPrint); }
bool RowListed(uint64_t p) { return Listed(kRowPrints, std::size(kRowPrints), p, pt::testRowPrint); }
double Took(uint64_t t0, double test) { return g_testOn && test >= 0 ? test : static_cast<double>(NowUs() - t0) / 1000.0; }

// ---- names and the menu object
bool Names()  // the two class names: 0 until their classes are loaded, asked again in another frame
{
    if (st.nRoot.valid() && st.nRow.valid()) return true;
    if (g_testOn || !g.fname || st.nameFrame == st.frame) return st.nRoot.valid();
    st.nameFrame = st.frame;
    if (!st.nRoot.valid()) g.fname(&st.nRoot, L"WBP_ModernMenu_Container_C", 0);
    if (!st.nRow.valid()) g.fname(&st.nRow, L"WBP_OriginalMenu_InventoryEntry_C", 0);
    if (!g.nTree.valid()) g.fname(&g.nTree, L"WidgetTree", 0);
    return st.nRoot.valid();
}
bool IsRoot(void* w) { return Names() && NameOf(Ptr(w, kObjClass)) == st.nRoot; }
void* RootOf(void* outer)  // the container's menu an object with this owner belongs to; nullptr = none
{
    void* o = outer;
    for (int d = 0; o && d < 24; ++d, o = Ptr(o, kObjOuter))
        if (NameOf(Ptr(o, kObjClass)) == st.nRoot) return o;
    return nullptr;
}

// ---- letting go
void DropRows()
{
    for (pt::RowSt& r : rows)
        if (r.n) pt::DropRows(r);
}
// now: the drawing objects in this frame, else over the next frame ends (nothing of ours is in their way until then, see sl::GiveSome)
void LetGo(const char* why, bool now)
{
    if (!Holds()) return;
    ++st.lets, st.lastLet = why;
    if (Any() || st.lets <= 3) Log("[container] what was made ahead is let go (%s): %d rows, %d key hints, %s", why, RowsHeld(), hs.n, SlateHeld() ? "drawing objects" : "no drawing objects");
    pt::DropHints(hs, why, false);
    DropRows();
    const sl::Use u(sl::kSetCont);
    st.leaving = sl::hp->page && !now;
    if (sl::hp->page && now) sl::ReleaseNow(sl::hp->page);
    st.looked = false;
}
void ForgetLists()
{
    for (int i = 0; i < kMaxLists; ++i) {
        pt::DropRows(rows[i]);
        const pt::RowSt was = rows[i];
        rows[i] = pt::RowSt{};
        rows[i].tag = "[container]", rows[i].checked = was.checked, rows[i].est = was.est, rows[i].lastMs = was.lastMs;
        rows[i].made = was.made, rows[i].used = was.used, rows[i].stock = was.stock, rows[i].refused = was.refused, rows[i].let = was.let, rows[i].lastNo = was.lastNo;
        st.askOpen[i] = 0;
    }
}
const char* Stale()  // may what waits stay? nullptr = yes
{
    if (!Making()) return On() ? "UE4SS is loaded" : "ContainerSlateAhead off";
    if (st.epoch != ch::Epoch() || st.setEpoch != pt::SetEpoch()) return "a setting was changed or the settings were opened";
    if (!LiveArg(st.lp) || WorldNow(st.lp.obj) != st.world.obj) return "another world";
    if (ch::Input(st.root.obj) != st.input) return "keyboard / pad changed";
    return pt::HintsStale(hs);
}

// ---- the game asks (CreateInstanceInternal's detour, before the other keys)
int ListOf(void* outer)  // the store of the list with this widget tree; -1 = none free
{
    int spot = -1;
    for (int i = 0; i < kMaxLists; ++i) {
        if (rows[i].askOuter.obj == outer && LiveArg(rows[i].askOuter)) return i;
        if (spot < 0 && (!rows[i].askOuter.obj || !LiveArg(rows[i].askOuter))) spot = i;
    }
    if (spot < 0) return -1;
    pt::DropRows(rows[spot]);
    rows[spot].askOuter = RefOrTest(outer), rows[spot].want = 0, st.askOpen[spot] = 0;
    return spot;
}
void* Row(void* outer, void* cls, void* world, void* lp)
{
    const int i = ListOf(outer);
    if (i < 0) return nullptr;
    pt::RowSt& r = rows[i];
    if (cls != r.cls.obj || !LiveArg(r.cls)) {
        if (r.n) pt::DropRows(r);
        r.cls = RefOrTest(cls);
        r.print = g_testOn ? pt::testRowPrint : ClassPrint(static_cast<const uint8_t*>(cls));
        if (!st.rowLogged) Log("[container] fingerprint: item row %016llX (%s)", static_cast<unsigned long long>(r.print), Any() ? "lab: any is taken" : RowListed(r.print) ? "on the list" : "NOT on the list: the game makes its rows itself");
        st.rowLogged = true;
    }
    if (!Opening()) return ++r.stock, nullptr;  // scrolling, the other side, a longer list: the game's
    if (st.askOpen[i] != st.opens) st.askOpen[i] = st.opens, r.asked = 0, r.askFrame = st.frame;
    if (r.askFrame == st.frame) r.want = std::min(++r.asked, pt::kRowRoom);
    ++st.rowsAsked;
    if (r.n && PartOn(kRows)) {
        if (const char* const why = pt::RowWhy(r, cls, world, lp, RowListed(r.print))) {
            ++r.refused, r.lastNo = why;
            pt::DropRows(r);
        } else {
            void* const w = pt::TakeRow(r);
            ++st.rowsGiven;
            return w;
        }
    }
    ++r.stock;
    return nullptr;
}
void* Create(void* outer, void* cls, uint64_t name, void* world, void* lp, bool* mine)  // mine: the container's (none of the other keys' stores may learn from it)
{
    if (name != 0 || !outer || !st.root.obj || !Names()) return nullptr;
    const bool hint = hn::IsHint(cls);
    if (!hint && !(st.nRow.valid() && NameOf(cls) == st.nRow)) return nullptr;
    if (RootOf(outer) != st.root.obj) return nullptr;
    *mine = true;
    if (st.lp.obj != lp || !LiveArg(st.lp)) st.lp = RefOrTest(lp);
    if (!hint) return Row(outer, cls, world, lp);
    if (!st.inTake) return nullptr;  // the footer in the open menu: the game's
    void* const r = pt::HintFor(hs, PartOn(kHints), Any(), outer, cls, world, lp);
    st.hintsGiven += r != nullptr;
    return r;
}

// ---- the game opens the menu: the take of the menu object (MenuPrebuildLoad's TakeWidget_Private detour)
void OpenStart(void* root)
{
    if (root != st.root.obj || !LiveArg(st.root)) {
        LetGo("another container menu", true);
        ForgetLists();
        st.root = RefOrTest(root);
    }
    const void* const cls = Ptr(root, kObjClass);
    if (cls != st.rootCls) {
        st.rootCls = cls;
        st.print = g_testOn ? testRootPrint : ClassPrint(static_cast<const uint8_t*>(cls));
        if (!st.rootLogged)
            Log("[container] fingerprint: container menu %016llX (%s)", static_cast<unsigned long long>(st.print), Any() ? "lab: any is taken" : RootListed() ? "on the list" : "NOT on the list: nothing is made ahead for it");
        st.rootLogged = true;
    }
    if (Holds())
        if (const char* const why = Stale()) LetGo(why, true);
    st.inTake = true, ++st.opens, st.openFrame = st.frame;
    st.rowsAsked = st.rowsGiven = st.hintsGiven = 0, hs.asked = 0;
    {
        const sl::Use u(sl::kSetCont);
        if (sl::hp->page && !sl::hp->armed) {
            if (sl::hp->page != root || st.leaving || !sl::Wanted()) sl::ReleaseNow(sl::hp->page);  // half given back, or off: none of it
            else sl::Arm(root), ++st.given;
        }
        st.leaving = false;
    }
}
// something takes a widget while nothing of the menu is handed out: is it one of the held ones, or a new child of one?
void ForeignTake(void* self)
{
    const sl::Use u(sl::kSetCont);
    const int what = sl::AddedTo(self);
    if (!what) return;
    if (what == 2) return sl::Stop("a widget was added to a part of the closed container menu (its start script runs earlier than in the game)");  // given back at the frame's end
    if (++st.foreign <= 3) Log("[container] a part of the closed container menu is taken by itself: the drawing objects made ahead are given back first");
    sl::ReleaseNow(sl::hp->page);
    st.leaving = st.looked = false, ++st.tries, st.nextTry = st.frame + kTryGap;
}
void BeforeTake(void* self)
{
    if (!self || (!On() && !Holds()) || !IsGt() || sl::s.recording || g.building || st.inTake) return;
    if (IsRoot(self)) {
        if (!Up(self)) return OpenStart(self);
        if (self == st.root.obj && SlateHeld()) {  // it has drawing objects that were made past us
            const sl::Use u(sl::kSetCont);
            sl::Forget();
        }
        return;  // it is open already: this take only hands out what is there
    }
    if (SlateHeld()) ForeignTake(self);
}
void AfterTake(void* self)  // after sl's: the set is closed
{
    if (!st.inTake || self != st.root.obj || !IsGt()) return;
    st.inTake = false, st.up = true;
    hs.want = std::min(hs.asked, pt::kMaxHints), hs.asked = 0;
    pt::DropHints(hs, "more than the menu asked for", false);
}
void OpenEnd()  // a few frames later: the rows nobody asked for
{
    st.openFrame = 0;
    DropRows();
    for (int i = 0; i < kMaxLists; ++i)
        if (st.askOpen[i] != st.opens) rows[i].want = 0;  // a side that was not shown first needs none
}

// ---- making
void Piece(double before, double ms)
{
    ++st.pieces, st.pieceMs += ms, st.pieceWorst = std::max(st.pieceWorst, before + ms);
    st.worstFrame = std::max(st.worstFrame, before + ms), st.longFrames += before + ms > kSlateMs;
    if (before + ms >= kIdleRedMs) Log("[container] a frame in which something was made ahead has %.1f ms of work", before + ms);
}
bool NoRoom()
{
    if (!st.roomSaid) ++st.noRoom;
    st.roomSaid = true;
    return false;
}
bool TreeReadable() { return g_testOn || g.namesReady || MakeNames(); }  // before any walk: a class met without these names would stay unread
bool RowsStep(const double before)
{
    if (!RowsOn()) return false;
    double frame = before;
    int made = 0;
    for (pt::RowSt& r : rows) {
        if (!r.askOuter.obj || r.n >= r.want || !RowListed(r.print)) continue;
        if (!LiveArg(r.askOuter) || !LiveArg(r.cls)) {
            pt::DropRows(r);
            r.askOuter = Weak{}, r.want = 0;
            continue;
        }
        if (!r.n) r.outer = r.askOuter, r.world = st.world.obj, r.lp = st.lp.obj;
        while (made < kPerFrame && r.n < r.want) {
            const bool first = !r.checked;  // the session's first: the menu's memory before and after it
            if (frame + kIdleMargin * (r.est + (first ? 2 * st.lookEst : 0)) > kQuietMs) return made ? (Piece(before, frame - before), true) : NoRoom();
            if (!ch::Room(ch::kRowMb)) return made ? (Piece(before, frame - before), true) : false;
            const uint64_t t0 = NowUs();
            uint64_t image = 0;
            int n = 0;
            if (first) {
                if (!TreeReadable()) return false;
                image = ImageOf(st.root.obj, &n, g_img), st.looked = false;
            }
            const char* const why = first && !image ? pt::RowsOff(r, "the container menu's parts cannot be read") : pt::MakeRow(r, st.root.obj, image, n, g_img);
            r.lastMs = pt::Took(t0), frame += r.lastMs, ++made;
            if (!first) r.est = pt::NextEst(r.lastMs, r.est);
            if (why) {
                st.rowsOff = true, st.lastWhy = why;
                DropRows();
            } else if (first) {
                for (pt::RowSt& o : rows) o.checked = true;
            }
            if (why || first) return Piece(before, frame - before), true;  // alone in its frame
        }
    }
    if (made) Piece(before, frame - before);
    return made > 0;
}
bool HintsStep(const double before)
{
    if (!PartOn(kHints) || hs.stopped || hs.n >= hs.want || !hs.args.known || !pt::HintListed(hs.print, Any())) return false;
    double frame = before;
    int made = 0;
    for (; made < kPerFrame && hs.n < hs.want; ++made) {
        if (frame + kIdleMargin * hs.est > kQuietMs) {
            if (!made) return NoRoom();
            break;
        }
        if (!pt::MakeHint(hs, false) || hs.stopped) break;
        frame += hs.lastMs;
    }
    if (made) Piece(before, frame - before);
    return made > 0;
}
void NotNow(const char* why)
{
    st.looked = false, ++st.tries, st.nextTry = st.frame + kTryGap, st.lastWhy = why;
    if (st.tries < kTries) return;
    if (++st.notBuilt <= 3 || Any()) Log("[container] the container menu's drawing objects are not made ahead after this close: %s", why);
}
bool SlateStep(const double before)
{
    const sl::Use u(sl::kSetCont);
    if (!PartOn(kSlate) || !sl::Wanted() || sl::hp->page || st.tries >= kTries || st.frame < st.nextTry) return false;
    if (!st.looked) {  // a frame for noting the menu's memory; the next one's build starts with comparing it: is the menu really at rest?
        if (before + kIdleMargin * st.lookEst > kQuietMs) return NoRoom();
        if (!TreeReadable()) return false;
        if (!ch::Room(kSlateMb)) return NotNow("the spares' memory limit (MenuPageAheadMB)"), false;
        const uint64_t t0 = NowUs();
        st.sp = Spare{};
        st.sp.w = st.root;
        st.sp.image = ImageOf(st.root.obj, &st.sp.treeN, g_img);
        const double ms = Took(t0, testLookMs);
        st.lookEst = std::max(std::min(ms, kLookMax), 0.8 * st.lookEst);
        if (st.sp.image) st.looked = true;
        else st.tries = kTries - 1, NotNow("its parts cannot be read, or are more than the walk's limit");
        return Piece(before, ms), true;
    }
    if (before + kIdleMargin * st.est > kSlateMs) return NoRoom();
    sl::hp->img = &g_img, sl::hp->guard = true, sl::hp->kept = true;
    const uint64_t t0 = NowUs();
    const char* const why = sl::Build(st.sp, false);
    const double ms = Took(t0, testMs);
    Piece(before, ms);
    if (why) return NotNow(why), true;
    ++st.built, st.lastMs = ms, st.lastWhy = "";
    st.est = std::max(std::min(ms, kBlockMax), 0.8 * st.est);
    return true;
}
void Ready()  // lab: one line per close, once all that is wanted waits
{
    if (st.readySaid || !Any()) return;
    int want = 0;
    for (const pt::RowSt& r : rows) want += RowsOn() ? r.want : 0;
    const bool slate = PartOn(kSlate) && !SlateHeld() && st.tries < kTries && !sl::s.stopped && !sl::s.contStopped;
    if (RowsHeld() < want || (PartOn(kHints) && !hs.stopped && hs.n < hs.want) || slate) return;
    st.readySaid = true;
    const sl::Held& h = sl::hs[sl::kSetCont];
    if (!g_testOn && st.pieces)
        Log("[container] ready %llu frames after close %llu: %d rows, %d hints, %d subtrees with %d widgets; made in %d frames, %.2f ms in all, the longest of these frames %.1f ms of work",
            static_cast<unsigned long long>(st.frame - st.downFrame), static_cast<unsigned long long>(st.opens), RowsHeld(), hs.n, h.page ? h.n : 0, h.page ? h.widgets : 0, st.pieces, st.pieceMs, st.pieceWorst);
}
bool Step()  // at a frame's edge in the world, no menu up; true = something was made
{
    if (!Making() || st.inTake || st.leaving || st.openFrame || !st.root.obj || !st.downFrame || st.up || Up(st.root.obj) || st.frame < st.downFrame + static_cast<uint64_t>(kAfterClose)) return false;
    if (Mode() == 2 && (st.opens & 1)) return false;  // lab: the next opening is the game's own
    if (st.loadUs && NowUs() + testAddUs - st.loadUs < kAfterLoadUs) return false;
    if (!RootListed()) {
        if (!st.listLogged) Log("[container] nothing is made ahead for the container menu %016llX: it is not on the list of the game's own (a UI mod?), or its value is not known yet", static_cast<unsigned long long>(st.print));
        st.listLogged = true;
        return false;
    }
    if (!LiveArg(st.root) || !LiveArg(st.lp)) return false;
    void* const world = WorldNow(st.lp.obj);
    if (!world) return false;
    if (!Holds()) {
        st.epoch = ch::Epoch(), st.setEpoch = hs.setEpoch = pt::SetEpoch(), st.input = ch::Input(st.root.obj), st.world = RefOrTest(world);
        if (!st.world.obj) return false;
    } else if (Stale()) {
        return false;  // let go at the frame's end
    }
    const double frame = pt::FrameMs();
    if (frame < 0) return false;
    const bool made = RowsStep(frame) || HintsStep(frame) || SlateStep(frame);
    Ready();
    return made;
}
uint64_t Edge()  // MenuPageAheadFrameEdge, after a frame end in the world: the us it took, 0 = nothing made
{
    if (!st.worldEdge) return 0;
    st.worldEdge = false;
    int32_t named = 0, freeze = 0;
    const bool read = g_testFreeze == -2 ? ReadMenuFreeze(&named, &freeze) : (freeze = g_testFreeze, named = g_testNamed, g_testFreeze >= 0);
    if (!read || named > 0 || freeze != 0) return 0;  // a menu came up in this frame
    const uint64_t t0 = NowUs();
    if (!Step()) return 0;
    return g.edgeUs = std::max<uint64_t>(NowUs() - t0, 1);
}

// ---- every frame end while the key is on or something waits. loading: behind a loading screen; world: no menu up
void FrameEnd(bool loading, bool world)
{
    ++st.frame;
    st.worldEdge = st.inTake = false;  // no take spans a frame's end
    if (loading) {
        st.loadUs = NowUs();
        LetGo("a loading screen", true);
    }
    if (st.leaving) {
        const sl::Use u(sl::kSetCont);
        st.leaving = !sl::GiveSome(sl::kRelPerFrame, sl::kRelMs);
    }
    if (st.root.obj && !LiveArg(st.root)) {
        LetGo("the container menu is gone", true);
        ForgetLists();
        st.root = Weak{}, st.up = false, st.openFrame = st.downFrame = 0;
    }
    if (st.openFrame && !Opening()) OpenEnd();
    if (st.root.obj) {
        const bool up = Up(st.root.obj);
        if (st.up && !up) {
            st.downFrame = st.frame, st.tries = 0, st.nextTry = 0, st.looked = false;
            st.pieces = 0, st.pieceMs = st.pieceWorst = 0, st.readySaid = st.roomSaid = false;
        }
        st.up = up;
    }
    if (Holds() && !st.leaving && !Opening())
        if (const char* const why = Stale()) LetGo(why, false), st.tries = 0, st.readySaid = false;
    if (SlateHeld() && !st.leaving) {
        const sl::Use u(sl::kSetCont);
        if (!sl::hp->armed && !sl::Wanted()) st.leaving = true;  // that part alone switched off, or stopped
    }
    if (!PartOn(kRows) && RowsHeld()) DropRows();
    if (!PartOn(kHints) && hs.n) pt::DropHints(hs, "off", false);
    st.worldEdge = On() && world && !loading;
}
void Stats()  // also with the key at 0: what was made before it was switched off is told
{
    const sl::Cnt& c = sl::hs[sl::kSetCont].c;
    uint64_t made = 0, used = 0, stock = 0, refused = 0, let = 0;
    const char* no = "none";
    for (const pt::RowSt& r : rows) {
        made += r.made, used += r.used, stock += r.stock, refused += r.refused, let += r.let;
        if (*r.lastNo) no = r.lastNo;
    }
    const uint64_t sum = st.opens + st.built + st.notBuilt + st.lets + st.noRoom + made + used + stock + let + hs.made + hs.used + hs.stock + hs.let + c.adopted + c.released;
    if (sum == st.logged || !(On() || made || hs.made || st.built)) return;
    st.logged = sum;
    const auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    Log("[container] ahead (ContainerSlateAhead %d, parts %d): openings %llu; rows made %llu, handed out %llu, made by the game %llu, refused %llu (last: %s), let go %llu; key hints made %llu, handed out %llu, made by the game "
        "%llu, refused %llu (last: %s), let go %llu; last make: row %.2f ms, hint %.2f ms%s", Mode(), g_parts.load(), u(st.opens), u(made), u(used), u(stock), u(refused), no, u(let), u(hs.made), u(hs.used), u(hs.stock),
        u(hs.refused), *hs.lastNo ? hs.lastNo : "none", u(hs.let), rows[0].lastMs, hs.lastMs, st.rowsOff ? "; rows off for this session" : g_keySites.load(std::memory_order_relaxed) ? "" : "; no rows: the key events' place is not known");
    Log("[container] drawing objects ahead: made %llu (last %d subtrees, %d widgets, %d held calls, %.2f ms, %+.1f MB), openings with them %llu, subtrees adopted %llu (last opening's held calls %.2f ms), written to since "
        "and left to the game %llu, not taken %llu, given back %llu, not made after %llu closes (last: %s), a part taken by itself %llu, widgets added early %llu, within a part %llu, widgets gone %llu; let go %llu times (last: %s); no room in "
        "a frame after %llu closes; longest frame with a piece %.1f ms, over %.0f ms %llu; expected %.1f ms%s", u(st.built), c.lastRoots, c.lastWidgets, c.lastRecs, st.lastMs, c.lastMb, u(st.given), u(c.adopted), c.lastReplayMs,
        u(c.changed), u(c.notAdopted), u(c.released), u(st.notBuilt), *st.lastWhy ? st.lastWhy : "none", u(st.foreign), u(c.earlyAdds), u(c.partAdds), u(c.gone), u(st.lets), *st.lastLet ? st.lastLet : "none", u(st.noRoom), st.worstFrame,
        kSlateMs, u(st.longFrames), st.est, sl::s.stopped || sl::s.contStopped ? "; off for this session" : "");
}
}  // namespace ca
}  // namespace
