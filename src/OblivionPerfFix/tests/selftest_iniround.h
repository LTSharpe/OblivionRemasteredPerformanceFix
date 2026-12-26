// The once-a-second look at the settings files (core/ini_round.cpp), included by selftest.cpp after selftest_customini.h (its
// file writer, log sink and Windows' own reads are used here). No game code: a temporary folder.
// Checks: our copy's answers against GetPrivateProfileIntW / GetPrivateProfileStringW on made-up files (sections, case,
// blanks, quotes, comments, doubled keys and sections, line ends, encodings, long values, control characters), on files put
// together at random and on every key of the shipped ini; other threads still ask Windows; a change counts once; a locked,
// empty, deleted, cut off, zero-filled or half-written file changes nothing; the custom file appears, changes and goes;
// a file Windows reads (UTF-16) is locked at the wrong moment, or gone for good while the custom file changes.
#pragma once
#include <iterator>
#include <thread>
namespace iniround {

using customini::Put;
using customini::RealInt;
using customini::RealString;

static const wchar_t* const kShip = L"iniround_t\\OblivionPerfFix.ini";
static const wchar_t* const kCust = L"iniround_t\\OblivionPerfFixCustom.ini";

static void PutBytes(const wchar_t* path, const std::string& b) { Put(path, b.data(), b.size()); }

// One key through our reads and through Windows': the number, and the text with buffers that fit and that cut.
static bool SameKey(const wchar_t* section, const wchar_t* key)
{
    bool same = opf::IniInt(section, key, 77, kShip) == RealInt(section, key, 77, kShip) &&
                opf::IniInt(section, key, -1, kShip) == RealInt(section, key, -1, kShip);
    static wchar_t a[70000], b[70000];
    for (const DWORD size : {70000u, 256u, 5u, 2u, 1u}) {
        for (const wchar_t* def : {L"", L"C:\\Some Folder  "}) {
            wmemset(a, L'~', 300);
            wmemset(b, L'~', 300);
            const DWORD m = opf::IniString(section, key, def, a, size, kShip);
            const DWORD n = RealString(section, key, def, b, size, kShip);
            same &= m == n && wmemcmp(a, b, n + 1) == 0;  // a value can hold a zero character: compared by length
        }
    }
    return same;
}

// A fresh first look at `bytes`; true: the copy (not Windows) answers.
static bool Load(const std::string& bytes)
{
    PutBytes(kShip, bytes);
    opf::IniRoundTestReset(0, 0);
    opf::IniRound(kShip);
    std::wstring v;
    return opf::IniCopyFind(L"Fixes", L"K", kShip, &v) != opf::IniCopy::NotMine;
}

static std::string Utf16(const std::string& ascii, bool mark)
{
    std::string r = mark ? "\xFF\xFE" : "";
    for (const char c : ascii) {
        r += c;
        r += '\0';
    }
    return r;
}

static void Answers()
{
    struct Case { const char* what; std::string bytes; bool copy; };
    const std::string fixes = "[Fixes]\r\n";
    CPINFO page{};
    const bool oneByte = GetCPInfo(CP_ACP, &page) && page.MaxCharSize == 1;  // else Windows answers for characters above 127
    std::vector<Case> cases = {
        {"no section", "K=1\r\n[Other]\r\nK=2\r\n", true},
        {"sections and case", "[Other]\r\nK=1\r\n[fIXES]\r\nk=2\r\n[General]\r\nK=3\r\n", true},
        {"blanks round names", "  [ Fixes\t]\r\n\t K \t=  1  \r\n", true},
        {"section without ]", "[Fixes\r\nK=1\r\n", true},
        {"text behind ]", "[Fixes] ; x\r\nK=1\r\n[General]]\r\nK=2\r\n", true},
        {"key on the section line", "[Fixes]K=1\r\n", true},
        {"key given twice", fixes + "K=1\r\nK=2\r\n", true},
        {"key given twice, first empty", fixes + "K=\r\nK=2\r\n", true},
        {"key given twice, first without =", fixes + "K\r\nK=2\r\n", true},
        {"section given twice", "[Fixes]\r\nJ=1\r\n[General]\r\nK=5\r\n[Fixes]\r\nK=2\r\n", true},
        {"comments", fixes + ";K=1\r\n  ; K=2\r\n#K=3\r\nK=4 ; four\r\nJ=5;five\r\n", true},
        {"no line end", fixes + "K=1", true},
        {"LF", "[Fixes]\nK=1\nJ=2\n", true},
        {"CR", "[Fixes]\rK=1\rJ=2\r", true},
        {"mixed line ends", "[Fixes]\r\r\n\nK=1\n\r\n\rJ=2", true},
        {"control characters", fixes + "\x1A\x01K\x0B=\x0C" "1\x1A\r\nJ=1\x0BK=2\r\n", true},
        {"Latin letters", fixes + "K=caf\xE9 \xA0\r\nJ=\xC4\r\n; \xFC\r\n", oneByte},
        {"UTF-8 mark before the section", "\xEF\xBB\xBF[Fixes]\r\nK=1\r\n", oneByte},
        {"UTF-8 mark before a comment", "\xEF\xBB\xBF; x\r\n[Fixes]\r\nK=1\r\n", oneByte},
        {"UTF-16 with a mark", Utf16("[Fixes]\r\nK=1\r\nJ=abc\r\n", true), false},
        {"UTF-16 without a mark", Utf16("[Fixes]\r\nK=1\r\nJ=abc\r\n", false), false},
        {"a zero byte", fixes + std::string("K=1\0" "2\r\n\0\r\nJ=3\r\n", 15), false},
        {"a text Windows takes for UTF-16", "[Fixes]\nK=1\n;bush can bush for and app for hid the facts the and for two for break one break app for two "
            "break two break facts facts break this break bush break two facts the break the break hid", false},
        {"a value of 60000", fixes + "K=" + std::string(60000, 'x') + "\r\nJ=2\r\n", true},
        {"a value of 70000 (Windows cuts it)", fixes + "K=" + std::string(70000, 'x') + "\r\nJ=2\r\n", false},
        {"a comment of 70000", fixes + ";" + std::string(70000, 'x') + "\r\nK=2\r\n", true},
        {"nothing but blank lines", "\r\n  \r\n", true},
    };
    // values, each as K=
    for (const char* v : {"", "   ", "\"1\"", "'1'", "\"", "\"\"", "\" 1 \"", "\"1", "1\"", "\"a\" b", "'1\"", "\"''\"", "\" \"", "\"1\" ", "a=b", "0001", "-",
                          "-5", "+7", "+ 1", "- 1", "0x1F", "0X1F", "-0x10", "0b101", "0o17", "0x", "12abc", "abc", "1.5", "4294967295", "4294967296",
                          "99999999999", "D:\\a folder\\b.txt"})
        cases.push_back({v, fixes + "K=" + v + "\r\nJ=1\r\n", true});
    // GetPrivateProfileIntW looks at 255 characters
    for (const int n : {254, 255, 256, 400}) {
        cases.push_back({"zeros, then 5", fixes + "K=" + std::string(static_cast<size_t>(n), '0') + "5\r\n", true});
        cases.push_back({"blanks in quotes, then 5", fixes + "K=\"" + std::string(static_cast<size_t>(n), ' ') + "5\"\r\n", true});
        cases.push_back({"ones", fixes + "K=" + std::string(static_cast<size_t>(n), '1') + "\r\n", true});
    }
    int bad = 0, notCopied = 0;
    for (const Case& c : cases) {
        if (Load(c.bytes) != c.copy) {
            printf("      %s: %s\n", c.what, c.copy ? "left to Windows" : "answered by the copy");
            ++notCopied;
        }
        for (const wchar_t* section : {L"Fixes", L"General", L"FIXES"})
            for (const wchar_t* key : {L"K", L"k", L"J", L"#K", L"NotThere"})
                if (!SameKey(section, key)) {
                    printf("      %s: [%ls] %ls differs from Windows\n", c.what, section, key);
                    ++bad;
                }
    }
    char what[160];
    sprintf_s(what, "IniRound: %zu made-up files read as Windows reads them", cases.size());
    Check(bad == 0, what);
    Check(notCopied == 0, "IniRound: plain text is answered by our copy, the odd encodings by Windows");

    // files put together at random (always the same ones)
    static const char* const parts[] = {"[Fixes]", "[fixes]", "[General]", "[ Fixes ]", "[Fixes", "[]", "]", "[", ";", "K", "k", "Key", "J", "=", "=", " ", "\t",
                                        "\"", "'", "1", "0", "-", "+", "0x1F", "0b11", "0X2", "#", "\r\n", "\r\n", "\n", "\r", "\x1A", "\x0B", "abc",
                                        "1.5", "; c", "K=1", "J=2", "\n[Fixes]\n"};
    uint32_t seed = 12345;
    auto next = [&seed](uint32_t n) {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 16) % n;
    };
    bad = 0;
    for (int i = 0; i < 500; ++i) {
        std::string b;
        for (uint32_t n = 1 + next(40); n; --n) b += parts[next(static_cast<uint32_t>(std::size(parts)))];
        Load(b);
        for (const wchar_t* key : {L"K", L"Key", L"J"}) bad += !SameKey(L"Fixes", key);
        bad += !SameKey(L"General", L"K");
    }
    Check(bad == 0, "IniRound: 500 files put together at random read as Windows reads them");

    // the shipped ini, every key in it (commented-out ones too) in both sections
    wchar_t dir[1024] = {};
    if (!GetEnvironmentVariableW(L"OPF_SELFTEST_SRC", dir, 1024)) {
        printf("  (IniRound: OPF_SELFTEST_SRC not set, the shipped ini is not compared)\n");
        return;
    }
    std::string real;
    if (FILE* f = _wfsopen((std::wstring(dir) + L"\\OblivionPerfFix.ini").c_str(), L"rb", _SH_DENYNO)) {
        static char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) real.append(buf, n);
        fclose(f);
    }
    const bool copied = Load(real);
    std::vector<std::wstring> keys;
    for (size_t at = 0; at < real.size();) {
        size_t end = real.find('\n', at);
        if (end == std::string::npos) end = real.size();
        size_t from = at;
        while (from < end && (real[from] == ';' || real[from] == ' ')) ++from;
        size_t to = from;
        while (to < end && (isalnum(static_cast<unsigned char>(real[to])) || real[to] == '_')) ++to;
        if (to > from && to < end && real[to] == '=') keys.emplace_back(real.begin() + static_cast<ptrdiff_t>(from), real.begin() + static_cast<ptrdiff_t>(to));
        at = end + 1;
    }
    bad = 0;
    for (const std::wstring& k : keys) {
        for (const wchar_t* section : {L"Fixes", L"General"}) {
            const bool same = opf::IniInt(section, k.c_str(), -12345, kShip) == RealInt(section, k.c_str(), -12345, kShip);
            if (!same) printf("      [%ls] %ls differs from Windows\n", section, k.c_str());
            bad += !same;
        }
    }
    for (const wchar_t* k : {L"BoneUploadStores", L"RdgParallelTranslate", L"NotThere"}) bad += !SameKey(L"Fixes", k);
    sprintf_s(what, "IniRound: the shipped ini: %zu keys read as Windows reads them, by our copy", keys.size());
    Check(copied && keys.size() > 200 && bad == 0, what);

    LARGE_INTEGER f, t0, t1, t2;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    bool changed = false;
    for (int i = 0; i < 20; ++i) changed |= opf::IniRound(kShip);
    QueryPerformanceCounter(&t1);
    opf::LoadConfig(kShip);
    QueryPerformanceCounter(&t2);
    printf("      a round without a change %.3f ms, all keys from the copy %.3f ms\n",
           1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(f.QuadPart) / 20.0,
           1000.0 * static_cast<double>(t2.QuadPart - t1.QuadPart) / static_cast<double>(f.QuadPart));
    Check(!changed, "IniRound: an unchanged file is no change");
}

static int BatchSize() { return static_cast<int>(opf::IniInt(L"Fixes", L"RdgSubmitBatch", 16, kShip)); }

static void Changes()
{
    using namespace opf;
    const std::string filler(3000, 'x');
    const std::string one = "[Fixes]\r\nRdgSubmitBatch=4\r\n;" + filler + "\r\nClothConfigCache=0\r\n";
    const std::string two = "[Fixes]\r\nRdgSubmitBatch=5\r\n;" + filler + "\r\nClothConfigCache=0\r\n";
    DeleteFileW(kCust);
    CustomIniTestSetCheckMs(0);
    PutBytes(kShip, one);
    IniRoundTestReset(0, 0);
    const bool first = IniRound(kShip);
    Check(first && BatchSize() == 4 && !LoadConfig(kShip).clothConfigCache && !IniRound(kShip), "IniRound: the first look reads, the second finds no change");

    PutBytes(kShip, two);
    const int before = BatchSize();
    const bool changed = IniRound(kShip);
    Check(before == 4 && changed && BatchSize() == 5 && !IniRound(kShip), "IniRound: a change of the same size counts once, from the round that saw it");

    // another thread: Windows' read of the file as it is now
    PutBytes(kShip, one);
    int other = 0;
    IniCopy who = IniCopy::Found;
    std::thread([&] {
        std::wstring v;
        who = IniCopyFind(L"Fixes", L"RdgSubmitBatch", kShip, &v);
        other = BatchSize();
    }).join();
    Check(who == IniCopy::NotMine && other == 4 && BatchSize() == 5, "IniRound: other threads ask Windows, the round's thread its copy");
    PutBytes(kShip, two);

    // files that can't be used: no change, and the old values stay
    auto stays = [](const char* what) {
        bool any = false;
        for (int i = 0; i < 4; ++i) any |= IniRound(kShip);
        Check(!any && BatchSize() == 5, what);
    };
    customini::g_lines.clear();
    HANDLE lock = CreateFileW(kShip, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (lock != INVALID_HANDLE_VALUE) stays("IniRound: a locked file: the settings stay");
    else Check(false, "IniRound: the test file could be locked");
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    PutBytes(kShip, "");
    stays("IniRound: an empty file: the settings stay");
    DeleteFileW(kShip);
    stays("IniRound: a deleted file: the settings stay");
    PutBytes(kShip, two.substr(0, 1000) + std::string(two.size() - 1000, '\0'));
    stays("IniRound: a file that ends in zero bytes: the settings stay");
    size_t said = 0;
    for (const std::string& l : customini::g_lines) said += l.find("OblivionPerfFix.ini is not used at the moment") != std::string::npos;
    Check(said == 1 && !customini::Logged("wait too"), "IniRound: a file that stays unusable (16 rounds) is said once; the custom file does not wait for it");

    // cut in the middle: only when it stays like that; the whole file again: no change at all
    PutBytes(kShip, two.substr(0, two.size() - 5));
    const bool cut1 = IniRound(kShip);
    PutBytes(kShip, two);
    const bool whole = IniRound(kShip);
    PutBytes(kShip, two.substr(0, two.size() - 5));
    const bool cut2 = IniRound(kShip), cut3 = IniRound(kShip);
    Check(!cut1 && !whole && !cut2 && cut3, "IniRound: a cut-off file counts only when it is still cut off a round later");
    // rounds in quick succession (LoadPeakUploadWait ended early): the second look alone is not enough; another size starts anew
    IniRoundTestReset(0, 300);
    PutBytes(kShip, two);
    IniRound(kShip);
    PutBytes(kShip, two.substr(0, two.size() - 5));
    const bool soon1 = IniRound(kShip), soon2 = IniRound(kShip), soon3 = IniRound(kShip);
    Sleep(350);
    PutBytes(kShip, two.substr(0, two.size() - 6));
    const bool other1 = IniRound(kShip), other2 = IniRound(kShip);
    Sleep(350);
    const bool late = IniRound(kShip);
    Check(!soon1 && !soon2 && !soon3 && !other1 && !other2 && late, "IniRound: ... and only after the set time, however soon the rounds come; a cut of another size starts anew");
    IniRoundTestReset(0, 0);
    PutBytes(kShip, two);
    IniRound(kShip);
    PutBytes(kShip, two + "RowPreload=0\r\n");
    const bool longer = IniRound(kShip);
    PutBytes(kShip, two);
    Check(longer && IniRound(kShip), "IniRound: a last line taken out counts at once");

    // a save in progress: the second look finds something else
    IniRoundTestReset(400, 0);
    IniRound(kShip);
    PutBytes(kShip, "[Fixes]\r\nRdgSubmitBatch=9\r\n;" + filler.substr(0, 2000));
    std::thread writer([&] {
        Sleep(100);
        PutBytes(kShip, one);
    });
    const bool during = IniRound(kShip);
    const int then = BatchSize();
    writer.join();
    Check(!during && then == 5 && IniRound(kShip) && BatchSize() == 4, "IniRound: a file being written changes nothing; the next round takes the whole one");

    // the file open for writing in another program that lets others read: read all the same
    HANDLE editor = CreateFileW(kShip, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    DWORD wrote = 0;  // a new value through that handle, which stays open: only a file that was really read shows it
    const bool written = editor != INVALID_HANDLE_VALUE && WriteFile(editor, two.data(), static_cast<DWORD>(two.size()), &wrote, nullptr) &&
                         wrote == two.size();
    Check(written && IniRound(kShip) && BatchSize() == 5, "IniRound: a file another program holds open for writing is read");
    if (editor != INVALID_HANDLE_VALUE) CloseHandle(editor);
    PutBytes(kShip, one);

    // the custom file: appears, changes, is locked, is emptied, goes; one log line each
    IniRoundTestReset(0, 0);
    CustomIniTestSetCheckMs(0);
    LoadConfig(kShip);  // the start-up reads: no custom file
    CustomIniReport(true);
    customini::g_lines.clear();
    IniRound(kShip);
    CustomIniReport(false);
    const bool quiet = customini::g_lines.empty();
    PutBytes(kCust, "[Fixes]\r\nRdgSubmitBatch=2\r\n");
    const int unseen = BatchSize();  // no look between the rounds
    const bool appeared = IniRound(kShip);
    CustomIniReport(false);
    Check(quiet && unseen == 4 && appeared && BatchSize() == 2 && customini::Logged("changed: OblivionPerfFixCustom.ini found: 1 setting(s)"),
          "IniRound: the custom file appears: its key wins from the next round, logged");
    PutBytes(kCust, "[Fixes]\r\nRdgSubmitBatch=3\r\n");
    Check(IniRound(kShip) && BatchSize() == 3 && !IniRound(kShip), "IniRound: the custom file changes");
    lock = CreateFileW(kCust, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(lock != INVALID_HANDLE_VALUE && !IniRound(kShip) && BatchSize() == 3, "IniRound: the custom file is locked: its settings stay");
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    DeleteFileW(kCust);
    const bool gone1 = IniRound(kShip);
    const int still = BatchSize();
    const bool gone2 = IniRound(kShip);
    customini::g_lines.clear();
    CustomIniReport(false);
    Check(!gone1 && still == 3 && gone2 && BatchSize() == 4 && customini::Logged("OblivionPerfFixCustom.ini removed"),
          "IniRound: the custom file goes: the shipped values are back a round later, logged");

    // a file left to Windows (UTF-16): the keys come from the disk, so only while it is readable and stays the same
    auto locked = [] { return CreateFileW(kShip, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr); };
    IniRoundTestReset(0, 0);
    PutBytes(kShip, Utf16("[Fixes]\r\nRdgSubmitBatch=6\r\n", true));
    const bool wide = IniRound(kShip) && BatchSize() == 6 && IniRoundConfirm();
    Check(wide && !IniRound(kShip), "IniRound: a UTF-16 file: read by Windows, once");
    lock = locked();
    PutBytes(kCust, "[Fixes]\r\nRdgSubmitBatch=2\r\n");
    const bool early = lock == INVALID_HANDLE_VALUE || IniRound(kShip) || IniRound(kShip);
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    Check(!early && IniRound(kShip) && BatchSize() == 2 && IniRoundConfirm() && !IniRound(kShip),
          "IniRound: a UTF-16 file is locked while the custom file changes: the keys are read when it is free again");
    PutBytes(kShip, Utf16("[Fixes]\r\nRdgSubmitBatch=7\r\n", true));
    const bool seen = IniRound(kShip);
    lock = locked();
    const bool refused = lock != INVALID_HANDLE_VALUE && !IniRoundConfirm();
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    Check(seen && refused && IniRound(kShip) && IniRoundConfirm() && !IniRound(kShip),
          "IniRound: a UTF-16 file that can't be read right after its keys were: they are read again a round later");

    // that file is gone for good, then the custom file changes: nothing is read (every other key would get its default), and the log
    // says that the change waits; the same file back: read at once
    CustomIniReport(false);
    customini::g_lines.clear();
    DeleteFileW(kShip);
    PutBytes(kCust, "[Fixes]\r\nRdgSubmitBatch=3\r\n");
    int reads = 0;
    for (int i = 0; i < 6; ++i) {
        reads += IniRound(kShip);
        CustomIniReport(false);
    }
    Check(reads == 0, "IniRound: a UTF-16 file is gone while the custom file changes: no key is read, the old settings stay");
    Check(customini::Logged("the change counts once it can") && customini::Logged("changed: OblivionPerfFixCustom.ini found: 1 setting(s)") &&
              !customini::Logged("follow at once") && customini::Logged("changes in OblivionPerfFixCustom.ini wait too"),
          "IniRound: ... and the log says that the custom file's change waits");
    PutBytes(kShip, Utf16("[Fixes]\r\nRdgSubmitBatch=7\r\n", true));
    Check(IniRound(kShip) && BatchSize() == 3 && IniRoundConfirm() && !IniRoundWaits() && !IniRound(kShip),
          "IniRound: ... and once the UTF-16 file is back the keys are read, once");

    // OblivionPerfFix.ini locked from the first round on, then never there at all; the custom file changes meanwhile
    IniRoundTestReset(0, 0);
    PutBytes(kShip, one);
    PutBytes(kCust, "[Fixes]\r\nRdgSubmitBatch=3\r\n");
    lock = locked();
    const bool blind = lock == INVALID_HANDLE_VALUE || IniRound(kShip) || IniRound(kShip) || IniRound(kShip);
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    Check(!blind && IniRound(kShip) && IniRoundConfirm() && BatchSize() == 3 && !LoadConfig(kShip).clothConfigCache,
          "IniRound: locked from the first round on: the start-up settings stay until it is free");
    IniRoundTestReset(0, 0);
    DeleteFileW(kShip);
    PutBytes(kCust, "[Fixes]\r\nRdgSubmitBatch=8\r\n");
    const bool none1 = IniRound(kShip), none2 = IniRound(kShip);
    Check(!none1 && none2 && IniRoundConfirm() && BatchSize() == 8 && !IniRound(kShip),
          "IniRound: no OblivionPerfFix.ini at all: a change of the custom file still counts, a round later");
}

static void Run()
{
    CreateDirectoryW(L"iniround_t", nullptr);
    opf::LogSetSink(customini::Sink);
    Answers();
    Changes();
    opf::IniRoundTestReset(100, 900);
    opf::CustomIniTestSetCheckMs(250);
    opf::LogSetSink(nullptr);
    customini::g_lines.clear();
    DeleteFileW(kShip);
    DeleteFileW(kCust);
    Check(RemoveDirectoryW(L"iniround_t") != 0, "IniRound: the test folder is removed at the end");
}

}  // namespace iniround
