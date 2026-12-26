// OldWindowNullShowSkip self-test (S-156), included by selftest.cpp: the old engine loop's
// ShowWindow call is found once on the mapped exe (exe+0x65D32C6 in Steam build 19115871) and a changed byte leaves it off;
// the install turns the 6-byte `call [ShowWindow]` into `call rel32; nop` to a read-execute stub; with a fake in the mapped
// exe's ShowWindow import slot: a NULL handle is answered FALSE / ERROR_INVALID_WINDOW_HANDLE without the fake, the same
// answer as a real USER32 ShowWindow(NULL, SW_SHOW) in this process; any other handle reaches the fake once with the same
// arguments and its result; with the key live 0 a NULL handle reaches the fake too. A changed byte in the loop's compare, in
// either import call or in the flag getter leaves it off, and a late load refuses. Bytes and slot are put back; the module
// itself stays installed (g_installed) afterwards, with the live key 1, which the lab ShowWindowProbe test builds on.
#pragma once
namespace ows {
int g_fakeCalls = 0;
HWND g_fakeH = nullptr;
int g_fakeCmd = -1;
BOOL WINAPI FakeShowWindow(HWND h, int cmd)
{
    ++g_fakeCalls;
    g_fakeH = h;
    g_fakeCmd = cmd;
    SetLastError(0);
    return 7;  // a value Windows never returns, to see it passed through
}
}  // namespace ows

static void OldWindowNullShowSkipRun(const GameModule& game)
{
    using namespace ows;
    using Fn = BOOL(WINAPI*)(HWND, int);
    uint8_t* site = nullptr;
    const bool found = OldWindowNullShowSkipDiscover(game, &site);
    Check(found && (game.timeDateStamp != 0xF19077A4u || site == game.base + 0x65D32C6),
          "OldWindowNullShowSkip: the old engine loop's ShowWindow call found once (exe+0x65D32C6 in build 19115871)");
    if (!found) return;
    {  // a mismatch leaves it off, one byte at a time: each must make Discover refuse and set no site
        const uint8_t* const loop = site - 51;
        // the flag's getter: call rel32 at loop+14, the getter is `mov rax,[rip+x]; ret`, the ret is its 8th byte
        const uint8_t* const getter = loop + 14 + 5 + *reinterpret_cast<const int32_t*>(loop + 15);
        struct Case { uint8_t* at; uint8_t with; const char* what; };
        const Case cases[] = {
            {const_cast<uint8_t*>(loop) + 21, 0xAD, "the flag's offset in the compare"},
            {const_cast<uint8_t*>(loop) + 5, static_cast<uint8_t>(loop[5] ^ 0x10), "the IsWindowVisible import slot"},
            {const_cast<uint8_t*>(loop) + 53, static_cast<uint8_t>(loop[53] ^ 0x10), "the ShowWindow import slot"},
            {const_cast<uint8_t*>(getter) + 7, 0xCC, "the flag getter's return"},
        };
        for (const Case& c : cases) {
            const uint8_t keepByte = *c.at;
            DWORD oldProt;
            VirtualProtect(c.at, 1, PAGE_EXECUTE_READWRITE, &oldProt);
            *c.at = c.with;
            uint8_t* s2 = nullptr;
            char what[160];
            snprintf(what, sizeof what, "OldWindowNullShowSkip: a changed %s leaves it off", c.what);
            Check(!OldWindowNullShowSkipDiscover(game, &s2) && !s2, what);
            *c.at = keepByte;
            VirtualProtect(c.at, 1, oldProt, &oldProt);
        }
        uint8_t* s3 = nullptr;
        Check(OldWindowNullShowSkipDiscover(game, &s3) && s3 == site, "OldWindowNullShowSkip: found again with every byte put back");
    }
    // loaded late (after the game's code runs): refused, nothing patched (this test has not installed it yet)
    Check(!InstallOldWindowNullShowSkip(false, 1) && site[0] == 0xFF && site[1] == 0x15,
          "OldWindowNullShowSkip: a late load (not before the game's code) refuses and patches nothing");
    // the real answer Windows gives for the call the loop makes
    HMODULE const user32 = LoadLibraryW(L"user32.dll");
    const Fn realShow = user32 ? reinterpret_cast<Fn>(GetProcAddress(user32, "ShowWindow")) : nullptr;
    BOOL realR = -1;
    DWORD realE = 0;
    if (realShow) {
        SetLastError(0);
        realR = realShow(nullptr, SW_SHOW);
        realE = GetLastError();
    }
    Check(realShow && realR == FALSE && realE == ERROR_INVALID_WINDOW_HANDLE,
          "OldWindowNullShowSkip: Windows answers ShowWindow(NULL, SW_SHOW) with FALSE and ERROR_INVALID_WINDOW_HANDLE");

    uint8_t keep[6];
    memcpy(keep, site, 6);
    void** const slot = FindImportSlot(game.base, "USER32.dll", "ShowWindow");
    void* const keepSlot = slot ? *slot : nullptr;
    Check(OldWindowNullShowSkipTestInstall() && site[0] == 0xE8 && site[5] == 0x90,
          "OldWindowNullShowSkip: installed, the call became `call rel32; nop`");
    if (site[0] != 0xE8) return;
    const uint8_t* const stub = site + 5 + *reinterpret_cast<const int32_t*>(site + 1);
    MEMORY_BASIC_INFORMATION mi{};
    const bool stubIsThePublished = true;
    Check(stubIsThePublished && VirtualQuery(stub, &mi, sizeof mi) && mi.Protect == PAGE_EXECUTE_READ,
          "OldWindowNullShowSkip: the call reaches its stub, on a read-execute page");
    Check(slot && WritePointer(slot, reinterpret_cast<void*>(&FakeShowWindow)), "OldWindowNullShowSkip: a fake in the ShowWindow slot");
    const Fn call = reinterpret_cast<Fn>(const_cast<uint8_t*>(stub));
    uint64_t s0, p0, s1, p1;
    SetOldWindowNullShowSkip(1);
    OldWindowNullShowSkipTestStats(&s0, &p0);
    SetLastError(0);
    const BOOL r1 = call(nullptr, SW_SHOW);
    const DWORD e1 = GetLastError();
    OldWindowNullShowSkipTestStats(&s1, &p1);
    Check(r1 == realR && e1 == realE && g_fakeCalls == 0 && s1 == s0 + 1 && p1 == p0,
          "OldWindowNullShowSkip on: ShowWindow(NULL, SW_SHOW) answered as Windows answers it, without the call, counted");
    const HWND some = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x10E2A));
    const BOOL r2 = call(some, SW_HIDE);
    OldWindowNullShowSkipTestStats(&s1, &p1);
    Check(r2 == 7 && g_fakeCalls == 1 && g_fakeH == some && g_fakeCmd == SW_HIDE && p1 == p0 + 1,
          "OldWindowNullShowSkip on: another handle reaches the slot once, same arguments, its result returned");
    SetOldWindowNullShowSkip(0);
    const BOOL r3 = call(nullptr, SW_SHOW);
    Check(r3 == 7 && g_fakeCalls == 2 && g_fakeH == nullptr && g_fakeCmd == SW_SHOW,
          "OldWindowNullShowSkip live 0: a NULL handle reaches the slot as in the game");
    SetOldWindowNullShowSkip(1);
    if (slot) WritePointer(slot, keepSlot);
    DWORD old;
    VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &old);
    memcpy(site, keep, 6);
    VirtualProtect(site, 6, old, &old);
}
