// MonitorNativeCache self-test, included by selftest.cpp: MonitorNativeFromWindows' preferred-mode look-up with fake
// display-config functions (kept on an equal key; asked again when the adapter, target, resolution, refresh rate, monitor
// name record or registry data changes, or when a key part cannot be read; mode 0 always asks; mode 2 asks and reports a
// changed answer), then the real functions on this PC (same answer kept, and how long each costs), and whether a successful
// SetupDiGetClassDevsExW clears a stale "no more items" last error (the stock EDID loop's precondition).
#pragma once
#include <initguid.h>  // defines the names of the next header here
#include <devguid.h>   // GUID_DEVCLASS_MONITOR
#undef INITGUID

#include <cfgmgr32.h>
#include <setupapi.h>

namespace nmc {

struct Fake {
    LUID luid{7, 0};
    UINT32 tid = 0x1100;
    UINT32 resW = 3840, hz = 60000;
    UINT16 prod = 0xC323;
    uint32_t edid = 0xABCD;
    uint32_t pw = 3840, ph = 2160;
    bool nameFail = false, regEmpty = false, queryFail = false, prefFail = false, two = false;
    int prefCalls = 0;
};
inline Fake g_f;

inline LONG WINAPI Sizes(UINT32, UINT32* np, UINT32* nm)
{
    *np = g_f.two ? 2 : 1;
    *nm = g_f.two ? 4 : 2;
    return ERROR_SUCCESS;
}

inline LONG WINAPI Query(UINT32, UINT32* np, DISPLAYCONFIG_PATH_INFO* paths, UINT32* nm, DISPLAYCONFIG_MODE_INFO* modes, DISPLAYCONFIG_TOPOLOGY_ID*)
{
    if (g_f.queryFail) return ERROR_GEN_FAILURE;
    *np = g_f.two ? 2 : 1;
    *nm = g_f.two ? 4 : 2;
    if (g_f.two) {  // a second monitor right of the first: target 0x2200, source 1, modes 2 / 3
        paths[1].sourceInfo.adapterId = g_f.luid;
        paths[1].sourceInfo.id = 1;
        paths[1].sourceInfo.modeInfoIdx = 2;
        paths[1].targetInfo.adapterId = g_f.luid;
        paths[1].targetInfo.id = 0x2200;
        paths[1].targetInfo.modeInfoIdx = 3;
        modes[2].infoType = DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE;
        modes[2].sourceMode.width = 2560;
        modes[2].sourceMode.position = POINTL{3840, 0};
        modes[3].infoType = DISPLAYCONFIG_MODE_INFO_TYPE_TARGET;
    }
    paths[0].sourceInfo.adapterId = g_f.luid;
    paths[0].sourceInfo.id = 0;
    paths[0].sourceInfo.modeInfoIdx = 0;
    paths[0].targetInfo.adapterId = g_f.luid;
    paths[0].targetInfo.id = g_f.tid;
    paths[0].targetInfo.modeInfoIdx = 1;
    modes[0].infoType = DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE;
    modes[0].sourceMode.width = g_f.resW;
    modes[0].sourceMode.position = POINTL{0, 0};
    modes[1].infoType = DISPLAYCONFIG_MODE_INFO_TYPE_TARGET;
    modes[1].targetMode.targetVideoSignalInfo.vSyncFreq.Numerator = g_f.hz;
    return ERROR_SUCCESS;
}

inline LONG WINAPI Info(DISPLAYCONFIG_DEVICE_INFO_HEADER* h)
{
    if (h->type == DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME) {
        if (g_f.nameFail) return ERROR_GEN_FAILURE;
        auto* n = reinterpret_cast<DISPLAYCONFIG_TARGET_DEVICE_NAME*>(h);
        n->edidProductCodeId = g_f.prod;
        wcscpy_s(n->monitorDevicePath, L"\\\\?\\DISPLAY#FAKE#1");
        return ERROR_SUCCESS;
    }
    if (h->type == DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_PREFERRED_MODE) {
        ++g_f.prefCalls;
        if (g_f.prefFail) return ERROR_GEN_FAILURE;
        auto* p = reinterpret_cast<DISPLAYCONFIG_TARGET_PREFERRED_MODE*>(h);
        const bool second = h->id == 0x2200;
        p->width = second ? 2560 : g_f.pw;
        p->height = second ? 1440 : g_f.ph;
        return ERROR_SUCCESS;
    }
    return ERROR_INVALID_PARAMETER;
}

inline void Registry(std::vector<uint8_t>& out)
{
    out.clear();
    if (g_f.regEmpty) return;
    const auto* b = reinterpret_cast<const uint8_t*>(&g_f.edid);
    out.assign(b, b + sizeof g_f.edid);
}

// a fake GetMonitorsInfo: leaves the array as built and a last error of its own
inline void WINAPI FakeGetMonitorsInfo(void*) { SetLastError(0x1234); }

inline void Run()
{
    using namespace opf;
    int fail = 0;
    MonitorNativeCacheTestSetup(reinterpret_cast<void*>(&Sizes), reinterpret_cast<void*>(&Query), reinterpret_cast<void*>(&Info),
                                reinterpret_cast<void*>(&Registry));
    g_f = {};
    // asks: true = Windows' preferred-mode function must be called, false = the kept answer
    auto look = [&](bool asks, int bit) {
        const int before = g_f.prefCalls;
        uint32_t w = 0, h = 0;
        const bool ok = MonitorNativeCacheTestPreferred(0, 0, &w, &h);
        if (!ok || w != g_f.pw || h != g_f.ph) fail |= bit | 0x40000000;
        if ((g_f.prefCalls != before) != asks) fail |= bit;
    };
    SetMonitorNativeCache(0);
    look(true, 1);
    look(true, 1);  // off: every look-up asks
    SetMonitorNativeCache(1);
    look(true, 2);
    look(false, 2);
    look(false, 2);
    auto flip = [&](auto&& change, int bit) {
        change();
        look(true, bit);
        look(false, bit);
    };
    flip([] { g_f.luid.LowPart = 8; }, 0x4);   // driver restart: new adapter LUID
    flip([] { g_f.tid = 0x1101; }, 0x8);       // another target (connector)
    flip([] { g_f.resW = 2560; }, 0x10);       // resolution change
    flip([] { g_f.hz = 120000; }, 0x20);       // refresh rate change
    flip([] { g_f.prod = 0x1234; }, 0x40);     // another monitor on the connector
    flip([] { g_f.edid = 0x1111; }, 0x80);     // a monitor's registry data changed
    g_f.nameFail = true;                       // no monitor name record: always ask
    look(true, 0x100);
    look(true, 0x100);
    g_f.nameFail = false;
    look(false, 0x100);  // the earlier key still holds the answer (nothing was stored while unkeyed)
    g_f.regEmpty = true;                       // no registry data: always ask
    look(true, 0x200);
    look(true, 0x200);
    g_f.regEmpty = false;
    {
        uint32_t w = 0, h = 0;
        if (MonitorNativeCacheTestPreferred(100, 0, &w, &h)) fail |= 0x400;  // no monitor at that position
    }
    // verify: asks every time; an answer that changed under the same key is reported, Windows' new answer is used
    MonitorNativeCacheStatsOut s{};
    MonitorNativeCacheStats(&s);
    const uint64_t v0 = s.verified, m0 = s.mismatch;
    SetMonitorNativeCache(2);
    look(true, 0x800);
    g_f.pw = 5120;
    look(true, 0x800);
    MonitorNativeCacheStats(&s);
    if (s.verified != v0 + 1 || s.mismatch != m0 + 1) fail |= 0x1000;
    SetMonitorNativeCache(1);
    look(false, 0x2000);  // the verify run stored Windows' new answer
    SetMonitorNativeCache(0);
    look(true, 0x4000);
    SetMonitorNativeCache(1);
    look(true, 0x4000);  // switched off cleared the kept answers
    Check(fail == 0, "MonitorNativeCache: kept on an equal key; asked again on a new adapter LUID, target, resolution, refresh rate, "
                     "monitor name record or registry data, and when a key part is missing; off asks every time; verify reports a "
                     "changed answer and uses Windows'");
    if (fail) printf("    failed checks (bits): 0x%X\n", fail);

    // more fakes (review 2026-12-10): mode list in the key, two monitors, failures, eviction, the correction, last error
    int fail2 = 0;
    MonitorNativeCacheTestSetup(reinterpret_cast<void*>(&Sizes), reinterpret_cast<void*>(&Query), reinterpret_cast<void*>(&Info),
                                reinterpret_cast<void*>(&Registry));
    g_f = {};
    SetMonitorNativeCache(1);
    auto look2 = [&](int32_t x, bool asks, uint32_t ew, uint32_t eh, int bit, const uint8_t* list = nullptr, size_t bytes = 0) {
        const int before = g_f.prefCalls;
        uint32_t w = 0, h = 0;
        const bool ok = MonitorNativeCacheTestPreferred(x, 0, &w, &h, list, bytes);
        if (!ok || w != ew || h != eh || (g_f.prefCalls != before) != asks) fail2 |= bit;
    };
    const uint32_t listA[4] = {3840, 2160, 2560, 1440}, listB[4] = {3840, 2160, 1920, 1080};
    look2(0, true, 3840, 2160, 0x1, reinterpret_cast<const uint8_t*>(listA), 16);
    look2(0, false, 3840, 2160, 0x1, reinterpret_cast<const uint8_t*>(listA), 16);
    look2(0, true, 3840, 2160, 0x1, reinterpret_cast<const uint8_t*>(listB), 16);  // another mode list: asked again
    g_f.two = true;  // two monitors: one answer each, no cross-hit (the first one's path set changed: asked again)
    look2(0, true, 3840, 2160, 0x2);
    look2(3840, true, 2560, 1440, 0x2);
    look2(0, false, 3840, 2160, 0x2);
    look2(3840, false, 2560, 1440, 0x2);
    g_f.two = false;
    {
        const size_t e0 = MonitorNativeCacheTestEntries();
        g_f.prefFail = true;  // Windows fails: false, nothing kept
        uint32_t w = 0, h = 0;
        g_f.resW = 1111;
        if (MonitorNativeCacheTestPreferred(0, 0, &w, &h) || MonitorNativeCacheTestEntries() != e0) fail2 |= 0x4;
        g_f.prefFail = false;
        g_f.queryFail = true;  // QueryDisplayConfig fails: false, Windows' preferred mode not asked
        const int before = g_f.prefCalls;
        if (MonitorNativeCacheTestPreferred(0, 0, &w, &h) || g_f.prefCalls != before) fail2 |= 0x8;
        g_f.queryFail = false;
    }
    for (UINT32 k = 0; k < 17; ++k) {  // 17 keys: the first is dropped, the last 16 kept
        g_f.resW = 2000 + k;
        look2(0, true, 3840, 2160, 0x10);
    }
    if (MonitorNativeCacheTestEntries() != 16) fail2 |= 0x20;
    g_f.resW = 2016;
    look2(0, false, 3840, 2160, 0x20);
    g_f.resW = 2000;
    look2(0, true, 3840, 2160, 0x20);  // evicted: asked again
    {
        // the redirected call with a kept answer: native 3440x1440 from the EDID, Windows 3840x2160 (listed) -> corrected
        // both times; the thread's last error is what GetMonitorsInfo left
        g_f = {};
        alignas(8) uint8_t info[0x68] = {};
        int32_t res[4] = {3440, 1440, 3840, 2160};
        auto build = [&] {
            const int32_t nw = 3440, nh = 1440, zero = 0;
            memcpy(info + 0x20, &nw, 4);
            memcpy(info + 0x24, &nh, 4);
            memcpy(info + 0x30, &zero, 4);
            memcpy(info + 0x34, &zero, 4);
            uint8_t* rp = reinterpret_cast<uint8_t*>(res);
            const int32_t two = 2;
            memcpy(info + 0x58, &rp, sizeof rp);
            memcpy(info + 0x60, &two, 4);
            memcpy(info + 0x64, &two, 4);
        };
        struct { uint8_t* data; int32_t num, max; } arr{info, 1, 1};
        for (int k = 0; k < 2; ++k) {
            build();
            const int before = g_f.prefCalls;
            SetLastError(0);
            MonitorNativeCacheTestHook(reinterpret_cast<void*>(&FakeGetMonitorsInfo), &arr);
            const DWORD le = GetLastError();
            int32_t w, h;
            memcpy(&w, info + 0x20, 4);
            memcpy(&h, info + 0x24, 4);
            if (w != 3840 || h != 2160) fail2 |= 0x40;
            if ((g_f.prefCalls != before) != (k == 0)) fail2 |= 0x80;
            if (le != 0x1234) fail2 |= 0x100;
        }
    }
    Check(fail2 == 0, "MonitorNativeCache: mode list in the key; two monitors kept apart; a failed Windows query keeps nothing; "
                      "the oldest of 17 keys dropped; the redirected call corrects with a kept answer and leaves GetMonitorsInfo's "
                      "last error");
    if (fail2) printf("    failed checks (bits): 0x%X\n", fail2);
    SetMonitorNativeCache(0);

    // the real functions on this PC: the primary monitor at 0,0
    MonitorNativeCacheTestSetup(nullptr, nullptr, nullptr, nullptr);
    SetMonitorNativeCache(1);
    LARGE_INTEGER f, t0, t1, t2;
    QueryPerformanceFrequency(&f);
    uint32_t w1 = 0, h1 = 0, w2 = 0, h2 = 0;
    QueryPerformanceCounter(&t0);
    const bool ok1 = MonitorNativeCacheTestPreferred(0, 0, &w1, &h1);
    QueryPerformanceCounter(&t1);
    bool ok2 = MonitorNativeCacheTestPreferred(0, 0, &w2, &h2);
    QueryPerformanceCounter(&t2);
    const double ms1 = 1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(f.QuadPart);
    double ms2 = 1000.0 * static_cast<double>(t2.QuadPart - t1.QuadPart) / static_cast<double>(f.QuadPart);
    for (int k = 0; k < 4; ++k) {  // the best of five kept look-ups (a loaded PC can stall one)
        uint32_t w4 = 0, h4 = 0;
        QueryPerformanceCounter(&t1);
        ok2 = MonitorNativeCacheTestPreferred(0, 0, &w4, &h4) && ok2 && w4 == w2 && h4 == h2;
        QueryPerformanceCounter(&t2);
        const double m = 1000.0 * static_cast<double>(t2.QuadPart - t1.QuadPart) / static_cast<double>(f.QuadPart);
        if (m < ms2) ms2 = m;
    }
    printf("    real preferred mode at 0,0: %ux%u first look-up %.3f ms (asks Windows), second %.3f ms (kept)\n", w1, h1, ms1, ms2);
    MonitorNativeCacheStats(&s);
    Check(!ok1 || (ok2 && w1 == w2 && h1 == h2 && s.kept == 5 && ms2 < ms1 / 4),
          "MonitorNativeCache: on this PC the kept look-ups are the same answer and (best of five) < a quarter of asking Windows");
    SetMonitorNativeCache(2);
    uint32_t w3 = 0, h3 = 0;
    MonitorNativeCacheTestPreferred(0, 0, &w3, &h3);
    MonitorNativeCacheStats(&s);
    Check(!ok1 || (s.mismatch == 0 && s.verified == 1), "MonitorNativeCache: verify on this PC: Windows' answer equals the kept one");
    SetMonitorNativeCache(0);

    // does a successful SetupDiGetClassDevsExW clear a stale ERROR_NO_MORE_ITEMS? (the stock EDID loop tests GetLastError)
    if (const HMODULE setup = LoadLibraryExW(L"setupapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        using ClassDevsFn = void*(WINAPI*)(const GUID*, PCWSTR, HWND, DWORD, void*, PCWSTR, PVOID);
        using DestroyFn = BOOL(WINAPI*)(void*);
        const auto cd = reinterpret_cast<ClassDevsFn>(GetProcAddress(setup, "SetupDiGetClassDevsExW"));
        const auto ds = reinterpret_cast<DestroyFn>(GetProcAddress(setup, "SetupDiDestroyDeviceInfoList"));
        if (cd && ds) {
            SetLastError(ERROR_NO_MORE_ITEMS);
            void* const di = cd(&GUID_DEVCLASS_MONITOR, nullptr, nullptr, 0x2 /* DIGCF_PRESENT */, nullptr, nullptr, nullptr);
            const DWORD after = GetLastError();
            if (di && di != INVALID_HANDLE_VALUE) ds(di);
            printf("    SetupDiGetClassDevsExW success with a stale ERROR_NO_MORE_ITEMS before: last error after = %lu\n", after);
            Check(after != ERROR_NO_MORE_ITEMS, "stock EDID loop precondition: a successful SetupDiGetClassDevsExW clears a stale "
                                                "ERROR_NO_MORE_ITEMS (so no caller's last error can drop a monitor)");
        }
        FreeLibrary(setup);
    }
}

// The registry part with fake setupapi / cfgmgr32 / advapi32 calls (#84, MikalaiKryvusha): one monitor device with an EDID
// value; a readable device id gives the same non-empty bytes twice; a failed device id gives no bytes (no key: Windows is
// asked), also on the second identical failure, so no kept answer can be reused on it.
namespace reg {
inline CONFIGRET g_idResult = CR_SUCCESS;
inline int g_idCalls = 0;
inline HDEVINFO WINAPI ClassDevs(const GUID*, PCWSTR, HWND, DWORD, HDEVINFO, PCWSTR, PVOID) { return reinterpret_cast<HDEVINFO>(0x10); }
inline BOOL WINAPI EnumInfo(HDEVINFO, DWORD i, PSP_DEVINFO_DATA d)
{
    if (i >= 1) {
        SetLastError(ERROR_NO_MORE_ITEMS);
        return FALSE;
    }
    d->DevInst = 0x77;
    return TRUE;
}
inline HKEY WINAPI OpenKey(HDEVINFO, PSP_DEVINFO_DATA, DWORD, DWORD, DWORD, REGSAM) { return reinterpret_cast<HKEY>(0x20); }
inline BOOL WINAPI Destroy(HDEVINFO) { return TRUE; }
inline CONFIGRET WINAPI DeviceId(DEVINST, PWSTR id, ULONG n, ULONG)
{
    ++g_idCalls;
    if (g_idResult == CR_SUCCESS) wcsncpy_s(id, n, L"DISPLAY\\ABC1234\\5&1&UID256", _TRUNCATE);
    return g_idResult;
}
inline LSTATUS WINAPI EnumValue(HKEY, DWORD i, LPWSTR name, LPDWORD nameLen, LPDWORD, LPDWORD type, LPBYTE data, LPDWORD dataLen)
{
    if (i >= 1) return ERROR_NO_MORE_ITEMS;
    wcsncpy_s(name, *nameLen, L"EDID", _TRUNCATE);
    *nameLen = 4;
    *type = REG_BINARY;
    for (DWORD k = 0; k < 128 && k < *dataLen; ++k) data[k] = static_cast<BYTE>(k * 7);
    *dataLen = 128;
    return ERROR_SUCCESS;
}
inline LSTATUS WINAPI CloseKey(HKEY) { return ERROR_SUCCESS; }
inline LSTATUS WINAPI OpenSubKey(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY) { return ERROR_FILE_NOT_FOUND; }
}  // namespace reg

inline void RegistryRun()
{
    MonitorRegistryTestSetup(reinterpret_cast<void*>(&reg::ClassDevs), reinterpret_cast<void*>(&reg::EnumInfo),
                             reinterpret_cast<void*>(&reg::OpenKey), reinterpret_cast<void*>(&reg::Destroy),
                             reinterpret_cast<void*>(&reg::DeviceId), reinterpret_cast<void*>(&reg::EnumValue),
                             reinterpret_cast<void*>(&reg::CloseKey), reinterpret_cast<void*>(&reg::OpenSubKey));
    std::vector<uint8_t> a, b, c, d;
    reg::g_idResult = CR_SUCCESS;
    SampleMonitorRegistry(a);
    SampleMonitorRegistry(b);
    reg::g_idResult = CR_FAILURE;
    SampleMonitorRegistry(c);
    SampleMonitorRegistry(d);
    reg::g_idResult = CR_SUCCESS;
    MonitorRegistryTestSetup(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    Check(!a.empty() && a == b && reg::g_idCalls == 4,
          "MonitorNativeCache registry part (fakes): a readable device id and EDID give the same non-empty bytes twice");
    Check(c.empty() && d.empty(),
          "MonitorNativeCache registry part (fakes): a failed device id gives no bytes (no key, Windows asked), also on a second "
          "identical failure (#84)");
    if (a.empty() || c.size() || d.size()) printf("    bytes: ok %zu/%zu, failed id %zu/%zu\n", a.size(), b.size(), c.size(), d.size());
}

}  // namespace nmc
