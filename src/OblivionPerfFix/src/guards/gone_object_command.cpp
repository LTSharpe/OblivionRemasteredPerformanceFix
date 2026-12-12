// GoneObjectCommandGuard (S-125, GitHub #67; worker gh67fix 2026-12-07 from worker gh67's dump analysis; report by
// Gobzyara). A check the game's code lacks (game bug); our NpcCreationPacing / CreatePreload may make the moment more
// frequent (they let the old engine's commands wait while the Unreal side goes on; not shown). Public default 0 until
// release prep.
//
// The crash (#67, two dumps, build 1.512.105 = TimeDateStamp 0xF19077A4): GameThread, RunSession (exe+0x4591010) runs a
// command from the old engine's main queue; its handler Creature_/Character_RequestPreloadCreatureOrNPCActor
// (exe+0x476A890, the "update the character's preload distance" command) reads the command's object (exe+0xD890E0:
// `mov rax,[rcx+8]; ret`), casts it to AActor (the class-chain test against AActor::StaticClass exe+0x2DBF8C0; a failed
// cast or no object = `xor edi,edi`) and calls AActor::GetWorld (exe+0x2DC0350) on the result with no null test. With
// the object gone the cast is null and GetWorld reads null+8: AV at exe+0x2DC0356. The handler already takes its own
// exit when GetWorld returns null (`test rax,rax; je exit`).
//
// Two kinds of site, each found and installed on its own (one line "N of M sites guarded"). The sweep behind the list
// (every call site of the object getter, followed by script, then checked again by a reviewer; S-125 has the sites
// looked at and not guarded, with the reason) covers pawn, character and actor commands; other sites with the same
// shape may remain (S-125).
//
// Call sites (0-3): the failed cast goes into a call whose null / false result already sends the handler to its own exit:
//   Creature_/Character_RequestPreloadCreatureOrNPCActor  exe+0x476A890  GetWorld call +0x42, je exit (rel32) +0x4D
//   Character_ReleaseCachedCreatureOrNPCInventoryItems    exe+0x4769F20  GetWorld call +0x42, je exit (rel8)  +0x4A
//   Remove_Magic_Shader_Hit_Effect                        exe+0x476A410  GetWorld call +0x53, je exit (rel8)  +0x5B
//   Hide_Subtitle_Handler (a VHUDSubtitleViewModel cast)  exe+0x4766660  bool call +0x3B (exe+0x495AFB0: `cmp byte
//                                                         [rcx+108h],0; ...`), je exit (rel8) +0x42
// The handler's call (its rel32 only) goes to a 29-byte stub near the exe:
//   test rcx,rcx; jz +5; jmp helper; mov rcx,&count; lock inc qword [rcx]; xor eax,eax; xor ecx,ecx; ret
// An object present: the helper entered with the same registers, stack and return address (identical). No object: the
// call returns 0 (null world / false) with rcx = 0 as passed, counted; the handler's own next instruction is its
// `test; je exit`, the path it takes when the object has no world, so the command does nothing. The stub is a leaf that
// never moves rsp; a plain call/ret.
//
// Detour sites (4-16): the failed cast (`xor reg,reg` at L, the success path joining at M = L+2) is dereferenced at once
// (or passed to AActor::GetWorld, the combat-set handler). Everything before M is the object getter and the cast, so for a
// gone object the handler has done nothing yet:
//   Update_Character_Movement_Metrics                     exe+0x473DA40  M +0x48  rbx
//   Weapon_Drawn_Sync                                     exe+0x4730990  M +0x40  rbx
//   Update_AllActorValues / Update_EquippedEncumbrance    exe+0x4731F70  M +0x40  rbx (the handler ends in a tail call)
//   Character_WeaponsUpdate_Quiver / WeaponsPairing_MainWeaponUpdate_Unequip  exe+0x4742CC0  M +0x47  rbx
//   Ammo_Count_Update_Removed                             exe+0x4739B20  M +0x46  rbx
//   Update_Current_Spell / Pair_Selected_Spell_Update     exe+0x472D820  M +0x47  rbx
//   PairKnockExplosion (two casts: rdi, then rbx)         exe+0x47316D0  M +0x92  rdi, rbx
//   Force_Stop_Texture_Effect                             exe+0x4763EB0  M +0x38  rbx
//   ResetFallTimer                                        exe+0x4731B20  M +0x5B  rbx
//   Cure_All_Disease_Upon_Loading                         exe+0x4727840  M +0x38  rbx (a tail call)
//   InitLoadGame_ResetActorSignal                         exe+0x4732830  M +0x38  rbx (a tail call)
//   Character_Body_Update_* (their shared body)           exe+0x47386E0  M +0x5D  rbx (a null object exits earlier;
//                                                         an object of another class reaches M)
//   Signal_Player_TargetedInCombat_* (the combat set)     exe+0x470BEB0  M +0x64  rbx (then GetWorld; RiddenHorseRemovalFix
//                                                         redirects that call at +0x6C: our window +0x64..+0x6B ends
//                                                         before it, and we install after it)
// The whole instructions at M (5-8 bytes; no branch, no rip-relative operand, no jump into them: pinned by the pattern)
// become `jmp stub` (+ nops). The stub: test each cast register; all present: the moved instructions, then
// `mov r11,back; jmp r11` (identical for a live object). Not `jmp rel32` / `jmp [rip]`: the unwinder takes a jump out of
// a function for a tail-call epilogue and would unwind a pc there as a leaf (paired_ref.cpp found the same); r11 is
// volatile and dead there (no instruction from the last call before M through the moved bytes touches it, pinned by
// the pattern). One null: count, xor eax,eax (the handlers return nothing; their dispatcher ignores
// rax), and leave through the handler's own frame: an epilogue made from the handler's unwind codes in the game's
// .pdata (chained entries followed; a chained part that pushes or allocates is refused, its saves would be relative to
// another frame base): restore the saved registers and xmm registers from their slots, add rsp, pops,
// ret, to the handler's caller. Plain jumps there and back; the final ret returns to the address the caller pushed, so
// a shadow stack stays balanced. The stub's own unwind info is the handler's codes (prolog size 0), registered with
// RtlAddFunctionTable, so a stack walk through the stub reaches the handler's caller. A site is not installed when its
// pattern (0 or 2+ hits), the object getter, the unwind data (a frame register, an unknown code, an exception handler,
// the merge inside a prolog, an entry that does not lead back to the handler), the stub's reach, the unwind info's
// registration or another mod's hook over the window differ.
//
// Detour sites 17-43 (worker gh67sites, 2026-12-08): the remaining pawn / character / actor commands of the sweep whose
// failed cast is used on every path after the merge (each path followed through the callees to the access: the stock game
// crashes on all of them for a gone object, so returning there changes no path the stock game survives). The same detour,
// with these additions:
//   - the window may start later than the merge when the merge itself cannot be moved (a loop target right after it, a
//     flag test that already skips the object) or when the stock game survives the object's absence up to a later use:
//     Update_AllActorValues' second handler +0x4A, Response_Spell_Cast_Request +0x45 (after its own flag test),
//     Send_Door_Teleportation_Request +0x173 / +0x185 (its pawn is used only by its two tail calls; the PlayGo branch
//     (exe+0xD81BD0() == 1) registers the door teleport callback instead, which teleports with the pawn later; on PC
//     0xD81BD0 is `xor al,al; ret`, so +0x173 is dead code there and only +0x185 runs; its door is tested right after the
//     cast at +0x7B);
//   - the door teleport callback (exe+0x4708700) first sends Unfreeze_Original_Game, then teleports with the pawn, then
//     removes its own delegate: its window is at the two teleport calls (+0xB5) and its null path goes on at +0xCC (the
//     delegate's removal and the handler's own epilogue run as stock: `mov r11,fn+0xCC; jmp r11`, rsp unchanged; flags,
//     rax, rcx and rdx dead there, rdx loaded first);
//   - one moved instruction may be position-dependent: a rip-relative operand or a call (rel32 re-aimed at the same target
//     from the stub; the target must lie in the game's image), or a jcc rel8 (written as the jcc rel32 to the same target);
//   - frames with a stack cookie: the only exception handler accepted is __GSHandlerCheck (bytes checked), which checks the
//     cookie and continues the search; the stub's unwind info goes without it;
//   - SendGroundMaterialType's bytes are shared by 11 menu view-model handlers: the one whose tail call goes to its setter
//     (bytes checked) is taken;
//   - a handler's later windows wildcard its earlier ones in their patterns.
// Flags and r11 are dead at every window (no instruction reads the flags before writing them, none reads r11).
// Destroy_EffectSetting_Menu_Handler (exe+0x4761000, a VEffectSettingsMenuViewModel cast) is a menu command, guarded on
// its own merits (every path reads the view model); Destroy_Magic_Projectile (exe+0x4760E60) tests its object and needs
// no guard.
//
// Both kinds: start-up only (written before game code runs).
#include "common.h"

namespace opf {
namespace {

constexpr const char* kObjectGetter = "48 8B 41 08 C3";  // mov rax,[rcx+8]; ret (exe+0xD890E0)
// AActor::GetWorld (exe+0x2DC0350): push rbx; sub rsp,20h; mov eax,[rcx+8]; mov rbx,rcx; shr eax,4; test al,1; jnz
constexpr const char* kGetWorld = "40 53 48 83 EC 20 8B 41 08 48 8B D9 C1 E8 04 A8 01 75";
// the subtitle view model's test (exe+0x495AFB0): cmp byte [rcx+108h],0; je F; mov rax,[rip+x]; cmp byte [rax],0; je F;
// mov al,1; ret; F: xor al,al; ret
constexpr const char* kSubtitleTest = "80 B9 08 01 00 00 00 74 0F 48 8B 05 ?? ?? ?? ?? 80 38 00 74 03 B0 01 C3 32 C0 C3";

// Creature_/Character_RequestPreloadCreatureOrNPCActor (exe+0x476A890), from its start: push rbx; push rdi; push r14;
// sub rsp,40h; mov r14,rdx; call getter; mov rdi,rax; test rax,rax; je F; call AActor::StaticClass; (class-chain test);
// je +2; F: xor edi,edi; mov rcx,rdi; call GetWorld (+0x42); mov rbx,rax; test rax,rax; je EXIT (rel32, +0x4D)
constexpr const char* kPreload =
    "40 53 57 41 56 48 83 EC 40 4C 8B F2 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 47 10 4C 8D 48 30 "
    "48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 FF 48 8B CF E8 ?? ?? ?? ?? 48 8B D8 48 85 "
    "C0 0F 84 ?? ?? ?? ??";
constexpr const char* kPreloadExit = "48 83 C4 40 41 5E 5F 5B C3";  // add rsp,40h; pop r14; pop rdi; pop rbx; ret
// Character_ReleaseCachedCreatureOrNPCInventoryItems (exe+0x4769F20): mov [rsp+18h],rbp; push rdi; sub rsp,20h;
// mov ebp,edx; call getter; (the same cast); mov rcx,rdi; call GetWorld (+0x42); test rax,rax; je EXIT (rel8, +0x4A)
constexpr const char* kReleaseItems =
    "48 89 6C 24 18 57 48 83 EC 20 8B EA E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 47 10 4C 8D 48 30 "
    "48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 FF 48 8B CF E8 ?? ?? ?? ?? 48 85 C0 74 ??";
constexpr const char* kReleaseItemsExit = "48 8B 6C 24 40 48 83 C4 20 5F C3";  // mov rbp,[rsp+40h]; add rsp,20h; pop rdi; ret
// Remove_Magic_Shader_Hit_Effect (exe+0x476A410): saves; sub rsp,20h; movzx esi,r9b; mov edi,r8d; mov ebp,edx; call getter
// (+0x1D); (the same cast into rbx); mov rcx,rbx; call GetWorld (+0x53); test rax,rax; je EXIT (rel8, +0x5B)
// (StarlightLoadFix redirects this handler's later stop call at +0x94; its pattern wildcards this call's rel32.)
constexpr const char* kRemoveShader =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 41 0F B6 F1 41 8B F8 8B EA E8 ?? ?? ?? ?? 48 8B D8 48 "
    "85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 43 10 4C 8D 48 30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 "
    "74 02 33 DB 48 8B CB E8 ?? ?? ?? ?? 48 85 C0 74 ??";
// mov rbx,[rsp+30h]; mov rbp,[rsp+38h]; mov rsi,[rsp+40h]; add rsp,20h; pop rdi; ret
constexpr const char* kRemoveShaderExit = "48 8B 5C 24 30 48 8B 6C 24 38 48 8B 74 24 40 48 83 C4 20 5F C3";
// Hide_Subtitle_Handler (exe+0x4766660): push rbx; sub rsp,20h; call getter (+6); mov rbx,rax; test; je F; call
// VHUDSubtitleViewModel::StaticClass; (class-chain test); F: xor ebx,ebx; mov rcx,rbx; call the test (+0x3B); test al,al;
// je EXIT (rel8, +0x42)
constexpr const char* kHideSubtitle =
    "40 53 48 83 EC 20 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 "
    "38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B CB E8 ?? ?? ?? ?? 84 C0 74 ??";
constexpr const char* kHideSubtitleExit = "48 83 C4 20 5B C3";  // add rsp,20h; pop rbx; ret

struct SiteDef {
    const char* name;     // log lines (the command's name)
    const char* label;    // stats line
    const char* pattern;  // from the handler's start
    uint16_t getter;      // E8 [object getter]
    uint16_t call;        // E8 [helper]: the call patched
    uint16_t jcc;         // the je after the call: 74 rel8 or 0F 84 rel32
    const char* helper;   // the helper's bytes
    const char* helperName;
    const char* exit;     // the je's target: the handler's epilogue
};
const SiteDef kSites[kGoneCmdCallSites] = {
    {"RequestPreloadCreatureOrNPCActor", "preload", kPreload, 0x0C, 0x42, 0x4D, kGetWorld, "AActor::GetWorld", kPreloadExit},
    {"ReleaseCachedCreatureOrNPCInventoryItems", "release items", kReleaseItems, 0x0C, 0x42, 0x4A, kGetWorld,
     "AActor::GetWorld", kReleaseItemsExit},
    {"Remove_Magic_Shader_Hit_Effect", "remove hit shader", kRemoveShader, 0x1D, 0x53, 0x5B, kGetWorld, "AActor::GetWorld",
     kRemoveShaderExit},
    {"Hide_Subtitle_Handler", "hide subtitle", kHideSubtitle, 0x06, 0x3B, 0x42, kSubtitleTest, "the subtitle view model's test",
     kHideSubtitleExit},
};
constexpr size_t kStubSize = 29, kStubMem = 64;

// ---- detour sites: from the handler's start through the moved instructions at M (call rel32s wildcarded; everything
// else exact, so the moved bytes, the cast's jumps to L / M and the register cleared at L are pinned)
constexpr uint8_t kNoReg = 0xFF;
struct DetourDef {
    const char* name;
    const char* label;
    const char* pattern;
    uint16_t merge;       // M: the instruction after the cast's `xor reg,reg`
    uint8_t move;         // whole instructions at M moved into the stub (>= 5)
    uint8_t regs[2];      // the cast registers tested (0-15), kNoReg = none
    uint16_t getters[2];  // E8 [object getter] (0 = none)
    // one moved instruction that is position-dependent (gh67sites): kRelRel32 = a rel32 at `relocAt` counted from the
    // instruction's end `relocEnd` (a rip-relative operand or a call), re-aimed at the same target from the stub;
    // kRelJcc8 = a jcc rel8 at `relocAt`, written into the stub as the jcc rel32 to the same target (4 bytes longer)
    uint8_t relocKind = 0, relocAt = 0, relocEnd = 0;
    // several handlers share the bytes: the one whose call / jmp at `anchorOff` (pattern offset) goes to code matching `anchor`
    uint16_t anchorOff = 0;
    const char* anchor = nullptr;
    // the null path continues in the handler at this pattern offset (`mov r11,fn+cont; jmp r11`, rsp unchanged) instead of
    // leaving by the epilogue (0): only the instructions between the window and `cont` are skipped
    uint16_t cont = 0;
};
constexpr uint8_t kRelNone = 0, kRelRel32 = 1, kRelJcc8 = 2;
// push rbx; sub rsp,40h; movaps [rsp+30h],xmm6; movaps xmm6,xmm1; movaps [rsp+20h],xmm7; movaps xmm7,xmm2; call getter;
// mov rbx,rax; (the cast); xor ebx,ebx; M: mov rax,[rbx]; mov rcx,rbx
constexpr const char* kMovementMetrics =
    "40 53 48 83 EC 40 0F 29 74 24 30 0F 28 F1 0F 29 7C 24 20 0F 28 FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? "
    "?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 03 48 8B CB";
// mov [rsp+8],rbx; push rdi; sub rsp,20h; movzx edi,dl; call getter; (the cast); M: mov rcx,[rbx+7D8h]
constexpr const char* kWeaponDrawn =
    "48 89 5C 24 08 57 48 83 EC 20 0F B6 FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 43 10 4C 8D 48 30 "
    "48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 DB 48 8B 8B D8 07 00 00";
// push rbx; sub rsp,30h; movaps [rsp+20h],xmm6; movaps xmm6,xmm1; call getter; (the cast); M: mov rcx,[rbx+7E8h]
constexpr const char* kActorValues =
    "40 53 48 83 EC 30 0F 29 74 24 20 0F 28 F1 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 "
    "30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 8B E8 07 00 00";
// mov [rsp+8],rbx; mov [rsp+10h],rsi; push rdi; sub rsp,20h; movzx esi,dl; mov rdi,rcx; call getter; (the cast);
// M: mov rcx,[rbx+7D8h]
constexpr const char* kQuiver =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 0F B6 F2 48 8B F9 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? "
    "48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 8B D8 07 00 00";
// the same frame; mov edi,edx; mov rsi,rcx; call getter; (the cast); M: mov rcx,[rbx+7D8h]
constexpr const char* kAmmoCount =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 8B FA 48 8B F1 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 "
    "8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 8B D8 07 00 00";
// mov [rsp+8],rbx; push rdi; sub rsp,30h; movaps [rsp+20h],xmm6; mov edi,edx; movaps xmm6,xmm2; call getter; (the cast);
// M: mov rax,[rbx+7E0h]
constexpr const char* kCurrentSpell =
    "48 89 5C 24 08 57 48 83 EC 30 0F 29 74 24 20 8B FA 0F 28 F2 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C "
    "8B 43 10 4C 8D 48 30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 DB 48 8B 83 E0 07 00 00";
// mov rax,rsp; mov [rax+8],rbx; push rdi; sub rsp,0C0h; xmm6-9 saved; mov rbx,rcx; mov rcx,r8; call getter; (cast) ->
// rdi, xor edi,edi; mov rcx,rbx; call getter; (cast) -> rbx, xor ebx,ebx; M: mov rax,[rbx+748h] (rdi read at +0xAB)
constexpr const char* kKnockExplosion =
    "48 8B C4 48 89 58 08 57 48 81 EC C0 00 00 00 0F 29 70 E8 48 8B D9 0F 29 78 D8 49 8B C8 44 0F 29 40 C8 44 0F 29 48 B8 "
    "44 0F 28 C9 E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 57 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D "
    "48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 FF 48 8B CB E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 "
    "10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 83 48 07 00 00";
// push rbx; sub rsp,20h; call getter; (the cast); M: mov rax,[rbx]; mov rcx,rbx; call [rax+0A08h]; mov rdx,[rbx+0CF0h]
// (14 handlers share the bytes up to M; the two after it make this one unique)
constexpr const char* kStopTexture =
    "40 53 48 83 EC 20 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 "
    "7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 03 48 8B CB FF 90 08 0A 00 00 48 8B 93 F0 0C 00 00";
// push rbx; sub rsp,20h; call getter; two class tests (the second one's failure clears rbx); M: mov rax,[rbx+770h]
constexpr const char* kFallTimer =
    "40 53 48 83 EC 20 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 59 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 "
    "7F 43 48 8B C8 48 8B 42 30 4C 39 04 C8 75 36 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B "
    "C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 83 70 07 00 00";
// push rbx; sub rsp,20h; call getter; (the cast); M: mov rbx,[rbx+0F58h]
constexpr const char* kCureDisease =
    "40 53 48 83 EC 20 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 "
    "7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 9B 58 0F 00 00";
// push rbx; sub rsp,20h; call getter; (the cast); M: mov rax,[rbx]; mov rcx,rbx; add rsp,20h; pop rbx; jmp [rax+9B0h]
constexpr const char* kResetSignal =
    "40 53 48 83 EC 20 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 "
    "7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 03 48 8B CB 48 83 C4 20 5B 48 FF A0 B0 09 00 00";
// saves rbx, rbp, rsi; push rdi; sub rsp,20h; call getter; test; je EXIT; call getter again; (the cast);
// M: mov rcx,[rbx+0F40h]
constexpr const char* kBodyUpdate =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 41 0F B6 F1 41 8B E8 0F B6 FA 48 8B D9 E8 ?? ?? ?? ?? 48 "
    "85 C0 74 56 48 8B CB E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 20 E8 ?? ?? ?? ?? 48 8B 4B 10 48 83 C0 30 48 63 50 08 3B 51 "
    "38 7F 0A 48 8B 49 30 48 39 04 D1 74 02 33 DB 48 8B 8B 40 0F 00 00";
// test rdx,rdx; jz; mov [rsp+18h],rbx; push rsi; sub rsp,20h; ...; mov [rsp+30h],rdi (a chained .pdata entry from here);
// call getter; (the cast); M: mov rcx,rbx; mov [rsp+48h],rbx (the GetWorld call after it is RiddenHorseRemovalFix's)
constexpr const char* kCombatSet =
    "48 85 D2 0F 84 C5 01 00 00 48 89 5C 24 18 56 48 83 EC 20 48 8B CA 41 0F B6 F0 48 8B DA E8 ?? ?? ?? ?? 84 C0 0F 84 9A "
    "01 00 00 48 8B CB 48 89 7C 24 30 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 "
    "40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B CB 48 89 5C 24 48";

// ---- detour sites added by worker gh67sites (2026-12-08; S-125 "Sites"): from the handler's start through the moved
// instructions (call / jmp rel32 and rip-relative displacements wildcarded; a handler's earlier windows wildcarded in its
// later patterns, so each pattern still matches after the earlier site is installed). Each merge is reached only with the
// object gone when every path after it uses the object (checked per path, S-125 / lab notes gh67sites).
constexpr const char* kShieldBashCancel =
    "40 53 48 83 EC 20 48 8B CA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 "
    "40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 15 ?? ?? ?? ??";
constexpr const char* kReceiveTrap =
    "48 8B C4 48 89 58 18 55 48 8D 68 C8 48 81 EC 30 01 00 00 0F 29 70 E8 0F 29 78 D8 44 0F 29 40 C8 48 8B 05 ?? ?? "
    "?? ?? 48 33 C4 48 89 45 F0 0F 28 FB 0F 28 F2 44 0F 28 C1 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? "
    "48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 45 33 C9 48 8D "
    "4D A0";
constexpr const char* kAttackReach =
    "40 53 48 83 EC 30 0F 29 74 24 20 0F 28 F1 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C "
    "8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB F3 0F 59 35 ?? ?? ?? ??";
constexpr const char* kKnockSourcePos =
    "48 8B C4 48 89 58 18 57 48 81 EC 10 01 00 00 0F 29 70 E8 0F 29 78 D8 44 0F 29 40 C8 48 8B 05 ?? ?? ?? ?? 48 33 "
    "C4 48 89 84 24 D0 00 00 00 48 8B D9 45 33 C9 48 8D 8C 24 80 00 00 00 45 33 C0 33 D2 0F 28 FB 0F 28 F2 44 0F 28 "
    "C1 E8 ?? ?? ?? ?? 83 BC 24 88 00 00 00 01 F3 0F 10 84 24 40 01 00 00 F3 0F 11 84 24 A4 00 00 00 F3 0F 11 B4 24 "
    "9C 00 00 00 F3 0F 11 BC 24 A0 00 00 00 74 22 48 8B 84 24 80 00 00 00 48 8D 8C 24 80 00 00 00 BA 01 00 00 00 FF "
    "10 C7 84 24 88 00 00 00 01 00 00 00 48 8B CB E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 "
    "4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB E8 ?? ?? ?? ??";
constexpr const char* kActorValues2 =
    "48 89 5C 24 18 48 89 74 24 20 57 48 83 EC 30 48 8B FA E8 ?? ?? ?? ?? 48 8B F0 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 "
    "8B 56 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 F6 32 DB F3 0F 10 07 "
    "4C 8D 44 24 20";
constexpr const char* kGroundMaterial =
    "48 89 5C 24 08 57 48 83 EC 20 8B FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 43 10 4C 8D 48 "
    "30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 DB 8B D7 48 8B CB 48 8B 5C 24 30 48 "
    "83 C4 20 5F E9 ?? ?? ?? ??";
constexpr const char* kOneActorValue =
    "48 89 5C 24 08 57 48 83 EC 50 0F 29 74 24 40 0F B6 FA 0F 29 7C 24 30 0F 28 F3 0F 28 FA E8 ?? ?? ?? ?? 48 8B D8 "
    "48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 43 10 4C 8D 48 30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 "
    "0C C8 74 02 33 DB F3 0F 11 7C 24 20";
constexpr const char* kVampirism =
    "48 89 5C 24 08 57 48 83 EC 20 8B FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 43 10 4C 8D 48 "
    "30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 DB F3 0F 10 0D ?? ?? ?? ??";
constexpr const char* kEffectSettingMenu =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 "
    "4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 0D ?? ?? ?? ??";
constexpr const char* kComponentCmd =
    "48 89 5C 24 08 57 48 83 EC 20 0F B7 FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D "
    "40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB E8 ?? ?? ?? ??";
constexpr const char* kAnimTransition =
    "48 89 5C 24 08 57 48 83 EC 60 49 8B F8 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D "
    "40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB E8 ?? ?? ?? ??";
constexpr const char* kGhost =
    "48 89 5C 24 08 57 48 83 EC 20 0F B6 FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 43 10 4C 8D "
    "48 30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 DB E8 ?? ?? ?? ??";
constexpr const char* kEmotion =
    "48 89 5C 24 08 57 48 83 EC 30 0F 29 74 24 20 8B FA 0F 28 F2 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 24 E8 ?? ?? ?? "
    "?? 4C 8B 43 10 4C 8D 48 30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 DB E8 ?? ?? "
    "?? ??";
constexpr const char* kEyeHeading =
    "40 53 48 83 EC 40 0F 29 74 24 30 0F 28 F2 0F 29 7C 24 20 0F 28 F9 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? "
    "?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB E8 ?? "
    "?? ?? ??";
constexpr const char* kDespawnArrow =
    "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D "
    "40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B CF E8 ?? ?? ?? ??";
constexpr const char* kDoorCallback =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 0F B6 E9 49 8B D8 48 8B CA E8 ?? ?? ?? ?? 48 8B F0 "
    "48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 56 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 "
    "C8 74 02 33 F6 48 8B CB E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 57 10 4C 8D 40 30 48 63 40 "
    "38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 FF 33 C9 E8 ?? ?? ?? ?? 41 B8 01 00 00 00 48 8D 15 ?? "
    "?? ?? ?? 48 8D 4C 24 48 48 8B D8 E8 ?? ?? ?? ?? 45 33 C0 48 8D 54 24 48 48 8B CB E8 ?? ?? ?? ?? 48 8B D7 48 8B CE "
    "40 84 ED 75 07 E8 ?? ?? ?? ?? EB 05 E8 ?? ?? ?? ?? 48 8B 15 ?? ?? ?? ?? 48 85 D2 74 0C 48 8D 0D ?? ?? ?? ?? E8 ?? "
    "?? ?? ?? 48 8B 5C 24 30 48 8B 6C 24 38 48 8B 74 24 40 48 83 C4 20 5F C3";
constexpr const char* kDisableControls =
    "48 89 5C 24 08 57 48 83 EC 20 0F B6 FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 66 E8 ?? ?? ?? ?? 4C 8B 43 10 48 8D "
    "50 30 48 63 40 38 41 3B 40 38 7F 4F 48 8B C8 49 8B 40 30 48 39 14 C8 75 42 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 "
    "30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 05 ?? ?? ?? ??";
constexpr const char* kDoorTeleportDoor =
    "48 89 54 24 10 48 89 4C 24 08 53 56 57 48 83 EC 50 48 8B DA E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 74 23 E8 ?? ?? ?? "
    "?? 48 8B 57 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 FF 48 8B CB E8 "
    "?? ?? ?? ?? 48 8B F0 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 56 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 "
    "48 8B 42 30 4C 39 04 C8 74 02 33 F6 48 8B CF E8 ?? ?? ?? ??";
constexpr const char* kDoorTeleportA =
    "48 89 54 24 10 48 89 4C 24 08 53 56 57 48 83 EC 50 48 8B DA E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 74 23 E8 ?? ?? ?? "
    "?? 48 8B 57 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 FF 48 8B CB E8 "
    "?? ?? ?? ?? 48 8B F0 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 56 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 "
    "48 8B 42 30 4C 39 04 C8 74 02 33 F6 ?? ?? ?? ?? ?? ?? ?? ?? 84 C0 0F 84 FA 00 00 00 E8 ?? ?? ?? ?? 3C 01 75 78 "
    "48 8D 44 24 78 4C 8D 4C 24 70 48 89 44 24 20 4C 8D 05 ?? ?? ?? ?? 48 8D 94 24 80 00 00 00 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 48 8B 08 48 89 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 33 C9 E8 ?? ?? ?? ?? 41 B8 01 00 00 00 48 8D 15 ?? "
    "?? ?? ?? 48 8D 8C 24 80 00 00 00 48 8B D8 E8 ?? ?? ?? ?? 45 33 C0 48 8D 94 24 80 00 00 00 48 8B CB E8 ?? ?? ?? "
    "?? 48 83 C4 50 5F 5E 5B C3 3C 02 75 75 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 30 E8 ?? ?? ?? ?? 48 8B D0 33 C9 E8 ?? "
    "?? ?? ?? 48 8B 5C 24 38 48 85 DB 74 3E 48 89 AC 24 88 00 00 00 BD FF FF FF FF 8B C5 F0 0F C1 43 08 83 F8 01 75 "
    "1D 48 8B 03 48 8B CB FF 10 F0 0F C1 6B 0C 83 FD 01 75 0B 48 8B 03 8B D5 48 8B CB FF 50 08 48 8B AC 24 88 00 00 "
    "00 48 8B D6 48 8B CF";
constexpr const char* kDoorTeleportB =
    "48 89 54 24 10 48 89 4C 24 08 53 56 57 48 83 EC 50 48 8B DA E8 ?? ?? ?? ?? 48 8B F8 48 85 C0 74 23 E8 ?? ?? ?? "
    "?? 48 8B 57 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 FF 48 8B CB E8 "
    "?? ?? ?? ?? 48 8B F0 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 56 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 "
    "48 8B 42 30 4C 39 04 C8 74 02 33 F6 ?? ?? ?? ?? ?? ?? ?? ?? 84 C0 0F 84 FA 00 00 00 E8 ?? ?? ?? ?? 3C 01 75 78 "
    "48 8D 44 24 78 4C 8D 4C 24 70 48 89 44 24 20 4C 8D 05 ?? ?? ?? ?? 48 8D 94 24 80 00 00 00 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 48 8B 08 48 89 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 33 C9 E8 ?? ?? ?? ?? 41 B8 01 00 00 00 48 8D 15 ?? "
    "?? ?? ?? 48 8D 8C 24 80 00 00 00 48 8B D8 E8 ?? ?? ?? ?? 45 33 C0 48 8D 94 24 80 00 00 00 48 8B CB E8 ?? ?? ?? "
    "?? 48 83 C4 50 5F 5E 5B C3 3C 02 75 75 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 30 E8 ?? ?? ?? ?? 48 8B D0 33 C9 E8 ?? "
    "?? ?? ?? 48 8B 5C 24 38 48 85 DB 74 3E 48 89 AC 24 88 00 00 00 BD FF FF FF FF 8B C5 F0 0F C1 43 08 83 F8 01 75 "
    "1D 48 8B 03 48 8B CB FF 10 F0 0F C1 6B 0C 83 FD 01 75 0B 48 8B 03 8B D5 48 8B CB FF 50 08 48 8B AC 24 88 00 00 "
    "00 ?? ?? ?? ?? ?? ?? 48 83 C4 50 5F 5E 5B E9 ?? ?? ?? ?? 48 8B D6 48 8B CF";
constexpr const char* kContinuousTrap =
    "48 89 5C 24 10 48 89 74 24 18 57 48 81 EC 00 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 F0 00 00 00 E8 "
    "?? ?? ?? ?? 48 8B F8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 57 10 4C 8D 40 30 48 63 40 38 3B 42 38 7F 0D 48 8B C8 "
    "48 8B 42 30 4C 39 04 C8 74 02 33 FF 48 C7 84 24 E0 00 00 00 00 00 00 00";
constexpr const char* kForceStopCast =
    "40 53 48 83 EC 20 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B "
    "42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 15 ?? ?? ?? ??";
constexpr const char* kShieldBashResponse =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 0F B6 F2 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 72 E8 ?? ?? ?? ?? 4C "
    "8B 43 10 4C 8D 48 30 48 63 40 38 41 3B 40 38 7F 5B 48 8B C8 49 8B 40 30 4C 39 0C C8 75 4E 8B 43 08 A9 00 00 00 "
    "60 75 46 40 84 F6 75 41 40 38 B3 20 0B 00 00 74 38 48 8B CB E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 4C 8D 05 ?? "
    "?? ?? ?? 48 8B C8 48 8D 54 24 40 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? EB 02 33 DB 48 "
    "8B 15 ?? ?? ?? ??";
constexpr const char* kSpellCastResponse =
    "48 89 5C 24 08 57 48 83 EC 20 0F B6 FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 43 10 4C 8D "
    "48 30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 4C 39 0C C8 74 02 33 DB 40 84 FF 74 0F 48 8B 15 ?? ?? "
    "?? ??";
constexpr const char* kIdleReverse =
    "48 89 5C 24 08 57 48 83 EC 20 0F B6 FA E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 46 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D "
    "40 30 48 63 40 38 3B 42 38 7F 30 48 8B C8 48 8B 42 30 4C 39 04 C8 75 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 "
    "48 63 40 38 3B 42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8B 15 ?? ?? ?? ??";
constexpr const char* kLifeState =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 41 0F B6 F1 41 0F B6 D8 0F B6 EA E8 ?? ?? ?? ?? 48 "
    "8B F8 48 85 C0 74 24 E8 ?? ?? ?? ?? 4C 8B 47 10 48 8D 50 30 48 63 40 38 41 3B 40 38 7F 0D 48 8B C8 49 8B 40 30 "
    "48 39 14 C8 74 02 33 FF 40 84 ED 74 2D";
constexpr const char* kStopClairvoyance =
    "40 53 48 83 EC 20 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 23 E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38 3B "
    "42 38 7F 0D 48 8B C8 48 8B 42 30 4C 39 04 C8 74 02 33 DB 48 8D 8B F0 0D 00 00";
// SendGroundMaterialType's tail-call target (12 handlers share its bytes; the others are menu view-model setters):
// mov r8d,1Fh; cmp edx,r8d; cmovl r8d,edx; xor edx,edx; test r8d,r8d; movzx eax,r8b; cmovg edx,eax; mov [rcx+0B0Ah],dl; ret
constexpr const char* kGroundSetter =
    "41 B8 1F 00 00 00 41 3B D0 44 0F 4C C2 33 D2 45 85 C0 41 0F B6 C0 0F 4F D0 88 91 0A 0B 00 00 C3";
// __GSHandlerCheck (the exception handler of a frame with a stack cookie: checks the cookie, then continues the search):
// sub rsp,28h; mov r8,[r9+38h]; mov rcx,rdx; mov rdx,r9; call __GSHandlerCheckCommon; mov eax,1; add rsp,28h; ret
constexpr const char* kGsHandler = "48 83 EC 28 4D 8B 41 38 48 8B CA 49 8B D1 E8 ?? ?? ?? ?? B8 01 00 00 00 48 83 C4 28 C3";

constexpr uint8_t kRbx = 3, kRsi = 6, kRdi = 7;
const DetourDef kDetours[kGoneCmdSites - kGoneCmdCallSites] = {
    {"Update_Character_Movement_Metrics", "movement metrics", kMovementMetrics, 0x48, 6, {kRbx, kNoReg}, {0x16, 0}},
    {"Weapon_Drawn_Sync", "weapon drawn", kWeaponDrawn, 0x40, 7, {kRbx, kNoReg}, {0x0D, 0}},
    {"Update_AllActorValues", "actor values", kActorValues, 0x40, 7, {kRbx, kNoReg}, {0x0E, 0}},
    {"Character_WeaponsUpdate_Quiver", "quiver", kQuiver, 0x47, 7, {kRbx, kNoReg}, {0x15, 0}},
    {"Ammo_Count_Update_Removed", "ammo count", kAmmoCount, 0x46, 7, {kRbx, kNoReg}, {0x14, 0}},
    {"Update_Current_Spell", "current spell", kCurrentSpell, 0x47, 7, {kRbx, kNoReg}, {0x14, 0}},
    {"PairKnockExplosion", "knock explosion", kKnockExplosion, 0x92, 7, {kRdi, kRbx}, {0x2B, 0x60}},
    {"Force_Stop_Texture_Effect", "stop texture effect", kStopTexture, 0x38, 6, {kRbx, kNoReg}, {0x06, 0}},
    {"ResetFallTimer", "fall timer", kFallTimer, 0x5B, 7, {kRbx, kNoReg}, {0x06, 0}},
    {"Cure_All_Disease_Upon_Loading", "cure disease", kCureDisease, 0x38, 7, {kRbx, kNoReg}, {0x06, 0}},
    {"InitLoadGame_ResetActorSignal", "reset actor signal", kResetSignal, 0x38, 6, {kRbx, kNoReg}, {0x06, 0}},
    {"Character_Body_Update", "body update", kBodyUpdate, 0x5D, 7, {kRbx, kNoReg}, {0x21, 0x2E}},
    {"Signal_Player_TargetedInCombat", "combat set", kCombatSet, 0x64, 8, {kRbx, kNoReg}, {0x32, 0}},
    // gh67sites: name, label, pattern, merge (the window), moved, registers, getters, reloc kind / at / end, anchor
    {"Pair_ShieldBashAnimCancel", "shield bash cancel", kShieldBashCancel, 0x3B, 7, {kRbx, kNoReg}, {0x9, 0}, 1, 3, 7, 0, nullptr},
    {"PairReceiveTrap", "receive trap", kReceiveTrap, 0x6A, 7, {kRbx, kNoReg}, {0x38, 0}, 0, 0, 0, 0, nullptr},
    {"Send_Attack_Reach", "attack reach", kAttackReach, 0x40, 8, {kRbx, kNoReg}, {0xE, 0}, 1, 4, 8, 0, nullptr},
    {"PairKnockExplosion_SourcePos", "knock explosion source", kKnockSourcePos, 0xD5, 5, {kRbx, kNoReg}, {0xA3, 0}, 1, 1, 5, 0, nullptr},
    {"Update_AllActorValues (second handler)", "actor values 2", kActorValues2, 0x4A, 5, {kRsi, kNoReg}, {0x12, 0}, 0, 0, 0, 0, nullptr},
    {"SendGroundMaterialType", "ground material", kGroundMaterial, 0x3F, 5, {kRbx, kNoReg}, {0xC, 0}, 0, 0, 0, 0x4E, kGroundSetter},
    {"Update_OneActorValue", "one actor value", kOneActorValue, 0x50, 6, {kRbx, kNoReg}, {0x1D, 0}, 0, 0, 0, 0, nullptr},
    {"Vampirism_level", "vampirism", kVampirism, 0x3F, 8, {kRbx, kNoReg}, {0xC, 0}, 1, 4, 8, 0, nullptr},
    {"Destroy_EffectSetting_Menu_Handler", "effect setting menu", kEffectSettingMenu, 0x41, 7, {kRbx, kNoReg}, {0xF, 0}, 1, 3, 7, 0, nullptr},
    {"a pawn component command (exe+0x47355B0)", "component 1", kComponentCmd, 0x3F, 5, {kRbx, kNoReg}, {0xD, 0}, 1, 1, 5, 0, nullptr},
    {"Animation_Transition_Sync", "animation transition", kAnimTransition, 0x3F, 5, {kRbx, kNoReg}, {0xD, 0}, 1, 1, 5, 0, nullptr},
    {"Update_Ghost", "ghost", kGhost, 0x40, 5, {kRbx, kNoReg}, {0xD, 0}, 1, 1, 5, 0, nullptr},
    {"Emotion_Pairing", "emotion", kEmotion, 0x47, 5, {kRbx, kNoReg}, {0x14, 0}, 1, 1, 5, 0, nullptr},
    {"Update_EyeHeadingAndPitch", "eye heading", kEyeHeading, 0x48, 5, {kRbx, kNoReg}, {0x16, 0}, 1, 1, 5, 0, nullptr},
    {"Despawn_Arrow_Projectile", "despawn arrow", kDespawnArrow, 0x3F, 8, {kRbx, kNoReg}, {0xD, 0}, 1, 4, 8, 0, nullptr},
    {"the door teleport callback (exe+0x4708700)", "door teleport callback", kDoorCallback, 0xB5, 6, {kRdi, kNoReg}, {0x1D, 0x52}, 0, 0, 0, 0, nullptr,
     0xCC},
    {"Disable_Controls", "disable controls", kDisableControls, 0x63, 7, {kRbx, kNoReg}, {0xD, 0}, 1, 3, 7, 0, nullptr},
    {"Send_Door_Teleportation_Request (door)", "door teleport", kDoorTeleportDoor, 0x7B, 8, {kRdi, kNoReg}, {0x14, 0x49}, 1, 4, 8, 0, nullptr},
    {"Send_Door_Teleportation_Request (pawn, 1)", "door teleport a", kDoorTeleportA, 0x173, 6, {kRsi, kNoReg}, {0x14, 0x49}, 0, 0, 0, 0, nullptr},
    {"Send_Door_Teleportation_Request (pawn, 2)", "door teleport b", kDoorTeleportB, 0x185, 6, {kRsi, kNoReg}, {0x14, 0x49}, 0, 0, 0, 0, nullptr},
    {"Notify_Continuous_Trap", "continuous trap", kContinuousTrap, 0x56, 12, {kRdi, kNoReg}, {0x24, 0}, 0, 0, 0, 0, nullptr},
    {"Send_Force_Stop_Cast", "force stop cast", kForceStopCast, 0x38, 7, {kRbx, kNoReg}, {0x6, 0}, 1, 3, 7, 0, nullptr},
    {"Response_Shield_Bash_Request", "shield bash response", kShieldBashResponse, 0x93, 7, {kRbx, kNoReg}, {0x12, 0}, 1, 3, 7, 0, nullptr},
    {"Response_Spell_Cast_Request", "spell cast response", kSpellCastResponse, 0x45, 7, {kRbx, kNoReg}, {0xD, 0}, 1, 3, 7, 0, nullptr},
    {"Signal_Dynamic_Idle_Start_For_Reverse", "idle reverse", kIdleReverse, 0x62, 7, {kRbx, kNoReg}, {0xD, 0}, 1, 3, 7, 0, nullptr},
    {"Actor_Lifestate_Pairing", "life state", kLifeState, 0x52, 5, {kRdi, kNoReg}, {0x1F, 0}, 2, 3, 5, 0, nullptr},
    {"Stop_Clairvoyance_Effect", "stop clairvoyance", kStopClairvoyance, 0x38, 7, {kRbx, kNoReg}, {0x6, 0}, 0, 0, 0, 0, nullptr},
};
// per detour site: [0] its RUNTIME_FUNCTION, [kDetUnwind] the unwind info, [kDetCode] the stub's code
constexpr size_t kDetMem = 512, kDetUnwind = 16, kDetCode = 128, kDetUnwindCap = kDetCode - kDetUnwind;
constexpr size_t kEpiCap = 160;

struct Counter {
    volatile uint64_t n = 0;  // written by the stub
    uint8_t pad[56] = {};     // one cache line per site
};
uint8_t* g_handler[kGoneCmdSites] = {};
uint8_t* g_site[kGoneCmdSites] = {};
uint8_t* g_stub[kGoneCmdSites] = {};
alignas(64) Counter g_skips[kGoneCmdSites];
uint64_t g_skipsLogged[kGoneCmdSites] = {};

bool IsDetour(int which) { return which >= kGoneCmdCallSites; }
const char* NameOf(int which) { return IsDetour(which) ? kDetours[which - kGoneCmdCallSites].name : kSites[which].name; }
const char* LabelOf(int which) { return IsDetour(which) ? kDetours[which - kGoneCmdCallSites].label : kSites[which].label; }

bool SiteFail(int which, const char* why)
{
    Log("[gonecmd] %s: %s: this site not guarded", NameOf(which), why);
    return false;
}

// the je after the helper's call: its target
uint8_t* JccTarget(uint8_t* insn)
{
    if (insn[0] == 0x74) return insn + 2 + static_cast<int8_t>(insn[1]);
    if (insn[0] == 0x0F && insn[1] == 0x84) return insn + 6 + *reinterpret_cast<const int32_t*>(insn + 2);
    return nullptr;
}

bool InstallCallSite(int which)
{
    GoneCmdInfo d{};
    if (!GoneCmdDiscover(Game(), which, &d)) return false;  // one line logged
    uint8_t* const stub = AllocNearGame(kStubMem);
    if (!stub) return SiteFail(which, "no memory near the game's code");
    const int64_t back = d.helper - (stub + 10);
    const int64_t rel = stub - (d.site + 5);
    if (back != static_cast<int32_t>(back) || rel != static_cast<int32_t>(rel)) {
        FreeOwnCode(stub);
        return SiteFail(which, "stub out of reach");
    }
    GoneCmdTestBuildStub(stub, stub, d.helper, &g_skips[which].n);
    DWORD old;
    if (!VirtualProtect(stub, kStubMem, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return SiteFail(which, "stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, kStubMem);
    uint8_t patch[5]{0xE8};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &r32, 4);
    if (!WriteCode(d.site, patch)) {
        FreeOwnCode(stub);
        return SiteFail(which, "could not write the handler's call");
    }
    g_handler[which] = d.handler;
    g_site[which] = d.site;
    g_stub[which] = stub;
    const auto rva = [](const uint8_t* p) { return static_cast<unsigned long long>(p - Game().base); };
    Log("[gonecmd] %s exe+0x%llX (call exe+0x%llX -> %s exe+0x%llX): a command whose object is gone skips that call and "
        "takes the handler's own exit exe+0x%llX (counted); installed",
        kSites[which].name, rva(d.handler), rva(d.site), kSites[which].helperName, rva(d.helper), rva(d.exit));
    return true;
}

// the moved instructions as they run in the stub at `to` (their bytes `moved`, from the game's `origin`): a rel32 re-aimed
// at the same target, a jcc rel8 widened to the jcc rel32; returns the bytes written, 0 = a target out of rel32 reach
size_t CopyMoved(uint8_t* to, const DetourDef& def, const uint8_t* moved, const uint8_t* origin)
{
    if (def.relocKind == kRelJcc8) {
        memcpy(to, moved, def.relocAt);
        const uint8_t* const target = origin + def.relocEnd + static_cast<int8_t>(moved[def.relocAt + 1]);
        uint8_t* const j = to + def.relocAt;
        const int64_t rel = target - (j + 6);
        if (rel != static_cast<int32_t>(rel)) return 0;
        j[0] = 0x0F;
        j[1] = static_cast<uint8_t>(0x80 | (moved[def.relocAt] & 0x0F));
        const int32_t r32 = static_cast<int32_t>(rel);
        memcpy(j + 2, &r32, 4);
        memcpy(j + 6, moved + def.relocEnd, def.move - def.relocEnd);
        return def.move + 4u;
    }
    memcpy(to, moved, def.move);
    if (def.relocKind == kRelRel32) {
        int32_t old;
        memcpy(&old, moved + def.relocAt, 4);
        const uint8_t* const target = origin + def.relocEnd + old;
        const int64_t rel = target - (to + def.relocEnd);
        if (rel != static_cast<int32_t>(rel)) return 0;
        const int32_t r32 = static_cast<int32_t>(rel);
        memcpy(to + def.relocAt, &r32, 4);
    }
    return def.move;
}

// the detour stub: test each cast register (jz null); the moved instructions; mov r11,resume; jmp r11;
// null: mov rcx,&count; lock inc qword [rcx]; xor eax,eax; the handler's epilogue. 0 = a moved target out of reach.
size_t BuildDetourStub(uint8_t* out, const uint8_t* origin, const DetourDef& def, const uint8_t* moved, const uint8_t* resume,
                       volatile uint64_t* counter, const uint8_t* epi, size_t epiLen)
{
    size_t n = 0, jz[2] = {};
    int tests = 0;
    for (uint8_t r : def.regs) {
        if (r == kNoReg) continue;
        out[n++] = static_cast<uint8_t>(0x48 | (r >= 8 ? 5 : 0));  // test r,r
        out[n++] = 0x85;
        out[n++] = static_cast<uint8_t>(0xC0 | (r & 7) << 3 | (r & 7));
        out[n++] = 0x0F;  // jz rel32 (fixed below)
        out[n++] = 0x84;
        jz[tests++] = n;
        n += 4;
    }
    const size_t m = CopyMoved(out + n, def, moved, origin);
    if (!m) return 0;
    n += m;
    out[n++] = 0x49;  // mov r11,imm64 resume
    out[n++] = 0xBB;
    const uint64_t back = reinterpret_cast<uint64_t>(resume);
    memcpy(out + n, &back, 8);
    n += 8;
    out[n++] = 0x41;  // jmp r11
    out[n++] = 0xFF;
    out[n++] = 0xE3;
    for (int k = 0; k < tests; ++k) {
        const int32_t rel = static_cast<int32_t>(n - (jz[k] + 4));
        memcpy(out + jz[k], &rel, 4);
    }
    out[n++] = 0x48;  // mov rcx,imm64
    out[n++] = 0xB9;
    const uint64_t c = reinterpret_cast<uint64_t>(counter);
    memcpy(out + n, &c, 8);
    n += 8;
    static const uint8_t count[] = {0xF0, 0x48, 0xFF, 0x01, 0x31, 0xC0};  // lock inc qword [rcx]; xor eax,eax
    memcpy(out + n, count, sizeof count);
    n += sizeof count;
    memcpy(out + n, epi, epiLen);
    return n + epiLen;
}

size_t StubSizeFor(const DetourDef& def, size_t epiLen)
{
    size_t tests = 0;
    for (uint8_t r : def.regs) tests += r != kNoReg;
    return tests * 9 + def.move + (def.relocKind == kRelJcc8 ? 4u : 0u) + 13 + 16 + epiLen;
}

bool InstallDetourSite(int which)
{
    GoneCmdInfo d{};
    if (!GoneCmdDiscover(Game(), which, &d)) return false;  // one line logged
    const DetourDef& def = kDetours[which - kGoneCmdCallSites];
    uint8_t epi[kEpiCap];
    uint8_t unwind[kDetUnwindCap];
    size_t unwindLen = 0;
    size_t epiLen = GoneCmdTestNullExit(Game().base, d.handler, d.site, epi, sizeof epi, unwind, sizeof unwind, &unwindLen);
    if (!epiLen) return SiteFail(which, "the handler's unwind data is not one this guard can leave by");  // Discover checked it
    if (d.cont) epiLen = GoneCmdTestContinue(epi, d.cont);  // the null path goes on in the handler (the unwind info stays)
    if (kDetCode + StubSizeFor(def, epiLen) > kDetMem) return SiteFail(which, "stub too large");
    uint8_t* const mem = AllocNearGame(kDetMem);
    if (!mem) return SiteFail(which, "no memory near the game's code");
    uint8_t* const stub = mem + kDetCode;
    const int64_t rel = stub - (d.site + 5);
    if (rel != static_cast<int32_t>(rel)) {
        FreeOwnCode(mem);
        return SiteFail(which, "stub out of reach");
    }
    const size_t len = BuildDetourStub(stub, d.site, def, d.site, d.exit, &g_skips[which].n, epi, epiLen);
    if (!len) {
        FreeOwnCode(mem);
        return SiteFail(which, "a moved instruction's target out of the stub's reach");
    }
    memcpy(mem + kDetUnwind, unwind, unwindLen);
    auto* const table = reinterpret_cast<RUNTIME_FUNCTION*>(mem);
    table->BeginAddress = static_cast<DWORD>(kDetCode);
    table->EndAddress = static_cast<DWORD>(kDetCode + len);
    table->UnwindData = static_cast<DWORD>(kDetUnwind);
    DWORD old;
    if (!VirtualProtect(mem, kDetMem, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(mem);
        return SiteFail(which, "stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), mem, kDetMem);
    // a stub a stack walk cannot pass would cost crash reports their stacks: not installed without it
    if (!RtlAddFunctionTable(table, 1, reinterpret_cast<DWORD64>(mem))) {
        FreeOwnCode(mem);
        return SiteFail(which, "the stub's unwind info could not be registered");
    }
    uint8_t patch[16] = {0xE9};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &r32, 4);
    static const uint8_t nops[8][7] = {{}, {0x90}, {0x66, 0x90}, {0x0F, 0x1F, 0x00}, {0x0F, 0x1F, 0x40, 0x00},
                                         {0x0F, 0x1F, 0x44, 0x00, 0x00}, {0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00},
                                         {0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00}};  // the recommended multi-byte nops
    if (def.move - 5u >= 8u) {
        RtlDeleteFunctionTable(table);
        FreeOwnCode(mem);
        return SiteFail(which, "a window too long");
    }
    memcpy(patch + 5, nops[def.move - 5], def.move - 5u);
    if (!WriteCode(d.site, std::span<const uint8_t>(patch, def.move))) {
        RtlDeleteFunctionTable(table);
        FreeOwnCode(mem);
        return SiteFail(which, "could not write the handler's code");
    }
    g_handler[which] = d.handler;
    g_site[which] = d.site;
    g_stub[which] = stub;
    const auto rva = [](const uint8_t* p) { return static_cast<unsigned long long>(p - Game().base); };
    if (d.cont)
        Log("[gonecmd] %s exe+0x%llX (exe+0x%llX -> stub, %u bytes moved): a command whose object is gone skips the calls up "
            "to exe+0x%llX and goes on there (counted); installed",
            def.name, rva(d.handler), rva(d.site), static_cast<unsigned>(def.move), rva(d.cont));
    else
        Log("[gonecmd] %s exe+0x%llX (exe+0x%llX -> stub, %u bytes moved%s): a command whose object is gone returns through the "
            "handler's own frame (counted); installed",
            def.name, rva(d.handler), rva(d.site), static_cast<unsigned>(def.move),
            def.relocKind == kRelRel32 ? ", one re-aimed" : def.relocKind == kRelJcc8 ? ", one jcc widened" : "");
    return true;
}

bool InstallSite(int which) { return IsDetour(which) ? InstallDetourSite(which) : InstallCallSite(which); }

// the epilogue encoders (rsp-relative, MSVC's own short forms where they fit)
struct Emit {
    uint8_t* out;
    size_t cap, n = 0;
    bool ok = true;
    void put(uint8_t b)
    {
        if (n < cap) out[n++] = b;
        else ok = false;
    }
    void rspMem(uint8_t reg, uint32_t off)  // ModRM reg,[rsp+off] (+ SIB, disp)
    {
        const uint8_t mod = off == 0 ? 0 : off < 0x80 ? 1 : 2;
        put(static_cast<uint8_t>(mod << 6 | (reg & 7) << 3 | 4));
        put(0x24);
        if (mod == 1) put(static_cast<uint8_t>(off));
        if (mod == 2)
            for (int k = 0; k < 4; ++k) put(static_cast<uint8_t>(off >> 8 * k));
    }
};

}  // namespace

// a continuing null path: mov r11,imm64 at; jmp r11 (13 bytes; not a jmp rel32 / [rip], which the unwinder would take
// for a tail-call epilogue)
size_t GoneCmdTestContinue(uint8_t* out, const uint8_t* at)
{
    out[0] = 0x49;
    out[1] = 0xBB;
    const uint64_t a = reinterpret_cast<uint64_t>(at);
    memcpy(out + 2, &a, 8);
    out[10] = 0x41;
    out[11] = 0xFF;
    out[12] = 0xE3;
    return 13;
}

// test rcx,rcx; jz +5; jmp rel32 helper; mov rcx,imm64 counter; lock inc qword [rcx]; xor eax,eax; xor ecx,ecx; ret
size_t GoneCmdTestBuildStub(uint8_t* out, const uint8_t* at, const uint8_t* helper, volatile uint64_t* counter)
{
    size_t n = 0;
    static const uint8_t head[] = {0x48, 0x85, 0xC9, 0x74, 0x05, 0xE9};
    memcpy(out + n, head, sizeof head);
    n += sizeof head;
    const int32_t rel = static_cast<int32_t>(helper - (at + n + 4));
    memcpy(out + n, &rel, 4);
    n += 4;
    out[n++] = 0x48;
    out[n++] = 0xB9;
    const uint64_t c = reinterpret_cast<uint64_t>(counter);
    memcpy(out + n, &c, 8);
    n += 8;
    static const uint8_t tail[] = {0xF0, 0x48, 0xFF, 0x01, 0x31, 0xC0, 0x31, 0xC9, 0xC3};
    memcpy(out + n, tail, sizeof tail);
    n += sizeof tail;
    return n;  // 29
}

size_t GoneCmdTestNullExit(const uint8_t* base, const uint8_t* handler, const uint8_t* at, uint8_t* epilogue, size_t epiCap,
                           uint8_t* unwind, size_t unwindCap, size_t* unwindLen)
{
    // the codes of the entry at `at`, then of each entry it is chained to (the unwinder applies them in that order)
    uint16_t codes[96];
    size_t count = 0;
    const RUNTIME_FUNCTION* f = TaskMapGameFunction(base, at);
    bool primary = false;
    for (int depth = 0; f && depth < 4 && !primary; ++depth) {
        const uint8_t* const ui = base + f->UnwindData;
        const uint8_t version = ui[0] & 7, flags = ui[0] >> 3;
        if (version != 1 || (ui[3] & 0xF) != 0) return 0;  // a frame register
        if (flags == (UNW_FLAG_EHANDLER | UNW_FLAG_UHANDLER)) {
            // only __GSHandlerCheck (a frame with a stack cookie; the handler checks the cookie and continues the search,
            // so the stub's unwind info goes without it); any other exception handler: refused
            uint32_t h;
            memcpy(&h, ui + 4 + 2 * ((ui[2] + 1) & ~1), 4);
            const RUNTIME_FUNCTION* const hf = TaskMapGameFunction(base, base + h);
            const Pattern gs = ParsePattern(kGsHandler);
            if (!hf || hf->BeginAddress != h || hf->EndAddress - hf->BeginAddress < gs.size() || !MatchesAt(base + h, gs)) return 0;
        } else if ((flags & ~UNW_FLAG_CHAININFO) != 0) {
            return 0;  // another handler
        }
        if (static_cast<size_t>(at - (base + f->BeginAddress)) < ui[1]) return 0;              // inside a prolog
        if (count + ui[2] > sizeof codes / sizeof codes[0]) return 0;
        if (flags & UNW_FLAG_CHAININFO)  // a chained part may only save registers (one frame base for every entry)
            for (size_t k = 0; k < ui[2];) {
                const uint8_t op = ui[5 + 2 * k] & 0xF;
                if (op <= 2) return 0;
                k += op == 4 || op == 8 ? 2 : op == 5 || op == 9 ? 3 : 1;
            }
        memcpy(codes + count, ui + 4, 2 * static_cast<size_t>(ui[2]));
        count += ui[2];
        if (flags & UNW_FLAG_CHAININFO) f = reinterpret_cast<const RUNTIME_FUNCTION*>(ui + 4 + 2 * ((ui[2] + 1) & ~1));
        else primary = base + f->BeginAddress == handler;
        if (!(flags & UNW_FLAG_CHAININFO) && !primary) return 0;  // the frame is some other function's
    }
    if (!primary || !count) return 0;
    // two passes over the codes: the restores from their slots (rsp as in the body), then add rsp and pops in code order
    Emit e{epilogue, epiCap};
    for (int pass = 0; pass < 2; ++pass)
        for (size_t k = 0; k < count;) {
            const uint8_t op = codes[k] >> 8 & 0xF, info = static_cast<uint8_t>(codes[k] >> 12);
            const auto u32 = [&](size_t j) { return k + j + 1 < count ? (codes[k + j] | static_cast<uint32_t>(codes[k + j + 1]) << 16) : 0u; };
            size_t slots = 1;
            switch (op) {
            case 0:  // UWOP_PUSH_NONVOL
                if (info == 4) return 0;
                if (pass == 1) {
                    if (info >= 8) e.put(0x41);
                    e.put(static_cast<uint8_t>(0x58 | (info & 7)));
                }
                break;
            case 1:  // UWOP_ALLOC_LARGE
            case 2: {  // UWOP_ALLOC_SMALL
                uint32_t size = 0;
                if (op == 2) size = info * 8u + 8;
                else if (info == 0) {
                    slots = 2;
                    if (k + 1 >= count) return 0;
                    size = codes[k + 1] * 8u;
                } else {
                    slots = 3;
                    if (k + 2 >= count) return 0;
                    size = u32(1);
                }
                if (pass == 1) {
                    e.put(0x48);
                    if (size < 0x80) {
                        e.put(0x83);
                        e.put(0xC4);
                        e.put(static_cast<uint8_t>(size));
                    } else {
                        e.put(0x81);
                        e.put(0xC4);
                        for (int b = 0; b < 4; ++b) e.put(static_cast<uint8_t>(size >> 8 * b));
                    }
                }
                break;
            }
            case 4:  // UWOP_SAVE_NONVOL / _FAR: mov reg,[rsp+off]
            case 5:
            case 8:  // UWOP_SAVE_XMM128 / _FAR: movaps xmm,[rsp+off]
            case 9: {
                slots = op == 4 || op == 8 ? 2 : 3;
                if (k + slots - 1 >= count) return 0;
                const uint32_t off = slots == 2 ? codes[k + 1] * (op == 4 ? 8u : 16u) : u32(1);
                if (op <= 5 && info == 4) return 0;
                if (pass == 0) {
                    if (op <= 5) {
                        e.put(static_cast<uint8_t>(0x48 | (info >= 8 ? 4 : 0)));
                        e.put(0x8B);
                    } else {
                        if (info >= 8) e.put(0x44);
                        e.put(0x0F);
                        e.put(0x28);
                    }
                    e.rspMem(info, off);
                }
                break;
            }
            default:
                return 0;  // a frame register, a machine frame, version-2 epilogue codes: not ours to leave by
            }
            k += slots;
        }
    e.put(0xC3);
    if (!e.ok) return 0;
    // the stub's unwind info: the same codes (each operation's CodeOffset 0), prolog size 0, no handler, no chain
    const size_t len = 4 + 2 * ((count + 1) & ~static_cast<size_t>(1));
    if (count > 255 || len > unwindCap) return 0;
    memset(unwind, 0, len);
    unwind[0] = 1;
    unwind[2] = static_cast<uint8_t>(count);
    memcpy(unwind + 4, codes, 2 * count);
    for (size_t k = 0; k < count;) {
        const uint8_t op = codes[k] >> 8 & 0xF, info = static_cast<uint8_t>(codes[k] >> 12);
        unwind[4 + 2 * k] = 0;
        k += op == 1 ? (info ? 3 : 2) : op == 4 || op == 8 ? 2 : op == 5 || op == 9 ? 3 : 1;
    }
    *unwindLen = len;
    return e.n;
}

size_t GoneCmdTestBuildDetourStub(uint8_t* out, int which, const uint8_t* moved, const uint8_t* resume, volatile uint64_t* counter,
                                  const uint8_t* epi, size_t epiLen, const uint8_t* origin)
{
    if (which < kGoneCmdCallSites || which >= kGoneCmdSites) return 0;
    return BuildDetourStub(out, origin ? origin : moved, kDetours[which - kGoneCmdCallSites], moved, resume, counter, epi, epiLen);
}

bool GoneCmdDiscover(const GameModule& game, int which, GoneCmdInfo* out)
{
    if (which < 0 || which >= kGoneCmdSites) return false;
    const Pattern getterPat = ParsePattern(kObjectGetter);
    const auto getterOk = [&](uint8_t* getter) {
        return game.text.Contains(getter) && game.text.Contains(getter + getterPat.size() - 1) && MatchesAt(getter, getterPat);
    };
    if (IsDetour(which)) {
        const DetourDef& def = kDetours[which - kGoneCmdCallSites];
        auto hits = FindAll(game.text, ParsePattern(def.pattern));
        if (def.anchor) {  // several handlers share the bytes: keep the one whose call / jmp goes to the anchor's code
            const Pattern anchorPat = ParsePattern(def.anchor);
            std::erase_if(hits, [&](uint8_t* h) {
                uint8_t* const t = RipTarget(h + def.anchorOff, 1, 5);
                return !game.text.Contains(t) || !game.text.Contains(t + anchorPat.size() - 1) || !MatchesAt(t, anchorPat);
            });
        }
        if (hits.size() != 1) {
            Log("[gonecmd] %s not found (%zu matches; changed by an update or by another mod): this site not guarded", def.name,
                hits.size());
            return false;
        }
        uint8_t* const fn = hits[0];
        for (uint16_t g : def.getters)
            if (g && !getterOk(RipTarget(fn + g, 1, 5))) return SiteFail(which, "the command's object getter differs");
        if (def.relocKind == kRelRel32) {  // the moved operand / call must point into the game
            int32_t rel;
            memcpy(&rel, fn + def.merge + def.relocAt, 4);
            const uint8_t* const t = fn + def.merge + def.relocEnd + rel;
            if (t < game.base || t >= game.base + game.sizeOfImage) return SiteFail(which, "a moved instruction points outside the game");
        }
        uint8_t epi[kEpiCap], unwind[kDetUnwindCap];
        size_t unwindLen = 0;
        if (!GoneCmdTestNullExit(game.base, fn, fn + def.merge, epi, sizeof epi, unwind, sizeof unwind, &unwindLen))
            return SiteFail(which, "the handler's unwind data is not one this guard can leave by");
        out->relocKind = def.relocKind;
        out->relocAt = def.relocAt;
        out->relocEnd = def.relocEnd;
        out->stubMove = static_cast<uint8_t>(def.move + (def.relocKind == kRelJcc8 ? 4 : 0));
        out->handler = fn;
        out->site = fn + def.merge;
        out->helper = nullptr;
        out->exit = fn + def.merge + def.move;
        out->cont = def.cont ? fn + def.cont : nullptr;
        out->stub = g_stub[which];
        out->move = def.move;
        return true;
    }
    const SiteDef& def = kSites[which];
    const auto hits = FindAll(game.text, ParsePattern(def.pattern));
    if (hits.size() != 1) {
        Log("[gonecmd] %s not found (%zu matches; changed by an update or by another mod): this site not guarded", def.name,
            hits.size());
        return false;
    }
    uint8_t* const fn = hits[0];
    if (!getterOk(RipTarget(fn + def.getter, 1, 5))) return SiteFail(which, "the command's object getter differs");
    uint8_t* const helper = RipTarget(fn + def.call, 1, 5);
    const Pattern helperPat = ParsePattern(def.helper);
    if (!game.text.Contains(helper) || !game.text.Contains(helper + helperPat.size() - 1) ||
        !MatchesAtCallable(helper, helperPat, def.helperName))
        return SiteFail(which, "the handler's call goes elsewhere");
    uint8_t* const exit = JccTarget(fn + def.jcc);
    const Pattern exitPat = ParsePattern(def.exit);
    if (!exit || !game.text.Contains(exit) || !game.text.Contains(exit + exitPat.size() - 1) || !MatchesAt(exit, exitPat))
        return SiteFail(which, "the check after the call does not lead to the handler's exit");
    out->handler = fn;
    out->site = fn + def.call;
    out->helper = helper;
    out->exit = exit;
    out->stub = g_stub[which];
    out->move = 0;
    return true;
}

bool InstallGoneObjectCommandGuard(bool beforeGameCode, uint64_t sites)
{
    bool any = false, all = true;
    for (int i = 0; i < kGoneCmdSites; ++i)
        if (sites & (1ull << i)) {
            if (g_site[i]) any = true;
            else all = false;
        }
    if (all) return true;
    if (!beforeGameCode) {
        Log("[gonecmd] only installed while the game starts: GoneObjectCommandGuard not installed");
        return any;
    }
    int asked = 0, guarded = 0;
    for (int i = 0; i < kGoneCmdSites; ++i) {
        if (!(sites & (1ull << i))) continue;
        ++asked;
        if (!g_site[i]) InstallSite(i);
        if (g_site[i]) ++guarded;
    }
    if (!guarded) Log("[gonecmd] no site guarded: GoneObjectCommandGuard not installed");
    else Log("[gonecmd] GoneObjectCommandGuard: %d of %d sites guarded", guarded, asked);
    return guarded > 0;
}

bool GoneCmdState(int which, GoneCmdInfo* out, uint64_t* skips)
{
    if (which < 0 || which >= kGoneCmdSites) return false;
    if (out) {
        out->handler = g_handler[which];
        out->site = g_site[which];
        out->stub = g_stub[which];
    }
    if (skips) *skips = g_skips[which].n;
    return g_site[which] != nullptr;
}

const char* GoneCmdSiteName(int which) { return which >= 0 && which < kGoneCmdSites ? NameOf(which) : ""; }

void LogGoneCmdStats()
{
    uint64_t n[kGoneCmdSites];
    bool changed = false, installed = false;
    for (int i = 0; i < kGoneCmdSites; ++i) {
        n[i] = g_skips[i].n;
        installed |= g_site[i] != nullptr;
        changed |= n[i] != g_skipsLogged[i];
    }
    if (!installed || !changed) return;
    char line[768];
    size_t at = 0;
    for (int i = 0; i < kGoneCmdSites && at < sizeof line; ++i) {
        if (!n[i]) continue;
        const int w = snprintf(line + at, sizeof line - at, "%s%s %llu", at ? ", " : "", LabelOf(i),
                               static_cast<unsigned long long>(n[i]));
        if (w < 0) break;
        at += static_cast<size_t>(w);
    }
    Log("[gonecmd] commands for an object that was gone, skipped (the game would have crashed there): %s", line);
    for (int i = 0; i < kGoneCmdSites; ++i) g_skipsLogged[i] = n[i];
}

}  // namespace opf
