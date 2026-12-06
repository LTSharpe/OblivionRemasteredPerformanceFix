// ArmsAfterSwimFix: after swimming, the first-person arms lag behind every upward look and snap back to place (game bug,
// GitHub issue #37; S-100).
//
// The player controller's first-person arm pitch (build 19115871: the controller's rotation update exe+0x488EDD0, the block
// at exe+0x488F3FD) sets the pitch of the first-person mesh root (the arms, the weapon in hand) from the view pitch P each
// frame, with VOblivionInitialSettings' values (the settings object in r14):
//  - P <= 0: the arms follow at once, ArmsVisibilityDownward / 90 * P (+0x28C; 79/90);
//  - P > 0 while swimming deep enough (immersion <= ImmersionDepthToLockArmsRotation, +0x284): the arms are locked (they
//    sink back from where they were), and a flag in the controller (+0x9F4) is set: "return the arms after looking up in
//    the water";
//  - P > 0 with that flag set: the arms blend back, root += (P - root) * ArmsSpeedAfterLookUpInSwim (+0x294, 0.11 a frame),
//    and the flag stays set while |P - root| > 1e-8;
//  - P > 0 otherwise (the normal pose): ArmsVisibilityUpward / 90 * P (+0x288; 75/90 = 0.83 in game), the flag cleared.
// The blend aims at P itself, not at the normal pose (0.83 P), and ends only when the arms are within 1e-8 degrees of P:
// with the view moving that never happens, and looking down (the first case) does not clear the flag either. So once you
// have looked up while swimming, every later upward look makes the arms trail behind the view (up to 20 degrees in a fast
// look, against under 1.4 without a swim), and when the view comes back below level the
// arms jump to place in one frame: the "inertia broken, arms teleport" of issue #37. Measured in three fresh stock games;
// clearing the flag by hand ended it at once.
//
// The fix (two small patches, review 2026-12-02 applied):
//  - the blend aims at the normal pose instead of P, from below or above, with the game's own speed (root += (T - root) *
//    ArmsSpeedAfterLookUpInSwim, T = ArmsVisibilityUpward * (P * 1/90): the game's constant and order), and ends once the
//    arms are within 0.25 degrees of it (or, as in the game, within 1e-8 of P): the game's normal-pose code then runs that
//    frame (the flag cleared, the arms at the normal pose), so the arms never jump more than 0.25 degrees;
//  - looking down (P <= 0) also clears the flag: there the game puts the arms in its down pose at once, so nothing is left
//    to return (the swim lock sets the flag again at the next look up in deep water). A jump to a 38-byte stub in front of
//    the down-pose code (the jbe's rel32 re-pointed).
// The swim lock and every frame of a game without a swim are not touched. Off (live): the game's own test and the
// game's down path again, bit for bit.
#include "common.h"

#include <atomic>
#include <cstring>
#include <windows.h>

namespace opf {
namespace {

// build 19115871 exe+0x488F3FD (in the controller's rotation update exe+0x488EDD0): rdi = the controller, rbx = the player
// character, r14 = VOblivionInitialSettings' default object, [rsp+30h] = P (the view pitch, -180..180, > 0 here).
//   80 BF [flag] 00          cmp byte [rdi+9F4h],0
//   74 [normal]              je  the normal pose (+0x85)
//   48 8B CB E8 [getRoot]    mov rcx,rbx; call (the first-person mesh root)
//   F2 0F 10 4C 24 30        movsd xmm1,[rsp+30h]          P
//   48 8B CB
//   0F 10 90 [rot]           movups xmm2,[rax+158h]        root RelativeRotation (pitch, yaw)
//   F2 0F 10 80 [rot+10h]
//   F2 0F 5C CA              subsd xmm1,xmm2               <- site (+0x29, 26 bytes): movsd copy; jmp stub; nops
//   F2 0F 11 45 [d8]         movsd [rbp-38h],xmm0
//   41 0F 54 CC              andps xmm1,xmm12              |P - root|
//   66 0F 2F CE              comisd xmm1,xmm6              1e-8
//   0F 97 C0 88 87 [flag]    seta al; mov [rdi+9F4h],al
//   E8 [getRoot] ...         <- back (+0x43): the blend step root + (P - root) * [r14+294h] -> [rsp+30h]; jmp the setter
//   (+0x85) F3 0F 10 87 [9ECh] 0F 5A C0 F2 0F 5D C2 F2 0F 59 15 [1/90] ... F3 41 0F 10 9E [288h] ...   the normal pose
constexpr const char* kBlock =
    "80 BF ?? ?? ?? ?? 00 74 ?? 48 8B CB E8 ?? ?? ?? ?? F2 0F 10 4C 24 30 48 8B CB 0F 10 90 ?? ?? ?? ?? "
    "F2 0F 10 80 ?? ?? ?? ?? F2 0F 5C CA F2 0F 11 45 ?? 41 0F 54 CC 66 0F 2F CE 0F 97 C0 88 87 ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? F2 0F 10 4C 24 30 F2 0F 10 80 ?? ?? ?? ?? 0F 10 90 ?? ?? ?? ?? F2 0F 11 45 ?? "
    "F3 41 0F 10 86 ?? ?? ?? ?? F2 0F 5C CA 0F 5A C0 F2 0F 59 C8 F2 0F 58 CA F2 0F 11 4C 24 30 E9 ?? ?? ?? ?? "
    "F3 0F 10 87 ?? ?? ?? ?? 0F 5A C0 F2 0F 5D C2 F2 0F 59 15 ?? ?? ?? ?? 66 0F 5A C8 F3 0F 11 8F ?? ?? ?? ?? "
    "F3 41 0F 10 9E ?? ?? ?? ?? 0F 5A DB 0F 5A C1 F2 0F 59 DA 66 0F 2F C3 73 ?? F2 0F 11 5C 24 30 "
    "C6 87 ?? ?? ?? ?? 00 E9 ?? ?? ?? ?? F2 0F 11 44 24 30 C6 87 ?? ?? ?? ?? 00";
// The down path's branch, build 19115871 exe+0x488F2ED (just before the block): P <= 0 (or unordered) -> the down pose.
//   F2 0F 10 54 24 30        movsd xmm2,[rsp+30h]          P
//   66 41 0F 2F D2           comisd xmm2,xmm10             0
//   0F 86 [down]             jbe the down pose (block +0xE5)   <- rel32 re-pointed to the down stub
//   45 84 E4 0F 84 [block]   test r12b,r12b; je the block  (r12b = the swim lock)
constexpr const char* kDown = "F2 0F 10 54 24 30 66 41 0F 2F D2 0F 86 ?? ?? ?? ?? 45 84 E4 0F 84 ?? ?? ?? ?? F3 0F 10 87";
constexpr const char* kDownPose = "F3 0F 10 87 ?? ?? ?? ?? 0F 5A C0 F2 0F 5F C2 F2 0F 59 15";
constexpr size_t kDownJbe = 0xB, kDownJe = 0x14, kSetterJmp = 0x80, kDownPoseAt = 0xE5;
constexpr double kTolerance = 0.25;  // degrees: the blend ends (normal pose) within this of the normal pose
constexpr size_t kFlagA = 2, kJe = 7, kGetRoot = 0xC, kRot = 0x1D, kRot2 = 0x25, kSite = 0x29, kSiteLen = 26, kMovsd = 0x2D,
                 kFlagB = 0x3F, kBack = 0x43, kSpeed = 0x67, kNormal = 0x85, kNormal9ec = 0x89, kK = 0x94, kUp = 0xAD, kFlagC = 0xC9,
                 kFlagD = 0xDB;

// Stub data (a read-write page next to the stub's read-execute page): the switch, 1/90 (copied from the game's constant,
// so the normal pose is computed with the same value), the counts.
struct alignas(16) Data {
    uint8_t on;
    uint8_t pad[7];
    double k;
    uint64_t ended;   // blends ended at the normal pose by the fix
    uint64_t frames;  // blend frames (toward the normal pose, the flag kept)
    double tol;       // kTolerance
    uint64_t downs;   // flags cleared on the down path
};

struct State {
    uint8_t* site = nullptr;
    uint8_t* downJbe = nullptr;
    uint8_t* stub = nullptr;
    Data* data = nullptr;
    bool installed = false;
} s;
uint64_t g_loggedSum = 0;

bool Fail(const char* why)
{
    Log("[armswim] %s: ArmsAfterSwimFix not installed", why);
    return false;
}

void Put32(uint8_t* p, int32_t v) { memcpy(p, &v, 4); }
int32_t Rel(const uint8_t* from, const uint8_t* to) { return static_cast<int32_t>(to - from); }

}  // namespace

// The blend stub (186 bytes) at code, its data at data; back = the block's +0x43 (the game's step), normal = +0x85 (the
// normal-pose code), setter = the block's jmp target (the root's setter), or test landing pads.
// Entry (from the block): xmm1 = P, xmm2 = root pitch, r14 = the settings, rdi = the controller, xmm6 = 1e-8, xmm12 = the
// abs mask, [rsp+30h] = the value the setter writes; xmm0-xmm5, rax and the flags are dead (a call follows at back and at the
// setter).
size_t ArmsAfterSwimBuildStub(uint8_t* c, void* dataPtr, const uint8_t* back, const uint8_t* normal, const uint8_t* setter,
                              uint32_t flagOff, uint32_t upOff, uint32_t speedOff)
{
    Data* const data = static_cast<Data*>(dataPtr);
    const uint8_t* const en = &data->on;
    const uint8_t* const k = reinterpret_cast<const uint8_t*>(&data->k);
    const uint8_t* const tol = reinterpret_cast<const uint8_t*>(&data->tol);
    const uint8_t* const ended = reinterpret_cast<const uint8_t*>(&data->ended);
    const uint8_t* const frames = reinterpret_cast<const uint8_t*>(&data->frames);
    size_t n = 0;
    auto b = [&](std::initializer_list<uint8_t> bytes) { for (uint8_t x : bytes) c[n++] = x; };
    auto d32 = [&](int32_t v) { Put32(c + n, v); n += 4; };
    // 0: cmp byte [rip+on],0 (the imm8 follows the disp: rip = +7); 7: je off (+160)
    b({0x80, 0x3D}); d32(Rel(c + 7, en)); b({0x00});
    b({0x0F, 0x84}); d32(160 - 13);
    // 13: T = [r14+up] * (P * k), the game's normal pose in its order: movapd xmm0,xmm1; mulsd xmm0,[rip+k]
    b({0x66, 0x0F, 0x28, 0xC1});
    b({0xF2, 0x0F, 0x59, 0x05}); d32(Rel(c + n + 4, k));
    b({0xF3, 0x41, 0x0F, 0x10, 0x9E}); d32(static_cast<int32_t>(upOff));  // movss xmm3,[r14+up]
    b({0x0F, 0x5A, 0xDB});                                                  // cvtps2pd xmm3,xmm3
    b({0xF2, 0x0F, 0x59, 0xD8});                                            // 37: mulsd xmm3,xmm0   T
    // 41: the game's own exit kept: |P - root| <= 1e-8 (or unordered) -> end
    b({0x66, 0x0F, 0x28, 0xE9});                                            // movapd xmm5,xmm1
    b({0xF2, 0x0F, 0x5C, 0xEA});                                            // subsd xmm5,xmm2
    b({0x41, 0x0F, 0x54, 0xEC});                                            // andps xmm5,xmm12
    b({0x66, 0x0F, 0x2F, 0xEE});                                            // comisd xmm5,xmm6
    b({0x0F, 0x86}); d32(143 - 63);                                         // 57: jbe end
    // 63: within the tolerance of the normal pose -> end
    b({0x66, 0x0F, 0x28, 0xEB});                                            // movapd xmm5,xmm3
    b({0xF2, 0x0F, 0x5C, 0xEA});                                            // subsd xmm5,xmm2
    b({0x41, 0x0F, 0x54, 0xEC});                                            // andps xmm5,xmm12
    b({0x66, 0x0F, 0x2F, 0x2D}); d32(Rel(c + n + 4, tol));                  // comisd xmm5,[rip+tol]
    b({0x0F, 0x86}); d32(143 - 89);                                         // 83: jbe end
    // 89: one step toward the normal pose (from below or above) with the game's speed and order: (T - root) * speed + root
    b({0xF3, 0x41, 0x0F, 0x10, 0xA6}); d32(static_cast<int32_t>(speedOff));  // movss xmm4,[r14+speed]
    b({0x0F, 0x5A, 0xE4});                                                     // cvtps2pd xmm4,xmm4
    b({0x66, 0x0F, 0x28, 0xEB});                                               // movapd xmm5,xmm3
    b({0xF2, 0x0F, 0x5C, 0xEA});                                               // subsd xmm5,xmm2
    b({0xF2, 0x0F, 0x59, 0xEC});                                               // mulsd xmm5,xmm4
    b({0xF2, 0x0F, 0x58, 0xEA});                                               // addsd xmm5,xmm2
    b({0xF2, 0x0F, 0x11, 0x6C, 0x24, 0x30});                                   // 117: movsd [rsp+30h],xmm5
    b({0xC6, 0x87}); d32(static_cast<int32_t>(flagOff)); b({0x01});          // 123: mov byte [rdi+flag],1
    b({0xF0, 0x48, 0xFF, 0x05}); d32(Rel(c + n + 4, frames));               // 130: lock inc qword [rip+frames]
    b({0xE9}); d32(Rel(c + n + 4, setter));                                  // 138: jmp the setter (as the game after its step)
    // 143: end: the game's normal-pose code with xmm2 = P (as on its own path; it clears the flag)
    b({0xF0, 0x48, 0xFF, 0x05}); d32(Rel(c + n + 4, ended));  // lock inc qword [rip+ended]
    b({0x66, 0x0F, 0x28, 0xD1});                               // movapd xmm2,xmm1
    b({0xE9}); d32(Rel(c + n + 4, normal));                    // 155: jmp normal
    // 160: off: the game's own test, then the game's step
    b({0xF2, 0x0F, 0x5C, 0xCA});                                    // subsd xmm1,xmm2
    b({0x41, 0x0F, 0x54, 0xCC});                                    // andps xmm1,xmm12
    b({0x66, 0x0F, 0x2F, 0xCE});                                    // comisd xmm1,xmm6
    b({0x0F, 0x97, 0xC0});                                          // seta al
    b({0x88, 0x87}); d32(static_cast<int32_t>(flagOff));            // mov [rdi+flag],al
    b({0xE9}); d32(Rel(c + n + 4, back));                           // 181: jmp back
    return n;  // 186
}

// The down stub (38 bytes): reached by the down branch's jbe (P <= 0); rdi = the controller; the flags are dead (the
// down-pose code sets them before it reads them). On: a set flag is cleared (counted). Then the game's down-pose code.
size_t ArmsAfterSwimBuildDownStub(uint8_t* c, void* dataPtr, const uint8_t* down, uint32_t flagOff)
{
    Data* const data = static_cast<Data*>(dataPtr);
    const uint8_t* const en = &data->on;
    const uint8_t* const downs = reinterpret_cast<const uint8_t*>(&data->downs);
    size_t n = 0;
    auto b = [&](std::initializer_list<uint8_t> bytes) { for (uint8_t x : bytes) c[n++] = x; };
    auto d32 = [&](int32_t v) { Put32(c + n, v); n += 4; };
    b({0x80, 0x3D}); d32(Rel(c + 7, en)); b({0x00});                   // 0: cmp byte [rip+on],0
    b({0x74, 33 - 9});                                                  // 7: je down (+33)
    b({0x80, 0xBF}); d32(static_cast<int32_t>(flagOff)); b({0x00});    // 9: cmp byte [rdi+flag],0
    b({0x74, 33 - 18});                                                 // 16: je down
    b({0xC6, 0x87}); d32(static_cast<int32_t>(flagOff)); b({0x00});    // 18: mov byte [rdi+flag],0
    b({0xF0, 0x48, 0xFF, 0x05}); d32(Rel(c + n + 4, downs));          // 25: lock inc qword [rip+downs]
    b({0xE9}); d32(Rel(c + n + 4, down));                               // 33: jmp the down-pose code
    return n;  // 38
}

bool ArmsAfterSwimDiscover(const GameModule& game, ArmsAfterSwimInfo* out)
{
    *out = {};
    const auto hits = FindAll(game.text, ParsePattern(kBlock));
    out->matches = hits.size();
    if (hits.size() != 1) return false;
    uint8_t* const blk = hits[0];
    static constexpr size_t kAt[6] = {kFlagA, kFlagB, kFlagC, kFlagD, kSpeed, kUp};
    int32_t v[6];
    for (int i = 0; i < 6; ++i) memcpy(&v[i], blk + kAt[i], 4);
    int32_t rot = 0, rot2 = 0, rel = 0;
    memcpy(&rot, blk + kRot, 4);
    memcpy(&rot2, blk + kRot2, 4);
    memcpy(&rel, blk + kK + 4, 4);
    out->block = blk;
    out->site = blk + kSite;
    out->back = blk + kBack;
    out->normal = blk + kNormal;
    out->setter = RipTarget(blk + kSetterJmp, 1, 5);
    out->downPose = blk + kDownPoseAt;
    out->getRoot = RipTarget(blk + kGetRoot, 1, 5);
    out->k = blk + kK + 8 + rel;
    out->flagOff = static_cast<uint32_t>(v[0]);
    out->speedOff = static_cast<uint32_t>(v[4]);
    out->upOff = static_cast<uint32_t>(v[5]);
    out->rotOff = static_cast<uint32_t>(rot);
    // the same flag in all four places, the je landing on the normal-pose code, the rotation's two halves, sane offsets
    if (v[1] != v[0] || v[2] != v[0] || v[3] != v[0] || blk + kJe + 2 + blk[kJe + 1] != out->normal) return false;
    if (rot2 != rot + 0x10 || out->flagOff > 0x4000 || out->speedOff > 0x2000 || out->upOff > 0x2000 || out->rotOff > 0x1000)
        return false;
    // the setter the game jumps to after its step lies shortly before the block (same function); the down pose right after
    if (!game.text.Contains(out->setter) || out->setter >= blk || blk - out->setter > 0x200) return false;
    if (!MatchesAt(out->downPose, ParsePattern(kDownPose))) return false;
    if (!game.rdata.Contains(out->k) && !game.text.Contains(out->k)) return false;
    double k = 0;
    memcpy(&k, out->k, 8);
    out->kValue = k;
    if (!(k > 0.0111 && k < 0.0112)) return false;  // 1/90
    // the down branch: its je leads into this block and its jbe to the down-pose code right after the block
    for (uint8_t* h : FindAll(game.text, ParsePattern(kDown))) {
        ++out->downMatches;
        if (RipTarget(h + kDownJe, 2, 6) == blk && RipTarget(h + kDownJbe, 2, 6) == out->downPose) {
            if (out->downJbe) {
                out->downJbe = nullptr;
                return false;  // twice
            }
            out->downJbe = h + kDownJbe;
        }
    }
    return out->downJbe != nullptr;
}

bool InstallArmsAfterSwimFix(bool beforeGameCode)
{
    if (s.installed) return true;
    if (!beforeGameCode) return Fail("only installed while the game starts");
    const GameModule& game = Game();
    ArmsAfterSwimInfo d{};
    if (!ArmsAfterSwimDiscover(game, &d)) {
        if (d.matches != 1) Log("[armswim] the arm pitch's blend not found (%zu matches): ArmsAfterSwimFix not installed", d.matches);
        else Log("[armswim] the arm pitch's blend or its down branch found but not as expected (%zu down candidates): "
                 "ArmsAfterSwimFix not installed", d.downMatches);
        return false;
    }
    // one 8 KB allocation: the stubs' page (read-execute; the blend stub at +0, the down stub at +0x100) and the data page
    uint8_t* const mem = AllocNearGame(0x2000);
    if (!mem) return Fail("no free memory near the game's code");
    Data* const data = reinterpret_cast<Data*>(mem + 0x1000);
    data->on = 0;
    memcpy(&data->k, d.k, 8);
    data->tol = kTolerance;
    uint8_t* const downStub = mem + 0x100;
    const size_t len = ArmsAfterSwimBuildStub(mem, data, d.back, d.normal, d.setter, d.flagOff, d.upOff, d.speedOff);
    const size_t len2 = ArmsAfterSwimBuildDownStub(downStub, data, d.downPose, d.flagOff);
    DWORD old;
    if (len != 186 || len2 != 38 || !VirtualProtect(mem, 0x1000, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return Fail("stub");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, 0x1000);
    // the blend's test: the block's movsd [rbp+d8],xmm0 first (it is overwritten), then jmp stub, then nops to +0x43
    uint8_t patch[kSiteLen];
    memcpy(patch, d.block + kMovsd, 5);
    patch[5] = 0xE9;
    const int64_t rel = mem - (d.site + 10), relDown = downStub - (d.downJbe + 6);
    if (rel != static_cast<int32_t>(rel) || relDown != static_cast<int32_t>(relDown)) {
        FreeOwnCode(mem);
        return Fail("the stub is out of reach");
    }
    Put32(patch + 6, static_cast<int32_t>(rel));
    static const uint8_t kNops[16] = {0x66, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00};
    memcpy(patch + 10, kNops, 16);
    uint8_t downRel[4], oldDownRel[4];
    Put32(downRel, static_cast<int32_t>(relDown));
    memcpy(oldDownRel, d.downJbe + 2, 4);
    // the down branch first (its stub starts off, and clears only a flag the fixed blend would end anyway), then the test
    if (!WriteCode(d.downJbe + 2, downRel)) {
        FreeOwnCode(mem);
        return Fail("could not write the down branch's jump");
    }
    if (!WriteCode(d.site, patch)) {
        WriteCode(d.downJbe + 2, oldDownRel);
        FreeOwnCode(mem);
        return Fail("could not write the blend's test");
    }
    s.site = d.site;
    s.downJbe = d.downJbe;
    s.stub = mem;
    s.data = data;
    s.installed = true;
    Log("[armswim] installed: the arm pitch's after-swim blend exe+0x%llX (test at exe+0x%llX, normal pose exe+0x%llX, setter "
        "exe+0x%llX), down branch exe+0x%llX -> exe+0x%llX, flag +0x%X, ArmsVisibilityUpward +0x%X, ArmsSpeedAfterLookUpInSwim "
        "+0x%X, 1/90 at exe+0x%llX",
        static_cast<unsigned long long>(d.block - game.base), static_cast<unsigned long long>(d.site - game.base),
        static_cast<unsigned long long>(d.normal - game.base), static_cast<unsigned long long>(d.setter - game.base),
        static_cast<unsigned long long>(d.downJbe - game.base), static_cast<unsigned long long>(d.downPose - game.base), d.flagOff,
        d.upOff, d.speedOff, static_cast<unsigned long long>(d.k - game.base));
    return true;
}

void SetArmsAfterSwimFix(bool on)
{
    if (!s.installed) return;
    const uint8_t v = on ? 1 : 0;
    if (reinterpret_cast<std::atomic<uint8_t>*>(&s.data->on)->exchange(v) != v)
        Log("[armswim] %s", on ? "after a swim the arms return to the normal pose and stop there; looking down ends the return"
                               : "the game's own after-swim return");
}

void LogArmsAfterSwimStats()
{
    if (!s.installed) return;
    const uint64_t e = reinterpret_cast<std::atomic<uint64_t>*>(&s.data->ended)->load();
    const uint64_t f = reinterpret_cast<std::atomic<uint64_t>*>(&s.data->frames)->load();
    const uint64_t dn = reinterpret_cast<std::atomic<uint64_t>*>(&s.data->downs)->load();
    if (e + f + dn == g_loggedSum) return;
    g_loggedSum = e + f + dn;
    Log("[armswim] after-swim arm returns ended at the normal pose %llu, by looking down %llu (return frames %llu)",
        static_cast<unsigned long long>(e), static_cast<unsigned long long>(dn), static_cast<unsigned long long>(f));
}

bool ArmsAfterSwimInstalledInfo(uint8_t** site, uint8_t** stub, uint8_t** downJbe)
{
    if (!s.installed) return false;
    *site = s.site;
    *stub = s.stub;
    *downJbe = s.downJbe;
    return true;
}

}  // namespace opf
