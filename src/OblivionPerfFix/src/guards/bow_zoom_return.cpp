// BowZoomReturnFix: the bow's zoom (Marksman 50, hold Block with the bow drawn) eases back out when Block is released
// after the zoom had finished, as it already does when Block is released earlier. A bug of the game itself (also
// without this mod). GitHub #103.
// Found and fixed by luisAzcuaga (pull request #104, issue #103); the measurements in this file are theirs. Ported into
// the lab tree; default 0 in the ini until a release.
//
// The player camera (VAltarPlayerCameraManager) blends from one camera setting to the next over a transition time: its
// update writes the blended values into its current setting (CurrentCameraSettingData) and applies them to the view,
// and a new transition starts from that current setting. The zoom is such a setting with its own field of view
// (DesiredOverrideFieldOfView 50 against the normal 75 here).
// When a transition has finished, the update runs this each frame (build 19115871, exe+0x489E78E):
//     if (current.fov differs from the base fov) {
//         current.fov = base fov + current.fovOffset;          <- always
//         if (the target setting has no fov of its own) apply the current setting to the view;
//     }
// So once the zoom-in has finished, the current setting's field of view is put back to the normal one, but not
// applied: the view stays zoomed (50) while the current setting says 75. Releasing Block then starts the transition
// back from 75 to 75, nothing is blended, and the first applied frame jumps from 50 to 75. Released before the zoom-in
// has finished, the current setting still holds the blended value, and the view eases back (luisAzcuaga's measurement: 0.4 s from
// 70; one frame from 50).
//
// The fix makes the write part of the condition, as the apply already is:
//     if (current.fov differs from the base fov && the target setting has no fov of its own) {
//         current.fov = base fov + current.fovOffset;  apply;
//     }
// A finished transition to a setting with its own field of view leaves the current setting at the last blended value,
// which is that field of view and what the view shows. The next transition then starts from what is on screen. With
// a target that has no field of view of its own nothing changes. Not only the bow: the conversation and persuasion cameras
// (ForceSetDialogueFOV exe+0x48836C0, UpdateDialogueCamera exe+0x489EEA0) write the target's own field of view (+0x2AF0)
// too, so leaving one of those views can ease where the game jumps (my own test showed it for a conversation: at its end in first person the view went from about 86 to 75
// degrees in one step with the fix off and over about 0.36 s with it on, to the same end value; and for the zoom itself, with a bow
// drawn, Marksman 60 and Block held 3 s: 50 to 75 degrees in one frame with the fix off, eased over about 0.6 s with it on).
// The store instruction becomes a call to a small stub
// that keeps the comparison's flags for the branch that follows it; with the key at 0 the stub does the game's store.
#include "common.h"

#include <cstring>

namespace opf {
namespace {

//   F3 0F 58 BF 84 24 00 00    addss xmm7,[rdi+2484h]     ; base fov + the current setting's fov offset
//   F3 0F 10 87 F0 2A 00 00    movss xmm0,[rdi+2AF0h]     ; the target setting's own fov
//   0F 54 C1                   andps xmm0,xmm1            ; its absolute value
//   0F 2F C2                   comiss xmm0,xmm2           ; against the tolerance
//   F3 0F 11 BF 80 24 00 00    movss [rdi+2480h],xmm7     ; the current setting's fov   <- becomes `call stub` + a 3-byte nop
//   77 08                      ja +8                      ; the target has its own fov: no apply
//   48 8B CF                   mov rcx,rdi
//   E8 xx xx xx xx             call apply
constexpr char kSite[] =
    "F3 0F 58 BF ?? ?? 00 00 F3 0F 10 87 ?? ?? 00 00 0F 54 C1 0F 2F C2 F3 0F 11 BF ?? ?? 00 00 77 08 48 8B CF E8 ?? ?? ?? ??";
constexpr size_t kOffsetDisp = 4, kTargetDisp = 12, kStore = 22, kStoreDisp = 26, kStoreSize = 8;

struct Shared {  // read and written by the stub
    volatile uint8_t on = 0;
    uint8_t pad[7] = {};
    volatile uint64_t kept = 0;  // frames in which the store was left out (game thread)
};
Shared g_shared;
static_assert(offsetof(Shared, kept) == 8, "the stub counts at +8");

// The stub, 64 bytes. The comparison's flags are live at the replaced store and are used by the `ja` after it.
constexpr uint8_t kStub[64] = {
    0x9C,                                            //  0  pushfq
    0x50,                                            //  1  push rax
    0x48, 0x8B, 0x05, 0x2F, 0x00, 0x00, 0x00,        //  2  mov rax,[rip+47]      (the slot at +56: &g_shared)
    0x80, 0x38, 0x00,                                //  9  cmp byte ptr [rax],0  (on?)
    0x58,                                            // 12  pop rax
    0x74, 0x1C,                                      // 13  je +28 (-> 43, off: the game's store)
    0x9D,                                            // 15  popfq
    0x77, 0x09,                                      // 16  ja +9  (-> 27, the target has its own fov: no store)
    0xF3, 0x0F, 0x11, 0xBF, 0, 0, 0, 0,              // 18  movss [rdi+d32],xmm7  (the game's store; d32 from the site)
    0xC3,                                            // 26  ret
    0x9C,                                            // 27  pushfq
    0x50,                                            // 28  push rax
    0x48, 0x8B, 0x05, 0x14, 0x00, 0x00, 0x00,        // 29  mov rax,[rip+20]      (the slot)
    0x48, 0xFF, 0x40, 0x08,                          // 36  inc qword ptr [rax+8] (kept)
    0x58,                                            // 40  pop rax
    0x9D,                                            // 41  popfq
    0xC3,                                            // 42  ret
    0x9D,                                            // 43  popfq
    0xF3, 0x0F, 0x11, 0xBF, 0, 0, 0, 0,              // 44  movss [rdi+d32],xmm7
    0xC3,                                            // 52  ret
    0xCC, 0xCC, 0xCC,
    0, 0, 0, 0, 0, 0, 0, 0,                          // 56  the slot
};
constexpr size_t kStubStoreOn = 18, kStubStoreOff = 44, kStubSlot = 56;

struct State {
    uint8_t* site = nullptr;  // the store
    uint8_t* stub = nullptr;
    uint32_t fovOff = 0, targetFovOff = 0;
};
State s;
uint64_t g_keptLogged = 0;

bool Fail(const char* why)
{
    Log("[bowzoom] %s: BowZoomReturnFix not installed", why);
    return false;
}

}  // namespace

bool BowZoomReturnDiscover(const GameModule& game, uint8_t** store, uint32_t* fovOff, uint32_t* targetFovOff, const char** why)
{
    static const char* dummy;
    if (!why) why = &dummy;
    const std::vector<uint8_t*> hits = FindAll(game.text, ParsePattern(kSite));
    if (hits.size() != 1) {
        *why = hits.empty() ? "the camera update's finished-transition field of view store was not found" : "more than one field of view store matches";
        return false;
    }
    uint32_t add = 0, target = 0, fov = 0;
    memcpy(&add, hits[0] + kOffsetDisp, 4);
    memcpy(&target, hits[0] + kTargetDisp, 4);
    memcpy(&fov, hits[0] + kStoreDisp, 4);
    if (add != fov + 4 || target <= add || target - fov > 0x2000 || (fov & 3)) {
        *why = "the camera settings' field of view offsets are not laid out as known";
        return false;
    }
    *store = hits[0] + kStore;
    *fovOff = fov;
    *targetFovOff = target;
    return true;
}

bool ApplyBowZoomReturnFix()
{
    if (s.stub) {
        Log("[bowzoom] already installed");
        return true;
    }
    const GameModule& game = Game();
    uint8_t* store = nullptr;
    uint32_t fov = 0, target = 0;
    const char* why = "";
    if (!BowZoomReturnDiscover(game, &store, &fov, &target, &why)) return Fail(why);
    uint8_t* const stub = AllocNearGame(sizeof kStub);
    if (!stub) return Fail("no memory near the game's code");
    memcpy(stub, kStub, sizeof kStub);
    memcpy(stub + kStubStoreOn, store, kStoreSize);   // the game's own store instruction, twice
    memcpy(stub + kStubStoreOff, store, kStoreSize);
    void* const shared = &g_shared;
    memcpy(stub + kStubSlot, &shared, sizeof shared);
    DWORD old;
    if (!VirtualProtect(stub, sizeof kStub, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, sizeof kStub);
    const int64_t rel = stub - (store + 5);
    if (rel > 0x7FFF0000ll || rel < -0x7FFF0000ll) {
        FreeOwnCode(stub);
        return Fail("stub out of reach");
    }
    uint8_t patch[kStoreSize] = {0xE8, 0, 0, 0, 0, 0x0F, 0x1F, 0x00};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    if (!WriteCode(store, patch)) {
        FreeOwnCode(stub);
        return Fail("could not write the call");
    }
    s.site = store;
    s.stub = stub;
    s.fovOff = fov;
    s.targetFovOff = target;
    Log("[bowzoom] the camera update's finished-transition field of view store at exe+0x%llX (current +0x%X, target +0x%X) is "
        "left out when the target setting has its own field of view (the bow's zoom eases back out after a finished zoom-in): "
        "fix installed",
        static_cast<unsigned long long>(store - game.base), fov, target);
    return true;
}

void SetBowZoomReturnFixEnabled(bool enabled)
{
    if (!s.stub) return;
    const uint8_t v = enabled ? 1 : 0;
    if (g_shared.on != v) {
        g_shared.on = v;
        Log("[bowzoom] BowZoomReturnFix %s", enabled ? "on" : "off (the game's store)");
    }
}

void LogBowZoomReturnFixStats()
{
    if (!s.stub) return;
    const uint64_t kept = g_shared.kept;
    if (kept == g_keptLogged) return;
    Log("[bowzoom] the current camera setting kept its own field of view in %llu frames (%llu since the last line)",
        static_cast<unsigned long long>(kept), static_cast<unsigned long long>(kept - g_keptLogged));
    g_keptLogged = kept;
}

bool BowZoomReturnFixInfo(BowZoomReturnInfo* out)
{
    if (!s.stub) return false;
    out->site = s.site;
    out->stub = s.stub;
    out->shared = &g_shared;
    out->fovOff = s.fovOff;
    out->targetFovOff = s.targetFovOff;
    out->enabled = g_shared.on != 0;
    out->kept = g_shared.kept;
    return true;
}

}  // namespace opf
