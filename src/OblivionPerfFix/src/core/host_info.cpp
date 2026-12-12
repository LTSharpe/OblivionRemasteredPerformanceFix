// The start-up "[host]" log line: how the game is being run (S-128). Windows version, or under Wine the Wine version, the host
// OS and the route (Proton, CrossOver, plain Wine), so a report from a Mac or Linux player identifies itself. KERNEL32 and
// ntdll only (GetEnvironmentVariableA, RtlGetVersion, wine_get_version / wine_get_host_version); nothing is written or sent.
// Only names and versions are logged, never a path (paths hold user names): see HostNameTail.
#include "common.h"

#include <cstdio>
#include <cstring>

namespace opf {

// The last path component of `text` (either slash; trailing slashes ignored), kept only if it is made of name characters
// (letters, digits, space, . _ - + ( )) and at most size-1 long; otherwise out is empty. "Z:\home\bob\Proton 9.0" -> "Proton 9.0".
void HostNameTail(const char* text, char* out, size_t size)
{
    if (!out || !size) return;
    out[0] = 0;
    if (!text) return;
    size_t end = strlen(text);
    while (end && (text[end - 1] == '/' || text[end - 1] == '\\')) --end;
    size_t begin = end;
    while (begin && text[begin - 1] != '/' && text[begin - 1] != '\\') --begin;
    if (begin == end || end - begin >= size) return;
    for (size_t i = begin; i < end; ++i) {
        const char c = text[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' ||
                        c == '_' || c == '-' || c == '+' || c == '(' || c == ')';
        if (!ok) return;
    }
    memcpy(out, text + begin, end - begin);
    out[end - begin] = 0;
}

// `text` for the log: printable ASCII kept, anything else (control characters, high bytes) shown as '?', at most size-1 long.
void HostPlainText(const char* text, char* out, size_t size)
{
    if (!out || !size) return;
    size_t n = 0;
    if (text)
        for (; text[n] && n + 1 < size; ++n) {
            const unsigned char c = static_cast<unsigned char>(text[n]);
            out[n] = (c >= 0x20 && c <= 0x7E) ? static_cast<char>(c) : '?';
        }
    out[n] = 0;
}

namespace {
// Presence is told apart from the text: a value too long for the buffer is "set" but its text is not kept (out is empty).
bool EnvCopy(const char* name, char* out, size_t size)
{
    out[0] = 0;
    const DWORD n = GetEnvironmentVariableA(name, out, static_cast<DWORD>(size));
    if (n == 0) return false;
    if (n >= size) out[0] = 0;
    return true;
}
}  // namespace

HostEnv ReadHostEnv()
{
    HostEnv e;
    char buf[1024];
    if (EnvCopy("STEAM_COMPAT_TOOL_PATHS", buf, sizeof buf)) e.proton = true;
    if (buf[0]) {
        // The list is colon separated (unix paths); the first entry is the Proton folder. A drive letter's colon ("Z:" + slash) is not a separator.
        char* from = buf;
        if (((buf[0] >= 'A' && buf[0] <= 'Z') || (buf[0] >= 'a' && buf[0] <= 'z')) && buf[1] == ':' && (buf[2] == '\\' || buf[2] == '/')) from = buf + 2;
        char* colon = strchr(from, ':');
        if (colon) *colon = 0;
        HostNameTail(buf, e.protonName, sizeof e.protonName);
    }
    if (EnvCopy("STEAM_COMPAT_DATA_PATH", buf, sizeof buf)) e.proton = true;
    if (EnvCopy("PROTON_VERSION", buf, sizeof buf)) {
        e.proton = true;
        char v[48];
        HostNameTail(buf, v, sizeof v);
        if (v[0]) strcpy_s(e.protonName, v);
    }
    if (EnvCopy("CX_ROOT", buf, sizeof buf)) e.crossover = true;
    if (EnvCopy("CX_BOTTLE", buf, sizeof buf)) e.crossover = true;
    EnvCopy("SteamDeck", buf, sizeof buf);
    e.steamDeck = buf[0] == '1';
    return e;
}

void FormatHostLine(const WineHostInfo& h, unsigned osMajor, unsigned osMinor, unsigned osBuild, const HostEnv& env, char* out, size_t size)
{
    if (!h.wine) {
        sprintf_s(out, size, "[host] Windows %s (%u.%u.%u), not under Wine; the D3D12 layer is Windows' own", osMajor == 10 && osBuild >= 22000 ? "11" : osMajor == 10 ? "10" : osMajor ? "(older than 10)" : "(version not known)",
                  osMajor, osMinor, osBuild);
        return;
    }
    // Wine's own strings go to the log as plain printable text (a custom kernel's release can hold anything).
    char version[32], sysname[32], release[64];
    HostPlainText(h.version, version, sizeof version);
    HostPlainText(h.sysname, sysname, sizeof sysname);
    HostPlainText(h.release, release, sizeof release);
    char hostText[120];
    if (h.hostKnown) sprintf_s(hostText, "%s %s", sysname, release);
    else strcpy_s(hostText, "an unknown host OS (wine_get_host_version missing, failed or empty)");
    char route[96];
    if (env.crossover) strcpy_s(route, "CrossOver");
    else if (env.proton) {
        if (env.protonName[0]) sprintf_s(route, "Proton (%s)", env.protonName);
        else strcpy_s(route, "Proton");
    } else if (h.hostKnown && !_stricmp(sysname, "Darwin")) strcpy_s(route, "Wine on macOS, not told apart from CrossOver");
    else strcpy_s(route, "plain Wine (no Proton or CrossOver variables seen)");
    sprintf_s(out, size, "[host] Wine %s on %s via %s%s; the game is told Windows %u.%u.%u; the D3D12 layer (vkd3d-proton, D3DMetal, ...) is not told apart",
              version[0] ? version : "(version not known)", hostText, route, env.steamDeck ? " on a Steam Deck" : "", osMajor, osMinor, osBuild);
}

void HostWindowsVersion(unsigned* major, unsigned* minor, unsigned* build)
{
    *major = *minor = *build = 0;
    struct RtlVersion { ULONG size, major, minor, build, platform; WCHAR csd[128]; };
    using Fn = LONG(WINAPI*)(RtlVersion*);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto fn = ntdll ? reinterpret_cast<Fn>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
    RtlVersion v{};
    v.size = sizeof v;
    if (fn && fn(&v) == 0) {
        *major = v.major;
        *minor = v.minor;
        *build = v.build;
    }
}

}  // namespace opf
