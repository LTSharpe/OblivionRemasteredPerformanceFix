// MonitorNativeCache's registry part (S-071; dmskip 2026-12-10): every present monitor device's id and every value of
// its device registry key, as bytes. The engine reads a monitor's EDID from there (the first value named EDID, with
// buffers it does not reset between values, so every value's name and size can matter), plus the values of its
// EDID_OVERRIDE subkey (an EDID override from a monitor INF or a tool: Windows' preferred mode follows it, the raw EDID
// value does not change); a kept preferred mode is used only while these bytes are unchanged. Empty = not all of it could
// be read (a device or value limit reached, a key that does not open, a value that does not fit, more than 256 KB): then
// Windows is asked (also when a device id cannot be read, #84). Not in it (untested whether it would add anything): a
// monitor's last-arrival time.

#include "common.h"

#include <cfgmgr32.h>
#include <setupapi.h>

#include <cwchar>
#include <vector>

#include <initguid.h>  // defines the names of the next header here
#include <devguid.h>   // GUID_DEVCLASS_MONITOR

namespace opf {
namespace {

void Put(std::vector<uint8_t>& o, const void* p, size_t n)
{
    const auto* b = static_cast<const uint8_t*>(p);
    o.insert(o.end(), b, b + n);
}
template <class T>
void PutV(std::vector<uint8_t>& o, const T& v)
{
    Put(o, &v, sizeof v);
}
void PutStr(std::vector<uint8_t>& o, const wchar_t* s, size_t cap)
{
    const uint32_t n = static_cast<uint32_t>(wcsnlen(s, cap));
    PutV(o, n);
    Put(o, s, n * sizeof(wchar_t));
}

// The DLL links kernel32 only: setupapi / advapi32 functions by name.
struct RegApis {
    using ClassDevsFn = HDEVINFO(WINAPI*)(const GUID*, PCWSTR, HWND, DWORD, HDEVINFO, PCWSTR, PVOID);
    using EnumInfoFn = BOOL(WINAPI*)(HDEVINFO, DWORD, PSP_DEVINFO_DATA);
    using OpenKeyFn = HKEY(WINAPI*)(HDEVINFO, PSP_DEVINFO_DATA, DWORD, DWORD, DWORD, REGSAM);
    using DestroyFn = BOOL(WINAPI*)(HDEVINFO);
    using DeviceIdFn = CONFIGRET(WINAPI*)(DEVINST, PWSTR, ULONG, ULONG);
    ClassDevsFn classDevs = nullptr;
    EnumInfoFn enumInfo = nullptr;
    OpenKeyFn openKey = nullptr;
    DestroyFn destroy = nullptr;
    DeviceIdFn deviceId = nullptr;
    decltype(&::RegEnumValueW) enumValue = nullptr;
    decltype(&::RegCloseKey) closeKey = nullptr;
    decltype(&::RegOpenKeyExW) openSubKey = nullptr;
    bool ok = false;
};

HMODULE Module(const wchar_t* name)
{
    HMODULE m = GetModuleHandleW(name);
    return m ? m : LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
}

const RegApis& Apis()
{
    static const RegApis a = [] {
        RegApis r;
        if (const HMODULE setup = Module(L"setupapi.dll")) {
            r.classDevs = reinterpret_cast<RegApis::ClassDevsFn>(GetProcAddress(setup, "SetupDiGetClassDevsExW"));
            r.enumInfo = reinterpret_cast<RegApis::EnumInfoFn>(GetProcAddress(setup, "SetupDiEnumDeviceInfo"));
            r.openKey = reinterpret_cast<RegApis::OpenKeyFn>(GetProcAddress(setup, "SetupDiOpenDevRegKey"));
            r.destroy = reinterpret_cast<RegApis::DestroyFn>(GetProcAddress(setup, "SetupDiDestroyDeviceInfoList"));
            r.deviceId = reinterpret_cast<RegApis::DeviceIdFn>(GetProcAddress(setup, "CM_Get_Device_IDW"));
        }
        if (const HMODULE adv = Module(L"advapi32.dll")) {
            r.enumValue = reinterpret_cast<decltype(r.enumValue)>(GetProcAddress(adv, "RegEnumValueW"));
            r.closeKey = reinterpret_cast<decltype(r.closeKey)>(GetProcAddress(adv, "RegCloseKey"));
            r.openSubKey = reinterpret_cast<decltype(r.openSubKey)>(GetProcAddress(adv, "RegOpenKeyExW"));
        }
        r.ok = r.classDevs && r.enumInfo && r.openKey && r.destroy && r.deviceId && r.enumValue && r.closeKey && r.openSubKey;
        return r;
    }();
    return a;
}

constexpr size_t kMaxBytes = 256 * 1024;

RegApis g_testApis;  // self-test fakes (MonitorRegistryTestSetup); used while g_testApis.ok

// Every value of an open key (false: not all read)
bool PutValues(std::vector<uint8_t>& o, const RegApis& a, HKEY key)
{
    for (DWORD v = 0; v < 64; ++v) {
        wchar_t name[512];
        uint8_t data[4096];
        DWORD nameLen = 512, dataLen = sizeof data, type = 0;
        const LONG r = a.enumValue(key, v, name, &nameLen, nullptr, &type, data, &dataLen);
        PutV(o, r);
        if (r == ERROR_NO_MORE_ITEMS) return true;
        if (r != ERROR_SUCCESS) return false;  // e.g. a value larger than the buffer: its bytes would not be in the key
        PutV(o, nameLen);
        PutV(o, type);
        PutV(o, dataLen);
        PutStr(o, name, nameLen < 512 ? nameLen : 511);
        Put(o, data, dataLen <= sizeof data ? dataLen : sizeof data);
        if (o.size() > kMaxBytes) return false;
    }
    return false;  // 64 values: more not read
}

}  // namespace

void SampleMonitorRegistry(std::vector<uint8_t>& o)
{
    o.clear();
    const RegApis& a = g_testApis.ok ? g_testApis : Apis();
    if (!a.ok) return;
    const HDEVINFO di = a.classDevs(&GUID_DEVCLASS_MONITOR, nullptr, nullptr, DIGCF_PRESENT, nullptr, nullptr, nullptr);
    if (!di || di == INVALID_HANDLE_VALUE) return;
    bool complete = false;
    for (DWORD idx = 0; idx < 64 && o.size() <= kMaxBytes; ++idx) {
        SP_DEVINFO_DATA d{};
        d.cbSize = sizeof d;
        if (!a.enumInfo(di, idx, &d)) {
            const DWORD e = GetLastError();
            PutV(o, e);
            complete = e == ERROR_NO_MORE_ITEMS;  // the only complete end (64 devices or 256 KB: not all read)
            break;
        }
        wchar_t id[MAX_DEVICE_ID_LEN] = {};
        const CONFIGRET cr = a.deviceId(d.DevInst, id, MAX_DEVICE_ID_LEN, 0);
        if (cr != CR_SUCCESS) break;  // no device id: not all read (#84: two equal failures must not make an equal key)
        PutV(o, cr);
        PutStr(o, id, MAX_DEVICE_ID_LEN);
        const HKEY key = a.openKey(di, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (!key || key == INVALID_HANDLE_VALUE) break;  // not all read
        bool ok = PutValues(o, a, key);
        HKEY over = nullptr;
        const LONG ro = ok ? a.openSubKey(key, L"EDID_OVERRIDE", 0, KEY_READ, &over) : ERROR_SUCCESS;
        if (ok) {
            PutV(o, ro);
            if (ro == ERROR_SUCCESS) {
                ok = PutValues(o, a, over);
                a.closeKey(over);
            } else if (ro != ERROR_FILE_NOT_FOUND) {
                ok = false;  // there but unreadable
            }
        }
        a.closeKey(key);
        if (!ok) break;
    }
    a.destroy(di);
    if (!complete || o.size() > kMaxBytes) o.clear();  // not all of it read: no key
}

void MonitorRegistryTestSetup(void* classDevs, void* enumInfo, void* openKey, void* destroy, void* deviceId, void* enumValue,
                              void* closeKey, void* openSubKey)
{
    RegApis r;
    r.classDevs = reinterpret_cast<RegApis::ClassDevsFn>(classDevs);
    r.enumInfo = reinterpret_cast<RegApis::EnumInfoFn>(enumInfo);
    r.openKey = reinterpret_cast<RegApis::OpenKeyFn>(openKey);
    r.destroy = reinterpret_cast<RegApis::DestroyFn>(destroy);
    r.deviceId = reinterpret_cast<RegApis::DeviceIdFn>(deviceId);
    r.enumValue = reinterpret_cast<decltype(r.enumValue)>(enumValue);
    r.closeKey = reinterpret_cast<decltype(r.closeKey)>(closeKey);
    r.openSubKey = reinterpret_cast<decltype(r.openSubKey)>(openSubKey);
    r.ok = r.classDevs && r.enumInfo && r.openKey && r.destroy && r.deviceId && r.enumValue && r.closeKey && r.openSubKey;
    g_testApis = r;  // all nullptr: the real functions again
}

}  // namespace opf
