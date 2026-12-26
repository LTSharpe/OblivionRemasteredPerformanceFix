// MenuFilePrefetch (worker s050first, 2026-12-09; S-050 / S-051): at start-up a low-priority helper thread reads the old
// engine's loose menu files (Data\Menus and its sub-folders: 80 XML files, 1.1 MB in build 19115871) once, start to end,
// so that the first time each menu is opened in a session its file is already in Windows' file cache and has already been
// checked by the virus scanner.
//
// What the game does (game behaviour, also without OblivionPerfFix; our reading of build 19115871): every old-engine menu
// (dialogue, journal, container, barter, ...) is built at each open from its XML file; the OblivionThread's menu file
// loader (exe+0x66F8950) opens each file and its included prefab files through the old engine's FileFinder and reads them
// while the game thread waits for that thread (the frame's pairing wait). MenuFileCache keeps a file's text only from its
// second identical read on, so the first open of each menu in a session reads its files from disk. When those files are
// "cold" the reads are slow: in our logs a start-up's ~24-39 menu-file reads cost 7-22 ms when warm and 96-161 ms when
// cold (3.4-5.0 ms per file), and the cold start-ups follow Windows Defender's signature updates (which make the scanner
// check every file again at its next open: 12-03 21:34 -> a play session at 21:35, 12-04 09:35 -> 09:44, 12-04 21:36 ->
// 21:38, 12-07 08:23 -> 08:52, 12-09 10:52 -> 10:57). In that play the first conversation's open (two menu files) had a
// pairing wait of 23.5 ms against 6.4 ms at the second conversation (findings s050open, s050first). All bench runs were
// warm, so the gain in a cold start-up is not yet measured (should help, unproven); it covers a virus-definition update
// before the game starts, not one during a session; tested on an NVMe disk only.
//
// What this does: right after our start-up one thread at the lowest priority, with a low I/O priority hint on each file,
// walks <project>\Content\Dev\ObvData\Data\Menus (the folder of the game's own literal "Dev/ObvData/Data/Plugins.txt", as
// PluginPrefetch finds it; reparse points and files deployed as symbolic links are not followed) and reads every file in it once into one reused 256 KB buffer,
// then exits. Nothing is kept and nothing of the game is touched: Windows keeps the pages in its file cache (standby memory
// it gives back whenever anything needs it) and the scanner remembers that the unchanged files were checked. Caps: 4096
// files, 16 MB per file, 64 MB in all (a menu mod's extra files are read too, within the caps, unless they are symbolic links). Missing folder: one log
// line, nothing read.
// Identical: only reads; the game reads the same bytes, from the cache instead of the disk.
//
// Key MenuFilePrefetch: 0 = off; 1 = read the menu files once at start-up (both routes).
#include "common.h"

#include <string>
#include <vector>

namespace opf {
namespace {

constexpr size_t kBuffer = 256 * 1024;
constexpr size_t kMaxFiles = 4096;
constexpr uint64_t kMaxFile = 16ull << 20, kMaxTotal = 64ull << 20;
constexpr int kMaxDepth = 16;

std::wstring g_menuShown;  // g_menuDir for the log, without the folder the game is in
std::wstring g_menuDir;  // ...\Content\Dev\ObvData\Data\Menus (no trailing separator)

double QpcMs()
{
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1000.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * f;
}

double ProcessAgeS()
{
    FILETIME c, e, k, u, now;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0;
    GetSystemTimeAsFileTime(&now);
    const uint64_t a = (static_cast<uint64_t>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
    const uint64_t b = (static_cast<uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    return b > a ? static_cast<double>(b - a) / 1e7 : 0;
}

// The files under dir (recursive, no reparse points, at most kMaxFiles, depth kMaxDepth), in the folder's own order.
void Collect(const std::wstring& dir, int depth, std::vector<std::wstring>* out)
{
    if (depth > kMaxDepth || out->size() >= kMaxFiles) return;
    WIN32_FIND_DATAW fd;
    const HANDLE f = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (f == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> subs;
    do {
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;  // links / junctions are not followed
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) subs.push_back(dir + L"\\" + fd.cFileName);
        else if (out->size() < kMaxFiles) out->push_back(dir + L"\\" + fd.cFileName);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    for (const std::wstring& s : subs) Collect(s, depth + 1, out);
}

// One file read start to end (at most cap bytes); returns the bytes read; *opened = it was a disk file and opened.
uint64_t ReadOnce(const std::wstring& path, uint8_t* buf, uint64_t cap, bool* opened)
{
    *opened = false;
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (GetFileType(h) != FILE_TYPE_DISK) {
        CloseHandle(h);
        return 0;
    }
    *opened = true;
    FILE_IO_PRIORITY_HINT_INFO hint{IoPriorityHintLow};
    SetFileInformationByHandle(h, FileIoPriorityHintInfo, &hint, sizeof hint);  // best effort
    uint64_t total = 0;
    while (total < cap) {
        DWORD got = 0;
        // Never ask for more than is left of cap (the per-file or the total budget; #84: a whole buffer here overshot it).
        const uint64_t want = cap - total < kBuffer ? cap - total : kBuffer;
        if (!ReadFile(h, buf, static_cast<DWORD>(want), &got, nullptr) || got == 0) break;
        total += got;
    }
    CloseHandle(h);
    return total;
}

DWORD WINAPI PrefetchThread(void*)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    const double t0 = QpcMs(), age0 = ProcessAgeS();
    MenuFilePrefetchResult r{};
    MenuFilePrefetchRun(g_menuDir, &r);
    if (r.files == 0) {
        Log("[menuprefetch] MenuFilePrefetch: no menu file found under %ls, nothing read", g_menuShown.c_str());
        return 0;
    }
    Log("[menuprefetch] MenuFilePrefetch: %d menu files read (%llu KB) in %.1f ms, slowest %.2f ms (%ls); process age %.1f -> %.1f s",
        r.files, static_cast<unsigned long long>(r.bytes >> 10), QpcMs() - t0, r.slowestMs,
        r.slowest.empty() ? L"-" : r.slowest.c_str() + (r.slowest.size() > g_menuDir.size() ? g_menuDir.size() + 1 : 0), age0,
        ProcessAgeS());
    return 0;
}

}  // namespace

// The menu folder from the exe's path and the game's literal; empty when either does not fit (public for the self-test).
std::wstring MenuFilePrefetchDir(const std::wstring& exePath, const wchar_t* literal)
{
    std::wstring data = PluginPrefetchDataDir(exePath, literal);  // ...\Content\Dev\ObvData\Data\ (trailing separator)
    if (data.empty()) return {};
    return data + L"Menus";
}

// Reads every file under dir once (the thread's work; synchronous; public for the self-test).
void MenuFilePrefetchRun(const std::wstring& dir, MenuFilePrefetchResult* r)
{
    *r = MenuFilePrefetchResult{};
    std::vector<std::wstring> files;
    Collect(dir, 0, &files);
    if (files.empty()) return;
    uint8_t* const buf = static_cast<uint8_t*>(VirtualAlloc(nullptr, kBuffer, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!buf) return;
    for (const std::wstring& p : files) {
        if (r->bytes >= kMaxTotal) break;
        const double f0 = QpcMs();
        bool opened = false;
        const uint64_t left = kMaxTotal - r->bytes;
        const uint64_t got = ReadOnce(p, buf, left < kMaxFile ? left : kMaxFile, &opened);
        if (!opened) continue;
        const double ms = QpcMs() - f0;
        ++r->files;
        r->bytes += got;
        if (ms > r->slowestMs) {
            r->slowestMs = ms;
            r->slowest = p;
        }
    }
    VirtualFree(buf, 0, MEM_RELEASE);
}

void StartMenuFilePrefetch(int key)
{
    if (key != 1) {
        Log("[menuprefetch] MenuFilePrefetch off in OblivionPerfFix.ini");
        return;
    }
    if (!PluginPrefetchFindLiteral(Game())) {
        Log("[menuprefetch] MenuFilePrefetch not started: the game's data folder path was not found in the exe");
        return;
    }
    wchar_t exe[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    g_menuDir = n && n < MAX_PATH ? MenuFilePrefetchDir(std::wstring(exe, n), L"Dev/ObvData/Data/Plugins.txt") : std::wstring();
    if (g_menuDir.empty()) {
        Log("[menuprefetch] MenuFilePrefetch not started: the exe is not in <project>\\Binaries\\Win64");
        return;
    }
    g_menuShown = InsideGameFolder(std::wstring(exe, n), g_menuDir);
    if (HANDLE t = CreateThread(nullptr, 0, PrefetchThread, nullptr, 0, nullptr)) {
        CloseHandle(t);
        Log("[menuprefetch] MenuFilePrefetch: reading the menu files under %ls once (low priority thread)", g_menuShown.c_str());
    } else {
        Log("[menuprefetch] MenuFilePrefetch not started: no thread (error %lu)", GetLastError());
    }
}

}  // namespace opf
