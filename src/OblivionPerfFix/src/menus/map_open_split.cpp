// MapOpenSplit (mapopensplit 2026-12-14; S-051 map open; decision D5 of 2026-12-14: one extra frame that looks like stock
// frame A: the world, the HUD gone; never a blank, half-built or partly drawn page). Design: mapsplit section 8 (revision
// 2, mapsplit2), measured by mapsplitprobe.
//
// What the game does (build 19115871 addresses in the comments; our probe of the map open): opening the map is ONE command
// of the old engine's pairing queue to the game thread (the handler-call command, Execute exe+0x4590DA0, [cmd+18h] = the
// map open handler exe+0x4734F00). The handler sets the player menu page (3 or 4), calls the player menu shell's show
// exe+0x470F320, which makes the menu (CommonUI push exe+0x4718C00, 31-34 ms at 112 markers) and then, at exe+0x470F4B8,
// pushes the shown widget's UI context exe+0x45B46C0 (its providers' activation attaches the map markers: 7.7-9.3 ms with
// kept icons, 31-34 ms first after a load); then the handler sets menu mode (HUD view model SetIsMenuMode exe+0x4930840,
// reticle view model SetIsMenuMode exe+0x4970500, called from exe+0x48CE8E0) and the player menu view model's visibility
// (exe+0x4938180). In the frame that made the menu the shell's open fades (CanvasFadeInOut, HeaderFooterFadeInOut) and the
// primary layout's blur are evaluated at t = 0 (UE 5.3 UMGSequencePlayer: the start frame is flushed before the paint), so
// that frame shows the world without the HUD and no page (M-S2: bound widgets at opacity 0.000); the page appears the
// frame after, with its fades advanced by the whole first frame.
//
// The split (when it removes a red frame; lab 2 / 3 regardless): the push at exe+0x470F4B8 is held (its two arguments
// copied, the call returns at once; nothing reads its result), the handler runs on (menu mode and visibility now come
// before the push: the reorder, checked below), and when the open command's Execute returns, the game thread's main
// pairing run ends at that command boundary exactly as NpcCreationPacing ends it for its own deferrals (run flag cleared,
// its "deferred now": the step adds the command's size as always, RunSession returns as after an end command, no
// semaphore count is taken for the next command; pacing's S / E accounting owes the OT frame's end, and the next frame's
// run continues until it is paid). Frame 1 then runs as stock A: world, Slate, paint (HUD gone, page at opacity 0).
// At the start of the next engine tick (NpcCreationPacing's frame-rate cap hook, before the cap's wait, i.e. after frame 1
// is handed to the renderer and before frame 2's message pump, pad poll, Slate input and world tick) the held push runs
// with the same arguments, inside MapPopupSpread's pairing scope as it would inside the command; then frame 2's main run
// starts with the held queue in stock order. In frame 2's Slate tick the shell's fades and the layout's blur take the
// engine's own "blocked" path (UE 5.3 UUMGSequencePlayer::Tick: BlockedDeltaTimeCompensation += DeltaTime; return), so the
// page (now with its markers) is painted transparent once more; frame 3's stock tick adds the carried time (the fades
// stand at the time since the open, as stock's first map frame). Frames: 1 = stock A, 2 = stock A again, 3 = stock A+1.
// Earlier replay points ("flush before observe", whichever comes first): any other push (exe+0x45B46C0 from anywhere else
// on the game thread), any context pop (exe+0x45B8950), any other pairing session run on the game thread (a level flow),
// the next frame's main run (fallback). A replay before frame 2's Slate tick from inside frame 1 holds no fade (the page
// is still at its t = 0 in frame 1). The shell or the subsystem gone at the replay (world teardown) = the push is dropped
// with a log line (stock would have pushed and popped it with the menu).
//
// The reorder (design 8.3): the three setters are compare-and-set on one byte each and broadcast two field changes; no
// provider of the pushed context is their receiver and the push's call tree does not call them (offline read). Run-time
// check: their entry detours record the view models the open command set and the values; a call during the replay with
// another value on one of those view models means the reorder was observable: the setters then run again with the
// values the open command set (stock's end state: in stock they run after the push), one log line, and the key disarms
// itself until it is switched again.
//
// Arm rule (mode 1; namespace rule holds the limits and their data): t1 = the frame's time at the decision; predicted
// frame 1 = t1 + r1 (rest of an open frame without the push), stock frame = t1 + p + icons + tail + r1, frame 2 = p + icons +
// tail + b2 (a menu frame's base); p = the largest of the last four pushes of the kind without their icon build (seeds 0.2 /
// 9 ms), r1 / tail / b2 = medians of the last kept opens (seeds 11 / 1 / 14 ms). Mode 1 splits if the stock frame plus the
// 7 ms its present step adds after the draw (rule::kPresentAfterUs, mapgap 2026-12-17) would be >= 28 ms and the split either leaves both frames < 28 - MapOpenSplitMarginMs, or, with AMD's frame generation on
// (FrameGenState() == 0), makes frame 1 >= 4 ms shorter than the unsplit frame, with frame 1 <= 44 and frame 2 <= 44 ms. With
// frame generation off (1), another maker's perhaps on (2) or the state not seen (-1) only the first case counts: there each long
// frame is a gap of its own (a wider rule for "off" was tried and took nothing away: mapmargin, 18 of 18 splits still red). Frame 2 includes the menu character's refresh that MenuPreviewRefreshLater
// moves behind frame 1 (the largest of the last four). The first open after a
// loading screen is split only with its markers ready (MapIconsReady, map_spread.cpp: MapIconAhead's spares of this world and
// controller, one fewer than the last world map list needed or more; MapOpenSplitIcons, MapIconKeep and MapIconAhead on), under
// the same rule with samples of its own; else as stock, with the reason in the log. With MapIconAhead bit 2 (mapsplitfirst L1) the
// test is the shown page's: the map page's switcher is read at the decision (ShownMap: the shell's MapQuestMenu page, its WorldMapPage and
// LocalMapPage map widgets; not readable or not the known parts = the world list as before); on the local page the need is the local
// list's and frame 2's icons are predicted from that count (0.1 ms each, 0.4 for a missing one), not from the first opens' samples,
// which such an open does not feed either. With bit 4 (C2) up to four spares may be missing (0.4 ms each in the prediction). Two refusals in a row by the prediction drop the split's own samples (they would never be
// measured again otherwise). Every refused open logs its reason.
// Input guard (mode 1): at most one key, mouse button or pad button held at the decision (GetAsyncKeyState, XInputGetState
// of an XInput DLL the game has loaded; read only). Identity: the held widget's class is WBP_ModernMenu_Player_C and the
// fingerprints of it, of its MapQuestMenu page and of the map behind that (both map pages, their map widgets, the marker class)
// are on the allow-list (mode 1: the stock set of build 19115871); any mismatch = stock open + a log line. The fingerprint is
// sizes, property layouts and bytecode lengths. NOT seen: what a mod changes in data only (the widget tree's layout, the curves
// of the fades). Reading a fade's first key means walking the movie scene's tracks, sections and channels by layout, more code
// and more build risk than the rest of the check; what it would prevent is one frame (the second) of a map without markers when a
// mod makes the menu's fade start opaque.
//
// [Fixes] MapOpenSplit: 0 off (public default), 1 on, lab 2 = split every eligible open (no prediction, no input guard,
// any fingerprint, logged), lab 3 = verify (every other open split, the other stock, one line per open with the times,
// the three menu-state bytes at the push's entry and exit, the players held). Start-up install when != 0 (needs
// NpcCreationPacing), then live. MapOpenSplitMarginMs (2, 0-10). The public build reads 2 and 3 as 1.
// Credit: the blocked-tick path is Epic's own (UE 5.3 UMG, UUMGSequencePlayer::Tick); UE 5.4-5.7 keep it.
#include "common.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <intrin.h>

namespace opf {
bool NpcPacingEndRunAfter(void* cmd);     // npc_pacing.cpp: ends FrameRun's main run at this command's boundary
bool NpcPacingMayEndRunAfter(void* cmd);  // ... the same test without ending
bool NpcPacingInMainRun();
uint64_t NpcPacingNowUs();

namespace {

// ---- patterns (build 19115871 addresses in the comments) ----
// Handler-call command Execute (exe+0x4590DA0, vtable exe+0x8613400 slot +8): skips a cancelled command, else calls [cmd+18h]
constexpr char kExec[] = "40 53 48 83 EC 20 48 8B D9 48 8B 49 10 48 85 C9 74 06 80 79 12 00 75 03 FF 53 18";
constexpr uint32_t kCmdHandler = 0x18;
// The map open handler's tail (exe+0x4734FEB): [mgr+0E2h] = 1; page 3 (the page-4 branch above it ends the same way);
// SetCurrentPage; "already shown?"; show(mgr, 1, name) exe+0x4735022; menu mode(mgr, 1) exe+0x473502C; visibility(vm, 1)
// exe+0x473503F; return
constexpr char kHandlerTail[] =
    "C6 83 E2 00 00 00 01 E8 ?? ?? ?? ?? B2 03 48 8B C8 E8 ?? ?? ?? ?? 48 8D 4D 20 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? "
    "84 C0 75 2E 4C 8D 05 ?? ?? ?? ?? B2 01 48 8B CB E8 ?? ?? ?? ?? B2 01 48 8B CB E8 ?? ?? ?? ?? 48 8D 4D 20 E8 ?? ?? ?? ?? "
    "B2 01 48 8B C8 E8 ?? ?? ?? ?? 48 8B 5C 24 40 48 83 C4 30 5D C3";
constexpr size_t kTailShowCall = 0x37, kTailMenuModeCall = 0x41, kTailVisCall = 0x54;
// The handler's entry (exe+0x4734F00): mov [rsp+8],rbx; push rbp; mov rbp,rsp; sub rsp,30h; call GetMenuManager
constexpr char kHandlerHead[] = "48 89 5C 24 08 55 48 8B EC 48 83 EC 30 E8";
// Inside the shell show (a template instance; the map handler's target exe+0x470F320): the context push's call
// exe+0x470F4B8 and the function's end; within kShowSpan of its start
constexpr char kSiteTail[] = "48 8D 54 24 30 48 89 7C 24 38 48 8B CE E8 ?? ?? ?? ?? 48 8B 5C 24 68 48 83 C4 40 5F 5E 5D C3";
constexpr size_t kSiteCall = 13;
// ... and its hide branch: the pop's call exe+0x470F517
constexpr char kPopTail[] = "48 8B D0 48 8B CB E8 ?? ?? ?? ?? 48 8B 5C 24 68 48 83 C4 40 5F 5E 5D C3";
constexpr size_t kPopCall = 6, kShowSpan = 0x260;
// The push exe+0x45B46C0: push rbp; push r13; push r14; mov rbp,rsp; sub rsp,60h; mov rax,[rdx]; ...
constexpr char kPush[] = "40 55 41 55 41 56 48 8B EC 48 83 EC 60 48 8B 02 4C 8B F2 4C 8B E9 48 85 C0 0F 84";
constexpr size_t kPushSteal = 6;
// The pop exe+0x45B8950
constexpr char kPop[] =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 44 8B 49 58 45 33 C0 48 8B F2 48 8B D9";
constexpr size_t kPopSteal = 5;
// Menu mode exe+0x48CE8E0: ...; call HUD VM SetIsMenuMode (+0x32); ...; call reticle VM SetIsMenuMode (+0x5C)
constexpr char kMenuMode[] =
    "48 89 5C 24 08 57 48 83 EC 20 0F B6 FA 4C 8D 05 ?? ?? ?? ?? 48 8D 54 24 40 48 8B D9 E8 ?? ?? ?? ?? 48 8D 4C 24 40 "
    "E8 ?? ?? ?? ?? 40 0F B6 D7 48 8B C8 E8 ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 48 8B CB 48 8D 54 24 48 E8 ?? ?? ?? ?? "
    "48 8D 4C 24 48 E8 ?? ?? ?? ?? 40 0F B6 D7 48 8B C8 E8";
constexpr size_t kMenuModeHud = 0x32, kMenuModeRet = 0x5C;
// A view-model bool setter (compare-and-set): sub rsp,38h; cmp byte [rcx+off32],dl; je ret
constexpr char kSetter[] = "48 83 EC 38 38 91 ?? ?? 00 00 74 61";
constexpr size_t kSetterOff = 6, kSetterSteal = 10;
// UUMGSequencePlayer::Tick exe+0x2B559E0 (UE 5.3 UMGSequencePlayer.cpp 84): IsEvaluating ? compensation += dt : ...;
// bIsStopping (bit 0) / bIsBeginningPlay (bit 1) test; compensation added; PlayerStatus == Playing (1)
constexpr char kTick[] =
    "40 56 48 83 EC 40 48 8B F1 0F 29 74 24 20 48 83 C1 28 0F 28 F1 E8 ?? ?? ?? ?? 84 C0 74 1B F3 0F 58 B6 ?? ?? 00 00 "
    "F3 0F 11 B6 ?? ?? 00 00 0F 28 74 24 20 48 83 C4 40 5E C3 0F B6 86 ?? ?? 00 00 A8 01 0F 85 ?? ?? ?? ?? A8 02 0F 85 "
    "?? ?? ?? ?? F3 0F 58 B6 ?? ?? 00 00 4C 89 74 24 30 45 33 F6 83 BE ?? ?? 00 00 01";
constexpr size_t kTickComp1 = 0x22, kTickComp2 = 0x2A, kTickFlags = 0x3C, kTickComp3 = 0x54, kTickStatus = 0x62, kTickSteal = 6;
constexpr uint8_t kStopping = 1, kBeginning = 2;
constexpr int32_t kPlaying = 1;

// UE 5.3 layouts: UObjectBase InternalIndex +0x0C, ClassPrivate +0x10, NamePrivate +0x18, OuterPrivate +0x20; UStruct
// SuperStruct +0x40, Children +0x48, ChildProperties +0x50, PropertiesSize +0x58, Script +0x60; UField Next +0x28; FField
// ClassPrivate +0x08, Next +0x18, NamePrivate +0x20; FProperty ArrayDim +0x30, ElementSize +0x34, PropertyFlags +0x38,
// Offset +0x44; FFieldClass CastFlags +0x10; GUObjectArray chunks +0x10, NumElements +0x24, FUObjectItem 24 bytes
// {Object, Flags, ClusterRootIndex, SerialNumber}. The same offsets MapPageAhead / FurnitureStandUpFix use.
constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kStructChildren = 0x48, kStructProps = 0x50, kStructSize = 0x58, kStructScript = 0x60;
constexpr size_t kFieldNextObj = 0x28, kFieldClass = 0x08, kFieldNext = 0x18, kFieldName = 0x20;
constexpr size_t kPropArrayDim = 0x30, kPropElemSize = 0x34, kPropFlags = 0x38, kPropOffset = 0x44, kFieldClassCast = 0x10;
constexpr size_t kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kItemSerial = 16;
constexpr uint32_t kChunkItems = 64 * 1024;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // Garbage, Unreachable, PendingKill

// The class fingerprints {shell, page, map parts} of the stock game mode 1 may split for (UI-mod guard; modes 2 / 3 log both at every
// open). Evidence for the stock pair (2026-12-15, mapzero2): the same pair in all 110 logged opens of three sessions; 8 split
// against 7 stock opens with the icons moved, page switches and the local page: only the one known harmless cache flag differs. The map
// parts' print: mapplay's probe session (three opens, the same each time).
struct PrintPair {
    uint64_t shell, page, map;
};
constexpr PrintPair kPrints[] = {{0xBCD7EB0EA821AFAAull, 0x26D669899689B9B5ull, 0x572FA6C1F9D8EB5Bull}};  // build 19115871, no mod

// The arm rule's limits, in microseconds (S-051; measured at 4K with frame generation and a 60 cap, 2026-12-15).
namespace rule {
// A present gap of 28 ms is seen as a sudden drop (the project's yardstick). With the open frame up to 28 ms long no gap reached
// it, whatever frame the presenter was in (mapphase: 0 of 64 at 28 ms, 2 at 30, 9 at 32, 19 at 40, 38 at 52).
constexpr uint64_t kRedUs = 28000;
// The two wide limits hold only while AMD's frame generation presents (its queue covers a few ms); in every other case each long
// frame is its own gap: both frames under kRedUs. (With it off, splits that only made the longest frame >= 8 ms shorter, at most
// 33 ms, were red in 18 of 18 opens, worst gap 44.2 ms; unsplit 9 of 9, worst 39.9: no gain. mapmargin, 2026-12-15.)
// Frame 1 may be longer than that when the open would be far longer unsplit: of 5 split opens at 42-45 ms 2 had a red gap, and the
// same opens unsplit are >= 52 ms, red in 38 of 64 (mapplayrev, 2026-12-15; 20 of 64 at 44).
constexpr uint64_t kF1MaxUs = 44000;
// Frame 2 (the held work + the next frame): no gap before its image above 23.5 ms in 101 split opens on the world page whose frame 2
// took up to 36 ms (mapplay p1 + p4); the presenter's queue has caught up by then. 40-44 ms: 1 of 13 red (29.7 ms), over 44 ms 2 of 2
// (29.2, 45.0), while the same opens unsplit show 32.5-42.6 ms (review mapfirstrev). 40 refused 11 such opens of mapall's 86, 44 none of them.
constexpr uint64_t kF2MaxUs = 44000;
// ... and frame 1, the one whose gap is seen, must get at least this much shorter than the unsplit frame: a little over the prediction's
// usual error. Frame 2 is not compared: first it was (the longer of both, 8 ms), and all 9 opens that refused in mapplay's session p4
// were refused for frame 2's 28-39 ms, with frame 1 10-16 ms shorter; 8 of them were red.
constexpr uint64_t kGainUs = 4000;
// The open's present step is its game-thread busy time plus what comes after the draw call (render thread, GPU, frame generation)
// less where the last present fell: step - busy 5.8 ms on average (3.4-8.7) over 16 first opens with frame generation on, and step
// = 15.7 + 0.52 x busy (mapgap, 2026-12-17: an open of 21 ms busy showed a 26.3-29.4 ms step). So an open is "short enough unsplit"
// only when its predicted busy time plus this is under kRedUs (busy under 21 ms), not when the busy time alone is (spareup).
constexpr uint64_t kPresentAfterUs = 7000;
constexpr int kForgetAfter = 2;  // refusals in a row that drop the split's samples
}  // namespace rule

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using ExecFn = uint64_t (*)(void* cmd);
using PushFn = uint64_t (*)(void* sub, const uint64_t* ti);
using PopFn = uint64_t (*)(void* sub, void* arg);
using SetFn = uint64_t (*)(uint8_t* vm, uint8_t value);
using TickFn = void (*)(uint8_t* player, float dt);
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, void*);

struct Weak {
    void* obj = nullptr;
    int32_t index = -1, serial = 0;
};

enum Point { kAtEdge, kAtFrameStart, kAtPush, kAtPop, kAtSession, kAtNoEnd, kNumPoints };
const char* const kPointName[kNumPoints] = {"frame edge", "frame start", "another push", "a pop", "another session", "no session end"};
enum Setter { kHud, kReticle, kVis, kNumSetters };
const char* const kSetterName[kNumSetters] = {"HUD IsMenuMode", "reticle IsMenuMode", "menu visibility"};

// refusal reasons (one log line per reason per session)
enum Why {
    kWhyOff, kWhyDisarmed, kWhyNoWidget, kWhyClass, kWhyPrint, kWhyClock, kWhyInput, kWhyShort, kWhyWeak, kWhyAlternate,
    kWhyNotMain, kWhyNames, kWhyAfterLoad, kWhyStrict, kWhyF1, kWhyF2, kWhyGain, kNumWhy
};
const char* const kWhyText[kNumWhy] = {
    "off", "disarmed (menu-mode state written during an earlier held marker attach)", "no widget", "not the stock player menu shell class",
    "the menu shell, the map page or its map is not the stock game's (a UI mod or another game version)", "no frame clock", "a key or button is held",
    "the open is short enough unsplit (predicted under 21 ms: 28 less the 7 ms its present step adds)", "no weak reference to the shell or the subsystem", "verify: stock open (every other)",
    "the open command is not the main run's (a drain or another session)", "class names not known yet",
    "the first open after a loading screen, and its markers are not ready",
    "a split frame would still be too long without AMD's frame generation (both under 28 ms)",
    "the split's first frame would be over 44 ms", "the split's second frame would be over 44 ms",
    "the split would not make the first frame 4 ms shorter"};

struct Ring {
    uint32_t v[8] = {};
    int n = 0, at = 0;
    void Add(uint64_t x)
    {
        v[at] = static_cast<uint32_t>(std::min<uint64_t>(x, 1000000));
        at = (at + 1) % 8;
        n = std::min(n + 1, 8);
    }
    // q = 50 median, 75 upper quartile; of the last `last` samples (<= 8)
    uint64_t Pick(int q, uint64_t seed, int last = 8) const
    {
        const int k = std::min(n, last);
        if (k == 0) return seed;
        uint32_t s[8];
        for (int i = 0; i < k; ++i) s[i] = v[(at - 1 - i + 8) % 8];
        std::sort(s, s + k);
        return s[std::min(k - 1, (k * q) / 100)];
    }
    // the same, but the smallest while there are only one or two: one bad open must not decide the next ones (the first opens after a
    // loading screen are few)
    uint64_t PickFew(int q, uint64_t seed, int last = 8) const
    {
        return n == 2 ? std::min(v[(at + 7) % 8], v[(at + 6) % 8]) : Pick(q, seed, last);
    }
};

struct Sites {
    uint8_t* exec = nullptr;
    void** execSlot = nullptr;
    uint8_t* handler = nullptr;
    uint8_t* show = nullptr;
    uint8_t* siteCall = nullptr;
    uint8_t* siteRet = nullptr;
    uint8_t* push = nullptr;
    uint8_t* pop = nullptr;
    uint8_t* menuMode = nullptr;
    uint8_t* set[kNumSetters] = {};
    uint32_t setOff[kNumSetters] = {};
    uint8_t* tick = nullptr;
    uint32_t tickComp = 0, tickFlags = 0, tickStatus = 0;
};

struct OpenRec {  // the open being measured (game thread)
    int stage = 0;  // 1 = measured (frames 1-4 by their tick count since the open's; lab verify: the state snapshots after)
    bool split = false, afterLoad = false;
    uint64_t t1 = 0, markUs = 0, p = 0, f1 = 0;
    uint64_t busy[5] = {};  // busy time of the frames 1-4 (split: 1 = the open frame; stock: 1 = A)
    uint64_t predF1 = 0, predF2 = 0, predF3 = 0, predF4 = 0, predStock = 0;
    Weak wShell;            // the shell (lab verify: every open, for the state snapshots)
    int snaps = 0;          // lab verify: snapshots taken (1 = at the frame matching stock A+5, 2 = 2 s after the open)
    int point = -1, held = 0;
    float carried = 0;
    uint8_t bytesIn[kNumSetters] = {}, bytesOut[kNumSetters] = {};
    bool bytesKnown = false;
    uint64_t shellPrint = 0, pagePrint = 0, mapPrint = 0;
    int fg = -1;            // FrameGenState() at the decision: 0 = AMD's frame generation on, 1 = off, 2 = another maker's may be on, -1 = not seen
    bool carry = false;                  // MapOpenSplitIcons was on at the hold
    MapIconWork iconsF1, iconsReplay;    // map icons built in frame 1 (from the open command on) / in the replay
    MapIconWork atF2, iconsF2;           // MapPopupSpread's counts when frame 1 (and the replay) was done / what frame 2 itself built: the
                                         // game sends the list again there, and one that differs makes every marker new
    MapIconWork iconsPush;               // stock: icons built inside the push call (part of p)
    MapIconWork afterPush;               // stock: MapPopupSpread's counts when the push returned
    int why = 0;                         // the refusal (kWhyOff = split or key off)
    const char* notReady = nullptr;      // afterLoad: why the markers are not ready (nullptr = ready); see Ready()
    int need = 0, have = 0, left = 0;    // afterLoad: markers the last list of the shown map needed, spares at the decision and after the replay
    int shown = -1;                      // afterLoad: the map page shown at the decision (0 world, 1 local, -1 not known); see ShownMap
    bool local = false;                  // afterLoad: need is the local list's (MapIconAhead bit 2)
    bool localBuilt = false;             // afterLoad, local: the local list was built in this open before the decision (its spares: used)
    int used = 0;                        // afterLoad, local: spares handed out since the open command began, counted as had
    uint64_t world0 = 0;                 // afterLoad: MapSpreadListsBuilt(0) at the decision (the page check, see Measure)
    uint64_t owed0 = 0;                  // afterLoad: MapHiddenListOwedBuilt() at the decision (review revL2 S2-1: a missed prediction)
    uint64_t movedUs = 0;                // the menu character's refresh that ran right before the replay (in replayUs)
    uint64_t picturesUs = 0;             // MapLocalCaptureInsideLater's pair, the same way
    uint64_t replayUs = 0;               // the whole replay (push, icons): it runs before the cap's wait, so in no frame's busy time
    MapIconCarry wait;                   // the lists that waited: readers let through, forced early builds
};

struct State {
    bool installed = false, searched = false;
    Sites s;
    ExecFn origExec = nullptr;
    PushFn push = nullptr;  // trampolines (the game's code past our entry jumps)
    PopFn pop = nullptr;
    SetFn set[kNumSetters] = {};
    TickFn tick = nullptr;
    uint8_t* mem = nullptr;
    FNameFn fname = nullptr;
    uint8_t* objArray = nullptr;
    NameId nShell, nLayout, nPage, nBlur, nAnim, nTree, nRoot, nSlots, nContent, nWorld, nLocal, nMap;
    // game thread
    bool inOpen = false;        // inside the map open command's Execute
    void* openCmd = nullptr;    // ... that command
    bool openTried = false;     // this command's push was decided
    bool heldHere = false;      // this command's push is held
    bool held = false;          // a push is held
    bool inReplay = false;
    bool disarmed = false;
    void* heldSub = nullptr;
    uint64_t heldTi[2] = {};
    Weak wSub, wShell;
    uint8_t* vm[kNumSetters] = {};  // the view models the last open command set, and the values
    uint8_t val[kNumSetters] = {};
    int mismatch = 0;
    uint64_t edges = 1;             // engine ticks seen (MapOpenSplitFrameEdge: the frame-rate cap hook, every tick)
    uint64_t fadeFrame = 0;         // the tick whose Slate tick holds the shell's fades (0 = none)
    void* fadeShell = nullptr;
    int fadeHeld = 0;
    float fadeCarried = 0;
    bool afterLoad = true;          // no open since the last loading screen (the session's first open too)
    uint64_t opens = 0;
    const uint8_t* printCls[8] = {};
    uint64_t printVal[8] = {};
    int printN = 0;
    int32_t pageOff = -2;           // the shell's MapQuestMenu property offset (-2 = not looked up, -1 = not found)
    const uint8_t* pageOffCls = nullptr;
    Ring pKept, pLoad, rSplit, rStock, b2;
    Ring s1, s2, s3, f3, f4;        // stock A+1 / A+2 / A+3 busy; split frames 3 / 4 busy (review S2-2)
    Ring moved;                     // MenuPreviewRefreshLater / MapLocalCaptureInsideLater: what ran right before the replay (0 = none)
    Ring icons;                     // MapOpenSplitIcons: an open's icon build (split: in the replay)
    Ring rLoad, b2Load, iconsLoad;  // the same three of the split first opens after a loading screen with their markers ready
    int testFg = -2;                // self-test: FrameGenState() (-2 = the real one)
    int refused = 0, refusedLoad = 0;  // opens in a row refused by the prediction (kept ones / first ones after a load)
    int testReady = -1, testNeed = 0, testHave = 0;  // self-test: MapIconsReady() (-1 = the real one; 0 no, 1 yes)
    int testShown = -2;             // self-test: ShownMap() (-2 = read it)
    bool localOff = false;          // a page read as local met a world map list in its open: the world test for the rest of the session
    uint64_t local0 = 0, handed0 = 0;  // MapSpreadListsBuilt(1) and MapSpreadSparesHanded() when the open command began
    bool testLocal = false;         // self-test: with testReady >= 0, the need is the local list's
    bool carrySeen = false;         // the key as the rings were filled
    MapIconWork work0;              // MapPopupSpread's counts when the open command began
    bool edgePending = false;       // the cap hook's bookkeeping ran, its replay point not yet (a lab end slot between)
    const uint8_t* blurCls = nullptr;   // the layout class whose BlurFadeInOut offset is cached (review S3-3)
    int32_t blurOff = -1;
    const uint8_t* animCls = nullptr;   // the sequence player class whose Animation offset is cached
    int32_t animOff = -1;
    uint32_t xConnected = 0;        // XInput slots that answered at the last poll (review S3-4)
    uint64_t xProbeUs = 0;          // last poll of the other slots
    OpenRec rec;
    // test seams
    bool testAnyCaller = false;
    int testIdentity = -1;          // -1 real; 0 fail; 1 pass (class, prints, weak references)
    int testInput = -1;             // -1 real; else keys held
    int (*testFrameClock)(uint64_t* elapsed) = nullptr;
};
State g;
std::atomic<int> g_mode{0}, g_marginUs{2000}, g_icons{0};
std::atomic<uint64_t> st_iconsF1{0}, st_iconsReplay{0}, st_iconsEarly{0}, st_iconsPassed{0}, st_iconsGone{0};  // per split open, summed
std::atomic<uint64_t> st_splits{0}, st_stock{0}, st_replays[kNumPoints]{}, st_drops{0}, st_mismatch{0}, st_fadeHeld{0},
    st_noEnd{0};

bool Fail(const char* why)
{
    Log("[mapsplit] %s: MapOpenSplit not installed", why);
    return false;
}

template <class T> bool Rd(const void* p, T* v)
{
    if (!p) return false;
    __try {
        memcpy(v, p, sizeof(T));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
const uint8_t* Ptr(const void* p, size_t off)
{
    const uint8_t* v = nullptr;
    return p && Rd(static_cast<const uint8_t*>(p) + off, &v) ? v : nullptr;
}
NameId NameAt(const uint8_t* p)
{
    NameId n;
    if (p) Rd(p, &n);
    return n;
}
NameId Lookup(const wchar_t* text)
{
    NameId n;
    if (g.fname) g.fname(&n, text, 0);  // FNAME_Find: none until the name exists
    return n;
}

uint64_t Now() { return NpcPacingNowUs(); }
uint64_t FrameNo() { return g.edges; }  // own count: FrameRun (pacing's frame) does not run on ticks without a world tick
bool Gt() { return NpcPacingOnGameThread(); }
int Mode()
{
    const int m = g_mode.load(std::memory_order_relaxed);
    return m ? 1 : 0;
}

// ---- weak references (GUObjectArray item: same object, not dead, same serial when it had one) ----
const uint8_t* Item(int32_t idx)
{
    int32_t num = 0;
    const uint8_t* const* chunks = nullptr;
    if (!g.objArray || idx < 0 || !Rd(g.objArray + kArrayNum, &num) || idx >= num || !Rd(g.objArray + kArrayChunks, &chunks) || !chunks)
        return nullptr;
    const uint8_t* chunk = nullptr;
    if (!Rd(chunks + idx / kChunkItems, &chunk) || !chunk) return nullptr;
    return chunk + kItemSize * (idx % kChunkItems);
}
bool MakeWeak(void* obj, Weak* w)
{
    *w = Weak{};
    if (!obj) return false;
    if (g.testIdentity >= 0) {
        w->obj = obj;
        return g.testIdentity == 1;
    }
    int32_t idx = -1;
    if (!Rd(static_cast<uint8_t*>(obj) + kObjIndex, &idx)) return false;
    const uint8_t* const item = Item(idx);
    const uint8_t* o = nullptr;
    int32_t flags = 0, serial = 0;
    if (!item || !Rd(item, &o) || o != obj || !Rd(item + kItemFlags, &flags) || (flags & kItemDead) || !Rd(item + kItemSerial, &serial))
        return false;
    w->obj = obj;
    w->index = idx;
    w->serial = serial;
    return true;
}
bool WeakValid(const Weak& w)
{
    if (!w.obj) return false;
    if (g.testIdentity >= 0) return g.testIdentity == 1;
    const uint8_t* const item = Item(w.index);
    const uint8_t* o = nullptr;
    int32_t flags = 0, serial = 0;
    if (!item || !Rd(item, &o) || o != w.obj || !Rd(item + kItemFlags, &flags) || (flags & kItemDead) || !Rd(item + kItemSerial, &serial))
        return false;
    return w.serial == 0 || serial == w.serial;
}

// ---- class fingerprint (MapPageAhead's rule: sizes, property layout / flags, bytecode lengths of the chain; no names) ----
uint64_t Mix(uint64_t h, uint64_t v)
{
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    h *= 0xFF51AFD7ED558CCDull;
    return h ^ (h >> 33);
}
uint64_t ClassPrint(const uint8_t* cls)
{
    if (!cls) return 0;
    for (int i = 0; i < g.printN; ++i)
        if (g.printCls[i] == cls) return g.printVal[i];
    const uint8_t* const cls0 = cls;
    uint64_t h = 0x6A09E667F3BCC908ull;
    for (int depth = 0; cls && depth < 32; ++depth, cls = Ptr(cls, kStructSuper)) {
        int32_t size = 0;
        Rd(cls + kStructSize, &size);
        h = Mix(h, static_cast<uint32_t>(size) | static_cast<uint64_t>(depth) << 40);
        const uint8_t* f = Ptr(cls, kStructProps);
        for (int k = 0; f && k < 4096; ++k, f = Ptr(f, kFieldNext)) {
            int32_t dim = 0, es = 0, off = 0;
            uint64_t flags = 0, cast = 0;
            Rd(f + kPropArrayDim, &dim), Rd(f + kPropElemSize, &es), Rd(f + kPropOffset, &off), Rd(f + kPropFlags, &flags);
            Rd(Ptr(f, kFieldClass) + kFieldClassCast, &cast);
            h = Mix(h, static_cast<uint64_t>(static_cast<uint32_t>(off)) | static_cast<uint64_t>(static_cast<uint32_t>(es)) << 32);
            h = Mix(h, flags ^ (cast * 31) ^ static_cast<uint64_t>(static_cast<uint32_t>(dim)) << 56);
        }
        int nf = 0;
        const uint8_t* fn = Ptr(cls, kStructChildren);
        for (; fn && nf < 8192; ++nf, fn = Ptr(fn, kFieldNextObj)) {
            int32_t num = -1, max = -1;
            Rd(fn + kStructScript + 8, &num), Rd(fn + kStructScript + 12, &max);
            h = Mix(h, num >= 0 && num <= max && max < (1 << 24) ? static_cast<uint32_t>(num) : 0xFFFFFFFFu);
        }
        h = Mix(h, static_cast<uint64_t>(nf) << 20);
    }
    if (g.printN < 8) {
        g.printCls[g.printN] = cls0;
        g.printVal[g.printN++] = h;
    }
    return h;
}
// a property's offset by name in the class chain, with its element size (-1 = none or another size)
int32_t PropOffset(const uint8_t* cls, const NameId& name, int32_t size = 8)
{
    for (int depth = 0; cls && depth < 32; ++depth, cls = Ptr(cls, kStructSuper)) {
        const uint8_t* f = Ptr(cls, kStructProps);
        for (int n = 0; f && n < 4096; ++n, f = Ptr(f, kFieldNext)) {
            if (!(NameAt(f + kFieldName) == name)) continue;
            int32_t elem = 0, off = -1;
            if (!Rd(f + kPropElemSize, &elem) || !Rd(f + kPropOffset, &off) || elem != size || off < 0x28 || off > 0x4000 || off % 8) return -1;
            return off;
        }
    }
    return -1;
}

// The map behind the page: both map pages, their map widgets and the marker class of each (0 = one of them is missing)
constexpr size_t kMapIconCls = 0x4E8;  // VModern_NavigableMapWidget: the marker class (UpdateOrCreateMapIcon's CreateWidget, exe+0x493F4AF)
const uint8_t* Member(const uint8_t* obj, const NameId& name)
{
    const int32_t off = obj && name.valid() ? PropOffset(Ptr(obj, kObjClass), name) : -1;
    return off >= 0 ? Ptr(obj, static_cast<size_t>(off)) : nullptr;
}
uint64_t MapPrint(const uint8_t* questPage)
{
    uint64_t h = 0x3C6EF372FE94F82Bull;
    for (const NameId* n : {&g.nWorld, &g.nLocal}) {
        const uint8_t* const page = Member(questPage, *n);
        const uint8_t* const map = Member(page, g.nMap);
        const uint8_t* const icon = map ? Ptr(map, kMapIconCls) : nullptr;
        if (!icon || Ptr(icon, kObjClass) != Ptr(Ptr(map, kObjClass), kObjClass)) return 0;  // not a Blueprint widget class there
        const uint64_t a = ClassPrint(Ptr(page, kObjClass)), b = ClassPrint(Ptr(map, kObjClass)), c = ClassPrint(icon);
        h = Mix(Mix(Mix(h, a), b), c);
    }
    return h;
}

bool NamesReady()
{
    if (!g.nShell.valid()) g.nShell = Lookup(L"WBP_ModernMenu_Player_C");
    if (!g.nLayout.valid()) g.nLayout = Lookup(L"WBP_PrimaryGameLayout_C");
    if (!g.nPage.valid()) g.nPage = Lookup(L"MapQuestMenu");
    if (!g.nBlur.valid()) g.nBlur = Lookup(L"BlurFadeInOut");
    if (!g.nAnim.valid()) g.nAnim = Lookup(L"Animation");
    if (!g.nWorld.valid()) g.nWorld = Lookup(L"WorldMapPage");
    if (!g.nLocal.valid()) g.nLocal = Lookup(L"LocalMapPage");
    if (!g.nMap.valid()) g.nMap = Lookup(L"MapWidget");
    return g.nShell.valid() && g.nPage.valid();
}

bool PrintAllowed(uint64_t shell, uint64_t page, uint64_t map)
{
    for (const PrintPair& p : kPrints)
        if (p.shell && p.map && p.shell == shell && p.page == page && p.map == map) return true;
    return false;
}

// keys / buttons held now (read only; generic Shift / Ctrl / Alt not counted twice)
int HeldInputs()
{
    if (g.testInput >= 0) return g.testInput;
    int n = 0;
    using KeyStateFn = SHORT(WINAPI*)(int);
    static KeyStateFn keyState = nullptr;  // user32 (the game has it loaded; never loaded here)
    if (!keyState)
        if (HMODULE u = GetModuleHandleW(L"user32.dll")) keyState = reinterpret_cast<KeyStateFn>(GetProcAddress(u, "GetAsyncKeyState"));
    for (int vk = 1; keyState && vk < 255; ++vk) {
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) continue;
        if (keyState(vk) & 0x8000) ++n;
    }
    static XInputGetStateFn xget = nullptr;
    static bool xlooked = false;
    if (!xlooked) {
        xlooked = true;
        for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
            if (HMODULE h = GetModuleHandleW(dll)) {  // never loads one: only what the game uses
                xget = reinterpret_cast<XInputGetStateFn>(GetProcAddress(h, "XInputGetState"));
                if (xget) break;
            }
        }
    }
    if (xget) {
        // a disconnected slot's call is slow: those are polled again at most every 5 s (UE polls them rarely for the same reason)
        const uint64_t now = Now();
        const bool probe = now - g.xProbeUs > 5000000;
        if (probe) g.xProbeUs = now;
        for (DWORD i = 0; i < 4; ++i) {
            if (!probe && !(g.xConnected & (1u << i))) continue;
            struct {
                DWORD packet;
                WORD buttons;
                BYTE lt, rt;
                SHORT lx, ly, rx, ry;
            } xs{};
            if (xget(i, &xs) != 0) {
                g.xConnected &= ~(1u << i);
                continue;
            }
            g.xConnected |= 1u << i;
            for (WORD b = xs.buttons; b; b &= b - 1) ++n;
            n += xs.lt > 30;
            n += xs.rt > 30;
        }
    }
    return n;
}

// the frame's time so far (since the cap's wait ended)
bool FrameElapsed(uint64_t* elapsed)
{
    if (g.testFrameClock) return g.testFrameClock(elapsed) != 0;
    uint64_t start = 0;
    return NpcPacingFrameClock(&start, elapsed);
}

void LogWhy(const OpenRec& r, int why)
{
    char more[200] = "";  // _TRUNCATE: a longer reason is cut, never the invalid-parameter end of sprintf_s (review revsplitfirst S3-6)
    const char* const list = r.local ? " of the local map" : r.shown == 1 ? " of the world map (on the local page)" : "";
    if (why == kWhyAfterLoad) _snprintf_s(more, _TRUNCATE, ": %s (%d spares for %d%s)", r.notReady ? r.notReady : "-", r.have, r.need, list);
    else if (r.afterLoad) _snprintf_s(more, _TRUNCATE, " [first after a load, %d spares for %d%s]", r.have, r.need, list);
    Log("[mapsplit] open %llu as in the game: %s%s (predicted unsplit %.1f ms, split %.1f and %.1f ms; frame generation %s)",
        static_cast<unsigned long long>(g.opens), kWhyText[why], more, r.predStock / 1000.0, r.predF1 / 1000.0, r.predF2 / 1000.0,
        r.fg == 0 ? "on" : r.fg == 1 ? "off" : r.fg == 2 ? "perhaps another maker's" : "not seen");
}

bool CarryOn() { return g_icons.load(std::memory_order_relaxed) != 0; }
MapIconWork Since(const MapIconWork& a)
{
    const MapIconWork b = MapPopupSpreadWork();
    return MapIconWork{b.lists - a.lists, b.entries - a.entries, b.us - a.us, b.reused - a.reused};
}
// The icon build the replay takes out of frame 1 (MapOpenSplitIcons; 0 without it: the build stays in frame 1's rest)
uint64_t IconUs() { return CarryOn() ? g.icons.Pick(75, 9500, 2) : 0; }
// What else the open frame's rest loses to frame 2 (the queue after the command): stock rest - split rest, both without the icons
// that the replay takes
uint64_t TailUs()
{
    const uint64_t rs = g.rSplit.Pick(50, 0), rk = g.rStock.Pick(50, 0);
    return !g.rSplit.n || !g.rStock.n ? 1000 : rk > rs ? rk - rs : 0;
}

// Frames 3 and 4 (review S2-2): the page's frame-counted steps start in the open frame in both arms, so the local map's
// capture pair, in stock A+2 (the second visible map frame), comes in split frame 3 (the first visible one): frame 3 =
// stock A+1 + the pair's cost (A+2 - A+3); frame 4 = a menu frame (A+3). The split's own measured frames once there are any.
//
// The first open after a loading screen (afterLoad): t1 is this open's own, so what makes that frame longer before the push is in it.
// The rest has rings of its own, filled by such opens that were split with their markers ready; before there is one, the kept
// opens' values plus what the first opens took more (mapcold d1, mapzero z2 / z3, 4K: the rest after the push 11.5-12.9 ms against
// 8.3-13.2, frame 2 without the replay 16.9-22.9 against 13-19; 2 and 5 ms added). Icons: a ready spare costs what a kept icon does
// (0.1 ms, the list work around it), a missing one is made new (0.4 ms). Markers not ready: 40 ms for all of them (37.4-42.8
// measured), for the log's numbers only; such an open is not split.
// L2: a local list not known yet: 8 markers, all new (3.2 ms). Basis (review revL2 S3-3): not measured; in T1 / T3 the session's first
// local list came empty and the real one in frame 3 ("local at once" at +87 ms), so frame 2 probably holds none; a local list elsewhere
// is up to about 32 markers (3.2 ms as spares, 12.8 cold). A guess on the safe side of "none", to be learnt from the logs.
constexpr uint64_t kLocalUnknownUs = 8 * 400;
uint64_t IconUsLoad(const char* notReady, int need, int have, bool local = false, bool localBuilt = false)
{
    if (notReady) return 40000;
    const uint64_t n = static_cast<uint64_t>(std::max(need, 0));
    const uint64_t missing = static_cast<uint64_t>(std::max(need - have, 0));
    // L1: the local page's own list only (the world map's waits for calm frames); the samples are of world page opens
    // (its list already built in this open's first frame, before the decision: none in frame 2; review revsplitfirst S3-1)
    // MapHiddenListLater + 4 (L2): the session's first open on the local page knows no local list yet (need 0): a few cold markers
    // (need 0 on the local page only while L2 can act, review revL2 S2-1; else the world list's cost below, as with value 1)
    if (local && (localBuilt || need > 0 || MapHiddenListLaterPasses())) return localBuilt ? 0 : need > 0 ? n * 100 + missing * 400 : kLocalUnknownUs;
    // never under 0.1 ms a marker: a sample can come from an open on the local page with its few markers
    return std::max(g.iconsLoad.PickFew(75, IconUs(), 4), n * 100) + missing * 400;
}
MapOpenSplitPrediction Predict(uint64_t t1, const OpenRec& r)
{
    const bool afterLoad = r.afterLoad;
    MapOpenSplitPrediction o{};
    // the push itself, without the icon build that ran inside it
    const uint64_t p = afterLoad ? g.pLoad.PickFew(75, CarryOn() ? 1000 : 33000, 4) : g.pKept.Pick(75, CarryOn() ? 200 : 9000, 4);
    const uint64_t rs = g.rSplit.Pick(50, 0), rk = g.rStock.Pick(50, 0);
    const uint64_t tail = TailUs();
    const uint64_t ic = !afterLoad ? IconUs() : CarryOn() ? IconUsLoad(r.notReady, r.need, r.have, r.local, r.localBuilt) : 0;
    uint64_t r1 = g.rSplit.n ? rs : (g.rStock.n ? (rk > tail ? rk - tail : 0) : 11000);
    uint64_t b2 = g.b2.Pick(50, 14000);
    if (afterLoad) r1 = g.rLoad.PickFew(50, r1 + 2000), b2 = g.b2Load.PickFew(50, b2 + 5000);
    o.f1 = t1 + r1;
    o.stock = t1 + p + ic + tail + r1;
    o.f2 = p + ic + tail + b2 + g.moved.Pick(100, 0, 4);
    const uint64_t a1 = g.s1.Pick(50, 14000), a2 = g.s2.Pick(50, 16000), a3 = g.s3.Pick(50, 14000);
    o.f3 = g.f3.n ? g.f3.Pick(75, 0) : a1 + (a2 > a3 ? a2 - a3 : 0);
    o.f4 = g.f4.n ? g.f4.Pick(75, 0) : a3;
    return o;
}
// Would the split turn a red open into one without a red frame, or, with AMD's frame generation on (fg == 0), make its first frame
// clearly shorter? (rule::) kWhyOff = yes, else the reason why not.
int Worth(const MapOpenSplitPrediction& o, uint64_t marginUs, int fg)
{
    if (o.stock + rule::kPresentAfterUs < rule::kRedUs) return kWhyShort;
    if (std::max(o.f1, o.f2) + marginUs < rule::kRedUs) return kWhyOff;
    if (fg != 0) return kWhyStrict;
    if (o.f1 > rule::kF1MaxUs) return kWhyF1;
    if (o.f2 > rule::kF2MaxUs) return kWhyF2;
    return o.f1 + rule::kGainUs <= o.stock ? kWhyOff : kWhyGain;
}
// The prediction said no for an open that will be red: the split's own samples are dropped after a few of those in a row, or a
// slow spell would keep the key off (they are measured in split opens only); the stock opens go on being measured.
// The first opens after a loading screen count and drop for themselves.
// Does this refusal count toward forgetting the split's samples (rule::kForgetAfter)? Only a refusal of an open whose stock frame alone
// is predicted >= 28 ms (review S2-3): the opens of 21-28 ms that the present step's 7 ms brought into the split test (spareup) are
// refused as "short" were before, so they reset the count as before and never wipe the learned samples.
bool CountsAsRefusal(int no, const MapOpenSplitPrediction& o) { return no != kWhyOff && no != kWhyShort && o.stock >= rule::kRedUs; }

void NoteRefused(bool byPrediction, bool afterLoad)
{
    if (afterLoad) {
        if (!byPrediction) g.refusedLoad = 0;
        else if (++g.refusedLoad >= rule::kForgetAfter) g.rLoad = g.b2Load = g.iconsLoad = g.pLoad = Ring{}, g.refusedLoad = 0;
        return;
    }
    if (!byPrediction) g.refused = 0;
    else if (++g.refused >= rule::kForgetAfter) g.rSplit = g.b2 = g.icons = g.f3 = g.f4 = Ring{}, g.refused = 0;
}

// The first open after a loading screen: are its markers ready, so that its replay is as short as a kept open's? nullptr = yes, else
// why not. Without MapOpenSplitIcons the icons stay in frame 1, and nothing is gained.
const char* Ready(int shown, int used, int* need, int* have, bool* local)
{
    if (g.testReady >= 0) return *need = g.testNeed, *have = g.testHave, *local = g.testLocal, g.testReady ? nullptr : "self-test";
    const char* const why = MapIconsReadyFor(g.localOff ? -1 : shown, used, need, have, local);
    return CarryOn() ? why : "MapOpenSplitIcons is off";
}
// L1: the map page this open shows, read from the map page's switcher at the decision: 0 world, 1 local, -1 not known (a missing or
// unknown part: the world list's test, as before). Only the shell class's own MapQuestMenu page and the two map pages' MapWidget by
// name; a UI mod that renames or moves them gets -1. Whether these parts are the game's own is the allow-list's test, which comes later
// in Decide and refuses the split; until then this value is only used for the readiness test and the log.
int ShownMap(const uint8_t* shell)
{
    if (g.testShown >= -1) return g.testShown;
    if (!shell || !NamesReady() || !g.nWorld.valid() || !g.nLocal.valid() || !g.nMap.valid()) return -1;
    const uint8_t* const cls = Ptr(shell, kObjClass);
    if (!cls || !(NameAt(cls + kObjName) == g.nShell)) return -1;
    const int32_t off = PropOffset(cls, g.nPage);
    const uint8_t* const page = off >= 0 ? Ptr(shell, static_cast<size_t>(off)) : nullptr;
    const uint8_t* const world = Member(Member(page, g.nWorld), g.nMap);
    const uint8_t* const local = Member(Member(page, g.nLocal), g.nMap);
    if (!world || !local) return -1;
    const int hw = MapSpreadHiddenPage(world), hl = MapSpreadHiddenPage(local);
    return hw == 1 && hl == 0 ? 1 : hw == 0 && hl == 1 ? 0 : -1;
}

// The decision for this open's push: nullptr = hold it; else the refusal (index into kWhyText through *why).
bool Decide(void* sub, const uint64_t* ti, int* why)
{
    const int mode = Mode();
    OpenRec& r = g.rec;
    if (!mode) return *why = kWhyOff, false;
    if (r.afterLoad) {
        r.shown = ShownMap(reinterpret_cast<const uint8_t*>(ti[0]));
        r.world0 = MapSpreadListsBuilt(0);
        r.owed0 = MapHiddenListOwedBuilt();
        r.localBuilt = g.testReady < 0 && MapSpreadListsBuilt(1) != g.local0;  // the local list came before the decision (S3-1)
        r.used = r.localBuilt ? static_cast<int>(MapSpreadSparesHanded() - g.handed0) : 0;
        r.notReady = Ready(r.shown, r.used, &r.need, &r.have, &r.local);
        if (!r.local) r.localBuilt = false, r.used = 0;
    }
    if (FrameElapsed(&r.t1)) {
        const MapOpenSplitPrediction pr = Predict(r.t1, r);
        r.predF1 = pr.f1, r.predF2 = pr.f2, r.predF3 = pr.f3, r.predF4 = pr.f4, r.predStock = pr.stock;
    } else {
        r.t1 = 0;
    }
    r.fg = g.testFg >= -1 ? g.testFg : FrameGenState();
    if (g.disarmed) return *why = kWhyDisarmed, false;
    void* const widget = reinterpret_cast<void*>(ti[0]);
    if (!widget) return *why = kWhyNoWidget, false;
    if (g.testIdentity < 0) {
        if (!NamesReady()) return *why = kWhyNames, false;
        const uint8_t* const cls = Ptr(widget, kObjClass);
        if (!(NameAt(cls + kObjName) == g.nShell)) return *why = kWhyClass, false;
        if (g.pageOffCls != cls) {
            g.pageOff = PropOffset(cls, g.nPage);
            g.pageOffCls = cls;
        }
        const uint8_t* const page = g.pageOff >= 0 ? Ptr(widget, static_cast<size_t>(g.pageOff)) : nullptr;
        r.shellPrint = ClassPrint(cls);
        r.pagePrint = page ? ClassPrint(Ptr(page, kObjClass)) : 0;
        r.mapPrint = page ? MapPrint(page) : 0;
        if (mode == 1 && !PrintAllowed(r.shellPrint, r.pagePrint, r.mapPrint)) return *why = kWhyPrint, false;
    } else if (g.testIdentity == 0) {
        return *why = kWhyClass, false;
    }
    // lab verify: odd opens split; MapOpenSplitMarginMs=9 = even ones (the session's first open then runs as stock)
    if (mode == 3 && (g.opens % 2) == (g_marginUs.load(std::memory_order_relaxed) == 9000 ? 1u : 0u)) return *why = kWhyAlternate, false;
    if (mode == 1) {
        if (r.afterLoad && r.notReady) return *why = kWhyAfterLoad, false;  // every marker is made new: ~40 ms in one frame
        if (!g.rec.t1) return *why = kWhyClock, false;
        if (HeldInputs() > 1) return *why = kWhyInput, false;
        // frames 3 and 4 hold stock's frames 2-4 one frame later, in both arms (measured 9-18 ms): they are predicted for the log only
        const MapOpenSplitPrediction pr{r.predF1, r.predF2, r.predF3, r.predF4, r.predStock};
        const int no = Worth(pr, std::min<uint64_t>(static_cast<uint64_t>(g_marginUs.load(std::memory_order_relaxed)), 10000), r.fg);
        NoteRefused(CountsAsRefusal(no, pr), r.afterLoad);
        if (no != kWhyOff) return *why = no, false;
    }
    if (!MakeWeak(sub, &g.wSub) || !MakeWeak(widget, &g.wShell)) return *why = kWhyWeak, false;
    return true;
}

void ReadBytes(uint8_t out[kNumSetters])
{
    for (int k = 0; k < kNumSetters; ++k) {
        out[k] = 0xFF;
        if (g.vm[k] && g.s.setOff[k]) Rd(g.vm[k] + g.s.setOff[k], &out[k]);
    }
}

// Runs the held push now (game thread).
void Replay(int point)
{
    if (!g.held) return;
    g.held = false;
    if (point == kAtSession && g.edgePending) point = kAtEdge;  // a lab end slot's run at the cap hook: the same tick point
    OpenRec& r = g.rec;
    r.point = point;
    const uint64_t begin = Now();
    st_replays[point].fetch_add(1, std::memory_order_relaxed);
    const bool alive = WeakValid(g.wSub) && WeakValid(g.wShell);
    r.iconsF1 = Since(g.work0);
    const MapIconWork atReplay = MapPopupSpreadWork();
    r.wait = MapPopupSpreadCarryEnd(!alive);  // MapOpenSplitIcons: the waiting lists are the replay's kept work from here on (dropped
                                              // and replaced by the push's own clear and list); no replay: let go
    st_iconsF1.fetch_add(r.iconsF1.entries, std::memory_order_relaxed);
    st_iconsEarly.fetch_add(static_cast<uint64_t>(r.wait.early), std::memory_order_relaxed);
    st_iconsPassed.fetch_add(static_cast<uint64_t>(r.wait.readers), std::memory_order_relaxed);
    if (!alive) {
        st_iconsGone.fetch_add(static_cast<uint64_t>(r.wait.gone), std::memory_order_relaxed);
        st_drops.fetch_add(1, std::memory_order_relaxed);
        Log("[mapsplit] the held marker attach is dropped at %s: the menu or its UI subsystem is gone (world teardown)", kPointName[point]);
        return;
    }
    const bool verify = Mode() == 3;
    if (verify) ReadBytes(r.bytesIn);
    g.inReplay = true;
    g.mismatch = 0;
    const bool wrap = !NpcPacingInMainRun();
    if (wrap) MapPopupSpreadPairing(true);  // the icon code sees the push as inside the open command
    const uint64_t t0 = Now();
    g.push(g.heldSub, g.heldTi);
    r.p = Now() - t0;
    if (wrap) MapPopupSpreadPairing(false);
    r.wait.gone += MapPopupSpreadCarryEnd(false).gone;  // let go while the replay's own kept work was built
    st_iconsGone.fetch_add(static_cast<uint64_t>(r.wait.gone), std::memory_order_relaxed);
    r.iconsReplay = Since(atReplay);  // 0 without wrap: the main run still going builds them at its end
    st_iconsReplay.fetch_add(r.iconsReplay.entries, std::memory_order_relaxed);
    // (an open on the local page with its own test (L1) builds only the local list: no sample of the first opens' icon build)
    if (r.carry && r.iconsReplay.entries && (!r.afterLoad || (!r.notReady && !r.local))) (r.afterLoad ? g.iconsLoad : g.icons).Add(r.iconsReplay.us);
    if (r.afterLoad) {
        int need = 0;
        bool local = false;
        Ready(r.shown, 0, &need, &r.left, &local);  // for the log: the spares left after the replay
    }
    g.inReplay = false;
    if (verify) ReadBytes(r.bytesOut), r.bytesKnown = true;
    (r.afterLoad ? g.pLoad : g.pKept).Add(r.p > r.iconsReplay.us ? r.p - r.iconsReplay.us : 0);
    if (g.mismatch) {
        // the reorder was observable: stock's end state (the setters ran after the push there), then off for the session
        for (int k = 0; k < kNumSetters; ++k)
            if (g.vm[k]) g.set[k](g.vm[k], g.val[k]);
        g.disarmed = true;
        st_mismatch.fetch_add(1, std::memory_order_relaxed);
        Log("[mapsplit] menu-mode state written during the held marker attach (setters 0x%X): stock values set again, split off for "
            "this session",
            g.mismatch);
    }
    r.replayUs = Now() - begin;
    r.atF2 = MapPopupSpreadWork();
    if (point == kAtEdge) {  // at the start of frame 2's tick, before its Slate tick: hold the shell's fades there (the
                             // fallback replay in FrameRun holds none: without the cap hook the tick count does not move)
        g.fadeFrame = FrameNo();
        g.fadeShell = g.wShell.obj;
        g.fadeHeld = 0;
        g.fadeCarried = 0;
    }
}

void Hold(void* sub, const uint64_t* ti)
{
    g.heldSub = sub;
    g.heldTi[0] = ti[0];
    g.heldTi[1] = ti[1];
    g.held = true;
    g.heldHere = true;
    g.rec.split = true;
    g.rec.markUs = Now();
    if (CarryOn()) {  // MapOpenSplitIcons: this pairing run's end leaves the icon lists for the replay
        g.rec.carry = true;
        MapPopupSpreadCarryArm(g.objArray);
    }
    st_splits.fetch_add(1, std::memory_order_relaxed);
}

// ---- hooks ----
uint64_t ExecHook(void* cmd)
{
    const void* const h = Ptr(cmd, kCmdHandler);
    if (h != g.s.handler || !Gt() || g.inOpen) return g.origExec(cmd);
    if (g.held) Replay(kAtNoEnd);  // never two holds (cannot happen: the run ended after the last one)
    if (g.carrySeen != CarryOn()) {  // the key changed: the frames' parts were measured the other way
        g.carrySeen = CarryOn();
        g.pKept = g.pLoad = g.rSplit = g.rStock = g.b2 = g.icons = g.f3 = g.f4 = g.rLoad = g.b2Load = g.iconsLoad = Ring{};
    }
    g.work0 = MapPopupSpreadWork();
    g.local0 = MapSpreadListsBuilt(1), g.handed0 = MapSpreadSparesHanded();  // L1: the local list built in this open (S3-1)
    g.inOpen = true;
    g.openCmd = cmd;
    g.openTried = false;
    g.heldHere = false;
    for (int k = 0; k < kNumSetters; ++k) g.vm[k] = nullptr;
    const uint64_t r = g.origExec(cmd);
    g.inOpen = false;
    if (g.heldHere && g.held) {
        if (!NpcPacingEndRunAfter(cmd)) {  // not FrameRun's main run any more (cannot happen: checked at the hold)
            st_noEnd.fetch_add(1, std::memory_order_relaxed);
            Replay(kAtNoEnd);
        }
    }
    g.heldHere = false;
    return r;
}

uint64_t PushHook(void* sub, const uint64_t* ti)
{
    const void* const ret = _ReturnAddress();
    if (!Gt()) return g.push(sub, ti);
    if (g.held && !g.inReplay) Replay(kAtPush);  // flush before observe: the held push first
    const bool site = g.inOpen && !g.openTried && !g.inReplay && (ret == g.s.siteRet || g.testAnyCaller);
    if (!site) return g.push(sub, ti);
    g.openTried = true;
    ++g.opens;
    OpenRec& r = g.rec;
    r = OpenRec{};
    r.afterLoad = g.afterLoad;
    g.afterLoad = false;
    int why = kWhyOff;
    bool hold = false;
    // the run must be FrameRun's main run, so that it can end at this command (a drain or another session: stock)
    if (!Mode()) why = kWhyOff;
    else if (!NpcPacingMayEndRunAfter(g.openCmd)) why = kWhyNotMain;
    else hold = Decide(sub, ti, &why);
    if (hold) {
        if (!r.t1) FrameElapsed(&r.t1);
        Hold(sub, ti);
        r.stage = 1;
        r.f1 = FrameNo();
        return 0;  // nothing reads the result (the shell show returns right after; the handler ignores it)
    }
    if (why != kWhyOff && why != kWhyAlternate) LogWhy(r, why);
    if (Mode() == 3) ReadBytes(r.bytesIn);
    if (!r.t1) FrameElapsed(&r.t1);
    r.why = why;
    const MapIconWork before = MapPopupSpreadWork();
    const uint64_t t0 = Now();
    const uint64_t res = g.push(sub, ti);
    const uint64_t t1 = Now();
    r.p = t1 - t0;
    r.iconsPush = Since(before);
    r.afterPush = MapPopupSpreadWork();
    if (Mode() == 3) ReadBytes(r.bytesOut), r.bytesKnown = true;
    (r.afterLoad ? g.pLoad : g.pKept).Add(r.p > r.iconsPush.us ? r.p - r.iconsPush.us : 0);
    r.split = false;
    r.markUs = t1;
    r.stage = why == kWhyOff ? 0 : 1;  // measured only while the key is on
    r.f1 = FrameNo();
    st_stock.fetch_add(why == kWhyOff ? 0 : 1, std::memory_order_relaxed);
    return res;
}

uint64_t PopHook(void* sub, void* arg)
{
    if (g.held && !g.inReplay && Gt()) Replay(kAtPop);
    return g.pop(sub, arg);
}

template <int K> uint64_t SetHook(uint8_t* vm, uint8_t value)
{
    if (Gt()) {
        if (g.inOpen && !g.inReplay) {
            g.vm[K] = vm;
            g.val[K] = value;
        } else if (g.inReplay && vm == g.vm[K] && value != g.val[K]) {
            g.mismatch |= 1 << K;
        }
    }
    return g.set[K](vm, value);
}
SetFn const kSetHooks[kNumSetters] = {&SetHook<kHud>, &SetHook<kReticle>, &SetHook<kVis>};

// The primary layout's blur fade player (review S3-3: only BlurFadeInOut, no other layout or mod animation): the player's
// Animation property is the layout's BlurFadeInOut property (both looked up by name once per class).
bool IsLayoutBlur(const uint8_t* player, const uint8_t* outer)
{
    if (!g.nLayout.valid() || !g.nBlur.valid() || !g.nAnim.valid()) return false;
    const uint8_t* const ocls = Ptr(outer, kObjClass);
    if (!(NameAt(ocls + kObjName) == g.nLayout)) return false;
    if (ocls != g.blurCls) g.blurCls = ocls, g.blurOff = PropOffset(ocls, g.nBlur);
    const uint8_t* const pcls = Ptr(player, kObjClass);
    if (pcls != g.animCls) g.animCls = pcls, g.animOff = PropOffset(pcls, g.nAnim);
    if (g.blurOff < 0 || g.animOff < 0) return false;
    const uint8_t* const anim = Ptr(player, static_cast<size_t>(g.animOff));
    return anim && anim == Ptr(outer, static_cast<size_t>(g.blurOff));
}

// The fade hold: in the replay frame's Slate tick, a playing (not stopping, not beginning) player of the held shell or the
// primary game layout's blur fade takes the engine's blocked path.
void TickHook(uint8_t* player, float dt)
{
    if (g.fadeFrame && g.fadeFrame == FrameNo() && Gt()) {
        uint8_t flags = 0;
        int32_t status = 0;
        const uint8_t* const outer = Ptr(player, kObjOuter);
        if (Rd(player + g.s.tickFlags, &flags) && !(flags & (kStopping | kBeginning)) && Rd(player + g.s.tickStatus, &status) &&
            status == kPlaying && outer && (outer == g.fadeShell || IsLayoutBlur(player, outer))) {
            *reinterpret_cast<float*>(player + g.s.tickComp) += dt;  // UE 5.3: BlockedDeltaTimeCompensation += DeltaTime; return
            ++g.fadeHeld;
            g.fadeCarried = dt;
            st_fadeHeld.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
    g.tick(player, dt);
}


// the end of a frame (game thread): bookkeeping of the open being measured. k = the frame that just ended, counted from
// the open's frame (1): split 1 = stock A
void Measure(uint64_t busy)
{
    OpenRec& r = g.rec;
    if (r.stage != 1) return;
    const uint64_t k = FrameNo() - r.f1 + 1;
    if (k >= 1 && k <= 4) r.busy[k] = busy;
    if (k == 1) {
        const uint64_t now = Now(), rest = now > r.markUs ? now - r.markUs : 0;
        if (!r.split) r.iconsF1 = Since(g.work0);
        r.atF2 = MapPopupSpreadWork();  // split: again after the replay, which comes next
        if (r.afterLoad) {
            // the first open after a loading screen says nothing about a kept open; split with its markers ready, it does about the next one
            if (r.split && !r.notReady) g.rLoad.Add(rest);
        } else if (r.split) {
            g.rSplit.Add(rest);
        } else if (CarryOn()) {  // the rest without the icons, which a split would take out of it
            const uint64_t ic = Since(r.afterPush).us;
            g.rStock.Add(rest > ic ? rest - ic : 0);
            if (r.iconsF1.entries) g.icons.Add(r.iconsF1.us);
        } else {  // the icons stay in frame 1 in a split too, also those that stock builds inside the push
            g.rStock.Add(rest + r.iconsPush.us);
        }
    } else if (k == 2) {
        r.iconsF2 = Since(r.atF2);
        // L1 (review revsplitfirst S2-2): a page read as local whose open built a world map list (not MapHiddenListLater's set-aside one in a
        // calm frame) in the replay or frame 2: the reading was wrong; the world test for the rest of the session
        if (r.afterLoad && r.local && !g.localOff && MapSpreadListsBuilt(0) != r.world0) {
            g.localOff = true;
            Log("[mapsplit] open %llu after a load: page read wrong (read as the local page, but a world map list was built in the open); the "
                "world map's test from now on", static_cast<unsigned long long>(g.opens));
        }
        if (r.afterLoad && r.local && MapHiddenListOwedBuilt() != r.owed0)
            Log("[mapsplit] open %llu after a load: prediction missed (owed): the hidden world map's set-aside list was built in the open "
                "(MapHiddenListLater + 4: something needed it before its clear)", static_cast<unsigned long long>(g.opens));
        const uint64_t tail = TailUs();
        if (!r.afterLoad) g.b2.Add(r.split ? (busy > tail ? busy - tail : 0) : busy);
        else if (r.split && !r.notReady) g.b2Load.Add(busy > tail ? busy - tail : 0);
        // only a split replayed at the frame edge holds fades (and resets the count there): elsewhere the values are an older open's
        // (spareup: the stale "fades held 3 (dt 28.4)" on stock opens)
        const bool edge = r.split && r.point == kAtEdge;
        r.held = edge ? g.fadeHeld : 0;
        r.carried = edge ? g.fadeCarried : 0;
    } else if (k == 4) {
        if (r.afterLoad) ;
        else if (r.split) g.f3.Add(r.busy[3]), g.f4.Add(r.busy[4]);
        else g.s1.Add(r.busy[2]), g.s2.Add(r.busy[3]), g.s3.Add(r.busy[4]);
        if (Mode() >= 2) {
            const uint64_t atEdge = r.split && r.point == kAtEdge ? r.replayUs : 0;  // elsewhere the replay runs inside a frame's busy time
            Log("[mapsplit] open %llu %s%s: t1 %.1f push %.1f, frames 1-4 busy %.1f / %.1f / %.1f / %.1f ms (frame 2 = replay %.1f (character refresh %.1f) + frame %.1f; pred %.1f / %.1f / %.1f / %.1f, "
                "stock %.1f); replay at %s; fades held %d (dt %.1f ms); prints %016llX / %016llX / %016llX; fg %d; %s",
                static_cast<unsigned long long>(g.opens), r.split ? "SPLIT" : "stock", r.afterLoad ? " (first after a load)" : "",
                r.t1 / 1000.0, r.p / 1000.0, r.busy[1] / 1000.0, (r.busy[2] + atEdge) / 1000.0, r.busy[3] / 1000.0, r.busy[4] / 1000.0,
                atEdge / 1000.0, r.movedUs / 1000.0, r.busy[2] / 1000.0,
                r.predF1 / 1000.0, r.predF2 / 1000.0, r.predF3 / 1000.0, r.predF4 / 1000.0, r.predStock / 1000.0,
                r.picturesUs ? "frame edge, after the local map's pictures" : r.point >= 0 ? kPointName[r.point] : "-", r.held, r.carried * 1000.0f, static_cast<unsigned long long>(r.shellPrint),
                static_cast<unsigned long long>(r.pagePrint), static_cast<unsigned long long>(r.mapPrint), r.fg, r.split ? "held" : kWhyText[r.why]);
            Log("[mapsplit] open %llu icons: frame 1 %llu (%llu lists, %.1f ms), replay %llu (%llu lists, %.1f ms), reused lists %llu + %llu; "
                "MapOpenSplitIcons %d: lists waited %d, built early %d (%s), readers let through %d, map gone %d; frame 2 itself %llu (%llu lists, %.1f ms), reused lists %llu",
                static_cast<unsigned long long>(g.opens), static_cast<unsigned long long>(r.iconsF1.entries),
                static_cast<unsigned long long>(r.iconsF1.lists), r.iconsF1.us / 1000.0, static_cast<unsigned long long>(r.iconsReplay.entries),
                static_cast<unsigned long long>(r.iconsReplay.lists), r.iconsReplay.us / 1000.0, static_cast<unsigned long long>(r.iconsF1.reused),
                static_cast<unsigned long long>(r.iconsReplay.reused), r.carry ? 1 : 0, r.wait.waiting, r.wait.early,
                MapPopupSpreadReaderName(r.wait.earlyWhy), r.wait.readers, r.wait.gone, static_cast<unsigned long long>(r.iconsF2.entries),
                static_cast<unsigned long long>(r.iconsF2.lists), r.iconsF2.us / 1000.0, static_cast<unsigned long long>(r.iconsF2.reused));
            if (r.afterLoad)
                Log("[mapsplit] open %llu after a load: %s; %d spares at the decision, %d after the replay, %d markers in the last %s list (page %s)",
                    static_cast<unsigned long long>(g.opens), r.notReady ? r.notReady : "markers ready", r.have, r.left, r.need, r.local ? "local" : "world",
                    r.shown == 1 ? "local" : r.shown == 0 ? "world" : "not known");
            if (Mode() == 3 && r.bytesKnown)
                Log("[mapsplit] open %llu menu-state bytes at the push's entry %02X %02X %02X, exit %02X %02X %02X (HUD, reticle, visibility)",
                    static_cast<unsigned long long>(g.opens), r.bytesIn[0], r.bytesIn[1], r.bytesIn[2], r.bytesOut[0], r.bytesOut[1], r.bytesOut[2]);
        }
        r.stage = 0;
    }
}

// ---- discovery ----
uint8_t* UniqueIn(const Section& sec, const char* pattern)
{
    const auto hits = FindAll(sec, ParsePattern(pattern));
    return hits.size() == 1 ? hits[0] : nullptr;
}
uint8_t* FindIn(uint8_t* from, size_t span, const char* pattern)
{
    const Pattern p = ParsePattern(pattern);
    for (size_t i = 0; i + p.size() <= span; ++i)
        if (MatchesAt(from + i, p)) return from + i;
    return nullptr;
}

}  // namespace

uint64_t MenuClassPrint(const void* cls) { return ClassPrint(static_cast<const uint8_t*>(cls)); }  // also PauseOpenPageFirst's

// The sites by pattern (no patching). nullptr = found; else why not.
const char* MapOpenSplitFindSites(const GameModule& game, MapOpenSplitSites* out)
{
    Sites s;
    s.exec = UniqueIn(game.text, kExec);
    if (!s.exec) return "the handler-call command's Execute";
    // its vtable slot (exactly one in .rdata)
    int slots = 0;
    for (uint8_t* p = game.rdata.begin; p + 8 <= game.rdata.end; p += 8) {
        void* v;
        memcpy(&v, p, 8);
        if (v == s.exec) {
            ++slots;
            s.execSlot = reinterpret_cast<void**>(p);
        }
    }
    if (slots != 1) return "the handler-call command's vtable slot";
    uint8_t* const tail = UniqueIn(game.text, kHandlerTail);
    if (!tail) return "the map open handler";
    s.handler = PrimaryFunction(game, tail);
    if (!s.handler || !MatchesAt(s.handler, ParsePattern(kHandlerHead)) || tail - s.handler > 0x200) return "the map open handler's entry";
    s.show = RipTarget(tail + kTailShowCall, 1, 5);
    s.menuMode = RipTarget(tail + kTailMenuModeCall, 1, 5);
    s.set[kVis] = RipTarget(tail + kTailVisCall, 1, 5);
    if (!game.text.Contains(s.show) || PrimaryFunction(game, s.show) != s.show) return "the shell show";
    uint8_t* const site = FindIn(s.show, kShowSpan, kSiteTail);
    if (!site) return "the context push's call in the shell show";
    s.siteCall = site + kSiteCall;
    s.siteRet = s.siteCall + 5;
    s.push = RipTarget(s.siteCall, 1, 5);
    if (!MatchesAt(s.push, ParsePattern(kPush)) || UniqueIn(game.text, kPush) != s.push) return "the context push";
    uint8_t* const pop = FindIn(s.show, kShowSpan, kPopTail);
    if (!pop) return "the context pop's call in the shell show";
    s.pop = RipTarget(pop + kPopCall, 1, 5);
    if (!MatchesAt(s.pop, ParsePattern(kPop))) return "the context pop";
    if (!MatchesAt(s.menuMode, ParsePattern(kMenuMode))) return "the menu-mode function";
    s.set[kHud] = RipTarget(s.menuMode + kMenuModeHud, 1, 5);
    s.set[kReticle] = RipTarget(s.menuMode + kMenuModeRet, 1, 5);
    const Pattern setter = ParsePattern(kSetter);
    for (int k = 0; k < kNumSetters; ++k) {
        if (!game.text.Contains(s.set[k]) || !MatchesAt(s.set[k], setter)) return "a view-model setter";
        memcpy(&s.setOff[k], s.set[k] + kSetterOff, 4);
        if (s.setOff[k] < 0x28 || s.setOff[k] > 0x1000) return "a view-model setter's field";
    }
    if (s.set[kHud] == s.set[kReticle] || s.set[kHud] == s.set[kVis] || s.set[kReticle] == s.set[kVis]) return "three distinct setters";
    s.tick = UniqueIn(game.text, kTick);
    if (!s.tick) return "UUMGSequencePlayer::Tick";
    uint32_t c1, c2, c3;
    memcpy(&c1, s.tick + kTickComp1, 4), memcpy(&c2, s.tick + kTickComp2, 4), memcpy(&c3, s.tick + kTickComp3, 4);
    memcpy(&s.tickFlags, s.tick + kTickFlags, 4);
    memcpy(&s.tickStatus, s.tick + kTickStatus, 4);
    if (c1 != c2 || c1 != c3 || c1 < 0x28 || c1 > 0x800 || s.tickFlags > 0x800 || s.tickStatus > 0x800) return "UUMGSequencePlayer's fields";
    s.tickComp = c1;
    if (out) {
        out->exec = s.exec, out->execSlot = s.execSlot, out->handler = s.handler, out->show = s.show, out->siteCall = s.siteCall;
        out->push = s.push, out->pop = s.pop, out->menuMode = s.menuMode, out->tick = s.tick;
        for (int k = 0; k < 3; ++k) out->set[k] = s.set[k], out->setOff[k] = s.setOff[k];
        out->tickComp = s.tickComp, out->tickFlags = s.tickFlags, out->tickStatus = s.tickStatus;
    }
    g.s = s;
    return nullptr;
}

namespace {
// entry detour: trampoline = the first `steal` bytes + jmp back; stub = jmp [hook]; entry = jmp stub (+ nops)
struct Detour {
    uint8_t* fn;
    size_t steal;
    void* hook;
    uint8_t* tramp;
    uint8_t bytes[16];
};
bool BuildDetour(Detour& d, uint8_t* mem)
{
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    d.tramp = mem;
    memcpy(mem, d.fn, d.steal);
    memcpy(mem + d.steal, jmpAbs, 6);
    uint8_t* const back = d.fn + d.steal;
    memcpy(mem + d.steal + 6, &back, 8);
    uint8_t* const stub = mem + 32;
    memcpy(stub, jmpAbs, 6);
    memcpy(stub + 6, &d.hook, 8);
    const int64_t rel = stub - (d.fn + 5);
    if (rel != static_cast<int32_t>(rel)) return false;
    d.bytes[0] = 0xE9;
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(d.bytes + 1, &r32, 4);
    for (size_t i = 5; i < d.steal; ++i) d.bytes[i] = 0x90;
    return true;
}
}  // namespace

bool InstallMapOpenSplit(bool beforeGameCode, bool pacingHooked)
{
    if (g.installed) return true;
    if (g.searched) return false;
    g.searched = true;
    if (!beforeGameCode) return Fail("start-up only (loaded late here)");
    if (!pacingHooked) return Fail("needs NpcCreationPacing (its pairing and frame hooks)");
    if (!NpcPacingCapHooked())  // review S3-1: no hold-less variant (the replay after input, no fade hold)
        return Fail("needs NpcCreationPacing's frame-rate cap hook (its pattern was not found on this game version)");
    const GameModule& game = Game();
    if (const char* why = MapOpenSplitFindSites(game, nullptr)) {
        Log("[mapsplit] not found by its byte pattern: %s (another game version?)", why);
        return Fail("a site was not found");
    }
    g.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    g.objArray = FindObjectArrayFromDtor();
    if (!g.fname || !g.objArray) return Fail(!g.fname ? "FName's constructor not found" : "GUObjectArray not found");
    Detour d[6] = {
        {g.s.push, kPushSteal, reinterpret_cast<void*>(&PushHook)},
        {g.s.pop, kPopSteal, reinterpret_cast<void*>(&PopHook)},
        {g.s.set[kHud], kSetterSteal, reinterpret_cast<void*>(kSetHooks[kHud])},
        {g.s.set[kReticle], kSetterSteal, reinterpret_cast<void*>(kSetHooks[kReticle])},
        {g.s.set[kVis], kSetterSteal, reinterpret_cast<void*>(kSetHooks[kVis])},
        {g.s.tick, kTickSteal, reinterpret_cast<void*>(&TickHook)},
    };
    constexpr size_t kPer = 48, kSize = kPer * 6;
    uint8_t* const mem = AllocNearGame(kSize);
    if (!mem) return Fail("no free memory near the game's code");
    for (int i = 0; i < 6; ++i)
        if (!BuildDetour(d[i], mem + kPer * i)) {
            FreeOwnCode(mem);
            return Fail("a stub is out of reach");
        }
    DWORD old;
    if (!VirtualProtect(mem, kSize, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, kSize);
    g.push = reinterpret_cast<PushFn>(d[0].tramp);
    g.pop = reinterpret_cast<PopFn>(d[1].tramp);
    for (int k = 0; k < kNumSetters; ++k) g.set[k] = reinterpret_cast<SetFn>(d[2 + k].tramp);
    g.tick = reinterpret_cast<TickFn>(d[5].tramp);
    g.origExec = reinterpret_cast<ExecFn>(g.s.exec);
    // the entries first (each inert until a push is held / an open runs), the command's slot last
    uint8_t saved[6][16];
    for (int i = 0; i < 6; ++i) {
        memcpy(saved[i], d[i].fn, d[i].steal);
        if (!WriteCode(d[i].fn, std::span<const uint8_t>(d[i].bytes, d[i].steal))) {
            for (int j = 0; j < i; ++j) WriteCode(d[j].fn, std::span<const uint8_t>(saved[j], d[j].steal));
            FreeOwnCode(mem);
            return Fail("could not write an entry (another mod's hook there?)");
        }
    }
    if (!WritePointer(g.s.execSlot, reinterpret_cast<void*>(&ExecHook))) {
        for (int j = 0; j < 6; ++j) WriteCode(d[j].fn, std::span<const uint8_t>(saved[j], d[j].steal));
        FreeOwnCode(mem);
        return Fail("could not write the command's vtable slot (another mod's hook there?)");
    }
    g.mem = mem;
    g.installed = true;
    Log("[mapsplit] installed: map open handler exe+0x%llX (command Execute exe+0x%llX), held call exe+0x%llX -> context push "
        "exe+0x%llX, pop exe+0x%llX, setters exe+0x%llX / 0x%llX / 0x%llX, UMG player tick exe+0x%llX (+0x%X / +0x%X / +0x%X)",
        static_cast<unsigned long long>(g.s.handler - game.base), static_cast<unsigned long long>(g.s.exec - game.base),
        static_cast<unsigned long long>(g.s.siteCall - game.base), static_cast<unsigned long long>(g.s.push - game.base),
        static_cast<unsigned long long>(g.s.pop - game.base), static_cast<unsigned long long>(g.s.set[0] - game.base),
        static_cast<unsigned long long>(g.s.set[1] - game.base), static_cast<unsigned long long>(g.s.set[2] - game.base),
        static_cast<unsigned long long>(g.s.tick - game.base), g.s.tickComp, g.s.tickFlags, g.s.tickStatus);
    return true;
}

void SetMapOpenSplit(int mode, int marginMs)
{
    if (mode) mode = 1;
    mode = std::clamp(mode, 0, 3);
    g_marginUs.store(std::clamp(marginMs, 0, 10) * 1000, std::memory_order_relaxed);
    const int was = g_mode.exchange(g.installed ? mode : 0, std::memory_order_relaxed);
    if (was != g_mode.load(std::memory_order_relaxed)) {
        g.disarmed = false;  // a new switch re-arms (read on the game thread at the next open)
        Log("[mapsplit] MapOpenSplit=%d (%s)", g_mode.load(), mode == 0 ? "map opens as stock" : mode == 1 ? "split when it removes a red frame or, with AMD's frame generation on, makes the first one clearly shorter"
                                                                : mode == 2 ? "lab: every eligible open split"
                                                                            : "lab verify: every other open split, logged");
    }
}

// MapOpenSplitIcons: live, 0 / 1 (a split that holds its push now keeps the value it began with)
void SetMapOpenSplitIcons(int on)
{
    const int v = on ? 1 : 0;
    if (g_icons.exchange(v) != v) Log("[mapsplit] MapOpenSplitIcons=%d (the markers of a split open are built %s)", v,
                                      v ? "with the held marker attach, after the first frame was drawn" : "at the end of the first frame's pairing run");
}

// npc_pacing.cpp's frame-rate cap hook, before the cap's wait (game thread): frame 1 is handed to the renderer
__declspec(noinline) void MapOpenSplitFrameEdge()  // not inlined: the self-test finds its call in MaxTickRateHook
{
    if (!g.installed) return;
    uint64_t busy = 0;
    FrameElapsed(&busy);
    if (g.fadeFrame && FrameNo() >= g.fadeFrame) g.fadeFrame = 0;  // frame 2 ended: the fades run on (carried time added)
    Measure(busy);
    ++g.edges;
    int32_t named = -1, freeze = -1;
    if (ReadMenuFreeze(&named, &freeze) && freeze == 1 && named == 0) g.afterLoad = true;  // a loading screen: the icons are dropped
    g.edgePending = true;
}
// ... after LedgerSleepBegin, before the cap's wait: the replay (review S3-5: not in the ledger's or the gate's frame-1 time)
__declspec(noinline) void MapOpenSplitEdgeReplay(uint64_t movedUs, uint64_t picturesUs)
{
    if (!g.installed) return;
    if (g.held) {
        Replay(kAtEdge);
        g.rec.movedUs = movedUs, g.rec.picturesUs = picturesUs, g.rec.replayUs += movedUs + picturesUs;  // (ran just before: in frame 2's time, review mapmarginrev S3-5)
        g.moved.Add(movedUs + picturesUs);
    }
    g.edgePending = false;
}
// FrameRun's start, before its frame number moves (fallback when the cap hook did not run; with the install refused
// without the cap hook (review S3-1) it only catches a tick whose cap hook was skipped)
__declspec(noinline) void MapOpenSplitFrameStart()
{
    g.edgePending = false;
    if (g.held) Replay(kAtFrameStart);
}
// RunSessionHook: another pairing session is about to run on the game thread
__declspec(noinline) void MapOpenSplitBeforeSession()
{
    if (g.held && !g.inReplay) Replay(kAtSession);
}

void LogMapOpenSplitStats()
{
    if (!g.installed) return;
    const uint64_t sp = st_splits.exchange(0), sk = st_stock.exchange(0);
    uint64_t rp[kNumPoints];
    for (int i = 0; i < kNumPoints; ++i) rp[i] = st_replays[i].exchange(0);
    const uint64_t dr = st_drops.exchange(0), mm = st_mismatch.exchange(0), fh = st_fadeHeld.exchange(0), ne = st_noEnd.exchange(0);
    if (!sp && !sk && !dr && !mm) return;
    Log("[mapsplit] opens split %llu, stock (key on) %llu; replays at the frame edge %llu, frame start %llu, push %llu, pop %llu, "
        "session %llu, no end %llu; dropped %llu; reorder mismatches %llu; fade ticks held %llu",
        static_cast<unsigned long long>(sp), static_cast<unsigned long long>(sk), static_cast<unsigned long long>(rp[kAtEdge]),
        static_cast<unsigned long long>(rp[kAtFrameStart]), static_cast<unsigned long long>(rp[kAtPush]),
        static_cast<unsigned long long>(rp[kAtPop]), static_cast<unsigned long long>(rp[kAtSession]), static_cast<unsigned long long>(ne),
        static_cast<unsigned long long>(dr), static_cast<unsigned long long>(mm), static_cast<unsigned long long>(fh));
    const uint64_t i1 = st_iconsF1.exchange(0), i2 = st_iconsReplay.exchange(0), ie = st_iconsEarly.exchange(0), ip = st_iconsPassed.exchange(0),
                   ig = st_iconsGone.exchange(0);
    if (sp)
        Log("[mapsplit] split opens' map icons: built in the first frame %llu, in the replay %llu; MapOpenSplitIcons %d: lists built early %llu, "
            "readers let through %llu, lists of a closed map let go %llu",
            static_cast<unsigned long long>(i1), static_cast<unsigned long long>(i2), g_icons.load(), static_cast<unsigned long long>(ie),
            static_cast<unsigned long long>(ip), static_cast<unsigned long long>(ig));
}

// ---- self-test seams ----
void MapOpenSplitTestSetup(const MapOpenSplitTestFakes& f)
{
    g = State{};
    g.installed = true;
    g.s.handler = static_cast<uint8_t*>(f.handler);
    g.s.siteRet = nullptr;
    g.origExec = reinterpret_cast<ExecFn>(f.exec);
    g.push = reinterpret_cast<PushFn>(f.push);
    g.pop = reinterpret_cast<PopFn>(f.pop);
    for (int k = 0; k < kNumSetters; ++k) {
        g.set[k] = reinterpret_cast<SetFn>(f.set[k]);
        g.s.setOff[k] = f.setOff[k];
    }
    g.tick = reinterpret_cast<TickFn>(f.tick);
    g.s.tickComp = f.tickComp, g.s.tickFlags = f.tickFlags, g.s.tickStatus = f.tickStatus;
    g.testAnyCaller = true;
    g.testIdentity = f.identity;
    g.testInput = f.input;
    g.testFrameClock = f.frameClock;
    g.afterLoad = false;
    g.nLayout = NameId{0x77, 0};
}
void MapOpenSplitTestSetIdentity(int identity, int input) { g.testIdentity = identity, g.testInput = input; }
void* MapOpenSplitTestHook(int which)
{
    switch (which) {
    case 0: return reinterpret_cast<void*>(&ExecHook);
    case 1: return reinterpret_cast<void*>(&PushHook);
    case 2: return reinterpret_cast<void*>(&PopHook);
    case 3: return reinterpret_cast<void*>(kSetHooks[kHud]);
    case 4: return reinterpret_cast<void*>(kSetHooks[kReticle]);
    case 5: return reinterpret_cast<void*>(kSetHooks[kVis]);
    case 6: return reinterpret_cast<void*>(&TickHook);
    default: return nullptr;
    }
}
MapOpenSplitTestState MapOpenSplitTestRead()
{
    MapOpenSplitTestState t{};
    t.held = g.held;
    t.disarmed = g.disarmed;
    t.fadeFrame = g.fadeFrame;
    t.fadeHeld = g.fadeHeld;
    t.lastPoint = g.rec.point;
    t.opens = g.opens;
    t.iconsF1 = g.rec.iconsF1.entries;
    t.iconsReplay = g.rec.iconsReplay.entries;
    t.iconsEarly = g.rec.wait.early;
    return t;
}
MapOpenSplitPrediction MapOpenSplitTestPredict(uint64_t t1, bool afterLoad)
{
    OpenRec r{};
    r.afterLoad = afterLoad;
    if (afterLoad) r.shown = g.testShown >= -1 ? g.testShown : -1, r.notReady = Ready(r.shown, 0, &r.need, &r.have, &r.local);
    return Predict(t1, r);
}
void MapOpenSplitTestAfterLoad(int ready, int need, int have)  // the next open is the first after a loading screen; ready -1 = ask MapIconsReady
{
    g.afterLoad = true;
    g.testReady = ready, g.testNeed = need, g.testHave = have;
}
void MapOpenSplitTestShown(int shown, bool local) { g.testShown = shown, g.testLocal = local; }
const char* MapOpenSplitTestNotReady() { return g.rec.notReady; }
void MapOpenSplitTestSampleLoad(uint64_t rest, uint64_t push, uint64_t icons, uint64_t b2)
{
    g.rLoad.Add(rest), g.pLoad.Add(push), g.iconsLoad.Add(icons), g.b2Load.Add(b2);
}
bool MapOpenSplitTestWorth(const MapOpenSplitPrediction& p, uint64_t marginUs, int fg) { return Worth(p, marginUs, fg) == kWhyOff; }
uint64_t MapOpenSplitTestIconUsLoad(int need, int have, bool local) { return IconUsLoad(nullptr, need, have, local, false); }
bool MapOpenSplitTestCounts(const MapOpenSplitPrediction& p, uint64_t marginUs, int fg) { return CountsAsRefusal(Worth(p, marginUs, fg), p); }
bool MapOpenSplitTestPrint(uint64_t shell, uint64_t page, uint64_t map) { return PrintAllowed(shell, page, map); }
uint64_t MapOpenSplitTestStockMapPrint() { return kPrints[0].map; }
// MapIconAhead, before the session's first opening: the pages behind questPage, their map widgets and their marker classes are the
// game's own (the map part of the allow-list). fnameFind: FName's constructor (used when MapOpenSplit is not installed). Game thread.
bool MapOpenSplitMapStock(const void* questPage, void* fnameFind)
{
    if (!g.fname) g.fname = reinterpret_cast<FNameFn>(fnameFind);
    if (!questPage || !g.fname) return false;
    NamesReady();  // makes the names asked below; a missing one gives no print
    const uint64_t map = MapPrint(static_cast<const uint8_t*>(questPage));
    for (const PrintPair& p : kPrints)
        if (p.map && p.map == map) return true;
    return false;
}
void MapOpenSplitTestMoved(uint64_t* replayUs, uint64_t* movedUs) { *replayUs = g.rec.replayUs, *movedUs = g.rec.movedUs; }
void MapOpenSplitTestMovedSample(uint64_t us) { g.moved.Add(us); }
void MapOpenSplitTestFg(int fg) { g.testFg = fg; }
int MapOpenSplitTestWhy() { return g.rec.why; }
// one measured open: split or stock, its rest, push and icon times (the rings as the hooks fill them, MapOpenSplitIcons on)
void MapOpenSplitTestSample(bool split, uint64_t rest, uint64_t push, uint64_t icons)
{
    (split ? g.rSplit : g.rStock).Add(rest);
    g.pKept.Add(push), g.icons.Add(icons);
}
void MapOpenSplitTestRefused(bool byPrediction) { NoteRefused(byPrediction, false); }
void MapOpenSplitTestRefusedLoad(bool byPrediction) { NoteRefused(byPrediction, true); }
void* MapOpenSplitTestDetour(uint8_t* fn, size_t steal, void* hook, uint8_t* mem)
{
    Detour d{fn, steal, hook};
    if (steal < 5 || steal > 16 || !BuildDetour(d, mem)) return nullptr;
    FlushInstructionCache(GetCurrentProcess(), mem, 48);  // test memory stays writable (the next test block shares its page)
    if (!WriteCode(fn, std::span<const uint8_t>(d.bytes, steal))) return nullptr;
    return d.tramp;
}
void MapOpenSplitTestOff()
{
    g = State{};
    g_mode.store(0);
    g_icons.store(0);
}

}  // namespace opf
