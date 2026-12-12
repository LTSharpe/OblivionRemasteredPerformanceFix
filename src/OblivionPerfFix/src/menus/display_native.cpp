// MonitorNativeFromWindows and FullscreenAllResolutions (game bug; MonitorNativeFromWindows on, FullscreenAllResolutions off by default): the Graphics
// page's Display Resolution list for monitors whose EDID does not hold their real native resolution, and a fullscreen
// list with every mode Windows offers.
//
// The engine reads each monitor's native resolution from its EDID's first detailed timing (GetMonitorsInfo, exe+0x1172DB0,
// parses the registry EDID). A detailed timing cannot hold a width above 4095, so monitors wider than that put a smaller
// timing there and the real one in an extension block. On an Alienware AW3926QW (5120x2160) the first timing
// is 3440x1440 (registry EDID, read 2026-10-27), and the engine takes 3440x1440 as native. The game then lists, from that
// value (FUN exe+0x31AB020, called by the page's resolution list exe+0x48EFAC0):
// - borderless: only the native value (the window itself still covers the desktop: 5120x2160 measured);
// - fullscreen: the monitor's modes with exactly the native aspect ratio (1e-8 tolerance) and no wider than native,
//   so only 3440x1440.
//
// MonitorNativeFromWindows: GetMonitorsInfo's one call (in FDisplayMetrics::RebuildDisplayMetrics, exe+0x11840B5) goes
// to a stub that runs it and then sets each monitor's native width and height (FMonitorInfo +0x20 / +0x24) to the mode
// Windows calls the monitor's preferred one (QueryDisplayConfig + DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_PREFERRED_MODE,
// the monitor matched by its desktop position, FMonitorInfo's DisplayRect at +0x30). Only when that mode is one of the
// monitor's own modes (its resolution list at +0x58) and differs from the EDID value; anything else is left as it is.
// FullscreenAllResolutions: the fullscreen filter's "not fullscreen: skip" branch (exe+0x31AB49E, jnz) becomes a jump,
// so fullscreen lists every mode of the monitor at least the engine's minimum height (720), sorted, as windowed does
// before its own size limit. Other aspect ratios are then shown by the display or the graphics driver's scaling.
//
// What changes: the resolution lists and the borderless value the Graphics page shows (and so what the player can pick).
// Nothing else. Installed at start-up only, on in the shipped ini.
#include "common.h"

#include <atomic>
#include <cstring>
#include <memory>
#include <vector>

namespace opf {
namespace {

// FDisplayMetrics::RebuildDisplayMetrics, around GetMonitorsInfo's call (exe+0x11840B5):
//   B9 4F 00 00 00 mov ecx,4Fh / 89 47 30 mov [rdi+30h],eax / FF 15 call [GetSystemMetrics] / 03 47 2C add eax,[rdi+2Ch] /
//   48 8D 4F 08 lea rcx,[rdi+8] (&MonitorInfo) / 89 47 34 mov [rdi+34h],eax / E8 call GetMonitorsInfo /
//   0F 57 C0 xorps / 0F 57 C9 xorps / 0F 11 47 40 movups [rdi+40h]
constexpr char kCallSite[] =
    "B9 4F 00 00 00 89 47 30 FF 15 ?? ?? ?? ?? 03 47 2C 48 8D 4F 08 89 47 34 E8 ?? ?? ?? ?? 0F 57 C0 0F 57 C9 0F 11 47 40";
constexpr size_t kCall = 24;
// GetMonitorsInfo's entry: it references the string "EDID" (DisplayModeCache finds it the same way); checked by the
// call target lying in .text and the first bytes being a prologue (48 89 / 40 55 / 48 8B C4).

// The fullscreen filter (exe+0x31AB49C): test eax,eax (the window mode) / jnz end / mov eax,[rsp+native height] /
// test eax,eax / jle end / mov ebp,[rsi+8] / movd xmm6,r12d (native width) / movd xmm0,eax / cvtdq2ps xmm6,xmm6
constexpr char kFilter[] =
    "85 C0 0F 85 ?? ?? ?? ?? 8B 84 24 ?? ?? ?? ?? 85 C0 0F 8E ?? ?? ?? ?? 8B 6E 08 66 41 0F 6E F4 66 0F 6E C0 0F 5B F6";
constexpr size_t kFilterJnz = 2, kFilterJle = 17;

// FMonitorInfo (UE 5.3 plus the game's resolution list), 0x68 bytes
constexpr size_t kInfoStride = 0x68, kNativeW = 0x20, kNativeH = 0x24, kDisplayRect = 0x30, kResolutions = 0x58;

using GetMonitorsInfoFn = void (*)(void* monitors);

struct TArr {
    uint8_t* data;
    int32_t num, max;
};

GetMonitorsInfoFn g_getMonitorsInfo = nullptr;
uint8_t* g_callSite = nullptr;
uint8_t* g_filter = nullptr;
bool g_nativeInstalled = false, g_allInstalled = false;
std::atomic<long> g_corrected{0};  // game thread writes, the monitor thread logs
long g_correctedLogged = 0;
int g_loggedW = 0, g_loggedH = 0;

bool Fail(const char* what, const char* why)
{
    Log("[display] %s: %s not installed", why, what);
    return false;
}

// ---- MonitorNativeCache (dmskip 2026-12-10, S-071): Windows' preferred mode per display target, kept ----
// DisplayConfigGetDeviceInfo(GET_TARGET_PREFERRED_MODE) takes ~6.5 ms per call (dev PC, 2026-12-10) and runs once per
// monitor in every display metrics rebuild (the Graphics page, ~29 at start-up, display changes). The answer is kept per
// target with a key of everything it can depend on: the whole display path (adapter LUIDs: a driver restart, e.g. to apply
// an EDID override, gives new ones; target and source ids, connector, refresh rate, scaling, rotation, availability), the
// path's source and target modes (any resolution or refresh change), the target's monitor name record (GET_TARGET_NAME:
// device path, EDID manufacturer / product ids, connector instance: another monitor on the connector) and every monitor
// device's registry values including its EDID (a monitor that changes its EDID). Any difference, any failure: a fresh
// query, as before. 0 = always query; 1 = keep; 2 (lab) = query every time and compare with the kept answer.

using SizesFn = LONG(WINAPI*)(UINT32, UINT32*, UINT32*);
using QueryFn = LONG(WINAPI*)(UINT32, UINT32*, DISPLAYCONFIG_PATH_INFO*, UINT32*, DISPLAYCONFIG_MODE_INFO*, DISPLAYCONFIG_TOPOLOGY_ID*);
using InfoFn = LONG(WINAPI*)(DISPLAYCONFIG_DEVICE_INFO_HEADER*);
using RegistryFn = void (*)(std::vector<uint8_t>& out);

struct PrefApis {
    SizesFn sizes = nullptr;
    QueryFn query = nullptr;
    InfoFn info = nullptr;
    RegistryFn registry = nullptr;
};
PrefApis g_api;
bool g_apiInit = false;
SRWLOCK g_prefLock = SRWLOCK_INIT;
std::atomic<int> g_cacheMode{0};
struct PrefEntry {
    std::vector<uint8_t> key;
    uint32_t w = 0, h = 0;
};
std::vector<PrefEntry> g_pref;  // under g_prefLock; at most 16
std::atomic<uint64_t> g_prefAsked{0}, g_prefKept{0}, g_prefQueried{0}, g_prefVerified{0}, g_prefMismatch{0};
std::atomic<uint64_t> g_queryTicks{0}, g_keyTicks{0}, g_hookCalls{0}, g_hookTicks{0};
uint64_t g_hookCallsLogged = 0;

uint64_t Qpc()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}

const PrefApis& Api()
{
    if (!g_apiInit) {
        if (const HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
            g_api.sizes = reinterpret_cast<SizesFn>(GetProcAddress(user32, "GetDisplayConfigBufferSizes"));
            g_api.query = reinterpret_cast<QueryFn>(GetProcAddress(user32, "QueryDisplayConfig"));
            g_api.info = reinterpret_cast<InfoFn>(GetProcAddress(user32, "DisplayConfigGetDeviceInfo"));
        }
        g_api.registry = &SampleMonitorRegistry;
        g_apiInit = true;
    }
    return g_api;
}

template <class T>
void Append(std::vector<uint8_t>& o, const T& v)
{
    const auto* b = reinterpret_cast<const uint8_t*>(&v);
    o.insert(o.end(), b, b + sizeof v);
}

// One GetMonitorsInfo call's look at Windows: the active paths once, the monitors' registry values once (lazily).
struct PrefContext {
    bool queried = false, ok = false, haveRegistry = false;
    UINT32 np = 0, nm = 0;
    DISPLAYCONFIG_PATH_INFO paths[64];
    DISPLAYCONFIG_MODE_INFO modes[128];
    std::vector<uint8_t> registry;
};

bool QueryPaths(PrefContext& c)
{
    if (c.queried) return c.ok;
    c.queried = true;
    const PrefApis& a = Api();
    if (!a.sizes || !a.query || !a.info) return false;
    UINT32 np = 0, nm = 0;
    if (a.sizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS || !np || np > 64 || nm > 128) return false;
    memset(c.paths, 0, sizeof c.paths);
    memset(c.modes, 0, sizeof c.modes);
    if (a.query(QDC_ONLY_ACTIVE_PATHS, &np, c.paths, &nm, c.modes, nullptr) != ERROR_SUCCESS || np > 64 || nm > 128) return false;
    c.np = np;
    c.nm = nm;
    c.ok = true;
    return true;
}

// The key of path i (false: no key could be made: query fresh, keep nothing)
bool PrefKey(PrefContext& c, UINT32 i, const uint8_t* modeList, size_t modeBytes, std::vector<uint8_t>& key)
{
    const PrefApis& a = Api();
    const DISPLAYCONFIG_PATH_INFO& p = c.paths[i];
    Append(key, p);
    // the monitor's resolution list GetMonitorsInfo just built (a driver or virtual display can change its modes alone)
    const uint64_t listBytes = modeBytes;
    Append(key, listBytes);
    if (modeBytes) key.insert(key.end(), modeList, modeList + modeBytes);
    const UINT32 sm = p.sourceInfo.modeInfoIdx, tm = p.targetInfo.modeInfoIdx;
    if (sm < c.nm) Append(key, c.modes[sm]);
    if (tm < c.nm) Append(key, c.modes[tm]);
    DISPLAYCONFIG_TARGET_DEVICE_NAME name{};
    name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
    name.header.size = sizeof name;
    name.header.adapterId = p.targetInfo.adapterId;
    name.header.id = p.targetInfo.id;
    if (a.info(&name.header) != ERROR_SUCCESS) return false;
    Append(key, name);
    if (!c.haveRegistry) {
        if (a.registry) a.registry(c.registry);
        c.haveRegistry = true;
    }
    if (c.registry.empty()) return false;
    key.insert(key.end(), c.registry.begin(), c.registry.end());
    return true;
}

bool QueryPreferred(const DISPLAYCONFIG_PATH_INFO& p, uint32_t* w, uint32_t* h)
{
    DISPLAYCONFIG_TARGET_PREFERRED_MODE pref{};
    pref.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_PREFERRED_MODE;
    pref.header.size = sizeof pref;
    pref.header.adapterId = p.targetInfo.adapterId;
    pref.header.id = p.targetInfo.id;
    const uint64_t t0 = Qpc();
    const LONG r = Api().info(&pref.header);
    g_queryTicks.fetch_add(Qpc() - t0, std::memory_order_relaxed);
    g_prefQueried.fetch_add(1, std::memory_order_relaxed);
    if (r != ERROR_SUCCESS || !pref.width || !pref.height) return false;
    *w = pref.width;
    *h = pref.height;
    return true;
}

// Windows' preferred mode of the monitor whose desktop area starts at (x, y); false if none found. modeList: the monitor's
// resolution list as GetMonitorsInfo built it ({w, h} pairs), part of the key.
bool PreferredMode(PrefContext& c, int32_t x, int32_t y, const uint8_t* modeList, size_t modeBytes, uint32_t* w, uint32_t* h)
{
    if (!QueryPaths(c)) return false;
    for (UINT32 i = 0; i < c.np; ++i) {
        const UINT32 sm = c.paths[i].sourceInfo.modeInfoIdx;
        if (sm >= c.nm || c.modes[sm].infoType != DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) continue;
        const POINTL pos = c.modes[sm].sourceMode.position;
        if (pos.x != x || pos.y != y) continue;
        g_prefAsked.fetch_add(1, std::memory_order_relaxed);
        const int mode = g_cacheMode.load(std::memory_order_relaxed);
        if (!mode) return QueryPreferred(c.paths[i], w, h);
        const uint64_t t0 = Qpc();
        std::vector<uint8_t> key;
        const bool keyed = PrefKey(c, i, modeList, modeBytes, key);
        bool found = false;
        uint32_t kw = 0, kh = 0;
        if (keyed) {
            AcquireSRWLockShared(&g_prefLock);
            for (const PrefEntry& e : g_pref)
                if (e.key == key) { found = true; kw = e.w; kh = e.h; break; }
            ReleaseSRWLockShared(&g_prefLock);
        }
        g_keyTicks.fetch_add(Qpc() - t0, std::memory_order_relaxed);
        if (found && mode == 1) {
            g_prefKept.fetch_add(1, std::memory_order_relaxed);
            *w = kw;
            *h = kh;
            return true;
        }
        if (!QueryPreferred(c.paths[i], w, h)) return false;
        if (found) {  // mode 2
            if (*w == kw && *h == kh) g_prefVerified.fetch_add(1, std::memory_order_relaxed);
            else if (g_prefMismatch.fetch_add(1, std::memory_order_relaxed) < 5)
                Log("[display] MonitorNativeCache verify: kept preferred mode %ux%u, Windows now %ux%u with the same key", kw, kh, *w, *h);
        }
        if (keyed) {
            AcquireSRWLockExclusive(&g_prefLock);
            bool replaced = false;
            for (PrefEntry& e : g_pref)
                if (e.key == key) { e.w = *w; e.h = *h; replaced = true; break; }
            if (!replaced) {
                if (g_pref.size() >= 16) g_pref.erase(g_pref.begin());
                g_pref.push_back(PrefEntry{std::move(key), *w, *h});
            }
            ReleaseSRWLockExclusive(&g_prefLock);
        }
        return true;
    }
    return false;
}

// Each monitor's native size from Windows' preferred mode (after GetMonitorsInfo).
void CorrectNative(void* monitors)
{
    auto ctx = std::make_unique<PrefContext>();
    TArr a;
    memcpy(&a, monitors, sizeof a);
    if (!a.data || a.num <= 0 || a.num > 16) return;
    for (int32_t m = 0; m < a.num; ++m) {
        uint8_t* const mi = a.data + static_cast<size_t>(m) * kInfoStride;
        int32_t nw, nh, left, top;
        memcpy(&nw, mi + kNativeW, 4);
        memcpy(&nh, mi + kNativeH, 4);
        memcpy(&left, mi + kDisplayRect, 4);
        memcpy(&top, mi + kDisplayRect + 4, 4);
        // the monitor's own modes (its resolution list: {width, height} pairs)
        TArr res;
        memcpy(&res, mi + kResolutions, sizeof res);
        const int32_t nres = res.data && res.num > 0 ? (res.num < 4096 ? res.num : 4096) : 0;
        uint32_t pw = 0, ph = 0;
        if (!PreferredMode(*ctx, left, top, res.data, static_cast<size_t>(nres) * 8, &pw, &ph) ||
            (static_cast<int32_t>(pw) == nw && static_cast<int32_t>(ph) == nh))
            continue;
        // the preferred mode must be one of them
        bool listed = false;
        for (int32_t r = 0; r < nres && !listed; ++r) {
            int32_t rw, rh;
            memcpy(&rw, res.data + static_cast<size_t>(r) * 8, 4);
            memcpy(&rh, res.data + static_cast<size_t>(r) * 8 + 4, 4);
            listed = rw == static_cast<int32_t>(pw) && rh == static_cast<int32_t>(ph);
        }
        if (!listed) continue;
        const int32_t w = static_cast<int32_t>(pw), h = static_cast<int32_t>(ph);
        memcpy(mi + kNativeW, &w, 4);
        memcpy(mi + kNativeH, &h, 4);
        ++g_corrected;
        if (g_loggedW != w || g_loggedH != h) {
            g_loggedW = w;
            g_loggedH = h;
            Log("[display] monitor %d at %d,%d: native %dx%d from its EDID, %dx%d from Windows' preferred mode: Windows' used", m,
                left, top, nw, nh, w, h);
        }
    }
}

// The stub's target: GetMonitorsInfo as the game calls it, then the correction; the thread's last error as GetMonitorsInfo
// left it (stock).
void GetMonitorsInfoHook(void* monitors)
{
    const uint64_t t0 = Qpc();
    g_getMonitorsInfo(monitors);
    const DWORD lastError = GetLastError();  // what GetMonitorsInfo left, as in the stock game
    CorrectNative(monitors);
    SetLastError(lastError);
    g_hookCalls.fetch_add(1, std::memory_order_relaxed);
    g_hookTicks.fetch_add(Qpc() - t0, std::memory_order_relaxed);
}

uint8_t* JumpStub(const void* target)
{
    uint8_t* const stub = AllocNearGame(32);
    if (!stub) return nullptr;
    memset(stub, 0xCC, 32);
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [rip+0]; dq target
    memcpy(stub, jmp, sizeof jmp);
    memcpy(stub + 6, &target, 8);
    DWORD old;
    if (!VirtualProtect(stub, 32, PAGE_EXECUTE_READ, &old)) return nullptr;
    FlushInstructionCache(GetCurrentProcess(), stub, 32);
    return stub;
}

}  // namespace

bool FindDisplayNative(DisplayNativeInfoOut* out)
{
    const GameModule& game = Game();
    const auto sites = FindAll(game.text, ParsePattern(kCallSite));
    const auto filters = FindAll(game.text, ParsePattern(kFilter));
    if (out) *out = DisplayNativeInfoOut{};
    if (sites.size() == 1) {
        uint8_t* const fn = RipTarget(sites[0] + kCall, 1, 5);
        if (game.text.Contains(fn) && out) {
            out->callSite = sites[0] + kCall;
            out->getMonitorsInfo = fn;
        }
    }
    if (filters.size() == 1 && RipTarget(filters[0] + kFilterJnz, 2, 6) == RipTarget(filters[0] + kFilterJle, 2, 6) && out)
        out->filterJump = filters[0] + kFilterJnz;
    return sites.size() == 1 || filters.size() == 1;
}

bool InstallMonitorNativeFromWindows()
{
    if (g_nativeInstalled) return true;
    DisplayNativeInfoOut i{};
    FindDisplayNative(&i);
    if (!i.callSite) return Fail("MonitorNativeFromWindows", "RebuildDisplayMetrics' GetMonitorsInfo call not found");
    uint8_t* const stub = JumpStub(reinterpret_cast<const void*>(&GetMonitorsInfoHook));
    if (!stub) return Fail("MonitorNativeFromWindows", "no memory near the game's code");
    const int64_t rel = stub - (i.callSite + 5);
    if (rel != static_cast<int32_t>(rel)) return Fail("MonitorNativeFromWindows", "the stub is out of reach");
    Api();  // the Windows functions MonitorNativeCache uses, before the first redirected call
    g_getMonitorsInfo = reinterpret_cast<GetMonitorsInfoFn>(i.getMonitorsInfo);
    uint8_t patch[5] = {0xE8, 0, 0, 0, 0};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    if (!WriteCode(i.callSite, patch)) return Fail("MonitorNativeFromWindows", "the call could not be redirected");
    g_callSite = i.callSite;
    g_nativeInstalled = true;
    Log("[display] MonitorNativeFromWindows: GetMonitorsInfo's call exe+0x%llX redirected (GetMonitorsInfo exe+0x%llX): monitors' "
        "native resolution from Windows' preferred mode",
        static_cast<unsigned long long>(i.callSite - Game().base), static_cast<unsigned long long>(i.getMonitorsInfo - Game().base));
    return true;
}

bool InstallFullscreenAllResolutions()
{
    if (g_allInstalled) return true;
    DisplayNativeInfoOut i{};
    FindDisplayNative(&i);
    if (!i.filterJump) return Fail("FullscreenAllResolutions", "the fullscreen resolution filter not found");
    // jnz rel32 (0F 85, 6 bytes) -> jmp rel32 (E9, 5 bytes) to the same end + nop
    uint8_t* const end = RipTarget(i.filterJump, 2, 6);
    const int64_t rel = end - (i.filterJump + 5);
    if (rel != static_cast<int32_t>(rel)) return Fail("FullscreenAllResolutions", "unexpected jump distance");
    uint8_t patch[6] = {0xE9, 0, 0, 0, 0, 0x90};
    const int32_t rel32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &rel32, 4);
    if (!WriteCode(i.filterJump, patch)) return Fail("FullscreenAllResolutions", "the filter could not be patched");
    g_filter = i.filterJump;
    g_allInstalled = true;
    Log("[display] FullscreenAllResolutions: the fullscreen resolution filter at exe+0x%llX skipped: every mode of the monitor is "
        "listed", static_cast<unsigned long long>(i.filterJump - Game().base));
    return true;
}

void SetMonitorNativeCache(int mode)
{
    if (mode < 0 || mode > 2) mode = 1;
    if (g_cacheMode.exchange(mode) != mode && mode == 0) {
        AcquireSRWLockExclusive(&g_prefLock);
        g_pref.clear();
        ReleaseSRWLockExclusive(&g_prefLock);
    }
}

bool MonitorNativeCacheStats(MonitorNativeCacheStatsOut* out)
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const double ms = 1000.0 / static_cast<double>(f.QuadPart);
    out->asked = g_prefAsked.load();
    out->kept = g_prefKept.load();
    out->queried = g_prefQueried.load();
    out->verified = g_prefVerified.load();
    out->mismatch = g_prefMismatch.load();
    out->hookCalls = g_hookCalls.load();
    out->queryMs = static_cast<double>(g_queryTicks.load()) * ms;
    out->keyMs = static_cast<double>(g_keyTicks.load()) * ms;
    out->hookMs = static_cast<double>(g_hookTicks.load()) * ms;
    return g_nativeInstalled;
}

void MonitorNativeCacheTestSetup(void* sizes, void* query, void* info, void* registry)
{
    g_apiInit = false;
    Api();
    if (sizes) g_api.sizes = reinterpret_cast<SizesFn>(sizes);
    if (query) g_api.query = reinterpret_cast<QueryFn>(query);
    if (info) g_api.info = reinterpret_cast<InfoFn>(info);
    if (registry) g_api.registry = reinterpret_cast<RegistryFn>(registry);
    AcquireSRWLockExclusive(&g_prefLock);
    g_pref.clear();
    ReleaseSRWLockExclusive(&g_prefLock);
    g_prefAsked = g_prefKept = g_prefQueried = g_prefVerified = g_prefMismatch = 0;
    g_queryTicks = g_keyTicks = 0;
}

bool MonitorNativeCacheTestPreferred(int32_t x, int32_t y, uint32_t* w, uint32_t* h, const uint8_t* modeList, size_t modeBytes)
{
    auto ctx = std::make_unique<PrefContext>();
    return PreferredMode(*ctx, x, y, modeList, modeBytes, w, h);
}

void MonitorNativeCacheTestHook(void* getMonitorsInfo, void* monitors)
{
    const GetMonitorsInfoFn saved = g_getMonitorsInfo;
    g_getMonitorsInfo = reinterpret_cast<GetMonitorsInfoFn>(getMonitorsInfo);
    GetMonitorsInfoHook(monitors);
    g_getMonitorsInfo = saved;
}

size_t MonitorNativeCacheTestEntries()
{
    AcquireSRWLockShared(&g_prefLock);
    const size_t n = g_pref.size();
    ReleaseSRWLockShared(&g_prefLock);
    return n;
}

void LogDisplayNativeStats()
{
    const uint64_t calls = g_hookCalls.load(std::memory_order_relaxed);
    if (g_nativeInstalled && calls != g_hookCallsLogged) {
        g_hookCallsLogged = calls;
        MonitorNativeCacheStatsOut s{};
        MonitorNativeCacheStats(&s);
        Log("[display] GetMonitorsInfo calls %llu (%.2f ms on average with the native-size correction); preferred modes asked "
            "%llu: kept %llu, from Windows %llu (%.2f ms on average), key %.3f ms on average; verified %llu, different %llu "
            "(MonitorNativeCache=%d)",
            static_cast<unsigned long long>(calls), calls ? s.hookMs / static_cast<double>(calls) : 0.0,
            static_cast<unsigned long long>(s.asked), static_cast<unsigned long long>(s.kept),
            static_cast<unsigned long long>(s.queried), s.queried ? s.queryMs / static_cast<double>(s.queried) : 0.0,
            s.asked ? s.keyMs / static_cast<double>(s.asked) : 0.0, static_cast<unsigned long long>(s.verified),
            static_cast<unsigned long long>(s.mismatch), g_cacheMode.load());
    }
    const long n = g_corrected.load(std::memory_order_relaxed);
    if (!g_nativeInstalled || n == g_correctedLogged) return;  // only when it changed (not once a minute for the session)
    g_correctedLogged = n;
    Log("[display] native resolutions corrected: %ld time(s)", n);
}

}  // namespace opf
