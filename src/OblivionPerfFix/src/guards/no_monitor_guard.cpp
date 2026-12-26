// NoMonitorCrashFix (2026-12-21; GitHub #124, reported by BindiJr, follow-up to #115; a game bug, also without this
// DLL): the game crashes while it starts when Windows lists no monitor, for example when the display has gone to sleep.
//
// The engine keeps a list of the monitors Windows reports (FDisplayMetrics::MonitorInfo, one 0x68-byte FMonitorInfo each; UE 5.3's
// GetMonitorsInfo lists only monitors that are active, attached to the desktop and have a readable size). The start-up list is what
// FSlateApplication::GetInitialDisplayMetrics hands out (UE 5.3: a copy of FWindowsApplication::InitialDisplayMetrics, filled when
// the application object is made); a second, function-static copy is rebuilt when it is empty. Two places of the game's own code
// (neither is in UE 5.3's source) take an element of these lists without asking whether it exists:
//
//   1. the window clamp (build 19115871: exe+0x475A260, called once from the game user settings' apply at exe+0x4767044): in
//      windowed mode it finds the monitor under the window's centre (exe+0x31AAB50; 0 when no monitor contains it and none is
//      primary), gets the start-up metrics (vtable +0x1D0) and reads MonitorInfo[index].DisplayRect (+0x30) to shrink a window
//      larger than that monitor. With an empty list this reads address 0x30: the crash of #124 (exe+0x475A342, 120 of 120
//      starts after the reporter's display went to sleep).
//   2. the windowed resolution limit (exe+0x31AE250, called only by the Graphics page's resolution list, exe+0x48EFBA6, in
//      windowed mode): MonitorInfo[selected monitor] of the static copy, its MaxResolution less the task bar and the title bar.
//      With an empty list: a read near address 0x28 when the Graphics page is shown in windowed mode with no monitor listed.
//
// Every other place we found that indexes these lists checks the index first (exe+0x31A4B86, 0x31AAD97, 0x31AAE07, 0x31AB0D2,
// 0x475AB8C), as UE's own code does (UE 5.3 to ue5-main: GameEngine.cpp and SceneViewport.cpp test MonitorInfo.Num() > 0 and
// else use the primary display's size).
//
// The fix adds the missing check at both places, in the engine's own manner:
//   1. index outside the list (or no list): the clamp is left out, the branch the game itself takes when the window fits on its
//      monitor (exe+0x475A4A2: the metrics are freed and the function returns); the window keeps the size it has.
//   2. index outside the list: the limit is the primary display's size (FDisplayMetrics::PrimaryDisplayWidth / Height, which
//      Windows reports without a monitor list), as SceneViewport.cpp does when MonitorInfo is empty.
// With an index inside the list both run the game's own instructions, so nothing changes for anyone whose monitor is listed.
// Each place is found by its own byte pattern (the frame offsets and the skip branch read from the code and checked) and installed
// on its own; the key switches both live.
#include "common.h"

#include <cstring>

namespace opf {
namespace {

// 1. The window clamp, build 19115871 exe+0x475A2F6 (kClamp offsets below):
//   48 8B 0D [app]           mov rcx,[FSlateApplication]
//   48 8D 55 m               lea rdx,[rbp+m]                ; FDisplayMetrics (m = -39h); MonitorInfo.Data at m+8, Num at m+10h
//   ... zero the metrics ...
//   48 8B 01 FF 90 D0 01 00 00   call GetInitialDisplayMetrics
//   4C 8B 45 m+8             mov r8,[rbp+m+8]   <- 0x41: becomes `jmp stub` + 6 bytes int3 (the stub returns to 0x4C)
//   48 6B CF 68              imul rcx,rdi,68h               ; rdi = the monitor index (movsxd rdi,eax at +0x0E)
//   49 03 C8                 add rcx,r8
//   8B 41 30 2B 41 38 ...    MonitorInfo[index].DisplayRect: width and height
//   ... 0F 8E rel32          jle skip  (0x73: the window fits; skip: 8B 7D m+10 85 FF = the metrics' destructor, r8 = Data)
constexpr char kClamp[] =
    "48 8B 0D ?? ?? ?? ?? 48 8D 55 ?? 0F 57 C0 48 63 F8 33 C0 66 0F 7F 45 ?? 0F 57 C9 48 89 45 ?? 66 0F 7F 4D ?? 48 89 45 ?? "
    "0F 29 45 ?? 0F 29 4D ?? 0F 29 45 ?? 0F 29 4D ?? 48 8B 01 FF 90 D0 01 00 00 4C 8B 45 ?? 48 6B CF 68 49 03 C8 8B 41 30 "
    "2B 41 38 99 44 8B C8 8B 41 34 2B 41 3C 44 33 CA 44 2B CA 99 33 C2 2B C2 44 39 4D ?? 7F ?? 39 85 ?? ?? ?? ?? 0F 8E ?? ?? ?? ??";
constexpr size_t kClampMetrics = 0x0A, kClampNum = 0x17, kClampData = 0x1E, kClampSite = 0x41, kClampSiteData = 0x44,
                 kClampResume = 0x4C, kClampFits = 0x73, kClampSize = 11;

// 2. The windowed resolution limit, build 19115871 exe+0x31AE250 (the whole function up to the element's first read):
//   48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20   prologue (rbx at [rsp+38h], rsi at [rsp+40h] afterwards)
//   ... 48 63 DA                                   movsxd rbx,edx     ; the monitor index
//   ... 83 3D [num] 00 75 0C 48 8D 0D [metrics] E8 [rebuild]   if (Num == 0) RebuildDisplayMetrics(static metrics)
//   48 6B FB 68              imul rdi,rbx,68h      <- 0x53: becomes `jmp stub` + 6 bytes int3 (the stub returns to 0x5E)
//   48 03 3D [data]          add rdi,[Data]
//   48 8B 5F 28 E8           MonitorInfo[index].MaxResolution
// and its end (0xA2 / 0xBA): mov rbx,[rsp+38h] ... mov rsi,[rsp+40h]; add rsp,20h; pop rdi; ret
constexpr char kLimit[] =
    "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 65 48 8B 04 25 58 00 00 00 48 8B F1 44 8B 05 ?? ?? ?? ?? B9 ?? ?? ?? ?? "
    "48 63 DA 4E 8B 04 C0 42 8B 04 01 39 05 ?? ?? ?? ?? 0F 8F ?? ?? ?? ?? 83 3D ?? ?? ?? ?? 00 75 0C 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 48 6B FB 68 48 03 3D ?? ?? ?? ?? 48 8B 5F 28 E8";
constexpr char kLimitRbx[] = "48 8B 5C 24 38";
constexpr char kLimitEnd[] = "48 89 06 48 8B C6 48 8B 74 24 40 48 83 C4 20 5F C3";
constexpr size_t kLimitNum = 0x3E, kLimitMetrics = 0x47, kLimitSite = 0x53, kLimitData = 0x57, kLimitResume = 0x5E,
                 kLimitRbxAt = 0xA2, kLimitEndAt = 0xB4, kLimitSize = 11;

struct Shared {  // read and written by the stubs
    volatile uint8_t on = 0;
    uint8_t unused = 0;                 // +1
    uint8_t pad[6] = {};
    volatile uint64_t clampSkips = 0;   // +8: window clamps left out (no monitor at the index)
    volatile uint64_t limitPrimary = 0; // +16: resolution limits taken from the primary display
};
Shared g_shared;
static_assert(offsetof(Shared, clampSkips) == 8 && offsetof(Shared, limitPrimary) == 16, "the stubs count at +8 / +16");

constexpr size_t kStubBytes = 160;

struct Emitter {
    uint8_t* p;
    size_t n = 0;
    void b(std::initializer_list<uint8_t> v) { for (uint8_t x : v) p[n++] = x; }
    void raw(const uint8_t* s, size_t k) { memcpy(p + n, s, k); n += k; }
    void rel32To(size_t at, size_t target) { const int32_t r = static_cast<int32_t>(target - (at + 4)); memcpy(p + at, &r, 4); }
    void rel8To(size_t at, size_t target) { p[at] = static_cast<uint8_t>(static_cast<int8_t>(target - (at + 1))); }
};

struct State {
    uint8_t* clampSite = nullptr;
    uint8_t* clampStub = nullptr;
    uint8_t* limitSite = nullptr;
    uint8_t* limitStub = nullptr;
    uint64_t clampLogged = 0, limitLogged = 0;
};
State s;

}  // namespace

bool NoMonitorDiscover(const GameModule& game, NoMonitorSites* out, const char** whyClamp, const char** whyLimit)
{
    *out = NoMonitorSites{};
    static const char* dummy;
    if (!whyClamp) whyClamp = &dummy;
    if (!whyLimit) whyLimit = &dummy;
    *whyClamp = *whyLimit = "";
    {
        const std::vector<uint8_t*> hits = FindAll(game.text, ParsePattern(kClamp));
        if (hits.size() != 1) {
            *whyClamp = hits.empty() ? "the window clamp's monitor read was not found" : "more than one window clamp matches";
        } else {
            uint8_t* const a = hits[0];
            const int8_t m = static_cast<int8_t>(a[kClampMetrics]);
            uint8_t* const fits = RipTarget(a + kClampFits, 2, 6);
            // the metrics' Data at m+8 (zeroed and read back), Num at m+10h; the skip branch reads Num into edi with r8 = Data
            if (static_cast<int8_t>(a[kClampData]) != m + 8 || static_cast<int8_t>(a[kClampSiteData]) != m + 8 ||
                static_cast<int8_t>(a[kClampNum]) != m + 0x10) {
                *whyClamp = "the window clamp's display metrics are not laid out as known";
            } else if (!game.text.Contains(fits) || !game.text.Contains(fits + 5) || fits[0] != 0x8B || fits[1] != 0x7D ||
                       static_cast<int8_t>(fits[2]) != m + 0x10 || fits[3] != 0x85 || fits[4] != 0xFF ||
                       memcmp(fits - 4, a + kClampSite, 4) != 0) {
                *whyClamp = "the window clamp's 'window fits' branch is not the metrics' clean-up as known";
            } else {
                out->clampSite = a + kClampSite;
                out->clampResume = a + kClampResume;
                out->clampSkip = fits;
                out->clampData = m + 8;
                out->clampNum = m + 0x10;
            }
        }
    }
    {
        const std::vector<uint8_t*> hits = FindAll(game.text, ParsePattern(kLimit));
        if (hits.size() != 1) {
            *whyLimit = hits.empty() ? "the windowed resolution limit's monitor read was not found" : "more than one windowed resolution limit matches";
        } else {
            uint8_t* const a = hits[0];
            uint8_t* const metrics = RipTarget(a + kLimitMetrics, 3, 7);
            if (RipTarget(a + kLimitNum, 2, 7) != metrics + 0x10 || RipTarget(a + kLimitData, 3, 7) != metrics + 8 ||
                !game.data.Contains(metrics) || !game.data.Contains(metrics + 0x18)) {
                *whyLimit = "the windowed resolution limit's display metrics are not laid out as known";
            } else if (!MatchesAt(a + kLimitRbxAt, ParsePattern(kLimitRbx)) || !MatchesAt(a + kLimitEndAt, ParsePattern(kLimitEnd))) {
                *whyLimit = "the windowed resolution limit's end is not as known";
            } else {
                out->limitFunction = a;
                out->limitSite = a + kLimitSite;
                out->limitResume = a + kLimitResume;
                out->limitMetrics = metrics;
            }
        }
    }
    return out->clampSite && out->limitSite;
}

// The clamp's stub: the game's load of Data, then (on) Data != null and 0 <= index < Num, else the "window fits" branch.
// Exits through absolute slots (jmp [rip+x]), so the stub can run from any memory (the self-test runs a copy).
size_t NoMonitorBuildClampStub(uint8_t* buf, const NoMonitorSites& site, void* shared, const void* resume, const void* skip)
{
    Emitter e{buf};
    e.raw(site.clampSite, 4);                               //  0 mov r8,[rbp+Data]            (the game's)
    e.b({0x48, 0x8B, 0x05, 0, 0, 0, 0});                    //  4 mov rax,[rip+slotShared]
    const size_t sharedRef = 7;
    e.b({0x80, 0x38, 0x00});                                // 11 cmp byte ptr [rax],0
    e.b({0x74, 0});                                         // 14 je orig
    const size_t jeOff = 15;
    e.b({0x4D, 0x85, 0xC0});                                // 16 test r8,r8
    e.b({0x74, 0});                                         // 19 je skip
    const size_t jeNull = 20;
    e.b({0x48, 0x63, 0x4D, static_cast<uint8_t>(site.clampNum)});  // 21 movsxd rcx,dword ptr [rbp+Num]
    e.b({0x48, 0x39, 0xCF});                                // 25 cmp rdi,rcx
    e.b({0x73, 0});                                         // 28 jae skip (unsigned: a negative index too)
    const size_t jaeOut = 29;
    const size_t orig = e.n;                                // 30
    e.raw(site.clampSite + 4, 7);                           //    imul rcx,rdi,68h; add rcx,r8   (the game's)
    e.b({0xFF, 0x25, 0, 0, 0, 0});                          //    jmp [rip+slotResume]
    const size_t resumeRef = e.n - 4;
    const size_t skipAt = e.n;
    e.b({0xF0, 0x48, 0xFF, 0x40, 0x08});                    //    lock inc qword ptr [rax+8]
    e.b({0xFF, 0x25, 0, 0, 0, 0});                          //    jmp [rip+slotSkip]           (r8 = Data, as the game's branch has it)
    const size_t skipRef = e.n - 4;
    while (e.n % 8) e.b({0xCC});
    const size_t slots = e.n;
    memcpy(buf + slots, &shared, 8);
    memcpy(buf + slots + 8, &resume, 8);
    memcpy(buf + slots + 16, &skip, 8);
    e.n += 24;
    e.rel8To(jeOff, orig);
    e.rel8To(jeNull, skipAt);
    e.rel8To(jaeOut, skipAt);
    e.rel32To(sharedRef, slots);
    e.rel32To(resumeRef, slots + 8);
    e.rel32To(skipRef, slots + 16);
    return e.n;
}

// The limit's stub: (on) 0 <= index < Num of a list with Data, else {PrimaryDisplayWidth, PrimaryDisplayHeight} as the result
// and the function's own end (rbx, rsi, the frame, rdi restored; rax = the result's address).
size_t NoMonitorBuildLimitStub(uint8_t* buf, const NoMonitorSites& site, void* shared, const void* resume, const void* metrics)
{
    Emitter e{buf};
    e.b({0x48, 0x8B, 0x05, 0, 0, 0, 0});                    // mov rax,[rip+slotShared]
    const size_t sharedRef = e.n - 4;
    e.b({0x80, 0x38, 0x00});                                // cmp byte ptr [rax],0      (on)
    e.b({0x74, 0});                                         // je orig
    const size_t jeOff = e.n - 1;
    e.b({0x48, 0x8B, 0x3D, 0, 0, 0, 0});                    // mov rdi,[rip+slotMetrics]
    const size_t metricsRef1 = e.n - 4;
    e.b({0x48, 0x83, 0x7F, 0x08, 0x00});                    // cmp qword ptr [rdi+8],0   (Data)
    e.b({0x74, 0});                                         // je primary
    const size_t jeNull = e.n - 1;
    e.b({0x48, 0x63, 0x7F, 0x10});                          // movsxd rdi,dword ptr [rdi+10h]  (Num)
    e.b({0x48, 0x39, 0xFB});                                // cmp rbx,rdi
    e.b({0x72, 0});                                         // jb orig (unsigned: a negative index is outside)
    const size_t jbIn = e.n - 1;
    const size_t primary = e.n;
    e.b({0xF0, 0x48, 0xFF, 0x40, 0x10});                    // lock inc qword ptr [rax+10h]
    e.b({0x48, 0x8B, 0x3D, 0, 0, 0, 0});                    // mov rdi,[rip+slotMetrics]
    const size_t metricsRef2 = e.n - 4;
    e.b({0x48, 0x8B, 0x07});                                // mov rax,[rdi]       (PrimaryDisplayWidth, PrimaryDisplayHeight)
    e.b({0x48, 0x89, 0x06});                                // mov [rsi],rax
    e.b({0x48, 0x8B, 0xC6});                                // mov rax,rsi
    e.b({0x48, 0x8B, 0x5C, 0x24, 0x38});                    // mov rbx,[rsp+38h]
    e.b({0x48, 0x8B, 0x74, 0x24, 0x40});                    // mov rsi,[rsp+40h]
    e.b({0x48, 0x83, 0xC4, 0x20});                          // add rsp,20h
    e.b({0x5F, 0xC3});                                      // pop rdi; ret
    const size_t orig = e.n;
    e.raw(site.limitSite, 4);                               // imul rdi,rbx,68h   (the game's)
    e.b({0x48, 0x8B, 0x05, 0, 0, 0, 0});                    // mov rax,[rip+slotMetrics]
    const size_t metricsRef3 = e.n - 4;
    e.b({0x48, 0x03, 0x78, 0x08});                          // add rdi,[rax+8]    (the game's add rdi,[Data])
    e.b({0xFF, 0x25, 0, 0, 0, 0});                          // jmp [rip+slotResume]
    const size_t resumeRef = e.n - 4;
    while (e.n % 8) e.b({0xCC});
    const size_t slots = e.n;
    memcpy(buf + slots, &shared, 8);
    memcpy(buf + slots + 8, &resume, 8);
    memcpy(buf + slots + 16, &metrics, 8);
    e.n += 24;
    e.rel8To(jeOff, orig);
    e.rel8To(jeNull, primary);
    e.rel8To(jbIn, orig);
    e.rel32To(sharedRef, slots);
    e.rel32To(resumeRef, slots + 8);
    e.rel32To(metricsRef1, slots + 16);
    e.rel32To(metricsRef2, slots + 16);
    e.rel32To(metricsRef3, slots + 16);
    return e.n;
}

namespace {

// A stub near the game's code, made execute-read, and the site's 11 bytes made `jmp stub` + int3 (never reached: the stub
// returns past them).
uint8_t* Patch(uint8_t* site, size_t siteSize, const uint8_t* built, size_t n, const char* what)
{
    uint8_t* const stub = AllocNearGame(kStubBytes);
    if (!stub) { Log("[nomonitor] %s: no memory near the game's code: not installed", what); return nullptr; }
    memcpy(stub, built, n);
    DWORD old;
    if (!VirtualProtect(stub, kStubBytes, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        Log("[nomonitor] %s: stub protection: not installed", what);
        return nullptr;
    }
    FlushInstructionCache(GetCurrentProcess(), stub, kStubBytes);
    const int64_t rel = stub - (site + 5);
    if (rel > 0x7FFF0000ll || rel < -0x7FFF0000ll) {
        FreeOwnCode(stub);
        Log("[nomonitor] %s: stub out of reach: not installed", what);
        return nullptr;
    }
    uint8_t patch[16];
    memset(patch, 0xCC, sizeof patch);
    patch[0] = 0xE9;
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    if (!WriteCode(site, std::span<const uint8_t>(patch, siteSize))) {
        FreeOwnCode(stub);
        Log("[nomonitor] %s: could not write the jump: not installed", what);
        return nullptr;
    }
    return stub;
}

}  // namespace

bool InstallNoMonitorCrashFix()
{
    if (s.clampStub || s.limitStub) {
        Log("[nomonitor] already installed");
        return true;
    }
    const GameModule& game = Game();
    NoMonitorSites site{};
    const char *whyClamp = "", *whyLimit = "";
    NoMonitorDiscover(game, &site, &whyClamp, &whyLimit);
    uint8_t built[kStubBytes];
    if (site.clampSite) {
        memset(built, 0xCC, sizeof built);
        const size_t n = NoMonitorBuildClampStub(built, site, &g_shared, site.clampResume, site.clampSkip);
        if ((s.clampStub = Patch(site.clampSite, kClampSize, built, n, "the window clamp"))) s.clampSite = site.clampSite;
    } else {
        Log("[nomonitor] %s: the window clamp's check is not installed", whyClamp);
    }
    if (site.limitSite) {
        memset(built, 0xCC, sizeof built);
        const size_t n = NoMonitorBuildLimitStub(built, site, &g_shared, site.limitResume, site.limitMetrics);
        if ((s.limitStub = Patch(site.limitSite, kLimitSize, built, n, "the windowed resolution limit"))) s.limitSite = site.limitSite;
    } else {
        Log("[nomonitor] %s: the windowed resolution limit's check is not installed", whyLimit);
    }
    if (!s.clampStub && !s.limitStub) {
        Log("[nomonitor] NoMonitorCrashFix not installed");
        return false;
    }
    Log("[nomonitor] monitor list reads checked: window clamp at exe+0x%llX %s, windowed resolution limit at exe+0x%llX %s (an "
        "empty monitor list, e.g. a display asleep at start-up, no longer crashes the game)",
        s.clampSite ? static_cast<unsigned long long>(s.clampSite - game.base) : 0ull, s.clampStub ? "installed" : "NOT installed",
        s.limitSite ? static_cast<unsigned long long>(s.limitSite - game.base) : 0ull, s.limitStub ? "installed" : "NOT installed");
    return true;
}

void SetNoMonitorCrashFix(bool on)
{
    if (!s.clampStub && !s.limitStub) return;
    const uint8_t v = on ? 1 : 0;
    if (g_shared.on != v) {
        g_shared.on = v;
        Log("[nomonitor] NoMonitorCrashFix %s", on ? "on" : "off (the game's unchecked reads)");
    }
}

void LogNoMonitorCrashFixStats()
{
    if (!s.clampStub && !s.limitStub) return;
    const uint64_t c = g_shared.clampSkips, l = g_shared.limitPrimary;
    if (c == s.clampLogged && l == s.limitLogged) return;
    Log("[nomonitor] no monitor at the index the game asked for: window clamp left out %llu time(s), windowed resolution limit "
        "taken from the primary display %llu time(s) (Windows listed no monitor then)",
        static_cast<unsigned long long>(c), static_cast<unsigned long long>(l));
    s.clampLogged = c;
    s.limitLogged = l;
}

bool NoMonitorCrashFixInfo(NoMonitorInfo* out)
{
    if (!s.clampStub && !s.limitStub) return false;
    out->clampSite = s.clampSite;
    out->clampStub = s.clampStub;
    out->limitSite = s.limitSite;
    out->limitStub = s.limitStub;
    out->shared = &g_shared;
    out->on = g_shared.on != 0;
    out->clampSkips = g_shared.clampSkips;
    out->limitPrimary = g_shared.limitPrimary;
    return true;
}


}  // namespace opf
