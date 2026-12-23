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
//    component put on a slot stay known after its restore (ring of 1024): the saved list can still hold them, and a later
//    start of the same effect reuses that list without a new snapshot.
//  - A second restore of a slot already restored (a re-cast takes the look off, then the effect's end restores again from
//    the same saved list, no apply between): while the slot still shows the original that restore put back, a write of a
//    leftover instance or of another mesh's original becomes that original again (ring of the last 512 restores).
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
// Phase B (gh48b, 2026-12-07; design notes-gh48fix "Phase B design"): the effect's start also sets three flags of each mesh,
// and its restore writes them back wrongly, even after a single effect: bVisibleInRayTracing false (static meshes; switch
// and overlay starts), restored as true whatever it was (first-person weapons, hidden from ray tracing before, become
// visible to it); bRenderCustomDepth and bDoDither true (Create Invisibility Data sets them BEFORE it saves them), restored
// from the saved values, i.e. left on. The three setters' exec functions (by registered name and shape, entry detours, each
// on its own: one not found leaves that flag to the game) see the blueprint's calls: a start on a component that shows no
// status-effect instance (no slot and no overlay with a MaterialInstanceDynamic whose outer is a status-effect component)
// remembers the flag it showed before; a start over an effect keeps what was remembered (a second effect, or the key
// switched on mid-effect: nothing remembered, nothing changed). The restore (a ray-tracing call whose bool local holds true;
// "Remove Material Switch" with CompData's member: this call's parameter copy, never the saved list) has its argument set to
// the remembered value, one call as the stock restore makes it, only while the component still shows the effect's value
// (after a restore: the restored value) and, for ray tracing, the same view fingerprint (owner-no-see, only-owner-see,
// hidden, visible, cast shadow: a first/third-person switch during the effect leaves the stock write); any other blueprint
// write of the flag drops the remembered value. Equivalence: where the flag was what the restore writes, nothing changes.
#include "common.h"

#include <atomic>
#include <cstring>
#include <functional>
#include <memory>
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
// Script bytecode (UE 5.3 EExprToken): EX_LocalVariable 0x00 + FProperty* (8 bytes), EX_EndFunctionParms 0x16
constexpr uint8_t kExLocal = 0x00, kExEndParms = 0x16;
// EX_StructMemberContext 0x42 + member FProperty* + the struct expression (ScriptSerialization.h); FBoolProperty ByteOffset
// +0x71, ByteMask +0x72, FieldMask +0x73 (as guards/stuck_effect_look.cpp and persuasion_subtitle.cpp use them)
constexpr uint8_t kExStructMember = 0x42;
constexpr size_t kBoolByteOffset = 0x71, kBoolByteMask = 0x72, kBoolFieldMask = 0x73;

constexpr int kPlaced = 4;        // instances remembered per slot (the newest)
constexpr int kMaxEntries = 1024;  // mesh slots remembered at once (more: not followed, counted, logged once)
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
struct Entry {
    Ref comp;              // the mesh
    int32_t slot = 0;      // its material slot
    Ref by;                // the status-effect component that switched it
    Ref orig;              // what the slot showed before that component's first switch
    Ref placed[kPlaced];   // the instances that component has put on the slot since (newest last)
    int n = 0;
    bool reset = false;    // the slot was changed by something else while switched (its original taken anew)
    bool rooted = false;   // this entry put the original in UE's root set (kept from garbage collection until released)
    bool shown = false;    // its hold was released because the slot showed another material (taken again once it shows
                           // the original or a placed instance again)
};
struct Recent {           // an entry just restored (kept for the restores of the other meshes of the same pass)
    Ref by;
    Ref comp;
    int32_t slot = 0;
    Ref orig;
};
constexpr int kRecent = 512;
struct Former {           // an instance a component put on a slot, kept after that slot's restore: the blueprint's saved
                          // list can still hold it (a later start of the same effect reuses the list without a new snapshot)
    Ref by;
    Ref comp;
    int32_t slot = 0;
    Ref mid;
};
constexpr int kFormer = 1024;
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
struct Cap {                // one component's flags as they were before the effect (bit k of each mask = flag k)
    Ref comp;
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
    NameId bpcName, applyName, removeName, applyIdx, applyMat, removeIdx, removeMat, intName, objName, midName;
    int rooted = 0;        // entries with rooted == true
    bool preGc = false;    // our sweep runs in the pre-collection delegate (without it nothing is ever rooted)
    bool inPreGc = false;  // the sweep runs from the pre-collection delegate now (counted apart)
    bool anyShown = false; // some entry has `shown` (the sweep keeps running to take its hold again)
    uint32_t frame = 0;
    bool namesOk = false, namesLogged = false;
    Fn fn[3];
    // the remembered slots (game thread only)
    Entry e[kMaxEntries];
    int count = 0;
    Recent recent[kRecent];
    int recentNext = 0;
    Former former[kFormer];
    int formerNext = 0;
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
// The entry's character is going away: its mesh, the status-effect component, anything up either one's outer chain (owner,
// level, world)
bool OwnerGone(const Entry& e)
{
    return !Alive(e.comp) || !Alive(e.by) || ChainGone(e.comp.p) || ChainGone(e.by.p);
}
bool InPlaced(const Entry& e, const uint8_t* m);
// Kept originals are released (a kept material holds its outer chain: the mesh, the character, its level and world):
//  - and forgotten, when the original, anything up its outer chain, the mesh or the status-effect component (or their
//    chains) is gone or being destroyed;
//  - kept remembered but no longer held, when the slot shows neither the original nor one of the instances placed on it
//    (the game changed the slot: an outfit or appearance rebuilt; the restore then works as before the hold: the
//    original if it is still alive, else the game's write);
//  - all of them once the key is off.
// Every 16th frame while any are kept, and in the pre-collection delegate before every garbage collection's reachability
// analysis (so no hold of ours ever keeps a world or level alive through the collection that is meant to free it).
void SweepRooted()
{
    if (!g.rooted && !g.anyShown) return;
    if (!g_on.load(std::memory_order_relaxed)) {
        ReleaseAll();
        return;
    }
    // every entry's state first, held or not (review gh48rev3): a hold is handed over only to an entry of the same object
    // that is itself fine, never to one that is going or shows another material (else it would stay held through the very
    // collection this sweep runs for, or go back and forth between two changed slots)
    uint8_t st[kMaxEntries];  // 0 fine, 1 the slot shows another material, 2 gone or going
    bool held[kMaxEntries];
    for (int i = 0; i < g.count; ++i) {
        Entry& e = g.e[i];
        held[i] = e.rooted;
        if (OwnerGone(e) || Gone(e.orig.p) || ChainGone(e.orig.p)) {
            st[i] = 2;
            continue;
        }
        uint8_t* const cur = CurrentMaterial(e.comp.p, e.slot);
        st[i] = cur && cur != e.orig.p && !InPlaced(e, cur) ? 1 : 0;
    }
    bool anyShown = false;
    for (int i = 0; i < g.count; ++i) {
        Entry& e = g.e[i];
        if (e.rooted && st[i] != 0) {
            e.rooted = false;
            int to = -1;
            for (int k = 0; k < g.count && to < 0; ++k)
                if (k != i && st[k] == 0 && !g.e[k].rooted && SameRef(g.e[k].orig, e.orig)) to = k;
            if (to >= 0) {
                g.e[to].rooted = true;  // handed over: still held, not a release
                g.e[to].shown = false;  // (it holds now: nothing to take again; review gh48rev4 nit)
                ++g_handedOver;
            } else {
                --g.rooted;
                ClearRoot(e.orig);
                if (st[i] == 2) ++g_releasedGone; else ++g_releasedShown;
                if (g.inPreGc) ++g_releasedPreGc;
                if (st[i] == 1)  // every entry of this object may take it again once its slot is back
                    for (int k = 0; k < g.count; ++k)
                        if (st[k] != 2 && SameRef(g.e[k].orig, e.orig)) g.e[k].shown = true;
            }
        }
        if (e.shown && st[i] == 0 && !e.rooted) {  // the slot shows the original or a placed instance again: held again
            e.shown = false;
            RootOrig(&e);
            if (e.rooted) ++g_retaken;
        }
        if (e.shown && st[i] != 2) anyShown = true;
    }
    g.anyShown = anyShown;
    for (int i = g.count - 1; i >= 0; --i) {  // entries that held an original and are gone are forgotten
        if (st[i] != 2 || !held[i]) continue;
        g.e[i] = g.e[--g.count];
        st[i] = st[g.count];
        held[i] = held[g.count];
    }
}

// The entry of this live mesh's slot; an entry of a mesh gone since (another object at its address now) is dropped
Entry* Find(const uint8_t* comp, int32_t slot)
{
    for (int i = 0; i < g.count; ++i) {
        if (g.e[i].comp.p != comp || g.e[i].slot != slot) continue;
        if (Alive(g.e[i].comp)) return &g.e[i];
        Release(g.e[i]);
        g.e[i--] = g.e[--g.count];
    }
    return nullptr;
}
void Drop(Entry* e)
{
    const int i = static_cast<int>(e - g.e);
    if (i < 0 || i >= g.count) return;
    Release(g.e[i]);
    g.e[i] = g.e[--g.count];
}
void Sweep()
{
    for (int i = g.count - 1; i >= 0; --i)
        if (!Alive(g.e[i].comp) || !Alive(g.e[i].by)) {
            Release(g.e[i]);
            g.e[i] = g.e[--g.count];
        }
}
Entry* Insert()
{
    if (g.count * 4 >= kMaxEntries * 3) Sweep();
    if (g.count >= kMaxEntries) return nullptr;
    Entry* const e = &g.e[g.count++];
    *e = Entry{};
    return e;
}
bool InPlaced(const Entry& e, const uint8_t* m)
{
    if (!m) return false;
    for (int k = 0; k < e.n; ++k)
        if (e.placed[k].p == m && Alive(e.placed[k])) return true;
    return false;
}
bool PlacedAnywhere(const uint8_t* m)
{
    if (!m) return false;
    for (int i = 0; i < g.count; ++i)
        if (InPlaced(g.e[i], m)) return true;
    for (const Former& f : g.former)
        if (Is(f.mid, m)) return true;
    return false;
}
// Did this component put `m` on this slot before (an instance kept from an earlier, restored switch)?
bool FormerlyPlaced(const uint8_t* bpc, const uint8_t* comp, int32_t idx, const uint8_t* m)
{
    if (!m) return false;
    for (const Former& f : g.former)
        if (f.slot == idx && f.mid.p == m && f.by.p == bpc && f.comp.p == comp && Alive(f.mid) && Alive(f.by) && Alive(f.comp))
            return true;
    return false;
}
void Push(Entry* e, uint8_t* mat)
{
    if (!mat || InPlaced(*e, mat)) return;
    const Ref r = MakeRef(mat);
    if (!r.p) return;
    if (e->n == kPlaced) {
        memmove(e->placed, e->placed + 1, sizeof(Ref) * (kPlaced - 1));
        --e->n;
    }
    e->placed[e->n++] = r;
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

void Trace(const char*, const uint8_t*, int32_t, const uint8_t*, const uint8_t*, const uint8_t*) {}
void TraceWhy(const Ref&) {}

// "Apply All MID Data" is about to put `mat` on the slot
void OnApply(uint8_t* comp, uint8_t* bpc, int32_t idx, uint8_t* mat)
{
    ++g_applies;
    if (idx < 0 || idx > 255) return;
    uint8_t* const cur = CurrentMaterial(comp, idx);
    Entry* e = Find(comp, idx);
    if (e && !Is(e->by, bpc)) {
        if (Alive(e->by)) { ++g_otherBpc; Trace("apply other-bpc", comp, idx, mat, cur, bpc); return; }  // two status-effect components on one mesh: as the game does it
        Drop(e);
        e = nullptr;
    }
    if (e && InPlaced(*e, cur)) {  // a switch over its own switch: the original stays, the new instance is added
        Push(e, mat);
        Trace("apply over-own", comp, idx, mat, cur, bpc);
        return;
    }
    // the slot shows something this component did not put there: that is the slot's original now
    if (!cur || PlacedAnywhere(cur)) {  // none, or a status-effect instance of unknown origin: not followed
        if (e) Drop(e);
        ++g_untracked;
        Trace("apply untracked", comp, idx, mat, cur, bpc);
        return;
    }
    const Ref c = MakeRef(comp), b = MakeRef(bpc), o = MakeRef(cur);
    if (!c.p || !b.p || !o.p) {
        if (e) Drop(e);
        ++g_untracked;
        return;
    }
    const bool reset = e != nullptr;  // an entry of this component whose slot something else changed since
    if (!e) e = Insert();
    if (!e) {
        if (g_full++ == 0) Log("[switchlook] %d mesh slots followed at once: more are left as the game does them", kMaxEntries);
        return;
    }
    Release(*e);
    *e = Entry{};
    e->comp = c;
    e->slot = idx;
    e->by = b;
    e->orig = o;
    e->reset = reset;
    RootOrig(e);
    Push(e, mat);
    Trace("apply new-orig", comp, idx, mat, cur, bpc);
}

// Is `mat` what the same slot of ANOTHER mesh of this component showed before its switch (an entry now, or one restored
// just before)? The blueprint keeps one saved list per mesh NAME (MeshData), so of two meshes with one mesh asset (the
// first- and third-person body, an outfit piece and its first-person copy) the second gets the first one's materials back.
bool OtherMeshOriginal(const uint8_t* bpc, const uint8_t* comp, int32_t idx, const uint8_t* mat)
{
    if (!mat) return false;
    for (int i = 0; i < g.count; ++i) {
        const Entry& o = g.e[i];
        if (o.slot == idx && o.orig.p == mat && o.by.p == bpc && o.comp.p != comp && Alive(o.orig) && Alive(o.by) && Alive(o.comp))
            return true;
    }
    for (const Recent& r : g.recent)
        if (r.slot == idx && r.orig.p == mat && r.by.p == bpc && r.comp.p != comp && Alive(r.orig) && Alive(r.by) && Alive(r.comp))
            return true;
    return false;
}

// A restore of a slot that has no entry any more: the same component restored it before (a re-cast of the same effect
// takes the look off at once, and the effect's own end restores again from the same saved list). When the slot still
// shows the original that restore put back and the game would now write a leftover instance of that slot or another
// mesh's original of the same slot, the slot's own original is written again instead (else null: the game's write).
uint8_t* OnRemoveAgain(uint8_t* comp, uint8_t* bpc, int32_t idx, uint8_t* mat)
{
    const Recent* last = nullptr;
    for (int k = 1; k <= kRecent && !last; ++k) {
        const Recent& r = g.recent[(g.recentNext - k + kRecent) % kRecent];
        if (r.slot == idx && Is(r.by, bpc) && Is(r.comp, comp)) last = &r;
    }
    if (!last || !mat || mat == last->orig.p || !Alive(last->orig) || CurrentMaterial(comp, idx) != last->orig.p) {
        Trace("remove no-entry", comp, idx, mat, last ? last->orig.p : nullptr, bpc);
        return nullptr;
    }
    if (FormerlyPlaced(bpc, comp, idx, mat)) {
        const uint64_t n = ++g_corrected;
        ++g_again;
        if (LogDue())
            Log("[switchlook] repeat restore of slot %d on mesh %p would put back a status-effect instance (%p): the original it "
                "shows (%p) kept (%llu so far)", idx, comp, mat, last->orig.p, static_cast<unsigned long long>(n));
        Trace("remove again leftover", comp, idx, mat, last->orig.p, bpc);
        return last->orig.p;
    }
    if (OtherMeshOriginal(bpc, comp, idx, mat)) {
        const uint64_t n = ++g_aliased;
        ++g_again;
        if (LogDue())
            Log("[switchlook] repeat restore of slot %d on mesh %p would put back another mesh's original (%p): its own (%p) kept "
                "(%llu so far)", idx, comp, mat, last->orig.p, static_cast<unsigned long long>(n));
        Trace("remove again own", comp, idx, mat, last->orig.p, bpc);
        return last->orig.p;
    }
    Trace("remove no-entry", comp, idx, mat, last->orig.p, bpc);
    return nullptr;
}

void Retire(Entry* e);
// "Remove Material Switch" is about to write `mat` back: the remembered original instead when `mat` is the same
// component's own leftover instance on that slot, or another mesh's original of the same slot (else null: the game's
// write as it is)
uint8_t* OnRemove(uint8_t* comp, uint8_t* bpc, int32_t idx, uint8_t* mat)
{
    Entry* const e = Find(comp, idx);
    if (!e) return OnRemoveAgain(comp, bpc, idx, mat);
    if (!Is(e->by, bpc)) { Trace("remove no-entry", comp, idx, mat, nullptr, bpc); return nullptr; }
    uint8_t* sub = nullptr;
    if (mat == e->orig.p) {
        ++g_normal;
        Trace("remove normal", comp, idx, mat, e->orig.p, bpc);
    } else if ((InPlaced(*e, mat) || FormerlyPlaced(bpc, comp, idx, mat)) && Alive(e->orig) && Alive(e->comp)) {
        sub = e->orig.p;
        const uint64_t n = ++g_corrected;
        if (LogDue())
            Log("[switchlook] restore of slot %d on mesh %p would put back a status-effect instance (%p): its original (%p) put back "
                "instead (%llu so far)", idx, comp, mat, sub, static_cast<unsigned long long>(n));
        CrashEvent(kEvKey, reinterpret_cast<uint64_t>(comp), static_cast<uint64_t>(idx), 0, "switch look back");
    } else if (!e->reset && Alive(e->orig) && Alive(e->comp) && OtherMeshOriginal(bpc, comp, idx, mat)) {
        sub = e->orig.p;  // the same slot of another mesh of this component (one saved list for meshes of one name)
        const uint64_t n = ++g_aliased;
        if (LogDue())
            Log("[switchlook] restore of slot %d on mesh %p would put back another mesh's original (%p): its own (%p) put back "
                "instead (%llu so far)", idx, comp, mat, sub, static_cast<unsigned long long>(n));
        CrashEvent(kEvKey, reinterpret_cast<uint64_t>(comp), static_cast<uint64_t>(idx), 1, "switch look own");
    } else {
        ++g_otherWrite;
        Trace(InPlaced(*e, mat) ? "remove placed-but-orig-gone" : "remove other", comp, idx, mat, e->orig.p, bpc);
        TraceWhy(e->orig);
    }
    Retire(e);
    return sub;
}

// A slot restored (by the blueprint's restore, or by the idle sweep below): remembered as just restored (Recent), its
// instances stay known for the slot (Former), the entry goes
void Retire(Entry* e)
{
    const int32_t idx = e->slot;
    Recent& r = g.recent[g.recentNext];
    g.recentNext = (g.recentNext + 1) % kRecent;
    r.by = e->by;
    r.comp = e->comp;
    r.slot = idx;
    r.orig = e->orig;
    for (int k = 0; k < e->n; ++k) {  // its instances stay known for this slot (the saved list may still hold them)
        if (!Alive(e->placed[k])) continue;
        bool known = false;
        for (const Former& f : g.former)
            if (f.slot == idx && SameRef(f.mid, e->placed[k]) && SameRef(f.comp, e->comp) && SameRef(f.by, e->by)) known = true;
        if (known) continue;
        Former& f = g.former[g.formerNext];
        g.formerNext = (g.formerNext + 1) % kFormer;
        f.by = e->by;
        f.comp = e->comp;
        f.slot = idx;
        f.mid = e->placed[k];
    }
    Drop(e);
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
    for (Recent& r : g.recent) r = Recent{};
    for (Former& f : g.former) f = Former{};
    g.recentNext = 0;
    g.formerNext = 0;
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
// effect's values, the remembered ones stay (review s124-review 3: PlacedAnywhere is the signal that works in game).
bool UnderEffect(uint8_t* comp)
{
    for (int i = 0, nulls = 0; i < 64 && nulls < 4; ++i) {
        const uint8_t* const m = CurrentMaterial(comp, i);
        if (!m) {
            ++nulls;
            continue;
        }
        nulls = 0;
        if (PlacedAnywhere(m) || IsFxMid(m)) return true;
    }
    return g.overlayOff && HasSuper(Ptr(comp, kObjClass), g.overlayOwner) && IsFxMid(Ptr(comp, g.overlayOff));
}
Cap* FindCap(const uint8_t* comp)
{
    for (int i = 0; i < g.caps; ++i) {
        if (g.cap[i].comp.p != comp) continue;
        if (Alive(g.cap[i].comp)) return &g.cap[i];
        g.cap[i--] = g.cap[--g.caps];  // a component gone since (another object at its address now)
    }
    return nullptr;
}
Cap* AddCap(uint8_t* comp)
{
    if (g.caps >= kMaxCaps)
        for (int i = g.caps - 1; i >= 0; --i)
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
    return &c;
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
            // custom depth / dither after a seen start: the value before the effect always (the stock restore writes the
            // saved value, which the start saved after setting it, so the effect's value: any write between start and end
            // is overwritten either way); ray tracing: only while the component still shows the effect's value in the same
            // view. A repeat restore with no start between (a re-cast of the same effect; review gh48b S2, s124b): all
            // three only while the flag still shows the value the earlier restore wrote (ray tracing: in the same view);
            // a flag something else changed since is left to the game and forgotten
            const bool again = (cp->restored & m) != 0;
            const bool ok = again ? pre == val && (k != kRt || Fingerprint(comp) == cp->fp[kRt])
                                  : k != kRt || (pre == E && Fingerprint(comp) == cp->fp[kRt]);
            if (ok) {
                if (val != c.argVal) {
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
    if (under || (cp && (cp->have & m) && !(cp->restored & m) && pre == E && Fingerprint(comp) == cp->fp[k])) {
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
    cp->fp[k] = Fingerprint(comp);
    ++g_bitCaptured[k];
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
        if (!Alive(e.comp) || !Alive(e.orig)) continue;
        if (!InPlaced(e, CurrentMaterial(e.comp.p, e.slot))) continue;
        if (CallSetMaterial(e.comp.p, e.slot, e.orig.p)) ++n;
    }
    ReleaseAll();
    for (Recent& r : g.recent) r = Recent{};
    for (Former& f : g.former) f = Former{};
    g.recentNext = 0;
    g.formerNext = 0;
    for (int i = 0; i < g.caps; ++i) {
        Cap& cp = g.cap[i];
        if (!Alive(cp.comp)) continue;
        for (int k = 0; k < kBits; ++k) {
            const uint8_t m = static_cast<uint8_t>(1u << k);
            const BitLoc* const L = (cp.have & m) ? LocOf(k, cp.comp.p) : nullptr;
            uint8_t b = 0;
            if (!L || !Rd(cp.comp.p + L->byte, &b)) continue;
            const bool cur = (b & L->mask) != 0, val = (cp.val & m) != 0;
            if (cur == val || cur != kEffectValue[k] || (k == kRt && Fingerprint(cp.comp.p) != cp.fp[kRt])) continue;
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
constexpr int64_t kIdleMinMs = 1000;
constexpr const wchar_t* kIdleName[kIdleBools] = {L"MaterialSwitchIsFading", L"MaterialSwitch_EffectIsStarting"};
constexpr int kIdleNeed = 3, kIdleWatch = 64;
struct FieldAt {             // a reflected property found once: its offset and the class declaring it
    const uint8_t* owner = nullptr;
    uint32_t off = 0;
};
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
// 1: the component is idle (see above); 0: a switch is on, starting or fading; -1: unknown (anything not found or not
// readable, an owner without the list: no write)
int BpcState(const uint8_t* bpc)
{
    if (!IdleNames()) return -1;
    const uint8_t* const cls = Ptr(bpc, kObjClass);
    for (int k = 0; k < kIdleBools; ++k) {
        uint8_t b = 0;
        const NameId n = Lookup(kIdleName[k]);
        if (!cls || !n.valid() || !BoolOf(g_idle.loc[k], cls, n) || !Rd(bpc + g_idle.loc[k].byte, &b)) return -1;
        if (b & g_idle.loc[k].mask) return 0;
    }
    const uint8_t* const pawn = Ptr(bpc, kObjOuter);  // a component's outer: its actor
    if (!pawn || Gone(pawn) || !FieldOf(g_idle.list, Ptr(pawn, kObjClass), g_idle.listName, g_idle.arrayName)) return -1;
    const uint8_t* data = nullptr;
    int32_t num = -1;
    if (!Rd(pawn + g_idle.list.off, &data) || !Rd(pawn + g_idle.list.off + 8, &num) || num < 0 || num > 256 || (num && !data)) return -1;
    for (int32_t i = 0; i < num; ++i) {
        const uint8_t* el = nullptr;
        if (!Rd(data + 8 * i, &el) || !el || Gone(el) || !FieldOf(g_idle.form, Ptr(el, kObjClass), g_idle.formName, g.objName)) return -1;
        const uint8_t* const form = Ptr(el, g_idle.form.off);
        uint8_t b = 0;
        if (!form || Gone(form) || !BoolOf(g_idle.canSwitch, Ptr(form, kObjClass), g_idle.canName) || !Rd(form + g_idle.canSwitch.byte, &b))
            return -1;
        if (b & g_idle.canSwitch.mask) return 0;
    }
    return 1;
}
// Idle now and in the kIdleNeed - 1 sweeps before, and for at least kIdleMinMs (worked out once per component and sweep)
bool IdleSteady(const Ref& bpc)
{
    if (!Alive(bpc)) return false;
    IdleWatch* w = nullptr;
    IdleWatch* free = nullptr;
    for (IdleWatch& x : g_watch) {
        if (x.bpc.p && SameRef(x.bpc, bpc)) { w = &x; break; }
        if (!free && (!x.bpc.p || x.sweep + 1 < g_sweepNo)) free = &x;  // empty, or not seen in the last sweep
    }
    if (!w) {
        if (!free) return false;
        *free = IdleWatch{};
        free->bpc = bpc;
        w = free;
    }
    if (w->sweep != g_sweepNo) {
        const int st = BpcState(bpc.p);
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
        if (!Alive(e.comp) || !InPlaced(e, CurrentMaterial(e.comp.p, e.slot)) || !IdleSteady(e.by)) continue;
        if (!Alive(e.orig) || ChainGone(e.orig.p) || ChainGone(e.comp.p)) {
            ++g_idleLeft;
            continue;
        }
        if (!CallSetMaterial(e.comp.p, e.slot, e.orig.p)) continue;
        ++n;
        const uint64_t k = ++g_idleRestored;
        if (LogDue())
            Log("[switchlook] slot %d on mesh %p still showed a status-effect instance after its effect went without the "
                "component's end: its original (%p) put back (%llu so far)", e.slot, e.comp.p, e.orig.p, static_cast<unsigned long long>(k));
        Trace("idle restore", e.comp.p, e.slot, e.orig.p, nullptr, e.by.p);
        Retire(&e);
    }
    for (int i = 0; i < g.caps; ++i) {
        Cap& cp = g.cap[i];
        const uint8_t due = cp.have & ~cp.restored;
        if (!due || !cp.by.p || !Alive(cp.comp) || ChainGone(cp.comp.p) || !IdleSteady(cp.by)) continue;
        for (int k = 0; k < kBits; ++k) {
            const uint8_t m = static_cast<uint8_t>(1u << k);
            const BitLoc* const L = (due & m) ? LocOf(k, cp.comp.p) : nullptr;
            uint8_t b = 0;
            if (!L || !Rd(cp.comp.p + L->byte, &b)) continue;
            const bool cur = (b & L->mask) != 0, val = (cp.val & m) != 0;
            if (cur != kEffectValue[k] || (k == kRt && Fingerprint(cp.comp.p) != cp.fp[kRt])) continue;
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
// (`MaterialSwitchFade in(T) Fade Out(F)`), `ApplyMaterialSwitch` is set, `form` is a live object and the component, its
// actor and their outers are alive, the component's own "Apply All MID Data" is called once through ProcessEvent: the call
// the middle tick makes, with SwitchLookRestoreFix following its SetMaterial calls as usual; then its "Set Fade Value On
// All Material Switch MIDs" with 1.0, the fade's end (the fade ticks write the fade's progress into the effect's
// instances, and the tick that ends the fade writes none: after the long frame the instances hold the value of the last
// tick before it, 0 when that was the first, and the effect's material alone looks like the item's own). (The end is looked for at
// the frame's end, not in the tick: the player's own component ends its fade outside its tick.) Every other end drops the
// watch without a call (also kMissGiveUpMs without an end). A fade already running when the key is switched on (or when
// the table was full) is not judged: for kMissBlindMs after either, a tick begins no watch (a fade lasts 0.2 s).
// The same end without the switch is also reached with no long frame at all when one switch effect replaces another on
// the player's own component (Invisibility cast with Chameleon on, and its end: the old effect's fade-out, then a fade-in
// that ends 0.16 s later without the call, and the body keeps the old effect's instances while the weapons get the new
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
    const uint8_t* applyFn = nullptr;   // its "Apply All MID Data"
    const uint8_t* fadeFn = nullptr;    // its "Set Fade Value On All Material Switch MIDs" (one float)
    bool applyBad = false;              // either is not the script function expected: nothing is ever hooked or called
    MissTick tick[kMissClasses];
    int ticks = 0;
    bool readLogged = false, classFull = false;
    bool test = false;                  // self-test: a Func outside the game's code is accepted, the class lines not logged
    int64_t blindUntil = 0;             // a tick begins no watch before this (ms clock)
    const uint8_t* calling = nullptr;   // the component our call is running for
    int wroteNow = 0;                   // its SetMaterial calls seen during our call
};
MissWatch g_miss[kMissWatch];
MissState g_ms;
std::atomic<uint64_t> g_missFades{0}, g_missNormal{0}, g_missCalls{0}, g_missWrote{0}, g_missEnded{0}, g_missGaveUp{0},
    g_missFull{0}, g_missUnknown{0}, g_missBroken{0};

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
bool MissCall(uint8_t* bpc, const uint8_t* fn, float value)
{
    uint8_t parms[16] = {};
    memcpy(parms, &value, sizeof value);  // (the first function has no parameter, the second one float)
    __try {
        g_ms.pe(bpc, const_cast<uint8_t*>(fn), parms);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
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
        g_ms.calling = bpc;
        g_ms.wroteNow = 0;
        const bool ok = MissCall(bpc, g_ms.applyFn, 0.0f) && MissCall(bpc, g_ms.fadeFn, 1.0f);
        g_ms.calling = nullptr;
        if (!ok) {
            if (g_missBroken++ == 0 && !g_ms.test) Log("[switchapply] the call of the component's switch functions raised an exception (caught)");
            continue;
        }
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
    if (!orig) orig = g_ms.ticks ? g_ms.tick[0].orig : nullptr;  // (every script function's Func is the same script runner)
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
// float); if either is not so, nothing is hooked or called, one log line.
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
            const bool ok = tick && Rd(tick + kFnFlags, &flags) && !(flags & kFuncNative) && Rd(tick + kFnFunc, &func) && func &&
                            func != reinterpret_cast<uint8_t*>(&MissTickHook) && (g_ms.test || Game().text.Contains(func));
            if (ok) {
                t.orig = reinterpret_cast<ExecFn>(func);
                t.fn = tick;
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
}
void LogSwitchLookApplyStats()
{
    if (!g_ms.installed || !g_missFades.load()) return;
    Log("[switchapply] stats: %llu fades watched, %llu with the game's own switch, %llu fade-ins ended without it (\"Apply All "
        "MID Data\" called; %llu of the calls switched a slot), %llu ended otherwise (a fade-out, the effect gone: no call), "
        "%llu given up after %lld s, %llu state not readable, %llu not watched (table full), %llu calls raised an exception; "
        "%d classes looked at",
        static_cast<unsigned long long>(g_missFades.load()), static_cast<unsigned long long>(g_missNormal.load()),
        static_cast<unsigned long long>(g_missCalls.load()), static_cast<unsigned long long>(g_missWrote.load()),
        static_cast<unsigned long long>(g_missEnded.load()), static_cast<unsigned long long>(g_missGaveUp.load()),
        static_cast<long long>(kMissGiveUpMs / 1000), static_cast<unsigned long long>(g_missUnknown.load()),
        static_cast<unsigned long long>(g_missFull.load()), static_cast<unsigned long long>(g_missBroken.load()), g_ms.ticks);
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
constexpr int kTObjs = 64, kTSlots = 4;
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
    apply2(fxP, C1, C1);
    check(8, s.count == 2 && s.e[0].n == 1);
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
    // slot): not followed
    call(kApply, fxP, head, 0, C4);
    g_tSlots[9][0] = C4;
    call(kApply, fxP, body, 0, I1);
    check(19, Find(body, 0) == nullptr && g_untracked.load() >= 1);
    call(kRemove, fxP, head, 0, O3);
    call(kRemove, fxP, body, 0, O1);
    check(20, s.count == 0 && slot(9, 0) == O1);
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
        bool recentSeen = false, formerSeen = false;  // before: restores (recent) and instances (former) remembered
        for (const Recent& r : s.recent) recentSeen |= r.by.p != nullptr;
        for (const Former& f : s.former) formerSeen |= f.mid.p != nullptr;
        call(kApply, otherBp, body, 0, C1);  // the first call after the switch-on forgets them too
        bool recentLeft = false, formerLeft = false;
        for (const Recent& r : s.recent) recentLeft |= r.by.p != nullptr;
        for (const Former& f : s.former) formerLeft |= f.mid.p != nullptr;
        check(22, recentSeen && formerSeen && !recentLeft && !formerLeft && s.recentNext == 0 && s.formerNext == 0);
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
        s.count = kMaxEntries;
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
        s.count = 0;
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
        s.count = 0;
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
        s.count = 0;
        for (auto& r : s.recent) r = Recent{};
        for (auto& f : s.former) f = Former{};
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
        for (auto& r : s.recent) r = Recent{};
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
        s.count = 0;
        for (auto& f : s.former) f = Former{};
        g_tSlots[9][0] = O1;
        call(kApply, fxP, body, 0, I1);
        call(kRemove, fxP, body, 0, I1);
        check(37, slot(9, 0) == O1 && s.count == 0);
        call(kApply, fxP, body, 0, C2);
        call(kRemove, fxP, body, 0, I1);
        check(38, slot(9, 0) == O1 && s.count == 0);
        g_tSlots[9][0] = I1;
        call(kApply, fxP, body, 0, C2);
        check(39, Find(body, 0) == nullptr);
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
        s.count = 0;
        for (auto& r : s.recent) r = Recent{};
        for (auto& f : s.former) f = Former{};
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
        s.count = 0;
        for (auto& r : s.recent) r = Recent{};
        for (auto& f : s.former) f = Former{};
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
        // the mesh replaced at its address mid-effect: its entry (and the restores remembered of it) forgotten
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
        s.count = 0;
        s.rooted = 0;
        s.preGc = true;  // the pre-collection hook "installed" (63: without it nothing is rooted)
        for (auto& r : s.recent) r = Recent{};
        for (auto& f : s.former) f = Former{};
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
        // component, so UnderEffect sees them through PlacedAnywhere or the transient outer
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
        // component nor the transient package (PlacedAnywhere): the remembered flags kept, the restore puts them back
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
            s.count = 0;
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
            s.count = 0;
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
            s.count = 0;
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
            s.count = 0;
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
            s.count = 0;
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
            s.count = 0;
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
            s.count = 0;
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
        // 110-121: SwitchLookApplyFix (GitHub #107): a switch effect's fade-in that ended without "Apply All MID Data"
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
            // the fade value setter: one float parameter `Value` at 0 (not in the fake object table: only its fields are read)
            static uint8_t fnFadeBuf[0x100], fadeProp[0x80], floatClass[0x40];
            memset(fnFadeBuf, 0, sizeof fnFadeBuf);
            memset(fadeProp, 0, sizeof fadeProp);
            memset(floatClass, 0, sizeof floatClass);
            uint8_t* const fnFade = fnFadeBuf;
            {
                const NameId nFn{314, 0}, nVal{315, 0}, nFloat{316, 0};
                uint8_t* const fcp = floatClass;
                uint8_t* const pp = fadeProp;
                memcpy(floatClass, &nFloat, 8);
                memcpy(fadeProp + kFieldClass, &fcp, 8);
                memcpy(fadeProp + kFieldName, &nVal, 8);
                memcpy(fnFade + kObjName, &nFn, 8);
                memcpy(fnFade + kObjOuter, &clsBpc, 8);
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
            const MissState msKeep = g_ms;
            const bool missWas = g_missOn.load();
            g_idle = IdleState{};
            g_ms = MissState{};
            g_ms.pe = &TestMissPe;
            g_ms.test = true;
            for (MissWatch& w : g_miss) w = MissWatch{};
            s.count = 0;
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
                g_missFull = 0; g_missUnknown = 0; g_missBroken = 0;
                g_tPeCalls = 0;
                g_tFadeCalls = 0;
                g_tFadeValue = -1.0f;
                g_tTickCalls = 0;
                for (MissWatch& w : g_miss) w = MissWatch{};
                g_ms.count = 0;
                g_ms.blindUntil = 0;
                g_tSlots[idx(w1)][0] = O1;
                s.count = 0;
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
            g_tFadeFn = nullptr;
            memcpy(fnTick + kFieldNextObj, &none0, 8);
            zero();
            g_tPeDo = nullptr;
            g_tTickDo = nullptr;
            memcpy(fxP + kObjOuter, &none0, 8);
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
        s.count = 0;
    }
    check(31, g_tExecCalls > 40);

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
    return fail;
}

}  // namespace opf
