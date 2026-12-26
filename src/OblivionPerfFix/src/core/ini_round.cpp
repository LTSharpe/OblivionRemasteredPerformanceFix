// The once-a-second look at the settings files (IniRound, called by MonitorThread in main.cpp).
//
// Why (our bug, since the first version): MonitorThread asks for every key once a second, and each of Windows' ini reads
// opens and reads the whole file again (about 0.3 ms with today's ini). With several hundred keys that was 70 to 200 ms of
// work every second. Now both files are read whole, once a round, and compared with the last content; only a change makes
// MonitorThread ask for the keys again, and then they come from a copy in memory.
//
//  - The files are opened for reading only and shared for reading, writing and deleting, for well under a millisecond, so a
//    tool or an editor can save them at any time.
//  - A change counts only when a second look 0.1 s later finds the same bytes. A file that can't be read, holds a gap of
//    zero bytes, or (OblivionPerfFix.ini) is empty or gone changes nothing: the settings stay, the next round looks again.
//    A file cut in the middle of a line or to less than half of its size must stay so for a second round, about a second
//    later (a round can come sooner than that: LoadPeakUploadWait); so must a deleted custom file.
//  - The copy of OblivionPerfFix.ini gives the answers Windows' GetPrivateProfileIntW / GetPrivateProfileStringW give (the
//    self-test compares the two on made-up files and on the shipped ini). It holds plain 8-bit text. For anything else
//    (UTF-16, zero bytes, a text Windows takes for UTF-16, characters above 127 in a multi-byte code page, a line of over
//    65535 characters, where Windows cuts) Windows is asked as before, still only after a change. Windows then reads the disk
//    key by key (an estimated 0.1 to 0.2 s for all), so the file must be readable in the same round, and hold the same bytes
//    once more afterwards (IniRoundConfirm); otherwise the settings stay and the keys are asked for again a round later. Not
//    seen: a file locked or changed only for a moment in between and back to the same bytes at the end. As long as such a
//    file can't be used (or no look since the start could use the file at all), changes in the custom file wait too, and the
//    log says so: reading the keys then would give every other key its default.
//  - The copy answers MonitorThread alone. Every other thread's read (start-up, the lab probes) is Windows' read as before.
//  - OblivionPerfFixCustom.ini keeps its own reader (ini_custom.cpp), which gets the bytes from here.
#include "common.h"

#include <unordered_map>
#include <unordered_set>

namespace opf {
namespace {

constexpr LONGLONG kMaxFile = 4ll << 20;  // a bigger file is not a settings file: not read
constexpr size_t kMaxLine = 65535;        // Windows counts a value's length in 16 bits
constexpr int kCutRounds = 2;             // a file that looks cut off counts when it still does in this many rounds ...
constexpr unsigned kCutMs = 900;          // ... and so long after the first of them (a round is a second, or less: LoadPeakUploadWait)
constexpr int kSayRounds = 5;             // unusable for this many rounds in a row: one log line

struct File {
    std::wstring path;
    const char* name;
    bool mayGo;          // empty or deleted is a valid state (the custom file)
    bool known = false;  // `bytes` / `there` were taken from the file
    bool there = false;
    std::string bytes;
    size_t cutSize = 0;
    int cutRounds = 0;
    ULONGLONG cutSince = 0;
    int heldRounds = 0;
    bool nothing = false;  // the last look found it empty or gone, which it may not be
};

File g_shipped{{}, "OblivionPerfFix.ini", false};
File g_custom{{}, "OblivionPerfFixCustom.ini", true};
std::string g_now, g_again;  // the two looks (kept, so a round allocates nothing)
unsigned g_againMs = 100, g_cutMs = kCutMs;

std::atomic<DWORD> g_thread{0};  // the thread that runs the rounds: everything below and above is its own
bool g_copyUsable = false;       // false: Windows answers
bool g_owed = false;             // a change was seen, the keys were not read (well) since
std::unordered_map<std::string, std::string> g_copy;  // "section\nkey" (lower case) -> value as Windows cuts it out


// ---- reading ----

// The whole file, or the error (then `out` is empty).
DWORD ReadWhole(const std::wstring& path, std::string* out)
{
    out->clear();
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    LARGE_INTEGER size{};
    DWORD error = GetFileSizeEx(h, &size) ? 0 : GetLastError();
    if (!error && size.QuadPart > kMaxFile) error = ERROR_FILE_TOO_LARGE;
    if (!error) {
        out->resize(static_cast<size_t>(size.QuadPart));
        for (size_t at = 0; at < out->size();) {
            DWORD got = 0;
            if (!ReadFile(h, out->data() + at, static_cast<DWORD>(out->size() - at), &got, nullptr)) {
                error = GetLastError();
                break;
            }
            if (!got) {  // made shorter while it was read
                error = ERROR_HANDLE_EOF;
                break;
            }
            at += got;
        }
    }
    CloseHandle(h);
    if (error) out->clear();
    return error;
}

// May the keys be read now? From the copy always. From Windows only when this round's look at OblivionPerfFix.ini was good;
// or when there never was such a file since the start: every key has its default then, and the custom file still counts.
bool KeysReadable()
{
    if (g_copyUsable || g_shipped.heldRounds == 0) return true;
    return !g_shipped.known && g_shipped.nothing && g_shipped.heldRounds >= kCutRounds;
}

bool Held(File& f, const char* why)
{
    if (++f.heldRounds == kSayRounds)
        Log("[ini] %s is not used at the moment (%s): the settings stay as they are, looked at again every second%s", f.name, why,
            &f == &g_shipped && !KeysReadable() ? "; changes in OblivionPerfFixCustom.ini wait too" : "");
    return false;
}

// One look. True: f.bytes / f.there are new.
bool LookAt(File& f)
{
    f.nothing = false;
    const DWORD error = ReadWhole(f.path, &g_now);
    const bool gone = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    if (error && !gone) return Held(f, "Windows can't read it");
    if (f.known && f.there == !gone && g_now == f.bytes) {
        f.cutRounds = f.heldRounds = 0;
        return false;
    }
    if (g_now.empty() && !f.mayGo) {
        f.nothing = true;
        return Held(f, gone ? "it is not there" : "it is empty");
    }
    Sleep(g_againMs);
    if (ReadWhole(f.path, &g_again) != error || g_again != g_now) return Held(f, "it is being written");
    if (g_now.find(std::string_view("\0\0\0\0", 4)) != std::string::npos) return Held(f, "it holds a gap of zero bytes");
    // a save caught half-way: less than half is left, or the old text ends in the middle of a line (not at a line's end:
    // that is someone taking the last keys out)
    if (f.known && f.there && (g_now.size() < f.bytes.size() / 2 || (f.bytes.starts_with(g_now) && !g_now.ends_with('\n')))) {
        if (g_now.size() != f.cutSize) f.cutRounds = 0;
        f.cutSize = g_now.size();
        const ULONGLONG now = GetTickCount64();
        if (!f.cutRounds) f.cutSince = now;
        if (++f.cutRounds < kCutRounds || now - f.cutSince < g_cutMs) return Held(f, "it looks cut off");
    }
    f.bytes.swap(g_now);
    f.there = !gone;
    f.known = true;
    f.cutRounds = f.heldRounds = 0;
    return true;
}

// ---- the copy of OblivionPerfFix.ini ----

char LowerChar(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

std::string Lower(std::string_view s)
{
    std::string r(s);
    for (char& c : r) c = LowerChar(c);
    return r;
}

std::string_view Trim(std::string_view s)  // Windows' blanks: every character up to the space
{
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= 0x20) s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= 0x20) s.remove_suffix(1);
    return s;
}

// A file whose reading is left to Windows (see the top).
bool LeftToWindows(const std::string& b)
{
    if (b.find('\0') != std::string::npos) return true;
    // the test Windows itself makes (a plain text of a few words can pass for UTF-16)
    using IsTextUnicodeFn = BOOLEAN(NTAPI*)(const void*, ULONG, INT*);
    static const IsTextUnicodeFn isTextUnicode =
        reinterpret_cast<IsTextUnicodeFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlIsTextUnicode"));
    if (isTextUnicode && isTextUnicode(b.data(), static_cast<ULONG>(b.size()), nullptr)) return true;
    CPINFO cp{};
    if (GetCPInfo(CP_ACP, &cp) && cp.MaxCharSize == 1) return false;
    for (const char c : b)
        if (static_cast<unsigned char>(c) >= 0x80) return true;
    return false;
}

bool BuildCopy(const std::string& b)
{
    g_copy.clear();
    if (LeftToWindows(b)) return false;
    std::string section;  // lower case + '\n'
    bool used = false;    // in a section, and in its first block
    std::unordered_set<std::string> sections;
    for (size_t at = 0; at < b.size();) {
        size_t end = b.find_first_of("\r\n", at);
        if (end == std::string::npos) end = b.size();
        const std::string_view line = Trim(std::string_view(b).substr(at, end - at));
        at = end + 1;
        if (line.empty() || line.front() == ';') continue;
        if (line.size() > kMaxLine) return false;
        if (line.front() == '[') {  // up to the ']', or the whole line without one
            const size_t close = line.find(']');
            section = Lower(Trim(line.substr(1, close == std::string_view::npos ? close : close - 1)));
            used = sections.insert(section).second;  // a section given again: only its first block counts
            section += '\n';
            continue;
        }
        const size_t eq = line.find('=');
        if (!used || eq == std::string_view::npos) continue;
        std::string_view value = Trim(line.substr(eq + 1));
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front())
            value = value.substr(1, value.size() - 2);
        g_copy.try_emplace(section + Lower(Trim(line.substr(0, eq))), value);  // a key given again: the first counts
    }
    return true;
}

bool AppendName(LPCWSTR s, std::string* out)  // lower case; false: not ASCII
{
    for (; *s; ++s) {
        if (*s >= 0x80) return false;
        *out += LowerChar(static_cast<char>(*s));
    }
    return true;
}

}  // namespace

IniCopy IniCopyFind(LPCWSTR section, LPCWSTR key, LPCWSTR file, std::wstring* value)
{
    if (g_thread.load(std::memory_order_relaxed) != GetCurrentThreadId() || !g_copyUsable) return IniCopy::NotMine;
    if (!section || !key || !file || _wcsicmp(file, g_shipped.path.c_str()) != 0) return IniCopy::NotMine;
    std::string k;
    if (!AppendName(section, &k)) return IniCopy::NotMine;
    k += '\n';
    if (!AppendName(key, &k)) return IniCopy::NotMine;
    const auto it = g_copy.find(k);
    if (it == g_copy.end()) return IniCopy::Missing;
    const std::string& v = it->second;
    value->assign(v.size(), L'\0');  // one byte is one character here (LeftToWindows)
    if (!v.empty()) MultiByteToWideChar(CP_ACP, 0, v.data(), static_cast<int>(v.size()), value->data(), static_cast<int>(value->size()));
    return IniCopy::Found;
}

bool IniRound(LPCWSTR shippedIni)
{
    if (g_shipped.path != shippedIni) {
        g_shipped.path = shippedIni;
        g_custom.path = g_shipped.path.substr(0, g_shipped.path.find_last_of(L"\\/") + 1) + L"OblivionPerfFixCustom.ini";
    }
    g_thread.store(GetCurrentThreadId(), std::memory_order_relaxed);
    CustomIniByRound(true);
    if (LookAt(g_shipped)) {
        g_copyUsable = BuildCopy(g_shipped.bytes);
        g_owed = true;
    }
    if (LookAt(g_custom) && CustomIniTake(shippedIni, g_custom.there ? &g_custom.bytes : nullptr)) g_owed = true;
    if (!g_owed || !KeysReadable()) return false;
    g_owed = false;
    return true;
}

bool IniRoundWaits() { return g_owed; }

bool IniRoundConfirm()
{
    if (g_copyUsable) return true;
    const DWORD error = ReadWhole(g_shipped.path, &g_now);
    const bool gone = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    const bool same = g_shipped.known ? !error && g_now == g_shipped.bytes : (!error || gone) && g_now.empty();
    g_owed = !same;
    return same;
}

void IniRoundTestReset(unsigned againMs, unsigned cutMs)
{
    for (File* const f : {&g_shipped, &g_custom}) {
        f->path.clear();
        f->bytes.clear();
        f->known = f->there = false;
        f->cutSize = 0;
        f->cutRounds = f->heldRounds = 0;
        f->nothing = false;
    }
    g_againMs = againMs;
    g_cutMs = cutMs;
    g_copyUsable = g_owed = false;
    g_copy.clear();
    g_thread.store(0, std::memory_order_relaxed);
    CustomIniByRound(false);
}


}  // namespace opf
