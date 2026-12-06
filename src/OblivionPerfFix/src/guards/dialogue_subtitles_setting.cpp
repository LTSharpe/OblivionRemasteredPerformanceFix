// DialogueSubtitlesSettingFix: the "Dialogue Subtitles" option had no effect on the lines in the dialogue window (game bug,
// found while fixing issue #57).
//
// The option is stored in the game's old engine (bDialogueSubtitles:GamePlay, subtitle_setting.cpp). The old dialogue window
// still obeys it as in 2006 for its own subtitle tile (exe+0x6760A01 and five more senders, build 19115871), but the remaster
// no longer draws that tile. The remaster's dialogue window (WBP_ModernMenu_Dialog) decides at every line, in ShowSubtitile,
// whether its line text is shown: dialog_subtitle.SetVisibility(VDialogueMenuViewModel.GetSubtitleVisibilityCVarSettings()
// ? SelfHitTestInvisible : Collapsed). That function returns only the console variable Altar.Subtitle.Visibility, which
// nothing in the game ever changes, so every line is written with the option off (probe w1, findings gt1130b-57).
//
// The fix redirects the one call in that function's reflected exec thunk (exe+0x46388C0) to the cvar read (exe+0x491E9C0,
// the read's only caller; the call at exe+0x46388DE): the answer becomes "cvar on and Dialogue Subtitles on", the 2006 rule
// the old engine still applies to its own tile. With the option off the dialogue window collapses its line text; the voice,
// lip sync, the line's timing, the skip button and when the topics appear are untouched (they follow the view model's
// SubtitleVisibility, not this answer). With the option on, or the option not found, the answer is the game's.
// (A first version changed SetSubtitleVisibility in the Show_Dialogue_Subtitle handler instead: that is the window's
// "line playing / show the topics" switch, so the topics came up at once and the text stayed. Game check c57c, fix57c.)
#include "common.h"

#include <atomic>

namespace opf {
namespace {

// A reflected exec thunk of a bool function with no parameters:
//   push rbx; sub rsp,20h; mov rax,[rdx+20h]; xor r9d,r9d; test rax,rax; mov rbx,r8; setne r9b; add r9,rax;
//   mov [rdx+20h],r9 (P_FINISH); call [native]; mov [rbx],al; add rsp,20h; pop rbx; ret
constexpr const char* kThunk =
    "40 53 48 83 EC 20 48 8B 42 20 45 33 C9 48 85 C0 49 8B D8 41 0F 95 C1 4C 03 C8 4C 89 4A 20 E8 ?? ?? ?? ?? "
    "88 03 48 83 C4 20 5B C3";
constexpr size_t kThunkCall = 30;
// The native: mov rax,[valueSlot]; movzx eax,byte [rax]; ret
constexpr const char* kCvarRead = "48 8B 05 ?? ?? ?? ?? 0F B6 00 C3";
// A bool cvar's registration (default 1): lea r9,[help]; mov r8b,1; mov [rsp+20h],0; lea rdx,[name];
// call [rax+20h] (RegisterConsoleVariable); ...; call [rax+50h]; lea rcx,..; mov [valueSlot],rax
constexpr const char* kCvarReg =
    "4C 8D 0D ?? ?? ?? ?? 41 B0 01 C7 44 24 20 00 00 00 00 48 8D 15 ?? ?? ?? ?? FF 50 20 48 8B D0 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? 48 8B 01 FF 50 50 48 8D 0D ?? ?? ?? ?? "
    "48 89 05 ?? ?? ?? ??";
constexpr size_t kCvarName = 18, kCvarSlot = 77;
constexpr const wchar_t kCvarNameW[] = L"Altar.Subtitle.Visibility";

using ReadFn = uint8_t (*)(void* self);

uint8_t* g_site = nullptr;
uint8_t* g_stub = nullptr;
ReadFn g_read = nullptr;
std::atomic<bool> g_enabled{true};
std::atomic<uint64_t> g_hidden{0};  // line texts collapsed (option off)
std::atomic<uint64_t> g_shown{0};   // answered as the game (option on or not known)
uint64_t g_hiddenLogged = 0, g_shownLogged = 0;

bool Fail(const char* why)
{
    Log("[dlgsub] %s: DialogueSubtitlesSettingFix not installed", why);
    return false;
}

Pattern Exact(const void* data, size_t size)
{
    Pattern p;
    p.bytes.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    p.care.assign(size, 1);
    return p;
}

// GetSubtitleVisibilityCVarSettings's answer (game thread, from the dialogue window's blueprint)
uint8_t __cdecl SubtitleVisible(void* self)
{
    const uint8_t v = g_read(self);
    if (!v || !g_enabled.load(std::memory_order_relaxed)) return v;
    if (DialogueSubtitlesOn() == 0) {
        g_hidden.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    g_shown.fetch_add(1, std::memory_order_relaxed);
    return v;
}

}  // namespace

bool DialogueSubtitlesSettingDiscover(const GameModule& game, DialogueSubtitlesSettingInfo* out)
{
    // Altar.Subtitle.Visibility's value slot: its one registration by name
    const auto wnames = FindAll(game.rdata, Exact(kCvarNameW, sizeof kCvarNameW));
    const uint8_t* slot = nullptr;
    int regs = 0;
    if (wnames.size() == 1)
        for (uint8_t* p : FindAll(game.text, ParsePattern(kCvarReg)))
            if (RipTarget(p + kCvarName, 3, 7) == wnames[0]) {
                slot = RipTarget(p + kCvarSlot, 3, 7);
                ++regs;
            }
    if (regs != 1 || !game.data.Contains(slot)) {
        Log("[dlgsub] Altar.Subtitle.Visibility not found (%zu names, %d registrations)", wnames.size(), regs);
        return false;
    }
    // The exec thunk whose native is a plain read of that slot (exactly one)
    uint8_t* site = nullptr;
    uint8_t* read = nullptr;
    int thunks = 0;
    for (uint8_t* p : FindAll(game.text, ParsePattern(kThunk))) {
        uint8_t* const t = RipTarget(p + kThunkCall, 1, 5);
        if (!game.text.Contains(t) || !MatchesAt(t, ParsePattern(kCvarRead)) || RipTarget(t, 3, 7) != slot) continue;
        site = p + kThunkCall;
        read = t;
        ++thunks;
    }
    if (thunks != 1) {
        Log("[dlgsub] GetSubtitleVisibilityCVarSettings's exec function not found (%d candidates; changed by an update or by "
            "another mod)",
            thunks);
        return false;
    }
    const uint8_t* setting = nullptr;
    const char* settingName = nullptr;
    if (!DiscoverDialogueSubtitlesSetting(game, &setting, &settingName)) return false;
    out->thunk = site - kThunkCall;
    out->site = site;
    out->read = read;
    out->cvarSlot = slot;
    out->setting = setting;
    out->hook = reinterpret_cast<void*>(&SubtitleVisible);
    out->stub = g_stub;
    return true;
}

bool ApplyDialogueSubtitlesSettingFix()
{
    const GameModule& game = Game();
    if (g_site) {
        Log("[dlgsub] already installed");
        return true;
    }
    DialogueSubtitlesSettingInfo d{};
    if (!DialogueSubtitlesSettingDiscover(game, &d)) return Fail("code not found");
    if (*d.site != 0xE8) return Fail("the exec function's read is not a call (another mod's hook?)");
    if (!FindDialogueSubtitlesSetting()) return Fail("the Dialogue Subtitles setting not found");
    uint8_t* stub = AllocNearGame(16);
    if (!stub) return Fail("no memory near the game's code");
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [rip+0]; dq SubtitleVisible
    void* hook = reinterpret_cast<void*>(&SubtitleVisible);
    memcpy(stub, jmp, sizeof jmp);
    memcpy(stub + 6, &hook, sizeof hook);
    DWORD old;
    if (!VirtualProtect(stub, 16, PAGE_EXECUTE_READ, &old)) {
        FreeOwnCode(stub);
        return Fail("stub protection");
    }
    FlushInstructionCache(GetCurrentProcess(), stub, 16);
    const int64_t rel = stub - (d.site + 5);
    if (rel != static_cast<int32_t>(rel)) {
        FreeOwnCode(stub);
        return Fail("stub out of reach");
    }
    g_read = reinterpret_cast<ReadFn>(d.read);
    uint8_t patch[5]{0xE8};
    const int32_t r32 = static_cast<int32_t>(rel);
    memcpy(patch + 1, &r32, 4);
    if (!WriteCode(d.site, patch)) {
        FreeOwnCode(stub);
        return Fail("could not write the exec function's call");
    }
    g_site = d.site;
    g_stub = stub;
    Log("[dlgsub] GetSubtitleVisibilityCVarSettings exec exe+0x%llX (call exe+0x%llX -> exe+0x%llX, Altar.Subtitle.Visibility "
        "slot exe+0x%llX): dialogue line texts follow the Dialogue Subtitles option: fix installed",
        static_cast<unsigned long long>(d.thunk - game.base), static_cast<unsigned long long>(d.site - game.base),
        static_cast<unsigned long long>(d.read - game.base), static_cast<unsigned long long>(d.cvarSlot - game.base));
    return true;
}

void SetDialogueSubtitlesSettingFixEnabled(bool enabled)
{
    if (!g_site) return;
    if (g_enabled.exchange(enabled) != enabled) Log("[dlgsub] DialogueSubtitlesSettingFix %s", enabled ? "on" : "off");
}

void LogDialogueSubtitlesSettingFixStats()
{
    const uint64_t h = g_hidden.load(), s = g_shown.load();
    if (!g_site || (h == g_hiddenLogged && s == g_shownLogged)) return;
    Log("[dlgsub] dialogue lines: %llu texts kept hidden (Dialogue Subtitles off), %llu shown", static_cast<unsigned long long>(h),
        static_cast<unsigned long long>(s));
    g_hiddenLogged = h;
    g_shownLogged = s;
}

bool DialogueSubtitlesSettingFixState(DialogueSubtitlesSettingInfo* out, uint64_t* hidden, uint64_t* shown)
{
    if (!g_site) return false;
    out->site = g_site;
    out->stub = g_stub;
    out->read = reinterpret_cast<uint8_t*>(g_read);
    out->hook = reinterpret_cast<void*>(&SubtitleVisible);
    if (hidden) *hidden = g_hidden.load();
    if (shown) *shown = g_shown.load();
    return true;
}

void DialogueSubtitlesFixTestSetup(void* fakeRead)
{
    static ReadFn real = nullptr;
    if (fakeRead) {
        if (!real) real = g_read;
        g_read = reinterpret_cast<ReadFn>(fakeRead);
    } else if (real) {
        g_read = real;
        real = nullptr;
    }
    g_hidden = 0;
    g_shown = 0;
}

}  // namespace opf
