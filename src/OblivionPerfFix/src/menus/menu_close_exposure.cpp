// MenuCloseExposureFix (game bug, issue #40): after the inventory, the map, the pause menu or another page of the player
// menu closes, the game view comes back with the wrong brightness and needs several seconds to settle.
//
//   - The player menu is not drawn over the game view. While it is open the view target is the menu's preview box
//     (BP_Box_Preview_Inventory_C, a Blueprint actor far outside the playable world, see menus/menu_open_flash.cpp), which
//     has its own light level. On the close the Blueprint hands the view back to the game's camera actor with
//     SetViewTargetWithBlend and no blend time.
//   - The view's auto exposure (eye adaptation) belongs to the player's view, not to the place: with no camera cut the
//     value the box ended on is the start value in the world, and the engine moves it to the world's value at its normal
//     adaptation speed.
//   - Measured (hidden game, 1920x1080, TSR, night, clear, a place with no lights or characters; mean luma of the picture
//     against the mean of the 3 s before the menu, 3 closes each, alternated): the inventory page (bright) leaves the game
//     view 17 % darker 0.3 s after the close (-3.0 of 17.4) and it is back within 1 % after 3.9-4.0 s. With one camera cut
//     on the frame of the hand-back: -1.0 at 0.3 s, within 1 % after 1.0-1.2 s (the first 0.25 s of both are the menu's own
//     fade-out, which this does not touch). Which way the picture is off depends on the page and the scene: issue #40
//     describes the brighter case.
//
// The fix: APlayerCameraManager::SetViewTarget (the virtual every view-target change goes through) is wrapped in the vtable
// slots that hold it. After the game's function has run, when the view target it replaced was the menu's preview box and
// the view target really changed in that call (no blend pending), the wrapper asks for a camera cut on the next two
// frames. The cut itself is the engine's own: the camera manager's "camera cut this frame" flag, the same bit in the same
// field as SetGameCameraCutThisFrame sets, which is a Blueprint function of the camera manager for exactly this use. With
// it the engine starts the exposure at the scene's value instead of moving to it, and drops the view's temporal history,
// which holds the box's picture and is of no use in the world.
//   - When the flag is set matters. UWorld::Tick clears it for every player at its start, and the view reads it when the
//     frame is drawn. The menu's hand-back can come from the world's tick or from the UI's tick after the draw, and a flag
//     set after the draw is cleared before the next one (measured with the flag set in the SetViewTarget wrapper only: about
//     half of the closes kept the game's slow return). So the wrapper only notes the request, and the flag is set in
//     APlayerCameraManager::UpdateCamera, which the world's tick calls once a frame after that clear and before the draw
//     (its slot in the same tables is wrapped too).
//   - Two frames, not one: on a cut the engine takes the exposure from the light measured on the frame before. For the
//     first frame back in the world that is still the menu's box; the second frame's cut uses the first world frame.
// Nothing else is touched: the open (a cut there was tried: the menu's background then starts darker and drifts for 3 s,
// worse than the game's), the menu's fades, every other view-target change (a cutscene, a horse, the death camera). Not
// identical to the stock game on purpose, for about 4 s after a menu closes. MenuCloseExposureFix=0: both wrappers only
// call the game's functions (live).
//
// Found by byte pattern: SetViewTarget's start (its use of the owning controller at +0x298 when no target is given, the
// view target at +0x330), and the player controller's two forwarders to its camera manager (+0x350), which give the two
// vtable offsets: SetViewTarget (call [rax+860h]) and UpdateCameraManager (jmp [rax+780h] = UpdateCamera). The tables:
// every 8-byte .rdata value equal to SetViewTarget is that slot of one table (2 in build 19115871: the engine's class and
// the game's, whose UpdateCamera differs). Each table must have, 0x98 bytes after the SetViewTarget slot, a function of
// exactly this shape
//     81 89 <offset32> <bit32>     or dword ptr [rcx+offset], bit
//     C3                            ret
// (SetGameCameraCutThisFrame, UE 5.3: 19 virtuals after SetViewTarget), all must agree on offset and bit (+0x23D0, 0x400),
// and each UpdateCamera slot must point into the game's code. Anything else: one log line, not installed. The preview box
// is recognised by its class name in the engine's name table (found on the monitor thread; until then the game's
// behaviour).
#include "common.h"

#include <atomic>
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
// APlayerController::UpdateCameraManager (exe+0x3599150):
//   48 8B 89 50 03 00 00 / 48 85 C9 / 74 0A / 48 8B 01
//   48 FF A0 80 07 00 00     jmp  [rax+780h]                  ; APlayerCameraManager::UpdateCamera
//   C3
constexpr char kForwardUpdate[] = "48 8B 89 50 03 00 00 48 85 C9 74 0A 48 8B 01 48 FF A0 80 07 00 00 C3 CC";
constexpr size_t kForwardUpdateSlot = 18;
// (both offsets are part of the patterns: the controller has other forwarders of the second shape, to other slots)
constexpr size_t kViewTarget = 0x330;      // APlayerCameraManager::ViewTarget.Target
constexpr size_t kCutSlotDelta = 0x98;     // SetGameCameraCutThisFrame's slot, from SetViewTarget's (0x8F8 - 0x860)
constexpr size_t kObjClass = 0x10;         // UObjectBase::ClassPrivate
constexpr int kMaxTables = 4;
constexpr int kCutFrames = 2;              // see the header
constexpr char kBoxClass[] = "BP_Box_Preview_Inventory_C";

using SetViewTargetFn = void (*)(void* manager, void* target, void* transition);
using UpdateCameraFn = void (*)(void* manager, float deltaTime);

struct State {
    uint8_t* fn = nullptr;             // the game's SetViewTarget
    void** slots[kMaxTables] = {};     // its slot in each table
    void** updateSlots[kMaxTables] = {};  // UpdateCamera's slot in the same table
    void* updates[kMaxTables] = {};    // and the game's function there
    int numSlots = 0;
    uint32_t slotOffset = 0, updateOffset = 0;  // the two vtable offsets (from the controller's forwarders)
    uint32_t cutOffset = 0;            // the bitfield that holds bGameCameraCutThisFrame
    uint32_t cutBit = 0;
} g;
std::atomic<SetViewTargetFn> g_orig{nullptr};
std::atomic<UpdateCameraFn> g_updateOrig[kMaxTables];
// the request: this many of that camera manager's next updates set the flag (game thread only; atomics for the tests)
std::atomic<void*> g_pendingManager{nullptr};
std::atomic<int> g_pending{0};
std::atomic<bool> g_enabled{false};
std::atomic<const uint8_t*> g_pool{nullptr};
std::atomic<uint32_t> g_cutOffset{0}, g_cutBit{0};
std::atomic<uint64_t> g_cuts{0};
uint64_t g_cutsLogged = 0;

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

// Game thread (view targets are only changed there).
void Hook(void* manager, void* target, void* transition)
{
    uint8_t* const m = static_cast<uint8_t*>(manager);
    void* const before = *reinterpret_cast<void**>(m + kViewTarget);
    g_orig.load(std::memory_order_relaxed)(manager, target, transition);
    if (!before || !g_enabled.load(std::memory_order_relaxed)) return;
    if (*reinterpret_cast<void**>(m + kViewTarget) == before) return;  // unchanged, or a blend that has only started
    if (!IsPreviewBox(before)) return;
    g_pendingManager.store(manager, std::memory_order_relaxed);
    g_pending.store(kCutFrames, std::memory_order_relaxed);
    g_cuts.fetch_add(1, std::memory_order_relaxed);
}

// Game thread, once a frame per camera manager, from the world's tick (after its clear of the flag, before the draw).
void BeforeUpdate(void* manager)
{
    const int left = g_pending.load(std::memory_order_relaxed);
    if (left <= 0 || manager != g_pendingManager.load(std::memory_order_relaxed)) return;
    g_pending.store(left - 1, std::memory_order_relaxed);
    if (!g_enabled.load(std::memory_order_relaxed)) return;
    *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(manager) + g_cutOffset.load(std::memory_order_relaxed)) |=
        g_cutBit.load(std::memory_order_relaxed);
}

template <int N>
void UpdateHook(void* manager, float deltaTime)
{
    BeforeUpdate(manager);
    g_updateOrig[N].load(std::memory_order_relaxed)(manager, deltaTime);
}
constexpr UpdateCameraFn kUpdateHooks[kMaxTables] = {&UpdateHook<0>, &UpdateHook<1>, &UpdateHook<2>, &UpdateHook<3>};

int UpdateHookIndex(const void* p)
{
    for (int i = 0; i < kMaxTables; ++i)
        if (p == reinterpret_cast<void*>(kUpdateHooks[i])) return i;
    return -1;
}

// 81 89 <offset32> <bit32> C3: one bit, in a field inside a camera manager (UE 5.3's is about 0x2400 bytes).
bool DecodeCutSetter(const uint8_t* f, uint32_t* offset, uint32_t* bit)
{
    if (f[0] != 0x81 || f[1] != 0x89 || f[10] != 0xC3) return false;
    memcpy(offset, f + 2, 4);
    memcpy(bit, f + 6, 4);
    return *bit && !(*bit & (*bit - 1)) && *offset >= kViewTarget + 8 && *offset < 0x10000 && !(*offset & 3);
}

bool Discover(const GameModule& game, State* d, const char** why)
{
    const auto fns = FindAll(game.text, ParsePattern(kSetViewTarget));
    if (fns.size() != 1) {
        *why = fns.empty() ? "the camera manager's SetViewTarget was not found (changed by an update or by another mod)"
                           : "the camera manager's SetViewTarget was found more than once";
        return false;
    }
    const auto fwdSet = FindAll(game.text, ParsePattern(kForwardSetViewTarget));
    const auto fwdUpdate = FindAll(game.text, ParsePattern(kForwardUpdate));
    if (fwdSet.size() != 1 || fwdUpdate.size() != 1) {
        *why = "the player controller's forwarders to its camera manager were not found once each (vtable offsets unknown)";
        return false;
    }
    memcpy(&d->slotOffset, fwdSet[0] + kForwardSetViewTargetSlot, 4);
    memcpy(&d->updateOffset, fwdUpdate[0] + kForwardUpdateSlot, 4);
    if ((d->slotOffset & 7) || (d->updateOffset & 7) || d->updateOffset >= d->slotOffset || d->slotOffset > 0x2000) {
        *why = "the camera manager's vtable offsets are not the expected kind";
        return false;
    }
    d->fn = fns[0];
    d->numSlots = 0;
    int found = 0;
    for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
        if (*p != d->fn && *p != reinterpret_cast<void*>(&Hook)) continue;
        uint8_t* const table = reinterpret_cast<uint8_t*>(p) - d->slotOffset;
        void** const cutSlot = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(p) + kCutSlotDelta);
        void** const updateSlot = reinterpret_cast<void**>(table + d->updateOffset);
        if (table < game.rdata.begin || reinterpret_cast<uint8_t*>(cutSlot + 1) > game.rdata.end) {
            *why = "a vtable that holds SetViewTarget does not lie in the game's read-only data";
            return false;
        }
        const uint8_t* const setter = static_cast<const uint8_t*>(*cutSlot);
        uint32_t offset = 0, bit = 0;
        if (!game.text.Contains(setter) || !game.text.Contains(setter + 10) || !DecodeCutSetter(setter, &offset, &bit)) {
            *why = "the camera cut setter next to SetViewTarget differs (vtable layout changed)";
            return false;
        }
        if (found && (offset != d->cutOffset || bit != d->cutBit)) {
            *why = "the camera managers' vtables disagree on the camera cut flag";
            return false;
        }
        const int hooked = UpdateHookIndex(*updateSlot);
        void* const update = hooked >= 0 ? reinterpret_cast<void*>(g_updateOrig[hooked].load()) : *updateSlot;
        if (!game.text.Contains(static_cast<const uint8_t*>(update))) {
            *why = "a camera manager's UpdateCamera slot does not point into the game's code";
            return false;
        }
        d->cutOffset = offset;
        d->cutBit = bit;
        if (found < kMaxTables) {
            d->slots[found] = p;
            d->updateSlots[found] = updateSlot;
            d->updates[found] = update;
        }
        ++found;
    }
    if (found == 0 || found > kMaxTables) {
        *why = found ? "more vtables hold SetViewTarget than expected" : "no vtable slot holds SetViewTarget";
        return false;
    }
    d->numSlots = found;
    return true;
}

void Fill(const State& s, MenuCloseExposureInfo* out)
{
    out->fn = s.fn;
    out->numSlots = s.numSlots;
    out->firstSlot = s.slots[0];
    out->cutOffset = s.cutOffset;
    out->cutBit = s.cutBit;
    out->slotOffset = s.slotOffset;
    out->updateOffset = s.updateOffset;
    out->firstUpdateSlot = s.updateSlots[0];
    out->firstUpdate = s.updates[0];
    out->hook = reinterpret_cast<void*>(&Hook);
}

}  // namespace

bool MenuCloseExposureDiscover(const GameModule& game, MenuCloseExposureInfo* out)
{
    State d{};
    const char* why = "";
    if (!Discover(game, &d, &why)) return false;
    Fill(d, out);
    return true;
}

bool InstallMenuCloseExposureFix()
{
    if (g.numSlots) return true;
    const GameModule& game = Game();
    State d{};
    const char* why = "";
    if (!Discover(game, &d, &why)) {
        Log("[menuexp] %s: MenuCloseExposureFix not installed", why);
        return false;
    }
    g_orig.store(reinterpret_cast<SetViewTargetFn>(d.fn));
    g_cutOffset.store(d.cutOffset);
    g_cutBit.store(d.cutBit);
    const auto undo = [&d](int n) {
        for (int k = 0; k < n; ++k) {
            WritePointer(d.updateSlots[k], d.updates[k]);
            WritePointer(d.slots[k], d.fn);
        }
    };
    for (int i = 0; i < d.numSlots; ++i) {
        g_updateOrig[i].store(reinterpret_cast<UpdateCameraFn>(d.updates[i]));
        if (!WritePointer(d.updateSlots[i], reinterpret_cast<void*>(kUpdateHooks[i])) ||
            !WritePointer(d.slots[i], reinterpret_cast<void*>(&Hook))) {
            WritePointer(d.updateSlots[i], d.updates[i]);
            undo(i);
            Log("[menuexp] could not write a vtable slot: MenuCloseExposureFix not installed");
            return false;
        }
    }
    g = d;
    Log("[menuexp] camera manager SetViewTarget exe+0x%llX (vtable +0x%X) and UpdateCamera (vtable +0x%X) in %d table(s) "
        "(first exe+0x%llX), view target +0x%zX, camera cut flag +0x%X bit 0x%X (from the cut setter 0x%zX bytes after "
        "SetViewTarget's slot): a camera cut on the %d frames after the view leaves the player menu's preview box; installed",
        static_cast<unsigned long long>(d.fn - game.base), d.slotOffset, d.updateOffset, d.numSlots,
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(d.slots[0]) - d.slotOffset - game.base), kViewTarget,
        d.cutOffset, d.cutBit, kCutSlotDelta, kCutFrames);
    return true;
}

void SetMenuCloseExposureFix(bool enabled) { g_enabled.store(enabled, std::memory_order_relaxed); }

// Monitor thread, about once a second: finds the FName pool (once); a line for the first cut and then when the count has
// grown by 50.
void MenuCloseExposureTick()
{
    if (!g.numSlots) return;
    if (!g_pool.load(std::memory_order_acquire)) {
        if (const uint8_t* p = FindFNamePool(Game())) g_pool.store(p, std::memory_order_release);
    }
    const uint64_t n = g_cuts.load(std::memory_order_relaxed);
    if (n == g_cutsLogged || (g_cutsLogged && n < g_cutsLogged + 50)) return;
    Log("[menuexp] menu closes that got a camera cut (the view left the player menu's preview box): %llu so far",
        static_cast<unsigned long long>(n));
    g_cutsLogged = n;
}

bool MenuCloseExposureState(MenuCloseExposureInfo* out, uint64_t* cuts)
{
    if (!g.numSlots) return false;
    Fill(g, out);
    if (cuts) *cuts = g_cuts.load();
    return true;
}

// Self-test only: the SetViewTarget wrapper with a fake game function, name pool and flag place; then
// MenuCloseExposureTestUpdate = one UpdateCamera of that manager through table 0's wrapper.
void MenuCloseExposureTestCall(void* fakeOrig, const uint8_t* fakePool, uint32_t cutOffset, uint32_t cutBit, void* manager,
                               void* target)
{
    g_orig.store(reinterpret_cast<SetViewTargetFn>(fakeOrig));
    g_pool.store(fakePool);
    g_cutOffset.store(cutOffset);
    g_cutBit.store(cutBit);
    Hook(manager, target, nullptr);
}

void MenuCloseExposureTestUpdate(void* fakeUpdate, void* manager)
{
    g_updateOrig[0].store(reinterpret_cast<UpdateCameraFn>(fakeUpdate));
    kUpdateHooks[0](manager, 0.016f);
}

}  // namespace opf
