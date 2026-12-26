// OldWindowNullShowSkip ([Fixes] OldWindowNullShowSkip, default 0 = not installed).
// Installed at start-up when 1 (version.dll route), then live 0 / 1.
//
// The old engine's main loop on the OblivionThread (exe+0x65D2070 in Steam build 19115871) still syncs the visibility of the
// 2006 game window on every pass: IsWindowVisible(window) is compared with a wanted flag (byte +0xAC of the object at
// [exe+0x92CE6D0]; 1 from its creation at start-up, flipped only by the debug command ToggleOblivionWindow), and on a
// mismatch it calls ShowWindow([OSGlobals+8], flag ? SW_SHOW : SW_HIDE). The remaster never creates that window: its WinMain
// dropped the 2006 CreateWindowEx and nothing ever stores the handle at [OSGlobals+8] (checked in the code and with a call probe), so the handle is
// NULL, IsWindowVisible(NULL) is FALSE, the flag is 1, and the loop calls ShowWindow(NULL, SW_SHOW) on every pass, about 55
// times a second for the whole session (3491-3652 calls in 71 s in a call probe). Each such call enters win32k and takes
// the session's window-manager lock (exclusive: NtUserShowWindow enters it before it validates the handle), then fails with
// ERROR_INVALID_WINDOW_HANDLE, from a thread created at the highest priority.
//
// The fix: that one `call [ShowWindow]` (exe+0x65D32C6) calls a small function instead: a NULL handle returns FALSE with the
// last error set to ERROR_INVALID_WINDOW_HANDLE (1400), exactly what Windows returns for that call; any other handle is passed
// to the function the import slot holds at that moment (USER32!ShowWindow, or another mod's hook of it), with the same
// arguments. Exact: the loop discards ShowWindow's result (the next instruction at exe+0x65D32CC overwrites nothing it read),
// does not call GetLastError, and a call on NULL changes nothing in Windows (the handle is checked before any work is done);
// the self-test compares the answer with a real ShowWindow(NULL, SW_SHOW). Whether this removes any of the rare 30-80 ms
// main-menu stalls (S-156) is not known: the stalls come from another holder of the same lock; this removes ~55 lock
// requests a second that do nothing.
//
// How: the loop's sync (57 bytes from exe+0x65D3293, both import calls, the flag compare at +0xAC and the handle holder) is
// found once by byte pattern and its two call slots are checked against the exe's USER32 IsWindowVisible / ShowWindow import
// slots; the 6-byte `call [rip+slot]` becomes `call rel32` to a jump stub near the game (read-execute page) + nop. Any
// mismatch: not installed, one log line. A game build other than Steam 19115871 is noted in the log line (the code checks
// only the loop's bytes, which are the same wherever they match).
#include "common.h"

#include <atomic>
#include <cstring>

namespace opf {
namespace {

using ShowWindowFn = BOOL(WINAPI*)(HWND, int);

// exe+0x65D3293: mov rcx,r15; call [IsWindowVisible]; test eax,eax; setne bl; call <getter>; cmp bl,[rax+0ACh]; je skip;
// mov rax,[OSGlobals]; mov edx,r13d; test bl,bl; mov ecx,5; cmove edx,ecx; mov rcx,[rax+8]; call [ShowWindow]
constexpr char kLoop[] =
    "49 8B CF FF 15 ?? ?? ?? ?? 85 C0 0F 95 C3 E8 ?? ?? ?? ?? 3A 98 AC 00 00 00 74 ?? 48 8B 05 ?? ?? ?? ?? "
    "41 8B D5 84 DB B9 05 00 00 00 0F 44 D1 48 8B 48 08 FF 15 ?? ?? ?? ??";
constexpr size_t kVisAt = 3, kGetterAt = 14, kShowAt = 51;
constexpr char kGetter[] = "48 8B 05 ?? ?? ?? ?? C3";  // the flag object's getter: mov rax,[rip+x]; ret

bool g_installed = false;
void** g_showSlot = nullptr;
uint8_t* g_site = nullptr;
uint8_t* g_stub = nullptr;
std::atomic<int> g_on{0};
std::atomic<uint64_t> g_skipped{0}, g_passed{0};
ULONGLONG g_installTick = 0;

BOOL WINAPI ShowWindowNullSkip(HWND h, int cmd)
{
    if (!h && g_on.load(std::memory_order_relaxed)) {
        g_skipped.fetch_add(1, std::memory_order_relaxed);
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);  // what NtUserShowWindow leaves for a NULL handle
        return FALSE;
    }
    g_passed.fetch_add(1, std::memory_order_relaxed);
    return reinterpret_cast<ShowWindowFn>(*g_showSlot)(h, cmd);
}

// Everything checked, nothing written: the call site (exe+0x65D32C6) and the ShowWindow import slot.
bool Discover(const GameModule& game, uint8_t** site, void*** slot, const char** why)
{
    const auto hits = FindAll(game.text, ParsePattern(kLoop));
    if (hits.size() != 1) { *why = "the old engine's window-visibility sync not found once"; return false; }
    void** const vis = FindImportSlot(game.base, "USER32.dll", "IsWindowVisible");
    void** const show = FindImportSlot(game.base, "USER32.dll", "ShowWindow");
    const uint8_t* const l = hits[0];
    if (!vis || !show || reinterpret_cast<void**>(RipTarget(l + kVisAt, 2, 6)) != vis ||
        reinterpret_cast<void**>(RipTarget(l + kShowAt, 2, 6)) != show) {
        *why = "its calls are not USER32's IsWindowVisible / ShowWindow imports";
        return false;
    }
    const uint8_t* const getter = RipTarget(l + kGetterAt, 1, 5);
    if (!game.text.Contains(getter) || !MatchesAt(getter, ParsePattern(kGetter))) {
        *why = "the wanted-visibility flag's getter is not the known one";
        return false;
    }
    *site = hits[0] + kShowAt;
    *slot = show;
    return true;
}

bool Install(const GameModule& game, const char** why)
{
    uint8_t* site = nullptr;
    void** slot = nullptr;
    if (!Discover(game, &site, &slot, why)) return false;
    uint8_t* const mem = AllocNearGame(4096);
    if (!mem) { *why = "no memory near the game's code"; return false; }
    const uint8_t jmpAbs[6] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [rip+0]; dq ShowWindowNullSkip
    const void* const fn = reinterpret_cast<const void*>(&ShowWindowNullSkip);
    memcpy(mem, jmpAbs, 6);
    memcpy(mem + 6, &fn, 8);
    DWORD old;
    if (!VirtualProtect(mem, 4096, PAGE_EXECUTE_READ, &old)) { *why = "could not make the stub executable"; return false; }
    FlushInstructionCache(GetCurrentProcess(), mem, 4096);
    const int64_t d = mem - (site + 5);
    if (d != static_cast<int32_t>(d)) { *why = "the stub is out of reach"; return false; }
    uint8_t b[6] = {0xE8, 0, 0, 0, 0, 0x90};  // call rel32 stub; nop
    const int32_t r = static_cast<int32_t>(d);
    memcpy(b + 1, &r, 4);
    g_showSlot = slot;
    g_stub = mem;
    if (!WriteCode(site, std::span<const uint8_t>(b, 6))) { *why = "could not patch the call"; return false; }
    g_site = site;
    g_installTick = GetTickCount64();
    g_installed = true;
    return true;
}

}  // namespace

bool OldWindowNullShowSkipDiscover(const GameModule& game, uint8_t** site)
{
    void** slot = nullptr;
    const char* why = "";
    *site = nullptr;
    return Discover(game, site, &slot, &why);
}

bool OldWindowNullShowSkipTestInstall()
{
    if (g_installed) return true;
    const char* why = "";
    return Install(Game(), &why);
}

void OldWindowNullShowSkipTestStats(uint64_t* skipped, uint64_t* passed)
{
    *skipped = g_skipped.load();
    *passed = g_passed.load();
}


void SetOldWindowNullShowSkip(int on)
{
    if (g_installed) g_on.store(on ? 1 : 0, std::memory_order_relaxed);
}

// Start-up only (version.dll route).
bool InstallOldWindowNullShowSkip(bool beforeGameCode, int on)
{
    if (g_installed) return true;
    if (!beforeGameCode) { Log("[oldwinshow] OldWindowNullShowSkip: start-up only (loaded late here), not installed"); return false; }
    const char* why = "";
    if (!Install(Game(), &why)) {
        Log("[oldwinshow] OldWindowNullShowSkip: %s, not installed", why);
        return false;
    }
    SetOldWindowNullShowSkip(on);
    const GameModule& game = Game();
    Log("[oldwinshow] OldWindowNullShowSkip installed (the old engine's ShowWindow call at exe+0x%X): OldWindowNullShowSkip=%d%s",
        static_cast<unsigned>(g_site - game.base), g_on.load(),
        game.timeDateStamp == 0xF19077A4u ? "" : " (this game version differs from the Steam build 19115871 the fix was made on)");
    return true;
}

// A line a minute after the install, then every 15 minutes, when the count changed.
void LogOldWindowNullShowSkipStats()
{
    if (!g_installed) return;
    static ULONGLONG last = 0;
    static uint64_t ls = ~0ull, lp = ~0ull;
    const ULONGLONG now = GetTickCount64();
    if (now - g_installTick < 60000 || (last && now - last < 900000)) return;
    const uint64_t s = g_skipped.load(), p = g_passed.load();
    if (s == ls && p == lp) return;
    Log("[oldwinshow] OldWindowNullShowSkip=%d: %llu ShowWindow calls on the never-created old window answered without "
        "Windows, %llu passed on",
        g_on.load(), static_cast<unsigned long long>(s), static_cast<unsigned long long>(p));
    ls = s;
    lp = p;
    last = now;
}

}  // namespace opf
