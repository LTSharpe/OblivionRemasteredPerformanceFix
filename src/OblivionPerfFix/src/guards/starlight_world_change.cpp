// StarlightWorldChangeFix: the player's Light spell (Starlight and other "Light" effects) goes dark after a door or any
// other world change while the effect still runs (game bug, issue #58).
//
// The old engine's LightEffect (build 19115871: vtable exe+0x86882B8) makes its light once, when it is applied (vtable
// slot 14 -> the list refresh exe+0x69A9250 -> the creator exe+0x69A9330), and only then sends the pairing command
// `Start_Light_Effect` (type 7, the magnitude) to the Unreal side, whose handler (exe+0x4773A70, shared with
// Invisibility and the other status effects) spawns a status-effect actor (BPCI_StatusEffect_Light_C: the glow and the
// light around the player) and records it in the pawn's StatusEffectsList. The remove (slot 15, exe+0x69A9840) destroys
// the light, sends the stop (the same name with the type only, handler exe+0x4774690) and runs the refresh again.
// A door, a city gate or a fast travel to another world is a seamless travel in this game: the pawn travels (it reports
// `Reverse_Post_Seamless_Pawn` from the new world, handled by the old engine at exe+0x6554600) and the status-effect actor
// travels with it (the same object, still attached to the pawn; runs fix58-c2-S, scope check fix58scope), but its light no
// longer shines in the new world (which part of the visual fails after the travel is not pinned). The old engine still has
// the effect and its light, so nothing sends
// the start again; the game re-sends the starts of Invisibility and Chameleon when a cell is attached (process slot 278,
// exe+0x6679D80, ValueModifierEffect slot 18), but the Light effect has no such resend. Casting again does not help either:
// the refresh keeps the older effect unless the new magnitude is larger, and the older one's light already exists.
//
// The fix takes over the entry of the old engine's Reverse_Post_Seamless_Pawn handler. After the game's handler has run,
// if the pawn is the player's, it walks the player's active effects the way the refresh does (the magic target at +0x178,
// its effect list, vtable slot 2) and, for each Light effect that is not ending and holds its light (the one the game
// sent the start for), sends the stop and then the start with the effect's magnitude: the same two commands, with the same
// arguments, through the same senders and to the same handlers, that the game sends when slot 15 destroys and makes that
// light again. The old engine's state is not touched (the light object stays). The stop removes the pawn's stale entry
// (or the actor, if one survived), so the start makes exactly one new actor, as at the first cast. Only on the
// OblivionThread (where the game sends these commands); only while the player has a pairing (as the game checks).
// Found by byte pattern and checked (handler name and Actor cast, LightEffect vtable through RTTI and its slots 14 / 15,
// the refresh, destroy and creator, both send sites' name "Start_Light_Effect" and type 7, the player pointer), installed
// only before game code runs (an entry jump), then switched live.
//
// Other characters (worker fix58npc, 2026-12-01; review fix58rev2): a character lit by a Light effect (a summon or follower
// hit by the player's Light-on-target spell, an NPC with a Light robe, ring or ability) loses its glow in the same way at a
// door: its pawn is not carried but made again in the new cell (new pawn object, no visual, no add), while the old engine's
// effect still runs and holds its light, so nothing sends the start again (stock too; runs fix58cast-G4 / -G6, fix58npc).
// The game makes a character's pawn in the reference's pairing (IVPairableItem slot 1, `Spawn_Paired_Actor`, exe+0x6587130,
// shared by the TESObjectREFR / Actor / Character / Creature tables; called by Actor::Pair, the cell attach's re-pair and
// Enable): it creates the reference's pairing entry (+0x48) and queues the create command; the old pawn's entry and visuals
// went with Destroy_Actor at the old cell's detach. Its re-sends at a cell attach (process slot 278, exe+0x6679D80) cover
// only ValueModifierEffect (Invisibility, Chameleon), not Light. The game sends a Light start (creator) and stop (destroy)
// only while the reference's pairing test (slot 0, exe+0x658CDB0: its old-engine side loaded) is true, and that test is
// still false when the new entry is made (6 of 6 at a door, run fix58npc-N2). So the fix takes over slot 1's entry: when it
// has just made a NEW entry (none before the call, one after) for a character other than the player whose running Light
// effect holds its light, it holds that effect's start (type 7, its magnitude) and hands it to the sender from the effect's
// own per-frame update (LightEffect slot 2, a vtable entry) as soon as the test is true: the moment and the condition under
// which the game itself sends one, so the effect's later stop (the destroy's, under the same test) always matches it. An
// effect that ends before that is no longer updated, so it sends nothing, as in the game (a start sent at once could outlive
// such an effect: review fix58rev2 M2); its held entry is cleared when the creator makes a light at that address again, or
// after 60 s (review R2-1). A start sent before the pawn's entry existed goes nowhere (the sender queues it with no entry), so this is
// never a second start for the same pawn. The start goes through a small check on the game thread before the game's
// handler, which reads the pawn without a null check after its own pawn test: the handler runs only when the command's entry
// has a pawn that passes that test; otherwise nothing (counted).
// The creator has the same gap from the other side: a Light effect that starts on a character while its new pawn's
// old-engine side is still loading makes its light but sends nothing (its send is gated by the test). A static gap, not seen
// in game so far (every creator run for another character in runs fix58npc-N3 / -N4 had the test true); the fix also takes
// over the creator's entry (exe+0x69A9330) and holds that start the same way. The creator's entry jump is required for this
// part: it also clears a held start whose light memory a new light reuses (review R2-1).
// A non-player character whose pawn IS carried to the new world (Reverse_Post_Seamless_Pawn for it) would go dark like the
// player; no such case was found (review fix58rev2 S1), so it is only logged. The player's path is unchanged.
// Lab tools (not in the public source): the StreamZones timer times the same slot-1 entry and StarlightProbe hooks the creator by its
// first bytes; whichever installs second does not install there (logged). They cannot share these entries.
#include "common.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace opf {
namespace {

// The old engine's Reverse_Post_Seamless_Pawn handler (build 19115871: exe+0x6554600):
//   48 89 5C 24 08                  mov [rsp+8],rbx          (the 5 bytes the entry jump replaces)
//   57 48 83 EC 40 48 8B D9         push rdi; sub rsp,40h; mov rbx,rcx
//   48 8D 0D ????????               lea rcx,["VT_R_VLevelsPairingUtils::ReversePostSeamlessPawn"]   (+0x0D)
//   E8 ???????? 90 48 8B CB
//   E8 ????????                     call getter (mov rax,[rcx]; ret): *rcx = the old-engine reference   (+0x1D)
//   C7 44 24 20 00000000 4C 8D 0D ???????? (Actor's type descriptor, +0x2A) 4C 8D 05 ???????? 33 D2 48 8B C8
//   E8 ????????                     __RTDynamicCast
//   48 8B F8 48 85 C0 74 ?? 48 8B 98 38 01 00 00   mov rbx,[actor+138h]
constexpr const char* kHandler =
    "48 89 5C 24 08 57 48 83 EC 40 48 8B D9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 48 8B CB E8 ?? ?? ?? ?? "
    "C7 44 24 20 00 00 00 00 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 48 8B C8 E8 ?? ?? ?? ?? "
    "48 8B F8 48 85 C0 74 ?? 48 8B 98 38 01 00 00";
constexpr size_t kHandlerEntry = 5, kHandlerName = 0x0D, kHandlerGetter = 0x1D, kHandlerActorType = 0x2A;
constexpr const char* kGetter = "48 8B 01 C3";
constexpr const char* kHandlerNameText = "VT_R_VLevelsPairingUtils::ReversePostSeamlessPawn";

// LightEffect slot 15, "remove" (exe+0x69A9840): destroy this effect's light, then the refresh of the actor's lights.
//   40 53 48 83 EC 20 48 8B D9 E8 [destroy] 48 8B 4B 30 48 85 C9 74 ?? E8 [actor] 48 85 C0 74 ??
//   48 8D 88 78 01 00 00            lea rcx,[actor+178h]      (the magic target)
//   48 83 C4 20 5B E9 [refresh]
constexpr const char* kRemove =
    "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8B 4B 30 48 85 C9 74 ?? E8 ?? ?? ?? ?? 48 85 C0 74 ?? "
    "48 8D 88 78 01 00 00 48 83 C4 20 5B E9 ?? ?? ?? ??";
constexpr size_t kRemoveDestroy = 9, kRemoveRefresh = 45;
// LightEffect slot 14, "apply" (exe+0x69A9940): the same refresh, nothing else.
constexpr const char* kApply =
    "48 83 EC 28 48 8B 49 30 48 85 C9 74 ?? E8 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8D 88 78 01 00 00 48 83 C4 28 E9 ?? ?? ?? ??";
constexpr size_t kApplyRefresh = 34;
// The refresh (exe+0x69A9250): the magic target's effect list (vtable +0x10), nodes {effect, next}, effect setting
// +0x18 -> +0x28 -> code +0x110 == 'LGHT', "ending" byte +0x21.
constexpr const char* kRefresh =
    "48 83 EC 38 48 85 C9 0F 84 ?? ?? ?? ?? 48 8B 01 48 89 5C 24 40 48 89 6C 24 48 33 ED 8B DD FF 50 10 "
    "48 85 C0 0F 84 ?? ?? ?? ?? 48 89 74 24 50 48 89 7C 24 30 48 39 68 08 48 8D 70 08 75 ?? 48 39 28 74 ?? "
    "48 8B 08 48 85 C9 74 ?? 48 8B 41 18 48 8B 50 28 81 BA 10 01 00 00 4C 47 48 54 75 ?? 40 38 69 21 75 ??";
// The refresh's end: test rbx,rbx; jz; mov rcx,rbx; call [creator]  (exe+0x69A9308, searched in the refresh's next bytes)
constexpr const char* kRefreshTail = "48 85 DB 74 ?? 48 8B CB E8";
// The destroy (exe+0x69A9720): returns at once unless the light +0x60 exists.
constexpr const char* kDestroy =
    "40 53 55 57 48 83 EC 20 48 8B D9 33 ED 48 8B 49 30 48 85 C9 74 ?? E8 ?? ?? ?? ?? 48 8B F8 EB ?? 48 8B FD 48 39 6B 60 0F 84";
// The creator's start (exe+0x69A9574, in exe+0x69A9330): the pairing check, then Start_Light_Effect(7, [effect+28h]).
//   48 8B 4F 30 48 8B 01 FF 50 08   rcx = [effect+30h]->vtable[1]() (the reference)
//   48 8D 48 38 48 8B 01 FF 10 84 C0 74 ??   its pairing (+38h, vtable[0]); none: no send
//   F3 0F 10 47 28 F3 0F 11 84 24 ????????  the magnitude [effect+28h]
//   C7 84 24 ???????? 07 00 00 00   type 7
//   48 8B 4F 30 48 8B 01 FF 50 08 48 8B C8 48 8D 84 24 ???????? 48 89 44 24 20 4C 8D 8C 24 ????????
//   4C 8D 05 [handler]              (+82)
//   48 8D 15 ["Start_Light_Effect"] (+89)
//   E8 [send(ref, name, handler, int*, float*)]   (+96)
constexpr const char* kStart =
    "48 8B 4F 30 48 8B 01 FF 50 08 48 8D 48 38 48 8B 01 FF 10 84 C0 74 ?? F3 0F 10 47 28 F3 0F 11 84 24 ?? ?? ?? ?? "
    "C7 84 24 ?? ?? ?? ?? 07 00 00 00 48 8B 4F 30 48 8B 01 FF 50 08 48 8B C8 48 8D 84 24 ?? ?? ?? ?? 48 89 44 24 20 "
    "4C 8D 8C 24 ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? E8 ?? ?? ?? ??";
constexpr size_t kStartHandler = 82, kStartName = 89, kStartSend = 96;
// The destroy's stop (exe+0x69A97E7): the pairing check, then Start_Light_Effect(7) with the type only.
constexpr const char* kStop =
    "48 8B 4B 30 48 8B 01 FF 50 08 48 8D 48 38 48 8B 40 38 FF 10 48 8B 74 24 ?? 84 C0 74 ?? 48 8B 4B 30 "
    "C7 44 24 ?? 07 00 00 00 48 8B 01 FF 50 08 48 8B C8 4C 8D 4C 24 ?? 4C 8D 05 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? "
    "E8 ?? ?? ?? ??";
constexpr size_t kStopHandler = 55, kStopName = 62, kStopSend = 69;
constexpr const char* kCommandName = "Start_Light_Effect";
// The player pointer (exe+0x941F708), read where a Chameleon effect asks whether its target is the player (exe+0x69A76EC;
// BowSneakAttackFix reads the same global in the projectile impact):
//   48 3B 35 [player] 0F 85 ???????? 48 8B 8E 38 01 00 00 48 8B 01 FF 90 40 06 00 00 84 C0 0F 85 ????????
//   48 8B 8E 38 01 00 00 48 8B 01 FF 90 30 06 00 00
constexpr const char* kPlayer =
    "48 3B 35 ?? ?? ?? ?? 0F 85 ?? ?? ?? ?? 48 8B 8E 38 01 00 00 48 8B 01 FF 90 40 06 00 00 84 C0 0F 85 ?? ?? ?? ?? "
    "48 8B 8E 38 01 00 00 48 8B 01 FF 90 30 06 00 00";

// Other characters. The pairing's pawn creation, IVPairableItem slot 1 (exe+0x6587130, `this` = reference + 0x38):
//   4C 8B DC 49 89 5B 18          mov r11,rsp; mov [r11+18h],rbx   (the 7 bytes the entry jump replaces)
//   49 89 73 20 55 57 41 54 41 55 41 57 49 8D AB 88 FE FF FF 48 81 EC 60 02 00 00 ...
// checked: within its first 0x400 bytes a `lea rdx,["Spawn_Paired_Actor"]`, and its pointer is slot 1 of the Actor /
// Character / Creature tables at +0x38 (RTTI); the pairing entry is this +0x10 (kPairEntry, written there).
constexpr const char* kPair =
    "4C 8B DC 49 89 5B 18 49 89 73 20 55 57 41 54 41 55 41 57 49 8D AB ?? ?? ?? ?? 48 81 EC ?? ?? ?? ?? "
    "41 0F 29 73 C8 41 0F 29 7B B8 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? 48 8B F1";
constexpr size_t kPairEntryLen = 7;  // two whole instructions, position independent
constexpr const char* kPairName = "Spawn_Paired_Actor";
constexpr size_t kPairSpan = 0x400;
constexpr size_t kPairingAt = 0x38;   // reference: the IVPairableItem subobject
constexpr size_t kPairEntry = 0x10;   // ... its pairing entry (reference + 0x48)
// The start handler's pawn test (exe+0x4773A99, handler +0x29; after the 8 bytes StarlightLoadFix's entry jump takes):
//   E8 [getter: mov rax,[rcx+8]; ret]  33 FF 48 8B F0 48 85 C0 74 ??  E8 [StaticClass]
//   4C 8B 46 10 48 8D 50 30 48 63 40 38 41 3B 40 38 7F ?? 48 8B C8 49 8B 40 30 48 39 14 C8 74 ??
// = pawn = entry+8; pawn && pawn->Class->ClassTreeIndex... IsA(StaticClass()): the handler's own test, which it then uses
// without a null check (pawn+0x7B8).
constexpr const char* kIsA =
    "E8 ?? ?? ?? ?? 33 FF 48 8B F0 48 85 C0 74 ?? E8 ?? ?? ?? ?? 4C 8B 46 10 48 8D 50 30 48 63 40 38 41 3B 40 38 7F ?? "
    "48 8B C8 49 8B 40 30 48 39 14 C8 74 ??";
constexpr size_t kIsAAt = 0x29, kIsAGetter = 0, kIsAStaticClass = 15;
constexpr const char* kPawnGetter = "48 8B 41 08 C3";
constexpr int kMaxHeld = 16;            // held starts (one per character)
constexpr uint64_t kHeldMs = 60000;     // a held start not handed over by then is dropped (counted)
constexpr int kMaxEventLines = 20;      // event lines of the other-characters part (then only the stats line)
// LightEffect slot 2, the per-frame update (exe+0x69A9970): if the light exists, a tail jump (the light's update).
constexpr const char* kUpdate = "48 83 79 60 00 74 ?? 33 C9 E9";
// The creator (exe+0x69A9330, found after the refresh): its first 7 bytes are whole instructions the entry jump replaces:
//   40 53 55 56 57 41 56            push rbx; push rbp; push rsi; push rdi; push r14
//   48 83 EC ?? 0F 29 74 24 ?? 0F 29 7C 24 ?? 44 0F 29 44 24 ?? 48 8B F9   sub rsp; xmm saves; mov rdi,rcx (the effect)
constexpr const char* kCreatorEntry =
    "40 53 55 56 57 41 56 48 83 EC ?? 0F 29 74 24 ?? 0F 29 7C 24 ?? 44 0F 29 44 24 ?? 48 8B F9";
constexpr size_t kCreatorEntryLen = 7;

// Offsets, all inside the patterns above.
constexpr size_t kMagicTarget = 0x178;  // actor: the magic target (kRemove, kApply)
constexpr size_t kListSlot = 2;         // magic target vtable +0x10: the effect list (kRefresh)
constexpr size_t kEnding = 0x21;        // effect: ending (kRefresh)
constexpr size_t kMagnitude = 0x28;     // effect: magnitude (kStart)
constexpr size_t kSource = 0x30;        // effect: its target interface, vtable[1] = the reference (kStart, kStop)
constexpr size_t kLight = 0x60;         // effect: the light object (kDestroy)
constexpr size_t kPairing = 0x38;       // reference: the pairing interface, vtable[0] = has a pairing (kStart, kStop)
constexpr int kLightType = 7;           // the command's type (kStart, kStop)
constexpr int kMaxNodes = 4096;         // a list longer than this is not walked further
// A second arrival of the player within this time after a send sends nothing (review rev58): the Unreal side adds the
// effect's entry one frame or more after the start (the asset load's callback; UE 5.3 s.StreamableDelegateDelayFrames 1),
// so a second stop in that window would find no entry and the second start would only raise ExcessInstancesCount: the glow
// would then stay after the spell ends. A world change takes seconds, so two real ones never come this close.
constexpr uint64_t kRepeatMs = 2000;

struct Node {
    uint8_t* effect;
    Node* next;
};
using HandlerFn = void (*)(void* msg, void* a2, void* a3, void* a4);
using GetFn = void* (*)(void* self);
using TestFn = bool (*)(void* self);
using StartFn = void (*)(void* ref, const char* name, void* handler, int* type, float* value);
using StopFn = void (*)(void* ref, const char* name, void* handler, int* type);

HandlerFn g_tramp = nullptr;          // the handler's first 5 bytes, then a jump back
uint8_t* g_handler = nullptr;
uint8_t* g_mem = nullptr;
void* const* g_player = nullptr;
const void* g_vtable = nullptr;       // LightEffect's
StartFn g_sendStart = nullptr;
StopFn g_sendStop = nullptr;
void* g_startHandler = nullptr;
void* g_stopHandler = nullptr;
const char* g_name = nullptr;
StarlightFixInfo g_info{};
std::atomic<bool> g_enabled{true};
std::atomic<uint64_t> g_arrivals{0}, g_resent{0}, g_unpaired{0}, g_offOt{0}, g_withLight{0}, g_repeats{0};
std::atomic<uint64_t> g_lastSendMs{0};  // GetTickCount64 of the last arrival that sent (0 = none)
uint64_t g_arrivalsLogged = 0, g_resentLogged = 0, g_unpairedLogged = 0, g_offOtLogged = 0, g_repeatsLogged = 0;
std::atomic<int> g_testOt{0};  // self-test: 1 = the calling thread counts as the OblivionThread, 2 = it does not
thread_local int t_ot = -1;    // -1 not checked yet, 1 = the thread the game names "OblivionThread", 0 = any other

// Other characters.
using PairFn = void (*)(void* pairing);
using StatusStartFn = void (*)(void* entry, int type, float value);
using ClassFn = uint8_t* (*)();
using CreatorFn = uint64_t (*)(void* effect, void* a2, void* a3, void* a4);
using UpdateFn = uint64_t (*)(void* effect, float dt);
PairFn g_pairTramp = nullptr;          // slot 1's first 7 bytes, then a jump back (null: the part is not installed)
CreatorFn g_creatorTramp = nullptr;    // the creator's first 7 bytes, then a jump back
UpdateFn g_updateOrig = nullptr;       // LightEffect slot 2 as the table held it
void** g_updateSlot = nullptr;
uint8_t* g_creator = nullptr;
uint8_t* g_creatorMem = nullptr;
uint8_t* g_pair = nullptr;
uint8_t* g_pairMem = nullptr;
ClassFn g_pawnClass = nullptr;         // the start handler's StaticClass (its pawn test)
const void* g_actorVt[3] = {};         // Actor, Character, Creature (their own tables; PlayerCharacter is not among them)
struct Held {
    uint8_t* actor;
    void* light;   // the effect's light object (stable while the effect runs; the key)
    uint64_t ms;   // when it was held
};
Held g_held[kMaxHeld] = {};  // OblivionThread only
std::atomic<int> g_heldCount{0};
uint64_t g_lastSweep = 0;  // under g_heldLock
std::atomic<int> g_eventLines{0};
std::atomic<uint64_t> g_testClockAdd{0};  // self-test: added to the clock
std::atomic<uint64_t> g_pairs{0}, g_pairsLit{0}, g_pairOffOt{0}, g_handedNow{0}, g_held_total{0}, g_createHeld{0}, g_createPaired{0};
std::atomic<uint64_t> g_heldHanded{0}, g_heldStale{0}, g_heldExpired{0}, g_heldDropped{0}, g_guardRan{0}, g_guardSkipped{0};
std::atomic<uint64_t> g_npcArrivals{0};
uint64_t g_othersLogged[6] = {};

uint64_t NowMs() { return GetTickCount64() + g_testClockAdd.load(std::memory_order_relaxed); }

template <class F> F Slot(void* object, size_t slot) { return reinterpret_cast<F>((*static_cast<void* const* const*>(object))[slot]); }

// The thread the game names "OblivionThread" (SetThreadDescription), as RiderBindGuard / HorseFadeCrashGuard tell it apart.
bool OnOblivionThread()
{
    if (const int t = g_testOt.load(std::memory_order_relaxed)) return t == 1;
    if (t_ot >= 0) return t_ot == 1;
    using DescFn = HRESULT(WINAPI*)(HANDLE, PWSTR*);
    static const auto desc = reinterpret_cast<DescFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
    PWSTR name = nullptr;
    int ot = 0;
    if (desc && SUCCEEDED(desc(GetCurrentThread(), &name)) && name) {
        ot = wcscmp(name, L"OblivionThread") == 0 ? 1 : 0;
        LocalFree(name);
    }
    t_ot = ot;
    return ot == 1;
}

// ---- RTTI (MSVC x64: image-relative 32-bit offsets) ----
struct Col {  // _RTTICompleteObjectLocator, at vtable[-1]
    uint32_t signature, offset, cdOffset, typeDescriptor, hierarchy, self;
};

const uint8_t* TypeOf(const GameModule& game, const void* const* vtable)
{
    if (!game.rdata.Contains(vtable - 1) || !game.rdata.Contains(vtable)) return nullptr;
    const auto* col = static_cast<const Col*>(vtable[-1]);
    if (!game.rdata.Contains(col) || !game.rdata.Contains(reinterpret_cast<const uint8_t*>(col) + sizeof(Col) - 1)) return nullptr;
    if (col->signature != 1 || col->offset != 0 || game.base + col->self != reinterpret_cast<const uint8_t*>(col)) return nullptr;
    return game.base + col->typeDescriptor;
}

// The type descriptor whose name is `mangled` (".?AVLightEffect@@"): name at +0x10, in .data.
const uint8_t* FindTypeDescriptor(const GameModule& game, const char* mangled)
{
    std::string pattern;
    for (const char* c = mangled;; ++c) {
        char hex[4];
        sprintf_s(hex, "%02X ", static_cast<unsigned char>(*c));
        pattern += hex;
        if (!*c) break;
    }
    const auto hits = FindAll(game.data, ParsePattern(pattern));
    return hits.size() == 1 ? hits[0] - 0x10 : nullptr;
}

// The 8-byte-aligned slots of .rdata that hold `value`.
std::vector<const void* const*> PointersTo(const GameModule& game, const void* value)
{
    std::vector<const void* const*> out;
    auto* p = reinterpret_cast<const void* const*>((reinterpret_cast<uintptr_t>(game.rdata.begin) + 7) & ~uintptr_t(7));
    for (; reinterpret_cast<const uint8_t*>(p + 1) <= game.rdata.end; ++p)
        if (*p == value) out.push_back(p);
    return out;
}

bool IsText(const GameModule& game, const char* text, const void* at)
{
    const size_t n = strlen(text) + 1;
    return at && game.rdata.Contains(at) && game.rdata.Contains(static_cast<const uint8_t*>(at) + n - 1) && memcmp(at, text, n) == 0;
}

// One effect: the game's two commands for a light made again (slot 15 on a running effect: destroy -> stop, create ->
// start), the old engine's light left as it is.
bool Resend(uint8_t* effect, bool repeat, int* unpaired, int* repeated, float* value)
{
    void* const source = *reinterpret_cast<void**>(effect + kSource);
    if (!source) return false;
    auto* const ref = static_cast<uint8_t*>(Slot<GetFn>(source, 1)(source));
    if (!ref) return false;
    void* const pairing = ref + kPairing;
    if (!Slot<TestFn>(pairing, 0)(pairing)) {
        ++*unpaired;
        g_unpaired.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (repeat) {
        ++*repeated;
        g_repeats.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    int stopType = kLightType;
    g_sendStop(ref, g_name, g_stopHandler, &stopType);
    int startType = kLightType;
    float magnitude = *reinterpret_cast<const float*>(effect + kMagnitude);
    g_sendStart(ref, g_name, g_startHandler, &startType, &magnitude);
    *value = magnitude;
    g_resent.fetch_add(1, std::memory_order_relaxed);
    return true;
}

void ResendPlayerLights(uint8_t* player)
{
    void* const target = player + kMagicTarget;
    int found = 0, unpaired = 0, repeated = 0;
    bool sent = false;
    float value = 0;
    int steps = 0;
    const uint64_t now = GetTickCount64();
    const uint64_t last = g_lastSendMs.load(std::memory_order_relaxed);
    const bool repeat = last != 0 && now - last < kRepeatMs;
    for (auto* node = static_cast<Node*>(Slot<GetFn>(target, kListSlot)(target)); node && steps < kMaxNodes; node = node->next, ++steps) {
        if (!node->next && !node->effect) break;  // the game's test for an empty list
        uint8_t* const e = node->effect;
        if (!e || *reinterpret_cast<const void* const*>(e) != g_vtable) continue;
        if (e[kEnding] != 0 || !*reinterpret_cast<void* const*>(e + kLight)) continue;
        ++found;
        sent |= Resend(e, repeat, &unpaired, &repeated, &value);
    }
    if (sent) g_lastSendMs.store(now ? now : 1, std::memory_order_relaxed);
    if (!found) return;
    g_withLight.fetch_add(1, std::memory_order_relaxed);
    if (repeated)
        Log("[starlight] the player's pawn arrived again %llu ms after the last send: Light not sent again (%d effect(s); the first "
            "start is still on its way)", static_cast<unsigned long long>(now - last), repeated);
    else if (found > unpaired)
        Log("[starlight] the player's pawn arrived after a world change: Light sent again (%d effect(s), magnitude %.1f%s)", found - unpaired,
            value, unpaired ? ", some without a pairing" : "");
    else
        Log("[starlight] the player's pawn arrived after a world change: Light not sent again (%d effect(s), the player has no pairing)", found);
}

// ---- other characters ----

// A character other than the player: the reference's own table is Actor's, Character's or Creature's (the player's is
// PlayerCharacter's). Only then are +0x38 (pairing) and +0x178 (magic target) read.
bool IsOtherCharacter(const void* ref)
{
    if (!ref || !g_actorVt[0]) return false;
    const void* const vt = *static_cast<const void* const*>(ref);
    return vt == g_actorVt[0] || vt == g_actorVt[1] || vt == g_actorVt[2];
}

// The character's first running Light effect that holds its light (the one the creator sent the start for; the refresh
// gives one light per character), and how many such effects the list has.
uint8_t* LitEffect(uint8_t* actor, int* count)
{
    void* const target = actor + kMagicTarget;
    uint8_t* first = nullptr;
    int steps = 0;
    *count = 0;
    for (auto* node = static_cast<Node*>(Slot<GetFn>(target, kListSlot)(target)); node && steps < kMaxNodes; node = node->next, ++steps) {
        if (!node->next && !node->effect) break;  // the game's test for an empty list
        uint8_t* const e = node->effect;
        if (!e || *reinterpret_cast<const void* const*>(e) != g_vtable) continue;
        if (e[kEnding] != 0 || !*reinterpret_cast<void* const*>(e + kLight)) continue;
        if (!first) first = e;
        ++*count;
    }
    return first;
}

bool PairingTest(uint8_t* actor)
{
    void* const pairing = actor + kPairing;
    return Slot<TestFn>(pairing, 0)(pairing);
}

uint32_t RefId(const uint8_t* actor) { return *reinterpret_cast<const uint32_t*>(actor + 0x10); }

// The event lines of this part are capped (characters with a constant Light get a new pawn at every cell load); the 5 s
// stats line keeps counting.
bool EventLine()
{
    const int n = g_eventLines.fetch_add(1, std::memory_order_relaxed);
    if (n == kMaxEventLines) Log("[starlight] other characters: %d event lines written, further ones are not (the stats line keeps counting)", kMaxEventLines);
    return n < kMaxEventLines;
}

// Game thread: the command's handler for the starts this part sends. The game's start handler reads the pawn without a
// null check once its own pawn test fails; run it only when that test passes.
void StartGuard(void* entry, int type, float value)
{
    void* pawn = nullptr;
    bool ok = false;
    if (entry && (pawn = *reinterpret_cast<void* const*>(static_cast<uint8_t*>(entry) + 8)) != nullptr) {
        const uint8_t* const cls = g_pawnClass();
        const uint8_t* const pc = *reinterpret_cast<const uint8_t* const*>(static_cast<uint8_t*>(pawn) + 0x10);
        const int idx = *reinterpret_cast<const int*>(cls + 0x38);
        ok = pc && *reinterpret_cast<const int*>(pc + 0x38) >= idx &&
             (*reinterpret_cast<const uint8_t* const* const*>(pc + 0x30))[idx] == cls + 0x30;
    }
    if (!ok) {
        g_guardSkipped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_guardRan.fetch_add(1, std::memory_order_relaxed);
    reinterpret_cast<StatusStartFn>(g_startHandler)(entry, type, value);
}

// The creator's command (type 7, the effect's magnitude) to that character, through the guard.
float HandStart(uint8_t* actor, const uint8_t* effect)
{
    int type = kLightType;
    float magnitude = *reinterpret_cast<const float*>(effect + kMagnitude);
    g_sendStart(actor, g_name, reinterpret_cast<void*>(&StartGuard), &type, &magnitude);
    return magnitude;
}

// Held starts. The game sends a character's Light start and stop only while the reference's pairing test (IVPairableItem
// slot 0) is true, i.e. while its old-engine side is loaded; it is false just after a new pawn's entry is made (6 of 6 at a
// door, run fix58npc-N2). A start sent in that state would have no matching stop if the effect ended before the test turned
// true (the destroy's stop is gated by the same test): a glow with no spell (review fix58rev2 M2). So a start for a new pawn
// is held, keyed by the effect's light object and the character, and handed to the sender by the effect's own per-frame
// update (LightEffect slot 2) once the test is true: the moment the game itself would send it, so the start and the later
// stop are both sent under the game's own condition.
// An effect that ends is no longer updated (ActiveEffect::Update exe+0x6882F60 returns before slot 2 for an ending effect,
// review R2-1), so its held start is never handed over: nothing is sent, as in the game. Its entry is cleared when the
// creator makes a light at the same address again (the creator is the only writer of the light, so a reused address always
// passes through CreatorHook, which this part therefore requires), when the character gets another held start or the
// creator sends its own, and by the 60 s sweep that runs on any Light effect's update while something is held.
// The table is guarded by a lock: CreatorHook clears a reused light on whatever thread the creator runs.
SRWLOCK g_heldLock = SRWLOCK_INIT;

int FindHeld(const void* light)  // under g_heldLock
{
    for (int i = 0; i < kMaxHeld; ++i)
        if (g_held[i].light && g_held[i].light == light) return i;
    return -1;
}

void ClearHeld(Held& h, std::atomic<uint64_t>& counter)  // under g_heldLock
{
    counter.fetch_add(1, std::memory_order_relaxed);
    h = {};
    g_heldCount.fetch_sub(1, std::memory_order_relaxed);
}

void DropHeldOf(const uint8_t* actor)  // under g_heldLock; a replaced or superseded start is not counted as dropped
{
    for (Held& h : g_held)
        if (h.actor == actor && h.light) {
            h = {};
            g_heldCount.fetch_sub(1, std::memory_order_relaxed);
        }
}

// Entries older than 60 s go (counted); at most once a second.
void SweepHeld(uint64_t now)  // under g_heldLock
{
    if (now - g_lastSweep < 1000) return;
    g_lastSweep = now;
    for (Held& h : g_held)
        if (h.light && now - h.ms > kHeldMs) ClearHeld(h, g_heldExpired);
}

void Hold(uint8_t* actor, const uint8_t* effect, const char* why)
{
    const uint64_t now = NowMs();
    AcquireSRWLockExclusive(&g_heldLock);
    DropHeldOf(actor);  // one held start per character (the refresh gives a character one light)
    int slot = 0;
    uint64_t oldest = ~0ull;
    for (int i = 0; i < kMaxHeld; ++i) {
        if (!g_held[i].light) { slot = i; oldest = 0; break; }
        if (g_held[i].ms < oldest) { oldest = g_held[i].ms; slot = i; }
    }
    if (g_held[slot].light) ClearHeld(g_held[slot], g_heldDropped);  // table full: the oldest goes (counted)
    g_held[slot] = {actor, *reinterpret_cast<void* const*>(effect + kLight), now ? now : 1};
    g_heldCount.fetch_add(1, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&g_heldLock);
    g_held_total.fetch_add(1, std::memory_order_relaxed);
    if (EventLine())
        Log("[starlight] %s (reference %08X): its Light start is held until the character is loaded", why, RefId(actor));
}

void PairHook(void* pairing)
{
    void* const* const entrySlot = reinterpret_cast<void* const*>(static_cast<uint8_t*>(pairing) + kPairEntry);
    const bool hadEntry = *entrySlot != nullptr;
    g_pairTramp(pairing);
    if (hadEntry || !*entrySlot || !g_enabled.load(std::memory_order_relaxed)) return;
    auto* const actor = static_cast<uint8_t*>(pairing) - kPairingAt;
    if (actor == *g_player || !IsOtherCharacter(actor)) return;
    g_pairs.fetch_add(1, std::memory_order_relaxed);
    if (!OnOblivionThread()) {
        g_pairOffOt.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    int count = 0;
    uint8_t* const effect = LitEffect(actor, &count);
    if (!effect) return;
    g_pairsLit.fetch_add(1, std::memory_order_relaxed);
    if (PairingTest(actor)) {  // already loaded (not seen at a door): the game's condition holds, hand it over now
        const float m = HandStart(actor, effect);
        g_handedNow.fetch_add(1, std::memory_order_relaxed);
        if (EventLine())
            Log("[starlight] a character's pawn was made again (reference %08X) while its Light effect runs: Light start handed to the "
                "sender (magnitude %.1f)", RefId(actor), m);
        return;
    }
    Hold(actor, effect, "a character's pawn was made again while its Light effect runs");
}

// The creator. (1) Any light it makes clears a held entry with the same light address (an ended effect's held start whose
// light memory was reused; review R2-1): that start must never be handed over for the new light, whose start the creator
// sends itself or which is held anew below. (2) When it made the light of a character other than the player whose entry
// exists while its pairing test is false, it sent nothing (its send is gated by that test); hold that start as above. When
// the test is true the creator sent it itself. (2) is a static gap (a Light effect that starts on a character while its new
// pawn's old-engine side is still loading): not seen in game (0 of 15 creator runs for other characters, fix58npc).
uint64_t CreatorHook(void* effectArg, void* a2, void* a3, void* a4)
{
    auto* const effect = static_cast<uint8_t*>(effectArg);
    const bool hadLight = effect && *reinterpret_cast<void* const*>(effect + kLight) != nullptr;
    const uint64_t r = g_creatorTramp(effectArg, a2, a3, a4);
    void* const light = effect ? *reinterpret_cast<void* const*>(effect + kLight) : nullptr;
    if (!effect || hadLight || !light) return r;
    if (g_heldCount.load(std::memory_order_relaxed) > 0) {
        AcquireSRWLockExclusive(&g_heldLock);
        const int i = FindHeld(light);
        if (i >= 0) ClearHeld(g_held[i], g_heldStale);
        ReleaseSRWLockExclusive(&g_heldLock);
    }
    if (!g_enabled.load(std::memory_order_relaxed)) return r;
    void* const source = *reinterpret_cast<void**>(effect + kSource);
    if (!source) return r;
    auto* const actor = static_cast<uint8_t*>(Slot<GetFn>(source, 1)(source));
    if (!actor || actor == *g_player || !IsOtherCharacter(actor)) return r;
    if (!*reinterpret_cast<void* const*>(actor + kPairing + kPairEntry)) return r;  // no entry: the pawn creation's part holds it later
    if (!OnOblivionThread()) return r;
    if (PairingTest(actor)) {
        AcquireSRWLockExclusive(&g_heldLock);
        DropHeldOf(actor);  // the creator sent this light's start; an older held one (its light gone) must not follow
        ReleaseSRWLockExclusive(&g_heldLock);
        g_createPaired.fetch_add(1, std::memory_order_relaxed);
        return r;
    }
    g_createHeld.fetch_add(1, std::memory_order_relaxed);
    Hold(actor, effect, "a Light effect began on a character while its pawn was being made");
    return r;
}

// LightEffect slot 2 (the per-frame update, (effect, dt); the game calls it only for an effect that is not ending): after the
// game's update, while something is held, entries older than 60 s are swept, and a held start for this effect's light is
// handed to the sender once the character's pairing test is true (dropped if its character no longer matches or has no
// entry).
uint64_t UpdateHook(void* effectArg, float dt)
{
    const uint64_t r = g_updateOrig(effectArg, dt);
    if (g_heldCount.load(std::memory_order_relaxed) <= 0 || !effectArg) return r;
    if (!OnOblivionThread()) return r;
    auto* const effect = static_cast<uint8_t*>(effectArg);
    void* const light = *reinterpret_cast<void* const*>(effect + kLight);
    const uint64_t now = NowMs();
    uint8_t* hand = nullptr;
    uint64_t waited = 0;
    AcquireSRWLockExclusive(&g_heldLock);
    SweepHeld(now);
    const int i = light ? FindHeld(light) : -1;
    if (i >= 0) {
        Held& h = g_held[i];
        void* const source = *reinterpret_cast<void**>(effect + kSource);
        uint8_t* const actor = source ? static_cast<uint8_t*>(Slot<GetFn>(source, 1)(source)) : nullptr;
        if (actor != h.actor || !g_enabled.load(std::memory_order_relaxed)) {
            ClearHeld(h, g_heldDropped);
        } else if (now - h.ms > kHeldMs) {  // the age before the test: an old entry is never handed over late
            ClearHeld(h, g_heldExpired);
        } else if (!*reinterpret_cast<void* const*>(actor + kPairing + kPairEntry)) {
            ClearHeld(h, g_heldDropped);
        } else if (PairingTest(actor)) {
            waited = now - h.ms;
            hand = actor;
            ClearHeld(h, g_heldHanded);
        }
    }
    ReleaseSRWLockExclusive(&g_heldLock);
    if (hand) {
        const float m = HandStart(hand, effect);
        if (EventLine())
            Log("[starlight] a held Light start handed to the sender (reference %08X, magnitude %.1f) %llu ms after it was held, when the "
                "character was loaded", RefId(hand), m, static_cast<unsigned long long>(waited));
    }
    return r;
}

void HandlerHook(void* msg, void* a2, void* a3, void* a4)
{
    // The handler's getter is `mov rax,[rcx]`: the old-engine reference the pawn is paired with. Read before the game's
    // handler runs (the message is the game's).
    void* const object = msg ? *static_cast<void* const*>(msg) : nullptr;
    g_tramp(msg, a2, a3, a4);
    if (!object || !g_enabled.load(std::memory_order_relaxed)) return;
    if (object != *g_player) {
        // A non-player character whose pawn was carried through a world change (as the player's is): its Light would go dark
        // like the player's, but no such case was found (summons and followers get a new pawn; review fix58rev2 S1: only a
        // mount could be carried, and no world change happens mounted). Logged only, so a play log can show one.
        if (!g_pairTramp || !IsOtherCharacter(object) || !OnOblivionThread()) return;
        int count = 0;
        if (!LitEffect(static_cast<uint8_t*>(object), &count)) return;
        g_npcArrivals.fetch_add(1, std::memory_order_relaxed);
        if (EventLine())
            Log("[starlight] a non-player character's pawn was carried through a world change with its Light effect running "
                "(reference %08X): Light not re-sent (not seen before; please report this line)", RefId(static_cast<const uint8_t*>(object)));
        return;
    }
    g_arrivals.fetch_add(1, std::memory_order_relaxed);
    if (!OnOblivionThread()) {
        g_offOt.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    ResendPlayerLights(static_cast<uint8_t*>(object));
}

// The complete-object table of class `mangled` (its locator has offset 0; exactly one).
const void* const* OwnTable(const GameModule& game, const char* mangled)
{
    const uint8_t* const td = FindTypeDescriptor(game, mangled);
    if (!td) return nullptr;
    const uint32_t tdRva = static_cast<uint32_t>(td - game.base);
    const void* const* found = nullptr;
    auto* p = reinterpret_cast<const uint8_t*>((reinterpret_cast<uintptr_t>(game.rdata.begin) + 3) & ~uintptr_t(3));
    for (; p + sizeof(Col) <= game.rdata.end; p += 4) {
        const auto* col = reinterpret_cast<const Col*>(p);
        if (col->typeDescriptor != tdRva || col->signature != 1 || col->offset != 0 || game.base + col->self != p) continue;
        const auto slots = PointersTo(game, col);
        if (slots.size() != 1 || found) return nullptr;
        found = reinterpret_cast<const void* const*>(slots[0] + 1);
    }
    return found;
}

// Is one of `slots` (the .rdata slots holding a function) slot 1 of the table at +0x38 of class `mangled`?
bool IsPairSlotOf(const GameModule& game, const std::vector<const void* const*>& slots, const char* mangled)
{
    const uint8_t* const td = FindTypeDescriptor(game, mangled);
    if (!td) return false;
    for (const void* const* slot : slots) {
        const void* const* vt = slot - 1;
        if (!game.rdata.Contains(vt - 1)) continue;
        const auto* col = static_cast<const Col*>(vt[-1]);
        if (!game.rdata.Contains(col) || !game.rdata.Contains(reinterpret_cast<const uint8_t*>(col) + sizeof(Col) - 1)) continue;
        if (col->signature == 1 && col->offset == kPairingAt && game.base + col->self == reinterpret_cast<const uint8_t*>(col) &&
            game.base + col->typeDescriptor == td)
            return true;
    }
    return false;
}

bool DiscoverOthers(const GameModule& game, StarlightFixInfo* d, const char** why)
{
    const auto pairs = FindAll(game.text, ParsePattern(kPair));
    uint8_t* pair = nullptr;
    for (uint8_t* p : pairs) {
        for (size_t i = 0; i + 7 <= kPairSpan; ++i)
            if (p[i] == 0x48 && p[i + 1] == 0x8D && p[i + 2] == 0x15 && IsText(game, kPairName, RipTarget(p + i, 3, 7))) {
                if (pair && pair != p) { *why = "the pawn creation found more than once"; return false; }
                pair = p;
                break;
            }
    }
    if (!pair) { *why = "the pawn creation not found (changed by an update or by another mod)"; return false; }
    const auto pairSlots = PointersTo(game, pair);
    if (!IsPairSlotOf(game, pairSlots, ".?AVActor@@") || !IsPairSlotOf(game, pairSlots, ".?AVCharacter@@") ||
        !IsPairSlotOf(game, pairSlots, ".?AVCreature@@")) {
        *why = "the pawn creation is not the characters' pairing slot 1 (RTTI)";
        return false;
    }
    const void* const* actorVt = OwnTable(game, ".?AVActor@@");
    const void* const* charVt = OwnTable(game, ".?AVCharacter@@");
    const void* const* creaVt = OwnTable(game, ".?AVCreature@@");
    if (!actorVt || !charVt || !creaVt) { *why = "the characters' own tables not found (RTTI)"; return false; }
    const uint8_t* const handler = static_cast<const uint8_t*>(d->startHandler);
    if (!MatchesAt(handler + kIsAAt, ParsePattern(kIsA))) { *why = "the start handler's pawn test differs"; return false; }
    const uint8_t* const getter = RipTarget(handler + kIsAAt + kIsAGetter, 1, 5);
    uint8_t* const staticClass = RipTarget(handler + kIsAAt + kIsAStaticClass, 1, 5);
    if (!game.text.Contains(getter) || !MatchesAt(getter, ParsePattern(kPawnGetter)) || !game.text.Contains(staticClass)) {
        *why = "the start handler's pawn getter or class differs";
        return false;
    }
    uint8_t* const update = static_cast<uint8_t*>(const_cast<void*>(d->vtable[2]));
    if (!game.text.Contains(update) || !MatchesAt(update, ParsePattern(kUpdate))) {
        *why = "the Light effect's per-frame update differs (changed by an update or by another mod)";
        return false;
    }
    d->update = update;
    if (!game.text.Contains(d->create) || !MatchesAt(d->create, ParsePattern(kCreatorEntry))) {
        *why = "the Light effect's creator's entry differs (changed by an update or by another mod)";
        return false;
    }
    d->pair = pair;
    d->pawnClass = staticClass;
    d->actorVt = actorVt;
    d->characterVt = charVt;
    d->creatureVt = creaVt;
    return true;
}

bool Discover(const GameModule& game, StarlightFixInfo* d, const char** why)
{
    const auto handlers = FindAll(game.text, ParsePattern(kHandler));
    if (handlers.size() != 1) {
        *why = handlers.empty() ? "the pawn-arrival handler not found (changed by an update or by another mod)" : "the pawn-arrival handler found more than once";
        return false;
    }
    uint8_t* const h = handlers[0];
    if (!IsText(game, kHandlerNameText, RipTarget(h + kHandlerName, 3, 7))) { *why = "the pawn-arrival handler's name differs"; return false; }
    const uint8_t* const getter = RipTarget(h + kHandlerGetter, 1, 5);
    if (!game.text.Contains(getter) || !MatchesAt(getter, ParsePattern(kGetter))) { *why = "the pawn-arrival handler's reference getter differs"; return false; }
    const uint8_t* const actorType = FindTypeDescriptor(game, ".?AVActor@@");
    if (!actorType || RipTarget(h + kHandlerActorType, 3, 7) != actorType) { *why = "the pawn-arrival handler does not cast to Actor (RTTI)"; return false; }

    const auto removes = FindAll(game.text, ParsePattern(kRemove));
    if (removes.size() != 1) { *why = removes.empty() ? "the Light effect's remove not found (changed by an update or by another mod)" : "the Light effect's remove found more than once"; return false; }
    uint8_t* const remove = removes[0];
    uint8_t* const destroy = RipTarget(remove + kRemoveDestroy, 1, 5);
    uint8_t* const refresh = RipTarget(remove + kRemoveRefresh, 1, 5);
    if (!game.text.Contains(destroy) || !MatchesAt(destroy, ParsePattern(kDestroy))) { *why = "the Light effect's destroy differs"; return false; }
    if (!game.text.Contains(refresh) || !MatchesAt(refresh, ParsePattern(kRefresh))) { *why = "the Light effect's refresh differs"; return false; }
    uint8_t* create = nullptr;
    const Pattern tail = ParsePattern(kRefreshTail);
    for (size_t i = 0x60; i < 0x120 && !create; ++i)
        if (MatchesAt(refresh + i, tail)) create = RipTarget(refresh + i + 8, 1, 5);
    if (!create || !game.text.Contains(create)) { *why = "the Light effect's creator not found after its refresh"; return false; }

    const auto slots = PointersTo(game, remove);
    if (slots.size() != 1) { *why = "the Light effect's vtable not found (its remove is not in exactly one table)"; return false; }
    const void* const* vtable = slots[0] - 15;
    const uint8_t* const lightType = FindTypeDescriptor(game, ".?AVLightEffect@@");
    if (!lightType || TypeOf(game, vtable) != lightType) { *why = "the table holding the remove is not LightEffect's (RTTI)"; return false; }
    const auto* const apply = static_cast<const uint8_t*>(vtable[14]);
    if (!game.text.Contains(apply) || !MatchesAt(apply, ParsePattern(kApply)) || RipTarget(apply + kApplyRefresh, 1, 5) != refresh) {
        *why = "the Light effect's apply differs";
        return false;
    }

    const auto starts = FindAll(game.text, ParsePattern(kStart));
    const auto stops = FindAll(game.text, ParsePattern(kStop));
    if (starts.size() != 1 || stops.size() != 1) { *why = "the Light effect's commands not found (changed by an update or by another mod)"; return false; }
    uint8_t* const start = starts[0];
    uint8_t* const stop = stops[0];
    if (start < create || start >= create + 0x400) { *why = "the start command is not in the Light effect's creator"; return false; }
    if (stop < destroy || stop >= destroy + 0x180) { *why = "the stop command is not in the Light effect's destroy"; return false; }
    const char* const name = reinterpret_cast<const char*>(RipTarget(start + kStartName, 3, 7));
    if (!IsText(game, kCommandName, name) || reinterpret_cast<const char*>(RipTarget(stop + kStopName, 3, 7)) != name) {
        *why = "the Light effect's command name differs";
        return false;
    }
    uint8_t* const startHandler = RipTarget(start + kStartHandler, 3, 7);
    uint8_t* const stopHandler = RipTarget(stop + kStopHandler, 3, 7);
    uint8_t* const sendStart = RipTarget(start + kStartSend, 1, 5);
    uint8_t* const sendStop = RipTarget(stop + kStopSend, 1, 5);
    if (!game.text.Contains(startHandler) || !game.text.Contains(stopHandler) || startHandler == stopHandler ||
        !game.text.Contains(sendStart) || !game.text.Contains(sendStop) || sendStart == sendStop) {
        *why = "the Light effect's command handlers or senders differ";
        return false;
    }

    const auto players = FindAll(game.text, ParsePattern(kPlayer));
    if (players.size() != 1) { *why = "the player pointer's use not found"; return false; }
    uint8_t* const player = RipTarget(players[0], 3, 7);
    if (!game.data.Contains(player) || reinterpret_cast<uintptr_t>(player) % 8 != 0) { *why = "the player pointer is not in .data"; return false; }

    d->handler = h;
    d->remove = remove;
    d->refresh = refresh;
    d->destroy = destroy;
    d->create = create;
    d->startSite = start;
    d->stopSite = stop;
    d->sendStart = sendStart;
    d->sendStop = sendStop;
    d->startHandler = startHandler;
    d->stopHandler = stopHandler;
    d->name = name;
    d->vtable = vtable;
    d->player = reinterpret_cast<void* const*>(player);
    return true;
}

}  // namespace

bool StarlightFixDiscover(const GameModule& game, StarlightFixInfo* out, const char** othersWhy)
{
    const char* why = "";
    if (!Discover(game, out, &why)) return false;
    const char* whyOthers = "";
    if (!DiscoverOthers(game, out, &whyOthers)) {
        out->pair = nullptr;
        if (othersWhy) *othersWhy = whyOthers;
    }
    return true;
}

namespace {
// One 64-byte stub near the game's code: +0 trampoline (the entry's first `len` bytes, jmp back), +32 jmp to `hook`.
uint8_t* MakeStub(uint8_t* entry, size_t len, const void* hook, const char** why)
{
    uint8_t* const mem = AllocNearGame(64);
    if (!mem) { *why = "no memory near the game's code"; return nullptr; }
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    uint8_t* const resume = entry + len;
    memcpy(mem, entry, len);
    memcpy(mem + len, jmpAbs, 6);
    memcpy(mem + len + 6, &resume, 8);
    memcpy(mem + 32, jmpAbs, 6);
    memcpy(mem + 32 + 6, &hook, 8);
    DWORD old;
    const int64_t rel = (mem + 32) - (entry + 5);
    if (!VirtualProtect(mem, 64, PAGE_EXECUTE_READ, &old) || rel != static_cast<int32_t>(rel)) {
        FreeOwnCode(mem);
        *why = "a stub could not be made";
        return nullptr;
    }
    FlushInstructionCache(GetCurrentProcess(), mem, 64);
    return mem;
}

bool JumpTo(uint8_t* entry, size_t len, uint8_t* stub)
{
    uint8_t jmp[8] = {0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90};
    const int32_t r32 = static_cast<int32_t>((stub + 32) - (entry + 5));
    memcpy(jmp + 1, &r32, 4);
    return WriteCode(entry, std::span<const uint8_t>(jmp, len));
}

// The other characters' part: the creator's entry jump, the update slot and the pawn creation's entry jump, all or none
// (review R2-1: the held starts rely on the creator clearing a reused light, so the creator is not optional). Each step is
// rolled back if a later one fails; the player's part stays either way.
bool InstallOthers(const GameModule& game, const StarlightFixInfo& d)
{
    void** const updateSlot = const_cast<void**>(&d.vtable[2]);
    if (*updateSlot != d.update) { Log("[starlight] the Light effect's update slot is not the game's (another mod?): other characters not covered"); return false; }
    const char* why = "";
    uint8_t* const cmem = MakeStub(d.create, kCreatorEntryLen, reinterpret_cast<void*>(&CreatorHook), &why);
    uint8_t* const pmem = cmem ? MakeStub(d.pair, kPairEntryLen, reinterpret_cast<void*>(&PairHook), &why) : nullptr;
    if (!cmem || !pmem) {
        if (cmem) FreeOwnCode(cmem);
        Log("[starlight] %s: other characters not covered", why);
        return false;
    }
    g_pawnClass = reinterpret_cast<ClassFn>(d.pawnClass);
    g_actorVt[0] = d.actorVt;
    g_actorVt[1] = d.characterVt;
    g_actorVt[2] = d.creatureVt;
    g_creatorTramp = reinterpret_cast<CreatorFn>(cmem);
    g_pairTramp = reinterpret_cast<PairFn>(pmem);
    g_updateOrig = reinterpret_cast<UpdateFn>(d.update);
    auto undo = [&](int step, const char* what) {
        if (step >= 2) WritePointer(updateSlot, d.update);
        if (step >= 1) WriteCode(d.create, std::span<const uint8_t>(cmem, kCreatorEntryLen));  // the creator's own first bytes back
        g_creatorTramp = nullptr;
        g_pairTramp = nullptr;
        g_updateOrig = nullptr;
        g_updateSlot = nullptr;
        FreeOwnCode(pmem);
        if (step == 0) FreeOwnCode(cmem);  // once jumped to, a stub is left in place (a call may be on its way through it)
        Log("[starlight] could not patch %s: other characters not covered", what);
        return false;
    };
    if (!JumpTo(d.create, kCreatorEntryLen, cmem)) return undo(0, "the Light effect's creator");
    if (!WritePointer(updateSlot, reinterpret_cast<void*>(&UpdateHook))) return undo(1, "the Light effect's update slot");
    g_updateSlot = updateSlot;
    if (!JumpTo(d.pair, kPairEntryLen, pmem)) return undo(2, "the pawn creation");
    g_creator = d.create;
    g_creatorMem = cmem;
    g_pair = d.pair;
    g_pairMem = pmem;
    Log("[starlight] other characters: pawn creation exe+0x%llX (pairing slot 1), Light effect creator exe+0x%llX and update exe+0x%llX "
        "(its table slot 2), start handler's pawn class exe+0x%llX, Actor / Character / Creature tables exe+0x%llX / exe+0x%llX / "
        "exe+0x%llX: covered",
        static_cast<unsigned long long>(d.pair - game.base), static_cast<unsigned long long>(d.create - game.base),
        static_cast<unsigned long long>(d.update - game.base), static_cast<unsigned long long>(d.pawnClass - game.base),
        static_cast<unsigned long long>(reinterpret_cast<const uint8_t*>(d.actorVt) - game.base),
        static_cast<unsigned long long>(reinterpret_cast<const uint8_t*>(d.characterVt) - game.base),
        static_cast<unsigned long long>(reinterpret_cast<const uint8_t*>(d.creatureVt) - game.base));
    return true;
}
}  // namespace

bool ApplyStarlightWorldChangeFix()
{
    const GameModule& game = Game();
    if (g_tramp) { Log("[starlight] fix already installed"); return true; }
    StarlightFixInfo d{};
    const char* why = "";
    // The handler's pattern starts with its own first 5 bytes (the ones the entry jump replaces), so another program's
    // hook there already fails the search ("not found").
    if (!Discover(game, &d, &why)) { Log("[starlight] %s: fix not installed", why); return false; }
    const char* whyOthers = "";
    // The pawn creation's pattern starts with its own first 7 bytes (the entry jump's), so another program's hook there
    // fails the search: then only the player's part is installed.
    const bool others = DiscoverOthers(game, &d, &whyOthers);
    if (!others) d.pair = nullptr;
    uint8_t* const mem = AllocNearGame(64);
    if (!mem) { Log("[starlight] no memory near the game's code: fix not installed"); return false; }
    // mem+0: trampoline (the handler's first 5 bytes, jmp [rip] back); +32: jmp [rip] to HandlerHook
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};
    uint8_t* const resume = d.handler + kHandlerEntry;
    const void* const hook = reinterpret_cast<void*>(&HandlerHook);
    memcpy(mem, d.handler, kHandlerEntry);
    memcpy(mem + kHandlerEntry, jmpAbs, 6);
    memcpy(mem + kHandlerEntry + 6, &resume, 8);
    memcpy(mem + 32, jmpAbs, 6);
    memcpy(mem + 32 + 6, &hook, 8);
    DWORD old;
    if (!VirtualProtect(mem, 64, PAGE_EXECUTE_READ, &old)) { FreeOwnCode(mem); Log("[starlight] could not make the stub executable: fix not installed"); return false; }
    FlushInstructionCache(GetCurrentProcess(), mem, 64);
    const int64_t rel = (mem + 32) - (d.handler + 5);
    if (rel != static_cast<int32_t>(rel)) { FreeOwnCode(mem); Log("[starlight] stub out of reach: fix not installed"); return false; }
    g_player = d.player;
    g_vtable = d.vtable;
    g_sendStart = reinterpret_cast<StartFn>(d.sendStart);
    g_sendStop = reinterpret_cast<StopFn>(d.sendStop);
    g_startHandler = d.startHandler;
    g_stopHandler = d.stopHandler;
    g_name = d.name;
    g_tramp = reinterpret_cast<HandlerFn>(mem);
    g_mem = mem;
    uint8_t jmp[kHandlerEntry] = {0xE9};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(jmp + 1, &r32, 4);
    if (!WriteCode(d.handler, std::span<const uint8_t>(jmp, kHandlerEntry))) {
        g_tramp = nullptr;
        g_mem = nullptr;
        FreeOwnCode(mem);
        Log("[starlight] could not patch the pawn-arrival handler: fix not installed");
        return false;
    }
    g_handler = d.handler;
    if (!others) Log("[starlight] %s: other characters not covered (the player's part is installed)", whyOthers);
    else if (!InstallOthers(game, d)) d.pair = nullptr;
    g_info = d;
    g_info.hook = reinterpret_cast<void*>(&HandlerHook);
    g_info.trampoline = mem;
    g_info.pairHook = g_pairTramp ? reinterpret_cast<void*>(&PairHook) : nullptr;
    g_info.pairTrampoline = g_pairMem;
    g_info.startGuard = reinterpret_cast<void*>(&StartGuard);
    g_info.creatorHook = g_creatorTramp ? reinterpret_cast<void*>(&CreatorHook) : nullptr;
    g_info.updateHook = g_updateSlot ? reinterpret_cast<void*>(&UpdateHook) : nullptr;
    g_info.updateSlot = g_updateSlot;
    g_info.creatorTrampoline = g_creatorMem;
    Log("[starlight] pawn-arrival handler exe+0x%llX, LightEffect vtable exe+0x%llX (remove exe+0x%llX), start exe+0x%llX / stop "
        "exe+0x%llX (handlers exe+0x%llX / exe+0x%llX), player pointer exe+0x%llX: fix installed",
        static_cast<unsigned long long>(d.handler - game.base),
        static_cast<unsigned long long>(reinterpret_cast<const uint8_t*>(d.vtable) - game.base),
        static_cast<unsigned long long>(d.remove - game.base),
        static_cast<unsigned long long>(d.startSite - game.base),
        static_cast<unsigned long long>(d.stopSite - game.base),
        static_cast<unsigned long long>(static_cast<const uint8_t*>(d.startHandler) - game.base),
        static_cast<unsigned long long>(static_cast<const uint8_t*>(d.stopHandler) - game.base),
        static_cast<unsigned long long>(reinterpret_cast<const uint8_t*>(d.player) - game.base));
    return true;
}

// Live: a change is logged (installed only), so a switch made while the game runs can be confirmed from the log.
void SetStarlightWorldChangeFixEnabled(bool enabled)
{
    const bool was = g_enabled.exchange(enabled);
    if (was != enabled && g_tramp) Log("[starlight] StarlightWorldChangeFix switched %s while the game runs", enabled ? "on" : "off");
}

void LogStarlightWorldChangeFixStats()
{
    const uint64_t a = g_arrivals.load(), r = g_resent.load(), u = g_unpaired.load(), o = g_offOt.load(), p = g_repeats.load();
    if (!g_tramp || (a == g_arrivalsLogged && r == g_resentLogged && u == g_unpairedLogged && o == g_offOtLogged && p == g_repeatsLogged)) return;
    char repeats[96] = "";
    if (p) sprintf_s(repeats, "; %llu repeated arrival(s) within 2 s of a send (not sent again)", static_cast<unsigned long long>(p));
    Log("[starlight] the player's pawn arrived after a world change %llu time(s), %llu with a Light effect; Light sent again %llu "
        "time(s), %llu not (no pairing); %llu arrival(s) off the OblivionThread (nothing done)%s",
        static_cast<unsigned long long>(a), static_cast<unsigned long long>(g_withLight.load()), static_cast<unsigned long long>(r),
        static_cast<unsigned long long>(u), static_cast<unsigned long long>(o), repeats);
    g_arrivalsLogged = a;
    g_resentLogged = r;
    g_unpairedLogged = u;
    g_offOtLogged = o;
    g_repeatsLogged = p;
}

void LogStarlightOthersStats()
{
    const uint64_t now[6] = {g_pairs.load(), g_held_total.load(), g_heldHanded.load(), g_guardRan.load() + g_guardSkipped.load(),
                             g_npcArrivals.load(), g_heldStale.load() + g_heldExpired.load() + g_heldDropped.load()};
    if (!g_pairTramp || memcmp(now, g_othersLogged, sizeof now) == 0) return;
    Log("[starlight] other characters: %llu pawn(s) made, %llu with a running Light effect (%llu off the OblivionThread); starts "
        "held %llu (%llu from the creator; it sent %llu itself), handed to the sender %llu when the character was loaded + %llu at once; "
        "held ones dropped: %llu light made again, %llu after 60 s, %llu other; %llu carried non-player pawn(s) with Light (logged "
        "only); on the game thread %llu start(s) handled, %llu without a pawn the handler accepts (nothing done)",
        static_cast<unsigned long long>(now[0]), static_cast<unsigned long long>(g_pairsLit.load()),
        static_cast<unsigned long long>(g_pairOffOt.load()), static_cast<unsigned long long>(now[1]),
        static_cast<unsigned long long>(g_createHeld.load()), static_cast<unsigned long long>(g_createPaired.load()),
        static_cast<unsigned long long>(now[2]), static_cast<unsigned long long>(g_handedNow.load()),
        static_cast<unsigned long long>(g_heldStale.load()), static_cast<unsigned long long>(g_heldExpired.load()),
        static_cast<unsigned long long>(g_heldDropped.load()), static_cast<unsigned long long>(now[4]),
        static_cast<unsigned long long>(g_guardRan.load()), static_cast<unsigned long long>(g_guardSkipped.load()));
    memcpy(g_othersLogged, now, sizeof now);
}

bool StarlightWorldChangeFixState(StarlightFixInfo* out, StarlightFixCounters* counters)
{
    if (!g_handler) return false;
    if (out) *out = g_info;
    if (counters) {
        counters->arrivals = g_arrivals.load();
        counters->withLight = g_withLight.load();
        counters->resent = g_resent.load();
        counters->unpaired = g_unpaired.load();
        counters->offOt = g_offOt.load();
        counters->repeats = g_repeats.load();
        counters->pairs = g_pairs.load();
        counters->pairsLit = g_pairsLit.load();
        counters->pairOffOt = g_pairOffOt.load();
        counters->handedNow = g_handedNow.load();
        counters->held = g_held_total.load();
        counters->createHeld = g_createHeld.load();
        counters->createPaired = g_createPaired.load();
        counters->heldHanded = g_heldHanded.load();
        counters->heldStale = g_heldStale.load();
        counters->heldExpired = g_heldExpired.load();
        counters->heldDropped = g_heldDropped.load();
        counters->guardRan = g_guardRan.load();
        counters->guardSkipped = g_guardSkipped.load();
        counters->npcArrivals = g_npcArrivals.load();
    }
    return true;
}

void StarlightFixTestRedirect(void* fakeTramp, void* fakeStart, void* fakeStop, void* const* fakePlayer)
{
    if (fakeTramp) g_tramp = reinterpret_cast<HandlerFn>(fakeTramp);
    if (fakeStart) g_sendStart = reinterpret_cast<StartFn>(fakeStart);
    if (fakeStop) g_sendStop = reinterpret_cast<StopFn>(fakeStop);
    if (fakePlayer) g_player = fakePlayer;
}

void StarlightFixTestOnOt(int onOt) { g_testOt = onOt < 0 ? 0 : (onOt ? 1 : 2); }

void StarlightFixTestForgetLastSend() { g_lastSendMs = 0; }

void StarlightFixTestOthersClock(uint64_t addMs) { g_testClockAdd = addMs; }

void StarlightFixTestClearHeld()
{
    AcquireSRWLockExclusive(&g_heldLock);
    for (Held& h : g_held) h = {};
    g_heldCount = 0;
    g_lastSweep = 0;
    ReleaseSRWLockExclusive(&g_heldLock);
}

void StarlightFixTestRedirectOthers(void* fakePairTramp, void* fakeStartHandler, void* fakePawnClass, void* fakeCreatorTramp,
                                    void* fakeUpdateOrig)
{
    if (fakeUpdateOrig) g_updateOrig = reinterpret_cast<UpdateFn>(fakeUpdateOrig);
    if (fakeCreatorTramp) g_creatorTramp = reinterpret_cast<CreatorFn>(fakeCreatorTramp);
    if (fakePairTramp) g_pairTramp = reinterpret_cast<PairFn>(fakePairTramp);
    if (fakeStartHandler) g_startHandler = fakeStartHandler;
    if (fakePawnClass) g_pawnClass = reinterpret_cast<ClassFn>(fakePawnClass);
}

}  // namespace opf
