// SceneClockCarry self-test (worker sceneclock 2026-12-07, S-116, GitHub #66), included by selftest.cpp: the discovery on
// the mapped exe (the old engine's two scene-clock adds naming one .data global, which is exactly the float the TES block
// saves and loads), fail closed on a changed byte, not installed late, the install (each site = call stub + nops; the stub's
// page read-execute; it loads and stores the clock and returns), then the stub runs on a test clock through a small
// trampoline that calls it (xmm8 = dt as in the game's world update; xmm1 is returned whole): below 2^17 s, NaN and off
// the game's add bit for bit; from 2^17 s the clock follows a double sum (equal to the same sum done in C++), is taken again
// from the game's value when someone else wrote it, and the 2^18..2^19 s band no longer runs fast.
#pragma once
namespace sceneclock {

// float Run(float out[4], float dt): xmm8 = dt, call stub; then out = xmm1 (all four lanes), return xmm1
static size_t BuildTrampoline(uint8_t* c, const uint8_t* stub)
{
    size_t n = 0;
    auto b = [&](std::initializer_list<uint8_t> bytes) { for (uint8_t x : bytes) c[n++] = x; };
    b({0x48, 0x83, 0xEC, 0x28});                    // sub rsp,28h
    b({0xF3, 0x44, 0x0F, 0x7F, 0x04, 0x24});        // movdqu [rsp],xmm8
    b({0x48, 0x89, 0x4C, 0x24, 0x18});              // mov [rsp+18h],rcx
    b({0xF3, 0x44, 0x0F, 0x10, 0xC1});              // movss xmm8,xmm1
    b({0x0F, 0x28, 0xCF});                          // movaps xmm1,xmm7 (garbage in xmm1's lanes: the stub must not keep it)
    b({0xE8});
    const int32_t r = static_cast<int32_t>(stub - (c + n + 4));
    memcpy(c + n, &r, 4);
    n += 4;
    b({0x48, 0x8B, 0x4C, 0x24, 0x18});              // mov rcx,[rsp+18h]
    b({0xF3, 0x0F, 0x7F, 0x09});                    // movdqu [rcx],xmm1
    b({0x0F, 0x28, 0xC1});                          // movaps xmm0,xmm1
    b({0xF3, 0x44, 0x0F, 0x6F, 0x04, 0x24});        // movdqu xmm8,[rsp]
    b({0x48, 0x83, 0xC4, 0x28, 0xC3});              // add rsp,28h; ret
    return n;
}

// A second trampoline for register preservation (review sceneclockrev nit 5): every general register but rsp and every xmm
// register is loaded with a marker, the stub is called, and everything is stored again (the x87/xmm image by fxsave). The stub
// may change xmm1 (its result) and the flags only. ctx: u64 gpr[16] at +0 (index = register number; 4 = rsp unused), the
// fxsave image to load at +256 (xmm0..15 at +160), the image stored at +768. void Run2(Ctx*), rcx = ctx (16-aligned).
struct alignas(16) RegCtx {
    uint64_t gpr[16];
    uint8_t pad[128];
    uint8_t imgIn[512];
    uint8_t imgOut[512];
};
static_assert(offsetof(RegCtx, imgIn) == 256 && offsetof(RegCtx, imgOut) == 768);

static size_t BuildRegTrampoline(uint8_t* c, const uint8_t* stub)
{
    size_t n = 0;
    auto b = [&](std::initializer_list<uint8_t> bytes) { for (uint8_t x : bytes) c[n++] = x; };
    static const int kRegs[] = {1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};  // rcx rdx rbx rbp rsi rdi r8..r15
    b({0x53, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57});          // push rbx rbp rsi rdi r12..r15
    b({0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00});                                        // sub rsp,218h (rsp 16-aligned)
    b({0x48, 0x89, 0x8C, 0x24, 0x00, 0x02, 0x00, 0x00});                                  // mov [rsp+512],rcx   (ctx)
    b({0x0F, 0xAE, 0x04, 0x24});                                                          // fxsave [rsp]        (the caller's)
    b({0x48, 0x89, 0xC8});                                                                // mov rax,rcx
    b({0x0F, 0xAE, 0x88, 0x00, 0x01, 0x00, 0x00});                                        // fxrstor [rax+256]   (markers)
    for (int r : kRegs) b({static_cast<uint8_t>(0x48 | (r >= 8 ? 4 : 0)), 0x8B, static_cast<uint8_t>(0x40 | ((r & 7) << 3)),
                           static_cast<uint8_t>(r * 8)});                                 // mov reg,[rax+r*8]
    b({0x48, 0x8B, 0x00});                                                                // mov rax,[rax]
    b({0xE8});
    const int32_t rel = static_cast<int32_t>(stub - (c + n + 4));
    memcpy(c + n, &rel, 4);
    n += 4;
    b({0x48, 0x87, 0x84, 0x24, 0x00, 0x02, 0x00, 0x00});                                  // xchg rax,[rsp+512]  (rax = ctx)
    for (int r : kRegs) b({static_cast<uint8_t>(0x48 | (r >= 8 ? 4 : 0)), 0x89, static_cast<uint8_t>(0x40 | ((r & 7) << 3)),
                           static_cast<uint8_t>(r * 8)});                                 // mov [rax+r*8],reg
    b({0x48, 0x8B, 0x8C, 0x24, 0x00, 0x02, 0x00, 0x00});                                  // mov rcx,[rsp+512]   (the stub's rax)
    b({0x48, 0x89, 0x08});                                                                // mov [rax],rcx
    b({0x0F, 0xAE, 0x80, 0x00, 0x03, 0x00, 0x00});                                        // fxsave [rax+768]
    b({0x0F, 0xAE, 0x0C, 0x24});                                                          // fxrstor [rsp]
    b({0x48, 0x81, 0xC4, 0x18, 0x02, 0x00, 0x00});                                        // add rsp,218h
    b({0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0x5B, 0xC3});   // pop r15..r12 rdi rsi rbp rbx; ret
    return n;
}

static uint32_t Bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

static void Run(const GameModule& game)
{
    SceneClockCarryInfo d{};
    const bool found = SceneClockCarryDiscover(game, &d);
    Check(found && d.siteMatches == 2 && d.saveLoadMatches == 2,
          "SceneClockCarry: the old engine's two scene-clock adds found, one global, exactly its TES save write and load read");
    if (game.timeDateStamp == 0xF19077A4u)
        Check(found && d.sites[0] - game.base == 0x66B1D98 && d.sites[1] - game.base == 0x66B1DE4 &&
                  reinterpret_cast<uint8_t*>(d.t) - game.base == 0x9480A44 && d.saveLoad[0] - game.base == 0x66AD694 &&
                  d.saveLoad[1] - game.base == 0x66B009D,
              "SceneClockCarry: adds exe+0x66B1D98 / exe+0x66B1DE4, clock exe+0x9480A44, load read exe+0x66AD694, save write "
              "exe+0x66B009D (build 19115871)");
    if (!found) return;

    // ---- fail closed: the second site's add names another register (addss xmm1,xmm8 -> xmm9) ----
    uint8_t before0[21], before1[21];
    memcpy(before0, d.sites[0], 21);
    memcpy(before1, d.sites[1], 21);
    {
        uint8_t* const b = d.sites[1] + 12;
        const uint8_t orig[1] = {b[0]}, changed[1] = {static_cast<uint8_t>(b[0] + 1)};
        const bool setUp = orig[0] == 0xC8 && WriteCode(b, changed);
        Check(setUp, "SceneClockCarry: test set-up, one byte of the second add changed");
        if (setUp) {
            SceneClockCarryInfo x{};
            const bool f2 = SceneClockCarryDiscover(game, &x);
            const bool refused = !InstallSceneClockCarry(true);
            WriteCode(b, orig);
            uint8_t* sites[2];
            uint8_t* stub;
            float* t;
            void* data;
            Check(!f2 && x.siteMatches == 1 && refused && memcmp(d.sites[0], before0, 21) == 0 && memcmp(d.sites[1], before1, 21) == 0 &&
                      !SceneClockCarryInstalledInfo(sites, &stub, &t, &data) &&
                      LogContains("[sceneclock] the old engine's scene clock not found as expected (1 add sites"),
                  "SceneClockCarry: a changed byte: not installed, nothing written, one log line");
        }
    }
    Check(!InstallSceneClockCarry(false) && LogContains("[sceneclock] only installed while the game starts"),
          "SceneClockCarry: not installed once game code runs");

    // ---- install ----
    if (!Installed(InstallSceneClockCarry(true), "SceneClockCarry (installs on the mapped exe)")) return;
    uint8_t* sites[2] = {};
    uint8_t* stub = nullptr;
    float* t = nullptr;
    void* dataPtr = nullptr;
    Check(SceneClockCarryInstalledInfo(sites, &stub, &t, &dataPtr) && sites[0] == d.sites[0] && sites[1] == d.sites[1] && t == d.t,
          "SceneClockCarry: installed at the found sites");
    bool jumps = stub != nullptr;
    static const uint8_t kNops[16] = {0x66, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00};
    static const uint8_t kAdd[5] = {0xF3, 0x41, 0x0F, 0x58, 0xC8};
    for (int i = 0; i < 2 && jumps; ++i)
        jumps = sites[i][0] == 0xE8 && RipTarget(sites[i], 1, 5) == stub && memcmp(sites[i] + 5, kNops, 16) == 0;
    jumps = jumps && RipTarget(stub, 4, 8) == reinterpret_cast<uint8_t*>(t) && RipTarget(stub + 93, 4, 8) == reinterpret_cast<uint8_t*>(t) &&
            RipTarget(stub + 122, 4, 8) == reinterpret_cast<uint8_t*>(t) && stub[116] == 0xC3 && stub[130] == 0xC3 &&
            memcmp(stub + 117, kAdd, 5) == 0;
    Check(jumps, "SceneClockCarry: each add site calls the one stub (then nops); the stub loads and stores the clock, the game's add "
                 "on its stock path, and returns (a leaf)");
    MEMORY_BASIC_INFORMATION mi{};
    Check(VirtualQuery(stub, &mi, sizeof mi) && mi.Protect == PAGE_EXECUTE_READ, "SceneClockCarry: the stub's page is read-execute");
    Check(static_cast<uint8_t*>(dataPtr)[0] == 0, "SceneClockCarry: installed off (the key switches it)");
    Check(InstallSceneClockCarry(true), "SceneClockCarry: a second install finds it in place");

    // ---- the stub on a test clock ----
    uint8_t* const buf = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x2000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!buf) {
        Check(false, "SceneClockCarry: test buffer");
        return;
    }
    memset(buf, 0xCC, 0x1000);
    memset(buf + 0x1000, 0, 0x100);
    uint8_t* const data = buf + 0x1000;
    float* const T = reinterpret_cast<float*>(buf + 0x1080);
    const float from = 131072.0f;
    memcpy(data + 20, &from, 4);
    BuildTrampoline(buf, buf + 0x200);
    Check(SceneClockCarryBuildStub(buf + 0x200, data, T) == 131, "SceneClockCarry: the stub is 131 bytes");
    FlushInstructionCache(GetCurrentProcess(), buf, 0x2000);
    using RunFn = float (*)(float* out, float dt);
    const RunFn run = reinterpret_cast<RunFn>(buf);
    alignas(16) float out[4];
    auto u64 = [&](size_t off) { uint64_t v; memcpy(&v, data + off, 8); return v; };
    auto lanesClear = [&] { return Bits(out[1]) == 0 && Bits(out[2]) == 0 && Bits(out[3]) == 0; };

    // below 2^17 s, NaN, negative: the game's add, bit for bit, on and off
    const float ts[] = {0.0f, 165.3f, 1000.0f, 36000.5f, 131071.99f, -600000.0f, std::numeric_limits<float>::quiet_NaN(),
                        -std::numeric_limits<float>::infinity()};
    const float dts[] = {0.0f, 0.001f, 0.015f, 0.016f, 0.031f, 0.166f};
    bool same = true;
    for (int on = 0; on < 2; ++on) {
        data[0] = static_cast<uint8_t>(on);
        for (float t0 : ts)
            for (float dt : dts) {
                *T = t0;
                const volatile float a = t0, b = dt;
                const float want = a + b;
                const float r = run(out, dt);
                same = same && Bits(r) == Bits(want) && Bits(*T) == Bits(want) && Bits(out[0]) == Bits(want) && lanesClear();
            }
    }
    Check(same && u64(24) == 0 && u64(32) == 0,
          "SceneClockCarry: below 2^17 s (and NaN, negative) the game's add bit for bit, on and off; nothing counted");

    // off at the #66 save's clock: the game's add (the clock stands still at 16 ms frames)
    data[0] = 0;
    *T = 525492.625f;
    bool frozen = true;
    for (int i = 0; i < 100; ++i) frozen = frozen && run(out, 0.016f) == 525492.625f;
    Check(frozen && *T == 525492.625f && u64(24) == 0, "SceneClockCarry off: at 525,492.625 s the game's add loses every 16 ms frame");

    // on: the clock follows the double sum
    data[0] = 1;
    double ref = 525492.625;
    bool follows = true;
    for (int i = 0; i < 1000; ++i) {
        const float dt = (i % 3) ? 0.016f : 0.015f;
        ref += static_cast<double>(dt);
        const float r = run(out, dt);
        follows = follows && Bits(r) == Bits(static_cast<float>(ref)) && Bits(*T) == Bits(r) && lanesClear();
    }
    Check(follows && *T > 525508.0f && *T < 525509.0f && u64(24) == 1000 && u64(32) == 1,
          "SceneClockCarry on: from 525,492.625 s, 1000 frames of 15/16 ms advance the clock by their sum (15.67 s; float of the "
          "double sum each frame), taken from the game's value once");

    // someone else writes the clock (a load): taken again from the game's value
    *T = 300000.0f;
    ref = 300000.0;
    bool again = true;
    for (int i = 0; i < 500; ++i) {
        const float dt = (i & 1) ? 0.016f : 0.015f;
        ref += static_cast<double>(dt);
        again = again && Bits(run(out, dt)) == Bits(static_cast<float>(ref));
    }
    Check(again && u64(32) == 2 && *T > 300007.70f && *T < 300007.80f,
          "SceneClockCarry on: a clock written by the game (a load) is taken from its value; in the 2^18 s band 500 frames of "
          "15/16 ms advance it 7.75 s (the game's add: 1.25 x)");

    // across 2^17 s: the game's add below, the carry from the first frame at or above it
    *T = 131071.9921875f;  // 2^17 - one float step
    const volatile float lastBelow = 131071.9921875f, step = 0.016f;
    const float wantBelow = lastBelow + step;
    const uint64_t r0 = u64(32), c0 = u64(24);
    const float below = run(out, 0.016f);
    const bool stockThere = Bits(below) == Bits(wantBelow) && u64(32) == r0 && u64(24) == c0 && below >= 131072.0f;
    const float above = run(out, 0.016f);
    Check(stockThere && u64(32) == r0 + 1 && u64(24) == c0 + 1 &&
              Bits(above) == Bits(static_cast<float>(static_cast<double>(below) + static_cast<double>(0.016f))),
          "SceneClockCarry on: crossing 2^17 s, the game's add below and the carry from the first frame at or above it");

    // off again: the game's add; on again: taken from the game's value
    data[0] = 0;
    *T = 525492.625f;
    run(out, 0.016f);
    const bool offAgain = *T == 525492.625f;
    data[0] = 1;
    const uint64_t r1 = u64(32);
    run(out, 0.016f);
    Check(offAgain && u64(32) == r1 + 1 && Bits(*T) == Bits(static_cast<float>(525492.625 + static_cast<double>(0.016f))),
          "SceneClockCarry: switched off live the game's add; on again it starts from the game's value");

    // ---- review additions (sceneclockrev nit 5): registers, +inf, odd dt above 2^17, an outside write equal to last ----
    // (a) the stub touches xmm1 and the flags only: every other register and xmm lane comes back as the marker
    {
        constexpr uint64_t kMark = 0x1122334455667788ull;
        uint8_t* const rt = buf + 0x600;  // trampoline (the stub is at +0x200, the clock data at +0x1000)
        BuildRegTrampoline(rt, buf + 0x200);
        FlushInstructionCache(GetCurrentProcess(), buf, 0x2000);
        using Run2Fn = void (*)(RegCtx*);
        const Run2Fn run2 = reinterpret_cast<Run2Fn>(rt);
        static RegCtx ctxStore;  // alignas(16)
        RegCtx* const ctx = &ctxStore;
        bool regsKept = true, xmmKept = true, resultOk = true;
        struct Case { bool on; float t; float dt; };
        const Case cases[] = {{true, 1000.0f, 0.016f},        // the game's add (below 2^17)
                              {true, 600000.0f, 0.016f},      // carry, with a resync from the game's value
                              {true, 600000.0f, 0.016f},      // carry again (T was written by the stub: no resync, second pass)
                              {false, 525492.625f, 0.016f}};  // off
        for (const Case& cs : cases) {
            data[0] = cs.on ? 1 : 0;
            if (&cs != &cases[2]) *T = cs.t;  // case 2 keeps the value the stub wrote last
            const float tBefore = *T;
            memset(ctx, 0, sizeof *ctx);
            for (int r = 0; r < 16; ++r) ctx->gpr[r] = kMark + static_cast<uint64_t>(r) * 0x0101010101010101ull;
            uint16_t fcw = 0x037F;
            uint32_t mxcsr = 0x1F80;
            memcpy(ctx->imgIn, &fcw, 2);
            memcpy(ctx->imgIn + 24, &mxcsr, 4);
            for (int x = 0; x < 16; ++x)
                for (int k = 0; k < 16; ++k) ctx->imgIn[160 + x * 16 + k] = static_cast<uint8_t>(0xA0 + x * 3 + k);
            const float dt = cs.dt;
            memcpy(ctx->imgIn + 160 + 8 * 16, &dt, 4);  // xmm8 = dt (lane 0), the rest of its marker kept
            uint8_t marks[16][16];
            memcpy(marks, ctx->imgIn + 160, sizeof marks);
            const uint64_t in[16] = {ctx->gpr[0],  ctx->gpr[1],  ctx->gpr[2],  ctx->gpr[3],  ctx->gpr[4],  ctx->gpr[5],
                                     ctx->gpr[6],  ctx->gpr[7],  ctx->gpr[8],  ctx->gpr[9],  ctx->gpr[10], ctx->gpr[11],
                                     ctx->gpr[12], ctx->gpr[13], ctx->gpr[14], ctx->gpr[15]};
            run2(ctx);
            for (int r = 0; r < 16; ++r)
                if (r != 4 && ctx->gpr[r] != in[r]) regsKept = false;
            for (int x = 0; x < 16; ++x)
                if (x != 1 && memcmp(ctx->imgOut + 160 + x * 16, marks[x], 16) != 0) xmmKept = false;
            float x1[4];
            memcpy(x1, ctx->imgOut + 160 + 16, 16);  // xmm1: [new T, 0, 0, 0]
            resultOk = resultOk && Bits(x1[0]) == Bits(*T) && Bits(x1[1]) == 0 && Bits(x1[2]) == 0 && Bits(x1[3]) == 0;
            if (cs.on && tBefore < 131072.0f) resultOk = resultOk && Bits(*T) == Bits(tBefore + dt);
            if (!cs.on) resultOk = resultOk && Bits(*T) == Bits(tBefore);  // 525,492.625 + 0.016 rounds away
        }
        Check(regsKept, "SceneClockCarry: every general register (rax..r15 but rsp) is preserved across the stub, on its stock, carry "
                        "and off paths");
        Check(xmmKept && resultOk, "SceneClockCarry: every xmm register but xmm1 (xmm0, xmm2..xmm15, all lanes, xmm8 = dt included) is "
                                   "preserved; xmm1 = [new T, 0, 0, 0] as the game's load leaves it");
    }

    // (b) +inf T, and dt = 0 / negative / NaN above 2^17 (fresh clock values, each one a resync)
    {
        data[0] = 1;
        *T = std::numeric_limits<float>::infinity();
        const float rInf = run(out, 0.016f);
        data[0] = 0;
        *T = std::numeric_limits<float>::infinity();
        const float rInfOff = run(out, 0.016f);
        Check(Bits(rInf) == Bits(std::numeric_limits<float>::infinity()) && Bits(rInfOff) == Bits(rInf) && Bits(*T) == Bits(rInf),
              "SceneClockCarry: T = +inf stays +inf, on and off alike");

        data[0] = 1;
        const float vals[] = {400000.0f, 410000.0f, 420000.0f};
        const float zero = run((*T = vals[0], out), 0.0f);
        Check(Bits(zero) == Bits(vals[0]) && lanesClear(), "SceneClockCarry: dt = 0 above 2^17 leaves the clock where it is (a pause or load frame)");
        const float neg = run((*T = vals[1], out), -0.016f);
        Check(Bits(neg) == Bits(static_cast<float>(static_cast<double>(vals[1]) + static_cast<double>(-0.016f))) && neg < vals[1],
              "SceneClockCarry: a negative dt above 2^17 moves the clock back by the double sum");
        const float nanr = run((*T = vals[2], out), std::numeric_limits<float>::quiet_NaN());
        const float next = run(out, 0.016f);  // T is NaN now: the game's own add (NaN stays NaN, as in the game)
        Check(std::isnan(nanr) && std::isnan(*T) && std::isnan(next) && lanesClear(),
              "SceneClockCarry: dt = NaN gives NaN, and the NaN clock stays NaN on the game's own add afterwards");
    }

    // (c) an outside write that equals the value the stub wrote last is not noticed (no resync); the carry's double is within half
    // a float step of it, so the next result is the double sum
    {
        data[0] = 1;
        *T = 450001.0f;
        run(out, 0.016f);  // resync + carry: D = 450001.016
        double dNow;
        memcpy(&dNow, data + 8, 8);
        const float written = *T;
        *T = written;  // "the game writes the same float"
        const uint64_t rs = u64(32);
        const float nxt = run(out, 0.016f);
        double dAfter;
        memcpy(&dAfter, data + 8, 8);
        Check(u64(32) == rs && dAfter == dNow + static_cast<double>(0.016f) && Bits(nxt) == Bits(static_cast<float>(dAfter)) &&
                  std::fabs(dNow - static_cast<double>(written)) <= 0.0156251,
              "SceneClockCarry: an outside write equal to the last written value is not a resync; the double stays within half a float "
              "step (1/64 s at this size) of it, and the next frame continues the double sum");
    }
    VirtualFree(buf, 0, MEM_RELEASE);
}

}  // namespace sceneclock
