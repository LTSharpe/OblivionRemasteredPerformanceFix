// MenuFilePrefetch self-test (worker s050first, 2026-12-09, S-050 / S-051), included by selftest.cpp: the menu folder from
// the exe path, and the read walk on a temporary folder (nested files, an empty file, a missing folder).
#pragma once

static void MenuPrefetchRun()
{
    Check(MenuFilePrefetchDir(L"C:\\Games\\Oblivion Remastered\\OblivionRemastered\\Binaries\\Win64\\OblivionRemastered-Win64-Shipping.exe",
                              L"Dev/ObvData/Data/Plugins.txt") == L"C:\\Games\\Oblivion Remastered\\OblivionRemastered\\Content\\Dev\\ObvData\\Data\\Menus",
          "MenuFilePrefetch: the menu folder = <project above Binaries\\Win64>\\Content\\Dev\\ObvData\\Data\\Menus");
    Check(MenuFilePrefetchDir(L"C:\\x\\Game.exe", L"Dev/ObvData/Data/Plugins.txt").empty(),
          "MenuFilePrefetch: an exe outside Binaries\\Win64: no folder (not started)");
    wchar_t tmp[MAX_PATH];
    const DWORD n = GetTempPathW(MAX_PATH, tmp);
    if (!n || n >= MAX_PATH - 40) { Check(false, "MenuFilePrefetch: no temp folder for the walk test"); return; }
    const std::wstring root = std::wstring(tmp) + L"opf_menuprefetch_" + std::to_wstring(GetCurrentProcessId());
    const std::wstring sub = root + L"\\Prefabs", deep = sub + L"\\Deeper";
    CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW(sub.c_str(), nullptr);
    CreateDirectoryW(deep.c_str(), nullptr);
    auto put = [](const std::wstring& p, size_t bytes) {
        const HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        std::vector<char> b(bytes, 'x');
        DWORD w = 0;
        const bool ok = bytes == 0 || (WriteFile(h, b.data(), static_cast<DWORD>(bytes), &w, nullptr) && w == bytes);
        CloseHandle(h);
        return ok;
    };
    const std::wstring f1 = root + L"\\dialog_menu.xml", f2 = sub + L"\\button.xml", f3 = deep + L"\\empty.txt";
    const bool made = put(f1, 100) && put(f2, 300 * 1024 + 7) && put(f3, 0);
    MenuFilePrefetchResult r;
    MenuFilePrefetchRun(root, &r);
    Check(made && r.files == 3 && r.bytes == 100 + 300 * 1024 + 7 && !r.slowest.empty(),
          "MenuFilePrefetch: every file under the folder and its sub-folders read once, start to end (3 files, 307307 bytes)");
    if (!(r.files == 3)) printf("    files %d bytes %llu\n", r.files, static_cast<unsigned long long>(r.bytes));
    DeleteFileW(f1.c_str());
    DeleteFileW(f2.c_str());
    DeleteFileW(f3.c_str());
    RemoveDirectoryW(deep.c_str());
    RemoveDirectoryW(sub.c_str());
    RemoveDirectoryW(root.c_str());
    MenuFilePrefetchResult none;
    MenuFilePrefetchRun(root, &none);
    Check(none.files == 0 && none.bytes == 0, "MenuFilePrefetch: a missing folder: nothing read");

    // The 64 MiB total budget is never exceeded (GitHub #84, MikalaiKryvusha's row): five files of 16 MiB - 1 byte leave
    // 4 bytes after the fourth; 2.0.1 then read a whole 256 KiB buffer (67,371,004 bytes in all). Must be 67,108,864.
    CreateDirectoryW(root.c_str(), nullptr);
    std::vector<std::wstring> big;
    bool madeBig = true;
    for (int i = 0; i < 5; ++i) {
        big.push_back(root + L"\\big" + std::to_wstring(i) + L".bin");
        madeBig = madeBig && put(big.back(), (16u << 20) - 1);
    }
    MenuFilePrefetchResult capped;
    MenuFilePrefetchRun(root, &capped);
    Check(madeBig && capped.bytes == (64ull << 20) && capped.files == 5,
          "MenuFilePrefetch: five files of 16,777,215 bytes: 67,108,864 bytes read in all (the 64 MiB budget, #84)");
    if (capped.bytes != (64ull << 20)) printf("    files %d bytes %llu\n", capped.files, static_cast<unsigned long long>(capped.bytes));
    for (const std::wstring& b : big) DeleteFileW(b.c_str());
    RemoveDirectoryW(root.c_str());
}
