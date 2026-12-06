// PairedRefLoadedGuard (issue #65, S-096; worker gh65 2026-11-30; report and the CreatePreload isolation by pablo-frk;
// the two more sites: worker gh65sites 2026-12-04, from review gh65rev). Public default 0 until release prep.
//
// The crash (findings gh65, build 19115871). Getting arrested and taken to jail closed the game right after the jail's
// loading screen: the old engine's thread runs a reply from the Unreal side, VHandlerClass<VPairingEntry*, bool>
// (Execute exe+0x472A910: skips only a cancelled entry, byte +0x12), whose handler ReverseAltarRefLoadedState
// (exe+0x6554000) reads the entry's old-engine reference (entry+0, getter exe+0xEA20E0 = `mov rax,[rcx]; ret`) and writes
// the reference's "Unreal actor loaded" byte (+0xAD) without a null check. The "unloaded" reply (state 0) comes only from
// AltarActor_EndPlay (exe+0x4829C10) of an adopted pre-placed object; the old engine clears entry+0 at once when it
// releases a reference (pairing manager vtable +0x50, ReleaseEntry exe+0x4597010, at the end of the reference's unpair
// exe+0x6587490) and queues a command (VHandlerClass<VPairingEntry*>, its function exe+0xF5E2C0 clears entry+0x10). So an
// object that ended play on the Unreal side after the old engine had released its reference crashes the game. 72 of the
// game's 89 reply-handler call sites of that getter test the result; this one does not (a check the game's code lacks).
// Our bug since 1.3.0-beta: CreatePreload's wait holds the main pairing queue (owed old-engine frames, up to
// PacingMaxLagFrames), which most likely widens the window from about one frame to many: 9 of 17 arrests crashed with
// CreatePreload=1, 0 of 11 with 0 (reporter). No crash without OblivionPerfFix has been seen.
//
// Two more replies read the reference the same way, after only the entry's "paired" byte (+0x10, which the old engine
// clears later than entry+0): NotifyPrePlacedActorLoadedOnAltar (exe+0x6553E40, the reference's "placed actor loaded" note:
// `cmp dword [ref+0A8h],0` first) and ReverseDoorTeleportation (exe+0x6554080, a door teleport: a virtual call on the
// reference). Not seen in a crash record; the same moment can reach them (review gh65rev). Guarded too (gh65sites).
// Seven more getter calls in the old engine's pairing actions (VATOActionHandlers: PlaySpecialIdle, RequestDockingToDockActor
// (both of its entries), RequestUndockingFromDockActor, SetKnockState_GetUp / _KnockedOut / _Normal) read the reference
// unchecked in the same window (review rev-gh65sites triage); six read [ref+138h] (its Unreal-side object) into a dynamic
// cast whose null result the handler already handles (its own "cast failed" branch: the error note exe+0x4595FA0, exit).
// Guarded too (gh65sites part B).
//
// The fix, one key for the ten sites (each found and installed on its own; a site not found logs one line and the others
// still install; one line "N of M sites guarded"). Start-up only; a foreign hook on a site = that site not installed.
// - ReverseAltarRefLoadedState: the handler's getter call (exe+0x6554025) goes to a 34-byte stub:
//     mov rax,[rcx]; test rax,rax; jz +1; ret; mov rcx,&skips; lock inc qword [rcx]; mov rax,&scratch; ret
//   i.e. the getter itself, and for a released reference (null) the address of a scratch block of ours, so the handler's
//   write lands there and nothing else changes. Identical whenever the reference exists; for a released one stock crashes,
//   and with the guard the old object keeps its mark, as after the game's own releases of a loaded object (gh65 c1: 3 of 74
//   releases left +0xAD = 1 with no reply). The faulting instruction keeps its address.
// - NotifyPrePlacedActorLoadedOnAltar: the same stub at its getter call (exe+0x6553E7B), with a zeroed stand-in block of
//   its own (nothing writes it): for a released reference the handler reads stand-in+0xA8 = 0 and takes its own "nothing
//   to do" branch to its exit (the branch it takes for a reference whose +0xA8 is 0, and the exit of its two earlier
//   checks), so it does nothing. Only the call's 4 target bytes change.
// - ReverseDoorTeleportation: the handler's `mov rcx,rdi; call getter` (8 bytes at exe+0x65540D4) becomes `jmp stub` and a
//   3-byte nop; the stub does the same two steps (`mov rcx,rdi; mov rax,[rcx]`) and jumps back to the next instruction
//   (exe+0x65540DC), or, for a released reference, counts it and jumps to the handler's own exit (exe+0x6554157, where
//   its four earlier checks go: no teleport, as for an entry the game finds unpaired). The virtual call that would read
//   through the null reference keeps its address. Present reference: the same registers and memory as the game's call
//   (the stub's flags and the missing return-address push below rsp are dead). The stub gets the handler's own unwind codes
//   (SizeOfProlog 0, handler flags cleared) through RtlAddFunctionTable, so a stack walk through it reaches the handler's
//   caller.
// - The six [ref+138h] sites: the getter stub with the zeroed stand-in (0x200 bytes; the reads are at +0xA8 and +0x138):
//   [stand-in+138h] = 0, __RTDynamicCast(null) = null (its first test), so the handler takes its own cast-failed branch,
//   which reads nothing through the stand-in. Identical whenever the reference exists (the stub is the getter).
// - RequestDockingToDockActor's second entry (the dock actor, getter call +0xAF, its vtable read unchecked when the first
//   cast succeeded): the door's detour at +0xAC, the null exit = the handler's cast-failed branch (+0xBC: the error note,
//   exit). Where stock does not crash (first cast failed) it takes that same branch with the same registers that branch
//   reads, so the result is identical there too.
#include "common.h"

namespace opf {
namespace {

constexpr const char* kGetter = "48 8B 01 C3";  // mov rax,[rcx]; ret

// ReverseAltarRefLoadedState (exe+0x6554000):
//   mov [rsp+8],rbx; push rdi; sub rsp,30h; movzx edi,dl; mov rbx,rcx; lea rcx,[scope]; call; nop
//   test rbx,rbx; je +0F; mov rcx,rbx; call [getter]; mov [rax+0ADh],dil
constexpr const char* kLoadedHandler =
    "48 89 5C 24 08 57 48 83 EC 30 0F B6 FA 48 8B D9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 48 85 DB 74 0F 48 8B CB "
    "E8 ?? ?? ?? ?? 40 88 B8 AD 00 00 00";

// NotifyPrePlacedActorLoadedOnAltar (exe+0x6553E40), the whole function (244 bytes, rel32 and rip displacements
// wildcarded): prologue; scope; test rbx,rbx; je EXIT; mov rcx,rbx; call paired (movzx eax,[rcx+10h]); test al,al;
// je EXIT; mov rcx,rbx; call getter (+0x3B); mov rdi,rax; cmp dword [rax+0A8h],0; je EXIT; ... (the reference's list
// update, then mov dword [rdi+0A8h],0); EXIT (+0xDE): call scope; epilogue
constexpr const char* kPlacedHandler =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48 8B D9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 48 85 DB 0F 84 ?? ?? ?? ?? "
    "48 8B CB E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8B F8 83 B8 A8 00 00 00 00 0F 84 ?? ?? ?? ?? "
    "48 8B C8 E8 ?? ?? ?? ?? 48 8B F0 48 8D 58 68 4C 8B 40 70 4D 85 C0 75 05 4C 39 03 74 56 48 8B CB 48 8B D3 48 85 DB "
    "74 4B 48 39 39 74 0E 48 8B D1 48 8B 49 08 48 85 C9 75 EF EB 38 48 3B CB 75 21 4D 85 C0 74 13 49 8B 40 08 48 89 46 70 "
    "49 8B 00 48 89 03 49 8B C8 EB 11 48 C7 03 00 00 00 00 EB 12 48 8B 41 08 48 89 42 08 BA 10 00 00 00 E8 ?? ?? ?? ?? "
    "48 83 7B 08 00 75 0A 48 83 3B 00 75 04 C6 46 60 01 C7 87 A8 00 00 00 00 00 00 00 E8 ?? ?? ?? ?? 90 48 8B 5C 24 40 "
    "48 8B 74 24 48 48 83 C4 30 5F C3";
constexpr size_t kPlacedJcc[] = {0x22, 0x32, 0x4A};  // je rel32: the entry, its paired byte, the reference's +0xA8

// ReverseDoorTeleportation (exe+0x6554080), the whole function (237 bytes): prologue (rbx = the second entry, rdi = the
// first); scope; test rdi,rdi; je EXIT; mov rcx,rdi; call paired; test al,al; je EXIT; test rbx,rbx; je EXIT; mov rcx,rbx;
// call paired; test al,al; je EXIT; SITE (+0x54): mov rcx,rdi; call getter; BACK (+0x5C): mov rdi,rax; mov rdx,[rax];
// mov rcx,rax; call [rdx+310h] (the first read through the reference); dynamic cast; mov rcx,rbx; call getter (+0x91; this
// one is tested); test rsi,rsi; je EXIT; test rax,rax; je EXIT; the teleport (call [r10+198h]); EXIT (+0xD7): call scope;
// epilogue
constexpr const char* kDoorHandler =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 48 8B DA 48 8B F9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 48 85 FF "
    "0F 84 ?? ?? ?? ?? 48 8B CF E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 85 DB 0F 84 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? "
    "84 C0 0F 84 ?? ?? ?? ?? 48 8B CF E8 ?? ?? ?? ?? 48 8B F8 48 8B 10 48 8B C8 FF 92 10 03 00 00 48 8B C8 "
    "C7 44 24 20 00 00 00 00 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 E8 ?? ?? ?? ?? 48 8B F0 48 8B CB "
    "E8 ?? ?? ?? ?? 4C 8B C0 48 85 F6 74 39 48 85 C0 74 34 0F 10 8F F8 00 00 00 4C 8B 16 F3 0F 7E 87 00 01 00 00 "
    "66 0F 7E 44 24 28 66 48 0F D6 4C 24 20 44 8B 8F F0 00 00 00 48 8B D7 48 8B CE 41 FF 92 98 01 00 00 90 "
    "E8 ?? ?? ?? ?? 90 48 8B 5C 24 50 48 8B 74 24 58 48 83 C4 40 5F C3";
constexpr size_t kDoorJcc[] = {0x25, 0x35, 0x3E, 0x4E};  // je rel32: both entries and their paired bytes
constexpr size_t kDoorGetter2 = 0x91;                     // the second entry's getter call (tested by the game)


// The old engine's pairing actions (VATOActionHandlers), same window (gh65sites part B, review rev-gh65sites triage). Each:
// prologue; scope; test entry; je ERR0; paired(entry); je ERR0; [second entry: the same two checks]; ref = getter;
// cast = __RTDynamicCast([ref+138h], ...) (the reference's Unreal-side object, the unchecked read); test cast; jne WORK;
// lea rdx,[msg]; jmp ERR (= ERR0 + 7, the shared "call the error note exe+0x4595FA0, then exit" tail; ERR0 = lea rdx,[msg0]
// of the entry checks). With the zeroed stand-in the read gives 0, the cast of null gives null (its own first test) and
// the handler takes its own cast-failed branch; the stand-in is not used on that branch.
// PlaySpecialIdle (exe+0x6556490, whole function, 368 bytes): getter call +0x4E, [ref+138h] at +0x6C
constexpr const char* kIdleHandler =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 40 45 0F B6 F9 45 8B F0 48 8B EA 48 8B "
    "D9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 48 85 DB 0F 84 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 84 C0 0F 84 ?? "
    "?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8B F0 33 FF 89 7C 24 20 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 "
    "48 8B 88 38 01 00 00 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 75 0C 48 8D 15 ?? ?? ?? ?? E9 ?? ?? ?? ?? 48 85 ED 74 "
    "0D 48 8B CD E8 ?? ?? ?? ?? 48 8B E8 EB 03 48 8B EF 45 85 F6 78 35 41 8B CE E8 ?? ?? ?? ?? 48 8B C8 89 7C 24 "
    "20 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 75 09 48 8D 15 ?? ?? ?? "
    "?? EB 60 48 8B 03 48 8B D6 48 8B CB FF 90 80 0B 00 00 48 8B 03 4C 8B C5 48 8B D6 48 8B CB FF 90 60 09 00 00 "
    "45 84 FF 74 13 4C 8B CD 4C 8B C7 48 8B D6 48 8B CB E8 ?? ?? ?? ?? EB 3D 48 8B CF E8 ?? ?? ?? ?? 48 8B 03 48 "
    "8B D6 48 8B CB FF 90 90 00 00 00 33 C9 E8 ?? ?? ?? ?? EB 1D 48 8D 15 ?? ?? ?? ?? C7 44 24 20 FF FF FF FF 45 "
    "33 C9 45 33 C0 33 C9 E8 ?? ?? ?? ?? 90 E8 ?? ?? ?? ?? 90 48 8B 5C 24 60 48 8B 6C 24 68 48 8B 74 24 70 48 83 "
    "C4 40 41 5F 41 5E 5F C3";
// RequestDockingToDockActor (exe+0x65567C0, its first 200 bytes; +0xAC..+0xB3 wildcarded: the dock-actor site):
// getter call +0x7D, [ref+138h] at +0x9D
constexpr const char* kDockHandler =
    "48 8B C4 48 89 58 18 48 89 70 20 55 57 41 54 41 56 41 57 48 8D 68 A1 48 81 EC 00 01 00 00 0F 29 78 C8 44 0F "
    "29 40 B8 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 07 48 8B FA 48 8B D9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 "
    "48 85 DB 0F 84 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 85 FF 0F 84 ?? ?? ?? ?? 48 8B "
    "CF E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8B F0 45 33 E4 44 89 64 24 20 4C 8D 0D "
    "?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 48 8B 88 38 01 00 00 E8 ?? ?? ?? ?? 48 8B D8 ?? ?? ?? ?? ?? ?? ?? ?? "
    "48 8B F8 48 85 DB 75 0C 48 8D 15 ?? ?? ?? ?? E9 ?? ?? ?? ??";
// RequestUndockingFromDockActor (exe+0x6556CB0, whole function, 383 bytes): getter call +0x3B, [ref+138h] at +0x59
constexpr const char* kUndockHandler =
    "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 40 48 8B D9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 48 85 DB 0F 84 "
    "?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8B F0 33 DB 89 5C 24 "
    "20 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 48 8B 88 38 01 00 00 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 75 "
    "0C 48 8D 15 ?? ?? ?? ?? E9 ?? ?? ?? ?? 4C 8B 80 08 02 00 00 4D 85 C0 74 33 0F B6 98 01 02 00 00 B8 05 00 00 "
    "00 B9 0A 00 00 00 3A D9 0F 44 C1 88 87 01 02 00 00 48 8B D6 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 88 9F 01 02 "
    "00 00 EB 63 48 8B 06 48 8B CE FF 90 80 07 00 00 48 85 C0 74 5C 48 8B 06 48 8B CE FF 90 80 07 00 00 48 8B F8 "
    "89 5C 24 20 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 48 8B 88 38 01 00 00 E8 ?? ?? ?? ?? 48 8B D8 C6 "
    "80 01 02 00 00 05 45 33 C0 48 8B D7 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? C6 83 01 02 00 00 00 48 85 C0 74 05 "
    "8B 40 10 EB 05 B8 FF FF FF FF 89 44 24 50 4C 8D 4C 24 50 4C 8D 05 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 48 8B CE "
    "E8 ?? ?? ?? ?? EB 1E 48 8D 15 ?? ?? ?? ?? B8 FF FF FF FF 89 44 24 20 45 33 C9 45 33 C0 33 C9 E8 ?? ?? ?? ?? "
    "90 E8 ?? ?? ?? ?? 90 48 8B 5C 24 58 48 8B 74 24 60 48 83 C4 40 5F C3";
// SetKnockState_GetUp (exe+0x6558420, whole function, 147 bytes): getter call +0x2A, [ref+138h] at +0x47
constexpr const char* kGetUpHandler =
    "40 53 48 83 EC 40 48 8B D9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 48 85 DB 74 4F 48 8B CB E8 ?? ?? ?? ?? 84 "
    "C0 74 43 48 8B CB E8 ?? ?? ?? ?? C7 44 24 20 00 00 00 00 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 48 "
    "8B 88 38 01 00 00 E8 ?? ?? ?? ?? 48 85 C0 75 09 48 8D 15 ?? ?? ?? ?? EB 10 C6 80 00 02 00 00 06 EB 1D 48 8D "
    "15 ?? ?? ?? ?? C7 44 24 20 FF FF FF FF 45 33 C9 45 33 C0 33 C9 E8 ?? ?? ?? ?? 90 E8 ?? ?? ?? ?? 90 48 83 C4 "
    "40 5B C3";
// SetKnockState_KnockedOut (exe+0x65584C0, whole function, 248 bytes): getter call +0x36, [ref+138h] at +0x56
constexpr const char* kKnockedOutHandler =
    "48 89 5C 24 08 57 48 83 EC 40 48 8B D9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 48 85 DB 0F 84 ?? ?? ?? ?? 48 "
    "8B CB E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8B D8 C7 44 24 20 00 00 00 00 4C 8D "
    "0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 48 8B 88 38 01 00 00 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 75 09 48 8D "
    "15 ?? ?? ?? ?? EB 5E C6 80 00 02 00 00 03 48 8D 8B 48 01 00 00 E8 ?? ?? ?? ?? 48 8B 07 48 8B CF FF 90 18 07 "
    "00 00 85 C0 74 20 48 8B 03 48 8B CB FF 90 80 07 00 00 48 8B CB 48 85 C0 74 07 E8 ?? ?? ?? ?? EB 05 E8 ?? ?? "
    "?? ?? 48 8D 93 88 00 00 00 33 C9 44 8D 41 40 E8 ?? ?? ?? ?? EB 1D 48 8D 15 ?? ?? ?? ?? C7 44 24 20 FF FF FF "
    "FF 45 33 C9 45 33 C0 33 C9 E8 ?? ?? ?? ?? 90 E8 ?? ?? ?? ?? 90 48 8B 5C 24 50 48 83 C4 40 5F C3";
// SetKnockState_Normal (exe+0x65585C0, whole function, 147 bytes): getter call +0x2A, [ref+138h] at +0x47
constexpr const char* kNormalHandler =
    "40 53 48 83 EC 40 48 8B D9 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 90 48 85 DB 74 4F 48 8B CB E8 ?? ?? ?? ?? 84 "
    "C0 74 43 48 8B CB E8 ?? ?? ?? ?? C7 44 24 20 00 00 00 00 4C 8D 0D ?? ?? ?? ?? 4C 8D 05 ?? ?? ?? ?? 33 D2 48 "
    "8B 88 38 01 00 00 E8 ?? ?? ?? ?? 48 85 C0 75 09 48 8D 15 ?? ?? ?? ?? EB 10 C6 80 00 02 00 00 00 EB 1D 48 8D "
    "15 ?? ?? ?? ?? C7 44 24 20 FF FF FF FF 45 33 C9 45 33 C0 33 C9 E8 ?? ?? ?? ?? 90 E8 ?? ?? ?? ?? 90 48 83 C4 "
    "40 5B C3";
// RequestDockingToDockActor's ERR0 (exe+0x6556C4F): lea rdx,[msg]; ERR: mov dword [rsp+20h],-1; xor r9d,r9d;
// xor r8d,r8d; xor ecx,ecx; call note; nop; call scope
constexpr const char* kDockTail =
    "48 8D 15 ?? ?? ?? ?? C7 44 24 20 FF FF FF FF 45 33 C9 45 33 C0 33 C9 E8 ?? ?? ?? ?? 90 E8 ?? ?? ?? ?? 90";
// RequestDockingToDockActor: the second entry's getter call (+0xAC: mov rcx,rdi; call getter) feeds `test rbx,rbx; jne
// WORK; lea rdx,[msg]; jmp ERR` (+0xBC, the cast-failed branch), then WORK reads the second reference's vtable unchecked.
constexpr size_t kDockGetter2Site = 0xAC, kDockCastFailed = 0xBC;

enum class Kind : uint8_t {
    Getter,  // the getter call -> the getter stub (null -> a block of ours)
    Detour,  // `mov rcx,rdi; call getter` -> jmp to the detour stub (null -> the handler's own exit)
};
struct SiteDef {
    const char* name;      // log lines
    const char* scope;     // the handler's scope name (checked in .rdata)
    const char* pattern;   // from the handler's start
    const char* label;     // stats line
    Kind kind;
    bool scratch;          // Getter: the written scratch block (else the zeroed stand-in)
    uint16_t scopeAt;      // lea rcx,[scope]
    uint16_t call;         // E8 [getter] (the unchecked one)
    uint16_t site;         // the bytes we write (Getter: the call; Detour: the mov before it)
    uint16_t exit;         // Detour: where a released reference goes (Getter: reported only; 0 = none)
    uint16_t jcc[4];       // je rel32 of the entry checks: all to one label T
    uint8_t jccCount;
    uint16_t jccTo;        // T must be fn + jccTo (0 = any)
    uint16_t jmpErr;       // E9 rel32 of the cast-failed branch: must go to T + 7 (0 = none)
    const char* tail;      // a pattern at T (nullptr = none; T lies in the pattern)
    uint16_t call2;        // another getter call that must reach the same getter (0 = none)
};
#define OPF_V "VT_R_VLevelsPairingUtils::"
#define OPF_A "VT_R_VATOActionHandlers::"
const SiteDef kSites[kPairedRefSites] = {
    {"ReverseAltarRefLoadedState", OPF_V "ReverseAltarRefLoadedState", kLoadedHandler, "\"actor loaded\"", Kind::Getter, true,
     0x10, 0x25, 0x25, 0, {}, 0, 0, 0, nullptr, 0},
    {"NotifyPrePlacedActorLoadedOnAltar", OPF_V "NotifyPrePlacedActorLoadedOnAltar", kPlacedHandler, "\"placed actor loaded\"",
     Kind::Getter, false, 0x12, 0x3B, 0x3B, 0xDE, {0x22, 0x32, 0x4A}, 3, 0xDE, 0, nullptr, 0},
    {"ReverseDoorTeleportation", OPF_V "ReverseDoorTeleportation", kDoorHandler, "door teleport", Kind::Detour, false, 0x15,
     0x57, 0x54, 0xD7, {0x25, 0x35, 0x3E, 0x4E}, 4, 0xD7, 0, nullptr, kDoorGetter2},
    {"PlaySpecialIdle", OPF_A "PlaySpecialIdle", kIdleHandler, "special idle", Kind::Getter, false, 0x25, 0x4E, 0x4E, 0,
     {0x35, 0x45}, 2, 0x134, 0x87, nullptr, 0x94},
    {"RequestDockingToDockActor", OPF_A "RequestDockingToDockActor", kDockHandler, "docking", Kind::Getter, false, 0x3B, 0x7D,
     0x7D, 0, {0x4B, 0x5B, 0x64, 0x74}, 4, 0x48F, 0xC3, kDockTail, 0},
    {"RequestDockingToDockActor (dock actor)", OPF_A "RequestDockingToDockActor", kDockHandler, "dock actor", Kind::Detour,
     false, 0x3B, 0xAF, kDockGetter2Site, kDockCastFailed, {0x4B, 0x5B, 0x64, 0x74}, 4, 0x48F, 0xC3, kDockTail, 0},
    {"RequestUndockingFromDockActor", OPF_A "RequestUndockingFromDockActor", kUndockHandler, "undocking", Kind::Getter, false,
     0x12, 0x3B, 0x3B, 0, {0x22, 0x32}, 2, 0x14B, 0x74, nullptr, 0},
    {"SetKnockState_GetUp", OPF_A "SetKnockState_GetUp", kGetUpHandler, "knock state get up", Kind::Getter, false, 0x09, 0x2A,
     0x2A, 0, {}, 0, 0, 0, nullptr, 0},
    {"SetKnockState_KnockedOut", OPF_A "SetKnockState_KnockedOut", kKnockedOutHandler, "knocked out", Kind::Getter, false,
     0x0D, 0x36, 0x36, 0, {0x1D, 0x2D}, 2, 0xCA, 0, nullptr, 0},
    {"SetKnockState_Normal", OPF_A "SetKnockState_Normal", kNormalHandler, "knock state normal", Kind::Getter, false, 0x09,
     0x2A, 0x2A, 0, {}, 0, 0, 0, nullptr, 0},
};
#undef OPF_V
#undef OPF_A

struct Counter {
    volatile uint64_t n = 0;  // written by the stub
    uint8_t pad[56] = {};     // one cache line per site
};
struct SiteState {
    uint8_t* handler = nullptr;
    uint8_t* site = nullptr;  // installed: the bytes we wrote
    uint8_t* stub = nullptr;
    bool unwind = false;      // Detour: the stub's unwind info registered
};
SiteState g_state[kPairedRefSites];
alignas(64) Counter g_skips[kPairedRefSites];
uint64_t g_skipsLogged[kPairedRefSites] = {};
alignas(64) uint8_t g_scratch[0x100] = {};  // ReverseAltarRefLoadedState: the released reference's stand-in (written at +0xAD)
// the other getter sites: read at +0xA8 (dword) and +0x138 (qword), both 0; never written (every write through it is on a
// branch a zero value does not take)
alignas(64) uint8_t g_standIn[0x200] = {};

// the getter stub, for a counter and a stand-in block
size_t BuildStub(uint8_t* out, volatile uint64_t* counter, uint8_t* scratch)
{
    static const uint8_t head[] = {0x48, 0x8B, 0x01, 0x48, 0x85, 0xC0, 0x74, 0x01, 0xC3, 0x48, 0xB9};
    size_t n = 0;
    memcpy(out + n, head, sizeof head);
    n += sizeof head;
    const uint64_t c = reinterpret_cast<uint64_t>(counter), s = reinterpret_cast<uint64_t>(scratch);
    memcpy(out + n, &c, 8);
    n += 8;
    static const uint8_t inc[] = {0xF0, 0x48, 0xFF, 0x01, 0x48, 0xB8};
    memcpy(out + n, inc, sizeof inc);
    n += sizeof inc;
    memcpy(out + n, &s, 8);
    n += 8;
    out[n++] = 0xC3;
    return n;  // 34
}

// the detour stub (51 bytes; the entry in rdi):
//   mov rcx,rdi; mov rax,[rcx]; test rax,rax; jz +0D; mov r11,back; jmp r11
//   mov rcx,&skips; lock inc qword [rcx]; mov r11,exit; jmp r11
// `jmp r11`, not `jmp [rip]`: the unwinder takes a `jmp [rip+x]` for an epilogue (a tail call) and would unwind a pc there
// as a leaf (seen in our unwind test). r11 is volatile and dead at both targets: the game's getter call before them
// leaves no promise about it, and both continue with code that sets what it uses.
size_t BuildDoorStub(uint8_t* out, volatile uint64_t* counter, const uint8_t* back, const uint8_t* exit)
{
    static const uint8_t head[] = {0x48, 0x8B, 0xCF, 0x48, 0x8B, 0x01, 0x48, 0x85, 0xC0, 0x74, 0x0D, 0x49, 0xBB};
    static const uint8_t jmpR11[] = {0x41, 0xFF, 0xE3};
    static const uint8_t inc[] = {0xF0, 0x48, 0xFF, 0x01, 0x49, 0xBB};
    size_t n = 0;
    memcpy(out + n, head, sizeof head);
    n += sizeof head;
    memcpy(out + n, &back, 8);
    n += 8;
    memcpy(out + n, jmpR11, sizeof jmpR11);
    n += sizeof jmpR11;
    out[n++] = 0x48;
    out[n++] = 0xB9;
    const uint64_t c = reinterpret_cast<uint64_t>(counter);
    memcpy(out + n, &c, 8);
    n += 8;
    memcpy(out + n, inc, sizeof inc);
    n += sizeof inc;
    memcpy(out + n, &exit, 8);
    n += 8;
    memcpy(out + n, jmpR11, sizeof jmpR11);
    n += sizeof jmpR11;
    return n;  // 51
}

// A detour stub's unwind info: it runs in the handler's frame after its prolog, so the handler's own unwind codes with
// SizeOfProlog 0 and every code's CodeOffset 0 (the unwinder skips a code whose CodeOffset lies beyond the pc's offset in
// the function, whatever SizeOfProlog says: seen in our unwind test). The handler's info carries an exception /
// termination handler (flags 1 / 2: the C++ frame handler for its scope object and the security cookie); the copy has
// none (flags 0): the stub runs no C++ code, holds no object and calls nothing, so no handler is owed there; only a stack
// walk through the stub uses this info. Chained info (flag 4), an unknown code or more than 28 code slots: none (0).
constexpr size_t kStubCode = 0, kStubUnwind = 0x40, kStubTable = 0x80, kStubMem = 0xC0;
size_t DetourUnwind(const uint8_t* base, const uint8_t* fnAt, uint8_t* out, size_t cap, const uint8_t* site = nullptr)
{
    // the entry covering the patched site must be the one that starts at the handler (no split into chained fragments)
    const RUNTIME_FUNCTION* const f = TaskMapGameFunction(base, site ? site : fnAt);
    if (!f || base + f->BeginAddress != fnAt) return 0;
    const uint8_t* const ui = base + f->UnwindData;
    if ((ui[0] & 7) != 1 || (ui[0] >> 3) & 4) return 0;
    const size_t n = 4 + 2 * static_cast<size_t>((ui[2] + 1) & ~1);
    if (n > cap) return 0;
    memcpy(out, ui, n);
    out[0] = 1;  // version 1, no handler
    out[1] = 0;  // SizeOfProlog
    for (size_t k = 0; k < ui[2];) {  // each code: CodeOffset 0; slots per code by its operation
        const uint8_t op = ui[5 + 2 * k] & 0xF, info = ui[5 + 2 * k] >> 4;
        size_t slots = 0;
        switch (op) {
        case 0: case 2: case 3: case 10: slots = 1; break;  // push, alloc small, set frame, machine frame
        case 1: slots = info ? 3 : 2; break;                // alloc large
        case 4: case 8: slots = 2; break;                   // save nonvol, save xmm128
        case 5: case 9: slots = 3; break;                   // the far forms
        default: return 0;
        }
        out[4 + 2 * k] = 0;
        k += slots;
        if (k > ui[2]) return 0;
    }
    return n;
}

uint8_t* JccTarget(uint8_t* insn) { return insn + 6 + *reinterpret_cast<const int32_t*>(insn + 2); }
uint8_t* JmpTarget(uint8_t* insn) { return insn + 5 + *reinterpret_cast<const int32_t*>(insn + 1); }

bool SiteFail(int which, const char* why)
{
    Log("[pairedref] %s: %s: this site not guarded", kSites[which].name, why);
    return false;
}

bool InstallSite(int which)
{
    const SiteDef& def = kSites[which];
    PairedRefInfo d{};
    if (!PairedRefDiscover(Game(), which, &d)) return false;  // one line logged
    uint8_t* const mem = AllocNearGame(kStubMem);
    if (!mem) return SiteFail(which, "no memory near the game's code");
    uint8_t* const stub = mem + kStubCode;
    const bool detour = def.kind == Kind::Detour;
    bool unwind = false;
    auto* const table = reinterpret_cast<RUNTIME_FUNCTION*>(mem + kStubTable);
    if (detour) {
        const size_t len = BuildDoorStub(stub, &g_skips[which].n, d.handler + def.call + 5, d.exit);
        if (DetourUnwind(Game().base, d.handler, mem + kStubUnwind, kStubTable - kStubUnwind, d.site)) {
            table->BeginAddress = static_cast<DWORD>(kStubCode);
            table->EndAddress = static_cast<DWORD>(kStubCode + len);
            table->UnwindData = static_cast<DWORD>(kStubUnwind);
            unwind = true;
        }
    } else {
        BuildStub(stub, &g_skips[which].n, def.scratch ? g_scratch : g_standIn);
    }
    DWORD old;
    if (!VirtualProtect(mem, kStubMem, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return SiteFail(which, "stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, kStubMem);
    const int64_t rel = stub - (d.site + 5);
    if (rel != static_cast<int32_t>(rel)) {
        FreeOwnCode(mem);
        return SiteFail(which, "stub out of reach");
    }
    if (unwind && !RtlAddFunctionTable(table, 1, reinterpret_cast<DWORD64>(mem))) unwind = false;
    if (detour && !unwind) Log("[pairedref] %s: no unwind info for the stub (a stack walk through it will not walk)", def.name);
    const int32_t r32 = static_cast<int32_t>(rel);
    // Getter: the call -> the stub (E8 kept); Detour: `mov rcx,rdi; call getter` -> jmp stub; 3-byte nop
    uint8_t patch[8] = {static_cast<uint8_t>(detour ? 0xE9 : 0xE8), 0, 0, 0, 0, 0x0F, 0x1F, 0x00};
    memcpy(patch + 1, &r32, 4);
    if (!WriteCode(d.site, std::span<const uint8_t>(patch, detour ? 8 : 5))) {
        if (unwind) RtlDeleteFunctionTable(table);
        FreeOwnCode(mem);
        return SiteFail(which, "could not write the handler's code");
    }
    g_state[which] = SiteState{d.handler, d.site, stub, unwind};
    const auto rva = [](const uint8_t* p) { return static_cast<unsigned long long>(p - Game().base); };
    if (which == kPairedRefLoaded)
        Log("[pairedref] ReverseAltarRefLoadedState exe+0x%llX (getter exe+0x%llX): a released reference's \"actor loaded\" "
            "write is skipped (counted); installed",
            rva(d.handler), rva(d.getter));
    else if (!detour)
        Log("[pairedref] %s exe+0x%llX (getter call exe+0x%llX): a released reference reads our zeroed stand-in and takes the "
            "handler's own %s branch (counted); installed",
            def.name, rva(d.handler), rva(d.site), def.exit ? "exit" : "cast-failed");
    else
        Log("[pairedref] %s exe+0x%llX (exe+0x%llX -> stub): a released reference takes the handler's own %s exe+0x%llX "
            "(counted); installed",
            def.name, rva(d.handler), rva(d.site), which == kPairedRefDoor ? "exit" : "cast-failed branch", rva(d.exit));
    return true;
}

}  // namespace

// ---- PairedRefLoadedGuard ----

bool PairedRefDiscover(const GameModule& game, int which, PairedRefInfo* out)
{
    if (which < 0 || which >= kPairedRefSites) return false;
    const SiteDef& def = kSites[which];
    const auto hits = FindAll(game.text, ParsePattern(def.pattern));
    if (hits.size() != 1) {
        Log("[pairedref] %s not found (%zu matches; changed by an update or by another mod): this site not guarded", def.name,
            hits.size());
        return false;
    }
    uint8_t* const fn = hits[0];
    const size_t len = strlen(def.scope) + 1;
    const char* const scope = reinterpret_cast<const char*>(RipTarget(fn + def.scopeAt, 3, 7));
    if (!game.rdata.Contains(scope) || !game.rdata.Contains(scope + len - 1) || memcmp(scope, def.scope, len) != 0) {
        Log("[pairedref] %s: the handler's scope name differs: this site not guarded", def.name);
        return false;
    }
    uint8_t* const getter = RipTarget(fn + def.call, 1, 5);
    if (!game.text.Contains(getter) || !MatchesAt(getter, ParsePattern(kGetter)) ||
        (def.call2 && RipTarget(fn + def.call2, 1, 5) != getter)) {
        Log("[pairedref] %s: the handler's reference getter differs: this site not guarded", def.name);
        return false;
    }
    if (def.kind == Kind::Detour && (memcmp(fn + def.site, "\x48\x8B\xCF\xE8", 4) != 0 || def.site + 3 != def.call)) {
        Log("[pairedref] %s: the handler's code at the site differs: this site not guarded", def.name);
        return false;
    }
    uint8_t* const t = def.jccCount ? JccTarget(fn + def.jcc[0]) : nullptr;
    bool same = true;
    for (size_t i = 1; i < def.jccCount; ++i) same = same && JccTarget(fn + def.jcc[i]) == t;
    if (def.jccTo) same = same && t == fn + def.jccTo;
    if (def.jmpErr) same = same && fn[def.jmpErr] == 0xE9 && JmpTarget(fn + def.jmpErr) == t + 7;
    if (def.tail) same = same && game.text.Contains(t) && MatchesAt(t, ParsePattern(def.tail));
    if (!same) {
        Log("[pairedref] %s: the handler's checks do not all go to its exit: this site not guarded", def.name);
        return false;
    }
    out->handler = fn;
    out->site = fn + def.site;
    out->getter = getter;
    out->exit = def.exit ? fn + def.exit : nullptr;
    out->stub = g_state[which].stub;
    return true;
}

bool InstallPairedRefLoadedGuard(bool beforeGameCode, unsigned sites)
{
    bool any = false, all = true;
    for (int i = 0; i < kPairedRefSites; ++i)
        if (sites & (1u << i)) {
            if (g_state[i].site) any = true;
            else all = false;
        }
    if (all) return true;
    if (!beforeGameCode) {
        Log("[pairedref] only installed while the game starts: PairedRefLoadedGuard not installed");
        return any;
    }
    int asked = 0, guarded = 0;
    for (int i = 0; i < kPairedRefSites; ++i) {
        if (!(sites & (1u << i))) continue;
        ++asked;
        if (!g_state[i].site) InstallSite(i);
        if (g_state[i].site) ++guarded;
    }
    if (!guarded) Log("[pairedref] no site guarded: PairedRefLoadedGuard not installed");
    else Log("[pairedref] PairedRefLoadedGuard: %d of %d sites guarded", guarded, asked);
    return guarded > 0;
}

bool PairedRefState(int which, PairedRefInfo* out, uint64_t* skips)
{
    if (which < 0 || which >= kPairedRefSites) return false;
    if (out) {
        out->handler = g_state[which].handler;
        out->site = g_state[which].site;
        out->stub = g_state[which].stub;
        out->unwind = g_state[which].unwind;
    }
    if (skips) *skips = g_skips[which].n;
    return g_state[which].site != nullptr;
}

const char* PairedRefSiteName(int which) { return which >= 0 && which < kPairedRefSites ? kSites[which].name : ""; }
bool PairedRefSiteIsDetour(int which) { return which >= 0 && which < kPairedRefSites && kSites[which].kind == Kind::Detour; }
size_t PairedRefTestBuildStub(uint8_t* out, volatile uint64_t* counter, uint8_t* scratch) { return BuildStub(out, counter, scratch); }
size_t PairedRefTestBuildDoorStub(uint8_t* out, volatile uint64_t* counter, const uint8_t* back, const uint8_t* exit)
{
    return BuildDoorStub(out, counter, back, exit);
}
size_t PairedRefTestUnwind(const uint8_t* base, const uint8_t* fnAt, uint8_t* out, size_t cap)
{
    return DetourUnwind(base, fnAt, out, cap);
}
uint8_t* PairedRefScratch() { return g_scratch; }
uint8_t* PairedRefStandIn() { return g_standIn; }
size_t PairedRefStandInSize() { return sizeof g_standIn; }

void LogPairedRefStats()
{
    uint64_t n[kPairedRefSites];
    bool changed = false, installed = false;
    for (int i = 0; i < kPairedRefSites; ++i) {
        n[i] = g_skips[i].n;
        installed |= g_state[i].site != nullptr;
        changed |= n[i] != g_skipsLogged[i];
    }
    if (!installed || !changed) return;
    char line[640];
    size_t at = 0;
    for (int i = 0; i < kPairedRefSites && at < sizeof line; ++i) {
        const int w = snprintf(line + at, sizeof line - at, "%s%s %llu", i ? ", " : "", kSites[i].label,
                               static_cast<unsigned long long>(n[i]));
        if (w < 0) break;
        at += static_cast<size_t>(w);
    }
    Log("[pairedref] released references' replies skipped (the game would have crashed there): %s", line);
    for (int i = 0; i < kPairedRefSites; ++i) g_skipsLogged[i] = n[i];
}

}  // namespace opf
