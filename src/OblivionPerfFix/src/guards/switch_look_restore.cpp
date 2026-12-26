// SwitchLookRestoreFix (game bug fix, S-120, GitHub #48 follow-up: reported with a save-free repro by luisAzcuaga (#48);
// 2026-12-07): after a Chameleon and an
// Invisibility effect overlap (either order) and both have ended, the character keeps the Chameleon look (near invisible)
// until the next load. The stock game does this too, without the mod.
//
// The cause (stock blueprint /Game/Dev/PairingActors/BPC_StatusEffect, one component per character): a "material switch"
// effect (Chameleon, Invisibility) replaces every material slot of the character's meshes with a dynamic material instance
// (for the player always one made from MIC_StatusEffect_Chameleon_PlayerOnly) and keeps what the slots showed before in its
// saved data (a GetMaterials() snapshot). A new switch effect with another form (or the same form with another value)
// first empties that saved data (ClearActorsData) and then snapshots the meshes again, which now wear the FIRST effect's
// instances; its fade-in also cancels a pending fade-out restore. The last restore (the blueprint function "Remove Material
// Switch") then writes the first effect's instances back as the "originals": frozen at full strength, nothing updates or
// removes them any more.
//
// The fix. Every blueprint call of PrimitiveComponent.SetMaterial reaches the engine's exec function (found by its
// registered name and its shape; an entry detour). Only calls made by a status-effect component (the calling frame's object
// is a BPC_StatusEffect_C) from its two functions that switch materials are looked at; the two arguments are the function's
// own local variables (the call's bytecode is checked to be exactly "local, local, end of parameters" with the two locals
// found by name in that function):
//  - "Apply All MID Data" (an effect puts its instance on a slot): what the slot shows just before is remembered per mesh
//    and slot, with the instances that component has put there since. If the slot already shows one of those instances
//    (a second effect started over the first), only the new instance is added: the remembered original stays the material
//    the slot showed before that component's first switch.
//  - "Remove Material Switch" (the restore writes the saved material back): when the material about to be written is one
//    of the instances the SAME component put on that slot (its own leftover) and the remembered original is still alive,
//    the argument local is set to the remembered original before the exec function reads it: one SetMaterial with the true
//    original, the call the stock restore makes when the effects do not overlap. The same when it is about to write the same slot's
//    original of ANOTHER mesh of that component (the blueprint keeps one saved list per mesh NAME, MeshData, so of the
//    first- and third-person copies of one piece the second gets the first one's materials back; seen after every single
//    Chameleon/Invisibility: 3 meshes of the player), unless that slot's original was taken anew mid-effect. Instances a
//    component put on a slot stay known after its restore (its place, at rest): the saved list can still hold them, and a
//    later start of the same effect reuses that list without a new snapshot.
//  - A second restore of a slot already restored (a re-cast takes the look off, then the effect's end restores again from
//    the same saved list, no apply between): while the slot still shows the original that restore put back, a write of a
//    leftover instance or of another mesh's original becomes that original again (its place, at rest).
//  - An instance whose effect is STILL ON is no leftover: with a Chameleon ring on, Invisibility's end puts the ring's
//    instance back on bow and arrows, and nothing else gives them the ring's look again (2026-12-26; this fix wrote their
//    own material there from 2.0.1 on). Each instance is remembered with its effect (the component's `form`), and the
//    wearer's list (VPairedPawn.StatusEffectsList) says whether that is on: then the game's write stays, the flags it has
//    just taken off are the effect's again (FlagsStillOn), and the own material goes back at the next restore. Should none
//    come, the S-124 sweep puts it back once no effect that switches materials has been on for a second.
//    Any other restore is left as it is.
// Equivalence: in every sequence where the stock restore is right (one effect, a re-cast of the same spell, effects that do
// not overlap) the material written is the remembered original and nothing changes. The fix acts only when the stock game
// is about to write back a status-effect instance as an original, or a slot's material that another mesh showed before
// the effect, which is never a correct restore (the stock single-mesh restore writes that slot's own original). The restore's
// flag writes: Phase B below; its bDisallowNanite write is left as it is (a raw property write, not a call; the player's
// meshes showed false before the effect, which is what it writes). Per frame: one check (the hold's sweep below).
// Review follow-up (gh48fix, 2026-12-07): object identity includes the name and outer (a garbage collection can put a new
// object of the same class at a freed one's address and index; the game gives most objects no serial); the functions'
// names are looked up only once a status-effect component calls, and a failure is not kept (the class name can exist
// before the class is loaded).
// GC (gh48fix, 2026-12-07): a remembered original the game made (a MaterialInstanceDynamic, e.g. the head's teeth / eyelash
// materials) is held only by the slot once a second effect's start empties the blueprint's list; a garbage collection in the
// overlap destroyed it. It is kept in UE's root set while its entry exists (cap 256), released at the restore, on the off
// switch, when the slot shows another material, and once the original, its mesh, the status-effect component or anything up
// their outer chains (actor, level, world) is going away. A root keeps the whole outer chain reachable (UE 5.3 GC emits each
// object's Outer as a reference), so this sweep runs every 16th frame AND at the exit of level streaming's pre-collection
// delegate handler, before every collection's reachability analysis (review gh48rev2: LoadMap marks the old world garbage,
// collects and checks for a leaked world in one tick; a hold surviving that is a fatal "world not cleaned up" with pending
// kill on). Without that hook nothing is rooted.
// Clothing made anew (2026-12-26, seen while testing pull request #127; GitHub #107): whenever a ring or a weapon goes on or
// off, the game makes the first-person clothing anew: a whole new ACTOR for each piece, wearing the
// materials the old one showed, also the effect's. Neither the mesh nor its actor says "the same piece" then; what stays is
// the child actor component that makes the actor (AActor.ParentComponent). So what is remembered belongs to a PLACE: the
// status-effect component, that child actor component (a mesh without one, the body's, a bow: the mesh itself), the class of
// the piece's actor, the mesh's name, the slot. A place is never dropped with its mesh or at its restore: it is open (an
// instance is on it) or at rest (kept, since the saved lists outlive a restore), and what it remembers is its own material
// and the instances put on it. It goes with the component or the child actor component that carry it; the longest at rest
// makes room when the table is full. While its mesh is gone it waits, with its hold, for as long as the component has an
// effect on and kIdleMinMs more (WaitOver), or until the holder makes another item (ItemChanged). An original made for a
// destroyed mesh of a destroyed actor is still held (OrigGoing): the first-person instances are made once and handed on to
// each new mesh, so the game itself keeps those two objects with them; the level, the world and the package still count.
// A change of map (2026-12-26, run pr127c: a fast travel with the ring on, then the ring off: 8 first-person slots kept the
// look): those instances lie in the old world and go with it, and the place must not hold them. What they stand for stays: the
// material file each was made from (OwnFromFile), which is what the clothing of the new world is made in; the place's own
// material is that file from then on. Only clothing has a file remembered, and only while the instance lives does it count.
// So with the player: a fast travel or door to another world, the file; within one world, waiting, a piece changed: the
// instance, held as before; a load, death or new game: new clothing shows its own materials at the next start; a piece whose
// own material was never seen (the key switched on in the middle of an effect), or whose file is gone too: the game's write.
// Tried in the game: one fast travel to another world (run pr127d, 0 slots left); the other cases on the made-up character.
// Phase B (gh48b, 2026-12-07; design notes-gh48fix "Phase B design"): the effect's start also sets three flags of each mesh,
// and its restore writes them back wrongly, even after a single effect: bVisibleInRayTracing false (static meshes; switch
// and overlay starts), restored as true whatever it was (first-person weapons, hidden from ray tracing before, become
// visible to it); bRenderCustomDepth and bDoDither true (Create Invisibility Data sets them BEFORE it saves them), restored
// from the saved values, i.e. left on. The three setters' exec functions (by registered name and shape, entry detours, each
// on its own: one not found leaves that flag to the game) see the blueprint's calls: a start on a component that shows no
// status-effect instance (no slot and no overlay with a MaterialInstanceDynamic whose outer is a status-effect component)
// remembers the flag it showed before (for a piece of clothing with its child actor component, as a place); a start over an effect keeps what was remembered (a second effect, or the key
// switched on mid-effect: nothing remembered, nothing changed). The restore (a ray-tracing call whose bool local holds true;
// "Remove Material Switch" with CompData's member: this call's parameter copy, never the saved list) has its argument set to
// the remembered value, one call as the stock restore makes it, only while the component still shows the effect's value
// (after a restore: the restored value) and, for ray tracing, the same view fingerprint (owner-no-see, only-owner-see,
// hidden, visible, cast shadow: a first/third-person switch during the effect leaves the stock write); any other blueprint
// write of the flag drops the remembered value. Equivalence: where the flag was what the restore writes, nothing changes.
#include "common.h"

#include <array>
#include <atomic>
#include <cstring>
#include <functional>
#include <memory>
#include <utility>
#include <windows.h>

namespace opf {
namespace {

// PrimitiveComponent.SetMaterial's exec function (build 19115871 exe+0x2D88850): P_GET_PROPERTY(FIntProperty) and
// P_GET_OBJECT (each a Stack.Step when the frame has code), P_FINISH, then the virtual UPrimitiveComponent::SetMaterial.
constexpr char kSetShape[] =
    "48 89 5C 24 18 48 89 74 24 20 57 48 83 EC 20 33 FF 48 8B DA 89 7C 24 30 48 8B F1 E8 ?? ?? ?? ?? 48 8B CB "
    "48 39 7B 20 74 10 48 8B 53 18 4C 8D 44 24 30 E8 ?? ?? ?? ?? EB 1C 4C 8B 83 88 00 00 00 48 8D 54 24 30 49 8B 40 18 "
    "48 89 83 88 00 00 00 E8 ?? ?? ?? ?? 48 89 7C 24 38 E8 ?? ?? ?? ?? 48 8B CB 48 39 7B 20 74 10 48 8B 53 18 4C 8D 44 24 38 "
    "E8 ?? ?? ?? ?? EB 1C 4C 8B 83 88 00 00 00 48 8D 54 24 38 49 8B 40 18 48 89 83 88 00 00 00 E8 ?? ?? ?? ?? "
    "48 8B 43 20 48 8B CE 4C 8B 44 24 38 48 85 C0 8B 54 24 30 40 0F 95 C7 48 03 F8 48 89 7B 20 48 8B 06 FF 90 ?? ?? ?? ??";
constexpr size_t kSetSlotDisp = 183;
// PrimitiveComponent.GetMaterial's exec function (build 19115871 exe+0x2D840A0): P_GET_PROPERTY(FIntProperty), P_FINISH,
// then the virtual UPrimitiveComponent::GetMaterial (its slot: SetMaterial's minus 0x10 in this build, checked).
constexpr char kGetShape[] =
    "48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 33 FF 4D 8B F0 89 7C 24 30 48 8B DA 48 8B F1 "
    "E8 ?? ?? ?? ?? 48 8B CB 48 39 7B 20 74 10 48 8B 53 18 4C 8D 44 24 30 E8 ?? ?? ?? ?? EB 1C 4C 8B 83 88 00 00 00 "
    "48 8D 54 24 30 49 8B 40 18 48 89 83 88 00 00 00 E8 ?? ?? ?? ?? 48 8B 43 20 48 8B CE 8B 54 24 30 48 85 C0 "
    "40 0F 95 C7 48 03 F8 48 89 7B 20 48 8B 06 FF 90 ?? ?? ?? ??";
constexpr size_t kGetSlotDisp = 124;
constexpr uint8_t kPrologue[5] = {0x48, 0x89, 0x5C, 0x24, 0x18};  // mov [rsp+18h],rbx (whole; the next one starts at +5)
// FLevelStreamingGCHelper's pre-garbage-collection delegate handler (build 19115871 exe+0x33261D0; the function GcPrepAhead
// reads, with PrepareStreamedOutLevelsForGC inlined: its loop marks every streamed-out level's objects garbage), whole, to
// its single exit `add rsp,20h; pop rbx; ret` at +0x80. UE 5.3 broadcasts this delegate in CollectGarbageInternal before
// the reachability analysis, for every collection (also LoadMap's, after it marked the old world's objects garbage).
constexpr char kPreGcShape[] =
    "40 53 48 83 EC 20 8B 0D ?? ?? ?? ?? 8B 15 ?? ?? ?? ?? 03 CA 85 C9 7E ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "8B 15 ?? ?? ?? ?? 33 DB 85 D2 7E ?? 48 8B 05 ?? ?? ?? ?? 48 63 CB 48 8D 0C C8 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? "
    "FF C3 3B 1D ?? ?? ?? ?? 7C ?? 83 3D ?? ?? ?? ?? 00 C7 05 ?? ?? ?? ?? 00 00 00 00 74 ?? 33 D2 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? C7 05 ?? ?? ?? ?? 00 00 00 00 48 83 C4 20 5B C3";
constexpr size_t kPreGcExit = 0x80;  // `48 83 C4 20 5B C3` (the last 6 bytes of the shape; nothing jumps into it)
constexpr uint8_t kPreGcEpilogue[5] = {0x48, 0x83, 0xC4, 0x20, 0x5B};  // add rsp,20h; pop rbx (then our sweep returns for it)
// Phase B (gh48b): PrimitiveComponent.SetVisibleInRayTracing / SetRenderCustomDepth / SetDoDither's exec functions (build
// 19115871 exe+0x2D89C10 / 0x2D89350 / 0x2D87D90; one shape, told apart by their registered names): P_GET_UBOOL (a
// Stack.Step into a uint32 when the frame has code), P_FINISH, then the native setter (non-virtual; exe+0x30473F0 /
// 0x30460B0 / 0x3044B20: "if the bit differs, set it and MarkRenderStateDirty").
constexpr char kBoolSetShape[] =
    "48 89 5C 24 08 48 89 74 24 18 57 48 83 EC 20 33 FF 48 8B DA 89 7C 24 38 48 8B F1 E8 ?? ?? ?? ?? 48 8B CB "
    "48 39 7B 20 74 10 48 8B 53 18 4C 8D 44 24 38 E8 ?? ?? ?? ?? EB 1C 4C 8B 83 88 00 00 00 48 8D 54 24 38 49 8B 40 18 "
    "48 89 83 88 00 00 00 E8 ?? ?? ?? ?? 48 8B 43 20 48 8B CE 48 85 C0 40 0F 95 C7 48 03 F8 83 7C 24 38 00 48 89 7B 20 "
    "0F 95 C2 E8 ?? ?? ?? ??";
constexpr size_t kBoolSetCall = 0x72;  // `call <native setter>` (rcx = the component, dl = the value)
constexpr uint8_t kBoolPrologue[5] = {0x48, 0x89, 0x5C, 0x24, 0x08};  // mov [rsp+8],rbx (whole)

// UE 5.3 layouts (as StuckEffectLookFix, checked on the stuckfx dump): UObjectBase InternalIndex +0x0C, ClassPrivate +0x10,
// NamePrivate +0x18, OuterPrivate +0x20; UStruct SuperStruct +0x40, ChildProperties +0x50; FField ClassPrivate +0x08,
// Next +0x18, NamePrivate +0x20; FFieldClass Name +0x00; FProperty Offset_Internal +0x44; FFrame Node +0x10, Object +0x18,
// Code +0x20, Locals +0x28; GUObjectArray chunks +0x10, NumElements +0x24, FUObjectItem 24 bytes {Object, Flags, ..., Serial}.
constexpr size_t kObjIndex = 0x0C, kObjClass = 0x10, kObjName = 0x18, kObjOuter = 0x20;
constexpr size_t kStructSuper = 0x40, kStructProps = 0x50;
constexpr size_t kFieldClass = 0x08, kFieldNext = 0x18, kFieldName = 0x20, kPropOffset = 0x44;
constexpr size_t kFrameNode = 0x10, kFrameObject = 0x18, kFrameCode = 0x20, kFrameLocals = 0x28;
constexpr size_t kArrayChunks = 0x10, kArrayNum = 0x24, kItemSize = 24, kItemFlags = 8, kItemSerial = 16;
constexpr int32_t kItemDead = (1 << 21) | (1 << 28) | (1 << 29);  // EInternalObjectFlags Garbage, Unreachable, PendingKill
constexpr int32_t kItemUnreachable = 1 << 28;
// Script bytecode (UE 5.3 EExprToken): EX_LocalVariable 0x00 + FProperty* (8 bytes), EX_EndFunctionParms 0x16
constexpr uint8_t kExLocal = 0x00, kExEndParms = 0x16;
// EX_StructMemberContext 0x42 + member FProperty* + the struct expression (ScriptSerialization.h); FBoolProperty ByteOffset
// +0x71, ByteMask +0x72, FieldMask +0x73 (as guards/stuck_effect_look.cpp and persuasion_subtitle.cpp use them)
constexpr uint8_t kExStructMember = 0x42;
constexpr size_t kBoolByteOffset = 0x71, kBoolByteMask = 0x72, kBoolFieldMask = 0x73;

constexpr int kPlaced = 4;        // instances remembered per slot (the newest)
constexpr int kMaxEntries = 1024;  // places remembered at once, the ones at rest too (all open and one more: not followed, logged once)
constexpr int kMaxRooted = 256;    // originals kept from garbage collection at once (more: not kept, counted, logged once)
constexpr int32_t kItemRootSet = 1 << 30;  // EInternalObjectFlags::RootSet (UObjectBase::AddToRoot sets it in the item)

struct NameId {
    uint32_t index = 0, number = 0;
    bool operator==(const NameId& o) const { return index == o.index && number == o.number; }
    bool valid() const { return index != 0; }
};
using FNameFn = NameId* (*)(NameId* out, const wchar_t* name, int findType);
using ExecFn = void (*)(uint8_t* context, uint8_t* stack, void* result);
using GetMatFn = uint8_t* (*)(uint8_t* comp, int32_t index);

// An object as seen: its address, FUObjectItem (index, serial when it had one), class, name and outer. The game gives most
// objects no serial (UE assigns one only when a weak pointer is made), and a garbage collection can free an object and put
// a new one of the same class at the same address and index; the name (game-made instances get a new number each,
// MaterialInstanceDynamic_N) and the outer tell them apart. Any difference: not the object seen (the game's write as it is).
struct Ref {
    uint8_t* p = nullptr;
    const uint8_t* cls = nullptr;
    const uint8_t* outer = nullptr;
    int32_t index = -1, serial = 0;
    NameId name;
};
// One place on a character: a material slot of one of its meshes, with the material that belongs there and the effects'
// instances put on it. Clothing in child actors is made anew as a whole ACTOR whenever a ring or a weapon goes on or off
// (first person), and the new actor wears what the old one wore: neither mesh nor actor says "the same piece", the child
// actor component that makes the actor does (HolderOf). Open: an instance is on it and its own material is known. At rest:
// restored (or its own material not known); what was seen there stays remembered, since the blueprint's saved lists still
// hold those instances.
struct Entry {
    Ref comp;              // the mesh (with a holder: the last one seen)
    Ref holder;            // the child actor component that makes the mesh's actor (none: the place is the mesh itself)
    const uint8_t* cls = nullptr;  // the class of the mesh's actor (another item from the same holder: another place)
    int32_t slot = 0;      // its material slot
    Ref by;                // the status-effect component that switched it
    Ref orig;              // its own material: the last one seen there that is no effect's instance (none: not known)
    Ref base;              // clothing whose own one is an instance the game made: the material file it was made from (OwnFromFile)
    Ref placed[kPlaced];   // the instances that component has put there (newest last)
    Ref form[kPlaced];     // each one's effect: the component's form as it was put on (none: not known)
    int n = 0;
    bool reset = false;    // the slot was changed by something else while switched (its original taken anew)
    bool rooted = false;   // this entry put the original in UE's root set (kept from garbage collection until released)
    bool shown = false;    // its hold was released because the slot showed another material (taken again once it shows
                           // the original or a placed instance again)
    bool through = false;  // its last restore was the game's own: the instance of an effect that is still on (see StillOn)
    uint8_t quiet = 0;     // waiting for a new mesh: sweeps in a row in which the component had no switch effect on
    int64_t quietMs = 0;   // the clock at the first of them
    uint32_t restNo = 0;   // at rest: the oldest goes first when the table is full
};
enum Kind { kNone = 0, kApply = 1, kRemove = 2 };
struct Fn {                // one of the two blueprint functions (resolved on its first call)
    const uint8_t* node = nullptr;
    const uint8_t* idxProp = nullptr;
    const uint8_t* matProp = nullptr;
    uint32_t idxOff = 0, matOff = 0;
    bool bad = false;
};

// Phase B: three flags of a component that the status-effect blueprint's start sets and its restore writes back wrongly
enum Bit { kRt = 0, kCd = 1, kDither = 2, kBits = 3 };
constexpr bool kEffectValue[kBits] = {false, true, true};  // what the effect's start sets (RT hidden, custom depth, dither)
constexpr const char* kBitExecName[kBits] = {"SetVisibleInRayTracing", "SetRenderCustomDepth", "SetDoDither"};
constexpr const wchar_t* kBitPropName[kBits] = {L"bVisibleInRayTracing", L"bRenderCustomDepth", L"bDoDither"};
// the view fingerprint for the ray-tracing flag (a first/third-person switch during the effect changes the right value)
constexpr int kFp = 5;
constexpr const wchar_t* kFpName[kFp] = {L"bOwnerNoSee", L"bOnlyOwnerSee", L"bHiddenInGame", L"bVisible", L"CastShadow"};
struct BitLoc {             // a reflected bool of the component's classes: byte offset and mask, and the class declaring it
    uint32_t byte = 0;
    uint8_t mask = 0;
    const uint8_t* owner = nullptr;
};
struct FieldAt {             // a reflected property found once: its offset and the class declaring it
    const uint8_t* owner = nullptr;
    uint32_t off = 0;
};
struct Cap {                // one mesh's flags as they were before the effect (bit k of each mask = flag k)
    Ref comp;
    Ref holder;             // as Entry's: a piece made anew gets its flags back too
    const uint8_t* cls = nullptr;
    bool moved = false;     // the mesh is not the one the flags were remembered on (its attach parent is another object)
    bool through = false;   // the last restore was an effect's that is still on (see StillOn): asked for the wearer, not the owner
    uint8_t undo = 0;       // the last restore's value was changed by us (bit k): the game's was the other one
    uint8_t have = 0;       // a value is remembered
    uint8_t val = 0;        // the value before the effect
    uint8_t restored = 0;   // the restore wrote it back (a repeat restore keeps it while the component still shows it)
    uint64_t fp[3] = {};    // the view fingerprint when flag k was remembered
    Ref by;                 // S-124 (s124b): the status-effect component whose start remembered them (its idle state)
};
constexpr int kMaxCaps = 512;
using SetBoolFn = void (*)(uint8_t* comp, bool value);

struct State {
    bool searched = false, found = false, installed = false;
    SwitchLookRestoreInfo info{};
    ExecFn original = nullptr;
    FNameFn fname = nullptr;
    uint8_t* objArray = nullptr;
    uint32_t getSlot = 0;
    // resolved on the first call from a status-effect component
    NameId bpcName, applyName, removeName, applyIdx, applyMat, removeIdx, removeMat, intName, objName, midName, compName;
    int rooted = 0;        // entries with rooted == true
    bool preGc = false;    // our sweep runs in the pre-collection delegate (without it nothing is ever rooted)
    bool inPreGc = false;  // the sweep runs from the pre-collection delegate now (counted apart)
    bool anyShown = false; // some entry has `shown` (the sweep keeps running to take its hold again)
    uint32_t frame = 0;
    bool namesOk = false, namesLogged = false;
    Fn fn[3];
    // the remembered slots (game thread only)
    Entry e[kMaxEntries];  // [0, count) open, [count, places) at rest
    int count = 0, places = 0;
    uint32_t restNo = 0;
    bool placeOk = false, placeLogged = false, holderLogged = false;
    NameId actorName, parentName, weakName, childName, instParentName, formField;
    FieldAt parentAt, childAt, attachAt, instParentAt, formAt;  // Actor.ParentComponent, ChildActorComponent.ChildActor,
                                                               // SceneComponent.AttachParent, MaterialInstance.Parent, the component's form
    uint32_t gen = 0;
    // Phase B (each piece on its own: exec detoured, its flag found on the component's classes)
    ExecFn bitOrig[kBits] = {};
    SetBoolFn bitSet[kBits] = {};
    bool bitOn[kBits] = {};
    bool bNamesOk = false, bNamesLogged = false;
    NameId bitName[kBits], fpName[kFp], overlayName, boolName, compDataName, attachName, transientName;
    BitLoc bit[kBits], fpLoc[kFp];
    bool bitTried[kBits] = {}, fpTried = false, overlayTried = false;
    uint32_t overlayOff = 0;     // MeshComponent.OverlayMaterial (0: not found -> the ray-tracing piece is off)
    uint32_t attachOff = 0;      // SceneComponent.AttachParent (part of the view fingerprint; 0: not found, left out)
    const uint8_t* attachOwner = nullptr;
    const uint8_t* overlayOwner = nullptr;
    // review gh48b optional (s124b): the byte and bit each native setter tests (read from its first instructions at the
    // search; 0 = not read: no cross-check); the reflected flag must be the same byte and bit, else that flag is off
    uint32_t natByte[kBits] = {};
    uint8_t natMask[kBits] = {};  // 0 with natByte set: a whole bool (`cmp dl,[rcx+disp32]`)
    Cap cap[kMaxCaps];
    int caps = 0;
};
State g;
std::atomic<bool> g_on{false};
std::atomic<uint32_t> g_gen{0};
std::atomic<uint64_t> g_rootedTotal{0}, g_rootFull{0}, g_releasedGone{0}, g_releasedShown{0}, g_releasedPreGc{0}, g_again{0},
    g_retaken{0}, g_handedOver{0}, g_preGcCalls{0};
std::atomic<uint64_t> g_applies{0}, g_corrected{0}, g_aliased{0}, g_normal{0}, g_otherWrite{0}, g_untracked{0}, g_full{0}, g_otherBpc{0},
    g_shape{0};
// meshes made anew: a place found again on its new mesh at a switch / at a restore, places no longer waited for (no effect
// any more), restores that would have put an instance on a slot showing a material of its own; restores let through because
// the instance's effect is still on, and of those the ones the sweep had to put right later
std::atomic<uint64_t> g_againApply{0}, g_againRemove{0}, g_waitEnded{0}, g_keptShown{0}, g_stillOn{0}, g_stillOnSwept{0},
    g_ownFile{0};
// Phase B, per flag: remembered at a start, restores given the remembered value, of them where it differs from the game's,
// restores left to the game (guard), other writes that dropped a remembered value; components not followed (table full)
std::atomic<uint64_t> g_bitCaptured[kBits], g_bitRestored[kBits], g_bitCorrected[kBits], g_bitLeft[kBits], g_bitOther[kBits],
    g_capFull{0};
std::atomic<DWORD> g_testGt{0};  // self-test: the thread that counts as the game thread (0: the game's own only)
// SwitchLookApplyFix (below, GitHub #107): what the detours tell it
std::atomic<bool> g_missOn{false};
using PeFn = void (*)(void* obj, void* fn, void* parms);
void MissSeeCall(const uint8_t* stack, bool start);

bool Fail(const char* why)
{
    Log("[switchlook] %s: SwitchLookRestoreFix not installed", why);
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
template <class T> bool Wr(void* p, const T& v)
{
    if (!p) return false;
    __try {
        memcpy(p, &v, sizeof(T));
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

bool ItemOf(int32_t index, uint8_t** obj, int32_t* flags, int32_t* serial)
{
    if (!g.objArray || index < 0) return false;
    int32_t num = 0;
    uint8_t* const* chunks = nullptr;
    if (!Rd(g.objArray + kArrayNum, &num) || !Rd(g.objArray + kArrayChunks, &chunks) || index >= num || !chunks) return false;
    uint8_t* chunk = nullptr;
    if (!Rd(chunks + (index >> 16), &chunk) || !chunk) return false;
    const uint8_t* item = chunk + kItemSize * (index & 0xFFFF);
    return Rd(item, obj) && Rd(item + kItemFlags, flags) && Rd(item + kItemSerial, serial);
}
NameId NameOf(const uint8_t* obj)
{
    NameId n;
    Rd(obj + kObjName, &n);
    return n;
}
Ref MakeRef(uint8_t* p)
{
    Ref r;
    int32_t index = -1, flags = 0, serial = 0;
    uint8_t* o = nullptr;
    if (!p || !Rd(p + kObjIndex, &index) || !ItemOf(index, &o, &flags, &serial) || o != p || (flags & kItemDead)) return r;
    if (!Rd(p + kObjName, &r.name)) return Ref{};
    r.p = p;
    r.cls = Ptr(p, kObjClass);
    r.outer = Ptr(p, kObjOuter);
    r.index = index;
    r.serial = serial;
    return r;
}
// The object is still the one seen (same item, same serial if it had one, same class, name and outer, not being destroyed)
bool Alive(const Ref& r)
{
    if (!r.p) return false;
    uint8_t* o = nullptr;
    int32_t flags = 0, serial = 0;
    NameId n;
    return ItemOf(r.index, &o, &flags, &serial) && o == r.p && !(flags & kItemDead) && (!r.serial || serial == r.serial) &&
           Ptr(r.p, kObjClass) == r.cls && Rd(r.p + kObjName, &n) && n == r.name && Ptr(r.p, kObjOuter) == r.outer;
}
// `r` is the live object `p` (the address first: cheap)
bool Is(const Ref& r, const uint8_t* p)
{
    return p && r.p == p && Alive(r);
}
bool SameRef(const Ref& a, const Ref& b)
{
    return a.p == b.p && a.index == b.index && a.name == b.name && a.outer == b.outer && a.cls == b.cls;
}
NameId Lookup(const wchar_t* text)
{
    NameId n;
    if (g.fname) g.fname(&n, text, 0);  // FNAME_Find: none until the name exists
    return n;
}
const uint8_t* ClassNamed(const uint8_t* cls, const NameId& name)
{
    for (int depth = 0; cls && depth < 24; ++depth) {
        if (NameOf(cls) == name) return cls;
        cls = Ptr(cls, kStructSuper);
    }
    return nullptr;
}
// A property of the function (its own ChildProperties only) by name, or null
const uint8_t* LocalNamed(const uint8_t* fn, const NameId& name)
{
    const uint8_t* f = Ptr(fn, kStructProps);
    for (int k = 0; f && k < 4096; ++k) {
        NameId n;
        if (Rd(f + kFieldName, &n) && n == name) return f;
        f = Ptr(f, kFieldNext);
    }
    return nullptr;
}
bool FieldClassIs(const uint8_t* field, const NameId& cls)
{
    const uint8_t* const fc = Ptr(field, kFieldClass);
    NameId n;
    return fc && Rd(fc, &n) && n == cls;
}
uint32_t OffsetOf(const uint8_t* field)
{
    int32_t off = -1;
    return field && Rd(field + kPropOffset, &off) && off >= 0 && off < 0x4000 ? static_cast<uint32_t>(off) : 0x7FFFFFFF;
}

// The blueprint class's name only (the caller's class is matched first). The name can exist before the class is loaded
// (cooked export paths are names too), so the functions' and locals' names are looked up only once a status-effect
// component is calling (ResolveNames).
bool BpcName()
{
    if (!g.bpcName.valid()) g.bpcName = Lookup(L"BPC_StatusEffect_C");
    return g.bpcName.valid();
}
// The two functions' and their locals' names, looked up when a status-effect component calls (its class is loaded, so they
// exist unless an update renamed them). A failure is not kept: the next such call looks again (a few name lookups, only on
// a status-effect component's SetMaterial calls); logged once.
bool ResolveNames()
{
    if (g.namesOk) return true;
    g.applyName = Lookup(L"Apply All MID Data");
    g.removeName = Lookup(L"Remove Material Switch");
    g.applyIdx = Lookup(L"Temp_int_Array_Index_Variable_1");
    g.applyMat = Lookup(L"CallFunc_Array_Get_Item_1");
    g.removeIdx = Lookup(L"Temp_int_Array_Index_Variable");
    g.removeMat = Lookup(L"CallFunc_Array_Get_Item");
    g.intName = Lookup(L"IntProperty");
    g.objName = Lookup(L"ObjectProperty");
    g.midName = Lookup(L"MaterialInstanceDynamic");
    g.compName = Lookup(L"ActorComponent");  // (not needed for the rest: without it OrigGoing is as strict as before)
    g.namesOk = g.applyName.valid() && g.removeName.valid() && g.applyIdx.valid() && g.applyMat.valid() && g.removeIdx.valid() &&
                g.removeMat.valid() && g.intName.valid() && g.objName.valid() && g.midName.valid();
    if (!g.namesOk && !g.namesLogged) {
        g.namesLogged = true;
        Log("[switchlook] the status-effect blueprint's function or local names not found: SwitchLookRestoreFix does nothing "
            "until they are (looked up again on its next call)");
    }
    return g.namesOk;
}

// The function's two argument locals (by name, of the right property classes)
void ResolveFn(Kind kind, const uint8_t* node)
{
    Fn& f = g.fn[kind];
    f = Fn{};
    f.node = node;
    const uint8_t* const idx = LocalNamed(node, kind == kApply ? g.applyIdx : g.removeIdx);
    const uint8_t* const mat = LocalNamed(node, kind == kApply ? g.applyMat : g.removeMat);
    f.idxOff = OffsetOf(idx);
    f.matOff = OffsetOf(mat);
    if (!idx || !mat || !FieldClassIs(idx, g.intName) || !FieldClassIs(mat, g.objName) || f.idxOff >= 0x4000 || f.matOff >= 0x4000) {
        f.bad = true;
        Log("[switchlook] \"%s\"'s index / material locals not found as expected: SwitchLookRestoreFix leaves it alone",
            kind == kApply ? "Apply All MID Data" : "Remove Material Switch");
        return;
    }
    f.idxProp = idx;
    f.matProp = mat;
    Log("[switchlook] \"%s\" found: index local +0x%X, material local +0x%X", kind == kApply ? "Apply All MID Data" : "Remove Material Switch",
        f.idxOff, f.matOff);
}

struct Call {
    Kind kind = kNone;
    uint8_t* bpc = nullptr;
    uint8_t* locals = nullptr;
    int32_t idx = -1;
    uint8_t* mat = nullptr;
    uint32_t matOff = 0;
};
// Is this SetMaterial call one of the two switch calls of a status-effect component? Its arguments, read from the locals.
Call ReadCall(uint8_t* stack)
{
    Call c;
    uint8_t* const obj = Ptr(stack, kFrameObject);
    const uint8_t* const node = Ptr(stack, kFrameNode);
    const uint8_t* const code = Ptr(stack, kFrameCode);
    uint8_t* const locals = Ptr(stack, kFrameLocals);
    if (!obj || !node || !code || !locals || !BpcName()) return c;
    const uint8_t* const bpc = ClassNamed(Ptr(obj, kObjClass), g.bpcName);
    if (!bpc || Ptr(node, kObjOuter) != bpc || !ResolveNames()) return c;
    const NameId fnName = NameOf(node);
    const Kind kind = fnName == g.applyName ? kApply : fnName == g.removeName ? kRemove : kNone;
    if (kind == kNone) return c;
    Fn& f = g.fn[kind];
    if (f.node != node) ResolveFn(kind, node);
    if (f.bad) return c;
    // the call's parameters: exactly the two locals, then the end of the parameters
    uint8_t b0 = 0xFF, b9 = 0xFF, b18 = 0xFF;
    const uint8_t* p1 = nullptr;
    const uint8_t* p2 = nullptr;
    if (!Rd(code, &b0) || !Rd(code + 1, &p1) || !Rd(code + 9, &b9) || !Rd(code + 10, &p2) || !Rd(code + 18, &b18) || b0 != kExLocal ||
        b9 != kExLocal || b18 != kExEndParms || p1 != f.idxProp || p2 != f.matProp) {
        if (g_shape++ < 5) Log("[switchlook] a SetMaterial call in \"%s\" with other arguments: left alone", kind == kApply ? "Apply All MID Data" : "Remove Material Switch");
        return c;
    }
    if (!Rd(locals + f.idxOff, &c.idx) || !Rd(locals + f.matOff, &c.mat)) return c;
    c.kind = kind;
    c.bpc = obj;
    c.locals = locals;
    c.matOff = f.matOff;
    return c;
}

uint8_t* CurrentMaterial(uint8_t* comp, int32_t idx)
{
    const uint8_t* const vt = Ptr(comp, 0);
    const GetMatFn fn = reinterpret_cast<GetMatFn>(Ptr(vt, g.getSlot));
    if (!fn) return nullptr;
    __try {
        return fn(comp, idx);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// The root-set bit of a live object's item (UObjectBase::AddToRoot / RemoveFromRoot: an interlocked OR / AND of the item's flags,
// game thread only, never during a garbage collection: these run from blueprint calls and the frame's end)
// (to release: the item still holds the object at that address, whatever its flags: a rooted object is not freed by a
// collection, so the address at its own index is still the object that was rooted)
int32_t* FlagsOf(const Ref& r, bool live)
{
    uint8_t* o = nullptr;
    int32_t flags = 0, serial = 0;
    if ((live && !Alive(r)) || !ItemOf(r.index, &o, &flags, &serial) || o != r.p) return nullptr;
    uint8_t* const* chunks = nullptr;
    uint8_t* chunk = nullptr;
    if (!Rd(g.objArray + kArrayChunks, &chunks) || !Rd(chunks + (r.index >> 16), &chunk) || !chunk) return nullptr;
    return reinterpret_cast<int32_t*>(chunk + kItemSize * (r.index & 0xFFFF) + kItemFlags);
}
// An original the game made for this slot (a MaterialInstanceDynamic) is kept from garbage collection while its entry exists:
// once a second effect's start empties the blueprint's saved list, the slot's instance is the only other holder, and a
// collection in the overlap (a periodic one, or a save and load) would destroy the material the restore has to put back.
// Assets (material instances of packages) are held by their package and are left alone; so is an object already in the root
// set (the game's own). At most kMaxRooted at once.
void RootOrig(Entry* e)
{
    if (!e || e->rooted || !g.preGc || !ClassNamed(e->orig.cls, g.midName)) return;
    for (int i = 0; i < g.count; ++i)  // another entry already keeps the same object
        if (&g.e[i] != e && g.e[i].rooted && g.e[i].orig.p == e->orig.p) return;
    int32_t* const f = FlagsOf(e->orig, true);
    int32_t now = 0;
    if (!f || !Rd(f, &now) || (now & kItemRootSet)) return;
    if (g.rooted >= kMaxRooted) {
        if (g_rootFull++ == 0) Log("[switchlook] %d originals kept from garbage collection at once: more are not kept", kMaxRooted);
        return;
    }
    __try {
        _InterlockedOr(reinterpret_cast<volatile long*>(f), kItemRootSet);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    e->rooted = true;
    ++g.rooted;
    ++g_rootedTotal;
}
// The object leaves the root set (by address match at its own index, whatever its flags)
void ClearRoot(const Ref& r)
{
    if (int32_t* const f = FlagsOf(r, false)) {
        __try {
            _InterlockedAnd(reinterpret_cast<volatile long*>(f), ~kItemRootSet);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}
// The entry is going: its original leaves the root set, unless another entry of the same object takes the hold over
void Release(Entry& e)
{
    if (!e.rooted) return;
    e.rooted = false;
    --g.rooted;
    for (int i = 0; i < g.count; ++i)
        if (&g.e[i] != &e && g.e[i].orig.p == e.orig.p && !g.e[i].rooted && SameRef(g.e[i].orig, e.orig)) {
            g.e[i].rooted = true;
            ++g.rooted;
            return;
        }
    ClearRoot(e.orig);
}
// Everything at once (the key off, a new generation): every held object's bit cleared once, no hand-over (one hold per
// object: each rooted entry's object is cleared exactly once)
void ReleaseAll()
{
    for (int i = 0; i < g.count; ++i)
        if (g.e[i].rooted) {
            g.e[i].rooted = false;
            ClearRoot(g.e[i].orig);
        }
    g.count = 0;
    g.places = 0;
    g.rooted = 0;
    g.anyShown = false;
}
// An object (by address) is gone or being destroyed: its item holds another object, or Garbage / Unreachable / PendingKill
bool Gone(const uint8_t* p)
{
    int32_t index = -1, flags = 0, serial = 0;
    uint8_t* o = nullptr;
    return !p || !Rd(p + kObjIndex, &index) || !ItemOf(index, &o, &flags, &serial) || o != p || (flags & kItemDead);
}
// The object's outer (its owner for a component) is gone or being destroyed
bool OuterGone(const uint8_t* p)
{
    const uint8_t* const o = Ptr(p, kObjOuter);
    return o && Gone(o);
}
bool HasSuper(const uint8_t* cls, const uint8_t* owner);
// Anything up the object's outer chain (component, actor, level, world, package) is gone or being destroyed: a world torn
// down (LoadMap marks all its objects garbage) or a streamed-out level prepared for collection
bool ChainGone(const uint8_t* p)
{
    for (int depth = 0; p && depth < 16; ++depth) {
        const uint8_t* const o = Ptr(p, kObjOuter);
        if (!o) return false;
        if (Gone(o)) return true;
        p = o;
    }
    return false;
}
// The place is going away: its status-effect component, or what it hangs on (the child actor component that makes the
// piece, else the mesh), is gone or being destroyed, or anything up their outer chains (owner, level, world)
bool PlaceGoing(const Entry& e)
{
    const Ref& at = e.holder.p ? e.holder : e.comp;
    return !Alive(e.by) || ChainGone(e.by.p) || !Alive(at) || ChainGone(at.p);
}
// The original, or anything up its outer chain, is gone or being destroyed. Destroyed components and actors in that chain do
// not count (marked, not yet being freed: the material holds them): the first-person clothing's own instances were made on
// the meshes of a much earlier actor and are handed on to each new one, so the game itself keeps that dead mesh and actor as
// long as the instances are in use; a hold adds no object to that. The level, the world and the package still count.
bool OrigGoing(const Ref& orig)
{
    if (!Alive(orig)) return true;
    const uint8_t* p = orig.p;
    for (int depth = 0; depth < 16; ++depth) {
        const uint8_t* const o = Ptr(p, kObjOuter);
        if (!o) return false;
        if (Gone(o)) {
            int32_t index = -1, flags = 0, serial = 0;
            uint8_t* at = nullptr;
            const uint8_t* const cls = Ptr(o, kObjClass);
            if (!Rd(o + kObjIndex, &index) || !ItemOf(index, &at, &flags, &serial) || at != o || (flags & kItemUnreachable) ||
                !Ptr(o, kObjOuter) ||
                !((g.compName.valid() && ClassNamed(cls, g.compName)) || (g.actorName.valid() && ClassNamed(cls, g.actorName))))
                return true;
        }
        p = o;
    }
    return false;
}
bool InPlaced(const Entry& e, const uint8_t* m);
bool ItemChanged(const Entry& e);
bool OwnFromFile(Entry& e);
bool MeshThere(const Ref& comp, const Ref& holder, const uint8_t* cls);
int BpcState(const uint8_t* bpc, const uint8_t* mesh = nullptr);
int64_t IdleNowMs();
constexpr int64_t kIdleMinMs = 1000;
constexpr int kIdleNeed = 3;
bool IsOpen(const Entry* e) { return e - g.e < g.count; }
// An effect's instance is on the place (its own material is known and can be put back)
Entry* Open(Entry* e)
{
    if (IsOpen(e)) return e;
    std::swap(*e, g.e[g.count]);
    return &g.e[g.count++];
}
// Restored: its original is no longer held; what was seen there stays remembered
Entry* Rest(Entry* e)
{
    if (!IsOpen(e)) return e;
    Release(*e);
    e->reset = e->shown = e->through = false;
    e->quiet = 0;
    e->restNo = ++g.restNo;
    Entry* const last = &g.e[--g.count];
    if (e != last) std::swap(*e, *last);
    return last;
}
void Forget(Entry* e)
{
    e = Rest(e);
    *e = g.e[--g.places];
}
// A place whose mesh is gone and whose component has had no switch effect on (none in its pawn's list, not starting, not
// fading; unknown counts the same) for kIdleNeed sweeps and kIdleMinMs: no restore is due any more
bool WaitOver(Entry& e)
{
    if (BpcState(e.by.p) == 0) {
        e.quiet = 0;
        return false;
    }
    const int64_t now = IdleNowMs();
    if (!g.inPreGc && e.quiet < 255 && ++e.quiet == 1) e.quietMs = now;
    return e.quiet >= kIdleNeed && now - e.quietMs >= kIdleMinMs;
}
// Kept originals are released (a kept material holds its outer chain: the mesh, the character, its level and world):
//  - and the place forgotten, when the place itself is going (PlaceGoing);
//  - and the file it was made from is the place's own material from then on, when the original (or the level, world above
//    it) is going (OwnFromFile; without one the place is put at rest, its own material not known);
//  - and the place put at rest, when its piece's mesh is gone and another item is there (ItemChanged) or the wait for a new
//    mesh is over (WaitOver);
//  - kept remembered but no longer held, when the slot shows neither the original nor one of the instances placed on it
//    (the game changed the slot: an outfit or appearance rebuilt; the restore then works as before the hold: the
//    original if it is still alive, else the game's write);
//  - all of them once the key is off.
// Every 16th frame while any are kept, and in the pre-collection delegate before every garbage collection's reachability
// analysis (so no hold of ours ever keeps a world or level alive through the collection that is meant to free it). Places
// at rest hold nothing; the ones that are gone are forgotten there too.
void SweepRooted()
{
    const bool on = g_on.load(std::memory_order_relaxed);
    if (on && g.inPreGc)
        for (int i = g.places - 1; i >= g.count; --i)
            if (PlaceGoing(g.e[i])) Forget(&g.e[i]);
    if (!g.rooted && !g.anyShown && (!on || g.inPreGc || !g.count)) return;  // (else: entries waiting without a hold)
    if (!on) {
        ReleaseAll();
        return;
    }
    // every entry's state first, held or not (review gh48rev3): a hold is handed over only to an entry of the same object
    // that is itself fine, never to one that is going or shows another material (else it would stay held through the very
    // collection this sweep runs for, or go back and forth between two changed slots)
    enum : uint8_t { kFine, kOtherShown, kRests, kOrigGoes, kGoes };
    uint8_t st[kMaxEntries];
    bool held[kMaxEntries];  // (or waiting for a new mesh)
    for (int i = 0; i < g.count; ++i) {
        Entry& e = g.e[i];
        held[i] = e.rooted;
        if (PlaceGoing(e)) {
            st[i] = kGoes;
        } else if (OrigGoing(e.orig)) {
            st[i] = kOrigGoes;
        } else if (!MeshThere(e.comp, e.holder, e.cls) || ChainGone(e.comp.p)) {  // the piece's mesh is gone, its maker is there
            held[i] = true;
            const bool over = WaitOver(e);
            st[i] = over || ItemChanged(e) ? kRests : kFine;
            if (over) ++g_waitEnded;
        } else {
            uint8_t* const cur = CurrentMaterial(e.comp.p, e.slot);
            st[i] = cur && cur != e.orig.p && !InPlaced(e, cur) ? kOtherShown : kFine;
        }
    }
    bool anyShown = false;
    for (int i = 0; i < g.count; ++i) {
        Entry& e = g.e[i];
        if (e.rooted && st[i] != kFine) {
            e.rooted = false;
            int to = -1;
            for (int k = 0; k < g.count && to < 0; ++k)
                if (k != i && st[k] == kFine && !g.e[k].rooted && SameRef(g.e[k].orig, e.orig)) to = k;
            if (to >= 0) {
                g.e[to].rooted = true;  // handed over: still held, not a release
                g.e[to].shown = false;  // (it holds now: nothing to take again; review gh48rev4 nit)
                ++g_handedOver;
            } else {
                --g.rooted;
                ClearRoot(e.orig);
                if (st[i] > kOtherShown) ++g_releasedGone; else ++g_releasedShown;
                if (g.inPreGc) ++g_releasedPreGc;
                if (st[i] == kOtherShown)  // every entry of this object may take it again once its slot is back
                    for (int k = 0; k < g.count; ++k)
                        if (st[k] <= kOtherShown && SameRef(g.e[k].orig, e.orig)) g.e[k].shown = true;
            }
        }
        if (e.shown && st[i] == kFine && !e.rooted) {  // the slot shows the original or a placed instance again: held again
            e.shown = false;
            RootOrig(&e);
            if (e.rooted) ++g_retaken;
        }
        if (e.shown && st[i] <= kOtherShown) anyShown = true;
    }
    g.anyShown = anyShown;
    for (int i = g.count - 1; i >= 0; --i) {  // only entries that held an original (or waited): the others hold nothing up
        if (st[i] == kOrigGoes && OwnFromFile(g.e[i])) continue;  // (stays open: its own material is known again)
        if (st[i] <= kOtherShown || !held[i]) continue;
        if (st[i] == kOrigGoes) g.e[i].orig = g.e[i].base = Ref{};  // (never put back: it would hold the level that is going)
        if (st[i] == kGoes) Forget(&g.e[i]); else Rest(&g.e[i]);
        st[i] = st[g.count];
        held[i] = held[g.count];
    }
}

// ---- which place is it ----
bool FieldOf(FieldAt& at, const uint8_t* cls, const NameId& name, const NameId& fc);
// The names a place needs (engine names, there from the start; `form` once the blueprint's class is loaded). Any of them
// missing only turns its part off: no holder (a place is its mesh, as for the body), no effect known for an instance
void PlaceNames()
{
    if (g.placeOk) return;
    g.actorName = Lookup(L"Actor");
    g.parentName = Lookup(L"ParentComponent");
    g.weakName = Lookup(L"WeakObjectProperty");
    g.childName = Lookup(L"ChildActor");
    g.instParentName = Lookup(L"Parent");
    g.formField = Lookup(L"form");
    if (!g.attachName.valid()) g.attachName = Lookup(L"AttachParent");
    if (!g.objName.valid()) g.objName = Lookup(L"ObjectProperty");
    if (!g.midName.valid()) g.midName = Lookup(L"MaterialInstanceDynamic");
    if (!g.transientName.valid()) g.transientName = Lookup(L"/Engine/Transient");
    g.placeOk = g.actorName.valid() && g.parentName.valid() && g.weakName.valid() && g.childName.valid() && g.instParentName.valid() &&
                g.formField.valid() && g.attachName.valid() && g.objName.valid() && g.midName.valid() && g.transientName.valid();
    if (!g.placeOk && !g.placeLogged) {
        g.placeLogged = true;
        Log("[switchlook] some names of a character's clothing or of the effect not found (child actor %d, attach parent %d, effect "
            "form %d): what needs them works as if it were not there", g.parentName.valid() && g.weakName.valid() && g.childName.valid(),
            g.attachName.valid(), g.formField.valid());
    }
}
// The child actor component that made this mesh's actor (AActor.ParentComponent, a weak pointer), if that actor is the one
// it holds now; none for a mesh of the character itself, a bow, a quiver
uint8_t* HolderOf(const uint8_t* mesh)
{
    const uint8_t* const actor = Ptr(mesh, kObjOuter);
    if (!actor || Gone(actor)) return nullptr;
    PlaceNames();
    const uint8_t* const cls = Ptr(actor, kObjClass);
    if (!FieldOf(g.parentAt, cls, g.parentName, g.weakName)) {
        if (!g.holderLogged && g.actorName.valid() && ClassNamed(cls, g.actorName)) {
            g.holderLogged = true;
            Log("[switchlook] Actor.ParentComponent not found: clothing made anew in the middle of an effect is not recognised");
        }
        return nullptr;
    }
    int32_t weak[2] = {-1, 0};  // FWeakObjectPtr: index, serial (0: none)
    uint8_t* h = nullptr;
    int32_t flags = 0, serial = 0;
    if (!Rd(actor + g.parentAt.off, &weak) || !weak[1] || !ItemOf(weak[0], &h, &flags, &serial) || !h || serial != weak[1] ||
        (flags & kItemDead) || !FieldOf(g.childAt, Ptr(h, kObjClass), g.childName, g.objName) || Ptr(h, g.childAt.off) != actor)
        return nullptr;
    return h;
}
// The place's maker has made an actor of another class since: another item is worn there
bool ItemChanged(const Entry& e)
{
    if (!e.holder.p || !FieldOf(g.childAt, e.holder.cls, g.childName, g.objName)) return false;
    const uint8_t* const child = Ptr(e.holder.p, g.childAt.off);
    return child && !Gone(child) && Ptr(child, kObjClass) != e.cls;
}
// The mesh seen last is still there and still this piece's. (Address, index, class, name and outer can all come back after a
// garbage collection: every item's root mesh has one name, and a new actor can be at an old one's address)
bool MeshThere(const Ref& comp, const Ref& holder, const uint8_t* cls)
{
    return Alive(comp) && Ptr(comp.outer, kObjClass) == cls && (!holder.p || HolderOf(comp.p) == holder.p);
}
// Is it the remembered piece's mesh, the one seen last or one made since (`h`: the mesh's holder)?
bool SamePiece(const Ref& comp, const Ref& holder, const uint8_t* cls, const uint8_t* mesh, const uint8_t* h)
{
    if (cls != Ptr(Ptr(mesh, kObjOuter), kObjClass)) return false;
    if (!holder.p) return comp.p == mesh && Alive(comp);
    return holder.p == h && comp.name == NameOf(mesh) && Alive(holder);
}
// The place of this live mesh's slot for this component, open or at rest
Entry* PlaceOf(const uint8_t* comp, const uint8_t* bpc, int32_t slot)
{
    const uint8_t* const h = HolderOf(comp);
    for (int i = 0; i < g.places; ++i) {
        Entry& e = g.e[i];
        if (e.slot != slot || e.by.p != bpc || (e.comp.p != comp && (!h || e.holder.p != h))) continue;
        if (!Alive(e.by) || (!e.holder.p && !Alive(e.comp))) Forget(&g.e[i--]);  // (another object at its address now)
        else if (SamePiece(e.comp, e.holder, e.cls, comp, h)) {
            OwnFromFile(e);
            return &e;
        }
    }
    return nullptr;
}
// The material file a dynamic instance was made from (its Parent; the engine allows only files there); none for a file
Ref FileOf(const uint8_t* m)
{
    if (!m || !g.midName.valid() || !ClassNamed(Ptr(m, kObjClass), g.midName)) return Ref{};
    PlaceNames();
    if (!FieldOf(g.instParentAt, Ptr(m, kObjClass), g.instParentName, g.objName)) return Ref{};
    return MakeRef(Ptr(m, g.instParentAt.off));
}
// `m` is the place's own material from now on (`fx`: an effect's instance; what those are made from is nobody's own)
void SetOwn(Entry* e, uint8_t* m, const uint8_t* fx)
{
    e->orig = MakeRef(m);
    e->base = e->holder.p ? FileOf(m) : Ref{};
    if (e->base.p && e->base.p == FileOf(fx).p) e->base = Ref{};
}
// The place's own material is an instance the game made, and it is gone or going (its level or world is, and every object in
// it): it can be neither held nor put back. Then the file it was made from is the place's own. That is what the game shows
// after the same map change without an effect: the clothing made anew in the new world wears the files, and in first person the
// player's tick makes a new instance of each (only for its wall clipping parameter). The first-person clothing's instances are
// made on its meshes, so a fast travel or a door to another map takes them all; the third-person clothing wears the files
// themselves. Only for clothing (a place with a maker): the head's and body's instances carry the character's looks, no file
// has those; they are made on the character's own meshes and last as long. No file, or gone too: false, nothing changed
bool OwnFromFile(Entry& e)
{
    if (!e.base.p || !e.orig.p || !OrigGoing(e.orig) || OrigGoing(e.base)) return false;
    Release(e);
    e.orig = e.base;
    e.base = Ref{};
    e.shown = false;
    ++g_ownFile;
    return true;
}
// The open entry of this live mesh's slot
Entry* Find(const uint8_t* comp, int32_t slot)
{
    for (int i = 0; i < g.count; ++i)
        if (g.e[i].comp.p == comp && g.e[i].slot == slot && MeshThere(g.e[i].comp, g.e[i].holder, g.e[i].cls)) return &g.e[i];
    return nullptr;
}
// A new place, at rest. The table (almost) full: the ones that are gone make room, then the one longest at rest
Entry* Insert()
{
    if (g.places * 4 >= kMaxEntries * 3)
        for (int i = g.places - 1; i >= 0; --i)
            if (!Alive(g.e[i].by) || !Alive(g.e[i].holder.p ? g.e[i].holder : g.e[i].comp)) Forget(&g.e[i]);
    if (g.places >= kMaxEntries && g.places > g.count) {
        int old = g.count;
        for (int i = g.count + 1; i < g.places; ++i)
            if (g.e[i].restNo < g.e[old].restNo) old = i;
        Forget(&g.e[old]);
    }
    if (g.places >= kMaxEntries) return nullptr;
    Entry* const e = &g.e[g.places++];
    *e = Entry{};
    e->restNo = ++g.restNo;
    return e;
}
bool InPlaced(const Entry& e, const uint8_t* m)
{
    if (!m) return false;
    for (int k = 0; k < e.n; ++k)
        if (e.placed[k].p == m && Alive(e.placed[k])) return true;
    return false;
}
// Did a status-effect component put `m` on any slot (as far as remembered)?
bool Noted(const uint8_t* m)
{
    if (!m) return false;
    for (int i = 0; i < g.places; ++i)
        if (InPlaced(g.e[i], m)) return true;
    return false;
}
// Did this component put `m` on this slot of any mesh (the blueprint's instances are shared by the meshes of one name)? And
// for which effect
bool NotedBy(const uint8_t* bpc, int32_t idx, const uint8_t* m, Ref* form)
{
    bool found = false;
    for (int i = 0; m && i < g.places; ++i) {
        const Entry& e = g.e[i];
        if (e.slot != idx || e.by.p != bpc) continue;
        for (int k = 0; k < e.n; ++k) {
            if (e.placed[k].p != m || !Alive(e.placed[k]) || !Alive(e.by)) continue;
            found = true;
            *form = e.form[k];
            if (form->p) return true;
        }
    }
    return found;
}
// An instance nobody noted (the key switched on in the middle of an effect) that must be a status effect's: a dynamic
// instance in the transient package, made from the same material as one known to be
bool FxLike(const uint8_t* m, const uint8_t* fx)
{
    if (!m || !fx || !g.midName.valid() || !g.transientName.valid() || !ClassNamed(Ptr(m, kObjClass), g.midName)) return false;
    const uint8_t* const o = Ptr(m, kObjOuter);
    if (!o || NameOf(o) != g.transientName || Ptr(o, kObjOuter)) return false;
    if (!FieldOf(g.instParentAt, Ptr(m, kObjClass), g.instParentName, g.objName)) return false;
    const uint8_t* const p = Ptr(m, g.instParentAt.off);
    return p && HasSuper(Ptr(fx, kObjClass), g.instParentAt.owner) && Ptr(fx, g.instParentAt.off) == p;
}
// Remembered as the newest on the place (one known already moves up: the ring's, given back at each end of an effect over it,
// is never pushed out by those). No room: a dead one goes, else the oldest
void Push(Entry* e, uint8_t* mat, const Ref& form)
{
    const Ref r = MakeRef(mat);
    if (!r.p) return;
    int out = -1;
    for (int k = 0; k < e->n; ++k)
        if (SameRef(e->placed[k], r)) out = k;
    if (out < 0 && e->n == kPlaced) {
        for (int k = 0; k < kPlaced && out < 0; ++k)
            if (!Alive(e->placed[k])) out = k;
        if (out < 0) out = 0;
    }
    if (out >= 0) {
        for (int k = out; k + 1 < e->n; ++k) {
            e->placed[k] = e->placed[k + 1];
            e->form[k] = e->form[k + 1];
        }
        --e->n;
    }
    e->placed[e->n] = r;
    e->form[e->n++] = form;
}

// Logs: the first 20 events, then at most one every 5 s
bool LogDue()
{
    static uint64_t lastMs = 0;
    static int lines = 0;
    const uint64_t now = GetTickCount64();
    if (lines < 20 || now - lastMs >= 5000) {
        ++lines;
        lastMs = now;
        return true;
    }
    return false;
}

void TraceAnew() {}
void Trace(const char*, const uint8_t*, int32_t, const uint8_t*, const uint8_t*, const uint8_t*, bool = false) {}

Ref FormNow(const uint8_t* bpc);
bool StillOn(const uint8_t* bpc, const uint8_t* mesh, const Ref& form);
void FlagsStillOn(uint8_t* comp);

// Another live status-effect component's instance is on this slot: left as the game does it. (`clear`: an entry whose
// component is gone is forgotten)
bool OthersEntry(const uint8_t* comp, const uint8_t* bpc, int32_t idx, bool clear)
{
    Entry* const e = Find(comp, idx);
    if (!e || Is(e->by, bpc)) return false;
    if (Alive(e->by) || !clear) return true;
    Forget(e);
    return false;
}
// An effect's instance `mat` goes on the slot. If the slot shows an effect's instance now, its own material stays what it
// was (or stays unknown); else what it shows is its own material from now on. Either way the instance is noted
Entry* PutOn(uint8_t* comp, uint8_t* bpc, int32_t idx, uint8_t* mat, const Ref& form, uint8_t* cur, const char** rule, bool* newMesh)
{
    Entry* e = PlaceOf(comp, bpc, idx);
    const bool open = e && IsOpen(e), same = e && e->comp.p == comp;
    const bool fx = Noted(cur) || FxLike(cur, mat);
    const Ref c = MakeRef(comp), b = MakeRef(bpc), o = fx ? Ref{} : MakeRef(cur);
    *newMesh = e && !same;
    if (!c.p || !b.p) {
        if (e) Rest(e);
        ++g_untracked;
        *rule = "own-unknown";
        return nullptr;
    }
    const bool keeps = fx && e && e->orig.p && (open || Alive(e->orig));
    if (!e) e = Insert();
    if (!e) {
        if (g_full++ == 0) Log("[switchlook] %d mesh slots followed at once: more are left as the game does them", kMaxEntries);
        *rule = "table-full";
        return nullptr;
    }
    if (*newMesh && (open || fx)) ++g_againApply;
    e->comp = c;
    e->holder = MakeRef(HolderOf(comp));
    e->cls = Ptr(c.outer, kObjClass);
    e->slot = idx;
    e->by = b;
    e->quiet = 0;
    e->through = false;
    if (keeps) {  // a switch over its own switch
        e = Open(e);
        RootOrig(e);
        *rule = "over-own";
    } else if (o.p) {
        Release(*e);
        e->reset = open && same;  // (something else changed the slot while it was switched)
        e->shown = false;
        SetOwn(e, cur, mat);
        e = Open(e);
        RootOrig(e);
        *rule = "new-orig";
    } else {  // no material, or an effect's instance of unknown origin
        e = Rest(e);
        e->orig = e->base = Ref{};
        ++g_untracked;
        *rule = "own-unknown";
    }
    Push(e, mat, form);
    return e;
}
// "Apply All MID Data" is about to put `mat` on the slot
void OnApply(uint8_t* comp, uint8_t* bpc, int32_t idx, uint8_t* mat)
{
    ++g_applies;
    if (idx < 0 || idx > 255) return;
    if (OthersEntry(comp, bpc, idx, true)) {  // two status-effect components on one mesh: as the game does it
        ++g_otherBpc;
        Trace("apply other-bpc", comp, idx, mat, nullptr, bpc);
        return;
    }
    const char* rule = "";
    bool newMesh = false;
    const Entry* const e = PutOn(comp, bpc, idx, mat, FormNow(bpc), CurrentMaterial(comp, idx), &rule, &newMesh);
    char what[48];
    snprintf(what, sizeof what, "apply %s", rule);
    Trace(what, comp, idx, mat, e ? e->orig.p : nullptr, bpc, newMesh);
}

// Is `mat` the own material of the same slot of ANOTHER mesh of this component? The blueprint keeps one saved list per mesh
// NAME (MeshData), so of two meshes with one mesh asset (the first- and third-person body, an outfit piece and its
// first-person copy) the second gets the first one's materials back. The other mesh may be gone by then (made anew in the
// middle of the effect): it counts when its actor was of the class of this mesh's actor, as the two copies of one piece
// are (the name starts with that class).
bool OtherMeshOriginal(const uint8_t* bpc, const uint8_t* comp, const Entry* self, int32_t idx, const uint8_t* mat)
{
    const uint8_t* const cls = Ptr(Ptr(comp, kObjOuter), kObjClass);
    for (int i = 0; mat && i < g.places; ++i) {
        const Entry& o = g.e[i];
        if (&o != self && o.slot == idx && o.orig.p == mat && o.by.p == bpc && o.comp.p != comp && Alive(o.orig) && Alive(o.by) &&
            ((cls && o.cls == cls) || MeshThere(o.comp, o.holder, o.cls)))
            return true;
    }
    return false;
}

// A dynamic instance the game made for a mesh (its outer) of this mesh's item, this one or an earlier one: a first-person
// piece's own material, handed on to each new mesh
bool MadeForItem(const uint8_t* m, const uint8_t* comp)
{
    if (!m || !g.midName.valid() || !g.compName.valid() || !ClassNamed(Ptr(m, kObjClass), g.midName)) return false;
    const uint8_t* const o = Ptr(m, kObjOuter);
    return o && ClassNamed(Ptr(o, kObjClass), g.compName) && Ptr(Ptr(o, kObjOuter), kObjClass) == Ptr(Ptr(comp, kObjOuter), kObjClass);
}

// "Remove Material Switch" is about to write `mat` back. Returns what goes on the slot instead (null: the game's write):
//  1. an instance whose effect is STILL ON for the wearer: the game is right (Invisibility over a Chameleon ring ends: bow
//     and arrows get the ring's instance back, their only way to get it), the place stays open;
//  2. the place's own material: the game is right;
//  3. another instance this component switched to, or another mesh's own material: never right. A slot that shows a material
//     of its own (a piece made anew in its real materials) keeps it; one that shows an instance gets its own one back, if
//     it is known;
//  4. anything else: the game's write.
uint8_t* OnRemove(uint8_t* comp, uint8_t* bpc, int32_t idx, uint8_t* mat)
{
    uint8_t* const cur = CurrentMaterial(comp, idx);
    const bool others = OthersEntry(comp, bpc, idx, false);
    const char* rule = "";
    bool newMesh = false;
    Ref form;
    Entry* e = others ? nullptr : PlaceOf(comp, bpc, idx);  // (first: a place whose mesh is another object now is forgotten)
    const bool noted = NotedBy(bpc, idx, mat, &form);
    if (noted && StillOn(bpc, comp, form)) {
        ++g_stillOn;
        if (!others) {
            e = PutOn(comp, bpc, idx, mat, form, cur, &rule, &newMesh);
            if (e) e->through = IsOpen(e);
            FlagsStillOn(comp);
        }
        Trace("remove still-on", comp, idx, mat, nullptr, bpc, newMesh);
        return nullptr;
    }
    const bool open = e && IsOpen(e), same = e && e->comp.p == comp;
    const bool shows = cur && !Noted(cur) && !FxLike(cur, noted ? mat : e && e->n && Alive(e->placed[e->n - 1]) ? e->placed[e->n - 1].p : nullptr);  // no instance
    const bool known = e && Alive(e->orig);
    newMesh = e && !same;
    if (newMesh && open) ++g_againRemove;
    // clothing (a place with a maker) only: the saved list outlived an item taken off and put on again, and holds an instance
    // of an earlier mesh of its first-person copy
    const bool earlier = e && e->holder.p && MadeForItem(mat, comp) && Ptr(mat, kObjOuter) != comp;
    const bool anew = newMesh || (e && e->holder.p && MadeForItem(cur, comp));
    uint8_t* sub = nullptr;
    if (e && mat && mat == e->orig.p && (!shows || cur == mat || (same && !(earlier && anew)))) {
        rule = open ? "remove normal" : "remove at-rest normal";
        if (open) ++g_normal;
    } else {
        const bool fx = noted || (!shows && FxLike(mat, cur));
        const bool other = !fx && e && mat && !e->reset &&
                           ((newMesh && mat == e->orig.p) || earlier || OtherMeshOriginal(bpc, comp, e, idx, mat));
        // a mesh made anew in its real materials: what it shows is its own from now on. (The mesh seen last showing something
        // else: its remembered one, as ever, unless the game made that something for this item: a new mesh at the old one's
        // address, or a new look)
        if ((fx || other) && shows && cur != mat && !(known && cur == e->orig.p) && (fx || anew) && !(known && open && !anew)) {
            sub = cur;
            const uint64_t n = ++g_keptShown;
            if (LogDue())
                Log("[switchlook] restore of slot %d on mesh %p would put %s (%p) on a slot that shows a material of its own: that one (%p) "
                    "kept (%llu so far)", idx, comp, fx ? "a status-effect instance" : "another mesh's original", mat, cur,
                    static_cast<unsigned long long>(n));
            rule = "remove kept-shown";
        } else if ((fx || other) && known && (open || !shows || cur == e->orig.p)) {
            sub = e->orig.p;
            const uint64_t n = fx ? ++g_corrected : ++g_aliased;
            if (!open) ++g_again;
            if (LogDue())
                Log("[switchlook] restore of slot %d on mesh %p would put back %s (%p): its original (%p) put back instead (%llu so far)%s",
                    idx, comp, fx ? "a status-effect instance" : "another mesh's original", mat, sub, static_cast<unsigned long long>(n),
                    open ? "" : " (a repeat restore)");
            CrashEvent(kEvKey, reinterpret_cast<uint64_t>(comp), static_cast<uint64_t>(idx), fx ? 0 : 1, "switch look back");
            rule = fx ? (open ? "remove own-back" : "remove at-rest own-back") : (open ? "remove own-not-copys" : "remove at-rest own-not-copys");
        } else {
            if (open) ++g_otherWrite;
            rule = !e ? "remove no-place" : open ? "remove other-write" : "remove at-rest other-write";
        }
    }
    Trace(rule, comp, idx, mat, sub ? sub : e ? e->orig.p : nullptr, bpc, newMesh);
    if (e) {
        e = Rest(e);
        if (newMesh) {
            e->comp = MakeRef(comp);
            e->holder = MakeRef(HolderOf(comp));
        }
        if (sub && sub == cur && !(known && sub == e->orig.p)) SetOwn(e, cur, noted ? mat : e->n ? e->placed[e->n - 1].p : nullptr);
    }
    return sub;
}

bool OnGt()
{
    const DWORD t = g_testGt.load(std::memory_order_relaxed);
    return (t && GetCurrentThreadId() == t) || NpcPacingOnGameThread();
}

// switched off and on since: nothing remembered from before (slots and flags)
void NewGen()
{
    const uint32_t gen = g_gen.load(std::memory_order_relaxed);
    if (gen == g.gen) return;
    g.gen = gen;
    ReleaseAll();
    g.caps = 0;
}

void ExecHook(uint8_t* context, uint8_t* stack, void* result)
{
    const bool on = g_on.load(std::memory_order_relaxed);
    if (context && g_missOn.load(std::memory_order_relaxed) && OnGt()) MissSeeCall(stack, false);  // SwitchLookApplyFix
    if (on && context && OnGt()) {
        NewGen();
        const Call c = ReadCall(stack);
        if (c.kind == kApply) {
            OnApply(context, c.bpc, c.idx, c.mat);
        } else if (c.kind == kRemove) {
            uint8_t* const sub = OnRemove(context, c.bpc, c.idx, c.mat);
            if (sub) Wr(c.locals + c.matOff, sub);  // the exec function reads its argument from this local
        }
    }
    g.original(context, stack, result);
}

// ---- Phase B (gh48b, 2026-12-07): the flags the effect's start sets and its restore writes back wrongly ----
// A field by name in the struct or its parents (`owner`: the struct that declares it)
const uint8_t* FieldIn(const uint8_t* st, const NameId& name, const uint8_t** owner)
{
    for (int depth = 0; st && depth < 24; ++depth) {
        const uint8_t* f = Ptr(st, kStructProps);
        for (int k = 0; f && k < 1024; ++k) {
            NameId n;
            if (Rd(f + kFieldName, &n) && n == name) {
                if (owner) *owner = st;
                return f;
            }
            f = Ptr(f, kFieldNext);
        }
        st = Ptr(st, kStructSuper);
    }
    return nullptr;
}
bool HasSuper(const uint8_t* cls, const uint8_t* owner)
{
    for (int depth = 0; cls && owner && depth < 24; ++depth) {
        if (cls == owner) return true;
        cls = Ptr(cls, kStructSuper);
    }
    return false;
}
// An FBoolProperty's byte (base + its offset + ByteOffset), ByteMask and FieldMask
bool BoolLoc(const uint8_t* f, uint32_t base, uint32_t* byte, uint8_t* mask, uint8_t* field)
{
    uint8_t bo = 0, m = 0, fm = 0;
    const uint32_t off = OffsetOf(f);
    if (!f || off >= 0x4000 || !FieldClassIs(f, g.boolName) || !Rd(f + kBoolByteOffset, &bo) || !Rd(f + kBoolByteMask, &m) ||
        !Rd(f + kBoolFieldMask, &fm) || !m)
        return false;
    *byte = base + off + bo;
    *mask = m;
    if (field) *field = fm ? fm : m;
    return true;
}
void WriteBool(uint8_t* at, uint8_t mask, uint8_t field, bool v)
{
    uint8_t b = 0;
    if (Rd(at, &b)) Wr(at, static_cast<uint8_t>((b & ~field) | (v ? mask : 0)));
}
// The names Phase B needs, looked up on a status-effect component's first call of one of the three setters (not kept on
// failure, logged once). A flag's or the fingerprint's name missing only turns that part off.
bool ResolveBitNames()
{
    if (g.bNamesOk) return true;
    for (int k = 0; k < kBits; ++k) g.bitName[k] = Lookup(kBitPropName[k]);
    for (int i = 0; i < kFp; ++i) g.fpName[i] = Lookup(kFpName[i]);
    g.overlayName = Lookup(L"OverlayMaterial");
    g.boolName = Lookup(L"BoolProperty");
    g.compDataName = Lookup(L"CompData");
    g.attachName = Lookup(L"AttachParent");
    g.transientName = Lookup(L"/Engine/Transient");
    if (!g.objName.valid()) g.objName = Lookup(L"ObjectProperty");
    if (!g.midName.valid()) g.midName = Lookup(L"MaterialInstanceDynamic");
    if (!g.removeName.valid()) g.removeName = Lookup(L"Remove Material Switch");
    g.bNamesOk = g.boolName.valid() && g.objName.valid() && g.midName.valid();
    if (!g.bNamesOk && !g.bNamesLogged) {
        g.bNamesLogged = true;
        Log("[switchlook] BoolProperty / ObjectProperty / MaterialInstanceDynamic names not found: the flags (ray tracing, custom "
            "depth, dither) are left as the game writes them until they are");
    }
    return g.bNamesOk;
}
// Flag k's location on this component (found once on the first component's classes; a component whose classes do not
// include the declaring class: none)
const BitLoc* LocOf(int k, const uint8_t* comp)
{
    BitLoc& L = g.bit[k];
    const uint8_t* const cls = Ptr(comp, kObjClass);
    if (!L.mask) {
        if (g.bitTried[k] || !g.bitName[k].valid()) return nullptr;
        g.bitTried[k] = true;
        const uint8_t* owner = nullptr;
        const uint8_t* const f = FieldIn(cls, g.bitName[k], &owner);
        if (!f || !BoolLoc(f, 0, &L.byte, &L.mask, nullptr)) {
            L = BitLoc{};
            Log("[switchlook] %ls not found as a bool on the component's classes: that flag is left as the game writes it",
                kBitPropName[k]);
            return nullptr;
        }
        if (g.natByte[k] && (L.byte != g.natByte[k] || (g.natMask[k] && L.mask != g.natMask[k]))) {
            Log("[switchlook] %ls found at +0x%X mask 0x%X but its native setter tests +0x%X mask 0x%X: that flag is left as the "
                "game writes it", kBitPropName[k], L.byte, L.mask, g.natByte[k], g.natMask[k]);
            L = BitLoc{};
            return nullptr;
        }
        L.owner = owner;
        Log("[switchlook] %ls at +0x%X mask 0x%X%s", kBitPropName[k], L.byte, L.mask, g.natByte[k] ? " (as its native setter)" : "");
    }
    return HasSuper(cls, L.owner) ? &L : nullptr;
}
// MeshComponent.OverlayMaterial (the overlay effects' instance); without it the ray-tracing piece is off (an overlay over
// another effect could not be told from the flag's own value)
bool OverlayLoc(const uint8_t* comp)
{
    const uint8_t* const cls = Ptr(comp, kObjClass);
    if (!g.overlayOff && !g.overlayTried) {
        g.overlayTried = true;
        const uint8_t* owner = nullptr;
        const uint8_t* const f = g.overlayName.valid() ? FieldIn(cls, g.overlayName, &owner) : nullptr;
        const uint32_t off = OffsetOf(f);
        if (f && FieldClassIs(f, g.objName) && off < 0x4000 && off) {
            g.overlayOff = off;
            g.overlayOwner = owner;
        } else {
            Log("[switchlook] MeshComponent.OverlayMaterial not found: the ray-tracing flag is left as the game writes it");
        }
    }
    return g.overlayOff && HasSuper(cls, g.overlayOwner);
}
// The view fingerprint: bOwnerNoSee, bOnlyOwnerSee, bHiddenInGame, bVisible, CastShadow (bit i = the value, bit 8 + i = found)
// and the component's attach parent (bits 16-63: the game moves a held weapon's one component between the first- and
// third-person meshes, and sets its ray-tracing flag itself on a view switch, natively; seen gh48fix H1-TL)
uint64_t Fingerprint(const uint8_t* comp)
{
    const uint8_t* const cls = Ptr(comp, kObjClass);
    if (!g.fpTried) {
        g.fpTried = true;
        int found = 0;
        for (int i = 0; i < kFp; ++i) {
            BitLoc& L = g.fpLoc[i];
            const uint8_t* owner = nullptr;
            const uint8_t* const f = g.fpName[i].valid() ? FieldIn(cls, g.fpName[i], &owner) : nullptr;
            if (f && BoolLoc(f, 0, &L.byte, &L.mask, nullptr)) {
                L.owner = owner;
                ++found;
            } else {
                L = BitLoc{};
            }
        }
        const uint8_t* owner = nullptr;
        const uint8_t* const a = g.attachName.valid() ? FieldIn(cls, g.attachName, &owner) : nullptr;
        const uint32_t off = OffsetOf(a);
        if (a && FieldClassIs(a, g.objName) && off && off < 0x4000) {
            g.attachOff = off;
            g.attachOwner = owner;
        }
        Log("[switchlook] view fingerprint: %d of %d flags found, attach parent %s", found, kFp, g.attachOff ? "found" : "not found");
    }
    uint64_t fp = 0;
    for (int i = 0; i < kFp; ++i) {
        const BitLoc& L = g.fpLoc[i];
        uint8_t b = 0;
        if (!L.mask || !HasSuper(cls, L.owner) || !Rd(comp + L.byte, &b)) continue;
        fp |= uint64_t{(b & L.mask) ? 1u : 0u} << i;
        fp |= uint64_t{1} << (8 + i);
    }
    if (g.attachOff && HasSuper(cls, g.attachOwner)) fp |= reinterpret_cast<uint64_t>(Ptr(comp, g.attachOff)) << 16;
    return fp;
}
// A dynamic material instance that may be a status effect's. The blueprint calls CreateDynamicMaterialInstance(self, ...),
// but in game (s124b dumps: 194 of 194) its instances have the transient package as outer, not the component; the game's
// own per-character instances have their mesh as outer. Either outer counts (a transient instance of something else only
// makes a start keep what it remembered or remember nothing: the game's write, never a wrong value).
bool IsFxMid(const uint8_t* m)
{
    if (!m || !ClassNamed(Ptr(m, kObjClass), g.midName)) return false;
    const uint8_t* const o = Ptr(m, kObjOuter);
    if (!o) return false;
    if (ClassNamed(Ptr(o, kObjClass), g.bpcName)) return true;
    return g.transientName.valid() && NameOf(o) == g.transientName && !Ptr(o, kObjOuter);
}
// Is the component under a status-effect now (a slot shows an instance a status-effect component placed, or one that looks
// like one, or its overlay does)? A start then is a second effect over the first: the flags already show the first
// effect's values, the remembered ones stay (review s124-review 3: Noted is the signal that works in game).
bool UnderEffect(uint8_t* comp)
{
    for (int i = 0, nulls = 0; i < 64 && nulls < 4; ++i) {
        const uint8_t* const m = CurrentMaterial(comp, i);
        if (!m) {
            ++nulls;
            continue;
        }
        nulls = 0;
        if (Noted(m) || IsFxMid(m)) return true;
    }
    return g.overlayOff && HasSuper(Ptr(comp, kObjClass), g.overlayOwner) && IsFxMid(Ptr(comp, g.overlayOff));
}
// The mesh's remembered flags; of a piece made anew: the ones its earlier mesh had
Cap* FindCap(const uint8_t* comp)
{
    bool pieces = false;
    for (int i = 0; i < g.caps; ++i) {
        const Cap& c = g.cap[i];
        pieces |= c.holder.p != nullptr;
        if (c.comp.p == comp && !c.holder.p && !Alive(c.comp)) g.cap[i--] = g.cap[--g.caps];  // (another object at its address now)
    }
    const uint8_t* const h = pieces ? HolderOf(comp) : nullptr;
    for (int i = 0; i < g.caps; ++i) {
        Cap& c = g.cap[i];
        if ((c.comp.p != comp && (!h || c.holder.p != h)) || !SamePiece(c.comp, c.holder, c.cls, comp, h)) continue;
        if (c.comp.p == comp && Alive(c.comp)) return &c;
        const Ref r = MakeRef(const_cast<uint8_t*>(comp));
        if (!r.p) return nullptr;
        c.comp = r;
        c.moved = true;
        return &c;
    }
    return nullptr;
}
Cap* AddCap(uint8_t* comp)
{
    if (g.caps >= kMaxCaps)
        for (int i = g.caps - 1; i >= 0; --i)
            if (!Alive(g.cap[i].holder.p ? g.cap[i].holder : g.cap[i].comp)) g.cap[i] = g.cap[--g.caps];
    if (g.caps >= kMaxCaps)
        for (int i = g.caps - 1; i >= 0; --i)  // (then the pieces whose mesh is gone)
            if (!Alive(g.cap[i].comp)) g.cap[i] = g.cap[--g.caps];
    if (g.caps >= kMaxCaps) {
        if (g_capFull++ == 0) Log("[switchlook] %d components' flags followed at once: more are left as the game does them", kMaxCaps);
        return nullptr;
    }
    const Ref r = MakeRef(comp);
    if (!r.p) return nullptr;
    Cap& c = g.cap[g.caps++];
    c = Cap{};
    c.comp = r;
    c.holder = MakeRef(HolderOf(comp));
    c.cls = Ptr(r.outer, kObjClass);
    return &c;
}
// The view flag k was remembered in (of a piece made anew: without the attach parent, which was made anew with it)
bool SameView(const Cap& c, int k)
{
    const uint64_t now = Fingerprint(c.comp.p);
    return now == c.fp[k] || (c.moved && (now & 0xFFFF) == (c.fp[k] & 0xFFFF));
}

enum BitKind { kBitOther = 0, kBitStart = 1, kBitRestore = 2 };
struct BitCall {
    BitKind kind = kBitOther;
    bool bpc = false;        // a status-effect component's own function calls
    uint8_t* arg = nullptr;  // the restore's argument (a local, or CompData's member in this call's parameter copy)
    uint8_t argMask = 0, argField = 0;
    bool argVal = false;     // the value the game is about to write
};
// Who calls, and is it the restore?
//  - ray tracing: a bool local holding true, then the end of the parameters (Remove Material Switch's
//    `SetVisibleInRayTracing(Not(bDisallowNanite))` +0xCF, the overlay end's +0x3638 in the ubergraph);
//  - custom depth / dither: "Remove Material Switch" with CompData's member (`SetDoDither(CompData.DoDitherSavedState)` +0xF8,
//    `SetRenderCustomDepth(CompData.CustomDepthSavedValue)` +0x12A); CompData is the function's own parameter copy
//    (EX_LocalVariable, by value), so the rewrite touches only this call's copy, not the blueprint's saved list.
// Any other call of the blueprint is a start if it writes the effect's value (decided after the call), else another write.
BitCall ReadBitCall(int k, uint8_t* stack)
{
    BitCall c;
    const uint8_t* const obj = Ptr(stack, kFrameObject);
    const uint8_t* const node = Ptr(stack, kFrameNode);
    const uint8_t* const code = Ptr(stack, kFrameCode);
    uint8_t* const locals = Ptr(stack, kFrameLocals);
    if (!obj || !node || !code || !locals || !BpcName()) return c;
    const uint8_t* const bpc = ClassNamed(Ptr(obj, kObjClass), g.bpcName);
    if (!bpc || Ptr(node, kObjOuter) != bpc || !ResolveBitNames()) return c;
    c.bpc = true;
    c.kind = kBitStart;
    uint8_t t0 = 0xFF, t9 = 0xFF, t18 = 0xFF, v = 0, mask = 0, field = 0;
    uint32_t byte = 0;
    const uint8_t* p1 = nullptr;
    const uint8_t* p2 = nullptr;
    Rd(code, &t0);
    if (k == kRt) {
        if (t0 == kExLocal && Rd(code + 1, &p1) && Rd(code + 9, &t9) && t9 == kExEndParms && BoolLoc(p1, 0, &byte, &mask, &field) &&
            Rd(locals + byte, &v) && (v & mask)) {
            c.kind = kBitRestore;
            c.arg = locals + byte;
            c.argMask = mask;
            c.argField = field;
            c.argVal = true;
        }
        return c;
    }
    if (NameOf(node) != g.removeName) return c;
    c.kind = kBitOther;  // the restore function with another argument: left as is, and the remembered value dropped
    if (t0 == kExStructMember && Rd(code + 1, &p1) && Rd(code + 9, &t9) && t9 == kExLocal && Rd(code + 10, &p2) && Rd(code + 18, &t18) &&
        t18 == kExEndParms && g.compDataName.valid() && p2 == LocalNamed(node, g.compDataName)) {
        const uint32_t poff = OffsetOf(p2);
        if (poff < 0x4000 && BoolLoc(p1, poff, &byte, &mask, &field) && Rd(locals + byte, &v)) {
            c.kind = kBitRestore;
            c.arg = locals + byte;
            c.argMask = mask;
            c.argField = field;
            c.argVal = (v & mask) != 0;
        }
    }
    return c;
}

// One of the three setters' exec functions (k): a status-effect start remembers the flag the component showed before it
// (not when the component already shows a status-effect instance, nor when a value is remembered and not yet restored
// while the flag still shows the effect's value in the same view: a second effect over the first keeps the first's
// remembered value); the restore writes the remembered value instead of the game's (one call, the stock restore's own):
// custom depth and dither always (what the start meant to save), ray tracing while the component still shows the
// effect's value (or, after a restore, the value that restore wrote) in the same view fingerprint; any other blueprint
// write of the flag drops the remembered value.
void BitHook(int k, uint8_t* comp, uint8_t* stack, void* result)
{
    const ExecFn orig = g.bitOrig[k];
    if (comp && g_missOn.load(std::memory_order_relaxed) && OnGt()) MissSeeCall(stack, k != kRt);  // SwitchLookApplyFix (a start's sign)
    if (!g_on.load(std::memory_order_relaxed) || !comp || !OnGt()) {
        orig(comp, stack, result);
        return;
    }
    NewGen();
    const uint8_t m = static_cast<uint8_t>(1u << k);
    const BitCall c = ReadBitCall(k, stack);
    auto dropIt = [&] {
        if (Cap* const cp = FindCap(comp))
            if (cp->have & m) {
                cp->have &= ~m;
                cp->restored &= ~m;
                ++g_bitOther[k];
            }
    };
    if (!c.bpc || c.kind == kBitOther) {
        orig(comp, stack, result);
        dropIt();
        return;
    }
    const BitLoc* const L = LocOf(k, comp);
    uint8_t b = 0;
    if (!L || (k == kRt && !OverlayLoc(comp)) || !Rd(comp + L->byte, &b)) {
        orig(comp, stack, result);
        return;
    }
    const bool pre = (b & L->mask) != 0, E = kEffectValue[k];
    if (c.kind == kBitRestore) {
        if (Cap* const cp = FindCap(comp); cp && (cp->have & m)) {
            const bool val = (cp->val & m) != 0;
            cp->undo &= ~m;
            cp->through = false;
            // custom depth / dither after a seen start: the value before the effect always (the stock restore writes the
            // saved value, which the start saved after setting it, so the effect's value: any write between start and end
            // is overwritten either way); ray tracing: only while the component still shows the effect's value in the same
            // view. A repeat restore with no start between (a re-cast of the same effect; review gh48b S2, s124b): all
            // three only while the flag still shows the value the earlier restore wrote (ray tracing: in the same view);
            // a flag something else changed since is left to the game and forgotten
            const bool again = (cp->restored & m) != 0;
            const bool ok = again ? pre == val && (k != kRt || SameView(*cp, kRt))
                                  : k != kRt || (pre == E && SameView(*cp, kRt));
            if (ok) {
                if (val != c.argVal) {
                    cp->undo |= m;
                    WriteBool(c.arg, c.argMask, c.argField, val);  // the exec function reads its argument from there
                    const uint64_t n = ++g_bitCorrected[k];
                    if (LogDue())
                        Log("[switchlook] restore would leave %ls %d on component %p: %d as before the effect (%llu so far)",
                            kBitPropName[k], c.argVal ? 1 : 0, comp, val ? 1 : 0, static_cast<unsigned long long>(n));
                }
                ++g_bitRestored[k];
                cp->restored |= m;
            } else {
                cp->have &= ~m;
                cp->restored &= ~m;
                ++g_bitLeft[k];
            }
        }
        orig(comp, stack, result);
        return;
    }
    const bool under = UnderEffect(comp);
    orig(comp, stack, result);
    uint8_t a = 0;
    const bool post = Rd(comp + L->byte, &a) && (a & L->mask) != 0;
    if (post != E) {  // not the effect's value: another write
        dropIt();
        return;
    }
    Cap* cp = FindCap(comp);
    // a start over an effect still showing, or over a remembered value not yet restored while the flag still shows the
    // effect's value in the same view (a second start whose first effect's instances are already gone, e.g. the overlap's
    // second start): the remembered value stays; a restore is due again
    if (under || (cp && (cp->have & m) && !(cp->restored & m) && pre == E && SameView(*cp, k))) {
        if (cp) cp->restored &= ~m;
        return;
    }
    // the same, but the view changed since (review gh48b S1, s124b): the flag shows the effect's value, so what it was
    // before is not known any more; forgotten (the restore then writes the game's value) instead of remembering the
    // effect's own value as "before"
    if (cp && (cp->have & m) && !(cp->restored & m) && pre == E) {
        cp->have &= ~m;
        ++g_bitOther[k];
        return;
    }
    if (!cp) cp = AddCap(comp);
    if (!cp) return;
    cp->by = MakeRef(Ptr(stack, kFrameObject));
    cp->have |= m;
    cp->val = static_cast<uint8_t>(pre ? cp->val | m : cp->val & ~m);
    cp->restored &= ~m;
    cp->undo &= ~m;
    cp->moved = cp->through = false;
    cp->fp[k] = Fingerprint(comp);
    ++g_bitCaptured[k];
}
bool CallSetBool(SetBoolFn fn, uint8_t* comp, bool v);
// The restore just let through put back the instance of an effect that is still on: custom depth and dither, which the same
// call of the game's wrote just before the materials, are the effect's again (the game's own value where we had written the
// one from before the effect), and their restore is due again
void FlagsStillOn(uint8_t* comp)
{
    Cap* const cp = FindCap(comp);
    if (!cp) return;
    for (const int k : {kCd, kDither}) {
        const uint8_t m = static_cast<uint8_t>(1u << k);
        if (!(cp->have & m)) continue;
        if (cp->undo & m) CallSetBool(g.bitSet[k], comp, !(cp->val & m));
        cp->undo &= ~m;
        cp->restored &= ~m;
        cp->through = true;
    }
}
void BitHookRt(uint8_t* c, uint8_t* s, void* r) { BitHook(kRt, c, s, r); }
void BitHookCd(uint8_t* c, uint8_t* s, void* r) { BitHook(kCd, c, s, r); }
void BitHookDither(uint8_t* c, uint8_t* s, void* r) { BitHook(kDither, c, s, r); }
constexpr ExecFn kBitHook[kBits] = {&BitHookRt, &BitHookCd, &BitHookDither};

using SetMatFn = void (*)(uint8_t* comp, int32_t index, uint8_t* mat);
bool CallSetMaterial(uint8_t* comp, int32_t idx, uint8_t* mat)
{
    const SetMatFn fn = reinterpret_cast<SetMatFn>(Ptr(Ptr(comp, 0), g.info.setSlot));
    if (!fn || !g.info.setSlot) return false;
    __try {
        fn(comp, idx, mat);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallSetBool(SetBoolFn fn, uint8_t* comp, bool v)
{
    if (!fn) return false;
    __try {
        fn(comp, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Everything remembered put back now and forgotten (game thread): each followed slot that still shows an instance its
// status-effect component put there gets its original (alive) back; each remembered flag that still shows the effect's
// value (ray tracing: with the same view fingerprint) gets the value from before the effect. For a world-restart trigger
// (S-124: an effect on at quit-to-menu carries into a new game); not called yet.
int RestoreAllNow()
{
    int n = 0;
    for (int i = 0; i < g.count; ++i) {
        Entry& e = g.e[i];
        if (!MeshThere(e.comp, e.holder, e.cls) || !Alive(e.orig)) continue;
        if (!InPlaced(e, CurrentMaterial(e.comp.p, e.slot))) continue;
        if (CallSetMaterial(e.comp.p, e.slot, e.orig.p)) ++n;
    }
    ReleaseAll();
    for (int i = 0; i < g.caps; ++i) {
        Cap& cp = g.cap[i];
        if (!MeshThere(cp.comp, cp.holder, cp.cls)) continue;
        for (int k = 0; k < kBits; ++k) {
            const uint8_t m = static_cast<uint8_t>(1u << k);
            const BitLoc* const L = (cp.have & m) ? LocOf(k, cp.comp.p) : nullptr;
            uint8_t b = 0;
            if (!L || !Rd(cp.comp.p + L->byte, &b)) continue;
            const bool cur = (b & L->mask) != 0, val = (cp.val & m) != 0;
            if (cur == val || cur != kEffectValue[k] || (k == kRt && !SameView(cp, kRt))) continue;
            if (CallSetBool(g.bitSet[k], cp.comp.p, val)) ++n;
        }
    }
    g.caps = 0;
    return n;
}

// ---- S-124 (s124b, 2026-12-07): leftovers of a status-effect component whose effect has gone without its end ----
// A material-switch effect can go without the status-effect component's end: quit-to-menu (the world and the player's
// pawn and its components are kept into the next new game) and an old-engine load's clear of the texture effects empty the
// pawn's effect list, and the component never fades out; its fade direction (`MaterialSwitchFade in(T) Fade Out(F)`) stays
// "in". Its restore at the quit reaches only some meshes; the rest keep its instances (17 of the player's 38 slots).
// The component is idle when it is not fading (`MaterialSwitchIsFading`), not starting (`MaterialSwitch_EffectIsStarting`,
// set at OnStatusEffectStart until the fade-in; its instances are made and put on only after that), and its owner pawn's
// effect list (VPairedPawn.StatusEffectsList: the old engine's starts and stops keep it; VStatusEffectOnPawn objects, each
// with its StatusEffectForm) holds no effect whose form switches materials (bCanSwitchMaterial). Bytecode (build 19115871):
// start 0x3A9E Starting = true -> LoadAsset -> 0xAA7 MaterialSwitchFadeWithTimer(true) (0x49C4 FadeIn, IsFading = true) ->
// 0xAB6 Starting = false; the end's MaterialSwitchFadeWithTimer(false) sets IsFading until MaterialSwitchFadeFinished
// (0x4F3C). A normal end goes from "list entry gone" to "fading" in the same call; the state has to hold over 3 sweeps
// (16 frames apart) and at least kIdleMinMs of real time (review s124-review 1: 3 sweeps are only 0.1-0.2 s at high frame
// rates) before anything is written.
constexpr int kIdleBools = 2;
constexpr const wchar_t* kIdleName[kIdleBools] = {L"MaterialSwitchIsFading", L"MaterialSwitch_EffectIsStarting"};
constexpr int kIdleWatch = 64;
struct IdleState {
    BitLoc loc[kIdleBools];  // the component's two bools (owner = the class declaring them)
    FieldAt list, form;      // VPairedPawn.StatusEffectsList, VStatusEffectOnPawn.StatusEffectForm
    BitLoc canSwitch;        // the form's bCanSwitchMaterial
    NameId listName, formName, canName, arrayName;
    bool logged = false;
};
IdleState g_idle;
struct IdleWatch {           // a status-effect component's idle state per sweep (kIdleNeed sweeps in a row before a write)
    Ref bpc;
    bool worn = false;       // asked for the wearer of its mesh (a bow's, a quiver's own component: its actor has no list)
    uint32_t sweep = 0;
    uint8_t seen = 0;
    int8_t now = -1;
    int64_t since = 0;       // ms clock at the first idle sweep of this run
};
IdleWatch g_watch[kIdleWatch];
uint32_t g_sweepNo = 0;
int64_t g_tIdleMs = -1;      // self-test clock (ms; -1 = the real one)
std::atomic<uint64_t> g_idleRestored{0}, g_idleFlags{0}, g_idleLeft{0}, g_idleSweeps{0};
std::atomic<uint64_t> g_idleBusy{0}, g_idleIdle{0}, g_idleUnknown{0};  // component states read by the sweep
int64_t IdleNowMs()
{
    if (g_tIdleMs >= 0) return g_tIdleMs;
    static const int64_t freq = [] { LARGE_INTEGER f{}; QueryPerformanceFrequency(&f); return f.QuadPart > 0 ? f.QuadPart : 1; }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return c.QuadPart / (freq / 1000 > 0 ? freq / 1000 : 1);
}
bool IdleNames()
{
    if (!g.boolName.valid()) g.boolName = Lookup(L"BoolProperty");
    if (!g.objName.valid()) g.objName = Lookup(L"ObjectProperty");
    if (!g_idle.listName.valid()) g_idle.listName = Lookup(L"StatusEffectsList");
    if (!g_idle.formName.valid()) g_idle.formName = Lookup(L"StatusEffectForm");
    if (!g_idle.canName.valid()) g_idle.canName = Lookup(L"bCanSwitchMaterial");
    if (!g_idle.arrayName.valid()) g_idle.arrayName = Lookup(L"ArrayProperty");
    const bool ok = g.boolName.valid() && g.objName.valid() && g_idle.listName.valid() && g_idle.formName.valid() &&
                    g_idle.canName.valid() && g_idle.arrayName.valid();
    if (!ok && !g_idle.logged) {
        g_idle.logged = true;
        Log("[switchlook] the names of the status-effect state (effect list, form, switch flag) not found: leftovers of an effect "
            "that went without its end are left as the game leaves them (looked up again later)");
    }
    return ok;
}
// A property (field class `fc`) of `cls` or its parents, found once per declaring class (another class: looked up again)
bool FieldOf(FieldAt& at, const uint8_t* cls, const NameId& name, const NameId& fc)
{
    if (at.owner && HasSuper(cls, at.owner)) return true;
    const uint8_t* owner = nullptr;
    const uint8_t* const f = FieldIn(cls, name, &owner);
    const uint32_t off = OffsetOf(f);
    if (!f || !FieldClassIs(f, fc) || !off || off >= 0x4000) return false;
    at.owner = owner;
    at.off = off;
    return true;
}
bool BoolOf(BitLoc& L, const uint8_t* cls, const NameId& name)
{
    if (L.mask && HasSuper(cls, L.owner)) return true;
    const uint8_t* owner = nullptr;
    const uint8_t* const f = FieldIn(cls, name, &owner);
    BitLoc n;
    if (!f || !BoolLoc(f, 0, &n.byte, &n.mask, nullptr)) return false;
    n.owner = owner;
    L = n;
    return true;
}
// The effect list of a pawn (names found before): 1: it holds no effect that switches materials (`form`: not this one);
// 0: it holds one (`form`: this one); -1: unknown (as below)
int ListState(const uint8_t* pawn, const uint8_t* form)
{
    if (!pawn || Gone(pawn) || !FieldOf(g_idle.list, Ptr(pawn, kObjClass), g_idle.listName, g_idle.arrayName)) return -1;
    const uint8_t* data = nullptr;
    int32_t num = -1;
    if (!Rd(pawn + g_idle.list.off, &data) || !Rd(pawn + g_idle.list.off + 8, &num) || num < 0 || num > 256 || (num && !data)) return -1;
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* el = nullptr;
        if (!Rd(data + 8 * i, &el) || !el || Gone(el) || !FieldOf(g_idle.form, Ptr(el, kObjClass), g_idle.formName, g.objName)) return -1;
        const uint8_t* const f = Ptr(el, g_idle.form.off);
        uint8_t b = 0;
        if (!f || Gone(f) || !BoolOf(g_idle.canSwitch, Ptr(f, kObjClass), g_idle.canName) || !Rd(f + g_idle.canSwitch.byte, &b))
            return -1;
        if ((b & g_idle.canSwitch.mask) && (!form || f == form)) return 0;
    }
    return 1;
}
// ... of the component's owner pawn. SwitchLookApplyFix asks it too, when a fade has ended.
int PawnListState(const uint8_t* bpc)
{
    return ListState(Ptr(bpc, kObjOuter), nullptr);  // a component's outer: its actor
}
// The character that wears the mesh: the component's own actor if it has an effect list, else (a bow, a quiver) the first
// actor with one on the way up the mesh's attach parents
const uint8_t* WearerOf(const uint8_t* bpc, const uint8_t* mesh)
{
    if (!IdleNames()) return nullptr;
    const auto wearer = [](const uint8_t* a) {
        return a && !Gone(a) && FieldOf(g_idle.list, Ptr(a, kObjClass), g_idle.listName, g_idle.arrayName);
    };
    if (const uint8_t* const own = Ptr(bpc, kObjOuter); wearer(own)) return own;
    PlaceNames();
    for (int i = 0; mesh && !Gone(mesh) && i < 16; ++i) {
        if (const uint8_t* const a = Ptr(mesh, kObjOuter); wearer(a)) return a;
        if (!FieldOf(g.attachAt, Ptr(mesh, kObjClass), g.attachName, g.objName)) return nullptr;
        mesh = Ptr(mesh, g.attachAt.off);
    }
    return nullptr;
}
// The effect the component is switching to (its `form`), if it is one that switches materials
Ref FormNow(const uint8_t* bpc)
{
    if (!IdleNames()) return Ref{};
    PlaceNames();
    if (!FieldOf(g.formAt, Ptr(bpc, kObjClass), g.formField, g.objName)) return Ref{};
    uint8_t* const f = Ptr(bpc, g.formAt.off);
    uint8_t b = 0;
    if (!f || Gone(f) || !BoolOf(g_idle.canSwitch, Ptr(f, kObjClass), g_idle.canName) || !Rd(f + g_idle.canSwitch.byte, &b) ||
        !(b & g_idle.canSwitch.mask))
        return Ref{};
    return MakeRef(f);
}
// Is that effect on in the wearer's list now? Anything not known, not found or not readable: no
bool StillOn(const uint8_t* bpc, const uint8_t* mesh, const Ref& form)
{
    return form.p && Alive(form) && IdleNames() && ListState(WearerOf(bpc, mesh), form.p) == 0;
}
// 1: the component is idle (see above); 0: a switch is on, starting or fading; -1: unknown (anything not found or not
// readable, an owner without the list: no write). `mesh`: for a component whose owner has no list, the mesh's wearer's
int BpcState(const uint8_t* bpc, const uint8_t* mesh)
{
    if (!IdleNames()) return -1;
    const uint8_t* const cls = Ptr(bpc, kObjClass);
    for (int k = 0; k < kIdleBools; ++k) {
        uint8_t b = 0;
        const NameId n = Lookup(kIdleName[k]);
        if (!cls || !n.valid() || !BoolOf(g_idle.loc[k], cls, n) || !Rd(bpc + g_idle.loc[k].byte, &b)) return -1;
        if (b & g_idle.loc[k].mask) return 0;
    }
    return ListState(mesh ? WearerOf(bpc, mesh) : Ptr(bpc, kObjOuter), nullptr);
}
// Idle now and in the kIdleNeed - 1 sweeps before, and for at least kIdleMinMs (worked out once per component and sweep)
bool IdleSteady(const Ref& bpc, const uint8_t* mesh)
{
    if (!Alive(bpc)) return false;
    IdleWatch* w = nullptr;
    IdleWatch* free = nullptr;
    for (IdleWatch& x : g_watch) {
        if (x.bpc.p && x.worn == (mesh != nullptr) && SameRef(x.bpc, bpc)) { w = &x; break; }
        if (!free && (!x.bpc.p || x.sweep + 1 < g_sweepNo)) free = &x;  // empty, or not seen in the last sweep
    }
    if (!w) {
        if (!free) return false;
        *free = IdleWatch{};
        free->bpc = bpc;
        free->worn = mesh != nullptr;
        w = free;
    }
    if (w->sweep != g_sweepNo) {
        const int st = BpcState(bpc.p, mesh);
        ++(st == 1 ? g_idleIdle : st == 0 ? g_idleBusy : g_idleUnknown);
        w->seen = st != 1 ? 0 : w->sweep + 1 == g_sweepNo && w->seen < 255 ? static_cast<uint8_t>(w->seen + 1) : 1;
        if (w->seen == 1) w->since = IdleNowMs();
        w->sweep = g_sweepNo;
        w->now = static_cast<int8_t>(st);
    }
    return w->now == 1 && w->seen >= kIdleNeed && IdleNowMs() - w->since >= kIdleMinMs;
}
// Every followed slot whose status-effect component has been idle for kIdleNeed sweeps but still shows an instance that
// component put there gets the remembered original (alive, same identity) back: the write the component's own restore
// makes; the slot is then remembered as restored. The same for each remembered flag (ray tracing, custom depth, dither)
// whose restore never came while it still shows the effect's value (ray tracing: in the same view): the value from before
// the effect. Anything else is left alone (a slot showing another material, an original gone, a busy or unknown component).
int IdleSweep()
{
    ++g_sweepNo;
    int n = 0;
    for (int i = g.count - 1; i >= 0; --i) {
        Entry& e = g.e[i];
        if (!MeshThere(e.comp, e.holder, e.cls) || !InPlaced(e, CurrentMaterial(e.comp.p, e.slot)) || !IdleSteady(e.by, e.through ? e.comp.p : nullptr))
            continue;
        if (OrigGoing(e.orig) || ChainGone(e.comp.p)) {
            ++g_idleLeft;
            continue;
        }
        if (!CallSetMaterial(e.comp.p, e.slot, e.orig.p)) continue;
        ++n;
        const uint64_t k = ++g_idleRestored;
        if (LogDue())
            Log("[switchlook] slot %d on mesh %p still showed a status-effect instance after its effect went without the "
                "component's end: its original (%p) put back (%llu so far)", e.slot, e.comp.p, e.orig.p, static_cast<unsigned long long>(k));
        if (e.through) ++g_stillOnSwept;
        Trace("idle restore", e.comp.p, e.slot, e.orig.p, nullptr, e.by.p);
        Rest(&e);
    }
    for (int i = 0; i < g.caps; ++i) {
        Cap& cp = g.cap[i];
        const uint8_t due = cp.have & ~cp.restored;
        if (!due || !cp.by.p || !MeshThere(cp.comp, cp.holder, cp.cls) || ChainGone(cp.comp.p) || !IdleSteady(cp.by, cp.through ? cp.comp.p : nullptr))
            continue;
        for (int k = 0; k < kBits; ++k) {
            const uint8_t m = static_cast<uint8_t>(1u << k);
            const BitLoc* const L = (due & m) ? LocOf(k, cp.comp.p) : nullptr;
            uint8_t b = 0;
            if (!L || !Rd(cp.comp.p + L->byte, &b)) continue;
            const bool cur = (b & L->mask) != 0, val = (cp.val & m) != 0;
            if (cur != kEffectValue[k] || (k == kRt && !SameView(cp, kRt))) continue;
            if (cur != val && !CallSetBool(g.bitSet[k], cp.comp.p, val)) continue;
            cp.restored |= m;
            if (cur != val) {
                ++n;
                const uint64_t c = ++g_idleFlags;
                if (LogDue())
                    Log("[switchlook] %ls %d on component %p after its effect went without the component's end: %d as before "
                        "the effect (%llu so far)", kBitPropName[k], cur ? 1 : 0, cp.comp.p, val ? 1 : 0, static_cast<unsigned long long>(c));
            }
        }
    }
    return n;
}

// ---- SwitchLookApplyFix (GitHub #107, 2026-12-23): a material switch whose fade-in ended without its switch ----
// Found, fixed and measured by luisAzcuaga (pull request #127); the check of the effect list (MissEffectOn), the call without
// a guard and the second cause below were added here (2026-12-25).
// The stock blueprint fades a switch effect in over 0.2 s inside the component's own tick (ReceiveTick, enabled only while
// an effect fades), and puts the effect's instances on the meshes ("Apply All MID Data") only in the tick in which the fade
// passes its middle. One frame longer than the rest of the fade (a fast travel's arrival, a load, any hitch) takes the fade
// from before the middle straight to its end: the fade finishes (MaterialSwitchFadeFinished), the switch is never made, and
// the actor shows its own materials for as long as the effect lasts (seen on the player's bow and arrows after a fast
// travel with Chameleon on: fully visible; stock game too).
// What is watched (kMissWatch components at once), from two signs that a switch effect's fade begins:
//  - a tick of the component that begins with `MaterialSwitchIsFading` set. Func of ReceiveTick (a script function the
//    engine calls through ProcessEvent, which reads Func) is ours, for the blueprint class and for any child class that
//    has its own ReceiveTick (none in build 19115871: every component seen is of the blueprint class itself); a class
//    is looked at the first time a component of it is seen calling SetMaterial or a flag setter;
//  - a SetRenderCustomDepth / SetDoDither call from the component's "Create Invisibility Data For Component" (a start that
//    builds its data anew, just before the fade).
// A SetMaterial call from the component's "Apply All MID Data" seen by the detour above marks the watch (the game made the
// switch); one from "Remove Material Switch" unmarks it. At each frame's end a watched component that is neither
// `MaterialSwitch_EffectIsStarting` nor fading, after it was seen fading (or kMissLateMs after the start's sign without
// ever being seen so), has ended its fade: only if the watch is not marked, the fade was a fade-in
// (`MaterialSwitchFade in(T) Fade Out(F)`), `ApplyMaterialSwitch` is set, `form` is a live object, the component, its
// actor and their outers are alive and the effect is still on (MissEffectOn: `form` and the flag stay set after a switch
// effect has ended, and the fade direction stays "in" when an effect goes without the component's end, so a pawn's effect
// list is asked), the component's own "Apply All MID Data" is called once through ProcessEvent: the call
// the middle tick makes, with SwitchLookRestoreFix following its SetMaterial calls as usual; then its "Set Fade Value On
// All Material Switch MIDs" with 1.0, the fade's end (the fade ticks write the fade's progress into the effect's
// instances, and the tick that ends the fade writes none: after the long frame the instances hold the value of the last
// tick before it, 0 when that was the first, and the effect's material alone looks like the item's own). (The end is looked for at
// the frame's end, not in the tick: the player's own component ends its fade outside its tick.) Every other end drops the
// watch without a call (also kMissGiveUpMs without an end). A fade already running when the key is switched on (or when
// the table was full) is not judged: for kMissBlindMs after either, a tick begins no watch (a fade lasts 0.2 s).
// The same end without the switch is also reached with no long frame at all when one switch effect replaces another on
// the player's own component (Invisibility cast with Chameleon on, and its end: the old effect's fade-out, then a fade-in
// that ends 0.16 s later without the call: a new fade starts from the running fade's progress, and one that starts past the
// middle never passes it. The body waits 25 ticks before its fade-in, so how far the old fade-out has come by then depends
// on the frame rate; by the blueprint's arithmetic the switch is missed at about 52 to 90 fps (not measured at every
// rate). The body keeps the old effect's instances while the weapons get the new
// one's at once); it is put right the same way.
// Cost: status-effect components tick only while an effect fades (per such tick one flag read); per frame one load while
// nothing is watched.
constexpr int kMissWatch = 32, kMissClasses = 16;
constexpr int64_t kMissBlindMs = 1000, kMissLateMs = 500, kMissGiveUpMs = 30000;
constexpr size_t kStructChildren = 0x48, kFieldNextObj = 0x28;  // UStruct::Children, UField::Next
constexpr size_t kFnFlags = 0xB0, kFnNumParms = 0xB4, kFnParmsSize = 0xB6, kFnFunc = 0xD8;  // UFunction (as guards/persuasion_subtitle.cpp)
constexpr uint32_t kFuncNative = 0x400;
struct MissWatch {
    Ref bpc;
    bool applied = false;    // the game's own switch was seen
    bool sawFading = false;  // seen starting or fading at a tick's begin or a frame's end
    int64_t since = 0;
};
struct MissTick {            // a class looked at; its own ReceiveTick when it has one (Func now ours)
    const uint8_t* cls = nullptr;
    uint8_t* fn = nullptr;
    ExecFn orig = nullptr;
};
struct MissState {
    bool installed = false;
    PeFn pe = nullptr;
    int count = 0;
    BitLoc fadeIn, apply;  // the component's two bools next to g_idle.loc (fading, starting)
    FieldAt form;
    const uint8_t* cls = nullptr;       // the blueprint class (BPC_StatusEffect_C)
    Ref clsRef;                         // the same, to see that it was unloaded (another object may be at its address)
    const uint8_t* applyFn = nullptr;   // its "Apply All MID Data"
    const uint8_t* fadeFn = nullptr;    // its "Set Fade Value On All Material Switch MIDs" (one float)
    bool applyBad = false;              // either is not the script function expected: nothing is ever hooked or called
    MissTick tick[kMissClasses];
    int ticks = 0;
    ExecFn runner = nullptr;            // the script runner a hooked tick had as Func (kept when the rows are cleared)
    uint32_t forgets = 0;               // MissForget calls
    bool readLogged = false, classFull = false;
    bool test = false;                  // self-test: a Func outside the game's code is accepted, the class lines not logged
    int64_t blindUntil = 0;             // a tick begins no watch before this (ms clock)
    const uint8_t* calling = nullptr;   // the component our call is running for
    int wroteNow = 0;                   // its SetMaterial calls seen during our call
};
MissWatch g_miss[kMissWatch];
MissState g_ms;
std::atomic<uint64_t> g_missFades{0}, g_missNormal{0}, g_missCalls{0}, g_missWrote{0}, g_missEnded{0}, g_missGaveUp{0},
    g_missFull{0}, g_missUnknown{0}, g_missGone{0};

void MissDrop(MissWatch* w)
{
    *w = g_miss[--g_ms.count];
    g_miss[g_ms.count] = MissWatch{};
}
MissWatch* MissFind(const uint8_t* bpc)
{
    for (int i = 0; i < g_ms.count; ++i)
        if (g_miss[i].bpc.p == bpc) {
            if (Alive(g_miss[i].bpc)) return &g_miss[i];
            MissDrop(&g_miss[i]);  // gone since (another object at its address now)
            return nullptr;
        }
    return nullptr;
}
MissWatch* MissAdd(uint8_t* bpc, int64_t now)
{
    if (g_ms.count >= kMissWatch) {
        g_ms.blindUntil = now + kMissBlindMs;  // (a fade not seen from its start is not judged)
        if (g_missFull++ == 0 && !g_ms.test)
            Log("[switchapply] %d status-effect components fading at once: more are left as the game does them", kMissWatch);
        return nullptr;
    }
    const Ref r = MakeRef(bpc);
    if (!r.p) return nullptr;
    MissWatch* const w = &g_miss[g_ms.count++];
    *w = MissWatch{};
    w->bpc = r;
    w->since = now;
    ++g_missFades;
    return w;
}
// The blueprint class and its two functions are still the ones looked up (a class nothing uses any more is unloaded, and
// loaded again at another address)
bool MissLive()
{
    return g_ms.cls && Alive(g_ms.clsRef) && !Gone(g_ms.applyFn) && !Gone(g_ms.fadeFn) &&
           Ptr(g_ms.applyFn, kObjOuter) == g_ms.cls && Ptr(g_ms.fadeFn, kObjOuter) == g_ms.cls;
}
// They are not: nothing of that class is kept (class, functions, fields, tick rows, watches); the next call of a component
// looks its class up again. A tick that still has our Func goes on to the script runner. A fade watched until now is not
// judged from its middle on (its switch may already have been seen).
void MissForget()
{
    const uint32_t n = ++g_ms.forgets;
    if (!g_ms.test && (n <= 5 || (n & (n - 1)) == 0))
        Log("[switchapply] the status-effect class %p is not the loaded one any more: looked up again at the next call (%u so far)",
            g_ms.cls, n);
    if (g_ms.count) g_ms.blindUntil = IdleNowMs() + kMissBlindMs;
    for (int i = 0; i < g_ms.count; ++i) g_miss[i] = MissWatch{};
    g_ms.count = 0;
    for (MissTick& t : g_ms.tick) t = MissTick{};
    g_ms.ticks = 0;
    g_ms.classFull = false;
    g_ms.cls = g_ms.applyFn = g_ms.fadeFn = nullptr;
    g_ms.clsRef = Ref{};
    g_ms.fadeIn = g_ms.apply = BitLoc{};
    g_ms.form = FieldAt{};
}
// SetMaterial's detour saw a call from this component's "Apply All MID Data" (apply) or "Remove Material Switch"
void MissNoteSwitch(const uint8_t* bpc, bool apply)
{
    if (apply && g_ms.calling == bpc) ++g_ms.wroteNow;
    if (!g_ms.count) return;
    if (MissWatch* const w = MissFind(bpc)) w->applied = apply;
}
// Bit 0: `MaterialSwitchIsFading`, bit 1: `MaterialSwitch_EffectIsStarting` (`both` false: the first only); -1: not readable
int MissBusy(const uint8_t* bpc, bool both)
{
    if (!g.boolName.valid()) g.boolName = Lookup(L"BoolProperty");
    const uint8_t* const cls = Ptr(bpc, kObjClass);
    if (!cls || !g.boolName.valid()) return -1;
    int r = 0;
    for (int k = 0; k < (both ? kIdleBools : 1); ++k) {
        const NameId n = Lookup(kIdleName[k]);
        uint8_t b = 0;
        if (!n.valid() || !BoolOf(g_idle.loc[k], cls, n) || !Rd(bpc + g_idle.loc[k].byte, &b)) return -1;
        if (b & g_idle.loc[k].mask) r |= 1 << k;
    }
    return r;
}
// The fade that ended was a fade-in, the switch is wanted and the effect's form is a live object (-1: not readable)
int MissWanted(const uint8_t* bpc)
{
    if (!g.objName.valid()) g.objName = Lookup(L"ObjectProperty");
    const uint8_t* const cls = Ptr(bpc, kObjClass);
    const NameId nIn = Lookup(L"MaterialSwitchFade in(T) Fade Out(F)"), nApply = Lookup(L"ApplyMaterialSwitch"), nForm = Lookup(L"form");
    uint8_t a = 0, b = 0;
    if (!cls || !g.objName.valid() || !nIn.valid() || !nApply.valid() || !nForm.valid() || !BoolOf(g_ms.fadeIn, cls, nIn) ||
        !BoolOf(g_ms.apply, cls, nApply) || !FieldOf(g_ms.form, cls, nForm, g.objName) || !Rd(bpc + g_ms.fadeIn.byte, &a) ||
        !Rd(bpc + g_ms.apply.byte, &b))
        return -1;
    const uint8_t* const form = Ptr(bpc, g_ms.form.off);
    return (a & g_ms.fadeIn.mask) && (b & g_ms.apply.mask) && form && !Gone(form) ? 1 : 0;
}
// Is the effect whose fade-in has ended still on? 1: yes, or its owner has no effect list (a weapon, the quiver's arrows:
// nothing there to ask, a limit); 0: the owner pawn's list holds no effect that switches materials (the effect went
// without the component's end: an old-engine load, quit-to-menu); -1: the list could not be read
int MissEffectOn(const uint8_t* bpc)
{
    if (!IdleNames()) return -1;
    const uint8_t* const owner = Ptr(bpc, kObjOuter);
    if (!owner || Gone(owner)) return -1;
    if (!FieldOf(g_idle.list, Ptr(owner, kObjClass), g_idle.listName, g_idle.arrayName)) return 1;
    const int list = PawnListState(bpc);
    return list < 0 ? -1 : list == 0 ? 1 : 0;
}
// No guard round it: an exception in the game's script is a crash like any other (CrashReport and the game's own handler
// see it), not something to go on after with the script's state half done
void MissCall(uint8_t* bpc, const uint8_t* fn, float value)
{
    uint8_t parms[16] = {};
    memcpy(parms, &value, sizeof value);  // (the first function has no parameter, the second one float)
    g_ms.pe(bpc, const_cast<uint8_t*>(fn), parms);
}
// Game thread, each frame's end while a component is watched
void MissFrameEnd()
{
    if (!g_missOn.load(std::memory_order_relaxed)) {
        for (int i = 0; i < g_ms.count; ++i) g_miss[i] = MissWatch{};
        g_ms.count = 0;
        return;
    }
    const int64_t now = IdleNowMs();
    for (int i = g_ms.count - 1; i >= 0; --i) {
        if (i >= g_ms.count) continue;  // (a call below dropped a watch)
        MissWatch& w = g_miss[i];
        if (!Alive(w.bpc) || ChainGone(w.bpc.p)) {
            MissDrop(&w);
            continue;
        }
        const int busy = MissBusy(w.bpc.p, true);
        if (busy < 0) {
            if (g_missUnknown++ == 0 && !g_ms.readLogged) {
                g_ms.readLogged = true;
                Log("[switchapply] the status-effect component's fade state could not be read: a missed switch is left as the game leaves it");
            }
            MissDrop(&w);
            continue;
        }
        if (busy) {
            w.sawFading = true;
            if (now - w.since > kMissGiveUpMs) {
                ++g_missGaveUp;
                MissDrop(&w);
            }
            continue;
        }
        if (!w.sawFading && !w.applied && now - w.since < kMissLateMs) continue;  // the start's sign only: its fade may still come
        // its fade has ended
        uint8_t* const bpc = w.bpc.p;
        const bool applied = w.applied;
        MissDrop(&w);  // before the call: its SetMaterial calls come back through the detour
        if (applied) {
            ++g_missNormal;
            continue;
        }
        const int wanted = MissWanted(bpc);
        if (wanted < 0) {
            if (g_missUnknown++ == 0 && !g_ms.readLogged) {
                g_ms.readLogged = true;
                Log("[switchapply] the status-effect component's fade direction, switch flag or form could not be read: a missed "
                    "switch is left as the game leaves it");
            }
            continue;
        }
        if (!wanted || !g_ms.applyFn || !g_ms.fadeFn || !HasSuper(Ptr(bpc, kObjClass), g_ms.cls)) {
            ++g_missEnded;
            continue;
        }
        const int effect = MissEffectOn(bpc);
        if (effect < 0) {
            if (g_missUnknown++ == 0 && !g_ms.readLogged && !g_ms.test) {
                g_ms.readLogged = true;
                Log("[switchapply] the character's list of effects could not be read: a missed switch is left as the game leaves it");
            }
            continue;
        }
        if (!effect) {
            const uint64_t n = ++g_missGone;
            if (!g_ms.test && (n <= 5 || (n & (n - 1)) == 0))
                Log("[switchapply] a fade-in on component %p ended without its switch, but its character has no such effect on any "
                    "more: nothing called (%llu so far)", bpc, static_cast<unsigned long long>(n));
            continue;
        }
        if (!MissLive()) {
            ++g_missUnknown;
            MissForget();
            return;
        }
        const uint8_t *const applyFn = g_ms.applyFn, *const fadeFn = g_ms.fadeFn;
        g_ms.calling = bpc;
        g_ms.wroteNow = 0;
        MissCall(bpc, applyFn, 0.0f);
        MissCall(bpc, fadeFn, 1.0f);
        g_ms.calling = nullptr;
        const uint64_t n = ++g_missCalls;
        if (g_ms.wroteNow) ++g_missWrote;
        if (!g_ms.test && (n <= 20 || (n & (n - 1)) == 0))
            Log("[switchapply] a switch effect's fade-in on component %p ended without its switch: \"Apply All MID Data\" called "
                "once (%d slots switched) and the fade value set to its end (%llu so far)", bpc, g_ms.wroteNow,
                static_cast<unsigned long long>(n));
    }
}
// Func of a ReceiveTick of the blueprint class or of a child class (game thread, inside ProcessEvent): a tick that
// begins with the fading flag set puts the component on the watch
void MissTickHook(uint8_t* context, uint8_t* stack, void* result)
{
    const uint8_t* const node = Ptr(stack, kFrameNode);
    ExecFn orig = nullptr;
    for (int i = 0; i < g_ms.ticks; ++i)
        if (g_ms.tick[i].fn == node) {
            orig = g_ms.tick[i].orig;
            break;
        }
    if (!orig) orig = g_ms.runner;  // (every script function's Func is the same script runner)
    if (!orig) return;
    if (context && g_missOn.load(std::memory_order_relaxed) && OnGt() && MissBusy(context, false) == 1) {
        MissWatch* w = MissFind(context);
        const int64_t now = IdleNowMs();
        if (!w && now >= g_ms.blindUntil) w = MissAdd(context, now);
        if (w) w->sawFading = true;
    }
    orig(context, stack, result);
}
// A function of the class by name (its own Children only)
uint8_t* MissFnNamed(const uint8_t* cls, const wchar_t* text)
{
    const NameId name = Lookup(text);
    uint8_t* f = name.valid() ? Ptr(cls, kStructChildren) : nullptr;
    for (int k = 0; f && k < 4096; ++k) {
        if (NameOf(f) == name && Ptr(f, kObjOuter) == cls) return f;
        f = Ptr(f, kFieldNextObj);
    }
    return nullptr;
}
// A status-effect component (of class `cls`, `bpc` the blueprint class in its parents) called SetMaterial or a flag setter,
// so its classes are loaded. Once per class from `cls` up to `bpc`: its own ReceiveTick, if it has one (a script function
// whose Func is in the game's code), gets MissTickHook as Func. Once: the blueprint's "Apply All MID Data" (a script
// function without parameters) and "Set Fade Value On All Material Switch MIDs" (a script function with one parameter, a
// float); if either is not so, nothing is hooked or called, one log line. Both again after MissForget.
void MissSeeClass(const uint8_t* cls, const uint8_t* bpc)
{
    if (!g_ms.installed || g_ms.applyBad) return;
    if (!g_ms.applyFn) {
        const uint8_t* const apply = MissFnNamed(bpc, L"Apply All MID Data");
        uint32_t flags = 0;
        uint8_t parms = 0xFF;
        uint16_t size = 0xFFFF;
        if (!apply || !Rd(apply + kFnFlags, &flags) || !Rd(apply + kFnNumParms, &parms) || !Rd(apply + kFnParmsSize, &size) ||
            (flags & kFuncNative) || parms != 0 || size != 0) {
            g_ms.applyBad = true;
            if (!g_ms.test)
                Log("[switchapply] the status-effect blueprint's \"Apply All MID Data\" not found as a script function without "
                    "parameters: SwitchLookApplyFix does nothing");
            return;
        }
        const uint8_t* const fade = MissFnNamed(bpc, L"Set Fade Value On All Material Switch MIDs");
        const NameId nValue = Lookup(L"Value"), nFloat = Lookup(L"FloatProperty");
        const uint8_t* owner = nullptr;
        const uint8_t* const value = fade && nValue.valid() ? FieldIn(fade, nValue, &owner) : nullptr;
        flags = 0;
        parms = 0xFF;
        size = 0xFFFF;
        if (!fade || !Rd(fade + kFnFlags, &flags) || !Rd(fade + kFnNumParms, &parms) || !Rd(fade + kFnParmsSize, &size) ||
            (flags & kFuncNative) || parms != 1 || size != 4 || !value || !nFloat.valid() || !FieldClassIs(value, nFloat) ||
            OffsetOf(value) != 0) {
            g_ms.applyBad = true;
            if (!g_ms.test)
                Log("[switchapply] the status-effect blueprint's \"Set Fade Value On All Material Switch MIDs\" not found as a "
                    "script function with one float parameter: SwitchLookApplyFix does nothing");
            return;
        }
        const Ref r = MakeRef(const_cast<uint8_t*>(bpc));
        if (!r.p) return;  // (being unloaded: nothing kept, asked again at the next call)
        g_ms.clsRef = r;
        g_ms.fadeFn = fade;
        g_ms.applyFn = apply;
        g_ms.cls = bpc;
    }
    for (int depth = 0; cls && depth < 8; ++depth, cls = Ptr(cls, kStructSuper)) {
        bool seen = false;
        for (int i = 0; i < g_ms.ticks; ++i)
            if (g_ms.tick[i].cls == cls) seen = true;
        if (!seen) {
            if (g_ms.ticks >= kMissClasses) {
                if (!g_ms.classFull && !g_ms.test)
                    Log("[switchapply] more than %d status-effect component classes: the ticks of further ones are not watched", kMissClasses);
                g_ms.classFull = true;
                return;
            }
            MissTick& t = g_ms.tick[g_ms.ticks];
            t = MissTick{};
            t.cls = cls;
            uint8_t* const tick = MissFnNamed(cls, L"ReceiveTick");
            uint32_t flags = kFuncNative;
            uint8_t* func = nullptr;
            bool ok = tick && Rd(tick + kFnFlags, &flags) && !(flags & kFuncNative) && Rd(tick + kFnFunc, &func) && func;
            if (ok && func == reinterpret_cast<uint8_t*>(&MissTickHook))
                func = reinterpret_cast<uint8_t*>(g_ms.runner);  // (ours since before a MissForget)
            ok = ok && func && (g_ms.test || Game().text.Contains(func));
            if (ok) {
                t.orig = reinterpret_cast<ExecFn>(func);
                t.fn = tick;
                g_ms.runner = t.orig;
            }
            ++g_ms.ticks;  // (the row is complete before Func can reach the hook)
            if (ok && !Wr(tick + kFnFunc, reinterpret_cast<void*>(&MissTickHook))) t.fn = nullptr;
            if (!g_ms.test) {
                NameId cn = NameOf(cls);
                if (t.fn)
                    Log("[switchapply] class %p (name index %u): its ReceiveTick %p now runs through our check (Func was exe+0x%llX)",
                        cls, cn.index, tick, static_cast<unsigned long long>(func - Game().base));
                else if (tick)
                    Log("[switchapply] class %p (name index %u): its ReceiveTick is not a script function as expected: not watched by its tick",
                        cls, cn.index);
            }
        }
        if (cls == bpc) break;
    }
}
// From the detours (game thread, the key on): who calls? A status-effect component's own function: its classes are looked
// at once; a flag setter (`start`: custom depth, dither) called from "Create Invisibility Data For Component" begins a
// watch; a call from "Apply All MID Data" / "Remove Material Switch" marks / unmarks that component's watch
void MissSeeCall(const uint8_t* stack, bool start)
{
    uint8_t* const obj = Ptr(stack, kFrameObject);
    const uint8_t* const node = Ptr(stack, kFrameNode);
    if (!obj || !node || !BpcName()) return;
    const uint8_t* const cls = Ptr(obj, kObjClass);
    const uint8_t* const bpc = ClassNamed(cls, g.bpcName);
    if (!bpc || Ptr(node, kObjOuter) != bpc) return;
    if (g_ms.cls && !g_ms.calling && (bpc != g_ms.cls || !MissLive())) MissForget();  // the class was loaded anew
    bool known = false;
    for (int i = 0; i < g_ms.ticks; ++i)
        if (g_ms.tick[i].cls == cls) known = true;
    if (!known && !g_ms.classFull) MissSeeClass(cls, bpc);
    if (!g_ms.applyFn) return;  // (not installed, or the blueprint's function is not as expected: nothing is watched)
    const NameId fn = NameOf(node);
    if (start) {
        const NameId create = Lookup(L"Create Invisibility Data For Component");
        if (create.valid() && fn == create && !MissFind(obj)) MissAdd(obj, IdleNowMs());
        return;
    }
    if (!g_ms.count && g_ms.calling != obj) return;
    if (!g.applyName.valid()) g.applyName = Lookup(L"Apply All MID Data");
    if (!g.removeName.valid()) g.removeName = Lookup(L"Remove Material Switch");
    if (g.applyName.valid() && fn == g.applyName) MissNoteSwitch(obj, true);
    else if (g.removeName.valid() && fn == g.removeName) MissNoteSwitch(obj, false);
}

// The pre-collection delegate's exit (our stub ran its epilogue and jumped here; this returns to the delegate's broadcast,
// before the collection's reachability analysis): kept originals of a world, level or character being destroyed are
// released now, so the collection frees them with it
void PreGcHook()
{
    ++g_preGcCalls;
    if (!g.rooted || !OnGt()) return;
    g.inPreGc = true;
    SweepRooted();
    g.inPreGc = false;
}

// The pre-collection delegate's single exit `add rsp,20h; pop rbx; ret` becomes a jmp to a stub that runs `add rsp,20h;
// pop rbx` and jumps to PreGcHook (which returns to the delegate's caller). Not found: nothing is ever rooted.
bool HookPreGc(bool beforeGameCode)
{
    const auto hits = FindAll(Game().text, ParsePattern(kPreGcShape));
    if (hits.size() != 1) {
        Log("[switchlook] the pre-collection delegate (level streaming's) not found once (%zu): originals are not kept from garbage "
            "collection (the rest of the fix works)", hits.size());
        return false;
    }
    uint8_t* const at = hits[0] + kPreGcExit;
    if (memcmp(at, kPreGcEpilogue, sizeof kPreGcEpilogue) != 0 || at[5] != 0xC3) {
        Log("[switchlook] the pre-collection delegate's exit is not `add rsp,20h; pop rbx; ret` (patched by something else?)");
        return false;
    }
    uint8_t* const stub = AllocNearGame(32);
    if (!stub) {
        Log("[switchlook] no free memory near the game's code for the pre-collection stub");
        return false;
    }
    void* const hook = reinterpret_cast<void*>(&PreGcHook);
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(stub, kPreGcEpilogue, sizeof kPreGcEpilogue);
    memcpy(stub + 5, jmpAbs, sizeof jmpAbs);
    memcpy(stub + 11, &hook, sizeof hook);
    DWORD old;
    VirtualProtect(stub, 32, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), stub, 32);
    const int64_t rel = stub - (at + 5);
    if (rel != static_cast<int32_t>(rel)) {  // (the 32-byte stub stays allocated, unused)
        Log("[switchlook] the pre-collection stub is out of a jmp's reach");
        return false;
    }
    uint8_t jmp[5] = {0xE9, 0, 0, 0, 0};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(jmp + 1, &rel32, sizeof rel32);
    const uintptr_t a = reinterpret_cast<uintptr_t>(at);
    bool ok = false;
    if ((a & 7) + sizeof jmp <= 8) {
        auto* q = reinterpret_cast<volatile LONG64*>(a & ~uintptr_t{7});
        if (!CodeSiteProtect(const_cast<LONG64*>(q), 8, &old)) return false;
        const LONG64 was = *q;
        LONG64 now = was;
        memcpy(reinterpret_cast<uint8_t*>(&now) + (a & 7), jmp, sizeof jmp);
        ok = InterlockedCompareExchange64(q, now, was) == was;
        VirtualProtect(const_cast<LONG64*>(q), 8, old, &old);
        FlushInstructionCache(GetCurrentProcess(), const_cast<LONG64*>(q), 8);
    } else {
        ok = beforeGameCode && WriteCode(at, std::span<const uint8_t>(jmp, sizeof jmp));
    }
    if (!ok) Log("[switchlook] the pre-collection delegate's exit could not be patched (%s)",
                 (a & 7) + sizeof jmp <= 8 ? "changed while patching" : "not aligned for a live patch");
    if (ok) {
        g.info.preGcExit = at;
        g.info.preGcStub = stub;
        g.info.preGcHook = hook;
    }
    if (ok)
        Log("[switchlook] pre-collection delegate exe+0x%llX: kept originals are released before each garbage collection's "
            "reachability analysis", static_cast<unsigned long long>(hits[0] - Game().base));
    return ok;
}

// An entry detour: the first 5 bytes go to a trampoline that jumps back to fn + 5; fn starts with a jmp to a stub that
// jumps to the hook (one aligned qword written atomically: safe while the game runs).
bool Detour(uint8_t* fn, void* hook, uint8_t* region, bool beforeGameCode, const uint8_t* prologue = kPrologue)
{
    if (memcmp(fn, prologue, 5) != 0) return false;
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    uint8_t* const resume = fn + 5;
    memcpy(region, prologue, 5);
    memcpy(region + 5, jmpAbs, sizeof jmpAbs);
    memcpy(region + 11, &resume, sizeof resume);
    memcpy(region + 32, jmpAbs, sizeof jmpAbs);
    memcpy(region + 38, &hook, sizeof hook);
    DWORD old;
    VirtualProtect(region, 64, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), region, 64);
    const int64_t rel = (region + 32) - (fn + 5);
    if (rel != static_cast<int32_t>(rel)) return false;
    uint8_t jmp[5] = {0xE9, 0, 0, 0, 0};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(jmp + 1, &rel32, sizeof rel32);
    const uintptr_t at = reinterpret_cast<uintptr_t>(fn);
    if ((at & 7) + sizeof jmp <= 8) {
        auto* q = reinterpret_cast<volatile LONG64*>(at & ~uintptr_t{7});
        if (!CodeSiteProtect(const_cast<LONG64*>(q), 8, &old)) return false;
        const LONG64 was = *q;
        LONG64 now = was;
        memcpy(reinterpret_cast<uint8_t*>(&now) + (at & 7), jmp, sizeof jmp);
        const bool ok = InterlockedCompareExchange64(q, now, was) == was;
        VirtualProtect(const_cast<LONG64*>(q), 8, old, &old);
        FlushInstructionCache(GetCurrentProcess(), const_cast<LONG64*>(q), 8);
        return ok;
    }
    return beforeGameCode && WriteCode(fn, std::span<const uint8_t>(jmp, sizeof jmp));
}

}  // namespace

bool FindSwitchLookRestore(SwitchLookRestoreInfo* out)
{
    if (!g.searched) {
        g.searched = true;
        const GameModule& game = Game();
        uint8_t* const exec = FindExecByName("SetMaterial", kSetShape);
        if (!exec) return Fail("PrimitiveComponent.SetMaterial's exec function not found by its name and shape");
        uint8_t* const getExec = FindExecByName("GetMaterial", kGetShape);
        if (!getExec) return Fail("PrimitiveComponent.GetMaterial's exec function not found by its name and shape");
        uint32_t setSlot = 0, getSlot = 0;
        memcpy(&setSlot, exec + kSetSlotDisp, 4);
        memcpy(&getSlot, getExec + kGetSlotDisp, 4);
        if (setSlot < 0x400 || setSlot > 0x1000 || setSlot % 8 || getSlot + 0x10 != setSlot)
            return Fail("SetMaterial's / GetMaterial's virtual slots differ from what was checked");
        uint8_t* const fname = FindFNameCtor();
        if (!fname) return Fail("FName's constructor not found");
        uint8_t* const array = FindObjectArrayFromDtor();
        if (!array) return Fail("GUObjectArray not found");
        g.info.exec = exec;
        g.info.getExec = getExec;
        g.info.setSlot = setSlot;
        g.info.getSlot = getSlot;
        g.info.objectArray = array;
        g.info.fnameCtor = fname;
        g.found = true;
        Log("[switchlook] SetMaterial's exec exe+0x%llX (virtual +0x%X), GetMaterial's exec exe+0x%llX (virtual +0x%X)",
            static_cast<unsigned long long>(exec - game.base), setSlot, static_cast<unsigned long long>(getExec - game.base), getSlot);
        // Phase B: each flag's exec function on its own (not found: that flag is left as the game writes it)
        for (int k = 0; k < kBits; ++k) {
            uint8_t* const be = FindExecByName(kBitExecName[k], kBoolSetShape);
            uint8_t* native = nullptr;
            if (be) {
                int32_t rel = 0;
                memcpy(&rel, be + kBoolSetCall + 1, 4);
                native = be + kBoolSetCall + 5 + rel;
                if (be[kBoolSetCall] != 0xE8 || !game.text.Contains(native)) native = nullptr;
            }
            if (!be || !native) {
                Log("[switchlook] PrimitiveComponent.%s's exec function not found by its name and shape: that flag is left as the "
                    "game writes it (the rest of the fix works)", kBitExecName[k]);
                continue;
            }
            g.info.bitExec[k] = be;
            g.info.bitSet[k] = native;
            // the byte and bit the setter tests: `movzx r8d,byte [rcx+d32]; movzx eax,r8b; [shr al,n;] and al,1` (a bitfield)
            // or `cmp dl,[rcx+d32]` (a whole bool)
            int32_t d = 0;
            if (native[0] == 0x44 && native[1] == 0x0F && native[2] == 0xB6 && native[3] == 0x81 && native[8] == 0x41 &&
                native[9] == 0x0F && native[10] == 0xB6 && native[11] == 0xC0) {
                memcpy(&d, native + 4, 4);
                // `shr al,n` (C0 E8 n) or `shr al,1` (D0 E8)
                const bool sh3 = native[12] == 0xC0 && native[13] == 0xE8, sh2 = native[12] == 0xD0 && native[13] == 0xE8;
                const uint8_t sh = sh3 ? native[14] : sh2 ? 1 : 0;
                const uint8_t* const andAt = native + (sh3 ? 15 : sh2 ? 14 : 12);
                if (d > 0 && d < 0x4000 && sh < 8 && (sh || !sh3) && andAt[0] == 0x24 && andAt[1] == 0x01) {
                    g.natByte[k] = static_cast<uint32_t>(d);
                    g.natMask[k] = static_cast<uint8_t>(1u << sh);
                }
            } else if (native[0] == 0x3A && native[1] == 0x91) {
                memcpy(&d, native + 2, 4);
                if (d > 0 && d < 0x4000) g.natByte[k] = static_cast<uint32_t>(d);
            }
            Log("[switchlook] %s's exec exe+0x%llX (setter exe+0x%llX, tests +0x%X %s 0x%X)", kBitExecName[k],
                static_cast<unsigned long long>(be - game.base), static_cast<unsigned long long>(native - game.base), g.natByte[k],
                g.natMask[k] ? "mask" : "whole byte, mask", g.natMask[k]);
        }
    }
    if (out && g.found) *out = g.info;
    return g.found;
}

bool InstallSwitchLookRestore(bool beforeGameCode)
{
    if (g.installed) return true;
    if (!FindSwitchLookRestore(nullptr)) return false;
    uint8_t* const region = AllocNearGame(64);
    if (!region) return Fail("no free memory near the game's code");
    g.original = reinterpret_cast<ExecFn>(region);
    g.fname = reinterpret_cast<FNameFn>(g.info.fnameCtor);
    g.objArray = g.info.objectArray;
    g.getSlot = g.info.getSlot;
    if (!Detour(g.info.exec, reinterpret_cast<void*>(&ExecHook), region, beforeGameCode))
        return Fail("SetMaterial's first instruction changed or the detour could not be placed");
    g.installed = true;
    Log("[switchlook] installed (SetMaterial's exec function detoured)");
    g.preGc = HookPreGc(beforeGameCode);
    if (!g.preGc) Log("[switchlook] originals the game made are not kept from garbage collection (no pre-collection hook)");
    for (int k = 0; k < kBits; ++k) {  // Phase B: each flag on its own
        if (!g.info.bitExec[k]) continue;
        uint8_t* const r = AllocNearGame(64);
        if (!r) {
            Log("[switchlook] no free memory near the game's code for %s's detour: that flag is left as the game writes it", kBitExecName[k]);
            continue;
        }
        g.bitOrig[k] = reinterpret_cast<ExecFn>(r);
        g.bitSet[k] = reinterpret_cast<SetBoolFn>(g.info.bitSet[k]);
        g.bitOn[k] = Detour(g.info.bitExec[k], reinterpret_cast<void*>(kBitHook[k]), r, beforeGameCode, kBoolPrologue);
        Log(g.bitOn[k] ? "[switchlook] %s's exec function detoured (the flag the effect's restore writes back)"
                       : "[switchlook] %s's first instruction changed or the detour could not be placed: that flag is left as the game writes it",
            kBitExecName[k]);
    }
    return true;
}

int SwitchLookRestoreAll()
{
    if (!g.installed || !OnGt()) return 0;
    NewGen();
    const int n = RestoreAllNow();
    if (n) Log("[switchlook] %d remembered slots and flags put back at once", n);
    return n;
}

void SetSwitchLookRestoreFix(bool on)
{
    if (on && !g.installed) return;
    if (g_on.exchange(on) != on) {
        g_gen.fetch_add(1);
        Log("[switchlook] SwitchLookRestoreFix %s", on ? "on" : "off");
        TraceAnew();
    }
}

void SwitchLookRestoreFrameEnd()
{
    if (g_ms.count && OnGt()) MissFrameEnd();  // SwitchLookApplyFix: components whose switch effect is starting or fading
    const bool on = g_on.load(std::memory_order_relaxed);
    if (!g.installed || (!g.rooted && !g.anyShown && !(on && g.count)) || !OnGt()) return;
    if ((++g.frame & 15) == 0 || !on) {
        if (on) {  // S-124: slots an idle status-effect component left showing its instance (one check per entry)
            NewGen();
            ++g_idleSweeps;
            IdleSweep();
        }
        SweepRooted();
    }
}

uint64_t SwitchLookRestorePreGcCalls() { return g_preGcCalls.load(); }

// SwitchLookApplyFix: needs SwitchLookRestoreFix's SetMaterial detour (the game's own switch is seen there) and
// ProcessEvent; the blueprint's ReceiveTick is hooked once a status-effect component is seen calling (MissSeeClass)
bool InstallSwitchLookApply()
{
    if (g_ms.installed) return true;
    if (!g.installed) {
        Log("[switchapply] SwitchLookRestoreFix's detours are not installed (SwitchLookRestoreFix=1 at start-up is needed): "
            "SwitchLookApplyFix not installed");
        return false;
    }
    uint8_t* const pe = FindProcessEvent();
    if (!pe) {
        Log("[switchapply] UObject::ProcessEvent not found: SwitchLookApplyFix not installed");
        return false;
    }
    g_ms.pe = reinterpret_cast<PeFn>(pe);
    g_ms.installed = true;
    Log("[switchapply] installed (ProcessEvent exe+0x%llX; the status-effect blueprint's ticks are hooked once its classes are loaded)",
        static_cast<unsigned long long>(pe - Game().base));
    return true;
}
void SetSwitchLookApplyFix(bool on)
{
    if (on && !g_ms.installed) return;
    if (g_missOn.load() == on) return;
    if (on) g_ms.blindUntil = IdleNowMs() + kMissBlindMs;  // a fade already running is not judged (read on the game thread;
                                                           // a torn read only shortens or lengthens the blind second)
    g_missOn.store(on);
    Log("[switchapply] SwitchLookApplyFix %s", on ? "on" : "off");
    TraceAnew();
}
void LogSwitchLookApplyStats()
{
    if (!g_ms.installed || !g_missFades.load()) return;
    Log("[switchapply] stats: %llu fades watched, %llu with the game's own switch, %llu fade-ins ended without it (\"Apply All "
        "MID Data\" called; %llu of the calls switched a slot), %llu ended otherwise (a fade-out: no call), %llu without it but the "
        "effect no longer on (no call), %llu given up after %lld s, %llu state not readable, %llu not watched (table full); "
        "%d classes looked at",
        static_cast<unsigned long long>(g_missFades.load()), static_cast<unsigned long long>(g_missNormal.load()),
        static_cast<unsigned long long>(g_missCalls.load()), static_cast<unsigned long long>(g_missWrote.load()),
        static_cast<unsigned long long>(g_missEnded.load()), static_cast<unsigned long long>(g_missGone.load()),
        static_cast<unsigned long long>(g_missGaveUp.load()),
        static_cast<long long>(kMissGiveUpMs / 1000), static_cast<unsigned long long>(g_missUnknown.load()),
        static_cast<unsigned long long>(g_missFull.load()), g_ms.ticks);
}
void SwitchLookApplyState(SwitchLookApplyInfo* out)
{
    if (!out) return;
    out->installed = g_ms.installed;
    out->processEvent = reinterpret_cast<uint8_t*>(g_ms.pe);
    out->tickFn = g_ms.ticks ? g_ms.tick[0].fn : nullptr;
    out->fades = g_missFades.load();
    out->normal = g_missNormal.load();
    out->calls = g_missCalls.load();
    out->ended = g_missEnded.load();
}

void LogSwitchLookRestoreStats()
{
    if (!g.installed || (!g_applies.load() && !g_bitCaptured[kRt].load() && !g_bitCaptured[kCd].load() && !g_bitCaptured[kDither].load())) return;
    Log("[switchlook] stats: %llu switch applies seen, %llu restores corrected (a status-effect instance about to be put back "
        "as the original), %llu given their own mesh's original (another mesh's saved material), %llu normal restores, %llu other restores left as they were, %llu slots not followed (unknown "
        "status-effect instance), %llu left to another status-effect component, %llu not followed (table full), %llu calls "
        "with other arguments, %llu of the corrections at a repeat restore; originals kept from garbage collection: %d now, %llu in "
        "all, %llu released as their character, level or world went (%llu of them just before a collection), %llu released as "
        "the slot shows another material (%llu taken again once it showed the original), %llu handed to another slot of the same "
        "object, %llu not kept (cap), %llu pre-collection calls%s",
        static_cast<unsigned long long>(g_applies.load()), static_cast<unsigned long long>(g_corrected.load()),
        static_cast<unsigned long long>(g_aliased.load()), static_cast<unsigned long long>(g_normal.load()), static_cast<unsigned long long>(g_otherWrite.load()),
        static_cast<unsigned long long>(g_untracked.load()), static_cast<unsigned long long>(g_otherBpc.load()),
        static_cast<unsigned long long>(g_full.load()), static_cast<unsigned long long>(g_shape.load()),
        static_cast<unsigned long long>(g_again.load()), g.rooted, static_cast<unsigned long long>(g_rootedTotal.load()),
        static_cast<unsigned long long>(g_releasedGone.load()), static_cast<unsigned long long>(g_releasedPreGc.load()),
        static_cast<unsigned long long>(g_releasedShown.load()), static_cast<unsigned long long>(g_retaken.load()),
        static_cast<unsigned long long>(g_handedOver.load()), static_cast<unsigned long long>(g_rootFull.load()),
        static_cast<unsigned long long>(g_preGcCalls.load()),
        g.preGc ? "" : " (no pre-collection hook: none kept)");
    Log("[switchlook] places on characters: %d open, %d at rest; clothing made anew during an effect: %llu slots found again by their "
        "child actor component at a switch and %llu at a restore, %llu no longer waited for (no effect on any more), %llu restores onto a "
        "slot showing its own material left out; restores let through as their effect is still on: %llu slots (%llu put right later); own "
        "instances gone with their map: %llu slots, their material file is their own since",
        g.count, g.places - g.count, static_cast<unsigned long long>(g_againApply.load()),
        static_cast<unsigned long long>(g_againRemove.load()), static_cast<unsigned long long>(g_waitEnded.load()),
        static_cast<unsigned long long>(g_keptShown.load()), static_cast<unsigned long long>(g_stillOn.load()),
        static_cast<unsigned long long>(g_stillOnSwept.load()), static_cast<unsigned long long>(g_ownFile.load()));
    if (g.bitOn[kRt] || g.bitOn[kCd] || g.bitOn[kDither]) {
        char line[768];
        int at = 0;
        for (int k = 0; k < kBits; ++k)
            at += snprintf(line + at, sizeof line - at, "%s%ls %s: %llu remembered, %llu restores given it (%llu differing from the game's), "
                           "%llu left to the game, %llu dropped by another write", k ? "; " : "", kBitPropName[k],
                           g.bitOn[k] ? "on" : "off", static_cast<unsigned long long>(g_bitCaptured[k].load()),
                           static_cast<unsigned long long>(g_bitRestored[k].load()), static_cast<unsigned long long>(g_bitCorrected[k].load()),
                           static_cast<unsigned long long>(g_bitLeft[k].load()), static_cast<unsigned long long>(g_bitOther[k].load()));
        Log("[switchlook] flags: %s; %d components followed, %llu not (table full)", line, g.caps,
            static_cast<unsigned long long>(g_capFull.load()));
    }
    if (g_idleSweeps.load())
        Log("[switchlook] effects gone without the component's end (S-124): %llu slots and %llu flags put back, %llu left "
            "(original gone), %llu sweeps; component states read: %llu busy, %llu idle, %llu unknown",
            static_cast<unsigned long long>(g_idleRestored.load()), static_cast<unsigned long long>(g_idleFlags.load()),
            static_cast<unsigned long long>(g_idleLeft.load()), static_cast<unsigned long long>(g_idleSweeps.load()),
            static_cast<unsigned long long>(g_idleBusy.load()), static_cast<unsigned long long>(g_idleIdle.load()),
            static_cast<unsigned long long>(g_idleUnknown.load()));
}

// ---- self-test: the rules on fake objects (a fake GUObjectArray, the blueprint class, its two functions and their
// locals, components with material slots, the call's bytecode), through the hook itself ----
namespace {
struct FakeObj {
    uint8_t b[0x200];
};
constexpr int kTObjs = 112, kTSlots = 4;
uint8_t* g_tSlots[kTObjs][kTSlots];  // each component's slot materials
FakeObj* g_tObjs = nullptr;  // on the heap while the test runs (no test state in the DLL's image)
int g_tExecCalls = 0;
uint8_t* TestGetMaterial(uint8_t* comp, int32_t idx)
{
    int32_t i = 0;
    memcpy(&i, comp + kObjIndex, 4);
    return idx >= 0 && idx < kTSlots ? g_tSlots[i][idx] : nullptr;
}
// the exec function's stand-in: reads its two arguments as Stack.Step would (the locals the bytecode names) and sets them
void TestExec(uint8_t* context, uint8_t* stack, void*)
{
    ++g_tExecCalls;
    const uint8_t* const code = Ptr(stack, kFrameCode);
    uint8_t* const locals = Ptr(stack, kFrameLocals);
    const uint8_t* p1 = nullptr;
    const uint8_t* p2 = nullptr;
    memcpy(&p1, code + 1, 8);
    memcpy(&p2, code + 10, 8);
    int32_t idx = 0, ci = 0;
    uint8_t* mat = nullptr;
    int32_t o1 = 0, o2 = 0;
    memcpy(&o1, p1 + kPropOffset, 4);
    memcpy(&o2, p2 + kPropOffset, 4);
    memcpy(&idx, locals + o1, 4);
    memcpy(&mat, locals + o2, 8);
    memcpy(&ci, context + kObjIndex, 4);
    if (idx >= 0 && idx < kTSlots) g_tSlots[ci][idx] = mat;
}
const wchar_t* g_tMissing = nullptr;
NameId* TestFName(NameId* out, const wchar_t* name, int)
{
    static const wchar_t* const names[] = {L"BPC_StatusEffect_C", L"Apply All MID Data", L"Remove Material Switch",
                                           L"Temp_int_Array_Index_Variable_1", L"CallFunc_Array_Get_Item_1",
                                           L"Temp_int_Array_Index_Variable", L"CallFunc_Array_Get_Item", L"IntProperty",
                                           L"ObjectProperty", L"Other Function", L"MaterialInstanceDynamic",
                                           // Phase B: 72..82
                                           L"bVisibleInRayTracing", L"bRenderCustomDepth", L"bDoDither", L"bOwnerNoSee",
                                           L"bOnlyOwnerSee", L"bHiddenInGame", L"bVisible", L"CastShadow", L"OverlayMaterial",
                                           L"BoolProperty", L"CompData", L"StructPropertyUnused", L"AttachParent",
                                           // S-124 (s124b): 85..90
                                           L"MaterialSwitchIsFading", L"MaterialSwitch_EffectIsStarting", L"StatusEffectsList",
                                           L"StatusEffectForm", L"bCanSwitchMaterial", L"ArrayProperty"};
    *out = NameId{};
    if (g_tMissing && !wcscmp(name, g_tMissing)) return out;
    for (uint32_t i = 0; i < sizeof names / sizeof names[0]; ++i)
        if (!wcscmp(name, names[i])) out->index = 61 + i;
    if (!wcscmp(name, L"/Engine/Transient")) out->index = 300;  // the transient package (s124b)
    // SwitchLookApplyFix: the blueprint's tick and start function (the fake fnCreate's name), the component's two more
    // bools and its form
    if (!wcscmp(name, L"ReceiveTick")) out->index = 313;
    if (!wcscmp(name, L"Set Fade Value On All Material Switch MIDs")) out->index = 314;
    if (!wcscmp(name, L"Value")) out->index = 315;
    if (!wcscmp(name, L"FloatProperty")) out->index = 316;
    if (!wcscmp(name, L"Create Invisibility Data For Component")) out->index = 91;
    if (!wcscmp(name, L"MaterialSwitchFade in(T) Fade Out(F)")) out->index = 310;
    if (!wcscmp(name, L"ApplyMaterialSwitch")) out->index = 311;
    if (!wcscmp(name, L"form")) out->index = 312;
    if (!wcscmp(name, L"ActorComponent")) out->index = 317;
    // the child actor components that make a character's clothing
    if (!wcscmp(name, L"Actor")) out->index = 320;
    if (!wcscmp(name, L"ParentComponent")) out->index = 321;
    if (!wcscmp(name, L"WeakObjectProperty")) out->index = 322;
    if (!wcscmp(name, L"ChildActor")) out->index = 323;
    if (!wcscmp(name, L"Parent")) out->index = 324;
    return out;
}
// Phase B: the fake components' flags (ray tracing +0x100 bit 0x01, custom depth +0x101 bit 0x40, dither +0x102 a whole bool)
constexpr uint32_t kTBitByte[kBits] = {0x100, 0x101, 0x102};
constexpr uint8_t kTBitMask[kBits] = {0x01, 0x40, 0x01};
void TestSetBitAt(int k, uint8_t* comp, bool v)
{
    uint8_t& b = comp[kTBitByte[k]];
    b = static_cast<uint8_t>(v ? (b | kTBitMask[k]) : (b & ~kTBitMask[k]));
}
// the three exec functions' stand-in: the argument as Stack.Step would read it (true / false literal, a bool local, a bool
// member of a struct local), then the native setter
template <int K> void TestBitExec(uint8_t* comp, uint8_t* stack, void*)
{
    ++g_tExecCalls;
    const uint8_t* const code = Ptr(stack, kFrameCode);
    uint8_t* const locals = Ptr(stack, kFrameLocals);
    bool v = false;
    const uint8_t* p = nullptr;
    const uint8_t* q = nullptr;
    int32_t o = 0, o2 = 0;
    if (code[0] == 0x27) {
        v = true;
    } else if (code[0] == kExLocal) {
        memcpy(&p, code + 1, 8);
        memcpy(&o, p + kPropOffset, 4);
        v = (locals[o + p[kBoolByteOffset]] & p[kBoolByteMask]) != 0;
    } else if (code[0] == kExStructMember) {
        memcpy(&p, code + 1, 8);
        memcpy(&q, code + 10, 8);
        memcpy(&o, q + kPropOffset, 4);
        memcpy(&o2, p + kPropOffset, 4);
        v = (locals[o + o2 + p[kBoolByteOffset]] & p[kBoolByteMask]) != 0;
    }
    TestSetBitAt(K, comp, v);
}
template <int K> void TestSetBit(uint8_t* comp, bool v) { TestSetBitAt(K, comp, v); }
void TestSetMaterial(uint8_t* comp, int32_t idx, uint8_t* mat)
{
    int32_t i = 0;
    memcpy(&i, comp + kObjIndex, 4);
    if (idx >= 0 && idx < kTSlots) g_tSlots[i][idx] = mat;
}
// SwitchLookApplyFix: ProcessEvent's and the tick's script runner's stand-ins (what they were called with; the test's
// "Apply All MID Data" and tick body)
int g_tPeCalls = 0, g_tTickCalls = 0;
uint8_t *g_tPeObj = nullptr, *g_tPeFn = nullptr;
std::function<void(uint8_t*)>* g_tPeDo = nullptr;
std::function<void(uint8_t*)>* g_tTickDo = nullptr;
uint8_t* g_tFadeFn = nullptr;  // calls of this one are counted apart, with the value passed
int g_tFadeCalls = 0;
float g_tFadeValue = -1.0f;
void TestMissPe(void* obj, void* fn, void* parms)
{
    if (fn == g_tFadeFn) {
        ++g_tFadeCalls;
        memcpy(&g_tFadeValue, parms, 4);
        return;
    }
    ++g_tPeCalls;
    g_tPeObj = static_cast<uint8_t*>(obj);
    g_tPeFn = static_cast<uint8_t*>(fn);
    if (g_tPeDo && *g_tPeDo) (*g_tPeDo)(g_tPeObj);
}
void TestMissTick(uint8_t* context, uint8_t*, void*)
{
    ++g_tTickCalls;
    if (g_tTickDo && *g_tTickDo) (*g_tTickDo)(context);
}
DWORD WINAPI TestPreGcOff(void*)
{
    PreGcHook();
    return 0;
}
DWORD WINAPI TestOffThread(void* p)
{
    uint8_t* const* a = static_cast<uint8_t* const*>(p);
    ExecHook(a[0], a[1], nullptr);
    return 0;
}
}  // namespace

// ---- self-test: the order of events of a real run on a made-up character (from here to SwitchLookReplayTest) ----
// The run (2026-12-26): a ring of Chameleon on, off and on again, Invisibility over it, its end, the ring off. In small, what
// the game does there:
//  - the status-effect blueprint keeps one saved list per item class and mesh asset, filled by the first mesh of that name
//    (the first- and third-person copies of a piece share it), with the list's own instances; the start of another effect
//    empties the list and takes it anew, a new start of the same one keeps it; custom depth and dither are set before they
//    are saved. Bow and quiver have components of their own;
//  - at every ring on or off the first-person clothing is made anew: not only new meshes, a new ACTOR (the child actor
//    component that makes it stays), wearing what the old one wore. Its own materials were made on the meshes of a much
//    earlier actor, long destroyed;
//  - a garbage collection frees what nothing in the world, no list and no root-set bit holds; freed places are used again at once;
//  - a map change (a fast travel, a door with a loading screen) moves the character with its components to the new world. Every
//    object of the old one is destroyed, the first-person clothing's own instances too (made on meshes of the old world);
//    the clothing is made anew wearing what is left, bow and quiver are new, with new status-effect components;
//  - in every frame in first person a first-person slot that shows a material file gets an instance of it (the wall clipping
//    fix of the player's tick).
namespace {
constexpr int kRObjs = 4096, kRSlots = 14;
enum RKind : uint8_t { kRFree = 0, kRFixed, kRActor, kRMesh, kRMid };
enum RForm { kRChameleon = 0, kRInvisibility = 1, kRShield = 2, kRForms = 3 };  // (the last one does not switch materials)
uint8_t* RGetMaterial(uint8_t* comp, int32_t idx);
void RSetMaterial(uint8_t* comp, int32_t idx, uint8_t* mat);
void RExec(uint8_t* context, uint8_t* stack, void*);
NameId* RFName(NameId* out, const wchar_t* name, int);
const wchar_t* g_rMissing = nullptr;

struct RSlots {  // a mesh's slots
    uint8_t* m[kRSlots] = {};
    uint8_t*& operator[](size_t k) { return m[k]; }
    uint8_t* operator[](size_t k) const { return m[k]; }
    std::vector<uint8_t*> first(size_t n) const { return std::vector<uint8_t*>(m, m + n); }
};
struct RMeshDef {
    const wchar_t* name;
    int asset;
    std::vector<uint8_t*> mats;
};
struct RPiece {  // one slot of the character's clothing: the child actor component and what it holds now
    uint8_t* maker = nullptr;
    int cls = 0;
    std::vector<RMeshDef> def;
    uint8_t* actor = nullptr;
    std::vector<uint8_t*> mesh;
    std::vector<std::vector<uint8_t*>> own;
};
struct RData {  // the blueprint's saved list for one item class and mesh asset
    std::vector<uint8_t*> saved, fx;
    bool cd = false, di = false;
};
struct RBpc {  // a status-effect component
    uint8_t* obj = nullptr;
    int form = -1;
    std::vector<std::pair<std::pair<const uint8_t*, int>, int>> key;
    std::vector<RData> data;
    std::vector<std::pair<uint8_t*, int>> prim;
};
struct ROptions {
    bool actorNew = true;   // the first-person clothing: a new actor (the game), or only new meshes in the living one
    bool nameNew = false;   // ... under a new name (EquipRefreshOneSpawn 0)
    bool carry = true;      // ... wearing what the old one wore, or its real materials
    bool firstPerson = true;  // whose mesh comes first at a start
};
struct RSeen {  // what the character shows
    int effect[kRForms] = {}, weapon[kRForms] = {};
    int shown = 0, other = 0, flags = 0, depth = 0, dither = 0, rt = 0;  // slots with an effect's instance, with another material than their own; flags on
};
struct RStage {
    const char* what;
    int entries, held;
    RSeen seen;
};

struct RPerson {  // one character, what it wears and its status-effect components
    uint8_t* pawn = nullptr;
    uint8_t** list = nullptr;  // its effect list's data
    std::vector<uint8_t*> body, weapon, ring;                       // meshes
    std::vector<std::pair<uint8_t*, std::vector<uint8_t*>>> owns;   // the own materials of a mesh that stays
    std::vector<RPiece> p1, p3;                                     // first- and third-person clothing
    RBpc bpc, bow, quiver;
    std::vector<int> effects;
};

struct Replay : RPerson {
    RPerson other;     // another character in the same world (see turn)
    bool raw = false;  // the game's functions called without the hooks
    std::unique_ptr<FakeObj[]> obj{new FakeObj[kRObjs]()};
    std::unique_ptr<uint8_t[]> items{new uint8_t[kRObjs * kItemSize]()};
    std::vector<RSlots> slot = std::vector<RSlots>(kRObjs), asIs = slot;  // (asIs: the mesh asset's own materials)
    std::vector<std::pair<RSlots, std::array<uint8_t, 3>>> carried;  // what the clothing wore, kept by its makers through a map change
    bool gap = false;             // bow and quiver, new in this world, wear only the last of two effects
    bool maps = false;            // a map change was made (see look)
    int leaks = 0;                // worlds that outlived the collection meant to free them (the game would stop)
    std::vector<uint8_t> kind = std::vector<uint8_t>(kRObjs), slots = std::vector<uint8_t>(kRObjs), rt0 = std::vector<uint8_t>(kRObjs);
    std::vector<int> asset = std::vector<int>(kRObjs), form = std::vector<int>(kRObjs, -1);
    std::vector<int> freed;
    std::vector<std::wstring> names;
    std::vector<std::unique_ptr<uint8_t[]>> blocks;  // properties, their classes, the lists' data
    std::vector<std::pair<std::wstring, uint8_t*>> fieldClass;
    uint8_t array[0x40] = {};
    uint8_t* chunk = nullptr;
    void* vtable[0x100] = {};
    uint8_t codeApply[32] = {}, codeRemove[32] = {}, codeTrue[32] = {}, codeDither[32] = {}, codeDepth[32] = {}, codeRt[32] = {};
    uint8_t *cWorld, *cLevel, *pack;
    uint8_t *cPackage, *cActor, *cPawn, *cMaker, *cMesh, *cBpc, *cMic, *cMid, *cForm, *cEntry, *cOther;
    std::vector<uint8_t*> cItem;  // Gauntlets, Shirt, Mitts, Mail, Shoes, Pants, Ring, Bow, Quiver
    uint8_t *fnApply, *fnRemove, *fnCreate, *fnUber;
    uint8_t *transient, *world, *level, *fxParent, *own0;
    uint8_t *formObj[kRForms], *entry[kRForms];
    std::vector<uint8_t*> mic;  // the pieces' materials that are files
    ROptions opt;
    uint32_t gen = 0, midNo = 0;
    int serials = 1000;

    int at(const uint8_t* p) const { return static_cast<int>(reinterpret_cast<const FakeObj*>(p) - obj.get()); }
    int32_t flagsOf(const uint8_t* p) const { int32_t v = 0; memcpy(&v, items.get() + kItemSize * at(p) + kItemFlags, 4); return v; }
    void setFlags(const uint8_t* p, int32_t v) { memcpy(items.get() + kItemSize * at(p) + kItemFlags, &v, 4); }
    bool dead(const uint8_t* p) const { return (flagsOf(p) & kItemDead) != 0; }
    void destroy(uint8_t* p) { setFlags(p, flagsOf(p) | (1 << 29)); }
    uint8_t* block(size_t n) { blocks.emplace_back(new uint8_t[n]()); return blocks.back().get(); }
    NameId name(const wchar_t* text, uint32_t number = 0)
    {
        for (size_t i = 0; i < names.size(); ++i)
            if (names[i] == text) return NameId{static_cast<uint32_t>(i + 1), number};
        names.emplace_back(text);
        return NameId{static_cast<uint32_t>(names.size()), number};
    }
    void setName(uint8_t* p, NameId n) { memcpy(p + kObjName, &n, 8); }
    static void put(uint8_t* p, size_t off, const void* v) { memcpy(p + off, &v, 8); }
    uint8_t* make(RKind k, const uint8_t* cls, const uint8_t* outer, const wchar_t* text, uint32_t number = 0, int32_t serial = 0)
    {
        if (freed.empty()) return nullptr;
        const int32_t i = freed.back();
        freed.pop_back();
        uint8_t* const p = obj[static_cast<size_t>(i)].b;
        memset(p, 0, sizeof(FakeObj));
        memcpy(p + kObjIndex, &i, 4);
        put(p, 0, vtable);
        put(p, kObjClass, cls);
        put(p, kObjOuter, outer);
        setName(p, name(text, number));
        uint8_t* const it = items.get() + kItemSize * i;
        memset(it, 0, kItemSize);
        memcpy(it, &p, 8);
        memcpy(it + kItemSerial, &serial, 4);
        const size_t s = static_cast<size_t>(i);
        kind[s] = k;
        slots[s] = 0;
        slot[s] = asIs[s] = RSlots{};
        form[s] = -1;
        return p;
    }
    void release(int i)
    {
        memset(items.get() + kItemSize * i, 0, kItemSize);
        memset(obj[static_cast<size_t>(i)].b, 0xDD, sizeof(FakeObj));
        kind[static_cast<size_t>(i)] = kRFree;
        freed.push_back(i);
    }
    uint8_t* classOf(const wchar_t* text, const uint8_t* super)
    {
        uint8_t* const c = make(kRFixed, nullptr, nullptr, text);
        put(c, kStructSuper, super);
        return c;
    }
    uint8_t* propClass(const wchar_t* text)
    {
        for (auto& f : fieldClass)
            if (f.first == text) return f.second;
        uint8_t* const c = block(0x40);
        const NameId n = name(text);
        memcpy(c, &n, 8);
        fieldClass.emplace_back(text, c);
        return c;
    }
    uint8_t* prop(uint8_t* owner, const wchar_t* text, const wchar_t* cls, int32_t off, uint8_t mask = 0)
    {
        uint8_t* const p = block(0x80);
        put(p, kFieldClass, propClass(cls));
        const NameId n = name(text);
        memcpy(p + kFieldName, &n, 8);
        memcpy(p + kPropOffset, &off, 4);
        p[kBoolByteMask] = p[kBoolFieldMask] = mask;
        if (owner) {
            put(p, kFieldNext, Ptr(owner, kStructProps));
            put(owner, kStructProps, p);
        }
        return p;
    }
    static void locals2(uint8_t* c, const uint8_t* a, const uint8_t* b)
    {
        c[0] = kExLocal;
        put(c, 1, a);
        c[9] = kExLocal;
        put(c, 10, b);
        c[18] = kExEndParms;
    }

    Replay()
    {
        for (int i = kRObjs - 1; i >= 0; --i) freed.push_back(i);
        chunk = items.get();
        put(array, kArrayChunks, &chunk);
        const int32_t num = kRObjs;
        memcpy(array + kArrayNum, &num, 4);
        vtable[0x658 / 8] = reinterpret_cast<void*>(&RGetMaterial);
        vtable[0x668 / 8] = reinterpret_cast<void*>(&RSetMaterial);
        cPackage = classOf(L"Package", nullptr);
        cOther = classOf(L"Other", nullptr);
        cActor = classOf(L"Actor", nullptr);
        prop(cActor, L"ParentComponent", L"WeakObjectProperty", 0x120);
        cPawn = classOf(L"BP_OblivionPlayerCharacter_C", cActor);
        prop(cPawn, L"StatusEffectsList", L"ArrayProperty", 0x180);
        uint8_t* const cComp = classOf(L"ActorComponent", nullptr);
        uint8_t* const cScene = classOf(L"SceneComponent", cComp);
        prop(cScene, L"AttachParent", L"ObjectProperty", 0x110);
        uint8_t* const cPrim = classOf(L"PrimitiveComponent", cScene);
        prop(cPrim, L"bVisibleInRayTracing", L"BoolProperty", 0x100, 1);
        prop(cPrim, L"bRenderCustomDepth", L"BoolProperty", 0x101, 0x40);
        prop(cPrim, L"bDoDither", L"BoolProperty", 0x102, 1);
        prop(cPrim, L"bOwnerNoSee", L"BoolProperty", 0x103, 1);
        prop(cPrim, L"bVisible", L"BoolProperty", 0x104, 2);
        cMesh = classOf(L"MeshComponent", cPrim);
        prop(cMesh, L"OverlayMaterial", L"ObjectProperty", 0x108);
        cMaker = classOf(L"ChildActorComponent", cScene);
        prop(cMaker, L"ChildActor", L"ObjectProperty", 0x128);
        cBpc = classOf(L"BPC_StatusEffect_C", cComp);
        prop(cBpc, L"MaterialSwitchIsFading", L"BoolProperty", 0x180, 1);
        prop(cBpc, L"MaterialSwitch_EffectIsStarting", L"BoolProperty", 0x181, 1);
        prop(cBpc, L"form", L"ObjectProperty", 0x188);
        uint8_t* const cInst = classOf(L"MaterialInstance", nullptr);
        prop(cInst, L"Parent", L"ObjectProperty", 0x130);
        cMic = classOf(L"MaterialInstanceConstant", cInst);
        cMid = classOf(L"MaterialInstanceDynamic", cInst);
        cForm = classOf(L"VStatusEffectForm", nullptr);
        prop(cForm, L"bCanSwitchMaterial", L"BoolProperty", 0x30, 1);
        cEntry = classOf(L"VStatusEffectOnPawn", nullptr);
        prop(cEntry, L"StatusEffectForm", L"ObjectProperty", 0x28);
        for (const wchar_t* n : {L"Gauntlets_C", L"Shirt_C", L"Mitts_C", L"Mail_C", L"Shoes_C", L"Pants_C", L"Ring_C", L"Bow_C", L"Quiver_C"})
            cItem.push_back(classOf(n, cActor));
        fnApply = make(kRFixed, nullptr, cBpc, L"Apply All MID Data");
        uint8_t* const am = prop(fnApply, L"CallFunc_Array_Get_Item_1", L"ObjectProperty", 0x18);
        uint8_t* const ai = prop(fnApply, L"Temp_int_Array_Index_Variable_1", L"IntProperty", 0x10);
        locals2(codeApply, ai, am);
        fnRemove = make(kRFixed, nullptr, cBpc, L"Remove Material Switch");
        uint8_t* const data = prop(fnRemove, L"CompData", L"StructProperty", 0x40);
        uint8_t* const rm = prop(fnRemove, L"CallFunc_Array_Get_Item", L"ObjectProperty", 0x28);
        uint8_t* const ri = prop(fnRemove, L"Temp_int_Array_Index_Variable", L"IntProperty", 0x20);
        locals2(codeRemove, ri, rm);
        fnCreate = make(kRFixed, nullptr, cBpc, L"Create Invisibility Data For Component");
        fnUber = make(kRFixed, nullptr, cBpc, L"ExecuteUbergraph_BPC_StatusEffect");
        codeTrue[0] = 0x27;
        codeTrue[1] = kExEndParms;
        uint8_t* const lRt = prop(nullptr, L"Not", L"BoolProperty", 0x60, 1);
        codeRt[0] = kExLocal;
        put(codeRt, 1, lRt);
        codeRt[9] = kExEndParms;
        const auto member = [&](uint8_t* c, int32_t off) {
            c[0] = kExStructMember;
            put(c, 1, prop(nullptr, L"Saved", L"BoolProperty", off, 1));
            c[9] = kExLocal;
            put(c, 10, data);
            c[18] = kExEndParms;
        };
        member(codeDither, 0);
        member(codeDepth, 1);
        transient = make(kRFixed, cPackage, nullptr, L"/Engine/Transient");
        fxParent = make(kRFixed, cMic, nullptr, L"MIC_StatusEffect_Chameleon_PlayerOnly");
        own0 = make(kRFixed, cMic, nullptr, L"MIC_Own");
        const wchar_t* const fn[kRForms] = {L"Default__BP_effectChameleon_C", L"Default__BP_effectInvisibility_C", L"Default__BP_effectShield_C"};
        for (int i = 0; i < kRForms; ++i) {
            formObj[i] = make(kRFixed, cForm, nullptr, fn[i]);
            formObj[i][0x30] = i != kRShield ? 1 : 0;
            entry[i] = make(kRFixed, cEntry, nullptr, L"VStatusEffectOnPawn", static_cast<uint32_t>(i + 1));
            put(entry[i], 0x28, formObj[i]);
        }
        for (int i = 0; i < 16; ++i) mic.push_back(make(kRFixed, cMic, nullptr, L"MIC_Item", static_cast<uint32_t>(i + 1)));
        pack = make(kRFixed, cPackage, nullptr, L"/Game/World");
        cWorld = classOf(L"World", nullptr);
        cLevel = classOf(L"Level", nullptr);
        newWorld();
    }
    void newWorld()
    {
        world = make(kRFixed, cWorld, pack, L"World");
        level = make(kRFixed, cLevel, world, L"PersistentLevel");
    }
    uint8_t* shows(const uint8_t* m, size_t k) const  // GetMaterial: the slot's own entry, else the mesh asset's
    {
        const size_t i = static_cast<size_t>(at(m));
        return slot[i][k] ? slot[i][k] : asIs[i][k];
    }

    // the module as at start-up, with this world's object array
    void plug()
    {
        {
            const std::unique_ptr<State> fresh(new State());
            g = *fresh;
        }
        g.objArray = array;
        g.fname = &RFName;
        g.getSlot = 0x658;
        g.info.setSlot = 0x668;
        g.original = &RExec;
        g.preGc = true;
        g.installed = true;
        g.gen = g_gen.load();
        g.bitOrig[kRt] = &TestBitExec<kRt>;
        g.bitOrig[kCd] = &TestBitExec<kCd>;
        g.bitOrig[kDither] = &TestBitExec<kDither>;
        g.bitSet[kRt] = &TestSetBit<kRt>;
        g.bitSet[kCd] = &TestSetBit<kCd>;
        g.bitSet[kDither] = &TestSetBit<kDither>;
        for (int k = 0; k < kBits; ++k) g.bitOn[k] = true;
        g_idle = IdleState{};
        for (IdleWatch& w : g_watch) w = IdleWatch{};
    }

    // ---- the character ----
    void showList()
    {
        int32_t n = 0;
        for (int f : effects) list[n++] = entry[f];
        put(pawn, 0x180, list);
        memcpy(pawn + 0x188, &n, 4);
    }
    uint8_t* newMid(const uint8_t* outer, const uint8_t* parent, int f = -1)
    {
        uint8_t* const m = make(kRMid, cMid, outer, L"MaterialInstanceDynamic", ++midNo);
        put(m, 0x130, parent);
        form[static_cast<size_t>(at(m))] = f;
        return m;
    }
    uint8_t* newMesh(const uint8_t* actor, const wchar_t* text, int assetNo, const std::vector<uint8_t*>& mats, const uint8_t* attach, bool isStatic)
    {
        uint8_t* const m = make(kRMesh, cMesh, actor, text);
        const size_t i = static_cast<size_t>(at(m));
        asset[i] = assetNo;
        slots[i] = static_cast<uint8_t>(mats.size());
        for (size_t k = 0; k < mats.size(); ++k) slot[i][k] = asIs[i][k] = mats[k];
        m[0x104] = 2;
        rt0[i] = isStatic ? 1 : 2;  // (2: the effect never touches this mesh's ray-tracing flag)
        TestSetBitAt(kRt, m, true);
        put(m, 0x110, attach);
        return m;
    }
    void spawn(RPiece& p, const std::vector<uint8_t*>& old)
    {
        const wchar_t* const nm = names[NameOf(cItem[static_cast<size_t>(p.cls)]).index - 1].c_str();
        const std::wstring text = nm;  // (names may grow below)
        uint8_t* const a = make(kRActor, cItem[static_cast<size_t>(p.cls)], level, text.c_str(), opt.nameNew ? 9000 + ++gen : static_cast<uint32_t>(at(p.maker)));
        const int32_t w[2] = {at(p.maker), [&] { int32_t s = 0; memcpy(&s, items.get() + kItemSize * at(p.maker) + kItemSerial, 4); return s; }()};
        memcpy(a + 0x120, w, 8);
        put(p.maker, 0x128, a);
        p.actor = a;
        p.mesh.clear();
        for (size_t i = 0; i < p.def.size(); ++i) {
            uint8_t* const m = newMesh(a, p.def[i].name, p.def[i].asset, p.def[i].mats, i ? p.mesh[0] : p.maker, false);
            p.mesh.push_back(m);
            const size_t to = static_cast<size_t>(at(m));
            if (!old.empty() && opt.carry) {
                slot[to] = slot[static_cast<size_t>(at(old[i]))];
                memcpy(m + 0x100, old[i] + 0x100, 3);
            } else if (i < p.own.size()) {
                for (size_t k = 0; k < p.own[i].size(); ++k) slot[to][k] = p.own[i][k];
            }
        }
    }
    void keepOwn(RPiece& p)
    {
        p.own.clear();
        for (uint8_t* m : p.mesh) {
            const size_t i = static_cast<size_t>(at(m));
            p.own.push_back(slot[i].first(slots[i]));
        }
    }
    void ownMids(RPiece& p)  // the game's own instances, made on these meshes
    {
        for (uint8_t* m : p.mesh)
            for (size_t k = 0; k < slots[static_cast<size_t>(at(m))]; ++k) slot[static_cast<size_t>(at(m))][k] = newMid(m, shows(m, k));
        keepOwn(p);
    }
    void fpUpdate(const RPiece& p)  // the blueprint's UpdateFPComponent: the new first-person meshes by their name
    {
        for (uint8_t* m : p.mesh)
            for (const auto& k : bpc.key)
                if (k.first.first == Ptr(p.actor, kObjClass) && k.first.second == asset[static_cast<size_t>(at(m))]) bpc.prim.emplace_back(m, k.second);
    }
    void renew(RPiece& p)
    {
        const std::vector<uint8_t*> old = p.mesh;
        for (uint8_t* m : old) destroy(m);
        if (opt.actorNew) {
            destroy(p.actor);
            const NameId n = NameOf(p.actor);
            setName(p.actor, name(L"DESTROYED_Clothing", n.number));
            spawn(p, old);
        } else {
            for (size_t i = 0; i < old.size(); ++i) {
                const size_t from = static_cast<size_t>(at(old[i]));
                const std::vector<uint8_t*> mats = slot[from].first(slots[from]);
                p.mesh[i] = newMesh(p.actor, p.def[i].name, p.def[i].asset, opt.carry ? mats : p.own[i], i ? p.mesh[0] : p.maker, false);
                if (opt.carry) memcpy(p.mesh[i] + 0x100, old[i] + 0x100, 3);
            }
        }
        fpUpdate(p);
    }
    void rebuild()  // what the game does before each ring on or off (and at a change of view)
    {
        for (RPiece& p : p1) renew(p);
        for (auto& o : owns)
            if (o.first == body[2])
                for (size_t k = 0; k < o.second.size(); ++k) slot[static_cast<size_t>(at(body[2]))][k] = o.second[k];
    }
    void newComp(RBpc& b, const uint8_t* owner)
    {
        b = RBpc{};
        b.obj = make(kRFixed, cBpc, owner, L"BPC_StatusEffect");
    }
    void arms(RBpc& b, int cls, int n, int assetNo, uint8_t* m, bool mid)
    {
        uint8_t* const a = make(kRActor, cItem[static_cast<size_t>(cls)], level, cls == 7 ? L"BP_Iron_Bow_C" : L"BP_Iron_Arrow_Equipped_C", ++gen);
        newComp(b, a);
        for (int i = 0; i < n; ++i) {
            uint8_t* const x = newMesh(a, i ? L"ArrowMesh" : L"Main", i ? assetNo + 1 : assetNo, {m}, i ? weapon.back() : body[0], cls == 8);
            if (mid) slot[static_cast<size_t>(at(x))][0] = newMid(x, m);
            setName(x, name(i ? L"ArrowMesh" : L"Main", static_cast<uint32_t>(i)));
            owns.push_back({x, {slot[static_cast<size_t>(at(x))][0]}});
            weapon.push_back(x);
        }
    }
    void weapons()  // bow and quiver
    {
        weapon.clear();
        owns.resize(body.size());
        arms(bow, 7, 1, 20, mic[9], true);
        arms(quiver, 8, 7, 21, mic[10], false);
    }
    void person(const ROptions& options)
    {
        opt = options;
        pawn = make(kRFixed, cPawn, level, L"BP_OblivionPlayerCharacter_C", static_cast<uint32_t>(++gen));
        list = reinterpret_cast<uint8_t**>(block(8 * sizeof(uint8_t*)));
        newComp(bpc, pawn);
        const auto fixedMesh = [&](const wchar_t* text, int assetNo, std::vector<uint8_t*> mats, int mids) {
            uint8_t* const m = newMesh(pawn, text, assetNo, mats, nullptr, false);
            const size_t i = static_cast<size_t>(at(m));
            for (int k = 0; k < mids; ++k) slot[i][static_cast<size_t>(k)] = mats[static_cast<size_t>(k)] = newMid(m, mats[static_cast<size_t>(k)]);
            owns.emplace_back(m, mats);
            body.push_back(m);
        };
        fixedMesh(L"CharacterMesh0", 1, {mic[0], mic[1]}, 1);
        fixedMesh(L"Head Component", 2, {mic[2], mic[2], mic[2], mic[2], mic[2], mic[2]}, 6);
        fixedMesh(L"First Person Skeletal Mesh", 1, {mic[0], mic[1]}, 0);
        fixedMesh(L"SkeletalMeshComponent", 3, {mic[3]}, 1);
        fixedMesh(L"MergedMeshComponent", 4, {mic[4], mic[5], mic[6], mic[7], mic[8], mic[2], mic[2], mic[2], mic[2], mic[2], mic[2], mic[0], mic[1]}, 0);
        const auto piece = [&](std::vector<RPiece>& to, int cls, std::vector<RMeshDef> def) {
            RPiece p;
            p.maker = make(kRFixed, cMaker, pawn, L"ChildActorComponent", static_cast<uint32_t>(++gen), ++serials);
            p.cls = cls;
            p.def = std::move(def);
            to.push_back(std::move(p));
        };
        uint8_t *const gl = mic[7], *const sh = mic[4], *const fr = mic[5];
        const wchar_t *const R = L"Root Skeletal Mesh", *const C = L"ChaosCloth_0";
        piece(p1, 0, {{R, 10, {gl, gl}}, {C, 11, {gl, gl, gl}}});
        piece(p1, 1, {{R, 12, {sh, sh, fr}}});
        piece(p3, 4, {{R, 13, {fr, mic[8]}}});
        piece(p3, 0, {{R, 10, {gl, gl}}, {C, 11, {gl, gl, gl}}});
        piece(p3, 5, {{R, 14, {mic[6], fr}}});
        piece(p3, 1, {{R, 12, {sh, sh, fr}}, {C, 15, {sh, fr, sh, fr, sh, fr}}});
        for (std::vector<RPiece>* v : {&p3, &p1})
            for (RPiece& p : *v) spawn(p, {});
        for (RPiece& p : p1) ownMids(p);
        for (RPiece& p : p3) keepOwn(p);
        weapons();
        effects.clear();
        showList();
        const bool carry = opt.carry;
        opt.carry = true;
        for (int i = 0; i < 2; ++i)
            for (RPiece& p : p1) renew(p);  // the instances are older than the actor that wears them
        opt.carry = carry;
    }
    void turn() { std::swap(static_cast<RPerson&>(*this), other); }  // the other character's turn
    void item(int n)  // gauntlets or shirt changed for the other pair, both copies
    {
        RPiece &a = p1[static_cast<size_t>(n)], &b = p3[n ? 3u : 1u];
        const int to = a.cls < 2 ? a.cls + 2 : a.cls - 2;
        for (RPiece* p : {&a, &b}) {
            for (uint8_t* m : p->mesh) destroy(m);
            destroy(p->actor);
            p->cls = to;
            p->own.clear();
            for (RMeshDef& d : p->def) d.asset += to >= 2 ? 100 : -100;
            spawn(*p, {});
            if (p == &a) ownMids(*p); else keepOwn(*p);
        }
        fpUpdate(a);
    }
    // the player's tick in first person: a first-person slot that shows a file gets an instance of it
    void playerTick()
    {
        for (RPiece& p : p1)
            for (size_t i = 0; i < p.mesh.size(); ++i)
                for (size_t k = 0; k < p.own[i].size(); ++k) {
                    uint8_t* const was = shows(p.mesh[i], k);
                    if (Ptr(was, kObjClass) == cMid) {
                        if (maps && form[static_cast<size_t>(at(was))] < 0) p.own[i][k] = was;
                        continue;
                    }
                    uint8_t* const m = slot[static_cast<size_t>(at(p.mesh[i]))][k] = newMid(p.mesh[i], was);
                    if (p.own[i][k] == was) p.own[i][k] = m;
                }
    }
    void dress(bool wearCarried)  // all clothing made anew (`wearCarried`: in what is left of what it wore)
    {
        size_t n = 0;
        for (std::vector<RPiece>* v : {&p1, &p3})
            for (RPiece& p : *v) {
                p.own.clear();  // (what a piece made in this world shows: the mesh asset's materials)
                spawn(p, {});
                keepOwn(p);
                for (uint8_t* m : p.mesh) {
                    if (!wearCarried) continue;
                    slot[static_cast<size_t>(at(m))] = carried[n].first;
                    memcpy(m + 0x100, carried[n++].second.data(), 3);
                }
            }
        carried.clear();
        fpUpdate(p1[0]);
        fpUpdate(p1[1]);
    }
    void undress()  // the clothing's actors go; their makers keep what the meshes wore
    {
        carried.clear();
        for (std::vector<RPiece>* v : {&p1, &p3})
            for (RPiece& p : *v) {
                for (uint8_t* m : p.mesh) {
                    carried.push_back({slot[static_cast<size_t>(at(m))], {m[0x100], m[0x101], m[0x102]}});
                    destroy(m);
                }
                destroy(p.actor);
                put(p.maker, 0x128, nullptr);
                p.mesh.clear();
            }
    }
    bool within(const uint8_t* p, const uint8_t* what) const
    {
        for (; p; p = Ptr(p, kObjOuter))
            if (p == what) return true;
        return false;
    }
    void newMap(bool clean = true)  // the character goes to a new world; the old one and everything in it is destroyed and collected
    {
        uint8_t *const w = world, *const l = level;
        maps = true;
        newWorld();
        put(pawn, kObjOuter, level);
        if (other.pawn) put(other.pawn, kObjOuter, level);
        undress();
        for (int i = 0; i < kRObjs; ++i) {
            const size_t k = static_cast<size_t>(i);
            if (kind[k] == kRFree || !within(obj[k].b, l)) continue;
            destroy(obj[k].b);
            if (kind[k] == kRFixed) kind[k] = kRActor;  // (nothing keeps it any more)
        }
        destroy(w);
        kind[static_cast<size_t>(at(w))] = kRActor;
        if (!clean) return;
        collect();
        leaks += kind[static_cast<size_t>(at(w))] != kRFree;
    }
    // a fast travel or a door with a loading screen, in the order of the recorded one (run pr127c, arm trav-60): while the
    // game loads, the effect's restore runs once on what is there; then its start on everything, twice more a second later
    void travel(bool wait = true)
    {
        const bool hadRings = !ring.empty();
        const std::vector<int> on = effects;
        const auto last = [&] { for (size_t i = on.size(); i-- > 0;) if (on[i] != kRShield) return on[i]; return -1; }();
        ring.clear();
        newMap();
        dress(true);
        if (last >= 0) bodyBack();
        rebuild();
        if (hadRings) rings();
        weapons();
        if (last >= 0) {
            cast(last, true, false);
            if (wait) frames(30);
            cast(last, false, true);
            if (wait) frames(30);
            gap = on.size() > 1;
            apply(bpc);
            apply(bpc);
        }
    }
    void newGame()  // from the menu in the same process: the same character object, everything on it new
    {
        const bool on = !effects.empty();
        gap = false;
        effects.clear();
        showList();
        if (on) {  // (the effect's restore runs as the player leaves)
            weaponsBack();
            bodyBack();
        }
        ring.clear();
        newMap();
        dress(false);
        weapons();
        for (RPiece& p : p1) ownMids(p);
        for (int i = 0; i < 2; ++i)
            for (RPiece& p : p1) renew(p);
    }
    void rings()
    {
        for (int k = 0; k < 2; ++k) {
            uint8_t* const a = make(kRActor, cItem[6], level, L"Ring_C", ++gen);
            ring.push_back(newMesh(a, L"StaticMesh", 30, {mic[11]}, body[0], true));
        }
    }
    void noRings()
    {
        for (uint8_t* m : ring) {
            destroy(m);
            destroy(Ptr(m, kObjOuter));
        }
        ring.clear();
    }

    // ---- the stock blueprint ----
    void set(Kind k, const RBpc& b, uint8_t* mesh, int32_t idx, uint8_t* mat)
    {
        uint8_t loc[0x80] = {}, frame[0x40] = {};
        memcpy(loc + (k == kApply ? 0x10 : 0x20), &idx, 4);
        put(loc, k == kApply ? 0x18 : 0x28, mat);
        put(frame, kFrameNode, k == kApply ? fnApply : fnRemove);
        put(frame, kFrameObject, b.obj);
        put(frame, kFrameCode, k == kApply ? codeApply : codeRemove);
        put(frame, kFrameLocals, loc);
        (raw ? &RExec : &ExecHook)(mesh, frame, nullptr);
    }
    void bit(int k, const RBpc& b, uint8_t* node, uint8_t* mesh, const uint8_t* code, bool v)
    {
        uint8_t loc[0x80] = {}, frame[0x40] = {};
        loc[0x40] = loc[0x41] = loc[0x60] = v ? 1 : 0;
        put(frame, kFrameNode, node);
        put(frame, kFrameObject, b.obj);
        put(frame, kFrameCode, code);
        put(frame, kFrameLocals, loc);
        (raw ? g.bitOrig[k] : kBitHook[k])(mesh, frame, nullptr);
    }
    bool isStatic(const uint8_t* m) const { return rt0[static_cast<size_t>(at(m))] != 2; }
    void start(RBpc& b, int f, const std::vector<uint8_t*>& meshes)
    {
        if (b.form != f || b.data.empty()) {
            b.key.clear();
            b.data.clear();
            b.prim.clear();
        }
        b.form = f;
        put(b.obj, 0x188, formObj[f]);
        b.obj[0x181] = 1;
        std::vector<uint8_t*> have;
        for (const auto& p : b.prim) have.push_back(p.first);
        for (uint8_t* m : meshes) {
            const size_t mi = static_cast<size_t>(at(m));
            const std::pair<const uint8_t*, int> key{Ptr(Ptr(m, kObjOuter), kObjClass), asset[mi]};
            int d = -1;
            for (const auto& k : b.key)
                if (k.first == key) d = k.second;
            if (isStatic(m)) bit(kRt, b, fnUber, m, codeRt, false);
            bit(kCd, b, fnCreate, m, codeTrue, true);
            bit(kDither, b, fnCreate, m, codeTrue, true);
            if (d < 0) {  // the list of this name: the flags are set before they are saved
                d = static_cast<int>(b.data.size());
                b.key.emplace_back(key, d);
                RData x;
                x.di = (m[0x102] & 1) != 0;
                x.cd = (m[0x101] & 0x40) != 0;
                for (size_t k = 0; k < slots[mi]; ++k) {
                    x.saved.push_back(shows(m, k));
                    x.fx.push_back(newMid(transient, fxParent, f));
                }
                b.data.push_back(std::move(x));
            }
            bool in = false;
            for (const uint8_t* h : have) in |= h == m;
            if (!in) b.prim.emplace_back(m, d);
        }
        b.obj[0x181] = 0;
    }
    void apply(RBpc& b)
    {
        b.obj[0x180] = 1;
        for (size_t i = 0; i < b.prim.size(); ++i) {
            uint8_t* const m = b.prim[i].first;
            if (dead(m)) continue;
            const RData& d = b.data[static_cast<size_t>(b.prim[i].second)];
            for (size_t k = 0; k < d.fx.size(); ++k) set(kApply, b, m, static_cast<int32_t>(k), d.fx[k]);
        }
        b.obj[0x180] = 0;
    }
    void restore(RBpc& b)
    {
        for (size_t i = 0; i < b.prim.size(); ++i) {
            uint8_t* const m = b.prim[i].first;
            if (dead(m)) continue;
            const RData& d = b.data[static_cast<size_t>(b.prim[i].second)];
            if (isStatic(m)) bit(kRt, b, fnRemove, m, codeRt, true);
            bit(kDither, b, fnRemove, m, codeDither, d.di);
            bit(kCd, b, fnRemove, m, codeDepth, d.cd);
            for (size_t k = 0; k < d.saved.size(); ++k) set(kRemove, b, m, static_cast<int32_t>(k), d.saved[k]);
        }
    }
    std::vector<uint8_t*> bodyMeshes() const
    {
        std::vector<uint8_t*> r = ring;
        r.insert(r.end(), body.begin(), body.end());
        for (int turn = 0; turn < 2; ++turn)
            for (const RPiece& p : (turn == 0) == opt.firstPerson ? p1 : p3) r.insert(r.end(), p.mesh.begin(), p.mesh.end());
        return r;
    }
    // an effect starts on bow and quiver first, then on the body
    void cast(int f, bool onBody = true, bool onWeapons = true)
    {
        bool in = false;
        for (int e : effects) in |= e == f;
        if (!in) effects.push_back(f);
        showList();
        if (onWeapons) {
            start(bow, f, {weapon[0]});
            apply(bow);
            start(quiver, f, std::vector<uint8_t*>(weapon.begin() + 1, weapon.end()));
            apply(quiver);
        }
        if (onBody) {
            start(bpc, f, bodyMeshes());
            apply(bpc);
        }
    }
    void ends(int f)
    {
        for (size_t i = 0; i < effects.size(); ++i)
            if (effects[i] == f) effects.erase(effects.begin() + static_cast<std::ptrdiff_t>(i--));
        showList();
    }
    void weaponsBack() { fade(true); restore(bow); restore(quiver); fade(false); }
    void bodyBack() { fade(true); restore(bpc); fade(false); }
    void fade(bool on) { bpc.obj[0x180] = bow.obj[0x180] = quiver.obj[0x180] = on ? 1 : 0; }
    // everything off: the game makes the first-person clothing anew first, then come the restores
    void off(bool make1 = true, bool weapons = true)
    {
        effects.clear();
        showList();
        if (make1) rebuild();
        noRings();
        if (weapons) weaponsBack();
        bodyBack();
    }
    void frames(int n)
    {
        for (int i = 0; i < n; ++i) {
            g_tIdleMs += 17;
            playerTick();
            SwitchLookRestoreFrameEnd();
        }
    }
    void collect()
    {
        PreGcHook();
        const auto drop = [&](uint8_t*& m) { if (m && dead(m)) m = nullptr; };  // (a reference to something destroyed is emptied)
        for (int i = 0; i < kRObjs; ++i)
            if (kind[static_cast<size_t>(i)] == kRMesh)
                for (uint8_t*& m : slot[static_cast<size_t>(i)].m) drop(m);
        for (auto& c : carried)
            for (uint8_t*& m : c.first.m) drop(m);
        for (RBpc* b : {&bpc, &bow, &quiver, &other.bpc, &other.bow, &other.quiver})
            for (RData& d : b->data)
                for (uint8_t*& m : d.saved) drop(m);
        std::vector<uint8_t> seen(kRObjs);
        std::vector<const uint8_t*> todo;
        const auto reach = [&](const uint8_t* p) {
            if (!p || seen[static_cast<size_t>(at(p))]) return;
            seen[static_cast<size_t>(at(p))] = 1;
            todo.push_back(p);
        };
        for (int i = 0; i < kRObjs; ++i) {
            const uint8_t* const p = obj[static_cast<size_t>(i)].b;
            const uint8_t k = kind[static_cast<size_t>(i)];
            if (k == kRFree) continue;
            if (k == kRFixed || (flagsOf(p) & kItemRootSet) || (k != kRMid && !dead(p))) reach(p);
        }
        for (const RBpc* b : {&bpc, &bow, &quiver, &other.bpc, &other.bow, &other.quiver})
            for (const RData& d : b->data) {
                for (const uint8_t* m : d.saved) reach(m);
                for (const uint8_t* m : d.fx) reach(m);
            }
        for (const auto& c : carried)
            for (const uint8_t* m : c.first.m) reach(m);
        while (!todo.empty()) {
            const uint8_t* const p = todo.back();
            todo.pop_back();
            const size_t i = static_cast<size_t>(at(p));
            if (kind[i] != kRFixed) reach(Ptr(p, kObjOuter));
            for (size_t k = 0; k < slots[i]; ++k) reach(slot[i][k]);
        }
        for (RBpc* b : {&bpc, &bow, &quiver, &other.bpc, &other.bow, &other.quiver})  // (references to destroyed objects are emptied)
            for (size_t i = 0; i < b->prim.size(); ++i)
                if (dead(b->prim[i].first)) b->prim.erase(b->prim.begin() + static_cast<std::ptrdiff_t>(i--));
        for (int i = 0; i < kRObjs; ++i)
            if (kind[static_cast<size_t>(i)] != kRFree && !seen[static_cast<size_t>(i)]) release(i);
        for (RPiece& p : p1)  // (a first-person instance nothing held: its file, until the next tick makes a new one)
            for (size_t i = 0; maps && i < p.mesh.size(); ++i)
                for (size_t k = 0; k < p.own[i].size(); ++k)
                    if (!seen[static_cast<size_t>(at(p.own[i][k]))]) p.own[i][k] = asIs[static_cast<size_t>(at(p.mesh[i]))][k];
    }

    const uint8_t* madeFrom(const uint8_t* m) const { return Ptr(m, kObjClass) == cMid ? Ptr(m, 0x130) : nullptr; }

    // ---- what is to be seen (a map change empties the saved list's references to own instances: the slot then shows its mesh
    // asset's file, and in first person the next tick's instance of it) ----
    void look(RSeen* s, const uint8_t* m, const std::vector<uint8_t*>& own, bool isWeapon) const
    {
        const size_t i = static_cast<size_t>(at(m));
        for (size_t k = 0; k < own.size(); ++k) {
            const uint8_t* const x = shows(m, k);
            const int f = x && kind[static_cast<size_t>(at(x))] == kRMid ? form[static_cast<size_t>(at(x))] : -1;
            if (f >= 0) {
                ++s->shown;
                ++s->effect[f];
                if (isWeapon) ++s->weapon[f];
            } else if (x != own[k] && !(maps && x && (x == asIs[i][k] || madeFrom(x) == asIs[i][k]))) {
                ++s->other;
            }
        }
        const bool cd = (m[0x101] & 0x40) != 0, di = (m[0x102] & 1) != 0, rt = rt0[i] == 1 && !(m[0x100] & 1);
        s->depth += cd;
        s->dither += di;
        s->rt += rt;
        s->flags += cd + di + rt;
    }
    RSeen seen() const
    {
        RSeen s;
        for (const auto& o : owns) {
            bool isWeapon = false;
            for (const uint8_t* w : weapon) isWeapon |= w == o.first;
            look(&s, o.first, o.second, isWeapon);
        }
        for (const std::vector<RPiece>* v : {&p1, &p3})
            for (const RPiece& p : *v)
                for (size_t i = 0; i < p.mesh.size(); ++i) look(&s, p.mesh[i], p.own[i], false);
        return s;
    }
    std::vector<int> picture() const  // every slot and flag as it is
    {
        std::vector<int> r;
        for (int i = 0; i < kRObjs; ++i) {
            const size_t k = static_cast<size_t>(i);
            if (kind[k] != kRMesh || dead(obj[k].b)) continue;
            for (size_t n = 0; n < slots[k]; ++n) r.push_back(at(shows(obj[k].b, n)));
            for (size_t n = 0; n < 3; ++n) r.push_back(obj[k].b[0x100 + n]);
        }
        return r;
    }
    bool plain() const { const RSeen s = seen(); return !s.shown && !s.other && !s.flags; }  // every slot and flag its own
};
Replay* g_r = nullptr;
uint8_t* RGetMaterial(uint8_t* comp, int32_t idx)
{
    return idx >= 0 && idx < kRSlots ? g_r->shows(comp, static_cast<size_t>(idx)) : nullptr;
}
void RSetMaterial(uint8_t* comp, int32_t idx, uint8_t* mat)
{
    if (idx >= 0 && idx < kRSlots) g_r->slot[static_cast<size_t>(g_r->at(comp))][static_cast<size_t>(idx)] = mat;
}
void RExec(uint8_t* context, uint8_t* stack, void*)
{
    const uint8_t* const code = Ptr(stack, kFrameCode);
    uint8_t* const locals = Ptr(stack, kFrameLocals);
    int32_t idx = 0;
    uint8_t* mat = nullptr;
    memcpy(&idx, locals + OffsetOf(Ptr(code, 1)), 4);
    memcpy(&mat, locals + OffsetOf(Ptr(code, 10)), 8);
    RSetMaterial(context, idx, mat);
}
NameId* RFName(NameId* out, const wchar_t* name, int)
{
    *out = g_rMissing && !wcscmp(name, g_rMissing) ? NameId{} : g_r->name(name);
    return out;
}
struct RWorld {  // one made-up world with one character, the module plugged into it
    Replay r;
    explicit RWorld(const ROptions& o = {}) { g_r = &r; r.person(o); r.plug(); }
    ~RWorld() { g_r = nullptr; }
};

// the run's order of events; what is to be seen after each step
constexpr int kRStages = 11;
int ReplayRun(Replay& r, RStage* st)
{
    int n = 0;
    const auto mark = [&](const char* what) { st[n++] = RStage{what, g.count, g.rooted, r.seen()}; };
    const auto sweep = [&](int k) { r.frames(16 * k); };
    r.rings();
    r.rebuild();
    r.cast(kRChameleon);
    mark("ring on");
    sweep(1);
    r.collect();
    mark("16 frames on");
    sweep(3);
    r.off();
    mark("P ring off");
    sweep(8);
    r.collect();
    r.opt.firstPerson = !r.opt.firstPerson;  // (the second time the third-person copies come first)
    r.rings();
    r.rebuild();
    r.cast(kRChameleon);
    mark("A ring on again");
    sweep(1);
    mark("16 frames on");
    sweep(3);
    r.collect();
    r.opt.firstPerson = !r.opt.firstPerson;
    r.cast(kRInvisibility);
    mark("B Invisibility");
    sweep(8);
    r.collect();
    r.ends(kRInvisibility);
    r.weaponsBack();
    mark("its end, bow/arrows");
    r.cast(kRChameleon, true, false);
    mark("C the body again");
    sweep(8);
    r.collect();
    r.off();
    mark("D ring off");
    sweep(1);
    mark("16 frames later");
    sweep(8);
    r.collect();
    mark("2 s later");
    return n;
}
// 140-153: a whole character through the effects, as the game does it (see "the order of events of a real run" above)
int SwitchLookReplayTest()
{
    int fail = 0;
    auto check = [&](int id, bool ok) { if (!ok && !fail) fail = id; };
    const bool missWas = g_missOn.exchange(false);
    constexpr int kSlots = 58, kHeld = 17;  // the character's slots; the ones whose own material is an instance the game made
    const auto counts = [](std::initializer_list<std::atomic<uint64_t>*> c) {
        std::vector<uint64_t> v;
        for (const auto* a : c) v.push_back(a->load());
        return v;
    };
    // everything on again as before: the effects' instances on every slot, their flags on, the own materials held
    // (`renewed`: the first-person clothing was made anew since: the game gives the first-person body its files back then)
    const auto wears = [&](const Replay& r, int form, bool renewed = false) {
        const RSeen x = r.seen();
        return x.effect[form] == kSlots - (renewed ? 2 : 0) && !x.other && x.depth == 22 && x.dither == 22 && g.rooted == kHeld;
    };
    // (`items`: an item was changed under the effect: its place is let go with the sweeps of the next second)
    const auto done = [&](Replay& r, bool items = false) {
        const bool plain = r.plain();
        if (items) r.frames(120);
        return plain && r.plain() && !g.rooted && !g.anyShown;
    };
    // 140: the run, five times: a new clothing actor at each ring change (the game); under a new name (EquipRefreshOneSpawn
    // off); in its real materials; only new meshes in the living actor; the third-person copies first
    for (int c = 0; c < 5; ++c) {
        ROptions o;
        o.nameNew = c == 1;
        o.carry = c != 2;
        o.actorNew = c != 3;
        o.firstPerson = c != 4;
        const auto w = std::make_unique<RWorld>(o);
        const auto n0 = counts({&g_stillOn, &g_untracked, &g_otherWrite, &g_full, &g_againRemove, &g_waitEnded, &g_idleRestored, &g_stillOnSwept});
        RStage st[kRStages];
        const int n = ReplayRun(w->r, st);
        check(140, n == kRStages);
        for (int i : {0, 1, 3, 4, 7})  // the ring on: every slot Chameleon, all held, also after the sweeps and a collection
            check(140, st[i].seen.effect[kRChameleon] == kSlots && st[i].entries >= 60 && st[i].entries <= 62 && st[i].held == kHeld);
        check(140, st[1].entries == st[0].entries && st[4].entries == st[3].entries);  // (none forgotten in between)
        check(140, st[2].seen.shown == 0 && st[2].seen.other == 0 && st[2].seen.flags == 0 && st[2].held == 0);  // off: its own
        check(140, st[5].seen.effect[kRInvisibility] == kSlots && st[5].held == kHeld);
        // Invisibility's end with the ring on: bow and arrows Chameleon again, with its two flags, still followed and held
        check(141, st[6].seen.weapon[kRChameleon] == 8 && st[6].seen.depth == 22 && st[6].seen.dither == 22 && st[6].held == kHeld);
        check(141, st[7].seen.weapon[kRChameleon] == 8);
        for (int i : {8, 9, 10})  // the ring off: every slot and flag its own, nothing held
            check(140, st[i].seen.shown == 0 && st[i].seen.other == 0 && st[i].seen.flags == 0 && st[i].held == 0 && st[i].entries <= 4);
        const auto n1 = counts({&g_stillOn, &g_untracked, &g_otherWrite, &g_full, &g_againRemove, &g_waitEnded, &g_idleRestored, &g_stillOnSwept});
        check(141, n1[0] == n0[0] + 8);
        check(140, n1[1] == n0[1] && n1[2] == n0[2] && n1[3] == n0[3] && n1[4] == n0[4] + 16);
        check(140, n1[5] == n0[5] && n1[6] == n0[6] && n1[7] == n0[7]);
    }
    // 142: the key off: slot for slot and flag for flag what the game alone does (58 slots kept at the end), nothing
    // remembered, nothing held
    {
        std::vector<int> pic[2];
        for (int c = 0; c < 2; ++c) {
            const auto w = std::make_unique<RWorld>();
            w->r.raw = c == 0;
            g_on.store(false);
            RStage st[kRStages];
            ReplayRun(w->r, st);
            check(142, st[2].seen.other == 9 && st[6].seen.weapon[kRChameleon] == 8 && st[10].seen.shown == kSlots && st[10].seen.depth);
            check(142, g.count == 0 && g.places == 0 && g.rooted == 0 && g.caps == 0);
            pic[c] = w->r.picture();
            g_on.store(true);
        }
        check(142, pic[0] == pic[1] && pic[0].size() > 100);
    }
    const auto on2 = [&](Replay& r) {  // the ring, Invisibility over it
        r.rebuild();
        r.cast(kRChameleon);
        r.cast(kRInvisibility);
    };
    // 143: which effect is still on decides, not that one is
    {
        const auto w = std::make_unique<RWorld>();
        Replay& r = w->r;
        on2(r);  // both end in one frame
        r.off();
        check(143, done(r));
        on2(r);  // the ring goes first: Invisibility stays; at its end the ring's instance is written, its effect gone
        r.ends(kRChameleon);
        r.rebuild();
        r.frames(200);
        r.collect();
        check(143, wears(r, kRInvisibility, true));
        r.off(false);
        check(143, done(r));
        on2(r);  // the ring goes first and bow and arrows are cleaned up at once: the ring's instances are written while only
        r.ends(kRChameleon);  // Invisibility is on: leftovers
        r.weaponsBack();
        check(143, !r.seen().weapon[kRChameleon] && !r.seen().weapon[kRInvisibility]);
        r.off();
        check(143, done(r));
        for (int i = 0; i < 6; ++i) {  // Invisibility again and again over one ring: the ring's instance is not pushed out
            if (!i) on2(r); else r.cast(kRInvisibility);
            r.ends(kRInvisibility);
            r.weaponsBack();
            r.cast(kRChameleon, true, false);
            r.frames(32);
            r.collect();
            check(143, wears(r, kRChameleon));
            r.bow.form = r.quiver.form = -1;  // (their next start takes a new list)
        }
        r.off();
        check(143, done(r));
        r.rebuild();  // the same effect twice, another value: the first one's instances are written and right
        r.cast(kRChameleon);
        r.bow.form = r.quiver.form = r.bpc.form = -1;
        r.cast(kRChameleon);
        r.weaponsBack();
        r.bodyBack();
        check(143, wears(r, kRChameleon));
        r.off();
        check(143, done(r));
        on2(r);  // the body's restore while the ring is on, its clothing made anew in its real materials just before
        r.ends(kRInvisibility);
        r.opt.carry = false;
        r.rebuild();
        r.opt.carry = true;
        r.weaponsBack();
        r.bodyBack();
        r.frames(160);
        check(143, r.seen().effect[kRChameleon] == kSlots && g.rooted == kHeld);
        r.off();
        check(143, done(r));
    }
    // 144: let through, and the ring goes before any other restore (or the list is a step late): the game never takes the
    // look off bow and arrows then; own materials and flags a second later, not while the component fades, not while an
    // effect is on again
    for (int c = 0; c < 3; ++c) {
        const auto w = std::make_unique<RWorld>();
        Replay& r = w->r;
        const uint64_t sw0 = g_stillOnSwept.load();
        const auto left = [&] { const RSeen x = r.seen(); return x.weapon[kRChameleon] == 8 && x.shown == 8 && x.other == 0 && x.dither == 8 && x.depth == 8; };
        on2(r);
        r.ends(kRInvisibility);
        r.weaponsBack();
        r.frames(200);
        if (c == 1) {  // the list still names the ring at its own restore
            r.cast(kRChameleon, true, false);
            r.weaponsBack();
        }
        r.off(true, false);
        if (c == 2) {
            r.fade(true);
            r.frames(200);
            check(144, left());
            r.fade(false);
        }
        r.frames(48);
        check(144, left());
        r.effects = {kRChameleon};
        r.showList();
        r.frames(100);
        check(144, left());
        r.effects = {kRShield};  // (an effect that does not switch materials)
        r.showList();
        r.frames(48);
        check(144, left());
        r.collect();
        r.frames(48);
        check(144, done(r) && g_stillOnSwept.load() == sw0 + 8);
        on2(r);
        r.off();
        check(144, done(r));
    }
    // 145: nobody wears the bow, its effect unknown, gone, or another object at its address, the names of all this not found:
    // its own material at once, as before; and without the child actor component's name a piece is its mesh again
    for (int c = 0; c < 8; ++c) {
        const wchar_t* const missing[] = {L"form", L"AttachParent", L"StatusEffectsList", L"ParentComponent", L"/Engine/Transient"};
        g_rMissing = c < 5 ? missing[c] : nullptr;
        const auto w = std::make_unique<RWorld>();
        Replay& r = w->r;
        on2(r);
        if (c == 5) Replay::put(r.weapon[0], 0x110, nullptr);
        if (c == 6) r.destroy(r.formObj[kRChameleon]);
        if (c == 7) r.setName(r.formObj[kRChameleon], r.name(L"Default__Something_C"));
        r.ends(kRInvisibility);
        r.weaponsBack();
        const RSeen x = r.seen();
        check(145, x.weapon[kRChameleon] == (c == 5 ? 7 : c < 3 || c > 5 ? 0 : 8) && x.other == 0);
        if (c != 6 && c != 7) r.cast(kRChameleon, true, false);
        r.off();
        const RSeen y = r.seen();
        r.frames(16);  // (their old meshes' holds go with the next sweep)
        if (c == 3) {
            check(145, y.other == 0 && y.shown <= 8 && !g.rooted);  // (the first-person pieces only)
        } else {
            check(145, y.shown == 0 && y.other == 0 && y.flags == 0 && !g.rooted);
        }
        g_rMissing = nullptr;
    }
    // 146: another item under the effect; back again; the piece in new materials of its own; the same slots restored twice;
    // changes of view; a new game in the same process
    {
        const auto w = std::make_unique<RWorld>();
        Replay& r = w->r;
        for (int piece = 0; piece < 2; ++piece) {
            r.rebuild();
            r.cast(kRChameleon);
            r.item(piece);  // not switched yet: it shows its own
            r.frames(100);
            r.collect();
            r.off();
            check(146, done(r));
            r.rebuild();
            r.cast(kRChameleon);
            r.item(piece);  // back to the first one
            r.cast(kRInvisibility);
            r.frames(100);
            r.collect();
            r.item(piece);
            r.cast(kRChameleon);
            r.frames(100);
            r.collect();
            r.item(piece);
            r.cast(kRInvisibility);
            r.off();
            check(146, done(r, true));
        }
        on2(r);
        for (RPiece& p : r.p1)
            for (size_t i = 0; i < p.own.size(); ++i)
                for (size_t k = 0; k < p.own[i].size(); ++k) p.own[i][k] = r.newMid(p.mesh[i], r.own0);
        r.opt.carry = false;
        r.off();  // (the clothing made anew in them as the ring comes off)
        r.opt.carry = true;
        check(146, r.seen().shown == 0 && r.seen().other == 0 && !g.rooted);
        for (int i = 0; i < 2; ++i) {
            r.cast(kRChameleon);
            r.off();
            r.weaponsBack();
            r.bodyBack();
            check(146, done(r));
        }
        r.rebuild();
        r.cast(kRChameleon);
        for (int i = 0; i < 5; ++i) {
            r.rebuild();
            r.frames(40);
            r.collect();
            check(146, wears(r, kRChameleon, true));
        }
        r.off();
        check(146, done(r));
        for (auto& o : r.owns)
            for (size_t k = 0; k < o.second.size(); ++k) r.slot[static_cast<size_t>(r.at(o.first))][k] = o.second[k] = r.mic[(k + 3) % 16];
        on2(r);
        r.off();
        check(146, r.plain() && !g.rooted);
    }
    // 147: two people in the same armour: each its own places; then the world goes: nothing held, nothing remembered
    {
        const auto w = std::make_unique<RWorld>();
        Replay& r = w->r;
        r.turn();
        r.person(ROptions{});
        on2(r);
        r.turn();
        on2(r);
        r.frames(48);
        r.collect();
        check(147, g.rooted == 2 * kHeld);
        r.off();
        check(147, r.plain() && g.rooted == kHeld);
        r.turn();
        check(147, r.seen().effect[kRInvisibility] == kSlots && r.seen().other == 0);
        r.ends(kRInvisibility);
        r.weaponsBack();
        check(147, r.seen().weapon[kRChameleon] == 8);
        r.off();
        check(147, done(r));
        r.cast(kRChameleon);
        r.destroy(r.world);
        r.collect();
        check(147, g.rooted == 0 && g.places == g.count);
        r.frames(32);
        check(147, g.rooted == 0);
    }
    // 148: the table full of places at rest: the ones that are gone, then the oldest make room; an open one never goes
    {
        const auto w = std::make_unique<RWorld>();
        Replay& r = w->r;
        const auto fill = [&](const uint8_t* by) {
            while (g.places < kMaxEntries) {
                Entry* const e = Insert();
                if (!e) break;
                e->comp = MakeRef(r.body[0]);
                e->by = MakeRef(const_cast<uint8_t*>(by));
                e->slot = 1000 + g.places;
            }
        };
        const uint64_t full0 = g_full.load();
        r.rebuild();
        r.cast(kRChameleon);
        fill(r.bpc.obj);
        check(148, g.places == kMaxEntries && g.count == kSlots);
        r.cast(kRInvisibility);
        r.item(0);
        r.item(1);
        r.cast(kRChameleon);
        r.rings();
        r.cast(kRInvisibility);
        check(148, g.places == kMaxEntries && g_full.load() == full0);
        r.off();
        check(148, done(r, true));
        for (int i = 0; i < g.places; ++i) check(148, Alive(g.e[i].by));
    }
    // 149: 1000 mixed rounds: ring, Invisibility, changes of view, waits, both ends at once, collections, in every variant;
    // whenever nothing is on every slot and flag is its own and nothing is held; while one is on exactly the 17; one effect
    // left over: bow and arrows wear it. Then 700 with changes of item too (the last three: a mesh at an earlier one's address,
    // an item put on again with its former mesh's instances still in the saved list; rare, found in 42 000 rounds). 153: 1400
    // rounds more with map changes and new games in between
    for (int n = 0; n < 31; ++n) {
        const bool maps = n >= 17;
        const int c = n < 14 ? n : n == 14 ? 26 : n == 15 ? 221 : n == 16 ? 418 : n - 17;
        const int id = maps ? 153 : 149;
        const bool items = c % 14 >= 10;
        uint32_t rng = 1000u + static_cast<uint32_t>(c);
        const auto dice = [&](uint32_t n) { rng = rng * 1664525u + 1013904223u; return (rng >> 16) % n; };
        ROptions o;
        o.nameNew = (c & 1) != 0;
        o.carry = c % 5 != 4;
        const auto w = std::make_unique<RWorld>(o);
        Replay& r = w->r;
        int rests = 0, most = 0, least = kMaxRooted, objects = 0;
        bool ok = true;
        for (int round = 0; round < 100 && ok; ++round) {
            r.opt.firstPerson = dice(2) != 0;
            const uint32_t what = dice(maps ? 10 : items ? 8 : 7);
            bool off = false;
            if (what < 4) {  // the ring or Invisibility on, or its end
                const int f = what < 2 ? kRChameleon : kRInvisibility;
                bool mine = false;
                for (int e : r.effects) mine |= e == f;
                if (!mine) {
                    if (f == kRChameleon) r.rebuild();
                    r.cast(f);
                } else {
                    r.ends(f);
                    if (f == kRChameleon) r.rebuild();
                    if (r.effects.empty()) {
                        r.off(false);
                        off = true;
                    } else {  // the other one stays: a restore for the weapons, a new start for the body
                        if (r.bow.form == f) r.weaponsBack();
                        if (r.bpc.form == f) r.cast(r.effects[0], true, false);
                    }
                }
                if (r.effects.size() == 1) ok = r.gap || r.seen().weapon[r.effects[0]] == 8;
            } else if (what == 4) {
                r.rebuild();
            } else if (what == 5) {
                r.frames(dice(2) ? 16 : 80);
            } else if (what == 6) {
                off = !r.effects.empty();
                if (off) r.off();
            } else if (what == 7) {
                r.item(static_cast<int>(dice(2)));
            } else if (what == 8 || dice(3)) {
                r.travel();
            } else {
                r.newGame();
            }
            if (dice(3) == 0 || r.freed.size() < 1200) r.collect();
            if (off && (items || maps)) r.frames(120);
            if (r.effects.empty()) r.gap = false;
            if (r.effects.empty()) ok = ok && r.seen().other == 0 && r.seen().shown == 0 && r.seen().flags == 0 && g.rooted == 0;
            if (!r.effects.empty()) {
                most = g.rooted > most ? g.rooted : most;
                least = g.rooted < least ? g.rooted : least;
            }
            ok = ok && r.seen().other == 0 && !r.leaks;
            rests += off;
            int rooted = 0;
            for (int i = 0; i < g.count; ++i) rooted += g.e[i].rooted;
            ok = ok && rooted == g.rooted;
        }
        check(id, ok && rests >= 5);
        check(id, items || maps ? most <= kHeld + 8 : most == kHeld && least == kHeld);
        r.off();
        r.collect();
        for (int i = 0; i < kRObjs; ++i) objects += r.kind[static_cast<size_t>(i)] != kRFree;
        if (items || maps) r.frames(120);
        check(id, done(r) && objects < 600 && g.places < 300);  // (nothing of ours keeps old clothing in memory)
    }
    // 150: the recorded fast travel (run pr127c, arm trav-60): a ring earlier, with an Invisibility whose switch never came
    // (so the saved list holds the ring's instances), a new game; ring on, 10 s, travel, ring off: every slot its own.
    // f30a6051 left the look on the 8 first-person slots here, as in the game
    for (int c = 0; c < 4; ++c) {
        ROptions o;
        o.nameNew = c == 1;
        o.firstPerson = c != 2;
        const auto w = std::make_unique<RWorld>(o);
        Replay& r = w->r;
        r.rings();
        r.rebuild();
        r.cast(kRChameleon);
        r.frames(200);
        r.start(r.bpc, kRInvisibility, r.bodyMeshes());
        r.cast(kRChameleon, true, false);
        r.off();
        check(150, done(r));
        if (c != 3) r.newGame();
        r.frames(100);
        check(150, done(r) && !r.leaks);
        r.rings();
        r.rebuild();
        r.cast(kRChameleon);
        r.frames(600);
        check(150, wears(r, kRChameleon));
        const auto n0 = counts({&g_untracked, &g_otherWrite, &g_full});
        r.travel();
        check(150, r.seen().effect[kRChameleon] == kSlots && !r.leaks && g.count >= kSlots);
        r.frames(300);
        check(150, r.seen().effect[kRChameleon] == kSlots && r.seen().other == 0);
        r.off();
        check(150, r.seen().shown == 0);
        check(150, r.plain());
        r.frames(300);
        r.collect();
        check(150, done(r) && n0 == counts({&g_untracked, &g_otherWrite, &g_full}));
        on2(r);  // and once more in the new world: held again as before
        r.frames(100);
        check(150, wears(r, kRInvisibility));
        r.off();
        check(150, done(r));
    }
    // 151: the rest of the family: doors in and out with the effect on, the ring off at once or later, Invisibility over it and
    // its end in the other world, the effect gone while the game loads, a map change with nothing on, an item changed before or
    // after it (and back), a new game or a load with the effect on
    for (int c = 0; c < 2; ++c) {
        ROptions o;
        o.nameNew = c == 1;
        const auto w = std::make_unique<RWorld>(o);
        Replay& r = w->r;
        const auto off = [&] { r.off(); r.frames(100); r.collect(); check(151, done(r, true) && !r.leaks); };
        const auto wearsAll = [&](int f) { const RSeen x = r.seen(); return x.effect[f] == kSlots && x.other == 0 && x.weapon[f] == 8; };
        for (int k = 0; k < 4; ++k) {  // in and out, both effects
            r.rebuild();
            r.cast(kRChameleon);
            if (k & 1) r.cast(kRInvisibility);
            r.frames(k < 2 ? 100 : 0);
            r.travel();
            check(151, wearsAll(k & 1 ? kRInvisibility : kRChameleon));
            r.travel();
            r.frames(100);
            check(151, wearsAll(k & 1 ? kRInvisibility : kRChameleon));
            if (k == 3) {
                r.ends(kRInvisibility);
                r.weaponsBack();
                r.cast(kRChameleon, true, false);
                r.frames(100);
                check(151, r.seen().effect[kRChameleon] == kSlots - 8 && r.seen().other == 0);  // (bow and quiver, new in this
                // world, never wore the ring's: they show plainly, the game's own gap)
            }
            off();
        }
        r.rebuild();  // the ring off at once in the new world, before any sweep of ours, its saved list holding Invisibility's
        r.cast(kRChameleon);
        r.cast(kRInvisibility);
        r.cast(kRChameleon);
        r.travel(false);
        r.off();
        check(151, r.plain());
        off();
        r.travel();  // nothing on
        r.frames(100);
        check(151, done(r) && !r.leaks);
        on2(r);
        off();
        for (int k = 0; k < 4; ++k) {  // gloves or shirt changed under the effect, before and after the map change, and back
            r.rebuild();
            r.cast(kRChameleon);
            if (k & 1) r.travel();
            r.item(k / 2);
            r.cast(kRInvisibility);
            r.frames(100);
            r.collect();  // (the first one's own instances are gone: nothing shows them)
            r.travel();
            r.item(k / 2);
            r.cast(kRChameleon);
            r.frames(100);
            r.collect();
            check(151, r.seen().effect[kRChameleon] == kSlots && r.seen().other == 0);
            off();
        }
        r.rebuild();  // a start between the end of the old world and the collection: its holds are let go then
        r.cast(kRChameleon);
        r.cast(kRInvisibility);
        uint8_t* const old = r.world;
        r.newMap(false);
        r.dress(true);
        r.weapons();
        r.cast(kRInvisibility);
        r.off();
        check(151, r.kind[static_cast<size_t>(r.at(old))] != kRFree);
        r.collect();
        check(151, r.kind[static_cast<size_t>(r.at(old))] == kRFree);
        off();
        r.rebuild();  // a shirt put on again under an effect (what it shows is its own then), its instance gone since, and a
        r.cast(kRChameleon);  // restore from the old list once more
        r.cast(kRInvisibility);
        uint8_t* const look = r.shows(r.p1[1].mesh[0], 0);
        r.item(1);
        r.item(1);
        const uint64_t kept0 = g_keptShown.load();
        r.off(false);
        check(151, g_keptShown.load() > kept0 && r.plain());
        uint8_t*& at0 = r.slot[static_cast<size_t>(r.at(r.p1[1].mesh[0]))][0];
        at0 = look;
        r.collect();
        r.bodyBack();
        check(151, at0 != look && r.plain());
        off();
        for (int k = 0; k < 2; ++k) {  // everything new, the effect on again at once (its saved lists from before)
            r.rebuild();
            r.cast(kRChameleon);
            r.cast(kRInvisibility);
            r.newGame();
            r.cast(kRInvisibility);
            if (k) r.cast(kRChameleon);
            r.frames(100);
            check(151, wearsAll(k ? kRChameleon : kRInvisibility));
            off();
        }
    }
    // nothing can be held (no pre-collection hook): the clothing's own instances go at the next collection, in one world too;
    // its files come back at the restore or, without one, with the sweep of S-124. (Head and body: no guess, the game's write)
    for (int c = 0; c < 4; ++c) {
        const auto w = std::make_unique<RWorld>();
        Replay& r = w->r;
        g.preGc = false;
        r.maps = true;  // (own instances go: their files count as well)
        on2(r);
        if (c & 1) r.travel();
        r.collect();
        const uint64_t own0 = g_ownFile.load();
        const auto clothes = [&] {
            RSeen x;
            for (const std::vector<RPiece>* v : {&r.p1, &r.p3})
                for (const RPiece& p : *v)
                    for (size_t i = 0; i < p.mesh.size(); ++i) r.look(&x, p.mesh[i], p.own[i], false);
            return x.shown + x.other + x.flags;
        };
        check(151, !g.rooted && clothes() > 0);
        if (c < 2) {
            r.off();
        } else {
            r.effects.clear();
            r.showList();
            r.frames(200);
        }
        check(151, clothes() == 0 && (c & 1 || g_ownFile.load() == own0 + 8));
        r.frames(100);
        r.collect();
        check(151, clothes() == 0 && !r.leaks);
        g.preGc = true;
    }
    // 152: no file to go back to: gone too, or the one effects' instances are made from. Then the own material is not known and
    // the game's write stays; nothing destroyed is written, nothing of the old world held
    for (int c = 0; c < 2; ++c) {
        const auto w = std::make_unique<RWorld>();
        Replay& r = w->r;
        uint8_t* const file = r.make(kRFixed, r.cMic, nullptr, L"MIC_Other", 1);
        const size_t root = static_cast<size_t>(r.at(r.p1[1].mesh[0]));
        r.slot[root][0] = r.p1[1].own[0][0] = r.newMid(r.p1[1].mesh[0], c ? r.fxParent : file);
        r.start(r.bpc, kRInvisibility, r.bodyMeshes());
        r.rebuild();
        r.cast(kRChameleon);
        r.cast(kRInvisibility);
        r.cast(kRChameleon);
        const uint64_t ow0 = g_otherWrite.load(), own0 = g_ownFile.load();
        if (!c) r.destroy(file);
        r.travel(false);
        check(152, !r.leaks && g_ownFile.load() == own0 + 7);
        r.off();
        const uint8_t* const x = r.shows(r.p1[1].mesh[0], 0);
        check(152, x && !r.dead(x) && x != file && x != r.fxParent && r.seen().shown == 1 && r.seen().other == 0);
        check(152, g_otherWrite.load() == ow0 && !g.rooted);
    }
    g_missOn.store(missWas);
    return fail;
}
}  // namespace

int SwitchLookRestoreTestLogic()
{
    static uint8_t items[kTObjs * kItemSize];
    static uint8_t* chunks[1];
    static uint8_t array[0x40];
    static void* vtable[0x100];
    // fake FFields: {vtable, class, owner, next, name, ..., offset}
    static uint8_t props[8][0x80];
    static uint8_t fieldClasses[2][0x40];  // IntProperty, ObjectProperty
    static uint8_t locals[2][0x100];       // the two functions' frames' locals
    static uint8_t code[3][32];            // bytecode: apply's, remove's, and a call with other arguments
    static uint8_t frame[0x40];
    std::unique_ptr<FakeObj[]> objs(new FakeObj[kTObjs]());
    g_tObjs = objs.get();
    memset(g_tSlots, 0, sizeof g_tSlots);
    memset(items, 0, sizeof items);
    memset(array, 0, sizeof array);
    memset(props, 0, sizeof props);
    memset(fieldClasses, 0, sizeof fieldClasses);
    memset(locals, 0, sizeof locals);
    memset(code, 0, sizeof code);
    chunks[0] = items;
    uint8_t* const chunkTable = reinterpret_cast<uint8_t*>(chunks);
    memcpy(array + kArrayChunks, &chunkTable, 8);
    const int32_t num = kTObjs;
    memcpy(array + kArrayNum, &num, 4);
    auto reg = [&](int i) {
        uint8_t* const p = g_tObjs[i].b;
        const int32_t idx = i, serial = 100 + i;
        memcpy(p + kObjIndex, &idx, 4);
        memcpy(items + kItemSize * i, &p, 8);
        memcpy(items + kItemSize * i + kItemSerial, &serial, 4);
        void** vt = vtable;
        memcpy(p, &vt, 8);
        return p;
    };
    auto setName = [&](uint8_t* p, uint32_t n) {
        const NameId id{n, 0};
        memcpy(p + kObjName, &id, 8);
    };
    auto make = [&](int i, uint8_t* cls, uint8_t* outer = nullptr) {
        uint8_t* const p = reg(i);
        memcpy(p + kObjClass, &cls, 8);
        memcpy(p + kObjOuter, &outer, 8);
        return p;
    };
    auto kill = [&](int i) {  // the object's item marked unreachable
        const int32_t f = 1 << 28;
        memcpy(items + kItemSize * i + kItemFlags, &f, 4);
    };

    // the test leaves the state as it found it (the search's results kept); copies on the heap (~0.5 MB each)
    const std::unique_ptr<State> keep(new State(g));
    const IdleState idleKeep = g_idle;  // S-124's idle sweep (outside State)
    const std::unique_ptr<IdleWatch[]> watchKeep(new IdleWatch[kIdleWatch]);
    for (int i = 0; i < kIdleWatch; ++i) watchKeep[i] = g_watch[i];
    const uint32_t sweepKeep = g_sweepNo;
    const bool wasOn = g_on.load();
    const DWORD wasGt = g_testGt.load();
    State& s = g;
    {
        const std::unique_ptr<State> fresh(new State());
        s = *fresh;
    }
    s.objArray = array;
    s.fname = &TestFName;
    s.getSlot = 0x658;
    s.original = &TestExec;
    vtable[0x658 / 8] = reinterpret_cast<void*>(&TestGetMaterial);

    // names: 61 BPC_StatusEffect_C, 62 Apply All MID Data, 63 Remove Material Switch, 64..67 the locals, 68 IntProperty,
    // 69 ObjectProperty, 70 Other Function
    uint8_t* const clsBpc = reg(0);
    setName(clsBpc, 61);
    uint8_t* const clsChild = make(1, nullptr);  // a child class of the blueprint (its super)
    memcpy(clsChild + kStructSuper, &clsBpc, 8);
    setName(clsChild, 99);
    uint8_t* const clsOther = reg(2);
    setName(clsOther, 98);
    uint8_t* const fnApply = make(3, nullptr, clsBpc);
    setName(fnApply, 62);
    uint8_t* const fnRemove = make(4, nullptr, clsBpc);
    setName(fnRemove, 63);
    uint8_t* const fnOther = make(5, nullptr, clsBpc);
    setName(fnOther, 70);
    // FFieldClasses and the locals: apply {idx +0x10 "…_1", mat +0x18 "…_1", decoy idx +0x30 "Temp_int_Array_Index_Variable"},
    // remove {idx +0x20, mat +0x28}
    const NameId nInt{68, 0}, nObj{69, 0};
    memcpy(fieldClasses[0], &nInt, 8);
    memcpy(fieldClasses[1], &nObj, 8);
    auto prop = [&](int k, uint32_t name, int cls, int32_t off, uint8_t* next) {
        uint8_t* const p = props[k];
        uint8_t* const fc = fieldClasses[cls];
        memcpy(p + kFieldClass, &fc, 8);
        memcpy(p + kFieldNext, &next, 8);
        const NameId n{name, 0};
        memcpy(p + kFieldName, &n, 8);
        memcpy(p + kPropOffset, &off, 4);
        return p;
    };
    uint8_t* const aMat = prop(1, 65, 1, 0x18, nullptr);
    uint8_t* const aIdx = prop(0, 64, 0, 0x10, aMat);
    uint8_t* const aDecoy = prop(2, 66, 0, 0x30, aIdx);
    memcpy(fnApply + kStructProps, &aDecoy, 8);
    uint8_t* const rMat = prop(4, 67, 1, 0x28, nullptr);
    uint8_t* const rIdx = prop(3, 66, 0, 0x20, rMat);
    memcpy(fnRemove + kStructProps, &rIdx, 8);
    auto bytecode = [&](uint8_t* c, const uint8_t* p1, const uint8_t* p2) {
        c[0] = kExLocal;
        memcpy(c + 1, &p1, 8);
        c[9] = kExLocal;
        memcpy(c + 10, &p2, 8);
        c[18] = kExEndParms;
    };
    bytecode(code[0], aIdx, aMat);
    bytecode(code[1], rIdx, rMat);
    code[2][0] = 0x01;  // EX_InstanceVariable: not the locals
    memcpy(code[2] + 1, &aIdx, 8);
    code[2][9] = kExLocal;
    memcpy(code[2] + 10, &aMat, 8);
    code[2][18] = kExEndParms;

    // actors' components and materials
    uint8_t* const fxP = make(6, clsChild);   // the player's status-effect component (a child class)
    uint8_t* const fxH = make(7, clsBpc);     // a horse's
    uint8_t* const otherBp = make(8, clsOther);
    uint8_t* const body = make(9, clsOther);  // meshes (class does not matter)
    uint8_t* const head = make(10, clsOther);
    uint8_t* const ring = make(11, clsOther);
    uint8_t* const O1 = make(12, clsOther);   // the meshes' own materials
    uint8_t* const O2 = make(13, clsOther);
    uint8_t* const O3 = make(14, clsOther);
    uint8_t* const C1 = make(15, clsOther);   // Chameleon's instances
    uint8_t* const C2 = make(16, clsOther);
    uint8_t* const I1 = make(17, clsOther);   // Invisibility's
    uint8_t* const X = make(18, clsOther);    // a material something else sets
    uint8_t* const H1 = make(19, clsOther);   // the horse's instance
    uint8_t* const C3 = make(20, clsOther);
    uint8_t* const I2 = make(21, clsOther);
    uint8_t* const C4 = make(22, clsOther);
    g_tSlots[9][0] = O1;
    g_tSlots[9][1] = O2;
    g_tSlots[10][0] = O3;
    g_tSlots[11][0] = O1;

    auto call = [&](Kind kind, uint8_t* fx, uint8_t* comp, int32_t idx, uint8_t* mat, const uint8_t* c = nullptr) {
        uint8_t* const loc = locals[kind == kApply ? 0 : 1];
        const uint32_t io = kind == kApply ? 0x10 : 0x20, mo = kind == kApply ? 0x18 : 0x28;
        memcpy(loc + io, &idx, 4);
        memcpy(loc + mo, &mat, 8);
        uint8_t* const node = kind == kApply ? fnApply : kind == kRemove ? fnRemove : fnOther;
        const uint8_t* const cd = c ? c : code[kind == kRemove ? 1 : 0];
        memset(frame, 0, sizeof frame);
        memcpy(frame + kFrameNode, &node, 8);
        memcpy(frame + kFrameObject, &fx, 8);
        memcpy(frame + kFrameCode, &cd, 8);
        memcpy(frame + kFrameLocals, &loc, 8);
        ExecHook(comp, frame, nullptr);
    };
    auto slot = [&](int comp, int idx) { return g_tSlots[comp][idx]; };
    auto apply2 = [&](uint8_t* fx, uint8_t* m0, uint8_t* m1) { call(kApply, fx, body, 0, m0); call(kApply, fx, body, 1, m1); };
    auto remove2 = [&](uint8_t* fx, uint8_t* r0, uint8_t* r1) { call(kRemove, fx, body, 0, r0); call(kRemove, fx, body, 1, r1); };

    int fail = 0;
    auto check = [&](int id, bool ok) { if (!ok && !fail) fail = id; };
    g_testGt.store(GetCurrentThreadId());
    g_on.store(true);

    // 1-3: one clean effect: apply then restore with the snapshot (O1, O2): written as is, nothing corrected
    apply2(fxP, C1, C1);
    check(1, slot(9, 0) == C1 && slot(9, 1) == C1 && s.count == 2);
    remove2(fxP, O1, O2);
    check(2, slot(9, 0) == O1 && slot(9, 1) == O2 && s.count == 0);
    check(3, g_corrected.load() == 0 && g_normal.load() == 2);
    // 4-6: the report: Chameleon, then Invisibility over it (its snapshot = C1), then Chameleon again over Invisibility
    // (snapshot I1); the last restore writes I1 back: the originals instead
    apply2(fxP, C1, C1);
    apply2(fxP, I1, I1);
    check(4, s.count == 2 && s.e[0].n == 2 && s.e[0].orig.p == O1);
    apply2(fxP, C2, C2);
    remove2(fxP, I1, I1);
    check(5, slot(9, 0) == O1 && slot(9, 1) == O2 && s.count == 0);
    check(6, g_corrected.load() == 2);
    // 7: the fade-out restore ran between (snapshot C1 written back as Invisibility ends), then a new Chameleon start: the
    // first restore is corrected (O), the new start remembers O, its own restore is normal
    apply2(fxP, C1, C1);
    apply2(fxP, I1, I1);
    remove2(fxP, C1, C1);
    apply2(fxP, C2, C2);
    remove2(fxP, O1, O2);
    check(7, slot(9, 0) == O1 && slot(9, 1) == O2 && g_corrected.load() == 4 && s.count == 0);
    // 8: a re-cast of the same spell (refresh: the same instances again): one entry each, normal restore
    apply2(fxP, C1, C1);
    const int noted8 = s.e[0].n;
    apply2(fxP, C1, C1);
    check(8, s.count == 2 && s.e[0].n == noted8 && s.e[0].placed[noted8 - 1].p == C1);
    remove2(fxP, O1, O2);
    check(9, slot(9, 0) == O1 && g_corrected.load() == 4 && s.count == 0);
    // 10: something else changed the slot during the effect, then a restore with the old snapshot: as the game does it
    apply2(fxP, C1, C1);
    g_tSlots[9][0] = X;
    remove2(fxP, O1, O2);
    check(10, slot(9, 0) == O1 && g_corrected.load() == 4 && s.count == 0);
    // 11: something else set X, then a new switch (cur X not one of ours): X is the original; a restore of X is normal
    g_tSlots[9][0] = X;
    apply2(fxP, C1, C1);
    check(11, s.count == 2 && s.e[0].orig.p == X);
    remove2(fxP, X, O2);
    check(12, slot(9, 0) == X && g_corrected.load() == 4);
    g_tSlots[9][0] = O1;
    // 13: a restore writes some other material (not ours, not the original): left as it is
    apply2(fxP, C1, C1);
    remove2(fxP, X, O2);
    check(13, slot(9, 0) == X && g_corrected.load() == 4 && g_otherWrite.load() >= 1 && s.count == 0);
    g_tSlots[9][0] = O1;
    // 14: another component's instance is never written over: the horse switched the mesh first, the player's apply and
    // restore are left to the game (the horse's entry stays), the horse's own overlap is corrected
    call(kApply, fxH, ring, 0, H1);
    call(kApply, fxP, ring, 0, C1);
    check(14, s.count == 1 && s.e[0].by.p == fxH && slot(11, 0) == C1);
    call(kRemove, fxP, ring, 0, H1);
    check(15, slot(11, 0) == H1 && s.count == 1 && g_corrected.load() == 4);
    call(kRemove, fxH, ring, 0, C1);  // the horse's restore would write the player's instance: not the horse's own, as is
    check(16, slot(11, 0) == C1 && s.count == 0);
    g_tSlots[11][0] = O1;
    // 17: the original gone (unreachable) before the restore: nothing substituted
    g_tSlots[10][0] = O3;
    call(kApply, fxP, head, 0, C1);
    call(kApply, fxP, head, 0, I1);
    kill(14);
    call(kRemove, fxP, head, 0, C1);
    check(17, slot(10, 0) == C1 && g_corrected.load() == 4 && s.count == 0);
    memset(items + kItemSize * 14 + kItemFlags, 0, 4);
    g_tSlots[10][0] = O3;
    // 18: an instance gone and its address reused by a new object (serial changed): not ours any more
    call(kApply, fxP, head, 0, C3);
    call(kApply, fxP, head, 0, I2);
    const int32_t newSerial = 777;
    memcpy(items + kItemSize * 20 + kItemSerial, &newSerial, 4);
    call(kRemove, fxP, head, 0, C3);
    check(18, slot(10, 0) == C3 && g_corrected.load() == 4);
    g_tSlots[10][0] = O3;
    // 19: the apply's slot shows a status-effect instance with no entry (key switched on mid-effect, entry of another
    // slot): not followed, nor anything written for it; with the slot's own material still remembered: followed
    s.count = s.places = 0;
    call(kApply, fxP, head, 0, C4);
    g_tSlots[9][0] = C4;
    call(kApply, fxP, body, 0, I1);
    check(19, Find(body, 0) == nullptr && g_untracked.load() >= 1);
    call(kRemove, fxP, head, 0, O3);
    call(kRemove, fxP, body, 0, O1);
    check(20, s.count == 0 && slot(9, 0) == O1);
    call(kApply, fxP, body, 0, I1);
    call(kRemove, fxP, body, 0, O1);
    call(kApply, fxP, head, 0, C4);
    g_tSlots[9][0] = C4;
    call(kApply, fxP, body, 0, I1);
    check(19, Find(body, 0) != nullptr && Find(body, 0)->orig.p == O1);
    call(kRemove, fxP, body, 0, C4);
    call(kRemove, fxP, head, 0, O3);
    check(20, s.count == 0 && slot(9, 0) == O1 && slot(10, 0) == O3);
    g_corrected.store(4);
    // 21: other callers: another blueprint, another function of the blueprint, the call with other arguments: not looked at
    const uint64_t applies = g_applies.load();
    call(kApply, otherBp, body, 0, C1);
    call(kNone, fxP, body, 0, C1);
    call(kApply, fxP, body, 0, C1, code[2]);
    check(21, g_applies.load() == applies && s.count == 0 && g_shape.load() == 1);
    g_tSlots[9][0] = O1;
    // 22: off: the hook passes through (nothing remembered); on again: what was remembered before is forgotten
    apply2(fxP, C1, C1);
    SetSwitchLookRestoreFix(false);
    g_on.store(false);
    g_gen.fetch_add(1);
    apply2(fxP, I1, I1);
    remove2(fxP, C1, C1);
    check(22, slot(9, 0) == C1 && g_corrected.load() == 4);
    g_on.store(true);
    {
        const bool restSeen = s.places > s.count;  // before: restored places remembered
        call(kApply, otherBp, body, 0, C1);  // the first call after the switch-on forgets them too
        check(22, restSeen && s.places == 0);
    }
    remove2(fxP, C1, C1);
    check(23, slot(9, 0) == C1 && s.count == 0 && g_corrected.load() == 4);
    g_tSlots[9][0] = O1;
    g_tSlots[9][1] = O2;
    // 24: off the game thread: passes through
    {
        uint8_t* args[2] = {body, frame};
        call(kApply, fxP, body, 0, C1);  // sets up frame for the apply, entry made on this thread
        const int before = s.count;
        uint8_t* const i1 = I1;
        memcpy(locals[0] + 0x18, &i1, 8);
        HANDLE t = CreateThread(nullptr, 0, &TestOffThread, args, 0, nullptr);
        if (t) {
            WaitForSingleObject(t, 5000);
            CloseHandle(t);
        }
        check(24, slot(9, 0) == I1 && s.count == before && s.e[0].n == 1);
        call(kRemove, fxP, body, 0, O1);
        check(25, s.count == 0);
    }
    // 26: the table full: not followed (the game's restore as is), counted once
    {
        g_tSlots[9][0] = O1;
        s.count = s.places = kMaxEntries;
        for (int i = 0; i < kMaxEntries; ++i) {
            s.e[i] = Entry{};
            s.e[i].comp = MakeRef(head);
            s.e[i].slot = 100 + i % 100;
            s.e[i].by = MakeRef(fxP);
        }
        call(kApply, fxP, body, 0, C1);
        check(26, g_full.load() == 1 && Find(body, 0) == nullptr);
        // a sweep frees the entries of a gone component
        kill(10);
        g_tSlots[9][0] = O1;
        call(kApply, fxP, body, 0, C1);
        check(27, s.count == 1 && Find(body, 0) != nullptr);
        memset(items + kItemSize * 10 + kItemFlags, 0, 4);
        s.count = s.places = 0;
    }
    // 28, 45-48: the order at start-up, with no reset by hand: the blueprint class's name is not there yet (nothing looked
    // at); then the name exists before the class is loaded (a cooked export path) while its functions' names do not, and a
    // script SetMaterial of another blueprint runs: the rest is not even looked up; a status-effect component's call while a
    // name is still missing: nothing done, and nothing kept: once the names exist, its next call is followed
    {
        s.bpcName = NameId{};
        s.namesOk = false;
        s.namesLogged = false;
        s.fn[1] = Fn{};
        s.fn[2] = Fn{};
        s.count = s.places = 0;
        g_tSlots[9][0] = O1;
        g_tMissing = L"BPC_StatusEffect_C";
        const uint64_t a00 = g_applies.load();
        call(kApply, fxP, body, 0, C1);
        check(28, g_applies.load() == a00 && !s.bpcName.valid() && s.count == 0);
        g_tMissing = L"Apply All MID Data";
        call(kApply, otherBp, body, 0, C1);
        check(45, s.bpcName.valid() && !s.namesOk && !s.namesLogged && g_applies.load() == a00);
        g_tSlots[9][0] = O1;
        call(kApply, fxP, body, 0, C1);
        check(46, g_applies.load() == a00 && !s.namesOk && s.namesLogged && s.count == 0);
        g_tMissing = L"CallFunc_Array_Get_Item_1";
        g_tSlots[9][0] = O1;
        call(kApply, fxP, body, 0, C1);
        check(47, g_applies.load() == a00 && !s.namesOk && s.count == 0);
        g_tMissing = nullptr;
        g_tSlots[9][0] = O1;
        call(kApply, fxP, body, 0, C1);
        check(48, g_applies.load() == a00 + 1 && s.namesOk && Find(body, 0) != nullptr && s.e[0].orig.p == O1);
        call(kRemove, fxP, body, 0, O1);
        check(48, slot(9, 0) == O1 && s.count == 0);
        g_tSlots[9][0] = O1;
        const uint64_t a0 = g_applies.load();
        // 29: a local of another property class: that function left alone
        s.fn[1] = Fn{};
        uint8_t* const fcObj = fieldClasses[1];
        memcpy(props[0] + kFieldClass, &fcObj, 8);
        call(kApply, fxP, body, 0, C1);
        check(29, g_applies.load() == a0 && s.fn[1].bad);
        uint8_t* const fcInt = fieldClasses[0];
        memcpy(props[0] + kFieldClass, &fcInt, 8);
        s.fn[1] = Fn{};
        call(kApply, fxP, body, 0, C1);
        check(30, g_applies.load() == a0 + 1 && s.fn[1].idxOff == 0x10 && s.fn[1].matOff == 0x18 && s.fn[2].bad == false);
    }
    // 32-35: one saved list for two meshes of one name: the second mesh's restore writes the first one's original; its own
    // instead (either order); a slot whose original was taken anew mid-effect is left as the game does it
    {
        s.count = s.places = 0;
        g_tSlots[9][0] = O1;
        g_tSlots[10][0] = O3;
        call(kApply, fxP, body, 0, C1);
        call(kApply, fxP, head, 0, C1);
        call(kRemove, fxP, body, 0, O1);
        call(kRemove, fxP, head, 0, O1);
        check(32, slot(9, 0) == O1 && slot(10, 0) == O3 && g_aliased.load() == 1 && s.count == 0);
        call(kApply, fxP, body, 0, C2);
        call(kApply, fxP, head, 0, C2);
        call(kRemove, fxP, head, 0, O1);
        call(kRemove, fxP, body, 0, O1);
        check(33, slot(9, 0) == O1 && slot(10, 0) == O3 && g_aliased.load() == 2 && s.count == 0);
        // the overlap on both meshes: their own originals
        call(kApply, fxP, body, 0, C1);
        call(kApply, fxP, head, 0, C1);
        call(kApply, fxP, body, 0, I1);
        call(kApply, fxP, head, 0, I1);
        call(kRemove, fxP, body, 0, C1);
        call(kRemove, fxP, head, 0, C1);
        check(34, slot(9, 0) == O1 && slot(10, 0) == O3 && s.count == 0);
        // body's slot changed by something else mid-effect and switched again (original taken anew): its restore of the old
        // saved O1 (head's original too) stays as the game does it
        g_tSlots[10][0] = O1;
        call(kApply, fxP, head, 0, C2);
        call(kApply, fxP, body, 0, C2);
        g_tSlots[9][0] = X;
        call(kApply, fxP, body, 0, C2);
        const uint64_t al = g_aliased.load();
        call(kRemove, fxP, body, 0, O1);
        check(35, slot(9, 0) == O1 && g_aliased.load() == al);
        call(kRemove, fxP, head, 0, O1);
        check(36, slot(10, 0) == O1 && s.count == 0);
    }
    // 37-39: the saved list still holds an instance after a corrected restore (Invisibility, then Chameleon re-snapshots
    // without applying, restore corrected); the next Chameleon reuses that list: its restore writes the old instance:
    // the original instead; an apply over an old instance of the slot does not take it as the original
    {
        s.count = s.places = 0;
        g_tSlots[9][0] = O1;
        call(kApply, fxP, body, 0, I1);
        call(kRemove, fxP, body, 0, I1);
        check(37, slot(9, 0) == O1 && s.count == 0);
        call(kApply, fxP, body, 0, C2);
        call(kRemove, fxP, body, 0, I1);
        check(38, slot(9, 0) == O1 && s.count == 0);
        g_tSlots[9][0] = I1;
        call(kApply, fxP, body, 0, C2);
        check(39, Find(body, 0) && Find(body, 0)->orig.p == O1);
        call(kRemove, fxP, body, 0, O1);
        g_tSlots[9][0] = O1;
        // another component's former instance is not this one's: head restored by the horse with I1 stays as is
        g_tSlots[10][0] = O3;
        call(kApply, fxH, head, 0, C2);
        call(kRemove, fxH, head, 0, I1);
        check(40, slot(10, 0) == I1);
        g_tSlots[10][0] = O3;
    }
    // 41-44: a second restore of the same slots from the same saved list (a re-cast took the look off, then the effect's
    // end restores again, no apply between): each mesh keeps its own original; a leftover instance is not written back;
    // a slot changed since then is left to the game
    {
        s.count = s.places = 0;
        g_tSlots[9][0] = O1;
        g_tSlots[10][0] = O3;
        call(kApply, fxP, body, 0, C1);
        call(kApply, fxP, head, 0, C1);
        call(kRemove, fxP, body, 0, O1);
        call(kRemove, fxP, head, 0, O1);
        const uint64_t al = g_aliased.load(), co = g_corrected.load();
        call(kRemove, fxP, body, 0, O1);
        call(kRemove, fxP, head, 0, O1);
        check(41, slot(9, 0) == O1 && slot(10, 0) == O3 && g_aliased.load() == al + 1 && s.count == 0);
        call(kRemove, fxP, body, 0, C1);
        check(42, slot(9, 0) == O1 && g_corrected.load() == co + 1);
        g_tSlots[10][0] = X;
        call(kRemove, fxP, head, 0, O1);
        check(43, slot(10, 0) == O1);
        // another component's restore of the slot: its own write
        g_tSlots[9][0] = O1;
        call(kRemove, fxH, body, 0, O3);
        check(44, slot(9, 0) == O3);
        g_tSlots[9][0] = O1;
        g_tSlots[10][0] = O3;
    }
    // 49-52: identity across a garbage collection with address and slot reuse (the game gives most objects no serial):
    // a remembered original freed and a new object of the same class made at its address and index (another name): not
    // substituted, the game's write; the same with another outer; the mesh itself replaced at its address: its entry
    // forgotten; a former instance's address reused: not taken as the component's own; the real ones still corrected
    {
        s.count = s.places = 0;
        const int32_t zero = 0;
        for (int i : {9, 10, 12, 13, 14, 15, 16, 17, 20, 21}) memcpy(items + kItemSize * i + kItemSerial, &zero, 4);
        const uint64_t co = g_corrected.load();
        g_tSlots[10][0] = O3;
        call(kApply, fxP, head, 0, C3);
        call(kApply, fxP, head, 0, I2);
        setName(O3, 200);  // O3 freed, a new object of its class at its address and index
        call(kRemove, fxP, head, 0, C3);
        check(49, slot(10, 0) == C3 && g_corrected.load() == co && s.count == 0);
        setName(O3, 0);
        g_tSlots[10][0] = O3;
        call(kApply, fxP, head, 0, C3);
        call(kApply, fxP, head, 0, I2);
        uint8_t* const newOuter = body;
        memcpy(O3 + kObjOuter, &newOuter, 8);  // the same with another outer
        call(kRemove, fxP, head, 0, C3);
        check(50, slot(10, 0) == C3 && g_corrected.load() == co && s.count == 0);
        uint8_t* const noOuter = nullptr;
        memcpy(O3 + kObjOuter, &noOuter, 8);
        // the control: the same overlap with nothing reused is corrected
        g_tSlots[10][0] = O3;
        call(kApply, fxP, head, 0, C3);
        call(kApply, fxP, head, 0, I2);
        call(kRemove, fxP, head, 0, C3);
        check(51, slot(10, 0) == O3 && g_corrected.load() == co + 1 && s.count == 0);
        // the mesh replaced at its address mid-effect: its place forgotten
        call(kApply, fxP, head, 0, C3);
        call(kApply, fxP, head, 0, I2);
        setName(head, 201);
        call(kRemove, fxP, head, 0, C3);
        check(52, slot(10, 0) == C3 && g_corrected.load() == co + 1 && s.count == 0);
        setName(head, 0);
        // a former instance's address reused: body's overlap restored (I1 kept as former), I1 freed and its address reused,
        // then the next switch's restore writes that address: not the component's own instance, the game's write
        g_tSlots[9][0] = O1;
        call(kApply, fxP, body, 0, I1);
        call(kRemove, fxP, body, 0, I1);
        check(53, slot(9, 0) == O1 && g_corrected.load() == co + 2);
        setName(I1, 202);
        call(kApply, fxP, body, 0, C2);
        call(kRemove, fxP, body, 0, I1);
        check(54, slot(9, 0) == I1 && g_corrected.load() == co + 2 && s.count == 0);
        setName(I1, 0);
        for (int i : {9, 10, 12, 13, 14, 15, 16, 17, 20, 21}) {
            const int32_t serial = 100 + i;
            memcpy(items + kItemSize * i + kItemSerial, &serial, 4);
        }
        g_tSlots[9][0] = O1;
        g_tSlots[10][0] = O3;
    }
    // 55-62: originals the game made (MaterialInstanceDynamic) are kept from garbage collection while their entry exists
    // (root-set bit in the item), released at the restore, by the off switch, when the character goes, never past the cap;
    // assets and objects the game rooted itself are left alone; two entries of one object hand the hold over
    {
        s.count = s.places = 0;
        s.rooted = 0;
        s.preGc = true;  // the pre-collection hook "installed" (63: without it nothing is rooted)
        uint8_t* const clsMid = reg(23);
        setName(clsMid, 71);
        uint8_t* const M1 = make(24, clsMid, head);
        uint8_t* const M2 = make(25, clsMid, head);
        uint8_t* const actor = make(26, clsOther);
        auto root = [&](int i) { int32_t f = 0; memcpy(&f, items + kItemSize * i + kItemFlags, 4); return (f & kItemRootSet) != 0; };
        auto setFlags = [&](int i, int32_t f) { memcpy(items + kItemSize * i + kItemFlags, &f, 4); };
        auto rootedOk = [&] {  // g.rooted == the number of rooted entries (review gh48rev4)
            int n = 0;
            for (int i = 0; i < s.count; ++i) n += s.e[i].rooted ? 1 : 0;
            return n == s.rooted;
        };
        g_tSlots[10][0] = M1;
        g_tSlots[9][0] = O1;
        call(kApply, fxP, head, 0, C1);
        call(kApply, fxP, body, 0, C1);
        check(55, root(24) && !root(12) && s.rooted == 1 && s.count == 2);
        call(kApply, fxP, head, 0, I1);
        call(kRemove, fxP, head, 0, C1);
        call(kRemove, fxP, body, 0, O1);
        check(56, slot(10, 0) == M1 && !root(24) && s.rooted == 0 && s.count == 0 && rootedOk());
        // the game's own root: never taken, never cleared
        setFlags(25, kItemRootSet);
        g_tSlots[10][0] = M2;
        call(kApply, fxP, head, 0, C1);
        check(57, s.rooted == 0 && root(25));
        call(kRemove, fxP, head, 0, M2);
        check(57, root(25) && s.count == 0);
        setFlags(25, 0);
        // the key off: all released at the next sweep
        g_tSlots[10][0] = M1;
        call(kApply, fxP, head, 0, C1);
        check(58, root(24) && s.rooted == 1);
        g_on.store(false);
        SweepRooted();
        check(58, !root(24) && s.rooted == 0 && s.count == 0);
        g_on.store(true);
        // the mesh's owner going away (unreachable): released and forgotten at the sweep; a live owner: kept
        g_tSlots[10][0] = M1;
        memcpy(head + kObjOuter, &actor, 8);
        call(kApply, fxP, head, 0, C1);
        SweepRooted();
        check(59, root(24) && s.rooted == 1 && s.count == 1);
        const uint64_t gone0 = g_releasedGone.load();
        setFlags(26, 1 << 29);  // PendingKill: what a destroyed actor carries in this game
        SweepRooted();
        check(59, !root(24) && s.rooted == 0 && s.count == 0 && g_releasedGone.load() == gone0 + 1);
        setFlags(26, 0);
        uint8_t* const noOuter = nullptr;
        memcpy(head + kObjOuter, &noOuter, 8);
        // the cap: none kept past it (counted)
        s.rooted = kMaxRooted;
        const uint64_t full0 = g_rootFull.load();
        g_tSlots[10][0] = M1;
        call(kApply, fxP, head, 0, C1);
        check(60, !root(24) && g_rootFull.load() == full0 + 1 && !s.e[0].rooted);
        s.rooted = 0;
        call(kRemove, fxP, head, 0, M1);
        check(60, s.count == 0 && !root(24));
        // one object in two slots: one hold, handed over at the first restore, cleared at the second
        g_tSlots[10][0] = M1;
        g_tSlots[10][1] = M1;
        call(kApply, fxP, head, 0, C1);
        call(kApply, fxP, head, 1, C1);
        check(61, root(24) && s.rooted == 1);
        call(kRemove, fxP, head, 0, M1);
        check(61, root(24) && s.rooted == 1 && s.count == 1 && s.e[0].rooted && rootedOk());
        call(kRemove, fxP, head, 1, M1);
        check(62, !root(24) && s.rooted == 0 && s.count == 0);
        // off and on again (generation): released too
        g_tSlots[10][0] = M1;
        call(kApply, fxP, head, 0, C1);
        g_gen.fetch_add(1);
        call(kApply, otherBp, body, 0, C1);
        check(62, !root(24) && s.rooted == 0 && s.count == 0);
        // 63: no pre-collection hook: nothing is ever rooted (the fix works as before the hold)
        s.preGc = false;
        g_tSlots[10][0] = M1;
        call(kApply, fxP, head, 0, C1);
        check(63, !root(24) && s.rooted == 0 && s.count == 1 && !s.e[0].rooted);
        call(kRemove, fxP, head, 0, C1);
        check(63, slot(10, 0) == M1 && s.count == 0);
        s.preGc = true;
        // 64: one object in two slots, then the key off: the bit is cleared (no hand-over back and forth in ReleaseAll)
        g_tSlots[10][0] = M1;
        g_tSlots[10][1] = M1;
        call(kApply, fxP, head, 0, C1);
        call(kApply, fxP, head, 1, C1);
        check(64, root(24) && s.rooted == 1 && s.count == 2);
        g_on.store(false);
        SweepRooted();
        check(64, !root(24) && s.rooted == 0 && s.count == 0);
        g_on.store(true);
        g_tSlots[10][1] = nullptr;
        // 65: the original itself marked garbage (owners alive): released and forgotten
        g_tSlots[10][0] = M1;
        call(kApply, fxP, head, 0, C1);
        check(65, root(24) && s.rooted == 1);
        const uint64_t gone1 = g_releasedGone.load();
        setFlags(24, kItemRootSet | (1 << 29));
        SweepRooted();
        check(65, !root(24) && s.rooted == 0 && s.count == 0 && g_releasedGone.load() == gone1 + 1);
        setFlags(24, 0);
        // 66: the slot shows another material now (the game rebuilt it): the hold is released, the entry kept; the restore
        // still puts the original back while it is alive
        g_tSlots[10][0] = M1;
        call(kApply, fxP, head, 0, C1);
        g_tSlots[10][0] = X;
        const uint64_t shown0 = g_releasedShown.load();
        SweepRooted();
        check(66, !root(24) && s.rooted == 0 && s.count == 1 && !s.e[0].rooted && g_releasedShown.load() == shown0 + 1 && rootedOk());
        call(kRemove, fxP, head, 0, C1);
        check(66, slot(10, 0) == M1 && s.count == 0);
        // 67: the world torn down (its objects marked garbage up the chain mesh -> actor -> level -> world): released in the
        // pre-collection hook, before reachability
        uint8_t* const world = make(28, clsOther);
        uint8_t* const level = make(27, clsOther, world);
        memcpy(actor + kObjOuter, &level, 8);
        memcpy(head + kObjOuter, &actor, 8);
        g_tSlots[10][0] = M1;
        call(kApply, fxP, head, 0, C1);
        PreGcHook();
        check(67, root(24) && s.rooted == 1);
        const uint64_t pre0 = g_releasedPreGc.load();
        setFlags(28, 1 << 29);  // PendingKill (UWorld::MarkObjectsPendingKill's MarkAsGarbage with pending kill on, as in this game)
        PreGcHook();
        check(67, !root(24) && s.rooted == 0 && s.count == 0 && g_releasedPreGc.load() == pre0 + 1);
        // 68: only the level (a streamed-out cell prepared for collection): the same
        setFlags(28, 0);
        g_tSlots[10][0] = M1;
        call(kApply, fxP, head, 0, C1);
        setFlags(27, 1 << 29);
        PreGcHook();
        check(68, !root(24) && s.rooted == 0 && s.count == 0);
        setFlags(27, 0);
        // 69: one original in two slots (one hold), the character going: the pre-collection sweep clears the bit (no hand-over
        // to the other slot's entry, which is going too)
        g_tSlots[10][0] = M1;
        g_tSlots[10][1] = M1;
        call(kApply, fxP, head, 0, C1);
        call(kApply, fxP, head, 1, C1);
        check(69, root(24) && s.rooted == 1 && s.count == 2);
        const uint64_t hand0 = g_handedOver.load();
        setFlags(26, 1 << 29);
        PreGcHook();
        check(69, !root(24) && s.rooted == 0 && g_handedOver.load() == hand0);
        // the forget: the held gone entry (slot 0) forgotten, the unheld gone sibling (slot 1) kept (Find / Drop take it later)
        check(69, s.count == 1 && s.e[0].slot == 1 && !s.e[0].rooted);
        setFlags(26, 0);
        call(kRemove, fxP, head, 1, M1);
        check(69, s.count == 0 && !root(24) && rootedOk());
        // 73: the positive hand-over in the sweep: one object in two slots, the holder's slot shows another material, the
        // other slot is fine: the hold moves (still rooted, counted), forward (holder at the lower index) and back (higher)
        {
            g_tSlots[10][0] = M1;
            g_tSlots[10][1] = M1;
            call(kApply, fxP, head, 0, C1);
            call(kApply, fxP, head, 1, C1);
            check(73, s.count == 2 && s.e[0].rooted && !s.e[1].rooted && s.rooted == 1);
            const uint64_t h0 = g_handedOver.load();
            g_tSlots[10][0] = X;
            SweepRooted();
            check(73, root(24) && s.rooted == 1 && !s.e[0].rooted && s.e[1].rooted && g_handedOver.load() == h0 + 1 && rootedOk());
            g_tSlots[10][0] = C1;
            g_tSlots[10][1] = X;
            SweepRooted();
            check(74, root(24) && s.rooted == 1 && s.e[0].rooted && !s.e[1].rooted && g_handedOver.load() == h0 + 2 && rootedOk());
            check(74, !s.e[0].shown);
            g_tSlots[10][1] = C1;
            call(kRemove, fxP, head, 0, C1);
            call(kRemove, fxP, head, 1, C1);
            check(74, s.count == 0 && !root(24) && s.rooted == 0 && slot(10, 0) == M1 && slot(10, 1) == M1);
        }
        // 70: both slots show another material: released once, no back and forth; taken again once a slot shows a placed
        // instance again
        g_tSlots[10][0] = M1;
        g_tSlots[10][1] = M1;
        call(kApply, fxP, head, 0, C1);
        call(kApply, fxP, head, 1, C1);
        g_tSlots[10][0] = X;
        g_tSlots[10][1] = X;
        SweepRooted();
        check(70, !root(24) && s.rooted == 0 && s.count == 2);
        SweepRooted();
        check(70, !root(24) && s.rooted == 0 && s.count == 2 && s.anyShown);
        const uint64_t re0 = g_retaken.load();
        g_tSlots[10][1] = C1;
        SweepRooted();
        check(70, root(24) && s.rooted == 1 && g_retaken.load() == re0 + 1 && rootedOk());
        // 71: the key off, seen first by the pre-collection sweep: all released
        g_on.store(false);
        PreGcHook();
        check(71, !root(24) && s.rooted == 0 && s.count == 0 && !s.anyShown);
        g_on.store(true);
        // 72: the pre-collection sweep off the game thread does nothing; on it, it releases
        g_tSlots[10][0] = M1;
        g_tSlots[10][1] = nullptr;
        call(kApply, fxP, head, 0, C1);
        setFlags(26, 1 << 29);
        if (HANDLE t = CreateThread(nullptr, 0, &TestPreGcOff, nullptr, 0, nullptr)) {
            WaitForSingleObject(t, 5000);
            CloseHandle(t);
        }
        check(72, root(24) && s.rooted == 1);
        PreGcHook();
        check(72, !root(24) && s.rooted == 0 && s.count == 0 && rootedOk());
        setFlags(26, 0);
        memcpy(head + kObjOuter, &noOuter, 8);
        g_tSlots[10][0] = O3;
        g_tSlots[10][1] = nullptr;
        g_tSlots[9][0] = O1;
    }
    // 75-90: Phase B, the flags (ray tracing, custom depth, dither) on fake mesh classes through the three hooks
    {
        static uint8_t bfc[2][0x40];     // BoolProperty, StructProperty
        static uint8_t bp[16][0x80];     // the mesh class's flags, OverlayMaterial, the locals and CompData's members
        static uint8_t blocals[0x100];
        static uint8_t bc[5][32];        // RT local; true literal; CompData.dither; CompData.custom depth; RT literal true
        memset(bfc, 0, sizeof bfc);
        memset(bp, 0, sizeof bp);
        memset(blocals, 0, sizeof blocals);
        memset(bc, 0, sizeof bc);
        const NameId nBool{81, 0}, nStruct{83, 0};
        memcpy(bfc[0], &nBool, 8);
        memcpy(bfc[1], &nStruct, 8);
        auto bprop = [&](int k, uint32_t name, uint8_t* fc, int32_t off, uint8_t* next, uint8_t bo, uint8_t mask, uint8_t field) {
            uint8_t* const p = bp[k];
            memcpy(p + kFieldClass, &fc, 8);
            memcpy(p + kFieldNext, &next, 8);
            const NameId n{name, 0};
            memcpy(p + kFieldName, &n, 8);
            memcpy(p + kPropOffset, &off, 4);
            p[kBoolByteOffset] = bo;
            p[kBoolByteMask] = mask;
            p[kBoolFieldMask] = field;
            return p;
        };
        // the mesh class: flags as kTBitByte / kTBitMask, the fingerprint (+0x103: owner-no-see 1, only-owner-see 2; +0x104:
        // hidden 1, visible 2, cast shadow 4), OverlayMaterial +0x108
        uint8_t* const pAt = bprop(13, 84, fieldClasses[1], 0x110, nullptr, 0, 0, 0);
        uint8_t* const pOv = bprop(8, 80, fieldClasses[1], 0x108, pAt, 0, 0, 0);
        uint8_t* const pCs = bprop(7, 79, bfc[0], 0x104, pOv, 0, 4, 4);
        uint8_t* const pVis = bprop(6, 78, bfc[0], 0x104, pCs, 0, 2, 2);
        uint8_t* const pHid = bprop(5, 77, bfc[0], 0x104, pVis, 0, 1, 1);
        uint8_t* const pOos = bprop(4, 76, bfc[0], 0x103, pHid, 0, 2, 2);
        uint8_t* const pOns = bprop(3, 75, bfc[0], 0x103, pOos, 0, 1, 1);
        uint8_t* const pDi = bprop(2, 74, bfc[0], 0x102, pOns, 0, 1, 0xFF);
        uint8_t* const pCd = bprop(1, 73, bfc[0], 0x101, pDi, 0, 0x40, 0x40);
        uint8_t* const pRt = bprop(0, 72, bfc[0], 0x100, pCd, 0, 1, 1);
        uint8_t* const clsPrim = make(40, nullptr);   // the declaring class (PrimitiveComponent stand-in)
        setName(clsPrim, 97);
        memcpy(clsPrim + kStructProps, &pRt, 8);
        uint8_t* const clsMesh = make(41, nullptr);   // a static mesh component class below it
        setName(clsMesh, 96);
        memcpy(clsMesh + kStructSuper, &clsPrim, 8);
        // the locals: a bool local +0x60 (the ray-tracing argument), CompData +0x40 {dither +0, custom depth +1}
        uint8_t* const lRt = bprop(9, 95, bfc[0], 0x60, nullptr, 0, 1, 0xFF);
        uint8_t* const mDi = bprop(10, 94, bfc[0], 0, nullptr, 0, 1, 0xFF);
        uint8_t* const mCd = bprop(11, 93, bfc[0], 1, nullptr, 0, 1, 0xFF);
        uint8_t* const pCompData = bprop(12, 82, bfc[1], 0x40, nullptr, 0, 0, 0);
        memcpy(rMat + kFieldNext, &pCompData, 8);    // "Remove Material Switch"'s CompData parameter
        uint8_t* const fnUber = make(42, nullptr, clsBpc);   // the ubergraph (starts, the overlay's end)
        setName(fnUber, 92);
        uint8_t* const fnCreate = make(43, nullptr, clsBpc);  // Create Invisibility Data For Component
        setName(fnCreate, 91);
        bc[0][0] = kExLocal;
        memcpy(bc[0] + 1, &lRt, 8);
        bc[0][9] = kExEndParms;
        bc[1][0] = 0x27;
        bc[1][1] = kExEndParms;
        auto member = [&](uint8_t* c, uint8_t* m) {
            c[0] = kExStructMember;
            memcpy(c + 1, &m, 8);
            c[9] = kExLocal;
            memcpy(c + 10, &pCompData, 8);
            c[18] = kExEndParms;
        };
        member(bc[2], mDi);
        member(bc[3], mCd);
        for (int k = 0; k < kBits; ++k) s.bitOn[k] = true;
        s.bitOrig[kRt] = &TestBitExec<kRt>;
        s.bitOrig[kCd] = &TestBitExec<kCd>;
        s.bitOrig[kDither] = &TestBitExec<kDither>;
        s.bitSet[kRt] = &TestSetBit<kRt>;
        s.bitSet[kCd] = &TestSetBit<kCd>;
        s.bitSet[kDither] = &TestSetBit<kDither>;
        s.info.setSlot = 0x668;
        vtable[0x668 / 8] = reinterpret_cast<void*>(&TestSetMaterial);

        uint8_t* const clsMid2 = make(44, nullptr);
        setName(clsMid2, 71);
        // the status-effect component's instances: in game their outer is the transient package (s124-review 3), not the
        // component, so UnderEffect sees them through Noted or the transient outer
        uint8_t* const tpkg = make(59, nullptr);
        setName(tpkg, 300);
        uint8_t* const fxMid = make(45, clsMid2, tpkg);
        uint8_t* const fxOv = make(46, clsMid2, tpkg);
        uint8_t* const gameMid = make(47, clsMid2, head);  // a game-made instance (outer = a mesh): not a status effect's
        uint8_t* const w1 = make(48, clsMesh);   // the first-person sword: hidden from ray tracing, only the owner sees it
        uint8_t* const w3 = make(49, clsMesh);   // the third-person sword: visible to ray tracing
        uint8_t* const w5 = make(50, clsMesh);
        auto setBits = [&](uint8_t* c, bool rt, bool cd, bool di) {
            TestSetBitAt(kRt, c, rt);
            TestSetBitAt(kCd, c, cd);
            TestSetBitAt(kDither, c, di);
        };
        auto bits = [&](uint8_t* c) {
            return ((c[0x100] & 1) ? 4 : 0) | ((c[0x101] & 0x40) ? 2 : 0) | ((c[0x102] & 1) ? 1 : 0);  // rt cd dither
        };
        auto bcall = [&](int k, uint8_t* obj, uint8_t* node, uint8_t* comp, const uint8_t* c) {
            memset(frame, 0, sizeof frame);
            uint8_t* const loc = blocals;
            memcpy(frame + kFrameNode, &node, 8);
            memcpy(frame + kFrameObject, &obj, 8);
            memcpy(frame + kFrameCode, &c, 8);
            memcpy(frame + kFrameLocals, &loc, 8);
            kBitHook[k](comp, frame, nullptr);
        };
        auto start = [&](uint8_t* comp) {  // the ubergraph's RT false, then Create Invisibility Data's custom depth and dither
            blocals[0x60] = 0;
            bcall(kRt, fxP, fnUber, comp, bc[0]);
            bcall(kCd, fxP, fnCreate, comp, bc[1]);
            bcall(kDither, fxP, fnCreate, comp, bc[1]);
        };
        auto restoreFlags = [&](uint8_t* comp) {  // Remove Material Switch: RT !false, then the saved (true) dither and depth
            blocals[0x60] = 1;
            bcall(kRt, fxP, fnRemove, comp, bc[0]);
            blocals[0x40] = 1;
            bcall(kDither, fxP, fnRemove, comp, bc[2]);
            blocals[0x41] = 1;
            bcall(kCd, fxP, fnRemove, comp, bc[3]);
        };
        auto idx = [&](uint8_t* c) { int32_t i = 0; memcpy(&i, c + kObjIndex, 4); return i; };
        uint8_t* const none0 = nullptr;
        w1[0x103] = 2;  // only the owner sees it
        w1[0x104] = 2 | 4;
        w3[0x103] = 1;
        w3[0x104] = 2 | 4;
        w5[0x104] = 2 | 4;
        auto reset = [&] {
            setBits(w1, false, false, false);
            setBits(w3, true, false, false);
            setBits(w5, true, false, false);
            g_tSlots[idx(w1)][0] = O1;
            g_tSlots[idx(w3)][0] = O2;
            g_tSlots[idx(w5)][0] = O3;
        };
        reset();
        // 75: one Chameleon on the first-person sword: the start sets RT off, depth and dither on; the restore puts all three back
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        check(75, bits(w1) == 3 && s.caps == 1 && g_bitCaptured[kRt].load() == 1 && g_bitCaptured[kCd].load() == 1);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(75, bits(w1) == 0 && g_bitCorrected[kRt].load() == 1 && g_bitCorrected[kCd].load() == 1 &&
                      g_bitCorrected[kDither].load() == 1 && blocals[0x60] == 0 && blocals[0x40] == 0);
        // 76: the third-person sword: RT true as the game writes it (no correction), depth and dither back off
        start(w3);
        g_tSlots[idx(w3)][0] = fxMid;
        restoreFlags(w3);
        g_tSlots[idx(w3)][0] = O2;
        check(76, bits(w3) == 4 && g_bitCorrected[kRt].load() == 1 && g_bitRestored[kRt].load() == 2 && g_bitCorrected[kCd].load() == 2);
        // 77: two effects overlapping (the second start over the first's instances keeps the remembered flags), one restore
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        start(w1);
        check(77, bits(w1) == 3 && g_bitCaptured[kRt].load() == 3);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(77, bits(w1) == 0);
        // 77 (s124-review 3): the second start over an instance the component placed whose outer is neither the
        // component nor the transient package (Noted): the remembered flags kept, the restore puts them back
        {
            uint8_t* const plain = make(60, clsMid2, w5);
            start(w1);
            call(kApply, fxP, w1, 0, plain);
            const uint64_t cap77 = g_bitCaptured[kRt].load();
            start(w1);
            check(77, bits(w1) == 3 && g_bitCaptured[kRt].load() == cap77);
            restoreFlags(w1);
            call(kRemove, fxP, w1, 0, plain);
            check(77, bits(w1) == 0 && slot(idx(w1), 0) == O1);
            s.count = s.places = 0;
            reset();
        }
        // 78: a restore that left the instances on (the stuck case), then a new start over them, then its restore: still back
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        restoreFlags(w1);
        start(w1);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(78, bits(w1) == 0 && g_bitLeft[kRt].load() == 0 && g_bitLeft[kCd].load() == 0);
        // 79: a repeat restore (re-cast, then the effect's end, no start between): the restored values kept
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        restoreFlags(w1);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(79, bits(w1) == 0 && g_bitLeft[kRt].load() == 0);
        // 80: a first/third-person switch during the effect (the view fingerprint changed): RT as the game writes it; depth
        // and dither still back
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        w1[0x103] = 1;
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(80, bits(w1) == 4 && g_bitLeft[kRt].load() == 1);
        w1[0x103] = 2;
        reset();
        // 91: the held weapon moved to the other view's mesh during the effect (its attach parent changed, the flag still
        // the effect's value): RT as the game writes it
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        memcpy(w1 + 0x110, &body, 8);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(91, bits(w1) == 4 && g_bitLeft[kRt].load() == 2);
        memcpy(w1 + 0x110, &none0, 8);
        reset();
        // 81: another blueprint sets custom depth during the effect: that flag's remembered value dropped (the game's write)
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        bcall(kCd, otherBp, fnOther, w1, bc[1]);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(81, bits(w1) == 2 && g_bitOther[kCd].load() == 1);
        reset();
        // 82: the flag changed by something else during the effect (no longer the effect's value): the game's write
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        TestSetBitAt(kRt, w1, true);
        TestSetBitAt(kDither, w1, false);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(82, bits(w1) == 4 && g_bitLeft[kRt].load() == 3 && g_bitLeft[kDither].load() == 0);  // dither: before-effect value
        reset();
        // 92: the overlap's second start after the first effect's instances are gone (third person): the first start's
        // remembered values stay (not the first effect's values taken as "before"); a view change before the second start
        // remembers anew
        {
            const uint64_t cap92 = g_bitCaptured[kRt].load();
            start(w3);
            start(w3);
            check(92, g_bitCaptured[kRt].load() == cap92 + 1 && g_bitCaptured[kCd].load() > 0);
            g_tSlots[idx(w3)][0] = fxMid;
            restoreFlags(w3);
            g_tSlots[idx(w3)][0] = O2;
            check(92, bits(w3) == 4);
            start(w3);
            w3[0x103] = 3;
            start(w3);
            // review gh48b S1 (s124b): the view changed before the second start while the flag shows the effect's value:
            // forgotten, not remembered anew; the restore then writes the game's value (RT true on the third-person sword)
            const Cap* const c92 = FindCap(w3);
            check(92, g_bitCaptured[kRt].load() == cap92 + 2 && c92 && !(c92->have & 1));
            g_tSlots[idx(w3)][0] = fxMid;
            restoreFlags(w3);
            g_tSlots[idx(w3)][0] = O2;
            check(92, (bits(w3) & 4) != 0);
            w3[0x103] = 1;
            reset();
        }
        // 83: the key switched on mid-effect: the second start (over the first's instances) remembers nothing; restore as is
        g_on.store(false);
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        g_on.store(true);
        g_gen.fetch_add(1);
        const uint64_t cap0 = g_bitCaptured[kRt].load();
        start(w1);
        check(83, s.caps == 0 && g_bitCaptured[kRt].load() == cap0);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(83, bits(w1) == 7);
        reset();
        // 84: an overlay effect's instance on (a start over it remembers nothing); a game-made instance is no status effect's
        memcpy(w5 + 0x108, &fxOv, 8);
        start(w5);
        check(84, FindCap(w5) == nullptr && bits(w5) == 3);
        uint8_t* const none = nullptr;
        memcpy(w5 + 0x108, &none, 8);
        blocals[0x60] = 1;
        bcall(kRt, fxP, fnUber, w5, bc[0]);  // the overlay's end (RT !false in the ubergraph)
        reset();
        g_tSlots[idx(w5)][0] = gameMid;
        start(w5);
        check(84, FindCap(w5) != nullptr);
        blocals[0x60] = 1;
        bcall(kRt, fxP, fnUber, w5, bc[0]);
        check(84, (bits(w5) & 4) != 0);
        reset();
        // 85: everything remembered put back at once (the world-restart path): the slot's original and the flags
        g_tSlots[idx(w1)][0] = O1;
        start(w1);
        call(kApply, fxP, w1, 0, fxMid);
        check(85, slot(idx(w1), 0) == fxMid && s.count == 1 && bits(w1) == 3);
        const int n85 = RestoreAllNow();
        check(85, n85 == 3 && slot(idx(w1), 0) == O1 && bits(w1) == 0 && s.count == 0 && s.caps == 0);
        reset();
        // 86: one flag's name missing (an update renamed it): that flag left to the game, the others still restored
        s.bNamesOk = false;
        s.bit[kDither] = BitLoc{};
        s.bitTried[kDither] = false;
        g_tMissing = L"bDoDither";
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(86, bits(w1) == 1);
        g_tMissing = nullptr;
        s.bNamesOk = false;
        s.bitTried[kDither] = false;
        reset();
        // 87: the key off: passed through, nothing remembered
        g_on.store(false);
        const int caps0 = s.caps;
        start(w3);
        restoreFlags(w3);
        check(87, s.caps == caps0 && bits(w3) == 7);
        g_on.store(true);
        reset();
        // 88: off the game thread: passed through, nothing remembered
        g_testGt.store(1);
        start(w3);
        check(88, s.caps == caps0 && bits(w3) == 3);
        g_testGt.store(GetCurrentThreadId());
        reset();
        // 89: a component gone since (its address reused): its remembered flags not used
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        const int32_t newSerial2 = 778;
        memcpy(items + kItemSize * idx(w1) + kItemSerial, &newSerial2, 4);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(89, bits(w1) == 7 && FindCap(w1) == nullptr);
        const int32_t oldSerial = 100 + idx(w1);
        memcpy(items + kItemSize * idx(w1) + kItemSerial, &oldSerial, 4);
        reset();
        // 90: the restore function called with another argument form for depth: left as is, the remembered value dropped
        start(w1);
        g_tSlots[idx(w1)][0] = fxMid;
        const uint64_t oth0 = g_bitOther[kCd].load();
        bcall(kCd, fxP, fnRemove, w1, bc[1]);
        check(90, g_bitOther[kCd].load() == oth0 + 1 && (bits(w1) & 2) != 0);
        restoreFlags(w1);
        g_tSlots[idx(w1)][0] = O1;
        check(90, bits(w1) == 2);
        reset();
        // 93: review gh48b S2 (s124b): a repeat restore (a re-cast, no start between) after something else changed a flag
        // since the earlier restore: that flag is left to the game and forgotten; the unchanged ones get the restored value
        {
            start(w1);
            g_tSlots[idx(w1)][0] = fxMid;
            restoreFlags(w1);
            check(93, bits(w1) == 0);
            TestSetBitAt(kDither, w1, true);  // a native write since
            const uint64_t left93 = g_bitLeft[kDither].load();
            g_tSlots[idx(w1)][0] = fxMid;
            restoreFlags(w1);
            g_tSlots[idx(w1)][0] = O1;
            const Cap* const c93 = FindCap(w1);
            check(93, bits(w1) == 1 && g_bitLeft[kDither].load() == left93 + 1 && c93 && !(c93->have & 4) && (c93->have & 2));
            reset();
        }
        // 94-103: S-124 (s124b): leftovers of a status-effect component whose effect went without its end (quit-to-menu,
        // an old-engine load): the idle sweep (not fading, not starting, no switch effect in the owner pawn's list, 3 sweeps)
        {
            static uint8_t ip[5][0x80];
            static uint8_t afc[0x40];  // ArrayProperty
            static uint8_t* listData[4];
            memset(ip, 0, sizeof ip);
            memset(afc, 0, sizeof afc);
            const NameId nArr{90, 0};
            memcpy(afc, &nArr, 8);
            auto iprop = [&](int k, uint32_t name, uint8_t* fc, int32_t off, uint8_t* next, uint8_t mask) {
                uint8_t* const p = ip[k];
                memcpy(p + kFieldClass, &fc, 8);
                memcpy(p + kFieldNext, &next, 8);
                const NameId n{name, 0};
                memcpy(p + kFieldName, &n, 8);
                memcpy(p + kPropOffset, &off, 4);
                p[kBoolByteMask] = mask;
                p[kBoolFieldMask] = mask;
                return p;
            };
            // the component's two bools (+0x180 fading, +0x181 starting), the pawn's list (+0x180), the entry's form (+0x28),
            // the form's bCanSwitchMaterial (+0x30)
            uint8_t* const pStart = iprop(1, 86, bfc[0], 0x181, nullptr, 1);
            uint8_t* const pFade = iprop(0, 85, bfc[0], 0x180, pStart, 1);
            memcpy(clsBpc + kStructProps, &pFade, 8);
            uint8_t* const clsPawn = make(51, nullptr);
            setName(clsPawn, 101);
            uint8_t* const pList = iprop(2, 87, afc, 0x180, nullptr, 0);
            memcpy(clsPawn + kStructProps, &pList, 8);
            uint8_t* const pawn = make(52, clsPawn);
            uint8_t* const clsEl = make(53, nullptr);
            setName(clsEl, 102);
            uint8_t* const pForm = iprop(3, 88, fieldClasses[1], 0x28, nullptr, 0);
            memcpy(clsEl + kStructProps, &pForm, 8);
            uint8_t* const clsForm = make(55, nullptr);
            setName(clsForm, 103);
            uint8_t* const pCan = iprop(4, 89, bfc[0], 0x30, nullptr, 1);
            memcpy(clsForm + kStructProps, &pCan, 8);
            uint8_t* const formSw = make(56, clsForm);
            formSw[0x30] = 1;
            uint8_t* const formLight = make(57, clsForm);
            uint8_t* const el1 = make(54, clsEl);
            memcpy(el1 + 0x28, &formSw, 8);
            uint8_t* const el2 = make(58, clsEl);
            memcpy(el2 + 0x28, &formLight, 8);
            auto setList = [&](uint8_t* a, uint8_t* b) {
                int32_t n = 0;
                if (a) listData[n++] = a;
                if (b) listData[n++] = b;
                uint8_t** d = listData;
                memcpy(pawn + 0x180, &d, 8);
                memcpy(pawn + 0x188, &n, 4);
            };
            memcpy(fxP + kObjOuter, &pawn, 8);  // the component's actor
            s.count = s.places = 0;
            s.caps = 0;
            auto fresh = [&] {
                for (IdleWatch& w : g_watch) w = IdleWatch{};
                fxP[0x180] = 0;
                fxP[0x181] = 0;
            };
            g_idle = IdleState{};
            fresh();
            g_tIdleMs = 0;  // the test clock: 500 ms per sweep (3 sweeps span the 1 s minimum)
            auto sweeps = [&](int n) { int r = 0; for (int i = 0; i < n; ++i) { g_tIdleMs += 500; r += IdleSweep(); } return r; };
            auto on2 = [&] {  // an effect on two slots of the first-person sword (and its flags)
                g_tSlots[idx(w1)][0] = O1;
                g_tSlots[idx(w1)][1] = O2;
                start(w1);
                call(kApply, fxP, w1, 0, fxMid);
                call(kApply, fxP, w1, 1, fxOv);
            };
            auto shown = [&](uint8_t* a, uint8_t* b) { return slot(idx(w1), 0) == a && slot(idx(w1), 1) == b; };
            const uint64_t r0 = g_idleRestored.load(), f0 = g_idleFlags.load(), busy0 = g_idleBusy.load();
            // 94: the effect on (its entry in the pawn's list): nothing written however long; counted busy
            setList(el1, nullptr);
            on2();
            check(94, sweeps(5) == 0 && shown(fxMid, fxOv) && bits(w1) == 3 && s.count == 2 && g_idleBusy.load() >= busy0 + 5);
            // 95: the effect gone without the component's end: written on the third sweep (originals, flags as before)
            setList(nullptr, nullptr);
            check(95, sweeps(2) == 0 && shown(fxMid, fxOv));
            check(95, sweeps(1) == 4 && shown(O1, O2) && bits(w1) == 0 && s.count == 0 && g_idleRestored.load() == r0 + 2 &&
                          g_idleFlags.load() == f0 + 2);
            // 96: remembered as restored: a late restore of the component writing its instance back gets the original
            call(kRemove, fxP, w1, 0, fxMid);
            check(96, shown(O1, O2) && sweeps(3) == 0 && g_idleRestored.load() == r0 + 2);
            reset();
            // 97: fading (a normal end's fade-out): nothing; after it, three sweeps again
            fresh();
            on2();
            fxP[0x180] = 1;
            check(97, sweeps(5) == 0 && shown(fxMid, fxOv));
            fxP[0x180] = 0;
            check(97, sweeps(2) == 0 && sweeps(1) == 4 && shown(O1, O2));
            reset();
            // 98: starting (a start loading its asset): nothing
            fresh();
            on2();
            fxP[0x181] = 1;
            check(98, sweeps(5) == 0 && shown(fxMid, fxOv));
            fxP[0x181] = 0;
            check(98, sweeps(3) == 4 && shown(O1, O2));
            reset();
            // 99: an effect that does not switch materials in the list: idle; an entry whose form is gone: unknown, nothing
            fresh();
            on2();
            setList(el2, nullptr);
            kill(57);
            check(99, sweeps(5) == 0 && shown(fxMid, fxOv));
            memset(items + kItemSize * 57 + kItemFlags, 0, 4);
            check(99, sweeps(3) == 4 && shown(O1, O2));
            setList(nullptr, nullptr);
            reset();
            // 100: a slot showing another material: left (its entry stays), the other slot written
            fresh();
            on2();
            g_tSlots[idx(w1)][0] = X;
            check(100, sweeps(3) == 3 && shown(X, O2) && s.count == 1);
            s.count = s.places = 0;
            reset();
            // 101: the original gone: nothing written, counted
            fresh();
            on2();
            const uint64_t l0 = g_idleLeft.load();
            kill(12);
            sweeps(3);
            check(101, slot(idx(w1), 0) == fxMid && g_idleLeft.load() > l0);
            memset(items + kItemSize * 12 + kItemFlags, 0, 4);
            check(101, sweeps(1) == 1 && shown(O1, O2));
            reset();
            // 102: a name not found (an update renamed it): nothing; found again later: written
            fresh();
            g_idle = IdleState{};
            g_tMissing = L"MaterialSwitchIsFading";
            on2();
            check(102, sweeps(5) == 0 && shown(fxMid, fxOv));
            g_tMissing = nullptr;
            g_idle = IdleState{};
            check(102, sweeps(3) == 4 && shown(O1, O2));
            reset();
            // 103: through the frame end: the key off or off the game thread: nothing; on, on the game thread: written
            fresh();
            on2();
            const bool inst = s.installed;
            s.installed = true;
            g_testGt.store(1);
            for (int i = 0; i < 64; ++i) { g_tIdleMs += 100; SwitchLookRestoreFrameEnd(); }
            check(103, shown(fxMid, fxOv));
            g_testGt.store(GetCurrentThreadId());
            for (int i = 0; i < 64; ++i) { g_tIdleMs += 100; SwitchLookRestoreFrameEnd(); }
            check(103, shown(O1, O2) && s.count == 0);
            on2();
            g_on.store(false);
            for (int i = 0; i < 64; ++i) { g_tIdleMs += 100; SwitchLookRestoreFrameEnd(); }
            check(103, shown(fxMid, fxOv));
            g_on.store(true);
            s.installed = inst;
            s.count = s.places = 0;
            s.caps = 0;
            reset();
            // 104 (s124-review 1): idle for many sweeps at a high frame rate but under 1 s: nothing; after 1 s: written
            fresh();
            on2();
            {
                int r = 0;
                for (int i = 0; i < 8; ++i) { g_tIdleMs += 20; r += IdleSweep(); }
                check(104, r == 0 && shown(fxMid, fxOv));
                g_tIdleMs += 1000;
                check(104, IdleSweep() == 4 && shown(O1, O2));
            }
            reset();
            // 105: the third-person sword's view changed while idle (fingerprint): its ray tracing left as it is (the
            // effect's false), depth and dither and the slot put back
            fresh();
            g_tSlots[idx(w3)][0] = O2;
            start(w3);
            call(kApply, fxP, w3, 0, fxMid);
            w3[0x103] = 3;
            check(105, sweeps(3) == 3 && slot(idx(w3), 0) == O2 && bits(w3) == 0);
            w3[0x103] = 1;
            s.count = s.places = 0;
            s.caps = 0;
            reset();
            // 106: a component whose outer is not a pawn with the list (unknown): nothing written, counted (its identity
            // includes the outer, so the effect starts with that outer)
            fresh();
            memcpy(fxP + kObjOuter, &w5, 8);
            on2();
            {
                const uint64_t u0 = g_idleUnknown.load();
                check(106, sweeps(5) == 0 && shown(fxMid, fxOv) && bits(w1) == 3 && g_idleUnknown.load() >= u0 + 5);
            }
            memcpy(fxP + kObjOuter, &pawn, 8);
            s.count = s.places = 0;
            s.caps = 0;
            reset();
            // 107: a re-cast listed between the first and the third idle sweep: the count starts again
            fresh();
            on2();
            check(107, sweeps(1) == 0);
            setList(el1, nullptr);
            check(107, sweeps(1) == 0);
            setList(nullptr, nullptr);
            check(107, sweeps(2) == 0 && shown(fxMid, fxOv) && sweeps(1) == 4 && shown(O1, O2));
            reset();
            // 108: another blueprint set custom depth (the effect's value) since: that flag forgotten, left on; dither back
            fresh();
            on2();
            bcall(kCd, otherBp, fnOther, w1, bc[1]);
            check(108, sweeps(3) == 3 && shown(O1, O2) && bits(w1) == 2);
            // 127-139: meshes made anew in the middle of an effect (the first-person clothing, when a ring or a weapon is
            // put on or taken off). A small game: a shirt's first-person mesh (two slots, instances made on its first mesh)
            // and its third-person one (two assets), one saved list for both (the first mesh's materials, taken at each
            // cast), new first-person meshes that wear what the old one wore, and a garbage collection that frees what
            // nothing holds. Twice: new meshes in the living actor, and (what the game does) a new actor each time, made by
            // the same child actor component.
            for (const bool newActor : {false, true}) {
                s.count = s.places = 0;
                s.caps = 0;
                s.rooted = 0;
                s.preGc = true;
                fresh();
                uint8_t* const clsAc = make(65, nullptr);  // ActorComponent, and a mesh class below it
                setName(clsAc, 317);
                uint8_t* const clsMc = make(66, nullptr);
                memcpy(clsMc + kStructSuper, &clsAc, 8);
                setName(clsMc, 318);
                uint8_t* const clsMid = make(67, nullptr);
                setName(clsMid, 71);
                static uint8_t cp[2][0x80], fcWeak[0x40];  // Actor.ParentComponent (weak) and ChildActorComponent.ChildActor
                const auto cprop = [&](int k, uint32_t name, uint8_t* fc, int32_t off) {
                    memset(cp[k], 0, sizeof cp[k]);
                    memcpy(cp[k] + kFieldClass, &fc, 8);
                    const NameId n{name, 0};
                    memcpy(cp[k] + kFieldName, &n, 8);
                    memcpy(cp[k] + kPropOffset, &off, 4);
                    return cp[k];
                };
                const NameId nWeak{322, 0};
                memcpy(fcWeak, &nWeak, 8);
                uint8_t* const clsActor = make(100, nullptr);
                setName(clsActor, 320);
                uint8_t* const pParent = cprop(0, 321, fcWeak, 0x120);
                memcpy(clsActor + kStructProps, &pParent, 8);
                uint8_t* const clsMaker = make(101, nullptr);  // the child actor component's class
                setName(clsMaker, 333);
                memcpy(clsMaker + kStructSuper, &clsAc, 8);
                uint8_t* const pChild = cprop(1, 323, fieldClasses[1], 0x128);
                memcpy(clsMaker + kStructProps, &pChild, 8);
                uint8_t* const clsShirt = make(68, nullptr);
                setName(clsShirt, 319);
                memcpy(clsShirt + kStructSuper, &clsActor, 8);
                uint8_t* const world = make(69, clsOther);
                uint8_t* const level = make(70, clsOther, world);
                uint8_t* const wearer = make(99, clsActor, level);  // the character: the two makers' owner
                uint8_t* const makerF = make(98, clsMaker, wearer);
                uint8_t* const makerT = make(97, clsMaker, wearer);
                setName(makerF, 334);
                setName(makerT, 335);
                const auto link = [&](uint8_t* maker, uint8_t* actor) {
                    int32_t weak[2] = {};
                    memcpy(&weak[0], maker + kObjIndex, 4);
                    weak[1] = 100 + weak[0];
                    memcpy(actor + 0x120, weak, 8);
                    memcpy(maker + 0x128, &actor, 8);
                };
                uint8_t* actF = make(71, clsShirt, level);  // the shirt's two actors, and another item's
                setName(actF, 330);
                uint8_t* const actT = make(72, clsShirt, level);
                setName(actT, 331);
                link(makerT, actT);
                uint8_t* const actB = make(73, clsOther, level);
                setName(actB, 332);
                constexpr int kM = 80, kMs = 8;  // the first-person meshes' places
                uint8_t* const tMesh = make(74, clsMc, actT);
                setName(tMesh, 340);
                uint8_t* const T0 = make(75, clsOther);
                uint8_t* const T1 = make(76, clsOther);
                uint8_t* const fxI[4] = {make(77, clsMid, fxP), make(78, clsMid, fxP), make(79, clsMid, fxP), make(88, clsMid, fxP)};
                for (int i = 0; i < 4; ++i) setName(fxI[i], 350 + i);
                uint8_t *O0 = nullptr, *OO1 = nullptr;  // the first-person instances (89, 90)
                uint8_t* fp = nullptr;                  // the first-person mesh now
                uint8_t* saved[2] = {};
                bool listOn = false;
                // (an object's place: also of one freed, whose bytes are overwritten)
                auto at = [&](const uint8_t* p) { return static_cast<int>(reinterpret_cast<const FakeObj*>(p) - g_tObjs); };
                auto fl = [&](uint8_t* p) { int32_t v = 0; memcpy(&v, items + kItemSize * at(p) + kItemFlags, 4); return v; };
                auto setFl = [&](uint8_t* p, int32_t v) { memcpy(items + kItemSize * at(p) + kItemFlags, &v, 4); };
                auto isRoot = [&](uint8_t* p) { return (fl(p) & kItemRootSet) != 0; };
                auto here = [&](int i) { uint8_t* p = nullptr; memcpy(&p, items + kItemSize * i, 8); return p != nullptr; };
                auto freeObj = [&](int i) { memset(items + kItemSize * i, 0, kItemSize); memset(g_tObjs[i].b, 0xDD, sizeof g_tObjs[i].b); };
                constexpr int32_t kDead = 1 << 29;
                auto newMesh = [&](int place) {
                    uint8_t* const m = make(place, clsMc, actF);
                    setFl(m, 0);
                    setName(m, 340);
                    return m;
                };
                constexpr int kA = 102, kAs = 8;  // the first-person actors' places (and 71)
                auto worn = [&](int i) {  // (a mesh still names this actor as its outer: not freed)
                    for (int m = kM; m < kM + kMs; ++m)
                        if (here(m) && Ptr(g_tObjs[m].b, kObjOuter) == g_tObjs[i].b) return true;
                    return false;
                };
                auto gone = [&] {  // the piece is taken off
                    setFl(fp, kDead);
                    if (!newActor) return;
                    setFl(actF, kDead);
                    memset(makerF + 0x128, 0, 8);
                };
                auto rebuild = [&](bool real, int place = -1) {  // the old mesh destroyed, a new one: wears the same, or its real ones
                    uint8_t* const old = fp;
                    uint8_t *a = slot(at(old), 0), *b = slot(at(old), 1);
                    setFl(old, fl(old) | kDead);
                    if (newActor) {
                        setFl(actF, fl(actF) | kDead);
                        setName(actF, 336);
                        int to = kA;
                        while (to < kA + kAs - 1 && here(to) && (!(fl(g_tObjs[to].b) & kDead) || worn(to))) ++to;
                        actF = make(to, clsShirt, level);
                        setFl(actF, 0);
                        setName(actF, 330);
                        link(makerF, actF);
                    }
                    for (int i = kM; place < 0 && i < kM + kMs; ++i)
                        if (!here(i)) place = i;
                    if (place == at(old)) freeObj(place);
                    fp = newMesh(place);
                    g_tSlots[place][0] = real ? O0 : a;
                    g_tSlots[place][1] = real ? OO1 : b;
                };
                auto gc = [&] {
                    PreGcHook();
                    for (int i : {89, 90}) {
                        if (!here(i)) continue;
                        uint8_t* const p = g_tObjs[i].b;
                        bool held = isRoot(p) || (listOn && (saved[0] == p || saved[1] == p));
                        for (uint8_t* m : {fp, tMesh}) held |= here(at(m)) && !(fl(m) & kDead) && (slot(at(m), 0) == p || slot(at(m), 1) == p);
                        if (!held) freeObj(i);
                    }
                    for (int i = kM; i < kM + kMs; ++i) {
                        if (!here(i) || !(fl(g_tObjs[i].b) & kDead)) continue;
                        bool held = false;
                        for (int o : {89, 90}) held |= here(o) && Ptr(g_tObjs[o].b, kObjOuter) == g_tObjs[i].b;
                        if (!held) freeObj(i);
                    }
                    for (int i = kA; i < kA + kAs; ++i)
                        if (here(i) && (fl(g_tObjs[i].b) & kDead) && !worn(i)) freeObj(i);
                };
                auto anew = [&] {  // a new shirt, nothing on
                    s.count = s.places = 0;
                    s.rooted = 0;
                    s.anyShown = false;
                    actF = make(71, clsShirt, level);
                    setName(actF, 330);
                    link(makerF, actF);
                    for (uint8_t* p : {world, level, actF, actT, actB, tMesh, wearer, makerF, makerT}) setFl(p, 0);
                    for (int i = kM; i < kM + kMs; ++i) freeObj(i);
                    fp = newMesh(kM);
                    O0 = make(89, clsMid, fp);
                    OO1 = make(90, clsMid, fp);
                    setName(O0, 360);
                    setName(OO1, 361);
                    setFl(O0, 0);
                    setFl(OO1, 0);
                    g_tSlots[kM][0] = O0;
                    g_tSlots[kM][1] = OO1;
                    g_tSlots[74][0] = T0;
                    g_tSlots[74][1] = T1;
                    listOn = false;
                    setList(nullptr, nullptr);
                    fxP[0x180] = 0;
                };
                auto cast = [&](int k, bool tFirst = false) {  // the list emptied and taken anew, the instances of effect k put on
                    uint8_t* const first = tFirst ? tMesh : fp;
                    saved[0] = slot(at(first), 0);
                    saved[1] = slot(at(first), 1);
                    listOn = true;
                    setList(el1, nullptr);
                    for (uint8_t* m : {fp, tMesh})
                        for (int i = 0; i < 2; ++i) call(kApply, fxP, m, i, fxI[2 * k + i]);
                };
                auto restore = [&](bool tFirst = false) {
                    for (uint8_t* m : {tFirst ? tMesh : fp, tFirst ? fp : tMesh})
                        for (int i = 0; i < 2; ++i) call(kRemove, fxP, m, i, saved[i]);
                };
                auto off = [&] { setList(nullptr, nullptr); fxP[0x180] = 1; };  // the last effect fades out
                auto ended = [&] { fxP[0x180] = 0; listOn = false; };
                auto sw = [&](int n) { for (int i = 0; i < n; ++i) { g_tIdleMs += 200; SweepRooted(); } };
                auto real = [&] { return slot(at(fp), 0) == O0 && slot(at(fp), 1) == OO1 && slot(74, 0) == T0 && slot(74, 1) == T1; };
                auto rootSum = [&] { int n = 0; for (int i = 0; i < s.count; ++i) n += s.e[i].rooted ? 1 : 0; return n; };

                // 127: the ring, Invisibility over it, the mesh made anew as the ring comes off: the list holds the ring's
                // instances; collections and many sweeps in between: every slot gets its own material, nothing stays held
                const uint64_t ar0 = g_againRemove.load();
                anew();
                cast(0);
                check(127, s.count == 4 && s.rooted == 2 && isRoot(O0) && isRoot(OO1));
                cast(1);
                gc();
                off();
                rebuild(false);
                sw(20);
                gc();
                check(127, here(89) && here(90) && s.rooted == 2 && s.count == 4);
                restore(true);
                ended();
                check(127, real() && s.rooted == 0 && s.count == 0 && !isRoot(O0) && g_againRemove.load() == ar0 + 2);
                gc();
                check(127, here(89) && here(90) && real());
                // 128: one effect, the mesh made anew before the restore, the third-person mesh restored first: the list's
                // first-person instances are not left on it
                cast(0);
                rebuild(false);
                gc();
                off();
                restore(true);
                ended();
                check(128, real() && s.rooted == 0 && s.count == 0);
                // 129: the instances' first mesh is long gone now: their slots stay followed and held through sweeps and
                // collections, and the next overlap ends right too
                cast(0);
                const uint64_t un0 = g_untracked.load();
                sw(40);
                gc();
                check(129, s.count == 4 && s.rooted == 2 && isRoot(O0) && isRoot(OO1));
                cast(1);
                check(129, g_untracked.load() == un0);
                off();
                restore();
                ended();
                check(129, real() && s.rooted == 0 && s.count == 0);
                // 130: the new mesh wears the instances and is switched again: the piece's original stays (one hold each)
                cast(0);
                rebuild(false);
                sw(4);
                const uint64_t aa0 = g_againApply.load();
                cast(1);
                check(130, g_againApply.load() == aa0 + 2 && s.count == 4 && s.rooted == 2 && rootSum() == 2 && g_untracked.load() == un0);
                off();
                restore();
                ended();
                check(130, real() && s.rooted == 0 && s.count == 0);
                // 131: the new mesh wears its real materials: switched again, they are its originals; restored without that,
                // from a list of instances and with nothing remembered: they stay
                cast(0);
                rebuild(true);
                cast(1);
                check(131, s.count == 4 && s.rooted == 2);
                off();
                restore();
                ended();
                check(131, real() && s.rooted == 0 && s.count == 0);
                cast(0);
                cast(1);
                rebuild(true);
                for (int i = s.count - 1; i >= 0; --i)
                    if (!Alive(s.e[i].comp)) Forget(&s.e[i]);
                const uint64_t ks0 = g_keptShown.load();
                off();
                restore();
                ended();
                check(131, real() && g_keptShown.load() == ks0 + 2 && s.count == 0);
                // ... and new materials on it (another look of the piece) are its originals from then on
                anew();
                cast(0);
                rebuild(true);
                g_tSlots[at(fp)][0] = T1;
                cast(1);
                cast(0);
                off();
                restore();
                ended();
                check(131, slot(at(fp), 0) == T1 && slot(at(fp), 1) == OO1 && slot(74, 0) == T0 && s.rooted == 0 && s.count == 0);
                anew();
                // 132: the piece taken off (its mesh destroyed, no new one) and the effect ends: held while the effect is on,
                // let go a second after its end, not before
                cast(0);
                gone();
                sw(30);
                gc();
                check(132, s.rooted == 2 && s.count == 4 && here(89));
                off();
                sw(30);
                check(132, s.rooted == 2);
                ended();
                sw(4);
                check(132, s.rooted == 2);
                const uint64_t we0 = g_waitEnded.load();
                sw(4);
                check(132, s.rooted == 0 && s.count == 2 && g_waitEnded.load() == we0 + 2 && !isRoot(O0) && !isRoot(OO1));
                gc();
                check(132, !here(89) && !here(90) && !here(kM));  // (freed: the instances and the mesh they were made on)
                // 133: the component that makes it destroyed with it, then the level, then the world, each while waiting and while the new mesh
                // wears instances whose first mesh is gone: let go before the very next collection
                for (int what = 0; what < 6; ++what) {
                    anew();
                    if (what & 1) rebuild(true);  // (the first mesh gone before the effect: the entry's own mesh lives)
                    cast(0);
                    if (!(what & 1)) gone();
                    sw(2);
                    check(133, s.rooted == 2);
                    uint8_t* const goes = what / 2 == 0 ? makerF : what / 2 == 1 ? level : world;
                    setFl(goes, kDead);
                    if (what & 1) setFl(fp, kDead);
                    const uint64_t pre0 = g_releasedPreGc.load();
                    gc();
                    check(133, s.rooted == 0 && !isRoot(O0) && !isRoot(OO1) && g_releasedPreGc.load() == pre0 + 2);
                }
                // ... and an original on another actor's piece (the first-person instance on the third-person mesh, as an
                // earlier leftover): its own piece goes, the one that shows it stays and takes the hold over; then the level
                anew();
                g_tSlots[74][0] = O0;
                cast(0);
                check(133, s.count == 4 && s.rooted == 2);
                gone();
                sw(1);
                check(133, s.rooted == 2);
                setFl(actF, kDead);
                setFl(makerF, kDead);
                gc();
                check(133, s.rooted == 1 && isRoot(O0) && !isRoot(OO1) && s.count == 2);
                setFl(level, kDead);
                gc();
                check(133, s.rooted == 0 && !isRoot(O0) && s.places == s.count);
                // 134: another actor's mesh of the same name is another piece: the game's write stays
                anew();
                cast(0);
                setFl(fp, kDead);
                uint8_t* const mB = make(91, clsMc, actB);
                setName(mB, 340);
                g_tSlots[91][0] = fxI[0];
                call(kRemove, fxP, mB, 0, fxI[2]);
                check(134, slot(91, 0) == fxI[2] && s.count == 4 && s.rooted == 2);
                // ... and so is one of another status-effect component
                g_tSlots[91][0] = fxI[0];
                fp = newMesh(kM + 1);
                g_tSlots[kM + 1][0] = fxI[0];
                call(kRemove, fxH, fp, 0, fxI[2]);
                check(134, slot(kM + 1, 0) == fxI[2] && s.count == 4);
                // ... and a gone mesh of another item's: its original written on this piece is the game's own choice
                g_tSlots[91][0] = T1;
                call(kApply, fxP, mB, 0, fxI[0]);
                call(kRemove, fxP, mB, 0, O0);
                check(134, slot(91, 0) == O0);
                g_tSlots[91][0] = nullptr;
                // 135: the new mesh at the old one's address
                anew();
                rebuild(true);  // (the instances' own first mesh is not the one that goes)
                cast(0);
                cast(1);
                const int32_t serial2 = 9001;
                off();
                rebuild(false, at(fp));
                memcpy(items + kItemSize * at(fp) + kItemSerial, &serial2, 4);
                check(135, Find(fp, 0) == nullptr && s.count == 4);
                restore();
                ended();
                check(135, real() && s.rooted == 0 && s.count == 0);
                // 136: a destroyed outer that is neither a component nor an actor, or one already being freed: not held on
                anew();
                cast(0);
                memcpy(fp + kObjClass, &clsOther, 8);
                memcpy(O0 + kObjOuter, &fp, 8);
                setFl(fp, kDead);
                sw(1);
                check(136, s.rooted == 0 && !isRoot(O0) && !isRoot(OO1));
                anew();
                cast(0);
                setFl(fp, 1 << 28);
                sw(1);
                check(136, s.rooted == 0 && !isRoot(O0) && !isRoot(OO1));
                // 137: the key off while waiting; a component whose owner has no effect list (a weapon): waits one second
                anew();
                cast(0);
                gone();
                g_on.store(false);
                gc();
                check(137, s.rooted == 0 && s.count == 0 && !isRoot(O0));
                g_on.store(true);
                anew();
                memcpy(fxP + kObjOuter, &w5, 8);
                cast(0);
                gone();
                sw(4);
                check(137, s.rooted == 2);
                sw(4);
                check(137, s.rooted == 0);
                memcpy(fxP + kObjOuter, &pawn, 8);
                // ... and nothing held at all (originals from the game's files): given up the same way
                anew();
                s.preGc = false;
                cast(0);
                gone();
                sw(12);
                check(137, s.rooted == 0 && s.count == 4);
                ended();
                setList(nullptr, nullptr);
                sw(8);
                check(137, s.count == 2);
                s.preGc = true;
                // 138: ActorComponent's or Actor's name missing (renamed by an update): an original with such a destroyed
                // outer is not held
                anew();
                s.compName = NameId{};
                cast(0);
                gone();
                sw(1);
                check(138, s.rooted == 0);
                s.compName = NameId{317, 0};
                anew();
                s.actorName = NameId{};
                cast(0);
                gone();
                sw(1);
                check(138, s.rooted == (newActor ? 0 : 2));
                s.actorName = NameId{320, 0};
                // 139: 1000 mixed rounds of the two effects, new meshes, sweeps and collections: each time all are off every
                // slot shows its own material; never more than the two holds, none at rest
                anew();
                {
                    uint32_t rng = 12345;
                    auto dice = [&](uint32_t n) { rng = rng * 1664525u + 1013904223u; return (rng >> 16) % n; };
                    bool ok = true, onA = false, onB = false;
                    int most = 0, least = 9, mostEntries = 0, rests = 0;
                    for (int round = 0; round < 1000 && ok; ++round) {
                        switch (dice(6)) {
                        case 0:  // the ring on or off
                        case 1: {  // Invisibility on or its end
                            bool& mine = dice(2) ? onA : onB;
                            mine = !mine;
                            if (dice(3) == 0) rebuild(false);
                            if (mine) {
                                cast(&mine == &onA ? 0 : 1, dice(2) != 0);
                            } else if (onA || onB) {  // the other one goes on: with or without a restore between
                                if (dice(2)) restore(dice(2) != 0);
                                cast(onA ? 0 : 1, dice(2) != 0);
                            } else {
                                off();
                                if (dice(3) == 0) rebuild(false);
                                if (dice(2)) { sw(3); gc(); }
                                restore(dice(2) != 0);
                                if (dice(4) == 0) restore(dice(2) != 0);  // (the end restores once more)
                                ended();
                                ++rests;
                                ok = real() && s.rooted == 0;
                            }
                            break;
                        }
                        case 2: rebuild(false); break;
                        case 3: gc(); break;
                        default: sw(1 + static_cast<int>(dice(12))); break;
                        }
                        int waitNow = 0, places = 0;
                        for (int i = kM; i < kM + kMs; ++i) places += here(i) ? 1 : 0;
                        if (places >= kMs - 3) gc();  // (a round makes up to three meshes)
                        for (int i = 0; i < s.count; ++i) waitNow += Alive(s.e[i].comp) ? 0 : 1;
                        ok = ok && here(89) && here(90) && rootSum() == s.rooted && waitNow <= 2;
                        if (onA || onB) least = s.rooted < least ? s.rooted : least;
                        most = s.rooted > most ? s.rooted : most;
                        mostEntries = s.count > mostEntries ? s.count : mostEntries;
                    }
                    check(139, ok && rests > 40);
                    check(139, most == 2 && least == 2 && mostEntries == 4);
                }
                s.count = s.places = 0;
                s.rooted = 0;
                s.anyShown = false;
                setList(nullptr, nullptr);
            }
            s.count = s.places = 0;
            s.caps = 0;
            g_tIdleMs = -1;
            g_tSlots[idx(w1)][1] = nullptr;
            uint8_t* const noPawn = nullptr;
            memcpy(fxP + kObjOuter, &noPawn, 8);
            memcpy(clsBpc + kStructProps, &noPawn, 8);
            fresh();
            g_idle = IdleState{};
            reset();
        }
        // 110-126: SwitchLookApplyFix (GitHub #107): a switch effect's fade-in that ended without "Apply All MID Data"
        {
            static uint8_t mp[5][0x80];
            memset(mp, 0, sizeof mp);
            auto mprop = [&](int k, uint32_t name, uint8_t* fc, int32_t off, uint8_t* next, uint8_t mask) {
                uint8_t* const p = mp[k];
                memcpy(p + kFieldClass, &fc, 8);
                memcpy(p + kFieldNext, &next, 8);
                const NameId n{name, 0};
                memcpy(p + kFieldName, &n, 8);
                memcpy(p + kPropOffset, &off, 4);
                p[kBoolByteMask] = mask;
                p[kBoolFieldMask] = mask;
                return p;
            };
            auto setFlags = [&](int i, int32_t f) { memcpy(items + kItemSize * i + kItemFlags, &f, 4); };
            // the component: fading +0x180, starting +0x181, fade-in +0x182 (bit 2), switch wanted +0x183, form +0x188
            uint8_t* const pForm2 = mprop(4, 312, fieldClasses[1], 0x188, nullptr, 0);
            uint8_t* const pWant = mprop(3, 311, bfc[0], 0x183, pForm2, 1);
            uint8_t* const pIn = mprop(2, 310, bfc[0], 0x182, pWant, 2);
            uint8_t* const pStart2 = mprop(1, 86, bfc[0], 0x181, pIn, 1);
            uint8_t* const pFade2 = mprop(0, 85, bfc[0], 0x180, pStart2, 1);
            memcpy(clsBpc + kStructProps, &pFade2, 8);
            // the blueprint class's functions: remove, apply, the tick; the child class (fxP's) has its own tick.
            // Func = the stand-in script runner
            uint8_t* const fnTick = make(63, nullptr, clsBpc);
            setName(fnTick, 313);
            uint8_t* const fnTickChild = make(61, nullptr, clsChild);
            setName(fnTickChild, 313);
            const void* const runner = reinterpret_cast<void*>(&TestMissTick);
            memcpy(fnTick + kFnFunc, &runner, 8);
            memcpy(fnTickChild + kFnFunc, &runner, 8);
            memcpy(clsBpc + kStructChildren, &fnRemove, 8);
            memcpy(fnRemove + kFieldNextObj, &fnApply, 8);
            memcpy(fnApply + kFieldNextObj, &fnTick, 8);
            memcpy(clsChild + kStructChildren, &fnTickChild, 8);
            // the fade value setter: one float parameter `Value` at 0
            static uint8_t fadeProp[0x80], floatClass[0x40];
            memset(fadeProp, 0, sizeof fadeProp);
            memset(floatClass, 0, sizeof floatClass);
            uint8_t* const fnFade = make(64, nullptr, clsBpc);
            {
                const NameId nFn{314, 0}, nVal{315, 0}, nFloat{316, 0};
                uint8_t* const fcp = floatClass;
                uint8_t* const pp = fadeProp;
                memcpy(floatClass, &nFloat, 8);
                memcpy(fadeProp + kFieldClass, &fcp, 8);
                memcpy(fadeProp + kFieldName, &nVal, 8);
                memcpy(fnFade + kObjName, &nFn, 8);
                memcpy(fnFade + kStructProps, &pp, 8);
                fnFade[kFnNumParms] = 1;
                const uint16_t four = 4;
                memcpy(fnFade + kFnParmsSize, &four, 2);
                memcpy(fnTick + kFieldNextObj, &fnFade, 8);
            }
            g_tFadeFn = fnFade;
            uint8_t* const form = make(62, clsOther);
            uint8_t* const actor = O3;  // (any live object; the fake table has no free row left)
            memcpy(fxP + kObjOuter, &actor, 8);  // (before the first watch: the component's identity includes its outer)
            memcpy(fxH + kObjOuter, &actor, 8);  // (the horse's too: a component always has its actor, MissEffectOn asks for it)
            const MissState msKeep = g_ms;
            const bool missWas = g_missOn.load();
            g_idle = IdleState{};
            g_ms = MissState{};
            g_ms.pe = &TestMissPe;
            g_ms.test = true;
            for (MissWatch& w : g_miss) w = MissWatch{};
            s.count = s.places = 0;
            s.caps = 0;
            g_tIdleMs = 100000;
            std::function<void(uint8_t*)> peDo, tickDo;
            g_tPeDo = &peDo;
            g_tTickDo = &tickDo;
            auto state = [&](uint8_t* fx, bool fading, bool starting, bool in, bool want, uint8_t* f) {
                fx[0x180] = fading;
                fx[0x181] = starting;
                fx[0x182] = in ? 2 : 0;
                fx[0x183] = want;
                memcpy(fx + 0x188, &f, 8);
            };
            auto zero = [&] {
                g_missFades = 0; g_missNormal = 0; g_missCalls = 0; g_missWrote = 0; g_missEnded = 0; g_missGaveUp = 0;
                g_missFull = 0; g_missUnknown = 0; g_missGone = 0;
                g_tPeCalls = 0;
                g_tFadeCalls = 0;
                g_tFadeValue = -1.0f;
                g_tTickCalls = 0;
                for (MissWatch& w : g_miss) w = MissWatch{};
                g_ms.count = 0;
                g_ms.blindUntil = 0;
                g_tSlots[idx(w1)][0] = O1;
                s.count = s.places = 0;
                s.caps = 0;
                tickDo = nullptr;
                peDo = nullptr;
                state(fxP, false, false, false, false, nullptr);
                state(fxH, false, false, false, false, nullptr);
            };
            auto funcOf = [&](uint8_t* fn) { void* f = nullptr; memcpy(&f, fn + kFnFunc, 8); return f; };
            void* const hook = reinterpret_cast<void*>(&MissTickHook);
            // a tick as the engine runs it: through the function's Func, the frame's node = that function
            auto tick = [&](uint8_t* fx, uint8_t* fn) {
                memset(frame, 0, sizeof frame);
                memcpy(frame + kFrameNode, &fn, 8);
                memcpy(frame + kFrameObject, &fx, 8);
                reinterpret_cast<ExecFn>(funcOf(fn))(fx, frame, nullptr);
            };
            auto create = [&](uint8_t* fx) {  // the start's custom depth and dither on a mesh
                bcall(kCd, fx, fnCreate, w1, bc[1]);
                bcall(kDither, fx, fnCreate, w1, bc[1]);
            };
            // 110: not installed: a component's call leaves the ticks alone; installed: the horse's component (the
            // blueprint class) hooks that class's tick, the player's (a child class) its own too; the ticks still reach
            // the script runner; a tick without the fading flag begins no watch
            zero();
            g_missOn.store(true);
            call(kApply, fxH, w1, 0, C1);
            check(110, funcOf(fnTick) == runner && g_ms.ticks == 0);
            g_ms.installed = true;
            call(kApply, fxH, w1, 0, C1);
            check(110, g_ms.ticks == 1 && funcOf(fnTick) == hook && funcOf(fnTickChild) == runner && g_ms.applyFn == fnApply &&
                           g_ms.fadeFn == fnFade);
            call(kApply, fxP, w1, 0, C1);
            check(110, g_ms.ticks == 2 && funcOf(fnTickChild) == hook && g_ms.tick[1].fn == fnTickChild && g_ms.tick[1].orig == &TestMissTick);
            call(kApply, fxP, w1, 0, C1);
            check(110, g_ms.ticks == 2);
            zero();
            tick(fxP, fnTickChild);
            tick(fxH, fnTick);
            check(110, g_tTickCalls == 2 && g_ms.count == 0);
            // 111: a normal fade-in: watched from its first tick, the game's apply in a middle tick, ended at a frame's
            // end: no call
            zero();
            state(fxP, true, false, true, true, form);
            tick(fxP, fnTickChild);
            check(111, g_ms.count == 1 && g_missFades.load() == 1);
            MissFrameEnd();
            tickDo = [&](uint8_t* c) { call(kApply, c, w1, 0, fxMid); };
            tick(fxP, fnTickChild);
            MissFrameEnd();
            check(111, g_ms.count == 1 && g_tPeCalls == 0);
            state(fxP, false, false, true, true, form);
            MissFrameEnd();
            check(111, g_tTickCalls == 2 && g_ms.count == 0 && g_tPeCalls == 0 && g_tFadeCalls == 0 && g_missNormal.load() == 1 &&
                           g_missCalls.load() == 0);
            // 112: the fade-in ends without the apply (the long frame): the component's own function called once at that
            // frame's end, its SetMaterial call followed as the game's; nothing more at the next
            zero();
            state(fxP, true, false, true, true, form);
            tick(fxP, fnTickChild);
            MissFrameEnd();
            tickDo = [&](uint8_t* c) { c[0x180] = 0; };
            tick(fxP, fnTickChild);
            peDo = [&](uint8_t* c) { call(kApply, c, w1, 0, fxMid); };
            MissFrameEnd();
            check(112, g_tPeCalls == 1 && g_tPeObj == fxP && g_tPeFn == fnApply && g_missCalls.load() == 1 && g_missWrote.load() == 1 &&
                           g_ms.count == 0 && slot(idx(w1), 0) == fxMid && s.count == 1);
            check(112, g_tFadeCalls == 1 && g_tFadeValue == 1.0f);  // then the fade value's end, once
            MissFrameEnd();
            check(112, g_tPeCalls == 1 && g_tFadeCalls == 1);
            // 113: the fade's first tick is its last (start and end inside one long frame), on the blueprint class's own tick
            zero();
            state(fxH, true, false, true, true, form);
            tickDo = [&](uint8_t* c) { c[0x180] = 0; };
            tick(fxH, fnTick);
            MissFrameEnd();
            check(113, g_tPeCalls == 1 && g_tPeObj == fxH && g_missCalls.load() == 1 && g_missWrote.load() == 0);
            // 114: the fade that ended was a fade-out, the switch is not wanted, or no form: no call
            for (int v = 0; v < 3; ++v) {
                zero();
                state(fxP, true, false, v != 0, v != 1, v != 2 ? form : nullptr);
                tick(fxP, fnTickChild);
                fxP[0x180] = 0;
                MissFrameEnd();
                check(114, g_tPeCalls == 0 && g_tFadeCalls == 0 && g_missEnded.load() == 1 && g_ms.count == 0);
            }
            // 115: the form is being destroyed: no call; the component's actor is: the watch dropped
            zero();
            state(fxP, true, false, true, true, form);
            tick(fxP, fnTickChild);
            fxP[0x180] = 0;
            kill(62);
            MissFrameEnd();
            setFlags(62, 0);
            check(115, g_tPeCalls == 0 && g_missEnded.load() == 1);
            state(fxP, true, false, true, true, form);
            tick(fxP, fnTickChild);
            fxP[0x180] = 0;
            kill(idx(O3));
            MissFrameEnd();
            setFlags(idx(O3), 0);
            check(115, g_tPeCalls == 0 && g_ms.count == 0);
            // 116: an apply seen, then a restore (the fade turned into a fade-out and back): the restore unmarks it, a
            // fade-in ending after that without a new apply gets the call
            zero();
            state(fxP, true, false, true, true, form);
            tickDo = [&](uint8_t* c) { call(kApply, c, w1, 0, fxMid); };
            tick(fxP, fnTickChild);
            tickDo = [&](uint8_t* c) { call(kRemove, c, w1, 0, O1); };
            tick(fxP, fnTickChild);
            fxP[0x180] = 0;
            MissFrameEnd();
            check(116, g_tPeCalls == 1);
            // 117: the start's sign (custom depth / dither from Create Invisibility Data): watched while starting; a fade
            // that came and went between two frame ends without a tick is judged kMissLateMs after the sign, not before
            zero();
            state(fxP, false, true, true, true, form);
            create(fxP);
            check(117, g_ms.count == 1 && g_missFades.load() == 1);
            MissFrameEnd();
            state(fxP, false, false, true, true, form);
            MissFrameEnd();
            check(117, g_tPeCalls == 1);
            zero();
            state(fxP, false, false, true, true, form);
            create(fxP);
            MissFrameEnd();
            g_tIdleMs += kMissLateMs - 1;
            MissFrameEnd();
            check(117, g_tPeCalls == 0 && g_ms.count == 1);
            g_tIdleMs += 2;
            MissFrameEnd();
            check(117, g_tPeCalls == 1 && g_ms.count == 0);
            // the same calls from another function of the blueprint, from another blueprint, and the ray-tracing setter: no sign
            zero();
            bcall(kCd, fxP, fnUber, w1, bc[1]);
            bcall(kCd, otherBp, fnCreate, w1, bc[1]);
            bcall(kRt, fxP, fnCreate, w1, bc[1]);
            check(117, g_ms.count == 0 && g_missFades.load() == 0);
            // 118: the key switched on during a fade, or the table full: that fade's ticks begin no watch for a second
            zero();
            g_missOn.store(false);
            state(fxP, true, false, true, true, form);
            tick(fxP, fnTickChild);
            check(118, g_ms.count == 0 && g_tTickCalls == 1);
            g_ms.blindUntil = g_tIdleMs + kMissBlindMs;  // (what the live switch sets)
            g_missOn.store(true);
            tick(fxP, fnTickChild);
            fxP[0x180] = 0;
            MissFrameEnd();
            check(118, g_tPeCalls == 0 && g_missFades.load() == 0);
            g_tIdleMs += kMissBlindMs + 1;
            zero();
            for (int i = 0; i < kMissWatch; ++i) {
                g_miss[i].bpc = MakeRef(form);  // (any live object: the table's rows are in use)
                g_miss[i].since = g_tIdleMs;
            }
            g_ms.count = kMissWatch;
            state(fxP, true, false, true, true, form);
            tick(fxP, fnTickChild);
            check(118, g_missFull.load() == 1 && g_ms.count == kMissWatch && g_ms.blindUntil == g_tIdleMs + kMissBlindMs);
            // 119: off the game thread: the tick passes straight through, a start's sign is not taken; the key off while
            // watched: the watch emptied, no call
            zero();
            state(fxP, true, false, true, true, form);
            g_testGt.store(GetCurrentThreadId() + 1);
            tick(fxP, fnTickChild);
            create(fxP);
            g_testGt.store(GetCurrentThreadId());
            check(119, g_tTickCalls == 1 && g_ms.count == 0);
            tick(fxP, fnTickChild);
            fxP[0x180] = 0;
            g_missOn.store(false);
            MissFrameEnd();
            g_missOn.store(true);
            MissFrameEnd();
            check(119, g_ms.count == 0 && g_tPeCalls == 0);
            // 120: a watched component gone and another object at its address: not taken for it; still fading after
            // kMissGiveUpMs: given up
            zero();
            state(fxP, true, false, true, true, form);
            tick(fxP, fnTickChild);
            setName(fxP, 97);
            fxP[0x180] = 0;
            MissFrameEnd();
            setName(fxP, 0);
            check(120, g_tPeCalls == 0 && g_ms.count == 0);
            state(fxP, true, false, true, true, form);
            tick(fxP, fnTickChild);
            g_tIdleMs += kMissGiveUpMs + 1;
            MissFrameEnd();
            fxP[0x180] = 0;
            MissFrameEnd();
            check(120, g_tPeCalls == 0 && g_ms.count == 0 && g_missGaveUp.load() == 1);
            // 121: "Apply All MID Data" with a parameter (an update changed it): nothing hooked, nothing called
            zero();
            memcpy(fnTick + kFnFunc, &runner, 8);
            memcpy(fnTickChild + kFnFunc, &runner, 8);
            g_ms = MissState{};
            g_ms.pe = &TestMissPe;
            g_ms.test = true;
            g_ms.installed = true;
            fnApply[kFnNumParms] = 1;
            create(fxP);
            state(fxP, false, false, true, true, form);
            g_tIdleMs += kMissLateMs + 1;
            MissFrameEnd();
            check(121, g_ms.applyBad && g_ms.ticks == 0 && funcOf(fnTick) == runner && funcOf(fnTickChild) == runner && g_tPeCalls == 0);
            fnApply[kFnNumParms] = 0;
            // the same when the fade value setter's parameter is not a float
            g_ms = MissState{};
            g_ms.pe = &TestMissPe;
            g_ms.test = true;
            g_ms.installed = true;
            floatClass[0] ^= 1;
            create(fxP);
            g_tIdleMs += kMissLateMs + 1;
            MissFrameEnd();
            check(121, g_ms.applyBad && g_ms.ticks == 0 && funcOf(fnTick) == runner && g_tPeCalls == 0 && g_tFadeCalls == 0);
            floatClass[0] ^= 1;
            // 126: the blueprint class or a function of it gone or changed: nothing called, everything of it forgotten, looked
            // up again at the next call; a tick with our Func still reaches the script runner
            {
                g_ms = MissState{};
                g_ms.pe = &TestMissPe;
                g_ms.test = true;
                g_ms.installed = true;
                auto missed = [&] {  // up to the frame's end that finds the miss
                    zero();
                    create(fxP);
                    state(fxP, true, false, true, true, form);
                    MissFrameEnd();
                    fxP[0x180] = 0;
                };
                auto forgotten = [&] {
                    return g_tPeCalls == 0 && g_tFadeCalls == 0 && g_ms.count == 0 && g_ms.ticks == 0 && !g_ms.cls && !g_ms.applyFn &&
                           !g_ms.fadeFn;
                };
                auto repaired = [&] {
                    missed();
                    MissFrameEnd();
                    return g_tPeCalls == 1 && g_tFadeCalls == 1 && g_ms.cls == clsBpc && g_ms.ticks == 2 && funcOf(fnTick) == hook &&
                           funcOf(fnTickChild) == hook && g_ms.tick[0].orig == &TestMissTick && g_ms.tick[1].orig == &TestMissTick;
                };
                check(126, repaired());
                missed();
                kill(64);  // one function going
                MissFrameEnd();
                setFlags(64, 0);
                check(126, forgotten() && g_missUnknown.load() == 1);
                tick(fxP, fnTickChild);
                check(126, g_tTickCalls == 1);
                check(126, repaired());
                missed();
                memcpy(fnApply + kObjOuter, &clsOther, 8);  // another class's function at the address
                MissFrameEnd();
                memcpy(fnApply + kObjOuter, &clsBpc, 8);
                check(126, forgotten() && repaired());
                missed();  // the class seen is another than the one kept: the old watch goes, the new class is looked up
                g_ms.cls = clsOther;
                g_ms.clsRef = MakeRef(clsOther);
                create(fxH);
                check(126, g_ms.cls == clsBpc && g_ms.applyFn == fnApply && g_ms.ticks == 1 && g_ms.count == 1 &&
                               g_miss[0].bpc.p == fxH && g_ms.blindUntil == g_tIdleMs + kMissBlindMs);
                kill(0);  // the class itself going: nothing kept until it is there again
                create(fxH);
                check(126, forgotten());
                setFlags(0, 0);
                check(126, repaired());
                memcpy(fnTick + kFnFunc, &runner, 8);
                memcpy(fnTickChild + kFnFunc, &runner, 8);
            }
            // 122-125: the component's owner is a pawn with an effect list (StatusEffectsList): the call only while the list
            // holds an effect that switches materials
            {
                static uint8_t lp[3][0x80], lafc[0x40];
                static uint8_t* lData[4];
                memset(lp, 0, sizeof lp);
                memset(lafc, 0, sizeof lafc);
                const NameId nArr{90, 0};
                memcpy(lafc, &nArr, 8);
                auto lprop = [&](int k, uint32_t name, uint8_t* fc, int32_t off, uint8_t mask) {
                    uint8_t* const p = lp[k];
                    memcpy(p + kFieldClass, &fc, 8);
                    const NameId n{name, 0};
                    memcpy(p + kFieldName, &n, 8);
                    memcpy(p + kPropOffset, &off, 4);
                    p[kBoolByteMask] = mask;
                    p[kBoolFieldMask] = mask;
                    return p;
                };
                // (the rows 51-58 of the S-124 checks above, made anew: list +0x180, the entry's form +0x28, its flag +0x30)
                uint8_t* const clsPawn = make(51, nullptr);
                setName(clsPawn, 101);
                uint8_t* const pList = lprop(0, 87, lafc, 0x180, 0);
                memcpy(clsPawn + kStructProps, &pList, 8);
                uint8_t* const pawn = make(52, clsPawn);
                uint8_t* const clsEl = make(53, nullptr);
                setName(clsEl, 102);
                uint8_t* const pEntry = lprop(1, 88, fieldClasses[1], 0x28, 0);
                memcpy(clsEl + kStructProps, &pEntry, 8);
                uint8_t* const clsForm = make(55, nullptr);
                setName(clsForm, 103);
                uint8_t* const pCan = lprop(2, 89, bfc[0], 0x30, 1);
                memcpy(clsForm + kStructProps, &pCan, 8);
                uint8_t* const formSw = make(56, clsForm);
                formSw[0x30] = 1;
                uint8_t* const formLight = make(57, clsForm);
                formLight[0x30] = 0;
                uint8_t* const el1 = make(54, clsEl);
                memcpy(el1 + 0x28, &formSw, 8);
                uint8_t* const el2 = make(58, clsEl);
                memcpy(el2 + 0x28, &formLight, 8);
                auto setList = [&](uint8_t* a, uint8_t* b) {
                    int32_t n = 0;
                    if (a) lData[n++] = a;
                    if (b) lData[n++] = b;
                    uint8_t** const d = lData;
                    memcpy(pawn + 0x180, &d, 8);
                    memcpy(pawn + 0x188, &n, 4);
                };
                g_ms = MissState{};
                g_ms.pe = &TestMissPe;
                g_ms.test = true;
                g_ms.installed = true;
                g_idle = IdleState{};
                memcpy(fxP + kObjOuter, &pawn, 8);
                auto miss = [&] {  // a fade-in that ends without its switch
                    zero();
                    create(fxP);
                    state(fxP, true, false, true, true, form);
                    MissFrameEnd();
                    fxP[0x180] = 0;
                    MissFrameEnd();
                };
                setList(el2, el1);  // 122: a switching effect in the list, behind another one: called
                miss();
                check(122, g_tPeCalls == 1 && g_tFadeCalls == 1 && g_missCalls.load() == 1 && g_missGone.load() == 0);
                setList(el2, nullptr);  // 123: only another effect, or none, although `form` and the flag still stand: not called
                miss();
                check(123, g_tPeCalls == 0 && g_tFadeCalls == 0 && g_missGone.load() == 1 && g_missCalls.load() == 0 && g_ms.count == 0);
                setList(nullptr, nullptr);
                miss();
                check(123, g_tPeCalls == 0 && g_missGone.load() == 1);
                setList(el1, nullptr);  // 124: an entry being destroyed, a list that makes no sense: unknown, not called
                kill(54);
                miss();
                setFlags(54, 0);
                check(124, g_tPeCalls == 0 && g_missGone.load() == 0 && g_missUnknown.load() == 1);
                const int32_t bad = -1;
                memcpy(pawn + 0x188, &bad, 4);
                miss();
                check(124, g_tPeCalls == 0 && g_missUnknown.load() == 1);
                memcpy(fxP + kObjOuter, &none0, 8);  // no owner at all (not so in the game): nobody to ask, not called
                miss();
                check(124, g_tPeCalls == 0 && g_tFadeCalls == 0 && g_missGone.load() == 0 && g_missUnknown.load() == 1);
                setList(nullptr, nullptr);  // 125: an owner without the list (a weapon): called; its other answers as before
                memcpy(fxP + kObjOuter, &actor, 8);
                miss();
                check(125, g_tPeCalls == 1 && g_missGone.load() == 0 && g_missUnknown.load() == 0);
                check(125, BpcState(fxP) == -1);
                memcpy(fxP + kObjOuter, &pawn, 8);
                check(125, BpcState(fxP) == 1);
                setList(el1, nullptr);
                check(125, BpcState(fxP) == 0);
                setList(nullptr, nullptr);
                fxP[0x180] = 1;
                check(125, BpcState(fxP) == 0 && PawnListState(fxP) == 1);
                fxP[0x180] = 0;
            }
            g_tFadeFn = nullptr;
            memcpy(fnTick + kFieldNextObj, &none0, 8);
            zero();
            g_tPeDo = nullptr;
            g_tTickDo = nullptr;
            memcpy(fxP + kObjOuter, &none0, 8);
            memcpy(fxH + kObjOuter, &none0, 8);
            memcpy(clsBpc + kStructProps, &none0, 8);
            memcpy(clsBpc + kStructChildren, &none0, 8);
            memcpy(clsChild + kStructChildren, &none0, 8);
            memcpy(fnRemove + kFieldNextObj, &none0, 8);
            memcpy(fnApply + kFieldNextObj, &none0, 8);
            g_tSlots[idx(w1)][0] = O1;
            g_ms = msKeep;
            g_missOn.store(missWas);
            g_idle = IdleState{};
            g_tIdleMs = -1;
        }
        memcpy(rMat + kFieldNext, &none, 8);
        g_tSlots[idx(w1)][0] = nullptr;
        g_tSlots[idx(w3)][0] = nullptr;
        g_tSlots[idx(w5)][0] = nullptr;
        s.count = s.places = 0;
    }
    check(31, g_tExecCalls > 40);
    if (const int replay = SwitchLookReplayTest()) check(replay, false);  // 140-153

    g_on.store(wasOn);
    g_testGt.store(wasGt);
    g = *keep;
    g_idle = idleKeep;
    for (int i = 0; i < kIdleWatch; ++i) g_watch[i] = watchKeep[i];
    g_sweepNo = sweepKeep;
    g_idleRestored = 0;
    g_idleFlags = 0;
    g_idleLeft = 0;
    g_idleSweeps = 0;
    g_idleBusy = 0;
    g_idleIdle = 0;
    g_idleUnknown = 0;
    g_tIdleMs = -1;
    g_tObjs = nullptr;
    g_applies = 0;
    g_corrected = 0;
    g_aliased = 0;
    g_normal = 0;
    g_otherWrite = 0;
    g_untracked = 0;
    g_full = 0;
    g_otherBpc = 0;
    g_shape = 0;
    g_again = 0;
    g_rootedTotal = 0;
    g_rootFull = 0;
    g_releasedGone = 0;
    g_releasedShown = 0;
    g_releasedPreGc = 0;
    g_retaken = 0;
    g_handedOver = 0;
    for (int k = 0; k < kBits; ++k) {
        g_bitCaptured[k] = 0;
        g_bitRestored[k] = 0;
        g_bitCorrected[k] = 0;
        g_bitLeft[k] = 0;
        g_bitOther[k] = 0;
    }
    g_capFull = 0;
    g_againApply = 0;
    g_againRemove = 0;
    g_waitEnded = 0;
    g_keptShown = 0;
    g_stillOn = 0;
    g_stillOnSwept = 0;
    g_ownFile = 0;
    return fail;
}

}  // namespace opf
