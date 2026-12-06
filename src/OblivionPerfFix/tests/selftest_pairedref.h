// PairedRefLoadedGuard self-test (issue #65, S-096), included by selftest.cpp. Ten sites (build 19115871): the replies
// ReverseAltarRefLoadedState, NotifyPrePlacedActorLoadedOnAltar, ReverseDoorTeleportation and the pairing actions
// PlaySpecialIdle, RequestDockingToDockActor (two entries), RequestUndockingFromDockActor, SetKnockState_GetUp / _KnockedOut /
// _Normal. Discovery of each on the mapped exe; on a fake module (the first handler's head copied, its scope name and getter
// placed in the fake): found, and not found with 0 or 2 copies of the pattern or a wrong scope name; fail closed on a
// changed getter (every site), no copy of a pattern, a check that no longer goes to the handler's exit, a foreign jump over
// a site and the first site's getter call retargeted to another mod's code (that site not installed, their bytes left
// alone, one log line each, the other sites still install, "N of M sites"); the install (only the patched bytes change);
// the getter stubs run directly (reference present: returned as the game's getter does; released: our scratch / stand-in
// block, counted); the stand-in zero where the handlers read it; the detour stubs' bytes and unwind info (registered, the
// handler's codes, a virtual unwind through the door stub reaches the handler's return address); the detour stub run
// through a small harness (present: back with rax = the reference and rcx = the entry; released: to the exit, counted).
#pragma once
namespace pairedref {

// a fake module: text = [0, 0x200) with the handler's head at 0 (and optionally a second copy at 0x80), the getter at
// 0x100; rdata = [0x200, 0x400) with the scope name at 0x200
alignas(16) static uint8_t g_fake[0x400];
static opf::GameModule FakeModule(const uint8_t* handler, const char* scope, bool twice)
{
    using namespace opf;
    memset(g_fake, 0xCC, sizeof g_fake);
    memcpy(g_fake, handler, 0x40);  // the 49-byte pattern and a little more
    const int32_t lea = static_cast<int32_t>(0x200 - 0x17), call = static_cast<int32_t>(0x100 - 0x2A);
    memcpy(g_fake + 0x13, &lea, 4);
    memcpy(g_fake + 0x26, &call, 4);
    static const uint8_t getter[] = {0x48, 0x8B, 0x01, 0xC3};
    memcpy(g_fake + 0x100, getter, sizeof getter);
    memset(g_fake + 0x200, 0, 0x200);
    memcpy(g_fake + 0x200, scope, strlen(scope));
    if (twice) memcpy(g_fake + 0x80, g_fake, 0x40);
    GameModule m{};
    m.base = g_fake;
    m.text = Section{g_fake, g_fake + 0x200};
    m.rdata = Section{g_fake + 0x200, g_fake + 0x400};
    return m;
}

constexpr int N = opf::kPairedRefSites;
struct Want {
    uint32_t handler, site, exit;  // RVAs (exit 0 = none)
    uint32_t len;                  // handler bytes compared (the pattern's length)
    uint32_t read;                 // Getter sites: where the handler reads through the returned block (0 = site 0's write)
    uint32_t lastJcc;              // a je rel32 of its entry checks (0 = none), changed in the "misses the exit" case
};
constexpr Want kWant[N] = {
    {0x6554000, 0x6554025, 0, 0x42, 0, 0},
    {0x6553E40, 0x6553E7B, 0x6553F1E, 0xF4, 0x43, 0x4A},
    {0x6554080, 0x65540D4, 0x6554157, 0xED, 0, 0x4E},
    {0x6556490, 0x65564DE, 0, 0x170, 0x6C, 0x45},
    {0x65567C0, 0x655683D, 0, 0xC8, 0x9D, 0x74},
    {0x65567C0, 0x655686C, 0x655687C, 0xC8, 0, 0x74},
    {0x6556CB0, 0x6556CEB, 0, 0x17F, 0x59, 0x32},
    {0x6558420, 0x655844A, 0, 0x93, 0x47, 0},
    {0x65584C0, 0x65584F6, 0, 0xF8, 0x56, 0x2D},
    {0x65585C0, 0x65585EA, 0, 0x93, 0x47, 0},
};

static bool NoneInstalled()
{
    for (int i = 0; i < N; ++i)
        if (opf::PairedRefState(i, nullptr, nullptr)) return false;
    return true;
}

// a getter stub run directly: present -> the reference, not counted; released -> `standIn`, counted once
static void RunGetterStub(int which, const uint8_t* stub, uint8_t* standIn, const char* what)
{
    using namespace opf;
    using Getter = void* (*)(void*);
    const Getter fn = reinterpret_cast<Getter>(stub);
    static uint8_t ref[0x100];
    void* entry[4] = {ref, nullptr, nullptr, nullptr};
    uint64_t s0 = 0, s1 = 0, s2 = 0;
    PairedRefState(which, nullptr, &s0);
    void* const r1 = fn(entry);
    PairedRefState(which, nullptr, &s1);
    char line[200];
    snprintf(line, sizeof line, "pairedref: %s: a present reference is returned as by the game's getter, not counted", what);
    Check(r1 == ref && s1 == s0, line);
    entry[0] = nullptr;
    void* const r2 = fn(entry);
    PairedRefState(which, nullptr, &s2);
    snprintf(line, sizeof line, "pairedref: %s: a released reference gives our stand-in block, counted once", what);
    Check(r2 == standIn && s2 == s0 + 1, line);
}

inline void Run(const opf::GameModule& game)
{
    using namespace opf;
    static PairedRefInfo d[N]{};
    char line[240];
    bool found = true;
    for (int i = 0; i < N; ++i) {
        const bool f = PairedRefDiscover(game, i, &d[i]);
        const Want& w = kWant[i];
        const bool ok = f && d[i].handler == game.base + w.handler && d[i].site == game.base + w.site &&
                        d[i].getter == game.base + 0xEA20E0 && d[i].exit == (w.exit ? game.base + w.exit : nullptr);
        snprintf(line, sizeof line, "pairedref: %s exe+0x%X, site exe+0x%X, exit exe+0x%X, getter exe+0xEA20E0", PairedRefSiteName(i),
                 w.handler, w.site, w.exit);
        Check(ok, line);
        found = found && ok;
    }
    if (!found) return;
    static uint8_t handler[N][0x200];
    for (int i = 0; i < N; ++i) memcpy(handler[i], d[i].handler, kWant[i].len);
    const auto same = [&](int i) { return memcmp(d[i].handler, handler[i], kWant[i].len) == 0; };
    const auto put = [&](int i) { hooks_test::Raw(d[i].handler, handler[i], kWant[i].len); };
    const auto allSame = [&]() {
        for (int i = 0; i < N; ++i)
            if (!same(i)) return false;
        return true;
    };
    {  // the getter changed: no site installs
        const uint8_t orig[1] = {d[0].getter[0]}, changed[1] = {0x49};
        const bool setUp = orig[0] == 0x48 && WriteCode(d[0].getter, changed);
        Check(setUp, "pairedref: test set-up, the getter's first byte changed");
        if (setUp) {
            PairedRefInfo x{};
            bool again = false;
            for (int i = 0; i < N; ++i) again |= PairedRefDiscover(game, i, &x);
            const bool refused = !InstallPairedRefLoadedGuard(true);
            WriteCode(d[0].getter, orig);
            bool lines = LogContains("[pairedref] no site guarded: PairedRefLoadedGuard not installed");
            for (int i = 0; i < N; ++i) {
                snprintf(line, sizeof line, "[pairedref] %s: the handler's reference getter differs: this site not guarded",
                         PairedRefSiteName(i));
                lines = lines && LogContains(line);
            }
            Check(!again && refused && allSame() && NoneInstalled() && lines,
                  "pairedref: a changed getter: no site installed, nothing written, one log line per site");
        }
    }
    {  // the pattern's count and the scope name, on a fake module (no writes to the exe)
        const char* const scope = "VT_R_VLevelsPairingUtils::ReverseAltarRefLoadedState";
        PairedRefInfo x{};
        GameModule m = FakeModule(d[0].handler, scope, false);
        Check(PairedRefDiscover(m, kPairedRefLoaded, &x) && x.handler == g_fake && x.site == g_fake + 0x25 && x.getter == g_fake + 0x100,
              "pairedref: the fake module's handler is found (control for the cases below)");
        m = FakeModule(d[0].handler, scope, true);
        Check(!PairedRefDiscover(m, kPairedRefLoaded, &x) && LogContains("[pairedref] ReverseAltarRefLoadedState not found (2 matches"),
              "pairedref: two copies of the pattern: not found, one log line");
        m = FakeModule(d[0].handler, "VT_R_VLevelsPairingUtils::ReverseAltarRefLoadedStatf", false);
        Check(!PairedRefDiscover(m, kPairedRefLoaded, &x) &&
                  LogContains("[pairedref] ReverseAltarRefLoadedState: the handler's scope name differs"),
              "pairedref: a wrong scope name: not found, one log line");
        for (int i = 0; i < N; ++i) {
            GameModule g0 = game;
            g0.text.begin = d[i].handler + 1;
            g0.text.end = d[i].handler + 0x400;
            snprintf(line, sizeof line, "[pairedref] %s not found (0 matches", PairedRefSiteName(i));
            const bool ok = !PairedRefDiscover(g0, i, &x) && LogContains(line);
            snprintf(line, sizeof line, "pairedref: %s: no copy of the pattern: not found, one log line", PairedRefSiteName(i));
            Check(ok, line);
        }
    }
    // a check of the handler that no longer goes to its exit (one je's displacement + 1): that site not installed
    for (int i = 0; i < N; ++i) {
        const uint32_t at = kWant[i].lastJcc;
        if (!at) continue;
        int32_t rel;
        memcpy(&rel, d[i].handler + at + 2, 4);
        ++rel;
        hooks_test::Raw(d[i].handler + at + 2, &rel, 4);
        PairedRefInfo x{};
        const bool again = PairedRefDiscover(game, i, &x);
        const bool refused = !InstallPairedRefLoadedGuard(true, 1u << i);
        snprintf(line, sizeof line, "[pairedref] %s: the handler's checks do not all go to its exit", PairedRefSiteName(i));
        const bool logged = LogContains(line);
        put(i);
        snprintf(line, sizeof line, "pairedref: %s: a check that misses the exit: not installed, one log line", PairedRefSiteName(i));
        Check(!again && refused && logged && same(i) && NoneInstalled(), line);
    }
    {  // another mod's hook over a site: a jump written over it (each site alone), or the first site's call retargeted
        const void* const foreign = reinterpret_cast<const void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "Sleep"));
        uint8_t* const theirs = AllocNearGame(4096);
        Check(foreign && theirs, "pairedref: test set-up, another mod's code near the exe");
        if (foreign && theirs) {
            hooks_test::Form(1, theirs, theirs, foreign, nullptr);  // their function: FF 25 [rip+0] -> kernel32
            for (int i = 0; i < N; ++i) {
                uint8_t jump[16];
                const size_t len = hooks_test::Form(1, jump, d[i].site, foreign, nullptr);
                hooks_test::Raw(d[i].site, jump, len);
                const bool refused = !InstallPairedRefLoadedGuard(true, 1u << i);
                const bool kept = memcmp(d[i].site, jump, len) == 0;
                put(i);
                snprintf(line, sizeof line, "[pairedref] %s not found (0 matches", PairedRefSiteName(i));
                bool logged = LogContains(line);
                if (PairedRefSiteIsDetour(i) && i != kPairedRefDoor) {  // the dock actor: its bytes are wildcarded in the pattern
                    snprintf(line, sizeof line, "[pairedref] %s: the handler's code at the site differs", PairedRefSiteName(i));
                    logged = logged || LogContains(line);
                }
                snprintf(line, sizeof line, "pairedref: %s: another mod's jump over the site: not installed, their jump left alone",
                         PairedRefSiteName(i));
                Check(refused && kept && logged && NoneInstalled(), line);
            }
            uint8_t call[5] = {0xE8};
            const int32_t rel = static_cast<int32_t>(theirs - (d[0].site + 5));
            memcpy(call + 1, &rel, 4);
            const bool reach = static_cast<int64_t>(rel) == theirs - (d[0].site + 5);
            if (reach) hooks_test::Raw(d[0].site, call, sizeof call);
            const bool r2 = reach && !InstallPairedRefLoadedGuard(true, 1u << kPairedRefLoaded);
            const bool kept2 = memcmp(d[0].site, call, sizeof call) == 0;
            put(0);
            VirtualFree(theirs, 0, MEM_RELEASE);
            Check(r2 && kept2 && NoneInstalled() &&
                      LogContains("[pairedref] ReverseAltarRefLoadedState: the handler's reference getter differs"),
                  "pairedref: the getter call retargeted to another mod's code: not installed, their call left alone");
            Check(allSame(), "pairedref: the handlers put back after the foreign-hook cases");
        }
    }
    Check(!InstallPairedRefLoadedGuard(false) && NoneInstalled() && LogContains("[pairedref] only installed while the game starts"),
          "pairedref: not installed once game code runs (start-up only)");
    {  // a site that is not found does not stop the others: the first handler's pattern broken, the full install
        const uint8_t broken[1] = {0x41};
        hooks_test::Raw(d[0].handler + 0x2A, broken, 1);  // `mov [rax+0ADh],dil`'s REX byte
        const bool partial = InstallPairedRefLoadedGuard(true);
        put(0);
        bool others = true;
        for (int i = 1; i < N; ++i) others = others && PairedRefState(i, nullptr, nullptr);
        snprintf(line, sizeof line, "[pairedref] PairedRefLoadedGuard: %d of %d sites guarded", N - 1, N);
        Check(partial && !PairedRefState(kPairedRefLoaded, nullptr, nullptr) && others && same(0) && LogContains(line) &&
                  LogContains("[pairedref] ReverseAltarRefLoadedState not found (0 matches"),
              "pairedref: one site not found: the others install, one log line, \"N-1 of N sites\"");
    }
    Check(InstallPairedRefLoadedGuard(true), "paired reference guard installed");
    PairedRefInfo s[N]{};
    for (int i = 0; i < N; ++i) {
        snprintf(line, sizeof line, "PairedRefLoadedGuard (%s)", PairedRefSiteName(i));
        if (!Installed(PairedRefState(i, &s[i], nullptr), line)) return;
    }

    // only the patched bytes changed (every site of the same handler excluded), to the stub
    for (int i = 0; i < N; ++i) {
        bool restSame = true;
        for (size_t k = 0; k < kWant[i].len; ++k) {
            const uint8_t* const p = d[i].handler + k;
            bool patched = false;
            for (int j = 0; j < N; ++j) {
                if (d[j].handler != d[i].handler) continue;
                const uint8_t* const from = PairedRefSiteIsDetour(j) ? d[j].site : d[j].site + 1;
                const size_t n = PairedRefSiteIsDetour(j) ? 8 : 4;
                patched = patched || (p >= from && p < from + n);
            }
            if (!patched && *p != handler[i][k]) restSame = false;
        }
        const uint8_t* const site = d[i].site;
        const uint8_t* const target = site + 5 + *reinterpret_cast<const int32_t*>(site + 1);
        const bool shape = PairedRefSiteIsDetour(i) ? site[0] == 0xE9 && site[5] == 0x0F && site[6] == 0x1F && site[7] == 0x00
                                                    : site[0] == 0xE8;
        snprintf(line, sizeof line, "pairedref: %s: %s to the stub; the rest of the handler unchanged", PairedRefSiteName(i),
                 PairedRefSiteIsDetour(i) ? "8 bytes = jmp + 3-byte nop" : "only the getter call's 4 target bytes changed");
        Check(shape && target == s[i].stub && restSame, line);
    }
    Check(d[0].handler[0x2A] == 0x40 && d[0].handler[0x2B] == 0x88 && d[0].handler[0x2C] == 0xB8,
          "pairedref: ReverseAltarRefLoadedState's write keeps its address exe+0x655402A");

    // the getter stubs: bytes, run directly; the stand-in zero where the handlers read it
    {
        const uint8_t* const b = PairedRefStandIn();
        bool zero = PairedRefStandInSize() >= 0x140;
        for (size_t k = 0; k < PairedRefStandInSize(); ++k) zero = zero && b[k] == 0;
        bool reads = d[1].handler[0x43] == 0x83 && d[1].handler[0x44] == 0xB8 &&
                     *reinterpret_cast<const uint32_t*>(d[1].handler + 0x45) == 0xA8;
        static const uint8_t read138[] = {0x48, 0x8B, 0x88, 0x38, 0x01, 0x00, 0x00};  // mov rcx,[rax+138h]
        for (int i = 3; i < N; ++i)
            if (kWant[i].read) reads = reads && memcmp(d[i].handler + kWant[i].read, read138, sizeof read138) == 0;
        Check(zero && reads, "pairedref: the stand-in is zero at +0xA8 and +0x138, where the handlers read it");
    }
    for (int i = 0; i < N; ++i) {
        if (PairedRefSiteIsDetour(i)) continue;
        uint8_t want[64] = {};
        volatile uint64_t dummy = 0;
        uint8_t* const block = i == kPairedRefLoaded ? PairedRefScratch() : PairedRefStandIn();
        const size_t n = PairedRefTestBuildStub(want, &dummy, block);
        snprintf(line, sizeof line,
                 "pairedref: %s: the stub is mov rax,[rcx]; test; jz; ret; lock inc [counter]; mov rax,block; ret (34 bytes)",
                 PairedRefSiteName(i));
        Check(n == 34 && memcmp(s[i].stub, want, 11) == 0 && memcmp(s[i].stub + 19, want + 19, 6) == 0 && s[i].stub[33] == 0xC3 &&
                  *reinterpret_cast<uint8_t* const*>(s[i].stub + 25) == block,
              line);
        RunGetterStub(i, s[i].stub, block, PairedRefSiteName(i));
    }

    // the detour stubs: bytes and unwind info
    for (int i = 0; i < N; ++i) {
        if (!PairedRefSiteIsDetour(i)) continue;
        const uint8_t* const back = d[i].site + 8;
        uint8_t want[64] = {};
        volatile uint64_t dummy = 0;
        const size_t n = PairedRefTestBuildDoorStub(want, &dummy, back, d[i].exit);
        snprintf(line, sizeof line,
                 "pairedref: %s: the stub is mov rcx,rdi; mov rax,[rcx]; test; jz; jmp r11 back; lock inc; jmp r11 exit (51 bytes)",
                 PairedRefSiteName(i));
        Check(n == 51 && memcmp(s[i].stub, want, 26) == 0 && memcmp(s[i].stub + 34, want + 34, 17) == 0 &&
                  *reinterpret_cast<const uint8_t* const*>(s[i].stub + 13) == back &&
                  *reinterpret_cast<uint8_t* const*>(s[i].stub + 40) == d[i].exit,
              line);
        // unwind: registered for the stub, the handler's own codes with no prolog and no handler
        DWORD64 imageBase = 0;
        const RUNTIME_FUNCTION* const rf = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(s[i].stub + 3), &imageBase, nullptr);
        const RUNTIME_FUNCTION* const gf = TaskMapGameFunction(game.base, d[i].handler);
        bool codes = rf && gf && imageBase && s[i].unwind;
        if (codes) {
            const uint8_t* const ours = reinterpret_cast<const uint8_t*>(imageBase + rf->UnwindData);
            const uint8_t* const theirs = game.base + gf->UnwindData;
            codes = reinterpret_cast<const uint8_t*>(imageBase + rf->BeginAddress) == s[i].stub && ours[0] == 1 && ours[1] == 0 &&
                    ours[2] == theirs[2] && ours[3] == theirs[3] && (theirs[0] & 7) == 1;
            // the same codes; a slot's first byte is either the same (a data slot) or 0 (a code's CodeOffset)
            for (size_t k = 0; codes && k < theirs[2]; ++k)
                codes = ours[5 + 2 * k] == theirs[5 + 2 * k] && (ours[4 + 2 * k] == theirs[4 + 2 * k] || ours[4 + 2 * k] == 0);
        }
        snprintf(line, sizeof line, "pairedref: %s: the stub's unwind info is registered: the handler's codes (offsets 0), prolog 0, no handler",
                 PairedRefSiteName(i));
        Check(codes, line);
    }
    {  // a virtual unwind from every instruction of the door stub lands on the handler's caller with its saved registers
        static const int kPcs[] = {0, 3, 6, 9, 11, 21, 24, 34, 38, 48};  // the stub's instructions
        bool ok = true;
        int bad = -1;
        for (int pcAt : kPcs) {
            DWORD64 imageBase = 0;
            const DWORD64 pc = reinterpret_cast<DWORD64>(s[kPairedRefDoor].stub + pcAt);
            const RUNTIME_FUNCTION* const rf = RtlLookupFunctionEntry(pc, &imageBase, nullptr);
            alignas(16) static uint64_t frame[16];
            for (int k = 0; k < 16; ++k) frame[k] = 0x1111000000000000ull + k;
            CONTEXT ctx{};
            ctx.Rip = pc;
            ctx.Rsp = reinterpret_cast<DWORD64>(frame);
            // after the handler's prolog: [rsp+40h] = rdi pushed, [rsp+48h] = return address, [rsp+50h] / [rsp+58h] = rbx / rsi homes
            void* handlerData = nullptr;
            DWORD64 establisher = 0;
            bool one = rf != nullptr;
            if (one) {
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, pc, const_cast<PRUNTIME_FUNCTION>(rf), &ctx, &handlerData,
                                 &establisher, nullptr);
                one = ctx.Rip == frame[9] && ctx.Rsp == reinterpret_cast<DWORD64>(frame + 10) && ctx.Rdi == frame[8] &&
                      ctx.Rbx == frame[10] && ctx.Rsi == frame[11];
            }
            if (!one && bad < 0) bad = pcAt;
            ok = ok && one;
        }
        snprintf(line, sizeof line, "pairedref: ReverseDoorTeleportation: a virtual unwind from each of the stub's 10 "
                 "instructions reaches the handler's return address, rdi/rbx/rsi restored (first bad: %d)", bad);
        Check(ok, line);
    }
    {  // the detour stub run through a harness: rdi = the entry, back = `cmp rcx,rdi; je; xor eax,eax; ret` (rax = the
       // reference when rcx is the entry), exit = `mov rax,-1; ret`
        uint8_t* const code = AllocNearGame(4096);
        Check(code != nullptr, "pairedref: test set-up, code memory for the detour stub's harness");
        if (code) {
            volatile uint64_t counter = 0;
            static const uint8_t back[] = {0x48, 0x39, 0xF9, 0x74, 0x02, 0x31, 0xC0, 0xC3};
            static const uint8_t exitCode[] = {0x48, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0xC3};
            memcpy(code + 0x40, back, sizeof back);
            memcpy(code + 0x60, exitCode, sizeof exitCode);
            PairedRefTestBuildDoorStub(code + 0x80, &counter, code + 0x40, code + 0x60);
            static const uint8_t head[] = {0x57, 0x48, 0x8B, 0xF9, 0x48, 0xB8};  // push rdi; mov rdi,rcx; mov rax,imm64
            static const uint8_t tail[] = {0xFF, 0xD0, 0x5F, 0xC3};              // call rax; pop rdi; ret
            memcpy(code, head, sizeof head);
            const uint8_t* const stubAt = code + 0x80;
            memcpy(code + sizeof head, &stubAt, 8);
            memcpy(code + sizeof head + 8, tail, sizeof tail);
            DWORD old;
            const bool rx = VirtualProtect(code, 4096, PAGE_EXECUTE_READ, &old) != FALSE;
            FlushInstructionCache(GetCurrentProcess(), code, 4096);
            if (rx) {
                using Harness = void* (*)(void*);
                const Harness run = reinterpret_cast<Harness>(code);
                static uint8_t ref[0x100];
                void* entry[4] = {ref, nullptr, nullptr, nullptr};
                void* const r1 = run(entry);
                const uint64_t c1 = counter;
                entry[0] = nullptr;
                void* const r2 = run(entry);
                const uint64_t c2 = counter;
                Check(r1 == ref && c1 == 0, "pairedref: the detour stub: a present reference goes back with rax = it, rcx = the entry");
                Check(r2 == reinterpret_cast<void*>(~uintptr_t{0}) && c2 == 1,
                      "pairedref: the detour stub: a released reference goes to the exit, counted once");
            } else {
                Check(false, "pairedref: test set-up, the harness made executable");
            }
            VirtualFree(code, 0, MEM_RELEASE);
        }
    }
    snprintf(line, sizeof line, "[pairedref] PairedRefLoadedGuard: %d of %d sites guarded", N, N);
    Check(LogContains(line), "pairedref: the install line says all sites are guarded");
    Check(InstallPairedRefLoadedGuard(true), "pairedref: second installation finds the guard in place");
}

}  // namespace pairedref
