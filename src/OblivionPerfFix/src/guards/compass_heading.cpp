// CompassMountedHeadingFix (S-105; worker s105 2026-12-02): the HUD compass no longer shakes while you ride a horse in
// third person (seen with a gamepad, wired or Bluetooth; the view itself is steady). A game bug. Public default 0 until
// release prep.
//
// How the game sets the compass (build 19115871, findings "s105compass"):
//  - the old engine's HUD update (exe+0x66FC120) computes a heading H in degrees, 0..360: the player's heading (its
//    reference's z rotation) plus the player's seated look offset (PlayerCharacter +0x8E4, -90..90 degrees, set while
//    seated) through the player's vfunc +0x430 (exe+0x65F8DE0), plus an interior cell's north rotation; it posts H to the
//    Unreal side, where a small bridge (exe+0x476D9A0) tail-jumps to VHUDMainViewModel's setter (exe+0x492C200), which
//    stores CompassDirectionValue (+0xE4) = H + ThirdPersonCompassOffset (+0xE8);
//  - the player controller's tick (VAltarPlayerController, exe+0x487E3C0) sets ThirdPersonCompassOffset (exe+0x49378E0)
//    to the yaw between the camera actor and the controlled pawn (weak pointers +0x9B8 / +0x95C) when POV (+0x97A) is not
//    first person, else 0.
// So in third person the compass is H + (camera yaw - pawn yaw): the camera's facing, if H equals the pawn's yaw + 90 at
// the moment the offset was taken. On foot the pawn is the player, whose heading is H's own source. Mounted, the pawn is
// the horse: H (the old engine's heading, taken at its HUD update and applied later through a posted task) and the
// horse's Unreal yaw (taken in the controller's tick) are two samples of a turning horse at different moments; with
// analog steering the horse turns a little every frame and the difference, not the camera, moves the compass.
//
// The fix (two rel32 re-points, start-up only):
//  - the offset function's two calls of the offset setter go through a 16-byte stub that passes the controller on; after
//    the game's own setter, in third person while the pawn is not the player's own character (VOblivionPlayerCharacter;
//    mounted) and outside interiors, the heading the compass needs is noted: H' = camera yaw + 90 + the seated look
//    offset - the offset just set, wrapped to 0..360 as the game wraps H (the camera's yaw from its root's world rotation,
//    the same rotation the game's offset reads);
//  - the bridge's tail jump to the compass setter goes through a stub to a hook that, while such a note from the last
//    quarter second is there for this view model, passes H' instead of H. The setter then stores H' + offset = the
//    camera's facing + 90 + look offset: what the game shows when its two samples agree, with one sample.
// First person, on foot, interiors, menus and anything not recognised: the game's H, untouched. Off (live): the game's
// values, bit for bit (the hooks then only call the game's setters with the arguments they came with).
#include "common.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <windows.h>

namespace opf {
namespace {

// ---- patterns (build 19115871) ----
// VHUDMainViewModel's compass setter: sub rsp,38h; addss xmm1,[rcx+offset]; ucomiss xmm1,[rcx+value]; je; ...; movss [rcx+value],xmm1
constexpr const char* kSetter =
    "48 83 EC 38 F3 0F 58 89 ?? ?? ?? ?? 0F 2E 89 ?? ?? ?? ?? 74 ?? 8B 05 ?? ?? ?? ?? 48 8D 54 24 20 F2 0F 10 05 ?? ?? ?? ?? "
    "F3 0F 11 89 ?? ?? ?? ??";
constexpr size_t kSetterOffset = 8, kSetterValue = 0xF, kSetterStore = 0x2C;
// the view-model bridges (one per field; the compass one tail-jumps to the setter at +0x50)
constexpr const char* kBridge =
    "40 53 48 83 EC 30 0F 29 74 24 20 0F 28 F1 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 ?? E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 "
    "48 63 40 38 3B 42 38 7F ?? 48 8B C8 48 8B 42 30 4C 39 04 C8 74 ?? 33 DB 0F 28 CE 48 8B CB 0F 28 74 24 20 48 83 C4 30 5B E9";
constexpr size_t kBridgeJmp = 0x50;
// VAltarPlayerController's compass offset function (head): cmp byte [rcx+POV],0; je; add rcx,pawnWeak; call IsValid; ...
// lea rcx,[rdi+cameraWeak]; call IsValid; ... call FWeakObjectPtr::Get; mov rcx,[rax+root]; ...; movups xmm2,[rcx+quat+10h];
// lea rbx,[rcx+cache]; movups xmm1,[rcx+quat]
constexpr const char* kOffsetFn =
    "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 48 8D 6C 24 E0 48 81 EC 20 01 00 00 80 B9 ?? ?? ?? ?? 00 48 8B F9 "
    "0F 84 ?? ?? ?? ?? 48 81 C1 ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 8D 8F ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 "
    "0F 84 ?? ?? ?? ?? 0F 29 B4 24 10 01 00 00 48 8D 8F ?? ?? ?? ?? 0F 29 BC 24 00 01 00 00 44 0F 29 84 24 F0 00 00 00 "
    "44 0F 29 8C 24 E0 00 00 00 44 0F 29 94 24 D0 00 00 00 E8 ?? ?? ?? ?? 48 8B 88 ?? ?? ?? ?? 48 85 C9 74 ?? "
    "0F 10 91 ?? ?? ?? ?? 48 8D 99 ?? ?? ?? ?? 0F 10 89 ?? ?? ?? ??";
constexpr size_t kFnPov = 0x1E, kFnPawn = 0x2F, kFnIsValid = 0x33, kFnCam = 0x43, kFnIsValid2 = 0x47, kFnPawn2 = 0x5F,
                 kFnGet = 0x86, kFnRoot = 0x8E, kFnQuatHi = 0x9A, kFnQuat = 0xA8;
// the third-person tail: call Get (the view model); ...; call FQuat->FRotator; mov rcx,rbx; movsd xmm1,[rax+8] (yaw);
// cvtpd2ps xmm1,xmm1; call the offset setter (+0x22)
constexpr const char* kOffsetTail =
    "E8 ?? ?? ?? ?? 48 8D 54 24 20 48 8B D8 48 8D 4D B0 E8 ?? ?? ?? ?? 48 8B CB F2 0F 10 48 08 66 0F 5A C9 E8";
constexpr size_t kTailCall = 0x22;
// the first-person path: lea rcx,[rdi+viewModelWeak]; call Get; xorps xmm1,xmm1; mov rcx,rax; call the offset setter (+0x12)
constexpr const char* kOffsetZero = "48 8D 8F ?? ?? ?? ?? E8 ?? ?? ?? ?? 0F 57 C9 48 8B C8 E8";
constexpr size_t kZeroVm = 3, kZeroGet = 7, kZeroCall = 0x12;
// the offset setter: sub rsp,38h; ucomiss xmm1,[rcx+offset]; je; ...
constexpr const char* kOffsetSetter = "48 83 EC 38 0F 2E 89 ?? ?? ?? ?? 74 ?? 8B 05";
// the old engine's HUD heading: mov rcx,[player]; call getCell; mov rcx,rax; call north; movaps xmm6,xmm0; mov rcx,[player];
// mov rax,[rcx]; call [rax+vf]; addss xmm6,xmm0; mulss xmm6,[deg]
constexpr const char* kHud =
    "48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 0F 28 F0 48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 90 ?? ?? ?? ?? "
    "F3 0F 58 F0 F3 0F 59 35";
constexpr size_t kHudPlayer = 0, kHudGetCell = 7, kHudNorth = 0xF, kHudPlayer2 = 0x17, kHudVf = 0x23;
constexpr const char* kGetCell = "48 8B 81 ?? ?? ?? ?? C3";                 // mov rax,[rcx+cell]; ret
constexpr const char* kNorth = "F6 41 ?? 01 74 ?? 48 83 E9 80 E9";          // test byte [rcx+flags],1 (interior); je; ...
// the player's heading-with-look vfunc: push rbx; sub rsp,20h; mov rbx,rcx; call rotZ; addss xmm0,[rbx+look]; wrap 0..2pi
constexpr const char* kLookFn = "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? F3 0F 58 83 ?? ?? ?? ?? 0F 57 C9 0F 2F C8 76 ?? F3 0F 58 05";
constexpr const char* kRotZ = "F3 0F 10 41 ?? C3";                          // movss xmm0,[rcx+rotZ]; ret
constexpr char kPlayerClass[] = "VOblivionPlayerCharacter";
constexpr double kRadToDeg = 57.29577951308232;

using SetterFn = void (*)(void* vm, float v);
using WeakFn = void* (*)(const void* weak);
using ValidFn = bool (*)(const void* weak);

struct State {
    CompassHeadingInfo d{};
    SetterFn setter = nullptr, offsetSetter = nullptr;
    WeakFn get = nullptr;
    ValidFn isValid = nullptr;
    uint8_t* stub = nullptr;
    bool installed = false;
    std::atomic<bool> on{false};
    std::atomic<const uint8_t*> pool{nullptr};
    int poolTries = 0;
    // the note from the offset function (game thread): a sequence lock (odd = being written)
    std::atomic<uint32_t> seq{0};
    void* noteVm = nullptr;
    float noteH = 0;
    int64_t noteTicks = 0;
    int64_t freq = 1;
    // counts
    std::atomic<uint64_t> replaced{0}, notes{0}, posted{0};
    uint64_t loggedReplaced = 0, loggedNotes = 0;
    // the class verdicts (game thread): class -> 1 player character, 2 other
    const void* vcls[8] = {};
    uint8_t vval[8] = {};
    int vnext = 0;
} s;


int64_t Now()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

bool Fail(const char* why)
{
    Log("[compass] %s: CompassMountedHeadingFix not installed", why);
    return false;
}

// An object's own name, from the FName pool (as menus/menu_load_keep.cpp), or false.
bool ObjectNameIs(const uint8_t* pool, const void* obj, const char* want)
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

// 1 = the pawn is (a subclass of) VOblivionPlayerCharacter, 2 = not, 0 = not known (name pool not found yet)
int PawnVerdict(const void* pawn)
{
    const uint8_t* const pool = s.pool.load(std::memory_order_acquire);
    if (!pool) return 0;
    const void* const cls = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(pawn) + 0x10);
    for (int i = 0; i < 8; ++i)
        if (s.vcls[i] == cls) return s.vval[i];
    int v = 2;
    const void* c = cls;
    for (int depth = 0; c && depth < 24; ++depth) {
        if (ObjectNameIs(pool, c, kPlayerClass)) {
            v = 1;
            break;
        }
        c = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(c) + 0x40);  // UStruct::SuperStruct
    }
    s.vcls[s.vnext] = cls;
    s.vval[s.vnext] = static_cast<uint8_t>(v);
    s.vnext = (s.vnext + 1) & 7;
    return v;
}

void* WeakGet(const uint8_t* pc, uint32_t off)
{
    const void* const weak = pc + off;
    return s.isValid(weak) ? s.get(weak) : nullptr;
}

double RootYaw(const void* actor)
{
    const uint8_t* const root = *reinterpret_cast<uint8_t* const*>(static_cast<const uint8_t*>(actor) + s.d.rootOff);
    if (!root) return std::nan("");
    double q[4];
    memcpy(q, root + s.d.quatOff, sizeof q);
    return CompassYawFromQuat(q[0], q[1], q[2], q[3]);
}

// The third-person reading at the offset function (game thread). Returns true when the fix applies; fills the sample.
bool SampleAt(const uint8_t* pc, void* vm, CompassSample* out)
{
    *out = {};
    __try {
        out->pov = pc[s.d.povOff];
        void* const pawn = WeakGet(pc, s.d.pawnOff);
        void* const cam = WeakGet(pc, s.d.camOff);
        out->vmOk = WeakGet(pc, s.d.vmOff) == vm;
        if (pawn) {
            out->pawnYaw = RootYaw(pawn);
            out->verdict = static_cast<uint8_t>(PawnVerdict(pawn));
        }
        if (cam) out->camYaw = RootYaw(cam);
        const uint8_t* const player = *reinterpret_cast<uint8_t* const*>(s.d.playerSlot);
        if (player) {
            out->playerOk = *reinterpret_cast<uint8_t* const*>(*reinterpret_cast<uint8_t* const*>(player) + s.d.vfOff) == s.d.lookFn;
            out->look = *reinterpret_cast<const float*>(player + s.d.lookOff);
            out->rotZ = *reinterpret_cast<const float*>(player + s.d.rotZOff);
            const uint8_t* const cell = *reinterpret_cast<uint8_t* const*>(player + s.d.cellOff);
            out->interior = cell && (cell[s.d.interiorOff] & 1);
        }
        return out->pov != 0 && pawn && cam && out->vmOk && out->verdict == 2 && player && out->playerOk && !out->interior &&
               std::isfinite(out->camYaw) && std::isfinite(out->look);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

float ReadFloat(const void* p, uint32_t off)
{
    __try {
        return *reinterpret_cast<const float*>(static_cast<const uint8_t*>(p) + off);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return std::nanf("");
    }
}

// the offset function's calls of the offset setter (via the stub: r8 = the controller)
void OffsetHook(void* vm, float off, void* pc)
{
    s.offsetSetter(vm, off);
    const bool on = s.on.load(std::memory_order_relaxed);
    constexpr void* obs = nullptr;
    if ((!on && !obs) || !vm || !pc) return;
    CompassSample smp;
    const bool applies = SampleAt(static_cast<const uint8_t*>(pc), vm, &smp);
    const float h = applies ? CompassTargetHeading(smp.camYaw, smp.look, off) : 0.0f;
    if (on) {
        s.seq.fetch_add(1, std::memory_order_acq_rel);
        s.noteVm = applies ? vm : nullptr;
        s.noteH = h;
        s.noteTicks = Now();
        s.seq.fetch_add(1, std::memory_order_acq_rel);
        if (applies) s.notes.fetch_add(1, std::memory_order_relaxed);
    }
}

// the bridge's tail jump to the compass setter (via the stub)
void BridgeHook(void* vm, float h)
{
    float use = h;
    if (s.on.load(std::memory_order_relaxed)) {
        s.posted.fetch_add(1, std::memory_order_relaxed);
        for (int tries = 0; tries < 4; ++tries) {
            const uint32_t a = s.seq.load(std::memory_order_acquire);
            if (a & 1) continue;
            void* const nvm = s.noteVm;
            const float nh = s.noteH;
            const int64_t nt = s.noteTicks;
            if (s.seq.load(std::memory_order_acquire) != a) continue;
            if (nvm && nvm == vm && Now() - nt < s.freq / 4) {
                use = nh;
                s.replaced.fetch_add(1, std::memory_order_relaxed);
            }
            break;
        }
    }
    s.setter(vm, use);
}


void Put32(uint8_t* p, int32_t v) { memcpy(p, &v, 4); }

// mov r8,rdi (optional); jmp [rip+0]; dq target  -> 9 / 14 bytes
size_t BuildJump(uint8_t* c, const void* target, bool passRdi)
{
    size_t n = 0;
    if (passRdi) {
        c[n++] = 0x49;
        c[n++] = 0x89;
        c[n++] = 0xF8;  // mov r8,rdi
    }
    c[n++] = 0xFF;
    c[n++] = 0x25;
    Put32(c + n, 0);
    n += 4;
    const uint64_t t = reinterpret_cast<uint64_t>(target);
    memcpy(c + n, &t, 8);
    return n + 8;
}

bool Rel32Fits(const uint8_t* from, const uint8_t* to) { return to - from == static_cast<int32_t>(to - from); }

}  // namespace

// ---- maths (also the self-test's) ----
double CompassYawFromQuat(double x, double y, double z, double w)
{
    // FQuat::Rotator's yaw (UE 5.3): atan2(2(WZ + XY), 1 - 2(Y^2 + Z^2)) in degrees
    return std::atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z)) * kRadToDeg;
}

float CompassTargetHeading(double camYaw, double lookRad, float offset)
{
    // the heading that makes the setter's H + offset the camera's facing (+90: the old engine's heading of a Unreal yaw)
    // plus the seated look offset; wrapped to [0, 360) as the game's own H
    double h = camYaw + 90.0 + lookRad * kRadToDeg - static_cast<double>(offset);
    h = std::fmod(h, 360.0);
    if (h < 0.0) h += 360.0;
    float f = static_cast<float>(h);
    if (f >= 360.0f) f = 0.0f;  // rounding up to 360 in float
    return f;
}

bool CompassHeadingDiscover(const GameModule& game, CompassHeadingInfo* out)
{
    *out = {};
    auto u32 = [](const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; };
    const auto setters = FindAll(game.text, ParsePattern(kSetter));
    out->setterMatches = setters.size();
    if (setters.size() != 1) return false;
    out->setter = setters[0];
    out->offsetOff = u32(out->setter + kSetterOffset);
    out->valueOff = u32(out->setter + kSetterValue);
    if (u32(out->setter + kSetterStore) != out->valueOff || out->valueOff > 0x1000 || out->offsetOff > 0x1000) return false;
    for (uint8_t* b : FindAll(game.text, ParsePattern(kBridge)))
        if (RipTarget(b + kBridgeJmp, 1, 5) == out->setter) {
            if (out->bridgeJmp) return false;  // twice
            out->bridgeJmp = b + kBridgeJmp;
        }
    if (!out->bridgeJmp) return false;
    const auto fns = FindAll(game.text, ParsePattern(kOffsetFn));
    out->offsetFnMatches = fns.size();
    if (fns.size() != 1) return false;
    uint8_t* const fn = fns[0];
    out->offsetFn = fn;
    out->povOff = u32(fn + kFnPov);
    out->pawnOff = u32(fn + kFnPawn);
    out->camOff = u32(fn + kFnCam);
    out->rootOff = u32(fn + kFnRoot);
    out->quatOff = u32(fn + kFnQuat);
    out->isValid = RipTarget(fn + kFnIsValid, 1, 5);
    out->weakGet = RipTarget(fn + kFnGet, 1, 5);
    if (u32(fn + kFnPawn2) != out->pawnOff || RipTarget(fn + kFnIsValid2, 1, 5) != out->isValid ||
        u32(fn + kFnQuatHi) != out->quatOff + 0x10)
        return false;
    if (out->povOff > 0x2000 || out->pawnOff > 0x2000 || out->camOff > 0x2000 || out->rootOff > 0x1000 || out->quatOff > 0x1000)
        return false;
    // the two calls of the offset setter, inside this function
    const Section window{fn, fn + 0x400};
    const auto tails = FindAll(window, ParsePattern(kOffsetTail));
    const auto zeros = FindAll(window, ParsePattern(kOffsetZero));
    if (tails.size() != 1 || zeros.size() != 1) return false;
    out->tailCall = tails[0] + kTailCall;
    out->zeroCall = zeros[0] + kZeroCall;
    out->vmOff = u32(zeros[0] + kZeroVm);
    out->offsetSetter = RipTarget(out->tailCall, 1, 5);
    if (RipTarget(out->zeroCall, 1, 5) != out->offsetSetter || RipTarget(zeros[0] + kZeroGet, 1, 5) != out->weakGet ||
        RipTarget(tails[0], 1, 5) != out->weakGet || out->vmOff > 0x2000)
        return false;
    if (!game.text.Contains(out->offsetSetter) || !MatchesAt(out->offsetSetter, ParsePattern(kOffsetSetter)) ||
        u32(out->offsetSetter + 7) != out->offsetOff)
        return false;
    // the old engine's HUD heading: the player singleton, its cell and the interior flag, the heading-with-look vfunc
    const auto huds = FindAll(game.text, ParsePattern(kHud));
    out->hudMatches = huds.size();
    if (huds.size() != 1) return false;
    uint8_t* const hud = huds[0];
    out->playerSlot = RipTarget(hud + kHudPlayer, 3, 7);
    if (RipTarget(hud + kHudPlayer2, 3, 7) != out->playerSlot || !game.data.Contains(out->playerSlot)) return false;
    const uint8_t* const getCell = RipTarget(hud + kHudGetCell, 1, 5);
    const uint8_t* const north = RipTarget(hud + kHudNorth, 1, 5);
    if (!game.text.Contains(getCell) || !game.text.Contains(north) || !MatchesAt(getCell, ParsePattern(kGetCell)) ||
        !MatchesAt(north, ParsePattern(kNorth)))
        return false;
    out->cellOff = u32(getCell + 3);
    out->interiorOff = north[2];
    out->vfOff = u32(hud + kHudVf);
    if (out->cellOff > 0x1000 || (out->vfOff & 7) || out->vfOff > 0x2000) return false;
    const auto looks = FindAll(game.text, ParsePattern(kLookFn));
    if (looks.size() != 1) return false;
    out->lookFn = looks[0];
    out->lookOff = u32(out->lookFn + 0x12);
    const uint8_t* const rotZ = RipTarget(out->lookFn + 9, 1, 5);
    if (!game.text.Contains(rotZ) || !MatchesAt(rotZ, ParsePattern(kRotZ)) || out->lookOff > 0x2000) return false;
    out->rotZOff = rotZ[4];
    return true;
}

bool InstallCompassMountedHeadingFix(bool beforeGameCode)
{
    if (s.installed) return true;
    if (!beforeGameCode) return Fail("only installed while the game starts");
    const GameModule& game = Game();
    CompassHeadingInfo d{};
    if (!CompassHeadingDiscover(game, &d)) {
        Log("[compass] the compass setter, its bridge, the controller's offset function or the old engine's HUD heading not "
            "found as expected (setter %zu, offset function %zu, HUD %zu matches): CompassMountedHeadingFix not installed",
            d.setterMatches, d.offsetFnMatches, d.hudMatches);
        return false;
    }
    uint8_t* const mem = AllocNearGame(0x1000);
    if (!mem) return Fail("no free memory near the game's code");
    memset(mem, 0xCC, 0x1000);
    uint8_t* const offStub = mem;           // mov r8,rdi; jmp OffsetHook
    uint8_t* const bridgeStub = mem + 0x20; // jmp BridgeHook
    BuildJump(offStub, reinterpret_cast<const void*>(&OffsetHook), true);
    BuildJump(bridgeStub, reinterpret_cast<const void*>(&BridgeHook), false);
    DWORD old;
    if (!VirtualProtect(mem, 0x1000, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return Fail("stub");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, 0x1000);
    if (!Rel32Fits(d.tailCall + 5, offStub) || !Rel32Fits(d.zeroCall + 5, offStub) || !Rel32Fits(d.bridgeJmp + 5, bridgeStub)) {
        FreeOwnCode(mem);
        return Fail("the stub is out of reach");
    }
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    s.freq = f.QuadPart;
    s.d = d;
    s.setter = reinterpret_cast<SetterFn>(d.setter);
    s.offsetSetter = reinterpret_cast<SetterFn>(d.offsetSetter);
    s.get = reinterpret_cast<WeakFn>(d.weakGet);
    s.isValid = reinterpret_cast<ValidFn>(d.isValid);
    s.stub = mem;
    uint8_t r1[4], r2[4], r3[4], o1[4], o2[4];
    Put32(r1, static_cast<int32_t>(offStub - (d.tailCall + 5)));
    Put32(r2, static_cast<int32_t>(offStub - (d.zeroCall + 5)));
    Put32(r3, static_cast<int32_t>(bridgeStub - (d.bridgeJmp + 5)));
    memcpy(o1, d.tailCall + 1, 4);
    memcpy(o2, d.zeroCall + 1, 4);
    if (!WriteCode(d.tailCall + 1, r1)) {
        FreeOwnCode(mem);
        return Fail("could not write the offset function's call");
    }
    if (!WriteCode(d.zeroCall + 1, r2)) {
        WriteCode(d.tailCall + 1, o1);
        FreeOwnCode(mem);
        return Fail("could not write the offset function's first-person call");
    }
    if (!WriteCode(d.bridgeJmp + 1, r3)) {
        WriteCode(d.tailCall + 1, o1);
        WriteCode(d.zeroCall + 1, o2);
        FreeOwnCode(mem);
        return Fail("could not write the compass bridge's jump");
    }
    s.installed = true;
    Log("[compass] installed: compass setter exe+0x%llX (value +0x%X, offset +0x%X), bridge jump exe+0x%llX, offset function "
        "exe+0x%llX (calls exe+0x%llX / exe+0x%llX -> exe+0x%llX; POV +0x%X, pawn +0x%X, camera +0x%X, view model +0x%X, root "
        "+0x%X, rotation +0x%X), player exe+0x%llX (cell +0x%X interior bit +0x%X, look +0x%X, heading +0x%X, vfunc +0x%X)",
        static_cast<unsigned long long>(d.setter - game.base), d.valueOff, d.offsetOff,
        static_cast<unsigned long long>(d.bridgeJmp - game.base), static_cast<unsigned long long>(d.offsetFn - game.base),
        static_cast<unsigned long long>(d.tailCall - game.base), static_cast<unsigned long long>(d.zeroCall - game.base),
        static_cast<unsigned long long>(d.offsetSetter - game.base), d.povOff, d.pawnOff, d.camOff, d.vmOff, d.rootOff, d.quatOff,
        static_cast<unsigned long long>(d.playerSlot - game.base), d.cellOff, d.interiorOff, d.lookOff, d.rotZOff, d.vfOff);
    return true;
}

void SetCompassMountedHeadingFix(bool on)
{
    if (!s.installed) return;
    if (s.on.exchange(on) != on)
        Log("[compass] %s", on ? "mounted in third person the compass follows the camera (one sample)"
                               : "the game's compass heading");
}

// Monitor thread, every second (not tied to StatsIntervalSeconds: without the pool the fix never applies): the name pool.
void CompassMountedHeadingTick()
{
    if (!s.installed) return;
    const bool want = s.on.load();
    if (want && !s.pool.load() && s.poolTries < 120) {
        ++s.poolTries;
        if (const uint8_t* p = FindFNamePool(Game())) {
            s.pool.store(p, std::memory_order_release);
            Log("[compass] the name pool found: mounted is told from the pawn's class");
        } else if (s.poolTries == 120) {
            Log("[compass] the name pool not found: the compass keeps the game's heading");
        }
    }
}

// Monitor thread (stats interval): one line when the counts changed.
void LogCompassMountedHeadingStats()
{
    if (!s.installed) return;
    const uint64_t r = s.replaced.load(), n = s.notes.load();
    if (r == s.loggedReplaced && n == s.loggedNotes) return;
    s.loggedReplaced = r;
    s.loggedNotes = n;
    Log("[compass] mounted third-person headings %llu of %llu posted, from %llu camera readings",
        static_cast<unsigned long long>(r), static_cast<unsigned long long>(s.posted.load()), static_cast<unsigned long long>(n));
}

bool CompassHeadingInstalledInfo(uint8_t** stub)
{
    if (!s.installed) return false;
    *stub = s.stub;
    return true;
}


}  // namespace opf
