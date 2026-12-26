// MenuCloseExposureFix (game bug, issue #40): after the inventory, the map, the pause menu or another page of the player
// menu closes, the game view can come back with the wrong brightness and settle over a second or more.
// The cause, the finding of the view target's change and the check for the menu's box are pull request #79 by luisAzcuaga.
//
//   - The player menu is not drawn over the game view. While it is open the view target is the menu's preview box
//     (BP_Box_Preview_Inventory_C, a Blueprint actor far from the player, see menus/menu_open_flash.cpp), which has its
//     own light. On the close the Blueprint hands the view back to the game's camera actor.
//   - The view's auto exposure (eye adaptation) belongs to the player's view, not to the place: the value the box ended
//     on is the start value in the world, and the engine moves it to the world's value at its normal speed.
//   - The pull request marked the return as a camera cut, so that the engine snaps to a new value. Measured here that was
//     right on a dark road and wrong in other places (a chapel far too dark for most of a second, a town square at night
//     too bright at first): a snap has to guess from one frame. So nothing is guessed here.
//
// The fix: the world stands still while the menu is open, so the right exposure on the first frame after it is the one
// the world had on its last frame before it. It is kept when the box comes and put back when the world returns, as if the
// box had not been shown; from there the engine adapts as always.
//
// What the engine keeps (UE 5.3.2, FSceneViewState::FEyeAdaptationManager, read in Epic's source): two buffers of the graphics
// card used in turn (each frame reads the current one, switches, writes the other), the number of the current one, three
// numbers for the processor and a queue of read-backs that fills them some frames late.
//   - Everything happens on the render thread in front of FViewInfo::UpdatePreExposure, which runs once a frame for each
//     view before anything of the frame reads the exposure.
//   - Each view names its view target. The game thread stores the box's address when the view goes there (the wrapper of
//     SetViewTarget); the render thread only compares addresses.
//   - First frame of the box: note which buffer is current and the numbers. Nothing is changed, so the box starts as in the game.
//   - Once the engine has switched, the noted buffer's place is the next to be written: the noted buffer is taken out and a spare
//     one put there (the first time none: the engine makes it). The place is written before it is read.
//   - First frame of the world: the noted buffer goes into the current place, the numbers go back, the read-backs still under
//     way (the box's) are left out. The buffer that was there is the next spare.
//   - Buffers are only moved, each with its one reference; nothing is counted, freed, allocated or waited for here.
//   - View target and camera can be one frame apart (the target is read at the draw, the camera's place is written by
//     the world's tick): a frame with the world's target and a camera still far away is a frame of the box.
//   - Left out (the game's way): a loading screen since then, a camera more than 10 m from where it was, another view state, eye
//     adaptation off, anything in the state that is not as it was left.
// MenuCloseExposureFix=0: the wrappers only call the game's functions (live).
//
// Found by byte pattern: SetViewTarget's start, the player controller's forwarder to it (its place in the camera manager's
// table), the call of UpdatePreExposure, and the engine's own functions for the exposure state, which show every offset used
// here. A place that is missing, there twice or differs from another one that shows the same offset: one log line, not
// installed. The box is recognised by its class name in the engine's name table.
#include "common.h"
#include "site_patch.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace opf {
namespace {

// APlayerCameraManager::SetViewTarget (exe+0x3592C60):
//   40 55 / 53 / 56 / 57 / 41 54 / 41 56 / 41 57
//   48 8D 6C 24 E0 / 48 81 EC 20 01 00 00
//   48 8B 05 rel32 / 48 33 C4 / 48 89 45 00     stack cookie
//   48 8D 99 98 02 00 00     lea  rbx,[rcx+298h]              ; PCOwner
//   4D 8B E0 / 4C 8B FA / 4C 8B F1
//   48 85 D2 / 75 03 / 4C 8B 3B                 no target given: the owning controller
//   48 8B 13
//   48 81 C1 30 03 00 00     add  rcx,330h                    ; ViewTarget (its first member: the target actor)
//   E8 rel32
constexpr char kSetViewTarget[] =
    "40 55 53 56 57 41 54 41 56 41 57 48 8D 6C 24 E0 48 81 EC 20 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 00 48 8D 99 "
    "98 02 00 00 4D 8B E0 4C 8B FA 4C 8B F1 48 85 D2 75 03 4C 8B 3B 48 8B 13 48 81 C1 30 03 00 00 E8";
// APlayerController::SetViewTarget (exe+0x3593380), the forwarder to the camera manager:
//   48 83 EC 38 / 48 8B 89 50 03 00 00 / 48 85 C9 / 74 17     PlayerCameraManager (+0x350), none -> return
//   41 0F 10 00 / 48 8B 01 / 4C 8D 44 24 20 / 0F 29 44 24 20
//   FF 90 60 08 00 00        call [rax+860h]                  ; APlayerCameraManager::SetViewTarget
//   48 83 C4 38 / C3
constexpr char kForwardSetViewTarget[] =
    "48 83 EC 38 48 8B 89 50 03 00 00 48 85 C9 74 17 41 0F 10 00 48 8B 01 4C 8D 44 24 20 0F 29 44 24 20 FF 90 60 08 00 00 48 "
    "83 C4 38 C3";
constexpr size_t kForwardSetViewTargetSlot = 35;
constexpr size_t kViewTarget = 0x330;      // APlayerCameraManager::ViewTarget.Target
constexpr size_t kObjClass = 0x10;         // UObjectBase::ClassPrivate
constexpr int kMaxTables = 4;
constexpr char kBoxClass[] = "BP_Box_Preview_Inventory_C";

// The render thread's loop over the views (exe+0x22FCCF0): mov rdi,[rbx+views] / add rdi,r14 / mov rcx,rdi / call UpdatePreExposure
constexpr char kCallSite[] =
    "48 8B BB ?? ?? 00 00 49 03 FE 48 8B CF E8 ?? ?? ?? ?? 48 8B D7 49 8B CF E8 ?? ?? ?? ?? 33 D2 48 8B CF E8 ?? ?? ?? ?? 49 81 C6";
constexpr size_t kCallAt = 13;
// FViewInfo::UpdatePreExposure (exe+0x215E850), its start ...
constexpr char kUpdateStart[] =
    "48 8B C4 48 89 58 20 41 56 48 81 EC E0 00 00 00 0F 29 70 E8 48 8B D9 0F 29 78 D8 44 0F 29 40 C8 48 89 68 08 48 89 70 10 48 8B 71 10";
// ... and its end (exe+0x215EA97): movss [rax+PreExposure],xmm6 / mov rax,[rbx+ViewState] / mov [rax+bUpdateLastExposure],r9b
constexpr char kUpdateEnd[] = "F3 0F 11 B0 ?? ?? 00 00 48 8B 83 ?? ?? 00 00 44 88 88 ?? ?? 00 00 F6 83 ?? ?? 00 00 01 75 13";
constexpr size_t kUpdateSize = 0x300;      // the function's size, rounded up
// FViewInfo's two forwarders to the exposure state's read-back functions (exe+0x22CFDE0 ask, exe+0x22E65F0 read):
//   mov rcx,[rcx+EyeAdaptationViewState] / none -> ret / cmp byte [rcx+bUpdateLastExposure],0 -> ret /
//   test byte [rcx+8],2 (bValidEyeAdaptationBuffer) -> ret / add rcx,EyeAdaptationManager / jmp
constexpr char kReadbackForward[] = "48 8B 89 ?? ?? 00 00 48 85 C9 74 1B 80 B9 ?? ?? 00 00 00 74 12 F6 41 08 02 74 0C 48 81 C1 ?? ?? 00 00 E9";
constexpr size_t kReadbackForwardJump = 34;
constexpr char kAsk[] = "48 89 5C 24 10 57 48 83 EC 20 83 79 44 04 48 8B FA 48 8B D9 0F 83 ?? ?? ?? ?? 48 63 01 41 B0 01 48 83 C1 20";
constexpr char kRead[] = "48 89 5C 24 10 48 89 6C 24 18 56 48 83 EC 20 33 ED 48 8B D9 8B 49 44 8B F5 85 C9 0F 84";
constexpr char kReadNumbers[] = "8B 10 48 8B CE 89 53 04 8B 50 08 89 53 0C 8B 40 10 89 43 08 E8";
constexpr size_t kReadSize = 0xC0;
// FViewInfo's forwarder to the switch between the two buffers (exe+0x22E4160), and the switch itself
constexpr char kSwitchForward[] = "48 8B 89 ?? ?? 00 00 48 85 C9 74 0C 48 81 C1 ?? ?? 00 00 E9";
constexpr size_t kSwitchForwardJump = 19;
constexpr char kSwitch[] = "8B 01 FF C0 25 01 00 00 80 7D 07 FF C8 83 C8 FE FF C0 89 01 C3";
// The exposure state's "get or make buffer n" (exe+0x214E6D0): the buffers are at +0x20 (4 + n pointers)
constexpr char kGetBuffer[] = "48 8B C4 53 55 48 83 EC 68 41 8B D8 48 8B EA 48 83 C3 04 48 83 3C D9 00 48 8D 1C D9";
// FSceneView's constructor (exe+0x36246B6, +0x362485E, +0x36248EF): Family and State; ViewActor and PlayerIndex; ViewLocation
constexpr char kViewState[] = "48 8B 82 40 01 00 00 48 8B FA 48 89 41 10 48 8B 82 48 01 00 00 48 89 41 18";
constexpr char kViewActor[] = "48 8B 82 50 01 00 00 48 89 81 10 03 00 00 8B 82 58 01 00 00 89 81 18 03 00 00 48 8B 82 60 01 00 00";
constexpr char kViewLocation[] = "0F 11 83 30 0B 00 00 F2 0F 10 8F B8 01 00 00 F2 0F 11 8B 40 0B 00 00";
constexpr size_t kViewCtorSize = 0x400;
// FSceneViewState's constructor (exe+0x224FA6A): UniqueID, a number that only counts up
constexpr char kStateId[] = "F0 0F C1 05 ?? ?? ?? ?? 48 89 73 28 FF C0 89 43 20";

// the fixed parts of the patterns above
constexpr size_t kViewStateAt = 0x18, kViewActorAt = 0x310, kViewPlayerAt = 0x318, kViewLocationAt = 0xB30;
constexpr size_t kStateFlags = 0x08, kStateIdAt = 0x20;
constexpr uint8_t kStateValid = 2;         // bValidEyeAdaptationBuffer
constexpr size_t kIndex = 0, kNumbers = 4, kBuffers = 0x20, kPending = 0x44;  // in the exposure state
constexpr double kNearCm = 1000.0;         // 10 m
constexpr int kMaxOdd = 30;                // frames that are neither the box nor the place the world was left at

using SetViewTargetFn = void (*)(void* manager, void* target, void* transition);
using UpdateFn = void (*)(void* view);

struct Sites {
    uint8_t* fn = nullptr;             // the game's SetViewTarget
    void** slots[kMaxTables] = {};     // its slot in each table
    int numSlots = 0;
    uint32_t slotOffset = 0;           // its offset there (from the controller's forwarder)
    uint8_t* call = nullptr;           // the call of UpdatePreExposure
    uint8_t* update = nullptr;         // and that function
    uint32_t eyeState = 0;             // FViewInfo: the view state whose exposure is used
    uint32_t manager = 0;              // FSceneViewState: its exposure state
    uint32_t used = 0;                 // FSceneViewState: the exposure is in use (the eye adaptation show flag)
    uint32_t preExposure = 0;          // FSceneViewState: this frame's pre-exposure
    const uint8_t* checked[MenuCloseExposureInfo::kChecked] = {};  // every place that was compared (self-test)
    int numChecked = 0;
} g;
bool g_installed = false;
std::atomic<SetViewTargetFn> g_orig{nullptr};
std::atomic<UpdateFn> g_update{nullptr};
std::atomic<bool> g_enabled{false};
std::atomic<const uint8_t*> g_pool{nullptr};
std::atomic<const void*> g_box{nullptr};     // the menu's box, stored before the first frame that shows it is sent
int (*g_loading)() = &LoadingScreenNow;      // (self-test: fakes)
uint32_t (*g_loads)() = &LoadingScreenCount;

// ---- the render thread's part ----
// Why a kept exposure was not put back
enum Why { kKeyOff, kLoading, kOtherView, kAway, kNoExposure, kChanged, kWhys };
constexpr const char* kWhyText[kWhys] = {"switched off", "a loading screen came", "another view", "the camera did not come back",
                                         "the engine had given its exposure up", "the exposure state was not as left"};
struct Place {
    bool known = false;
    const void* state = nullptr;
    uint32_t id = 0;
    double at[3] = {};
};
enum Phase { kNothing, kNoted, kTaken };
struct Kept {
    Phase phase = kNothing;
    Place world;                       // the world's last frame
    int index = 0;                     // the buffer that was current then
    void* buffer = nullptr;            // that buffer; ours while kTaken, else the engine's
    void* other = nullptr;             // kTaken: the other place's buffer
    void* instead = nullptr;           // kTaken: what lies in the buffer's place (nullptr: the engine has not made it yet)
    float numbers[3] = {};
    uint32_t loads = 0;
    int odd = 0;
};
Place g_world;                         // the last frame of the world, while nothing is kept
Kept g_kept;
void* g_spare = nullptr;               // a buffer of ours that is in no place now
std::atomic<uint64_t> g_put{0}, g_left[kWhys]{}, g_notUsable{0}, g_stale{0}, g_blind{0};

template <class T> T& At(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }
template <class T> const T& At(const void* p, size_t offset) { return *reinterpret_cast<const T*>(static_cast<const uint8_t*>(p) + offset); }

void Count(std::atomic<uint64_t>& n) { n.fetch_add(1, std::memory_order_relaxed); }

bool Near(const double* a, const double* b)
{
    const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z <= kNearCm * kNearCm;  // false for a NaN
}

struct Exposure {                      // the engine's exposure state of a view
    uint8_t* m;
    int& index() const { return At<int>(m, kIndex); }
    uint32_t& pending() const { return At<uint32_t>(m, kPending); }
    void*& buffer(int i) const { return At<void*>(m, kBuffers + 8 * static_cast<size_t>(i)); }
    bool sane() const { return (index() == 0 || index() == 1) && pending() <= 4; }
};

bool Usable(const void* state, const Exposure& e)
{
    return (At<uint8_t>(state, kStateFlags) & kStateValid) && At<uint8_t>(state, g.used) && e.sane();
}

// Are both places as we left them? (kTaken: the engine's new buffer, made in an empty place, is noted here)
bool AsLeft(const Exposure& e)
{
    Kept& k = g_kept;
    if (k.phase == kNoted) return e.buffer(k.index) == k.buffer;
    if (!k.instead) k.instead = e.buffer(k.index);
    return e.buffer(k.index) == k.instead && e.buffer(1 - k.index) == k.other;
}

void Leave(Why why)
{
    if (g_kept.phase == kTaken) g_spare = g_kept.buffer;  // the spare was given away when it was taken out
    g_kept = {};
    g_world.known = false;             // the box may still be shown: its value is not the world's
    Count(g_left[why]);
}

void Note(const void* state, const Exposure& e, uint32_t loads)
{
    const Place world = g_world;
    g_world.known = false;
    void* const buffer = e.sane() ? e.buffer(e.index()) : nullptr;
    float n[3];
    memcpy(n, e.m + kNumbers, sizeof n);
    if (!Usable(state, e) || !buffer || !std::isfinite(n[0]) || !std::isfinite(n[1]) || !std::isfinite(n[2])) {
        Count(g_notUsable);
        return;
    }
    Kept& k = g_kept;
    k = {};
    k.phase = kNoted;
    k.world = world;
    k.index = e.index();
    k.buffer = buffer;
    memcpy(k.numbers, n, sizeof n);
    k.loads = loads;
}

// A frame of the box: once the engine has switched, the noted buffer's place is the one this frame writes.
void Hold(const void* state, const Exposure& e, bool box)
{
    Kept& k = g_kept;
    if (box) k.odd = 0;
    else if (++k.odd > kMaxOdd) return Leave(kAway);
    else Count(g_stale);
    if (!(At<uint8_t>(state, kStateFlags) & kStateValid)) return Leave(kNoExposure);
    if (!e.sane() || !AsLeft(e)) return Leave(kChanged);
    if (k.phase != kNoted || e.index() == k.index) return;
    void* const other = e.buffer(1 - k.index);
    if (!other) return Leave(kChanged);
    k.other = other;
    k.instead = g_spare;
    e.buffer(k.index) = g_spare;
    g_spare = nullptr;
    k.phase = kTaken;
}

// The first frame of the world after the box.
void PutBack(const void* state, const Exposure& e)
{
    Kept& k = g_kept;
    if (!Usable(state, e)) return Leave(kNoExposure);
    if (!AsLeft(e)) return Leave(kChanged);
    if (k.phase == kTaken) {
        void*& now = e.buffer(e.index());
        if (!now) return Leave(kChanged);
        g_spare = now;
        now = k.buffer;
    }
    if (k.phase == kTaken || e.index() != k.index) {  // else the box never wrote an exposure
        if (k.phase == kNoted) e.index() = k.index;
        memcpy(e.m + kNumbers, k.numbers, sizeof k.numbers);
        e.pending() = 0;
    }
    k = {};
    Count(g_put);
}

void Frame(void* view)
{
    void* const state = At<void*>(view, kViewStateAt);
    if (!state || state != At<void*>(view, g.eyeState) || At<int>(view, kViewPlayerAt) < 0) return;  // not the player's view
    const bool on = g_enabled.load(std::memory_order_relaxed);
    const void* const target = At<const void*>(view, kViewActorAt);
    const bool box = target && target == g_box.load(std::memory_order_acquire);
    if (!on && !box && g_kept.phase == kNothing) {
        g_world.known = false;
        return;
    }
    const Exposure e{static_cast<uint8_t*>(state) + g.manager};
    const uint32_t id = At<uint32_t>(state, kStateIdAt);
    double at[3];
    memcpy(at, static_cast<uint8_t*>(view) + kViewLocationAt, sizeof at);
    const int loading = g_loading();
    const uint32_t loads = g_loads();
    if (g_kept.phase != kNothing) {
        Kept& k = g_kept;
        if (!on) Leave(kKeyOff);
        else if (loading == 1 || loads != k.loads) Leave(kLoading);
        else if (state != k.world.state || id != k.world.id) {
            if (++k.odd <= kMaxOdd) return;
            Leave(kOtherView);
        } else if (!box && Near(at, k.world.at)) {
            if (loading < 0) Count(g_blind);
            PutBack(state, e);
        } else {
            Hold(state, e, box);
            return;
        }
    }
    if (!box) {  // the world
        g_world = {on, state, id, {at[0], at[1], at[2]}};
        return;
    }
    if (!g_world.known) return;
    if (!on || loading == 1 || state != g_world.state || id != g_world.id) {
        g_world.known = false;
        return;
    }
    if (Near(at, g_world.at)) return;  // the target has changed, the camera follows on the next frame: still the world
    Note(state, e, loads);
}


// The call of UpdatePreExposure (render thread, once a frame for each view).
void UpdateHook(void* view)
{
    Frame(view);
    g_update.load(std::memory_order_relaxed)(view);
}

// ---- the game thread's part (pull request #79) ----
bool NameIs(const uint8_t* pool, const void* obj, const char* want)
{
    const uint32_t index = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(obj) + 0x18);
    const uint32_t number = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(obj) + 0x1C);
    const uint8_t* const block = *reinterpret_cast<const uint8_t* const*>(pool + 16 + (index >> 16) * 8);
    if (!block || number != 0) return false;
    const uint8_t* const e = block + (index & 0xFFFF) * 2;
    const uint16_t hdr = *reinterpret_cast<const uint16_t*>(e);
    const size_t n = hdr >> 6;
    if (n != strlen(want) || (hdr & 1)) return false;
    return memcmp(e + 2, want, n) == 0;
}

bool IsPreviewBox(const void* actor)
{
    const void* const cls = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(actor) + kObjClass);
    const uint8_t* const pool = g_pool.load(std::memory_order_acquire);
    return cls && pool && NameIs(pool, cls, kBoxClass);
}

// Game thread (view targets are only changed there). The address is stored before the first frame that has it as its target
// is drawn. A later target at the same address that is no box takes it away again.
void Hook(void* manager, void* target, void* transition)
{
    g_orig.load(std::memory_order_relaxed)(manager, target, transition);
    const void* const now = target ? target : *reinterpret_cast<void**>(static_cast<uint8_t*>(manager) + kViewTarget);
    if (!now) return;
    if (IsPreviewBox(now)) g_box.store(now, std::memory_order_release);
    else if (now == g_box.load(std::memory_order_relaxed)) g_box.store(nullptr, std::memory_order_release);
}

// ---- finding ----
uint32_t U32(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

bool Find(const GameModule& game, Sites* d, const char** why)
{
    *d = {};
    const auto once = [&](const Section& s, const char* pattern, const char* missing) -> uint8_t* {
        uint8_t* const p = OneMatch(s, pattern);
        if (!p) *why = missing;
        else if (d->numChecked < MenuCloseExposureInfo::kChecked) d->checked[d->numChecked++] = p;
        return p;
    };
    // the function a call or jump goes to, checked against its pattern
    const auto follow = [&](uint8_t* insn, const char* pattern, const char* differs) -> uint8_t* {
        uint8_t* const to = RipTarget(insn, 1, 5);
        const Pattern p = ParsePattern(pattern);
        if (!game.text.Contains(to) || !game.text.Contains(to + p.size()) || !MatchesAt(to, p)) {
            *why = differs;
            return nullptr;
        }
        if (d->numChecked < MenuCloseExposureInfo::kChecked) d->checked[d->numChecked++] = to;
        return to;
    };
    const auto within = [&](uint8_t* from, size_t n) { return Section{from, (std::min)(from + n, game.text.end)}; };

    d->call = once(game.text, kCallSite, "the call of the pre-exposure update was not found once");
    if (!d->call) return false;
    d->call += kCallAt;
    d->update = follow(d->call, kUpdateStart, "the pre-exposure update differs, or another mod has taken its call");
    if (!d->update) return false;
    const uint8_t* const end = once(within(d->update, kUpdateSize), kUpdateEnd, "the end of the pre-exposure update differs");
    if (!end) return false;
    d->preExposure = U32(end + 4);
    d->used = U32(end + 18);
    // the two forwarders of the read-backs: one asks, one reads
    const auto fwd = FindAll(game.text, ParsePattern(kReadbackForward));
    if (fwd.size() != 2) {
        *why = "the forwarders of the exposure's read-backs were not found twice";
        return false;
    }
    d->eyeState = U32(fwd[0] + 3);
    d->manager = U32(fwd[0] + 30);
    const uint8_t* read = nullptr;
    int asks = 0;
    for (uint8_t* const f : fwd) {
        if (U32(f + 3) != d->eyeState || U32(f + 14) != d->used || U32(f + 30) != d->manager) {
            *why = "the offsets of the exposure state differ between two places";
            return false;
        }
        d->checked[d->numChecked++] = f;
        const uint8_t* const to = RipTarget(f + kReadbackForwardJump, 1, 5);
        if (game.text.Contains(to) && MatchesAt(to, ParsePattern(kAsk))) {
            d->checked[d->numChecked++] = to;
            ++asks;
        }
        else read = follow(f + kReadbackForwardJump, kRead, "the exposure's read-back differs");
    }
    if (asks != 1 || !read) {
        *why = "the exposure's read-back differs";
        return false;
    }
    if (!once(within(const_cast<uint8_t*>(read), kReadSize), kReadNumbers, "the place of the exposure's numbers differs")) return false;
    uint8_t* const sw = once(game.text, kSwitchForward, "the switch between the exposure's buffers was not found once");
    if (!sw) return false;
    if (U32(sw + 3) != d->eyeState || U32(sw + 15) != d->manager) {
        *why = "the offsets of the exposure state differ between two places";
        return false;
    }
    if (!follow(sw + kSwitchForwardJump, kSwitch, "the switch between the exposure's buffers differs")) return false;
    if (!once(game.text, kGetBuffer, "the place of the exposure's buffers was not found once")) return false;
    uint8_t* const ctor = once(game.text, kViewState, "the view's constructor was not found once");
    if (!ctor || !once(within(ctor, kViewCtorSize), kViewActor, "the view's target has another place") ||
        !once(within(ctor, kViewCtorSize), kViewLocation, "the view's camera has another place") ||
        !once(game.text, kStateId, "the view state's number was not found once"))
        return false;
    if (d->manager >= 0x4000 || (d->manager & 7) || d->used >= d->manager || d->preExposure >= d->manager || d->eyeState >= 0xC000 || (d->eyeState & 7)) {
        *why = "the offsets of the exposure state are not the expected kind";
        return false;
    }

    // SetViewTarget and its slots (pull request #79)
    d->fn = once(game.text, kSetViewTarget, "the camera manager's SetViewTarget was not found once (changed by an update or by another mod)");
    if (!d->fn) return false;
    const uint8_t* const forward = once(game.text, kForwardSetViewTarget, "the player controller's forwarder to SetViewTarget was not found once");
    if (!forward) return false;
    d->slotOffset = U32(forward + kForwardSetViewTargetSlot);
    if ((d->slotOffset & 7) || d->slotOffset > 0x2000) {
        *why = "SetViewTarget's place in the camera manager's table is not the expected kind";
        return false;
    }
    int found = 0;
    for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
        if (*p != d->fn) continue;
        uint8_t* const table = reinterpret_cast<uint8_t*>(p) - d->slotOffset;
        if (table < game.rdata.begin || !game.text.Contains(*reinterpret_cast<void**>(table))) {
            *why = "a table that holds SetViewTarget is not of the expected kind";
            return false;
        }
        if (found < kMaxTables) d->slots[found] = p;
        ++found;
    }
    if (found == 0 || found > kMaxTables) {
        *why = found ? "more tables hold SetViewTarget than expected" : "no table holds SetViewTarget";
        return false;
    }
    d->numSlots = found;
    return true;
}

void Fill(const Sites& s, MenuCloseExposureInfo* out)
{
    out->fn = s.fn;
    out->numSlots = s.numSlots;
    out->firstSlot = s.slots[0];
    out->slotOffset = s.slotOffset;
    out->hook = reinterpret_cast<void*>(&Hook);
    out->call = s.call;
    out->update = s.update;
    out->eyeState = s.eyeState;
    out->manager = s.manager;
    out->used = s.used;
    out->preExposure = s.preExposure;
    out->numChecked = s.numChecked;
    memcpy(out->checked, s.checked, sizeof out->checked);
}

}  // namespace

bool MenuCloseExposureDiscover(const GameModule& game, MenuCloseExposureInfo* out)
{
    Sites d;
    const char* why = "";
    if (!Find(game, &d, &why)) return false;
    Fill(d, out);
    return true;
}

bool InstallMenuCloseExposureFix(bool beforeGameCode)
{
    if (g_installed) return true;
    const auto fail = [](const char* why) { Log("[menuexp] %s: MenuCloseExposureFix not installed", why); return false; };
    if (!beforeGameCode) return fail("only installed while the game starts");
    const GameModule& game = Game();
    Sites d;
    const char* why = "";
    if (!Find(game, &d, &why)) return fail(why);
    StubWriter w;
    w.Jump(reinterpret_cast<const void*>(&UpdateHook));
    uint8_t* const stub = MakeStub(w);
    if (!stub) return fail("no memory near the game's code");
    uint8_t before[5];
    memcpy(before, d.call, sizeof before);
    g = d;
    g_orig.store(reinterpret_cast<SetViewTargetFn>(d.fn));
    g_update.store(reinterpret_cast<UpdateFn>(d.update));
    int written = 0;
    while (written < d.numSlots && WritePointer(d.slots[written], reinterpret_cast<void*>(&Hook))) ++written;
    if (written != d.numSlots || !PointSite(d.call, 0xE8, stub)) {
        while (written-- > 0) WritePointer(d.slots[written], d.fn);
        FreeOwnCode(stub);
        g = {};
        return fail("the hooks could not be written");
    }
    g_installed = true;
    Log("[menuexp] installed (off): SetViewTarget exe+0x%llX in %d table(s), pre-exposure update exe+0x%llX (called at exe+0x%llX), exposure state "
        "+0x%X of the view state (view +0x%X)", static_cast<unsigned long long>(d.fn - game.base), d.numSlots,
        static_cast<unsigned long long>(d.update - game.base), static_cast<unsigned long long>(d.call - game.base), d.manager, d.eyeState);
    return true;
}

void SetMenuCloseExposureFix(bool enabled)
{
    if (!g_installed || g_enabled.exchange(enabled, std::memory_order_relaxed) == enabled) return;
    Log("[menuexp] MenuCloseExposureFix %d: %s", enabled, enabled ? "the world's exposure is kept while the player menu is open" : "the game's way");
}

MenuCloseExposureCounts MenuCloseExposureCountsNow()
{
    MenuCloseExposureCounts c;
    c.put = g_put.load(std::memory_order_relaxed);
    for (const auto& n : g_left) c.left += n.load(std::memory_order_relaxed);
    c.notUsable = g_notUsable.load(std::memory_order_relaxed);
    c.stale = g_stale.load(std::memory_order_relaxed);
    c.blind = g_blind.load(std::memory_order_relaxed);
    return c;
}

// Monitor thread, about once a second: the name table; a line for the first close and each new reason, then every 50.
void MenuCloseExposureTick()
{
    if (!g_installed) return;
    TakeGameNames(g_pool);
    static uint64_t loggedPut = 0, loggedLeft[kWhys] = {}, loggedOff = 0;
    const MenuCloseExposureCounts c = MenuCloseExposureCountsNow();
    bool say = (c.put && !loggedPut) || c.put >= loggedPut + 50 || (c.notUsable && !loggedOff);
    uint64_t left[kWhys];
    for (int i = 0; i < kWhys; ++i) {
        left[i] = g_left[i].load(std::memory_order_relaxed);
        if ((left[i] && !loggedLeft[i]) || left[i] >= loggedLeft[i] + 50) say = true;
    }
    if (!say) return;
    char why[320];
    size_t n = 0;
    why[0] = 0;
    for (int i = 0; i < kWhys; ++i) {
        loggedLeft[i] = left[i];
        if (left[i] && n < sizeof why) {
            const int k = snprintf(why + n, sizeof why - n, "%s%s %llu", n ? ", " : "", kWhyText[i], left[i]);
            if (k > 0) n += static_cast<size_t>(k);
        }
    }
    loggedPut = c.put;
    loggedOff = c.notUsable;
    Log("[menuexp] menu closes with the world's exposure put back: %llu; left to the game: %llu%s%s%s; opened without eye adaptation: %llu; frames where target and "
        "camera disagreed: %llu%s", c.put, c.left, why[0] ? " (" : "", why, why[0] ? ")" : "", c.notUsable, c.stale,
        c.blind ? "; the loading screens can't be seen (NpcCreationPacing is off)" : "");
}

bool MenuCloseExposureState(MenuCloseExposureInfo* out)
{
    if (!g_installed) return false;
    Fill(g, out);
    return true;
}

// ---- self-test only ----
namespace {
int g_testLoading = 0;
uint32_t g_testLoads = 0;
}  // namespace

void MenuCloseExposureTestTarget(void* fakeOrig, const uint8_t* fakePool, void* manager, void* target)
{
    g_orig.store(reinterpret_cast<SetViewTargetFn>(fakeOrig));
    g_pool.store(fakePool);
    Hook(manager, target, nullptr);
}

const void* MenuCloseExposureTestBox() { return g_box.load(); }

void MenuCloseExposureTestFrame(void* fakeUpdate, void* view, int loading, uint32_t loads)
{
    g_testLoading = loading;
    g_testLoads = loads;
    g_loading = [] { return g_testLoading; };
    g_loads = [] { return g_testLoads; };
    g_update.store(reinterpret_cast<UpdateFn>(fakeUpdate));
    UpdateHook(view);
}

void* MenuCloseExposureTestHeld(int* phase)
{
    *phase = g_kept.phase;
    return g_kept.phase == kTaken ? g_kept.buffer : g_spare;
}

void MenuCloseExposureTestReset(const MenuCloseExposureInfo* offsets)
{
    if (offsets) {  // without an install: the offsets only
        g.eyeState = offsets->eyeState;
        g.manager = offsets->manager;
        g.used = offsets->used;
        g.preExposure = offsets->preExposure;
    }
    g_world = {};
    g_kept = {};
    g_spare = nullptr;
    g_box.store(nullptr);
    g_enabled.store(false);
    g_put.store(0);
    for (auto& n : g_left) n.store(0);
    g_notUsable.store(0);
    g_stale.store(0);
    g_blind.store(0);
}

void MenuCloseExposureTestOn(bool on) { g_enabled.store(on); }

uint64_t MenuCloseExposureTestLeft(int why) { return why >= 0 && why < kWhys ? g_left[why].load() : 0; }

}  // namespace opf
