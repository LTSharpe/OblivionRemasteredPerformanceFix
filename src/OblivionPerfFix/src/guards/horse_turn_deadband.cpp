// HorseTurnDeadBand (S-105; 2026-12-02, third design): with a gamepad, the horse you ride no longer zigzags with the left
// stick's small movements. A game bug (the stock game with a pad). Public default 0 until release prep.
//
// What the game does (build 19115871): the ridden horse's movement component (VHorseMovementComponent, a
// UCharacterMovementComponent) turns the horse toward the direction it is pushed (bOrientRotationToMovement; UE 5.3
// UCharacterMovementComponent::PhysicsRotation): every frame the desired rotation is ComputeOrientToMovementRotation = the
// rotation of the acceleration, and the horse turns toward it by at most RotationRate x the frame time (FixedTurn), for any
// difference above 0.001 degrees. The horse class forms that acceleration in its own AddInputVector: it keeps the raw input
// vector (the camera's yaw plus the stick's angle), measures the angle from the horse's nose to it, limits that angle to one
// frame's turn (atan(RotationRate.Yaw x the world's frame time)) and passes on the nose direction turned by the limited
// angle. So the turn target is never more than one frame's turn ahead of the horse, and the horse lands on it each frame.
// A gamepad's stick never rests: its reading wanders by a few counts (one tested pad: the raw direction moved over about
// 5 degrees within a second with the camera still), so the horse turns a little left, then right, frame after frame
// (seen: steps of up to one frame's turn, 1.37 degrees, about 11 reversals a second; the compass shook with it). Keyboard
// directions are exact (0, 45, 90 ...), so with keys the horse is steady. Later engine versions (5.4-5.7) keep the same
// 0.001-degree tolerance.
//
// The fix (one vtable slot, VHorseMovementComponent::ComputeOrientToMovementRotation; nothing else is patched): for the
// horse the player rides only (its character's controller is a PlayerController), in gamepad input mode only, the turn
// gets play of the band's width around the horse (a backlash): with d = the true direction's angle from the horse's nose,
//  - |d| within the band: no turn this frame (the target handed back is the horse's own yaw);
//  - beyond the band: the horse turns as the game does, but stops the band short of the stick's direction (at most the
//    game's own step for the frame). A turn that needs the full step or more is the game's value, untouched: big turns
//    start in the same frame and run at the game's rate; a slow steady turn is followed at the stick's own speed, the
//    band behind it.
// No heading is kept: every frame decides from the horse's yaw and the stick's direction of that frame, so the fix cannot
// lock the horse, and a stick direction more than the band from the horse always turns it toward the stick. What the play
// does keep from the horse: it may rest up to the band away from the stick's exact direction, and after a turn one way a
// correction back is ignored until the stick has moved back by up to twice the band (band 2: a 4-degree nudge back does
// not turn the horse, 5 degrees turns it 1).
// d is the game's own asked turn whenever that agrees with the raw input vector the horse class keeps (within 0.05
// degrees: the game's target then points at the stick's direction itself, less than one frame's turn away). When the two
// differ, the game's target is the nose turned by the frame's limit toward a direction further away, and d comes from the
// raw input, but only while that vector counts, points the same way and is further away than the asked turn; in every
// other case (no raw input, a disagreement that does not fit) the game's value goes through untouched. Whether the vector
// counts is state kept over time (a trust timer): it counts for 0.15 s after it agreed with the game's own target, and
// each limited frame that fits renews that, for at most 1 s after the last exact agreement: the band can be more than one
// frame's turn, and the horse then rests, or follows a steady turn, further from the stick's direction than the game's
// target ever agrees. When the second runs out the game's own steps bring the horse within one frame's turn of the
// stick's direction, where the two agree again: a catch-up step of one frame's turn at 60 fps (about every 1.2 s in a
// very steady turn), up to the band at high frame rates (at 144 fps a resting horse can close in by up to the band over
// a few frames), none at 30 fps (one frame's turn is then above the band). The frame time and the turn rate are not read,
// but the game's per-frame limit decides how often an exact agreement can happen. A vector that is not this frame's stick
// could so hold the horse for 1.15 s at the very most. (The two earlier designs held a target near the horse: because
// the game's target is at most one step ahead of the horse, it never left their band and gentle turns were locked.)
// Only while the game is in gamepad input mode (UCommonInputSubsystem::CurrentInputType == Gamepad, the mode that switches
// the on-screen button prompts): with keyboard and mouse the game's value is returned untouched, bit for bit.
// Other horses, NPC riders, the player on foot (another class), the stick released (no acceleration): the game's value.
// Off (HorseTurnDeadBand=0, live): the game's value, bit for bit.
#include "common.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>
#include <windows.h>

namespace opf {
namespace {

// ---- patterns (build 19115871) ----
// UCharacterMovementComponent::PhysicsRotation (head): test byte [rcx+flags],0Ch; ...; call [rax+HasValidData]; ...;
// mov rax,[rdi+CharacterOwner]; cmp qword [rax+Controller],0
constexpr const char* kPhysRot =
    "48 89 7C 24 20 55 48 8D 6C 24 ?? 48 81 EC ?? ?? ?? ?? F6 81 ?? ?? ?? ?? 0C 48 8B F9 0F 29 B4 24 ?? ?? ?? ?? 0F 28 F1 "
    "0F 84 ?? ?? ?? ?? 48 8B 01 FF 90 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 8B 87 ?? ?? ?? ?? 48 83 B8 ?? ?? ?? ?? 00";
constexpr size_t kPrOwner = 0x41, kPrController = 0x48;
// ... its call of ComputeOrientToMovementRotation: lea rcx,[DeltaRot]; mov [rsp+20h],rcx; lea r8,[Current]; mov rcx,rdi;
// lea rdx,[ret]; movaps xmm3,xmm6 (DeltaTime); call [rax+slot]
constexpr const char* kCoCall = "48 8B 07 48 8D 4C 24 ?? 48 89 4C 24 20 4C 8D 44 24 ?? 48 8B CF 48 8D 54 24 ?? 0F 28 DE FF 90";
constexpr size_t kCoCallDisp = 0x1F;
// ... and of the controller's GetDesiredRotation (the bUseControllerDesiredRotation path): mov rax,[rbx]; mov rcx,rbx;
// lea rdx,[ret]; call [rax+slot]
constexpr const char* kGdrCall = "48 8B 03 48 8B CB 48 8D 54 24 ?? FF 90";
constexpr size_t kGdrCallDisp = 0xD;
// VHorseMovementComponent::ComputeOrientToMovementRotation (stock body + a flag that reverses the direction): loads the
// Acceleration's X, Z, Y ...
constexpr const char* kHorseCo =
    "40 53 48 83 EC 60 F2 0F 10 A9 ?? ?? ?? ?? 48 8B DA F2 0F 10 A1 ?? ?? ?? ?? 0F 28 D5 F2 0F 10 1D ?? ?? ?? ?? 0F 28 CC "
    "F2 0F 59 D5 0F 29 74 24 50 F2 0F 10 B1 ?? ?? ?? ??";
constexpr size_t kCoAccX = 0xA, kCoAccZ = 0x15, kCoAccY = 0x34;
// ... its reverse flag: cmp byte [rcx+flag],0; je; movsd xmm0,[sign mask]; xorps xmm1,xmm0; xorps xmm2,xmm0; xorps xmm4,xmm0
constexpr const char* kHorseCoFlag = "80 B9 ?? ?? ?? ?? 00 74 ?? F2 0F 10 05 ?? ?? ?? ?? 0F 57 C8 0F 57 D0 0F 57 E0";
// VHorseMovementComponent::PhysicsRotation (sets bOrientRotationToMovement while the horse moves, calls the base):
constexpr const char* kHorsePr =
    "48 89 5C 24 08 57 48 83 EC 30 0F 29 74 24 20 48 8B D9 0F 28 F1 E8 ?? ?? ?? ?? 48 8B C8 48 8B 10 FF 92 ?? ?? ?? ?? "
    "0F B6 BB ?? ?? ?? ?? 84 C0 75";
constexpr const char* kHorsePrCall = "0F 28 CE 48 8B CB E8";  // movaps xmm1,xmm6; mov rcx,rbx; call base PhysicsRotation
// VHorseMovementComponent::AddInputVector (head): ...; mov rbx,rcx; movzx r14d,r8b; mov rcx,[rcx+CharacterOwner];
// mov rdi,rdx; mov rax,[rcx]; call [rax+..]; test al,al; jne; movups xmm0,[rdi]
constexpr const char* kHorseAiv =
    "48 89 5C 24 18 55 57 41 56 48 8D 6C 24 ?? 48 81 EC ?? ?? ?? ?? 48 8B D9 45 0F B6 F0 48 8B 89 ?? ?? ?? ?? 48 8B FA 48 8B 01 "
    "FF 90 ?? ?? ?? ?? 84 C0 75 ?? 0F 10 07";
constexpr size_t kAivOwner = 0x1F;
// ... where it keeps the raw input vector: movups [rbx+raw],xmm0; movsd [rbx+raw+10h],xmm1; test rsi,rsi
constexpr const char* kHorseAivStore = "0F 11 83 ?? ?? ?? ?? F2 0F 11 8B ?? ?? ?? ?? 48 85 F6";
constexpr size_t kAivStoreXY = 3, kAivStoreZ = 0xB;
constexpr char kPlayerControllerClass[] = "PlayerController";
constexpr char kInputSubsystemClass[] = "CommonInputSubsystem";
constexpr char kInputTypeName[] = "CurrentInputType";  // UCommonInputSubsystem's ECommonInputType (1 = Gamepad)
// GUObjectArray: chunks +0x10, NumElements +0x24, FUObjectItem 24 bytes {Object, Flags, ...}; UObjectBase flags +0x8
// (as guards/stuck_effect_look.cpp)
constexpr size_t kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kObjFlags = 8;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);
constexpr uint32_t kClassDefaultObject = 0x10;
constexpr double kRawTolerance = 0.05;     // degrees: the raw input's direction agrees with the game's target (float maths there)
constexpr double kTrustSeconds = 0.15;     // the raw input counts for this long after it last agreed (or fitted)
constexpr double kTrustMaxSeconds = 1.0;   // fitting frames renew that for this long after the last exact agreement

struct Rot {
    double pitch, yaw, roll;  // FRotator (UE 5.3, doubles)
};
using CoFn = Rot* (*)(void* self, Rot* ret, const Rot* cur, float dt, Rot* deltaRot);
using GdrFn = Rot* (*)(const void* ctl, Rot* ret);

struct State {
    HorseTurnInfo d{};
    CoFn orig = nullptr;
    bool installed = false;
    std::atomic<int> bandDeg{0};
    std::atomic<const uint8_t*> pool{nullptr};
    int poolTries = 0;
    // the gamepad gate: the CommonInputSubsystem object (the monitor thread finds and re-checks it)
    uint8_t* objArray = nullptr;
    std::atomic<const uint8_t*> input{nullptr};
    int32_t inputIndex = -1;
    int inputScans = 0;
    std::atomic<uint64_t> notPad{0};
    // controller class verdicts: (class | verdict) packed in one word, verdict 1 PlayerController, 2 other; a reader sees a
    // class and its own verdict together or nothing (the hook runs on the game thread, but this holds on any thread)
    std::atomic<uintptr_t> verdicts[8] = {};
    std::atomic<int> vnext{0};
    std::atomic<int> lastBadIni{0};  // the last out-of-range HorseTurnDeadBand value logged
    // the player's horse (game thread)
    HorseTurnTrack track{};
    const void* trackCmc = nullptr;
    int64_t freq = 1;
    // counts
    std::atomic<uint64_t> calls{0}, held{0}, partial{0}, unknown{0};
    uint64_t loggedCalls = 0, loggedHeld = 0;
} s;


bool Fail(const char* why)
{
    Log("[horseturn] %s: HorseTurnDeadBand not installed", why);
    return false;
}

int64_t Now()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

// (-180, 180]; exact (no rounding) when x is already in range. Bounded for any input: std::remainder is exact, and for
// |x| <= 720 (Sterbenz) it gives the same bits as subtracting 360 in a loop did (the self-test compares the two).
double Wrap180(double x)
{
    if (!std::isfinite(x)) return 0.0;
    if (x > -180.0 && x <= 180.0) return x;
    double r = std::remainder(x, 360.0);  // [-180, 180]
    if (r <= -180.0) r += 360.0;
    if (r == 0.0) return 0.0;  // the loop's x - 360 * k is +0 there (remainder keeps x's sign: -0 for -360)
    return r;
}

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

// 1 = the controller's class is (a subclass of) PlayerController, 2 = not, 0 = not known yet (no name pool)
int ControllerVerdict(const void* ctl)
{
    const uint8_t* const pool = s.pool.load(std::memory_order_acquire);
    if (!pool) return 0;
    const void* const cls = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(ctl) + 0x10);
    const uintptr_t key = reinterpret_cast<uintptr_t>(cls);
    const bool cacheable = key != 0 && (key & 3) == 0;  // a UClass is 8-byte aligned: the low two bits carry the verdict
    if (cacheable)
        for (int i = 0; i < 8; ++i) {
            const uintptr_t e = s.verdicts[i].load(std::memory_order_acquire);
            if ((e & ~uintptr_t{3}) == key) return static_cast<int>(e & 3);
        }
    int v = 2;
    const void* c = cls;
    for (int depth = 0; c && depth < 24; ++depth) {
        if (ObjectNameIs(pool, c, kPlayerControllerClass)) {
            v = 1;
            break;
        }
        c = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(c) + 0x40);  // UStruct::SuperStruct
    }
    if (cacheable) {
        const int slot = s.vnext.fetch_add(1, std::memory_order_relaxed) & 7;
        s.verdicts[slot].store(key | static_cast<uintptr_t>(v), std::memory_order_release);
    }
    return v;
}

// The player's horse: its character's controller is a PlayerController; then whether it is pushed and the yaw of the raw
// input vector the horse class keeps (NaN when there is none); lab builds also the control yaw (the probe's; the public
// build does not call the controller). False otherwise.
bool PlayerHorse(const uint8_t* cmc, double* ctlYaw, bool* accel, double* rawYaw)
{
    __try {
        const uint8_t* const owner = *reinterpret_cast<uint8_t* const*>(cmc + s.d.ownerOff);
        if (!owner) return false;
        const uint8_t* const ctl = *reinterpret_cast<uint8_t* const*>(owner + s.d.controllerOff);
        if (!ctl || ControllerVerdict(ctl) != 1) return false;
        *ctlYaw = 0.0;
        double a[3];
        memcpy(a, cmc + s.d.accelOff, sizeof a);
        *accel = a[0] * a[0] + a[1] * a[1] + a[2] * a[2] >= 1e-4;  // UE_KINDA_SMALL_NUMBER, as the game's function
        double in[2];
        memcpy(in, cmc + s.d.rawInputOff, sizeof in);
        *rawYaw = std::isfinite(in[0]) && std::isfinite(in[1]) && in[0] * in[0] + in[1] * in[1] > 1e-8
                      ? std::atan2(in[1], in[0]) * (180.0 / 3.14159265358979323846)
                      : std::nan("");
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The game's input mode is Gamepad (CommonInputSubsystem.CurrentInputType == 1); false while not known.
bool GamepadMode()
{
    const uint8_t* const in = s.input.load(std::memory_order_acquire);
    if (!in) return false;
    __try {
        return in[s.d.inputTypeOff] == 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ClassChainHas(const uint8_t* pool, const void* obj, const char* name)
{
    const void* c = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + 0x10);
    for (int depth = 0; c && depth < 24; ++depth) {
        if (ObjectNameIs(pool, c, name)) return true;
        c = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(c) + 0x40);
    }
    return false;
}

// The FUObjectItem's object and flags at an index (false = none / unreadable)
bool ItemAt(int32_t index, uint8_t** obj, int32_t* flags)
{
    __try {
        const int32_t num = *reinterpret_cast<const int32_t*>(s.objArray + kArrayNum);
        uint8_t* const* const chunks = *reinterpret_cast<uint8_t* const* const*>(s.objArray + kArrayChunks);
        if (index < 0 || index >= num || !chunks) return false;
        const uint8_t* const chunk = chunks[index >> 16];
        if (!chunk) return false;
        const uint8_t* const item = chunk + kItemSize * (index & 0xFFFF);
        *obj = *reinterpret_cast<uint8_t* const*>(item);
        *flags = *reinterpret_cast<const int32_t*>(item + kItemFlags);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsLiveInputSubsystem(const uint8_t* pool, const uint8_t* o)
{
    __try {
        return (*reinterpret_cast<const uint32_t*>(o + kObjFlags) & kClassDefaultObject) == 0 &&
               ClassChainHas(pool, o, kInputSubsystemClass);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Monitor thread: the live (non-default) CommonInputSubsystem in GUObjectArray, or nullptr; one pass over the array.
const uint8_t* FindInputSubsystem(const uint8_t* pool, int32_t* indexOut)
{
    int32_t num = 0;
    __try {
        num = *reinterpret_cast<const int32_t*>(s.objArray + kArrayNum);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    for (int32_t i = 0; i < num; ++i) {
        uint8_t* o = nullptr;
        int32_t fl = 0;
        if (!ItemAt(i, &o, &fl) || !o || (fl & kItemDead)) continue;
        if (IsLiveInputSubsystem(pool, o)) {
            *indexOut = i;
            return o;
        }
    }
    return nullptr;
}

Rot* Hook(void* self, Rot* ret, const Rot* cur, float dt, Rot* deltaRot)
{
    Rot* const out = s.orig(self, ret, cur, dt, deltaRot);
    const int band = s.bandDeg.load(std::memory_order_relaxed);
    constexpr void* obs = nullptr;
    if ((band <= 0 && !obs) || !self || !out || !cur || !deltaRot) return out;
    double ctlYaw = 0, rawYaw = 0;
    bool accel = false;
    if (!PlayerHorse(static_cast<const uint8_t*>(self), &ctlYaw, &accel, &rawYaw)) return out;
    const bool pad = GamepadMode();
    s.calls.fetch_add(1, std::memory_order_relaxed);
    const double stock = out->yaw;
    const double curYaw = cur->yaw;
    HorseTurnStep st{};
    int state = -1;  // the probe's: -1 off, 0 the game's turn, 1 held, 2 stops the band short, 3 not known (the game's), 4 not gamepad
    if (band > 0 && !pad) {
        s.trackCmc = nullptr;  // keyboard and mouse: the game's value; a later pad ride starts afresh
        s.notPad.fetch_add(1, std::memory_order_relaxed);
        state = 4;
    } else if (band > 0) {
        if (s.trackCmc != self || !accel) {
            s.track = {};  // another horse, or the stick released: nothing carried over
            s.trackCmc = self;
        }
        state = 0;
        if (accel && std::isfinite(stock) && std::isfinite(curYaw)) {
            const bool rawValid = std::isfinite(rawYaw);
            st = HorseTurnDecide(&s.track, Wrap180(stock - curYaw), rawValid ? Wrap180(rawYaw - curYaw) : 0.0, rawValid,
                                 static_cast<double>(Now()) / static_cast<double>(s.freq), band);
            state = st.state;
            if (st.changed) {
                out->yaw = st.turn == 0.0 ? curYaw : Wrap180(curYaw + st.turn);  // held: the horse's own yaw, bit for bit
                (st.turn == 0.0 ? s.held : s.partial).fetch_add(1, std::memory_order_relaxed);
            }
            if (st.state == 3) s.unknown.fetch_add(1, std::memory_order_relaxed);
        }
    } else {
        s.trackCmc = nullptr;
    }
    return out;
}

void ReadU32(const uint8_t* p, uint32_t* v) { memcpy(v, p, 4); }

// Counts the code references `lea r64,[rip+disp32]` (REX.W 48 / 4C, 8D, ModRM mod 00 r/m 101) to each target; one pass.
void CountLeaRefs(const Section& text, const uintptr_t* targets, size_t n, int* counts)
{
    if (text.end - text.begin < 8) return;
    const uint8_t* p = text.begin + 1;
    const uint8_t* const end = text.end - 6;  // p = the 8D byte; the instruction ends at p + 6
    while (p < end) {
        p = static_cast<const uint8_t*>(memchr(p, 0x8D, static_cast<size_t>(end - p)));
        if (!p) break;
        if ((p[-1] == 0x48 || p[-1] == 0x4C) && (p[1] & 0xC7) == 0x05) {
            int32_t disp;
            memcpy(&disp, p + 2, 4);
            const uintptr_t target = reinterpret_cast<uintptr_t>(p + 6) + static_cast<uintptr_t>(static_cast<intptr_t>(disp));
            for (size_t i = 0; i < n; ++i)
                if (target == targets[i]) ++counts[i];
        }
        ++p;
    }
}

}  // namespace

// ---- the decision (also the self-test's) ----
// e: the game's asked turn (its target minus the horse's yaw, degrees); rawErr: the raw input direction minus the horse's
// yaw (when rawValid). Play of the band's width around the horse; see the top of the file.
HorseTurnStep HorseTurnDecide(HorseTurnTrack* t, double e, double rawErr, bool rawValid, double nowSec, int bandDeg)
{
    HorseTurnStep r{};
    const double band = static_cast<double>(bandDeg);
    if (!(band > 0.0) || !std::isfinite(e)) return r;  // the game's value
    if (!rawValid || !std::isfinite(rawErr)) {
        *t = {};
        r.state = 3;  // no raw input: the game's value
        return r;
    }
    const double ae = std::fabs(e);
    double d = e;  // the stick's direction, as an angle from the horse's nose
    if (std::fabs(Wrap180(rawErr - e)) <= kRawTolerance) {
        // the game's own target points at the raw input's direction: it is the stick's direction, exactly
        t->trustUntil = nowSec + kTrustSeconds;
        t->agreedAt = nowSec;
    } else if (e != 0.0 && t->trustUntil > 0.0 && nowSec <= t->trustUntil && nowSec > t->trustUntil - 2.0 * kTrustSeconds &&
               ((rawErr > 0.0) == (e > 0.0)) && std::fabs(rawErr) > ae) {
        // the game's target is the nose turned by the frame's limit toward a direction further away: how far, from the raw
        // input. It goes on counting while it fits like this (the band can be more than one frame's limit, and the horse
        // then rests or follows further away than the game's target ever agrees), for a bounded time
        d = rawErr;
        if (nowSec >= t->agreedAt && nowSec - t->agreedAt <= kTrustMaxSeconds) t->trustUntil = nowSec + kTrustSeconds;
    } else {
        r.state = 3;  // the two do not fit together: the game's value
        return r;
    }
    if (std::fabs(d) <= band) {
        r.state = 1;  // within the play: no turn
        r.changed = e != 0.0;
        return r;
    }
    const double turn = d - (d > 0.0 ? band : -band);  // stops the band short of the stick's direction
    if (std::fabs(turn) >= ae) return r;  // the game's own step or more: the game's value
    r.state = 2;
    r.changed = true;
    r.turn = turn;
    return r;
}

bool HorseTurnDiscover(const GameModule& game, HorseTurnInfo* out)
{
    *out = {};
    const auto prs = FindAll(game.text, ParsePattern(kPhysRot));
    out->physRotMatches = prs.size();
    if (prs.size() != 1) return false;
    uint8_t* const pr = prs[0];
    out->physRot = pr;
    ReadU32(pr + kPrOwner, &out->ownerOff);
    ReadU32(pr + kPrController, &out->controllerOff);
    const Section win{pr, pr + 0x300};
    const auto cos = FindAll(win, ParsePattern(kCoCall));
    const auto gdrs = FindAll(win, ParsePattern(kGdrCall));
    if (cos.size() != 1 || gdrs.size() != 1) return false;
    ReadU32(cos[0] + kCoCallDisp, &out->coDisp);
    ReadU32(gdrs[0] + kGdrCallDisp, &out->gdrDisp);
    if (out->ownerOff > 0x1000 || out->controllerOff > 0x1000 || (out->coDisp & 7) || out->coDisp > 0x2000 || (out->gdrDisp & 7) ||
        out->gdrDisp > 0x2000)
        return false;
    // the horse's ComputeOrientToMovementRotation (with its reverse flag) and its PhysicsRotation (calls the base above)
    for (uint8_t* c : FindAll(game.text, ParsePattern(kHorseCo))) {
        if (FindAll(Section{c, c + 0x200}, ParsePattern(kHorseCoFlag)).size() != 1) continue;
        ++out->horseCoMatches;
        out->horseCo = c;
    }
    if (out->horseCoMatches != 1) return false;
    ReadU32(out->horseCo + kCoAccX, &out->accelOff);
    uint32_t z = 0, y = 0;
    ReadU32(out->horseCo + kCoAccZ, &z);
    ReadU32(out->horseCo + kCoAccY, &y);
    if (y != out->accelOff + 8 || z != out->accelOff + 0x10 || out->accelOff > 0x1000) return false;
    for (uint8_t* p : FindAll(game.text, ParsePattern(kHorsePr))) {
        for (uint8_t* c : FindAll(Section{p, p + 0xA0}, ParsePattern(kHorsePrCall)))
            if (RipTarget(c + 6, 1, 5) == pr) {
                ++out->horsePrMatches;
                out->horsePr = p;
            }
    }
    if (out->horsePrMatches != 1) return false;
    // the vtable slots that hold them (.rdata): exactly one each, in one table, the PhysicsRotation slot after the other
    // with only code pointers between (one class's table)
    void** co = nullptr;
    void** prSlot = nullptr;
    int coHits = 0, prHits = 0;
    std::vector<uint8_t*> baseRefs;  // .rdata references to the base PhysicsRotation (other classes' tables)
    const uintptr_t wantCo = reinterpret_cast<uintptr_t>(out->horseCo), wantPr = reinterpret_cast<uintptr_t>(out->horsePr),
                    wantBase = reinterpret_cast<uintptr_t>(pr);
    for (uint8_t* q = game.rdata.begin; q + 8 <= game.rdata.end; q += 8) {
        const uintptr_t x = *reinterpret_cast<const uintptr_t*>(q);
        if (x == wantCo) {
            co = reinterpret_cast<void**>(q);
            ++coHits;
        } else if (x == wantPr) {
            prSlot = reinterpret_cast<void**>(q);
            ++prHits;
        } else if (x == wantBase && baseRefs.size() < 16) {
            baseRefs.push_back(q);
        }
    }
    out->slotHits = coHits;
    if (coHits != 1 || prHits != 1 || prSlot <= co || prSlot - co > 0x80) return false;
    for (void** q = co; q <= prSlot; ++q)
        if (!game.text.Contains(static_cast<const uint8_t*>(*q))) return false;
    out->slot = co;
    out->vtable = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(co) - out->coDisp);
    // An independent check of the table's start (above it is the slot minus the displacement of the one call site, so it
    // cannot disagree with itself): code stores a table's start in the object (a constructor or destructor:
    // lea r64,[rip+table]), and the horse's PhysicsRotation must sit at the same displacement as the base PhysicsRotation
    // in another class's table, whose start code stores too. Build 19115871: the horse's table 2 references, the base
    // function in 3 tables at +0x8B8, each start referenced 2-3 times; one slot off: none.
    out->prDisp = static_cast<uint32_t>(reinterpret_cast<uint8_t*>(prSlot) - reinterpret_cast<uint8_t*>(out->vtable));
    std::vector<uintptr_t> starts{reinterpret_cast<uintptr_t>(out->vtable)};
    for (uint8_t* q : baseRefs)
        if (q - game.rdata.begin >= static_cast<ptrdiff_t>(out->prDisp)) starts.push_back(reinterpret_cast<uintptr_t>(q - out->prDisp));
    std::vector<int> refs(starts.size(), 0);
    LARGE_INTEGER l0, l1, lf;
    QueryPerformanceCounter(&l0);
    CountLeaRefs(game.text, starts.data(), starts.size(), refs.data());
    QueryPerformanceCounter(&l1);
    QueryPerformanceFrequency(&lf);
    out->leaScanMs = 1000.0 * static_cast<double>(l1.QuadPart - l0.QuadPart) / static_cast<double>(lf.QuadPart);
    out->vtableRefs = refs[0];
    for (size_t i = 1; i < refs.size(); ++i)
        if (refs[i] > 0) ++out->baseTables;
    if (out->vtableRefs < 1 || out->baseTables < 1 || out->prDisp > 0x2000) return false;
    // the horse's AddInputVector (keeps the raw input vector, limits its angle from the nose to one frame's turn): in the same
    // table, before the slot above; the vector's offset from its two stores
    for (uint8_t* f : FindAll(game.text, ParsePattern(kHorseAiv))) {
        uint32_t owner = 0;
        ReadU32(f + kAivOwner, &owner);
        const auto stores = FindAll(Section{f, f + 0x200}, ParsePattern(kHorseAivStore));
        if (owner != out->ownerOff || stores.size() != 1) continue;
        uint32_t xy = 0, zOff = 0;
        ReadU32(stores[0] + kAivStoreXY, &xy);
        ReadU32(stores[0] + kAivStoreZ, &zOff);
        if (zOff != xy + 0x10 || xy < 0x400 || xy > 0x4000) continue;
        int hits = 0;
        for (void** q = out->vtable; q < co; ++q)
            if (*q == f) ++hits;
        if (hits != 1) continue;
        ++out->horseAivMatches;
        out->horseAiv = f;
        out->rawInputOff = xy;
    }
    if (out->horseAivMatches != 1) return false;
    // CommonInputSubsystem.CurrentInputType's offset: the generated property tables (FGenericPropertyParams: the name
    // pointer first, ArrayDim and Offset as uint16 at +0x30 / +0x32); the class member is the one non-zero offset (the
    // others are function parameters at 0)
    const size_t n = sizeof kInputTypeName;
    std::vector<const uint8_t*> strs;
    for (const uint8_t* p = game.rdata.begin + 1; p + n <= game.rdata.end; ++p) {
        p = static_cast<const uint8_t*>(memchr(p, kInputTypeName[0], game.rdata.end - p));
        if (!p || p + n > game.rdata.end) break;
        if (p[-1] == 0 && memcmp(p, kInputTypeName, n) == 0) strs.push_back(p);
    }
    for (auto* const* q = reinterpret_cast<void* const*>(game.rdata.begin); q + 7 <= reinterpret_cast<void* const*>(game.rdata.end); ++q)
        for (const uint8_t* str : strs)
            if (*q == str) {
                uint16_t dim, off;
                memcpy(&dim, reinterpret_cast<const uint8_t*>(q) + 0x30, 2);
                memcpy(&off, reinterpret_cast<const uint8_t*>(q) + 0x32, 2);
                if (dim == 1 && off != 0) {
                    ++out->inputTypeMatches;
                    out->inputTypeOff = off;
                }
            }
    return out->inputTypeMatches == 1 && out->inputTypeOff <= 0x400;
}

bool InstallHorseTurnDeadBand()
{
    if (s.installed) return true;
    const GameModule& game = Game();
    HorseTurnInfo d{};
    if (!HorseTurnDiscover(game, &d)) {
        Log("[horseturn] the movement component's PhysicsRotation, the horse's ComputeOrientToMovementRotation or its vtable "
            "slot or the input mode's offset not found as expected (PhysicsRotation %zu, horse function %d, horse PhysicsRotation "
            "%d, slots %d, table start code references %d, other tables with PhysicsRotation at +0x%X %d, horse AddInputVector "
            "%d, input mode %d): HorseTurnDeadBand not installed",
            d.physRotMatches, d.horseCoMatches, d.horsePrMatches, d.slotHits, d.vtableRefs, d.prDisp, d.baseTables,
            d.horseAivMatches, d.inputTypeMatches);
        return false;
    }
    char why[160];
    if (ForeignPointerSlot(d.slot, why, sizeof why)) {
        Log("[horseturn] the horse's vtable slot already holds another mod's code (%s): HorseTurnDeadBand not installed", why);
        return false;
    }
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    s.freq = f.QuadPart;
    s.d = d;
    s.orig = reinterpret_cast<CoFn>(d.horseCo);
    if (!WritePointer(d.slot, reinterpret_cast<void*>(&Hook))) return Fail("could not write the vtable slot");
    s.installed = true;
    Log("[horseturn] installed: VHorseMovementComponent::ComputeOrientToMovementRotation exe+0x%llX (vtable slot +0x%X at exe+0x%llX), "
        "PhysicsRotation exe+0x%llX (owner +0x%X, controller +0x%X, desired-rotation slot +0x%X), acceleration +0x%X, raw input +0x%X "
        "(AddInputVector exe+0x%llX), input mode +0x%X; table start checked (%d code references, PhysicsRotation +0x%X as in %d other tables)",
        static_cast<unsigned long long>(d.horseCo - game.base), d.coDisp,
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(d.slot) - game.base),
        static_cast<unsigned long long>(d.physRot - game.base), d.ownerOff, d.controllerOff, d.gdrDisp, d.accelOff, d.rawInputOff,
        static_cast<unsigned long long>(d.horseAiv - game.base), d.inputTypeOff, d.vtableRefs, d.prDisp, d.baseTables);
    return true;
}

void SetHorseTurnDeadBand(int degrees)
{
    if (!s.installed) return;
    if (degrees < 0) degrees = 0;
    if (degrees > 10) degrees = 10;
    if (s.bandDeg.exchange(degrees) != degrees) {
        if (degrees > 0)
            Log("[horseturn] the ridden horse's turning has %d degrees of play around the stick's direction (gamepad mode)", degrees);
        else
            Log("[horseturn] the game's horse turning");
    }
}

// Monitor thread, every second: the name pool (until found), as CompassMountedHeadingTick.
void HorseTurnDeadBandTick()
{
    if (!s.installed) return;
    const bool want = s.bandDeg.load() > 0;
    if (want && !s.pool.load() && s.poolTries < 120) {
        ++s.poolTries;
        if (const uint8_t* p = FindFNamePool(Game())) {
            s.pool.store(p, std::memory_order_release);
            Log("[horseturn] the name pool found: the player's horse is told from its controller's class");
        } else if (s.poolTries == 120) {
            Log("[horseturn] the name pool not found: the horse keeps the game's turning");
        }
    }
    const uint8_t* const pool = s.pool.load();
    if (!want || !pool) return;
    if (!s.objArray) {
        s.objArray = FindObjectArrayFromDtor();
        if (!s.objArray) {
            if (s.inputScans++ == 0) Log("[horseturn] GUObjectArray not found: the horse keeps the game's turning");
            return;
        }
    }
    // the cached subsystem still at its index and alive? else look again (at most once a second, 600 times)
    if (const uint8_t* in = s.input.load()) {
        uint8_t* o = nullptr;
        int32_t fl = 0;
        if (ItemAt(s.inputIndex, &o, &fl) && o == in && !(fl & kItemDead)) return;
        s.input.store(nullptr, std::memory_order_release);
        Log("[horseturn] the input subsystem went away: looking again");
    }
    if (s.inputScans >= 600) return;
    ++s.inputScans;
    int32_t idx = -1;
    if (const uint8_t* in = FindInputSubsystem(pool, &idx)) {
        s.inputIndex = idx;
        s.input.store(in, std::memory_order_release);
        Log("[horseturn] the input subsystem found (CurrentInputType +0x%X): the band applies in gamepad mode", s.d.inputTypeOff);
    } else if (s.inputScans == 600) {
        Log("[horseturn] the input subsystem not found in 600 tries: the horse keeps the game's turning");
    }
}

void LogHorseTurnDeadBandStats()
{
    if (!s.installed) return;
    const uint64_t c = s.calls.load(), h = s.held.load();
    if (c == s.loggedCalls && h == s.loggedHeld) return;
    s.loggedCalls = c;
    s.loggedHeld = h;
    Log("[horseturn] the player's horse: %llu turn targets (%llu not in gamepad mode), %llu held within the play, %llu stopped the "
        "band short, %llu full steps with the stick's direction not known (the game's value)",
        static_cast<unsigned long long>(c), static_cast<unsigned long long>(s.notPad.load()), static_cast<unsigned long long>(h),
        static_cast<unsigned long long>(s.partial.load()), static_cast<unsigned long long>(s.unknown.load()));
}

bool HorseTurnInstalledInfo(void*** slot, void** hook)
{
    if (!s.installed) return false;
    *slot = s.d.slot;
    *hook = reinterpret_cast<void*>(&Hook);
    return true;
}

// The ini's value as read; config.cpp turns a value outside 0-10 into 0 (off). One line per new such value.
void NoteHorseTurnDeadBandIni(int read)
{
    if (read >= 0 && read <= 10) {
        s.lastBadIni.store(0);
        return;
    }
    if (s.lastBadIni.exchange(read) == read) return;
    Log("[horseturn] HorseTurnDeadBand=%d is outside 0-10 (degrees): taken as 0, the game's turning", read);
}

// ---- self-test only: the real hook on fake objects ----
namespace {
struct TestSaved {
    HorseTurnInfo d;
    CoFn orig;
    int band;
    const uint8_t* pool;
    const uint8_t* input;
    uintptr_t verdicts[8];
    int vnext;
    HorseTurnTrack track;
    const void* trackCmc;
    int64_t freq;
    uint64_t calls, held, partial, unknown, notPad;
} g_testSaved;
bool g_testActive = false;
}  // namespace

void* HorseTurnTestBegin(const HorseTurnTestRig& rig)
{
    if (g_testActive) return nullptr;
    g_testActive = true;
    TestSaved& v = g_testSaved;
    v.d = s.d;
    v.orig = s.orig;
    v.band = s.bandDeg.load();
    v.pool = s.pool.load();
    v.input = s.input.load();
    for (int i = 0; i < 8; ++i) v.verdicts[i] = s.verdicts[i].load();
    v.vnext = s.vnext.load();
    v.track = s.track;
    v.trackCmc = s.trackCmc;
    v.freq = s.freq;
    v.calls = s.calls.load();
    v.held = s.held.load();
    v.partial = s.partial.load();
    v.unknown = s.unknown.load();
    v.notPad = s.notPad.load();
    s.d = rig.d;
    s.orig = reinterpret_cast<CoFn>(rig.orig);
    s.pool.store(rig.pool);
    s.input.store(rig.input);
    s.bandDeg.store(rig.band);
    for (auto& e : s.verdicts) e.store(0);
    s.track = {};
    s.trackCmc = nullptr;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    s.freq = f.QuadPart;
    return reinterpret_cast<void*>(&Hook);
}

void HorseTurnTestSet(const uint8_t* input, int band)
{
    if (!g_testActive) return;
    s.input.store(input);
    s.bandDeg.store(band);
}

double HorseTurnTestWrap(double x) { return Wrap180(x); }

void HorseTurnTestEnd()
{
    if (!g_testActive) return;
    const TestSaved& v = g_testSaved;
    s.d = v.d;
    s.orig = v.orig;
    s.bandDeg.store(v.band);
    s.pool.store(v.pool);
    s.input.store(v.input);
    for (int i = 0; i < 8; ++i) s.verdicts[i].store(v.verdicts[i]);
    s.vnext.store(v.vnext);
    s.track = v.track;
    s.trackCmc = v.trackCmc;
    s.freq = v.freq;
    s.calls.store(v.calls);
    s.held.store(v.held);
    s.partial.store(v.partial);
    s.unknown.store(v.unknown);
    s.notPad.store(v.notPad);
    g_testActive = false;
}


}  // namespace opf
