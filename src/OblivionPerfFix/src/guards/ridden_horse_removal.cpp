// RiddenHorseRemovalFix (S-066; worker s066 2026-12-02, review 2026-12-02): when the game removes the horse the player
// still rides on the Unreal side, it no longer destroys the player's own controller with it.
//
// What happens (findings crash1119 / crash066 / fgqueue-2 / s066, build 19115871). While the player rides, the Unreal player
// controller possesses the horse (a VPairedCreature) and the horse's own AI controller possesses the player character. The
// dismount starts on the Unreal side with an undock request on the character's docking component (+0xF48; request
// exe+0x48CAD40); the undock's start (exe+0x4852D70 -> exe+0x4853A30) gives the player controller back to the character
// and the AI controller back to the horse. The old engine's dismount (exe+0x65B1BB0) tells the Unreal side only when both
// the rider and the horse have their 3D: it sends the pairing command "OTA_TriggerDismount_Quick" (Unreal handler
// exe+0x4736C80: request(comp, quick)); with a 3D missing it dismounts on the old side alone and sends nothing. The Unreal
// player controller then still possesses the horse. When the old engine removes that horse (pairing command
// "Destroy_Actor", handler exe+0x47282D0, flag 1 for a horse: its reference deleted or gone to another world), the handler
// hides the horse, turns its collision off, calls AActor::Destroy on the horse's Controller (pawn+0x2D0), which is the
// player controller, and flags the pairing entry for release. The world is left without a player controller and the next
// per-frame user of GetFirstPlayerController() reads through null: the camera-occluder tick exe+0x48AF024 or the
// combat-set handler exe+0x470BEB0 (S-066). Repro: a save made on horseback, then `player.positionworld` into a city
// worldspace (lab runs fq-1201d-7..10: 4 of 4 crashed).
//
// The fix: the handler's call of AActor::Destroy (exe+0x47284F8, `E8 rel32`) goes to a 17-byte stub (`mov r9,rdi` = the
// handler's actor, then a jump to Wrap). Only when the controller about to be destroyed is a player controller (its class
// or a parent named PlayerController) AND the actor is a horse (the class the game's mount and undock code test,
// exe+0x46B3F20) the fix acts; everything else calls AActor::Destroy unchanged:
//   1. When the horse's Rider is docked to this horse (the docking component's weak dock actor is this horse), its dock
//      state is not 0 (the dismount command's handler does nothing at state 0 either) and the rider's controller exists,
//      is alive and is not a player controller (the undock swaps the two controllers): the dismount command's own Unreal
//      step, request(comp, true), exactly the handler's flag-1 branch for the rider. Nothing else is sent: the old engine
//      has dismounted already, and every message to it comes from the game's own undock code that the request starts.
//      Normally the request runs the undock at once (the blueprint's handler starts it: the controllers are swapped
//      before the request returns; re-review 2026-12-02). In one case the game defers it: the character's +0xEB1 = 2,
//      and the blueprint finishes the undock in a later frame; then step 3 applies until it does. The undock places
//      the rider at the horse's dismount spot (exe+0x48622D0); the log line gives the rider's position before and
//      after the request and a WARNING when it moved more than 5 m (a player already moved elsewhere, e.g. by a
//      teleport, snapped back to the hidden horse).
//   2. AActor::Destroy on the horse's controller as it is after that, with the handler's own null and pending-kill test:
//      when the undock already swapped the controllers, that is the horse's own AI controller, as the handler destroys for
//      every horse nobody rides.
//   3. When the horse's controller is still a player controller, the Destroy is skipped and a warning is logged. This is
//      not a safe end state by itself (when the hidden horse's actor is destroyed later, UE 5.3's
//      AController::PawnPendingDestroy destroys a controller that has no PlayerState), but never worse than stock, which
//      crashes within a frame here; the request of step 1 gives the game's undock the time until then. A later check on
//      the monitor thread logs whether the player controller went back to the rider.
// Route 2 (run s066-1202b): a world change while the old engine keeps the player riding (`player.positionworld` or a script
// move into another worldspace or cell while mounted): the old engine sends no dismount, the travel does not carry the
// horse the player controller possesses, and its EndPlay (AVPairedPawn::EndPlay exe+0x4851D30 -> APawn::EndPlay ->
// DetachFromControllerPendingDestroy -> AController::PawnPendingDestroy) destroys the player controller. Covered by
// TravelWrap below (the same request, in the seamless travel's end-play loop, at the moment of loss). Stock crashes in both routes (no OblivionPerfFix: run s066-1202c-LS): a game bug.
// Not covered: a horse actor removed by a third route (none seen); horses ridden by anyone
// but the player (their controllers are AI controllers: stock). Start-up install (one call target, before game code),
// then live (`RiddenHorseRemovalFix=0`: AActor::Destroy as stock). Not found (patterns, offsets that disagree) or
// another mod's hook on the site: not installed, one log line.
#include "common.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstring>

namespace opf {
namespace {

// Destroy_Actor's handler (exe+0x47282D0), from its second class test to the handle release (exe+0x4728490):
//   call class; mov rdx,[rdi+10h]; mov rsi,[rsp+40h]; ... IsA ...; call class; ... IsA ...; jz +2; xor edi,edi;
//   mov rcx,[rdi+2D0h]; test rcx,rcx; jz; mov eax,[rcx+8]; test eax,60000000h; jnz; mov r8b,1; xor edx,edx;
//   call AActor::Destroy; mov dl,1; mov rcx,rbp; call release
constexpr const char* kDestroySite =
    "E8 ?? ?? ?? ?? 48 8B 57 10 48 8B 74 24 40 4C 8D 40 30 48 63 40 38 3B 42 38 7F ?? 48 8B C8 48 8B 42 30 4C 39 04 C8 "
    "75 ?? E8 ?? ?? ?? ?? 48 8B 57 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F ?? 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 FF "
    "48 8B 8F ?? ?? ?? ?? 48 85 C9 74 ?? 8B 41 08 A9 00 00 00 60 75 ?? 41 B0 01 33 D2 E8 ?? ?? ?? ?? B2 01 48 8B CD E8";
constexpr size_t kSiteCtrlDisp = 0x50;   // mov rcx,[rdi+disp32]: APawn::Controller (0x2D0)
constexpr size_t kSiteCall = 0x68;       // E8 AActor::Destroy (patched)
constexpr size_t kSiteFromHandler = 0x1C0;
// the handler's head: mov [rsp+18h],rbx; push rbp; sub rsp,30h; movzx ebx,dl (flag); mov rbp,rcx (handle); call
constexpr const char* kDestroyHead = "48 89 5C 24 18 55 48 83 EC 30 0F B6 DA 48 8B E9 E8";
// its horse test: a horse with flag 0 is left alone (mov rcx,rdi; call horse?; test al,al; jz +8; test bl,bl; jz)
constexpr const char* kDestroyHorseTest = "48 8B CF E8 ?? ?? ?? ?? 84 C0 74 08 84 DB 0F 84";
constexpr size_t kHeadHorseTest = 0xD7;
// AActor::Destroy (exe+0x2DB6E60): saves, test [rcx+5Dh],2 (being destroyed), the 0x60000000 test, GetWorld, then
// UWorld::DestroyActor(world, this, bNetForce, bShouldModifyLevel)
constexpr const char* kActorDestroy =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 F6 41 ?? 02 41 0F B6 F0 0F B6 EA 48 8B F9 75 ?? 8B 41 08 A9 "
    "00 00 00 60 75 ?? E8 ?? ?? ?? ?? 48 85 C0 74 ?? 44 0F B6 CE 44 0F B6 C5 48 8B D7 48 8B C8 E8";
constexpr size_t kActorDestroyReadFrom = 0x14;

// OTA_TriggerDismount_Quick's Unreal handler (exe+0x4736C80): actor of the handle, IsA dock class, docking component at
// +disp, flag 1: state +disp != 0 -> weak dock actor valid -> request(comp, flag)
constexpr const char* kQuickHandler =
    "48 89 5C 24 08 57 48 83 EC 20 0F B6 FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 53 10 "
    "4C 8D 40 30 48 63 40 38 3B 42 38 7F ?? 48 8B C8 48 8B 42 30 4C 39 04 C8 75 ?? 8B 43 08 A9 00 00 00 60 75 ?? "
    "48 8B 83 ?? ?? ?? ?? 48 85 C0 74 ?? 8B 40 08 A9 00 00 00 60 75 ?? 48 8B 8B ?? ?? ?? ?? 40 84 FF 75 ?? "
    "40 38 B9 ?? ?? ?? ?? 74 ?? 0F B6 81 ?? ?? ?? ?? 3C 04 74 04 3C 09 75 ?? 48 81 C1 ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 74 ?? "
    "48 8B 8B ?? ?? ?? ?? 40 0F B6 D7 E8";
constexpr size_t kQhClassCall = 0x1E, kQhCompDisp = 0x4E, kQhStateDisp = 0x79, kQhWeakImm = 0x88, kQhValidCall = 0x8C,
                 kQhRequestCall = 0xA0;
// the undock request (exe+0x48CAD40): weak dock actor valid? -> +0x122 = quick, +0x121 = 0, quick: broadcast
constexpr const char* kRequest =
    "48 89 5C 24 08 57 48 83 EC 30 48 8B D9 0F B6 FA 48 81 C1 ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 75 0B 48 8B 5C 24 40 48 83 C4 "
    "30 5F C3 40 88 BB ?? ?? ?? ?? C6 83";
constexpr size_t kReqWeakImm = 0x13, kReqValidCall = 0x17;
// The dock's end (exe+0x4854FE0; not called, only read: its first call is FWeakObjectPtr::Get on the dock actor, and its
// docking component and weak offsets must agree with the dismount handler's):
//   push rsi; sub rsp,90h; mov rsi,rcx; mov rcx,[rcx+comp]; add rcx,weak; call weak Get; ...; mov rcx,[rsi+comp]; call;
//   test al,al; jnz +14h; mov rax,[rsi+comp]; cmp byte [rax+quick],0; jz
constexpr const char* kDockEnd =
    "40 56 48 81 EC 90 00 00 00 48 8B F1 48 8B 89 ?? ?? ?? ?? 48 81 C1 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 0F 84 ?? ?? ?? ?? "
    "8B 40 08 A9 00 00 00 60 0F 85 ?? ?? ?? ?? 48 8B 8E ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0 75 14 48 8B 86 ?? ?? ?? ?? 80 B8 "
    "?? ?? 00 00 00 0F 84";
constexpr size_t kDeCompDisp = 0x0F, kDeWeakImm = 0x16, kDeWeakGetCall = 0x1A, kDeCompDisp2 = 0x39, kDeCompDisp3 = 0x49;
// The undock's controller swap (exe+0x4853A30, reached from the undock's start exe+0x4852D70): its first call is the horse
// class getter (mov [rsp+18h],rbp; push rsi; sub rsp,40h; mov rsi,rdx; mov rbp,rcx; test rdx,rdx; jz; call class; IsA)
constexpr const char* kUndockSwap =
    "48 89 6C 24 18 56 48 83 EC 40 48 8B F2 48 8B E9 48 85 D2 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 4E 10 4C 8D 40 30 48 63 "
    "40 38 3B 41 38 7F ?? 48 8B D0 48 8B 41 30 4C 39 04 D0 75";
constexpr size_t kUsClassCall = 0x19;

// FSeamlessTravelHandler::Tick's loop over the old world's actors (exe+0x387175B): kept -> added to the kept list (mov rax,
// [rsp+58h]; mov [rax+rbx*8],rdi; jmp), else RouteEndPlay(actor, LevelTransition) (mov edx,1; mov rcx,rdi; call); then
// mov rdx,rdi; lea rcx,[rbp+disp32] (the next step of the loop)
constexpr const char* kTravelSite = "48 8B 44 24 58 48 89 3C D8 EB ?? BA 01 00 00 00 48 8B CF E8 ?? ?? ?? ?? 48 8B D7 48 8D 8D";
constexpr size_t kTravelCall = 0x13;
// AActor::RouteEndPlay (exe+0x2DC7830): saves, sub rsp,100h, cookie, test [rcx+5Ch],2 (initialised), mov ebx,edx; mov rdi,rcx
constexpr const char* kRouteEndPlay =
    "48 89 5C 24 18 48 89 74 24 20 57 48 81 EC 00 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 F0 00 00 00 F6 41 ?? 02 "
    "8B DA 48 8B F9";
constexpr size_t kRouteReadFrom = 0x12;

// The combat-set handler (exe+0x470BEB0; the old engine's "Signal_Player_TargetedInCombat_Add/Remove(_Unpaired)"), from its
// pawn test to its player-controller lookup (exe+0x470BEEF): call pawn class; IsA; jz +2; xor ebx,ebx; mov rcx,rbx;
// mov [rsp+48h],rbx; call AActor::GetWorld; mov rcx,rax; call UWorld::GetFirstPlayerController; mov rdi,rax; test rax,rax
constexpr const char* kCombatSite =
    "E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B CB "
    "48 89 5C 24 48 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0";
constexpr size_t kCombatWorldCall = 0x2D, kCombatPcCall = 0x35, kCombatFromHandler = 0x3F;
// the handler's end (+0x198): call set remove; mov rcx,rbx; call AActor::GetWorld (again); mov rcx,[rax+1B8h];
// call (the combat-time subsystem); mov edx,[rdi+8]; mov rcx,rax; sub edx,[rdi+34h]; call
constexpr const char* kCombatTail = "E8 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8B 88 ?? ?? ?? ?? E8 ?? ?? ?? ?? 8B 57 08 48 8B C8 2B 57 34 E8";
constexpr size_t kCombatTailFromHandler = 0x198, kCombatTailWorldCall = 8;
// its head: test rdx,rdx (the pairing entry); jz; mov [rsp+18h],rbx; push rsi; sub rsp,20h; mov rcx,rdx; movzx esi,r8b (add/remove)
constexpr const char* kCombatHead = "48 85 D2 0F 84 ?? ?? ?? ?? 48 89 5C 24 18 56 48 83 EC 20 48 8B CA 41 0F B6 F0 48 8B DA E8";
// AActor::GetWorld (exe+0x2DC0350): push rbx; sub rsp,20h; mov eax,[rcx+8]; mov rbx,rcx; shr eax,4; test al,1; jnz
constexpr const char* kGetWorld = "40 53 48 83 EC 20 8B 41 08 48 8B D9 C1 E8 04 A8 01 75";
// UWorld::GetFirstPlayerController (exe+0x385EE70): cmp dword [rcx+200h],0; jle; mov rcx,[rcx+1F8h]; jmp weak Get
constexpr const char* kFirstPc = "83 B9 ?? ?? 00 00 00 7E ?? 48 8B 89 ?? ?? 00 00 E9";
// Destroy_Actor's handler reads the play world: mov rcx,[GEngine]; xor edx,edx; call UEngine::GetCurrentPlayWorld (+0xA4)
constexpr const char* kPlayWorldRead = "48 8B 0D ?? ?? ?? ?? 33 D2 E8";
constexpr size_t kHeadPlayWorld = 0xA4;

// The two actor-value commands' writes into the pawn's actor-value component (crash1211, S-066 third half). Update_OneActorValue
// (exe+0x4732700): paired actor, cast to VPairedPawn (a failed cast: xor ebx,ebx, GoneObjectCommandGuard's site), then
// mov rcx,[rbx+7E8h] (the component); call the component's value set exe+0x48D3D20 (component, actor value, two floats). The
// pattern runs from the handler's start to that call (+0x6C; the component offset at +0x68). The 6 bytes at +0x50 are
// GoneObjectCommandGuard's window in this handler (its jump once installed): wildcarded, so the pattern matches in any
// install order (review crash1211rev S2-1).
constexpr const char* kAvOneSite =
    "48 89 5C 24 08 57 48 83 EC 50 0F 29 74 24 40 0F B6 FA 0F 29 7C 24 30 0F 28 F3 0F 28 FA E8 ?? ?? ?? ?? 48 8B D8 "
    "48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 43 10 4C 8D 48 30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 "
    "0C C8 74 02 33 DB ?? ?? ?? ?? ?? ?? 4C 8D 44 24 20 F3 0F 11 74 24 24 40 0F B6 D7 48 8B 8B ?? ?? ?? ?? E8";
constexpr size_t kAvOneCall = 0x6C, kAvOneCompDisp = 0x68, kAvOneGetter = 0x2A;
// Update_AllActorValues' second handler (exe+0x4731D00): the same cast (into rsi), then a loop over the 0x48 actor values with
// mov rcx,[rsi+7E8h]; call the value set (+0x6D; the component offset at +0x69); after the loop mov rcx,[rsi+7E8h] again and
// call the component's changed-delegate broadcast exe+0x48C2830 (+0x84; the offset at +0x80). The 5 bytes at +0x4A are
// GoneObjectCommandGuard's window (wildcarded).
constexpr const char* kAvAllSite =
    "48 89 5C 24 18 48 89 74 24 20 57 48 83 EC 30 48 8B FA E8 ?? ?? ?? ?? 48 8B F0 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 "
    "8B 56 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 F6 32 DB F3 0F 10 07 "
    "?? ?? ?? ?? ?? F3 0F 10 8F ?? ?? ?? ?? 0F B6 D3 F3 0F 11 44 24 20 F3 0F 11 4C 24 24 48 8B 8E ?? ?? ?? ?? E8 ?? ?? ?? ?? FE C3 "
    "48 8D 7F 04 80 FB 48 72 ?? 48 8B 8E ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 5C 24 50";
constexpr size_t kAvAllCall = 0x6D, kAvAllCompDisp = 0x69, kAvAllCall2 = 0x84, kAvAllCompDisp2 = 0x80, kAvAllGetter = 0x1F;
// Update_EquippedEncumbrance (exe+0x4731F70, sent right after Update_AllActorValues): the same cast (into rbx), then
// mov rcx,[rbx+7E8h] (+0x40, the offset at +0x43); movaps xmm1,xmm6 (the value); epilogue; tail jmp to the component's
// encumbrance set exe+0x48D59F0 (+0x54). The 7 bytes at +0x40 are GoneObjectCommandGuard's window (wildcarded; the offset is
// checked when they are the game's own).
constexpr const char* kAvEncSite =
    "40 53 48 83 EC 30 0F 29 74 24 20 0F 28 F1 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 "
    "30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB ?? ?? ?? ?? ?? ?? ?? 0F 28 CE 0F 28 74 24 20 "
    "48 83 C4 30 5B E9";
constexpr size_t kAvEncJmp = 0x54, kAvEncWindow = 0x40, kAvEncCompDisp = 0x43, kAvEncGetter = 0x1B;
// the broadcast (exe+0x48C2830): add rcx,188h; jmp rel32 (rcx only); the encumbrance set (exe+0x48D59F0): sub rsp,28h;
// movss xmm3,[rcx+0E0h] (the first read: the fault with a null component; rcx and xmm1 its only inputs)
constexpr const char* kAvChanged = "48 81 C1 ?? ?? 00 00 E9";
constexpr const char* kAvEnc = "48 83 EC 28 F3 0F 10 99 ?? ?? 00 00 0F 28 C3 F3 0F 5C C1";
// the value set (exe+0x48D3D20): saves rbx, rbp; push rsi, rdi, r15; sub rsp,70h; mov ebx,[rcx+0F0h] (the first read of the
// component: the crash1211 fault with a null component)
constexpr const char* kAvSet = "48 89 5C 24 18 48 89 6C 24 20 56 57 41 57 48 83 EC 70 8B 99";

constexpr uint32_t kDead = 0x60000000;  // the flag test the game's code uses on these objects (+8)
constexpr size_t kStubSize = 32;
// UE 5.3 reflection layouts (as FurnitureStandUpFix / WeaponCameraStateFix): UObjectBase ClassPrivate +0x10, NamePrivate
// +0x18; UStruct SuperStruct +0x40, ChildProperties +0x50; FField Next +0x18, NamePrivate +0x20; FProperty ElementSize
// +0x34, Offset_Internal +0x44.
constexpr size_t kObjFlags = 0x08, kObjClass = 0x10, kObjName = 0x18, kStructSuper = 0x40, kStructProps = 0x50;
constexpr size_t kFieldNext = 0x18, kFieldName = 0x20, kPropElementSize = 0x34, kPropOffset = 0x44;
constexpr int kMaxLogged = 20;
constexpr uint32_t kCtrlPawn = 0x2D8;  // AController::Pawn (UE 5.3 layout of this build; read only for log lines)
// AActor::RootComponent and the component's world location (3 doubles; the layout NpcCreationPacing finds in this build):
// read only for the log line's rider position before / after the request
constexpr uint32_t kRootComp = 0x1A0, kCompLocation = 0x280;
constexpr double kSnapWarnUnits = 500.0;  // 5 m

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using DestroyFn = bool (*)(void* actor, bool netForce, bool modifyLevel);
using RequestFn = uint8_t (*)(void* comp, bool quick);
using WeakGetFn = uint8_t* (*)(const void* weak);
using ClassFn = uint8_t* (*)();

struct State {
    bool installed = false;
    std::atomic<bool> on{false};
    RiddenHorseInfo d{};
    DestroyFn destroy = nullptr;
    RequestFn request = nullptr;
    WeakGetFn weakGet = nullptr;
    ClassFn dockClass = nullptr, horseClass = nullptr;
    FNameFn fname = nullptr;
    NameId pcName, riderName;
    uint32_t riderOff = 0;  // the horse class's Rider property
    bool namesTried = false, riderTried = false;
    bool half = false;  // the install failed after a call was written and could not be put back: hooks stay, fix off
};
State s;
std::atomic<uint64_t> g_calls{0}, g_player{0}, g_requested{0}, g_swapped{0}, g_kept{0};
// a kept case (game thread writes, the monitor thread's stats line reads): did the player controller reach the rider?
std::atomic<uint8_t*> g_keptPc{nullptr}, g_keptRider{nullptr};
uint64_t g_loggedPlayer = 0;
bool g_testFailTravelWrite = false, g_testFailRestore = false;  // self-test only: the install's failure paths
int g_logged = 0;

bool Fail(const char* why)
{
    Log("[riddenhorse] %s: RiddenHorseRemovalFix not installed", why);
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
uint8_t* Ptr(const uint8_t* p, size_t off)
{
    uint8_t* v = nullptr;
    return p && Rd(p + off, &v) ? v : nullptr;
}
bool Alive(const uint8_t* obj)
{
    uint32_t flags = 0;
    return obj && Rd(obj + kObjFlags, &flags) && (flags & kDead) == 0;
}
NameId NameOf(const uint8_t* obj)
{
    NameId n;
    if (obj) Rd(obj + kObjName, &n);
    return n;
}
NameId Lookup(const wchar_t* text)
{
    NameId n;
    if (s.fname) s.fname(&n, text, 0);  // FNAME_Find
    return n;
}
void Names()
{
    if (s.namesTried) return;
    s.namesTried = true;
    s.pcName = Lookup(L"PlayerController");
    s.riderName = Lookup(L"Rider");
    if (!s.pcName.valid() || !s.riderName.valid())
        Log("[riddenhorse] the names PlayerController / Rider are not known to the game (%u / %u): nothing to do",
            s.pcName.index, s.riderName.index);
}
// the object's class or a parent is named `name`
bool ClassNamed(const uint8_t* obj, const NameId& name)
{
    if (!obj || !name.valid()) return false;
    const uint8_t* c = Ptr(obj, kObjClass);
    for (int depth = 0; c && depth < 32; ++depth, c = Ptr(c, kStructSuper))
        if (NameOf(c) == name) return true;
    return false;
}
bool IsA(const uint8_t* obj, const uint8_t* cls)
{
    const uint8_t* c = obj ? Ptr(obj, kObjClass) : nullptr;
    for (int depth = 0; c && cls && depth < 32; ++depth, c = Ptr(c, kStructSuper))
        if (c == cls) return true;
    return false;
}
// a pointer property `name` of the struct or a parent: its offset, or 0
uint32_t PropOffset(const uint8_t* st, const NameId& name)
{
    for (int depth = 0; st && depth < 32; ++depth, st = Ptr(st, kStructSuper)) {
        const uint8_t* f = Ptr(st, kStructProps);
        for (int k = 0; f && k < 2048; ++k, f = Ptr(f, kFieldNext)) {
            NameId fn;
            if (!Rd(f + kFieldName, &fn) || !(fn == name)) continue;
            int32_t off = -1, size = -1;
            if (!Rd(f + kPropOffset, &off) || !Rd(f + kPropElementSize, &size) || size != 8) return 0;
            return off > 0 && off < 0x4000 ? static_cast<uint32_t>(off) : 0;
        }
    }
    return 0;
}
// the horse's Rider (the character riding it), or null; the offset is the horse class's own Rider property
struct Pos {
    double x = 0, y = 0, z = 0;
    bool ok = false;
};
Pos Where(const uint8_t* actor)
{
    Pos p;
    const uint8_t* const root = Ptr(actor, kRootComp);
    double v[3];
    if (root && Rd(root + kCompLocation, &v)) p = {v[0], v[1], v[2], true};
    return p;
}
uint8_t* RiderOf(const uint8_t* horse, const uint8_t* horseClass)
{
    if (!s.riderTried) {
        s.riderTried = true;
        s.riderOff = PropOffset(horseClass, s.riderName);
        if (s.riderOff) Log("[riddenhorse] the horse class's Rider +0x%X", s.riderOff);
        else Log("[riddenhorse] the horse class has no Rider property: the fix only keeps the player controller");
    }
    return s.riderOff ? Ptr(horse, s.riderOff) : nullptr;
}

// The stub's target. ctrl = the controller the handler is about to destroy, pawn = the handler's actor (rdi).
bool Wrap(uint8_t* ctrl, bool netForce, bool modifyLevel, uint8_t* pawn)
{
    g_calls.fetch_add(1, std::memory_order_relaxed);
    if (!s.on.load(std::memory_order_relaxed) || !pawn) return s.destroy(ctrl, netForce, modifyLevel);
    Names();
    if (!ClassNamed(ctrl, s.pcName)) return s.destroy(ctrl, netForce, modifyLevel);  // an AI controller: stock
    const uint8_t* const horseClass = s.horseClass ? s.horseClass() : nullptr;
    if (!IsA(pawn, horseClass)) return s.destroy(ctrl, netForce, modifyLevel);       // not a horse: stock
    g_player.fetch_add(1, std::memory_order_relaxed);
    const uint32_t ctrlOff = s.d.ctrlOff;
    uint8_t* const rider = RiderOf(pawn, horseClass);
    uint8_t* const comp =
        Alive(rider) && IsA(rider, s.dockClass ? s.dockClass() : nullptr) ? Ptr(rider, s.d.compOff) : nullptr;
    uint8_t state = 0;
    const bool docked = Alive(comp) && s.weakGet(comp + s.d.weakOff) == pawn && Rd(comp + s.d.stateOff, &state);
    uint8_t* const riderCtrl = rider ? Ptr(rider, ctrlOff) : nullptr;
    const bool swappable = Alive(riderCtrl) && !ClassNamed(riderCtrl, s.pcName);
    const bool request = docked && state != 0 && swappable;
    const Pos before = request ? Where(rider) : Pos{};
    if (request) {
        s.request(comp, true);  // the dismount command's own Unreal step (its handler's flag-1 branch)
        g_requested.fetch_add(1, std::memory_order_relaxed);
    }
    const Pos after = request ? Where(rider) : Pos{};
    const double moved = before.ok && after.ok ? sqrt((after.x - before.x) * (after.x - before.x) +
                                                      (after.y - before.y) * (after.y - before.y) +
                                                      (after.z - before.z) * (after.z - before.z))
                                               : -1.0;
    uint8_t* const now = Ptr(pawn, ctrlOff);
    const bool keep = now == ctrl || ClassNamed(now, s.pcName);
    if (moved > kSnapWarnUnits)
        Log("[riddenhorse] WARNING: the request moved the rider %.0f units (%.0f, %.0f, %.0f -> %.0f, %.0f, %.0f): the dismount "
            "placed it at the hidden horse", moved, before.x, before.y, before.z, after.x, after.y, after.z);
    if (g_logged < kMaxLogged) {
        ++g_logged;
        uint8_t* const pcPawn = Ptr(ctrl, kCtrlPawn);
        Log("[riddenhorse] %sDestroy_Actor on the horse %p with the player controller %p: rider %p (controller %p%s), docking "
            "component %p (state %u, dock actor %s), request %d (rider moved %.0f units, at %.0f, %.0f, %.0f); now: horse's controller %p, the player controller's pawn %p "
            "(%s) -> %s",
            keep ? "WARNING: " : "", pawn, ctrl, rider, riderCtrl, swappable ? "" : ", not usable", comp, state,
            docked ? "this horse" : "not this horse", request ? 1 : 0, moved, after.x, after.y, after.z, now, pcPawn,
            pcPawn && pcPawn == rider ? "the rider" : pcPawn == pawn ? "this horse" : "other",
            keep ? "the Destroy of the player controller skipped (the horse is hidden; the undock has to move it before the "
                   "horse goes, a later line says whether it did)"
            : now ? "the horse's own controller destroyed as stock"
                  : "nothing to destroy");
    }
    if (keep) {
        g_kept.fetch_add(1, std::memory_order_relaxed);
        g_keptRider.store(rider);
        g_keptPc.store(ctrl);
        return false;
    }
    g_swapped.fetch_add(1, std::memory_order_relaxed);
    if (now && Alive(now)) return s.destroy(now, netForce, modifyLevel);  // the handler's own test, then its destroy
    return false;
}

// ---- the world-change route (S-066 route 2; worker s066 2026-12-02, run s066-1202b; review round 3: hook the moment of loss)
// A mounted player moved to another worldspace or cell by `positionworld` / a script move: the old engine keeps the player
// riding and sends no dismount; the seamless travel keeps the player controller but not the horse it possesses, and ends
// the horse's play in its loop over the old world's actors (FSeamlessTravelHandler::Tick exe+0x3871030: AActor::RouteEndPlay
// (actor, LevelTransition) at exe+0x387176E) -> AVPairedPawn::EndPlay -> APawn::EndPlay -> DetachFromControllerPendingDestroy
// -> AController::PawnPendingDestroy, which destroys the player controller (no PlayerState). That RouteEndPlay call goes to
// TravelWrap: when the key is on, the reason is LevelTransition (1), the actor is a horse whose Controller is a
// PlayerController, its Rider is fully docked to it (dock state 4 or 9), the rider's controller is usable and the rider still
// plays (it is kept by the travel: its RouteEndPlay has not run), the same undock request as the dismount command's handler
// (flag 1) runs first (the controllers are swapped: the player controller possesses the rider, which the travel keeps), then
// RouteEndPlay as stock. Every other actor of that loop: RouteEndPlay unchanged. Only the seamless travel's loop is hooked
// (a save load or a quit tears worlds down elsewhere).
std::atomic<uint64_t> g_travelEnds{0}, g_travelRequests{0}, g_travelSwapped{0};
uint64_t g_travelLogged = 0;
constexpr uint8_t kBegunPlayMask = 0x18, kBegunPlay = 0x10;  // AActor +0x5D ActorHasBegunPlay (RouteEndPlay's own test)
using RouteEndPlayFn = void (*)(void* actor, uint32_t reason);
RouteEndPlayFn g_routeEndPlay = nullptr;

// ---- the combat-set handler's world (S-066, the second half of route 2; worker s066 2026-12-02, run s066-1202d A1)
// A horse left behind by a world change stays a paired Unreal actor without a world (Destroy_Actor with flag 0 leaves horses
// alone). When the old engine unpairs it, it sends "Signal_Player_TargetedInCombat_Remove_Unpaired"; the handler
// (exe+0x470BEB0) takes the pawn's world to find the player controller whose combat set it updates (controller +0x898) and
// GetFirstPlayerController(null) faults (exe+0x385EE70 reading 0x200); at its end it takes the pawn's world again
// (exe+0x470C050) for the combat-time subsystem (world +0x1B8) and faults there too (exe+0x470C055, run s066-1202f K1). Both
// AActor::GetWorld calls (exe+0x470BF1C, exe+0x470C050) go through one stub (mov rdx,rsi = the add/remove flag) to CombatWorld: a pawn without a world gets the current play world (UEngine::GetCurrentPlayWorld, as
// Destroy_Actor's handler reads it), so the update reaches the one player controller's set; a pawn with a world, a null
// pawn (stock faults inside GetWorld) or no play world: the game's value as is.
using GetWorldFn = uint8_t* (*)(const void* actor);
using PlayWorldFn = uint8_t* (*)(void* engine, void* context);
GetWorldFn g_getWorld = nullptr;
PlayWorldFn g_playWorld = nullptr;
void** g_engine = nullptr;
std::atomic<uint64_t> g_worldless{0};
int g_worldlessLogged = 0;

uint8_t* CombatWorld(uint8_t* actor, uint64_t add)
{
    uint8_t* const world = g_getWorld(actor);
    // only a remove (the handler's add/remove flag, esi, passed in rdx by the stub: 0 = remove): an add for a pawn without
    // a world stays as the game has it
    if (world || !actor || (add & 0xFF) || !s.on.load(std::memory_order_relaxed) || !g_playWorld || !g_engine) return world;
    void* const engine = *g_engine;
    uint8_t* const play = engine ? g_playWorld(engine, nullptr) : nullptr;
    if (!play) return world;
    g_worldless.fetch_add(1, std::memory_order_relaxed);
    if (g_worldlessLogged < 10) {
        ++g_worldlessLogged;
        Log("[riddenhorse] combat-set update for the pawn %p, which has no world (left behind by a world change): the play world "
            "%p used to find the player controller (the game would have crashed)", actor, play);
    }
    return play;
}

// ---- the actor-value commands (S-066, the third half of route 2; crash1211, 2026-12-11, run menuprebuild-p6-C, dump
// 20261211-150451). The horse left behind by a world change keeps its pairing entry; its Unreal actor ended play with the
// old world (pending kill) and after the next garbage collection its component pointers are null (the dump: +0x7E8 and the
// root component 0, the actor itself still in the object array). An actor-value change of that horse on the old side
// (Update_OneActorValue, Update_AllActorValues + Update_EquippedEncumbrance) reaches the handler, the cast to VPairedPawn
// passes (the actor still exists), and the component's function reads the null component (exe+0x48D3D32 reading 0xF0,
// GameThread, inside the pairing session; after the loop exe+0x10E9F90 reading 0x190; the encumbrance exe+0x48D59F4 reading
// 0xE0). Every use of [pawn+0x7E8] in the three handlers goes through one of our hooks (sites 5-8): a null component skips
// the call (the value has nowhere to go; the stock game crashes at its first read, so no path the stock game survives
// changes); a component present: the game's function with the same arguments. The skipped functions' results are never read
// (the one-value executor and the encumbrance executor exe+0x47FB9B0 overwrite rax; the all-values loop only does inc bl;
// the post-loop broadcast is void).
using AvSetFn = uint8_t (*)(void* comp, uint32_t av, const float* values);
using AvChangedFn = void (*)(void* comp);
using AvEncFn = uint8_t (*)(void* comp, float value);
AvSetFn g_avSet = nullptr;
AvChangedFn g_avChanged = nullptr;
AvEncFn g_avEnc = nullptr;
std::atomic<uint64_t> g_avSkipped{0};
std::atomic<int> g_avLogged{0};

bool AvSkip(const char* what, int av)
{
    if (!s.on.load(std::memory_order_relaxed)) return false;
    g_avSkipped.fetch_add(1, std::memory_order_relaxed);
    if (g_avLogged.load(std::memory_order_relaxed) < 10 && g_avLogged.fetch_add(1, std::memory_order_relaxed) < 10) {
        char which[24] = "";
        if (av >= 0) snprintf(which, sizeof which, " %d", av);
        Log("[riddenhorse] %s%s for a pawn whose actor-value component is gone (e.g. a horse left behind by a world change, its "
            "components collected): skipped (the game would have crashed)", what, which);
    }
    return true;
}

uint8_t AvSet(uint8_t* comp, uint32_t av, const float* values)
{
    if (!comp && AvSkip("actor-value update", static_cast<int>(av & 0xFF))) return 0;
    return g_avSet(comp, av, values);
}
void AvChanged(uint8_t* comp)
{
    if (!comp && AvSkip("actor-value change broadcast", -1)) return;
    g_avChanged(comp);
}
uint8_t AvEnc(uint8_t* comp, float value)
{
    if (!comp && AvSkip("encumbrance update", -1)) return 0;
    return g_avEnc(comp, value);
}

void TravelWrap(uint8_t* actor, uint32_t reason)
{
    if (s.on.load(std::memory_order_relaxed) && reason == 1 && actor) {
        Names();
        const uint8_t* const horseClass = s.horseClass ? s.horseClass() : nullptr;
        uint8_t* const pc = IsA(actor, horseClass) ? Ptr(actor, s.d.ctrlOff) : nullptr;
        if (pc && ClassNamed(pc, s.pcName)) {
            g_travelEnds.fetch_add(1, std::memory_order_relaxed);
            uint8_t* const rider = RiderOf(actor, horseClass);
            uint8_t* const comp =
                Alive(rider) && IsA(rider, s.dockClass ? s.dockClass() : nullptr) ? Ptr(rider, s.d.compOff) : nullptr;
            uint8_t state = 0, begun = 0;
            const bool docked = Alive(comp) && s.weakGet(comp + s.d.weakOff) == actor && Rd(comp + s.d.stateOff, &state) &&
                                (state == 4 || state == 9);
            // "still plays" means only that this loop has not ended the rider's play yet (the loop runs over all of the
            // old world's actors); it does not prove the travel keeps the rider. If the rider's play is ended later, the
            // swapped player controller goes with it as it would have gone with the horse in stock: never worse.
            const bool riderPlays = rider && Rd(rider + 0x5D, &begun) && (begun & kBegunPlayMask) == kBegunPlay;
            uint8_t* const riderCtrl = rider ? Ptr(rider, s.d.ctrlOff) : nullptr;
            const bool swappable = Alive(riderCtrl) && !ClassNamed(riderCtrl, s.pcName);
            const Pos before = Where(rider);
            if (docked && swappable && riderPlays) {
                s.request(comp, true);
                g_travelRequests.fetch_add(1, std::memory_order_relaxed);
            }
            uint8_t* const after = Ptr(pc, kCtrlPawn);
            const Pos at = Where(rider);
            if (after && after == rider) g_travelSwapped.fetch_add(1, std::memory_order_relaxed);
            Log("[riddenhorse] %sthe travel ends the horse %p that the player controller %p possesses: rider %p (controller %p%s, "
                "%s), docking component %p (state %u, dock actor %s), request %d; the player controller's pawn now %p (%s); "
                "rider at %.0f, %.0f, %.0f (before %.0f, %.0f, %.0f)",
                after == rider && rider ? "" : "WARNING: ", actor, pc, rider, riderCtrl, swappable ? "" : ", not usable",
                riderPlays ? "kept by the travel" : "not playing", comp, state, docked ? "this horse, docked" : "not docked",
                docked && swappable && riderPlays ? 1 : 0, after,
                after && after == rider ? "the rider: kept" : "still the horse: it goes with the horse", at.x, at.y, at.z,
                before.x, before.y, before.z);
        }
    }
    g_routeEndPlay(actor, reason);
}

}  // namespace

namespace {

void BuildJump(uint8_t* out, const void* target)
{
    static const uint8_t head[] = {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};  // jmp [rip+0]
    memcpy(out, head, sizeof head);
    const uint64_t t = reinterpret_cast<uint64_t>(target);
    memcpy(out + sizeof head, &t, 8);
}

// mov rdx,rsi (the combat-set handler's add/remove flag, movzx esi,r8b at its head); jmp [rip+0]
void BuildCombatStub(uint8_t* out, const void* target)
{
    static const uint8_t head[] = {0x48, 0x8B, 0xD6, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    memcpy(out, head, sizeof head);
    const uint64_t t = reinterpret_cast<uint64_t>(target);
    memcpy(out + sizeof head, &t, 8);
}

void BuildStub(uint8_t* out, const void* target)
{
    static const uint8_t head[] = {0x49, 0x89, 0xF9, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};  // mov r9,rdi; jmp [rip+0]
    memcpy(out, head, sizeof head);
    const uint64_t t = reinterpret_cast<uint64_t>(target);
    memcpy(out + sizeof head, &t, 8);
}

uint32_t Disp(const uint8_t* p)
{
    uint32_t v = 0;
    memcpy(&v, p, 4);
    return v;
}

// Sites 5-8 (S-066 third part): the three actor-value handlers' uses of [pawn+0x7E8]. One unit: all found and consistent,
// or the part is off (one log line) and sites 1-4 install alone.
bool DiscoverActorValues(const GameModule& game, RiddenHorseInfo* d)
{
    const auto avOne = FindAll(game.text, ParsePattern(kAvOneSite));
    const auto avAll = FindAll(game.text, ParsePattern(kAvAllSite));
    const auto avEnc = FindAll(game.text, ParsePattern(kAvEncSite));
    if (avOne.size() != 1 || avAll.size() != 1 || avEnc.size() != 1) {
        Log("[riddenhorse] the actor-value part not found (%zu / %zu / %zu matches): the rest of RiddenHorseRemovalFix installs "
            "without it", avOne.size(), avAll.size(), avEnc.size());
        return false;
    }
    d->avSite = avOne[0] + kAvOneCall;
    d->avSite2 = avAll[0] + kAvAllCall;
    d->avSite3 = avAll[0] + kAvAllCall2;
    d->avEncSite = avEnc[0] + kAvEncJmp;
    d->avSet = RipTarget(d->avSite, 1, 5);
    d->avChanged = RipTarget(d->avSite3, 1, 5);
    d->avEnc = RipTarget(d->avEncSite, 1, 5);
    d->avCompOff = Disp(avOne[0] + kAvOneCompDisp);
    // the encumbrance handler's offset sits in GoneObjectCommandGuard's window: checked when the bytes are the game's own
    // (mov rcx,[rbx+disp32]); a jump there (that guard installed first) leaves the offset to the other three
    const uint8_t* const encLoad = avEnc[0] + kAvEncWindow;
    const bool encOwn = encLoad[0] == 0x48 && encLoad[1] == 0x8B && encLoad[2] == 0x8B;
    const bool encOk = encOwn ? Disp(avEnc[0] + kAvEncCompDisp) == d->avCompOff : encLoad[0] == 0xE9;
    uint8_t* const getter = RipTarget(avOne[0] + kAvOneGetter, 1, 5);
    if (!game.text.Contains(d->avSet) || RipTarget(d->avSite2, 1, 5) != d->avSet || Disp(avAll[0] + kAvAllCompDisp) != d->avCompOff ||
        Disp(avAll[0] + kAvAllCompDisp2) != d->avCompOff || !encOk || d->avCompOff < 0x100 || d->avCompOff > 0x2000 ||
        RipTarget(avAll[0] + kAvAllGetter, 1, 5) != getter || RipTarget(avEnc[0] + kAvEncGetter, 1, 5) != getter ||
        !MatchesAtCallable(d->avSet, ParsePattern(kAvSet), "the actor-value set") || !game.text.Contains(d->avChanged) ||
        !MatchesAt(d->avChanged, ParsePattern(kAvChanged)) || !game.text.Contains(d->avEnc) ||
        !MatchesAtCallable(d->avEnc, ParsePattern(kAvEnc), "the encumbrance set")) {
        Log("[riddenhorse] the actor-value part differs (a target, the component offset, the cast or a target's head): the rest "
            "of RiddenHorseRemovalFix installs without it");
        return false;
    }
    return true;
}

}  // namespace

bool RiddenHorseRemovalDiscover(const GameModule& game, RiddenHorseInfo* out)
{
    RiddenHorseInfo d{};
    const auto sites = FindAll(game.text, ParsePattern(kDestroySite));
    if (sites.size() != 1) {
        Log("[riddenhorse] Destroy_Actor's handler not found (%zu matches; changed by an update or by another mod)", sites.size());
        return false;
    }
    d.site = sites[0] + kSiteCall;
    d.handler = sites[0] - kSiteFromHandler;
    if (!game.text.Contains(d.handler) || !MatchesAt(d.handler, ParsePattern(kDestroyHead)) ||
        !MatchesAt(d.handler + kHeadHorseTest, ParsePattern(kDestroyHorseTest))) {
        Log("[riddenhorse] Destroy_Actor's handler head or horse test differs");
        return false;
    }
    d.ctrlOff = Disp(sites[0] + kSiteCtrlDisp);
    d.destroy = RipTarget(d.site, 1, 5);
    if (!game.text.Contains(d.destroy) ||
        !MatchesAtCallable(d.destroy, ParsePattern(kActorDestroy), "AActor::Destroy", kActorDestroyReadFrom)) {
        Log("[riddenhorse] the handler's destroy call does not go to AActor::Destroy");
        return false;
    }
    const auto quick = FindAllCallable(game.text, ParsePattern(kQuickHandler), "OTA_TriggerDismount_Quick's handler", kQhClassCall);
    if (quick.size() != 1) {
        Log("[riddenhorse] the dismount command's handler not found (%zu matches)", quick.size());
        return false;
    }
    const uint8_t* const q = quick[0];
    d.quick = const_cast<uint8_t*>(q);
    d.dockClass = RipTarget(q + kQhClassCall, 1, 5);
    d.compOff = Disp(q + kQhCompDisp);
    d.stateOff = Disp(q + kQhStateDisp);
    d.weakOff = Disp(q + kQhWeakImm);
    d.weakValid = RipTarget(q + kQhValidCall, 1, 5);
    d.request = RipTarget(q + kQhRequestCall, 1, 5);
    if (!game.text.Contains(d.dockClass) || !game.text.Contains(d.request) ||
        !MatchesAtCallable(d.request, ParsePattern(kRequest), "the undock request", kReqWeakImm) ||
        Disp(d.request + kReqWeakImm) != d.weakOff || RipTarget(d.request + kReqValidCall, 1, 5) != d.weakValid) {
        Log("[riddenhorse] the undock request differs from the dismount command's");
        return false;
    }
    const auto ends = FindAllCallable(game.text, ParsePattern(kDockEnd), "the dock's end", kDeCompDisp);
    size_t matching = 0;
    for (uint8_t* f : ends)
        if (Disp(f + kDeCompDisp) == d.compOff && Disp(f + kDeWeakImm) == d.weakOff && Disp(f + kDeCompDisp2) == d.compOff &&
            Disp(f + kDeCompDisp3) == d.compOff) {
            d.dockEnd = f;
            ++matching;
        }
    if (matching != 1) {
        Log("[riddenhorse] the dock's end not found (%zu of %zu candidates with the docking component's offsets)", matching, ends.size());
        return false;
    }
    d.weakGet = RipTarget(d.dockEnd + kDeWeakGetCall, 1, 5);
    const auto swaps = FindAllCallable(game.text, ParsePattern(kUndockSwap), "the undock's controller swap", kUsClassCall);
    if (swaps.size() != 1) {
        Log("[riddenhorse] the undock's controller swap not found (%zu matches)", swaps.size());
        return false;
    }
    d.undockSwap = swaps[0];
    d.horseClass = RipTarget(swaps[0] + kUsClassCall, 1, 5);
    if (!game.text.Contains(d.weakGet) || !game.text.Contains(d.horseClass) || d.horseClass == d.dockClass ||
        d.ctrlOff < 0x100 || d.ctrlOff > 0x1000 || d.compOff < 0x100 || d.compOff > 0x4000 || d.weakOff > 0x1000 ||
        d.stateOff > 0x1000) {
        Log("[riddenhorse] offsets out of range (controller +0x%X, docking +0x%X, weak +0x%X, state +0x%X)", d.ctrlOff, d.compOff,
            d.weakOff, d.stateOff);
        return false;
    }
    const auto travel = FindAll(game.text, ParsePattern(kTravelSite));
    if (travel.size() != 1) {
        Log("[riddenhorse] the seamless travel's end-play call not found (%zu matches)", travel.size());
        return false;
    }
    d.travelSite = travel[0] + kTravelCall;
    d.routeEndPlay = RipTarget(d.travelSite, 1, 5);
    if (!game.text.Contains(d.routeEndPlay) ||
        !MatchesAtCallable(d.routeEndPlay, ParsePattern(kRouteEndPlay), "AActor::RouteEndPlay", kRouteReadFrom)) {
        Log("[riddenhorse] the seamless travel's end-play call does not go to AActor::RouteEndPlay");
        return false;
    }
    const auto combat = FindAll(game.text, ParsePattern(kCombatSite));
    if (combat.size() != 1) {
        Log("[riddenhorse] the combat-set handler's world lookup not found (%zu matches)", combat.size());
        return false;
    }
    d.combatSite = combat[0] + kCombatWorldCall;
    d.getWorld = RipTarget(d.combatSite, 1, 5);
    uint8_t* const firstPc = RipTarget(combat[0] + kCombatPcCall, 1, 5);
    uint8_t* const combatHandler = combat[0] - kCombatFromHandler;
    if (!game.text.Contains(combatHandler) || !MatchesAt(combatHandler, ParsePattern(kCombatHead)) ||
        !game.text.Contains(d.getWorld) || !MatchesAtCallable(d.getWorld, ParsePattern(kGetWorld), "AActor::GetWorld", 6) ||
        !game.text.Contains(firstPc) || !MatchesAtCallable(firstPc, ParsePattern(kFirstPc), "UWorld::GetFirstPlayerController", 0x10)) {
        Log("[riddenhorse] the combat-set handler's head, GetWorld or GetFirstPlayerController differs");
        return false;
    }
    if (!MatchesAt(combatHandler + kCombatTailFromHandler, ParsePattern(kCombatTail)) ||
        RipTarget(combatHandler + kCombatTailFromHandler + kCombatTailWorldCall, 1, 5) != d.getWorld) {
        Log("[riddenhorse] the combat-set handler's second GetWorld call differs");
        return false;
    }
    d.combatSite2 = combatHandler + kCombatTailFromHandler + kCombatTailWorldCall;
    if (!MatchesAt(d.handler + kHeadPlayWorld, ParsePattern(kPlayWorldRead))) {
        Log("[riddenhorse] Destroy_Actor's play-world read differs");
        return false;
    }
    d.engine = RipTarget(d.handler + kHeadPlayWorld, 3, 7);
    d.playWorld = RipTarget(d.handler + kHeadPlayWorld + 9, 1, 5);
    if (!game.data.Contains(d.engine) && !game.rdata.Contains(d.engine)) {
        Log("[riddenhorse] GEngine outside the data");
        return false;
    }
    d.pcPawnOff = kCtrlPawn;  // for the log lines only
    // the actor-value part (sites 5-8) is optional (review S2-2): when the game's code differs there, sites 1-4 still install
    if (!DiscoverActorValues(game, &d)) {
        d.avSite = d.avSite2 = d.avSite3 = d.avEncSite = nullptr;
        d.avSet = d.avChanged = d.avEnc = nullptr;
        d.avCompOff = 0;
    }
    *out = d;
    return true;
}

bool InstallRiddenHorseRemovalFix(bool beforeGameCode, bool enabled)
{
    if (s.installed) {  // a half install (a call not written) stays off
        s.on.store(enabled && !s.half);
        return !s.half;
    }
    if (!beforeGameCode) return Fail("only installed while the game starts");
    RiddenHorseInfo d{};
    if (!RiddenHorseRemovalDiscover(Game(), &d)) return Fail("code not found");
    if (!s.fname) s.fname = reinterpret_cast<FNameFn>(FindFNameCtor());
    if (!s.fname) return Fail("FName's constructor not found");
    // sites: 0 Destroy_Actor, 1 travel, 2-3 combat set, 4-7 the actor-value part (only when found: review S2-2)
    constexpr int kMaxSites = 8;
    const int nSites = d.avSite ? 8 : 4;
    uint8_t* const stub = AllocNearGame(kMaxSites * kStubSize);
    if (!stub) return Fail("no memory near the game's code");
    BuildStub(stub, reinterpret_cast<const void*>(&Wrap));
    BuildJump(stub + kStubSize, reinterpret_cast<const void*>(&TravelWrap));
    BuildCombatStub(stub + 2 * kStubSize, reinterpret_cast<const void*>(&CombatWorld));
    BuildJump(stub + 4 * kStubSize, reinterpret_cast<const void*>(&AvSet));
    BuildJump(stub + 5 * kStubSize, reinterpret_cast<const void*>(&AvChanged));
    BuildJump(stub + 6 * kStubSize, reinterpret_cast<const void*>(&AvEnc));
    DWORD old;
    if (!VirtualProtect(stub, kMaxSites * kStubSize, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, kMaxSites * kStubSize);
    uint8_t* const sites[kMaxSites] = {d.site, d.travelSite, d.combatSite, d.combatSite2, d.avSite, d.avSite2, d.avSite3, d.avEncSite};
    const uint8_t* const origs[kMaxSites] = {d.destroy, d.routeEndPlay, d.getWorld, d.getWorld, d.avSet, d.avSet, d.avChanged, d.avEnc};
    // both of the combat-set handler's GetWorld calls go to the one CombatWorld stub (+2 * kStubSize); slot 3 is unused; both
    // value-set calls go to the AvSet jump (slot 4); the post-loop broadcast call to AvChanged (slot 5); the encumbrance
    // handler's tail jump (E9, the only jmp site) to AvEnc (slot 6); slot 7 is unused
    static const int kSlot[kMaxSites] = {0, 1, 2, 2, 4, 4, 5, 6};
    static const uint8_t kOp[kMaxSites] = {0xE8, 0xE8, 0xE8, 0xE8, 0xE8, 0xE8, 0xE8, 0xE9};
    uint8_t patch[kMaxSites][5], back[kMaxSites][5];
    for (int k = 0; k < nSites; ++k) {
        const int64_t rel = (stub + kSlot[k] * kStubSize) - (sites[k] + 5), o = origs[k] - (sites[k] + 5);
        if (rel != static_cast<int32_t>(rel) || o != static_cast<int32_t>(o)) {
            FreeOwnCode(stub);
            return Fail("stub out of reach");
        }
        const int32_t r32 = static_cast<int32_t>(rel), o32 = static_cast<int32_t>(o);
        patch[k][0] = back[k][0] = kOp[k];
        memcpy(patch[k] + 1, &r32, 4);
        memcpy(back[k] + 1, &o32, 4);
    }
    s.d = d;
    s.destroy = reinterpret_cast<DestroyFn>(d.destroy);
    s.request = reinterpret_cast<RequestFn>(d.request);
    s.weakGet = reinterpret_cast<WeakGetFn>(d.weakGet);
    s.dockClass = reinterpret_cast<ClassFn>(d.dockClass);
    s.horseClass = reinterpret_cast<ClassFn>(d.horseClass);
    g_routeEndPlay = reinterpret_cast<RouteEndPlayFn>(d.routeEndPlay);
    g_getWorld = reinterpret_cast<GetWorldFn>(d.getWorld);
    g_playWorld = reinterpret_cast<PlayWorldFn>(d.playWorld);
    g_engine = reinterpret_cast<void**>(d.engine);
    g_avSet = reinterpret_cast<AvSetFn>(d.avSet);
    g_avChanged = reinterpret_cast<AvChangedFn>(d.avChanged);
    g_avEnc = reinterpret_cast<AvEncFn>(d.avEnc);
    s.on.store(enabled);
    static const char* const kWhat[kMaxSites] = {"the handler's call", "the seamless travel's call", "the combat-set handler's call",
                                                 "the combat-set handler's second call", "Update_OneActorValue's call",
                                                 "Update_AllActorValues' call", "Update_AllActorValues' call after its loop",
                                                 "Update_EquippedEncumbrance's jump"};
    for (int k = 0; k < nSites; ++k) {
        const bool fail = (k == 1 && g_testFailTravelWrite) || !WriteCode(sites[k], patch[k]);
        if (!fail) continue;
        bool restored = true;
        for (int m = k - 1; m >= 0; --m)
            if ((m == 0 && g_testFailRestore) || !WriteCode(sites[m], back[m])) restored = false;
        if (restored) {
            FreeOwnCode(stub);
            char why[96];
            snprintf(why, sizeof why, "could not write %s", kWhat[k]);
            return Fail(why);
        }
        // a call could not be put back and still reaches our stub: the stubs stay, with the fix off (every hook then
        // calls the game's function exactly as stock)
        s.on.store(false);
        s.d.stub = stub;
        s.half = true;
        s.installed = true;
        Log("[riddenhorse] could not write %s and could not put the earlier calls back: the stubs stay with the fix off (the "
            "game's functions as stock); RiddenHorseRemovalFix not installed", kWhat[k]);
        return false;
    }
    s.d.stub = stub;
    s.installed = true;
    const uint8_t* const b = Game().base;
    char av[200];
    if (d.avSite)
        snprintf(av, sizeof av, "the actor-value calls exe+0x%llX / exe+0x%llX / exe+0x%llX and jump exe+0x%llX (component +0x%X)",
                 static_cast<unsigned long long>(d.avSite - b), static_cast<unsigned long long>(d.avSite2 - b),
                 static_cast<unsigned long long>(d.avSite3 - b), static_cast<unsigned long long>(d.avEncSite - b), d.avCompOff);
    else
        snprintf(av, sizeof av, "the actor-value part not installed (its code not found)");
    Log("[riddenhorse] Destroy_Actor exe+0x%llX (AActor::Destroy call exe+0x%llX, Controller +0x%X); dismount command's handler "
        "exe+0x%llX (docking component +0x%X, state +0x%X, dock actor +0x%X), request exe+0x%llX, horse class getter "
        "exe+0x%llX; the seamless travel's RouteEndPlay call exe+0x%llX; the combat-set handler's GetWorld call exe+0x%llX; "
        "%s: installed (%s)",
        static_cast<unsigned long long>(d.handler - b), static_cast<unsigned long long>(d.site - b), d.ctrlOff,
        static_cast<unsigned long long>(d.quick - b), d.compOff, d.stateOff, d.weakOff,
        static_cast<unsigned long long>(d.request - b), static_cast<unsigned long long>(d.horseClass - b),
        static_cast<unsigned long long>(d.travelSite - b), static_cast<unsigned long long>(d.combatSite - b), av,
        enabled ? "on" : "off");
    return true;
}

void SetRiddenHorseRemovalFix(bool enabled)
{
    if (s.installed && !s.half) s.on.store(enabled, std::memory_order_relaxed);  // a half install stays off
}
void RiddenHorseTestFailInstall(bool travelWrite, bool restore)
{
    g_testFailTravelWrite = travelWrite;
    g_testFailRestore = restore;
}
void RiddenHorseTestUninstall()
{
    if (!s.installed) return;
    if (s.d.site && s.d.destroy) {
        uint8_t orig[5]{0xE8};
        const int32_t o = static_cast<int32_t>(s.d.destroy - (s.d.site + 5));
        memcpy(orig + 1, &o, 4);
        WriteCode(s.d.site, orig);
    }
    if (s.d.travelSite && s.d.routeEndPlay) {
        uint8_t orig[5]{0xE8};
        const int32_t o = static_cast<int32_t>(s.d.routeEndPlay - (s.d.travelSite + 5));
        memcpy(orig + 1, &o, 4);
        WriteCode(s.d.travelSite, orig);
    }
    for (uint8_t* site : {s.d.combatSite, s.d.combatSite2})
        if (site && s.d.getWorld) {
            uint8_t orig[5]{0xE8};
            const int32_t o = static_cast<int32_t>(s.d.getWorld - (site + 5));
            memcpy(orig + 1, &o, 4);
            WriteCode(site, orig);
        }
    for (uint8_t* site : {s.d.avSite, s.d.avSite2})
        if (site && s.d.avSet) {
            uint8_t orig[5]{0xE8};
            const int32_t o = static_cast<int32_t>(s.d.avSet - (site + 5));
            memcpy(orig + 1, &o, 4);
            WriteCode(site, orig);
        }
    const struct {
        uint8_t* site;
        const uint8_t* target;
        uint8_t op;
    } avBack[] = {{s.d.avSite3, s.d.avChanged, 0xE8}, {s.d.avEncSite, s.d.avEnc, 0xE9}};
    for (const auto& a : avBack)
        if (a.site && a.target) {
            uint8_t orig[5]{a.op};
            const int32_t o = static_cast<int32_t>(a.target - (a.site + 5));
            memcpy(orig + 1, &o, 4);
            WriteCode(a.site, orig);
        }
    s.half = false;
    s.installed = false;
    s.on.store(false);
    s.d = RiddenHorseInfo{};
}

bool RiddenHorseRemovalState(RiddenHorseInfo* out, RiddenHorseStats* stats)
{
    if (out) *out = s.d;
    if (stats) {
        stats->calls = g_calls.load();
        stats->player = g_player.load();
        stats->requested = g_requested.load();
        stats->swapped = g_swapped.load();
        stats->kept = g_kept.load();
        stats->travelChecks = g_travelEnds.load();
        stats->worldless = g_worldless.load();
        stats->travelRequests = g_travelRequests.load();
        stats->avSkipped = g_avSkipped.load();
    }
    return s.installed && !s.half;
}

void LogRiddenHorseRemovalStats()
{
    // a kept case: whether the game's undock gave the player controller back to the rider since (a diagnostic read on the
    // monitor thread, through exception-safe reads; the objects may be gone)
    uint8_t* const pc = g_keptPc.exchange(nullptr);
    uint8_t* const rider = g_keptRider.exchange(nullptr);
    if (pc) {
        uint8_t* const pawn = Ptr(pc, kCtrlPawn);
        Log("[riddenhorse] after the skipped Destroy: the player controller %p %s (its pawn %p, the rider %p)", pc,
            !Alive(pc) ? "is gone" : pawn && pawn == rider ? "possesses the rider again" : "still does not possess the rider",
            pawn, rider);
    }
    const uint64_t player = g_player.load(std::memory_order_relaxed), travel = g_travelEnds.load(std::memory_order_relaxed);
    if (!s.installed || (player == g_loggedPlayer && travel == g_travelLogged)) return;
    g_loggedPlayer = player;
    g_travelLogged = travel;
    Log("[riddenhorse] horses with the player controller ended by a seamless travel: %llu (undock requests %llu, the player "
        "controller back on the rider %llu)",
        static_cast<unsigned long long>(travel), static_cast<unsigned long long>(g_travelRequests.load()),
        static_cast<unsigned long long>(g_travelSwapped.load()));
    if (g_worldless.load()) Log("[riddenhorse] combat-set updates for pawns without a world, the play world used: %llu",
                                static_cast<unsigned long long>(g_worldless.load()));
    if (g_avSkipped.load()) Log("[riddenhorse] actor-value / encumbrance updates for pawns whose actor-value component is gone, skipped: %llu",
                                static_cast<unsigned long long>(g_avSkipped.load()));
    Log("[riddenhorse] ridden horses removed with the player controller on them: %llu (undock requests %llu; the horse's own "
        "controller destroyed %llu; the player controller's Destroy skipped %llu); Destroy_Actor destroys so far %llu",
        static_cast<unsigned long long>(player), static_cast<unsigned long long>(g_requested.load()),
        static_cast<unsigned long long>(g_swapped.load()), static_cast<unsigned long long>(g_kept.load()),
        static_cast<unsigned long long>(g_calls.load()));
}

// ---- self-test hooks ----
void RiddenHorseTestSetup(const RiddenHorseTestFakes* f)
{
    if (!f) return;
    s.destroy = reinterpret_cast<DestroyFn>(f->destroy);
    s.request = reinterpret_cast<RequestFn>(f->request);
    s.weakGet = reinterpret_cast<WeakGetFn>(f->weakGet);
    s.dockClass = reinterpret_cast<ClassFn>(f->dockClass);
    s.horseClass = reinterpret_cast<ClassFn>(f->horseClass);
    s.fname = reinterpret_cast<FNameFn>(f->fname);
    if (f->routeEndPlay) g_routeEndPlay = reinterpret_cast<RouteEndPlayFn>(f->routeEndPlay);
    s.d.ctrlOff = f->ctrlOff;
    s.d.pcPawnOff = kCtrlPawn;
    s.d.compOff = f->compOff;
    s.d.weakOff = f->weakOff;
    s.d.stateOff = f->stateOff;
    s.namesTried = false;
    s.riderTried = false;
    s.riderOff = 0;
    s.on.store(f->on);
}
bool RiddenHorseTestWrap(void* ctrl, void* pawn) { return Wrap(static_cast<uint8_t*>(ctrl), false, true, static_cast<uint8_t*>(pawn)); }
size_t RiddenHorseTestBuildStub(uint8_t* out, const void* target)
{
    BuildStub(out, target);
    return 17;
}
const void* RiddenHorseTestWrapAddress() { return reinterpret_cast<const void*>(&Wrap); }
void RiddenHorseTestTravel(void* actor, uint32_t reason) { TravelWrap(static_cast<uint8_t*>(actor), reason); }
void* RiddenHorseTestCombatWorld(void* actor, bool add) { return CombatWorld(static_cast<uint8_t*>(actor), add ? 1 : 0); }
size_t RiddenHorseTestBuildCombatStub(uint8_t* out, const void* target)
{
    BuildCombatStub(out, target);
    return 17;
}
void RiddenHorseTestWorldFakes(void* getWorld, void* playWorld, void** engine)
{
    g_getWorld = reinterpret_cast<GetWorldFn>(getWorld);
    g_playWorld = reinterpret_cast<PlayWorldFn>(playWorld);
    g_engine = engine;
}
const void* RiddenHorseTestTravelAddress() { return reinterpret_cast<const void*>(&TravelWrap); }
uint8_t RiddenHorseTestAvSet(void* comp, uint32_t av, const float* values) { return AvSet(static_cast<uint8_t*>(comp), av, values); }
void RiddenHorseTestAvFake(void* avSet) { g_avSet = reinterpret_cast<AvSetFn>(avSet); }
const void* RiddenHorseTestAvSetAddress() { return reinterpret_cast<const void*>(&AvSet); }
void RiddenHorseTestAvChanged(void* comp) { AvChanged(static_cast<uint8_t*>(comp)); }
uint8_t RiddenHorseTestAvEnc(void* comp, float value) { return AvEnc(static_cast<uint8_t*>(comp), value); }
void RiddenHorseTestAvFakes2(void* avChanged, void* avEnc)
{
    g_avChanged = reinterpret_cast<AvChangedFn>(avChanged);
    g_avEnc = reinterpret_cast<AvEncFn>(avEnc);
}
const void* RiddenHorseTestAvChangedAddress() { return reinterpret_cast<const void*>(&AvChanged); }
const void* RiddenHorseTestAvEncAddress() { return reinterpret_cast<const void*>(&AvEnc); }

}  // namespace opf
