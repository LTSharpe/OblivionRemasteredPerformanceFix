// GoneObjectCommandGuard self-test (GitHub #67, S-125), included by selftest.cpp (after RiddenHorseRemovalFix's, as the DLL
// installs them). Build 1.512.105 (TimeDateStamp 0xF19077A4).
// Call sites (4): Creature_/Character_RequestPreloadCreatureOrNPCActor, Character_ReleaseCachedCreatureOrNPCInventoryItems,
// Remove_Magic_Shader_Hit_Effect, Hide_Subtitle_Handler. Discovery of each on the mapped exe; the report's crash reproduced
// on the mapped exe before the install (each handler run under SEH with a command whose object is gone: an access violation
// in its helper, for the preload handler at exe+0x2DC0356 reading 0x8 as in both #67 dumps); fail closed on a changed object
// getter (every site), a changed helper (the three GetWorld sites), 0 or 2 copies of a pattern, a check after the call that
// no longer goes to the handler's exit, another mod's jump over a call and a call retargeted to another mod's code (that site
// not installed, their bytes left alone, one log line each); start-up only; one site not found: the others install
// ("N of M"); the install (only each call's 4 target bytes change); the stub run through a small caller of ours with a fake
// helper (object present: the helper gets the same rcx and its rax comes back, not counted; gone: rax = rcx = 0, counted);
// the installed handlers run on the mapped exe with the object gone: they return through their own exit, counted once each.
// Detour sites (13): discovery (handler, merge, moved length) on the mapped exe; the way out made from the handler's unwind
// codes, byte for byte, for three frames (xmm saves; a large frame with disp32 slots; a chained .pdata entry); refusals of
// unwind data the guard cannot leave by (a frame register, a machine frame, an exception handler, the merge inside a
// prolog, an entry that is another function's, a chained part that pushes or allocates); every instruction of each
// installed stub unwound from a synthetic stack gives the same caller, rsp and registers as the stock merge (the jump back
// `mov r11; jmp r11` and the way out included); the present path of two stubs (Weapon_Drawn_Sync; PairKnockExplosion, two
// registers) run with fake objects and our own landing as the resume point; the fall-timer and body-update handlers run
// with an object of another class (fake classes behind the three StaticClass statics): stock crashes at the merge, guarded
// counted with every register restored; the stock crash at each merge with the object gone (10 handlers: the
// access at the merge, reading the field offset; two exit early for a null object and crash only for an object of
// another class); another mod's jump over a merge (not installed, left alone); the install
// (only the moved bytes change: jmp stub + nops; the stub: the register tests, the moved bytes, jmp back, the count, the
// epilogue; its unwind info registered and found); the installed handlers run with the object gone through a caller of
// ours that loads marker values into every non-volatile register (rbx, rbp, rsi, rdi, r12-r15, xmm6-xmm15) and compares
// them and rsp after the return: no crash, all restored, counted once (the body-update handler: its own early exit, not
// counted, the fall-timer handler likewise; the combat-set handler counted, with RiddenHorseRemovalFix installed before it).
// gh67sites (27 more detour sites, 44 in all): the same checks for each (discovery, install bytes with a re-aimed rel32 or a
// widened jcc compared by target, the stub's unwind at every instruction, the guarded run with registers checked; three
// stock crashes where only the getter and the cast run first); a re-aimed `mov rcx,[rip+x]` run from a stub away from the
// game (it reads the game's global); the 64-site masks. Review fixes (gh67sitesfix): the door teleport callback's null
// path goes on in the handler (`mov r11,fn+0xCC; jmp r11`; its bytes, the unwind at both instructions); Disable_Controls
// run guarded with an Actor that is not a pawn (a fourth fake class): counted, registers restored (its stock run would go
// on into game code past the merge, so only the guarded one runs). The door handler's +0x173 / +0x185 null exits stay
// static checks (reaching them needs a door whose test 0x4637F60 looks up a class function through the mapped exe).
#pragma once
namespace gonecmd {

constexpr int N = opf::kGoneCmdSites;
constexpr int NC = opf::kGoneCmdCallSites;
struct Want {
    uint32_t handler, site, helper, exit;  // RVAs
    uint32_t len;                          // handler bytes compared (the pattern's length)
    uint32_t jcc;                          // the je after the call (handler offset)
    uint32_t faultAt;                      // the stock crash's address (the helper's first read through rcx)
    uint64_t faultRead;                    // the address it reads with rcx = 0
};
constexpr Want kWant[NC] = {
    {0x476A890, 0x476A8D2, 0x2DC0350, 0x476AAB8, 0x53, 0x4D, 0x2DC0356, 0x8},
    {0x4769F20, 0x4769F62, 0x2DC0350, 0x4769FCD, 0x4C, 0x4A, 0x2DC0356, 0x8},
    {0x476A410, 0x476A463, 0x2DC0350, 0x476A4A9, 0x5D, 0x5B, 0x2DC0356, 0x8},
    {0x4766660, 0x476669B, 0x495AFB0, 0x47666C3, 0x44, 0x42, 0x495AFB0, 0x108},
};
constexpr uint16_t kNoFault = 0xFFFF;  // stock does not crash with a null object (it exits before the merge)
constexpr uint16_t kNotRun = 0xFFFE;   // not run stock here (RiddenHorseRemovalFix's stub follows the merge)
struct WantDet {
    uint32_t handler;
    uint16_t merge;
    uint8_t move;
    uint16_t faultOff;  // the stock crash: handler + merge (the merge's own read), or kNoFault / kNotRun
    uint32_t faultRead;
    uint8_t counts;     // the guarded run with a null object: 1 through the stub (counted), 0 the handler's own exit before
                        // the merge, kCountsIfFlag = counted when the flag argument (the entry address's low byte) is not 0,
                        // kCountsNotRun = not run (game code with effects runs before the merge)
    uint8_t split;      // the second moved instruction's offset in the stub (0 = one instruction)
    uint32_t wrongRead; // the stock crash's read with an object of another class (0 = not run)
    uint8_t reg0 = 3, reg1 = 0xFF;  // the registers the stub tests (rbx; 0xFF = none)
    uint16_t cont = 0;              // the null path goes on in the handler at this offset (0 = the way out)
};
constexpr uint32_t kWrongGuardedOnly = 0xFFFFFFFFu;  // wrongRead: the wrong-class run only guarded (stock goes on past the merge)
constexpr uint8_t kCountsIfFlag = 2, kCountsNotRun = 3;
constexpr WantDet kDet[N - NC] = {
    {0x473DA40, 0x48, 6, 0x48, 0x0, true, 3, 0},      // Update_Character_Movement_Metrics: mov rax,[rbx]; mov rcx,rbx
    {0x4730990, 0x40, 7, 0x40, 0x7D8, true, 0, 0},    // Weapon_Drawn_Sync
    {0x4731F70, 0x40, 7, 0x40, 0x7E8, true, 0, 0},    // Update_AllActorValues
    {0x4742CC0, 0x47, 7, 0x47, 0x7D8, true, 0, 0},    // Character_WeaponsUpdate_Quiver
    {0x4739B20, 0x46, 7, 0x46, 0x7D8, true, 0, 0},    // Ammo_Count_Update_Removed
    {0x472D820, 0x47, 7, 0x47, 0x7E0, true, 0, 0},    // Update_Current_Spell
    {0x47316D0, 0x92, 7, 0x92, 0x748, true, 0, 0, 7, 3},  // PairKnockExplosion (both casts null; rdi, then rbx)
    {0x4763EB0, 0x38, 6, 0x38, 0x0, true, 3, 0},      // Force_Stop_Texture_Effect
    {0x4731B20, 0x5B, 7, kNoFault, 0, false, 0, 0x770},  // ResetFallTimer: null or a non-actor exits; an Actor that is not a pawn crashes
    {0x4727840, 0x38, 7, 0x38, 0xF58, true, 0, 0},    // Cure_All_Disease_Upon_Loading
    {0x4732830, 0x38, 6, 0x38, 0x0, true, 3, 0},      // InitLoadGame_ResetActorSignal
    {0x47386E0, 0x5D, 7, kNoFault, 0, false, 0, 0xF40},  // Character_Body_Update_*: null exits; another class crashes
    {0x470BEB0, 0x64, 8, kNotRun, 0, true, 3, 0},     // Signal_Player_TargetedInCombat_*: mov rcx,rbx; mov [rsp+48h],rbx
    // gh67sites (stock runs only where nothing but the object getter and the cast runs before the fault)
    {0x472D740, 0x3B, 7, kNotRun, 0, 1, 0, 0},           // Pair_ShieldBashAnimCancel: mov rdx,[rip+x] (re-aimed)
    {0x472F540, 0x6A, 7, kNotRun, 0, 1, 3, 0},           // PairReceiveTrap (a stack-cookie frame): xor r9d,r9d; lea rcx,[rbp-60h]
    {0x4730470, 0x40, 8, 0x48, 0xC38, 1, 0, 0},          // Send_Attack_Reach: mulss xmm6,[rip+x]; then movss [rbx+0C38h],xmm6
    {0x4731890, 0xD5, 5, kNotRun, 0, kCountsNotRun, 0, 0},  // PairKnockExplosion_SourcePos (cookie frame): call (re-aimed)
    {0x4731D00, 0x4A, 5, kNotRun, 0, 1, 0, 0, 6},        // Update_AllActorValues (second): lea r8,[rsp+20h] (rsi)
    {0x4732140, 0x3F, 5, kNotRun, 0, 1, 2, 0},           // SendGroundMaterialType: mov edx,edi; mov rcx,rbx
    {0x4732700, 0x50, 6, 0x65, 0x7E8, 1, 0, 0},          // Update_OneActorValue: movss [rsp+20h],xmm7; then [rbx+7E8h]
    {0x4742DF0, 0x3F, 8, 0x4A, 0xF58, 1, 0, 0},          // Vampirism_level: movss xmm1,[rip+x]; then [rbx+0F58h]
    {0x4761000, 0x41, 7, kNotRun, 0, 1, 0, 0},           // Destroy_EffectSetting_Menu_Handler: mov rcx,[rip+x]
    {0x47355B0, 0x3F, 5, kNotRun, 0, 1, 0, 0},           // the pawn component command: call (re-aimed)
    {0x4735650, 0x3F, 5, kNotRun, 0, 1, 0, 0},           // Animation_Transition_Sync
    {0x4738610, 0x40, 5, kNotRun, 0, 1, 0, 0},           // Update_Ghost
    {0x4735A50, 0x47, 5, kNotRun, 0, 1, 0, 0},           // Emotion_Pairing
    {0x4739E20, 0x48, 5, kNotRun, 0, 1, 0, 0},           // Update_EyeHeadingAndPitch
    {0x4705850, 0x3F, 8, kNotRun, 0, 1, 3, 0},           // Despawn_Arrow_Projectile: mov rcx,rdi; call (re-aimed)
    {0x4708700, 0xB5, 6, kNotRun, 0, kCountsNotRun, 3, 0, 7, 0xFF, 0xCC},  // the door teleport callback: mov rdx,rdi; mov rcx,rsi
                                                         // (rdi); null goes on at +0xCC (the unfreeze runs before: not run)
    {0x470A470, 0x63, 7, kNoFault, 0, 0, 0, kWrongGuardedOnly},  // Disable_Controls: a null object exits first; a
                                                         // non-pawn Actor reaches the merge null (stock crashes later)
    {0x470AFE0, 0x7B, 8, kNotRun, 0, 1, 3, 0, 7},        // Send_Door_Teleportation_Request, the door (rdi): mov rcx,rdi; call
    {0x470AFE0, 0x173, 6, kNotRun, 0, 0, 3, 0, 6},       // the same, the pawn (rsi) before one tail call (the door's site exits first)
    {0x470AFE0, 0x185, 6, kNotRun, 0, 0, 3, 0, 6},       // the same, before the other tail call
    {0x472D190, 0x56, 12, kNotRun, 0, 1, 0, 0, 7},       // Notify_Continuous_Trap (cookie frame): mov qword [rsp+0E0h],0 (rdi)
    {0x472D930, 0x38, 7, kNotRun, 0, 1, 0, 0},           // Send_Force_Stop_Cast: mov rdx,[rip+x]
    {0x472F760, 0x93, 7, kNotRun, 0, 1, 0, 0},           // Response_Shield_Bash_Request: mov rdx,[rip+x]
    {0x472F820, 0x45, 7, kNotRun, 0, kCountsIfFlag, 0, 0},  // Response_Spell_Cast_Request, after its flag test: mov rdx,[rip+x]
    {0x4731ED0, 0x62, 7, kNotRun, 0, 1, 0, 0},           // Signal_Dynamic_Idle_Start_For_Reverse: mov rdx,[rip+x]
    {0x473C7F0, 0x52, 5, kNotRun, 0, 1, 3, 0, 7},        // Actor_Lifestate_Pairing: test bpl,bpl; je (widened) (rdi)
    {0x4773F60, 0x38, 7, kNotRun, 0, 1, 0, 0},           // Stop_Clairvoyance_Effect: lea rcx,[rbx+0DF0h]
};
// the StaticClass functions the wrong-class runs give fake classes (their static's slot at +7: mov rax,[rip+x]); the fourth
// is Disable_Controls' pawn cast (depth 2 under the Actor)
constexpr uint32_t kActorClass = 0x2DBF8C0, kPawnClass = 0x46B6FA0, kCharClass = 0x46B19E0, kCtrlPawnClass = 0x46A9B30;

// one virtual unwind of a pc from a synthetic stack and marker registers: the caller's pc, rsp, and every non-volatile
struct Unwound {
    M128A xmm[10] = {};
    DWORD64 rip = 0, rsp = 0, gpr[8] = {};
    uint64_t ok = 0;
};
alignas(16) static uint64_t g_stack[0x200];
// the machine state at an ip inside the way out: the way out's instructions before it run on the context (restores load
// from the stack, add rsp, pops), as the cpu would have done them; from `add rsp` on the unwinder emulates the rest of an
// epilogue from the real registers and rsp, not from the unwind codes, so a static context is only right before it
static bool RunEpilogueTo(CONTEXT& c, const uint8_t* p, const uint8_t* ip)
{
    DWORD64* const gpr = &c.Rax;  // Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, R8..R15 in register-number order
    while (p < ip) {
        size_t k = 0;
        const uint8_t rex = (p[0] & 0xF0) == 0x40 ? p[k++] : 0;
        if (p[k] == 0xC3) return false;
        if ((p[k] & 0xF8) == 0x58) {  // pop r
            gpr[(p[k] & 7) | (rex & 1 ? 8 : 0)] = *reinterpret_cast<const DWORD64*>(c.Rsp);
            c.Rsp += 8;
            p += k + 1;
            continue;
        }
        if (rex == 0x48 && (p[k] == 0x83 || p[k] == 0x81) && p[k + 1] == 0xC4) {  // add rsp,imm
            c.Rsp += p[k] == 0x83 ? p[k + 2] : *reinterpret_cast<const uint32_t*>(p + k + 2);
            p += k + (p[k] == 0x83 ? 3 : 6);
            continue;
        }
        const bool xmm = p[k] == 0x0F && p[k + 1] == 0x28;
        if (!xmm && p[k] != 0x8B) return false;
        k += xmm ? 2 : 1;
        const uint8_t modrm = p[k], mod = modrm >> 6;
        if ((modrm & 7) != 4 || p[k + 1] != 0x24) return false;  // [rsp+disp] only
        const uint32_t off = mod == 0 ? 0 : mod == 1 ? p[k + 2] : *reinterpret_cast<const uint32_t*>(p + k + 2);
        const uint8_t reg = static_cast<uint8_t>((modrm >> 3 & 7) | (rex & 4 ? 8 : 0));
        const uint8_t* const src = reinterpret_cast<const uint8_t*>(c.Rsp) + off;
        if (xmm) memcpy(&(&c.Xmm0)[reg], src, 16);
        else gpr[reg] = *reinterpret_cast<const DWORD64*>(src);
        p += k + 2 + (mod == 1 ? 1 : mod == 2 ? 4 : 0);
    }
    return true;
}
static Unwound UnwindAt(const uint8_t* ip, const uint8_t* wayOut = nullptr)
{
    Unwound u;
    DWORD64 imageBase = 0;
    RUNTIME_FUNCTION* const f = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(ip), &imageBase, nullptr);
    if (!f) return u;
    for (size_t k = 0; k < sizeof g_stack / sizeof g_stack[0]; ++k) g_stack[k] = 0x5A5A000000000000ull + k * 0x1111;
    CONTEXT c{};
    c.Rip = reinterpret_cast<DWORD64>(ip);
    c.Rsp = reinterpret_cast<DWORD64>(g_stack);
    DWORD64* const regs[8] = {&c.Rbx, &c.Rbp, &c.Rsi, &c.Rdi, &c.R12, &c.R13, &c.R14, &c.R15};
    for (int k = 0; k < 8; ++k) *regs[k] = 0xC0DE000000000000ull + k;
    M128A* const x = &c.Xmm6;
    for (int k = 0; k < 10; ++k) x[k].Low = x[k].High = 0xFEED000000000000ull + k;
    if (wayOut && ip > wayOut && !RunEpilogueTo(c, wayOut, ip)) return u;
    void* hd = nullptr;
    DWORD64 ef = 0;
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, c.Rip, f, &c, &hd, &ef, nullptr);
    u.ok = 1;
    u.rip = c.Rip;
    u.rsp = c.Rsp;
    for (int k = 0; k < 8; ++k) u.gpr[k] = *regs[k];
    for (int k = 0; k < 10; ++k) u.xmm[k] = x[k];
    return u;
}
static bool SameUnwind(const Unwound& a, const Unwound& b)
{
    return a.ok && b.ok && a.rip == b.rip && a.rsp == b.rsp && memcmp(a.gpr, b.gpr, sizeof a.gpr) == 0 &&
           memcmp(a.xmm, b.xmm, sizeof a.xmm) == 0;
}
// the length of one instruction of the generated way out (movaps / mov from [rsp+x], add rsp, pop, ret)
static size_t EpiInsnLen(const uint8_t* p)
{
    if (p[0] == 0xC3 || (p[0] & 0xF8) == 0x58) return 1;
    if (p[0] == 0x41 && (p[1] & 0xF8) == 0x58) return 2;
    if (p[0] == 0x48 && p[1] == 0x83) return 4;
    if (p[0] == 0x48 && p[1] == 0x81) return 7;
    size_t k = (p[0] == 0x44 || p[0] == 0x48 || p[0] == 0x4C) ? 1 : 0;
    k += p[k] == 0x0F ? 2 : 1;
    const uint8_t mod = p[k] >> 6;
    return k + 2 + (mod == 1 ? 1 : mod == 2 ? 4 : 0);
}

// a present-path / null-path run of a test stub: caller(rbxValue, rdiValue) loads rbx and rdi, calls the stub; the stub's
// resume target (landing) counts and returns to the caller; rax and rcx after the call go to out[0], out[1]
//   push rbx; push rdi; sub rsp,28h; mov rbx,rcx; mov rdi,rdx; mov r11,stub; call r11; mov r11,out; mov [r11],rax;
//   mov [r11+8],rcx; add rsp,28h; pop rdi; pop rbx; ret        landing: mov r11,&landed; inc qword [r11]; ret
static size_t BuildPresentCaller(uint8_t* out, const uint8_t* stub, uint64_t* regs)
{
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> b) {
        for (uint8_t x : b) out[n++] = x;
    };
    auto put64 = [&](uint64_t v) {
        memcpy(out + n, &v, 8);
        n += 8;
    };
    put({0x53, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0xFA, 0x49, 0xBB});
    put64(reinterpret_cast<uint64_t>(stub));
    put({0x41, 0xFF, 0xD3, 0x49, 0xBB});
    put64(reinterpret_cast<uint64_t>(regs));
    put({0x49, 0x89, 0x03, 0x49, 0x89, 0x4B, 0x08, 0x48, 0x83, 0xC4, 0x28, 0x5F, 0x5B, 0xC3});
    return n;
}
static size_t BuildLanding(uint8_t* out, uint64_t* landed)
{
    size_t n = 0;
    out[n++] = 0x49;
    out[n++] = 0xBB;
    const uint64_t a = reinterpret_cast<uint64_t>(landed);
    memcpy(out + n, &a, 8);
    n += 8;
    const uint8_t tail[] = {0x49, 0xFF, 0x03, 0xC3};
    memcpy(out + n, tail, sizeof tail);
    return n + sizeof tail;
}
constexpr uint32_t kGetter = 0xD890E0;
constexpr uint32_t kBuild = 0xF19077A4u;  // the game's own handlers run from the mapped exe only on the build we know

// the way out the guard makes from three handlers' unwind codes (what their own epilogues restore, in MSVC's encodings)
struct WantEpi {
    int site;
    uint8_t len;
    uint8_t bytes[64];
};
const WantEpi kEpi[] = {
    // Update_Character_Movement_Metrics: movaps xmm7,[rsp+20h]; movaps xmm6,[rsp+30h]; add rsp,40h; pop rbx; ret
    {opf::kGoneCmdMovementMetrics, 16, {0x0F, 0x28, 0x7C, 0x24, 0x20, 0x0F, 0x28, 0x74, 0x24, 0x30, 0x48, 0x83, 0xC4, 0x40, 0x5B, 0xC3}},
    // PairKnockExplosion: movaps xmm9..xmm6,[rsp+80h..0B0h]; mov rbx,[rsp+0D0h]; add rsp,0C0h; pop rdi; ret
    {opf::kGoneCmdKnockExplosion, 51, {0x44, 0x0F, 0x28, 0x8C, 0x24, 0x80, 0x00, 0x00, 0x00, 0x44, 0x0F, 0x28, 0x84, 0x24, 0x90, 0x00,
                                       0x00, 0x00, 0x0F, 0x28, 0xBC, 0x24, 0xA0, 0x00, 0x00, 0x00, 0x0F, 0x28, 0xB4, 0x24, 0xB0, 0x00,
                                       0x00, 0x00, 0x48, 0x8B, 0x9C, 0x24, 0xD0, 0x00, 0x00, 0x00, 0x48, 0x81, 0xC4, 0xC0, 0x00, 0x00,
                                       0x00, 0x5F, 0xC3}},
    // Signal_Player_TargetedInCombat_* (chained: rdi saved after the prolog): mov rdi,[rsp+30h]; mov rbx,[rsp+40h];
    // add rsp,20h; pop rsi; ret
    {opf::kGoneCmdCombatSet, 16, {0x48, 0x8B, 0x7C, 0x24, 0x30, 0x48, 0x8B, 0x5C, 0x24, 0x40, 0x48, 0x83, 0xC4, 0x20, 0x5E, 0xC3}},
};

static bool NoneInstalled()
{
    for (int i = 0; i < N; ++i)
        if (opf::GoneCmdState(i, nullptr, nullptr)) return false;
    return true;
}

// a handler of the game run with (entry, entry, entry, entry) under SEH (no C++ objects here); true = it faulted
using HandlerFn = void (*)(void* a, void* b, void* c, void* d);
static bool HandlerFaults(HandlerFn fn, void* entry, uintptr_t* at, uintptr_t* read)
{
    __try {
        fn(entry, entry, entry, entry);
    } __except (*at = reinterpret_cast<uintptr_t>(GetExceptionInformation()->ExceptionRecord->ExceptionAddress),
                *read = GetExceptionInformation()->ExceptionRecord->ExceptionInformation[1],
                GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return true;
    }
    return false;
}

// the fake helper the test stub jumps to: records rcx, returns a marker
static void* g_gotRcx = nullptr;
static int g_helperCalls = 0;
static uint64_t FakeHelper(void* object)
{
    g_gotRcx = object;
    ++g_helperCalls;
    return 0x5151;
}

// a caller of ours: call the stub with rcx = the object, store rcx and rax after it
//   sub rsp,28h; mov r11,stub; call r11; mov r11,out; mov [r11],rcx; mov [r11+8],rax; add rsp,28h; ret
static size_t BuildCaller(uint8_t* out, const uint8_t* stub, uint64_t* regs)
{
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> b) {
        for (uint8_t x : b) out[n++] = x;
    };
    auto put64 = [&](uint64_t v) {
        memcpy(out + n, &v, 8);
        n += 8;
    };
    put({0x48, 0x83, 0xEC, 0x28, 0x49, 0xBB});
    put64(reinterpret_cast<uint64_t>(stub));
    put({0x41, 0xFF, 0xD3, 0x49, 0xBB});
    put64(reinterpret_cast<uint64_t>(regs));
    put({0x49, 0x89, 0x0B, 0x49, 0x89, 0x43, 0x08, 0x48, 0x83, 0xC4, 0x28, 0xC3});
    return n;
}

// the register check: void thunk(fn, entry, out). Saves our non-volatiles, loads markers into rbx, rbp, rsi, rdi, r12-r15
// (gpr[k]) and xmm6-xmm15 (from xmm[]), calls fn(entry, entry, entry, entry), stores those registers to out (8 + 10x16
// bytes), rsp after the call at out+0xE0 and before it at out+0xE8, restores ours.
struct RegOut {
    uint64_t gpr[8];
    uint8_t xmm[10][16];
    uint64_t rspAfter, rspBefore;
};
static size_t BuildRegCheck(uint8_t* out, const uint64_t* gpr, const uint8_t* xmm)
{
    size_t n = 0;
    auto put = [&](std::initializer_list<uint8_t> b) {
        for (uint8_t x : b) out[n++] = x;
    };
    auto put32 = [&](uint32_t v) {
        memcpy(out + n, &v, 4);
        n += 4;
    };
    auto put64 = [&](uint64_t v) {
        memcpy(out + n, &v, 8);
        n += 8;
    };
    put({0x53, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57});  // push rbx..r15
    put({0x48, 0x81, 0xEC});                                                          // sub rsp,0C8h
    put32(0xC8);
    for (int k = 0; k < 10; ++k) {  // movaps [rsp+20h+16k],xmm(6+k)
        const int r = 6 + k;
        if (r >= 8) put({0x44});
        put({0x0F, 0x29, static_cast<uint8_t>(0x84 | (r & 7) << 3), 0x24});
        put32(0x20 + 16 * k);
    }
    put({0x4C, 0x89, 0x84, 0x24});  // mov [rsp+0C0h],r8
    put32(0xC0);
    put({0x49, 0x89, 0xA0});  // mov [r8+0E8h],rsp
    put32(0xE8);
    put({0x48, 0x8B, 0xC1, 0x48, 0x8B, 0xCA, 0x4C, 0x8B, 0xC2, 0x4C, 0x8B, 0xCA});  // mov rax,rcx; rcx = r8 = r9 = rdx
    static const uint8_t movImm[8][2] = {{0x48, 0xBB}, {0x48, 0xBD}, {0x48, 0xBE}, {0x48, 0xBF},
                                         {0x49, 0xBC}, {0x49, 0xBD}, {0x49, 0xBE}, {0x49, 0xBF}};
    for (int k = 0; k < 8; ++k) {
        put({movImm[k][0], movImm[k][1]});
        put64(gpr[k]);
    }
    put({0x49, 0xBB});  // mov r11,xmm
    put64(reinterpret_cast<uint64_t>(xmm));
    for (int k = 0; k < 10; ++k) {  // movups xmm(6+k),[r11+16k]
        const int r = 6 + k;
        put({static_cast<uint8_t>(r >= 8 ? 0x45 : 0x41), 0x0F, 0x10, static_cast<uint8_t>(0x83 | (r & 7) << 3)});
        put32(16 * k);
    }
    put({0xFF, 0xD0});  // call rax
    put({0x4C, 0x8B, 0x9C, 0x24});  // mov r11,[rsp+0C0h]
    put32(0xC0);
    put({0x49, 0x89, 0xA3});  // mov [r11+0E0h],rsp
    put32(0xE0);
    static const uint8_t store[8][3] = {{0x49, 0x89, 0x9B}, {0x49, 0x89, 0xAB}, {0x49, 0x89, 0xB3}, {0x49, 0x89, 0xBB},
                                        {0x4D, 0x89, 0xA3}, {0x4D, 0x89, 0xAB}, {0x4D, 0x89, 0xB3}, {0x4D, 0x89, 0xBB}};
    for (int k = 0; k < 8; ++k) {  // mov [r11+8k],reg
        put({store[k][0], store[k][1], store[k][2]});
        put32(8 * k);
    }
    for (int k = 0; k < 10; ++k) {  // movups [r11+40h+16k],xmm(6+k)
        const int r = 6 + k;
        put({static_cast<uint8_t>(r >= 8 ? 0x45 : 0x41), 0x0F, 0x11, static_cast<uint8_t>(0x83 | (r & 7) << 3)});
        put32(0x40 + 16 * k);
    }
    for (int k = 0; k < 10; ++k) {  // movaps xmm(6+k),[rsp+20h+16k]
        const int r = 6 + k;
        if (r >= 8) put({0x44});
        put({0x0F, 0x28, static_cast<uint8_t>(0x84 | (r & 7) << 3), 0x24});
        put32(0x20 + 16 * k);
    }
    put({0x48, 0x81, 0xC4});  // add rsp,0C8h
    put32(0xC8);
    put({0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0x5B, 0xC3});
    return n;
}

// fake classes for the wrong-class runs: Actor (depth 1), paired pawn (2), paired character (3), Disable_Controls' pawn (2),
// each class's chain array holding its ancestors' +0x30 at their depth (the inline cast's test); the four StaticClass
// functions' statics point at
// them while a run lasts. The object: an Actor that is neither.
alignas(16) static uint8_t g_cls[4][0x40];
static const uint8_t* g_chain[4][4];
alignas(16) static uint8_t g_wrongObj[0x1000];
alignas(16) static void* g_wrongEntry[4];
static uint8_t* g_classSlot[4];
static uint64_t g_classOrig[4];
static bool FakeClasses(const opf::GameModule& game, bool on)
{
    const uint32_t fns[4] = {kActorClass, kPawnClass, kCharClass, kCtrlPawnClass};
    if (on) {
        const opf::Pattern head = opf::ParsePattern("4C 8B DC 48 83 EC 78 48 8B 05 ?? ?? ?? ?? 48 85 C0 0F 85");
        for (int k = 0; k < 4; ++k) {
            uint8_t* const fn = game.base + fns[k];
            if (!opf::MatchesAt(fn, head)) return false;
            g_classSlot[k] = opf::RipTarget(fn + 7, 3, 7);
            memcpy(&g_classOrig[k], g_classSlot[k], 8);
            if (k < 3) {
                for (int j = 0; j <= k; ++j) g_chain[k][j + 1] = g_cls[j] + 0x30;
            } else {  // the fourth: Actor, then itself
                g_chain[k][1] = g_cls[0] + 0x30;
                g_chain[k][2] = g_cls[k] + 0x30;
            }
            const int32_t depth = k < 3 ? k + 1 : 2;
            memcpy(g_cls[k] + 0x38, &depth, 4);
            const void* const chain = g_chain[k];
            memcpy(g_cls[k] + 0x30, &chain, 8);
        }
        const void* const actor = g_cls[0];
        memcpy(g_wrongObj + 0x10, &actor, 8);
        g_wrongEntry[1] = g_wrongObj;
        g_wrongEntry[2] = reinterpret_cast<void*>(1);
        for (int k = 0; k < 4; ++k) {
            const uint64_t v = reinterpret_cast<uint64_t>(g_cls[k]);
            hooks_test::Raw(g_classSlot[k], reinterpret_cast<const uint8_t*>(&v), 8);
        }
        return true;
    }
    for (int k = 0; k < 4; ++k)
        if (g_classSlot[k]) hooks_test::Raw(g_classSlot[k], reinterpret_cast<const uint8_t*>(&g_classOrig[k]), 8);
    return true;
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    static GoneCmdInfo d[N]{};
    char line[300];
    bool found = true;
    for (int i = 0; i < NC; ++i) {
        const Want& w = kWant[i];
        const bool f = GoneCmdDiscover(game, i, &d[i]);
        const bool ok = f && d[i].handler == game.base + w.handler && d[i].site == game.base + w.site &&
                        d[i].helper == game.base + w.helper && d[i].exit == game.base + w.exit;
        snprintf(line, sizeof line, "gonecmd: %s exe+0x%X, call exe+0x%X -> exe+0x%X, exit exe+0x%X", GoneCmdSiteName(i), w.handler,
                 w.site, w.helper, w.exit);
        Check(ok, line);
        found = found && ok;
    }
    for (int i = NC; i < N; ++i) {
        const WantDet& w = kDet[i - NC];
        const bool f = GoneCmdDiscover(game, i, &d[i]);
        const bool ok = f && d[i].handler == game.base + w.handler && d[i].site == game.base + w.handler + w.merge &&
                        d[i].move == w.move && d[i].exit == d[i].site + w.move && !d[i].helper &&
                        d[i].cont == (w.cont ? game.base + w.handler + w.cont : nullptr);
        snprintf(line, sizeof line, "gonecmd: %s exe+0x%X, merge exe+0x%X, %u bytes moved", GoneCmdSiteName(i), w.handler,
                 w.handler + w.merge, static_cast<unsigned>(w.move));
        Check(ok, line);
        found = found && ok;
    }
    if (!found) return;
    // the way out from the unwind codes, byte for byte (three frames); the stub's unwind info: the codes, prolog size 0
    for (const WantEpi& e : kEpi) {
        uint8_t epi[160], uw[112];
        size_t uwLen = 0;
        const size_t n = GoneCmdTestNullExit(game.base, d[e.site].handler, d[e.site].site, epi, sizeof epi, uw, sizeof uw, &uwLen);
        const bool info = uwLen >= 4 && uw[0] == 1 && uw[1] == 0 && uw[3] == 0 && uwLen == 4 + 2 * ((uw[2] + 1u) & ~1u);
        snprintf(line, sizeof line, "gonecmd: %s: the way out from its unwind codes (%u bytes, restores, add rsp, pops, ret) and the "
                 "stub's unwind info", GoneCmdSiteName(e.site), static_cast<unsigned>(e.len));
        Check(n == e.len && memcmp(epi, e.bytes, e.len) == 0 && info, line);
    }
    {  // unwind data the guard cannot leave by: built in a fake image (a .pdata directory with one entry)
        alignas(16) static uint8_t img[0x400];
        memset(img, 0, sizeof img);
        auto* const dos = reinterpret_cast<IMAGE_DOS_HEADER*>(img);
        dos->e_lfanew = 0x40;
        auto* const nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(img + 0x40);
        IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        dir.VirtualAddress = 0x200;
        dir.Size = 2 * sizeof(RUNTIME_FUNCTION);
        auto* const rf = reinterpret_cast<RUNTIME_FUNCTION*>(img + 0x200);
        rf[0] = RUNTIME_FUNCTION{0x300, 0x340, 0x280};  // the handler
        rf[1] = RUNTIME_FUNCTION{0x340, 0x380, 0x2C0};  // its chained part
        uint8_t* const ui = img + 0x280;
        uint8_t* const ui2 = img + 0x2C0;
        // the handler's: push rbx (offset 1); sub rsp,20h (offset 5): prolog size 5
        const auto plain = [&]() {
            const uint8_t u[] = {0x01, 0x05, 0x02, 0x00, 0x05, 0x32, 0x01, 0x30};
            memcpy(ui, u, sizeof u);
        };
        uint8_t epi[160], uw[112];
        size_t uwLen = 0;
        plain();
        const bool base = GoneCmdTestNullExit(img, img + 0x300, img + 0x320, epi, sizeof epi, uw, sizeof uw, &uwLen) == 6 &&
                          memcmp(epi, "\x48\x83\xC4\x20\x5B\xC3", 6) == 0;
        const bool inProlog = GoneCmdTestNullExit(img, img + 0x300, img + 0x303, epi, sizeof epi, uw, sizeof uw, &uwLen) == 0;
        const bool otherFn = GoneCmdTestNullExit(img, img + 0x308, img + 0x320, epi, sizeof epi, uw, sizeof uw, &uwLen) == 0;
        ui[3] = 0x05;  // a frame register (rbp)
        const bool frame = GoneCmdTestNullExit(img, img + 0x300, img + 0x320, epi, sizeof epi, uw, sizeof uw, &uwLen) == 0;
        plain();
        ui[0] = 0x09;  // version 1, an exception handler
        const bool handler = GoneCmdTestNullExit(img, img + 0x300, img + 0x320, epi, sizeof epi, uw, sizeof uw, &uwLen) == 0;
        plain();
        ui[5] = 0x0A;  // a machine frame instead of the alloc
        const bool mach = GoneCmdTestNullExit(img, img + 0x300, img + 0x320, epi, sizeof epi, uw, sizeof uw, &uwLen) == 0;
        plain();
        // the chained part: save rdi at [rsp+30h] (offset 5 of its own prolog), chained to the handler's entry
        const uint8_t c[] = {0x21, 0x05, 0x02, 0x00, 0x05, 0x74, 0x06, 0x00};
        memcpy(ui2, c, sizeof c);
        memcpy(ui2 + 8, &rf[0], sizeof rf[0]);
        const bool chained = GoneCmdTestNullExit(img, img + 0x300, img + 0x360, epi, sizeof epi, uw, sizeof uw, &uwLen) == 11 &&
                             memcmp(epi, "\x48\x8B\x7C\x24\x30\x48\x83\xC4\x20\x5B\xC3", 11) == 0 && uw[2] == 4;
        const bool chainOther = GoneCmdTestNullExit(img, img + 0x340, img + 0x360, epi, sizeof epi, uw, sizeof uw, &uwLen) == 0;
        const uint8_t c2[] = {0x21, 0x05, 0x01, 0x00, 0x05, 0x12, 0x00, 0x00};  // the chained part allocates (sub rsp,10h)
        memcpy(ui2, c2, sizeof c2);
        memcpy(ui2 + 8, &rf[0], sizeof rf[0]);
        const bool chainAlloc = GoneCmdTestNullExit(img, img + 0x300, img + 0x360, epi, sizeof epi, uw, sizeof uw, &uwLen) == 0;
        Check(base && inProlog && otherFn && frame && handler && mach && chained && chainOther && chainAlloc,
              "gonecmd: the way out from fake unwind data: push + alloc; a chained entry; refused inside a prolog, for another "
              "function's entry, with a frame register, an exception handler, a machine frame or a chained part that allocates");
    }
    // a snapshot past each pattern (another mod's 14-byte jump at a call or merge reaches beyond it), compared over all of it
    constexpr size_t kSnap = 0x200;  // the door handler's last window is at +0x185
    static uint8_t handler[N][kSnap];
    for (int i = 0; i < N; ++i) memcpy(handler[i], d[i].handler, kSnap);
    const auto same = [&](int i) { return memcmp(d[i].handler, handler[i], kSnap) == 0; };
    const auto put = [&](int i) { hooks_test::Raw(d[i].handler, handler[i], kSnap); };
    const auto allSame = [&]() {
        for (int i = 0; i < N; ++i)
            if (!same(i)) return false;
        return true;
    };
    // the unwind at each detour site's merge, stock bytes (the stubs are compared with it after the install)
    static Unwound atMerge[N];
    for (int i = NC; i < N; ++i) atMerge[i] = UnwindAt(d[i].site);
    // a command whose object is gone: entry+8 = null (the object getter reads it); +0x10 = 1 (the combat-set handler's
    // entry test before its getter)
    alignas(16) static void* goneEntry[4] = {nullptr, nullptr, reinterpret_cast<void*>(1), nullptr};
    const bool known = game.timeDateStamp == kBuild;
    if (known) {  // the report's crash and the detour sites' crashes, stock bytes
        for (int i = 0; i < NC; ++i) {
            uintptr_t at = 0, read = 0;
            const bool faults = HandlerFaults(reinterpret_cast<HandlerFn>(d[i].handler), goneEntry, &at, &read);
            snprintf(line, sizeof line,
                     "gonecmd: %s, stock: a command whose object is gone crashes at exe+0x%X reading 0x%llX (got exe+0x%llX, 0x%llX)",
                     GoneCmdSiteName(i), kWant[i].faultAt, static_cast<unsigned long long>(kWant[i].faultRead),
                     static_cast<unsigned long long>(at - reinterpret_cast<uintptr_t>(game.base)), static_cast<unsigned long long>(read));
            Check(faults && at == reinterpret_cast<uintptr_t>(game.base + kWant[i].faultAt) && read == kWant[i].faultRead, line);
        }
        for (int i = NC; i < N; ++i) {
            const WantDet& w = kDet[i - NC];
            if (w.faultOff == kNotRun) continue;
            uintptr_t at = 0, read = 0;
            const bool faults = HandlerFaults(reinterpret_cast<HandlerFn>(d[i].handler), goneEntry, &at, &read);
            if (w.faultOff == kNoFault) {
                snprintf(line, sizeof line, "gonecmd: %s, stock: a null object takes the handler's own early exit", GoneCmdSiteName(i));
                Check(!faults, line);
                continue;
            }
            snprintf(line, sizeof line,
                     "gonecmd: %s, stock: a command whose object is gone crashes at exe+0x%X reading 0x%X (got exe+0x%llX, 0x%llX)",
                     GoneCmdSiteName(i), w.handler + w.faultOff, w.faultRead,
                     static_cast<unsigned long long>(at - reinterpret_cast<uintptr_t>(game.base)), static_cast<unsigned long long>(read));
            Check(faults && at == reinterpret_cast<uintptr_t>(game.base + w.handler + w.faultOff) && read == w.faultRead, line);
        }
        // the two that exit for a null object: an object of another class reaches the merge null and crashes there
        const bool fake = FakeClasses(game, true);
        Check(fake, "gonecmd: test set-up, fake classes for the wrong-class runs");
        for (int i = NC; fake && i < N; ++i) {
            const WantDet& w = kDet[i - NC];
            if (!w.wrongRead || w.wrongRead == kWrongGuardedOnly) continue;
            uintptr_t at = 0, read = 0;
            const bool faults = HandlerFaults(reinterpret_cast<HandlerFn>(d[i].handler), g_wrongEntry, &at, &read);
            snprintf(line, sizeof line,
                     "gonecmd: %s, stock: an object of another class crashes at the merge exe+0x%X reading 0x%X (got exe+0x%llX, 0x%llX)",
                     GoneCmdSiteName(i), w.handler + w.merge, w.wrongRead,
                     static_cast<unsigned long long>(at - reinterpret_cast<uintptr_t>(game.base)), static_cast<unsigned long long>(read));
            Check(faults && at == reinterpret_cast<uintptr_t>(game.base + w.handler + w.merge) && read == w.wrongRead, line);
        }
        FakeClasses(game, false);
    } else {
        printf("  (gonecmd: not build 0x%08X, the game's handlers are not run)\n", kBuild);
    }
    {  // the object getter changed: no site installs
        uint8_t* const getter = game.base + kGetter;
        const uint8_t orig[1] = {getter[0]}, changed[1] = {0x49};
        const bool setUp = orig[0] == 0x48 && WriteCode(getter, changed);
        Check(setUp, "gonecmd: test set-up, the object getter's first byte changed");
        if (setUp) {
            GoneCmdInfo x{};
            bool again = false;
            for (int i = 0; i < N; ++i) again |= GoneCmdDiscover(game, i, &x);
            const bool refused = !InstallGoneObjectCommandGuard(true);
            WriteCode(getter, orig);
            bool lines = LogContains("[gonecmd] no site guarded: GoneObjectCommandGuard not installed");
            for (int i = 0; i < N; ++i) {
                snprintf(line, sizeof line, "[gonecmd] %s: the command's object getter differs: this site not guarded", GoneCmdSiteName(i));
                lines = lines && LogContains(line);
            }
            Check(!again && refused && allSame() && NoneInstalled() && lines,
                  "gonecmd: a changed object getter: no site installed, nothing written, one log line per site");
        }
    }
    {  // GetWorld changed (its stack size): the three GetWorld sites refuse
        uint8_t* const gw = d[0].helper;
        const uint8_t orig[1] = {gw[5]}, changed[1] = {0x28};
        const bool setUp = orig[0] == 0x20 && WriteCode(gw + 5, changed);
        Check(setUp, "gonecmd: test set-up, AActor::GetWorld's bytes changed");
        if (setUp) {
            const uint64_t mask = (1ull << kGoneCmdPreload) | (1ull << kGoneCmdReleaseItems) | (1ull << kGoneCmdRemoveShader);
            const bool refused = !InstallGoneObjectCommandGuard(true, mask);
            WriteCode(gw + 5, orig);
            bool lines = true;
            for (int i = 0; i < 3; ++i) {
                snprintf(line, sizeof line, "[gonecmd] %s: the handler's call goes elsewhere: this site not guarded", GoneCmdSiteName(i));
                lines = lines && LogContains(line);
            }
            Check(refused && allSame() && NoneInstalled() && lines,
                  "gonecmd: a changed GetWorld: its three sites not installed, nothing written, one log line each");
        }
    }
    {  // the pattern's count
        GoneCmdInfo x{};
        alignas(16) static uint8_t fake[0x200];
        memset(fake, 0xCC, sizeof fake);
        memcpy(fake, d[0].handler, kWant[0].len);
        memcpy(fake + 0x100, d[0].handler, kWant[0].len);
        GameModule m{};
        m.base = fake;
        m.text = Section{fake, fake + sizeof fake};
        Check(!GoneCmdDiscover(m, kGoneCmdPreload, &x) && LogContains("[gonecmd] RequestPreloadCreatureOrNPCActor not found (2 matches"),
              "gonecmd: two copies of the pattern: not found, one log line");
        for (int i = 0; i < N; ++i) {
            GameModule g0 = game;
            g0.text.begin = d[i].handler + 1;
            g0.text.end = d[i].handler + 0x400;
            snprintf(line, sizeof line, "[gonecmd] %s not found (0 matches", GoneCmdSiteName(i));
            const bool ok = !GoneCmdDiscover(g0, i, &x) && LogContains(line);
            snprintf(line, sizeof line, "gonecmd: %s: no copy of the pattern: not found, one log line", GoneCmdSiteName(i));
            Check(ok, line);
        }
    }
    // the je after the call no longer goes to the handler's exit (its displacement + 1; the rel8/rel32 byte is wildcarded)
    for (int i = 0; i < NC; ++i) {
        uint8_t* const j = d[i].handler + kWant[i].jcc;
        uint8_t* const disp = j[0] == 0x74 ? j + 1 : j + 2;
        const uint8_t old = disp[0], bumped = static_cast<uint8_t>(old + 1);
        hooks_test::Raw(disp, &bumped, 1);
        GoneCmdInfo x{};
        const bool again = GoneCmdDiscover(game, i, &x);
        const bool refused = !InstallGoneObjectCommandGuard(true, 1ull << i);
        snprintf(line, sizeof line, "[gonecmd] %s: the check after the call does not lead to the handler's exit", GoneCmdSiteName(i));
        const bool logged = LogContains(line);
        put(i);
        snprintf(line, sizeof line, "gonecmd: %s: a check that misses the exit: not installed, one log line", GoneCmdSiteName(i));
        Check(!again && refused && logged && same(i) && NoneInstalled(), line);
    }
    {  // another mod's hook: a jump written over a call / a merge (each site alone), or a call retargeted to their code
        const void* const foreign = reinterpret_cast<const void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Sleep"));
        uint8_t* const theirs = AllocNearGame(4096);
        Check(foreign && theirs, "gonecmd: test set-up, another mod's code near the exe");
        if (foreign && theirs) {
            hooks_test::Form(1, theirs, theirs, foreign, nullptr);  // their function: FF 25 [rip+0] -> kernel32
            for (int i = 0; i < N; ++i) {
                uint8_t jump[16];
                const size_t len = hooks_test::Form(1, jump, d[i].site, foreign, nullptr);
                hooks_test::Raw(d[i].site, jump, len);
                const bool refused = !InstallGoneObjectCommandGuard(true, 1ull << i);
                const bool kept = memcmp(d[i].site, jump, len) == 0;
                put(i);
                snprintf(line, sizeof line, "[gonecmd] %s not found (0 matches", GoneCmdSiteName(i));
                const bool logged = LogContains(line);
                snprintf(line, sizeof line, "gonecmd: %s: another mod's jump over the %s: not installed, their jump left alone",
                         GoneCmdSiteName(i), i < NC ? "call" : "merge");
                Check(refused && kept && logged && NoneInstalled(), line);
            }
            for (int i = 0; i < NC; ++i) {
                uint8_t call[5] = {0xE8};
                const int32_t rel = static_cast<int32_t>(theirs - (d[i].site + 5));
                memcpy(call + 1, &rel, 4);
                const bool reach = static_cast<int64_t>(rel) == theirs - (d[i].site + 5);
                if (reach) hooks_test::Raw(d[i].site, call, sizeof call);
                const bool refused = reach && !InstallGoneObjectCommandGuard(true, 1ull << i);
                const bool kept = memcmp(d[i].site, call, sizeof call) == 0;
                put(i);
                snprintf(line, sizeof line, "[gonecmd] %s: the handler's call goes elsewhere", GoneCmdSiteName(i));
                const bool logged = LogContains(line);
                snprintf(line, sizeof line, "gonecmd: %s: the call retargeted to another mod's code: not installed, their call left alone",
                         GoneCmdSiteName(i));
                Check(refused && kept && logged && NoneInstalled(), line);
            }
            VirtualFree(theirs, 0, MEM_RELEASE);
            Check(allSame(), "gonecmd: the handlers put back after the foreign-hook cases");
        }
    }
    Check(!InstallGoneObjectCommandGuard(false) && NoneInstalled() && LogContains("[gonecmd] only installed while the game starts"),
          "gonecmd: not installed once game code runs (start-up only)");
    {  // a site that is not found does not stop the others: the first handler's pattern broken, the full install
        const uint8_t broken[1] = {0x41};
        hooks_test::Raw(d[0].handler + 0x47, broken, 1);  // `mov rbx,rax`'s REX byte after the call
        const bool partial = InstallGoneObjectCommandGuard(true);
        put(0);
        bool others = true;
        for (int i = 1; i < N; ++i) others = others && GoneCmdState(i, nullptr, nullptr);
        snprintf(line, sizeof line, "[gonecmd] GoneObjectCommandGuard: %d of %d sites guarded", N - 1, N);
        Check(partial && !GoneCmdState(kGoneCmdPreload, nullptr, nullptr) && others && same(0) && LogContains(line) &&
                  LogContains("[gonecmd] RequestPreloadCreatureOrNPCActor not found (0 matches"),
              "gonecmd: one site not found: the others install, one log line, \"N-1 of N sites\"");
    }
    Check(InstallGoneObjectCommandGuard(true), "gone-object command guard installed");
    GoneCmdInfo s[N]{};
    for (int i = 0; i < N; ++i) {
        snprintf(line, sizeof line, "GoneObjectCommandGuard (%s)", GoneCmdSiteName(i));
        if (!Installed(GoneCmdState(i, &s[i], nullptr), line)) return;
    }
    // call sites: only each call's 4 target bytes changed, to its stub; the stub's bytes
    for (int i = 0; i < NC; ++i) {
        const uint32_t from = kWant[i].site - kWant[i].handler + 1;
        bool restSame = true;
        for (uint32_t k = 0; k < kWant[i].len; ++k)
            if ((k < from || k >= from + 4) && d[i].handler[k] != handler[i][k]) restSame = false;
        const uint8_t* const site = d[i].site;
        const uint8_t* const target = site + 5 + *reinterpret_cast<const int32_t*>(site + 1);
        uint8_t want[64] = {};
        volatile uint64_t dummy = 0;
        const size_t n = GoneCmdTestBuildStub(want, s[i].stub, d[i].helper, &dummy);
        const bool stub = n == 29 && memcmp(s[i].stub, want, 10) == 0 && memcmp(s[i].stub + 20, want + 20, 9) == 0 &&
                          s[i].stub[10] == 0x48 && s[i].stub[11] == 0xB9 &&
                          s[i].stub + 10 + *reinterpret_cast<const int32_t*>(s[i].stub + 6) == d[i].helper;
        snprintf(line, sizeof line,
                 "gonecmd: %s: only the call's 4 target bytes changed, to a stub test rcx; jz; jmp helper; count; xor eax; xor ecx; ret",
                 GoneCmdSiteName(i));
        Check(site[0] == 0xE8 && target == s[i].stub && restSame && stub, line);
    }
    // detour sites: only the moved bytes changed (jmp stub + nops); the stub: register tests, the moved bytes, jmp back,
    // count, xor eax,eax, the way out; its unwind info found by the system
    for (int i = NC; i < N; ++i) {
        const WantDet& w = kDet[i - NC];
        bool restSame = true;
        for (uint32_t k = 0; k < kSnap; ++k) {
            // any site's window in the snapshot is excluded (the door handler has three; a snapshot may reach a neighbour's)
            const uint8_t* const at = d[i].handler + k;
            bool inWindow = false;
            for (int j = NC; j < N; ++j)
                if (at >= d[j].site && at < d[j].site + kDet[j - NC].move) inWindow = true;
            for (int j = 0; j < NC; ++j)
                if (at > d[j].site && at < d[j].site + 5) inWindow = true;
            if (!inWindow && d[i].handler[k] != handler[i][k]) restSame = false;
        }
        const uint8_t* const site = d[i].site;
        const uint8_t* const stub = site + 5 + *reinterpret_cast<const int32_t*>(site + 1);
        static const uint8_t nops[8][7] = {{}, {0x90}, {0x66, 0x90}, {0x0F, 0x1F, 0x00}, {0x0F, 0x1F, 0x40, 0x00},
                                                 {0x0F, 0x1F, 0x44, 0x00, 0x00}, {0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00},
                                                 {0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00}};  // the recommended multi-byte nops
        const bool patch = site[0] == 0xE9 && stub == s[i].stub && memcmp(site + 5, nops[w.move - 5], w.move - 5u) == 0;
        const size_t tests = w.reg1 == 0xFF ? 1 : 2;
        bool tested = true;
        for (size_t t = 0; t < tests; ++t) {
            const uint8_t r = t == 0 ? w.reg0 : w.reg1;
            const uint8_t* const q = stub + 9 * t;
            tested = tested && q[0] == 0x48 && q[1] == 0x85 && q[2] == (0xC0 | r << 3 | r) && q[3] == 0x0F && q[4] == 0x84;
        }
        const uint8_t* const moved = stub + 9 * tests;
        const uint8_t* const jback = moved + d[i].stubMove;
        const uint8_t* const null = jback + 13;
        // the moved bytes: the same, except a re-aimed rel32 (the same target from the stub) or a widened jcc (0F 8x rel32)
        const uint8_t* const orig = handler[i] + w.merge;
        const uint8_t* const game0 = d[i].site;  // where they ran in the game
        bool movedOk = d[i].stubMove == w.move + (d[i].relocKind == 2 ? 4 : 0);
        if (movedOk && d[i].relocKind == 0) movedOk = memcmp(moved, orig, w.move) == 0;
        if (movedOk && d[i].relocKind == 1) {
            const uint8_t ra = d[i].relocAt, re = d[i].relocEnd;
            int32_t r0, r1;
            memcpy(&r0, orig + ra, 4);
            memcpy(&r1, moved + ra, 4);
            movedOk = memcmp(moved, orig, ra) == 0 && memcmp(moved + ra + 4, orig + ra + 4, w.move - ra - 4u) == 0 &&
                      game0 + re + r0 == moved + re + r1 && r0 != r1;
        }
        if (movedOk && d[i].relocKind == 2) {
            const uint8_t ra = d[i].relocAt;
            int32_t r1;
            memcpy(&r1, moved + ra + 2, 4);
            movedOk = memcmp(moved, orig, ra) == 0 && moved[ra] == 0x0F && moved[ra + 1] == (0x80 | (orig[ra] & 0x0F)) &&
                      game0 + d[i].relocEnd + static_cast<int8_t>(orig[ra + 1]) == moved + ra + 6 + r1 &&
                      memcmp(moved + ra + 6, orig + d[i].relocEnd, w.move - d[i].relocEnd) == 0;
        }
        const bool body = movedOk && jback[0] == 0x49 && jback[1] == 0xBB &&
                          *reinterpret_cast<const uint8_t* const*>(jback + 2) == d[i].exit && jback[10] == 0x41 &&
                          jback[11] == 0xFF && jback[12] == 0xE3 && stub + 9 + *reinterpret_cast<const int32_t*>(stub + 5) == null;
        uint8_t epi[160], uw[112];
        size_t uwLen = 0;
        size_t en = GoneCmdTestNullExit(game.base, d[i].handler, d[i].site, epi, sizeof epi, uw, sizeof uw, &uwLen);
        if (en && d[i].cont) en = GoneCmdTestContinue(epi, d[i].cont);  // mov r11,handler+cont; jmp r11
        const bool out = null[0] == 0x48 && null[1] == 0xB9 && memcmp(null + 10, "\xF0\x48\xFF\x01\x31\xC0", 6) == 0 && en &&
                         memcmp(null + 16, epi, en) == 0;
        DWORD64 imageBase = 0;
        const RUNTIME_FUNCTION* const rf = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(stub), &imageBase, nullptr);
        const bool unwind = rf && reinterpret_cast<const uint8_t*>(imageBase + rf->BeginAddress) == stub &&
                            reinterpret_cast<const uint8_t*>(imageBase + rf->EndAddress) == null + 16 + en &&
                            memcmp(reinterpret_cast<const uint8_t*>(imageBase + rf->UnwindData), uw, uwLen) == 0;
        snprintf(line, sizeof line,
                 "gonecmd: %s: only the %u bytes at the merge changed (jmp stub + nops); the stub: tests, moved bytes, mov r11 + "
                 "jmp r11 back, count, the way out; its unwind info registered",
                 GoneCmdSiteName(i), static_cast<unsigned>(w.move));
        Check(restSame && patch && tested && body && out && unwind, line);
        // every instruction of the stub unwinds as the handler does at the merge (stock bytes, before the install): the
        // same caller pc, rsp and non-volatile registers; the jump back and the way out included
        const uint8_t* ips[64];
        size_t nIps = 0;
        for (size_t t2 = 0; t2 < tests; ++t2) {
            ips[nIps++] = stub + 9 * t2;
            ips[nIps++] = stub + 9 * t2 + 3;
        }
        ips[nIps++] = moved;
        if (w.split) ips[nIps++] = moved + w.split;
        ips[nIps++] = jback;
        ips[nIps++] = jback + 10;
        ips[nIps++] = null;
        ips[nIps++] = null + 10;
        ips[nIps++] = null + 14;
        if (d[i].cont) {  // the continuing jump: a body pc like the jump back
            ips[nIps++] = null + 16;
            ips[nIps++] = null + 26;
        }
        for (size_t o = 0; !d[i].cont && en && o < en && nIps < 64;) {
            ips[nIps++] = null + 16 + o;
            const size_t l = EpiInsnLen(null + 16 + o);
            o += l ? l : en;
        }
        size_t bad = nIps;
        for (size_t k = 0; k < nIps; ++k)
            if (!SameUnwind(UnwindAt(ips[k], d[i].cont ? nullptr : null + 16), atMerge[i]) && bad == nIps) bad = k;
        snprintf(line, sizeof line,
                 "gonecmd: %s: each of the stub's %zu instructions unwinds to the handler's caller as the merge does (first "
                 "differing: %lld)",
                 GoneCmdSiteName(i), nIps, bad == nIps ? -1ll : static_cast<long long>(ips[bad] - stub));
        Check(atMerge[i].ok && atMerge[i].rsp != reinterpret_cast<DWORD64>(g_stack) + 8 && bad == nIps, line);
    }
    // the call sites' stub logic through our caller, with a fake helper
    uint8_t* const code = AllocNearGame(4096);
    Check(code != nullptr, "gonecmd: test set-up, a caller and a stub with a fake helper");
    if (code) {
        alignas(16) static uint64_t regs[2];
        volatile uint64_t counter = 0;
        GoneCmdTestBuildStub(code + 0x80, code + 0x80, code + 0x100, &counter);
        // the fake helper must be reachable by rel32 from the stub: a jump at code+0x100 to FakeHelper
        hooks_test::Form(1, code + 0x100, code + 0x100, reinterpret_cast<const void*>(&FakeHelper), nullptr);
        BuildCaller(code, code + 0x80, regs);
        DWORD old;
        const bool rx = VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old) != FALSE;
        FlushInstructionCache(GetCurrentProcess(), code, 4096);
        Check(rx, "gonecmd: test set-up, the caller made executable");
        if (rx) {
            using Caller = void (*)(void* object);
            const Caller caller = reinterpret_cast<Caller>(code);
            alignas(16) static uint8_t object[0x200];
            g_helperCalls = 0;
            caller(object);
            Check(g_helperCalls == 1 && g_gotRcx == object && regs[1] == 0x5151 && counter == 0,
                  "gonecmd: the stub, object present: the helper runs with the same rcx, its answer in rax, not counted");
            regs[0] = regs[1] = 0xFFFF;
            caller(nullptr);
            Check(g_helperCalls == 1 && regs[0] == 0 && regs[1] == 0 && counter == 1,
                  "gonecmd: the stub, object gone: returns at once with rax = rcx = 0, counted once");
        }
        VirtualFree(code, 0, MEM_RELEASE);
    }
    {  // a detour stub's present path: the moved instructions run and the jump back reaches the resume point (a landing of
       // ours), not counted; a null register: counted, the way out taken (a bare ret here), the landing not reached
        uint8_t* const pc = AllocNearGame(4096);
        Check(pc != nullptr, "gonecmd: test set-up, callers, detour stubs and a landing");
        if (pc) {
            alignas(16) static uint64_t regs[2];
            static uint64_t landed = 0;
            volatile uint64_t counter = 0;
            alignas(16) static uint8_t objA[0x800], objB[0x800];
            const uint64_t vA = 0x0123456789ABCDEFull, vB = 0x0FEDCBA987654321ull;
            memcpy(objA + 0x7D8, &vA, 8);  // Weapon_Drawn_Sync's moved `mov rcx,[rbx+7D8h]`
            memcpy(objA + 0x748, &vB, 8);  // PairKnockExplosion's moved `mov rax,[rbx+748h]`
            const uint8_t bareRet[1] = {0xC3};
            const int w0 = kGoneCmdWeaponDrawn, k0 = kGoneCmdKnockExplosion;
            const size_t a = GoneCmdTestBuildDetourStub(pc + 0x100, w0, handler[w0] + kDet[w0 - NC].merge, pc + 0x300, &counter, bareRet, 1);
            const size_t b = GoneCmdTestBuildDetourStub(pc + 0x180, k0, handler[k0] + kDet[k0 - NC].merge, pc + 0x300, &counter, bareRet, 1);
            // gh67sites: a re-aimed rip-relative load (Destroy_EffectSetting_Menu_Handler's `mov rcx,[rip+x]`) run from a
            // stub elsewhere
            const int p0 = kGoneCmdEffectSettingMenu;
            const size_t c = GoneCmdTestBuildDetourStub(pc + 0x200, p0, handler[p0] + kDet[p0 - NC].merge, pc + 0x300, &counter, bareRet,
                                                        1, d[p0].site);
            int32_t disp = 0;
            memcpy(&disp, handler[p0] + kDet[p0 - NC].merge + 3, 4);
            const uint64_t* const global = reinterpret_cast<const uint64_t*>(d[p0].site + 7 + disp);
            BuildPresentCaller(pc, pc + 0x100, regs);
            BuildPresentCaller(pc + 0x40, pc + 0x180, regs);
            BuildPresentCaller(pc + 0x80, pc + 0x200, regs);
            BuildLanding(pc + 0x300, &landed);
            // gh67sitesfix: the door teleport callback's stub, its null path going on at a second landing of ours (the
            // continuing jump `mov r11,at; jmp r11` in place of the way out)
            static uint64_t landed2 = 0;
            const int dc = kGoneCmdDoorCallback;
            uint8_t contJump[16];
            const size_t cl = GoneCmdTestContinue(contJump, pc + 0x340);
            const size_t e = GoneCmdTestBuildDetourStub(pc + 0x280, dc, handler[dc] + kDet[dc - NC].merge, pc + 0x300, &counter, contJump,
                                                        cl, d[dc].site);
            BuildPresentCaller(pc + 0xC0, pc + 0x280, regs);
            BuildLanding(pc + 0x340, &landed2);
            DWORD old;
            const bool rx = a && b && c && e && VirtualProtect(pc, 4096, PAGE_EXECUTE_READ, &old) != FALSE;
            FlushInstructionCache(GetCurrentProcess(), pc, 4096);
            Check(rx, "gonecmd: test set-up, the detour test code made executable");
            if (rx) {
                using PCaller = void (*)(void* rbxValue, void* rdiValue);
                const PCaller cw = reinterpret_cast<PCaller>(pc), ck = reinterpret_cast<PCaller>(pc + 0x40);
                cw(objA, nullptr);
                const bool w1 = landed == 1 && regs[1] == vA && counter == 0;
                regs[0] = regs[1] = 0xFFFF;
                cw(nullptr, objB);
                const bool w2 = landed == 1 && counter == 1 && regs[0] == 0;
                ck(objA, objB);
                const bool k1 = landed == 2 && regs[0] == vB && counter == 1;
                ck(objA, nullptr);
                const bool k2 = landed == 2 && counter == 2;
                ck(nullptr, objB);
                const bool k3 = landed == 2 && counter == 3;
                Check(w1 && w2, "gonecmd: Weapon_Drawn_Sync's stub: object present, its moved `mov rcx,[rbx+7D8h]` runs and the jump "
                                "back lands, not counted; null: counted, the way out, no landing");
                Check(k1 && k2 && k3, "gonecmd: PairKnockExplosion's stub: both present, `mov rax,[rbx+748h]` runs and lands; rdi "
                                      "or rbx null: counted, the way out");
                const PCaller cp = reinterpret_cast<PCaller>(pc + 0x80);
                regs[1] = ~*global;
                cp(objA, nullptr);
                const bool p1 = landed == 3 && regs[1] == *global && counter == 3;
                cp(nullptr, nullptr);
                const bool p2 = landed == 3 && counter == 4;
                Check(p1 && p2, "gonecmd: Destroy_EffectSetting_Menu_Handler's stub (built away from the game): object present, the re-aimed "
                                "`mov rcx,[rip+x]` reads the game's global and lands, not counted; null: counted, the way out");
                const PCaller cd = reinterpret_cast<PCaller>(pc + 0xC0);
                cd(nullptr, objA);  // rdi present
                const bool d1 = landed == 4 && landed2 == 0 && counter == 4;
                regs[0] = 0xFFFF;
                cd(objA, nullptr);  // rdi null
                const bool d2 = landed == 4 && landed2 == 1 && counter == 5 && regs[0] == 0;
                Check(d1 && d2, "gonecmd: the door teleport callback's stub (built away from the game): rdi present, the moved "
                                "`mov rdx,rdi; mov rcx,rsi` run and the jump back lands, not counted; rdi null: counted, rax = 0, "
                                "the null path goes on at the continue point (not the way out)");
            }
            VirtualFree(pc, 0, MEM_RELEASE);
        }
    }
    if (known) {  // the installed handlers on the mapped exe: a command whose object is gone returns, no crash
        for (int i = 0; i < NC; ++i) {
            uint64_t s0 = 0, s1 = 0;
            GoneCmdState(i, nullptr, &s0);
            uintptr_t at = 0, read = 0;
            const bool faults = HandlerFaults(reinterpret_cast<HandlerFn>(d[i].handler), goneEntry, &at, &read);
            GoneCmdState(i, nullptr, &s1);
            snprintf(line, sizeof line, "gonecmd: %s, guarded: a command whose object is gone returns without a crash, counted once",
                     GoneCmdSiteName(i));
            Check(!faults && s1 == s0 + 1, line);
        }
        // detour sites: first under SEH (no crash, counted), then through the register check (every non-volatile restored)
        uint8_t* const rc = AllocNearGame(4096);
        Check(rc != nullptr, "gonecmd: test set-up, the register check");
        if (rc) {
            static const uint64_t gpr[8] = {0x1111111111111111ull, 0x2222222222222222ull, 0x3333333333333333ull,
                                            0x4444444444444444ull, 0x5555555555555555ull, 0x6666666666666666ull,
                                            0x7777777777777777ull, 0x8888888888888888ull};
            alignas(16) static uint8_t xmm[10][16];
            for (int k = 0; k < 10; ++k)
                for (int b = 0; b < 16; ++b) xmm[k][b] = static_cast<uint8_t>(0xA0 + k * 3 + b);
            BuildRegCheck(rc, gpr, &xmm[0][0]);
            DWORD old;
            const bool rx = VirtualProtect(rc, 4096, PAGE_EXECUTE_READ, &old) != FALSE;
            FlushInstructionCache(GetCurrentProcess(), rc, 4096);
            using Thunk = void (*)(void* fn, void* entry, RegOut* out);
            const Thunk thunk = reinterpret_cast<Thunk>(rc);
            for (int i = NC; rx && i < N; ++i) {
                const WantDet& w = kDet[i - NC];
                if (w.counts == kCountsNotRun) continue;
                const bool viaStub = w.counts == kCountsIfFlag ? (reinterpret_cast<uintptr_t>(goneEntry) & 0xFF) != 0 : w.counts != 0;
                uint64_t s0 = 0, s1 = 0, s2 = 0;
                GoneCmdState(i, nullptr, &s0);
                uintptr_t at = 0, read = 0;
                const bool faults = HandlerFaults(reinterpret_cast<HandlerFn>(d[i].handler), goneEntry, &at, &read);
                GoneCmdState(i, nullptr, &s1);
                bool regsOk = false;
                if (!faults) {
                    static RegOut o;
                    memset(&o, 0, sizeof o);
                    thunk(d[i].handler, goneEntry, &o);
                    GoneCmdState(i, nullptr, &s2);
                    regsOk = memcmp(o.gpr, gpr, sizeof gpr) == 0 && memcmp(o.xmm, xmm, sizeof xmm) == 0 && o.rspAfter == o.rspBefore &&
                             o.rspBefore != 0;
                }
                const uint64_t step = viaStub ? 1 : 0;
                snprintf(line, sizeof line,
                         "gonecmd: %s, guarded: the object gone, no crash, %s; rbx, rbp, rsi, rdi, r12-r15, xmm6-15 and rsp as before",
                         GoneCmdSiteName(i), viaStub ? "counted once per run" : "an exit before this site (not counted)");
                Check(!faults && s1 == s0 + step && s2 == s1 + step && regsOk, line);
                if (!w.wrongRead) continue;
                // an object of another class: through the stub's way out, counted, registers restored
                const bool fake = FakeClasses(game, true);
                uint64_t t0 = 0, t1 = 0, t2 = 0;
                GoneCmdState(i, nullptr, &t0);
                const bool wf = fake && HandlerFaults(reinterpret_cast<HandlerFn>(d[i].handler), g_wrongEntry, &at, &read);
                GoneCmdState(i, nullptr, &t1);
                bool wRegs = false;
                if (fake && !wf) {
                    static RegOut o;
                    memset(&o, 0, sizeof o);
                    thunk(d[i].handler, g_wrongEntry, &o);
                    GoneCmdState(i, nullptr, &t2);
                    wRegs = memcmp(o.gpr, gpr, sizeof gpr) == 0 && memcmp(o.xmm, xmm, sizeof xmm) == 0 && o.rspAfter == o.rspBefore;
                }
                FakeClasses(game, false);
                snprintf(line, sizeof line,
                         "gonecmd: %s, guarded: an object of another class, no crash, counted once per run, every non-volatile "
                         "and rsp as before", GoneCmdSiteName(i));
                Check(fake && !wf && t1 == t0 + 1 && t2 == t1 + 1 && wRegs, line);
            }
            VirtualFree(rc, 0, MEM_RELEASE);
        }
    }
    snprintf(line, sizeof line, "[gonecmd] GoneObjectCommandGuard: %d of %d sites guarded", N, N);
    Check(LogContains(line), "gonecmd: the install line says all sites are guarded");
    Check(InstallGoneObjectCommandGuard(true), "gonecmd: second installation finds the guard in place");
}

}  // namespace gonecmd
