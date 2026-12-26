// WaterVolumeDryGroundFix: no swimming and no splash on dry ground inside a water volume (game bug, issue #64, S-122).
//
// Adopted from pull request #75 by luisAzcuaga (the cause, the Tamriel survey, the design and the code of the inland rule;
// the Skingrad place was found by Hexaae), with the changes of our reviews (workers pr75rev, pr75fixrev) and ports (workers
// pr75fix, pr75fix2, 2026-12-09): default 0 in the public ini until a release; the Bounds offset (+0x108) pinned on
// USceneComponent::UpdateBounds' store; every vtable slot that is patched must sit 0x18 bytes after one common GetGravityZ
// (APhysicsVolume's virtual block), else nothing is patched; characters only; a second rule for shallow ground at the sea's
// level (the road from Water's Edge to the Stendarr wayshrine). Verified in game against our own save-free stock repro of the places, key off and on.
//
// The remaster marks "water" for gameplay with VWaterVolume actors (physics volumes with the water flag) and draws water
// with Water plugin actors (AWaterBody: lake, river, ocean). The two do not always cover the same ground. In Tamriel
// (build 19115871) the volume of the pond north-west of Skingrad is a box over the whole exterior cell (-18, 3) up to the
// pond's height, and the road beside the town wall is a little lower than that height; the volume of the lake east of the
// Imperial City reaches at least 750 units south of the lake into cell (19, 16), over a meadow about 100 units lower than
// its top. At the sea's level the sea's volume (top at 0) lies a few units over the ground of the shore road between Water's
// Edge and the Wayshrine of Stendarr, where no water is drawn. There the game takes a character for one in water.
// Both also happen without OblivionPerfFix. Measurements: issue #64 and our findings (pr75repro, pr75we, pr75fix2).
//
// How the game decides (code read, pr75fix2): the movement component's immersion function (vtable +0xCA0, exe+0x481A2E0,
// UE's ImmersionDepth with the Altar splash added) runs every movement update. If the character's physics volume has the
// water flag it measures how much of the capsule is below the volume's top (its brush's line trace from the capsule's top
// to its bottom) into +0x1238; the splash (exe+0x47FFAF0) posts char_fol_water_splash whenever that depth is above 0 and the
// character is fast enough, and the swim mode follows the same depth. The physics volume is chosen by the engine when the
// capsule's overlaps are updated: among the volumes it overlaps, the one of highest priority whose virtual
// APhysicsVolume::IsOverlapInVolume(component) (exe+0x3586200; vtable slot +0x758) answers true: true when the volume acts
// on contact (flag byte +0x2DC, bit 1) or the component's place (ComponentToWorld translation +0x280) is inside the volume's
// root component's (+0x1A0) collision. (The water line, +0x1230 from FindWaterLine, is not part of this: its only readers
// are the master acrobat's jump off water and Water Walking.)
//
// The fix: the .rdata slots that hold that function (the vtables of the physics volume classes, which all inherit it) get
// a hook that calls the game's function and changes a "true" to "false" only for a character's capsule (the component is
// the capsule of its owner, a Character, and its movement component's updated component) in a water volume (flag byte
// +0x2DC bit 0) of the world L_Tamriel (volume -> outer level -> outer world, by name), when one of two rules holds:
//   1. dry box (PR #75): the volume's top (its root component's Bounds, USceneComponent +0x108 origin / +0x120 extent) is
//      above sea level (more than 100 uu: the 36 surveyed volumes of ponds and lakes), the capsule's overlap list
//      (UPrimitiveComponent's TArray<FOverlapInfo> at +0x3B8, count +0x3C0, 0xF0 bytes each, the other component's weak
//      pointer at +0xD8; UPrimitiveComponent's GetOverlappingComponents exe+0x30349A0 reads it so) names the volume's own
//      root component, and no entry of that list belongs to a water body actor (the entry's component -> owner +0xA8 ->
//      class chain has "WaterBody"): in drawn water a capsule overlaps the body's collision (LakeCollisionComponent in a
//      lake), on the dry ground it does not. Covers standing, walking, riding and jumping inside the box;
//   2. sea-level band (pr75fix2, pr75fix3): the volume's top is at sea level (at most 100 uu: the sea's volume, with Lake
//      Rumare, the rivers and the coast), the character walks (MovementMode +0x221 is Walking) on a walkable floor
//      (CurrentFloor +0x428: bBlockingHit and bWalkableFloor; its contact point HitResult.ImpactPoint +0x460 within 150 uu
//      of the capsule's axis, so a floor from before a teleport is not used), the capsule's lowest point (ComponentToWorld
//      z +0x290 minus CapsuleHalfHeight +0x5C0 times the smallest axis of ComponentToWorld's scale +0x2A0, as the engine's
//      GetScaledCapsuleHalfHeight) lies less than kBand (2 uu) below the volume's top: the depth the game's immersion
//      function measures, slope-proof. Covers the shore road from Water's Edge to the Stendarr wayshrine and the grass by
//      Water's Edge, where the sea's box lies a hair above ground on which no water is drawn (measured: up to 1.94 uu of a
//      horse's capsule in the box there; visible shallow water at the Sideways Cave shore: 2.15 uu and more). A water body
//      test as rule 1's does not tell them apart (the river's collision is in the overlap list on that dry ground too; lab
//      key WaterVolumeDryGroundBandBody adds it). The cost: at a gentle sea-level shore, water thinner than that under a
//      walking character gives no splash. Swimming, falling, jumping and diving characters (no floor), anyone deeper in the
//      box, and inland lakes' shores keep the game's answer.
// Then the capsule is not in that volume for the engine: it keeps (or returns to) the volume it would have without it, so
// the character walks and the immersion function sees no water volume (no splash, no swim). Anything else is answered as
// the game does: components that are not a character's capsule (arrows, spells, items, bodies), other worlds, volumes that
// are not water, the sea's volume in deep water (Lake Rumare, the rivers, the sea).
//
// The offsets of rule 2 come from the engine's own reflection data in .rdata (the property tables of ACharacter,
// UMovementComponent, UCharacterMovementComponent, FFindFloorResult and FHitResult: name -> offset) and the walkable test
// `and eax,3 / cmp al,3` on +0x428 in the game's code; any of them not found: nothing is installed, one log line.
// Not identical to the stock game on purpose (a game bug fix, ini key WaterVolumeDryGroundFix, default 0 until a release,
// switchable live once installed at start-up; the slots are aligned 8-byte pointer writes).
// Start-up install: the function by byte pattern (once), the overlap list layout pinned on GetOverlappingComponents' loop
// (once; its call gives FWeakObjectPtr::Get), the pins, then the slots. The FName pool is found later by the monitor thread;
// until then the hook answers as the game does.
//
// Footsteps (worker s122step, 2026-12-12; Hexaae's report on PR #75 after 2.0.1: splashy steps still on the Skingrad pond
// road). The footstep notify asks the surface picker (exe+0x497F030) which surface the foot is on: water when the movement
// component's in-water flag (+0x122C, set from the physics volume, so the rules above clear it), or its virtual +0xC80
// (exe+0x47F4C90), or the walking-on-water flag (+0x123D, Water Walking only) says so; else a trace for the ground's
// physical material. +0xC80 is: not swimming, and in water (+0x122C), or, when bAddAboveWaterAcrobaticJumpDistanceAcceptance
// (+0x113C, set for the player) is on, the water line (+0x1230) between 0 and AcrobaticWaterJumpMaxDistanceAboveWaterPlane
// (+0x1140). The water line comes from FindWaterLine (exe+0x4819A90, each movement update): a trace down from 0.1 uu above
// the capsule's lowest point to the first water volume; 0 when that point is already inside one. So on the dry road dips of
// a dry box, with the capsule's feet in the box and its centre out of it (or the centre in and the rules above saying dry),
// the line is 0 and the step is a water step; on ground above the box's top the ground blocks the trace and the step is not.
// 2.0.1 left that reader alone (pr75fix2 found the line's other readers, the acrobat's jump off water and Water Walking,
// and none that makes a sound). The fix: the .rdata slots that hold +0xC80 (the movement component's vtables; each with
// +0xC70, exe+0x47F4DF0, two slots before it, else nothing is patched) get a hook that calls the game's function and, only
// for the surface picker's call (its return address, found by pattern), changes a "yes" to "no" when the in-water flag is
// clear (the "yes" came from the water line), the component is a character's movement component (its updated component is
// the character's capsule), and every water volume in the capsule's overlap list (an actor whose class chain has
// PhysicsVolume, the list naming its root, water flag) is dry ground for the capsule by rule 1 or 2 above, and there is at
// least one, each acting on contact (bPhysicsOnContact, flag bit 1: for such a volume the game's own inside test already
// judges the feet, so a feet-only overlap is one 2.0.1's rules were asked about; the Skingrad road's box and the sea act on
// contact; a volume that does not keeps the game's answer). Then the picker takes the ground's material as off the water,
// which picks both the footstep's sound and its foot effect (FootStepVFXBlueprintClass at +0x40 of the surface's entry). The overlap list is read when the picker runs
// (the animation's notifies, on the game thread, after the move; FindWaterLine itself runs inside the move's scoped update,
// before the overlaps are updated, which is why the line is not changed where it is made). Every other caller of +0xC80
// (the jump test, Blueprint) gets the game's answer; in real water (a water body around, the inside test true, deeper than
// the sea's band) the game's answer stands.
#include "common.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <intrin.h>

namespace opf {
namespace {

// APhysicsVolume::IsOverlapInVolume (exe+0x3586200), whole function to its first return:
//   40 57                    push rdi
//   48 83 EC 50              sub  rsp,50h
//   F6 81 DC 02 00 00 02     test byte [rcx+2DCh],2           ; acts on contact
//   48 8B FA                 mov  rdi,rdx
//   0F 85 B4 00 00 00        jne  -> true
//   0F 57 C0                 xorps xmm0,xmm0
//   48 89 5C 24 68           mov  [rsp+68h],rbx
//   48 8B 99 A0 01 00 00     mov  rbx,[rcx+1A0h]              ; root component
//   F2 0F 11 44 24 30 / 0F 11 44 24 20
//   48 85 DB / 0F 84 84 00 00 00                              ; no root -> true
//   E8 rel32                 call UPrimitiveComponent's class
//   48 8B 53 10 ... 75 61    the root's class is a primitive component's, else -> true
//   F3 0F 10 05 rel32 ... 0F 10 87 80 02 00 00 ... 0F 10 87 90 02 00 00   the component's place (+0x280, +0x290)
//   FF 90 D0 07 00 00        call [rax+7D0h]                  ; the root's distance to that place
//   84 C0 / 74 0E / F3 0F 10 44 24 60 / 0F 57 C9 / 0F 2E C1 / 74 0D      found and 0 -> true
//   48 8B 5C 24 68 / 32 C0 / 48 83 C4 50 / 5F / C3            false
constexpr char kIsOverlap[] =
    "40 57 48 83 EC 50 F6 81 DC 02 00 00 02 48 8B FA 0F 85 B4 00 00 00 0F 57 C0 48 89 5C 24 68 48 8B 99 A0 01 00 00 F2 0F 11 "
    "44 24 30 0F 11 44 24 20 48 85 DB 0F 84 84 00 00 00 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 6E 48 "
    "8B C8 48 8B 42 30 4C 39 04 C8 75 61 F3 0F 10 05 ?? ?? ?? ?? 4C 8D 4C 24 20 48 8B 03 4C 8D 44 24 60 F3 0F 11 44 24 60 48 "
    "8D 54 24 38 0F 10 87 80 02 00 00 48 8B CB 0F 11 44 24 38 0F 10 87 90 02 00 00 F2 0F 11 44 24 48 FF 90 D0 07 00 00 84 C0 "
    "74 0E F3 0F 10 44 24 60 0F 57 C9 0F 2E C1 74 0D 48 8B 5C 24 68 32 C0 48 83 C4 50 5F C3";

// UPrimitiveComponent::GetOverlappingComponents' loop (exe+0x30349F7 in the function exe+0x30349A0):
//   49 8B B7 B8 03 00 00     mov  rsi,[r15+3B8h]              ; OverlappingComponents data
//   49 63 87 C0 03 00 00     movsxd rax,dword [r15+3C0h]      ; count
//   4C 69 F8 F0 00 00 00     imul r15,rax,0F0h                ; one FOverlapInfo
//   4C 03 FE / 49 3B F7 / 0F 84 rel32
//   0F 1F 84 00 00 00 00 00
//   48 8D 8E D8 00 00 00     lea  rcx,[rsi+0D8h]              ; the other component's weak pointer
//   E8 rel32                 call FWeakObjectPtr::Get
constexpr char kOverlapLoop[] =
    "49 8B B7 B8 03 00 00 49 63 87 C0 03 00 00 4C 69 F8 F0 00 00 00 4C 03 FE 49 3B F7 0F 84 ?? ?? ?? ?? 0F 1F 84 00 00 00 00 "
    "00 48 8D 8E D8 00 00 00 E8";
constexpr size_t kOverlapLoopCall = 0x30;
// FWeakObjectPtr::Get (exe+0x1126290), its start (as render/water_rebuild_skip.cpp).
constexpr char kWeakGet[] = "44 8B 49 04 45 85 C9 74 44 8B 01 85 C0 78 3E 3B 05";
// USceneComponent::UpdateBounds (exe+0x308FA2B and an inlined copy; the same pattern as physics/water_line_gate.cpp):
// Bounds = CalcBounds(ComponentToWorld), stored at +0x108 (origin), +0x120 (extent): pins kBoundsOriginZ / kBoundsExtentZ.
constexpr char kBounds[] =
    "F6 83 A2 01 00 00 01 75 ?? 48 8B 03 4C 8D 83 60 02 00 00 48 8D 54 24 20 48 8B CB FF 90 68 05 00 00 0F 10 00 0F 11 83 "
    "08 01 00 00 0F 10 48 10 0F 11 8B 18 01 00 00 0F 10 40 20 0F 11 83 28 01 00 00";
// CurrentFloor.IsWalkableFloor() in the character movement code (exe+0x2FD4051, exe+0x2FE93B6): bBlockingHit (bit 0) and
// bWalkableFloor (bit 1) of the bit field at +0x428:  8B 87 28 04 00 00  mov eax,[rdi+428h] / 83 E0 03 and eax,3 / 3C 03 cmp al,3
constexpr char kWalkable[] = "8B 87 28 04 00 00 83 E0 03 3C 03 75";
// The vtable structure check: in APhysicsVolume's virtual block (UE 5.3 declaration order GetGravityZ, ActorEnteredVolume,
// ActorLeavingVolume, IsOverlapInVolume) GetGravityZ sits 3 slots (0x18 bytes) before IsOverlapInVolume. Every .rdata qword
// that holds the inside test must have the same code pointer there (build 19115871: 5 vtables, GetGravityZ exe+0x357B490).
constexpr size_t kGravitySlotBack = 3;
constexpr size_t kVolFlags = 0x2DC, kVolRoot = 0x1A0;           // APhysicsVolume: flag byte (bit 0 water), AActor root
constexpr size_t kObjClass = 0x10, kObjOuter = 0x20;            // UObjectBase
constexpr size_t kSuper = 0x40;                                 // UStruct::SuperStruct
constexpr size_t kOverlaps = 0x3B8, kOverlapsNum = 0x3C0;       // UPrimitiveComponent::OverlappingComponents
constexpr size_t kOverlapSize = 0xF0, kOverlapComponent = 0xD8;
constexpr size_t kComponentOwner = 0xA8;                        // UActorComponent's owner (render/water_rebuild_skip.cpp)
constexpr size_t kBoundsOriginZ = 0x118, kBoundsExtentZ = 0x130;  // USceneComponent::Bounds (FBoxSphereBounds at +0x108)
// rule 2 (pinned by the reflection tables, kPins): ACharacter, UMovementComponent, UCharacterMovementComponent
constexpr size_t kCharMovement = 0x328, kCharCapsule = 0x330;   // ACharacter::CharacterMovement, CapsuleComponent
constexpr size_t kUpdated = 0xB8;                               // UMovementComponent::UpdatedComponent
constexpr size_t kMode = 0x221;                                 // UCharacterMovementComponent::MovementMode (uint8)
constexpr size_t kFloor = 0x428, kFloorHit = 0x10, kImpactPoint = 0x28;  // CurrentFloor, its HitResult, FHitResult::ImpactPoint
constexpr size_t kFloorImpactZ = kFloor + kFloorHit + kImpactPoint + 0x10;  // +0x470 (a double: FVector z)
constexpr size_t kComponentZ = 0x290;                           // ComponentToWorld translation z (the inside test's own read)
constexpr size_t kComponentScale = 0x2A0;                       // ComponentToWorld Scale3D (doubles), after the translation
constexpr size_t kHalfHeight = 0x5C0;                           // UCapsuleComponent::CapsuleHalfHeight (float)
constexpr uint8_t kWalking = 1;                                 // EMovementMode
constexpr double kMinTop = 100.0;                               // uu above the sea's level (the lowest surveyed pond: 714)
constexpr double kBand = 2.0;                                   // uu of the capsule in the sea's box at most (see SetWaterVolumeDryGroundShallow)
constexpr double kFloorNear = 150.0;                            // uu: the floor's contact this close to the capsule's axis
constexpr int32_t kMaxOverlaps = 4096;
constexpr int kMaxSlots = 32;
constexpr char kWorldName[] = "L_Tamriel";
constexpr char kWaterBodyClass[] = "WaterBody";
constexpr char kCharacterClass[] = "Character";
constexpr char kPhysicsVolumeClass[] = "PhysicsVolume";

// Footsteps (s122step). The movement component's +0xC80 (exe+0x47F4C90), whole function: not swimming (+0x628) and (in
// water +0x122C, or with +0x113C the water line +0x1230 in [0, +0x1140]):
constexpr char kNearWater[] =
    "40 53 48 83 EC 20 48 8B 01 48 8B D9 FF 90 28 06 00 00 84 C0 75 35 80 BB 3C 11 00 00 00 0F B6 83 2C 12 00 00 74 27 84 C0 "
    "75 19 F3 0F 10 8B 30 12 00 00 0F 57 C0 0F 2F C8 72 11 0F 2F 8B 40 11 00 00 77 08 B0 01 48 83 C4 20 5B C3 32 C0 48 83 C4 "
    "20 5B C3";
// +0xC70 (exe+0x47F4DF0), two slots before +0xC80 in every movement component vtable that holds it (structure check):
// swimming (+0x628) and the immersion depth +0x1238 above +0x1134.
constexpr char kDeepWater[] =
    "40 53 48 83 EC 20 48 8B 01 48 8B D9 FF 90 28 06 00 00 84 C0 74 19 F3 0F 10 83 34 11 00 00 0F 2F 83 38 12 00 00 76 08 B0 "
    "01 48 83 C4 20 5B C3 32 C0";
constexpr size_t kDeepSlotBack = 2;
// The surface picker exe+0x497F030 from its movement component read (exe+0x497F058) to its water test: the component of the
// pawn (+0x328), its class check, then `cmp byte [rbx+122Ch],0 / jne water / call [rax+0C80h] / test al,al / jne water /
// cmp [rbx+123Dh],al / je trace`. The call returns to kSurfaceRet bytes after the pattern's start.
constexpr char kSurface[] =
    "48 8B 9A 28 03 00 00 49 8B F0 48 8B FA 48 85 DB 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 "
    "38 7F ?? 48 8B C8 48 8B 42 30 4C 39 04 C8 75 ?? 80 BB 2C 12 00 00 00 75 18 48 8B 03 48 8B CB FF 90 80 0C 00 00 84 C0 75 "
    "08 38 83 3D 12 00 00 74";
constexpr size_t kSurfaceRet = 0x4E;
constexpr size_t kInWater = 0x122C;                             // the movement component's in-water flag (the volume's water bit)
constexpr int kMaxFootSlots = 8;

// The reflection pins: a property of that name with that offset (FGenericPropertyParams: NameUTF8 at +0, ArrayDim (1) at
// +0x30, Offset at +0x32; UE 5.3 UObject/UObjectGlobals.h) somewhere in .rdata.
struct Pin {
    const char* name;
    uint16_t offset;
};
constexpr Pin kPins[] = {{"CharacterMovement", kCharMovement}, {"CapsuleComponent", kCharCapsule}, {"UpdatedComponent", kUpdated},
                         {"MovementMode", kMode},             {"CurrentFloor", kFloor},          {"HitResult", kFloorHit},
                         {"ImpactPoint", kImpactPoint},       {"CapsuleHalfHeight", kHalfHeight}};
constexpr int kNumPins = static_cast<int>(sizeof kPins / sizeof kPins[0]);

using IsOverlapFn = bool (*)(const void* volume, const void* component);
using WeakGetFn = void* (*)(const void* weak);

struct State {
    uint8_t* fn = nullptr;             // the game's IsOverlapInVolume
    uint8_t* loop = nullptr;           // the pinned overlap loop
    WeakGetFn weakGet = nullptr;
    uint8_t* bounds = nullptr;         // the pinned UpdateBounds store
    uint8_t* walkable = nullptr;       // the pinned walkable-floor test
    void* gravity = nullptr;           // the common GetGravityZ (structure check)
    void** slots[kMaxSlots] = {};
    int numSlots = 0;
    // footsteps (s122step)
    uint8_t* nearFn = nullptr;         // +0xC80, the game's
    uint8_t* deepFn = nullptr;         // +0xC70 (structure check)
    uint8_t* surfaceRet = nullptr;     // the surface picker's return address from its +0xC80 call
    void** footSlots[kMaxFootSlots] = {};
    int numFootSlots = 0;
} g;
using NearWaterFn = bool (*)(const void* mover);
std::atomic<NearWaterFn> g_nearOrig{nullptr};
std::atomic<const uint8_t*> g_surfaceRet{nullptr};
std::atomic<bool> g_foot{true};      // lab key WaterVolumeDryGroundFoot (public: always with the key)
std::atomic<uint64_t> g_dryFoot{0};  // footstep surface answers changed
uint64_t g_dryFootLogged = 0;
std::atomic<bool> g_firstFootLogged{false};
std::atomic<uintptr_t> g_volumeClasses[16];
std::atomic<IsOverlapFn> g_orig{nullptr};
std::atomic<bool> g_enabled{false};
std::atomic<const uint8_t*> g_pool{nullptr};
std::atomic<double> g_shallow{kBand};
std::atomic<bool> g_bandBody{false};  // lab key WaterVolumeDryGroundBandBody: rule 2 also needs no water body around
std::atomic<uint64_t> g_dry{0};      // answers changed by rule 1 (dry box)
std::atomic<uint64_t> g_dryLow{0};   // answers changed by rule 2 (shallow ground)
uint64_t g_dryLogged = 0, g_dryLowLogged = 0;
std::atomic<bool> g_firstLogged{false}, g_firstLowLogged{false};
// class verdict caches: a UClass is 8-byte aligned, the low two bits carry the verdict (1 yes, 2 no)
std::atomic<uintptr_t> g_waterBodyClasses[16], g_characterClasses[16];
std::atomic<uint32_t> g_cacheNext{0};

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

// Whether the object's class is, or derives from, the class of that name.
bool ClassChainHas(const uint8_t* pool, const void* obj, const char* name, std::atomic<uintptr_t>* cache)
{
    const void* const cls = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + kObjClass);
    const uintptr_t key = reinterpret_cast<uintptr_t>(cls);
    if (!key || (key & 3)) return false;
    for (int i = 0; i < 16; ++i) {
        const uintptr_t e = cache[i].load(std::memory_order_acquire);
        if ((e & ~uintptr_t{3}) == key) return (e & 3) == 1;
    }
    bool has = false;
    const void* c = cls;
    for (int depth = 0; c && depth < 32; ++depth) {
        if (NameIs(pool, c, name)) {
            has = true;
            break;
        }
        c = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(c) + kSuper);
    }
    cache[g_cacheNext.fetch_add(1, std::memory_order_relaxed) & 15].store(key | (has ? 1u : 2u), std::memory_order_release);
    return has;
}

// The rules of the header. Read game objects the engine is using in this very call (game thread).
// A water volume (flag) of L_Tamriel: its top in *top.
bool TamrielWaterVolume(const uint8_t* pool, const uint8_t* volume, double* top)
{
    if (!(volume[kVolFlags] & 1)) return false;
    const void* const root = *reinterpret_cast<void* const*>(volume + kVolRoot);
    const uint8_t* const level = *reinterpret_cast<const uint8_t* const*>(volume + kObjOuter);
    if (!root || !level) return false;
    const uint8_t* const world = *reinterpret_cast<const uint8_t* const*>(level + kObjOuter);
    if (!world || !NameIs(pool, world, kWorldName)) return false;
    const uint8_t* const rootAt = static_cast<const uint8_t*>(root);
    *top = *reinterpret_cast<const double*>(rootAt + kBoundsOriginZ) + *reinterpret_cast<const double*>(rootAt + kBoundsExtentZ);
    return true;
}

// The character movement component whose updated component is this capsule, or nullptr (not a character's capsule).
const uint8_t* CharacterMover(const uint8_t* pool, const uint8_t* component)
{
    const uint8_t* const owner = *reinterpret_cast<const uint8_t* const*>(component + kComponentOwner);
    if (!owner || !ClassChainHas(pool, owner, kCharacterClass, g_characterClasses)) return nullptr;
    if (*reinterpret_cast<const uint8_t* const*>(owner + kCharCapsule) != component) return nullptr;
    const uint8_t* const mover = *reinterpret_cast<const uint8_t* const*>(owner + kCharMovement);
    if (!mover || *reinterpret_cast<const uint8_t* const*>(mover + kUpdated) != component) return nullptr;
    return mover;
}

// The capsule's overlap list: 1 = names the volume's root, 2 = has a water body's component (drawn water's collision),
// 4 = the list could not be read.
int Overlaps(const uint8_t* pool, const uint8_t* volume, const uint8_t* component)
{
    const void* const root = *reinterpret_cast<void* const*>(volume + kVolRoot);
    const uint8_t* const list = *reinterpret_cast<const uint8_t* const*>(component + kOverlaps);
    const int32_t num = *reinterpret_cast<const int32_t*>(component + kOverlapsNum);
    if (num == 0) return 0;
    if (!list || num < 0 || num > kMaxOverlaps) return 4;
    int r = 0;
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* const other = static_cast<const uint8_t*>(g.weakGet(list + i * kOverlapSize + kOverlapComponent));
        if (!other) continue;
        if (other == root) {
            r |= 1;
            continue;
        }
        const void* const owner = *reinterpret_cast<void* const*>(other + kComponentOwner);
        if (owner && ClassChainHas(pool, owner, kWaterBodyClass, g_waterBodyClasses)) return r | 2;  // drawn water here
    }
    return r;
}

// Rule 1: the capsule overlaps the volume's root and no water body's component.
bool DryBox(const uint8_t* pool, const uint8_t* volume, const uint8_t* component)
{
    return Overlaps(pool, volume, component) == 1;
}

// The capsule's lowest point (world z), as the engine's GetScaledCapsuleHalfHeight: half height times the smallest axis
// of the world scale. False when the scale is not a plain one (zero, negative, NaN or huge).
bool CapsuleBottom(const uint8_t* component, double* bottom)
{
    const double* const sc = reinterpret_cast<const double*>(component + kComponentScale);
    double s = fabs(sc[0]);
    if (fabs(sc[1]) < s) s = fabs(sc[1]);
    if (fabs(sc[2]) < s) s = fabs(sc[2]);
    if (!(s > 0.01 && s < 100.0)) return false;
    const float hh = *reinterpret_cast<const float*>(component + kHalfHeight);
    if (!(hh >= 0.0f && hh < 10000.0f)) return false;
    *bottom = *reinterpret_cast<const double*>(component + kComponentZ) - hh * s;
    return *bottom == *bottom;
}

// Rule 2: walking on a walkable floor found here (its contact point within kFloorNear of the capsule's centre,
// horizontally, so a floor left over from before a teleport is not used; the engine finds the floor after each move,
// before the overlaps), the capsule's lowest point less than the band below the volume's top, no water body around.
bool SeaBand(const uint8_t* pool, const uint8_t* mover, const uint8_t* volume, const uint8_t* component, double top,
             double* depth)
{
    if (mover[kMode] != kWalking) return false;
    if ((*reinterpret_cast<const uint32_t*>(mover + kFloor) & 3) != 3) return false;
    const double* const hit = reinterpret_cast<const double*>(mover + kFloorImpactZ - 0x10);  // ImpactPoint x, y, z
    const double* const at = reinterpret_cast<const double*>(component + kComponentZ - 0x10);  // the capsule's x, y, z
    const double dx = hit[0] - at[0], dy = hit[1] - at[1];
    if (!(dx * dx + dy * dy <= kFloorNear * kFloorNear)) return false;
    double bottom = 0.0;
    if (!CapsuleBottom(component, &bottom)) return false;
    *depth = top - bottom;
    if (!(*depth < g_shallow.load(std::memory_order_relaxed))) return false;
    return !g_bandBody.load(std::memory_order_relaxed) || !(Overlaps(pool, volume, component) & 6);
}

enum Verdict { kGame, kDryBox, kShallowGround };

Verdict Judge(const uint8_t* pool, const uint8_t* volume, const uint8_t* component, double* top, double* depth)
{
    if (!TamrielWaterVolume(pool, volume, top)) return kGame;
    const uint8_t* const mover = CharacterMover(pool, component);
    if (!mover) return kGame;
    if (*top > kMinTop && DryBox(pool, volume, component)) return kDryBox;
    if (*top <= kMinTop && SeaBand(pool, mover, volume, component, *top, depth)) return kShallowGround;  // the sea's volume only
    return kGame;
}


bool Hook(const void* volume, const void* component)
{
    const bool in = g_orig.load(std::memory_order_relaxed)(volume, component);
    if (!in || !component || !g_enabled.load(std::memory_order_relaxed)) return in;
    const uint8_t* const pool = g_pool.load(std::memory_order_acquire);
    if (!pool) return in;
    const uint8_t* const vol = static_cast<const uint8_t*>(volume);
    const uint8_t* const comp = static_cast<const uint8_t*>(component);
    double top = 0.0, depth = 0.0;
    const Verdict v = Judge(pool, vol, comp, &top, &depth);
    if (v == kGame) return in;
    const double* const at = reinterpret_cast<const double*>(comp + 0x280);
    if (v == kDryBox) {
        g_dry.fetch_add(1, std::memory_order_relaxed);
        if (!g_firstLogged.load(std::memory_order_relaxed) && !g_firstLogged.exchange(true))
            Log("[drywater] first character inside a water volume of %s without a water body around it (volume %p, at %.0f, "
                "%.0f, %.0f): not in water", kWorldName, volume, at[0], at[1], at[2]);
    } else {
        g_dryLow.fetch_add(1, std::memory_order_relaxed);
        if (!g_firstLowLogged.load(std::memory_order_relaxed) && !g_firstLowLogged.exchange(true))
            Log("[drywater] first character walking with %.1f uu of its capsule in the sea's water volume in %s (volume %p, "
                "top %.1f, at %.0f, %.0f, %.0f): not in water", depth, kWorldName, volume, top, at[0], at[1], at[2]);
    }
    return false;
}

// Footsteps: the capsule's overlap list names at least one water volume (its root), and every one of them acts on contact
// (as the Skingrad pond road's box and the sea's do) and is dry ground for the capsule by rule 1 or 2. Lab: *seen / *dryN
// get the counts.
bool FootOnDryVolume(const uint8_t* pool, const uint8_t* comp, int* seen = nullptr, int* dryN = nullptr)
{
    const uint8_t* const list = *reinterpret_cast<const uint8_t* const*>(comp + kOverlaps);
    const int32_t num = *reinterpret_cast<const int32_t*>(comp + kOverlapsNum);
    if (!list || num <= 0 || num > kMaxOverlaps) return false;
    int water = 0, dry = 0;
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* const other = static_cast<const uint8_t*>(g.weakGet(list + i * kOverlapSize + kOverlapComponent));
        if (!other) continue;
        const uint8_t* const owner = *reinterpret_cast<const uint8_t* const*>(other + kComponentOwner);
        if (!owner || *reinterpret_cast<const uint8_t* const*>(owner + kVolRoot) != other) continue;
        if (!ClassChainHas(pool, owner, kPhysicsVolumeClass, g_volumeClasses) || !(owner[kVolFlags] & 1)) continue;
        ++water;
        // A volume that does not act on contact (bPhysicsOnContact, bit 1) puts a character in it only with the capsule's
        // centre inside, so for a feet-only overlap 2.0.1's rules were never asked: the game's answer (s122stepfix).
        if (!(owner[kVolFlags] & 2)) break;
        double top = 0.0, depth = 0.0;
        if (Judge(pool, owner, comp, &top, &depth) == kGame) break;  // a water volume that is water for it: the game's answer
        ++dry;
    }
    if (seen) *seen = water;
    if (dryN) *dryN = dry;
    return water > 0 && dry == water;
}

// The rule for one +0xC80 answer (the hook below; the self-test calls it with its own return address).
bool NearWaterAnswer(const void* moverV, bool in, const void* ret)
{
    if (ret != g_surfaceRet.load(std::memory_order_relaxed) || !moverV) return in;  // only the surface picker's call
    const uint8_t* const mover = static_cast<const uint8_t*>(moverV);
    if (!in) return in;
    if (!g_enabled.load(std::memory_order_relaxed)) return in;
    if (mover[kInWater]) return in;  // in a water volume for the game: its answer
    const uint8_t* const pool = g_pool.load(std::memory_order_acquire);
    if (!pool) return in;
    const uint8_t* const comp = *reinterpret_cast<const uint8_t* const*>(mover + kUpdated);
    if (!comp || CharacterMover(pool, comp) != mover) return in;
    int seen = 0, dryN = 0;
    const bool dry = FootOnDryVolume(pool, comp, &seen, &dryN);
    if (!dry) return in;
    g_dryFoot.fetch_add(1, std::memory_order_relaxed);
    if (!g_firstFootLogged.load(std::memory_order_relaxed) && !g_firstFootLogged.exchange(true)) {
        const double* const at = reinterpret_cast<const double*>(comp + 0x280);
        Log("[drywater] first footstep of a character with its feet in a water volume that is dry ground for it (at %.0f, %.0f, "
            "%.0f): the ground's surface, not water", at[0], at[1], at[2]);
    }
    return false;
}

bool NearWaterHook(const void* mover)
{
    const bool in = g_nearOrig.load(std::memory_order_relaxed)(mover);
    return NearWaterAnswer(mover, in, _ReturnAddress());
}

// Footsteps part: +0xC80 by pattern, +0xC70 two slots before every .rdata slot that holds it, the surface picker's call.
bool DiscoverFoot(const GameModule& game, State* d, const char** why)
{
    const auto nears = FindAll(game.text, ParsePattern(kNearWater));
    const auto deeps = FindAll(game.text, ParsePattern(kDeepWater));
    const auto sites = FindAll(game.text, ParsePattern(kSurface));
    if (nears.size() != 1 || deeps.size() != 1) {
        *why = "the movement component's water tests (+0xC80 / +0xC70) were not found once";
        return false;
    }
    if (sites.size() != 1) {
        *why = "the footstep surface picker's water test was not found once";
        return false;
    }
    d->nearFn = nears[0];
    d->deepFn = deeps[0];
    d->surfaceRet = sites[0] + kSurfaceRet;
    d->numFootSlots = 0;
    int found = 0;
    for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
        if (*p != d->nearFn && *p != reinterpret_cast<void*>(&NearWaterHook)) continue;
        if (reinterpret_cast<uint8_t*>(p) - kDeepSlotBack * 8 < game.rdata.begin ||
            p[-static_cast<ptrdiff_t>(kDeepSlotBack)] != d->deepFn) {
            *why = "a vtable slot that holds +0xC80 does not have +0xC70 two slots before it";
            return false;
        }
        if (found < kMaxFootSlots) d->footSlots[found] = p;
        ++found;
    }
    if (found == 0 || found > kMaxFootSlots) {
        *why = found ? "more vtable slots hold +0xC80 than expected" : "no vtable slot holds +0xC80";
        return false;
    }
    d->numFootSlots = found;
    return true;
}

// Installs the footsteps part (after the volume part). Not found: one log line, the volume part stays.
void InstallFoot(const GameModule& game)
{
    if (g.numFootSlots) return;
    State d{};
    const char* why = "";
    if (!DiscoverFoot(game, &d, &why)) {
        Log("[drywater] %s: the footstep part of WaterVolumeDryGroundFix not installed", why);
        return;
    }
    g_nearOrig.store(reinterpret_cast<NearWaterFn>(d.nearFn));
    g_surfaceRet.store(d.surfaceRet);
    g.nearFn = d.nearFn;
    g.deepFn = d.deepFn;
    g.surfaceRet = d.surfaceRet;
    for (int i = 0; i < d.numFootSlots; ++i) g.footSlots[i] = d.footSlots[i];
    for (int i = 0; i < d.numFootSlots; ++i) {
        if (*d.footSlots[i] == reinterpret_cast<void*>(&NearWaterHook)) continue;
        if (!WritePointer(d.footSlots[i], reinterpret_cast<void*>(&NearWaterHook))) {
            for (int k = 0; k < i; ++k) WritePointer(d.footSlots[k], d.nearFn);
            Log("[drywater] could not write a vtable slot: the footstep part of WaterVolumeDryGroundFix not installed");
            return;
        }
    }
    g.numFootSlots = d.numFootSlots;
    Log("[drywater] footsteps: movement component +0xC80 exe+0x%llX in %d vtable slot(s) (+0xC70 exe+0x%llX two before each), "
        "the surface picker's call returns to exe+0x%llX: a footstep in a water volume that is dry ground for the character "
        "takes the ground's surface; installed",
        static_cast<unsigned long long>(d.nearFn - game.base), d.numFootSlots,
        static_cast<unsigned long long>(d.deepFn - game.base), static_cast<unsigned long long>(d.surfaceRet - game.base));
}

// Every name of kPins with its offset in the reflection tables of .rdata.
bool PinsHold(const GameModule& game, const char** missing)
{
    const uint8_t* strs[kNumPins] = {};
    bool found[kNumPins] = {};
    for (int i = 0; i < kNumPins; ++i) {
        // the name as a whole C string: "\0<name>\0"
        char hex[3 * 64 + 8] = {};
        size_t n = 0;
        const size_t len = strlen(kPins[i].name);
        n += snprintf(hex + n, sizeof hex - n, "00 ");
        for (size_t k = 0; k < len; ++k) n += snprintf(hex + n, sizeof hex - n, "%02X ", static_cast<uint8_t>(kPins[i].name[k]));
        snprintf(hex + n, sizeof hex - n, "00");
        const auto hits = FindAll(game.rdata, ParsePattern(hex));
        if (hits.empty()) {
            *missing = kPins[i].name;
            return false;
        }
        strs[i] = hits[0] + 1;  // the linker keeps one copy of a string literal
    }
    for (auto* p = reinterpret_cast<const uint8_t* const*>(game.rdata.begin);
         reinterpret_cast<const uint8_t*>(p) + 0x34 <= game.rdata.end; ++p) {
        for (int i = 0; i < kNumPins; ++i) {
            if (*p != strs[i] || found[i]) continue;
            const uint8_t* const params = reinterpret_cast<const uint8_t*>(p);
            uint16_t dim, off;
            memcpy(&dim, params + 0x30, 2);
            memcpy(&off, params + 0x32, 2);
            if (dim == 1 && off == kPins[i].offset) found[i] = true;
        }
    }
    for (int i = 0; i < kNumPins; ++i) {
        if (!found[i]) {
            *missing = kPins[i].name;
            return false;
        }
    }
    return true;
}

bool Discover(const GameModule& game, State* d, const char** why)
{
    const auto fns = FindAll(game.text, ParsePattern(kIsOverlap));
    if (fns.size() != 1) {
        *why = fns.empty() ? "the physics volume's inside test was not found (changed by an update or by another mod)"
                           : "the physics volume's inside test was found more than once";
        return false;
    }
    const auto loops = FindAll(game.text, ParsePattern(kOverlapLoop));
    if (loops.size() != 1) {
        *why = "the overlap list's layout was not confirmed (GetOverlappingComponents' loop)";
        return false;
    }
    uint8_t* const weakGet = RipTarget(loops[0] + kOverlapLoopCall, 1, 5);
    if (!game.text.Contains(weakGet) || !MatchesAt(weakGet, ParsePattern(kWeakGet))) {
        *why = "the weak pointer getter differs";
        return false;
    }
    const auto bounds = FindAll(game.text, ParsePattern(kBounds));
    if (bounds.empty()) {
        *why = "the scene component's bounds offset was not confirmed (UpdateBounds' store)";
        return false;
    }
    const auto walkable = FindAll(game.text, ParsePattern(kWalkable));
    if (walkable.empty()) {
        *why = "the character movement's floor test was not confirmed (CurrentFloor +0x428)";
        return false;
    }
    const char* missing = "";
    if (!PinsHold(game, &missing)) {
        static char buf[160];
        snprintf(buf, sizeof buf, "the engine's property table does not confirm %s's offset", missing);
        *why = buf;
        return false;
    }
    d->fn = fns[0];
    d->loop = loops[0];
    d->weakGet = reinterpret_cast<WeakGetFn>(weakGet);
    d->bounds = bounds[0];
    d->walkable = walkable[0];
    d->gravity = nullptr;
    d->numSlots = 0;
    int found = 0;
    bool sameBlock = true;
    for (auto** p = reinterpret_cast<void**>(game.rdata.begin); reinterpret_cast<uint8_t*>(p + 1) <= game.rdata.end; ++p) {
        if (*p != d->fn && *p != reinterpret_cast<void*>(&Hook)) continue;
        // structure check: GetGravityZ 0x18 bytes before, the same code pointer for every hit
        void* const gravity = reinterpret_cast<uint8_t*>(p) - kGravitySlotBack * 8 >= game.rdata.begin ? p[-static_cast<ptrdiff_t>(kGravitySlotBack)] : nullptr;
        if (!gravity || !game.text.Contains(static_cast<uint8_t*>(gravity)) || gravity == d->fn ||
            (d->gravity && gravity != d->gravity))
            sameBlock = false;
        if (!d->gravity) d->gravity = gravity;
        if (found < kMaxSlots) d->slots[found] = p;
        ++found;
    }
    if (found == 0 || found > kMaxSlots) {
        *why = found ? "more vtable slots hold the inside test than expected" : "no vtable slot holds the inside test";
        return false;
    }
    if (!sameBlock) {
        *why = "a vtable slot that holds the inside test is not in a physics volume's virtual block (GetGravityZ 0x18 before)";
        return false;
    }
    d->numSlots = found;
    return true;
}

}  // namespace

bool WaterVolumeDryGroundDiscover(const GameModule& game, WaterVolumeDryGroundInfo* out)
{
    State d{};
    const char* why = "";
    if (!Discover(game, &d, &why)) return false;
    out->fn = d.fn;
    out->loop = d.loop;
    out->weakGet = reinterpret_cast<uint8_t*>(d.weakGet);
    out->bounds = d.bounds;
    out->walkable = d.walkable;
    out->gravity = d.gravity;
    out->numSlots = d.numSlots;
    out->firstSlot = d.slots[0];
    out->hook = reinterpret_cast<void*>(&Hook);
    State f{};
    const char* footWhy = "";
    if (DiscoverFoot(game, &f, &footWhy)) {
        out->nearFn = f.nearFn;
        out->deepFn = f.deepFn;
        out->surfaceRet = f.surfaceRet;
        out->numFootSlots = f.numFootSlots;
        out->firstFootSlot = f.footSlots[0];
        out->footHook = reinterpret_cast<void*>(&NearWaterHook);
    }
    return true;
}

bool InstallWaterVolumeDryGroundFix()
{
    const GameModule& game = Game();
    if (g.numSlots) {
        InstallFoot(game);
        return true;
    }
    State d{};
    const char* why = "";
    if (!Discover(game, &d, &why)) {
        Log("[drywater] %s: WaterVolumeDryGroundFix not installed", why);
        return false;
    }
    // the state first, then the slots (the hook reads g.weakGet)
    g_orig.store(reinterpret_cast<IsOverlapFn>(d.fn));
    g.fn = d.fn;
    g.loop = d.loop;
    g.weakGet = d.weakGet;
    g.bounds = d.bounds;
    g.walkable = d.walkable;
    g.gravity = d.gravity;
    for (int i = 0; i < d.numSlots; ++i) g.slots[i] = d.slots[i];
    for (int i = 0; i < d.numSlots; ++i) {
        if (*d.slots[i] == reinterpret_cast<void*>(&Hook)) continue;
        if (!WritePointer(d.slots[i], reinterpret_cast<void*>(&Hook))) {
            for (int k = 0; k < i; ++k) WritePointer(d.slots[k], d.fn);
            Log("[drywater] could not write a vtable slot: WaterVolumeDryGroundFix not installed");
            return false;
        }
    }
    g.numSlots = d.numSlots;
    Log("[drywater] physics volume inside test exe+0x%llX in %d vtable slot(s) (first exe+0x%llX, GetGravityZ exe+0x%llX before "
        "each), overlap list +0x%zX / 0x%zX bytes each (loop exe+0x%llX), bounds +0x108 (exe+0x%llX), floor +0x%zX (exe+0x%llX, "
        "property table): a character inside a water volume of %s with no water body around it (inland), or walking with "
        "less than %.1f uu of its capsule in the sea's volume, is not in water; installed",
        static_cast<unsigned long long>(d.fn - game.base), d.numSlots,
        static_cast<unsigned long long>(reinterpret_cast<uint8_t*>(d.slots[0]) - game.base),
        static_cast<unsigned long long>(static_cast<uint8_t*>(d.gravity) - game.base), kOverlaps, kOverlapSize,
        static_cast<unsigned long long>(d.loop - game.base), static_cast<unsigned long long>(d.bounds - game.base), kFloor,
        static_cast<unsigned long long>(d.walkable - game.base), kWorldName, g_shallow.load());
    InstallFoot(game);  // the footsteps part (s122step): its own discovery, fails closed on its own
    return true;
}

void SetWaterVolumeDryGroundFix(bool enabled) { g_enabled.store(enabled, std::memory_order_relaxed); }

// Lab: the band in tenths of a uu (1-999; else the built-in kBand), and whether rule 2 needs no water body around.
void SetWaterVolumeDryGroundShallow(int tenths)
{
    const double v = tenths > 0 && tenths < 1000 ? tenths / 10.0 : kBand;
    if (g_shallow.exchange(v) != v && g.numSlots) Log("[drywater] sea-level band %.1f uu of the capsule", v);
}

// Lab: the footsteps part on (default) or off (2.0.1's answer), live.
void SetWaterVolumeDryGroundFoot(bool on)
{
    if (g_foot.exchange(on) != on && g.numFootSlots) Log("[drywater] footsteps part %s", on ? "on" : "off (lab key)");
}

void SetWaterVolumeDryGroundBandBody(bool needNoBody)
{
    if (g_bandBody.exchange(needNoBody) != needNoBody && g.numSlots)
        Log("[drywater] sea-level band: %s", needNoBody ? "only where no water body is around" : "also beside water bodies");
}

// Monitor thread, every second: the game's name table, once it is there. Until then the hooks pass the game's answers on.
void WaterVolumeDryGroundNames()
{
    if (g.numSlots) TakeGameNames(g_pool);
}

// Monitor thread, stats interval: logs the counts when they have grown by a tenth or more.
void WaterVolumeDryGroundTick()
{
    if (!g.numSlots) return;
    constexpr bool kEveryChange = false;
    const uint64_t n = g_dry.load(std::memory_order_relaxed);
    if (n != g_dryLogged && (kEveryChange || !(g_dryLogged && n < g_dryLogged + g_dryLogged / 10 + 600))) {
        Log("[drywater] inside tests answered \"not in water\" on dry ground inside an inland volume: %llu so far",
            static_cast<unsigned long long>(n));
        g_dryLogged = n;
    }
    const uint64_t m = g_dryLow.load(std::memory_order_relaxed);
    if (m != g_dryLowLogged && (kEveryChange || !(g_dryLowLogged && m < g_dryLowLogged + g_dryLowLogged / 10 + 600))) {
        Log("[drywater] inside tests answered \"not in water\" in the sea-level band: %llu so far", static_cast<unsigned long long>(m));
        g_dryLowLogged = m;
    }
    const uint64_t f = g_dryFoot.load(std::memory_order_relaxed);
    if (f != g_dryFootLogged && (kEveryChange || !(g_dryFootLogged && f < g_dryFootLogged + g_dryFootLogged / 10 + 600))) {
        Log("[drywater] footsteps on dry ground inside a water volume given the ground's surface: %llu so far",
            static_cast<unsigned long long>(f));
        g_dryFootLogged = f;
    }
}

bool WaterVolumeDryGroundState(WaterVolumeDryGroundInfo* out, uint64_t* dry, uint64_t* dryLow)
{
    if (!g.numSlots) return false;
    out->fn = g.fn;
    out->loop = g.loop;
    out->weakGet = reinterpret_cast<uint8_t*>(g.weakGet);
    out->bounds = g.bounds;
    out->walkable = g.walkable;
    out->gravity = g.gravity;
    out->numSlots = g.numSlots;
    out->firstSlot = g.slots[0];
    out->hook = reinterpret_cast<void*>(&Hook);
    out->nearFn = g.nearFn;
    out->deepFn = g.deepFn;
    out->surfaceRet = g.surfaceRet;
    out->numFootSlots = g.numFootSlots;
    out->firstFootSlot = g.footSlots[0];
    out->footHook = reinterpret_cast<void*>(&NearWaterHook);
    out->dryFoot = g_dryFoot.load();
    if (dry) *dry = g_dry.load();
    if (dryLow) *dryLow = g_dryLow.load();
    return true;
}

// Self-test only: the round starts without the name table; true = one round has taken it.
bool WaterVolumeDryGroundTestTick()
{
    const uint8_t* const kept = g_pool.exchange(nullptr);
    WaterVolumeDryGroundNames();
    return g_pool.exchange(kept) != nullptr;
}

// Self-test only: the hook with a fake game function, weak getter and name pool; nullptr restores nothing (tests end there).
bool WaterVolumeDryGroundTestCall(void* fakeOrig, void* fakeWeakGet, const uint8_t* fakePool, const void* volume,
                                  const void* component)
{
    g_orig.store(reinterpret_cast<IsOverlapFn>(fakeOrig));
    g.weakGet = reinterpret_cast<WeakGetFn>(fakeWeakGet);
    g_pool.store(fakePool);
    for (auto& c : g_waterBodyClasses) c.store(0);
    for (auto& c : g_characterClasses) c.store(0);
    return Hook(volume, component);
}

// Self-test only: the footsteps rule for one +0xC80 answer of the game (`in`) as if called from `ret` (nullptr = the surface
// picker's call), with the fakes of WaterVolumeDryGroundTestCall; and the hook itself (called from here, not the picker).
bool WaterVolumeDryGroundFootTestCall(const void* mover, bool in, const void* ret)
{
    for (auto& c : g_volumeClasses) c.store(0);
    for (auto& c : g_waterBodyClasses) c.store(0);
    for (auto& c : g_characterClasses) c.store(0);
    return NearWaterAnswer(mover, in, ret ? ret : g_surfaceRet.load());
}
bool WaterVolumeDryGroundFootHookCall(void* fakeOrig, const void* mover)
{
    const NearWaterFn keep = g_nearOrig.exchange(reinterpret_cast<NearWaterFn>(fakeOrig));
    const bool r = NearWaterHook(mover);
    g_nearOrig.store(keep);
    return r;
}

}  // namespace opf
