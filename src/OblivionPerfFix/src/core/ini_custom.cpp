// OblivionPerfFixCustom.ini: the player's own overrides next to the shipped OblivionPerfFix.ini (idea: a suggestion from a
// player on Nexus Mods, 2026-12-21; design and code ours). An update replaces OblivionPerfFix.ini and version.dll; the
// custom file, which the download never contains, keeps the player's changes. Deleting it gives the defaults back.
//
// How a read works (IniInt / IniString; common.h routes the DLL's GetPrivateProfileIntW / GetPrivateProfileStringW here):
//  - a file not named OblivionPerfFix.ini, or an enumeration read (null section or key): Windows' own read, unchanged;
//  - else the custom file in the same folder is looked up; a key found there with a non-empty value wins. At start-up the
//    file's stamp is checked at most every 250 ms; once MonitorThread runs, IniRound (ini_round.cpp) reads the file once a
//    second and hands a changed content over (CustomIniTake), so live keys follow it within about a second;
//  - a key not there, or there with an empty value ("Key="), is read from OblivionPerfFix.ini: by MonitorThread from
//    IniRound's copy in memory, by every other thread from Windows as before.
// The custom file's own parser: UTF-8 with or without a BOM, UTF-16 with a BOM, CRLF, LF or CR, whole-line ';' and '#'
// comments, [section] and key names without regard to case (as Windows), the first value of a key given twice. A section
// given twice is merged (Windows would use only its first block): the log warns once per such section. Its integers are
// parsed as Windows parses OblivionPerfFix.ini's (the self-test compares the two on the same values).
// No custom file, or one with no key=value line (the commented-out file the DLL creates when there is none,
// CustomIniCreateTemplate): every read is Windows' read, as before this file existed.
#define OPF_INI_CUSTOM_IMPL
#include "common.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace opf {
namespace {

constexpr wchar_t kShippedName[] = L"OblivionPerfFix.ini";
constexpr wchar_t kCustomName[] = L"OblivionPerfFixCustom.ini";
constexpr DWORD kMaxBytes = 1u << 20;  // a bigger "custom ini" is not one: ignored with one log line

struct Entry {
    std::wstring section, key, value;  // as written (trimmed; value without surrounding quotes)
    int line = 0;
};

struct State {
    std::wstring dir;          // the folder of the OblivionPerfFix.ini this belongs to (lower case)
    std::wstring customPath;   // <dir>\OblivionPerfFixCustom.ini
    std::wstring shippedPath;  // <dir>\OblivionPerfFix.ini, as the caller spelled it
    bool exists = false;
    bool readFailed = false;   // there, but not readable (error) or too big: ignored
    DWORD readError = 0;
    FILETIME write{};
    ULONGLONG size = 0;
    ULONGLONG checkedAt = 0;
    std::string raw;           // the file's bytes (CustomIniTake compares)
    std::vector<Entry> entries;                    // every key=value in file order (first of duplicates only)
    std::unordered_map<std::wstring, size_t> index;  // "section\nkey" (lower case) -> entries[]
    std::vector<std::string> problems;             // lines the parser could not use, for the log
    unsigned generation = 0;                       // +1 on every (re)load
};

SRWLOCK g_lock = SRWLOCK_INIT;
State g_state;
std::unordered_set<std::wstring> g_seen;  // "section\nkey" (lower case) of every key this build has read from the shipped ini
unsigned g_checkMs = 250;
bool g_byRound = false;   // MonitorThread's rounds run: only CustomIniTake changes the content
unsigned g_reported = 0;  // generation last logged by CustomIniReport

std::wstring Lower(std::wstring_view s)
{
    std::wstring r(s);  // ASCII only (every section and key name is ASCII; user32's CharLowerBuffW would add an import)
    for (wchar_t& c : r)
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    return r;
}

std::wstring IndexKey(LPCWSTR section, LPCWSTR key)
{
    std::wstring k = Lower(section);
    k += L'\n';
    k += Lower(key);
    return k;
}

std::string Utf8(std::wstring_view s)
{
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string r(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), r.data(), n, nullptr, nullptr);
    return r;
}

// The folder part of `file` if its name is OblivionPerfFix.ini (any case), else false.
bool ShippedDir(LPCWSTR file, std::wstring* dir)
{
    if (!file) return false;
    const size_t n = wcslen(file);
    const size_t m = sizeof kShippedName / sizeof kShippedName[0] - 1;
    if (n < m || _wcsicmp(file + n - m, kShippedName) != 0) return false;
    if (n > m && file[n - m - 1] != L'\\' && file[n - m - 1] != L'/') return false;  // e.g. "XOblivionPerfFix.ini"
    dir->assign(file, n - m);  // with its trailing separator, or empty for a bare name (Windows would read a bare ini name from
                               // the Windows folder; no call site passes one)
    return true;
}

bool IsSpace(wchar_t c) { return c == L' ' || c == L'\t' || c == 0xFEFF; }

std::wstring_view Trim(std::wstring_view s)
{
    while (!s.empty() && IsSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && (IsSpace(s.back()) || s.back() == L'\r')) s.remove_suffix(1);
    return s;
}

// The file's bytes as text: UTF-16 LE/BE with a BOM, UTF-8 with or without one, else the ANSI code page.
std::wstring Decode(const std::string& b)
{
    std::wstring w;
    auto wide = [&](size_t from, bool bigEndian) {
        for (size_t i = from; i + 1 < b.size(); i += 2) {
            const unsigned lo = static_cast<uint8_t>(b[i]), hi = static_cast<uint8_t>(b[i + 1]);
            w += static_cast<wchar_t>(bigEndian ? (lo << 8 | hi) : (hi << 8 | lo));
        }
    };
    if (b.size() >= 2 && static_cast<uint8_t>(b[0]) == 0xFF && static_cast<uint8_t>(b[1]) == 0xFE) { wide(2, false); return w; }
    if (b.size() >= 2 && static_cast<uint8_t>(b[0]) == 0xFE && static_cast<uint8_t>(b[1]) == 0xFF) { wide(2, true); return w; }
    size_t from = 0;
    if (b.size() >= 3 && static_cast<uint8_t>(b[0]) == 0xEF && static_cast<uint8_t>(b[1]) == 0xBB && static_cast<uint8_t>(b[2]) == 0xBF) from = 3;
    const char* p = b.data() + from;
    const int len = static_cast<int>(b.size() - from);
    if (len <= 0) return w;
    UINT cp = CP_UTF8;
    int n = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, p, len, nullptr, 0);
    if (n <= 0) { cp = CP_ACP; n = MultiByteToWideChar(cp, 0, p, len, nullptr, 0); }
    if (n <= 0) return w;
    w.resize(static_cast<size_t>(n));
    MultiByteToWideChar(cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, p, len, w.data(), n);
    return w;
}

void Parse(const std::wstring& text, State& s)
{
    std::wstring section;
    bool haveSection = false;
    int lineNo = 0;
    char msg[400];  // every message below is cut to fit (names and lines at most 80 bytes each, then _TRUNCATE)
    std::unordered_map<std::wstring, int> sectionLine;  // lower-case section -> the line it first appears on
    std::unordered_set<std::wstring> sectionWarned;     // a section given again: warned once
    for (size_t at = 0; at <= text.size();) {
        // a line ends at LF, CRLF or a lone CR (as Windows splits an ini)
        size_t end = text.find_first_of(L"\r\n", at);
        if (end == std::wstring::npos) end = text.size();
        const std::wstring_view line = Trim(std::wstring_view(text).substr(at, end - at));
        at = end + (end + 1 < text.size() && text[end] == L'\r' && text[end + 1] == L'\n' ? 2 : 1);
        ++lineNo;
        if (line.empty() || line.front() == L';' || line.front() == L'#') continue;
        if (line.front() == L'[') {
            const size_t close = line.find(L']');
            if (close == std::wstring_view::npos) {
                _snprintf_s(msg, _TRUNCATE, "line %d: a section name without ']' (\"%.80s\"): the keys below it up to the next section are ignored", lineNo, Utf8(line).c_str());
                s.problems.push_back(msg);
                haveSection = false;
                continue;
            }
            section = std::wstring(Trim(line.substr(1, close - 1)));
            haveSection = !section.empty();
            if (haveSection) {
                // OblivionPerfFix.ini (Windows) would use only the first block of a section; this file merges them
                const auto first = sectionLine.emplace(Lower(section), lineNo);
                if (!first.second && sectionWarned.insert(first.first->first).second) {
                    _snprintf_s(msg, _TRUNCATE, "line %d: [%.80s] appears again (first at line %d): the keys of every [%.80s] block are used",
                                lineNo, Utf8(section).c_str(), first.first->second, Utf8(section).c_str());
                    s.problems.push_back(msg);
                }
            }
            continue;
        }
        const size_t eq = line.find(L'=');
        const std::wstring_view key = eq == std::wstring_view::npos ? std::wstring_view{} : Trim(line.substr(0, eq));
        if (eq == std::wstring_view::npos || key.empty()) {
            _snprintf_s(msg, _TRUNCATE, "line %d: not a key=value line (\"%.80s\"): ignored", lineNo, Utf8(line).c_str());
            s.problems.push_back(msg);
            continue;
        }
        if (!haveSection) {
            _snprintf_s(msg, _TRUNCATE, "line %d: %.80s is not under a [section] (e.g. [Fixes]): ignored", lineNo, Utf8(key).c_str());
            s.problems.push_back(msg);
            continue;
        }
        std::wstring_view value = Trim(line.substr(eq + 1));
        if (value.size() >= 2 && (value.front() == L'"' || value.front() == L'\'') && value.back() == value.front())
            value = value.substr(1, value.size() - 2);  // as Windows: one pair of surrounding quotes goes
        const std::wstring k = IndexKey(section.c_str(), std::wstring(key).c_str());
        if (s.index.count(k)) {
            _snprintf_s(msg, _TRUNCATE, "line %d: [%.80s] %.80s is given again: the first value (line %d) is used", lineNo,
                        Utf8(section).c_str(), Utf8(key).c_str(), s.entries[s.index[k]].line);
            s.problems.push_back(msg);
            continue;
        }
        s.index.emplace(k, s.entries.size());
        s.entries.push_back({section, std::wstring(key), std::wstring(value), lineNo});
    }
}

bool SameStamp(const WIN32_FILE_ATTRIBUTE_DATA& a, const State& s)
{
    const ULONGLONG size = static_cast<ULONGLONG>(a.nFileSizeHigh) << 32 | a.nFileSizeLow;
    return s.exists && size == s.size && CompareFileTime(&a.ftLastWriteTime, &s.write) == 0;
}

// Brings g_state up to date for the OblivionPerfFix.ini in `dir` (exclusive lock held).
void RefreshLocked(const std::wstring& dir, LPCWSTR shippedPath, ULONGLONG now)
{
    const std::wstring ldir = Lower(dir);
    const bool sameDir = ldir == g_state.dir && g_state.checkedAt;
    if (sameDir && g_byRound) return;
    if (sameDir && now - g_state.checkedAt < g_checkMs) return;
    if (!sameDir) {
        g_state = State{};
        g_state.dir = ldir;
        g_state.customPath = dir + kCustomName;
        g_state.shippedPath = shippedPath;
    }
    g_state.checkedAt = now ? now : 1;
    WIN32_FILE_ATTRIBUTE_DATA a{};
    const bool there = GetFileAttributesExW(g_state.customPath.c_str(), GetFileExInfoStandard, &a) != 0 &&
                       !(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    if (!there) {
        if (g_state.exists || !sameDir) {  // gone (or first look): no overrides
            const std::wstring keepDir = g_state.dir, keepCustom = g_state.customPath, keepShipped = g_state.shippedPath;
            const unsigned gen = g_state.generation;
            const ULONGLONG at = g_state.checkedAt;
            g_state = State{};
            g_state.dir = keepDir; g_state.customPath = keepCustom; g_state.shippedPath = keepShipped;
            g_state.checkedAt = at;
            g_state.generation = gen + 1;
        }
        return;
    }
    if (sameDir && SameStamp(a, g_state)) return;
    State next;
    next.dir = g_state.dir; next.customPath = g_state.customPath; next.shippedPath = g_state.shippedPath;
    next.checkedAt = g_state.checkedAt;
    next.generation = g_state.generation + 1;
    next.exists = true;
    next.write = a.ftLastWriteTime;
    next.size = static_cast<ULONGLONG>(a.nFileSizeHigh) << 32 | a.nFileSizeLow;
    if (next.size > kMaxBytes) {
        next.readFailed = true;
    } else {
        HANDLE h = CreateFileW(next.customPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            next.readError = GetLastError();
            // an editor saving it right now (sharing violation): keep what was read before and look again next time
            if (sameDir && g_state.exists && (next.readError == ERROR_SHARING_VIOLATION || next.readError == ERROR_LOCK_VIOLATION)) {
                g_state.write = FILETIME{};  // the stamp no longer matches: retried at the next check
                return;
            }
            next.readFailed = true;
            next.write = FILETIME{};  // not read: looked at again at every check until it can be read
        } else {
            std::string bytes(static_cast<size_t>(next.size), '\0');
            DWORD got = 0, total = 0;
            while (total < bytes.size() && ReadFile(h, bytes.data() + total, static_cast<DWORD>(bytes.size()) - total, &got, nullptr) && got) total += got;
            CloseHandle(h);
            bytes.resize(total);
            Parse(Decode(bytes), next);
            next.raw = std::move(bytes);
        }
    }
    // still unreadable for the same reason: the same state (logged once)
    if (sameDir && g_state.exists && g_state.readFailed && next.readFailed && g_state.readError == next.readError && g_state.size == next.size)
        next.generation = g_state.generation;
    g_state = std::move(next);
}

// The custom value of section/key for the OblivionPerfFix.ini at `file`, if it has a non-empty one.
bool Lookup(LPCWSTR section, LPCWSTR key, LPCWSTR file, std::wstring* value)
{
    std::wstring dir;
    if (!section || !key || !ShippedDir(file, &dir)) return false;
    const std::wstring k = IndexKey(section, key);
    AcquireSRWLockExclusive(&g_lock);
    g_seen.insert(k);
    RefreshLocked(dir, file, GetTickCount64());
    bool found = false;
    if (g_state.exists && !g_state.readFailed) {
        const auto it = g_state.index.find(k);
        if (it != g_state.index.end() && !g_state.entries[it->second].value.empty()) {
            *value = g_state.entries[it->second].value;
            found = true;
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
    return found;
}

// GetPrivateProfileIntW's reading of a value (checked against Windows in the self-test): leading blanks, a sign, a base
// prefix 0x / 0o / 0b (lower case), then the digits of that base up to the first other character; none = 0; wraps like a UINT.
UINT ParseInt(const std::wstring& v)
{
    size_t i = 0;
    while (i < v.size() && v[i] <= L' ') ++i;
    bool neg = false;
    if (i < v.size() && (v[i] == L'+' || v[i] == L'-')) neg = v[i++] == L'-';
    unsigned base = 10;
    if (i + 1 < v.size() && v[i] == L'0') {
        const wchar_t p = v[i + 1];
        if (p == L'x') base = 16;  // lower case only, as Windows (its "0X1f" is 0)
        else if (p == L'o') base = 8;
        else if (p == L'b') base = 2;
        if (base != 10) i += 2;
    }
    UINT r = 0;
    for (; i < v.size(); ++i) {
        const wchar_t c = v[i];
        unsigned d;
        if (c >= L'0' && c <= L'9') d = static_cast<unsigned>(c - L'0');
        else if (c >= L'a' && c <= L'f') d = static_cast<unsigned>(c - L'a' + 10);
        else if (c >= L'A' && c <= L'F') d = static_cast<unsigned>(c - L'A' + 10);
        else break;
        if (d >= base) break;
        r = r * base + d;
    }
    return neg ? 0u - r : r;
}

DWORD CopyOut(std::wstring_view v, LPWSTR out, DWORD size)  // cut to the buffer as Windows cuts it
{
    if (!out || !size) return 0;
    const DWORD n = static_cast<DWORD>(std::min<size_t>(v.size(), size - 1));
    wmemcpy(out, v.data(), n);
    out[n] = 0;
    return n;
}

constexpr size_t kIntChars = 255;  // GetPrivateProfileIntW looks at no more of a value

}  // namespace

UINT IniInt(LPCWSTR section, LPCWSTR key, INT def, LPCWSTR file)
{
    std::wstring v;
    if (Lookup(section, key, file, &v)) return ParseInt(v);
    switch (IniCopyFind(section, key, file, &v)) {
    case IniCopy::Found:
        if (!v.empty()) return ParseInt(v.substr(0, kIntChars));
        return static_cast<UINT>(def);  // "Key=": the default, as Windows
    case IniCopy::Missing: return static_cast<UINT>(def);
    case IniCopy::NotMine: break;
    }
    return GetPrivateProfileIntW(section, key, def, file);
}

DWORD IniString(LPCWSTR section, LPCWSTR key, LPCWSTR def, LPWSTR out, DWORD size, LPCWSTR file)
{
    std::wstring v;
    if (Lookup(section, key, file, &v)) return CopyOut(v, out, size);
    switch (IniCopyFind(section, key, file, &v)) {
    case IniCopy::Found: return CopyOut(v, out, size);
    case IniCopy::Missing: {
        std::wstring_view d = def ? std::wstring_view(def) : std::wstring_view{};
        while (!d.empty() && d.back() == L' ') d.remove_suffix(1);  // as Windows: the default loses its trailing spaces
        return CopyOut(d, out, size);
    }
    case IniCopy::NotMine: break;
    }
    return GetPrivateProfileStringW(section, key, def, out, size, file);
}

void CustomIniByRound(bool on)
{
    AcquireSRWLockExclusive(&g_lock);
    g_byRound = on;
    ReleaseSRWLockExclusive(&g_lock);
}

bool CustomIniTake(LPCWSTR shippedIni, const std::string* bytes)
{
    std::wstring dir;
    if (!ShippedDir(shippedIni, &dir)) return false;
    const std::wstring ldir = Lower(dir);
    AcquireSRWLockExclusive(&g_lock);
    const bool same = ldir == g_state.dir && g_state.checkedAt &&
                      (bytes ? g_state.exists && !g_state.readFailed && g_state.raw == *bytes : !g_state.exists);
    if (!same) {
        State next;
        next.dir = ldir;
        next.customPath = dir + kCustomName;
        next.shippedPath = shippedIni;
        next.checkedAt = 1;
        next.generation = g_state.generation + 1;
        if (bytes) {
            next.exists = true;
            next.size = bytes->size();
            if (next.size > kMaxBytes) {
                next.readFailed = true;
            } else {
                Parse(Decode(*bytes), next);
                next.raw = *bytes;
            }
        }
        g_state = std::move(next);
    }
    ReleaseSRWLockExclusive(&g_lock);
    return !same;
}

void CustomIniTestSetCheckMs(unsigned ms)
{
    AcquireSRWLockExclusive(&g_lock);
    g_checkMs = ms;
    g_state.checkedAt = 0;  // the next read looks again
    ReleaseSRWLockExclusive(&g_lock);
}

namespace {

// A copy of the state for logging (taken under the lock, logged outside it). With `unchanged`: false, and no copy, while
// the state is still that generation (the once-a-second report copies nothing when the file did not change).
bool Snapshot(bool refresh, State* out, const unsigned* unchanged = nullptr)
{
    AcquireSRWLockExclusive(&g_lock);
    if (refresh && !g_state.shippedPath.empty()) {
        std::wstring dir;
        if (ShippedDir(g_state.shippedPath.c_str(), &dir)) RefreshLocked(dir, g_state.shippedPath.c_str(), GetTickCount64());
    }
    const bool copy = !unchanged || g_state.generation != *unchanged;
    if (copy) *out = g_state;
    ReleaseSRWLockExclusive(&g_lock);
    return copy;
}

int CountOverrides(const State& s)
{
    if (!s.exists || s.readFailed) return 0;
    int n = 0;
    for (const Entry& e : s.entries) n += !e.value.empty();
    return n;
}

}  // namespace

int CustomIniOverrides()
{
    AcquireSRWLockShared(&g_lock);
    const int n = CountOverrides(g_state);
    ReleaseSRWLockShared(&g_lock);
    return n;
}

void CustomIniReport(bool atStartup)
{
    State s;
    if (!Snapshot(!atStartup, &s, atStartup ? nullptr : &g_reported)) return;  // unchanged since the last report
    if (s.shippedPath.empty()) return;  // nothing read yet (not reached: LoadConfig runs first)
    const bool first = atStartup;
    g_reported = s.generation;
    const char* const when = first ? "" : "changed: ";
    const bool waits = !first && IniRoundWaits();
    if (waits) Log("[customini] OblivionPerfFixCustom.ini changed, but OblivionPerfFix.ini can't be used at the moment: the change counts once it can");
    if (!s.exists) {
        Log(first ? "[customini] no OblivionPerfFixCustom.ini: every setting comes from OblivionPerfFix.ini"
                  : "[customini] OblivionPerfFixCustom.ini removed: every setting comes from OblivionPerfFix.ini again");
        return;
    }
    if (s.readFailed) {
        if (s.size > kMaxBytes) Log("[customini] %sOblivionPerfFixCustom.ini is %llu bytes, more than a settings file holds: ignored", when, s.size);
        else Log("[customini] %sOblivionPerfFixCustom.ini could not be read (error %lu): ignored, every setting comes from OblivionPerfFix.ini", when, s.readError);
        return;
    }
    const int n = CountOverrides(s);
    if (!n && s.problems.empty())
        Log("[customini] %sOblivionPerfFixCustom.ini found but holds no settings: every setting comes from OblivionPerfFix.ini", when);
    else
        Log("[customini] %sOblivionPerfFixCustom.ini found: %d setting(s) there take priority over OblivionPerfFix.ini%s", when, n,
            first ? "" : waits ? " (start-up keys at the next game start)" : " (live keys follow at once; start-up keys at the next game start)");
    for (const Entry& e : s.entries) {
        if (e.value.empty()) {
            Log("[customini] [%s] %s is empty: OblivionPerfFix.ini's value is used", Utf8(e.section).c_str(), Utf8(e.key).c_str());
            continue;
        }
        wchar_t shipped[512];
        const DWORD got = GetPrivateProfileStringW(e.section.c_str(), e.key.c_str(), L"\x1F", shipped, 512, s.shippedPath.c_str());
        const bool missing = got == 1 && shipped[0] == L'\x1F';
        Log("[customini] [%s] %s=%s (OblivionPerfFix.ini: %s)", Utf8(e.section).c_str(), Utf8(e.key).c_str(), Utf8(e.value).c_str(),
            missing ? "not there, the built-in default" : got ? Utf8(shipped).c_str() : "empty, the built-in default");
    }
    for (const std::string& p : s.problems) Log("[customini] warning: OblivionPerfFixCustom.ini %s", p.c_str());
    if (!first) CustomIniWarnUnknown();
}

void CustomIniWarnUnknown()
{
    State s;
    Snapshot(false, &s);
    if (!s.exists || s.readFailed || s.entries.empty()) return;
    std::unordered_set<std::wstring> seen, seenSections;
    AcquireSRWLockShared(&g_lock);
    seen = g_seen;
    ReleaseSRWLockShared(&g_lock);
    for (const std::wstring& k : seen) seenSections.insert(k.substr(0, k.find(L'\n')));
    std::unordered_set<std::wstring> warnedSections;
    for (const Entry& e : s.entries) {
        const std::wstring k = IndexKey(e.section.c_str(), e.key.c_str());
        if (seen.count(k)) continue;
        wchar_t probe[4];
        const DWORD got = GetPrivateProfileStringW(e.section.c_str(), e.key.c_str(), L"\x1F", probe, 4, s.shippedPath.c_str());
        if (!(got == 1 && probe[0] == L'\x1F')) continue;  // in the shipped ini: a key this build knows (read later or only
                                                          // under another key)
        const std::wstring ls = Lower(e.section);
        wchar_t sec[4];
        const bool sectionKnown = seenSections.count(ls) || GetPrivateProfileSectionW(e.section.c_str(), sec, 4, s.shippedPath.c_str()) > 0;
        if (!sectionKnown) {
            if (warnedSections.insert(ls).second)
                Log("[customini] warning: OblivionPerfFixCustom.ini line %d: [%s] is not a section of this version's "
                    "OblivionPerfFix.ini (a typo?): its keys are ignored",
                    e.line, Utf8(e.section).c_str());
            continue;
        }
        Log("[customini] warning: OblivionPerfFixCustom.ini line %d: [%s] %s is not a setting this version reads (a typo, "
            "or a key removed in this version): ignored",
            e.line, Utf8(e.section).c_str(), Utf8(e.key).c_str());
    }
}

size_t CustomIniKeysText(char* out, size_t cap)
{
    if (!out || !cap) return 0;
    out[0] = 0;
    State s;
    Snapshot(false, &s);
    if (!s.exists || s.readFailed) return 0;
    std::string t;
    for (const Entry& e : s.entries)
        if (!e.value.empty()) t += (t.empty() ? "" : " ") + Utf8(e.section) + "." + Utf8(e.key) + "=" + Utf8(e.value);
    if (t.empty()) return 0;
    const size_t n = std::min(t.size(), cap - 1);
    memcpy(out, t.data(), n);
    out[n] = 0;
    return n;
}

namespace {

// The commented-out file the DLL creates when there is none (ASCII, CRLF): every line a comment, so it changes nothing.
constexpr char kTemplate[] =
    "; OblivionPerfFixCustom.ini: your own settings for OblivionPerfFix.\r\n"
    ";\r\n"
    "; A setting in this file wins over the same setting in OblivionPerfFix.ini. Put here only the settings you change,\r\n"
    "; under the same [section] name as in OblivionPerfFix.ini; every other setting still comes from OblivionPerfFix.ini.\r\n"
    "; Updates replace OblivionPerfFix.ini but never this file, so your changes stay.\r\n"
    "; To go back to the defaults, delete this file: it is created again, empty, at the next game start.\r\n"
    ";\r\n"
    "; Every line here starts with ';', which makes it a comment. An example: a [section] name, then the settings you\r\n"
    "; change under it (remove the ';' in front of a line to use it):\r\n"
    ";\r\n"
    ";[Fixes]\r\n"
    ";BoneUploadStores=0\r\n"
    ";ClothConfigCache=0\r\n";

constexpr wchar_t kAsideName[] = L"OblivionPerfFixCustom.ini.benchmark-aside";  // Run-Benchmark.ps1's set-aside copy

}  // namespace

bool CustomIniCreateTemplate(LPCWSTR shippedIni)
{
    std::wstring dir;
    if (!ShippedDir(shippedIni, &dir) || dir.empty()) return false;
    const std::wstring path = dir + kCustomName;
    // a benchmark run has set the player's own file aside and not put it back yet (exactly this name): no template in its
    // place (the runner puts the player's file back only where there is none), and the player is told where their file is
    if (GetFileAttributesW((dir + kAsideName).c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
            Log("[customini] OblivionPerfFixCustom.ini.benchmark-aside is here: a benchmark run set your own settings aside and "
                "puts them back when it ends (if no run is going on, rename it back to OblivionPerfFixCustom.ini)");
        return false;
    }
    // dated copies the runner left after a restore conflict (a file of the same name appeared meanwhile): they do not
    // block the template; one line names them (file names only) so the player can tidy up
    {
        WIN32_FIND_DATAW fd;
        const HANDLE find = FindFirstFileW((dir + kAsideName + L"-*").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {
            std::string names;
            int n = 0;
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                if (n++ < 3) names += (names.empty() ? "" : ", ") + Utf8(fd.cFileName);
            } while (FindNextFileW(find, &fd));
            FindClose(find);
            if (n > 3) names += ", and " + std::to_string(n - 3) + " more";
            if (n) {
                char line[512];
                _snprintf_s(line, _TRUNCATE, "%.400s", names.c_str());
                Log("[customini] left over from an earlier benchmark run: %s (copies of an OblivionPerfFixCustom.ini that was set "
                    "aside; delete them, or rename the one you want back to OblivionPerfFixCustom.ini)", line);
            }
        }
    }
    // CREATE_NEW: an existing file (the player's) is never opened for writing
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        if (e != ERROR_FILE_EXISTS && e != ERROR_ALREADY_EXISTS)
            Log("[customini] could not create an empty OblivionPerfFixCustom.ini next to OblivionPerfFix.ini (error %lu): "
                "carrying on without it (you can create it yourself)", e);
        return false;
    }
    const DWORD want = static_cast<DWORD>(sizeof kTemplate - 1);
    DWORD wrote = 0;
    const bool ok = WriteFile(h, kTemplate, want, &wrote, nullptr) && wrote == want;
    const DWORD e = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(path.c_str());  // the file this call created, part-written
        Log("[customini] could not write the empty OblivionPerfFixCustom.ini (error %lu): carrying on without it", e);
        return false;
    }
    // read it now and count it as reported, so the once-a-second report does not log it again as a change
    AcquireSRWLockExclusive(&g_lock);
    if (Lower(dir) == g_state.dir && g_state.checkedAt) g_state.checkedAt = 1;  // looked at again now
    RefreshLocked(dir, shippedIni, GetTickCount64());
    g_reported = g_state.generation;
    ReleaseSRWLockExclusive(&g_lock);
    Log("[customini] created OblivionPerfFixCustom.ini next to OblivionPerfFix.ini for your own settings: every line in it is "
        "a comment, so nothing changes (updates never overwrite it)");
    return true;
}

}  // namespace opf
