// The menu's character (S-051 / S-071, worker menufigure 2026-12-23): one owner for the refresh call three keys use, and
// MenuFigureKeepCloth (default 0): the cloth of a piece the menu's character still wears is not built again at every menu opening.
//
// ---- the shared call ----
// The Blueprint-callable RefreshAppearance(uint8 flags) (exec thunk exe+0x46B2B10) ends in the virtual call [rax+0AA8h] (exe+0x46B2B7E).
// MenuPreviewRefreshOnce and AppearanceRefreshCloth used to replace these 6 bytes each on its own: the second one found them changed and
// stayed off. Now this file finds and writes the call once, when the first key that needs it is installed (all keys 0: nothing is written):
//   the call > stub (hands over the character, the flags and the script frame) > MenuPreviewRefreshOnce, if installed: hold, replace or run
//   > RunFigureRefresh: is this the menu's character (MenuFigureKeepCloth) > the cloth window (cloth_register.cpp) > the game's own function.
// Before MenuPreviewRefreshOnce comes TabPageAhead's rule ("the page change's refresh" below).
// Every refresh that really runs takes the last three steps, also one MenuPreviewRefreshOnce held or moved to the frame's end.
//
// ---- MenuFigureKeepCloth ----
// Stock: at every menu opening the refresh runs each worn piece's OnAttachedToPhenotype, and the cloth pieces' Blueprint calls
// RecreateClothSimulationProxy, though the piece, its cloth asset and its settings are those of the last opening. The rebuild only drops
// the cloth's simulation (UChaosClothComponent::RecreateClothSimulationProxy, exe+0x53CD090) and makes an equal one: no mesh, material or
// visibility is written by it. The old one is still there between two openings (the pieces are suspended, not removed).
// With 1 that rebuild is left out when the part's simulation was built from exactly what the part holds now (ClothInputs below, its
// scale, the same component), and the kept simulation is started again as a new one starts. UE 5.3.2, FClothSimulationProxy's constructor
// (ClothSimulationProxy.cpp) after it has made the objects: Cloth->Reset(); Context->Fill(component, 0); Solver->Update(0). Restart()
// below does the same on the kept one, after waiting for a running step (the destructor waits for it as well):
//   the solver's place and rotation as at the constructor's start (SetLocalSpaceLocation with reset), each cloth's reset request, Fill, Update(0)
//     (puts every point on the present pose, no speed; the old animation normals follow, which the first step's own reset leaves alone);
//   the solver's and the evolution's clock to 0 (a new one starts there; rounding of a long-lived clock never builds up);
//   the simulation data given to the drawing side emptied: until the first step the piece is drawn as plain skinned mesh, as with a new one;
//   SimulationTime 0: the step's own "first step" sign, which resets everything once more on the pose of that step.
// Lab builds can compare the restarted simulation with a new one made at the same moment.
// Anything else is built as in the game: an asset, physics asset, settings, scale or component that differs, a part built earlier in the
// same refresh, a character that is not BP_InventoryPlayer_C (a mod's), a part that is not on that character, a site not found.
// Inside its refreshes the key also opens ClothRegisterLite's window (as AppearanceRefreshCloth does for every caller), so the parts that
// do get built cost less (identical). It needs ClothRegisterLite=3.
// Lab 2: the cloth is not started again but goes on from where it hung; each cloth gets the engine's one-step teleport request.
#include "common.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace opf {
uint64_t NpcPacingNowUs();  // npc_pacing.cpp

namespace {

// the exec thunk: rbx = Stack, rdi = this; the flags byte read from the script, then mov rcx,rdi; mov rax,[rdi]; call [rax+slot]
constexpr char kExec[] =
    "48 89 5C 24 10 57 48 83 EC 20 48 8B DA C6 44 24 30 00 48 8B F9 E8 ?? ?? ?? ?? 48 83 7B 20 00 48 8B CB 74 10 48 8B 53 18 "
    "4C 8D 44 24 30 E8 ?? ?? ?? ?? EB 1C 4C 8B 83 88 00 00 00 48 8D 54 24 30 49 8B 40 18 48 89 83 88 00 00 00 E8 ?? ?? ?? ?? "
    "48 8B 43 20 33 C9 0F B6 54 24 30 48 85 C0 0F 95 C1 48 03 C8 48 89 4B 20 48 8B CF 48 8B 07 FF 90 ?? ?? 00 00 48 8B 5C 24 38";
constexpr size_t kExecCall = 0x6E;

// ---- the cloth proxy's own code (build 19115871); each pattern exactly once, and the offsets used below are the ones it spells out ----
// The constructor's end (exe+0x53C5FB8): MaxDeltaTime proxy+0E4h, component +58h, context +60h; Fill(context, component, 0, max, false, null);
// solver +78h; Update(solver, context's DeltaTime at +0).
constexpr char kTail[] =
    "F3 0F 10 9F E4 00 00 00 0F 57 D2 48 8B 57 58 48 8B 4F 60 48 C7 44 24 28 00 00 00 00 C6 44 24 20 00 E8 ?? ?? ?? ?? "
    "48 8B 47 60 48 8B 4F 78 F3 0F 10 08 E8";
constexpr size_t kTailFill = 33, kTailUpdate = 50;
// The constructor's place (exe+0x53C5B54): SetLocalSpaceLocation(solver, context+30h, true); solver+290h / +2A0h = context+10h / +20h.
constexpr char kPlace[] =
    "48 8B 47 60 48 8D 55 ?? 48 8B 4F 78 41 B0 01 0F 10 48 30 F2 0F 10 40 40 0F 11 4D ?? F2 0F 11 45 ?? 0F 11 4D ?? F2 0F 11 45 ?? "
    "E8 ?? ?? ?? ?? 48 8B 47 60 48 8B 4F 78 0F 10 40 10 0F 10 48 20 0F 11 81 90 02 00 00 0F 11 89 A0 02 00 00";
constexpr size_t kPlaceCall = 42;
// The constructor's Cloth->Reset() (exe+0x53C5F27): cloth+44h = 1; then the statistics proxy+0C8h.
constexpr char kReset[] = "48 8B 0C D8 C6 41 44 01 B9 28 00 00 00 44 87 AF C8 00 00 00";
// CompleteParallelSimulation_GameThread (exe+0x53C9590): the running step's reference at proxy+0; none: returns; else waits for it, drops the
// reference and ends with WriteSimulationData(proxy) (exe+0x53CF250; the call right after this file's second pattern).
constexpr char kWait[] = "4C 8B DC 41 56 48 83 EC 70 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 60 48 83 39 00 4C 8B F1 0F 84 28 01 00 00";
constexpr char kWaitEnd[] = "F0 0F C1 71 38 83 FE 01 75 05 E8 ?? ?? ?? ?? 49 8B CE E8";
constexpr size_t kWaitEndWrite = 18, kWaitSize = 0x161;
// WriteSimulationData empties CurrentSimulationData (proxy+8, r14 = proxy) with this call, three times in its first 0x100 bytes.
constexpr char kEmpty[] = "49 8D 4E 08 E8";
// Solver::Update after its steps (exe+0x53C04A2): Time (solver+2B8h) = the evolution's (solver+68h) time (+690h).
constexpr char kClock[] =
    "48 8B 47 68 44 0F 28 44 24 70 0F 28 BC 24 80 00 00 00 0F 28 B4 24 90 00 00 00 8B 88 90 06 00 00 89 8F B8 02 00 00";
// The step (exe+0x53CEAC0): SimulationTime (proxy+0DCh) read (exe+0x53CEB1E), equal to 0 = reset; written at the step's end, before the
// cloths (proxy+90h) are read for the statistics.
constexpr char kFirst[] =
    "8B 83 DC 00 00 00 45 0F 57 C0 F2 4C 0F 2A 84 24 ?? ?? 00 00 66 0F 6E F0 F2 44 0F 59 05 ?? ?? ?? ?? 90 48 8B 4B 60 "
    "80 B9 91 00 00 00 00 75 0A 0F 2E F7 74 05 40 32 F6 EB 03 40 B6 01";
constexpr char kStepEnd[] = "87 83 DC 00 00 00 8B C1 87 83 CC 00 00 00 87 8B D0 00 00 00 48 8B 8B 90 00 00 00";
// Tick_GameThread: a cache switches the solver off (solver+408h = 0); a new solver is on.
constexpr char kSolverOff[] = "48 8B 47 78 C6 80 08 04 00 00 00 0F 57 C0 0F 2F F0";
// Fill copies the component's world transform (+260h): the scale from +2A0h.
constexpr char kScale[] = "0F 10 86 A0 02 00 00 0F 11 47 50 0F 10 8E B0 02 00 00 0F 11 4F 60";

constexpr size_t kPxTask = 0x00, kPxData = 0x08, kPxComp = 0x58, kPxCtx = 0x60, kPxModel = 0x68, kPxSolver = 0x78, kPxCloths = 0x90,
                 kPxTime = 0xDC, kPxTeleported = 0xE0, kPxMaxDt = 0xE4;  // (+0E0h: read in the step, between the two the patterns give)
constexpr size_t kCtxRot = 0x10, kCtxLoc = 0x30, kSolEvo = 0x68, kSolRot = 0x290, kSolTime = 0x2B8, kSolOn = 0x408, kEvoTime = 0x690;
constexpr size_t kClothReset = 0x44, kClothTeleport = 0x45;  // the pair is checked by FrozenClothStretchFix's patterns too
constexpr size_t kCompScale = 0x2A0;

// UE 5.3: UObject, UStruct, FProperty; FUObjectItem (24 bytes: object, flags, cluster, serial)
constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kStructProps = 0x50, kFieldNext = 0x18, kFieldName = 0x20, kPropOffset = 0x44;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // Garbage, Unreachable, PendingKill

using FNameFn = uint64_t* (*)(uint64_t* out, const wchar_t* name, int findType);
using VirtualFn = void (*)(void* self, uint32_t flags);

struct Site {
    uint8_t* call = nullptr;
    uint32_t slot = 0;
    bool patched = false;
} g_site;
FigureOuterFn g_outer = nullptr;  // MenuPreviewRefreshOnce's rule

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
template <class T> T At(const uint8_t* p, size_t off) { T v; memcpy(&v, p + off, sizeof v); return v; }
const uint8_t* Ptr(const void* p, size_t off)
{
    const uint8_t* v = nullptr;
    return p && Rd(static_cast<const uint8_t*>(p) + off, &v) ? v : nullptr;
}

// ---- MenuFigureKeepCloth: state ----
FigureClothFns g_fn;
bool g_keepReady = false;  // everything found
std::atomic<int> g_keep{0}, g_watch{0}, g_verify{0};  // the last two: lab

struct Part {  // what a cloth part's simulation was built from (16: a character wears a few; the oldest one goes)
    ClothInputs in;
    int32_t index, serial;  // the component's in GUObjectArray
    double scale[3];
    uint32_t refresh;  // the refresh it was built in (0: outside one)
};
constexpr int kMaxParts = 16;
struct State {
    FNameFn fname = nullptr;
    uint8_t* objArray = nullptr;
    uint64_t nFigure = 0, nParent = 0;
    int32_t parentOff = -1;  // AActor::ParentComponent (the child actor component that owns the actor)
    Part parts[kMaxParts] = {};
    int next = 0;
    uint8_t* cur = nullptr;  // the menu's character whose refresh runs now, on `tid`
    DWORD tid = 0;
    uint32_t serial = 0;     // refreshes of the menu's character
} s;
SRWLOCK g_partsLock = SRWLOCK_INIT;  // s.parts, s.next: builds are the game thread's, but nothing here relies on it
std::atomic<uint64_t> st_refreshes{0}, st_kept{0}, st_waited{0}, st_noRecord{0}, st_changed{0}, st_scale{0}, st_again{0}, st_refused{0};

bool LookUp(uint64_t& n, const wchar_t* text)
{
    if (!n && s.fname) s.fname(&n, text, 0);  // FNAME_Find: none until the name exists
    return n != 0;
}
// {index, serial} of a live object in GUObjectArray; false = not there, or destroyed
bool Weak(const void* obj, int32_t* index, int32_t* serial)
{
    int32_t i = -1, num = 0, flags = 0;
    if (!s.objArray || !Rd(static_cast<const uint8_t*>(obj) + kObjIndex, &i) || !Rd(s.objArray + 0x24, &num) || i < 0 || i >= num) return false;
    const uint8_t* const chunk = Ptr(Ptr(s.objArray, 0x10), static_cast<size_t>(i >> 16) * 8);
    const uint8_t* const item = chunk ? chunk + static_cast<size_t>(i & 0xFFFF) * 24 : nullptr;
    *index = i;
    return item && Ptr(item, 0) == obj && Rd(item + 8, &flags) && !(flags & kItemDead) && Rd(item + 16, serial);
}
// the live object of a weak pointer {index, serial}, or nullptr
const uint8_t* FromWeak(int32_t index, int32_t serial)
{
    int32_t num = 0, have = 0, i = -1;
    if (!s.objArray || !Rd(s.objArray + 0x24, &num) || index < 0 || index >= num || !serial) return nullptr;
    const uint8_t* const chunk = Ptr(Ptr(s.objArray, 0x10), static_cast<size_t>(index >> 16) * 8);
    const uint8_t* const obj = chunk ? Ptr(chunk, static_cast<size_t>(index & 0xFFFF) * 24) : nullptr;
    return obj && Weak(obj, &i, &have) && i == index && have == serial ? obj : nullptr;
}
// AActor::ParentComponent's offset (a property of AActor: the same for every actor)
int32_t ParentOffset(const uint8_t* actor)
{
    if (s.parentOff >= 0 || !LookUp(s.nParent, L"ParentComponent")) return s.parentOff;
    const uint8_t* cls = Ptr(actor, kObjClass);
    for (int d = 0; cls && d < 32; ++d, cls = Ptr(cls, kStructSuper)) {
        const uint8_t* p = Ptr(cls, kStructProps);
        for (int i = 0; p && i < 4096; ++i, p = Ptr(p, kFieldNext)) {
            uint64_t n = 0;
            int32_t off = 0;
            if (Rd(p + kFieldName, &n) && n == s.nParent) return Rd(p + kPropOffset, &off) && off > 0 && off < 0x1000 && !(off & 3) ? s.parentOff = off : -1;
        }
    }
    return -1;
}
bool IsFigure(const uint8_t* actor)
{
    uint64_t n = 0;
    const uint8_t* const cls = Ptr(actor, kObjClass);
    return cls && LookUp(s.nFigure, L"BP_InventoryPlayer_C") && Rd(cls + kObjName, &n) && n == s.nFigure;
}
// The menu's character a cloth component belongs to: its actor is the character, or a child actor of it (at most 4 up); else nullptr.
const uint8_t* FigureOf(const uint8_t* comp)
{
    const uint8_t* actor = Ptr(comp, kObjOuter);
    for (int d = 0; actor && d < 5; ++d) {
        if (IsFigure(actor)) return actor;
        const int32_t off = ParentOffset(actor);
        int32_t w[2] = {-1, 0};
        if (off < 0 || !Rd(actor + off, &w)) return nullptr;
        actor = Ptr(FromWeak(w[0], w[1]), kObjOuter);  // the child actor component's actor
    }
    return nullptr;
}

bool SameScale(const double* a, const double* b)
{
    for (int i = 0; i < 3; ++i)
        if (!(std::fabs(a[i] - b[i]) <= 1e-5 * std::fabs(a[i]))) return false;  // (0.01 mm on a metre; bone scales carry float rounding)
    return true;
}
Part* Find(const uint8_t* comp)
{
    for (Part& p : s.parts)
        if (p.in.comp == comp) return &p;
    return nullptr;
}

// The kept proxy can be handled as below: it is the component's, whole, with 1 to 8 cloths, and its solver runs.
bool Whole(const uint8_t* px, const uint8_t* comp)
{
    __try {
        const uint8_t* const sol = At<uint8_t*>(px, kPxSolver);
        uint8_t* const* const cloths = At<uint8_t**>(px, kPxCloths);
        const int32_t n = At<int32_t>(px, kPxCloths + 8);
        if (At<uint8_t*>(px, kPxComp) != comp || !At<void*>(px, kPxCtx) || !At<void*>(px, kPxModel) || !sol || !At<void*>(sol, kSolEvo) ||
            sol[kSolOn] != 1 || !cloths || n < 1 || n > 8) return false;
        for (int32_t i = 0; i < n; ++i)
            if (!cloths[i] || cloths[i][kClothReset] > 1 || cloths[i][kClothTeleport] > 1) return false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// a running step (the game's rebuild waits for it too, in the old proxy's destructor)
void WaitStep(uint8_t* px)
{
    if (!At<void*>(px, kPxTask)) return;
    st_waited.fetch_add(1, std::memory_order_relaxed);
    g_fn.wait(px);
}
void Restart(uint8_t* px, uint8_t* comp)
{
    uint8_t* const ctx = At<uint8_t*>(px, kPxCtx);
    uint8_t* const sol = At<uint8_t*>(px, kPxSolver);
    uint8_t* const* const cloths = At<uint8_t**>(px, kPxCloths);
    g_fn.fill(ctx, comp, 0.f, At<float>(px, kPxMaxDt), false, nullptr);
    double at[3];
    memcpy(at, ctx + kCtxLoc, sizeof at);
    g_fn.place(sol, at, true);
    memcpy(sol + kSolRot, ctx + kCtxRot, 32);
    for (int32_t i = 0, n = At<int32_t>(px, kPxCloths + 8); i < n; ++i) cloths[i][kClothReset] = 1;
    memset(sol + kSolTime, 0, 4);
    memset(At<uint8_t*>(sol, kSolEvo) + kEvoTime, 0, 4);
    g_fn.update(sol, At<float>(ctx, 0));
    g_fn.empty(px + kPxData);
    px[kPxTeleported] = 0;
    InterlockedExchange(reinterpret_cast<volatile LONG*>(px + kPxTime), 0);
}


bool Fail(const char* why)
{
    Log("[menufigure] %s: MenuFigureKeepCloth off", why);
    return false;
}

// The code slot of a native table entry {const char* name, function} whose function matches the pattern (exactly one).
uint8_t* NativeFn(const GameModule& game, const char* name, const Pattern& start)
{
    const size_t len = strlen(name) + 1;
    uint8_t* found = nullptr;
    for (uint8_t* p = game.rdata.begin + 1; p + len <= game.rdata.end; ++p) {
        if (*p != static_cast<uint8_t>(name[0]) || p[-1] != 0 || memcmp(p, name, len) != 0) continue;
        for (uint8_t* q = game.rdata.begin; q + 16 <= game.rdata.end; q += 8) {
            uint8_t* v[2];
            memcpy(v, q, 16);
            if (v[0] != p || !game.text.Contains(v[1]) || !MatchesAt(v[1], start)) continue;
            if (found && found != v[1]) return nullptr;
            found = v[1];
        }
    }
    return found;
}

// ---- the page change's refresh (TabPageAhead, worker invsteps 2026-12-24, S-051)
// Going from Character to Inventory (or back) in the open menu ends in ShowInventoryCharacter(true) and one RefreshAppearance(15), though the
// figure stands there dressed already. That refresh runs at the end of the same frame: the picture is handed over, nothing of the next frame has run.
// It is moved, never left out. The refresh writes everything from the character's current data and nothing else in the frame reads its result, so
// later in the frame it writes the same or newer state (an item put on in between is then in it). It runs at once, in the game's order, when any other
// refresh of a script comes. A menu that closes or a key switched off in that frame changes nothing: it runs at the frame's end all the same. Only when: the page before showed the figure and its last refresh (all parts) ran as shown, in this menu; the call comes from
// ShowInventoryCharacter under DisplayPlayerPreview with the game's own scripts; the frame's end is hooked; and no shield alone is worn
// (its visibility is written by a script that asks for no refresh, so a later refresh could undo it; with a weapon, quiver or torch one comes first).
// The shield is asked about again when the refresh runs: if one alone is worn by then, the refresh leaves out its bit 8, which writes the hidden state of
// the weapon, quiver, torch and shield and nothing else (exe+0x483B500), so what the script chose stays.
// What is seen: that one frame shows the figure as the page before had it. With MenuFigureKeepCloth its cloth starts again one frame later.
// Hair, beard, moustache and eyebrows (worker inv28, 2026-12-25; READ, build 19115871): the refresh's bit 4 (exe+0x48C69C0 > 0x4802B80) destroys the mesh
// components of all four (exe+0x47F5820), makes new ones without a mesh and asks for the meshes by an async load (exe+0x47F8E60). They are loaded already, but
// the engine hands every finished load over in the next FTickableGameObject::TickObjects (UE 5.3 StreamableManager.cpp, s.StreamableDelegateDelayFrames 1),
// there exe+0x47EFF60 sets them. UGameEngine::Tick runs those after the worlds and BEFORE it draws. So the refresh must never run between that point and the
// draw, and does not: it runs at the cap hook (or, if that did not come, before the next world tick), after the draw of its own frame and before the
// TickObjects of the next one. Every drawn frame has the hair, though a reader at the start of a frame sees the figure without it.
// (That a mouse click gives the game's own refresh this order was written here before; it is not shown. A click only announces the page, the change comes about
// three frames later from the old engine's answer. Nothing here depends on it.)
// Body, clothes, cloth, helmet and the held things are written inside the refresh itself; nothing of them comes later.
struct PageLater {
    void* self = nullptr;  // its refresh waits
    int32_t index = -1, serial = 0;
    uint32_t flags = 0;
    const void* shown = nullptr;  // the figure whose last full refresh ran as shown, in this menu
    int32_t shownIndex = -1, shownSerial = 0;
    bool (*mayWait)() = &TabPageFigureMayWait;
    bool (*pageShow)(void*, const uint8_t*) = &PreviewRefreshPageShow;
    int (*isShown)(const void*) = &PreviewRefreshShown;
    bool (*shieldSafe)(const void*) = &PreviewRefreshShieldSafe;
    bool ready = false;
} g_page;
std::atomic<bool> g_pageOn{false};
std::atomic<uint64_t> st_pageMoved{0}, st_pageEarly{0}, st_pageGone{0}, st_pageShield{0}, st_pageUs{0}, st_pageEarlyUs{0};
constexpr uint32_t kHeldItems = 8;  // the refresh's bit for the hidden state of weapon, quiver, torch and shield

uint64_t RunPageLater(bool early)
{
    void* const self = g_page.self;
    if (!self) return 0;
    g_page.self = nullptr;
    int32_t index = -1, serial = 0;
    if (!Weak(self, &index, &serial) || index != g_page.index || serial != g_page.serial) {
        st_pageGone.fetch_add(1);
        return 0;
    }
    const bool shield = !g_page.shieldSafe(self);  // put on since: its script has chosen already
    if (shield) st_pageShield.fetch_add(1);
    const uint64_t t0 = NpcPacingNowUs();
    RunFigureRefresh(self, shield ? g_page.flags & ~kHeldItems : g_page.flags);
    const uint64_t us = NpcPacingNowUs() - t0;
    if (early) st_pageEarly.fetch_add(1), st_pageEarlyUs.fetch_add(us);
    else st_pageUs.fetch_add(us);
    return us;
}
bool HoldForPage(void* self, uint32_t flags, const uint8_t* frame)
{
    if (!g_page.ready || !g_pageOn.load(std::memory_order_relaxed) || static_cast<uint8_t>(flags) != 15 || g_page.shown != self) return false;
    int32_t index = -1, serial = 0;
    if (!Weak(self, &index, &serial) || index != g_page.shownIndex || serial != g_page.shownSerial) return false;
    if (!g_page.mayWait() || !g_page.pageShow(self, frame)) return false;
    g_page.self = self, g_page.index = index, g_page.serial = serial, g_page.flags = flags;
    st_pageMoved.fetch_add(1);
    return true;
}
void NotePageShown(void* self, uint32_t flags)  // after a refresh that ran
{
    if (!g_page.ready || !NpcPacingOnGameThread()) return;
    const int shown = g_page.isShown(self);
    if (shown < 0) return;  // another character
    g_page.shown = shown == 1 && static_cast<uint8_t>(flags) == 15 && Weak(self, &g_page.shownIndex, &g_page.shownSerial) ? self : nullptr;
}

// in place of the thunk's virtual call (frame = the calling script's FFrame)
void Entry(void* self, uint32_t flags, const uint8_t* frame)
{
    if (g_page.ready && NpcPacingOnGameThread()) {
        if (g_page.self) RunPageLater(true);  // the game's order
        if (HoldForPage(self, flags, frame)) {
            return;
        }
    }
    if (g_outer) return g_outer(self, flags, frame);
    RunFigureRefresh(self, flags);
}

}  // namespace

// The call and the virtual's slot by pattern (nothing patched), or, once patched, the ones patched. nullptr = found; else what is missing.
const char* FigureRefreshFind(const GameModule& game, uint8_t** call, uint32_t* slot)
{
    if (g_site.patched && game.text.Contains(g_site.call)) return *call = g_site.call, *slot = g_site.slot, nullptr;
    uint8_t* const exec = NativeFn(game, "RefreshAppearance", ParsePattern(kExec));
    if (!exec) return "RefreshAppearance's native function";
    *call = exec + kExecCall;
    memcpy(slot, *call + 2, 4);
    if ((*call)[0] != 0xFF || (*call)[1] != 0x90 || *slot < 0x400 || *slot > 0x2000 || (*slot & 7)) return "RefreshAppearance's virtual call";
    return nullptr;
}

// The thunk's call site: call stub; nop. The stub hands the script frame (rbx in the thunk) over as the third argument.
size_t FigureRefreshStub(uint8_t* stub, void* hook)
{
    const uint8_t code[9] = {0x49, 0x89, 0xD8, 0xFF, 0x25, 0, 0, 0, 0};  // mov r8, rbx; jmp [rip+0]
    memcpy(stub, code, sizeof code);
    memcpy(stub + sizeof code, &hook, 8);
    return sizeof code + 8;
}

// Writes the call once, for whichever key asks first; `key` = its log name.
bool InstallFigureRefreshSite(bool beforeGameCode, const char* key)
{
    if (g_site.patched) return true;
    auto no = [&](const char* why) {
        Log("[menufigure] RefreshAppearance's refresh call not taken over for %s: %s", key, why);
        return false;
    };
    if (!beforeGameCode) return no("start-up only (loaded late here)");
    const GameModule& game = Game();
    uint8_t* call = nullptr;
    uint32_t slot = 0;
    if (const char* why = FigureRefreshFind(game, &call, &slot)) {
        Log("[menufigure] not found by its byte pattern: %s (another game version, or another hook there?)", why);
        return no("a site was not found");
    }
    uint8_t* const stub = AllocNearGame(32);
    if (!stub) return no("no free memory near the game's code");
    FigureRefreshStub(stub, reinterpret_cast<void*>(&Entry));
    const int64_t rel = stub - (call + 5);
    DWORD old;
    if (rel != static_cast<int32_t>(rel) || !VirtualProtect(stub, 32, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return no("the stub is out of reach");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, 32);
    uint8_t bytes[6] = {0xE8, 0, 0, 0, 0, 0x90};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(bytes + 1, &r32, 4);
    g_site.call = call;
    g_site.slot = slot;
    if (!WriteCode(call, std::span<const uint8_t>(bytes, 6))) {
        FreeOwnCode(stub);
        return no("could not patch the call");
    }
    g_site.patched = true;
    Log("[menufigure] RefreshAppearance's refresh call exe+0x%llX (vtable +0x%X) taken over for %s", static_cast<unsigned long long>(call - game.base),
        slot, key);
    return true;
}
void SetFigureRefreshOuter(FigureOuterFn fn) { g_outer = fn; }

// start-up; TabPageAhead's other parts do not need it: without it the refresh stays where the game has it
bool InstallFigurePageLater(bool beforeGameCode)
{
    if (g_page.ready) return true;
    if (!s.fname) s.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    if (!s.objArray) s.objArray = FindObjectArrayFromDtor();
    if (!s.fname || !s.objArray || !InstallFigureRefreshSite(beforeGameCode, "TabPageAhead")) {
        Log("[tabpage] the figure's refresh stays in the page change's frame, as in the game");
        return false;
    }
    PreviewRefreshNamesFrom(reinterpret_cast<void*>(s.fname));
    return g_page.ready = true;
}
void SetMenuFigurePageLater(bool on) { g_pageOn.store(on, std::memory_order_relaxed); }
void MenuFigurePageForget() { g_page.shown = nullptr; }
uint64_t MenuFigurePageEdge() { return g_page.self && NpcPacingOnGameThread() ? RunPageLater(false) : 0; }

namespace {
void RefreshRun(void* self, uint32_t flags);
}
void RunFigureRefresh(void* self, uint32_t flags)
{
    RefreshRun(self, flags);
    NotePageShown(self, flags);
}
namespace {
// One refresh that really runs: MenuFigureKeepCloth's test, then the cloth window, then the object's own function.
void RefreshRun(void* self, uint32_t flags)
{
    const VirtualFn fn = (*reinterpret_cast<VirtualFn**>(self))[g_site.slot / 8];
    const bool keep = g_keep.load(std::memory_order_relaxed) != 0 && AppearanceClothReady();
    const bool look = keep;
    if (!look || (s.cur && s.tid != GetCurrentThreadId()) || !IsFigure(static_cast<uint8_t*>(self))) return AppearanceRefreshRun(self, flags, fn, false);
    uint8_t* const was = s.cur;
    s.cur = static_cast<uint8_t*>(self);
    s.tid = GetCurrentThreadId();
    if (!++s.serial) ++s.serial;
    st_refreshes.fetch_add(1, std::memory_order_relaxed);
    AppearanceRefreshRun(self, flags, fn, keep);
    s.cur = was;
}
}  // namespace

bool MenuFigureWants()
{
    return g_keep.load(std::memory_order_relaxed) != 0;
}

// a Blueprint cloth rebuild arrives on this thread inside a refresh of the menu's character (cheap: no other test)
bool MenuFigureInRefresh()
{
    return s.cur && g_keep.load(std::memory_order_relaxed) != 0 && s.tid == GetCurrentThreadId();
}

// The rebuild of a registered cloth part with a real proxy that no window has open (cloth_register.cpp checked): true = left out.
bool MenuFigureKeeps(uint8_t* comp, const ClothInputs& now)
{
    const int mode = g_keep.load(std::memory_order_relaxed);
    if (!mode || !g_keepReady || FigureOf(comp) != s.cur) return false;
    Part rec{};
    AcquireSRWLockShared(&g_partsLock);
    if (const Part* const p = Find(comp)) rec = *p;
    ReleaseSRWLockShared(&g_partsLock);
    int32_t index = -1, serial = 0;
    if (!rec.in.comp || !Weak(comp, &index, &serial) || index != rec.index || (rec.serial && serial != rec.serial)) {
        st_noRecord.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (rec.refresh == s.serial) return st_again.fetch_add(1, std::memory_order_relaxed), false;
    const ClothInputs& r = rec.in;
    if (r.proxy != now.proxy || r.ctrl != now.ctrl || r.asset != now.asset || r.phys != now.phys || r.collData != now.collData || r.collNum != now.collNum ||
        memcmp(r.coll, now.coll, sizeof r.coll) != 0) return st_changed.fetch_add(1, std::memory_order_relaxed), false;
    double scale[3];
    if (!Rd(comp + kCompScale, &scale) || !SameScale(rec.scale, scale)) return st_scale.fetch_add(1, std::memory_order_relaxed), false;
    uint8_t* const px = static_cast<uint8_t*>(now.proxy);
    if (!Whole(px, comp)) return st_refused.fetch_add(1, std::memory_order_relaxed), false;
    AcquireSRWLockExclusive(&g_partsLock);
    if (Part* const p = Find(comp)) p->serial = serial;  // (an object gets its serial number with its first weak pointer)
    ReleaseSRWLockExclusive(&g_partsLock);
    WaitStep(px);
    if (mode == 1) {
        Restart(px, comp);
    } else {
        uint8_t* const* const cloths = At<uint8_t**>(px, kPxCloths);
        for (int32_t i = 0, n = At<int32_t>(px, kPxCloths + 8); i < n; ++i) cloths[i][kClothTeleport] = 1;
    }
    st_kept.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// after every build of a cloth proxy: what it was built from, if the part is the menu character's (path: R registration, S new asset, E Blueprint)
void MenuFigureBuilt(uint8_t* comp, const ClothInputs* in, char path)
{
    if (!MenuFigureWants()) return;
    int32_t index = -1, serial = 0;
    double scale[3];
    const bool usable = FigureOf(comp) && in && in->proxy && Weak(comp, &index, &serial) && Rd(comp + kCompScale, &scale);
    AcquireSRWLockExclusive(&g_partsLock);
    Part* p = Find(comp);
    if (usable) {
        if (!p) p = &s.parts[s.next], s.next = (s.next + 1) % kMaxParts;
        *p = Part{*in, index, serial, {scale[0], scale[1], scale[2]}, s.cur && s.tid == GetCurrentThreadId() ? s.serial : 0};
    } else if (p) {
        p->in.comp = nullptr;  // no usable record: built as in the game next time
    }
    ReleaseSRWLockExclusive(&g_partsLock);
    if (!usable) return;
    (void)path;
}

// The cloth proxy's functions (nothing patched). nullptr = all found; else what is missing.
const char* MenuFigureClothFind(const GameModule& game, FigureClothFns* out)
{
    auto one = [&](const char* text) -> uint8_t* {
        const auto hits = FindAll(game.text, ParsePattern(text));
        return hits.size() == 1 ? hits[0] : nullptr;
    };
    auto fn = [&](auto& f, uint8_t* call) {
        uint8_t* const t = RipTarget(call, 1, 5);
        f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(t);
        return game.text.Contains(t);
    };
    uint8_t* const tail = one(kTail);
    if (!tail || !fn(out->fill, tail + kTailFill) || !fn(out->update, tail + kTailUpdate)) return "the cloth proxy's constructor";
    uint8_t* const place = one(kPlace);
    if (!place || place > tail || tail - place > 0x800 || !fn(out->place, place + kPlaceCall)) return "the cloth proxy's place";
    uint8_t* const reset = one(kReset);
    if (!reset || reset < place || reset > tail) return "the cloth's reset request";
    uint8_t* const wait = one(kWait);
    uint8_t* const end = one(kWaitEnd);
    if (!wait || !end || end < wait || end - wait > static_cast<ptrdiff_t>(kWaitSize)) return "the wait for a running step";
    out->wait = reinterpret_cast<decltype(out->wait)>(wait);
    uint8_t* const write = RipTarget(end + kWaitEndWrite, 1, 5);
    if (!game.text.Contains(write) || !game.text.Contains(write + 0x110)) return "the drawn data's writer";
    const Pattern empty = ParsePattern(kEmpty);
    int n = 0;
    for (uint8_t* p = write; p < write + 0x100; ++p) {
        if (!MatchesAt(p, empty)) continue;
        uint8_t* const t = RipTarget(p + 4, 1, 5);
        if (!game.text.Contains(t) || (n && reinterpret_cast<uint8_t*>(out->empty) != t)) return "the drawn data's emptying";
        out->empty = reinterpret_cast<decltype(out->empty)>(t);
        ++n;
    }
    if (n < 2) return "the drawn data's emptying";
    uint8_t* const clock = one(kClock);
    uint8_t* const update = reinterpret_cast<uint8_t*>(out->update);
    if (!clock || clock < update || clock - update > 0x800) return "the solver's clock";
    uint8_t *const first = one(kFirst), *const stepEnd = one(kStepEnd);
    if (!first || !stepEnd || stepEnd < first || stepEnd - first > 0x400) return "the step's first-step test";
    if (!one(kSolverOff)) return "the solver's switch";
    uint8_t* const scale = one(kScale);
    uint8_t* const fill = reinterpret_cast<uint8_t*>(out->fill);
    if (!scale || scale < fill || scale - fill > 0x400) return "the component's scale";
    return nullptr;
}

// Start-up only; needs ClothRegisterLite's hooks (clothHooked): they report every cloth build and ask before a Blueprint rebuild.
bool InstallMenuFigure(bool beforeGameCode, bool clothHooked)
{
    if (g_keepReady) return true;
    if (!beforeGameCode) return Fail("start-up only (loaded late here)");
    if (!clothHooked) return Fail("needs ClothRegisterLite=3");
    if (!ClothInputsReadable()) return Fail("what a cloth is built from cannot be read");
    const GameModule& game = Game();
    if (const char* why = MenuFigureClothFind(game, &g_fn)) {
        Log("[menufigure] not found by its byte pattern: %s (another game version, or another hook there?)", why);
        return Fail("a site was not found");
    }
    s.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    if (!s.fname) return Fail("FName's constructor not found");
    s.objArray = FindObjectArrayFromDtor();
    if (!s.objArray) return Fail("the object list not found");
    if (!InstallFigureRefreshSite(beforeGameCode, "MenuFigureKeepCloth")) return Fail("the refresh call");
    g_keepReady = true;
    Log("[menufigure] MenuFigureKeepCloth ready: Fill exe+0x%llX, solver update exe+0x%llX, wait exe+0x%llX",
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(g_fn.fill) - game.base), static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(g_fn.update) - game.base),
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(g_fn.wait) - game.base));
    return true;
}

void SetMenuFigureKeepCloth(int mode)
{
    mode = mode != 0;
    if (!g_keepReady || g_keep.load() == mode) return;
    if (!g_keep.load()) {  // at 0 builds are not noted, and a new simulation can lie at the old one's address: start without records
        AcquireSRWLockExclusive(&g_partsLock);
        for (Part& p : s.parts) p.in.comp = nullptr;
        ReleaseSRWLockExclusive(&g_partsLock);
    }
    g_keep.store(mode);
    Log("[menufigure] MenuFigureKeepCloth=%d: %s", mode,
        mode == 0   ? "the menu character's cloth is built at every menu opening, as in the game"
        : mode == 1 ? "unchanged cloth of the menu character is kept and started again as a new one"
                    : "lab: unchanged cloth of the menu character goes on from where it hung");
    if (mode && !AppearanceClothReady()) Log("[menufigure] MenuFigureKeepCloth waits: it needs ClothRegisterLite=3");
}


void LogMenuFigureStats()
{
    if (const uint64_t n = st_pageMoved.exchange(0)) {
        const uint64_t us = st_pageUs.exchange(0), early = st_pageEarly.exchange(0), earlyUs = st_pageEarlyUs.exchange(0), gone = st_pageGone.exchange(0), shield = st_pageShield.exchange(0);
        const uint64_t end = n > early + gone ? n - early - gone : 0;  // one still waiting counts here until the next line
        const auto each = [](uint64_t sum, uint64_t of) { return of ? static_cast<double>(sum) / 1000.0 / static_cast<double>(of) : 0.0; };
        Log("[tabpage] figure refreshes that waited %llu: run at the end of the page change's frame %llu (%.2f ms each), run earlier for another refresh %llu (%.2f ms each), character gone %llu; shield left as it is %llu",
            static_cast<unsigned long long>(n), static_cast<unsigned long long>(end), each(us, end), static_cast<unsigned long long>(early), each(earlyUs, early), static_cast<unsigned long long>(gone),
            static_cast<unsigned long long>(shield));
    }
    const uint64_t n = st_refreshes.exchange(0);
    if (!n) return;
    const auto take = [](std::atomic<uint64_t>& a) { return static_cast<unsigned long long>(a.exchange(0)); };
    const auto kept = take(st_kept), waited = take(st_waited), noRec = take(st_noRecord), changed = take(st_changed), scale = take(st_scale), again = take(st_again),
               refused = take(st_refused);
    Log("[menufigure] refreshes of the menu character %llu: cloth parts kept %llu (after a running step %llu), built: no record %llu, something changed %llu, "
        "scale %llu, already built in that refresh %llu, not as expected %llu", static_cast<unsigned long long>(n), kept, waited, noRec, changed, scale, again, refused);
}

// ---- self-test seams ----
void MenuFigurePageTestSetup(bool (*mayWait)(), bool (*pageShow)(void*, const uint8_t*), int (*shown)(const void*), bool (*shieldSafe)(const void*), uint8_t* objArray)  // all nullptr: off again
{
    g_page = PageLater{};
    g_page.ready = mayWait != nullptr;
    if (mayWait) g_page.mayWait = mayWait, g_page.pageShow = pageShow, g_page.isShown = shown, g_page.shieldSafe = shieldSafe;
    s.objArray = objArray;
    g_pageOn.store(mayWait != nullptr);
    st_pageMoved = st_pageEarly = st_pageGone = st_pageShield = st_pageUs = st_pageEarlyUs = 0;
}
bool MenuFigurePageTestWaiting() { return g_page.self != nullptr; }
void MenuFigurePageTestCounts(uint64_t out[4]) { out[0] = st_pageMoved, out[1] = st_pageEarly, out[2] = st_pageGone, out[3] = st_pageShield; }
void FigureRefreshTestSite(uint8_t* call, uint32_t slot, bool patched) { g_site = Site{call, slot, patched}, g_outer = nullptr; }
void FigureRefreshTestEntry(void* self, uint32_t flags, const uint8_t* frame) { Entry(self, flags, frame); }
void MenuFigureTestSetup(const FigureClothFns& fns, void* fname, uint8_t* objArray)
{
    s = State{};
    g_fn = fns;
    s.fname = reinterpret_cast<FNameFn>(fname);
    s.objArray = objArray;
    g_keepReady = fname != nullptr;
    g_keep.store(0), g_watch.store(0), g_verify.store(0);
    st_refreshes = st_kept = st_waited = st_noRecord = st_changed = st_scale = st_again = st_refused = 0;
}
MenuFigureCounts MenuFigureTestCounts()
{
    return {st_refreshes, st_kept, st_waited, st_noRecord, st_changed, st_scale, st_again, st_refused};
}

}  // namespace opf
