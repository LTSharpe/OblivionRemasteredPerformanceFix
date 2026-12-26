// OblivionPerfFixCustom.ini self-test (customini, 2026-12-21), included by selftest.cpp. No game code: a temporary folder
// with an OblivionPerfFix.ini and the player's custom file next to it, read through LoadConfig and the DLL's ini reads
// (common.h routes GetPrivateProfileIntW / GetPrivateProfileStringW to opf::IniInt / opf::IniString).
// Checks: no custom file = Windows' reads (same values, one "no custom" log line); a custom key wins; a key not in it and a
// key with an empty value come from the shipped ini; UTF-8 with and without a BOM, UTF-16 LE with a BOM; CRLF and LF;
// ';' and '#' comments; names without regard to case; quotes; a key given twice (first wins, one warning); an empty file
// and an unreadable file (ignored, one line, no crash); an unknown key and an unknown section warned; live reload (a
// change, a removal); a file not named OblivionPerfFix.ini never looks at a custom file; the custom file's integers read
// as Windows reads the same text in an ini (17 spellings); a long key given twice (the warning cut to fit); a section given
// twice (merged, warned once); CR-only line ends; the commented-out file the DLL creates when there is none (created,
// zero overrides, an existing file untouched, not next to a benchmark-aside file, an unwritable or missing folder).
#pragma once
#include <sddl.h>
#pragma comment(lib, "advapi32.lib")  // the self-test only (a folder that cannot be written); the DLL stays KERNEL32-only
namespace customini {

static std::vector<std::string> g_lines;
static void Sink(const char* line) { g_lines.push_back(line); }
static bool Logged(const char* part)
{
    for (const std::string& l : g_lines)
        if (l.find(part) != std::string::npos) return true;
    return false;
}
static void Put(const wchar_t* path, const void* data, size_t n)
{
    if (FILE* f = _wfsopen(path, L"wb", _SH_DENYNO)) { fwrite(data, 1, n, f); fclose(f); }
}
static void PutText(const wchar_t* path, const char* text) { Put(path, text, strlen(text)); }
// Windows' own reads (the names themselves are routed to opf::IniInt / IniString in every file that includes common.h)
static UINT RealInt(LPCWSTR s, LPCWSTR k, INT d, LPCWSTR f)
{
    using Fn = UINT(WINAPI*)(LPCWSTR, LPCWSTR, INT, LPCWSTR);
    static const Fn fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetPrivateProfileIntW"));
    return fn(s, k, d, f);
}
static DWORD RealString(LPCWSTR s, LPCWSTR k, LPCWSTR d, LPWSTR o, DWORD n, LPCWSTR f)
{
    using Fn = DWORD(WINAPI*)(LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, DWORD, LPCWSTR);
    static const Fn fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetPrivateProfileStringW"));
    return fn(s, k, d, o, n, f);
}

static void Run()
{
    using namespace opf;
    CreateDirectoryW(L"customini_t", nullptr);
    const wchar_t* ship = L"customini_t\\OblivionPerfFix.ini";
    const wchar_t* cust = L"customini_t\\OblivionPerfFixCustom.ini";
    DeleteFileW(cust);
    CustomIniTestSetCheckMs(0);  // every read looks at the file (the DLL: every 250 ms)
    LogSetSink(Sink);
    PutText(ship, "[General]\r\nStatsIntervalSeconds=30\r\n[Fixes]\r\nBoneUploadStores=1\r\nRdgSubmitBatch=16\r\nClothConfigCache=1\r\n");

    // no custom file: exactly Windows' reads
    {
        const Config c = LoadConfig(ship);
        Check(c.boneUploadStores && c.rdgSubmitBatch == 16 && c.statsIntervalSeconds == 30 && CustomIniOverrides() == 0,
              "CustomIni: no custom file: the shipped ini's values, no override");
        bool same = true;
        const wchar_t* keys[] = {L"BoneUploadStores", L"RdgSubmitBatch", L"ClothConfigCache", L"NotThere"};
        for (const wchar_t* k : keys) {
            same &= IniInt(L"Fixes", k, 7, ship) == RealInt(L"Fixes", k, 7, ship);
            wchar_t a[64], b[64];
            const DWORD na = RealString(L"Fixes", k, L"d", a, 64, ship);
            const DWORD nb = IniString(L"Fixes", k, L"d", b, 64, ship);
            same &= na == nb && wcscmp(a, b) == 0;
        }
        Check(same, "CustomIni: no custom file: int and string reads equal Windows' reads");
        g_lines.clear();
        CustomIniReport(true);
        Check(g_lines.size() == 1 && Logged("no OblivionPerfFixCustom.ini"), "CustomIni: no custom file: one start-up line says so");
    }

    // the player's example (LF, no BOM): their keys win, the others come from the shipped ini
    PutText(cust, "[Fixes]\nBoneUploadStores=0\n\n[General]\nStatsIntervalSeconds=45\n");
    {
        const Config c = LoadConfig(ship);
        Check(!c.boneUploadStores && c.statsIntervalSeconds == 45, "CustomIni: custom keys win (LF, no BOM)");
        Check(c.rdgSubmitBatch == 16 && c.clothConfigCache, "CustomIni: keys not in the custom file come from OblivionPerfFix.ini");
        g_lines.clear();
        CustomIniReport(true);
        Check(Logged("OblivionPerfFixCustom.ini found: 2 setting(s)") && Logged("[Fixes] BoneUploadStores=0 (OblivionPerfFix.ini: 1)") &&
                  Logged("[General] StatsIntervalSeconds=45 (OblivionPerfFix.ini: 30)"),
              "CustomIni: start-up lines: found with the count, each override with the shipped value");
        g_lines.clear();
        CustomIniWarnUnknown();
        Check(g_lines.empty(), "CustomIni: known keys give no warning");
    }

    // CRLF, a UTF-8 BOM, comments, case, quotes, an empty value, a duplicate, unknown key and section, a stray line
    PutText(cust, "\xEF\xBB\xBF; my changes\r\n# also a comment\r\n[fixes]\r\n;RdgSubmitBatch=1\r\n#ClothConfigCache=0\r\n"
                  "rdgsubmitbatch = \"8\"\r\nRdgSubmitBatch=4\r\nClothConfigCache=\r\nBoneUploadStore=0\r\njunk line\r\n"
                  "[Fixz]\r\nBoneUploadStores=0\r\n");
    {
        const Config c = LoadConfig(ship);
        Check(c.rdgSubmitBatch == 8, "CustomIni: CRLF + UTF-8 BOM: [fixes] rdgsubmitbatch = \"8\" read (case, blanks, quotes; first of two)");
        Check(c.clothConfigCache && c.boneUploadStores, "CustomIni: comments and an empty value fall back to OblivionPerfFix.ini");
        g_lines.clear();
        CustomIniReport(true);
        CustomIniWarnUnknown();
        Check(Logged("ClothConfigCache is empty: OblivionPerfFix.ini's value is used"), "CustomIni: an empty value is logged as falling back");
        Check(Logged("RdgSubmitBatch is given again: the first value (line 6) is used"), "CustomIni: a key given twice: warned, first wins");
        Check(Logged("line 10: not a key=value line"), "CustomIni: a stray line: warned");
        Check(Logged("line 9: [fixes] BoneUploadStore is not a setting this version reads"), "CustomIni: an unknown key: warned");
        Check(Logged("line 12: [Fixz] is not a section"), "CustomIni: an unknown section: warned");
    }

    // UTF-16 LE with a BOM (Notepad's "Unicode")
    {
        const wchar_t text[] = L"\xFEFF[Fixes]\r\nRdgSubmitBatch=12\r\n";
        Put(cust, text, sizeof text - sizeof(wchar_t));
        Check(LoadConfig(ship).rdgSubmitBatch == 12, "CustomIni: UTF-16 LE with a BOM read");
    }

    // empty file, then an unreadable one: ignored with one line, nothing overridden
    {
        PutText(cust, "");
        const Config c = LoadConfig(ship);
        g_lines.clear();
        CustomIniReport(true);
        Check(c.boneUploadStores && c.rdgSubmitBatch == 16 && CustomIniOverrides() == 0 && g_lines.size() == 1 && Logged("holds no settings"),
              "CustomIni: an empty file: ignored, one line");
        PutText(cust, "[Fixes]\r\nRdgSubmitBatch=2\r\n");
        PutText(L"customini_t\\other.ini", "[Fixes]\r\nRdgSubmitBatch=16\r\n");
        CustomIniTestSetCheckMs(0);  // a first look again (no earlier contents to keep)
        HANDLE lock = CreateFileW(cust, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        const Config u = LoadConfig(ship);
        g_lines.clear();
        CustomIniReport(true);
        Check(lock != INVALID_HANDLE_VALUE && u.rdgSubmitBatch == 16 && g_lines.size() == 1 && Logged("could not be read (error 32)"),
              "CustomIni: an unreadable file: ignored, one line, no crash");
        LoadConfig(ship);
        g_lines.clear();
        CustomIniReport(false);  // the start-up report above already said it: still unreadable is not logged again
        Check(g_lines.empty(), "CustomIni: still unreadable at later looks: not logged again");
        if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
        Check(LoadConfig(ship).rdgSubmitBatch == 2, "CustomIni: readable again: read at the next look");
        // locked while being saved after it was read: the values read before stay until it can be read again
        lock = CreateFileW(cust, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        {
            ULARGE_INTEGER t;
            t.LowPart = ft.dwLowDateTime;
            t.HighPart = ft.dwHighDateTime;
            t.QuadPart += 10ull * 10000000;  // a new stamp, 10 s on
            ft.dwLowDateTime = t.LowPart;
            ft.dwHighDateTime = t.HighPart;
        }
        {
            HANDLE w = CreateFileW(cust, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (w != INVALID_HANDLE_VALUE) { SetFileTime(w, nullptr, nullptr, &ft); CloseHandle(w); }
        }
        Check(LoadConfig(ship).rdgSubmitBatch == 2, "CustomIni: locked during a save: the earlier values stay");
        if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    }

    // live reload: a change and a removal are read at the next look and logged once each
    {
        g_lines.clear();
        CustomIniReport(false);  // the state as now (logged once)
        PutText(cust, "[Fixes]\r\nRdgSubmitBatch=3\r\n");
        const int v = LoadConfig(ship).rdgSubmitBatch;
        g_lines.clear();
        CustomIniReport(false);
        const bool changed = Logged("changed: OblivionPerfFixCustom.ini found: 1 setting(s)");
        g_lines.clear();
        CustomIniReport(false);
        Check(v == 3 && changed && g_lines.empty(), "CustomIni: live: a changed file is read at the next look, logged once");
        DeleteFileW(cust);
        const Config c = LoadConfig(ship);
        g_lines.clear();
        CustomIniReport(false);
        Check(c.rdgSubmitBatch == 16 && CustomIniOverrides() == 0 && Logged("OblivionPerfFixCustom.ini removed"),
              "CustomIni: live: a removed file gives the shipped values back, logged");
    }

    // only OblivionPerfFix.ini looks at a custom file; enumeration reads go to Windows
    {
        PutText(cust, "[Fixes]\r\nRdgSubmitBatch=5\r\n");
        PutText(L"customini_t\\XOblivionPerfFix.ini", "[Fixes]\r\nRdgSubmitBatch=16\r\n");
        Check(LoadConfig(L"customini_t\\other.ini").rdgSubmitBatch == 16 && LoadConfig(L"customini_t\\XOblivionPerfFix.ini").rdgSubmitBatch == 16 &&
                  LoadConfig(ship).rdgSubmitBatch == 5,
              "CustomIni: other ini files are read by Windows alone");
        wchar_t names[256] = {};
        const DWORD n = IniString(L"Fixes", nullptr, L"", names, 256, ship);
        Check(n > 0 && wcscmp(names, L"BoneUploadStores") == 0, "CustomIni: key enumeration (null key) is Windows' own");
        wchar_t cut[4];
        PutText(cust, "[Fixes]\r\nSomeFile=abcdefgh\r\n");
        const DWORD m = IniString(L"Fixes", L"SomeFile", L"", cut, 4, ship);
        Check(m == 3 && wcscmp(cut, L"abc") == 0, "CustomIni: a string override is cut to the buffer as Windows cuts it");
    }

    // integers: the custom file's reading equals Windows' reading of the same text in an ini
    {
        const char* vals[] = {"0", "1", "-1", "+7", " 42", "0x10", "0X1f", "-0x10", "0b101", "0o17", "12abc", "abc", "1.5",
                              "4294967295", "4294967296", "99999999999", "0x"};
        bool all = true;
        for (const char* v : vals) {
            char line[128];
            sprintf_s(line, "[Fixes]\r\nK=%s\r\n", v);
            PutText(cust, line);
            PutText(L"customini_t\\ref.ini", line);
            CustomIniTestSetCheckMs(0);  // a full re-read: two writes of the same size within one file-time tick have the same stamp
            const UINT mine = IniInt(L"Fixes", L"K", 77, ship);
            const UINT win = RealInt(L"Fixes", L"K", 77, L"customini_t\\ref.ini");
            if (mine != win) {
                printf("      K=%s: custom %u, Windows %u\n", v, mine, win);
                all = false;
            }
        }
        Check(all, "CustomIni: 17 integer spellings read as Windows reads them");
    }

    // a key name of over 400 characters given twice: the warning is cut to fit, no crash
    {
        std::string longKey(450, 'K');
        std::string text = "[Fixes]\r\n" + longKey + "=1\r\n" + longKey + "=2\r\n[" + std::string(420, 'S') + "]\r\n" + longKey +
                           "=1\r\n" + longKey + "=2\r\n";
        PutText(cust, text.c_str());
        CustomIniTestSetCheckMs(0);
        const Config c = LoadConfig(ship);
        g_lines.clear();
        CustomIniReport(true);
        size_t again = 0, longest = 0;
        for (const std::string& l : g_lines)
            if (l.find("is given again") != std::string::npos) {
                ++again;
                longest = (std::max)(longest, l.size());  // the 400-byte message plus the log's prefix
            }
        Check(c.rdgSubmitBatch == 16 && again == 2 && longest < 460, "CustomIni: a 450-character key given twice (two sections): warned, cut to fit, no crash");
    }

    // a section given twice is merged (Windows would use only its first block), warned once per section
    {
        PutText(cust, "[Fixes]\r\nRdgSubmitBatch=4\r\n[General]\r\nStatsIntervalSeconds=40\r\n[Fixes]\r\nBoneUploadStores=0\r\n"
                      "[fixes]\r\nClothConfigCache=0\r\n");
        const Config c = LoadConfig(ship);
        g_lines.clear();
        CustomIniReport(true);
        size_t warned = 0;
        for (const std::string& l : g_lines) warned += l.find("appears again") != std::string::npos;
        Check(c.rdgSubmitBatch == 4 && !c.boneUploadStores && !c.clothConfigCache && c.statsIntervalSeconds == 40,
              "CustomIni: a section given twice (three blocks): the keys of every block are used");
        Check(warned == 1 && Logged("line 5: [Fixes] appears again (first at line 1)"), "CustomIni: a section given again: warned once");
    }

    // CR-only line ends (as Windows splits them)
    {
        PutText(cust, "[Fixes]\rRdgSubmitBatch=6\rBoneUploadStores=0\r");
        const Config c = LoadConfig(ship);
        Check(c.rdgSubmitBatch == 6 && !c.boneUploadStores, "CustomIni: CR-only line ends: each line read");
    }

    // The commented-out file the DLL creates when there is none (CustomIniCreateTemplate)
    {
        CreateDirectoryW(L"customini_t\\tpl", nullptr);
        const wchar_t* tShip = L"customini_t\\tpl\\OblivionPerfFix.ini";
        const wchar_t* tCust = L"customini_t\\tpl\\OblivionPerfFixCustom.ini";
        const wchar_t* tAside = L"customini_t\\tpl\\OblivionPerfFixCustom.ini.benchmark-aside";
        PutText(tShip, "[General]\r\nStatsIntervalSeconds=30\r\n[Fixes]\r\nBoneUploadStores=1\r\nRdgSubmitBatch=16\r\nClothConfigCache=1\r\n");
        DeleteFileW(tCust);
        CustomIniTestSetCheckMs(0);
        LoadConfig(tShip);
        g_lines.clear();
        const bool made = CustomIniCreateTemplate(tShip);
        std::string bytes;
        if (FILE* f = _wfsopen(tCust, L"rb", _SH_DENYNO)) {
            char b[4096];
            size_t n;
            while ((n = fread(b, 1, sizeof b, f)) > 0) bytes.append(b, n);
            fclose(f);
        }
        bool ascii = !bytes.empty(), crlf = true, comments = true;
        for (size_t i = 0; i < bytes.size(); ++i) {
            const unsigned char ch = static_cast<unsigned char>(bytes[i]);
            ascii &= ch < 0x80 && (ch >= 0x20 || ch == '\r' || ch == '\n');
            if (ch == '\n') crlf &= i > 0 && bytes[i - 1] == '\r';
            if (ch == '\r') crlf &= i + 1 < bytes.size() && bytes[i + 1] == '\n';
            if (i == 0 || bytes[i - 1] == '\n') comments &= ch == ';';
        }
        Check(made && Logged("created OblivionPerfFixCustom.ini") && ascii && crlf && comments && bytes.size() > 200,
              "CustomIni: template: created when missing; ASCII, CRLF, every line a ';' comment");
        const Config c = LoadConfig(tShip);
        bool same = true;
        const wchar_t* keys[] = {L"BoneUploadStores", L"RdgSubmitBatch", L"ClothConfigCache", L"NotThere"};
        for (const wchar_t* k : keys) same &= IniInt(L"Fixes", k, 7, tShip) == RealInt(L"Fixes", k, 7, tShip);
        const size_t createdLines = g_lines.size();
        CustomIniReport(false);  // counted as reported when created: not logged again as a change
        const bool quiet = g_lines.size() == createdLines;
        g_lines.clear();
        CustomIniReport(true);
        Check(c.boneUploadStores && c.rdgSubmitBatch == 16 && c.statsIntervalSeconds == 30 && same && CustomIniOverrides() == 0 && quiet &&
                  g_lines.size() == 1 && Logged("found but holds no settings"),
              "CustomIni: template: parses to zero overrides (Windows' reads), start-up log says so, no change line");
        g_lines.clear();
        CustomIniWarnUnknown();
        Check(g_lines.empty(), "CustomIni: template: no unknown-key warning");

        // an existing file (the player's) is never written: same bytes, same time stamp
        PutText(tCust, "[Fixes]\r\nBoneUploadStores=0\r\n");
        WIN32_FILE_ATTRIBUTE_DATA a0{}, a1{};
        GetFileAttributesExW(tCust, GetFileExInfoStandard, &a0);
        Sleep(20);
        g_lines.clear();
        const bool again = CustomIniCreateTemplate(tShip);
        GetFileAttributesExW(tCust, GetFileExInfoStandard, &a1);
        std::string now;
        if (FILE* f = _wfsopen(tCust, L"rb", _SH_DENYNO)) {
            char b[256];
            const size_t n = fread(b, 1, sizeof b, f);
            now.assign(b, n);
            fclose(f);
        }
        Check(!again && g_lines.empty() && now == "[Fixes]\r\nBoneUploadStores=0\r\n" &&
                  CompareFileTime(&a0.ftLastWriteTime, &a1.ftLastWriteTime) == 0 && a0.nFileSizeLow == a1.nFileSizeLow,
              "CustomIni: template: an existing file is untouched (bytes, size, time stamp), nothing logged");

        // the runner's set-aside copy is there: no template in its place, one line saying where the file is
        DeleteFileW(tCust);
        PutText(tAside, "[Fixes]\r\nBoneUploadStores=0\r\n");
        g_lines.clear();
        const bool asideMade = CustomIniCreateTemplate(tShip);
        Check(!asideMade && GetFileAttributesW(tCust) == INVALID_FILE_ATTRIBUTES && g_lines.size() == 1 && Logged("benchmark-aside is here"),
              "CustomIni: template: not created while a benchmark-aside file is there; one line says so");
        DeleteFileW(tAside);

        // a dated copy left by a restore conflict does not block the template, is named in one plain line, and the old
        // "run set your settings aside" hint is not shown
        const wchar_t* tDated = L"customini_t\\tpl\\OblivionPerfFixCustom.ini.benchmark-aside-20261221-120000";
        PutText(tDated, "[Fixes]\r\nBoneUploadStores=0\r\n");
        g_lines.clear();
        const bool datedMade = CustomIniCreateTemplate(tShip);
        Check(datedMade && GetFileAttributesW(tCust) != INVALID_FILE_ATTRIBUTES && Logged("OblivionPerfFixCustom.ini.benchmark-aside-20261221-120000") &&
                  !Logged("set your own settings aside"),
              "CustomIni: template: a dated leftover does not block it; one line names the file");
        // ... and with the exact name there too: still blocked
        DeleteFileW(tCust);
        PutText(tAside, "[Fixes]\r\nBoneUploadStores=0\r\n");
        g_lines.clear();
        const bool bothMade = CustomIniCreateTemplate(tShip);
        Check(!bothMade && GetFileAttributesW(tCust) == INVALID_FILE_ATTRIBUTES && Logged("benchmark-aside is here"),
              "CustomIni: template: the exact aside name still blocks it (dated copy or not)");
        DeleteFileW(tAside);
        DeleteFileW(tDated);
        DeleteFileW(tCust);

        // a folder that cannot be written (read and list only), and one that does not exist: one line each, carry on
        PSECURITY_DESCRIPTOR sd = nullptr;
        bool roOk = false;
        // read, list and delete (so it can be removed afterwards), but no file may be added
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;GRGXSD;;;WD)", SDDL_REVISION_1, &sd, nullptr)) {
            SECURITY_ATTRIBUTES sa{sizeof sa, sd, FALSE};
            if (CreateDirectoryW(L"customini_t\\ro", &sa)) {
                g_lines.clear();
                const bool roMade = CustomIniCreateTemplate(L"customini_t\\ro\\OblivionPerfFix.ini");
                roOk = !roMade && GetFileAttributesW(L"customini_t\\ro\\OblivionPerfFixCustom.ini") == INVALID_FILE_ATTRIBUTES &&
                       g_lines.size() == 1 && Logged("could not create an empty OblivionPerfFixCustom.ini") && Logged("(error 5)");
                RemoveDirectoryW(L"customini_t\\ro");
            }
            LocalFree(sd);
        }
        Check(roOk, "CustomIni: template: a folder that cannot be written: not created, one line (error 5), no crash");
        g_lines.clear();
        const bool noDir = CustomIniCreateTemplate(L"customini_t\\nodir\\OblivionPerfFix.ini");
        Check(!noDir && g_lines.size() == 1 && Logged("could not create"), "CustomIni: template: a missing folder: not created, one line");
        DeleteFileW(tCust);
        DeleteFileW(tShip);
        RemoveDirectoryW(L"customini_t\\tpl");
    }
    DeleteFileW(cust);
    LoadConfig(ship);
    LogSetSink(nullptr);
    CustomIniTestSetCheckMs(250);
    // the test folder goes
    const wchar_t* left[] = {cust, ship, L"customini_t\\other.ini", L"customini_t\\ref.ini", L"customini_t\\XOblivionPerfFix.ini"};
    for (const wchar_t* f : left) DeleteFileW(f);
    Check(RemoveDirectoryW(L"customini_t") != 0, "CustomIni: the test folder is removed at the end");
}

}  // namespace customini
