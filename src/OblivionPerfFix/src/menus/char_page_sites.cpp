// CharPageAhead's three places in the game's code (S-051, worker charpage 2026-12-23; the key itself: char_page_ahead.h). All found by
// their bytes, patched at start-up only when the key is on; nothing is patched at 0.
//
//  1. Scripts' "spawn object": UGameplayStatics::SpawnObject's exec function (found by its registered name, hdr_menu.cpp) calls
//     SpawnObject(class, outer) in one place, exe+0x31DCB91. That call asks CharPageRow first; no ready row = the game's function.
//     hdr_menu.cpp reads the same call to learn the function: SpawnObjectBehind answers the game's own in either install order.
//  2. Settings: the menu's setter (exe+0x48F7F10) compares a setting's new value with the current one and leaves when they are equal;
//     else it runs the setting's console command, "name value" ("culture=xx" for the language), by the call at exe+0x48F80E8. That call
//     counts the changes a waiting Character page could be out of date for (SettingsCommandMatters), then goes on. MapIconAhead's
//     spare markers read a count of their own, kept by the same call (SettingsCommandMattersToMarker, map_spread.cpp): this call alone is also redirected without CharPageAhead (InstallSettingsCount).
//  3. UUserWidget::Initialize's place in the function table, read (not patched) from CreateInstanceInternal's own call of it
//     (exe+0x2BE2E43: mov rax,[rbx]; mov rcx,rbx; call [rax+318h]; mov rax,rbx).
#include "common.h"

#include <atomic>
#include <cstring>
#include <cwchar>

namespace opf {
namespace {

struct FStr {
    const wchar_t* data;
    int32_t num, max;  // num counts the closing 0
};
using SpawnFn = void* (*)(void* cls, void* outer);
using RunFn = void* (*)(void* world, const FStr* command, void* controller, uint8_t log);

//   mov r9b,1 / lea rdx,[rbp-38h] / xor r8d,r8d / mov rcx,rdi / call (run the command) / test rdi,rdi / jz / mov eax,[rdi+8] / test eax,60000000h
constexpr char kRunCommand[] = "41 B1 01 48 8D 55 C8 45 33 C0 48 8B CF E8 ?? ?? ?? ?? 48 85 FF 74 32 8B 47 08 A9 00 00 00 60";
constexpr size_t kRunCall = 13;
//   mov rdx,rax / mov rcx,rbx / call SetPlayerContext / mov rax,[rbx] / mov rcx,rbx / call [rax+slot] / mov rax,rbx / jmp
constexpr char kInitCall[] = "48 8B D0 48 8B CB E8 ?? ?? ?? ?? 48 8B 03 48 8B CB FF 90 ?? ?? ?? ?? 48 8B C3 E9";
constexpr size_t kInitSlot = 19, kInitWithin = 0x600;

SpawnFn g_spawn = nullptr;  // the game's SpawnObject
RunFn g_run = nullptr;
uint8_t* g_mem = nullptr;     // the spawn stub
uint8_t* g_runMem = nullptr;  // the command stub
bool g_counting = false;
bool g_installed = false;
int g_initSlot = 0;
std::atomic<uint32_t> g_changes{0}, g_markerChanges{0};

// the last value each setting was run with in this session (hashes; more settings than room: every run counts)
struct Seen {
    uint64_t name = 0, value = 0;
};
constexpr int kSeen = 128;
Seen g_seen[kSeen];
int g_nSeen = 0;

uint64_t HashText(const wchar_t* p, size_t n)
{
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ towlower(p[i])) * 0x100000001B3ull;
    return h | 1;  // never 0
}

void* SpawnHook(void* cls, void* outer)
{
    if (void* const ready = CharPageRow(cls, outer)) return ready;
    return g_spawn(cls, outer);
}
void* RunHook(void* world, const FStr* command, void* controller, uint8_t log)
{
    if (command && command->data && command->num > 1) {
        const int len = command->num - 1;
        const bool counts = SettingsCommandMatters(command->data, len);
        if (counts) g_changes.fetch_add(1, std::memory_order_relaxed);
        if (counts && SettingsCommandMattersToMarker(command->data, len)) g_markerChanges.fetch_add(1, std::memory_order_relaxed);
    }
    return g_run(world, command, controller, log);
}
bool Redirect(uint8_t* call, const uint8_t* to)
{
    uint8_t c[5] = {0xE8};
    const int64_t r = to - (call + 5);
    if (r != static_cast<int32_t>(r)) return false;
    const int32_t r32 = static_cast<int32_t>(r);
    memcpy(c + 1, &r32, 4);
    return WriteCode(call, c);
}

uint8_t* Stub(void* hook)  // a jump to our function near the game's code; nullptr = no memory
{
    uint8_t* const mem = AllocNearGame(16);
    if (!mem) return nullptr;
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    memset(mem, 0xCC, 16);
    memcpy(mem, jmp, 6), memcpy(mem + 6, &hook, 8);
    DWORD old;
    VirtualProtect(mem, 16, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), mem, 16);
    return mem;
}

}  // namespace

// A setting's command: can a Character page object made before it be out of date? Not for picture settings (nothing of a page without
// Slate depends on them), and not when the setting ran with the same value last time (the language's row has no value to compare
// with, so its command runs every time the page is built). Anything else counts, also at its first sight.
bool SettingsCommandMatters(const wchar_t* text, int len)
{
    static constexpr const wchar_t* kPicture[] = {L"r.", L"sg.", L"t.", L"Altar.GraphicsOptions.", L"Altar.UpscalingMethod", L"Altar.DLSS.", L"Altar.FSR3.", L"Altar.XeSS."};
    if (!text || len <= 0) return true;
    for (const wchar_t* p : kPicture)
        if (const size_t n = wcslen(p); static_cast<size_t>(len) >= n && _wcsnicmp(text, p, n) == 0) return false;
    int at = 0;
    while (at < len && text[at] != L' ' && text[at] != L'=') ++at;
    const uint64_t name = HashText(text, static_cast<size_t>(at)), value = HashText(text + at, static_cast<size_t>(len - at));
    for (int i = 0; i < g_nSeen; ++i)
        if (g_seen[i].name == name) {
            const bool same = g_seen[i].value == value;
            g_seen[i].value = value;
            return !same;
        }
    if (g_nSeen < kSeen) g_seen[g_nSeen++] = {name, value};
    return true;
}
// MapIconAhead's narrower rule, asked only of a setting that counts above: can it touch a map marker's widget that was made before it and never
// filled in or drawn? Not sound, camera, mouse and pad, blood, subtitles, difficulty and saving. Language, the general text size and every
// name not listed here: yes. (The names: all settings commands of runs pages / tabs, 2026-12-24.) The Character page keeps the wider rule.
bool SettingsCommandMattersToMarker(const wchar_t* text, int len)
{
    static constexpr const wchar_t* kNot[] = {L"Altar.Audio.", L"Altar.Invert", L"Altar.MouseCamera", L"Altar.MouseAim", L"Altar.ControllerCamera", L"Altar.ControllerAim",
                                              L"Altar.AllowAimAssist", L"Altar.DeltaCursorSize", L"Altar.BloodVFXVisibility", L"Altar.ChangeBloodVisibility",
                                              L"Altar.Subtitle.", L"Altar.SubtitleFontSize", L"Altar.FirstPersonFOV", L"Altar.ThirdPersonFOV", L"Altar.Player.HeadBobbing",
                                              L"Altar.ShouldCameraTrackTarget", L"Altar.ZoomInDialogue", L"Altar.GameDamage", L"Altar.SaveOn"};
    if (!text || len <= 0) return true;
    for (const wchar_t* p : kNot)
        if (const size_t n = wcslen(p); static_cast<size_t>(len) >= n && _wcsnicmp(text, p, n) == 0) return false;
    return true;
}
void SettingsCommandTestReset() { g_nSeen = 0; }

void CharPageSitesTestFakes(void* (*spawn)(void*, void*), void* (*run)(void*, const void*, void*, uint8_t))
{
    g_spawn = spawn, g_run = reinterpret_cast<RunFn>(run);
}
uint8_t* SpawnObjectBehind(uint8_t* target) { return g_mem && target == g_mem ? reinterpret_cast<uint8_t*>(g_spawn) : target; }
bool CharPageInstalled() { return g_installed; }
bool SpawnObjectKnown() { return g_spawn != nullptr; }
void* SpawnObjectPlain(void* cls, void* outer) { return g_spawn ? g_spawn(cls, outer) : nullptr; }
int WidgetInitializeSlot() { return g_initSlot; }
bool SettingsChangeCounted() { return g_counting; }
uint32_t SettingsChangeCount() { return g_changes.load(std::memory_order_relaxed); }
uint32_t SettingsMarkerChangeCount() { return g_markerChanges.load(std::memory_order_relaxed); }

// the settings command's call; nullptr = not found
uint8_t* SettingsCommandCall(const GameModule& game)
{
    const auto run = FindAll(game.text, ParsePattern(kRunCommand));
    return run.size() == 1 && game.text.Contains(RipTarget(run[0] + kRunCall, 1, 5)) ? run[0] + kRunCall : nullptr;
}
// UUserWidget::Initialize's offset in the function table, from CreateInstanceInternal's body; 0 = not found
int WidgetInitializeFind(const GameModule& game, const uint8_t* create)
{
    const auto at = FindAll(game.text, ParsePattern(kInitCall));
    if (!create || at.size() != 1 || at[0] < create || at[0] >= create + kInitWithin) return 0;
    int32_t slot = 0;
    memcpy(&slot, at[0] + kInitSlot, 4);
    return slot >= 0x200 && slot < 0x1000 && slot % 8 == 0 ? slot : 0;
}

// the settings command's call goes through ours (start-up only: the game runs every setting once at the title screen, and only a second
// run with another value is a change); true = it does, also when it did already
bool InstallSettingsCount(bool beforeGameCode)
{
    if (g_counting) return true;
    if (!beforeGameCode) return false;
    uint8_t* const run = SettingsCommandCall(Game());
    if (!run) {
        Log("[settingscount] the settings' command call was not found: every opening of the settings page counts as a change");
        return false;
    }
    if (!g_runMem && !(g_runMem = Stub(reinterpret_cast<void*>(&RunHook)))) return false;
    g_run = reinterpret_cast<RunFn>(RipTarget(run, 1, 5));
    g_counting = Redirect(run, g_runMem);
    Log("[settingscount] settings are %s", g_counting ? "watched by their commands: only a changed one counts" : "not watched: the call could not be written");
    return g_counting;
}

bool InstallCharPageAhead(bool beforeGameCode, const uint8_t* create)
{
    if (!beforeGameCode || !create) {
        Log("[charpage] CharPageAhead needs the start-up install and MenuPageAhead's hook of the page's create, which is not there: not installed");
        return false;
    }
    const GameModule& game = Game();
    uint8_t* target = nullptr;
    uint8_t* const call = SpawnObjectCallSite(&target);
    g_initSlot = WidgetInitializeFind(game, create);
    if (!g_mem) g_mem = Stub(reinterpret_cast<void*>(&SpawnHook));
    uint8_t* const mem = g_mem;
    if (!mem) {
        Log("[charpage] no memory near the game's code: not installed");
        return false;
    }
    bool rows = false;
    if (call && g_initSlot) {
        g_spawn = reinterpret_cast<SpawnFn>(target);  // before the call is ours
        rows = Redirect(call, mem);
        if (!rows) g_spawn = nullptr;
    }
    InstallSettingsCount(beforeGameCode);
    Log("[charpage] installed: rows %s, settings %s", rows ? "ready to be handed out" : call ? "NOT possible (UUserWidget::Initialize not found): pages only" : "NOT possible (SpawnObject's call not found): pages only",
        g_counting ? "watched by their commands" : "watched by the settings page being built (the command's call was not found)");
    g_installed = true;
    return true;
}

}  // namespace opf
