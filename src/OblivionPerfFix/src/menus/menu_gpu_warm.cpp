// MenuGpuWarm (S-108, worker gpuwarm 2026-12-10; public default 0 until measured and reviewed): the graphics card is kept
// at its working clock while a player menu is open or closes, so the world's first frames after the menu are not drawn by
// a card that is still waking up.
//
// What the game does (measured 2026-12-06, findings tag menustrat-m1): while a player menu (inventory, magic, map, pause,
// character; their background is a small "preview box" scene) is open the card has little to draw, and the graphics
// driver lowers its clock within about 2 s (3150 -> 1580-2100 MHz on the dev PC's RX 9070 XT at 4K FSR Performance). After
// the close the driver needs 0.6-1.2 s to raise it again: the world's first frame then takes 1.7 times its normal GPU time
// and the next 8-52 frames miss the 60 fps cap. A busy card in the menu has no such tail (findings gpuwarm, g1 / g2).
//
// The fix: a GPU load that draws nothing keeps the card at its working clock. It is UE's own console variable
// r.AOGlobalDistanceFieldForceFullUpdate (UE 5.3 GlobalDistanceField.cpp, ECVF_RenderThreadSafe; the global distance field
// is rebuilt in full each frame instead of only the clipmaps due: the same field in the menu's static box scene, about
// 5.7 ms more GPU work per frame at 4K at a slowed clock).
//   Mode 1: from 0.5 s after a player menu with the preview box opens (and four busy samples), resting (no load) after 5 s
//   without input (any input action with a value of at least 0.25; a close press counts); measured g2: slow frames after
//   inventory / pause / map closes 8 / 32 / 52 -> 0 / 0 / 5.
//   Mode 3: only from the close press (Tab / pad Menu = IA_UI_Specific_PlayerMenu_CloseMenu, Esc / pad B =
//   IA_UI_Generic_Back; 0.29-0.33 s before the world; 1.5 s cap): as good after the inventory, only partly after pause
//   and map (their menus let the clock fall to its lowest state; 0.3 s is too short).
//   Mode 2 (lab only, measured worse): from the old engine's close message (the end of the close animation).
// The variable goes back to the value found (at the priority it had) at the old engine's close message (player menu,
// pause menu, container exit, book close: 22-67 ms before the world, too short for the driver to lower the clock), so the
// world's first frame updates the field as stock does; a world frame without such a message turns it off too. The close
// message also ends the box state until the next preview-box open, so a box menu closed back into a conversation (which
// draws the world) gets no load; so does a named freeze that ends while another still holds (any menu over a conversation).
// Equivalence: the picture is the same: in the menu frames the view is the static preview box, where a full update
// computes the field the partial update keeps. Nothing is ticked, delayed or skipped; no input waits; no frame is added.
// The cost is GPU work (energy) while a menu is open and in use (mode 1) or during the close animation (mode 3).
// Self-limiting and fail-closed: no load without the GPU frame time (mode 1 and 3) or without the input hook (mode 3;
// mode 1 then warms only up to 5 s after the open); not started when the menu's last frames left the card at 80 % busy
// or more (GPU frame time against the game thread's frame period, averaged from 0.5 s after the open), dropped if six
// frames in a row then need more than 95 % once 0.75 s passed (the clock had time to rise). A value set above the
// Engine.ini priority (console, command line) is left alone.
//
// How: counting stubs at the entries of the old engine's close handlers (found by byte pattern and their scope-name
// strings "VT_R_VPlayerMenuHandlersATO::CloseMenu", "VT_R_VContainerMenuHandlersATO::ClickExit",
// "VT_R_VBookMenuHandlersATO::ClickCloseButton"; the pause menu's close as the one `xor ecx,ecx; jmp <close>`), an input
// stub at UEnhancedPlayerInput::ProcessActionMappingEvent (UE 5.3 EnhancedPlayerInput.cpp; every input action's update,
// real keys and injected input alike); the lab build also counts Altar's legacy CloseMenu (stamp only). The game thread's
// per-frame hook of MenuOpenFlashFix (UGameViewportClient::ProcessScreenShots, after the frame's scene was sent to the
// render thread) reads the counters, the freeze state (a named freeze = a menu) and RequestCapture (a player menu with the
// preview box opened) and sets the variable; a render-thread-safe change takes effect in render-command order, i.e. from
// the next frame. Start-up only (the version.dll route; needs MenuOpenFlashFix's hooks), then live.
#include "common.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace opf {
bool ReadMenuFreeze(int32_t* namedFreezes, int32_t* mode);  // loading/fade_hook.cpp

namespace {

// VPlayerMenuHandlersATO::CloseMenu (exe+0x656F990): push rbx; sub rsp,30h; movzx ebx,dl; lea rcx,[scope]; call; nop;
// mov dl,1; xor ecx,ecx; call; test rax,rax; je; test bl,bl; je +5; call; movzx ecx,bl; call <close>
constexpr const char* kCloseAto =
    "40 53 48 83 EC 30 0F B6 DA 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 B2 01 33 C9 E8 ?? ?? ?? ?? 48 85 C0 74 ?? 84 DB 74 05 "
    "E8 ?? ?? ?? ?? 0F B6 CB E8 ?? ?? ?? ??";
constexpr size_t kScopeLea = 9, kCloseCall = 0x30, kCloseMoved = 6;  // push rbx; sub rsp,30h
constexpr char kScopeName[] = "VT_R_VPlayerMenuHandlersATO::CloseMenu";
// The pause menu's close handler (exe+0x656FA00): xor ecx,ecx; jmp <close>
constexpr size_t kPauseLen = 7;
// Altar's legacy CloseMenu(int) implementation (exe+0x4917520; lab stamp): its prologue
constexpr const char* kLegacyClose =
    "48 89 5C 24 10 48 89 6C 24 18 56 57 41 54 41 56 41 57 48 83 EC 30 48 8B F9 33 D2 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B C8 E8 ?? ?? ?? ?? 48 8D B0 00 01 00 00 E8";
constexpr size_t kLegacyMoved = 5;  // mov [rsp+10h],rbx
// UEnhancedPlayerInput::ProcessActionMappingEvent (exe+0x3934550; UE 5.3 EnhancedPlayerInput.cpp): every input action's
// update of the frame, real keys and injected input alike (this, Action, DeltaTime, bGamePaused, const FInputActionValue&
// RawKeyValue, EKeyEvent KeyEvent, Modifiers, Triggers). Its prologue up to FTriggerStateTracker's initial state.
constexpr const char* kActionEvent =
    "48 8B C4 48 89 50 10 55 57 41 54 48 8D 68 C1 48 81 EC F0 00 00 00 48 89 58 08 48 8B DA 4C 89 70 E0 4C 8B F1 4C 89 78 D8 "
    "44 0F 29 48 98 44 0F 28 CA E8 ?? ?? ?? ?? 48 8B F8 C7 44 24 30 00 00 00 00 45 32 D2 C7 44 24 34 00 00 01 00";
constexpr size_t kActionMoved = 7;  // mov rax,rsp; mov [rax+10h],rdx
// pins that the stub's stack slots are this build's: cmp byte [rbp+6Fh],r10b (KeyEvent = entry rsp+30h, rbp = rsp-3Fh)
// and mov rax,[rbp+67h] (the value pointer = entry rsp+28h), within 0x200 bytes of the entry
constexpr const char* kPinKeyEvent = "44 38 55 6F";
constexpr const char* kPinValue = "48 8B 45 67";
// the container / barter menu's exit and the book's close (old-engine handlers of the same shape: push rbx; sub rsp,30h;
// mov rbx,rcx; lea rcx,[scope name])
constexpr const char* kHandler = "40 53 48 83 EC 30 48 8B D9 48 8D 0D";
constexpr char kExitName[] = "VT_R_VContainerMenuHandlersATO::ClickExit";
constexpr char kBookName[] = "VT_R_VBookMenuHandlersATO::ClickCloseButton";
// the input actions that close a player menu (gpuwarm g2 2026-12-10, the game's input mapping contexts read live): Tab and the
// pad's Menu button = IA_UI_Specific_PlayerMenu_CloseMenu (what the bench injects); Esc and the pad's B = IA_UI_Generic_Back
// (closes the menu from its top level; inside a sub-page it goes back one step: then the 1.5 s cap ends the load); the container
// and barter menu's E / Tab = IA_UI_Specific_ContainerMenu_Close (its pad close is B)
const wchar_t* const kPressNames[] = {L"IA_UI_Specific_PlayerMenu_CloseMenu", L"IA_UI_Generic_Back", L"IA_UI_Specific_ContainerMenu_Close"};
constexpr int kPressSlots = 4;
constexpr size_t kPressStubMax = 192;

constexpr wchar_t kCvarName[] = L"r.AOGlobalDistanceFieldForceFullUpdate";
constexpr uint32_t kSetByMask = 0xFF000000u, kSetBySystemSettingsIni = 0x04000000u, kRenderThreadSafe = 0x20u;
constexpr size_t kGetFlags = 0x18, kSet = 0x80, kGetInt = 0x90, kFindVar = 0xB8;
constexpr int64_t kMenuDelayUs = 500000;    // mode 1: from 0.5 s after the open (the open's own long frames are over)
constexpr int64_t kSettleUs = 500000;       // the busy averages skip the open's first 0.5 s (the map's ~200 ms open frames)
constexpr int64_t kRestUs = 5000000;        // mode 1 rests (no load) after 5 s without input; any input starts it again
constexpr int64_t kSignalCapUs = 1500000;   // modes 2 / 3: at most 1.5 s after the close request or press (no close followed)
constexpr int64_t kAbortGraceUs = 750000;   // the abort rule waits until the clock had time to rise (M1: 0.6-0.9 s)
constexpr double kStartBusy = 0.80, kAbortBusy = 0.95;
// the abort's leaky count: +1 per late frame, -1 per other frame; at 30 the load goes. A page switch inside a menu (the map
// tab's first frames: 8 late frames in g3, which the old "6 in a row" rule took for a busy card) stays below it; a card that
// stays late reaches it in 0.5 s (every frame late) to ~1.5 s (two of three)
constexpr int kAbortScore = 30, kPostFrames = 64, kMaxFindTries = 600;

using GetFlagsFn = uint32_t (*)(void*);
using GetIntFn = int32_t (*)(void*);
using SetFn = void (*)(void*, const wchar_t*, uint32_t);
using FindCvarFn = void* (*)(void* manager, const wchar_t* name, bool trackFrequentCalls);

alignas(64) volatile uint64_t g_sig[kMenuGpuWarmSignals] = {};  // written by the entry stubs (lock inc); [3] = g_press.press
const char* const kSigName[kMenuGpuWarmSignals] = {"close", "pause", "legacy", "press", "exit", "book"};
constexpr uint32_t kCloseMsgMask = 1u | 2u | 16u | 32u;  // the old engine's close messages (player menu, pause, exit, book)
uint8_t* g_sites[kMenuGpuWarmSignals] = {};
// read and written by the input stub: the close actions' FNames (ComparisonIndex, Number; all ones = none), a press of one
// of them (KeyEvent Actuated, a non-zero value) and any action actuated or held with a non-zero value (input at all)
constexpr uint64_t kNoPressName = ~0ull;  // an empty close-action slot (all ones)
struct PressBlock {  // 8-byte aligned (lock inc); alignas(64) on the variable
    volatile uint64_t names[kPressSlots];
    volatile uint64_t press;
    volatile uint64_t input;
};
alignas(64) PressBlock g_press = {{kNoPressName, kNoPressName, kNoPressName, kNoPressName}, 0, 0};
using FNameFn = uint32_t* (*)(uint32_t* out, const wchar_t* name, int findType);
FNameFn g_fname = nullptr;
int g_namesFound = 0, g_nameTries = 0;
bool g_inputHooked = false;  // the input stub is in: input times known (else mode 1 never rests, mode 3 has no press)
constexpr int kPressNameCount = static_cast<int>(sizeof kPressNames / sizeof kPressNames[0]);
static_assert(kPressNameCount <= kPressSlots, "press slots");
bool g_installed = false;
std::atomic<int> g_key{0};
std::atomic<uint32_t> g_sigMask{3};       // lab: which signals start mode 2 (1 close, 2 pause, 4 legacy)
std::atomic<bool> g_warmMgr{false};       // the monitor thread has looked up the console manager
std::atomic<uint32_t> g_boxOpens{0};      // RequestCapture calls (player menu with the preview box)
const volatile uint32_t* g_gpuCycles = nullptr;
double g_cycleMs = 0;

void** VTable(void* obj) { return *static_cast<void***>(obj); }

// ---- the variable
struct Var {
    void* c = nullptr;
    bool gaveUp = false, ours = false, leftAloneLogged = false;
    int findTries = 0, failures = 0;
    int32_t replaced = 0;
    uint32_t replacedPri = 0;
};
Var g_var;

uint32_t Flags(void* c) { return reinterpret_cast<GetFlagsFn>(VTable(c)[kGetFlags / 8])(c); }
int32_t Int(void* c) { return reinterpret_cast<GetIntFn>(VTable(c)[kGetInt / 8])(c); }
void SetInt(void* c, int32_t v, uint32_t pri)
{
    wchar_t text[16];
    swprintf(text, 16, L"%d", v);
    reinterpret_cast<SetFn>(VTable(c)[kSet / 8])(c, text, pri);
}

bool FindVar()
{
    if (g_var.c) return true;
    if (g_var.gaveUp || !g_warmMgr.load(std::memory_order_acquire)) return false;
    void** const slot = SeparableSkinConsoleManager();
    void* const manager = slot ? *slot : nullptr;
    if (manager) {
        void* const c = reinterpret_cast<FindCvarFn>(VTable(manager)[kFindVar / 8])(manager, kCvarName, false);
        if (c) {
            const uint32_t f = Flags(c);
            const int32_t v = Int(c);
            if (!(f & kRenderThreadSafe) || v < 0 || v > 16) {
                Log("[gpuwarm] %ls (flags %08X, value %d) does not look as expected: MenuGpuWarm unavailable", kCvarName, f, v);
                g_var.gaveUp = true;
                return false;
            }
            g_var.c = c;
            Log("[gpuwarm] found %ls = %d (priority %u)", kCvarName, v, (f & kSetByMask) >> 24);
            return true;
        }
    }
    if (++g_var.findTries >= kMaxFindTries) {
        Log("[gpuwarm] %ls not found: MenuGpuWarm unavailable", kCvarName);
        g_var.gaveUp = true;
    }
    return false;
}

// -> true when the variable holds our 1 afterwards
bool VarOn(uint64_t* leftAlone)
{
    if (!FindVar()) return false;
    void* const c = g_var.c;
    const uint32_t pri = Flags(c) & kSetByMask;
    const int32_t now = Int(c);
    if (g_var.ours) return now == 1;
    if (now != 0) { ++*leftAlone; return false; }  // already forced on by someone else: nothing to add
    if (pri > kSetBySystemSettingsIni) {
        if (!g_var.leftAloneLogged) {
            g_var.leftAloneLogged = true;
            Log("[gpuwarm] %ls is set at priority %u (above Engine.ini): left alone", kCvarName, pri >> 24);
        }
        ++*leftAlone;
        return false;
    }
    if (g_var.failures >= 3) return false;
    g_var.replaced = now;
    g_var.replacedPri = pri;
    SetInt(c, 1, pri);
    g_var.ours = Int(c) == 1;
    if (!g_var.ours && ++g_var.failures >= 3)
        Log("[gpuwarm] %ls: Set has no effect (reads %d, priority %u): not tried again", kCvarName, Int(c), pri >> 24);
    return g_var.ours;
}

void VarOff()
{
    if (!g_var.ours || !g_var.c) return;
    g_var.ours = false;
    void* const c = g_var.c;
    // only while it still holds our value at our priority (a later change by someone else stays)
    if (Int(c) == 1 && (Flags(c) & kSetByMask) == g_var.replacedPri) SetInt(c, g_var.replaced, g_var.replacedPri);
}

// ---- the per-frame state machine (game thread)
struct Close {
    int64_t openUs = 0, sigUs[kMenuGpuWarmSignals] = {}, warmUs = 0, offUs = 0, playUs = 0, inputUs = 0;
    uint32_t frames = 0, warmFrames = 0, rests = 0;
    int key = 0;  // MenuGpuWarm at the world's first frame
    bool box = false, gated = false, aborted = false, skipped = false;  // skipped: the variable was not ours to set
    bool boxSeen = false;      // a preview-box open in this menu stretch (box itself ends at a close message)
    uint32_t freezeDrops = 0;  // named freezes that ended inside the stretch (a menu over a conversation closed)
    double menuGpu = 0, menuPeriod = 0;
};
struct St {
    bool inMenu = false, warm = false, armed = false, pressed = false;  // armed: mode 2's request seen; pressed: a close press
    int64_t lastUs = 0, armUs = 0, pressUs = 0, warmStartUs = 0;
    uint64_t lastSig[kMenuGpuWarmSignals] = {}, lastInput = 0;
    uint32_t lastBox = 0;
    double gpuEma = 0, periodEma = 0;
    int emaN = 0, late = 0, lastNamed = 0;
    Close cur;
    // after the menu: the world's first frames' GPU times
    int post = -1;
    float postGpu[kPostFrames] = {};
    Close done;
    uint64_t closes = 0, warmed = 0, warmFrames = 0, gated = 0, aborted = 0, leftAlone = 0, sets = 0, rests = 0;
    uint64_t logged = 0;
} g;

void LogClose(const Close& c, const float* gpu, int n)
{
    float first = 0;
    for (int i = 0; i < std::min(n, 8); ++i) first = std::max(first, gpu[i]);
    float steady = 0;
    if (n >= kPostFrames) {
        float tmp[kPostFrames - 40];
        int m = 0;
        for (int i = 40; i < kPostFrames; ++i) tmp[m++] = gpu[i];
        std::sort(tmp, tmp + m);
        steady = tmp[m / 2];
    }
    char sig[200];
    int k = 0;
    for (int i = 0; i < kMenuGpuWarmSignals && k < static_cast<int>(sizeof sig) - 32; ++i) {
        if (c.sigUs[i]) k += snprintf(sig + k, sizeof sig - k, "%s%s %.0f ms", i ? ", " : "", kSigName[i], (c.playUs - c.sigUs[i]) / 1000.0);
        else k += snprintf(sig + k, sizeof sig - k, "%s%s -", i ? ", " : "", kSigName[i]);
    }
    (void)c;
    (void)first;
    (void)steady;
    (void)sig;
    (void)k;
}

bool SetWarm(bool on)
{
    if (on == g.warm) return true;
    if (on) {
        if (!VarOn(&g.leftAlone)) return false;
        ++g.sets;
        g.warm = true;
        g.cur.warmUs = g.lastUs;
        g.warmStartUs = g.lastUs;
        g.late = 0;
        ++g.warmed;
    } else {
        g.warm = false;
        g.cur.offUs = g.lastUs;
        if (g_var.ours) ++g.sets;
        VarOff();
    }
    return true;
}

// one game-thread frame: state 0 play, 1 menu, 2 other (loading, unknown); sig = the close counters (close, pause, legacy,
// press); input = the any-input counter; gpuMs < 0 = unknown. key: 1 the whole menu (rests after 5 s without input), 2 (lab)
// from the old engine's close request, 3 from the close press.
void Step(int64_t nowUs, int state, int named, const uint64_t* sig, uint64_t input, uint32_t boxOpens, float gpuMs, int key,
          uint32_t mask)
{
    const int64_t period = g.lastUs ? nowUs - g.lastUs : 0;
    g.lastUs = nowUs;
    // the world's first frames after a close: their GPU times (the engine's reading lags 1-3 frames)
    if (g.post >= 0) {
        if (state == 0 && g.post < kPostFrames) {
            g.postGpu[g.post++] = gpuMs > 0 ? gpuMs : 0;
            if (g.post == kPostFrames) { LogClose(g.done, g.postGpu, g.post); g.post = -1; }
        } else {
            LogClose(g.done, g.postGpu, g.post);
            g.post = -1;
        }
    }
    if (state == 1) {
        if (!g.inMenu) {
            g.inMenu = true;
            g.armed = g.pressed = false;
            g.cur = Close{};
            g.cur.openUs = g.cur.inputUs = nowUs;  // the open was input
            g.emaN = 0;
            g.late = 0;
            for (int i = 0; i < kMenuGpuWarmSignals; ++i) g.lastSig[i] = sig[i];
            g.lastInput = input;
            g.cur.box = g.cur.boxSeen = boxOpens != g.lastBox;
            g.lastNamed = named;
        }
        if (boxOpens != g.lastBox) g.cur.box = g.cur.boxSeen = true;
        g.lastBox = boxOpens;
        // a named freeze that ends while another holds (a repair, recharge, spell-purchase, training or barter menu over a
        // conversation closing back into it): the same as a close message for modes 1 / 3 (the conversation draws the world)
        if (named < g.lastNamed && key != 2) {
            g.cur.box = false;
            g.pressed = false;
            ++g.cur.freezeDrops;
        }
        g.lastNamed = named;
        ++g.cur.frames;
        if (input != g.lastInput) {  // without the input hook: the open only (mode 1 ends 5 s after it)
            g.lastInput = input;
            g.cur.inputUs = nowUs;
        }
        for (int i = 0; i < kMenuGpuWarmSignals; ++i)
            if (sig[i] != g.lastSig[i]) {
                g.lastSig[i] = sig[i];
                g.cur.sigUs[i] = nowUs;  // the latest
                if (i == 3) {  // a close press: the latest counts (an earlier Back may only have left a sub-page)
                    g.pressUs = nowUs;
                    g.pressed = true;
                } else if (i < 3 && ((mask >> i) & 1)) {
                    g.armUs = nowUs;
                    g.armed = true;
                }
                // the old engine's close message (end of the close animation; the world follows in 1-4 frames): modes 1 / 3
                // drop the load now, so the world's first frame updates the field as stock does, and the box state ends
                // (a box menu closed back into a conversation, which draws the world, gets no load) until the next open
                if (((kCloseMsgMask >> i) & 1) && key != 2) {
                    g.cur.box = false;
                    g.pressed = false;
                }
            }
        // the card's load in the menu without ours: GPU ms against the game thread's frame period, from 0.5 s after the
        // open (the open's own long frames, e.g. the map's ~200 ms ones, would make a fast card look busy)
        if (!g.warm && period > 0 && period < 100000 && gpuMs > 0 && nowUs - g.cur.openUs >= kSettleUs) {
            const double a = g.emaN < 8 ? 1.0 / (g.emaN + 1) : 0.125;
            g.gpuEma += (gpuMs - g.gpuEma) * a;
            g.periodEma += (period / 1000.0 - g.periodEma) * a;
            ++g.emaN;
        }
        const bool pressLive = g.pressed && nowUs - g.pressUs < kSignalCapUs;
        bool want = false;
        if (key == 1)  // the whole menu, resting after 5 s without input (a close press always counts)
            want = g.cur.box && nowUs - g.cur.openUs >= kMenuDelayUs && (nowUs - g.cur.inputUs < kRestUs || pressLive) &&
                   (g.emaN >= 4 || pressLive || nowUs - g.cur.openUs >= 4 * kMenuDelayUs);  // the busy gate's samples
        else if (key == 2)  // lab: from the old engine's close request (measured: too late)
            want = g.armed && nowUs - g.armUs < kSignalCapUs;
        else if (key >= 3)  // from the close press
            want = g.cur.box && pressLive;
        if (gpuMs < 0 && key != 2) want = false;  // fail closed: no GPU frame time, no busy gate, no load
        if (want && !g.warm && !g.cur.gated && !g.cur.aborted && !g.cur.skipped) {
            if (g.emaN >= 4 && g.gpuEma >= kStartBusy * g.periodEma) {
                g.cur.gated = true;
                ++g.gated;
            } else {
                g.cur.menuGpu = g.gpuEma;
                g.cur.menuPeriod = g.periodEma;
                if (!SetWarm(true)) g.cur.skipped = true;
            }
        } else if (!want && g.warm) {
            if (key == 1 && g.cur.box) {
                ++g.cur.rests;
                ++g.rests;
            }
            SetWarm(false);
        }
        if (g.warm) {
            ++g.cur.warmFrames;
            ++g.warmFrames;
            // a card the load makes late: after the clock had time to rise, frames above 95 % of the period, counted with
            // a leak (kAbortScore) so a short spike does not end it
            if (nowUs - g.warmStartUs >= kAbortGraceUs && gpuMs > 0 && g.periodEma > 0 && gpuMs > kAbortBusy * g.periodEma) {
                if (++g.late >= kAbortScore) {
                    g.cur.aborted = true;
                    ++g.aborted;
                    SetWarm(false);
                }
            } else if (g.late > 0) --g.late;
        }
        return;
    }
    // not a menu: the load goes now (the world's first frame was already sent; from the next one on it is gone)
    if (g.warm) SetWarm(false);
    if (g.inMenu) {
        g.inMenu = false;
        g.lastBox = boxOpens;
        if (state == 0 && (g.cur.boxSeen || g.cur.sigUs[0] || g.cur.sigUs[1] || g.cur.sigUs[4] || g.cur.sigUs[5] || g.cur.warmFrames)) {
            g.cur.playUs = nowUs;
            g.cur.key = key;
            if (!g.cur.menuGpu) { g.cur.menuGpu = g.gpuEma; g.cur.menuPeriod = g.periodEma; }
            g.done = g.cur;
            g.post = 0;
            ++g.closes;
            if (gpuMs > 0) g.postGpu[g.post++] = gpuMs;
        }
    }
}

// ---- entry stubs
// stub: mov rax, counter; lock inc qword [rax]; <moved bytes>; jmp [rip+0]; dq resume (rax is a scratch register at a
// function's entry: no argument, no return value yet)
size_t BuildStub(uint8_t* out, volatile uint64_t* counter, const uint8_t* moved, size_t movedLen, const void* resume)
{
    size_t n = 0;
    out[n++] = 0x48;
    out[n++] = 0xB8;
    const uint64_t c = reinterpret_cast<uint64_t>(counter);
    memcpy(out + n, &c, 8);
    n += 8;
    static const uint8_t inc[] = {0xF0, 0x48, 0xFF, 0x00};
    memcpy(out + n, inc, sizeof inc);
    n += sizeof inc;
    memcpy(out + n, moved, movedLen);
    n += movedLen;
    static const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(out + n, jmp, sizeof jmp);
    n += sizeof jmp;
    memcpy(out + n, &resume, 8);
    n += 8;
    return n;
}

// The input stub at ProcessActionMappingEvent's entry (rcx this, rdx Action, [rsp+28h] const FInputActionValue*, byte
// [rsp+30h] EKeyEvent: 0 None, 1 Actuated, 2 Held). Only rax and r11 (volatile, no argument) and the flags are used:
//   test rdx,rdx / jz M; cmp byte [rsp+30h],0 / jz M; mov rax,[rsp+28h]; test rax,rax / jz M
//   per component c of X, Y, Z: mov r11,[rax+c]; add r11,r11; shr r11,53; cmp r11d,3FDh / jae B (the last one: jb M)
//                                                                            ; |c| >= 0.25 (the biased exponent): a released
//                                                                            ; key (0) or a resting pad stick's raw drift is no input
//   B: mov rax,block; lock inc qword [rax+28h]                               ; input
//   cmp byte [rsp+30h],1 / jne M; mov r11,[rdx+18h]                          ; a press edge: the action's FName
//   cmp r11,[rax] / je H; cmp r11,[rax+8] / je H; cmp r11,[rax+10h] / je H; cmp r11,[rax+18h] / jne M
//   H: lock inc qword [rax+20h]                                              ; a close press
//   M: <moved bytes>; jmp [rip+0]; dq resume
size_t BuildPressStub(uint8_t* out, PressBlock* block, const uint8_t* moved, size_t movedLen, const void* resume)
{
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> b) { for (uint8_t x : b) out[n++] = x; };
    size_t toM[16], nm = 0, toH[4], nh = 0;
    // short jcc (rel8) to the close-name hits and the exponent tests' B; to M (more than 127 bytes on) a near jcc (rel32)
    auto jcc = [&](uint8_t op, size_t* list, size_t& cnt) {
        if (list == toM) {
            out[n++] = 0x0F;
            out[n++] = static_cast<uint8_t>(op + 0x10);
            list[cnt++] = n;
            n += 4;
        } else {
            out[n++] = op;
            list[cnt++] = n;
            out[n++] = 0;
        }
    };
    put({0x48, 0x85, 0xD2});                     // test rdx,rdx
    jcc(0x74, toM, nm);
    put({0x80, 0x7C, 0x24, 0x30, 0x00});         // cmp byte [rsp+30h],0
    jcc(0x74, toM, nm);
    put({0x48, 0x8B, 0x44, 0x24, 0x28});         // mov rax,[rsp+28h]
    put({0x48, 0x85, 0xC0});                     // test rax,rax
    jcc(0x74, toM, nm);
    size_t toB[2], nb = 0;
    for (int c = 0; c < 3; ++c) {
        if (c == 0) put({0x4C, 0x8B, 0x18});                                // mov r11,[rax]
        else put({0x4C, 0x8B, 0x58, static_cast<uint8_t>(8 * c)});         // mov r11,[rax+8c]
        put({0x4D, 0x01, 0xDB});                                            // add r11,r11 (drop the sign)
        put({0x49, 0xC1, 0xEB, 0x35});                                      // shr r11,53 (the biased exponent)
        put({0x41, 0x81, 0xFB, 0xFD, 0x03, 0x00, 0x00});                    // cmp r11d,3FDh (0.25 = 2^-2)
        if (c < 2) jcc(0x73, toB, nb);                                      // jae B
        else jcc(0x72, toM, nm);                                            // jb M
    }
    const size_t bpos = n;
    for (size_t i = 0; i < nb; ++i) out[toB[i]] = static_cast<uint8_t>(bpos - (toB[i] + 1));
    put({0x48, 0xB8});                           // mov rax,imm64
    const uint64_t b = reinterpret_cast<uint64_t>(block);
    memcpy(out + n, &b, 8);
    n += 8;
    put({0xF0, 0x48, 0xFF, 0x40, 0x28});         // lock inc qword [rax+28h]
    put({0x80, 0x7C, 0x24, 0x30, 0x01});         // cmp byte [rsp+30h],1
    jcc(0x75, toM, nm);
    put({0x4C, 0x8B, 0x5A, 0x18});               // mov r11,[rdx+18h]
    put({0x4C, 0x3B, 0x18});                     // cmp r11,[rax]
    jcc(0x74, toH, nh);
    put({0x4C, 0x3B, 0x58, 0x08});
    jcc(0x74, toH, nh);
    put({0x4C, 0x3B, 0x58, 0x10});
    jcc(0x74, toH, nh);
    put({0x4C, 0x3B, 0x58, 0x18});
    jcc(0x75, toM, nm);
    const size_t h = n;
    put({0xF0, 0x48, 0xFF, 0x40, 0x20});         // lock inc qword [rax+20h]
    const size_t m = n;
    for (size_t i = 0; i < nm; ++i) {
        const int32_t rel = static_cast<int32_t>(m - (toM[i] + 4));
        memcpy(out + toM[i], &rel, 4);
    }
    for (size_t i = 0; i < nh; ++i) out[toH[i]] = static_cast<uint8_t>(h - (toH[i] + 1));
    memcpy(out + n, moved, movedLen);
    n += movedLen;
    put({0xFF, 0x25, 0, 0, 0, 0});
    memcpy(out + n, &resume, 8);
    n += 8;
    return n;
}

// fn's first `patchLen` bytes -> jmp to the stub `build` writes at stubMem (+ int3 fill)
template <typename Build>
bool PatchWith(uint8_t* fn, size_t patchLen, uint8_t* stubMem, size_t stubMax, Build build)
{
    if (patchLen < 5 || patchLen > 16) return false;
    uint8_t buf[256];
    const size_t n = build(buf);  // built aside first: its size is checked before the shared page is written
    if (n > stubMax || n > sizeof buf) return false;
    DWORD old;
    // the stubs share one page: writable while this one is written (an earlier stub made it read-only)
    if (!VirtualProtect(stubMem, stubMax, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(stubMem, buf, n);
    if (!VirtualProtect(stubMem, stubMax, PAGE_EXECUTE_READ, &old)) return false;
    FlushInstructionCache(GetCurrentProcess(), stubMem, n);
    const int64_t rel = stubMem - (fn + 5);
    if (rel != static_cast<int32_t>(rel)) return false;
    uint8_t patch[16];
    patch[0] = 0xE9;
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    for (size_t i = 5; i < patchLen; ++i) patch[i] = 0xCC;
    return WriteCode(fn, std::span<const uint8_t>(patch, patchLen));
}

// fn's first `patchLen` bytes -> jmp stub (+ int3 fill); the stub counts and runs `moved`, then goes on at `resume`
bool PatchEntry(uint8_t* fn, size_t patchLen, const uint8_t* moved, size_t movedLen, const void* resume, volatile uint64_t* counter,
                uint8_t* stubMem)
{
    if (movedLen > 24) return false;
    return PatchWith(fn, patchLen, stubMem, 64, [&](uint8_t* out) { return BuildStub(out, counter, moved, movedLen, resume); });
}
bool PatchPress(uint8_t* fn, PressBlock* block, uint8_t* stubMem)
{
    uint8_t moved[kActionMoved];
    memcpy(moved, fn, kActionMoved);
    return PatchWith(fn, kActionMoved, stubMem, kPressStubMax,
                     [&](uint8_t* out) { return BuildPressStub(out, block, moved, kActionMoved, fn + kActionMoved); });
}

}  // namespace

// the one old-engine handler of kHandler's shape whose scope name is `name`, or null
uint8_t* FindScopeHandler(const GameModule& game, const char* name, size_t nameLen)
{
    uint8_t* found = nullptr;
    int n = 0;
    for (uint8_t* h : FindAll(game.text, ParsePattern(kHandler))) {
        const uint8_t* const scope = RipTarget(h + 9, 3, 7);
        if (!game.rdata.Contains(scope) || !game.rdata.Contains(scope + nameLen) || memcmp(scope, name, nameLen + 1) != 0) continue;
        found = h;
        ++n;
    }
    return n == 1 ? found : nullptr;
}

// ProcessActionMappingEvent by its prologue, with the stack-slot pins; null when not exactly one or a pin is missing
uint8_t* FindActionEvent(const GameModule& game)
{
    const auto hits = FindAll(game.text, ParsePattern(kActionEvent));
    if (hits.size() != 1) return nullptr;
    uint8_t* const f = hits[0];
    if (!game.text.Contains(f + 0x200)) return nullptr;
    const Section body{f, f + 0x200};
    if (FindAll(body, ParsePattern(kPinKeyEvent)).empty() || FindAll(body, ParsePattern(kPinValue)).empty()) return nullptr;
    return f;
}

bool MenuGpuWarmDiscover(const GameModule& game, uint8_t** closeAto, uint8_t** closePause, uint8_t** legacyClose)
{
    *closeAto = *closePause = *legacyClose = nullptr;
    const auto hits = FindAll(game.text, ParsePattern(kCloseAto));
    if (hits.size() != 1) {
        Log("[gpuwarm] the player menu's close handler not found (%zu matches): the menus' close messages are not counted", hits.size());
        return false;
    }
    uint8_t* const h = hits[0];
    const uint8_t* const scope = RipTarget(h + kScopeLea, 3, 7);
    if (!game.rdata.Contains(scope) || !game.rdata.Contains(scope + sizeof kScopeName - 1) ||
        memcmp(scope, kScopeName, sizeof kScopeName) != 0) {
        Log("[gpuwarm] the close handler's scope name is not \"%s\": the menus' close messages are not counted", kScopeName);
        return false;
    }
    const uint8_t* const close = RipTarget(h + kCloseCall, 1, 5);
    // the pause menu's close: the one 16-byte aligned `xor ecx,ecx; jmp <close>` after int3 padding
    uint8_t* pause = nullptr;
    int n = 0;
    for (uint8_t* p : FindAll(game.text, ParsePattern("CC 33 C9 E9"))) {
        uint8_t* const f = p + 1;
        if ((reinterpret_cast<uintptr_t>(f) & 15) || RipTarget(f + 2, 1, 5) != close) continue;
        pause = f;
        ++n;
    }
    if (n != 1) {
        Log("[gpuwarm] the pause menu's close handler not found (%d candidates): the menus' close messages are not counted", n);
        return false;
    }
    const auto legacy = FindAll(game.text, ParsePattern(kLegacyClose));
    *closeAto = h;
    *closePause = pause;
    *legacyClose = legacy.size() == 1 ? legacy[0] : nullptr;  // stamp only: optional
    return true;
}

// The old engine's four close messages counted (player menu, pause menu, container / barter exit, book): MenuGpuWarm and
// MenuCloseCapSkip (npc_pacing.cpp) both read the counters, so they are installed once, by whichever key comes first.
// The first two are required, the other two optional (their site stays null).
bool InstallMenuCloseMessages(bool beforeGameCode)
{
    static bool tried = false;
    if (tried) return g_sites[0] != nullptr;
    if (!beforeGameCode) return false;
    tried = true;
    const GameModule& game = Game();
    uint8_t *ato = nullptr, *pause = nullptr, *legacy = nullptr;
    if (!MenuGpuWarmDiscover(game, &ato, &pause, &legacy)) return false;
    uint8_t* const mem = AllocNearGame(0x100);
    if (!mem) {
        Log("[gpuwarm] no free memory near the game's code: the menus' close messages are not counted");
        return false;
    }
    const uint8_t* const close = RipTarget(pause + 2, 1, 5);
    uint8_t movedAto[kCloseMoved], movedPause[2] = {0x33, 0xC9};
    memcpy(movedAto, ato, kCloseMoved);
    bool ok = PatchEntry(ato, kCloseMoved, movedAto, kCloseMoved, ato + kCloseMoved, &g_sig[0], mem);
    if (ok) ok = PatchEntry(pause, kPauseLen, movedPause, 2, close, &g_sig[1], mem + 0x40);
    if (!ok) {
        Log("[gpuwarm] could not patch the close handlers: the menus' close messages are not counted");
        return false;
    }
    g_sites[0] = ato;
    g_sites[1] = pause;
    uint8_t* const exitH = FindScopeHandler(game, kExitName, sizeof kExitName - 1);
    uint8_t* const bookH = FindScopeHandler(game, kBookName, sizeof kBookName - 1);
    uint8_t movedExit[kCloseMoved], movedBook[kCloseMoved];
    if (exitH) memcpy(movedExit, exitH, kCloseMoved);
    if (bookH) memcpy(movedBook, bookH, kCloseMoved);
    if (exitH && PatchEntry(exitH, kCloseMoved, movedExit, kCloseMoved, exitH + kCloseMoved, &g_sig[4], mem + 0x80)) g_sites[4] = exitH;
    if (bookH && PatchEntry(bookH, kCloseMoved, movedBook, kCloseMoved, bookH + kCloseMoved, &g_sig[5], mem + 0xC0)) g_sites[5] = bookH;
    return true;
}

// The four counters' sum (any thread): a change is a new close message.
uint64_t MenuCloseMessages() { return g_sig[0] + g_sig[1] + g_sig[4] + g_sig[5]; }
// Which are counted: 1 player menu, 2 pause menu, 4 container / barter exit, 8 book
int MenuCloseMessageSites() { return (g_sites[0] ? 1 : 0) | (g_sites[1] ? 2 : 0) | (g_sites[4] ? 4 : 0) | (g_sites[5] ? 8 : 0); }

bool InstallMenuGpuWarm(bool beforeGameCode, bool perFrameHook)
{
    if (g_installed) return true;
    if (!beforeGameCode) {
        Log("[gpuwarm] can only be installed at start-up (loaded late here): MenuGpuWarm not installed");
        return false;
    }
    if (!perFrameHook) {
        Log("[gpuwarm] needs MenuOpenFlashFix's per-frame hook (MenuOpenFlashFix=1): MenuGpuWarm not installed");
        return false;
    }
    if (!FindFreezeSubsystem()) {
        Log("[gpuwarm] the freeze subsystem was not found: MenuGpuWarm not installed");
        return false;
    }
    const GameModule& game = Game();
    if (!InstallMenuCloseMessages(beforeGameCode)) {
        Log("[gpuwarm] the menus' close messages are not counted: MenuGpuWarm not installed");
        return false;
    }
    uint8_t* const ato = g_sites[0];
    uint8_t* const pause = g_sites[1];
    uint8_t* const mem = AllocNearGame(0x1C0);
    if (!mem) {
        Log("[gpuwarm] no free memory near the game's code: MenuGpuWarm not installed");
        return false;
    }
    // the container / barter exit and the book's close: their close messages end the load and the box state; optional
    if (!g_sites[4] || !g_sites[5])
        Log("[gpuwarm] the container exit (%s) / book close (%s) handler not found: those closes end the load at the world instead",
            g_sites[4] ? "found" : "not found", g_sites[5] ? "found" : "not found");
    // the close press (mode 3) and input at all (mode 1's rest): every input action's update; optional (fail closed)
    uint8_t* const act = FindActionEvent(game);
    g_fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    if (act && g_fname && PatchPress(act, &g_press, mem + 0x100)) {
        g_inputHooked = true;
        g_sites[3] = act;
    } else {
        Log("[gpuwarm] the input actions' update (%s) or FName's constructor (%s) not found: no close press (mode 3 "
            "unavailable), mode 1 only up to 5 s after a menu opens", act ? "found" : "not found or not this build's",
            g_fname ? "found" : "not found");
    }
    g_gpuCycles = FindGpuFrameTime();
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_cycleMs = 1000.0 / static_cast<double>(f.QuadPart);
    g_installed = true;
    Log("[gpuwarm] close handlers exe+0x%llX (player menu) and exe+0x%llX (pause menu) counted%s; input actions' update "
        "exe+0x%llX%s; GPU frame time %s: r.AOGlobalDistanceFieldForceFullUpdate held while a player menu is open or closes (MenuGpuWarm)",
        static_cast<unsigned long long>(ato - game.base), static_cast<unsigned long long>(pause - game.base),
        g_sites[2] ? ", legacy CloseMenu (lab stamp)" : "",
        static_cast<unsigned long long>(g_sites[3] ? g_sites[3] - game.base : 0), g_inputHooked ? " (close press, input)" : " not hooked",
        g_gpuCycles ? "read" : "not found (no load: modes 1 and 3 need it)");
    return true;
}

// Monitor thread, once per second: 0 off, 1 the whole menu (rests after 5 s without input), 2 (lab) from the old engine's
// close request, 3 from the close press. signalMask: which close signals
// start mode 2 (1 player menu, 2 pause menu, 4 legacy CloseMenu).
void SetMenuGpuWarm(int mode, int signalMask)
{
    if (mode < 0) mode = 0;
    if (mode > 3) mode = 3;
    if (mode && g_installed && !g_warmMgr.load(std::memory_order_relaxed)) {
        SeparableSkinConsoleManager();  // the console manager's search never runs on the game thread
        g_warmMgr.store(true, std::memory_order_release);
    }
    g_sigMask.store(static_cast<uint32_t>(signalMask > 0 ? signalMask & 7 : 3), std::memory_order_relaxed);
    g_key.store(g_installed ? mode : 0, std::memory_order_relaxed);
}

// RequestCapture (game thread, the open frame of a player menu with the preview box)
void MenuGpuWarmMenuOpened() { g_boxOpens.fetch_add(1, std::memory_order_relaxed); }

// after a fault: one try to put our value back (in its own guard), then the variable is not touched again
void PutBackAfterFault()
{
    __try { VarOff(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_var.ours = false;
    g.warm = false;
}

// Game thread, every frame, after the frame's scene was sent (menu_open_flash.cpp's ProcessScreenShots hook)
void MenuGpuWarmGameThreadFrame()
{
    if (!g_installed) return;
    // also with the key at 0 (installed: public builds only when on at start-up, lab builds always): the close lines then
    // record the stock close (signal times, the world's first GPU frames) for A/B
    const int key = g_key.load(std::memory_order_relaxed);
    int32_t named = -1, mode = -1;
    const bool known = ReadMenuFreeze(&named, &mode);
    const int state = !known ? 2 : named > 0 ? 1 : mode == 0 ? 0 : 2;
    float gpu = -1;
    if (g_gpuCycles) {
        __try { gpu = static_cast<float>(*g_gpuCycles * g_cycleMs); } __except (EXCEPTION_EXECUTE_HANDLER) { gpu = -1; }
    }
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    static double usPerTick = 0;
    if (usPerTick == 0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        usPerTick = 1e6 / static_cast<double>(f.QuadPart);
    }
    // the close actions' names, once they exist (FNAME_Find; the input assets load with the first map)
    if (g_inputHooked && g_namesFound < kPressNameCount && g_nameTries == 36000)  // about 10 min of frames
        Log("[gpuwarm] close press: %d of %d input action names not found (a game update renamed them?): those keys start no load",
            kPressNameCount - g_namesFound, kPressNameCount);
    if (g_inputHooked && g_namesFound < kPressNameCount && g_nameTries++ % 60 == 0) {
        for (int i = 0; i < kPressNameCount; ++i) {
            if (g_press.names[i] != kNoPressName) continue;
            uint32_t n[2] = {0, 0};
            __try { g_fname(n, kPressNames[i], 0); } __except (EXCEPTION_EXECUTE_HANDLER) { n[0] = 0; }
            if (n[0]) {
                g_press.names[i] = n[0] | static_cast<uint64_t>(n[1]) << 32;
                ++g_namesFound;
                Log("[gpuwarm] close press: input action %ls known (name %u)", kPressNames[i], n[0]);
            }
        }
    }
    uint64_t sig[kMenuGpuWarmSignals];
    for (int i = 0; i < kMenuGpuWarmSignals; ++i) sig[i] = g_sig[i];
    sig[3] = g_press.press;
    __try {
        Step(static_cast<int64_t>(t.QuadPart * usPerTick), state, named, sig, g_press.input, g_boxOpens.load(std::memory_order_relaxed),
             gpu, key, g_sigMask.load(std::memory_order_relaxed));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("[gpuwarm] fault while setting the console variable: MenuGpuWarm off");
        g_installed = false;
        PutBackAfterFault();
    }
}

void LogMenuGpuWarmStats()
{
    if (!g_installed) return;
    const uint64_t sum = g.closes + g.warmed + g.gated + g.aborted + g.leftAlone + g_sig[0] + g_sig[1] + g_sig[2] + g_sig[4] + g_sig[5] +
                         g_press.press;
    if (sum == g.logged) return;
    g.logged = sum;
    Log("[gpuwarm] MenuGpuWarm=%d: closes %llu, warmed %llu (%llu frames), gated %llu, aborted %llu, rested %llu, left alone %llu, "
        "sets %llu; close messages %llu / %llu / %llu / exit %llu / book %llu, close presses %llu",
        g_key.load(), static_cast<unsigned long long>(g.closes), static_cast<unsigned long long>(g.warmed),
        static_cast<unsigned long long>(g.warmFrames), static_cast<unsigned long long>(g.gated),
        static_cast<unsigned long long>(g.aborted), static_cast<unsigned long long>(g.rests),
        static_cast<unsigned long long>(g.leftAlone), static_cast<unsigned long long>(g.sets), static_cast<unsigned long long>(g_sig[0]),
        static_cast<unsigned long long>(g_sig[1]), static_cast<unsigned long long>(g_sig[2]), static_cast<unsigned long long>(g_sig[4]),
        static_cast<unsigned long long>(g_sig[5]), static_cast<unsigned long long>(g_press.press));
}

// ---- self-test
size_t MenuGpuWarmTestBuildStub(uint8_t* out, volatile uint64_t* counter, const uint8_t* moved, size_t movedLen, const void* resume)
{
    return BuildStub(out, counter, moved, movedLen, resume);
}
bool MenuGpuWarmTestPatch(uint8_t* fn, size_t patchLen, const uint8_t* moved, size_t movedLen, const void* resume,
                          volatile uint64_t* counter, uint8_t* stubMem)
{
    return PatchEntry(fn, patchLen, moved, movedLen, resume, counter, stubMem);
}
void MenuGpuWarmTestSetup(void* fakeCvar)
{
    g = St{};
    g_var = Var{};
    g_var.c = fakeCvar;
    g_installed = true;
    g_inputHooked = true;
    g_warmMgr.store(true);
}
void MenuGpuWarmTestStep(int64_t nowUs, int state, int named, const uint64_t* sig, uint64_t input, uint32_t boxOpens, float gpuMs,
                         int key, uint32_t mask)
{
    Step(nowUs, state, named, sig, input, boxOpens, gpuMs, key, mask);
}
size_t MenuGpuWarmTestPressPatch(uint8_t* fn, uint8_t* stubMem, uint64_t closeName, uint64_t* press, uint64_t* input)
{
    static PressBlock b;
    if (fn) {
        b = PressBlock{{closeName, kNoPressName, kNoPressName, kNoPressName}, 0, 0};
        if (!PatchPress(fn, &b, stubMem)) return 0;
        uint8_t tmp[256];
        return BuildPressStub(tmp, &b, fn, kActionMoved, fn);  // its size
    }
    *press = b.press;
    *input = b.input;
    return 1;
}
uint8_t* MenuGpuWarmTestFindActionEvent(const GameModule& game) { return FindActionEvent(game); }
void MenuGpuWarmTestFindHandlers(const GameModule& game, uint8_t** exitH, uint8_t** bookH)
{
    *exitH = FindScopeHandler(game, kExitName, sizeof kExitName - 1);
    *bookH = FindScopeHandler(game, kBookName, sizeof kBookName - 1);
}
bool MenuGpuWarmTestWarm() { return g.warm; }
uint64_t MenuGpuWarmTestRests() { return g.rests; }
void MenuGpuWarmTestCounts(uint64_t* closes, uint64_t* warmed, uint64_t* gated, uint64_t* aborted, uint64_t* leftAlone)
{
    *closes = g.closes;
    *warmed = g.warmed;
    *gated = g.gated;
    *aborted = g.aborted;
    *leftAlone = g.leftAlone;
}
void MenuGpuWarmTestReset()
{
    g = St{};
    g_var = Var{};
    g_installed = false;
    g_inputHooked = false;
}

}  // namespace opf
