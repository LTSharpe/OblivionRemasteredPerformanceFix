// ArmsAfterSwimFix self-test (worker arminertia3 2026-12-02, S-100, issue #37; review 2026-12-02 applied), included by
// selftest.cpp: the discovery on the mapped exe (the arm pitch's after-swim blend block, its four flag offsets, the settings
// offsets, the game's 1/90, the setter, the down-pose code and the down branch's jbe), the install (the block's test becomes
// the movsd it overwrote, a jmp to the blend stub and nops; the jbe's rel32 leads to the down stub; the stubs' page
// read-execute), then both stubs run on fakes through a small trampoline (rdi = a fake controller, r14 = fake settings,
// xmm1 = P, xmm2 = root, xmm6 = 1e-8, xmm12 = the abs mask, as in the game's block) with landing pads for "back" (the
// game's step), "normal" (the game's normal-pose code), "setter" (after a step: [rsp+30h] = the new root) and "down":
// on -> a step toward the normal pose from below and from above (the game's speed and order), the end within 0.25 deg of
// it or within 1e-8 of P (the game's own exit) or on an unordered compare -> normal with xmm2 = P; the down stub clears a
// set flag; off -> the game's own test and back, the down stub leaves the flag, bit for bit.
#pragma once
namespace aswim {

// the trampoline: int Run(void* pc, void* settings, double P, double root); 1 = back / down, 2 = normal ([settings+0x320] =
// xmm2), 3 = setter ([settings+0x328] = [rsp+30h])
static size_t BuildTrampoline(uint8_t* c, const uint8_t* target, uint8_t** back, uint8_t** normal, uint8_t** setter)
{
    size_t n = 0;
    auto b = [&](std::initializer_list<uint8_t> bytes) { for (uint8_t x : bytes) c[n++] = x; };
    b({0x57, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x48});                   // push rdi; push r14; sub rsp,48h
    b({0xF3, 0x0F, 0x7F, 0x34, 0x24});                               // movdqu [rsp],xmm6
    b({0xF3, 0x44, 0x0F, 0x7F, 0x64, 0x24, 0x10});                   // movdqu [rsp+10h],xmm12
    b({0x48, 0x8B, 0xF9, 0x4C, 0x8B, 0xF2});                         // mov rdi,rcx; mov r14,rdx
    b({0xF2, 0x41, 0x0F, 0x10, 0xB6, 0x00, 0x03, 0x00, 0x00});       // movsd xmm6,[r14+300h]
    b({0xF3, 0x45, 0x0F, 0x6F, 0xA6, 0x10, 0x03, 0x00, 0x00});       // movdqu xmm12,[r14+310h]
    b({0x66, 0x0F, 0x28, 0xCA, 0x66, 0x0F, 0x28, 0xD3});             // movapd xmm1,xmm2; movapd xmm2,xmm3
    b({0xE9});
    const int32_t r = static_cast<int32_t>(target - (c + n + 4));
    memcpy(c + n, &r, 4);
    n += 4;
    *back = c + n;                                                   // 7 bytes
    b({0xB8, 0x01, 0x00, 0x00, 0x00, 0xEB, 36});                     // mov eax,1; jmp common
    *normal = c + n;                                                 // 16 bytes
    b({0xB8, 0x02, 0x00, 0x00, 0x00});                               // mov eax,2
    b({0xF2, 0x41, 0x0F, 0x11, 0x96, 0x20, 0x03, 0x00, 0x00});       // movsd [r14+320h],xmm2
    b({0xEB, 20});                                                   // jmp common
    *setter = c + n;                                                 // 20 bytes
    b({0xB8, 0x03, 0x00, 0x00, 0x00});                               // mov eax,3
    b({0xF2, 0x0F, 0x10, 0x44, 0x24, 0x30});                         // movsd xmm0,[rsp+30h]
    b({0xF2, 0x41, 0x0F, 0x11, 0x86, 0x28, 0x03, 0x00, 0x00});       // movsd [r14+328h],xmm0
    b({0xF3, 0x0F, 0x6F, 0x34, 0x24});                               // common: movdqu xmm6,[rsp]
    b({0xF3, 0x44, 0x0F, 0x6F, 0x64, 0x24, 0x10});                   // movdqu xmm12,[rsp+10h]
    b({0x48, 0x83, 0xC4, 0x48, 0x41, 0x5E, 0x5F, 0xC3});             // add rsp,48h; pop r14; pop rdi; ret
    return n;
}

static void Run(const GameModule& game)
{
    ArmsAfterSwimInfo d{};
    const bool found = ArmsAfterSwimDiscover(game, &d);
    Check(found && d.matches == 1, "ArmsAfterSwimFix: the arm pitch's after-swim blend and its down branch found once on the mapped exe");
    Check(d.flagOff == 0x9F4 && d.upOff == 0x288 && d.speedOff == 0x294 && d.rotOff == 0x158,
          "ArmsAfterSwimFix: flag +0x9F4, ArmsVisibilityUpward +0x288, ArmsSpeedAfterLookUpInSwim +0x294, root rotation +0x158");
    Check(d.kValue == 1.0 / 90.0, "ArmsAfterSwimFix: the game's normal-pose constant is 1/90");
    Check(d.downJbe && d.downJbe[0] == 0x0F && d.downJbe[1] == 0x86 && d.downPose == d.block + 0xE5 && d.setter && d.setter < d.block,
          "ArmsAfterSwimFix: the down branch's jbe leads to the down pose (+0xE5); the setter lies before the block");
    if (game.timeDateStamp == 0xF19077A4u)
        Check(d.block - game.base == 0x488F3FD && d.getRoot - game.base == 0x482D930 && d.downJbe - game.base == 0x488F2F8 &&
                  d.setter - game.base == 0x488F3AA,
              "ArmsAfterSwimFix: block exe+0x488F3FD, root getter exe+0x482D930, down jbe exe+0x488F2F8, setter exe+0x488F3AA "
              "(build 19115871)");
    if (!found) return;
    uint8_t movsd[5];
    memcpy(movsd, d.site + 4, 5);
    if (!Installed(InstallArmsAfterSwimFix(true), "ArmsAfterSwimFix (installs on the mapped exe)")) return;
    uint8_t* site = nullptr;
    uint8_t* stub = nullptr;
    uint8_t* jbe = nullptr;
    Check(ArmsAfterSwimInstalledInfo(&site, &stub, &jbe) && site == d.site && jbe == d.downJbe, "ArmsAfterSwimFix: installed at the found sites");
    Check(memcmp(site, movsd, 5) == 0 && site[5] == 0xE9 && RipTarget(site + 5, 1, 5) == stub,
          "ArmsAfterSwimFix: the blend's test keeps its movsd, then jumps to the blend stub");
    Check(jbe[0] == 0x0F && jbe[1] == 0x86 && RipTarget(jbe, 2, 6) == stub + 0x100 && RipTarget(stub + 0x100 + 33, 1, 5) == d.downPose,
          "ArmsAfterSwimFix: the down branch's jbe goes to the down stub, which goes on to the down pose");
    MEMORY_BASIC_INFORMATION mi{};
    Check(VirtualQuery(stub, &mi, sizeof mi) && mi.Protect == PAGE_EXECUTE_READ, "ArmsAfterSwimFix: the stubs' page is read-execute");
    Check(RipTarget(stub + 138, 1, 5) == d.setter && RipTarget(stub + 155, 1, 5) == d.normal && RipTarget(stub + 181, 1, 5) == d.back,
          "ArmsAfterSwimFix: the blend stub goes on to the setter, the normal pose (+0x85) or the game's step (+0x43)");
    Check(InstallArmsAfterSwimFix(true), "ArmsAfterSwimFix: a second install finds it in place");

    // ---- the stubs on fakes ----
    uint8_t* const buf = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x2000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!buf) {
        Check(false, "ArmsAfterSwimFix: test buffer");
        return;
    }
    uint8_t* const tstub = buf + 0x400;
    uint8_t* const tdown = buf + 0x600;
    uint8_t* const data = buf + 0x1000;
    memset(buf, 0xCC, 0x1000);
    memset(data, 0, 0x100);
    const double k = 1.0 / 90.0, tol = 0.25;
    memcpy(data + 8, &k, 8);
    memcpy(data + 32, &tol, 8);
    uint8_t *back = nullptr, *normal = nullptr, *setter = nullptr, *back2 = nullptr, *normal2 = nullptr, *setter2 = nullptr;
    BuildTrampoline(buf, tstub, &back, &normal, &setter);
    BuildTrampoline(buf + 0x200, tdown, &back2, &normal2, &setter2);
    Check(ArmsAfterSwimBuildStub(tstub, data, back, normal, setter, 0x9F4, 0x288, 0x294) == 186, "ArmsAfterSwimFix: the blend stub is 186 bytes");
    Check(ArmsAfterSwimBuildDownStub(tdown, data, back2, 0x9F4) == 38, "ArmsAfterSwimFix: the down stub is 38 bytes");
    FlushInstructionCache(GetCurrentProcess(), buf, 0x2000);
    using RunFn = int (*)(void* pc, void* settings, double p, double root);
    const RunFn run = reinterpret_cast<RunFn>(buf);
    const RunFn runDown = reinterpret_cast<RunFn>(buf + 0x200);
    alignas(16) static uint8_t pc[0x1000], settings[0x400];
    memset(pc, 0, sizeof pc);
    memset(settings, 0, sizeof settings);
    const float up = 79.0f, speed = 0.11f;
    const double eps = 1e-8;
    const uint64_t mask[2] = {0x7FFFFFFFFFFFFFFFull, 0x7FFFFFFFFFFFFFFFull};
    memcpy(settings + 0x288, &up, 4);
    memcpy(settings + 0x294, &speed, 4);
    memcpy(settings + 0x300, &eps, 8);
    memcpy(settings + 0x310, mask, 16);
    auto u64 = [&](size_t off) { uint64_t v; memcpy(&v, data + off, 8); return v; };
    auto dbl = [&](size_t off) { double v; memcpy(&v, settings + off, 8); return v; };
    const double sp = static_cast<double>(speed);
    const double t25 = static_cast<double>(up) * (25.0 * k), t10 = static_cast<double>(up) * (10.0 * k);  // 21.94, 8.78

    data[0] = 1;  // on
    pc[0x9F4] = 0;
    Check(run(pc, settings, 25.0, 0.0) == 3 && dbl(0x328) == (t25 - 0.0) * sp + 0.0 && pc[0x9F4] == 1 && u64(24) == 1,
          "ArmsAfterSwimFix on: arms below the normal pose -> one step toward it (the game's speed and order), flag kept");
    Check(run(pc, settings, 10.0, 15.0) == 3 && dbl(0x328) == (t10 - 15.0) * sp + 15.0 && dbl(0x328) < 15.0 && dbl(0x328) > t10,
          "ArmsAfterSwimFix on: arms above the normal pose (view dropped) -> one step down toward it, no jump");
    Check(run(pc, settings, 25.0, t25 - 0.3) == 3, "ArmsAfterSwimFix on: 0.3 deg from the normal pose -> still a step");
    memset(settings + 0x320, 0, 8);
    Check(run(pc, settings, 25.0, t25 + 0.2) == 2 && dbl(0x320) == 25.0 && u64(16) == 1,
          "ArmsAfterSwimFix on: within 0.25 deg of the normal pose -> the game's normal-pose code with xmm2 = P");
    Check(run(pc, settings, 25.0, 25.0) == 2, "ArmsAfterSwimFix on: the game's own exit (|P - root| <= 1e-8) kept -> normal pose");
    Check(run(pc, settings, 25.0, std::numeric_limits<double>::quiet_NaN()) == 2,
          "ArmsAfterSwimFix on: an unordered compare -> the game's normal-pose code");
    pc[0x9F4] = 1;
    Check(runDown(pc, settings, -10.0, 0.0) == 1 && pc[0x9F4] == 0 && u64(40) == 1,
          "ArmsAfterSwimFix on: looking down clears a set flag, then the game's down pose");
    Check(runDown(pc, settings, -10.0, 0.0) == 1 && pc[0x9F4] == 0 && u64(40) == 1, "ArmsAfterSwimFix on: a clear flag is left (not counted)");

    data[0] = 0;  // off: the game's test and down path
    pc[0x9F4] = 0;
    const uint64_t e0 = u64(16), f0 = u64(24), d0 = u64(40);
    Check(run(pc, settings, 25.0, 21.6) == 1 && pc[0x9F4] == 1, "ArmsAfterSwimFix off: |P - root| > 1e-8 -> flag 1, the game's step");
    Check(run(pc, settings, 25.0, 25.0) == 1 && pc[0x9F4] == 0, "ArmsAfterSwimFix off: P == root -> flag 0, the game's step");
    Check(run(pc, settings, 25.0, 25.0 + 1e-9) == 1 && pc[0x9F4] == 0, "ArmsAfterSwimFix off: within 1e-8 -> flag 0");
    pc[0x9F4] = 1;
    Check(runDown(pc, settings, -10.0, 0.0) == 1 && pc[0x9F4] == 1, "ArmsAfterSwimFix off: looking down leaves the flag (the game)");
    Check(u64(16) == e0 && u64(24) == f0 && u64(40) == d0, "ArmsAfterSwimFix off: nothing counted");
    VirtualFree(buf, 0, MEM_RELEASE);
}

}  // namespace aswim
