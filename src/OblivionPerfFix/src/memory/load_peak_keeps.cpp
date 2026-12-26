// LoadPeakKeepsBack (worker s001fix 2026-11-25, ported to the public tree by s001port 2026-11-26; S-001): our own video-memory
// keeps are given back while a loading screen is up and the game is near its video memory budget, so they are not part of
// the load's peak. Also the loading-screen state that this key and RtSceneBufferGrowToPeak read (LoadingScreenNow).
//
// Why (bench s001fix r5: a real map fast travel at a constant outside video memory): the last second of a fast travel holds
// the new area and the blocks its data came through (the old area is out by then; 11993 MB against 10391 MB five seconds later), for one second over the DXGI budget (11859
// MB). Windows answers by demoting 512-768 MB of the game to system RAM, and pages 2.3-2.9 GB back in during the next 90 s;
// every new block of video memory waits in that paging queue: 4-8 paging waits of 36-175 ms in each ride after a fast travel,
// none in 3 min of the same ride from a fresh start (the player's "slower after a fast travel / a load"). In that peak second
// our own fixes held 380-460 MB the game itself would not have: UploadMemoryKeep's empty upload pools (248-272 MB) and
// GpuPoolSpareAhead's spares (132-164 MB). These keeps exist to save a creation in play; behind a loading screen a creation
// costs nothing the player can see, so there they only add to the peak.
//
// With the key on: once a second (the monitor thread), while the loading state (below) is a loading screen and the game's video
// memory (now, or its highest in the last 60 s) is within LoadPeakKeepsBackMarginMB (hidden, 2560) of the budget, MemoryRelief's
// "upload" stage is on: UploadMemoryKeep hands its empty upload pools back (the game's own 20-frame rule, no release ramp, and
// only in frames whose game-thread state is still the loading screen: a screen that ends before the hand-back keeps them, so the
// hand-back's one long clean-up frame never reaches the fade-in), GpuPoolKeepMB keeps one pool per allocator per frame less,
// GpuPoolSpareAhead destroys its spares. After the screen everything is as configured again; the keeps fill up by themselves.
// "Near" is a size, not a share: what the load holds twice for a second is an area (~1.6 GB on our 16 GB card) plus our keeps
// (0.4-0.5 GB), whatever the card. On a 16 GB card (budget 12.6-12.9 GB) 2560 MB acts as the former 80 % did (7 of 7 loads in
// a play session); on an 8 GB card most outdoor loads act, which is right there (the action is the game's own behaviour).
// The 60 s look-back means a door from a busy outdoor area into an interior acts too (the keeps then start empty in the
// interior; nothing else differs: they refill there). The budget used is the lowest Windows gave the game in the last 10
// minutes, but never under 70 % of the highest of the session (one low sample, e.g. while another program held video memory or
// a display-mode change, cannot pin the rule for the rest of the session; review s001rev S2-2). The budget is two-valued in our
// runs (15.4 GB without contention, 10.8-11.9 GB from the first fast travel on), so the lowest is the honest one at a load.
// Identical results: the keeps go back to the game's own behaviour for the length of a loading screen (their own equivalence:
// placement only). Measured (bench r7 / r8, 4 + 4 cycles, with RtSceneBufferGrowToPeak on in both arms): slow new blocks >= 20 ms
// per ride 20 off against 7 on, drops with a peak >= 50 ms 11 against 3; no longer loading screens.
//
// The loading state (review s001rev section 3): written once per game-thread frame from NpcCreationPacing's frame hook with the
// hitch ledger's rule (a travel pending, or the freeze subsystem's loading mode with no named freeze: 1; else 0), read by the
// monitor and render threads with one relaxed load. -1 = unknown (no frame hook: NpcCreationPacing=0; no reader key on; the
// freeze subsystem not found): both keys then do nothing. The frame hook reads the freeze state only while a reader key is on.
// [Fixes] LoadPeakKeepsBack = 0 (default until the release): off; 1: on. Live. Hidden LoadPeakKeepsBackMarginMB (512..8192, 2560).
//
// LoadPeakUploadPoolsStay (worker loadspread 2026-12-23, S-115; design part S): the upload pools' own decision inside the above.
// Why (play 2026-12-22, one load of a save from play): the hand-back was decided with 7923 MB in use because the minute before had
// 11812 MB, the old place, which was already gone. The render thread then freed every kept pool in one clean-up (~540 ms), the
// game made 13 of them (352 MB) again for the new place's first frames (~520 ms) and those went back too, in the fade-in (~299 ms).
// The 60 s look-back is kept for a fast travel inside one world, where not all of the old place goes (its world and scene stay). A load with
// a world travel tears the old world down first, so there the highest of the last minute is a place that no longer exists.
// With the key on, per loading screen (LoadPeakUploadStep, the whole decision; the other keeps follow the rule above as before). It
// only ever holds a hand-back of the rule above back, it never adds one:
//  - a budget under 12288 MB (cards of 12 GB and less, and larger ones while other programs hold video memory): the rule above, from
//    its first look on. The arrival can reach 12.5 GB whatever the budget (34 bench loads: 3.1-7.9 GB in use after the old place went,
//    6.6-12.5 GB at the arrival). Of the loads the reserve below would keep the pools in, with 312 MB of them on top, 13 of 27 reach a
//    budget of 11242 MB, 9 of 33 one of 11859 MB, 4 of 34 one of 12288 MB, none one of 12581 MB;
//  - a world travel (TES's travel flag) was seen: undecided, pools kept, until the play world is another one than at the screen's
//    start. From then on: kept as soon as the video memory NOW + the reserve (LoadPeakUploadPoolsStayReserveMB, 4096) is under the
//    budget. The reserve is what the new place brings: +1.4 to +3.9 GB in 4 loads in play. Bench travels brought more (up to +5.9 GB
//    with budgets of 12.7-15.4 GB, +8.6 GB with 7.4 GB), so it alone does not keep a load under the budget: the limit above does;
//  - still short 22 frames after the change: the rule above. 22, because the engine frees an emptied pool 20 frames after its last use,
//    so an earlier look still counts the old place (10161 MB, a second later 9082 MB; play 2026-12-11);
//  - the travel ended (its last step holds the game thread for 0.6-2.6 s) before those 22 frames: kept. No frame ends in that step, so
//    a hand-back decided there would only land in the new place's first pictures. 24 recorded travels had 15-36 frames (256-1152 ms)
//    between the change and that step, 5 of them under 20: the monitor's one look a second is too slow for this, so while a screen is
//    undecided it looks every 50 ms, every 20 ms after the change (LoadPeakUploadWait);
//  - kept, and a later look finds the budget reached (LoadPeakUploadPoolsStayLateMB, 0, before it): the rule above, until the fade to the
//    game starts (a clean-up of all pools takes about half a second). Without the fade hook the fade can't be seen: never late;
//  - no travel seen after 500 ms and 6 frames: the rule above. 6 frames because a door's travel flag came up with the screen's 2nd
//    and 3rd frame, the first of them 628 ms long (ledger play1211read); fast travels inside one world had 6 frames in 0.8-1.0 s;
//  - the travel flag went down and the world is still the first one (a travel called off): the rule above.
// Checked against the ledgers: the flag was never up in 4 fast travels inside one world, and up within the first three frames in 5
// loads of a save, 2 door exits and 20 fast travels to other worlds. MemoryRelief (RAM short) hands the pools back whatever this says.
// Equivalence: where our own empty pools stay; nothing drawn, no game state.
// [Fixes] LoadPeakUploadPoolsStay = 0 (default): the rule above, nothing read; 1: on. Live. Needs LoadPeakKeepsBack=1.
//
// LoadPeakHandBackInScreen (worker loadafter 2026-12-25; S-115, S-081): the hand-back belongs to the loading screen, from its first
// moment to its fade. Two repairs of the rule above:
//  - The end. The hand-back was meant to stop with the screen, but the loading state stays on for 0.6-1.2 s after the page has gone
//    (fade 0-90 ms after "page down", state off 620-1190 ms after it, 24 long screens). The pools that went empty in the last frames
//    of the load are 20 frames old in that second, so the render thread frees them all in one clean-up while the player already
//    sees the world: 47-117 ms without a picture 0.2-0.5 s after the page in 14 screens with LoadingScreenKeepsMoving=0 (30-44 ms in
//    the 4 whose pools stayed: loads3g). With the key on the hand-back is over at the fade to the game: what is empty then stays, as in
//    play (UploadMemoryKeep), and goes back at the start of the next screen. Only the upload pools: the other keeps (GpuPoolKeepMB, the
//    spares) and LoadPeakDrain follow the state to its end as before, so up to 384 MB of video memory do not stay a second longer. A travel that begins while the state is still on opens
//    it again. Only with room: when the game is within 1024 MB of the budget at the fade (looked at within 50 ms, long before those
//    pools are 20 frames old), the hand-back goes on as before, because passing the budget costs more than one stop: there the
//    stop stays as it was (5 of 93 recorded screens, the one with the longest stop, 657 ms and 157 MB left, among them; on cards with
//    8 GB probably most). 1024: after the fade the memory climbed by 0 MB in the median and 769 at most (93 loading screens), and
//    what is kept is about 0.1 GB.
//  - The start. The monitor looks once a second, so the hand-back began at a random moment inside the screen; when that was
//    50-300 ms before the game's long loading step, the step waited for the clean-up (about +0.2 s: 9 of 9 loads, 0 of 16 with
//    another moment). In a load of a save made in the other place two short frames (17 and 33 ms) follow the state's begin, then the
//    first long step: a hand-back 129-282 ms after the state made the second step 0.25 s longer, so 50 ms are too many. With the key
//    on the upload pools' hand-back is open from the state's first frame (LoadPeakEarlyHandBack: near the budget at the last tick),
//    and the game thread wakes the monitor for the other keeps.
// The rule itself and what is handed back behind the screen are the same. In play after a load the game holds what was empty at the fade:
// 50-100 MB by the pool counts of the same runs (estimate). In the 41 long screens the memory was highest before the fade or up to 0.3 s
// after it, before the clean-up had run, so what is kept does not add to that peak.
// Needs the game's fade hook (PrepareCollisionBehindLoadingScreen) for the end; without it only the start acts, with a log line.
// [Fixes] LoadPeakHandBackInScreen = 0 (default): as before, nothing read; 1: on. Live. Needs LoadPeakKeepsBack=1.
#include "common.h"

#include <atomic>
#include <windows.h>

namespace opf {
namespace {
std::atomic<int> g_loadingNow{-1};
std::atomic<bool> g_menuNow{false};         // a menu, the map or a dialogue holds the game (a named freeze in the freeze's plain mode)
std::atomic<uint64_t> g_loadingSince{0};  // spareup2: QPC of the game-thread frame the loading state turned 1 (0 = not 1 now)
std::atomic<uint32_t> g_loadingCount{0};  // loading screens seen (MenuCloseExposureFix)
std::atomic<bool> g_loadingWanted{false};
std::atomic<bool> g_handBackGate{false};
std::atomic<bool> g_near{false};     // the last tick: video memory (now or the 60-s peak) within the margin of the budget
std::atomic<bool> g_drainOn{false};  // LoadPeakDrain

constexpr int kRing = 60;           // seconds of video memory history
constexpr int kBudgetWindow = 600;  // seconds of budget history (the lowest of these is used)
uint64_t g_ring[kRing] = {};        // MB
int g_ringAt = 0;
uint32_t g_budgets[kBudgetWindow] = {};  // MB, 0 = no sample
int g_budgetAt = 0;
uint64_t g_sessionMaxBudget = 0;    // MB
uint64_t g_loggedBudget = 0;
bool g_active = false, g_onLogged = false, g_unknownLogged = false;
uint64_t g_episodes = 0, g_skipped = 0, g_skippedLogged = 0;
ULONGLONG g_since = 0, g_lastStats = 0;
uint64_t g_usedAtStart = 0;
unsigned g_unknownSeconds = 0;
// this look's figures, for LoadPeakUploadHandBack (monitor thread only)
uint64_t g_lookUsed = 0, g_lookBudget = 0, g_lookPeak = 0;

// LoadPeakUploadPoolsStay: what the game thread saw of this loading screen, in one word (LoadScreenFacts): bit 0 loading, 1 travel
// seen, 2 travel flag up in the last frame, 3 the play world is another one than at the start, 4 the fade to the game has started,
// 5..18 frames ended (holds at 16383), 19..31 frames since the world changed (holds at 8191), 32..63 the screen's number
std::atomic<uint64_t> g_facts{0};
std::atomic<bool> g_uploadStay{false};
uint32_t g_factsScreen = 0, g_factsFrames = 0, g_factsSince = 0, g_factsFades = 0;  // game thread
bool g_factsIn = false, g_factsTravel = false, g_factsWorldNew = false;
const void* g_factsWorld = nullptr;             // the first world seen in this screen; compared, never read
const void* g_testWorld = nullptr;              // self-test
uint32_t g_testFades = 0;
bool g_testWorldOn = false;
LoadPeakUploadState g_upload;                   // monitor thread
uint64_t g_upKept = 0, g_upBack = 0, g_upLate = 0, g_upToday = 0, g_upMissed = 0, g_upLogged = 0;
std::atomic<int> g_inScreen{0};                 // LoadPeakHandBackInScreen: bit 0 the end (the fade), bit 1 the start
std::atomic<bool> g_screenFading{false};        // ... the fade to the game has begun in this loading state
std::atomic<uint64_t> g_fadeEnds{0}, g_startLooks{0};  // screens whose hand-back time the fade ended / that were looked at at once
LoadScreenFade g_screenFade;                    // game thread
std::atomic<uint64_t> g_fadeTight{0};           // the fade (g_fadeEnds) at which there was no room: its hand-back goes on; 0 = none
std::atomic<bool> g_early{false};               // ... the start: near the budget at the last tick, so the next loading state opens the pools' hand-back
std::atomic<HANDLE> g_wake{nullptr};            // ... and ends the monitor's wait (auto-reset; made once, when the key is first on)
uint64_t g_fadeLooked = 0;                      // monitor thread: the last fade looked at
constexpr uint64_t kFadeRoomMB = 1024;
int g_lookLoading = -1;                         // monitor thread: what the last tick took the loading state for
LoadPeakUploadLook g_fast;                      // monitor thread: the last tick's settings and budget, for the looks in between
uint64_t g_fastMargin = 0;
std::atomic<bool> g_upFadeStop{false};          // a late hand-back: over once the fade to the game starts (LoadPeakHandBackNow)
bool g_testVramOn = false;                      // self-test
uint64_t g_testVram = 0;
constexpr uint64_t kUploadStayLeastMB = 12288;  // a smaller budget than this: the rule without the key
constexpr uint32_t kUploadStaySettleFrames = 22;  // the engine frees an emptied pool after 20 frames
constexpr uint64_t kFactsFading = 16;

void FactsFrame(bool loading, bool travel)  // game thread, once per frame while the key is on
{
    if (!loading) {
        if (g_factsIn) {
            g_factsIn = false;
            g_facts.store(static_cast<uint64_t>(g_factsScreen) << 32, std::memory_order_release);
        }
        return;
    }
    bool fadeSeen = g_testWorldOn;  // is the fade hook in?
    const uint32_t fades = g_testWorldOn ? g_testFades : FadeToGameCalls(&fadeSeen);
    if (!g_factsIn) {
        g_factsIn = true;
        ++g_factsScreen;
        g_factsFrames = g_factsSince = 0;
        g_factsFades = fades;
        g_factsTravel = g_factsWorldNew = false;
        g_factsWorld = nullptr;
    }
    if (g_factsFrames < 0x3FFF) ++g_factsFrames;
    if (g_factsWorldNew && g_factsSince < 0x1FFF) ++g_factsSince;
    if (travel) g_factsTravel = true;
    if (!g_factsWorldNew)
        if (const void* const world = g_testWorldOn ? g_testWorld : NpcPacingPlayWorld()) {
            if (!g_factsWorld) g_factsWorld = world;
            else if (world != g_factsWorld) g_factsWorldNew = true;
        }
    const bool fading = !fadeSeen || fades != g_factsFades;
    g_facts.store(static_cast<uint64_t>(g_factsScreen) << 32 | static_cast<uint64_t>(g_factsSince) << 19 |
                      static_cast<uint64_t>(g_factsFrames) << 5 | (fading ? kFactsFading : 0u) | (g_factsWorldNew ? 8u : 0u) |
                      (travel ? 4u : 0u) | (g_factsTravel ? 2u : 0u) | 1u,
                  std::memory_order_release);
}
}  // namespace

// One game-thread frame: true once the game's fade-to-game has run since this loading state began. A travel that comes up after the
// fade is a new screen: it counts from its own first frame. Without the hook the fade can't be seen: never.
bool LoadScreenFadeStep(int loading, bool travel, bool hooked, uint32_t fades, LoadScreenFade* st)
{
    if (loading != 1) {
        *st = {};
        return false;
    }
    if (!st->in || (st->fading && travel && !st->travel)) {
        st->in = true;
        st->fading = false;
        st->fades = fades;
    }
    st->travel = travel;
    if (hooked && fades != st->fades) st->fading = true;
    return st->fading;
}

// At the fade, MB: the game is so near the budget that the hand-back must go on (self-test)
bool LoadPeakFadeTight(uint64_t usedMB, uint64_t budgetMB) { return budgetMB != 0 && usedMB + kFadeRoomMB >= budgetMB; }

namespace {
// Game thread, after g_loadingNow was written for this frame: a reader that no longer sees the fade also sees the state it ended with.
void ScreenFadeFrame(int loading, bool travel)
{
    bool fading = false;
    if (g_inScreen.load(std::memory_order_relaxed) & 1) {
        bool hooked = g_testWorldOn;
        const uint32_t fades = g_testWorldOn ? g_testFades : FadeToGameCalls(&hooked);
        const bool was = g_screenFade.fading;
        fading = LoadScreenFadeStep(loading, travel, hooked, fades, &g_screenFade);
        if (fading && !was) g_fadeEnds.fetch_add(1, std::memory_order_relaxed);
    } else g_screenFade = {};
    g_screenFading.store(fading, std::memory_order_release);
}

// The loading state as the hand-back sees it (any thread): 0 from the fade to the game on, unless that fade had no room
int HandBackScreen()
{
    const bool over = g_screenFading.load(std::memory_order_acquire);  // read first, see ScreenFadeFrame
    const int loading = g_loadingNow.load(std::memory_order_relaxed);
    if (!over || loading != 1) return loading;
    return g_fadeTight.load(std::memory_order_relaxed) == g_fadeEnds.load(std::memory_order_relaxed) ? 1 : 0;
}

// Monitor thread, once per fade: is there room for what is kept? The clean-up needs 20 frames to reach a pool, this look comes within 50 ms.
void FadeLook()
{
    if (!g_screenFading.load(std::memory_order_acquire)) return;
    const uint64_t fade = g_fadeEnds.load(std::memory_order_relaxed);
    if (fade == g_fadeLooked) return;
    g_fadeLooked = fade;
    uint64_t used = 0;
    if (g_testVramOn) used = g_testVram;
    else if (!GameVramNow(&used)) return;
    const bool tight = LoadPeakFadeTight(used >> 20, g_lookBudget);
    if (tight) g_fadeTight.store(fade, std::memory_order_relaxed);
}
}  // namespace


void SetLoadPeakHandBackInScreen(int value)
{
    const int bits = value == 1 ? 3 : value == 2 ? 1 : value == 3 ? 2 : 0;
    if ((bits & 2) && !g_wake.load(std::memory_order_relaxed)) g_wake.store(CreateEventW(nullptr, FALSE, FALSE, nullptr), std::memory_order_release);
    if (!bits) g_early.store(false, std::memory_order_relaxed);
    if (g_inScreen.exchange(bits, std::memory_order_relaxed) == bits) return;
    bool hooked = g_testWorldOn;
    if (!g_testWorldOn) FadeToGameCalls(&hooked);
    if (!bits) Log("[loadkeeps] LoadPeakHandBackInScreen off: the hand-back begins at the once-a-second look and lasts as long as the loading state");
    else
        Log("[loadkeeps] LoadPeakHandBackInScreen %d: our keeps go back %s%s%s", value, bits & 2 ? "as soon as a loading screen comes up near the budget" : "",
            bits == 3 ? ", and " : "",
            !(bits & 1) ? ""
            : hooked    ? "the upload pools no longer once the picture fades to the game (unless less than 1 GB is left to the budget then)"
                        : "until the loading state ends (the game's fade can't be seen: PrepareCollisionBehindLoadingScreen is off or not installed)");
}

int LoadingStateOf(int32_t named, int32_t mode, bool travel, bool known)
{
    if (travel) return 1;
    if (!known) return -1;
    return named == 0 && mode == 1 ? 1 : 0;
}

bool MenuFreezeOf(int32_t named, int32_t mode, int loading) { return loading == 0 && named > 0 && mode == 0; }

void LoadingStateFrame(bool travelPending)
{
    if (!g_loadingWanted.load(std::memory_order_relaxed)) {
        if (g_loadingNow.load(std::memory_order_relaxed) != -1) g_loadingNow.store(-1, std::memory_order_relaxed);
        g_loadingSince.store(0, std::memory_order_relaxed);  // spareup2 review S3-2: not tracked = no screen known to be up
        g_menuNow.store(false, std::memory_order_relaxed);
        ScreenFadeFrame(-1, false);
        FactsFrame(false, false);
        return;
    }
    int32_t named = -1, mode = -1;
    const bool known = ReadMenuFreeze(&named, &mode);
    const int now = LoadingStateOf(named, mode, travelPending, known);
    bool begins = false;
    if (now == 1 && g_loadingNow.load(std::memory_order_relaxed) != 1) {
        LARGE_INTEGER q;
        QueryPerformanceCounter(&q);
        g_loadingSince.store(static_cast<uint64_t>(q.QuadPart), std::memory_order_relaxed);
        g_loadingCount.fetch_add(1, std::memory_order_relaxed);
        begins = true;
    } else if (now != 1) g_loadingSince.store(0, std::memory_order_relaxed);
    g_loadingNow.store(now, std::memory_order_relaxed);
    g_menuNow.store(MenuFreezeOf(named, mode, now), std::memory_order_relaxed);
    ScreenFadeFrame(now, travelPending);  // LoadPeakHandBackInScreen
    if (begins && (g_inScreen.load(std::memory_order_relaxed) & 2) && g_near.load(std::memory_order_relaxed))
        if (const HANDLE wake = g_wake.load(std::memory_order_acquire)) SetEvent(wake);
    FactsFrame(now == 1 && g_uploadStay.load(std::memory_order_relaxed), travelPending);  // LoadPeakUploadPoolsStay
}

LoadScreenFacts LoadScreenFactsNow()
{
    const uint64_t w = g_facts.load(std::memory_order_acquire);
    LoadScreenFacts f;
    f.screen = static_cast<uint32_t>(w >> 32);
    f.frames = static_cast<uint32_t>(w >> 5) & 0x3FFF;
    f.sinceChange = static_cast<uint32_t>(w >> 19) & 0x1FFF;
    f.fading = (w & kFactsFading) != 0;
    f.loading = (w & 1) != 0;
    f.travelSeen = (w & 2) != 0;
    f.travelNow = (w & 4) != 0;
    f.worldChanged = (w & 8) != 0;
    return f;
}

void LoadScreenTestWorld(bool on, const void* world, uint32_t fades)
{
    g_testFades = fades;
    g_testWorldOn = on;
    g_testWorld = world;
}

uint64_t LoadingScreenSince() { return g_loadingSince.load(std::memory_order_relaxed); }

bool MenuFreezeNow() { return g_menuNow.load(std::memory_order_relaxed); }

uint32_t LoadingScreenCount() { return g_loadingCount.load(std::memory_order_relaxed); }

int LoadingScreenNow() { return g_loadingNow.load(std::memory_order_relaxed); }

void SetLoadingStateWanted(bool on) { g_loadingWanted.store(on, std::memory_order_relaxed); }

bool LoadPeakEarlyHandBack() { return g_early.load(std::memory_order_acquire) && HandBackScreen() == 1; }

bool LoadPeakHandBackNow()
{
    if (!g_handBackGate.load(std::memory_order_acquire)) return true;
    if (HandBackScreen() != 1) return false;
    return !g_upFadeStop.load(std::memory_order_relaxed) || (g_facts.load(std::memory_order_relaxed) & kFactsFading) == 0;
}

void SetLoadPeakHandBackGate(bool on) { g_handBackGate.store(on, std::memory_order_release); }

bool LoadPeakDrainNow()
{
    return g_drainOn.load(std::memory_order_relaxed) && g_near.load(std::memory_order_relaxed) && LoadingScreenNow() == 1;
}

void SetLoadPeakDrain(bool on) { g_drainOn.store(on, std::memory_order_relaxed); }

uint64_t LoadPeakBudgetFloor(uint64_t windowMin, uint64_t sessionMax)
{
    const uint64_t floor = sessionMax * 7 / 10;
    return windowMin > floor ? windowMin : floor;
}

// The decision alone (self-test), MB.
bool LoadPeakKeepsDecide(bool on, int loading, uint64_t usedNow, uint64_t peakRecent, uint64_t budget, uint64_t marginMB)
{
    if (!on || loading != 1 || !budget) return false;
    if (marginMB < 512) marginMB = 512;
    if (marginMB > 8192) marginMB = 8192;
    const uint64_t used = usedNow > peakRecent ? usedNow : peakRecent;
    return used + marginMB >= budget;
}

// LoadPeakUploadPoolsStay: one look (self-test). in.today = LoadPeakKeepsDecide's answer at this look; true = the upload pools are
// handed back now (never without in.today).
bool LoadPeakUploadStep(const LoadPeakUploadLook& in, LoadPeakUploadState* st)
{
    using V = LoadPeakUploadVerdict;
    if (in.key == 0 || !in.on) {
        *st = {};
        return in.today;
    }
    if (in.key == 2) return false;  // the measuring arm (lab): never at a load
    if (!in.budget) return in.today;  // budget unknown: today's rule (which then does nothing)
    if (!in.facts.loading) return false;  // the screen is over: kept as configured
    if (in.facts.screen != st->screen) {
        *st = {};
        st->screen = in.facts.screen;
    }
    const uint64_t reserve = in.reserve < 512 ? 512 : in.reserve > 8192 ? 8192 : in.reserve;
    const uint64_t late = in.late > 4096 ? 4096 : in.late;
    if (st->verdict == V::Undecided && in.budget < kUploadStayLeastMB) st->verdict = V::Small;
    switch (st->verdict) {
    case V::Small:
    case V::HandBack:
    case V::CalledOff:
        return in.today;
    case V::Late:
        return in.today && !in.facts.fading;
    case V::Keep:
        if (!in.today || in.facts.fading || in.used + late < in.budget) return false;
        st->verdict = V::Late;
        return true;
    case V::Today:
        if (st->back || !in.facts.travelSeen) {
            if (in.today) st->back = true;
            return in.today;
        }
        st->verdict = V::Undecided;  // a travel after all, and nothing handed back yet
        break;
    case V::Undecided:
        break;
    }
    if (in.facts.travelSeen) {
        if (in.facts.worldChanged) {  // the old world has gone: what is in use now, and what the new place brings, is what counts
            const bool room = in.used + reserve < in.budget;
            if (room || !in.facts.travelNow) {  // !travelNow: the last travel step is over, too late for a hand-back in it
                st->verdict = V::Keep;
                st->missed = !room;
                return false;
            }
            if (in.facts.sinceChange < kUploadStaySettleFrames) return false;  // the old world's memory may still be counted
            st->verdict = V::HandBack;
            return in.today;
        }
        if (in.facts.travelNow) return false;  // still on its way
        st->verdict = V::CalledOff;
        return in.today;
    }
    if (in.sinceMs < 500 || in.facts.frames < 6) return false;  // a travel's flag may still come up
    st->verdict = V::Today;
    st->back = in.today;
    return in.today;
}

namespace {
// The facts of a look at this moment (monitor thread)
void UploadLookFacts(LoadPeakUploadLook* in)
{
    in->facts = LoadScreenFactsNow();
    if (const uint64_t since = g_loadingSince.load(std::memory_order_relaxed)) {
        LARGE_INTEGER q, f;
        QueryPerformanceCounter(&q);
        QueryPerformanceFrequency(&f);
        const uint64_t now = static_cast<uint64_t>(q.QuadPart);
        in->sinceMs = now > since ? static_cast<uint32_t>((now - since) * 1000 / static_cast<uint64_t>(f.QuadPart)) : 0;
    }
}

// One look with the key on: the decision, its log line and the clean-up's gate (monitor thread)
bool UploadLook(const LoadPeakUploadLook& in, bool fast)
{
    using V = LoadPeakUploadVerdict;
    const auto ull = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    const LoadPeakUploadState was = g_upload;
    const bool back = LoadPeakUploadStep(in, &g_upload);
    g_upFadeStop.store(g_upload.verdict == V::Late, std::memory_order_relaxed);
    if (in.key == 1 && in.facts.loading && (g_upload.screen != was.screen || g_upload.verdict != was.verdict)) {
        const char* const does = back ? "handed back" : "kept for now, room left";
        switch (g_upload.verdict) {
        case V::Keep:
            ++g_upKept;
            if (g_upload.missed) {
                ++g_upMissed;
                Log("[loadkeeps] upload pools kept: the travel ended %u frames after the old world had gone, too early to hand them back "
                    "(%llu MB in use, budget %llu MB; screen %u, %u ms)",
                    in.facts.sinceChange, ull(in.used), ull(in.budget), in.facts.screen, in.sinceMs);
            } else
                Log("[loadkeeps] upload pools kept: the old world has gone, %llu MB in use + %llu < budget %llu MB (%u frames after, screen %u, "
                    "%u ms)",
                    ull(in.used), ull(in.reserve), ull(in.budget), in.facts.sinceChange, in.facts.screen, in.sinceMs);
            break;
        case V::HandBack:
            ++g_upBack;
            Log("[loadkeeps] upload pools: the old world has gone, %llu MB in use + %llu >= budget %llu MB: as LoadPeakKeepsBack alone (%s; %u "
                "frames after, screen %u, %u ms)",
                ull(in.used), ull(in.reserve), ull(in.budget), does, in.facts.sinceChange, in.facts.screen, in.sinceMs);
            break;
        case V::Late:
            ++g_upLate;
            Log("[loadkeeps] upload pools handed back late: %llu MB in use + %llu >= budget %llu MB (screen %u, %u ms)", ull(in.used),
                ull(in.late), ull(in.budget), in.facts.screen, in.sinceMs);
            break;
        case V::Small:
        case V::Today:
        case V::CalledOff:
            ++g_upToday;
            Log("[loadkeeps] upload pools: %s, as LoadPeakKeepsBack alone (%s; screen %u, %u ms)",
                g_upload.verdict == V::Small   ? "a small video memory budget"
                : g_upload.verdict == V::Today ? "no travel to another world"
                                               : "the travel ended in the same world",
                does, in.facts.screen, in.sinceMs);
            break;
        case V::Undecided:
            break;
        }
    }
    (void)fast;
    return back;
}

// A look between two monitor ticks, with the video memory of this moment; true = the monitor has something to hand back
bool UploadFastLook()
{
    LoadPeakUploadLook in = g_fast;  // key, on, reserve, late, budget of the last tick
    uint64_t used = 0;
    if (g_testVramOn) used = g_testVram;
    else if (!GameVramNow(&used)) return false;
    in.used = used >> 20;
    UploadLookFacts(&in);
    // the highest of the last minute, the last tick's own sample with it (g_lookPeak is from before that tick)
    in.today = LoadPeakKeepsDecide(in.on, HandBackScreen(), in.used, g_lookPeak > g_lookUsed ? g_lookPeak : g_lookUsed, in.budget, g_fastMargin);
    return UploadLook(in, true);
}
}  // namespace

// Monitor thread, right after LoadPeakKeepsTick (whose answer is `today`).
bool LoadPeakUploadHandBack(int key, bool on, int marginMB, int reserveMB, int lateMB, bool today)
{
    static int logged = 0;
    const int arm = on ? key : 0;
    // Switched on in the middle of a travel: what the game thread saw of this screen begins only now, so the change of worlds may be
    // missed. This one screen then follows the rule without the key, and its log line may name a wrong reason ("called off"). Known and
    // left so: the next screen is right.
    g_uploadStay.store(arm != 0, std::memory_order_relaxed);
    if (arm != logged) {
        logged = arm;
        if (arm == 1)
            Log("[loadkeeps] LoadPeakUploadPoolsStay on: in a load into another world UploadMemoryKeep's empty upload pools are handed back only "
                "if video memory is still short once the old world has gone (within %d MB of the budget), or if it reaches the budget later in "
                "the same screen; a budget under %llu MB: as LoadPeakKeepsBack alone",
                reserveMB, static_cast<unsigned long long>(kUploadStayLeastMB));
        else if (arm == 2) Log("[loadkeeps] LoadPeakUploadPoolsStay 2: UploadMemoryKeep's upload pools are never handed back at a load");
        else Log("[loadkeeps] LoadPeakUploadPoolsStay off: the upload pools go back with our other keeps again");
    }
    LoadPeakUploadLook in;
    in.key = key;
    in.on = on;
    in.today = today;
    in.used = g_lookUsed;
    in.budget = g_lookBudget;
    in.reserve = reserveMB > 0 ? static_cast<uint64_t>(reserveMB) : 0;
    in.late = lateMB > 0 ? static_cast<uint64_t>(lateMB) : 0;
    if (arm != 0) UploadLookFacts(&in);
    // Not with LoadPeakUploadPoolsStay: that key has its own moment. The tick that follows says the same, unless the use has changed since.
    g_early.store(on && key == 0 && (g_inScreen.load(std::memory_order_relaxed) & 2) && g_near.load(std::memory_order_relaxed), std::memory_order_release);
    g_fast = in;
    g_fastMargin = marginMB > 0 ? static_cast<uint64_t>(marginMB) : 0;
    const bool back = UploadLook(in, false);
    static ULONGLONG lastStats = 0;
    const uint64_t n = g_upKept + g_upBack + g_upLate + g_upToday;
    const ULONGLONG t = GetTickCount64();
    if (n != g_upLogged && !in.facts.loading && t - lastStats >= 60000) {
        lastStats = t;
        g_upLogged = n;
        Log("[loadkeeps] LoadPeakUploadPoolsStay so far: upload pools kept in %llu loads into another world (%llu of them handed back late, %llu "
            "too short to decide), %llu loads into another world and %llu other loading screens by LoadPeakKeepsBack's rule",
            static_cast<unsigned long long>(g_upKept), static_cast<unsigned long long>(g_upLate), static_cast<unsigned long long>(g_upMissed),
            static_cast<unsigned long long>(g_upBack), static_cast<unsigned long long>(g_upToday));
    }
    return back;
}

// Monitor thread: the wait between two ticks. LoadPeakUploadPoolsStay and LoadPeakHandBackInScreen off: one sleep.
// LoadPeakHandBackInScreen: when the last tick was near the budget and saw no loading screen, the wait ends as soon as one is up
// (the game thread ends it; looked at every 50 ms besides), so that the tick hands our other keeps back too (the upload pools need no
// tick: LoadPeakEarlyHandBack); while one is up it looks for its fade every 50 ms.
// LoadPeakUploadPoolsStay 1: short sleeps, and while a loading screen is undecided a look after each; returns early only when such
// a look hands the pools back, so that the tick does it now.
void LoadPeakUploadWait(uint32_t ms)
{
    const ULONGLONG end = GetTickCount64() + ms;
    const int inScreen = g_fast.on ? g_inScreen.load(std::memory_order_relaxed) : 0;
    const bool start = (inScreen & 2) && g_near.load(std::memory_order_relaxed) && g_lookLoading != 1;
    const HANDLE wake = start ? g_wake.load(std::memory_order_relaxed) : nullptr;
    const auto pause = [wake](DWORD slice) {
        if (wake) WaitForSingleObject(wake, slice);
        else Sleep(slice);
    };
    const bool end_ = (inScreen & 1) && g_lookLoading == 1;  // a screen is up: its fade is looked at within 50 ms
    for (;;) {
        const ULONGLONG now = GetTickCount64();
        if (now >= end) return;
        if (start && HandBackScreen() == 1) {  // the tick then takes the screen as seen: once per screen
            g_startLooks.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (end_) FadeLook();
        const DWORD left = static_cast<DWORD>(end - now);
        if (g_fast.key != 1 || !g_fast.on || !g_fast.budget) {
            if (!start && !end_) {
                Sleep(left);
                return;
            }
            pause(left < 50 ? left : 50);
            continue;
        }
        const LoadScreenFacts f = LoadScreenFactsNow();
        const LoadPeakUploadState was = g_upload;
        // nothing to decide while the old world is still there
        bool look = f.loading && (f.screen != was.screen || was.verdict == LoadPeakUploadVerdict::Undecided) && (!f.travelNow || f.worldChanged);
        if (look && UploadFastLook() && g_upload.verdict != LoadPeakUploadVerdict::Small &&  // Small: at the next tick, as without the key
            (g_upload.screen != was.screen || g_upload.verdict != was.verdict))
            return;
        const DWORD slice = look && f.worldChanged ? 20 : 50;
        pause(left < slice ? left : slice);
    }
}

void LoadPeakUploadTestLook(uint64_t budgetMB, uint64_t peakMB, uint64_t usedMB)
{
    g_lookBudget = budgetMB;
    g_lookPeak = peakMB;
    g_lookUsed = usedMB;
}

void LoadPeakTestNear(bool near_, int lookLoading)
{
    g_near.store(near_, std::memory_order_relaxed);
    g_lookLoading = lookLoading;
}

void LoadPeakUploadTestVram(bool on, uint64_t usedMB)
{
    g_testVramOn = on;
    g_testVram = usedMB << 20;
}

// Monitor thread, once a second. True: our video-memory keeps are given back now (and without the upload release ramp).
bool LoadPeakKeepsTick(bool on, int marginMB)
{
    uint64_t usedB = 0, budgetB = 0;
    const bool known = LatestGameVram(&usedB, &budgetB);
    const uint64_t used = usedB >> 20, budgetNow = budgetB >> 20;
    uint64_t peak = 0;
    for (const uint64_t v : g_ring) peak = v > peak ? v : peak;  // the last 60 s, before this second
    if (known) {
        g_ring[g_ringAt] = used;
        g_ringAt = (g_ringAt + 1) % kRing;
        if (budgetNow) {
            g_budgets[g_budgetAt] = static_cast<uint32_t>(budgetNow);
            g_budgetAt = (g_budgetAt + 1) % kBudgetWindow;
            if (budgetNow > g_sessionMaxBudget) g_sessionMaxBudget = budgetNow;
        }
    }
    uint64_t windowMin = 0;
    for (const uint32_t b : g_budgets)
        if (b && (!windowMin || b < windowMin)) windowMin = b;
    const uint64_t budget = windowMin ? LoadPeakBudgetFloor(windowMin, g_sessionMaxBudget) : 0;
    const int margin = marginMB < 512 ? 512 : marginMB > 8192 ? 8192 : marginMB;
    if (on) FadeLook();
    const int loading = g_loadingNow.load(std::memory_order_relaxed);  // the other keeps go on to the state's end; the upload pools see HandBackScreen
    g_lookLoading = loading;
    g_lookUsed = known ? used : 0;
    g_lookBudget = known ? budget : 0;
    g_lookPeak = peak;
    if (on && !g_onLogged) {
        g_onLogged = true;
        Log("[loadkeeps] LoadPeakKeepsBack on: behind a loading screen, with the game's video memory within %d MB of its budget, our "
            "keeps (UploadMemoryKeep, GpuPoolKeepMB, GpuPoolSpareAhead) are given back until the screen ends",
            margin);
    }
    if (!on) g_onLogged = false;  // off -> on logs again (review S3-2)
    // the loading state is unknown for a while with the key on: say why once
    if (on && loading < 0) {
        if (++g_unknownSeconds == 30 && !g_unknownLogged) {
            g_unknownLogged = true;
            Log("[loadkeeps] no loading-screen state after 30 s (NpcCreationPacing's frame hook not installed, or the freeze state not "
                "found): LoadPeakKeepsBack and RtSceneBufferGrowToPeak do nothing");
        }
    } else g_unknownSeconds = 0;
    if (known && budget && budget != g_loggedBudget &&
        (!g_loggedBudget || (budget > g_loggedBudget ? budget - g_loggedBudget : g_loggedBudget - budget) * 20 >= g_loggedBudget)) {
        if (on)
            Log("[loadkeeps] budget used: %llu MB (lowest of the last 10 min %llu MB, highest of the session %llu MB, floor 70 %%)",
                static_cast<unsigned long long>(budget), static_cast<unsigned long long>(windowMin),
                static_cast<unsigned long long>(g_sessionMaxBudget));
        g_loggedBudget = budget;
    }
    g_near.store(known && LoadPeakKeepsDecide(true, 1, used, peak, budget, static_cast<uint64_t>(margin)), std::memory_order_relaxed);
    const bool next = known && LoadPeakKeepsDecide(on, loading, used, peak, budget, static_cast<uint64_t>(margin));
    if (on && known && loading == 1 && !next && !g_active) ++g_skipped;  // a loading-screen second with room
    if (next != g_active) {
        const ULONGLONG now = GetTickCount64();
        if (next) {
            g_since = now;
            g_usedAtStart = used;
            ++g_episodes;
            Log("[loadkeeps] loading screen near the budget (video memory %llu MB now, %llu MB at most in the last minute, budget %llu MB): "
                "our keeps given back (%llu)",
                static_cast<unsigned long long>(used), static_cast<unsigned long long>(peak), static_cast<unsigned long long>(budget),
                static_cast<unsigned long long>(g_episodes));
        } else if (!on) {
            Log("[loadkeeps] LoadPeakKeepsBack switched off during a loading screen: our keeps as configured again");
        } else {
            Log("[loadkeeps] loading screen over after %.1f s (video memory %llu MB, was %llu MB): our keeps as configured again",
                (now - g_since) / 1000.0, static_cast<unsigned long long>(used), static_cast<unsigned long long>(g_usedAtStart));
        }
        g_active = next;
    }
    static uint64_t fadeEndsLogged = 0, startsLogged = 0;
    const uint64_t fadeEnds = g_fadeEnds.load(std::memory_order_relaxed), starts = g_startLooks.load(std::memory_order_relaxed);
    static ULONGLONG lastInScreen = 0;
    if ((fadeEnds != fadeEndsLogged || starts != startsLogged) && loading != 1 && GetTickCount64() - lastInScreen >= 60000) {
        lastInScreen = GetTickCount64();
        fadeEndsLogged = fadeEnds;
        startsLogged = starts;
        Log("[loadkeeps] LoadPeakHandBackInScreen so far: %llu loading screens near the budget looked at as they came up, %llu seen to their fade",
            static_cast<unsigned long long>(starts), static_cast<unsigned long long>(fadeEnds));
    }
    // stats (review S3-1): loading-screen seconds left alone, once a minute when they changed
    const ULONGLONG t = GetTickCount64();
    if (on && g_skipped != g_skippedLogged && t - g_lastStats >= 60000) {
        g_lastStats = t;
        Log("[loadkeeps] %llu loading screens acted on so far; %llu loading-screen seconds with room left alone",
            static_cast<unsigned long long>(g_episodes), static_cast<unsigned long long>(g_skipped));
        g_skippedLogged = g_skipped;
    }
    return g_active;
}

}  // namespace opf
